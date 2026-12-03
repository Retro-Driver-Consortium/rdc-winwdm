/* Stage 2 of the VMM backend: the scheduler (design record 0004, section
 * 3.2). IRQL as a variable, DPCs, timers, dispatcher objects and waits,
 * WINWDM threads, the system work queue and time.
 *
 * Ring-0 code on the VMM is not preempted but by hardware interrupts, so
 * everything here runs to its next wait: a WINWDM thread runs inside the
 * dispatch pass on a stack of its own until it waits, yields or ends. Only
 * what an ISR touches (the DPC queue) is changed with interrupts masked.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wdmshutdown.h"

/* Header.Type values (the DDK's KOBJECTS). */
#define WK_TYPE_EVENT_NOTIFICATION 0
#define WK_TYPE_EVENT_SYNCHRONIZATION 1
#define WK_TYPE_MUTANT 2
#define WK_TYPE_SEMAPHORE 5
#define WK_TYPE_THREAD 6
#define WK_TYPE_TIMER_NOTIFICATION 8
#define WK_TYPE_TIMER_SYNCHRONIZATION 9
/* A thread's own timeout timer; never seen by drivers. */
#define WK_TYPE_THREAD_TIMEOUT 0x7f

#define WK_THREAD_STACK (16 * 1024)
#define WK_WAIT_INLINE 4
#define WK_MAX_WAIT 64
#define WK_PASS_SLICES 64
#define WK_SYSTEM_PROCESS_ID ((HANDLE)4)
#define WK_SYSTEM_THREAD_ID ((HANDLE)1)

enum { THREAD_READY, THREAD_RUNNING, THREAD_WAITING, THREAD_ENDED };

struct _WK_THREAD;

typedef struct {
    LIST_ENTRY Entry;                  /* in the object's Header.WaitListHead */
    struct _WK_THREAD *Thread;
    DISPATCHER_HEADER *Object;
    ULONG Index;
} WK_WAIT_BLOCK;

typedef struct _WK_THREAD {
    DISPATCHER_HEADER Header;          /* first, as in NT's KTHREAD: waits on the thread see it */
    LIST_ENTRY ReadyEntry;
    HANDLE Id;
    PVOID Context;
    PKSTART_ROUTINE Routine;
    PVOID StartContext;
    UCHAR State;
    BOOLEAN WaitAll;
    NTSTATUS WaitStatus;
    ULONG WaitCount;
    WK_WAIT_BLOCK *Blocks;
    WK_WAIT_BLOCK Inline[WK_WAIT_INLINE];
    KTIMER Timeout;
    LONG Priority;
    ULONG RunMilliseconds;             /* its slices so far (KeQueryRuntimeThread) */
#ifdef WK_CM_TRACE
    ULONG TraceShortWaits;
    BOOLEAN TraceWaitTimer;
#endif
} WK_THREAD;

volatile KIRQL WkIrql = PASSIVE_LEVEL;

static LIST_ENTRY dpcQueue;
static PLIST_ENTRY dpcBarrier;
static LIST_ENTRY timerList;
static LIST_ENTRY readyQueue;
static WK_THREAD *current;
static PVOID passContext, passCaller;
static VOID passEntry(VOID);

typedef struct _WK_ENTRY_STACK {
    struct _WK_ENTRY_STACK *Next;
    ULONG_PTR Id;
    ULONG Depth;
    PVOID Context, Caller;
    ULONG (*Action)(PVOID);
    PVOID Argument;
    ULONG Result;
} WK_ENTRY_STACK;
static WK_ENTRY_STACK *entryStacks;
static BOOLEAN inPass;
static ULONG_PTR passThread;             /* the VMM thread in the pass */
static BOOLEAN initialized;
static WK_THREAD systemThread;         /* KeGetCurrentThread outside WINWDM threads */
/* Odd IDs cannot alias aligned thread objects. Reserve 1 for systemThread
 * and stop before wrapping so a new thread cannot reuse a live ID. */
static ULONG_PTR nextThreadId = 3;

static LIST_ENTRY workQueue;
static KEVENT workEvent;

static ULONG lastMilliseconds, wraps;

/* KeTickCount as the DDK's KSYSTEM_TIME, written high-low-high so that a
 * reader's loop sees a consistent value. */
static volatile struct { ULONG LowPart; LONG High1Time; LONG High2Time; } tickCount;

extern WK_U64 WK_CDECL WhUnsignedDiv(WK_U64, WK_U64);

/* The DPC's last field, which marks it queued: DpcData in the later DDKs,
 * Lock in the Windows 2000 DDK's ntddk.h, the same pointer at the same
 * offset. */
#if defined(_MSC_VER)
#define DpcData Lock
#endif

static VOID wake(WK_THREAD *thread, NTSTATUS status);
static VOID cancelTimer(PKTIMER timer);

/* ------------------------------------------------------------------ */
/* Lists (the DDK's inline list routines expect the DDK's own header)   */
/* ------------------------------------------------------------------ */

static VOID listInit(PLIST_ENTRY head) { head->Flink = head->Blink = head; }
static BOOLEAN listEmpty(PLIST_ENTRY head) { return head->Flink == head; }
static VOID listRemove(PLIST_ENTRY entry)
{
    entry->Blink->Flink = entry->Flink;
    entry->Flink->Blink = entry->Blink;
    entry->Flink = entry->Blink = NULL;
}
static VOID listInsertTail(PLIST_ENTRY head, PLIST_ENTRY entry)
{
    entry->Flink = head;
    entry->Blink = head->Blink;
    head->Blink->Flink = entry;
    head->Blink = entry;
}
static VOID listInsertBefore(PLIST_ENTRY next, PLIST_ENTRY entry) { listInsertTail(next, entry); }
static PLIST_ENTRY listRemoveHead(PLIST_ENTRY head)
{
    PLIST_ENTRY entry = head->Flink;
    if (entry == head) return NULL;
    listRemove(entry);
    return entry;
}

#define CONTAINER(address, type, field) ((type *)((PUCHAR)(address) - (ULONG_PTR)&((type *)0)->field))

/* ------------------------------------------------------------------ */
/* Time                                                                */
/* ------------------------------------------------------------------ */

static ULONGLONG milliseconds64(VOID)
{
    ULONG token = WkPlatDisable(), now = WkPlatMilliseconds();
    ULONGLONG value;
    if (now < lastMilliseconds) ++wraps;
    lastMilliseconds = now;
    value = ((ULONGLONG)wraps << 32) | now;
    WkPlatRestore(token);
    return value;
}

ULONGLONG WkSchedInterruptTime(VOID) { return milliseconds64() * 10000; }

static VOID updateTickCount(VOID)
{
    ULONGLONG ticks = WhUnsignedDiv(milliseconds64(), 10);
    tickCount.High2Time = (LONG)(ticks >> 32);
    tickCount.LowPart = (ULONG)ticks;
    tickCount.High1Time = (LONG)(ticks >> 32);
}

static VOID NTAPI keQuerySystemTime(PLARGE_INTEGER time)
{
    time->QuadPart = (LONGLONG)(WkPlatBootSystemTime() + WkSchedInterruptTime());
}

static ULONGLONG NTAPI keQueryInterruptTime(VOID) { return WkSchedInterruptTime(); }

/* The tick is 10 ms: KeTickCount counts it and drivers multiply by this. */
static ULONG NTAPI keQueryTimeIncrement(VOID) { return 100000; }

static VOID NTAPI keQueryTickCount(PLARGE_INTEGER count)
{
    updateTickCount();
    count->HighPart = tickCount.High1Time;
    count->LowPart = tickCount.LowPart;
}

/* An NT due time to absolute interrupt time: negative is relative, in
 * 100 ns; positive is absolute system time. */
static ULONGLONG dueToInterruptTime(LONGLONG due)
{
    ULONGLONG now = WkSchedInterruptTime();
    if (due < 0) return now + (ULONGLONG)(-due);
    {
        ULONGLONG nowSystem = WkPlatBootSystemTime() + now;
        if ((ULONGLONG)due <= nowSystem) return now;
        return now + ((ULONGLONG)due - nowSystem);
    }
}

/* ------------------------------------------------------------------ */
/* IRQL                                                                */
/* ------------------------------------------------------------------ */

static KIRQL NTAPI keGetCurrentIrql(VOID) { return WkIrql; }

/* Above DISPATCH_LEVEL a device's ISR must not run. Nothing tells the
 * software IRQL which IRQ a level stands for, so a raise above
 * DISPATCH_LEVEL masks every interrupt on the processor until the IRQL
 * comes back to DISPATCH_LEVEL or below: the conservative choice (record
 * 0004, section 3.2). An ISR runs with interrupts masked by VPICD already. */
static ULONG raisedToken;
static BOOLEAN raisedMasked;

KIRQL FASTCALL WvKfRaiseIrql(KIRQL irql)
{
    KIRQL old = WkIrql;
    if (irql > DISPATCH_LEVEL && old <= DISPATCH_LEVEL && !raisedMasked) {
        raisedToken = WkPlatDisable();
        raisedMasked = TRUE;
    }
    WkIrql = irql;
    return old;
}

VOID FASTCALL WvKfLowerIrql(KIRQL irql)
{
    WkIrql = irql;
    if (irql <= DISPATCH_LEVEL && raisedMasked) {
        raisedMasked = FALSE;
        WkPlatRestore(raisedToken);
    }
}

static KIRQL NTAPI keRaiseIrqlToDpcLevel(VOID) { return WvKfRaiseIrql(DISPATCH_LEVEL); }
static KIRQL NTAPI keRaiseIrqlToSynchLevel(VOID) { return WvKfRaiseIrql(DISPATCH_LEVEL); }

/* Spin locks: nothing preempts ring-0 code but interrupts, and no ISR
 * takes an ordinary spin lock, so the IRQL raise is the whole lock. */
static VOID NTAPI keInitializeSpinLock(PKSPIN_LOCK lock) { *lock = 0; }
static KIRQL FASTCALL kfAcquireSpinLock(PKSPIN_LOCK lock) { (void)lock; return WvKfRaiseIrql(DISPATCH_LEVEL); }
static VOID FASTCALL kfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { (void)lock; WvKfLowerIrql(old); }
/* XP x86 wdm.h:7467-7468 and :7502. The HAL library also has
 * stdcall entries with the old IRQL passed through caller storage. */
static VOID NTAPI keAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old) { *old = kfAcquireSpinLock(lock); }
static VOID NTAPI keReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { kfReleaseSpinLock(lock, old); }
static LONG FASTCALL exfi386InterlockedDecrementLong(PLONG value) { return WkCcDecrementResult(value); }

static VOID FASTCALL kefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static VOID FASTCALL kefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static VOID NTAPI keAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static VOID NTAPI keReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static KIRQL FASTCALL keAcquireSpinLockRaiseToSynch(PKSPIN_LOCK lock) { (void)lock; return WvKfRaiseIrql(DISPATCH_LEVEL); }

/* ------------------------------------------------------------------ */
/* DPCs                                                                */
/* ------------------------------------------------------------------ */

VOID NTAPI WvKeInitializeDpc(PRKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    dpc->Type = 19;                    /* DpcObject */
    dpc->Importance = 1;               /* MediumImportance */
    dpc->Number = 0;
    dpc->DpcListEntry.Flink = dpc->DpcListEntry.Blink = NULL;
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
    dpc->SystemArgument1 = dpc->SystemArgument2 = NULL;
    dpc->DpcData = NULL;
}

/* Callable from an ISR: the queue is changed with interrupts masked. */
BOOLEAN NTAPI WvKeInsertQueueDpc(PRKDPC dpc, PVOID argument1, PVOID argument2)
{
    ULONG token = WkPlatDisable();
    BOOLEAN request;
    if (dpc->DpcData) {
        WkPlatRestore(token);
        return FALSE;
    }
    dpc->DpcData = (PVOID)&dpcQueue;
    dpc->SystemArgument1 = argument1;
    dpc->SystemArgument2 = argument2;
    if (dpc->Importance == 2)          /* HighImportance runs first */
        listInsertBefore(dpcBarrier ? dpcBarrier->Flink : dpcQueue.Flink, &dpc->DpcListEntry);
    else
        listInsertTail(&dpcQueue, &dpc->DpcListEntry);
    /* Low importance can ride the periodic scheduler tick. Medium
     * and high importance request a pass on the supported processor. */
    request = (BOOLEAN)(dpc->Importance != LowImportance);
    WkPlatRestore(token);
    if (request) WkPlatRequestPass();
    return TRUE;
}

BOOLEAN NTAPI WvKeRemoveQueueDpc(PRKDPC dpc)
{
    ULONG token = WkPlatDisable();
    BOOLEAN queued = dpc->DpcData != NULL;
    if (queued) {
        listRemove(&dpc->DpcListEntry);
        dpc->DpcData = NULL;
    }
    WkPlatRestore(token);
    return queued;
}

static VOID NTAPI keSetImportanceDpc(PRKDPC dpc, KDPC_IMPORTANCE importance) { dpc->Importance = (UCHAR)importance; }
/* Baseline-retained partial binding: the scheduler owns only processor
 * zero and its UP queue ignores the target, as with the original no-op.
 * XP stores Number + MAXIMUM_PROCESSORS without validation. Here an
 * unsupported processor number leaves the existing target intact. */
static VOID NTAPI keSetTargetProcessorDpc(PRKDPC dpc, CCHAR number)
{
    if (number == 0) dpc->Number = 0;
}

static BOOLEAN runDpcs(KIRQL resumeIrql)
{
    BOOLEAN ran = FALSE;
    for (;;) {
        ULONG token = WkPlatDisable();
        PLIST_ENTRY entry = dpcQueue.Flink;
        PKDPC dpc;
        PVOID a1, a2;
        if (entry == &dpcQueue || entry == dpcBarrier) {
            WkPlatRestore(token);
            return ran;
        }
        listRemove(entry);
        dpc = CONTAINER(entry, KDPC, DpcListEntry);
        dpc->DpcData = NULL;
        a1 = dpc->SystemArgument1;
        a2 = dpc->SystemArgument2;
        WkIrql = DISPATCH_LEVEL;
        WkPlatRestore(token);
        dpc->DeferredRoutine(dpc, dpc->DeferredContext, a1, a2);
        WkIrql = resumeIrql;
        ran = TRUE;
    }
}

/* XP DDK 5.1.2600.1106, inc/ddk/wdm/wxp/wdm.h:7113.
 * A PASSIVE_LEVEL caller on this UP scheduler cannot overlap a running
 * DPC. Keep later insertions on the far side of the marker, even at high
 * importance, so a DPC that requeues itself cannot delay the barrier.
 * VMM callbacks outside this queue are outside the drain. */
static VOID NTAPI keFlushQueuedDpcs(VOID)
{
    LIST_ENTRY barrier;
    ULONG token = WkPlatDisable();

    if (!initialized || WkIrql != PASSIVE_LEVEL) {
        WkPlatRestore(token);
        return;
    }
    listInsertTail(&dpcQueue, &barrier);
    dpcBarrier = &barrier;
    WkIrql = DISPATCH_LEVEL;
    WkPlatRestore(token);

    runDpcs(DISPATCH_LEVEL);

    token = WkPlatDisable();
    listRemove(&barrier);
    dpcBarrier = NULL;
    WkIrql = PASSIVE_LEVEL;
    WkPlatRestore(token);
    WkPlatRequestPass();
}

PVOID WkVxdXpDpcLookup(ULONG vmmVersion, BOOLEAN halModule, BOOLEAN optedIn,
                      const char *name, int (*same)(const char *, const char *))
{
    VOID (NTAPI *flush)(VOID) = keFlushQueuedDpcs;
    if (vmmVersion != 0x0400) return NULL;
    if (halModule) {
        if (same(name, "KeAcquireSpinLock")) return (PVOID)keAcquireSpinLock;
        if (same(name, "KeReleaseSpinLock")) return (PVOID)keReleaseSpinLock;
    } else {
        if (same(name, "Exfi386InterlockedDecrementLong"))
            return (PVOID)exfi386InterlockedDecrementLong;
        if (optedIn && same(name, "KeFlushQueuedDpcs")) return (PVOID)flush;
        if (same(name, "KeSetTargetProcessorDpc"))
            return (PVOID)keSetTargetProcessorDpc;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Dispatcher objects and waits                                        */
/* ------------------------------------------------------------------ */

static VOID initHeader(DISPATCHER_HEADER *header, UCHAR type, UCHAR size, LONG state)
{
    header->Type = type;
    header->Size = size;
    header->SignalState = state;
    listInit(&header->WaitListHead);
}

static BOOLEAN signalled(DISPATCHER_HEADER *object, WK_THREAD *thread)
{
    if (object->Type == WK_TYPE_MUTANT)
        return object->SignalState > 0 || ((PKMUTANT)object)->OwnerThread == (struct _KTHREAD *)thread;
    return object->SignalState > 0;
}

/* Take what a satisfied wait consumes. */
static VOID consume(DISPATCHER_HEADER *object, WK_THREAD *thread)
{
    switch (object->Type) {
    case WK_TYPE_EVENT_SYNCHRONIZATION:
    case WK_TYPE_TIMER_SYNCHRONIZATION:
        object->SignalState = 0;
        break;
    case WK_TYPE_SEMAPHORE:
        --object->SignalState;
        break;
    case WK_TYPE_MUTANT:
        --object->SignalState;
        ((PKMUTANT)object)->OwnerThread = (struct _KTHREAD *)thread;
        break;
    default:
        break;
    }
}

static VOID unlinkWaits(WK_THREAD *thread)
{
    ULONG i;
    for (i = 0; i < thread->WaitCount; ++i)
        if (thread->Blocks[i].Entry.Flink)
            listRemove(&thread->Blocks[i].Entry);
}

/* Try to satisfy a waiting thread now; TRUE when it was woken. */
static BOOLEAN trySatisfy(WK_THREAD *thread)
{
    ULONG i;
    if (thread->State != THREAD_WAITING) return FALSE;
    if (thread->WaitAll) {
        for (i = 0; i < thread->WaitCount; ++i)
            if (!signalled(thread->Blocks[i].Object, thread)) return FALSE;
        for (i = 0; i < thread->WaitCount; ++i)
            consume(thread->Blocks[i].Object, thread);
        wake(thread, STATUS_SUCCESS);
        return TRUE;
    }
    for (i = 0; i < thread->WaitCount; ++i)
        if (signalled(thread->Blocks[i].Object, thread)) {
            consume(thread->Blocks[i].Object, thread);
            wake(thread, STATUS_WAIT_0 + (NTSTATUS)i);
            return TRUE;
        }
    return FALSE;
}

/* A dispatcher object whose wait list has no head at all, both links NULL:
 * an event in memory that was zeroed and not initialised (ftserial.sys
 * sets one). Design record 0052: such an object is taken as one without
 * waiters and its list is made at its first signal or wait; its Type 0 is
 * taken as a notification event. */
static VOID ensureList(DISPATCHER_HEADER *object)
{
    if (!object->WaitListHead.Flink && !object->WaitListHead.Blink)
        listInit(&object->WaitListHead);
}

/* After ensureList: whether the list can be used, that is both links are
 * set and each end is the head or a wait block of this object. A list that
 * is not is neither walked nor added to (record 0052). */
static BOOLEAN listUsable(DISPATCHER_HEADER *object)
{
    PLIST_ENTRY head = &object->WaitListHead;
    if (!head->Flink || !head->Blink) return FALSE;
    if (head->Flink != head && CONTAINER(head->Flink, WK_WAIT_BLOCK, Entry)->Object != object) return FALSE;
    if (head->Blink != head && CONTAINER(head->Blink, WK_WAIT_BLOCK, Entry)->Object != object) return FALSE;
    return TRUE;
}

/* After an object became signalled: wake whom it satisfies, in order. */
static VOID signalObject(DISPATCHER_HEADER *object)
{
    PLIST_ENTRY entry;
    ensureList(object);
    if (!listUsable(object)) {
        WkPlatDebug("WINWDM: a wait list is not usable, nothing woken from it\r\n");
        return;
    }
    entry = object->WaitListHead.Flink;
    while (entry != &object->WaitListHead && object->SignalState > 0) {
        WK_WAIT_BLOCK *block = CONTAINER(entry, WK_WAIT_BLOCK, Entry);
        entry = entry->Flink;
        if (trySatisfy(block->Thread))
            entry = object->WaitListHead.Flink;   /* the list changed */
    }
}

static VOID wake(WK_THREAD *thread, NTSTATUS status)
{
    unlinkWaits(thread);
    cancelTimer(&thread->Timeout);
    if (thread->Blocks != thread->Inline) {
        WkPoolFree(thread->Blocks);
        thread->Blocks = thread->Inline;
    }
    thread->WaitCount = 0;
    thread->WaitStatus = status;
    thread->State = THREAD_READY;
    listInsertTail(&readyQueue, &thread->ReadyEntry);
    WkPlatRequestPass();
}

/* Park the running thread until wake(); returns its wait status. The IRQL
 * is the thread's own and comes back with it (a fast mutex's waiter
 * resumes at APC_LEVEL). */
static NTSTATUS block(WK_THREAD *thread)
{
    KIRQL irql = WkIrql;
    thread->State = THREAD_WAITING;
    WkPlatSwitch(thread->Context, passContext);
    WkIrql = irql;
    return thread->WaitStatus;
}

static VOID armTimer(PKTIMER timer, ULONGLONG due);

#ifdef WK_CM_TRACE
typedef struct {
    ULONG Entered, Returned;
} WK_CM_WAIT_PASSES;

static BOOLEAN traceWaitPass(const char *wait, WK_CM_WAIT_PASSES *passes, ULONGLONG now, ULONGLONG deadline)
{
    /* A stopped clock must not suppress the progress samples. */
    BOOLEAN empty;
    BOOLEAN sample = (++passes->Entered & 0xffffUL) == 1;
    if (sample)
        WkCmTraceLog("%s pass enter entered %lu returned %lu clock %I64u deadline %I64u (100 ns) IF %u",
            wait, passes->Entered, passes->Returned, now, deadline, WkCmTracePhysicalIf());
    empty = WkSchedPass();
    ++passes->Returned;
    if (sample)
        WkCmTraceLog("%s pass return entered %lu returned %lu pre-pass clock %I64u deadline %I64u (100 ns) IF %u",
            wait, passes->Entered, passes->Returned, now, deadline, WkCmTracePhysicalIf());
    return empty;
}
#endif

/* A wait from outside a WINWDM thread: the caller's own stack keeps the
 * wait while passes run here, which only a context outside the pass can
 * do (System_Exit, a Win32 caller of DeviceIoControl, a host test). */
static NTSTATUS waitOutsideThread(ULONG count, DISPATCHER_HEADER **objects, BOOLEAN all, PLARGE_INTEGER timeout)
{
    ULONGLONG deadline = timeout ? dueToInterruptTime(timeout->QuadPart) : 0;
#ifdef WK_CM_TRACE
    WK_CM_WAIT_PASSES passes = { 0, 0 };
#endif
    for (;;) {
        ULONG i, ready = 0;
#ifdef WK_CM_TRACE
        ULONGLONG now = 0;
#endif
        for (i = 0; i < count; ++i)
            if (signalled(objects[i], &systemThread)) {
                if (!all) {
                    consume(objects[i], &systemThread);
                    return STATUS_WAIT_0 + (NTSTATUS)i;
                }
                ++ready;
            }
        if (all && ready == count) {
            for (i = 0; i < count; ++i) consume(objects[i], &systemThread);
            return STATUS_SUCCESS;
        }
#ifdef WK_CM_TRACE
        if (timeout && (timeout->QuadPart == 0 || (now = WkSchedInterruptTime()) >= deadline))
#else
        if (timeout && (timeout->QuadPart == 0 || WkSchedInterruptTime() >= deadline))
#endif
            return STATUS_TIMEOUT;
        if (inPass) {
            WkPlatDebug("WINWDM: wait refused at DISPATCH_LEVEL\r\n");
            return STATUS_INVALID_PARAMETER;
        }
#ifdef WK_CM_TRACE
        if (timeout && WkCmTraceShutdownActive())
            traceWaitPass("waitOutsideThread", &passes, now, deadline);
        else
#endif
            WkSchedPass();
    }
}

static NTSTATUS waitObjects(ULONG count, DISPATCHER_HEADER **objects, BOOLEAN all, PLARGE_INTEGER timeout)
{
    WK_THREAD *thread = current;
    ULONG i;
    if (!count || count > WK_MAX_WAIT) return STATUS_INVALID_PARAMETER;
    if (!thread || WkIrql > APC_LEVEL)
        return waitOutsideThread(count, objects, all, timeout);
    thread->WaitAll = all;
    thread->WaitCount = count;
    thread->Blocks = thread->Inline;
    if (count > WK_WAIT_INLINE) {
        thread->Blocks = WkPoolAllocate(count * sizeof(WK_WAIT_BLOCK));
        if (!thread->Blocks) {
            thread->Blocks = thread->Inline;
            thread->WaitCount = 0;
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    for (i = 0; i < count; ++i) {
        WK_WAIT_BLOCK *b = &thread->Blocks[i];
        b->Thread = thread;
        b->Object = objects[i];
        b->Index = i;
        b->Entry.Flink = NULL;
    }
    thread->State = THREAD_WAITING;
    if (trySatisfy(thread)) {
        /* Satisfied at once: wake() queued it as ready; take it back. */
        listRemove(&thread->ReadyEntry);
        thread->State = THREAD_RUNNING;
        return thread->WaitStatus;
    }
    if (timeout && timeout->QuadPart == 0) {
        thread->State = THREAD_RUNNING;
        thread->WaitCount = 0;
        if (thread->Blocks != thread->Inline) {
            WkPoolFree(thread->Blocks);
            thread->Blocks = thread->Inline;
        }
        return STATUS_TIMEOUT;
    }
    for (i = 0; i < count; ++i) {
        ensureList(objects[i]);
        if (!listUsable(objects[i])) {
            /* Refused before any block is queued: nothing is left behind. */
            WkPlatDebug("WINWDM: a wait refused, the wait list is not usable\r\n");
            thread->State = THREAD_RUNNING;
            thread->WaitCount = 0;
            if (thread->Blocks != thread->Inline) {
                WkPoolFree(thread->Blocks);
                thread->Blocks = thread->Inline;
            }
            return STATUS_INVALID_PARAMETER;
        }
    }
    for (i = 0; i < count; ++i)
        listInsertTail(&objects[i]->WaitListHead, &thread->Blocks[i].Entry);
    if (timeout) {
#ifdef WK_CM_TRACE
        ULONGLONG due = dueToInterruptTime(timeout->QuadPart);
        thread->TraceWaitTimer = FALSE;
        if (WkCmTraceShutdownActive()) {
            /* The shutdown drain can arm hundreds of 20 ms waits. */
            thread->TraceWaitTimer = timeout->QuadPart < -200000 || timeout->QuadPart >= 0 ||
                (++thread->TraceShortWaits & 63) == 1;
        }
        if (thread->TraceWaitTimer)
            WkCmTraceLog("waitObjects arm timer %p object %p clock %lu ms due %I64u (100 ns)",
                (PVOID)&thread->Timeout, (PVOID)objects[0], lastMilliseconds, due);
        armTimer(&thread->Timeout, due);
#else
        armTimer(&thread->Timeout, dueToInterruptTime(timeout->QuadPart));
#endif
    }
    return block(thread);
}

NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    DISPATCHER_HEADER *header = object;
    (void)reason; (void)mode; (void)alertable;
    return waitObjects(1, &header, FALSE, timeout);
}

static NTSTATUS NTAPI keWaitForMultipleObjects(ULONG count, PVOID objects[], WAIT_TYPE type,
    KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout,
    PKWAIT_BLOCK blocks)
{
    (void)reason; (void)mode; (void)alertable; (void)blocks;
    return waitObjects(count, (DISPATCHER_HEADER **)objects, (BOOLEAN)(type == WaitAll), timeout);
}

static NTSTATUS NTAPI keWaitForMutexObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    return WvKeWaitForSingleObject(object, reason, mode, alertable, timeout);
}

/* Events. */
VOID NTAPI WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    initHeader(&event->Header, (UCHAR)(type == SynchronizationEvent ? WK_TYPE_EVENT_SYNCHRONIZATION
        : WK_TYPE_EVENT_NOTIFICATION), (UCHAR)(sizeof(KEVENT) / sizeof(LONG)), state ? 1 : 0);
}

LONG NTAPI WvKeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    LONG previous = event->Header.SignalState;
    (void)increment; (void)wait;
    event->Header.SignalState = 1;
    signalObject(&event->Header);
    return previous;
}

static LONG NTAPI keResetEvent(PRKEVENT event)
{
    LONG previous = event->Header.SignalState;
    event->Header.SignalState = 0;
    return previous;
}

VOID NTAPI WvKeClearEvent(PRKEVENT event) { event->Header.SignalState = 0; }
static LONG NTAPI keReadStateEvent(PRKEVENT event) { return event->Header.SignalState; }

static LONG NTAPI kePulseEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    LONG previous = WvKeSetEvent(event, increment, wait);
    event->Header.SignalState = 0;
    return previous;
}

/* Semaphores. */
static VOID NTAPI keInitializeSemaphore(PRKSEMAPHORE semaphore, LONG count, LONG limit)
{
    initHeader(&semaphore->Header, WK_TYPE_SEMAPHORE, sizeof(KSEMAPHORE) / sizeof(LONG), count);
    semaphore->Limit = limit;
}

static LONG NTAPI keReleaseSemaphore(PRKSEMAPHORE semaphore, KPRIORITY increment, LONG adjustment, BOOLEAN wait)
{
    LONG previous = semaphore->Header.SignalState;
    (void)increment; (void)wait;
    if (adjustment <= 0 || previous > semaphore->Limit - adjustment) {
        WkPlatDebug("WINWDM: semaphore limit exceeded\r\n");
        return previous;
    }
    semaphore->Header.SignalState = previous + adjustment;
    signalObject(&semaphore->Header);
    return previous;
}

static LONG NTAPI keReadStateSemaphore(PRKSEMAPHORE semaphore) { return semaphore->Header.SignalState; }

/* Mutexes: SignalState 1 is free; each acquisition by the owner takes one. */
static VOID NTAPI keInitializeMutex(PRKMUTEX mutex, ULONG level)
{
    (void)level;
    initHeader(&mutex->Header, WK_TYPE_MUTANT, sizeof(KMUTEX) / sizeof(LONG), 1);
    mutex->OwnerThread = NULL;
    mutex->Abandoned = FALSE;
    mutex->ApcDisable = 1;
}

static WK_THREAD *self(VOID) { return current ? current : &systemThread; }

static LONG NTAPI keReleaseMutex(PRKMUTEX mutex, BOOLEAN wait)
{
    LONG previous = mutex->Header.SignalState;
    (void)wait;
    if (mutex->OwnerThread != (struct _KTHREAD *)self()) {
        WkPlatDebug("WINWDM: mutex released by a thread that does not own it\r\n");
        return previous;
    }
    if (++mutex->Header.SignalState == 1) {
        mutex->OwnerThread = NULL;
        signalObject(&mutex->Header);
    }
    return previous;
}

static LONG NTAPI keReadStateMutex(PRKMUTEX mutex) { return mutex->Header.SignalState; }

/* Fast mutexes: Count 1 (FM_LOCK_BIT) is free. */
static VOID FASTCALL exAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old = WvKfRaiseIrql(APC_LEVEL);
    if (mutex->Count == 1) mutex->Count = 0;
    else {
        ++mutex->Contention;
        WvKeWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    }
    mutex->Owner = (PKTHREAD)self();
    mutex->OldIrql = old;
}

static VOID FASTCALL exReleaseFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old = (KIRQL)mutex->OldIrql;
    mutex->Owner = NULL;
    if (mutex->Contention) {
        --mutex->Contention;
        WvKeSetEvent(&mutex->Event, 0, FALSE);
    } else
        mutex->Count = 1;
    WvKfLowerIrql(old);
}

VOID WvExAcquireFastMutex(PFAST_MUTEX mutex) { exAcquireFastMutex(mutex); }
VOID WvExReleaseFastMutex(PFAST_MUTEX mutex) { exReleaseFastMutex(mutex); }

static BOOLEAN FASTCALL exTryToAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old;
    if (mutex->Count != 1) return FALSE;
    old = WvKfRaiseIrql(APC_LEVEL);
    mutex->Count = 0;
    mutex->Owner = (PKTHREAD)self();
    mutex->OldIrql = old;
    return TRUE;
}

static VOID FASTCALL exAcquireFastMutexUnsafe(PFAST_MUTEX mutex)
{
    if (mutex->Count == 1) mutex->Count = 0;
    else {
        ++mutex->Contention;
        WvKeWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    }
    mutex->Owner = (PKTHREAD)self();
}

static VOID FASTCALL exReleaseFastMutexUnsafe(PFAST_MUTEX mutex)
{
    mutex->Owner = NULL;
    if (mutex->Contention) {
        --mutex->Contention;
        WvKeSetEvent(&mutex->Event, 0, FALSE);
    } else
        mutex->Count = 1;
}

/* ------------------------------------------------------------------ */
/* Timers                                                              */
/* ------------------------------------------------------------------ */

static BOOLEAN timerInserted(PKTIMER timer) { return timer->TimerListEntry.Flink != NULL; }

static VOID cancelTimer(PKTIMER timer)
{
    if (timerInserted(timer)) listRemove(&timer->TimerListEntry);
}

static VOID armTimer(PKTIMER timer, ULONGLONG due)
{
    PLIST_ENTRY entry;
    cancelTimer(timer);
    timer->DueTime.QuadPart = due;
    for (entry = timerList.Flink; entry != &timerList; entry = entry->Flink)
        if (CONTAINER(entry, KTIMER, TimerListEntry)->DueTime.QuadPart > due) break;
    listInsertBefore(entry, &timer->TimerListEntry);
}

static VOID NTAPI keInitializeTimerEx(PKTIMER timer, TIMER_TYPE type)
{
    initHeader(&timer->Header, (UCHAR)(type == SynchronizationTimer ? WK_TYPE_TIMER_SYNCHRONIZATION
        : WK_TYPE_TIMER_NOTIFICATION), (UCHAR)(sizeof(KTIMER) / sizeof(LONG)), 0);
    timer->DueTime.QuadPart = 0;
    timer->TimerListEntry.Flink = timer->TimerListEntry.Blink = NULL;
    timer->Dpc = NULL;
    timer->Period = 0;
}

VOID NTAPI WvKeInitializeTimer(PKTIMER timer) { keInitializeTimerEx(timer, NotificationTimer); }

static BOOLEAN NTAPI keSetTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    BOOLEAN was = timerInserted(timer);
    timer->Header.SignalState = 0;
    timer->Dpc = dpc;
    timer->Period = period > 0 ? (ULONG)period : 0;
    armTimer(timer, dueToInterruptTime(due.QuadPart));
    WkPlatRequestPass();
    return was;
}

BOOLEAN NTAPI WvKeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc) { return keSetTimerEx(timer, due, 0, dpc); }

BOOLEAN NTAPI WvKeCancelTimer(PKTIMER timer)
{
    BOOLEAN was = timerInserted(timer);
    cancelTimer(timer);
    return was;
}

static BOOLEAN NTAPI keReadStateTimer(PKTIMER timer) { return timer->Header.SignalState > 0; }

/* Expire due timers; ask the platform for the next deadline. */
static BOOLEAN expireTimers(VOID)
{
    BOOLEAN expired = FALSE;
    ULONGLONG now = WkSchedInterruptTime();
    while (!listEmpty(&timerList)) {
        PKTIMER timer = CONTAINER(timerList.Flink, KTIMER, TimerListEntry);
        if (timer->DueTime.QuadPart > now) break;
        listRemove(&timer->TimerListEntry);
        expired = TRUE;
        if (timer->Header.Type == WK_TYPE_THREAD_TIMEOUT) {
            WK_THREAD *thread = CONTAINER(timer, WK_THREAD, Timeout);
#ifdef WK_CM_TRACE
            if (thread->TraceWaitTimer)
                WkCmTraceLog("expireTimers wait timer %p clock %I64u due %I64u (100 ns)",
                    (PVOID)timer, now, (ULONGLONG)timer->DueTime.QuadPart);
#endif
            if (thread->State == THREAD_WAITING) wake(thread, STATUS_TIMEOUT);
            continue;
        }
        if (timer->Period) armTimer(timer, timer->DueTime.QuadPart + (ULONGLONG)timer->Period * 10000);
        timer->Header.SignalState = 1;
        signalObject(&timer->Header);
        if (timer->Dpc)
            WvKeInsertQueueDpc(timer->Dpc, (PVOID)(ULONG_PTR)(ULONG)now, (PVOID)(ULONG_PTR)(ULONG)(now >> 32));
    }
    if (listEmpty(&timerList)) WkPlatArmTimer(0);
    else {
        ULONGLONG next = CONTAINER(timerList.Flink, KTIMER, TimerListEntry)->DueTime.QuadPart;
        ULONGLONG wait = next > now ? (next - now + 9999) : 0;
        ULONG ms = (ULONG)WhUnsignedDiv(wait, 10000);
        WkPlatArmTimer(ms ? ms : 1);
    }
    return expired;
}

/* ------------------------------------------------------------------ */
/* Threads                                                             */
/* ------------------------------------------------------------------ */

static VOID endThread(WK_THREAD *thread, NTSTATUS status)
{
    (void)status;
    thread->State = THREAD_ENDED;
    thread->Header.SignalState = 1;
    signalObject(&thread->Header);
    WkPlatSwitch(thread->Context, passContext);
    /* never resumed */
}

static VOID threadEntry(VOID)
{
    WK_THREAD *thread = current;
    thread->Routine(thread->StartContext);
    endThread(thread, STATUS_SUCCESS);
}

static VOID removeThread(PVOID body)
{
    WK_THREAD *thread = body;
    if (thread->Context) WkPlatFreeContext(thread->Context);
    thread->Context = NULL;
}

/* A thread built but not yet runnable: everything that can fail happens
   here, so a caller can still back out with one dereference. */
static WK_THREAD *newThread(PKSTART_ROUTINE routine, PVOID context)
{
    WK_THREAD *thread = WkObjectCreate(sizeof(WK_THREAD), WK_OBJECT_THREAD, removeThread);
    ULONG token;
    if (!thread) return NULL;
    initHeader(&thread->Header, WK_TYPE_THREAD, sizeof(WK_THREAD) / sizeof(LONG), 0);
    keInitializeTimerEx(&thread->Timeout, NotificationTimer);
    thread->Timeout.Header.Type = WK_TYPE_THREAD_TIMEOUT;
    thread->Routine = routine;
    thread->StartContext = context;
    thread->Blocks = thread->Inline;
    thread->Priority = 8;
    thread->Context = WkPlatNewContext(WK_THREAD_STACK, threadEntry);
    if (!thread->Context) {
        WkObjectDereference(thread);
        return NULL;
    }
    token = WkPlatDisable();
    if (nextThreadId == (ULONG_PTR)-1) {
        WkPlatRestore(token);
        WkObjectDereference(thread);
        return NULL;
    }
    thread->Id = (HANDLE)nextThreadId;
    nextThreadId += 2;
    WkPlatRestore(token);
    return thread;
}

/* Makes it runnable; cannot fail. */
static VOID startThread(WK_THREAD *thread)
{
    /* One reference for running, released when the thread has ended. */
    WkObjectReference(thread);
    thread->State = THREAD_READY;
    listInsertTail(&readyQueue, &thread->ReadyEntry);
    WkPlatRequestPass();
}

NTSTATUS WkSchedCreateThread(PKSTART_ROUTINE routine, PVOID context, PVOID *result)
{
    WK_THREAD *thread = newThread(routine, context);
    if (!thread) return STATUS_INSUFFICIENT_RESOURCES;
    startThread(thread);
    if (result) *result = thread;
    else WkObjectDereference(thread);
    return STATUS_SUCCESS;
}

BOOLEAN WkSchedInThread(VOID) { return current != NULL; }
BOOLEAN WkSchedInPass(VOID) { return inPass; }
PVOID WkSchedCurrentThread(VOID) { return current; }

static NTSTATUS NTAPI psCreateSystemThread(PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES attributes,
    HANDLE process, PCLIENT_ID client, PKSTART_ROUTINE routine, PVOID context)
{
    WK_THREAD *thread;
    (void)access; (void)attributes; (void)process;
    /* The handle is made before the thread can run: a failure here leaves
       no running thread, so the caller may free what the thread would use. */
    thread = newThread(routine, context);
    if (!thread) return STATUS_INSUFFICIENT_RESOURCES;
    *handle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)thread);
    if (!*handle) {
        WkObjectDereference(thread);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (client) {
        client->UniqueProcess = WK_SYSTEM_PROCESS_ID;
        client->UniqueThread = thread->Id;
    }
    startThread(thread);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI psTerminateSystemThread(NTSTATUS status)
{
    if (!current) return STATUS_INVALID_PARAMETER;
    endThread(current, status);
    return STATUS_SUCCESS;
}

PVOID WkSchedSelf(VOID) { return self(); }
static PKTHREAD NTAPI keGetCurrentThread(VOID) { return (PKTHREAD)self(); }
static HANDLE NTAPI psGetCurrentThreadId(VOID) { return current ? current->Id : WK_SYSTEM_THREAD_ID; }
static HANDLE NTAPI psGetCurrentProcessId(VOID) { return WK_SYSTEM_PROCESS_ID; }

static KPRIORITY NTAPI keSetPriorityThread(PKTHREAD thread, KPRIORITY priority)
{
    WK_THREAD *t = (WK_THREAD *)thread;
    KPRIORITY old = t->Priority;
    t->Priority = priority;
    return old;
}

static KPRIORITY NTAPI keQueryPriorityThread(PKTHREAD thread) { return ((WK_THREAD *)thread)->Priority; }

/* KeQueryRuntimeThread (the Windows XP DDK's wdm.h, 7301; WDM 1.20):
 * partial, an approximate accounting of elapsed time, not of the
 * processor's time for the thread (design record 0040, section 3.7). A
 * thread's count is the time of its slices of the pass, the one running
 * included up to now, so a wait is not counted; a slice's time also holds
 * the hardware interrupts and the VMM's own work during it. For a caller
 * outside the threads the value is the passes' time outside the slices,
 * every outside caller's together. The unit is keQueryTimeIncrement's clock
 * tick of 10 ms (the kits read do not state the unit: inference). No WINWDM
 * thread runs in user mode, so UserTime is 0. */
static ULONG sliceStart;               /* when the running thread's slice began */

static ULONG NTAPI keQueryRuntimeThread(PKTHREAD thread, PULONG userTime)
{
    WK_THREAD *t = (WK_THREAD *)thread;
    ULONG ms;
    if (userTime) *userTime = 0;
    if (!t) return 0;
    ms = t->RunMilliseconds;
    if (t == current) ms += WkPlatMilliseconds() - sliceStart;
    return ms / 10;
}

static NTSTATUS NTAPI keDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    WK_THREAD *thread = current;
    (void)mode; (void)alertable;
    if (!thread || WkIrql > APC_LEVEL) {
        ULONGLONG deadline = dueToInterruptTime(interval->QuadPart);
        while (WkSchedInterruptTime() < deadline)
            if (!inPass) WkSchedPass();
        return STATUS_SUCCESS;
    }
    if (interval->QuadPart == 0) {
        /* A yield: behind the other ready threads. */
        KIRQL irql = WkIrql;
        thread->State = THREAD_READY;
        listInsertTail(&readyQueue, &thread->ReadyEntry);
        WkPlatSwitch(thread->Context, passContext);
        WkIrql = irql;
        return STATUS_SUCCESS;
    }
    thread->WaitCount = 0;
#ifdef WK_CM_TRACE
    thread->TraceWaitTimer = FALSE;
#endif
    armTimer(&thread->Timeout, dueToInterruptTime(interval->QuadPart));
    block(thread);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI zwYieldExecution(VOID)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return keDelayExecutionThread(KernelMode, FALSE, &zero);
}

PVOID (*WkSchedWaitObject)(PVOID object, NTSTATUS *refusal) = NULL;

static NTSTATUS NTAPI zwWaitForSingleObject(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    ULONG_PTR object;
    PVOID target;
    NTSTATUS refusal = STATUS_SUCCESS, status;
    if (!WkHandleLookup(handle, WK_HANDLE_OBJECT, &object)) return STATUS_INVALID_HANDLE;
    /* A file object is no dispatcher object: its Event stands for it
     * (design record 0008, section 3.4), held while the wait lasts, so that
     * a close of the handle meanwhile does not free what is waited on. */
    target = WkSchedWaitObject ? WkSchedWaitObject((PVOID)object, &refusal) : NULL;
    if (!NT_SUCCESS(refusal)) return refusal;
    if (!target) return WvKeWaitForSingleObject((PVOID)object, Executive, KernelMode, alertable, timeout);
    status = WvKeWaitForSingleObject(target, Executive, KernelMode, alertable, timeout);
    WkObjectDereference((PVOID)object);
    return status;
}

/* ------------------------------------------------------------------ */
/* The system work queue                                               */
/* ------------------------------------------------------------------ */

static VOID NTAPI workThread(PVOID context)
{
    (void)context;
    for (;;) {
        ULONG token = WkPlatDisable();
        PLIST_ENTRY entry = listRemoveHead(&workQueue);
        WkPlatRestore(token);
        if (!entry) {
            WvKeWaitForSingleObject(&workEvent, Executive, KernelMode, FALSE, NULL);
            continue;
        }
        {
            PWORK_QUEUE_ITEM item = CONTAINER(entry, WORK_QUEUE_ITEM, List);
            item->List.Flink = NULL;
            item->WorkerRoutine(item->Parameter);
        }
    }
}

VOID NTAPI WvExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    ULONG token = WkPlatDisable();
    (void)type;
    listInsertTail(&workQueue, &item->List);
    WkPlatRestore(token);
    WvKeSetEvent(&workEvent, 0, FALSE);
}

typedef struct {
    WORK_QUEUE_ITEM Item;
    PDEVICE_OBJECT Device;
    PIO_WORKITEM_ROUTINE Routine;
    PVOID Context;
} WK_IO_WORKITEM;

static VOID NTAPI ioWorkItemRun(PVOID parameter)
{
    WK_IO_WORKITEM *item = parameter;
    PDEVICE_OBJECT device = item->Device;
    item->Routine(device, item->Context);
    WkObjectDereference(device);
}

static PIO_WORKITEM NTAPI ioAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_IO_WORKITEM *item = WkPoolAllocate(sizeof(*item));
    if (item) item->Device = device;
    return (PIO_WORKITEM)item;
}

static VOID NTAPI ioFreeWorkItem(PIO_WORKITEM work) { WkPoolFree(work); }

/* The device stays referenced until the routine has run (NT does so). */
static VOID NTAPI ioQueueWorkItem(PIO_WORKITEM work, PIO_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    WK_IO_WORKITEM *item = (WK_IO_WORKITEM *)work;
    WkObjectReference(item->Device);
    item->Routine = routine;
    item->Context = context;
    item->Item.WorkerRoutine = ioWorkItemRun;
    item->Item.Parameter = item;
    WvExQueueWorkItem(&item->Item, type);
}

/* ------------------------------------------------------------------ */
/* Interlocked lists (callable from a DPC; the masking also covers an ISR) */
/* ------------------------------------------------------------------ */

static PLIST_ENTRY interlockedInsert(PLIST_ENTRY head, PLIST_ENTRY entry, BOOLEAN tail)
{
    ULONG token = WkPlatDisable();
    PLIST_ENTRY first = listEmpty(head) ? NULL : (tail ? head->Blink : head->Flink);
    if (tail) listInsertTail(head, entry);
    else listInsertBefore(head->Flink, entry);
    WkPlatRestore(token);
    return first;
}

static PLIST_ENTRY interlockedRemoveHead(PLIST_ENTRY head)
{
    ULONG token = WkPlatDisable();
    PLIST_ENTRY entry = listRemoveHead(head);
    WkPlatRestore(token);
    return entry;
}

static PLIST_ENTRY NTAPI exInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock) { (void)lock; return interlockedInsert(head, entry, FALSE); }
static PLIST_ENTRY NTAPI exInterlockedInsertTailList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock) { (void)lock; return interlockedInsert(head, entry, TRUE); }
static PLIST_ENTRY NTAPI exInterlockedRemoveHeadList(PLIST_ENTRY head, PKSPIN_LOCK lock) { (void)lock; return interlockedRemoveHead(head); }
static PLIST_ENTRY FASTCALL exfInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock) { (void)lock; return interlockedInsert(head, entry, FALSE); }
static PLIST_ENTRY FASTCALL exfInterlockedInsertTailList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock) { (void)lock; return interlockedInsert(head, entry, TRUE); }
static PLIST_ENTRY FASTCALL exfInterlockedRemoveHeadList(PLIST_ENTRY head, PKSPIN_LOCK lock) { (void)lock; return interlockedRemoveHead(head); }

/* ------------------------------------------------------------------ */
/* The pass                                                            */
/* ------------------------------------------------------------------ */

BOOLEAN WkSchedInitialize(VOID)
{
    if (initialized) return TRUE;
    listInit(&dpcQueue);
    listInit(&timerList);
    listInit(&readyQueue);
    listInit(&workQueue);
    initHeader(&systemThread.Header, WK_TYPE_THREAD, sizeof(WK_THREAD) / sizeof(LONG), 0);
    systemThread.Blocks = systemThread.Inline;
    systemThread.Priority = 8;
    WkIrql = PASSIVE_LEVEL;
    passCaller = WkPlatNewContext(0, NULL);
    passContext = WkPlatNewContext(WK_THREAD_STACK, passEntry);
    if (!passCaller || !passContext) {
        WkPlatFreeContext(passCaller);
        WkPlatFreeContext(passContext);
        passCaller = passContext = NULL;
        WkPlatDebug("WINWDM: no dispatch stack\r\n");
        return FALSE;
    }
    initialized = TRUE;
    WvKeInitializeEvent(&workEvent, SynchronizationEvent, FALSE);
    WkSchedCreateThread(workThread, NULL, NULL);
    updateTickCount();
    return TRUE;
}

static BOOLEAN passWorked;

static VOID passBody(VOID)
{
    ULONG slices = 0, passStart, inSlices = 0;
    BOOLEAN work = TRUE;
    passWorked = FALSE;
    passStart = WkPlatMilliseconds();
    updateTickCount();
    while (work && slices < WK_PASS_SLICES) {
        PLIST_ENTRY entry;
        work = expireTimers();
        /* The normal pass can be pumped by a caller above PASSIVE_LEVEL. */
        work |= runDpcs(PASSIVE_LEVEL);
        entry = listRemoveHead(&readyQueue);
        if (entry) {
            WK_THREAD *thread = CONTAINER(entry, WK_THREAD, ReadyEntry);
            work = TRUE;
            ++slices;
            current = thread;
            thread->State = THREAD_RUNNING;
            WkIrql = PASSIVE_LEVEL;
            sliceStart = WkPlatMilliseconds();
            WkPlatSwitch(passContext, thread->Context);
            {
                ULONG slice = WkPlatMilliseconds() - sliceStart;
                thread->RunMilliseconds += slice;
                inSlices += slice;
            }
            current = NULL;
            WkIrql = PASSIVE_LEVEL;
            if (thread->State == THREAD_ENDED)
                WkObjectDereference(thread);   /* the running reference */
        }
        passWorked |= work;
    }
    systemThread.RunMilliseconds += WkPlatMilliseconds() - passStart - inSlices;
    if (!listEmpty(&readyQueue) || !listEmpty(&dpcQueue))
        WkPlatRequestPass();
}

static VOID passEntry(VOID)
{
    for (;;) {
        passBody();
        WkPlatSwitch(passContext, passCaller);
    }
}

BOOLEAN WkSchedPass(VOID)
{
    BOOLEAN empty;
    if (!initialized || inPass || dpcBarrier) return FALSE;
    inPass = TRUE;
    passThread = WkPlatCurrentThread();
    WkPlatSwitch(passCaller, passContext);
    empty = !passWorked;
    inPass = FALSE;
    return empty;
}

static WK_ENTRY_STACK *findEntry(ULONG_PTR id)
{
    WK_ENTRY_STACK *entry;
    for (entry = entryStacks; entry && entry->Id != id; entry = entry->Next) ;
    return entry;
}

/* Each backend stack's own routine: its record is that of the VMM thread
 * that first switched here, the only one that ever switches here. */
static VOID gatewayEntry(VOID)
{
    ULONG token = WkPlatDisable();
    WK_ENTRY_STACK *entry = findEntry(WkPlatCurrentThread());
    WkPlatRestore(token);
    for (;;) {
        entry->Result = entry->Action(entry->Argument);
        WkPlatSwitch(entry->Context, entry->Caller);
    }
}

/* The VMM can switch to another caller while a gateway waits on a VMM
 * semaphore. Its stack and return context therefore belong to its thread,
 * not to a global gateway invocation (record 0040, 3.3). */
ULONG WkSchedEntry(ULONG (*action)(PVOID), PVOID argument)
{
    ULONG token = WkPlatDisable(), result;
    ULONG_PTR id = WkPlatCurrentThread();
    WK_ENTRY_STACK *entry = findEntry(id);
    WkPlatRestore(token);
    if (!entry) {
        /* Made unmasked: only this VMM thread adds a record of its handle,
         * and DESTROY_THREAD comes for the handle only once it is gone. */
        entry = WkPoolAllocate(sizeof(*entry));
        if (entry) {
            entry->Context = WkPlatNewContext(WK_THREAD_STACK, gatewayEntry);
            entry->Caller = WkPlatNewContext(0, NULL);
            if (!entry->Context || !entry->Caller) {
                WkPlatFreeContext(entry->Context);
                WkPlatFreeContext(entry->Caller);
                WkPoolFree(entry);
                entry = NULL;
            }
        }
        if (!entry) {
            WkPlatDebug("WINWDM: no gateway stack\r\n");
            return (ULONG)STATUS_INSUFFICIENT_RESOURCES;
        }
        entry->Id = id;
        entry->Depth = 0;
        token = WkPlatDisable();
        entry->Next = entryStacks;
        entryStacks = entry;
        WkPlatRestore(token);
    }
    token = WkPlatDisable();
    if (entry->Depth++) {
        WkPlatRestore(token);
        result = action(argument);
    } else {
        entry->Action = action;
        entry->Argument = argument;
        WkPlatRestore(token);
        WkPlatSwitch(entry->Caller, entry->Context);
        result = entry->Result;
    }
    token = WkPlatDisable();
    --entry->Depth;
    WkPlatRestore(token);
    return result;
}

VOID WK_CDECL WkSchedDestroyThread(ULONG_PTR id)
{
    ULONG token = WkPlatDisable();
    WK_ENTRY_STACK **link = &entryStacks, *entry;
    while (*link && (*link)->Id != id) link = &(*link)->Next;
    entry = *link;
    if (entry && !entry->Depth) *link = entry->Next;
    else entry = NULL;                /* never release a running stack */
    WkPlatRestore(token);
    if (entry) {
        WkPlatFreeContext(entry->Context);
        WkPlatFreeContext(entry->Caller);
        WkPoolFree(entry);
    }
}

/* The pass's VMM thread is in a WINWDM thread or in the pass itself; any
 * other VMM thread is in its gateway entry, as one can be while the pass's
 * VMM thread blocks on a VMM semaphore. An ISR gets what it interrupted. */
static VOID NTAPI ioGetStackLimits(ULONG_PTR *low, ULONG_PTR *high)
{
    ULONG token = WkPlatDisable();
    ULONG_PTR id = WkPlatCurrentThread();
    PVOID context = NULL;
    WK_ENTRY_STACK *entry;
    if (inPass && passThread == id) {
        context = current ? current->Context : passContext;
    } else {
        entry = findEntry(id);
        if (entry && entry->Depth) context = entry->Context;
    }
    WkPlatContextLimits(context, low, high);
    WkPlatRestore(token);
}

static PVOID NTAPI ioGetInitialStack(VOID)
{
    ULONG_PTR low, high;
    ioGetStackLimits(&low, &high);
    return (PVOID)high;
}

VOID WkSchedTick(VOID)
{
    ULONG token;
    PLIST_ENTRY first;
    BOOLEAN request;

    updateTickCount();
    token = WkPlatDisable();
    first = timerList.Flink;
    request = (BOOLEAN)(!listEmpty(&dpcQueue) || (first != &timerList &&
        CONTAINER(first, KTIMER, TimerListEntry)->DueTime.QuadPart <= WkSchedInterruptTime()));
    WkPlatRestore(token);
    if (request) WkPlatRequestPass();
}

typedef enum {
    WK_IDLE_SPIN, WK_IDLE_REFUSED, WK_IDLE_HALTED
} WK_IDLE_RESULT;

static WK_IDLE_RESULT idleAfterPass(volatile LONG *done, ULONGLONG deadline,
    ULONGLONG *spinStart, BOOLEAN *wakeProven)
{
    ULONG token = WkPlatDisable();
    WK_IDLE_RESULT result = WK_IDLE_SPIN;
    if ((token & WK_PLAT_INTERRUPT_FLAG) && WkIrql == PASSIVE_LEVEL && !*done) {
        ULONGLONG now = WkSchedInterruptTime();
        PLIST_ENTRY first = timerList.Flink;
        /* An interrupt could have queued work after the pass ended. */
        if (now < deadline && (*wakeProven || now - *spinStart >= 100000) &&
            listEmpty(&readyQueue) && listEmpty(&dpcQueue) &&
            (first == &timerList || CONTAINER(first, KTIMER, TimerListEntry)->DueTime.QuadPart > now)) {
            if (WkPlatHalt(token, wakeProven)) {
                result = WK_IDLE_HALTED;
            } else {
                result = WK_IDLE_REFUSED;
                *wakeProven = FALSE;
            }
            /* A refusal or a wake with a stalled clock needs fresh progress. */
            if (!*wakeProven) *spinStart = WkSchedInterruptTime();
        }
    }
    WkPlatRestore(token);
    return result;
}

#ifdef WK_CM_TRACE
typedef struct {
    ULONG Halts, Spins, Refusals, StartTicks, Chained, Unproven;
} WK_IDLE_TRACE;

static VOID traceIdle(const WK_IDLE_TRACE *idle, const char *reason)
{
    BOOLEAN armed;
    ULONG ticks = WkPlatTickCount(&armed);
    WkCmTraceLog("WkSchedRunUntil idle %s evidence %lu halts %lu fallbacks %lu refusals %lu callbacks %lu armed %u chained %lu unproven %lu",
        reason, idle->Halts + idle->Refusals, idle->Halts,
        idle->Spins, idle->Refusals, ticks - idle->StartTicks, (unsigned)armed,
        idle->Chained, idle->Unproven);
}
#endif

static BOOLEAN runUntil(volatile LONG *done, ULONG milliseconds, BOOLEAN idle)
{
    ULONGLONG spinStart = WkSchedInterruptTime();
    ULONGLONG deadline = spinStart + (ULONGLONG)milliseconds * 10000;
    BOOLEAN wakeProven = FALSE;
#ifdef WK_CM_TRACE
    BOOLEAN trace = WkCmTraceShutdownActive();
    WK_CM_WAIT_PASSES passes = { 0, 0 };
    WK_IDLE_TRACE idleTrace = { 0 };
    if (trace && idle) {
        BOOLEAN armed;
        idleTrace.StartTicks = WkPlatTickCount(&armed);
    }
    if (trace)
        WkCmTraceLog("WkSchedRunUntil enter clock %I64u deadline %I64u (100 ns) IF %u",
            spinStart, deadline, WkCmTracePhysicalIf());
#endif
    while (!*done) {
        BOOLEAN empty;
        ULONGLONG passTime = WkSchedInterruptTime();
        if (passTime >= deadline) {
#ifdef WK_CM_TRACE
            if (trace)
                WkCmTraceLog("WkSchedRunUntil timeout entered %lu returned %lu clock %I64u deadline %I64u (100 ns) IF %u",
                    passes.Entered, passes.Returned, passTime, deadline, WkCmTracePhysicalIf());
            if (trace && idle) traceIdle(&idleTrace, "timeout");
#endif
            return FALSE;
        }
#ifdef WK_CM_TRACE
        if (trace)
            empty = traceWaitPass("WkSchedRunUntil", &passes, passTime, deadline);
        else
#endif
            empty = WkSchedPass();
        if (idle && empty) {
#ifdef WK_CM_TRACE
            BOOLEAN chained = wakeProven;
#endif
            WK_IDLE_RESULT result = idleAfterPass(done, deadline, &spinStart, &wakeProven);
#ifdef WK_CM_TRACE
            if (trace) {
                if (result == WK_IDLE_HALTED) {
                    if (chained) ++idleTrace.Chained;
                    if (!wakeProven) ++idleTrace.Unproven;
                    if ((++idleTrace.Halts & 255) == 1) traceIdle(&idleTrace, "halt");
                } else {
                    if (result == WK_IDLE_REFUSED) ++idleTrace.Refusals;
                    if ((++idleTrace.Spins & 65535) == 1) traceIdle(&idleTrace, "fallback");
                }
            }
#else
            (void)result;
#endif
        }
    }
#ifdef WK_CM_TRACE
    if (trace)
        WkCmTraceLog("WkSchedRunUntil done entered %lu returned %lu clock %lu ms IF %u",
            passes.Entered, passes.Returned, WkPlatMilliseconds(), WkCmTracePhysicalIf());
    if (trace && idle) traceIdle(&idleTrace, "done");
#endif
    return TRUE;
}

BOOLEAN WkSchedRunUntil(volatile LONG *done, ULONG milliseconds)
{
    return runUntil(done, milliseconds, FALSE);
}

BOOLEAN WkSchedRunUntilIdle(volatile LONG *done, ULONG milliseconds)
{
    return runUntil(done, milliseconds, (BOOLEAN)(WkIrql == PASSIVE_LEVEL));
}

/* PoRequestShutdownEvent: XP wdm.h, 14404. Only backend threads have
 * dispatcher objects whose lifetimes the backend can reference. */
static WK_SHUTDOWN shutdownState;
static KEVENT shutdownEvent;
static BOOLEAN shutdownEventReady;
static VOID shutdownSignal(VOID) { WvKeSetEvent(&shutdownEvent, 0, FALSE); }
static VOID shutdownWait(ULONG count, PVOID *objects, PLARGE_INTEGER timeout)
{
    keWaitForMultipleObjects(count, objects, WaitAll, Executive, KernelMode, FALSE, timeout, NULL);
}
static BOOLEAN shutdownEnded(PVOID object) { return ((WK_THREAD *)object)->State == THREAD_ENDED; }
static VOID shutdownLog(PVOID object)
{
    char line[96];
    /* Pointer identity lets the log distinguish every unfinished thread. */
    static const char hex[] = "0123456789abcdef";
    ULONG_PTR value = (ULONG_PTR)object;
    ULONG i;
    const char *prefix = "WINWDM: shutdown thread ";
    for (i = 0; prefix[i]; ++i) line[i] = prefix[i];
    {
        ULONG n = sizeof(ULONG_PTR) * 2;
        while (n) { --n; line[i++] = hex[(value >> (n * 4)) & 15]; }
    }
    line[i++] = '\r'; line[i++] = '\n'; line[i] = 0;
    WkPlatDebug(line);
}
static const WK_SHUTDOWN_OPS shutdownOps = {
    WkPoolAllocate, WkPoolFree, WkPlatDisable, WkPlatRestore,
    WkObjectReference, WkObjectDereference, WkSchedInterruptTime,
    shutdownSignal, shutdownWait, shutdownEnded, shutdownLog
};
static NTSTATUS NTAPI poRequestShutdownEvent(PVOID *event)
{
    NTSTATUS status;
    WK_THREAD *caller;
    ULONG token;
    if (event) *event = NULL;
    token = WkPlatDisable();
    /* Only a WINWDM thread running in the pass may register. A gateway
     * caller arriving while the pass's VMM thread is blocked on a semaphore
     * must not register the suspended thread (record 0040, 3.7). */
    caller = (inPass && passThread == WkPlatCurrentThread()) ? current : NULL;
    if (caller && !shutdownEventReady) {
        WvKeInitializeEvent(&shutdownEvent, NotificationEvent, FALSE);
        shutdownEventReady = TRUE;
    }
    WkPlatRestore(token);
    if (!caller) return STATUS_INVALID_PARAMETER;
    status = WkShutdownRequest(&shutdownState, &shutdownOps, caller);
    if (NT_SUCCESS(status) && event) *event = &shutdownEvent;
    return status;
}
/* exempt: a thread that is told but never waited for (the PnP thread,
 * whose drivers may ask from their DriverEntry, while the pass runs on a
 * thread of its own); its requests are taken off before the wait. */
VOID WkSchedShutdown(PVOID exempt)
{
    WK_SHUTDOWN_THREAD *kept = NULL, *dropped = NULL, *entry, *next;
    ULONG token;
    if (!shutdownEventReady) {
        WvKeInitializeEvent(&shutdownEvent, NotificationEvent, FALSE);
        shutdownEventReady = TRUE;
    }
    if (exempt) {
        token = WkPlatDisable();
        if (!shutdownState.Begun) {
            for (entry = shutdownState.Threads; entry; entry = next) {
                next = entry->Next;
                if (entry->Thread == exempt) { entry->Next = dropped; dropped = entry; }
                else { entry->Next = kept; kept = entry; }
            }
            shutdownState.Threads = kept;
        }
        WkPlatRestore(token);
        for (entry = dropped; entry; entry = next) {
            next = entry->Next;
            WkObjectDereference(entry->Thread);
            WkPoolFree(entry);
        }
    }
    WkShutdownBegin(&shutdownState, &shutdownOps, current, WK_WAIT_INLINE);
}

/* ------------------------------------------------------------------ */
/* The exports                                                         */
/* ------------------------------------------------------------------ */

const WK_EXPORT WkSchedExports[] = {
    { "KeGetCurrentIrql", (PVOID)keGetCurrentIrql },
    { "KfRaiseIrql", (PVOID)WvKfRaiseIrql },
    { "KfLowerIrql", (PVOID)WvKfLowerIrql },
    { "KeRaiseIrqlToDpcLevel", (PVOID)keRaiseIrqlToDpcLevel },
    { "KeRaiseIrqlToSynchLevel", (PVOID)keRaiseIrqlToSynchLevel },
    { "KeInitializeSpinLock", (PVOID)keInitializeSpinLock },
    { "KfAcquireSpinLock", (PVOID)kfAcquireSpinLock },
    { "KfReleaseSpinLock", (PVOID)kfReleaseSpinLock },
    { "KefAcquireSpinLockAtDpcLevel", (PVOID)kefAcquireSpinLockAtDpcLevel },
    { "KefReleaseSpinLockFromDpcLevel", (PVOID)kefReleaseSpinLockFromDpcLevel },
    { "KeAcquireSpinLockAtDpcLevel", (PVOID)keAcquireSpinLockAtDpcLevel },
    { "KeReleaseSpinLockFromDpcLevel", (PVOID)keReleaseSpinLockFromDpcLevel },
    { "KeAcquireSpinLockRaiseToSynch", (PVOID)keAcquireSpinLockRaiseToSynch },
    { "KeInitializeDpc", (PVOID)WvKeInitializeDpc },
    { "KeInsertQueueDpc", (PVOID)WvKeInsertQueueDpc },
    { "KeRemoveQueueDpc", (PVOID)WvKeRemoveQueueDpc },
    { "KeSetImportanceDpc", (PVOID)keSetImportanceDpc },
    { "KeInitializeEvent", (PVOID)WvKeInitializeEvent },
    { "KeSetEvent", (PVOID)WvKeSetEvent },
    { "KeResetEvent", (PVOID)keResetEvent },
    { "KeClearEvent", (PVOID)WvKeClearEvent },
    { "KeReadStateEvent", (PVOID)keReadStateEvent },
    { "KePulseEvent", (PVOID)kePulseEvent },
    { "KeInitializeSemaphore", (PVOID)keInitializeSemaphore },
    { "KeReleaseSemaphore", (PVOID)keReleaseSemaphore },
    { "KeReadStateSemaphore", (PVOID)keReadStateSemaphore },
    { "KeInitializeMutex", (PVOID)keInitializeMutex },
    { "KeReleaseMutex", (PVOID)keReleaseMutex },
    { "KeReadStateMutex", (PVOID)keReadStateMutex },
    { "ExAcquireFastMutex", (PVOID)exAcquireFastMutex },
    { "ExReleaseFastMutex", (PVOID)exReleaseFastMutex },
    { "ExTryToAcquireFastMutex", (PVOID)exTryToAcquireFastMutex },
    { "ExAcquireFastMutexUnsafe", (PVOID)exAcquireFastMutexUnsafe },
    { "ExReleaseFastMutexUnsafe", (PVOID)exReleaseFastMutexUnsafe },
    { "KeWaitForSingleObject", (PVOID)WvKeWaitForSingleObject },
    { "KeWaitForMultipleObjects", (PVOID)keWaitForMultipleObjects },
    { "KeWaitForMutexObject", (PVOID)keWaitForMutexObject },
    { "ZwWaitForSingleObject", (PVOID)zwWaitForSingleObject },
    { "KeDelayExecutionThread", (PVOID)keDelayExecutionThread },
    { "ZwYieldExecution", (PVOID)zwYieldExecution },
    { "KeInitializeTimer", (PVOID)WvKeInitializeTimer },
    { "KeInitializeTimerEx", (PVOID)keInitializeTimerEx },
    { "KeSetTimer", (PVOID)WvKeSetTimer },
    { "KeSetTimerEx", (PVOID)keSetTimerEx },
    { "KeCancelTimer", (PVOID)WvKeCancelTimer },
    { "KeReadStateTimer", (PVOID)keReadStateTimer },
    { "KeQuerySystemTime", (PVOID)keQuerySystemTime },
    { "KeQueryInterruptTime", (PVOID)keQueryInterruptTime },
    { "KeQueryTimeIncrement", (PVOID)keQueryTimeIncrement },
    { "KeQueryTickCount", (PVOID)keQueryTickCount },
    { "KeTickCount", (PVOID)&tickCount },
    { "PsCreateSystemThread", (PVOID)psCreateSystemThread },
    { "PsTerminateSystemThread", (PVOID)psTerminateSystemThread },
    { "KeGetCurrentThread", (PVOID)keGetCurrentThread },
    { "PsGetCurrentThread", (PVOID)keGetCurrentThread },
    { "PsGetCurrentThreadId", (PVOID)psGetCurrentThreadId },
    { "PsGetCurrentProcessId", (PVOID)psGetCurrentProcessId },
    { "KeSetPriorityThread", (PVOID)keSetPriorityThread },
    { "KeQueryPriorityThread", (PVOID)keQueryPriorityThread },
    { "PoRequestShutdownEvent", (PVOID)poRequestShutdownEvent },
    { "IoGetStackLimits", (PVOID)ioGetStackLimits },
    { "IoGetInitialStack", (PVOID)ioGetInitialStack },
    { "KeQueryRuntimeThread", (PVOID)keQueryRuntimeThread },
    { "ExQueueWorkItem", (PVOID)WvExQueueWorkItem },
    { "IoAllocateWorkItem", (PVOID)ioAllocateWorkItem },
    { "IoQueueWorkItem", (PVOID)ioQueueWorkItem },
    { "IoFreeWorkItem", (PVOID)ioFreeWorkItem },
    { "ExInterlockedInsertHeadList", (PVOID)exInterlockedInsertHeadList },
    { "ExInterlockedInsertTailList", (PVOID)exInterlockedInsertTailList },
    { "ExInterlockedRemoveHeadList", (PVOID)exInterlockedRemoveHeadList },
    { "ExfInterlockedInsertHeadList", (PVOID)exfInterlockedInsertHeadList },
    { "ExfInterlockedInsertTailList", (PVOID)exfInterlockedInsertTailList },
    { "ExfInterlockedRemoveHeadList", (PVOID)exfInterlockedRemoveHeadList },
    { NULL, NULL }
};
