/* Thread-time fields read from identified kernel images; record 0040, 4.5.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_RUNTIME_H
#define WH_RUNTIME_H

/* No documented service of these kernels returns thread times to a driver.
 * Facts from each image's ThreadTimes case, not an inferred KTHREAD layout.
 * The image hashes and RVAs are in wdm-120-s6.md and record 0098.
 * Unknown identities and NT 3.1's differently represented times leave
 * the export unavailable. */
static ULONG WhRuntimeOffset(ULONG stamp, ULONG checksum)
{
    static const struct { ULONG Stamp, Checksum, Kernel; } known[] = {
        { 0x2e6a07f7, 0x000bcfce, 0x030 },
        { 0x2e6a0826, 0x000bc81d, 0x030 },
        { 0x2fc653bc, 0x000cec3e, 0x138 },
        { 0x2fc653e6, 0x000cb271, 0x138 },
        { 0x3255a915, 0x000d90d0, 0x138 },
        { 0x3255a937, 0x000e76ab, 0x138 },
        { 0x37e80077, 0x000f52df, 0x138 },
        { 0x37e8005b, 0x000e5e5d, 0x138 }
    };
    ULONG i;
    for (i = 0; i < sizeof(known) / sizeof(known[0]); ++i)
        if (known[i].Stamp == stamp && known[i].Checksum == checksum) return known[i].Kernel;
    return 0;
}

static ULONG WhRuntimeRead(PVOID thread, ULONG offset, PULONG user)
{
    volatile ULONG *times = (volatile ULONG *)((PUCHAR)thread + offset);
    /* The two counters are tick counts. The ThreadTimes case multiplies
     * each by the value returned by KeQueryTimeIncrement to produce its
     * 100 ns values. Reading a
     * running thread is a snapshot; no counter of a current tick is added. */
    if (user) *user = times[1];
    return times[0];
}
#endif
