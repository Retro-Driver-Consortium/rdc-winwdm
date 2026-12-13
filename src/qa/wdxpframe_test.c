/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uintptr_t ULONG_PTR;
typedef uint32_t ULONG;
typedef void *PVOID;

#include "../kernel/wdxpframe.h"

static void callers(void)
{
    WK_XP_FRAME frame[4] = {0};
    ULONG_PTR origin = (ULONG_PTR)&frame[0], first = (ULONG_PTR)&frame[1];
    ULONG_PTR second = (ULONG_PTR)&frame[2], high = (ULONG_PTR)&frame[3];
    PVOID one, two;
    frame[0].Return = 1;
    frame[1].Return = 2;
    frame[2].Return = 3;
    frame[1].Previous = second;

    WkXpGetCallers(origin, first, high, &one, &two);
    assert(one == (PVOID)2 && two == (PVOID)3);
    WkXpGetCallers(origin, first, high, NULL, &two);
    assert(two == (PVOID)3);
    WkXpGetCallers(origin, first, high, &one, NULL);
    assert(one == (PVOID)2);
    WkXpGetCallers(origin, first, high, NULL, NULL);
    WkXpGetCallers(origin, 0, high, &one, &two);
    assert(!one && !two);
    WkXpGetCallers(origin, origin, high, &one, &two);
    assert(!one && !two);
    WkXpGetCallers(origin, high, high, &one, &two);
    assert(!one && !two);
    WkXpGetCallers(origin, high - sizeof(ULONG_PTR), high, &one, &two);
    assert(!one && !two);
    frame[1].Previous = origin;
    WkXpGetCallers(origin, first, high, &one, &two);
    assert(one == (PVOID)2 && !two);
    frame[1].Previous = high - sizeof(ULONG_PTR);
    WkXpGetCallers(origin, first, high, &one, &two);
    assert(one == (PVOID)2 && !two);
    assert(WkXpFramePageEnd(0x2178) == 0x3000);
    assert(WkXpFramePageEnd(UINTPTR_MAX) == 0);
}

static void walk(void)
{
    const ULONG_PTR system = 0x80000000;
    WK_XP_FRAME frames[4] = {0};
    ULONG_PTR first = (ULONG_PTR)&frames[0], second = (ULONG_PTR)&frames[1];
    ULONG_PTR third = (ULONG_PTR)&frames[2], high = (ULONG_PTR)&frames[3];
    PVOID out[4] = {0};

    frames[0].Previous = second;
    frames[0].Return = system;
    frames[1].Previous = third;
    frames[1].Return = system + 1;
    frames[2].Return = system + 2;
    assert(WkXpWalkKernel(first, high, system, out, 4) == 3);
    assert(out[0] == (PVOID)system && out[1] == (PVOID)(system + 1) &&
           out[2] == (PVOID)(system + 2) && !out[3]);
    assert(WkXpWalkKernel(first, high, system, NULL, 0) == 0);
    assert(WkXpWalkKernel(first, high, system, out, 1) == 1);
    assert(WkXpWalkKernel(first, first, system, out, 4) == 0);
    assert(WkXpWalkKernel(first, first + sizeof(ULONG_PTR), system, out, 4) == 0);
    frames[1].Previous = first;
    assert(WkXpWalkKernel(first, high, system, out, 4) == 2);
    frames[1].Previous = high;
    assert(WkXpWalkKernel(first, high, system, out, 4) == 2);
    frames[1].Previous = high - sizeof(ULONG_PTR);
    assert(WkXpWalkKernel(first, high, system, out, 4) == 2);
    frames[1].Return = third;
    assert(WkXpWalkKernel(first, high, system, out, 4) == 1);
    frames[1].Return = system - 1;
    assert(WkXpWalkKernel(first, high, system, out, 4) == 1);
    assert(WkXpWalkKernelAllowed(0, 0) && WkXpWalkKernelAllowed(0, 2));
    assert(!WkXpWalkKernelAllowed(0, 3) && !WkXpWalkKernelAllowed(1, 0));
    assert(!WkXpWalkKernelAllowed(2, 0));
}

static int readFixture(ULONG_PTR frame, WK_XP_FRAME *entry, PVOID limit)
{
    return frame < (ULONG_PTR)limit && WkXpReadFrame(frame, entry, NULL);
}

typedef uint64_t ULONGLONG;
typedef uint16_t USHORT;
typedef unsigned char UCHAR;
#include "../host/hxpuserframe.h"

static void ntQualification(void)
{
    UCHAR *image = calloc(1, 0xd3fc0);
    unsigned int i;
    assert(image);
    assert(whFrameWalkAllowed(NULL, 0, 0) && whFrameWalkAllowed(NULL, 0, 2));
    assert(!whFrameWalkAllowed(NULL, 1, 0));
    assert(whFrameWalkAllowed(&userFrameLayouts[0], 1, 0));
    assert(!whFrameWalkAllowed(&userFrameLayouts[0], 1, 2));
    for (i = 0; i < sizeof(userFrameLayouts) / sizeof(userFrameLayouts[0]); ++i) {
        const WH_USER_FRAME_LAYOUT *layout = &userFrameLayouts[i];
        memcpy(image + layout->Entry, layout->Signature, sizeof(layout->Signature));
        assert(userFrameLayout(layout->Stamp, layout->Checksum, layout->Size, image) == layout);
        assert(!userFrameLayout(layout->Stamp ^ 1, layout->Checksum, layout->Size, image));
        assert(!userFrameLayout(layout->Stamp, layout->Checksum ^ 1, layout->Size, image));
        assert(!userFrameLayout(layout->Stamp, layout->Checksum, layout->Size ^ 1, image));
        image[layout->Entry] ^= 1;
        assert(!userFrameLayout(layout->Stamp, layout->Checksum, layout->Size, image));
    }
    free(image);
    assert(userTrapFits(0x2000, 0x207c, 0x1500));
    assert(!userTrapFits(0x2001, 0x2080, 0x1500));
    assert(!userTrapFits(0x2000, 0x207b, 0x1500));
    assert(!userTrapFits(0x2000, 0x207c, 0x2000));
    assert(!userTrapFits(0x2000, 0x1999, 0x1500));
    assert(!userTrapFits(0x12000, 0x12100, 0x1000));
    assert(userTrapSelectors(0x1b, 0x23, 0x3b, 0x200));
    assert(!userTrapSelectors(8, 0x23, 0x3b, 0x200));
    assert(!userTrapSelectors(0x1b, 0x10, 0x3b, 0x200));
    assert(!userTrapSelectors(0x1b, 0x23, 0x33, 0x200));
    assert(!userTrapSelectors(0x1b, 0x23, 0x3b, 0x20200));
}
#define WK_CDECL
typedef struct { ULONG_PTR Native; } TEST_PROCESS;
typedef struct {
    ULONG_PTR Id;
    TEST_PROCESS *Attached, *Creator;
} WK_ENTRY_STACK;

static WK_ENTRY_STACK *activeEntry;
static const WK_ENTRY_STACK *identityEntry(void) { return activeEntry; }
static ULONGLONG descriptor;
#include "../kernel/vxd_xpframe_capture.h"

ULONGLONG WkVmmGetDescriptor(ULONG selector, ULONG vm, ULONG flags)
{
    assert(selector == 0x3b && vm == 11 && !flags);
    return descriptor;
}

static void gatewayQualification(void)
{
    WK_FRAME_CLIENT client = {.Bp = 0x2020, .Sp = 0x2000, .Cs = 0x1b, .Ss = 0x23, .Fs = 0x3b};
    WK_FRAME_TCB thread = {.Client = (ULONG_PTR)&client, .Vm = 11};
    TEST_PROCESS process = {42}, other = {43};
    WK_ENTRY_STACK entry = {(ULONG_PTR)&thread, &process, &process};
    WK_VMM_FRAME_CAPTURE saved = {&entry, &thread, &client, 42, 11, 0x3b,
                                 0x2020, 0x2000, 0x1b, 0x23, 0x12345};
    descriptor = saved.Descriptor;
    activeEntry = &entry;
    assert(sameUserFrame(&saved));
    activeEntry = NULL;
    assert(!sameUserFrame(&saved));
    activeEntry = &entry;
    ++entry.Id;
    assert(!sameUserFrame(&saved));
    --entry.Id;
    entry.Attached = &other;
    assert(!sameUserFrame(&saved));
    entry.Attached = entry.Creator;
    ++process.Native;
    assert(!sameUserFrame(&saved));
    --process.Native;
    ++thread.Client;
    assert(!sameUserFrame(&saved));
    --thread.Client;
    ++client.Sp;
    assert(!sameUserFrame(&saved));
    --client.Sp;
    client.Flags = 0x20000;
    assert(!sameUserFrame(&saved));
    client.Flags = 0;
    descriptor ^= 1;
    assert(!sameUserFrame(&saved));
    descriptor = saved.Descriptor ^ ((ULONGLONG)0x100 << 32);
    assert(sameUserFrame(&saved));
}

static void qualification(void)
{
    _Alignas(4096) unsigned char pages[8192] = {0};
    WK_XP_FRAME *first = (WK_XP_FRAME *)(pages + 4096 - sizeof(*first));
    WK_XP_FRAME *second = (WK_XP_FRAME *)(pages + 8192 - sizeof(*first));
    ULONG_PTR low = (ULONG_PTR)pages, high = low + sizeof pages;
    ULONG_PTR frame = (ULONG_PTR)first;
    PVOID out[3] = {0};

    first->Previous = (ULONG_PTR)second;
    first->Return = (ULONG_PTR)0x4000;
    second->Return = (ULONG_PTR)0x4004;
    assert(WkXpUserStackAllowed(low, frame, low, high, high));
    assert(!WkXpUserStackAllowed(low - 1, frame, low, high, high));
    assert(!WkXpUserStackAllowed(frame + 1, frame, low, high, high));
    assert(!WkXpUserStackAllowed(low, frame, low, high, high - 1));
    assert(WkXpWalkFrames(frame, low, high, high, 1, out, 3, readFixture, (PVOID)high) == 2);
    assert(out[0] == (PVOID)0x4000 && out[1] == (PVOID)0x4004 && !out[2]);
    out[0] = out[1] = NULL;
    assert(WkXpWalkFrames(frame, low, high, high, 1, out, 3, readFixture, second) == 0);
    assert(out[0] == (PVOID)0x4000 && !out[1]);
    first->Return = low;
    assert(!WkXpWalkFrames(frame, low, high, high, 1, out, 3, readFixture, second));
    first->Return = high;
    assert(WkXpWalkFrames(frame, low, high, high, 0, out, 3, readFixture, (PVOID)high) == 1);
    assert(!WkXpWalkFrames(frame, (ULONG_PTR)second, high, high, 0, out, 3, readFixture, (PVOID)high));
}

int main(void)
{
    ntQualification();
    callers();
    walk();
    qualification();
    gatewayQualification();
    puts("wdxpframe_test: caller outputs, stack bounds, terminal links and walk flags pass");
    return 0;
}
