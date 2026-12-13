/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_XP_9X_FRAME_H
#define WK_XP_9X_FRAME_H

#include "wdxpframe.h"

/* The supplement runs on NTKERN's stack. The 98 DDK supplies no bounds
 * for it, so only inspect the known resident page. WINWDM's own scheduler
 * provides full bounds when this form is used with WK_FRAME_STACK_LIMITS. */
#ifdef _MSC_VER
#pragma optimize("y", off)
#endif
#ifndef WK_FRAME_ROUTINE
#define WK_FRAME_ROUTINE static VOID NTAPI WkXp9xGetCallersAddress
#define WK_FRAME_DEFAULT_ROUTINE
#endif
WK_FRAME_ROUTINE(PVOID *caller, PVOID *callersCaller)
{
#ifdef _MSC_VER
    ULONG_PTR frame, first, high;
#ifdef WK_FRAME_STACK_LIMITS
    ULONG_PTR low;
#endif
    __asm {
        mov eax, ebp
        mov frame, eax
    }
    high = WkXpFramePageEnd(frame);
#ifdef WK_FRAME_STACK_LIMITS
    WK_FRAME_STACK_LIMITS(&low, &high);
    if (!WkXpFrameFits(frame, low, high))
        high = 0;
#endif
    first = WkXpFrameFits(frame, frame, high) ? ((const WK_XP_FRAME *)frame)->Previous : 0;
    WkXpGetCallers(frame, first, high, caller, callersCaller);
#else
    /* Non-x86 host suites exercise the generated binding, not the ABI. */
    if (caller) *caller = NULL;
    if (callersCaller) *callersCaller = NULL;
#endif
}
#ifdef _MSC_VER
#pragma optimize("y", on)
#endif
#ifdef WK_FRAME_DEFAULT_ROUTINE
#undef WK_FRAME_ROUTINE
#undef WK_FRAME_DEFAULT_ROUTINE
#endif

#endif
