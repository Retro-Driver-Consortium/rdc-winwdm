/* Exact system-thread waits on the 98 family (design record 0137).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkw120thread.h"
#include "wkcc.h"
#include <stddef.h>

#if !defined(WK_W120_THREAD_HOST) && \
    (defined(WK_THREAD_CANDIDATE_PATHS) != defined(WK_W120_THREAD_CANDIDATE))
#error Candidate worker paths require the candidate wrapper IRQL guards
#endif

#ifdef WK_THREAD_CANDIDATE_PATHS
#define WK_THREAD_IS_CANDIDATE(threads) ((threads)->Candidate)
#else
#define WK_THREAD_IS_CANDIDATE(threads) FALSE
#endif

#ifdef WK_W120_THREAD_ROUTE_0150
static VOID routeTrace(const char *label, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int shift;

#ifdef WK_W120_THREAD_HOST
    void WkThreadTestTraceByte(unsigned char);
#define WK_ROUTE0150_TRACE_BYTE(value) WkThreadTestTraceByte(value)
#else
#define WK_ROUTE0150_TRACE_BYTE(value) WkCcOutByte(0xe9, value)
#endif
    while (*label)
        WK_ROUTE0150_TRACE_BYTE((unsigned char)*label++);
    for (shift = 28; shift >= 0; shift -= 4)
        WK_ROUTE0150_TRACE_BYTE((unsigned char)digits[(value >> shift) & 15]);
    WK_ROUTE0150_TRACE_BYTE('\n');
#undef WK_ROUTE0150_TRACE_BYTE
}
#endif

#ifdef WK_W120_THREAD_ROUTE_0150
struct WK_W120_THREAD_OWNER {
    KEVENT Drained;
    WK_W120_THREAD_OWNER *Next;
    ULONG_PTR Tag;
    BOOLEAN Stopping;
    BOOLEAN DrainPending;
};
#endif

typedef enum { Starting, RunWorker, AbortWorker } WK_THREAD_START;
typedef enum { NoSignal, SignalPending, Signalling, Signalled } WK_THREAD_SIGNAL;

struct WK_W120_THREAD_RECORD {
    KEVENT Complete;
    KEVENT Gate;
#ifdef WK_THREAD_CANDIDATE_PATHS
    KEVENT Started;
#endif
    WK_W120_THREAD_RECORD *Next;
    WK_W120_THREADS *Threads;
    PKSTART_ROUTINE Start;
    PVOID Argument;
    ULONGLONG Generation;
#ifdef WK_W120_THREAD_ROUTE_0150
    WK_W120_THREAD_OWNER *Owner;
    BOOLEAN EntryBindFailed;
#endif
    ULONG_PTR Subject;
    PVOID StartBody;
    PVOID Body;
    HANDLE Handle;
    PVOID Namespace;
    ULONG Pins;
    BOOLEAN Exposed;
    WK_THREAD_START Startup;
    WK_THREAD_SIGNAL Signal;
    NTSTATUS ExitStatus;
    BOOLEAN ExitIntent;
    BOOLEAN Execution;
    BOOLEAN Published;
    BOOLEAN Closing;
};

struct WK_W120_POINTER_ACQUIRE {
    WK_W120_POINTER_ACQUIRE *Next;
    PVOID Body;
};

WK_STATIC_ASSERT(offsetof(WK_W120_THREAD_RECORD, Complete) == 0);
#if defined(_M_IX86) || defined(__i386__)
typedef struct { UCHAR Pad; KEVENT Event; } WK_THREAD_EVENT_ALIGNMENT;
WK_STATIC_ASSERT(sizeof(KEVENT) == 16);
WK_STATIC_ASSERT(offsetof(WK_THREAD_EVENT_ALIGNMENT, Event) == 4);
#endif

VOID WkThreadInitialize(WK_W120_THREADS *threads,
    const WK_W120_THREAD_NATIVE *native, PVOID context)
{
    threads->Native = native;
    threads->Context = context;
    threads->Records = NULL;
    threads->PointerAcquires = NULL;
    threads->Generation = 0;
    threads->RetainedRecords = 0;
    threads->UnmatchedHandleAcquires = 0;
    threads->DeferredReclaim = FALSE;
    threads->OwnershipUncertain = FALSE;
#ifdef WK_W120_THREAD_ROUTE_0150
    threads->Owners = NULL;
    threads->LastOwnerTag = 0;
#endif
#ifdef WK_THREAD_CANDIDATE_PATHS
    threads->Candidate = FALSE;
#endif
}

#ifdef WK_W120_THREAD_ROUTE_0150
static WK_W120_THREAD_OWNER *findOwner(WK_W120_THREADS *threads, ULONG_PTR tag)
{
    WK_W120_THREAD_OWNER *owner;

    for (owner = threads->Owners; owner; owner = owner->Next)
        if (owner->Tag == tag)
            return owner;
    return NULL;
}

static BOOLEAN ownerCounted(const WK_W120_THREAD_RECORD *record)
{
    return record->Owner && record->Startup != AbortWorker &&
        !record->EntryBindFailed && record->Signal != Signalled;
}

static ULONG ownerCount(WK_W120_THREADS *threads, WK_W120_THREAD_OWNER *owner)
{
    WK_W120_THREAD_RECORD *record;
    ULONG count = 0;

    for (record = threads->Records; record; record = record->Next)
        if (record->Owner == owner && ownerCounted(record))
            ++count;
    return count;
}

/* Claim notification under the lock and set the native event outside it.
 * The boot-lifetime owner survives a waiter freeing its vendor image. */
static PRKEVENT ownerDrained(WK_W120_THREADS *threads, WK_W120_THREAD_OWNER *owner)
{
    if (!owner || !owner->DrainPending || ownerCount(threads, owner))
        return NULL;
    owner->DrainPending = FALSE;
    return &owner->Drained;
}

static VOID signalOwner(const WK_W120_THREAD_NATIVE *native, PRKEVENT event)
{
    if (event)
        native->SetEvent(event, IO_NO_INCREMENT, FALSE);
}
#endif

static WK_W120_THREAD_RECORD *findSubject(WK_W120_THREADS *threads,
    ULONG_PTR subject)
{
    WK_W120_THREAD_RECORD *record;
    for (record = threads->Records; record; record = record->Next)
        if (record->Execution && record->Subject == subject)
            return record;
    return NULL;
}

static WK_W120_THREAD_RECORD *findBody(WK_W120_THREADS *threads, PVOID body)
{
    WK_W120_THREAD_RECORD *record;
    for (record = threads->Records; record; record = record->Next)
        if (body && record->Body == body)
            return record;
    return NULL;
}

static WK_W120_THREAD_RECORD *findHandle(WK_W120_THREADS *threads,
    PVOID space, HANDLE handle)
{
    WK_W120_THREAD_RECORD *record;
#ifdef MUTATE_20
    (void)space;
#endif
    for (record = threads->Records; record; record = record->Next)
        if (record->Published &&
#ifndef MUTATE_20
            record->Namespace == space &&
#endif
            record->Handle == handle)
            return record;
    return NULL;
}

/* The start bridge can identify a body before creation commits its anchor. */
static WK_W120_THREAD_RECORD *findReferenceBody(WK_W120_THREADS *threads, PVOID body)
{
    WK_W120_THREAD_RECORD *record = findBody(threads, body);
    if (record || !body)
        return record;
    for (record = threads->Records; record; record = record->Next)
        if (record->Startup == Starting && record->StartBody == body)
            return record;
    return NULL;
}

static BOOLEAN unused(WK_W120_THREAD_RECORD *record)
{
    WK_W120_THREADS *threads = record->Threads;
    WK_W120_POINTER_ACQUIRE *acquire;
    if (record->Pins || record->Handle ||
#ifdef WK_W120_THREAD_ROUTE_0150
        ownerCounted(record) ||
#endif
#ifndef MUTATE_19
        record->Execution ||
#endif
        (record->Body && record->Exposed) || record->Signal == SignalPending ||
        record->Signal == Signalling)
        return FALSE;
#ifndef MUTATE_54
    /* An acquire may have started before this record was published. */
    for (acquire = threads->PointerAcquires; acquire; acquire = acquire->Next)
        if (acquire->Body &&
            (record->Body ? record->Body : record->StartBody) == acquire->Body) {
            threads->DeferredReclaim = TRUE;
            return FALSE;
        }
#else
    (void)acquire;
#endif
#ifndef MUTATE_56
    if (record->Body && threads->UnmatchedHandleAcquires) {
        threads->DeferredReclaim = TRUE;
        return FALSE;
    }
#else
    (void)threads;
#endif
    return TRUE;
}

static BOOLEAN retainExternal(WK_W120_THREADS *threads, WK_W120_THREAD_RECORD *record)
{
    if (!record || record->Exposed)
        return FALSE;
    record->Exposed = TRUE;
    if (!record->Body)
        return FALSE; /* The creator accounts for it if the anchor commits. */
    ++threads->RetainedRecords;
    return TRUE;
}

static VOID reportRetention(BOOLEAN retained)
{
    if (retained)
        DbgPrint("WKW120: retaining thread sidecar and anchor after external reference\n");
}

static VOID unlinkRecord(WK_W120_THREADS *threads, WK_W120_THREAD_RECORD *record)
{
    WK_W120_THREAD_RECORD **link = &threads->Records;
    while (*link != record)
        link = &(*link)->Next;
    *link = record->Next;
}

static VOID freeRecord(WK_W120_THREADS *threads, WK_W120_THREAD_RECORD *record)
{
    if (record->Body)
        threads->Native->Dereference(record->Body);
    threads->Native->Free(threads->Context, record);
}

/* Leave the registry before any native release. An unlink transfers its
 * anchor to this call until the native dereference completes. */
static VOID drop(WK_W120_THREADS *threads, WK_W120_THREAD_RECORD *record,
    ULONG_PTR flags)
{
    BOOLEAN reclaim = FALSE;
    if (record) {
        --record->Pins;
        reclaim = unused(record);
        if (reclaim)
            unlinkRecord(threads, record);
    }
    threads->Native->Unlock(threads->Context, flags);
    if (reclaim)
        freeRecord(threads, record);
}

/* A failed setup still owns its private native handle. Close it in the
 * original namespace, after retirement or while an aborted start is gated. */
static BOOLEAN closePrivate(WK_W120_THREADS *threads,
    WK_W120_THREAD_RECORD *record, ULONG_PTR flags)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    HANDLE handle = record->Handle;
    PVOID space = record->Namespace;
    BOOLEAN closed;

    record->Closing = TRUE;
    native->Unlock(threads->Context, flags);
    /* An unknown original identity cannot authorise even a later retry. */
#ifdef MUTATE_57
    closed = native->HandleNamespace(threads->Context, handle) == space &&
#else
    closed = space && native->HandleNamespace(threads->Context, handle) == space &&
#endif
        NT_SUCCESS(native->Close(handle));
    flags = native->Lock(threads->Context);
    record->Closing = FALSE;
    if (closed)
        record->Handle = NULL;
    drop(threads, record, flags);
    return closed;
}

static BOOLEAN bindStart(WK_W120_THREAD_RECORD *record, ULONG_PTR subject,
    PVOID body)
{
    if (!record->Execution || !subject || !body)
        return FALSE;
    if (record->Subject)
        return record->Subject == subject && record->StartBody == body;
    if (findSubject(record->Threads, subject))
        return FALSE;
    record->Subject = subject;
    record->StartBody = body;
    return TRUE;
}

ULONGLONG NTAPI WkThreadBindStart(PVOID startContext, ULONG_PTR subject, PVOID body)
{
    WK_W120_THREAD_RECORD *record = startContext;
    WK_W120_THREADS *threads = record->Threads;
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    ULONG_PTR flags = native->Lock(threads->Context);
    ULONGLONG generation = 0;
#ifndef MUTATE_5
    if (bindStart(record, subject, body))
        generation = record->Generation;
#else
    (void)subject;
    (void)body;
#endif
    native->Unlock(threads->Context, flags);
    return generation;
}

#ifdef WK_THREAD_CANDIDATE_PATHS
static VOID completeSignal(WK_W120_THREADS *, WK_W120_THREAD_RECORD *);

/* The caller holds the registry lock and has identified the bound worker.
 * No owner code may run after this point. */
static VOID finishCandidateWorker(WK_W120_THREADS *threads,
    WK_W120_THREAD_RECORD *record, NTSTATUS status, ULONG_PTR flags)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    BOOLEAN signal = record->Signal == NoSignal || record->Signal == SignalPending;
    BOOLEAN aborted = record->Startup == AbortWorker;

    record->ExitStatus = status;
    record->ExitIntent = TRUE;
    if (signal)
        record->Signal = Signalling;
    ++record->Pins;
    record->Execution = FALSE;
    if (signal) {
        native->Unlock(threads->Context, flags);
        completeSignal(threads, record);
        flags = native->Lock(threads->Context);
    }
    drop(threads, record, flags);
    if (aborted)
        WkThreadDrain(threads);
}
#endif

NTSTATUS WkThreadTerminate(WK_W120_THREADS *threads, NTSTATUS status)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    PVOID body = NULL;
    ULONG_PTR subject = native->CurrentThread(threads->Context, &body);
    ULONG_PTR flags = native->Lock(threads->Context);
    WK_W120_THREAD_RECORD *record = subject ? findSubject(threads, subject) : NULL;

    if (record && record->StartBody == body) {
#ifdef WK_THREAD_CANDIDATE_PATHS
        if (threads->Candidate && record->Startup == RunWorker) {
            KEVENT parked;

            finishCandidateWorker(threads, record, status, flags);
            native->Terminate(status);
            /* A returning terminate must never resume the owner after a join. */
            native->InitializeEvent(&parked, NotificationEvent, FALSE);
            for (;;)
                native->Wait(&parked, Executive, KernelMode, FALSE, NULL);
        }
#endif
        record->ExitStatus = status;
        record->ExitIntent = TRUE;
    }
    native->Unlock(threads->Context, flags);
    /* The VMM path releases execution at Destroy. Successful native
     * termination can discard this stack. */
    return native->Terminate(status);
}

static VOID NTAPI startThread(PVOID context)
{
    WK_W120_THREAD_RECORD *record = context;
    WK_W120_THREADS *threads = record->Threads;
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    PVOID body = NULL;
    ULONG_PTR subject = native->CurrentThread(threads->Context, &body);
    ULONG_PTR flags = native->Lock(threads->Context);
    BOOLEAN bound = bindStart(record, subject, body);
    BOOLEAN running = record->Execution;
#ifdef WK_THREAD_CANDIDATE_PATHS
    ULONGLONG generation = record->Generation;
    WK_W120_THREAD_RECORD *exiting;
#endif
    NTSTATUS status = STATUS_UNSUCCESSFUL;
#ifdef WK_W120_THREAD_ROUTE_0150
    PRKEVENT drained = NULL;

    if (record->Owner && !bound) {
        record->EntryBindFailed = TRUE;
        drained = ownerDrained(threads, record->Owner);
    }
#endif

    native->Unlock(threads->Context, flags);
#ifdef WK_W120_THREAD_ROUTE_0150
    signalOwner(native, drained);
#endif
    if (!running)
        return;
    if (bound) {
#ifdef WK_THREAD_CANDIDATE_PATHS
        if (threads->Candidate)
            native->SetEvent(&record->Started, IO_NO_INCREMENT, FALSE);
#endif
#ifndef MUTATE_4
        status = native->Wait(&record->Gate, Executive, KernelMode, FALSE, NULL);
#else
        status = STATUS_SUCCESS;
#endif
        flags = native->Lock(threads->Context);
        running = record->Execution && record->Signal == NoSignal;
        bound = record->Startup == RunWorker;
#ifdef MUTATE_4
        bound = TRUE;
#endif
#if defined(MUTATE_6) && defined(WK_THREAD_CANDIDATE_PATHS)
        /* Inject resident completion before the owner has run. */
        if (threads->Candidate && running && bound && status == STATUS_SUCCESS) {
            finishCandidateWorker(threads, record, status, flags);
            native->Terminate(status);
            return;
        }
#endif
        native->Unlock(threads->Context, flags);
        if (!running)
            return;
        if (bound && status == STATUS_SUCCESS) {
            record->Start(record->Argument);
            status = STATUS_SUCCESS;
        } else if (status == STATUS_SUCCESS) {
            status = STATUS_UNSUCCESSFUL;
        }
    }
#ifdef WK_THREAD_CANDIDATE_PATHS
    if (threads->Candidate) {
        flags = native->Lock(threads->Context);
        exiting = subject ? findSubject(threads, subject) : NULL;
        if (exiting && exiting == record && exiting->Generation == generation &&
            exiting->StartBody == body)
            finishCandidateWorker(threads, exiting, status, flags);
        else
            native->Unlock(threads->Context, flags);
        native->Terminate(status);
        return;
    }
#endif
    /* If this returns, leave the final continuation to the native start
     * trampoline. Only the VMM stop witness signals on this path. */
    WkThreadTerminate(threads, status);
}

static ULONG nativeCreateAccess(ULONG access)
{
    /* Record 0137: NTKERN accepts the Windows 2000 DDK thread mask.
     * Translate only the exact newer THREAD_ALL_ACCESS request. */
#ifdef MUTATE_61
    return access;
#else
    return access == 0x001fffffUL ? 0x001f03ffUL : access;
#endif
}

#ifdef WK_W120_THREAD_ROUTE_0150
static ACCESS_MASK routeReferenceAccess(ACCESS_MASK access)
{
    if (WK_ROUTE0150_REF_TRANSLATE && access == 0x001fffffUL)
        return 0x001f03ffUL;
    return access;
}

static NTSTATUS threadCreate(WK_W120_THREADS *threads, ULONG_PTR owner,
    PHANDLE out, ULONG access,
#else
NTSTATUS WkThreadCreate(WK_W120_THREADS *threads, PHANDLE out, ULONG access,
#endif
    POBJECT_ATTRIBUTES attributes, HANDLE process, PCLIENT_ID client,
    PKSTART_ROUTINE start, PVOID argument)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    WK_W120_THREAD_RECORD *record, *previous;
    HANDLE handle = NULL;
    PVOID anchor = NULL, space;
    ULONG_PTR flags;
    BOOLEAN commit, retained = FALSE;
    NTSTATUS status, setup;
#ifdef WK_W120_THREAD_ROUTE_0150
    NTSTATUS preflight = STATUS_SUCCESS;
    WK_W120_THREAD_OWNER *ownerState = NULL;
    PRKEVENT drained = NULL;
#endif

    if (!out || !start)
        return STATUS_INVALID_PARAMETER;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (owner) {
        flags = native->Lock(threads->Context);
        ownerState = findOwner(threads, owner);
        status = ownerState && !ownerState->Stopping ?
            STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
        native->Unlock(threads->Context, flags);
        if (!NT_SUCCESS(status))
            return status;
    }
#endif
    record = native->Allocate(threads->Context, sizeof(*record));
    if (!record)
#ifndef MUTATE_1
        return STATUS_INSUFFICIENT_RESOURCES;
#else
        return STATUS_UNSUCCESSFUL;
#endif
    record->Threads = threads;
    record->Start = start;
    record->Argument = argument;
    record->Subject = 0;
    record->StartBody = record->Body = record->Namespace = NULL;
    record->Handle = NULL;
    record->Pins = 1;
    record->Exposed = FALSE;
    record->Startup = Starting;
    record->Signal = NoSignal;
    record->ExitStatus = STATUS_SUCCESS;
    record->ExitIntent = record->Published = record->Closing = FALSE;
    record->Execution = TRUE;
    native->InitializeEvent(&record->Complete, NotificationEvent, FALSE);
    native->InitializeEvent(&record->Gate, NotificationEvent, FALSE);
#ifdef WK_THREAD_CANDIDATE_PATHS
    if (threads->Candidate)
        native->InitializeEvent(&record->Started, NotificationEvent, FALSE);
#endif

    flags = native->Lock(threads->Context);
    if (threads->Generation == ~(ULONGLONG)0) {
        native->Unlock(threads->Context, flags);
        freeRecord(threads, record);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
#ifdef WK_W120_THREAD_ROUTE_0150
    if (ownerState && ownerState->Stopping) {
        native->Unlock(threads->Context, flags);
        freeRecord(threads, record);
        return STATUS_NOT_SUPPORTED;
    }
    record->Owner = ownerState;
    record->EntryBindFailed = FALSE;
#endif
    record->Generation = ++threads->Generation;
    record->Next = threads->Records;
    threads->Records = record;
#ifdef MUTATE_2
    record->Pins = 0;
#endif
    native->Unlock(threads->Context, flags);

    status = native->Create(&handle, nativeCreateAccess(access), attributes, process, client,
        startThread, record);
#ifdef MUTATE_2
    flags = native->Lock(threads->Context);
    ++record->Pins;
    native->Unlock(threads->Context, flags);
#endif
    if (!NT_SUCCESS(status)) {
        flags = native->Lock(threads->Context);
#ifndef MUTATE_3
        record->Execution = FALSE;
#endif
#ifdef WK_W120_THREAD_ROUTE_0150
        if (record->Owner) {
            record->Startup = AbortWorker;
            drained = ownerDrained(threads, record->Owner);
        }
#endif
        drop(threads, record, flags);
#ifdef WK_W120_THREAD_ROUTE_0150
        signalOwner(native, drained);
#endif
        return status;
    }

    space = native->HandleNamespace(threads->Context, handle);
    /* The creator pin covers the setup reference until it becomes the
     * record's anchor or is released on setup failure. */
#ifdef MUTATE_58
    setup = native->ReferenceHandle(handle, 0, NULL, KernelMode, &anchor, NULL);
#else
    setup = space ? native->ReferenceHandle(handle, 0, NULL, KernelMode, &anchor, NULL)
        : STATUS_NOT_SUPPORTED;
#endif
#ifdef WK_THREAD_CANDIDATE_PATHS
    if (threads->Candidate && NT_SUCCESS(setup)) {
        LARGE_INTEGER deadline;
        BOOLEAN waitForStart;

        flags = native->Lock(threads->Context);
        waitForStart = !record->Subject;
        native->Unlock(threads->Context, flags);
        /* Allow native creation to return before the thunk is scheduled.
         * Keep the handle private unless the exact start token binds. */
        deadline.QuadPart = -10000000L; /* one second */
#ifdef MUTATE_63
        (void)waitForStart;
        (void)deadline;
#else
        if (waitForStart)
            (void)native->Wait(&record->Started, Executive, KernelMode, FALSE, &deadline);
#endif
    }
#endif
#ifdef WK_W120_THREAD_ROUTE_0150
    if (owner && NT_SUCCESS(setup) && handle && anchor) {
        PVOID body = NULL;

        /* Some vendor task helpers use the body even on reference failure. */
        preflight = native->ReferenceHandle(handle, routeReferenceAccess(access),
            NULL, KernelMode, &body, NULL);
        if (NT_SUCCESS(preflight))
            native->Dereference(body);
        routeTrace("WKW120 route 0150 create reference status=", (ULONG)preflight);
    }
#endif
    flags = native->Lock(threads->Context);
    previous = space ? findHandle(threads, space, handle) : NULL;
    commit =
#ifdef WK_W120_THREAD_ROUTE_0150
        NT_SUCCESS(preflight) && !record->EntryBindFailed &&
#endif
        NT_SUCCESS(setup) && handle && anchor && record->Subject &&
#ifndef MUTATE_34
        anchor == record->StartBody &&
#endif
        !findBody(threads, anchor) && (!previous || previous->Closing) &&
        (record->Execution || record->Signal != NoSignal);
    /* An unproved namespace can never authorize a close. The native handle
     * is lost on this failure path, but cannot hold up record retirement. */
#ifdef MUTATE_57
    record->Handle = handle;
#else
    record->Handle = space ? handle : NULL;
#endif
    record->Namespace = space;
    if (commit) {
        /* A successful reuse can become visible inside the older close.
         * That close still owns and will update only its original record. */
        if (previous)
            previous->Published = FALSE;
#ifndef MUTATE_16
        record->Body = anchor;
        anchor = NULL;
#else
        record->Body = anchor;
#endif
        if (record->Exposed) {
            ++threads->RetainedRecords;
            retained = TRUE;
        }
        record->Published = TRUE;
        record->Startup = RunWorker;
    } else {
        record->Startup = AbortWorker;
#ifdef WK_W120_THREAD_ROUTE_0150
        drained = ownerDrained(threads, record->Owner);
#endif
        if (!record->Subject || !space)
            threads->OwnershipUncertain = TRUE;
    }
#ifdef WK_W120_THREAD_ROUTE_0150
    if (!NT_SUCCESS(preflight)) {
        /* Keep the creator pin and anchor while settling the gated handle.
         * A failed close leaves the handle for the existing retirement retry. */
        ++record->Pins;
        (void)closePrivate(threads, record, flags);
    } else
#endif
        native->Unlock(threads->Context, flags);

#ifdef WK_W120_THREAD_ROUTE_0150
    signalOwner(native, drained);
#endif
    reportRetention(retained);
    if (anchor && NT_SUCCESS(setup))
        native->Dereference(anchor);
    native->SetEvent(&record->Gate, IO_NO_INCREMENT, FALSE);
    if (commit)
        *out = handle;

    flags = native->Lock(threads->Context);
#ifndef MUTATE_29
    if (!commit && record->Handle && !record->Execution)
        closePrivate(threads, record, flags);
    else
#endif
        drop(threads, record, flags);
    if (commit)
        return status;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (!NT_SUCCESS(preflight))
        return preflight;
#endif
    return NT_SUCCESS(setup) ? STATUS_NOT_SUPPORTED : setup;
}

#ifdef WK_W120_THREAD_ROUTE_0150
NTSTATUS WkThreadCreate(WK_W120_THREADS *threads, PHANDLE out, ULONG access,
    POBJECT_ATTRIBUTES attributes, HANDLE process, PCLIENT_ID client,
    PKSTART_ROUTINE start, PVOID argument)
{
    return threadCreate(threads, 0, out, access, attributes, process, client,
        start, argument);
}

#ifdef WK_W120_THREAD_HOST
ULONG_PTR WkThreadTestOwner(PVOID token)
{
    WK_W120_THREAD_RECORD *record = token;
    WK_W120_THREADS *threads = record->Threads;
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    ULONG_PTR flags = native->Lock(threads->Context);
    ULONG_PTR owner = record->Owner ? record->Owner->Tag : 0;

    native->Unlock(threads->Context, flags);
    return owner;
}
#endif
#endif

static BOOLEAN threadControl(WK_W120_THREADS *threads, ULONG message,
    ULONG_PTR subject, ULONGLONG generation, BOOLEAN raw)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    WK_W120_THREAD_RECORD *record;
    ULONG_PTR flags;
    BOOLEAN matched;

    if ((message != WK_THREAD_NOT_EXECUTABLE && message != WK_THREAD_DESTROY) ||
        !subject || (!raw && !generation))
        return FALSE;
#ifdef MUTATE_7
    {
        PVOID body;
        subject = native->CurrentThread(threads->Context, &body);
    }
#endif
    flags = native->Lock(threads->Context);
    record = findSubject(threads, subject);
#ifndef MUTATE_10
    matched = record && (raw || record->Generation == generation);
#else
    matched = record != NULL;
#endif
    if (matched) {
        if (message == WK_THREAD_NOT_EXECUTABLE) {
#ifndef MUTATE_8
#ifndef MUTATE_26
            if (record->Signal == NoSignal)
#endif
                record->Signal = SignalPending;
#endif
        } else {
#ifndef MUTATE_9
            record->Execution = FALSE;
#endif
            if (record->Signal == NoSignal)
                threads->OwnershipUncertain = TRUE;
        }
    }
    native->Unlock(threads->Context, flags);
    return matched;
}

BOOLEAN WkThreadControl(WK_W120_THREADS *threads, ULONG message,
    ULONG_PTR subject, ULONGLONG generation)
{
    return threadControl(threads, message, subject, generation, FALSE);
}

/* The caller owns a pin or set Signalling under the registry lock. */
static VOID completeSignal(WK_W120_THREADS *threads, WK_W120_THREAD_RECORD *record)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    ULONG_PTR flags;

#ifdef WK_W120_THREAD_ROUTE_0150
    PRKEVENT drained;
#endif

    native->SetEvent(&record->Complete, IO_NO_INCREMENT, FALSE);
    flags = native->Lock(threads->Context);
    record->Signal = Signalled;
#ifdef WK_W120_THREAD_ROUTE_0150
    drained = ownerDrained(threads, record->Owner);
#endif
    native->Unlock(threads->Context, flags);
#ifdef WK_W120_THREAD_ROUTE_0150
    signalOwner(native, drained);
#endif
}

BOOLEAN WkThreadDrain(WK_W120_THREADS *threads)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    WK_W120_THREAD_RECORD *record, *cleanup;
    ULONG_PTR flags;

    for (;;) {
        flags = native->Lock(threads->Context);
        cleanup = NULL;
        for (record = threads->Records; record; record = record->Next) {
            if (record->Signal == SignalPending || unused(record))
                break;
            if (record->Startup == AbortWorker && record->Handle &&
                !record->Execution && !record->Closing && !record->Pins)
                cleanup = record;
        }
        if (record && record->Signal == SignalPending) {
#ifndef MUTATE_11
            record->Signal = Signalling;
#else
            record->Signal = Signalled;
#endif
            native->Unlock(threads->Context, flags);
            completeSignal(threads, record);
        } else if (record) {
            unlinkRecord(threads, record);
            native->Unlock(threads->Context, flags);
            freeRecord(threads, record);
        } else if (cleanup) {
            ++cleanup->Pins;
            if (!closePrivate(threads, cleanup, flags))
                return FALSE;
        } else {
            native->Unlock(threads->Context, flags);
            return TRUE;
        }
    }
}

NTSTATUS WkThreadClose(WK_W120_THREADS *threads, HANDLE handle)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    PVOID space = native->HandleNamespace(threads->Context, handle);
    ULONG_PTR flags;
    WK_W120_THREAD_RECORD *record;
    NTSTATUS status;

    if (!space)
        return STATUS_NOT_SUPPORTED;
    flags = native->Lock(threads->Context);
    record = findHandle(threads, space, handle);
    if (record) {
        if (record->Closing) {
            native->Unlock(threads->Context, flags);
            return STATUS_INVALID_HANDLE;
        }
        record->Closing = TRUE;
        ++record->Pins;
    }
    native->Unlock(threads->Context, flags);

    status = native->Close(handle);
    flags = native->Lock(threads->Context);
    if (record) {
        record->Closing = FALSE;
#ifndef MUTATE_15
        if (NT_SUCCESS(status))
#endif
        {
            record->Published = FALSE;
            record->Handle = NULL;
        }
    }
    drop(threads, record, flags);
    return status;
}

/* Called with the registry locked after an acquisition ends. A full
 * pass leaves the flag set if any remaining acquisition blocks reclaim. */
static VOID reclaimDeferred(WK_W120_THREADS *threads, ULONG_PTR flags)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    WK_W120_THREAD_RECORD *record;

    if (threads->DeferredReclaim) {
        for (;;) {
            threads->DeferredReclaim = FALSE;
            for (record = threads->Records; record; record = record->Next)
                if (unused(record))
                    break;
            if (!record)
                break;
            unlinkRecord(threads, record);
            native->Unlock(threads->Context, flags);
            freeRecord(threads, record);
            flags = native->Lock(threads->Context);
        }
    }
    native->Unlock(threads->Context, flags);
}

/* An unmatched handle can resolve to a known body through an alias.
 * Defer unlink until validation has seen that body, even during close. */
static VOID finishUnmatchedHandle(WK_W120_THREADS *threads)
{
    ULONG_PTR flags = threads->Native->Lock(threads->Context);

    --threads->UnmatchedHandleAcquires;
    reclaimDeferred(threads, flags);
}

/* On success the caller owns the native reference and the original pin. */
static NTSTATUS acquireHandleReference(WK_W120_THREADS *threads, HANDLE handle,
    ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode, PVOID *out,
    POBJECT_HANDLE_INFORMATION info, WK_W120_THREAD_RECORD **pin)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    PVOID space = native->HandleNamespace(threads->Context, handle);
    ULONG_PTR flags;
    WK_W120_THREAD_RECORD *record;
    PVOID body = NULL;
    NTSTATUS status;
    BOOLEAN mismatch = FALSE;

    if (!space)
        return STATUS_NOT_SUPPORTED;
    flags = native->Lock(threads->Context);
    record = findHandle(threads, space, handle);
    if (!record)
        ++threads->UnmatchedHandleAcquires;
#ifndef MUTATE_14
    else
        ++record->Pins;
#endif
    native->Unlock(threads->Context, flags);

#ifdef MUTATE_13
    (void)access;
    (void)type;
    (void)mode;
    (void)info;
    status = native->ReferenceHandle(handle, 0, NULL, KernelMode, &body, NULL);
#else
#ifdef WK_W120_THREAD_ROUTE_0150
    /* Only the pinned association was preflighted with this mask.
     * Validate the native body below before exposing the reference. */
    if (record && record->Owner && !type && mode == KernelMode)
        access = routeReferenceAccess(access);
#endif
    status = native->ReferenceHandle(handle, access, type, mode, &body, info);
#endif
    flags = native->Lock(threads->Context);
    if (NT_SUCCESS(status)) {
        /* The association is the one found before entering native. A
         * returned body from another generation cannot move that pin. */
#if defined(MUTATE_27)
        mismatch = record && record->Body != body;
#elif defined(MUTATE_28)
        mismatch = !record && findReferenceBody(threads, body) != NULL;
#else
        mismatch = record ? record->Body != body : findReferenceBody(threads, body) != NULL;
#endif
    }
    native->Unlock(threads->Context, flags);

    if (mismatch) {
        native->Dereference(body);
        status = STATUS_NOT_SUPPORTED;
    }
    if (!record)
        finishUnmatchedHandle(threads);
    if (!NT_SUCCESS(status)) {
#ifndef MUTATE_14
        if (record)
            drop(threads, record, native->Lock(threads->Context));
#endif
        return status;
    }
#ifndef MUTATE_14
    *pin = record;
#else
    *pin = NULL;
#endif
    *out = body;
    return status;
}

NTSTATUS WkThreadReferenceHandle(WK_W120_THREADS *threads, HANDLE handle,
    ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode, PVOID *out,
    POBJECT_HANDLE_INFORMATION info)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    WK_W120_THREAD_RECORD *record;
    PVOID body;
    BOOLEAN retained;
    NTSTATUS status = acquireHandleReference(threads, handle, access, type,
        mode, &body, info, &record);

    if (NT_SUCCESS(status)) {
        ULONG_PTR flags = native->Lock(threads->Context);
#ifndef MUTATE_51
        retained = retainExternal(threads, record);
#else
        retained = FALSE;
#endif
#ifndef MUTATE_12
        *out = body;
#else
        *out = record ? &record->Complete : body;
#endif
        drop(threads, record, flags);
        reportRetention(retained);
    }
    return status;
}

static WK_W120_THREAD_RECORD *pinBody(WK_W120_THREADS *threads, PVOID body)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    ULONG_PTR flags = native->Lock(threads->Context);
    WK_W120_THREAD_RECORD *record = findBody(threads, body);
    if (record)
        ++record->Pins;
    native->Unlock(threads->Context, flags);
    return record;
}

static VOID beginPointerAcquire(WK_W120_THREADS *threads,
    WK_W120_POINTER_ACQUIRE *acquire, PVOID body)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    ULONG_PTR flags = native->Lock(threads->Context);
    acquire->Body = body;
    acquire->Next = threads->PointerAcquires;
    threads->PointerAcquires = acquire;
    native->Unlock(threads->Context, flags);
}

static VOID finishPointerAcquire(WK_W120_THREADS *threads,
    WK_W120_POINTER_ACQUIRE *acquire, BOOLEAN success)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    ULONG_PTR flags = native->Lock(threads->Context);
    WK_W120_POINTER_ACQUIRE **link = &threads->PointerAcquires;
    WK_W120_THREAD_RECORD *record = findReferenceBody(threads, acquire->Body);
    BOOLEAN retained = FALSE;

    while (*link != acquire)
        link = &(*link)->Next;
    *link = acquire->Next;
#ifndef MUTATE_53
    if (success)
#endif
        retained = retainExternal(threads, record);
#ifdef MUTATE_53
    (void)success;
#endif
#ifdef MUTATE_59
    native->Unlock(threads->Context, flags);
#else
    reclaimDeferred(threads, flags);
#endif
    reportRetention(retained);
}

NTSTATUS WkThreadReferencePointer(WK_W120_THREADS *threads, PVOID body,
    ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    WK_W120_POINTER_ACQUIRE acquire;
    NTSTATUS status;
    beginPointerAcquire(threads, &acquire, body);
#ifndef MUTATE_21
    status = native->ReferencePointer(body, access, type, mode);
#else
    status = native->ReferencePointer(body, access, NULL, KernelMode);
    (void)type;
    (void)mode;
#endif
#ifdef MUTATE_30
    finishPointerAcquire(threads, &acquire, FALSE);
#else
    finishPointerAcquire(threads, &acquire, (BOOLEAN)NT_SUCCESS(status));
#endif
    return status;
}

VOID WkThreadReference(WK_W120_THREADS *threads, PVOID body)
{
    WK_W120_POINTER_ACQUIRE acquire;
    beginPointerAcquire(threads, &acquire, body);
#ifndef MUTATE_17
    threads->Native->Reference(body);
#endif
    finishPointerAcquire(threads, &acquire, TRUE);
}

VOID WkThreadDereference(WK_W120_THREADS *threads, PVOID body)
{
    WK_W120_THREAD_RECORD *record = pinBody(threads, body);
    ULONG_PTR flags;

    /* A body-only release cannot identify which acquisition it balances. */
#ifndef MUTATE_18
    threads->Native->Dereference(body);
#endif
    flags = threads->Native->Lock(threads->Context);
#ifdef MUTATE_50
    if (record)
        record->Exposed = FALSE;
#endif
    drop(threads, record, flags);
}

/* A routed wait may arrive after the stop witness but before the global
 * event callback. The DDK allows KeSetEvent with Wait=FALSE at the IRQLs
 * allowed for these callers. The caller's pin spans any reentry. */
static PVOID completionTarget(WK_W120_THREADS *threads, WK_W120_THREAD_RECORD *record)
{
#if defined(WK_THREAD_CANDIDATE_PATHS) && !defined(MUTATE_64)
    if (threads->Candidate) {
        const WK_W120_THREAD_NATIVE *native = threads->Native;
        ULONG_PTR flags = native->Lock(threads->Context);
        BOOLEAN pending = record->Signal == SignalPending;

        if (pending)
            record->Signal = Signalling;
        native->Unlock(threads->Context, flags);
        if (pending)
            completeSignal(threads, record);
    }
#else
    (void)threads;
#endif
    return &record->Complete;
}

static PVOID waitTarget(WK_W120_THREADS *threads, PVOID body,
    WK_W120_THREAD_RECORD **pin)
{
#ifdef MUTATE_22
    ULONG_PTR flags = threads->Native->Lock(threads->Context);
    WK_W120_THREAD_RECORD *record = findBody(threads, body);
    threads->Native->Unlock(threads->Context, flags);
    *pin = NULL;
    if (record)
        return &record->Complete;
#else
    *pin = pinBody(threads, body);
    if (*pin)
        return completionTarget(threads, *pin);
#endif
    /* The candidate has no positive classifier for caller-owned objects. */
#ifndef MUTATE_60
    if (WK_THREAD_IS_CANDIDATE(threads))
        return NULL;
#endif
    if (threads->Native->IsThread &&
        threads->Native->IsThread(threads->Context, body))
        return NULL;
    return body;
}

static VOID unpin(WK_W120_THREADS *threads, WK_W120_THREAD_RECORD *record)
{
    if (record)
        drop(threads, record, threads->Native->Lock(threads->Context));
}

NTSTATUS WkThreadWait(WK_W120_THREADS *threads, PVOID body, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    WK_W120_THREAD_RECORD *record;
    PVOID target = waitTarget(threads, body, &record);
    NTSTATUS status;

    if (!target && (body || WK_THREAD_IS_CANDIDATE(threads)))
        return STATUS_NOT_SUPPORTED;
#ifndef MUTATE_24
    status = threads->Native->Wait(target, reason, mode, alertable, timeout);
#else
    (void)alertable;
    (void)timeout;
    status = threads->Native->Wait(target, reason, mode, FALSE, NULL);
#endif
    unpin(threads, record);
    return status;
}

NTSTATUS WkThreadWaitMultiple(WK_W120_THREADS *threads, ULONG count,
    PVOID *objects, WAIT_TYPE type, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    WK_W120_THREAD_RECORD *pins[MAXIMUM_WAIT_OBJECTS];
    PVOID targets[MAXIMUM_WAIT_OBJECTS];
    ULONG index;
    NTSTATUS status = STATUS_NOT_SUPPORTED;

    if (!count || count > MAXIMUM_WAIT_OBJECTS)
        return STATUS_INVALID_PARAMETER;
    for (index = 0; index < count; ++index) {
        targets[index] = waitTarget(threads, objects[index], &pins[index]);
        if (!targets[index] && (objects[index] || WK_THREAD_IS_CANDIDATE(threads)))
            break;
#ifdef MUTATE_41
        objects[index] = targets[index];
#endif
    }
    if (index == count) {
#ifdef MUTATE_23
        if (count > 1) {
            PVOID first = targets[0];
            targets[0] = targets[1];
            targets[1] = first;
        }
#endif
#ifdef MUTATE_42
        if (type == WaitAll) {
            ULONG i;
            for (i = 0; i < count; ++i) {
                status = threads->Native->Wait(targets[i], reason, mode,
                    alertable, timeout);
                if (status != STATUS_SUCCESS)
                    break;
            }
        } else
            status = threads->Native->WaitMultiple(count, targets, type, reason,
                mode, alertable, timeout, blocks);
#elif defined(MUTATE_32)
        (void)blocks;
        status = threads->Native->WaitMultiple(count, targets, type, reason,
            mode, alertable, timeout, NULL);
#elif defined(MUTATE_33)
        (void)type;
        status = threads->Native->WaitMultiple(count, targets, WaitAny, reason,
            mode, alertable, timeout, blocks);
#else
        status = threads->Native->WaitMultiple(count, targets, type, reason,
            mode, alertable, timeout, blocks);
#endif
    }
#ifdef MUTATE_31
    if (index != count)
        return status;
#endif
    while (index)
        unpin(threads, pins[--index]);
    return status;
}

NTSTATUS WkThreadWaitHandle(WK_W120_THREADS *threads, HANDLE handle,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    const WK_W120_THREAD_NATIVE *native = threads->Native;
    PVOID body, target = NULL;
    WK_W120_THREAD_RECORD *record;
    POBJECT_HANDLE_INFORMATION handleInfo = NULL;
    NTSTATUS status;
#ifdef WK_THREAD_CANDIDATE_PATHS
    OBJECT_HANDLE_INFORMATION info;

    if (threads->Candidate) {
        info.GrantedAccess = 0;
        handleInfo = &info;
    }
#endif
#ifdef MUTATE_25
    status = acquireHandleReference(threads, handle, 0,
#else
    status = acquireHandleReference(threads, handle, SYNCHRONIZE,
#endif
        NULL, KernelMode, &body, handleInfo, &record);

    if (!NT_SUCCESS(status))
        return status;
#ifdef MUTATE_52
    {
        ULONG_PTR flags = native->Lock(threads->Context);
        BOOLEAN retained = retainExternal(threads, record);
        native->Unlock(threads->Context, flags);
        reportRetention(retained);
    }
#endif
#if defined(WK_THREAD_CANDIDATE_PATHS) && !defined(MUTATE_62)
    if (threads->Candidate && !(info.GrantedAccess & SYNCHRONIZE)) {
        status = STATUS_ACCESS_DENIED;
    } else
#endif
    if (record) {
        target = completionTarget(threads, record);
    } else if (!WK_THREAD_IS_CANDIDATE(threads) && native->HandleWaitTarget) {
#ifndef MUTATE_40
        if (!native->IsThread || !native->IsThread(threads->Context, body))
#endif
            target = native->HandleWaitTarget(threads->Context, body);
#ifdef MUTATE_49
        if (target)
            target = body;
#endif
    }
    if (target)
        status = native->Wait(target, Executive, KernelMode, alertable, timeout);
    else if (NT_SUCCESS(status))
        status = STATUS_NOT_SUPPORTED;
    /* Keep the record pinned through the native release. Dropping its
     * anchor first would let the release reenter with no sidecar. */
#ifdef MUTATE_55
    unpin(threads, record);
#endif
#ifndef MUTATE_35
    native->Dereference(body);
#endif
#ifndef MUTATE_55
    unpin(threads, record);
#endif
    return status;
}

static WK_W120_THREADS threadRegistry;
static WK_W120_THREAD_NATIVE threadOriginals;
static WK_W120_THREAD_REQUEST_DRAIN threadRequestDrain;
static PKTHREAD (NTAPI *threadNativeCurrent)(VOID);
static unsigned long (WK_CDECL *threadVmmCurrent)(void);
static BOOLEAN threadActive;
#ifdef WK_W120_THREAD_CANDIDATE
static PVOID (NTAPI *threadCurrentProcess)(VOID);
static KIRQL (NTAPI *threadCurrentIrql)(VOID);
#ifdef WK_W120_THREAD_ROUTE_0150
static PVOID threadFirstCreateProcess;
static BOOLEAN threadFirstCreateCaptured;
#endif

static PVOID NTAPI candidateNamespace(PVOID context, HANDLE handle)
{
    /* H1: the native process pointer is a candidate table identity. */
    (void)context;
    (void)handle;
    return threadCurrentProcess();
}
#endif

static ULONG_PTR NTAPI currentIdentity(PVOID context, PVOID *body)
{
    (void)context;
    *body = threadNativeCurrent();
    return threadVmmCurrent();
}

unsigned NTAPI WkW120ThreadPrepare(const WKW120_THREAD_BOOT *boot,
    const WKW120_THREAD_PLATFORM *platform)
{
    const WK_W120_THREAD_SERVICES *services;

    if (threadRegistry.Native || !boot || !platform ||
#ifdef WK_W120_THREAD_CANDIDATE
        platform->Abi != WK_W120_THREAD_CANDIDATE_ABI ||
        !boot->CurrentProcess || !boot->CurrentIrql ||
#else
        platform->Abi != WK_W120_THREAD_QUALIFIED_ABI ||
#endif
        (platform->Profile != WKW120_THREAD_SE && platform->Profile != WKW120_THREAD_ME) ||
        !platform->CurrentVmmThread || !boot->Create || !boot->Terminate ||
        !boot->ReferenceHandle || !boot->ReferencePointer || !boot->Reference ||
        !boot->Dereference || !boot->Close || !boot->Wait || !boot->WaitMultiple ||
        !boot->InitializeEvent || !boot->SetEvent || !boot->CurrentThread ||
        boot->RawZwWait != (const VOID *)boot->Wait)
        return FALSE;
    services = ((const WK_W120_THREAD_QUALIFIED_PLATFORM *)platform)->Services;
    if (!services || !services->RequestDrain || !services->Allocate ||
        !services->Free || !services->Lock || !services->Unlock
#ifndef WK_W120_THREAD_CANDIDATE
        || !services->HandleNamespace || !services->IsThread
#ifndef MUTATE_45
        || !services->HandleWaitTarget
#endif
#endif
        )
        return FALSE;

    threadOriginals.Create = boot->Create;
    threadOriginals.Terminate = boot->Terminate;
    threadOriginals.ReferenceHandle = boot->ReferenceHandle;
    threadOriginals.ReferencePointer = boot->ReferencePointer;
    threadOriginals.Reference = boot->Reference;
    threadOriginals.Dereference = boot->Dereference;
    threadOriginals.Close = boot->Close;
    threadOriginals.Wait = boot->Wait;
    threadOriginals.WaitMultiple = boot->WaitMultiple;
    threadOriginals.InitializeEvent = boot->InitializeEvent;
    threadOriginals.SetEvent = boot->SetEvent;
    threadOriginals.Allocate = services->Allocate;
    threadOriginals.Free = services->Free;
    threadOriginals.Lock = services->Lock;
    threadOriginals.Unlock = services->Unlock;
    threadOriginals.CurrentThread = currentIdentity;
#ifdef WK_W120_THREAD_CANDIDATE
    threadCurrentProcess = boot->CurrentProcess;
    threadCurrentIrql = boot->CurrentIrql;
    threadOriginals.HandleNamespace = candidateNamespace;
#else
    threadOriginals.HandleNamespace = services->HandleNamespace;
#endif
    threadOriginals.IsThread = services->IsThread;
    threadOriginals.HandleWaitTarget = services->HandleWaitTarget;
    threadNativeCurrent = boot->CurrentThread;
    threadVmmCurrent = platform->CurrentVmmThread;
    threadRequestDrain = services->RequestDrain;
    WkThreadInitialize(&threadRegistry, &threadOriginals, services->Context);
#ifdef WK_W120_THREAD_CANDIDATE
    threadRegistry.Candidate = TRUE;
#endif
    return TRUE;
}

unsigned NTAPI WkW120ThreadActivate(VOID)
{
    ULONG_PTR flags;
    if (!threadRegistry.Native)
        return FALSE;
    flags = threadOriginals.Lock(threadRegistry.Context);
    threadActive = TRUE;
    threadOriginals.Unlock(threadRegistry.Context, flags);
    return TRUE;
}

unsigned NTAPI WkW120ThreadReady(VOID)
{
    ULONG_PTR flags;
    BOOLEAN ready;
    if (!threadRegistry.Native)
        return FALSE;
    flags = threadOriginals.Lock(threadRegistry.Context);
#ifdef MUTATE_39
    ready = threadActive;
#else
    ready = threadActive && !threadRegistry.OwnershipUncertain;
#endif
    threadOriginals.Unlock(threadRegistry.Context, flags);
    return ready;
}

static BOOLEAN active(VOID)
{
    ULONG_PTR flags = threadOriginals.Lock(threadRegistry.Context);
    BOOLEAN activeNow = threadActive;
    threadOriginals.Unlock(threadRegistry.Context, flags);
    return activeNow;
}

VOID NTAPI WkW120ThreadControl(unsigned long message, unsigned long subject)
{
    if (threadRegistry.Native && active() &&
        threadControl(&threadRegistry, message, subject, 0, TRUE)) {
#if defined(MUTATE_36)
        return;
#elif defined(MUTATE_37)
        WkThreadDrain(&threadRegistry);
#else
#ifdef MUTATE_44
        if (message != WK_THREAD_DESTROY)
#endif
        threadRequestDrain(threadRegistry.Context);
#endif
    }
}

BOOLEAN NTAPI WkW120ThreadDrain(VOID)
{
    if (!threadRegistry.Native || !active())
        return TRUE;
#ifdef WK_W120_THREAD_CANDIDATE
    if (threadCurrentIrql() != PASSIVE_LEVEL)
        return FALSE;
#endif
    return WkThreadDrain(&threadRegistry);
}

NTSTATUS NTAPI WkW120Thread_PsCreateSystemThread(PHANDLE handle, ULONG access,
    POBJECT_ATTRIBUTES attributes, HANDLE process, PCLIENT_ID client,
    PKSTART_ROUTINE start, PVOID argument)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
#if defined(WK_W120_THREAD_CANDIDATE)
    if (!active() || threadCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_NOT_SUPPORTED;
#elif !defined(MUTATE_38)
    if (!active())
        return threadOriginals.Create(handle, nativeCreateAccess(access),
            attributes, process, client, start, argument);
#endif
    return WkThreadCreate(&threadRegistry, handle, access, attributes, process,
        client, start, argument);
}

#ifdef WK_W120_THREAD_ROUTE_0150
const WKW120_ROUTE_THREAD_TABLE_V1 WkW120RouteThreadTableV1 = {
    sizeof(WKW120_ROUTE_THREAD_TABLE_V1),
#define WKW120_ROUTE_THREAD_ADDRESS(name) (PVOID)WkW120Thread_##name,
    WKW120_THREAD_NAMES(WKW120_ROUTE_THREAD_ADDRESS)
#undef WKW120_ROUTE_THREAD_ADDRESS
    (PVOID)WkW120Thread_CreateOwned,
    (PVOID)WkW120Thread_NewOwner
};

ULONG_PTR NTAPI WkW120Thread_NewOwner(VOID)
{
    WK_W120_THREAD_OWNER *owner;
    ULONG_PTR flags, tag = 0;

    if (!threadRegistry.Native || !active())
        return 0;
    owner = threadOriginals.Allocate(threadRegistry.Context, sizeof(*owner));
    if (!owner)
        return 0;
    owner->Stopping = owner->DrainPending = FALSE;
    threadOriginals.InitializeEvent(&owner->Drained, NotificationEvent, FALSE);

    flags = threadOriginals.Lock(threadRegistry.Context);
    /* Publish the event before giving out the tag so stopping never allocates.
     * Owners live for the boot, so wrapping would reuse a tag. */
    if (threadRegistry.LastOwnerTag != ~(ULONG_PTR)0) {
        tag = ++threadRegistry.LastOwnerTag;
        owner->Tag = tag;
        owner->Next = threadRegistry.Owners;
        threadRegistry.Owners = owner;
    }
    threadOriginals.Unlock(threadRegistry.Context, flags);
    if (!tag)
        threadOriginals.Free(threadRegistry.Context, owner);
    return tag;
}

ULONG NTAPI WkW120Thread_Stopping(ULONG_PTR tag, PKEVENT *event)
{
    WK_W120_THREADS *threads = &threadRegistry;
    WK_W120_THREAD_OWNER *owner;
    ULONG_PTR flags;
    ULONG count = 0;

    if (!event)
        return 0;
    *event = NULL;
    if (!threads->Native)
        return 0;
    flags = threads->Native->Lock(threads->Context);
    owner = findOwner(threads, tag);
    if (owner) {
        owner->Stopping = TRUE;
        count = ownerCount(threads, owner);
        if (count) {
            owner->DrainPending = TRUE;
            *event = &owner->Drained;
        }
    }
    threads->Native->Unlock(threads->Context, flags);
    return count;
}

NTSTATUS NTAPI WkW120Thread_CreateOwned(ULONG_PTR owner, PHANDLE out, ULONG access,
    POBJECT_ATTRIBUTES attributes, HANDLE process, PCLIENT_ID client,
    PKSTART_ROUTINE start, PVOID argument)
{
    PVOID currentProcess, firstProcess;
    ULONG_PTR flags;
    KIRQL irql;

    if (!owner || !threadRegistry.Native || !active())
        return STATUS_NOT_SUPPORTED;
    irql = threadCurrentIrql();
    routeTrace("WKW120 route 0150 create irql=", (ULONG)irql);
    if (irql != PASSIVE_LEVEL)
        return STATUS_NOT_SUPPORTED;
    currentProcess = threadCurrentProcess();
    /* Capture the baseline only when the route is used. NULL is a value
     * worth tracing too, so keep a separate capture flag. */
    flags = threadOriginals.Lock(threadRegistry.Context);
    if (!threadFirstCreateCaptured) {
        threadFirstCreateProcess = currentProcess;
        threadFirstCreateCaptured = TRUE;
    }
    firstProcess = threadFirstCreateProcess;
    threadOriginals.Unlock(threadRegistry.Context, flags);
    routeTrace("WKW120 route 0150 create process=", (ULONG_PTR)currentProcess);
    if (currentProcess != firstProcess)
        routeTrace("WKW120 route 0150 create process mismatch, first=",
            (ULONG_PTR)firstProcess);

    /* NTKERN rejects even an empty non-NULL attributes pointer. Strip only
     * the exact form audited in record 0150 (Windows 2000 DDK ntddk.h). */
    if (attributes && !process && !client &&
        attributes->Length == sizeof(*attributes) &&
        attributes->Attributes == OBJ_KERNEL_HANDLE &&
        !attributes->RootDirectory && !attributes->ObjectName &&
        !attributes->SecurityDescriptor && !attributes->SecurityQualityOfService)
        attributes = NULL;

    return threadCreate(&threadRegistry, owner, out, access, attributes, process,
        client, start, argument);
}
#endif

NTSTATUS NTAPI WkW120Thread_PsTerminateSystemThread(NTSTATUS status)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
#ifdef WK_W120_THREAD_CANDIDATE
    if (threadCurrentIrql() != PASSIVE_LEVEL)
        return threadOriginals.Terminate(status);
#endif
    return active() ? WkThreadTerminate(&threadRegistry, status) :
        threadOriginals.Terminate(status);
}

NTSTATUS NTAPI WkW120Thread_ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access,
    POBJECT_TYPE type, KPROCESSOR_MODE mode, PVOID *out,
    POBJECT_HANDLE_INFORMATION info)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
    return active() ? WkThreadReferenceHandle(&threadRegistry, handle, access,
        type, mode, out, info) :
        threadOriginals.ReferenceHandle(handle, access, type, mode, out, info);
}

NTSTATUS NTAPI WkW120Thread_ObReferenceObjectByPointer(PVOID body, ACCESS_MASK access,
    POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
    return active() ? WkThreadReferencePointer(&threadRegistry, body, access,
        type, mode) : threadOriginals.ReferencePointer(body, access, type, mode);
}

#ifdef MUTATE_47
VOID WkW120Thread_ObfReferenceObject(PVOID body)
#else
VOID FASTCALL WkW120Thread_ObfReferenceObject(PVOID body)
#endif
{
    if (threadRegistry.Native) {
        if (active())
            WkThreadReference(&threadRegistry, body);
        else
            threadOriginals.Reference(body);
    }
}

VOID FASTCALL WkW120Thread_ObfDereferenceObject(PVOID body)
{
    if (threadRegistry.Native) {
        if (active())
            WkThreadDereference(&threadRegistry, body);
        else
            threadOriginals.Dereference(body);
    }
}

NTSTATUS NTAPI WkW120Thread_ZwClose(HANDLE handle)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
    return active() ? WkThreadClose(&threadRegistry, handle) :
        threadOriginals.Close(handle);
}

NTSTATUS NTAPI WkW120Thread_KeWaitForSingleObject(PVOID body, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
#ifdef MUTATE_48
    if (!active())
        return threadOriginals.Wait(body, reason, mode, alertable, timeout);
#endif
    return WkThreadWait(&threadRegistry, body, reason, mode, alertable, timeout);
}

NTSTATUS NTAPI WkW120Thread_KeWaitForMultipleObjects(ULONG count, PVOID *objects,
    WAIT_TYPE type, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
    return WkThreadWaitMultiple(&threadRegistry, count, objects, type, reason,
        mode, alertable, timeout, blocks);
}

#ifdef MUTATE_46
NTSTATUS WkW120Thread_ZwWaitForSingleObject(HANDLE handle, BOOLEAN alertable,
#else
NTSTATUS NTAPI WkW120Thread_ZwWaitForSingleObject(HANDLE handle, BOOLEAN alertable,
#endif
    PLARGE_INTEGER timeout)
{
    if (!threadRegistry.Native)
        return STATUS_NOT_SUPPORTED;
#ifdef MUTATE_43
    return threadOriginals.Wait(handle, Executive, KernelMode, alertable, timeout);
#else
#ifdef WK_W120_THREAD_CANDIDATE
    if (!active() || threadCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_NOT_SUPPORTED;
#endif
    /* The original name aliases a five-argument Ke entry on SE and Me. */
    return WkThreadWaitHandle(&threadRegistry, handle, alertable, timeout);
#endif
}
