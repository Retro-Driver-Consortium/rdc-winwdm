/* Native-service models for the actual host MDL and cache wrappers.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "../host/hpure.h"
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static int checks, failures, blocks, failAlloc, unmapped, unlocked, freed;
typedef void VOID, *PVOID;
typedef unsigned long ULONG;
typedef unsigned char *PUCHAR;
typedef int BOOLEAN, KIRQL, KSPIN_LOCK, NTSTATUS;
#define NTAPI
#define TRUE 1
#define FALSE 0
#define NonPagedPool 0
#define SynchronizationEvent 0
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER_2 (-2)
#define STATUS_INSUFFICIENT_RESOURCES (-3)
#define PAGE_SIZE 4096
#define PAGE_SHIFT 12
#define MDL_MAPPED_TO_SYSTEM_VA 1
#define MDL_PAGES_LOCKED 2
#define MDL_PARTIAL 4
#define MDL_SOURCE_IS_NONPAGED_POOL 8
#define MDL_PARENT_MAPPED_SYSTEM_VA 16
#define MDL_PARTIAL_HAS_BEEN_MAPPED 32
#define MDL_IO_SPACE 0x0800
typedef struct { void *StartVa, *MappedSystemVa; ULONG ByteOffset, ByteCount, MdlFlags; ULONG Frames[8]; } MDL, *PMDL;
#define MmGetMdlPfnArray(m) ((m)->Frames)
typedef struct { int Count, Contention; void *Owner; pthread_mutex_t Event; } FAST_MUTEX;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int initializing, proceed, ready, entries;
static void KeInitializeEvent(pthread_mutex_t *event, int type, int state)
{
    (void)type; (void)state;
    pthread_mutex_lock(&gate);
    initializing = 1;
    pthread_cond_broadcast(&changed);
    while (!proceed) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    pthread_mutex_init(event, NULL);
}
static void WhExAcquireFastMutex(FAST_MUTEX *mutex)
{
    pthread_mutex_lock(&mutex->Event);
    CHECK(ready && mutex->Count == 1);
}
static void WhExReleaseFastMutex(FAST_MUTEX *mutex) { pthread_mutex_unlock(&mutex->Event); }
static void *ExAllocatePool(int type, size_t bytes)
{
    (void)type;
    if (failAlloc) return NULL;
    ++blocks;
    return calloc(1, bytes);
}
static void ExFreePool(void *p) { if (p) { --blocks; free(p); } }
static int checkingLockedMap, mappingLockHeld;
static KSPIN_LOCK *heldMapLock, *nestedLock;
static int checkingReserved;
static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    if (checkingLockedMap) {
        if (mappingLockHeld) {
            CHECK(checkingReserved && !nestedLock && lock != heldMapLock);
            nestedLock = lock;
        } else heldMapLock = lock;
        ++mappingLockHeld;
    }
    *old = 0;
}
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    if (checkingLockedMap) {
        CHECK(mappingLockHeld && lock == (nestedLock ? nestedLock : heldMapLock) && old == 0);
        if (nestedLock) nestedLock = NULL;
        --mappingLockHeld;
    }
}
static WH_SPAN mappedSpan, lockedSpan;
static ULONG mappedFrames[8], lockedFrames[8], mappedPages;
static int mappingLive;
static PMDL mappingMdl;
static ULONG reservationBytes, releasedBytes;
static unsigned unmapCalls, userUnmapCalls, reservedClearFailures;
static PVOID reservationAddress, legacyAddress, reservedUserAddress;
static void MmUnmapLockedPages(PVOID base, PMDL m)
{
    ULONG n = m->ByteCount ? (m->ByteOffset + m->ByteCount + 4095) / 4096 : 0;
    if (checkingLockedMap) {
        if (checkingReserved && m == mappingMdl && base == reservedUserAddress) {
            CHECK(!mappingLockHeld);
            ++userUnmapCalls;
            return;
        }
        ++unmapCalls;
        if (m != mappingMdl) {
            CHECK(mappingLockHeld == !checkingReserved && base == reservationAddress && m->MappedSystemVa == base);
            CHECK(!m->StartVa && !m->ByteOffset && m->ByteCount == reservationBytes);
            CHECK(m->MdlFlags == MDL_MAPPED_TO_SYSTEM_VA);
        } else {
            CHECK(!checkingReserved && base == legacyAddress);
        }
        releasedBytes += n * PAGE_SIZE;
        m->MdlFlags &= ~(MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED);
        return;
    }
    CHECK(mappingLive && base == mappedSpan.MappedVa && m->StartVa == mappedSpan.StartVa);
    CHECK(m->ByteOffset == mappedSpan.ByteOffset && m->ByteCount == mappedSpan.ByteCount && n == mappedPages);
    CHECK(!memcmp(m->Frames, mappedFrames, n * sizeof(ULONG)));
    mappingLive = 0; unmapped += n;
    m->MappedSystemVa = NULL; m->MdlFlags &= ~MDL_MAPPED_TO_SYSTEM_VA;
}
static void MmUnlockPages(PMDL m)
{
    if (checkingReserved) CHECK(!(m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    else CHECK(!mappingLive && m->StartVa == lockedSpan.StartVa && m->ByteOffset == lockedSpan.ByteOffset);
    if (!checkingReserved) CHECK(m->ByteCount == lockedSpan.ByteCount && !memcmp(m->Frames, lockedFrames, 4 * sizeof(ULONG)));
    ++unlocked; m->MdlFlags &= ~MDL_PAGES_LOCKED;
}
static void IoFreeMdl(PMDL m) { (void)m; CHECK(!mappingLive); ++freed; }

typedef size_t SIZE_T;
typedef size_t ULONG_PTR;
typedef long long LONGLONG;
typedef const char *PCCHAR;
typedef struct { LONGLONG QuadPart; } PHYSICAL_ADDRESS;
typedef unsigned MEMORY_CACHING_TYPE;
typedef struct { void *Hal; } WH_DMA, *PDMA_ADAPTER;
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
static ULONG WhNtVersion;
static PVOID const nativeBase = (PVOID)0x80000000UL;
static const PHYSICAL_ADDRESS nativePhysical = { 0x100000 };
static ULONG directory[1024], table[1024];
static int nativeLive, nativeFrees, halFrees, cacheWalks, failRestore;
static ULONG cacheAtFree;
static int trackedAtFree;

static void WhLog(const char *message, ...)
{
    if (strstr(message, "could not clear reserved mapping")) ++reservedClearFailures;
}
static PVOID MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest)
{
    CHECK(!nativeLive && bytes == 2 * PAGE_SIZE);
    CHECK(highest.QuadPart >= nativePhysical.QuadPart + (LONGLONG)bytes - 1);
    nativeLive = 1;
    return nativeBase;
}
static VOID MmFreeContiguousMemory(PVOID base);
static PVOID WhMmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest)
{
    return MmAllocateContiguousMemory(bytes, highest);
}
static PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID base)
{
    CHECK(base == nativeBase);
    return nativePhysical;
}
static PVOID exportedHighestUserAddress;
static PVOID WhSystemRoutine(const char *name)
{
    static char processors = 1;
    if (!strcmp(name, "MmHighestUserAddress"))
        return exportedHighestUserAddress ? &exportedHighestUserAddress : NULL;
    CHECK(!strcmp(name, "KeNumberProcessors"));
    return &processors;
}
static BOOLEAN contiguousCpu(int *pae) { *pae = 0; return TRUE; }
static volatile ULONG *WhX86Directory(void)
{
    ++cacheWalks;
    return failRestore ? NULL : directory;
}
static volatile ULONG *WhX86Table(ULONG dir)
{
    if (!checkingLockedMap) CHECK(dir == 0x200);
    else CHECK(dir == 0x280 || dir == 0x10);
    return table;
}
static ULONG WkCcSaveDisable(void) { return 0; }
static void WkCcRestore(ULONG flags) { (void)flags; }
static void contiguousFlush(void) {}
static unsigned invalidations;
static ULONG invalidateBase;
static int pageCache, reloads;
static BOOLEAN WhX86PageCache(void) { return pageCache; }
static void WhX86ReloadDirectory(void) { ++reloads; }
static void WhX86Invalidate(ULONG address)
{
    if (checkingLockedMap) CHECK(address == invalidateBase + invalidations++ * PAGE_SIZE);
}
static BOOLEAN freeReserve(PVOID base, ULONG length, BOOLEAN checkLength)
{
    (void)base; (void)length; (void)checkLength;
    return FALSE;
}
static void HalFreeCommonBuffer(PVOID hal, ULONG length, PHYSICAL_ADDRESS logical, PVOID base, BOOLEAN cached)
{
    (void)hal; (void)length; (void)logical; (void)base; (void)cached;
    ++halFrees;
}
static int WhStrICmp(const char *a, const char *b) { return strcmp(a, b); }
static PVOID real(const char *module, const char *name)
{
    CHECK(!strcmp(module, "ntoskrnl.exe"));
    if (!WhStrICmp(name, "MmAllocateContiguousMemory")) return (PVOID)MmAllocateContiguousMemory;
    if (!WhStrICmp(name, "MmFreeContiguousMemory")) return (PVOID)MmFreeContiguousMemory;
    return NULL;
}

typedef int KPROCESSOR_MODE;
enum { KernelMode, UserMode };
enum { MmNonCached, MmCached, MmWriteCombined };
static unsigned legacyCalls, reserveCalls, flushes, bugchecks, raises, cpuCount;
static int badReservation;

static ULONG WhProcessorCount(BOOLEAN *known)
{
    CHECK(!known);
    return cpuCount;
}

static void flushLockedPages(BOOLEAN invalid, BOOLEAN allProcessors)
{
    CHECK(invalid && allProcessors && invalidations > 0 && (checkingReserved || invalidations == 2));
    ++flushes;
}

static void WhZero(PVOID data, SIZE_T bytes) { memset(data, 0, bytes); }

static PVOID MmMapIoSpace(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    CHECK(mappingLockHeld == !checkingReserved && physical.QuadPart == 0 && bytes == 2 * PAGE_SIZE && cache == MmCached);
    ++reserveCalls;
    reservationBytes = bytes;
    if (reservationAddress) {
        table[0] = 0x163;
        table[1] = badReservation ? 0x2163 : 0x1163;
    }
    return reservationAddress;
}

static PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    CHECK(mdl == mappingMdl && mappingLockHeld == (mode == KernelMode));
    ++legacyCalls;
    if (legacyAddress && mode == KernelMode) {
        mdl->MappedSystemVa = legacyAddress;
        mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    }
    return legacyAddress;
}

static void KeBugCheckEx(ULONG code, ULONG a, ULONG pages, ULONG c, ULONG d)
{
    CHECK(!mappingLockHeld && code == 0x3f && !a && pages == 2 && !c && !d);
    ++bugchecks;
}

#define STATUS_INVALID_ADDRESS ((NTSTATUS)0xc0000141)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bb)
#define hostHighestUserAddress ((PVOID)0x7ffeffffUL)
static jmp_buf raiseTarget;
static NTSTATUS raisedStatus;

static _Noreturn void ExRaiseStatus(NTSTATUS status)
{
    CHECK(!mappingLockHeld);
    ++raises;
    raisedStatus = status;
    longjmp(raiseTarget, 1);
}

/* hexport.c binds the video mapper; this test maps no display memory. */
static PVOID NTAPI WhMapVideoDisplay(PHYSICAL_ADDRESS p, SIZE_T b, MEMORY_CACHING_TYPE t) { (void)p; (void)b; (void)t; return NULL; }
#include "hwdm_under_test.h"

static void setupLockedMap(PMDL mdl)
{
    memset(mdl, 0, sizeof(*mdl));
    mdl->ByteOffset = 0x100;
    mdl->ByteCount = PAGE_SIZE;
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->Frames[0] = 0x123;
    mdl->Frames[1] = 0xabc;
    mappingMdl = mdl;
    directory[0x280] = directory[0x10] = 3;
    table[0] = 0x123163;
    table[1] = 0xabc163;
    checkingLockedMap = 1;
    badReservation = 0;
    reservationAddress = (PVOID)0xa0000000UL;
    invalidateBase = (ULONG)reservationAddress;
    legacyAddress = NULL;
    reservedUserAddress = (PVOID)0x04000100UL;
    userUnmapCalls = reservedClearFailures = 0;
    reserveCalls = legacyCalls = flushes = invalidations = unmapCalls = bugchecks = raises = 0;
    reservationBytes = releasedBytes = 0;
    cpuCount = 1;
    pageCache = 1;
    reloads = 0;
    lockedPagesFlushTb = flushLockedPages;
}

static void expectUserMapException(PMDL mdl, ULONG cache, PVOID base, ULONG bugcheck, NTSTATUS expected)
{
    raisedStatus = 0;
    if (!setjmp(raiseTarget)) {
        (void)mmMapLockedPagesSpecifyCache(mdl, UserMode, cache, base, bugcheck, 0);
        CHECK(0);
    }
    CHECK(raisedStatus == expected);
}

static void requestedUserMapping(void)
{
    static const struct { ULONG address, count; NTSTATUS status; } cases[] = {
        { 0x04000100UL, PAGE_SIZE, STATUS_INVALID_ADDRESS },
        { 0x7ffef000UL, PAGE_SIZE, STATUS_INVALID_ADDRESS },
        { 0x7fff0000UL, 1, STATUS_INVALID_ADDRESS },
        { 0x7ffee000UL, PAGE_SIZE, STATUS_NOT_SUPPORTED },   /* ends on the last user page: XP admits it */
        { 0x7ffef000UL, 1, STATUS_NOT_SUPPORTED },
        { 0xfffff000UL, PAGE_SIZE, STATUS_INVALID_ADDRESS },
        { 0x04000000UL, 0xffffffffUL, STATUS_INVALID_ADDRESS },
        { 0x7ffed000UL, PAGE_SIZE, STATUS_NOT_SUPPORTED },
        { 0x04000000UL, PAGE_SIZE, STATUS_NOT_SUPPORTED }
    };
    MDL mdl, before;
    unsigned i, bugcheck;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        for (bugcheck = 0; bugcheck <= 1; ++bugcheck) {
            setupLockedMap(&mdl);
            mdl.ByteCount = cases[i].count;
            memcpy(&before, &mdl, sizeof(before));
            expectUserMapException(&mdl, MmCached, (PVOID)cases[i].address, bugcheck, cases[i].status);
            CHECK(raises == 1 && !legacyCalls && !reserveCalls && !unmapCalls && !bugchecks);
            CHECK(!reservationBytes && !releasedBytes && !invalidations && !flushes && !reloads);
            CHECK(!memcmp(&mdl, &before, sizeof(mdl)));
            CHECK(table[0] == 0x123163 && table[1] == 0xabc163);
        }
    }

    setupLockedMap(&mdl);
    exportedHighestUserAddress = (PVOID)0xbffeffffUL;
    expectUserMapException(&mdl, MmCached, (PVOID)0xbffee000UL, FALSE, STATUS_NOT_SUPPORTED);
    expectUserMapException(&mdl, MmCached, (PVOID)0xbffef000UL, TRUE, STATUS_INVALID_ADDRESS);
    CHECK(raises == 2 && !legacyCalls && !reserveCalls && !unmapCalls);
    exportedHighestUserAddress = NULL;
}

static void legacyMappingSequences(void)
{
    static const ULONG bits[] = { 0x18, 0, 0x10, 0, 0x18, 0x10 };
    MDL mdl;
    PVOID buffer = (PVOID)0xa0000100UL, user = (PVOID)0x04000100UL;
    ULONG cache;

    for (cache = 0; cache < sizeof(bits) / sizeof(bits[0]); ++cache) {
        setupLockedMap(&mdl);
        mdl.MdlFlags |= MDL_PARTIAL | MDL_IO_SPACE;
        cpuCount = cache == 2 ? 2 : 1;
        CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, cache, user, FALSE, 32) == buffer);
        CHECK(reserveCalls == 1 && !legacyCalls && invalidations == 2 && flushes == (cache == 2));
        CHECK(table[0] == (0x123163 | bits[cache]) && table[1] == (0xabc163 | bits[cache]));
        CHECK(mdl.MappedSystemVa == buffer && mdl.MdlFlags == (MDL_PAGES_LOCKED | MDL_PARTIAL |
              MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED | MDL_IO_SPACE));
        CHECK(WhMapLockedPages(&mdl, KernelMode) == buffer && !legacyCalls);
    }
    for (cache = MmNonCached; cache <= MmWriteCombined; cache += 2) {
        setupLockedMap(&mdl);
        CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, cache, NULL, FALSE, 0) == buffer);
        CHECK(table[0] == 0x123163 && table[1] == 0xabc163);
    }
    setupLockedMap(&mdl);
    mdl.MappedSystemVa = reservationAddress;
    mdl.MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmCached, NULL, TRUE, 0) == buffer);
    mdl.MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmNonCached, NULL, FALSE, 0) == buffer);
    CHECK(!reserveCalls && !legacyCalls && !invalidations);
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, 6, NULL, TRUE, 0) == NULL);
    CHECK(!reserveCalls && !legacyCalls && !bugchecks && !raises);

    setupLockedMap(&mdl);
    reservationAddress = NULL;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmCached, NULL, FALSE, 0) == NULL);
    CHECK(reserveCalls == 1 && !legacyCalls && !bugchecks);
    legacyAddress = (PVOID)0xa0000000UL;
    mdl.MdlFlags |= MDL_IO_SPACE;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmNonCached, NULL, TRUE, 0) == buffer);
    CHECK(legacyCalls == 1 && !bugchecks && invalidations == 2 && table[1] == 0xabc17b);

    setupLockedMap(&mdl);
    reservationAddress = NULL;
    legacyAddress = (PVOID)0x80000000UL;
    mdl.MdlFlags |= MDL_IO_SPACE;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmNonCached, NULL, TRUE, 0) == NULL);
    CHECK(legacyCalls == 1 && unmapCalls == 1 && bugchecks == 1 && !invalidations);
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmCached, NULL, TRUE, 0) ==
          (PVOID)0x80000100UL);

    setupLockedMap(&mdl);
    badReservation = 1;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmCached, NULL, FALSE, 0) == NULL);
    CHECK(unmapCalls == 1 && releasedBytes == 2 * PAGE_SIZE && !legacyCalls && !bugchecks);
    CHECK(table[0] == 0x163 && !invalidations && mdl.MdlFlags == MDL_PAGES_LOCKED);

    setupLockedMap(&mdl);
    cpuCount = 0;
    lockedPagesFlushTb = NULL;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmCached, NULL, TRUE, 0) == NULL);
    CHECK(unmapCalls == 1 && releasedBytes == 2 * PAGE_SIZE && bugchecks == 1 && !invalidations);

    setupLockedMap(&mdl);
    pageCache = 0;
    mdl.MdlFlags |= MDL_IO_SPACE;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmNonCached, NULL, FALSE, 0) == NULL);
    CHECK(unmapCalls == 1 && !reloads && !invalidations);
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmCached, NULL, FALSE, 0) == buffer);
    CHECK(reloads == 1 && !invalidations && !flushes);

    setupLockedMap(&mdl);
    legacyAddress = (PVOID)0x04000000UL;
    invalidateBase = (ULONG)legacyAddress;
    cpuCount = 0;
    mdl.MdlFlags |= MDL_IO_SPACE;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, UserMode, 5, NULL, TRUE, 0) == user);
    CHECK(legacyCalls == 1 && flushes == 1 && table[0] == 0x123173 && table[1] == 0xabc173);
    CHECK(WhMapLockedPages(&mdl, UserMode) == legacyAddress);
    table[1] = 0xdef163;
    expectUserMapException(&mdl, MmNonCached, NULL, TRUE, STATUS_INSUFFICIENT_RESOURCES);
    CHECK(unmapCalls == 1 && raises == 1 && !bugchecks && invalidations == 2 && table[0] == 0x123173);
    legacyAddress = NULL;
    expectUserMapException(&mdl, MmCached, NULL, FALSE, STATUS_INSUFFICIENT_RESOURCES);
    CHECK(raises == 2 && unmapCalls == 1);

    setupLockedMap(&mdl);
    legacyAddress = reservationAddress;
    CHECK(WhMapLockedPages(&mdl, KernelMode) == reservationAddress && legacyCalls == 1);
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, KernelMode, MmCached, NULL, FALSE, 0) == buffer);
    CHECK(!reserveCalls && !mappingLockHeld);
    checkingLockedMap = 0;
}

static VOID MmFreeContiguousMemory(PVOID base)
{
    CHECK(nativeLive && base == nativeBase);
    cacheAtFree = (table[0] | table[1]) & WH_X86_CACHE;
    trackedAtFree = WhContiguousLookup(contiguous, base) != NULL;
    nativeLive = 0;
    ++nativeFrees;
}

static void setupContiguous(void)
{
    memset(contiguous, 0, sizeof(contiguous));
    directory[0x200] = WH_X86_PRESENT | WH_X86_WRITE;
    table[0] = nativePhysical.QuadPart | WH_X86_PRESENT | WH_X86_WRITE;
    table[1] = table[0] + PAGE_SIZE;
    nativeLive = nativeFrees = halFrees = cacheWalks = 0;
}

static void allocateUncached(void)
{
    PHYSICAL_ADDRESS zero = { 0 }, highest = { 0xffffffffUL };
    CHECK(mmAllocateContiguousMemorySpecifyCache(PAGE_SIZE + 1, zero, highest, zero,
                                                  WH_NONCACHED) == nativeBase);
    CHECK((table[0] & table[1] & WH_X86_CACHE) == WH_X86_CACHE);
    CHECK(WhContiguousLookup(contiguous, nativeBase) != NULL);
}

static void checkCachedFree(void)
{
    CHECK(nativeFrees == 1);
    CHECK(cacheAtFree == 0);
    CHECK(!trackedAtFree && WhContiguousLookup(contiguous, nativeBase) == NULL);
}

static void contiguousSequences(void)
{
    static const ULONG versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    PHYSICAL_ADDRESS highest = { 0xffffffffUL };
    WH_DMA adapter = { NULL };
    size_t i;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        VOID (NTAPI *release)(PVOID);
        WhNtVersion = versions[i];
        release = (VOID (NTAPI *)(PVOID))resolveContiguous("MmFreeContiguousMemory");
        setupContiguous();
        allocateUncached();
        release(nativeBase);
        checkCachedFree();

        setupContiguous();
        CHECK(MmAllocateContiguousMemory(2 * PAGE_SIZE, highest) == nativeBase);
        release(nativeBase);
        checkCachedFree();
        CHECK(cacheWalks == 0);
    }

    setupContiguous();
    allocateUncached();
    mmFreeContiguousMemorySpecifyCache(nativeBase, PAGE_SIZE + 1, WH_CACHED);
    checkCachedFree();

    setupContiguous();
    allocateUncached();
    freeCommon(&adapter, PAGE_SIZE + 1, nativePhysical, nativeBase, FALSE);
    checkCachedFree();
    CHECK(halFrees == 0);

    setupContiguous();
    allocateUncached();
    failRestore = 1;
    WhMmFreeContiguousMemory(nativeBase);
    CHECK(nativeFrees == 0 && WhContiguousLookup(contiguous, nativeBase) != NULL);
    failRestore = 0;
    WhMmFreeContiguousMemory(nativeBase);
    checkCachedFree();
}

static unsigned char memory[32768], mapping[32768];
static void mapNow(PMDL m)
{
    CHECK(!mappingLive);
    m->MappedSystemVa = mapping + m->ByteOffset;
    m->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    mappedSpan = spanOf(m);
    mappedPages = spanPagesOf(&mappedSpan);
    memcpy(mappedFrames, m->Frames, mappedPages * sizeof(ULONG));
    mappingLive = 1;
}
static void setup(PMDL m)
{
    ULONG i;
    memset(m, 0, sizeof(*m));
    m->StartVa = memory; m->ByteOffset = 256; m->ByteCount = 3 * 4096;
    m->MdlFlags = MDL_PAGES_LOCKED;
    for (i = 0; i < 4; ++i) m->Frames[i] = 100 + i;
    lockedSpan = spanOf(m); memcpy(lockedFrames, m->Frames, sizeof(lockedFrames));
}
static void sequences(void)
{
    int remap, ending;
    for (remap = 0; remap < 2; ++remap) for (ending = 0; ending < 2; ++ending) {
        MDL m;
        WH_PAGES_RECORD pages = {0};
        WH_SPAN now;
        int expected = 0, before = unmapped, unlockBefore = unlocked;
        setup(&m);
        pages.Mdl = &m;
        WhPagesRecordPut(&pagesRecords, &pages);
        if (remap) mapNow(&m);
        CHECK(mmAdvanceMdl(&m, 4096) == 0);
        if (remap) { expected += mappedPages; mmUnmapLockedPages(m.MappedSystemVa, &m); }
        mapNow(&m); expected += mappedPages;
        CHECK(mmAdvanceMdl(&m, 4096) == 0);
        now = spanOf(&m);
        if (ending == 0) {
            mmUnmapLockedPages(m.MappedSystemVa, &m);
            CHECK(m.StartVa == now.StartVa && m.ByteOffset == now.ByteOffset && m.ByteCount == now.ByteCount && m.Frames[0] == 102);
        }
        ioFreeMdl(&m);
        /* The free unlocks no page itself (an owned MDL's pages are not
         * unlocked by the driver). */
        CHECK(unlocked == unlockBefore && unmapped - before == expected && blocks == 0 && advanced == NULL);
        CHECK(WhPagesRecordTake(&pagesRecords, &m) == &pages);
    }
    {
        MDL m;
        WH_PAGES_RECORD pages = {0};
        setup(&m); failAlloc = 1;
        pages.Mdl = &m;
        WhPagesRecordPut(&pagesRecords, &pages);
        mapNow(&m);
        CHECK(mmAdvanceMdl(&m, 4096) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(m.StartVa == lockedSpan.StartVa && m.ByteCount == lockedSpan.ByteCount && m.Frames[0] == 100 && !advanced);
        failAlloc = 0;
        mmUnmapLockedPages(m.MappedSystemVa, &m);
        ioFreeMdl(&m);
        CHECK(WhPagesRecordTake(&pagesRecords, &m) == &pages);
    }
    {
        MDL m, before;
        setup(&m);
        before = m;
        CHECK(mmAdvanceMdl(&m, m.ByteCount) == STATUS_INVALID_PARAMETER_2);
        CHECK(mmAdvanceMdl(&m, 4096) == STATUS_NOT_SUPPORTED);
        CHECK(mmAdvanceMdl(&m, 0) == STATUS_SUCCESS && !memcmp(&m, &before, sizeof(m)));
        mapNow(&m);
        before = m;
        CHECK(mmAdvanceMdl(&m, 8) == STATUS_NOT_SUPPORTED && !memcmp(&m, &before, sizeof(m)));
        /* Native completion bypasses the host's wrappers. */
        MmUnmapLockedPages(m.MappedSystemVa, &m);
        MmUnlockPages(&m);
        setup(&m);
        mmUnlockPages(&m);
        setup(&m);
        CHECK(mmAdvanceMdl(&m, 8) == STATUS_SUCCESS);
        CHECK(m.ByteOffset == 264 && m.Frames[0] == 100 && !advanced);
    }
}
static void *initialize(void *unused)
{
    (void)unused; sdInitialize();
    pthread_mutex_lock(&gate); ready = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate);
    return NULL;
}
static void *firstCall(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&gate);
    while (!ready) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    WkSdLock(); ++entries; WkSdUnlock();
    return NULL;
}
static void reservedMappingSequences(void)
{
    const ULONG tag = 7;
    const PVOID expected = (PVOID)0xa0000000UL, mapped = (PVOID)0xa0000100UL;
    MDL mdl, other;
    PVOID base;
    int before;

    setupLockedMap(&mdl);
    checkingReserved = 1;
    cpuCount = 2;
    before = blocks;
    CHECK(!mmAllocateMappingAddress(0, tag) && !reserveCalls && blocks == before);
    failAlloc = 1;
    CHECK(!mmAllocateMappingAddress(PAGE_SIZE + 1, tag) && !reserveCalls && blocks == before);
    failAlloc = 0;
    reservationAddress = NULL;
    CHECK(!mmAllocateMappingAddress(PAGE_SIZE + 1, tag) && reserveCalls == 1 && blocks == before);
    reservationAddress = expected;
    badReservation = 1;
    CHECK(!mmAllocateMappingAddress(PAGE_SIZE + 1, tag));
    CHECK(unmapCalls == 1 && releasedBytes == 2 * PAGE_SIZE && blocks == before);
    CHECK(!invalidations && !flushes && table[0] == 0x163 && table[1] == 0x2163);

    badReservation = 0;
    table[2] = 0x567163;
    base = mmAllocateMappingAddress(PAGE_SIZE + 1, tag);
    CHECK(base == expected && reserveCalls == 3 && blocks == before + 1);
    CHECK(!table[0] && !table[1] && table[2] == 0x567163 && invalidations == 2 && flushes == 1);
    if (base != expected) {
        if (base) mmFreeMappingAddress(base, tag);
        checkingReserved = checkingLockedMap = 0;
        return;
    }
    invalidations = 0;
    other = mdl;
    mdl.ByteCount = 2 * PAGE_SIZE;
    CHECK(!mmMapLockedPagesWithReservedMapping(base, tag, &mdl, MmCached));
    mdl.ByteCount = PAGE_SIZE;
    CHECK(!mmMapLockedPagesWithReservedMapping(mapped, tag, &mdl, MmCached));
    CHECK(!mmMapLockedPagesWithReservedMapping(base, tag + 1, &mdl, MmCached));
    CHECK(!mmMapLockedPagesWithReservedMapping(base, tag, &mdl, 6));
    table[1] = 0x163;
    CHECK(!mmMapLockedPagesWithReservedMapping(base, tag, &mdl, MmCached));
    CHECK(!table[0] && table[1] == 0x163 && !invalidations && !legacyCalls);
    table[1] = 0;
    mdl.ByteCount = 100;
    mdl.MdlFlags |= MDL_PARTIAL;
    CHECK(mmMapLockedPagesWithReservedMapping(base, tag, &mdl, MmWriteCombined) == mapped);
    CHECK(table[0] == 0x123063 && !table[1] && table[2] == 0x567163 && invalidations == 1 && flushes == 2);
    CHECK(mdl.MdlFlags == (MDL_PAGES_LOCKED | MDL_PARTIAL | MDL_MAPPED_TO_SYSTEM_VA |
          MDL_PARTIAL_HAS_BEEN_MAPPED));
    /* XP wdm.h: the mapped branch of MmGetSystemAddressForMdlSafe reads this field. */
    CHECK(mdl.MappedSystemVa == base && WhMapLockedPages(&mdl, KernelMode) == base);
    CHECK(!mmMapLockedPagesWithReservedMapping(base, tag, &other, MmCached));
    mmFreeMappingAddress(base, tag);
    mmUnmapReservedMapping(base, tag + 1, &mdl);
    mmUnmapReservedMapping(mapped, tag, &other);
    CHECK(unmapCalls == 1 && table[0] == 0x123063 && blocks == before + 1);
    invalidations = 0;
    mmUnmapReservedMapping(mapped, tag, &mdl);
    CHECK(!table[0] && !table[1] && invalidations == 1 && flushes == 3);
    CHECK(mdl.MappedSystemVa == base && mdl.MdlFlags == (MDL_PAGES_LOCKED | MDL_PARTIAL));
    invalidations = 0;
    CHECK(mmMapLockedPagesWithReservedMapping(base, tag, &mdl, MmCached) == mapped);
    invalidations = 0;
    mmUnmapReservedMapping(base, tag, &mdl);
    CHECK(!table[0] && !table[1] && invalidations == 1 && mdl.MappedSystemVa == base);

    mdl.MdlFlags = MDL_PAGES_LOCKED;
    mdl.ByteCount = PAGE_SIZE;
    invalidations = 0;
    CHECK(mmMapLockedPagesWithReservedMapping(base, tag, &mdl, MmNonCached) == mapped);
    CHECK(table[0] == 0x123063 && table[1] == 0xabc063);
    CHECK(mdl.MdlFlags == (MDL_PAGES_LOCKED | MDL_MAPPED_TO_SYSTEM_VA));
    invalidations = 0;
    legacyAddress = (PVOID)0x04000000UL;
    CHECK(mmMapLockedPagesSpecifyCache(&mdl, UserMode, MmCached, NULL, FALSE, 0) == reservedUserAddress);
    mmUnmapLockedPages(reservedUserAddress, &mdl);
    CHECK(userUnmapCalls == 1 && !invalidations && mappings->Mdl == &mdl);
    CHECK(mdl.MdlFlags & MDL_MAPPED_TO_SYSTEM_VA);
    if (userUnmapCalls) {
        int beforeUnlock = unlocked, beforeFree = freed;
        directory[0x280] = 0;
        mmUnmapLockedPages(mapped, &mdl);
        mmUnlockPages(&mdl);
        ioFreeMdl(&mdl);
        CHECK(reservedClearFailures == 3 && unlocked == beforeUnlock && freed == beforeFree);
        CHECK(mappings->Mdl == &mdl && table[0] == 0x123063 && table[1] == 0xabc063 && !invalidations);
        directory[0x280] = 3;
        mmUnmapLockedPages(mapped, &mdl);
    }
    CHECK(!table[0] && !table[1] && unmapCalls == 1 && invalidations == 2);
    invalidations = 0;
    CHECK(mmMapLockedPagesWithReservedMapping(base, tag, &mdl, MmCached) == mapped);
    /* XP SP3 refuses an advance of the whole byte count, and the host
     * refuses one of a mapped probed MDL it does not own (mmAdvanceMdl):
     * the reserved mapping and the span stay as mapped until the unlock. */
    CHECK(mmAdvanceMdl(&mdl, PAGE_SIZE) == STATUS_INVALID_PARAMETER_2);
    CHECK(mmAdvanceMdl(&mdl, 8) == STATUS_NOT_SUPPORTED && mdl.ByteOffset == 0x100 && !advanced);
    invalidations = 0;
    mmUnlockPages(&mdl);
    CHECK(!table[0] && !table[1] && unmapCalls == 1 && invalidations == 2 && advanced == NULL);
    CHECK(mdl.ByteOffset == 0x100 && mdl.ByteCount == PAGE_SIZE && mdl.MdlFlags == 0);
    mdl.MdlFlags = MDL_PAGES_LOCKED | MDL_IO_SPACE;
    invalidations = 0;
    CHECK(mmMapLockedPagesWithReservedMapping(base, tag, &mdl, MmNonCached) == mapped);
    CHECK(table[0] == 0x12307b && table[1] == 0xabc07b);
    invalidations = 0;
    ioFreeMdl(&mdl);
    CHECK(!table[0] && !table[1] && unmapCalls == 1 && invalidations == 2);

    mmFreeMappingAddress(base, tag + 1);
    CHECK(unmapCalls == 1 && blocks == before + 1);
    mmFreeMappingAddress(base, tag);
    CHECK(unmapCalls == 2 && releasedBytes == 4 * PAGE_SIZE && blocks == before);
    CHECK(legacyCalls == 1 && !bugchecks && !raises && mappings == NULL);
    checkingReserved = checkingLockedMap = 0;
}

int main(void)
{
    pthread_t init, callers[2];
    void *p;
    pthread_create(&init, NULL, initialize, NULL);
    pthread_mutex_lock(&gate);
    while (!initializing) pthread_cond_wait(&changed, &gate);
    pthread_mutex_unlock(&gate);
    pthread_create(&callers[0], NULL, firstCall, NULL);
    pthread_create(&callers[1], NULL, firstCall, NULL);
    pthread_mutex_lock(&gate);
    CHECK(!ready && entries == 0); /* initialization suspended: hosted entry unavailable */
    proceed = 1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&gate);
    pthread_join(init, NULL); pthread_join(callers[0], NULL); pthread_join(callers[1], NULL);
    CHECK(entries == 2);
    p = WkSdAllocate(32); CHECK(p && blocks == 1); WkSdFree(p);
    sequences();
    contiguousSequences();
    requestedUserMapping();
    legacyMappingSequences();
    reservedMappingSequences();
    printf("hwdm_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
