/* Interrupt-time arithmetic for native NT tick counts.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HCLOCK_H
#define WINWDM_HCLOCK_H

/* NT 3.1 returns 32 bits. Pack the wrap count and the sampled half of the
 * low word into one store so a high-IRQL caller can read it during publish. */
static __inline ULONG WhTickAnchor(ULONG anchor, ULONG previous, ULONG tick)
{
    ULONG wraps = (anchor & 0x7fffffffUL) + (tick < previous);
    return (wraps & 0x7fffffffUL) | (tick & 0x80000000UL);
}

static __inline ULONGLONG WhExtendedTicks(ULONG anchor, ULONG tick)
{
    ULONG base = anchor & 0x80000000UL;
    return ((ULONGLONG)(anchor & 0x7fffffffUL) << 32) + base + (ULONG)(tick - base);
}

static volatile ULONG tickAnchor;
static ULONG previousTick;
static volatile KSYSTEM_TIME hostTickCount;

static void tickUpdate(void)
{
    LARGE_INTEGER now;
    LONG high;
    KeQueryTickCount(&now);
    tickAnchor = WhTickAnchor(tickAnchor, previousTick, now.LowPart);
    previousTick = now.LowPart;
    high = WhNtVersion == 0x0310 ? (LONG)(tickAnchor & 0x7fffffffUL) : now.HighPart;
    if (high == hostTickCount.High1Time) {
        hostTickCount.LowPart = now.LowPart;
    } else {
        /* An interrupt reader on this CPU cannot wait for a preempted
         * DPC to finish publishing both copies of the high word. */
        unsigned long flags = WkCcSaveDisable();
        hostTickCount.High2Time = high;
        hostTickCount.LowPart = now.LowPart;
        hostTickCount.High1Time = high;
        WkCcRestore(flags);
    }
}

static ULONGLONG NTAPI keQueryInterruptTime(void)
{
    LARGE_INTEGER now;
    ULONG anchor = tickAnchor;
    KeQueryTickCount(&now);
    return (WhNtVersion == 0x0310 ?
        WhExtendedTicks(anchor, now.LowPart) : (ULONGLONG)now.QuadPart) * KeQueryTimeIncrement();
}

#endif
