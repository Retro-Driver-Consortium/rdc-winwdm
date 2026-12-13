/* Routed NDIS 5.1 buffer ABI, design record 0129.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn51mdl.h"

#define WK51_MDL_TAG 0x6d356b57UL
#define WK51_PAGE_MASK 0xfffUL
#define WK51_CACHED 1

#ifndef WK51_TEST
/* Windows 2000 DDK ntddk.h, _MDL on x86. The trailing PFNs are
 * 32-bit entries, as read by NTKERN (record 0129, section 1). */
typedef char WK51_mdl_size[(sizeof(MDL) == 0x1c) ? 1 : -1];
typedef char WK51_mdl_links[(FIELD_OFFSET(MDL, Next) == 0 &&
    FIELD_OFFSET(MDL, ByteCount) == 0x14 && FIELD_OFFSET(MDL, ByteOffset) == 0x18) ? 1 : -1];
#endif

/* Both retail native allocators leave 48h bytes from OOB to the end
 * of the packet. The XP shadow also has room for the five slots that
 * Me's NdisIMCopySendPerPacketInfo copies (record 0138, section 1.1). */
/* 98 SE object 1:2BC0h and Me object 1:3C00h store 'NPAK' at packet + 34h
 * (Reserved[1]) and the pool, with bit 0 set for an overflow allocation, in
 * Private.Pool. The pool's descriptor size is the word at pool + 10h. A
 * descriptor without the signature must be a route shadow: OOB straight
 * after the packet header, as WK51_SHADOW in wkn51.c. */
#define WK51_NATIVE_PACKET 0x4b41504eUL
#define WK51_NATIVE_EXTENSION (10 * sizeof(PVOID))
typedef struct {
    WKN_PACKET Packet;
    WKN_PACKET_OOB Oob;
} WK51_SHADOW_HEAD;

static PVOID *sendInfo(WKN_PACKET *packet)
{
    unsigned oob;
    if (!packet || !(packet->Private.NdisPacketFlags & 0x80)) return NULL;
    oob = packet->Private.NdisPacketOobOffset;
    if (packet->Reserved[1] == WK51_NATIVE_PACKET) {
        const UCHAR *pool = (const UCHAR *)((ULONG_PTR)packet->Private.Pool & ~(ULONG_PTR)1);
        unsigned size;
        if (!pool) return NULL;
        size = *(const USHORT *)(pool + 0x10);
        if (oob < FIELD_OFFSET(WKN_PACKET, ProtocolReserved) || oob % sizeof(PVOID) ||
            oob > size || size - oob != sizeof(WKN_PACKET_OOB) + WK51_NATIVE_EXTENSION)
            return NULL;
    } else if (oob != FIELD_OFFSET(WK51_SHADOW_HEAD, Oob)) return NULL;
    return (PVOID *)((PUCHAR)packet + oob + sizeof(WKN_PACKET_OOB));
}

VOID Wk51MdlCopySendInfo(WKN_PACKET *destination, WKN_PACKET *source, WK51_COPY_SEND_INFO native)
{
    /* XP DDK NDIS_PER_PACKET_INFO: copy the send metadata, leaving the
     * DMA list and other descriptor-owned slots with their packet. */
    static const UCHAR slots[] = { 0, 1, 2, 3, 6 };
    PVOID *dst = sendInfo(destination), *src = sendInfo(source);
    unsigned i;
    if (!dst || !src) return;
    if (native) {
        native(destination, source);
        return;
    }
    for (i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i)
        dst[slots[i]] = src[slots[i]];
}

/* XP DDK wdm.h: _SCATTER_GATHER_LIST followed by _SCATTER_GATHER_ELEMENT.
 * 9x's native DMA setup and shared-memory reserve follow record 0119. */
typedef struct {
    ULONG NumberOfElements;
    ULONG_PTR Reserved;
} WK51_SG_LIST;

typedef struct {
    PHYSICAL_ADDRESS Address;
    ULONG Length;
    ULONG_PTR Reserved;
} WK51_SG_ELEMENT;

#ifndef WK51_TEST
typedef char WK51_sg_list_size[(sizeof(WK51_SG_LIST) == 8) ? 1 : -1];
typedef char WK51_sg_element_size[(sizeof(WK51_SG_ELEMENT) == 16 &&
    FIELD_OFFSET(WK51_SG_ELEMENT, Length) == 8 &&
    FIELD_OFFSET(WK51_SG_ELEMENT, Reserved) == 12) ? 1 : -1];
#endif

#define WK51_SG_SLOTS 32

typedef struct {
    PVOID Address;
    PHYSICAL_ADDRESS Physical;
    BOOLEAN Used;
} WK51_SG_SLOT;

struct WK51_MDL_SG_POOL {
    KSPIN_LOCK Lock;
    PVOID Adapter;
    ULONG Maximum;
    unsigned Count;
    WK51_SG_SLOT Slots[WK51_SG_SLOTS];
};

struct WK51_MDL_SG_SEND {
    WK51_MDL_SG_POOL *Pool;
    WK51_SG_SLOT *Slot;
    WK51_SG_LIST List;
};

VOID Wk51MdlDestroySg(WK51_MDL_SG_POOL *pool)
{
    while (pool->Count) {
        WK51_SG_SLOT *slot = &pool->Slots[--pool->Count];
        Wk51MdlFreeShared(pool->Adapter, pool->Maximum, slot->Address, slot->Physical);
    }
    NdisMFreeMapRegisters(pool->Adapter);
    ExFreePool(pool);
}

ULONG Wk51MdlCreateSg(PVOID adapter, ULONG maximum, WK51_MDL_SG_POOL **out)
{
    WK51_MDL_SG_POOL *pool;
    ULONG status;
    unsigned i;

    pool = ExAllocatePoolWithTag(NonPagedPool, sizeof(*pool), WK51_MDL_TAG);
    if (!pool) return WK51_RESOURCES;
    /* Channel 0, NDIS_DMA_32BITS, one base map register (XP DDK ndis.h). */
    status = NdisMAllocateMapRegisters(adapter, 0, 1, 1, maximum);
    if (status != WK51_OK) {
        ExFreePool(pool);
        return status;
    }
    KeInitializeSpinLock(&pool->Lock);
    pool->Adapter = adapter;
    pool->Maximum = maximum;
    pool->Count = 0;
    for (i = 0; i < WK51_SG_SLOTS; ++i) {
        WK51_SG_SLOT *slot = &pool->Slots[i];
        /* Bounce slots use the same allocator as the miniport's shared blocks.
         * Small requests share WKN51R's 64 KB NTKERN chunks, with native NDIS
         * as a fallback. */
        Wk51MdlAllocateShared(adapter, maximum, &slot->Address, &slot->Physical);
        if (!slot->Address) break;
        if ((slot->Physical.QuadPart >> 32) != 0 ||
            (ULONG)slot->Physical.QuadPart > 0xffffffffUL - (maximum - 1)) {
            Wk51MdlFreeShared(adapter, maximum, slot->Address, slot->Physical);
            break;
        }
        slot->Used = FALSE;
        ++pool->Count;
    }
    if (!pool->Count) {
        Wk51MdlDestroySg(pool);
        return WK51_RESOURCES;
    }
    *out = pool;
    return WK51_OK;
}

static VOID putSgSlot(WK51_MDL_SG_POOL *pool, WK51_SG_SLOT *slot)
{
    KIRQL old;
    KeAcquireSpinLock(&pool->Lock, &old);
    slot->Used = FALSE;
    KeReleaseSpinLock(&pool->Lock, old);
}

VOID Wk51MdlReleaseSg(WK51_MDL_SG_SEND *send)
{
    putSgSlot(send->Pool, send->Slot);
    ExFreePool(send);
}

static unsigned walkSg(WK51_MDL_REGISTRY *registry, const WK51_MDL_VIEW *view,
                       WK51_SG_SLOT *slot, WK51_SG_ELEMENT *elements, unsigned capacity)
{
    PMDL mdl;
    unsigned count = 0, offset = 0;
    ULONG physical = (ULONG)slot->Physical.QuadPart;

    for (mdl = view->Head; mdl; mdl = mdl->Next) {
        unsigned left;
        PVOID address;
        PUCHAR source;
        if (!Wk51MdlQuery(registry, mdl, &address, &left) ||
            (left && !address) || left > view->Length - offset) return 0;
        source = address;
        while (left) {
            unsigned bytes = (unsigned)(WK51_PAGE_MASK + 1 - ((ULONG_PTR)source & WK51_PAGE_MASK));
            unsigned dmaBytes = (unsigned)(WK51_PAGE_MASK + 1 - ((physical + offset) & WK51_PAGE_MASK));
            if (bytes > left) bytes = left;
            if (bytes > dmaBytes) bytes = dmaBytes;
            if (elements) {
                if (count == capacity) return 0;
                elements[count].Address.QuadPart = slot->Physical.QuadPart + offset;
                elements[count].Length = bytes;
                elements[count].Reserved = 0;
                RtlCopyMemory((PUCHAR)slot->Address + offset, source, bytes);
            }
            ++count;
            offset += bytes;
            left -= bytes;
            source += bytes;
        }
    }
    return offset == view->Length ? count : 0;
}

PVOID Wk51MdlMapSg(WK51_MDL_REGISTRY *registry, const WK51_MDL_VIEW *view,
                  WK51_MDL_SG_POOL *pool, WK51_MDL_SG_SEND **out)
{
    WK51_SG_SLOT *slot = NULL;
    WK51_MDL_SG_SEND *send;
    KIRQL old;
    unsigned i, count;

    if (!view->Length || view->Length > pool->Maximum) return NULL;
    KeAcquireSpinLock(&pool->Lock, &old);
    for (i = 0; i < pool->Count; ++i) {
        if (!pool->Slots[i].Used) {
            slot = &pool->Slots[i];
            slot->Used = TRUE;
            break;
        }
    }
    KeReleaseSpinLock(&pool->Lock, old);
    if (!slot) return NULL;

    /* A native owner can retire its packet on surprise removal while the
     * NIC still reads the send. Only the reserved DMA storage goes in the list. */
    count = walkSg(registry, view, slot, NULL, 0);
    if (count) {
        send = ExAllocatePoolWithTag(NonPagedPool, sizeof(*send) + count * sizeof(WK51_SG_ELEMENT), WK51_MDL_TAG);
        if (send) {
            send->Pool = pool;
            send->Slot = slot;
            send->List.Reserved = 0;
            send->List.NumberOfElements = walkSg(registry, view, slot,
                (WK51_SG_ELEMENT *)(&send->List + 1), count);
            if (send->List.NumberOfElements) {
                *out = send;
                return &send->List;
            }
            ExFreePool(send);
        }
    }
    putSgSlot(pool, slot);
    return NULL;
}

typedef struct WK51_MDL_MAPPING {
    struct WK51_MDL_MAPPING *Next;
    PVOID Address;
} WK51_MDL_MAPPING;

struct WK51_MDL_POOL {
    WK51_MDL_POOL *Next;
    PVOID Handle;
    WK51_FREE_POOL Free;
    unsigned Refs;
    BOOLEAN Closing;
};

struct WK51_MDL_DMA {
    WK51_MDL_DMA *Next;
    WK51_MDL_BUFFER *Owner;
    PVOID Adapter, Pool;
    PMDL Native;
    ULONG Index;
    BOOLEAN Busy;
};

struct WK51_MDL_BUFFER {
    WK51_MDL_BUFFER *Next, *ViewNext;
    PMDL Mdl, Native;
    PVOID Address;
    WK51_MDL_POOL *Pool;
    unsigned Capacity, LoanLength;
    /* One owner reference plus references for provider calls and maps. */
    unsigned Refs, DmaRefs, DmaLength;
    BOOLEAN Borrowed, Released, Loaned, DmaPreparing;
    WK51_MDL_MAPPING *Mappings;
};

static int sameModule(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) {
        char c = *a;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != *b) return 0;
    }
    return *a == *b;
}

static int sameName(const char *a, const char *b)
{
    if (!a) return 0;
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int inspectImport(void *context, const char *module, const char *name)
{
    unsigned *evidence = context;
    if (sameModule(module, "ndis.sys")) {
        if (!name) return 0;
        if (sameName(name, "NdisAllocateBuffer")) *evidence |= 1u;
        if (sameName(name, "NdisFreeBuffer")) *evidence |= 2u;
        if (sameName(name, "NdisCopyBuffer")) *evidence |= 8u;
    } else if (sameModule(module, "ntoskrnl.exe") && sameName(name, "IoFreeMdl"))
        *evidence |= 4u;
    return 1;
}

enum WK51_MDL_FORM Wk51MdlClassify(const UCHAR *file, ULONG bytes)
{
    unsigned evidence = 0;
    if (WkPbVisitImports(file, bytes, inspectImport, &evidence) != WKPB_OK)
        return WK51_MDL_BAD_IMAGE;
    /* CopyBuffer alone still trips the native route's allocator guard.
     * Only AllocateBuffer plus IoFreeMdl can select translation. */
    if ((evidence & 7u) == 5u) return WK51_MDL_NT;
    if ((evidence & 9u) && (!(evidence & 2u) || (evidence & 5u) == 5u))
        return WK51_MDL_AMBIGUOUS;
    return WK51_MDL_NATIVE;
}

BOOLEAN Wk51MdlRefuse(enum WK51_MDL_FORM form, BOOLEAN enabled, BOOLEAN qualified)
{
    return (BOOLEAN)(form != WK51_MDL_NATIVE &&
        (form != WK51_MDL_NT || !enabled || !qualified));
}

BOOLEAN Wk51MdlInit(WK51_MDL_REGISTRY *registry, const WK51_MDL_OPS *ops)
{
    unsigned i;
    if (!ops->AllocateBuffer || !ops->FreeBuffer || !ops->FreeBufferPool || !ops->AdjustLength ||
        !ops->QueryBuffer || !ops->QueryOffset || !ops->AllocateMdl ||
        !ops->BuildMdl || !ops->FreeMdl || !ops->Map || !ops->Unmap ||
        !ops->StartDma || !ops->CompleteDma || !ops->AllocateBufferPool ||
        !ops->FreeMapRegisters)
        return FALSE;
    KeInitializeSpinLock(&registry->Lock);
    registry->Ops = *ops;
    registry->Pools = NULL;
    registry->Dma = NULL;
    for (i = 0; i < sizeof(registry->Buckets) / sizeof(registry->Buckets[0]); ++i)
        registry->Buckets[i] = NULL;
    return TRUE;
}

WK51_MDL_POOL *Wk51MdlNewPool(VOID)
{
    return ExAllocatePoolWithTag(NonPagedPool, sizeof(WK51_MDL_POOL), WK51_MDL_TAG);
}

VOID Wk51MdlPublishPool(WK51_MDL_REGISTRY *registry, WK51_MDL_POOL *pool,
                       PVOID handle, WK51_FREE_POOL freePool)
{
    KIRQL old;
    if (!handle) {
        ExFreePool(pool);
        return;
    }
    pool->Handle = handle;
    pool->Free = freePool;
    pool->Refs = 1;
    pool->Closing = FALSE;
    KeAcquireSpinLock(&registry->Lock, &old);
    pool->Next = registry->Pools;
    registry->Pools = pool;
    KeReleaseSpinLock(&registry->Lock, old);
}

static WK51_MDL_POOL **poolLink(WK51_MDL_REGISTRY *registry, PVOID handle, WK51_FREE_POOL freePool)
{
    WK51_MDL_POOL **link;
    for (link = &registry->Pools; *link; link = &(*link)->Next)
        if ((*link)->Handle == handle && (*link)->Free == freePool) break;
    return link;
}

BOOLEAN Wk51MdlHoldPool(WK51_MDL_REGISTRY *registry, PVOID handle,
                       WK51_FREE_POOL freePool, WK51_MDL_POOL **out)
{
    WK51_MDL_POOL *pool;
    BOOLEAN ok;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    pool = *poolLink(registry, handle, freePool);
    ok = (BOOLEAN)(!handle || (pool && !pool->Closing));
    *out = ok ? pool : NULL;
    if (*out) ++pool->Refs;
    KeReleaseSpinLock(&registry->Lock, old);
    return ok;
}

VOID Wk51MdlPutPool(WK51_MDL_REGISTRY *registry, WK51_MDL_POOL *pool)
{
    BOOLEAN last;
    KIRQL old;
    if (!pool) return;
    KeAcquireSpinLock(&registry->Lock, &old);
    last = (BOOLEAN)(--pool->Refs == 0);
    if (last) *poolLink(registry, pool->Handle, pool->Free) = pool->Next;
    KeReleaseSpinLock(&registry->Lock, old);
    if (last) {
        pool->Free(pool->Handle);
        ExFreePool(pool);
    }
}

VOID Wk51MdlFreePool(WK51_MDL_REGISTRY *registry, PVOID handle, WK51_FREE_POOL freePool)
{
    WK51_MDL_POOL *pool;
    BOOLEAN close = FALSE;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    pool = *poolLink(registry, handle, freePool);
    if (pool && !pool->Closing) pool->Closing = close = TRUE;
    KeReleaseSpinLock(&registry->Lock, old);
    if (close) Wk51MdlPutPool(registry, pool);
    else if (!pool) freePool(handle);
}

static WK51_MDL_BUFFER **bucket(WK51_MDL_REGISTRY *registry, PMDL mdl)
{
    ULONG_PTR key = (ULONG_PTR)mdl;
    return &registry->Buckets[((key >> 3) ^ (key >> 9)) & 63];
}

static WK51_MDL_BUFFER *lookup(WK51_MDL_REGISTRY *registry, PMDL mdl)
{
    WK51_MDL_BUFFER *record;
    for (record = *bucket(registry, mdl); record && record->Mdl != mdl; record = record->Next) { }
    return record;
}

static BOOLEAN validSpan(PVOID address, unsigned length)
{
    ULONG_PTR base = (ULONG_PTR)address;
    ULONG_PTR last, pages;
    if (!length) return TRUE;
    if (!base || length - 1 > (ULONG_PTR)-1 - base) return FALSE;
    last = base + length - 1;
    pages = (last >> 12) - (base >> 12) + 1;
    return pages <= (0x7fff - 0x1c) / 4;
}

static WK51_MDL_BUFFER *makeRecord(WK51_MDL_REGISTRY *registry, PMDL native,
                                  PVOID address, unsigned length, BOOLEAN borrowed)
{
    WK51_MDL_BUFFER *record;
    PMDL mdl;
    if (!validSpan(address, length)) return NULL;
    mdl = registry->Ops.AllocateMdl(address, length, FALSE, FALSE, NULL);
    if (!mdl) return NULL;
    /* The NDIS callers own resident storage for the entire MDL lifetime. */
    registry->Ops.BuildMdl(mdl);
    record = ExAllocatePoolWithTag(NonPagedPool, sizeof(*record), WK51_MDL_TAG);
    if (!record) {
        registry->Ops.FreeMdl(mdl);
        return NULL;
    }
    mdl->Next = NULL;
    record->ViewNext = NULL;
    record->Mdl = mdl;
    record->Native = native;
    record->Address = address;
    record->Capacity = length;
    record->Pool = NULL;
    record->Refs = 1;
    record->DmaRefs = 0;
    record->DmaPreparing = FALSE;
    record->Borrowed = borrowed;
    record->Released = record->Loaned = FALSE;
    record->Mappings = NULL;
    return record;
}

static VOID publish(WK51_MDL_REGISTRY *registry, WK51_MDL_BUFFER *record)
{
    WK51_MDL_BUFFER **head = bucket(registry, record->Mdl);
    record->Next = *head;
    *head = record;
}

/* Last-reference removal and lookup share the registry lock. Providers can
 * reenter the shim, so destruction always runs after releasing the lock. */
static BOOLEAN unlinkLast(WK51_MDL_REGISTRY *registry, WK51_MDL_BUFFER *record)
{
    WK51_MDL_BUFFER **link;
    if (--record->Refs) return FALSE;
    for (link = bucket(registry, record->Mdl); *link != record; link = &(*link)->Next) { }
    *link = record->Next;
    return TRUE;
}

static VOID destroy(WK51_MDL_REGISTRY *registry, WK51_MDL_BUFFER *record)
{
    if (!record->Borrowed) registry->Ops.FreeBuffer(record->Native);
    registry->Ops.FreeMdl(record->Mdl);
    Wk51MdlPutPool(registry, record->Pool);
    ExFreePool(record);
}

static VOID put(WK51_MDL_REGISTRY *registry, WK51_MDL_BUFFER *record)
{
    BOOLEAN last;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    last = unlinkLast(registry, record);
    KeReleaseSpinLock(&registry->Lock, old);
    if (last) destroy(registry, record);
}

VOID Wk51MdlAllocateBuffer(WK51_MDL_REGISTRY *registry, PULONG status, PMDL *out,
                          PVOID pool, PVOID address, unsigned length)
{
    WK51_MDL_BUFFER *record;
    WK51_MDL_POOL *owner;
    PMDL twin = NULL;
    KIRQL old;
    *out = NULL;
    *status = WK51_RESOURCES;
    if (!validSpan(address, length) ||
        !Wk51MdlHoldPool(registry, pool, registry->Ops.FreeBufferPool, &owner)) return;
    registry->Ops.AllocateBuffer(status, &twin, pool, address, length);
    if (*status == WK51_OK && twin) {
        record = makeRecord(registry, twin, address, length, FALSE);
        if (record) {
            record->Pool = owner;
            KeAcquireSpinLock(&registry->Lock, &old);
            publish(registry, record);
            KeReleaseSpinLock(&registry->Lock, old);
            *out = record->Mdl;
            return;
        }
        *status = WK51_RESOURCES;
    } else if (*status == WK51_OK) *status = WK51_RESOURCES;
    if (twin) registry->Ops.FreeBuffer(twin);
    Wk51MdlPutPool(registry, owner);
}

static BOOLEAN releaseOwned(WK51_MDL_REGISTRY *registry, PMDL mdl)
{
    WK51_MDL_BUFFER *record;
    BOOLEAN last = FALSE;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    record = lookup(registry, mdl);
    if (record && !record->Borrowed && !record->Released) {
        record->Released = TRUE;
        last = unlinkLast(registry, record);
    }
    KeReleaseSpinLock(&registry->Lock, old);
    if (last) destroy(registry, record);
    return (BOOLEAN)(record != NULL);
}

VOID Wk51MdlFreeBuffer(WK51_MDL_REGISTRY *registry, PMDL mdl)
{
    if (!releaseOwned(registry, mdl)) registry->Ops.FreeBuffer(mdl);
}

VOID Wk51MdlIoFree(WK51_MDL_REGISTRY *registry, PMDL mdl)
{
    if (!releaseOwned(registry, mdl)) registry->Ops.FreeMdl(mdl);
}

VOID Wk51MdlAdjustLength(WK51_MDL_REGISTRY *registry, PMDL mdl, unsigned length)
{
    WK51_MDL_BUFFER *record;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    record = lookup(registry, mdl);
    if (record && !record->Released && length <= record->Capacity) mdl->ByteCount = length;
    KeReleaseSpinLock(&registry->Lock, old);
    if (!record) registry->Ops.AdjustLength(mdl, length);
}

/* The caller can distinguish a native buffer from a known MDL without
 * interpreting native fields or taking a reference across a provider call. */
BOOLEAN Wk51MdlQuery(WK51_MDL_REGISTRY *registry, PMDL mdl, PVOID *address, unsigned *length)
{
    WK51_MDL_BUFFER *record;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    record = lookup(registry, mdl);
    if (record) {
        if (length) *length = mdl->ByteCount;
        if (address) *address = !record->Released && mdl->ByteCount <= record->Capacity
            ? record->Address : NULL;
    }
    KeReleaseSpinLock(&registry->Lock, old);
    return (BOOLEAN)(record != NULL);
}

VOID Wk51MdlQueryOffset(WK51_MDL_REGISTRY *registry, PMDL mdl, unsigned *offset, unsigned *length)
{
    WK51_MDL_BUFFER *record;
    unsigned nativeOffset, nativeLength;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    record = lookup(registry, mdl);
    if (record) {
        if (offset) *offset = (unsigned)((ULONG_PTR)record->Address & WK51_PAGE_MASK);
        if (length) *length = mdl->ByteCount;
    }
    KeReleaseSpinLock(&registry->Lock, old);
    if (!record) {
        registry->Ops.QueryOffset(mdl, &nativeOffset, &nativeLength);
        if (offset) *offset = nativeOffset;
        if (length) *length = nativeLength;
    }
}

static PVOID mapBuffer(WK51_MDL_REGISTRY *registry, PMDL mdl, KPROCESSOR_MODE mode,
                      BOOLEAN specify, int cache, PVOID base, ULONG bugCheck, ULONG priority)
{
    WK51_MDL_BUFFER *record;
    WK51_MDL_MAPPING *mapping = NULL;
    PVOID address;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    record = lookup(registry, mdl);
    if (record) {
        if (record->Released || mdl->ByteCount > record->Capacity) {
            KeReleaseSpinLock(&registry->Lock, old);
            return NULL;
        }
        if (mode == KernelMode && (!specify || (cache == WK51_CACHED && !base && !bugCheck))) {
            address = record->Address;
            KeReleaseSpinLock(&registry->Lock, old);
            return address;
        }
    }
    if (specify && !registry->Ops.MapSpecifyCache) {
        KeReleaseSpinLock(&registry->Lock, old);
        return NULL;
    }
    if (record) ++record->Refs;
    KeReleaseSpinLock(&registry->Lock, old);

    if (record) {
        mapping = ExAllocatePoolWithTag(NonPagedPool, sizeof(*mapping), WK51_MDL_TAG);
        if (!mapping) {
            put(registry, record);
            return NULL;
        }
    }
    address = specify ? registry->Ops.MapSpecifyCache(mdl, mode, cache, base, bugCheck, priority)
                      : registry->Ops.Map(mdl, mode);
    if (mapping && address) {
        mapping->Address = address;
        KeAcquireSpinLock(&registry->Lock, &old);
        mapping->Next = record->Mappings;
        record->Mappings = mapping;
        KeReleaseSpinLock(&registry->Lock, old);
    } else if (mapping) {
        ExFreePool(mapping);
        put(registry, record);
    }
    return address;
}

PVOID Wk51MdlMap(WK51_MDL_REGISTRY *registry, PMDL mdl, KPROCESSOR_MODE mode)
{
    return mapBuffer(registry, mdl, mode, FALSE, 0, NULL, 0, 0);
}

PVOID Wk51MdlMapSpecifyCache(WK51_MDL_REGISTRY *registry, PMDL mdl, KPROCESSOR_MODE mode,
                          int cache, PVOID base, ULONG bugCheck, ULONG priority)
{
    return mapBuffer(registry, mdl, mode, TRUE, cache, base, bugCheck, priority);
}

VOID Wk51MdlUnmap(WK51_MDL_REGISTRY *registry, PVOID address, PMDL mdl)
{
    WK51_MDL_BUFFER *record;
    WK51_MDL_MAPPING **link, *mapping = NULL;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    record = lookup(registry, mdl);
    if (record) {
        for (link = &record->Mappings; *link && (*link)->Address != address; link = &(*link)->Next) { }
        mapping = *link;
        if (mapping) *link = mapping->Next;
    }
    KeReleaseSpinLock(&registry->Lock, old);
    if (!record || mapping) registry->Ops.Unmap(address, mdl);
    if (mapping) {
        ExFreePool(mapping);
        put(registry, record);
    }
}

static VOID finishDma(WK51_MDL_REGISTRY *registry, WK51_MDL_DMA *dma, BOOLEAN complete)
{
    WK51_MDL_DMA **link;
    WK51_MDL_BUFFER *owner = dma->Owner;
    KIRQL old;

    if (complete) registry->Ops.CompleteDma(dma->Adapter, dma->Native, dma->Index);
    if (dma->Pool) {
        if (dma->Native) registry->Ops.FreeBuffer(dma->Native);
        registry->Ops.FreeBufferPool(dma->Pool);
    }
    KeAcquireSpinLock(&registry->Lock, &old);
    for (link = &registry->Dma; *link != dma; link = &(*link)->Next) { }
    *link = dma->Next;
    --owner->DmaRefs;
    KeReleaseSpinLock(&registry->Lock, old);
    ExFreePool(dma);
    put(registry, owner);
}

VOID Wk51MdlStartDma(WK51_MDL_REGISTRY *registry, PVOID adapter, PMDL mdl,
                   ULONG index, BOOLEAN write, PVOID array, unsigned * count)
{
    WK51_MDL_DMA *dma, *active;
    WK51_MDL_BUFFER *owner;
    ULONG status;
    unsigned length;
    BOOLEAN adjust;
    KIRQL old;

    if (!count) return;
    *count = 0;
    if (!adapter || !mdl || !array) return;
    dma = ExAllocatePoolWithTag(NonPagedPool, sizeof(*dma), WK51_MDL_TAG);
    if (!dma) return;
    KeAcquireSpinLock(&registry->Lock, &old);
    owner = lookup(registry, mdl);
    for (active = registry->Dma; active; active = active->Next)
        if (active->Adapter == adapter && active->Index == index) break;
    if (!owner || owner->Released || owner->Loaned || active || owner->DmaPreparing ||
        !mdl->ByteCount || mdl->ByteCount > owner->Capacity ||
        (!owner->Borrowed && owner->DmaRefs && owner->DmaLength != mdl->ByteCount)) {
        KeReleaseSpinLock(&registry->Lock, old);
        ExFreePool(dma);
        return;
    }
    length = mdl->ByteCount;
    adjust = (BOOLEAN)(!owner->Borrowed && !owner->DmaRefs);
    if (adjust) {
        owner->DmaPreparing = TRUE;
        owner->DmaLength = length;
    }
    ++owner->Refs;
    ++owner->DmaRefs;
    dma->Owner = owner;
    dma->Native = owner->Native;
    dma->Adapter = adapter;
    dma->Index = index;
    dma->Pool = NULL;
    dma->Busy = TRUE;
    dma->Next = registry->Dma;
    registry->Dma = dma;
    KeReleaseSpinLock(&registry->Lock, old);

    if (adjust) {
        registry->Ops.AdjustLength(dma->Native, length);
        KeAcquireSpinLock(&registry->Lock, &old);
        owner->DmaPreparing = FALSE;
        KeReleaseSpinLock(&registry->Lock, old);
    } else if (owner->Borrowed && length != owner->Capacity) {
        /* The protocol's descriptor and its Next link remain untouched. */
        dma->Native = NULL;
        registry->Ops.AllocateBufferPool(&status, &dma->Pool, 1);
        if (status == WK51_OK && dma->Pool)
            registry->Ops.AllocateBuffer(&status, &dma->Native, dma->Pool, owner->Address, length);
        if (status != WK51_OK || !dma->Native) {
            finishDma(registry, dma, FALSE);
            return;
        }
    }
    registry->Ops.StartDma(adapter, dma->Native, index, write, array, count);
    if (!*count) {
        finishDma(registry, dma, TRUE);
        return;
    }
    KeAcquireSpinLock(&registry->Lock, &old);
    dma->Busy = FALSE;
    KeReleaseSpinLock(&registry->Lock, old);
}

VOID Wk51MdlCompleteDma(WK51_MDL_REGISTRY *registry, PVOID adapter, PMDL mdl, ULONG index)
{
    WK51_MDL_DMA *dma;
    KIRQL old;
    KeAcquireSpinLock(&registry->Lock, &old);
    for (dma = registry->Dma; dma; dma = dma->Next)
        if (!dma->Busy && dma->Adapter == adapter && dma->Index == index && dma->Owner->Mdl == mdl) {
            dma->Busy = TRUE;
            break;
        }
    KeReleaseSpinLock(&registry->Lock, old);
    if (dma) finishDma(registry, dma, TRUE);
}

/* The caller owns teardown of this adapter or packet view and has stopped
 * device DMA. Complete before returning the buffer or freeing the registers. */
static VOID drainDma(WK51_MDL_REGISTRY *registry, PVOID adapter, WK51_MDL_BUFFER *owner)
{
    WK51_MDL_DMA *dma;
    KIRQL old;
    for (;;) {
        KeAcquireSpinLock(&registry->Lock, &old);
        for (dma = registry->Dma; dma; dma = dma->Next)
            if (!dma->Busy && (owner ? dma->Owner == owner : dma->Adapter == adapter)) {
                dma->Busy = TRUE;
                break;
            }
        KeReleaseSpinLock(&registry->Lock, old);
        if (!dma) return;
        finishDma(registry, dma, TRUE);
    }
}

VOID Wk51MdlDrainDma(WK51_MDL_REGISTRY *registry, PVOID adapter)
{
    drainDma(registry, adapter, NULL);
}

BOOLEAN Wk51MdlBuildView(WK51_MDL_REGISTRY *registry, PMDL head, PMDL tail, WK51_MDL_VIEW *view)
{
    PMDL buffer, slow = head, last = NULL;
    WK51_MDL_BUFFER *record;
    unsigned count = 0;
    KIRQL old;
    view->Head = view->Tail = NULL;
    view->Records = NULL;
    view->Length = 0;
    for (buffer = head; buffer; buffer = Wk51NextBuffer(buffer)) {
        PVOID address = NULL;
        unsigned length = 0;
        if (++count > WK51_MDL_MAX_CHAIN || (count > 1 && buffer == slow)) goto failed;
        if (!(count & 1)) slow = Wk51NextBuffer(slow);
        registry->Ops.QueryBuffer(buffer, &address, &length);
        if (length > (unsigned)-1 - view->Length) goto failed;
        record = makeRecord(registry, buffer, address, length, TRUE);
        if (!record) goto failed;
        record->ViewNext = view->Records;
        view->Records = record;
        if (view->Tail) view->Tail->Next = record->Mdl;
        else view->Head = record->Mdl;
        view->Tail = record->Mdl;
        view->Length += length;
        last = buffer;
    }
    if (last != tail) goto failed;
    KeAcquireSpinLock(&registry->Lock, &old);
    for (record = view->Records; record; record = record->ViewNext) publish(registry, record);
    KeReleaseSpinLock(&registry->Lock, old);
    return TRUE;

failed:
    while ((record = view->Records) != NULL) {
        view->Records = record->ViewNext;
        destroy(registry, record);
    }
    view->Head = view->Tail = NULL;
    view->Length = 0;
    return FALSE;
}

VOID Wk51MdlDetachView(WK51_MDL_REGISTRY *registry, WK51_MDL_VIEW *view)
{
    WK51_MDL_BUFFER *record;
    KIRQL old;
    while ((record = view->Records) != NULL) {
        view->Records = record->ViewNext;
        KeAcquireSpinLock(&registry->Lock, &old);
        record->Released = TRUE;
        KeReleaseSpinLock(&registry->Lock, old);
        drainDma(registry, NULL, record);
        put(registry, record);
    }
    view->Head = view->Tail = NULL;
    view->Length = 0;
}

/* Claim the whole chain before calling any native operation. A claim
 * keeps its twin and MDL resident until NDIS relinquishes the packet. */
BOOLEAN Wk51MdlPrepareReceive(WK51_MDL_REGISTRY *registry, PMDL head, PMDL tail,
                             WK51_MDL_VIEW *view)
{
    WK51_MDL_BUFFER *record;
    PMDL mdl, last = NULL;
    unsigned count = 0;
    KIRQL old;

    view->Head = view->Tail = NULL;
    view->Records = NULL;
    view->Length = 0;
    KeAcquireSpinLock(&registry->Lock, &old);
    for (mdl = head; mdl; mdl = mdl->Next) {
        record = lookup(registry, mdl);
        if (++count > WK51_MDL_MAX_CHAIN || !record || record->Borrowed ||
            record->Released || record->Loaned || record->DmaRefs ||
            mdl->ByteCount > record->Capacity ||
            mdl->ByteCount > (unsigned)-1 - view->Length)
            goto failed;
        record->LoanLength = mdl->ByteCount;
        view->Length += record->LoanLength;
        record->Loaned = TRUE;
        ++record->Refs;
        record->ViewNext = view->Records;
        view->Records = record;
        last = mdl;
    }
    if (last != tail) goto failed;
    KeReleaseSpinLock(&registry->Lock, old);

    for (record = view->Records; record; record = record->ViewNext) {
        registry->Ops.AdjustLength(record->Native, record->LoanLength);
        Wk51SetNextBuffer(record->Native, view->Head);
        if (!view->Tail) view->Tail = record->Native;
        view->Head = record->Native;
    }
    return TRUE;

failed:
    while ((record = view->Records) != NULL) {
        view->Records = record->ViewNext;
        record->ViewNext = NULL;
        record->Loaned = FALSE;
        --record->Refs;
    }
    view->Length = 0;
    KeReleaseSpinLock(&registry->Lock, old);
    return FALSE;
}

VOID Wk51MdlFinishReceive(WK51_MDL_REGISTRY *registry, WK51_MDL_VIEW *view)
{
    WK51_MDL_BUFFER *record;
    KIRQL old;

    while ((record = view->Records) != NULL) {
        view->Records = record->ViewNext;
        Wk51SetNextBuffer(record->Native, NULL);
        KeAcquireSpinLock(&registry->Lock, &old);
        record->ViewNext = NULL;
        record->Loaned = FALSE;
        KeReleaseSpinLock(&registry->Lock, old);
        put(registry, record);
    }
    view->Head = view->Tail = NULL;
    view->Length = 0;
}

VOID Wk51MdlRundown(WK51_MDL_REGISTRY *registry)
{
    WK51_MDL_BUFFER *record;
    WK51_MDL_MAPPING *mapping;
    WK51_MDL_POOL *pool;
    unsigned i;

    /* The caller has drained native and vendor entries. Pools whose
     * owner has already closed disappear as their last child is freed.
     * Native adapter handles have expired here. */
    while (registry->Dma) finishDma(registry, registry->Dma, FALSE);
    for (i = 0; i < sizeof(registry->Buckets) / sizeof(registry->Buckets[0]); ++i) {
        while ((record = registry->Buckets[i]) != NULL) {
            registry->Buckets[i] = record->Next;
            while ((mapping = record->Mappings) != NULL) {
                record->Mappings = mapping->Next;
                registry->Ops.Unmap(mapping->Address, record->Mdl);
                ExFreePool(mapping);
            }
            destroy(registry, record);
        }
    }
    while ((pool = registry->Pools) != NULL)
        Wk51MdlPutPool(registry, pool);
}
