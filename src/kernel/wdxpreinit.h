/* Post-DriverEntry reinitialization for backend-owned driver objects.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPREINIT_H
#define WINWDM_WDXPREINIT_H

typedef VOID (NTAPI *WK_XP_REINITIALIZE)(PDRIVER_OBJECT, PVOID, ULONG);
typedef NTSTATUS (NTAPI *WK_XP_DRIVER_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);

typedef struct _WK_XP_REINIT_CALL {
    struct _WK_XP_REINIT_CALL *Next;
    PDRIVER_OBJECT Driver;
    WK_XP_REINITIALIZE Routine;
    PVOID Context;
} WK_XP_REINIT_CALL;

typedef struct _WK_XP_REINIT_SCOPE {
    struct _WK_XP_REINIT_SCOPE *Next;
    PDRIVER_OBJECT Driver;
    WK_XP_REINIT_CALL *Head, **Tail;
} WK_XP_REINIT_SCOPE;

#define WK_XP_REINIT_MAX_PASSES 16

static WK_XP_REINIT_SCOPE *xpReinitScopes;
static WK_XP_REINIT_CALL *xpReinitDeferred;
static WK_XP_REINIT_CALL **xpReinitTail = &xpReinitDeferred;
static WK_XP_REINIT_CALL *xpReinitActive;
static PDRIVER_OBJECT xpReinitDriver;
static BOOLEAN xpReinitPassing;

/* The backend supplies a lock and nonpaged allocation. DriverEntry and
 * callbacks run without that lock. A scope belongs to one image start. */
static VOID xpQueueReinit(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    WK_XP_REINIT_SCOPE *scope;
    WK_XP_REINIT_CALL *call;
    ULONG token;
    BOOLEAN accepted = FALSE;
    if (!driver || !driver->DriverExtension || !routine || xpReinitIrql() != PASSIVE_LEVEL) return;
    call = xpReinitAlloc(sizeof(*call));
    if (!call) return;
    call->Next = NULL;
    call->Driver = driver;
    call->Routine = routine;
    call->Context = context;
    token = xpReinitLock();
    for (scope = xpReinitScopes; scope && scope->Driver != driver; scope = scope->Next) ;
    if (scope) {
        *scope->Tail = call;
        scope->Tail = &call->Next;
        accepted = TRUE;
    } else if (xpReinitDriver == driver) {
        *xpReinitTail = call;
        xpReinitTail = &call->Next;
        accepted = TRUE;
    }
    xpReinitUnlock(token);
    if (!accepted) xpReinitFree(call);
}

/* The caller holds the lock. Keep both lists in registration order.
 * A NULL driver list takes all calls. */
static WK_XP_REINIT_CALL *xpTakeReinit(PDRIVER_OBJECT const *drivers, unsigned driverCount)
{
    WK_XP_REINIT_CALL *calls = NULL, **tail = &calls;
    WK_XP_REINIT_CALL **link = &xpReinitDeferred;
    if (!drivers) {
        calls = xpReinitDeferred;
        xpReinitDeferred = NULL;
        xpReinitTail = &xpReinitDeferred;
        return calls;
    }
    while (*link) {
        WK_XP_REINIT_CALL *call = *link;
        unsigned i;
        for (i = 0; i < driverCount && drivers[i] != call->Driver; ++i) ;
        if (i == driverCount) {
            link = &call->Next;
        } else {
            *link = call->Next;
            *tail = call;
            tail = &call->Next;
        }
    }
    *tail = NULL;
    xpReinitTail = link;
    return calls;
}

static VOID xpFreeReinit(WK_XP_REINIT_CALL *call)
{
    while (call) {
        WK_XP_REINIT_CALL *next = call->Next;
        xpReinitFree(call);
        call = next;
    }
}

/* Keep calls that have yet to run visible to the driver's teardown. */
static VOID xpRunReinit(WK_XP_REINIT_CALL **head, BOOLEAN shared)
{
    ULONG token = xpReinitLock();
    while (*head) {
        WK_XP_REINIT_CALL *call = *head;
        ULONG count = ++call->Driver->DriverExtension->Count;
        *head = call->Next;
        if (shared) xpReinitDriver = call->Driver;
        xpReinitUnlock(token);
        call->Routine(call->Driver, call->Context, count);
        xpReinitFree(call);
        token = xpReinitLock();
        if (shared) xpReinitDriver = NULL;
    }
    xpReinitUnlock(token);
}

static WK_XP_REINIT_CALL **xpRemoveReinit(WK_XP_REINIT_CALL **link,
    PDRIVER_OBJECT driver, WK_XP_REINIT_CALL **removed)
{
    while (*link) {
        WK_XP_REINIT_CALL *call = *link;
        if (call->Driver == driver) {
            *link = call->Next;
            call->Next = *removed;
            *removed = call;
        } else link = &call->Next;
    }
    return link;
}

/* Backends serialize teardown with invocations of this driver's callbacks. */
static VOID xpDropReinit(PDRIVER_OBJECT driver)
{
    WK_XP_REINIT_SCOPE *scope;
    WK_XP_REINIT_CALL *removed = NULL;
    ULONG token = xpReinitLock();
    for (scope = xpReinitScopes; scope; scope = scope->Next)
        if (scope->Driver == driver)
            scope->Tail = xpRemoveReinit(&scope->Head, driver, &removed);
    xpRemoveReinit(&xpReinitActive, driver, &removed);
    xpReinitTail = xpRemoveReinit(&xpReinitDeferred, driver, &removed);
    xpReinitUnlock(token);
    xpFreeReinit(removed);
}

static VOID xpPushReinitScope(WK_XP_REINIT_SCOPE *scope, PDRIVER_OBJECT driver)
{
    scope->Driver = driver;
    scope->Head = NULL;
    scope->Tail = &scope->Head;
    scope->Next = xpReinitScopes;
    xpReinitScopes = scope;
}

static VOID xpPopReinitScope(WK_XP_REINIT_SCOPE *scope)
{
    WK_XP_REINIT_SCOPE **link;
    for (link = &xpReinitScopes; *link != scope; link = &(*link)->Next) ;
    *link = scope->Next;
}

static NTSTATUS xpRunEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WK_XP_REINIT_SCOPE scope;
    NTSTATUS status;
    ULONG token = xpReinitLock();
    BOOLEAN overlapping = xpReinitPassing;
    xpPushReinitScope(&scope, driver);
    xpReinitUnlock(token);

    status = entry(driver, path);
    token = xpReinitLock();
    xpPopReinitScope(&scope);
    if (!NT_SUCCESS(status)) {
        xpReinitUnlock(token);
        xpFreeReinit(scope.Head);
        return status;
    }
    if (overlapping || xpReinitPassing) {
        if (scope.Head) {
            *xpReinitTail = scope.Head;
            xpReinitTail = scope.Tail;
        }
        xpReinitUnlock(token);
        return status;
    }
    xpReinitActive = scope.Head;
    xpReinitPassing = TRUE;
    xpReinitUnlock(token);
    xpRunReinit(&xpReinitActive, TRUE);
    token = xpReinitLock();
    xpReinitPassing = FALSE;
    xpReinitUnlock(token);
    return status;
}

#ifdef WK_KIT_LOAD
static BOOLEAN xpTestReinitPassing;

/* The test IOCTL can enter while PnP is waiting inside a callback. Its
 * temporary image has a private deferred list which PnP cannot take.
 * A test load that overlaps a PnP pass leaves its calls for teardown. */
static NTSTATUS xpRunTestEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WK_XP_REINIT_SCOPE scope;
    WK_XP_REINIT_CALL *calls;
    NTSTATUS status;
    ULONG pass, token = xpReinitLock();
    BOOLEAN overlapping = xpReinitPassing || xpTestReinitPassing;
    xpPushReinitScope(&scope, driver);
    xpReinitUnlock(token);
    status = entry(driver, path);
    token = xpReinitLock();
    if (NT_SUCCESS(status) && !overlapping && !xpReinitPassing && !xpTestReinitPassing) {
        xpTestReinitPassing = TRUE;
        for (pass = 0; pass <= WK_XP_REINIT_MAX_PASSES && scope.Head; ++pass) {
            calls = scope.Head;
            scope.Head = NULL;
            scope.Tail = &scope.Head;
            xpReinitUnlock(token);
            xpRunReinit(&calls, FALSE);
            token = xpReinitLock();
        }
        xpTestReinitPassing = FALSE;
    }
    /* Any calls still deferred here belong to this temporary driver. */
    xpPopReinitScope(&scope);
    xpReinitUnlock(token);
    xpFreeReinit(scope.Head);
    return status;
}
#endif

static VOID xpFlushReinitFor(PDRIVER_OBJECT const *drivers, unsigned driverCount)
{
    WK_XP_REINIT_CALL *excess = NULL;
    ULONG pass, token = xpReinitLock();
    if (xpReinitPassing) {
        xpReinitUnlock(token);
        return;
    }
    xpReinitPassing = TRUE;
    for (pass = 0; pass < WK_XP_REINIT_MAX_PASSES; ++pass) {
        xpReinitActive = xpTakeReinit(drivers, driverCount);
        if (!xpReinitActive) break;
        xpReinitUnlock(token);
        xpRunReinit(&xpReinitActive, TRUE);
        token = xpReinitLock();
    }
    if (pass == WK_XP_REINIT_MAX_PASSES) excess = xpTakeReinit(drivers, driverCount);
    xpReinitPassing = FALSE;
    xpReinitUnlock(token);
    xpFreeReinit(excess);
}

static VOID xpFlushReinit(VOID)
{
    xpFlushReinitFor(NULL, 0);
}
#endif
