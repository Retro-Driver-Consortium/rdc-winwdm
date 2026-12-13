/* DMA entry points of the NDIS 5 host (design record 0069).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndishw.h"

#define DMA_TAG 0x44444e57UL
#define BUS_MASTER 8
#define NDIS_MAP_REGISTER_LIMIT 64  /* XP DDK NdisMAllocateMapRegisters */
#define DMA_LIMIT_24 0x00ffffffUL
#define DMA_LIMIT_32 0xffffffffUL
#define SCATTER_PACKET_INFO 5  /* XP DDK ndis.h, NDIS_PER_PACKET_INFO */

typedef struct {
    WKN_HW_RESOURCE Resource;
    WORK_QUEUE_ITEM Work;
    WKN_ADAPTER *Owner;
    PDMA_ADAPTER Dma;
    PVOID Virtual;
    PHYSICAL_ADDRESS Physical;
    ULONG Bytes, Allocated;
    BOOLEAN Cached;
} WKN_COMMON;

typedef struct _WKN_DMA_WORK {
    WKN_WORK Item;
    WORK_QUEUE_ITEM Work;
    struct _WKN_DMA_WORK *Next;
    WKN_ADAPTER *Owner;
    PVOID Context, Virtual;
    PHYSICAL_ADDRESS Physical;
    ULONG Bytes;
    BOOLEAN Cached;
} WKN_DMA_WORK;

typedef struct {
    PVOID Base;
    PMDL Mdl;
    ULONG Fragments;
    BOOLEAN Write;
} WKN_DMA_MAP;

typedef struct _WKN_DMA_MAPS {
    WKN_HW_RESOURCE Resource;
    PDMA_ADAPTER Dma;
    ULONG Count, Pages, Maximum, Limit;
    WKN_DMA_MAP Slots[1];                /* followed by Pages lengths per slot */
} WKN_DMA_MAPS;

typedef struct _WKN_DMA_SCATTER {
    WKN_HW_RESOURCE Resource;
    PDMA_ADAPTER Dma;
    ULONG Maximum;
} WKN_DMA_SCATTER;

/* Windows XP DDK ndis.h: NDIS_PHYSICAL_ADDRESS_UNIT and NDIS_DMA_DESCRIPTION. */
typedef struct {
    PHYSICAL_ADDRESS Physical;
    UINT Length;
} WKN_DMA_UNIT;

typedef struct {
    BOOLEAN DemandMode, AutoInitialize, DmaChannelSpecified;
    DMA_WIDTH Width;
    DMA_SPEED Speed;
    ULONG Port, Channel;
} WKN_DMA_DESCRIPTION;

typedef struct _WKN_DMA_CHANNEL {
    WKN_HW_RESOURCE Resource;
    WKN_ADAPTER *Owner;
    PDMA_ADAPTER Dma;
    PVOID Base;
    PMDL Mdl;
    ULONG Pages, Maximum, Offset, Bytes, Limit;
    BOOLEAN Write, Busy;
} WKN_DMA_CHANNEL;

typedef VOID (NDISAPI *WKN_ALLOCATE_COMPLETE)(PVOID, PVOID, PHYSICAL_ADDRESS *, ULONG, PVOID);

static void zeroDma(PVOID memory, ULONG bytes)
{
    PUCHAR p = memory;
    while (bytes--) *p++ = 0;
}

static BOOLEAN pciDma(WKN_ADAPTER *a)
{
    return a->RawResources && a->RawResources->Count &&
        a->RawResources->List[0].InterfaceType == PCIBus;
}

static void describe(WKN_ADAPTER *a, DEVICE_DESCRIPTION *d, ULONG length)
{
    zeroDma(d, sizeof(*d));
    d->Version = DEVICE_DESCRIPTION_VERSION;
    d->InterfaceType = (INTERFACE_TYPE)a->Block.AdapterType;
    if (a->RawResources && a->RawResources->Count) {
        d->InterfaceType = a->RawResources->List[0].InterfaceType;
        d->BusNumber = a->RawResources->List[0].BusNumber;
    }
    d->MaximumLength = length;
}

static BOOLEAN inAperture(PHYSICAL_ADDRESS address, ULONG length, ULONG limit)
{
    ULONGLONG base = (ULONGLONG)address.QuadPart;
    return length && base <= limit && length - 1 <= limit - base;
}

static PDMA_ADAPTER commonAdapter(WKN_ADAPTER *a, ULONG length)
{
    PDMA_ADAPTER dma, candidate;
    DEVICE_DESCRIPTION d;
    ULONG registers;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    dma = a->CommonDma;
    KeReleaseSpinLock(&a->Lock, old);
    if (dma) return dma;

    describe(a, &d, length);
    /* Even a narrow PCI function uses the PCI bus-master provider.
     * The attribute selects its address aperture (record 0069). */
    d.Master = TRUE;
    d.Dma32BitAddresses = !!(a->Attributes & BUS_MASTER);
    candidate = IoGetDmaAdapter(a->Pdo, &d, &registers);
    if (!candidate) return NULL;
    KeAcquireSpinLock(&a->Lock, &old);
    if (!a->CommonDma) {
        a->CommonDma = candidate;
        candidate = NULL;
    }
    dma = a->CommonDma;
    KeReleaseSpinLock(&a->Lock, old);
    if (candidate) candidate->DmaOperations->PutDmaAdapter(candidate);
    return dma;
}

void WkNdisReleaseDmaAdapter(WKN_ADAPTER *a)
{
    PDMA_ADAPTER dma = a->CommonDma;
    if (dma) dma->DmaOperations->PutDmaAdapter(dma);
    a->CommonDma = NULL;
    a->DmaScatter = NULL;
    a->DmaMaps = NULL;
    a->DmaInitialized = FALSE;
}

static void releaseCommon(WKN_HW_RESOURCE *resource)
{
    WKN_COMMON *b = (WKN_COMMON *)resource;
    b->Dma->DmaOperations->FreeCommonBuffer(b->Dma, b->Allocated, b->Physical, b->Virtual, b->Cached);
    ExFreePool(b);
}

static void allocateCommon(WKN_ADAPTER *a, ULONG bytes, BOOLEAN cached, PVOID *out, PHYSICAL_ADDRESS *physical)
{
    WKN_COMMON *b;
    PDMA_ADAPTER dma;
    ULONG limit = (a->Attributes & BUS_MASTER) ? DMA_LIMIT_32 : DMA_LIMIT_24;
    KIRQL old;

    if (!bytes || bytes > DMA_LIMIT_32 - (PAGE_SIZE - 1)) return;
    b = ExAllocatePoolWithTag(NonPagedPool, sizeof(*b), DMA_TAG);
    if (!b) return;
    b->Allocated = (bytes + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    dma = commonAdapter(a, b->Allocated);
    if (!dma) {
        ExFreePool(b);
        return;
    }
    b->Resource.Name = "NdisMAllocateSharedMemory";
    b->Resource.Release = releaseCommon;
    b->Owner = a;
    b->Dma = dma;
    b->Bytes = bytes;
    /* ReactOS: cache policy belongs to the adapter operations. WINWDM's
     * Windows 95 common-buffer provider ignores this recorded flag. */
    b->Cached = cached;
    b->Physical.QuadPart = 0;
    b->Virtual = dma->DmaOperations->AllocateCommonBuffer(dma, b->Allocated, &b->Physical, cached);
    if (!b->Virtual) {
        ExFreePool(b);
        return;
    }
    if (((ULONG_PTR)b->Virtual & (PAGE_SIZE - 1)) || (b->Physical.QuadPart & (PAGE_SIZE - 1)) ||
        !inAperture(b->Physical, b->Allocated, limit)) {
        releaseCommon(&b->Resource);
        return;
    }
    zeroDma(b->Virtual, b->Allocated);
    KeAcquireSpinLock(&a->Lock, &old);
    WkNdisTrackHardwareLocked(a, &b->Resource);
    KeReleaseSpinLock(&a->Lock, old);
    *out = b->Virtual;
    *physical = b->Physical;
}

VOID NDISAPI NdisMAllocateSharedMemory(PVOID h, ULONG bytes, BOOLEAN cached, PVOID *out, PHYSICAL_ADDRESS *physical)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(h);
    *out = NULL;
    physical->QuadPart = 0;
    if (!a) return;
    if (pciDma(a)) allocateCommon(a, bytes, cached, out, physical);
    WkNdisLeaveHardware(a);
}

static void dmaWorkDone(WKN_ADAPTER *a)
{
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    --a->DmaPending;
    KeReleaseSpinLock(&a->Lock, old);
}

static VOID NTAPI freeCommonWorker(PVOID context)
{
    WKN_COMMON *b = context;
    WKN_ADAPTER *a = b->Owner;
    releaseCommon(&b->Resource);
    dmaWorkDone(a);
}

VOID NDISAPI NdisMFreeSharedMemory(PVOID h, ULONG bytes, BOOLEAN cached, PVOID va, PHYSICAL_ADDRESS physical)
{
    WKN_ADAPTER *a = WkNdisEnterDma(h);
    WKN_HW_RESOURCE *resource;
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    for (resource = a->HardwareResources; resource; resource = resource->Next) {
        WKN_COMMON *b = (WKN_COMMON *)resource;
        if (resource->Release != releaseCommon || b->Virtual != va || b->Bytes != bytes ||
            b->Cached != cached || b->Physical.QuadPart != physical.QuadPart) continue;
        WkNdisUntrackHardwareLocked(a, resource);
        if (old != PASSIVE_LEVEL) ++a->DmaPending;
        break;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (resource && old == PASSIVE_LEVEL) releaseCommon(resource);
    else if (resource) {
        WKN_COMMON *b = (WKN_COMMON *)resource;
        ExInitializeWorkItem(&b->Work, freeCommonWorker, b);
        ExQueueWorkItem(&b->Work, DelayedWorkQueue);
    }
    WkNdisLeaveHardware(a);
}

static VOID NTAPI allocateCommonWorker(PVOID context)
{
    WKN_DMA_WORK *w = context;
    WKN_ADAPTER *a = w->Owner;
    KIRQL old;
    allocateCommon(a, w->Bytes, w->Cached, &w->Virtual, &w->Physical);
    KeAcquireSpinLock(&a->Lock, &old);
    WkNdisPostDmaWorkLocked(a, &w->Item);
    KeReleaseSpinLock(&a->Lock, old);
}

WKN_STATUS NDISAPI NdisMAllocateSharedMemoryAsync(PVOID h, ULONG bytes, BOOLEAN cached, PVOID context)
{
    WKN_ADAPTER *a = WkNdisEnterDma(h);
    WKN_DMA_WORK *w = NULL;
    KIRQL old;
    BOOLEAN queue = FALSE;
    if (!a) return WKN_RESOURCES;
    if (bytes && pciDma(a) && a->Driver->Chars.AllocateCompleteHandler)
        w = ExAllocatePoolWithTag(NonPagedPool, sizeof(*w), DMA_TAG);
    if (w) {
        zeroDma(w, sizeof(*w));
        w->Owner = a;
        w->Bytes = bytes;
        w->Cached = cached;
        w->Context = context;
        ExInitializeWorkItem(&w->Work, allocateCommonWorker, w);
        KeAcquireSpinLock(&a->Lock, &old);
        if (a->Phase == WKN_PHASE_INITIALIZING || a->Phase == WKN_PHASE_READY) {
            ++a->DmaPending;
            queue = a->DmaInitialized;
            if (!queue) {
                WKN_DMA_WORK **tail = &a->DmaWork;
                while (*tail) tail = &(*tail)->Next;
                *tail = w;
            }
        } else {
            ExFreePool(w);
            w = NULL;
        }
        KeReleaseSpinLock(&a->Lock, old);
        if (queue) ExQueueWorkItem(&w->Work, DelayedWorkQueue);
    }
    WkNdisLeaveHardware(a);
    return w ? WKN_PENDING : WKN_RESOURCES;
}

void WkNdisStartDmaWork(WKN_ADAPTER *a, BOOLEAN initialized)
{
    WKN_DMA_WORK *work;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    a->DmaInitialized = initialized;
    work = a->DmaWork;
    a->DmaWork = NULL;
    KeReleaseSpinLock(&a->Lock, old);
    while (work) {
        WKN_DMA_WORK *next = work->Next;
        if (initialized) ExQueueWorkItem(&work->Work, DelayedWorkQueue);
        else {
            ExFreePool(work);
            dmaWorkDone(a);
        }
        work = next;
    }
}

void WkNdisCompleteDmaWork(WKN_ADAPTER *a, WKN_WORK *item)
{
    WKN_DMA_WORK *w = CONTAINING_RECORD(item, WKN_DMA_WORK, Item);
    ((WKN_ALLOCATE_COMPLETE)a->Driver->Chars.AllocateCompleteHandler)(
        a->Block.MiniportAdapterContext, w->Virtual, &w->Physical, w->Bytes, w->Context);
    ExFreePool(w);
    dmaWorkDone(a);
}

typedef struct {
    KEVENT Event;
    PVOID Base;
    IO_ALLOCATION_ACTION Action;
} WKN_DMA_GRANT;

static IO_ALLOCATION_ACTION NTAPI grantDma(PDEVICE_OBJECT dev, PIRP irp, PVOID base, PVOID context)
{
    WKN_DMA_GRANT *grant = context;
    IO_ALLOCATION_ACTION action = grant->Action;
    (void)dev; (void)irp;
    grant->Base = base;                  /* a NULL base is valid on some HALs */
    KeSetEvent(&grant->Event, IO_NO_INCREMENT, FALSE);
    return action;
}

static BOOLEAN allocateChannel(WKN_ADAPTER *a, PDMA_ADAPTER dma, ULONG pages,
                               IO_ALLOCATION_ACTION action, PVOID *base)
{
    WKN_DMA_GRANT grant;
    NTSTATUS status;
    KIRQL old;
    KeInitializeEvent(&grant.Event, NotificationEvent, FALSE);
    grant.Action = action;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = dma->DmaOperations->AllocateAdapterChannel(dma, a->Fdo, pages, grantDma, &grant);
    KeLowerIrql(old);
    if (!NT_SUCCESS(status)) return FALSE;
    KeWaitForSingleObject(&grant.Event, Executive, KernelMode, FALSE, NULL);
    *base = grant.Base;
    return TRUE;
}

/* Worst case is a buffer starting one byte before the end of a page. */
static ULONG dmaPages(ULONG maximum)
{
    return maximum == 1 ? 1 : ((maximum - 2) / PAGE_SIZE) + 2;
}

static void freeBases(WKN_DMA_MAPS *maps)
{
    PDMA_ADAPTER dma = maps->Dma;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    while (maps->Count) {
        --maps->Count;
        dma->DmaOperations->FreeMapRegisters(dma, maps->Slots[maps->Count].Base, maps->Pages);
    }
    KeLowerIrql(old);
}

static void releaseMaps(WKN_HW_RESOURCE *resource)
{
    WKN_DMA_MAPS *maps = (WKN_DMA_MAPS *)resource;
    freeBases(maps);
    maps->Dma->DmaOperations->PutDmaAdapter(maps->Dma);
    ExFreePool(maps);
}

WKN_STATUS NDISAPI NdisMAllocateMapRegisters(PVOID h, UINT channel, ULONG size, ULONG count, ULONG maximum)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(h);
    WKN_DMA_MAPS *maps;
    DEVICE_DESCRIPTION d;
    ULONG pages, available, slotBytes;
    WKN_STATUS status = WKN_RESOURCES;
    KIRQL old;
    if (!a) return status;
    if (!pciDma(a) || !count || !maximum || size > 2) goto done;
    KeAcquireSpinLock(&a->Lock, &old);
    maps = a->DmaMaps;
    KeReleaseSpinLock(&a->Lock, old);
    if (maps) goto done;
    if (!(a->Attributes & BUS_MASTER)) {
        status = WKN_NOT_SUPPORTED;
        goto done;
    }
    pages = dmaPages(maximum);
    slotBytes = sizeof(WKN_DMA_MAP) + pages * sizeof(ULONG);
    if (count > NDIS_MAP_REGISTER_LIMIT / pages) goto done;
    maps = ExAllocatePoolWithTag(NonPagedPool, FIELD_OFFSET(WKN_DMA_MAPS, Slots) + count * slotBytes, DMA_TAG);
    if (!maps) goto done;
    maps->Resource.Name = "NdisMAllocateMapRegisters";
    maps->Resource.Release = releaseMaps;
    maps->Count = 0;
    maps->Pages = pages;
    maps->Maximum = maximum;
    maps->Limit = size ? DMA_LIMIT_32 : DMA_LIMIT_24;
    describe(a, &d, maximum);
    d.Master = d.ScatterGather = TRUE;
    d.DmaChannel = channel;
    d.Dma32BitAddresses = size == 1;     /* NDIS_DMA_32BITS */
    d.Dma64BitAddresses = size == 2;     /* NDIS_DMA_64BITS */
    maps->Dma = IoGetDmaAdapter(a->Pdo, &d, &available);
    if (!maps->Dma) {
        ExFreePool(maps);
        goto done;
    }
    /* ReactOS: each NDIS base register owns a separate HAL grant. */
    while (available >= pages && maps->Count != count) {
        WKN_DMA_MAP *slot = &maps->Slots[maps->Count];
        slot->Mdl = NULL;
        if (!allocateChannel(a, maps->Dma, pages, DeallocateObjectKeepRegisters, &slot->Base)) break;
        ++maps->Count;
    }
    KeAcquireSpinLock(&a->Lock, &old);
    if (!a->DmaMaps && maps->Count == count) {
        a->DmaMaps = maps;
        WkNdisTrackHardwareLocked(a, &maps->Resource);
        status = WKN_SUCCESS;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (status != WKN_SUCCESS) releaseMaps(&maps->Resource);
done:
    WkNdisLeaveHardware(a);
    return status;
}

VOID NDISAPI NdisMFreeMapRegisters(PVOID h)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(h);
    WKN_DMA_MAPS *maps;
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    maps = a->DmaMaps;
    a->DmaMaps = NULL;
    if (maps) WkNdisUntrackHardwareLocked(a, &maps->Resource);
    KeReleaseSpinLock(&a->Lock, old);
    if (maps) releaseMaps(&maps->Resource);
    WkNdisLeaveHardware(a);
}

WKN_STATUS NDISAPI NdisQueryMapRegisterCount(int bus, PUINT count)
{
    /* ReactOS: the x86 interface has no bus-wide count to return. The
     * usable count comes from IoGetDmaAdapter for the particular device. */
    (void)bus;
    *count = 0;
    return WKN_NOT_SUPPORTED;
}

static PULONG fragmentLengths(WKN_DMA_MAPS *maps, ULONG index)
{
    return (PULONG)&maps->Slots[maps->Count] + index * maps->Pages;
}

static void flushMapping(WKN_DMA_MAPS *maps, ULONG index)
{
    WKN_DMA_MAP *slot = &maps->Slots[index];
    PULONG lengths = fragmentLengths(maps, index);
    PUCHAR at = MmGetMdlVirtualAddress(slot->Mdl);
    ULONG i;
    for (i = 0; i < slot->Fragments; ++i) {
        maps->Dma->DmaOperations->FlushAdapterBuffers(maps->Dma, slot->Mdl,
            slot->Base, at, lengths[i], slot->Write);
        at += lengths[i];
    }
    slot->Mdl = NULL;
}

VOID NDISAPI NdisMStartBufferPhysicalMapping(PVOID h, PMDL mdl, ULONG index, BOOLEAN write, PVOID array, PUINT count)
{
    WKN_ADAPTER *a = WkNdisEnterDma(h);
    WKN_DMA_UNIT *units = array;
    WKN_DMA_MAPS *maps;
    KIRQL old;
    *count = 0;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    maps = a->DmaMaps;
    if (maps && index < maps->Count && mdl && array && !maps->Slots[index].Mdl &&
        MmGetMdlByteCount(mdl) && MmGetMdlByteCount(mdl) <= maps->Maximum) {
        WKN_DMA_MAP *slot = &maps->Slots[index];
        ULONG left = MmGetMdlByteCount(mdl);
        PUCHAR at = MmGetMdlVirtualAddress(mdl);
        PULONG lengths = fragmentLengths(maps, index);
        slot->Mdl = mdl;
        slot->Write = write;
        slot->Fragments = 0;
        /* ReactOS: ArraySize is output only. The caller sizes this array
         * for the number of pages its buffer can span. */
        while (left && slot->Fragments < maps->Pages) {
            ULONG n = left, i = slot->Fragments;
            PHYSICAL_ADDRESS physical = maps->Dma->DmaOperations->MapTransfer(
                maps->Dma, mdl, slot->Base, at, &n, write);
            if (!n || n > left) break;
            lengths[i] = n;
            ++slot->Fragments;
            if (!inAperture(physical, n, maps->Limit)) break;
            units[i].Physical = physical;
            units[i].Length = n;
            left -= n;
            if (left && slot->Fragments == ADDRESS_AND_SIZE_TO_SPAN_PAGES(MmGetMdlVirtualAddress(mdl),
                    MmGetMdlByteCount(mdl))) break;
            at += n;
        }
        if (left) flushMapping(maps, index);
        else *count = slot->Fragments;
    }
    KeReleaseSpinLock(&a->Lock, old);
    WkNdisLeaveHardware(a);
}

VOID NDISAPI NdisMCompleteBufferPhysicalMapping(PVOID h, PMDL mdl, ULONG index)
{
    WKN_ADAPTER *a = WkNdisEnterDma(h);
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    if (mdl && a->DmaMaps && index < a->DmaMaps->Count && a->DmaMaps->Slots[index].Mdl == mdl)
        flushMapping(a->DmaMaps, index);
    KeReleaseSpinLock(&a->Lock, old);
    WkNdisLeaveHardware(a);
}

static void releaseScatter(WKN_HW_RESOURCE *resource)
{
    WKN_DMA_SCATTER *sg = (WKN_DMA_SCATTER *)resource;
    sg->Dma->DmaOperations->PutDmaAdapter(sg->Dma);
    ExFreePool(sg);
}

WKN_STATUS NDISAPI NdisMInitializeScatterGatherDma(PVOID h, BOOLEAN wide, ULONG maximum)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(h);
    WKN_DMA_SCATTER *sg;
    DEVICE_DESCRIPTION d;
    ULONG registers;
    WKN_STATUS status = WKN_NOT_SUPPORTED;
    KIRQL old;
    if (!a) return status;
    if (!pciDma(a) || !(a->Attributes & BUS_MASTER) || a->Driver->Chars.MajorNdisVersion != 5) goto done;
    status = WKN_RESOURCES;
    if (!maximum) goto done;
    sg = ExAllocatePoolWithTag(NonPagedPool, sizeof(*sg), DMA_TAG);
    if (!sg) goto done;
    describe(a, &d, maximum);
    d.Master = d.ScatterGather = d.Dma32BitAddresses = TRUE;
    d.Dma64BitAddresses = wide;
    sg->Dma = IoGetDmaAdapter(a->Pdo, &d, &registers);
    if (!sg->Dma) {
        ExFreePool(sg);
        goto done;
    }
    sg->Resource.Name = "NdisMInitializeScatterGatherDma";
    sg->Resource.Release = releaseScatter;
    sg->Maximum = maximum;
    KeAcquireSpinLock(&a->Lock, &old);
    if (!a->DmaScatter && a->Phase == WKN_PHASE_INITIALIZING &&
        sg->Dma->DmaOperations->GetScatterGatherList && sg->Dma->DmaOperations->PutScatterGatherList) {
        a->DmaScatter = sg;
        WkNdisTrackHardwareLocked(a, &sg->Resource);
        status = WKN_SUCCESS;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (status != WKN_SUCCESS) releaseScatter(&sg->Resource);
done:
    WkNdisLeaveHardware(a);
    return status;
}

static VOID NTAPI scatterReady(PDEVICE_OBJECT dev, PIRP irp, PSCATTER_GATHER_LIST list, PVOID context)
{
    WKN_SEND *s = context;
    (void)dev; (void)irp;
    s->ScatterList = list;
}

static PVOID *scatterInfo(WKN_PACKET *packet)
{
    PVOID *ext = (PVOID *)((PUCHAR)packet + packet->Private.NdisPacketOobOffset + sizeof(WKN_PACKET_OOB));
    return &ext[SCATTER_PACKET_INFO];
}

BOOLEAN WkNdisMapSend(WKN_ADAPTER *a, WKN_SEND *s)
{
    WKN_DMA_SCATTER *sg = a->DmaScatter;
    ULONG length, i;
    PSCATTER_GATHER_LIST list;
    if (!sg || s->ScatterList) return TRUE;
    length = MmGetMdlByteCount(s->Mdl);
    if (!length || length > sg->Maximum) return FALSE;
    s->ScatterAdapter = sg->Dma;
    /* Both providers deliver the list inline. The host's transmit packet
     * is one nonpaged MDL whose pages may span multiple DMA fragments. */
    if (!NT_SUCCESS(sg->Dma->DmaOperations->GetScatterGatherList(sg->Dma, a->Fdo, s->Mdl,
            MmGetMdlVirtualAddress(s->Mdl), length, scatterReady, s, TRUE))) goto fail;
    list = s->ScatterList;
    if (!list || !list->NumberOfElements) goto fail;
    for (i = 0; i < list->NumberOfElements; ++i) {
        if (list->Elements[i].Length > length ||
            !inAperture(list->Elements[i].Address, list->Elements[i].Length, DMA_LIMIT_32)) goto fail;
        length -= list->Elements[i].Length;
    }
    if (length) goto fail;
    /* ReactOS: the miniport finds the list in the NDIS packet extension. */
    *scatterInfo(s->Packet) = list;
    return TRUE;
fail:
    WkNdisUnmapSend(s);
    return FALSE;
}

void WkNdisUnmapSend(WKN_SEND *s)
{
    PDMA_ADAPTER dma = s->ScatterAdapter;
    if (!s->ScatterList) return;
    dma->DmaOperations->PutScatterGatherList(dma, s->ScatterList, TRUE);
    s->ScatterList = NULL;
    *scatterInfo(s->Packet) = NULL;
}

ULONG NDISAPI NdisMGetDmaAlignment(PVOID h)
{
    WKN_ADAPTER *a = WkNdisEnterDma(h);
    PDMA_ADAPTER dma;
    ULONG alignment = 1;
    KIRQL old;
    if (!a) return alignment;
    KeAcquireSpinLock(&a->Lock, &old);
    dma = a->DmaScatter ? a->DmaScatter->Dma : a->DmaMaps ? a->DmaMaps->Dma : a->CommonDma;
    if (dma) alignment = dma->DmaOperations->GetDmaAlignment(dma);
    KeReleaseSpinLock(&a->Lock, old);
    WkNdisLeaveHardware(a);
    return alignment;
}

static void freeSlaveChannel(WKN_DMA_CHANNEL *channel)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    channel->Dma->DmaOperations->FreeAdapterChannel(channel->Dma);
    KeLowerIrql(old);
}

static void releaseChannel(WKN_HW_RESOURCE *resource)
{
    WKN_DMA_CHANNEL *channel = (WKN_DMA_CHANNEL *)resource;
    if (channel->Mdl) freeSlaveChannel(channel);
    channel->Dma->DmaOperations->PutDmaAdapter(channel->Dma);
    ExFreePool(channel);
}

WKN_DMA_CHANNEL *WkNdisTakeDmaChannelLocked(WKN_ADAPTER *a, PVOID h)
{
    WKN_HW_RESOURCE *r;
    for (r = a->HardwareResources; r; r = r->Next) {
        WKN_DMA_CHANNEL *channel = (WKN_DMA_CHANNEL *)r;
        if (r == h && r->Release == releaseChannel && !channel->Busy) {
            channel->Busy = TRUE;
            ++a->Entries;
            return channel;
        }
    }
    return NULL;
}

static void leaveChannel(WKN_DMA_CHANNEL *channel)
{
    WKN_ADAPTER *a = channel->Owner;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    channel->Busy = FALSE;
    KeReleaseSpinLock(&a->Lock, old);
    WkNdisLeaveHardware(a);
}

WKN_STATUS NDISAPI NdisMRegisterDmaChannel(PVOID *out, PVOID h, UINT number, BOOLEAN wide, PVOID desc, ULONG maximum)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(h);
    const WKN_DMA_DESCRIPTION *nd = desc;
    DEVICE_DESCRIPTION d;
    WKN_DMA_CHANNEL *channel;
    KIRQL old;
    static BOOLEAN logged;
    WKN_STATUS status = WKN_RESOURCES;
    *out = NULL;
    if (!a) return status;
    describe(a, &d, maximum);
    if (d.InterfaceType != Isa || (a->Attributes & BUS_MASTER)) {
        status = WKN_NOT_SUPPORTED;
        WkNdisHardwareAbsent("NdisMRegisterDmaChannel", &logged);
        goto done;
    }
    if (!nd || !maximum || number > 7 || number == 4) goto done;
    channel = ExAllocatePoolWithTag(NonPagedPool, sizeof(*channel), DMA_TAG);
    if (!channel) goto done;
    zeroDma(channel, sizeof(*channel));
    d.DemandMode = nd->DemandMode;
    d.AutoInitialize = nd->AutoInitialize;
    d.Dma32BitAddresses = wide;
    d.DmaChannel = nd->DmaChannelSpecified ? nd->Channel : number;
    d.DmaWidth = nd->Width;
    d.DmaSpeed = nd->Speed;
    d.DmaPort = nd->Port;
    if (d.DmaChannel > 7 || d.DmaChannel == 4) {
        ExFreePool(channel);
        goto done;
    }
    /* ReactOS: this is a slave adapter separate from the PCI bus master.
     * A provider without system DMA (Windows 95) returns NULL here. */
    channel->Dma = IoGetDmaAdapter(a->Pdo, &d, &channel->Pages);
    if (!channel->Dma) {
        ExFreePool(channel);
        WkNdisHardwareAbsent("NdisMRegisterDmaChannel", &logged);
        goto done;
    }
    channel->Resource.Name = "NdisMRegisterDmaChannel";
    channel->Resource.Release = releaseChannel;
    channel->Owner = a;
    channel->Maximum = maximum;
    channel->Limit = wide ? DMA_LIMIT_32 : DMA_LIMIT_24;
    KeAcquireSpinLock(&a->Lock, &old);
    WkNdisTrackHardwareLocked(a, &channel->Resource);
    KeReleaseSpinLock(&a->Lock, old);
    *out = channel;
    status = WKN_SUCCESS;
done:
    WkNdisLeaveHardware(a);
    return status;
}

VOID NDISAPI NdisMDeregisterDmaChannel(PVOID h)
{
    WKN_DMA_CHANNEL *channel;
    WKN_ADAPTER *a;
    KIRQL old;
    static BOOLEAN logged;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    channel = WkNdisFindDmaChannel(h);
    if (!channel) {
        WkNdisHardwareAbsent("NdisMDeregisterDmaChannel", &logged);
        return;
    }
    a = channel->Owner;
    KeAcquireSpinLock(&a->Lock, &old);
    WkNdisUntrackHardwareLocked(a, &channel->Resource);
    KeReleaseSpinLock(&a->Lock, old);
    releaseChannel(&channel->Resource);
    WkNdisLeaveHardware(a);
}

VOID NDISAPI NdisSetupDmaTransfer(WKN_STATUS *status, PVOID h, PMDL mdl, ULONG offset, ULONG bytes, BOOLEAN write)
{
    WKN_DMA_CHANNEL *channel;
    PDMA_ADAPTER dma;
    PUCHAR at;
    ULONG mapped, pages;
    PHYSICAL_ADDRESS physical;
    KIRQL old;
    static BOOLEAN logged;
    *status = WKN_RESOURCES;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    channel = WkNdisFindDmaChannel(h);
    if (!channel) {
        WkNdisHardwareAbsent("NdisSetupDmaTransfer", &logged);
        return;
    }
    if (channel->Mdl || !mdl || !bytes || bytes > channel->Maximum ||
        offset >= MmGetMdlByteCount(mdl) || bytes > MmGetMdlByteCount(mdl) - offset) goto done;
    at = (PUCHAR)MmGetMdlVirtualAddress(mdl) + offset;
    /* A HAL grant may be deferred while another client holds the 8237. */
    pages = ADDRESS_AND_SIZE_TO_SPAN_PAGES(at, bytes);
    dma = channel->Dma;
    if (pages > channel->Pages || !allocateChannel(channel->Owner, dma, pages, KeepObject, &channel->Base))
        goto done;
    mapped = bytes;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    physical = dma->DmaOperations->MapTransfer(dma, mdl, channel->Base, at, &mapped, write);
    if (mapped == bytes && inAperture(physical, mapped, channel->Limit)) {
        channel->Mdl = mdl;
        channel->Offset = offset;
        channel->Bytes = bytes;
        channel->Write = write;
        *status = WKN_SUCCESS;
    } else {
        dma->DmaOperations->FreeAdapterChannel(dma);
    }
    KeLowerIrql(old);
done:
    leaveChannel(channel);
}

VOID NDISAPI NdisCompleteDmaTransfer(WKN_STATUS *status, PVOID h, PMDL mdl, ULONG offset, ULONG bytes, BOOLEAN write)
{
    WKN_DMA_CHANNEL *channel = WkNdisFindDmaChannel(h);
    KIRQL old;
    static BOOLEAN logged;
    *status = WKN_RESOURCES;
    if (!channel) {
        WkNdisHardwareAbsent("NdisCompleteDmaTransfer", &logged);
        return;
    }
    if (mdl && channel->Mdl == mdl && channel->Offset == offset &&
        channel->Bytes == bytes && channel->Write == write) {
        PDMA_ADAPTER dma = channel->Dma;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        *status = dma->DmaOperations->FlushAdapterBuffers(dma, mdl, channel->Base,
            (PUCHAR)MmGetMdlVirtualAddress(mdl) + offset, bytes, write) ? WKN_SUCCESS : WKN_FAILURE;
        dma->DmaOperations->FreeAdapterChannel(dma);
        channel->Mdl = NULL;
        KeLowerIrql(old);
    }
    leaveChannel(channel);
}

ULONG NDISAPI NdisMReadDmaCounter(PVOID h)
{
    WKN_DMA_CHANNEL *channel = WkNdisFindDmaChannel(h);
    ULONG count = 0;
    static BOOLEAN logged;
    if (!channel) WkNdisHardwareAbsent("NdisMReadDmaCounter", &logged);
    else {
        if (channel->Mdl) count = channel->Dma->DmaOperations->ReadDmaCounter(channel->Dma);
        leaveChannel(channel);
    }
    return count;
}

#ifdef WKN_PCI_TRACE
/* The hang dump's look at the device, to tell a receive the miniport refused
 * from a lost interrupt. Read only, and only where every access is known to be
 * the device's own: an RTL8139 (PCI 10EC:8139, its ID read at start and again
 * at the dump) whose BAR 0, decoded, is a port range of the start assignment
 * of at least the 256 bytes of its register file (rtlPorts; the HAL's PCI
 * configuration reads are allowed at DISPATCH_LEVEL). The ring is the miniport's shared memory that holds the
 * device's ring base (RBSTART) and the whole ring the receive configuration
 * names (RBLEN: 8 KB << n, plus the 16-byte tail); its words are read under
 * the adapter's lock, which keeps the buffer from being freed, and only
 * inside it. No vendor context is read. */
#define RTL8139_ID 0x813910ecUL
#define RTL_REGISTERS 0x100UL
#define RTL_RBSTART 0x30
#define RTL_CR 0x37
#define RTL_CAPR 0x38
#define RTL_CBR 0x3a
#define RTL_IMR 0x3c
#define RTL_ISR 0x3e
#define RTL_RCR 0x44

/* The register ports, read again from the device at each dump: its ID still
 * the RTL8139's, I/O decode on (command bit 0), BAR 0 an I/O BAR, and BAR 0's
 * address the start of a raw port descriptor of the start assignment at
 * least the register file long; then that descriptor's translated
 * counterpart, as true ports. A configuration write that moved BAR 0 or
 * turned the decode off since the start suppresses the dump. 0 for none. */
static ULONG rtlPorts(WKN_ADAPTER *a)
{
    PCM_PARTIAL_RESOURCE_LIST raw, cooked;
    ULONG i, id = 0, bar = 0;
    USHORT command = 0;
    if (!a->PciLocationKnown || !a->RawResources || !a->RawResources->Count ||
        a->RawResources->List[0].InterfaceType != PCIBus || !a->TranslatedResources || !a->TranslatedResources->Count)
        return 0;
    if (HalGetBusDataByOffset(PCIConfiguration, a->PciBus, a->PciSlot, &id, 0, 4) != 4 || (id & 0xffffffffUL) != RTL8139_ID ||
        HalGetBusDataByOffset(PCIConfiguration, a->PciBus, a->PciSlot, &command, 4, 2) != 2 || !(command & 1) ||
        HalGetBusDataByOffset(PCIConfiguration, a->PciBus, a->PciSlot, &bar, 0x10, 4) != 4 || !(bar & 1))
        return 0;
    bar &= 0xfffffffcUL;
    raw = &a->RawResources->List[0].PartialResourceList;
    cooked = &a->TranslatedResources->List[0].PartialResourceList;
    if (raw->Count != cooked->Count) return 0;
    for (i = 0; i < raw->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = &raw->PartialDescriptors[i], t = &cooked->PartialDescriptors[i];
        if (r->Type != CmResourceTypePort || (ULONGLONG)r->u.Port.Start.QuadPart != bar) continue;
        if (t->Type != CmResourceTypePort || !(t->Flags & CM_RESOURCE_PORT_IO) ||
            r->u.Port.Length < RTL_REGISTERS || t->u.Port.Length < RTL_REGISTERS ||
            (ULONGLONG)t->u.Port.Start.QuadPart == 0 ||
            (ULONGLONG)t->u.Port.Start.QuadPart > 0x10000 - RTL_REGISTERS) return 0;
        return (ULONG)t->u.Port.Start.QuadPart;
    }
    return 0;
}

void WkNdisPciDumpHardware(WKN_ADAPTER *a)
{
    WKN_HW_RESOURCE *r;
    ULONG port, rbstart = 0, rcr = 0, ring, capr = 0, at;
    UINT w[4];                           /* the ring's 32-bit words */
    UINT cr = 0, cbr = 0, imr = 0, isr = 0;
    ULONGLONG base;
    BOOLEAN found = FALSE, writing;
    KIRQL old;
    if (a->PciId != RTL8139_ID) {
        DbgPrint("wkndis pci %p: device %08lx is not an RTL8139: no device dump\n", a, a->PciId);
        return;
    }
    /* No hosted configuration write between the BAR check and the last
     * register read (pciWriteBegin); the lines are printed after. */
    KeAcquireSpinLock(&a->Lock, &old);
    writing = a->PciConfigWriters != 0;
    if (!writing) a->PciDumping = TRUE;
    KeReleaseSpinLock(&a->Lock, old);
    if (writing) {
        DbgPrint("wkndis pci %p: a configuration write is in progress: no device dump\n", a);
        return;
    }
    port = rtlPorts(a);
    if (port) {
        capr = READ_PORT_USHORT((PUSHORT)(ULONG_PTR)(port + RTL_CAPR));
        rbstart = READ_PORT_ULONG((PULONG)(ULONG_PTR)(port + RTL_RBSTART));
        rcr = READ_PORT_ULONG((PULONG)(ULONG_PTR)(port + RTL_RCR));
        cr = READ_PORT_UCHAR((PUCHAR)(ULONG_PTR)(port + RTL_CR));
        cbr = READ_PORT_USHORT((PUSHORT)(ULONG_PTR)(port + RTL_CBR));
        imr = READ_PORT_USHORT((PUSHORT)(ULONG_PTR)(port + RTL_IMR));
        isr = READ_PORT_USHORT((PUSHORT)(ULONG_PTR)(port + RTL_ISR));
    }
    KeAcquireSpinLock(&a->Lock, &old);
    a->PciDumping = FALSE;
    KeReleaseSpinLock(&a->Lock, old);
    if (!port) {
        DbgPrint("wkndis pci %p: BAR 0 is not an assigned, decoded RTL8139 register file: no device dump\n", a);
        return;
    }
    DbgPrint("wkndis pci %p: device CR=%02x CAPR=%04x CBR=%04x IMR=%04x ISR=%04x RCR=%08lx RBSTART=%08lx\n", a,
        cr, (UINT)capr, cbr, imr, isr, rcr, rbstart);
    ring = 8192UL << ((rcr >> 11) & 3);
    at = ((capr + 16) & (ring - 1)) & ~3UL;
    KeAcquireSpinLock(&a->Lock, &old);
    for (r = a->HardwareResources; r; r = r->Next) {
        WKN_COMMON *b = (WKN_COMMON *)r;
        if (r->Release != releaseCommon) continue;
        base = (ULONGLONG)b->Physical.QuadPart;
        if (!rbstart || rbstart < base || rbstart - base > b->Bytes || b->Bytes - (rbstart - base) < ring + 16) continue;
        {
            const volatile UINT *v = (const volatile UINT *)((PUCHAR)b->Virtual + (ULONG)(rbstart - base) + at);
            w[0] = v[0]; w[1] = v[1]; w[2] = v[2]; w[3] = v[3];
        }
        found = TRUE;
        break;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (found)
        DbgPrint("wkndis pci %p: ring %lu bytes at %08lx: at CAPR+16 (%04lx) %08lx %08lx %08lx %08lx\n",
            a, ring, rbstart, at, (ULONG)w[0], (ULONG)w[1], (ULONG)w[2], (ULONG)w[3]);
    else
        DbgPrint("wkndis pci %p: no shared memory holds the %lu-byte ring at %08lx: ring not read\n", a, ring, rbstart);
}
#endif
