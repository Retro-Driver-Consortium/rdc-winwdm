/* Host test of the rate converter, mmdrv/wavepcm.c (design record 0181,
 * section 4.5 and section 12, C1): linear interpolation and the two
 * filters at every pair of eight rates, in every sample size and channel
 * count, against a reference written here in double precision; their
 * quality floors; a constant input's gain; the output of one call
 * against the same input split at every packet length from one frame up;
 * the direct converter at equal rates; the end of input (WkPcmDrain) and
 * the final frame; the held frames and the frames played out that callers
 * credit (WkPcmHeld, WkPcmDone); the exact ratio over a long run; volume.
 *
 * Built twice: as the host's own types give it, and with
 * WK_PCM_LONG_TYPES, 32-bit, wavepcm.c compiled with int defined as short,
 * as the Win16 build of WDMWAV16.DRV holds its values (src/mk/gui.mk);
 * qa/wavepcm_alter.py holds wavepcm.c to types of spelled-out width.
 * Each failed check prints "FAIL <check> (line N)"; qa/wavepcm_alter.py
 * reads that.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define _DEFAULT_SOURCE
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../mmdrv/wavepcm.h"
#include "../mmdrv/wavepcmt.h"

#ifdef WK_PCM_TEST_INT16
#define BUILD "wavepcm16_test"
#else
#define BUILD "wavepcm_test"
#endif

static int failures, checks;

#define CHECK(name, cond) \
    do { \
        ++checks; \
        if (!(cond)) { \
            fprintf(stderr, BUILD ": FAIL %s (line %d)\n", name, __LINE__); \
            ++failures; \
        } \
    } while (0)

static const uint32_t rates[] = { 8000, 11025, 22050, 32000, 44100, 48000, 96000, 192000 };
#define RATES (sizeof(rates) / sizeof(rates[0]))
static const unsigned short shapes[4][2] = { { 16, 2 }, { 16, 1 }, { 8, 2 }, { 8, 1 } };
static const uint32_t FULL = 0xffffffffUL;

enum { MAXN = 1500, MAXOUT = MAXN * 24 + 64 };
static unsigned char input[4 * MAXN];
static unsigned char whole[4 * MAXOUT], parts[4 * MAXOUT];
static double refL[MAXOUT], refR[MAXOUT];
static long srcL[MAXN], srcR[MAXN];
static unsigned short Q;                /* the quality under test */
static const char *const qualities[] = { "Good", "Better", "Best" };

/* A reproducible pseudo-random sequence (a 32-bit LCG). */
static uint32_t seed = 12345;
static uint32_t next(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

static void format(WAVEFMT *f, uint32_t rate, unsigned short bits, unsigned short channels)
{
    memset(f, 0, sizeof(*f));
    f->wFormatTag = 1;
    f->nChannels = channels;
    f->wBitsPerSample = bits;
    f->nBlockAlign = (unsigned short)(bits / 8 * channels);
    f->nSamplesPerSec = rate;
    f->nAvgBytesPerSec = rate * f->nBlockAlign;
}

static long get16(const unsigned char *p)
{
    long v = (long)p[0] | ((long)p[1] << 8);
    return v >= 32768 ? v - 65536 : v;
}

/* The source as 16-bit stereo values, decoded here from the bytes. */
static void decode(const WAVEFMT *f, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; ++i) {
        const unsigned char *p = input + (size_t)i * f->nBlockAlign;
        if (f->wBitsPerSample == 16) {
            srcL[i] = get16(p);
            srcR[i] = f->nChannels == 2 ? get16(p + 2) : srcL[i];
        } else {
            srcL[i] = ((long)p[0] - 128) * 256;
            srcR[i] = f->nChannels == 2 ? ((long)p[1] - 128) * 256 : srcL[i];
        }
    }
}

/* n frames in f: a tone, full-scale noise and the extremes in turn, so
 * that neighbouring frames differ by up to the whole range. */
static void fill(const WAVEFMT *f, unsigned n)
{
    unsigned i, c, samples = f->nChannels;
    for (i = 0; i < n; ++i)
        for (c = 0; c < samples; ++c) {
            long v;
            unsigned part = (i / 97) % 3;
            if (part == 0) v = (long)floor(29000.0 * sin(i * 0.37 + c) + 0.5);
            else if (part == 1) v = (long)(next() % 65536) - 32768;
            else v = (i + c) & 1 ? 32767 : -32768;
            if (f->wBitsPerSample == 16) {
                unsigned char *p = input + (size_t)i * f->nBlockAlign + 2 * c;
                p[0] = (unsigned char)(v & 0xff);
                p[1] = (unsigned char)((v >> 8) & 0xff);
            } else {
                input[(size_t)i * f->nBlockAlign + c] = (unsigned char)((v >> 8) + 128);
            }
        }
    decode(f, n);
}

/* The coefficient of quality Q at a distance of d / 65536 source frames,
 * as record 0181, section 4.5 defines it: the nearest entry of Better's
 * table, unless the phase was taken to its row already; Best's, rounded,
 * from the two entries around the distance. */
static double coefficient(uint64_t d)
{
    if (Q == WK_PCM_BETTER) return d < (4u << 16) ? better[(d + 256) / 512] : 0;
    if (d >= (8u << 16)) return 0;
    return floor(best[d / 256] + (best[d / 256 + 1] - best[d / 256]) * (double)(d % 256) / 256 + 0.5);
}

/* The filter scale: 1, or the ratio converting down, at least 1/2. */
static uint32_t stretch(uint32_t from, uint32_t to)
{
    uint64_t scale = from <= to ? 65536 : (uint64_t)to * 65536 / from;
    return scale < 32768 ? 32768 : (uint32_t)scale;
}

/* The filter's value at output frame k, on sides of 40 source frames. */
static void filtered(uint32_t from, uint32_t to, unsigned n, uint64_t k)
{
    uint64_t at = k * from * 65536 / to, x, scale = stretch(from, to);
    double l = 0, rr = 0, sum = 0;
    long i, base = (long)(at >> 16);
    x = (at & 65535) * scale >> 16;
    if (Q == WK_PCM_BETTER && scale == 65536) x = (x + 256) / 512 * 512;
    for (i = -40; i <= 40; ++i) {
        double c = coefficient(i <= 0 ? x + (uint64_t)-i * scale : (uint64_t)i * scale - x);
        sum += c;
        if (base + i < 0 || base + i >= (long)n) continue;
        l += c * srcL[base + i];
        rr += c * srcR[base + i];
    }
    l /= sum;
    rr /= sum;
    refL[k] = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
    refR[k] = rr > 32767 ? 32767 : rr < -32768 ? -32768 : rr;
}

/* The reference: output frame k lies at source position k * from / to;
 * Good's value is interpolated between two frames in double precision, and
 * in the last frame's interval it is that frame; a filter's is above.
 * There are as many output frames as positions before the end of the last
 * source frame. */
static unsigned reference(uint32_t from, uint32_t to, unsigned n)
{
    uint64_t k;
    if (Q != WK_PCM_GOOD && from != to) {
        for (k = 0; k * from < (uint64_t)n * to; ++k) filtered(from, to, n, k);
        return (unsigned)k;
    }
    for (k = 0; k * from < (uint64_t)n * to; ++k) {
        uint64_t i = k * from / to;
        double x = (double)(k * from % to) / to;
        if (i + 1 < n) {
            refL[k] = srcL[i] + (srcL[i + 1] - srcL[i]) * x;
            refR[k] = srcR[i] + (srcR[i + 1] - srcR[i]) * x;
        } else {
            refL[k] = srcL[i];
            refR[k] = srcR[i];
        }
    }
    return (unsigned)k;
}

/* Converts all of n frames in sf, fed lengthFrames at a time into packets
 * of packetFrames, then drains in packets of the same size, into out of
 * 4 * MAXOUT bytes. Returns the bytes written; *stuck is set if a call
 * neither read nor wrote or out is full, *credit is the frames WkPcmDone
 * gained, *bad set if it ever fell back or passed the frames read. */
static uint32_t run(RESAMPLER *r, const WAVEFMT *sf, const WAVEFMT *df, unsigned n,
                    unsigned lengthFrames, unsigned packetFrames, unsigned char *out,
                    int *stuck, uint32_t *credit, int *bad)
{
    uint32_t total = (uint32_t)n * sf->nBlockAlign, pos = 0, made = 0, done = WkPcmDone(r);
    *stuck = *bad = 0;
    while (pos < total) {
        WK_PCM_U32 used = total - pos, wrote, now, room = (uint32_t)packetFrames * df->nBlockAlign;
        if (used > (uint32_t)lengthFrames * sf->nBlockAlign) used = (uint32_t)lengthFrames * sf->nBlockAlign;
        if (room > 4u * MAXOUT - made) room = 4u * MAXOUT - made;
        if (room < df->nBlockAlign) { *stuck = 1; break; }
        wrote = WkPcmConvert(r, input + pos, &used, sf, out + made, room, df, FULL);
        pos += used;
        made += wrote;
        now = WkPcmDone(r);
        if ((int32_t)(now - done) < 0 || (int32_t)(r->Read - now) < 0) *bad = 1;
        done = now;
        if (!used && !wrote) { *stuck = 1; break; }
    }
    while (WkPcmHeld(r) && !*stuck) {
        WK_PCM_U32 wrote, now, room = (uint32_t)packetFrames * df->nBlockAlign;
        if (room > 4u * MAXOUT - made) room = 4u * MAXOUT - made;
        if (room < df->nBlockAlign) { *stuck = 1; break; }
        wrote = WkPcmDrain(r, out + made, room, df, FULL);
        made += wrote;
        now = WkPcmDone(r);
        if ((int32_t)(now - done) < 0) *bad = 1;
        done = now;
        if (!wrote) { *stuck = 1; break; }
    }
    *credit = WkPcmDone(r);
    return made;
}

/* The frame writer of the output formats, written here: mono the mean
 * rounded toward zero, 8 bits the high byte offset by 128. */
static void put(unsigned char *p, const WAVEFMT *f, long l, long r)
{
    if (f->nChannels == 1) l = (l + r) / 2;
    if (f->wBitsPerSample == 16) {
        p[0] = (unsigned char)(l & 0xff);
        p[1] = (unsigned char)((l >> 8) & 0xff);
        if (f->nChannels == 2) { p[2] = (unsigned char)(r & 0xff); p[3] = (unsigned char)((r >> 8) & 0xff); }
    } else {
        p[0] = (unsigned char)((long)floor(l / 256.0) + 128);
        if (f->nChannels == 2) p[1] = (unsigned char)((long)floor(r / 256.0) + 128);
    }
}

/* Every pair of rates and every input format, against the reference, and
 * every output format against the writer above applied to the 16-bit
 * stereo output; the stream drained to its end. */
static void pairs(void)
{
    unsigned i, j, s, o;
    int near = 1, counted = 1, formats = 1, played = 1, direct = 1;
    double worst = 0;
    for (i = 0; i < RATES; ++i)
        for (j = 0; j < RATES; ++j)
            for (s = 0; s < 4; ++s) {
                WAVEFMT sf, df;
                RESAMPLER r;
                unsigned n = Q == WK_PCM_GOOD ? MAXN : 400, expect, k;
                uint32_t made, credit;
                int stuck, bad;
                format(&sf, rates[i], shapes[s][0], shapes[s][1]);
                format(&df, rates[j], 16, 2);
                fill(&sf, n);
                expect = reference(rates[i], rates[j], n);
                WkPcmResetQuality(&r, rates[i], rates[j], Q);
                made = run(&r, &sf, &df, n, n, MAXOUT, whole, &stuck, &credit, &bad);
                if (stuck || bad || made != 4u * expect) counted = 0;
                if (credit != n || r.Read != n) played = 0;
                for (k = 0; k < expect && k < made / 4; ++k) {
                    double el = fabs(get16(whole + 4 * k) - refL[k]), er = fabs(get16(whole + 4 * k + 2) - refR[k]);
                    if (el > worst) worst = el;
                    if (er > worst) worst = er;
                }
                if (i == j) {
                    /* One call, no drain: every frame, unchanged, none held. */
                    WK_PCM_U32 used = (uint32_t)n * sf.nBlockAlign;
                    WkPcmResetQuality(&r, rates[i], rates[j], Q);
                    made = WkPcmConvert(&r, input, &used, &sf, parts, sizeof(parts), &sf, FULL);
                    if (made != used || used != (uint32_t)n * sf.nBlockAlign || memcmp(parts, input, made) ||
                        WkPcmHeld(&r) || WkPcmDone(&r) != n) direct = 0;
                }
                for (o = 1; o < 4; ++o) {
                    WAVEFMT of;
                    format(&of, rates[j], shapes[o][0], shapes[o][1]);
                    WkPcmResetQuality(&r, rates[i], rates[j], Q);
                    made = run(&r, &sf, &of, n, n, MAXOUT, parts, &stuck, &credit, &bad);
                    if (made != (uint32_t)expect * of.nBlockAlign) formats = 0;
                    else
                        for (k = 0; k < expect; ++k) {
                            unsigned char p[4];
                            put(p, &of, get16(whole + 4 * k), get16(whole + 4 * k + 2));
                            if (memcmp(p, parts + (size_t)k * of.nBlockAlign, of.nBlockAlign)) { formats = 0; break; }
                        }
                }
            }
    /* Within 1, as the record has it; the products' last bits round. */
    if (worst > 1.0 + 1.0 / 4096) near = 0;
    CHECK("reference", near);
    CHECK("output count", counted);
    CHECK("output count", played);
    CHECK("formats", formats);
    CHECK("passthrough", direct);
    if (!near) fprintf(stderr, BUILD ": the largest difference from the reference was %.4f (%s)\n", worst, qualities[Q]);
}

/* The same input split at every length from one frame to all of it, and
 * into packets of those lengths, gives the output of one call: at every
 * pair of rates, every input format against every output format in turn. */
static void split(void)
{
    unsigned p, len;
    int same = 1, counted = 1;
    for (p = 0; p < RATES * RATES; ++p) {
        uint32_t from = rates[p / RATES], to = rates[p % RATES];
        const unsigned short *si = shapes[p % 4], *so = shapes[(p / RATES + p) % 4];
        WAVEFMT sf, df;
        RESAMPLER r;
        unsigned n = 130;
        uint32_t made, again, credit;
        int stuck, bad;
        format(&sf, from, si[0], si[1]);
        format(&df, to, so[0], so[1]);
        fill(&sf, n);
        WkPcmResetQuality(&r, from, to, Q);
        made = run(&r, &sf, &df, n, n, MAXOUT, whole, &stuck, &credit, &bad);
        if (stuck || bad || credit != n) counted = 0;
        for (len = 1; len <= n; ++len) {
            WkPcmResetQuality(&r, from, to, Q);
            again = run(&r, &sf, &df, n, len, MAXOUT, parts, &stuck, &credit, &bad);
            if (stuck || bad || credit != n) counted = 0;
            if (again != made || memcmp(parts, whole, made)) same = 0;
            WkPcmResetQuality(&r, from, to, Q);
            again = run(&r, &sf, &df, n, n, len, parts, &stuck, &credit, &bad);
            if (stuck || bad || credit != n) counted = 0;
            if (again != made || memcmp(parts, whole, made)) same = 0;
            WkPcmResetQuality(&r, from, to, Q);
            again = run(&r, &sf, &df, n, len, len, parts, &stuck, &credit, &bad);
            if (stuck || bad || credit != n) counted = 0;
            if (again != made || memcmp(parts, whole, made)) same = 0;
        }
    }
    CHECK("split", same);
    CHECK("split", counted);
}

/* The same for every input format with every output format at every pair of
 * rates, at the lengths around a filter's reach. */
static void splitFormats(void)
{
    static const unsigned lengths[] = { 1, 2, 3, 5, 7, 8, 9, 15, 16, 17, 31, 33 };
    unsigned p, f, k;
    int same = 1;
    for (p = 0; p < RATES * RATES; ++p)
        for (f = 0; f < 16; ++f) {
            uint32_t from = rates[p / RATES], to = rates[p % RATES], made, again, credit;
            WAVEFMT sf, df;
            RESAMPLER r;
            unsigned n = 40;
            int stuck, bad;
            format(&sf, from, shapes[f % 4][0], shapes[f % 4][1]);
            format(&df, to, shapes[f / 4][0], shapes[f / 4][1]);
            fill(&sf, n);
            WkPcmResetQuality(&r, from, to, Q);
            made = run(&r, &sf, &df, n, n, MAXOUT, whole, &stuck, &credit, &bad);
            for (k = 0; k < sizeof(lengths) / sizeof(lengths[0]); ++k) {
                WkPcmResetQuality(&r, from, to, Q);
                again = run(&r, &sf, &df, n, lengths[k], lengths[(k * 5 + p) % 12], parts, &stuck, &credit, &bad);
                if (stuck || bad || credit != n || again != made || memcmp(parts, whole, made)) same = 0;
            }
        }
    CHECK("split", same);
}

/* The largest sum a frame can give: every source frame at full scale with
 * the sign of its coefficient, at an output frame of each phase the pair
 * takes among its first ones. A wrapped 32-bit sum is far from the
 * reference. */
static void extremes(void)
{
    unsigned p, k, i;
    int near = 1;
    if (Q == WK_PCM_GOOD) return;
    for (p = 0; p < RATES * RATES; ++p) {
        uint32_t from = rates[p / RATES], to = rates[p % RATES];
        uint64_t scale = stretch(from, to);
        WAVEFMT sf, df;
        if (from == to) continue;
        format(&sf, from, 16, 2);
        format(&df, to, 16, 2);
        for (k = 0; k < 160; ++k) {
            uint64_t at = (uint64_t)(k + 20) * from * 65536 / to, x = (at & 65535) * scale >> 16;
            unsigned skip = 0, base, n, expect;
            RESAMPLER r;
            uint32_t credit, made;
            int stuck, bad;
            /* The output frame at the same phase whose reach lies in input. */
            while (((uint64_t)skip * from * 65536 / to & 65535) != (at & 65535) || (uint64_t)skip * from / to < 40)
                if (++skip > 20000) break;
            if (skip > 20000 || (uint64_t)skip * from / to + 41 > MAXN) continue;
            base = (unsigned)((uint64_t)skip * from / to);
            n = base + 41;
            if (Q == WK_PCM_BETTER && scale == 65536) x = (x + 256) / 512 * 512;
            for (i = 0; i < n; ++i) {
                long d = (long)i - (long)base;
                double c = d < -40 || d > 40 ? 0 : coefficient(d <= 0 ? x + (uint64_t)-d * scale : (uint64_t)d * scale - x);
                long v = c < 0 ? -32768 : 32767;
                input[4 * i] = input[4 * i + 2] = (unsigned char)(v & 0xff);
                input[4 * i + 1] = input[4 * i + 3] = (unsigned char)((v >> 8) & 0xff);
            }
            decode(&sf, n);
            expect = reference(from, to, n);
            WkPcmResetQuality(&r, from, to, Q);
            made = run(&r, &sf, &df, n, n, MAXOUT, whole, &stuck, &credit, &bad);
            if (made != 4u * expect || skip >= expect) { near = 0; continue; }
            for (i = 0; i < expect; ++i)
                if (fabs(get16(whole + 4 * i) - refL[i]) > 1.0 + 1.0 / 4096) near = 0;
        }
    }
    CHECK("magnitudes", near);
}

/* The end of input: one-frame and two-frame streams at every pair give
 * every frame up to the end of the last, held at the last frame's value;
 * a drain into one-frame packets gives what one drain gives. */
static void ends(void)
{
    unsigned i, j, n, k, size;
    int played = 1, split = 1, none = 1, held = 1;
    for (n = 1; n <= 2; ++n)
        for (i = 0; i < RATES; ++i)
            for (j = 0; j < RATES; ++j) {
                WAVEFMT sf, df;
                RESAMPLER r;
                unsigned expect;
                uint32_t made, again, credit;
                int stuck, bad;
                format(&sf, rates[i], 16, 2);
                format(&df, rates[j], 16, 2);
                fill(&sf, n);
                expect = reference(rates[i], rates[j], n);
                WkPcmResetQuality(&r, rates[i], rates[j], Q);
                made = run(&r, &sf, &df, n, n, MAXOUT, whole, &stuck, &credit, &bad);
                if (stuck || bad || made != 4u * expect || credit != n) played = 0;
                else
                    for (k = 0; k < expect; ++k)
                        if (fabs(get16(whole + 4 * k) - refL[k]) > 1.0 + 1.0 / 4096 ||
                            fabs(get16(whole + 4 * k + 2) - refR[k]) > 1.0 + 1.0 / 4096) played = 0;
                if (Q == WK_PCM_GOOD && expect &&
                    (get16(whole + 4 * (expect - 1)) != srcL[n - 1] && i != j && rates[i] < rates[j]))
                    played = 0;
                /* Before the drain the converter holds what it read whose
                 * positions are still to come. */
                WkPcmResetQuality(&r, rates[i], rates[j], Q);
                {
                    WK_PCM_U32 used = (uint32_t)n * 4, wrote, room;
                    wrote = WkPcmConvert(&r, input, &used, &sf, parts, sizeof(parts), &df, FULL);
                    if (used != (uint32_t)n * 4) held = 0;
                    if (i == j && (WkPcmHeld(&r) || wrote != (uint32_t)n * 4)) held = 0;
                    if (i != j && WkPcmHeld(&r) + WkPcmDone(&r) != n) held = 0;
                    if (i != j && rates[i] <= rates[j] && WkPcmHeld(&r) != (Q == WK_PCM_GOOD ? 1 : n)) held = 0;
                    for (size = 1; size <= 4 && i != j; ++size) {
                        RESAMPLER copy = r;
                        uint32_t at = wrote;
                        for (k = 0; k < 64 && WkPcmHeld(&copy); ++k) {
                            room = (uint32_t)size * 4;
                            at += WkPcmDrain(&copy, parts + at, room, &df, FULL);
                        }
                        again = at;
                        if (again != made || memcmp(parts, whole, made)) split = 0;
                    }
                }
            }
    /* Two frames at 48,000 to 16,000 Hz: the next position lies past the
     * input, so the drain writes nothing. */
    {
        WAVEFMT sf, df;
        RESAMPLER r;
        WK_PCM_U32 used = 8, wrote;
        format(&sf, 48000, 16, 2);
        format(&df, 16000, 16, 2);
        fill(&sf, 2);
        WkPcmResetQuality(&r, 48000, 16000, Q);
        wrote = WkPcmConvert(&r, input, &used, &sf, whole, sizeof(whole), &df, FULL);
        if (used != 8) none = 0;
        if (Q == WK_PCM_GOOD && (wrote != 4 || WkPcmHeld(&r) || WkPcmDone(&r) != 2)) none = 0;
        /* A filter waits for frames past the position, so its drain writes
         * the one frame, and again none after it. */
        if (WkPcmDrain(&r, whole + wrote, sizeof(whole) - 4, &df, FULL) != 4 - wrote ||
            WkPcmDrain(&r, whole + 4, sizeof(whole) - 4, &df, FULL) != 0 || WkPcmDone(&r) != 2) none = 0;
        /* Nor does a converter that read nothing, or a direct one. */
        WkPcmResetQuality(&r, 8000, 48000, Q);
        if (WkPcmDrain(&r, whole, sizeof(whole), &df, FULL) != 0) none = 0;
        WkPcmResetQuality(&r, 48000, 48000, Q);
        used = 8;
        if (WkPcmConvert(&r, input, &used, &sf, whole, sizeof(whole), &df, FULL) != 8 ||
            WkPcmDrain(&r, whole, sizeof(whole), &df, FULL) != 0) none = 0;
    }
    CHECK("final frame", played);
    CHECK("held", held);
    CHECK("drain split", split);
    CHECK("drain past input", none);
}

/* A draining converter takes no input until it is reset. */
static void draining(void)
{
    WAVEFMT sf, df;
    RESAMPLER r;
    WK_PCM_U32 used = 40, wrote;
    format(&sf, 22050, 16, 2);
    format(&df, 48000, 16, 2);
    fill(&sf, 10);
    WkPcmResetQuality(&r, 22050, 48000, Q);
    wrote = WkPcmConvert(&r, input, &used, &sf, whole, sizeof(whole), &df, FULL);
    wrote += WkPcmDrain(&r, whole + wrote, 4, &df, FULL);
    used = 40;
    CHECK("draining", r.Drain && WkPcmHeld(&r));
    CHECK("draining", WkPcmConvert(&r, input, &used, &sf, whole + wrote, sizeof(whole) - wrote, &df, FULL) == 0 && !used);
    WkPcmResetQuality(&r, 22050, 48000, Q);
    used = 40;
    CHECK("draining", !r.Drain && WkPcmConvert(&r, input, &used, &sf, whole, sizeof(whole), &df, FULL) && used == 40);
}

/* A long run at 44,100 to 48,000 Hz: after n output frames the next
 * position, A's frame plus Phase, is n * 44100 / 48000 to within a phase
 * unit, so the source is consumed at the exact ratio. */
static void drift(void)
{
    enum { CHUNK = 4096 };
    static unsigned char zero[4 * CHUNK];
    WAVEFMT sf, df;
    RESAMPLER r;
    uint64_t outputs = 0, read = 0;
    unsigned chunk;
    int exact = 1, within = 1;
    format(&sf, 44100, 16, 2);
    format(&df, 48000, 16, 2);
    memset(zero, 0, sizeof(zero));
    WkPcmResetQuality(&r, 44100, 48000, Q);
    for (chunk = 0; chunk < 44100u * 120 / CHUNK; ++chunk) {
        WK_PCM_U32 used = sizeof(zero), wrote;
        uint64_t at;
        wrote = WkPcmConvert(&r, zero, &used, &sf, whole, sizeof(whole), &df, FULL);
        if (used != sizeof(zero)) within = 0;
        outputs += wrote / 4;
        read += used / 4;
        /* 65536 * position, exactly: (A's frame) * 65536 + Phase. */
        at = (read - r.Have) * 65536u + r.Phase;
        if (at != outputs * 44100u * 65536u / 48000u) exact = 0;
        if (read > outputs * 44100u / 48000u + 2 + (Q == WK_PCM_GOOD ? 0 : r.Side) || read + 1 < outputs * 44100u / 48000u) within = 0;
    }
    CHECK("drift", exact);
    CHECK("drift", within);
}

/* The volume scales the output, at equal rates exactly as the product of
 * the frame and half the level shifted by 15. */
static void volume(void)
{
    WAVEFMT sf, df;
    RESAMPLER r;
    WK_PCM_U32 used, wrote, k, level = 0x40008000UL;
    unsigned expect;
    int scaled = 1;
    format(&sf, 44100, 16, 2);
    format(&df, 44100, 16, 2);
    fill(&sf, 400);
    WkPcmResetQuality(&r, 44100, 44100, Q);
    used = 1600;
    wrote = WkPcmConvert(&r, input, &used, &sf, whole, sizeof(whole), &df, level);
    if (wrote != 1600) scaled = 0;
    for (k = 0; k < 400 && scaled; ++k) {
        long l = (long)floor(srcL[k] * (double)(0x8000 >> 1) / 32768.0);
        long rr = (long)floor(srcR[k] * (double)(0x4000 >> 1) / 32768.0);
        if (get16(whole + 4 * k) != l || get16(whole + 4 * k + 2) != rr) scaled = 0;
    }
    format(&df, 48000, 16, 2);
    expect = reference(44100, 48000, 400);
    WkPcmResetQuality(&r, 44100, 48000, Q);
    used = 1600;
    wrote = WkPcmConvert(&r, input, &used, &sf, whole, sizeof(whole), &df, level);
    wrote += WkPcmDrain(&r, whole + wrote, sizeof(whole) - wrote, &df, level);
    if (wrote != 4u * expect) scaled = 0;
    for (k = 0; k < expect && scaled; ++k)
        if (fabs(get16(whole + 4 * k) - refL[k] * 0.5) > 2 || fabs(get16(whole + 4 * k + 2) - refR[k] * 0.25) > 2)
            scaled = 0;
    CHECK("volume", scaled);
}

/* The level in dB of a tone of frequency hz, amplitude 30000, converted at
 * quality Q: with ideal set, the signal-to-noise ratio against the ideal
 * tone sampled at the output rate; otherwise the output's own level over
 * the tone's, the alias of a tone the target cannot hold. The ends, where
 * a filter reads silence, are left out. Mismatched counts give 0. */
static double toneLevel(uint32_t from, uint32_t to, double hz, int ideal)
{
    WAVEFMT sf, df;
    RESAMPLER r;
    unsigned n = MAXN, expect, i, k;
    uint32_t made, credit;
    int stuck, bad;
    double signal = 0, noise = 0;
    format(&sf, from, 16, 2);
    format(&df, to, 16, 2);
    for (i = 0; i < n; ++i) {
        long v = (long)floor(30000.0 * sin(2 * M_PI * hz * i / from) + 0.5);
        input[4 * i] = input[4 * i + 2] = (unsigned char)(v & 0xff);
        input[4 * i + 1] = input[4 * i + 3] = (unsigned char)((v >> 8) & 0xff);
    }
    decode(&sf, n);
    expect = reference(from, to, n);
    WkPcmResetQuality(&r, from, to, Q);
    made = run(&r, &sf, &df, n, n, MAXOUT, whole, &stuck, &credit, &bad);
    if (stuck || made != 4u * expect) return 0;
    for (k = 64; k + 64 < expect; ++k) {
        double tone = 30000.0 * sin(2 * M_PI * hz * k / to), v = get16(whole + 4 * k);
        signal += ideal ? tone * tone : 30000.0 * 30000.0 / 2;
        noise += ideal ? (v - tone) * (v - tone) : v * v;
    }
    return ideal ? 10 * log10(signal / noise) : 10 * log10(noise / signal);
}

/* The quality floors of record 0181, section 12: a 1 kHz and a 10 kHz tone
 * converted 44,100 to 48,000 Hz, and a 30 kHz tone 96,000 to 48,000 Hz.
 * Good, linear interpolation, has no absolute floor: it is held to within
 * 1 dB of the double-precision interpolation's own ratio.
 * The alias at 192,000 to 48,000 Hz, where the filter is no longer
 * stretched with the ratio, is measured and printed. */
static void quality(void)
{
    static const double floors[3][3] = { { 0, 0, 0 }, { 60, 45, -40 }, { 80, 70, -70 } };
    static const double tones[] = { 1000.0, 10000.0 };
    double level;
    unsigned t, k;
    int good = 1;
    for (t = 0; t < 2; ++t) {
        level = toneLevel(44100, 48000, tones[t], 1);
        if (Q != WK_PCM_GOOD) {
            if (level < floors[Q][t]) good = 0;
        } else {
            unsigned expect = reference(44100, 48000, MAXN);
            double signal = 0, noise = 0;
            for (k = 64; k + 64 < expect; ++k) {
                double tone = 30000.0 * sin(2 * M_PI * tones[t] * k / 48000.0);
                signal += tone * tone;
                noise += (refL[k] - tone) * (refL[k] - tone);
            }
            if (fabs(level - 10 * log10(signal / noise)) > 1.0) good = 0;
        }
    }
    CHECK("quality", good);
    if (Q == WK_PCM_GOOD) return;
    CHECK("alias", toneLevel(96000, 48000, 30000.0, 0) <= floors[Q][2]);
    printf(BUILD ": %s, a 30 kHz tone converted 192,000 to 48,000 Hz aliases at %.1f dB\n", qualities[Q],
           toneLevel(192000, 48000, 30000.0, 0));
}

/* A constant input keeps its value at every phase, up and down, also where
 * the stretch is capped; the coefficients' magnitudes stay below the bound
 * wavepcm.c rests on; and each row of the tables sums to 16384. */
static void unity(void)
{
    static const uint32_t pick[][2] = { { 44100, 48000 }, { 48000, 44100 }, { 96000, 48000 }, { 96000, 44100 },
                                        { 192000, 48000 }, { 22050, 48000 }, { 48000, 47999 } };
    unsigned p, k, i;
    int flat = 1, bounded = 1, rows = 1;
    for (p = 0; p < sizeof(pick) / sizeof(pick[0]); ++p) {
        WAVEFMT sf, df;
        RESAMPLER r;
        WK_PCM_U32 used, wrote;
        unsigned pass;
        format(&sf, pick[p][0], 16, 2);
        format(&df, pick[p][1], 16, 2);
        for (i = 0; i < MAXN; ++i) {
            input[4 * i] = 0x3f; input[4 * i + 1] = 0x7a;        /* 31295 */
            input[4 * i + 2] = 0x01; input[4 * i + 3] = 0x80;    /* -32767 */
        }
        WkPcmResetQuality(&r, pick[p][0], pick[p][1], Q);
        for (pass = 0; pass < 40; ++pass) {
            used = 4 * MAXN;
            wrote = WkPcmConvert(&r, input, &used, &sf, whole, sizeof(whole), &df, FULL);
            for (k = pass ? 0 : 64; k < wrote / 4; ++k)
                if (get16(whole + 4 * k) != 31295 || get16(whole + 4 * k + 2) != -32767) flat = 0;
        }
    }
    for (p = 0; Q != WK_PCM_GOOD && p < RATES * RATES; ++p) {
        uint64_t phase, scale = stretch(rates[p / RATES], rates[p % RATES]);
        for (i = 0; i < p && stretch(rates[i / RATES], rates[i % RATES]) != scale; ++i) ;
        if (i < p) continue;               /* a pair of the same scale has been read */
        for (phase = 0; phase < 65536; ++phase) {
            uint64_t x = phase * scale >> 16;
            double sum = 0;
            long t;
            for (t = -40; t <= 40; ++t)
                sum += fabs(coefficient(t <= 0 ? x + (uint64_t)-t * scale : (uint64_t)t * scale - x));
            if (sum >= 60000) bounded = 0;
        }
    }
    for (k = 0; k <= 128; ++k) {
        long sum = 0;
        for (i = 0; i < 4; ++i) sum += better[k + i * 128] + better[(i + 1) * 128 - k];
        if (sum != 16384) rows = 0;
    }
    for (k = 0; k <= 256; ++k) {
        long sum = 0;
        for (i = 0; i < 8; ++i) sum += best[k + i * 256] + best[(i + 1) * 256 - k];
        if (sum != 16384) rows = 0;
    }
    CHECK("unity", flat);
    CHECK("magnitudes", bounded);
    CHECK("rows", rows);
}

/* The 16.16 step is still the truncated quotient, and the remainder the
 * rest, with no wide helper at the largest divisors. */
static void steps(void)
{
    unsigned i, j;
    int ok = 1;
    RESAMPLER r;
    for (i = 0; i < RATES; ++i)
        for (j = 0; j < RATES; ++j) {
            WkPcmResetQuality(&r, rates[i], rates[j], Q);
            if (r.Step != ((uint64_t)rates[i] << 16) / rates[j] || r.Rem != ((uint64_t)rates[i] << 16) % rates[j] ||
                r.To != rates[j] || r.Direct != (i == j)) ok = 0;
        }
    WkPcmResetQuality(&r, 0x7fffffffUL, 0x80000001UL, Q);
    if (r.Step != 65535 || r.Rem != (((uint64_t)0x7fffffffUL << 16) % 0x80000001UL)) ok = 0;
    CHECK("step", ok);
}

int main(void)
{
    for (Q = WK_PCM_GOOD; Q <= WK_PCM_BEST; ++Q) {
        steps();
        pairs();
        split();
        splitFormats();
        extremes();
        ends();
        draining();
        drift();
        volume();
        quality();
        unity();
    }
    /* A quality past Best is Best, and WkPcmReset gives Good. */
    {
        RESAMPLER r;
        WkPcmResetQuality(&r, 44100, 48000, 7);
        CHECK("step", r.Quality == WK_PCM_BEST);
        WkPcmReset(&r, 44100, 48000);
        CHECK("step", r.Quality == WK_PCM_GOOD);
    }
    if (failures) {
        fprintf(stderr, BUILD ": %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf(BUILD ": %d checks passed\n", checks);
    return 0;
}
