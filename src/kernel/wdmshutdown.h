/* Shutdown notification, shared by the two backends (record 0040, 3.7).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SHUTDOWN_H
#define WK_SHUTDOWN_H

typedef struct _WK_SHUTDOWN_THREAD {
    struct _WK_SHUTDOWN_THREAD *Next;
    PVOID Thread;
} WK_SHUTDOWN_THREAD;
typedef struct {
    WK_SHUTDOWN_THREAD *Threads;
    BOOLEAN Begun;
} WK_SHUTDOWN;
typedef struct {
    PVOID (*Allocate)(SIZE_T);
    VOID (*Free)(PVOID);
    ULONG (*Lock)(VOID);
    VOID (*Unlock)(ULONG);
    VOID (*Reference)(PVOID);
    VOID (*Dereference)(PVOID);
    ULONGLONG (*Now)(VOID);           /* monotonic, 100 ns */
    VOID (*Signal)(VOID);
    VOID (*Wait)(ULONG, PVOID *, PLARGE_INTEGER);
    BOOLEAN (*Ended)(PVOID);
    VOID (*Log)(PVOID);
} WK_SHUTDOWN_OPS;

static NTSTATUS WkShutdownRequest(WK_SHUTDOWN *state, const WK_SHUTDOWN_OPS *ops,
    PVOID thread)
{
    WK_SHUTDOWN_THREAD *entry;
    ULONG token;
    if (!thread) return STATUS_INVALID_PARAMETER;
    entry = ops->Allocate(sizeof(*entry));
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    token = ops->Lock();
    if (state->Begun) {
        ops->Unlock(token);
        ops->Free(entry);
        return STATUS_UNSUCCESSFUL;
    }
    ops->Reference(thread);
    entry->Thread = thread;
    entry->Next = state->Threads;
    state->Threads = entry;
    ops->Unlock(token);
    return STATUS_SUCCESS;
}

static VOID WkShutdownBegin(WK_SHUTDOWN *state, const WK_SHUTDOWN_OPS *ops, PVOID self)
{
    WK_SHUTDOWN_THREAD *head, *entry;
    PVOID group[64];
    ULONG count = 0, token = ops->Lock();
    ULONGLONG deadline, now;
    LARGE_INTEGER remaining;
    if (state->Begun) { ops->Unlock(token); return; }
    state->Begun = TRUE;
    head = state->Threads;
    state->Threads = NULL;
    ops->Unlock(token);
    deadline = ops->Now() + 30000000;
    ops->Signal();
    for (entry = head; entry; entry = entry->Next) {
        /* Duplicate requests must not put the same dispatcher object in
         * a WaitAll array. Polling ended objects also skips duplicates in
         * later groups, without changing their reference ownership. */
        ULONG i;
        if (entry->Thread == self || ops->Ended(entry->Thread)) continue;
        for (i = 0; i < count && group[i] != entry->Thread; ++i) ;
        if (i == count) group[count++] = entry->Thread;
        if (count != 64 && entry->Next) continue;
        now = ops->Now();
        if (now < deadline) {
            remaining.QuadPart = -(LONGLONG)(deadline - now);
            ops->Wait(count, group, &remaining);
        }
        count = 0;
    }
    /* The tail can consist only of skipped entries. */
    now = ops->Now();
    if (count && now < deadline) {
        remaining.QuadPart = -(LONGLONG)(deadline - now);
        ops->Wait(count, group, &remaining);
    }
    while (head) {
        entry = head;
        head = head->Next;
        if (entry->Thread != self && !ops->Ended(entry->Thread)) ops->Log(entry->Thread);
        ops->Dereference(entry->Thread);
        ops->Free(entry);
    }
}
#endif
