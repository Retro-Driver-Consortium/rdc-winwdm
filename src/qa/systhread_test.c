/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <stdarg.h>
#include <unistd.h>
#include <malloc.h>

#define NTAPI
#define STATUS_SUCCESS 0
#define STATUS_WAIT_1 1
#define STATUS_TIMEOUT 0x102
#define STATUS_ABANDONED_WAIT_0 0x80
#define STATUS_UNSUCCESSFUL (-1)
#define STATUS_INSUFFICIENT_RESOURCES (-2)
#define STATUS_PROCEDURE_NOT_FOUND (-3)
#define STATUS_INVALID_DEVICE_STATE (-4)
#define STATUS_NO_TOKEN (-5)
#define STATUS_BUFFER_TOO_SMALL (-6)
#define STATUS_BUFFER_OVERFLOW (-7)
#define STATUS_INVALID_SID (-8)
#define STATUS_NAME_TOO_LONG (-9)
#define STATUS_INVALID_PARAMETER (-10)
#define STATUS_OBJECT_NAME_NOT_FOUND (-11)
#define STATUS_NO_MORE_ENTRIES (-12)
#define STATUS_DEVICE_BUSY (-13)
#define STATUS_ACCESS_DENIED (-14)
#define STATUS_NOT_IMPLEMENTED (-15)
#define STATUS_OBJECT_PATH_NOT_FOUND (-17)
#define STATUS_OBJECT_TYPE_MISMATCH (-18)
#define STATUS_INFO_LENGTH_MISMATCH (-19)
#define STATUS_OBJECT_NAME_INVALID (-20)
#define STATUS_OBJECT_PATH_SYNTAX_BAD (-21)
#define STATUS_OBJECT_PATH_INVALID (-22)
#define STATUS_KEY_DELETED (-23)
#define STATUS_FILE_CLOSED (-24)
#define STATUS_DEVICE_NOT_READY (-40)
#define NT_SUCCESS(s) ((s) >= 0)
#define FALSE 0
#define TRUE 1
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2
#define IO_NO_INCREMENT 0
#define SYNCHRONIZE 1
#define Executive 0
#define KernelMode 0
#define UserMode 1
#define WaitAny 0
#define NonPagedPool 0
#define PagedPool 1
#define FIELD_OFFSET offsetof
#define KEY_SET_VALUE 2
#define RTL_REGISTRY_USER 6
#include "htree.h"

typedef int NTSTATUS, BOOLEAN, *PBOOLEAN, KIRQL, KPROCESSOR_MODE, POOL_TYPE;
typedef NTSTATUS *PNTSTATUS;
typedef unsigned int ULONG, *PULONG, ACCESS_MASK;
typedef int32_t LONG;
typedef int64_t LONGLONG;
typedef unsigned short WCHAR, *PWSTR, *PWCHAR, USHORT;
typedef size_t SIZE_T;
typedef unsigned char UCHAR;
typedef char CHAR, *PSTR;
typedef WCHAR const *PCWSTR;
typedef unsigned char *PUCHAR;
typedef void VOID, *PVOID, *HANDLE, **PHANDLE, *POBJECT_ATTRIBUTES, *PCLIENT_ID;
typedef void *POBJECT_TYPE, *PACCESS_TOKEN, *PEPROCESS;
typedef union {
    LONGLONG QuadPart;
    struct { ULONG LowPart; LONG HighPart; };
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct {
    unsigned short Length, MaximumLength;
    PWSTR Buffer;
} UNICODE_STRING, *PUNICODE_STRING;
typedef void (*PKSTART_ROUTINE)(PVOID);

typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink, *Blink;
} LIST_ENTRY;
#define CONTAINING_RECORD(entry, type, field) ((type *)((char *)(entry) - offsetof(type, field)))
static void InitializeListHead(LIST_ENTRY *head) { head->Flink = head->Blink = head; }
static int IsListEmpty(const LIST_ENTRY *head) { return head->Flink == head; }
static void InsertTailList(LIST_ENTRY *head, LIST_ENTRY *entry)
{
    entry->Flink = head;
    entry->Blink = head->Blink;
    head->Blink->Flink = entry;
    head->Blink = entry;
}
static void RemoveEntryList(LIST_ENTRY *entry)
{
    entry->Blink->Flink = entry->Flink;
    entry->Flink->Blink = entry->Blink;
}

enum { NotificationEvent, SynchronizationEvent, Mutex };
typedef struct _FAKE_EVENT {
    int Kind, Signalled, Depth;
    void *Owner;
    ULONG Level;
    struct _FAKE_EVENT *OwnedNext;
} KEVENT, KMUTEX;
typedef struct {
    KEVENT Done;
    PKSTART_ROUTINE Start;
    void *Argument, *Process;
    KMUTEX *Owned;
    int Irql, Waits, WorkSignals;
    BOOLEAN RejectBlocking;
    int BlockedWaits;
} THREAD;
typedef pthread_mutex_t KSPIN_LOCK;
static _Thread_local THREAD *current;
static THREAD programThread, nodeWriter;
static int systemProcessId, program, token, withOption;
static PVOID PsInitialSystemProcess = &systemProcessId;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static atomic_int wrongIrql, absoluteWaits, relativeWaits, failures, failCreate;
static atomic_int refusalLogs, deadlineLogs, inlineLogs, shutdownInline, shutdownRan;
static atomic_int factoryMissingLogs, shutdownSkippedLogs, referenceLogs, referenceLogStatus;
static const char hostNewRefusal[] =
    "host: boot provider's request: admission unavailable for 120 s, refused\n";
static const char nodeRefusal[] =
    "host: node request while a host lock owner is outside, refused\n";
static const char treeRefusal[] =
    "host: PnP request while a host lock owner is outside, refused\n";
static const char admissionRefusal[] =
    "host: KMDF service call while a host lock owner is outside, admission busy\n";
static unsigned int hostNewRefusals, nodeRefusals, treeRefusals, admissionRefusals;
static atomic_int shutdownPnpSkips, shutdownNoJoinLogs;
static _Thread_local BOOLEAN raiseHosted;
static int raisedHosted;
static const char *kmdfLogFormat;
static unsigned int kmdfLogs, kmdfLoggedChars;
static NTSTATUS kmdfLoggedStatus;
static WCHAR kmdfLoggedService[96];
static atomic_int creates, allocations, failAllocation, failReference;
static _Atomic(THREAD *) shutdownThread, lastCreated, tokenThread;
static atomic_int zwCalls[DISPATCH_LEVEL + 1];
static atomic_int delayCreate, createReturned;
static KEVENT createGate, createEntered;
static KEVENT *factoryWork;
static _Atomic(PVOID) delayedArgument;
static atomic_int delayedFreed, mutexBugChecks;
static const long timeScale = 1000;
static atomic_int checks;
static atomic_int callbacksAllowed;
static NTSTATUS (*filter)(ULONG, PVOID);

#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("  FAIL %s\n", #c); } } while (0)

static void lock(void) { pthread_mutex_lock(&gate); }
static void unlock(void) { pthread_mutex_unlock(&gate); }
static void KeInitializeEvent(KEVENT *event, int kind, int signalled)
{
    *event = (KEVENT){ .Kind = kind, .Signalled = signalled };
}
static void KeInitializeMutex(KMUTEX *mutex, ULONG level)
{
    KeInitializeEvent(mutex, Mutex, TRUE);
    mutex->Level = level;
}
static void KeSetEvent(KEVENT *event, int increment, int wait)
{
    (void)increment;
    (void)wait;
    lock();
    event->Signalled = TRUE;
    if (event == factoryWork) ++current->WorkSignals;
    pthread_cond_broadcast(&changed);
    unlock();
}
static void KeReleaseMutex(KMUTEX *mutex, int wait)
{
    (void)wait;
    lock();
    if (mutex->Owner != current || --mutex->Depth < 0) abort();
    if (!mutex->Depth) {
        KMUTEX **link = &current->Owned;
        while (*link != mutex) link = &(*link)->OwnedNext;
        *link = mutex->OwnedNext;
        mutex->Owner = NULL;
        pthread_cond_broadcast(&changed);
    }
    unlock();
}
static void KeInitializeSpinLock(KSPIN_LOCK *spin) { pthread_mutex_init(spin, NULL); }
static void KeAcquireSpinLock(KSPIN_LOCK *spin, KIRQL *old)
{
    *old = current->Irql;
    pthread_mutex_lock(spin);
    current->Irql = DISPATCH_LEVEL;
}
static void KeReleaseSpinLock(KSPIN_LOCK *spin, KIRQL old)
{
    current->Irql = old;
    pthread_mutex_unlock(spin);
}

static struct timespec waitUntil(LONGLONG nanos)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    now.tv_sec += nanos / 1000000000;
    now.tv_nsec += nanos % 1000000000;
    if (now.tv_nsec >= 1000000000) {
        ++now.tv_sec;
        now.tv_nsec -= 1000000000;
    }
    return now;
}

static NTSTATUS KeWaitForMultipleObjects(ULONG count, PVOID *objects, int how,
    int reason, int mode, int alertable, PLARGE_INTEGER wait, void *blocks)
{
    struct timespec until;
    ULONG i;
    (void)how;
    (void)reason;
    (void)blocks;
    if (mode != KernelMode || alertable || current->Irql > APC_LEVEL) ++wrongIrql;
    if (wait) {
        if (wait->QuadPart > 0) {
            ++absoluteWaits;
            until = waitUntil(120000000);
        } else {
            ++relativeWaits;
            until = waitUntil(-wait->QuadPart * 100 / timeScale);
        }
    }
    lock();
    ++current->Waits;
    pthread_cond_broadcast(&changed);
    for (;;) {
        for (i = 0; i < count; ++i) {
            KEVENT *event = objects[i];
            if (event->Kind == Mutex) {
                if (event->Owner != current) {
                    KMUTEX *held;
                    for (held = current->Owned; held; held = held->OwnedNext) {
                        if (event->Level > held->Level) continue;
                        ++mutexBugChecks;
                        puts("  fake kernel: bug check 0xD");
                        unlock();
                        return STATUS_UNSUCCESSFUL;
                    }
                }
                if (event->Owner && event->Owner != current) continue;
                if (!event->Owner) {
                    event->Owner = current;
                    event->OwnedNext = current->Owned;
                    current->Owned = event;
                }
                ++event->Depth;
            } else {
                if (!event->Signalled) continue;
                if (event->Kind == SynchronizationEvent) event->Signalled = FALSE;
            }
            unlock();
            return i;
        }
        if (wait && !wait->QuadPart) {
            unlock();
            return STATUS_TIMEOUT;
        }
        if (current->RejectBlocking) {
            ++current->BlockedWaits;
            unlock();
            return STATUS_TIMEOUT;
        }
        if (wait) {
            if (pthread_cond_timedwait(&changed, &gate, &until)) {
                unlock();
                return STATUS_TIMEOUT;
            }
        } else pthread_cond_wait(&changed, &gate);
    }
}
static void (*_Atomic onSingleWait)(PVOID, PLARGE_INTEGER);
/* Set by a hook: that bounded wait reports its timeout without waiting. */
static atomic_int singleWaitTimesOut;
static NTSTATUS KeWaitForSingleObject(PVOID object, int reason, int mode,
    int alertable, PLARGE_INTEGER wait)
{
    void (*hook)(PVOID, PLARGE_INTEGER) = onSingleWait;
    if (hook) hook(object, wait);
    if (wait && atomic_exchange(&singleWaitTimesOut, 0)) return STATUS_TIMEOUT;
    return KeWaitForMultipleObjects(1, &object, WaitAny, reason, mode, alertable, wait, NULL);
}
static _Atomic LONGLONG tickAdvance;
/* A case can freeze the clock at one reading: only tickAdvance moves it. */
static atomic_int tickFrozen;
static _Atomic LONGLONG frozenTick;
static void KeQueryTickCount(PLARGE_INTEGER tick)
{
    struct timespec now;
    if (tickFrozen) {
        tick->QuadPart = frozenTick + tickAdvance;
        return;
    }
    clock_gettime(CLOCK_MONOTONIC, &now);
    tick->QuadPart = (LONGLONG)now.tv_sec * 10000000 + now.tv_nsec / 100 + tickAdvance;
}
static void freezeTick(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    frozenTick = (LONGLONG)now.tv_sec * 10000000 + now.tv_nsec / 100;
    tickFrozen = 1;
}
static ULONG KeQueryTimeIncrement(void) { return timeScale; }
static void KeQuerySystemTime(PLARGE_INTEGER tick) { tick->QuadPart = INT64_C(20000000000000); }
static KIRQL KeGetCurrentIrql(void) { return current->Irql; }
static PVOID KeGetCurrentThread(void) { return current; }
static PVOID IoGetCurrentProcess(void) { return current->Process; }

enum { ThreadHandle, KeyHandle, ThreadObject, ProcessObject, TokenHandle, HandleKinds };
typedef struct {
    void *Process;
    int Kind, Closes, BadClose;
    PVOID RegistryKey;
} FAKE_HANDLE;
static FAKE_HANDLE handles[1024];
static unsigned int handleCount;

static void recordZw(void)
{
    ++zwCalls[current->Irql];
}

static HANDLE openHandle(int kind)
{
    FAKE_HANDLE *h;
    recordZw();
    lock();
    if (handleCount == sizeof(handles) / sizeof(handles[0])) abort();
    h = &handles[handleCount++];
    *h = (FAKE_HANDLE){ .Process = current->Process, .Kind = kind };
    unlock();
    return h;
}
static NTSTATUS ZwClose(HANDLE handle)
{
    FAKE_HANDLE *h = handle;
    recordZw();
    lock();
    ++h->Closes;
    h->BadClose |= current->Process != &systemProcessId;
    unlock();
    return STATUS_SUCCESS;
}
static unsigned int handleViolations(unsigned int first, int kind)
{
    unsigned int i, violations = 0;
    lock();
    for (i = first; i < handleCount; ++i) {
        FAKE_HANDLE *h = &handles[i];
        if (kind != HandleKinds && h->Kind != kind) continue;
        if (h->Process != &systemProcessId || h->BadClose || h->Closes != 1) ++violations;
    }
    unlock();
    return violations;
}
static unsigned int handleKindCount(unsigned int first, int kind)
{
    unsigned int i, count = 0;
    lock();
    for (i = first; i < handleCount; ++i)
        if (handles[i].Kind == kind) ++count;
    unlock();
    return count;
}
static unsigned int handleMark(void)
{
    unsigned int first;
    lock();
    first = handleCount;
    unlock();
    return first;
}

static void PsTerminateSystemThread(NTSTATUS status)
{
    (void)status;
    KeSetEvent(&current->Done, 0, 0);
    pthread_exit(NULL);
}
static void *startThread(void *context)
{
    current = context;
    current->Start(current->Argument);
    PsTerminateSystemThread(STATUS_SUCCESS);
    return NULL;
}
static NTSTATUS createThread(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs,
    HANDLE process, PCLIENT_ID client, PKSTART_ROUTINE start, PVOID argument)
{
    static THREAD threads[512];
    static atomic_uint count;
    unsigned int index;
    THREAD *thread;
    pthread_t id;
    (void)access; (void)attrs; (void)process; (void)client;
    ++creates;
    if (current->Irql != PASSIVE_LEVEL) ++wrongIrql;
    if (failCreate) return STATUS_UNSUCCESSFUL;
    if (atomic_exchange(&delayCreate, 0)) {
        delayedArgument = argument;
        KeSetEvent(&createEntered, 0, 0);
        KeWaitForSingleObject(&createGate, Executive, KernelMode, FALSE, NULL);
        createReturned = TRUE;
    }
    index = atomic_fetch_add(&count, 1);
    if (index >= sizeof(threads) / sizeof(threads[0])) abort();
    thread = &threads[index];
    KeInitializeEvent(&thread->Done, NotificationEvent, FALSE);
    lastCreated = thread;
    thread->Start = start;
    thread->Argument = argument;
    thread->Process = &systemProcessId;
    *handle = openHandle(ThreadHandle);
    if (pthread_create(&id, NULL, startThread, thread)) abort();
    pthread_detach(id);
    return STATUS_SUCCESS;
}

static NTSTATUS ObReferenceObjectByPointer(PVOID object, ULONG access, PVOID type, int mode)
{
    (void)access; (void)type; (void)mode;
    if (object == current && atomic_exchange(&failReference, 0))
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}
static unsigned int keyReferences, keyDereferences, badRegistryContext;
static BOOLEAN isRegistryKeyObject(PVOID object);
static NTSTATUS keyReferenceStatus;
static void recordRegistryOperation(void)
{
    if (current->Process != PsInitialSystemProcess || current->Irql != PASSIVE_LEVEL)
        ++badRegistryContext;
}
static NTSTATUS ObReferenceObjectByHandle(HANDLE handle, ULONG access, PVOID type,
    int mode, PVOID *object, PVOID information)
{
    FAKE_HANDLE *entry = handle;
    (void)information;
    if (entry->Kind == KeyHandle && entry->RegistryKey) {
        recordRegistryOperation();
        if (access || type || mode != KernelMode || entry->Closes) return STATUS_INVALID_PARAMETER;
        if (keyReferenceStatus != STATUS_SUCCESS) return keyReferenceStatus;
        ++keyReferences;
        *object = entry->RegistryKey;
    } else *object = &token;
    return STATUS_SUCCESS;
}
static int winUsbFile, winUsbDereferences;
static BOOLEAN probeMarkedAtRelease(void);
static void ObDereferenceObject(PVOID object)
{
    if (object == &winUsbFile) {
        CHECK(probeMarkedAtRelease());
        ++winUsbDereferences;
    }
    if (isRegistryKeyObject(object)) {
        recordRegistryOperation();
        ++keyDereferences;
    }
}
static NTSTATUS openByPointer(PVOID object, ULONG flags, PVOID state, ACCESS_MASK access,
    POBJECT_TYPE type, KPROCESSOR_MODE mode, PHANDLE handle)
{
    (void)flags; (void)state; (void)access; (void)type; (void)mode;
    *handle = openHandle(object == &program || object == &systemProcessId ? ProcessObject : ThreadObject);
    return STATUS_SUCCESS;
}
static NTSTATUS openThreadToken(HANDLE thread, ACCESS_MASK access, BOOLEAN self, PHANDLE result)
{
    (void)thread; (void)access; (void)self; (void)result;
    recordZw();
    tokenThread = current;
    return STATUS_NO_TOKEN;
}
static NTSTATUS openProcessToken(HANDLE process, ACCESS_MASK access, PHANDLE result)
{
    (void)process; (void)access;
    *result = openHandle(TokenHandle);
    return STATUS_SUCCESS;
}
typedef struct { PVOID Sid; ULONG Attributes; } FAKE_TOKEN_USER;
static NTSTATUS queryTokenHandle(HANDLE handle, ULONG kind, PVOID buffer, ULONG bytes, PULONG used)
{
    FAKE_TOKEN_USER *user = buffer;
    (void)handle; (void)kind;
    if (handle) recordZw();
    *used = sizeof(*user);
    if (bytes < *used) return STATUS_BUFFER_TOO_SMALL;
    user->Sid = &token;
    return STATUS_SUCCESS;
}
static NTSTATUS queryTokenObject(PVOID object, ULONG kind, PVOID *buffer)
{
    ULONG used;
    (void)object;
    *buffer = malloc(sizeof(FAKE_TOKEN_USER));
    return queryTokenHandle(NULL, kind, *buffer, sizeof(FAKE_TOKEN_USER), &used);
}
static NTSTATUS convertSid(PUNICODE_STRING text, PVOID sid, BOOLEAN allocate)
{
    static WCHAR sidText[] = { 'S', '-', '1', 0 };
    (void)sid;
    (void)allocate;
    text->Buffer = sidText;
    text->Length = 3 * sizeof(WCHAR);
    return STATUS_SUCCESS;
}
static void freeText(PUNICODE_STRING text) { (void)text; }
static unsigned int nativeLoads, nativeUnloads;
static PUNICODE_STRING callerArgument;
static WCHAR nativeExpectedBuffer[0x7fff];
static USHORT nativeExpectedLength;
static BOOLEAN nativeOriginalPath, nativeSeparateBuffer, nativeSameContents;
static void checkNativeAdmission(void);
static void (*nativeCallCheck)(void);
static NTSTATUS nativeLoadStatus = STATUS_SUCCESS, nativeUnloadStatus = STATUS_SUCCESS;
static _Thread_local NTSTATUS simulatedNativeException;
static NTSTATUS raisedNativeCode;
static THREAD *nativeRaiseThread, *expectedRaiseAdmissionOwner;
static PVOID nativeRaisedPath;
static BOOLEAN nativeRaisedPathFreed;
static void checkNativeRaiseCleanup(void);

static void fakeRaiseStatus(NTSTATUS code)
{
    checkNativeRaiseCleanup();
    raisedNativeCode = code;
    nativeRaiseThread = current;
}
static void recordNativePath(PUNICODE_STRING path)
{
    checkNativeAdmission();
    nativeOriginalPath = (path == callerArgument);
    if (!nativeOriginalPath) CHECK(current->Irql == PASSIVE_LEVEL);
    if (nativeCallCheck) nativeCallCheck();
    if (simulatedNativeException != STATUS_SUCCESS) {
        nativeRaisedPath = path->Buffer;
        nativeRaisedPathFreed = FALSE;
    }
    if (nativeExpectedLength) {
        nativeSeparateBuffer = path && path->Buffer != callerArgument->Buffer;
        nativeSameContents = path && path->Length == nativeExpectedLength &&
            !memcmp(path->Buffer, nativeExpectedBuffer, nativeExpectedLength);
    }
}
static NTSTATUS nativeLoadDriver(PUNICODE_STRING path)
{
    ++nativeLoads;
    recordNativePath(path);
    return path && path->Length == 0xfffe ? STATUS_OBJECT_NAME_INVALID : nativeLoadStatus;
}
static NTSTATUS nativeUnloadDriver(PUNICODE_STRING path)
{
    ++nativeUnloads;
    recordNativePath(path);
    return path && path->Length == 0xfffe ? STATUS_OBJECT_NAME_INVALID : nativeUnloadStatus;
}

static NTSTATUS queryKeyObjectName(PVOID object, PVOID data, ULONG capacity, PULONG used);
static BOOLEAN noObjectNameExport;
/* Present, so securityInSystem takes the ZwQuerySecurityObject route; the
 * cases here never query a descriptor. */
static NTSTATUS zwQuerySecurityObject(void) { abort(); }
static void *WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "ObQueryNameString")) return noObjectNameExport ? NULL : queryKeyObjectName;
    if (!strcmp(name, "ZwLoadDriver")) return nativeLoadDriver;
    if (!strcmp(name, "ZwUnloadDriver")) return nativeUnloadDriver;
    if (!strcmp(name, "ExRaiseStatus")) return fakeRaiseStatus;
    if (!strcmp(name, "PsCreateSystemThread")) return createThread;
    if (!strcmp(name, "ObOpenObjectByPointer")) return openByPointer;
    if (!strcmp(name, "ZwOpenThreadToken")) return openThreadToken;
    if (!strcmp(name, "ZwOpenProcessToken")) return openProcessToken;
    if (!strcmp(name, "ZwQueryInformationToken")) return queryTokenHandle;
    if (!strcmp(name, "SeQueryInformationToken")) return queryTokenObject;
    if (!strcmp(name, "RtlConvertSidToUnicodeString")) return convertSid;
    if (!strcmp(name, "RtlFreeUnicodeString")) return freeText;
    if (!strcmp(name, "ZwQuerySecurityObject")) return zwQuerySecurityObject;
    abort();
}
static void *WhAlloc(POOL_TYPE pool, size_t bytes)
{
    (void)pool;
    ++allocations;
    return failAllocation ? NULL : calloc(1, bytes);
}
static atomic_int whFrees;
/* Run before a free (a case's pause). */
static void (*_Atomic onFree)(void *p);
static void WhFree(void *p)
{
    void (*hook)(void *) = onFree;
    if (hook) hook(p);
    ++whFrees;
    /* A read after the free sees no stale value. */
    if (p) memset(p, 0xdd, malloc_usable_size(p));
    PVOID tracked = p;
    if (atomic_compare_exchange_strong(&delayedArgument, &tracked, NULL)) delayedFreed = TRUE;
    if (p && p == nativeRaisedPath) {
        nativeRaisedPath = NULL;
        nativeRaisedPathFreed = TRUE;
    }
    free(p);
}
static void (*logHook)(const char *format);
static void WhLog(const char *format, ...)
{
    if (logHook) logHook(format);
    if (strstr(format, "refused above APC_LEVEL")) ++refusalLogs;
    if (strstr(format, "not done in 120 s")) ++deadlineLogs;
    if (strstr(format, "cannot apply the 120 s bound")) ++inlineLogs;
    if (strstr(format, "hosted shutdown handlers were not called")) ++shutdownSkippedLogs;
    if (strstr(format, "PnP lock busy for 10 s")) ++shutdownPnpSkips;
    if (strstr(format, "starting shutdown work without waiting")) ++shutdownNoJoinLogs;
    if (strstr(format, "cannot reference System call thread")) {
        va_list args;
        va_start(args, format);
        referenceLogStatus = va_arg(args, NTSTATUS);
        va_end(args);
        ++referenceLogs;
    }
    if (strstr(format, "factory unavailable")) ++factoryMissingLogs;
    if (!strcmp(format, hostNewRefusal)) ++hostNewRefusals;
    if (!strcmp(format, nodeRefusal)) ++nodeRefusals;
    if (!strcmp(format, treeRefusal)) ++treeRefusals;
    if (!strcmp(format, admissionRefusal)) {
        ++admissionRefusals;
        return;
    }
    if (strstr(format, "KMDF service") || strstr(format, "KMDF library") ||
        strstr(format, "host: control set link")) {
        va_list args;
        ++kmdfLogs;
        kmdfLogFormat = format;
        va_start(args, format);
        if (strstr(format, "%08x")) kmdfLoggedStatus = va_arg(args, NTSTATUS);
        if (strstr(format, "%S")) {
            PCWSTR service = va_arg(args, PCWSTR);
            size_t i = 0;
            while (i + 1 < sizeof(kmdfLoggedService) / sizeof(WCHAR) && service[i]) {
                kmdfLoggedService[i] = service[i];
                ++i;
            }
            kmdfLoggedService[i] = 0;
        }
        if (strstr(format, "%u characters")) kmdfLoggedChars = va_arg(args, unsigned);
        va_end(args);
    }
}

static ULONG WhNtVersion;
static void *WhXpVerifyVersionFallback(void) { return &withOption; }
#define WhStrICmp strcmp
static PVOID regAlloc(size_t bytes) { return malloc(bytes); }
#define regFree free
#define ExFreePool free
#define regCopy memcpy
static PVOID regUserSid(PVOID user) { return ((FAKE_TOKEN_USER *)user)->Sid; }
static void regFreeText(PUNICODE_STRING text) { freeText(text); }
static NTSTATUS regConvertSid(PUNICODE_STRING text, PVOID sid) { return convertSid(text, sid, TRUE); }
static BOOLEAN regIsSystem(void) { return IoGetCurrentProcess() == PsInitialSystemProcess; }
#include "wdmregroot.h"

static NTSTATUS regNotify(ULONG kind, PVOID information)
{
    return filter(kind, information);
}
#define __try if (1)
#define __finally if (1)
/* The host compiler has no SEH. A native stub can make the worker's
 * handler run, and the fake raise routine records the caller-side raise. */
#define __except(condition) if (simulatedNativeException)
static NTSTATUS GetExceptionCode(void)
{
    NTSTATUS code = simulatedNativeException;
    simulatedNativeException = STATUS_SUCCESS;
    return code;
}
typedef int KWAIT_REASON, CCHAR;
typedef THREAD *PKTHREAD;
typedef KEVENT *PKEVENT;
typedef void *PDRIVER_OBJECT;
typedef struct _DEVICE_OBJECT {
    struct _DEVICE_OBJECT *AttachedDevice;
    CCHAR StackSize;
    PVOID DeviceExtension;
} DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef uintptr_t ULONG_PTR;
typedef struct _IRP {
    KPROCESSOR_MODE RequestorMode;
    signed char CurrentLocation;
    NTSTATUS (*Completion)(PDEVICE_OBJECT, struct _IRP *, PVOID);
    PVOID CompletionContext;
    struct { PVOID SystemBuffer; } AssociatedIrp;
    struct { ULONG_PTR Information; NTSTATUS Status; } IoStatus;
    atomic_int Freed;
} IRP, *PIRP;

static KSPIN_LOCK WhGlobalLock = PTHREAD_MUTEX_INITIALIZER;
static KEVENT pnpMutex;
static BOOLEAN WhPnpHeldByMe(void);
static void WhPnpUnlock(void);
static NTSTATUS IoCallDriver(PDEVICE_OBJECT device, PIRP irp);
static void IoCompleteRequest(PIRP irp, CCHAR boost) { (void)irp; (void)boost; }
typedef NTSTATUS (NTAPI *WH_WAIT_HANDLE)(HANDLE, BOOLEAN, PLARGE_INTEGER);
typedef struct WH_DEADLINE {
    ULONG Start;
    LONGLONG Interval;
    BOOLEAN TryPnp;
    ULONG Phase;
} WH_DEADLINE;
PLARGE_INTEGER WhDeadlineWait(const WH_DEADLINE *deadline, PLARGE_INTEGER relative, BOOLEAN *expired);
/* host.h's deferred start phases (hdefer.h), for the production lock and
 * USB code; WhDeferredWake is an earlier revision's. */
#include "hdefer.h"
void WhDeferredWake(ULONG phases);
void WhDeferredWant(ULONG phase, ULONG resource);
void WhDeferredGot(ULONG phase, ULONG resource);
void WhDeferredRelease(ULONG resource);
/* The retry's cached WINUSB answer's flag, by revision. */
#define WINUSB_KNOWN_SEQ lastWinUsbAnswer.Known
#define WINUSB_KNOWN_OLD lastWinUsbKnown
#include "systhread-locks.h"
struct WH_NODE;                        /* stateQueryReady's prototype, defined below */
#include "systhread-pnp-lock.h"
/* Run by an unlock between the signal and the release (a case's pause). */
static void (*_Atomic unlockBetween)(void);
static void WhPnpUnlock(void)
{
    void (*between)(void) = unlockBetween;
    pnpOwner = NULL;
    KeSetEvent(&pnpMutex, IO_NO_INCREMENT, FALSE);
    if (between) between();
#if defined(HAVE_PNP_RELEASE)
    WhDeferredRelease(WH_WAIT_PNP);
#elif defined(HAVE_PNP_WAKE)
    pnpReleaseWake();
#endif
}

#define STATUS_PENDING 0x103
#define STATUS_MORE_PROCESSING_REQUIRED (-25)
static void IoSetCompletionRoutine(PIRP irp, NTSTATUS (*complete)(PDEVICE_OBJECT, PIRP, PVOID),
    PVOID context, BOOLEAN success, BOOLEAN error, BOOLEAN cancelled)
{
    (void)success; (void)error; (void)cancelled;
    irp->Completion = complete;
    irp->CompletionContext = context;
}

typedef struct {
    PKSTART_ROUTINE Routine;
    PVOID Context;
} WORK_QUEUE_ITEM;
#define CriticalWorkQueue 0
static void ExInitializeWorkItem(WORK_QUEUE_ITEM *item, PKSTART_ROUTINE routine, PVOID context)
{
    item->Routine = routine;
    item->Context = context;
}
/* Work items finished, so a case can join one; and the last one queued. */
static atomic_int workItemsDone;
static void *_Atomic lastQueuedItem;
static VOID NTAPI runWorkItem(PVOID context)
{
    WORK_QUEUE_ITEM item = *(WORK_QUEUE_ITEM *)context;
    item.Routine(item.Context);
    ++workItemsDone;
}
/* A case can hold the next queued work item back, as a busy queue does,
 * and let it run later. */
static atomic_int holdNextWorkItem;
static WORK_QUEUE_ITEM *_Atomic heldWorkItem;
static void runQueuedItem(WORK_QUEUE_ITEM *item)
{
    HANDLE thread;
    if (createThread(&thread, SYNCHRONIZE, NULL, NULL, NULL,
        runWorkItem, item) != STATUS_SUCCESS) abort();
    ZwClose(thread);
}
static void ExQueueWorkItem(WORK_QUEUE_ITEM *item, int queue)
{
    (void)queue;
    lastQueuedItem = item;
    if (atomic_exchange(&holdNextWorkItem, 0)) {
        heldWorkItem = item;
        return;
    }
    runQueuedItem(item);
}
static void runHeldWorkItem(void)
{
    WORK_QUEUE_ITEM *item = atomic_exchange(&heldWorkItem, NULL);
    if (item) runQueuedItem(item);
}
/* The resolver's MmProbeAndLockProcessPages gate; no case imports it. */
static BOOLEAN WhProcessProbeAvailable(void) { return TRUE; }
#define WhInterlockedAdd(p, v) __atomic_add_fetch((p), (v), __ATOMIC_SEQ_CST)
#include "systhread-production.h"

static NTSTATUS ntRegPath(ULONG relative, PCWSTR path, ULONG extra, POOL_TYPE pool,
    PWSTR *result, PULONG bytes)
{
    char root[64];
    (void)path; (void)pool;
    if (relative == RTL_REGISTRY_USER) {
        NTSTATUS status = ntRegUserRoot(root, sizeof(root));
        if (!NT_SUCCESS(status)) return status;
        if (strcmp(root, "\\Registry\\User\\.Default")) return STATUS_INVALID_PARAMETER;
    }
    *bytes = sizeof(ULONG);
    *result = calloc(1, *bytes + extra);
    return STATUS_SUCCESS;
}
static NTSTATUS regString(PCWSTR value, PUNICODE_STRING name)
{
    name->Length = sizeof(WCHAR);
    name->Buffer = (PWSTR)value;
    return STATUS_SUCCESS;
}
static POOL_TYPE regPassivePool(void) { return NonPagedPool; }
#define regAllocPool WhAlloc
#define RTL_REGISTRY_HANDLE 0x40000000u
static NTSTATUS ntRegOpenPath(PCWSTR path, BOOLEAN create, ACCESS_MASK access, PHANDLE key)
{
    (void)path; (void)create; (void)access;
    *key = openHandle(KeyHandle);
    return STATUS_SUCCESS;
}
static NTSTATUS regZwSetValueKey(HANDLE key, PUNICODE_STRING value, ULONG title,
    ULONG type, PVOID data, ULONG bytes)
{
    (void)key; (void)title; (void)type; (void)data; (void)bytes;
    recordZw();
    return callbacksAllowed ? regNotifyFromWrapper(1, value) : STATUS_SUCCESS;
}
static NTSTATUS regZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    (void)key; (void)name;
    recordZw();
    return STATUS_SUCCESS;
}
static void regClose(HANDLE key) { ZwClose(key); }
#include "systhread-regchange.h"

#include "h600pure.h"

#define WH_MAX_NAME 64
#define REG_SZ 1
#define REG_DWORD 4
#define REG_LINK 6
#define REG_EXPAND_SZ 2
#define KeyBasicInformation 0
#define WH_UNLOAD_UNMAPPED 0
#define WH_UNLOAD_RELOADING 1
#define WH_UNLOAD_RESIDENT 2
#define STATUS_IMAGE_ALREADY_LOADED (-16)
#define WhCopy memcpy

typedef struct {
    ULONG NameLength;
    WCHAR Name[1];
} KEY_BASIC_INFORMATION;

typedef struct { int Phase; } UNLOAD_STATE;
typedef struct _WH_DRIVER {
    WCHAR Service[WH_MAX_NAME];
    UNICODE_STRING RegistryPath, DriverName;
    BOOLEAN KmdfLibrary, Ready, ReloadRequested;
    NTSTATUS Status;
    UNLOAD_STATE Unload;
    PVOID HardwareIds;
    volatile long BootScsiPort;
    struct _WH_DRIVER *Next;
} WH_DRIVER;

static ULONG WhSystemLevel = WH_LEVEL_600;
static BOOLEAN WhApproximate600 = TRUE;
typedef struct { PVOID FsContext; } FILE_OBJECT, *PFILE_OBJECT;
typedef union { int SystemState, DeviceState; } POWER_STATE;
typedef struct {
    PFILE_OBJECT FileObject;
    struct {
        struct { ULONG InputBufferLength, OutputBufferLength; } DeviceIoControl;
        struct { PVOID Argument1, Argument2; } Others;
        struct { int Type; POWER_STATE State; int ShutdownType; } Power;
    } Parameters;
    UCHAR MajorFunction, MinorFunction;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
#include "hcontrol.h"
static PFILE_OBJECT kmdfRegistryFile;
static ULONG kmdfNativeCalls;
static void checkNativeRaiseCleanup(void)
{
    CHECK(kmdfNativeCalls == 0 && hostLockOutside == 0);
    CHECK(hostNewOwner == expectedRaiseAdmissionOwner);
    CHECK(hostNewLock.Signalled == (expectedRaiseAdmissionOwner == NULL));
    CHECK(nativeRaisedPathFreed && !nativeRaisedPath);
}

static WH_DRIVER *WhDrivers;
static unsigned int kmdfLoads, kmdfUnloads;
static BOOLEAN checkNativeLock;
static NTSTATUS (*kmdfDriverEntry)(void);
static void (*kmdfFailedEntryRundown)(void);

static void checkNativeAdmission(void)
{
    LARGE_INTEGER zero = { .QuadPart = 0 };
    NTSTATUS status;
    if (!checkNativeLock) return;
    CHECK(hostNewLock.Signalled && !hostNewOwner);
    status = KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero);
    CHECK(status == STATUS_SUCCESS);
    if (status == STATUS_SUCCESS)
        KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}
static NTSTATUS versionsOpenStatus, versionOpenStatus, versionQueryStatus, enumerateStatus;
static NTSTATUS callerOpenStatus, libraryOpenStatus, objectNameStatus, basicNameStatus;
static ULONG serviceType = REG_SZ;
static int serviceByteDelta;
static unsigned int callerOpens, versionsOpens, libraryOpens;
static unsigned int emptyComponentOpens, unknownOpens;
static unsigned int enumeratedMajors = 1;
static BOOLEAN openingCaller, changeCallerBuffer;
static const WCHAR kmdfCurrentPath[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WdfProbe";
static const WCHAR kmdfObjectName[] = L"\\REGISTRY\\MACHINE\\SYSTEM\\ControlSet001\\Services\\WdfProbe";
static const WCHAR kmdfNumberedPath[] = L"\\registry\\machine\\system\\CONTROLSET001\\services\\wdfprobe\\";
static const WCHAR kmdfInactivePath[] = L"\\Registry\\Machine\\System\\ControlSet002\\Services\\WdfProbe";
static const WCHAR kmdfClonePath[] = L"\\Registry\\Machine\\System\\Clone\\Services\\WdfProbe";
static const WCHAR kmdfAliasPath[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Alias";
static const WCHAR kmdfOutsideAliasPath[] = L"\\Registry\\Machine\\Software\\WdfAlias";
static const WCHAR kmdfOtherPath[] = L"\\Registry\\Machine\\System\\ControlSet002\\Services\\OtherProbe";
static const WCHAR kmdfSlashPath[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Wdf/Probe";
static const WCHAR kmdfLongAlias[] = L"\\Registry\\Machine\\Software\\"
    L"ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZ"
    L"ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZ\\WdfAlias";
static const WCHAR kmdfInactiveAlias[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\InactiveAlias";
static const WCHAR kmdfService[] = L"WdfProbe";
static const WCHAR kmdfOwnPath[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WkWdf01000";
static const WCHAR kmdfOwnFolded[] = L"\\REGISTRY\\machine\\SYSTEM\\currentcontrolset\\SERVICES\\wkwdf01000";
static const WCHAR kmdfOwnObjectName[] = L"\\REGISTRY\\MACHINE\\SYSTEM\\ControlSet001\\Services\\WkWdf01000";
static const WCHAR kmdfOwnService[] = L"WkWdf01000";
static const WCHAR kmdfSlashService[] = L"Wdf/Probe";
static const WCHAR kmdfLongService[] =
    L"ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQR";
static WCHAR kmdfLongServicePath[160];
static WCHAR kmdfMaximumPath[0x7fff + 1];
static PCWSTR versionService = kmdfService, nextVersionService = kmdfService;
typedef struct { PCWSTR ObjectName, BasicName; } REGISTRY_KEY;
static REGISTRY_KEY activeKey = { kmdfObjectName, kmdfService };
static REGISTRY_KEY inactiveKey = { kmdfInactivePath, kmdfService };
static REGISTRY_KEY cloneKey = { kmdfClonePath, kmdfService };
static REGISTRY_KEY otherKey = { kmdfOtherPath, L"OtherProbe" };
static REGISTRY_KEY slashKey = { kmdfSlashPath, kmdfSlashService };
static REGISTRY_KEY longKey = { kmdfLongServicePath, kmdfLongService };
static REGISTRY_KEY ownKey = { kmdfOwnObjectName, kmdfOwnService };
static REGISTRY_KEY versionsKey, versionKeys[2];
static REGISTRY_KEY *imageOverrideKey;
static unsigned imageQueries;

static BOOLEAN isRegistryKeyObject(PVOID object)
{
    return object == &activeKey || object == &inactiveKey || object == &cloneKey ||
        object == &otherKey || object == &slashKey || object == &longKey || object == &ownKey;
}

static WCHAR RtlUpcaseUnicodeChar(WCHAR c) { return c == 0x017f ? 'S' : Wh600FoldServiceChar(c); }

static size_t WhWcsLen(PCWSTR text)
{
    size_t length = 0;
    while (text[length]) ++length;
    return length;
}
static void WhWcsCopy(PWSTR out, PCWSTR text, size_t capacity)
{
    size_t i = 0;
    if (!capacity) return;
    while (text && text[i] && i + 1 < capacity) { out[i] = text[i]; ++i; }
    out[i] = 0;
}
static void WhWcsAppend(PWSTR out, PCWSTR text, size_t capacity)
{
    size_t n = WhWcsLen(out);
    WhWcsCopy(out + n, text, capacity - n);
}
static void RtlInitUnicodeString(PUNICODE_STRING string, PCWSTR text)
{
    string->Buffer = (PWSTR)text;
    string->Length = WhWcsLen(text) * sizeof(WCHAR);
    string->MaximumLength = string->Length == 0xfffe ? 0xfffe : string->Length + sizeof(WCHAR);
}
static BOOLEAN countedNameMatches(PCWSTR name, size_t chars, PCWSTR spelling)
{
    size_t i;
    if (chars != WhWcsLen(spelling)) return FALSE;
    for (i = 0; i < chars; ++i)
        if (RtlUpcaseUnicodeChar(name[i]) != RtlUpcaseUnicodeChar(spelling[i])) return FALSE;
    return TRUE;
}

static NTSTATUS fakeOpenRegistryKey(PHANDLE handle, PUNICODE_STRING name)
{
    static const struct { PCWSTR Spelling; REGISTRY_KEY *Key; } spellings[] = {
        { kmdfCurrentPath, &activeKey }, { kmdfObjectName, &activeKey },
        { kmdfAliasPath, &activeKey }, { kmdfOutsideAliasPath, &activeKey },
        { kmdfLongAlias, &activeKey }, { kmdfMaximumPath, &activeKey },
        { kmdfInactivePath, &inactiveKey }, { kmdfInactiveAlias, &inactiveKey }, { kmdfClonePath, &cloneKey },
        { kmdfOtherPath, &otherKey }, { kmdfSlashPath, &slashKey },
        { kmdfLongServicePath, &longKey },
        { kmdfOwnPath, &ownKey }, { kmdfOwnObjectName, &ownKey }
    };
    size_t i, chars = name->Length / sizeof(WCHAR);
    recordRegistryOperation();
    recordZw();
    if (openingCaller) {
        openingCaller = FALSE;
        ++callerOpens;
        CHECK(name != callerArgument && name->Buffer != callerArgument->Buffer);
        CHECK(name->Length == callerArgument->Length &&
            !memcmp(name->Buffer, callerArgument->Buffer, name->Length));
        if (changeCallerBuffer) callerArgument->Buffer[0] = 'X';
        if (callerOpenStatus != STATUS_SUCCESS) return callerOpenStatus;
    } else {
        ++libraryOpens;
        if (libraryOpenStatus != STATUS_SUCCESS) return libraryOpenStatus;
        if (countedNameMatches(name->Buffer, chars,
            L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\InvalidName"))
            return STATUS_OBJECT_NAME_INVALID;
    }
    if (name->Length == 0xfffe || !name->Length || name->Length % sizeof(WCHAR))
        return STATUS_OBJECT_NAME_INVALID;
    for (i = 1; i < chars; ++i) {
        if (name->Buffer[i] == '\\' && name->Buffer[i - 1] == '\\') {
            ++emptyComponentOpens;
            return STATUS_INVALID_PARAMETER;
        }
    }
    if (chars && name->Buffer[chars - 1] == '\\') --chars;
    for (i = 0; i < sizeof(spellings) / sizeof(spellings[0]); ++i) {
        if (countedNameMatches(name->Buffer, chars, spellings[i].Spelling)) {
            FAKE_HANDLE *entry = openHandle(KeyHandle);
            entry->RegistryKey = spellings[i].Key;
            *handle = entry;
            return STATUS_SUCCESS;
        }
    }
    ++unknownOpens;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS WhOpenKey(PHANDLE handle, HANDLE parent, PCWSTR name, BOOLEAN create)
{
    static const WCHAR versions[] =
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions";
    REGISTRY_KEY *key;
    NTSTATUS status;
    FAKE_HANDLE *entry;
    (void)create;
    recordRegistryOperation();
    recordZw();
    if (parent) {
        if (((FAKE_HANDLE *)parent)->RegistryKey != &versionsKey ||
            (name[0] != '1' && name[0] != '2') || name[1]) return STATUS_INVALID_PARAMETER;
        key = &versionKeys[name[0] - '1'];
        status = versionOpenStatus;
    } else if (countedNameMatches(name, WhWcsLen(name), versions)) {
        ++versionsOpens;
        key = &versionsKey;
        status = versionsOpenStatus;
    } else {
        UNICODE_STRING path;
        RtlInitUnicodeString(&path, name);
        return fakeOpenRegistryKey(handle, &path);
    }
    if (status != STATUS_SUCCESS) return status;
    entry = openHandle(KeyHandle);
    entry->RegistryKey = key;
    *handle = entry;
    return STATUS_SUCCESS;
}

static NTSTATUS queryKeyObjectName(PVOID object, PVOID data, ULONG capacity, PULONG used)
{
    REGISTRY_KEY *key = object;
    PUNICODE_STRING name = data;
    ULONG length = WhWcsLen(key->ObjectName) * sizeof(WCHAR);
    recordRegistryOperation();
    if (objectNameStatus != STATUS_SUCCESS) return objectNameStatus;
    *used = sizeof(*name) + length + sizeof(WCHAR);
    if (capacity < *used) return STATUS_INFO_LENGTH_MISMATCH;
    name->Length = length;
    name->MaximumLength = length + sizeof(WCHAR);
    name->Buffer = (PWCHAR)(name + 1);
    memcpy(name->Buffer, key->ObjectName, name->MaximumLength);
    return STATUS_SUCCESS;
}

static NTSTATUS ZwQueryKey(HANDLE handle, ULONG kind, KEY_BASIC_INFORMATION *info,
    ULONG capacity, PULONG used)
{
    REGISTRY_KEY *key = ((FAKE_HANDLE *)handle)->RegistryKey;
    ULONG length = WhWcsLen(key->BasicName) * sizeof(WCHAR);
    (void)kind;
    recordRegistryOperation();
    recordZw();
    if (basicNameStatus != STATUS_SUCCESS) return basicNameStatus;
    *used = FIELD_OFFSET(KEY_BASIC_INFORMATION, Name) + length;
    if (capacity < *used) return STATUS_BUFFER_TOO_SMALL;
    info->NameLength = length;
    memcpy(info->Name, key->BasicName, length);
    return STATUS_SUCCESS;
}

static NTSTATUS ZwEnumerateKey(HANDLE key, ULONG index, ULONG kind,
    KEY_BASIC_INFORMATION *info, ULONG capacity, PULONG used)
{
    (void)key; (void)kind; (void)capacity; (void)used;
    recordRegistryOperation();
    recordZw();
    if (index == 1 && enumerateStatus != STATUS_SUCCESS) return enumerateStatus;
    if (index > enumeratedMajors) return STATUS_NO_MORE_ENTRIES;
    info->NameLength = sizeof(WCHAR);
    info->Name[0] = index ? '0' + index : 'x';
    return STATUS_SUCCESS;
}

static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes)
{
    REGISTRY_KEY *entry = ((FAKE_HANDLE *)key)->RegistryKey;
    PCWSTR service = entry == &versionKeys[1] ? nextVersionService : versionService;
    size_t serviceBytes = (WhWcsLen(service) + 1) * sizeof(WCHAR) + serviceByteDelta;
    recordRegistryOperation();
    recordZw();
    if (name[0] == 'I') {
        static const WCHAR unsupported[] = L"%ProgramFiles%\\Vendor\\driver.sys";
        ++imageQueries;
        if (!imageOverrideKey || entry != imageOverrideKey) return STATUS_OBJECT_NAME_NOT_FOUND;
        CHECK(*bytes >= sizeof(unsupported));
        memcpy(data, unsupported, sizeof(unsupported));
        *bytes = sizeof(unsupported);
        *type = REG_EXPAND_SZ;
        return STATUS_SUCCESS;
    }
    if (name[0] != 'S') return STATUS_OBJECT_NAME_NOT_FOUND;
    if (versionQueryStatus != STATUS_SUCCESS) return versionQueryStatus;
    if (*bytes < serviceBytes) {
        *bytes = serviceBytes;
        return STATUS_BUFFER_OVERFLOW;
    }
    memcpy(data, service, serviceBytes);
    *bytes = serviceBytes;
    *type = serviceType;
    return STATUS_SUCCESS;
}

typedef struct {
    PUNICODE_STRING ObjectName;
    ULONG Attributes;
    HANDLE RootDirectory;
} OBJECT_ATTRIBUTES;
#define OBJ_CASE_INSENSITIVE 0x40
#define KEY_READ 0x20019
#define InitializeObjectAttributes(out, name, flags, root, sd) \
    (*(out) = (OBJECT_ATTRIBUTES){ name, flags, root })
static NTSTATUS ZwOpenKey(PHANDLE handle, ACCESS_MASK access, OBJECT_ATTRIBUTES *attributes)
{
    CHECK(access == KEY_READ && attributes->Attributes == OBJ_CASE_INSENSITIVE &&
        attributes->RootDirectory == NULL);
    return fakeOpenRegistryKey(handle, attributes->ObjectName);
}
#include "systhread-service-open.h"

typedef struct { ULONG Type, DataLength; UCHAR Data[1]; } KEY_VALUE_PARTIAL_INFORMATION;
static SIZE_T RtlCompareMemory(const void *a, const void *b, SIZE_T size)
{
    const UCHAR *p = a, *q = b;
    SIZE_T n = 0;
    while (n < size && p[n] == q[n]) ++n;
    return n;
}
#define WhZero(p, n) memset(p, 0, n)
static BOOLEAN WhUnloadReloadBegin(UNLOAD_STATE *state)
{
    if (state->Phase != WH_UNLOAD_UNMAPPED) return FALSE;
    state->Phase = WH_UNLOAD_RELOADING;
    return TRUE;
}
static void WhUnloadReloadEnd(UNLOAD_STATE *state, BOOLEAN resident)
{ state->Phase = resident ? WH_UNLOAD_RESIDENT : WH_UNLOAD_UNMAPPED; }

typedef NTSTATUS (*WK_XP_DRIVER_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
static NTSTATUS xpRunEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    return entry(driver, path);
}
static void (*queuedReinit)(void);
static void xpFlushReinit(void)
{
    if (queuedReinit) queuedReinit();
}
/* The host's flush runs the whole queue: no driver and no boot phase. */
static void xpFlushReinitFor(void *driver, unsigned count, int beforeStart)
{
    (void)driver; (void)count; (void)beforeStart;
    xpFlushReinit();
}
#include "systhread-entry.h"

static NTSTATUS testDriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver; (void)path;
    return kmdfDriverEntry();
}

static int heldIrps;
static PIRP raisedDispatchIrp;
static WH_DRIVER *WhHoldDriverIrp(PDEVICE_OBJECT device)
{
    (void)device;
    ++heldIrps;
    return NULL;
}
static void WhDropDriverIrp(WH_DRIVER *driver, BOOLEAN pending)
{
    (void)driver;
    if (raiseHosted) CHECK(pending);
    --heldIrps;
}
#define STATUS_NOT_SUPPORTED (-26)
#define IRP_MJ_PNP 0x1b
#define IRP_MN_START_DEVICE 0
static IO_STACK_LOCATION pnpStack;
static atomic_int irpAllocs, irpFrees, irpDoubleFrees, failIrp;
static PIRP IoAllocateIrp(CCHAR stack, BOOLEAN quota)
{
    (void)stack; (void)quota;
    if (failIrp) return NULL;
    ++irpAllocs;
    return calloc(1, sizeof(IRP));
}
static PIO_STACK_LOCATION IoGetNextIrpStackLocation(PIRP irp)
{
    (void)irp;
    return &pnpStack;
}
/* An IRP is marked, not released, so a second free is seen. */
static PIRP lastFreedIrp;
static void IoFreeIrp(PIRP irp)
{
    if (raiseHosted && raisedDispatchIrp == irp) raisedDispatchIrp = NULL;
    lastFreedIrp = irp;
    if (irp->Freed++) ++irpDoubleFrees;
    ++irpFrees;
}
#define IRP_MJ_POWER 0x16
#define IRP_MN_QUERY_CAPABILITIES 0x09
#define PowerActionNone 0
typedef int POWER_STATE_TYPE;
#define STATUS_CANCELLED ((NTSTATUS)0xC0000120L)
#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xC000000EL)
#define WH_NODE_ADDED 0
#define WH_NODE_STARTED 1
#define WH_NODE_FAILED 5
#define WH_NODE_NODRIVER 6
typedef struct { USHORT Size, Version; ULONG Address, UINumber, RawDeviceOK, Rest[16]; } DEVICE_CAPABILITIES, *PDEVICE_CAPABILITIES;
#define IRP_MN_QUERY_DEVICE_RELATIONS 0x07
#define IRP_MN_QUERY_RESOURCES 0x0a
#define IRP_MN_QUERY_RESOURCE_REQUIREMENTS 0x0b
#define IRP_MN_QUERY_DEVICE_TEXT 0x0c
#define IRP_MN_QUERY_ID 0x13
#define IRP_MN_QUERY_PNP_DEVICE_STATE 0x14
#define IRP_MN_QUERY_BUS_INFORMATION 0x15
#define IRP_MN_SET_POWER 0x02
#define DelayedWorkQueue 1
typedef struct { ULONG Count; PDEVICE_OBJECT Objects[4]; } DEVICE_RELATIONS, *PDEVICE_RELATIONS;
/* A resource list the fixture sizes by its Bytes. */
typedef struct { ULONG Count, Bytes; UCHAR Data[24]; } CM_RESOURCE_LIST, *PCM_RESOURCE_LIST;
static ULONG listBytes(PCM_RESOURCE_LIST list) { return list->Bytes; }
typedef void (*WH_SYNC_FILL)(PVOID storage, PIO_STACK_LOCATION next, PVOID context);
typedef void (*WH_SYNC_CLAIM)(PVOID storage, PVOID context);
/* A lower driver for the retained-IRP cases: keeps the IRP and its argument. */
static NTSTATUS (*dispatchHook)(PIRP irp);
/* The wait block's target references and the pool a request returned. */
static atomic_int targetReferences, targetDereferences, poolFrees, failTargetReference;
static NTSTATUS syncReference(PVOID object)
{
    (void)object;
    if (failTargetReference) return STATUS_INVALID_PARAMETER;
    ++targetReferences;
    return STATUS_SUCCESS;
}
static void syncDereference(PVOID object) { (void)object; ++targetDereferences; }
static void syncPoolFree(PVOID p) { ++poolFrees; free(p); }
#define ObReferenceObjectByPointer(object, access, type, mode) syncReference(object)
#define ObDereferenceObject(object) syncDereference(object)
#undef ExFreePool
#define ExFreePool(p) syncPoolFree(p)
#define IoCopyCurrentIrpStackLocationToNext(irp) ((void)(irp))
/* A power request goes through the host's PoCallDriver; the cases send none. */
static NTSTATUS WhPoCallDriver(PDEVICE_OBJECT device, PIRP irp) { return IoCallDriver(device, irp); }
#include "systhread-sync-irp.h"
#undef ObReferenceObjectByPointer
#undef ObDereferenceObject
#undef ExFreePool
#define ExFreePool free

static WCHAR loadedImagePath[280];
static NTSTATUS loadGeneration(WH_DRIVER *driver, HANDLE key, PCWSTR path, BOOLEAN first)
{
    (void)key;
    CHECK(!hostNewLock.Signalled && hostNewOwner == current);
    CHECK(current->Process == PsInitialSystemProcess && current->Irql == PASSIVE_LEVEL);
    WhWcsCopy(loadedImagePath, path, sizeof(loadedImagePath) / sizeof(WCHAR));
    if (kmdfDriverEntry) {
        NTSTATUS status = WhXpRunDriverEntry(testDriverEntry, NULL, &driver->RegistryPath);
        if (!NT_SUCCESS(status)) {
            if (kmdfFailedEntryRundown) kmdfFailedEntryRundown();
            return status;
        }
    }
    if (first) driver->Next = WhDrivers;
    ++kmdfLoads;
    driver->Ready = TRUE;
    WhUnloadReloadEnd(&driver->Unload, TRUE);
    WhDrivers = driver;
    return STATUS_SUCCESS;
}
static NTSTATUS unloadHostedService(PVOID service)
{
    if (service != WhDrivers->Service || current->Process != &systemProcessId ||
        current->Irql != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    CHECK(!hostNewLock.Signalled && hostNewOwner == current);
    ++kmdfUnloads;
    WhDrivers->Ready = FALSE;
    WhUnloadReloadEnd(&WhDrivers->Unload, FALSE);
    return STATUS_SUCCESS;
}
/* The start phases each revision has, defined with the boot block below. */
static atomic_int queuedReloads;
static void WhQueueReload(void) { ++queuedReloads; }
NTSTATUS WhUsbRefreshMatchesFor(PLARGE_INTEGER timeout);
void WhUsbRefreshMatches(void);
ULONG WhNodeRetryNoDriver(void);
NTSTATUS WhPnpStartAllBy(const WH_DEADLINE *deadline);
NTSTATUS WhPnpStartAllFor(PLARGE_INTEGER timeout);
NTSTATUS WhPnpStartAll(void);
/* The report after the retry's starts: its keys, and each report counted. */
static UNICODE_STRING WhHostRegistryPath;
static atomic_int deferredKeys, deferredReports;
static NTSTATUS deferredOpen(PHANDLE key) { *key = &deferredKeys; ++deferredKeys; return STATUS_SUCCESS; }
static void reportAll(HANDLE drivers) { CHECK(drivers == &deferredKeys && deferredKeys == 2); ++deferredReports; }
/* Early start (record 0190). */
static volatile BOOLEAN WhShutdownBegun, holding, reserving;
static PKTHREAD holdOwner;
#define WhOpenKey(key, root, name, create) deferredOpen(key)
#define ZwClose(key) (--deferredKeys)
#include "systhread-deferred.h"
#undef WhOpenKey
#undef ZwClose
#ifndef HAVE_DEFERRED_STARTS
static void wakeReloads(void) {}
#endif
#include "../include/wkwdfroute.h"
#define WK_WDFLDR_ROOT L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WkWdf"
#define WK_WDFLDR_SERVICES L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\"
static int WhKmdfBootRoute = WK_WDF_MICROSOFT;
/* The host's decision rewritten after a failed own library load. */
static NTSTATUS lastRouteRefusal;
static unsigned routeRefusals;
static VOID WhKmdfRouteRefused(NTSTATUS status)
{
    lastRouteRefusal = status;
    ++routeRefusals;
}

static NTSTATUS WkWdfReadValue(HANDLE key, PCWSTR name, ULONG type, PVOID out, ULONG cap,
                               PULONG bytes)
{
    ULONG actual;
    NTSTATUS status;
    *bytes = cap;
    status = WhQueryValue(key, name, &actual, out, bytes);
    return status == STATUS_SUCCESS && actual != type ? STATUS_INVALID_PARAMETER : status;
}

static NTSTATUS WhKmdfOwnPath(BOOLEAN library, PWSTR path, ULONG capacity)
{
    static const WCHAR image[] = L"\\??\\C:\\WDMKIT\\KMDF\\x86-1\\WDF01000.SYS";
    CHECK(library && capacity >= sizeof(image) / sizeof(WCHAR));
    memcpy(path, image, sizeof(image));
    return STATUS_SUCCESS;
}

#include "systhread-kmdf.h"

static unsigned int hostNewRuns, nodeRequestRuns;
static const char treeText[] = "root\n";

static ULONG WhTreeText(PVOID buffer, ULONG out)
{
#ifdef BASELINE_LOCKS
    if (pnpLockWait(NULL) != STATUS_SUCCESS) return 0;
#endif
    CHECK(out >= sizeof(treeText));
    memcpy(buffer, treeText, sizeof(treeText));
#ifdef BASELINE_LOCKS
    WhPnpUnlock();
#endif
    return sizeof(treeText);
}

/* The production request body, renamed, is in the boot block below. */
static BOOLEAN productionBoot;
static NTSTATUS bootHostNew(ULONG *loaded, const WH_SYSTEM_BOUND *bound);
static NTSTATUS hostNew(ULONG *loaded, ...)
{
    if (productionBoot) {
        const WH_SYSTEM_BOUND *bound = NULL;
#ifdef HOST_NEW_BOUND
        va_list args;
        va_start(args, loaded);
        bound = va_arg(args, const WH_SYSTEM_BOUND *);
        va_end(args);
#endif
        return bootHostNew(loaded, bound);
    }
    ++hostNewRuns;
    if (raiseHosted) WhXpFlushReinit();
    *loaded = 1;
    return STATUS_SUCCESS;
}
#include "systhread-requests.h"

static const char lookupLog[] = "host: KMDF service lookup failed (%08x)\n";
static const char openLog[] = "host: KMDF service key open failed (%08x), refused\n";
static const char nameLog[] = "host: KMDF service key name query failed (%08x), refused\n";
static const char nameOnlyLog[] =
    "host: KMDF library %S named through a key that is not its service key, refused\n";
static const char lengthLog[] =
    "host: KMDF library %S has a service name of %u characters, more than the host keeps, refused\n";

enum { KmdfNative, KmdfHosted, KmdfRefused };
typedef struct {
    int Route;
    PCWSTR Path, Service;
    const char *Log;
    NTSTATUS LoggedStatus, LoadStatus;
} KMDF_EXPECTATION;

static NTSTATUS callKmdfService(PUNICODE_STRING path, BOOLEAN unload)
{
    ULONG outside = hostLockOutside;
    NTSTATUS status = unload ? WhUnloadKmdfDriver(path) : WhLoadKmdfDriver(path);
    CHECK(kmdfNativeCalls == 0 && hostLockOutside == outside);
    return status;
}

static void kmdfCall(PUNICODE_STRING path, int unload, const KMDF_EXPECTATION *expected, int walk)
{
    unsigned int first = handleMark(), refs = keyReferences, derefs = keyDereferences;
    unsigned int wrongContext = badRegistryContext, opens = callerOpens, logs = kmdfLogs;
    unsigned int loads = kmdfLoads, unloads = kmdfUnloads;
    unsigned int nativeLoadCount = nativeLoads, nativeUnloadCount = nativeUnloads;
    BOOLEAN hosted = expected->Route == KmdfHosted, native = expected->Route == KmdfNative;
    NTSTATUS status;
    callerArgument = path;
    openingCaller = TRUE;
    nativeExpectedLength = native && walk ? path->Length : 0;
    if (nativeExpectedLength) memcpy(nativeExpectedBuffer, path->Buffer, nativeExpectedLength);
    status = callKmdfService(path, unload);
    openingCaller = FALSE;
    callerArgument = NULL;
    CHECK(status == (unload && expected->Route == KmdfRefused ?
        STATUS_ACCESS_DENIED : expected->LoadStatus));
    CHECK(nativeLoads == nativeLoadCount + (native && !unload));
    CHECK(nativeUnloads == nativeUnloadCount + (native && unload));
    if (native && nativeLoads + nativeUnloads != nativeLoadCount + nativeUnloadCount) {
        if (walk) {
            CHECK(!nativeOriginalPath && nativeSeparateBuffer);
            CHECK(nativeSameContents);
        } else CHECK(nativeOriginalPath);
    }
    CHECK(kmdfLoads == loads + (hosted && !unload));
    CHECK(kmdfUnloads == unloads + (hosted && unload));
    if (hosted) {
        ULONG bytes = WhWcsLen(expected->Path) * sizeof(WCHAR);
        CHECK(WhDrivers && WhDrivers->RegistryPath.Length == bytes &&
            !memcmp(WhDrivers->RegistryPath.Buffer, expected->Path, bytes + sizeof(WCHAR)));
        CHECK(WhDrivers && countedNameMatches(WhDrivers->Service,
            WhWcsLen(expected->Service), expected->Service) &&
            !memcmp(WhDrivers->Service, expected->Service,
                (WhWcsLen(expected->Service) + 1) * sizeof(WCHAR)));
    }
    CHECK(kmdfLogs == logs + (expected->Log != NULL));
    if (expected->Log) {
        CHECK(kmdfLogs > logs && !strcmp(kmdfLogFormat, expected->Log));
        if (strstr(expected->Log, "%08x")) CHECK(kmdfLogs > logs && kmdfLoggedStatus == expected->LoggedStatus);
        if (expected->Service)
            CHECK(kmdfLogs > logs && !memcmp(kmdfLoggedService, expected->Service,
                (WhWcsLen(expected->Service) + 1) * sizeof(WCHAR)));
        if (expected->Log == lengthLog) CHECK(kmdfLogs > logs && kmdfLoggedChars == WhWcsLen(expected->Service));
    }
    CHECK(callerOpens == opens + walk);
    CHECK(!handleViolations(first, HandleKinds));
    CHECK(badRegistryContext == wrongContext && keyReferences - refs == keyDereferences - derefs);
    if (!unload && hosted) CHECK(handleKindCount(first, KeyHandle) >= 5);
    if (unload && hosted) CHECK(handleKindCount(first, KeyHandle) >= 4);
    if (!walk) CHECK(!handleKindCount(first, KeyHandle));
}

static void kmdfPair(PUNICODE_STRING path, const KMDF_EXPECTATION *expected, int walk)
{
    kmdfCall(path, FALSE, expected, walk);
    kmdfCall(path, TRUE, expected, walk);
    WhFree(WhDrivers);
    WhDrivers = NULL;
}

static const KMDF_EXPECTATION nativeExpected = { .Route = KmdfNative };

static void kmdfSpelling(PCWSTR spelling, const KMDF_EXPECTATION *expected)
{
    UNICODE_STRING path;
    RtlInitUnicodeString(&path, spelling);
    kmdfPair(&path, expected, 1);
}

static void kmdfHostedSpelling(PCWSTR spelling, PCWSTR objectName, PCWSTR service)
{
    KMDF_EXPECTATION expected = { KmdfHosted, objectName, service, NULL, 0, STATUS_SUCCESS };
    kmdfSpelling(spelling, &expected);
}

static void kmdfFailure(PCWSTR path, const char *log, NTSTATUS status, NTSTATUS loadStatus)
{
    KMDF_EXPECTATION expected = { KmdfRefused, NULL, NULL, log, status, loadStatus };
    kmdfSpelling(path, &expected);
}

static void kmdfHandleOwnership(void)
{
    unsigned int first = handleMark();
    KMUTEX callerMutex;
    KeInitializeMutex(&callerMutex, 0);
    CHECK(KeWaitForSingleObject(&callerMutex, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    kmdfHostedSpelling(kmdfCurrentPath, kmdfObjectName, kmdfService);
    KeReleaseMutex(&callerMutex, FALSE);
    CHECK(handleKindCount(first, KeyHandle) == 9 && !handleViolations(first, HandleKinds));
}

static void kmdfLookupCreateFailure(void)
{
    UNICODE_STRING path;
    KMDF_EXPECTATION expected = { KmdfRefused, NULL, NULL, lookupLog,
        STATUS_INSUFFICIENT_RESOURCES, STATUS_INSUFFICIENT_RESOURCES };
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    failCreate = TRUE;
    kmdfPair(&path, &expected, 0);
    failCreate = FALSE;
}

static void kmdfLookupPnpHeld(void)
{
    UNICODE_STRING path;
    KMDF_EXPECTATION expected = { KmdfRefused, NULL, NULL, NULL, 0, STATUS_DEVICE_BUSY };
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    pnpOwner = current;
    kmdfPair(&path, &expected, 1);
    current->Process = PsInitialSystemProcess;
    current->Irql = APC_LEVEL;
    kmdfPair(&path, &expected, 1);
    current->Irql = PASSIVE_LEVEL;
    current->Process = &program;
    pnpOwner = NULL;
}

static void kmdfRegistryHoldBlocksDispatch(void)
{
    UNICODE_STRING path;
    unsigned int opens = callerOpens, loads = nativeLoads, unloads = nativeUnloads;
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    pnpOwner = current;
    CHECK(callKmdfService(&path, FALSE) == STATUS_DEVICE_BUSY);
    CHECK(callKmdfService(&path, TRUE) == STATUS_ACCESS_DENIED);
    CHECK(callerOpens == opens && nativeLoads == loads && nativeUnloads == unloads);
    pnpOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void kmdfLookupOpenFailure(void)
{
    versionsOpenStatus = STATUS_ACCESS_DENIED;
    kmdfFailure(kmdfCurrentPath, lookupLog, versionsOpenStatus, versionsOpenStatus);
    versionsOpenStatus = STATUS_SUCCESS;
}

static void kmdfLookupWalkFailure(void)
{
    enumerateStatus = STATUS_ACCESS_DENIED;
    kmdfFailure(kmdfCurrentPath, lookupLog, enumerateStatus, enumerateStatus);
    enumerateStatus = STATUS_TIMEOUT;
    kmdfFailure(kmdfCurrentPath, lookupLog, enumerateStatus, STATUS_UNSUCCESSFUL);
    enumerateStatus = STATUS_SUCCESS;
    versionOpenStatus = STATUS_ACCESS_DENIED;
    kmdfFailure(kmdfCurrentPath, lookupLog, versionOpenStatus, versionOpenStatus);
    versionOpenStatus = STATUS_SUCCESS;
}

static void kmdfLookupServiceFailure(void)
{
    versionQueryStatus = STATUS_ACCESS_DENIED;
    kmdfFailure(kmdfCurrentPath, lookupLog, versionQueryStatus, versionQueryStatus);
    versionQueryStatus = STATUS_SUCCESS;
}

static void kmdfLookupNoMatch(void)
{
    versionService = L"OtherDriver";
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    versionService = kmdfService;
    versionQueryStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    versionQueryStatus = STATUS_SUCCESS;
    versionOpenStatus = STATUS_OBJECT_PATH_NOT_FOUND;
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    versionOpenStatus = STATUS_SUCCESS;
    serviceType = REG_DWORD;
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    serviceType = REG_SZ;
    serviceByteDelta = -1;
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    serviceByteDelta = 0;
    versionService = L"";
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    versionService = kmdfService;
}

#ifdef HAVE_KMDF_IMAGE_PATH_REFUSAL
static void kmdfUnsupportedImagePath(void)
{
    static const char log[] =
        "host: Microsoft KMDF service %S ImagePath has an unsupported variable or invalid SystemRoot suffix\n";
    const KMDF_EXPECTATION refused = {
        .Route = KmdfRefused, .LoadStatus = STATUS_INVALID_PARAMETER,
        .Log = log, .Service = kmdfService
    };
    UNICODE_STRING path;
    unsigned queries = imageQueries;

    imageOverrideKey = &otherKey;
    kmdfSpelling(kmdfOtherPath, &nativeExpected);
    CHECK(imageQueries == queries);
    kmdfHostedSpelling(kmdfCurrentPath, kmdfObjectName, kmdfService);
    CHECK(imageQueries == queries + 1);

    imageOverrideKey = &activeKey;
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    kmdfCall(&path, FALSE, &refused, 1);
    CHECK(imageQueries == queries + 2);
    imageOverrideKey = NULL;
    kmdfHostedSpelling(kmdfCurrentPath, kmdfObjectName, kmdfService);
}
#endif

static void kmdfLookupUnrouted(void)
{
    UNICODE_STRING path;
    kmdfPair(NULL, &nativeExpected, 0);
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    --path.Length;
    kmdfPair(&path, &nativeExpected, 0);
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    path.Length = 0;
    kmdfPair(&path, &nativeExpected, 0);
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    path.Buffer = NULL;
    kmdfPair(&path, &nativeExpected, 0);
}

/* Below 6.00 (record 0086, section 5): a KMDF library's service never goes
 * to the system on NT 3.1 to 4.0. Microsoft's library is refused with a log
 * line (it needs the 6.00 names); every other service goes to the system as
 * before, without admission and without a log line. */
enum { Below600Native, Below600Hosted, Below600Refused, Below600Denied };
static void kmdfBelow600Call(PCWSTR spelling, BOOLEAN unload, int route, NTSTATUS expected)
{
    UNICODE_STRING path;
    unsigned int native = nativeLoads + nativeUnloads, loads = kmdfLoads, unloads = kmdfUnloads;
    unsigned int logs = kmdfLogs, first = handleMark();
    BOOLEAN hosted = route == Below600Hosted;
    RtlInitUnicodeString(&path, spelling);
    CHECK(callKmdfService(&path, unload) == expected);
    CHECK(nativeLoads + nativeUnloads == native + (route == Below600Native));
    CHECK(kmdfLoads == loads + (hosted && !unload) && kmdfUnloads == unloads + (hosted && unload));
    CHECK(kmdfLogs == logs + ((route == Below600Refused && !unload) || route == Below600Denied));
    if (route == Below600Refused && !unload)
        CHECK(kmdfLogs > logs && strstr(kmdfLogFormat, "needs the WDM 6.00 option") != NULL);
    CHECK(hostNewLock.Signalled && !hostNewOwner);
    CHECK(!handleViolations(first, HandleKinds));
}

static void kmdfLibraryBelow600(void)
{
    ULONG level = WhSystemLevel, version = WhNtVersion;
    BOOLEAN approximate = WhApproximate600;
    int levels, route = WhKmdfBootRoute;
    NTSTATUS opens = callerOpenStatus, libraryOpens = libraryOpenStatus;
    WhNtVersion = 0x0400;
    WhKmdfBootRoute = WK_WDF_MICROSOFT;
    for (levels = 0; levels < 2; ++levels) {
        if (levels) {
            WhSystemLevel = WH_LEVEL_600;
            WhApproximate600 = FALSE;
        } else WhSystemLevel = 0x120;
        kmdfBelow600Call(kmdfCurrentPath, FALSE, Below600Refused, STATUS_NOT_SUPPORTED);
        kmdfBelow600Call(kmdfCurrentPath, TRUE, Below600Refused, STATUS_ACCESS_DENIED);
        CHECK(!WhDrivers);
        kmdfBelow600Call(kmdfOtherPath, FALSE, Below600Native, STATUS_SUCCESS);
        kmdfBelow600Call(kmdfOtherPath, TRUE, Below600Native, STATUS_SUCCESS);
        /* A key the probe cannot open is the system's, quietly. */
        callerOpenStatus = STATUS_ACCESS_DENIED;
        libraryOpenStatus = STATUS_ACCESS_DENIED;
        kmdfBelow600Call(kmdfCurrentPath, FALSE, Below600Native, STATUS_SUCCESS);
        callerOpenStatus = opens;
        libraryOpenStatus = libraryOpens;
        CHECK(!WhDrivers);
        /* The private library's name on Microsoft's route: refused hosted,
         * never the system's. */
        kmdfBelow600Call(kmdfOwnPath, FALSE, Below600Denied, STATUS_ACCESS_DENIED);
    }
    /* At 6.00 the same library is hosted, as before. */
    WhApproximate600 = TRUE;
    kmdfBelow600Call(kmdfCurrentPath, FALSE, Below600Hosted, STATUS_SUCCESS);
    kmdfBelow600Call(kmdfCurrentPath, TRUE, Below600Hosted, STATUS_SUCCESS);
    WhFree(WhDrivers);
    WhDrivers = NULL;
    /* Not on a kernel of 5.0 or later. */
    WhSystemLevel = 0x120;
    WhNtVersion = 0x0500;
    kmdfBelow600Call(kmdfCurrentPath, FALSE, Below600Native, STATUS_SUCCESS);
    WhNtVersion = version;
    WhSystemLevel = level;
    WhApproximate600 = approximate;
    WhKmdfBootRoute = route;
}

/* The own route on NT 3.1 to 4.0 (record 0101, section 9): the mapped WDFLDR.SYS
 * loads its private library through the host table, never through its
 * ZwLoadDriver import, which below 6.00 is the system's routine. */
static NTSTATUS ownTableLoad(PCWSTR spelling, PVOID *handle)
{
    UNICODE_STRING path;
    ULONG outside = hostLockOutside;
    NTSTATUS status;
    RtlInitUnicodeString(&path, spelling);
    status = WhKmdfOwnLoadImage(&path, handle);
    CHECK(kmdfNativeCalls == 0 && hostLockOutside == outside);
    return status;
}

static void ownTableRefused(PCWSTR spelling, NTSTATUS expected)
{
    unsigned int native = nativeLoads, loads = kmdfLoads, opens = libraryOpens;
    PVOID handle = &handle;
    CHECK(ownTableLoad(spelling, &handle) == expected);
    CHECK(handle == NULL && nativeLoads == native && kmdfLoads == loads);
    CHECK(libraryOpens == opens);
}

static void ownTableHosted(PCWSTR spelling)
{
    static const WCHAR image[] = L"\\??\\C:\\WDMKIT\\KMDF\\x86-1\\WDF01000.SYS";
    unsigned int native = nativeLoads, loads = kmdfLoads, first = handleMark();
    PVOID handle = &handle;
    CHECK(ownTableLoad(spelling, &handle) == STATUS_SUCCESS);
    CHECK(handle == NULL && nativeLoads == native && kmdfLoads == loads + 1);
    CHECK(!memcmp(loadedImagePath, image, sizeof(image)));
    CHECK(WhDrivers && !memcmp(WhDrivers->Service, kmdfOwnService, sizeof(kmdfOwnService)));
    CHECK(WhDrivers && WhDrivers->RegistryPath.Length == sizeof(kmdfOwnObjectName) - sizeof(WCHAR) &&
        !memcmp(WhDrivers->RegistryPath.Buffer, kmdfOwnObjectName, sizeof(kmdfOwnObjectName)));
    /* The library stays: a second load is answered, not repeated. */
    CHECK(ownTableLoad(spelling, &handle) == STATUS_IMAGE_ALREADY_LOADED);
    CHECK(nativeLoads == native && kmdfLoads == loads + 1);
    CHECK(!handleViolations(first, HandleKinds));
    WhFree(WhDrivers);
    WhDrivers = NULL;
}

static void kmdfOwnTableEveryLevel(void)
{
    UNICODE_STRING path;
    unsigned int native = nativeLoads, loads = kmdfLoads;
    int route = WhKmdfBootRoute;
    ULONG level = WhSystemLevel, version = WhNtVersion;
    BOOLEAN approximate = WhApproximate600;
    NTSTATUS opens = libraryOpenStatus;
    WhNtVersion = 0x0400;
    WhKmdfBootRoute = WK_WDF_OWN;
    WhSystemLevel = 0x110;
    WhApproximate600 = FALSE;
    /* The loader's ZwLoadDriver import is the host's below 6.00 too and
     * hosts the private library (record 0086, section 5). */
    RtlInitUnicodeString(&path, kmdfOwnPath);
    CHECK(WhLoadKmdfDriver(&path) == STATUS_SUCCESS);
    CHECK(nativeLoads == native && kmdfLoads == loads + 1);
    WhFree(WhDrivers);
    WhDrivers = NULL;
    /* The table hosts it at the default level, at 1.20 and at 6.00. */
    ownTableHosted(kmdfOwnPath);
    /* The load took the admission (loadGeneration checks it is held) and
     * gave it back. */
    CHECK(hostNewLock.Signalled && !hostNewOwner);
    ownTableHosted(kmdfOwnFolded);
    WhSystemLevel = 0x120;
    WhApproximate600 = TRUE;
    ownTableHosted(kmdfOwnPath);
    WhSystemLevel = WH_LEVEL_600;
    ownTableHosted(kmdfOwnPath);
    WhSystemLevel = 0x110;
    WhApproximate600 = FALSE;
    /* Only the private library service under CurrentControlSet. */
    ownTableRefused(kmdfCurrentPath, STATUS_OBJECT_NAME_NOT_FOUND);
    ownTableRefused(kmdfOwnObjectName, STATUS_OBJECT_NAME_NOT_FOUND);
    ownTableRefused(L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Wdf01000",
        STATUS_OBJECT_NAME_NOT_FOUND);
    ownTableRefused(L"WkWdf01000", STATUS_OBJECT_NAME_NOT_FOUND);
    {
        PVOID handle = &handle;
        CHECK(WhKmdfOwnLoadImage(NULL, &handle) == STATUS_OBJECT_NAME_NOT_FOUND && !handle);
    }
    RtlInitUnicodeString(&path, kmdfOwnPath);
    CHECK(WhKmdfOwnLoadImage(&path, NULL) == STATUS_INVALID_PARAMETER);
    /* A missing service key is refused, never handed to the system. */
    native = nativeLoads;
    libraryOpenStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    {
        PVOID handle = &handle;
        CHECK(ownTableLoad(kmdfOwnPath, &handle) == STATUS_OBJECT_NAME_NOT_FOUND && !handle);
    }
    libraryOpenStatus = opens;
    CHECK(nativeLoads == native && !WhDrivers);
    CHECK(routeRefusals && lastRouteRefusal == STATUS_OBJECT_NAME_NOT_FOUND);
    /* No table load without the own route captured for the boot, and no
     * rewrite of a decision that was not own. */
    WhKmdfBootRoute = WK_WDF_MICROSOFT;
    {
        unsigned refusals = routeRefusals;
        ownTableRefused(kmdfOwnPath, STATUS_DEVICE_NOT_READY);
        CHECK(routeRefusals == refusals);
    }
    WhNtVersion = version;
    WhKmdfBootRoute = route;
    WhSystemLevel = level;
    WhApproximate600 = approximate;
}

/* The table's load arrives inside a client's DriverEntry, on the thread that
 * holds the host's admission for that client: it must not wait for it. */
static void kmdfOwnTableUnderAdmission(void)
{
    int waits, route = WhKmdfBootRoute;
    ULONG level = WhSystemLevel;
    BOOLEAN approximate = WhApproximate600;
    PVOID process = current->Process;
    CHECK(hostNewLock.Signalled && !hostNewOwner);
    WhKmdfBootRoute = WK_WDF_OWN;
    WhSystemLevel = 0x110;
    WhApproximate600 = FALSE;
    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    hostNewOwner = current;
    current->Process = PsInitialSystemProcess;
    waits = current->Waits;
    ownTableHosted(kmdfOwnPath);
    CHECK(current->Waits == waits);
    CHECK(!hostNewLock.Signalled && hostNewOwner == current);
    current->Process = process;
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    WhKmdfBootRoute = route;
    WhSystemLevel = level;
    WhApproximate600 = approximate;
}

static void kmdfApcLevelRoutes(void)
{
    int zw = zwCalls[APC_LEVEL];
    current->Irql = APC_LEVEL;
    kmdfHostedSpelling(kmdfCurrentPath, kmdfObjectName, kmdfService);
    current->Process = PsInitialSystemProcess;
    kmdfHostedSpelling(kmdfCurrentPath, kmdfObjectName, kmdfService);
    CHECK(zwCalls[APC_LEVEL] == zw);
    current->Process = &program;
    current->Irql = PASSIVE_LEVEL;
}

static void kmdfApcNativeRoutes(void)
{
    KMDF_EXPECTATION invalid = { .Route = KmdfNative, .LoadStatus = STATUS_OBJECT_NAME_INVALID };
    UNICODE_STRING path;
    int zw = zwCalls[APC_LEVEL], system;
    RtlInitUnicodeString(&path, kmdfOtherPath);
    current->Irql = APC_LEVEL;
    nativeLoadStatus = invalid.LoadStatus;
    for (system = 0; system <= 1; ++system) {
        current->Process = system ? PsInitialSystemProcess : &program;
        kmdfCall(&path, FALSE, &invalid, 1);
        kmdfCall(&path, TRUE, &nativeExpected, 1);
    }
    CHECK(zwCalls[APC_LEVEL] == zw);
    nativeLoadStatus = STATUS_SUCCESS;
    current->Process = &program;
    current->Irql = PASSIVE_LEVEL;
}

static void checkUncopiedNativeContext(void)
{
    CHECK(current == &programThread && current->Irql == APC_LEVEL);
}

static void kmdfApcUncopiedPath(void)
{
    UNICODE_STRING path;
    LARGE_INTEGER zero = { .QuadPart = 0 };
    int zw = zwCalls[APC_LEVEL];

    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    hostNewOwner = current;
    pnpOwner = current;
    current->Irql = APC_LEVEL;
    nativeCallCheck = checkUncopiedNativeContext;
    kmdfPair(NULL, &nativeExpected, 0);
    RtlInitUnicodeString(&path, kmdfOtherPath);
    --path.Length;
    kmdfPair(&path, &nativeExpected, 0);
    CHECK(zwCalls[APC_LEVEL] == zw && !hostNewLock.Signalled && hostNewOwner == current);
    nativeCallCheck = NULL;
    current->Irql = PASSIVE_LEVEL;
    pnpOwner = NULL;
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void kmdfDispatchLevelRefused(void)
{
    KMDF_EXPECTATION expected = { KmdfRefused, NULL, NULL,
        "host: KMDF service call above APC_LEVEL, refused\n", 0, STATUS_INVALID_DEVICE_STATE };
    UNICODE_STRING path;
    int waits = current->Waits;
    RtlInitUnicodeString(&path, kmdfOtherPath);
    current->Irql = DISPATCH_LEVEL;
    kmdfPair(&path, &expected, 0);
    CHECK(current->Waits == waits);
    current->Irql = PASSIVE_LEVEL;
}

static void kmdfNativeReleasesAdmission(void)
{
    checkNativeLock = TRUE;
    kmdfSpelling(kmdfOtherPath, &nativeExpected);
    checkNativeLock = FALSE;
}

static NTSTATUS recordNodeRequest(ULONG number)
{
#ifdef BASELINE_LOCKS
    if (pnpLockWait(NULL) != STATUS_SUCCESS) return STATUS_TIMEOUT;
#endif
    ++nodeRequestRuns;
    CHECK(number == 7);
#ifdef BASELINE_LOCKS
    WhPnpUnlock();
#endif
    return STATUS_DEVICE_BUSY;
}

/* Only the request's own wait: another thread's wait meanwhile is not it. */
static THREAD *_Atomic bootWaitThread;
static void expireBootWait(PVOID event, PLARGE_INTEGER timeout)
{
    (void)event;
    if (current != bootWaitThread) return;
    CHECK(timeout && timeout->QuadPart == -100000);
    onSingleWait = NULL;
    tickAdvance += INT64_C(1200000000) / timeScale;
}

static void checkHostNewRequest(BOOLEAN blocked)
{
    IRP irp = { .RequestorMode = KernelMode };
    unsigned int runs = hostNewRuns, refusals = hostNewRefusals;
    int waits = current->Waits;

    bootWaitThread = current;
    if (blocked) onSingleWait = expireBootWait;
    CHECK(hostNewRequest(&irp) == (blocked ? STATUS_INVALID_DEVICE_STATE : STATUS_SUCCESS));
    onSingleWait = NULL;
    tickAdvance = 0;
    CHECK(hostNewRefusals == refusals + blocked);
    CHECK(hostNewRuns == runs + !blocked);
    CHECK(irp.IoStatus.Information == (blocked ? 0u : 1u));
    if (blocked) CHECK(current->Waits == waits + 1);
}

static void checkNodeRequest(KPROCESSOR_MODE mode, BOOLEAN blocked)
{
    ULONG buffer = 7;
    IRP irp = { .RequestorMode = mode, .AssociatedIrp = { &buffer } };
    IO_STACK_LOCATION stack = { .Parameters = { { sizeof(buffer), sizeof(buffer) } } };
    unsigned int runs = nodeRequestRuns, refusals = nodeRefusals;
    int waits = current->Waits;

    CHECK(nodeRequest(&irp, &stack, recordNodeRequest) ==
        (blocked ? STATUS_INVALID_DEVICE_STATE : STATUS_SUCCESS));
    CHECK(nodeRefusals == refusals + (blocked && !WhPnpHeldByMe()));
    CHECK(nodeRequestRuns == runs + !blocked);
    CHECK(irp.IoStatus.Information == (blocked ? 0 : sizeof(buffer)));
    CHECK(buffer == (blocked ? 7u : (ULONG)STATUS_DEVICE_BUSY));
    if (blocked) CHECK(current->Waits == waits);
}

static void checkKernelRequestsBlocked(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess };
    THREAD *caller = current;

    CHECK(kmdfNativeCalls == 1 && hostLockOutside == 1);
    /* A different System thread issues the IRPs while the caller owns the lock. */
    current = &requester;
    checkHostNewRequest(TRUE);
    checkNodeRequest(KernelMode, TRUE);
    if (!pnpOwner) checkNodeRequest(UserMode, FALSE);
    current = caller;
}

static void kmdfNativeWithHostLock(void (*check)(void))
{
    const KMDF_EXPECTATION expected = { .Route = KmdfNative, .LoadStatus = STATUS_OBJECT_NAME_INVALID };

    nativeLoadStatus = nativeUnloadStatus = expected.LoadStatus;
    nativeCallCheck = check;
    kmdfSpelling(kmdfOtherPath, &expected);
    nativeCallCheck = NULL;
    nativeLoadStatus = nativeUnloadStatus = STATUS_SUCCESS;
}

static void checkKernelRequestsAllowed(void)
{
    checkHostNewRequest(FALSE);
    checkNodeRequest(KernelMode, FALSE);
}

static void kmdfNestedNativeRoutes(void)
{
    LARGE_INTEGER zero = { .QuadPart = 0 };

    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    hostNewOwner = current;
    kmdfNativeWithHostLock(checkKernelRequestsBlocked);
    CHECK(!hostNewLock.Signalled && hostNewOwner == current);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    checkKernelRequestsAllowed();
}

static void kmdfPnpNativeRoutes(void)
{
    pnpOwner = current;
    kmdfNativeWithHostLock(checkKernelRequestsBlocked);
    CHECK(hostNewLock.Signalled && !hostNewOwner);
    pnpOwner = NULL;
    checkKernelRequestsAllowed();
}

static void checkTreeRequest(KPROCESSOR_MODE mode, BOOLEAN blocked)
{
    char buffer[sizeof(treeText)] = "";
    IRP irp = { .RequestorMode = mode, .AssociatedIrp = { buffer },
                .IoStatus = { .Information = sizeof(buffer) } };
    NTSTATUS expected = blocked ? STATUS_INVALID_DEVICE_STATE : STATUS_SUCCESS;
    unsigned int refusals = treeRefusals;
    int waits = current->Waits;

    CHECK(treeDispatch(&irp, sizeof(buffer)) == expected);
    CHECK(irp.IoStatus.Status == expected);
    CHECK(irp.IoStatus.Information == (blocked ? 0 : sizeof(buffer)));
    CHECK(treeRefusals == refusals + (blocked && !WhPnpHeldByMe()));
    CHECK(current->Waits == waits + !blocked);
    CHECK(blocked ? !buffer[0] : !memcmp(buffer, treeText, sizeof(buffer)));
}

static void checkTreeDuringNative(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *caller = current;

    CHECK(hostLockOutside == 1);
    current = &requester;
    if (pnpMutex.Signalled)
        checkTreeRequest(UserMode, FALSE);
    else
        checkTreeRequest(KernelMode, TRUE);
    CHECK(!requester.BlockedWaits);
    current = caller;
}

static void kmdfNativeTreeRequest(void)
{
    LARGE_INTEGER zero = { .QuadPart = 0 };

    KeInitializeEvent(&pnpMutex, SynchronizationEvent, TRUE);
    CHECK(KeWaitForSingleObject(&pnpMutex, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    pnpOwner = current;
    kmdfNativeWithHostLock(checkTreeDuringNative);
    pnpOwner = NULL;
    KeSetEvent(&pnpMutex, IO_NO_INCREMENT, FALSE);
    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    hostNewOwner = current;
    kmdfNativeWithHostLock(checkTreeDuringNative);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    checkTreeRequest(KernelMode, FALSE);
}

static void checkBusyServicePath(PCWSTR name)
{
    UNICODE_STRING path;
    unsigned int opens = callerOpens, logs = admissionRefusals;
    int waits = current->Waits;

    RtlInitUnicodeString(&path, name);
    CHECK(WhLoadKmdfDriver(&path) == STATUS_DEVICE_BUSY);
    CHECK(admissionRefusals == logs + 1);
    CHECK(WhUnloadKmdfDriver(&path) == STATUS_ACCESS_DENIED);
    CHECK(admissionRefusals == logs + 2);
    CHECK(current->Waits == waits + 2 && !current->BlockedWaits);
    CHECK(callerOpens == opens);
}

#define FILE_READ_DATA 1

static BOOLEAN probeMarkedAtRelease(void) { return WhHostOutside(); }

static void *completeWinUsbCreate(void *context)
{
    THREAD worker = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    current = &worker;
    CHECK(WhHostOutside());
    checkBusyServicePath(kmdfOtherPath);
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return NULL;
}

/* A boot case's probe: takes time or blocks, and finds WINUSB or not. */
static NTSTATUS (*probeHook)(void);
static NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK access,
    PFILE_OBJECT *file, PDEVICE_OBJECT *device)
{
    KEVENT created;
    pthread_t worker;
    (void)name;
    (void)device;
    CHECK(access == FILE_READ_DATA);
    if (probeHook) {
        /* Not WINUSB's own file: the boot cases' probes run with or
         * without an admission owner to mark. */
        static int probeFile;
        NTSTATUS status = probeHook();
        if (NT_SUCCESS(status)) *file = (PFILE_OBJECT)&probeFile;
        return status;
    }
    KeInitializeEvent(&created, NotificationEvent, FALSE);
    if (pthread_create(&worker, NULL, completeWinUsbCreate, &created)) abort();
    CHECK(KeWaitForSingleObject(&created, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    if (pthread_join(worker, NULL)) abort();
    *file = (PFILE_OBJECT)&winUsbFile;
    return STATUS_SUCCESS;
}

static int winUsbOpen(HANDLE root, PCWSTR path, HANDLE *key)
{
    (void)root;
    (void)path;
    *key = NULL;
    return WH_REG_ABSENT;
}

static WH_REG_READ winUsbValue(HANDLE key, int kind, PCWSTR value)
{
    WH_REG_READ setting = { WH_REG_ABSENT, 0 };
    (void)key;
    (void)kind;
    (void)value;
    return setting;
}

int WhWinUsbLoaded(int kind) { return kind == WH_REG_VALUE; }
int WhWinUsbPresent(int loaded, int kind, WH_REG_READ setting)
{
    (void)kind;
    (void)setting;
    return loaded;
}
WH_U32 WhWinUsbSetting(WH_REG_READ parameters, WH_REG_READ service, int *fromService)
{
    (void)parameters;
    (void)service;
    *fromService = 0;
    return WH_WINUSB_NOT_SET;
}

#include "systhread-winusb.h"

static void winUsbPendingCreate(void)
{
    WH_WINUSB presence;
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    WhWinUsbRead(&presence);
    CHECK(presence.Present && winUsbDereferences == 1);
    CHECK(!WhHostOutside() && hostNewOwner == current);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void checkCrossThreadNativeAdmission(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *caller = current;

    CHECK(hostLockOutside == 1 && hostNewOwner == caller && !hostNewLock.Signalled);
    current = &requester;
    checkBusyServicePath(kmdfCurrentPath);
    checkBusyServicePath(kmdfOtherPath);
    current = caller;
}

static void kmdfCrossThreadNativeAdmission(void)
{
    LARGE_INTEGER zero = { .QuadPart = 0 };

    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    hostNewOwner = current;
    kmdfNativeWithHostLock(checkCrossThreadNativeAdmission);
    CHECK(hostNewOwner == current && !hostNewLock.Signalled);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static PIRP pendingStart;
static void *completePendingStart(void *context)
{
    PIRP irp = context;
    THREAD worker = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    current = &worker;
    CHECK(WhHostOutside());
    checkBusyServicePath(kmdfOtherPath);
    checkHostNewRequest(TRUE);
    checkNodeRequest(KernelMode, TRUE);
    checkTreeRequest(KernelMode, TRUE);
    CHECK(inventoryWait() == STATUS_INVALID_DEVICE_STATE);
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->Completion(NULL, irp, irp->CompletionContext);
    return NULL;
}

static void whenStartWaits(PVOID event, PLARGE_INTEGER timeout)
{
    pthread_t worker;
    if (!pendingStart || event != pendingStart->CompletionContext || timeout) return;
    onSingleWait = NULL;
    if (pthread_create(&worker, NULL, completePendingStart, pendingStart)) abort();
    if (pthread_join(worker, NULL)) abort();
}

static void checkInlineTreeAndNode(void)
{
    int waits = current->Waits;
    current->RejectBlocking = TRUE;
    checkTreeRequest(KernelMode, TRUE);
    checkNodeRequest(KernelMode, TRUE);
    CHECK(current->Waits == waits && !current->BlockedWaits);
    current->RejectBlocking = FALSE;
    current->BlockedWaits = 0;
}

static BOOLEAN dispatchInline;
static NTSTATUS IoCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    if (dispatchHook) return dispatchHook(irp);
    CHECK(pnpStack.MajorFunction == IRP_MJ_PNP && pnpStack.MinorFunction == IRP_MN_START_DEVICE);
    if (raiseHosted) {
        raisedDispatchIrp = irp;
        pthread_exit(&raisedHosted);
    }
    if (dispatchInline) {
        CHECK(WhHostOutside());
        checkInlineTreeAndNode();
        irp->IoStatus.Status = STATUS_SUCCESS;
        irp->Completion(NULL, irp, irp->CompletionContext);
        return STATUS_SUCCESS;
    }
    pendingStart = irp;
    onSingleWait = whenStartWaits;
    return STATUS_PENDING;
}

static void pnpPendingStart(void)
{
    DEVICE_OBJECT pdo = { .StackSize = 1 };
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    WhPnpLock();
    CHECK(WhSendPnp(&pdo, IRP_MN_START_DEVICE, NULL, NULL, NULL) == STATUS_SUCCESS);
    CHECK(!onSingleWait && WhPnpHeldByMe() && hostNewOwner == current);
    pendingStart = NULL;
    WhPnpUnlock();
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void pnpOwnerInlineRequests(void)
{
    DEVICE_OBJECT pdo = { .StackSize = 1 };
    PVOID process = current->Process;
    current->Process = PsInitialSystemProcess;
    WhPnpLock();
    CHECK(!WhHostOutside());
    CHECK(inventoryWait() == STATUS_INVALID_DEVICE_STATE);
    checkInlineTreeAndNode();
    dispatchInline = TRUE;
    CHECK(WhSendPnp(&pdo, IRP_MN_START_DEVICE, NULL, NULL, NULL) == STATUS_SUCCESS);
    dispatchInline = FALSE;
    WhPnpUnlock();
    current->Process = process;
}

static NTSTATUS entryContender(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *caller = current;
    CHECK(WhHostOutside() && hostNewOwner == caller);
    current = &requester;
    checkBusyServicePath(kmdfOtherPath);
    checkHostNewRequest(TRUE);
    current = caller;
    return STATUS_SUCCESS;
}

static void hostedEntryAdmission(void)
{
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    kmdfDriverEntry = entryContender;
    CHECK(WhXpRunDriverEntry(testDriverEntry, NULL, NULL) == STATUS_SUCCESS);
    kmdfDriverEntry = NULL;
    CHECK(hostNewOwner == current && !hostNewLock.Signalled);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void reinitContender(void) { CHECK(entryContender() == STATUS_SUCCESS); }

static void reinitAdmission(void)
{
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    queuedReinit = reinitContender;
    WhXpFlushReinit();
    queuedReinit = NULL;
    CHECK(hostNewOwner == current && !hostNewLock.Signalled);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void checkFreeAdmissionDuringPnp(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *caller = current;
    void (*outer)(void) = nativeCallCheck;
    CHECK(WhHostOutside() && !hostNewOwner && hostNewLock.Signalled);
    nativeCallCheck = NULL;
    current = &requester;
    CHECK(WhLoadKmdfDriver(NULL) == nativeLoadStatus);
    CHECK(WhUnloadKmdfDriver(NULL) == nativeUnloadStatus);
    --nativeLoads;
    --nativeUnloads;
    CHECK(!requester.BlockedWaits && !hostNewOwner && hostNewLock.Signalled);
    current = caller;
    nativeCallCheck = outer;
}

static void pnpOnlyFreeAdmission(void)
{
    WhPnpLock();
    kmdfNativeWithHostLock(checkFreeAdmissionDuringPnp);
    WhPnpUnlock();
}

static unsigned int ordinaryWaits;
static void releaseOrdinaryAdmission(PVOID event, PLARGE_INTEGER timeout)
{
    if (event != &hostNewLock) return;
    CHECK(!WhHostOutside() && timeout && timeout->QuadPart < 0);
    CHECK(hostNewOwner && hostNewOwner != current && !hostNewLock.Signalled);
    if (++ordinaryWaits == 1 && timeout) return;
    onSingleWait = NULL;
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void normalAdmissionAfterWindow(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess };
    THREAD *caller = current;
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    kmdfNativeWithHostLock(checkCrossThreadNativeAdmission);
    CHECK(!WhHostOutside() && hostNewOwner == caller);
    current = &requester;
    ordinaryWaits = 0;
    onSingleWait = releaseOrdinaryAdmission;
    CHECK(WhLoadKmdfDriver(NULL) == STATUS_SUCCESS);
    CHECK(ordinaryWaits == 2 && !onSingleWait && !hostNewOwner && hostNewLock.Signalled);
    current = caller;
}

static NTSTATUS checkSystemInterval(PVOID unused)
{
    (void)unused;
    current->RejectBlocking = TRUE;
    CHECK(systemProcess() && hostNewOwner != current && WhHostOutside());
    checkBusyServicePath(kmdfOtherPath);
    checkHostNewRequest(TRUE);
    return STATUS_SUCCESS;
}

static void admissionSystemWait(void)
{
    PVOID process = current->Process;
    current->Process = &program;
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    CHECK(WhRunInSystem(checkSystemInterval, NULL) == STATUS_SUCCESS);
    CHECK(!WhHostOutside() && hostNewOwner == current);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    current->Process = process;
}

static void duringOwnedWait(PVOID event, PLARGE_INTEGER timeout)
{
    THREAD requester = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *caller = current;
    CHECK(!timeout && WhHostOutside() && WhPnpHeldByMe());
    onSingleWait = NULL;
    current = &requester;
    checkHostNewRequest(TRUE);
    checkTreeRequest(KernelMode, TRUE);
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
    current = caller;
}

static void pnpOwnedWait(void)
{
    KEVENT done;
    WhPnpLock();
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    onSingleWait = duringOwnedWait;
    CHECK(WhWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(!onSingleWait && !WhHostOutside());
    WhPnpUnlock();
}

static NTSTATUS NTAPI waitForProbe(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    CHECK(!alertable && !timeout && WhHostOutside());
    return KeWaitForSingleObject(handle, Executive, KernelMode, alertable, timeout);
}

static void apcProbeHandleWait(void)
{
    KEVENT finished;
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    KeInitializeEvent(&finished, NotificationEvent, TRUE);
#ifdef BASELINE_LOCKS
    /* WhIo120Init used to call its resolved wait routine directly. */
    CHECK(waitForProbe(&finished, FALSE, NULL) == STATUS_SUCCESS);
#else
    CHECK(WhWaitForHandle(waitForProbe, &finished) == STATUS_SUCCESS);
#endif
    CHECK(!WhHostOutside());
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static THREAD *lateOwner;
static BOOLEAN lateMark;
static void ownerLeavesDuringContention(PVOID event, PLARGE_INTEGER timeout)
{
    THREAD *waiter = current;
    CHECK(event == &hostNewLock && timeout && timeout->QuadPart < 0);
    onSingleWait = NULL;
    current = lateOwner;
    lateMark = WhHostOutsideBegin();
    current = waiter;
}

static void recheckWaiterWhenOwnerLeaves(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess };
    THREAD *caller = current;
    UNICODE_STRING path;
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = lateOwner = current;
    current = &requester;
#ifdef BASELINE_LOCKS
    requester.RejectBlocking = TRUE;
#endif
    RtlInitUnicodeString(&path, kmdfOtherPath);
    onSingleWait = ownerLeavesDuringContention;
    CHECK(WhLoadKmdfDriver(&path) == STATUS_DEVICE_BUSY);
    CHECK(!onSingleWait && lateMark && requester.Waits == 2 && !requester.BlockedWaits);
    current = caller;
    WhHostOutsideEnd(lateMark);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static THREAD *bootStartOwner;
static BOOLEAN bootStartMark;
static unsigned bootWaits;

static void finishMarkedStart(PVOID event, PLARGE_INTEGER timeout)
{
    THREAD *requester = current;
    ++bootWaits;
    if (bootWaits == 1 && event != &hostNewLock) {
        CHECK(timeout && timeout->QuadPart == -100000);
        return;
    }
    CHECK(bootWaits == 2);
    CHECK(timeout && timeout->QuadPart == -100000);
    current = bootStartOwner;
    WhHostOutsideEnd(bootStartMark);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    current = requester;
    onSingleWait = NULL;
}

static void bootRequestDuringMarkedStart(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess };
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = bootStartOwner = current;
    bootStartMark = WhHostOutsideBegin();
    current = &requester;
    bootWaits = 0;
    onSingleWait = finishMarkedStart;
    checkHostNewRequest(FALSE);
    CHECK(bootWaits == 2 && !onSingleWait && hostNewLock.Signalled && !hostNewOwner);
    current = bootStartOwner;
}

static void bootRequestBoundExpires(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *owner = current;
    BOOLEAN marked;
    CHECK(WhWaitHostLock(&hostNewLock, TRUE, FALSE) == STATUS_SUCCESS);
    hostNewOwner = current;
    marked = WhHostOutsideBegin();
    current = &requester;
    checkHostNewRequest(TRUE);
    current = owner;
    WhHostOutsideEnd(marked);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static void checkSilentBootRefusal(void)
{
    IRP irp = { .RequestorMode = KernelMode };
    unsigned int runs = hostNewRuns, logs = hostNewRefusals;
    int waits = current->Waits;

    CHECK(hostNewRequest(&irp) == STATUS_INVALID_DEVICE_STATE);
    CHECK(irp.IoStatus.Information == 0);
    CHECK(hostNewRuns == runs && hostNewRefusals == logs && current->Waits == waits);
}

static void checkBootDuringNative(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess };
    THREAD *caller = current;

    CHECK(hostLockOutside == 1);
    checkSilentBootRefusal();
    current = &requester;
    checkHostNewRequest(TRUE);
    current = caller;
}

static void kmdfBootProviderRefusals(void)
{
    LARGE_INTEGER zero = { .QuadPart = 0 };

    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    hostNewOwner = current;
    checkSilentBootRefusal();
    kmdfNativeWithHostLock(checkBootDuringNative);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    pnpOwner = current;
    checkSilentBootRefusal();
    kmdfNativeWithHostLock(checkBootDuringNative);
    pnpOwner = NULL;
    checkHostNewRequest(FALSE);
}

static void simulateNativeRaise(void)
{
    CHECK(current != &programThread && current->Irql == PASSIVE_LEVEL);
    CHECK(kmdfNativeCalls == 1);
    simulatedNativeException = STATUS_OBJECT_NAME_INVALID;
}

static void checkApcNativeException(void)
{
    const KMDF_EXPECTATION expected = { .Route = KmdfNative, .LoadStatus = STATUS_OBJECT_NAME_INVALID };
    UNICODE_STRING path;

    RtlInitUnicodeString(&path, kmdfOtherPath);
    current->Irql = APC_LEVEL;
    nativeCallCheck = simulateNativeRaise;
    raisedNativeCode = STATUS_SUCCESS;
    nativeRaiseThread = NULL;
    kmdfCall(&path, FALSE, &expected, 1);
    CHECK(raisedNativeCode == expected.LoadStatus && nativeRaiseThread == current);
    raisedNativeCode = STATUS_SUCCESS;
    nativeRaiseThread = NULL;
    kmdfCall(&path, TRUE, &expected, 1);
    CHECK(raisedNativeCode == expected.LoadStatus && nativeRaiseThread == current);
    nativeCallCheck = NULL;
    current->Irql = PASSIVE_LEVEL;
}

static void kmdfApcNativeExceptionToCaller(void)
{
    LARGE_INTEGER zero = { .QuadPart = 0 };

    checkApcNativeException();
    pnpOwner = current;
    checkApcNativeException();
    pnpOwner = NULL;
    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    hostNewOwner = expectedRaiseAdmissionOwner = current;
    checkApcNativeException();
    CHECK(!hostNewLock.Signalled && hostNewOwner == current);
    hostNewOwner = expectedRaiseAdmissionOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
}

static FILE_OBJECT registryFile = { &kmdfRegistryFile };

static NTSTATUS kmdfRegistryRequest(ULONG operation)
{
    IRP irp = { .RequestorMode = UserMode, .AssociatedIrp = { &operation } };
    IO_STACK_LOCATION stack = { .FileObject = &registryFile, .Parameters = { { sizeof(operation), 0 } } };
    return kmdfRegistryControl(&irp, &stack);
}

static void kmdfCheckBusyRegistry(void)
{
    int zw = zwCalls[PASSIVE_LEVEL];
    NTSTATUS status = kmdfRegistryRequest(WH_KMDF_REGISTRY_ACQUIRE);

    CHECK(status == STATUS_DEVICE_BUSY);
    CHECK(kmdfNativeCalls == 1 && hostLockOutside == 0);
    CHECK(!kmdfRegistryFile && zwCalls[PASSIVE_LEVEL] == zw);
    checkKernelRequestsAllowed();
    if (status == STATUS_SUCCESS)
        CHECK(kmdfRegistryRequest(WH_KMDF_REGISTRY_RELEASE) == STATUS_SUCCESS);
    checkNativeAdmission();
}

static void kmdfNativeRegistryBusy(int unload)
{
    UNICODE_STRING path;
    NTSTATUS status;
    RtlInitUnicodeString(&path, kmdfOtherPath);
    checkNativeLock = TRUE;
    nativeCallCheck = kmdfCheckBusyRegistry;
    kmdfCall(&path, unload, &nativeExpected, 1);
    nativeCallCheck = NULL;
    checkNativeLock = FALSE;
    status = kmdfRegistryRequest(WH_KMDF_REGISTRY_ACQUIRE);
    CHECK(status == STATUS_SUCCESS && kmdfRegistryFile == &registryFile && !hostNewLock.Signalled);
    if (status == STATUS_SUCCESS)
        CHECK(kmdfRegistryRequest(WH_KMDF_REGISTRY_RELEASE) == STATUS_SUCCESS);
}

static void kmdfNativeLoadRegistryBusy(void) { kmdfNativeRegistryBusy(FALSE); }
static void kmdfNativeUnloadRegistryBusy(void) { kmdfNativeRegistryBusy(TRUE); }

static NTSTATUS kmdfBindNestedLibrary(void)
{
    KMDF_EXPECTATION expected = { KmdfHosted, kmdfInactivePath, L"InactiveAlias",
        NULL, 0, STATUS_SUCCESS };
    UNICODE_STRING path;
    int waits = current->Waits;
    kmdfDriverEntry = NULL;
    RtlInitUnicodeString(&path, kmdfInactivePath);
    kmdfCall(&path, FALSE, &expected, 1);
    CHECK(current->Waits == waits && !hostNewLock.Signalled && hostNewOwner == current);
    return STATUS_SUCCESS;
}

static void kmdfNestedLoadKeepsAdmission(void)
{
    unsigned int first = handleMark(), loads = kmdfLoads;
    UNICODE_STRING path;
    WH_DRIVER *driver;
    enumeratedMajors = 2;
    nextVersionService = L"InactiveAlias";
    kmdfDriverEntry = kmdfBindNestedLibrary;
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    CHECK(callKmdfService(&path, FALSE) == STATUS_SUCCESS);
    CHECK(!kmdfDriverEntry && kmdfLoads == loads + 2);
    CHECK(hostNewLock.Signalled && !hostNewOwner);
    CHECK(!handleViolations(first, HandleKinds));
    while ((driver = WhDrivers) != NULL) {
        WhDrivers = driver->Next;
        WhFree(driver);
    }
    kmdfDriverEntry = NULL;
    nextVersionService = kmdfService;
    enumeratedMajors = 1;
}

static NTSTATUS kmdfFailClientEntry(void)
{
    UNICODE_STRING path;
    kmdfBindNestedLibrary();
    RtlInitUnicodeString(&path, kmdfOtherPath);
    kmdfCall(&path, FALSE, &nativeExpected, 1);
    CHECK(!hostNewLock.Signalled && hostNewOwner == current);
    return STATUS_UNSUCCESSFUL;
}

static void kmdfRundownFailedClientLibrary(void)
{
    const KMDF_EXPECTATION expected = { KmdfHosted, kmdfInactivePath, L"InactiveAlias",
        NULL, 0, STATUS_SUCCESS };
    UNICODE_STRING path;
    RtlInitUnicodeString(&path, kmdfInactivePath);
    kmdfCall(&path, TRUE, &expected, 1);
    CHECK(!hostNewLock.Signalled && hostNewOwner == current);
}

static void kmdfFailedClientRundownKeepsAdmission(void)
{
    unsigned int first = handleMark(), loads = kmdfLoads, unloads = kmdfUnloads;
    UNICODE_STRING path;
    enumeratedMajors = 2;
    nextVersionService = L"InactiveAlias";
    kmdfDriverEntry = kmdfFailClientEntry;
    kmdfFailedEntryRundown = kmdfRundownFailedClientLibrary;
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    CHECK(callKmdfService(&path, FALSE) == STATUS_UNSUCCESSFUL);
    CHECK(!kmdfDriverEntry && kmdfLoads == loads + 1 && kmdfUnloads == unloads + 1);
    CHECK(hostNewLock.Signalled && !hostNewOwner);
    CHECK(!handleViolations(first, HandleKinds));
    WhFree(WhDrivers);
    WhDrivers = NULL;
    kmdfDriverEntry = NULL;
    kmdfFailedEntryRundown = NULL;
    nextVersionService = kmdfService;
    enumeratedMajors = 1;
}

static void kmdfLookupShortMaximumLength(void)
{
    KMDF_EXPECTATION expected = { KmdfHosted, kmdfObjectName, kmdfService, NULL, 0, STATUS_SUCCESS };
    UNICODE_STRING path;
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    path.MaximumLength = path.Length - sizeof(WCHAR);
    kmdfPair(&path, &expected, 1);
}

static void kmdfLookupNativeSnapshot(void)
{
    WCHAR spelling[sizeof(kmdfOtherPath) / sizeof(WCHAR)];
    UNICODE_STRING path;
    int unload;
    RtlInitUnicodeString(&path, kmdfOtherPath);
    path.Buffer = spelling;
    changeCallerBuffer = TRUE;
    for (unload = 0; unload <= 1; ++unload) {
        memcpy(spelling, kmdfOtherPath, sizeof(spelling));
        kmdfCall(&path, unload, &nativeExpected, 1);
        CHECK(spelling[0] == 'X');
    }
    changeCallerBuffer = FALSE;
}

static void kmdfLookupCurrent(void)
{
    kmdfHostedSpelling(kmdfCurrentPath, kmdfObjectName, kmdfService);
}
static void kmdfLookupActiveNumbered(void)
{
    kmdfHostedSpelling(kmdfNumberedPath, kmdfObjectName, kmdfService);
}
static const KMDF_EXPECTATION nameOnlyExpected = {
    KmdfRefused, NULL, kmdfService, nameOnlyLog, 0, STATUS_ACCESS_DENIED
};
static void kmdfLookupInactiveNumbered(void) { kmdfSpelling(kmdfInactivePath, &nameOnlyExpected); }
static void kmdfLookupOtherSet(void) { kmdfSpelling(kmdfClonePath, &nameOnlyExpected); }

static void kmdfLookupExactIdentity(void)
{
    inactiveKey.ObjectName = L"\\registry\\machine\\system\\ControlSet001\\Services\\WdfProbe";
    kmdfSpelling(kmdfInactivePath, &nameOnlyExpected);
    inactiveKey.ObjectName = kmdfInactivePath;
}

static void kmdfLookupLaterIdentity(void)
{
    enumeratedMajors = 2;
    nextVersionService = L"InactiveAlias";
    kmdfHostedSpelling(kmdfInactivePath, kmdfInactivePath, nextVersionService);
    nextVersionService = kmdfService;
    enumeratedMajors = 1;
}

static void kmdfLookupAlias(void) { kmdfHostedSpelling(kmdfAliasPath, kmdfObjectName, kmdfService); }
static void kmdfLookupOutsideAlias(void)
{
    kmdfHostedSpelling(kmdfOutsideAliasPath, kmdfObjectName, kmdfService);
}
static void kmdfLookupLongService(void)
{
    KMDF_EXPECTATION expected = { KmdfRefused, NULL, kmdfLongService, lengthLog, 0, STATUS_ACCESS_DENIED };
    WhWcsCopy(kmdfLongServicePath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\", 160);
    WhWcsAppend(kmdfLongServicePath, kmdfLongService, 160);
    versionService = kmdfLongService;
    CHECK(WhWcsLen(versionService) == 70);
    kmdfSpelling(kmdfLongServicePath, &expected);
    versionService = kmdfService;
}
static void kmdfLookupServiceTooLongForPath(void)
{
    static WCHAR value[0x7fff + 1];
    size_t i;
    for (i = 0; i < 0x7fff; ++i) value[i] = 'A';
    versionService = value;
    kmdfFailure(kmdfOtherPath, lookupLog, STATUS_NAME_TOO_LONG, STATUS_NAME_TOO_LONG);
    versionService = kmdfService;
}
static void kmdfLookupServiceAfterNul(void)
{
    versionService = L"WdfProbe\0x";
    serviceByteDelta = 2 * sizeof(WCHAR);
    kmdfHostedSpelling(kmdfCurrentPath, kmdfObjectName, kmdfService);
    serviceByteDelta = 0;
    versionService = kmdfService;
}
static void kmdfLookupServiceLeadingNul(void)
{
    unsigned int opens = libraryOpens;
    versionService = L"\0WdfProbe";
    serviceByteDelta = sizeof(kmdfService);
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    CHECK(libraryOpens == opens);
    serviceByteDelta = 0;
    versionService = kmdfService;
}
static void kmdfLookupKeyNames(void)
{
    static const WCHAR objectName[] = L"\\REGISTRY\\MACHINE\\SYSTEM\\ControlSet001\\Services\\WDFPROBE";
    static const WCHAR driverName[] = L"\\Driver\\WDFPROBE";
    static const WCHAR imagePath[] = L"\\SystemRoot\\System32\\Drivers\\WDFPROBE.sys";
    KMDF_EXPECTATION expected = { KmdfHosted, objectName, kmdfService, NULL, 0, STATUS_SUCCESS };
    UNICODE_STRING path;
    activeKey.ObjectName = objectName;
    activeKey.BasicName = L"WDFPROBE";
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    kmdfCall(&path, FALSE, &expected, 1);
    CHECK(WhDrivers && WhDrivers->DriverName.Length == sizeof(driverName) - sizeof(WCHAR) &&
        !memcmp(WhDrivers->DriverName.Buffer, driverName, sizeof(driverName)));
    CHECK(!memcmp(loadedImagePath, imagePath, sizeof(imagePath)));
    kmdfCall(&path, TRUE, &expected, 1);
    WhFree(WhDrivers);
    WhDrivers = NULL;
    activeKey.ObjectName = kmdfObjectName;
    activeKey.BasicName = kmdfService;
}
static void kmdfLookupLongBasicName(void)
{
    activeKey.BasicName = kmdfLongService;
    kmdfFailure(kmdfCurrentPath, NULL, 0, STATUS_NAME_TOO_LONG);
    activeKey.BasicName = kmdfService;
}
static void kmdfLookupLongPath(void)
{
    CHECK(WhWcsLen(kmdfLongAlias) > 130);
    kmdfHostedSpelling(kmdfLongAlias, kmdfObjectName, kmdfService);
}
static void kmdfFillMaximumPath(size_t chars)
{
    size_t i;
    static const WCHAR root[] = L"\\Registry\\Machine\\Software\\";
    memcpy(kmdfMaximumPath, root, sizeof(root));
    for (i = WhWcsLen(root); i < chars; ++i) kmdfMaximumPath[i] = 'A';
    kmdfMaximumPath[chars] = 0;
}
static void kmdfLookupMaximumPath(void)
{
    const KMDF_EXPECTATION expected = { .Route = KmdfNative, .LoadStatus = STATUS_OBJECT_NAME_INVALID };
    kmdfFillMaximumPath(0xfffe / sizeof(WCHAR));
    kmdfSpelling(kmdfMaximumPath, &expected);
}
static void kmdfLookupLargestAcceptedPath(void)
{
    kmdfFillMaximumPath(0xfffc / sizeof(WCHAR));
    kmdfHostedSpelling(kmdfMaximumPath, kmdfObjectName, kmdfService);
}
static void kmdfLookupDoubledSeparator(void)
{
    unsigned int opens = emptyComponentOpens;
    kmdfSpelling(L"\\Registry\\Machine\\System\\CurrentControlSet\\\\Services\\WdfProbe", &nativeExpected);
    CHECK(emptyComponentOpens == opens + 2);
}
static void kmdfLookupEmbeddedNul(void)
{
    WCHAR text[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WdfProbe\0tail";
    UNICODE_STRING path = { sizeof(text) - sizeof(WCHAR), sizeof(text), text };
    unsigned int opens = unknownOpens;
    kmdfPair(&path, &nativeExpected, 1);
    CHECK(unknownOpens == opens + 2);
}
static void kmdfLookupNumberedNoMatch(void) { kmdfSpelling(kmdfOtherPath, &nativeExpected); }

static void kmdfLookupCallerOpenFailure(void)
{
    static const NTSTATUS nativeFailures[] = { STATUS_OBJECT_NAME_NOT_FOUND, STATUS_OBJECT_PATH_NOT_FOUND,
        STATUS_OBJECT_NAME_INVALID, STATUS_OBJECT_PATH_SYNTAX_BAD, STATUS_OBJECT_PATH_INVALID,
        STATUS_OBJECT_TYPE_MISMATCH, STATUS_INVALID_PARAMETER };
    size_t i;
    callerOpenStatus = STATUS_INSUFFICIENT_RESOURCES;
    kmdfFailure(kmdfCurrentPath, openLog, callerOpenStatus, callerOpenStatus);
    for (i = 0; i < sizeof(nativeFailures) / sizeof(nativeFailures[0]); ++i) {
        callerOpenStatus = nativeFailures[i];
        kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    }
    callerOpenStatus = STATUS_SUCCESS;
}

static void kmdfLookupNameFailure(void)
{
    objectNameStatus = STATUS_KEY_DELETED;
    kmdfFailure(kmdfCurrentPath, nameLog, objectNameStatus, objectNameStatus);
    objectNameStatus = STATUS_SUCCESS;
    basicNameStatus = STATUS_ACCESS_DENIED;
    kmdfFailure(kmdfCurrentPath, nameLog, basicNameStatus, basicNameStatus);
    basicNameStatus = STATUS_SUCCESS;
    keyReferenceStatus = STATUS_INVALID_PARAMETER;
    kmdfFailure(kmdfCurrentPath, nameLog, keyReferenceStatus, keyReferenceStatus);
    keyReferenceStatus = STATUS_SUCCESS;
    noObjectNameExport = TRUE;
    kmdfFailure(kmdfCurrentPath, nameLog, STATUS_PROCEDURE_NOT_FOUND, STATUS_PROCEDURE_NOT_FOUND);
    noObjectNameExport = FALSE;
}

static void kmdfLookupLibraryOpenFailure(void)
{
    libraryOpenStatus = STATUS_ACCESS_DENIED;
    kmdfFailure(kmdfAliasPath, lookupLog, libraryOpenStatus, libraryOpenStatus);
    libraryOpenStatus = STATUS_OBJECT_PATH_NOT_FOUND;
    kmdfSpelling(kmdfAliasPath, &nameOnlyExpected);
    kmdfSpelling(kmdfOtherPath, &nativeExpected);
    libraryOpenStatus = STATUS_SUCCESS;
}

static void kmdfLookupEmptyServiceComponent(void)
{
    versionService = L"\\WdfProbe";
    kmdfSpelling(kmdfOtherPath, &nativeExpected);
    versionService = kmdfService;
}

static void kmdfLookupInvalidServiceName(void)
{
    versionService = L"InvalidName";
    kmdfSpelling(kmdfOtherPath, &nativeExpected);
    versionService = kmdfService;
}

static void kmdfLookupVersionsAbsent(void)
{
    versionsOpenStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    kmdfSpelling(kmdfCurrentPath, &nativeExpected);
    versionsOpenStatus = STATUS_SUCCESS;
}

static void kmdfLookupSlashService(void)
{
    versionService = kmdfSlashService;
    serviceByteDelta = -2;
    kmdfHostedSpelling(kmdfSlashPath, kmdfSlashPath, kmdfSlashService);
    serviceByteDelta = 0;
    versionService = kmdfService;
}

static void kmdfLookupUnicodeSpelling(void)
{
    WCHAR spelling[128];
    WhWcsCopy(spelling, kmdfCurrentPath, sizeof(spelling) / sizeof(WCHAR));
    spelling[18] = 0x017f;
    kmdfHostedSpelling(spelling, kmdfObjectName, kmdfService);
}

static void kmdfReloadKeepsFirst(PCWSTR first, PCWSTR second)
{
    KMDF_EXPECTATION expected = { KmdfHosted, first, kmdfService, NULL, 0, STATUS_SUCCESS };
    UNICODE_STRING path, original;
    RtlInitUnicodeString(&path, kmdfCurrentPath);
    activeKey.ObjectName = first;
    kmdfCall(&path, FALSE, &expected, 1);
    if (!WhDrivers) {
        activeKey.ObjectName = kmdfObjectName;
        return;
    }
    original = WhDrivers->RegistryPath;
    kmdfCall(&path, TRUE, &expected, 1);
    activeKey.ObjectName = second;
    kmdfCall(&path, FALSE, &expected, 1);
    CHECK(WhDrivers->RegistryPath.Buffer == original.Buffer &&
        WhDrivers->RegistryPath.Length == original.Length &&
        WhDrivers->RegistryPath.MaximumLength == original.MaximumLength);
    kmdfCall(&path, TRUE, &expected, 1);
    activeKey.ObjectName = kmdfObjectName;
    WhFree(WhDrivers);
    WhDrivers = NULL;
}

static void kmdfReloadShorter(void) { kmdfReloadKeepsFirst(kmdfLongAlias, kmdfObjectName); }
static void kmdfReloadLonger(void) { kmdfReloadKeepsFirst(kmdfObjectName, kmdfLongAlias); }

static void WhQueueReloadRetry(void) {}
static void WhLevelBegin(HANDLE root) { (void)root; }
static void WhLevelEnd(void) {}
static void report(HANDLE key, NTSTATUS status, ULONG devices)
{
    (void)key;
    (void)status;
    (void)devices;
}

#include "systhread-reload.h"

typedef struct { WH_DRIVER *Driver; } WH_UNLOAD_CONTEXT;
static KSPIN_LOCK treeLock = PTHREAD_MUTEX_INITIALIZER;
static BOOLEAN workQueued, unloadPending, reloadWake;
static int unloadOps;

static WH_DRIVER *claimUnload(WH_DRIVER *driver) { return driver; }
static void WhUnloadRun(UNLOAD_STATE *state, const int *ops, WH_UNLOAD_CONTEXT *context)
{
    (void)state;
    (void)ops;
    (void)context;
}
static void WhRequestUnload(void) {}
static void WhPnpRun(void)
{
    DEVICE_OBJECT device = { .StackSize = 1 };
    CHECK(WhPnpHeldByMe());
    WhSendPnp(&device, IRP_MN_START_DEVICE, NULL, NULL, NULL);
}

typedef struct WH_PDO WH_PDO;
typedef struct WH_NODE {
    PDEVICE_OBJECT Pdo;
    struct WH_NODE *NextAll, *Child;
    WH_DRIVER *Function, *Want;
    WH_PDO *HostPdo;
    ULONG Number, UpperCount, LowerCount;
    int State;
    BOOLEAN HaveCaps, UsbComposite, ReloadWait, TargetLive, EnumPending, InterfacesReady;
    DEVICE_CAPABILITIES Caps;
    WCHAR DeviceId[16];
    atomic_int Starts;
    ULONG PnpState;
} WH_NODE;
struct WH_PDO {
    WH_NODE *Node;
    PCM_RESOURCE_LIST Raw, Translated;
    WH_DRIVER *Driver;
    PVOID UsbFunction;
    BOOLEAN Started;
};
static WH_NODE *inventoryStarting;
#include "systhread-pnp-worker.h"

static void raiseInReinit(void) { pthread_exit(&raisedHosted); }

static void *raiseUnderHostLock(void *context)
{
    THREAD owner = { .Process = PsInitialSystemProcess };
    current = &owner;
    raiseHosted = TRUE;
    ((void (*)(void))context)();
    return NULL;
}

static void faultPnpWorker(void) { pnpWorker(NULL); }

static void faultBootProvider(void)
{
    IRP irp = { .RequestorMode = KernelMode };
    hostNewRequest(&irp);
}

static void *acquireAfterUnwind(void *context)
{
    THREAD next = { .Process = PsInitialSystemProcess };
    LARGE_INTEGER zero = { .QuadPart = 0 };
    NTSTATUS status;
    current = &next;
    if (context == &pnpMutex) {
        status = pnpLockWait(&zero);
        if (status == STATUS_SUCCESS) WhPnpUnlock();
    } else {
        status = KeWaitForSingleObject(context, Executive, KernelMode, FALSE, &zero);
        if (status == STATUS_SUCCESS) KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    }
    CHECK(status == STATUS_SUCCESS);
    return NULL;
}

static void checkExceptionUnlock(void (*callback)(void), PKEVENT event, PKTHREAD *owner)
{
    pthread_t worker;
    void *status;
    if (pthread_create(&worker, NULL, raiseUnderHostLock, (void *)callback)) abort();
    if (pthread_join(worker, &status)) abort();
    CHECK(status == &raisedHosted);
    CHECK(!*owner && !WhHostOutside() && !heldIrps);
    if (pthread_create(&worker, NULL, acquireAfterUnwind, event)) abort();
    if (pthread_join(worker, NULL)) abort();
    /* Leave subsequent cases a usable fake kernel even if the source leaked. */
    *owner = NULL;
    heldIrps = 0;
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
}

static void callbackExceptionReleasesLocks(void)
{
    PIRP irp;
    checkExceptionUnlock(faultPnpWorker, &pnpMutex, &pnpOwner);
    irp = raisedDispatchIrp;
    CHECK(irp != NULL);
    if (irp && !irp->Freed) {
        irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
        irp->Completion(NULL, irp, irp->CompletionContext);
    }
    CHECK(!irp || irp->Freed == 1);
    raisedDispatchIrp = NULL;
    queuedReinit = raiseInReinit;
    checkExceptionUnlock(WhReloadDrivers, &hostNewLock, &hostNewOwner);
    checkExceptionUnlock(faultBootProvider, &hostNewLock, &hostNewOwner);
    queuedReinit = NULL;
}

/* A lower driver that keeps the IRP and raises: the sender unwinds and the
 * completion comes later. */
static PIRP retainedIrp;
static PVOID retainedArg, callerArg;
static int retainedMajor;
static WH_NODE *startSeen;
#ifdef HAVE_NODE_START_DISPATCH
static WH_NODE retainedNode;
#endif

static NTSTATUS retainAndRaise(PIRP irp)
{
    retainedIrp = irp;
    retainedArg = pnpStack.Parameters.Others.Argument1;
    retainedMajor = pnpStack.MajorFunction;
    startSeen = inventoryStarting;
    pthread_exit(&raisedHosted);
    return STATUS_PENDING;
}

static void *sendRetained(void *context)
{
    /* Outlive the unwound frame: the checks read them after the join. */
    static _Thread_local THREAD worker;
    static _Thread_local DEVICE_CAPABILITIES caps;
    static _Thread_local DEVICE_OBJECT device;
    int kind = (int)(intptr_t)context;
    worker = (THREAD){ .Process = PsInitialSystemProcess };
    caps = (DEVICE_CAPABILITIES){ .Size = sizeof(caps) };
    device = (DEVICE_OBJECT){ .StackSize = 1 };
    current = &worker;
    callerArg = &caps;
    if (kind == 1) WhSendPower(&device, 0, 0, (POWER_STATE){ 0 });
    else if (kind == 2) {
#ifdef HAVE_NODE_START_DISPATCH
        retainedNode.Pdo = &device;
        nodeStartDispatch(&retainedNode, NULL, NULL);
#endif
    } else WhSendPnp(&device, IRP_MN_QUERY_CAPABILITIES, &caps, NULL, NULL);
    return NULL;
}

static void *runRetained(int kind)
{
    pthread_t worker;
    void *status = NULL;
    retainedIrp = NULL;
    retainedArg = NULL;
    lastFreedIrp = NULL;
    startSeen = NULL;
    dispatchHook = retainAndRaise;
    if (pthread_create(&worker, NULL, sendRetained, (void *)(intptr_t)kind)) abort();
    if (pthread_join(worker, &status)) abort();
    dispatchHook = NULL;
    return status;
}

static void completeRetained(BOOLEAN power)
{
    void *status = runRetained(power ? 1 : 0);
    CHECK(status == &raisedHosted && retainedIrp != NULL);
    CHECK(retainedMajor == (power ? IRP_MJ_POWER : IRP_MJ_PNP));
    CHECK(lastFreedIrp != retainedIrp || !retainedIrp);
    if (!power) CHECK(retainedArg != NULL && retainedArg != callerArg);
    CHECK(heldIrps == 0);
#ifdef HAVE_SYNC_BLOCK
    if (!retainedIrp || (!power && retainedArg == callerArg)) return;
    if (!power) memset(retainedArg, 0xa5, sizeof(DEVICE_CAPABILITIES));
    retainedIrp->IoStatus.Status = STATUS_SUCCESS;
    retainedIrp->Completion(NULL, retainedIrp, retainedIrp->CompletionContext);
    CHECK(lastFreedIrp == retainedIrp);
#else
    CHECK(!"a late completion has only the unwound sender's frame");
    if (retainedIrp && lastFreedIrp != retainedIrp) free(retainedIrp);
#endif
    retainedIrp = NULL;
    heldIrps = 0;
}

static NTSTATUS completeCapsInline(PIRP irp)
{
    PDEVICE_CAPABILITIES caps = pnpStack.Parameters.Others.Argument1;
    CHECK(pnpStack.MinorFunction == IRP_MN_QUERY_CAPABILITIES && caps != NULL);
    if (caps) caps->Address = 7;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->Completion(NULL, irp, irp->CompletionContext);
    return STATUS_SUCCESS;
}

static void completedCapsReachCaller(void)
{
    DEVICE_CAPABILITIES caps = { .Size = sizeof(caps), .Address = 1 };
    DEVICE_OBJECT device = { .StackSize = 1 };
    dispatchHook = completeCapsInline;
    CHECK(WhSendPnp(&device, IRP_MN_QUERY_CAPABILITIES, &caps, NULL, NULL) == STATUS_SUCCESS);
    dispatchHook = NULL;
    CHECK(caps.Address == 7);
}

static void retainedPnpCompletesAfterUnwind(void) { completeRetained(FALSE); }
static void retainedPowerCompletesAfterUnwind(void) { completeRetained(TRUE); }

static const int treeOps, shutdownOps;
static WH_NODE *allNodes;
static atomic_int shutdownPnpRuns;
static BOOLEAN checkShutdownPnp;
static void WhShutdownOrder(const int *tree, const int *ops, PVOID nodes, ULONG *count)
{
    (void)tree;
    (void)ops;
    (void)nodes;
    ++shutdownPnpRuns;
    *count = 1;
}
#include "systhread-shutdown-pnp.h"

static KEVENT shutdownRelease, shutdownDone;
static NTSTATUS shutdownEarly(PVOID unused)
{
    (void)unused;
    shutdownThread = current;
    ++shutdownRan;
    if (current == &programThread) ++shutdownInline;
    else {
        if (checkShutdownPnp) WhShutdownNonStorage();
        KeWaitForSingleObject(&shutdownRelease, Executive, KernelMode, FALSE, NULL);
        KeSetEvent(&shutdownDone, 0, 0);
    }
    return STATUS_SUCCESS;
}
static BOOLEAN WhClaimShutdownNotice(volatile LONG *claimed) { return !WK_XCHG(claimed, 1); }
static volatile LONG shutdownClaimed;
/* The registered threads' barrier (record 0040, 4.5), bounded by its own
 * deadline and taking no host lock: the dispatch runs it itself before
 * either path, so it holds when the shutdown work is not joined or cannot
 * be started. */
static int shutdownBarriers;
static VOID WhShutdownEvents(VOID) { ++shutdownBarriers; }
/* Record 0183's bounded release: once for a claimed shutdown, after the
 * barrier and before the shutdown work, where a wait is allowed. */
static int timerShutdowns;
static VOID WhTimerResShutdown(VOID)
{
    CHECK(current->Irql <= APC_LEVEL);
    CHECK(shutdownClaimed == 1 && !timerShutdowns);
    CHECK(shutdownBarriers == 1);
    CHECK(!shutdownRan && !shutdownNoJoinLogs && !shutdownSkippedLogs);
#ifdef HAVE_RESERVED_SHUTDOWN
    CHECK(!systemShutdownReady || !systemShutdownCall.Start.Signalled);
#endif
    ++timerShutdowns;
}
#include "../include/wk_evlog.h"
static int shutdownEventCalls;
void WkEvLogEvent(ULONG tag, ULONG id, ULONG level, ULONG count,
                  ULONG arg0, ULONG arg1, ULONG arg2, ULONG arg3)
{
    ++shutdownEventCalls;
    CHECK(tag == WK_EVLOG_HOST && id == WK_EVLOG_STOP && level == WK_EVLOG_INFO);
    CHECK(!count && !arg0 && !arg1 && !arg2 && !arg3);
}
#include "systhread-shutdown.h"
#ifdef HAVE_TIMER_SHUTDOWN
#define CHECK_TIMER_SHUTDOWNS(n) CHECK(timerShutdowns == (n))
#else
#define CHECK_TIMER_SHUTDOWNS(n) ((void)0)
#endif

static void prepareShutdown(void);
static void finishShutdown(void);
static void armShutdown(void);

static void shutdownRequestDuringOutside(void)
{
    THREAD requester = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *caller = current;
    BOOLEAN marked;
    LARGE_INTEGER zero = { .QuadPart = 0 };
    void *process = current->Process;
    prepareShutdown();
    shutdownPnpRuns = shutdownPnpSkips = 0;
    checkShutdownPnp = TRUE;
    current->Process = PsInitialSystemProcess;
    armShutdown();
    KeSetEvent(&shutdownRelease, 0, 0);
    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    hostNewOwner = current;
#ifndef BASELINE_LOCKS
    CHECK(shutdownDispatch() == STATUS_INVALID_DEVICE_STATE && !shutdownClaimed);
    CHECK(shutdownEventCalls == 0);
    CHECK_TIMER_SHUTDOWNS(0);
#endif
    marked = WhHostOutsideBegin();
    current = &requester;
    shutdownBarriers = 0;
    CHECK(shutdownDispatch() == STATUS_SUCCESS && shutdownClaimed == 1);
    CHECK(shutdownBarriers == 1);
    CHECK(shutdownDispatch() == STATUS_SUCCESS && !requester.Waits && shutdownBarriers == 1);
    CHECK_TIMER_SHUTDOWNS(1);
    CHECK(shutdownNoJoinLogs == 1);
    current = caller;
    finishShutdown();
    CHECK(shutdownRan == 1 && !shutdownInline);
    CHECK(shutdownPnpRuns == 1 && !shutdownPnpSkips && pnpMutex.Signalled);
    checkShutdownPnp = FALSE;
    WhHostOutsideEnd(marked);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    current->Process = process;
}

static void shutdownPnpDeadline(void)
{
    THREAD worker = { .Process = PsInitialSystemProcess, .RejectBlocking = TRUE };
    THREAD *owner = current;
    BOOLEAN marked;
    shutdownPnpRuns = shutdownPnpSkips = 0;
    WhPnpLock();
    marked = WhHostOutsideBegin();
    current = &worker;
    WhShutdownNonStorage();
    CHECK(!shutdownPnpRuns && shutdownPnpSkips == 1 && worker.BlockedWaits == 1);
    current = owner;
    WhHostOutsideEnd(marked);
    WhPnpUnlock();
}

static NTSTATUS change(BOOLEAN write)
{
    static const WCHAR name[] = { 'N', 0 }, path[] = { 'P', 0 };
    ULONG value = 1;
    return ntRegChange(0, path, name, write, 0, &value, sizeof(value));
}

static void handleOwnership(void)
{
    unsigned int first = handleMark();
    char root[64];
    CHECK(change(TRUE) == STATUS_SUCCESS && change(FALSE) == STATUS_SUCCESS);
    CHECK(ntRegUserRoot(root, sizeof(root)) == STATUS_SUCCESS &&
        !strcmp(root, "\\Registry\\User\\S-1"));
    CHECK(handleKindCount(first, KeyHandle) == 2 && !handleViolations(first, KeyHandle));
    CHECK(handleKindCount(first, ThreadObject) == 1 && !handleViolations(first, ThreadObject));
    CHECK(handleKindCount(first, ProcessObject) == 1 && !handleViolations(first, ProcessObject));
    CHECK(handleKindCount(first, TokenHandle) == 1 && !handleViolations(first, TokenHandle));
    CHECK(!handleViolations(0, ThreadHandle));
}

static NTSTATUS nestedFilter(ULONG kind, PVOID information)
{
    (void)kind; (void)information;
    if (current != &programThread) return STATUS_INVALID_DEVICE_STATE;
    callbacksAllowed = FALSE;
    return change(TRUE);
}

static void nestedWrite(void)
{
    filter = nestedFilter;
    callbacksAllowed = TRUE;
    CHECK(change(TRUE) == STATUS_SUCCESS);
    callbacksAllowed = FALSE;
}

static KMUTEX callbackMutex;
static NTSTATUS lockingFilter(ULONG kind, PVOID information)
{
    LARGE_INTEGER five = { -50000000 };
    NTSTATUS status;
    (void)kind; (void)information;
    status = KeWaitForSingleObject(&callbackMutex, Executive, KernelMode, FALSE, &five);
    if (status == STATUS_SUCCESS) KeReleaseMutex(&callbackMutex, FALSE);
    return status == STATUS_SUCCESS && IoGetCurrentProcess() == &program ?
        STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}
static void reacquire(void)
{
    KeInitializeMutex(&callbackMutex, 0);
    KeWaitForSingleObject(&callbackMutex, Executive, KernelMode, FALSE, NULL);
    filter = lockingFilter;
    callbacksAllowed = TRUE;
    CHECK(change(TRUE) == STATUS_SUCCESS);
    callbacksAllowed = FALSE;
    KeReleaseMutex(&callbackMutex, FALSE);
}

static KEVENT nodeEntered, writeDone;
static atomic_int writeSucceeded;
static NTSTATUS nodeAction(PVOID unused)
{
    LARGE_INTEGER bound = { -1000000000 };
    (void)unused;
    KeSetEvent(&nodeEntered, 0, 0);
    return KeWaitForSingleObject(&writeDone, Executive, KernelMode, FALSE, &bound);
}
static void *writeInFlight(void *unused)
{
    (void)unused;
    current = &nodeWriter;
    current->Process = &program;
    KeWaitForSingleObject(&nodeEntered, Executive, KernelMode, FALSE, NULL);
    writeSucceeded = change(TRUE) == STATUS_SUCCESS;
    KeSetEvent(&writeDone, 0, 0);
    return NULL;
}
static void node(void)
{
    pthread_t writer;
    unsigned int first = handleMark();
    KeInitializeEvent(&nodeEntered, NotificationEvent, FALSE);
    KeInitializeEvent(&writeDone, NotificationEvent, FALSE);
    if (pthread_create(&writer, NULL, writeInFlight, NULL)) abort();
    CHECK(WhRunInSystem(nodeAction, NULL) == STATUS_SUCCESS);
    pthread_join(writer, NULL);
    CHECK(writeSucceeded && !handleViolations(first, ThreadHandle));
}

static void prepareShutdown(void)
{
    KeInitializeEvent(&shutdownRelease, NotificationEvent, FALSE);
    KeInitializeEvent(&shutdownDone, NotificationEvent, FALSE);
    relativeWaits = absoluteWaits = deadlineLogs = inlineLogs = shutdownInline = shutdownRan = shutdownSkippedLogs = 0;
    shutdownThread = NULL;
    shutdownClaimed = 0;
    shutdownNoJoinLogs = shutdownEventCalls = 0;
    shutdownBarriers = timerShutdowns = 0;
}
static void finishShutdown(void)
{
    KeSetEvent(&shutdownRelease, 0, 0);
    if (shutdownRan && !shutdownInline)
        KeWaitForSingleObject(&shutdownDone, Executive, KernelMode, FALSE, NULL);
#ifdef HAVE_RESERVED_SHUTDOWN
    if (systemShutdownReady) {
        KeWaitForSingleObject(&systemShutdownCall.Done, Executive, KernelMode, FALSE, NULL);
        systemShutdownReady = FALSE;
    }
#endif
    CHECK(shutdownEventCalls == 1);
}

static void armShutdown(void)
{
#ifdef HAVE_RESERVED_SHUTDOWN
    if (!systemShutdownReady) systemReserveShutdown();
#endif
}

static void reservedShutdown(void)
{
    void *processes[] = { &program, &systemProcessId };
    unsigned int p;
    KIRQL irql;
    for (p = 0; p < sizeof(processes) / sizeof(processes[0]); ++p) {
        for (irql = PASSIVE_LEVEL; irql <= APC_LEVEL; ++irql) {
            int made, allocated;
            THREAD *reserved;
            prepareShutdown();
            current->Process = &systemProcessId;
            armShutdown();
            reserved = lastCreated;
            made = creates;
            allocated = allocations;
            current->Process = processes[p];
            current->Irql = irql;
            KeSetEvent(&shutdownRelease, 0, 0);
            CHECK(shutdownDispatch() == STATUS_SUCCESS);
            CHECK(shutdownDispatch() == STATUS_SUCCESS);
            CHECK_TIMER_SHUTDOWNS(1);
            CHECK(shutdownRan == 1 && shutdownThread == reserved && !shutdownInline);
            CHECK(creates == made && allocations == allocated);
            CHECK(!deadlineLogs && !absoluteWaits && relativeWaits >= 1);
            finishShutdown();
            current->Irql = PASSIVE_LEVEL;
        }
    }
    current->Process = &program;
}

static void shutdownAndWrite(void)
{
    unsigned int first = handleMark();
    prepareShutdown();
    current->Process = &systemProcessId;
    armShutdown();
    current->Process = &program;
    shutdownBarriers = 0;
    CHECK(shutdownDispatch() == STATUS_SUCCESS);
    /* Joined: the shutdown work runs the barrier, not the dispatch. */
    CHECK(deadlineLogs == 1 && shutdownRan == 1 && shutdownInline == 0 && shutdownBarriers == 1);
    CHECK_TIMER_SHUTDOWNS(1);
    CHECK(!absoluteWaits && relativeWaits == 1);
    CHECK(change(TRUE) == STATUS_SUCCESS && shutdownRan == 1 && !handleViolations(first, ThreadHandle));
    finishShutdown();
}

static void delayFactory(void)
{
    KeInitializeEvent(&createGate, NotificationEvent, FALSE);
    KeInitializeEvent(&createEntered, NotificationEvent, FALSE);
    delayedFreed = createReturned = FALSE;
    delayCreate = TRUE;
}

static void factoryDeadline(void)
{
    unsigned int first = handleMark();
    prepareShutdown();
    delayFactory();
    CHECK(shutdownDispatch() == STATUS_SUCCESS);
    CHECK(deadlineLogs == 1 && !createReturned && delayedArgument && !delayedFreed);
    KeSetEvent(&createGate, 0, 0);
    CHECK(change(TRUE) == STATUS_SUCCESS);
    KeSetEvent(&shutdownRelease, 0, 0);
    KeWaitForSingleObject(&shutdownDone, Executive, KernelMode, FALSE, NULL);
    CHECK(createReturned && !handleViolations(first, ThreadHandle));
    CHECK(shutdownEventCalls == 1);
}

static void shutdownCreateFailure(void)
{
    void *processes[] = { &program, &systemProcessId };
    unsigned int first = handleMark(), p;
    KIRQL irql;
    failCreate = TRUE;
    for (p = 0; p < sizeof(processes) / sizeof(processes[0]); ++p) {
        for (irql = PASSIVE_LEVEL; irql <= APC_LEVEL; ++irql) {
            int before = creates;
            prepareShutdown();
            current->Process = processes[p];
            current->Irql = irql;
            shutdownBarriers = 0;
            CHECK(shutdownDispatch() == STATUS_SUCCESS);
            /* No shutdown work started: the barrier ran all the same. */
            CHECK(shutdownSkippedLogs == 1 && !shutdownRan && !inlineLogs && shutdownBarriers == 1);
            CHECK_TIMER_SHUTDOWNS(1);
            CHECK(shutdownEventCalls == 1);
            CHECK(creates == before + 1 && !absoluteWaits && !deadlineLogs && !handleViolations(first, ThreadHandle));
        }
    }
    current->Irql = PASSIVE_LEVEL;
    current->Process = &program;
    failCreate = FALSE;
}

static void shutdownNoFactoryOrPool(void)
{
    prepareShutdown();
    systemReady = FALSE;
    shutdownBarriers = 0;
    CHECK(shutdownDispatch() == STATUS_SUCCESS);
    CHECK(shutdownSkippedLogs == 1 && !shutdownRan && !inlineLogs && !deadlineLogs && shutdownBarriers == 1);
    CHECK_TIMER_SHUTDOWNS(1);
    CHECK(shutdownEventCalls == 1);
    systemReady = TRUE;
    prepareShutdown();
    failAllocation = TRUE;
    shutdownBarriers = 0;
    CHECK(shutdownDispatch() == STATUS_SUCCESS);
    failAllocation = FALSE;
    CHECK(shutdownSkippedLogs == 1 && !shutdownRan && !inlineLogs && !deadlineLogs && shutdownBarriers == 1);
    CHECK_TIMER_SHUTDOWNS(1);
    CHECK(shutdownEventCalls == 1);
}

/* Neither step may wait here, so neither runs. */
static void shutdownAboveApc(void)
{
    prepareShutdown();
    current->Irql = DISPATCH_LEVEL;
    CHECK(shutdownDispatch() == STATUS_SUCCESS && shutdownClaimed == 1);
    current->Irql = PASSIVE_LEVEL;
    CHECK(!shutdownBarriers && !shutdownRan);
    CHECK_TIMER_SHUTDOWNS(0);
}

static NTSTATUS actionCount(PVOID context)
{
    ++*(int *)context;
    return STATUS_SUCCESS;
}

static void referenceFailure(void)
{
    int ran = 0;
    failReference = TRUE;
    CHECK(WhRunInSystem(actionCount, &ran) == STATUS_INVALID_PARAMETER && !ran);
    CHECK(referenceLogs == 1 && referenceLogStatus == STATUS_INVALID_PARAMETER);
}

static void systemApcUserWrite(void)
{
    static const WCHAR name[] = L"AuditValue", path[] = L"";
    unsigned int first = handleMark();
    int atApc = zwCalls[APC_LEVEL], atPassive = zwCalls[PASSIVE_LEVEL];
    ULONG value = 123;
    current->Process = &systemProcessId;
    current->Irql = APC_LEVEL;
    tokenThread = NULL;
    CHECK(ntRegChange(RTL_REGISTRY_USER, path, name, TRUE, 0, &value, sizeof(value)) == STATUS_SUCCESS);
    CHECK(tokenThread && tokenThread != current);
    CHECK(zwCalls[APC_LEVEL] == atApc && zwCalls[PASSIVE_LEVEL] > atPassive);
    CHECK(handleKindCount(first, ThreadHandle) == 2 && !handleViolations(first, HandleKinds));
    current->Irql = PASSIVE_LEVEL;
    current->Process = &program;
}

/* Only reached without ZwQuerySecurityObject, which this test supplies. */
static int securityKernelMode(void) { return 1; }
#include "../host/hiopure.h"
#include "systhread-security.h"

static void securityDirectIrql(void)
{
    CHECK(!securityInSystem());
    current->Process = &systemProcessId;
    CHECK(securityInSystem());
    current->Irql = APC_LEVEL;
    CHECK(!securityInSystem());
    current->Irql = PASSIVE_LEVEL;
    current->Process = &program;
}

static int KeReadStateEvent(KEVENT *event) { return event->Signalled; }
static int selfTestAcceptsNotification(KEVENT *event)
{
#include "systhread-event-check.h"
}

static void notificationSelfTest(void)
{
    KEVENT event;
    WhNtVersion = 0x0310;
    CHECK(!selfTestAcceptsNotification(NULL));
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    CHECK(!selfTestAcceptsNotification(&event));
    KeSetEvent(&event, 0, FALSE);
    CHECK(selfTestAcceptsNotification(&event));
}

static void postCount(PVOID context)
{
    ++*(int *)context;
}

static void postHoldingMutex(void)
{
    KMUTEX held;
    int ran = 0, before = mutexBugChecks;
    NTSTATUS status;
    KeInitializeMutex(&held, 0);
    if (KeWaitForSingleObject(&held, Executive, KernelMode, FALSE, NULL) != STATUS_SUCCESS) abort();
    status = WhPostInSystem(postCount, &ran);
    CHECK(status == STATUS_SUCCESS && ran == 1 && mutexBugChecks == before);
    KeReleaseMutex(&held, FALSE);
}

typedef struct {
    THREAD Caller;
    int Ran;
    NTSTATUS Status;
} POSTER;

static void *postWorker(void *context)
{
    POSTER *poster = context;
    current = &poster->Caller;
    current->Process = &program;
    poster->Status = WhRunInSystem(actionCount, &poster->Ran);
    return NULL;
}

static void startBlockedFactory(POSTER *poster, pthread_t *id)
{
    delayFactory();
    if (pthread_create(id, NULL, postWorker, poster)) abort();
    KeWaitForSingleObject(&createEntered, Executive, KernelMode, FALSE, NULL);
}

static void concurrentPosters(void)
{
    POSTER first = { 0 }, second = { 0 };
    pthread_t a, b;
    int queued;
    startBlockedFactory(&first, &a);
    if (pthread_create(&b, NULL, postWorker, &second)) abort();
    lock();
    while (!second.Caller.Waits) pthread_cond_wait(&changed, &gate);
    queued = second.Caller.WorkSignals;
    unlock();
    CHECK(queued == 1);
    KeSetEvent(&createGate, 0, 0);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    CHECK(first.Status == STATUS_SUCCESS && first.Ran == 1);
    CHECK(second.Status == STATUS_SUCCESS && second.Ran == 1);
}

static void unlinkBeforeStart(void)
{
    POSTER first = { 0 };
    pthread_t a;
    static int ran;
    int barrier = 0, signals = current->WorkSignals;
    unsigned int mark = handleMark();
    startBlockedFactory(&first, &a);
    CHECK(runInSystem(actionCount, &ran, 120, FALSE) == STATUS_TIMEOUT);
    CHECK(current->WorkSignals == signals + 1);
    KeSetEvent(&createGate, 0, 0);
    pthread_join(a, NULL);
    CHECK(WhPostInSystem(postCount, &barrier) == STATUS_SUCCESS && barrier == 1);
    CHECK(first.Status == STATUS_SUCCESS && first.Ran == 1 &&
        handleKindCount(mark, ThreadHandle) == 1 && !ran);
}

static PVOID actionThread;

static NTSTATUS recordThread(PVOID context)
{
    ++*(int *)context;
    actionThread = KeGetCurrentThread();
    return STATUS_SUCCESS;
}

/* From the System process at PASSIVE_LEVEL an ordinary call runs inline,
 * and a call for a new thread runs on another thread and waits for it. */
static void newThread(void)
{
    int ran = 0;
    PVOID self = KeGetCurrentThread(), process = current->Process;
    current->Process = PsInitialSystemProcess;
    CHECK(current->Irql == PASSIVE_LEVEL);
    actionThread = NULL;
    CHECK(WhRunInSystem(recordThread, &ran) == STATUS_SUCCESS && ran == 1 && actionThread == self);
    actionThread = NULL;
    CHECK(WhRunOnNewThread(recordThread, &ran) == STATUS_SUCCESS && ran == 2);
    CHECK(actionThread != NULL && actionThread != self);
    current->Process = process;
}

static void irql(void)
{
    int ran = 0;
    wrongIrql = FALSE;
    current->Irql = APC_LEVEL;
    CHECK(WhRunInSystem(actionCount, &ran) == STATUS_SUCCESS && ran == 1 && !wrongIrql);
    CHECK(change(TRUE) == STATUS_SUCCESS && change(FALSE) == STATUS_SUCCESS && !wrongIrql);
    current->Irql = DISPATCH_LEVEL;
    CHECK(WhRunInSystem(actionCount, &ran) == STATUS_INVALID_DEVICE_STATE && ran == 1);
    CHECK(WhRunInSystem(actionCount, &ran) == STATUS_INVALID_DEVICE_STATE && refusalLogs == 1);
    current->Irql = PASSIVE_LEVEL;
}

static void version(void)
{
    static const ULONG versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    unsigned int i;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        WhNtVersion = versions[i];
        CHECK(!verifyBinding("RtlVerifyVersionInfo", NULL));
        CHECK(verifyBinding("RtlVerifyVersionInfo", &withOption) == &withOption);
    }
}

/* The rejected design keeps its slot while any action is blocked. */
static int slot, wouldDeadlock, slotWriteFinished;

static int singleSlot(int (*action)(void))
{
    if (slot) {
        ++wouldDeadlock;        /* bounded fake wait */
        return STATUS_TIMEOUT;
    }
    slot = 1;
    if (action() == STATUS_TIMEOUT) return STATUS_TIMEOUT;
    slot = 0;
    return STATUS_SUCCESS;
}

static int slotWrite(void)
{
    slotWriteFinished = TRUE;
    return STATUS_SUCCESS;
}

static int slotFilterAction(void)
{
    /* The callback would be delivered to the caller, then reenter here. */
    return singleSlot(slotWrite);
}

static int slotNodeAction(void)
{
    /* A program writer needs the slot before it can finish its in-flight IRP. */
    singleSlot(slotWrite);
    return slotWriteFinished ? STATUS_SUCCESS : STATUS_TIMEOUT;
}

static int slotShutdownAction(void)
{
    /* The caller's wait expires while the action retains the slot. */
    return STATUS_TIMEOUT;
}

static void rejectedSlot(int (*action)(void), BOOLEAN laterWrite)
{
    slot = wouldDeadlock = slotWriteFinished = 0;
    CHECK(singleSlot(action) == STATUS_TIMEOUT);
    if (laterWrite) CHECK(singleSlot(slotWrite) == STATUS_TIMEOUT);
    CHECK(wouldDeadlock == 1 && !slotWriteFinished);
    printf("  single-slot fake wait: would deadlock\n");
}

static void filterCase(void) { rejectedSlot(slotFilterAction, FALSE); nestedWrite(); }
static void nodeCase(void) { rejectedSlot(slotNodeAction, FALSE); node(); }
static void shutdownCase(void) { rejectedSlot(slotShutdownAction, TRUE); shutdownAndWrite(); }

/* ------------------------------------------------------------------------
 * The host-made IRP's wait block: each IRP and block freed exactly once,
 * the target referenced until the last release, the request's arguments
 * in the block. */
static PIRP lateIrp;
static ULONG_PTR inlineResult;

static NTSTATUS completeThenRaise(PIRP irp)
{
    lateIrp = irp;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = inlineResult;
    irp->Completion(NULL, irp, irp->CompletionContext);
    pthread_exit(&raisedHosted);
    return STATUS_SUCCESS;
}

static void *sendQueryId(void *context)
{
    static _Thread_local THREAD worker;
    static _Thread_local DEVICE_OBJECT device;
    ULONG_PTR info = 0;
    worker = (THREAD){ .Process = PsInitialSystemProcess };
    device = (DEVICE_OBJECT){ .StackSize = 1 };
    current = &worker;
    if (context) WhSendPower(&device, IRP_MN_SET_POWER, 0, (POWER_STATE){ 0 });
    else WhSendPnp(&device, IRP_MN_QUERY_ID, NULL, NULL, &info);
    return NULL;
}

static void *runSender(void *(*sender)(void *), void *context, NTSTATUS (*hook)(PIRP))
{
    pthread_t worker;
    void *status = NULL;
    lateIrp = NULL;
    dispatchHook = hook;
    if (pthread_create(&worker, NULL, sender, context)) abort();
    if (pthread_join(worker, &status)) abort();
    dispatchHook = NULL;
    return status;
}

static void inlineCompleteThenRaise(void)
{
    int kind;
    for (kind = 0; kind < 2; ++kind) {
        int irps = irpFrees, pool = poolFrees, refs = targetReferences, derefs = targetDereferences;
        void *status;
        inlineResult = kind ? 0 : (ULONG_PTR)calloc(1, 8);
        status = runSender(sendQueryId, kind ? (void *)1 : NULL, completeThenRaise);
        CHECK(status == &raisedHosted && lateIrp != NULL);
        /* The completion ran before the raise: the unwind leaves nothing. */
        CHECK(lateIrp && lateIrp->Freed == 1 && irpFrees == irps + 1 && !irpDoubleFrees);
        CHECK(poolFrees == pool + !kind);
        CHECK(targetReferences == refs + 1 && targetDereferences == derefs + 1);
        if (poolFrees != pool + !kind && !kind) free((PVOID)inlineResult);
        heldIrps = 0;
    }
}

static PIRP pendingIrp;
static void *completePending(void *context)
{
    THREAD worker = { .Process = PsInitialSystemProcess };
    (void)context;
    current = &worker;
    pendingIrp->IoStatus.Status = STATUS_SUCCESS;
    pendingIrp->IoStatus.Information = inlineResult;
    pendingIrp->Completion(NULL, pendingIrp, pendingIrp->CompletionContext);
    return NULL;
}

static pthread_t completer;
static NTSTATUS pendLater(PIRP irp)
{
    pendingIrp = irp;
    if (pthread_create(&completer, NULL, completePending, NULL)) abort();
    return STATUS_PENDING;
}

static void pendingCompletionFreesOnce(void)
{
    DEVICE_OBJECT device = { .StackSize = 1 };
    ULONG_PTR info = 0;
    int irps = irpFrees, pool = poolFrees, refs = targetReferences, derefs = targetDereferences;
    inlineResult = (ULONG_PTR)calloc(1, 8);
    dispatchHook = pendLater;
    CHECK(WhSendPnp(&device, IRP_MN_QUERY_ID, NULL, NULL, &info) == STATUS_SUCCESS);
    dispatchHook = NULL;
    /* Whichever of the two releases last frees the IRP and the block. */
    if (pthread_join(completer, NULL)) abort();
    /* The caller took the result: the block does not free it. */
    CHECK(info == inlineResult && poolFrees == pool);
    free((PVOID)info);
    CHECK(pendingIrp->Freed == 1 && irpFrees == irps + 1 && !irpDoubleFrees);
    CHECK(targetReferences == refs + 1 && targetDereferences == derefs + 1);
}

static NTSTATUS keepAndRaise(PIRP irp)
{
    lateIrp = irp;
    pthread_exit(&raisedHosted);
    return STATUS_PENDING;
}

static void cancelledLateCompletion(void)
{
    int kind;
    /* 0: a query completed with a result nobody takes; 1: power, cancelled;
     * 2: the query, cancelled. */
    for (kind = 0; kind < 3; ++kind) {
        int irps = irpFrees, pool = poolFrees, refs = targetReferences, derefs = targetDereferences;
        void *status = runSender(sendQueryId, kind == 1 ? (void *)1 : NULL, keepAndRaise);
        CHECK(status == &raisedHosted && lateIrp != NULL);
        /* The lower driver still has it: the block keeps IRP and target. */
        CHECK(lateIrp && !lateIrp->Freed && irpFrees == irps);
        CHECK(targetReferences == refs + 1 && targetDereferences == derefs);
        if (!lateIrp) continue;
        lateIrp->IoStatus.Status = kind ? STATUS_CANCELLED : STATUS_SUCCESS;
        lateIrp->IoStatus.Information = kind ? 0 : (ULONG_PTR)calloc(1, 8);
        lateIrp->Completion(NULL, lateIrp, lateIrp->CompletionContext);
        /* An unclaimed result of the query goes with the block. */
        CHECK(lateIrp->Freed == 1 && irpFrees == irps + 1 && !irpDoubleFrees);
        CHECK(poolFrees == pool + !kind);
        CHECK(targetDereferences == derefs + 1);
        heldIrps = 0;
    }
}

static atomic_int dispatches;
static NTSTATUS countDispatch(PIRP irp)
{
    ++dispatches;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->Completion(NULL, irp, irp->CompletionContext);
    return STATUS_SUCCESS;
}

static atomic_int ownedCallbacks;
static void ownedFill(PVOID storage, PIO_STACK_LOCATION next, PVOID context)
{
    (void)storage; (void)next; (void)context;
    ++ownedCallbacks;
}
static void ownedClaim(PVOID storage, PVOID context)
{
    (void)storage; (void)context;
    ++ownedCallbacks;
}

static void noBlockNoRequest(void)
{
    DEVICE_OBJECT device = { .StackSize = 1 };
    IRP forwarded = { .RequestorMode = KernelMode };
    int irps = irpAllocs, frees = irpFrees, calls = dispatches;
    dispatchHook = countDispatch;
    failAllocation = TRUE;
    CHECK(WhSendPnp(&device, IRP_MN_START_DEVICE, NULL, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(WhSendPower(&device, IRP_MN_SET_POWER, 0, (POWER_STATE){ 0 }) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(WhCallSync(&device, &forwarded) == STATUS_INSUFFICIENT_RESOURCES);
    failAllocation = FALSE;
    CHECK(dispatches == calls && !forwarded.Completion);
    CHECK(irpAllocs == irps + 2 && irpFrees == frees + 2 && !irpDoubleFrees);
#ifdef HAVE_CALL_OWNED
    {
        PIRP owned = IoAllocateIrp(1, FALSE);
        int ownedFrees = irpFrees;
        failAllocation = TRUE;
        CHECK(WhCallOwned(&device, owned, 64, ownedFill, ownedClaim, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        failAllocation = FALSE;
        /* Unsent and freed, neither callback run. */
        CHECK(owned->Freed == 1 && irpFrees == ownedFrees + 1 && !ownedCallbacks && dispatches == calls);
    }
#else
    CHECK(!"no owned request without a block");
#endif
    failIrp = TRUE;
    CHECK(WhSendPnp(&device, IRP_MN_START_DEVICE, NULL, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    failIrp = FALSE;
    CHECK(dispatches == calls);
    dispatchHook = NULL;
}

/* A target that cannot be referenced: no block, no request. */
static void referenceFailedNoRequest(void)
{
    DEVICE_OBJECT device = { .StackSize = 1 };
    int calls = dispatches, irps = irpAllocs, frees = irpFrees, pool = whFrees;
    int refs = targetReferences, derefs = targetDereferences;
    dispatchHook = countDispatch;
    failTargetReference = TRUE;
    CHECK(WhSendPnp(&device, IRP_MN_START_DEVICE, NULL, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    failTargetReference = FALSE;
    CHECK(dispatches == calls && targetReferences == refs && targetDereferences == derefs);
    CHECK(irpAllocs == irps + 1 && irpFrees == frees + 1 && !irpDoubleFrees && whFrees > pool);
    dispatchHook = NULL;
}

static NTSTATUS refuseDispatch(PIRP irp)
{
    ++dispatches;
    irp->IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
    irp->Completion(NULL, irp, irp->CompletionContext);
    return STATUS_INSUFFICIENT_RESOURCES;
}

/* IoForwardIrpSynchronously's answer is whether the lower driver was
 * called, not a guess from the status. */
static void forwardSaysSent(void)
{
#ifdef HAVE_FORWARD
    DEVICE_OBJECT device = { .StackSize = 1 };
    IRP irp = { .RequestorMode = KernelMode, .CurrentLocation = 1 };
    int calls = dispatches;
    dispatchHook = countDispatch;
    /* No next stack location: refused before anything is copied or sent. */
    irp.IoStatus.Status = STATUS_SUCCESS;
    CHECK(!ioForwardIrpSynchronously(&device, &irp));
    CHECK(dispatches == calls && irp.IoStatus.Status == STATUS_SUCCESS);
    irp.CurrentLocation = 2;
    /* Unsent, with the caller's status already the no-block one. */
    irp.IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
    irp.IoStatus.Information = 5;
    failAllocation = TRUE;
    CHECK(!ioForwardIrpSynchronously(&device, &irp));
    failAllocation = FALSE;
    CHECK(dispatches == calls && irp.IoStatus.Status == STATUS_INSUFFICIENT_RESOURCES && !irp.IoStatus.Information);
    /* Sent, and the lower driver answers with that status. */
    dispatchHook = refuseDispatch;
    CHECK(ioForwardIrpSynchronously(&device, &irp));
    CHECK(dispatches == calls + 1 && irp.IoStatus.Status == STATUS_INSUFFICIENT_RESOURCES);
    dispatchHook = NULL;
#else
    CHECK(!"IoForwardIrpSynchronously not in the fixture");
#endif
}

static CM_RESOURCE_LIST callerRaw, callerTranslated;
static PCM_RESOURCE_LIST seenRaw, seenTranslated;
static NTSTATUS keepStartAndRaise(PIRP irp)
{
    seenRaw = pnpStack.Parameters.Others.Argument1;
    seenTranslated = pnpStack.Parameters.Others.Argument2;
    return keepAndRaise(irp);
}

static void *sendStart(void *context)
{
    static _Thread_local THREAD worker;
    static _Thread_local DEVICE_OBJECT device;
    (void)context;
    worker = (THREAD){ .Process = PsInitialSystemProcess };
    device = (DEVICE_OBJECT){ .StackSize = 1 };
    current = &worker;
    WhSendPnp(&device, IRP_MN_START_DEVICE, &callerRaw, &callerTranslated, NULL);
    return NULL;
}

static void startListsOwnedByBlock(void)
{
    int refs = targetReferences, derefs = targetDereferences, irps = irpFrees;
    void *status;
    callerRaw = (CM_RESOURCE_LIST){ .Count = 1, .Bytes = sizeof(callerRaw), .Data = { 1, 2, 3 } };
    callerTranslated = (CM_RESOURCE_LIST){ .Count = 1, .Bytes = sizeof(callerTranslated), .Data = { 4, 5, 6 } };
    status = runSender(sendStart, NULL, keepStartAndRaise);
    CHECK(status == &raisedHosted && lateIrp != NULL);
    CHECK(seenRaw && seenRaw != &callerRaw && seenTranslated && seenTranslated != &callerTranslated);
    /* Publication replaces the caller's lists: the lower driver's stay. */
    memset(&callerRaw, 0xdd, sizeof(callerRaw));
    memset(&callerTranslated, 0xdd, sizeof(callerTranslated));
    if (seenRaw != &callerRaw) CHECK(seenRaw->Data[0] == 1 && seenRaw->Data[2] == 3);
    if (seenTranslated != &callerTranslated) CHECK(seenTranslated->Data[0] == 4);
    CHECK(targetReferences == refs + 1 && targetDereferences == derefs);
    if (lateIrp && !lateIrp->Freed) {
        lateIrp->IoStatus.Status = STATUS_SUCCESS;
        lateIrp->Completion(NULL, lateIrp, lateIrp->CompletionContext);
    }
    CHECK(irpFrees == irps + 1 && targetDereferences == derefs + 1);
    heldIrps = 0;
}

/* ------------------------------------------------------------------------
 * The boot provider's request through the production body, its start
 * phases, the PCI pass and the node starts. */
static WH_DRIVER bootDrivers[2];
static NTSTATUS bootLoadStatus[2];
static ULONG bootDriverCount;
static atomic_int bootTreeWaits;
static NTSTATUS bootWhOpenKey(PHANDLE handle, HANDLE parent, PCWSTR name, BOOLEAN create)
{
    (void)name; (void)create;
    *handle = parent ? (HANDLE)&bootDriverCount : (HANDLE)bootDrivers;
    return STATUS_SUCCESS;
}
static NTSTATUS bootZwEnumerateKey(HANDLE key, ULONG index, ULONG kind,
    KEY_BASIC_INFORMATION *info, ULONG capacity, PULONG used)
{
    (void)key; (void)kind; (void)capacity;
    if (index >= bootDriverCount) return STATUS_NO_MORE_ENTRIES;
    info->NameLength = sizeof(WCHAR);
    info->Name[0] = (WCHAR)('a' + index);
    *used = sizeof(*info);
    return STATUS_SUCCESS;
}
static NTSTATUS bootZwClose(HANDLE handle) { (void)handle; return STATUS_SUCCESS; }
static NTSTATUS bootHostDriver(HANDLE drivers, PCWSTR service)
{
    int i = service[0] - 'a';
    (void)drivers;
    if (bootLoadStatus[i] != STATUS_SUCCESS) return bootLoadStatus[i];
    bootDrivers[i].Ready = TRUE;
    return STATUS_SUCCESS;
}
static WH_DRIVER *bootWhDriverByService(PCWSTR service)
{
    int i = service[0] - 'a';
    return bootDrivers[i].Ready ? &bootDrivers[i] : NULL;
}
static void bootReportAll(HANDLE drivers) { (void)drivers; }
static void bootBootWait(HANDLE root) { (void)root; ++bootTreeWaits; }

/* The USB refresh's registration lock and match pass. */
static KEVENT usbRegistrationLock;
static BOOLEAN functionsRegistered = TRUE;
static void (*refreshHook)(void);
static void refreshMatches(void) { if (refreshHook) refreshHook(); }

/* The PCI pass: one function the inventory already holds. */
#define PCIConfiguration 4
typedef struct {
    WH_WINUSB WinUsb;
    ULONG Found;
} WH_SCAN;
static BOOLEAN legacyConfig, walkDone;
static const CCHAR oneProcessor = 1, *processorCount = &oneProcessor;
static WH_PCI_WALK pciWalk;
static ULONG bridgeCount;
static WH_WINUSB walkWinUsb;
static WH_INV inventory;
static WH_PDO *walkMade[4];
static ULONG walkMadeCount;
static WH_NODE bootNoDriverNode, bootPciNode;
static WH_PDO bootPciPdo;
static DEVICE_OBJECT bootPciOwn = { .DeviceExtension = &bootPciPdo }, *pdos[1] = { &bootPciOwn };
static ULONG pdoCount = 1;
static KSPIN_LOCK publicationLock;
static DEVICE_OBJECT bootNodeDevice = { .StackSize = 1 }, bootPciDevice = { .StackSize = 1 };
static CM_RESOURCE_LIST bootRaw = { .Count = 1, .Bytes = sizeof(CM_RESOURCE_LIST) };
static void probeConfig(void) {}
static ULONG HalGetBusData(int type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    (void)type; (void)bus; (void)slot; (void)buffer; (void)length;
    return 0;
}
void WhPciWalkAddBus(WH_PCI_WALK *walk, WH_U32 bus) { (void)walk; (void)bus; }
WH_U32 WhPciWalk(WH_PCI_WALK *walk, WH_PCI_READ read, void *readContext, WH_PCI_VISIT visit, void *visitContext)
{
    (void)walk; (void)read; (void)readContext; (void)visit; (void)visitContext;
    return 0;
}
void WhInvRoot(WH_INV *list, WH_U32 bus) { (void)list; (void)bus; }
static WH_U32 walkRead(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function, WH_U32 offset)
{
    (void)context; (void)bus; (void)slot; (void)function; (void)offset;
    return 0xffffffff;
}
static void walkVisit(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function)
{
    (void)context; (void)bus; (void)slot; (void)function;
}
static void matchInventory(WH_SCAN *scan)
{
    (void)scan;
    if (bootPciNode.State == WH_NODE_STARTED || bootPciNode.State == WH_NODE_FAILED) return;     /* claimed */
    walkMade[0] = &bootPciPdo;
    walkMadeCount = 1;
}
static void WhPnpSetStarted(WH_PDO *pdo, BOOLEAN started) { pdo->Started = started; }

/* What WhNodeStart reads besides the requests. */
#define PowerSystemWorking 1
#define SystemPowerState 0
static volatile long bootStorageArrived;
static BOOLEAN bootNoStacks;
static BOOLEAN hasStack(WH_NODE *n) { (void)n; return !bootNoStacks; }
static NTSTATUS buildStack(WH_NODE *n) { (void)n; return STATUS_SUCCESS; }
static void WhUsbCompositeOnline(WH_PDO *pdo, BOOLEAN online) { (void)pdo; (void)online; }
static BOOLEAN WhBootStorageStarted(PCWSTR id, int scsi, int started)
{
    (void)id; (void)scsi; (void)started;
    return FALSE;
}
static void removeBelow(WH_NODE *n) { (void)n; }
static void finalRemove(WH_NODE *n) { (void)n; }
static void countStack(WH_NODE *n, int delta) { (void)n; (void)delta; }
static NTSTATUS WhInterfaceLockAcquire(void) { return STATUS_SUCCESS; }
static void WhInterfaceLockRelease(void) {}
static BOOLEAN WkNoticeStarted(WH_NODE *n) { (void)n; return FALSE; }
static void WhNoticesPending(void) {}
static void WhNodeChooseDrivers(WH_NODE *n) { n->Function = n->Want; }
static BOOLEAN hostedComposite(WH_NODE *n) { (void)n; return FALSE; }
/* A held driver serves the first node. */
static BOOLEAN reservedNode(WH_NODE *n) { return reserving && n->Number == 1; }
static BOOLEAN WhUsbCompositeStart(WH_NODE *n) { (void)n; return FALSE; }
/* A started node asks for its device state; the cases send no state query. */
static void WhIoInvalidateDeviceState(PDEVICE_OBJECT device) { (void)device; }
NTSTATUS WhNodeStart(WH_NODE *n, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated);
/* The startup phase of the reinitialization queue (host/hkernel.c): the
 * queue here has no phases, so both ends run it whole. */
static void WhXpBeginStartup(void) {}
static void WhXpBeforeStart(void) { WhXpFlushReinit(); }
static void WhXpEndStartup(void) { WhXpFlushReinit(); }
#include "systhread-boot.h"

/* A lower driver that starts every node: the start is counted on the node
 * the host attributes it to. */
static NTSTATUS bootDispatch(PIRP irp)
{
    BOOLEAN start = pnpStack.MajorFunction == IRP_MJ_PNP && pnpStack.MinorFunction == IRP_MN_START_DEVICE;
    if (start && inventoryStarting) ++inventoryStarting->Starts;
    irp->IoStatus.Status = start ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
    irp->Completion(NULL, irp, irp->CompletionContext);
    return irp->IoStatus.Status;
}

static WH_DRIVER *bootSavedDrivers;
#ifdef HAVE_WINUSB_SEQ
#define WINUSB_KNOWN_X WINUSB_KNOWN_SEQ
#else
#define WINUSB_KNOWN_X WINUSB_KNOWN_OLD
#endif

/* No deferred phase left from an earlier case. */
static void deferredReset(void)
{
#if defined(HAVE_DEFER_RECORD)
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    memset(&deferred, 0, sizeof(deferred));
    KeReleaseSpinLock(&WhGlobalLock, old);
#elif defined(HAVE_DEFERRED_STARTS)
    takeDeferredStarts();
#endif
}

static void bootReset(void)
{
    int i;
    WhShutdownBegun = FALSE;            /* an earlier case shut the system down */
    deferredReset();
    for (i = 0; i < 2; ++i) {
        memset(&bootDrivers[i], 0, sizeof(bootDrivers[i]));
        bootDrivers[i].Service[0] = (WCHAR)('a' + i);
        bootDrivers[i].HardwareIds = &bootDrivers[i];
        bootLoadStatus[i] = STATUS_SUCCESS;
    }
    bootDrivers[0].Next = &bootDrivers[1];
    bootDriverCount = 1;
    memset(&bootNoDriverNode, 0, sizeof(bootNoDriverNode));
    memset(&bootPciNode, 0, sizeof(bootPciNode));
    bootNoDriverNode.State = WH_NODE_NODRIVER;
    bootNoDriverNode.Number = 1;
    bootNoDriverNode.Want = &bootDrivers[0];
    bootNoDriverNode.Pdo = &bootNodeDevice;
    bootPciNode.Number = 2;
    bootPciNode.Want = &bootDrivers[0];
    bootPciNode.Pdo = &bootPciDevice;
    bootPciPdo = (WH_PDO){ .Node = &bootPciNode, .Raw = &bootRaw, .Translated = &bootRaw, .Driver = &bootDrivers[0] };
    walkDone = TRUE;
    walkMadeCount = 0;
    KeInitializeEvent(&usbRegistrationLock, SynchronizationEvent, TRUE);
    refreshHook = NULL;
    probeHook = NULL;
    tickAdvance = 0;
    queuedReloads = 0;
    bootTreeWaits = 0;
#ifdef HAVE_WINUSB_LAST
    {
        /* Every earlier case waited for its probe to finish. */
        KIRQL old;
        KeAcquireSpinLock(&WhGlobalLock, &old);
        WINUSB_KNOWN_X = FALSE;
#ifdef HAVE_WINUSB_PROBE
        lastWinUsbAnswer.Probe = 0;
#else
        lastWinUsbProbing = FALSE;
#endif
        KeReleaseSpinLock(&WhGlobalLock, old);
    }
#endif
    bootSavedDrivers = WhDrivers;
    WhDrivers = &bootDrivers[0];
    allNodes = &bootNoDriverNode;
    dispatchHook = bootDispatch;
    productionBoot = TRUE;
}

static void bootDone(void)
{
    productionBoot = FALSE;
    dispatchHook = NULL;
    refreshHook = NULL;
    probeHook = NULL;
    tickAdvance = 0;
    tickFrozen = 0;
    allNodes = NULL;
    WhDrivers = bootSavedDrivers;
    deferredReset();
}

static NTSTATUS bootRequest(ULONG *loaded)
{
    THREAD requester = { .Process = PsInitialSystemProcess };
    THREAD *caller = current;
    IRP irp = { .RequestorMode = KernelMode };
    NTSTATUS status;
    current = &requester;
    status = hostNewRequest(&irp);
    current = caller;
    *loaded = (ULONG)irp.IoStatus.Information;
    return status;
}

static void passDeadline(void) { tickAdvance += INT64_C(1200000000) / timeScale + 1; }

static BOOLEAN deferredBoth(void)
{
    return !bootNoDriverNode.Starts && !bootPciNode.Starts &&
           bootNoDriverNode.State == WH_NODE_NODRIVER && bootPciNode.State != WH_NODE_STARTED;
}

/* Both devices back to not started, as a deferral leaves them, so a retry
 * is checked on its own. */
static void unstartBoth(void)
{
    bootNoDriverNode.State = WH_NODE_NODRIVER;
    bootNoDriverNode.Starts = 0;
    bootPciNode.State = WH_NODE_ADDED;
    bootPciNode.Starts = 0;
    bootPciPdo.Started = FALSE;
    bootTreeWaits = 0;
}

static void bootRefreshTimeCounts(void)
{
    ULONG loaded = 0;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE);
    CHECK(loaded == 1 && deferredBoth() && !bootTreeWaits);
    /* Queued for the retry once admission was released. */
    CHECK(queuedReloads >= 1);
    bootDone();
}

static atomic_int probeEntries, probeExits;
static void pauseMs(long ms)
{
    struct timespec delay = { ms / 1000, ms % 1000 * 1000000 };
    nanosleep(&delay, NULL);
}

/* A case that times out waiting for a thread of its own cannot reset the
 * fixture under it: the run stops there. */
static void fixtureLost(const char *what)
{
    printf("  FAIL %s: timed out, fixture left running; stopping\n", what);
    fflush(stdout);
    _exit(1);
}

/* Waits, at most 2 s, for production work that may never come (nothing of
 * the fixture's left running if it does not); returns whether it came. */
static BOOLEAN waitCountSoft(atomic_int *counter, int value)
{
    int i;
    for (i = 0; i < 400 && *counter < value; ++i) pauseMs(5);
    CHECK(*counter == value);
    return *counter >= value;
}

/* Waits, at most 2 s, for a counter to reach a value. */
static void waitCount(atomic_int *counter, int value)
{
    int i;
    for (i = 0; i < 400 && *counter < value; ++i) pauseMs(5);
    if (*counter < value) fixtureLost("waitCount");
    CHECK(*counter == value);
}

/* The retry's cached WINUSB answer, read and set under WhGlobalLock. */
static BOOLEAN winUsbKnown(void)
{
    BOOLEAN known = FALSE;
#ifdef HAVE_WINUSB_LAST
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    known = (BOOLEAN)WINUSB_KNOWN_X;
    KeReleaseSpinLock(&WhGlobalLock, old);
#endif
    return known;
}
static BOOLEAN winUsbPresent(void)
{
    BOOLEAN present = FALSE;
#ifdef HAVE_WINUSB_LAST
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    present = (BOOLEAN)lastWinUsb.Present;
    KeReleaseSpinLock(&WhGlobalLock, old);
#endif
    return present;
}
static void setWinUsbKnown(void)
{
#ifdef HAVE_WINUSB_LAST
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WINUSB_KNOWN_X = TRUE;
    KeReleaseSpinLock(&WhGlobalLock, old);
#endif
}

static NTSTATUS probeAbsent(void)
{
    ++probeEntries;
    ++probeExits;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}
static NTSTATUS probePresent(void)
{
    ++probeEntries;
    ++probeExits;
    return STATUS_SUCCESS;
}

/* Waits until a probe has finished and, after it, its block is freed. */
static void waitProbeDone(int exits, int frees)
{
    int i;
    for (i = 0; i < 400 && probeExits == exits; ++i) pauseMs(5);
    CHECK(probeExits == exits + 1);
    for (i = 0; i < 400 && whFrees == frees; ++i) pauseMs(5);
    CHECK(whFrees > frees);
}

static THREAD *_Atomic timedProbeThread;
static NTSTATUS probeTakesTime(void)
{
    timedProbeThread = current;
    ++probeEntries;
    passDeadline();
    ++probeExits;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static void bootProbeTimeCounts(void)
{
    ULONG loaded = 0;
    int entries = probeEntries, exits = probeExits, frees, queued;
    bootReset();
    queued = queuedReloads;
    probeHook = probeTakesTime;
    timedProbeThread = NULL;
    frees = whFrees;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE);
    /* The probe may still be on its way out when the request returns. */
    waitProbeDone(exits, frees);
    CHECK(probeEntries == entries + 1 && queuedReloads > queued);
    /* The nodes phase ran in time; the PCI starts wait for the retry. */
    CHECK(loaded == 1 && bootNoDriverNode.Starts == 1 && bootNoDriverNode.State == WH_NODE_STARTED);
    CHECK(!bootPciNode.Starts && bootPciNode.State != WH_NODE_STARTED && !bootTreeWaits);
    /* Its worker joined, so nothing of it counts in a later case. */
    {
        LARGE_INTEGER cap = { .QuadPart = -INT64_C(20000000000) };
        THREAD *thread = timedProbeThread;
        if (!thread || KeWaitForSingleObject(&thread->Done, Executive, KernelMode, FALSE, &cap) != STATUS_SUCCESS)
            fixtureLost("timed probe join");
        timedProbeThread = NULL;
    }
    bootDone();
}

static KEVENT probeGate;
static long elapsedMsSince(const struct timespec *began)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - began->tv_sec) * 1000 + (now.tv_nsec - began->tv_nsec) / 1000000;
}

/* The blocked probe's thread and its wait count before the gate: the
 * fake kernel counts the wait inside it, under its lock. */
static THREAD *_Atomic probeThread;
static int probeWaitsBefore;
static NTSTATUS probeBlocks(void)
{
    lock();
    probeWaitsBefore = current->Waits;
    unlock();
    probeThread = current;
    ++probeEntries;
    /* Held until the fixture opens the gate, however long that takes. */
    KeWaitForSingleObject(&probeGate, Executive, KernelMode, FALSE, NULL);
    ++probeExits;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

/* Waits until the blocked probe is inside its wait on the closed gate. */
static void waitProbeInGate(void)
{
    int i, inside = 0;
    for (i = 0; i < 400 && !inside; ++i) {
        THREAD *thread = probeThread;
        lock();
        inside = thread && thread->Waits > probeWaitsBefore;
        unlock();
        if (!inside) pauseMs(5);
    }
    if (!inside) fixtureLost("probe at its gate");
}

/* Opens the gate and joins that probe's thread. */
static void releaseProbe(void)
{
    LARGE_INTEGER cap = { .QuadPart = -INT64_C(20000000000) };
    THREAD *thread = probeThread;
    KeSetEvent(&probeGate, IO_NO_INCREMENT, FALSE);
    if (!thread || KeWaitForSingleObject(&thread->Done, Executive, KernelMode, FALSE, &cap) != STATUS_SUCCESS)
        fixtureLost("probe join");
    probeThread = NULL;
}

/* The request's wait for its probe begins only once the probe is at its
 * closed gate and the deadline has been moved past. */
static atomic_int requestAtProbeWait, deadlineMoved;
static void holdProbeWait(PVOID object, PLARGE_INTEGER wait)
{
    WH_WINUSB_PROBE *probe = lastQueuedItem;
    int i;
    if (!probe || object != &probe->Done || requestAtProbeWait) return;
    requestAtProbeWait = 1;
    for (i = 0; i < 4000 && !deadlineMoved; ++i) pauseMs(5);
    if (!deadlineMoved) fixtureLost("deadline advance");
    /* The deadline has passed, so the request's bounded wait times out. */
    if (wait) singleWaitTimesOut = 1;
}

static NTSTATUS bootThreadStatus;
static ULONG bootThreadLoaded;
static void *bootRequestThread(void *context)
{
    (void)context;
    bootThreadStatus = bootRequest(&bootThreadLoaded);
    return NULL;
}

static void bootProbeBlocked(void)
{
    pthread_t requester;
    int entries = probeEntries, exits = probeExits, queued;
    bootReset();
    queued = queuedReloads;
    lastQueuedItem = NULL;
    requestAtProbeWait = deadlineMoved = 0;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    onSingleWait = holdProbeWait;
    /* Only passDeadline moves the clock, once both threads are in place. */
    freezeTick();
    if (pthread_create(&requester, NULL, bootRequestThread, NULL)) abort();
    /* The probe is inside its wait on the closed gate and the request about
     * to wait for it; then the deadline passes. */
    waitProbeInGate();
    waitCount(&requestAtProbeWait, 1);
    passDeadline();
    deadlineMoved = 1;
    if (pthread_join(requester, NULL)) abort();
    tickFrozen = 0;
    /* The request gave up on the probe while its gate was still closed. */
    CHECK(probeEntries == entries + 1 && probeExits == exits && bootThreadStatus == STATUS_INVALID_DEVICE_STATE);
    CHECK(bootThreadLoaded == 1 && bootNoDriverNode.Starts == 1 && !bootPciNode.Starts && queuedReloads > queued);
    /* That probe joined before the hook goes and the fixture is reset. */
    releaseProbe();
    onSingleWait = NULL;
    singleWaitTimesOut = 0;
    /* releaseProbe joined the probe's thread: its item has finished. */
    CHECK(probeExits == exits + 1);
    bootDone();
}

static THREAD markedOwner = { .Process = &systemProcessId };
static BOOLEAN ownerMarked;
static void markOwner(void)
{
    THREAD *self = current;
    current = &markedOwner;
    ownerMarked = WhHostOutsideBegin();
    current = self;
}

static void bootOwnerMarkedAfterAdmission(void)
{
    ULONG loaded = 0;
    THREAD *caller = current;
    struct timespec began;
    int queued;
    bootReset();
    current = &markedOwner;
    CHECK(pnpLockWait(NULL) == STATUS_SUCCESS);
    current = caller;
    refreshHook = markOwner;
    queued = queuedReloads;
    clock_gettime(CLOCK_MONOTONIC, &began);
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE);
    CHECK(ownerMarked && elapsedMsSince(&began) < 1000);
    CHECK(loaded == 1 && deferredBoth() && queuedReloads > queued);
    current = &markedOwner;
    WhHostOutsideEnd(ownerMarked);
    ownerMarked = FALSE;
    WhPnpUnlock();
    current = caller;
    bootDone();
}

static void bootEarlierFailureKept(void)
{
    ULONG loaded = 0;
    bootReset();
    bootDriverCount = 2;
    bootLoadStatus[1] = STATUS_UNSUCCESSFUL;
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_UNSUCCESSFUL);
    CHECK(loaded == 1 && deferredBoth() && queuedReloads >= 1);
    bootDone();
}

static void bootRetryWithoutLoads(void)
{
    ULONG loaded = 0;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && loaded == 1 && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    unstartBoth();
    /* Nothing new to load: the request still runs what the first left. */
    CHECK(bootRequest(&loaded) == STATUS_SUCCESS);
    CHECK(loaded == 0);
    CHECK(bootNoDriverNode.Starts == 1 && bootNoDriverNode.State == WH_NODE_STARTED);
    CHECK(bootPciNode.Starts == 1 && bootPciNode.State == WH_NODE_STARTED && bootPciPdo.Started);
    CHECK(bootTreeWaits == 1);
    bootDone();
}

static THREAD *_Atomic reloadThread;
static void *runReload(void *context)
{
    THREAD worker = { .Process = PsInitialSystemProcess };
    (void)context;
    current = &worker;
    reloadThread = &worker;
    WhReloadDrivers();
    reloadThread = NULL;
    return NULL;
}

static void bootQueuedRetry(void)
{
    ULONG loaded = 0;
    THREAD *caller = current;
    pthread_t worker;
    int queued, reports;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    unstartBoth();
    /* This pass's WINUSB answer already taken: no probe of the retry's own
     * (bootRetryWithoutProbeAnswer covers that) runs beside this case. */
    setWinUsbKnown();
    /* PnP busy: the worker leaves the starts waiting and goes idle; the
     * release of the lock wakes it. */
    current = &markedOwner;
    CHECK(pnpLockWait(NULL) == STATUS_SUCCESS);
    current = caller;
    queued = queuedReloads;
    if (pthread_create(&worker, NULL, runReload, NULL)) abort();
    if (pthread_join(worker, NULL)) abort();
    CHECK(deferredBoth() && queuedReloads == queued);
    current = &markedOwner;
    WhPnpUnlock();
    current = caller;
    CHECK(queuedReloads == queued + 1);
    /* Admission busy: the worker does not wait for it and leaves the work
     * queued; the owner's release wakes it again. */
    CHECK(KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    hostNewOwner = &markedOwner;
    if (pthread_create(&worker, NULL, runReload, NULL)) abort();
    if (pthread_join(worker, NULL)) abort();
    CHECK(deferredBoth());
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    reports = deferredReports;
    if (pthread_create(&worker, NULL, runReload, NULL)) abort();
    if (pthread_join(worker, NULL)) abort();
    CHECK(deferredReports == reports + 1 && !deferredKeys);
    CHECK(bootNoDriverNode.Starts == 1 && bootNoDriverNode.State == WH_NODE_STARTED);
    CHECK(bootPciNode.Starts == 1 && bootPciNode.State == WH_NODE_STARTED);
    CHECK(hostNewLock.Signalled && !hostNewOwner && !pnpOwner);
    bootDone();
}

/* The hold ends only for its own thread, under admission; a request during
 * it leaves it (record 0190, section 6). */
static void holdEndsUnderAdmission(void)
{
    ULONG loaded = 0;
    THREAD late = { .Process = PsInitialSystemProcess };
    THREAD *caller = current;
    bootReset();
    holding = reserving = TRUE;
    holdOwner = &late;
    CHECK(bootRequest(&loaded) == STATUS_SUCCESS && loaded == 1 && holding && reserving);
    CHECK(bootNoDriverNode.Starts == 1 && bootPciNode.Starts == 1);
    current = &late;
    CHECK(hostNewInSystem(&loaded) == STATUS_SUCCESS && !holding && !reserving);
    current = caller;
    CHECK(hostNewLock.Signalled && !hostNewOwner && !pnpOwner);
    bootDone();
    /* A device a held driver serves gets no filter alone, and is matched
     * again at the end of the hold though nothing more was loaded. */
    bootReset();
    WhDrivers = NULL;
    bootDriverCount = 0;
    bootNoDriverNode.Want = NULL;
    bootNoDriverNode.UpperCount = 1;
    bootNoStacks = holding = reserving = TRUE;
    bootRequest(&loaded);
    CHECK(WhNodeStart(&bootNoDriverNode, NULL, NULL) == STATUS_NO_SUCH_DEVICE);
    CHECK(!bootNoDriverNode.Starts && bootNoDriverNode.State == WH_NODE_NODRIVER);
    current = &late;
    CHECK(hostNewInSystem(&loaded) == STATUS_SUCCESS && !loaded && !holding && !reserving);
    current = caller;
    CHECK(bootNoDriverNode.Starts == 1 && bootNoDriverNode.State == WH_NODE_STARTED);
    bootNoStacks = FALSE;
    bootDone();
    /* The PCI pass at the end leaves a function whose start failed as it is,
     * and its driver's status too; a driver without one starts afresh. */
    bootReset();
    holding = reserving = TRUE;
    bootPciNode.State = WH_NODE_FAILED;
    bootDrivers[0].Ready = bootDrivers[1].Ready = TRUE;
    bootDrivers[0].Status = bootDrivers[1].Status = STATUS_INSUFFICIENT_RESOURCES;
    current = &late;
    hostNewInSystem(&loaded);
    current = caller;
    CHECK(bootDrivers[0].Status == STATUS_INSUFFICIENT_RESOURCES && bootDrivers[1].Status == STATUS_SUCCESS);
    CHECK(!bootPciNode.Starts && !holding && !reserving);
    holdOwner = NULL;
    bootDone();
}

/* Once the shutdown has begun no device gets a new stack; one that has its
 * stack is started again as before. */
static void noStackAfterShutdown(void)
{
    ULONG loaded = 0;
    bootReset();
    WhShutdownBegun = bootNoStacks = TRUE;
    bootRequest(&loaded);
    CHECK(deferredBoth());
    bootNoStacks = FALSE;
    CHECK(WhNodeStart(&bootNoDriverNode, NULL, NULL) == STATUS_SUCCESS && bootNoDriverNode.Starts == 1);
    WhShutdownBegun = FALSE;
    CHECK(hostNewLock.Signalled && !hostNewOwner && !pnpOwner);
    bootDone();
}

static void runReloadOnce(void)
{
    pthread_t worker;
    if (pthread_create(&worker, NULL, runReload, NULL)) abort();
    if (pthread_join(worker, NULL)) abort();
}

/* The retry on the PnP worker waits on no device: without an answer for
 * the pending pass it starts a probe and goes idle, and the probe's wake,
 * nothing else, brings the retry back. */
static void bootRetryWithoutProbeAnswer(void)
{
#ifdef HAVE_WINUSB_LAST
    ULONG loaded = 0;
    int entries, exits, done, queued;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth() && !winUsbKnown());
    refreshHook = NULL;
    tickAdvance = 0;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    entries = probeEntries;
    exits = probeExits;
    done = workItemsDone;
    queued = queuedReloads;
    runReloadOnce();
    waitProbeInGate();
    /* The first reload returned with its probe held: it scheduled no
     * replacement, and an admission release finds nothing to run. */
    CHECK(probeEntries == entries + 1);
    CHECK(bootNoDriverNode.State == WH_NODE_STARTED && bootPciNode.State != WH_NODE_STARTED);
    CHECK(queuedReloads == queued && !winUsbKnown() && probeExits == exits);
    wakeReloads();
    CHECK(queuedReloads == queued);
    releaseProbe();
    CHECK(probeExits == exits + 1 && workItemsDone == done + 1 && winUsbKnown() && queuedReloads == queued + 1);
    runReloadOnce();
    CHECK(bootPciNode.Starts == 1 && bootPciNode.State == WH_NODE_STARTED);
    /* The answer was the pass's: no second probe, nothing more queued. */
    CHECK(probeEntries == entries + 1 && queuedReloads == queued + 1);
    bootDone();
#else
    CHECK(!"the retry waits on the WINUSB probe");
#endif
}

/* The probe answers, and wakes the retry, while the retry still holds the
 * phases (between finding no answer and leaving them): the wake is kept. */
static int latchItems;
static void probeAnswersInAdmission(const char *format)
{
    if (strstr(format, "WINUSB presence probe not done")) waitCount(&workItemsDone, latchItems + 1);
}

static void bootProbeWakeDuringAdmission(void)
{
    ULONG loaded = 0;
    int entries, queued;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    probeHook = probeAbsent;
    entries = probeEntries;
    latchItems = workItemsDone;
    queued = queuedReloads;
    logHook = probeAnswersInAdmission;
    runReloadOnce();
    logHook = NULL;
    CHECK(workItemsDone == latchItems + 1 && winUsbKnown() && bootPciNode.State != WH_NODE_STARTED);
    /* Queued once, by the release of admission, for the kept wake. */
    CHECK(queuedReloads == queued + 1);
    runReloadOnce();
    CHECK(bootPciNode.Starts == 1 && bootPciNode.State == WH_NODE_STARTED);
    CHECK(probeEntries == entries + 1 && queuedReloads == queued + 1);
    bootDone();
}

/* A finished pass's WINUSB answer is not a later pass's: WINUSB absent at
 * one walk and started before the next deferred pass is probed again, and
 * the answer is kept across that pass's lock retries. */
static void bootRetryAfterWinUsbStarted(void)
{
    ULONG loaded = 0;
    THREAD *caller = current;
    int entries, done, queued;
    bootReset();
    /* A walk with WINUSB absent, finished. */
    probeHook = probeAbsent;
    done = workItemsDone;
    CHECK(bootRequest(&loaded) == STATUS_SUCCESS && loaded == 1);
    waitCount(&workItemsDone, done + 1);
    CHECK(bootPciNode.State == WH_NODE_STARTED && !walkWinUsb.Present && !winUsbKnown());
    /* WINUSB starts; the next pass, for a new driver, is deferred. */
    unstartBoth();
    bootDriverCount = 2;
    probeHook = probePresent;
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && loaded == 1 && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    entries = probeEntries;
    done = workItemsDone;
    /* The retry probes again, with the PnP lock held by another owner. */
    current = &markedOwner;
    CHECK(pnpLockWait(NULL) == STATUS_SUCCESS);
    current = caller;
    runReloadOnce();
    CHECK(bootPciNode.State != WH_NODE_STARTED);
    waitCount(&workItemsDone, done + 1);
    CHECK(probeEntries == entries + 1 && winUsbKnown());
    queued = queuedReloads;
    runReloadOnce();
    /* The answer is kept while the lock is busy; its release wakes the pass. */
    CHECK(bootPciNode.State != WH_NODE_STARTED && winUsbKnown() && queuedReloads == queued);
    current = &markedOwner;
    WhPnpUnlock();
    current = caller;
    CHECK(queuedReloads == queued + 1);
    runReloadOnce();
    CHECK(bootPciNode.State == WH_NODE_STARTED && walkWinUsb.Present);
    /* The pass finished: its answer went with it, and no second probe ran. */
    CHECK(!winUsbKnown() && probeEntries == entries + 1);
    bootDone();
}

/* A probe begun for a deferred pass that a request then finishes answers
 * nothing: the next pass does not take it. */
static void bootStaleProbeAnswersNothing(void)
{
    ULONG loaded = 0;
    int entries, done, queued;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    entries = probeEntries;
    done = workItemsDone;
    runReloadOnce();
    waitProbeInGate();
    CHECK(probeEntries == entries + 1);
    /* A request with no loads runs the pass to its end, WINUSB present. */
    probeHook = probePresent;
    CHECK(bootRequest(&loaded) == STATUS_SUCCESS && loaded == 0);
    waitCount(&workItemsDone, done + 1);
    CHECK(bootPciNode.State == WH_NODE_STARTED && walkWinUsb.Present);
    queued = queuedReloads;
    /* The held probe answers absent, for a pass that is over. */
    releaseProbe();
    CHECK(workItemsDone == done + 2 && !winUsbKnown() && queuedReloads == queued);
    bootDone();
}

/* A pass the PnP lock holds up: a slow retry probe samples WINUSB absent,
 * then a request's probe samples it present, and the slow one's answer
 * comes last. The newer answer stays. */
static void bootOlderProbeAnswerLoses(void)
{
    ULONG loaded = 0;
    THREAD *caller = current;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    runReloadOnce();
    waitProbeInGate();
    CHECK(bootNoDriverNode.State == WH_NODE_STARTED);
    current = &markedOwner;
    CHECK(pnpLockWait(NULL) == STATUS_SUCCESS);
    current = caller;
    /* The request's probe finds WINUSB; its PnP lock wait runs out. */
    probeHook = probePresent;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && loaded == 0);
    CHECK(winUsbKnown() && winUsbPresent() && bootPciNode.State != WH_NODE_STARTED);
    tickAdvance = 0;
    /* The older sample answers absent, last. */
    releaseProbe();
    CHECK(winUsbKnown() && winUsbPresent());
    current = &markedOwner;
    WhPnpUnlock();
    current = caller;
    runReloadOnce();
    CHECK(bootPciNode.State == WH_NODE_STARTED && walkWinUsb.Present);
    bootDone();
}

/* The nodes' PnP try fails; the owner's unlock pauses between signalling
 * the lock and its release while the PCI try takes the lock. The nodes
 * are not left parked with nothing to wake them. */
static atomic_int pnpTries, ownerSignalled, ownerMayGo, ownerStarted;
static pthread_t ownerThread;
static void ownerPauses(void)
{
    int i;
    if (current != &markedOwner) return;
    ownerSignalled = 1;
    for (i = 0; i < 400 && !ownerMayGo; ++i) pauseMs(5);
    if (!ownerMayGo) fixtureLost("owner pause");
}
static void *ownerUnlocks(void *context)
{
    (void)context;
    current = &markedOwner;
    WhPnpUnlock();
    return NULL;
}
static void secondPnpTryAfterSignal(PVOID object, PLARGE_INTEGER wait)
{
    if (object != &pnpMutex || current != reloadThread || !wait || wait->QuadPart) return;
    if (++pnpTries != 2) return;
    /* The PCI try: the owner signals the lock and pauses before releasing. */
    if (pthread_create(&ownerThread, NULL, ownerUnlocks, NULL)) abort();
    ownerStarted = 1;
    waitCount(&ownerSignalled, 1);
}

static void bootPnpTryKeepsOtherPhaseWake(void)
{
    ULONG loaded = 0;
    THREAD *caller = current;
    int queued;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    setWinUsbKnown();
    current = &markedOwner;
    CHECK(pnpLockWait(NULL) == STATUS_SUCCESS);
    current = caller;
    pnpTries = ownerSignalled = ownerMayGo = ownerStarted = 0;
    unlockBetween = ownerPauses;
    onSingleWait = secondPnpTryAfterSignal;
    queued = queuedReloads;
    runReloadOnce();
    onSingleWait = NULL;
    /* The owner's release comes after the retry has left the phases. */
    ownerMayGo = 1;
    if (!ownerStarted) fixtureLost("PnP second try");
    if (pthread_join(ownerThread, NULL)) abort();
    unlockBetween = NULL;
    CHECK(pnpTries == 2);
    CHECK(bootPciNode.Starts == 1 && bootPciNode.State == WH_NODE_STARTED);
    CHECK(bootNoDriverNode.State == WH_NODE_NODRIVER && queuedReloads > queued);
    runReloadOnce();
    CHECK(bootNoDriverNode.Starts == 1 && bootNoDriverNode.State == WH_NODE_STARTED);
    bootDone();
}

/* Parked phases stay parked: the probe's answer runs the PCI pass without
 * a try at registration for the nodes, and the release of the PnP lock,
 * which the nodes wait for, runs no PCI pass while its probe is pending. */
static atomic_int registrationTries, probeNotDoneLogs;
static void countRegistrationTries(PVOID object, PLARGE_INTEGER wait)
{
    (void)wait;
    if (object == &usbRegistrationLock && current == reloadThread) ++registrationTries;
}
static void countProbeNotDone(const char *format)
{
    if (strstr(format, "WINUSB presence probe not done")) ++probeNotDoneLogs;
}

static void bootParkedPhasesStayParked(void)
{
    ULONG loaded = 0;
    THREAD *caller = current;
    int queued;
    /* Nodes on registration, PCI on the probe. */
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    CHECK(KeWaitForSingleObject(&usbRegistrationLock, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    runReloadOnce();
    waitProbeInGate();
    probeHook = probeAbsent;
    queued = queuedReloads;
    releaseProbe();
    CHECK(queuedReloads == queued + 1);
    registrationTries = 0;
    onSingleWait = countRegistrationTries;
    runReloadOnce();
    onSingleWait = NULL;
    CHECK(bootPciNode.State == WH_NODE_STARTED && bootNoDriverNode.State == WH_NODE_NODRIVER);
    CHECK(registrationTries == 0);
    registrationRelease();
    runReloadOnce();
    CHECK(bootNoDriverNode.State == WH_NODE_STARTED);
    bootDone();

    /* Nodes on the PnP lock, PCI on the probe. */
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    current = &markedOwner;
    CHECK(pnpLockWait(NULL) == STATUS_SUCCESS);
    current = caller;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    runReloadOnce();
    waitProbeInGate();
    queued = queuedReloads;
    current = &markedOwner;
    WhPnpUnlock();
    current = caller;
    CHECK(queuedReloads == queued + 1);
    probeNotDoneLogs = 0;
    logHook = countProbeNotDone;
    runReloadOnce();
    logHook = NULL;
    CHECK(bootNoDriverNode.State == WH_NODE_STARTED && bootPciNode.State != WH_NODE_STARTED);
    CHECK(probeNotDoneLogs == 0);
    probeHook = probeAbsent;
    releaseProbe();
    runReloadOnce();
    CHECK(bootPciNode.State == WH_NODE_STARTED);
    bootDone();
}

/* The request's own probe samples WINUSB absent and is held; a retry probe
 * the queue held back samples it present after it and answers first; then
 * the request's older sample answers. The request's walk takes the newer
 * answer. */
static atomic_int requestProbeCalls, newerAnswerFired;
static NTSTATUS requestBlocksThenPresent(void)
{
    if (requestProbeCalls++ == 0) return probeBlocks();
    return probePresent();
}
static void newerAnswerBeforeRequestWait(PVOID object, PLARGE_INTEGER wait)
{
    WH_WINUSB_PROBE *probe = lastQueuedItem;
    int done;
    (void)wait;
    if (!probe || object != &probe->Done || newerAnswerFired) return;
    newerAnswerFired = 1;
    waitProbeInGate();
    done = workItemsDone;
    runHeldWorkItem();
    waitCount(&workItemsDone, done + 1);
    releaseProbe();
}

static void bootWalkTakesNewerAnswer(void)
{
    ULONG loaded = 0;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    /* The retry's probe waits in the queue; the PCI phase parks on it. */
    holdNextWorkItem = 1;
    requestProbeCalls = newerAnswerFired = 0;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = requestBlocksThenPresent;
    runReloadOnce();
    CHECK(heldWorkItem != NULL && bootNoDriverNode.State == WH_NODE_STARTED && bootPciNode.State != WH_NODE_STARTED);
    onSingleWait = newerAnswerBeforeRequestWait;
    CHECK(bootRequest(&loaded) == STATUS_SUCCESS && loaded == 0);
    onSingleWait = NULL;
    CHECK(newerAnswerFired && requestProbeCalls == 2);
    CHECK(bootPciNode.State == WH_NODE_STARTED && walkWinUsb.Present);
    bootDone();
}

/* A request finishes a pass while that pass's retry probe is held; the
 * next pass starts and finishes its own probe while the old one still
 * waits at its gate. */
static void bootStaleProbeHoldsNothingUp(void)
{
    ULONG loaded = 0;
    int entries, done, queued;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    runReloadOnce();
    waitProbeInGate();
    /* The pass ends by a request with no loads. */
    probeHook = probeAbsent;
    done = workItemsDone;
    CHECK(bootRequest(&loaded) == STATUS_SUCCESS && loaded == 0);
    waitCount(&workItemsDone, done + 1);
    CHECK(bootPciNode.State == WH_NODE_STARTED);
    /* The next pass, for a new driver, is deferred. */
    unstartBoth();
    bootDriverCount = 2;
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && loaded == 1 && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    entries = probeEntries;
    done = workItemsDone;
    queued = queuedReloads;
    runReloadOnce();
    /* Its own probe, not held up by the old one. */
    if (waitCountSoft(&workItemsDone, done + 1)) {
        CHECK(probeEntries == entries + 1 && queuedReloads > queued);
        runReloadOnce();
    }
    CHECK(bootPciNode.State == WH_NODE_STARTED && !walkWinUsb.Present);
    /* The old probe, still at its gate, answers nothing. */
    CHECK(probeThread != NULL);
    queued = queuedReloads;
    releaseProbe();
    CHECK(!winUsbKnown() && queuedReloads == queued);
    bootDone();
}

/* A retry probe of pass A answers and pauses after its lock hold, at the
 * free of its block; meanwhile a request ends A, pass B is deferred and
 * its retry parks on a probe of its own. A's probe going on wakes nothing:
 * B waits for its own probe. */
static void *_Atomic pausedItem;
static atomic_int freePaused, freeMayGo;
static void pauseAtFree(void *p)
{
    int i;
    if (!p || p != pausedItem) return;
    freePaused = 1;
    for (i = 0; i < 400 && !freeMayGo; ++i) pauseMs(5);
    if (!freeMayGo) fixtureLost("probe free pause");
}

static void bootLateProbeWakesNoLaterPass(void)
{
    ULONG loaded = 0;
    int done, queued;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    /* Pass A's retry probe, held in the queue, then run to its pause. */
    holdNextWorkItem = 1;
    probeHook = probeAbsent;
    runReloadOnce();
    CHECK(heldWorkItem != NULL && bootPciNode.State != WH_NODE_STARTED);
    pausedItem = heldWorkItem;
    freePaused = freeMayGo = 0;
    onFree = pauseAtFree;
    done = workItemsDone;
    runHeldWorkItem();
    waitCount(&freePaused, 1);
    /* A request ends pass A. */
    CHECK(bootRequest(&loaded) == STATUS_SUCCESS && loaded == 0);
    waitCount(&workItemsDone, done + 1);
    CHECK(bootPciNode.State == WH_NODE_STARTED);
    /* Pass B, for a new driver, is deferred; its retry parks on its own
     * probe, held at the gate. */
    unstartBoth();
    bootDriverCount = 2;
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && loaded == 1 && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    KeInitializeEvent(&probeGate, NotificationEvent, FALSE);
    probeHook = probeBlocks;
    runReloadOnce();
    waitProbeInGate();
    CHECK(bootNoDriverNode.State == WH_NODE_STARTED && bootPciNode.State != WH_NODE_STARTED);
    /* A's probe goes on and finishes: nothing is queued for B, and a
     * worker run finds B's PCI phase still parked on its own probe. */
    queued = queuedReloads;
    freeMayGo = 1;
    waitCount(&workItemsDone, done + 2);
    onFree = NULL;
    pausedItem = NULL;
    CHECK(queuedReloads == queued);
    probeNotDoneLogs = 0;
    logHook = countProbeNotDone;
    runReloadOnce();
    logHook = NULL;
    CHECK(probeNotDoneLogs == 0 && bootPciNode.State != WH_NODE_STARTED);
    /* B's own probe answers and wakes it. */
    probeHook = probeAbsent;
    releaseProbe();
    CHECK(queuedReloads == queued + 1);
    runReloadOnce();
    CHECK(bootPciNode.State == WH_NODE_STARTED);
    bootDone();
}

/* Registration busy: the retry starts the PCI functions, keeps the nodes
 * waiting and goes idle, and the release of registration wakes it. */
static void bootRetryRefreshBusy(void)
{
#ifdef HAVE_REFRESH_WAKE
    ULONG loaded = 0;
    int queued;
    bootReset();
    refreshHook = passDeadline;
    CHECK(bootRequest(&loaded) == STATUS_INVALID_DEVICE_STATE && deferredBoth());
    refreshHook = NULL;
    tickAdvance = 0;
    setWinUsbKnown();
    CHECK(KeWaitForSingleObject(&usbRegistrationLock, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    queued = queuedReloads;
    runReloadOnce();
    CHECK(bootNoDriverNode.State == WH_NODE_NODRIVER && !bootNoDriverNode.Starts);
    CHECK(bootPciNode.Starts == 1 && bootPciNode.State == WH_NODE_STARTED && queuedReloads == queued);
    registrationRelease();
    CHECK(queuedReloads == queued + 1);
    runReloadOnce();
    CHECK(bootNoDriverNode.Starts == 1 && bootNoDriverNode.State == WH_NODE_STARTED);
    bootDone();
#else
    CHECK(!"a busy USB registration holds up the retry");
#endif
}

static void *releaseAfterDeadline(void *context)
{
    THREAD *owner = context;
    pauseMs(20);
    passDeadline();
    current = owner;
    WhPnpUnlock();
    return NULL;
}

static void pnpLockByDeadline(void)
{
#ifdef HAVE_DEFERRED_STARTS
    THREAD *caller = current;
    WH_DEADLINE deadline = { .Start = systemTick(), .Interval = WK_S64C(120) * 10000000 };
    pthread_t worker;
    tickAdvance = 0;
    CHECK(WhPnpLockBy(&deadline) == STATUS_SUCCESS && WhPnpHeldByMe());
    WhPnpUnlock();
    /* Expired: refused though the lock is free. */
    passDeadline();
    CHECK(WhPnpLockBy(&deadline) == STATUS_TIMEOUT && !WhPnpHeldByMe() && pnpMutex.Signalled);
    tickAdvance = 0;
    /* Acquired after the deadline passed during the wait: given back. */
    deadline.Start = systemTick();
    current = &markedOwner;
    CHECK(pnpLockWait(NULL) == STATUS_SUCCESS);
    current = caller;
    if (pthread_create(&worker, NULL, releaseAfterDeadline, &markedOwner)) abort();
    CHECK(WhPnpLockBy(&deadline) == STATUS_TIMEOUT && !WhPnpHeldByMe());
    if (pthread_join(worker, NULL)) abort();
    CHECK(pnpMutex.Signalled && !pnpOwner);
    tickAdvance = 0;
#else
    CHECK(!"the PnP lock takes no deadline");
#endif
}

/* The inventory attribution through the production node start. */
static NTSTATUS raiseOnStart(PIRP irp)
{
    if (pnpStack.MinorFunction != IRP_MN_START_DEVICE) {
        irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
        irp->Completion(NULL, irp, irp->CompletionContext);
        return STATUS_NOT_SUPPORTED;
    }
    startSeen = inventoryStarting;
    return keepAndRaise(irp);
}

static void *startNode(void *context)
{
    THREAD worker = { .Process = PsInitialSystemProcess };
    current = &worker;
    WhNodeStart(context, NULL, NULL);
    return NULL;
}

static void startUnwindClearsInventory(void)
{
    void *status;
    bootReset();
    bootNoDriverNode.Function = &bootDrivers[0];
    startSeen = NULL;
    status = runSender(startNode, &bootNoDriverNode, raiseOnStart);
    CHECK(status == &raisedHosted && startSeen == &bootNoDriverNode);
    CHECK(inventoryStarting == NULL);
    if (lateIrp && !lateIrp->Freed) {
        lateIrp->IoStatus.Status = STATUS_UNSUCCESSFUL;
        lateIrp->Completion(NULL, lateIrp, lateIrp->CompletionContext);
    }
    inventoryStarting = NULL;
    heldIrps = 0;
    bootDone();
}

static void test(const char *name, void (*run)(void))
{
    int before = failures;
    run();
    CHECK(hostLockOutside == 0);
    printf("%s: %d failures\n", name, failures - before);
}
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    alarm(20);
    current = &programThread;
    current->Process = &systemProcessId;
    factoryWork = &systemWork;
    systemFactoryInit();
    current->Process = &program;
    test("reserved shutdown across processes and IRQLs", reservedShutdown);
    test("handle ownership", handleOwnership);
    KeInitializeEvent(&pnpMutex, SynchronizationEvent, TRUE);
    KeInitializeEvent(&hostNewLock, SynchronizationEvent, TRUE);
    test("KMDF hosted load/unload retain admission and own their handles", kmdfHandleOwnership);
    test("KMDF APC_LEVEL hosted routes", kmdfApcLevelRoutes);
    test("KMDF APC_LEVEL native routes", kmdfApcNativeRoutes);
    test("KMDF APC_LEVEL uncopied path stays on the caller", kmdfApcUncopiedPath);
    test("KMDF DISPATCH_LEVEL refusal", kmdfDispatchLevelRefused);
    test("KMDF native load/unload release admission", kmdfNativeReleasesAdmission);
    test("KMDF nested library load retains admission", kmdfNestedLoadKeepsAdmission);
    test("KMDF nested native load/unload and kernel request refusal", kmdfNestedNativeRoutes);
    test("KMDF PnP-held native load/unload and kernel request refusal", kmdfPnpNativeRoutes);
    test("KMDF native-under-lock tree IOCTL", kmdfNativeTreeRequest);
    test("KMDF cross-thread native admission", kmdfCrossThreadNativeAdmission);
    test("Pending PnP start completion refuses contending service and kernel requests", pnpPendingStart);
    test("WINUSB pending presence create refuses contending admission", winUsbPendingCreate);
    test("Boot request waits through marked start", bootRequestDuringMarkedStart);
    test("Boot request expires at the admission bound", bootRequestBoundExpires);
    test("PnP owner inline tree and node requests are refused", pnpOwnerInlineRequests);
    test("Hosted DriverEntry refuses contending admission", hostedEntryAdmission);
    test("Hosted reinitialization refuses contending admission", reinitAdmission);
    test("PnP-only window admits a caller when admission is free", pnpOnlyFreeAdmission);
    test("Ordinary admission waits after the outside interval", normalAdmissionAfterWindow);
    test("Hosted callback exceptions release PnP and admission", callbackExceptionReleasesLocks);
    test("A completed capabilities query reaches the caller's structure", completedCapsReachCaller);
    test("A PnP IRP kept past an unwind completes into the host's block", retainedPnpCompletesAfterUnwind);
    test("A power IRP kept past an unwind completes into the host's block", retainedPowerCompletesAfterUnwind);
    test("An unwound START_DEVICE clears the inventory attribution", startUnwindClearsInventory);
    test("A host IRP completed inline before a raise is freed once", inlineCompleteThenRaise);
    test("A pending host IRP is freed once after its completion", pendingCompletionFreesOnce);
    test("A cancelled late completion frees the IRP and the block", cancelledLateCompletion);
    test("No wait block: no request is sent", noBlockNoRequest);
    test("START_DEVICE resource lists and the target outlive the sender", startListsOwnedByBlock);
    test("The PnP lock by a deadline", pnpLockByDeadline);
    test("Boot request: time in the USB refresh counts", bootRefreshTimeCounts);
    test("Boot request: time in the WINUSB probe counts", bootProbeTimeCounts);
    test("Boot request: a blocked WINUSB probe ends at the deadline", bootProbeBlocked);
    test("Boot request: an owner marked after admission", bootOwnerMarkedAfterAdmission);
    test("Boot request: earlier failure and loaded count kept", bootEarlierFailureKept);
    test("Boot request: a repeated request with no loads runs the deferred starts", bootRetryWithoutLoads);
    test("Boot request: the queued retry runs under admission", bootQueuedRetry);
    test("Early start: the hold ends under admission, for its thread alone", holdEndsUnderAdmission);
    test("No new stack once the shutdown has begun", noStackAfterShutdown);
    test("Boot request: the retry waits on no WINUSB probe", bootRetryWithoutProbeAnswer);
    test("Boot request: a probe's wake during the retry is kept", bootProbeWakeDuringAdmission);
    test("Boot request: a later pass probes WINUSB again", bootRetryAfterWinUsbStarted);
    test("Boot request: a probe for a finished pass answers nothing", bootStaleProbeAnswersNothing);
    test("Boot request: an older WINUSB sample does not replace a newer", bootOlderProbeAnswerLoses);
    test("Boot request: a phase's PnP success keeps the other's wake", bootPnpTryKeepsOtherPhaseWake);
    test("Boot request: parked phases wake only on their own release", bootParkedPhasesStayParked);
    test("Boot request: the walk takes the pass's newest WINUSB answer", bootWalkTakesNewerAnswer);
    test("Boot request: a finished pass's probe holds up no later pass", bootStaleProbeHoldsNothingUp);
    test("Boot request: a late probe of a finished pass wakes no later pass", bootLateProbeWakesNoLaterPass);
    test("Boot request: a busy USB registration wakes the retry", bootRetryRefreshBusy);
    test("A target not referenced: no request is sent", referenceFailedNoRequest);
    test("IoForwardIrpSynchronously says whether it sent the IRP", forwardSaysSent);
    test("Shutdown control accepts a marked non-owner without joining", shutdownRequestDuringOutside);
    test("Shutdown PnP phase logs on deadline expiry", shutdownPnpDeadline);
    test("System helper wait under admission", admissionSystemWait);
    test("Host wait under PnP", pnpOwnedWait);
    test("APC probe handle join marks admission", apcProbeHandleWait);
    test("Admission waiter rechecks when the owner leaves the host", recheckWaiterWhenOwnerLeaves);
    test("KMDF boot provider refusal and retry", kmdfBootProviderRefusals);
    test("KMDF APC_LEVEL native exception reaches the caller after cleanup", kmdfApcNativeExceptionToCaller);
    test("KMDF failed client entry runs library rundown under admission", kmdfFailedClientRundownKeepsAdmission);
    test("KMDF native load blocks registry hold", kmdfNativeLoadRegistryBusy);
    test("KMDF native unload blocks registry hold", kmdfNativeUnloadRegistryBusy);
    test("KMDF lookup thread creation failure", kmdfLookupCreateFailure);
    test("KMDF PnP held by the caller", kmdfLookupPnpHeld);
    test("KMDF registry hold blocks dispatch", kmdfRegistryHoldBlocksDispatch);
    test("KMDF Versions open failure", kmdfLookupOpenFailure);
    test("KMDF Versions walk failures", kmdfLookupWalkFailure);
    test("KMDF Service query failure", kmdfLookupServiceFailure);
    test("KMDF lookup without a match", kmdfLookupNoMatch);
    test("KMDF unrouted arguments", kmdfLookupUnrouted);
    test("KMDF library service hosted below 6.00, other services native", kmdfLibraryBelow600);
    test("KMDF own route table hosts the private library at every level", kmdfOwnTableEveryLevel);
    test("KMDF own route table load keeps the caller's admission", kmdfOwnTableUnderAdmission);
    test("KMDF caller Length exceeds MaximumLength", kmdfLookupShortMaximumLength);
    test("KMDF native fallback keeps the caller snapshot", kmdfLookupNativeSnapshot);
    test("KMDF current key", kmdfLookupCurrent);
    test("KMDF active numbered key with mixed case and trailing separator", kmdfLookupActiveNumbered);
#ifdef HAVE_KMDF_IMAGE_PATH_REFUSAL
    test("KMDF unsupported ImagePath is scoped to the requested library", kmdfUnsupportedImagePath);
#endif
    test("KMDF inactive numbered copy", kmdfLookupInactiveNumbered);
    test("KMDF Clone copy", kmdfLookupOtherSet);
    test("KMDF exact object name comparison", kmdfLookupExactIdentity);
    test("KMDF later identity match beats name-only match", kmdfLookupLaterIdentity);
    test("KMDF link inside Services", kmdfLookupAlias);
    test("KMDF link outside Services", kmdfLookupOutsideAlias);
    test("KMDF 70-character Service", kmdfLookupLongService);
    test("KMDF Service too long for its key path", kmdfLookupServiceTooLongForPath);
    test("KMDF Service text after its first NUL", kmdfLookupServiceAfterNul);
    test("KMDF Service with a leading NUL", kmdfLookupServiceLeadingNul);
    test("KMDF key spelling for driver and image names", kmdfLookupKeyNames);
    test("KMDF overlong key name", kmdfLookupLongBasicName);
    test("KMDF caller path over 130 characters", kmdfLookupLongPath);
    test("KMDF caller path with 0xfffe bytes", kmdfLookupMaximumPath);
    test("KMDF caller path with 0xfffc bytes", kmdfLookupLargestAcceptedPath);
    test("KMDF doubled separator", kmdfLookupDoubledSeparator);
    test("KMDF embedded NUL", kmdfLookupEmbeddedNul);
    test("KMDF non-library key", kmdfLookupNumberedNoMatch);
    test("KMDF caller key open failure", kmdfLookupCallerOpenFailure);
    test("KMDF caller key name query failure", kmdfLookupNameFailure);
    test("KMDF library key open failure", kmdfLookupLibraryOpenFailure);
    test("KMDF Service with an empty path component", kmdfLookupEmptyServiceComponent);
    test("KMDF Service with an invalid key name", kmdfLookupInvalidServiceName);
    test("KMDF Versions absent", kmdfLookupVersionsAbsent);
    test("KMDF slash in unterminated Service value", kmdfLookupSlashService);
    test("KMDF system Unicode fold", kmdfLookupUnicodeSpelling);
    test("KMDF reload via shorter key name", kmdfReloadShorter);
    test("KMDF reload via longer key name", kmdfReloadLonger);
    test("nested filter write", filterCase);
    test("node drains program write", nodeCase);
    test("shutdown then program write", shutdownCase);
    test("filter caller mutex reacquisition", reacquire);
    test("post while owning a level-0 mutex", postHoldingMutex);
    test("concurrent posters", concurrentPosters);
    test("unlink before factory start", unlinkBeforeStart);
    test("shutdown with missing reserve and create failure", shutdownCreateFailure);
    test("shutdown with unavailable factory or pool", shutdownNoFactoryOrPool);
    test("shutdown above APC_LEVEL", shutdownAboveApc);
    test("System APC_LEVEL RTL_REGISTRY_USER write", systemApcUserWrite);
    test("security direct path IRQL", securityDirectIrql);
    test("notification event self-test", notificationSelfTest);
    test("System worker reference failure", referenceFailure);
    test("shutdown factory deadline", factoryDeadline);
    test("IRQL", irql);
    test("a new thread for a call", newThread);
    test("version option", version);
    printf("%d checks, %d failures\n", (int)checks, (int)failures);
    return failures != 0;
}
