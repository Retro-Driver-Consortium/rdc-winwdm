/* Stage 2 of the VMM backend: the DMA adapter (design record 0004,
 * section 3.7).
 *
 * Map registers are the identity wherever the buffer is within the
 * adapter's reach: a hosted driver's buffers are locked by the time it maps
 * them, so a bus address is the physical address. A page above the
 * adapter's limit (a 24-bit master given a buffer above 16 MB) is bounced,
 * as NT's HAL does: each map register can hold one bounce page, taken
 * below the limit the first time it is needed and given back with the map
 * registers. Slave DMA uses a channel claimed through VDMAD.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_crashdma.h"
#include "vxd_vdmad.h"

#define WK_PAGE 4096UL
#define WK_PAGE_MASK (WK_PAGE - 1)
#define WK_MAX_MAP_REGISTERS 256UL
#define WK_MAP_SIGNATURE 0x70614d57UL          /* "WMap" */

typedef struct _ADAPTER {
    DMA_ADAPTER Adapter;                       /* first: drivers see this */
    ULONG Limit;                               /* highest usable physical byte */
    ULONG MapRegisters;
    struct _WK_MAP *Kept;                      /* KeepObject's registers, for FreeAdapterChannel */
    struct _ADAPTER *Next;
    struct _WK_COMMON *Common;
    struct _WK_MAP *Maps;
    WK_SLAVE_DMA Slave;
    PDEVICE_OBJECT Pdo;
    PVOID CrashMemory;
    ULONG CrashPhysical, CrashCount;
    BOOLEAN Retired, Granting, PacketDma;
    BOOLEAN Claiming, ClaimCancelled, PutPending;
    ULONG ReleaseHandle;
    struct _ADAPTER *ReleaseNext;
    BOOLEAN Busy;                              /* the channel is held (KeepObject) */
    struct _WK_WAITER *Waiting;                /* allocations queued while it is held */
} ADAPTER;

/* An AllocateAdapterChannel made while the channel is held: granted, in
 * order, when FreeAdapterChannel gives the channel back (NT queues them on
 * the adapter the same way). */
typedef struct _WK_WAITER {
    struct _WK_WAITER *Next;
    PDEVICE_OBJECT Device;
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
    PMDL Mdl;
    PVOID Va;
    ULONG Length;
    BOOLEAN Write;
} WK_BOUNCE;

/* A MapRegisterBase: the map registers one AllocateAdapterChannel gave. */
typedef struct _WK_MAP {
    ULONG Signature;
    ADAPTER *Adapter;
    ULONG Count, Used;
    struct _WK_MAP *Next;
    PVOID Region;
    ULONG RegionBytes;
    PMDL ActiveMdl;
    PVOID ActiveVa;
    ULONG ActiveLength;
    BOOLEAN ActiveWrite, Busy;
    WK_BOUNCE Slots[1];
} WK_MAP;

typedef struct _WK_COMMON {
    struct _WK_COMMON *Next;
    PVOID Address;
    ULONG Length, Physical;
    BOOLEAN CacheEnabled;
} WK_COMMON;

static ADAPTER *adapters;
static WK_MAP crashMap;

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
    ULONG token;
    if (!map) return NULL;
    map->Signature = WK_MAP_SIGNATURE;
    map->Adapter = adapter;
    map->Count = count;
    token = WkPlatDisable();
    map->Next = adapter->Maps;
    adapter->Maps = map;
    WkPlatRestore(token);
    return map;
}

/* A live map from a different adapter has a different address limit and
 * bounce-buffer lifetime, even when both adapters are WINWDM objects. */
static WK_MAP *mapOf(PVOID base, PDMA_ADAPTER adapter)
{
    WK_MAP *map;
    if (!base) return NULL;
    if (WkDmaCrashed())
        return base == &crashMap && crashMap.Adapter == (ADAPTER *)adapter ? &crashMap : NULL;
    for (map = ((ADAPTER *)adapter)->Maps; map; map = map->Next)
        if (map == base) return map;
    return NULL;
}

/* Called under the mask, before any VMM memory services run. */
static VOID unlinkMap(WK_MAP *map)
{
    WK_MAP **link;
    for (link = &map->Adapter->Maps; *link != map; link = &(*link)->Next) ;
    *link = map->Next;
}

static VOID releaseMap(WK_MAP *map)
{
    ULONG i;
    for (i = 0; i < map->Count; ++i)
        if (map->Slots[i].Page) WkDmaReturnPage(map->Slots[i].Page);
    if (map->Region) WkDmaReturnRun(map->Region, map->Count);
    map->Signature = 0;
    WkPoolFree(map);
}

static VOID freeMap(WK_MAP *map)
{
    ULONG token;
    if (!map) return;
    token = WkPlatDisable();
    unlinkMap(map);
    WkPlatRestore(token);
    releaseMap(map);
}

/* The next bounce page of a set of slots, taken below the limit when first
 * needed; NULL when the slots are used up or no page is below the limit. */
static WK_BOUNCE *takeSlot(ADAPTER *adapter, WK_BOUNCE *slots, ULONG count, ULONG *used)
{
    WK_BOUNCE *slot;
    if (*used >= count) return NULL;
    slot = &slots[*used];
    if (!slot->Page) {
        slot->Page = WkDmaReserveRun(1, 0, &slot->Physical);
        if (!slot->Page)
            slot->Page = WkContiguousAllocate(WK_PAGE, adapter->Limit, &slot->Physical);
        if (!slot->Page) return NULL;
    }
    ++*used;
    return slot;
}

/* ---------------------------------------------------------- operations */

/* Takes the interrupt token from the caller and restores it before cleanup. */
static VOID putDmaAdapterLocked(ADAPTER *a, ULONG token)
{
    WK_MAP *maps, *map;
    WK_COMMON *buffers;
    WK_WAITER *waiters;
    ULONG handle;
    if (WkDmaCrashed() || a->Granting) {
        WkPlatRestore(token);
        return;
    }
    for (map = a->Maps; map; map = map->Next)
        if (map->Busy) {
            WkPlatRestore(token);
            return;
        }
    if (a->Claiming) {
        a->PutPending = TRUE;
        WkPlatRestore(token);
        return;
    }
    handle = WkSlaveDmaDetach(&a->Slave);
    maps = a->Maps;
    buffers = a->Common;
    waiters = a->Waiting;
    a->Maps = NULL;
    a->Common = NULL;
    a->Waiting = NULL;
    {
        ADAPTER **link;
        for (link = &adapters; *link != a; link = &(*link)->Next) ;
        *link = a->Next;
    }
    WkPlatRestore(token);
    if (handle) WkPlatDmaRelease(handle);
    while (waiters) {
        WK_WAITER *next = waiters->Next;
        WkPoolFree(waiters);
        waiters = next;
    }
    while (maps) {
        map = maps;
        maps = maps->Next;
        releaseMap(map);
    }
    while (buffers) {
        WK_COMMON *common = buffers;
        buffers = common->Next;
        WkContiguousFree(common->Address);
        WkPoolFree(common);
    }
    WkObjectDereference(a);
}

static VOID NTAPI putDmaAdapter(PDMA_ADAPTER adapter)
{
    putDmaAdapterLocked((ADAPTER *)adapter, WkPlatDisable());
}

static PVOID NTAPI allocateCommonBuffer(PDMA_ADAPTER adapter, ULONG length,
    PPHYSICAL_ADDRESS logical, BOOLEAN cacheEnabled)
{
    ADAPTER *a = (ADAPTER *)adapter;
    WK_COMMON *common;
    ULONG token;
    if (logical) logical->QuadPart = 0;
    if (!length || !logical || WkDmaCrashed() || a->Retired ||
        (a->Slave.Boundary && length > a->Slave.Boundary))
        return NULL;
    common = WkPoolAllocate(sizeof(*common));
    if (!common) return NULL;
    /* The XP SP3 PC HAL uses cached common memory on coherent x86 buses,
     * regardless of CacheEnabled (HalAllocateCommonBuffer at 0x8001290c).
     * Keep a single mapping and the allocation's original release tuple. */
    common->Address = WkContiguousAllocateBoundary(length, a->Limit, a->Slave.Boundary, &common->Physical);
    if (!common->Address) {
        WkPoolFree(common);
        return NULL;
    }
    common->Length = length;
    common->CacheEnabled = cacheEnabled;
    token = WkPlatDisable();
    common->Next = a->Common;
    a->Common = common;
    WkPlatRestore(token);
    logical->LowPart = common->Physical;
    return common->Address;
}

static VOID NTAPI freeCommonBuffer(PDMA_ADAPTER adapter, ULONG length,
    PHYSICAL_ADDRESS logical, PVOID address, BOOLEAN cacheEnabled)
{
    ADAPTER *a = (ADAPTER *)adapter;
    WK_COMMON *common = NULL, **link;
    ULONG token = WkPlatDisable();
    if (!WkDmaCrashed())
        for (link = &a->Common; (common = *link) != NULL; link = &common->Next)
            if (common->Address == address) {
                *link = common->Next;
                break;
            }
    WkPlatRestore(token);
    if (common) {
        if (common->Length != length || logical.HighPart || common->Physical != logical.LowPart ||
            common->CacheEnabled != cacheEnabled)
            WkPlatDebug("WINWDM: FreeCommonBuffer release parameters differ from allocation\r\n");
        WkContiguousFree(address);
        WkPoolFree(common);
    }
}

/* The channel granted: the execution routine runs at DISPATCH_LEVEL with
 * the map register record reserved when the request was accepted, and its
 * IO_ALLOCATION_ACTION decides what stays held, as on NT. */
static VOID grant(ADAPTER *a, struct _WK_MAP *map, PDEVICE_OBJECT device, PDRIVER_CONTROL execution, PVOID context)
{
    KIRQL previous;
    IO_ALLOCATION_ACTION action;
    a->Busy = TRUE;
    a->Granting = TRUE;
    a->Kept = map;
    previous = WvKfRaiseIrql(DISPATCH_LEVEL);
    action = execution(device, device ? device->CurrentIrp : NULL, map, context);
    WvKfLowerIrql(previous);
    a->Granting = FALSE;
    if (action == KeepObject && !a->Retired) return;
    a->Kept = NULL;
    if (map->ActiveMdl && a->Slave.Handle) {
        ULONG i;
        WkSlaveDmaStop(&a->Slave);
        if (map->Used)
            for (i = 0; i < map->ActiveLength; i += WK_PAGE)
                WkDmaSetPageActive((PUCHAR)map->Region + i, FALSE);
        map->ActiveMdl = NULL;
        map->Used = 0;
    }
    if (action != DeallocateObjectKeepRegisters || a->Retired)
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
    while (!a->Busy && a->Waiting && !a->Retired && !WkDmaCrashed() &&
           (!a->Slave.Boundary || a->Slave.Handle)) {
        WK_WAITER *w = a->Waiting;
        a->Waiting = w->Next;
        grant(a, w->Map, w->Device, w->Execution, w->Context);
        WkPoolFree(w);
    }
}

/* A stop or put that comes while VDMAD is working invalidates this claim. */
static BOOLEAN reclaimSlaveDma(ADAPTER *a)
{
    ULONG handle, token = WkPlatDisable();
    BOOLEAN accepted;
    if (a->Claiming || a->ReleaseHandle || a->Retired || WkDmaCrashed()) {
        WkPlatRestore(token);
        return FALSE;
    }
    if (a->Slave.Handle) {
        WkPlatRestore(token);
        return TRUE;
    }
    a->Claiming = TRUE;
    a->ClaimCancelled = FALSE;
    WkPlatRestore(token);

    handle = WkPlatDmaClaim(a->Pdo, a->Slave.Channel);
    token = WkPlatDisable();
    accepted = handle && !a->ClaimCancelled && !a->PutPending &&
        !a->Retired && !WkDmaCrashed();
    if (accepted) {
        a->Slave.Handle = handle;
    } else if (handle) {
        WkPlatRestore(token);
        WkPlatDmaDiscardClaim(handle);
        token = WkPlatDisable();
    }
    a->Claiming = FALSE;
    if (a->PutPending) {
        a->PutPending = FALSE;
        putDmaAdapterLocked(a, token);
    } else {
        WkPlatRestore(token);
    }
    return accepted;
}

static NTSTATUS allocateChannel(PDMA_ADAPTER adapter, PDEVICE_OBJECT device,
    ULONG mapRegisters, PDRIVER_CONTROL execution, PVOID context)
{
    ADAPTER *a = (ADAPTER *)adapter;
    struct _WK_MAP *map;
    if (mapRegisters > a->MapRegisters || !execution || a->Retired || WkDmaCrashed())
        return STATUS_INSUFFICIENT_RESOURCES;
    if (a->Slave.Boundary && !reclaimSlaveDma(a)) {
        WkPlatDebug("WINWDM: slave DMA channel unavailable after stop\r\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    map = newMap(a, mapRegisters);             /* reserved now: success means a grant will come */
    if (!map)
        return STATUS_INSUFFICIENT_RESOURCES;
    if (a->PacketDma && mapRegisters) {
        ULONG physical;
        map->RegionBytes = mapRegisters * WK_PAGE;
        map->Region = WkDmaReserveRun(mapRegisters, a->Slave.Boundary, &physical);
        if (!map->Region)
            map->Region = WkContiguousAllocateBoundary(map->RegionBytes, a->Limit, a->Slave.Boundary, &physical);
        if (!map->Region) {
            freeMap(map);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        map->Slots[0].Physical = physical;
    }
    if (a->Busy || a->Waiting) {
        /* Held (an earlier KeepObject, or a grant under way): wait in order. */
        WK_WAITER *w = WkPoolAllocate(sizeof(*w)), **tail;
        if (!w) {
            freeMap(map);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        w->Device = device;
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

static NTSTATUS NTAPI allocateAdapterChannel(PDMA_ADAPTER adapter, PDEVICE_OBJECT device,
    ULONG count, PDRIVER_CONTROL execution, PVOID context)
{
    KIRQL previous = WvKfRaiseIrql(DISPATCH_LEVEL);
    NTSTATUS status = allocateChannel(adapter, device, count, execution, context);
    WvKfLowerIrql(previous);
    return status;
}

/* Reads: bounced data copied back into the driver's buffer. Either way
 * the map registers are ready for the next transfer. */
static BOOLEAN NTAPI flushAdapterBuffers(PDMA_ADAPTER adapter, PMDL mdl, PVOID mapRegisterBase,
    PVOID currentVa, ULONG length, BOOLEAN writeToDevice)
{
    ADAPTER *a = (ADAPTER *)adapter;
    ULONG token = WkPlatDisable();
    WK_MAP *map = mapOf(mapRegisterBase, adapter);
    ULONG i, residual = 0;
    BOOLEAN ok = FALSE;
    if (a->Retired || (a->Slave.Boundary && !a->Slave.Handle) || (map && map->Busy) ||
        (WkDmaCrashed() && map != &crashMap)) goto done;
    if (!map) {
        ok = !mapRegisterBase && !a->Slave.Handle;
        goto done;
    }
    if ((a->PacketDma && map->Region) || a->Slave.Handle || map == &crashMap) {
        ULONG bytes;
        if (map->ActiveMdl != mdl || map->ActiveVa != currentVa ||
            map->ActiveWrite != writeToDevice || !map->ActiveMdl)
            goto done;
        if (a->Slave.Handle) residual = WkSlaveDmaStop(&a->Slave);
        bytes = residual < map->ActiveLength ? map->ActiveLength - residual : 0;
        if (bytes > length) bytes = length;
        if (map->Used) {
            if (!writeToDevice) copyBytes(map->Slots[0].Source, map->Region, bytes);
            if (map != &crashMap)
                for (i = 0; i < map->ActiveLength; i += WK_PAGE)
                    WkDmaSetPageActive((PUCHAR)map->Region + i, FALSE);
        }
        map->ActiveMdl = NULL;
        map->Used = 0;
    } else {
        ULONG remaining = 0;
        /* XP DDK kmarch.chm kdma_9cxe: a flush starts at the transfer's
         * initial CurrentVa. Other outstanding chunks keep their pages. */
        for (i = 0; i < map->Used; ++i) {
            WK_BOUNCE *slot = &map->Slots[i];
            ULONG_PTR offset = (ULONG_PTR)slot->Va - (ULONG_PTR)currentVa;
            if (offset < length && (slot->Mdl != mdl || slot->Write != writeToDevice))
                goto done;
        }
        for (i = 0; i < map->Used; ++i) {
            WK_BOUNCE *slot = &map->Slots[i];
            ULONG_PTR offset = (ULONG_PTR)slot->Va - (ULONG_PTR)currentVa;
            if (offset < length) {
                ULONG bytes = length - (ULONG)offset;
                if (bytes > slot->Length) bytes = slot->Length;
                if (!writeToDevice) copyBytes(slot->Source, slot->Page, bytes);
                WkDmaSetPageActive(slot->Page, FALSE);
            } else {
                /* Keep live slots in mapping order and retain finished
                 * pages at the tail for reuse by MapTransfer. */
                if (remaining != i) {
                    WK_BOUNCE finished = map->Slots[remaining];
                    map->Slots[remaining] = *slot;
                    *slot = finished;
                }
                ++remaining;
            }
        }
        map->Used = remaining;
    }
    ok = TRUE;
done:
    WkPlatRestore(token);
    return ok;
}

static VOID NTAPI freeAdapterChannel(PDMA_ADAPTER adapter)
{
    ADAPTER *a = (ADAPTER *)adapter;
    KIRQL previous;
    ULONG token;
    WK_MAP *map;
    if (WkDmaCrashed()) return;
    previous = WvKfRaiseIrql(DISPATCH_LEVEL);
    token = WkPlatDisable();
    map = a->Kept;
    if (a->Granting || (map && map->Busy)) {
        WkPlatRestore(token);
        WvKfLowerIrql(previous);
        return;
    }
    if (a->Slave.Handle && a->Busy) WkSlaveDmaStop(&a->Slave);
    if (map) unlinkMap(map);
    a->Kept = NULL;
    a->Busy = FALSE;
    WkPlatRestore(token);
    if (map) releaseMap(map);
    grantWaiting(a);
    WvKfLowerIrql(previous);
}

static VOID NTAPI freeMapRegisters(PDMA_ADAPTER adapter, PVOID mapRegisterBase, ULONG count)
{
    ADAPTER *a = (ADAPTER *)adapter;
    ULONG token = WkPlatDisable();
    WK_MAP *map = mapOf(mapRegisterBase, adapter);
    if (map && map != &crashMap && !map->Busy && !(a->Granting && a->Kept == map)) {
        if (a->Kept == map) {
            if (a->Slave.Handle) WkSlaveDmaStop(&a->Slave);
            a->Kept = NULL;
        }
        unlinkMap(map);
    } else map = NULL;
    WkPlatRestore(token);
    if (map) {
        if (map->Count != count)
            WkPlatDebug("WINWDM: FreeMapRegisters count differs from allocation\r\n");
        releaseMap(map);
    }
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
    ULONG end = mdl->ByteOffset + mdl->ByteCount, pages = (end + WK_PAGE_MASK) >> 12;
    ULONG index = position >> 12, inPage = position & WK_PAGE_MASK;
    ULONG frame, run, last;
    /* Record 0120, section 3.2: a currentVa outside the MDL maps nothing,
     * and no frame past the MDL's last page is read. */
    *above = FALSE;
    if (position < mdl->ByteOffset || position >= end) {
        *length = 0;
        return 0;
    }
    frame = (ULONG)mdlFrames(mdl)[index];
    run = WK_PAGE - inPage;
    last = frame;
    *above = frame > 0xfffffUL || (frame << 12 | WK_PAGE_MASK) > adapter->Limit;
    if (!*above)
        while (run < *length && index + 1 < pages && (ULONG)mdlFrames(mdl)[index + 1] == last + 1 &&
               last + 1 <= 0xfffffUL && ((last + 1) << 12 | WK_PAGE_MASK) <= adapter->Limit) {
            ++index;
            ++last;
            run += WK_PAGE;
        }
    if (run > end - position) run = end - position;   /* never past the MDL's last byte */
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
static PUCHAR bounceAddress(PMDL mdl, PVOID currentVa)
{
    PUCHAR source = systemAddress(mdl, currentVa);
    if (!source && !WkDmaCrashed() && WkMapLockedMdl(mdl))
        source = systemAddress(mdl, currentVa);
    return source;
}

static ULONG bounce(ADAPTER *adapter, WK_BOUNCE *slots, ULONG count, ULONG *used, PMDL mdl,
    PVOID currentVa, ULONG length, BOOLEAN writeToDevice)
{
    PUCHAR source = bounceAddress(mdl, currentVa);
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
    slot->Mdl = mdl;
    slot->Va = currentVa;
    slot->Length = length;
    slot->Write = writeToDevice;
    WkDmaSetPageActive(slot->Page, TRUE);
    /* The device can write only part of a bounced read. */
    copyBytes(slot->Page, source, length);
    return slot->Physical;
}

/* Validate the MDL range before reading any PFN, including an overlong
 * request at the final byte of an MDL. */
static BOOLEAN clipMdl(PMDL mdl, PVOID va, PULONG length)
{
    ULONG_PTR offset;
    if (!usableMdl(mdl)) return FALSE;
    offset = (ULONG_PTR)va - ((ULONG_PTR)mdl->StartVa + mdl->ByteOffset);
    if (offset >= mdl->ByteCount) return FALSE;
    if (*length > mdl->ByteCount - (ULONG)offset) *length = mdl->ByteCount - (ULONG)offset;
    return TRUE;
}

static PHYSICAL_ADDRESS NTAPI mapTransfer(PDMA_ADAPTER adapter, PMDL mdl, PVOID mapRegisterBase,
    PVOID currentVa, PULONG length, BOOLEAN writeToDevice)
{
    ADAPTER *a = (ADAPTER *)adapter;
    PHYSICAL_ADDRESS result;
    BOOLEAN above, wholePacket;
    ULONG address, run, token;
    WK_MAP *map;
    PUCHAR source;
    result.QuadPart = 0;
    if (!length || !*length) return result;
    token = WkPlatDisable();
    map = mapOf(mapRegisterBase, adapter);
    if (a->Retired || (a->Slave.Boundary && !a->Slave.Handle) ||
        (map && map->Busy) || (mapRegisterBase && !map) ||
        (WkDmaCrashed() && map != &crashMap)) goto refused;
    if (!clipMdl(mdl, currentVa, length)) {
        WkPlatDebug("WINWDM: MapTransfer refused: invalid or unlocked MDL range\r\n");
        goto refused;
    }
    run = *length;
    address = runAt(a, mdl, currentVa, &run, &above);
    wholePacket = a->PacketDma && !a->Slave.Boundary && map && map != &crashMap && map->Region;
    if ((a->PacketDma && map && map->Region) || a->Slave.Handle || map == &crashMap) {
        if (!map || (a->Slave.Handle && !WkDmaCrashed() && a->Kept != map) || map->ActiveMdl)
            goto refused;
        source = systemAddress(mdl, currentVa);
        if (a->Slave.Handle && !above) run = WkSlaveDmaClip(&a->Slave, address, run);
        if (map == &crashMap || above || run < *length) {
            ULONG bounced = *length;
            ULONG physical = map == &crashMap ? a->CrashPhysical : map->Slots[0].Physical;
            if (bounced > map->RegionBytes) bounced = map->RegionBytes;
            if (a->Slave.Handle) bounced = WkSlaveDmaClip(&a->Slave, physical, bounced);
            if (wholePacket && bounced < *length) goto refused;
            if (bounced && !source && map != &crashMap) {
                map->Busy = TRUE;
                WkPlatRestore(token);
                source = bounceAddress(mdl, currentVa);
                token = WkPlatDisable();
                map->Busy = FALSE;
                if (a->Retired || WkDmaCrashed() ||
                    (a->Slave.Boundary && (!a->Slave.Handle || a->Kept != map)))
                    goto refused;
            }
            if (bounced && source && (map == &crashMap || above || bounced > run)) {
                ULONG i;
                if (a->Slave.AutoInitialize && map != &crashMap) goto refused;
                run = bounced;
                address = physical;
                copyBytes(map->Region, source, run);
                map->Slots[0].Source = source;
                map->Used = 1;
                if (map != &crashMap)
                    for (i = 0; i < run; i += WK_PAGE)
                        WkDmaSetPageActive((PUCHAR)map->Region + i, TRUE);
                source = map->Region;
                above = FALSE;
            }
        }
        if (!run || above || (wholePacket && run != *length) ||
            (map == &crashMap && !map->Used)) goto refused;
        if (a->Slave.Handle)
            WkSlaveDmaStart(&a->Slave, source ? source : currentVa, address, run, writeToDevice);
        map->ActiveMdl = mdl;
        map->ActiveVa = currentVa;
        map->ActiveLength = run;
        map->ActiveWrite = writeToDevice;
    } else if (above) {
        address = 0xffffffffUL;
        if (map) {
            ULONG used = map->Used;
            map->Busy = TRUE;
            WkPlatRestore(token);
            address = bounce(a, map->Slots, map->Count, &map->Used, mdl, currentVa, run, writeToDevice);
            token = WkPlatDisable();
            map->Busy = FALSE;
            if (a->Retired || WkDmaCrashed()) {
                if (map->Used != used) {
                    map->Used = used;
                    WkDmaSetPageActive(map->Slots[used].Page, FALSE);
                }
                goto refused;
            }
        }
        if (address == 0xffffffffUL) {
            if (!map) WkPlatDebug("WINWDM: DMA above the adapter's limit without map registers, refused\r\n");
            goto refused;
        }
    }
    *length = run;
    result.LowPart = address;
    WkPlatRestore(token);
    return result;
refused:
    *length = 0;
    WkPlatRestore(token);
    return result;
}

static ULONG NTAPI getDmaAlignment(PDMA_ADAPTER adapter)
{
    ADAPTER *a = (ADAPTER *)adapter;
    return a->Slave.Boundary ? a->Slave.Width : 1;
}

/* DMA_OPERATIONS.ReadDmaCounter is defined only for subordinate adapters
 * (Windows 2000 DDK): a slave adapter reads its channel's count through
 * VDMAD's Get_Phys_Count on the channel Virtualize_Channel claimed; a bus
 * master has no 8237 count. */
static ULONG NTAPI readDmaCounter(PDMA_ADAPTER adapter)
{
    ADAPTER *a = (ADAPTER *)adapter;
    return a->Slave.Handle ? WkSlaveDmaCount(&a->Slave) : 0;
}

/* A scatter/gather list and, behind its elements, the bounce pages it
 * uses (design record 0120, section 3.4). A list GetScatterGatherList
 * allocates is one allocation, which PutScatterGatherList gives back whole;
 * a list BuildScatterGatherList forms in the caller's buffer keeps its tail
 * there, and the put gives back only its bounce pages. */
#define WK_LIST_ALLOCATED 0x4c41574bUL         /* "KWAL" */
#define WK_LIST_BUILT 0x4c42574bUL             /* "KWBL" */

#ifndef FIELD_OFFSET
#define FIELD_OFFSET(type, field) ((ULONG)(ULONG_PTR)&(((type *)0)->field))
#endif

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

/* Record 0120, section 3.2: length bytes from va, which lies in the first
 * MDL, on along the chain. Each MDL gives only the frames of its own byte
 * count; a run continues across a page or an MDL boundary while the next
 * frame follows the last one, and a page beyond the adapter's limit is an
 * element of its own, bounced. With no list it counts the elements and the
 * bounced pages; with one it fills both, the same walk, so the counts agree. */
static NTSTATUS walkChain(ADAPTER *a, PMDL mdl, PVOID va, ULONG length, PSCATTER_GATHER_LIST list,
    WK_LIST_TAIL *tail, PULONG elements, PULONG bounced, PULONG pages)
{
    ULONG count = 0, high = 0, touched = 0, offset;
    ULONGLONG lastEnd = 0;
    BOOLEAN canMerge = FALSE, first = TRUE;
    PUCHAR start;
    while (length) {
        if (!mdl) return STATUS_BUFFER_TOO_SMALL;   /* question 943: a short chain */
        if (!usableMdl(mdl)) return STATUS_INVALID_PARAMETER;
        start = (PUCHAR)mdl->StartVa + mdl->ByteOffset;
        if (first) {
            if ((PUCHAR)va < start || (ULONG)((PUCHAR)va - start) > mdl->ByteCount)
                return STATUS_INVALID_PARAMETER;
            offset = (ULONG)((PUCHAR)va - start);
            first = FALSE;
        } else
            offset = 0;
        while (offset < mdl->ByteCount && length) {
            ULONG position = mdl->ByteOffset + offset, inPage = position & WK_PAGE_MASK;
            ULONG frame = (ULONG)mdlFrames(mdl)[position >> 12];
            ULONG chunk = WK_PAGE - inPage;
            ULONGLONG physical = ((ULONGLONG)frame << 12) | inPage;
            BOOLEAN above = frame > 0xfffffUL || ((frame << 12) | WK_PAGE_MASK) > a->Limit;
            if (chunk > mdl->ByteCount - offset) chunk = mdl->ByteCount - offset;
            if (chunk > length) chunk = length;
            ++touched;
            if (above) {
                if (list) {
                    /* A device can write just part of a mapped read buffer:
                     * the whole run is copied in, so the put's copy back
                     * keeps the other bytes. */
                    ULONG address = bounce(a, tail->Slots, tail->Count, &tail->Used, mdl,
                        start + offset, chunk, TRUE);
                    if (address == 0xffffffffUL) return STATUS_INSUFFICIENT_RESOURCES;
                    list->Elements[count].Address.QuadPart = 0;
                    list->Elements[count].Address.LowPart = address;
                    list->Elements[count].Length = chunk;
                    list->Elements[count].Reserved = 0;
                }
                ++count;
                ++high;
                canMerge = FALSE;
            } else if (canMerge && lastEnd == physical) {
                if (list) list->Elements[count - 1].Length += chunk;
                lastEnd += chunk;
            } else {
                if (list) {
                    list->Elements[count].Address.QuadPart = 0;
                    list->Elements[count].Address.LowPart = (ULONG)physical;
                    list->Elements[count].Length = chunk;
                    list->Elements[count].Reserved = 0;
                }
                ++count;
                lastEnd = physical + chunk;
                canMerge = TRUE;
            }
            offset += chunk;
            length -= chunk;
        }
        mdl = mdl->Next;
    }
    if (list) list->NumberOfElements = count;
    if (elements) *elements = count;
    if (bounced) *bounced = high;
    if (pages) *pages = touched;
    return STATUS_SUCCESS;
}

/* The bytes of a list with its tail, in 64 bits so neither the element
 * count nor the bounce slots can wrap; FALSE past 0xFFFFFFFF bytes. */
static BOOLEAN listBytes(ULONGLONG elements, ULONGLONG bounced, PULONG size)
{
    ULONGLONG bytes = (ULONGLONG)FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) +
        elements * sizeof(SCATTER_GATHER_ELEMENT) + sizeof(WK_LIST_TAIL) + bounced * sizeof(WK_BOUNCE);
    if (bytes > (ULONGLONG)0xffffffffUL) return FALSE;
    *size = (ULONG)bytes;
    return TRUE;
}

/* Record 0120, section 3.4: with an MDL the walk's own counts; with none,
 * the virtual range's worst case, one element per page and, below a 4 GB
 * limit, one bounce slot per page. */
static NTSTATUS NTAPI calculateScatterGatherList(PDMA_ADAPTER adapter, PMDL mdl, PVOID va, ULONG length,
    PULONG size, PULONG registers)
{
    ADAPTER *a = (ADAPTER *)adapter;
    ULONGLONG pages = (((ULONGLONG)((ULONG_PTR)va & WK_PAGE_MASK)) + length + WK_PAGE_MASK) >> 12;
    ULONG elements, bounced, bytes, touched = 0;
    NTSTATUS status;
    if (!size) return STATUS_INVALID_PARAMETER;
    if (mdl) {
        status = walkChain(a, mdl, va, length, NULL, NULL, &elements, &bounced, &touched);
        if (!NT_SUCCESS(status)) return status;
        if (!listBytes(elements, bounced, &bytes)) return STATUS_INSUFFICIENT_RESOURCES;
    } else if (!listBytes(pages, a->Limit < 0xffffffffUL ? pages : 0, &bytes))
        return STATUS_INSUFFICIENT_RESOURCES;
    *size = bytes;
    /* The map registers a transfer needs, one per page: with an MDL chain
     * the pages of each MDL the walk touched, so several MDLs in one page
     * count apiece; with none the range's span. */
    if (registers)
        *registers = mdl ? touched : pages > (ULONGLONG)0xffffffffUL ? 0xffffffffUL : (ULONG)pages;
    return STATUS_SUCCESS;
}

/* Forms the list and its tail at list (bytes long), marked with signature;
 * on failure gives back the bounce pages it took. */
static NTSTATUS formList(ADAPTER *a, PMDL mdl, PVOID va, ULONG length, PSCATTER_GATHER_LIST list,
    ULONG elements, ULONG bounced, ULONG signature)
{
    WK_LIST_TAIL *tail;
    NTSTATUS status;
    ULONG i;
    list->NumberOfElements = elements;
    list->Reserved = 0;
    tail = tailOf(list);
    tail->Signature = 0;
    tail->Adapter = a;
    tail->Count = bounced;
    tail->Used = 0;
    tail->Slots = (WK_BOUNCE *)(tail + 1);
    for (i = 0; i < bounced; ++i) tail->Slots[i].Page = NULL;   /* takeSlot allocates only an empty slot */
    status = walkChain(a, mdl, va, length, list, tail, NULL, NULL, NULL);
    if (!NT_SUCCESS(status) || list->NumberOfElements != elements) {
        for (i = 0; i < tail->Count; ++i)
            if (tail->Slots[i].Page) WkDmaReturnPage(tail->Slots[i].Page);
        return NT_SUCCESS(status) ? STATUS_INSUFFICIENT_RESOURCES : status;
    }
    tail->Signature = signature;
    return STATUS_SUCCESS;
}

static VOID deliver(PDEVICE_OBJECT device, PSCATTER_GATHER_LIST list, PDRIVER_LIST_CONTROL execution, PVOID context)
{
    KIRQL previous = WvKfRaiseIrql(DISPATCH_LEVEL);
    execution(device, device ? device->CurrentIrp : NULL, list, context);
    WvKfLowerIrql(previous);
}

static NTSTATUS NTAPI getScatterGatherList(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, PMDL mdl,
    PVOID currentVa, ULONG length, PDRIVER_LIST_CONTROL execution, PVOID context, BOOLEAN writeToDevice)
{
    ADAPTER *a = (ADAPTER *)adapter;
    PSCATTER_GATHER_LIST list;
    ULONG elements, bounced, bytes;
    NTSTATUS status;
    (void)writeToDevice;
    if (!execution || !mdl)
        return STATUS_INVALID_PARAMETER;
    if (a->Retired || a->Slave.Boundary || WkDmaCrashed())
        return STATUS_INVALID_PARAMETER;
    /* Count first, so the list is one allocation. */
    status = walkChain(a, mdl, currentVa, length, NULL, NULL, &elements, &bounced, NULL);
    if (!NT_SUCCESS(status)) return status;
    if (!listBytes(elements, bounced, &bytes)) return STATUS_INSUFFICIENT_RESOURCES;
    list = WkPoolAllocate(bytes);
    if (!list)
        return STATUS_INSUFFICIENT_RESOURCES;
    status = formList(a, mdl, currentVa, length, list, elements, bounced, WK_LIST_ALLOCATED);
    if (!NT_SUCCESS(status)) {
        WkPoolFree(list);
        return status;
    }
    deliver(device, list, execution, context);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI buildScatterGatherList(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, PMDL mdl,
    PVOID currentVa, ULONG length, PDRIVER_LIST_CONTROL execution, PVOID context, BOOLEAN writeToDevice,
    PVOID buffer, ULONG bufferLength)
{
    ADAPTER *a = (ADAPTER *)adapter;
    ULONG elements, bounced, bytes;
    NTSTATUS status;
    (void)writeToDevice;
    if (!execution || !mdl || !buffer)
        return STATUS_INVALID_PARAMETER;
    if (a->Retired || a->Slave.Boundary || WkDmaCrashed())
        return STATUS_INVALID_PARAMETER;
    status = walkChain(a, mdl, currentVa, length, NULL, NULL, &elements, &bounced, NULL);
    if (!NT_SUCCESS(status)) return status;
    if (!listBytes(elements, bounced, &bytes) || bufferLength < bytes) return STATUS_BUFFER_TOO_SMALL;
    status = formList(a, mdl, currentVa, length, buffer, elements, bounced, WK_LIST_BUILT);
    if (!NT_SUCCESS(status)) return status;
    deliver(device, buffer, execution, context);
    return STATUS_SUCCESS;
}

/* Every list: bounced reads copied back and the pages given back; only a
 * list this adapter allocated is freed (question 942). A list with neither
 * mark is not this backend's and is left alone. */
static VOID NTAPI putScatterGatherList(PDMA_ADAPTER adapter, PSCATTER_GATHER_LIST list, BOOLEAN writeToDevice)
{
    WK_LIST_TAIL *tail;
    ULONG i, signature;
    if (!list || WkDmaCrashed()) return;
    tail = tailOf(list);
    signature = tail->Signature;
    if ((signature != WK_LIST_ALLOCATED && signature != WK_LIST_BUILT) || tail->Adapter != (ADAPTER *)adapter)
        return;
    for (i = 0; i < tail->Used; ++i) {
        if (!writeToDevice) copyBytes(tail->Slots[i].Source, tail->Slots[i].Page, tail->Slots[i].Length);
        WkDmaReturnPage(tail->Slots[i].Page);
    }
    tail->Used = 0;
    tail->Signature = 0;
    if (signature == WK_LIST_ALLOCATED) WkPoolFree(list);
}

static NTSTATUS NTAPI buildMdlFromScatterGatherList(PDMA_ADAPTER adapter, PSCATTER_GATHER_LIST list,
    PMDL original, PMDL *target)
{
    (void)adapter; (void)list; (void)original; (void)target;
    return STATUS_NOT_SUPPORTED;
}

/* The Windows 2000 DDK's DMA_OPERATIONS (ntddk.h) ends at
 * PutScatterGatherList; Windows XP's goes on with three routines, which this
 * backend gives (record 0120, section 3.4; the layout of WDK 7.1's
 * inc/ddk/wdm.h, as src/host/hdma.c declares it). Size covers all of them,
 * so a caller that reads the later routines by Size finds them. */
typedef struct {
    ULONG Size;
    VOID (NTAPI *PutDmaAdapter)(PDMA_ADAPTER);
    PVOID (NTAPI *AllocateCommonBuffer)(PDMA_ADAPTER, ULONG, PPHYSICAL_ADDRESS, BOOLEAN);
    VOID (NTAPI *FreeCommonBuffer)(PDMA_ADAPTER, ULONG, PHYSICAL_ADDRESS, PVOID, BOOLEAN);
    NTSTATUS (NTAPI *AllocateAdapterChannel)(PDMA_ADAPTER, PDEVICE_OBJECT, ULONG, PDRIVER_CONTROL, PVOID);
    BOOLEAN (NTAPI *FlushAdapterBuffers)(PDMA_ADAPTER, PMDL, PVOID, PVOID, ULONG, BOOLEAN);
    VOID (NTAPI *FreeAdapterChannel)(PDMA_ADAPTER);
    VOID (NTAPI *FreeMapRegisters)(PDMA_ADAPTER, PVOID, ULONG);
    PHYSICAL_ADDRESS (NTAPI *MapTransfer)(PDMA_ADAPTER, PMDL, PVOID, PVOID, PULONG, BOOLEAN);
    ULONG (NTAPI *GetDmaAlignment)(PDMA_ADAPTER);
    ULONG (NTAPI *ReadDmaCounter)(PDMA_ADAPTER);
    NTSTATUS (NTAPI *GetScatterGatherList)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
        PDRIVER_LIST_CONTROL, PVOID, BOOLEAN);
    VOID (NTAPI *PutScatterGatherList)(PDMA_ADAPTER, PSCATTER_GATHER_LIST, BOOLEAN);
    NTSTATUS (NTAPI *CalculateScatterGatherList)(PDMA_ADAPTER, PMDL, PVOID, ULONG, PULONG, PULONG);
    NTSTATUS (NTAPI *BuildScatterGatherList)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
        PDRIVER_LIST_CONTROL, PVOID, BOOLEAN, PVOID, ULONG);
    NTSTATUS (NTAPI *BuildMdlFromScatterGatherList)(PDMA_ADAPTER, PSCATTER_GATHER_LIST, PMDL, PMDL *);
} WK_DMA_OPERATIONS2;

/* Positional, in the order above (MSVC 6.0 takes no designated
 * initializer). */
static WK_DMA_OPERATIONS2 operations = {
    sizeof(WK_DMA_OPERATIONS2),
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
    putScatterGatherList,
    calculateScatterGatherList,
    buildScatterGatherList,
    buildMdlFromScatterGatherList
};

PDMA_ADAPTER NTAPI WvIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description,
    PULONG numberOfMapRegisters)
{
    ADAPTER *adapter;
    ULONG pages;
    if (!description || description->Version > 2)
        return NULL;
    if (WkDmaCrashed()) return NULL;
    adapter = WkObjectCreate(sizeof(*adapter), WK_OBJECT_ADAPTER, NULL);
    if (!adapter) return NULL;
    if (!description->Master && !WkSlaveDmaOpen(&adapter->Slave, pdo, description)) {
        WkPlatDebug("WINWDM: slave DMA channel or mode unavailable\r\n");
        WkObjectDereference(adapter);
        return NULL;
    }
    adapter->Pdo = pdo;
    adapter->PacketDma = !description->ScatterGather || !description->Master;
    adapter->Adapter.Version = 1;
    adapter->Adapter.Size = sizeof(DMA_ADAPTER);
    adapter->Adapter.DmaOperations = (PDMA_OPERATIONS)&operations;
    adapter->Limit = (description->Master && (description->Dma32BitAddresses || description->Dma64BitAddresses))
        ? 0xffffffffUL : 0x00ffffffUL;
    adapter->Kept = NULL;
    pages = (description->MaximumLength >> 12) + ((description->MaximumLength & WK_PAGE_MASK) != 0) + 1;
    adapter->MapRegisters = pages > WK_MAX_MAP_REGISTERS ? WK_MAX_MAP_REGISTERS : pages;
    if (adapter->Slave.Handle && adapter->MapRegisters > adapter->Slave.Boundary / WK_PAGE)
        adapter->MapRegisters = adapter->Slave.Boundary / WK_PAGE;
    {
        ULONG token = WkPlatDisable();
        if (WkDmaCrashed()) {
            ULONG handle = WkSlaveDmaDetach(&adapter->Slave);
            WkPlatRestore(token);
            if (handle) WkPlatDmaRelease(handle);
            WkObjectDereference(adapter);
            return NULL;
        }
        adapter->Next = adapters;
        adapters = adapter;
        WkPlatRestore(token);
    }
    if (numberOfMapRegisters)
        *numberOfMapRegisters = adapter->MapRegisters;
    return &adapter->Adapter;
}

static BOOLEAN ours(PVOID adapter);

/* The obsolete form, for a driver that imports it rather than call through
 * the adapter's operations (the 98 SE DDK's documentation: "exported only to
 * support existing drivers"): the adapter is IoGetDmaAdapter's. */
static NTSTATUS NTAPI ioAllocateAdapterChannel(PVOID adapter, PDEVICE_OBJECT device, ULONG mapRegisters,
    PDRIVER_CONTROL execution, PVOID context)
{
    if (!ours(adapter))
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

static BOOLEAN ours(PVOID adapter)
{
    ADAPTER *a;
    for (a = adapters; a; a = a->Next)
        if (adapter == a) return TRUE;
    return FALSE;
}

VOID WkDmaBeginCrash(VOID)
{
    ADAPTER *a;
    WkDmaCrashEnter();
    for (a = adapters; a; a = a->Next)
        if (a->Slave.Handle) WkSlaveDmaStop(&a->Slave);
}

/* The shutdown path detaches under its existing interrupt mask and
 * releases the handles after the rest of containment. */
PVOID WkDmaDetachDevice(PDEVICE_OBJECT pdo, BOOLEAN removal)
{
    ADAPTER *a, *releasing = NULL;
    for (a = adapters; a; a = a->Next)
        if (!pdo || a->Pdo == pdo) {
            if (removal) a->Retired = TRUE;
            if (a->Claiming) a->ClaimCancelled = TRUE;
            if (a->Slave.Handle) {
                WK_MAP *map = a->Kept;
                a->ReleaseHandle = WkSlaveDmaDetach(&a->Slave);
                WkObjectReference(a);
                a->ReleaseNext = releasing;
                releasing = a;
                if (map && map->ActiveMdl) {
                    ULONG i;
                    if (map->Used)
                        for (i = 0; i < map->ActiveLength; i += WK_PAGE)
                            WkDmaSetPageActive((PUCHAR)map->Region + i, FALSE);
                    map->ActiveMdl = NULL;
                    map->Used = 0;
                }
            }
        }
    return releasing;
}

VOID WkDmaReleaseDetached(PVOID detached)
{
    ADAPTER *a = detached;
    while (a) {
        ULONG token;
        ADAPTER *next = a->ReleaseNext;
        WkPlatDmaRelease(a->ReleaseHandle);
        token = WkPlatDisable();
        a->ReleaseHandle = 0;
        WkPlatRestore(token);
        WkObjectDereference(a);
        a = next;
    }
}

VOID WkDmaRetireDevice(PDEVICE_OBJECT pdo, BOOLEAN removal)
{
    ULONG token = WkPlatDisable();
    PVOID detached = WkDmaDetachDevice(pdo, removal);
    WkPlatRestore(token);
    WkDmaReleaseDetached(detached);
}

PVOID NTAPI WkHalAllocateCrashDumpRegisters(PVOID adapter, PULONG count)
{
    ADAPTER *a = adapter;
    ULONG token = WkPlatDisable();
    PVOID result = NULL;
    if (ours(adapter) && !a->Retired && count && *count <= a->MapRegisters &&
        (a->Limit < 0xffffffffUL || a->PacketDma)) {
        a->CrashMemory = WkDmaCrashReserve(a, *count, &a->CrashPhysical);
        if (a->CrashMemory) {
            a->CrashCount = *count;
            crashMap.Adapter = a;
            crashMap.Region = a->CrashMemory;
            crashMap.RegionBytes = a->CrashCount * WK_PAGE;
            result = &crashMap;
        }
    }
    WkPlatRestore(token);
    return result;
}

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
