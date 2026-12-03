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

typedef size_t SIZE_T;
typedef uint16_t USHORT;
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
static unsigned pciProbes;
static ULONG maxReserve, attempts[3];
static BOOLEAN halSucceeds, pciUsb, gap;
static unsigned char halBuffer;
static uint64_t physicalBase;
static char halTrace[160], pathTrace[160];

#define WH_DMA_TEST
static PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID);
static BOOLEAN WhPciNeedsDmaReserve(void);
static VOID KeAcquireSpinLock(KSPIN_LOCK *, KIRQL *);
static VOID KeReleaseSpinLock(KSPIN_LOCK *, KIRQL);
static KIRQL KeGetCurrentIrql(void);
static void WhZero(PVOID, SIZE_T);
static void WhLog(const char *, ...);
#include "../host/hdma.c"

static _Alignas(PAGE_SIZE) unsigned char pool[WH_DMA_RESERVE_BYTES];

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
    return &halBuffer;
}

VOID HalFreeCommonBuffer(PADAPTER_OBJECT adapter, ULONG length, PHYSICAL_ADDRESS logical, PVOID buffer, BOOLEAN cached)
{
    (void)adapter;
    assert(!commonLock);
    assert(length == PAGE_SIZE + 1);
    assert(logical.QuadPart == 0x535000);
    assert(buffer == &halBuffer);
    assert(cached);
    ++halFrees;
}

PVOID MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest)
{
    assert(!commonLock);
    assert(currentIrql == PASSIVE_LEVEL);
    assert(bytes <= sizeof(pool));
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
    assert(buffer == pool);
    ++mmFrees;
}

static PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID buffer)
{
    size_t offset = (uintptr_t)buffer - (uintptr_t)pool;
    PHYSICAL_ADDRESS physical;

    assert(!commonLock);
    assert(offset < sizeof(pool));
    physical.QuadPart = physicalBase + offset + (gap && offset == PAGE_SIZE ? PAGE_SIZE : 0);
    return physical;
}

static BOOLEAN WhPciNeedsDmaReserve(void)
{
    ++pciProbes;
    return pciUsb;
}

static VOID KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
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
    halAllocations = halFrees = mmAllocations = mmFrees = pciProbes = 0;
    maxReserve = sizeof(pool);
    halSucceeds = gap = FALSE;
    pciUsb = TRUE;
    physicalBase = 0x02000000;
}

static void testReserveInit(void)
{
    reset();
    WhDmaReserveInit(0x0351);
    WhDmaReserveInit(0x0400);
    assert(!pciProbes && !mmAllocations && !commonBase);

    pciUsb = FALSE;
    WhDmaReserveInit(0x0350);
    assert(pciProbes == 1 && !mmAllocations && !commonBase);
    assert(strstr(pathTrace, "skipped: no PCI USB controller"));

    reset();
    maxReserve = 512 * 1024;
    WhDmaReserveInit(0x0310);
    assert(pciProbes == 1 && mmAllocations == 3 && commonBase == pool);
    assert(attempts[0] == 1024 * 1024 && attempts[1] == 768 * 1024 && attempts[2] == 512 * 1024);
    assert(strstr(pathTrace, "reserve 524288 bytes"));
    WhDmaReserveExit();
    assert(mmFrees == 1 && !commonBase);
    WhDmaReserveExit();
    assert(mmFrees == 1);

    reset();
    maxReserve = 0;
    WhDmaReserveInit(0x0350);
    assert(pciProbes == 1 && mmAllocations == 3 && !commonBase);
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
    assert(mmAllocations == 1 && attempts[0] == sizeof(pool) && !halAllocations);
    halSucceeds = TRUE;
    buffer = allocateCommon(&dma.Public, length, &logical, TRUE);
    assert(buffer == &halBuffer && logical.QuadPart == 0x535000);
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

    freeCommon(&dma.Public, PAGE_SIZE, firstLogical, first, TRUE);
    assert(strstr(pathTrace, "reserve free refused"));
    assert(!allocateCommon(&dma.Public, 155 * PAGE_SIZE, &logical, TRUE));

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
    assert(strstr(pathTrace, "path skipped: Master=0 Wide=1 length=4097 IRQL=0"));
    description.Master = TRUE;
    setDmaCapabilities(&dma, &description);
    currentIrql = 2;
    assert(!allocateCommon(&dma.Public, length, &logical, TRUE));
    assert(strstr(pathTrace, "path skipped: Master=1 Wide=1 length=4097 IRQL=2"));
    currentIrql = PASSIVE_LEVEL;
    assert(!allocateCommon(&dma.Public, 0, &logical, TRUE));
    assert(strstr(pathTrace, "path skipped: Master=1 Wide=1 length=0 IRQL=0"));
    assert(mmAllocations == 1);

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

    description.Master = TRUE;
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

int main(void)
{
    testReserveInit();
    testCommonBuffers();
    testSpan();
    puts("hdma_test: ok");
    return 0;
}
