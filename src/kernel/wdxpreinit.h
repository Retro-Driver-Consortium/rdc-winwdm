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
    BOOLEAN Boot;
} WK_XP_REINIT_CALL;

typedef struct _WK_XP_REINIT_SCOPE {
    struct _WK_XP_REINIT_SCOPE *Next;
    PDRIVER_OBJECT Driver;
    WK_XP_REINIT_CALL *Head, **Tail;
    BOOLEAN BootAllowed;
} WK_XP_REINIT_SCOPE;

#ifdef WK_XP_REINIT_SEH
#define WK_REINIT_TRY __try
#define WK_REINIT_FINALLY __finally
#else
#define WK_REINIT_TRY
#define WK_REINIT_FINALLY
#endif

static WK_XP_REINIT_SCOPE *xpReinitScopes;
static WK_XP_REINIT_CALL *xpReinitDeferred;
static WK_XP_REINIT_CALL **xpReinitTail = &xpReinitDeferred;
static WK_XP_REINIT_CALL *xpReinitActive;
static PDRIVER_OBJECT xpReinitDriver;
static BOOLEAN xpReinitPassing;
static BOOLEAN xpReinitRunningBoot;
static unsigned xpReinitStartupDepth;

/* XP drains its boot queue before its normal queue and both use
 * DriverExtension->Count. See the XP DDK IoRegister*Reinitialization
 * and DRIVER_REINITIALIZE contracts and the step 9 test record. */
static VOID xpInsertReinit(WK_XP_REINIT_CALL **head, WK_XP_REINIT_CALL ***tail,
    WK_XP_REINIT_CALL *call)
{
    if (call->Boot) {
        while (*head && (*head)->Boot) head = &(*head)->Next;
    } else if (tail) {
        head = *tail;
    } else {
        while (*head) head = &(*head)->Next;
    }
    call->Next = *head;
    *head = call;
    if (tail && !call->Next) *tail = &call->Next;
}

/* The backend supplies a lock and nonpaged allocation. DriverEntry and
 * callbacks run without that lock. A scope belongs to one image start. */
static VOID xpRegisterReinit(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine,
    PVOID context, BOOLEAN boot)
{
    WK_XP_REINIT_SCOPE *scope;
    WK_XP_REINIT_CALL *call;
    ULONG token;
    BOOLEAN accepted = FALSE;
    if (!driver || !driver->DriverExtension || !routine || xpReinitIrql() != PASSIVE_LEVEL) return;
    call = xpReinitAlloc(sizeof(*call));
    if (!call) return;
    call->Driver = driver;
    call->Routine = routine;
    call->Context = context;
    call->Boot = boot;
    token = xpReinitLock();
    for (scope = xpReinitScopes; scope && scope->Driver != driver; scope = scope->Next) ;
    if (scope) {
        if (!boot || scope->BootAllowed) {
            xpInsertReinit(&scope->Head, &scope->Tail, call);
            accepted = TRUE;
        }
    } else if (xpReinitDriver == driver && (!boot || xpReinitRunningBoot)) {
        if (boot) xpInsertReinit(&xpReinitActive, NULL, call);
        else xpInsertReinit(&xpReinitDeferred, &xpReinitTail, call);
        accepted = TRUE;
    }
    xpReinitUnlock(token);
    if (!accepted) xpReinitFree(call);
}

static VOID xpQueueReinit(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    xpRegisterReinit(driver, routine, context, FALSE);
}

static VOID xpQueueBootReinit(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    xpRegisterReinit(driver, routine, context, TRUE);
}

/* The caller holds the lock. Keep both lists in registration order.
 * A NULL driver list takes all calls. */
static WK_XP_REINIT_CALL *xpTakeReinit(PDRIVER_OBJECT const *drivers,
                                      unsigned driverCount, BOOLEAN beforeStart)
{
    WK_XP_REINIT_CALL *calls = NULL, **tail = &calls;
    WK_XP_REINIT_CALL **link = &xpReinitDeferred;
    if (!drivers && !beforeStart) {
        calls = xpReinitDeferred;
        xpReinitDeferred = NULL;
        xpReinitTail = &xpReinitDeferred;
        return calls;
    }
    while (*link) {
        WK_XP_REINIT_CALL *call = *link;
        WK_XP_REINIT_CALL *boot = NULL;
        unsigned i;
        for (i = 0; drivers && i < driverCount && drivers[i] != call->Driver; ++i) ;
        if (beforeStart && !call->Boot) {
            /* Only this driver's boot registration orders its normal pass. */
            for (boot = xpReinitDeferred; boot && boot->Boot; boot = boot->Next)
                if (boot->Driver == call->Driver) break;
        }
        if ((drivers && i == driverCount) ||
            (beforeStart && (call->Boot || (boot && boot->Boot)))) {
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
static VOID xpRunReinit(WK_XP_REINIT_CALL **head, WK_XP_REINIT_CALL ***tail)
{
    ULONG token = xpReinitLock();
    while (*head) {
        WK_XP_REINIT_CALL *call = *head;
        ULONG count = ++call->Driver->DriverExtension->Count;
        BOOLEAN returned = FALSE;
        *head = call->Next;
        if (tail) {
            if (!*head) *tail = head;
        } else {
            xpReinitDriver = call->Driver;
            xpReinitRunningBoot = call->Boot;
        }
        xpReinitUnlock(token);
        WK_REINIT_TRY {
            call->Routine(call->Driver, call->Context, count);
            returned = TRUE;
        } WK_REINIT_FINALLY {
            xpReinitFree(call);
            token = xpReinitLock();
            if (!tail) {
                xpReinitDriver = NULL;
                xpReinitRunningBoot = FALSE;
            }
            if (!returned) xpReinitUnlock(token);
        }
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

static VOID xpPushReinitScope(WK_XP_REINIT_SCOPE *scope, PDRIVER_OBJECT driver,
                             BOOLEAN bootAllowed)
{
    scope->Driver = driver;
    scope->BootAllowed = bootAllowed;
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

/* The lock is held. Defer the uncalled entries if a callback unwound. */
static VOID xpEndReinitPass(VOID)
{
    if (xpReinitActive) {
        WK_XP_REINIT_CALL **tail;
        for (tail = &xpReinitActive; *tail; tail = &(*tail)->Next) ;
        *tail = xpReinitDeferred;
        if (!xpReinitDeferred) xpReinitTail = tail;
        xpReinitDeferred = xpReinitActive;
        xpReinitActive = NULL;
    }
    xpReinitPassing = FALSE;
}

static NTSTATUS xpRunEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WK_XP_REINIT_SCOPE scope;
    NTSTATUS status;
    ULONG token = xpReinitLock();
    BOOLEAN overlapping = xpReinitPassing, returned = FALSE;
    xpPushReinitScope(&scope, driver, (BOOLEAN)(xpReinitStartupDepth != 0));
    xpReinitUnlock(token);

    WK_REINIT_TRY {
        status = entry(driver, path);
        returned = TRUE;
    } WK_REINIT_FINALLY {
        token = xpReinitLock();
        xpPopReinitScope(&scope);
        if (!returned) {
            xpReinitUnlock(token);
            xpFreeReinit(scope.Head);
        }
    }
    if (!NT_SUCCESS(status)) {
        xpReinitUnlock(token);
        xpFreeReinit(scope.Head);
        return status;
    }
    if (scope.BootAllowed || overlapping || xpReinitPassing) {
        while (scope.Head) {
            WK_XP_REINIT_CALL *call = scope.Head;
            scope.Head = call->Next;
            xpInsertReinit(&xpReinitDeferred, &xpReinitTail, call);
        }
        xpReinitUnlock(token);
        return status;
    }
    xpReinitActive = scope.Head;
    xpReinitPassing = TRUE;
    xpReinitUnlock(token);
    WK_REINIT_TRY {
        xpRunReinit(&xpReinitActive, NULL);
    } WK_REINIT_FINALLY {
        token = xpReinitLock();
        xpEndReinitPass();
        xpReinitUnlock(token);
    }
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
    NTSTATUS status;
    ULONG token = xpReinitLock();
    BOOLEAN overlapping = xpReinitPassing || xpTestReinitPassing;
    xpPushReinitScope(&scope, driver, TRUE);
    xpReinitUnlock(token);
    status = entry(driver, path);
    token = xpReinitLock();
    if (NT_SUCCESS(status) && !overlapping && !xpReinitPassing && !xpTestReinitPassing) {
        xpTestReinitPassing = TRUE;
        xpReinitUnlock(token);
        xpRunReinit(&scope.Head, &scope.Tail);
        token = xpReinitLock();
        xpTestReinitPassing = FALSE;
    }
    /* Any calls still deferred here belong to this temporary driver. */
    xpPopReinitScope(&scope);
    xpReinitUnlock(token);
    xpFreeReinit(scope.Head);
    return status;
}
#endif

static VOID xpFlushReinitFor(PDRIVER_OBJECT const *drivers, unsigned driverCount,
                             BOOLEAN beforeStart)
{
    ULONG token = xpReinitLock();
    if (xpReinitPassing) {
        xpReinitUnlock(token);
        return;
    }
    xpReinitPassing = TRUE;
    WK_REINIT_TRY {
        for (;;) {
            xpReinitActive = xpTakeReinit(drivers, driverCount, beforeStart);
            if (!xpReinitActive) break;
            xpReinitUnlock(token);
            WK_REINIT_TRY {
                xpRunReinit(&xpReinitActive, NULL);
            } WK_REINIT_FINALLY {
                token = xpReinitLock();
            }
        }
    } WK_REINIT_FINALLY {
        xpEndReinitPass();
        xpReinitUnlock(token);
    }
}

static VOID xpFlushBeforeStartFor(PDRIVER_OBJECT const *drivers, unsigned driverCount)
{
    xpFlushReinitFor(drivers, driverCount, TRUE);
}

static VOID xpBeginStartup(VOID)
{
    ULONG token = xpReinitLock();
    ++xpReinitStartupDepth;
    xpReinitUnlock(token);
}

static VOID xpEndStartupFor(PDRIVER_OBJECT const *drivers, unsigned driverCount)
{
    ULONG token = xpReinitLock();
    if (!xpReinitStartupDepth) {
        xpReinitUnlock(token);
        return;
    }
    --xpReinitStartupDepth;
    if (xpReinitPassing) {
        WK_XP_REINIT_CALL *calls = xpTakeReinit(drivers, driverCount, FALSE);
        while (calls) {
            WK_XP_REINIT_CALL *call = calls;
            calls = call->Next;
            xpInsertReinit(&xpReinitActive, NULL, call);
        }
        xpReinitUnlock(token);
        return;
    }
    xpReinitUnlock(token);
    xpFlushReinitFor(drivers, driverCount, FALSE);
}

#undef WK_REINIT_TRY
#undef WK_REINIT_FINALLY
#endif
