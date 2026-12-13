/* The test kernel of the host test of STREAM.SYS's WDM side
 * (src/qa/stream_kern_test.c): the NT kernel, HAL and I/O manager calls that
 * src/kernel/stream.c makes, for the build host (declared by
 * src/qa/stream_kern_host/ntddk.h).
 *
 * Threads are coroutines (ucontext): one runs at a time, and a switch comes
 * only where a thread waits, sleeps, ends, or is made to give way at a
 * preemption point the test chose (K_PreemptAt), so each run is one
 * repeatable interleaving. DPCs and work items run when the test settles the
 * kernel, when a thread sleeps, and when nothing else can run; timers run on
 * a virtual clock that moves only when a thread sleeps, the test advances it,
 * or nothing else can run. IRQL is kept per thread and every spin lock is
 * checked: a wait above PASSIVE_LEVEL, a lock taken twice or let go by a
 * thread that does not hold it, an event or timer used before it was
 * initialized or after its memory was freed, a work item freed while queued,
 * an IRP completed with a cancel routine still set or touched after its
 * completion, an MDL unmapped with its MappedSystemVa not as the kernel left
 * it are each a violation. Freed pool is filled and never reused, so a use
 * after free reads a pattern or faults. A state in which no thread can run
 * and nothing is due is a deadlock, which ends the run.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <ntddk.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#include <ucontext.h>

unsigned K_Violations, K_ExpectedViolations;
int K_PassiveTeardown;
int K_FailAllocAt, K_FailCreateDeviceAt, K_FailAttach, K_FailWorkItemAt, K_FailLockAt, K_FailRegisterInterfaceAt;
int K_FailDisableInterfaceAt;
int K_FailThread, K_MapAtPageStart, K_LegacyMapCalls, K_FailMapAt, K_FailExtensionAlloc;
PVOID K_ReadOnlyBuffer, K_FailedMapAddress;
#define MDL_PARTIAL 0x0010
#define MDL_PARTIAL_HAS_BEEN_MAPPED 0x0020
SIZE_T K_FailAllocBytes;
long K_PreemptAt, K_PreemptSeen;
int K_PreemptSuspend;
long K_PreemptTaken;
KT *K_Suspended, *K_PreemptThread;
int K_DbgPrints;
char K_DbgLast[200];
void (*K_OnTopComplete)(PIRP irp);
void (*K_BeforeDpc)(PKDPC dpc);

void K_Violation(const char *format, ...)
{
    va_list args;
    ++K_Violations;
    if (K_ExpectedViolations) { --K_ExpectedViolations; return; }
    printf("FAIL kernel: ");
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
    fflush(stdout);
}

/* ------------------------------------------------------------- threads */

#define STACK_BYTES (256 * 1024)
#define MAX_THREADS 64

struct _KTHREAD {
    ucontext_t Context;
    const char *Name;
    int Ended, Started;
    void (*Routine)(void *);
    void *Argument;
    KIRQL Irql;
    PKEVENT WaitOn;
    ULONGLONG WakeAt;                   /* asleep until the clock reaches it (0: not asleep) */
    int Suspended;                      /* kept from running until the test resumes it */
    int Granted;                        /* a synchronization event was set for it while it waited */
    char *Stack;
};

static KT mainThread;
static KT *threads[MAX_THREADS];
static int nThreads;
static KT *current;
static KT *workThread, *lastSystemThread;
static ULONGLONG now;                   /* 100 ns ticks */
static LIST_ENTRY dpcQueue, timerList, workQueue;
static KEVENT workEvent;
static long spinHeld;
int K_RejectLevelZeroMutex;
static long poolLive, mdlLive, mdlLocked, mdlMapped, workLive, ifaceLive;
static int initialized;
static PVOID pageablePage;

void K_RequireIrql(const char *call, KIRQL maximum)
{
    if (current && current->Irql > maximum)
        K_Violation("%s at IRQL %u in thread %s", call, current->Irql, current->Name);
}

PVOID K_NewPageablePage(void)
{
    if (pageablePage || current->Irql != PASSIVE_LEVEL) abort();
    pageablePage = mmap(NULL, PAGE_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (pageablePage == MAP_FAILED) abort();
    return pageablePage;
}

void K_FreePageablePage(void)
{
    if (!pageablePage || current->Irql != PASSIVE_LEVEL || munmap(pageablePage, PAGE_SIZE)) abort();
    pageablePage = NULL;
}

static void setIrql(KIRQL irql)
{
    if (pageablePage && (current->Irql >= DISPATCH_LEVEL) != (irql >= DISPATCH_LEVEL)) {
        int protection = irql >= DISPATCH_LEVEL ? PROT_NONE : PROT_READ | PROT_WRITE;
        if (mprotect(pageablePage, PAGE_SIZE, protection)) abort();
    }
    current->Irql = irql;
}

static void fault(int sig)
{
    const char *t = current ? current->Name : "?";
    (void)sig;
    printf("FAIL fault in thread %s at IRQL %u\n", t, current ? current->Irql : 0);
    fflush(stdout);
    _exit(1);
}

static void deadlock(const char *what)
{
    int i;
    printf("FAIL deadlock: %s: no thread can run and nothing is due\n", what);
    for (i = 0; i < nThreads; ++i)
        if (!threads[i]->Ended)
            printf("  thread %s %s\n", threads[i]->Name, threads[i]->WaitOn ? "waits on an event" : "can run");
    fflush(stdout);
    _exit(1);
}

KT *K_ThreadCurrent(void) { return current; }
KT *K_WorkThread(void) { return workThread; }
KT *K_LastSystemThread(void) { return lastSystemThread; }
int K_Ended(KT *t) { return t->Ended; }
const char *K_ThreadName(KT *t) { return t->Name; }
ULONGLONG K_Now(void) { return now; }
long K_SpinLocksHeld(void) { return spinHeld; }

static int runnable(KT *t)
{
    if (t->Ended || t->Suspended) return 0;
    if (t->WakeAt && now < t->WakeAt) return 0;
    if (!t->WaitOn) return 1;
    return t->WaitOn->State != 0 || t->Granted;
}

static KT *pickRunnable(void)
{
    int i, at = 0;
    for (i = 0; i < nThreads; ++i) if (threads[i] == current) at = i;
    for (i = 1; i <= nThreads; ++i) {
        KT *t = threads[(at + i) % nThreads];
        if (t != current && runnable(t)) return t;
    }
    return NULL;
}

static long budget;
#define STEP_BUDGET 2000000L

static void spend(void)
{
    if (++budget > STEP_BUDGET) {
        printf("FAIL livelock: %ld steps without the run ending\n", budget);
        fflush(stdout);
        _exit(1);
    }
}

static void switchTo(KT *t)
{
    KT *old = current;
    spend();
    current = t;
    swapcontext(&old->Context, &t->Context);
}

static void trampoline(void)
{
    KT *t = current;
    t->Routine(t->Argument);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static KT *makeThread(const char *name, void (*routine)(void *), void *argument)
{
    KT *t;
    if (nThreads >= MAX_THREADS) { K_Violation("too many test threads"); _exit(1); }
    t = calloc(1, sizeof(*t));
    t->Name = name;
    t->Routine = routine;
    t->Argument = argument;
    t->Stack = malloc(STACK_BYTES);
    getcontext(&t->Context);
    t->Context.uc_stack.ss_sp = t->Stack;
    t->Context.uc_stack.ss_size = STACK_BYTES;
    t->Context.uc_link = NULL;
    makecontext(&t->Context, trampoline, 0);
    threads[nThreads++] = t;
    return t;
}

KT *K_Spawn(const char *name, void (*routine)(void *), void *argument) { return makeThread(name, routine, argument); }

/* ------------------------------------------------------------- DPCs and timers */

static int runDpcs(void)
{
    int ran = 0;
    while (!IsListEmpty(&dpcQueue)) {
        PKDPC d = CONTAINING_RECORD(RemoveHeadList(&dpcQueue), KDPC, Link);
        KIRQL old = current->Irql;
        d->Queued = 0;
        setIrql(DISPATCH_LEVEL);
        if (K_BeforeDpc) K_BeforeDpc(d);
        d->DeferredRoutine(d, d->DeferredContext, NULL, NULL);
        setIrql(old);
        ++ran;
    }
    return ran;
}

static void fireDue(void)
{
    for (;;) {
        PLIST_ENTRY l;
        PKTIMER first = NULL;
        for (l = timerList.Flink; l != &timerList; l = l->Flink) {
            PKTIMER t = CONTAINING_RECORD(l, KTIMER, Link);
            if (!first || t->Due < first->Due) first = t;
        }
        if (!first || (ULONGLONG)first->Due > now) return;
        RemoveEntryList(&first->Link);
        first->Set = 0;
        first->Signaled = 1;
        if (first->Dpc) KeInsertQueueDpc(first->Dpc, NULL, NULL);
    }
}

/* Moves the clock to the earliest timer or sleeper wake-up: 1 if there was one. */
static int jumpToNextTimer(void)
{
    PLIST_ENTRY l;
    ULONGLONG next = 0;
    int found = 0, i;
    for (l = timerList.Flink; l != &timerList; l = l->Flink) {
        PKTIMER t = CONTAINING_RECORD(l, KTIMER, Link);
        if (!found || (ULONGLONG)t->Due < next) next = (ULONGLONG)t->Due;
        found = 1;
    }
    for (i = 0; i < nThreads; ++i)
        if (!threads[i]->Ended && threads[i]->WakeAt && threads[i]->WakeAt > now) {
            if (!found || threads[i]->WakeAt < next) next = threads[i]->WakeAt;
            found = 1;
        }
    if (!found) return 0;
    if (next > now) now = next;
    fireDue();
    return 1;
}

/* Something to run: another thread, a DPC, a timer. 0 when there is nothing. */
static int stepAny(void)
{
    KT *t = pickRunnable();
    spend();
    if (t) { switchTo(t); return 1; }
    if (runDpcs()) return 1;
    if (jumpToNextTimer()) return 1;
    return 0;
}

void K_Yield(void)
{
    KT *t = pickRunnable();
    if (t) switchTo(t);
}

int K_Settle(void)
{
    int steps = 0;
    for (;;) {
        KT *t = pickRunnable();
        if (t) { switchTo(t); ++steps; continue; }
        if (runDpcs()) { ++steps; continue; }
        return steps;
    }
}

void K_Advance(ULONG microseconds)
{
    now += (ULONGLONG)microseconds * 10;
    fireDue();
    K_Settle();
}

void K_AdvanceHold(ULONG microseconds)
{
    now += (ULONGLONG)microseconds * 10;
    fireDue();
}

void K_WaitFor(int (*condition)(void *), void *argument, const char *what)
{
    while (!condition(argument)) {
        if (!stepAny()) deadlock(what);
    }
}

static void preemptPoint(void)
{
    if (current->Irql != PASSIVE_LEVEL) return;
    if (K_PreemptThread && K_PreemptThread != current) return;
    ++K_PreemptSeen;
    if (K_PreemptAt && K_PreemptSeen == K_PreemptAt) {
        KT *t;
        if (K_PreemptSuspend) current->Suspended = 1;
        t = pickRunnable();
        if (t) {
            ++K_PreemptTaken;
            if (K_PreemptSuspend) K_Suspended = current;
            switchTo(t);
        } else {
            current->Suspended = 0;
        }
    }
}

void K_Resume(KT *t)
{
    t->Suspended = 0;
    if (K_Suspended == t) K_Suspended = NULL;
}

/* ------------------------------------------------------------- IRQL and spin locks */

KIRQL KeGetCurrentIrql(void) { return current->Irql; }
PKTHREAD KeGetCurrentThread(void) { return current; }
void KeRaiseIrql(KIRQL irql, PKIRQL old)
{
    if (irql < current->Irql) K_Violation("KeRaiseIrql to %u below %u", irql, current->Irql);
    *old = current->Irql;
    setIrql(irql);
}
void KeLowerIrql(KIRQL old)
{
    if (old > current->Irql) K_Violation("KeLowerIrql to %u above %u", old, current->Irql);
    setIrql(old);
}

void KeInitializeSpinLock(PKSPIN_LOCK lock) { lock->Magic = K_MAGIC_LOCK; lock->Owner = NULL; lock->Held = 0; }
void KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    if (lock->Magic != K_MAGIC_LOCK) K_Violation("a spin lock used before it was initialized or after it was freed");
    if (lock->Held) K_Violation("a spin lock taken by %s while %s holds it", current->Name, ((KT *)lock->Owner)->Name);
    *old = current->Irql;
    if (current->Irql < DISPATCH_LEVEL) setIrql(DISPATCH_LEVEL);
    lock->Held = 1;
    lock->Owner = current;
    ++spinHeld;
}
void KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    if (lock->Magic != K_MAGIC_LOCK) K_Violation("a spin lock let go after it was freed");
    if (!lock->Held || lock->Owner != current) K_Violation("a spin lock let go by a thread that does not hold it");
    lock->Held = 0;
    lock->Owner = NULL;
    --spinHeld;
    setIrql(old);
    preemptPoint();
}

/* ------------------------------------------------------------- events, waits */

void KeInitializeEvent(PKEVENT ev, EVENT_TYPE type, BOOLEAN state)
{
    ev->Magic = K_MAGIC_EVENT;
    ev->Type = type;
    ev->State = state ? 1 : 0;
}

LONG KeSetEvent(PKEVENT ev, LONG increment, BOOLEAN wait)
{
    LONG old;
    (void)increment;
    K_RequireIrql("KeSetEvent", wait ? APC_LEVEL : DISPATCH_LEVEL);
    if (ev->Magic != K_MAGIC_EVENT && ev->Magic != K_MAGIC_MUTEX) { K_Violation("an event set before it was initialized or after its memory was freed"); return 0; }
    preemptPoint();
    old = ev->State;
    if (ev->Type == SynchronizationEvent) {
        /* As NT does: a waiter blocked on it is released at once, and the event stays not signalled. */
        int i;
        for (i = 0; i < nThreads; ++i) {
            KT *t = threads[i];
            if (!t->Ended && t->WaitOn == ev && !t->Granted) { t->Granted = 1; return old; }
        }
    }
    ev->State = 1;
    return old;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PKEVENT ev = object;
    PKMUTEX mutex = ev->Magic == K_MAGIC_MUTEX ? object : NULL;
#ifdef WK_AVS_TEST
    extern VOID AvsObserveFileWait(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
    AvsObserveFileWait(object, reason, mode, alertable, timeout);
#else
    (void)reason; (void)mode; (void)alertable; (void)timeout;
#endif
    /* A zero timeout only polls, which DISPATCH_LEVEL allows. */
    K_RequireIrql("KeWaitForSingleObject", timeout && !timeout->QuadPart ? DISPATCH_LEVEL : APC_LEVEL);
    if (mutex && mutex->Owner == current) { ++mutex->Depth; return STATUS_SUCCESS; }
    if (mutex && K_RejectLevelZeroMutex && !mutex->Level)
        K_Violation("NT 3.1 mutex wait at level zero");
    if (ev->Magic != K_MAGIC_EVENT && !mutex) { K_Violation("a wait on an event not initialized or freed"); return STATUS_UNSUCCESSFUL; }
    if (timeout && !timeout->QuadPart && !ev->State && !current->Granted) return STATUS_TIMEOUT;
    while (!ev->State && !current->Granted) {
        current->WaitOn = ev;
        if (!stepAny()) { current->WaitOn = NULL; deadlock("a wait on an event"); }
        if (ev->Magic != K_MAGIC_EVENT && !mutex) { current->WaitOn = NULL; K_Violation("an event freed while waited on"); return STATUS_UNSUCCESSFUL; }
    }
    current->WaitOn = NULL;
    if (current->Granted) current->Granted = 0;
    else if (ev->Type == SynchronizationEvent) ev->State = 0;
    if (mutex) { mutex->Owner = current; mutex->Depth = 1; }
    return STATUS_SUCCESS;
}

NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    (void)mode; (void)alertable;
    if (current->Irql >= DISPATCH_LEVEL) K_Violation("a sleep at IRQL %u in thread %s", current->Irql, current->Name);
    current->WakeAt = now + (interval->QuadPart < 0 ? (ULONGLONG)(-interval->QuadPart) : 1);
    while (now < current->WakeAt) {
        if (!stepAny()) { current->WakeAt = 0; deadlock("a sleep"); }
    }
    current->WakeAt = 0;
    return STATUS_SUCCESS;
}

static int inFreed(const volatile void *p);
LONG InterlockedIncrement(volatile LONG *v)
{
    preemptPoint();
    if (inFreed(v)) K_Violation("an interlocked increment of freed memory");
    return ++*v;
}
LONG InterlockedDecrement(volatile LONG *v)
{
    preemptPoint();
    if (inFreed(v)) K_Violation("an interlocked decrement of freed memory");
    return --*v;
}
LONG InterlockedExchange(volatile LONG *v, LONG value)
{
    LONG old;
    preemptPoint();
    if (inFreed(v)) K_Violation("an interlocked exchange of freed memory");
    old = *v;
    *v = value;
    return old;
}

/* ------------------------------------------------------------- DPC objects, timers */

void KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    dpc->Magic = K_MAGIC_DPC;
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
    dpc->Queued = 0;
}
BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a1, PVOID a2)
{
    (void)a1; (void)a2;
    if (dpc->Magic != K_MAGIC_DPC) { K_Violation("a DPC queued before it was initialized or after its memory was freed"); return FALSE; }
    if (dpc->Queued) return FALSE;      /* 2 also: taken by another processor, not yet run */
    dpc->Queued = 1;
    InsertTailList(&dpcQueue, &dpc->Link);
    return TRUE;
}
int K_RemoveQueueDpcRaces;
BOOLEAN KeRemoveQueueDpc(PKDPC dpc)
{
    if (dpc->Magic != K_MAGIC_DPC) { K_Violation("a DPC removed before it was initialized or after its memory was freed"); return FALSE; }
    if (dpc->Queued != 1) return FALSE;
    /* NT 5: TRUE from the first, unlocked look while another processor takes
     * the DPC off the queue (Queued 2: a later look answers FALSE); it stays in
     * the list here and runs at the next pump. */
    if (K_RemoveQueueDpcRaces) { dpc->Queued = 2; return TRUE; }
    RemoveEntryList(&dpc->Link);
    dpc->Queued = 0;
    return TRUE;
}

void KeInitializeTimer(PKTIMER timer)
{
    memset(timer, 0, sizeof(*timer));
    timer->Magic = K_MAGIC_TIMER;
}
BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc)
{
    BOOLEAN was;
    if (timer->Magic != K_MAGIC_TIMER) { K_Violation("a timer set before it was initialized or after its memory was freed"); return FALSE; }
    if (dpc && dpc->Magic != K_MAGIC_DPC) K_Violation("a timer given a DPC not initialized or freed");
    was = timer->Set ? TRUE : FALSE;
    if (timer->Set) RemoveEntryList(&timer->Link);
    timer->Set = 1;
    timer->Signaled = 0;
    timer->Dpc = dpc;
    timer->Due = (LONGLONG)now + (due.QuadPart < 0 ? -due.QuadPart : due.QuadPart);
    InsertTailList(&timerList, &timer->Link);
    return was;
}
BOOLEAN KeCancelTimer(PKTIMER timer)
{
    if (timer->Magic != K_MAGIC_TIMER) { K_Violation("a timer cancelled after its memory was freed"); return FALSE; }
    if (!timer->Set) return FALSE;
    RemoveEntryList(&timer->Link);
    timer->Set = 0;
    return TRUE;
}
BOOLEAN KeReadStateTimer(PKTIMER timer)
{
    if (timer->Magic != K_MAGIC_TIMER) { K_Violation("a timer read after its memory was freed"); return FALSE; }
    return timer->Signaled ? TRUE : FALSE;
}

/* ------------------------------------------------------------- pool */

typedef struct { size_t Size; ULONG Magic, Tag; POOL_TYPE Type; ULONG Pad[3]; } __attribute__((aligned(16))) POOLHEAD;
#define POOL_LIVE 0x4c495645UL
#define POOL_DEAD 0x44454144UL

typedef struct { uintptr_t Lo, Hi; } RANGE;
static RANGE *freed;
static size_t nFreed, capFreed;
/* An address inside a block the pool has freed since the kernel was made. */
static int inFreed(const volatile void *p)
{
    size_t i;
    for (i = 0; i < nFreed; ++i)
        if ((uintptr_t)p >= freed[i].Lo && (uintptr_t)p < freed[i].Hi) return 1;
    return 0;
}

PVOID ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    POOLHEAD *h;
    K_RequireIrql("ExAllocatePoolWithTag", type == PagedPool ? APC_LEVEL : DISPATCH_LEVEL);
    if (K_FailAllocAt && --K_FailAllocAt == 0) return NULL;
    if (K_FailAllocBytes && bytes == K_FailAllocBytes) { K_FailAllocBytes = 0; return NULL; }
    h = malloc(sizeof(*h) + bytes);
    h->Size = bytes;
    h->Magic = POOL_LIVE;
    h->Tag = tag;
    h->Type = type;
    memset(h + 1, 0xCD, bytes);
    ++poolLive;
    return h + 1;
}
void ExFreePool(PVOID p)
{
    POOLHEAD *h;
    if (!p) { K_Violation("ExFreePool of NULL"); return; }
    h = (POOLHEAD *)p - 1;
    if (h->Magic != POOL_LIVE) { K_Violation("pool freed twice or not pool"); return; }
    K_RequireIrql("ExFreePool", K_PassiveTeardown ? PASSIVE_LEVEL :
                  (h->Type == PagedPool ? APC_LEVEL : DISPATCH_LEVEL));
    h->Magic = POOL_DEAD;
    {
        PLIST_ENTRY l, next;
        for (l = dpcQueue.Flink; l && l != &dpcQueue; l = next) {
            PKDPC d = CONTAINING_RECORD(l, KDPC, Link);
            next = l->Flink;
            if ((uintptr_t)d >= (uintptr_t)p && (uintptr_t)d < (uintptr_t)p + h->Size) {
                K_Violation("pool freed with a DPC still queued in it");
                RemoveEntryList(&d->Link);
                d->Queued = 0;
            }
        }
    }
    memset(p, 0xDD, h->Size);
    if (nFreed == capFreed) { capFreed = capFreed ? capFreed * 2 : 1024; freed = realloc(freed, capFreed * sizeof(*freed)); }
    freed[nFreed].Lo = (uintptr_t)p;
    freed[nFreed].Hi = (uintptr_t)p + h->Size;
    ++nFreed;
    --poolLive;
}
long K_PoolLive(void) { return poolLive; }
ULONG K_PoolTag(PVOID p) { return ((POOLHEAD *)p - 1)->Tag; }
void K_PoolDump(void) { printf("pool live: %ld blocks\n", poolLive); }

void DbgPrint(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(K_DbgLast, sizeof(K_DbgLast), format, args);
    va_end(args);
    ++K_DbgPrints;
}

/* ------------------------------------------------------------- strings, interfaces */

void RtlInitUnicodeString(PUNICODE_STRING dest, PCWSTR source)
{
    USHORT n = 0;
    while (source[n]) ++n;
    dest->Buffer = (PWSTR)source;
    dest->Length = (USHORT)(n * sizeof(WCHAR));
    dest->MaximumLength = (USHORT)(dest->Length + sizeof(WCHAR));
}
BOOLEAN RtlEqualUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, BOOLEAN ci)
{
    USHORT i;
    if (a->Length != b->Length) return FALSE;
    for (i = 0; i < a->Length / sizeof(WCHAR); ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (ci) { if (x >= 'a' && x <= 'z') x = (WCHAR)(x - 32); if (y >= 'a' && y <= 'z') y = (WCHAR)(y - 32); }
        if (x != y) return FALSE;
    }
    return TRUE;
}
void RtlFreeUnicodeString(PUNICODE_STRING s)
{
    if (s->Buffer) { ExFreePool(s->Buffer); --ifaceLive; }
    s->Buffer = NULL;
    s->Length = s->MaximumLength = 0;
}

#define MAX_IFACE 32
static struct { UNICODE_STRING Link; GUID Category; PDEVICE_OBJECT Pdo; int On; } ifaces[MAX_IFACE];
static int nIfaces, registerCalls;
long K_InterfacesLive(void) { return ifaceLive; }
long K_InterfacesOn(void)
{
    long n = 0;
    int i;
    for (i = 0; i < nIfaces; ++i) if (ifaces[i].Link.Buffer && ifaces[i].On) ++n;
    return n;
}

NTSTATUS IoRegisterDeviceInterface(PDEVICE_OBJECT pdo, const GUID *category, PUNICODE_STRING reference, PUNICODE_STRING link)
{
    PWSTR b;
    (void)reference;
    ++registerCalls;
    if (K_FailRegisterInterfaceAt && registerCalls == K_FailRegisterInterfaceAt) return STATUS_UNSUCCESSFUL;
    b = ExAllocatePoolWithTag(PagedPool, 8 * sizeof(WCHAR), 0x4c4b4e49);
    if (!b) return STATUS_INSUFFICIENT_RESOURCES;
    b[0] = L'\\'; b[1] = L'k'; b[2] = (WCHAR)(L'0' + registerCalls / 10 % 10);
    b[3] = (WCHAR)(L'0' + registerCalls % 10); b[4] = 0;
    link->Buffer = b;
    link->Length = 4 * sizeof(WCHAR);
    link->MaximumLength = 8 * sizeof(WCHAR);
    ++ifaceLive;
    if (nIfaces < MAX_IFACE) {
        ifaces[nIfaces].Link = *link;
        ifaces[nIfaces].Category = *category;
        ifaces[nIfaces].Pdo = pdo;
        ifaces[nIfaces].On = 0;
        ++nIfaces;
    }
    return STATUS_SUCCESS;
}
NTSTATUS IoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    int i;
    if (!enable && K_FailDisableInterfaceAt && !--K_FailDisableInterfaceAt) return STATUS_UNSUCCESSFUL;
    for (i = 0; i < nIfaces; ++i)
        if (((POOLHEAD *)ifaces[i].Link.Buffer - 1)->Magic == POOL_LIVE &&
            RtlEqualUnicodeString(&ifaces[i].Link, link, FALSE)) {
            ifaces[i].On = enable ? 1 : 0;
            return STATUS_SUCCESS;
        }
    K_Violation("an interface state set on a link not registered");
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS IoGetDeviceInterfaces(const GUID *category, PDEVICE_OBJECT pdo, ULONG flags, PWSTR *links)
{
    int i;
    PWSTR next;
    ULONG bytes = sizeof(WCHAR);
    if (flags) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < nIfaces; ++i)
        if (ifaces[i].On && ifaces[i].Pdo == pdo &&
            !memcmp(&ifaces[i].Category, category, sizeof(*category)))
            bytes += ifaces[i].Link.Length + sizeof(WCHAR);
    next = *links = ExAllocatePoolWithTag(PagedPool, bytes, 0x4c464e49UL);
    if (!next) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < nIfaces; ++i)
        if (ifaces[i].On && ifaces[i].Pdo == pdo &&
            !memcmp(&ifaces[i].Category, category, sizeof(*category))) {
            memcpy(next, ifaces[i].Link.Buffer, ifaces[i].Link.Length + sizeof(WCHAR));
            next += ifaces[i].Link.Length / sizeof(WCHAR) + 1;
        }
    *next = 0;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------- MDLs */

long K_MdlLive(void) { return mdlLive; }
long K_MdlLocked(void) { return mdlLocked; }
long K_MdlMapped(void) { return mdlMapped; }
static int lockCalls, mapCalls;

PMDL IoAllocateMdl(PVOID va, ULONG length, BOOLEAN secondary, BOOLEAN chargeQuota, PIRP irp)
{
    PMDL m = calloc(1, sizeof(*m));
    (void)secondary; (void)chargeQuota; (void)irp;
    m->Magic = 0x4d444c31UL;
    m->StartVa = (PVOID)((ULONG_PTR)va & ~(ULONG_PTR)(PAGE_SIZE - 1));
    m->ByteOffset = (ULONG)((ULONG_PTR)va & (PAGE_SIZE - 1));
    m->ByteCount = length;
    m->Size = (CSHORT)sizeof(*m);
    ++mdlLive;
    return m;
}
void IoFreeMdl(PMDL mdl)
{
    K_RequireIrql("IoFreeMdl", K_PassiveTeardown ? PASSIVE_LEVEL : DISPATCH_LEVEL);
    if (mdl->Magic != 0x4d444c31UL) { K_Violation("an MDL freed twice"); return; }
    if (mdl->MdlFlags & MDL_PAGES_LOCKED) K_Violation("an MDL freed with its pages locked");
    if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) K_Violation("an MDL freed while mapped");
    mdl->Magic = 0xDDDDDDDDUL;
    --mdlLive;
}
void MmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    if (mode == UserMode && operation != IoReadAccess &&
        (PUCHAR)mdl->StartVa + mdl->ByteOffset == K_ReadOnlyBuffer) return;
    ++lockCalls;
    if (K_FailLockAt && lockCalls == K_FailLockAt) return;      /* as WINWDM.386's: returns with the MDL not locked */
    mdl->MdlFlags = (CSHORT)(mdl->MdlFlags | MDL_PAGES_LOCKED);
    ++mdlLocked;
}
void MmUnlockPages(PMDL mdl)
{
    K_RequireIrql("MmUnlockPages", K_PassiveTeardown ? PASSIVE_LEVEL : DISPATCH_LEVEL);
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED)) { K_Violation("MmUnlockPages of an MDL not locked"); return; }
    mdl->MdlFlags = (CSHORT)(mdl->MdlFlags & ~MDL_PAGES_LOCKED);
    --mdlLocked;
}
static PVOID mapMdl(PMDL mdl, PVOID base, int injectFailure)
{
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED)) { K_Violation("mapping an MDL not locked"); return NULL; }
    if (injectFailure && K_FailMapAt && ++mapCalls == K_FailMapAt) {
        K_FailedMapAddress = base;
        return NULL;
    }
    mdl->KMapped = base;
    mdl->MappedSystemVa = base;
    mdl->MdlFlags = (CSHORT)(mdl->MdlFlags | MDL_MAPPED_TO_SYSTEM_VA);
    if (mdl->MdlFlags & MDL_PARTIAL) mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
    ++mdlMapped;
    return base;
}

PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    (void)mode;
    ++K_LegacyMapCalls;
    return mapMdl(mdl, K_MapAtPageStart ? mdl->StartVa : (PUCHAR)mdl->StartVa + mdl->ByteOffset, 0);
}

PVOID MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode, MEMORY_CACHING_TYPE cache,
                                  PVOID address, ULONG bugCheck, ULONG priority)
{
    if (mode != KernelMode || cache != MmCached || address || bugCheck || priority != NormalPagePriority)
        K_Violation("unexpected MmMapLockedPagesSpecifyCache arguments");
    return mapMdl(mdl, (PUCHAR)mdl->StartVa + mdl->ByteOffset, 1);
}
void MmUnmapLockedPages(PVOID base, PMDL mdl)
{
    K_RequireIrql("MmUnmapLockedPages", K_PassiveTeardown ? PASSIVE_LEVEL : DISPATCH_LEVEL);
    if (!(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)) { K_Violation("MmUnmapLockedPages of an MDL not mapped"); return; }
    if (base != mdl->KMapped) K_Violation("MmUnmapLockedPages given an address the kernel did not return");
    if (mdl->MappedSystemVa != mdl->KMapped) K_Violation("an MDL unmapped with MappedSystemVa not as the kernel left it");
    mdl->MdlFlags = (CSHORT)(mdl->MdlFlags & ~(MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED));
    --mdlMapped;
}

/* ------------------------------------------------------------- drivers, devices, IRPs */

typedef struct EXTNODE { struct EXTNODE *Next; PVOID Key; ULONG Size; double Data[1]; } EXTNODE;

PDRIVER_OBJECT K_NewDriver(void)
{
    PDRIVER_OBJECT d = calloc(1, sizeof(*d));
    d->DriverExtension = &d->ExtensionStorage;
    d->ExtensionStorage.DriverObject = d;
    return d;
}
void K_DestroyDriver(PDRIVER_OBJECT driver)
{
    EXTNODE *n = driver->Exts;
    while (n) {
        EXTNODE *next = n->Next;
        ExFreePool(n);
        n = next;
    }
    free(driver);
}
NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT driver, PVOID key, ULONG size, PVOID *extension)
{
    EXTNODE *n;
    for (n = driver->Exts; n; n = n->Next) if (n->Key == key) return STATUS_OBJECT_NAME_COLLISION;
    if (K_FailExtensionAlloc) return STATUS_INSUFFICIENT_RESOURCES;
    n = ExAllocatePoolWithTag(NonPagedPool, sizeof(*n) + size, 0x45445844UL);
    if (!n) return STATUS_INSUFFICIENT_RESOURCES;
    n->Key = key;
    n->Size = size;
    n->Next = driver->Exts;
    driver->Exts = n;
    *extension = n->Data;
    return STATUS_SUCCESS;
}
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT driver, PVOID key)
{
    EXTNODE *n;
    for (n = driver->Exts; n; n = n->Next) if (n->Key == key) return n->Data;
    return NULL;
}

static PDEVICE_OBJECT allDevices;
static int createCalls;

NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extSize, PUNICODE_STRING name, ULONG type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    PDEVICE_OBJECT d = NULL;
    (void)name; (void)exclusive;
    ++createCalls;
    if (K_FailCreateDeviceAt && createCalls == K_FailCreateDeviceAt) return STATUS_INSUFFICIENT_RESOURCES;
    d = calloc(1, sizeof(*d));
    d->Magic = 0x44455631UL;
    d->Size = (USHORT)(sizeof(*d) + extSize);
    d->Characteristics = characteristics;
    d->DriverObject = driver;
    d->StackSize = K_IRP_STACK - 1;
    d->DeviceExtension = calloc(1, extSize ? extSize : 1);
    d->DeviceType = type;
    d->Flags = DO_DEVICE_INITIALIZING;
    d->NextAll = allDevices;
    allDevices = d;
    *device = d;
    return STATUS_SUCCESS;
}
PDEVICE_OBJECT K_NewPdo(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT d = NULL;
    IoCreateDevice(driver, 8, NULL, 0, 0, FALSE, &d);
    d->Flags &= ~DO_DEVICE_INITIALIZING;
    return d;
}
void IoDeleteDevice(PDEVICE_OBJECT device)
{
    if (device->Deleted) { K_Violation("a device object deleted twice"); return; }
    if (device->AttachedTo) K_Violation("a device object deleted while still attached");
    device->Deleted = 1;                /* kept: a file object may still name it */
}
void K_FreeDevices(void)
{
    while (allDevices) {
        PDEVICE_OBJECT n = allDevices->NextAll;
        free(allDevices->DeviceExtension);
        free(allDevices);
        allDevices = n;
    }
    createCalls = 0;
}
PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    if (K_FailAttach) return NULL;
    while (target->AttachedDevice) target = target->AttachedDevice;
    target->AttachedDevice = source;
    source->AttachedTo = target;
    return target;
}
void IoDetachDevice(PDEVICE_OBJECT target)
{
    if (target->AttachedDevice) target->AttachedDevice->AttachedTo = NULL;
    target->AttachedDevice = NULL;
}

PIRP K_NewIrp(void)
{
    static int ids;
    PIRP irp = calloc(1, sizeof(*irp));
    irp->Magic = 0x49525031UL;
    irp->CurrentLocation = K_IRP_STACK;
    irp->StackCount = K_IRP_STACK - 1;
    irp->Tail.Overlay.CurrentStackLocation = &irp->Stack[0];
    irp->Id = ++ids;
    return irp;
}
void K_FreeIrp(PIRP irp) { free(irp); }

NTSTATUS IofCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION loc;
    PDRIVER_DISPATCH f;
    if (current->Irql > DISPATCH_LEVEL) K_Violation("IoCallDriver above DISPATCH_LEVEL");
    --irp->CurrentLocation;
    loc = ++irp->Tail.Overlay.CurrentStackLocation;
    if (loc >= irp->Stack + K_IRP_STACK) { K_Violation("an IRP sent deeper than its stack"); return STATUS_UNSUCCESSFUL; }
    /* A location the caller marked pending and then skipped: the pending mark goes to the driver below. */
    if (loc->Control & 1) K_Violation("IRP %d passed down in a stack location already marked pending", irp->Id);
    loc->DeviceObject = device;
    f = device->DriverObject->MajorFunction[loc->MajorFunction];
    if (!f) {
        irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
        IofCompleteRequest(irp, 0);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    return f(device, irp);
}
NTSTATUS K_Send(PDEVICE_OBJECT device, PIRP irp) { return IofCallDriver(device, irp); }

void IofCompleteRequest(PIRP irp, CCHAR boost)
{
    (void)boost;
    for (;;) {
        PIO_STACK_LOCATION loc = irp->Tail.Overlay.CurrentStackLocation;
        PIO_COMPLETION_ROUTINE r = loc->CompletionRoutine;
        PVOID ctx = loc->Context;
        if (loc == &irp->Stack[0]) {
#ifdef WK_AVS_TEST
            if (irp->BuiltRequest) {
                extern VOID AvsCompleteBuiltRequest(PIRP);
                AvsCompleteBuiltRequest(irp);
                return;
            }
#endif
            /* The originator's own location: the walk is over. */
            if (irp->CancelRoutine) K_Violation("IRP %d completed with its cancel routine still set", irp->Id);
            ++irp->Completed;
            irp->CompletedBy = current;
            irp->MdlAtCompletion = irp->MdlAddress;
            if (irp->UserIosb) *irp->UserIosb = irp->IoStatus;
            if (irp->UserEvent) KeSetEvent(irp->UserEvent, 0, FALSE);
            if (K_OnTopComplete) K_OnTopComplete(irp);
            irp->Tail.Overlay.DriverContext[0] = (PVOID)(ULONG_PTR)0xDEADDEAD00000000ULL;
            return;
        }
        ++irp->CurrentLocation;
        loc->CompletionRoutine = NULL;
        irp->Tail.Overlay.CurrentStackLocation = loc - 1;
        if (r) {
            /* The routine of this location is the caller's: given the caller's device object (NULL for the originator). */
            NTSTATUS st = r(irp->Tail.Overlay.CurrentStackLocation->DeviceObject, irp, ctx);
            if (st == STATUS_MORE_PROCESSING_REQUIRED) return;
        }
    }
}

PDRIVER_CANCEL IoSetCancelRoutine(PIRP irp, PDRIVER_CANCEL routine)
{
    PDRIVER_CANCEL old;
    if (irp->Completed) K_Violation("the cancel routine of IRP %d set after its completion", irp->Id);
    preemptPoint();
    old = irp->CancelRoutine;
    irp->CancelRoutine = routine;
    return old;
}
static int cancelLockHeld;
void IoAcquireCancelSpinLock(PKIRQL old)
{
    if (cancelLockHeld) K_Violation("the cancel lock acquired twice");
    cancelLockHeld = 1;
    KeRaiseIrql(DISPATCH_LEVEL, old);
}
void IoReleaseCancelSpinLock(KIRQL irql)
{
    if (!cancelLockHeld) K_Violation("the cancel lock let go though it was not held");
    cancelLockHeld = 0;
    setIrql(irql);
}
void K_CancelIrp(PIRP irp)
{
    PDRIVER_CANCEL routine;
    KIRQL old = current->Irql;
    irp->Cancel = TRUE;
    setIrql(DISPATCH_LEVEL);
    irp->CancelIrql = old;
    routine = irp->CancelRoutine;
    irp->CancelRoutine = NULL;
    if (routine) {
        cancelLockHeld = 1;
        routine(NULL, irp);
        if (cancelLockHeld) {
            K_Violation("a cancel routine returned without letting go of the cancel lock");
            cancelLockHeld = 0;
            setIrql(old);
        }
    } else {
        setIrql(old);
    }
}

int K_PoStartNext, K_PoSetState;
KT *K_PoSetStateBy;
long K_Seq, K_PoSetStateSeq;
void PoStartNextPowerIrp(PIRP irp)
{
    if (irp->Completed) K_Violation("PoStartNextPowerIrp for IRP %d after its completion", irp->Id);
    ++K_PoStartNext;
}
void PoSetPowerState(PDEVICE_OBJECT device, POWER_STATE_TYPE type, POWER_STATE state)
{
    (void)device; (void)type; (void)state;
    ++K_PoSetState;
    K_PoSetStateBy = current;
    K_PoSetStateSeq = ++K_Seq;
}

/* ------------------------------------------------------------- work items */

struct _IO_WORKITEM {
    ULONG Magic;
    PDEVICE_OBJECT Device;
    PIO_WORKITEM_ROUTINE Routine;
    PVOID Context;
    int Queued, Running;
    LIST_ENTRY Link;
};
#define WORK_LIVE 0x57495445UL
static int workAllocs;
long K_WorkItemsLive(void) { return workLive; }

PIO_WORKITEM IoAllocateWorkItem(PDEVICE_OBJECT device)
{
    PIO_WORKITEM w;
    ++workAllocs;
    if (K_FailWorkItemAt && workAllocs == K_FailWorkItemAt) return NULL;
    w = calloc(1, sizeof(*w));
    w->Magic = WORK_LIVE;
    w->Device = device;
    ++workLive;
    return w;
}
void IoFreeWorkItem(PIO_WORKITEM item)
{
    if (item->Magic != WORK_LIVE) { K_Violation("a work item freed twice"); return; }
    if (item->Queued) K_Violation("a work item freed while queued");
    item->Magic = 0xDDDDDDDDUL;
    --workLive;
}
void IoQueueWorkItem(PIO_WORKITEM item, PIO_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    (void)type;
    if (item->Magic != WORK_LIVE) { K_Violation("a work item queued after it was freed"); return; }
    if (item->Queued) { K_Violation("a work item queued while queued"); return; }
    item->Routine = routine;
    item->Context = context;
    item->Queued = 1;
    InsertTailList(&workQueue, &item->Link);
    KeSetEvent(&workEvent, 0, FALSE);
}
static void workBody(void *arg)
{
    (void)arg;
    for (;;) {
        KeWaitForSingleObject(&workEvent, Executive, KernelMode, FALSE, NULL);
        while (!IsListEmpty(&workQueue)) {
            PIO_WORKITEM w = CONTAINING_RECORD(RemoveHeadList(&workQueue), struct _IO_WORKITEM, Link);
            w->Queued = 0;
            w->Running = 1;
            w->Routine(w->Device, w->Context);
            if (w->Magic == WORK_LIVE) w->Running = 0;
        }
    }
}

/* ------------------------------------------------------------- system threads */

NTSTATUS PsCreateSystemThread(PHANDLE handle, ACCESS_MASK access, PVOID attributes, HANDLE process, PVOID clientId, PKSTART_ROUTINE routine, PVOID context)
{
    KT *t;
    (void)access; (void)attributes; (void)process; (void)clientId;
    if (K_FailThread == 1) return STATUS_INSUFFICIENT_RESOURCES;
    t = makeThread("system", routine, context);
    lastSystemThread = t;
    if (K_FailThread == 2) return STATUS_INSUFFICIENT_RESOURCES;
    *handle = t;
    return STATUS_SUCCESS;
}
NTSTATUS PsTerminateSystemThread(NTSTATUS status)
{
    (void)status;
    current->Ended = 1;
    for (;;) {
        if (!stepAny()) deadlock("after a thread ended");
    }
}
NTSTATUS ZwClose(HANDLE handle) { (void)handle; return STATUS_SUCCESS; }

/* ------------------------------------------------------------- the test kernel's own */

void K_Init(void)
{
    struct sigaction sa;
    if (!initialized) {
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = fault;
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
        sigaction(SIGFPE, &sa, NULL);
        sigaction(SIGABRT, &sa, NULL);
        initialized = 1;
    }
    memset(&mainThread, 0, sizeof(mainThread));
    budget = 0;
    mainThread.Name = "test";
    nThreads = 0;
    threads[nThreads++] = &mainThread;
    current = &mainThread;
    now = 0;
    InitializeListHead(&dpcQueue);
    InitializeListHead(&timerList);
    InitializeListHead(&workQueue);
    KeInitializeEvent(&workEvent, SynchronizationEvent, FALSE);
    cancelLockHeld = 0;
    K_PassiveTeardown = 0;
    nFreed = 0;
    spinHeld = 0; poolLive = mdlLive = mdlLocked = mdlMapped = workLive = ifaceLive = 0;
    nIfaces = 0; registerCalls = 0; lockCalls = 0; workAllocs = 0;
    K_FailAllocAt = K_FailCreateDeviceAt = K_FailAttach = K_FailWorkItemAt = K_FailLockAt = K_FailRegisterInterfaceAt = 0;
    K_FailDisableInterfaceAt = 0;
    K_ReadOnlyBuffer = K_FailedMapAddress = NULL;
    K_ExpectedViolations = 0;
    K_FailThread = K_MapAtPageStart = K_LegacyMapCalls = K_FailMapAt = mapCalls = K_FailExtensionAlloc = 0;
    K_FailAllocBytes = 0;
    K_PreemptAt = 0; K_PreemptSeen = 0; K_PreemptTaken = 0; K_PreemptSuspend = 0; K_Suspended = NULL; K_PreemptThread = NULL;
    K_PoStartNext = 0; K_PoSetState = 0; K_PoSetStateBy = NULL; K_Seq = 0; K_PoSetStateSeq = 0;
    K_DbgPrints = 0; K_DbgLast[0] = 0;
    K_OnTopComplete = NULL;
    K_BeforeDpc = NULL;
    K_RemoveQueueDpcRaces = 0;
    lastSystemThread = NULL;
    workThread = makeThread("work", workBody, NULL);
}

void K_Shutdown(void)
{
    int i;
    for (i = 1; i < nThreads; ++i) { free(threads[i]->Stack); free(threads[i]); }
    nThreads = 0;
    current = NULL;
}
