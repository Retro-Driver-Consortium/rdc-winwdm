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
    WK_XP_REINITIALIZE Routine;
    PVOID Context;
} WK_XP_REINIT_CALL;

typedef struct _WK_XP_REINIT_SCOPE {
    struct _WK_XP_REINIT_SCOPE *Next;
    PDRIVER_OBJECT Driver;
    WK_XP_REINIT_CALL *Head, **Tail;
    ULONG Count;
} WK_XP_REINIT_SCOPE;

static WK_XP_REINIT_SCOPE *xpReinitScopes;

/* The backend supplies a lock and nonpaged allocation. DriverEntry and
 * callbacks run without that lock. A scope belongs to one image start. */
static VOID xpQueueReinit(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    WK_XP_REINIT_SCOPE *scope;
    WK_XP_REINIT_CALL *call;
    ULONG token;
    if (!driver || !routine || xpReinitIrql() != PASSIVE_LEVEL) return;
    call = xpReinitAlloc(sizeof(*call));
    if (!call) return;
    call->Next = NULL;
    call->Routine = routine;
    call->Context = context;
    token = xpReinitLock();
    for (scope = xpReinitScopes; scope && scope->Driver != driver; scope = scope->Next) ;
    if (scope) {
        *scope->Tail = call;
        scope->Tail = &call->Next;
    }
    xpReinitUnlock(token);
    if (!scope) xpReinitFree(call);
}

static NTSTATUS xpRunEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WK_XP_REINIT_SCOPE scope, **link;
    WK_XP_REINIT_CALL *call;
    NTSTATUS status;
    ULONG token;

    scope.Driver = driver;
    scope.Head = NULL;
    scope.Tail = &scope.Head;
    scope.Count = 0;
    token = xpReinitLock();
    scope.Next = xpReinitScopes;
    xpReinitScopes = &scope;
    xpReinitUnlock(token);

    status = entry(driver, path);
    for (;;) {
        token = xpReinitLock();
        call = scope.Head;
        if (!call) {
            for (link = &xpReinitScopes; *link != &scope; link = &(*link)->Next) ;
            *link = scope.Next;
            xpReinitUnlock(token);
            break;
        }
        scope.Head = call->Next;
        if (!scope.Head) scope.Tail = &scope.Head;
        xpReinitUnlock(token);
        if (NT_SUCCESS(status)) call->Routine(driver, call->Context, ++scope.Count);
        xpReinitFree(call);
    }
    return status;
}
#endif
