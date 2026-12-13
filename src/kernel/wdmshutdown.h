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

#define WK_SHUTDOWN_GROUP_MAX 64

/* The shutdown clock, pure for the test: the tick count in 100 ns where it
 * is given, else the performance counter from its base converted to 100 ns
 * (whole seconds and the remainder apart, so the 10^7 scale cannot overflow
 * 64 bits). The system time is not used: it can move backwards. */
static __inline ULONGLONG WkShutdownClock(BOOLEAN haveTick, ULONGLONG tick, ULONGLONG increment,
    ULONGLONG counter, ULONGLONG frequency, ULONGLONG *base)
{
    ULONGLONG whole, rem;
    if (haveTick) return tick * increment;
    if (!*base) *base = counter;
    whole = (counter - *base) / frequency;
    rem = (counter - *base) % frequency;
    return whole * (ULONGLONG)10000000 + (rem * (ULONGLONG)10000000) / frequency;
}

static __inline NTSTATUS WkShutdownRequest(WK_SHUTDOWN *state, const WK_SHUTDOWN_OPS *ops,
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

/* The NT coordinator can wait independently of the shutdown dispatch
 * thread. Sequential waits avoid a dispatcher group limit and duplicates;
 * they share the one deadline INTERVAL (100 ns) from the signal (record
 * 0040, section 4.5), and every entry is released once it has passed,
 * its thread ended or not, so no thread strands those after it. */
static __inline VOID WkShutdownDrain(WK_SHUTDOWN *state, const WK_SHUTDOWN_OPS *ops, ULONGLONG interval)
{
    WK_SHUTDOWN_THREAD *head, *entry;
    ULONGLONG deadline, now;
    LARGE_INTEGER remaining;
    ULONG token = ops->Lock();
    if (state->Begun) { ops->Unlock(token); return; }
    state->Begun = TRUE;
    head = state->Threads;
    state->Threads = NULL;
    ops->Unlock(token);
    deadline = ops->Now() + interval;
    ops->Signal();
    while (head) {
        entry = head;
        head = head->Next;
        now = ops->Now();
        if (now < deadline) {
            remaining.QuadPart = -(LONGLONG)(deadline - now);
            ops->Wait(1, &entry->Thread, &remaining);
        }
        if (!ops->Ended(entry->Thread)) ops->Log(entry->Thread);
        ops->Dereference(entry->Thread);
        ops->Free(entry);
    }
}

static __inline VOID WkShutdownBegin(WK_SHUTDOWN *state, const WK_SHUTDOWN_OPS *ops, PVOID self, ULONG capacity)
{
    WK_SHUTDOWN_THREAD *head, *entry;
    PVOID group[WK_SHUTDOWN_GROUP_MAX];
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
        if (count != capacity && entry->Next) continue;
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
        WK_SHUTDOWN_THREAD *later;
        BOOLEAN again = FALSE;
        entry = head;
        head = head->Next;
        /* A thread that asked twice is logged once, at its last entry. */
        for (later = head; later && !again; later = later->Next)
            again = (BOOLEAN)(later->Thread == entry->Thread);
        if (!again && entry->Thread != self && !ops->Ended(entry->Thread)) ops->Log(entry->Thread);
        ops->Dereference(entry->Thread);
        ops->Free(entry);
    }
}
#endif
