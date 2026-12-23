/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "wavepcm.h"
#include "wavepcmt.h"
#include <string.h>

/* The converter of design record 0181, section 4.5, phase C1: linear
 * interpolation or a filter at the exact ratio, a direct converter at equal
 * rates and a resumable drain at the end of input. Integers only: it runs
 * in WDMWAV16.DRV and WDMHOST.SYS as well as WDMWAVE.DLL. */

static unsigned short readFrame(const unsigned char *p, const WAVEFMT *f, WK_PCM_S32 out[2])
{
    if (f->wBitsPerSample == 16) {
        out[0] = ((const short *)p)[0];
        out[1] = f->nChannels == 2 ? ((const short *)p)[1] : out[0];
    } else {
        out[0] = ((WK_PCM_S32)p[0] - 128) * 256;
        out[1] = f->nChannels == 2 ? ((WK_PCM_S32)p[1] - 128) * 256 : out[0];
    }
    return f->nBlockAlign;
}

static void writeFrame(unsigned char *p, const WAVEFMT *f, const WK_PCM_S32 in[2])
{
    if (f->wBitsPerSample == 16) {
        if (f->nChannels == 2) { ((short *)p)[0] = (short)in[0]; ((short *)p)[1] = (short)in[1]; }
        else ((short *)p)[0] = (short)((in[0] + in[1]) / 2);
    } else {
        if (f->nChannels == 2) { p[0] = (unsigned char)((in[0] >> 8) + 128); p[1] = (unsigned char)((in[1] >> 8) + 128); }
        else p[0] = (unsigned char)((((in[0] + in[1]) / 2) >> 8) + 128);
    }
}

/* Scales a frame by the volume (left in the low word) and writes it. */
static void emit(unsigned char *p, const WAVEFMT *f, WK_PCM_S32 o[2], WK_PCM_U32 volume)
{
    WK_PCM_U32 lv = volume & 0xffffUL, rv = (volume >> 16) & 0xffffUL;
    if (lv != 0xffffUL) o[0] = (WK_PCM_S32)(o[0] * (WK_PCM_S32)(lv >> 1) >> 15);
    if (rv != 0xffffUL) o[1] = (WK_PCM_S32)(o[1] * (WK_PCM_S32)(rv >> 1) >> 15);
    writeFrame(p, f, o);
}

/* a / b as 16.16, truncated; *rest is a * 65536 mod b. a must be below
 * 65536 * b. */
static WK_PCM_U32 ratio(WK_PCM_U32 a, WK_PCM_U32 b, WK_PCM_U32 *rest)
{
    WK_PCM_U32 remainder = a % b, fraction = 0;
    unsigned short bit;
    /* Compare before doubling so even a large divisor needs no wide helper. */
    for (bit = 0; bit < 16; ++bit) {
        fraction <<= 1;
        if (remainder >= b - remainder) {
            remainder -= b - remainder;
            fraction |= 1;
        } else {
            remainder += remainder;
        }
    }
    *rest = remainder;
    return ((a / b) << 16) | fraction;
}

void WkPcmResetQuality(RESAMPLER *r, WK_PCM_U32 from, WK_PCM_U32 to, unsigned short quality)
{
    memset(r, 0, sizeof(*r));
    r->Direct = from == to;
    /* What the truncated step leaves, from * 65536 mod to: carried in
     * Acc so that after n output frames Phase has gained exactly
     * floor(n * from * 65536 / to), and the source is consumed at the
     * exact ratio. */
    r->To = to;
    r->Step = ratio(from, to, &r->Rem);
    r->Quality = quality > WK_PCM_BEST ? WK_PCM_BEST : quality;
    /* Converting down the filter is stretched by the ratio, at most 2, so
     * that it cuts off below the target's half rate. */
    r->Scale = 65536UL;
    if (from > to) {
        WK_PCM_U32 rest;
        r->Scale = ratio(to, from, &rest);
        if (r->Scale < 32768UL) r->Scale = 32768UL;
    }
    /* The frames past the position whose distance can be below the
     * filter's side: 4 or 8 each side, at most twice that. */
    r->Side = (unsigned short)((((WK_PCM_U32)(r->Quality == WK_PCM_BEST ? BEST_SIDE : BETTER_SIDE) << 16) +
                                r->Scale - 1) / r->Scale);
}

void WkPcmReset(RESAMPLER *r, WK_PCM_U32 from, WK_PCM_U32 to)
{
    WkPcmResetQuality(r, from, to, WK_PCM_GOOD);
}

/* The next output position: Step, and one unit more each time the carried
 * remainder passes to. The comparison keeps Acc + Rem below 2^32. */
static void advance(RESAMPLER *r)
{
    r->Phase += r->Step;
    if (r->Acc >= r->To - r->Rem) {
        r->Acc -= r->To - r->Rem;
        ++r->Phase;
    } else {
        r->Acc += r->Rem;
    }
}

/* a + (b - a) * x rounded, x the position (Phase plus Acc / To) / 65536,
 * Acc taken as half a phase unit when it is at least half of To. The
 * position's error is then at most half a unit, |b - a| / 131072, and the
 * value's within 1 of the exact interpolation. |b - a| < 65536 and
 * Phase / 2 < 32768: every sum fits in 32 bits. */
static WK_PCM_S32 lerp(WK_PCM_S32 a, WK_PCM_S32 b, const RESAMPLER *r)
{
    WK_PCM_S32 d = b - a;
    WK_PCM_S32 t = d * (WK_PCM_S32)(r->Phase >> 1) + 16384L;
    if (r->Phase & 1) t += d >> 1;
    if (r->Acc >= r->To - r->Acc) t += d >> 2;
    return a + (t >> 15);
}

static void interpolate(const RESAMPLER *r, WK_PCM_S32 o[2])
{
    o[0] = lerp(r->A[0], r->B[0], r);
    o[1] = lerp(r->A[1], r->B[1], r);
}

/* A coefficient times a sample: one 16-bit multiply in the Win16 build,
 * where Open Watcom calls its 32-bit helper for the C expression. */
#if defined(__WATCOMC__) && !defined(__386__)
long WkPcmProduct(short a, short b);
#pragma aux WkPcmProduct = "imul dx" parm [ax] [dx] value [dx ax] modify exact [ax dx];
#else
#define WkPcmProduct(a, b) ((WK_PCM_S32)(a) * (b))
#endif

static WK_PCM_S32 saturate(WK_PCM_S32 v)
{
    if (v > 32767) return 32767;
    if (v < -32768L) return -32768L;
    return v;
}

/* v / sum rounded to nearest, a half away from zero; both magnitudes are
 * below 2^31 less sum. */
static WK_PCM_S32 quotient(WK_PCM_S32 v, WK_PCM_S32 sum)
{
    return v < 0 ? -((sum / 2 - v) / sum) : (v + sum / 2) / sum;
}

/* The filter's output at the position, Phase past the frame Have frames
 * before the last one read. The frames at and before the position lie at
 * the distances x, x + Scale, ..., those past it at Scale - x, 2 * Scale - x,
 * ..., x the phase scaled; the coefficient at a distance is the table's
 * nearest entry (Better), or lies between the two entries around it (Best).
 * Frames not read yet, past the end of a drained input, and frames before
 * the first are silence. The coefficients' magnitudes sum to less than
 * 60000 at every position and ratio (qa/wavepcm_test.c), so each sum of
 * products with a frame's 32768 fits in 32 bits. */
static void filter(const RESAMPLER *r, WK_PCM_S32 o[2])
{
    WK_PCM_S32 left = 0, right = 0, sum = 0;
    WK_PCM_U32 base = r->Read - r->Have, x = (r->Phase * r->Scale) >> 16, distance;
    unsigned short fine = r->Quality == WK_PCM_BEST, side, i;
    WK_PCM_U32 limit = (WK_PCM_U32)(fine ? BEST_SIDE : BETTER_SIDE) << 16;
    /* Unstretched, Better's phase is taken to its nearest row first, so
     * that both sides read that row and its coefficients sum to 16384. */
    if (!fine && r->Scale == 65536UL)
        x = (x + (1UL << (BETTER_SHIFT - 1))) & ~((1UL << BETTER_SHIFT) - 1);
    for (side = 0; side < 2; ++side) {
        distance = side ? r->Scale - x : x;
        for (i = side; distance < limit; ++i, distance += r->Scale) {
            short c;
            if (fine) {
                unsigned short at = (unsigned short)(distance >> BEST_SHIFT);
                short step = (short)(best[at + 1] - best[at]);
                c = (short)(best[at] + ((WkPcmProduct(step, (short)(distance & 255)) + 128) >> 8));
            } else {
                c = better[(unsigned short)((distance + (1UL << (BETTER_SHIFT - 1))) >> BETTER_SHIFT)];
            }
            sum += c;
            if (!side || i < r->Have) {
                const short *frame = r->Past[(unsigned short)(side ? base + i : base - i) & (WK_PCM_HISTORY - 1)];
                left += WkPcmProduct(c, frame[0]);
                right += WkPcmProduct(c, frame[1]);
            }
        }
    }
    if (sum == 16384) {
        o[0] = saturate((left + 8192) >> 14);
        o[1] = saturate((right + 8192) >> 14);
    } else {
        o[0] = saturate(quotient(left, sum));
        o[1] = saturate(quotient(right, sum));
    }
}

/* Whether the frames the output at the position needs have been read. */
static unsigned short ready(RESAMPLER *r)
{
    if (r->Quality == WK_PCM_GOOD) return r->Have == 2 && r->Phase < 65536UL;
    while (r->Have && r->Phase >= 65536UL) { r->Phase -= 65536UL; --r->Have; }
    return r->Have > r->Side;
}

/* Takes the next source frame. */
static void take(RESAMPLER *r, const WK_PCM_S32 f[2])
{
    if (r->Quality != WK_PCM_GOOD) {
        short *frame = r->Past[(unsigned short)r->Read & (WK_PCM_HISTORY - 1)];
        frame[0] = (short)f[0];
        frame[1] = (short)f[1];
        if (r->Have || r->Phase < 65536UL) ++r->Have;
        else r->Phase -= 65536UL;
    } else if (r->Have == 0) {
        r->A[0] = f[0]; r->A[1] = f[1]; r->Have = 1;
    } else if (r->Have == 1) {
        r->B[0] = f[0]; r->B[1] = f[1]; r->Have = 2;
    } else {
        r->A[0] = r->B[0]; r->A[1] = r->B[1];
        r->B[0] = f[0]; r->B[1] = f[1];
        r->Phase -= 65536UL;
    }
    ++r->Read;
}

/* Source frames read whose output positions are still to come: those from
 * the one the next position lies in. A direct converter holds none. */
WK_PCM_U32 WkPcmHeld(const RESAMPLER *r)
{
    WK_PCM_U32 whole = r->Phase >> 16;
    if (r->Direct || whole >= r->Have) return 0;
    return (WK_PCM_U32)r->Have - whole;
}

/* Source frames read and fully played out: the client bytes a caller may
 * credit are these frames, so the bytes held go with later output. */
WK_PCM_U32 WkPcmDone(const RESAMPLER *r)
{
    return r->Read - WkPcmHeld(r);
}

/* Converts from *srcBytes of source PCM into at most dstBytes of target
 * PCM. Returns the target bytes written; *srcBytes returns the source
 * bytes consumed. The volume (left in the low word) scales the output.
 * A draining converter takes no input until it is reset. */
WK_PCM_U32 WkPcmConvert(RESAMPLER *r, const unsigned char *src, WK_PCM_U32 *srcBytes,
                           const WAVEFMT *sf, unsigned char *dst, WK_PCM_U32 dstBytes,
                           const WAVEFMT *df, WK_PCM_U32 volume)
{
    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;
    if (r->Drain) {
        *srcBytes = 0;
        return 0;
    }
    if (r->Direct) {
        /* Each frame written as soon as it is read, so none is held. */
        while (used + sf->nBlockAlign <= have && made + df->nBlockAlign <= dstBytes) {
            WK_PCM_S32 f[2];
            used += readFrame(src + used, sf, f);
            ++r->Read;
            emit(dst + made, df, f, volume);
            made += df->nBlockAlign;
        }
        *srcBytes = used;
        return made;
    }
    for (;;) {
        WK_PCM_S32 o[2];
        /* Advance the source until the output position has its frames. */
        while (!ready(r)) {
            WK_PCM_S32 f[2];
            if (used + sf->nBlockAlign > have) goto out;
            used += readFrame(src + used, sf, f);
            take(r, f);
        }
        if (made + df->nBlockAlign > dstBytes) break;
        if (r->Quality == WK_PCM_GOOD) interpolate(r, o);
        else filter(r, o);
        emit(dst + made, df, o, volume);
        made += df->nBlockAlign;
        advance(r);
    }
out:
    *srcBytes = used;
    return made;
}

/* The end of input: writes the output frames whose positions lie before
 * the end of the last source frame read, as many as dstBytes holds; Good
 * holds B (or a lone A) past the last interval, a filter reads silence past
 * the last frame. Resumable: phase and history are
 * kept, and frames remain while WkPcmHeld is not 0; the caller resets the
 * converter once it is. A direct converter holds nothing and writes
 * nothing. */
WK_PCM_U32 WkPcmDrain(RESAMPLER *r, unsigned char *dst, WK_PCM_U32 dstBytes,
                         const WAVEFMT *df, WK_PCM_U32 volume)
{
    WK_PCM_U32 made = 0;
    if (r->Direct) return 0;
    r->Drain = 1;
    while (WkPcmHeld(r) && made + df->nBlockAlign <= dstBytes) {
        WK_PCM_S32 o[2];
        if (r->Quality != WK_PCM_GOOD) {
            ready(r);
            filter(r, o);
        } else if (r->Have == 2 && r->Phase < 65536UL) interpolate(r, o);
        else if (r->Have == 2) { o[0] = r->B[0]; o[1] = r->B[1]; }
        else { o[0] = r->A[0]; o[1] = r->A[1]; }
        emit(dst + made, df, o, volume);
        made += df->nBlockAlign;
        advance(r);
    }
    return made;
}
