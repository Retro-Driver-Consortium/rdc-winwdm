/* stream_pattern.h - what WKSTRM.SYS (qa/stream_mini.c) puts in a frame and
 * what STRMTEST.EXE (qa/stream_client.c) checks around it (design record
 * 0033, section 8, step 6): the counted pattern of a frame and the sentinel
 * bytes a client puts before and after each buffer. Pure C with no header
 * of any system, so that the minidriver (MSVC 6.0), the client (Open Watcom)
 * and the host test (qa/stream_pattern_test.c) compile the same lines.
 *
 * A frame of n bytes, number f (counted from 0 by the minidriver for each
 * stream it opens): bytes 0 to 3 f, little-endian; bytes 4 to 7 its
 * complement; byte i, from 8 on, the low byte of f * 31 + i * 7 + (i >> 8),
 * so that two frames fewer than 256 apart differ at every offset from 8 on,
 * and a byte moved to another offset is seen.
 *
 * The format both sides name: a major format and a sub-format of this
 * project's own (the GUIDs below), specifier KSDATAFORMAT_SPECIFIER_NONE,
 * sample size WKSP_FRAME_BYTES.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef STREAM_PATTERN_H
#define STREAM_PATTERN_H

#define WKSP_HELD_GUID 0x2a58f952, 0x029b, 0x4321, {0x99, 0x08, 0x86, 0x5e, 0xd0, 0x79, 0x42, 0x73}

#if defined(__GNUC__)
#define WKSP_FN static inline
#else
#define WKSP_FN static __inline
#endif

/* The frame: two pages and a part, so that a frame crosses page bounds at
 * every offset a client puts it at. */
#define WKSP_FRAME_BYTES 9000UL
#define WKSP_LARGE_FRAME_BYTES 614400UL
/* The sentinel bytes a client puts on each side of a buffer. */
#define WKSP_GUARD_BYTES 32UL
/* No byte is bad: the answer of wkspCheck and wkspGuardCheck. */
#define WKSP_GOOD (-1L)

/* The format's GUIDs, as the bytes of a GUID's Data1, Data2, Data3, Data4. */
#define WKSP_MAJOR_GUID 0x7a1c5e01UL, 0x3b2d, 0x4a6e, { 0x91, 0x0f, 0x57, 0x4b, 0x53, 0x54, 0x52, 0x4d }
#define WKSP_SUB_GUID   0x7a1c5e02UL, 0x3b2d, 0x4a6e, { 0x91, 0x0f, 0x57, 0x4b, 0x53, 0x54, 0x52, 0x4d }

WKSP_FN unsigned char wkspByte(unsigned long frame, unsigned long i)
{
    if (i < 4) return (unsigned char)(frame >> (8 * i));
    if (i < 8) return (unsigned char)(~frame >> (8 * (i - 4)));
    return (unsigned char)(frame * 31UL + i * 7UL + (i >> 8));
}

/* Frame number frame into the bytes [0, n). */
WKSP_FN void wkspFill(unsigned char *p, unsigned long n, unsigned long frame)
{
    unsigned long i;
    for (i = 0; i < n; ++i) p[i] = wkspByte(frame, i);
}

/* The frame in [0, n): WKSP_GOOD with *frame its number, else the offset
 * of the first byte that is not the pattern: 0 for a frame too short to
 * carry its number, 4 to 7 where its number and complement disagree. */
WKSP_FN long wkspCheck(const unsigned char *p, unsigned long n, unsigned long *frame)
{
    unsigned long f, i;
    if (n < 8) return 0;
    f = (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
    for (i = 4; i < n; ++i)
        if (p[i] != wkspByte(f, i)) return (long)i;
    *frame = f;
    return WKSP_GOOD;
}

WKSP_FN unsigned char wkspGuardByte(unsigned long seed, unsigned long i)
{
    return (unsigned char)(0xa5U ^ (unsigned char)(seed + i * 13UL));
}

/* WKSP_GUARD_BYTES sentinel bytes into [0, WKSP_GUARD_BYTES), seeded. */
WKSP_FN void wkspGuardSet(unsigned char *p, unsigned long seed)
{
    unsigned long i;
    for (i = 0; i < WKSP_GUARD_BYTES; ++i) p[i] = wkspGuardByte(seed, i);
}

/* WKSP_GOOD when the sentinels are as set, else the offset of the first changed. */
WKSP_FN long wkspGuardCheck(const unsigned char *p, unsigned long seed)
{
    unsigned long i;
    for (i = 0; i < WKSP_GUARD_BYTES; ++i)
        if (p[i] != wkspGuardByte(seed, i)) return (long)i;
    return WKSP_GOOD;
}

#endif
