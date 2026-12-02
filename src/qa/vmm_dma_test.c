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
              strstr(lastDebug, "slave DMA not supported") != NULL);
    }
    CHECK(adapterFor(3, TRUE, FALSE, 4096, &registers) == NULL);
    CHECK(liveObjects == 0);

    wide = adapterFor(2, TRUE, FALSE, 0x10000, &registers);
    CHECK(wide && registers == 17 && wide->Version == 1 && wide->Size == sizeof(DMA_ADAPTER));
    ops = wide->DmaOperations;
    CHECK(ops->Size == sizeof(DMA_OPERATIONS));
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
    /* Two registers, two bounced maps; a third before a flush is refused. */
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE).LowPart != 0 && length == 16);
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE).LowPart != 0 && length == 16);
    before = debugCount;
    length = 16;
    CHECK(ops->MapTransfer(narrow, high, seen.base, va, &length, TRUE).QuadPart == 0 && length == 0 &&
          debugCount == before + 1);
    ops->FreeMapRegisters(narrow, seen.base, 2);
    CHECK(liveContiguous == contiguousBefore);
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

    WvIoFreeMdl(high);
    WvIoFreeMdl(contiguousMdl);
    WvIoFreeMdl(mdl);
    WkContiguousFree(block);
    WkPoolFree(buffer);
    ops->PutDmaAdapter(wide);
    ops->PutDmaAdapter(narrow);
    ops->PutDmaAdapter(other);
    CHECK(liveObjects == 0 && liveBlocks == 0 && liveContiguous == 0 && disableDepth == 0);
    if (failures) {
        printf("FAIL: %d check(s) of the stage-2 DMA adapter\n", failures);
        return 1;
    }
    printf("PASS: stage-2 DMA: 32-bit, 64-bit and 24-bit limits, map registers (17, 256, 1), "
           "common buffers, identity transfers clipped to physical runs, 24-bit pages bounced "
           "both ways and refused when no register is left, slave DMA refused, the channel at "
           "DISPATCH_LEVEL and its limit, a held channel queuing later allocations in order, map registers reserved at acceptance and given back when the waiter cannot be made, nested requests drained in order, "
           "MDLs without locked pages refused, merged scatter/gather lists, the HAL's adapter names (design record 0025); nothing leaked.\n");
    return 0;
}
