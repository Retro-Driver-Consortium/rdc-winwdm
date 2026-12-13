/* Stage 2 of the VMM backend: names of Windows 98 Second Edition's set in
 * task 3.2's groups beyond WDM 1.0 (design record 0025, sections 3.1 to
 * 3.3): the HAL's stdcall IRQL forms and two interlocked routines, events
 * by handle, and executive resources.
 *
 * Everything here stands on the scheduler (vxd_sched.c) and the objects
 * (vxd_obj.c); ring-0 code on the VMM is not preempted but by interrupts,
 * so a resource's state changes only where its caller runs.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_plat31.h"

/* ------------------------------------------------------------------ */
/* IRQL and interlocked operations (record 0025, section 3.1)          */
/* ------------------------------------------------------------------ */

/* The stdcall forms NT 3.1 to 4.0's HALs export and this repository's
 * PORTCLS.SYS imports: the scheduler's KfRaiseIrql and KfLowerIrql, so a
 * raise above DISPATCH_LEVEL masks interrupts (record 0004, D10). */
static VOID NTAPI keRaiseIrql(KIRQL irql, PKIRQL old)
{
    KIRQL previous = WvKfRaiseIrql(irql);
    if (old) *old = previous;
}

static VOID NTAPI keLowerIrql(KIRQL irql) { WvKfLowerIrql(irql); }

/* The stdcall form of NT 3.1 to 4.0 (src/kernel/portcls_x86.h); one
 * processor, so masking is the whole lock. */
static ULONG NTAPI exInterlockedAddUlong(PULONG addend, ULONG increment, PKSPIN_LOCK lock)
{
    ULONG token = WkPlatDisable(), old = *addend;
    (void)lock;
    *addend = old + increment;
    WkPlatRestore(token);
    return old;
}

/* The header as wdmrtl.c's ExInterlockedPushEntrySList keeps it. */
static PSINGLE_LIST_ENTRY FASTCALL exInterlockedFlushSList(PSLIST_HEADER head)
{
    ULONG token = WkPlatDisable();
    PSINGLE_LIST_ENTRY first = head->Next.Next;
    head->Next.Next = NULL;
    head->Depth = 0;
    WkPlatRestore(token);
    return first;
}

/* ------------------------------------------------------------------ */
/* Events by handle (record 0025, section 3.2)                         */
/* ------------------------------------------------------------------ */

typedef struct {
    KEVENT Event;                      /* first: ObReferenceObjectByHandle gives a PKEVENT */
    UNICODE_STRING Name;               /* in pool; Buffer NULL for none, or once gone */
    ULONG Handles;                     /* open handles: the name goes with the last */
} WK_EVENT_OBJECT;

static VOID dropName(WK_EVENT_OBJECT *event)
{
    if (!event->Name.Buffer) return;
    WkNameRemove(&event->Name, WK_NAME_EVENT);
    WkPoolFree(event->Name.Buffer);
    event->Name.Buffer = NULL;
}

static VOID removeEvent(PVOID body) { dropName(body); }

/* A temporary object's name goes with its last handle, as on NT; a pointer
 * still referenced keeps the event itself (ZwClose, vxd_obj.c). */
static VOID handleClosed(PVOID body)
{
    WK_EVENT_OBJECT *event = body;
    if (WkObjectIs(body, WK_OBJECT_EVENT) && event->Handles && !--event->Handles) dropName(event);
}

/* A handle for the event, counted; the caller's reference goes with it. */
/* Event generic mapping (DDK event rights, ReactOS ex/event.c). */
static ACCESS_MASK eventAccess(ACCESS_MASK access)
{
    ACCESS_MASK granted = access & ~(GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE | GENERIC_ALL | MAXIMUM_ALLOWED);
    if (access & GENERIC_READ) granted |= STANDARD_RIGHTS_READ | EVENT_QUERY_STATE;
    if (access & GENERIC_WRITE) granted |= STANDARD_RIGHTS_WRITE | EVENT_MODIFY_STATE;
    if (access & GENERIC_EXECUTE) granted |= STANDARD_RIGHTS_EXECUTE | SYNCHRONIZE;
    if (access & (GENERIC_ALL | MAXIMUM_ALLOWED)) granted |= EVENT_ALL_ACCESS;
    return granted;
}

static NTSTATUS handleFor(WK_EVENT_OBJECT *event, PHANDLE handle, ACCESS_MASK access)
{
    WkObjectHandleClosed = handleClosed;
    *handle = WkHandleCreateAccess(WK_HANDLE_OBJECT, (ULONG_PTR)event, eventAccess(access));
    if (!*handle) {
        if (!event->Handles) dropName(event);
        WkObjectDereference(event);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    ++event->Handles;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI zwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state)
{
    ULONG flags = attributes ? attributes->Attributes : 0;
    WK_EVENT_OBJECT *event = NULL;
    UNICODE_STRING name;
    UCHAR kind;
    PVOID value;
    NTSTATUS status;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    if (type != NotificationEvent && type != SynchronizationEvent) return STATUS_INVALID_PARAMETER;
    status = WkNameForObject(attributes, &name, &kind, &value);
    if (!NT_SUCCESS(status)) return status;
    if (kind) {
        WkPoolFree(name.Buffer);
        if (!(flags & OBJ_OPENIF)) return STATUS_OBJECT_NAME_COLLISION;
        if (kind != WK_NAME_EVENT) return STATUS_OBJECT_TYPE_MISMATCH;
        event = value;
        WkObjectReference(event);
        status = STATUS_OBJECT_NAME_EXISTS;
    } else {
        event = WkObjectCreate(sizeof(*event), WK_OBJECT_EVENT, removeEvent);
        if (!event) {
            WkPoolFree(name.Buffer);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        WvKeInitializeEvent(&event->Event, type, state);
        if (name.Buffer) {
            status = WkNameInsert(&name, WK_NAME_EVENT, event);
            if (!NT_SUCCESS(status)) {
                WkPoolFree(name.Buffer);
                WkObjectDereference(event);
                return status;
            }
            event->Name = name;        /* kept until the last handle goes */
        }
    }
    if (!NT_SUCCESS(handleFor(event, handle, access))) return STATUS_INSUFFICIENT_RESOURCES;
    return status;
}

static NTSTATUS NTAPI zwOpenEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    UNICODE_STRING name;
    UCHAR kind;
    PVOID value;
    NTSTATUS status;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    status = WkNameForObject(attributes, &name, &kind, &value);
    if (!NT_SUCCESS(status)) return status;
    if (!name.Buffer) return STATUS_OBJECT_NAME_INVALID;
    WkPoolFree(name.Buffer);
    if (!kind) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (kind != WK_NAME_EVENT) return STATUS_OBJECT_TYPE_MISMATCH;
    WkObjectReference(value);
    return handleFor(value, handle, access);
}

static NTSTATUS NTAPI zwSetEvent(HANDLE handle, PLONG previous)
{
    PVOID value;
    LONG state;
    NTSTATUS status = WkHandleReferenceObject(handle, 0, 0, &value, NULL);
    if (!NT_SUCCESS(status)) return status;
    if (WkObjectIs(value, WK_OBJECT_EVENT)) {
        state = WvKeSetEvent(&((WK_EVENT_OBJECT *)value)->Event, 0, FALSE);
        if (previous) *previous = state;
    } else status = STATUS_OBJECT_TYPE_MISMATCH;
    WkObjectDereference(value);
    return status;
}

/* ------------------------------------------------------------------ */
/* Executive resources (record 0025, section 3.3)                      */
/* ------------------------------------------------------------------ */

#define WK_RESOURCE_SIGNATURE 0x73655257UL   /* "WRes" */
#define WK_SHARERS_FIRST 4

/* A slot is free when Owner is NULL; then Count and Reserved are 0. A slot
 * with Count 0 and Reserved above 0 is held for shared waiters of that owner
 * (design record 0040, section 3.2): one let in becomes a holder in it
 * without allocating. */
typedef struct {
    PVOID Owner;                       /* NULL: a free slot */
    ULONG Count;                       /* shared holds */
    USHORT Reserved;                    /* waiting requests of the owner that hold the slot */
} WK_SHARER;

static VOID clearSharers(WK_SHARER *first, ULONG count)
{
    while (count--) {
        first->Owner = NULL;
        first->Count = 0;
        first->Reserved = 0;
        ++first;
    }
}

/* Kept in the caller's ERESOURCE. */
typedef struct _WK_RESOURCE {
    ULONG Signature;
    PVOID Owner;                       /* the exclusive owner, or NULL */
    ULONG Recursion;                  /* its count, shared requests it made included */
    USHORT ExclusiveWaiters, SharedWaiters, Granted;
    USHORT Shared, Slots;              /* number of shared owners, and table capacity */
    USHORT Epoch;                      /* advances when shared waiters are granted */
    WK_SHARER *Sharers;                /* in pool */
    KEVENT Wake;                       /* notification: set and cleared at a release or conversion */
    WK_SHARER Inline;
} WK_RESOURCE;
typedef char wkResourceFits[sizeof(WK_RESOURCE) <= sizeof(ERESOURCE) ? 1 : -1];

/* Match the identity returned by the DDK ExGetCurrentResourceThread macro. */
static PVOID owner(VOID) { return WkSchedSelf(); }

static WK_RESOURCE *resourceOf(PERESOURCE resource)
{
    WK_RESOURCE *r = (WK_RESOURCE *)resource;
    if (!r || r->Signature != WK_RESOURCE_SIGNATURE) {
        WkPlatDebug("WINWDM: executive resource not initialized\r\n");
        return NULL;
    }
    return r;
}

static NTSTATUS NTAPI exInitializeResourceLite(PERESOURCE resource)
{
    WK_RESOURCE *r = (WK_RESOURCE *)resource;
    ULONG i;
    for (i = 0; i < sizeof(ERESOURCE); ++i) ((PUCHAR)resource)[i] = 0;
    if (WkPlat31IsWindows95()) {
        r->Sharers = &r->Inline;
        r->Slots = 1;
    } else {
        r->Sharers = WkPoolAllocate(WK_SHARERS_FIRST * sizeof(WK_SHARER));
        if (!r->Sharers) return STATUS_INSUFFICIENT_RESOURCES;
        r->Slots = WK_SHARERS_FIRST;
        clearSharers(r->Sharers, r->Slots);
    }
    WvKeInitializeEvent(&r->Wake, NotificationEvent, FALSE);
    r->Signature = WK_RESOURCE_SIGNATURE;
    return STATUS_SUCCESS;
}

/* Back to the state initialization gives, keeping the table of owners. */
static NTSTATUS NTAPI exReinitializeResourceLite(PERESOURCE resource)
{
    WK_RESOURCE *r = (WK_RESOURCE *)resource;
    if (!r || r->Signature != WK_RESOURCE_SIGNATURE || !r->Sharers) return exInitializeResourceLite(resource);
    r->Owner = NULL;
    r->Shared = 0;
    r->Recursion = r->ExclusiveWaiters = r->SharedWaiters = r->Granted = r->Epoch = 0;
    clearSharers(r->Sharers, r->Slots);
    WvKeInitializeEvent(&r->Wake, NotificationEvent, FALSE);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI exDeleteResourceLite(PERESOURCE resource)
{
    WK_RESOURCE *r = resourceOf(resource);
    if (!r) return STATUS_INVALID_PARAMETER;
    if (r->Sharers != &r->Inline) WkPoolFree(r->Sharers);
    r->Sharers = NULL;
    r->Slots = 0;
    r->Signature = 0;
    return STATUS_SUCCESS;
}

/* The owner's slot, held or reserved (an owner has at most one); with
 * NULL, a free slot. */
static WK_SHARER *slotOf(WK_RESOURCE *r, PVOID who)
{
    ULONG i;
    for (i = 0; i < r->Slots; ++i)
        if (r->Sharers[i].Owner == who) return &r->Sharers[i];
    return NULL;
}

/* The owner's slot only if it holds a share: a slot only reserved is never
 * taken for a hold. */
static WK_SHARER *sharerOf(WK_RESOURCE *r, PVOID who)
{
    WK_SHARER *s = slotOf(r, who);
    return s && s->Count ? s : NULL;
}

/* The table doubled; FALSE when the pool refuses. */
static BOOLEAN growSharers(WK_RESOURCE *r)
{
    WK_SHARER *grown;
    ULONG i;
    if (r->Slots >= 0x8000) return FALSE;
    grown = WkPoolAllocate(r->Slots * 2 * sizeof(WK_SHARER));
    if (!grown) return FALSE;
    for (i = 0; i < r->Slots; ++i) grown[i] = r->Sharers[i];
    clearSharers(grown + i, r->Slots);
    if (r->Sharers != &r->Inline) WkPoolFree(r->Sharers);
    r->Sharers = grown;
    r->Slots *= 2;
    return TRUE;
}

/* A free slot of the table, the table doubled when full; NULL when it
 * cannot grow. */
static WK_SHARER *freeSharer(WK_RESOURCE *r)
{
    WK_SHARER *slot = slotOf(r, NULL);
    if (slot) return slot;
    if (!growSharers(r)) return NULL;
    return slotOf(r, NULL);
}

/* A slot made the owner's for one more waiting request, before the request
 * counts itself a shared waiter. The table keeps a free slot beyond every
 * reservation, grown when one would take the last: so while no share is
 * held (an exclusive owner's state) a slot is free for the conversion, and
 * each counted waiter already has the slot it comes in by. FALSE, nothing
 * changed, when the pool refuses. */
static BOOLEAN reserveSharer(WK_RESOURCE *r, PVOID who)
{
    WK_SHARER *s = slotOf(r, who);
    if (!s) {
        s = freeSharer(r);
        if (!s) return FALSE;
        s->Owner = who;
        s->Count = 0;
        s->Reserved = 0;
    }
    ++s->Reserved;
    if (!slotOf(r, NULL) && !growSharers(r)) {
        s = slotOf(r, who);            /* the table did not move */
        if (!--s->Reserved && !s->Count) s->Owner = NULL;
        return FALSE;
    }
    return TRUE;
}

/* A reservation given back, or turned into a hold (hold TRUE). */
static VOID unreserveSharer(WK_RESOURCE *r, PVOID who, BOOLEAN hold)
{
    WK_SHARER *s = slotOf(r, who);
    if (!s || !s->Reserved) return;
    --s->Reserved;
    if (hold) {
        if (!s->Count++) ++r->Shared;
    } else if (!s->Count && !s->Reserved) {
        s->Owner = NULL;
    }
}

/* Whether this caller may wait: in a WINWDM thread at APC_LEVEL or below,
 * or outside the threads and the pass, where the scheduler's wait drives
 * passes; never in a DPC. */
static BOOLEAN mayWait(VOID)
{
    if (WkIrql > APC_LEVEL) return FALSE;
    return WkSchedInThread() || !WkSchedInPass();
}

/* Until the next release that may let a waiter in, or 10 ms. */
static VOID waitForRelease(WK_RESOURCE *r)
{
    LARGE_INTEGER bound;
    bound.QuadPart = -100000;
    WvKeWaitForSingleObject(&r->Wake, Executive, KernelMode, FALSE, &bound);
}

static BOOLEAN acquireExclusive(PERESOURCE resource, BOOLEAN wait)
{
    WK_RESOURCE *r = resourceOf(resource);
    PVOID me = owner();
    if (!r) return FALSE;
    for (;;) {
        if (r->Owner == me) {
            ++r->Recursion;
            return TRUE;
        }
        /* Not while shared waiters an exclusive release let in are still
         * to come in. */
        if (!r->Owner && !r->Shared && !r->Granted) {
            r->Owner = me;
            r->Recursion = 1;
            return TRUE;
        }
        if (!wait) return FALSE;
        if (!mayWait()) {
            WkPlatDebug("WINWDM: executive resource refused where no wait is possible\r\n");
            return FALSE;
        }
        ++r->ExclusiveWaiters;
        waitForRelease(r);
        --r->ExclusiveWaiters;
    }
}

static BOOLEAN NTAPI exAcquireResourceExclusiveLite(PERESOURCE resource, BOOLEAN wait)
{
    return acquireExclusive(resource, wait);
}

static BOOLEAN NTAPI exTryToAcquireResourceExclusiveLite(PERESOURCE resource)
{
    BOOLEAN acquired;
    ULONG flags;
    if (!WkPlat31IsWindows95()) return acquireExclusive(resource, FALSE);
    flags = WkPlatDisable();
    acquired = acquireExclusive(resource, FALSE);
    WkPlatRestore(flags);
    return acquired;
}

/* The three shared forms (record 0025, section 3.3; the two of WDM 1.20 as
 * the Windows XP DDK's wdm.h declares them). Lite: a new owner waits behind
 * an exclusive waiter, an owner's own request does not. StarveExclusive: a
 * new owner comes in past exclusive waiters too, whenever no exclusive owner
 * holds the resource. WaitForExclusive: while shared owners hold it and an
 * exclusive waiter waits, every request waits, an owner's own included (a
 * shared owner that asks again then waits behind that waiter, as on NT); a
 * free resource is granted to a request that has not waited, and one that
 * waited comes in only when an exclusive release lets it in (below) or no
 * exclusive waiter is left, so that it never overtakes the waiter it waited
 * behind (an exclusive caller outside the threads drives the passes in which
 * a released resource is briefly free).
 *
 * Every form: the last exclusive release lets in the shared waiters waiting
 * at it, ahead of the exclusive waiters, as NT grants them at that release
 * (ReactOS 0.4.16's ex/resource.c read for the sequence: facts only). Their
 * number is kept in Granted, and no exclusive request comes in until each
 * has come in; a waiter knows itself one of them by the Epoch it waited at.
 * ExConvertExclusiveToSharedLite lets them in the same way.
 *
 * A request that must wait first reserves its slot (reserveSharer) and only
 * then counts itself in SharedWaiters, so one let in comes in without
 * allocating. One whose slot the pool cannot give is not counted: it waits
 * out its bound and asks again, coming in as any new request would. */
#define WK_SHARED_LITE    0
#define WK_SHARED_STARVE  1
#define WK_SHARED_WAIT    2

static BOOLEAN acquireShared(PERESOURCE resource, BOOLEAN wait, int form)
{
    WK_RESOURCE *r = resourceOf(resource);
    PVOID me = owner();
    BOOLEAN waited = FALSE, reserved = FALSE, counted = FALSE;
    ULONG epoch = 0;
    if (!r) return FALSE;
    for (;;) {
        WK_SHARER *s;
        if (r->Owner == me) {
            if (reserved) unreserveSharer(r, me, FALSE);
            ++r->Recursion;
            return TRUE;
        }
        if (counted && r->Granted && epoch != r->Epoch) {
            /* Let in: its reserved slot takes the hold. */
            --r->Granted;
            unreserveSharer(r, me, TRUE);
            return TRUE;
        }
        if (form != WK_SHARED_WAIT || !r->ExclusiveWaiters || (!r->Shared && !r->Granted && !waited)) {
            s = sharerOf(r, me);
            if (s) {
                ++s->Count;
                if (reserved) unreserveSharer(r, me, FALSE);
                return TRUE;
            }
            /* A new shared owner comes in only with no exclusive owner, and
             * for the Lite form with no exclusive waiter; one the table cannot
             * take waits as if it had found one. */
            if (!r->Owner && (form != WK_SHARED_LITE || !r->ExclusiveWaiters)) {
                if (reserved) {
                    unreserveSharer(r, me, TRUE);
                    return TRUE;
                }
                /* Another request can have reserved this identity's slot.
                 * Leave its reservation for that request to consume. */
                s = slotOf(r, me);
                if (!s) s = freeSharer(r);
                if (s) {
                    s->Owner = me;
                    if (!s->Count++) ++r->Shared;
                    return TRUE;
                }
            }
        }
        if (!wait) return FALSE;
        if (!mayWait()) {
            if (reserved) unreserveSharer(r, me, FALSE);
            WkPlatDebug("WINWDM: executive resource refused where no wait is possible\r\n");
            return FALSE;
        }
        if (!reserved) reserved = reserveSharer(r, me);
        counted = reserved;
        if (counted) {
            epoch = r->Epoch;
            ++r->SharedWaiters;
        }
        waitForRelease(r);
        if (counted) --r->SharedWaiters;
        waited = TRUE;
    }
}

static BOOLEAN NTAPI exAcquireResourceSharedLite(PERESOURCE resource, BOOLEAN wait)
{
    return acquireShared(resource, wait, WK_SHARED_LITE);
}

static BOOLEAN NTAPI exAcquireSharedStarveExclusive(PERESOURCE resource, BOOLEAN wait)
{
    return acquireShared(resource, wait, WK_SHARED_STARVE);
}

static BOOLEAN NTAPI exAcquireSharedWaitForExclusive(PERESOURCE resource, BOOLEAN wait)
{
    return acquireShared(resource, wait, WK_SHARED_WAIT);
}

/* One hold of the owner given: the caller's (ExReleaseResourceLite), or the
 * thread or owner pointer a driver names (ExReleaseResourceForThreadLite). */
static VOID releaseFor(PERESOURCE resource, PVOID who)
{
    WK_RESOURCE *r = resourceOf(resource);
    WK_SHARER *s;
    if (!r) return;
    if (who && r->Owner == who) {
        if (!--r->Recursion) {
            r->Owner = NULL;
            if (r->SharedWaiters) {
                r->Granted = r->SharedWaiters;
                ++r->Epoch;
            }
        }
    } else if (who && (s = sharerOf(r, who)) != NULL) {
        if (!--s->Count) {
            --r->Shared;
            if (!s->Reserved) s->Owner = NULL;
        }
    } else {
        WkPlatDebug("WINWDM: executive resource released by a caller that holds nothing\r\n");
        return;
    }
    /* Free: any waiter may come in. Shared with no exclusive waiter: a
     * shared waiter may (one the table could not take). Every waiting thread
     * runs and checks; the event is cleared again at once. */
    if (!r->Owner && ((!r->Shared && (r->ExclusiveWaiters || r->SharedWaiters)) ||
        (r->Shared && r->SharedWaiters && !r->ExclusiveWaiters))) {
        WvKeSetEvent(&r->Wake, 0, FALSE);
        WvKeClearEvent(&r->Wake);
    }
}

static VOID FASTCALL exReleaseResourceLite(PERESOURCE resource) { releaseFor(resource, owner()); }

/* The thread is an ERESOURCE_THREAD: ExGetCurrentResourceThread's value, or
 * an owner pointer that ExSetResourceOwnerPointer gave the hold. */
static VOID NTAPI exReleaseResourceForThreadLite(PERESOURCE resource, ULONG_PTR thread)
{
    releaseFor(resource, (PVOID)thread);
}

/* The caller's hold, exclusive or shared, passes to the owner pointer, which
 * the DDK has the caller give with its low two bits set so that it is no
 * thread's; from then on ExReleaseResourceForThreadLite with that pointer
 * releases it, from any thread. */
static VOID NTAPI exSetResourceOwnerPointer(PERESOURCE resource, PVOID pointer)
{
    WK_RESOURCE *r = resourceOf(resource);
    PVOID me;
    WK_SHARER *s = NULL;
    if (!r) return;
    if (!pointer) {
        WkPlatDebug("WINWDM: executive resource given no owner pointer\r\n");
        return;
    }
    if (WkPlat31IsWindows95()) {
        ULONG flags;
        WK_SHARER *grown = NULL, *old = NULL;
        ULONG capacity = 0;
        if (((ULONG_PTR)pointer & 3) != 3) return;
        for (;;) {
            WK_SHARER *slot;
            BOOLEAN held = TRUE;
            flags = WkPlatDisable();
            me = owner();
            if (r->Owner == me) r->Owner = pointer;
            else if ((s = sharerOf(r, me)) != NULL) {
                if (!s->Reserved) s->Owner = pointer;
                else {
                    slot = slotOf(r, NULL);
                    if (!slot && grown && capacity > r->Slots) {
                        ULONG i;
                        for (i = 0; i < r->Slots; ++i) grown[i] = r->Sharers[i];
                        clearSharers(grown + i, capacity - i);
                        slot = &grown[i];
                        old = r->Sharers == &r->Inline ? NULL : r->Sharers;
                        s = &grown[s - r->Sharers];
                        r->Sharers = grown;
                        r->Slots = (USHORT)capacity;
                        grown = NULL;
                    }
                    if (!slot) {
                        capacity = r->Slots < 0x8000 ? r->Slots * 2u : 0;
                        WkPlatRestore(flags);
                        WkPoolFree(grown);
                        grown = capacity ? WkPoolAllocate(capacity * sizeof(*grown)) : NULL;
                        if (grown) continue;
                        WkPlatDebug("WINWDM: executive resource owner pointer not set, no pool\r\n");
                        return;
                    }
                    slot->Owner = pointer;
                    slot->Count = s->Count;
                    slot->Reserved = 0;
                    s->Count = 0;
                }
            } else held = FALSE;
            WkPlatRestore(flags);
            WkPoolFree(grown);
            WkPoolFree(old);
            if (!held) WkPlatDebug("WINWDM: executive resource owner pointer set by a caller that holds nothing\r\n");
            return;
        }
    }
    me = owner();
    if (r->Owner == me) r->Owner = pointer;
    else if ((s = sharerOf(r, me)) != NULL && !s->Reserved) s->Owner = pointer;
    else if (s) {
        /* The slot also holds a waiting request of the same owner (callers
         * outside the threads share one): the hold moves to a slot of its
         * own and the reservation stays. */
        WK_SHARER *p = freeSharer(r);
        if (!p) {
            WkPlatDebug("WINWDM: executive resource owner pointer not set, no pool\r\n");
            return;
        }
        s = slotOf(r, me);             /* the table may have moved */
        p->Owner = pointer;
        p->Count = s->Count;
        p->Reserved = 0;
        s->Count = 0;
    } else WkPlatDebug("WINWDM: executive resource owner pointer set by a caller that holds nothing\r\n");
}

/* WDM 1.20 (the Windows XP DDK's wdm.h, 8896; design record 0040, section
 * 3.2): the caller's exclusive hold, recursion and all, becomes a shared
 * hold of the same count, and the shared waiters are let in at once, past
 * any exclusive waiter, as an exclusive release lets them in. While an
 * exclusive owner holds the resource no share is held and Granted is 0
 * (acquireExclusive takes it only then, and neither grows while Owner is
 * set), and reserveSharer keeps a slot free beyond the reservations, so the
 * conversion finds a slot and allocates nothing; each waiter it lets in has
 * its own reserved slot. The event is set whenever Granted is nonzero,
 * whatever waits: releaseFor's own condition would not set it while an
 * exclusive waiter waits and the resource is shared, which is the state a
 * conversion leaves. Each waiter also wakes at its 10 ms bound. */
static VOID NTAPI exConvertExclusiveToSharedLite(PERESOURCE resource)
{
    WK_RESOURCE *r = resourceOf(resource);
    PVOID me = owner();
    WK_SHARER *s;
    if (!r) return;
    if (!r->Owner || r->Owner != me) {
        WkPlatDebug("WINWDM: executive resource converted by a caller that does not hold it exclusive\r\n");
        return;
    }
    /* The owner's own reserved slot (a caller outside the threads that also
     * waits), else the free one. */
    s = slotOf(r, me);
    if (!s) s = slotOf(r, NULL);
    if (!s) {
        WkPlatDebug("WINWDM: executive resource has no free slot at a conversion\r\n");
        return;
    }
    if (!s->Owner) {
        s->Owner = me;
        s->Count = 0;
        s->Reserved = 0;
    }
    if (!s->Count) ++r->Shared;
    s->Count += r->Recursion;
    r->Owner = NULL;
    r->Recursion = 0;
    if (r->SharedWaiters) {
        r->Granted = r->SharedWaiters;
        ++r->Epoch;
    }
    if (r->Granted) {
        WvKeSetEvent(&r->Wake, 0, FALSE);
        WvKeClearEvent(&r->Wake);
    }
}

static BOOLEAN NTAPI exIsResourceAcquiredExclusiveLite(PERESOURCE resource)
{
    WK_RESOURCE *r = resourceOf(resource);
    BOOLEAN owned;
    ULONG flags;
    if (!WkPlat31IsWindows95()) return r && r->Owner == owner();
    flags = WkPlatDisable();
    owned = r && r->Owner == owner();
    WkPlatRestore(flags);
    return owned;
}

static ULONG NTAPI exIsResourceAcquiredSharedLite(PERESOURCE resource)
{
    WK_RESOURCE *r = resourceOf(resource);
    BOOLEAN hosted95 = WkPlat31IsWindows95();
    ULONG flags, count = 0;
    PVOID me;
    WK_SHARER *s;
    if (!r) return 0;
    flags = hosted95 ? WkPlatDisable() : 0;
    me = owner();
    if (r->Owner == me) count = r->Recursion;
    else if ((s = sharerOf(r, me)) != NULL) count = s->Count;
    if (hosted95) WkPlatRestore(flags);
    return count;
}

static ULONG NTAPI exGetExclusiveWaiterCount(PERESOURCE resource)
{
    WK_RESOURCE *r = resourceOf(resource);
    return r ? r->ExclusiveWaiters : 0;
}

static ULONG NTAPI exGetSharedWaiterCount(PERESOURCE resource)
{
    WK_RESOURCE *r = resourceOf(resource);
    /* Those let in and not yet in are no longer waiting, as on NT. */
    return r && r->SharedWaiters > r->Granted ? r->SharedWaiters - r->Granted : 0;
}

/* ------------------------------------------------------------------ */
/* The exports                                                         */
/* ------------------------------------------------------------------ */

const WK_EXPORT WkSyncExports[] = {
    { "KeRaiseIrql", (PVOID)keRaiseIrql },
    { "KeLowerIrql", (PVOID)keLowerIrql },
    { "ExInterlockedAddUlong", (PVOID)exInterlockedAddUlong },
    { "ExInterlockedFlushSList", (PVOID)exInterlockedFlushSList },
    { "ZwCreateEvent", (PVOID)zwCreateEvent },
    { "ZwOpenEvent", (PVOID)zwOpenEvent },
    { "ZwSetEvent", (PVOID)zwSetEvent },
    { "ExInitializeResourceLite", (PVOID)exInitializeResourceLite },
    { "ExReinitializeResourceLite", (PVOID)exReinitializeResourceLite },
    { "ExDeleteResourceLite", (PVOID)exDeleteResourceLite },
    { "ExAcquireResourceExclusiveLite", (PVOID)exAcquireResourceExclusiveLite },
    { "ExAcquireResourceSharedLite", (PVOID)exAcquireResourceSharedLite },
    { "ExAcquireSharedStarveExclusive", (PVOID)exAcquireSharedStarveExclusive },
    { "ExAcquireSharedWaitForExclusive", (PVOID)exAcquireSharedWaitForExclusive },
    { "ExTryToAcquireResourceExclusiveLite", (PVOID)exTryToAcquireResourceExclusiveLite },
    { "ExReleaseResourceLite", (PVOID)exReleaseResourceLite },
    { "ExReleaseResourceForThreadLite", (PVOID)exReleaseResourceForThreadLite },
    { "ExSetResourceOwnerPointer", (PVOID)exSetResourceOwnerPointer },
    { "ExConvertExclusiveToSharedLite", (PVOID)exConvertExclusiveToSharedLite },
    { "ExIsResourceAcquiredExclusiveLite", (PVOID)exIsResourceAcquiredExclusiveLite },
    { "ExIsResourceAcquiredSharedLite", (PVOID)exIsResourceAcquiredSharedLite },
    { "ExGetExclusiveWaiterCount", (PVOID)exGetExclusiveWaiterCount },
    { "ExGetSharedWaiterCount", (PVOID)exGetSharedWaiterCount },
    { NULL, NULL }
};
