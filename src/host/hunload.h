/* Hosted image unload policy (design record 0047).
 * The owner serializes transitions and blocker snapshots. Unknown lifetime
 * evidence prevents reclamation; HostDevices is not such evidence.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HUNLOAD_H
#define WINWDM_HUNLOAD_H

#include <limits.h>

#define WH_UNLOAD_LOADED 0
#define WH_UNLOAD_CLAIMED 1
#define WH_UNLOAD_CALLING 2
#define WH_UNLOAD_UNMAPPED 3
#define WH_UNLOAD_RESIDENT 4
#define WH_UNLOAD_RELOADING 5

#define WH_UNLOAD_NEW 0
#define WH_UNLOAD_ADDING 1
#define WH_UNLOAD_ACTIVE 2
#define WH_UNLOAD_REMOVING 3
#define WH_UNLOAD_REMOVED 4
#define WH_UNLOAD_ABORTED 5

typedef struct {
    unsigned int Phase;
    unsigned int Devices, Adding, Removing;
    int Removed;
} WH_UNLOAD;

/* One token per membership in a mapping generation, initially all zero.
 * Retain the terminal phase until its node can no longer send a duplicate
 * removal. Tokens and policy storage outlive the mapping they describe. */
typedef struct {
    WH_UNLOAD *Owner;
    unsigned int Phase;
} WH_UNLOAD_DEVICE;

typedef struct {
    unsigned int DeviceObjects, PendingIrps, Work;
    int ReferencesUnknown, IrpsUnknown, WorkUnknown;
} WH_UNLOAD_RUNDOWN;

static __inline void WhUnloadHold(unsigned int *count, int *unknown)
{
    if (*count == UINT_MAX) *unknown = 1;
    else ++*count;
}

static __inline void WhUnloadDrop(unsigned int *count, int *unknown)
{
    if (*count) --*count;
    else *unknown = 1;
}

typedef struct {
    int RundownKnown, DependenciesKnown;
    int OpenHandles, PendingIrps, Work, DeviceObjects;
    int Dependents, Notifications, Retained, Registrations;
} WH_UNLOAD_BLOCKERS;

/* Zero initialization describes a new, successfully loaded image. The
 * entry-failure path must not admit devices. Admission precedes the
 * actual AddDevice call so it cannot race past an unload claim. */
static __inline int WhUnloadAddBegin(WH_UNLOAD *s, WH_UNLOAD_DEVICE *d)
{
    if (s->Phase != WH_UNLOAD_LOADED || d->Owner ||
        d->Phase != WH_UNLOAD_NEW || s->Devices == UINT_MAX)
        return 0;
    d->Owner = s;
    d->Phase = WH_UNLOAD_ADDING;
    ++s->Devices;
    ++s->Adding;
    return 1;
}

/* A failed AddDevice releases its reservation but is not a final removal.
 * Its owner still supplies DeviceObjects/rundown blockers for failed calls
 * that left resources behind. */
static __inline int WhUnloadAddEnd(WH_UNLOAD *s, WH_UNLOAD_DEVICE *d, int success)
{
    if (s->Phase != WH_UNLOAD_LOADED || d->Owner != s ||
        d->Phase != WH_UNLOAD_ADDING)
        return 0;
    --s->Adding;
    if (success) d->Phase = WH_UNLOAD_ACTIVE;
    else { d->Phase = WH_UNLOAD_ABORTED; --s->Devices; }
    return 1;
}

/* STOP and SURPRISE_REMOVAL do not call either removal transition. The
 * membership stays counted throughout final REMOVE dispatch/completion. */
static __inline int WhUnloadRemoveBegin(WH_UNLOAD *s, WH_UNLOAD_DEVICE *d)
{
    if (s->Phase != WH_UNLOAD_LOADED || d->Owner != s ||
        d->Phase != WH_UNLOAD_ACTIVE)
        return 0;
    d->Phase = WH_UNLOAD_REMOVING;
    ++s->Removing;
    return 1;
}

static __inline int WhUnloadRemoveEnd(WH_UNLOAD *s, WH_UNLOAD_DEVICE *d)
{
    if (s->Phase != WH_UNLOAD_LOADED || d->Owner != s ||
        d->Phase != WH_UNLOAD_REMOVING)
        return 0;
    d->Phase = WH_UNLOAD_REMOVED;
    --s->Devices;
    --s->Removing;
    s->Removed = 1;
    return 1;
}

static __inline int WhUnloadRemoveFinish(WH_UNLOAD *s, WH_UNLOAD_DEVICE *d,
    int completed)
{
    if (completed) return WhUnloadRemoveEnd(s, d);
    if (s->Phase != WH_UNLOAD_LOADED || d->Owner != s ||
        d->Phase != WH_UNLOAD_REMOVING) return 0;
    d->Phase = WH_UNLOAD_ACTIVE;
    --s->Removing;
    return 0;
}

static __inline int WhUnloadNeedsRemove(const WH_UNLOAD_DEVICE *members,
    unsigned int count)
{
    unsigned int i;
    for (i = 0; i < count; ++i)
        if (members[i].Phase == WH_UNLOAD_ACTIVE ||
            members[i].Phase == WH_UNLOAD_REMOVING) return 1;
    return 0;
}

static __inline void WhUnloadSnapshot(const WH_UNLOAD_RUNDOWN *r, WH_UNLOAD_BLOCKERS *b)
{
    b->RundownKnown = !r->ReferencesUnknown && !r->IrpsUnknown && !r->WorkUnknown;
    b->DeviceObjects = r->DeviceObjects != 0;
    b->PendingIrps = r->PendingIrps != 0;
    b->Work = r->Work != 0;
}

static __inline int WhRegistrationAdmit(int retiring, int destroying)
{
    return !retiring && !destroying;
}

/* Claim and admission use the same owner lock. Blockers must be sampled
 * with that lock held and their producers must honor the closed admission
 * after a successful claim. A stale, unlocked snapshot is insufficient.
 * passiveSystemThread asserts both execution context requirements. */
static __inline int WhUnloadClaim(WH_UNLOAD *s, int hasUnload,
    int passiveSystemThread, const WH_UNLOAD_BLOCKERS *b)
{
    if (!b || s->Phase != WH_UNLOAD_LOADED || !hasUnload ||
        !passiveSystemThread || !s->Removed || s->Devices || s->Adding ||
        s->Removing || !b->RundownKnown || !b->DependenciesKnown ||
        b->OpenHandles || b->PendingIrps || b->Work || b->DeviceObjects ||
        b->Dependents || b->Notifications || b->Retained || b->Registrations)
        return 0;
    s->Phase = WH_UNLOAD_CLAIMED;
    return 1;
}

/* The service record survives the mapping. Only an unmapped service can
 * begin a new generation. */
static __inline int WhUnloadReloadBegin(WH_UNLOAD *s)
{
    if (s->Phase != WH_UNLOAD_UNMAPPED) return 0;
    s->Phase = WH_UNLOAD_RELOADING;
    return 1;
}

static __inline void WhUnloadReloadEnd(WH_UNLOAD *s, int entered)
{
    if (s->Phase != WH_UNLOAD_RELOADING) return;
    s->Phase = entered ? WH_UNLOAD_LOADED : WH_UNLOAD_UNMAPPED;
    s->Devices = s->Adding = s->Removing = 0;
    s->Removed = 0;
}

/* A failed entry can still have outstanding references. Only a clear
 * snapshot under the owner lock permits detaching the image for cleanup. */
static __inline int WhUnloadReloadFailed(WH_UNLOAD *s, const WH_UNLOAD_BLOCKERS *b)
{
    if (s->Phase != WH_UNLOAD_RELOADING) return 0;
    if (!b->RundownKnown || b->DeviceObjects || b->PendingIrps || b->Work || b->Retained || b->Registrations) {
        s->Phase = WH_UNLOAD_RESIDENT;
        return 0;
    }
    WhUnloadReloadEnd(s, 0);
    return 1;
}

typedef struct {
    void (*Lock)(void *context);
    void (*Unlock)(void *context);
    void (*Unload)(void *context);
    int (*FreeImage)(void *context);
} WH_UNLOAD_OPS;

/* The claim survives both callbacks. Neither runs under the owner lock;
 * Unload may wait for driver-wide resources. The owner, its policy and
 * the ops/context must remain resident after FreeImage. The executor is
 * on the same PASSIVE_LEVEL system thread that claimed the image. */
static __inline int WhUnloadRun(WH_UNLOAD *s,
    const WH_UNLOAD_OPS *ops, void *context)
{
    ops->Lock(context);
    if (s->Phase != WH_UNLOAD_CLAIMED) {
        ops->Unlock(context);
        return 0;
    }
    s->Phase = WH_UNLOAD_CALLING;
    ops->Unlock(context);
    ops->Unload(context);
    {
        int freed = ops->FreeImage(context);
        ops->Lock(context);
        s->Phase = freed ? WH_UNLOAD_UNMAPPED : WH_UNLOAD_RESIDENT;
    }
    ops->Unlock(context);
    return 1;
}

#endif
