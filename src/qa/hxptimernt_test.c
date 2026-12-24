/* Host test of the NT timer family and its native dispatch boundary.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define KDPC WK_UNUSED_KDPC
#define PKDPC WK_UNUSED_PKDPC
#define KTIMER WK_UNUSED_KTIMER
#define PKTIMER WK_UNUSED_PKTIMER
/* The shared header declares these over its own KDPC and KTIMER; this
 * test defines its own forms over the test types below. */
#define KeInitializeDpc WK_UNUSED_KeInitializeDpc
#define KeInitializeTimer WK_UNUSED_KeInitializeTimer
#define KeSetTimer WK_UNUSED_KeSetTimer
#include "wkw120_host/ntddk.h"
#undef KeSetTimer
#undef KeInitializeTimer
#undef KeInitializeDpc
#undef PKTIMER
#undef KTIMER
#undef PKDPC
#undef KDPC
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WH_TIMER_HOST_TEST
#define WK_S64C(v) INT64_C(v)
#define STATUS_INVALID_INFO_CLASS ((NTSTATUS)0xc0000003)
#define STATUS_INVALID_PARAMETER_MIX ((NTSTATUS)0xc0000030)
#define STATUS_OBJECT_NAME_INVALID ((NTSTATUS)0xc0000033)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xc0000035)
#define STATUS_OBJECT_NAME_EXISTS ((NTSTATUS)0x40000000)
#define STATUS_OBJECT_PATH_SYNTAX_BAD ((NTSTATUS)0xc000003b)
#define OBJ_INHERIT 2u
#define READ_CONTROL 0x20000u
#define STANDARD_RIGHTS_REQUIRED 0xf0000u
#define SYNCHRONIZE 0x100000u
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define GENERIC_EXECUTE 0x20000000u
#define GENERIC_ALL 0x10000000u
#define MAXIMUM_ALLOWED 0x02000000u
#define PROCESS_DUP_HANDLE 0x40u
#define DUPLICATE_CLOSE_SOURCE 1u
#define DUPLICATE_SAME_ACCESS 2u
#define DUPLICATE_SAME_ATTRIBUTES 4u
#define MAXIMUM_WAIT_OBJECTS 64

typedef struct { ULONG HandleAttributes; ACCESS_MASK GrantedAccess; }
    OBJECT_HANDLE_INFORMATION, *POBJECT_HANDLE_INFORMATION;
typedef struct TEST_DPC KDPC, *PKDPC;
typedef VOID (*DEFERRED)(PKDPC, PVOID, PVOID, PVOID);
struct TEST_DPC { DEFERRED Routine; PVOID Context; BOOLEAN Queued; };
typedef struct { PKDPC Dpc; LARGE_INTEGER Due; BOOLEAN Active; } KTIMER, *PKTIMER;
typedef struct TEST_APC KAPC, *PKAPC;
typedef VOID (*TEST_NORMAL)(PVOID, ULONG, LONG);
typedef VOID (*TEST_KERNEL)(PKAPC, TEST_NORMAL *, PVOID *, PVOID *, PVOID *);
struct TEST_APC {
    TEST_KERNEL Kernel;
    VOID (*Rundown)(PKAPC);
    TEST_NORMAL Normal;
    PVOID Context, Thread, Low, High;
};
typedef NTSTATUS (NTAPI *WH_CLOSE_HANDLE)(HANDLE);
typedef NTSTATUS (NTAPI *WH_WAIT_HANDLE)(HANDLE, BOOLEAN, PLARGE_INTEGER);
typedef struct { ULONG Work; } WH_DRIVER;
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
typedef struct { KEVENT Signal; LONG References; } NATIVE;

static NATIVE process1, process2, thread1, rootObject, nativeEvent;
static PVOID waitingMutex;
static int mutexHeld;
static NATIVE *process = &process1;
static NATIVE *thread = &thread1;
static POBJECT_TYPE processObjectType = (PVOID)5;
static POBJECT_TYPE threadObjectType = (PVOID)6;
static POBJECT_TYPE eventObjectType = (PVOID)7;
static ULONG tick = 10, allocs, failAfter, callbacks, nativeCalls, nativeInitCalls;
static BOOLEAN allowApc = TRUE, nativeManyAvailable = TRUE, nativeOneAvailable = TRUE, hasTick = TRUE;
static BOOLEAN allowPointer = TRUE, hasTimerEx = TRUE, hasEventType = TRUE;
static KSPIN_LOCK timerLock;
static BOOLEAN legacySetAvailable, userOrigin;
static ULONG nativeSetLookups, nativeOneLookups, nativeManyLookups;
static ULONG kernelWaitCalls, nativeHandleReferences, trapCalls, waitBlockAllocations;
static PVOID waitBlockPool;
static KIRQL irql;
static PKAPC pending;
static WH_DRIVER driver;
static PVOID WhSystemRoutine(const char *);
static PVOID WhDirectKernelRoutine(const char *);
static PVOID WhSystemData(const char *, ULONG);

static PVOID WhAlloc(POOL_TYPE pool, SIZE_T size)
{
    PVOID result;
    assert(pool == NonPagedPool);
    if (failAfter && !--failAfter) return NULL;
    result = calloc(1, size);
    if (result && size == MAXIMUM_WAIT_OBJECTS * sizeof(KWAIT_BLOCK)) {
        assert(!waitBlockPool);
        waitBlockPool = result;
        ++waitBlockAllocations;
    }
    if (result) ++allocs;
    return result;
}

static VOID WhFree(PVOID p)
{
    if (!p) return;
    if (p == waitBlockPool) waitBlockPool = NULL;
    assert(allocs);
    --allocs;
    free(p);
}
static VOID WhZero(PVOID p, SIZE_T n) { memset(p, 0, n); }
static VOID WhCopy(PVOID p, const VOID *q, SIZE_T n) { assert(irql == PASSIVE_LEVEL); memcpy(p, q, n); }
static WH_DRIVER *WhHoldDriverWork(PVOID routine) { assert(routine); ++driver.Work; return &driver; }
static VOID WhDropDriverWork(WH_DRIVER *d) { if (d) { assert(d->Work); --d->Work; } }
static PVOID IoGetCurrentProcess(void) { return process; }

KIRQL KeGetCurrentIrql(void) { return irql; }
#undef KeAcquireSpinLock
#undef KeReleaseSpinLock
static VOID KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    assert(!*lock);
    *lock = 1;
    *old = irql;
    irql = DISPATCH_LEVEL;
}
static VOID KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    assert(*lock && irql == DISPATCH_LEVEL);
    *lock = 0;
    irql = old;
}

VOID KeInitializeEvent(PRKEVENT e, EVENT_TYPE kind, BOOLEAN state)
{
    e->Header.Type = (UCHAR)kind;
    e->Header.SignalState = state;
}
static LONG KeReadStateEvent(PRKEVENT e) { return e->Header.SignalState; }
static LONG KeResetEvent(PRKEVENT e)
{
    LONG prior = KeReadStateEvent(e);
    e->Header.SignalState = FALSE;
    return prior;
}
LONG KeSetEvent(PRKEVENT e, KPRIORITY priority, BOOLEAN wait)
{
    LONG prior = KeReadStateEvent(e);
    assert(!priority && !wait);
    e->Header.SignalState = TRUE;
    return prior;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE waitMode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PRKEVENT e = object;
    ++kernelWaitCalls;
    assert(reason == Executive && waitMode == KernelMode && !alertable);
    assert(timeout && !timeout->QuadPart && !timerLock);
    if (!KeReadStateEvent(e)) return STATUS_TIMEOUT;
    if (e->Header.Type == SynchronizationEvent) KeResetEvent(e);
    return STATUS_SUCCESS;
}

NTSTATUS KeWaitForMultipleObjects(ULONG count, PVOID *objects, WAIT_TYPE type, KWAIT_REASON reason,
    KPROCESSOR_MODE waitMode, BOOLEAN alertable, PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    ULONG i;
    assert(blocks);
    if (waitBlockPool) assert(blocks == waitBlockPool && count == MAXIMUM_WAIT_OBJECTS);
    blocks[count - 1].Object = objects[count - 1];
    if (type == WaitAll) {
        for (i = 0; i < count; ++i)
            if (!KeReadStateEvent(objects[i])) return STATUS_TIMEOUT;
        for (i = 0; i < count; ++i)
            KeWaitForSingleObject(objects[i], reason, waitMode, alertable, timeout);
        return STATUS_SUCCESS;
    }
    for (i = 0; i < count; ++i)
        if (KeWaitForSingleObject(objects[i], reason, waitMode, alertable, timeout) == STATUS_SUCCESS)
            return STATUS_WAIT_0 + (NTSTATUS)i;
    return STATUS_TIMEOUT;
}

/* The host's own mutex, never the kernel's: NT 3.1 stops at a level 0 one. */
VOID WhMutexInitialize(PRKMUTEX mutex) { waitingMutex = mutex; }
VOID WhMutexAcquire(PRKMUTEX mutex) { ++mutexHeld; assert(mutex == waitingMutex && mutexHeld == 1 && irql == PASSIVE_LEVEL); }
VOID WhMutexRelease(PRKMUTEX mutex) { --mutexHeld; assert(mutex == waitingMutex && !mutexHeld && irql == PASSIVE_LEVEL); }

static VOID KeInitializeDpc(PKDPC dpc, DEFERRED routine, PVOID context)
{
    dpc->Routine = routine;
    dpc->Context = context;
    dpc->Queued = FALSE;
}

static VOID KeInitializeTimer(PKTIMER timer) { memset(timer, 0, sizeof(*timer)); }
static VOID fakeInitTimer(PKTIMER timer, TIMER_TYPE type)
{
    assert(type == NotificationTimer);
    ++nativeInitCalls;
    KeInitializeTimer(timer);
}

static BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc)
{
    BOOLEAN active = timer->Active;
    timer->Active = TRUE;
    timer->Due = due;
    timer->Dpc = dpc;
    return active;
}
static BOOLEAN KeCancelTimer(PKTIMER timer)
{
    BOOLEAN active = timer->Active;
    timer->Active = FALSE;
    return active;
}
static BOOLEAN KeRemoveQueueDpc(PKDPC dpc)
{
    BOOLEAN queued = dpc->Queued;
    dpc->Queued = FALSE;
    return queued;
}
VOID NTAPI KeQuerySystemTime(PLARGE_INTEGER value) { value->QuadPart = 100000000; }
static VOID modelTicks(PLARGE_INTEGER value) { value->QuadPart = tick; }
ULONG KeQueryTimeIncrement(void) { return 10000; }
static PVOID getThread(void) { return thread; }

static NTSTATUS ObReferenceObjectByPointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE checkMode)
{
    NATIVE *native = object;
    (void)access;
    (void)type;
    (void)checkMode;
    if (!allowPointer) return STATUS_INVALID_HANDLE;
    assert(native == &process1 || native == &process2 || native == &thread1 || native == &rootObject || native == &nativeEvent);
    ++native->References;
    return STATUS_SUCCESS;
}

static VOID ObDereferenceObject(PVOID object)
{
    NATIVE *native = object;
    assert(native->References > 0);
    --native->References;
}

NTSTATUS ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE checkMode,
    PVOID *object, PVOID info)
{
    (void)info;
    ++nativeHandleReferences;
    if (handle == (HANDLE)20 || handle == (HANDLE)24) {
        if (type != processObjectType) return STATUS_OBJECT_TYPE_MISMATCH;
        assert(access == PROCESS_DUP_HANDLE || access == SYNCHRONIZE);
        *object = handle == (HANDLE)20 ? &process1 : &process2;
    } else if (handle == (HANDLE)32) {
        if (type && type != eventObjectType) return STATUS_OBJECT_TYPE_MISMATCH;
        *object = &nativeEvent;
    } else if (handle == (HANDLE)28) {
        if (type) return STATUS_OBJECT_TYPE_MISMATCH;
        assert(!access);
        *object = &rootObject;
    }
    else return STATUS_INVALID_HANDLE;
    return ObReferenceObjectByPointer(*object, access, type, checkMode);
}

NTSTATUS ZwClose(HANDLE handle) { (void)handle; assert(0); return STATUS_INVALID_HANDLE; }
static NTSTATUS registryClose(HANDLE handle)
{
    assert(handle == (HANDLE)28);
    ++nativeCalls;
    return STATUS_SUCCESS;
}
static NTSTATUS fakeWait(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER due)
{
    assert(handle == (HANDLE)28 && !alertable && due);
    ++nativeCalls;
    return STATUS_WAIT_0;
}
static NTSTATUS fakeNt31Trap(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER due)
{
    assert(alertable && due && due->QuadPart == 0);
    ++trapCalls;
    /* Model a file/event wait and rejection of a registry key. */
    assert(handle == (HANDLE)28 || handle == (HANDLE)32 || handle == (HANDLE)36);
    if (handle == (HANDLE)36) return STATUS_OBJECT_TYPE_MISMATCH;
    return userOrigin ? STATUS_TIMEOUT : STATUS_WAIT_0;
}

static NTSTATUS fakeWaitMany(ULONG count, PHANDLE values, WAIT_TYPE type, BOOLEAN alertable, PLARGE_INTEGER due)
{
    assert(count == 1 && *values == (HANDLE)28 && type == WaitAll && !alertable && due);
    ++nativeCalls;
    return STATUS_WAIT_0;
}
static NTSTATUS fakeDuplicate(HANDLE sourceProcess, HANDLE source, HANDLE target, PHANDLE output,
    ACCESS_MASK access, ULONG attributes, ULONG options)
{
    assert(sourceProcess == (HANDLE)20 && source == (HANDLE)28 && target == (HANDLE)24);
    assert(output && !access && !attributes && options == DUPLICATE_SAME_ACCESS);
    ++nativeCalls;
    *output = (HANDLE)32;
    return STATUS_SUCCESS;
}

static NTSTATUS fakeSet351(HANDLE handle, PLARGE_INTEGER due, TEST_NORMAL apc, PVOID context,
    BOOLEAN wake, PBOOLEAN previous)
{
    assert(handle == (HANDLE)28 && due && !apc && !context && !wake);
    if (previous) *previous = FALSE;
    return STATUS_SUCCESS;
}

static BOOLEAN compareName(PCUNICODE_STRING a, PCUNICODE_STRING b, BOOLEAN folded)
{
    ULONG i;
    assert(irql == PASSIVE_LEVEL);
    if (a->Length != b->Length) return FALSE;
    for (i = 0; i < a->Length / 2; ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (folded && x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (folded && y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return FALSE;
    }
    return TRUE;
}

static LONG_PTR FASTCALL fakeReference(PVOID object) { return ++((NATIVE *)object)->References; }
static LONG_PTR FASTCALL fakeDereference(PVOID object) { return --((NATIVE *)object)->References; }

#include "hxptimernt.c"

static VOID fakeInitApc(PKAPC apc, PVOID issuer, ULONG environment, APC_KERNEL kernel,
    APC_RUNDOWN rundown, TIMER_APC normal, KPROCESSOR_MODE apcMode, PVOID context)
{
    assert(issuer == thread && environment == 2 && apcMode == KernelMode);
    apc->Thread = issuer;
    apc->Kernel = kernel;
    apc->Rundown = rundown;
    apc->Normal = normal;
    apc->Context = context;
}

static BOOLEAN fakeQueueApc(PKAPC apc, PVOID low, PVOID high, KPRIORITY priority)
{
    assert(KeGetCurrentIrql() == DISPATCH_LEVEL && !priority && pending != apc);
    if (!allowApc) return FALSE;
    assert(!pending);
    pending = apc;
    apc->Low = low;
    apc->High = high;
    return TRUE;
}

static PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "ObfReferenceObject")) return fakeReference;
    if (!strcmp(name, "ObfDereferenceObject")) return fakeDereference;
    if (!strcmp(name, "KeGetCurrentThread")) return getThread;
    if (!strcmp(name, "KeQueryTickCount")) return hasTick ? modelTicks : NULL;
    if (!strcmp(name, "KeQueryTimeIncrement")) return KeQueryTimeIncrement;
    if (!strcmp(name, "KeInitializeTimerEx")) return hasTimerEx ? fakeInitTimer : NULL;
    if (!strcmp(name, "KeInitializeApc")) return fakeInitApc;
    if (!strcmp(name, "KeInsertQueueApc")) return fakeQueueApc;
    if (!strcmp(name, "RtlEqualUnicodeString")) return compareName;
    if (!strcmp(name, "ZwDuplicateObject")) return fakeDuplicate;
    assert(0 && "unexpected system export lookup");
    return NULL;
}

static PVOID WhDirectKernelRoutine(const char *name)
{
    if (!strcmp(name, "ZwSetTimer")) {
        ++nativeSetLookups;
        return legacySetAvailable ? fakeSet351 : NULL;
    }
    if (!strcmp(name, "ZwWaitForSingleObject")) {
        ++nativeOneLookups;
        return nativeOneAvailable ? fakeWait : NULL;
    }
    if (!strcmp(name, "ZwWaitForMultipleObjects")) {
        ++nativeManyLookups;
        return nativeManyAvailable ? fakeWaitMany : NULL;
    }
    assert(0);
    return NULL;
}

static PVOID WhSystemData(const char *name, ULONG length)
{
    assert(length == sizeof(processObjectType));
    if (!strcmp(name, "PsProcessType")) return &processObjectType;
    if (!strcmp(name, "PsThreadType")) return &threadObjectType;
    if (!strcmp(name, "ExEventObjectType")) return hasEventType ? &eventObjectType : NULL;
    assert(0);
    return NULL;
}

static VOID deliverApc(BOOLEAN rundown)
{
    PKAPC apc = pending;
    PVOID context, low, high;
    TEST_NORMAL normal;
    assert(apc && apc->Thread == thread);
    pending = NULL;
    irql = APC_LEVEL;
    if (rundown) apc->Rundown(apc);
    else {
        normal = apc->Normal;
        context = apc->Context;
        low = apc->Low;
        high = apc->High;
        apc->Kernel(apc, &normal, &context, &low, &high);
        irql = PASSIVE_LEVEL;
        if (normal) normal(context, (ULONG)(ULONG_PTR)low, (LONG)(ULONG_PTR)high);
    }
    irql = PASSIVE_LEVEL;
}

static VOID timerCallback(PVOID context, ULONG low, LONG high)
{
    assert(irql == PASSIVE_LEVEL && context == (PVOID)44 && low == 100000000 && high == 0);
    ++callbacks;
}

static WH_TIMER *objectOf(HANDLE handle)
{
    WH_TIMER_HANDLE **link = findHandle(handle, process, KernelMode);
    assert(link && *link);
    return (*link)->Timer;
}

static VOID runDpc(PKDPC dpc)
{
    assert(irql == PASSIVE_LEVEL);
    irql = DISPATCH_LEVEL;
    dpc->Queued = FALSE;
    dpc->Routine(dpc, dpc->Context, (PVOID)6, (PVOID)7);
    irql = PASSIVE_LEVEL;
}

static PKDPC dequeueClock(PKTIMER timer)
{
    assert(timer->Active);
    timer->Active = FALSE;
    timer->Dpc->Queued = TRUE;
    return timer->Dpc;
}

static VOID expire(HANDLE handle)
{
    runDpc(dequeueClock(&objectOf(handle)->Arm->Clock));
}

static LARGE_INTEGER zero;
static LARGE_INTEGER interval = { .QuadPart = -250000 };
static HANDLE a, b, c;

static VOID creation(void)
{
    static WCHAR nameChars[] = {'\\','T','i','m','e','r'};
    static WCHAR lowerChars[] = {'\\','t','i','m','e','r'};
    UNICODE_STRING name = {sizeof(nameChars), sizeof(nameChars), nameChars};
    OBJECT_ATTRIBUTES attr = {sizeof(attr), NULL, &name, 0, NULL, NULL};
    assert(createTimer(NULL, 0, NULL, NotificationTimer) == STATUS_INVALID_PARAMETER);
    assert(createTimer(&a, 0, NULL, (TIMER_TYPE)3) == STATUS_INVALID_PARAMETER_4);
    assert(createTimer(&a, 0x100, NULL, NotificationTimer) == STATUS_ACCESS_DENIED);
    --attr.Length;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_INVALID_PARAMETER);
    ++attr.Length;
    attr.SecurityDescriptor = (PVOID)1;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_NOT_SUPPORTED);
    attr.SecurityDescriptor = NULL;
    --name.Length;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_OBJECT_NAME_INVALID);
    ++name.Length;
    attr.RootDirectory = (HANDLE)28;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_OBJECT_PATH_SYNTAX_BAD);
    name.Buffer = nameChars + 1;
    name.Length -= sizeof(WCHAR);
    attr.RootDirectory = (HANDLE)36;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_INVALID_HANDLE);
    attr.RootDirectory = (HANDLE)28;
    failAfter = 1;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_INSUFFICIENT_RESOURCES);
    assert(!rootObject.References);
    assert(createTimer(&a, GENERIC_ALL, &attr, NotificationTimer) == STATUS_SUCCESS);
    assert(openTimer(&b, TIMER_QUERY, &attr) == STATUS_SUCCESS);
    assert(objectOf(a) == objectOf(b) && rootObject.References == 1);
    assert(closeTimerHandle(a) == STATUS_SUCCESS && closeTimerHandle(b) == STATUS_SUCCESS);
    assert(!rootObject.References);
    attr.RootDirectory = NULL;
    name.Length = sizeof(nameChars);
    name.Buffer = nameChars;
    {
        ULONG saved = nextHandle;
        nextHandle = HANDLE_TAG | 0x0ffffffcUL;
        assert(createTimer(&a, 0, NULL, NotificationTimer) == STATUS_INSUFFICIENT_RESOURCES);
        nextHandle = saved;
    }
    assert(openTimer(&a, 0, NULL) == STATUS_INVALID_PARAMETER);
    assert(openTimer(&a, 0, &attr) == STATUS_OBJECT_NAME_NOT_FOUND);
    failAfter = 3;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_INSUFFICIENT_RESOURCES);
    assert(!allocs);
    allowPointer = FALSE;
    assert(createTimer(&a, 0, &attr, NotificationTimer) == STATUS_INVALID_HANDLE);
    allowPointer = TRUE;
    assert(!allocs);
    assert(createTimer(&a, GENERIC_ALL, &attr, NotificationTimer) == STATUS_SUCCESS);
    assert(createTimer(&b, 0, &attr, NotificationTimer) == STATUS_OBJECT_NAME_COLLISION);
    name.Buffer = lowerChars;
    assert(openTimer(&b, TIMER_QUERY, &attr) == STATUS_OBJECT_NAME_NOT_FOUND);
    attr.Attributes = OBJ_CASE_INSENSITIVE | OBJ_OPENIF;
    assert(createTimer(&b, TIMER_QUERY, &attr, SynchronizationTimer) == STATUS_OBJECT_NAME_EXISTS);
    assert(objectOf(a) == objectOf(b));
    assert(closeTimerHandle(a) == STATUS_SUCCESS && closeTimerHandle(b) == STATUS_SUCCESS);
    assert(openTimer(&b, TIMER_QUERY, &attr) == STATUS_OBJECT_NAME_NOT_FOUND);
}

static VOID timing(void)
{
    BOOLEAN before = TRUE;
    WH_TIMER_BASIC_INFORMATION info;
    ULONG size = 99;
    LARGE_INTEGER absolute = { .QuadPart = 100400000 };
    assert(createTimer(&a, TIMER_RIGHTS, NULL, NotificationTimer) == STATUS_SUCCESS);
    assert(createTimer(&b, TIMER_QUERY, NULL, SynchronizationTimer) == STATUS_SUCCESS);
    assert(setTimer(a, NULL, NULL, NULL, FALSE, 0, NULL) == STATUS_INVALID_PARAMETER);
    assert(setTimer(a, &interval, NULL, NULL, FALSE, -1, NULL) == STATUS_INVALID_PARAMETER_6);
    assert(setTimer(b, &interval, NULL, NULL, TRUE, 0, &before) == WAKE_IGNORED && !before);
    before = TRUE;
    assert(cancelTimer(b, &before) == STATUS_SUCCESS && !before);
    before = TRUE;
    assert(cancelTimer((HANDLE)4, &before) == STATUS_INVALID_HANDLE && before);
    assert(cancelTimer((HANDLE)28, &before) == STATUS_OBJECT_TYPE_MISMATCH && before);
    assert(setTimer((HANDLE)28, &interval, NULL, NULL, FALSE, 0, &before) == STATUS_OBJECT_TYPE_MISMATCH);
    assert(queryTimer((HANDLE)28, 0, &info, sizeof(info), NULL) == STATUS_OBJECT_TYPE_MISMATCH);
    assert(setTimer((HANDLE)4, &interval, NULL, NULL, FALSE, 0, &before) == STATUS_INVALID_HANDLE && before);
    failAfter = 1;
    assert(setTimer(a, &interval, NULL, NULL, FALSE, 0, &before) == STATUS_INSUFFICIENT_RESOURCES && before);
    assert(setTimer(a, &interval, NULL, NULL, TRUE, 0, &before) == WAKE_IGNORED && !before);
    assert(queryTimer(a, 1, &info, sizeof(info), &size) == STATUS_INVALID_INFO_CLASS && size == 99);
    assert(queryTimer(a, 0, &info, 0, &size) == STATUS_INFO_LENGTH_MISMATCH && size == 99);
    assert(queryTimer(a, 0, NULL, sizeof(info), &size) == STATUS_INVALID_PARAMETER && size == 99);
    assert(queryTimer((HANDLE)4, 0, &info, sizeof(info), &size) == STATUS_INVALID_HANDLE && size == 99);
    assert(queryTimer(a, 0, &info, sizeof(info), &size) == STATUS_SUCCESS);
    assert(size == sizeof(info) && info.Remaining.QuadPart == 250000 && !info.Signalled);
    assert(waitOne(a, FALSE, &zero) == STATUS_TIMEOUT);
    expire(a);
    assert(waitOne(a, FALSE, &zero) == STATUS_SUCCESS && waitOne(a, FALSE, &zero) == STATUS_SUCCESS);
    assert(cancelTimer(a, &before) == STATUS_SUCCESS && before);
    tick += 35;
    assert(queryTimer(a, 0, &info, sizeof(info), NULL) == STATUS_SUCCESS);
    assert(info.Remaining.QuadPart == -100000 && info.Signalled);
    assert(setTimer(a, &absolute, NULL, NULL, FALSE, 0, &before) == STATUS_SUCCESS && before);
    assert(!KeReadStateEvent(&objectOf(a)->Signal));
    assert(queryTimer(a, 0, &info, sizeof(info), NULL) == STATUS_SUCCESS && info.Remaining.QuadPart == 400000);
    assert(closeTimerHandle(a) == STATUS_SUCCESS && closeTimerHandle(b) == STATUS_SUCCESS);

    assert(createTimer(&a, TIMER_RIGHTS, NULL, SynchronizationTimer) == STATUS_SUCCESS);
    assert(setTimer(a, &zero, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    assert(waitOne(a, FALSE, &zero) == STATUS_SUCCESS);
    expire(a);
    assert(waitOne(a, FALSE, &zero) == STATUS_TIMEOUT);
    assert(setTimer(a, &interval, NULL, NULL, FALSE, 7, NULL) == STATUS_SUCCESS);
    expire(a);
    assert(objectOf(a)->Arm->Clock.Due.QuadPart == -70000);
    assert(waitOne(a, FALSE, &zero) == STATUS_SUCCESS && waitOne(a, FALSE, &zero) == STATUS_TIMEOUT);
    expire(a);
    assert(cancelTimer(a, &before) == STATUS_SUCCESS && before);
    assert(waitOne(a, FALSE, &zero) == STATUS_SUCCESS && !objectOf(a)->Arm);
    assert(closeTimerHandle(a) == STATUS_SUCCESS);
}

static VOID aps(void)
{
    PKDPC inFlight;
    assert(createTimer(&a, TIMER_RIGHTS, NULL, NotificationTimer) == STATUS_SUCCESS);
    allowPointer = FALSE;
    assert(setTimer(a, &interval, timerCallback, (PVOID)44, FALSE, 0, NULL) == STATUS_INVALID_HANDLE);
    allowPointer = TRUE;
    assert(setTimer(a, &interval, timerCallback, (PVOID)44, FALSE, 0, NULL) == STATUS_SUCCESS);
    assert(driver.Work == 1 && thread1.References == 1);
    expire(a);
    assert(pending && !callbacks);
    deliverApc(FALSE);
    assert(callbacks == 1 && !driver.Work && !thread1.References);

    assert(setTimer(a, &interval, timerCallback, (PVOID)44, FALSE, 2, NULL) == STATUS_SUCCESS);
    expire(a);
    expire(a);
    assert(driver.Work == 1 && callbacks == 1);
    assert(cancelTimer(a, NULL) == STATUS_SUCCESS);
    deliverApc(FALSE);
    assert(callbacks == 1 && !driver.Work);

    assert(setTimer(a, &interval, timerCallback, (PVOID)44, FALSE, 2, NULL) == STATUS_SUCCESS);
    expire(a);
    deliverApc(TRUE);
    assert(!objectOf(a)->Arm && !driver.Work);
    assert(setTimer(a, &interval, timerCallback, (PVOID)44, FALSE, 2, NULL) == STATUS_SUCCESS);
    allowApc = FALSE;
    expire(a);
    allowApc = TRUE;
    assert(!objectOf(a)->Arm && !driver.Work && !pending);

    assert(setTimer(a, &interval, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    inFlight = dequeueClock(&objectOf(a)->Arm->Clock);
    inFlight->Queued = FALSE; /* removed by dispatcher, callback can still run */
    assert(setTimer(a, &interval, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    runDpc(inFlight);
    assert(waitOne(a, FALSE, &zero) == STATUS_TIMEOUT);
    expire(a);
    assert(waitOne(a, FALSE, &zero) == STATUS_SUCCESS);
    assert(closeTimerHandle(a) == STATUS_SUCCESS);
}

static VOID handlesAndWaits(void)
{
    PVOID retained = NULL;
    OBJECT_ATTRIBUTES kernel = {sizeof(kernel), NULL, NULL, OBJ_KERNEL_HANDLE, NULL, NULL};
    OBJECT_HANDLE_INFORMATION info;
    HANDLE handlesToWait[2] = {(HANDLE)28, NULL};
    assert(createTimer(&a, TIMER_RIGHTS, &kernel, SynchronizationTimer) == STATUS_SUCCESS);
    assert(createTimer(&b, TIMER_QUERY, NULL, NotificationTimer) == STATUS_SUCCESS);
    assert(waitOne(b, FALSE, &zero) == STATUS_TIMEOUT);
    assert(referenceHandle(a, 0, NULL, UserMode, &retained, &info) == STATUS_INVALID_HANDLE);
    assert(referenceHandle(b, TIMER_MODIFY, NULL, UserMode, &retained, &info) == STATUS_ACCESS_DENIED);
    assert(referenceHandle(b, 0, processObjectType, KernelMode, &retained, NULL) == STATUS_OBJECT_TYPE_MISMATCH);
    assert(referenceHandle(b, 0, NULL, KernelMode, NULL, NULL) == STATUS_INVALID_PARAMETER);
    assert(referenceHandle(a, 0, NULL, KernelMode, &retained, &info) == STATUS_SUCCESS && info.GrantedAccess == TIMER_RIGHTS);
    assert(referencePointer(retained, 0, processObjectType, KernelMode) == STATUS_OBJECT_TYPE_MISMATCH);
    assert(referenceObject(retained) == 3);
    assert(referenceObject(&nativeEvent) == 1 && referenceObject(&nativeEvent) == 2);
    assert(dereferenceObject(&nativeEvent) == 1 && dereferenceObject(&nativeEvent) == 0);
    dereferenceStdcall(retained);
    assert(duplicateHandle((HANDLE)20, a, (HANDLE)24, &c, 0, 0, DUPLICATE_SAME_ACCESS) == STATUS_SUCCESS);
    assert(waitOne(c, FALSE, &zero) == STATUS_INVALID_HANDLE);
    process = &process2;
    assert(setTimer(c, &interval, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    expire(c);
    assert(closeTimerHandle(c) == STATUS_SUCCESS);
    process = &process1;
    assert(closeTimerHandle(a) == STATUS_SUCCESS);
    assert(KeWaitForSingleObject(retained, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    assert(dereferenceObject(retained) == 0);
    assert(closeTimerHandle(a) == STATUS_INVALID_HANDLE);

    assert(duplicateHandle((HANDLE)20, b, (HANDLE)24, &c, TIMER_MODIFY, 0, 0) == STATUS_ACCESS_DENIED);
    assert(duplicateHandle((HANDLE)4, b, (HANDLE)24, &c, 0, 0, 0) == STATUS_INVALID_HANDLE);
    assert(duplicateHandle((HANDLE)20, b, (HANDLE)4, &c, 0, 0, 0) == STATUS_INVALID_HANDLE);
    assert(duplicateHandle((HANDLE)20, b, NULL, &c, 0, 0, 0) == STATUS_INVALID_PARAMETER);
    assert(duplicateHandle((HANDLE)20, b, NULL, NULL, 0, 0, 8) == STATUS_INVALID_PARAMETER);
    failAfter = 1;
    assert(duplicateHandle((HANDLE)20, b, (HANDLE)24, &c, 0, 0, 0) == STATUS_INSUFFICIENT_RESOURCES);
    assert(duplicateHandle((HANDLE)20, b, NULL, NULL, 0, 0, DUPLICATE_CLOSE_SOURCE) == STATUS_SUCCESS);
    assert(duplicateHandle((HANDLE)20, b, (HANDLE)24, &c, 0, 0, 0) == STATUS_INVALID_HANDLE);
    assert(duplicateHandle((HANDLE)20, (HANDLE)28, (HANDLE)24, &c, 0, 0, DUPLICATE_SAME_ACCESS) == STATUS_SUCCESS);
    assert(c == (HANDLE)32 && closeTimerHandle((HANDLE)28) == STATUS_SUCCESS);
    assert(waitOne((HANDLE)28, FALSE, &zero) == STATUS_SUCCESS);
    assert(waitMany(1, handlesToWait, WaitAll, FALSE, &zero) == STATUS_SUCCESS && nativeCalls == 4);

    assert(createTimer(&a, TIMER_RIGHTS, NULL, SynchronizationTimer) == STATUS_SUCCESS);
    assert(waitMany(0, NULL, WaitAll, FALSE, &zero) == STATUS_INVALID_PARAMETER);
    handlesToWait[1] = a;
    assert(waitMany(2, handlesToWait, WaitAny, FALSE, &zero) == STATUS_NOT_SUPPORTED);
    handlesToWait[0] = (HANDLE)20;
    KeSetEvent(&process1.Signal, 0, FALSE);
    assert(waitMany(2, handlesToWait, WaitAny, FALSE, &zero) == STATUS_WAIT_0);
    KeResetEvent(&process1.Signal);
    handlesToWait[0] = a;
    assert(waitMany(2, handlesToWait, WaitAll, FALSE, &zero) == STATUS_INVALID_PARAMETER_MIX);
    assert(waitMany(2, handlesToWait, WaitAny, FALSE, &zero) == STATUS_TIMEOUT);
    assert(createTimer(&b, TIMER_QUERY, NULL, NotificationTimer) == STATUS_SUCCESS);
    handlesToWait[1] = b;
    assert(waitMany(2, handlesToWait, WaitAny, FALSE, &zero) == STATUS_TIMEOUT);
    assert(closeTimerHandle(b) == STATUS_SUCCESS);
    assert(waitMany(2, handlesToWait, WaitAny, FALSE, &zero) == STATUS_INVALID_HANDLE);
    assert(createTimer(&b, TIMER_RIGHTS, NULL, NotificationTimer) == STATUS_SUCCESS);
    handlesToWait[1] = b;
    assert(setTimer(b, &interval, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    expire(b);
    assert(waitMany(2, handlesToWait, WaitAny, FALSE, &zero) == STATUS_WAIT_0 + 1);
    assert(waitMany(2, handlesToWait, WaitAll, FALSE, &zero) == STATUS_TIMEOUT);
    assert(setTimer(a, &interval, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    expire(a);
    assert(waitMany(2, handlesToWait, WaitAll, FALSE, &zero) == STATUS_SUCCESS);
    assert(waitMany(2, handlesToWait, WaitAll, FALSE, &zero) == STATUS_TIMEOUT);
    assert(closeTimerHandle(a) == STATUS_SUCCESS && closeTimerHandle(b) == STATUS_SUCCESS);
}

static VOID largeWaits(void)
{
    HANDLE value, values[MAXIMUM_WAIT_OBJECTS];
    ULONG i, before;
    assert(createTimer(&value, TIMER_RIGHTS, NULL, NotificationTimer) == STATUS_SUCCESS);
    before = allocs;
    for (i = 0; i < MAXIMUM_WAIT_OBJECTS; ++i) values[i] = value;
    assert(waitMany(8, values, WaitAny, FALSE, &zero) == STATUS_TIMEOUT);
    assert(!waitBlockAllocations);
    failAfter = 1;
    assert(waitMany(MAXIMUM_WAIT_OBJECTS, values, WaitAny, FALSE, &zero) == STATUS_INSUFFICIENT_RESOURCES);
    assert(!waitBlockAllocations && allocs == before && objectOf(value)->References == 1);
    assert(waitMany(MAXIMUM_WAIT_OBJECTS, values, WaitAny, FALSE, &zero) == STATUS_TIMEOUT);
    assert(waitBlockAllocations == 1 && !waitBlockPool && allocs == before && objectOf(value)->References == 1);
    assert(waitMany(MAXIMUM_WAIT_OBJECTS, values, WaitAll, FALSE, &zero) == STATUS_INVALID_PARAMETER_MIX);
    assert(waitBlockAllocations == 2 && !waitBlockPool && allocs == before && objectOf(value)->References == 1);
    values[MAXIMUM_WAIT_OBJECTS - 1] = (HANDLE)4;
    assert(waitMany(MAXIMUM_WAIT_OBJECTS, values, WaitAny, FALSE, &zero) == STATUS_INVALID_HANDLE);
    assert(waitBlockAllocations == 3 && !waitBlockPool && allocs == before && objectOf(value)->References == 1);
    assert(closeTimerHandle(value) == STATUS_SUCCESS);
}

static VOID nativeTimerCalls(void)
{
    HANDLE native = (HANDLE)28;
    static const ULONG versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    ULONG i;
    BOOLEAN previous;
    WH_TIMER_BASIC_INFORMATION info;

    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        BOOLEAN setExport = versions[i] == 0x0351;
        nativeSetLookups = nativeOneLookups = nativeManyLookups = 0;
        legacySetAvailable = TRUE;
        WhTimerInit(versions[i], registryClose, NULL);
        legacySetAvailable = FALSE; /* The wrapper must use the captured export. */
        assert(nativeSetLookups == (ULONG)setExport);
        assert(nativeOneLookups == (ULONG)(versions[i] >= 0x0350));
        assert(nativeManyLookups == (ULONG)(versions[i] >= 0x0351));
        previous = TRUE;
        assert(setTimer(native, &interval, NULL, NULL, TRUE, 0, &previous) ==
               (setExport ? WAKE_IGNORED : STATUS_OBJECT_TYPE_MISMATCH));
        assert(previous != setExport);
        assert(cancelTimer(native, &previous) == STATUS_OBJECT_TYPE_MISMATCH);
        assert(queryTimer(native, 0, &info, sizeof(info), NULL) == STATUS_OBJECT_TYPE_MISMATCH);
    }
}

static VOID rundownAndGuards(void)
{
    HANDLE native = (HANDLE)28;
    ULONG references, waits;
    hasTimerEx = nativeManyAvailable = nativeOneAvailable = hasTick = FALSE;
    WhTimerInit(0x0400, registryClose, NULL);
    assert(!WhTimerAvailable());
    hasTick = TRUE;
    legacySetAvailable = TRUE;
    WhTimerInit(0x0351, registryClose, NULL);
    legacySetAvailable = FALSE;
    assert(setTimer(native, &interval, NULL, NULL, FALSE, 5, NULL) == STATUS_NOT_SUPPORTED);
    assert(setTimer(native, &interval, NULL, (PVOID)2, TRUE, 0, NULL) == WAKE_IGNORED);
    hasEventType = FALSE;
    WhTimerInit(0x0310, registryClose, fakeNt31Trap);
    nativeInitCalls = 0;
    assert(WhTimerAvailable());
    references = nativeHandleReferences;
    waits = kernelWaitCalls;
    assert(waitOne(native, TRUE, &zero) == STATUS_WAIT_0);
    userOrigin = TRUE;
    assert(waitOne(native, TRUE, &zero) == STATUS_TIMEOUT);
    assert(waitOne((HANDLE)32, TRUE, &zero) == STATUS_TIMEOUT);
    assert(waitOne((HANDLE)36, TRUE, &zero) == STATUS_OBJECT_TYPE_MISMATCH);
    assert(trapCalls == 4 && nativeHandleReferences == references && kernelWaitCalls == waits);
    WhTimerInit(0x0310, registryClose, NULL);
    assert(waitOne(native, TRUE, &zero) == STATUS_NOT_SUPPORTED);
    assert(trapCalls == 4 && nativeHandleReferences == references && kernelWaitCalls == waits);
    userOrigin = FALSE;
    assert(waitMany(1, &native, WaitAll, FALSE, &zero) == STATUS_NOT_SUPPORTED);
    assert(createTimer(&a, TIMER_RIGHTS, NULL, NotificationTimer) == STATUS_SUCCESS);
    irql = DISPATCH_LEVEL;
    assert(createTimer(&b, 0, NULL, NotificationTimer) == BAD_IRQL);
    assert(openTimer(&b, 0, NULL) == BAD_IRQL);
    assert(setTimer(a, &interval, NULL, NULL, FALSE, 0, NULL) == BAD_IRQL);
    assert(cancelTimer(a, NULL) == BAD_IRQL);
    assert(queryTimer(a, 0, NULL, 0, NULL) == BAD_IRQL);
    assert(waitOne(a, FALSE, &zero) == BAD_IRQL);
    assert(waitMany(1, &a, WaitAll, FALSE, &zero) == BAD_IRQL);
    assert(closeTimerHandle(a) == BAD_IRQL);
    assert(referenceHandle(a, 0, NULL, KernelMode, NULL, NULL) == BAD_IRQL);
    assert(duplicateHandle((HANDLE)20, a, NULL, NULL, 0, 0, DUPLICATE_CLOSE_SOURCE) == BAD_IRQL);
    irql = PASSIVE_LEVEL;
    assert(setTimer(a, &interval, timerCallback, (PVOID)44, FALSE, 0, NULL) == STATUS_SUCCESS);
    assert(ownerClock.Active && process1.References && thread1.References);
    assert(!nativeInitCalls && objectOf(a)->Arm->Clock.Active);
    KeSetEvent(&thread1.Signal, 0, FALSE);
    runDpc(dequeueClock(&ownerClock));
    assert(!objectOf(a)->Arm && !thread1.References && !driver.Work && ownerClock.Active);
    KeSetEvent(&process1.Signal, 0, FALSE);
    runDpc(dequeueClock(&ownerClock));
    assert(!ownerClock.Active && !process1.References && !handles && !timers);
}

int main(void)
{
    WhTimerInit(0x0400, NULL, NULL);
    assert(!WhTimerAvailable());
    WhTimerInit(0x0400, registryClose, NULL);
    assert(WhTimerAvailable());
    creation();
    timing();
    aps();
    handlesAndWaits();
    largeWaits();
    nativeTimerCalls();
    rundownAndGuards();
    assert(!allocs && !pending && !driver.Work && !process1.References && !process2.References);
    puts("hxptimernt_test: names, access, clocks, waits, APC, duplicate, close and rundown passed");
    return 0;
}
