/* The test kernel of WKNDIS.SYS's host test: see wkndis_kern.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include "wkndis_kern.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* ------------------------------------------------------------ processors */

enum { T_FREE, T_RUN, T_SPIN, T_SLEEP, T_EVENT, T_DPCIDLE, T_DONE };
static const char *const stateName[] = { "free", "running", "spinning", "sleeping", "waiting", "idle", "done" };
#define MAXT 16
#define LIMIT_100NS (60ULL * 10000000ULL)    /* a virtual minute: past it, a hang */

typedef struct {
    pthread_t Thread;
    pthread_cond_t Turn;
    int State;
    const char *Name;
    void (*Fn)(void *);
    void *Arg;
    int Daemon;
    int Irql;
    int Locks;
    int InterruptsDisabled;
    PKSPIN_LOCK InterruptLock;
    void (*Interrupt)(void *);
    void *InterruptArg;
    int InterruptPending;
    PKSPIN_LOCK Spin;
    PKEVENT Event;
    ULONGLONG Wake;
} SIM_THREAD;

static pthread_mutex_t big = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t controller = PTHREAD_COND_INITIALIZER;
static SIM_THREAD thr[MAXT];
static int nthr, cur = -1, finished;
static __thread int me = -1;
static ULONGLONG now;
static int failMap;                          /* a mapping fails where its MDL allows it */
static int mapFlags;                         /* the MDL flags MmMapLockedPages was called with */
static KSYSTEM_TIME tickCount;               /* now in ticks of 100000 units */
static unsigned long long rng;
static unsigned preemptPercent, dpcCount;
static PKTIMER timers;
static PKDPC dpcHead, dpcTail;

static unsigned rnd(unsigned n)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return n ? (unsigned)(rng % n) : 0;
}

static void dumpThreads(void)
{
    int i;
    for (i = 0; i < nthr; ++i)
        fprintf(stderr, "  processor %d %s: %s, IRQL %d, %d locks\n", i, thr[i].Name, stateName[thr[i].State], thr[i].Irql, thr[i].Locks);
}

void kern_fail(const char *format, ...)
{
    va_list ap;
    fprintf(stderr, "FAIL (processor %d %s, time %llu ms): ", me, me >= 0 ? thr[me].Name : "-", (unsigned long long)(now / 10000));
    va_start(ap, format);
    vfprintf(stderr, format, ap);
    va_end(ap);
    fputc('\n', stderr);
    dumpThreads();
    fflush(stderr);
    _exit(1);
}

static int runnable(int i)
{
    switch (thr[i].State) {
    case T_RUN: return 1;
    case T_SPIN: return *thr[i].Spin == 0;
    case T_EVENT: return thr[i].Event->Signaled || (thr[i].Wake && thr[i].Wake <= now);
    case T_SLEEP: return thr[i].Wake <= now;
    case T_DPCIDLE: return dpcHead != NULL;
    default: return 0;
    }
}

static void insertDpc(PKDPC dpc, PVOID a1, PVOID a2);

static void fireTimers(void)
{
    PKTIMER *p = &timers;
    while (*p) {
        PKTIMER t = *p;
        if (t->Due <= now) {
            *p = t->Next;
            t->Set = 0;
            t->Signaled = 1;
            t->Next = NULL;
            if (t->Dpc) insertDpc(t->Dpc, NULL, NULL);
        } else {
            p = &t->Next;
        }
    }
}

/* The next processor to run: one of the runnable ones, the clock moved on
 * when none is; -1 when every spawned processor has returned. */
static int pick(int preferOther)
{
    for (;;) {
        int list[MAXT], n = 0, i, others = 0;
        ULONGLONG next = ~0ULL;
        for (i = 0; i < nthr; ++i) if (runnable(i)) { list[n++] = i; if (i != me) ++others; }
        if (n) {
            if (preferOther && others) {
                int k = (int)rnd((unsigned)others);
                for (i = 0; i < n; ++i) if (list[i] != me && k-- == 0) return list[i];
            }
            for (i = 0; i < n; ++i) if (list[i] == me) return me;
            return list[rnd((unsigned)n)];
        }
        for (i = 0; i < nthr; ++i) if (!thr[i].Daemon && thr[i].State != T_DONE) break;
        if (i == nthr) return -1;
        for (i = 0; i < nthr; ++i) if ((thr[i].State == T_SLEEP || (thr[i].State == T_EVENT && thr[i].Wake)) && thr[i].Wake < next) next = thr[i].Wake;
        { PKTIMER t; for (t = timers; t; t = t->Next) if (t->Due < next) next = t->Due; }
        if (next == ~0ULL) kern_fail("deadlock: no processor can run and nothing is due");
        if (next > LIMIT_100NS) kern_fail("hang: nothing but waits past a virtual minute");
        now = next;
        tickCount.LowPart = (ULONG)(now / 100000);
        fireTimers();
    }
}

static void switchTo(int next)
{
    int self = me;
    if (next == self) return;
    cur = next;
    if (next < 0) { finished = 1; pthread_cond_signal(&controller); }
    else pthread_cond_signal(&thr[next].Turn);
    while (cur != self) pthread_cond_wait(&thr[self].Turn, &big);
}

/* This processor cannot go on: someone else runs until it can. */
static void block(void)
{
    int next = pick(1);
    if (next < 0) {                      /* every spawned processor has returned: the scenario is over */
        if (!thr[me].Daemon) kern_fail("deadlock: processor blocked with nothing left to run");
        cur = -1;
        finished = 1;
        pthread_cond_signal(&controller);
        for (;;) pthread_cond_wait(&thr[me].Turn, &big);
    }
    switchTo(next);
    thr[me].State = T_RUN;
}

static void deliverInterrupt(void)
{
    SIM_THREAD *t = &thr[me];
    if (t->InterruptPending && !t->InterruptsDisabled) {
        int old = t->Irql;
        void (*fn)(void *) = t->Interrupt;
        t->InterruptPending = 0;
        t->Interrupt = NULL;
        t->Irql = 10;
        fn(t->InterruptArg);
        KCHECK(t->Irql == 10);
        t->Irql = old;
    }
}

void kern_interrupt_on_lock(PKSPIN_LOCK lock, void (*fn)(void *), void *arg)
{
    KCHECK(!thr[me].Interrupt && !thr[me].InterruptPending);
    thr[me].InterruptLock = lock;
    thr[me].Interrupt = fn;
    thr[me].InterruptArg = arg;
}
int kern_interrupts_enabled(void) { return !thr[me].InterruptsDisabled; }
ULONG WknTestSaveFlags(VOID)
{
    ULONG flags = thr[me].InterruptsDisabled ? 0 : 0x200;
    thr[me].InterruptsDisabled = 1;
    return flags;
}
VOID WknTestRestoreFlags(ULONG flags)
{
    thr[me].InterruptsDisabled = !(flags & 0x200);
    deliverInterrupt();
}

void kern_point(void)
{
    if (me < 0) return;
    if (now > LIMIT_100NS) kern_fail("hang: past a virtual minute");
    if (rnd(100) < preemptPercent) {
        int next = pick(1);
        if (next >= 0 && next != me) switchTo(next);
    }
}

static void *entry(void *p)
{
    int self = (int)(ULONG_PTR)p;
    pthread_mutex_lock(&big);
    me = self;
    while (cur != self) pthread_cond_wait(&thr[self].Turn, &big);
    thr[self].Fn(thr[self].Arg);
    KCHECK(!thr[self].InterruptsDisabled && !thr[self].Interrupt && !thr[self].InterruptPending);
    if (thr[self].Locks || thr[self].Irql) kern_fail("returned at IRQL %d holding %d locks", thr[self].Irql, thr[self].Locks);
    thr[self].State = T_DONE;
    {
        int next = pick(0);
        cur = next;
        if (next < 0) { finished = 1; pthread_cond_signal(&controller); }
        else pthread_cond_signal(&thr[next].Turn);
    }
    pthread_mutex_unlock(&big);
    return NULL;
}

static void dpcProcessor(void *arg)
{
    (void)arg;
    for (;;) {
        PKDPC d;
        while (!dpcHead) { thr[me].State = T_DPCIDLE; block(); }
        d = dpcHead;
        dpcHead = d->Next;
        if (!dpcHead) dpcTail = NULL;
        d->Next = NULL;
        d->Inserted = 0;
        thr[me].Irql = DISPATCH_LEVEL;
        d->DeferredRoutine(d, d->DeferredContext, d->SystemArgument1, d->SystemArgument2);
        if (thr[me].Irql != DISPATCH_LEVEL || thr[me].Locks) kern_fail("a DPC returned at IRQL %d holding %d locks", thr[me].Irql, thr[me].Locks);
        thr[me].Irql = PASSIVE_LEVEL;
        kern_point();
    }
}

static int spawn(void (*fn)(void *), void *arg, const char *name, int daemon)
{
    int i = nthr++;
    if (i >= MAXT) kern_fail("too many processors");
    thr[i].State = T_RUN;
    thr[i].Fn = fn;
    thr[i].Arg = arg;
    thr[i].Name = name;
    thr[i].Daemon = daemon;
    pthread_cond_init(&thr[i].Turn, NULL);
    if (pthread_create(&thr[i].Thread, NULL, entry, (void *)(ULONG_PTR)i)) kern_fail("pthread_create");
    return i;
}

/* KeNumberProcessors through its import slot, as an i386 image reads it:
 * the processors DPCs run on. */
static CCHAR processors = 1;
const CCHAR * const kernNumberProcessorsSlot __asm__("__imp__KeNumberProcessors") = &processors;

void kern_start(unsigned seed, unsigned preempt, unsigned dpcProcessors)
{
    rng = 0x9E3779B97F4A7C15ULL ^ ((unsigned long long)seed * 0x100000001B3ULL);
    if (!rng) rng = 1;
    preemptPercent = preempt;
    dpcCount = dpcProcessors ? dpcProcessors : 1;
    processors = (CCHAR)dpcCount;
}

int kern_spawn(void (*fn)(void *), void *arg, const char *name)
{
    int i;
    if (me >= 0) {
        i = spawn(fn, arg, name, 0);
        return i;
    }
    pthread_mutex_lock(&big);
    i = spawn(fn, arg, name, 0);
    pthread_mutex_unlock(&big);
    return i;
}

void kern_run(void)
{
    unsigned i;
    pthread_mutex_lock(&big);
    for (i = 0; i < dpcCount; ++i) spawn(dpcProcessor, NULL, "dpc", 1);
    cur = 0;
    pthread_cond_signal(&thr[0].Turn);
    while (!finished) pthread_cond_wait(&controller, &big);
    pthread_mutex_unlock(&big);
}

void kern_sleep(unsigned ms)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)ms * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &d);
}

/* The test's own wait at any IRQL (a fake miniport holding its handler):
 * the processor runs nothing else meanwhile, as a stall at DISPATCH_LEVEL,
 * and the virtual clock moves. */
void kern_stall(unsigned ms)
{
    thr[me].Wake = now + (ULONGLONG)ms * 10000;
    thr[me].State = T_SLEEP;
    block();
}

void kern_quiesce(void)
{
    for (;;) {
        int i, busy = dpcHead != NULL;
        for (i = 0; i < nthr; ++i) if (thr[i].Daemon && thr[i].State != T_DPCIDLE) busy = 1;
        if (!busy) return;
        kern_sleep(1);
    }
}

int kern_done(int thread) { return thr[thread].State == T_DONE; }
int kern_map_flags(void) { return mapFlags; }
void kern_fail_mapping(int on) { failMap = on; }
ULONGLONG kern_now(void) { return now; }
int kern_irql(void) { return thr[me].Irql; }
KIRQL KeGetCurrentIrql(VOID) { return (KIRQL)thr[me].Irql; }
int kern_locks(void) { return thr[me].Locks; }
int kern_self(void) { return me; }
unsigned kern_random(unsigned n) { return rnd(n); }

/* ------------------------------------------------------------ IRQL, locks */

VOID KeInitializeSpinLock(PKSPIN_LOCK lock) { *lock = 0; }

static void take(PKSPIN_LOCK lock)
{
    while (*lock) {
        if (*lock == (KSPIN_LOCK)(me + 1)) kern_fail("spin lock acquired again by its holder");
        thr[me].State = T_SPIN;
        thr[me].Spin = lock;
        block();
    }
    *lock = (KSPIN_LOCK)(me + 1);
    ++thr[me].Locks;
    if (thr[me].Interrupt && thr[me].InterruptLock == lock) {
        thr[me].InterruptLock = NULL;
        thr[me].InterruptPending = 1;
        deliverInterrupt();
    }
}

static void give(PKSPIN_LOCK lock)
{
    if (*lock != (KSPIN_LOCK)(me + 1)) kern_fail("spin lock released by a processor that does not hold it");
    *lock = 0;
    --thr[me].Locks;
}

VOID KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    kern_point();
    if (thr[me].Irql > DISPATCH_LEVEL) kern_fail("spin lock above DISPATCH_LEVEL");
    take(lock);
    *old = (KIRQL)thr[me].Irql;
    thr[me].Irql = DISPATCH_LEVEL;
}

VOID KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    give(lock);
    if (old > thr[me].Irql) kern_fail("spin lock released to a higher IRQL");
    thr[me].Irql = old;
    kern_point();
}

VOID KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock)
{
    kern_point();
    if (thr[me].Irql < DISPATCH_LEVEL)
        kern_fail("KeAcquireSpinLockAtDpcLevel without DISPATCH_LEVEL");
    take(lock);
}

VOID KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { give(lock); kern_point(); }

/* Callable at any IRQL, as the executive's is: it takes the lock without
 * the DISPATCH_LEVEL rule of KeAcquireSpinLock. */
PLIST_ENTRY ExInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    PLIST_ENTRY first;
    kern_point();
    take(lock);
    first = IsListEmpty(head) ? NULL : head->Flink;
    InsertHeadList(head, entry);
    give(lock);
    return first;
}

ULONG ExInterlockedAddUlong(PULONG value, ULONG increment, PKSPIN_LOCK lock)
{
    ULONG flags = WknTestSaveFlags(), previous;
    kern_point(); take(lock);
    previous = *value; *value += increment;
    give(lock); WknTestRestoreFlags(flags);
    return previous;
}
LARGE_INTEGER ExInterlockedAddLargeInteger(PLARGE_INTEGER value, LARGE_INTEGER increment, PKSPIN_LOCK lock)
{
    ULONG flags = WknTestSaveFlags();
    LARGE_INTEGER previous;
    kern_point(); take(lock);
    previous = *value; value->QuadPart += increment.QuadPart;
    give(lock); WknTestRestoreFlags(flags);
    return previous;
}

VOID KeRaiseIrql(KIRQL to, PKIRQL old)
{
    if (to < thr[me].Irql) kern_fail("KeRaiseIrql to a lower IRQL");
    *old = (KIRQL)thr[me].Irql;
    thr[me].Irql = to;
}

VOID KeLowerIrql(KIRQL to)
{
    if (to > thr[me].Irql) kern_fail("KeLowerIrql to a higher IRQL");
    if (to < DISPATCH_LEVEL && thr[me].Locks) kern_fail("IRQL lowered below DISPATCH_LEVEL holding a spin lock");
    thr[me].Irql = to;
    kern_point();
}

LONG InterlockedIncrement(volatile LONG *p) { kern_point(); return ++*p; }
LONG InterlockedDecrement(volatile LONG *p) { kern_point(); return --*p; }
LONG InterlockedExchange(volatile LONG *p, LONG v) { LONG o; kern_point(); o = *p; *p = v; return o; }

/* ------------------------------------------------------------ DPCs, timers, events */

VOID KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
    dpc->Next = NULL;
    dpc->Inserted = 0;
}

static void insertDpc(PKDPC dpc, PVOID a1, PVOID a2)
{
    if (dpc->Inserted) return;
    dpc->Inserted = 1;
    dpc->SystemArgument1 = a1;
    dpc->SystemArgument2 = a2;
    dpc->Next = NULL;
    if (dpcTail) dpcTail->Next = dpc; else dpcHead = dpc;
    dpcTail = dpc;
}

BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a1, PVOID a2)
{
    BOOLEAN queued = !dpc->Inserted;
    insertDpc(dpc, a1, a2);
    kern_point();
    return queued;
}

VOID KeInitializeTimer(PKTIMER timer)
{
    timer->Set = 0;
    timer->Signaled = 0;
    timer->Next = NULL;
    timer->Dpc = NULL;
}

static BOOLEAN unlinkTimer(PKTIMER timer)
{
    PKTIMER *p;
    if (!timer->Set) return FALSE;
    for (p = &timers; *p; p = &(*p)->Next) if (*p == timer) { *p = timer->Next; break; }
    timer->Set = 0;
    timer->Next = NULL;
    return TRUE;
}

BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc)
{
    BOOLEAN was = unlinkTimer(timer);
    timer->Due = due.QuadPart < 0 ? now + (ULONGLONG)(-due.QuadPart) : (ULONGLONG)due.QuadPart;
    if (timer->Due <= now) timer->Due = now + 1;
    timer->Dpc = dpc;
    timer->Signaled = 0;
    timer->Set = 1;
    timer->Next = timers;
    timers = timer;
    kern_point();
    return was;
}

/* An expiry made by the test: the timer leaves the queue with its state
 * set, and its DPC is not queued, so that the test runs it when it chooses. */
void kern_expire_timer(PKTIMER timer)
{
    unlinkTimer(timer);
    timer->Signaled = 1;
}

/* The state the kernel sets at an expiry and clears at a set. */
BOOLEAN KeReadStateTimer(PKTIMER timer) { kern_point(); return timer->Signaled != 0; }

BOOLEAN KeCancelTimer(PKTIMER timer)
{
    BOOLEAN was = unlinkTimer(timer);
    kern_point();
    return was;
}

VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    event->Type = type;
    event->Signaled = state;
}

LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    LONG was = event->Signaled;
    (void)increment; (void)wait;
    event->Signaled = 1;
    kern_point();
    return was;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PKEVENT e = object;
    (void)reason; (void)mode; (void)alertable;
    if (timeout && timeout->QuadPart == 0) return e->Signaled ? STATUS_SUCCESS : 0x102;
    if (thr[me].Irql >= DISPATCH_LEVEL) kern_fail("wait at IRQL %d", thr[me].Irql);
    /* A timed wait: Wake is the time it gives up, 0 for one without end. */
    thr[me].Wake = timeout ? now + (ULONGLONG)(timeout->QuadPart < 0 ? -timeout->QuadPart : timeout->QuadPart) : 0;
    while (!e->Signaled) {
        if (thr[me].Wake && thr[me].Wake <= now) { thr[me].Wake = 0; return 0x102; }
        thr[me].State = T_EVENT;
        thr[me].Event = e;
        block();
    }
    thr[me].Wake = 0;
    if (e->Type == SynchronizationEvent) e->Signaled = 0;
    return STATUS_SUCCESS;
}

NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    (void)mode; (void)alertable;
    if (thr[me].Irql >= DISPATCH_LEVEL) kern_fail("sleep at IRQL %d", thr[me].Irql);
    thr[me].Wake = now + (ULONGLONG)(interval->QuadPart < 0 ? -interval->QuadPart : interval->QuadPart);
    if (thr[me].Wake == now) ++thr[me].Wake;
    thr[me].State = T_SLEEP;
    block();
    return STATUS_SUCCESS;
}

/* KeTickCount through its import slot, as an i386 image reads it, and the
 * tick's length: 10 ms, a tick every 100000 units of the test clock. */
const PKSYSTEM_TIME kernTickCountSlot __asm__("__imp__KeTickCount") = &tickCount;

ULONG KeQueryTimeIncrement(void) { return 100000; }

/* A work item runs on a processor of its own, at PASSIVE_LEVEL. */
static void workRunner(void *arg)
{
    PWORK_QUEUE_ITEM item = arg;
    item->WorkerRoutine(item->Parameter);
}

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    (void)type;
    kern_spawn(workRunner, item, "work item");
}

/* The system time: a fixed base plus the test kernel's clock, in 100
 * nanosecond units as the real call gives it. */
VOID KeQuerySystemTime(PLARGE_INTEGER time)
{
    time->QuadPart = (LONGLONG)(0x01D0000000000000ULL + now);
}

/* ------------------------------------------------------------ memory */

typedef struct { void *At, *Map; size_t Pages; int Kind, Freed; } ALLOCATION;
#define TABLE (1u << 18)
static ALLOCATION *table;
static long outstanding[KM_KINDS];
static unsigned failCountdown;

static ALLOCATION *slotOf(void *p, int insert)
{
    size_t h = ((size_t)p >> 4) & (TABLE - 1);
    if (!table) {
        table = mmap(NULL, TABLE * sizeof(ALLOCATION), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (table == MAP_FAILED) kern_fail("mmap");
    }
    for (;;) {
        if (table[h].At == p) return &table[h];
        if (!table[h].At) return insert ? &table[h] : NULL;
        h = (h + 1) & (TABLE - 1);
    }
}

static void *allocate(size_t n, int kind)
{
    size_t size = n ? (n + 15) & ~(size_t)15 : 16;
    size_t pages = (size + 4095) / 4096;
    unsigned char *map = mmap(NULL, (pages + 1) * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    unsigned char *p;
    ALLOCATION *a;
    if (map == MAP_FAILED) kern_fail("mmap");
    if (mprotect(map + pages * 4096, 4096, PROT_NONE)) kern_fail("mprotect");
    p = map + pages * 4096 - size;
    memset(p, 0xCD, size);
    a = slotOf(p, 1);
    a->At = p;
    a->Map = map;
    a->Pages = pages;
    a->Kind = kind;
    a->Freed = 0;
    ++outstanding[kind];
    return p;
}

static void release(void *p, int kind)
{
    ALLOCATION *a = slotOf(p, 0);
    if (!a || a->Freed) kern_fail("free of %p that is not allocated", p);
    if (a->Kind != kind) kern_fail("free of %p as the wrong kind", p);
    a->Freed = 1;
    --outstanding[kind];
    if (mprotect(a->Map, a->Pages * 4096, PROT_NONE)) kern_fail("mprotect");
}

long kern_outstanding(int kind) { return outstanding[kind]; }
void kern_fail_pool_after(unsigned n) { failCountdown = n; }

PVOID ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    (void)type; (void)tag;
    kern_point();
    if (failCountdown && --failCountdown == 0) return NULL;
    return allocate(bytes, KM_POOL);
}

VOID ExFreePool(PVOID p) { release(p, KM_POOL); kern_point(); }

PMDL IoAllocateMdl(PVOID va, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    PMDL m;
    (void)secondary; (void)charge; (void)irp;
    kern_point();
    m = allocate(sizeof(MDL), KM_MDL);
    memset(m, 0, sizeof(*m));
    m->StartVa = (PVOID)((ULONG_PTR)va & ~(PAGE_SIZE - 1));
    m->ByteOffset = (ULONG)((ULONG_PTR)va & (PAGE_SIZE - 1));
    m->ByteCount = length;
    return m;
}

VOID IoFreeMdl(PMDL mdl) { release(mdl, KM_MDL); }

VOID MmBuildMdlForNonPagedPool(PMDL mdl)
{
    mdl->MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
    mdl->MappedSystemVa = MmGetMdlVirtualAddress(mdl);
}

PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    (void)mode;
    mapFlags = mdl->MdlFlags;
    if (failMap && (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL)) return NULL;
    return MmGetMdlVirtualAddress(mdl);
}

/* The system's conversion from its ANSI character set: Windows-1252's one
 * difference in the range a test reads, 0x80, is the euro sign. */
VOID RtlInitAnsiString(PANSI_STRING s, PCSZ text)
{
    size_t n = text ? strlen(text) : 0;
    s->Buffer = (char *)text;
    s->Length = (USHORT)n;
    s->MaximumLength = (USHORT)(n + 1);
}

NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING d, PANSI_STRING s, BOOLEAN allocate)
{
    ULONG i, bytes = (ULONG)s->Length * sizeof(WCHAR);
    if (allocate) kern_fail("the host does not ask for an allocated conversion");
    if (bytes + sizeof(WCHAR) > d->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < s->Length; ++i) d->Buffer[i] = (UCHAR)s->Buffer[i] == 0x80 ? 0x20AC : (UCHAR)s->Buffer[i];
    d->Buffer[s->Length] = 0;
    d->Length = (USHORT)bytes;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ devices, IRPs */

typedef struct VALUE { struct VALUE *Next; char Name[64]; ULONG Type, Length; unsigned char Data[4096]; } VALUE;
typedef struct { VALUE *Values; unsigned Seen[32]; unsigned Invalidated; char Subkeys[8][64]; } PDO_EXTENSION;
typedef struct { PDEVICE_OBJECT Device; char Name[64]; } NAMED;
static NAMED named[8];
static int failDevice;
void kern_fail_device(void) { failDevice = 1; }
static DRIVER_OBJECT busDriver;
static DRIVER_EXTENSION busExtension;

static void narrow(char *out, size_t size, const WCHAR *in, unsigned chars)
{
    size_t i;
    for (i = 0; i + 1 < size && i < chars; ++i) out[i] = (char)in[i];
    out[i] = 0;
}

NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name, ULONG type,
    ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    PDEVICE_OBJECT d;
    (void)type; (void)characteristics; (void)exclusive;
    kern_point();
    *device = NULL;
    if (failDevice) { failDevice = 0; return STATUS_INSUFFICIENT_RESOURCES; }
    if (name) {
        char n[64];
        narrow(n, sizeof(n), name->Buffer, name->Length / 2);
        if (kern_named(n)) return STATUS_OBJECT_NAME_COLLISION;
    }
    d = allocate(sizeof(*d), KM_DEVICE);
    memset(d, 0, sizeof(*d));
    d->DriverObject = driver;
    d->DeviceExtension = extension ? allocate(extension, KM_DEVICE) : NULL;
    if (d->DeviceExtension) memset(d->DeviceExtension, 0, extension);
    d->StackSize = 1;
    d->Flags = DO_DEVICE_INITIALIZING;
    if (name) {
        unsigned i;
        for (i = 0; i < 8 && named[i].Device; ++i) ;
        if (i < 8) { named[i].Device = d; narrow(named[i].Name, sizeof(named[i].Name), name->Buffer, name->Length / 2); }
    }
    *device = d;
    return STATUS_SUCCESS;
}

VOID IoDeleteDevice(PDEVICE_OBJECT device)
{
    unsigned i;
    kern_point();
    for (i = 0; i < 8; ++i) if (named[i].Device == device) named[i].Device = NULL;
    if (device->DeviceExtension) release(device->DeviceExtension, KM_DEVICE);
    release(device, KM_DEVICE);
}

PDEVICE_OBJECT kern_named(const char *name)
{
    unsigned i;
    for (i = 0; i < 8; ++i) if (named[i].Device && !strcmp(named[i].Name, name)) return named[i].Device;
    return NULL;
}

PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    while (target->AttachedDevice) target = target->AttachedDevice;
    target->AttachedDevice = source;
    source->StackSize = (CCHAR)(target->StackSize + 1);
    kern_point();
    return target;
}

VOID IoDetachDevice(PDEVICE_OBJECT lower) { lower->AttachedDevice = NULL; kern_point(); }

NTSTATUS IofCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    kern_point();
    irp->CurrentLocation--;
    irp->Current--;
    if (irp->CurrentLocation <= 0) kern_fail("IRP passed below its last stack location");
    irp->Current->DeviceObject = device;
    return device->DriverObject->MajorFunction[irp->Current->MajorFunction](device, irp);
}

VOID IofCompleteRequest(PIRP irp, CCHAR boost)
{
    (void)boost;
    kern_point();
    for (;;) {
        PIO_STACK_LOCATION sl = irp->Current;
        PDEVICE_OBJECT device;
        irp->CurrentLocation++;
        irp->Current++;
        device = irp->CurrentLocation <= irp->StackCount ? irp->Current->DeviceObject : NULL;
        if (sl->CompletionRoutine &&
            ((NT_SUCCESS(irp->IoStatus.Status) && (sl->Control & SL_INVOKE_ON_SUCCESS)) ||
             (!NT_SUCCESS(irp->IoStatus.Status) && (sl->Control & SL_INVOKE_ON_ERROR)))) {
            if (sl->CompletionRoutine(device, irp, sl->Context) == STATUS_MORE_PROCESSING_REQUIRED) return;
        }
        if (irp->CurrentLocation > irp->StackCount) break;
    }
    irp->PendingReturned = 2;            /* completed to the top */
}

VOID PoStartNextPowerIrp(PIRP irp) { (void)irp; }
NTSTATUS PoCallDriver(PDEVICE_OBJECT device, PIRP irp) { return IofCallDriver(device, irp); }

static NTSTATUS busDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PDO_EXTENSION *x = device->DeviceExtension;
    PIO_STACK_LOCATION sl = IoGetCurrentIrpStackLocation(irp);
    if (sl->MajorFunction == IRP_MJ_PNP && sl->MinorFunction < 32) ++x->Seen[sl->MinorFunction];
    irp->IoStatus.Status = STATUS_SUCCESS;
    IofCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

PDRIVER_OBJECT kern_make_driver(void)
{
    PDRIVER_OBJECT d = allocate(sizeof(DRIVER_OBJECT) + sizeof(DRIVER_EXTENSION), KM_KEY);
    memset(d, 0, sizeof(DRIVER_OBJECT) + sizeof(DRIVER_EXTENSION));
    d->DriverExtension = (PDRIVER_EXTENSION)(d + 1);
    --outstanding[KM_KEY];               /* not counted: lives for the scenario */
    return d;
}

PDEVICE_OBJECT kern_make_pdo(void)
{
    PDEVICE_OBJECT d;
    unsigned i;
    if (!busDriver.DriverExtension) {
        busDriver.DriverExtension = &busExtension;
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) busDriver.MajorFunction[i] = busDispatch;
    }
    d = calloc(1, sizeof(*d));
    d->DriverObject = &busDriver;
    d->DeviceExtension = calloc(1, sizeof(PDO_EXTENSION));
    d->StackSize = 1;
    return d;
}

unsigned kern_pdo_seen(PDEVICE_OBJECT pdo, UCHAR minor) { return ((PDO_EXTENSION *)pdo->DeviceExtension)->Seen[minor]; }

NTSTATUS kern_irp(PDEVICE_OBJECT top, UCHAR major, UCHAR minor)
{
    PIRP irp = calloc(1, sizeof(IRP));
    NTSTATUS s;
    irp->StackCount = top->StackSize;
    irp->CurrentLocation = (CCHAR)(irp->StackCount + 1);
    irp->Current = &irp->Stack[(int)irp->StackCount];
    irp->Stack[irp->StackCount - 1].MajorFunction = major;
    irp->Stack[irp->StackCount - 1].MinorFunction = minor;
    irp->IoStatus.Status = (NTSTATUS)0xC00000BB;
    s = IofCallDriver(top, irp);
    if (s == STATUS_PENDING) {
        while (irp->PendingReturned != 2) kern_sleep(1);
        s = irp->IoStatus.Status;
    } else if (irp->PendingReturned != 2) {
        kern_fail("IRP %u.%u returned %08x without being completed", major, minor, (unsigned)s);
    }
    return s;
}

NTSTATUS kern_pnp(PDEVICE_OBJECT top, UCHAR minor) { return kern_irp(top, IRP_MJ_PNP, minor); }

NTSTATUS kern_irp_info(PDEVICE_OBJECT top, UCHAR major, UCHAR minor, ULONG parameter, ULONG_PTR *information)
{
    PIRP irp = calloc(1, sizeof(IRP));
    NTSTATUS s;
    irp->StackCount = top->StackSize;
    irp->CurrentLocation = (CCHAR)(irp->StackCount + 1);
    irp->Current = &irp->Stack[(int)irp->StackCount];
    irp->Stack[irp->StackCount - 1].MajorFunction = major;
    irp->Stack[irp->StackCount - 1].MinorFunction = minor;
    /* The parameter's member of each query: the first of each, which
     * overlap in the union. */
    irp->Stack[irp->StackCount - 1].Parameters.QueryId.IdType = (BUS_QUERY_ID_TYPE)parameter;
    irp->IoStatus.Status = (NTSTATUS)0xC00000BB;
    s = IofCallDriver(top, irp);
    if (s == STATUS_PENDING) {
        while (irp->PendingReturned != 2) kern_sleep(1);
        s = irp->IoStatus.Status;
    } else if (irp->PendingReturned != 2) {
        kern_fail("IRP %u.%u returned %08x without being completed", major, minor, (unsigned)s);
    }
    *information = irp->IoStatus.Information;
    return s;
}

VOID IoInvalidateDeviceRelations(PDEVICE_OBJECT device, DEVICE_RELATION_TYPE type)
{
    kern_point();
    if (device->DriverObject != &busDriver) kern_fail("IoInvalidateDeviceRelations on a device not of the bus");
    if (type == BusRelations) ++((PDO_EXTENSION *)device->DeviceExtension)->Invalidated;
}

/* A system-power IRP with the real union fields filled, rather than the
 * query-parameter convenience of kern_irp_info. */
NTSTATUS kern_power(PDEVICE_OBJECT top, SYSTEM_POWER_STATE state)
{
    PIRP irp = calloc(1, sizeof(IRP));
    PIO_STACK_LOCATION stack;
    NTSTATUS s;
    irp->StackCount = top->StackSize;
    irp->CurrentLocation = (CCHAR)(irp->StackCount + 1);
    irp->Current = &irp->Stack[(int)irp->StackCount];
    stack = &irp->Stack[irp->StackCount - 1];
    stack->MajorFunction = IRP_MJ_POWER; stack->MinorFunction = IRP_MN_SET_POWER;
    stack->Parameters.Power.Type = SystemPowerState;
    stack->Parameters.Power.State.SystemState = state;
    s = IofCallDriver(top, irp);
    if (s == STATUS_PENDING) { while (irp->PendingReturned != 2) kern_sleep(1); s = irp->IoStatus.Status; }
    else if (irp->PendingReturned != 2) kern_fail("power IRP not completed");
    return s;
}

unsigned kern_pdo_invalidated(PDEVICE_OBJECT pdo) { return ((PDO_EXTENSION *)pdo->DeviceExtension)->Invalidated; }

/* References taken by ObReferenceObject and not yet dropped, per object. */
static struct { PVOID Object; long Count; } refs[32];

LONG ObfReferenceObject(PVOID object)
{
    unsigned i, f = 32;
    kern_point();
    for (i = 0; i < 32; ++i) {
        if (refs[i].Object == object && refs[i].Count) return ++refs[i].Count;
        if (!refs[i].Count && f == 32) f = i;
    }
    if (f == 32) kern_fail("too many referenced objects");
    refs[f].Object = object;
    return refs[f].Count = 1;
}

LONG ObfDereferenceObject(PVOID object)
{
    unsigned i;
    kern_point();
    for (i = 0; i < 32; ++i) if (refs[i].Object == object && refs[i].Count) return --refs[i].Count;
    kern_fail("an object dereferenced that holds no reference");
}

long kern_references(PVOID object)
{
    unsigned i;
    for (i = 0; i < 32; ++i) if (refs[i].Object == object && refs[i].Count) return refs[i].Count;
    return 0;
}

/* ------------------------------------------------------------ the registry */

typedef struct { int Kind; PDO_EXTENSION *Pdo; char Prefix[64]; } KEY;   /* Kind 1 */
#define KEY_KIND 1
#define FILE_KIND 2
static unsigned filesOpen;

static KEY *keyOf(HANDLE h)
{
    KEY *k = h;
    if (!k || k->Kind != KEY_KIND) kern_fail("a registry call on a handle that is not a key");
    return k;
}

/* The value's name with the key's path before it. */
/* a then b into out, cut at its size. */
static void join(char *out, size_t size, const char *a, const char *b)
{
    size_t i = 0;
    while (*a && i + 1 < size) out[i++] = *a++;
    while (*b && i + 1 < size) out[i++] = *b++;
    out[i] = 0;
}

static void fullName(char *out, size_t size, KEY *k, PUNICODE_STRING name)
{
    char n[64];
    narrow(n, sizeof(n), name->Buffer, name->Length / 2);
    join(out, size, k->Prefix, n);
}

void kern_reg_subkey(PDEVICE_OBJECT pdo, const char *path)
{
    PDO_EXTENSION *x = pdo->DeviceExtension;
    unsigned i;
    for (i = 0; i < 8 && x->Subkeys[i][0]; ++i) ;
    if (i == 8) kern_fail("too many test subkeys");
    snprintf(x->Subkeys[i], sizeof(x->Subkeys[i]), "%s", path);
}

static VALUE *findValue(PDO_EXTENSION *x, const char *name)
{
    VALUE *v;
    for (v = x->Values; v; v = v->Next) if (!strcmp(v->Name, name)) return v;
    return NULL;
}

void kern_reg_set(PDEVICE_OBJECT pdo, const char *name, ULONG type, const void *data, ULONG length)
{
    PDO_EXTENSION *x = pdo->DeviceExtension;
    VALUE *v = findValue(x, name);
    if (!v) { v = calloc(1, sizeof(*v)); snprintf(v->Name, sizeof(v->Name), "%s", name); v->Next = x->Values; x->Values = v; }
    if (length > sizeof(v->Data)) kern_fail("test value too long");
    v->Type = type;
    v->Length = length;
    memcpy(v->Data, data, length);
}

int kern_reg_get(PDEVICE_OBJECT pdo, const char *name, ULONG *type, void *data, ULONG *length)
{
    VALUE *v = findValue(pdo->DeviceExtension, name);
    if (!v) return 0;
    *type = v->Type;
    memcpy(data, v->Data, v->Length < *length ? v->Length : *length);
    *length = v->Length;
    return 1;
}

NTSTATUS IoOpenDeviceRegistryKey(PDEVICE_OBJECT pdo, ULONG which, ACCESS_MASK access, PHANDLE key)
{
    KEY *k;
    (void)access;
    kern_point();
    if (which != PLUGPLAY_REGKEY_DRIVER || pdo->DriverObject != &busDriver) return STATUS_INVALID_DEVICE_REQUEST;
    k = allocate(sizeof(*k), KM_KEY);
    memset(k, 0, sizeof(*k));
    k->Kind = KEY_KIND;
    k->Pdo = pdo->DeviceExtension;
    *key = k;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    int kind = *(int *)key;
    if (kind != KEY_KIND && kind != FILE_KIND) kern_fail("ZwClose of a handle that is neither a key nor a file");
    if (kind == FILE_KIND) --filesOpen;
    *(int *)key = 0;
    release(key, KM_KEY);
    return STATUS_SUCCESS;
}

/* A subkey of an open key, by a name relative to it; only the subkeys the
 * test made exist. */
/* The driver host's own key, opened by its absolute path as DllInitialize is
 * given it: one key with values of its own, set by the test. */
static PDO_EXTENSION hostKey;
static char hostKeyPath[128];

void kern_host_key(const char *path)
{
    VALUE *v;
    while ((v = hostKey.Values) != NULL) { hostKey.Values = v->Next; free(v); }
    snprintf(hostKeyPath, sizeof(hostKeyPath), "%s", path ? path : "");
}

void kern_host_set(const char *name, ULONG type, const void *data, ULONG length)
{
    VALUE *v = findValue(&hostKey, name);
    if (!v) { v = calloc(1, sizeof(*v)); snprintf(v->Name, sizeof(v->Name), "%s", name); v->Next = hostKey.Values; hostKey.Values = v; }
    if (length > sizeof(v->Data)) kern_fail("test value too long");
    v->Type = type;
    v->Length = length;
    memcpy(v->Data, data, length);
}

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    KEY *root, *k;
    char path[128];
    unsigned i;
    (void)access;
    kern_point();
    if (kern_irql() != PASSIVE_LEVEL) kern_fail("ZwOpenKey above PASSIVE_LEVEL");
    if (!attributes->RootDirectory) {
        narrow(path, sizeof(path), attributes->ObjectName->Buffer, attributes->ObjectName->Length / 2);
        if (!hostKeyPath[0] || strcmp(path, hostKeyPath)) return STATUS_OBJECT_NAME_NOT_FOUND;
        k = allocate(sizeof(*k), KM_KEY);
        memset(k, 0, sizeof(*k));
        k->Kind = KEY_KIND;
        k->Pdo = &hostKey;
        *key = k;
        return STATUS_SUCCESS;
    }
    root = keyOf(attributes->RootDirectory);
    fullName(path, sizeof(path), root, attributes->ObjectName);
    for (i = 0; i < 8; ++i) if (!strcmp(root->Pdo->Subkeys[i], path)) break;
    if (i == 8) return STATUS_OBJECT_NAME_NOT_FOUND;
    k = allocate(sizeof(*k), KM_KEY);
    memset(k, 0, sizeof(*k));
    k->Kind = KEY_KIND;
    k->Pdo = root->Pdo;
    join(k->Prefix, sizeof(k->Prefix), path, "\\");
    *key = k;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID info,
    ULONG length, PULONG result)
{
    KEY *k = keyOf(key);
    char n[64];
    VALUE *v;
    PKEY_VALUE_PARTIAL_INFORMATION p = info;
    ULONG head = (ULONG)offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data), need;
    kern_point();
    if (cls != KeyValuePartialInformation) kern_fail("value class %d not modelled", (int)cls);
    fullName(n, sizeof(n), k, name);
    v = findValue(k->Pdo, n);
    if (!v) return STATUS_OBJECT_NAME_NOT_FOUND;
    need = head + v->Length;
    *result = need;
    if (length < head) return STATUS_BUFFER_TOO_SMALL;
    p->TitleIndex = 0;
    p->Type = v->Type;
    p->DataLength = v->Length;
    memcpy(p->Data, v->Data, length - head < v->Length ? length - head : v->Length);
    return length < need ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;
}

NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG index, ULONG type, PVOID data, ULONG size)
{
    KEY *k = keyOf(key);
    char n[64];
    VALUE *v;
    (void)index;
    kern_point();
    fullName(n, sizeof(n), k, name);
    if (size > sizeof(v->Data)) return STATUS_INSUFFICIENT_RESOURCES;
    v = findValue(k->Pdo, n);
    if (!v) { v = calloc(1, sizeof(*v)); snprintf(v->Name, sizeof(v->Name), "%s", n); v->Next = k->Pdo->Values; k->Pdo->Values = v; }
    v->Type = type;
    v->Length = size;
    memcpy(v->Data, data, size);
    return STATUS_SUCCESS;
}

VOID RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR text)
{
    USHORT n = 0;
    if (text) while (text[n]) ++n;
    s->Buffer = (PWSTR)text;
    s->Length = (USHORT)(n * 2);
    s->MaximumLength = (USHORT)(n * 2 + 2);
}

/* ------------------------------------------------------------ files, links, physical addresses */

typedef struct KFILE { char Path[128]; unsigned char *Data; ULONG Length, Reported; int FailRead; } KFILE;
typedef struct { int Kind; KFILE *File; } FHANDLE;   /* Kind 2 */
static KFILE files[8];
static ULONG readChunk;

void kern_file_set(const char *path, const void *data, ULONG length, ULONG reported, int failRead)
{
    unsigned i;
    for (i = 0; i < 8 && files[i].Path[0] && strcmp(files[i].Path, path); ++i) ;
    if (i == 8) kern_fail("too many test files");
    snprintf(files[i].Path, sizeof(files[i].Path), "%s", path);
    files[i].Data = malloc(length + 1);
    memcpy(files[i].Data, data, length);
    files[i].Length = length;
    files[i].Reported = reported;
    files[i].FailRead = failRead;
}
void kern_file_chunk(ULONG bytes) { readChunk = bytes; }
unsigned kern_files_open(void) { return filesOpen; }

static void fileCall(const char *what)
{
    kern_point();
    if (kern_irql() != PASSIVE_LEVEL) kern_fail("%s above PASSIVE_LEVEL", what);
    if (kern_locks()) kern_fail("%s with a spin lock held", what);
}

NTSTATUS ZwCreateFile(PHANDLE file, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, PIO_STATUS_BLOCK iosb,
    PLARGE_INTEGER allocation, ULONG fileAttributes, ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG eaLength)
{
    char path[128];
    unsigned i;
    FHANDLE *h;
    (void)allocation; (void)fileAttributes; (void)share;
    fileCall("ZwCreateFile");
    *file = NULL;
    if (attributes->RootDirectory) kern_fail("a file opened relative to a handle");
    if (disposition != FILE_OPEN || !(options & FILE_SYNCHRONOUS_IO_NONALERT) || !(access & SYNCHRONIZE) ||
        !(access & FILE_READ_DATA) || ea || eaLength)
        kern_fail("a file opened other than for a synchronous read of a file that exists");
    narrow(path, sizeof(path), attributes->ObjectName->Buffer, attributes->ObjectName->Length / 2);
    for (i = 0; i < 8; ++i) if (files[i].Path[0] && !strcmp(files[i].Path, path)) break;
    if (i == 8) { iosb->Status = STATUS_OBJECT_NAME_NOT_FOUND; return STATUS_OBJECT_NAME_NOT_FOUND; }
    h = allocate(sizeof(*h), KM_KEY);
    h->Kind = FILE_KIND;
    h->File = &files[i];
    ++filesOpen;
    iosb->Status = STATUS_SUCCESS;
    iosb->Information = 1;               /* FILE_OPENED */
    *file = h;
    return STATUS_SUCCESS;
}

static KFILE *fileOf(HANDLE h)
{
    FHANDLE *f = h;
    if (!f || f->Kind != FILE_KIND) kern_fail("a file call on a handle that is not a file");
    return f->File;
}

NTSTATUS ZwQueryInformationFile(HANDLE file, PIO_STATUS_BLOCK iosb, PVOID info, ULONG length, FILE_INFORMATION_CLASS cls)
{
    KFILE *f;
    FILE_STANDARD_INFORMATION *i = info;
    fileCall("ZwQueryInformationFile");
    f = fileOf(file);
    if (cls != FileStandardInformation || length < sizeof(*i)) kern_fail("file information class %d not modelled", (int)cls);
    memset(i, 0, sizeof(*i));
    i->EndOfFile.QuadPart = f->Reported;
    i->AllocationSize.QuadPart = (f->Reported + 511) & ~511UL;
    i->NumberOfLinks = 1;
    iosb->Status = STATUS_SUCCESS;
    iosb->Information = sizeof(*i);
    return STATUS_SUCCESS;
}

NTSTATUS ZwReadFile(HANDLE file, HANDLE event, PIO_APC_ROUTINE apc, PVOID apcContext, PIO_STATUS_BLOCK iosb,
    PVOID buffer, ULONG length, PLARGE_INTEGER offset, PULONG key)
{
    KFILE *f;
    ULONG at, n;
    fileCall("ZwReadFile");
    f = fileOf(file);
    if (event || apc || apcContext || key || !offset) kern_fail("a read other than a plain read at an offset");
    if (offset->QuadPart < 0) kern_fail("a read at a negative offset");
    at = (ULONG)offset->QuadPart;
    if (f->FailRead) { iosb->Status = (NTSTATUS)0xC0000185; return (NTSTATUS)0xC0000185; }   /* STATUS_IO_DEVICE_ERROR */
    if (at >= f->Length) { iosb->Status = STATUS_END_OF_FILE; iosb->Information = 0; return STATUS_END_OF_FILE; }
    n = f->Length - at < length ? f->Length - at : length;
    if (readChunk && n > readChunk) n = readChunk;
    memcpy(buffer, f->Data + at, n);
    iosb->Status = STATUS_SUCCESS;
    iosb->Information = n;
    return STATUS_SUCCESS;
}

typedef struct { char Link[64], Target[64]; } LINK;
static LINK links[8];

void kern_link_set(const char *link, const char *target)
{
    unsigned i;
    for (i = 0; i < 8 && links[i].Link[0]; ++i) ;
    if (i == 8) kern_fail("too many test links");
    snprintf(links[i].Link, sizeof(links[i].Link), "%s", link);
    snprintf(links[i].Target, sizeof(links[i].Target), "%s", target);
}

const char *kern_link(const char *link)
{
    unsigned i;
    for (i = 0; i < 8; ++i) if (links[i].Link[0] && !strcmp(links[i].Link, link)) return links[i].Target;
    return NULL;
}

NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING device)
{
    char l[64], t[64];
    kern_point();
    narrow(l, sizeof(l), link->Buffer, link->Length / 2);
    narrow(t, sizeof(t), device->Buffer, device->Length / 2);
    if (kern_link(l)) return STATUS_OBJECT_NAME_COLLISION;
    kern_link_set(l, t);
    return STATUS_SUCCESS;
}

NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link)
{
    char l[64];
    unsigned i;
    kern_point();
    narrow(l, sizeof(l), link->Buffer, link->Length / 2);
    for (i = 0; i < 8; ++i) if (links[i].Link[0] && !strcmp(links[i].Link, l)) { links[i].Link[0] = 0; return STATUS_SUCCESS; }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

/* The test's physical address of a byte: its virtual one. */
PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID address)
{
    PHYSICAL_ADDRESS a;
    a.QuadPart = (LONGLONG)(ULONG_PTR)address;
    return a;
}

/* ------------------------------------------------------------ the log */

static char logLines[256][160];
static unsigned logCount;

ULONG DbgPrint(const char *format, ...)
{
    va_list ap;
    char *line = logLines[logCount++ % 256];
    va_start(ap, format);
    vsnprintf(line, sizeof(logLines[0]), format, ap);
    va_end(ap);
    if (getenv("WKNDIS_VERBOSE")) fputs(line, stderr);
    return 0;
}

unsigned kern_logged(const char *text)
{
    unsigned i, n = 0, last = logCount < 256 ? logCount : 256;
    for (i = 0; i < last; ++i) if (strstr(logLines[i], text)) ++n;
    return n;
}

/* ------------------------------------------------------------ the supplicant's door (record 0036, section 3.3) */

static int privilegeHeld = 1;
static KSPIN_LOCK cancelLock;

void kern_set_privilege(int held) { privilegeHeld = held; }

BOOLEAN SeSinglePrivilegeCheck(LUID privilege, KPROCESSOR_MODE mode)
{
    kern_point();
    if (thr[me].Irql != PASSIVE_LEVEL) kern_fail("SeSinglePrivilegeCheck at IRQL %d", thr[me].Irql);
    if (privilege.LowPart != 7 || privilege.HighPart) kern_fail("a privilege other than SeTcbPrivilege asked");
    return mode == KernelMode ? TRUE : (BOOLEAN)privilegeHeld;
}

VOID IoAcquireCancelSpinLock(PKIRQL irql) { KeAcquireSpinLock(&cancelLock, irql); }
VOID IoReleaseCancelSpinLock(KIRQL irql) { KeReleaseSpinLock(&cancelLock, irql); }

PFILE_OBJECT kern_file(void) { return calloc(1, sizeof(FILE_OBJECT)); }

/* A control's IRP with its system buffer, the IRP first. */
typedef struct {
    IRP Irp;
    NTSTATUS Returned;
    PUCHAR Buffer;
} KIOCTL;

static KIOCTL *newIrp(PDEVICE_OBJECT top, PFILE_OBJECT file, UCHAR major, KPROCESSOR_MODE mode, ULONG bytes)
{
    KIOCTL *k = calloc(1, sizeof(*k));
    PIRP irp = &k->Irp;
    irp->StackCount = top->StackSize;
    irp->CurrentLocation = (CCHAR)(irp->StackCount + 1);
    irp->Current = &irp->Stack[(int)irp->StackCount];
    irp->Stack[irp->StackCount - 1].MajorFunction = major;
    irp->Stack[irp->StackCount - 1].FileObject = file;
    irp->IoStatus.Status = (NTSTATUS)0xC00000BB;
    irp->RequestorMode = mode;
    if (bytes) {
        k->Buffer = calloc(1, bytes);
        irp->AssociatedIrp.SystemBuffer = k->Buffer;
    }
    return k;
}

/* Its end: a pending answer only for an IRP marked pending, a final one only
 * for an IRP completed with that status. */
static NTSTATUS endIrp(KIOCTL *k)
{
    PIRP irp = &k->Irp;
    NTSTATUS s = k->Returned;
    if (s == STATUS_PENDING) {
        if (!irp->MarkedPending) kern_fail("STATUS_PENDING returned for an IRP not marked pending");
        while (irp->PendingReturned != 2) kern_sleep(1);
        s = irp->IoStatus.Status;
    } else if (irp->PendingReturned != 2) {
        kern_fail("IRP %u returned %08x without being completed", irp->Stack[irp->StackCount - 1].MajorFunction, (unsigned)s);
    } else if (s != irp->IoStatus.Status) {
        kern_fail("IRP returned %08x but completed with %08x", (unsigned)s, (unsigned)irp->IoStatus.Status);
    }
    if (irp->CancelRoutine) kern_fail("IRP completed with its cancel routine still set");
    return s;
}

static NTSTATUS simple(PDEVICE_OBJECT device, PFILE_OBJECT file, UCHAR major, KPROCESSOR_MODE mode)
{
    KIOCTL *k = newIrp(device, file, major, mode, 0);
    NTSTATUS s;
    k->Returned = IofCallDriver(device, &k->Irp);
    s = endIrp(k);
    free(k);
    return s;
}

NTSTATUS kern_open(PDEVICE_OBJECT device, PFILE_OBJECT file, KPROCESSOR_MODE mode) { return simple(device, file, IRP_MJ_CREATE, mode); }
NTSTATUS kern_cleanup(PDEVICE_OBJECT device, PFILE_OBJECT file) { return simple(device, file, IRP_MJ_CLEANUP, UserMode); }
NTSTATUS kern_close(PDEVICE_OBJECT device, PFILE_OBJECT file) { return simple(device, file, IRP_MJ_CLOSE, KernelMode); }

PIRP kern_ioctl_start(PDEVICE_OBJECT device, PFILE_OBJECT file, ULONG code, const void *in, ULONG inLength,
    ULONG outLength)
{
    KIOCTL *k = newIrp(device, file, IRP_MJ_DEVICE_CONTROL, UserMode, inLength > outLength ? inLength : outLength);
    PIO_STACK_LOCATION sl = &k->Irp.Stack[k->Irp.StackCount - 1];
    if (inLength) memcpy(k->Buffer, in, inLength);
    sl->Parameters.DeviceIoControl.IoControlCode = code;
    sl->Parameters.DeviceIoControl.InputBufferLength = inLength;
    sl->Parameters.DeviceIoControl.OutputBufferLength = outLength;
    k->Returned = IofCallDriver(device, &k->Irp);
    return &k->Irp;
}

int kern_ioctl_done(PIRP irp) { return irp->PendingReturned == 2; }

NTSTATUS kern_ioctl_end(PIRP irp, void *out, ULONG outLength, ULONG_PTR *information)
{
    KIOCTL *k = (KIOCTL *)irp;
    NTSTATUS s = endIrp(k);
    ULONG n = (ULONG)irp->IoStatus.Information;
    if (NT_SUCCESS(s) && n > outLength) kern_fail("a control's answer of %lu bytes in an output of %lu", (unsigned long)n, (unsigned long)outLength);
    if (out && NT_SUCCESS(s)) memcpy(out, k->Buffer, n < outLength ? n : outLength);
    if (information) *information = irp->IoStatus.Information;
    free(k->Buffer);
    free(k);
    return s;
}

void kern_cancel(PIRP irp)
{
    KIRQL irql;
    PDRIVER_CANCEL routine;
    IoAcquireCancelSpinLock(&irql);
    irp->Cancel = TRUE;
    routine = irp->CancelRoutine;
    if (routine) {
        irp->CancelRoutine = NULL;
        irp->CancelIrql = irql;
        routine(irp->Current->DeviceObject, irp);   /* it releases the cancel spin lock */
    } else {
        IoReleaseCancelSpinLock(irql);
    }
}

NTSTATUS kern_ioctl(PDEVICE_OBJECT device, PFILE_OBJECT file, ULONG code, const void *in, ULONG inLength,
    void *out, ULONG outLength, ULONG_PTR *information)
{
    return kern_ioctl_end(kern_ioctl_start(device, file, code, in, inLength, outLength), out, outLength, information);
}

/* Record 0043, section 3.1: the same scheduler-visible locks as the
 * existing executive insert, including callers above DISPATCH_LEVEL. */
PLIST_ENTRY ExInterlockedInsertTailList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l)
{
    PLIST_ENTRY prev;
    kern_point(); take(l);
    prev = IsListEmpty(h) ? NULL : h->Blink;
    e->Flink = h; e->Blink = h->Blink; h->Blink->Flink = e; h->Blink = e;
    give(l); return prev;
}
PLIST_ENTRY ExInterlockedRemoveHeadList(PLIST_ENTRY h, PKSPIN_LOCK l)
{
    PLIST_ENTRY e;
    kern_point(); take(l);
    e = IsListEmpty(h) ? NULL : h->Flink;
    if (e) { e->Flink->Blink = h; h->Flink = e->Flink; }
    give(l); return e;
}
ULONG KeGetRecommendedSharedDataAlignment(void) { kern_point(); return 64; }
NTSTATUS RtlUnicodeStringToAnsiString(PANSI_STRING d, PUNICODE_STRING s, BOOLEAN allocate)
{
    unsigned i, n = s->Length / sizeof(WCHAR);
    if (allocate) kern_fail("unexpected allocated conversion");
    if (n + 1 > d->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < n; ++i) d->Buffer[i] = s->Buffer[i] == 0x20AC ? (char)0x80 : (char)s->Buffer[i];
    d->Buffer[n] = 0; d->Length = (USHORT)n; return STATUS_SUCCESS;
}
static WCHAR upperWide(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 'a' + 'A') : c; }
NTSTATUS RtlUpcaseUnicodeString(PUNICODE_STRING d, PUNICODE_STRING s, BOOLEAN allocate)
{
    unsigned i, n = s->Length / sizeof(WCHAR);
    if (allocate) kern_fail("unexpected allocated uppercase");
    if (s->Length > d->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < n; ++i) d->Buffer[i] = upperWide(s->Buffer[i]);
    d->Length = s->Length; return STATUS_SUCCESS;
}
LONG RtlCompareUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive)
{
    unsigned i, n = (a->Length < b->Length ? a->Length : b->Length) / sizeof(WCHAR);
    for (i = 0; i < n; ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (insensitive) { x = upperWide(x); y = upperWide(y); }
        if (x != y) return (LONG)x - y;
    }
    return (LONG)a->Length - b->Length;
}
BOOLEAN RtlEqualUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive)
{ return a->Length == b->Length && !RtlCompareUnicodeString(a, b, insensitive); }
NTSTATUS ZwEnumerateKey(HANDLE key, ULONG index, KEY_INFORMATION_CLASS cls, PVOID info, ULONG length, PULONG result)
{
    KEY *k = keyOf(key);
    unsigned i, found = 0;
    size_t prefix = strlen(k->Prefix);
    PKEY_BASIC_INFORMATION out = info;
    (void)cls; kern_point();
    if (kern_irql() != PASSIVE_LEVEL) kern_fail("enumerate key above PASSIVE_LEVEL");
    for (i = 0; i < 8; ++i) {
        const char *s = k->Pdo->Subkeys[i];
        unsigned j, n;
        if (!s[0] || strncmp(s, k->Prefix, prefix)) continue;
        s += prefix;
        if (!s[0] || strchr(s, '\\')) continue;
        if (found++ != index) continue;
        n = (unsigned)strlen(s);
        *result = (ULONG)offsetof(KEY_BASIC_INFORMATION, Name) + n * sizeof(WCHAR);
        if (length < *result) return STATUS_BUFFER_TOO_SMALL;
        memset(out, 0, *result); out->NameLength = n * sizeof(WCHAR);
        for (j = 0; j < n; ++j) out->Name[j] = (WCHAR)(UCHAR)s[j];
        return STATUS_SUCCESS;
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}
