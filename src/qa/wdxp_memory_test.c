/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>
#include "../kernel/wkcc.h"
#include "../kernel/wdxp9xpages.h"

PVOID WkPlatReserve(ULONG pages);
VOID WkPlatRelease(PVOID base);
VOID WkPlatDecommit(PVOID base, ULONG count);
#include "../kernel/vxd_xpvideo.h"

PVOID NTAPI W120_MmMapVideoDisplay(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
VOID NTAPI W120_MmUnmapVideoDisplay(PVOID, SIZE_T);
VOID WhXpMemoryInit(VOID);
PVOID NTAPI WhMapVideoDisplay(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
VOID NTAPI WhUnlockResidentImageSection(PVOID);
PVOID WhXpSessionView(ULONG, BOOLEAN);
PVOID NTAPI WhAllocatePriorityPool(ULONG, SIZE_T, ULONG, ULONG);
ULONG NTAPI WkW120SetPageServices(const WK_XP_9X_PAGES *);
PVOID NTAPI W120_MmAllocateNonCachedMemory(SIZE_T);
VOID NTAPI W120_MmFreeNonCachedMemory(PVOID, SIZE_T);
PVOID NTAPI W120_MmAllocateContiguousMemorySpecifyCache(SIZE_T, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
                                                       PHYSICAL_ADDRESS, MEMORY_CACHING_TYPE);
VOID NTAPI W120_MmFreeContiguousMemorySpecifyCache(PVOID, SIZE_T, MEMORY_CACHING_TYPE);
BOOLEAN NTAPI W120_MmIsNonPagedSystemAddressValid(PVOID);

static const ULONG base = 0xc1000000UL;
static const ULONG firstFrame = 0x123;
static unsigned leases, commits, releases, copies, maps, unmaps, unlocks;
static unsigned expectedCache, failure, locks;
static unsigned committed, locked, decommits, pageUnlocks;
static PHYSICAL_ADDRESS physical;
static const ULONG length = 4096;
static ULONG sessionFailure, sessionViews;
static BOOLEAN nt4SingleSession = TRUE;
BOOLEAN WhXpNt4SingleSession(void) { return nt4SingleSession; }
static int section;
static unsigned poolMode, poolCalls, poolRaised, routineLookups;
static ULONG poolType, poolTag;
static unsigned uncachedPhase, uncachedFailure, uncachedQueries, uncachedMetadata;
static KIRQL memoryIrql;
static unsigned contiguousMode, contiguousCalls, contiguousFault, contiguousFrame;

KIRQL KeGetCurrentIrql(void) { return memoryIrql; }
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old = memoryIrql;
    assert(!*lock);
    *lock = 1;
    memoryIrql = DISPATCH_LEVEL;
    return old;
}
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    assert(*lock == 1 && memoryIrql == DISPATCH_LEVEL);
    *lock = 0;
    memoryIrql = old;
}
PVOID ExAllocatePoolWithTag(ULONG type, SIZE_T bytes, ULONG tag)
{
    PVOID block;
    assert(type == NonPagedPool && tag == 0x63556b57UL);
    if (uncachedFailure == 1) return NULL;
    block = malloc(bytes);
    assert(block);
    ++uncachedMetadata;
    return block;
}
VOID ExFreePool(PVOID block) { assert(uncachedMetadata); --uncachedMetadata; free(block); }

static unsigned long WK_CDECL reserveUncached(unsigned long arena, unsigned long pages, unsigned long flags)
{
    assert(arena == 0x80080000UL && pages == 2 && flags == 8 && !uncachedPhase);
    if (uncachedFailure == 2) return 0xffffffffUL;
    uncachedPhase = 1;
    return base;
}

static unsigned long WK_CDECL commitUncached(unsigned long page, unsigned long pages, unsigned long pager,
                                             unsigned long data, unsigned long flags)
{
    assert(page == (base >> 12) && pages == 2 && pager == 4 && !data && flags == 0x00120008UL && uncachedPhase == 1);
    if (uncachedFailure == 3) return 0;
    uncachedPhase = 2;
    return 1;
}

static unsigned long WK_CDECL freeUncached(unsigned long linear, unsigned long flags)
{
    assert(linear == (contiguousMode && contiguousFault == 8 ? base + 1 : base) && !flags && uncachedPhase);
    if (uncachedFailure == 6) return 0;
    uncachedPhase = 0;
    return 1;
}

static PVOID NTAPI ntTaggedPool(ULONG type, SIZE_T bytes, ULONG tag)
{
    assert(bytes == 32);
    ++poolCalls;
    poolType = type;
    poolTag = tag;
    return poolMode == 3 || poolMode == 4 ? NULL : &section;
}

static PVOID NTAPI ntLegacyPool(ULONG type, SIZE_T bytes)
{
    return ntTaggedPool(type, bytes, 0);
}

static VOID NTAPI ntPoolRaise(NTSTATUS status)
{
    assert(status == STATUS_INSUFFICIENT_RESOURCES);
    ++poolRaised;
}

static NTSTATUS NTAPI ntMapSystem(PVOID object, PVOID *address, SIZE_T *bytes)
{
    assert(object == &section && (*bytes == 0 || *bytes == 4096));
    if (sessionFailure == 3) return STATUS_INSUFFICIENT_RESOURCES;
    *address = (PVOID)(ULONG_PTR)(base + 4096 * ++sessionViews);
    *bytes = 4096;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ntUnmapSystem(PVOID address)
{
    assert(sessionViews && address == (PVOID)(ULONG_PTR)(base + 4096 * sessionViews));
    if (sessionFailure == 4) return STATUS_INVALID_PARAMETER;
    --sessionViews;
    return STATUS_SUCCESS;
}

PVOID WkPlatReserve(ULONG pages)
{
    assert(pages == 2 && !leases);
    if (failure == 1) return NULL;
    ++leases;
    return (PVOID)(ULONG_PTR)base;
}

VOID WkPlatRelease(PVOID address)
{
    assert(address == (PVOID)(ULONG_PTR)base && leases == 1 && !committed && !locked);
    --leases;
    ++releases;
}

ULONG WK_CDECL WkVmmPageCommitPhys(ULONG page, ULONG count, ULONG frame, ULONG flags)
{
    assert(page == base >> 12 && count == 2 && frame == firstFrame && flags == 0x40020000UL);
    assert(leases == 1 && !committed && !locked);
    ++commits;
    if (failure == 2) return 0;
    committed = count;
    return 1;
}

ULONG WK_CDECL WkVmmLinPageLock(ULONG page, ULONG count, ULONG flags)
{
    assert(page == base >> 12 && count == 2 && !flags);
    assert(leases == 1 && committed == count && !locked);
    ++locks;
    if (failure == 7) return 0;
    locked = count;
    return 1;
}

ULONG WK_CDECL WkVmmLinPageUnLock(ULONG page, ULONG count, ULONG flags)
{
    assert(page == base >> 12 && count == 2 && !flags);
    assert(leases == 1 && committed == count && locked == count);
    locked = 0;
    ++pageUnlocks;
    return 1;
}

VOID WkPlatDecommit(PVOID address, ULONG count)
{
    assert(address == (PVOID)(ULONG_PTR)base && count == 2);
    assert(leases == 1 && committed == count && !locked);
    committed = 0;
    ++decommits;
}

ULONG WK_CDECL WkVmmCopyPageTable(ULONG page, ULONG count, PULONG entry, ULONG flags)
{
    assert(page >= base >> 12 && page < (base >> 12) + 2 && count == 1 && !flags);
    assert(leases == 1 && committed == 2 && locked == 2);
    ++copies;
    *entry = ((firstFrame + page - (base >> 12) + (failure == 10)) << 12) |
             (failure == 4 ? 0x1b : failure == 5 ? 0 : failure == 6 ? 0x83 :
              failure == 8 || (failure == 9 && page == (base >> 12) + 1) ? 1 : 3);
    return failure != 3;
}

PVOID NTAPI MmMapIoSpace(PHYSICAL_ADDRESS address, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    assert(address.QuadPart == physical.QuadPart && bytes == length);
    assert((unsigned)cache == expectedCache);
    ++maps;
    return failure == 1 ? NULL : (PVOID)(ULONG_PTR)(base + 7);
}

VOID NTAPI MmUnmapIoSpace(PVOID address, SIZE_T bytes)
{
    assert(address == (PVOID)(ULONG_PTR)(base + 7) && bytes == length);
    ++unmaps;
}

static PVOID NTAPI ntMap(PHYSICAL_ADDRESS address, ULONG bytes, BOOLEAN cached)
{
    return MmMapIoSpace(address, bytes, (MEMORY_CACHING_TYPE)cached);
}

static VOID NTAPI ntUnlock(PVOID handle)
{
    assert(handle == (PVOID)(ULONG_PTR)(base + 4));
    ++unlocks;
}

PVOID WhSystemRoutine(const char *name)
{
    ++routineLookups;
    if (failure == 2) return NULL;
    if (!strcmp(name, "MmMapIoSpace")) return (PVOID)ntMap;
    if (!strcmp(name, "MmMapViewInSystemSpace")) return sessionFailure == 1 ? NULL : (PVOID)ntMapSystem;
    if (!strcmp(name, "MmUnmapViewInSystemSpace")) return sessionFailure == 2 ? NULL : (PVOID)ntUnmapSystem;
    if (!strcmp(name, "ExAllocatePoolWithTag")) return poolMode == 2 ? NULL : (PVOID)ntTaggedPool;
    if (!strcmp(name, "ExAllocatePool")) return (PVOID)ntLegacyPool;
    if (!strcmp(name, "ExRaiseStatus")) return poolMode == 4 ? NULL : (PVOID)ntPoolRaise;
    assert(!strcmp(name, "MmUnlockPagableImageSection"));
    return (PVOID)ntUnlock;
}

static void priorityPool(void)
{
    unsigned lookups;
    WhXpMemoryInit();
    lookups = routineLookups;
    memoryIrql = DISPATCH_LEVEL;
    assert(WhAllocatePriorityPool(0x111, 32, 1234, 40) == &section);
    assert(poolCalls == 1 && poolType == 1 && poolTag == 1234);
    assert(!WhAllocatePriorityPool(0x800, 32, 1234, 0) && poolCalls == 1);
    assert(routineLookups == lookups);
    memoryIrql = PASSIVE_LEVEL;
    poolMode = 2;
    WhXpMemoryInit();
    lookups = routineLookups;
    memoryIrql = DISPATCH_LEVEL;
    assert(WhAllocatePriorityPool(4, 32, 1234, 0) == &section);
    assert(poolCalls == 2 && poolType == 4 && poolTag == 0);
    poolMode = 3;
    assert(!WhAllocatePriorityPool(0, 32, 1234, 0) && !poolRaised);
    assert(!WhAllocatePriorityPool(16, 32, 1234, 32) && poolRaised == 1);
    assert(routineLookups == lookups);
    memoryIrql = PASSIVE_LEVEL;
    poolMode = 4;
    WhXpMemoryInit();
    lookups = routineLookups;
    assert(!WhAllocatePriorityPool(16, 32, 1234, 32) && poolRaised == 1);
    assert(routineLookups == lookups);
    failure = 2;
    WhXpMemoryInit();
    lookups = routineLookups;
    assert(!WhAllocatePriorityPool(16, 32, 1234, 32) && poolRaised == 1);
    assert(routineLookups == lookups);
    failure = 0;
}

static void sessionMappings(void)
{
    typedef NTSTATUS (NTAPI *MAP)(PVOID, PVOID *, SIZE_T *);
    typedef NTSTATUS (NTAPI *UNMAP)(PVOID);
    PVOID first = NULL, second = NULL;
    SIZE_T bytes = 0, secondBytes = 4096;
    ULONG profiles[] = { 0x0351, 0x0400 };
    unsigned i;
    assert(!WhXpSessionView(0x0310, TRUE) && !WhXpSessionView(0x0350, FALSE));
    assert(!WhXpSessionView(0x0500, TRUE));
    nt4SingleSession = FALSE;
    assert(!WhXpSessionView(0x0400, TRUE) && !WhXpSessionView(0x0400, FALSE));
    assert(WhXpSessionView(0x0351, TRUE) && WhXpSessionView(0x0351, FALSE));
    nt4SingleSession = TRUE;
    for (i = 0; i < sizeof(profiles) / sizeof(profiles[0]); ++i) {
        MAP map = (MAP)WhXpSessionView(profiles[i], TRUE);
        UNMAP unmap = (UNMAP)WhXpSessionView(profiles[i], FALSE);
        assert(map && unmap);
        sessionFailure = 1;
        assert(!WhXpSessionView(profiles[i], FALSE));
        assert(map(&section, &first, &bytes) == STATUS_NOT_SUPPORTED);
        sessionFailure = 2;
        assert(!WhXpSessionView(profiles[i], TRUE));
        assert(unmap(first) == STATUS_NOT_SUPPORTED);
        sessionFailure = 3;
        assert(map(&section, &first, &bytes) == STATUS_INSUFFICIENT_RESOURCES && !first && !bytes);
        sessionFailure = 0;
        assert(map(&section, &first, &bytes) == STATUS_SUCCESS && first && bytes == 4096);
        assert(map(&section, &second, &secondBytes) == STATUS_SUCCESS && second != first);
        sessionFailure = 4;
        assert(unmap(second) == STATUS_INVALID_PARAMETER && sessionViews == 2);
        sessionFailure = 0;
        assert(unmap(second) == STATUS_SUCCESS && unmap(first) == STATUS_SUCCESS && !sessionViews);
        first = NULL;
        bytes = 0;
    }
}

BOOLEAN WhHostedImageAddress(PVOID address)
{
    return address == (PVOID)(ULONG_PTR)base;
}

BOOLEAN NTAPI W120_MmIsAddressValid(PVOID address);

static ULONG directory[1024], tables[1024 * 1024];
static ULONG directoryPte;
static unsigned queryFails, pageQueries, viewsAvailable;

ULONG NTAPI WkW120QualifyPageQuery(ULONG (WK_CDECL *query)(ULONG, ULONG, PULONG, ULONG));

static ULONG WK_CDECL queryDirectory(ULONG first, ULONG count, PULONG entry, ULONG flags)
{
    assert(first == 0xffbfe && count == 1 && !flags);
    ++pageQueries;
    if (queryFails) return 0;
    *entry = directoryPte;
    return 1;
}

static unsigned long WK_CDECL allocateFixed(unsigned long count, unsigned long type, unsigned long vm,
    unsigned long alignment, unsigned long first, unsigned long limit, unsigned long *phys, unsigned long flags)
{
    assert(contiguousMode && count == 2 && type == 1 && !vm && first == 0x21 && limit == 0x40 &&
           !phys && flags == 15 && !uncachedPhase);
    ++contiguousCalls;
    if (contiguousFault == 1) return 0;
    contiguousFrame = alignment ? 0x24 : 0x23;
    if (contiguousFault == 2) contiguousFrame = 0x20;
    if (contiguousFault == 3) contiguousFrame = 0x3f;
    if (contiguousFault == 4 && alignment) contiguousFrame = 0x23;
    uncachedPhase = 2;
    return contiguousFault == 8 ? base + 1 : base;
}

static ULONG WK_CDECL queryUncached(ULONG first, ULONG count, PULONG entry, ULONG flags)
{
    if (first == 0xffbfe) return queryDirectory(first, count, entry, flags);
    assert(first >= base >> 12 && first <= (base >> 12) + 1 && count == 1 && !flags && uncachedPhase == 2);
    ++uncachedQueries;
    if (contiguousMode) {
        *entry = ((contiguousFrame + first - (base >> 12)) << 12) | (contiguousFault == 5 ? 0x13 : 3);
        if (contiguousFault == 6 && first != base >> 12) *entry += 4096;
        return contiguousFault != 7;
    }
    /* Different physical frames are valid, as long as both have the
     * cache-disable attribute and stay in the committed reservation. */
    *entry = (first == base >> 12 ? 0x334000UL : 0x120000UL) | (uncachedFailure == 5 ? 3 : 0x13);
    return uncachedFailure != 4;
}

static void noncachedMemory(void)
{
    static const WK_XP_9X_PAGES services = { reserveUncached, commitUncached, freeUncached, NULL, NULL, NULL, NULL, NULL, NULL, allocateFixed, 0 };
    PVOID memory;
    const SIZE_T bytes = 4097;
    assert(!W120_MmAllocateNonCachedMemory(bytes));
    assert(!WkW120SetPageServices(NULL));
    queryFails = 1;
    assert(!WkW120QualifyPageQuery(queryUncached));
    assert(!WkW120SetPageServices(&services));
    assert(!W120_MmAllocateNonCachedMemory(bytes));
    directoryPte = directory[WK_VMM_RECURSIVE_SLOT] = 0x123003;
    queryFails = 0;
    viewsAvailable = 1;
    assert(WkW120QualifyPageQuery(queryUncached));
    assert(WkW120SetPageServices(&services));
    assert(!W120_MmAllocateNonCachedMemory(0) && !W120_MmAllocateNonCachedMemory((SIZE_T)-1));
    memoryIrql = DISPATCH_LEVEL;
    assert(!W120_MmAllocateNonCachedMemory(bytes));
    memoryIrql = PASSIVE_LEVEL;
    for (uncachedFailure = 1; uncachedFailure <= 5; ++uncachedFailure) {
        assert(!W120_MmAllocateNonCachedMemory(bytes));
        assert(!uncachedPhase && !uncachedMetadata);
    }
    uncachedFailure = uncachedQueries = 0;
    memory = W120_MmAllocateNonCachedMemory(bytes);
    assert(memory == (PVOID)(ULONG_PTR)base && uncachedPhase == 2 && uncachedQueries == 2);
    assert(W120_MmIsNonPagedSystemAddressValid(memory));
    assert(!WkW120SetPageServices(NULL));
    assert(!W120_MmAllocateNonCachedMemory(bytes));
    assert(!W120_MmIsNonPagedSystemAddressValid(memory));
    W120_MmFreeNonCachedMemory(memory, bytes);
    assert(!uncachedPhase && !uncachedMetadata);
    assert(WkW120SetPageServices(&services));
    memory = W120_MmAllocateNonCachedMemory(bytes);
    assert(memory == (PVOID)(ULONG_PTR)base);
    assert(W120_MmIsNonPagedSystemAddressValid((PUCHAR)memory + 8191));
    assert(!W120_MmIsNonPagedSystemAddressValid((PUCHAR)memory + 8192));
    W120_MmFreeNonCachedMemory((PUCHAR)memory + 1, bytes);
    W120_MmFreeNonCachedMemory(memory, bytes - 1);
    uncachedFailure = 6;
    W120_MmFreeNonCachedMemory(memory, bytes);
    assert(uncachedPhase == 2 && uncachedMetadata == 1);
    uncachedFailure = 0;
    W120_MmFreeNonCachedMemory(memory, bytes);
    W120_MmFreeNonCachedMemory(memory, bytes);
    assert(!uncachedPhase && !uncachedMetadata);
    assert(!W120_MmIsNonPagedSystemAddressValid(memory));
}

static PHYSICAL_ADDRESS pa(LONGLONG value)
{
    PHYSICAL_ADDRESS address;
    address.QuadPart = value;
    return address;
}

static void contiguousMemory(void)
{
    const PHYSICAL_ADDRESS low = pa(0x20001), high = pa(0x3ffff), boundary = pa(0x4000);
    PVOID memory;

    contiguousMode = 1;
    assert(!W120_MmAllocateContiguousMemorySpecifyCache(0, low, high, boundary, MmCached));
    assert(!W120_MmAllocateContiguousMemorySpecifyCache(8192, pa(0x100000000LL), high, boundary, MmCached));
    assert(!W120_MmAllocateContiguousMemorySpecifyCache(8192, low, pa(-2), boundary, MmCached));
    assert(!W120_MmAllocateContiguousMemorySpecifyCache(8192, low, high, pa(0x3000), MmCached));
    assert(!W120_MmAllocateContiguousMemorySpecifyCache(8192, low, high, boundary, MmNonCached));
    assert(!W120_MmAllocateContiguousMemorySpecifyCache(8192, low, pa(0x21fff), boundary, MmCached));
    assert(!contiguousCalls);
    for (contiguousFault = 1; contiguousFault <= 8; ++contiguousFault) {
        assert(!W120_MmAllocateContiguousMemorySpecifyCache(8192, low, high, boundary, MmCached));
        assert(!uncachedPhase && !uncachedMetadata);
    }
    contiguousFault = contiguousCalls = 0;
    memory = W120_MmAllocateContiguousMemorySpecifyCache(8192, low, high, boundary, MmCached);
    assert(memory == (PVOID)(ULONG_PTR)base && contiguousCalls == 2 && uncachedMetadata == 1);
    assert(W120_MmIsNonPagedSystemAddressValid((PUCHAR)memory + 8191));
    W120_MmFreeNonCachedMemory(memory, 8192);
    W120_MmFreeContiguousMemorySpecifyCache(memory, 8192, MmNonCached);
    W120_MmFreeContiguousMemorySpecifyCache(memory, 8191, MmCached);
    assert(uncachedPhase == 2 && uncachedMetadata == 1);
    W120_MmFreeContiguousMemorySpecifyCache(memory, 8192, MmCached);
    assert(!uncachedPhase && !uncachedMetadata && !W120_MmIsNonPagedSystemAddressValid(memory));
    contiguousMode = 0;
}

ULONG_PTR WkTestVmmPageTables(const volatile ULONG **pageDirectory,
                            const volatile ULONG **pageTables)
{
    *pageDirectory = viewsAvailable ? directory : NULL;
    *pageTables = viewsAvailable ? tables : NULL;
    return 0x123018;
}

static void addressValidity(void)
{
    ULONG address = (3UL << 22) + (5UL << 12) + 42;
    ULONG leaf = address >> 12;
    PVOID view = (PVOID)(ULONG_PTR)0xff803000UL;
    assert(WkVmmRecursiveDirectory32(0x123003, 0x123018));
    assert(!WkVmmRecursiveDirectory32(0x124003, 0x123000));
    assert(!WkVmmRecursiveDirectory32(0x123002, 0x123000));
    assert(!WkVmmRecursiveDirectory32(0x123083, 0x123000));
    assert(!WkXpAddressValid32(directory, NULL, address));
    directory[3] = 0x80;
    assert(!WkXpAddressValid32(directory, NULL, address));
    directory[3] |= 1;
    assert(WkXpAddressValid32(directory, NULL, address));
    assert(WkXpAddressValid32(directory, NULL, (4UL << 22) - 1));
    directory[3] = 1;
    tables[leaf] = 0x800; /* Software transition bit without Present. */
    assert(!WkXpAddressValid32(directory, tables, address));
    tables[leaf] = 1;
    assert(WkXpAddressValid32(directory, tables, address));
    tables[leaf] = 0x81;
    directory[5] = 0x80;
    assert(WkXpAddressValid32(directory, tables, address));
    directory[5] |= 1;
    assert(!WkXpAddressValid32(directory, tables, address));

    assert(!W120_MmIsAddressValid(view) && !pageQueries);
    assert(!WkW120QualifyPageQuery(NULL) && !pageQueries);
    queryFails = 1;
    assert(!WkW120QualifyPageQuery(queryDirectory) && pageQueries == 1);
    assert(!W120_MmIsAddressValid(view) && pageQueries == 2);
    queryFails = 0;
    directoryPte = 0x123002;  /* Correct frame but absent. */
    assert(!W120_MmIsAddressValid(view));
    directoryPte = 0x124003;  /* Present mapping of a different frame. */
    assert(!W120_MmIsAddressValid(view));
    directoryPte = 0x123003;
    assert(!WkW120QualifyPageQuery(queryDirectory));
    assert(!W120_MmIsAddressValid(view));
    viewsAvailable = 1;
    tables[(1022UL << 10) + 3] = 1;
    tables[(1022UL << 10) + 5] = 0x81;
    assert(!W120_MmIsAddressValid((PVOID)(ULONG_PTR)0xff803000UL));
    directory[1022] = 0x123083;
    assert(!W120_MmIsAddressValid((PVOID)(ULONG_PTR)0xff803000UL));
    directory[1022] = 0x123003;
    assert(WkW120QualifyPageQuery(queryDirectory));
    assert(W120_MmIsAddressValid((PVOID)(ULONG_PTR)0xff803000UL));
    assert(!W120_MmIsAddressValid((PVOID)(ULONG_PTR)0xff805000UL));
}

static void nativeMappings(void)
{
    static const unsigned cache[] = { 0, 1, 2, 1, 0, 2 };
    unsigned i, lookups;
    WhXpMemoryInit();
    lookups = routineLookups;
    for (i = 0; i < sizeof(cache) / sizeof(cache[0]); ++i) {
        PVOID address;
        expectedCache = cache[i];
        address = W120_MmMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)(i + 0x100));
        assert(address == (PVOID)(ULONG_PTR)(base + 7));
        W120_MmUnmapVideoDisplay(address, length);
        address = WhMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)i);
        assert((address != NULL) == (expectedCache != WK_VIDEO_WC));
    }
    assert(maps == 10 && unmaps == 6);
    assert(!W120_MmMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)6));
    assert(!WhMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)-1));
    assert(!WhMapVideoDisplay(physical, 0, (MEMORY_CACHING_TYPE)1));
    assert(!W120_MmMapVideoDisplay(physical, 0, (MEMORY_CACHING_TYPE)1));
    physical.HighPart = 1;
    assert(!W120_MmMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)1));
    assert(!WhMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)1));
    physical.HighPart = -1;
    assert(!WkXpVideoRange(physical, 1));
    physical.HighPart = 0;
    physical.LowPart = 0xffffffffUL;
    assert(WkXpVideoRange(physical, 1) && !WkXpVideoRange(physical, 2));
    physical.LowPart = (firstFrame << 12) + 7;
    assert(maps == 10);
    failure = 1;
    expectedCache = 1;
    assert(!WhMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)1));
    assert(!W120_MmMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)1));
    assert(routineLookups == lookups);
    failure = 2;
    WhXpMemoryInit();
    lookups = routineLookups;
    assert(!WhMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)1));
    assert(routineLookups == lookups);
    WhUnlockResidentImageSection((PVOID)(ULONG_PTR)(base + 4));
    assert(unlocks == 0);
    failure = 0;
    WhUnlockResidentImageSection((PVOID)(ULONG_PTR)base);
    WhUnlockResidentImageSection((PVOID)(ULONG_PTR)(base + 4));
    assert(unlocks == 1 && maps == 12);
}

static void vmmMappings(void)
{
    PVOID address;
    assert(!WkVxdMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)0));
    assert(!WkVxdMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)2));
    assert(!WkVxdMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)6));
    assert(!WkVxdMapVideoDisplay(physical, 0, (MEMORY_CACHING_TYPE)1));
    assert(!commits && !leases && !releases);
    for (failure = 1; failure <= 10; ++failure) {
        assert(!WkVxdMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)1));
        assert(!leases && !committed && !locked);
    }
    assert(commits == 9 && locks == 8 && copies == 8 && releases == 9);
    assert(decommits == 8 && pageUnlocks == 7);
    failure = 0;
    address = WkVxdMapVideoDisplay(physical, length, (MEMORY_CACHING_TYPE)3);
    assert(address == (PVOID)(ULONG_PTR)(base + 7) && leases == 1);
    assert(!WkVxdReleaseVideoMapping(NULL, length));
    assert(!WkVxdReleaseVideoMapping(address, 0));
    assert(!WkVxdReleaseVideoMapping((PVOID)(ULONG_PTR)0xffffffffUL, 2));
    assert(leases == 1 && committed == 2 && locked == 2 && releases == 9);
    assert(WkVxdReleaseVideoMapping(address, length));
    assert(!leases && !committed && !locked);
    assert(releases == 10 && copies == 10 && locks == 9);
    assert(decommits == 9 && pageUnlocks == 8);
}

int main(void)
{
    physical.LowPart = (firstFrame << 12) + 7;
    addressValidity();
    nativeMappings();
    vmmMappings();
    sessionMappings();
    priorityPool();
    noncachedMemory();
    contiguousMemory();
    puts("wdxp_memory_test: page validity, video, uncached and contiguous mappings, NT session views and pool passed");
    return 0;
}
