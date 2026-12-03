/* Stage 2 of the VMM backend: the DMA adapter (design record 0004,
 * section 3.7).
 *
 * Map registers are the identity wherever the buffer is within the
 * adapter's reach: a hosted driver's buffers are locked by the time it maps
 * them, so a bus address is the physical address. A page above the
 * adapter's limit (a 24-bit master given a buffer above 16 MB) is bounced,
 * as NT's HAL does: each map register can hold one bounce page, taken
 * below the limit the first time it is needed and given back with the map
 * registers. Slave (system) DMA through the 8237 is not offered.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"

#define WK_PAGE 4096UL
#define WK_PAGE_MASK (WK_PAGE - 1)
#define WK_MAX_MAP_REGISTERS 256UL
#define WK_MAP_SIGNATURE 0x70614d57UL          /* "WMap" */

typedef struct {
    DMA_ADAPTER Adapter;                       /* first: drivers see this */
    ULONG Limit;                               /* highest usable physical byte */
    ULONG MapRegisters;
    struct _WK_MAP *Kept;                      /* KeepObject's registers, for FreeAdapterChannel */
    BOOLEAN Busy;                              /* the channel is held (KeepObject) */
    struct _WK_WAITER *Waiting;                /* allocations queued while it is held */
} ADAPTER;

/* An AllocateAdapterChannel made while the channel is held: granted, in
 * order, when FreeAdapterChannel gives the channel back (NT queues them on
 * the adapter the same way). */
typedef struct _WK_WAITER {
    struct _WK_WAITER *Next;
    PDEVICE_OBJECT Device;
    ULONG MapRegisters;
    PDRIVER_CONTROL Execution;
    PVOID Context;
    struct _WK_MAP *Map;               /* reserved when the request was accepted */
} WK_WAITER;

/* One bounce page: where it is, and the part of the driver's buffer it
 * stands for in the transfer under way. */
typedef struct {
    PUCHAR Page;
    ULONG Physical;
    PUCHAR Source;
    ULONG Length;
} WK_BOUNCE;

/* A MapRegisterBase: the map registers one AllocateAdapterChannel gave. */
typedef struct _WK_MAP {
    ULONG Signature;
    ADAPTER *Adapter;
    ULONG Count, Used;
    WK_BOUNCE Slots[1];
} WK_MAP;

PDMA_ADAPTER NTAPI WvIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description,
    PULONG numberOfMapRegisters);

static PPFN_NUMBER mdlFrames(PMDL mdl)
{
    return (PPFN_NUMBER)(mdl + 1);
}

static VOID copyBytes(PUCHAR to, const UCHAR *from, ULONG n)
{
    while (n--) *to++ = *from++;
}

/* ------------------------------------------------------ map registers */

static WK_MAP *newMap(ADAPTER *adapter, ULONG count)
{
    WK_MAP *map = WkPoolAllocate(sizeof(WK_MAP) + (count ? count - 1 : 0) * sizeof(WK_BOUNCE));
    if (!map) return NULL;
    map->Signature = WK_MAP_SIGNATURE;
    map->Adapter = adapter;
    map->Count = count;
    map->Used = 0;
    return map;
}

/* A live map from a different adapter has a different address limit and
 * bounce-buffer lifetime, even when both adapters are WINWDM objects. */
static WK_MAP *mapOf(PVOID base, PDMA_ADAPTER adapter)
{
    WK_MAP *map = base;
    return map && map->Signature == WK_MAP_SIGNATURE && map->Adapter == (ADAPTER *)adapter ? map : NULL;
}

static VOID freeMap(WK_MAP *map)
{
    ULONG i;
    if (!map) return;
    for (i = 0; i < map->Count; ++i)
        if (map->Slots[i].Page) WkContiguousFree(map->Slots[i].Page);
    map->Signature = 0;
    WkPoolFree(map);
}

/* The next bounce page of a set of slots, taken below the limit when first
 * needed; NULL when the slots are used up or no page is below the limit. */
static WK_BOUNCE *takeSlot(ADAPTER *adapter, WK_BOUNCE *slots, ULONG count, ULONG *used)
{
    WK_BOUNCE *slot;
    if (*used >= count) return NULL;
    slot = &slots[*used];
    if (!slot->Page) {
        slot->Page = WkContiguousAllocate(WK_PAGE, adapter->Limit, &slot->Physical);
        if (!slot->Page) return NULL;
    }
    ++*used;
    return slot;
}

/* ---------------------------------------------------------- operations */

static VOID NTAPI putDmaAdapter(PDMA_ADAPTER adapter)
{
    ADAPTER *a = (ADAPTER *)adapter;
    freeMap(a->Kept);
    a->Kept = NULL;
    while (a->Waiting) {
        WK_WAITER *w = a->Waiting;
        a->Waiting = w->Next;
        freeMap(w->Map);
        WkPoolFree(w);
    }
    WkObjectDereference(adapter);
}

static PVOID NTAPI allocateCommonBuffer(PDMA_ADAPTER adapter, ULONG length,
    PPHYSICAL_ADDRESS logical, BOOLEAN cacheEnabled)
{
    ULONG physical = 0;
    PVOID address;
    (void)cacheEnabled;
    address = WkContiguousAllocate(length, ((ADAPTER *)adapter)->Limit, &physical);
    if (logical) {
        logical->QuadPart = 0;
        if (address)
            logical->LowPart = physical;
    }
    return address;
}

static VOID NTAPI freeCommonBuffer(PDMA_ADAPTER adapter, ULONG length,
    PHYSICAL_ADDRESS logical, PVOID address, BOOLEAN cacheEnabled)
{
    (void)adapter; (void)length; (void)logical; (void)cacheEnabled;
    WkContiguousFree(address);
}

/* The channel granted: the execution routine runs at DISPATCH_LEVEL with
 * the map register record reserved when the request was accepted, and its
 * IO_ALLOCATION_ACTION decides what stays held, as on NT. */
static VOID grant(ADAPTER *a, struct _WK_MAP *map, PDEVICE_OBJECT device, PDRIVER_CONTROL execution, PVOID context)
{
    KIRQL previous;
    IO_ALLOCATION_ACTION action;
    a->Busy = TRUE;
    previous = WvKfRaiseIrql(DISPATCH_LEVEL);
    action = execution(device, device ? device->CurrentIrp : NULL, map, context);
    WvKfLowerIrql(previous);
    if (action == KeepObject) {
        a->Kept = map;                         /* held until FreeAdapterChannel */
        return;
    }
    if (action == DeallocateObject)
        freeMap(map);                          /* the registers go with the channel */
    /* DeallocateObjectKeepRegisters: the driver's FreeMapRegisters frees it. */
    a->Busy = FALSE;
}

/* Grant queued allocations, in order, while the channel is free. Called
 * wherever the channel may have come free: after an immediate grant (an
 * execution routine may have queued another request meanwhile) and in
 * FreeAdapterChannel. A request accepted already holds its map register
 * record, so a grant here cannot fail. */
static VOID grantWaiting(ADAPTER *a)
{
    while (!a->Busy && a->Waiting) {
        WK_WAITER *w = a->Waiting;
        a->Waiting = w->Next;
        grant(a, w->Map, w->Device, w->Execution, w->Context);
        WkPoolFree(w);
    }
}

static NTSTATUS NTAPI allocateAdapterChannel(PDMA_ADAPTER adapter, PDEVICE_OBJECT device,
    ULONG mapRegisters, PDRIVER_CONTROL execution, PVOID context)
{
    ADAPTER *a = (ADAPTER *)adapter;
    struct _WK_MAP *map;
    if (mapRegisters > a->MapRegisters || !execution)
        return STATUS_INSUFFICIENT_RESOURCES;
    map = newMap(a, mapRegisters);             /* reserved now: success means a grant will come */
    if (!map)
        return STATUS_INSUFFICIENT_RESOURCES;
    if (a->Busy || a->Waiting) {
        /* Held (an earlier KeepObject, or a grant under way): wait in order. */
        WK_WAITER *w = WkPoolAllocate(sizeof(*w)), **tail;
        if (!w) {
            freeMap(map);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        w->Device = device;
        w->MapRegisters = mapRegisters;
        w->Execution = execution;
        w->Context = context;
        w->Map = map;
        for (tail = &a->Waiting; *tail; tail = &(*tail)->Next) ;
        *tail = w;
        grantWaiting(a);                       /* free and only queued behind others: run them */
        return STATUS_SUCCESS;
    }
    grant(a, map, device, execution, context);
    grantWaiting(a);
    return STATUS_SUCCESS;
}

/* Reads: bounced data copied back into the driver's buffer. Either way
 * the map registers are ready for the next transfer. */
static BOOLEAN NTAPI flushAdapterBuffers(PDMA_ADAPTER adapter, PMDL mdl, PVOID mapRegisterBase,
    PVOID currentVa, ULONG length, BOOLEAN writeToDevice)
{
    WK_MAP *map = mapOf(mapRegisterBase, adapter);
    ULONG i;
    (void)mdl; (void)currentVa; (void)length;
    if (!map) return mapRegisterBase == NULL;
    for (i = 0; i < map->Used; ++i)
        if (!writeToDevice) copyBytes(map->Slots[i].Source, map->Slots[i].Page, map->Slots[i].Length);
    map->Used = 0;
    return TRUE;
}

static VOID NTAPI freeAdapterChannel(PDMA_ADAPTER adapter)
{
    ADAPTER *a = (ADAPTER *)adapter;
    freeMap(a->Kept);
    a->Kept = NULL;
    a->Busy = FALSE;
    grantWaiting(a);
}

static VOID NTAPI freeMapRegisters(PDMA_ADAPTER adapter, PVOID mapRegisterBase, ULONG count)
{
    ADAPTER *a = (ADAPTER *)adapter;
    WK_MAP *map = mapOf(mapRegisterBase, adapter);
    (void)count;
    if (!map) return;
    if (a->Kept == map) a->Kept = NULL;     /* the channel itself stays held until FreeAdapterChannel */
    freeMap(map);
}

/* The run at currentVa: its physical address, and in *length (in and out)
 * the bytes that stay physically consecutive and within reach of the
 * adapter. *above is TRUE when the page at currentVa is beyond the
 * adapter's limit; *length is then clipped to that one page. */
/* Frames a device may be given: locked pages or nonpaged pool, never an
 * MDL whose locking failed (its frames are zero). */
static BOOLEAN usableMdl(PMDL mdl)
{
    if (!mdl || (mdl->MdlFlags & WK_MDL_LOCK_FAILED)) return FALSE;
    return (mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_SOURCE_IS_NONPAGED_POOL)) != 0;
}

static ULONG runAt(ADAPTER *adapter, PMDL mdl, PVOID currentVa, PULONG length, BOOLEAN *above)
{
    PUCHAR start = (PUCHAR)mdl->StartVa + mdl->ByteOffset;
    ULONG position = mdl->ByteOffset + (ULONG)((PUCHAR)currentVa - start);
    ULONG index = position >> 12, inPage = position & WK_PAGE_MASK;
    ULONG frame = (ULONG)mdlFrames(mdl)[index];
    ULONG run = WK_PAGE - inPage, last = frame;
    *above = frame > 0xfffffUL || (frame << 12 | WK_PAGE_MASK) > adapter->Limit;
    if (!*above)
        while (run < *length && (ULONG)mdlFrames(mdl)[index + 1] == last + 1 &&
               last + 1 <= 0xfffffUL && ((last + 1) << 12 | WK_PAGE_MASK) <= adapter->Limit) {
            ++index;
            ++last;
            run += WK_PAGE;
        }
    if (run < *length)
        *length = run;
    return (frame << 12) | inPage;
}

/* The system address of currentVa in the driver's buffer, for copying a
 * bounced page; NULL when the MDL has none (a user buffer never mapped). */
static PUCHAR systemAddress(PMDL mdl, PVOID currentVa)
{
    PUCHAR start = (PUCHAR)mdl->StartVa + mdl->ByteOffset;
    if (!(mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARENT_MAPPED_SYSTEM_VA)) ||
        !mdl->MappedSystemVa)
        return NULL;
    return (PUCHAR)mdl->MappedSystemVa + ((PUCHAR)currentVa - start);
}

/* A bounce page for the bytes at currentVa; its bus address, or ~0 when
 * none can be had. Writes are copied in now, reads at the flush. */
static ULONG bounce(ADAPTER *adapter, WK_BOUNCE *slots, ULONG count, ULONG *used, PMDL mdl,
    PVOID currentVa, ULONG length, BOOLEAN writeToDevice)
{
    PUCHAR source = systemAddress(mdl, currentVa);
    WK_BOUNCE *slot;
    if (!source) {
        WkPlatDebug("WINWDM: DMA above the adapter's limit on a buffer with no system address, refused\r\n");
        return 0xffffffffUL;
    }
    slot = takeSlot(adapter, slots, count, used);
    if (!slot) {
        WkPlatDebug("WINWDM: DMA above the adapter's limit and no bounce page, refused\r\n");
        return 0xffffffffUL;
    }
    slot->Source = source;
    slot->Length = length;
    if (writeToDevice) copyBytes(slot->Page, source, length);
    return slot->Physical;
}

static PHYSICAL_ADDRESS NTAPI mapTransfer(PDMA_ADAPTER adapter, PMDL mdl, PVOID mapRegisterBase,
    PVOID currentVa, PULONG length, BOOLEAN writeToDevice)
{
    ADAPTER *a = (ADAPTER *)adapter;
    PHYSICAL_ADDRESS result;
    BOOLEAN above;
    ULONG address;
    WK_MAP *map = mapOf(mapRegisterBase, adapter);
    result.QuadPart = 0;
    if (mapRegisterBase && !map) {
        *length = 0;
        return result;
    }
    if (!*length)
        return result;
    if (!usableMdl(mdl)) {
        WkPlatDebug("WINWDM: MapTransfer refused: the MDL has no locked pages\r\n");
        *length = 0;
        return result;
    }
    address = runAt(a, mdl, currentVa, length, &above);
    if (above) {
        address = map ? bounce(a, map->Slots, map->Count, &map->Used, mdl, currentVa, *length, writeToDevice)
                      : 0xffffffffUL;
        if (address == 0xffffffffUL) {
            if (!map) WkPlatDebug("WINWDM: DMA above the adapter's limit without map registers, refused\r\n");
            *length = 0;                       /* nothing mapped: the driver sees a failed map */
            return result;
        }
    }
    result.LowPart = address;
    return result;
}

static ULONG NTAPI getDmaAlignment(PDMA_ADAPTER adapter)
{
    (void)adapter;
    return 1;
}

static ULONG NTAPI readDmaCounter(PDMA_ADAPTER adapter)
{
    (void)adapter;
    return 0;
}

/* A scatter/gather list and, behind its elements, the bounce pages it
 * uses: one allocation, which PutScatterGatherList gives back whole. */
typedef struct {
    ULONG Signature;
    ADAPTER *Adapter;
    ULONG Count, Used;
    WK_BOUNCE *Slots;
} WK_LIST_TAIL;

static WK_LIST_TAIL *tailOf(PSCATTER_GATHER_LIST list)
{
    return (WK_LIST_TAIL *)&list->Elements[list->NumberOfElements];
}

static NTSTATUS NTAPI getScatterGatherList(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, PMDL mdl,
    PVOID currentVa, ULONG length, PDRIVER_LIST_CONTROL execution, PVOID context, BOOLEAN writeToDevice)
{
    ADAPTER *a = (ADAPTER *)adapter;
    PSCATTER_GATHER_LIST list;
    WK_LIST_TAIL *tail;
    ULONG count = 0, bounced = 0, left, run, bytes, i;
    PUCHAR at;
    BOOLEAN above;
    KIRQL previous;
    (void)writeToDevice;
    if (!execution)
        return STATUS_INVALID_PARAMETER;
    if (!usableMdl(mdl))
        return STATUS_INVALID_PARAMETER;      /* its pages were never locked */
    /* Count first, so the list is one allocation. */
    for (at = currentVa, left = length; left; at += run, left -= run) {
        run = left;
        (void)runAt(a, mdl, at, &run, &above);
        ++count;
        if (above) ++bounced;
    }
    bytes = (ULONG)(sizeof(SCATTER_GATHER_LIST) + (count ? count - 1 : 0) * sizeof(SCATTER_GATHER_ELEMENT) +
        sizeof(WK_LIST_TAIL) + bounced * sizeof(WK_BOUNCE));
    list = WkPoolAllocate(bytes);
    if (!list)
        return STATUS_INSUFFICIENT_RESOURCES;
    list->NumberOfElements = count;
    tail = tailOf(list);
    tail->Signature = WK_MAP_SIGNATURE;
    tail->Adapter = a;
    tail->Count = bounced;
    tail->Used = 0;
    tail->Slots = (WK_BOUNCE *)(tail + 1);
    for (count = 0, at = currentVa, left = length; left; at += run, left -= run, ++count) {
        ULONG address;
        run = left;
        address = runAt(a, mdl, at, &run, &above);
        if (above) {
            /* A device can write just part of a mapped read buffer. Preserve
             * the other bytes when PutScatterGatherList copies the run back. */
            address = bounce(a, tail->Slots, tail->Count, &tail->Used, mdl, at, run, TRUE);
            if (address == 0xffffffffUL) {
                for (i = 0; i < tail->Count; ++i)
                    if (tail->Slots[i].Page) WkContiguousFree(tail->Slots[i].Page);
                WkPoolFree(list);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
        }
        list->Elements[count].Address.QuadPart = 0;
        list->Elements[count].Address.LowPart = address;
        list->Elements[count].Length = run;
    }
    previous = WvKfRaiseIrql(DISPATCH_LEVEL);
    execution(device, device ? device->CurrentIrp : NULL, list, context);
    WvKfLowerIrql(previous);
    return STATUS_SUCCESS;
}

static VOID NTAPI putScatterGatherList(PDMA_ADAPTER adapter, PSCATTER_GATHER_LIST list, BOOLEAN writeToDevice)
{
    WK_LIST_TAIL *tail = tailOf(list);
    ULONG i;
    (void)adapter;
    if (tail->Signature == WK_MAP_SIGNATURE)
        for (i = 0; i < tail->Used; ++i) {
            if (!writeToDevice) copyBytes(tail->Slots[i].Source, tail->Slots[i].Page, tail->Slots[i].Length);
            WkContiguousFree(tail->Slots[i].Page);
        }
    WkPoolFree(list);
}

/* MSVC 6.0 takes no designated initializer: there, the fields in the order
 * of the Windows 2000 DDK's DMA_OPERATIONS (ntddk.h), the version 1 fields
 * this backend gives; GCC keeps the names (-Wextra warns of the fields a
 * positional list leaves out). Size is each header's own: MinGW-w64's
 * DMA_OPERATIONS carries the later versions' fields too, left NULL here. */
#ifdef _MSC_VER
static DMA_OPERATIONS operations = {
    sizeof(DMA_OPERATIONS),
    putDmaAdapter,
    allocateCommonBuffer,
    freeCommonBuffer,
    allocateAdapterChannel,
    flushAdapterBuffers,
    freeAdapterChannel,
    freeMapRegisters,
    mapTransfer,
    getDmaAlignment,
    readDmaCounter,
    getScatterGatherList,
    putScatterGatherList
};
#else
static DMA_OPERATIONS operations = {
    .Size = sizeof(DMA_OPERATIONS),
    .PutDmaAdapter = putDmaAdapter,
    .AllocateCommonBuffer = allocateCommonBuffer,
    .FreeCommonBuffer = freeCommonBuffer,
    .AllocateAdapterChannel = allocateAdapterChannel,
    .FlushAdapterBuffers = flushAdapterBuffers,
    .FreeAdapterChannel = freeAdapterChannel,
    .FreeMapRegisters = freeMapRegisters,
    .MapTransfer = mapTransfer,
    .GetDmaAlignment = getDmaAlignment,
    .ReadDmaCounter = readDmaCounter,
    .GetScatterGatherList = getScatterGatherList,
    .PutScatterGatherList = putScatterGatherList,
};
#endif

PDMA_ADAPTER NTAPI WvIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description,
    PULONG numberOfMapRegisters)
{
    ADAPTER *adapter;
    ULONG pages;
    (void)pdo;
    if (!description || description->Version > 2)
        return NULL;
    /* System DMA would mean programming the 8237 for the device; the
     * drivers stage 2 is for are bus masters, so it is refused. */
    if (!description->Master) {
        WkPlatDebug("WINWDM: slave DMA not supported\r\n");
        return NULL;
    }
    adapter = WkObjectCreate(sizeof(*adapter), WK_OBJECT_ADAPTER, NULL);
    if (!adapter)
        return NULL;
    adapter->Adapter.Version = 1;
    adapter->Adapter.Size = sizeof(DMA_ADAPTER);
    adapter->Adapter.DmaOperations = &operations;
    adapter->Limit = (description->Dma32BitAddresses || description->Dma64BitAddresses)
        ? 0xffffffffUL : 0x00ffffffUL;
    adapter->Kept = NULL;
    pages = (description->MaximumLength >> 12) + ((description->MaximumLength & WK_PAGE_MASK) != 0) + 1;
    adapter->MapRegisters = pages > WK_MAX_MAP_REGISTERS ? WK_MAX_MAP_REGISTERS : pages;
    if (numberOfMapRegisters)
        *numberOfMapRegisters = adapter->MapRegisters;
    return &adapter->Adapter;
}

/* The obsolete form, for a driver that imports it rather than call through
 * the adapter's operations (the 98 SE DDK's documentation: "exported only to
 * support existing drivers"): the adapter is IoGetDmaAdapter's. */
static NTSTATUS NTAPI ioAllocateAdapterChannel(PVOID adapter, PDEVICE_OBJECT device, ULONG mapRegisters,
    PDRIVER_CONTROL execution, PVOID context)
{
    if (!WkObjectIs(adapter, WK_OBJECT_ADAPTER))
        return STATUS_INVALID_PARAMETER;
    return allocateAdapterChannel(adapter, device, mapRegisters, execution, context);
}

/* The HAL's forms of the same adapter, for a driver built against the
 * 2000 DDK's ntddk.h (design record 0025, section 3.5): HalGetAdapter is
 * IoGetDmaAdapter, the others its operations. An adapter the second stage
 * did not make is refused where the routine can answer and ignored where it
 * cannot. */
static PVOID NTAPI halGetAdapter(PDEVICE_DESCRIPTION description, PULONG numberOfMapRegisters)
{
    return WvIoGetDmaAdapter(NULL, description, numberOfMapRegisters);
}

static BOOLEAN ours(PVOID adapter) { return adapter && WkObjectIs(adapter, WK_OBJECT_ADAPTER); }

static PHYSICAL_ADDRESS NTAPI ioMapTransfer(PVOID adapter, PMDL mdl, PVOID mapRegisterBase,
    PVOID currentVa, PULONG length, BOOLEAN writeToDevice)
{
    PHYSICAL_ADDRESS none;
    if (ours(adapter)) return mapTransfer(adapter, mdl, mapRegisterBase, currentVa, length, writeToDevice);
    none.QuadPart = 0;
    if (length) *length = 0;
    return none;
}

static BOOLEAN NTAPI ioFlushAdapterBuffers(PVOID adapter, PMDL mdl, PVOID mapRegisterBase,
    PVOID currentVa, ULONG length, BOOLEAN writeToDevice)
{
    return ours(adapter) && flushAdapterBuffers(adapter, mdl, mapRegisterBase, currentVa, length, writeToDevice);
}

static VOID NTAPI ioFreeMapRegisters(PVOID adapter, PVOID mapRegisterBase, ULONG count)
{
    if (ours(adapter)) freeMapRegisters(adapter, mapRegisterBase, count);
}

static VOID NTAPI ioFreeAdapterChannel(PVOID adapter)
{
    if (ours(adapter)) freeAdapterChannel(adapter);
}

static PVOID NTAPI halAllocateCommonBuffer(PVOID adapter, ULONG length, PPHYSICAL_ADDRESS logical,
    BOOLEAN cacheEnabled)
{
    if (ours(adapter)) return allocateCommonBuffer(adapter, length, logical, cacheEnabled);
    if (logical) logical->QuadPart = 0;
    return NULL;
}

static VOID NTAPI halFreeCommonBuffer(PVOID adapter, ULONG length, PHYSICAL_ADDRESS logical,
    PVOID address, BOOLEAN cacheEnabled)
{
    if (ours(adapter)) freeCommonBuffer(adapter, length, logical, address, cacheEnabled);
}

static ULONG NTAPI halReadDmaCounter(PVOID adapter)
{
    return ours(adapter) ? readDmaCounter(adapter) : 0;
}

/* The VMM exports both DMA interfaces over the same adapter. */
static PVOID NTAPI dmaGetLegacyAdapter(PDMA_ADAPTER adapter)
{
    return adapter;
}

const WK_EXPORT WkDmaExports[] = {
    { "HalGetAdapter", (PVOID)halGetAdapter },
    { "IoMapTransfer", (PVOID)ioMapTransfer },
    { "IoFlushAdapterBuffers", (PVOID)ioFlushAdapterBuffers },
    { "IoFreeMapRegisters", (PVOID)ioFreeMapRegisters },
    { "IoFreeAdapterChannel", (PVOID)ioFreeAdapterChannel },
    { "HalAllocateCommonBuffer", (PVOID)halAllocateCommonBuffer },
    { "HalFreeCommonBuffer", (PVOID)halFreeCommonBuffer },
    { "HalReadDmaCounter", (PVOID)halReadDmaCounter },
    { "IoAllocateAdapterChannel", (PVOID)ioAllocateAdapterChannel },
    { "IoGetDmaAdapter", (PVOID)WvIoGetDmaAdapter },
    { "WkDmaGetLegacyAdapter", (PVOID)dmaGetLegacyAdapter },
    { NULL, NULL }
};
