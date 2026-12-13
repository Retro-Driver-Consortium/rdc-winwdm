/* The FDDI filter library for Windows Me (ndisfddi.h; design record 0044,
 * section 3.3.4). Rules: the DDK's ffilter.h for the contract and the
 * macro-visible layout; Windows 98 Second Edition's NDIS.VXD, read from
 * its retail file, for the behaviour the header leaves open (the record
 * names each point).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ndisfddi.h"

#ifdef _M_IX86
/* ffilter.h's macro-visible offsets (record 0044, section 3.3.4). */
#define WKFD_AT(type, field) ((unsigned long)&((type *)0)->field)
typedef char WkFdBindingClasses[WKFD_AT(WKFD_BINDING, PacketFilters) == 8 ? 1 : -1];
typedef char WkFdBindingNext[WKFD_AT(WKFD_BINDING, NextOpen) == 0x14 ? 1 : -1];
typedef char WkFdBindingCounts[WKFD_AT(WKFD_BINDING, NumShort) == 0x24 ? 1 : -1];
typedef char WkFdFilterClasses[WKFD_AT(WKFD_FILTER, CombinedPacketFilter) == 0x0C ? 1 : -1];
typedef char WkFdFilterCounts[WKFD_AT(WKFD_FILTER, NumLong) == 0x28 ? 1 : -1];
typedef char WkFdFilterAdapter[WKFD_AT(WKFD_FILTER, AdapterShort) == 0x36 ? 1 : -1];
#endif

static void fdZero(void *p, unsigned long n)
{
    unsigned char *b = p;
    while (n--) *b++ = 0;
}

static void fdCopy(unsigned char *d, const unsigned char *s, unsigned long n)
{
    while (n--) *d++ = *s++;
}

static void *fdAllocate(const WKFD_OPS *ops, unsigned long n)
{
    void *p = ops->Allocate(n);
    if (p) fdZero(p, n);
    return p;
}

static void fdRelease(const WKFD_OPS *ops, void *p, unsigned long n)
{
    if (p) ops->Release(p, n);
}

/* FDDI_COMPARE_NETWORK_ADDRESSES: the first two bytes as a little-endian
 * USHORT, then (long form) the next four as a ULONG. */
static int fdCompare(const unsigned char *a, const unsigned char *b, unsigned length)
{
    unsigned long x = (unsigned long)a[0] | (unsigned long)a[1] << 8;
    unsigned long y = (unsigned long)b[0] | (unsigned long)b[1] << 8;
    if (x != y) return x > y ? 1 : -1;
    if (length == WKFD_SHORT) return 0;
    x = (unsigned long)a[2] | (unsigned long)a[3] << 8 | (unsigned long)a[4] << 16 | (unsigned long)a[5] << 24;
    y = (unsigned long)b[2] | (unsigned long)b[3] << 8 | (unsigned long)b[4] << 16 | (unsigned long)b[5] << 24;
    if (x != y) return x > y ? 1 : -1;
    return 0;
}

static int fdInList(const unsigned char *list, unsigned count, const unsigned char *address, unsigned length)
{
    unsigned low = 0, high = count;
    while (low < high) {
        unsigned mid = low + (high - low) / 2;
        int c = fdCompare(list + mid * length, address, length);
        if (!c) return 1;
        if (c < 0) low = mid + 1; else high = mid;
    }
    return 0;
}

/* Insert into a sorted list of count entries with room for one more,
 * dropping a duplicate; gives the new count. */
static unsigned fdInsert(unsigned char *list, unsigned count, const unsigned char *address, unsigned length)
{
    unsigned at = 0, i;
    while (at < count) {
        int c = fdCompare(list + at * length, address, length);
        if (!c) return count;
        if (c > 0) break;
        ++at;
    }
    for (i = count; i > at; --i) fdCopy(list + i * length, list + (i - 1) * length, length);
    fdCopy(list + at * length, address, length);
    return count + 1;
}

static unsigned char **fdBindingList(WKFD_BINDING *b, unsigned length)
{
    return length == WKFD_LONG ? &b->LongList : &b->ShortList;
}

static unsigned *fdBindingCount(WKFD_BINDING *b, unsigned length)
{
    return length == WKFD_LONG ? &b->NumLong : &b->NumShort;
}

static void fdUnlink(WKFD_FILTER *filter, WKFD_BINDING *binding)
{
    WKFD_BINDING **at;
    for (at = &filter->OpenList; *at; at = &(*at)->NextOpen)
        if (*at == binding) { *at = binding->NextOpen; return; }
}

static void fdFreeBinding(const WKFD_OPS *ops, WKFD_BINDING *b)
{
    fdRelease(ops, b->LongList, (unsigned long)b->LongRoom * WKFD_LONG);
    fdRelease(ops, b->ShortList, (unsigned long)b->ShortRoom * WKFD_SHORT);
    fdRelease(ops, b, sizeof(*b));
}

/* An indication's reference dropped: the last one of a binding whose close
 * came during the indication finishes that close (record 0044, 3.3.4). */
static void fdDereference(const WKFD_OPS *ops, WKFD_FILTER *filter, WKFD_BINDING *b)
{
    if (--b->References) return;
    fdUnlink(filter, b);
    if (filter->CloseAction) filter->CloseAction(b->MacBindingHandle);
    fdFreeBinding(ops, b);
}

static int fdAccepted(unsigned long status)
{
    return status == WKFD_SUCCESS || status == WKFD_PENDING;
}

unsigned char WkFdCreate(const WKFD_OPS *ops, unsigned maxLong, unsigned maxShort,
    WKFD_ADDRESS_CHANGE addressChange, WKFD_FILTER_CHANGE filterChange, WKFD_DEFERRED_CLOSE close,
    const unsigned char *adapterLong, const unsigned char *adapterShort, void *lock, WKFD_FILTER **filter)
{
    WKFD_FILTER *f = fdAllocate(ops, sizeof(*f));
    *filter = f;
    if (!f) return 0;
    fdCopy(f->AdapterLong, adapterLong, WKFD_LONG);
    fdCopy(f->AdapterShort, adapterShort, WKFD_SHORT);
    f->Lock = lock;
    f->AddressChangeAction = addressChange;
    f->FilterChangeAction = filterChange;
    f->CloseAction = close;
    f->MaxLong = maxLong;
    f->MaxShort = maxShort;
    return 1;
}

void WkFdDelete(const WKFD_OPS *ops, WKFD_FILTER *filter)
{
    if (!filter) return;
    fdRelease(ops, filter->LongList, (unsigned long)filter->LongRoom * WKFD_LONG);
    fdRelease(ops, filter->ShortList, (unsigned long)filter->ShortRoom * WKFD_SHORT);
    fdRelease(ops, filter, sizeof(*filter));
}

unsigned char WkFdNoteOpen(const WKFD_OPS *ops, WKFD_FILTER *filter, void *macBindingHandle,
    void *ndisBindingContext, WKFD_BINDING **handle)
{
    WKFD_BINDING *b = fdAllocate(ops, sizeof(*b));
    *handle = b;
    if (!b) return 0;
    b->MacBindingHandle = macBindingHandle;
    b->NdisBindingContext = ndisBindingContext;
    b->References = 1;
    b->NextOpen = filter->OpenList;
    filter->OpenList = b;
    return 1;
}

unsigned long WkFdDeleteOpen(const WKFD_OPS *ops, WKFD_FILTER *filter, WKFD_BINDING *binding, void *request)
{
    unsigned long status = WkFdAdjust(filter, binding, request, 0, 0), next;
    if (fdAccepted(status)) {
        next = WkFdChange(ops, filter, binding, request, 0, 0, 0, WKFD_LONG);
        if (next) status = next;
    }
    if (fdAccepted(status)) {
        next = WkFdChange(ops, filter, binding, request, 0, 0, 0, WKFD_SHORT);
        if (next) status = next;
    }
    if (!fdAccepted(status)) return status;
    /* A reference still held belongs to an indication in progress: its
     * end unlinks the binding and calls the close action, and the caller
     * is told so, as 98 SE's NDIS.VXD does (record 0044, 3.3.4). */
    if (--binding->References) return WKFD_CLOSING_INDICATING;
    fdUnlink(filter, binding);
    fdFreeBinding(ops, binding);
    return status;
}

static unsigned fdCombined(const WKFD_FILTER *filter)
{
    const WKFD_BINDING *b;
    unsigned classes = 0;
    for (b = filter->OpenList; b; b = b->NextOpen) classes |= b->PacketFilters;
    return classes;
}

unsigned long WkFdAdjust(WKFD_FILTER *filter, WKFD_BINDING *binding, void *request, unsigned classes,
    unsigned char set)
{
    unsigned oldBinding = binding->PacketFilters, oldCombined = filter->CombinedPacketFilter;
    unsigned long status;
    binding->PacketFilters = classes;
    filter->CombinedPacketFilter = fdCombined(filter);
    if (!((oldCombined ^ filter->CombinedPacketFilter) & ~WKFD_ALL_LOCAL)) return WKFD_SUCCESS;
    status = filter->FilterChangeAction(oldCombined & ~WKFD_ALL_LOCAL,
        filter->CombinedPacketFilter & ~WKFD_ALL_LOCAL, binding->MacBindingHandle, request, set);
    if (!fdAccepted(status)) {
        binding->PacketFilters = oldBinding;
        filter->CombinedPacketFilter = oldCombined;
    }
    return status;
}

/* The sorted, duplicate-free list of count addresses, or 0 for none; *out
 * receives its count. 0 with a non-zero count is an allocation failure. */
static unsigned char *fdSortedList(const WKFD_OPS *ops, const unsigned char *addresses, unsigned count,
    unsigned length, unsigned *out, int *failed)
{
    unsigned char *list;
    unsigned i, n = 0;
    *out = 0;
    *failed = 0;
    if (!count) return 0;
    list = fdAllocate(ops, (unsigned long)count * length);
    if (!list) { *failed = 1; return 0; }
    for (i = 0; i < count; ++i) n = fdInsert(list, n, addresses + i * length, length);
    *out = n;
    return list;
}

unsigned long WkFdChange(const WKFD_OPS *ops, WKFD_FILTER *filter, WKFD_BINDING *binding, void *request,
    unsigned count, const unsigned char *addresses, unsigned char set, unsigned length)
{
    unsigned char *mine, *global = 0, *oldGlobal;
    unsigned mineCount, globalCount = 0, room = 0, oldGlobalCount, i;
    unsigned long status = WKFD_SUCCESS;
    WKFD_BINDING *b;
    int failed, isLong = length == WKFD_LONG;

    if (count && !addresses) return WKFD_FAILURE;
    if (count > 0xFFFFFFFFu / length) return WKFD_RESOURCES;
    mine = fdSortedList(ops, addresses, count, length, &mineCount, &failed);
    if (failed) return WKFD_RESOURCES;
    for (b = filter->OpenList; b; b = b->NextOpen) {
        unsigned n = b == binding ? mineCount : *fdBindingCount(b, length);
        if (n > 0xFFFFFFFFu / length - room) { fdRelease(ops, mine, (unsigned long)count * length); return WKFD_RESOURCES; }
        room += n;
    }
    if (room) {
        global = fdAllocate(ops, (unsigned long)room * length);
        if (!global) { fdRelease(ops, mine, (unsigned long)count * length); return WKFD_RESOURCES; }
        for (b = filter->OpenList; b; b = b->NextOpen) {
            const unsigned char *list = b == binding ? mine : *fdBindingList(b, length);
            unsigned n = b == binding ? mineCount : *fdBindingCount(b, length);
            for (i = 0; i < n; ++i) globalCount = fdInsert(global, globalCount, list + i * length, length);
        }
    }
    if (globalCount > (isLong ? filter->MaxLong : filter->MaxShort)) {
        fdRelease(ops, global, (unsigned long)room * length);
        fdRelease(ops, mine, (unsigned long)count * length);
        return WKFD_MULTICAST_FULL;
    }
    oldGlobal = isLong ? filter->LongList : filter->ShortList;
    oldGlobalCount = isLong ? filter->NumLong : filter->NumShort;
    failed = globalCount != oldGlobalCount;
    for (i = 0; !failed && i < globalCount; ++i)
        failed = fdCompare(global + i * length, oldGlobal + i * length, length) != 0;
    if (failed) {
        /* The global list changes: the other length's old and new lists
         * are its current one. */
        if (isLong)
            status = filter->AddressChangeAction(oldGlobalCount, oldGlobal, globalCount, global,
                filter->NumShort, filter->ShortList, filter->NumShort, filter->ShortList,
                binding->MacBindingHandle, request, set);
        else
            status = filter->AddressChangeAction(filter->NumLong, filter->LongList, filter->NumLong,
                filter->LongList, oldGlobalCount, oldGlobal, globalCount, global,
                binding->MacBindingHandle, request, set);
        if (!fdAccepted(status)) {
            fdRelease(ops, global, (unsigned long)room * length);
            fdRelease(ops, mine, (unsigned long)count * length);
            return status;
        }
    }
    /* Each block keeps the size it was asked for, its room. */
    if (isLong) {
        fdRelease(ops, binding->LongList, (unsigned long)binding->LongRoom * WKFD_LONG);
        binding->LongList = mine; binding->NumLong = mineCount; binding->LongRoom = count;
        fdRelease(ops, filter->LongList, (unsigned long)filter->LongRoom * WKFD_LONG);
        filter->LongList = global; filter->NumLong = globalCount; filter->LongRoom = room;
    } else {
        fdRelease(ops, binding->ShortList, (unsigned long)binding->ShortRoom * WKFD_SHORT);
        binding->ShortList = mine; binding->NumShort = mineCount; binding->ShortRoom = count;
        fdRelease(ops, filter->ShortList, (unsigned long)filter->ShortRoom * WKFD_SHORT);
        filter->ShortList = global; filter->NumShort = globalCount; filter->ShortRoom = room;
    }
    return status;
}

unsigned WkFdOpenCount(const WKFD_BINDING *binding, unsigned length)
{
    return length == WKFD_LONG ? binding->NumLong : binding->NumShort;
}

static void fdQuery(unsigned long *status, const unsigned char *list, unsigned n, unsigned bytes,
    unsigned *count, unsigned char *out, unsigned length)
{
    if (bytes < (unsigned long)n * length) {
        *status = WKFD_FAILURE;
        *count = 0;
        return;
    }
    if (n) fdCopy(out, list, (unsigned long)n * length);
    *status = WKFD_SUCCESS;
    *count = n;
}

void WkFdQueryGlobal(unsigned long *status, const WKFD_FILTER *filter, unsigned bytes, unsigned *count,
    unsigned char *out, unsigned length)
{
    if (length == WKFD_LONG) fdQuery(status, filter->LongList, filter->NumLong, bytes, count, out, length);
    else fdQuery(status, filter->ShortList, filter->NumShort, bytes, count, out, length);
}

void WkFdQueryOpen(unsigned long *status, const WKFD_BINDING *binding, unsigned bytes, unsigned *count,
    unsigned char *out, unsigned length)
{
    if (length == WKFD_LONG) fdQuery(status, binding->LongList, binding->NumLong, bytes, count, out, length);
    else fdQuery(status, binding->ShortList, binding->NumShort, bytes, count, out, length);
}

static int fdOwnAddress(const WKFD_FILTER *filter, const unsigned char *address, unsigned length)
{
    return !fdCompare(address, length == WKFD_LONG ? filter->AdapterLong : filter->AdapterShort,
                    length == WKFD_LONG ? WKFD_LONG : WKFD_SHORT);
}

static int fdGlobalHas(const WKFD_FILTER *filter, const unsigned char *address, unsigned length)
{
    if (length == WKFD_LONG) return fdInList(filter->LongList, filter->NumLong, address, WKFD_LONG);
    if (length == WKFD_SHORT) return fdInList(filter->ShortList, filter->NumShort, address, WKFD_SHORT);
    return 0;
}

unsigned char WkFdLoopBack(const WKFD_FILTER *filter, const unsigned char *address, unsigned length)
{
    unsigned c = filter->CombinedPacketFilter;
    if (c & (WKFD_PROMISCUOUS | WKFD_ALL_LOCAL)) return 1;
    if (address[0] & 1) {
        if (address[0] == 0xFF) return (c & WKFD_BROADCAST) != 0;
        if (c & WKFD_ALL_MULTICAST) return 1;
        return (c & WKFD_MULTICAST) && fdGlobalHas(filter, address, length);
    }
    return (unsigned char)fdOwnAddress(filter, address, length);
}

static void fdDeliver(const WKFD_OPS *ops, WKFD_FILTER *filter, WKFD_BINDING *b, void *macReceiveContext,
    void *header, unsigned headerSize, void *lookahead, unsigned lookaheadSize, unsigned packetSize)
{
    void **open = b->NdisBindingContext;
    ++b->References;
    ((WKFD_RECEIVE)open[WKFD_OPEN_RECEIVE])(open[WKFD_OPEN_CONTEXT], macReceiveContext, header,
        headerSize, lookahead, lookaheadSize, packetSize);
    b->ReceivedAPacket = 1;
    fdDereference(ops, filter, b);
}

static int fdBindingHas(WKFD_BINDING *b, const unsigned char *address, unsigned length)
{
    if (length != WKFD_LONG && length != WKFD_SHORT) return 0;
    return fdInList(*fdBindingList(b, length), *fdBindingCount(b, length), address, length);
}

void WkFdIndicate(const WKFD_OPS *ops, WKFD_FILTER *filter, void *macReceiveContext,
    const unsigned char *address, unsigned addressLength, void *header, unsigned headerSize,
    void *lookahead, unsigned lookaheadSize, unsigned packetSize)
{
    WKFD_BINDING *b, *next;
    unsigned cls;
    if (headerSize <= 2 * addressLength || !packetSize) {
        cls = WKFD_PROMISCUOUS;
    } else if ((((const unsigned char *)header)[0] & 0xF0) == 0x40) {
        cls = WKFD_SMT;
    } else if (address[0] & 1) {
        cls = address[0] == 0xFF ? WKFD_BROADCAST : WKFD_MULTICAST;
    } else {
        int notOurs = (filter->CombinedPacketFilter & (WKFD_PROMISCUOUS | WKFD_ALL_LOCAL | WKFD_ALL_MULTICAST)) &&
                      !fdOwnAddress(filter, address, addressLength);
        for (b = filter->OpenList; b; b = next) {
            next = b->NextOpen;
            if (!(b->PacketFilters & (WKFD_DIRECTED | WKFD_PROMISCUOUS | WKFD_ALL_LOCAL))) continue;
            if ((b->PacketFilters & WKFD_PROMISCUOUS) || !notOurs)
                fdDeliver(ops, filter, b, macReceiveContext, header, headerSize, lookahead, lookaheadSize, packetSize);
        }
        return;
    }
    for (b = filter->OpenList; b; b = next) {
        unsigned f = b->PacketFilters;
        int take;
        next = b->NextOpen;
        if (f & (WKFD_PROMISCUOUS | WKFD_ALL_LOCAL)) take = 1;
        else if (cls == WKFD_BROADCAST || cls == WKFD_SMT) take = (f & cls) != 0;
        else if (cls == WKFD_MULTICAST)
            take = (f & WKFD_ALL_MULTICAST) || ((f & WKFD_MULTICAST) && fdBindingHas(b, address, addressLength));
        else take = 0;
        if (take)
            fdDeliver(ops, filter, b, macReceiveContext, header, headerSize, lookahead, lookaheadSize, packetSize);
    }
}

void WkFdIndicateComplete(const WKFD_OPS *ops, WKFD_FILTER *filter)
{
    WKFD_BINDING *b, *next;
    for (b = filter->OpenList; b; b = next) {
        void **open;
        next = b->NextOpen;
        if (!b->ReceivedAPacket) continue;
        b->ReceivedAPacket = 0;
        ++b->References;
        open = b->NdisBindingContext;
        ((WKFD_RECEIVE_COMPLETE)open[WKFD_OPEN_COMPLETE])(open[WKFD_OPEN_CONTEXT]);
        fdDereference(ops, filter, b);
    }
}
