/* The host test of qa/stream_pattern.h, the frame pattern WKSTRM.SYS writes
 * and the sentinels STRMTEST.EXE puts around each buffer (design record
 * 0033, section 8, step 6): a frame read back as its number at every
 * length; a change of any one byte found at its offset, or, in the number,
 * at the complement; frames fewer than 256 apart differing at every offset
 * from 8 on; two bytes exchanged found; a frame too short refused; each
 * sentinel byte's change found, and a sentinel of another seed. make check
 * runs it (src/mk/gui.mk).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "stream_pattern.h"

static unsigned long checks, failures;
static unsigned char frame[WKSP_FRAME_BYTES + 16], other[WKSP_FRAME_BYTES + 16];

static void check(int ok, const char *what, unsigned long a, unsigned long b)
{
    ++checks;
    if (!ok) {
        ++failures;
        if (failures <= 20) printf("FAIL %s (%lu, %lu)\n", what, a, b);
    }
}

static void roundTrips(void)
{
    static const unsigned long frames[] = { 0, 1, 2, 255, 256, 1000, 123456, 0x7fffffffUL, 0xffffffffUL };
    static const unsigned long lengths[] = { 8, 9, 100, 255, 256, 257, 4095, 4096, 4097, WKSP_FRAME_BYTES };
    unsigned i, j;
    for (i = 0; i < sizeof(frames) / sizeof(frames[0]); ++i)
        for (j = 0; j < sizeof(lengths) / sizeof(lengths[0]); ++j) {
            unsigned long got = 0xdeadUL;
            long bad;
            wkspFill(frame, lengths[j], frames[i]);
            bad = wkspCheck(frame, lengths[j], &got);
            check(bad == WKSP_GOOD, "a frame reads back", frames[i], lengths[j]);
            check(got == frames[i], "a frame's number reads back", frames[i], got);
        }
}

static void oneByteChanged(void)
{
    static const unsigned long frames[] = { 0, 7, 0xffffffffUL };
    unsigned long n = 1200, i, got;
    unsigned f;
    for (f = 0; f < sizeof(frames) / sizeof(frames[0]); ++f)
        for (i = 0; i < n; ++i) {
            long bad;
            wkspFill(frame, n, frames[f]);
            frame[i] ^= (unsigned char)(1u << (i % 8));
            got = 0;
            bad = wkspCheck(frame, n, &got);
            if (i < 4) check(bad >= 4 && bad < 8, "a change of the number found at its complement", i, (unsigned long)bad);
            else check(bad == (long)i, "a change found at its offset", i, (unsigned long)bad);
        }
    /* The last byte of the longest frame. */
    wkspFill(frame, WKSP_FRAME_BYTES, 3);
    frame[WKSP_FRAME_BYTES - 1] ^= 0x80;
    check(wkspCheck(frame, WKSP_FRAME_BYTES, &got) == (long)(WKSP_FRAME_BYTES - 1), "the last byte's change found", 0, 0);
}

static void framesDiffer(void)
{
    unsigned long k, i, same = 0;
    wkspFill(frame, WKSP_FRAME_BYTES, 500);
    for (k = 1; k < 256; ++k) {
        wkspFill(other, WKSP_FRAME_BYTES, 500 + k);
        for (i = 8; i < WKSP_FRAME_BYTES; ++i)
            if (frame[i] == other[i]) ++same;
    }
    check(same == 0, "frames fewer than 256 apart differ at every offset from 8 on", same, 0);
    wkspFill(other, WKSP_FRAME_BYTES, 501);
    check(memcmp(frame, other, 8) != 0, "two frames' numbers differ", 0, 0);
}

static void bytesExchanged(void)
{
    unsigned long i, missed = 0, got;
    for (i = 8; i + 1 < 2000; ++i) {
        unsigned char t;
        wkspFill(frame, 2000, 42);
        t = frame[i];
        frame[i] = frame[i + 1];
        frame[i + 1] = t;
        if (wkspCheck(frame, 2000, &got) != (long)i) ++missed;
    }
    check(missed == 0, "two neighbouring bytes exchanged found at the first", missed, 0);
}

static void tooShort(void)
{
    unsigned long n, got;
    wkspFill(frame, 16, 9);
    for (n = 0; n < 8; ++n) check(wkspCheck(frame, n, &got) == 0, "a frame too short refused", n, 0);
}

static void guards(void)
{
    unsigned char g[WKSP_GUARD_BYTES];
    unsigned long seed, i;
    for (seed = 0; seed < 300; seed += 37) {
        wkspGuardSet(g, seed);
        check(wkspGuardCheck(g, seed) == WKSP_GOOD, "a sentinel reads back", seed, 0);
        check(wkspGuardCheck(g, seed + 1) != WKSP_GOOD, "a sentinel of another seed found", seed, 0);
        for (i = 0; i < WKSP_GUARD_BYTES; ++i) {
            wkspGuardSet(g, seed);
            g[i] ^= 0x10;
            check(wkspGuardCheck(g, seed) == (long)i, "a sentinel's change found at its offset", seed, i);
        }
    }
}

int main(void)
{
    roundTrips();
    oneByteChanged();
    framesDiffer();
    bytesExchanged();
    tooShort();
    guards();
    printf("stream_pattern_test: %lu checks, %lu failed\n", checks, failures);
    return failures ? 1 : 0;
}
