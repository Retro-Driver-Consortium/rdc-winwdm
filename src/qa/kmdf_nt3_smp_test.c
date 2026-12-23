/* The per-processor DPC flush of WDMHOST.SYS on a multiprocessor NT 3.1
 * or 3.50 (record 0101, amendment "the own route on NT 3.1 to 3.51",
 * "Processors"), with simulated processors and threads: the start's bound
 * threads, their self check and the verdict, KeFlushQueuedDpcs through
 * those threads with its re-check and bounded retry, and the processor map
 * KeGetCurrentProcessorNumber answers from. kmdf_nt3_host_test.py extracts
 * the host's bodies (host/hwdm600.c) into kmdf_nt3_smp_under_test.h and
 * copies host/h600pure.h into h600pure_under_test.h.
 *
 * A simulated thread runs synchronously: PsCreateSystemThread runs its
 * start (the bind and the self check), and setting a thread's request
 * event runs one flush service on it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "h600pure_under_test.h"

typedef unsigned char BOOLEAN, UCHAR, *PUCHAR, KIRQL, *PKIRQL;
typedef signed char CCHAR, KPROCESSOR_MODE;
typedef unsigned long ULONG, ULONG_PTR, KAFFINITY;
typedef long LONG, NTSTATUS, KPRIORITY;
typedef long long LONGLONG;
typedef void VOID, *PVOID, *HANDLE, **PHANDLE, *PKTHREAD, *PCLIENT_ID, *POBJECT_ATTRIBUTES;
typedef int THREADINFOCLASS, KWAIT_REASON;
typedef struct { LONGLONG QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct { int Signalled, Type; } KEVENT, *PKEVENT;
typedef struct _KDPC {
    void (*Routine)(struct _KDPC *, PVOID, PVOID, PVOID);
    PVOID Context;
} KDPC, *PKDPC;
typedef VOID (*PKSTART_ROUTINE)(PVOID);
typedef VOID (*SETTARGET)(PKDPC, CCHAR);
typedef VOID (*PKDEFERRED_ROUTINE)(PKDPC, PVOID, PVOID, PVOID);

#define NTAPI
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS 0L
#define STATUS_TIMEOUT 0x102L
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)
#define STATUS_NO_MEMORY ((NTSTATUS)0xC0000017L)
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2
#define IO_NO_INCREMENT 0
#define Executive 0
#define KernelMode 0
#define NotificationEvent 0
#define SynchronizationEvent 1
#define THREAD_ALL_ACCESS 0x1f03ffUL
#define ThreadAffinityMask 4
#define NtCurrentThread() ((HANDLE)-2)

static int failures;
static const char *current;
#define CHECK(c) do { if (!(c)) { printf("%s: line %d: %s\n", current, __LINE__, #c); ++failures; } } while (0)

static char logText[4096];
static int logLines;
static void WhLog(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsprintf(logText, format, args);
    va_end(args);
    ++logLines;
}

/* ---------------------------------------------- the host's other state */

static unsigned WhNtVersion;
typedef struct { KDPC Dpc; KEVENT Done; } FLUSH;
static FLUSH flushMarkers[32];
static KEVENT flushLock;
static KAFFINITY flushMask;
static SETTARGET targetDpc;
static unsigned long activeMask;
static VOID nativeTarget(PKDPC dpc, CCHAR cpu) { (void)dpc; (void)cpu; }

static KAFFINITY WhActiveProcessorMask(BOOLEAN *verified)
{
    if (verified) *verified = activeMask != 0;
    return activeMask;
}

static LONG WhInterlockedAdd(volatile LONG *value, LONG add)
{
    *value += add;
    return *value;
}

/* ------------------------------------------------ simulated processors */

static KIRQL irql;
static int running = -1;                 /* the simulated thread on the processor, or -1: the caller */
static unsigned callerCpu;
static unsigned threadCpu[32];           /* where each thread runs */
static unsigned bindTarget[32];          /* where a bind to bit k puts its thread */
static NTSTATUS bindStatus[32];
static unsigned long boundMask[32];
static int silent[32];                   /* a thread that never reports */
static int createFail = -1;
static int wrongLooks[32];               /* looks on another processor before the thread's own */
static int wrongNow, looks, delays, hangs, inserts, created, closes, bindsZw, bindsNt;
static int insertedOn[32], quitTold[32];
static unsigned long pcrOf[32], selfOf[32];
static int unreadable[32];
static int haveZw, haveDelay, haveCreate, havePriority;
static int threadPriority[32], priorityKept[32];
static int rival;                        /* a runnable thread of this priority on every processor */

static unsigned whereNow(void)
{
    return running < 0 ? callerCpu : threadCpu[running];
}

static void KeRaiseIrql(KIRQL level, PKIRQL old)
{
    *old = irql;
    irql = level;
}

static void KeLowerIrql(KIRQL old) { irql = old; }
static KIRQL KeGetCurrentIrql(void) { return irql; }

/* fs:[1Ch] of the processor the caller is on. */
static ULONG pcrSelf(void)
{
    unsigned cpu = whereNow();
    wrongNow = 0;
    if (running >= 0) {
        ++looks;
        if (wrongLooks[running] > 0) {
            --wrongLooks[running];
            wrongNow = 1;
            cpu = (cpu + 1) % 32;
        }
    }
    return pcrOf[cpu];
}

static int pcrSelfAt(ULONG p, ULONG *value)
{
    unsigned k;
    CHECK(irql == DISPATCH_LEVEL);
    for (k = 0; k < 32; ++k)
        if (pcrOf[k] == p) {
            if (unreadable[k]) return 0;
            *value = selfOf[k];
            return 1;
        }
    return 0;
}

static void KeInitializeEvent(PKEVENT event, int type, BOOLEAN state)
{
    event->Signalled = state;
    event->Type = type;
}

static void KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    dpc->Routine = routine;
    dpc->Context = context;
}

/* The marker goes to the queue of the processor that inserts it, and runs. */
static BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a, PVOID b)
{
    unsigned marker = (unsigned)((FLUSH *)dpc - flushMarkers);
    CHECK(irql == DISPATCH_LEVEL);
    CHECK(marker < 32);
    insertedOn[marker] = wrongNow ? (int)((whereNow() + 1) % 32) : (int)whereNow();
    ++inserts;
    dpc->Routine(dpc, dpc->Context, a, b);
    return TRUE;
}

static void smpServe(ULONG index);
static VOID smpThread(PVOID context);

static LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait);

static NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                                      BOOLEAN alertable, PLARGE_INTEGER timeout);

static NTSTATUS WhWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                                      BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PKEVENT event = object;
    (void)reason; (void)mode; (void)alertable;
    CHECK(!timeout);
    if (!event->Signalled) {
        ++hangs;                         /* the real caller would wait for ever */
        return STATUS_SUCCESS;
    }
    if (event->Type == SynchronizationEvent) event->Signalled = 0;
    return STATUS_SUCCESS;
}

/* The bind service of either name: the thread's own handle, the
 * affinity class, a KAFFINITY of one bit. */
static NTSTATUS bindThread(HANDLE thread, THREADINFOCLASS type, PVOID info, ULONG bytes)
{
    unsigned long mask = *(unsigned long *)info;
    unsigned bit;
    CHECK(thread == NtCurrentThread() && type == ThreadAffinityMask && bytes == sizeof(KAFFINITY));
    CHECK(running >= 0 && irql == PASSIVE_LEVEL);
    CHECK(mask && !(mask & (mask - 1)));
    for (bit = 0; bit < 32 && !(mask & (1UL << bit)); ++bit) ;
    boundMask[running] = mask;
    if (!NT_SUCCESS(bindStatus[running])) return bindStatus[running];
    threadCpu[running] = bindTarget[bit];
    return STATUS_SUCCESS;
}
static NTSTATUS bindZw(HANDLE t, THREADINFOCLASS c, PVOID i, ULONG b) { ++bindsZw; return bindThread(t, c, i, b); }
static NTSTATUS bindNt(HANDLE t, THREADINFOCLASS c, PVOID i, ULONG b) { ++bindsNt; return bindThread(t, c, i, b); }

static NTSTATUS delay(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    CHECK(mode == KernelMode && !alertable && interval->QuadPart == -1);
    CHECK(irql == PASSIVE_LEVEL);
    if (++delays > 100000) {
        /* A thread that never finds its processor waits for ever. */
        printf("%s: a thread never on its processor's PCR\n", current);
        exit(1);
    }
    return STATUS_SUCCESS;
}

static jmp_buf stopped;
static int stopExpected;
static unsigned long stopArgs[4];
static void KeBugCheckEx(ULONG code, ULONG a, ULONG b, ULONG c, ULONG d)
{
    CHECK(code == 0x1e && irql == PASSIVE_LEVEL);
    if (!stopExpected) {
        printf("%s: the system stopped\n", current);
        exit(1);
    }
    stopArgs[0] = a; stopArgs[1] = b; stopArgs[2] = c; stopArgs[3] = d;
    longjmp(stopped, 1);
}

static PKTHREAD KeGetCurrentThread(void) { return (PKTHREAD)0x1234; }

static KPRIORITY priority(PKTHREAD thread, KPRIORITY value)
{
    int before = threadPriority[running];
    CHECK(running >= 0 && thread == KeGetCurrentThread() && irql == PASSIVE_LEVEL);
    if (!priorityKept[running]) threadPriority[running] = value;
    return before;
}

static void smpReport(ULONG index);

/* The thread's start runs at once, on processor 0 until its bind. */
static NTSTATUS create(PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES attributes, HANDLE process,
                       PCLIENT_ID client, PKSTART_ROUTINE start, PVOID context)
{
    unsigned index = (unsigned)(ULONG_PTR)context;
    CHECK(access == THREAD_ALL_ACCESS && !attributes && !process && !client);
    CHECK(start == smpThread);
    if ((int)index == createFail) return STATUS_NO_MEMORY;
    *handle = (HANDLE)(ULONG_PTR)(0x100 + index);
    ++created;
    if (silent[index]) return STATUS_SUCCESS;
    running = (int)index;
    threadCpu[index] = 0;
    smpReport(index);
    running = -1;
    return STATUS_SUCCESS;
}

static PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "ZwSetInformationThread")) return haveZw ? (PVOID)bindZw : NULL;
    if (!strcmp(name, "NtSetInformationThread")) return (PVOID)bindNt;
    if (!strcmp(name, "KeDelayExecutionThread")) return haveDelay ? (PVOID)delay : NULL;
    if (!strcmp(name, "KeSetPriorityThread")) return havePriority ? (PVOID)priority : NULL;
    if (!strcmp(name, "PsCreateSystemThread")) return haveCreate ? (PVOID)create : NULL;
    return NULL;
}

static NTSTATUS ZwClose(HANDLE handle)
{
    (void)handle;
    ++closes;
    return STATUS_SUCCESS;
}

static void PsTerminateSystemThread(NTSTATUS status) { (void)status; }

#include "kmdf_nt3_smp_under_test.h"

/* A request runs one flush service on its thread; once the threads are
 * told to end it is counted instead. */
static LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    (void)increment;
    CHECK(!wait);
    if (event >= smpRequests && event < smpRequests + 32) {
        unsigned index = (unsigned)(event - smpRequests);
        int saved = running;
        KIRQL savedIrql = irql;
        if (smpQuit) {
            ++quitTold[index];
            event->Signalled = 1;
            return 0;
        }
        /* A runnable thread of the same or a higher priority keeps it off. */
        if (threadPriority[index] <= rival) return 0;
        running = (int)index;
        irql = PASSIVE_LEVEL;
        smpServe(index);
        running = saved;
        irql = savedIrql;
        return 0;
    }
    event->Signalled = 1;
    return 0;
}

static NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                                      BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PKEVENT event = object;
    (void)reason; (void)mode; (void)alertable;
    CHECK(object == &smpReported);
    CHECK(timeout && timeout->QuadPart == -(LONGLONG)WH600_SMP_START_MS * 10000);
    return event->Signalled ? STATUS_SUCCESS : STATUS_TIMEOUT;
}

/* --------------------------------------------------------------- cases */

static void reset(unsigned version, unsigned long mask)
{
    unsigned k;
    WhNtVersion = version;
    activeMask = mask;
    targetDpc = version >= 0x0351 ? nativeTarget : NULL;
    flushMask = 0;
    memset(flushMarkers, 0, sizeof(flushMarkers));
    KeInitializeEvent(&flushLock, SynchronizationEvent, TRUE);
    memset(smpReports, 0, sizeof(smpReports));
    memset(smpRequests, 0, sizeof(smpRequests));
    memset(smpPcrs, 0, sizeof(smpPcrs));
    smpMask = 0;
    smpPending = 0;
    smpQuit = smpVerified = FALSE;
    smpState = WH600_SMP_UNWANTED;
    smpFailed = 0;
    smpLostLogged = 0;
    smpBind = NULL;
    smpDelayRoutine = NULL;
    smpPriority = NULL;
    irql = PASSIVE_LEVEL;
    running = -1;
    callerCpu = 0;
    createFail = -1;
    for (k = 0; k < 32; ++k) {
        threadCpu[k] = 0;
        bindTarget[k] = k;
        bindStatus[k] = STATUS_SUCCESS;
        boundMask[k] = 0;
        silent[k] = 0;
        wrongLooks[k] = 0;
        insertedOn[k] = -1;
        quitTold[k] = 0;
        threadPriority[k] = 8;
        priorityKept[k] = 0;
        pcrOf[k] = selfOf[k] = 0xffdff000UL - k * 0x1000UL;
        unreadable[k] = 0;
    }
    wrongNow = looks = delays = hangs = inserts = created = closes = bindsZw = bindsNt = 0;
    haveZw = version >= 0x0350;
    haveDelay = haveCreate = havePriority = 1;
    rival = 0;
    logLines = 0;
    logText[0] = 0;
}

static unsigned bits(unsigned long mask)
{
    unsigned n = 0;
    for (; mask; mask &= mask - 1) ++n;
    return n;
}

/* Every processor of the mask's marker went to its own queue, once. */
static void flushOnEvery(unsigned long mask)
{
    unsigned k;
    for (k = 0; k < 32; ++k) insertedOn[k] = -1;
    inserts = hangs = 0;
    keFlushQueuedDpcs();
    CHECK(!hangs && inserts == (int)bits(mask));
    for (k = 0; k < 32; ++k)
        CHECK(insertedOn[k] == ((mask >> k) & 1 ? (int)k : -1));
    CHECK(flushLock.Signalled && irql == PASSIVE_LEVEL);
}

/* A refused start: no flush, no map, every thread made told to end. */
static void refused(int state, unsigned processor, const char *cause)
{
    unsigned k;
    ULONG which = 99;
    CHECK(WhSmpFlushState(&which) == state && which == processor);
    CHECK(!smpVerified && !flushMask && smpQuit);
    CHECK(strstr(logText, "per-processor DPC flush unavailable") && strstr(logText, cause));
    for (k = 0; k < 32; ++k)
        CHECK(quitTold[k] == (int)(((activeMask >> k) & 1) && (createFail < 0 || (int)k < createFail)));
    CHECK(!Wh600MaySupplyExport(WH600_DPC_FLUSH, flushMask, WH600_APC_CRITICAL));
}

/* NT 3.50 and NT 3.1, more than one processor: verified; each thread bound
 * to its own bit through the kernel's routine of that release; the flush
 * reaches every processor's queue; the map answers. */
static void verified(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350 };
    static const unsigned long masks[] = { 3, 0xb, 0x80000001UL };
    unsigned i, j, k;
    ULONG number;
    for (i = 0; i < 2; ++i)
        for (j = 0; j < 3; ++j) {
            reset(versions[i], masks[j]);
            WhSmpFlushStart();
            CHECK(WhSmpFlushState(NULL) == WH600_SMP_VERIFIED && smpVerified && flushMask == masks[j]);
            CHECK(versions[i] == 0x0310 ? bindsNt == (int)bits(masks[j]) && !bindsZw
                                        : bindsZw == (int)bits(masks[j]) && !bindsNt);
            CHECK(created == (int)bits(masks[j]) && closes == created && strstr(logText, "verified"));
            for (k = 0; k < 32; ++k)
                CHECK(boundMask[k] == (masks[j] & (1UL << k)));
            CHECK(Wh600MaySupplyExport(WH600_DPC_FLUSH, flushMask, WH600_APC_CRITICAL));
            flushOnEvery(masks[j]);
            flushOnEvery(masks[j]);
            for (k = 0; k < 32; ++k) {
                callerCpu = k;
                number = 99;
                CHECK(WhSmpProcessorNumber(&number) == ((masks[j] >> k) & 1) &&
                      number == ((masks[j] >> k) & 1 ? k : 99));
            }
        }
}

/* Not wanted: one processor, an unread mask, NT 3.51's or 4.0's targeting. */
static void unwanted(void)
{
    static const struct { unsigned Version; unsigned long Mask; } cases[] = {
        { 0x0310, 1 }, { 0x0350, 0 }, { 0x0350, 0x80000000UL }, { 0x0351, 3 }, { 0x0400, 3 }
    };
    unsigned i;
    ULONG number = 99;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        reset(cases[i].Version, cases[i].Mask);
        WhSmpFlushStart();
        CHECK(WhSmpFlushState(NULL) == WH600_SMP_UNWANTED && !created && !smpVerified && !flushMask);
        CHECK(!logLines && !WhSmpProcessorNumber(&number) && number == 99);
    }
}

/* A thread whose PCR's self pointer is not its own, or not resident. */
static void selfCheck(void)
{
    reset(0x0350, 7);
    selfOf[1] = pcrOf[2];
    WhSmpFlushStart();
    refused(WH600_SMP_SELF, 1, "self pointer");
    reset(0x0310, 3);
    unreadable[1] = 1;
    WhSmpFlushStart();
    refused(WH600_SMP_SELF, 1, "self pointer");
}

/* Two threads that report one processor. */
static void duplicate(void)
{
    reset(0x0350, 0xb);
    bindTarget[3] = 1;
    WhSmpFlushStart();
    refused(WH600_SMP_DUPLICATE, 3, "duplicate processor");
}

/* A failed bind is refused by its status. */
static void bindFailed(void)
{
    reset(0x0310, 3);
    bindStatus[1] = STATUS_ACCESS_DENIED;
    WhSmpFlushStart();
    refused(WH600_SMP_BIND, 1, "bind status");
    CHECK(strstr(logText, "status c0000022") != NULL);
}

/* A thread that never reports: the bounded wait's status. */
static void timeoutCase(void)
{
    WH600_SMP_REPORT reports[32];
    unsigned failed;
    reset(0x0350, 0xf);
    silent[2] = 1;
    WhSmpFlushStart();
    refused(WH600_SMP_TIMEOUT, 2, "timeout");
    CHECK(strstr(logText, "status 102") != NULL);
    /* The verdict itself takes a missing report for a timeout. */
    memset(reports, 0, sizeof(reports));
    reports[0].Reported = reports[0].SelfValid = reports[0].PriorityHeld = 1;
    CHECK(Wh600SmpVerdict(reports, 3, &failed) == WH600_SMP_TIMEOUT && failed == 1);
}

/* A thread not made, or no routine to make or bind one. */
static void creation(void)
{
    reset(0x0350, 7);
    createFail = 1;
    WhSmpFlushStart();
    refused(WH600_SMP_CREATE, 1, "not created");
    CHECK(strstr(logText, "status c0000017") != NULL);
    reset(0x0350, 3);
    haveDelay = 0;
    WhSmpFlushStart();
    CHECK(WhSmpFlushState(NULL) == WH600_SMP_NO_ROUTINE && !created && !flushMask && !smpVerified);
    CHECK(strstr(logText, "routine") != NULL);
    reset(0x0350, 3);
    haveCreate = 0;
    WhSmpFlushStart();
    CHECK(WhSmpFlushState(NULL) == WH600_SMP_NO_ROUTINE && !flushMask);
}

/* The flush ends beside a driver's realtime thread that never blocks, up
 * to the priority below the highest; a priority the kernel does not take,
 * or has no routine for, is refused at the start. */
static void priorities(void)
{
    reset(0x0350, 7);
    WhSmpFlushStart();
    CHECK(smpVerified);
    rival = 16;
    flushOnEvery(7);
    rival = 30;
    flushOnEvery(7);
    reset(0x0310, 7);
    priorityKept[2] = 1;
    WhSmpFlushStart();
    refused(WH600_SMP_PRIORITY, 2, "priority");
    reset(0x0350, 3);
    havePriority = 0;
    WhSmpFlushStart();
    CHECK(WhSmpFlushState(NULL) == WH600_SMP_NO_ROUTINE && !created && !flushMask);
}

/* A thread found off its PCR re-checks after the shortest delay and
 * inserts only on its own processor. Past the quiet retries it is logged
 * once and binds itself again before each look, and the flush still ends
 * only with that processor's marker: a DPC queued there before the flush
 * has run when it returns, however long that took. */
static void recheck(void)
{
    unsigned k;
    int binds;
    reset(0x0350, 7);
    WhSmpFlushStart();
    CHECK(smpVerified);
    delays = looks = 0;
    wrongLooks[1] = 3;
    flushOnEvery(7);
    CHECK(delays == 3 && looks == 3 + 3);
    delays = looks = 0;
    wrongLooks[2] = 40;
    binds = bindsZw;
    for (k = 0; k < 32; ++k) insertedOn[k] = -1;
    inserts = hangs = 0;
    logLines = 0;
    keFlushQueuedDpcs();
    CHECK(!hangs && inserts == 3 && insertedOn[0] == 0 && insertedOn[1] == 1 && insertedOn[2] == 2);
    CHECK(insertedOn[3] == -1 && looks == 2 + 41 && delays == 40);
    CHECK(bindsZw - binds == 40 - (int)WH600_SMP_RETRIES && boundMask[2] == 4);
    CHECK(logLines == 1 && strstr(logText, "not on its PCR") != NULL);
    CHECK(flushLock.Signalled);
    /* The last look that can still find it, then one more: the system
     * stops with that processor's marker never inserted, the caller never
     * let go. */
    wrongLooks[2] = WH600_SMP_RETRIES + WH600_SMP_REBINDS;
    flushOnEvery(7);
    wrongLooks[2] = WH600_SMP_RETRIES + WH600_SMP_REBINDS + 1;
    for (k = 0; k < 32; ++k) insertedOn[k] = -1;
    stopExpected = 1;
    if (!setjmp(stopped)) {
        keFlushQueuedDpcs();
        CHECK(0);
    }
    CHECK(insertedOn[2] == -1 && stopArgs[1] == 2 && stopArgs[2] == pcrOf[2] && !flushLock.Signalled);
    stopExpected = 0;
    running = -1;
}

/* Before the map is verified, KeGetCurrentProcessorNumber keeps its
 * earlier answer: none from the map. */
static void map(void)
{
    ULONG number = 99;
    reset(0x0350, 3);
    CHECK(!WhSmpProcessorNumber(&number) && number == 99);
    reset(0x0350, 3);
    selfOf[0] = 0;
    WhSmpFlushStart();
    callerCpu = 1;
    smpPcrs[1] = pcrOf[1];
    CHECK(!WhSmpProcessorNumber(&number) && number == 99);
    reset(0x0350, 3);
    WhSmpFlushStart();
    callerCpu = 5;
    CHECK(!WhSmpProcessorNumber(&number) && number == 99);
    /* Only a verified processor's PCR answers. */
    CHECK(Wh600SmpIndex(pcrOf, 0x5, pcrOf[1]) == -1 && Wh600SmpIndex(pcrOf, 0x5, pcrOf[2]) == 2);
}

static const struct { const char *Name; void (*Run)(void); } cases[] = {
    { "verified", verified },
    { "unwanted", unwanted },
    { "self", selfCheck },
    { "duplicate", duplicate },
    { "bind", bindFailed },
    { "timeout", timeoutCase },
    { "create", creation },
    { "priority", priorities },
    { "recheck", recheck },
    { "map", map },
};

int main(int argc, char **argv)
{
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (argc > 1 && strcmp(argv[1], cases[i].Name)) continue;
        current = cases[i].Name;
        cases[i].Run();
    }
    if (failures) return 1;
    if (argc == 1) printf("kmdf_nt3_smp_test: %u cases passed\n", (unsigned)(sizeof(cases) / sizeof(cases[0])));
    return 0;
}
