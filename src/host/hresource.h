/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_RESOURCE_H
#define WH_RESOURCE_H

/* The includer defines WH_RESOURCE_ID as an unsigned pointer-sized integer.
 * The caller serializes all operations on the resource. */
typedef struct {
    WH_RESOURCE_ID OwnerThread;
    unsigned int OwnerCount;   /* Table size in OwnerTable[0]. */
} WH_RESOURCE_OWNER;

typedef struct WH_RESOURCE_WAIT {
    struct WH_RESOURCE_WAIT *Next;
    WH_RESOURCE_ID Thread;
} WH_RESOURCE_WAIT;

typedef struct {
    void *SystemResourcesList[2];
    WH_RESOURCE_OWNER *OwnerTable;
    short ActiveCount;
    unsigned short Flag;
    WH_RESOURCE_WAIT *SharedWaiters, *ExclusiveWaiters; /* FIFO tails */
    WH_RESOURCE_OWNER OwnerThreads[2];
    unsigned int ContentionCount;
    unsigned short NumberOfSharedWaiters, NumberOfExclusiveWaiters;
    void *Address;
    WH_RESOURCE_ID SpinLock;
} WH_RESOURCE;

typedef struct {
    void *(*Allocate)(unsigned int);
    void (*Free)(void *);
    void (*Wake)(WH_RESOURCE_WAIT *);
} WH_RESOURCE_OPS;

typedef enum {
    WhResourceExclusive, WhResourceShared, WhResourceStarveExclusive,
    WhResourceWaitForExclusive
} WH_RESOURCE_MODE;

typedef enum {
    WhResourceDenied, WhResourceGranted, WhResourceQueued
} WH_RESOURCE_RESULT;

#define WH_RESOURCE_OWNED_EXCLUSIVE 0x0080
#define WH_RESOURCE_MAX_ACTIVE 32767

static WH_RESOURCE_OWNER *whResourceFind(WH_RESOURCE *r, WH_RESOURCE_ID id)
{
    unsigned int i;
    if (!id) return 0;
    for (i = 0; i < 2; i++)
        if (r->OwnerThreads[i].OwnerThread == id) return &r->OwnerThreads[i];
    if (r->OwnerTable)
        for (i = 1; i < r->OwnerTable[0].OwnerCount; i++)
            if (r->OwnerTable[i].OwnerThread == id) return &r->OwnerTable[i];
    return 0;
}

/* Reserve capacity for each pending reader, even if it presently holds a
 * share that another thread may release while the request is queued. */
static int whResourceRoom(WH_RESOURCE *r, const WH_RESOURCE_OPS *ops)
{
    WH_RESOURCE_OWNER *table = r->OwnerTable, *grown;
    unsigned int oldSize = table ? table[0].OwnerCount : 0;
    unsigned int used = r->ActiveCount + r->NumberOfSharedWaiters;
    unsigned int capacity = oldSize ? oldSize + 1 : 2;
    unsigned int size, i;

    if (used >= WH_RESOURCE_MAX_ACTIVE) return 0;
    if (used < capacity) return 1;
    size = oldSize ? oldSize * 2 : 4;
    if (size > WH_RESOURCE_MAX_ACTIVE) size = WH_RESOURCE_MAX_ACTIVE;
    grown = ops->Allocate(size * (unsigned int)sizeof(*grown));
    if (!grown) return 0;

    grown[0].OwnerThread = 0;
    grown[0].OwnerCount = size;
    for (i = 1; i < oldSize; i++) grown[i] = table[i];
    for (; i < size; i++) {
        grown[i].OwnerThread = 0;
        grown[i].OwnerCount = 0;
    }
    r->OwnerTable = grown;
    if (table) ops->Free(table);
    return 1;
}

static void whResourceGrantShared(WH_RESOURCE *r, WH_RESOURCE_ID id)
{
    WH_RESOURCE_OWNER *entry = whResourceFind(r, id);
    unsigned int i;

    if (!entry) {
        /* The caller has already reserved capacity for this owner. */
        if (!r->OwnerThreads[0].OwnerThread) entry = &r->OwnerThreads[0];
        else if (!r->OwnerThreads[1].OwnerThread) entry = &r->OwnerThreads[1];
        else {
            i = 1;
            while (r->OwnerTable[i].OwnerThread) i++;
            entry = &r->OwnerTable[i];
        }
        entry->OwnerThread = id;
        r->ActiveCount++;
    }
    entry->OwnerCount++;
}

static void whResourceGrantExclusive(WH_RESOURCE *r, WH_RESOURCE_ID id)
{
    r->Flag |= WH_RESOURCE_OWNED_EXCLUSIVE;
    r->ActiveCount = 1;
    r->OwnerThreads[0].OwnerThread = id;
    r->OwnerThreads[0].OwnerCount = 1;
}

static void whResourceEnqueue(WH_RESOURCE_WAIT **tail, WH_RESOURCE_WAIT *waiter)
{
    waiter->Next = *tail ? (*tail)->Next : waiter;
    if (*tail) (*tail)->Next = waiter;
    *tail = waiter;
}

static WH_RESOURCE_WAIT *whResourceDequeue(WH_RESOURCE_WAIT **tail)
{
    WH_RESOURCE_WAIT *head = (*tail)->Next;
    if (head == *tail) *tail = 0;
    else (*tail)->Next = head->Next;
    return head;
}

static WH_RESOURCE_RESULT whResourceAcquire(WH_RESOURCE *r, const WH_RESOURCE_OPS *ops,
                                            WH_RESOURCE_ID id, WH_RESOURCE_MODE mode,
                                            WH_RESOURCE_WAIT *waiter)
{
    WH_RESOURCE_OWNER *owner;
    if (!id) return WhResourceDenied;

    if (r->Flag & WH_RESOURCE_OWNED_EXCLUSIVE) {
        if (r->OwnerThreads[0].OwnerThread == id) {
            r->OwnerThreads[0].OwnerCount++;
            return WhResourceGranted;
        }
    } else if (mode == WhResourceExclusive) {
        if (!r->ActiveCount) {
            whResourceGrantExclusive(r, id);
            return WhResourceGranted;
        }
    } else {
        owner = whResourceFind(r, id);
        if (!r->NumberOfExclusiveWaiters || mode == WhResourceStarveExclusive ||
            (mode == WhResourceShared && owner)) {
            if (!owner && !whResourceRoom(r, ops)) return WhResourceDenied;
            whResourceGrantShared(r, id);
            return WhResourceGranted;
        }
    }

    if (!waiter) return WhResourceDenied;
    waiter->Thread = id;
    if (mode == WhResourceExclusive) {
        if (r->NumberOfExclusiveWaiters == 65535) return WhResourceDenied;
        whResourceEnqueue(&r->ExclusiveWaiters, waiter);
        r->NumberOfExclusiveWaiters++;
    } else {
        if (!whResourceRoom(r, ops)) return WhResourceDenied;
        whResourceEnqueue(&r->SharedWaiters, waiter);
        r->NumberOfSharedWaiters++;
    }
    r->ContentionCount++;
    return WhResourceQueued;
}

static void whResourceGrantReaders(WH_RESOURCE *r, const WH_RESOURCE_OPS *ops)
{
    while (r->SharedWaiters) {
        WH_RESOURCE_WAIT *waiter = whResourceDequeue(&r->SharedWaiters);
        r->NumberOfSharedWaiters--;
        whResourceGrantShared(r, waiter->Thread);
        ops->Wake(waiter);
    }
}

static void whResourceRelease(WH_RESOURCE *r, const WH_RESOURCE_OPS *ops, WH_RESOURCE_ID id)
{
    WH_RESOURCE_OWNER *owner = whResourceFind(r, id);
    int exclusive = r->Flag & WH_RESOURCE_OWNED_EXCLUSIVE;
    if (!owner || --owner->OwnerCount) return;
    owner->OwnerThread = 0;
    if (--r->ActiveCount) return;

    r->Flag &= ~WH_RESOURCE_OWNED_EXCLUSIVE;
    if (exclusive && r->SharedWaiters) {
        whResourceGrantReaders(r, ops);
    } else if (r->ExclusiveWaiters) {
        WH_RESOURCE_WAIT *waiter = whResourceDequeue(&r->ExclusiveWaiters);
        r->NumberOfExclusiveWaiters--;
        whResourceGrantExclusive(r, waiter->Thread);
        ops->Wake(waiter);
    } else {
        whResourceGrantReaders(r, ops);
    }
}

static int whResourceIsExclusive(const WH_RESOURCE *r, WH_RESOURCE_ID id)
{
    return id && (r->Flag & WH_RESOURCE_OWNED_EXCLUSIVE) && r->OwnerThreads[0].OwnerThread == id;
}

static unsigned int whResourceRecursion(WH_RESOURCE *r, WH_RESOURCE_ID id)
{
    WH_RESOURCE_OWNER *owner = whResourceFind(r, id);
    return owner ? owner->OwnerCount : 0;
}

static void whResourceConvert(WH_RESOURCE *r, const WH_RESOURCE_OPS *ops, WH_RESOURCE_ID id)
{
    if (!whResourceIsExclusive(r, id)) return;
    r->Flag &= ~WH_RESOURCE_OWNED_EXCLUSIVE;
    whResourceGrantReaders(r, ops);
}

static void whResourceTransfer(WH_RESOURCE *r, WH_RESOURCE_ID id, WH_RESOURCE_ID tagged)
{
    WH_RESOURCE_OWNER *from, *to;
    if ((tagged & 3) != 3 || tagged == id) return;
    from = whResourceFind(r, id);
    if (!from) return;
    to = whResourceFind(r, tagged);
    if (to) {
        to->OwnerCount += from->OwnerCount;
        from->OwnerThread = 0;
        from->OwnerCount = 0;
        r->ActiveCount--;
    } else {
        from->OwnerThread = tagged;
    }
}

static int whResourceReset(WH_RESOURCE *r, const WH_RESOURCE_OPS *ops)
{
    if (r->ActiveCount || r->ExclusiveWaiters || r->SharedWaiters) return 0;
    if (r->OwnerTable) ops->Free(r->OwnerTable);
    r->OwnerTable = 0;
    r->Flag = 0;
    r->ContentionCount = 0;
    return 1;
}

#endif
