/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* XP wdm.h, 9071-9187: private names retain the XP notification ABI when
 * building with the older kits. Only calls through the bound registry
 * names are observed; other VxDs and the system's callers are outside it.
 * Unregister must not be called from a callback (including another one's).
 * The backend supplies the lock, allocation and wait hooks below. */
#include "wkcc.h"
#include "wdmregabi.h"
typedef struct _WK_REG_ENTRY {
    struct _WK_REG_ENTRY *Next;
    WK_REG_CALLBACK Routine;
    PVOID Context;
    LONGLONG Cookie;
    ULONG Active;
} WK_REG_ENTRY;
static WK_REG_ENTRY *regCallbacks;
static LONGLONG regCookie;

/* No routine registered: the wrappers make the raw call, with no name built
 * and no object pinned. A registration racing the test sees the next call. */
static BOOLEAN regWatched(VOID) { return regCallbacks != NULL; }

static NTSTATUS NTAPI regRegister(WK_REG_CALLBACK routine, PVOID context, PLARGE_INTEGER cookie)
{
    WK_REG_ENTRY *entry, **tail;
    ULONG token;
    if (!routine || !cookie) return STATUS_INVALID_PARAMETER;
    entry = regAlloc(sizeof(*entry));
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    entry->Routine = routine;
    entry->Context = context;
    entry->Next = NULL;
    entry->Active = 0;
    token = regLock();
    /* Never reuse a cookie, even when its registration has gone away. */
    if (regCookie == WK_S64C(0x7fffffffffffffff)) {
        regUnlock(token);
        regFree(entry);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    entry->Cookie = ++regCookie;
    for (tail = &regCallbacks; *tail; tail = &(*tail)->Next) ;
    *tail = entry;
    cookie->QuadPart = entry->Cookie;
    regUnlock(token);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI regUnregister(LARGE_INTEGER cookie)
{
    WK_REG_ENTRY **link, *entry;
    ULONG token = regLock();
    for (link = &regCallbacks; *link && (*link)->Cookie != cookie.QuadPart; link = &(*link)->Next) ;
    entry = *link;
    if (!entry) { regUnlock(token); return STATUS_INVALID_PARAMETER; }
    *link = entry->Next;
    while (entry->Active) {
        regUnlock(token);
        regPause();
        token = regLock();
    }
    regUnlock(token);
    regFree(entry);
    return STATUS_SUCCESS;
}

static NTSTATUS regNotify(ULONG kind, PVOID information)
{
    LONGLONG last = 0, ceiling;
    ULONG token = regLock();
    NTSTATUS status = STATUS_SUCCESS;
    ceiling = regCookie;              /* callbacks registered inside this call wait for the next */
    for (;;) {
        WK_REG_ENTRY *entry;
        for (entry = regCallbacks; entry && entry->Cookie <= last; entry = entry->Next) ;
        if (!entry || entry->Cookie > ceiling) break;
        last = entry->Cookie;
        ++entry->Active;
        regUnlock(token);
        status = entry->Routine(entry->Context, (PVOID)(ULONG_PTR)kind, information);
        token = regLock();
        --entry->Active;
        /* Post notifications and handle close cannot veto completed work. */
        if (!NT_SUCCESS(status) && kind != 11 && kind != 13 && kind != 14) break;
        status = STATUS_SUCCESS;
    }
    regUnlock(token);
    return status;
}
