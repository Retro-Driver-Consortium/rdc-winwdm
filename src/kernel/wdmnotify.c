/* Plug and Play notification on both backends (design record 0005, section
 * 3.7): the registrations IoRegisterPlugPlayNotification makes and the calls
 * of their routines, at PASSIVE_LEVEL. Each backend's Plug and Play manager
 * says when there is something to tell.
 *
 * A routine may wait, register, and unregister any registration, its own
 * among them, so a walk holds the registration it is calling, not the lock:
 * an entry unregistered meanwhile stays linked until the last call of it
 * returns. Registrations are kept in the order of their sequence numbers,
 * which is how a walk finds its place again.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_HOST
#include "../host/host.h"
#else
#include <ntddk.h>
#endif
#include "wdmsvc.h"
#include "wdmnotify.h"

/* The DDK's notification structures, by their common first members. */
typedef struct {
    USHORT Version, Size;
    GUID Event;
} WK_NOTIFICATION;
typedef struct {
    WK_NOTIFICATION Header;
    GUID InterfaceClass;
    PUNICODE_STRING Link;
} WK_INTERFACE_NOTIFICATION;
typedef struct {
    WK_NOTIFICATION Header;
    PFILE_OBJECT File;
} WK_REMOVAL_NOTIFICATION;             /* TARGET_DEVICE_CUSTOM_NOTIFICATION begins the same */

static const GUID arrivalGuid = { 0xcb3a4004, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } };
static const GUID removalGuid = { 0xcb3a4005, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } };
static const GUID targetGuids[3] = {
    { 0xcb3a4006, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* query remove */
    { 0xcb3a4007, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* remove cancelled */
    { 0xcb3a4008, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* remove complete */
};

/* One call under way, on its caller's stack. */
typedef struct _WK_CALL {
    struct _WK_CALL *Next;
    PVOID Thread;
} WK_CALL;

typedef struct _WK_REGISTRATION {
    struct _WK_REGISTRATION *Next;
    ULONG Category;
    ULONG Sequence;
    GUID Class;
    PVOID Target;
    PFILE_OBJECT File;                 /* not referenced, as documented */
    PDRIVER_OBJECT Driver;
    WK_NOTIFY_CALL Call;
    PVOID Context;
    WK_CALL *Calls;
    ULONG Waiters;
    BOOLEAN Removed;
    BOOLEAN Asked;                     /* told of a query whose outcome it has not been told */
    KEVENT Returned;
} WK_REGISTRATION;

static WK_REGISTRATION *registrations;
static ULONG sequence;

static BOOLEAN sameGuid(const GUID *a, const GUID *b)
{
    const UCHAR *x = (const UCHAR *)a, *y = (const UCHAR *)b;
    ULONG i;
    for (i = 0; i < sizeof(GUID); ++i) if (x[i] != y[i]) return FALSE;
    return TRUE;
}

ULONG WkNotifySequence(VOID)
{
    KIRQL old = WkSvcLock();
    ULONG number = ++sequence;
    WkSvcUnlock(old);
    return number;
}

/* Gives the lock back, and an unregistered entry once nothing uses it. */
static VOID settle(WK_REGISTRATION *entry, KIRQL old)
{
    WK_REGISTRATION **link = &registrations;
    if (!entry->Removed || entry->Calls || entry->Waiters) {
        WkSvcUnlock(old);
        return;
    }
    while (*link && *link != entry) link = &(*link)->Next;
    if (*link) *link = entry->Next;
    WkSvcUnlock(old);
    WkSvcReleaseDriver(entry->Driver);
    WkSvcFree(entry);
}

/* What a walk looks for; a registration made after it began is not for it. */
typedef struct {
    ULONG Category;
    const GUID *Class;                 /* in memory that is never paged */
    PVOID Target;
    PVOID Only;
    BOOLEAN Asked;                     /* only those asked */
    ULONG After, Before;
    WK_CALL Call;
} WK_WALK;

/* The next registration of the walk, held; NULL at its end. */
static WK_REGISTRATION *nextOf(WK_WALK *walk)
{
    KIRQL old = WkSvcLock();
    WK_REGISTRATION *entry;
    for (entry = registrations; entry; entry = entry->Next)
        if (!entry->Removed && entry->Sequence > walk->After && entry->Sequence < walk->Before &&
            entry->Category == walk->Category && (!walk->Only || entry == walk->Only) &&
            (!walk->Class || sameGuid(&entry->Class, walk->Class)) &&
            (walk->Category != WK_NOTIFY_TARGET || entry->Target == walk->Target) &&
            (!walk->Asked || entry->Asked)) break;
    if (entry) {
        walk->After = entry->Sequence;
        walk->Call.Thread = WkSvcThread();
        walk->Call.Next = entry->Calls;
        entry->Calls = &walk->Call;
    }
    WkSvcUnlock(old);
    return entry;
}

/* Calls the registration nextOf holds and lets it go. */
static NTSTATUS callHeld(WK_WALK *walk, WK_REGISTRATION *entry, PVOID structure)
{
    NTSTATUS status = entry->Call(structure, entry->Context);
    WK_CALL **link;
    KIRQL old = WkSvcLock();
    for (link = &entry->Calls; *link != &walk->Call; link = &(*link)->Next) ;
    *link = walk->Call.Next;
    WkSvcSignal(&entry->Returned);
    settle(entry, old);
    return status;
}

NTSTATUS WkNotifyAdd(ULONG category, const GUID *interfaceClass, PVOID target, PFILE_OBJECT file,
    PDRIVER_OBJECT driver, WK_NOTIFY_CALL call, PVOID context, PVOID *result)
{
    WK_REGISTRATION *entry, **tail;
    KIRQL old;
    if (!call || !result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    entry = WkSvcAllocate(sizeof(*entry));
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    if (interfaceClass) entry->Class = *interfaceClass;
    entry->Next = NULL;
    entry->Category = category;
    entry->Target = target;
    entry->File = file;
    entry->Driver = driver;
    entry->Call = call;
    entry->Context = context;
    entry->Calls = NULL;
    entry->Waiters = 0;
    entry->Removed = entry->Asked = FALSE;
    WkSvcInitializeEvent(&entry->Returned);
    WkSvcHoldDriver(driver);
    old = WkSvcLock();
    entry->Sequence = ++sequence;
    for (tail = &registrations; *tail; tail = &(*tail)->Next) ;
    *tail = entry;
    WkSvcUnlock(old);
    *result = entry;
    return STATUS_SUCCESS;
}

/* Waits for the routine to return when another thread is in it, so that its
 * driver may go once this returns; a routine that unregisters itself is not
 * waited for, and no wait is made where none is possible. */
NTSTATUS WkNotifyRemove(PVOID registration)
{
    BOOLEAN wait = WkSvcCanWait();
    PVOID thread = WkSvcThread();
    KIRQL old = WkSvcLock();
    WK_REGISTRATION *entry = registrations;
    while (entry && entry != registration) entry = entry->Next;
    if (!entry || entry->Removed) {
        WkSvcUnlock(old);
        return STATUS_INVALID_PARAMETER;
    }
    entry->Removed = TRUE;
    ++entry->Waiters;
    while (wait) {
        WK_CALL *call = entry->Calls;
        while (call && call->Thread == thread) call = call->Next;
        if (!call) break;
        WkSvcUnlock(old);
        WkSvcWait(&entry->Returned);
        old = WkSvcLock();
    }
    --entry->Waiters;
    settle(entry, old);
    return STATUS_SUCCESS;
}

static VOID fill(WK_NOTIFICATION *header, USHORT size, const GUID *event)
{
    header->Version = 1;
    header->Size = size;
    header->Event = *event;
}

static VOID startWalk(WK_WALK *walk, ULONG category, ULONG before)
{
    walk->Category = category;
    walk->Class = NULL;
    walk->Target = walk->Only = NULL;
    walk->Asked = FALSE;
    walk->After = 0;
    walk->Before = before;
}

VOID WkNotifyInterface(PVOID only, const GUID *interfaceClass, PUNICODE_STRING link, BOOLEAN arrival, ULONG when)
{
    WK_INTERFACE_NOTIFICATION structure;
    GUID class = *interfaceClass;      /* the caller's may be paged */
    WK_REGISTRATION *entry;
    WK_WALK walk;
    startWalk(&walk, WK_NOTIFY_INTERFACE, only ? ~0UL : when);
    walk.Only = only;
    walk.Class = &class;
    while ((entry = nextOf(&walk)) != NULL) {
        fill(&structure.Header, (USHORT)sizeof(structure), arrival ? &arrivalGuid : &removalGuid);
        structure.InterfaceClass = class;
        structure.Link = link;
        callHeld(&walk, entry, &structure);
    }
}

NTSTATUS WkNotifyTarget(PVOID target, ULONG event)
{
    WK_REMOVAL_NOTIFICATION structure;
    WK_REGISTRATION *entry;
    WK_WALK walk;
    NTSTATUS status;
    startWalk(&walk, WK_NOTIFY_TARGET, WkNotifySequence());
    walk.Target = target;
    walk.Asked = event == WK_TARGET_CANCELLED;
    while ((entry = nextOf(&walk)) != NULL) {
        fill(&structure.Header, (USHORT)sizeof(structure), &targetGuids[event]);
        structure.File = entry->File;
        entry->Asked = event == WK_TARGET_QUERY_REMOVE;
        status = callHeld(&walk, entry, &structure);
        if (event != WK_TARGET_QUERY_REMOVE || NT_SUCCESS(status)) continue;
        /* The one that refused and those asked before it: the removal will
         * not come. */
        WkNotifyTarget(target, WK_TARGET_CANCELLED);
        return status;
    }
    return STATUS_SUCCESS;
}

NTSTATUS WkNotifyCustom(PVOID target, PVOID structure)
{
    WK_REMOVAL_NOTIFICATION *custom = structure;
    WK_REGISTRATION *entry;
    WK_WALK walk;
    ULONG i;
    if (!custom || custom->File || custom->Header.Size < sizeof(*custom)) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < 3; ++i)
        if (sameGuid(&custom->Header.Event, &targetGuids[i])) return STATUS_INVALID_DEVICE_REQUEST;
    startWalk(&walk, WK_NOTIFY_TARGET, WkNotifySequence());
    walk.Target = target;
    while ((entry = nextOf(&walk)) != NULL) {
        custom->File = entry->File;
        callHeld(&walk, entry, structure);
    }
    custom->File = NULL;
    return STATUS_SUCCESS;
}
