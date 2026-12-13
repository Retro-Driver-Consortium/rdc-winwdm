/* x86 interlocked statistic addition, including on a 386.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HX86STAT_H
#define WINWDM_HX86STAT_H

/* The x86 statistic ABI interlocks each half for concurrent increments.
 * A carry may be in flight between the two stores. */
static __inline void WhAddLargeStatistic(PLARGE_INTEGER addend, ULONG increment)
{
#if defined(_MSC_VER)
    __asm {
        mov ecx, addend
        mov edx, increment
        lock add dword ptr [ecx], edx
        jnc finished
        lock inc dword ptr [ecx+4]
    finished:
    }
#else
    __asm__ volatile ("lock addl %2, %0\n\t"
                      "jnc 1f\n\t"
                      "lock incl %1\n"
                      "1:"
                      : "+m"(addend->LowPart), "+m"(addend->HighPart)
                      : "r"(increment) : "cc", "memory");
#endif
}

#endif
