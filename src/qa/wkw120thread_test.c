/* The record 0137 sidecar over a deterministic native thread dispatcher.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkw120thread.h"
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef WK_W120_THREAD_ROUTE_0150
#include <sys/wait.h>
#include <unistd.h>
#endif

#define CHECK(e) do { if (!(e)) { \
    fprintf(stderr, "wkw120thread_test:%d: %s\n", __LINE__, #e); exit(1); \
} } while (0)

#define DENIED ((NTSTATUS)0xc0000022L)
#define CREATE_OK ((NTSTATUS)0x40000001L)
#define ALL_ACCESS 0x001f03ffUL
#define VENDOR_ACCESS 0x001fffffUL
#define THREAD_TYPE ((POBJECT_TYPE)1)
#define EVENT_OBJECT_TYPE ((POBJECT_TYPE)2)
#define TEST_SEMAPHORE 5
#define TEST_HANDLE ((HANDLE)1)
#define SENTINEL ((HANDLE)99)
#define TEST_REASON ((KWAIT_REASON)7)
#define LIMIT 8

typedef struct {
    POBJECT_TYPE Type;
    unsigned Refs, Handles;
    KEVENT Dispatcher;
} OBJECT;

typedef struct {
    OBJECT *Object;
    ACCESS_MASK Access;
} HANDLE_SLOT;

typedef struct {
    ULONG_PTR Edi;
    ULONGLONG Generation;
    HANDLE Handle;
    OBJECT *Object;
    PKSTART_ROUTINE Thunk;
    PVOID Token;
    PKEVENT Gate, Done;
    unsigned Space, Ran, Signals;
    BOOLEAN Executable, Early, EarlyExit, Unbound, Nested, ExplicitExit, WrongBody;
#ifdef WK_W120_THREAD_ROUTE_0150
    BOOLEAN RouteExit;
#endif
} WORKER;

typedef struct {
    PVOID Address;
    PKEVENT Events[3];
    unsigned InitCount;
    BOOLEAN Freed;
} ALLOCATION;

typedef VOID (*HOOK)(void);

static WK_W120_THREADS threads;
static WK_W120_THREAD_NATIVE vector;
static OBJECT objects[LIMIT];
static WORKER workers[LIMIT];
static HANDLE_SLOT handles[2][LIMIT];
static ALLOCATION allocations[LIMIT];
static unsigned allocated, freed, created, closed, refCalls, ptrCalls, fastRefs, derefs;
static unsigned waits, multiWaits, terminates, gateWaits, currentQueries, nameSpace;
static BOOLEAN unknownNamespace;
static NTSTATUS createStatus, setupStatus, terminateStatus, lastExit;
static BOOLEAN failAlloc, failClose, inControl, gateWaiting;
static BOOLEAN failScheduling, drainQueued, preActivationCreate;
static BOOLEAN nativeSkipsAccessCheck, nativeOmitsGrantedAccess;
static unsigned drainRequests;
static _Atomic unsigned retentionReports;
static pthread_t earlyThread;
static BOOLEAN earlyStarted;
static pthread_mutex_t registryLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t gateLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gateChanged = PTHREAD_COND_INITIALIZER;
static _Thread_local unsigned lockDepth;
static _Thread_local WORKER *current;
static _Thread_local jmp_buf *nativeExit;
static _Thread_local PKEVENT parkedEvent;
static _Thread_local jmp_buf *parkedExit;
static HOOK beforeReference, duringReference, duringClose, duringWait, duringSignal;
static HOOK duringPointerReference, duringDereference, duringStartWait;
static LARGE_INTEGER pollTimeout, shortTimeout, absoluteTimeout;
static POBJECT_ATTRIBUTES createAttributes;
static PCLIENT_ID createClient;
static HANDLE createProcess;
static ULONG createAccess;
static BOOLEAN expectWait;
static KWAIT_REASON expectedReason;
static KPROCESSOR_MODE expectedMode;
static BOOLEAN expectedAlert;
static PLARGE_INTEGER expectedTimeout;
static PKWAIT_BLOCK expectedBlocks;
static PVOID *expectedVector;
static PVOID expectedTargets[3];
static ULONG expectedCount;
static WAIT_TYPE expectedType;
static NTSTATUS waitOverride;
#ifdef WK_W120_THREAD_ROUTE_0150
#define TEST_OWNER ((ULONG_PTR)0x540150)
static BOOLEAN ownedCreate, stripCreateAttributes;
static ULONG_PTR testOwner;
static NTSTATUS preflightStatus;
static unsigned preflightCalls;
static ACCESS_MASK lastReferenceAccess;
static char routeTrace[1024];
static size_t routeTraceUsed;
static ALLOCATION ownerAllocations[8 * LIMIT];
static unsigned ownersAllocated, ownerSignals, ownerAllocationAttempts, processCalls;
static HOOK duringRecordAllocate;
static PKEVENT drainingOwner;
#endif

static VOID unlocked(void)
{
    CHECK(!lockDepth && !inControl);
}

#ifdef WK_W120_THREAD_ROUTE_0150
void WkThreadTestTraceByte(unsigned char value)
{
    unlocked();
    CHECK(routeTraceUsed + 1 < sizeof(routeTrace));
    routeTrace[routeTraceUsed++] = (char)value;
    routeTrace[routeTraceUsed] = 0;
}
#endif

ULONG DbgPrint(PCSTR format, ...)
{
    unlocked();
    if (strstr(format, "retaining thread sidecar and anchor"))
        ++retentionReports;
    return 0;
}

static ULONG_PTR NTAPI lockRegistry(PVOID context)
{
    CHECK(context == &threads && !lockDepth);
    CHECK(!pthread_mutex_lock(&registryLock));
    lockDepth = 1;
    return 123;
}

static VOID NTAPI unlockRegistry(PVOID context, ULONG_PTR flags)
{
    CHECK(context == &threads && lockDepth == 1 && flags == 123);
    lockDepth = 0;
    CHECK(!pthread_mutex_unlock(&registryLock));
}

#ifdef WK_W120_THREAD_ROUTE_0150
static ALLOCATION *ownerAllocation(PVOID address)
{
    unsigned i;

    for (i = 0; i < ownersAllocated; ++i)
        if (ownerAllocations[i].Address == address)
            return &ownerAllocations[i];
    return NULL;
}
#endif

static ALLOCATION *allocationFor(PVOID address)
{
    unsigned i;
    for (i = 0; i < allocated; ++i)
        if (allocations[i].Address == address || (address &&
            (allocations[i].Events[1] == address || allocations[i].Events[2] == address)))
            return &allocations[i];
#ifdef WK_W120_THREAD_ROUTE_0150
    return ownerAllocation(address);
#else
    return NULL;
#endif
}

static VOID once(HOOK *slot);

static PVOID NTAPI allocate(PVOID context, SIZE_T size)
{
    ALLOCATION *allocation;
    unlocked();
    CHECK(context == &threads && allocated < LIMIT);
#ifdef WK_W120_THREAD_ROUTE_0150
    if (size < 2 * sizeof(KEVENT)) ++ownerAllocationAttempts;
#endif
    if (failAlloc)
        return NULL;
#ifdef WK_W120_THREAD_ROUTE_0150
    /* An owner allocation contains one event. A sidecar starts with three. */
    if (size < 2 * sizeof(KEVENT)) {
        CHECK(ownersAllocated < sizeof(ownerAllocations) / sizeof(ownerAllocations[0]));
        allocation = &ownerAllocations[ownersAllocated++];
    } else {
        once(&duringRecordAllocate);
        allocation = &allocations[allocated++];
    }
#else
    allocation = &allocations[allocated++];
#endif
    allocation->Address = malloc(size);
    CHECK(allocation->Address);
    memset(allocation->Address, 0xcc, size);
    return allocation->Address;
}

static VOID NTAPI release(PVOID context, PVOID pointer)
{
    ALLOCATION *allocation = allocationFor(pointer);
    unlocked();
    CHECK(context == &threads && allocation && !allocation->Freed);
    allocation->Freed = TRUE;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (ownerAllocation(pointer))
        return;
#endif
    ++freed;
}

static VOID NTAPI initializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN set)
{
    ALLOCATION *allocation;
    unlocked();
    CHECK(type == NotificationEvent && !set);
#ifdef WK_W120_THREAD_ROUTE_0150
    allocation = ownerAllocation(event);
    if (allocation) {
        CHECK(!allocation->InitCount++ && !allocation->Freed);
        event->Header.Type = type;
        event->Header.SignalState = 0;
        return;
    }
#endif
    CHECK(allocated);
    if (parkedExit) {
        CHECK(!parkedEvent && !allocationFor(event));
        parkedEvent = event;
        event->Header.Type = type;
        event->Header.SignalState = 0;
        return;
    }
    allocation = &allocations[allocated - 1];
    CHECK(allocation->InitCount < (threads.Candidate ? 3u : 2u) && !allocation->Freed);
    if (!allocation->InitCount)
        CHECK((PVOID)event == allocation->Address);
    allocation->Events[allocation->InitCount++] = event;
    event->Header.Type = NotificationEvent;
    event->Header.SignalState = 0;
}

static BOOLEAN control(WORKER *worker, ULONG message)
{
    BOOLEAN matched;
    unsigned queries = currentQueries;
    CHECK(!inControl);
    inControl = TRUE;
    matched = WkThreadControl(&threads, message, worker->Edi, worker->Generation);
    inControl = FALSE;
    CHECK(currentQueries == queries);
    return matched;
}

static VOID stop(WORKER *worker)
{
    worker->Executable = FALSE;
    CHECK(control(worker, WK_THREAD_NOT_EXECUTABLE));
}

static VOID destroy(WORKER *worker)
{
    CHECK(control(worker, WK_THREAD_DESTROY));
}

static VOID once(HOOK *slot)
{
    HOOK hook = *slot;
    *slot = NULL;
    if (hook)
        hook();
}

static LONG NTAPI setEvent(PRKEVENT event, KPRIORITY priority, BOOLEAN wait)
{
    ALLOCATION *allocation = allocationFor(event);
    unsigned i;
    unlocked();
    CHECK(allocation && !allocation->Freed && priority == IO_NO_INCREMENT && !wait);
    CHECK(!pthread_mutex_lock(&gateLock));
    CHECK(event->Header.SignalState == 0);
#ifdef WK_W120_THREAD_ROUTE_0150
    if (ownedCreate && event == allocation->Events[1]) {
        WORKER *worker = &workers[created - 1];

        CHECK(preflightCalls == 1 && !worker->Ran);
        if (!NT_SUCCESS(preflightStatus)) {
            CHECK(closed == 1 && worker->Object->Handles == failClose);
            CHECK(!worker->Object->Refs);
            worker->Executable = FALSE;
        } else {
            CHECK(!closed && worker->Object->Refs == 1);
        }
    }
#endif
    event->Header.SignalState = 1;
    CHECK(!pthread_cond_broadcast(&gateChanged));
    CHECK(!pthread_mutex_unlock(&gateLock));
#ifdef WK_W120_THREAD_ROUTE_0150
    if (ownerAllocation(event)) {
        CHECK(allocation->InitCount == 1);
        ++ownerSignals;
    }
#endif
    if (event == allocation->Events[0]) {
        for (i = 0; i < LIMIT && workers[i].Done != event; ++i)
            ;
        CHECK(i < LIMIT);
        if (threads.Candidate && &workers[i] == current &&
            current->ExplicitExit && current->Ran) {
            CHECK(current->Executable);
            CHECK(!WkThreadBindStart(current->Token, current->Edi, current->Object));
            current->Executable = FALSE;
        }
        CHECK(!workers[i].Executable && workers[i].Signals++ == 0);
        once(&duringSignal);
        CHECK(!allocation->Freed);
    }
    return 0;
}

static ULONG_PTR NTAPI currentThread(PVOID context, PVOID *body)
{
    unlocked();
    CHECK(context == &threads);
    ++currentQueries;
    *body = current ? current->Object : NULL;
    return current ? current->Edi : 0;
}

static PVOID NTAPI handleNamespace(PVOID context, HANDLE handle)
{
    unlocked();
    CHECK(context == &threads);
    (void)handle;
    return unknownNamespace ? NULL : &handles[nameSpace];
}

static HANDLE_SLOT *slot(HANDLE handle)
{
    return (ULONG_PTR)handle < LIMIT && handle ?
        &handles[nameSpace][(ULONG_PTR)handle] : NULL;
}

static VOID NTAPI workerStart(PVOID context)
{
    WORKER *worker = context;
    PVOID body;
    unlocked();
    CHECK(worker == current && worker->Executable &&
        worker->Gate->Header.SignalState && worker->Ran++ == 0);
    CHECK(currentThread(&threads, &body) == worker->Edi && body == worker->Object);
#ifdef WK_W120_THREAD_ROUTE_0150
    if (ownedCreate) {
        CHECK(WkThreadTestOwner(worker->Token) == testOwner);
        CHECK(worker->Object->Refs == 1 && preflightCalls == 1 && derefs == 1);
    }
#endif
#ifdef WK_W120_THREAD_ROUTE_0150
    if (worker->RouteExit) {
        WkW120Thread_PsTerminateSystemThread(STATUS_SUCCESS);
        CHECK(0);
    }
#endif
    if (worker->ExplicitExit) {
        CHECK(WkThreadTerminate(&threads, DENIED) == terminateStatus);
        CHECK(!threads.Candidate && !worker->Signals);
    }
    if (threads.Candidate)
        worker->Executable = FALSE;
}

static VOID *runWorker(void *context)
{
    WORKER *worker = context;
    WORKER *previous = current;
    current = worker;
    worker->Thunk(worker->Token);
    current = previous;
    return NULL;
}

static NTSTATUS createWorker(WORKER *worker, PHANDLE handle)
{
    return WkThreadCreate(&threads, handle, createAccess, createAttributes,
        createProcess, createClient, workerStart, worker);
}

static NTSTATUS NTAPI nativeCreate(PHANDLE handle, ULONG access,
    POBJECT_ATTRIBUTES attributes, HANDLE process, PCLIENT_ID client,
    PKSTART_ROUTINE thunk, PVOID token)
{
    WORKER *worker = &workers[created++];
    HANDLE_SLOT *entry = slot(worker->Handle);
    ALLOCATION *allocation = allocationFor(token);
    HANDLE nested = SENTINEL;
    unlocked();
    if (preActivationCreate) {
        CHECK(access == ALL_ACCESS);
        CHECK(!allocation && thunk == workerStart && token == worker);
        return createStatus;
    }
    CHECK(allocation && !allocation->Freed && allocation->InitCount == (threads.Candidate ? 3u : 2u));
    if (createAccess == VENDOR_ACCESS && access != ALL_ACCESS)
        return (NTSTATUS)0xc00000f0UL;
    CHECK(access == (createAccess == VENDOR_ACCESS ? ALL_ACCESS : createAccess) &&
        process == createProcess && client == createClient);
#ifdef WK_W120_THREAD_ROUTE_0150
    CHECK(attributes == (stripCreateAttributes ? NULL : createAttributes));
    CHECK(WkThreadTestOwner(token) == (ownedCreate ? testOwner : 0));
#else
    CHECK(attributes == createAttributes);
#endif
    if (!NT_SUCCESS(createStatus))
        return createStatus;
    CHECK(entry && !entry->Object && worker->Object);
    entry->Object = worker->Object;
    entry->Access = access;
    ++worker->Object->Handles;
    worker->Space = nameSpace;
    worker->Thunk = thunk;
    worker->Token = token;
    worker->Gate = allocation->Events[1];
    worker->Done = allocation->Events[0];
    worker->Executable = TRUE;
    if (!worker->Unbound) {
        PVOID body = worker->WrongBody ? &objects[7] : worker->Object;
        worker->Generation = WkThreadBindStart(token, worker->Edi, body);
        CHECK(worker->Generation);
    }
    if (worker->Nested) {
        CHECK(createWorker(worker + 1, &nested) == CREATE_OK);
        CHECK(nested == worker[1].Handle && worker->Generation != worker[1].Generation);
    }
    if (worker->EarlyExit) {
        stop(worker);
        destroy(worker);
        CHECK(WkThreadDrain(&threads));
        CHECK(worker->Signals == 1 && !allocation->Freed && !worker->Ran);
    }
    if (worker->Early) {
        CHECK(!pthread_mutex_lock(&gateLock));
        CHECK(!pthread_create(&earlyThread, NULL, runWorker, worker));
        earlyStarted = TRUE;
        while (!gateWaiting)
            CHECK(!pthread_cond_wait(&gateChanged, &gateLock));
        CHECK(!worker->Ran && !worker->Gate->Header.SignalState);
        CHECK(!pthread_mutex_unlock(&gateLock));
    }
    *handle = worker->Handle;
    return createStatus;
}

static NTSTATUS NTAPI nativeTerminate(NTSTATUS status)
{
    unlocked();
    ++terminates;
    lastExit = status;
    if (current && current->Done) {
        BOOLEAN complete = threads.Candidate &&
            (!current->Executable || (current->ExplicitExit && current->Ran));
        CHECK(current->Signals == complete && current->Done->Header.SignalState == complete);
        CHECK(!complete || !current->Executable);
    }
    if (nativeExit) {
        current->Executable = FALSE;
        longjmp(*nativeExit, 1);
    }
    return terminateStatus;
}

static NTSTATUS NTAPI nativeReferenceHandle(HANDLE handle, ACCESS_MASK access,
    POBJECT_TYPE type, KPROCESSOR_MODE mode, PVOID *out,
    POBJECT_HANDLE_INFORMATION info)
{
    HANDLE_SLOT *entry;
    unlocked();
    once(&beforeReference);
    entry = slot(handle);
    ++refCalls;
#ifdef WK_W120_THREAD_ROUTE_0150
    lastReferenceAccess = access;
#endif
    if (!access && !type && mode == KernelMode && !info && !NT_SUCCESS(setupStatus))
        return setupStatus;
    if (!entry || !entry->Object)
        return STATUS_INVALID_HANDLE;
    if (type && type != entry->Object->Type)
        return STATUS_OBJECT_TYPE_MISMATCH;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (ownedCreate && (access || entry->Object->Refs)) {
        WORKER *worker = &workers[created - 1];
        ACCESS_MASK expected = WK_ROUTE0150_REF_TRANSLATE && createAccess == VENDOR_ACCESS ?
            ALL_ACCESS : createAccess;

        CHECK(access == expected);
        CHECK(handle == worker->Handle && !type && mode == KernelMode && !info);
        CHECK(preflightCalls++ == 0 && entry->Object->Refs == 1);
        CHECK(!worker->Gate->Header.SignalState && !worker->Ran);
        CHECK(WkW120Thread_KeWaitForSingleObject(entry->Object, Executive,
            KernelMode, FALSE, &pollTimeout) == STATUS_NOT_SUPPORTED);
        if (!NT_SUCCESS(preflightStatus))
            return preflightStatus;
    } else
#endif
    if (!nativeSkipsAccessCheck && (access & ~entry->Access))
        return DENIED;
    if (info && !nativeOmitsGrantedAccess) {
        info->GrantedAccess = entry->Access;
        info->HandleAttributes = mode == UserMode ? 2 : 1;
    }
    *out = entry->Object;
    ++entry->Object->Refs;
    once(&duringReference);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI nativeReferencePointer(PVOID pointer, ACCESS_MASK access,
    POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    OBJECT *object = pointer;
    unlocked();
    ++ptrCalls;
    if (type && type != object->Type)
        return STATUS_OBJECT_TYPE_MISMATCH;
    if (mode == UserMode && access != SYNCHRONIZE)
        return DENIED;
    ++object->Refs;
    once(&duringPointerReference);
    return STATUS_SUCCESS;
}

static VOID FASTCALL nativeReference(PVOID pointer)
{
    OBJECT *object = pointer;
    unlocked();
    CHECK(object && (object->Refs || object->Handles));
    ++object->Refs;
    ++fastRefs;
    once(&duringPointerReference);
}

static VOID FASTCALL nativeDereference(PVOID pointer)
{
    OBJECT *object = pointer;
    unlocked();
    CHECK(object->Refs);
    --object->Refs;
    ++derefs;
    once(&duringDereference);
}

static NTSTATUS NTAPI nativeClose(HANDLE handle)
{
    HANDLE_SLOT *entry = slot(handle);
    unlocked();
    ++closed;
    if (!entry || !entry->Object)
        return STATUS_INVALID_HANDLE;
    if (failClose)
        return DENIED;
    --entry->Object->Handles;
    entry->Object = NULL;
    once(&duringClose);
    return STATUS_SUCCESS;
}

static VOID waitInputs(KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alert, PLARGE_INTEGER timeout)
{
    if (expectWait)
        CHECK(reason == expectedReason && mode == expectedMode &&
            alert == expectedAlert && timeout == expectedTimeout);
}

static void rejectNativeThreadWait(PVOID target)
{
    unsigned i;
    /* Stock NTKERN never returns from this call. Fail the test immediately
     * if the wrapper ever sends even an unclassified thread to it. */
    for (i = 0; i < LIMIT; ++i)
        CHECK(objects[i].Type != THREAD_TYPE || target != &objects[i]);
}

static NTSTATUS NTAPI nativeWait(PVOID target, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alert, PLARGE_INTEGER timeout)
{
    PKEVENT event = target;
    ALLOCATION *allocation = allocationFor(event);
    unlocked();
    rejectNativeThreadWait(target);
    if (parkedEvent == event) {
        CHECK(parkedExit && event && !event->Header.SignalState &&
            reason == Executive && mode == KernelMode && !alert && !timeout);
        longjmp(*parkedExit, 1);
    }
    if (allocation && allocation->Events[2] == event) {
        CHECK(threads.Candidate && reason == Executive && mode == KernelMode &&
            !alert && timeout && timeout->QuadPart == -10000000L);
        once(&duringStartWait);
        CHECK(!pthread_mutex_lock(&gateLock));
        if (earlyStarted)
            while (!event->Header.SignalState)
                CHECK(!pthread_cond_wait(&gateChanged, &gateLock));
        CHECK(!pthread_mutex_unlock(&gateLock));
        return earlyStarted ? STATUS_SUCCESS : STATUS_TIMEOUT;
    }
    if (allocation && allocation->Events[1] == event) {
        CHECK(!allocation->Freed && reason == Executive && mode == KernelMode &&
            !alert && !timeout);
        CHECK(!pthread_mutex_lock(&gateLock));
        ++gateWaits;
        gateWaiting = TRUE;
        CHECK(!pthread_cond_broadcast(&gateChanged));
        while (!event->Header.SignalState)
            CHECK(!pthread_cond_wait(&gateChanged, &gateLock));
        CHECK(!pthread_mutex_unlock(&gateLock));
        CHECK(!allocation->Freed);
        return STATUS_SUCCESS;
    }
    ++waits;
    waitInputs(reason, mode, alert, timeout);
    CHECK(event && (allocation || event == &objects[6].Dispatcher));
    once(&duringWait);
    CHECK(!allocation || !allocation->Freed);
    if (waitOverride)
        return waitOverride;
    if (!event->Header.SignalState)
        return STATUS_TIMEOUT;
    if (event->Header.Type == SynchronizationEvent ||
        event->Header.Type == TEST_SEMAPHORE)
        --event->Header.SignalState;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI nativeWaitMultiple(ULONG count, PVOID *targets, WAIT_TYPE type,
    KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alert,
    PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    ULONG i;
    unlocked();
    ++multiWaits;
    waitInputs(reason, mode, alert, timeout);
    CHECK(count == expectedCount && targets != expectedVector &&
        type == expectedType && blocks == expectedBlocks);
    for (i = 0; i < count; ++i) {
        rejectNativeThreadWait(targets[i]);
        CHECK(targets[i] == expectedTargets[i]);
    }
    for (i = 0; i < count; ++i) {
        PKEVENT target = targets[i];
        if (target->Header.SignalState && type == WaitAny) {
            if (target->Header.Type == SynchronizationEvent ||
                target->Header.Type == TEST_SEMAPHORE)
                --target->Header.SignalState;
            return STATUS_WAIT_0 + (NTSTATUS)i;
        }
        if (!target->Header.SignalState && type == WaitAll)
            return STATUS_TIMEOUT;
    }
    if (type == WaitAny)
        return STATUS_TIMEOUT;
    for (i = 0; i < count; ++i) {
        PKEVENT target = targets[i];
        if (target->Header.Type == SynchronizationEvent ||
            target->Header.Type == TEST_SEMAPHORE)
            --target->Header.SignalState;
    }
    return STATUS_SUCCESS;
}

static BOOLEAN NTAPI isThread(PVOID context, PVOID pointer)
{
    unsigned i;
    unlocked();
    CHECK(context == &threads);
    for (i = 0; i < LIMIT; ++i)
        if (pointer == &objects[i])
            return objects[i].Type == THREAD_TYPE;
    return FALSE;
}

static PVOID NTAPI handleWaitTarget(PVOID context, PVOID body)
{
    unlocked();
    CHECK(context == &threads);
    /* The intentionally broad fake mapping can also recognize a known
     * foreign thread. The wrapper must exclude it before using the mapping. */
    if (body == &objects[7])
        return &objects[6].Dispatcher;
    return body == &objects[6] ? &objects[6].Dispatcher : NULL;
}

static VOID checkRetainedResources(unsigned expected)
{
    unsigned i, anchors = 0;
    CHECK(freed + expected == allocated && retentionReports == expected);
    for (i = 0; i < LIMIT; ++i) {
        CHECK(objects[i].Refs <= 1 && !objects[i].Handles);
        anchors += objects[i].Refs;
    }
    CHECK(anchors == expected);
}

/* Retire the model registry before freeing its retained allocations. */
static VOID finishRetained(unsigned expected)
{
    unsigned i;
    CHECK(WkThreadDrain(&threads));
    checkRetainedResources(expected);
    CHECK(threads.RetainedRecords == expected && (threads.Records != NULL) == (expected != 0));
    WkThreadInitialize(&threads, &vector, &threads);
    for (i = 0; i < allocated; ++i)
        free(allocations[i].Address);
}

static VOID finish(void)
{
    finishRetained(0);
}

static VOID reset(void)
{
    unsigned i;
    memset(objects, 0, sizeof(objects));
    memset(handles, 0, sizeof(handles));
    memset(workers, 0, sizeof(workers));
    memset(allocations, 0, sizeof(allocations));
    allocated = freed = created = closed = refCalls = ptrCalls = fastRefs = derefs = 0;
    waits = multiWaits = terminates = gateWaits = currentQueries = nameSpace = 0;
    unknownNamespace = FALSE;
    createStatus = CREATE_OK;
    setupStatus = STATUS_SUCCESS;
    terminateStatus = DENIED;
    lastExit = STATUS_PENDING;
    failAlloc = failClose = gateWaiting = earlyStarted = expectWait = FALSE;
    beforeReference = duringReference = duringClose = duringWait = duringSignal = NULL;
    duringPointerReference = duringDereference = duringStartWait = NULL;
    nativeSkipsAccessCheck = nativeOmitsGrantedAccess = FALSE;
    retentionReports = 0;
    createAttributes = NULL;
    createProcess = NULL;
    createClient = NULL;
    createAccess = ALL_ACCESS;
#ifdef WK_W120_THREAD_ROUTE_0150
    ownedCreate = stripCreateAttributes = FALSE;
    preflightStatus = STATUS_SUCCESS;
    preflightCalls = 0;
    lastReferenceAccess = 0;
    testOwner = TEST_OWNER;
    ownerSignals = 0;
    duringRecordAllocate = NULL;
    drainingOwner = NULL;
    routeTraceUsed = 0;
    routeTrace[0] = 0;
#endif
    waitOverride = 0;
    current = NULL;
    nativeExit = NULL;
    shortTimeout.QuadPart = -1000;
    absoluteTimeout.QuadPart = 1000;
    for (i = 0; i < LIMIT; ++i) {
        objects[i].Type = THREAD_TYPE;
        workers[i].Object = &objects[i];
        workers[i].Handle = (HANDLE)(ULONG_PTR)(i + 1);
        workers[i].Edi = 0x100 + i;
    }
    objects[6].Type = EVENT_OBJECT_TYPE;
    objects[6].Dispatcher.Header.Type = SynchronizationEvent;
    WkThreadInitialize(&threads, &vector, &threads);
}

static HANDLE start(WORKER *worker)
{
    HANDLE handle = SENTINEL;
    CHECK(createWorker(worker, &handle) == CREATE_OK);
    CHECK(handle == worker->Handle);
    return handle;
}

static VOID joinEarly(void)
{
    CHECK(earlyStarted && !pthread_join(earlyThread, NULL));
    earlyStarted = FALSE;
    CHECK(gateWaits == 1);
}

static VOID testUnknownNamespace(void)
{
    HANDLE handle = SENTINEL;
    PVOID body = NULL;

    reset();
    handle = start(&workers[0]);
    unknownNamespace = TRUE;
    CHECK(WkThreadClose(&threads, handle) == STATUS_NOT_SUPPORTED && !closed);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, NULL) == STATUS_NOT_SUPPORTED && !waits);
    CHECK(WkThreadReferenceHandle(&threads, handle, SYNCHRONIZE, NULL,
        KernelMode, &body, NULL) == STATUS_NOT_SUPPORTED);
    CHECK(!body && refCalls == 1);
    unknownNamespace = FALSE;
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    finish();

    reset();
    unknownNamespace = TRUE;
    handle = SENTINEL;
    CHECK(createWorker(&workers[0], &handle) == STATUS_NOT_SUPPORTED);
    CHECK(handle == SENTINEL && !refCalls && threads.OwnershipUncertain);
    runWorker(&workers[0]);
    CHECK(!workers[0].Ran && lastExit == STATUS_UNSUCCESSFUL);
    stop(&workers[0]);
    destroy(&workers[0]);
    /* An unrelated known-namespace close must still get its drain retry. */
    unknownNamespace = FALSE;
    setupStatus = DENIED;
    failClose = TRUE;
    handle = SENTINEL;
    CHECK(createWorker(&workers[1], &handle) == DENIED && handle == SENTINEL);
    stop(&workers[1]);
    destroy(&workers[1]);
    CHECK(!WkThreadDrain(&threads) && closed == 1);
    CHECK(freed == 1 && workers[0].Signals == 1 && objects[0].Handles == 1);
    failClose = FALSE;
    CHECK(WkThreadDrain(&threads) && closed == 2 && freed == 2);
    CHECK(!threads.Records && !objects[1].Handles && objects[0].Handles == 1);
    CHECK(WkThreadDrain(&threads) && closed == 2);
    /* Dispose of the harness's native handle outside the routed registry. */
    CHECK(nativeClose(TEST_HANDLE) == STATUS_SUCCESS);
    finish();
}

static VOID testCreate(void)
{
    OBJECT_ATTRIBUTES attributes;
    CLIENT_ID client;
    HANDLE handle = SENTINEL;
    reset();
    CHECK(WkThreadCreate(&threads, &handle, 0, NULL, NULL, NULL, NULL, NULL) ==
        STATUS_INVALID_PARAMETER && !allocated && !created);
    failAlloc = TRUE;
    CHECK(createWorker(&workers[0], &handle) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(handle == SENTINEL && !created && !allocated);
    failAlloc = FALSE;
    createStatus = DENIED;
    createAttributes = &attributes;
    createClient = &client;
    createProcess = SENTINEL;
    createAccess = 1;
    CHECK(createWorker(&workers[0], &handle) == DENIED);
    CHECK(handle == SENTINEL && created == 1 && freed == 1 && !refCalls);
    finish();

    reset();
    threads.Generation = ~(ULONGLONG)0;
    CHECK(createWorker(&workers[0], &handle) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(handle == SENTINEL && !created && freed == 1);
    finish();

    reset();
    workers[0].Early = TRUE;
    workers[0].Unbound = TRUE;
    /* An early thunk can correlate itself without the pre-start bridge.
     * This fake exit callback still needs a generation; save it when we
     * use explicit early correlation in the following fixtures. */
    handle = start(&workers[0]);
    joinEarly();
    CHECK(workers[0].Ran == 1 && terminates == 1 && lastExit == STATUS_SUCCESS);
    CHECK(!workers[0].Signals);
    workers[0].Generation = threads.Generation;
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    finish();

    reset();
    workers[0].Early = TRUE;
    setupStatus = DENIED;
    handle = SENTINEL;
    CHECK(createWorker(&workers[0], &handle) == DENIED);
    joinEarly();
    CHECK(handle == SENTINEL && !workers[0].Ran && !closed &&
        terminates == 1 && lastExit == STATUS_UNSUCCESSFUL);
    stop(&workers[0]);
    destroy(&workers[0]);
    failClose = TRUE;
    CHECK(!WkThreadDrain(&threads) && closed == 1 && !freed);
    failClose = FALSE;
    nameSpace = 1;
    CHECK(!WkThreadDrain(&threads) && closed == 1);
    nameSpace = 0;
    finish();
    CHECK(closed == 2);

    reset();
    workers[0].EarlyExit = TRUE;
    setupStatus = DENIED;
    CHECK(createWorker(&workers[0], &handle) == DENIED);
    CHECK(handle == SENTINEL && closed == 1 && freed == 1);
    finish();

    reset();
    workers[0].WrongBody = workers[0].EarlyExit = TRUE;
    CHECK(createWorker(&workers[0], &handle) == STATUS_NOT_SUPPORTED);
    CHECK(handle == SENTINEL && closed == 1 && freed == 1 && !objects[0].Refs);
    finish();

    reset();
    workers[0].Unbound = TRUE;
    CHECK(createWorker(&workers[0], &handle) == STATUS_NOT_SUPPORTED);
    CHECK(handle == SENTINEL && threads.OwnershipUncertain);
    runWorker(&workers[0]);
    CHECK(!workers[0].Ran && lastExit == STATUS_UNSUCCESSFUL);
    workers[0].Generation = threads.Generation;
    stop(&workers[0]);
    destroy(&workers[0]);
    finish();

    reset();
    workers[0].Nested = workers[0].EarlyExit = workers[1].EarlyExit = TRUE;
    handle = start(&workers[0]);
    CHECK(workers[0].Signals == 1 && workers[1].Signals == 1 && !freed);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_SUCCESS);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    CHECK(WkThreadClose(&threads, workers[1].Handle) == STATUS_SUCCESS);
    finish();

    reset();
    handle = start(&workers[0]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS && !freed);
    runWorker(&workers[0]);
    CHECK(workers[0].Ran == 1 && !workers[0].Signals);
    stop(&workers[0]);
    destroy(&workers[0]);
    finish();
}

static VOID closeInSignal(void)
{
    CHECK(WkThreadClose(&threads, TEST_HANDLE) == STATUS_SUCCESS && !freed);
    CHECK(WkThreadDrain(&threads) && !freed);
}

static VOID testExit(void)
{
    unsigned savedWaits;
    HANDLE handle;
    jmp_buf stopFrame;
    reset();
    handle = start(&workers[0]);
    workers[0].ExplicitExit = TRUE;
    runWorker(&workers[0]);
    CHECK(terminates == 2 && lastExit == STATUS_SUCCESS && !workers[0].Signals);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_TIMEOUT);
    current = &workers[0];
    nativeExit = &stopFrame;
    if (!setjmp(stopFrame)) {
        (void)WkThreadTerminate(&threads, DENIED);
        CHECK(0);
    }
    nativeExit = NULL;
    CHECK(terminates == 3 && lastExit == DENIED && !workers[0].Signals);
    current = &workers[7];
    CHECK(!control(&workers[0], 0x1f));
    stop(&workers[0]);
    CHECK(control(&workers[0], WK_THREAD_NOT_EXECUTABLE));
    /* A failed scheduler request performs no drain. The claimed signal
     * must still be pending after Destroy and EDI reuse. */
    destroy(&workers[0]);
    CHECK(!control(&workers[0], WK_THREAD_DESTROY) && !workers[0].Signals);
    workers[1].Edi = workers[0].Edi;
    start(&workers[1]);
    CHECK(!control(&workers[0], WK_THREAD_NOT_EXECUTABLE));
    CHECK(!control(&workers[0], WK_THREAD_DESTROY));
    savedWaits = waits;
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_TIMEOUT);
    CHECK(waits == savedWaits + 1);
    CHECK(WkThreadDrain(&threads) && WkThreadDrain(&threads));
    CHECK(workers[0].Signals == 1 && !workers[1].Signals);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &shortTimeout) == STATUS_SUCCESS);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    CHECK(terminates == 3);
    stop(&workers[1]);
    CHECK(WkThreadDrain(&threads) && workers[1].Signals == 1);
    CHECK(control(&workers[1], WK_THREAD_NOT_EXECUTABLE));
    CHECK(WkThreadDrain(&threads) && workers[1].Signals == 1);
    destroy(&workers[1]);
    CHECK(WkThreadClose(&threads, workers[1].Handle) == STATUS_SUCCESS);
    finish();

    reset();
    start(&workers[0]);
    stop(&workers[0]);
    destroy(&workers[0]);
    duringSignal = closeInSignal;
    finish();

    reset();
    handle = start(&workers[0]);
    workers[0].Executable = FALSE;
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads) && !workers[0].Signals && threads.OwnershipUncertain);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    finish();
}

static VOID nestedWait(void)
{
    CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode,
        FALSE, &pollTimeout) == STATUS_SUCCESS);
    WkThreadDereference(&threads, &objects[0]);
    CHECK(!freed);
}

static VOID closeInReference(void)
{
    CHECK(WkThreadClose(&threads, TEST_HANDLE) == STATUS_SUCCESS && !freed);
}

static VOID reuseInClose(void)
{
    workers[1].Handle = TEST_HANDLE;
    CHECK(start(&workers[1]) == TEST_HANDLE);
}

static VOID reuseInReference(void)
{
    duringClose = reuseInClose;
    CHECK(WkThreadClose(&threads, TEST_HANDLE) == STATUS_SUCCESS);
    CHECK(!freed);
}

static VOID publishInPointerReference(void)
{
    HANDLE handle = start(&workers[0]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
}

static VOID testPointerReferencePublication(void)
{
    unsigned fast;
    for (fast = 0; fast < 2; ++fast) {
        reset();
        nativeReferencePointer(&objects[0], 0, NULL, KernelMode);
        duringPointerReference = publishInPointerReference;
        if (fast)
            WkThreadReference(&threads, &objects[0]);
        else
            CHECK(WkThreadReferencePointer(&threads, &objects[0], 0, NULL, KernelMode) ==
                STATUS_SUCCESS);
        nativeDereference(&objects[0]);
        CHECK(WkThreadDrain(&threads) && !freed);
        CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode, FALSE, &pollTimeout) ==
            STATUS_SUCCESS);
        WkThreadDereference(&threads, &objects[0]);
        CHECK(!threads.OwnershipUncertain && threads.RetainedRecords == 1);
        finishRetained(1);
    }
}

static VOID testOwnership(void)
{
    HANDLE handle;
    PVOID body, unknown;
    OBJECT_HANDLE_INFORMATION info;
    unsigned released, referenced;

    reset();
    handle = start(&workers[0]);
    CHECK(workers[0].Object->Refs == 1);
    CHECK(WkThreadReferenceHandle(&threads, SENTINEL, 0, NULL, KernelMode,
        &body, NULL) == STATUS_INVALID_HANDLE);
    CHECK(WkThreadReferenceHandle(&threads, handle, SYNCHRONIZE, EVENT_OBJECT_TYPE,
        KernelMode, &body, NULL) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(WkThreadReferenceHandle(&threads, handle, 0x80000000UL, NULL,
        UserMode, &body, NULL) == DENIED);
    failClose = TRUE;
    CHECK(WkThreadClose(&threads, handle) == DENIED);
    failClose = FALSE;
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    current = &workers[7];
    info.GrantedAccess = info.HandleAttributes = 0;
    duringReference = closeInReference;
    CHECK(WkThreadReferenceHandle(&threads, handle, SYNCHRONIZE, THREAD_TYPE,
        UserMode, &body, &info) == STATUS_SUCCESS);
    CHECK(body == workers[0].Object && info.GrantedAccess == ALL_ACCESS &&
        info.HandleAttributes == 2 && !freed);
    CHECK(WkThreadReferenceHandle(&threads, handle, 0, NULL, KernelMode,
        &unknown, NULL) == STATUS_INVALID_HANDLE);
    CHECK(WkThreadReferencePointer(&threads, body, 2, THREAD_TYPE, UserMode) == DENIED);
    CHECK(WkThreadReferencePointer(&threads, body, SYNCHRONIZE, EVENT_OBJECT_TYPE,
        UserMode) == STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(WkThreadReferencePointer(&threads, body, SYNCHRONIZE, THREAD_TYPE,
        UserMode) == STATUS_SUCCESS && ptrCalls == 3);
    referenced = fastRefs;
    WkThreadReference(&threads, body);
    CHECK(fastRefs == referenced + 1 && workers[0].Object->Refs == 4);
    released = derefs;
    WkThreadDereference(&threads, body);
    WkThreadDereference(&threads, body);
    CHECK(derefs == released + 2 && workers[0].Object->Refs == 2 && !freed);
    duringWait = nestedWait;
    CHECK(WkThreadWait(&threads, body, Executive, KernelMode, FALSE, NULL) ==
        STATUS_SUCCESS);
    CHECK(!freed && waits == 2 && threads.RetainedRecords == 1);
    finishRetained(1);

    reset();
    handle = start(&workers[0]);
    /* A native acquisition followed by a routed release stays balanced
     * without marking a record that never handed out a reference. */
    nativeReference(&objects[0]);
    WkThreadDereference(&threads, &objects[0]);
    CHECK(!threads.OwnershipUncertain && objects[0].Refs == 1);
    handles[0][2] = handles[0][1];
    ++objects[0].Handles;
    CHECK(WkThreadReferenceHandle(&threads, (HANDLE)2, SYNCHRONIZE, NULL,
        KernelMode, &body, NULL) == STATUS_NOT_SUPPORTED && objects[0].Refs == 1);
    CHECK(WkThreadClose(&threads, (HANDLE)2) == STATUS_SUCCESS);
    nameSpace = 1;
    workers[1].Handle = handle;
    CHECK(start(&workers[1]) == handle);
    CHECK(WkThreadReferenceHandle(&threads, handle, 0, NULL, KernelMode,
        &body, NULL) == STATUS_SUCCESS && body == &objects[1]);
    stop(&workers[1]);
    destroy(&workers[1]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    WkThreadDereference(&threads, body);
    nameSpace = 0;
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    CHECK(WkThreadDrain(&threads) && threads.RetainedRecords == 1 && freed == 1);
    finishRetained(1);

    reset();
    handle = start(&workers[0]);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    duringReference = reuseInReference;
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_SUCCESS);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_TIMEOUT);
    CHECK(freed == 1 && !objects[0].Refs && !objects[0].Handles);

    stop(&workers[1]);
    destroy(&workers[1]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    workers[2].Object = &objects[0];
    workers[2].Edi = workers[0].Edi;
    workers[2].Handle = handle;
    start(&workers[2]);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_TIMEOUT);
    stop(&workers[2]);
    destroy(&workers[2]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    finish();

    reset();
    handle = start(&workers[0]);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    duringReference = reuseInReference;
    CHECK(WkThreadReferenceHandle(&threads, handle, 0, NULL, KernelMode,
        &body, NULL) == STATUS_SUCCESS && body == &objects[0]);
    CHECK(!freed && threads.RetainedRecords == 1 && objects[0].Refs == 2);
    WkThreadDereference(&threads, body);
    stop(&workers[1]);
    destroy(&workers[1]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    finishRetained(1);

    reset();
    handle = start(&workers[0]);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    beforeReference = reuseInReference;
    CHECK(WkThreadReferenceHandle(&threads, handle, 0, NULL, KernelMode,
        &body, NULL) == STATUS_NOT_SUPPORTED);
    CHECK(freed == 1 && objects[1].Refs == 1);
    stop(&workers[1]);
    destroy(&workers[1]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    finish();
}

static VOID checkRetirementPin(void)
{
    CHECK(!freed && objects[0].Refs == 1);
    CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode, FALSE,
        &pollTimeout) == STATUS_SUCCESS);
}

static VOID retireDuringAliasLookup(void)
{
    CHECK(WkThreadClose(&threads, TEST_HANDLE) == STATUS_SUCCESS);
    CHECK(WkThreadClose(&threads, (HANDLE)2) == STATUS_SUCCESS);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
}

static VOID abortDuringPointerLookup(void)
{
    HANDLE handle = SENTINEL;
    setupStatus = DENIED;
    workers[0].EarlyExit = TRUE;
    CHECK(createWorker(&workers[0], &handle) == DENIED);
    CHECK(handle == SENTINEL && closed == 1 && !freed);
    CHECK(WkThreadDrain(&threads) && !freed);
}

static VOID finishAliasDuringPointerLookup(void)
{
    PVOID body = NULL;
    duringReference = retireDuringAliasLookup;
    CHECK(WkThreadReferenceHandle(&threads, (HANDLE)2, SYNCHRONIZE,
        THREAD_TYPE, KernelMode, &body, NULL) == STATUS_NOT_SUPPORTED);
    CHECK(!body && !freed && !threads.UnmatchedHandleAcquires);
    CHECK(threads.DeferredReclaim && objects[0].Refs == 2);
}

static VOID testDeferredPointerReclaim(void)
{
    reset();
    duringPointerReference = abortDuringPointerLookup;
    CHECK(WkThreadReferencePointer(&threads, &objects[0], SYNCHRONIZE,
        THREAD_TYPE, KernelMode) == STATUS_SUCCESS);
    CHECK(freed == 1 && !threads.Records && !threads.DeferredReclaim);
    CHECK(!threads.RetainedRecords);
    WkThreadDereference(&threads, &objects[0]);
    finish();

    reset();
    start(&workers[0]);
    handles[0][2] = handles[0][1];
    ++objects[0].Handles;
    duringPointerReference = finishAliasDuringPointerLookup;
    WkThreadReference(&threads, &objects[0]);
    CHECK(!freed && !threads.DeferredReclaim && threads.RetainedRecords == 1);
    CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode, FALSE,
        &pollTimeout) == STATUS_SUCCESS);
    WkThreadDereference(&threads, &objects[0]);
    finishRetained(1);
}

static VOID referenceBeforePublish(void)
{
    CHECK(WkThreadReferencePointer(&threads, &objects[0], SYNCHRONIZE,
        THREAD_TYPE, KernelMode) == STATUS_SUCCESS);
    CHECK(!retentionReports);
}

static VOID testMixedReferences(void)
{
    HANDLE handle;
    PVOID body;
    unsigned releaseNative;
    for (releaseNative = 0; releaseNative < 2; ++releaseNative) {
        reset();
        handle = start(&workers[0]);
        current = &workers[1];
        CHECK(WkThreadReferenceHandle(&threads, handle, SYNCHRONIZE, THREAD_TYPE,
            KernelMode, &body, NULL) == STATUS_SUCCESS && body == &objects[0]);
        if (releaseNative) {
            nativeDereference(body); /* R leaves through the native path. */
        } else {
            nativeReference(body); /* N has the same body as R. */
            WkThreadDereference(&threads, body); /* Release N first. */
        }
        CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
        stop(&workers[0]);
        destroy(&workers[0]);
        CHECK(WkThreadDrain(&threads) && !freed && workers[0].Signals == 1);
        CHECK(threads.RetainedRecords == 1 && retentionReports == 1);
        if (!releaseNative) {
            /* The new caller takes R as-is and makes a late routed wait. */
            current = &workers[2];
            CHECK(objects[0].Refs == 2);
            CHECK(WkThreadWait(&threads, body, Executive, KernelMode, FALSE,
                &pollTimeout) == STATUS_SUCCESS && waits == 1);
            WkThreadDereference(&threads, body);
        }
        CHECK(objects[0].Refs == 1);
        finishRetained(1);
    }

    reset();
    handle = start(&workers[0]);
    CHECK(WkThreadReferencePointer(&threads, &objects[0], SYNCHRONIZE,
        EVENT_OBJECT_TYPE, KernelMode) == STATUS_OBJECT_TYPE_MISMATCH);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    duringWait = closeInReference;
    duringDereference = checkRetirementPin;
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_SUCCESS);
    CHECK(freed == 1 && derefs == 2 && !objects[0].Refs);
    finish();

    reset();
    handle = start(&workers[0]);
    nativeReference(&objects[0]);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    duringWait = closeInReference;
    CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode, FALSE,
        &pollTimeout) == STATUS_SUCCESS);
    CHECK(freed == 1 && objects[0].Refs == 1);
    nativeDereference(&objects[0]);
    finish();

    reset();
    handle = start(&workers[0]);
    handles[0][2] = handles[0][1];
    ++objects[0].Handles;
    duringReference = retireDuringAliasLookup;
    body = NULL;
    CHECK(WkThreadReferenceHandle(&threads, (HANDLE)2, SYNCHRONIZE,
        THREAD_TYPE, KernelMode, &body, NULL) == STATUS_NOT_SUPPORTED);
    CHECK(!body && freed == 1 && derefs == 2);
    finish();

    reset();
    duringReference = referenceBeforePublish;
    handle = start(&workers[0]);
    CHECK(threads.RetainedRecords == 1 && retentionReports == 1);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    CHECK(WkThreadDrain(&threads));
    CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode, FALSE,
        &pollTimeout) == STATUS_SUCCESS);
    WkThreadDereference(&threads, &objects[0]);
    finishRetained(1);
}

static VOID testWaits(void)
{
    PVOID objectsToWait[3];
    KWAIT_BLOCK blocks[3];
    HANDLE handle;
    unsigned saved;
    reset();
    handle = start(&workers[0]);
    expectWait = TRUE;
    expectedReason = TEST_REASON;
    expectedMode = UserMode;
    expectedAlert = TRUE;
    expectedTimeout = &absoluteTimeout;
    waitOverride = STATUS_USER_APC;
    CHECK(WkThreadWait(&threads, &objects[0], TEST_REASON, UserMode, TRUE,
        expectedTimeout) == STATUS_USER_APC);
    waitOverride = 0;

    objectsToWait[0] = &objects[6].Dispatcher;
    objectsToWait[1] = &objects[0];
    objectsToWait[2] = &objects[7];
    expectedTargets[0] = objectsToWait[0];
    expectedTargets[1] = workers[0].Done;
    expectedBlocks = blocks;
    expectedVector = objectsToWait;
    expectedCount = 2;
    expectedType = WaitAll;
    expectedTimeout = &pollTimeout;
    objects[6].Dispatcher.Header.Type = TEST_SEMAPHORE;
    objects[6].Dispatcher.Header.SignalState = 2;
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, WaitAll, TEST_REASON,
        UserMode, TRUE, expectedTimeout, blocks) == STATUS_TIMEOUT);
    CHECK(objects[6].Dispatcher.Header.SignalState == 2 && waits == 1 && multiWaits == 1);
    CHECK(WkThreadWaitMultiple(&threads, 3, objectsToWait, WaitAll, TEST_REASON,
        UserMode, TRUE, expectedTimeout, blocks) == STATUS_NOT_SUPPORTED);
    CHECK(multiWaits == 1 && objectsToWait[1] == &objects[0]);
    CHECK(WkThreadWaitMultiple(&threads, MAXIMUM_WAIT_OBJECTS + 1, objectsToWait,
        WaitAll, TEST_REASON, UserMode, TRUE, expectedTimeout, blocks) ==
        STATUS_INVALID_PARAMETER);
    CHECK(WkThreadWait(&threads, &objects[7], Executive, KernelMode, FALSE,
        &pollTimeout) == STATUS_NOT_SUPPORTED);
    expectedType = WaitAny;
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, WaitAny, TEST_REASON,
        UserMode, TRUE, expectedTimeout, blocks) == STATUS_WAIT_0);
    CHECK(objects[6].Dispatcher.Header.SignalState == 1);
    objects[6].Dispatcher.Header.SignalState = 0;
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, WaitAny, TEST_REASON,
        UserMode, TRUE, expectedTimeout, blocks) == STATUS_WAIT_0 + 1);
    expectedType = WaitAll;
    objects[6].Dispatcher.Header.SignalState = 1;
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, WaitAll, TEST_REASON,
        UserMode, TRUE, expectedTimeout, blocks) == STATUS_SUCCESS);
    CHECK(!objects[6].Dispatcher.Header.SignalState &&
        objectsToWait[0] == &objects[6].Dispatcher && objectsToWait[1] == &objects[0]);

    expectedReason = Executive;
    expectedMode = KernelMode;
    expectedAlert = TRUE;
    expectedTimeout = &shortTimeout;
    saved = waits;
    objects[6].Dispatcher.Header.Type = SynchronizationEvent;
    handles[0][1].Access = 0;
    CHECK(WkThreadWaitHandle(&threads, handle, TRUE, expectedTimeout) == DENIED);
    CHECK(waits == saved && objects[0].Refs == 1);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS && freed == 1);
    handles[0][1].Object = &objects[6];
    handles[0][1].Access = SYNCHRONIZE;
    objects[6].Handles = 1;
    objects[6].Dispatcher.Header.SignalState = 1;
    CHECK(WkThreadWaitHandle(&threads, handle, TRUE, expectedTimeout) == STATUS_SUCCESS);
    CHECK(!objects[6].Refs && waits == saved + 1 &&
        !objects[6].Dispatcher.Header.SignalState);
    handles[0][2].Object = &objects[7];
    handles[0][2].Access = SYNCHRONIZE;
    objects[7].Handles = 1;
    CHECK(WkThreadWaitHandle(&threads, (HANDLE)2, TRUE, expectedTimeout) ==
        STATUS_NOT_SUPPORTED);
    CHECK(!objects[7].Refs && waits == saved + 1);
    CHECK(WkThreadClose(&threads, (HANDLE)2) == STATUS_SUCCESS);
    objects[6].Dispatcher.Header.SignalState = 1;
    CHECK(WkThreadWait(&threads, &objects[6].Dispatcher, Executive, KernelMode,
        TRUE, expectedTimeout) == STATUS_SUCCESS && !objects[6].Dispatcher.Header.SignalState);
    vector.HandleWaitTarget = NULL;
    CHECK(WkThreadWaitHandle(&threads, handle, TRUE, expectedTimeout) == STATUS_NOT_SUPPORTED);
    vector.HandleWaitTarget = handleWaitTarget;
    CHECK(!objects[6].Refs && waits == saved + 2);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS);
    finish();

    reset();
    handle = start(&workers[0]);
    stop(&workers[0]);
    destroy(&workers[0]);
    CHECK(WkThreadDrain(&threads));
    duringWait = closeInReference;
    waitOverride = STATUS_ALERTED;
    CHECK(WkThreadWaitHandle(&threads, handle, TRUE, &shortTimeout) == STATUS_ALERTED);
    CHECK(freed == 1 && !objects[0].Refs);
    finish();
}

static PKTHREAD NTAPI nativeCurrent(void)
{
    unlocked();
    ++currentQueries;
    return current ? (PKTHREAD)current->Object : NULL;
}

static unsigned long WK_CDECL vmmCurrent(void)
{
    unlocked();
    return current ? current->Edi : 0;
}

static BOOLEAN NTAPI requestDrain(PVOID context)
{
    CHECK(context == &threads && !lockDepth && inControl);
    ++drainRequests;
    if (failScheduling)
        return FALSE;
    drainQueued = TRUE;
    return TRUE;
}

static void publishControl(ULONG message, WORKER *worker)
{
    unsigned queries = currentQueries;
    inControl = TRUE;
    WkW120ThreadControl(message, worker->Edi);
    inControl = FALSE;
    CHECK(currentQueries == queries);
}

static void deliverPending(void)
{
    CHECK(drainQueued);
    drainQueued = FALSE;
    CHECK(WkW120ThreadDrain());
}

/* Call linked entries with explicit x86 stack slots and an independent
 * ECX operand. Restore ESP even if the callee returns with a wrong pop. */
static NTSTATUS callX86(void (*entry)(void), ULONG stackBytes, ULONG_PTR ecx,
    const ULONG_PTR args[8])
{
    NTSTATUS result;
    ULONG popped;
    __asm__ volatile (
        "mov %%esp, %%esi\n\t"
        "and $-16, %%esp\n\t"
        "sub $32, %%esp\n\t"
        "mov 0(%%edi), %%edx\n\tmov %%edx, 0(%%esp)\n\t"
        "mov 4(%%edi), %%edx\n\tmov %%edx, 4(%%esp)\n\t"
        "mov 8(%%edi), %%edx\n\tmov %%edx, 8(%%esp)\n\t"
        "mov 12(%%edi), %%edx\n\tmov %%edx, 12(%%esp)\n\t"
        "mov 16(%%edi), %%edx\n\tmov %%edx, 16(%%esp)\n\t"
        "mov 20(%%edi), %%edx\n\tmov %%edx, 20(%%esp)\n\t"
        "mov 24(%%edi), %%edx\n\tmov %%edx, 24(%%esp)\n\t"
        "mov 28(%%edi), %%edx\n\tmov %%edx, 28(%%esp)\n\t"
        "call *%%ebx\n\t"
        "mov %%esi, %%edx\n\t"
        "and $-16, %%edx\n\t"
        "sub $32, %%edx\n\t"
        "sub %%esp, %%edx\n\t"
        "neg %%edx\n\t"
        "mov %%esi, %%esp"
        : "=a"(result), "=d"(popped), "+c"(ecx)
        : "b"(entry), "D"(args)
        : "esi", "cc", "memory");
    CHECK(popped == stackBytes);
    return result;
}

#define CALL(name, bytes, ...) callX86((void (*)(void))WkW120Thread_##name, \
    bytes, 0, (const ULONG_PTR[8]){ __VA_ARGS__ })
#define CALL_FAST(name, body) callX86((void (*)(void))WkW120Thread_##name, \
    0, (ULONG_PTR)(body), (const ULONG_PTR[8]){ 0 })

#ifdef WK_W120_THREAD_CANDIDATE
static KIRQL candidateIrql;

static KIRQL NTAPI nativeIrql(VOID)
{
    return candidateIrql;
}

static PVOID NTAPI nativeProcess(VOID)
{
#ifdef WK_W120_THREAD_ROUTE_0150
    ++processCalls;
#endif
    return handleNamespace(&threads, NULL);
}
#endif

#ifdef WK_W120_THREAD_ROUTE_0150
static VOID scheduleLateStart(void);

static NTSTATUS createOwnedWorker(PHANDLE handle, WORKER *worker)
{
    return CALL(CreateOwned, 32, testOwner, (ULONG_PTR)handle, createAccess,
        (ULONG_PTR)createAttributes, (ULONG_PTR)createProcess, (ULONG_PTR)createClient,
        (ULONG_PTR)workerStart, (ULONG_PTR)worker);
}

static NTSTATUS createOwned(PHANDLE handle)
{
    return createOwnedWorker(handle, &workers[0]);
}

static VOID resetOwnedCreate(POBJECT_ATTRIBUTES attributes)
{
    reset();
    threads.Candidate = TRUE;
    ownedCreate = TRUE;
    createAccess = VENDOR_ACCESS;
    createAttributes = attributes;
    testOwner = (ULONG_PTR)CALL(NewOwner, 0, 0);
    CHECK(testOwner);
}

static VOID testOwnedCreate(void)
{
    const NTSTATUS nativeRefusal = (NTSTATUS)0xc00000f1UL;
    const NTSTATUS referenceRefusal = STATUS_ACCESS_DENIED;
    const OBJECT_ATTRIBUTES vendor = { sizeof(OBJECT_ATTRIBUTES), NULL, NULL,
        OBJ_KERNEL_HANDLE, NULL, NULL };
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING name = { 0 };
    CLIENT_ID client = { 0 };
    HANDLE handle;
    unsigned i;
    WORKER *worker = &workers[0];

    CHECK(!processCalls);
    for (i = 0; i < 2; ++i) {
        resetOwnedCreate(NULL);
        nameSpace = 1 - i;
        createStatus = nativeRefusal;
        handle = SENTINEL;
        CHECK(createOwned(&handle) == nativeRefusal && handle == SENTINEL);
        CHECK(processCalls == i + 1);
        CHECK((strstr(routeTrace, "create process mismatch") != NULL) == (i == 1));
        finish();
    }
    puts("wkw120thread_route_0150_test: process traced from first owned create passed");

    CHECK(sizeof(vendor) == 0x18 && OBJ_KERNEL_HANDLE == 0x200);
    for (i = 0; i < 9; ++i) {
        attributes = vendor;
        resetOwnedCreate(&attributes);
        switch (i) {
        case 0: --attributes.Length; break;
        case 1: attributes.Attributes = 0; break;
        case 2: attributes.Attributes |= OBJ_CASE_INSENSITIVE; break;
        case 3: attributes.RootDirectory = SENTINEL; break;
        case 4: attributes.ObjectName = &name; break;
        case 5: attributes.SecurityDescriptor = &name; break;
        case 6: attributes.SecurityQualityOfService = &name; break;
        case 7: createProcess = SENTINEL; break;
        case 8: createClient = &client; break;
        }
        handle = SENTINEL;
        createStatus = nativeRefusal;
        CHECK(createOwned(&handle) == nativeRefusal && handle == SENTINEL);
        CHECK(created == 1 && !refCalls && !preflightCalls && !worker->Ran);
        finish();
    }

    /* The diagnostic wrapper uses the original rules even in a route build. */
    attributes = vendor;
    resetOwnedCreate(&attributes);
    ownedCreate = FALSE;
    createStatus = nativeRefusal;
    CHECK(CALL(PsCreateSystemThread, 28, (ULONG_PTR)&handle, createAccess,
        (ULONG_PTR)&attributes, 0, 0, (ULONG_PTR)workerStart,
        (ULONG_PTR)worker) == nativeRefusal && handle == SENTINEL);
    CHECK(created == 1 && !refCalls);
    finish();

    resetOwnedCreate(&attributes);
    candidateIrql = DISPATCH_LEVEL;
    CHECK(createOwned(&handle) == STATUS_NOT_SUPPORTED && handle == SENTINEL);
    CHECK(!created && !allocated && !refCalls && strstr(routeTrace, "create irql="));
    candidateIrql = PASSIVE_LEVEL;
    finish();

    for (i = 0; i < 2; ++i) {
        resetOwnedCreate(&attributes);
        stripCreateAttributes = TRUE;
        worker->Early = i == 0;
        worker->Unbound = i != 0;
        if (worker->Unbound) {
            duringStartWait = scheduleLateStart;
            nameSpace = 1;
        }
        CHECK(createOwned(&handle) == CREATE_OK && handle == worker->Handle);
        joinEarly();
        CHECK(refCalls == 2 && preflightCalls == 1 && worker->Ran == 1);
        CHECK(worker->Signals == 1 && WkThreadTestOwner(worker->Token) == testOwner);
        CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS);
        CHECK(derefs == 2 && WkW120ThreadDrain());
        finish();
    }

    for (i = 0; i < 2; ++i) {
        resetOwnedCreate(&attributes);
        stripCreateAttributes = TRUE;
        worker->Early = i == 0;
        failClose = i != 0;
        preflightStatus = referenceRefusal;
        handle = SENTINEL;
        CHECK(createOwned(&handle) == referenceRefusal && handle == SENTINEL);
        if (worker->Early) {
            joinEarly();
        } else {
            CHECK(!worker->Signals && worker->Object->Handles == 1);
            CHECK(WkW120Thread_KeWaitForSingleObject(worker->Object, Executive,
                KernelMode, FALSE, &pollTimeout) == STATUS_NOT_SUPPORTED);
            failClose = FALSE;
            runWorker(worker);
        }
        CHECK(refCalls == 2 && preflightCalls == 1 && derefs == 1);
        CHECK(closed == i + 1 && !worker->Ran && worker->Signals == 1);
        CHECK(terminates == 1 && lastExit == STATUS_UNSUCCESSFUL);
        CHECK(WkW120ThreadDrain());
        finish();
    }

    for (i = 0; i < 2; ++i) {
        resetOwnedCreate(NULL);
        createAccess = i ? SYNCHRONIZE : 0;
        CHECK(createOwned(&handle) == CREATE_OK);
        CHECK(refCalls == 2 && preflightCalls == 1 && lastReferenceAccess == createAccess);
        runWorker(worker);
        CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS);
        finish();
    }

    reset();
    threads.Candidate = TRUE;
    puts("wkw120thread_route_0150_test: owned create, context, anchor and preflight passed");
}

static VOID testOwnedReferenceClose(void)
{
    OBJECT_ATTRIBUTES attributes = { sizeof(OBJECT_ATTRIBUTES), NULL, NULL,
        OBJ_KERNEL_HANDLE, NULL, NULL };
    const ACCESS_MASK selected = WK_ROUTE0150_REF_TRANSLATE ? ALL_ACCESS : VENDOR_ACCESS;
    WORKER *worker = &workers[0];
    HANDLE handle = SENTINEL;
    PVOID body = NULL, other = NULL;
    unsigned refs, releases;

    resetOwnedCreate(&attributes);
    stripCreateAttributes = TRUE;
    CHECK(createOwned(&handle) == CREATE_OK && handle == TEST_HANDLE);
    CHECK(refCalls == 2 && preflightCalls == 1 && derefs == 1);
    ownedCreate = FALSE;

    failClose = TRUE;
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == DENIED);
    failClose = FALSE;
    handles[0][1].Access = 0;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        0, KernelMode, (ULONG_PTR)&body, 0) == DENIED);
    CHECK(refCalls == 3 && lastReferenceAccess == selected && !body && derefs == 1);
    handles[0][1].Access = ALL_ACCESS;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        (ULONG_PTR)THREAD_TYPE, KernelMode, (ULONG_PTR)&body, 0) == DENIED);
    CHECK(lastReferenceAccess == VENDOR_ACCESS && !body);
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        0, UserMode, (ULONG_PTR)&body, 0) == DENIED);
    CHECK(lastReferenceAccess == VENDOR_ACCESS && !body);

    nativeSkipsAccessCheck = TRUE;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS + 1,
        0, KernelMode, (ULONG_PTR)&body, 0) == STATUS_SUCCESS);
    CHECK(lastReferenceAccess == VENDOR_ACCESS + 1 && body == worker->Object);
    CALL_FAST(ObfDereferenceObject, body);
    refs = refCalls;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        0, KernelMode, (ULONG_PTR)&body, 0) == STATUS_SUCCESS);
    CHECK(refCalls == refs + 1 && lastReferenceAccess == selected &&
        body == worker->Object && worker->Object->Refs == 2);

    /* The same number in another namespace names an unrelated object. */
    nameSpace = 1;
    handles[1][1].Object = &objects[6];
    objects[6].Handles = 1;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        0, KernelMode, (ULONG_PTR)&other, 0) == STATUS_SUCCESS);
    CHECK(lastReferenceAccess == VENDOR_ACCESS && other == &objects[6]);
    CALL_FAST(ObfDereferenceObject, other);
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS && !objects[6].Handles);
    CHECK(worker->Object->Handles == 1);
    nameSpace = 0;
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS);
    CHECK(!worker->Object->Handles && worker->Object->Refs == 2);

    /* Reuse in the original namespace must not inherit the old association. */
    handles[0][1].Object = &objects[6];
    objects[6].Handles = 1;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        0, KernelMode, (ULONG_PTR)&other, 0) == STATUS_SUCCESS);
    CHECK(lastReferenceAccess == VENDOR_ACCESS && other == &objects[6]);
    CALL_FAST(ObfDereferenceObject, other);
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS && !objects[6].Handles);

    CHECK(WkW120Thread_KeWaitForSingleObject(body, Executive, KernelMode, FALSE,
        &pollTimeout) == STATUS_TIMEOUT);
    runWorker(worker);
    CHECK(WkW120Thread_KeWaitForSingleObject(body, Executive, KernelMode, FALSE,
        &pollTimeout) == STATUS_SUCCESS);
    releases = derefs;
    CALL_FAST(ObfDereferenceObject, body);
    CHECK(derefs == releases + 1 && worker->Object->Refs == 1 && worker->Signals == 1);
    CHECK(WkW120ThreadDrain());
    checkRetainedResources(1);
}

static VOID reuseOwnedHandle(void)
{
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)TEST_HANDLE) == STATUS_SUCCESS && !freed);
    handles[0][1].Object = &objects[6];
    objects[6].Handles = 1;
}

static VOID testOwnedReferenceReuse(void)
{
    OBJECT_ATTRIBUTES attributes = { sizeof(OBJECT_ATTRIBUTES), NULL, NULL,
        OBJ_KERNEL_HANDLE, NULL, NULL };
    HANDLE handle = SENTINEL;
    PVOID body = NULL;

    resetOwnedCreate(&attributes);
    stripCreateAttributes = TRUE;
    CHECK(createOwned(&handle) == CREATE_OK);
    ownedCreate = FALSE;
    nativeSkipsAccessCheck = TRUE;
    runWorker(&workers[0]);
    beforeReference = reuseOwnedHandle;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        0, KernelMode, (ULONG_PTR)&body, 0) == STATUS_NOT_SUPPORTED);
    CHECK(!body && freed == 1 && derefs == 3 && !objects[6].Refs);
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS && !objects[6].Handles);
    finish();

    reset();
    threads.Candidate = TRUE;
}

static ULONG stopOwned(PKEVENT *event)
{
    return (ULONG)CALL(Stopping, 8, testOwner, (ULONG_PTR)event);
}

static VOID rejectStoppedCreate(void)
{
    HANDLE handle = SENTINEL;
    unsigned calls = created;

    CHECK(createOwned(&handle) == STATUS_NOT_SUPPORTED && handle == SENTINEL);
    CHECK(created == calls);
}

static VOID testOwnerTags(void)
{
    ULONG_PTR stopped, fresh;
    HANDLE handle;
    unsigned attempts;
    PKEVENT event = &objects[0].Dispatcher;

    resetOwnedCreate(NULL);
    CHECK(WkW120RouteThreadTableV1.NewOwner == (PVOID)WkW120Thread_NewOwner);
    stopped = testOwner;
    testOwner = TEST_OWNER;
    rejectStoppedCreate(); /* Only issued tags can create records. */
    testOwner = stopped;
    failAlloc = TRUE;
    CHECK(!CALL(NewOwner, 0, 0));
    attempts = ownerAllocationAttempts;
    CHECK(!stopOwned(&event) && !event && ownerAllocationAttempts == attempts);
    rejectStoppedCreate();

    failAlloc = FALSE;
    fresh = (ULONG_PTR)CALL(NewOwner, 0, 0);
    CHECK(fresh && fresh != stopped);
    testOwner = fresh;
    CHECK(!stopOwned(NULL));
    CHECK(createOwned(&handle) == CREATE_OK);
    runWorker(&workers[0]);
    CHECK(WkW120Thread_ZwClose(handle) == STATUS_SUCCESS);
    finish();

    reset();
    threads.Candidate = TRUE;
    puts("wkw120thread_route_0150_test: bind-time owner allocation, allocation-free stop and recovery passed");
}

static VOID stopBeforeInsertion(void)
{
    CHECK(!stopOwned(&drainingOwner) && !drainingOwner);
}

static VOID stopDuringSetup(void)
{
    CHECK(stopOwned(&drainingOwner) == 1 && drainingOwner &&
        !drainingOwner->Header.SignalState);
    rejectStoppedCreate();
}

static VOID checkCompletionOrdering(void)
{
    PKEVENT event = NULL;

    CHECK(drainingOwner && !drainingOwner->Header.SignalState);
    CHECK(stopOwned(&event) == 1 && event == drainingOwner);
}

static VOID runDuringJoin(void)
{
    WORKER *worker = &workers[0];
    jmp_buf exitFrame;

    CHECK(!worker->Done->Header.SignalState && worker->Executable);
    duringSignal = checkCompletionOrdering;
    if (worker->RouteExit) {
        parkedExit = &exitFrame;
        if (!setjmp(exitFrame)) {
            runWorker(worker);
            CHECK(0);
        }
        CHECK(parkedEvent && !parkedEvent->Header.SignalState);
        parkedExit = NULL;
        parkedEvent = NULL;
        current = NULL;
    } else {
        runWorker(worker);
    }
    CHECK(worker->Ran == 1 && worker->Signals == 1 && !worker->Executable);
    CHECK(ownerSignals == 1 && drainingOwner->Header.SignalState);
}

static VOID testOwnedRetirement(void)
{
    WORKER *worker = &workers[0];
    HANDLE handle;
    PKEVENT event;
    unsigned i;

    CHECK(WkW120RouteThreadTableV1.Size == sizeof(WkW120RouteThreadTableV1));
#define CHECK_ROUTE_SLOT(name) CHECK(WkW120RouteThreadTableV1.name == (PVOID)WkW120Thread_##name);
    WKW120_THREAD_NAMES(CHECK_ROUTE_SLOT)
#undef CHECK_ROUTE_SLOT
    CHECK(WkW120RouteThreadTableV1.CreateOwned == (PVOID)WkW120Thread_CreateOwned);

    for (i = 0; i < 2; ++i) {
        resetOwnedCreate(NULL);
        CHECK(createOwned(&handle) == CREATE_OK);
        ownedCreate = FALSE;
        worker->RouteExit = worker->ExplicitExit = i != 0;
        CHECK(stopOwned(&drainingOwner) == 1 && drainingOwner &&
            !drainingOwner->Header.SignalState);
        rejectStoppedCreate();
        duringWait = runDuringJoin;
        CHECK(WkW120Thread_KeWaitForSingleObject(worker->Object, Executive,
            KernelMode, FALSE, NULL) == STATUS_SUCCESS && !duringWait);
        CHECK(terminates == 1 && lastExit == STATUS_SUCCESS &&
            !stopOwned(&event) && !event);
        drainRequests = 0;
        publishControl(WK_THREAD_NOT_EXECUTABLE, worker);
        publishControl(WK_THREAD_DESTROY, worker);
        CHECK(!drainRequests && WkW120ThreadDrain() && ownerSignals == 1);
        CHECK(WkW120Thread_ZwClose(handle) == STATUS_SUCCESS);
        finish();
    }

    resetOwnedCreate(NULL);
    duringRecordAllocate = stopBeforeInsertion;
    rejectStoppedCreate();
    rejectStoppedCreate();
    CHECK(!ownerSignals && !terminates);
    finish();

    resetOwnedCreate(NULL);
    beforeReference = stopDuringSetup;
    preflightStatus = DENIED;
    failClose = TRUE;
    handle = SENTINEL;
    CHECK(createOwned(&handle) == DENIED && handle == SENTINEL);
    CHECK(ownerSignals == 1 && drainingOwner->Header.SignalState &&
        !stopOwned(&event) && !event && !worker->Ran && !worker->Signals);
    runWorker(worker);
    CHECK(!worker->Ran && worker->Signals == 1 && ownerSignals == 1 &&
        !WkW120ThreadDrain());
    failClose = FALSE;
    CHECK(WkW120ThreadDrain());
    finish();

    resetOwnedCreate(NULL);
    beforeReference = stopDuringSetup;
    CHECK(createOwned(&handle) == CREATE_OK);
    ownedCreate = FALSE;
    CHECK(stopOwned(&event) == 1 && event == drainingOwner && !ownerSignals);
    runWorker(worker);
    CHECK(worker->Ran == 1 && ownerSignals == 1 && !stopOwned(&event) && !event);
    CHECK(WkW120Thread_ZwClose(handle) == STATUS_SUCCESS);
    finish();

    resetOwnedCreate(NULL);
    CHECK(createOwned(&handle) == CREATE_OK);
    ownedCreate = FALSE;
    CHECK(stopOwned(&drainingOwner) == 1);
    /* The native thunk arrived with a different subject from the pre-bind. */
    ++worker->Edi;
    runWorker(worker);
    CHECK(!worker->Ran && !worker->Signals && ownerSignals == 1 &&
        drainingOwner->Header.SignalState && !stopOwned(&event) && !event);
    --worker->Edi;
    worker->Executable = FALSE;
    failScheduling = TRUE;
    drainRequests = 0;
    publishControl(WK_THREAD_NOT_EXECUTABLE, worker);
    CHECK(drainRequests == 1 && !drainQueued && !worker->Signals);
    failScheduling = FALSE;
    publishControl(WK_THREAD_DESTROY, worker);
    deliverPending();
    CHECK(worker->Signals == 1 && ownerSignals == 1 && WkW120ThreadDrain());
    CHECK(WkW120Thread_ZwClose(handle) == STATUS_SUCCESS);
    finish();

    resetOwnedCreate(NULL);
    CHECK(createOwned(&handle) == CREATE_OK);
    preflightCalls = 0;
    CHECK(createOwnedWorker(&handle, &workers[1]) == CREATE_OK);
    ownedCreate = FALSE;
    CHECK(stopOwned(&drainingOwner) == 2 && drainingOwner);
    runWorker(worker);
    CHECK(worker->Signals == 1 && !ownerSignals &&
        stopOwned(&event) == 1 && event == drainingOwner);
    testOwner = (ULONG_PTR)CALL(NewOwner, 0, 0);
    CHECK(testOwner);
    ownedCreate = TRUE;
    preflightCalls = 0;
    workers[2].Edi = worker->Edi;
    CHECK(createOwnedWorker(&handle, &workers[2]) == CREATE_OK);
    ownedCreate = FALSE;
    CHECK(stopOwned(&event) == 1 && event && event != drainingOwner);
    runWorker(&workers[1]);
    CHECK(ownerSignals == 1 && drainingOwner->Header.SignalState &&
        !event->Header.SignalState && !workers[2].Signals);
    runWorker(&workers[2]);
    CHECK(ownerSignals == 2 && event->Header.SignalState && workers[2].Signals == 1);
    for (i = 0; i < 3; ++i)
        CHECK(WkW120Thread_ZwClose(workers[i].Handle) == STATUS_SUCCESS);
    finish();

    resetOwnedCreate(NULL);
    failAlloc = TRUE;
    CHECK(!stopOwned(&event) && !event);
    failAlloc = FALSE;
    rejectStoppedCreate();
    finish();

    reset();
    threads.Candidate = TRUE;
    drainRequests = 0;
    puts("wkw120thread_route_0150_test: retirement and owner stopping passed");
}

static VOID testOwnedReferences(void)
{
    /* A published body retains its anchor until the provider goes away. */
    int status;
    pid_t child = fork();

    CHECK(child >= 0);
    if (!child) {
        testOwnedReferenceClose();
        _exit(0);
    }
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) &&
        WEXITSTATUS(status) == 0);
    testOwnedReferenceReuse();
    printf("wkw120thread_route_0150_test: reference and close passed (translate=%u)\n",
        (unsigned)WK_ROUTE0150_REF_TRANSLATE);
}
#endif

static void testPublished(void)
{
    WKW120_THREAD_BOOT boot = {
        nativeCreate, nativeTerminate, nativeReferenceHandle, nativeReferencePointer,
        nativeReference, nativeDereference, nativeClose, nativeWait,
        nativeWaitMultiple, (const VOID *)nativeWait, nativeCurrent,
        initializeEvent, setEvent,
#ifdef WK_W120_THREAD_CANDIDATE
        nativeProcess, nativeIrql,
#endif
    };
    WK_W120_THREAD_SERVICES services = {
        &threads, allocate, release, lockRegistry, unlockRegistry,
        handleNamespace, isThread, handleWaitTarget, requestDrain
    };
    WK_W120_THREAD_QUALIFIED_PLATFORM qualified = {
        { WK_W120_THREAD_QUALIFIED_ABI, WKW120_THREAD_SE, vmmCurrent },
        &services
    };
    const WKW120_THREAD_PLATFORM trace = {
        WKW120_THREAD_ABI, WKW120_THREAD_SE, vmmCurrent
    };
    HANDLE handle = SENTINEL;
    WORKER *worker = &workers[0];
    WORKER *other = &workers[1];
    PVOID body = NULL;
    PVOID waitObjects[2];
    KWAIT_BLOCK blocks[2];
    OBJECT_HANDLE_INFORMATION info;
#ifdef WK_W120_THREAD_CANDIDATE
    const NTSTATUS beforeCreate = STATUS_NOT_SUPPORTED;
    const NTSTATUS beforeHandleWait = STATUS_NOT_SUPPORTED;
    const NTSTATUS rawEventWait = STATUS_NOT_SUPPORTED;
#else
    const NTSTATUS beforeCreate = DENIED;
    const NTSTATUS beforeHandleWait = STATUS_INVALID_HANDLE;
    const NTSTATUS rawEventWait = STATUS_SUCCESS;
#endif

    reset();
    CHECK(!WkW120ThreadActivate() && !WkW120ThreadReady());
#ifdef WK_W120_THREAD_ROUTE_0150
    CHECK(!CALL(NewOwner, 0, 0));
#endif
    CHECK(!WkW120ThreadPrepare(&boot, &trace));
#ifdef WK_W120_THREAD_CANDIDATE
    CHECK(!WkW120ThreadPrepare(&boot, &qualified.Base));
    qualified.Base.Abi = WK_W120_THREAD_CANDIDATE_ABI;
    boot.CurrentProcess = NULL;
    CHECK(!WkW120ThreadPrepare(&boot, &qualified.Base));
    boot.CurrentProcess = nativeProcess;
    services.HandleNamespace = NULL;
    services.IsThread = NULL;
    services.HandleWaitTarget = NULL;
    threads.Candidate = TRUE;
#endif
    qualified.Base.Profile = 0;
    CHECK(!WkW120ThreadPrepare(&boot, &qualified.Base));
    qualified.Base.Profile = WKW120_THREAD_SE;
    boot.RawZwWait = NULL;
    CHECK(!WkW120ThreadPrepare(&boot, &qualified.Base));
    boot.RawZwWait = (const VOID *)nativeWait;
#ifndef WK_W120_THREAD_CANDIDATE
    services.HandleWaitTarget = NULL;
    CHECK(!WkW120ThreadPrepare(&boot, &qualified.Base));
    services.HandleWaitTarget = handleWaitTarget;
#endif
    CHECK(WkW120ThreadPrepare(&boot, &qualified.Base));
#ifdef WK_W120_THREAD_ROUTE_0150
    CHECK(!processCalls);
#endif
    CHECK(!WkW120ThreadReady());
#ifdef WK_W120_THREAD_ROUTE_0150
    CHECK(!CALL(NewOwner, 0, 0));
#endif
    CHECK(!WkW120ThreadPrepare(&boot, &qualified.Base));
    memset(&boot, 0, sizeof(boot));
    memset(&qualified, 0, sizeof(qualified));
    memset(&services, 0, sizeof(services));

    preActivationCreate = TRUE;
    createStatus = DENIED;
    CHECK(CALL(PsCreateSystemThread, 28, (ULONG_PTR)&handle, VENDOR_ACCESS,
        0, 0, 0, (ULONG_PTR)workerStart, (ULONG_PTR)worker) == beforeCreate);
#ifdef WK_W120_THREAD_CANDIDATE
    CHECK(!created);
#endif
    CHECK(!allocated && handle == SENTINEL);
    preActivationCreate = FALSE;
    created = 0;
    createStatus = CREATE_OK;
    CHECK(CALL(ZwWaitForSingleObject, 12, 0, TRUE, (ULONG_PTR)&pollTimeout) ==
        beforeHandleWait);
    CHECK(CALL(KeWaitForSingleObject, 20, (ULONG_PTR)&objects[7], Executive,
        KernelMode, FALSE, (ULONG_PTR)&pollTimeout) == STATUS_NOT_SUPPORTED);
    waitObjects[0] = &objects[7];
    CHECK(CALL(KeWaitForMultipleObjects, 32, 1, (ULONG_PTR)waitObjects,
        WaitAll, Executive, KernelMode, FALSE, (ULONG_PTR)&pollTimeout,
        0) == STATUS_NOT_SUPPORTED);
#ifdef WK_W120_THREAD_CANDIDATE
    candidateIrql = DISPATCH_LEVEL;
    CHECK(WkW120ThreadDrain());
#endif
    CHECK(WkW120ThreadActivate() && WkW120ThreadReady());
#ifdef WK_W120_THREAD_CANDIDATE
    CHECK(!WkW120ThreadDrain());
    candidateIrql = PASSIVE_LEVEL;
#endif

#ifdef WK_W120_THREAD_ROUTE_0150
    testOwnedCreate();
    testOwnedReferences();
    testOwnerTags();
    testOwnedRetirement();
#endif
    createAccess = VENDOR_ACCESS;
    CHECK(CALL(PsCreateSystemThread, 28, (ULONG_PTR)&handle, VENDOR_ACCESS,
        0, 0, 0, (ULONG_PTR)workerStart, (ULONG_PTR)worker) == CREATE_OK);
    createAccess = ALL_ACCESS;
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, SYNCHRONIZE,
        (ULONG_PTR)THREAD_TYPE, UserMode, (ULONG_PTR)&body,
        (ULONG_PTR)&info) == STATUS_SUCCESS);
    CHECK(body == worker->Object && info.HandleAttributes == 2 &&
        info.GrantedAccess == ALL_ACCESS);
    CHECK(CALL(ObReferenceObjectByHandle, 24, (ULONG_PTR)handle, VENDOR_ACCESS,
        0, KernelMode, (ULONG_PTR)&body, 0) == DENIED);
    CHECK(body == worker->Object);
    CHECK(CALL(ObReferenceObjectByPointer, 16, (ULONG_PTR)body, SYNCHRONIZE,
        (ULONG_PTR)THREAD_TYPE, UserMode) == STATUS_SUCCESS);
    CALL_FAST(ObfReferenceObject, body);
    CHECK(fastRefs == 1 && worker->Object->Refs == 4);
    CALL_FAST(ObfDereferenceObject, body);
    CHECK(derefs == 1 && worker->Object->Refs == 3);

    expectWait = TRUE;
    expectedReason = Executive;
    expectedMode = KernelMode;
    expectedAlert = TRUE;
    expectedTimeout = &shortTimeout;
#ifdef WK_W120_THREAD_CANDIDATE
    candidateIrql = DISPATCH_LEVEL;
    CHECK(CALL(ZwWaitForSingleObject, 12, (ULONG_PTR)handle, TRUE,
        (ULONG_PTR)expectedTimeout) == STATUS_NOT_SUPPORTED);
    CHECK(!waits);
    candidateIrql = PASSIVE_LEVEL;
#endif
    CHECK(CALL(ZwWaitForSingleObject, 12, (ULONG_PTR)handle, TRUE,
        (ULONG_PTR)expectedTimeout) == STATUS_TIMEOUT);
    CHECK(worker->Object->Refs == 3);
    current = worker;
#ifdef WK_W120_THREAD_CANDIDATE
    candidateIrql = DISPATCH_LEVEL;
#endif
    CHECK(CALL(PsTerminateSystemThread, 4, (ULONG_PTR)STATUS_ALERTED) == DENIED);
    CHECK(lastExit == STATUS_ALERTED && !worker->Signals);
#ifdef WK_W120_THREAD_CANDIDATE
    candidateIrql = PASSIVE_LEVEL;
#endif

    current = other;
    failScheduling = TRUE;
    publishControl(0x1f, worker);
    CHECK(!drainRequests);
    worker->Executable = FALSE;
    publishControl(WK_THREAD_NOT_EXECUTABLE, worker);
    CHECK(drainRequests == 1 && !drainQueued && !worker->Signals);
    /* The platform retry runs even if no further VMM messages arrive. */
    failScheduling = FALSE;
    CHECK(WkW120ThreadDrain());
    CHECK(worker->Signals == 1 && WkW120ThreadReady());
    publishControl(WK_THREAD_DESTROY, worker);
    CHECK(drainRequests == 2);
    deliverPending();
    CHECK(worker->Signals == 1 && WkW120ThreadReady());
    publishControl(WK_THREAD_NOT_EXECUTABLE, worker);
    CHECK(drainRequests == 2 && !drainQueued);
    current = NULL;

    CHECK(CALL(ZwWaitForSingleObject, 12, (ULONG_PTR)handle, TRUE,
        (ULONG_PTR)expectedTimeout) == STATUS_SUCCESS);
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS && !freed);
    expectedReason = TEST_REASON;
    expectedMode = UserMode;
    expectedTimeout = NULL;
    CHECK(CALL(KeWaitForSingleObject, 20, (ULONG_PTR)body, TEST_REASON,
        UserMode, TRUE, 0) == STATUS_SUCCESS);
    CHECK(CALL(KeWaitForSingleObject, 20, (ULONG_PTR)body, TEST_REASON,
        UserMode, TRUE, 0) == STATUS_SUCCESS);

    waitObjects[0] = &objects[6].Dispatcher;
    waitObjects[1] = body;
    objects[6].Dispatcher.Header.Type = TEST_SEMAPHORE;
    objects[6].Dispatcher.Header.SignalState = 2;
    expectedBlocks = blocks;
    expectedCount = 2;
    expectedVector = waitObjects;
    expectedTargets[0] = waitObjects[0];
    expectedTargets[1] = worker->Done;
    expectedType = WaitAll;
    expectedTimeout = &absoluteTimeout;
    CHECK(CALL(KeWaitForMultipleObjects, 32, 2, (ULONG_PTR)waitObjects,
        WaitAll, TEST_REASON, UserMode, TRUE, (ULONG_PTR)expectedTimeout,
        (ULONG_PTR)blocks) == rawEventWait);
#ifdef WK_W120_THREAD_CANDIDATE
    CHECK(objects[6].Dispatcher.Header.SignalState == 2 && !multiWaits);
#else
    CHECK(objects[6].Dispatcher.Header.SignalState == 1);
#endif
    CHECK(waitObjects[1] == body);
    CALL_FAST(ObfDereferenceObject, body);
    CALL_FAST(ObfDereferenceObject, body);
    CHECK(!freed && retentionReports == 1);

    /* A missing witness invalidates readiness. Already-bound lifetime
     * paths still retire references and the handle through the sidecar. */
    CHECK(CALL(PsCreateSystemThread, 28, (ULONG_PTR)&handle, ALL_ACCESS,
        0, 0, 0, (ULONG_PTR)workerStart, (ULONG_PTR)other) == CREATE_OK);
    other->Executable = FALSE;
    publishControl(WK_THREAD_DESTROY, other);
    CHECK(!WkW120ThreadReady());
    deliverPending();
    CHECK(!other->Signals);
    CHECK(CALL(ZwClose, 4, (ULONG_PTR)handle) == STATUS_SUCCESS && freed == 1);
    CHECK(WkW120ThreadDrain());
    /* The bound registry is resident until this process exits. */
    checkRetainedResources(1);
}

static VOID scheduleLateStart(void)
{
    CHECK(!pthread_create(&earlyThread, NULL, runWorker, &workers[0]));
    earlyStarted = TRUE;
}

static VOID bindDuringStartWait(void)
{
    WORKER *worker = &workers[0];

    CHECK(!worker->Generation && !worker->Ran);
    worker->Generation = WkThreadBindStart(worker->Token, worker->Edi, worker->Object);
    CHECK(worker->Generation);
    scheduleLateStart();
}

static VOID testCandidateReturn(HOOK startWait)
{
    WORKER *worker = &workers[0];
    HANDLE handle;

    reset();
    threads.Candidate = TRUE;
    worker->Unbound = TRUE;
    duringStartWait = startWait;
    handle = start(worker);
    joinEarly();
    CHECK(worker->Ran == 1 && worker->Signals == 1);
    CHECK(terminates == 1 && lastExit == STATUS_SUCCESS);
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_SUCCESS);
    CHECK(!WkThreadBindStart(worker->Token, worker->Edi, worker->Object));
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS && freed == 1);
    finish();
}

static VOID testCandidateExit(void)
{
    WORKER *worker = &workers[0];
    HANDLE handle;
    jmp_buf exitFrame;

    reset();
    threads.Candidate = TRUE;
    handle = start(worker);
    current = &workers[1];
    current->Edi = worker->Edi; /* A matching subject alone is insufficient. */
    CHECK(WkThreadTerminate(&threads, DENIED) == terminateStatus);
    CHECK(!worker->Signals);
    current = NULL;
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_TIMEOUT);
    worker->ExplicitExit = TRUE;
    nativeExit = &exitFrame;
    if (!setjmp(exitFrame)) {
        runWorker(worker);
        CHECK(0);
    }
    nativeExit = NULL;
    current = NULL;
    CHECK(worker->Ran == 1 && worker->Signals == 1);
    CHECK(terminates == 2 && lastExit == DENIED);
    CHECK(!control(worker, WK_THREAD_NOT_EXECUTABLE));
    CHECK(!control(worker, WK_THREAD_DESTROY));
    CHECK(WkThreadWaitHandle(&threads, handle, FALSE, &pollTimeout) == STATUS_SUCCESS);
    CHECK(WkThreadClose(&threads, handle) == STATUS_SUCCESS && freed == 1);
    finish();

    reset();
    threads.Candidate = TRUE;
    setupStatus = DENIED;
    handle = SENTINEL;
    CHECK(createWorker(worker, &handle) == DENIED && handle == SENTINEL);
    CHECK(!worker->Ran && !worker->Signals && !closed);
    worker->Executable = FALSE;
    runWorker(worker);
    CHECK(!worker->Ran && worker->Signals == 1);
    CHECK(terminates == 1 && lastExit == STATUS_UNSUCCESSFUL && closed == 1);
    CHECK(freed == 1);
    finish();

    reset();
    threads.Candidate = TRUE;
    start(worker);
    worker->ExplicitExit = TRUE;
    duringSignal = closeInSignal;
    parkedExit = &exitFrame;
    if (!setjmp(exitFrame)) {
        runWorker(worker);
        CHECK(0);
    }
    parkedExit = NULL;
    parkedEvent = NULL;
    current = NULL;
    CHECK(worker->Ran == 1 && worker->Signals == 1);
    CHECK(terminates == 1 && lastExit == DENIED && freed == 1);
    finish();
}

static VOID testCandidateWaits(void)
{
    HANDLE first, second;
    PVOID objectsToWait[2];
    KWAIT_BLOCK blocks[2];

    reset();
    threads.Candidate = TRUE;
    vector.IsThread = NULL;
    createAccess = VENDOR_ACCESS;
    first = start(&workers[0]);
    createAccess = ALL_ACCESS;
    second = start(&workers[1]);

    expectWait = TRUE;
    expectedReason = Executive;
    expectedMode = KernelMode;
    expectedAlert = TRUE;
    expectedTimeout = &shortTimeout;
    CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode, TRUE,
        expectedTimeout) == STATUS_TIMEOUT);
    CHECK(WkThreadWaitHandle(&threads, first, TRUE, expectedTimeout) == STATUS_TIMEOUT);
    nativeOmitsGrantedAccess = TRUE;
    CHECK(WkThreadWaitHandle(&threads, first, TRUE, expectedTimeout) == STATUS_ACCESS_DENIED);
    nativeOmitsGrantedAccess = FALSE;
    nativeSkipsAccessCheck = TRUE;
    handles[0][1].Access = 0;
    CHECK(WkThreadWaitHandle(&threads, first, TRUE, expectedTimeout) == STATUS_ACCESS_DENIED);
    handles[0][1].Access = ALL_ACCESS;
    nativeSkipsAccessCheck = FALSE;
    CHECK(objects[0].Refs == 1 && waits == 2);

    /* This foreign thread has a native handle but no provider identity.
     * The fake generic target mapper would accept it if invoked. */
    handles[0][3].Object = &objects[7];
    handles[0][3].Access = SYNCHRONIZE;
    objects[7].Handles = 1;
    CHECK(WkThreadWaitHandle(&threads, (HANDLE)3, TRUE, expectedTimeout) ==
        STATUS_NOT_SUPPORTED);
    CHECK(!objects[7].Refs && waits == 2);
    CHECK(WkThreadClose(&threads, (HANDLE)3) == STATUS_SUCCESS);
    CHECK(WkThreadWait(&threads, &objects[7], Executive, KernelMode, TRUE,
        expectedTimeout) == STATUS_NOT_SUPPORTED);
    CHECK(WkThreadWait(&threads, &objects[6].Dispatcher, Executive, KernelMode, TRUE,
        expectedTimeout) == STATUS_NOT_SUPPORTED);

    objectsToWait[0] = &objects[1];
    objectsToWait[1] = &objects[7];
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, WaitAll, Executive,
        KernelMode, TRUE, expectedTimeout, blocks) == STATUS_NOT_SUPPORTED);
    CHECK(!multiWaits);
    objectsToWait[1] = &objects[0];
    expectedTargets[0] = workers[1].Done;
    expectedTargets[1] = workers[0].Done;
    expectedVector = objectsToWait;
    expectedBlocks = blocks;
    expectedCount = 2;
    expectedType = WaitAll;
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, expectedType, Executive,
        KernelMode, TRUE, expectedTimeout, blocks) == STATUS_TIMEOUT);
    stop(&workers[0]);
    destroy(&workers[0]);
    /* The stop callback recorded the witness. Test a wait before the
     * deferred delivery has run. */
    CHECK(!workers[0].Signals);
    expectedType = WaitAny;
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, expectedType, Executive,
        KernelMode, TRUE, expectedTimeout, blocks) == STATUS_WAIT_0 + 1);
    CHECK(WkThreadWaitHandle(&threads, first, TRUE, expectedTimeout) == STATUS_SUCCESS);
    CHECK(WkThreadWait(&threads, &objects[0], Executive, KernelMode, TRUE,
        expectedTimeout) == STATUS_SUCCESS);
    CHECK(WkThreadDrain(&threads) && workers[0].Signals == 1);
    stop(&workers[1]);
    destroy(&workers[1]);
    CHECK(WkThreadDrain(&threads));
    expectedType = WaitAll;
    CHECK(WkThreadWaitMultiple(&threads, 2, objectsToWait, expectedType, Executive,
        KernelMode, TRUE, expectedTimeout, blocks) == STATUS_SUCCESS);
    CHECK(objectsToWait[0] == &objects[1] && objectsToWait[1] == &objects[0]);
    CHECK(WkThreadClose(&threads, first) == STATUS_SUCCESS);
    CHECK(WkThreadClose(&threads, second) == STATUS_SUCCESS);
    vector.IsThread = isThread;
    finish();
}

int main(void)
{
    const WK_W120_THREAD_NATIVE native = {
        nativeCreate, nativeTerminate, nativeReferenceHandle, nativeReferencePointer,
        nativeReference, nativeDereference, nativeClose, nativeWait,
        nativeWaitMultiple, initializeEvent, setEvent, allocate, release,
        lockRegistry, unlockRegistry, currentThread, handleNamespace,
        isThread, handleWaitTarget
    };
    vector = native;
    testCreate();
    testUnknownNamespace();
    testExit();
    testMixedReferences();
    testOwnership();
    testPointerReferencePublication();
    testDeferredPointerReclaim();
    testWaits();
    testCandidateReturn(scheduleLateStart);
    testCandidateReturn(bindDuringStartWait);
    testCandidateExit();
    testCandidateWaits();
    testPublished();
    puts("wkw120thread_test: lifecycle, delivery, references, waits and x86 ABI passed");
    return 0;
}
