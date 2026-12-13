/* Host test of the stage-2 DMA adapter (src/kernel/vxd_dma.c, with
 * vxd_mem.c for its buffers and MDLs) against the modelled platform of
 * qa/vmm_mem_host/model.h: the adapter's limits and map registers, common
 * buffers, identity transfers clipped to physically consecutive runs, pages
 * above a 24-bit adapter's limit bounced both ways, slave DMA refused, the
 * channel's execution routine and its limit, scatter/gather lists merged
 * from adjacent frames, and every object and block given back.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "model.h"
#include "../kernel/vxd_crashdma.h"
#include "../kernel/vxd_vdmad.h"

static struct {
    ULONG handle, channel, residual, physical, bytes, mode;
    PVOID linear;
    BOOLEAN available, running;
} dma;

static INTERFACE_TYPE legacyBus = Internal;
static BOOLEAN stopDuringClaim;
static PDMA_ADAPTER putDuringClaim, putDuringRelease;
static ULONG discardedClaims;

VOID WkObjectReference(PVOID body) { ++((OBJECT_HEAD *)body - 1)->refs; }

ULONG WkPnpDmaBusType(PDEVICE_OBJECT pdo)
{
    CHECK(pdo);
    return legacyBus;
}

ULONG WkPlatDmaClaim(PDEVICE_OBJECT pdo, ULONG channel)
{
    CHECK(!disableDepth);
    if (putDuringClaim) {
        PDMA_ADAPTER adapter = putDuringClaim;
        putDuringClaim = NULL;
        adapter->DmaOperations->PutDmaAdapter(adapter);
    }
    if (!dma.available || dma.handle) return 0;
    if (stopDuringClaim) {
        stopDuringClaim = FALSE;
        WkDmaRetireDevice(pdo, FALSE);
    }
    dma.channel = channel;
    return dma.handle = 100 + channel;
}

VOID WkPlatDmaRelease(ULONG handle)
{
    CHECK(!disableDepth && !dma.running && dma.handle == handle);
    if (putDuringRelease) {
        PDMA_ADAPTER adapter = putDuringRelease;
        putDuringRelease = NULL;
        adapter->DmaOperations->PutDmaAdapter(adapter);
    }
    dma.handle = 0;
}

VOID WkPlatDmaProgram(ULONG handle, PVOID linear, ULONG physical, ULONG bytes, ULONG mode)
{
    CHECK(handle == dma.handle && !dma.running && disableDepth > 0);
    dma.running = TRUE;
    dma.linear = linear;
    dma.physical = physical;
    dma.bytes = bytes;
    dma.mode = mode;
    dma.residual = 0xffff;
}

ULONG WkPlatDmaCount(ULONG handle)
{
    CHECK(handle == dma.handle);
    return dma.residual;
}

ULONG WkPlatDmaMaskAndCount(ULONG handle)
{
    dma.running = FALSE;
    return WkPlatDmaCount(handle);
}
VOID WkPlatDmaDiscardClaim(ULONG handle)
{
    ULONG token = WkPlatDisable();
    WkPlatDmaMaskAndCount(handle);
    WkPlatRestore(token);
    WkPlatDmaRelease(handle);
    ++discardedClaims;
}

#include <stddef.h>

/* Windows XP's DMA_OPERATIONS (WDK 7.1 wdm.h): the Windows 2000 DDK's twelve
 * routines and the three after PutScatterGatherList (record 0120). */
typedef struct {
    ULONG Size;
    PVOID Version1[12];
    NTSTATUS (*CalculateScatterGatherList)(PDMA_ADAPTER, PMDL, PVOID, ULONG, PULONG, PULONG);
    NTSTATUS (*BuildScatterGatherList)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
        PDRIVER_LIST_CONTROL, PVOID, BOOLEAN, PVOID, ULONG);
    NTSTATUS (*BuildMdlFromScatterGatherList)(PDMA_ADAPTER, PSCATTER_GATHER_LIST, PMDL, PMDL *);
} V2OPS;

ULONG WkPlat31WdmLevel(VOID) { return WK_WDM_IMPLEMENTED; }

PDMA_ADAPTER NTAPI WvIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description,
    PULONG numberOfMapRegisters);

static struct {
    int calls;
    PDEVICE_OBJECT device;
    PIRP irp;
    PVOID base, context;
    KIRQL irql;
    PSCATTER_GATHER_LIST list;
} seen;

static IO_ALLOCATION_ACTION execution(PDEVICE_OBJECT device, PIRP irp, PVOID base, PVOID context)
{
    ++seen.calls;
    seen.device = device; seen.irp = irp; seen.base = base; seen.context = context; seen.irql = WkIrql;
    return DeallocateObjectKeepRegisters;
}

static PVOID keptBase;
static IO_ALLOCATION_ACTION keepAll(PDEVICE_OBJECT device, PIRP irp, PVOID base, PVOID context)
{
    (void)device; (void)irp; (void)context;
    keptBase = base;
    return KeepObject;
}

/* Granted channels in order: each appends its letter. */
static char order[8];
static int orderCount;
static IO_ALLOCATION_ACTION orderA(PDEVICE_OBJECT device, PIRP irp, PVOID base, PVOID context)
{
    (void)device; (void)irp; (void)base; (void)context;
    if (orderCount < 7) order[orderCount++] = 'A';
    return DeallocateObject;
}
static IO_ALLOCATION_ACTION orderB(PDEVICE_OBJECT device, PIRP irp, PVOID base, PVOID context)
{
    (void)device; (void)irp; (void)base; (void)context;
    if (orderCount < 7) order[orderCount++] = 'B';
    return DeallocateObject;
}

/* An execution routine that asks for the channel again from inside its own
 * grant (a driver starting its next transfer there), then lets it go: the
 * nested request must wait for this grant to end and then be granted
 * without any FreeAdapterChannel. */
static PDMA_ADAPTER nestAdapter;
static int nestDepth;
static IO_ALLOCATION_ACTION orderNest(PDEVICE_OBJECT device, PIRP irp, PVOID base, PVOID context)
{
    (void)irp; (void)base; (void)context;
    if (orderCount < 7) order[orderCount++] = 'N';
    if (!nestDepth++)
        nestAdapter->DmaOperations->AllocateAdapterChannel(nestAdapter, device, 1, orderB, NULL);
    return DeallocateObject;
}

static VOID listControl(PDEVICE_OBJECT device, PIRP irp, PSCATTER_GATHER_LIST list, PVOID context)
{
    ++seen.calls;
    seen.device = device; seen.irp = irp; seen.list = list; seen.context = context; seen.irql = WkIrql;
}

/* The host page the model gives a frame, for reading a bounce page. */
static PUCHAR pageOfFrame(ULONG frame)
{
    int i;
    for (i = 0; i < MODEL_PAGES; ++i)
        if (pages[i].page && pages[i].frame == frame) return pages[i].page;
    return NULL;
}

static PDMA_ADAPTER adapterFor(ULONG version, BOOLEAN dma32, BOOLEAN dma64, ULONG maximum, ULONG *registers)
{
    DEVICE_DESCRIPTION d;
    memset(&d, 0, sizeof(d));
    d.Version = version;
    d.Master = TRUE;
    d.ScatterGather = TRUE;
    d.Dma32BitAddresses = dma32;
    d.Dma64BitAddresses = dma64;
    d.InterfaceType = PCIBus;
    d.MaximumLength = maximum;
    return WvIoGetDmaAdapter(NULL, &d, registers);
}

/* The bytes from position (an offset into the MDL's first page onwards)
 * that stay physically consecutive, by the model's own frames. */
static ULONG expectedRun(PPFN_NUMBER frames, ULONG position, ULONG length)
{
    ULONG index = position >> 12, run = 4096 - (position & 4095);
    while (run < length && frames[index + 1] == frames[index] + 1) {
        ++index;
        run += 4096;
    }
    return run < length ? run : length;
}

/* A routine of the module's export table, by name. */
static PVOID dmaExport(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkDmaExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: export %s missing\n", name);
    exit(1);
}

static int plainCalls;
static IO_ALLOCATION_ACTION NTAPI plainControl(PDEVICE_OBJECT d, PIRP irp, PVOID base, PVOID context)
{
    (void)d; (void)irp;
    if (base && context == &plainCalls) ++plainCalls;
    return DeallocateObject;
}

static void closeSample(WK_SLAVE_DMA *dma)
{
    ULONG token = WkPlatDisable();
    ULONG handle = WkSlaveDmaDetach(dma);
    WkPlatRestore(token);
    if (handle) WkPlatDmaRelease(handle);
}

static void testSlave(PMDL high, PUCHAR va, PDEVICE_OBJECT device)
{
    DEVICE_DESCRIPTION d;
    PDMA_ADAPTER a, master;
    PDMA_OPERATIONS ops;
    ULONG n, length, beforeDiscards;
    PHYSICAL_ADDRESS address, logical;
    PVOID common;
    long blocks = liveBlocks, contiguous = liveContiguous, objects = liveObjects;
    WK_SLAVE_DMA sample;

    memset(&sample, 0, sizeof(sample));
    sample.Width = 1;
    sample.Boundary = 0x10000;
    CHECK(WkSlaveDmaClip(&sample, 0x1fffc, 9) == 4);
    sample.Width = 2;
    sample.Boundary = 0x20000;
    CHECK(WkSlaveDmaClip(&sample, 0x1fffc, 9) == 4);
    CHECK(WkSlaveDmaClip(&sample, 0x10001, 4) == 0);
    CHECK(WkSlaveDmaClip(&sample, 0x10000, 7) == 6);

    memset(&d, 0, sizeof(d));
    d.Version = 1;
    d.InterfaceType = Isa;
    d.MaximumLength = 0x4000;
    d.DmaChannel = 4;
    dma.available = TRUE;
    CHECK(WvIoGetDmaAdapter(device, &d, &n) == NULL);
    d.DmaChannel = 8;
    CHECK(WvIoGetDmaAdapter(device, &d, &n) == NULL);
    d.DmaChannel = 7;
    CHECK(WvIoGetDmaAdapter(device, &d, &n) == NULL);
    d.DmaWidth = Width16Bits;
    d.DmaSpeed = TypeA;
    CHECK(WkSlaveDmaOpen(&sample, device, &d));
    closeSample(&sample);
    d.DmaSpeed = Compatible;
    d.DmaChannel = 2;
    CHECK(!WkSlaveDmaOpen(&sample, device, &d));
    d.DmaWidth = Width8Bits;
    d.DmaSpeed = TypeC;
    d.InterfaceType = Eisa;
    CHECK(WkSlaveDmaOpen(&sample, device, &d) && sample.Width == 1);
    closeSample(&sample);
    d.InterfaceType = Internal;
    CHECK(WkSlaveDmaOpen(&sample, device, &d));
    closeSample(&sample);
    d.InterfaceType = PNPBus;
    CHECK(!WkSlaveDmaOpen(&sample, NULL, &d));
    legacyBus = Isa;
    CHECK(WkSlaveDmaOpen(&sample, device, &d));
    closeSample(&sample);
    d.InterfaceType = InterfaceTypeUndefined;
    legacyBus = Internal;
    CHECK(WkSlaveDmaOpen(&sample, device, &d));
    closeSample(&sample);
    legacyBus = PCIBus;
    CHECK(!WkSlaveDmaOpen(&sample, device, &d));
    d.InterfaceType = Isa;
    d.DmaWidth = Width16Bits;
    d.DmaChannel = 7;
    d.Master = TRUE;
    CHECK(!WkSlaveDmaOpen(&sample, device, &d) && !dma.handle);
    master = WvIoGetDmaAdapter(device, &d, &n);
    CHECK(master && n == 5 && !dma.handle);
    d.Master = FALSE;
    a = WvIoGetDmaAdapter(device, &d, &n);
    CHECK(a && n == 5 && dma.channel == 7);
    if (!a) return;
    ops = a->DmaOperations;
    CHECK(WvIoGetDmaAdapter(device, &d, &n) == NULL);
    CHECK(ops->GetDmaAlignment(a) == 2);
    CHECK(!ops->AllocateCommonBuffer(a, 0x20001, &logical, FALSE));
    common = ops->AllocateCommonBuffer(a, 0x20000, &logical, FALSE);
    CHECK(common && (logical.LowPart & 0x1ffff) == 0 && logical.LowPart < 0x1000000);
    {
        ULONG debug = debugCount;
        ++logical.LowPart;
        ops->FreeCommonBuffer(a, 4096, logical, common, TRUE);
        CHECK(liveContiguous == contiguous && debugCount == debug + 1);
    }
    failPages = 1;
    CHECK(ops->AllocateAdapterChannel(a, device, 1, keepAll, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(ops->AllocateAdapterChannel(a, device, 1, keepAll, NULL) == STATUS_SUCCESS);
    memset(va, 0x35, 16);
    length = 19;
    address = ops->MapTransfer(a, high, keptBase, va, &length, TRUE);
    CHECK(length == 16 && address.LowPart == dma.physical && dma.bytes == 16 &&
        dma.mode == 0x4048 && dma.running && !memcmp(dma.linear, va, 16));
    CHECK(dma.residual == 0xffff && ops->ReadDmaCounter(a) == 0);
    dma.residual = 7;
    CHECK(ops->ReadDmaCounter(a) == 16);
    dma.residual = 0xffff;
    length = 16;
    CHECK(ops->MapTransfer(a, high, keptBase, va, &length, FALSE).QuadPart == 0 && length == 0);
    CHECK(!ops->FlushAdapterBuffers(a, high, keptBase, va, 16, FALSE) && dma.running);
    CHECK(ops->FlushAdapterBuffers(a, high, keptBase, va, 16, TRUE) && !dma.running);
    length = 15;
    address = ops->MapTransfer(a, high, keptBase, va, &length, FALSE);
    CHECK(length == 14 && address.LowPart == dma.physical && dma.mode == 0x4044 && dma.running);
    memset(dma.linear, 0x71, 14);
    dma.residual = 2;                       /* three words did not transfer */
    CHECK(ops->ReadDmaCounter(a) == 6);
    CHECK(ops->FlushAdapterBuffers(a, high, keptBase, va, 14, FALSE) && !dma.running);
    CHECK(va[7] == 0x71 && va[8] == 0x35);
    length = 16;
    ops->MapTransfer(a, high, keptBase, va, &length, FALSE);
    CHECK(dma.running);
    ops->FreeAdapterChannel(a);
    CHECK(!dma.running && !ops->FlushAdapterBuffers(a, high, keptBase, va, 16, FALSE));
    CHECK(ops->AllocateAdapterChannel(a, device, 1, keepAll, NULL) == STATUS_SUCCESS);
    length = 16;
    ops->MapTransfer(a, high, keptBase, va, &length, FALSE);
    WkDmaRetireDevice(device, FALSE);
    CHECK(!dma.running && !dma.handle);
    ops->FreeAdapterChannel(a);
    dma.available = FALSE;
    CHECK(ops->AllocateAdapterChannel(a, device, 1, keepAll, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!dma.handle && strstr(lastDebug, "unavailable after stop"));
    if (master) {
        CHECK(ops->AllocateAdapterChannel(master, device, 1, keepAll, NULL) == STATUS_SUCCESS);
        length = 16;
        CHECK(ops->MapTransfer(master, high, keptBase, va, &length, TRUE).QuadPart != 0 && length == 16);
        ops->FreeAdapterChannel(master);
    }
    dma.available = TRUE;
    beforeDiscards = discardedClaims;
    stopDuringClaim = TRUE;
    CHECK(ops->AllocateAdapterChannel(a, device, 1, keepAll, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!stopDuringClaim && !dma.handle && discardedClaims == beforeDiscards + 1);
    CHECK(ops->AllocateAdapterChannel(a, device, 1, keepAll, NULL) == STATUS_SUCCESS);
    length = 16;
    ops->MapTransfer(a, high, keptBase, va, &length, FALSE);
    CHECK(dma.running && dma.channel == 7);
    WkDmaRetireDevice(device, TRUE);
    CHECK(!dma.running && !dma.handle);
    if (master) {
        length = 16;
        CHECK(ops->MapTransfer(master, high, NULL, va, &length, TRUE).QuadPart == 0 && !length);
        CHECK(ops->AllocateAdapterChannel(master, device, 1, keepAll, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(ops->GetScatterGatherList(master, device, high, va, 16, listControl, NULL, TRUE) ==
              STATUS_INVALID_PARAMETER);
        CHECK(!ops->AllocateCommonBuffer(master, 4096, &logical, FALSE));
        ops->PutDmaAdapter(master);
    }
    length = 16;
    CHECK(ops->MapTransfer(a, high, keptBase, va, &length, FALSE).QuadPart == 0 && !length);
    CHECK(ops->AllocateAdapterChannel(a, device, 1, keepAll, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    ops->PutDmaAdapter(a);
    CHECK(liveContiguous == contiguous && liveBlocks == blocks);
    a = WvIoGetDmaAdapter(device, &d, &n);
    CHECK(a && dma.handle);
    if (a) {
        putDuringRelease = a;
        WkDmaRetireDevice(device, TRUE);
        CHECK(!putDuringRelease && !dma.handle);
        a = WvIoGetDmaAdapter(device, &d, &n);
        CHECK(a && dma.handle);
        if (a) {
            ULONG token = WkPlatDisable();
            PVOID detached = WkDmaDetachDevice(device, TRUE);
            CHECK(detached && dma.handle && !dma.running);
            WkPlatRestore(token);
            WkDmaReleaseDetached(detached);
            CHECK(!dma.handle);
            a->DmaOperations->PutDmaAdapter(a);
        }
        a = WvIoGetDmaAdapter(device, &d, &n);
        CHECK(a && dma.handle);
        if (a) a->DmaOperations->PutDmaAdapter(a);
        CHECK(!dma.handle);
    }
    /* A put during a reclaim must release the caller's reference whether
     * the VDMAD call returns a handle or fails. */
    for (n = 0; n < 2; ++n) {
        ULONG registers;
        int calls = plainCalls;
        dma.available = TRUE;
        a = WvIoGetDmaAdapter(device, &d, &registers);
        CHECK(a && dma.handle);
        if (!a) break;
        WkDmaRetireDevice(device, FALSE);
        dma.available = n != 0;
        beforeDiscards = discardedClaims;
        putDuringClaim = a;
        CHECK(ops->AllocateAdapterChannel(a, device, 1, plainControl, &plainCalls) ==
              STATUS_INSUFFICIENT_RESOURCES);
        CHECK(!putDuringClaim && !dma.handle && plainCalls == calls);
        CHECK(discardedClaims == beforeDiscards + n);
        CHECK(liveObjects == objects && liveBlocks == blocks && liveContiguous == contiguous);
    }
    dma.available = FALSE;
}

static void testCrash(PDMA_ADAPTER narrow, PDMA_ADAPTER wide, PMDL high, PUCHAR va)
{
    PDMA_OPERATIONS ops = narrow->DmaOperations;
    PVOID pagesHeld[WK_DMA_RESERVE], crash, normal;
    ULONG i, count, length, physical, token;
    PHYSICAL_ADDRESS logical;
    long blocks, contiguous;
    count = 2;
    CHECK(!WkDmaFindCrashRun(0, 0, 0, &i));
    CHECK(!WkDmaFindCrashRun(0, 0, WK_DMA_RESERVE + 1, &i));
    CHECK(WkDmaFindCrashRun(7, 7, 2, &i) && i == 3);
    CHECK(WkDmaFindCrashRun(0x55555555UL, 0, 2, &i) && !i);
    CHECK(WkDmaFindCrashRun(0xffffffffUL, 0, WK_DMA_RESERVE, &i) && !i);
    CHECK(!WkDmaFindCrashRun(0xffffffffUL, 1, 2, &i));
    CHECK(WkHalAllocateCrashDumpRegisters(narrow, &count) == NULL);
    failPages = 1;
    WkDmaReserveStart();
    CHECK(!WkDmaCrashReady() && WkDmaReserveRun(1, 0, &physical) == NULL);
    WkDmaReserveStart();
    CHECK(WkDmaCrashReady());
    token = WkPlatDisable();
    for (i = 0; i < WK_DMA_RESERVE; ++i) {
        pagesHeld[i] = WkDmaReserveRun(1, 0, &physical);
        CHECK(pagesHeld[i] != NULL);
    }
    WkDmaReturnRun(pagesHeld[WK_DMA_RESERVE - 1], 2);
    WkDmaReturnRun(pagesHeld[0], WK_DMA_RESERVE + 1);
    WkDmaReturnRun((PUCHAR)pagesHeld[0] + 1, 1);
    WkDmaReturnRun(pagesHeld[0], 0);
    CHECK(WkDmaReserveRun(1, 0, &physical) == NULL);
    for (i = 1; i < WK_DMA_RESERVE; i += 2)
        WkDmaReturnPage(pagesHeld[i]);        /* free slots, no contiguous run */
    WkDmaSetPageActive(pagesHeld[0], TRUE);
    WkPlatRestore(token);
    CHECK(ops->AllocateAdapterChannel(narrow, NULL, 1, keepAll, NULL) == STATUS_SUCCESS);
    normal = keptBase;
    blocks = liveBlocks;
    contiguous = liveContiguous;
    failPool = failPages = 1;
    token = WkPlatDisable();
    WkDmaBeginCrash();
    WkPlatRestore(token);
    count = 0;
    CHECK(WkHalAllocateCrashDumpRegisters(narrow, &count) == NULL && !count);
    count = WK_DMA_RESERVE + 1;
    CHECK(WkHalAllocateCrashDumpRegisters(narrow, &count) == NULL && count == WK_DMA_RESERVE + 1);
    count = 2;
    CHECK(WkHalAllocateCrashDumpRegisters(wide, &count) == NULL);
    CHECK(WkHalAllocateCrashDumpRegisters((PVOID)1, &count) == NULL);
    CHECK(WkHalAllocateCrashDumpRegisters(narrow, NULL) == NULL);
    CHECK(WkHalAllocateCrashDumpRegisters(narrow, &count) == NULL);  /* active normal DMA */
    WkDmaSetPageActive(pagesHeld[0], FALSE);                         /* fixture quiescence */
    crash = WkHalAllocateCrashDumpRegisters(narrow, &count);
    CHECK(crash && count == 2 && WkHalAllocateCrashDumpRegisters(narrow, &count) == crash);
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, normal, va, &length, TRUE).QuadPart == 0 && length == 0);
    length = 16;
    logical = ops->MapTransfer(narrow, high, crash, va, &length, FALSE);
    CHECK(length == 16 && pageOfFrame(logical.LowPart >> 12) == pagesHeld[0]);
    memset(pagesHeld[0], 0x63, 16);
    CHECK(ops->FlushAdapterBuffers(narrow, high, crash, va, 16, FALSE) && va[15] == 0x63);
    CHECK(ops->AllocateAdapterChannel(narrow, NULL, 1, keepAll, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    count = 3;
    CHECK(WkHalAllocateCrashDumpRegisters(narrow, &count) == NULL && count == 3);
    CHECK(blocks == liveBlocks && contiguous == liveContiguous && failPool == 1 && failPages == 1);
}

static void testPacketMaster(PDEVICE_OBJECT device, PMDL mdl, PUCHAR va)
{
    DEVICE_DESCRIPTION d;
    PDMA_ADAPTER adapter;
    ULONG length;
    memset(&d, 0, sizeof(d));
    d.Master = d.Dma32BitAddresses = TRUE;
    d.InterfaceType = PCIBus;
    d.MaximumLength = 8192;
    adapter = WvIoGetDmaAdapter(NULL, &d, NULL);
    CHECK(adapter);
    if (adapter) {
        PDMA_OPERATIONS ops = adapter->DmaOperations;
        CHECK(expectedRun((PPFN_NUMBER)(mdl + 1), mdl->ByteOffset, 8192) < 8192);
        CHECK(ops->AllocateAdapterChannel(adapter, device, 1, keepAll, NULL) == STATUS_SUCCESS);
        length = 8192;  /* Scattered, with only one page of bounce storage. */
        CHECK(ops->MapTransfer(adapter, mdl, keptBase, va, &length, TRUE).QuadPart == 0 && !length);
        length = 16;   /* Refusal left the map registers available. */
        CHECK(ops->MapTransfer(adapter, mdl, keptBase, va, &length, TRUE).QuadPart != 0 && length == 16);
        CHECK(ops->FlushAdapterBuffers(adapter, mdl, keptBase, va, length, TRUE));
        ops->FreeAdapterChannel(adapter);
        CHECK(ops->AllocateAdapterChannel(adapter, device, 2, keepAll, NULL) == STATUS_SUCCESS);
        length = 8192;
        CHECK(ops->MapTransfer(adapter, mdl, keptBase, va, &length, TRUE).QuadPart != 0 && length == 8192);
        CHECK(ops->FlushAdapterBuffers(adapter, mdl, keptBase, va, length, TRUE));
        ops->FreeAdapterChannel(adapter);
        ops->PutDmaAdapter(adapter);
    }
}

int main(void)
{
    PDMA_ADAPTER wide, narrow, other;
    PDMA_OPERATIONS ops;
    ULONG registers = 0, length, before, total, i, position, frame;
    PHYSICAL_ADDRESS logical, address;
    PVOID common;
    PUCHAR buffer, va, block;
    PMDL mdl, contiguousMdl, high;
    PPFN_NUMBER frames;
    DEVICE_OBJECT device;
    IRP irp;
    long blocksBefore, contiguousBefore;

    CHECK(WvIoGetDmaAdapter(NULL, NULL, &registers) == NULL);
    {
        DEVICE_DESCRIPTION slave;
        memset(&slave, 0, sizeof(slave));
        slave.Version = 1;
        slave.Master = FALSE;
        slave.DmaChannel = 2;
        slave.InterfaceType = Isa;
        slave.MaximumLength = 4096;
        before = debugCount;
        CHECK(WvIoGetDmaAdapter(NULL, &slave, &registers) == NULL && debugCount == before + 1 &&
              strstr(lastDebug, "slave DMA channel or mode unavailable") != NULL);
    }
    CHECK(adapterFor(3, TRUE, FALSE, 4096, &registers) == NULL);
    CHECK(liveObjects == 0);

    wide = adapterFor(2, TRUE, FALSE, 0x10000, &registers);
    CHECK(wide && registers == 17 && wide->Version == 1 && wide->Size == sizeof(DMA_ADAPTER));
    ops = wide->DmaOperations;
    CHECK(ops->Size == sizeof(V2OPS));         /* record 0120: the version 2 routines follow */
    narrow = adapterFor(0, FALSE, FALSE, 0x1000001, &registers);
    CHECK(narrow && registers == 256);
    other = adapterFor(1, FALSE, TRUE, 0, &registers);
    CHECK(other && registers == 1);

    /* Common buffers below each adapter's limit. */
    common = ops->AllocateCommonBuffer(wide, 3 * 4096, &logical, TRUE);
    CHECK(common && lastHighestPage == 0xfffff && WkPlatPageFrame(common, &frame) &&
          logical.HighPart == 0 && logical.LowPart == frame << 12);
    ops->FreeCommonBuffer(wide, 3 * 4096, logical, common, TRUE);
    common = ops->AllocateCommonBuffer(narrow, 4096, &logical, FALSE);
    CHECK(common && lastHighestPage == 0xfff);
    ops->FreeCommonBuffer(narrow, 4096, logical, common, FALSE);
    common = ops->AllocateCommonBuffer(other, 4096, &logical, FALSE);
    CHECK(common && lastHighestPage == 0xfffff);
    ops->FreeCommonBuffer(other, 4096, logical, common, FALSE);
    failPages = 1;
    logical.QuadPart = 0x55;
    CHECK(ops->AllocateCommonBuffer(wide, 4096, &logical, TRUE) == NULL && logical.QuadPart == 0);
    CHECK(liveContiguous == 0);

    /* The channel: the routine at once, at DISPATCH_LEVEL, with the
     * device's current IRP; refused beyond the adapter's map registers. */
    memset(&device, 0, sizeof(device));
    memset(&irp, 0, sizeof(irp));
    device.CurrentIrp = &irp;
    memset(&seen, 0, sizeof(seen));
    CHECK(ops->AllocateAdapterChannel(wide, &device, 17, execution, (PVOID)0x77) == STATUS_SUCCESS);
    CHECK(seen.calls == 1 && seen.device == &device && seen.irp == &irp && seen.context == (PVOID)0x77 &&
          seen.irql == DISPATCH_LEVEL && seen.base != NULL && WkIrql == PASSIVE_LEVEL);
    CHECK(ops->AllocateAdapterChannel(wide, &device, 18, execution, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(seen.calls == 1);
    ops->FreeMapRegisters(wide, seen.base, 17);
    ops->FreeAdapterChannel(wide);
    CHECK(ops->FlushAdapterBuffers(wide, NULL, NULL, NULL, 0, TRUE) == TRUE);
    CHECK(ops->GetDmaAlignment(wide) == 1 && ops->ReadDmaCounter(wide) == 0);

    /* Identity transfers over a scattered buffer. */
    buffer = WkPoolAllocate(6 * 4096);
    va = (PUCHAR)(((uintptr_t)buffer + 4095) & ~(uintptr_t)4095) + 0x18;
    mdl = WvIoAllocateMdl(va, 4 * 4096, FALSE, FALSE, NULL);
    WvMmBuildMdlForNonPagedPool(mdl);
    frames = (PPFN_NUMBER)(mdl + 1);
    testPacketMaster(&device, mdl, va);
    for (position = 0x18, total = 0; total < 4 * 4096; ) {
        length = 4 * 4096 - total;
        address = ops->MapTransfer(wide, mdl, NULL, va + total, &length, TRUE);
        CHECK(length == expectedRun(frames, position, 4 * 4096 - total));
        CHECK(address.HighPart == 0 &&
              address.LowPart == (((ULONG)frames[position >> 12] << 12) | (position & 4095)));
        if (!length) return 1;
        total += length;
        position += length;
    }
    CHECK(total == 4 * 4096);
    length = 0x10;
    address = ops->MapTransfer(wide, mdl, NULL, va + 0x1000, &length, FALSE);
    CHECK(length == 0x10 && address.LowPart == (((ULONG)frames[1] << 12) | 0x18));
    length = 0;
    CHECK(ops->MapTransfer(wide, mdl, NULL, va, &length, FALSE).QuadPart == 0 && length == 0);

    /* A contiguous buffer is one run. */
    block = WkContiguousAllocate(3 * 4096, 0xffffffffUL, NULL);
    contiguousMdl = WvIoAllocateMdl(block + 0x40, 3 * 4096 - 0x40, FALSE, FALSE, NULL);
    WvMmBuildMdlForNonPagedPool(contiguousMdl);
    length = 3 * 4096 - 0x40;
    ops->MapTransfer(wide, contiguousMdl, NULL, block + 0x40, &length, TRUE);
    CHECK(length == 3 * 4096 - 0x40);

    /* A page above a 24-bit adapter's limit is bounced: a page below 16 MB
     * holds the data, copied in for a write and back at the flush for a read. */
    high = WvIoAllocateMdl(va, 16, FALSE, FALSE, NULL);
    WvMmBuildMdlForNonPagedPool(high);
    ((PPFN_NUMBER)(high + 1))[0] = 0x2000;     /* 32 MB: beyond 24 bits */
    memcpy(va, "bounce, outward!", 16);
    memset(&seen, 0, sizeof(seen));
    contiguousBefore = liveContiguous;
    CHECK(ops->AllocateAdapterChannel(narrow, &device, 2, execution, NULL) == STATUS_SUCCESS && seen.base);
    length = 16;
    address = ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE);
    CHECK(length == 16 && address.HighPart == 0 && address.LowPart < 0x1000000UL &&
          address.LowPart != ((0x2000UL << 12) | 0x18));
    CHECK(pageOfFrame(address.LowPart >> 12) && !memcmp(pageOfFrame(address.LowPart >> 12), "bounce, outward!", 16));
    CHECK(liveContiguous == contiguousBefore + 1);
    CHECK(ops->FlushAdapterBuffers(narrow, high, seen.base, va, 16, TRUE));
    length = 16;
    address = ops->MapTransfer(narrow, high, seen.base, va, &length, FALSE);
    CHECK(length == 16 && address.LowPart < 0x1000000UL && liveContiguous == contiguousBefore + 1);
    if (pageOfFrame(address.LowPart >> 12))
        memcpy(pageOfFrame(address.LowPart >> 12), "came back inward", 16);
    CHECK(memcmp(va, "came back inward", 16) != 0);
    CHECK(ops->FlushAdapterBuffers(narrow, high, seen.base, va, 16, FALSE));
    CHECK(!memcmp(va, "came back inward", 16));
    length = 16;
    address = ops->MapTransfer(narrow, high, seen.base, va, &length, FALSE);
    memset(pageOfFrame(address.LowPart >> 12), 'a', 16);
    CHECK(!ops->FlushAdapterBuffers(narrow, high, seen.base, va, 16, TRUE));
    CHECK(ops->FlushAdapterBuffers(narrow, high, seen.base, va, 4, FALSE));
    CHECK(!memcmp(va, "aaaa back inward", 16));
    /* Flush separate chunks out of order and leave the other map active. */
    memset(va, 0, 16);
    length = 8;
    address = ops->MapTransfer(narrow, high, seen.base, va, &length, FALSE);
    CHECK(length == 8 && address.LowPart);
    memset(pageOfFrame(address.LowPart >> 12), 'c', 8);
    length = 8;
    address = ops->MapTransfer(narrow, high, seen.base, va + 8, &length, FALSE);
    CHECK(length == 8 && address.LowPart);
    memset(pageOfFrame(address.LowPart >> 12), 'd', 8);
    CHECK(ops->FlushAdapterBuffers(narrow, high, seen.base, va + 8, 8, FALSE));
    CHECK(!va[0] && va[8] == 'd' && va[15] == 'd');
    CHECK(ops->FlushAdapterBuffers(narrow, high, seen.base, va, 8, FALSE));
    CHECK(va[0] == 'c' && va[7] == 'c' && va[8] == 'd');
    /* Two registers, two bounced maps; a third before a flush is refused. */
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE).LowPart != 0 && length == 16);
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE).LowPart != 0 && length == 16);
    before = debugCount;
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE).QuadPart == 0 && length == 0 &&
          debugCount == before + 1);
    before = debugCount;
    ops->FreeMapRegisters(narrow, seen.base, 1);
    CHECK(liveContiguous == contiguousBefore && debugCount == before + 1);
    length = 16;
    CHECK(!ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE).QuadPart && !length);
    /* No map registers: nothing to bounce into, refused explicitly. */
    before = debugCount;
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, NULL, va, &length, TRUE).QuadPart == 0 && length == 0 &&
          debugCount > before);
    /* A 32-bit adapter reaches the same page directly. */
    before = debugCount;
    length = 16;
    address = ops->MapTransfer(wide, high, NULL, va, &length, TRUE);
    CHECK(debugCount == before && length == 16 && address.LowPart == ((0x2000UL << 12) | 0x18));
    /* A scatter/gather list on the 24-bit adapter bounces the same way. */
    memcpy(va, "listed outward!!", 16);
    memset(&seen, 0, sizeof(seen));
    CHECK(ops->GetScatterGatherList(narrow, &device, high, va, 16, listControl, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(seen.list && seen.list->NumberOfElements == 1 && seen.list->Elements[0].Length == 16 &&
          seen.list->Elements[0].Address.LowPart < 0x1000000UL && liveContiguous == contiguousBefore + 1);
    if (seen.list) {
        if (pageOfFrame(seen.list->Elements[0].Address.LowPart >> 12))
            memcpy(pageOfFrame(seen.list->Elements[0].Address.LowPart >> 12), "gathered inward!", 16);
        ops->PutScatterGatherList(narrow, seen.list, FALSE);
    }
    CHECK(!memcmp(va, "gathered inward!", 16) && liveContiguous == contiguousBefore);
    /* A device can write only part of a bounced read. */
    memcpy(va, "0123456789abcdef", 16);
    memset(&seen, 0, sizeof(seen));
    CHECK(ops->GetScatterGatherList(narrow, &device, high, va, 16, listControl, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(seen.list != NULL);
    if (seen.list) {
        PUCHAR page = pageOfFrame(seen.list->Elements[0].Address.LowPart >> 12);
        CHECK(page != NULL);
        if (page) memcpy(page, "test", 4);
        ops->PutScatterGatherList(narrow, seen.list, FALSE);
    }
    CHECK(!memcmp(va, "test456789abcdef", 16) && liveContiguous == contiguousBefore);
    /* KeepObject: FreeAdapterChannel gives the registers back. */
    CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, keepAll, NULL) == STATUS_SUCCESS);
    length = 16;
    ops->MapTransfer(narrow, high, keptBase, va, &length, TRUE);
    CHECK(length == 16 && liveContiguous == contiguousBefore + 1);
    ops->FreeAdapterChannel(narrow);
    CHECK(liveContiguous == contiguousBefore);

    /* A held channel: later allocations wait, are granted in order when
     * FreeAdapterChannel gives it back, and do not free the kept registers. */
    CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, keepAll, NULL) == STATUS_SUCCESS && keptBase);
    orderCount = 0;
    CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderA, NULL) == STATUS_SUCCESS);
    CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderB, NULL) == STATUS_SUCCESS);
    CHECK(orderCount == 0);                               /* queued, not run */
    length = 16;
    ops->MapTransfer(narrow, high, keptBase, va, &length, TRUE);
    CHECK(length == 16 && liveContiguous == contiguousBefore + 1);   /* the kept registers still work */
    ops->FreeAdapterChannel(narrow);
    CHECK(orderCount == 2 && order[0] == 'A' && order[1] == 'B' && liveContiguous == contiguousBefore);
    /* PutDmaAdapter with a waiter queued gives its block back. */
    {
        ULONG registers = 0;
        PDMA_ADAPTER spare = adapterFor(1, TRUE, FALSE, 0x10000, &registers);
        ULONG blocks;
        CHECK(spare != NULL);
        if (spare) {
            CHECK(ops->AllocateAdapterChannel(spare, &device, 1, keepAll, NULL) == STATUS_SUCCESS);
            blocks = liveBlocks;
            CHECK(ops->AllocateAdapterChannel(spare, &device, 1, orderA, NULL) == STATUS_SUCCESS);
            /* The waiter and its map register record, reserved at once. */
            CHECK(liveBlocks == blocks + 2 && orderCount == 2);
            ops->PutDmaAdapter(spare);
            CHECK(orderCount == 2);                       /* the waiter was dropped, not granted */
        }
    }
    /* Map registers reserved when a request is accepted: a pool that
     * fails then refuses the request and queues nothing; a request accepted
     * is granted later even if the pool fails at grant time, since nothing
     * is allocated then. */
    {
        ULONG blocks;
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, keepAll, NULL) == STATUS_SUCCESS);
        orderCount = 0;
        blocks = liveBlocks;
        failPool = 1;
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderA, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(liveBlocks == blocks && failPool == 0);
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderB, NULL) == STATUS_SUCCESS);
        CHECK(liveBlocks == blocks + 2 && orderCount == 0);   /* record and waiter, not yet run */
        failPool = 5;                                    /* every allocation at grant time fails */
        ops->FreeAdapterChannel(narrow);
        CHECK(orderCount == 1 && order[0] == 'B');
        failPool = 0;
        CHECK(liveBlocks == blocks - 1);                 /* the kept record went with the channel */
    }
    /* The waiter's own allocation failing after the map register record was
     * reserved: the call fails, the record is given back, nothing is queued
     * and the execution routine never runs. */
    {
        ULONG blocks;
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, keepAll, NULL) == STATUS_SUCCESS);
        orderCount = 0;
        blocks = liveBlocks;
        passPool = 1;                                    /* the record succeeds ... */
        failPool = 1;                                    /* ... the waiter does not */
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderA, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(failPool == 0 && passPool == 0 && liveBlocks == blocks);
        ops->FreeAdapterChannel(narrow);
        CHECK(orderCount == 0);                          /* nothing was queued */
        CHECK(liveBlocks == blocks - 1);
    }
    /* Draining: a request made inside an execution routine waits for that
     * grant to end and is then granted, in order, with no FreeAdapterChannel;
     * a request made while the channel is free but others are queued (here,
     * from inside the outer grant) does not overtake them. */
    {
        ULONG blocks = liveBlocks;
        nestAdapter = narrow;
        nestDepth = 0;
        orderCount = 0;
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderNest, NULL) == STATUS_SUCCESS);
        CHECK(orderCount == 2 && order[0] == 'N' && order[1] == 'B');
        CHECK(liveBlocks == blocks);
        /* Two requests queued behind a kept channel, then one made from the
         * first queued grant itself: order A, N, B, then the nested B. */
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, keepAll, NULL) == STATUS_SUCCESS);
        orderCount = 0;
        nestDepth = 0;
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderA, NULL) == STATUS_SUCCESS);
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderNest, NULL) == STATUS_SUCCESS);
        CHECK(ops->AllocateAdapterChannel(narrow, &device, 1, orderB, NULL) == STATUS_SUCCESS);
        CHECK(orderCount == 0);
        ops->FreeAdapterChannel(narrow);
        CHECK(orderCount == 4 && order[0] == 'A' && order[1] == 'N' && order[2] == 'B' && order[3] == 'B');
        CHECK(liveBlocks == blocks);
    }
    /* Frames a device may not be given: an MDL never built or locked, and
     * one whose locking failed. */
    {
        PMDL bare = WvIoAllocateMdl(va, 16, FALSE, FALSE, NULL);
        before = debugCount;
        length = 16;
        CHECK(ops->MapTransfer(wide, bare, NULL, va, &length, TRUE).QuadPart == 0 && length == 0 &&
              debugCount == before + 1);
        CHECK(ops->GetScatterGatherList(wide, &device, bare, va, 16, listControl, NULL, TRUE) == STATUS_INVALID_PARAMETER);
        WvMmBuildMdlForNonPagedPool(bare);
        bare->MdlFlags |= WK_MDL_LOCK_FAILED;
        length = 16;
        CHECK(ops->MapTransfer(wide, bare, NULL, va, &length, TRUE).QuadPart == 0 && length == 0);
        CHECK(ops->GetScatterGatherList(wide, &device, bare, va, 16, listControl, NULL, TRUE) == STATUS_INVALID_PARAMETER);
        WvIoFreeMdl(bare);
    }

    /* Scatter/gather: adjacent frames merged, the whole length covered. */
    memset(&seen, 0, sizeof(seen));
    blocksBefore = liveBlocks;
    CHECK(ops->GetScatterGatherList(wide, &device, mdl, va, 4 * 4096, listControl, (PVOID)0x99, TRUE) == STATUS_SUCCESS);
    CHECK(seen.calls == 1 && seen.list && seen.irp == &irp && seen.irql == DISPATCH_LEVEL &&
          seen.context == (PVOID)0x99 && WkIrql == PASSIVE_LEVEL && liveBlocks == blocksBefore + 1);
    if (seen.list) {
        ULONG runs = 0;
        for (position = 0x18, total = 0; total < 4 * 4096; ++runs) {
            length = expectedRun(frames, position, 4 * 4096 - total);
            CHECK(runs < seen.list->NumberOfElements &&
                  seen.list->Elements[runs].Length == length &&
                  seen.list->Elements[runs].Address.LowPart ==
                      (((ULONG)frames[position >> 12] << 12) | (position & 4095)));
            total += length;
            position += length;
        }
        CHECK(seen.list->NumberOfElements == runs && runs > 1 && runs < 5);
        ops->PutScatterGatherList(wide, seen.list, TRUE);
    }
    CHECK(liveBlocks == blocksBefore);
    CHECK(ops->GetScatterGatherList(wide, &device, contiguousMdl, block + 0x40, 0x2000, listControl, NULL, FALSE) == STATUS_SUCCESS);
    CHECK(seen.list && seen.list->NumberOfElements == 1 && seen.list->Elements[0].Length == 0x2000);
    if (seen.list)
        ops->PutScatterGatherList(wide, seen.list, FALSE);
    failPool = 1;
    i = seen.calls;
    CHECK(ops->GetScatterGatherList(wide, &device, mdl, va, 0x100, listControl, NULL, FALSE) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(seen.calls == (int)i);

    /* The obsolete import is the adapter's operation, for an adapter. */
    {
        const WK_EXPORT *e;
        NTSTATUS (*obsolete)(PVOID, PDEVICE_OBJECT, ULONG, PDRIVER_CONTROL, PVOID) = NULL;
        for (e = WkDmaExports; e->Name; ++e)
            if (!strcmp(e->Name, "IoAllocateAdapterChannel"))
                obsolete = (NTSTATUS (*)(PVOID, PDEVICE_OBJECT, ULONG, PDRIVER_CONTROL, PVOID))e->Address;
        CHECK(obsolete && obsolete(mdl, &device, 1, plainControl, NULL) == STATUS_INVALID_PARAMETER);
        plainCalls = 0;
        CHECK(obsolete && obsolete(wide, &device, 1, plainControl, &plainCalls) == STATUS_SUCCESS && plainCalls == 1);
        CHECK(obsolete && obsolete(wide, &device, 0x10000, plainControl, &plainCalls) == STATUS_INSUFFICIENT_RESOURCES && plainCalls == 1);
    }

    /* The HAL's forms for drivers built against the 2000 DDK's ntddk.h
     * (design record 0025, section 3.5): HalGetAdapter is IoGetDmaAdapter,
     * the others the adapter's operations, on the bounced and the identity
     * paths; slave DMA refused; an adapter not made here refused. */
    {
        typedef PVOID (*GET)(PDEVICE_DESCRIPTION, PULONG);
        typedef PVOID (*GET_LEGACY)(PDMA_ADAPTER);
        typedef PHYSICAL_ADDRESS (*MAP)(PVOID, PMDL, PVOID, PVOID, PULONG, BOOLEAN);
        typedef BOOLEAN (*FLUSHB)(PVOID, PMDL, PVOID, PVOID, ULONG, BOOLEAN);
        typedef VOID (*FREEREG)(PVOID, PVOID, ULONG);
        typedef VOID (*FREECH)(PVOID);
        typedef PVOID (*ALLOCC)(PVOID, ULONG, PPHYSICAL_ADDRESS, BOOLEAN);
        typedef VOID (*FREEC)(PVOID, ULONG, PHYSICAL_ADDRESS, PVOID, BOOLEAN);
        typedef ULONG (*COUNTER)(PVOID);
        typedef NTSTATUS (*CHANNEL)(PVOID, PDEVICE_OBJECT, ULONG, PDRIVER_CONTROL, PVOID);
        GET get = (GET)dmaExport("HalGetAdapter");
        GET_LEGACY legacy = (GET_LEGACY)dmaExport("WkDmaGetLegacyAdapter");
        MAP map = (MAP)dmaExport("IoMapTransfer");
        FLUSHB flush = (FLUSHB)dmaExport("IoFlushAdapterBuffers");
        FREEREG freeRegisters = (FREEREG)dmaExport("IoFreeMapRegisters");
        FREECH freeChannel = (FREECH)dmaExport("IoFreeAdapterChannel");
        ALLOCC allocateCommon = (ALLOCC)dmaExport("HalAllocateCommonBuffer");
        FREEC freeCommon = (FREEC)dmaExport("HalFreeCommonBuffer");
        COUNTER counter = (COUNTER)dmaExport("HalReadDmaCounter");
        CHANNEL channel = (CHANNEL)dmaExport("IoAllocateAdapterChannel");
        DEVICE_DESCRIPTION d;
        PVOID hal, foreign;
        ULONG n = 0;
        long objectsBefore = liveObjects;

        memset(&d, 0, sizeof(d));
        d.Version = 1;
        d.Master = FALSE;
        d.InterfaceType = Isa;
        d.MaximumLength = 0x2000;
        CHECK(get(&d, &n) == NULL && liveObjects == objectsBefore);
        d.Master = TRUE;
        d.InterfaceType = PCIBus;
        hal = get(&d, &n);
        CHECK(hal && n == 3 && WkObjectIs(hal, WK_OBJECT_ADAPTER));

        contiguousBefore = liveContiguous;
        common = allocateCommon(hal, 4096, &logical, FALSE);
        CHECK(common && lastHighestPage == 0xfff && WkPlatPageFrame(common, &frame) && logical.LowPart == frame << 12);
        CHECK(liveContiguous == contiguousBefore + 1);
        freeCommon(hal, 4096, logical, common, FALSE);
        CHECK(liveContiguous == contiguousBefore);
        CHECK(counter(hal) == 0);
        CHECK(legacy && legacy(NULL) == NULL && legacy(narrow) == narrow);
        if (legacy) CHECK(counter(legacy(narrow)) == 0);

        memset(&seen, 0, sizeof(seen));
        contiguousBefore = liveContiguous;
        CHECK(channel(hal, &device, 1, execution, NULL) == STATUS_SUCCESS && seen.base);
        memcpy(va, "hal bounce write", 16);
        length = 16;
        address = map(hal, high, seen.base, va, &length, TRUE);
        CHECK(length == 16 && address.HighPart == 0 && address.LowPart < 0x1000000UL);
        CHECK(pageOfFrame(address.LowPart >> 12) && !memcmp(pageOfFrame(address.LowPart >> 12), "hal bounce write", 16));
        length = 16;
        CHECK(map(wide, high, seen.base, va, &length, FALSE).QuadPart == 0 && length == 0);
        CHECK(!flush(wide, high, seen.base, va, 16, FALSE));
        freeRegisters(wide, seen.base, 1);
        CHECK(liveContiguous == contiguousBefore + 1);
        CHECK(!memcmp(va, "hal bounce write", 16));
        CHECK(flush(hal, high, seen.base, va, 16, TRUE));
        length = 16;
        address = map(hal, high, seen.base, va, &length, FALSE);
        CHECK(length == 16 && address.LowPart < 0x1000000UL);
        if (pageOfFrame(address.LowPart >> 12))
            memcpy(pageOfFrame(address.LowPart >> 12), "hal bounce read!", 16);
        CHECK(flush(hal, high, seen.base, va, 16, FALSE) && !memcmp(va, "hal bounce read!", 16));
        CHECK(liveContiguous == contiguousBefore + 1);
        freeRegisters(hal, seen.base, 1);
        CHECK(liveContiguous == contiguousBefore);

        /* A kept channel given back by IoFreeAdapterChannel grants the next. */
        keptBase = NULL;
        CHECK(channel(hal, &device, 1, keepAll, NULL) == STATUS_SUCCESS && keptBase);
        orderCount = 0;
        CHECK(channel(hal, &device, 1, orderA, NULL) == STATUS_SUCCESS && orderCount == 0);
        freeChannel(hal);
        CHECK(orderCount == 1 && order[0] == 'A');

        /* A 32-bit master's adapter maps the same page as its own address. */
        {
            PVOID hal32;
            d.Dma32BitAddresses = TRUE;
            hal32 = get(&d, &n);
            CHECK(hal32 && n == 3);
            length = 16;
            address = map(hal32, high, NULL, va, &length, TRUE);
            CHECK(length == 16 && address.HighPart == 0 && address.LowPart == ((0x2000UL << 12) | 0x18));
            if (hal32) ((PDMA_ADAPTER)hal32)->DmaOperations->PutDmaAdapter(hal32);
        }

        /* An object of another kind, and none. */
        foreign = WkObjectCreate(16, WK_OBJECT_OTHER, NULL);
        length = 16;
        CHECK(map(foreign, high, NULL, va, &length, TRUE).QuadPart == 0 && length == 0);
        length = 16;
        CHECK(map(NULL, high, NULL, va, &length, TRUE).QuadPart == 0 && length == 0);
        CHECK(!flush(foreign, high, NULL, va, 16, FALSE) && !flush(NULL, high, NULL, va, 16, FALSE));
        logical.QuadPart = 0x55;
        CHECK(allocateCommon(foreign, 4096, &logical, FALSE) == NULL && logical.QuadPart == 0);
        CHECK(counter(foreign) == 0 && counter(NULL) == 0);
        freeRegisters(foreign, NULL, 1);
        freeChannel(foreign);
        freeCommon(foreign, 4096, logical, NULL, FALSE);
        CHECK(liveContiguous == contiguousBefore);
        WkObjectDereference(foreign);
        ((PDMA_ADAPTER)hal)->DmaOperations->PutDmaAdapter(hal);
        CHECK(liveObjects == objectsBefore);
    }

    /* Record 0120: the version 2 operations, over MDL chains. */
    {
        V2OPS *v2 = (V2OPS *)ops;
        PUCHAR base = (PUCHAR)(((uintptr_t)buffer + 4095) & ~(uintptr_t)4095);
        PMDL m1, m2, m3, cut;
        PSCATTER_GATHER_LIST built;
        ULONG size = 0, size1 = 0, wideRange = 0, narrowRange = 0, tailBytes, count;
        ULONG header = (ULONG)offsetof(SCATTER_GATHER_LIST, Elements);
        long contiguousAt;
        CHECK(v2->CalculateScatterGatherList && v2->BuildScatterGatherList && v2->BuildMdlFromScatterGatherList);
        CHECK(v2->BuildMdlFromScatterGatherList(wide, NULL, NULL, NULL) == STATUS_NOT_SUPPORTED);
        /* m1: 0x1000 bytes from 0x18 into a page, frames 0x100 and 0x101;
         * m2: 0x800 bytes at 0x18 into frame 0x101, physically right after
         * m1's end; m3: two pages, frames 0x300 and 0x302. */
        m1 = WvIoAllocateMdl(base + 0x18, 0x1000, FALSE, FALSE, NULL);
        m2 = WvIoAllocateMdl(base + 2 * 4096 + 0x18, 0x800, FALSE, FALSE, NULL);
        m3 = WvIoAllocateMdl(base + 3 * 4096, 0x2000, FALSE, FALSE, NULL);
        WvMmBuildMdlForNonPagedPool(m1);
        WvMmBuildMdlForNonPagedPool(m2);
        WvMmBuildMdlForNonPagedPool(m3);
        ((PPFN_NUMBER)(m1 + 1))[0] = 0x100; ((PPFN_NUMBER)(m1 + 1))[1] = 0x101;
        ((PPFN_NUMBER)(m2 + 1))[0] = 0x101;
        ((PPFN_NUMBER)(m3 + 1))[0] = 0x300; ((PPFN_NUMBER)(m3 + 1))[1] = 0x302;
        m1->Next = m2;
        m2->Next = m3;
        /* The whole chain: merged across a page and an MDL boundary. */
        memset(&seen, 0, sizeof(seen));
        blocksBefore = liveBlocks;
        poisonPool = 1;                       /* bounce slots must not trust pool contents */
        CHECK(ops->GetScatterGatherList(wide, &device, m1, base + 0x18, 0x3800, listControl, NULL, TRUE) == STATUS_SUCCESS);
        poisonPool = 0;
        CHECK(seen.calls == 1 && seen.list && seen.list->NumberOfElements == 3);
        if (seen.list && seen.list->NumberOfElements == 3) {
            CHECK(seen.list->Elements[0].Address.LowPart == 0x100018 && seen.list->Elements[0].Length == 0x1800);
            CHECK(seen.list->Elements[1].Address.LowPart == 0x300000 && seen.list->Elements[1].Length == 0x1000);
            CHECK(seen.list->Elements[2].Address.LowPart == 0x302000 && seen.list->Elements[2].Length == 0x1000);
            CHECK(seen.list->Elements[0].Address.HighPart == 0);
        }
        if (seen.list) ops->PutScatterGatherList(wide, seen.list, TRUE);
        CHECK(liveBlocks == blocksBefore);
        /* Starting inside the first MDL. */
        memset(&seen, 0, sizeof(seen));
        CHECK(ops->GetScatterGatherList(wide, &device, m1, base + 0x118, 0x3700, listControl, NULL, TRUE) == STATUS_SUCCESS);
        CHECK(seen.list && seen.list->NumberOfElements == 3 && seen.list->Elements[0].Address.LowPart == 0x100118 &&
              seen.list->Elements[0].Length == 0x1700);
        if (seen.list) ops->PutScatterGatherList(wide, seen.list, TRUE);
        /* A chain one byte short: refused, nothing allocated or called. */
        memset(&seen, 0, sizeof(seen));
        CHECK(ops->GetScatterGatherList(wide, &device, m1, base + 0x18, 0x3801, listControl, NULL, TRUE) == STATUS_BUFFER_TOO_SMALL);
        CHECK(v2->CalculateScatterGatherList(wide, m1, base + 0x18, 0x3801, &size, NULL) == STATUS_BUFFER_TOO_SMALL);
        CHECK(seen.calls == 0 && liveBlocks == blocksBefore);
        /* A later MDL of the chain with no locked pages. */
        m3->MdlFlags &= ~(MDL_PAGES_LOCKED | MDL_SOURCE_IS_NONPAGED_POOL);
        CHECK(ops->GetScatterGatherList(wide, &device, m1, base + 0x18, 0x3800, listControl, NULL, TRUE) == STATUS_INVALID_PARAMETER);
        CHECK(ops->GetScatterGatherList(wide, &device, m1, base + 0x18, 0x1800, listControl, NULL, TRUE) == STATUS_SUCCESS);
        if (seen.list) ops->PutScatterGatherList(wide, seen.list, TRUE);
        m3->MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
        /* The size of a chain's list, and a list built into a buffer of
         * exactly that size; one byte less is refused with nothing called. */
        CHECK(v2->CalculateScatterGatherList(wide, m1, base + 0x18, 0x3800, &size, &count) == STATUS_SUCCESS && count == 5);   /* 2 + 1 + 2 pages */
        tailBytes = size - header - 3 * (ULONG)sizeof(SCATTER_GATHER_ELEMENT);
        CHECK(size > header + 3 * sizeof(SCATTER_GATHER_ELEMENT));
        built = WkPoolAllocate(size);
        memset(&seen, 0, sizeof(seen));
        CHECK(v2->BuildScatterGatherList(wide, &device, m1, base + 0x18, 0x3800, listControl, (PVOID)0x55, TRUE,
              built, size - 1) == STATUS_BUFFER_TOO_SMALL && seen.calls == 0);
        CHECK(v2->BuildScatterGatherList(wide, &device, m1, base + 0x18, 0x3800, listControl, (PVOID)0x55, TRUE,
              built, size) == STATUS_SUCCESS);
        CHECK(seen.calls == 1 && seen.list == built && seen.context == (PVOID)0x55 && seen.irql == DISPATCH_LEVEL &&
              built->NumberOfElements == 3 && built->Elements[2].Address.LowPart == 0x302000);
        blocksBefore = liveBlocks;
        ops->PutScatterGatherList(wide, built, TRUE);
        CHECK(liveBlocks == blocksBefore);    /* the caller's buffer is not freed */
        ops->PutScatterGatherList(wide, built, TRUE);   /* a second put finds no mark */
        CHECK(liveBlocks == blocksBefore);
        WkPoolFree(built);
        /* A virtual range with no MDL: one element per page and, below a
         * 4 GB limit, one bounce slot per page; the largest length at the
         * worst page offset. */
        CHECK(v2->CalculateScatterGatherList(wide, NULL, (PVOID)0xfff, 0x10000, &wideRange, &count) == STATUS_SUCCESS &&
              count == 0x11 && wideRange == header + 0x11 * (ULONG)sizeof(SCATTER_GATHER_ELEMENT) + tailBytes);
        CHECK(v2->CalculateScatterGatherList(narrow, NULL, (PVOID)0xfff, 0x10000, &narrowRange, NULL) == STATUS_SUCCESS &&
              narrowRange > wideRange);
        CHECK(v2->CalculateScatterGatherList(wide, NULL, (PVOID)0xfff, 0xffffffffUL, &size1, &count) == STATUS_SUCCESS &&
              count == 0x100001UL);
        CHECK(v2->CalculateScatterGatherList(wide, NULL, (PVOID)0xfff, 16, NULL, NULL) == STATUS_INVALID_PARAMETER);
        /* A bounced page in a built list: copied back at the put, its page
         * given back, the buffer kept. */
        CHECK(v2->CalculateScatterGatherList(narrow, high, va, 16, &size, NULL) == STATUS_SUCCESS);
        built = WkPoolAllocate(size);
        memset(built, 0xa5, size);                /* the tail's bounce slots must not trust the caller's bytes */
        contiguousAt = liveContiguous;
        memcpy(va, "built outward!!!", 16);
        memset(&seen, 0, sizeof(seen));
        CHECK(v2->BuildScatterGatherList(narrow, &device, high, va, 16, listControl, NULL, FALSE, built, size) == STATUS_SUCCESS);
        CHECK(seen.list == built && built->NumberOfElements == 1 && built->Elements[0].Address.LowPart < 0x1000000UL &&
              liveContiguous == contiguousAt + 1);
        if (built->NumberOfElements == 1 && pageOfFrame(built->Elements[0].Address.LowPart >> 12)) {
            CHECK(!memcmp(pageOfFrame(built->Elements[0].Address.LowPart >> 12), "built outward!!!", 16));
            memcpy(pageOfFrame(built->Elements[0].Address.LowPart >> 12), "built inward!!!!", 16);
        }
        blocksBefore = liveBlocks;
        ops->PutScatterGatherList(narrow, built, FALSE);
        CHECK(!memcmp(va, "built inward!!!!", 16) && liveContiguous == contiguousAt && liveBlocks == blocksBefore);
        WkPoolFree(built);
        /* MapTransfer reads no frame past an MDL's last page: the frame
         * after it is made to follow, and the run ends at the MDL's end. */
        cut = WvIoAllocateMdl(base + 0x18, 0x1800, FALSE, FALSE, NULL);
        WvMmBuildMdlForNonPagedPool(cut);
        ((PPFN_NUMBER)(cut + 1))[0] = 0x400; ((PPFN_NUMBER)(cut + 1))[1] = 0x401;
        cut->ByteCount = 0x800;                   /* one page now; frame 0x401 lies past it */
        length = 0x1000;
        address = ops->MapTransfer(wide, cut, NULL, base + 0x18, &length, TRUE);
        CHECK(address.LowPart == 0x400018 && length == 0x800);   /* the MDL's bytes, no more */
        CHECK(ops->GetScatterGatherList(wide, &device, cut, base + 0x18, 0x801, listControl, NULL, TRUE) == STATUS_BUFFER_TOO_SMALL);
        /* Two consecutive frames, the MDL ending inside the second page: the
         * merged run still ends at the MDL's last byte; a currentVa past the
         * MDL maps nothing. */
        cut->ByteCount = 0x1800;
        length = 0x2000;
        address = ops->MapTransfer(wide, cut, NULL, base + 0x18, &length, TRUE);
        CHECK(address.LowPart == 0x400018 && length == 0x1800);
        length = 0x10;
        CHECK(ops->MapTransfer(wide, cut, NULL, base + 0x18 + 0x1800, &length, TRUE).QuadPart == 0 && length == 0);
        WvIoFreeMdl(cut);
        m1->Next = m2->Next = NULL;
        WvIoFreeMdl(m3);
        WvIoFreeMdl(m2);
        WvIoFreeMdl(m1);
    }

    testSlave(high, va, &device);
    WvIoFreeMdl(contiguousMdl);
    WvIoFreeMdl(mdl);
    WkContiguousFree(block);
    ops->PutDmaAdapter(other);
    CHECK(liveObjects == 2 && disableDepth == 0);
    testCrash(narrow, wide, high, va);
    WvIoFreeMdl(high);
    /* Bug check owns the remaining resident resources until machine reset. */
    CHECK(disableDepth == 0);
    if (failures) {
        printf("FAIL: %d DMA checks\n", failures);
        return 1;
    }
    printf("PASS: stage-2 DMA: 32-bit, 64-bit and 24-bit limits, map registers (17, 256, 1), "
           "common buffers, identity transfers clipped to physical runs, 24-bit pages bounced "
           "both ways and refused when no register is left, VDMAD slave DMA, the channel at "
           "DISPATCH_LEVEL and its limit, a held channel queuing later allocations in order, map registers reserved at acceptance and given back when the waiter cannot be made, nested requests drained in order, "
           "MDLs without locked pages refused, merged scatter/gather lists, lists over MDL chains with short chains refused, the version 2 calculate and build operations and the put of a built list (record 0120), the HAL's adapter names (design record 0025), hosted crash DMA; nothing leaked.\n");
    return 0;
}
