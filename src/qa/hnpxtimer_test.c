/* Host test of record 0183's glue: host/hnpxtimer.c's timer routine, start
 * and shutdown step over host/hmain.c's own System call machinery and
 * host/hexport.c's own lookups, with threads, events and a kernel of this
 * file's (record 0183, section 4.4), and WKNPX.SYS's DriverEntry with each
 * of its calls failing. hnpxtimer_test.py cuts the production text out and
 * builds this for 32 bits, as the host is. Every case runs in a process of
 * its own.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define NTAPI
#define VOID void
#define STATUS_SUCCESS 0L
#define STATUS_WAIT_1 1L
#define STATUS_TIMEOUT 0x102L
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001ul)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009aul)
#define STATUS_PROCEDURE_NOT_FOUND ((NTSTATUS)0xc000007aul)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xc0000184ul)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define FALSE 0
#define TRUE 1
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2
#define IO_NO_INCREMENT 0
#define SYNCHRONIZE 1
#define THREAD_ALL_ACCESS 2
#define Executive 0
#define KernelMode 0
#define WaitAny 1
#define NonPagedPool 0
#define CriticalWorkQueue 0
#define WK_S64C(n) n##LL
#define WK_XCHG(p, v) __atomic_exchange_n((p), (v), __ATOMIC_ACQ_REL)
/* No case raises an exception. */
#define __try if (1)
#define __finally if (1)

typedef long NTSTATUS, LONG, KPRIORITY;
typedef unsigned long ULONG, *PULONG, ACCESS_MASK;
typedef unsigned short USHORT;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL;
typedef long long LONGLONG;
typedef void *PVOID, *HANDLE, **PHANDLE, *POBJECT_ATTRIBUTES, *PCLIENT_ID;
typedef void (*PKSTART_ROUTINE)(PVOID);
typedef union { LONGLONG QuadPart; struct { ULONG LowPart; LONG HighPart; }; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY;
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
static void RemoveEntryList(LIST_ENTRY *entry) { entry->Blink->Flink = entry->Flink; entry->Flink->Blink = entry->Blink; }

static int checks, failures;
#define CHECK(c, name) do { ++checks; \
    if (!(c)) { ++failures; printf("FAIL %s (line %d)\n", name, __LINE__); } } while (0)

/* ------------------------------------------------- threads, events, time */

enum { NotificationEvent, SynchronizationEvent };
typedef struct { int Kind, Signalled; unsigned int Next, Serving; } KEVENT;
typedef struct { KEVENT Done; PKSTART_ROUTINE Start; PVOID Argument, Process; int Irql; } THREAD;
typedef pthread_mutex_t KSPIN_LOCK;

static int systemProcessId, programId;
static PVOID PsInitialSystemProcess = &systemProcessId;
static THREAD mainThread = { .Process = &systemProcessId };
static _Thread_local THREAD *current;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static volatile int creates, failCreate, waitingForTimer, allocations, frees;
static PVOID newProcess = &systemProcessId;
static int newIrql;
static void (*volatile afterTimerWait)(void);

static void lock(void) { pthread_mutex_lock(&gate); }
static void unlock(void) { pthread_mutex_unlock(&gate); }
static void KeInitializeEvent(KEVENT *e, int kind, int signalled) { memset(e, 0, sizeof(*e)); e->Kind = kind; e->Signalled = signalled; }
static void KeSetEvent(KEVENT *e, int increment, int wait)
{
    (void)increment; (void)wait;
    lock();
    e->Signalled = 1;
    pthread_cond_broadcast(&changed);
    unlock();
}
static void KeInitializeSpinLock(KSPIN_LOCK *spin) { pthread_mutex_init(spin, NULL); }
static void KeAcquireSpinLock(KSPIN_LOCK *spin, KIRQL *old) { *old = (KIRQL)current->Irql; pthread_mutex_lock(spin); current->Irql = DISPATCH_LEVEL; }
static void KeReleaseSpinLock(KSPIN_LOCK *spin, KIRQL old) { current->Irql = old; pthread_mutex_unlock(spin); }
static KIRQL KeGetCurrentIrql(void) { return (KIRQL)current->Irql; }
static PVOID KeGetCurrentThread(void) { return current; }
/* A worker can leave the System process at its nth look at it. */
static volatile int looksLeft = -1;
static PVOID IoGetCurrentProcess(void)
{
    if (current != &mainThread && looksLeft >= 0 && looksLeft-- == 0) current->Process = &programId;
    return current->Process;
}

/* The simulated clock runs 100 times as fast as the host's. */
#define SPEED 100
static LONGLONG realTime(void)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (LONGLONG)now.tv_sec * 10000000 + now.tv_nsec / 100;
}
static ULONG KeQueryTimeIncrement(void);
/* A case can stop the clock: it then moves only by what the case adds. */
static volatile int clockStopped;
static volatile LONGLONG ticksAdded;
static void KeQueryTickCount(PLARGE_INTEGER tick)
{
    tick->QuadPart = clockStopped ? 1000 + ticksAdded : realTime() * SPEED / KeQueryTimeIncrement();
}

static KEVENT *timerEventAt(void);
static LONGLONG longestWait, lastWait;  /* the bounded waits asked for: the longest since it was cleared, the last */
static int ticksForCreation;            /* what the next thread's making takes of the stopped clock */
static NTSTATUS waitFor(int count, PVOID *objects, PLARGE_INTEGER timeout)
{
    struct timespec until;
    unsigned int ticket = 0;
    int i, ours = count == 1 && objects[0] == (PVOID)timerEventAt();
    void (*hook)(void);
    if (current->Irql > APC_LEVEL) { ++failures; printf("FAIL a wait above APC_LEVEL\n"); }
    if (timeout) {
        LONGLONG at = realTime() - timeout->QuadPart / SPEED;
        until.tv_sec = (time_t)(at / 10000000);
        until.tv_nsec = (long)(at % 10000000) * 100;
    }
    lock();
    if (timeout) lastWait = -timeout->QuadPart;
    if (timeout && lastWait > longestWait) longestWait = lastWait;
    if (ours) { ticket = ((KEVENT *)objects[0])->Next++; ++waitingForTimer; pthread_cond_broadcast(&changed); }
    for (;;) {
        for (i = 0; i < count; ++i) {
            KEVENT *e = objects[i];
            /* The timer's event goes to its waiters in their order. */
            if (!e->Signalled || (ours && ticket != e->Serving)) continue;
            if (e->Kind == SynchronizationEvent) e->Signalled = 0;
            if (ours) { ++e->Serving; --waitingForTimer; }
            unlock();
            if (ours && (hook = afterTimerWait) != NULL) hook();
            return i;
        }
        if (!timeout) pthread_cond_wait(&changed, &gate);
        else if (pthread_cond_timedwait(&changed, &gate, &until)) { unlock(); return STATUS_TIMEOUT; }
    }
}
static NTSTATUS KeWaitForSingleObject(PVOID object, int reason, int mode, int alertable, PLARGE_INTEGER timeout)
{
    (void)reason; (void)mode; (void)alertable;
    return waitFor(1, &object, timeout);
}
static NTSTATUS KeWaitForMultipleObjects(ULONG count, PVOID *objects, int how, int reason, int mode, int alertable,
    PLARGE_INTEGER timeout, void *blocks)
{
    (void)how; (void)reason; (void)mode; (void)alertable; (void)blocks;
    return waitFor((int)count, objects, timeout);
}
#define WhWaitForSingleObject KeWaitForSingleObject

static void PsTerminateSystemThread(NTSTATUS status)
{
    (void)status;
    KeSetEvent(&current->Done, 0, 0);
    pthread_exit(NULL);
}
static void *threadStart(void *context)
{
    current = context;
    current->Start(current->Argument);
    PsTerminateSystemThread(STATUS_SUCCESS);
    return NULL;
}
static THREAD *startThread(PKSTART_ROUTINE start, PVOID argument, PVOID process, int irql)
{
    THREAD *thread = calloc(1, sizeof(*thread));    /* kept: objects outlive their threads here */
    pthread_t id;
    if (!thread) abort();
    thread->Start = start;
    thread->Argument = argument;
    thread->Process = process;
    thread->Irql = irql;
    if (pthread_create(&id, NULL, threadStart, thread)) abort();
    pthread_detach(id);
    return thread;
}
static NTSTATUS createThread(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, HANDLE process,
    PCLIENT_ID client, PKSTART_ROUTINE start, PVOID argument)
{
    (void)access; (void)attributes; (void)process; (void)client;
    if (failCreate) return STATUS_UNSUCCESSFUL;
    ++creates;
    ticksAdded += ticksForCreation;
    ticksForCreation = 0;
    *handle = startThread(start, argument, newProcess, newIrql);
    return STATUS_SUCCESS;
}
static int handlesClosed;
static NTSTATUS ZwClose(HANDLE handle) { (void)handle; ++handlesClosed; return STATUS_SUCCESS; }
static NTSTATUS ObReferenceObjectByPointer(PVOID object, ULONG access, PVOID type, int mode)
{
    (void)object; (void)access; (void)type; (void)mode;
    return STATUS_SUCCESS;
}
static void ObDereferenceObject(PVOID object) { (void)object; }
static LONG WhInterlockedAdd(volatile LONG *p, LONG n) { return __atomic_add_fetch(p, n, __ATOMIC_ACQ_REL); }
static PVOID WhAlloc(int pool, size_t bytes) { (void)pool; __atomic_add_fetch(&allocations, 1, __ATOMIC_ACQ_REL); return calloc(1, bytes); }
static void WhFree(PVOID p) { __atomic_add_fetch(&frees, 1, __ATOMIC_ACQ_REL); free(p); }
static BOOLEAN WhHostOutsideBegin(void) { return FALSE; }
static void WhHostOutsideEnd(BOOLEAN marked) { (void)marked; }
typedef struct WH_DEADLINE { ULONG Start; LONGLONG Interval; BOOLEAN TryPnp; } WH_DEADLINE;

static char logs[8192];
static pthread_mutex_t logGate = PTHREAD_MUTEX_INITIALIZER;
static void WhLog(const char *format, ...)
{
    va_list args;
    size_t used;
    pthread_mutex_lock(&logGate);
    used = strlen(logs);
    va_start(args, format);
    vsnprintf(logs + used, sizeof(logs) - used, format, args);
    va_end(args);
    pthread_mutex_unlock(&logGate);
}
static int logged(const char *part)
{
    const char *at;
    int n = 0;
    pthread_mutex_lock(&logGate);
    for (at = logs; (at = strstr(at, part)) != NULL; at += strlen(part)) ++n;
    pthread_mutex_unlock(&logGate);
    return n;
}
static PVOID WhSystemRoutine(const char *name) { return !strcmp(name, "PsCreateSystemThread") ? (PVOID)createThread : NULL; }

/* ------------------------------------------------- the kernel's services */

static struct {
    ULONG Maximum, Minimum, Current;
    int Flag, Sets, Releases, FailRelease;
    int Hold, Inside;                   /* a set waits inside the kernel until Hold is cleared */
    int Wrong;                          /* a call not from the System process at PASSIVE_LEVEL */
} k = { .Maximum = 100144, .Minimum = 10032, .Current = 100144 };

static ULONG KeQueryTimeIncrement(void) { return 100144; }

static NTSTATUS NTAPI kernelSet(ULONG desired, BOOLEAN set, PULONG actual)
{
    NTSTATUS status = STATUS_SUCCESS;
    lock();
    if (current->Irql || current->Process != PsInitialSystemProcess) ++k.Wrong;
    if (set) {
        ++k.Inside;
        pthread_cond_broadcast(&changed);
        while (k.Hold) pthread_cond_wait(&changed, &gate);
        --k.Inside;
        ++k.Sets;
        k.Flag = 1;
        if (desired < k.Minimum) desired = k.Minimum;
        if (desired < k.Current) k.Current = desired;
    } else {
        ++k.Releases;
        if (k.FailRelease) status = STATUS_UNSUCCESSFUL;
        else { k.Flag = 0; k.Current = k.Maximum; }
    }
    *actual = k.Current;
    pthread_cond_broadcast(&changed);
    unlock();
    return status;
}
static NTSTATUS NTAPI kernelQuery(PULONG maximum, PULONG minimum, PULONG now)
{
    if (current->Irql || current->Process != PsInitialSystemProcess) ++k.Wrong;
    *maximum = k.Maximum; *minimum = k.Minimum; *now = k.Current;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------- the kernel's image */

#include "htimerres.h"
#include "htimerres_image.h"
/* The row of the kernel, with the checksums of the simulated code. */
static const WH_TIMERRES_ROW *simulatedRow(unsigned long stamp, unsigned long size, unsigned long checksum)
{
    return WhTimerResRow(stamp, size, checksum) ? &testRow : NULL;
}
#define WhTimerResRow(stamp, size, checksum) simulatedRow(stamp, size, checksum)

typedef struct { struct { ULONG VirtualSize; } Misc; ULONG VirtualAddress, SizeOfRawData, Characteristics; } SECTION, *PIMAGE_SECTION_HEADER;
typedef struct {
    struct { ULONG TimeDateStamp; USHORT NumberOfSections; } FileHeader;
    struct { ULONG SizeOfImage, CheckSum; } OptionalHeader;
    SECTION Sections[1];
} *PIMAGE_NT_HEADERS;
#define IMAGE_FIRST_SECTION(nt) ((nt)->Sections)
#define IMAGE_SCN_CNT_CODE 0x20
#define IMAGE_SCN_MEM_EXECUTE 0x20000000
typedef struct { PUCHAR Base; } WH_MODULE;
static WH_MODULE kernelModule, halModule;
static struct { struct { ULONG a; USHORT b; } f; struct { ULONG a, b; } o; SECTION s[1]; } kernelHeaders, halHeaders;
extern int WhNtVersion, WhSystemLevel;

static WH_MODULE *WhFindModule(const char *name) { return !strcmp(name, "hal.dll") ? &halModule : &kernelModule; }
static PIMAGE_NT_HEADERS WhImageHeaders(PVOID base)
{
    return base == kernelModule.Base ? (PIMAGE_NT_HEADERS)(PVOID)&kernelHeaders : (PIMAGE_NT_HEADERS)(PVOID)&halHeaders;
}
static PVOID WhDirectKernelRoutine(const char *name)
{
    return img + (!strcmp(name, "ZwClose") ? CLOSE : !strcmp(name, "NtClose") ? NTCLOSE : 0);
}
static PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal)
{
    (void)module; (void)ordinal; (void)byOrdinal;
    return (PVOID)slotRoutine(!strcmp(name, "ExAcquireFastMutex") ? 1 : !strcmp(name, "ExReleaseFastMutex") ? 2 : 0);
}
static PVOID WhSystemData(const char *name, ULONG bytes) { (void)name; (void)bytes; return descriptor; }

/* ------------------------------------------------- the host's own text */

#include "timer-system.h"
static NTSTATUS shutdownEarly(PVOID unused) { (void)unused; return STATUS_SUCCESS; }

static BOOLEAN npxVerified;
static NTSTATUS NTAPI keSaveFloatingPointState(PVOID save) { (void)save; return STATUS_SUCCESS; }
static NTSTATUS NTAPI keRestoreFloatingPointState(PVOID save) { (void)save; return STATUS_SUCCESS; }
#define WhStrICmp strcasecmp
#include "timer-glue.h"
static KEVENT *timerEventAt(void) { return &timerEvent; }

/* hexport.c's own resolver, whole, is a file of its own (hnpxtimer_test.py),
 * and so are hload.c's import binding and the routine it installs as
 * MmGetSystemRoutineAddress, the only ways a hosted image gets a name. The
 * resolver asks the two routines below for the
 * kernel's exports and for the shared answers. */
PVOID testImport(const char *name);     /* an image's import of ntoskrnl.exe */
PVOID testRunTime(const char *name);    /* a call through its MmGetSystemRoutineAddress import */
static ULONG NTAPI sharedTimer(ULONG desired, BOOLEAN set) { (void)desired; (void)set; return KeQueryTimeIncrement(); }
static NTSTATUS NTAPI sharedFloat(PVOID save) { (void)save; return (NTSTATUS)0xc000014aul; }
static NTSTATUS NTAPI nativeFloat(PVOID save) { (void)save; return STATUS_SUCCESS; }
PVOID testShared(const char *name)
{
    return !strcmp(name, "ExSetTimerResolution") ? (PVOID)sharedTimer : strstr(name, "FloatingPointState") ? (PVOID)sharedFloat : NULL;
}
/* NT 4.0 alone has the floating point pair, none has the timer. */
PVOID testNative(const char *name)
{
    return WhNtVersion == 0x0400 && strstr(name, "FloatingPointState") ? (PVOID)nativeFloat : NULL;
}

/* ------------------------------------------------- the cases */

static const struct { ULONG Version, Stamp, Size, Checksum; int Row; const char *Name; } kernels[] = {
    { 0x0350, 0x2e6a07f7, 0x000be000, 0x000bcfce, 1, "3.5" }, { 0x0350, 0x2e6a0826, 0x000bf000, 0x000bc81d, 1, "3.5 MP" },
    { 0x0351, 0x2fc653bc, 0x000bbb80, 0x000cec3e, 1, "3.51" }, { 0x0351, 0x2fc653e6, 0x000be800, 0x000cb271, 1, "3.51 MP" },
    { 0x0400, 0x3255a915, 0x000d3fc0, 0x000d90d0, 1, "4.0" }, { 0x0400, 0x3255a937, 0x000d80c0, 0x000e76ab, 1, "4.0 MP" },
    { 0x0310, 0x2c51c0e8, 0x000c2000, 0x000c967a, 0, "3.1" }, { 0x0400, 0x337546bf, 0x000df500, 0x000e92eb, 0, "4.0 with a service pack" },
};
#define KERNELS (int)(sizeof(kernels) / sizeof(kernels[0]))

/* The host's start on a kernel, as DriverEntry has it: the factory, then the checks. */
enum { FAULT_NONE, FAULT_CODE, FAULT_NOT_EXECUTABLE };
static void hostStart(int which, int fault)
{
    const WH_TIMERRES_ROW *row = (WhTimerResRow)(kernels[which].Stamp, kernels[which].Size, kernels[which].Checksum);
    if (!row) row = (WhTimerResRow)(kernels[4].Stamp, kernels[4].Size, kernels[4].Checksum);  /* bytes that would pass */
    /* At the kernels' own base, which a 32-bit process of a 64-bit system can have. */
    img = mmap((void *)WH_TIMERRES_BASE, 0x100000, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (img != (void *)WH_TIMERRES_BASE) { printf("FAIL no memory at the kernels' base\n"); abort(); }
    buildImage(row);
    if (fault == FAULT_CODE) img[row->Set.Rva + 1] ^= 1;
    kernelModule.Base = img;
    halModule.Base = (PUCHAR)&halHeaders;
    kernelHeaders.f.a = kernels[which].Stamp;
    kernelHeaders.f.b = 1;
    kernelHeaders.o.a = kernels[which].Size;
    kernelHeaders.o.b = kernels[which].Checksum;
    kernelHeaders.s[0].Misc.VirtualSize = kernels[which].Size;
    kernelHeaders.s[0].Characteristics = fault == FAULT_NOT_EXECUTABLE ? IMAGE_SCN_CNT_CODE : IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE;
    WhNtVersion = kernels[which].Version;
    systemFactoryInit();
    WhTimerResInit(systemReady);
}

typedef ULONG (NTAPI *SET_RESOLUTION)(ULONG, BOOLEAN);

static int offered(const char *name, PVOID want)
{
    int good;
    WhSystemLevel = 0x120;
    good = testImport(name) == want && testRunTime(name) == want;
    WhSystemLevel = 0x600;
    return good && testImport(name) == want && testRunTime(name) == want;
}

static int which;

static void caseVerified(void)
{
    hostStart(which, FAULT_NONE);
    CHECK(offered("ExSetTimerResolution", (PVOID)exSetTimerResolution),
          "resolver: the host's timer routine by import and at run time on a verified kernel");
    npxVerified = WhNtVersion < 0x0400;     /* record 0183's rows for it end with 3.51 */
    CHECK(offered("KeSaveFloatingPointState", WhNtVersion < 0x0400 ? (PVOID)keSaveFloatingPointState : (PVOID)nativeFloat) &&
          offered("KeRestoreFloatingPointState", WhNtVersion < 0x0400 ? (PVOID)keRestoreFloatingPointState : (PVOID)nativeFloat),
          "resolver: the floating point pair on a verified kernel, NT 4.0 its own");
    CHECK(exSetTimerResolution(20000, TRUE) == 20000 && k.Sets == 1 && !k.Wrong, "a set on a verified kernel");
}

static void caseNoRow(void)
{
    hostStart(which, FAULT_NONE);
    CHECK(offered("ExSetTimerResolution", (PVOID)sharedTimer), "resolver: the shared answer on a kernel with no row");
    if (WhNtVersion < 0x0400) CHECK(offered("KeSaveFloatingPointState", (PVOID)sharedFloat) &&
        offered("KeRestoreFloatingPointState", (PVOID)sharedFloat), "resolver: the shared refusal on an unverified kernel");
    WhTimerResShutdown();
    CHECK(!k.Sets && !k.Releases && !logged("shutdown"), "nothing to release and nothing logged where never published");
}

static void caseNotExecutable(void)
{
    hostStart(which, FAULT_NOT_EXECUTABLE);
    CHECK(offered("ExSetTimerResolution", (PVOID)sharedTimer) && logged("step 2"), "a section of code without the execute flag refused");
}

static void caseUnverified(void)
{
    hostStart(which, FAULT_CODE);
    CHECK(offered("ExSetTimerResolution", (PVOID)sharedTimer), "resolver: the shared answer on a kernel that fails its checks");
    CHECK(logged("step 3"), "the failed step logged");
}

/* systemCreate is assigned, and the factory's thread cannot be made. */
static void caseFactoryFails(void)
{
    SET_RESOLUTION routine;
    int before;
    failCreate = 1;
    hostStart(2, FAULT_NONE);
    failCreate = 0;
    CHECK(systemCreate != NULL && !systemReady && !timerPublished && logged("step 6"),
          "not published when the factory's thread cannot be made");
    CHECK(offered("ExSetTimerResolution", (PVOID)sharedTimer), "resolver: the shared answer without the factory");
    routine = (SET_RESOLUTION)testRunTime("ExSetTimerResolution");
    CHECK(routine(10000, TRUE) == 100144, "the shared answer at PASSIVE_LEVEL without the factory");
    current->Irql = APC_LEVEL;
    CHECK(routine(10000, TRUE) == 100144, "the shared answer at APC_LEVEL without the factory");
    before = creates;
    WhTimerResShutdown();
    current->Irql = PASSIVE_LEVEL;
    CHECK(timer.Closed && creates == before && !k.Sets && !k.Releases && !logged("shutdown"),
          "nothing to release and nothing logged where never published");
}

static THREAD *setter;
static void rememberSetter(void) { setter = current; }

static void caseHandoff(void)
{
    hostStart(2, FAULT_NONE);
    afterTimerWait = rememberSetter;
    CHECK(exSetTimerResolution(20000, TRUE) == 20000 && setter && setter != current,
          "the work on a new thread for a System caller at PASSIVE_LEVEL");
    current->Process = &programId;
    CHECK(exSetTimerResolution(15000, TRUE) == 15000 && setter != current && !k.Wrong, "a set from a program's thread");
    current->Irql = APC_LEVEL;
    CHECK(exSetTimerResolution(12000, TRUE) == 12000 && setter != current && !k.Wrong, "a set at APC_LEVEL");
    current->Irql = DISPATCH_LEVEL;
    CHECK(exSetTimerResolution(10032, TRUE) == 12000 && k.Sets == 3 && timer.Count == 3 && logged("above APC_LEVEL changes nothing") == 1,
          "a set at DISPATCH_LEVEL changes nothing");
    current->Irql = PASSIVE_LEVEL;
    failCreate = 1;
    CHECK(exSetTimerResolution(10032, TRUE) == 12000 && exSetTimerResolution(0, FALSE) == 12000 && k.Sets == 3 &&
          timer.Count == 3 && logged("no thread for the call") == 1, "a handoff that fails changes nothing");
    failCreate = 0;
    current->Process = &systemProcessId;
    CHECK(exSetTimerResolution(0, FALSE) == 12000 && exSetTimerResolution(0, FALSE) == 12000 &&
          exSetTimerResolution(0, FALSE) == 100144 && k.Releases == 1 && !k.Flag, "the last release after them");
}

static void leaveProcess(void) { current->Process = &programId; }
static void raiseLevel(void) { current->Irql = APC_LEVEL; }

/* The context lost while the worker waited for the event, with a request
 * held: a coarser set and a release, which need no call to change the count. */
static void caseContextLost(void)
{
    hostStart(2, FAULT_NONE);
    CHECK(exSetTimerResolution(20000, TRUE) == 20000 && exSetTimerResolution(30000, TRUE) == 20000 && timer.Count == 2,
          "two requests held");
    afterTimerWait = which ? raiseLevel : leaveProcess;
    CHECK(exSetTimerResolution(30000, TRUE) == 20000 && timer.Count == 2, "a coarser set refused after the event changes no count");
    CHECK(exSetTimerResolution(0, FALSE) == 20000 && timer.Count == 2, "a release refused after the event changes no count");
    CHECK(logged("work left the System process") == 2 && k.Sets == 1 && !k.Releases && !k.Wrong, "refused work logged, nothing called");
    WhTimerResShutdown();
    CHECK(timer.Held && !k.Releases && !k.Wrong && logged("not released (c0000184)") == 1, "a shutdown step refused after the event");
    afterTimerWait = NULL;
    CHECK(exSetTimerResolution(0, FALSE) == 20000 && exSetTimerResolution(0, FALSE) == 100144 && k.Releases == 1 && !timer.Held,
          "the event free after refused work, and the count true");
}

static void caseWrongContext(void)
{
    hostStart(2, FAULT_NONE);
    newProcess = &programId;
    CHECK(exSetTimerResolution(20000, TRUE) == 100144 && !timer.Count && logged("work found outside"),
          "a worker outside the System process does nothing");
    newProcess = &systemProcessId;
    newIrql = APC_LEVEL;
    CHECK(exSetTimerResolution(20000, TRUE) == 100144 && !timer.Count && logged("work found outside") == 2,
          "a worker above PASSIVE_LEVEL does nothing");
    newIrql = PASSIVE_LEVEL;
    looksLeft = 2;                      /* its start, the event, then the call */
    CHECK(exSetTimerResolution(20000, TRUE) == 100144 && !timer.Count && !timer.Held && logged("a call outside") == 1,
          "a worker found outside the System process before the call does not call");
    looksLeft = -1;
    CHECK(!k.Wrong && !k.Sets, "no service of the kernel called from a wrong context");
    CHECK(exSetTimerResolution(20000, TRUE) == 20000 && timer.Count == 1, "the event free again after refused work");
    newProcess = &programId;
    WhTimerResShutdown();
    CHECK(!k.Wrong && !k.Releases && logged("not released (c0000184)") == 1, "a shutdown worker in a wrong context logged");
}

typedef struct { ULONG Desired; BOOLEAN Set; ULONG Answer; } CALL;
static void callThread(PVOID context) { CALL *call = context; call->Answer = exSetTimerResolution(call->Desired, call->Set); }
static void shutdownThread(PVOID unused) { (void)unused; WhTimerResShutdown(); }
static int isDone(THREAD *thread)
{
    int done;
    lock();
    done = thread->Done.Signalled;
    unlock();
    return done;
}
static void join(THREAD *thread) { KeWaitForSingleObject(&thread->Done, 0, 0, 0, NULL); }
/* Whether the value comes within two seconds. */
static int becomes(volatile int *value, int want)
{
    struct timespec until;
    int in;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 2;
    lock();
    while (*value != want && !pthread_cond_timedwait(&changed, &gate, &until)) ;
    in = *value == want;
    unlock();
    return in;
}
static void openKernel(void)
{
    lock();
    k.Hold = 0;
    pthread_cond_broadcast(&changed);
    unlock();
}

/* Two calls wait for the held event; which first is the caller's order. */
static void caseOverlap(void)
{
    CALL a = { 0, FALSE, 0 }, b = { 30000, TRUE, 0 };
    CALL *first = which ? &b : &a, *second = which ? &a : &b;
    THREAD *one, *two;
    hostStart(2, FAULT_NONE);
    CHECK(exSetTimerResolution(20000, TRUE) == 20000, "the first set");
    KeWaitForSingleObject(&timerEvent, 0, 0, 0, NULL);
    one = startThread(callThread, first, &systemProcessId, 0);
    CHECK(becomes(&waitingForTimer, 1), "a call waits for the held event");
    two = startThread(callThread, second, &programId, APC_LEVEL);
    CHECK(becomes(&waitingForTimer, 2), "both calls wait for the held event");
    CHECK(k.Sets == 1 && !k.Releases, "nothing changes while the event is held");
    KeSetEvent(&timerEvent, 0, 0);
    join(one);
    join(two);
    if (which) CHECK(b.Answer == 20000 && a.Answer == 20000 && k.Sets == 1 && !k.Releases && timer.Count == 1 && timer.Sent == 20000,
                     "a set then a release, overlapping");
    else CHECK(a.Answer == 100144 && b.Answer == 30000 && k.Sets == 2 && k.Releases == 1 && timer.Count == 1 && timer.Sent == 30000,
               "a release then a set, overlapping");
}

/* The event held across the shutdown: a set waiting for it is not admitted
 * any more, and the shutdown's step releases after it. */
static void caseHeldAcross(void)
{
    CALL late = { 10032, TRUE, 0 };
    THREAD *set, *down;
    hostStart(2, FAULT_NONE);
    exSetTimerResolution(20000, TRUE);
    KeWaitForSingleObject(&timerEvent, 0, 0, 0, NULL);
    set = startThread(callThread, &late, &systemProcessId, 0);
    CHECK(becomes(&waitingForTimer, 1), "a set waits for the held event");
    down = startThread(shutdownThread, NULL, &systemProcessId, 0);
    CHECK(becomes(&waitingForTimer, 2) && timer.Closed && !k.Releases && !isDone(down), "the shutdown's step waits for the held event");
    KeSetEvent(&timerEvent, 0, 0);
    join(set);
    join(down);
    CHECK(k.Sets == 1 && late.Answer == 20000, "a set waiting at the shutdown never reaches the kernel");
    CHECK(k.Releases == 1 && !timer.Held && k.Current == 100144 && !logged("not released"), "released after the held event");
}

/* A set admitted before the shutdown is still inside the kernel. */
static void caseSetInside(void)
{
    CALL fine = { 10032, TRUE, 0 };
    THREAD *set, *down;
    hostStart(2, FAULT_NONE);
    k.Hold = 1;
    set = startThread(callThread, &fine, &systemProcessId, 0);
    CHECK(becomes(&k.Inside, 1) && !timer.Held, "the set not finished");
    down = startThread(shutdownThread, NULL, &systemProcessId, 0);
    CHECK(becomes(&waitingForTimer, 1) && !k.Releases && !isDone(down), "no release before the admitted set has finished");
    openKernel();
    join(set);
    join(down);
    CHECK(fine.Answer == 10032 && k.Sets == 1 && k.Releases == 1 && !k.Flag && !timer.Held && k.Current == 100144,
          "the admitted set finished, then released");
    CHECK(exSetTimerResolution(10032, TRUE) == 100144 && k.Sets == 1, "no set after the shutdown");
    CHECK(timer.Count == 1 && exSetTimerResolution(0, FALSE) == 100144 && exSetTimerResolution(0, FALSE) == 100144 &&
          !timer.Count && k.Releases == 1, "a release after the shutdown's calls nothing");
}

/* The shutdown's worker runs and cannot finish within its bound. */
static void caseBoundExpires(void)
{
    CALL fine = { 10032, TRUE, 0 };
    THREAD *set;
    LONGLONG before;
    int i;
    hostStart(2, FAULT_NONE);
    k.Hold = 1;
    set = startThread(callThread, &fine, &systemProcessId, 0);
    CHECK(becomes(&k.Inside, 1), "a set inside the kernel");
    longestWait = 0;
    before = realTime();
    WhTimerResShutdown();
    before = (realTime() - before) * SPEED;
    CHECK(waitingForTimer == 1 && !k.Releases, "the shutdown goes on while its worker still waits");
    CHECK(before >= 49000000, "the worker waited for as long as its bound");
    /* What was asked for, since a busy machine can return late. */
    CHECK(longestWait <= 50000000, "no wait longer than the bound");
    CHECK(logged("timer resolution not released (00000102)") == 1, "a release past its bound logged");
    openKernel();
    join(set);
    CHECK(becomes(&k.Releases, 1), "the late worker reaches the kernel");
    KeWaitForSingleObject(&timerEvent, 0, 0, 0, NULL);
    CHECK(!timer.Held && !k.Flag && k.Current == 100144, "the late worker still releases");
    for (i = 0; i < 1000 && allocations != frees; ++i) usleep(1000);
    CHECK(allocations == frees, "the late worker's call freed once by its last owner");
}

/* Two of the five seconds go before the shutdown's worker is ready: the
 * last wait, for its end, is given what is left and no more. */
static void caseBoundShared(void)
{
    CALL fine = { 10032, TRUE, 0 };
    THREAD *set;
    hostStart(2, FAULT_NONE);
    k.Hold = 1;
    set = startThread(callThread, &fine, &systemProcessId, 0);
    CHECK(becomes(&k.Inside, 1), "a set inside the kernel");
    clockStopped = 1;
    ticksForCreation = 200;             /* 200 ticks of 10.0144 ms */
    longestWait = lastWait = 0;
    WhTimerResShutdown();
    CHECK(logged("timer resolution not released (00000102)") == 1 && !ticksForCreation, "the shared bound expired");
    CHECK(longestWait <= 50000000, "no wait longer than the bound");
    CHECK(lastWait == 50000000 - 200 * 100144, "the last wait has only the remainder");
    openKernel();
    join(set);
    CHECK(becomes(&k.Releases, 1), "the late worker reaches the kernel");
}

static void caseShutdownFails(void)
{
    hostStart(2, FAULT_NONE);
    exSetTimerResolution(20000, TRUE);
    if (which) {
        failCreate = 1;
        WhTimerResShutdown();
        CHECK(!k.Releases && logged("not released (c000009a)") == 1, "no thread for the shutdown's release logged");
    } else {
        k.FailRelease = 1;
        WhTimerResShutdown();
        CHECK(k.Releases == 1 && timer.Held && logged("not released (c0000001)") == 1, "a refused release at shutdown logged");
    }
}

/* ------------------------------------------------- WKNPX.SYS's DriverEntry */

typedef struct { ULONG Flags; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct { USHORT Length, MaximumLength; const wchar_t *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { PVOID MajorFunction[28]; } *PDRIVER_OBJECT;
typedef struct { int Unused; } KTIMER, KDPC;
#define IRP_MJ_MAXIMUM_FUNCTION 27
#define FILE_DEVICE_UNKNOWN 0x22
#define DO_DEVICE_INITIALIZING 0x80
static KTIMER sampleTimer;
static KDPC sampleDpc;
static KEVENT sampleGate;
static int entryFails, devices, links, workers, order;
static DEVICE_OBJECT entryDevice;
static void dispatch(void) {}
static void onSample(void) {}
static void worker(PVOID context) { (void)context; }
static void readVersion(void) {}
static void KeInitializeTimer(KTIMER *timerObject) { (void)timerObject; }
static void KeInitializeDpc(KDPC *dpc, void (*routine)(void), PVOID context) { (void)dpc; (void)routine; (void)context; }
static void RtlInitUnicodeString(PUNICODE_STRING out, const wchar_t *text) { out->Buffer = text; out->Length = out->MaximumLength = 0; }
#define DbgPrint(...) ((void)0)
static NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name, ULONG type, ULONG flags,
    BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    (void)driver; (void)extension; (void)name; (void)type; (void)flags; (void)exclusive;
    if (entryFails == 1) return STATUS_INSUFFICIENT_RESOURCES;
    ++devices;
    entryDevice.Flags = DO_DEVICE_INITIALIZING;
    *device = &entryDevice;
    return STATUS_SUCCESS;
}
static NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING name)
{
    (void)link; (void)name;
    if (entryFails == 2) return STATUS_UNSUCCESSFUL;
    ++links;
    return STATUS_SUCCESS;
}
static NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link) { (void)link; --links; order = order * 10 + 1; return STATUS_SUCCESS; }
static void IoDeleteDevice(PDEVICE_OBJECT device) { (void)device; --devices; order = order * 10 + 2; }
static NTSTATUS PsCreateSystemThread(PHANDLE handle, ULONG access, PVOID attributes, HANDLE process, PVOID client,
    PKSTART_ROUTINE start, PVOID context)
{
    (void)access; (void)attributes; (void)process; (void)client; (void)start; (void)context;
    if (entryFails == 3) return STATUS_INVALID_DEVICE_STATE;
    ++workers;
    *handle = &workers;
    return STATUS_SUCCESS;
}
#include "wknpx-entry.h"

static void caseEntry(void)
{
    static const NTSTATUS answers[] = { STATUS_SUCCESS, STATUS_INSUFFICIENT_RESOURCES, STATUS_UNSUCCESSFUL, STATUS_INVALID_DEVICE_STATE };
    static const char *const names[] = { "WKNPX: a load", "WKNPX: a load without its device fails",
        "WKNPX: a load without its link fails", "WKNPX: a load without its thread fails" };
    PVOID functions[28];
    NTSTATUS status;
    entryFails = which;
    status = DriverEntry((PDRIVER_OBJECT)(PVOID)functions, NULL);
    CHECK(status == answers[which], names[which]);
    if (which) CHECK(!devices && !links && !workers && !handlesClosed && (which != 3 || order == 12),
                     "WKNPX: nothing stays of a failed load");
    else CHECK(devices == 1 && links == 1 && workers == 1 && handlesClosed == 1 && !(entryDevice.Flags & DO_DEVICE_INITIALIZING),
               "WKNPX: the device can be opened after the load");
}

/* ------------------------------------------------- WKNPX.SYS's nested saves */

typedef struct { int Saved; } KFLOATING_SAVE;
static int saves, live, refusals, probeFailures;
static NTSTATUS KeSaveFloatingPointState(KFLOATING_SAVE *save)
{
    if (++saves == which) return STATUS_INSUFFICIENT_RESOURCES;
    save->Saved = ++live;
    return STATUS_SUCCESS;
}
static NTSTATUS KeRestoreFloatingPointState(KFLOATING_SAVE *save)
{
    if (!live || save->Saved != live) { ++refusals; return STATUS_UNSUCCESSFUL; }
    --live;
    return STATUS_SUCCESS;
}
static void check(int ok, const char *what) { (void)what; if (!ok) ++probeFailures; }
static ULONG build;
static BOOLEAN hostServes(void) { return build < 1381; }
#include "wknpx-nested.h"

/* which: the save that fails, 0 for none; 3: on NT 4.0, whose own pair is
 * not asked to refuse. */
static void caseNested(void)
{
    build = which == 3 ? 1381 : 1057;
    nested();
    CHECK(!live, "WKNPX: no save left whatever the inner one does");
    CHECK(probeFailures == (which == 1 || which == 2), "WKNPX: a failed save reported");
    CHECK(refusals == (which ? 0 : 2), "WKNPX: the refused restores of the nested case");
}

static int run(void (*body)(void), int argument, const char *name)
{
    int status;
    pid_t child;
    fflush(stdout);
    child = fork();
    if (!child) {
        current = &mainThread;
        which = argument;
        alarm(8);
        body();
        if (!checks) printf("FAIL %s checked nothing\n", name);
        fflush(stdout);
        _exit(failures || !checks ? 1 : 0);
    }
    if (child < 0 || waitpid(child, &status, 0) != child) return 1;
    if (WIFSIGNALED(status)) printf("FAIL %s ended by signal %d\n", name, WTERMSIG(status));
    return status != 0;
}

int main(void)
{
    int i, failed = 0, cases = 0;
    setvbuf(stdout, NULL, _IOLBF, 0);   /* a case that hangs keeps what it printed */
#define RUN(body, argument) (++cases, failed += run(body, argument, #body))
    for (i = 0; i < KERNELS; ++i) {
        if (kernels[i].Row) { RUN(caseVerified, i); RUN(caseUnverified, i); }
        else RUN(caseNoRow, i);
    }
    RUN(caseNotExecutable, 2);
    RUN(caseFactoryFails, 0);
    RUN(caseHandoff, 0);
    RUN(caseWrongContext, 0);
    for (i = 0; i < 2; ++i) RUN(caseContextLost, i);
    for (i = 0; i < 2; ++i) RUN(caseOverlap, i);
    RUN(caseHeldAcross, 0);
    RUN(caseSetInside, 0);
    RUN(caseBoundExpires, 0);
    RUN(caseBoundShared, 0);
    for (i = 0; i < 2; ++i) RUN(caseShutdownFails, i);
    for (i = 0; i < 4; ++i) RUN(caseEntry, i);
    for (i = 0; i < 4; ++i) RUN(caseNested, i);
    if (failed) { printf("hnpxtimer_test: %d of %d cases failed\n", failed, cases); return 1; }
    printf("hnpxtimer_test: %d cases passed\n", cases);
    return 0;
}
