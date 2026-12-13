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
#ifdef WK6_ROUTE_A_TEST
#define MAXT 32
#else
#define MAXT 16
#endif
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
    int Cpu;                             /* KeGetCurrentProcessorNumber's answer (record 0112) */
} SIM_THREAD;

static pthread_mutex_t big = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t controller = PTHREAD_COND_INITIALIZER;
static SIM_THREAD thr[MAXT];
static int nthr, cur = -1, finished;
static __thread int me = -1;
static ULONGLONG now;
static int failMap;                          /* a mapping fails where its MDL allows it */
static unsigned legacyMaps, safeMaps, mapPriority;
static PMDL lastSafeMdl;
static KSYSTEM_TIME tickCount;               /* now in ticks of 100000 units */
static unsigned long long rng;
static unsigned preemptPercent, dpcCount;
static PKTIMER timers;
static PKDPC dpcHead, dpcTail;
static PKDPC heldDpc;
static BOOLEAN dpcWaiting;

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
    int own = (int)(ULONG_PTR)arg;
    for (;;) {
        PKDPC d;
        while (!dpcHead) { thr[me].State = T_DPCIDLE; block(); }
        d = dpcHead;
        dpcHead = d->Next;
        if (!dpcHead) dpcTail = NULL;
        d->Next = NULL;
        d->Inserted = 0;
        thr[me].Irql = DISPATCH_LEVEL;
        /* NT runs an untargeted DPC on the processor that queued it. */
        thr[me].Cpu = d->Target >= 0 ? d->Target : d->Origin;
        (void)own;
        if (d == heldDpc) {
            dpcWaiting = TRUE;
            while (d == heldDpc) kern_stall(1);
            dpcWaiting = FALSE;
        }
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
    for (i = 0; i < dpcCount; ++i) spawn(dpcProcessor, (void *)(ULONG_PTR)i, "dpc", 1);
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

void kern_hold_dpc(PKDPC dpc) { heldDpc = dpc; }
BOOLEAN kern_dpc_waiting(void) { return dpcWaiting; }

int kern_done(int thread) { return thr[thread].State == T_DONE; }
unsigned kern_legacy_maps(void) { return legacyMaps; }
unsigned kern_safe_maps(void) { return safeMaps; }
unsigned kern_map_priority(void) { return mapPriority; }
PMDL kern_last_safe_mdl(void) { return lastSafeMdl; }

static int xaddAvailable = 1;
static unsigned cpuProbes, irqSaves, irqRestores;
static unsigned long irqFlags = 0x202;

void kern_interlock_cpu(int hasXadd, unsigned count)
{
    xaddAvailable = hasXadd;
    processors = (CCHAR)count;
}

unsigned kern_interlock_probes(void) { return cpuProbes; }
unsigned kern_interlock_saves(void) { return irqSaves; }
unsigned kern_interlock_restores(void) { return irqRestores; }
int WkCcHasXadd(void) { ++cpuProbes; return xaddAvailable; }

unsigned long WkCcSaveDisable(void)
{
    unsigned long old = irqFlags;
    irqFlags &= ~0x200UL;
    ++irqSaves;
    return old;
}

void WkCcRestore(unsigned long flags)
{
    if (irqFlags & 0x200) kern_fail("interrupts were enabled in an interlocked update");
    ++irqRestores;
    irqFlags = flags;
}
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

static void (*lockHook)(void);
void kern_lock_hook(void (*fn)(void)) { lockHook = fn; }

VOID KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    if (lockHook && thr[me].Irql == PASSIVE_LEVEL) lockHook();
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

/* A fake line and the interrupt object's execution lock. The test feeds
 * the provider's translated values via the start IRP, then fires the line. */
static struct _KINTERRUPT {
    PKSERVICE_ROUTINE Service;
    PVOID Context;
    KSPIN_LOCK Lock;
    KIRQL Level;
    BOOLEAN Connected;
} pciInterrupt;
static ULONG pciIrqVector, irqConnects, irqDisconnects, irqSynchronizes;
static KAFFINITY pciIrqAffinity;
static KIRQL pciIrqLevel;
static BOOLEAN pciIrqShared, pciIrqFireOnConnect, pciIrqFireOnDisconnect;
static const BOOLEAN *pciIrqAsyncEntry;
static KINTERRUPT_MODE pciIrqMode;
static NTSTATUS pciIrqStatus;

void kern_irq_expect(ULONG vector, KIRQL level, KAFFINITY affinity, BOOLEAN shared, KINTERRUPT_MODE mode)
{
    pciIrqVector = vector;
    pciIrqLevel = level;
    pciIrqAffinity = affinity;
    pciIrqShared = shared;
    pciIrqMode = mode;
}

void kern_irq_status(NTSTATUS status) { pciIrqStatus = status; }
void kern_irq_fire_on_connect(void) { pciIrqFireOnConnect = TRUE; }
void kern_irq_fire_on_disconnect(void) { pciIrqFireOnDisconnect = TRUE; }
static void fireInterrupt(void *unused)
{
    (void)unused;
    while (!kern_irq_connected()) kern_stall(1);
    KCHECK(kern_irq_fire());
}

int kern_irq_fire_async_on_connect(const BOOLEAN *entered)
{
    pciIrqAsyncEntry = entered;
    return kern_spawn(fireInterrupt, NULL, "ISR during connect");
}

unsigned kern_irq_connects(void) { return irqConnects; }
unsigned kern_irq_disconnects(void) { return irqDisconnects; }
unsigned kern_irq_synchronizes(void) { return irqSynchronizes; }
BOOLEAN kern_irq_connected(void) { return pciInterrupt.Connected; }

NTSTATUS IoConnectInterrupt(PKINTERRUPT *result, PKSERVICE_ROUTINE service, PVOID context, PKSPIN_LOCK lock,
    ULONG vector, KIRQL level, KIRQL synchronize, KINTERRUPT_MODE mode, BOOLEAN shared,
    KAFFINITY affinity, BOOLEAN floatingSave)
{
    (void)lock;
    KCHECK(kern_irql() == PASSIVE_LEVEL && !kern_locks());
    KCHECK(!pciInterrupt.Connected && service && result && !floatingSave);
    KCHECK(vector == pciIrqVector && level == pciIrqLevel && synchronize == level);
    KCHECK(affinity == pciIrqAffinity && shared == pciIrqShared && mode == pciIrqMode);
    ++irqConnects;
    if (!NT_SUCCESS(pciIrqStatus) && !pciIrqFireOnConnect && !pciIrqAsyncEntry) return pciIrqStatus;
    pciInterrupt.Service = service;
    pciInterrupt.Context = context;
    pciInterrupt.Level = level;
    pciInterrupt.Connected = TRUE;
    *result = &pciInterrupt;
    if (pciIrqAsyncEntry) {
        while (!*pciIrqAsyncEntry) kern_stall(1);
        pciIrqAsyncEntry = NULL;
    }
    if (pciIrqFireOnConnect) {
        pciIrqFireOnConnect = FALSE;
        KCHECK(kern_irq_fire());
    }
    if (!NT_SUCCESS(pciIrqStatus)) {
        pciInterrupt.Connected = FALSE;
        *result = NULL;
        return pciIrqStatus;
    }
    kern_point();
    return STATUS_SUCCESS;
}

VOID IoDisconnectInterrupt(PKINTERRUPT object)
{
    KIRQL old;
    KCHECK(kern_irql() == PASSIVE_LEVEL && !kern_locks());
    KCHECK(object == &pciInterrupt && object->Connected);
    if (pciIrqFireOnDisconnect) {
        /* A device sharing the line interrupts before the disconnect. */
        pciIrqFireOnDisconnect = FALSE;
        (void)kern_irq_fire();
    }
    KeRaiseIrql(object->Level, &old);
    take(&object->Lock);
    object->Connected = FALSE;
    ++irqDisconnects;
    give(&object->Lock);
    KeLowerIrql(old);
}

/* Ordinary spin locks may be held (the host's order: adapter lock, then the
 * interrupt lock), at DISPATCH_LEVEL at most. A one-shot hook runs once the
 * interrupt lock is released, before the caller goes on. */
static void (*afterSync)(void);
void kern_irq_after_sync(void (*fn)(void)) { afterSync = fn; }

BOOLEAN KeSynchronizeExecution(PKINTERRUPT object, PKSYNCHRONIZE_ROUTINE routine, PVOID context)
{
    KIRQL old;
    BOOLEAN result;
    void (*hook)(void);
    KCHECK(object == &pciInterrupt && object->Connected && kern_irql() <= DISPATCH_LEVEL);
    KeRaiseIrql(object->Level, &old);
    take(&object->Lock);
    KCHECK(object->Connected);
    ++irqSynchronizes;
    result = routine(context);
    give(&object->Lock);
    KeLowerIrql(old);
    hook = afterSync;
    afterSync = NULL;
    if (hook) hook();
    return result;
}

BOOLEAN kern_irq_fire(void)
{
    KIRQL old;
    BOOLEAN recognized = FALSE;
    if (!pciInterrupt.Connected) return FALSE;
    KeRaiseIrql(pciInterrupt.Level, &old);
    take(&pciInterrupt.Lock);
    if (pciInterrupt.Connected) recognized = pciInterrupt.Service(&pciInterrupt, pciInterrupt.Context);
    give(&pciInterrupt.Lock);
    KeLowerIrql(old);
    return recognized;
}

/* ------------------------------------------------------------ DPCs, timers, events */

VOID KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
    dpc->Next = NULL;
    dpc->Inserted = 0;
    dpc->Target = -1;
}

static void insertDpc(PKDPC dpc, PVOID a1, PVOID a2)
{
    if (dpc->Inserted) return;
    dpc->Inserted = 1;
    dpc->Origin = me >= 0 ? thr[me].Cpu : 0;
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

/* Record 0112: a stall lets the other processors run (a spinning waiter). */
VOID KeStallExecutionProcessor(ULONG microseconds)
{
    (void)microseconds;
    kern_stall(1);
}

/* Record 0112: a queued DPC taken out before a processor runs it. A DPC held
 * between its dequeue and its routine answers TRUE without being removed, as
 * on 2000, XP and 2003, where the answer is the queue pointer read before the
 * lock (record 0118). */
static unsigned removeQueueCalls;
unsigned kern_remove_queue_calls(void) { return removeQueueCalls; }
BOOLEAN KeRemoveQueueDpc(PKDPC dpc)
{
    PKDPC *p;
    ++removeQueueCalls;
    if (dpc == heldDpc && dpcWaiting) {
        kern_point();
        return TRUE;
    }
    if (!dpc->Inserted) return FALSE;
    for (p = &dpcHead; *p && *p != dpc; p = &(*p)->Next) ;
    KCHECK(*p == dpc);                    /* inserted means queued here */
    *p = dpc->Next;
    dpcTail = NULL;
    for (p = &dpcHead; *p; p = &(*p)->Next) dpcTail = *p;
    dpc->Next = NULL;
    dpc->Inserted = 0;
    kern_point();
    return TRUE;
}

/* The routines a hosted image looks up (record 0112): the processor, a DPC's
 * target and the thread's affinity; each can be absent, as on NT 3.50. */
static unsigned routinesAbsent;
static unsigned affinitySets, affinityReverts;
static int affinityStuck = -1;
void kern_routines_absent(unsigned mask) { routinesAbsent = mask; }
void kern_affinity_stuck(int cpu) { affinityStuck = cpu; }
unsigned kern_affinity_sets(void) { return affinitySets; }
unsigned kern_affinity_reverts(void) { return affinityReverts; }
int kern_cpu(void) { return thr[me].Cpu; }
void kern_set_cpu(int cpu) { thr[me].Cpu = cpu; }

static ULONG NTAPI kernCurrentProcessor(VOID) { return (ULONG)thr[me].Cpu; }
ULONG KeGetCurrentProcessorNumber(VOID) { return (ULONG)thr[me].Cpu; }
KAFFINITY KeQueryActiveProcessors(VOID) { return ((KAFFINITY)1 << processors) - 1; }
static VOID NTAPI kernTargetDpc(PKDPC dpc, CCHAR number) { dpc->Target = number; }
static VOID NTAPI kernSetAffinity(KAFFINITY mask)
{
    int i;
    KCHECK(kern_irql() == PASSIVE_LEVEL && mask);
    ++affinitySets;
    for (i = 0; !(mask & (1UL << i)); ++i) ;
    thr[me].Cpu = affinityStuck >= 0 ? affinityStuck : i;
}
static VOID NTAPI kernRevertAffinity(VOID) { ++affinityReverts; thr[me].Cpu = 0; }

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

/* A work item runs on a processor of its own, at PASSIVE_LEVEL. The
 * simulated processors run one at a time, so the count needs no lock. */
static int workPending;

static void workRunner(void *arg)
{
    PWORK_QUEUE_ITEM item = arg;
    item->WorkerRoutine(item->Parameter);
    --workPending;
}

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    (void)type;
    ++workPending;
    kern_spawn(workRunner, item, "work item");
}

int kern_work_pending(void) { return workPending; }

/* The system time: a fixed base plus the test kernel's clock, in 100
 * nanosecond units as the real call gives it. */
VOID KeQuerySystemTime(PLARGE_INTEGER time)
{
    time->QuadPart = (LONGLONG)(0x01D0000000000000ULL + now);
}

/* The DMA provider tracks ownership separately from the NDIS host. */
typedef struct {
    DMA_ADAPTER Adapter;
    PVOID Channel;
    ULONG Outstanding;
    BOOLEAN Master;
} KERN_DMA;

typedef struct {
    PVOID Allocation;
    PHYSICAL_ADDRESS Physical;
    ULONG Bytes;
    BOOLEAN Cached;
} KERN_COMMON;

typedef struct {
    KERN_DMA *Owner;
    ULONG Pages;
} KERN_MAP;

unsigned kern_dma_fault, kern_dma_refuse_after, kern_dma_count;
unsigned kern_dma_events[256];
DEVICE_DESCRIPTION kern_dma_description;
ULONG kern_dma_bytes;
BOOLEAN kern_dma_cached, kern_dma_write;

static void dmaEvent(unsigned event)
{
    KCHECK(kern_dma_count < sizeof(kern_dma_events) / sizeof(kern_dma_events[0]));
    kern_dma_events[kern_dma_count++] = event;
}

/* The adapter whose list operation is running its execution routine inline:
 * the adapter must not be put back while that operation is on the stack. */
static PDMA_ADAPTER inProvider;
static KERN_DMA *lastBuilt, *abandonedBuild;
static BOOLEAN abandonedDirect;

void kern_dma_mark_abandoned(BOOLEAN direct)
{
    KCHECK(!abandonedBuild && lastBuilt && lastBuilt->Outstanding == 1);
    abandonedBuild = lastBuilt;
    abandonedDirect = direct;
}

int kern_dma_reap_abandoned(void)
{
    if (!abandonedBuild) return 0;
    KCHECK(!abandonedDirect && abandonedBuild->Outstanding == 1);
    ExFreePool(abandonedBuild);
    abandonedBuild = NULL;
    return 1;
}

static VOID NTAPI kernDmaPut(PDMA_ADAPTER dma)
{
    KERN_DMA *d = (KERN_DMA *)dma;
    if (d == abandonedBuild) {
        /* The direct provider owns no per-list resources. The HAL does. */
        KCHECK(abandonedDirect && d->Outstanding == 1);
        abandonedBuild = NULL;
    } else KCHECK(!d->Outstanding);
    KCHECK(!d->Channel);
    KCHECK(dma != inProvider);
    dmaEvent(KD_PUT);
    ExFreePool(d);
}

static unsigned distinctPhysical;
void kern_dma_distinct_physical(int on) { distinctPhysical = on ? 1 : 0; }

static PVOID NTAPI kernDmaCommon(PDMA_ADAPTER dma, ULONG bytes, PHYSICAL_ADDRESS *physical, BOOLEAN cached)
{
    KERN_COMMON *record;
    PUCHAR allocation, va;
    KCHECK(kern_irql() == PASSIVE_LEVEL && bytes && !(bytes & (PAGE_SIZE - 1)));
    if (kern_dma_fault & KD_REFUSE_COMMON) return NULL;
    record = ExAllocatePoolWithTag(NonPagedPool, sizeof(*record), 0);
    if (!record) return NULL;
    allocation = ExAllocatePoolWithTag(NonPagedPool, bytes + 2 * PAGE_SIZE, 0);
    if (!allocation) { ExFreePool(record); return NULL; }
    va = (PUCHAR)(((ULONG_PTR)allocation + 2 * PAGE_SIZE - 1) & ~((ULONG_PTR)PAGE_SIZE - 1));
    ((KERN_COMMON **)va)[-1] = record;
    record->Allocation = allocation;
    record->Bytes = kern_dma_bytes = bytes;
    record->Cached = kern_dma_cached = cached;
    record->Physical.QuadPart = kern_dma_fault & KD_ABOVE_LIMIT ? 0x100000000ULL : 0x200000;
    if (distinctPhysical) record->Physical.QuadPart += (ULONGLONG)distinctPhysical++ * 0x100000;
    *physical = record->Physical;
    memset(va, 0xa5, bytes);
    ++((KERN_DMA *)dma)->Outstanding;
    dmaEvent(KD_ALLOC_COMMON);
    return va + !!(kern_dma_fault & KD_UNALIGNED);
}

static VOID NTAPI kernDmaFreeCommon(PDMA_ADAPTER dma, ULONG bytes, PHYSICAL_ADDRESS physical, PVOID va, BOOLEAN cached)
{
    PUCHAR page = (PUCHAR)((ULONG_PTR)va & ~((ULONG_PTR)PAGE_SIZE - 1));
    KERN_COMMON *record = ((KERN_COMMON **)page)[-1];
    KCHECK(kern_irql() == PASSIVE_LEVEL && bytes == record->Bytes && cached == record->Cached);
    KCHECK(physical.QuadPart == record->Physical.QuadPart);
    --((KERN_DMA *)dma)->Outstanding;
    dmaEvent(KD_FREE_COMMON);
    ExFreePool(record->Allocation);
    ExFreePool(record);
}

static NTSTATUS NTAPI kernDmaGrant(PDMA_ADAPTER dma, PDEVICE_OBJECT dev, ULONG pages,
                                  PDRIVER_CONTROL callback, PVOID context)
{
    KERN_DMA *d = (KERN_DMA *)dma;
    KERN_MAP *map;
    IO_ALLOCATION_ACTION action;
    KCHECK(kern_irql() == DISPATCH_LEVEL && dev && pages && !d->Channel);
    if ((kern_dma_fault & KD_REFUSE_GRANT) && !kern_dma_refuse_after) return STATUS_INSUFFICIENT_RESOURCES;
    if (kern_dma_refuse_after) --kern_dma_refuse_after;
    map = ExAllocatePoolWithTag(NonPagedPool, sizeof(*map), 0);
    if (!map) return STATUS_INSUFFICIENT_RESOURCES;
    map->Owner = d;
    map->Pages = pages;
    ++d->Outstanding;
    dmaEvent(KD_GRANT);
    action = callback(dev, NULL, map, context);
    if (d->Master) KCHECK(action == DeallocateObjectKeepRegisters);
    else {
        KCHECK(action == KeepObject);
        d->Channel = map;
    }
    return STATUS_SUCCESS;
}

static VOID NTAPI kernDmaFreeMap(PDMA_ADAPTER dma, PVOID base, ULONG pages)
{
    KERN_MAP *map = base;
    KCHECK(kern_irql() == DISPATCH_LEVEL && map && map->Owner == (KERN_DMA *)dma && map->Pages == pages);
    --map->Owner->Outstanding;
    dmaEvent(KD_FREE_MAP);
    ExFreePool(map);
}

static VOID NTAPI kernDmaFreeChannel(PDMA_ADAPTER dma)
{
    KERN_DMA *d = (KERN_DMA *)dma;
    KERN_MAP *map = d->Channel;
    KCHECK(!d->Master && map);
    d->Channel = NULL;
    --d->Outstanding;
    dmaEvent(KD_FREE_CHANNEL);
    ExFreePool(map);
}

static PHYSICAL_ADDRESS NTAPI kernDmaMap(PDMA_ADAPTER dma, PMDL mdl, PVOID base, PVOID va, PULONG n, BOOLEAN write)
{
    KERN_MAP *map = base;
    ULONG offset = (ULONG)((PUCHAR)va - (PUCHAR)MmGetMdlVirtualAddress(mdl));
    ULONG part = PAGE_SIZE - ((ULONG_PTR)va & (PAGE_SIZE - 1));
    PHYSICAL_ADDRESS physical;
    KCHECK(kern_irql() == DISPATCH_LEVEL && map && map->Owner == (KERN_DMA *)dma && *n);
    KCHECK(offset < MmGetMdlByteCount(mdl) && *n <= MmGetMdlByteCount(mdl) - offset);
    if (*n > part) *n = part;
    if (kern_dma_fault & KD_REFUSE_MAP) *n = 0;
    physical.QuadPart = kern_dma_fault & KD_ABOVE_LIMIT ? 0x100000000ULL : 0x500000 + offset;
    kern_dma_write = write;
    dmaEvent(KD_MAP);
    return physical;
}

static BOOLEAN NTAPI kernDmaFlush(PDMA_ADAPTER dma, PMDL mdl, PVOID base, PVOID va, ULONG n, BOOLEAN write)
{
    KERN_MAP *map = base;
    ULONG offset = (ULONG)((PUCHAR)va - (PUCHAR)MmGetMdlVirtualAddress(mdl));
    KCHECK(kern_irql() == DISPATCH_LEVEL && map && map->Owner == (KERN_DMA *)dma);
    KCHECK(n && offset < MmGetMdlByteCount(mdl) && n <= MmGetMdlByteCount(mdl) - offset);
    KCHECK(n <= PAGE_SIZE - ((ULONG_PTR)va & (PAGE_SIZE - 1)));
    kern_dma_write = write;
    dmaEvent(KD_FLUSH);
    return !(kern_dma_fault & KD_REFUSE_FLUSH);
}

static ULONG NTAPI kernDmaAlignment(PDMA_ADAPTER dma)
{
    (void)dma;
    return 32;
}

static ULONG NTAPI kernDmaCounter(PDMA_ADAPTER dma)
{
    KCHECK(((KERN_DMA *)dma)->Channel);
    return 17;
}

#define KD_ALLOCATED_LIST 0x4c444b57UL   /* a list this provider allocated */
BOOLEAN kern_dma_layer;
ULONG kern_dma_length;
PVOID kern_dma_va;

static ULONG chainBytes(PMDL mdl)
{
    ULONG bytes = 0;
    for (; mdl; mdl = mdl->Next) bytes += MmGetMdlByteCount(mdl);
    return bytes;
}

/* KD_DEFER: the provider returns before its execution routine runs, as a
 * HAL short of map registers may; the test runs it later. */
static struct { PDRIVER_LIST_CONTROL Done; PDEVICE_OBJECT Device; PSCATTER_GATHER_LIST List; PVOID Context; } deferred;

static NTSTATUS deliverList(PDMA_ADAPTER dma, PDRIVER_LIST_CONTROL done, PDEVICE_OBJECT dev,
    PSCATTER_GATHER_LIST list, PVOID context)
{
    PDMA_ADAPTER outer = inProvider;
    if (kern_dma_fault & KD_DEFER) {
        KCHECK(!deferred.Done);
        deferred.Done = done;
        deferred.Device = dev;
        deferred.List = list;
        deferred.Context = context;
        return STATUS_SUCCESS;
    }
    inProvider = dma;
    done(dev, NULL, list, context);
    inProvider = outer;
    return STATUS_SUCCESS;
}

int kern_dma_run_deferred(void)
{
    KIRQL old;
    PDRIVER_LIST_CONTROL done = deferred.Done;
    if (!done) return 0;
    deferred.Done = NULL;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    done(deferred.Device, NULL, deferred.List, deferred.Context);
    KeLowerIrql(old);
    return 1;
}

static void fillList(PSCATTER_GATHER_LIST list, ULONG length)
{
    list->NumberOfElements = length > 1 ? 2 : 1;
    list->Elements[0].Address.QuadPart = 0x600000;
    list->Elements[0].Length = length > 1 ? length / 2 : length;
    list->Elements[1].Address.QuadPart = kern_dma_fault & KD_ABOVE_LIMIT ? 0x100000000ULL : 0x700000;
    list->Elements[1].Length = length - list->Elements[0].Length;
}

static NTSTATUS NTAPI kernDmaScatter(PDMA_ADAPTER dma, PDEVICE_OBJECT dev, PMDL mdl, PVOID va,
                                    ULONG length, PDRIVER_LIST_CONTROL done, PVOID context, BOOLEAN write)
{
    PSCATTER_GATHER_LIST list;
    KCHECK(kern_irql() == DISPATCH_LEVEL && ((KERN_DMA *)dma)->Master);
    if (kern_dma_layer) KCHECK(va == MmGetMdlVirtualAddress(mdl) && length && length <= chainBytes(mdl));
    else KCHECK(length == MmGetMdlByteCount(mdl) && va == MmGetMdlVirtualAddress(mdl) && write);
    kern_dma_write = write;
    kern_dma_length = length;
    kern_dma_va = va;
    if (kern_dma_fault & KD_REFUSE_SCATTER) return STATUS_INSUFFICIENT_RESOURCES;
    list = ExAllocatePoolWithTag(NonPagedPool, sizeof(*list) + sizeof(list->Elements[0]), 0);
    if (!list) return STATUS_INSUFFICIENT_RESOURCES;
    fillList(list, length);
    list->Reserved = KD_ALLOCATED_LIST;
    ++((KERN_DMA *)dma)->Outstanding;
    dmaEvent(KD_GET_SCATTER);
    return deliverList(dma, done, dev, list, context);
}

static NTSTATUS NTAPI kernDmaCalculate(PDMA_ADAPTER dma, PMDL mdl, PVOID va, ULONG length, PULONG size, PULONG registers)
{
    (void)dma; (void)va;
    KCHECK(!mdl || length <= chainBytes(mdl));
    if (kern_dma_fault & KD_REFUSE_CALCULATE) return STATUS_INSUFFICIENT_RESOURCES;
    *size = (ULONG)(offsetof(SCATTER_GATHER_LIST, Elements) + 2 * sizeof(SCATTER_GATHER_ELEMENT));
    if (registers) *registers = 2;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI kernDmaBuild(PDMA_ADAPTER dma, PDEVICE_OBJECT dev, PMDL mdl, PVOID va, ULONG length,
    PDRIVER_LIST_CONTROL done, PVOID context, BOOLEAN write, PVOID buffer, ULONG size)
{
    PSCATTER_GATHER_LIST list = buffer;
    ULONG_PTR offset = (ULONG_PTR)va - (ULONG_PTR)MmGetMdlVirtualAddress(mdl);
    KCHECK(kern_irql() == DISPATCH_LEVEL && ((KERN_DMA *)dma)->Master);
    KCHECK(offset < MmGetMdlByteCount(mdl) && length && length <= chainBytes(mdl) - offset);
    if (kern_dma_fault & KD_REFUSE_SCATTER) return STATUS_INSUFFICIENT_RESOURCES;
    kern_dma_write = write;
    kern_dma_length = length;
    kern_dma_va = va;
    if (size < offsetof(SCATTER_GATHER_LIST, Elements) + 2 * sizeof(SCATTER_GATHER_ELEMENT)) return STATUS_BUFFER_TOO_SMALL;
    fillList(list, length);
    list->Reserved = 0;
    lastBuilt = (KERN_DMA *)dma;
    ++lastBuilt->Outstanding;
    dmaEvent(KD_BUILD_SCATTER);
    return deliverList(dma, done, dev, list, context);
}

static VOID NTAPI kernDmaPutScatter(PDMA_ADAPTER dma, PSCATTER_GATHER_LIST list, BOOLEAN write)
{
    KCHECK((write || kern_dma_layer) && list->NumberOfElements && ((KERN_DMA *)dma)->Outstanding);
    if (kern_dma_layer) KCHECK(write == kern_dma_write);
    --((KERN_DMA *)dma)->Outstanding;
    dmaEvent(KD_PUT_SCATTER);
    if (list->Reserved == KD_ALLOCATED_LIST) ExFreePool(list);
}

PDMA_ADAPTER IoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description, PULONG registers)
{
    static DMA_OPERATIONS ops = {
        sizeof(DMA_OPERATIONS), kernDmaPut, kernDmaCommon, kernDmaFreeCommon, kernDmaGrant,
        kernDmaFlush, kernDmaFreeChannel, kernDmaFreeMap, kernDmaMap, kernDmaAlignment,
        kernDmaCounter, kernDmaScatter, kernDmaPutScatter, kernDmaCalculate, kernDmaBuild
    };
    KERN_DMA *d;
    /* Version 2 (record 0118, route C) or the version of the 2000 DDK;
     * KD_REFUSE_V2 refuses version 2 as the 2000 HAL does. */
    KCHECK(pdo && kern_irql() == PASSIVE_LEVEL &&
        (description->Version == DEVICE_DESCRIPTION_VERSION || description->Version == 2));
    kern_dma_description = *description;
    if (description->Version == 2 && (kern_dma_fault & KD_REFUSE_V2)) return NULL;
    if ((kern_dma_fault & KD_REFUSE_ADAPTER) || (!description->Master && (kern_dma_fault & KD_NO_SLAVE)))
        return NULL;
    d = ExAllocatePoolWithTag(NonPagedPool, sizeof(*d), 0);
    if (!d) return NULL;
    memset(d, 0, sizeof(*d));
    d->Adapter.Version = 1;
    d->Adapter.Size = sizeof(DMA_ADAPTER);
    d->Adapter.DmaOperations = &ops;
    ops.GetScatterGatherList = kern_dma_fault & KD_NO_SCATTER ? NULL : kernDmaScatter;
    /* Record 0112: version 2 operations unless the test asks for a version 1 provider. */
    ops.Size = kern_dma_fault & KD_NO_BUILD ? (ULONG)offsetof(DMA_OPERATIONS, CalculateScatterGatherList) :
        (ULONG)sizeof(DMA_OPERATIONS);
    /* KD_NULL_BUILD: the full size with the later operations NULL, as the
     * Windows 95 provider's table is under MinGW-w64's header. */
    ops.CalculateScatterGatherList = kern_dma_fault & KD_NULL_BUILD ? NULL : kernDmaCalculate;
    ops.BuildScatterGatherList = kern_dma_fault & KD_NULL_BUILD ? NULL : kernDmaBuild;
    d->Master = description->Master;
    *registers = kern_dma_fault & KD_FEW_REGISTERS ? 1 : 32;
    return &d->Adapter;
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

static int failMdl;
void kern_fail_mdl(void) { failMdl = 1; }

static int failMdlProbe;

void kern_mdl_probe_fails(int fail) { failMdlProbe = fail; }

BOOLEAN Wk6TestProbeLockedPages(PVOID routine, PMDL mdl)
{
    if (failMdlProbe) return FALSE;
    ((VOID (NTAPI *)(PMDL, KPROCESSOR_MODE, int))routine)(mdl, 1, 2);
    return TRUE;
}

static PVOID (*systemLookup)(const char *);

void kern_system_lookup(PVOID (*lookup)(const char *)) { systemLookup = lookup; }

static int errorLogNt;
static PVOID errorLogAllocate, errorLogWrite;

void kern_error_log_provider(int nt, PVOID allocate, PVOID write)
{
    errorLogNt = nt;
    errorLogAllocate = allocate;
    errorLogWrite = write;
}

/* Asked only at PASSIVE_LEVEL, for every name: the error log pair and
 * PsGetVersion as the provider set them, then the routines of record 0112
 * (each absent by its bit). */
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    static const WCHAR version[] = L"PsGetVersion";
    static const WCHAR allocate[] = L"IoAllocateErrorLogEntry";
    static const WCHAR write[] = L"IoWriteErrorLogEntry";
    static const struct { const char *Name; PVOID Routine; unsigned Bit; } routines[] = {
        { "KeGetCurrentProcessorNumber", (PVOID)kernCurrentProcessor, KR_PROCESSOR },
        { "KeSetTargetProcessorDpc", (PVOID)kernTargetDpc, KR_TARGET },
        { "KeSetSystemAffinityThread", (PVOID)kernSetAffinity, KR_AFFINITY },
        { "KeRevertToUserAffinityThread", (PVOID)kernRevertAffinity, KR_AFFINITY },
    };
    char text[64];
    unsigned i;
    KCHECK(kern_irql() == PASSIVE_LEVEL && name && name->Length / 2 < sizeof(text));
    if (errorLogNt && name->Length == sizeof(version) - sizeof(WCHAR) &&
        !memcmp(name->Buffer, version, name->Length)) return &errorLogNt;
    if (name->Length == sizeof(allocate) - sizeof(WCHAR) && !memcmp(name->Buffer, allocate, name->Length))
        return errorLogAllocate;
    if (name->Length == sizeof(write) - sizeof(WCHAR) && !memcmp(name->Buffer, write, name->Length))
        return errorLogWrite;
    for (i = 0; i < name->Length / 2u; ++i) text[i] = (char)name->Buffer[i];
    text[i] = 0;
    for (i = 0; i < sizeof(routines) / sizeof(routines[0]); ++i)
        if (!strcmp(text, routines[i].Name)) return routinesAbsent & routines[i].Bit ? NULL : routines[i].Routine;
    return systemLookup ? systemLookup(text) : NULL;
}

PMDL IoAllocateMdl(PVOID va, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    PMDL m;
    (void)secondary; (void)charge; (void)irp;
    kern_point();
    if (failMdl) { failMdl = 0; return NULL; }
    m = allocate(sizeof(MDL), KM_MDL);
    memset(m, 0, sizeof(*m));
    m->StartVa = (PVOID)((ULONG_PTR)va & ~((ULONG_PTR)PAGE_SIZE - 1));
    m->ByteOffset = (ULONG)((ULONG_PTR)va & (PAGE_SIZE - 1));
    m->ByteCount = length;
    return m;
}

static void (*mdlFreeHook)(PMDL);

void kern_mdl_free_hook(void (*hook)(PMDL)) { mdlFreeHook = hook; }

VOID IoFreeMdl(PMDL mdl)
{
    if (mdlFreeHook) mdlFreeHook(mdl);
    release(mdl, KM_MDL);
}

VOID MmBuildMdlForNonPagedPool(PMDL mdl)
{
    mdl->MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
    mdl->MappedSystemVa = MmGetMdlVirtualAddress(mdl);
}

PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    (void)mode;
    ++legacyMaps;
    if (failMap && (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL)) return NULL;
    return MmGetMdlVirtualAddress(mdl);
}

PVOID MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG bugCheck, ULONG priority)
{
    if (mode != KernelMode || cache != MmCached || base || bugCheck)
        kern_fail("unexpected safe mapper arguments");
    ++safeMaps;
    lastSafeMdl = mdl;
    mapPriority = (unsigned)priority;
    return failMap ? NULL : MmGetMdlVirtualAddress(mdl);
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
typedef struct { VALUE *Values; unsigned Seen[32]; unsigned Invalidated; char Subkeys[8][64];
    BOOLEAN Pci;
    ULONG Bus, Address;
    WCHAR DriverKey[64];                 /* DevicePropertyDriverKeyName, "" for none */
} PDO_EXTENSION;
typedef struct { PDEVICE_OBJECT Device; char Name[64]; } NAMED;
static NAMED named[8];
static int failDevice;
static int reportHold;                  /* kern_delete_report_hold */
static PVOID heldToken;
static PDEVICE_OBJECT reusable;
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
    if (!name && reusable) {
        d = reusable;
        reusable = NULL;
    } else {
        d = allocate(sizeof(*d), KM_DEVICE);
    }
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

/* WDMHOST.SYS's deletion, when a test asks for it (kern_delete_report): a
 * device with one attached above waits for that one to detach, and the NDIS
 * host's token, asked before the kernel's deletion, is reported after it, as
 * hbus.c does. */
static PVOID (*deleteAsk)(PDEVICE_OBJECT);
static void (*deleteReport)(PVOID);
static PDEVICE_OBJECT deferredDeletes[8];
static unsigned deletesReported;

void kern_delete_report(PVOID (*ask)(PDEVICE_OBJECT), void (*fn)(PVOID))
{
    deleteAsk = ask;
    deleteReport = fn;
}
unsigned kern_deletes_reported(void) { return deletesReported; }

void kern_delete_report_hold(int on) { reportHold = on; }

void kern_delete_report_release(void)
{
    PVOID token = heldToken;
    KCHECK(token != NULL);
    heldToken = NULL;
    ++deletesReported;
    deleteReport(token);
}

int kern_delete_waiting(PDEVICE_OBJECT device)
{
    unsigned i;
    for (i = 0; i < 8; ++i) if (deferredDeletes[i] == device) return 1;
    return 0;
}

/* Devices a test holds as a file does: deleted (name gone, deletion
 * reported) but their memory kept until the test lets go. */
static PDEVICE_OBJECT heldDevices[8];
static BOOLEAN heldDeleted[8];

static void freeDevice(PDEVICE_OBJECT device)
{
    if (device->DeviceExtension) release(device->DeviceExtension, KM_DEVICE);
    release(device, KM_DEVICE);
}

void kern_device_hold(PDEVICE_OBJECT device)
{
    unsigned i;
    for (i = 0; i < 8 && heldDevices[i]; ++i) ;
    KCHECK(i < 8);
    heldDevices[i] = device;
    heldDeleted[i] = FALSE;
}

void kern_device_release(PDEVICE_OBJECT device)
{
    unsigned i;
    for (i = 0; i < 8 && heldDevices[i] != device; ++i) ;
    KCHECK(i < 8);
    heldDevices[i] = NULL;
    if (heldDeleted[i]) freeDevice(device);
}

static void deleteNow(PDEVICE_OBJECT device)
{
    unsigned i;
    PVOID token = deleteReport && deleteAsk ? deleteAsk(device) : NULL;
    for (i = 0; i < 8; ++i) if (named[i].Device == device) named[i].Device = NULL;
    /* As hbus.c: the kernel's deletion first, then the report. */
    for (i = 0; i < 8; ++i)
        if (heldDevices[i] == device) {
            heldDeleted[i] = TRUE;
            break;
        }
    if (i == 8) {
        if (reportHold && !reusable) {
            if (device->DeviceExtension) release(device->DeviceExtension, KM_DEVICE);
            reusable = device;
        } else {
            freeDevice(device);
        }
    }
    if (token && reportHold) {
        KCHECK(!heldToken);
        heldToken = token;
    } else if (token) {
        ++deletesReported;
        deleteReport(token);
    }
}

VOID IoDeleteDevice(PDEVICE_OBJECT device)
{
    unsigned i;
    kern_point();
    if (deleteReport && device->AttachedDevice) {
        for (i = 0; i < 8 && deferredDeletes[i]; ++i) ;
        KCHECK(i < 8);
        deferredDeletes[i] = device;
        return;
    }
    deleteNow(device);
}

PDEVICE_OBJECT kern_named(const char *name)
{
    unsigned i;
    for (i = 0; i < 8; ++i) if (named[i].Device && !strcmp(named[i].Name, name)) return named[i].Device;
    return NULL;
}

static PDEVICE_OBJECT *failedAttach;
static void (*onAttach)(PDEVICE_OBJECT);

void kern_fail_attach(PDEVICE_OBJECT *held) { failedAttach = held; }
void kern_on_attach(void (*action)(PDEVICE_OBJECT)) { onAttach = action; }

PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    if (failedAttach) {
        kern_device_hold(source);
        *failedAttach = source;
        failedAttach = NULL;
        return NULL;
    }
    while (target->AttachedDevice) target = target->AttachedDevice;
    target->AttachedDevice = source;
    source->StackSize = (CCHAR)(target->StackSize + 1);
    if (onAttach) {
        void (*action)(PDEVICE_OBJECT) = onAttach;
        onAttach = NULL;
        action(source);
    }
    kern_point();
    return target;
}

VOID IoDetachDevice(PDEVICE_OBJECT lower)
{
    unsigned i;
    lower->AttachedDevice = NULL;
    kern_point();
    for (i = 0; i < 8; ++i)
        if (deferredDeletes[i] == lower) {
            deferredDeletes[i] = NULL;
            deleteNow(lower);
            break;
        }
}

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

/* Record 0112: the PCI PDO's standard bus interface over the fake
 * configuration space; answered, not supported, or completed later. */
static int busInterfaceMode = KB_ANSWER;
static unsigned busReferences, busDereferences;
void kern_bus_interface(int mode) { busInterfaceMode = mode; }
unsigned kern_bus_references(void) { return busReferences; }
unsigned kern_bus_dereferences(void) { return busDereferences; }
static ULONG pciConfigRead(ULONG off, PVOID out, ULONG len, BOOLEAN write);
static VOID NTAPI busReference(PVOID context) { (void)context; ++busReferences; }
static VOID NTAPI busDereference(PVOID context) { (void)context; ++busDereferences; }
static ULONG NTAPI busGet(PVOID context, ULONG space, PVOID buffer, ULONG offset, ULONG length)
{
    (void)context;
    KCHECK(kern_irql() <= DISPATCH_LEVEL);
    return space == PCI_WHICHSPACE_CONFIG ? pciConfigRead(offset, buffer, length, FALSE) : 0;
}
static ULONG NTAPI busSet(PVOID context, ULONG space, PVOID buffer, ULONG offset, ULONG length)
{
    (void)context;
    KCHECK(kern_irql() <= DISPATCH_LEVEL);
    return space == PCI_WHICHSPACE_CONFIG ? pciConfigRead(offset, buffer, length, TRUE) : 0;
}

static void completeLater(void *arg)
{
    kern_sleep(1);
    IofCompleteRequest(arg, 0);
}

static NTSTATUS busDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PDO_EXTENSION *x = device->DeviceExtension;
    PIO_STACK_LOCATION sl = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
    if (sl->MajorFunction == IRP_MJ_PNP && sl->MinorFunction < 32) {
        ++x->Seen[sl->MinorFunction];
        if (sl->MinorFunction == IRP_MN_FILTER_RESOURCE_REQUIREMENTS)
            status = irp->IoStatus.Status;
        if (sl->MinorFunction == IRP_MN_QUERY_INTERFACE) {
            static const GUID standard = { 0x496b8280, 0x6f25, 0x11d0, { 0xbe, 0xaf, 0x08, 0x00, 0x2b, 0xe2, 0x09, 0x2f } };
            PBUS_INTERFACE_STANDARD b = (PBUS_INTERFACE_STANDARD)sl->Parameters.QueryInterface.Interface;
            status = irp->IoStatus.Status;
            if (x->Pci && busInterfaceMode != KB_REFUSE && !memcmp(sl->Parameters.QueryInterface.InterfaceType, &standard, sizeof(standard)) &&
                sl->Parameters.QueryInterface.Size >= sizeof(*b) && sl->Parameters.QueryInterface.Version == 1) {
                b->Size = sizeof(*b);
                b->Version = 1;
                b->Context = x;
                b->InterfaceReference = busReference;
                b->InterfaceDereference = busDereference;
                b->GetBusData = busGet;
                b->SetBusData = busSet;
                busReference(x);
                status = STATUS_SUCCESS;
            }
            if (busInterfaceMode == KB_PEND) {
                irp->IoStatus.Status = status;
                kern_spawn(completeLater, irp, "pnp-later");
                return STATUS_PENDING;
            }
        }
    }
    irp->IoStatus.Status = status;
    IofCompleteRequest(irp, 0);
    return status;
}

PIRP IoAllocateIrp(CCHAR stackSize, BOOLEAN charge)
{
    PIRP irp;
    (void)charge;
    KCHECK(stackSize > 0 && stackSize < 8);
    irp = allocate(sizeof(IRP), KM_DEVICE);
    memset(irp, 0, sizeof(*irp));
    irp->StackCount = stackSize;
    irp->CurrentLocation = (CCHAR)(stackSize + 1);
    irp->Current = &irp->Stack[(int)stackSize];
    return irp;
}

VOID IoFreeIrp(PIRP irp) { release(irp, KM_DEVICE); }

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

static NTSTATUS issueIrp(PDEVICE_OBJECT top, UCHAR major, UCHAR minor,
    PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    PIRP irp = calloc(1, sizeof(IRP));
    NTSTATUS s;
    irp->StackCount = top->StackSize;
    irp->CurrentLocation = (CCHAR)(irp->StackCount + 1);
    irp->Current = &irp->Stack[(int)irp->StackCount];
    irp->Stack[irp->StackCount - 1].MajorFunction = major;
    irp->Stack[irp->StackCount - 1].MinorFunction = minor;
    if (major == IRP_MJ_PNP && minor == IRP_MN_START_DEVICE) {
        irp->Stack[irp->StackCount - 1].Parameters.StartDevice.AllocatedResources = raw;
        irp->Stack[irp->StackCount - 1].Parameters.StartDevice.AllocatedResourcesTranslated = translated;
    }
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

NTSTATUS kern_irp(PDEVICE_OBJECT top, UCHAR major, UCHAR minor)
{
    return issueIrp(top, major, minor, NULL, NULL);
}

NTSTATUS kern_pci_start(PDEVICE_OBJECT top, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    return issueIrp(top, IRP_MJ_PNP, IRP_MN_START_DEVICE, raw, translated);
}

/* Fake PCI PDO and the HAL's bus-relative config space. */
static ULONG pciBus, pciSlot;
static UCHAR pciConfig[256];
static BOOLEAN pciEmpty, failPciMap;
static ULONG portValue[65536];
static ULONG_PTR lastPciPort;

ULONG_PTR kern_last_pci_port(void) { return lastPciPort; }

void kern_pci_location(PDEVICE_OBJECT pdo, ULONG bus, ULONG device, ULONG function)
{
    PDO_EXTENSION *x = pdo->DeviceExtension;
    x->Pci = TRUE;
    x->Bus = pciBus = bus;
    x->Address = (device << 16) | function;
    pciSlot = device | function << 5;
    pciConfig[0] = 0xec;
    pciConfig[1] = 0x10;
}
void kern_pci_empty(int empty) { pciEmpty = !!empty; }

void kern_driver_key_name(PDEVICE_OBJECT pdo, const WCHAR *name)
{
    PDO_EXTENSION *x = pdo->DeviceExtension;
    ULONG i;
    for (i = 0; name[i] && i + 1 < sizeof(x->DriverKey) / sizeof(WCHAR); ++i) x->DriverKey[i] = name[i];
    x->DriverKey[i] = 0;
}

/* Record 0119: a configuration space dword, and the HAL's translation of a
 * bus-relative interrupt (vector 30h + IRQ, IRQL 27 - IRQ, processor 0). */
void kern_pci_config(ULONG offset, ULONG value)
{
    KCHECK(offset + 4 <= sizeof(pciConfig) && !(offset & 3));
    memcpy(pciConfig + offset, &value, 4);
}

static ULONG barSize[6];
void kern_pci_bar_size(ULONG offset, ULONG size)
{
    KCHECK(offset >= 0x10 && offset < 0x28 && !(offset & 3));
    barSize[(offset - 0x10) / 4] = size;
}

static int vectorRefused;
void kern_interrupt_vector_refused(int refused) { vectorRefused = refused; }

ULONG HalGetInterruptVector(INTERFACE_TYPE type, ULONG bus, ULONG level, ULONG vector, PKIRQL irql, KAFFINITY *affinity)
{
    (void)bus;
    KCHECK(type == PCIBus && level == vector && level < 16);
    if (vectorRefused) return 0;
    *irql = (KIRQL)(27 - level);
    *affinity = 1;
    return 0x30 + vector;
}

static void passiveProvider(void)
{
    if (kern_irql() != PASSIVE_LEVEL || kern_locks()) kern_fail("PCI provider called with IRQL raised");
    kern_point();
}

NTSTATUS IoGetDeviceProperty(PDEVICE_OBJECT pdo, DEVICE_REGISTRY_PROPERTY property, ULONG size,
    PVOID out, PULONG needed)
{
    PDO_EXTENSION *x = pdo->DeviceExtension;
    passiveProvider();
    if (property == DevicePropertyDriverKeyName) {
        ULONG n = 0;
        if (!x->DriverKey[0]) return STATUS_OBJECT_NAME_NOT_FOUND;
        while (x->DriverKey[n]) ++n;
        *needed = (n + 1) * sizeof(WCHAR);
        if (size < *needed) return STATUS_BUFFER_TOO_SMALL;
        memcpy(out, x->DriverKey, *needed);
        return STATUS_SUCCESS;
    }
    if (!x->Pci || size != sizeof(ULONG)) return STATUS_INVALID_PARAMETER;
    *needed = sizeof(ULONG);
    if (property == DevicePropertyBusNumber) *(PULONG)out = x->Bus;
    else if (property == DevicePropertyAddress) *(PULONG)out = x->Address;
    else return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}

static void (*pciReadHook)(ULONG offset);
void kern_pci_read_hook(void (*fn)(ULONG offset)) { pciReadHook = fn; }

ULONG HalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID out, ULONG off, ULONG len)
{
    passiveProvider();
    if (type != PCIConfiguration || bus != pciBus || slot != pciSlot || !len ||
        off >= sizeof(pciConfig) || len > sizeof(pciConfig) - off) kern_fail("bad PCI read");
    if (pciEmpty) {
        if (off || len < 2) return 0;
        memset(out, 255, 2);
        return 2;
    }
    memcpy(out, pciConfig + off, len);
    if (pciReadHook) pciReadHook(off);
    return len;
}

ULONG HalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID in, ULONG off, ULONG len)
{
    passiveProvider();
    if (type != PCIConfiguration || bus != pciBus || slot != pciSlot || pciEmpty || !len ||
        off >= sizeof(pciConfig) || len > sizeof(pciConfig) - off) kern_fail("bad PCI write");
    if (len == 4 && off >= 0x10 && off < 0x28 && !(off & 3) && barSize[(off - 0x10) / 4]) {
        /* Record 0119: a sized BAR keeps its type bits and decodes only the
         * address bits above its aperture (PCI 2.1, 6.2.5.1). */
        ULONG previous, value, type, size = barSize[(off - 0x10) / 4];
        memcpy(&previous, pciConfig + off, 4);
        memcpy(&value, in, 4);
        type = previous & 1 ? 3 : 0xf;
        value = ((value & ~(size - 1)) & ~type) | (previous & type);
        memcpy(pciConfig + off, &value, 4);
        return len;
    }
    memcpy(pciConfig + off, in, len);
    return len;
}

/* The bus interface's view: bounded by the 256 bytes, any IRQL to DISPATCH. */
static ULONG pciConfigRead(ULONG off, PVOID out, ULONG len, BOOLEAN write)
{
    if (off >= sizeof(pciConfig)) return 0;
    if (len > sizeof(pciConfig) - off) len = sizeof(pciConfig) - off;
    if (write) memcpy(pciConfig + off, out, len);
    else memcpy(out, pciConfig + off, len);
    return len;
}

typedef struct {
    PVOID Base;
    ULONGLONG Address;
    SIZE_T Length;
} PCI_MAPPING;
static PCI_MAPPING pciMappings[16];
static ULONGLONG unmapped[32];
static unsigned unmapCount;

void kern_fail_pci_mapping(int fail) { failPciMap = !!fail; }
unsigned kern_unmaps(void) { return unmapCount; }
ULONGLONG kern_unmapped_address(unsigned index) { return unmapped[index]; }

PVOID MmMapIoSpace(PHYSICAL_ADDRESS physical, SIZE_T length, MEMORY_CACHING_TYPE cache)
{
    unsigned i;
    passiveProvider();
    if (cache != MmNonCached || !length) kern_fail("bad PCI mapping");
    if (failPciMap) return NULL;
    for (i = 0; i < sizeof(pciMappings) / sizeof(pciMappings[0]); ++i) {
        PCI_MAPPING *m = &pciMappings[i];
        if (m->Base) continue;
        m->Base = allocate(length, KM_POOL);
        m->Address = physical.QuadPart;
        m->Length = length;
        memset(m->Base, 0, length);
        return m->Base;
    }
    kern_fail("too many PCI mappings");
    return NULL;
}

VOID MmUnmapIoSpace(PVOID base, SIZE_T length)
{
    unsigned i;
    passiveProvider();
    for (i = 0; i < sizeof(pciMappings) / sizeof(pciMappings[0]); ++i) {
        PCI_MAPPING *m = &pciMappings[i];
        if (m->Base != base || m->Length != length) continue;
        if (unmapCount == sizeof(unmapped) / sizeof(unmapped[0])) kern_fail("too many PCI unmaps");
        unmapped[unmapCount++] = m->Address;
        release(base, KM_POOL);
        m->Base = NULL;
        return;
    }
    kern_fail("bad PCI unmap");
}

static ULONG *pciPort(PVOID port, unsigned width)
{
    ULONG_PTR p = (ULONG_PTR)port;
    passiveProvider();
    if (p > 65536 - width) kern_fail("bad port access");
    lastPciPort = p;
    return portValue + p;
}

UCHAR READ_PORT_UCHAR(PUCHAR p) { return (UCHAR)*pciPort(p, 1); }
USHORT READ_PORT_USHORT(PUSHORT p) { return (USHORT)*pciPort(p, 2); }
ULONG READ_PORT_ULONG(PULONG p) { return *pciPort(p, 4); }
VOID WRITE_PORT_UCHAR(PUCHAR p, UCHAR v) { *pciPort(p, 1) = v; }
VOID WRITE_PORT_USHORT(PUSHORT p, USHORT v) { *pciPort(p, 2) = v; }
VOID WRITE_PORT_ULONG(PULONG p, ULONG v) { *pciPort(p, 4) = v; }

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
    if (size) memcpy(v->Data, data, size);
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

static int physicalFold;
void kern_physical_fold(int on) { physicalFold = on; }
LONGLONG (*kern_physical_hook)(PVOID address);

/* The test's physical address of a byte: its virtual one (folded below
 * 2 GB on request, record 0119). */
PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID address)
{
    PHYSICAL_ADDRESS a;
    a.QuadPart = (LONGLONG)(ULONG_PTR)address;
    if (physicalFold) a.QuadPart &= 0x7fffffffLL;
    if (kern_physical_hook && kern_physical_hook(address)) a.QuadPart = kern_physical_hook(address);
    return a;
}

/* ------------------------------------------------------------ the log */

static char logLines[256][160];
static unsigned logCount;
static void (*logHook)(const char *line);

void kern_log_hook(void (*fn)(const char *line)) { logHook = fn; }

/* Every distinct line ever printed with its count, so an exact count does
 * not depend on the 256-line window above. */
typedef struct { char Text[160]; unsigned Count; } DISTINCT_LINE;
static DISTINCT_LINE *distinctLines;
static unsigned distinctCount, distinctRoom;

static void countLine(const char *line)
{
    unsigned i;
    for (i = 0; i < distinctCount; ++i)
        if (!strcmp(distinctLines[i].Text, line)) {
            ++distinctLines[i].Count;
            return;
        }
    if (distinctCount == distinctRoom) {
        /* Grown, never dropped: every distinct line keeps its count. */
        unsigned room = distinctRoom ? distinctRoom * 2 : 256;
        DISTINCT_LINE *grown = realloc(distinctLines, room * sizeof(*grown));
        if (!grown) kern_fail("the log's line table could not grow");
        distinctLines = grown;
        distinctRoom = room;
    }
    memcpy(distinctLines[distinctCount].Text, line, sizeof(distinctLines[0].Text));
    distinctLines[distinctCount++].Count = 1;
}

ULONG DbgPrint(const char *format, ...)
{
    va_list ap;
    char *line = logLines[logCount++ % 256];
    va_start(ap, format);
    vsnprintf(line, sizeof(logLines[0]), format, ap);
    va_end(ap);
    countLine(line);
    if (getenv("WKNDIS_VERBOSE")) fputs(line, stderr);
    if (logHook) logHook(line);
    return 0;
}

/* Only the trace build's hang dump of an earlier design asked; every page here is valid. */
BOOLEAN MmIsAddressValid(PVOID address) { return address != NULL; }

unsigned kern_logged(const char *text)
{
    unsigned i, n = 0, last = logCount < 256 ? logCount : 256;
    for (i = 0; i < last; ++i) if (strstr(logLines[i], text)) ++n;
    return n;
}

unsigned kern_logged_line(const char *line)
{
    unsigned i;
    for (i = 0; i < distinctCount; ++i) if (!strcmp(distinctLines[i].Text, line)) return distinctLines[i].Count;
    return 0;
}

unsigned kern_log_count(void) { return logCount; }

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
