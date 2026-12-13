/* PR98DMA.SYS, the DMA and interrupt probe of readings R4 and R5 (design
 * record 0113, sections 3.7 and 7). Test code only.
 *
 * The WDM function driver (NTMPDriver, DevLoader *NTKERN) of QEMU's edu
 * device, a PCI bus master with a 4096-byte internal buffer at 0x40000, a
 * DMA engine (source 0x80, destination 0x88, count 0x90, command 0x98: bit 0
 * start, bit 1 from the device to RAM) and a level INTx interrupt (raise
 * 0x60, status 0x24, acknowledge 0x64). The rig places two edu functions,
 * at slots 5 and 9, which share one PCI interrupt link.
 *
 * R4, on the first function started:
 *  - IoGetDmaAdapter for a 32-bit bus master, with and without scatter-
 *    gather: the map register count, DmaOperations->Size and every entry;
 *  - a common buffer: its addresses and a round trip through the device;
 *  - map registers: AllocateAdapterChannel at DISPATCH_LEVEL, whether its
 *    callback ran inside the call; MapTransfer over a 4000-byte span that
 *    crosses a page, in both directions, from pool above 16 MB, each
 *    returned length; the data moved compared; FlushAdapterBuffers, then
 *    FreeMapRegisters (DeallocateObjectKeepRegisters) in one direction and
 *    FreeAdapterChannel (KeepObject) in the other;
 *  - GetScatterGatherList and PutScatterGatherList where the entries exist;
 *  - GetDmaAlignment, ReadDmaCounter, PutDmaAdapter.
 * R5, once both functions are started:
 *  - IoConnectInterrupt, shared, with the translated resources; 100
 *    interrupts raised on each function, each counted by its own service
 *    routine, the other routine declining it;
 *  - KeSynchronizeExecution with an interrupt raised inside the routine:
 *    the service routine does not run until it returns, then runs once;
 *  - IoDisconnectInterrupt of the first after its last interrupt was
 *    serviced, then of the second with an interrupt raised just before.
 * Every result line is "PR98 DMA ..." or "PR98 INT ..."; checks say
 * "check <what> pass" or "check <what> FAIL".
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PR98_TRACE_BODY
#include "pr98.h"

#define EDU_RAM 0x40000UL
#define SPAN 4000UL
#define SPAN_OFFSET 0xC00UL

typedef struct {
    PDEVICE_OBJECT Self, Lower, Pdo;
    PULONG Registers;
    ULONG Bar;
    ULONG Vector;
    KIRQL Level;
    KAFFINITY Affinity;
    KINTERRUPT_MODE Mode;
    BOOLEAN Shared;
    PKINTERRUPT Interrupt;
    volatile ULONG Serviced;
    volatile ULONG Declined;
    ULONG Index;
} EXT;

static ULONG started;
static EXT *devices[2];
static ULONG failures;

static void check(const char *tag, const char *what, int ok, ULONG value)
{
    pr98Put("PR98 ");
    pr98Put(tag);
    pr98Put(" check ");
    pr98Put(what);
    pr98Put(ok ? " pass " : " FAIL ");
    pr98Hex(value);
    pr98Put("\r\n");
    if (!ok) ++failures;
}

/* ------------------------------------------------------------- PCI config */
static ULONG cfg(ULONG device, ULONG offset, const USHORT *command)
{
    ULONG flags = WkCcSaveDisable(), selector = WkCcInDword(0xcf8), value;
    WkCcOutDword(0xcf8, 0x80000000UL | (device << 11) | offset);
    if (command) WkCcOutWord(0xcfc, *command);
    value = WkCcInDword(0xcfc);
    WkCcOutDword(0xcf8, selector);
    WkCcRestore(flags);
    return value;
}

/* Bus 0's function whose BAR0 is ours gets bus mastering. */
static void busMaster(EXT *x)
{
    ULONG d;
    for (d = 0; d < 32; ++d) {
        if (cfg(d, 0, NULL) == 0x11e81234UL && (cfg(d, 0x10, NULL) & ~0xfUL) == x->Bar) {
            USHORT command = (USHORT)(cfg(d, 4, NULL) | 4);
            ULONG cap = cfg(d, 0x34, NULL) & 0xfc, guard;
            cfg(d, 4, &command);
            pr98Line("DMA", "bus master on device", d);
            /* 98 and Me have no MSI: the function must interrupt by INTx. */
            for (guard = 0; cap && guard < 16; ++guard) {
                ULONG head = cfg(d, cap, NULL);
                if ((head & 0xff) == 5) {
                    check("INT", "MSI capability left disabled", !(head & 0x10000UL), head);
                    break;
                }
                cap = (head >> 8) & 0xfc;
            }
            return;
        }
    }
    pr98Line("DMA", "no edu function with BAR", x->Bar);
}

/* ------------------------------------------------------------------ edu */
static void wr(EXT *x, ULONG offset, ULONG value) { WRITE_REGISTER_ULONG(x->Registers + offset / 4, value); }
static ULONG rd(EXT *x, ULONG offset) { return READ_REGISTER_ULONG(x->Registers + offset / 4); }

static BOOLEAN eduDma(EXT *x, ULONG from, ULONG to, ULONG count, ULONG command)
{
    LARGE_INTEGER delay;
    ULONG attempt;
    delay.QuadPart = -100000;           /* 10 ms */
    wr(x, 0x80, from);
    wr(x, 0x88, to);
    wr(x, 0x90, count);
    wr(x, 0x98, command);
    for (attempt = 0; attempt < 300; ++attempt) {
        if (!(rd(x, 0x98) & 1)) return TRUE;
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    pr98Line("DMA", "edu transfer timed out, command", command);
    return FALSE;
}

static UCHAR pattern(ULONG i) { return (UCHAR)(i * 37 + (i >> 3) + 0x5b); }

/* --------------------------------------------------------------- R4: DMA */
typedef struct {
    PADAPTER_OBJECT Adapter;
    PVOID MapBase;
    volatile LONG Ran;
    IO_ALLOCATION_ACTION Action;
} CHANNEL;

static IO_ALLOCATION_ACTION NTAPI channelReady(PDEVICE_OBJECT device, PIRP irp, PVOID mapBase, PVOID context)
{
    CHANNEL *c = context;
    (void)device;
    (void)irp;
    c->MapBase = mapBase;
    c->Ran = 1;
    return c->Action;
}

static void logOperations(PDMA_ADAPTER adapter, ULONG registers)
{
    static const char *const names[] = {
        "PutDmaAdapter", "AllocateCommonBuffer", "FreeCommonBuffer", "AllocateAdapterChannel",
        "FlushAdapterBuffers", "FreeAdapterChannel", "FreeMapRegisters", "MapTransfer",
        "GetDmaAlignment", "ReadDmaCounter", "GetScatterGatherList", "PutScatterGatherList",
    };
    PDMA_OPERATIONS ops = adapter->DmaOperations;
    ULONG i, entries;
    pr98Line("DMA", "  map registers", registers);
    pr98Line("DMA", "  DmaOperations", (ULONG)ops);
    if (!ops) return;
    pr98Line("DMA", "  Size", ops->Size);
    entries = (ops->Size - sizeof(ULONG)) / sizeof(PVOID);
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        pr98Line("DMA", names[i], i < entries ? (ULONG)((PVOID *)&ops->PutDmaAdapter)[i] : 0xFFFFFFFFUL);
}

/* Pool whose first page is above 16 MB; the rest is freed. */
static PUCHAR highPool(void)
{
    PUCHAR keep[16], found = NULL;
    ULONG n, i;
    for (n = 0; n < 16 && !found; ++n) {
        keep[n] = ExAllocatePool(NonPagedPool, 3 * PAGE_SIZE);
        if (!keep[n]) break;
        if (MmGetPhysicalAddress(keep[n]).LowPart >= 0x1000000UL) found = keep[n];
    }
    for (i = 0; i < n; ++i) if (keep[i] && keep[i] != found) ExFreePool(keep[i]);
    return found;
}

typedef struct {
    ULONG Count;
    ULONG Address[8];
    ULONG Length[8];
} MAP;

static BOOLEAN mapSpan(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, ULONG registers, PMDL mdl, PUCHAR va,
                       BOOLEAN toDevice, IO_ALLOCATION_ACTION action, CHANNEL *c, MAP *m)
{
    KIRQL old;
    NTSTATUS status;
    ULONG done = 0;
    c->Adapter = (PADAPTER_OBJECT)adapter;
    c->Ran = 0;
    c->Action = action;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = adapter->DmaOperations->AllocateAdapterChannel(adapter, device, registers, channelReady, c);
    KeLowerIrql(old);
    pr98Line("DMA", "AllocateAdapterChannel status", (ULONG)status);
    pr98Line("DMA", "  callback ran inside the call", (ULONG)c->Ran);
    if (!NT_SUCCESS(status) || !c->Ran) return FALSE;
    m->Count = 0;
    while (done < SPAN && m->Count < 8) {
        ULONG length = SPAN - done;
        PHYSICAL_ADDRESS la = adapter->DmaOperations->MapTransfer(adapter, mdl, c->MapBase, va + done, &length,
                                                                 toDevice);
        m->Address[m->Count] = la.LowPart;
        m->Length[m->Count] = length;
        pr98Line("DMA", toDevice ? "  MapTransfer to device address" : "  MapTransfer from device address",
                 la.LowPart);
        pr98Line("DMA", "    length", length);
        pr98Line("DMA", "    physical", MmGetPhysicalAddress(va + done).LowPart);
        if (!length) break;
        done += length;
        ++m->Count;
    }
    return done == SPAN;
}

static void mapRegisters(EXT *x, PDMA_ADAPTER adapter, ULONG registers)
{
    PUCHAR out = highPool(), in = highPool();
    PMDL outMdl = NULL, inMdl = NULL;
    CHANNEL c;
    MAP m;
    ULONG i, offset, bad = 0;
    KIRQL old;
    if (!out || !in) {
        check("DMA", "pool above 16 MB", 0, 0);
        goto release;
    }
    pr98Line("DMA", "send buffer physical", MmGetPhysicalAddress(out + SPAN_OFFSET).LowPart);
    pr98Line("DMA", "receive buffer physical", MmGetPhysicalAddress(in + SPAN_OFFSET).LowPart);
    outMdl = IoAllocateMdl(out + SPAN_OFFSET, SPAN, FALSE, FALSE, NULL);
    inMdl = IoAllocateMdl(in + SPAN_OFFSET, SPAN, FALSE, FALSE, NULL);
    if (!outMdl || !inMdl) goto release;
    MmBuildMdlForNonPagedPool(outMdl);
    MmBuildMdlForNonPagedPool(inMdl);
    for (i = 0; i < SPAN; ++i) {
        out[SPAN_OFFSET + i] = pattern(i);
        in[SPAN_OFFSET + i] = 0;
    }
    /* RAM to device, through map registers kept past the channel. */
    if (!mapSpan(adapter, x->Self, registers, outMdl, (PUCHAR)MmGetMdlVirtualAddress(outMdl), TRUE,
                 DeallocateObjectKeepRegisters, &c, &m)) {
        check("DMA", "map to device", 0, m.Count);
    } else {
        for (i = 0, offset = 0; i < m.Count; offset += m.Length[i], ++i)
            if (!eduDma(x, m.Address[i], EDU_RAM + offset, m.Length[i], 1)) ++bad;
        pr98Line("DMA", "FlushAdapterBuffers to device",
                 adapter->DmaOperations->FlushAdapterBuffers(adapter, outMdl, c.MapBase,
                                                             MmGetMdlVirtualAddress(outMdl), SPAN, TRUE));
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        adapter->DmaOperations->FreeMapRegisters(adapter, c.MapBase, registers);
        KeLowerIrql(old);
        pr98Put("PR98 DMA FreeMapRegisters returned\r\n");
    }
    /* Device to RAM, the channel kept and freed whole. */
    if (!mapSpan(adapter, x->Self, registers, inMdl, (PUCHAR)MmGetMdlVirtualAddress(inMdl), FALSE, KeepObject,
                 &c, &m)) {
        check("DMA", "map from device", 0, m.Count);
    } else {
        for (i = 0, offset = 0; i < m.Count; offset += m.Length[i], ++i)
            if (!eduDma(x, EDU_RAM + offset, m.Address[i], m.Length[i], 3)) ++bad;
        pr98Line("DMA", "FlushAdapterBuffers from device",
                 adapter->DmaOperations->FlushAdapterBuffers(adapter, inMdl, c.MapBase,
                                                             MmGetMdlVirtualAddress(inMdl), SPAN, FALSE));
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        adapter->DmaOperations->FreeAdapterChannel(adapter);
        KeLowerIrql(old);
        pr98Put("PR98 DMA FreeAdapterChannel returned\r\n");
        for (i = 0; i < SPAN; ++i) if (in[SPAN_OFFSET + i] != pattern(i)) ++bad;
        check("DMA", "map register round trip above 16 MB", bad == 0, bad);
    }
release:
    if (outMdl) IoFreeMdl(outMdl);
    if (inMdl) IoFreeMdl(inMdl);
    if (out) ExFreePool(out);
    if (in) ExFreePool(in);
}

static void commonBuffer(EXT *x, PDMA_ADAPTER adapter)
{
    PHYSICAL_ADDRESS la;
    PUCHAR va = adapter->DmaOperations->AllocateCommonBuffer(adapter, 2 * PAGE_SIZE, &la, TRUE);
    ULONG i, bad = 0;
    pr98Line("DMA", "AllocateCommonBuffer virtual", (ULONG)va);
    pr98Line("DMA", "  logical", la.LowPart);
    if (!va) {
        check("DMA", "common buffer", 0, 0);
        return;
    }
    pr98Line("DMA", "  physical", MmGetPhysicalAddress(va).LowPart);
    for (i = 0; i < PAGE_SIZE; ++i) {
        va[i] = pattern(i);
        va[PAGE_SIZE + i] = 0;
    }
    if (!eduDma(x, la.LowPart, EDU_RAM, PAGE_SIZE, 1) || !eduDma(x, EDU_RAM, la.LowPart + PAGE_SIZE, PAGE_SIZE, 3))
        bad = 0xFFFFFFFFUL;
    else
        for (i = 0; i < PAGE_SIZE; ++i) if (va[PAGE_SIZE + i] != pattern(i)) ++bad;
    check("DMA", "common buffer round trip", bad == 0, bad);
    adapter->DmaOperations->FreeCommonBuffer(adapter, 2 * PAGE_SIZE, la, va, TRUE);
    pr98Put("PR98 DMA FreeCommonBuffer returned\r\n");
}

typedef struct {
    EXT *X;
    volatile LONG Ran;
    ULONG Bad;
} SG_CONTEXT;

static VOID NTAPI sgReady(PDEVICE_OBJECT device, PIRP irp, PSCATTER_GATHER_LIST list, PVOID context)
{
    SG_CONTEXT *s = context;
    ULONG i;
    (void)device;
    (void)irp;
    s->Ran = 1;
    pr98Line("DMA", "  scatter-gather elements", list->NumberOfElements);
    for (i = 0; i < list->NumberOfElements; ++i) {
        pr98Line("DMA", "    element address", list->Elements[i].Address.LowPart);
        pr98Line("DMA", "    element length", list->Elements[i].Length);
    }
    s->Bad = (ULONG)list;                /* the list, put back below */
}

static void scatterGather(EXT *x, PDMA_ADAPTER adapter)
{
    PDMA_OPERATIONS ops = adapter->DmaOperations;
    ULONG need = FIELD_OFFSET(DMA_OPERATIONS, PutScatterGatherList) + sizeof(PVOID);
    PUCHAR buffer;
    PMDL mdl;
    SG_CONTEXT s;
    KIRQL old;
    NTSTATUS status;
    if (ops->Size < need || !ops->GetScatterGatherList || !ops->PutScatterGatherList) {
        pr98Put("PR98 DMA scatter-gather entries absent\r\n");
        return;
    }
    buffer = highPool();
    mdl = buffer ? IoAllocateMdl(buffer + SPAN_OFFSET, SPAN, FALSE, FALSE, NULL) : NULL;
    if (!mdl) {
        if (buffer) ExFreePool(buffer);
        return;
    }
    MmBuildMdlForNonPagedPool(mdl);
    s.X = x;
    s.Ran = 0;
    s.Bad = 0;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = ops->GetScatterGatherList(adapter, x->Self, mdl, MmGetMdlVirtualAddress(mdl), SPAN, sgReady, &s, TRUE);
    KeLowerIrql(old);
    pr98Line("DMA", "GetScatterGatherList status", (ULONG)status);
    pr98Line("DMA", "  callback ran inside the call", (ULONG)s.Ran);
    if (NT_SUCCESS(status) && s.Ran && s.Bad) {
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        ops->PutScatterGatherList(adapter, (PSCATTER_GATHER_LIST)s.Bad, TRUE);
        KeLowerIrql(old);
        pr98Put("PR98 DMA PutScatterGatherList returned\r\n");
    }
    IoFreeMdl(mdl);
    ExFreePool(buffer);
}

static void readR4(EXT *x)
{
    DEVICE_DESCRIPTION d;
    PDMA_ADAPTER adapter;
    ULONG registers = 0, sg;
    for (sg = 0; sg < 2; ++sg) {
        RtlZeroMemory(&d, sizeof(d));
        d.Version = DEVICE_DESCRIPTION_VERSION;
        d.Master = TRUE;
        d.ScatterGather = (BOOLEAN)!sg;
        d.Dma32BitAddresses = TRUE;
        d.InterfaceType = PCIBus;
        d.MaximumLength = 0x10000;
        registers = 0;
        adapter = IoGetDmaAdapter(x->Pdo, &d, &registers);
        pr98Line("DMA", sg ? "IoGetDmaAdapter without scatter-gather" : "IoGetDmaAdapter with scatter-gather",
                 (ULONG)adapter);
        if (!adapter) {
            check("DMA", "adapter", 0, 0);
            continue;
        }
        logOperations(adapter, registers);
        if (!adapter->DmaOperations) continue;
        if (!sg) {
            pr98Line("DMA", "GetDmaAlignment", adapter->DmaOperations->GetDmaAlignment(adapter));
            pr98Line("DMA", "ReadDmaCounter", adapter->DmaOperations->ReadDmaCounter(adapter));
            commonBuffer(x, adapter);
            mapRegisters(x, adapter, registers < 3 ? registers : 3);
            scatterGather(x, adapter);
        }
        adapter->DmaOperations->PutDmaAdapter(adapter);
        pr98Put("PR98 DMA PutDmaAdapter returned\r\n");
    }
}

/* ---------------------------------------------------------- R5: interrupts */
static BOOLEAN NTAPI isr(PKINTERRUPT interrupt, PVOID context)
{
    EXT *x = context;
    ULONG status = rd(x, 0x24);
    (void)interrupt;
    if (!status) {
        ++x->Declined;
        return FALSE;
    }
    wr(x, 0x64, status);
    ++x->Serviced;
    return TRUE;
}

static BOOLEAN waitServiced(EXT *x, ULONG target)
{
    ULONG i;
    for (i = 0; i < 2000 && x->Serviced < target; ++i) KeStallExecutionProcessor(50);
    return x->Serviced >= target;
}

typedef struct {
    EXT *X;
    ULONG Before, During;
} SYNC;

static BOOLEAN NTAPI syncRaise(PVOID context)
{
    SYNC *s = context;
    s->Before = s->X->Serviced;
    wr(s->X, 0x60, 1);
    KeStallExecutionProcessor(2000);
    s->During = s->X->Serviced;
    return TRUE;
}

static NTSTATUS connect(EXT *x)
{
    NTSTATUS status = IoConnectInterrupt(&x->Interrupt, isr, x, NULL, x->Vector, x->Level, x->Level, x->Mode,
                                         TRUE, x->Affinity, FALSE);
    pr98Line("INT", "IoConnectInterrupt status", (ULONG)status);
    pr98Line("INT", "  function", x->Index);
    return status;
}

static void readR5(void)
{
    EXT *a = devices[0], *b = devices[1];
    ULONG i, lost = 0, crossed = 0;
    SYNC s;
    pr98Line("INT", "vector a", a->Vector);
    pr98Line("INT", "vector b", b->Vector);
    pr98Line("INT", "level", a->Level);
    pr98Line("INT", "mode (0 level, 1 latched)", a->Mode);
    pr98Line("INT", "resource shared", a->Shared);
    check("INT", "both functions on one vector", a->Vector == b->Vector, b->Vector);
    if (!NT_SUCCESS(connect(a)) || !NT_SUCCESS(connect(b))) {
        check("INT", "connect", 0, 0);
        return;
    }
    for (i = 0; i < 100; ++i) {
        EXT *x = (i & 1) ? b : a, *other = (i & 1) ? a : b;
        ULONG target = x->Serviced + 1, others = other->Serviced;
        wr(x, 0x60, 1 << (i & 7));
        if (!waitServiced(x, target)) ++lost;
        if (other->Serviced != others) ++crossed;
    }
    pr98Line("INT", "serviced a", a->Serviced);
    pr98Line("INT", "serviced b", b->Serviced);
    pr98Line("INT", "declined a", a->Declined);
    pr98Line("INT", "declined b", b->Declined);
    check("INT", "no interrupt lost of 100", lost == 0, lost);
    check("INT", "no interrupt serviced by the other function", crossed == 0, crossed);
    check("INT", "shared chain calls the other routine", a->Declined + b->Declined > 0, a->Declined + b->Declined);
    s.X = a;
    KeSynchronizeExecution(a->Interrupt, syncRaise, &s);
    check("INT", "service routine held off inside KeSynchronizeExecution", s.During == s.Before, s.During);
    check("INT", "raised interrupt serviced after it", waitServiced(a, s.Before + 1), a->Serviced);
    /* The first function: its last interrupt serviced, then disconnected. */
    IoDisconnectInterrupt(a->Interrupt);
    a->Interrupt = NULL;
    check("INT", "first function quiet after disconnect", rd(a, 0x24) == 0, rd(a, 0x24));
    i = b->Serviced;
    wr(b, 0x60, 1);
    check("INT", "second function still serviced", waitServiced(b, i + 1), b->Serviced);
    /* The second: an interrupt raised just before its disconnection. */
    i = b->Serviced;
    wr(b, 0x60, 2);
    IoDisconnectInterrupt(b->Interrupt);
    b->Interrupt = NULL;
    pr98Line("INT", "raised just before disconnect, serviced", b->Serviced - i);
    pr98Line("INT", "  device status left pending", rd(b, 0x24));
    if (rd(b, 0x24)) wr(b, 0x64, rd(b, 0x24));
    pr98Line("INT", "failures", failures);
}

/* --------------------------------------------------------------- the node */
static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID event)
{
    (void)device;
    (void)irp;
    KeSetEvent((PKEVENT)event, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS start(EXT *x, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PCM_RESOURCE_LIST raw = s->Parameters.StartDevice.AllocatedResources;
    PCM_RESOURCE_LIST translated = s->Parameters.StartDevice.AllocatedResourcesTranslated;
    ULONG i;
    if (!raw || !translated) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < translated->List[0].PartialResourceList.Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR t = &translated->List[0].PartialResourceList.PartialDescriptors[i];
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = &raw->List[0].PartialResourceList.PartialDescriptors[i];
        pr98Line("DMA", "resource type", t->Type);
        if (t->Type == CmResourceTypeMemory && !x->Registers) {
            x->Bar = r->u.Memory.Start.LowPart;
            x->Registers = MmMapIoSpace(t->u.Memory.Start, PAGE_SIZE, MmNonCached);
            pr98Line("DMA", "  memory", x->Bar);
        } else if (t->Type == CmResourceTypeInterrupt) {
            x->Vector = t->u.Interrupt.Vector;
            x->Level = (KIRQL)t->u.Interrupt.Level;
            x->Affinity = t->u.Interrupt.Affinity;
            x->Mode = (t->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive;
            x->Shared = t->ShareDisposition == CmResourceShareShared;
            pr98Line("DMA", "  interrupt vector", x->Vector);
            pr98Line("DMA", "  raw level", r->u.Interrupt.Level);
        }
    }
    if (!x->Registers) return STATUS_INSUFFICIENT_RESOURCES;
    check("DMA", "edu identification", rd(x, 0) == 0x010000edUL, rd(x, 0));
    busMaster(x);
    x->Index = started;
    devices[started < 2 ? started : 1] = x;
    ++started;
    if (x->Index == 0) readR4(x);
    if (started == 2) readR5();
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT fdo, PIRP irp)
{
    EXT *x = fdo->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    UCHAR minor = s->MinorFunction;
    NTSTATUS status;
    pr98Line("DMA", "pnp minor", minor);
    if (minor == IRP_MN_START_DEVICE) {
        KEVENT event;
        KeInitializeEvent(&event, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &event, TRUE, TRUE, TRUE);
        status = IoCallDriver(x->Lower, irp);
        if (status == STATUS_PENDING) KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
        if (NT_SUCCESS(status)) status = start(x, irp);
        irp->IoStatus.Status = status;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    }
    if (minor == IRP_MN_REMOVE_DEVICE || minor == IRP_MN_STOP_DEVICE || minor == IRP_MN_SURPRISE_REMOVAL) {
        if (x->Interrupt) {
            IoDisconnectInterrupt(x->Interrupt);
            x->Interrupt = NULL;
        }
    }
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(x->Lower, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(x->Lower);
        IoDeleteDevice(fdo);
    }
    return status;
}

static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT fdo, PIRP irp)
{
    EXT *x = fdo->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI dispatchOther(PDEVICE_OBJECT fdo, PIRP irp)
{
    EXT *x = fdo->DeviceExtension;
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT fdo;
    EXT *x;
    NTSTATUS status = IoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &fdo);
    pr98Line("DMA", "AddDevice pdo", (ULONG)pdo);
    if (!NT_SUCCESS(status)) return status;
    x = fdo->DeviceExtension;
    RtlZeroMemory(x, sizeof(*x));
    x->Self = fdo;
    x->Pdo = pdo;
    x->Lower = IoAttachDeviceToDeviceStack(fdo, pdo);
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatchOther;
    driver->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    driver->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    driver->DriverExtension->AddDevice = addDevice;
    pr98Put("PR98 DMA DriverEntry\r\n");
    return STATUS_SUCCESS;
}
