/* Kernel NBLs and NDIS 5 packet translation, design record 0085.
 * Object headers and call signatures follow WDK 7.1 ndis.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6core.h"
#include "wkn6trace.h"
#ifdef WKN6_NATIVE_WIFI
#include "wkn6wglue.h"
#endif

#define WK6_NBL_TAG 0x4c364b57U
#define WK6_MAX_U32 0xffffffffU
#define WK6_ALIGNED(n) (((n) + WKN6_ALLOCATION_ALIGNMENT - 1) & \
    ~(size_t)(WKN6_ALLOCATION_ALIGNMENT - 1))
#define WK6_UNUSED(x) ((void)(x))
/* Route C's trace build supplies the send path's trace lines. */
#ifndef WK6_TRACE_PAIR
#define WK6_TRACE_PAIR(label, first, label2, second) ((void)0)
#endif
#ifndef WK6_TRACE_PAIR_FIRST
#define WK6_TRACE_PAIR_FIRST(limit, label, first, label2, second) ((void)0)
#endif
#ifndef WK6_TRACE_COUNT
#define WK6_TRACE_COUNT(index) ((void)0)
#endif

typedef struct WK6_POOL WK6_POOL;
typedef struct WK6_DERIVED_BUFFER WK6_DERIVED_BUFFER;
typedef struct WK6_POOL_ENTRY {
    WKN6_BLOCK Block;
    WK6_POOL *Pool;
    struct WK6_POOL_ENTRY *Next;
    PVOID DataMdl;
    WK6_DERIVED_BUFFER *Derived;
} WK6_POOL_ENTRY;

struct WK6_POOL {
    WK6_POOL *Next;
    WK6_POOL_ENTRY *Free;
    unsigned Live, Cached;
    WKN6_U32 Tag, DataSize;
    WKN6_U16 ContextSize;
    WKN6_U8 List, Buffer, Closing;
};

typedef struct WK6_RETREAT {
    struct WK6_RETREAT *Next;
    WKN6_NET_BUFFER *Buffer;
    PVOID Mdl;
    int External;
} WK6_RETREAT;

static const WK6_KERNEL *kernel;
static WK6_POOL *pools;
static WK6_RETREAT *retreats;

WK6_LIBRARY int Wk6BindNbl(const WK6_KERNEL *ops)
{
    if (!ops || !ops->Allocate || !ops->Free || !ops->AllocateMdl ||
        !ops->BuildMdl || !ops->FreeMdl || !ops->DescribeMdl ||
        !ops->PartialMdl || !ops->LinkMdl || !ops->Irql ||
        (ops->MdlTable && !ops->ReportUnknownMdl)) return 0;
    if (kernel && kernel != ops) return 0;
    kernel = ops;
    return 1;
}

static VOID clear(PVOID memory, size_t bytes)
{
    WKN6_U8 *p = memory;
    while (bytes--) *p++ = 0;
}

static PVOID nblAlloc(size_t bytes, WKN6_U32 tag)
{
    PVOID p = kernel ? kernel->Allocate(bytes, tag) : NULL;
    if (p) clear(p, bytes);
    return p;
}

static VOID nblFree(PVOID p)
{
    if (p) kernel->Free(p);
}

static int object1(const WKN6_OBJECT_HEADER *h, WKN6_U8 type, size_t size)
{
    return h && h->Type == type && h->Revision == 1 && h->Size >= size;
}

static unsigned mdlBucket(PMDL mdl)
{
    ULONG_PTR address = (ULONG_PTR)mdl;
    return (unsigned)((address >> 3) ^ (address >> 13)) & (WK6_MDL_BUCKETS - 1);
}

static USHORT *mdlLink(WK6_MDL_TABLE *table, PMDL mdl)
{
    USHORT *link = &table->Bucket[mdlBucket(mdl)];
    WK6_MDL_RECORD *record;

    while (*link) {
        record = &table->Record[*link - 1];
        if (record->Mdl == mdl) break;
        link = &record->Next;
    }
    return link;
}

WK6_LIBRARY VOID Wk6RememberMdl(PMDL mdl)
{
    WK6_MDL_TABLE *table = kernel->MdlTable;
    WK6_MDL_RECORD *record;
    USHORT *link, slot;
    unsigned i;
    KIRQL irql;

    if (!table) return;
    Wk6Lock(&irql);
    link = mdlLink(table, mdl);
    slot = *link;
    if (!slot) {
        /* One-based indices let zero mark empty chains in static storage. */
        slot = table->Free;
        if (slot) table->Free = table->Record[slot - 1].Next;
        else if (table->Used < WK6_MDL_RECORDS) slot = ++table->Used;
        if (slot) {
            table->Record[slot - 1].Next = 0;
            *link = slot;
        }
    }
    if (slot) {
        record = &table->Record[slot - 1];
        record->Mdl = mdl;
        record->Flags = mdl->MdlFlags;
        record->Size = mdl->Size;
        record->ByteCount = mdl->ByteCount;
    } else {
        table->Overflowed = 1;
        /* The allocator handed out this address again even though no slot
         * is available to supersede its previous lifetime's free record. */
        for (i = 0; i < WK6_MDL_RECENT_FREES; ++i)
            if (table->RecentFree[i] == mdl) table->RecentFree[i] = NULL;
    }
    Wk6Unlock(irql);
}

static int takeMdl(WK6_MDL_TABLE *table, PMDL mdl)
{
    WK6_MDL_RECORD *record;
    USHORT *link, slot;
    unsigned i;
    int allow;
    KIRQL irql;

    Wk6Lock(&irql);
    link = mdlLink(table, mdl);
    slot = *link;
    allow = 1;
    if (slot) {
        record = &table->Record[slot - 1];
        /* IoFreeMdl also uses live mapping flags to unmap partial MDLs. */
        mdl->MdlFlags = (CSHORT)(record->Flags | (mdl->MdlFlags &
            (MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED)));
        mdl->Size = record->Size;
        mdl->ByteCount = record->ByteCount;
        *link = record->Next;
        record->Next = table->Free;
        table->Free = slot;
        table->RecentFree[table->NextRecentFree] = mdl;
        table->NextRecentFree = (table->NextRecentFree + 1) % WK6_MDL_RECENT_FREES;
    } else {
        /* A missed allocation can outlive the period when the table was full. */
        allow = table->Overflowed;
        for (i = 0; allow && i < WK6_MDL_RECENT_FREES; ++i)
            if (table->RecentFree[i] == mdl) allow = 0;
    }
    Wk6Unlock(irql);
    return allow;
}

WK6_LIBRARY PVOID WK6_API NdisAllocateMdl(PVOID handle, PVOID address, WKN6_U32 bytes)
{
    PVOID mdl;
    WK6_UNUSED(handle);
    if (!kernel || !address || !bytes) return NULL;
    mdl = kernel->AllocateMdl(address, bytes);
    if (mdl) {
        kernel->BuildMdl(mdl);
        Wk6RememberMdl(mdl);
    }
    return mdl;
}

WK6_LIBRARY VOID WK6_API NdisFreeMdl(PVOID mdl)
{
    WK6_MDL_TABLE *table;

    if (!mdl || !kernel) return;
    table = kernel->MdlTable;
    if (table && !takeMdl(table, mdl)) {
        kernel->ReportUnknownMdl(mdl);
        return;
    }
    kernel->FreeMdl(mdl);
}

static int describe(PVOID context, PVOID mdl, PVOID *next,
    const WKN6_U8 **address, WKN6_U32 *bytes)
{
    WK6_UNUSED(context);
    return kernel->DescribeMdl(mdl, next, address, bytes);
}

static PVOID makeMdl(PVOID context, WKN6_U8 *data, WKN6_U32 bytes)
{
    WK6_UNUSED(context);
    return NdisAllocateMdl(NULL, data, bytes);
}

static PVOID partialMdl(PVOID context, PVOID mdl, WKN6_U32 offset, WKN6_U32 bytes)
{
    WK6_UNUSED(context);
    return kernel->PartialMdl(mdl, offset, bytes);
}

static VOID freeMdl(PVOID context, PVOID mdl)
{
    WK6_UNUSED(context);
    NdisFreeMdl(mdl);
}

static const WKN6_MDL_OPS mdlOps = {
    NULL, describe, makeMdl, partialMdl, NULL, NULL, freeMdl
};

typedef struct WK6_MDL_CHANGE {
    WKN6_NET_BUFFER *Buffer;
    WK6_ALLOCATE_MDL Allocate;
    WK6_FREE_MDL Free;
} WK6_MDL_CHANGE;

static PVOID prependMdl(PVOID context, WKN6_U32 bytes, PVOID next)
{
    WK6_MDL_CHANGE *change = context;
    WK6_RETREAT *r;
    WKN6_U32 actual = bytes;
    KIRQL irql;
    size_t storage = sizeof(*r);
    if (!change->Allocate) {
        storage += bytes;
        if (storage < bytes) return NULL;
    }
    r = nblAlloc(storage, WK6_NBL_TAG);
    if (!r) return NULL;
    r->Buffer = change->Buffer;
    r->External = change->Allocate != NULL;
    if (r->External) r->Mdl = change->Allocate(&actual);
    else r->Mdl = makeMdl(NULL, (PVOID)(r + 1), bytes);
    if (!r->Mdl) {
        nblFree(r);
        return NULL;
    }
    kernel->LinkMdl(r->Mdl, next);
    Wk6Lock(&irql);
    r->Next = retreats;
    retreats = r;
    Wk6Unlock(irql);
    return r->Mdl;
}

static WK6_RETREAT *findRetreat(WKN6_NET_BUFFER *buffer, PVOID mdl, int remove)
{
    WK6_RETREAT **link, *r;
    KIRQL irql;
    Wk6Lock(&irql);
    for (link = &retreats; (r = *link) != NULL; link = &r->Next) {
        if (r->Buffer == buffer && (!mdl || r->Mdl == mdl)) {
            if (remove) *link = r->Next;
            break;
        }
    }
    Wk6Unlock(irql);
    return r;
}

static int isRetreated(PVOID context, PVOID mdl)
{
    WK6_MDL_CHANGE *change = context;
    WK6_RETREAT *r = mdl ? findRetreat(change->Buffer, mdl, 0) : NULL;
    return r && (!r->External || change->Free);
}

static VOID releaseRetreat(WK6_RETREAT *r, WK6_FREE_MDL release)
{
    if (!r) return;
    if (!r->External) NdisFreeMdl(r->Mdl);
    else if (release) release(r->Mdl);
    /* A driver-supplied allocator retains ownership without its free handler. */
    nblFree(r);
}

static VOID freeRetreated(PVOID context, PVOID mdl)
{
    WK6_MDL_CHANGE *change = context;
    releaseRetreat(findRetreat(change->Buffer, mdl, 1), change->Free);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisRetreatNetBufferDataStart(WKN6_NET_BUFFER *nb,
    WKN6_U32 bytes, WKN6_U32 backfill, WK6_ALLOCATE_MDL allocate)
{
    WK6_MDL_CHANGE change;
    WKN6_MDL_OPS ops = mdlOps;
    if (!nb || !kernel) return WKN6_STATUS_INVALID_DATA;
    change.Buffer = nb;
    change.Allocate = allocate;
    change.Free = NULL;
    ops.Context = &change;
    ops.Prepend = prependMdl;
    ops.IsRetreated = isRetreated;
    ops.Free = freeRetreated;
    return WkN6RetreatNetBufferDataStart(nb, &ops, bytes, backfill);
}

WK6_LIBRARY VOID WK6_API NdisAdvanceNetBufferDataStart(WKN6_NET_BUFFER *nb,
    WKN6_U32 bytes, BOOLEAN freeMdls, WK6_FREE_MDL release)
{
    WK6_MDL_CHANGE change;
    WKN6_MDL_OPS ops = mdlOps;
    if (!nb || !kernel) return;
    change.Buffer = nb;
    change.Allocate = NULL;
    change.Free = release;
    ops.Context = &change;
    ops.IsRetreated = isRetreated;
    ops.Free = freeRetreated;
    WkN6AdvanceNetBufferDataStart(nb, &ops, bytes, freeMdls);
}

static PVOID createPool(int list, int buffer, WKN6_U16 context,
    WKN6_U32 tag, WKN6_U32 data)
{
    WK6_POOL *pool = nblAlloc(sizeof(*pool), tag);
    KIRQL irql;
    if (!pool) return NULL;
    pool->List = (WKN6_U8)list;
    pool->Buffer = (WKN6_U8)buffer;
    pool->ContextSize = context;
    pool->Tag = tag;
    pool->DataSize = data;
    Wk6Lock(&irql);
    pool->Next = pools;
    pools = pool;
    Wk6Unlock(irql);
    return pool;
}

WK6_LIBRARY PVOID WK6_API NdisAllocateNetBufferListPool(PVOID handle,
    const WKN6_NET_BUFFER_LIST_POOL_PARAMETERS *p)
{
    const size_t shortSize = WKN6_THROUGH(WKN6_NET_BUFFER_LIST_POOL_PARAMETERS, PoolTag);
    size_t context;
    WKN6_U32 dataSize = 0;
    WK6_UNUSED(handle);
    /* The Intel 4965 inbox miniport declares revision 1 through PoolTag.
     * WDK 7.1's revision 1 includes DataSize, which is absent in that form. */
    if (!p || !object1(&p->Header, WKN6_OBJECT_DEFAULT, shortSize) ||
        p->ProtocolId) return NULL;
    if (p->Header.Size >= WKN6_SIZE_NBL_POOL_PARAMETERS_1)
        dataSize = p->DataSize;
    else if (p->Header.Size != shortSize)
        return NULL;
    if (dataSize && !p->AllocateNetBuffer) return NULL;
    context = WK6_ALIGNED((size_t)p->ContextSize);
    if (context > 0xffffU) return NULL;
    return createPool(1, p->AllocateNetBuffer != 0, (WKN6_U16)context, p->PoolTag, dataSize);
}

WK6_LIBRARY PVOID WK6_API NdisAllocateNetBufferPool(PVOID handle, const WK6_NB_POOL_PARAMETERS *p)
{
    WK6_UNUSED(handle);
    if (!p || !object1(&p->Header, WKN6_OBJECT_DEFAULT, sizeof(*p))) return NULL;
    return createPool(0, 1, 0, p->PoolTag, p->DataSize);
}

static VOID closePool(PVOID handle, int list)
{
    WK6_POOL **link, *pool;
    WK6_POOL_ENTRY *entry, *next;
    KIRQL irql;
    int dispose;
    Wk6Lock(&irql);
    for (link = &pools; *link && *link != handle; link = &(*link)->Next) ;
    pool = *link;
    if (!pool || pool->List != list) {
        Wk6Unlock(irql);
        return;
    }
    *link = pool->Next;
    pool->Closing = 1;
    entry = pool->Free;
    pool->Free = NULL;
    dispose = pool->Live == 0;
    Wk6Unlock(irql);
    while (entry) {
        next = entry->Next;
        nblFree(entry);
        entry = next;
    }
    if (dispose) nblFree(pool);
}

WK6_LIBRARY VOID WK6_API NdisFreeNetBufferListPool(PVOID handle)
{
    closePool(handle, 1);
}

WK6_LIBRARY VOID WK6_API NdisFreeNetBufferPool(PVOID handle)
{
    closePool(handle, 0);
}

static VOID putEntry(WK6_POOL *pool, WK6_POOL_ENTRY *entry)
{
    KIRQL irql;
    int dispose;
    Wk6Lock(&irql);
    if (entry && !pool->Closing && pool->Cached < 32) {
        entry->Next = pool->Free;
        pool->Free = entry;
        ++pool->Cached;
        entry = NULL;
    }
    dispose = --pool->Live == 0 && pool->Closing;
    Wk6Unlock(irql);
    nblFree(entry);
    if (dispose) nblFree(pool);
}

/* This NDIS-owned slot identifies the pool entry's inline context even
 * while dynamic headers sit above it. Translated lists have no inline header. */
#define WK6_INLINE_CONTEXT 0

static VOID drainListContexts(WKN6_NET_BUFFER_LIST *list)
{
    WKN6_NET_BUFFER_LIST_CONTEXT *ctx = list->Context, *next;

    list->Context = NULL;
    while (ctx) {
        next = ctx->Next;
        if (ctx != list->NdisReserved[WK6_INLINE_CONTEXT]) nblFree(ctx);
        ctx = next;
    }
    list->NdisReserved[WK6_INLINE_CONTEXT] = NULL;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisAllocateNetBufferListContext(
    WKN6_NET_BUFFER_LIST *list, WKN6_U16 size, WKN6_U16 backfill, WKN6_U32 tag)
{
    WKN6_NET_BUFFER_LIST_CONTEXT *ctx;
    size_t capacity = (size_t)size + backfill;

    if (!size) return WKN6_STATUS_SUCCESS;
    if (!list || size % sizeof(PVOID) || backfill % sizeof(PVOID) || capacity > 0xffffU)
        return WKN6_STATUS_INVALID_PARAMETER;
    ctx = list->Context;
    if (ctx && ctx->Offset >= size) {
        ctx->Offset -= size;
        return WKN6_STATUS_SUCCESS;
    }
    ctx = nblAlloc(sizeof(*ctx) + capacity, tag);
    if (!ctx) return WKN6_STATUS_RESOURCES;
    ctx->Size = (WKN6_U16)capacity;
    ctx->Offset = backfill;
    ctx->Next = list->Context;
    list->Context = ctx;
    return WKN6_STATUS_SUCCESS;
}

WK6_LIBRARY VOID WK6_API NdisFreeNetBufferListContext(WKN6_NET_BUFFER_LIST *list,
    WKN6_U16 size)
{
    WKN6_NET_BUFFER_LIST_CONTEXT *ctx;
    unsigned available = 0, live, remaining = size;

    if (!list || !size) return;
    for (ctx = list->Context; ctx && available < size; ctx = ctx->Next)
        available += (unsigned)ctx->Size - ctx->Offset;
    if (available < size) return;

    while (remaining) {
        ctx = list->Context;
        live = (unsigned)ctx->Size - ctx->Offset;
        if (remaining < live) {
            ctx->Offset += (WKN6_U16)remaining;
            return;
        }
        remaining -= live;
        if (ctx == list->NdisReserved[WK6_INLINE_CONTEXT]) {
            ctx->Offset = ctx->Size;
            return;
        }
        list->Context = ctx->Next;
        nblFree(ctx);
    }
}

static WK6_POOL_ENTRY *getEntry(PVOID handle, int list, int combined, int privateData,
    WKN6_U16 context, WKN6_U16 backfill, PVOID mdl, WKN6_U32 offset, size_t length,
    int derived)
{
    WK6_POOL *pool;
    WK6_POOL_ENTRY *entry;
    WKN6_NET_BUFFER_LIST_CONTEXT *ctx;
    size_t contextBytes, dataStart, size;
    KIRQL irql;
    if (length > WK6_MAX_U32 || context % WKN6_ALLOCATION_ALIGNMENT ||
        backfill % WKN6_ALLOCATION_ALIGNMENT) return NULL;
    Wk6Lock(&irql);
    for (pool = pools; pool && pool != handle; pool = pool->Next) ;
    if (!pool || pool->List != list || (combined && !pool->Buffer) ||
        (privateData ? !pool->DataSize : (!derived && (!list || combined) && pool->DataSize))) {
        Wk6Unlock(irql);
        return NULL;
    }
    ++pool->Live;
    contextBytes = (size_t)context + backfill;
    if (contextBytes < pool->ContextSize) contextBytes = pool->ContextSize;
    if (contextBytes > 0xffffU) {
        Wk6Unlock(irql);
        putEntry(pool, NULL);
        return NULL;
    }
    entry = NULL;
    /* The enlarged NBL information array is inline in Block.List, before
     * the context and data areas, including in recycled entries. */
    dataStart = WK6_ALIGNED(sizeof(*entry)) +
        sizeof(WKN6_NET_BUFFER_LIST_CONTEXT) + contextBytes;
    size = dataStart + pool->DataSize;
    if (size >= dataStart && contextBytes == pool->ContextSize && pool->Free) {
        entry = pool->Free;
        pool->Free = entry->Next;
        --pool->Cached;
    }
    Wk6Unlock(irql);
    if (entry) clear(entry, dataStart);
    else if (size >= dataStart) entry = nblAlloc(size, pool->Tag);
    if (!entry) {
        putEntry(pool, NULL);
        return NULL;
    }
    entry->Pool = pool;
    entry->Block.List.NdisPoolHandle = pool;
    entry->Block.Buffer.NdisPoolHandle = pool;
    if (contextBytes != pool->ContextSize) entry->Next = entry;
    if (contextBytes) {
        ctx = (PVOID)((WKN6_U8 *)entry + WK6_ALIGNED(sizeof(*entry)));
        ctx->Size = (WKN6_U16)contextBytes;
        ctx->Offset = backfill;
        entry->Block.List.Context = ctx;
        entry->Block.List.NdisReserved[WK6_INLINE_CONTEXT] = ctx;
    }
    if (pool->Buffer && !derived) {
        if (pool->DataSize && !mdl) {
            entry->DataMdl = NdisAllocateMdl(NULL, (WKN6_U8 *)entry + dataStart, pool->DataSize);
            if (!entry->DataMdl) goto failed;
            mdl = entry->DataMdl;
            if (list) length = pool->DataSize;
        }
        if (privateData) {
            /* A zero-length window at the end still names this MDL. */
            entry->Block.Buffer.MdlChain = mdl;
            entry->Block.Buffer.CurrentMdl = mdl;
            entry->Block.Buffer.DataOffset = pool->DataSize;
            entry->Block.Buffer.CurrentMdlOffset = pool->DataSize;
        } else if (!WkN6NetBufferWindow(&entry->Block.Buffer, &mdlOps, mdl, offset,
            (WKN6_U32)length)) goto failed;
        entry->Block.List.FirstNetBuffer = &entry->Block.Buffer;
    }
    return entry;
failed:
    NdisFreeMdl(entry->DataMdl);
    nblFree(entry);
    putEntry(pool, NULL);
    return NULL;
}

WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateNetBufferAndNetBufferList(PVOID pool,
    WKN6_U16 context, WKN6_U16 backfill, PVOID mdl, WKN6_U32 offset, size_t length)
{
    WK6_POOL_ENTRY *entry = getEntry(pool, 1, 1, 0, context, backfill, mdl, offset, length, 0);
    return entry ? &entry->Block.List : NULL;
}

WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateNetBufferList(PVOID pool,
    WKN6_U16 context, WKN6_U16 backfill)
{
    WK6_POOL_ENTRY *entry = getEntry(pool, 1, 0, 0, context, backfill, NULL, 0, 0, 0);
    return entry ? &entry->Block.List : NULL;
}

WK6_LIBRARY WKN6_NET_BUFFER *WK6_API NdisAllocateNetBuffer(PVOID pool, PVOID mdl,
    WKN6_U32 offset, size_t length)
{
    WK6_POOL_ENTRY *entry = getEntry(pool, 0, 0, 0, 0, 0, mdl, offset, length, 0);
    return entry ? &entry->Block.Buffer : NULL;
}

WK6_LIBRARY WKN6_NET_BUFFER *WK6_API NdisAllocateNetBufferMdlAndData(PVOID pool)
{
    WK6_POOL_ENTRY *entry = getEntry(pool, 0, 0, 1, 0, 0, NULL, 0, 0, 0);
    return entry ? &entry->Block.Buffer : NULL;
}

static VOID freeEntry(WK6_POOL_ENTRY *entry)
{
    WK6_POOL *pool = entry->Pool;
    WK6_RETREAT *r;
    drainListContexts(&entry->Block.List);
    while ((r = findRetreat(&entry->Block.Buffer, NULL, 1)) != NULL)
        releaseRetreat(r, NULL);
    NdisFreeMdl(entry->DataMdl);
    if (!pool) {
        nblFree(entry);
        return;
    }
    if (entry->Next == entry) {
        nblFree(entry);
        entry = NULL;
    }
    putEntry(pool, entry);
}

WK6_LIBRARY VOID WK6_API NdisFreeNetBufferList(WKN6_NET_BUFFER_LIST *list)
{
    if (list) freeEntry((WK6_POOL_ENTRY *)list);
}

WK6_LIBRARY VOID WK6_API NdisFreeNetBuffer(WKN6_NET_BUFFER *buffer)
{
    WK6_POOL_ENTRY *entry;
    if (!buffer) return;
    entry = (PVOID)((WKN6_U8 *)buffer - offsetof(WK6_POOL_ENTRY, Block.Buffer));
    if (!entry->Pool->List) freeEntry(entry);
}

/* Record 0119, hard-names amendment. A live data window can move or gain
 * MDLs. The free path uses the allocation records, independent of that window. */
typedef struct WK6_DERIVED_MDL {
    struct WK6_DERIVED_MDL *Next;
    PVOID Mdl;
    /* An owned prefix lives directly after this record. */
} WK6_DERIVED_MDL;

struct WK6_DERIVED_BUFFER {
    WK6_DERIVED_BUFFER *Next;
    WK6_POOL_ENTRY *Entry;
    WK6_DERIVED_MDL *Mdls;
    PVOID FirstMdl, LastMdl;
};

typedef struct WK6_DERIVED_LIST {
    WK6_POOL_ENTRY *Entry;
    PVOID BufferPool;
    WKN6_NET_BUFFER *LastBuffer;
} WK6_DERIVED_LIST;

typedef struct WK6_DERIVED_SPAN {
    PVOID Mdl;
    WKN6_U32 Offset, Remaining;
} WK6_DERIVED_SPAN;

static int describeLayout(PVOID context, PVOID mdl, PVOID *next,
    const WKN6_U8 **address, WKN6_U32 *length)
{
    WK6_UNUSED(context);
    if (address) *address = NULL;
    /* Partial MDLs need the source pages, without making a system mapping. */
    return kernel->DescribeMdl(mdl, next, NULL, length);
}

static const WKN6_MDL_OPS layoutOps = {
    NULL, describeLayout, NULL, NULL, NULL, NULL, NULL
};

static int validDerivedSource(const WKN6_NET_BUFFER_LIST *source)
{
    const WKN6_NET_BUFFER *slow, *fast;
    if (!source || !kernel) return 0;
    slow = fast = source->FirstNetBuffer;
    while (fast && fast->Next) {
        const WKN6_NET_BUFFER *next = fast->Next;
        fast = next->Next;
        slow = slow->Next;
        if (fast == slow) return 0;
    }
    return 1;
}

static int beginDerived(WK6_DERIVED_LIST *out, const WKN6_NET_BUFFER_LIST *source,
    PVOID listPool, PVOID bufferPool, int combined)
{
    out->Entry = listPool ? getEntry(listPool, 1, combined, 0, 0, 0, NULL, 0, 0, 1) :
        nblAlloc(sizeof(*out->Entry), WK6_NBL_TAG);
    if (!out->Entry) return 0;
    out->BufferPool = bufferPool;
    out->LastBuffer = NULL;
    /* WDK 7.1 aliases this slot as a WFP flow context. Propagate only the
     * interface index on the hosted path when there is no WFP information. */
    if (!source->NetBufferListInfo[WKN6_INFO_WFP] &&
        (ULONG_PTR)source->NetBufferListInfo[WKN6_INFO_ORIGINAL_INTERFACE] <=
            (ULONG_PTR)WK6_MAX_U32)
        out->Entry->Block.List.NetBufferListInfo[WKN6_INFO_ORIGINAL_INTERFACE] =
            source->NetBufferListInfo[WKN6_INFO_ORIGINAL_INTERFACE];
    return 1;
}

static WK6_DERIVED_BUFFER *appendDerivedBuffer(WK6_DERIVED_LIST *out)
{
    WKN6_NET_BUFFER *nb;
    WK6_POOL_ENTRY *entry = out->Entry;
    WK6_DERIVED_BUFFER *part = nblAlloc(sizeof(*part), WK6_NBL_TAG);
    if (!part) return NULL;
    if (out->BufferPool)
        entry = getEntry(out->BufferPool, 0, 0, 0, 0, 0, NULL, 0, 0, 1);
    else if (out->LastBuffer || (entry->Pool && !entry->Pool->Buffer))
        entry = nblAlloc(sizeof(*entry), WK6_NBL_TAG);
    if (!entry) {
        nblFree(part);
        return NULL;
    }
    part->Entry = entry;
    part->Next = out->Entry->Derived;
    out->Entry->Derived = part;
    nb = &entry->Block.Buffer;
    if (out->LastBuffer) out->LastBuffer->Next = nb;
    else out->Entry->Block.List.FirstNetBuffer = nb;
    out->LastBuffer = nb;
    return part;
}

static VOID freeDerived(WKN6_NET_BUFFER_LIST *list)
{
    WK6_POOL_ENTRY *entry = (WK6_POOL_ENTRY *)list;
    WK6_DERIVED_BUFFER *part, *previous;
    WK6_DERIVED_MDL *mdl, *next;
    WK6_RETREAT *retreat;
    if (!entry) return;
    for (part = entry->Derived; part; part = previous) {
        previous = part->Next;
        while ((retreat = findRetreat(&part->Entry->Block.Buffer, NULL, 1)) != NULL)
            releaseRetreat(retreat, NULL);
        for (mdl = part->Mdls; mdl; mdl = next) {
            next = mdl->Next;
            NdisFreeMdl(mdl->Mdl);
            nblFree(mdl);
        }
        if (part->Entry != entry) freeEntry(part->Entry);
        nblFree(part);
    }
    freeEntry(entry);
}

static int appendDerivedMdl(WK6_DERIVED_BUFFER *part, PVOID source,
    WKN6_U32 offset, WKN6_U32 length)
{
    WK6_DERIVED_MDL *record;
    size_t bytes = sizeof(*record);
    if (!source) {
        bytes += length;
        if (bytes < length) return 0;
    }
    record = nblAlloc(bytes, WK6_NBL_TAG);
    if (!record) return 0;
    record->Mdl = source ? partialMdl(NULL, source, offset, length) :
        makeMdl(NULL, (WKN6_U8 *)(record + 1), length);
    if (!record->Mdl) {
        nblFree(record);
        return 0;
    }
    record->Next = part->Mdls;
    part->Mdls = record;
    kernel->LinkMdl(record->Mdl, NULL);
    if (part->LastMdl) kernel->LinkMdl(part->LastMdl, record->Mdl);
    else part->FirstMdl = record->Mdl;
    part->LastMdl = record->Mdl;
    return 1;
}

static int derivedSourceWindow(const WKN6_NET_BUFFER *source, WKN6_NET_BUFFER *checked)
{
#if WKN6_ALLOCATION_ALIGNMENT == 16
    if (source->DataLengthHigh) return 0;
#endif
    return WkN6NetBufferWindow(checked, &layoutOps, source->MdlChain,
        source->DataOffset, source->DataLength);
}

static int beginDerivedSpan(WK6_DERIVED_SPAN *span, const WKN6_NET_BUFFER *source,
    WKN6_U32 skip)
{
    WKN6_NET_BUFFER checked;
    if (!derivedSourceWindow(source, &checked)) return 0;
    if (skip > checked.DataLength) skip = checked.DataLength;
    span->Mdl = checked.CurrentMdl;
    span->Offset = checked.CurrentMdlOffset + skip;
    span->Remaining = checked.DataLength - skip;
    return 1;
}

static int appendDerivedSpan(WK6_DERIVED_BUFFER *part, WK6_DERIVED_SPAN *span,
    WKN6_U32 length)
{
    PVOID next;
    WKN6_U32 count, copied;
    span->Remaining -= length;
    while (length && span->Mdl) {
        if (!kernel->DescribeMdl(span->Mdl, &next, NULL, &count)) return 0;
        if (span->Offset < count) {
            copied = count - span->Offset;
            if (copied > length) copied = length;
            if (!appendDerivedMdl(part, span->Mdl, span->Offset, copied)) return 0;
            span->Offset += copied;
            length -= copied;
        }
        if (span->Offset >= count) {
            span->Offset -= count;
            span->Mdl = next;
        }
    }
    return length == 0;
}

static int beginDerivedPrefix(WK6_DERIVED_BUFFER *part, WKN6_U32 delta, WKN6_U32 backfill)
{
    return !delta || (backfill <= WK6_MAX_U32 - delta &&
        appendDerivedMdl(part, NULL, 0, backfill + delta));
}

static int finishDerivedBuffer(WK6_DERIVED_BUFFER *part, WKN6_U32 offset, WKN6_U32 length)
{
    return WkN6NetBufferWindow(&part->Entry->Block.Buffer, &layoutOps,
        part->FirstMdl, offset, length);
}

WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateCloneNetBufferList(
    WKN6_NET_BUFFER_LIST *source, PVOID listPool, PVOID bufferPool, WKN6_U32 flags)
{
    WK6_DERIVED_LIST out;
    WK6_DERIVED_BUFFER *part;
    const WKN6_NET_BUFFER *nb;
    WKN6_NET_BUFFER *clone;
    WK6_DERIVED_SPAN span;
    if ((flags & ~WK6_CLONE_USE_ORIGINAL_MDLS) || !validDerivedSource(source) ||
        !beginDerived(&out, source, listPool, bufferPool, 0)) return NULL;
    out.Entry->Block.List.SourceHandle = source->SourceHandle;
    for (nb = source->FirstNetBuffer; nb; nb = nb->Next) {
        part = appendDerivedBuffer(&out);
        if (!part) goto failed;
        clone = &part->Entry->Block.Buffer;
        if (flags & WK6_CLONE_USE_ORIGINAL_MDLS) {
            if (!derivedSourceWindow(nb, clone)) goto failed;
        } else if (!beginDerivedSpan(&span, nb, 0) ||
            !appendDerivedSpan(part, &span, span.Remaining) ||
            !finishDerivedBuffer(part, 0, nb->DataLength)) goto failed;
    }
    return &out.Entry->Block.List;
failed:
    freeDerived(&out.Entry->Block.List);
    return NULL;
}

WK6_LIBRARY VOID WK6_API NdisFreeCloneNetBufferList(WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags)
{
    WK6_UNUSED(flags);
    freeDerived(list);
}

WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateFragmentNetBufferList(
    WKN6_NET_BUFFER_LIST *source, PVOID listPool, PVOID bufferPool, WKN6_U32 start,
    WKN6_U32 maximum, WKN6_U32 delta, WKN6_U32 backfill, WKN6_U32 flags)
{
    WK6_DERIVED_LIST out;
    WK6_DERIVED_BUFFER *part;
    const WKN6_NET_BUFFER *nb;
    WK6_DERIVED_SPAN span;
    WKN6_U32 length;
    if (flags || !maximum || !validDerivedSource(source) ||
        !beginDerived(&out, source, listPool, bufferPool, 0)) return NULL;
    if (!delta) backfill = 0;
    for (nb = source->FirstNetBuffer; nb; nb = nb->Next) {
        if (!beginDerivedSpan(&span, nb, start)) goto failed;
        while (span.Remaining) {
            length = span.Remaining;
            if (length > maximum) length = maximum;
            if (length > WK6_MAX_U32 - delta ||
                backfill > WK6_MAX_U32 - delta - length) goto failed;
            part = appendDerivedBuffer(&out);
            if (!part || !beginDerivedPrefix(part, delta, backfill) ||
                !appendDerivedSpan(part, &span, length) ||
                !finishDerivedBuffer(part, backfill, delta + length)) goto failed;
        }
    }
    if (!out.Entry->Block.List.FirstNetBuffer) goto failed;
    return &out.Entry->Block.List;
failed:
    freeDerived(&out.Entry->Block.List);
    return NULL;
}

WK6_LIBRARY VOID WK6_API NdisFreeFragmentNetBufferList(
    WKN6_NET_BUFFER_LIST *list, WKN6_U32 delta, WKN6_U32 flags)
{
    WK6_UNUSED(delta);
    WK6_UNUSED(flags);
    freeDerived(list);
}

WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateReassembledNetBufferList(
    WKN6_NET_BUFFER_LIST *source, PVOID pool, WKN6_U32 start, WKN6_U32 delta,
    WKN6_U32 backfill, WKN6_U32 flags)
{
    WK6_DERIVED_LIST out;
    WK6_DERIVED_BUFFER *part;
    const WKN6_NET_BUFFER *nb;
    WK6_DERIVED_SPAN span;
    WKN6_U32 length = delta;
    if (!delta) backfill = 0;
    if (flags || backfill > WK6_MAX_U32 - delta || !validDerivedSource(source) ||
        !beginDerived(&out, source, pool, NULL, 1)) return NULL;
    part = appendDerivedBuffer(&out);
    if (!part || !beginDerivedPrefix(part, delta, backfill)) goto failed;
    for (nb = source->FirstNetBuffer; nb; nb = nb->Next) {
        if (!beginDerivedSpan(&span, nb, start) ||
            span.Remaining > WK6_MAX_U32 - backfill - length) goto failed;
        length += span.Remaining;
        if (!appendDerivedSpan(part, &span, span.Remaining)) goto failed;
    }
    if (length == delta || !finishDerivedBuffer(part, backfill, length)) goto failed;
    return &out.Entry->Block.List;
failed:
    freeDerived(&out.Entry->Block.List);
    return NULL;
}

WK6_LIBRARY VOID WK6_API NdisFreeReassembledNetBufferList(
    WKN6_NET_BUFFER_LIST *list, WKN6_U32 delta, WKN6_U32 flags)
{
    WK6_UNUSED(delta);
    WK6_UNUSED(flags);
    freeDerived(list);
}

typedef VOID (WK6_API *WK6_SEND)(PVOID, WKN6_NET_BUFFER_LIST *, WKN6_U32, WKN6_U32);
typedef VOID (WK6_API *WK6_RETURN)(PVOID, WKN6_NET_BUFFER_LIST *, WKN6_U32);
typedef VOID (WK6_API *WK6_CANCEL)(PVOID, PVOID);

struct WK6_TX {
    WKN6_POOL Pool;
    WKN6_BLOCK Block;
    WK6_TX *Next;
    PVOID Bytes;
    int Settled, CancelIssued;
    WKN6_STATUS SettleStatus;
#if defined(WKN6_TRACE) && defined(WKN6_NATIVE_WIFI)
    int WifiEapol, WifiPairwiseKey;
#endif
#ifdef WKN6_NATIVE_WIFI
    int WifiEapolCounted;                /* counted out by Wk6wEapolIssued */
#endif
};

static WKN6_U32 dispatchFlag(void)
{
    return kernel->Irql() >= DISPATCH_LEVEL;
}

#ifdef WKN6_NATIVE_WIFI
/* A Native 802.11 adapter's send storage (record 0115, section 3.5): the
 * MSDU, its DOT11_EXTSTA_SEND_CONTEXT, then the gathered Ethernet frame. */
#define WK6_WIFI_CONTEXT_AT WK6_ALIGNED(WKNW_SEND_MAX)
#define WK6_WIFI_ETH_AT     WK6_ALIGNED(WK6_WIFI_CONTEXT_AT + WKNW_SEND_CONTEXT_SIZE)

static void wifiNoteTrafficLocked(WK6_ADAPTER *a)
{
    LARGE_INTEGER uptime;
    NdisGetSystemUpTimeEx(&uptime);
    a->Wifi->Now = (WKNW_U32)uptime.QuadPart;
    Wk6wNoteTraffic(a->Wifi);
}

/* The frame gathered as the copy route gathers it, then converted with the
 * face's send parameters, taken under the lock; the MDL describes the MSDU. */
static int wifiSendFrame(WK6_ADAPTER *a, WKN6_SEND_PACKET *send, WK6_TX *tx,
    int (*query)(PVOID, PVOID *, const WKN6_U8 **, WKN6_U32 *))
{
    WK6W_SEND p;
    WKN6_U8 *base, *copy;
    PVOID next;
    const WKN6_U8 *data;
    WKN6_U32 length, total = 0;
    size_t n;
    KIRQL irql;
    int eapol;
    base = tx->Bytes = nblAlloc(WK6_WIFI_ETH_AT + send->DataLength, WK6_NBL_TAG);
    if (!base) return 0;
    copy = base + WK6_WIFI_ETH_AT;
    for (next = send->MdlChain; next;) {
        if (!query(next, &next, &data, &length) || length > send->DataLength - total ||
            (length && !data)) return 0;
        total += length;
        while (length--) *copy++ = *data++;
    }
    if (total != send->DataLength) return 0;
    eapol = WkNwIsEapol(base + WK6_WIFI_ETH_AT, send->DataLength);
    Wk6Lock(&irql);
    Wk6wSendParameters(a->Wifi, &p);
    /* counted out with its parameters, so a pairwise key forwarded from
     * here on waits for it (record 0115, section 3.6) */
    if (eapol) {
        Wk6wEapolIssued(a->Wifi);
        tx->WifiEapolCounted = 1;
    }
    wifiNoteTrafficLocked(a);
    Wk6Unlock(irql);
    n = Wk6wSend(&p, base + WK6_WIFI_ETH_AT, send->DataLength, base, WKNW_SEND_MAX,
        base + WK6_WIFI_CONTEXT_AT);
    if (!n) return 0;
#ifdef WKN6_TRACE
    tx->WifiEapol = eapol;
    tx->WifiPairwiseKey = p.PairwiseKey;
#endif
    send->DataLength = (WKN6_U32)n;
    send->MdlChain = makeMdl(NULL, base, (WKN6_U32)n);
    return send->MdlChain != NULL;
}

/* A counted EAPOL send is done with: completed by the image, refused at the
 * gate or never prepared. */
static VOID wifiEapolSettled(WK6_ADAPTER *a, WK6_TX *tx)
{
    if (!tx->WifiEapolCounted) return;
    tx->WifiEapolCounted = 0;
    Wk6WifiEapolSettled(a);
}
#endif

static int lowerPacketData(WK6_ADAPTER *a, WKN_PACKET *packet,
    WKN6_SEND_PACKET *send, WK6_TX *tx)
{
    const WK6_BENEATH *ops = a->Driver->Beneath;
    PVOID buffer = packet->Private.Head, next, slow, fast;
    const WKN6_U8 *data;
    WKN6_U32 length, total = 0;
    WKN6_U8 *copy;
    int (*query)(PVOID, PVOID *, const WKN6_U8 **, WKN6_U32 *);
    query = ops->CopyPackets ? ops->DescribePacketBuffer : kernel->DescribeMdl;
    if (!buffer || !query) return 0;
    slow = fast = buffer;
    while (fast) {
        if (!query(fast, &fast, &data, &length)) return 0;
        if (!fast) break;
        if (!query(fast, &fast, &data, &length) || !query(slow, &slow, &data, &length) ||
            slow == fast) return 0;
    }
    for (next = buffer; next;) {
        if (!query(next, &next, &data, &length) || length > WK6_MAX_U32 - total)
            return 0;
        total += length;
    }
    if (!total || (a->FrameSize && total > a->FrameSize)) return 0;
    send->DataLength = total;
    send->MdlChain = buffer;
#ifdef WKN6_NATIVE_WIFI
    /* a Native 802.11 image is always sent a converted copy */
    if (a->Wifi) return wifiSendFrame(a, send, tx, query);
#endif
    if (!ops->CopyPackets && !ops->CopySendMdls) return 1;
    copy = tx->Bytes = nblAlloc(total, WK6_NBL_TAG);
    if (!copy) return 0;
    total = 0;
    for (next = buffer; next;) {
        if (!query(next, &next, &data, &length) || length > send->DataLength - total ||
            (length && !data)) return 0;
        total += length;
        while (length--) *copy++ = *data++;
    }
    if (total != send->DataLength) return 0;
    send->MdlChain = makeMdl(NULL, tx->Bytes, total);
    return send->MdlChain != NULL;
}

static WK6_TX *prepareSend(WK6_ADAPTER *a, WKN_PACKET *packet)
{
    WK6_TX *tx = nblAlloc(sizeof(*tx), WK6_NBL_TAG);
    WKN6_SEND_PACKET send;
    if (!tx) return NULL;
    clear(&send, sizeof(send));
    if (lowerPacketData(a, packet, &send, tx)) {
        send.Packet = packet;
        if (a->Driver->Beneath->PacketCancelId)
            send.CancelId = a->Driver->Beneath->PacketCancelId(packet);
        WkN6PoolInit(&tx->Pool, &tx->Block, 1);
        if (WkN6TranslateSends(&tx->Pool, &mdlOps, &send, 1, a, 0)) {
            if (tx->Bytes) tx->Block.OwnedMdl = send.MdlChain;
#ifdef WKN6_NATIVE_WIFI
            /* NDIS_NET_BUFFER_LIST_INFO MediaSpecificInformation */
            if (a->Wifi)
                tx->Block.List.NetBufferListInfo[WK6_INFO_MEDIA_SPECIFIC] =
                    (WKN6_U8 *)tx->Bytes + WK6_WIFI_CONTEXT_AT;
#endif
            tx->Block.Buffer.NdisReserved[1] = (WKN6_PTR)(ULONG_PTR)WK6_NB_LAYER_SEND;
            return tx;
        }
        if (tx->Bytes) NdisFreeMdl(send.MdlChain);
    }
#ifdef WKN6_NATIVE_WIFI
    wifiEapolSettled(a, tx);
#endif
    nblFree(tx->Bytes);
    nblFree(tx);
    return NULL;
}

static VOID freeSend(WK6_TX *tx)
{
    if (!tx) return;
    NdisFreeMdl(tx->Block.OwnedMdl);
    tx->Block.OwnedMdl = NULL;
    tx->Block.Sending = 0;
    drainListContexts(&tx->Block.List);
    WkN6PoolFree(&tx->Pool, &tx->Block.List);
    nblFree(tx->Bytes);
    nblFree(tx);
}

static VOID completeSend(WK6_ADAPTER *a, WKN_PACKET *packet, WKN6_STATUS status)
{
#if defined(WKN6_TRACE) && defined(WKN6_NATIVE_WIFI)
    if (a->Wifi) WK6_WIFI_TRACE("send completion status", status);
#endif
    a->Driver->Beneath->SendComplete(a->Lower, packet, status);
}

VOID Wk6SendPackets(WK6_ADAPTER *a, WKN_PACKET **packets, unsigned count)
{
    const WK6_BENEATH *ops = a->Driver->Beneath;
    WK6_TX *tx, *prepared = NULL, **tail = &prepared, *rejected = NULL;
    WKN6_NET_BUFFER_LIST *head = NULL, *last = NULL;
    WKN6_STATUS status;
    unsigned i, slots = 0;
    KIRQL irql;
    if (!ops->SendComplete) return;
    WK6_TRACE_COUNT(2);
    /* Unlocked reads: the line is a diagnostic snapshot. */
    WK6_TRACE_PAIR("tx in n=", count, "state.irql.lists=",
        ((ULONG)a->State.State << 24) | ((ULONG)(kernel ? kernel->Irql() : 0) << 16) | (a->TxLists & 0xffffU));
    Wk6Lock(&irql);
    if (a->Stopping || a->Halting) {
        Wk6Unlock(irql);
        WK6_TRACE_PAIR("tx refused stopping n=", count, "halting=", a->Halting);
        for (i = 0; i < count; ++i)
            if (packets[i]) completeSend(a, packets[i], WKN6_STATUS_RESOURCES);
        return;
    }
    ++a->Calls;
    Wk6Unlock(irql);
    for (i = 0; i < count; ++i) {
        tx = NULL;
        if (kernel && slots < ops->TxPoolPackets && packets[i])
            tx = prepareSend(a, packets[i]);
        if (tx) {
            *tail = tx;
            tail = &tx->Next;
            ++slots;
        } else if (packets[i]) {
            WK6_TRACE_PAIR("tx not prepared index=", i, "slots=", slots);
            completeSend(a, packets[i], WKN6_STATUS_RESOURCES);
        }
    }
    Wk6Lock(&irql);
    while ((tx = prepared) != NULL) {
        prepared = tx->Next;
        status = WKN6_STATUS_RESOURCES;
        if (!a->Stopping && !a->ResetSettling && a->TxLists < ops->TxPoolPackets)
            status = WkN6SendAcquire(&a->State);
        if (status == WKN6_STATUS_SUCCESS) {
            tx->Next = a->Sends;
            a->Sends = tx;
            ++a->TxLists;
            if (last) last->Next = &tx->Block.List;
            else head = &tx->Block.List;
            last = &tx->Block.List;
#if defined(WKN6_TRACE) && defined(WKN6_NATIVE_WIFI)
            if (a->Wifi) {
                if (tx->WifiPairwiseKey)
                    WK6_WIFI_TRACE("send count (pairwise=1)", ++a->WifiTraceSends);
                else WK6_WIFI_TRACE("send count (pairwise=0)", ++a->WifiTraceSends);
                if (tx->WifiEapol) {
                    if (tx->WifiPairwiseKey)
                        WK6_WIFI_TRACE("EAPOL send count (pairwise=1)", ++a->WifiTraceEapolSends);
                    else WK6_WIFI_TRACE("EAPOL send count (pairwise=0)", ++a->WifiTraceEapolSends);
                }
            }
#endif
        } else {
            tx->SettleStatus = WkN6SendStatus(status);
            tx->Next = rejected;
            rejected = tx;
        }
    }
    Wk6Unlock(irql);
    if (head) {
        WK6_TRACE_PAIR("tx to miniport first=", (ULONG_PTR)head, "lists=", a->TxLists);
        ((WK6_SEND)a->Driver->Chars.SendNetBufferListsHandler)(a->Context, head, 0,
            dispatchFlag() ? WKN6_SEND_DISPATCH_LEVEL : 0);
        WK6_TRACE_PAIR("tx miniport returned first=", (ULONG_PTR)head, "lists=", a->TxLists);
    }
    while ((tx = rejected) != NULL) {
        WKN_PACKET *packet = tx->Block.Packet;
        rejected = tx->Next;
        status = tx->SettleStatus;
#ifdef WKN6_NATIVE_WIFI
        wifiEapolSettled(a, tx);
#endif
        freeSend(tx);
        WK6_TRACE_PAIR("tx refused at gate status=", status, "state.reset.lists=",
            ((ULONG)a->State.State << 24) | ((ULONG)(a->ResetSettling != 0) << 16) |
            (a->TxLists & 0xffffU));
        completeSend(a, packet, status);
    }
    Wk6Lock(&irql);
    --a->Calls;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
}

static VOID releaseSend(WK6_ADAPTER *a)
{
    KIRQL irql;
    Wk6Lock(&irql);
    WkN6SendRelease(&a->State);
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
}

WK6_LIBRARY VOID WK6_API NdisMSendNetBufferListsComplete(PVOID handle,
    WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WK6_TX **link, *tx;
    WKN6_NET_BUFFER_LIST *next;
    WKN_PACKET *packet;
    WKN6_STATUS status;
    KIRQL irql;
    WK6_UNUSED(flags);
    if (!a) {
        WK6_TRACE_PAIR("tx done unknown adapter=", (ULONG_PTR)handle, "first=", (ULONG_PTR)list);
        return;
    }
    while (list) {
        next = list->Next;
        Wk6Lock(&irql);
        for (link = &a->Sends; *link && &(*link)->Block.List != list; link = &(*link)->Next) ;
        tx = *link;
        if (tx) {
            *link = tx->Next;
            --a->TxLists;
            Wk6ChangedLocked(a);
        }
        Wk6Unlock(irql);
        WK6_TRACE_COUNT(3);
#if defined(WKN6_TRACE) && defined(WKN6_NATIVE_WIFI)
        if (a->Wifi) WK6_WIFI_TRACE("image send completion status", list->Status);
#endif
        WK6_TRACE_PAIR("tx nbl done list=", (ULONG_PTR)list, "status=", list->Status);
        if (!tx) {
            WK6_TRACE_PAIR("tx nbl done not sent here list=", (ULONG_PTR)list, "lists=", a->TxLists);
            list = next;
            continue;
        }
        packet = tx->Block.Packet;
        status = WkN6SendStatus(list->Status);
        if (tx->Settled) status = tx->SettleStatus;
#ifdef WKN6_NATIVE_WIFI
        wifiEapolSettled(a, tx);
#endif
        freeSend(tx);
        WK6_TRACE_PAIR("tx 5.1 done packet=", (ULONG_PTR)packet, "status=", status);
        if (packet) {
            completeSend(a, packet, status);
            releaseSend(a);
        }
        list = next;
    }
    Wk6ReleaseAdapter(a);
}

VOID Wk6SettleSends(WK6_ADAPTER *a, WKN6_STATUS status)
{
    WK6_TX *tx;
    WKN_PACKET *packet;
    KIRQL irql;
    for (;;) {
        Wk6Lock(&irql);
        for (tx = a->Sends; tx && tx->Settled; tx = tx->Next) ;
        packet = NULL;
        if (tx) {
            tx->Settled = 1;
            tx->SettleStatus = status;
            /* The lower stack can recycle a borrowed MDL as soon as
             * SendComplete returns. Keep that packet pending while the
             * image owns it. The copy route can retire the packet now. */
            if (tx->Bytes) {
                packet = tx->Block.Packet;
                tx->Block.Packet = NULL;
            }
        }
        Wk6Unlock(irql);
        if (!tx) break;
        WK6_TRACE_PAIR("tx settle list=", (ULONG_PTR)&tx->Block.List, "status=", status);
        if (packet) {
            completeSend(a, packet, status);
            releaseSend(a);
        }
    }
}

WK6_LIBRARY VOID WK6_API Wk6CancelSendPackets(PVOID handle, PVOID cancelId)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WK6_TX *tx;
    KIRQL irql;
    int notify = 0;
    if (!a) return;
    Wk6Lock(&irql);
    if (cancelId && !a->Stopping && !a->Halting) {
        for (tx = a->Sends; tx; tx = tx->Next) {
            if (!tx->Settled && !tx->CancelIssued &&
                tx->Block.List.NetBufferListInfo[WKN6_INFO_CANCEL_ID] == cancelId) {
                tx->CancelIssued = 1;
                notify = 1;
            }
        }
    }
    if (notify) ++a->Calls;
    Wk6Unlock(irql);
    WK6_TRACE_PAIR("tx cancel id=", (ULONG_PTR)cancelId, "notify=", notify);
    if (notify) {
        ((WK6_CANCEL)a->Driver->Chars.CancelSendHandler)(a->Context, cancelId);
        Wk6Lock(&irql);
        --a->Calls;
        Wk6ChangedLocked(a);
        Wk6Unlock(irql);
    }
    Wk6ReleaseAdapter(a);
}

struct WK6_RX_ITEM {
    WK6_RX_ITEM *Next;
    WK6_RX *Owner;
    WKN_PACKET *Packet;
    WKN6_RX_PACKET *Window;
#if defined(WKN6_ROUTE_9X) && defined(WKN6_TRACE)
    PVOID TraceBuffer;
    int TraceCounted;
#endif
};

struct WK6_RX {
    WK6_RX *Next;
#ifdef WKN6_ROUTE_9X
    WK6_LATER Later;
#endif
    WK6_ADAPTER *Adapter;
    WKN6_RX_LIST List;
    WKN6_RX_OPS Ops;
    WKN6_U32 Flags;
    unsigned References, Slots;
    WK6_RX_ITEM *Items;
    WKN6_RX_PACKET *Windows;
};

static WKN6_I32 addReceive(PVOID context, volatile WKN6_I32 *value, WKN6_I32 delta)
{
    KIRQL irql;
    WKN6_I32 result;
    WK6_UNUSED(context);
    Wk6Lock(&irql);
    result = *value += delta;
    Wk6Unlock(irql);
    return result;
}

static int claimReceive(PVOID context, volatile WKN6_I32 *value)
{
    KIRQL irql;
    int claimed;
    WK6_UNUSED(context);
    Wk6Lock(&irql);
    claimed = *value == 1;
    if (claimed) *value = 0;
    Wk6Unlock(irql);
    return claimed;
}

static VOID returnList(PVOID context, WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags)
{
    WK6_RX *rx = context;
    WK6_ADAPTER *a = rx->Adapter;
    ((WK6_RETURN)a->Driver->Chars.ReturnNetBufferListsHandler)(a->Context, list, flags);
}

static WKN6_U32 returnFlags(void)
{
    return dispatchFlag() ? WKN6_RETURN_DISPATCH_LEVEL : 0;
}

#if defined(WKN6_ROUTE_9X) && defined(WKN6_TRACE)
#define WK6_RX_TRACE_INTERVAL 256

/* Cumulative counters wrap modulo 2^32. MaxLength and Outstanding are gauges. */
typedef struct {
    WKN6_U32 Frames, Bytes, MaxLength, Outstanding, Returns, Reused, Short, Mismatch;
} WK6_RX_TRACE;

static WK6_RX_TRACE rxTrace;

static VOID traceReceiveSummary(const WK6_RX_TRACE *stats, int unmatched)
{
    KIRQL old;
    /* The 9x receive path must never wait for another trace writer. */
    if (!sysTraceBegin(&old, 0)) return;
    if (unmatched) {
        WkN6SysTraceValue("WKN6T: rx unmatched return=", stats->Returns);
        WkN6SysTraceValue(" outstanding=", stats->Outstanding);
        WkN6SysTrace("\n");
    }
    WkN6SysTraceValue("WKN6T: rx frames=", stats->Frames);
    WkN6SysTraceValue(" bytes=", stats->Bytes);
    WkN6SysTraceValue(" max=", stats->MaxLength);
    WkN6SysTraceValue(" outstanding=", stats->Outstanding);
    WkN6SysTraceValue(" returns=", stats->Returns);
    WkN6SysTraceValue(" reused=", stats->Reused);
    WkN6SysTraceValue(" short=", stats->Short);
    WkN6SysTraceValue(" mismatch=", stats->Mismatch);
    WkN6SysTrace(" wrap=32");
    sysTraceEnd(old);
}

static VOID traceReceiveIndication(WK6_ADAPTER *a, WK6_RX_ITEM *received,
    WKN_PACKET *packet, WKN6_U32 length, int resources)
{
    const NDIS_PACKET *native = (const NDIS_PACKET *)packet;
    PVOID head = native->Private.Head;
    WK6_RX_ITEM *item;
    WK6_RX_TRACE snapshot;
    int shortFrame = !head || length < WKN6_ETHERNET_HEADER;
    /* The native buffer is opaque. Use only packet metadata already present
     * and the frame length handed to the native packet allocator. */
    int mismatch = native->Private.ValidCounts && native->Private.TotalLength != length;
    int reused = 0, report;
    KIRQL irql;

    Wk6Lock(&irql);
    for (item = a->ReceivePackets; item; item = item->Next) {
        if (item->Packet == packet || (head && item->TraceBuffer == head)) {
            reused = 1;
            break;
        }
    }
    received->TraceBuffer = head;
    received->TraceCounted = !resources;
    ++rxTrace.Frames;
    rxTrace.Bytes += length;
    if (length > rxTrace.MaxLength) rxTrace.MaxLength = length;
    if (received->TraceCounted) ++rxTrace.Outstanding;
    rxTrace.Reused += reused;
    rxTrace.Short += shortFrame;
    rxTrace.Mismatch += mismatch;
    report = reused || shortFrame || mismatch || !(rxTrace.Frames % WK6_RX_TRACE_INTERVAL);
    if (report) snapshot = rxTrace;
    Wk6Unlock(irql);
    if (report) traceReceiveSummary(&snapshot, 0);
}
#endif

static VOID releaseReceive(WK6_RX *rx)
{
    WK6_ADAPTER *a = rx->Adapter;
    unsigned i, slots;
    KIRQL irql;
    int dispose;
    Wk6Lock(&irql);
    dispose = --rx->References == 0;
    Wk6Unlock(irql);
    if (!dispose) return;
    slots = rx->Slots;
    if (rx->Windows)
        for (i = 0; i < slots; ++i) nblFree(rx->Windows[i].CopyBuffer);
    nblFree(rx->Windows);
    nblFree(rx->Items);
#ifdef WKN6_ROUTE_9X
    /* Retire the deferred receive storage before allowing halt to drain. */
    nblFree(rx);
#endif
    Wk6Lock(&irql);
    a->RxPackets -= slots;
    WkN6ReceiveRelease(&a->State);
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
#ifndef WKN6_ROUTE_9X
    nblFree(rx);
#endif
}

static VOID returnReceivePacket(WK6_ADAPTER *a, WKN_PACKET *packet, int nativeReturn)
{
    WK6_RX_ITEM **link, *item;
    KIRQL irql;
#if defined(WKN6_ROUTE_9X) && defined(WKN6_TRACE)
    WK6_RX_TRACE snapshot;
#else
    (void)nativeReturn;
#endif
    Wk6Lock(&irql);
    for (link = &a->ReceivePackets; *link && (*link)->Packet != packet; link = &(*link)->Next) ;
    item = *link;
    if (item) *link = item->Next;
#if defined(WKN6_ROUTE_9X) && defined(WKN6_TRACE)
    if (nativeReturn) {
        ++rxTrace.Returns;
        if (!item) snapshot = rxTrace;
    }
    if (item && item->TraceCounted)
        --rxTrace.Outstanding;
#endif
    Wk6Unlock(irql);
#if defined(WKN6_ROUTE_9X) && defined(WKN6_TRACE)
    if (nativeReturn && !item) traceReceiveSummary(&snapshot, 1);
#endif
    if (!item) return;
    a->Driver->Beneath->FreeReceivePacket(packet);
    WkN6ReturnPacket(item->Window, returnFlags());
    releaseReceive(item->Owner);
}

VOID Wk6ReturnPacket(WK6_ADAPTER *a, WKN_PACKET *packet)
{
    returnReceivePacket(a, packet, 1);
}

#ifdef WKN6_NATIVE_WIFI
/* A Native 802.11 adapter's receive windows, each a copy: the MSDU is
 * converted to an Ethernet frame in place and described by a new MDL; a
 * window that does not convert is returned now and not indicated. The
 * NBL's DOT11_EXTSTA_RECV_CONTEXT gives OID_802_11_RSSI its answer. */
static VOID wifiReceive(WK6_RX *rx, unsigned count)
{
    WK6_ADAPTER *a = rx->Adapter;
    const WKN6_U8 *context = rx->List.List->NetBufferListInfo[WK6_INFO_MEDIA_SPECIFIC];
    WKN6_RX_PACKET *w;
    WKN6_U8 transmitter[6];
    size_t written;
    PVOID mdl;
    unsigned i;
    KIRQL irql;
    for (i = 0; i < count; ++i) {
        w = &rx->Windows[i];
        mdl = NULL;
        /* the Ethernet frame stays within the 1500-byte payload reported */
        if (w->CopyBuffer && Wk6wReceive(w->CopyBuffer, w->Length, &written, transmitter) == WKNW_RX_OK &&
                written <= a->FrameSize)
            mdl = makeMdl(NULL, w->CopyBuffer, (WKN6_U32)written);
        if (!mdl) {
            WkN6ReturnPacket(w, returnFlags());
            continue;
        }
        freeMdl(NULL, w->Mdl);
        w->Mdl = mdl;
        w->Length = (WKN6_U32)written;
        if (context) {
            Wk6Lock(&irql);
            wifiNoteTrafficLocked(a);
            Wk6wNoteRssi(a->Wifi, transmitter, context, (size_t)(context[2] | (context[3] << 8)));
            Wk6Unlock(irql);
        }
    }
}
#endif

static VOID publishReceive(WK6_RX *rx)
{
    WK6_ADAPTER *a = rx->Adapter;
    const WK6_BENEATH *ops = a->Driver->Beneath;
    unsigned i, count = rx->List.PacketCount;
    int resources = (rx->Flags & WKN6_RECEIVE_RESOURCES) != 0;
    WK6_RX_ITEM *item;
    WKN_PACKET *packet;
    KIRQL irql;

    for (i = 0; i < count; ++i) {
#ifdef WKN6_NATIVE_WIFI
        if (!rx->Windows[i].Live) continue;     /* returned by wifiReceive */
#endif
        item = &rx->Items[i];
        item->Owner = rx;
        item->Window = &rx->Windows[i];
        packet = ops->AllocateReceivePacket(a->Lower, item->Window->Mdl,
            item->Window->Length, item->Window->Status);
        if (!packet) {
            WkN6ReturnPacket(item->Window, returnFlags());
            continue;
        }
#if defined(WKN6_ROUTE_9X) && defined(WKN6_TRACE)
        traceReceiveIndication(a, item, packet, item->Window->Length, resources);
#endif
        Wk6Lock(&irql);
        item->Packet = packet;
        item->Next = a->ReceivePackets;
        a->ReceivePackets = item;
        ++rx->References;
#if defined(WKN6_TRACE) && defined(WKN6_NATIVE_WIFI)
        if (a->Wifi) {
            if (a->Wifi->PairwiseKey)
                WK6_WIFI_TRACE("receive count (pairwise=1)", ++a->WifiTraceReceives);
            else WK6_WIFI_TRACE("receive count (pairwise=0)", ++a->WifiTraceReceives);
            if (WkNwIsEapol(item->Window->CopyBuffer, item->Window->Length)) {
                if (a->Wifi->PairwiseKey)
                    WK6_WIFI_TRACE("EAPOL receive count (pairwise=1)", ++a->WifiTraceEapolReceives);
                else WK6_WIFI_TRACE("EAPOL receive count (pairwise=0)", ++a->WifiTraceEapolReceives);
            }
        }
#endif
        Wk6Unlock(irql);
        ops->IndicateReceivePacket(a->Lower, &packet, 1);
        if (resources) returnReceivePacket(a, packet, 0);
    }
    WkN6FinishReceive(&rx->List, returnFlags());
    releaseReceive(rx);
}

#ifdef WKN6_ROUTE_9X
static VOID discardReceive(WK6_RX *rx)
{
    unsigned i;
    for (i = 0; i < rx->List.PacketCount; ++i)
        WkN6ReturnPacket(&rx->Windows[i], returnFlags());
    WkN6FinishReceive(&rx->List, returnFlags());
    releaseReceive(rx);
}

/* Both queues are serialized at DISPATCH_LEVEL on the 98 family.
 * The RX owns a State.Receives count from admission through publication
 * or cancellation, including while it is unlinked and native code runs. */
static int unlinkDeferredReceive(WK6_ADAPTER *a, WK6_RX *rx)
{
    WK6_RX **link = &a->DeferredReceives, *previous = NULL;

    while (*link && *link != rx) {
        previous = *link;
        link = &previous->Next;
    }
    if (!*link) return 0;
    *link = rx->Next;
    if (a->DeferredReceiveTail == rx) a->DeferredReceiveTail = previous;
    rx->Next = NULL;
    return 1;
}

static VOID WK6_API publishDeferredReceive(WK6_LATER *later)
{
    WK6_RX *rx = (WK6_RX *)((WKN6_U8 *)later - offsetof(WK6_RX, Later));
    WK6_ADAPTER *a = rx->Adapter;
    KIRQL irql;
    int deliver;

    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    if (!unlinkDeferredReceive(a, rx)) {
        KeLowerIrql(irql);
        return;
    }
    deliver = !a->Stopping && a->State.State == WKN6_RUNNING;
    KeLowerIrql(irql);
    if (deliver) publishReceive(rx);
    else discardReceive(rx);
}

static BOOLEAN deferReceive(WK6_ADAPTER *a, WK6_RX *rx)
{
    rx->Next = NULL;
    if (a->DeferredReceiveTail) a->DeferredReceiveTail->Next = rx;
    else a->DeferredReceives = rx;
    a->DeferredReceiveTail = rx;
    if (sys9xLater(&rx->Later, publishDeferredReceive)) return TRUE;

    /* A failed enqueue can mean this entry is already on the native
     * queue. Retire it there before letting the caller discard it. */
    if (rx->Later.Next && !sys9xLaterCancel(&rx->Later)) return TRUE;
    unlinkDeferredReceive(a, rx);
    return FALSE;
}

VOID Wk6CancelDeferredReceives(WK6_ADAPTER *a)
{
    WK6_RX *rx;
    KIRQL irql;

    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    for (;;) {
        /* If the native queue has handed off an entry, its callback
         * still owns the RX. Cancel any entries still waiting behind it. */
        for (rx = a->DeferredReceives; rx; rx = rx->Next)
            if (sys9xLaterCancel(&rx->Later)) break;
        if (!rx) break;
        unlinkDeferredReceive(a, rx);
        KeLowerIrql(irql);
        discardReceive(rx);
        KeRaiseIrql(DISPATCH_LEVEL, &irql);
    }
    KeLowerIrql(irql);
}
#endif

static VOID indicate(WK6_RX *rx)
{
    WK6_ADAPTER *a = rx->Adapter;
    const WK6_BENEATH *ops = a->Driver->Beneath;
    WKN6_NET_BUFFER_LIST *list = rx->List.List;
    WKN6_NET_BUFFER *nb;
    WKN6_U32 max = 0, limit = a->FrameSize;
    unsigned i, slots = 0, count;
    int copyAll = ops->CopyPackets || ops->CopyReceivePackets ||
        (rx->Flags & WKN6_RECEIVE_RESOURCES);
    PVOID next;
    const WKN6_U8 *data;
    WKN6_U32 span;
    KIRQL irql;
#ifdef WKN6_NATIVE_WIFI
    /* an MSDU is longer than its Ethernet frame and is converted in a copy */
    if (a->Wifi) {
        copyAll = 1;
        limit = WK6_WIFI_RX_LIMIT;
    }
#endif
    /* Only reserve as many packet descriptors as the route can support.
     * The pure translator independently checks the lengths and chain. */
    for (nb = list->FirstNetBuffer; nb && slots < ops->RxPoolPackets; nb = nb->Next) {
        ++slots;
        if ((!limit || nb->DataLength <= limit) && nb->DataLength > max &&
            (copyAll || (nb->CurrentMdl &&
             describe(NULL, nb->CurrentMdl, &next, &data, &span) &&
             nb->CurrentMdlOffset < span && nb->DataLength > span - nb->CurrentMdlOffset)))
            max = nb->DataLength;
    }
    Wk6Lock(&irql);
    if (slots > ops->RxPoolPackets - a->RxPackets) slots = ops->RxPoolPackets - a->RxPackets;
    a->RxPackets += slots;
    rx->Slots = slots;
    Wk6Unlock(irql);
    count = 0;
    if (slots && slots <= WK6_MAX_U32 / sizeof(*rx->Windows) &&
        slots <= WK6_MAX_U32 / sizeof(*rx->Items) &&
        ops->AllocateReceivePacket && ops->FreeReceivePacket && ops->IndicateReceivePacket) {
        rx->Items = nblAlloc(slots * sizeof(*rx->Items), WK6_NBL_TAG);
        rx->Windows = nblAlloc(slots * sizeof(*rx->Windows), WK6_NBL_TAG);
        if (rx->Items && rx->Windows) {
            for (i = 0; max && i < slots; ++i) {
                rx->Windows[i].CopyBuffer = nblAlloc(max, WK6_NBL_TAG);
                if (rx->Windows[i].CopyBuffer) rx->Windows[i].CopyCapacity = max;
            }
            count = slots;
        }
    }
    count = WkN6TranslateReceive(&rx->List, &rx->Ops, list, rx->Flags,
        copyAll, limit, rx->Windows, count);
#ifdef WKN6_NATIVE_WIFI
    if (a->Wifi) wifiReceive(rx, count);
#endif
#ifdef WKN6_ROUTE_9X
    /* The translator owns the copies. The vendor owns a RESOURCES
     * NBL again as soon as its indication call returns. */
    if (rx->List.Resources) rx->List.List = NULL;
    if (count) {
        int defer = dispatchFlag() != 0;
        KeRaiseIrql(DISPATCH_LEVEL, &irql);
        if (a->Stopping || a->State.State != WKN6_RUNNING) {
            KeLowerIrql(irql);
            discardReceive(rx);
            return;
        }
        if (defer || a->DeferredReceives) {
            BOOLEAN queued = deferReceive(a, rx);
            KeLowerIrql(irql);
            if (!queued) discardReceive(rx);
            return;
        }
        KeLowerIrql(irql);
    }
#endif
    publishReceive(rx);
}

WK6_LIBRARY VOID WK6_API NdisMIndicateReceiveNetBufferLists(PVOID handle,
    WKN6_NET_BUFFER_LIST *list, WKN6_U32 port, WKN6_U32 count, WKN6_U32 flags)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WKN6_NET_BUFFER_LIST *next;
    enum WKN6_RECEIVE_ACTION action;
    WK6_RX *rx;
    KIRQL irql;
    int resources = (flags & WKN6_RECEIVE_RESOURCES) != 0;
    if (!a || !kernel) {
        if (a) Wk6ReleaseAdapter(a);
        return;
    }
    Wk6Lock(&irql);
    if (a->HaltCallbacksClosed) {
        Wk6Unlock(irql);
        Wk6ReleaseAdapter(a);
        return;
    }
    ++a->Calls;
    Wk6Unlock(irql);
    while (list && count--) {
        next = list->Next;
#if defined(WKN6_TRACE) && defined(WKN6_NATIVE_WIFI)
        /* Receive indication has no return status: log the image's NBL field. */
        if (a->Wifi) WK6_WIFI_TRACE("image receive NBL status", list->Status);
#endif
        rx = port == 0 ? nblAlloc(sizeof(*rx), WK6_NBL_TAG) : NULL;
        /* Resources indications borrow the chain until this call returns.
         * Only independently returned lists need their own terminator. */
        if (!resources) list->Next = NULL;
        if (rx) {
            rx->Adapter = a;
            rx->List.List = list;
            rx->Flags = flags;
            rx->References = 1;
            rx->Ops.Mdl = &mdlOps;
            rx->Ops.Context = rx;
            rx->Ops.Add = addReceive;
            rx->Ops.Claim = claimReceive;
            rx->Ops.ReturnList = returnList;
        }
        Wk6Lock(&irql);
        action = WKN6_RX_REFUSE;
        if (rx && !a->Stopping &&
#ifdef WKN6_ROUTE_9X
            a->State.State != WKN6_PAUSING &&
#endif
            !(resources && (a->State.State == WKN6_RESTARTING || a->HoldReceives)))
            action = WkN6ReceiveAcquire(&a->State);
        if (action == WKN6_RX_HOLD || (action == WKN6_RX_INDICATE && a->HoldReceives)) {
            action = WKN6_RX_HOLD;
            a->HoldReceives = TRUE;
            if (a->HeldReceiveTail) a->HeldReceiveTail->Next = rx;
            else a->HeldReceives = rx;
            a->HeldReceiveTail = rx;
        }
        Wk6Unlock(irql);
        if (action == WKN6_RX_INDICATE) indicate(rx);
        else if (action == WKN6_RX_REFUSE) {
            if (!resources)
                ((WK6_RETURN)a->Driver->Chars.ReturnNetBufferListsHandler)(a->Context,
                    list, returnFlags());
            nblFree(rx);
        }
        list = next;
    }
    Wk6Lock(&irql);
    --a->Calls;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
    Wk6ReleaseAdapter(a);
}

VOID Wk6RestartPackets(WK6_ADAPTER *a, int success)
{
    WK6_RX *rx;
    int deliver;
    KIRQL irql;
    Wk6Lock(&irql);
    /* Restart owns the drain until the queue is empty under the lock.
     * A receive arriving during a lower indication still joins the tail. */
    while ((rx = a->HeldReceives) != NULL) {
        a->HeldReceives = rx->Next;
        if (!a->HeldReceives) a->HeldReceiveTail = NULL;
        deliver = success && !a->Stopping;
        Wk6Unlock(irql);
        if (deliver) indicate(rx);
        else {
            returnList(rx, rx->List.List, returnFlags());
            releaseReceive(rx);
        }
        Wk6Lock(&irql);
    }
    a->HoldReceives = FALSE;
    Wk6Unlock(irql);
}

VOID Wk6HaltPackets(WK6_ADAPTER *a)
{
#ifdef WKN6_ROUTE_9X
    Wk6CancelDeferredReceives(a);
#endif
    Wk6RestartPackets(a, 0);
    Wk6SettleSends(a, WKN6_STATUS_REQUEST_ABORTED);
}

VOID Wk6FreePackets(WK6_ADAPTER *a)
{
    WK6_TX *tx, *next;
    /* HaltHandlerEx has returned and lower receive ownership has drained.
     * Copied sends settled during withdrawal can still carry an NBL. */
    for (tx = a->Sends; tx; tx = next) {
        next = tx->Next;
        freeSend(tx);
    }
    a->Sends = NULL;
    a->TxLists = 0;
}

typedef struct WK6_OWNER {
    WK6_ADAPTER *Adapter;
    WK6_DRIVER *Driver;
} WK6_OWNER;

static int referenceOwner(PVOID handle, WK6_OWNER *owner)
{
    owner->Adapter = Wk6ReferenceAdapter(handle);
    owner->Driver = owner->Adapter ? owner->Adapter->Driver : Wk6ReferenceDriver(handle);
    return owner->Driver != NULL;
}

static VOID releaseOwner(const WK6_OWNER *owner)
{
    if (owner->Adapter) Wk6ReleaseAdapter(owner->Adapter);
    else if (owner->Driver) Wk6ReleaseDriver(owner->Driver);
}

static WK6_CONFIGURATION *configurations;

WK6_LIBRARY WKN6_STATUS Wk6AdoptConfiguration(const WK6_BENEATH *provider,
    PVOID lower, PVOID *result)
{
    WK6_CONFIGURATION *config;
    KIRQL irql;
    *result = NULL;
    config = nblAlloc(sizeof(*config), WK6_NBL_TAG);
    if (!config) {
        provider->CloseConfiguration(lower);
        return WKN6_STATUS_RESOURCES;
    }
    config->Signature = WK6_CONFIGURATION_SIGNATURE;
    config->Provider = provider;
    config->Lower = lower;
    config->References = 1;
    Wk6Lock(&irql);
    config->Next = configurations;
    configurations = config;
    Wk6Unlock(irql);
    *result = config;
    return WKN6_STATUS_SUCCESS;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisOpenConfigurationEx(
    const WK6_CONFIGURATION_OBJECT *input, PVOID *result)
{
    WK6_OWNER owner;
    const WK6_BENEATH *provider;
    PVOID lower = NULL;
    WKN6_STATUS status = WKN6_STATUS_NOT_SUPPORTED;
    if (!result) return WKN6_STATUS_INVALID_DATA;
    *result = NULL;
    if (!input || !object1(&input->Header, 0xa9, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags)))
        return WKN6_STATUS_INVALID_DATA;
    if (!referenceOwner(input->NdisHandle, &owner)) return WKN6_STATUS_INVALID_DATA;
    provider = owner.Driver->Beneath;
    /* NDIS_CONFIG_FLAG_FILTER_INSTANCE_CONFIGURATION names a filter module's
     * instance key and has no meaning for a miniport handle: Windows opens
     * the adapter's or the driver's key with it set, and Windows 7's own
     * E1G60I32.SYS sets it from its MiniportInitializeEx (record 0112,
     * section 3.11). A flag WDK 7.1 does not define is refused. */
    if (input->Flags & ~(WKN6_U32)WK6_CONFIG_FILTER_INSTANCE) {
        if (provider->Trace) provider->Trace("NdisOpenConfigurationEx flags refused", WKN6_STATUS_NOT_SUPPORTED);
        releaseOwner(&owner);
        return WKN6_STATUS_NOT_SUPPORTED;
    }
    if (provider->OpenConfiguration && provider->CloseConfiguration) {
        status = provider->OpenConfiguration(owner.Driver, owner.Adapter, &lower);
        if (status == WKN6_STATUS_SUCCESS) status = Wk6AdoptConfiguration(provider, lower, result);
    }
    releaseOwner(&owner);
    return status;
}

WK6_LIBRARY WK6_CONFIGURATION *Wk6ReferenceConfiguration(PVOID handle)
{
    WK6_CONFIGURATION *config;
    KIRQL irql;
    Wk6Lock(&irql);
    for (config = configurations; config && config != handle; config = config->Next) ;
    if (config && config->Signature == WK6_CONFIGURATION_SIGNATURE) ++config->References;
    else config = NULL;
    Wk6Unlock(irql);
    return config;
}

WK6_LIBRARY VOID Wk6ReleaseConfiguration(WK6_CONFIGURATION *config)
{
    KIRQL irql;
    int release;
    Wk6Lock(&irql);
    release = --config->References == 0;
    Wk6Unlock(irql);
    if (release) {
        config->Provider->CloseConfiguration(config->Lower);
        nblFree(config);
    }
}

WK6_LIBRARY VOID Wk6CloseConfiguration(PVOID handle)
{
    WK6_CONFIGURATION **link, *config;
    KIRQL irql;
    Wk6Lock(&irql);
    for (link = &configurations; *link && *link != handle; link = &(*link)->Next) ;
    config = *link;
    if (config && config->Signature == WK6_CONFIGURATION_SIGNATURE) *link = config->Next;
    else config = NULL;
    Wk6Unlock(irql);
    if (config) Wk6ReleaseConfiguration(config);
}

WK6_LIBRARY PVOID WK6_API NdisAllocateMemoryWithTagPriority(PVOID handle,
    WKN6_U32 length, WKN6_U32 tag, int priority)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(priority);
    return kernel ? kernel->Allocate(length, tag) : NULL;
}

/* Use word operations so the legacy x86 build needs no CRT math helpers. */
typedef union WK6_TIME {
    WKN6_U64 Quad;
    struct { WKN6_U32 Low, High; } Word;
} WK6_TIME;

static WKN6_U64 millisecondsToTicks(WKN6_U32 milliseconds)
{
    WK6_TIME ticks;
    WKN6_U32 low = (milliseconds & 0xffffU) * 10000U;
    WKN6_U32 high = (milliseconds >> 16) * 10000U;
    ticks.Word.Low = low + (high << 16);
    ticks.Word.High = (high >> 16) + (ticks.Word.Low < low);
    return ticks.Quad;
}

WK6_LIBRARY VOID WK6_API NdisGetSystemUpTimeEx(PLARGE_INTEGER uptime)
{
    if (uptime)
        uptime->QuadPart = kernel && kernel->InterruptTime ?
            WkDiagMilliseconds(kernel->InterruptTime()) : 0;
}

typedef struct WK6_DEVICE {
    WKN6_U32 Signature;
    struct WK6_DEVICE *Next;
    const WK6_BENEATH *Provider;
    WK6_DRIVER *Owner;
    PDEVICE_OBJECT Object;
    PVOID Lower;
    WKN6_U32 ExtensionSize;
} WK6_DEVICE;

static WK6_DEVICE *devices;

WK6_LIBRARY WKN6_STATUS WK6_API NdisRegisterDeviceEx(PVOID handle,
    const WK6_DEVICE_ATTRIBUTES *attributes, PDEVICE_OBJECT *object, PVOID *result)
{
    WK6_OWNER owner;
    WK6_DEVICE *device;
    WKN6_STATUS status = WKN6_STATUS_NOT_SUPPORTED;
    size_t bytes;
    KIRQL irql;
    if (!object || !result) return WKN6_STATUS_INVALID_DATA;
    *object = NULL;
    *result = NULL;
    if (!attributes || !object1(&attributes->Header, 0x85,
        WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid)) || !attributes->MajorFunctions)
        return WKN6_STATUS_INVALID_DATA;
    if (!referenceOwner(handle, &owner)) return WKN6_STATUS_INVALID_DATA;
    bytes = WK6_ALIGNED(sizeof(*device)) + attributes->ExtensionSize;
    if (bytes < sizeof(*device)) {
        status = WKN6_STATUS_RESOURCES;
    } else if (owner.Driver->Wrapper && owner.Driver->Beneath->DeregisterDevice &&
        (attributes->DefaultSddl || attributes->ClassGuid ?
         owner.Driver->Beneath->RegisterSecureDevice != NULL :
         owner.Driver->Beneath->RegisterDevice != NULL)) {
        device = nblAlloc(bytes, WK6_NBL_TAG);
        if (!device) status = WKN6_STATUS_RESOURCES;
        else {
            device->Signature = WK6_DEVICE_SIGNATURE;
            device->Provider = owner.Driver->Beneath;
            device->Owner = owner.Driver;
            device->ExtensionSize = attributes->ExtensionSize;
            if (attributes->DefaultSddl || attributes->ClassGuid)
                status = device->Provider->RegisterSecureDevice(owner.Driver->Wrapper,
                    attributes, &device->Object, &device->Lower);
            else
                status = device->Provider->RegisterDevice(owner.Driver->Wrapper,
                    attributes->DeviceName, attributes->SymbolicName, attributes->MajorFunctions,
                    &device->Object, &device->Lower);
            if (status == WKN6_STATUS_SUCCESS) {
                Wk6Lock(&irql);
                if (!owner.Driver->Closing) {
                    device->Next = devices;
                    devices = device;
                } else status = WKN6_STATUS_FAILURE;
                Wk6Unlock(irql);
                if (status == WKN6_STATUS_SUCCESS) {
                    *object = device->Object;
                    *result = device;
                } else device->Provider->DeregisterDevice(device->Lower);
            }
            if (status != WKN6_STATUS_SUCCESS) nblFree(device);
        }
    }
    releaseOwner(&owner);
    return status;
}

WK6_LIBRARY VOID WK6_API NdisDeregisterDeviceEx(PVOID handle)
{
    WK6_DEVICE **link, *device;
    KIRQL irql;
    Wk6Lock(&irql);
    for (link = &devices; *link && *link != handle; link = &(*link)->Next) ;
    device = *link;
    if (device && device->Signature == WK6_DEVICE_SIGNATURE) {
        *link = device->Next;
        ++device->Owner->Refs;
    } else device = NULL;
    Wk6Unlock(irql);
    if (!device) return;
    device->Provider->DeregisterDevice(device->Lower);
    Wk6ReleaseDriver(device->Owner);
    nblFree(device);
}

WK6_LIBRARY PVOID WK6_API NdisGetDeviceReservedExtension(PDEVICE_OBJECT object)
{
    WK6_DEVICE *device;
    PVOID result = NULL;
    KIRQL irql;
    Wk6Lock(&irql);
    for (device = devices; device && device->Object != object; device = device->Next) ;
    if (device && device->ExtensionSize) result = (WKN6_U8 *)device + WK6_ALIGNED(sizeof(*device));
    Wk6Unlock(irql);
    return result;
}

typedef struct WK6_ASYNC {
    struct WK6_ASYNC *Next;
    WK6_OWNER Owner;
    const WK6_KERNEL *Ops;
    PVOID Lower, Finalizer;
    WORK_QUEUE_ITEM FinalizeItem;
    /* Running counts lower deliveries until done; Calls counts admitted
     * image callbacks through their epilogue. Closing withdraws the handle. */
    unsigned Running, Calls;
    int Timer, Closing, RundownSeen, Deferred, Scheduled;
} WK6_ASYNC;

typedef struct WK6_TIMER {
    WK6_ASYNC Async;
    PVOID DefaultContext, Context;
    WK6_TIMER_FUNCTION Function;
    WKN6_U64 Deadline;
    WKN6_U32 Period, Generation, QueuedGeneration, OwedGeneration;
    KEVENT Changed;
    unsigned Waiters;
    int Armed, Wanted, Updating, Owed;
} WK6_TIMER;

typedef struct WK6_WORK {
    WK6_ASYNC Async;
    PVOID Context;
    WK6_WORK_FUNCTION Function;
    unsigned Submitting;
    int Queued;
} WK6_WORK;

static WK6_ASYNC *asyncHandles, *asyncRetiring;

static WK6_ASYNC **asyncLink(WK6_ASYNC **list, PVOID handle)
{
    while (*list && *list != handle) list = &(*list)->Next;
    return list;
}

static WK6_ASYNC *findAsync(PVOID handle, int timer)
{
    WK6_ASYNC *object = *asyncLink(&asyncHandles, handle);
    return object && object->Timer == timer ? object : NULL;
}

static int asyncAdmission(const WK6_ASYNC *object)
{
    const WK6_ADAPTER *a = object->Owner.Adapter;
    return !object->Closing &&
        (a ? a->Lower && !a->HaltImageClosed : !object->Owner.Driver->Closing);
}

static VOID withdrawAsync(WK6_ASYNC **link)
{
    WK6_ASYNC *object = *link;
    *link = object->Next;
    object->Closing = 1;
    if (object->Timer) ((WK6_TIMER *)object)->Wanted = 0;
    object->Next = asyncRetiring;
    asyncRetiring = object;
}

static VOID disposeAsync(WK6_ASYNC *object)
{
    WK6_OWNER owner = object->Owner;
    const WK6_BENEATH *provider = owner.Driver->Beneath;
    if (object->Lower) {
        if (object->Timer) object->Ops->FreeTimer(object->Lower);
        else object->Ops->FreeWorkItem(object->Lower);
    }
    if (object->Finalizer) provider->FreeCoreWork(object->Finalizer);
    nblFree(object);
    releaseOwner(&owner);
}

static VOID finalizeAsync(PVOID context)
{
    WK6_ASYNC *object = context;
    KIRQL irql;
    Wk6Lock(&irql);
    *asyncLink(&asyncRetiring, object) = object->Next;
    Wk6Unlock(irql);
    disposeAsync(object);
}

static VOID NTAPI finalizeAsyncItem(PVOID context)
{
    finalizeAsync(context);
}

static int referenceAsyncOwner(PVOID handle, WK6_OWNER *owner)
{
    KIRQL irql;
    int admitted;
    if (!referenceOwner(handle, owner)) return 0;
    /* This reference keeps the same start alive until publication or
     * rollback. A returning initialize cannot reopen the gate under us. */
    Wk6Lock(&irql);
    admitted = !owner->Driver->Closing &&
        (!owner->Adapter || (owner->Adapter->Lower && !owner->Adapter->HaltImageClosed));
    Wk6Unlock(irql);
    if (!admitted) releaseOwner(owner);
    return admitted;
}

static int prepareAsync(WK6_ASYNC *object, WK6_OWNER owner, int timer)
{
    const WK6_BENEATH *provider;
    object->Owner = owner;
    object->Timer = timer;
    object->Ops = kernel;
    provider = object->Owner.Driver->Beneath;
    if (provider->AllocateCoreWork && provider->QueueCoreWork && provider->FreeCoreWork) {
        object->Finalizer = provider->AllocateCoreWork(finalizeAsync, object);
        if (!object->Finalizer) return 0;
    } else {
        ExInitializeWorkItem(&object->FinalizeItem, finalizeAsyncItem, object);
    }
    return 1;
}

static int publishAsync(WK6_ASYNC *object)
{
    KIRQL irql;
    int publish;
    Wk6Lock(&irql);
    publish = asyncAdmission(object) && !object->Owner.Driver->Closing;
    if (publish) {
        object->Next = asyncHandles;
        asyncHandles = object;
    }
    Wk6Unlock(irql);
    return publish;
}

/* With the core lock held, relinquish the adapter only after the lower
 * operation and the last admitted image call have left adapter state. */
static VOID settleAsync(WK6_ASYNC *object, int idle, int operation, int defer, KIRQL *irql)
{
    WK6_ADAPTER *a = object->Owner.Adapter;
    const WK6_BENEATH *provider;
    if (!object->Closing) return;
    if (defer || !idle || *irql != PASSIVE_LEVEL) object->Deferred = 1;
    defer = object->Deferred;
    if (a && a->AsyncRundown && !operation && !object->Calls && (!idle || defer)) {
        ++object->Owner.Driver->Refs;
        object->Owner.Adapter = NULL;
        --a->Refs;
        Wk6ChangedLocked(a);
    }
    if (!idle || object->Scheduled) return;
    object->Scheduled = 1;
    /* A queued finalizer can sit behind initialize on the same worker.
     * Leave it visible for the ownership handoff until it starts. */
    if (!defer) *asyncLink(&asyncRetiring, object) = object->Next;
    provider = object->Owner.Driver->Beneath;
    Wk6Unlock(*irql);
    if (!defer) disposeAsync(object);
    else if (object->Finalizer) provider->QueueCoreWork(object->Finalizer);
    else ExQueueWorkItem(&object->FinalizeItem, DelayedWorkQueue);
    Wk6Lock(irql);
}

static VOID settleTimer(WK6_TIMER *timer, int defer, KIRQL *irql)
{
    settleAsync(&timer->Async, !timer->Armed && !timer->Async.Running &&
        !timer->Waiters && !timer->Updating, timer->Updating, defer, irql);
}

static VOID settleWork(WK6_WORK *work, int defer, KIRQL *irql)
{
    settleAsync(&work->Async, !work->Queued && !work->Async.Running &&
        !work->Submitting, work->Submitting != 0, defer, irql);
}

/* The updater serializes lower operations across unlocked provider calls.
 * Only the cancel that marked an arm owed can try to remove it. */
static BOOLEAN updateTimer(WK6_TIMER *timer, KIRQL *irql, int cancelOwed)
{
    const WK6_KERNEL *ops = timer->Async.Ops;
    WKN6_U64 now, ticks, ms;
    BOOLEAN cancelled = FALSE, owedRemoved = FALSE;
    int removed, ownCancel = cancelOwed;
    if (timer->Updating) return FALSE;
    timer->Updating = 1;
    for (;;) {
        if (!asyncAdmission(&timer->Async)) timer->Wanted = 0;
        if (timer->Armed) {
            if (timer->Wanted && timer->QueuedGeneration == timer->Generation) break;
            if (timer->Owed && timer->OwedGeneration == timer->QueuedGeneration &&
                !cancelOwed) break;
            Wk6Unlock(*irql);
            removed = ops->CancelTimer(timer->Async.Lower);
            Wk6Lock(irql);
            if (cancelOwed) {
                owedRemoved = removed != 0;
                cancelOwed = 0;
            }
            if (removed) {
                if (timer->Owed && timer->OwedGeneration == timer->QueuedGeneration)
                    timer->Owed = 0;
                timer->Armed = 0;
                cancelled = TRUE;
            } else if (timer->Armed) break;
        } else {
            if (!timer->Wanted || timer->Async.Running || timer->Waiters) break;
            Wk6Unlock(*irql);
            now = ops->InterruptTime();
            Wk6Lock(irql);
            if (!asyncAdmission(&timer->Async) || !timer->Wanted ||
                timer->Async.Running || timer->Waiters) break;
            ticks = timer->Deadline > now ? timer->Deadline - now : 0;
            ms = ticks > (WKN6_U64)0x7fffffffU * 10000U ?
                0x7fffffffU : WkDiagMilliseconds(ticks + 9999);
            timer->Armed = 1;
            timer->QueuedGeneration = timer->Generation;
            Wk6Unlock(*irql);
            ops->SetTimer(timer->Async.Lower, (WKN6_U32)ms);
            Wk6Lock(irql);
        }
    }
    timer->Updating = 0;
    if (timer->Waiters) KeSetEvent(&timer->Changed, IO_NO_INCREMENT, FALSE);
    return ownCancel ? owedRemoved : cancelled;
}

static VOID timerFired(PVOID context)
{
    WK6_TIMER *timer = context;
    WK6_ASYNC *object = &timer->Async;
    WKN6_U64 now = object->Ops->InterruptTime();
    KIRQL irql;
    PVOID argument = NULL;
    WK6_TIMER_FUNCTION function = NULL;
    int due, owed, open;
    Wk6Lock(&irql);
    ++object->Running;
    timer->Armed = 0;
    owed = timer->Owed && timer->QueuedGeneration == timer->OwedGeneration;
    if (owed) timer->Owed = 0;
    open = asyncAdmission(object);
    if (!open) timer->Wanted = 0;
    due = timer->Wanted && timer->QueuedGeneration == timer->Generation &&
        now >= timer->Deadline;
    /* An owed firing takes the latest context but leaves a later set's
     * deadline and period alone. Closing still gates image entry. */
    if (open && (due || owed)) {
        function = timer->Function;
        ++object->Calls;
        if (object->Owner.Adapter) ++object->Owner.Adapter->Calls;
        argument = timer->Context;
        if (due) {
            if (timer->Period) timer->Deadline = now + millisecondsToTicks(timer->Period);
            else timer->Wanted = 0;
        }
    }
    Wk6Unlock(irql);
    if (function) {
        WK6_TRACE_COUNT(0);
        function(NULL, argument, NULL, NULL);
        Wk6Lock(&irql);
        if (object->Owner.Adapter) {
            --object->Owner.Adapter->Calls;
            Wk6ChangedLocked(object->Owner.Adapter);
        }
        --object->Calls;
        settleTimer(timer, 1, &irql);
        Wk6Unlock(irql);
    }
}

static VOID timerDelivered(PVOID context)
{
    WK6_TIMER *timer = context;
    KIRQL irql;
    Wk6Lock(&irql);
    --timer->Async.Running;
    updateTimer(timer, &irql, 0);
    settleTimer(timer, 1, &irql);
    Wk6Unlock(irql);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisAllocateTimerObject(PVOID handle,
    const WK6_TIMER_CHARACTERISTICS *chars, PVOID *result)
{
    WK6_TIMER *timer;
    WK6_OWNER owner;
    WKN6_STATUS status;
    if (!result) return WKN6_STATUS_INVALID_DATA;
    *result = NULL;
    if (!chars || !object1(&chars->Header, 0x97, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext)) ||
        !chars->TimerFunction) return WKN6_STATUS_INVALID_DATA;
    if (!kernel || !kernel->AllocateTimer || !kernel->SetTimer || !kernel->CancelTimer ||
        !kernel->FreeTimer || !kernel->SystemTime || !kernel->InterruptTime)
        return WKN6_STATUS_NOT_SUPPORTED;
    if (!referenceAsyncOwner(handle, &owner)) return WKN6_STATUS_INVALID_DATA;
    timer = nblAlloc(sizeof(*timer), chars->AllocationTag);
    if (!timer) {
        releaseOwner(&owner);
        return WKN6_STATUS_RESOURCES;
    }
    status = WKN6_STATUS_RESOURCES;
    if (prepareAsync(&timer->Async, owner, 1)) {
        timer->Function = chars->TimerFunction;
        timer->DefaultContext = chars->FunctionContext;
        KeInitializeEvent(&timer->Changed, NotificationEvent, FALSE);
        timer->Async.Lower = timer->Async.Ops->AllocateTimer(timerFired, timerDelivered, timer);
        if (timer->Async.Lower) {
            if (publishAsync(&timer->Async)) {
                *result = timer;
                return WKN6_STATUS_SUCCESS;
            }
            status = WKN6_STATUS_FAILURE;
        }
    }
    disposeAsync(&timer->Async);
    return status;
}

WK6_LIBRARY BOOLEAN WK6_API NdisSetTimerObject(PVOID handle,
    LARGE_INTEGER due, LONG period, PVOID context)
{
    WK6_TIMER *timer;
    WKN6_U64 now, ticks, absolute;
    BOOLEAN wasQueued = FALSE;
    KIRQL irql;
    if (period < 0 || !kernel || !kernel->InterruptTime || !kernel->SystemTime) return FALSE;
    if (due.QuadPart < 0) ticks = 0 - (WKN6_U64)due.QuadPart;
    else {
        absolute = (WKN6_U64)due.QuadPart;
        now = kernel->SystemTime();
        ticks = absolute > now ? absolute - now : 0;
    }
    now = kernel->InterruptTime();
    Wk6Lock(&irql);
    timer = (WK6_TIMER *)findAsync(handle, 1);
    if (timer && asyncAdmission(&timer->Async)) {
        timer->Deadline = ticks > (WKN6_U64)-1 - now ? (WKN6_U64)-1 : now + ticks;
        timer->Context = context ? context : timer->DefaultContext;
        timer->Period = (WKN6_U32)period;
        ++timer->Generation;
        timer->Wanted = 1;
        WK6_TRACE_PAIR_FIRST(64, "timer set timer=", (ULONG_PTR)timer, "period=", period);
        wasQueued = updateTimer(timer, &irql, 0);
        settleTimer(timer, 0, &irql);
    }
    Wk6Unlock(irql);
    return wasQueued;
}

/* TRUE: the pending firing was withdrawn and its callback will not run.
 * FALSE: nothing was pending, or the lower timer had already expired; that
 * firing is then owed and its callback still runs once (an image such as
 * the Intel 4965AGN's counts on it in its halt), unless the timer is freed
 * or the image's callbacks close first. A set still waiting for a running
 * callback to retire is pending without a lower arm and is withdrawn. */
WK6_LIBRARY BOOLEAN WK6_API NdisCancelTimerObject(PVOID handle)
{
    WK6_TIMER *timer;
    BOOLEAN cancelled = FALSE;
    KIRQL irql;
    int pending, lowerArm, periodic;
    Wk6Lock(&irql);
    timer = (WK6_TIMER *)findAsync(handle, 1);
    if (timer && (!timer->Period || irql == PASSIVE_LEVEL)) {
        /* Decided once: a set while the lock is dropped can change Period. */
        periodic = timer->Period != 0;
        pending = timer->Wanted;
        lowerArm = pending && timer->Armed && timer->QueuedGeneration == timer->Generation;
        timer->Wanted = 0;
        if (lowerArm) {
            timer->Owed = 1;
            timer->OwedGeneration = timer->QueuedGeneration;
        }
        if (periodic) ++timer->Waiters;
        cancelled = updateTimer(timer, &irql, lowerArm);
        cancelled = pending && (!lowerArm || cancelled);
        if (periodic) {
            while (timer->Async.Running || timer->Armed || timer->Updating) {
                KeClearEvent(&timer->Changed);
                Wk6Unlock(irql);
                KeWaitForSingleObject(&timer->Changed, Executive, KernelMode, FALSE, NULL);
                Wk6Lock(&irql);
            }
            if (!--timer->Waiters) updateTimer(timer, &irql, 0);
        }
        settleTimer(timer, 0, &irql);
    }
    Wk6Unlock(irql);
    return cancelled;
}

static VOID retireAsync(WK6_ASYNC *object, KIRQL *irql)
{
    if (object->Timer) {
        WK6_TIMER *timer = (WK6_TIMER *)object;
        updateTimer(timer, irql, 0);
        settleTimer(timer, 0, irql);
    } else settleWork((WK6_WORK *)object, 0, irql);
}

static VOID freeAsync(PVOID handle, int timer)
{
    WK6_ASYNC **link, *object;
    KIRQL irql;
    Wk6Lock(&irql);
    link = asyncLink(&asyncHandles, handle);
    object = *link;
    if (object && object->Timer == timer) {
        withdrawAsync(link);
        retireAsync(object, &irql);
    }
    Wk6Unlock(irql);
}

WK6_LIBRARY VOID WK6_API NdisFreeTimerObject(PVOID handle)
{
    freeAsync(handle, 1);
}

static VOID runWork(PVOID context)
{
    WK6_WORK *work = context;
    WK6_ASYNC *object = &work->Async;
    WK6_WORK_FUNCTION function;
    PVOID argument;
    KIRQL irql;
    Wk6Lock(&irql);
    function = asyncAdmission(object) ? work->Function : NULL;
    if (function) {
        ++object->Calls;
        if (object->Owner.Adapter) ++object->Owner.Adapter->Calls;
    }
    argument = work->Context;
    work->Queued = 0;
    ++object->Running;
    Wk6Unlock(irql);
    if (function) {
        WK6_TRACE_COUNT(1);
        function(argument, work);
        Wk6Lock(&irql);
        if (object->Owner.Adapter) {
            --object->Owner.Adapter->Calls;
            Wk6ChangedLocked(object->Owner.Adapter);
        }
        --object->Calls;
        settleWork(work, 1, &irql);
        Wk6Unlock(irql);
    }
}

static VOID workDelivered(PVOID context)
{
    WK6_WORK *work = context;
    KIRQL irql;
    Wk6Lock(&irql);
    --work->Async.Running;
    settleWork(work, 1, &irql);
    Wk6Unlock(irql);
}

WK6_LIBRARY PVOID WK6_API NdisAllocateIoWorkItem(PVOID handle)
{
    WK6_WORK *work;
    WK6_OWNER owner;
    PDEVICE_OBJECT device = NULL;
    const WK6_BENEATH *provider;
    if (!kernel || !kernel->AllocateWorkItem || !kernel->QueueWorkItem || !kernel->FreeWorkItem)
        return NULL;
    if (!referenceAsyncOwner(handle, &owner)) return NULL;
    work = nblAlloc(sizeof(*work), WK6_NBL_TAG);
    if (!work) {
        releaseOwner(&owner);
        return NULL;
    }
    if (prepareAsync(&work->Async, owner, 0)) {
        provider = work->Async.Owner.Driver->Beneath;
        if (provider->WorkDevice)
            device = provider->WorkDevice(work->Async.Owner.Driver, work->Async.Owner.Adapter);
        if (device || provider->WorkWithoutDevice)
            work->Async.Lower = work->Async.Ops->AllocateWorkItem(device);
        if (work->Async.Lower && publishAsync(&work->Async)) return work;
    }
    disposeAsync(&work->Async);
    return NULL;
}

WK6_LIBRARY VOID WK6_API NdisQueueIoWorkItem(PVOID handle, WK6_WORK_FUNCTION function,
    PVOID context)
{
    WK6_WORK *work;
    KIRQL irql;
    if (!function) return;
    Wk6Lock(&irql);
    work = (WK6_WORK *)findAsync(handle, 0);
    if (work && asyncAdmission(&work->Async) && !work->Queued) {
        work->Queued = 1;
        ++work->Submitting;
        work->Function = function;
        work->Context = context;
        Wk6Unlock(irql);
        work->Async.Ops->QueueWorkItem(work->Async.Lower, runWork, workDelivered, work);
        Wk6Lock(&irql);
        --work->Submitting;
        settleWork(work, 0, &irql);
    }
    Wk6Unlock(irql);
}

WK6_LIBRARY VOID WK6_API NdisFreeIoWorkItem(PVOID handle)
{
    freeAsync(handle, 0);
}

/* Called with the handle withdrawn and the core lock held at passive
 * level. Normal halt still leaves withdrawal of live handles to the image. */
WK6_LIBRARY VOID Wk6RundownAdapterAsync(WK6_ADAPTER *a, KIRQL *irql)
{
    WK6_ASYNC **link, *object;
    a->HaltImageClosed = TRUE;
    a->AsyncRundown = TRUE;
    if (!a->Initialized) {
        for (link = &asyncHandles; (object = *link) != NULL; ) {
            if (object->Owner.Adapter == a) withdrawAsync(link);
            else link = &object->Next;
        }
    }
    for (;;) {
        for (object = asyncRetiring; object; object = object->Next)
            if (object->Owner.Adapter == a && !object->RundownSeen) break;
        if (!object) break;
        object->RundownSeen = 1;
        retireAsync(object, irql);
    }
}

VOID Wk6DrainDriverTimers(WK6_DRIVER *driver)
{
    WK6_ASYNC **link, *object;
    KIRQL irql;
    Wk6Lock(&irql);
    for (;;) {
        for (link = &asyncHandles; (object = *link) != NULL; link = &object->Next)
            if (object->Owner.Driver == driver && !object->Owner.Adapter) break;
        if (!object) break;
        withdrawAsync(link);
        retireAsync(object, &irql);
    }
    Wk6Unlock(irql);
}


WK6_LIBRARY VOID Wk6DrainDriverObjects(WK6_DRIVER *driver)
{
    WK6_DEVICE *device;
    KIRQL irql;
    Wk6DrainDriverTimers(driver);
    for (;;) {
        Wk6Lock(&irql);
        for (device = devices; device && device->Owner != driver; device = device->Next) ;
        Wk6Unlock(irql);
        if (!device) break;
        NdisDeregisterDeviceEx(device);
    }
}

/* One side of NdisCopyFromNetBufferToNetBuffer: where the next byte of a
 * NET_BUFFER's data space is, and how many remain in its MDL and in all. */
typedef struct WK6_NB_CURSOR {
    PVOID Mdl;                         /* next MDL to load */
    const WKN6_U8 *Data;
    WKN6_U32 InMdl, Remaining;
} WK6_NB_CURSOR;

/* Moves to the next MDL that still holds data; 0 when an MDL that must be
 * read has no system mapping. */
static int nbCursorLoad(WK6_NB_CURSOR *c, WKN6_U32 skip)
{
    PVOID next;
    const WKN6_U8 *data;
    WKN6_U32 bytes;
    while (c->Remaining && c->Mdl) {
        if (!kernel->DescribeMdl(c->Mdl, &next, NULL, &bytes)) return 0;
        if (skip < bytes) {
            data = NULL;
            if (!kernel->DescribeMdl(c->Mdl, &next, &data, &bytes) || !data) return 0;
            c->Data = data + skip;
            c->InMdl = bytes - skip;
            c->Mdl = next;
            return 1;
        }
        skip -= bytes;
        c->Mdl = next;
    }
    c->Remaining = 0;
    return 1;
}

static int nbCursorStart(WK6_NB_CURSOR *c, WKN6_NET_BUFFER *nb, WKN6_U32 offset)
{
    c->Mdl = nb->CurrentMdl;
    c->Remaining = offset < nb->DataLength ? nb->DataLength - offset : 0;
    if (nb->CurrentMdlOffset > (WKN6_U32)~0UL - offset) return 0;
    return nbCursorLoad(c, nb->CurrentMdlOffset + offset);
}

static int nbCursorAdvance(WK6_NB_CURSOR *c, WKN6_U32 bytes)
{
    c->Remaining -= bytes;
    c->InMdl -= bytes;
    c->Data += bytes;
    if (c->InMdl || !c->Remaining) return 1;
    return nbCursorLoad(c, 0);
}

/* WDK 7.1 ndis.h, NDIS 6.1 and later, IRQL <= DISPATCH_LEVEL: copies at most
 * BytesToCopy from the source's data space at SourceOffset into the
 * destination's at DestinationOffset, as far as both data spaces reach;
 * BytesCopied says how far. A source or destination MDL without a system
 * mapping ends the copy with NDIS_STATUS_RESOURCES (record 0118, for the
 * Intel 4965 driver netw5v32.sys). */
WK6_LIBRARY WKN6_STATUS WK6_API NdisCopyFromNetBufferToNetBuffer(WKN6_NET_BUFFER *destination,
    WKN6_U32 destinationOffset, WKN6_U32 bytesToCopy, WKN6_NET_BUFFER *source,
    WKN6_U32 sourceOffset, WKN6_U32 *bytesCopied)
{
    WK6_NB_CURSOR to, from;
    WKN6_U32 done = 0, step, i;
    WKN6_STATUS status = WKN6_STATUS_SUCCESS;
    if (bytesCopied) *bytesCopied = 0;
    if (!destination || !source || !bytesCopied || !kernel) return WKN6_STATUS_FAILURE;
    /* Nothing to copy, or a data space with nothing after its offset: no
     * MDL is looked at. */
    if (!bytesToCopy || destinationOffset >= destination->DataLength || sourceOffset >= source->DataLength)
        return WKN6_STATUS_SUCCESS;
    if (!nbCursorStart(&to, destination, destinationOffset) || !nbCursorStart(&from, source, sourceOffset))
        return WKN6_STATUS_RESOURCES;
    while (done < bytesToCopy && to.Remaining && from.Remaining) {
        step = bytesToCopy - done;
        if (step > to.InMdl) step = to.InMdl;
        if (step > from.InMdl) step = from.InMdl;
        if (step > to.Remaining) step = to.Remaining;
        if (step > from.Remaining) step = from.Remaining;
        for (i = 0; i < step; ++i) ((WKN6_U8 *)to.Data)[i] = from.Data[i];
        done += step;
        /* Nothing more is read once the count or either data space ends. */
        if (done == bytesToCopy || step == to.Remaining || step == from.Remaining) break;
        if (!nbCursorAdvance(&to, step) || !nbCursorAdvance(&from, step)) {
            status = WKN6_STATUS_RESOURCES;
            break;
        }
    }
    *bytesCopied = done;
    return status;
}

/* WDK 7.1 ndis.h, NDIS 6.0 and later, IRQL <= DISPATCH_LEVEL: the first
 * BytesNeeded bytes of the NET_BUFFER's data. Where they lie in the current
 * MDL and the address meets the alignment (AlignMultiple a power of two, the
 * address AlignOffset past a multiple of it; 0 or 1 asks no alignment), a
 * pointer into the MDL; otherwise they are copied into Storage and Storage is
 * returned, or NULL with no Storage. NULL as well where the data space is
 * shorter than BytesNeeded, for no bytes, and where an MDL to be read has no
 * system mapping (record 0119, section 4.3: LANWIN6.SYS). */
WK6_LIBRARY PVOID WK6_API NdisGetDataBuffer(WKN6_NET_BUFFER *netBuffer, WKN6_U32 bytesNeeded,
    PVOID storage, WKN6_U32 alignMultiple, WKN6_U32 alignOffset)
{
    WK6_NB_CURSOR c;
    WKN6_U32 done = 0, step, i, mask = alignMultiple ? alignMultiple - 1 : 0;
    if (!netBuffer || !kernel || !bytesNeeded || bytesNeeded > netBuffer->DataLength) return NULL;
    if (!nbCursorStart(&c, netBuffer, 0) || !c.Remaining) return NULL;
    if (c.InMdl >= bytesNeeded && ((WKN6_U32)(ULONG_PTR)c.Data & mask) == (alignOffset & mask))
        return (PVOID)c.Data;
    if (!storage) return NULL;
    for (;;) {
        step = bytesNeeded - done;
        if (step > c.InMdl) step = c.InMdl;
        for (i = 0; i < step; ++i) ((WKN6_U8 *)storage)[done + i] = c.Data[i];
        done += step;
        if (done == bytesNeeded) return storage;
        if (!nbCursorAdvance(&c, step) || !c.InMdl) return NULL;
    }
}

#ifndef WK6_PCI_HW
/* A route that serves no PCI adapter (record 0112 serves them on route A in
 * wkn6hw.c): the hardware names bind and answer as a USB adapter's. */
WK6_LIBRARY WKN6_U32 WK6_API NdisMGetBusData(PVOID handle, WKN6_U32 space,
    WKN6_U32 offset, PVOID data, WKN6_U32 length)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(space);
    WK6_UNUSED(offset);
    WK6_UNUSED(data);
    WK6_UNUSED(length);
    return 0;
}

WK6_LIBRARY WKN6_U32 WK6_API NdisMSetBusData(PVOID handle, WKN6_U32 space,
    WKN6_U32 offset, PVOID data, WKN6_U32 length)
{
    return NdisMGetBusData(handle, space, offset, data, length);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterScatterGatherDma(PVOID handle,
    PVOID description, PVOID *result)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(description);
    if (result) *result = NULL;
    return WKN6_STATUS_NOT_SUPPORTED;
}

WK6_LIBRARY VOID WK6_API NdisMDeregisterScatterGatherDma(PVOID handle)
{
    WK6_UNUSED(handle);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocateNetBufferSGList(PVOID handle,
    WKN6_NET_BUFFER *nb, PVOID context, WKN6_U32 flags, PVOID buffer, WKN6_U32 size)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(nb);
    WK6_UNUSED(context);
    WK6_UNUSED(flags);
    WK6_UNUSED(buffer);
    WK6_UNUSED(size);
    return WKN6_STATUS_NOT_SUPPORTED;
}

WK6_LIBRARY VOID WK6_API NdisMFreeNetBufferSGList(PVOID handle, PVOID list, WKN6_NET_BUFFER *nb)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(list);
    WK6_UNUSED(nb);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisBuildScatterGatherList(PVOID handle, WK6_RAW_SG_PARAMETERS *parameters)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(parameters);
    return WKN6_STATUS_NOT_SUPPORTED;
}

WK6_LIBRARY VOID WK6_API NdisFreeScatterGatherList(PVOID handle, PSCATTER_GATHER_LIST list, BOOLEAN write)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(list);
    WK6_UNUSED(write);
}

/* Record 0149: no registration can exist here, so no request is taken;
 * NDIS_STATUS_FAILURE is the refusal a caller reads as "no callback". */
WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocateSharedMemoryAsync(PVOID handle, ULONG bytes,
    BOOLEAN cached, PVOID context)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(bytes);
    WK6_UNUSED(cached);
    WK6_UNUSED(context);
    return WKN6_STATUS_FAILURE;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterInterruptEx(PVOID handle,
    PVOID context, PVOID description, PVOID *result)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(context);
    WK6_UNUSED(description);
    if (result) *result = NULL;
    return WKN6_STATUS_NOT_SUPPORTED;
}

WK6_LIBRARY VOID WK6_API NdisMDeregisterInterruptEx(PVOID handle)
{
    WK6_UNUSED(handle);
}

WK6_LIBRARY BOOLEAN WK6_API NdisMSynchronizeWithInterruptEx(PVOID handle,
    WKN6_U32 messageId, PVOID callback, PVOID context)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(messageId);
    WK6_UNUSED(callback);
    WK6_UNUSED(context);
    return FALSE;
}

WK6_LIBRARY ULONG_PTR WK6_API NdisMQueueDpcEx(PVOID handle, WKN6_U32 messageId,
    PVOID affinity, PVOID context)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(messageId);
    WK6_UNUSED(affinity);
    WK6_UNUSED(context);
    return 0;
}

WK6_LIBRARY WKN6_U32 WK6_API NdisMQueueDpc(PVOID handle, WKN6_U32 messageId,
    WKN6_U32 mask, PVOID context)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(messageId);
    WK6_UNUSED(mask);
    WK6_UNUSED(context);
    return 0;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterIoPortRange(PVOID *offset, PVOID handle, UINT port, UINT count)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(port);
    WK6_UNUSED(count);
    if (offset) *offset = NULL;
    return WKN6_STATUS_RESOURCES;
}

WK6_LIBRARY VOID WK6_API NdisMDeregisterIoPortRange(PVOID handle, UINT port, UINT count, PVOID offset)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(port);
    WK6_UNUSED(count);
    WK6_UNUSED(offset);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMMapIoSpace(PVOID *address, PVOID handle,
    PHYSICAL_ADDRESS physical, UINT length)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(physical);
    WK6_UNUSED(length);
    if (address) *address = NULL;
    return WKN6_STATUS_RESOURCES;
}

WK6_LIBRARY PVOID WK6_API NdisAllocateRWLock(PVOID handle)
{
    WK6_UNUSED(handle);
    return NULL;
}

WK6_LIBRARY VOID WK6_API NdisFreeRWLock(PVOID lock) { WK6_UNUSED(lock); }

WK6_LIBRARY VOID WK6_API NdisAcquireRWLockRead(PVOID lock, PVOID state, UCHAR flags)
{
    WK6_UNUSED(lock);
    WK6_UNUSED(state);
    WK6_UNUSED(flags);
}

WK6_LIBRARY VOID WK6_API NdisAcquireRWLockWrite(PVOID lock, PVOID state, UCHAR flags)
{
    WK6_UNUSED(lock);
    WK6_UNUSED(state);
    WK6_UNUSED(flags);
}

WK6_LIBRARY VOID WK6_API NdisReleaseRWLock(PVOID lock, PVOID state)
{
    WK6_UNUSED(lock);
    WK6_UNUSED(state);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisGetProcessorInformationEx(PVOID handle, PVOID info, SIZE_T *size)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(info);
    WK6_UNUSED(size);
    return WKN6_STATUS_NOT_SUPPORTED;
}

/* Record 0119, easy-names amendment: without the hardware code, one processor. */
WK6_LIBRARY ULONG Wk6CpuCount(void) { return 1; }
WK6_LIBRARY ULONG Wk6CpuIndex(void) { return 0; }

WK6_LIBRARY VOID Wk6CpuPlace(ULONG index, ULONG *socket, ULONG *core, ULONG *thread)
{
    WK6_UNUSED(index);
    *socket = *core = *thread = 0;
}

WK6_LIBRARY VOID Wk6CpuSummary(ULONG *summary)
{
    summary[0] = 0;                      /* NdisProcessorVendorUnknown */
    summary[1] = summary[2] = summary[3] = summary[4] = 1;
}

WK6_LIBRARY BOOLEAN Wk6SetPeriodicKernelTimer(PVOID timer, UINT milliseconds)
{
    WK6_UNUSED(timer);
    WK6_UNUSED(milliseconds);
    return FALSE;
}
#endif

/* Record 0119, processor-counts amendment */
#ifndef WK6_PCI_HW
WK6_LIBRARY ULONG Wk6CountsProcessorIndex(void) { return 0; }
#endif

static WKN6_U32 processorCountTicks(WKN6_U64 interruptTime, WKN6_U32 increment)
{
    WK6_TIME time;
    WKN6_U32 remainder, quotient = 0;
    unsigned i;

    /* The high word contributes only its remainder to the low quotient.
     * The increment is below 2^31, so shifting the remainder fits in 32 bits. */
    time.Quad = interruptTime;
    remainder = time.Word.High % increment;
    for (i = 0; i < 32; ++i) {
        remainder = (remainder << 1) | (time.Word.Low >> 31);
        time.Word.Low <<= 1;
        quotient <<= 1;
        if (remainder >= increment) {
            remainder -= increment;
            quotient |= 1;
        }
    }
    return quotient;
}

WK6_LIBRARY VOID Wk6ReadProcessorCounts(WK6_PROCESSOR_COUNTS routine, ULONG increment,
    PULONG idle, PULONG total, PULONG index)
{
    ULONG idleTicks, totalTicks, processor;
    if (!idle && !total && !index) return;
    if (routine) {
        /* Native routines require all three outputs. */
        routine(&idleTicks, &totalTicks, &processor);
    } else {
        if (!increment || increment > 0x7fffffffU) increment = 156250;
        totalTicks = kernel && kernel->InterruptTime ?
            processorCountTicks(kernel->InterruptTime(), increment) : 0;
        idleTicks = totalTicks;
        processor = Wk6CountsProcessorIndex();
    }
    if (idle) *idle = idleTicks;
    if (total) *total = totalTicks;
    if (index) *index = processor;
}

WK6_LIBRARY VOID WK6_API NdisMIdleNotificationCompleteEx(PVOID handle, WKN6_STATUS status)
{
    /* No idle operation was issued, so there is no power transition to finish. */
    WK6_UNUSED(handle);
    WK6_UNUSED(status);
}

WK6_LIBRARY VOID WK6_API NdisMIdleNotificationComplete(PVOID handle)
{
    NdisMIdleNotificationCompleteEx(handle, WKN6_STATUS_SUCCESS);
}

WK6_LIBRARY VOID WK6_API NdisMIdleNotificationConfirm(PVOID handle, WKN6_U32 powerState)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(powerState);
}

/* ------------------------------------------------------------ record 0119, easy-names amendment */

/* Miniport-callable NDIS 6 names over the layer's own state, the same on
 * every route that carries this file (WDK 7.1 ndis.h and ntddndis.h). The
 * layer runs every system as one processor group, group 0, its processors
 * numbered from 0 without gaps (Wk6CpuCount). */
#define WK6_PROCS_PER_GROUP (sizeof(PVOID) * 8)    /* MAXIMUM_PROC_PER_GROUP: 32 on x86, 64 on x64 */
#define WK6_INVALID_PROCESSOR_INDEX 0xffffffffUL   /* INVALID_PROCESSOR_INDEX */

/* NDIS_SYSTEM_PROCESSOR_INFO, revision 1 (NDIS 6.0). */
typedef struct WK6_CPU_INFO_60 {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags, ProcessorVendor, NumPhysicalPackages, NumCores, NumCoresPerPhysicalPackage;
    WKN6_U32 MaxHyperThreadingCpusPerCore, RssBaseCpu, RssCpuCount;
    WKN6_U8 *RssProcessors;
    struct { WKN6_U32 CpuNumber, PhysicalPackageId, CoreId, HyperThreadID; } CpuInfo[WK6_PROCS_PER_GROUP];
} WK6_CPU_INFO_60;

/* NDIS_RSS_PROCESSOR_INFO and NDIS_RSS_PROCESSOR, revision 1 (NDIS 6.20). */
typedef struct WK6_RSS_INFO {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags;
    WKN6_U32 RssBaseProcessor;           /* PROCESSOR_NUMBER */
    WKN6_U32 MaxNumRssProcessors;
    WKN6_U16 PreferredNumaNode;
    WKN6_U32 RssProcessorArrayOffset, RssProcessorCount, RssProcessorEntrySize;
} WK6_RSS_INFO;
typedef struct WK6_RSS_ENTRY {
    WKN6_U32 ProcNum;                    /* PROCESSOR_NUMBER */
    WKN6_U16 PreferenceIndex, Reserved;
} WK6_RSS_ENTRY;

/* NDIS_HYPERVISOR_INFO, revision 1 (NDIS 6.20). */
typedef struct WK6_HYPERVISOR_INFO {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags, PartitionType;
} WK6_HYPERVISOR_INFO;

static KAFFINITY cpuMask(ULONG count)
{
    return count >= sizeof(KAFFINITY) * 8 ? ~(KAFFINITY)0 : ((KAFFINITY)1 << count) - 1;
}

static VOID objectHeader(WKN6_OBJECT_HEADER *header, size_t size)
{
    header->Type = WKN6_OBJECT_DEFAULT;
    header->Revision = 1;
    header->Size = (WKN6_U16)size;
}

WK6_LIBRARY USHORT WK6_API NdisActiveGroupCount(void) { return 1; }
WK6_LIBRARY USHORT WK6_API NdisMaxGroupCount(void) { return 1; }

/* No processor is added while the system runs: the maximum is the active count. */
WK6_LIBRARY ULONG WK6_API NdisGroupMaxProcessorCount(USHORT group)
{
    return group ? 0 : Wk6CpuCount();
}

WK6_LIBRARY ULONG WK6_API NdisGroupActiveProcessorCount(USHORT group)
{
    return group ? 0 : Wk6CpuCount();
}

WK6_LIBRARY KAFFINITY WK6_API NdisGroupActiveProcessorMask(USHORT group)
{
    return group ? 0 : cpuMask(Wk6CpuCount());
}

WK6_LIBRARY ULONG WK6_API NdisSystemActiveProcessorCount(KAFFINITY *active)
{
    ULONG count = Wk6CpuCount();
    if (active) *active = cpuMask(count);
    return count;
}

WK6_LIBRARY ULONG WK6_API NdisCurrentGroupAndProcessor(void)
{
    return WK6_PROCESSOR_NUMBER(0, Wk6CpuIndex());
}

WK6_LIBRARY ULONG WK6_API NdisCurrentProcessorIndex(void)
{
    return Wk6CpuIndex();
}

WK6_LIBRARY ULONG WK6_API NdisProcessorNumberToIndex(ULONG number)
{
    ULONG index = (number >> 16) & 0xffU;
    if ((number & 0xffffU) || index >= Wk6CpuCount()) return WK6_INVALID_PROCESSOR_INDEX;
    return index;
}

WK6_LIBRARY NTSTATUS WK6_API NdisProcessorIndexToNumber(ULONG index, ULONG *number)
{
    if (!number || index >= Wk6CpuCount()) return (NTSTATUS)WKN6_STATUS_INVALID_PARAMETER;
    *number = WK6_PROCESSOR_NUMBER(0, index);
    return 0;
}

/* NDIS 6.0's form of NdisGetProcessorInformationEx: the same topology, the
 * receive-side scaling set every processor. RssProcessors is the caller's
 * array of MAXIMUM_PROC_PER_GROUP bytes, filled when given. */
WK6_LIBRARY WKN6_STATUS WK6_API NdisGetProcessorInformation(PVOID handle)
{
    WK6_CPU_INFO_60 *info = handle;
    ULONG summary[5], count = Wk6CpuCount(), i, socket, core, thread;
    WKN6_U8 *rss;
    if (!info) return WKN6_STATUS_INVALID_PARAMETER;
    if (count > WK6_PROCS_PER_GROUP) count = WK6_PROCS_PER_GROUP;
    rss = info->RssProcessors;
    clear(info, sizeof(*info));
    objectHeader(&info->Header, sizeof(*info));
    Wk6CpuSummary(summary);
    info->ProcessorVendor = summary[0];
    info->NumPhysicalPackages = summary[1];
    info->NumCores = summary[2];
    info->NumCoresPerPhysicalPackage = summary[3];
    info->MaxHyperThreadingCpusPerCore = summary[4];
    info->RssBaseCpu = 0;
    info->RssCpuCount = count;
    info->RssProcessors = rss;
    for (i = 0; i < count; ++i) {
        info->CpuInfo[i].CpuNumber = i;
        Wk6CpuPlace(i, &socket, &core, &thread);
        info->CpuInfo[i].PhysicalPackageId = socket;
        info->CpuInfo[i].CoreId = core;
        info->CpuInfo[i].HyperThreadID = thread;
        if (rss) rss[i] = (WKN6_U8)i;
    }
    return WKN6_STATUS_SUCCESS;
}

/* Every processor is offered for receive-side scaling, in order, from one
 * node; the layer itself never scales receives (its lower edge is NDIS 5). */
WK6_LIBRARY WKN6_STATUS WK6_API NdisGetRssProcessorInformation(PVOID handle, PVOID buffer, SIZE_T *size)
{
    WK6_RSS_INFO *info = buffer;
    WK6_RSS_ENTRY *entry;
    ULONG count = Wk6CpuCount(), i;
    SIZE_T needed = sizeof(WK6_RSS_INFO) + (SIZE_T)count * sizeof(WK6_RSS_ENTRY);
    WK6_UNUSED(handle);
    if (!size) return WKN6_STATUS_INVALID_PARAMETER;
    if (!info || *size < needed) {
        *size = needed;
        return WKN6_STATUS_BUFFER_TOO_SHORT;
    }
    clear(info, needed);
    objectHeader(&info->Header, sizeof(*info));
    info->RssBaseProcessor = WK6_PROCESSOR_NUMBER(0, 0);
    info->MaxNumRssProcessors = count;
    info->RssProcessorArrayOffset = sizeof(WK6_RSS_INFO);
    info->RssProcessorCount = count;
    info->RssProcessorEntrySize = sizeof(WK6_RSS_ENTRY);
    entry = (WK6_RSS_ENTRY *)(info + 1);
    for (i = 0; i < count; ++i) entry[i].ProcNum = WK6_PROCESSOR_NUMBER(0, i);
    *size = needed;
    return WKN6_STATUS_SUCCESS;
}

/* The layer does not look for a hypervisor: none reported, partition type
 * NdisHypervisorPartitionTypeUnknown. */
WK6_LIBRARY WKN6_STATUS WK6_API NdisGetHypervisorInfo(PVOID handle)
{
    WK6_HYPERVISOR_INFO *info = handle;
    if (!info) return WKN6_STATUS_INVALID_PARAMETER;
    clear(info, sizeof(*info));
    objectHeader(&info->Header, sizeof(*info));
    return WKN6_STATUS_SUCCESS;
}

/* The pair of NdisAllocateMemoryWithTagPriority, from the same provider. */
WK6_LIBRARY VOID WK6_API NdisFreeMemoryWithTagPriority(PVOID handle, PVOID address, WKN6_U32 tag)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(tag);
    if (address && kernel) kernel->Free(address);
}

/* The tolerance only lets a timer run later; it runs at its due time. */
WK6_LIBRARY BOOLEAN WK6_API NdisSetCoalescableTimerObject(PVOID timer, LARGE_INTEGER due,
    LONG period, PVOID context, ULONG tolerance)
{
    WK6_UNUSED(tolerance);
    return NdisSetTimerObject(timer, due, period, context);
}

WK6_LIBRARY PVOID WK6_API NdisGetPoolFromNetBufferList(WKN6_NET_BUFFER_LIST *list)
{
    return list ? list->NdisPoolHandle : NULL;
}

WK6_LIBRARY PVOID WK6_API NdisGetPoolFromNetBuffer(WKN6_NET_BUFFER *buffer)
{
    return buffer ? buffer->NdisPoolHandle : NULL;
}

/* Hosted pools and translated sends have a default protocol ID of zero. */
#define WK6_PROTOCOL_ID_MASK ((ULONG_PTR)0x0fU)

WK6_LIBRARY UCHAR WK6_API NdisGetNetBufferListProtocolId(WKN6_NET_BUFFER_LIST *list)
{
    return list ? (UCHAR)((ULONG_PTR)list->NetBufferListInfo[WKN6_INFO_FRAME_TYPE] & WK6_PROTOCOL_ID_MASK) : 0;
}

static VOID copyListInfo(WKN6_NET_BUFFER_LIST *dest, WKN6_NET_BUFFER_LIST *source,
    const UCHAR *slots, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i)
        dest->NetBufferListInfo[slots[i]] = source->NetBufferListInfo[slots[i]];
}

WK6_LIBRARY VOID WK6_API NdisCopySendNetBufferListInfo(WKN6_NET_BUFFER_LIST *dest,
    WKN6_NET_BUFFER_LIST *source)
{
    static const UCHAR slots[] = {
        WKN6_INFO_CHECKSUM, WKN6_INFO_IPSEC, WKN6_INFO_LARGE_SEND,
        WKN6_INFO_CLASSIFICATION, WKN6_INFO_VLAN, WKN6_INFO_CANCEL_ID, WK6_INFO_MEDIA_SPECIFIC,
        WKN6_INFO_IPSEC_TUNNEL, WKN6_INFO_IPSEC_HEADER
    };
    UCHAR id = NdisGetNetBufferListProtocolId(source);

    copyListInfo(dest, source, slots, sizeof(slots));
    dest->NetBufferListInfo[WKN6_INFO_FRAME_TYPE] =
        (PVOID)(((ULONG_PTR)dest->NetBufferListInfo[WKN6_INFO_FRAME_TYPE] & ~WK6_PROTOCOL_ID_MASK) | id);
}

WK6_LIBRARY VOID WK6_API NdisCopyReceiveNetBufferListInfo(WKN6_NET_BUFFER_LIST *dest,
    WKN6_NET_BUFFER_LIST *source)
{
    static const UCHAR slots[] = {
        WKN6_INFO_CHECKSUM, WKN6_INFO_IPSEC, WKN6_INFO_LARGE_SEND,
        WKN6_INFO_CLASSIFICATION, WKN6_INFO_VLAN, WK6_INFO_MEDIA_SPECIFIC, WKN6_INFO_FRAME_TYPE,
        WKN6_INFO_HASH_VALUE, WKN6_INFO_HASH_INFO, WKN6_INFO_IPSEC_TUNNEL,
        WKN6_INFO_IPSEC_HEADER, WKN6_INFO_TCP_RECEIVE_BYTES
    };

    copyListInfo(dest, source, slots, sizeof(slots));
}

WK6_LIBRARY PVOID WK6_API NdisGetPacketFromNetBufferList(PVOID handle,
    WKN6_NET_BUFFER_LIST *list)
{
    WK6_UNUSED(handle);
    WK6_UNUSED(list);
    return NULL;
}

typedef struct WK6_OID_CLONE {
    struct WK6_OID_CLONE *Next;
    PVOID SourceHandle;
    WKN6_OID_REQUEST Request;
} WK6_OID_CLONE;

static WK6_OID_CLONE *oidClones;

static int validCloneSource(const WKN6_OID_REQUEST *source)
{
    if (!source || source->Header.Type != WKN6_OBJECT_OID_REQUEST) return 0;
    if (source->Header.Revision == 1) return source->Header.Size >= WKN6_SIZE_OID_REQUEST_1;
    if (source->Header.Revision == 2) return source->Header.Size >= WKN6_SIZE_OID_REQUEST_2;
    return 0;
}

static VOID copyOidFields(WKN6_OID_REQUEST *dest, const WKN6_OID_REQUEST *source)
{
    dest->Header.Type = WKN6_OBJECT_OID_REQUEST;
    dest->Header.Revision = 1;
    dest->Header.Size = WKN6_SIZE_OID_REQUEST_1;
    dest->RequestType = source->RequestType;
    dest->PortNumber = source->PortNumber;
    dest->Timeout = source->Timeout;
    dest->RequestId = source->RequestId;
    dest->RequestHandle = source->RequestHandle;
    dest->SupportedRevision = source->SupportedRevision;

    switch (source->RequestType) {
    case WKN6_REQUEST_QUERY:
    case WKN6_REQUEST_QUERY_STATS:
        dest->Data.Query.Oid = source->Data.Query.Oid;
        dest->Data.Query.InformationBuffer = source->Data.Query.InformationBuffer;
        dest->Data.Query.InformationBufferLength = source->Data.Query.InformationBufferLength;
        dest->Data.Query.BytesWritten = source->Data.Query.BytesWritten;
        dest->Data.Query.BytesNeeded = source->Data.Query.BytesNeeded;
        break;
    case WKN6_REQUEST_SET:
        dest->Data.Set.Oid = source->Data.Set.Oid;
        dest->Data.Set.InformationBuffer = source->Data.Set.InformationBuffer;
        dest->Data.Set.InformationBufferLength = source->Data.Set.InformationBufferLength;
        dest->Data.Set.BytesRead = source->Data.Set.BytesRead;
        dest->Data.Set.BytesNeeded = source->Data.Set.BytesNeeded;
        break;
    case WKN6_REQUEST_METHOD:
        dest->Data.Method.Oid = source->Data.Method.Oid;
        dest->Data.Method.InformationBuffer = source->Data.Method.InformationBuffer;
        dest->Data.Method.InputBufferLength = source->Data.Method.InputBufferLength;
        dest->Data.Method.OutputBufferLength = source->Data.Method.OutputBufferLength;
        dest->Data.Method.MethodId = source->Data.Method.MethodId;
        dest->Data.Method.BytesWritten = source->Data.Method.BytesWritten;
        dest->Data.Method.BytesRead = source->Data.Method.BytesRead;
        dest->Data.Method.BytesNeeded = source->Data.Method.BytesNeeded;
        break;
    }
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisAllocateCloneOidRequest(PVOID handle,
    WKN6_OID_REQUEST *source, WKN6_U32 tag, WKN6_OID_REQUEST **result)
{
    WK6_ADAPTER *adapter;
    WK6_OID_CLONE *clone;
    WKN6_STATUS status = WKN6_STATUS_INVALID_PARAMETER;
    KIRQL irql;

    if (!result) return status;
    *result = NULL;
    adapter = Wk6ReferenceAdapter(handle);
    if (!adapter) return status;
    if (validCloneSource(source) &&
        (source->RequestType == WKN6_REQUEST_QUERY ||
         source->RequestType == WKN6_REQUEST_QUERY_STATS ||
         source->RequestType == WKN6_REQUEST_SET ||
         source->RequestType == WKN6_REQUEST_METHOD)) {
        clone = nblAlloc(sizeof(*clone), tag);
        status = WKN6_STATUS_RESOURCES;
        if (clone) {
            clone->SourceHandle = handle;
            copyOidFields(&clone->Request, source);
            Wk6Lock(&irql);
            clone->Next = oidClones;
            oidClones = clone;
            Wk6Unlock(irql);
            *result = &clone->Request;
            status = WKN6_STATUS_SUCCESS;
        }
    }
    Wk6ReleaseAdapter(adapter);
    return status;
}

WK6_LIBRARY VOID WK6_API NdisFreeCloneOidRequest(PVOID handle, WKN6_OID_REQUEST *request)
{
    WK6_OID_CLONE **link, *clone;
    KIRQL irql;

    if (!request) return;
    /* Compare the original handle by value. The adapter may have gone away. */
    Wk6Lock(&irql);
    for (link = &oidClones; *link; link = &(*link)->Next)
        if (&(*link)->Request == request && (*link)->SourceHandle == handle) break;
    clone = *link;
    if (clone) *link = clone->Next;
    Wk6Unlock(irql);
    nblFree(clone);
}

WK6_LIBRARY WK6_GENERIC_OBJECT *WK6_API NdisAllocateGenericObject(PDRIVER_OBJECT driverObject,
    WKN6_U32 tag, WKN6_U16 size)
{
    WK6_GENERIC_OBJECT *object;
    size_t total = sizeof(*object) + size;

    if (total > 0xffffU) return NULL;
    object = nblAlloc(total, tag);
    if (object) {
        object->Header.Type = 1;
        object->Header.Revision = 1;
        object->Header.Size = (WKN6_U16)total;
        object->DriverObject = driverObject;
    }
    return object;
}

WK6_LIBRARY VOID WK6_API NdisFreeGenericObject(WK6_GENERIC_OBJECT *object)
{
    nblFree(object);
}

/* The pages the data spans, MDL by MDL from the current MDL's offset; the
 * chain is walked through the route's DescribeMdl, as the copy paths walk
 * it, and each MDL's first byte sits at its ByteOffset within a page. */
WK6_LIBRARY ULONG WK6_API NdisQueryNetBufferPhysicalCount(WKN6_NET_BUFFER *buffer)
{
    PVOID mdl, next;
    WKN6_U32 bytes;
    ULONG offset, left, pages = 0;
    if (!buffer || !kernel) return 0;
    mdl = buffer->CurrentMdl;
    offset = buffer->CurrentMdlOffset;
    left = buffer->DataLength;
    while (mdl && left) {
        kernel->DescribeMdl(mdl, &next, NULL, &bytes);
        if (offset < bytes) {
            ULONG take = bytes - offset < left ? bytes - offset : left;
            pages += ADDRESS_AND_SIZE_TO_SPAN_PAGES(
                (ULONG_PTR)MmGetMdlByteOffset((PMDL)mdl) + offset, take);
            left -= take;
            offset = 0;
        } else {
            offset -= bytes;
        }
        mdl = next;
    }
    return pages;
}

/* CurrentMdl and CurrentMdlOffset recomputed from MdlChain and DataOffset:
 * the MDL that holds the data's first byte, or the last MDL when the data
 * starts at its end. */
WK6_LIBRARY VOID WK6_API NdisAdjustNetBufferCurrentMdl(WKN6_NET_BUFFER *buffer)
{
    PVOID mdl, next;
    WKN6_U32 bytes;
    ULONG offset;
    if (!buffer || !buffer->MdlChain || !kernel) return;
    mdl = buffer->MdlChain;
    offset = buffer->DataOffset;
    for (;;) {
        kernel->DescribeMdl(mdl, &next, NULL, &bytes);
        if (!next || offset < bytes) break;
        offset -= bytes;
        mdl = next;
    }
    buffer->CurrentMdl = mdl;
    buffer->CurrentMdlOffset = offset;
}

WK6_LIBRARY VOID WK6_API NdisAdvanceNetBufferListDataStart(WKN6_NET_BUFFER_LIST *list,
    WKN6_U32 bytes, BOOLEAN freeMdls, WK6_FREE_MDL release)
{
    WKN6_NET_BUFFER *buffer;
    if (!list) return;
    for (buffer = list->FirstNetBuffer; buffer; buffer = buffer->Next)
        NdisAdvanceNetBufferDataStart(buffer, bytes, freeMdls, release);
}

/* Each NET_BUFFER in turn; on a refusal those already retreated are
 * advanced back, their new MDLs freed, and the refusal returned. */
WK6_LIBRARY WKN6_STATUS WK6_API NdisRetreatNetBufferListDataStart(WKN6_NET_BUFFER_LIST *list,
    WKN6_U32 bytes, WKN6_U32 backfill, WK6_ALLOCATE_MDL allocate, WK6_FREE_MDL release)
{
    WKN6_NET_BUFFER *buffer, *undo;
    WKN6_STATUS status = WKN6_STATUS_SUCCESS;
    if (!list) return WKN6_STATUS_INVALID_DATA;
    for (buffer = list->FirstNetBuffer; buffer; buffer = buffer->Next) {
        status = NdisRetreatNetBufferDataStart(buffer, bytes, backfill, allocate);
        if (status != WKN6_STATUS_SUCCESS) break;
    }
    if (status != WKN6_STATUS_SUCCESS)
        for (undo = list->FirstNetBuffer; undo != buffer; undo = undo->Next)
            NdisAdvanceNetBufferDataStart(undo, bytes, TRUE, release);
    return status;
}
