/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef WK_VMM_REMOVE_TEST
#include "vxd_host.h"
#else
#include "wdm_remove_lock.h"
#endif
#if defined(WK_W120_REMOVE)
#undef KeTickCount
#ifdef _MSC_VER
extern __declspec(dllimport) volatile KSYSTEM_TIME KeTickCount;
#else
extern volatile KSYSTEM_TIME KeTickCount;
#endif
#endif
#include "wdremovedbg.h"
#include "wkcc.h"

struct WK_REMOVE_TRACK {
    WK_REMOVE_TRACK *Next;
    PVOID Tag;
    ULONGLONG Acquired;
    PCSTR File;
    ULONG Line;
};

#if defined(_MSC_VER)
WK_STATIC_ASSERT(WK_REMOVE_RETAIL_SIZE == 0x18);
WK_STATIC_ASSERT(WK_REMOVE_CHECKED_SIZE == 0x58);
#endif

#if defined(WK_REMOVE_LOCK_TEST)
PVOID WkRemoveTestAllocate(ULONG bytes, ULONG tag);
VOID WkRemoveTestFree(PVOID block);
ULONGLONG WkRemoveTestTime(void);
#define allocateTrack(tag) WkRemoveTestAllocate(sizeof(WK_REMOVE_TRACK), tag)
#define freeTrack WkRemoveTestFree
#define trackTime WkRemoveTestTime
#define trackIncrement() 100000UL
#elif defined(WK_SDK_REMOVE)
/* Use the importable function, even when the DDK spells it as a data macro.
 * XP SP3 IoAcquireRemoveLockEx's checked-size branch calls it at RVA 0x45666. */
#undef KeQueryTickCount
#ifdef _MSC_VER
NTKERNELAPI
#endif
VOID NTAPI KeQueryTickCount(PLARGE_INTEGER time);
#ifdef WK_SDK_NT_REMOVE
/* The native SDK also links on NT 3.1, which exports untagged pool only. */
#define allocateTrack(tag) ExAllocatePool(NonPagedPool, sizeof(WK_REMOVE_TRACK))
#else
#define allocateTrack(tag) ExAllocatePoolWithTag(NonPagedPool, sizeof(WK_REMOVE_TRACK), tag)
#endif
#define freeTrack ExFreePool
#define trackIncrement KeQueryTimeIncrement
static ULONGLONG trackTime(void)
{
    LARGE_INTEGER time;
    KeQueryTickCount(&time);
    return time.QuadPart;
}
#elif defined(WK_VMM) || defined(WK_VMM_REMOVE_TEST)
#include "vxd_host.h"
#define allocateTrack(tag) WkPoolAllocate(sizeof(WK_REMOVE_TRACK))
#define freeTrack WkPoolFree
#define trackIncrement() 100000UL
static ULONGLONG trackTime(void) { return WkSchedInterruptTime() / trackIncrement(); }
#else
#define trackIncrement KeQueryTimeIncrement
#ifdef WK_W120_REMOVE
#define allocateTrack(tag) ExAllocatePoolWithTag(NonPagedPool, sizeof(WK_REMOVE_TRACK), tag)
static ULONGLONG trackTime(void)
{
    ULONG high, low;
    do {
        high = KeTickCount.High1Time;
        low = KeTickCount.LowPart;
    } while (high != (ULONG)KeTickCount.High2Time);
    return ((ULONGLONG)high << 32) | low;
}
#else
#define allocateTrack(tag) ExAllocatePool(NonPagedPool, sizeof(WK_REMOVE_TRACK))
#undef KeQuerySystemTime
#ifdef _MSC_VER
NTKERNELAPI
#endif
VOID NTAPI KeQuerySystemTime(PLARGE_INTEGER time);
static ULONGLONG trackTime(void)
{
    LARGE_INTEGER time;
    KeQuerySystemTime(&time);
    return time.QuadPart;
}
#endif
#define freeTrack ExFreePool
#endif

static ULONGLONG multiply32(ULONG left, ULONG right)
{
#if defined(_MSC_VER) && defined(_M_IX86)
    ULONG productLow, productHigh;
    __asm {
        mov eax, left
        mul right
        mov productLow, eax
        mov productHigh, edx
    }
    return ((ULONGLONG)productHigh << 32) | productLow;
#else
    return (ULONGLONG)left * right;
#endif
}

#if (defined(WK_VMM) || defined(WK_VMM_REMOVE_TEST)) && !defined(WK_REMOVE_LOCK_TEST)
static ULONG lockTracks(void) { return WkPlatDisable(); }
static void unlockTracks(ULONG old) { WkPlatRestore(old); }
#else
static KSPIN_LOCK tracking;
static ULONG lockTracks(void)
{
    KIRQL previous;
    KeAcquireSpinLock(&tracking, &previous);
    return previous;
}
static void unlockTracks(ULONG old) { KeReleaseSpinLock(&tracking, (KIRQL)old); }
#endif

static WK_REMOVE_DEBUG *debugBlock(PIO_REMOVE_LOCK lock, ULONG size)
{
    return size == WK_REMOVE_CHECKED_SIZE ?
        (WK_REMOVE_DEBUG *)((char *)lock + WK_REMOVE_RETAIL_SIZE) : NULL;
}

void WkRemoveInitializeDebug(PIO_REMOVE_LOCK lock, ULONG size, ULONG tag, ULONG minutes, ULONG high)
{
    WK_REMOVE_DEBUG *debug = debugBlock(lock, size);
    union {
        ULONGLONG Value;
        struct { ULONG Low, High; } X86;
    } ticks, limit;
    if (!debug)
        return;
    debug->Signature = WK_REMOVE_SIGNATURE;
    debug->HighWatermark = high;
    /* XP SP3 retail writes this product to the debug extension. It does
     * not fire checked-kernel timeout or high-water assertions. */
    ticks.Value = multiply32(minutes, trackIncrement());
    limit.Value = multiply32(ticks.X86.Low, 600000000);
    limit.X86.High += (ULONG)multiply32(ticks.X86.High, 600000000);
    debug->MaxLockedTicks = limit.Value;
    debug->Tag = tag;
    debug->Spin = 0;
    debug->LowMemory = 0;
    debug->Blocks = NULL;
}

void WkRemoveTrack(PIO_REMOVE_LOCK lock, ULONG size, PVOID tag, PCSTR file, ULONG line)
{
    WK_REMOVE_DEBUG *debug = debugBlock(lock, size);
    WK_REMOVE_TRACK *entry;
    ULONG old;
    if (!debug)
        return;
    entry = allocateTrack(debug->Tag);
    if (entry) {
        entry->Tag = tag;
        entry->File = file;
        entry->Line = line;
        entry->Acquired = trackTime();
    }
    old = lockTracks();
    if (entry) {
        entry->Next = debug->Blocks;
        debug->Blocks = entry;
    } else {
        ++debug->LowMemory;
    }
    unlockTracks(old);
}

void WkRemoveUntrack(PIO_REMOVE_LOCK lock, ULONG size, PVOID tag)
{
    WK_REMOVE_DEBUG *debug = debugBlock(lock, size);
    WK_REMOVE_TRACK **link, *entry;
    ULONG old;
    if (!debug)
        return;
    old = lockTracks();
    for (link = &debug->Blocks; *link && (*link)->Tag != tag; link = &(*link)->Next) ;
    entry = *link;
    if (entry)
        *link = entry->Next;
    else if (debug->LowMemory)
        --debug->LowMemory;
    unlockTracks(old);
    if (entry)
        freeTrack(entry);
}
