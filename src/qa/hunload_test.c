/* Native tests of the hosted unload policy, design record 0047.
 * Native fixtures exercise the shared policy and executor.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include "../host/hunload.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const WH_UNLOAD_BLOCKERS clear = { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0 };

typedef struct {
    WH_UNLOAD State;
    WH_UNLOAD_DEVICE DuringUnload;
    pthread_mutex_t Lock;
    int Held, Calls, Frees, Order;
    int Bad, AddAccepted, NestedAccepted, KeepImage;
} FAKE;

static const WH_UNLOAD_OPS ops;

static void ownerLock(void *context)
{
    FAKE *f = context;
    if (pthread_mutex_lock(&f->Lock)) f->Bad = 1;
    if (f->Held) f->Bad = 1;
    f->Held = 1;
}

static void ownerUnlock(void *context)
{
    FAKE *f = context;
    if (!f->Held) f->Bad = 1;
    f->Held = 0;
    if (pthread_mutex_unlock(&f->Lock)) f->Bad = 1;
}

static void unload(void *context)
{
    FAKE *f = context;
    if (f->Held || f->State.Phase != WH_UNLOAD_CALLING || f->Order) f->Bad = 1;
    ++f->Calls;
    f->Order = 1;
    ownerLock(f);
    f->AddAccepted = WhUnloadAddBegin(&f->State, &f->DuringUnload);
    ownerUnlock(f);
    f->NestedAccepted = WhUnloadRun(&f->State, &ops, f);
    f->Order = 2;
}

static int freeImage(void *context)
{
    FAKE *f = context;
    if (f->Held || f->State.Phase != WH_UNLOAD_CALLING || f->Order != 2 || f->Calls != 1) f->Bad = 1;
    if (f->KeepImage) return 0;
    ++f->Frees;
    f->Order = 3;
    return 1;
}

static const WH_UNLOAD_OPS ops = { ownerLock, ownerUnlock, unload, freeImage };

static void fakeInit(FAKE *f)
{
    memset(f, 0, sizeof(*f));
    CHECK(pthread_mutex_init(&f->Lock, NULL) == 0);
}

static void fakeEnd(FAKE *f)
{
    CHECK(!f->Bad && !f->Held);
    CHECK(pthread_mutex_destroy(&f->Lock) == 0);
}

static void added(WH_UNLOAD *s, WH_UNLOAD_DEVICE *d)
{
    CHECK(WhUnloadAddBegin(s, d));
    CHECK(s->Devices != 0 && s->Adding != 0);
    CHECK(WhUnloadAddEnd(s, d, 1));
    CHECK(d->Phase == WH_UNLOAD_ACTIVE);
}

static void removed(WH_UNLOAD *s, WH_UNLOAD_DEVICE *d)
{
    CHECK(WhUnloadRemoveBegin(s, d));
    CHECK(!WhUnloadClaim(s, 1, 1, &clear));
    CHECK(WhUnloadRemoveEnd(s, d));
    CHECK(d->Phase == WH_UNLOAD_REMOVED);
}

static void lastDevice(void)
{
    FAKE f;
    WH_UNLOAD_DEVICE d = { 0 }, later = { 0 };
    fakeInit(&f);
    CHECK(!WhUnloadClaim(&f.State, 1, 1, &clear));
    CHECK(!WhUnloadRun(&f.State, &ops, &f));
    added(&f.State, &d);
    removed(&f.State, &d);
    CHECK(!WhUnloadRemoveBegin(&f.State, &d));
    CHECK(!WhUnloadRemoveEnd(&f.State, &d));
    CHECK(!f.State.Devices && !f.State.Adding && !f.State.Removing);
    CHECK(!WhUnloadClaim(&f.State, 0, 1, &clear));
    CHECK(!WhUnloadClaim(&f.State, 1, 0, &clear));
    CHECK(!WhUnloadClaim(&f.State, 1, 1, NULL));
    CHECK(f.State.Phase == WH_UNLOAD_LOADED);
    CHECK(WhUnloadClaim(&f.State, 1, 1, &clear));
    CHECK(!WhUnloadClaim(&f.State, 1, 1, &clear));
    CHECK(!WhUnloadAddBegin(&f.State, &later));
    CHECK(WhUnloadRun(&f.State, &ops, &f));
    CHECK(f.Calls == 1 && f.Frees == 1 && f.Order == 3);
    CHECK(!f.AddAccepted && !f.NestedAccepted);
    CHECK(f.State.Phase == WH_UNLOAD_UNMAPPED);
    CHECK(!WhUnloadRun(&f.State, &ops, &f));
    CHECK(!WhUnloadAddBegin(&f.State, &later));
    CHECK(!WhUnloadRemoveEnd(&f.State, &d));
    CHECK(f.Calls == 1 && f.Frees == 1);
    fakeEnd(&f);
}

static void twoDevices(void)
{
    WH_UNLOAD s = { 0 };
    WH_UNLOAD_DEVICE a = { 0 }, b = { 0 };
    added(&s, &a);
    added(&s, &b);
    removed(&s, &a);
    CHECK(s.Devices == 1);
    CHECK(!WhUnloadClaim(&s, 1, 1, &clear));
    CHECK(!WhUnloadRemoveBegin(&s, &a));
    CHECK(!WhUnloadRemoveEnd(&s, &a));
    CHECK(s.Devices == 1);
    /* A stopped or surprise-removed device retains its membership. */
    CHECK(b.Phase == WH_UNLOAD_ACTIVE);
    CHECK(!WhUnloadClaim(&s, 1, 1, &clear));
    removed(&s, &b);
    CHECK(WhUnloadClaim(&s, 1, 1, &clear));
}

static void blockers(void)
{
    WH_UNLOAD s = { 0 };
    WH_UNLOAD_DEVICE d = { 0 };
    WH_UNLOAD_BLOCKERS b;
    int i;
    added(&s, &d);
    removed(&s, &d);
    for (i = 0; i < 9; ++i) {
        b = clear;
        switch (i) {
        case 0: b.RundownKnown = 0; break;
        case 1: b.DependenciesKnown = 0; break;
        case 2: b.OpenHandles = 1; break;
        case 3: b.PendingIrps = 1; break;
        case 4: b.Work = 1; break;
        case 5: b.DeviceObjects = 1; break;
        case 6: b.Dependents = 1; break;
        case 7: b.Notifications = 1; break;
        default: b.Retained = 1; break;
        }
        CHECK(!WhUnloadClaim(&s, 1, 1, &b));
        CHECK(s.Phase == WH_UNLOAD_LOADED);
    }
    /* Work and an IRP outlive final REMOVE. A later retry sees them drain. */
    b = clear; b.Work = b.PendingIrps = 1;
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    b.Work = 0;
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    b.PendingIrps = 0;
    CHECK(WhRegistrationAdmit(0, 0));
    b.Registrations = 1;
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    CHECK(s.Phase == WH_UNLOAD_LOADED);
    b.Registrations = 0;
    CHECK(WhUnloadClaim(&s, 1, 1, &b));
    CHECK(!WhRegistrationAdmit(s.Phase == WH_UNLOAD_CLAIMED, 0));
    CHECK(!WhRegistrationAdmit(0, 1));   /* Image detached before object destruction. */
}

static void additionWins(void)
{
    WH_UNLOAD s = { 0 }, other = { 0 };
    WH_UNLOAD_DEVICE a = { 0 }, b = { 0 };
    added(&s, &a);
    removed(&s, &a);
    CHECK(WhUnloadAddBegin(&s, &b));
    CHECK(!WhUnloadClaim(&s, 1, 1, &clear));
    CHECK(!WhUnloadRemoveBegin(&s, &b));
    CHECK(!WhUnloadAddEnd(&other, &b, 1));
    CHECK(!WhUnloadAddBegin(&s, &b));
    CHECK(WhUnloadAddEnd(&s, &b, 1));
    CHECK(!WhUnloadAddEnd(&s, &b, 1));
    CHECK(!WhUnloadClaim(&s, 1, 1, &clear));
    CHECK(!WhUnloadRemoveBegin(&other, &b));
    CHECK(!WhUnloadRemoveEnd(&other, &b));
    removed(&s, &b);
    CHECK(WhUnloadClaim(&s, 1, 1, &clear));
}

static void failedAddition(void)
{
    WH_UNLOAD s = { 0 };
    WH_UNLOAD_DEVICE a = { 0 }, b = { 0 };
    CHECK(WhUnloadAddBegin(&s, &a));
    CHECK(WhUnloadAddEnd(&s, &a, 0));
    CHECK(!s.Devices && !s.Adding && !s.Removed);
    CHECK(!WhUnloadRemoveBegin(&s, &a));
    CHECK(!WhUnloadAddEnd(&s, &a, 0));
    CHECK(!WhUnloadClaim(&s, 1, 1, &clear));
    added(&s, &b);
    removed(&s, &b);
    CHECK(WhUnloadClaim(&s, 1, 1, &clear));
}

static void reload(void)
{
    FAKE old, fresh;
    WH_UNLOAD_DEVICE a = { 0 }, b = { 0 };
    fakeInit(&old); fakeInit(&fresh);
    added(&old.State, &a);
    removed(&old.State, &a);
    CHECK(WhUnloadClaim(&old.State, 1, 1, &clear));
    CHECK(WhUnloadRun(&old.State, &ops, &old));
    CHECK(WhUnloadReloadBegin(&old.State));
    CHECK(!WhUnloadReloadBegin(&old.State));
    CHECK(!WhUnloadAddBegin(&old.State, &b));
    WhUnloadReloadEnd(&old.State, 0);
    CHECK(old.State.Phase == WH_UNLOAD_UNMAPPED);
    CHECK(WhUnloadReloadBegin(&old.State));
    WhUnloadReloadEnd(&old.State, 1);
    CHECK(old.State.Phase == WH_UNLOAD_LOADED && !old.State.Removed);
    CHECK(!WhUnloadClaim(&old.State, 1, 1, &clear));
    CHECK(!WhUnloadRemoveFinish(&old.State, &a, 1));
    CHECK(!WhUnloadAddBegin(&old.State, &a));
    CHECK(!WhUnloadRemoveEnd(&fresh.State, &a));
    CHECK(!WhUnloadAddBegin(&fresh.State, &a));
    added(&fresh.State, &b);
    removed(&fresh.State, &b);
    CHECK(WhUnloadClaim(&fresh.State, 1, 1, &clear));
    CHECK(WhUnloadRun(&fresh.State, &ops, &fresh));
    CHECK(old.Calls == 1 && fresh.Calls == 1 && old.Frees == 1 && fresh.Frees == 1);
    fakeEnd(&fresh); fakeEnd(&old);
}

static void failedReloadEntry(void)
{
    WH_UNLOAD s = { WH_UNLOAD_UNMAPPED, 0, 0, 0, 0 };
    WH_UNLOAD_DEVICE d = { 0 };
    CHECK(WhUnloadReloadBegin(&s));
    CHECK(WhUnloadReloadFailed(&s, &clear));
    CHECK(s.Phase == WH_UNLOAD_UNMAPPED && !s.Devices && !s.Removed);
    CHECK(!WhUnloadAddBegin(&s, &d));
    CHECK(WhUnloadReloadBegin(&s));
    WhUnloadReloadEnd(&s, 1);
    added(&s, &d);
}

static void retainedAfterFailedReloadEntry(void)
{
    unsigned int i;
    for (i = 0; i < 8; ++i) {
        WH_UNLOAD s = { WH_UNLOAD_UNMAPPED, 0, 0, 0, 0 };
        WH_UNLOAD_DEVICE d = { 0 };
        WH_UNLOAD_RUNDOWN r = { 0 };
        WH_UNLOAD_BLOCKERS b = clear;
        switch (i) {
        case 0: r.DeviceObjects = 1; break;
        case 1: r.PendingIrps = 1; break;
        case 2: r.Work = 1; break;
        case 3: r.ReferencesUnknown = 1; break;
        case 4: r.IrpsUnknown = 1; break;
        case 5: r.WorkUnknown = 1; break;
        case 6: b.Registrations = 1; break;
        default: b.Retained = 1; break;
        }
        WhUnloadSnapshot(&r, &b);
        CHECK(WhUnloadReloadBegin(&s));
        CHECK(!WhUnloadReloadFailed(&s, &b));
        CHECK(s.Phase == WH_UNLOAD_RESIDENT);
        WhUnloadReloadEnd(&s, 0);             /* caller's failure fallback */
        CHECK(!WhUnloadReloadFailed(&s, &clear));
        CHECK(s.Phase == WH_UNLOAD_RESIDENT);
        CHECK(!WhUnloadReloadBegin(&s));
        CHECK(!WhUnloadAddBegin(&s, &d));
    }
}

typedef struct {
    FAKE *Owner;
    WH_UNLOAD_DEVICE Device;
    int Added, Claimed;
} RACE;

static void *raceAdd(void *context)
{
    RACE *r = context;
    ownerLock(r->Owner);
    r->Added = WhUnloadAddBegin(&r->Owner->State, &r->Device);
    ownerUnlock(r->Owner);
    return NULL;
}

static void *raceClaim(void *context)
{
    RACE *r = context;
    ownerLock(r->Owner);
    r->Claimed = WhUnloadClaim(&r->Owner->State, 1, 1, &clear);
    ownerUnlock(r->Owner);
    return NULL;
}

static void racedAddition(void)
{
    FAKE f;
    WH_UNLOAD_DEVICE a = { 0 };
    RACE r;
    pthread_t adder, claimer;
    int ac, cc, drained = 1;
    fakeInit(&f);
    added(&f.State, &a);
    removed(&f.State, &a);
    memset(&r, 0, sizeof(r)); r.Owner = &f;
    ac = pthread_create(&adder, NULL, raceAdd, &r);
    cc = pthread_create(&claimer, NULL, raceClaim, &r);
    CHECK(ac == 0 && cc == 0);
    if (!ac) CHECK(pthread_join(adder, NULL) == 0);
    if (!cc) CHECK(pthread_join(claimer, NULL) == 0);
    if (!ac && !cc) {
        CHECK(r.Added + r.Claimed == 1);
        if (r.Added) {
            drained = WhUnloadAddEnd(&f.State, &r.Device, 1);
            drained = WhUnloadRemoveBegin(&f.State, &r.Device) && drained;
            drained = WhUnloadRemoveEnd(&f.State, &r.Device) && drained;
            drained = WhUnloadClaim(&f.State, 1, 1, &clear) && drained;
        }
        CHECK(drained);
        CHECK(WhUnloadRun(&f.State, &ops, &f));
        CHECK(f.Calls == 1 && f.Frees == 1);
    }
    fakeEnd(&f);
}

static void removalAndRundown(void)
{
    WH_UNLOAD s = { 0 };
    WH_UNLOAD_DEVICE lower = { 0 }, function = { 0 }, upper = { 0 };
    WH_UNLOAD_RUNDOWN r = { 0 };
    WH_UNLOAD_BLOCKERS b = clear;
    added(&s, &lower);
    added(&s, &function);
    CHECK(WhUnloadAddBegin(&s, &upper));
    CHECK(WhUnloadAddEnd(&s, &upper, 0));   /* partial construction */
    CHECK(WhUnloadRemoveBegin(&s, &lower));
    CHECK(WhUnloadRemoveBegin(&s, &function));
    CHECK(!WhUnloadRemoveBegin(&s, &upper));
    CHECK(!WhUnloadRemoveFinish(&s, &lower, 0));    /* no IRP allocated */
    CHECK(!WhUnloadRemoveFinish(&s, &function, 0));
    CHECK(s.Devices == 2 && !s.Removing && !s.Removed);
    CHECK(WhUnloadRemoveBegin(&s, &lower));
    CHECK(WhUnloadRemoveBegin(&s, &function));
    CHECK(WhUnloadRemoveFinish(&s, &lower, 1));
    CHECK(WhUnloadRemoveFinish(&s, &function, 1));
    CHECK(!WhUnloadRemoveFinish(&s, &function, 1));

    WhUnloadHold(&r.DeviceObjects, &r.ReferencesUnknown);
    WhUnloadHold(&r.PendingIrps, &r.IrpsUnknown);
    WhUnloadHold(&r.Work, &r.WorkUnknown);
    WhUnloadSnapshot(&r, &b);
    CHECK(b.RundownKnown && b.DeviceObjects && b.PendingIrps && b.Work);
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    WhUnloadDrop(&r.DeviceObjects, &r.ReferencesUnknown);
    WhUnloadDrop(&r.PendingIrps, &r.IrpsUnknown);
    WhUnloadDrop(&r.Work, &r.WorkUnknown);
    WhUnloadSnapshot(&r, &b);
    CHECK(b.RundownKnown && !b.DeviceObjects && !b.PendingIrps && !b.Work);
    b.Dependents = 1;                      /* shared image or escaped export */
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    b.Dependents = 0;
    r.ReferencesUnknown = 1;               /* delete requested, object may live */
    WhUnloadSnapshot(&r, &b);
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    r.ReferencesUnknown = 0;
    /* The timed waiter can leave before dispatch and completion finish. */
    WhUnloadHold(&r.PendingIrps, &r.IrpsUnknown);
    WhUnloadSnapshot(&r, &b);
    CHECK(b.PendingIrps && !WhUnloadClaim(&s, 1, 1, &b));
    r.IrpsUnknown = 1;                     /* completion may still return to the driver */
    WhUnloadDrop(&r.PendingIrps, &r.IrpsUnknown);
    CHECK(!r.PendingIrps);
    WhUnloadSnapshot(&r, &b);
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    r.IrpsUnknown = 0;
    r.WorkUnknown = 1;
    WhUnloadSnapshot(&r, &b);
    CHECK(!WhUnloadClaim(&s, 1, 1, &b));
    r.WorkUnknown = 0;
    WhUnloadSnapshot(&r, &b);
    CHECK(WhUnloadClaim(&s, 1, 1, &b));
}

static void removedNodeWithLiveMembership(void)
{
    WH_UNLOAD s = { 0 };
    WH_UNLOAD_DEVICE members[2] = { { 0 }, { 0 } };
    added(&s, &members[1]);
    CHECK(WhUnloadRemoveBegin(&s, &members[1]));
    CHECK(WhUnloadNeedsRemove(members, 2));          /* REMOVING */
    CHECK(!WhUnloadRemoveFinish(&s, &members[1], 0));
    /* The node has been marked removed after an incomplete final REMOVE.
     * Subtree teardown still sends final REMOVE for its live membership. */
    CHECK(WhUnloadNeedsRemove(members, 2));          /* ACTIVE */
    CHECK(WhUnloadRemoveBegin(&s, &members[1]));
    CHECK(WhUnloadRemoveFinish(&s, &members[1], 1));
    CHECK(!WhUnloadNeedsRemove(members, 2));
    CHECK(!s.Devices && !s.Removing && s.Removed);
}

static void retainedAfterCallback(void)
{
    FAKE f;
    WH_UNLOAD_DEVICE d = { 0 }, later = { 0 };
    fakeInit(&f);
    added(&f.State, &d);
    removed(&f.State, &d);
    f.KeepImage = 1;
    CHECK(WhUnloadClaim(&f.State, 1, 1, &clear));
    CHECK(WhUnloadRun(&f.State, &ops, &f));
    CHECK(f.State.Phase == WH_UNLOAD_RESIDENT && f.Calls == 1 && !f.Frees);
    CHECK(!WhUnloadRun(&f.State, &ops, &f));
    CHECK(!WhUnloadAddBegin(&f.State, &later));
    fakeEnd(&f);
}

static void overflow(void)
{
    WH_UNLOAD s = { 0 };
    WH_UNLOAD_DEVICE d = { 0 };
    unsigned int count = UINT_MAX;
    int unknown = 0;
    WhUnloadHold(&count, &unknown);
    CHECK(count == UINT_MAX && unknown);
    count = 0;
    unknown = 0;
    WhUnloadDrop(&count, &unknown);
    CHECK(!count && unknown);
    s.Devices = UINT_MAX;
    CHECK(!WhUnloadAddBegin(&s, &d));
    CHECK(!d.Owner && !d.Phase && !s.Adding && s.Devices == UINT_MAX);
}

int main(void)
{
    lastDevice(); twoDevices(); blockers(); additionWins();
    failedAddition(); reload(); racedAddition(); overflow();
    removalAndRundown(); retainedAfterCallback();
    removedNodeWithLiveMembership(); failedReloadEntry();
    retainedAfterFailedReloadEntry();
    printf("hunload_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
