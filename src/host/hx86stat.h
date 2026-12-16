/* x86 interlocked statistic addition, including on a 386.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HX86STAT_H
#define WINWDM_HX86STAT_H

/* The x86 statistic ABI interlocks each half for concurrent increments.
 * A carry may be in flight between the two stores. */
static __inline void WhAddLargeStatistic(PLARGE_INTEGER addend, ULONG increment,
                                         LONG (*fetchAdd)(volatile LONG *, LONG))
{
    ULONG old = (ULONG)fetchAdd((volatile LONG *)&addend->LowPart, (LONG)increment);
    if (old + increment < old)
        (void)fetchAdd(&addend->HighPart, 1);
}

#endif
