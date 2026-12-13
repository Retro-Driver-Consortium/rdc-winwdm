/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_XP_FRAME_H
#define WK_VXD_XP_FRAME_H

#include "vxd_seh.h"
#include "wkseh.h"
#include "wkseh_disp.h"
#include "wdxp9x.h"

#include "vxd_xpframe_capture.h"

static ULONG frameSegmentBase(ULONGLONG descriptor)
{
    ULONG low = (ULONG)descriptor, high = (ULONG)(descriptor >> 32);
    return (low >> 16) | ((high & 0xffU) << 16) | (high & 0xff000000UL);
}

static int flatUserSegment(ULONGLONG descriptor, int code)
{
    ULONG low = (ULONG)descriptor, high = (ULONG)(descriptor >> 32);
    ULONG expected = code ? 0x00c0f800UL : 0x00c0f200UL;
    return (high & (code ? 0x00c0f800UL : 0x00c0fe00UL)) == expected &&
           (high & 0x000f0000UL) == 0x000f0000UL && (low & 0xffff) == 0xffff &&
           frameSegmentBase(descriptor) == 0;
}

static int readVmmUserFrame(ULONG_PTR frame, WK_XP_FRAME *entry, PVOID context)
{
    int valid = 0;
    if (!WkPlatCallerLock(frame, sizeof(*entry), FALSE)) return 0;
    __try {
        valid = sameUserFrame(context) && WkXpReadFrame(frame, entry, NULL);
    } __finally {
        WkPlatCallerUnlock(frame, sizeof(*entry));
    }
    return valid;
}

static ULONG walkVmmUserFrames(PVOID *callers, ULONG count)
{
    const WK_ENTRY_STACK *entry = identityEntry();
    WK_VMM_FRAME_CAPTURE capture;
    ULONG tib;
    ULONG_PTR low = 0, high = 0;
    const NT_TIB *tibBlock;
    ULONG hi, limit;

    if (!entry || !entry->Attached || entry->Attached != entry->Creator ||
        !entry->Attached->Native || entry->Id < WK_9X_SYSTEM_START) return 0;
    capture.Entry = entry;
    capture.Process = entry->Attached->Native;
    capture.Thread = (const WK_FRAME_TCB *)entry->Id;
    if (capture.Thread->Client < WK_9X_SYSTEM_START || !capture.Thread->Vm) return 0;
    capture.Client = (const WK_FRAME_CLIENT *)capture.Thread->Client;
    capture.Vm = capture.Thread->Vm;
    capture.Bp = capture.Client->Bp;
    capture.Sp = capture.Client->Sp;
    capture.Cs = (USHORT)capture.Client->Cs;
    capture.Ss = (USHORT)capture.Client->Ss;
    capture.Fs = (USHORT)capture.Client->Fs;

    if ((capture.Client->Flags & 0x20000UL) ||
        (capture.Cs & 3) != 3 || (capture.Ss & 3) != 3 || (capture.Fs & 3) != 3 ||
        !flatUserSegment(WkVmmGetDescriptor(capture.Cs, capture.Vm, 0), 1) ||
        !flatUserSegment(WkVmmGetDescriptor(capture.Ss, capture.Vm, 0), 0))
        return 0;
    capture.Descriptor = WkVmmGetDescriptor(capture.Fs, capture.Vm, 0);
    hi = (ULONG)(capture.Descriptor >> 32);
    if ((hi & 0x0000fc00UL) != 0x0000f000UL) return 0;
    limit = ((ULONG)capture.Descriptor & 0xffff) | (hi & 0x000f0000UL);
    if (hi & 0x00800000UL) limit = (limit << 12) | 0xfff;
    tib = WkVmmSelectorMapFlat(capture.Vm, capture.Fs, 0);
    if (limit < sizeof(NT_TIB) - 1 || tib != frameSegmentBase(capture.Descriptor) ||
        !WkPlatCallerLock(tib, sizeof(NT_TIB), FALSE)) return 0;
    tibBlock = (const NT_TIB *)tib;
    __try {
        if (sameUserFrame(&capture) && tibBlock->Self == tibBlock) {
            low = (ULONG_PTR)tibBlock->StackLimit;
            high = (ULONG_PTR)tibBlock->StackBase;
        }
    } __finally {
        WkPlatCallerUnlock(tib, sizeof(NT_TIB));
    }
    if (!WkXpUserStackAllowed(capture.Sp, capture.Bp, low, high, WK_9X_SYSTEM_START))
        return 0;

    return WkXpWalkFrames(capture.Bp, low, high, WK_9X_SYSTEM_START,
                         1, callers, count, readVmmUserFrame, &capture);
}

#pragma optimize("y", off)
ULONG NTAPI WkVxdXpWalkFrameChain(PVOID *callers, ULONG count, ULONG flags)
{
    ULONG_PTR frame, low, high;
    volatile ULONG walked = 0;
    ULONG irql = WkIrql;
    if (!count || (flags != 1 && !WkXpWalkKernelAllowed(flags, irql)) ||
        (flags == 1 && irql >= DISPATCH_LEVEL) || !WkSehNarrowed() || !WkSehActive())
        return 0;

    __asm { mov frame, ebp }
    __try {
        if (flags == 1) {
            walked = walkVmmUserFrames(callers, count);
        } else {
            ioGetStackLimits(&low, &high);
            walked = WkXpWalkFrames(frame, low, high, WK_9X_SYSTEM_START,
                                    0, callers, count, WkXpReadFrame, NULL);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return walked;
}
#pragma optimize("y", on)
#endif
