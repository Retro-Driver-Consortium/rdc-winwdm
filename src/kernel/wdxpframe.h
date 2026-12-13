/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_XP_FRAME_H
#define WK_XP_FRAME_H

typedef struct WK_XP_FRAME {
    ULONG_PTR Previous;
    ULONG_PTR Return;
} WK_XP_FRAME;

static __inline int WkXpFrameFits(ULONG_PTR frame, ULONG_PTR low, ULONG_PTR high)
{
    return frame >= low && frame < high && high - frame >= sizeof(WK_XP_FRAME);
}

static __inline ULONG_PTR WkXpFramePageEnd(ULONG_PTR frame)
{
    return (frame & ~(ULONG_PTR)0xfff) + 0x1000;
}

/* XP takes the return addresses saved by the caller's frames and
 * initializes each requested output even if the walk stops early. */
static __inline void WkXpGetCallers(ULONG_PTR frame, ULONG_PTR first, ULONG_PTR high,
                                   PVOID *caller, PVOID *callersCaller)
{
    PVOID one = NULL, two = NULL;
    if (first > frame && WkXpFrameFits(first, frame, high)) {
        const WK_XP_FRAME *entry = (const WK_XP_FRAME *)first;
        ULONG_PTR second = entry->Previous;
        one = (PVOID)entry->Return;
        if (second > first && WkXpFrameFits(second, first, high))
            two = (PVOID)((const WK_XP_FRAME *)second)->Return;
    }
    if (caller) *caller = one;
    if (callersCaller) *callersCaller = two;
}

/* XP's x86 kernel walk starts with the API's own return slot. Its
 * last valid return address counts even when the next link ends the walk. */
typedef int (*WK_XP_FRAME_READ)(ULONG_PTR frame, WK_XP_FRAME *entry, PVOID context);

static __inline int WkXpReadFrame(ULONG_PTR frame, WK_XP_FRAME *entry, PVOID context)
{
    const WK_XP_FRAME *source = (const WK_XP_FRAME *)frame;
    (void)context;
    entry->Previous = source->Previous;
    entry->Return = source->Return;
    return 1;
}

static __inline ULONG WkXpWalkFrames(ULONG_PTR frame, ULONG_PTR low, ULONG_PTR high,
    ULONG_PTR systemStart, int user, PVOID *callers, ULONG count,
    WK_XP_FRAME_READ readFrame, PVOID context)
{
    ULONG walked = 0;
    while (walked < count && WkXpFrameFits(frame, low, high)) {
        WK_XP_FRAME entry;
        if (!readFrame(frame, &entry, context)) return 0;
        if (!entry.Return || (user ? entry.Return >= systemStart : entry.Return < systemStart) ||
            (entry.Return >= low && entry.Return < high))
            break;
        callers[walked++] = (PVOID)entry.Return;
        if (entry.Previous <= frame)
            break;
        frame = entry.Previous;
    }
    return walked;
}

static __inline ULONG WkXpWalkKernel(ULONG_PTR frame, ULONG_PTR high,
                                     ULONG_PTR systemStart, PVOID *callers, ULONG count)
{
    return WkXpWalkFrames(frame, frame, high, systemStart, 0, callers, count, WkXpReadFrame, NULL);
}

static __inline int WkXpUserStackAllowed(ULONG_PTR sp, ULONG_PTR frame,
    ULONG_PTR low, ULONG_PTR high, ULONG_PTR systemStart)
{
    return low && high <= systemStart && sp >= low && sp <= frame &&
           WkXpFrameFits(frame, low, high);
}

static __inline int WkXpWalkKernelAllowed(ULONG flags, ULONG irql)
{
    return flags == 0 && irql <= 2;   /* XP checks DISPATCH_LEVEL for flag 0. */
}

#endif
