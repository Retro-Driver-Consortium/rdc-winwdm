/* Where a kernel thread keeps its count of critical regions, found by
 * watching a thread enter and leave them (record 0194). Pure: the caller
 * gives the thread, the two calls and room for two bytes for each one read.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_APCFIND_H
#define WH_APCFIND_H

/* Every known kernel keeps it below here, inside its thread object. */
#define WH_APC_BYTES 0x1c0

static __inline unsigned long whApcDword(const volatile unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

/* The one place that goes down by one at each entry and up by one at each
 * exit, through eight changes of depth. Other fields of a running thread
 * change too, but none follows this. Two such places, or none, find nothing.
 * The count is 0 or, in a thread the system started inside a region, -1.
 * WIDTH, 1 or 4 bytes, is the release's: a byte of -1 among bytes of ff
 * could not be told from a dword. */
static __inline int WhApcFind(const volatile unsigned char *thread, void (*enter)(void), void (*leave)(void),
                              unsigned width, unsigned char *before, unsigned char *follows, WH_APC_ID *found)
{
    static const signed char steps[8] = { 1, 1, -1, 1, 1, -1, -1, -1 };
    unsigned i, step, places = 0;
    int depth = 0;
    for (i = 0; i < WH_APC_BYTES; ++i) {
        before[i] = thread[i];
        follows[i] = 0;
    }
    for (i = 0; i + width <= WH_APC_BYTES; i += width) {
        unsigned long value = width == 4 ? whApcDword(before + i) : before[i];
        follows[i] = (unsigned char)(!value || value == (width == 4 ? 0xffffffffUL : 0xffUL));
    }
    for (step = 0; step < 8; ++step) {
        if (steps[step] > 0) enter(); else leave();
        depth += steps[step];
        for (i = 0; i + width <= WH_APC_BYTES; i += width)
            if (width == 4 ? whApcDword(thread + i) != ((whApcDword(before + i) - (unsigned long)depth) & 0xffffffffUL) :
                             thread[i] != (unsigned char)(before[i] - depth)) follows[i] = 0;
    }
    for (i = 0; i < WH_APC_BYTES; ++i) {
        if (!follows[i]) continue;
        ++places;
        found->Offset = i;
    }
    if (places != 1) return 0;
    found->Stamp = found->Checksum = 0;
    found->Width = (unsigned char)width;
    return 1;
}

#endif
