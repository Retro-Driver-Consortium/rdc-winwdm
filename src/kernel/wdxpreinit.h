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
    ULONG Count;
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
    } else if (xpReinitPassing) {
        *xpReinitTail = call;
        xpReinitTail = &call->Next;
        accepted = TRUE;
    }
    if (accepted) call->Count = driver->DriverExtension->Count;
    xpReinitUnlock(token);
    if (!accepted) xpReinitFree(call);
}

/* The caller holds the lock. New registrations start a separate list. */
static WK_XP_REINIT_CALL *xpTakeReinit(VOID)
{
    WK_XP_REINIT_CALL *calls = xpReinitDeferred;
    xpReinitDeferred = NULL;
    xpReinitTail = &xpReinitDeferred;
    return calls;
}

static VOID xpRunReinit(WK_XP_REINIT_CALL *call, BOOLEAN run)
{
    while (call) {
        WK_XP_REINIT_CALL *next = call->Next;
        if (run) {
            ULONG token = xpReinitLock();
            /* The Windows 2000 DDK DRIVER_EXTENSION Count includes every
             * invocation. Other calls may have run since registration. */
            call->Count = ++call->Driver->DriverExtension->Count;
            xpReinitUnlock(token);
            call->Routine(call->Driver, call->Context, call->Count);
        }
        xpReinitFree(call);
        call = next;
    }
}

static NTSTATUS xpRunEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WK_XP_REINIT_SCOPE scope, **link;
    WK_XP_REINIT_CALL *deferred;
    NTSTATUS status;
    ULONG token;
    BOOLEAN entered;

    scope.Driver = driver;
    scope.Head = NULL;
    scope.Tail = &scope.Head;
    token = xpReinitLock();
    scope.Next = xpReinitScopes;
    xpReinitScopes = &scope;
    xpReinitUnlock(token);

    status = entry(driver, path);
    entered = (BOOLEAN)NT_SUCCESS(status);
    token = xpReinitLock();
    for (link = &xpReinitScopes; *link != &scope; link = &(*link)->Next) ;
    *link = scope.Next;
    if (xpReinitPassing) {
        /* A load during a callback must not start another pass. Keep
         * DriverEntry registrations provisional until it succeeds. */
        if (entered && scope.Head) {
            *xpReinitTail = scope.Head;
            xpReinitTail = scope.Tail;
        }
        xpReinitUnlock(token);
        if (!entered) xpRunReinit(scope.Head, FALSE);
        return status;
    }
    deferred = xpTakeReinit();
    xpReinitPassing = TRUE;
    xpReinitUnlock(token);

    xpRunReinit(scope.Head, entered);
    xpRunReinit(deferred, TRUE);

    token = xpReinitLock();
    xpReinitPassing = FALSE;
    xpReinitUnlock(token);
    return status;
}

static VOID xpFlushReinit(VOID)
{
    WK_XP_REINIT_CALL *calls;
    ULONG pass, token = xpReinitLock();
    if (xpReinitPassing) {
        xpReinitUnlock(token);
        return;
    }
    xpReinitPassing = TRUE;
    for (pass = 0; pass < WK_XP_REINIT_MAX_PASSES && xpReinitDeferred; ++pass) {
        calls = xpTakeReinit();
        xpReinitUnlock(token);
        xpRunReinit(calls, TRUE);
        token = xpReinitLock();
    }
    calls = xpTakeReinit();
    xpReinitPassing = FALSE;
    xpReinitUnlock(token);
    xpRunReinit(calls, FALSE);
}
#endif
