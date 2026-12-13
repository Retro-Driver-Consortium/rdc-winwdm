/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dma_host/ntddk.h"

#define NTKERNELAPI
#define TRUE 1
#define PAGE_SHIFT 12
#define PAGE_SIZE (1u << PAGE_SHIFT)
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2

typedef size_t SIZE_T;
typedef uintptr_t ULONG_PTR;
typedef unsigned char KIRQL;
typedef unsigned KSPIN_LOCK;
typedef PHYSICAL_ADDRESS *PPHYSICAL_ADDRESS;
typedef int POOL_TYPE;
#define NonPagedPool 0
typedef struct { int unused; } DMA_ADAPTER, *PDMA_ADAPTER;
typedef struct {
    BOOLEAN Master, ScatterGather, Dma32BitAddresses, Dma64BitAddresses;
} DEVICE_DESCRIPTION, *PDEVICE_DESCRIPTION;

static KIRQL currentIrql;
static unsigned halAllocations, halFrees, mmAllocations, mmFrees;
static unsigned lockInitializations;
static ULONG maxReserve, attempts[3];
static BOOLEAN halSucceeds, gap;
static PVOID halBuffer;
static PVOID nativeBuffer;
static unsigned nativeCalls, nativeFrees;
static SIZE_T nativeBytes;
static PHYSICAL_ADDRESS nativeHighest;
static BOOLEAN hostedRequest;
static uint64_t physicalBase;
static char halTrace[160], pathTrace[160];
#define PAGE_STORE_PAGES 8
static unsigned pageNext, pageAllocations, pageFrees, recordAllocations, recordFrees;
static BOOLEAN pageFails, recordFails, pageInUse[PAGE_STORE_PAGES];
static uint64_t pagePhysicalBase;

#define WH_DMA_TEST
#define FIELD_OFFSET(type, field) offsetof(type, field)
static PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID);
static VOID KeInitializeSpinLock(KSPIN_LOCK *);
static VOID KeAcquireSpinLock(KSPIN_LOCK *, KIRQL *);
static VOID KeReleaseSpinLock(KSPIN_LOCK *, KIRQL);
static KIRQL KeGetCurrentIrql(void);
static void WhZero(PVOID, SIZE_T);
static void WhLog(const char *, ...);
static PVOID WhAlloc(POOL_TYPE, SIZE_T);
static void WhFree(PVOID);
#include "../host/hdma.c"

static _Alignas(PAGE_SIZE) unsigned char storage[WH_DMA_RESERVE_BYTES + 2 * PAGE_SIZE];
static unsigned char *const pool = storage + PAGE_SIZE;
static _Alignas(PAGE_SIZE) unsigned char pageStore[PAGE_STORE_PAGES * PAGE_SIZE];

PVOID HalAllocateCommonBuffer(PADAPTER_OBJECT adapter, ULONG length, PHYSICAL_ADDRESS *logical, BOOLEAN cached)
{
    (void)adapter;
    (void)length;
    assert(cached);
    assert(!commonLock);
    assert(logical->QuadPart == -1);
    ++halAllocations;
    if (!halSucceeds) return NULL;
    logical->QuadPart = 0x535000;
    return halBuffer;
}

VOID HalFreeCommonBuffer(PADAPTER_OBJECT adapter, ULONG length, PHYSICAL_ADDRESS logical, PVOID buffer, BOOLEAN cached)
{
    (void)adapter;
    assert(!commonLock);
    assert(length == PAGE_SIZE + 1);
    assert(logical.QuadPart == 0x535000);
    assert(buffer == halBuffer);
    assert(cached);
    ++halFrees;
}

PVOID MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest)
{
    assert(!commonLock);
    if (hostedRequest) {
        ++nativeCalls;
        nativeBytes = bytes;
        nativeHighest = highest;
        return nativeBuffer;
    }
    assert(currentIrql == PASSIVE_LEVEL);
    assert(lockInitializations == 1);
    assert(bytes <= WH_DMA_RESERVE_BYTES);
    assert(highest.QuadPart == 0xFFFFFFFFULL);
    assert(mmAllocations < sizeof(attempts) / sizeof(attempts[0]));
    attempts[mmAllocations++] = (ULONG)bytes;
    if (bytes > maxReserve) return NULL;
    memset(pool, 0xa5, bytes);
    return pool;
}

VOID MmFreeContiguousMemory(PVOID buffer)
{
    assert(!commonLock);
    if (hostedRequest) {
        assert(nativeBuffer && buffer == nativeBuffer);
        ++nativeFrees;
        return;
    }
    assert(buffer == pool);
    ++mmFrees;
}

PVOID MmAllocateNonCachedMemory(SIZE_T bytes)
{
    unsigned char *page;

    assert(!commonLock);
    assert(currentIrql == PASSIVE_LEVEL);
    assert(bytes == PAGE_SIZE);
    if (pageFails) return NULL;
    assert(pageNext < PAGE_STORE_PAGES);
    assert(!pageInUse[pageNext]);
    pageInUse[pageNext] = TRUE;
    page = pageStore + pageNext++ * PAGE_SIZE;
    memset(page, 0xa5, PAGE_SIZE);
    ++pageAllocations;
    return page;
}

VOID MmFreeNonCachedMemory(PVOID buffer, SIZE_T bytes)
{
    size_t offset = (uintptr_t)buffer - (uintptr_t)pageStore;

    assert(!commonLock);
    assert(bytes == PAGE_SIZE);
    assert(offset < sizeof(pageStore) && !(offset & (PAGE_SIZE - 1)));
    assert(pageInUse[offset / PAGE_SIZE]);   /* no double or stray free */
    pageInUse[offset / PAGE_SIZE] = FALSE;
    ++pageFrees;
}

static PVOID WhAlloc(POOL_TYPE type, SIZE_T bytes)
{
    assert(type == NonPagedPool);
    assert(!commonLock);
    if (recordFails) return NULL;
    ++recordAllocations;
    return malloc(bytes);
}

static void WhFree(PVOID block)
{
    assert(!commonLock);
    assert(block);
    ++recordFrees;
    free(block);
}

BOOLEAN WhFreeTrackedContiguousMemory(PVOID buffer, const SIZE_T *bytes)
{
    (void)buffer;
    assert(!bytes && !commonLock);
    return 0;
}

static PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID buffer)
{
    size_t offset = (uintptr_t)buffer - (uintptr_t)pool;
    PHYSICAL_ADDRESS physical;

    assert(!commonLock);
    if ((uintptr_t)buffer - (uintptr_t)pageStore < sizeof(pageStore)) {
        physical.QuadPart = pagePhysicalBase + ((uintptr_t)buffer - (uintptr_t)pageStore);
        return physical;
    }
    assert(offset < WH_DMA_RESERVE_BYTES);
    physical.QuadPart = physicalBase + offset + (gap && offset == PAGE_SIZE ? PAGE_SIZE : 0);
    return physical;
}

static VOID KeInitializeSpinLock(KSPIN_LOCK *lock)
{
    assert(!commonBase);
    ++lockInitializations;
    *lock = 0;
}

static VOID KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    assert(lockInitializations == 1);
    assert(!*lock);
    *old = currentIrql;
    *lock = 1;
}

static VOID KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    assert(*lock);
    assert(old == currentIrql);
    *lock = 0;
}

static KIRQL KeGetCurrentIrql(void)
{
    return currentIrql;
}

static void WhZero(PVOID buffer, SIZE_T length)
{
    assert(!commonLock);
    memset(buffer, 0, length);
}

static void WhLog(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    if (strstr(format, "HalAllocateCommonBuffer"))
        vsnprintf(halTrace, sizeof(halTrace), format, args);
    else
        vsnprintf(pathTrace, sizeof(pathTrace), format, args);
    va_end(args);
}

static void reset(void)
{
    assert(!commonBase && !commonPages && !commonFallback);
    assert(recordAllocations == recordFrees && pageAllocations == pageFrees);
    pageNext = pageAllocations = pageFrees = recordAllocations = recordFrees = 0;
    pageFails = recordFails = FALSE;
    memset(pageInUse, 0, sizeof(pageInUse));
    pagePhysicalBase = 0x03000000;
    currentIrql = PASSIVE_LEVEL;
    halAllocations = halFrees = mmAllocations = mmFrees = lockInitializations = 0;
    maxReserve = WH_DMA_RESERVE_BYTES;
    halSucceeds = gap = hostedRequest = FALSE;
    nativeBuffer = NULL;
    nativeCalls = nativeFrees = 0;
    halBuffer = storage;
    physicalBase = 0x02000000;
}

static void testReserveInit(void)
{
    reset();
    WhDmaReserveInit(0x0351);
    WhDmaReserveInit(0x0400);
    assert(!lockInitializations && !mmAllocations && !commonBase);

    reset();
    maxReserve = 512 * 1024;
    WhDmaReserveInit(0x0310);
    assert(lockInitializations == 1 && mmAllocations == 3 && commonBase == pool);
    assert(attempts[0] == 1024 * 1024 && attempts[1] == 768 * 1024 && attempts[2] == 512 * 1024);
    assert(strstr(pathTrace, "reserve 524288 bytes"));
    WhDmaReserveExit();
    assert(mmFrees == 1 && !commonBase);
    WhDmaReserveExit();
    assert(mmFrees == 1);

    reset();
    maxReserve = 0;
    WhDmaReserveInit(0x0350);
    assert(lockInitializations == 1 && mmAllocations == 3 && !commonBase);
    assert(strstr(pathTrace, "MmAllocateContiguousMemory returned NULL"));
    WhDmaReserveExit();
    assert(!mmFrees);
}

static void testCommonBuffers(void)
{
    WH_DMA dma = {0};
    DEVICE_DESCRIPTION description = {0};
    PHYSICAL_ADDRESS logical, firstLogical, secondLogical;
    PVOID buffer, first, second;
    ULONG i, length = PAGE_SIZE + 1;

    description.Master = TRUE;
    description.Dma64BitAddresses = TRUE;
    assert(!description.Dma32BitAddresses);
    setDmaCapabilities(&dma, &description);
    assert(dma.Master && dma.Wide && description.Dma32BitAddresses);

    reset();
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(!mmAllocations && strstr(pathTrace, "no early reserve"));

    reset();
    WhDmaReserveInit(0x0350);
    assert(mmAllocations == 1 && attempts[0] == WH_DMA_RESERVE_BYTES && !halAllocations);
    halSucceeds = TRUE;
    buffer = allocateCommon(&dma.Public, length, &logical, TRUE);
    assert(buffer == halBuffer && logical.QuadPart == 0x535000);
    assert(strstr(halTrace, "(2 pages)") && strstr(pathTrace, "path HAL"));
    freeCommon(&dma.Public, length, logical, buffer, TRUE);
    assert(halFrees == 1 && !mmFrees);

    halSucceeds = FALSE;
    first = allocateCommon(&dma.Public, length, &firstLogical, TRUE);
    assert(first == pool && firstLogical.QuadPart == 0x02000000);
    assert(strstr(halTrace, "ffffffff:ffffffff") && strstr(pathTrace, "path reserve"));
    for (i = 0; i < length; ++i) assert(!pool[i]);
    assert(pool[length] == 0xa5);

    second = allocateCommon(&dma.Public, 100 * PAGE_SIZE, &secondLogical, TRUE);
    assert(second == pool + 2 * PAGE_SIZE && secondLogical.QuadPart == 0x02002000);
    assert(!allocateCommon(&dma.Public, 155 * PAGE_SIZE, &logical, TRUE));
    assert(strstr(pathTrace, "reserve has no free run of 155 pages"));

    freeCommon(&dma.Public, length + 1, firstLogical, first, TRUE);
    assert(strstr(pathTrace, "reserve free refused"));
    buffer = allocateCommon(&dma.Public, length, &logical, TRUE);
    assert(buffer == pool + 102 * PAGE_SIZE);
    freeCommon(&dma.Public, length, logical, buffer, TRUE);

    freeCommon(&dma.Public, length, firstLogical, first, TRUE);
    assert(strstr(pathTrace, "path reserve freed"));
    assert(!allocateCommon(&dma.Public, 155 * PAGE_SIZE, &logical, TRUE));
    buffer = allocateCommon(&dma.Public, length, &logical, TRUE);
    assert(buffer == first && logical.QuadPart == firstLogical.QuadPart);
    freeCommon(&dma.Public, length, logical, buffer, TRUE);
    freeCommon(&dma.Public, 100 * PAGE_SIZE, secondLogical, second, TRUE);
    assert(halFrees == 1 && !mmFrees && mmAllocations == 1);

    description.Master = FALSE;
    setDmaCapabilities(&dma, &description);
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "path skipped: Master=0 Wide=1 Narrow=0 length=4097 IRQL=0"));
    description.Master = TRUE;
    setDmaCapabilities(&dma, &description);
    currentIrql = 2;
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "path skipped: Master=1 Wide=1 Narrow=0 length=4097 IRQL=2"));
    currentIrql = PASSIVE_LEVEL;
    assert(!allocateCommon(&dma.Public, 0, &logical, TRUE));
    assert(strstr(pathTrace, "path skipped: Master=1 Wide=1 Narrow=0 length=0 IRQL=0"));
    dma.Wide = FALSE;
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "path skipped: Master=1 Wide=0 Narrow=0 length=4097 IRQL=0"));

    description.Dma32BitAddresses = FALSE;
    description.Dma64BitAddresses = FALSE;
    setDmaCapabilities(&dma, &description);
    assert(dma.Wide && dma.Narrow);
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "path skipped: Master=1 Wide=1 Narrow=1 length=4097 IRQL=0"));
    assert(mmAllocations == 1);

    WhDmaReserveExit();
    assert(mmFrees == 1);
}

static void testFreeRouting(void)
{
    WH_DMA dma = {0};
    DEVICE_DESCRIPTION description = {0};
    PHYSICAL_ADDRESS halLogical, reserveLogical;
    PVOID hal, reserve;
    ULONG order, length = PAGE_SIZE + 1;

    description.Master = description.Dma32BitAddresses = TRUE;
    setDmaCapabilities(&dma, &description);
    reset();
    WhDmaReserveInit(0x0350);

    for (order = 0; order < 2; ++order) {
        halBuffer = order ? pool + WH_DMA_RESERVE_BYTES : pool - 1;
        halSucceeds = TRUE;
        hal = allocateCommon(&dma.Public, length, &halLogical, TRUE);
        assert(hal == halBuffer);

        halSucceeds = FALSE;
        reserve = allocateCommon(&dma.Public, length, &reserveLogical, TRUE);
        assert(reserve == pool);
        if (order) {
            freeCommon(&dma.Public, length, reserveLogical, reserve, TRUE);
            assert(halFrees == order);
            freeCommon(&dma.Public, length, halLogical, hal, TRUE);
        } else {
            freeCommon(&dma.Public, length, halLogical, hal, TRUE);
            assert(halFrees == order + 1);
            freeCommon(&dma.Public, length, reserveLogical, reserve, TRUE);
        }
        assert(halFrees == order + 1 && !mmFrees);
        assert(RtlAreBitsClear(&commonMap, 0, commonMap.SizeOfBitMap));
    }
    WhDmaReserveExit();
    assert(mmFrees == 1);
}

static void testSpan(void)
{
    WH_DMA dma = {0};
    DEVICE_DESCRIPTION description = {0};
    PHYSICAL_ADDRESS logical;
    PVOID buffer;
    ULONG length = PAGE_SIZE + 1;

    description.Master = description.Dma32BitAddresses = TRUE;
    setDmaCapabilities(&dma, &description);
    reset();
    WhDmaReserveInit(0x0350);

    physicalBase = 0xFFFFF000;
    logical.QuadPart = 42;
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(!mmFrees && logical.QuadPart == 42);
    assert(strstr(pathTrace, "span crosses 4 GiB page=1 physical=00000001:00000000 base=fffff000"));
    pageFails = TRUE;   /* a reserve reading: one page takes the page path first */
    buffer = allocateCommon(&dma.Public, PAGE_SIZE, &logical, TRUE);
    assert(buffer == pool && logical.QuadPart == 0xFFFFF000);
    freeCommon(&dma.Public, PAGE_SIZE, logical, buffer, TRUE);
    pageFails = FALSE;

    physicalBase = 0x02000000;
    gap = TRUE;
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "noncontiguous page=1 physical=00000000:02002000 expected=00000000:02001000"));
    gap = FALSE;

    physicalBase = 0x100000000ULL;
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "above 4 GiB page=0 physical=00000001:00000000"));
    physicalBase = 0x02000001;
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "unaligned base page=0"));
    assert(strstr(pathTrace, "physical=00000000:02000001"));

    physicalBase = 0x02000000;
    buffer = allocateCommon(&dma.Public, length, &logical, TRUE);
    assert(buffer == pool);
    freeCommon(&dma.Public, length, logical, buffer, TRUE);
    assert(!mmFrees && !halFrees && mmAllocations == 1);

    WhDmaReserveExit();
    assert(mmFrees == 1);
}

static void testContiguousRestart(void)
{
    const SIZE_T bytes = 65536;
    PHYSICAL_ADDRESS highest;
    unsigned char *buffer;
    unsigned i;

    reset();
    WhDmaReserveInit(0x0350);
    hostedRequest = TRUE;
    nativeBuffer = storage;
    highest.QuadPart = 0xFFFFFFFFULL;
    assert(WhMmAllocateContiguousMemory(bytes, highest) == nativeBuffer);
    assert(nativeCalls == 1 && nativeBytes == bytes && nativeHighest.QuadPart == highest.QuadPart);
    assert(RtlAreBitsClear(&commonMap, 0, commonMap.SizeOfBitMap));
    WhMmFreeContiguousMemory(nativeBuffer);
    assert(nativeFrees == 1);

    nativeBuffer = NULL;
    highest.QuadPart = physicalBase - 1;
    assert(!WhMmAllocateContiguousMemory(bytes, highest));
    highest.QuadPart = physicalBase + bytes - 2;
    assert(!WhMmAllocateContiguousMemory(bytes, highest));
    highest.QuadPart = physicalBase + bytes - 1;
    buffer = WhMmAllocateContiguousMemory(bytes, highest);
    assert(buffer == pool && nativeCalls == 4);
    assert(strstr(pathTrace, "MmAllocateContiguousMemory path reserve"));
    for (i = 0; i < bytes; ++i) assert(!buffer[i]);

    WhMmFreeContiguousMemory(buffer + 1);
    WhMmFreeContiguousMemory(buffer + PAGE_SIZE);
    assert(!WhMmAllocateContiguousMemory(bytes, highest));
    WhMmFreeContiguousMemory(buffer);
    WhMmFreeContiguousMemory(buffer);
    assert(RtlAreBitsClear(&commonMap, 0, commonMap.SizeOfBitMap));
    assert(WhMmAllocateContiguousMemory(bytes, highest) == buffer);
    WhMmFreeContiguousMemory(buffer);

    currentIrql = DISPATCH_LEVEL;
    assert(!WhMmAllocateContiguousMemory(bytes, highest));
    currentIrql = PASSIVE_LEVEL;
    assert(!WhMmAllocateContiguousMemory(0, highest));
    assert(!WhMmAllocateContiguousMemory(WH_DMA_RESERVE_BYTES + 1, highest));
    highest.QuadPart = physicalBase + PAGE_SIZE;
    assert(!WhMmAllocateContiguousMemory(PAGE_SIZE + 1, highest));

    /* -1, the usual "no limit", and a ceiling above 4 GiB take the reserve. */
    highest.QuadPart = -1;
    buffer = WhMmAllocateContiguousMemory(bytes, highest);
    assert(buffer == pool);
    WhMmFreeContiguousMemory(buffer);
    highest.QuadPart = 0x100000000LL;
    buffer = WhMmAllocateContiguousMemory(bytes, highest);
    assert(buffer == pool);
    WhMmFreeContiguousMemory(buffer);
#if SIZE_MAX > UINT32_MAX
    /* Narrowed to ULONG this request would fit the reserve. */
    assert(!WhMmAllocateContiguousMemory((SIZE_T)0x100000000ULL + bytes, highest));
    assert(nativeBytes == (SIZE_T)0x100000000ULL + bytes);
#endif
    assert(RtlAreBitsClear(&commonMap, 0, commonMap.SizeOfBitMap));
    assert(nativeFrees == 1 && !mmFrees);

    hostedRequest = FALSE;
    WhDmaReserveExit();
    assert(mmFrees == 1 && !commonBase);
}

/* One-page blocks once the HAL fails, on NT 3.1 and 3.5 only: on demand,
 * zeroed, below the ceiling, kept apart from the reserve, freed by length. */
static void testPagePath(void)
{
    WH_DMA dma = {0};
    DEVICE_DESCRIPTION description = {0};
    PHYSICAL_ADDRESS logical, firstLogical, secondLogical, highest;
    PVOID first, second, buffer;
    ULONG i;

    description.Master = description.Dma32BitAddresses = TRUE;
    setDmaCapabilities(&dma, &description);

    /* NT 3.51 and 4.0 keep their paths: no page path, no reserve. */
    reset();
    WhDmaReserveInit(0x0400);
    assert(!allocateCommon(&dma.Public, 2314, &logical, TRUE));
    assert(halAllocations == 1 && !pageAllocations && !recordAllocations);
    assert(strstr(pathTrace, "no early reserve"));
    reset();
    WhDmaReserveInit(0x0351);
    assert(!allocateCommon(&dma.Public, 2314, &logical, TRUE));
    assert(!pageAllocations && !recordAllocations);

    /* NT 3.1 takes the page path too. */
    reset();
    WhDmaReserveInit(0x0310);
    buffer = allocateCommon(&dma.Public, 2314, &logical, TRUE);
    assert(buffer == pageStore && pageAllocations == 1);
    freeCommon(&dma.Public, 2314, logical, buffer, TRUE);
    assert(pageFrees == 1);
    WhDmaReserveExit();

    /* The HAL still comes first on NT 3.5. */
    reset();
    WhDmaReserveInit(0x0350);
    halSucceeds = TRUE;
    buffer = allocateCommon(&dma.Public, 2314, &logical, TRUE);
    assert(buffer == halBuffer && logical.QuadPart == 0x535000 && !pageAllocations && !recordAllocations);
    halSucceeds = FALSE;
    first = allocateCommon(&dma.Public, 2314, &firstLogical, TRUE);
    assert(first == pageStore && firstLogical.QuadPart == 0x03000000);
    assert(strstr(pathTrace, "path page -> "));
    for (i = 0; i < PAGE_SIZE; ++i) assert(!pageStore[i]);
    assert(RtlAreBitsClear(&commonMap, 0, commonMap.SizeOfBitMap));
    second = allocateCommon(&dma.Public, PAGE_SIZE, &secondLogical, TRUE);
    assert(second == pageStore + PAGE_SIZE && secondLogical.QuadPart == 0x03001000);
    assert(pageAllocations == 2 && recordAllocations == 2);

    /* Two pages still come from the reserve. */
    buffer = allocateCommon(&dma.Public, PAGE_SIZE + 1, &logical, TRUE);
    assert(buffer == pool && pageAllocations == 2);
    freeCommon(&dma.Public, PAGE_SIZE + 1, logical, buffer, TRUE);

    freeCommon(&dma.Public, 2315, firstLogical, first, TRUE);
    assert(strstr(pathTrace, "page free refused") && !pageFrees && !halFrees);
    currentIrql = DISPATCH_LEVEL;
    WhMmFreeContiguousMemory(first);
    currentIrql = PASSIVE_LEVEL;
    assert(strstr(pathTrace, "raised=1") && !pageFrees);
    currentIrql = DISPATCH_LEVEL;
    freeCommon(&dma.Public, 2314, firstLogical, first, TRUE);
    currentIrql = PASSIVE_LEVEL;
    assert(!pageFrees && !halFrees);
    freeCommon(&dma.Public, 2314, firstLogical, first, TRUE);
    assert(strstr(pathTrace, "path page freed") && pageFrees == 1 && recordFrees == 1);
    currentIrql = APC_LEVEL;
    freeCommon(&dma.Public, PAGE_SIZE, secondLogical, second, TRUE);
    currentIrql = PASSIVE_LEVEL;
    assert(pageFrees == 2 && recordFrees == 2 && !halFrees);

    /* No page, no record, or a page above 4 GiB: the reserve serves. */
    pageFails = TRUE;
    buffer = allocateCommon(&dma.Public, 100, &logical, TRUE);
    assert(buffer == pool && recordFrees == 3 && pageAllocations == 2);
    freeCommon(&dma.Public, 100, logical, buffer, TRUE);
    pageFails = FALSE;
    recordFails = TRUE;
    buffer = allocateCommon(&dma.Public, 100, &logical, TRUE);
    assert(buffer == pool && recordAllocations == 3 && pageAllocations == 2);
    freeCommon(&dma.Public, 100, logical, buffer, TRUE);
    recordFails = FALSE;
    pagePhysicalBase = 0x100000000ULL;
    buffer = allocateCommon(&dma.Public, 100, &logical, TRUE);
    assert(buffer == pool && pageAllocations == 3 && pageFrees == 3 && recordFrees == 4);
    freeCommon(&dma.Public, 100, logical, buffer, TRUE);
    pagePhysicalBase = 0x03000000;
    assert(RtlAreBitsClear(&commonMap, 0, commonMap.SizeOfBitMap));

    /* A hosted MmAllocateContiguousMemory of one page takes the reserve,
     * never an uncached page, whatever its ceiling. */
    hostedRequest = TRUE;
    nativeBuffer = NULL;
    highest.QuadPart = -1;
    buffer = WhMmAllocateContiguousMemory(PAGE_SIZE, highest);
    assert(buffer == pool && pageAllocations == 3);
    WhMmFreeContiguousMemory(buffer);
    highest.QuadPart = 0x02000000 + PAGE_SIZE - 1;
    buffer = WhMmAllocateContiguousMemory(100, highest);
    assert(buffer == pool && pageAllocations == 3);
    WhMmFreeContiguousMemory(buffer);
    assert(RtlAreBitsClear(&commonMap, 0, commonMap.SizeOfBitMap));

    /* A page-path block freed through the plain free is freed, without a
     * length check. */
    buffer = allocateCommon(&dma.Public, 300, &logical, TRUE);
    assert(buffer == pageStore + 3 * PAGE_SIZE);
    WhMmFreeContiguousMemory(buffer);
    assert(pageFrees == 4 && recordFrees == 5);
    hostedRequest = FALSE;

    /* Teardown returns what is still held, a page whose free was refused
     * included, and a second teardown does nothing. */
    buffer = allocateCommon(&dma.Public, 64, &logical, TRUE);
    assert(buffer && pageAllocations == pageFrees + 1);
    freeCommon(&dma.Public, 65, logical, buffer, TRUE);
    assert(pageAllocations == pageFrees + 1);
    WhDmaReserveExit();
    assert(pageAllocations == pageFrees && recordAllocations == recordFrees);
    assert(!commonPages && !commonFallback && !commonBase);
    WhDmaReserveExit();
    assert(pageAllocations == pageFrees && mmFrees == 1);
}

/* Record 0112: the page walk under the scatter-gather operations. A chain
 * shorter than the length asked leaves bytes over; a frame above 4 GB keeps
 * its full address; contiguous frames merge; a built list is not the host's. */
static void testWalk(void)
{
    struct { MDL Mdl; ULONG Frames[3]; } first, second;
    static _Alignas(8) unsigned char storageList[sizeof(SCATTER_GATHER_LIST) + 7 * sizeof(SCATTER_GATHER_ELEMENT)];
    PSCATTER_GATHER_LIST list = (PSCATTER_GATHER_LIST)(void *)storageList;
    ULONG left = 0, n;
    memset(&first, 0, sizeof(first));
    memset(&second, 0, sizeof(second));
    first.Mdl.StartVa = (PVOID)(uintptr_t)0x10000;
    first.Mdl.ByteOffset = 0x800;
    first.Mdl.ByteCount = 0x1000;          /* two pages: 0x800 bytes in each */
    first.Frames[0] = 0x100;
    first.Frames[1] = 0x101;               /* contiguous with the first */
    first.Mdl.Next = &second.Mdl;
    second.Mdl.StartVa = (PVOID)(uintptr_t)0x40000;
    second.Mdl.ByteOffset = 0;
    second.Mdl.ByteCount = 0x200;
    second.Frames[0] = 0x123456;           /* above 4 GB: 0x123456000 */
    n = walk(&first.Mdl, MmGetMdlVirtualAddress(&first.Mdl), 0x1200, list, &left);
    assert(n == 2 && list->NumberOfElements == 2 && left == 0);
    assert(list->Elements[0].Address.QuadPart == 0x100800 && list->Elements[0].Length == 0x1000);
    assert(list->Elements[1].Address.QuadPart == 0x123456000LL && list->Elements[1].Length == 0x200);
    /* From an offset inside the first MDL, and past the chain's end. */
    n = walk(&first.Mdl, (PVOID)((uintptr_t)MmGetMdlVirtualAddress(&first.Mdl) + 0x10), 0x2000, NULL, &left);
    assert(n == 3 && left == 0x2000 - (0x1000 - 0x10) - 0x200);   /* counting does not merge */
    list->Reserved = WH_SG_ALLOCATED;
    assert(hostAllocatedList(list));
    list->Reserved = 0;
    assert(!hostAllocatedList(list));
}

/* Record 0112: the size of a list for a virtual range (no MDL), as the NDIS 6
 * layer asks it at registration for the largest maximum mapping at the worst
 * page offset; on x86 the page offset plus the length must not wrap. */
static void testCalculateLimit(void)
{
    ULONG size = 0, registers = 0;
    ULONGLONG expected = (ULONGLONG)FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) +
        (ULONGLONG)0x100001 * sizeof(SCATTER_GATHER_ELEMENT);
    /* The operation the layer calls: no MDL, the worst page offset, the
     * largest length. */
    assert(calculateList(NULL, NULL, (PVOID)(uintptr_t)(PAGE_SIZE - 1), 0xffffffffUL, &size, &registers) ==
        STATUS_SUCCESS);
    assert(registers == 0x100001 && size == expected);
    assert(rangeElements((PVOID)(uintptr_t)(PAGE_SIZE - 1), 0xffffffffUL) == 0x100001);
    assert(listBytes(0x100001, &size) && size == expected);
    assert(rangeElements((PVOID)(uintptr_t)0x10, 0x10) == 1);
    assert(listBytes(1, &size) && size == FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) + sizeof(SCATTER_GATHER_ELEMENT));
    /* A count whose size passes 32 bits is refused, not wrapped. */
    size = 7;
    assert(!listBytes(0x100000000ULL / sizeof(SCATTER_GATHER_ELEMENT), &size) && size == 7);
}

int main(void)
{
    testWalk();
    testCalculateLimit();
    testReserveInit();
    testCommonBuffers();
    testFreeRouting();
    testSpan();
    testContiguousRestart();
    testPagePath();
    puts("hdma_test: ok");
    return 0;
}
