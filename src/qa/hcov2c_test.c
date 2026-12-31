/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "hcov2c_host.h"
#include "../host/hcov2c.h"
#include "../host/h600pure.h"

typedef PVOID (NTAPI *MAP_IO)(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
typedef VOID (NTAPI *UNMAP_IO)(PVOID, SIZE_T);

ULONG WhNtVersion = 0x0400;
static BOOLEAN approximateRegion, hasOwner = TRUE, hasWin32, hasMap = TRUE;
static BOOLEAN canAcquire = TRUE, canRelease = TRUE, failPool, failMap;
static ULONG regionDepth, mapCalls, unmapCalls, entries, legacyMapCalls;
static ULONG_PTR cachedPage, win32Context;
static UCHAR mappedSpace[4];
static ULONG sizeUsed, lastCache;
static PHYSICAL_ADDRESS lowUsed, highUsed, boundaryUsed;
static PVOID ownerUsed;
static PERESOURCE resourceUsed;
static KIRQL irql;
static BOOLEAN lockHeld;

static PHYSICAL_ADDRESS pa(LONGLONG bytes)
{
    PHYSICAL_ADDRESS address;
    address.QuadPart = bytes;
    return address;
}

static VOID NTAPI enter(void) { ++regionDepth; }
static VOID NTAPI leave(void) { assert(regionDepth); --regionDepth; }
static PVOID NTAPI win32(void) { return &win32Context; }

static BOOLEAN NTAPI exclusive(PERESOURCE resource, BOOLEAN wait)
{
    assert(regionDepth && wait);
    if (canAcquire) resource->ActiveCount = -1;
    return canAcquire;
}

static BOOLEAN NTAPI shared(PERESOURCE resource, BOOLEAN wait)
{
    assert(regionDepth && wait);
    if (canAcquire) ++resource->ActiveCount;
    return canAcquire;
}

static BOOLEAN hasWaiting = TRUE;
static BOOLEAN NTAPI waiting(PERESOURCE resource, BOOLEAN wait)
{
    assert(regionDepth && wait);
    resource->ActiveCount += 0x100;
    return TRUE;
}

static VOID FASTCALL release(PERESOURCE resource)
{
    assert(regionDepth == 2 && resource->ActiveCount != 0);
    resource->ActiveCount = 0;
}

static VOID NTAPI transfer(PERESOURCE resource, PVOID owner)
{
    ownerUsed = owner;
    resourceUsed = resource;
}

static PVOID NTAPI contiguous(SIZE_T bytes, PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{
    sizeUsed = bytes;
    lowUsed = low;
    highUsed = high;
    boundaryUsed = boundary;
    lastCache = cache;
    return cache == MmCached ? &cachedPage : NULL;
}

static PVOID NTAPI nativeMap(PHYSICAL_ADDRESS start, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    (void)cache;
    assert(!lockHeld && start.QuadPart >= 0 && bytes);
    assert(mapCalls < sizeof(mappedSpace));
    return failMap ? (++mapCalls, NULL) : &mappedSpace[mapCalls++];
}

PVOID NTAPI WhMapVideoDisplay(PHYSICAL_ADDRESS start, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    ++legacyMapCalls;
    return nativeMap(start, bytes, cache);
}

static VOID NTAPI nativeUnmap(PVOID address, SIZE_T bytes)
{
    assert(!lockHeld && address && bytes);
    ++unmapCalls;
}

BOOLEAN WhNt3RegionIsApproximate(void) { return approximateRegion; }

static BOOLEAN hasDelay = TRUE;
static ULONG delays;
/* Memory comes back while the caller waits for it. */
static NTSTATUS NTAPI pauseThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER time)
{
    assert(mode == KernelMode && !alertable && time->QuadPart < 0 && regionDepth);
    if (++delays == 2) canAcquire = TRUE;
    return STATUS_SUCCESS;
}

PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "KeDelayExecutionThread")) return hasDelay ? (PVOID)pauseThread : NULL;
    if (!strcmp(name, "PsGetCurrentThreadWin32Thread")) return hasWin32 ? (PVOID)win32 : NULL;
    if (!strcmp(name, "MmMapIoSpace")) return hasMap ? (PVOID)nativeMap : NULL;
    if (!strcmp(name, "MmUnmapIoSpace")) return (PVOID)nativeUnmap;
    assert(0);
    return NULL;
}

PVOID WhResolveImport(const char *module, const char *name)
{
    assert(!strcmp(module, "ntoskrnl.exe"));
    if (!strcmp(name, "KeEnterCriticalRegion")) return (PVOID)enter;
    if (!strcmp(name, "KeLeaveCriticalRegion")) return (PVOID)leave;
    if (!strcmp(name, "ExAcquireResourceExclusiveLite")) return (PVOID)exclusive;
    if (!strcmp(name, "ExAcquireResourceSharedLite")) return (PVOID)shared;
    if (!strcmp(name, "ExAcquireSharedWaitForExclusive")) return hasWaiting ? (PVOID)waiting : NULL;
    if (!strcmp(name, "ExReleaseResourceLite")) return canRelease ? (PVOID)release : NULL;
    if (!strcmp(name, "ExSetResourceOwnerPointer")) return hasOwner ? (PVOID)transfer : NULL;
    if (!strcmp(name, "MmAllocateContiguousMemorySpecifyCache")) return (PVOID)contiguous;
    assert(0);
    return NULL;
}

PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes)
{
    PVOID block;
    assert(!lockHeld && pool == NonPagedPool);
    if (failPool) return NULL;
    block = calloc(1, bytes);
    assert(block);
    ++entries;
    return block;
}

void WhFree(PVOID block)
{
    if (block) {
        assert(!lockHeld && entries);
        --entries;
        free(block);
    }
}

int WhStrICmp(const char *a, const char *b) { return strcasecmp(a, b); }
KIRQL KeGetCurrentIrql(void) { return irql; }
PKTHREAD KeGetCurrentThread(void) { return (PKTHREAD)(ULONG_PTR)0x400; }
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old = irql;
    assert(!lockHeld && !*lock);
    *lock = lockHeld = TRUE;
    irql = DISPATCH_LEVEL;
    return old;
}
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    assert(lockHeld && *lock && irql == DISPATCH_LEVEL);
    *lock = lockHeld = FALSE;
    irql = old;
}

static void testAcquireExclusive(void)
{
    ERESOURCE resource = {0};
    assert(WhCov2cRegionReady());
    assert(WhCov2ExEnterCriticalRegionAndAcquireResourceExclusive(&resource) == NULL);
    assert(resource.ActiveCount == -1 && regionDepth == 1);
    leave();
}

static void testAcquireShared(void)
{
    ERESOURCE resource = {0};
    hasWin32 = TRUE;
    WhCov2cInit();
    enter();
    assert(WhCov2ExEnterCriticalRegionAndAcquireResourceShared(&resource) == &win32Context);
    assert(resource.ActiveCount == 1 && regionDepth == 2);
    leave();
    /* An acquire that finds no memory is made again until it has the resource. */
    canAcquire = FALSE;
    delays = 0;
    assert(WhCov2ExEnterCriticalRegionAndAcquireResourceShared(&resource) == &win32Context);
    assert(delays == 2 && resource.ActiveCount == 2 && regionDepth == 2);
    leave();
    leave();
    hasDelay = FALSE;
    WhCov2cInit();
    assert(!WhCov2cRegionReady());
    hasDelay = TRUE;
    hasWin32 = FALSE;
    WhCov2cInit();
}

static void testAcquireWaiting(void)
{
    ERESOURCE resource = {0};
    hasWin32 = FALSE;
    WhCov2cInit();
    assert(WhCov2cWaitReady());
    enter();
    assert(!WhCov2ExEnterCriticalRegionAndAcquireSharedWaitForExclusive(&resource));
    assert(resource.ActiveCount == 0x100 && regionDepth == 2);
    WhCov2ExReleaseResourceAndLeaveCriticalRegion(&resource);
    assert(!resource.ActiveCount && regionDepth == 1);
    leave();
    hasWaiting = FALSE;
    WhCov2cInit();
    assert(!WhCov2cWaitReady() && WhCov2cRegionReady());
    hasWaiting = TRUE;
    approximateRegion = TRUE;
    WhCov2cInit();
    assert(!WhCov2cWaitReady());
    approximateRegion = FALSE;
    WhCov2cInit();
}

static void testReleaseAndLeave(void)
{
    ERESOURCE resource = {0};

    assert(WhCov2cRegionReady());
    enter();
    WhCov2ExEnterCriticalRegionAndAcquireResourceExclusive(&resource);
    WhCov2ExReleaseResourceAndLeaveCriticalRegion(&resource);
    assert(resource.ActiveCount == 0 && regionDepth == 1);
    WhCov2ExEnterCriticalRegionAndAcquireResourceShared(&resource);
    irql = DISPATCH_LEVEL;
    WhCov2ExReleaseResourceAndLeaveCriticalRegion(&resource);
    assert(resource.ActiveCount == 0 && regionDepth == 1 && irql == DISPATCH_LEVEL);
    irql = PASSIVE_LEVEL;
    leave();
}

static void testOwnerPointer(void)
{
    ERESOURCE resource = {0};
    PVOID owner = (PVOID)(ULONG_PTR)0x203;
    assert(WhCov2cOwnerReady());
    WhCov2ExSetResourceOwnerPointerEx(&resource, owner, 0);
    assert(resourceUsed == &resource && ownerUsed == owner);
    WhCov2ExSetResourceOwnerPointerEx(&resource, (PVOID)(ULONG_PTR)0x303, 1);
    assert(ownerUsed == owner);
    owner = (PVOID)((ULONG_PTR)KeGetCurrentThread() | 3);
    WhCov2ExSetResourceOwnerPointerEx(&resource, owner, 1);
    assert(resourceUsed == &resource && ownerUsed == owner);
}

static void testRundownSize(void)
{
    assert(WhCov2ExSizeOfRundownProtectionCacheAware() == sizeof(ULONG_PTR));
    assert(WhCov2ExSizeOfRundownProtectionCacheAware() == 4);
}

static void testRundownInitialize(void)
{
    ULONG_PTR storage[2] = {0x123, 0x456};
    WhCov2ExInitializeRundownProtectionCacheAware(storage, sizeof(storage[0]) - 1);
    assert(storage[0] == 0x123 && storage[1] == 0x456);
    WhCov2ExInitializeRundownProtectionCacheAware(storage, sizeof(storage));
    assert(storage[0] == 0 && storage[1] == 0x456);
}

static void testAllocateCacheNode(void)
{
    PHYSICAL_ADDRESS low = pa(0x1000), high = pa(0x10001fff0LL), boundary = pa(0x10000);
    assert(WhCov2MmAllocateContiguousMemorySpecifyCacheNode(4096, low, high,
        boundary, MmCached, 0) == &cachedPage);
    assert(sizeUsed == 4096 && lowUsed.QuadPart == low.QuadPart &&
        highUsed.QuadPart == high.QuadPart && boundaryUsed.QuadPart == boundary.QuadPart &&
        lastCache == MmCached);
    assert(WhCov2MmAllocateContiguousMemorySpecifyCacheNode(4096, low, high,
        pa(0), MmCached, 0x80000000UL) == &cachedPage);
    assert(!WhCov2MmAllocateContiguousMemorySpecifyCacheNode(4096, low, high,
        pa(0), MmWriteCombined, 0));
    assert(!WhCov2MmAllocateContiguousMemorySpecifyCacheNode(10, low, high,
        pa(1), MmCached, 0) && sizeUsed == 4096);
    irql = DISPATCH_LEVEL;
    assert(!WhCov2MmAllocateContiguousMemorySpecifyCacheNode(10, low, high,
        boundary, MmCached, 0) && sizeUsed == 4096);
    irql = PASSIVE_LEVEL;
}

static void testIoSpaceActive(void)
{
    MAP_IO map = (MAP_IO)WhCov2cMappingRoutine("MmMapIoSpace");
    UNMAP_IO unmap = (UNMAP_IO)WhCov2cMappingRoutine("MmUnmapIoSpace");
    PHYSICAL_ADDRESS target = pa(0xfebf0fffLL);
    PVOID first, second;
    assert(map && unmap && !WhCov2cMappingRoutine("MmMapVideoDisplay"));
    assert(!WhCov2MmIsIoSpaceActive(target, 2));
    failPool = TRUE;
    assert(!map(target, 2, MmNonCached) && !mapCalls && !entries);
    failPool = FALSE;
    failMap = TRUE;
    assert(!map(target, 2, MmNonCached) && mapCalls == 1 && !entries);
    failMap = FALSE;
    first = map(target, 2, MmNonCached);
    second = map(pa(0xfebf1000LL), 1, MmCached);
    assert(first && second && first != second && entries == 2);
    irql = DISPATCH_LEVEL;
    assert(WhCov2MmIsIoSpaceActive(pa(0xfebf0000LL), 1));
    assert(WhCov2MmIsIoSpaceActive(pa(0xfebf1fffLL), 1));
    assert(!WhCov2MmIsIoSpaceActive(pa(0xfebf2000LL), 1));
    assert(!WhCov2MmIsIoSpaceActive(pa(0x1febf1000LL), 1));
    assert(!WhCov2MmIsIoSpaceActive(pa(-1), 1));
    assert(!WhCov2MmIsIoSpaceActive(target, 0));
    assert(irql == DISPATCH_LEVEL);
    irql = PASSIVE_LEVEL;
    unmap(first, 2);
    assert(!WhCov2MmIsIoSpaceActive(target, 1));
    assert(WhCov2MmIsIoSpaceActive(target, 2));
    unmap(second, 1);
    assert(!WhCov2MmIsIoSpaceActive(target, 2) && !entries && unmapCalls == 2);
    unmap(&cachedPage, 1);
    assert(unmapCalls == 3);
}

static void testCheckShare(void)
{
    BOOLEAN write = FALSE;
    FILE_OBJECT file = {0};
    SHARE_ACCESS counts = {1, 1, 0, 0, 1, 0, 0};
    assert(WhCov2IoCheckShareAccessEx(FILE_EXECUTE, 0, &file, &counts, TRUE,
        NULL) == STATUS_SHARING_VIOLATION);
    assert(file.ReadAccess && !file.SharedRead && counts.OpenCount == 1 && counts.Readers == 1);
    assert(WhCov2IoCheckShareAccessEx(FILE_EXECUTE, 0, &file, &counts, FALSE,
        &write) == STATUS_SUCCESS);
    assert(file.ReadAccess && file.SharedRead && counts.OpenCount == 1);
    assert(WhCov2IoCheckShareAccessEx(FILE_EXECUTE, 0, &file, &counts, TRUE,
        &write) == STATUS_SUCCESS);
    assert(counts.OpenCount == 2 && counts.Readers == 2 && counts.SharedRead == 2);
    assert(WhCov2IoCheckShareAccessEx(FILE_APPEND_DATA, FILE_SHARE_READ, &file, &counts,
        TRUE, &write) == STATUS_SHARING_VIOLATION);
    assert(WhCov2IoCheckShareAccessEx(READ_CONTROL, 0, &file, NULL, TRUE,
        NULL) == STATUS_SUCCESS);
    assert(!file.ReadAccess && !file.WriteAccess && !file.DeleteAccess && file.SharedRead);
}

static void testSetShare(void)
{
    BOOLEAN write = FALSE;
    FILE_OBJECT file = {0};
    SHARE_ACCESS counts;
    memset(&counts, 0x5a, sizeof(counts));
    WhCov2IoSetShareAccessEx(FILE_APPEND_DATA | DELETE, FILE_SHARE_DELETE, &file, &counts, &write);
    assert(!write && !file.ReadAccess && file.WriteAccess && file.DeleteAccess &&
        file.SharedRead && !file.SharedWrite && file.SharedDelete);
    assert(counts.OpenCount == 1 && !counts.Readers && counts.Writers == 1 &&
        counts.Deleters == 1 && counts.SharedRead == 1 && !counts.SharedWrite && counts.SharedDelete == 1);
    WhCov2IoSetShareAccessEx(READ_CONTROL, 0, &file, &counts, NULL);
    assert(!counts.OpenCount && !counts.Readers && !counts.Writers && !counts.Deleters &&
        !counts.SharedRead && !counts.SharedWrite && !counts.SharedDelete && file.SharedDelete);
    write = TRUE;
    WhCov2IoSetShareAccessEx(FILE_EXECUTE, FILE_SHARE_WRITE, &file, &counts, &write);
    assert(file.ReadAccess && !file.SharedRead && file.SharedWrite && counts.OpenCount == 1 &&
        counts.Readers == 1 && !counts.SharedRead && counts.SharedWrite == 1);
}

static void testConditionalBinding(void)
{
    MAP_IO map;
    UNMAP_IO unmap;
    PVOID address;
    approximateRegion = TRUE;
    hasOwner = FALSE;
    hasMap = FALSE;
    WhCov2cInit();
    assert(!WhCov2cRegionReady() && !WhCov2cOwnerReady() && !WhCov2cIoSpaceReady());
    assert(!WhCov2cMappingRoutine("MmMapIoSpace"));
    assert(Wh600ExportRequirement("ExEnterCriticalRegionAndAcquireResourceExclusive") == WH600_RESOURCE_REGION);
    assert(Wh600ExportRequirement("ExEnterCriticalRegionAndAcquireResourceShared") == WH600_RESOURCE_REGION);
    assert(Wh600ExportRequirement("ExEnterCriticalRegionAndAcquireSharedWaitForExclusive") == WH600_RESOURCE_WAIT);
    assert(Wh600PrefersNative(WH600_RESOURCE_WAIT) && !Wh600MaySupplyExport(WH600_RESOURCE_WAIT, 1, 1));
    assert(Wh600ExportRequirement("ExReleaseResourceAndLeaveCriticalRegion") == WH600_RESOURCE_REGION);
    assert(Wh600ExportRequirement("ExSetResourceOwnerPointerEx") == WH600_RESOURCE_OWNER);
    assert(Wh600ExportRequirement("MmIsIoSpaceActive") == WH600_IO_SPACE);
    assert(Wh600ExportRequirement("IoSetShareAccessEx") == WH600_LEGACY_NT);
    assert(Wh600PrefersNative(WH600_LEGACY_NT));
    assert(Wh600PrefersNative(WH600_RESOURCE_REGION) && Wh600PrefersNative(WH600_RESOURCE_OWNER) &&
        Wh600PrefersNative(WH600_IO_SPACE));
    approximateRegion = FALSE;
    hasMap = TRUE;
    WhNtVersion = 0x0310;
    canRelease = FALSE;
    WhCov2cInit();
    assert(!WhCov2cRegionReady());
    canRelease = TRUE;
    WhCov2cInit();
    assert(WhCov2cRegionReady());
    map = (MAP_IO)WhCov2cMappingRoutine("mMmApIoSpAcE");
    unmap = (UNMAP_IO)WhCov2cMappingRoutine("MmUnmapIoSpace");
    assert(map && unmap);
    address = map(pa(0x1000), 1, MmNonCached);
    assert(address && legacyMapCalls == 1 && WhCov2MmIsIoSpaceActive(pa(0x1000), 1));
    unmap(address, 1);
    assert(!entries);
}

int main(void)
{
    WhCov2cInit();
    testAcquireExclusive();
    testAcquireShared();
    testAcquireWaiting();
    testReleaseAndLeave();
    testOwnerPointer();
    testRundownSize();
    testRundownInitialize();
    testAllocateCacheNode();
    testIoSpaceActive();
    testCheckShare();
    testSetShare();
    testConditionalBinding();
    puts("hcov2c_test: 10 entry points passed");
    return 0;
}
