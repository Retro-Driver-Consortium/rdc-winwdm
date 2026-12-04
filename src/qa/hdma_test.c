/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "dma_host/ntddk.h"

#define NTKERNELAPI
#define TRUE 1
#define PAGE_SHIFT 12
#define PAGE_SIZE (1u << PAGE_SHIFT)
#define PASSIVE_LEVEL 0
#define DISPATCH_LEVEL 2

typedef size_t SIZE_T;
typedef uintptr_t ULONG_PTR;
typedef unsigned char KIRQL;
typedef unsigned KSPIN_LOCK;
typedef PHYSICAL_ADDRESS *PPHYSICAL_ADDRESS;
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

#define WH_DMA_TEST
static PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID);
static VOID KeInitializeSpinLock(KSPIN_LOCK *);
static VOID KeAcquireSpinLock(KSPIN_LOCK *, KIRQL *);
static VOID KeReleaseSpinLock(KSPIN_LOCK *, KIRQL);
static KIRQL KeGetCurrentIrql(void);
static void WhZero(PVOID, SIZE_T);
static void WhLog(const char *, ...);
#include "../host/hdma.c"

static _Alignas(PAGE_SIZE) unsigned char storage[WH_DMA_RESERVE_BYTES + 2 * PAGE_SIZE];
static unsigned char *const pool = storage + PAGE_SIZE;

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

static PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID buffer)
{
    size_t offset = (uintptr_t)buffer - (uintptr_t)pool;
    PHYSICAL_ADDRESS physical;

    assert(!commonLock);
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
    assert(!commonBase);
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
    buffer = allocateCommon(&dma.Public, PAGE_SIZE, &logical, TRUE);
    assert(buffer == pool && logical.QuadPart == 0xFFFFF000);
    freeCommon(&dma.Public, PAGE_SIZE, logical, buffer, TRUE);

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

int main(void)
{
    testReserveInit();
    testCommonBuffers();
    testFreeRouting();
    testSpan();
    testContiguousRestart();
    puts("hdma_test: ok");
    return 0;
}
