/* Host test of the mixer core, mmdrv/wkmix.c (design record 0181, section
 * 12, M1): the taper against floating point, the gain math, rounding over
 * every 16-bit sample, mute, saturation, the four output formats against
 * wavepcm.c's own frame writer, and scaling of every packet format.
 *
 * Built twice: as the host's own types give it, and with
 * WK_MIX_LONG_TYPES, 32-bit, wkmix.c compiled with int defined as short, so
 * that a value held in an int is held in 16 bits, as the Win16 build of
 * WDMWAV16.DRV holds it (src/mk/gui.mk). The host compiler still promotes
 * to its own 32-bit int, so that build catches storage, not promotion;
 * wkmix.c widens every operand to WK_MIX_U32 or WK_MIX_S32 before its
 * arithmetic, and qa/wkmix_alter.py holds it to types of spelled-out width.
 * Each failed check prints "FAIL <check> (line N)"; qa/wkmix_alter.py
 * reads that.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define _DEFAULT_SOURCE
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../mmdrv/wkmix.h"
#include "../mmdrv/wavepcm.h"

#ifdef WK_MIX_TEST_INT16
#define BUILD "wkmix16_test"
#else
#define BUILD "wkmix_test"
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

/* A reproducible pseudo-random sequence (a 32-bit LCG). */
static uint32_t seed = 12345;
static uint32_t next(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* floor((s * g + 32768) / 65536), the record's rounding, in floating
 * point, where every value here is exact. */
static long reference(long s, uint32_t g)
{
    return (long)floor(((double)s * (double)g + 32768.0) / 65536.0);
}

static void gainOf(WK_MIX_GAIN *g, uint32_t left, uint32_t right)
{
    g->Left = left;
    g->Right = right;
}

static void put16(unsigned char *p, long v)
{
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
}

static long get16(const unsigned char *p)
{
    long v = (long)p[0] | ((long)p[1] << 8);
    return v >= 32768 ? v - 65536 : v;
}

static void taper(void)
{
    unsigned k;
    long v;
    int within = 1, ends = 1, rises = 1, decibels = 1, interpolation = 1;
    uint32_t last = 0;
    for (k = 0; k <= 256; ++k) {
        double want = 65536.0 * pow(10.0, -3.0 * (256.0 - k) / 256.0);
        if (fabs((double)WkMixTaperTable[k] - want) > 1.0) within = 0;
    }
    CHECK("taper table", within && WkMixTaperTable[256] == 65536);
    CHECK("taper ends", WkMixTaper(0xffff) == 65536 && WkMixTaper(0) == 0);
    for (k = 1; k < 256; ++k)
        if (WkMixTaper((unsigned short)(k << 8)) != WkMixTaperTable[k]) ends = 0;
    CHECK("taper ends", ends);
    for (v = 1; v <= 0xfffe; ++v) {
        uint32_t t = WkMixTaper((unsigned short)v), i = (uint32_t)v >> 8, f = (uint32_t)v & 0xff;
        uint32_t want = WkMixTaperTable[i] + (((WkMixTaperTable[i + 1] - WkMixTaperTable[i]) * f + 128) >> 8);
        double ideal = 65536.0 * pow(10.0, -3.0 * (1.0 - (double)v / 65536.0));
        if (t != want) interpolation = 0;
        if (t < last || t >= 65536) rises = 0;
        /* Linear in decibels: within the rounding of a step at the low
         * end, within 0.01 dB above it. */
        if (fabs((double)t - ideal) > 1.5 && fabs(20.0 * log10((double)t / ideal)) > 0.01) decibels = 0;
        last = t;
    }
    CHECK("taper interpolation", interpolation);
    CHECK("taper rises", rises);
    CHECK("taper decibels", decibels);
    /* A value of 1 is about -60 dB. */
    CHECK("taper decibels", fabs(20.0 * log10(WkMixTaper(1) / 65536.0) + 60.0) < 0.1);
}

static void mul(void)
{
    static const uint32_t edge[] = {0, 1, 2, 255, 256, 32767, 32768, 32769, 65534, 65535, 65536};
    unsigned i;
    int unity = 1;
    for (i = 0; i < sizeof(edge) / sizeof(edge[0]); ++i)
        if (WkMixMul(65536, edge[i]) != edge[i] || WkMixMul(edge[i], 65536) != edge[i] ||
            WkMixMul(0, edge[i]) != 0)
            unity = 0;
    CHECK("mul edges", unity);
    CHECK("mul edges", WkMixMul(65535, 65535) == 65534);
    CHECK("mul edges", WkMixMul(32768, 32768) == 16384 && WkMixMul(1, 1) == 0 && WkMixMul(1, 32768) == 1);
    CHECK("mul edges", WkMixMul(65535, 1) == 1 && WkMixMul(46341, 46341) == 32768);
    for (i = 0; i < 10000; ++i) {
        uint32_t a = next() % 65536, b = next() % 65536;
        if (WkMixMul(a, b) != (uint32_t)(((uint64_t)a * b + 32768) >> 16)) unity = 0;
    }
    CHECK("mul edges", unity);
}

static void gain(void)
{
    WK_MIX_GAIN g;
    uint32_t i;
    int same = 1;
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0xffffffffUL, 0, &g);
    CHECK("unity", g.Left == 65536 && g.Right == 65536);
    for (i = 0; i < 2000; ++i) {
        uint32_t m = next() | (next() << 16), w = next() | (next() << 16), s = next() | (next() << 16);
        uint32_t left, right;
        WkMixGain(m, w, s, 0, &g);
        left = WkMixMul(WkMixMul(WkMixTaper((unsigned short)(m & 0xffff)), WkMixTaper((unsigned short)(w & 0xffff))),
                        WkMixTaper((unsigned short)(s & 0xffff)));
        right = WkMixMul(WkMixMul(WkMixTaper((unsigned short)(m >> 16)), WkMixTaper((unsigned short)(w >> 16))),
                         WkMixTaper((unsigned short)(s >> 16)));
        if (g.Left != left || g.Right != right) same = 0;
    }
    CHECK("gain", same);
    /* Left from the low words, right from the high words. */
    WkMixGain(0x0000ffffUL, 0xffffffffUL, 0xffffffffUL, 0, &g);
    CHECK("gain", g.Left == 65536 && g.Right == 0);
    WkMixGain(0xffffffffUL, 0xffff0000UL, 0xffffffffUL, 0, &g);
    CHECK("gain", g.Left == 0 && g.Right == 65536);
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0x8000ffffUL, 0, &g);
    CHECK("gain", g.Left == 65536 && g.Right == WkMixTaper(0x8000));
    WkMixGain(0x8000ffffUL, 0xffff8000UL, 0xffffffffUL, 0, &g);
    CHECK("gain", g.Left == WkMixTaper(0x8000) && g.Right == WkMixTaper(0x8000));
    WkMixGain(0x80008000UL, 0x80008000UL, 0x80008000UL, 0, &g);
    CHECK("gain", g.Left == WkMixMul(WkMixMul(WkMixTaper(0x8000), WkMixTaper(0x8000)), WkMixTaper(0x8000)));
    /* Any mute bit silences both channels. */
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0xffffffffUL, 1, &g);
    CHECK("mute", g.Left == 0 && g.Right == 0);
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0xffffffffUL, 2, &g);
    CHECK("mute", g.Left == 0 && g.Right == 0);
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0xffffffffUL, 3, &g);
    CHECK("mute", g.Left == 0 && g.Right == 0);
}

/* Unity leaves every format byte for byte; so does a packet's partial
 * frame at any gain. */
/* A write to the read-only page of the unity check ends the test with
 * that check failed. */
static void readOnlyWritten(int sig)
{
    static const char text[] = BUILD ": FAIL unity (line 0): a packet at unity was written to\n";
    (void)sig;
    if (write(2, text, sizeof(text) - 1) < 0) _exit(1);
    _exit(1);
}

static void unity(void)
{
    static const unsigned short formats[4][2] = {{16, 2}, {16, 1}, {8, 2}, {8, 1}};
    unsigned char data[1024], copy[1024];
    WK_MIX_GAIN g;
    unsigned i, f;
    int same = 1, partial = 1;
    for (i = 0; i < sizeof(data); ++i) data[i] = (unsigned char)next();
    memcpy(copy, data, sizeof(data));
    gainOf(&g, 65536, 65536);
    for (f = 0; f < 4; ++f) {
        WkMixScale(data, sizeof(data), formats[f][0], formats[f][1], &g);
        if (memcmp(data, copy, sizeof(data))) same = 0;
    }
    CHECK("unity", same);
    /* 16-bit stereo, 7 bytes: one frame, the 3 bytes after it untouched. */
    gainOf(&g, 30000, 30000);
    WkMixScale(data, 7, 16, 2, &g);
    if (memcmp(data + 4, copy + 4, sizeof(data) - 4)) partial = 0;
    memcpy(data, copy, sizeof(data));
    WkMixScale(data, 3, 8, 2, &g);
    if (memcmp(data + 2, copy + 2, sizeof(data) - 2)) partial = 0;
    memcpy(data, copy, sizeof(data));
    WkMixScale(data, 1, 16, 1, &g);
    if (memcmp(data, copy, sizeof(data))) partial = 0;
    CHECK("partial frame", partial);
    /* A format the core does not write is left alone. */
    memcpy(data, copy, sizeof(data));
    WkMixScale(data, sizeof(data), 24, 2, &g);
    WkMixScale(data, sizeof(data), 16, 3, &g);
    CHECK("partial frame", !memcmp(data, copy, sizeof(data)));
}

/* Every 16-bit sample, scaled by WkMixScale and by WkMixAdd, against the
 * floating-point reference, for a set of gains. */
static void rounding(void)
{
    static const uint32_t gains[] = {0, 1, 2, 3, 255, 256, 257, 4095, 32767, 32768, 32769,
                                     46341, 50000, 65534, 65535, 65536};
    static unsigned char data[65536 * 2];
    static short frames[65536 * 2];
    static WK_MIX_S32 acc[65536 * 2];
    unsigned i;
    long s;
    int scaled = 1, added = 1;
    for (i = 0; i < sizeof(gains) / sizeof(gains[0]); ++i) {
        WK_MIX_GAIN g;
        uint32_t gl = gains[i], gr = gains[(i + 5) % (sizeof(gains) / sizeof(gains[0]))];
        for (s = -32768; s <= 32767; ++s) put16(data + 2 * (s + 32768), s);
        gainOf(&g, gl, 0);
        WkMixScale(data, sizeof(data), 16, 1, &g);
        for (s = -32768; s <= 32767; ++s)
            if (get16(data + 2 * (s + 32768)) != reference(s, gl)) scaled = 0;
        for (s = -32768; s <= 32767; ++s) {
            frames[2 * (s + 32768)] = (short)s;
            frames[2 * (s + 32768) + 1] = (short)(-1 - s);
            acc[2 * (s + 32768)] = 7;
            acc[2 * (s + 32768) + 1] = -7;
        }
        gainOf(&g, gl, gr);
        WkMixAdd(acc, frames, 65536, &g);
        for (s = -32768; s <= 32767; ++s)
            if (acc[2 * (s + 32768)] != 7 + reference(s, gl) || acc[2 * (s + 32768) + 1] != -7 + reference(-1 - s, gr))
                added = 0;
    }
    CHECK("rounding", scaled);
    CHECK("rounding", added);
    /* Half rounds up, on both sides of zero. */
    CHECK("rounding", reference(-1, 32768) == 0 && reference(1, 32768) == 1 && reference(-3, 16384) == -1 &&
                      reference(-3, 32768) == -1);
}

/* WkMixScale on 8-bit and mono data: the 8-bit sample widened and narrowed
 * as wavepcm.c does, mono taking the left gain. */
static void formats(void)
{
    unsigned char data[512], copy[512];
    WK_MIX_GAIN g;
    unsigned i;
    int stereo8 = 1, mono8 = 1, mono16 = 1, stereo16 = 1, oneSide = 1;
    for (i = 0; i < sizeof(data); ++i) data[i] = (unsigned char)i;
    memcpy(copy, data, sizeof(data));
    gainOf(&g, 20000, 50000);
    WkMixScale(data, sizeof(data), 8, 2, &g);
    for (i = 0; i < sizeof(data); ++i) {
        long w = reference(((long)copy[i] - 128) * 256, (i & 1) ? 50000 : 20000);
        if (data[i] != (unsigned char)((w + 32768) >> 8)) stereo8 = 0;
    }
    memcpy(data, copy, sizeof(data));
    WkMixScale(data, sizeof(data), 8, 1, &g);
    for (i = 0; i < sizeof(data); ++i) {
        long w = reference(((long)copy[i] - 128) * 256, 20000);
        if (data[i] != (unsigned char)((w + 32768) >> 8)) mono8 = 0;
    }
    memcpy(data, copy, sizeof(data));
    WkMixScale(data, sizeof(data), 16, 1, &g);
    for (i = 0; i + 1 < sizeof(data); i += 2)
        if (get16(data + i) != reference(get16(copy + i), 20000)) mono16 = 0;
    memcpy(data, copy, sizeof(data));
    WkMixScale(data, sizeof(data), 16, 2, &g);
    for (i = 0; i + 1 < sizeof(data); i += 2)
        if (get16(data + i) != reference(get16(copy + i), (i & 2) ? 50000 : 20000)) stereo16 = 0;
    /* One channel at unity, the other not: both still applied. */
    memcpy(data, copy, sizeof(data));
    gainOf(&g, 65536, 1000);
    WkMixScale(data, sizeof(data), 16, 2, &g);
    for (i = 0; i + 1 < sizeof(data); i += 2)
        if (get16(data + i) != reference(get16(copy + i), (i & 2) ? 1000 : 65536)) oneSide = 0;
    memcpy(data, copy, sizeof(data));
    gainOf(&g, 1000, 65536);
    WkMixScale(data, sizeof(data), 8, 2, &g);
    for (i = 0; i < sizeof(data); ++i)
        if ((i & 1) ? data[i] != copy[i] : data[i] != (unsigned char)((reference(((long)copy[i] - 128) * 256, 1000) + 32768) >> 8))
            oneSide = 0;
    /* Mono at a right gain of unity still takes the left. */
    memcpy(data, copy, sizeof(data));
    WkMixScale(data, sizeof(data), 16, 1, &g);
    for (i = 0; i + 1 < sizeof(data); i += 2)
        if (get16(data + i) != reference(get16(copy + i), 1000)) oneSide = 0;
    CHECK("scale formats", stereo8);
    CHECK("scale formats", mono8);
    CHECK("scale formats", mono16);
    CHECK("scale formats", stereo16);
    CHECK("scale formats", oneSide);
}

/* WkMixOut against wavepcm.c's writeFrame: WkPcmConvert at equal rates and
 * full volume writes each 16-bit stereo frame as it reads it, holding none,
 * so it is given the frames WkMixOut writes. */
static void outputs(void)
{
    static const unsigned short formats[4][2] = {{16, 2}, {16, 1}, {8, 2}, {8, 1}};
    enum { FRAMES = 4096 };
    static WK_MIX_S32 acc[2 * (FRAMES + 1)];
    static unsigned char stereo[4 * (FRAMES + 1)], mine[4 * FRAMES + 4], theirs[4 * (FRAMES + 1)];
    unsigned i, f;
    int same = 1, sizes = 1;
    for (i = 0; i <= FRAMES; ++i) {
        /* Odd sums of both signs, the ends, and values past them. */
        long l = (long)(next() % 70000) - 35000, r = (long)(next() % 70000) - 35000;
        if (i < 8) { l = i & 1 ? 32767 : -32768; r = i & 2 ? -32768 : 32767; }
        if (i >= 8 && i < 16) { l = -(long)i; r = (long)i - 17; }
        acc[2 * i] = l;
        acc[2 * i + 1] = r;
    }
    /* The oracle's input is written here, saturated, not by WkMixOut. */
    for (i = 0; i <= FRAMES; ++i) {
        long l = acc[2 * i] > 32767 ? 32767 : acc[2 * i] < -32768 ? -32768 : acc[2 * i];
        long r = acc[2 * i + 1] > 32767 ? 32767 : acc[2 * i + 1] < -32768 ? -32768 : acc[2 * i + 1];
        put16(stereo + 4 * i, l);
        put16(stereo + 4 * i + 2, r);
    }
    for (f = 0; f < 4; ++f) {
        WAVEFMT sf, df;
        RESAMPLER rs;
        WK_PCM_U32 used = 4 * FRAMES, made, n, expected;
        memset(&sf, 0, sizeof(sf));
        sf.wFormatTag = 1;
        sf.nChannels = 2;
        sf.wBitsPerSample = 16;
        sf.nBlockAlign = 4;
        sf.nSamplesPerSec = 48000;
        df = sf;
        df.nChannels = formats[f][1];
        df.wBitsPerSample = formats[f][0];
        df.nBlockAlign = (unsigned short)(formats[f][0] / 8 * formats[f][1]);
        WkPcmReset(&rs, 48000, 48000);
        made = WkPcmConvert(&rs, stereo, &used, &sf, theirs, sizeof(theirs), &df, 0xffffffffUL);
        memset(mine, 0xa5, sizeof(mine));
        n = WkMixOut(mine, acc, FRAMES, formats[f][0], formats[f][1]);
        expected = (WK_PCM_U32)FRAMES * df.nBlockAlign;
        if (n != expected || made != expected) sizes = 0;
        if (memcmp(mine, theirs, expected)) same = 0;
        if (mine[expected] != 0xa5) sizes = 0;
    }
    CHECK("out formats", same);
    CHECK("out formats", sizes);
    memset(mine, 0xa5, sizeof(mine));
    CHECK("out formats", WkMixOut(mine, acc, 4, 24, 2) == 0 && WkMixOut(mine, acc, 4, 16, 0) == 0 &&
                         WkMixOut(mine, acc, 0, 16, 2) == 0 && mine[0] == 0xa5);
}

/* 24 clients at full scale, the most WDMWAV16.DRV mixes: the accumulator
 * holds the sum, and the output saturates at both ends. */
static void saturation(void)
{
    static short high[2 * 64], low[2 * 64];
    static WK_MIX_S32 acc[2 * 64];
    unsigned char out[4 * 64];
    WK_MIX_GAIN g;
    unsigned i, c;
    int held = 1, clipped = 1;
    for (i = 0; i < 64; ++i) {
        high[2 * i] = 32767;
        high[2 * i + 1] = -32768;
        low[2 * i] = -32768;
        low[2 * i + 1] = 32767;
    }
    gainOf(&g, 65536, 65536);
    memset(acc, 0, sizeof(acc));
    for (c = 0; c < 24; ++c) WkMixAdd(acc, high, 64, &g);
    for (i = 0; i < 64; ++i)
        if (acc[2 * i] != 24L * 32767 || acc[2 * i + 1] != -24L * 32768) held = 0;
    WkMixOut(out, acc, 64, 16, 2);
    for (i = 0; i < 64; ++i)
        if (get16(out + 4 * i) != 32767 || get16(out + 4 * i + 2) != -32768) clipped = 0;
    WkMixOut(out, acc, 64, 8, 2);
    for (i = 0; i < 64; ++i)
        if (out[2 * i] != 255 || out[2 * i + 1] != 0) clipped = 0;
    memset(acc, 0, sizeof(acc));
    for (c = 0; c < 24; ++c) WkMixAdd(acc, low, 64, &g);
    WkMixOut(out, acc, 64, 16, 1);
    for (i = 0; i < 64; ++i)
        if (get16(out + 2 * i) != 0) clipped = 0;
    WkMixOut(out, acc, 64, 16, 2);
    for (i = 0; i < 64; ++i)
        if (get16(out + 4 * i) != -32768 || get16(out + 4 * i + 2) != 32767) clipped = 0;
    CHECK("saturation", held);
    CHECK("saturation", clipped);
}

/* A muted or silent client adds nothing; one silent channel leaves the
 * other's contribution. */
static void silent(void)
{
    short a[2 * 32], b[2 * 32];
    WK_MIX_S32 acc[2 * 32], alone[2 * 32];
    unsigned char data[128];
    WK_MIX_GAIN g, full;
    unsigned i;
    int nothing = 1, side = 1, muted = 1;
    for (i = 0; i < 64; ++i) {
        a[i] = (short)(next() & 0xffff);
        b[i] = (short)(next() & 0xffff);
    }
    gainOf(&full, 40000, 50000);
    memset(alone, 0, sizeof(alone));
    WkMixAdd(alone, a, 32, &full);
    memcpy(acc, alone, sizeof(acc));
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0, 0, &g);
    WkMixAdd(acc, b, 32, &g);
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0xffffffffUL, 2, &g);
    WkMixAdd(acc, b, 32, &g);
    gainOf(&g, 65536, 65536);
    WkMixAdd(acc, b, 0, &g);
    if (memcmp(acc, alone, sizeof(acc))) nothing = 0;
    memset(acc, 0, sizeof(acc));
    gainOf(&g, 0, 65536);
    WkMixAdd(acc, a, 32, &g);
    for (i = 0; i < 32; ++i)
        if (acc[2 * i] != 0 || acc[2 * i + 1] != a[2 * i + 1]) side = 0;
    memset(acc, 0, sizeof(acc));
    gainOf(&g, 65536, 0);
    WkMixAdd(acc, a, 32, &g);
    for (i = 0; i < 32; ++i)
        if (acc[2 * i] != a[2 * i] || acc[2 * i + 1] != 0) side = 0;
    for (i = 0; i < sizeof(data); ++i) data[i] = (unsigned char)next();
    WkMixGain(0xffffffffUL, 0xffffffffUL, 0xffffffffUL, 1, &g);
    WkMixScale(data, 64, 16, 2, &g);
    WkMixScale(data + 64, 64, 8, 1, &g);
    for (i = 0; i < 64; ++i)
        if (data[i] != 0 || data[64 + i] != 128) muted = 0;
    CHECK("silent client", nothing);
    CHECK("silent client", side);
    CHECK("mute", muted);
}

/* At unity the packet is not touched at all (record 0181, section 4.3:
 * WkMixScale returns at once): a read-only page stays unwritten. Run
 * last, since a write ends the test. */
static void untouched(void)
{
    static const unsigned short formats[4][2] = {{16, 2}, {16, 1}, {8, 2}, {8, 1}};
    WK_MIX_GAIN g;
    unsigned f;
    long page = sysconf(_SC_PAGESIZE);
    unsigned char *ro = mmap(NULL, (size_t)page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    struct sigaction sa, old;
    int ok = ro != MAP_FAILED;
    if (ok) {
        memset(ro, 0x5a, (size_t)page);
        ok = !mprotect(ro, (size_t)page, PROT_READ);
    }
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = readOnlyWritten;
    sigaction(SIGSEGV, &sa, &old);
    sigaction(SIGBUS, &sa, NULL);
    if (ok) {
        gainOf(&g, 65536, 65536);
        for (f = 0; f < 4; ++f) WkMixScale(ro, (WK_MIX_U32)page, formats[f][0], formats[f][1], &g);
        gainOf(&g, 65536, 1000);
        WkMixScale(ro, (WK_MIX_U32)page, 16, 1, &g);
        WkMixScale(ro, (WK_MIX_U32)page, 8, 1, &g);
    }
    sigaction(SIGSEGV, &old, NULL);
    signal(SIGBUS, SIG_DFL);
    if (ro != MAP_FAILED) munmap(ro, (size_t)page);
    CHECK("unity", ok);
}

int main(void)
{
    taper();
    mul();
    gain();
    unity();
    rounding();
    formats();
    outputs();
    saturation();
    silent();
    untouched();
    if (failures) {
        fprintf(stderr, BUILD ": %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf(BUILD ": %d checks passed\n", checks);
    return 0;
}
