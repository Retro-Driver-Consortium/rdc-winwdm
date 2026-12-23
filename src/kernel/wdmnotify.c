/* Plug and Play notification on both backends (design record 0005, section
 * 3.7): the registrations IoRegisterPlugPlayNotification makes and the calls
 * of their routines, at PASSIVE_LEVEL. Each backend's Plug and Play manager
 * says when there is something to tell.
 *
 * A routine may wait, register, and unregister any registration, its own
 * among them, so a walk holds the registration it is calling, not the lock:
 * an entry unregistered meanwhile stays linked until the last call of it
 * returns. The legacy unregister may return while a call is running.
 * Registrations are ordered by sequence so a walk can find its place again.
 * Extended removal closes callback admission and drains running
 * calls before returning, except for self-removal.
 *
 * An interface's change is a notice, told later and in order by the backend's
 * own thread. An arrival is held until the device it is on has started, so
 * that a routine finds a device it can open.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#if defined(WK_HOST) && !defined(WK_HOST_TEST)
#include "../host/host.h"
#else
#include <ntddk.h>
#endif
#include "../host/h600pure.h"
#ifndef WK_HOST
#include "vxd_host.h"
#include "vxd_plat31.h"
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
#if !defined(WK_HOST) || defined(WK_HOST_TEST)
static const GUID profileGuids[3] = {
    { 0xcb3a4001, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* query change */
    { 0xcb3a4003, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* change complete */
    { 0xcb3a4002, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* change cancelled */
};
#endif
static const GUID targetGuids[3] = {
    { 0xcb3a4006, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* query remove */
    { 0xcb3a4007, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* remove cancelled */
    { 0xcb3a4008, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } },   /* remove complete */
};

/* A change of an interface to be told. Link's characters follow. */
typedef struct _WK_NOTICE {
    struct _WK_NOTICE *Next;
    PVOID Owner;                       /* the device's node, opaque */
    GUID Class;
    ULONG Sequence;
    ULONG After;                       /* the registrations to it have been told */
    BOOLEAN Arrival;
    BOOLEAN Held;                      /* its device has not started */
    UNICODE_STRING Link;
    WCHAR Text[1];
} WK_NOTICE;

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
    ULONG Holds;                       /* calls under way, and who primes it */
    BOOLEAN Priming;                   /* existing interfaces are being told */
    WK_NOTICE *Kept;                   /* notices that came meanwhile */
    BOOLEAN Removed;
    BOOLEAN Asked;                     /* told of a query whose outcome it has not been told */
    ULONG AskedIn;                     /* the last profile query it was told of */
    BOOLEAN Rundown;
    WH600_NOTIFY_CALL *Active;
    PKEVENT Drained;
    const void *DrainThread;
} WK_REGISTRATION;

static WK_REGISTRATION *registrations;
static WK_NOTICE *notices;             /* in order */
static WK_NOTICE *reserved;            /* the removals of the interfaces that are enabled */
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
    WK_NOTICE *kept = NULL;
#ifdef WK_HOST
    if (entry->Rundown ? !Wh600NotifyCanReclaim(entry->Removed, entry->Holds, entry->Active) :
            (!entry->Removed || entry->Holds)) {
#else
    if (!entry->Removed || entry->Holds) {
#endif
        WkSvcUnlock(old);
        return;
    }
    kept = entry->Kept;
    while (*link && *link != entry) link = &(*link)->Next;
    if (*link) *link = entry->Next;
    WkSvcUnlock(old);
    while (kept) {
        WK_NOTICE *next = kept->Next;
        WkSvcFree(kept);
        kept = next;
    }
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
    ULONG AskedIn;                     /* only those asked in this profile query, unless 0 */
    ULONG After, Before;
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
            (!walk->Asked || entry->Asked) && (!walk->AskedIn || entry->AskedIn == walk->AskedIn)) break;
    if (entry) {
        walk->After = entry->Sequence;
        ++entry->Holds;
    }
    WkSvcUnlock(old);
    return entry;
}

static NTSTATUS invoke(WK_REGISTRATION *entry, PVOID structure)
{
#if defined(WK_HOST) && !defined(WK_HOST_TEST)
    NTSTATUS status;
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        status = entry->Call(structure, entry->Context);
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
#else
    return entry->Call(structure, entry->Context);
#endif
}

static PVOID notifyThread(VOID)
{
#ifdef WK_HOST
    return KeGetCurrentThread();
#else
    PVOID thread = WkSchedCurrentThread();
    return thread ? thread : (PVOID)WkPlatCurrentThread();
#endif
}

/* Calls the registration nextOf holds and lets it go. */
static NTSTATUS callHeld(WK_REGISTRATION *entry, PVOID structure)
{
    NTSTATUS status;
    KIRQL old;
    if (entry->Rundown) {
        WH600_NOTIFY_CALL call, **link;
#ifdef WK_HOST
        PVOID token;
#endif
        call.Thread = notifyThread();
        old = WkSvcLock();
        if (!Wh600NotifyMayEnter(entry->Removed)) {
            --entry->Holds;
            settle(entry, old);
            return STATUS_SUCCESS;
        }
        /* WINWDM.386 needs no image hold: its Plug and Play manager unmaps
         * only images it refused (vxd_pnp.c), so a started image stays
         * resident, and the registration's driver reference lasts until the
         * last call returns (settle). */
#ifdef WK_HOST
        /* The image hold takes WhGlobalLock. Removal can close admission
         * while the service lock is dropped, so check again before linking. */
        WkSvcUnlock(old);
        token = WkSvcCallEnter(entry->Driver);
        old = WkSvcLock();
        if (!token || !Wh600NotifyMayEnter(entry->Removed)) {
            --entry->Holds;
            settle(entry, old);
            if (token) WkSvcCallLeave(token);
            return STATUS_SUCCESS;
        }
#endif
        call.Next = entry->Active;
        entry->Active = &call;
        WkSvcUnlock(old);
        status = invoke(entry, structure);
        old = WkSvcLock();
        for (link = &entry->Active; *link != &call; link = &(*link)->Next) ;
        *link = call.Next;
        if (entry->Drained && !Wh600NotifyOthersRemain(entry->Active, entry->DrainThread)) {
#ifdef WK_HOST
            KeSetEvent(entry->Drained, IO_NO_INCREMENT, FALSE);
#else
            WvKeSetEvent(entry->Drained, IO_NO_INCREMENT, FALSE);
#endif
        }
        --entry->Holds;
        settle(entry, old);
#ifdef WK_HOST
        WkSvcCallLeave(token);
#endif
        return status;
    }
    status = invoke(entry, structure);
    old = WkSvcLock();
    --entry->Holds;
    settle(entry, old);
    return status;
}

NTSTATUS WkNotifyAdd(ULONG category, const GUID *interfaceClass, PVOID target, PFILE_OBJECT file,
    PDRIVER_OBJECT driver, WK_NOTIFY_CALL call, PVOID context, BOOLEAN prime, PVOID *result)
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
    entry->Holds = prime ? 1 : 0;
    entry->Priming = prime;
    entry->Kept = NULL;
    entry->Removed = entry->Asked = FALSE;
    entry->AskedIn = 0;
#ifdef WK_HOST
    entry->Rundown = WhApproximate600 && WhSystemLevel == WH_LEVEL_600;
#else
    entry->Rundown = WkPlat31WdmLevel() == 0x600;
#endif
    entry->Active = NULL;
    entry->Drained = NULL;
    entry->DrainThread = NULL;
    if (!WkSvcHoldDriver(driver)) {
        WkSvcFree(entry);
        return STATUS_DELETE_PENDING;
    }
    old = WkSvcLock();
    entry->Sequence = ++sequence;
    for (tail = &registrations; *tail; tail = &(*tail)->Next) ;
    *tail = entry;
    WkSvcUnlock(old);
    *result = entry;
    return STATUS_SUCCESS;
}

/* Does not wait for a routine another thread is in: the legacy call's caller
 * may hold a mutex the routine waits for. No call is begun after this. */
NTSTATUS WkNotifyRemove(PVOID registration)
{
    KIRQL old = WkSvcLock();
    WK_REGISTRATION *entry = registrations;
    while (entry && entry != registration) entry = entry->Next;
    if (!entry || entry->Removed) {
        WkSvcUnlock(old);
        return STATUS_INVALID_PARAMETER;
    }
    entry->Removed = TRUE;
    settle(entry, old);
    return STATUS_SUCCESS;
}

NTSTATUS WkNotifyRemoveEx(PVOID registration)
{
    KEVENT drained;
    WK_REGISTRATION *entry;
    PVOID thread = notifyThread();
    KIRQL old;
#ifdef WK_HOST
    KeInitializeEvent(&drained, NotificationEvent, FALSE);
#else
    WvKeInitializeEvent(&drained, NotificationEvent, FALSE);
#endif
    old = WkSvcLock();
    for (entry = registrations; entry && entry != registration; entry = entry->Next) ;
    /* A second unregister of a self-removed handle, even on another
     * thread, is a driver error and receives STATUS_INVALID_PARAMETER. */
    if (!entry || entry->Removed || !entry->Rundown) {
        WkSvcUnlock(old);
        return STATUS_INVALID_PARAMETER;
    }
    entry->Removed = TRUE;
    if (Wh600NotifyRemoval(entry->Active, thread) == WH600_NOTIFY_WAIT) {
        /* Keep the record and the wait event live through the last signal.
         * Selected walkers and the priming thread already hold the record. */
        ++entry->Holds;
        entry->Drained = &drained;
        entry->DrainThread = thread;
        WkSvcUnlock(old);
#if !defined(WK_HOST)
        WvKeWaitForSingleObject(&drained, Executive, KernelMode, FALSE, NULL);
#elif defined(WK_HOST_TEST)
        KeWaitForSingleObject(&drained, Executive, KernelMode, FALSE, NULL);
#else
        WhWaitForSingleObject(&drained, Executive, KernelMode, FALSE, NULL);
#endif
        old = WkSvcLock();
        entry->Drained = NULL;
        entry->DrainThread = NULL;
        --entry->Holds;
    }
    /* Self-removal closes admission immediately. Each callback still owns
     * its hold, so the last caller or walker reclaims the registration. */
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
    walk->AskedIn = 0;
    walk->After = 0;
    walk->Before = before;
}

static VOID callInterface(WK_REGISTRATION *entry, const GUID *class, PUNICODE_STRING link, BOOLEAN arrival)
{
    WK_INTERFACE_NOTIFICATION structure;
    fill(&structure.Header, (USHORT)sizeof(structure), arrival ? &arrivalGuid : &removalGuid);
    structure.InterfaceClass = *class;
    structure.Link = link;
    callHeld(entry, &structure);
}

static WK_NOTICE *newNotice(PVOID owner, const GUID *class, PUNICODE_STRING link, BOOLEAN arrival)
{
    ULONG i, chars = link->Length / sizeof(WCHAR);
    WK_NOTICE *notice = WkSvcAllocate((ULONG)sizeof(*notice) + chars * (ULONG)sizeof(WCHAR));
    if (!notice) return NULL;
    notice->Next = NULL;
    notice->Owner = owner;
    notice->Class = *class;
    notice->Sequence = notice->After = 0;
    notice->Arrival = arrival;
    notice->Held = FALSE;
    for (i = 0; i < chars; ++i) notice->Text[i] = link->Buffer[i];
    notice->Text[chars] = 0;
    notice->Link.Buffer = notice->Text;
    notice->Link.Length = (USHORT)(chars * sizeof(WCHAR));
    notice->Link.MaximumLength = (USHORT)(notice->Link.Length + sizeof(WCHAR));
    return notice;
}

static VOID appendNotice(WK_NOTICE **list, WK_NOTICE *notice)
{
    while (*list) list = &(*list)->Next;
    notice->Next = NULL;
    *list = notice;
}

static BOOLEAN sameLink(const UNICODE_STRING *a, const UNICODE_STRING *b)
{
    USHORT i;
    if (a->Length != b->Length) return FALSE;
    for (i = 0; i < a->Length / sizeof(WCHAR); ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (x >= 'a' && x <= 'z') x = (WCHAR)(x - 32);
        if (y >= 'a' && y <= 'z') y = (WCHAR)(y - 32);
        if (x != y) return FALSE;
    }
    return TRUE;
}

/* An arrival takes its removal's notice with it, so that the removal, which
 * nothing can refuse, has its memory when it comes. */
struct _WK_NOTICE *WkNoticePrepare(const GUID *class, PUNICODE_STRING link)
{
    WK_NOTICE *notice = newNotice(NULL, class, link, TRUE);
    if (!notice) return NULL;
    notice->Next = newNotice(NULL, class, link, FALSE);
    if (notice->Next) return notice;
    WkSvcFree(notice);
    return NULL;
}

VOID WkNoticeDiscard(struct _WK_NOTICE *notice)
{
    if (!notice) return;
    if (notice->Next) WkSvcFree(notice->Next);
    WkSvcFree(notice);
}

/* Takes the notice of link off a list; with held, a held arrival. */
static WK_NOTICE *takeNotice(WK_NOTICE **at, const UNICODE_STRING *link, BOOLEAN held)
{
    WK_NOTICE *notice;
    for (; (notice = *at) != NULL; at = &notice->Next)
        if ((!held || notice->Held) && sameLink(&notice->Link, link)) {
            *at = notice->Next;
            notice->Next = NULL;
            return notice;
        }
    return NULL;
}

BOOLEAN WkNoticeArrival(struct _WK_NOTICE *notice, PVOID owner, BOOLEAN started)
{
    WK_NOTICE *removal = notice->Next, *old;
    KIRQL irql = WkSvcLock();
    old = takeNotice(&reserved, &removal->Link, FALSE);
    appendNotice(&reserved, removal);
    notice->Owner = owner;
    notice->Held = !started;
    if (started) notice->Sequence = ++sequence;
    appendNotice(&notices, notice);
    WkSvcUnlock(irql);
    if (old) WkSvcFree(old);
    return started;
}

/* A removal whose arrival is still held takes it away instead: neither is
 * told. The caller serializes the changes of interfaces. */
BOOLEAN WkNoticeRemoval(PUNICODE_STRING link)
{
    WK_NOTICE *held, *removal;
    KIRQL old = WkSvcLock();
    removal = takeNotice(&reserved, link, FALSE);
    held = takeNotice(&notices, link, TRUE);
    if (removal && !held) {
        removal->Sequence = ++sequence;
        appendNotice(&notices, removal);
    }
    WkSvcUnlock(old);
    if (held) {
        WkSvcFree(held);
        if (removal) WkSvcFree(removal);
    }
    return removal && !held;
}

BOOLEAN WkNoticeHeld(PUNICODE_STRING link)
{
    WK_NOTICE *notice;
    KIRQL old = WkSvcLock();
    for (notice = notices; notice && !(notice->Held && sameLink(&notice->Link, link)); notice = notice->Next) ;
    WkSvcUnlock(old);
    return notice != NULL;
}

/* The held ones go behind what is already to be told, in their own order. */
BOOLEAN WkNoticeStarted(PVOID owner)
{
    WK_NOTICE **at = &notices, *mine = NULL, *notice;
    BOOLEAN any;
    KIRQL old = WkSvcLock();
    while ((notice = *at) != NULL) {
        if (!notice->Held || notice->Owner != owner) {
            at = &notice->Next;
            continue;
        }
        *at = notice->Next;
        notice->Held = FALSE;
        notice->Sequence = 0;
        appendNotice(&mine, notice);
    }
    any = mine != NULL;
    while ((notice = mine) != NULL) {
        mine = notice->Next;
        notice->Sequence = ++sequence;
        appendNotice(&notices, notice);
    }
    WkSvcUnlock(old);
    return any;
}

VOID WkNoticeDrop(PVOID owner)
{
    WK_NOTICE **at = &notices, *gone = NULL, *notice, *removal;
    KIRQL old = WkSvcLock();
    while ((notice = *at) != NULL)
        if (notice->Held && notice->Owner == owner) {
            *at = notice->Next;
            notice->Next = gone;
            gone = notice;
            removal = takeNotice(&reserved, &notice->Link, FALSE);
            if (removal) {
                removal->Next = gone;
                gone = removal;
            }
        } else at = &notice->Next;
    WkSvcUnlock(old);
    while ((notice = gone) != NULL) {
        gone = notice->Next;
        WkSvcFree(notice);
    }
}

/* A registration that is being told of existing interfaces keeps the notice
 * for after them: WkNotifyPrimed tells it. */
enum { KEEP_CALL, KEEP_KEPT, KEEP_NO_MEMORY };
static int keepForPriming(WK_REGISTRATION *entry, WK_NOTICE *notice)
{
    WK_NOTICE *copy;
    KIRQL old;
    if (!entry->Priming) return KEEP_CALL;
    copy = newNotice(notice->Owner, &notice->Class, &notice->Link, notice->Arrival);
    old = WkSvcLock();
    if (!entry->Priming) {             /* primed meanwhile */
        WkSvcUnlock(old);
        if (copy) WkSvcFree(copy);
        return KEEP_CALL;
    }
    if (copy) appendNotice(&entry->Kept, copy);
    --entry->Holds;
    settle(entry, old);
    return copy ? KEEP_KEPT : KEEP_NO_MEMORY;
}

/* One caller at a time: the backend's thread. FALSE when there was no memory
 * to go on with: the notice is first in the list again, from the registration
 * it stopped at, and the caller calls again after a while. */
BOOLEAN WkNoticeTell(VOID)
{
    for (;;) {
        WK_NOTICE **at = &notices, *notice;
        WK_REGISTRATION *entry;
        WK_WALK walk;
        ULONG place;
        KIRQL old = WkSvcLock();
        while (*at && (*at)->Held) at = &(*at)->Next;
        notice = *at;
        if (notice) *at = notice->Next;
        WkSvcUnlock(old);
        if (!notice) return TRUE;
        startWalk(&walk, WK_NOTIFY_INTERFACE, notice->Sequence);
        walk.Class = &notice->Class;
        walk.After = notice->After;
        while (place = walk.After, (entry = nextOf(&walk)) != NULL) {
            int keep = keepForPriming(entry, notice);
            if (keep == KEEP_CALL) callInterface(entry, &notice->Class, &notice->Link, notice->Arrival);
            else if (keep == KEEP_NO_MEMORY) {
                notice->After = place;
                old = WkSvcLock();
                notice->Next = notices;
                notices = notice;
                WkSvcUnlock(old);
                return FALSE;
            }
        }
        WkSvcFree(notice);
    }
}

VOID WkNotifyExisting(PVOID registration, const GUID *interfaceClass, PUNICODE_STRING link)
{
    GUID class = *interfaceClass;      /* the caller's may be paged */
    WK_REGISTRATION *entry;
    WK_WALK walk;
    startWalk(&walk, WK_NOTIFY_INTERFACE, (ULONG)-1);
    walk.Only = registration;
    if ((entry = nextOf(&walk)) != NULL) callInterface(entry, &class, link, TRUE);
}

VOID WkNotifyPrimed(PVOID registration)
{
    WK_REGISTRATION *entry = registration;       /* held since WkNotifyAdd */
    for (;;) {
        KIRQL old = WkSvcLock();
        WK_NOTICE *notice = entry->Kept;
        BOOLEAN tell;
        if (!notice) {
            entry->Priming = FALSE;
            --entry->Holds;
            settle(entry, old);
            return;
        }
        entry->Kept = notice->Next;
        tell = !entry->Removed;
        if (tell) ++entry->Holds;
        WkSvcUnlock(old);
        if (tell) callInterface(entry, &notice->Class, &notice->Link, notice->Arrival);
        WkSvcFree(notice);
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
        status = callHeld(entry, &structure);
        if (event != WK_TARGET_QUERY_REMOVE || NT_SUCCESS(status)) continue;
        /* The one that refused and those asked before it: the removal will
         * not come. */
        WkNotifyTarget(target, WK_TARGET_CANCELLED);
        return status;
    }
    return STATUS_SUCCESS;
}

#if !defined(WK_HOST) || defined(WK_HOST_TEST)
/* The query told whose outcome has not been, by its walk's sequence number;
 * 0 when there is none. The caller's one thread alone uses it. */
static ULONG profileQuery;

static VOID tellProfile(ULONG event, ULONG askedIn, WK_PROFILE_REFUSED refused)
{
    WK_NOTIFICATION structure;         /* HWPROFILE_CHANGE_NOTIFICATION has no more */
    WK_REGISTRATION *entry;
    WK_WALK walk;
    startWalk(&walk, WK_NOTIFY_PROFILE, WkNotifySequence());
    walk.AskedIn = askedIn;
    if (event == WK_PROFILE_QUERY) profileQuery = walk.Before;
    while ((entry = nextOf(&walk)) != NULL) {
        NTSTATUS status;
        KIRQL old = WkSvcLock();
        ++entry->Holds;                /* its driver is named after the call */
        if (event == WK_PROFILE_QUERY) entry->AskedIn = walk.Before;
        WkSvcUnlock(old);
        fill(&structure, (USHORT)sizeof(structure), &profileGuids[event - WK_PROFILE_QUERY]);
        status = callHeld(entry, &structure);
        if (event == WK_PROFILE_QUERY && !NT_SUCCESS(status) && refused) refused(entry->Driver, status);
        old = WkSvcLock();
        --entry->Holds;
        settle(entry, old);
    }
}

VOID WkNotifyProfile(ULONG event, WK_PROFILE_REFUSED refused)
{
    /* No event says which query it ends, so it ends the last one told. A
     * second query, or a loss, closes it before anything else is told. */
    if (event != WK_PROFILE_CHANGED && profileQuery)
        tellProfile(WK_PROFILE_CANCELLED, profileQuery, refused);
    profileQuery = 0;
    if (event == WK_PROFILE_QUERY || event == WK_PROFILE_CHANGED) tellProfile(event, 0, refused);
}
#endif

NTSTATUS WkNotifyCustomCheck(PVOID structure)
{
    WK_REMOVAL_NOTIFICATION *custom = structure;
    ULONG i;
    /* The fixed part of TARGET_DEVICE_CUSTOM_NOTIFICATION reaches through
     * NameBufferOffset, a LONG after FileObject (wdm.h); its size is
     * checked before any member past Size is read. */
    if (!custom || custom->Header.Size < sizeof(*custom) + sizeof(LONG)) return STATUS_INVALID_PARAMETER;
    if (custom->File) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < 3; ++i)
        if (sameGuid(&custom->Header.Event, &targetGuids[i])) return STATUS_INVALID_DEVICE_REQUEST;
    return STATUS_SUCCESS;
}

NTSTATUS WkNotifyCustom(PVOID target, PVOID structure)
{
    WK_REMOVAL_NOTIFICATION *custom = structure;
    WK_REGISTRATION *entry;
    WK_WALK walk;
    NTSTATUS status = WkNotifyCustomCheck(structure);
    if (!NT_SUCCESS(status)) return status;
    startWalk(&walk, WK_NOTIFY_TARGET, WkNotifySequence());
    walk.Target = target;
    while ((entry = nextOf(&walk)) != NULL) {
        custom->File = entry->File;
        callHeld(entry, structure);
    }
    custom->File = NULL;
    return STATUS_SUCCESS;
}
