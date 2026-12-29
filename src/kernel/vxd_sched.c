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
#include "wdm600.h"
#include "vxd_plat31.h"
#include "wkseh.h"
#include "wkseh_disp.h"
#include "wdmshutdown.h"

/* Record 0184, section 4.2: the depth of open floating-point pairs, which
 * vxd_fpu.c changes, and the stop it installs. No hosted switch, pass or
 * routine return may leave a pair open. */
volatile ULONG WkFpuDepth = 0;
VOID (*WkFpuStopHook)(ULONG kind, ULONG_PTR p2, ULONG_PTR p3) = NULL;
ULONG WkFpuPassRefusals = 0;

static VOID fpuStop(ULONG kind, ULONG_PTR p2, ULONG_PTR p3)
{
    if (WkFpuStopHook) WkFpuStopHook(kind, p2, p3);
}

static VOID schedSwitch(PVOID from, PVOID to)
{
    if (WkFpuDepth) fpuStop(0x100, (ULONG_PTR)WkSchedCurrentThread(), 0);
    WkPlatSwitch(from, to);
}

/* Header.Type values (the DDK's KOBJECTS). */
#define WK_TYPE_EVENT_NOTIFICATION 0
#define WK_TYPE_EVENT_SYNCHRONIZATION 1
#define WK_TYPE_MUTANT 2
#define WK_TYPE_PROCESS 3
#define WK_TYPE_SEMAPHORE 5
#define WK_TYPE_THREAD 6
#define WK_TYPE_TIMER_NOTIFICATION 8
#define WK_TYPE_TIMER_SYNCHRONIZATION 9
/* A thread's own timeout timer; never seen by drivers. */
#define WK_TYPE_THREAD_TIMEOUT 0x7f

#define WK_THREAD_STACK (16 * 1024)
#define WK_WAIT_INLINE 4
#define WK_MUTANT_LIMIT ((NTSTATUS)0xc0000191UL)
#define WK_ABANDONED_WAIT ((NTSTATUS)0x80)
#define WK_MAX_WAIT 64
#define WK_PASS_SLICES 64
#define WK_SYSTEM_THREAD_ID ((HANDLE)1)

/* The hosted threads belong to one system process of variable class and
 * base priority 8; XP reports a saturated base as an increment of 16. */
#define WK_SYSTEM_BASE_PRIORITY 8
#define WK_PRIORITY_SATURATION 16

enum { THREAD_READY, THREAD_RUNNING, THREAD_WAITING, THREAD_ENDED };

typedef struct _WK_THREAD {
    DISPATCHER_HEADER Header;          /* first, as in NT's KTHREAD: waits on the thread see it */
    LIST_ENTRY ReadyEntry;
    HANDLE Id;
    PVOID Context;
    PKSTART_ROUTINE Routine;
    PVOID StartContext;
    UCHAR State;
    BOOLEAN WaitAll;
#ifdef WK_XP_PRIVATE_TIMERS
    BOOLEAN TimerApcWait;
    ULONG CriticalRegions;
    LIST_ENTRY TimerApcs;
#endif
    NTSTATUS WaitStatus;
    ULONG WaitCount;
    BOOLEAN AllocatedBlocks;
    ULONG CriticalDepth;
    ULONG GuardedDepth;                /* at every level: WkSchedSpinRest asks for it */
    PKWAIT_BLOCK Blocks;
    KWAIT_BLOCK Inline[WK_WAIT_INLINE];
    KTIMER Timeout;
    LONG Priority;
    LONG BoostPriority;
    LONG BasePriority;
    LONG Saturation;                   /* -1, 0 or 1, as XP's KTHREAD.Saturation */
    struct _WK_THREAD *OutsideOwner;   /* dispatcher owner for a stack wait record */
    BOOLEAN HardErrorsDisabled;        /* IoSetThreadHardErrorMode's per-thread flag */
    BOOLEAN DriverMade;                /* by PsCreateSystemThread, not one of this image's */
    ULONGLONG RestChoice;              /* its count when WkSchedSpinRest put it to rest, 0 once it runs again */
    ULONGLONG LastChoice;              /* its count when it last came to run, rested or was made */
    PDEVICE_OBJECT VerifyDevice;       /* IoGetDeviceToVerify's device, referenced */
    ULONG RunMilliseconds;             /* its slices so far (KeQueryRuntimeThread) */
    ULONG TraceShortWaits;
    ULONG TraceWaitTimer;
#if WK_VMM_PORT_TRACE
    BOOLEAN TraceWaitPort;
#endif
} WK_THREAD;

typedef struct {
    WK_THREAD Base;
    UCHAR Activity[16];
} WK_THREAD_600;

volatile KIRQL WkIrql = PASSIVE_LEVEL;

static LIST_ENTRY dpcQueue;
static ULONG dpcDepth, dpcRequests, dpcRequestRate;
#define WK_DPC_QUEUE_DEPTH 4
#define WK_DPC_MINIMUM_RATE 3
#define WK_X86_MAXIMUM_PROCESSORS 32
static PLIST_ENTRY dpcBarrier;
static LIST_ENTRY timerList;
static LIST_ENTRY readyQueue;
static WK_THREAD *current;
static PVOID passContext, passCaller;
static VOID passEntry(VOID);

typedef struct _WK_GATE_PROCESS {
    DISPATCHER_HEADER Header;
    struct _WK_GATE_PROCESS *Next;
    ULONG_PTR Native;
    HANDLE Id;
    ULONG Users;
} WK_GATE_PROCESS;

static WK_GATE_PROCESS *gatewayProcesses;

typedef struct _WK_ENTRY_STACK {
    struct _WK_ENTRY_STACK *Next;
    ULONG_PTR Id;
    ULONG Depth;
    PVOID Context, Caller;
    WK_THREAD *Thread;
    ULONG (*Action)(PVOID);
    PVOID Argument;
    ULONG Result;
    WK_THREAD *Identity;
    WK_GATE_PROCESS *Creator, *Attached;
} WK_ENTRY_STACK;
static WK_ENTRY_STACK *entryStacks;
static WK_ENTRY_STACK *findEntry(ULONG_PTR id);

typedef struct WK_NATIVE_ACTIVITY {
    struct WK_NATIVE_ACTIVITY *Next;
    ULONG_PTR Thread;
    UCHAR Id[16];
} WK_NATIVE_ACTIVITY;
static WK_NATIVE_ACTIVITY *nativeActivities;

typedef struct WK_NATIVE_REGION {
    struct WK_NATIVE_REGION *Next;
    ULONG_PTR Thread;
    ULONG Guarded, Critical;
} WK_NATIVE_REGION;
static WK_NATIVE_REGION *nativeRegions;

typedef struct WK_EXPANDED_STACK {
    struct WK_EXPANDED_STACK *Next;
    ULONG_PTR Thread;
    WK_THREAD *HostedThread;
    PVOID Caller, Context;
    WK_600_CALLOUT Callout;
    PVOID Argument;
} WK_EXPANDED_STACK;
static WK_EXPANDED_STACK *expandedStacks;
static BOOLEAN inPass, eventPass;
static ULONG callerPasses;               /* counted only with the hang log on */
VOID (*WkSchedCallerServe)(VOID) = NULL;
BOOLEAN (*WkSchedLogServe)(VOID) = NULL;
static WK_SCHED_PUMP *pumps;
static ULONG_PTR passThread;             /* the VMM thread in the pass */
static BOOLEAN initialized;
/* The mutexes held on Windows 95, oldest first, in this image's memory: the
 * mutexes lie in the drivers', which may overwrite or free them while they
 * are held, so nothing here follows a link in one (design record 0215,
 * section 3). Read and written with interrupts masked. */
typedef struct {
    PKMUTANT Mutex;
    struct _WK_THREAD *Owner;          /* a hosted thread, or systemThread */
    ULONG_PTR Native;                  /* systemThread: the VMM thread that holds it */
    BOOLEAN ApcDisable;
} WK_HELD_MUTEX;
#define WK_HELD_FIRST 64
static WK_HELD_MUTEX heldFirst[WK_HELD_FIRST], *heldMutexes = heldFirst;
static ULONG heldCount, heldRoom = WK_HELD_FIRST;
static LIST_ENTRY heldLink = { &heldLink, &heldLink };     /* what a held mutex's own entry shows */
static WK_THREAD systemThread;         /* KeGetCurrentThread outside WINWDM threads */
static BOOLEAN dispatcherWait;
static ULONG dispatcherWaitFlags;
static KIRQL dispatcherWaitIrql;
/* Odd IDs cannot alias aligned thread objects. Reserve 1 for systemThread
 * and stop before wrapping so a new thread cannot reuse a live ID. */
static ULONG_PTR nextThreadId = 3;
static ULONG_PTR nextProcessId = 8;

static WK_ENTRY_STACK *findEntry(ULONG_PTR id);

static WK_ENTRY_STACK *identityEntry(VOID)
{
    ULONG_PTR id = WkPlatCurrentThread();
    WK_ENTRY_STACK *entry;
    if (current && passThread == id) return NULL;
    entry = findEntry(id);
    return entry && entry->Depth ? entry : NULL;
}

PVOID WkSchedCurrentProcess(VOID)
{
    WK_ENTRY_STACK *entry;
    entry = identityEntry();
    return entry ? entry->Attached : NULL;
}

static LIST_ENTRY workQueue;
static KEVENT workEvent;
static BOOLEAN workIdle;

static ULONG lastMilliseconds, wraps;
static BOOLEAN clockSuspended;
static ULONGLONG suspendStarted, suspendElapsed;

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

#ifdef WK_XP_PRIVATE_TIMERS
static BOOLEAN deliverTimerApc(WK_THREAD *thread);
static BOOLEAN expireTimerApc(PKTIMER timer);
static VOID rundownTimerApcs(WK_THREAD *thread);
#endif

static VOID wake(WK_THREAD *thread, NTSTATUS status);
static LONG NTAPI keSetBasePriorityThread(PKTHREAD thread, LONG increment);
static VOID cancelTimer(PKTIMER timer);
static VOID handoffDispatcher(ULONG flags);
static VOID restoreDispatcher(VOID);
static BOOLEAN win95(VOID);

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

static ULONGLONG sampleMilliseconds(VOID)
{
    ULONG now = WkPlatMilliseconds();
    if (now < lastMilliseconds) ++wraps;
    lastMilliseconds = now;
    return ((ULONGLONG)wraps << 32) | now;
}

static ULONGLONG milliseconds64(VOID)
{
    ULONG token = WkPlatDisable();
    ULONGLONG value = sampleMilliseconds();
    WkPlatRestore(token);
    return value;
}

ULONGLONG WkSchedInterruptTime(VOID) { return milliseconds64() * 10000; }
ULONGLONG Wk600InterruptTime(VOID)
{
    ULONG token = WkPlatDisable();
    ULONGLONG result = (clockSuspended ? suspendStarted : WkSchedInterruptTime()) - suspendElapsed;
    WkPlatRestore(token);
    return result;
}

/* CONFIGMG's successful APM transition brackets the period to subtract
 * from VMM Get_System_Time, including any clock correction on resume. */
VOID WkSchedSuspendClock(BOOLEAN suspended)
{
    ULONG token = WkPlatDisable();
    if (suspended != clockSuspended) {
        ULONGLONG now = WkSchedInterruptTime();
        if (suspended) suspendStarted = now;
        else suspendElapsed += now - suspendStarted;
        clockSuspended = suspended;
    }
    WkPlatRestore(token);
}

static ULONGLONG updateTickCount(VOID)
{
    ULONG token = WkPlatDisable();
    ULONGLONG ticks = WhUnsignedDiv(sampleMilliseconds(), 10);
    tickCount.High2Time = (LONG)(ticks >> 32);
    tickCount.LowPart = (ULONG)ticks;
    tickCount.High1Time = (LONG)(ticks >> 32);
    WkPlatRestore(token);
    return ticks;
}

VOID NTAPI WvKeQuerySystemTime(PLARGE_INTEGER time)
{
    time->QuadPart = (LONGLONG)(WkPlatBootSystemTime() + WkSchedInterruptTime());
}

static ULONGLONG NTAPI keQueryInterruptTime(VOID) { return WkSchedInterruptTime(); }

/* The tick is 10 ms: KeTickCount counts it and drivers multiply by this. */
static ULONG NTAPI keQueryTimeIncrement(VOID) { return 100000; }

static VOID NTAPI keQueryTickCount(PLARGE_INTEGER count)
{
    count->QuadPart = (LONGLONG)updateTickCount();
}

/* An NT due time to absolute interrupt time: negative is relative, in
 * 100 ns; positive is absolute system time. */
static ULONGLONG dueToInterruptTime(LONGLONG due)
{
    ULONGLONG now = WkSchedInterruptTime();
    if (due < 0) return now - (ULONGLONG)due;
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
    if (win95() && old > DISPATCH_LEVEL && irql <= DISPATCH_LEVEL)
        WvKfLowerIrql(irql);
    else
        WkIrql = irql;
    return old;
}

VOID FASTCALL WvKfLowerIrql(KIRQL irql)
{
    if (win95() && WkIrql <= DISPATCH_LEVEL && irql > DISPATCH_LEVEL) {
        WvKfRaiseIrql(irql);
        return;
    }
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
    ++dpcDepth;
    ++dpcRequests;
    request = (BOOLEAN)(dpc->Importance != LowImportance ||
        (win95() && (dpcDepth >= WK_DPC_QUEUE_DEPTH || dpcRequestRate < WK_DPC_MINIMUM_RATE)));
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
        --dpcDepth;
        dpc->DpcData = NULL;
    }
    WkPlatRestore(token);
    return queued;
}

static VOID NTAPI keSetImportanceDpc(PRKDPC dpc, KDPC_IMPORTANCE importance) { dpc->Importance = (UCHAR)importance; }
/* The explicit x86 target is encoded even on a UP scheduler. */
static VOID NTAPI keSetTargetProcessorDpc(PRKDPC dpc, CCHAR number)
{
    dpc->Number = (UCHAR)(number + WK_X86_MAXIMUM_PROCESSORS);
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
        --dpcDepth;
        dpc = CONTAINER(entry, KDPC, DpcListEntry);
        dpc->DpcData = NULL;
        a1 = dpc->SystemArgument1;
        a2 = dpc->SystemArgument2;
        WkIrql = DISPATCH_LEVEL;
        WkPlatRestore(token);
        {
            ULONG depth = WkFpuDepth;
            dpc->DeferredRoutine(dpc, dpc->DeferredContext, a1, a2);
            if (WkFpuDepth > depth) fpuStop(0x102, (ULONG_PTR)dpc, (ULONG_PTR)dpc->DeferredRoutine);
        }
        WkIrql = resumeIrql;
        ran = TRUE;
    }
}

/* XP DDK 5.1.2600.1106, inc/ddk/wdm/wxp/wdm.h:7113.
 * A PASSIVE_LEVEL caller on this UP scheduler cannot overlap a running
 * DPC. Keep later insertions on the far side of the marker, even at high
 * importance, so a DPC that requeues itself cannot delay the barrier.
 * VMM callbacks outside this queue are outside the drain.
 * A caller that lowered IRQL inside a floating-point pair cannot be given
 * the drain, which would run other drivers' DPCs in it, nor be told that it
 * was made: it stops, as at a wait (record 0184, section 4.2). */
VOID NTAPI Wk600FlushQueuedDpcs(VOID)
{
    LIST_ENTRY barrier;
    ULONG token = WkPlatDisable();

    if (!initialized || WkIrql != PASSIVE_LEVEL) {
        WkPlatRestore(token);
        return;
    }
    if (WkFpuDepth && dpcQueue.Flink != &dpcQueue) {
        WkPlatRestore(token);
        fpuStop(0x100, (ULONG_PTR)WkSchedCurrentThread(), 0);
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

/* The flush barrier and the base-priority setter are bound without the
 * option on 95: both do what XP's do for the hosted queue and the hosted
 * threads (record 0090, sections 3.3 and 3.4). */
PVOID WkVxdXpDpcLookup(BOOLEAN halModule, BOOLEAN optedIn,
                      const char *name, int (*same)(const char *, const char *))
{
    VOID (NTAPI *flush)(VOID) = Wk600FlushQueuedDpcs;
    (void)optedIn;
    if (!WkPlat31IsWindows95()) return NULL;
    if (halModule) {
        if (same(name, "KeAcquireSpinLock")) return (PVOID)keAcquireSpinLock;
        if (same(name, "KeReleaseSpinLock")) return (PVOID)keReleaseSpinLock;
    } else {
        if (same(name, "Exfi386InterlockedDecrementLong"))
            return (PVOID)exfi386InterlockedDecrementLong;
        if (same(name, "KeFlushQueuedDpcs")) return (PVOID)flush;
        if (same(name, "KeSetTargetProcessorDpc"))
            return (PVOID)keSetTargetProcessorDpc;
        if (same(name, "KeSetBasePriorityThread"))
            return (PVOID)keSetBasePriorityThread;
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

static BOOLEAN win95(VOID) { return WkPlat31IsWindows95(); }

/* A VMM service called by the active slice can let another gateway run. */
static WK_THREAD *dispatcherThread(VOID)
{
    /* One read of current: the guard and the answer must name one thread. */
    WK_THREAD *thread = current;
    if (win95() && thread && passThread != WkPlatCurrentThread()) return NULL;
    return thread;
}

static ULONG findHeld(PKMUTANT mutex)
{
    ULONG i;
    for (i = 0; i < heldCount && heldMutexes[i].Mutex != mutex; ++i) ;
    return i;
}

#ifdef WK_HOST_TEST
ULONG WkSchedTestHeld(VOID) { return heldCount; }
#endif

static VOID dropHeld(ULONG at)
{
    for (--heldCount; at < heldCount; ++at) heldMutexes[at] = heldMutexes[at + 1];
}

/* With no record left the mutex is held all the same, and by its marker
 * alone: its owner releases it, but nothing abandons it at the owner's end,
 * it does not count for KeAreApcsDisabled, and any native thread passes for
 * the native owner. */
static VOID recordHeld(PKMUTANT mutex, struct _WK_THREAD *owner)
{
    ULONG at = findHeld(mutex);
    if (at == heldRoom) return;
    if (at == heldCount) ++heldCount;
    heldMutexes[at].Mutex = mutex;
    heldMutexes[at].Owner = owner;
    heldMutexes[at].Native = owner == &systemThread ? WkPlatCurrentThread() : 0;
    heldMutexes[at].ApcDisable = mutex->ApcDisable != 0;
}

/* Twice the room before half of it is used up; from a caller that may
 * allocate, not from the wait that takes a mutex. */
static VOID growHeld(VOID)
{
    ULONG room = heldRoom, i, token;
    WK_HELD_MUTEX *more, *old;
    if (heldCount < room / 2) return;
    more = WkPoolAllocate(2 * room * sizeof(*more));
    if (!more) return;
    token = WkPlatDisable();
    old = heldMutexes;
    if (room == heldRoom) {
        for (i = 0; i < heldCount; ++i) more[i] = old[i];
        heldMutexes = more;
        heldRoom = 2 * room;
    } else old = more;                 /* grown meanwhile */
    WkPlatRestore(token);
    if (old != heldFirst) WkPoolFree(old);
}

/* systemThread is a native-owner marker; the record names the VMM thread. */
static BOOLEAN mutexOwnedBy(PKMUTANT mutex, WK_THREAD *thread)
{
    ULONG token, at;
    BOOLEAN owned = mutex->OwnerThread == (struct _KTHREAD *)thread;
    if (!owned || thread != &systemThread || !win95()) return owned;
    token = WkPlatDisable();
    at = findHeld(mutex);
    owned = at == heldCount || heldMutexes[at].Native == WkPlatCurrentThread();
    WkPlatRestore(token);
    return owned;
}

static VOID unlinkMutant(PKMUTANT mutex)
{
    ULONG token = WkPlatDisable(), at = findHeld(mutex);
    if (at != heldCount) dropHeld(at);
    WkPlatRestore(token);
    mutex->MutantListEntry.Flink = mutex->MutantListEntry.Blink = NULL;
    mutex->OwnerThread = NULL;
}

static BOOLEAN mutantAtLimit(DISPATCHER_HEADER *object, WK_THREAD *thread)
{
    return object->Type == WK_TYPE_MUTANT && object->SignalState == (-2147483647L - 1) &&
        win95() && mutexOwnedBy((PKMUTANT)object, thread);
}

static BOOLEAN signalled(DISPATCHER_HEADER *object, WK_THREAD *thread)
{
    if (object->Type == WK_TYPE_MUTANT)
        return object->SignalState > 0 || mutexOwnedBy((PKMUTANT)object, thread);
    return object->SignalState > 0;
}

/* Take what a satisfied wait consumes. */
static BOOLEAN consume(DISPATCHER_HEADER *object, WK_THREAD *thread)
{
    switch (object->Type) {
    case WK_TYPE_EVENT_SYNCHRONIZATION:
    case WK_TYPE_TIMER_SYNCHRONIZATION:
        object->SignalState = 0;
        break;
    case WK_TYPE_SEMAPHORE:
        --object->SignalState;
        break;
    case WK_TYPE_MUTANT: {
        PKMUTANT mutex = (PKMUTANT)object;
        BOOLEAN abandoned = FALSE;
        if (win95() && object->SignalState == 1) {
            ULONG token = WkPlatDisable();
            recordHeld(mutex, thread);
            WkPlatRestore(token);
            mutex->MutantListEntry.Flink = mutex->MutantListEntry.Blink = &heldLink;
            abandoned = mutex->Abandoned;
            mutex->Abandoned = FALSE;
        }
        --object->SignalState;
        mutex->OwnerThread = (PKTHREAD)thread;
        return abandoned;
    }
    default:
        break;
    }
    return FALSE;
}

static VOID unlinkWaits(WK_THREAD *thread)
{
    ULONG i;
    for (i = 0; i < thread->WaitCount; ++i)
        if (thread->Blocks[i].WaitListEntry.Flink)
            listRemove(&thread->Blocks[i].WaitListEntry);
}

static KPRIORITY effectivePriority(WK_THREAD *thread)
{
    return thread->BoostPriority > thread->Priority ? thread->BoostPriority : thread->Priority;
}

static VOID boostWaiter(WK_THREAD *thread, KPRIORITY increment)
{
    /* From the thread's base, as XP's unwait boost (its initial base is 8,
     * KeSetBasePriorityThread moves it). */
    if (increment > 0 && thread->Priority < 16) {
        KPRIORITY boosted = increment < 15 - thread->BasePriority ? thread->BasePriority + increment : 15;
        if (boosted > effectivePriority(thread)) thread->BoostPriority = boosted;
    }
}

/* Try to satisfy a waiting thread now; TRUE when it was woken. An
 * outside wait's record acquires for its owner and is not boosted: the
 * caller it stands for is not scheduled here. */
static BOOLEAN trySatisfy(WK_THREAD *thread, KPRIORITY increment)
{
    ULONG i;
    WK_THREAD *owner = thread->OutsideOwner ? thread->OutsideOwner : thread;
    if (thread->State != THREAD_WAITING) return FALSE;
    if (thread->OutsideOwner) increment = 0;
    for (i = 0; i < thread->WaitCount; ++i) {
        DISPATCHER_HEADER *object = thread->Blocks[i].Object;
        if (mutantAtLimit(object, owner)) {
            wake(thread, WK_MUTANT_LIMIT);
            return TRUE;
        }
        if (!signalled(object, owner)) {
            if (thread->WaitAll) return FALSE;
        } else if (!thread->WaitAll) {
            NTSTATUS base = consume(object, owner) ? WK_ABANDONED_WAIT : STATUS_WAIT_0;
            boostWaiter(thread, increment);
            wake(thread, base + (NTSTATUS)i);
            return TRUE;
        }
    }
    if (thread->WaitAll) {
        BOOLEAN abandoned = FALSE;
        for (i = 0; i < thread->WaitCount; ++i)
            abandoned |= consume(thread->Blocks[i].Object, owner);
        boostWaiter(thread, increment);
        wake(thread, abandoned ? WK_ABANDONED_WAIT : STATUS_SUCCESS);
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
    if (head->Flink != head && CONTAINER(head->Flink, KWAIT_BLOCK, WaitListEntry)->Object != object) return FALSE;
    if (head->Blink != head && CONTAINER(head->Blink, KWAIT_BLOCK, WaitListEntry)->Object != object) return FALSE;
    return TRUE;
}

/* After an object became signalled: wake whom it satisfies, in order. */
static VOID signalObject(DISPATCHER_HEADER *object, KPRIORITY increment)
{
    PLIST_ENTRY entry;
    ensureList(object);
    if (!listUsable(object)) {
        WkPlatDebug("WINWDM: a wait list is not usable, nothing woken from it\r\n");
        return;
    }
    entry = object->WaitListHead.Flink;
    while (entry != &object->WaitListHead && object->SignalState > 0) {
        PKWAIT_BLOCK block = CONTAINER(entry, KWAIT_BLOCK, WaitListEntry);
        entry = entry->Flink;
        if (trySatisfy((WK_THREAD *)block->Thread, increment))
            entry = object->WaitListHead.Flink;   /* the list changed */
    }
}

static VOID resetWaitBlocks(WK_THREAD *thread)
{
    if (thread->AllocatedBlocks) WkPoolFree(thread->Blocks);
    thread->AllocatedBlocks = FALSE;
    thread->Blocks = thread->Inline;
    thread->WaitCount = 0;
}

static VOID wake(WK_THREAD *thread, NTSTATUS status)
{
    unlinkWaits(thread);
    /* Waking may run under the interrupt mask. The waiter owns any pool
     * wait blocks until it resumes. */
    thread->WaitCount = 0;
    thread->WaitStatus = status;
    thread->State = THREAD_READY;
    /* The outside caller already runs on its own stack. */
    if (thread->OutsideOwner) return;
    cancelTimer(&thread->Timeout);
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
    schedSwitch(thread->Context, passContext);
    WkIrql = irql;
    return thread->WaitStatus;
}

static VOID armTimer(PKTIMER timer, ULONGLONG due);

typedef struct {
    ULONG Entered, Returned;
} WK_CM_WAIT_PASSES;

static BOOLEAN traceWaitPass(const char *wait, WK_CM_WAIT_PASSES *passes, ULONGLONG now,
    ULONGLONG deadline, BOOLEAN port, BOOLEAN ring)
{
    /* A stopped clock must not suppress the progress samples. */
    BOOLEAN empty;
    BOOLEAN sample = (++passes->Entered & 0xffffUL) == 1;

    (void)port;
    if (sample)
        WkCmTracePair(port, ring, "%s pass enter entered %lu returned %lu clock %I64u deadline %I64u (100 ns) IF %u",
            wait, passes->Entered, passes->Returned, now, deadline, WkCmTracePhysicalIf());
    empty = WkSchedPass();
    ++passes->Returned;
    ring = ring && (WK_VMM_TRACE_MASK & WK_TRACE_IRP);
    if (sample && (port || ring))
        WkCmTracePair(port, ring, "%s pass return entered %lu returned %lu pre-pass clock %I64u deadline %I64u (100 ns) IF %u",
            wait, passes->Entered, passes->Returned, now, deadline, WkCmTracePhysicalIf());
    return empty;
}

static NTSTATUS prepareWait(WK_THREAD *thread, ULONG count, DISPATCHER_HEADER **objects,
    BOOLEAN all, PKWAIT_BLOCK blocks)
{
    ULONG i;
    thread->WaitAll = all;
    thread->WaitCount = count;
    thread->Blocks = thread->Inline;
    if (blocks && win95()) {
        thread->Blocks = blocks;
    } else if (count > WK_WAIT_INLINE) {
        thread->Blocks = WkPoolAllocate(count * sizeof(KWAIT_BLOCK));
        if (!thread->Blocks) {
            resetWaitBlocks(thread);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        thread->AllocatedBlocks = TRUE;
    }
    for (i = 0; i < count; ++i) {
        PKWAIT_BLOCK b = &thread->Blocks[i];
        b->Thread = (PKTHREAD)thread;
        b->Object = objects[i];
        b->NextWaitBlock = &thread->Blocks[i + 1 == count ? 0 : i + 1];
        b->WaitKey = (USHORT)i;
        b->WaitType = (USHORT)(all ? WaitAll : WaitAny);
        b->WaitListEntry.Flink = b->WaitListEntry.Blink = NULL;
    }
    return STATUS_SUCCESS;
}

/* An outside wait can use the same object lists as a hosted thread.
 * The shared system record's mutex ownership names the VMM thread that
 * acquires. For those mutexes, or an unusable list (record 0052), poll
 * on the requesting stack as before. */
static BOOLEAN queueOutsideWait(WK_THREAD *waiter, WK_THREAD *owner, ULONG count,
    DISPATCHER_HEADER **objects, BOOLEAN all, PKWAIT_BLOCK blocks)
{
    ULONG i, token;
    for (i = 0; i < count; ++i) {
        if (owner == &systemThread && objects[i]->Type == WK_TYPE_MUTANT) return FALSE;
    }
    waiter->OutsideOwner = owner;
    waiter->AllocatedBlocks = FALSE;
    if (!NT_SUCCESS(prepareWait(waiter, count, objects, all, blocks))) return FALSE;

    token = WkPlatDisable();
    for (i = 0; i < count; ++i) {
        ensureList(objects[i]);
        if (!listUsable(objects[i])) {
            WkPlatRestore(token);
            resetWaitBlocks(waiter);
            return FALSE;
        }
    }
    waiter->State = THREAD_WAITING;
    for (i = 0; i < count; ++i)
        listInsertTail(&objects[i]->WaitListHead, &waiter->Blocks[i].WaitListEntry);
    WkPlatRestore(token);
    return TRUE;
}

/* A wait from outside a WINWDM thread: the caller's own stack keeps the
 * wait while passes run here, which only a context outside the pass can
 * do (System_Exit, a Win32 caller of DeviceIoControl, a host test). */
static NTSTATUS waitOutsideThread(ULONG count, DISPATCHER_HEADER **objects, BOOLEAN all,
    PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks, WK_THREAD *thread)
{
    ULONGLONG deadline = timeout ? dueToInterruptTime(timeout->QuadPart) : 0;
    WK_CM_WAIT_PASSES passes = { 0, 0 };
    WK_THREAD waiter;
    BOOLEAN queued = FALSE;
    BOOLEAN canQueue = win95();
    NTSTATUS status;
    WkSehZero(&waiter, sizeof(waiter));
    for (;;) {
        ULONG i, ready = 0;
        ULONGLONG now = 0;
        if (queued) {
            ULONG token = WkPlatDisable();
            /* A direct store of SignalState can still satisfy the poll. */
            trySatisfy(&waiter, 0);
            if (waiter.State != THREAD_WAITING) {
                status = waiter.WaitStatus;
                WkPlatRestore(token);
                break;
            }
            if (timeout && (now = WkSchedInterruptTime()) >= deadline) {
                unlinkWaits(&waiter);
                status = STATUS_TIMEOUT;
                WkPlatRestore(token);
                break;
            }
            WkPlatRestore(token);
        } else {
            for (i = 0; i < count; ++i) {
                if (mutantAtLimit(objects[i], thread)) return WK_MUTANT_LIMIT;
                if (!signalled(objects[i], thread)) {
                    if (all) break;
                } else {
                    if (!all) {
                        NTSTATUS base = consume(objects[i], thread) ? WK_ABANDONED_WAIT : STATUS_WAIT_0;
                        return base + (NTSTATUS)i;
                    }
                    ++ready;
                }
            }
            if (all && ready == count) {
                BOOLEAN abandoned = FALSE;
                for (i = 0; i < count; ++i) abandoned |= consume(objects[i], thread);
                return abandoned ? WK_ABANDONED_WAIT : STATUS_SUCCESS;
            }
        }
        if (!queued && timeout &&
            (timeout->QuadPart == 0 || (now = WkSchedInterruptTime()) >= deadline))
            return STATUS_TIMEOUT;
        if (inPass) {
            WkPlatDebug("WINWDM: wait refused at DISPATCH_LEVEL\r\n");
            if (!queued) return STATUS_INVALID_PARAMETER;
            {
                ULONG token = WkPlatDisable();
                unlinkWaits(&waiter);
                WkPlatRestore(token);
            }
            status = STATUS_INVALID_PARAMETER;
            break;
        }
        if (!queued && canQueue) {
            queued = queueOutsideWait(&waiter, thread, count, objects, all, blocks);
            canQueue = FALSE;
            if (queued) continue;
        }
        {
            BOOLEAN ring = (WK_VMM_TRACE_MASK & WK_TRACE_IRP) != 0;
            if ((WK_VMM_PORT_TRACE || ring) && timeout && WkCmTraceShutdownActive())
                traceWaitPass("waitOutsideThread", &passes, now, deadline, WK_VMM_PORT_TRACE, ring);
            else
                WkSchedPass();
        }
    }
    /* The signal path may have removed the links inside the mask. Pool
     * storage belongs to this stack until the outside call returns. */
    resetWaitBlocks(&waiter);
    return status;
}

static NTSTATUS waitObjectsCore(ULONG count, DISPATCHER_HEADER **objects, BOOLEAN all,
    PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    WK_THREAD *thread;
    NTSTATUS status;
    ULONG i;
    restoreDispatcher();
    if (!count || count > WK_MAX_WAIT) return STATUS_INVALID_PARAMETER;
    thread = dispatcherThread();
    if (!thread || WkIrql > APC_LEVEL)
        return waitOutsideThread(count, objects, all, timeout, blocks,
            thread && win95() ? thread : &systemThread);
    if (WkIrql == PASSIVE_LEVEL && win95()) growHeld();
    status = prepareWait(thread, count, objects, all, blocks);
    if (!NT_SUCCESS(status)) return status;
    thread->State = THREAD_WAITING;
    if (trySatisfy(thread, 0)) {
        /* Satisfied at once: wake() queued it as ready; take it back. */
        listRemove(&thread->ReadyEntry);
        thread->State = THREAD_RUNNING;
        resetWaitBlocks(thread);
        return thread->WaitStatus;
    }
    if (timeout && timeout->QuadPart == 0) {
        thread->State = THREAD_RUNNING;
        resetWaitBlocks(thread);
        return STATUS_TIMEOUT;
    }
    for (i = 0; i < count; ++i) {
        ensureList(objects[i]);
        if (!listUsable(objects[i])) {
            /* Refused before any block is queued: nothing is left behind. */
            WkPlatDebug("WINWDM: a wait refused, the wait list is not usable\r\n");
            thread->State = THREAD_RUNNING;
            resetWaitBlocks(thread);
            return STATUS_INVALID_PARAMETER;
        }
    }
    for (i = 0; i < count; ++i)
        listInsertTail(&objects[i]->WaitListHead, &thread->Blocks[i].WaitListEntry);
    if (timeout) {
        ULONGLONG due = dueToInterruptTime(timeout->QuadPart);
        BOOLEAN ring = (WK_VMM_TRACE_MASK & WK_TRACE_IRP) != 0;
        thread->TraceWaitTimer = 0;
#if WK_VMM_PORT_TRACE
        thread->TraceWaitPort = FALSE;
#endif
        if ((WK_VMM_PORT_TRACE || ring) && WkCmTraceShutdownActive()) {
            /* The shutdown drain can arm hundreds of 20 ms waits. */
            static ULONG waits;
            if (timeout->QuadPart < -200000 || timeout->QuadPart >= 0 ||
                (++thread->TraceShortWaits & 63) == 1) {
#if WK_VMM_PORT_TRACE
                thread->TraceWaitPort = TRUE;
                WkCmTracePort("waitObjects arm timer %p object %p clock %lu ms due %I64u (100 ns)",
                    (PVOID)&thread->Timeout, (PVOID)objects[0], lastMilliseconds, due);
#endif
                if (ring) {
                    thread->TraceWaitTimer = ++waits;
                    WkCmTraceRing("waitObjects arm timer %lu clock %lu ms due %I64u (100 ns)",
                        thread->TraceWaitTimer, lastMilliseconds, due);
                }
            }
        }
        armTimer(&thread->Timeout, due);
    }
    status = block(thread);
    resetWaitBlocks(thread);
    return status;
}

static NTSTATUS waitObjects(ULONG count, DISPATCHER_HEADER **objects, BOOLEAN all,
    PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    NTSTATUS status = waitObjectsCore(count, objects, all, timeout, blocks);
    if (status == WK_MUTANT_LIMIT) WkExRaiseStatus((ULONG)status);
    return status;
}

#ifndef STATUS_KERNEL_APC
#define STATUS_KERNEL_APC ((NTSTATUS)0x100L)
#endif

/* A timer completion is delivered only on the issuer's own stack. */
static NTSTATUS waitWithTimerApcs(ULONG count, DISPATCHER_HEADER **objects, BOOLEAN all,
    PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
#ifdef WK_XP_PRIVATE_TIMERS
    WK_THREAD *thread = current;
    if (thread && !thread->CriticalRegions && passThread == WkPlatCurrentThread() &&
        WkIrql == PASSIVE_LEVEL) {
        ULONGLONG deadline = timeout ? dueToInterruptTime(timeout->QuadPart) : 0;
        LARGE_INTEGER remaining;
        NTSTATUS status;
        for (;;) {
            deliverTimerApc(thread);
            if (timeout) {
                ULONGLONG now = WkSchedInterruptTime();
                remaining.QuadPart = deadline > now ? (LONGLONG)(now - deadline) : 0;
                timeout = &remaining;
            }
            thread->TimerApcWait = TRUE;
            status = waitObjects(count, objects, all, timeout, blocks);
            thread->TimerApcWait = FALSE;
            if (status != STATUS_KERNEL_APC) break;
        }
        return status;
    }
#endif
    return waitObjects(count, objects, all, timeout, blocks);
}

NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    DISPATCHER_HEADER *header = object;
    (void)reason; (void)mode; (void)alertable;
    return waitWithTimerApcs(1, &header, FALSE, timeout, NULL);
}

VOID WkSchedPark(PRKEVENT event, ULONG ticks)
{
    DISPATCHER_HEADER *header = &event->Header;
    LARGE_INTEGER timeout;
    timeout.QuadPart = -(LONGLONG)ticks;
    (void)waitObjects(1, &header, FALSE, &timeout, NULL);
}

static NTSTATUS NTAPI keWaitForMultipleObjects(ULONG count, PVOID objects[], WAIT_TYPE type,
    KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout,
    PKWAIT_BLOCK blocks)
{
    (void)reason; (void)mode; (void)alertable;
    return waitWithTimerApcs(count, (DISPATCHER_HEADER **)objects, (BOOLEAN)(type == WaitAll), timeout,
        blocks);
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
    LONG previous;
    ULONG flags = 0;
    BOOLEAN hosted95 = win95();
    if (hosted95) {
        flags = WkPlatDisable();
        if (wait) handoffDispatcher(flags);
    }
    previous = event->Header.SignalState;
    event->Header.SignalState = 1;
    if (!hosted95 || previous == 0)
        signalObject(&event->Header, hosted95 ? increment : 0);
    if (hosted95 && !wait) WkPlatRestore(flags);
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
    LONG previous;
    if (win95()) {
        ULONG flags = WkPlatDisable();
        if (wait) handoffDispatcher(flags);
        previous = event->Header.SignalState;
        if (previous == 0) {
            event->Header.SignalState = 1;
            signalObject(&event->Header, increment);
        }
        event->Header.SignalState = 0;
        if (!wait) WkPlatRestore(flags);
    } else {
        previous = WvKeSetEvent(event, increment, wait);
        event->Header.SignalState = 0;
    }
    return previous;
}

/* The next wait consumes the handoff before it can block or return.
 * On this UP backend, masking interrupts also excludes the VMM pass. */
static VOID handoffDispatcher(ULONG flags)
{
    if (dispatcherWait) return;
    dispatcherWaitFlags = flags;
    dispatcherWaitIrql = WkIrql;
    WkIrql = DISPATCH_LEVEL;
    dispatcherWait = TRUE;
}

static VOID restoreDispatcher(VOID)
{
    if (!dispatcherWait) return;
    WkIrql = dispatcherWaitIrql;
    dispatcherWait = FALSE;
    WkPlatRestore(dispatcherWaitFlags);
}

/* Semaphores. */
static VOID NTAPI keInitializeSemaphore(PRKSEMAPHORE semaphore, LONG count, LONG limit)
{
    initHeader(&semaphore->Header, WK_TYPE_SEMAPHORE, sizeof(KSEMAPHORE) / sizeof(LONG), count);
    semaphore->Limit = limit;
}

static LONG NTAPI keReleaseSemaphore(PRKSEMAPHORE semaphore, KPRIORITY increment, LONG adjustment, BOOLEAN wait)
{
    BOOLEAN hosted95 = win95();
    ULONG flags = hosted95 ? WkPlatDisable() : 0;
    LONG previous = semaphore->Header.SignalState;
    (void)increment;                   /* no boost: design record 0212, section 4 */
    if (adjustment < 0 || (!hosted95 && adjustment == 0) ||
        (LONGLONG)previous + adjustment > semaphore->Limit) {
        if (hosted95) {
            WkPlatRestore(flags);
            restoreDispatcher();
            WkExRaiseStatus(0xc0000047UL); /* STATUS_SEMAPHORE_LIMIT_EXCEEDED */
        } else WkPlatDebug("WINWDM: semaphore limit exceeded\r\n");
        return previous;
    }
    if (wait && hosted95) handoffDispatcher(flags);
    semaphore->Header.SignalState = previous + adjustment;
    if (adjustment) signalObject(&semaphore->Header, 0);
    if (hosted95 && !wait) WkPlatRestore(flags);
    return previous;
}

static LONG NTAPI keReadStateSemaphore(PRKSEMAPHORE semaphore) { return semaphore->Header.SignalState; }

/* Mutexes: SignalState 1 is free; each acquisition by the owner takes one. */
/* Memory about to be freed, or a mutex made anew: the record of a mutex held
 * there goes. The mutex is not touched and nobody is woken: a waiter's block
 * may lie in the same memory. */
VOID WkSchedForgetMutants(PVOID start, SIZE_T bytes)
{
    ULONG token = WkPlatDisable(), at = 0;
    while (at < heldCount)
        if ((ULONG_PTR)heldMutexes[at].Mutex - (ULONG_PTR)start < bytes) dropHeld(at);
        else ++at;
    WkPlatRestore(token);
}

static VOID NTAPI keInitializeMutex(PRKMUTEX mutex, ULONG level)
{
    (void)level;
    WkSchedForgetMutants(mutex, sizeof(*mutex));
    initHeader(&mutex->Header, WK_TYPE_MUTANT, sizeof(KMUTEX) / sizeof(LONG), 1);
    mutex->OwnerThread = NULL;
    mutex->Abandoned = FALSE;
    mutex->ApcDisable = 1;
}

static WK_THREAD *self(VOID) { return current ? current : &systemThread; }

static WK_THREAD *hostedThread(ULONG_PTR id)
{
    return inPass && passThread == id ? current : NULL;
}

static ULONG changeRegion(ULONG *depth, LONG change)
{
    if (change > 0) ++*depth;
    else if (change < 0 && *depth) --*depth;
    return *depth;
}

static WK_NATIVE_REGION **nativeRegionLink(ULONG_PTR id)
{
    WK_NATIVE_REGION **link = &nativeRegions;
    while (*link && (*link)->Thread != id) link = &(*link)->Next;
    return link;
}

static ULONG regionDepth(LONG change, BOOLEAN guarded)
{
    ULONG token = WkPlatDisable(), depth = 0;
    ULONG_PTR id = WkPlatCurrentThread();
    WK_THREAD *thread = hostedThread(id);
    WK_NATIVE_REGION **link, *entry, *spare = NULL;
    if (thread) {
        depth = changeRegion(guarded ? &thread->GuardedDepth : &thread->CriticalDepth, change);
        WkPlatRestore(token);
        return depth;
    }
    link = nativeRegionLink(id);
    if (!*link && change > 0) {
        WkPlatRestore(token);
        spare = WkPoolAllocate(sizeof(*spare));
        token = WkPlatDisable();
        link = nativeRegionLink(id);
        if (!*link && spare) {
            spare->Thread = id;
            spare->Guarded = spare->Critical = 0;
            spare->Next = NULL;
            *link = spare;
            spare = NULL;
        }
    }
    entry = *link;
    if (entry) {
        depth = changeRegion(guarded ? &entry->Guarded : &entry->Critical, change);
        if (!entry->Guarded && !entry->Critical) {
            *link = entry->Next;
            spare = entry;
        }
    }
    WkPlatRestore(token);
    if (spare) WkPoolFree(spare);
    return depth;
}

ULONG Wk600GuardedRegion(LONG change) { return regionDepth(change, TRUE); }
ULONG Wk600CriticalRegion(LONG change) { return regionDepth(change, FALSE); }

static VOID copyActivity(PVOID target, const VOID *source)
{
    ULONG i;
    for (i = 0; i < 16; ++i) ((PUCHAR)target)[i] = ((const UCHAR *)source)[i];
}

NTSTATUS Wk600ThreadActivity(PVOID previous, const VOID *next)
{
    static const UCHAR empty[16] = { 0 };
    ULONG token = WkPlatDisable(), i;
    ULONG_PTR id = WkPlatCurrentThread();
    WK_THREAD *thread = hostedThread(id);
    WK_NATIVE_ACTIVITY **link = &nativeActivities, *entry;
    if (thread) {
        WK_THREAD_600 *extra = (WK_THREAD_600 *)thread;
        if (previous) copyActivity(previous, extra->Activity);
        if (next) copyActivity(extra->Activity, next);
        WkPlatRestore(token);
        return STATUS_SUCCESS;
    }
    while (*link && (*link)->Thread != id) link = &(*link)->Next;
    entry = *link;
    if (previous) copyActivity(previous, entry ? entry->Id : empty);
    if (next) {
        const UCHAR *bytes = (const UCHAR *)next;
        for (i = 0; i < sizeof(empty) && !bytes[i]; ++i) ;
        if (entry && i == sizeof(empty)) {
            *link = entry->Next;
            WkPlatRestore(token);
            WkPoolFree(entry);
            return STATUS_SUCCESS;
        }
        if (!entry && i < sizeof(empty)) {
            WkPlatRestore(token);
            entry = WkPoolAllocate(sizeof(*entry));
            if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
            token = WkPlatDisable();
            entry->Thread = id;
            entry->Next = nativeActivities;
            nativeActivities = entry;
        }
        if (entry) copyActivity(entry->Id, next);
    }
    WkPlatRestore(token);
    return STATUS_SUCCESS;
}

VOID Wk600InitializeGate(PKEVENT gate)
{
    WvKeInitializeEvent(gate, SynchronizationEvent, FALSE);
}

static LONG NTAPI keReleaseMutex(PRKMUTEX mutex, BOOLEAN wait)
{
    BOOLEAN hosted95 = win95();
    ULONG flags = hosted95 ? WkPlatDisable() : 0;
    LONG previous = mutex->Header.SignalState;
    WK_THREAD *thread = dispatcherThread();
    if (!mutexOwnedBy(mutex, thread ? thread : &systemThread)) {
        if (hosted95) {
            WkPlatRestore(flags);
            restoreDispatcher();
            WkExRaiseStatus(0xc0000046UL); /* STATUS_MUTANT_NOT_OWNED */
        } else WkPlatDebug("WINWDM: mutex released by a thread that does not own it\r\n");
        return previous;
    }
    if (wait && hosted95) handoffDispatcher(flags);
    if (++mutex->Header.SignalState == 1) {
        if (hosted95) unlinkMutant((PKMUTANT)mutex);
        else mutex->OwnerThread = NULL;
        signalObject(&mutex->Header, 0);
    }
    if (hosted95 && !wait) WkPlatRestore(flags);
    return previous;
}

static LONG NTAPI keReadStateMutex(PRKMUTEX mutex) { return mutex->Header.SignalState; }

/* What a thread that ends still holds is abandoned, the oldest first; one
 * its driver has overwritten meanwhile is only forgotten. */
static VOID abandonHeld(WK_THREAD *owner, ULONG_PTR native)
{
    ULONG at, token = WkPlatDisable();
    for (;;) {
        PKMUTANT mutex;
        for (at = 0; at < heldCount && (heldMutexes[at].Owner != owner || heldMutexes[at].Native != native); ++at) ;
        if (at == heldCount) break;
        mutex = heldMutexes[at].Mutex;
        if (mutex->Header.Type != WK_TYPE_MUTANT || mutex->OwnerThread != (PKTHREAD)owner) {
            dropHeld(at);
            continue;
        }
        unlinkMutant(mutex);
        mutex->Header.SignalState = 1;
        mutex->Abandoned = TRUE;
        signalObject(&mutex->Header, 0);   /* a waiter it wakes records the mutex as its own */
    }
    WkPlatRestore(token);
}

/* Hosted threads track APC suppression even though WINWDM delivers no APCs. */
static VOID NTAPI keEnterCriticalRegion(VOID)
{
    if ((win95() || WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600) && !Wk600CriticalRegion(1))
        WkExRaiseStatus(STATUS_INSUFFICIENT_RESOURCES);
}

static VOID NTAPI keLeaveCriticalRegion(VOID)
{
    if (win95() || WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600)
        Wk600CriticalRegion(-1);
}

BOOLEAN NTAPI Wk600NormalApcsDisabled(VOID)
{
    WK_THREAD *thread;
    ULONG_PTR native;
    ULONG flags, i;
    BOOLEAN disabled = FALSE;
    if (Wk600CriticalRegion(0)) return TRUE;
    if (!win95()) return FALSE;
    thread = dispatcherThread();
    native = thread ? 0 : WkPlatCurrentThread();
    flags = WkPlatDisable();
    for (i = 0; i < heldCount && !disabled; ++i)
        disabled = heldMutexes[i].ApcDisable && heldMutexes[i].Native == native &&
            heldMutexes[i].Owner == (thread ? thread : &systemThread);
    WkPlatRestore(flags);
    return disabled;
}

/* Fast mutexes: Count 1 is free; negative counts reserve handoffs. */
static NTSTATUS fastMutexAcquire(PFAST_MUTEX mutex)
{
    NTSTATUS status;
    BOOLEAN wait;
    if (win95()) {
        BOOLEAN cannotPump = inPass && !dispatcherThread();
        ULONG token = WkPlatDisable();
        if (cannotPump && mutex->Count != 1) {
            WkPlatRestore(token);
            return STATUS_INVALID_PARAMETER;
        }
        wait = --mutex->Count < 0;
        if (wait) ++mutex->Contention;
        WkPlatRestore(token);
    } else {
        wait = mutex->Count != 1;
        if (wait) ++mutex->Contention;
        else mutex->Count = 0;
    }
    if (wait) {
        status = WvKeWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
        if (win95() && status != STATUS_SUCCESS) {
            ULONG token = WkPlatDisable();
            ++mutex->Count;
            WkPlatRestore(token);
            return status;
        }
    }
    mutex->Owner = (PKTHREAD)(win95() ? dispatcherThread() : self());
    if (!mutex->Owner) mutex->Owner = (PKTHREAD)&systemThread;
    return STATUS_SUCCESS;
}

static VOID fastMutexRelease(PFAST_MUTEX mutex)
{
    BOOLEAN signal;
    if (win95()) {
        ULONG token = WkPlatDisable();
        mutex->Owner = NULL;
        signal = ++mutex->Count <= 0;
        WkPlatRestore(token);
    } else {
        mutex->Owner = NULL;
        signal = mutex->Contention != 0;
        if (signal) --mutex->Contention;
        else mutex->Count = 1;
    }
    if (signal) WvKeSetEvent(&mutex->Event, 0, FALSE);
}

static VOID FASTCALL exAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old = WvKfRaiseIrql(APC_LEVEL);
    NTSTATUS status = fastMutexAcquire(mutex);
    if (status != STATUS_SUCCESS) {
        WvKfLowerIrql(old);
        WkExRaiseStatus(status);
        return;
    }
    mutex->OldIrql = old;
}

static VOID FASTCALL exReleaseFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old = (KIRQL)mutex->OldIrql;
    fastMutexRelease(mutex);
    WvKfLowerIrql(old);
}

VOID WvExAcquireFastMutex(PFAST_MUTEX mutex) { exAcquireFastMutex(mutex); }
VOID WvExReleaseFastMutex(PFAST_MUTEX mutex) { exReleaseFastMutex(mutex); }

static BOOLEAN FASTCALL exTryToAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old;
    if (!win95() && mutex->Count != 1) return FALSE;
    old = WvKfRaiseIrql(APC_LEVEL);
    if (!Wk600TryMutex(mutex)) {
        WvKfLowerIrql(old);
        return FALSE;
    }
    mutex->OldIrql = old;
    return TRUE;
}

BOOLEAN Wk600TryMutex(PFAST_MUTEX mutex)
{
    BOOLEAN hosted95 = win95();
    ULONG token = hosted95 ? WkPlatDisable() : 0;
    BOOLEAN acquired = mutex->Count == 1;
    if (acquired) {
        mutex->Count = 0;
        mutex->Owner = (PKTHREAD)(hosted95 ? dispatcherThread() : self());
        if (!mutex->Owner) mutex->Owner = (PKTHREAD)&systemThread;
    }
    if (hosted95) WkPlatRestore(token);
    return acquired;
}

VOID FASTCALL Wk600AcquireMutex(PFAST_MUTEX mutex)
{
    NTSTATUS status = fastMutexAcquire(mutex);
    if (status != STATUS_SUCCESS) WkExRaiseStatus(status);
}

VOID FASTCALL Wk600ReleaseMutex(PFAST_MUTEX mutex)
{
    fastMutexRelease(mutex);
}

/* ------------------------------------------------------------------ */
/* Timers                                                              */
/* ------------------------------------------------------------------ */

static BOOLEAN timerInserted(PKTIMER timer) { return timer->TimerListEntry.Flink != NULL; }

static VOID cancelTimer(PKTIMER timer)
{
    if (timerInserted(timer)) listRemove(&timer->TimerListEntry);
    if (win95()) timer->Header.Inserted = FALSE;
}

static VOID armTimer(PKTIMER timer, ULONGLONG due)
{
    PLIST_ENTRY entry;
    cancelTimer(timer);
    timer->DueTime.QuadPart = due;
    for (entry = timerList.Flink; entry != &timerList; entry = entry->Flink)
        if (CONTAINER(entry, KTIMER, TimerListEntry)->DueTime.QuadPart > due) break;
    listInsertBefore(entry, &timer->TimerListEntry);
    if (win95()) timer->Header.Inserted = TRUE;
}

static VOID NTAPI keInitializeTimerEx(PKTIMER timer, TIMER_TYPE type)
{
    initHeader(&timer->Header, (UCHAR)(type == SynchronizationTimer ? WK_TYPE_TIMER_SYNCHRONIZATION
        : WK_TYPE_TIMER_NOTIFICATION), (UCHAR)(sizeof(KTIMER) / sizeof(LONG)), 0);
    if (win95()) timer->Header.Inserted = FALSE;
    timer->DueTime.QuadPart = 0;
    timer->TimerListEntry.Flink = timer->TimerListEntry.Blink = NULL;
    timer->Dpc = NULL;
    timer->Period = 0;
}

VOID NTAPI WvKeInitializeTimer(PKTIMER timer) { keInitializeTimerEx(timer, NotificationTimer); }

static VOID signalTimer(PKTIMER timer, ULONGLONG now)
{
    BOOLEAN hosted95 = win95();
    ULONGLONG arguments = now;
    if (hosted95) arguments += WkPlatBootSystemTime();
    if (timer->Period) {
        ULONGLONG start = hosted95 ? now : (ULONGLONG)timer->DueTime.QuadPart;
        armTimer(timer, start + (ULONGLONG)timer->Period * 10000);
    }
#ifdef WK_XP_PRIVATE_TIMERS
    {
        /* A private timer's completion goes to its issuer, not to a DPC. */
        BOOLEAN privateApc = expireTimerApc(timer);
        timer->Header.SignalState = 1;
        signalObject(&timer->Header, 0);
        if (privateApc) return;
    }
#else
    timer->Header.SignalState = 1;
    signalObject(&timer->Header, 0);
#endif
    if (timer->Dpc)
        WvKeInsertQueueDpc(timer->Dpc, (PVOID)(ULONG_PTR)(ULONG)arguments,
            (PVOID)(ULONG_PTR)(ULONG)(arguments >> 32));
}

static BOOLEAN NTAPI keSetTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    BOOLEAN was = timerInserted(timer);
    timer->Header.SignalState = 0;
    timer->Dpc = dpc;
    timer->Period = period > 0 ? (ULONG)period : 0;
    if (win95() && due.QuadPart >= 0) {
        ULONGLONG now = WkSchedInterruptTime();
        ULONGLONG boot = WkPlatBootSystemTime();
        if ((ULONGLONG)due.QuadPart <= boot + now) {
            cancelTimer(timer);
            signalTimer(timer, now);
        } else {
            armTimer(timer, (ULONGLONG)due.QuadPart - boot);
        }
    } else {
        armTimer(timer, dueToInterruptTime(due.QuadPart));
    }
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
        cancelTimer(timer);
        expired = TRUE;
        if (timer->Header.Type == WK_TYPE_THREAD_TIMEOUT) {
            WK_THREAD *thread = CONTAINER(timer, WK_THREAD, Timeout);
#if WK_VMM_PORT_TRACE
            if (thread->TraceWaitPort)
                WkCmTracePort("expireTimers wait timer %p clock %I64u due %I64u (100 ns)",
                    (PVOID)timer, now, (ULONGLONG)timer->DueTime.QuadPart);
#endif
            if ((WK_VMM_TRACE_MASK & WK_TRACE_IRP) && thread->TraceWaitTimer)
                WkCmTraceRing("expireTimers wait timer %lu clock %I64u due %I64u (100 ns)",
                    thread->TraceWaitTimer, now, (ULONGLONG)timer->DueTime.QuadPart);
            if (thread->State == THREAD_WAITING) wake(thread, STATUS_TIMEOUT);
            continue;
        }
        signalTimer(timer, now);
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
#ifdef WK_XP_PRIVATE_TIMERS
    rundownTimerApcs(thread);
#endif
    if (win95()) abandonHeld(thread, 0);
    if (WkFpuDepth) fpuStop(0x103, (ULONG_PTR)thread, 0);
    thread->State = THREAD_ENDED;
    thread->HardErrorsDisabled = FALSE;
    WkSchedSetDeviceToVerify(thread, NULL);
    thread->Header.SignalState = 1;
    signalObject(&thread->Header, 0);
    schedSwitch(thread->Context, passContext);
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

static ULONGLONG threadChoices = 1;     /* and of rests; never 0, no rest */

/* A thread built but not yet runnable: everything that can fail happens
   here, so a caller can still back out with one dereference. */
static WK_THREAD *newThread(PKSTART_ROUTINE routine, PVOID context)
{
    ULONG bytes = WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600 ? sizeof(WK_THREAD_600) : sizeof(WK_THREAD);
    WK_THREAD *thread = WkObjectCreate(bytes, WK_OBJECT_THREAD, removeThread);
    ULONG token;
    if (!thread) return NULL;
    initHeader(&thread->Header, WK_TYPE_THREAD, (UCHAR)(bytes / sizeof(LONG)), 0);
    keInitializeTimerEx(&thread->Timeout, NotificationTimer);
    thread->Timeout.Header.Type = WK_TYPE_THREAD_TIMEOUT;
    thread->Routine = routine;
    thread->StartContext = context;
    thread->Blocks = thread->Inline;
    thread->CriticalDepth = 0;
    thread->LastChoice = threadChoices;     /* no turn owed by a rest that began before it was made */
    thread->Priority = thread->BasePriority = WK_SYSTEM_BASE_PRIORITY;
    thread->Saturation = 0;
    thread->OutsideOwner = NULL;
#ifdef WK_XP_PRIVATE_TIMERS
    listInit(&thread->TimerApcs);
#endif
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
/* The caller is the running hosted thread, on the VMM thread that runs the
 * pass: another VMM thread also finds current set while a service blocks. A
 * thread with a floating-point pair open, or under a DPC drain's barrier,
 * may not be switched away from. */
BOOLEAN WkSchedCallerHosted(VOID) { return dispatcherThread() != NULL && !WkFpuDepth && !dpcBarrier; }
BOOLEAN WkSchedInEventPass(VOID) { return inPass && eventPass && dispatcherThread() != NULL; }
PVOID WkSchedCurrentThread(VOID) { return current; }
/* On every system: VMM 4.10 runs other threads in a block as Windows 95 does. */
PVOID WkSchedCallerThread(VOID)
{
    WK_THREAD *thread = current;
    return thread && passThread == WkPlatCurrentThread() ? thread : NULL;
}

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
        client->UniqueProcess = (HANDLE)(ULONG_PTR)WK_SYSTEM_PROCESS_ID;
        client->UniqueThread = thread->Id;
    }
    thread->DriverMade = TRUE;
    startThread(thread);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI psTerminateSystemThread(NTSTATUS status)
{
    if (!current) return STATUS_INVALID_PARAMETER;
    endThread(current, status);
    return STATUS_SUCCESS;
}

PVOID WkSchedSelf(VOID)
{
    WK_THREAD *thread;
    WK_ENTRY_STACK *entry;
    ULONG flags;
    if (!win95()) return self();
    thread = dispatcherThread();
    if (thread) return thread;
    flags = WkPlatDisable();
    entry = findEntry(WkPlatCurrentThread());
    thread = entry && entry->Thread ? entry->Thread : &systemThread;
    WkPlatRestore(flags);
    return thread;
}

/* A gateway caller with a process identity sees its own thread object. */
static PKTHREAD NTAPI psGetCurrentThread(VOID)
{
    WK_ENTRY_STACK *entry = identityEntry();
    return (PKTHREAD)(entry && entry->Identity ? entry->Identity : WkSchedSelf());
}

/* Built requests can outlive the thread that issued them, and the verify
 * setter writes through Tail.Overlay.Thread, so a built request holds its
 * thread. The system record is static and needs no reference. */
PVOID WkSchedReferenceIrpThread(BOOLEAN *referenced)
{
    ULONG flags = WkPlatDisable();
    WK_THREAD *thread = (WK_THREAD *)psGetCurrentThread();
    *referenced = (BOOLEAN)(thread != &systemThread);
    if (*referenced) WkObjectReference(thread);
    WkPlatRestore(flags);
    return thread;
}

/* The XP DDK (ntddk.h, IoSetThreadHardErrorMode and
 * IoRaiseInformationalHardError) keeps the hard-error mode per thread: the
 * current one, or the one named. A gateway caller has its VMM thread's
 * record (WkSchedSelf), a caller with none the shared system record. */
BOOLEAN WkSchedHardErrorsDisabled(PVOID thread)
{
    return ((WK_THREAD *)(thread ? thread : psGetCurrentThread()))->HardErrorsDisabled;
}

BOOLEAN NTAPI WvIoSetThreadHardErrorMode(BOOLEAN enable)
{
    ULONG token = WkPlatDisable();
    WK_THREAD *thread = (WK_THREAD *)psGetCurrentThread();
    BOOLEAN before = (BOOLEAN)!thread->HardErrorsDisabled;
    /* Outside callers can share this record. Return the mode immediately
     * before this update even if another VMM caller is ready to run. */
    thread->HardErrorsDisabled = (BOOLEAN)!enable;
    WkPlatRestore(token);
    return before;
}

PDEVICE_OBJECT NTAPI WvIoGetDeviceToVerify(PVOID thread)
{
    return thread ? ((WK_THREAD *)thread)->VerifyDevice : NULL;
}

/* The thread owns the device reference while the slot names it.
 * IoGetDeviceToVerify returns a borrowed pointer; a caller using it across a
 * replacement or rundown must ensure the device remains live. An ended
 * thread keeps no device: a late setter's reference is dropped at once. */
VOID WkSchedSetDeviceToVerify(PVOID thread, PDEVICE_OBJECT device)
{
    WK_THREAD *target = thread;
    PDEVICE_OBJECT old;
    ULONG flags;
    if (!target) return;
    if (device) WkObjectReference(device);
    flags = WkPlatDisable();
    old = target->VerifyDevice;
    if (target->State != THREAD_ENDED || !device)
        target->VerifyDevice = device;
    else
        old = device;
    WkPlatRestore(flags);
    if (old) WkObjectDereference(old);
}

static PKTHREAD NTAPI keGetCurrentThread(VOID)
{
    WK_ENTRY_STACK *entry = identityEntry();
    WK_THREAD *thread;
    if (entry && entry->Identity) return (PKTHREAD)entry->Identity;
    thread = win95() ? dispatcherThread() : self();
    return (PKTHREAD)(thread ? thread : &systemThread);
}
static HANDLE NTAPI psGetCurrentThreadId(VOID)
{
    WK_ENTRY_STACK *entry = identityEntry();
    if (entry && entry->Identity) return entry->Identity->Id;
    return current ? current->Id : WK_SYSTEM_THREAD_ID;
}
static HANDLE NTAPI psGetCurrentProcessId(VOID)
{
    WK_ENTRY_STACK *entry = identityEntry();
    return entry && entry->Creator ? entry->Creator->Id : (HANDLE)(ULONG_PTR)WK_SYSTEM_PROCESS_ID;
}

static KPRIORITY NTAPI keSetPriorityThread(PKTHREAD thread, KPRIORITY priority)
{
    WK_THREAD *t = (WK_THREAD *)thread;
    KPRIORITY old = effectivePriority(t);
    t->Priority = priority;
    t->BoostPriority = 0;
    return old;
}

static KPRIORITY NTAPI keQueryPriorityThread(PKTHREAD thread) { return effectivePriority((WK_THREAD *)thread); }

/* XP DDK 5.1.2600.1106, inc/ddk/wxp/ntddk.h:11075. The hosted process is
 * of variable class with base 8, so the new base is clamped to 1..15 and
 * an increment of 16 or more either way saturates: the old increment is
 * then reported as +/-16 and the priority goes to the base itself.
 * Otherwise the priority moves with the base from its unboosted value, as
 * XP drops the decrement still owed; the boost is dropped here too. */
static LONG NTAPI keSetBasePriorityThread(PKTHREAD thread, LONG increment)
{
    WK_THREAD *t = (WK_THREAD *)thread;
    ULONG token = WkPlatDisable();
    LONG previous = t->Saturation ? WK_PRIORITY_SATURATION * t->Saturation :
        t->BasePriority - WK_SYSTEM_BASE_PRIORITY;
    LONG base, priority;

    if (increment >= WK_PRIORITY_SATURATION) t->Saturation = 1;
    else if (increment <= -WK_PRIORITY_SATURATION) t->Saturation = -1;
    else t->Saturation = 0;
    /* The comparisons are on the increment, so no sum can overflow. */
    if (increment >= 16 - WK_SYSTEM_BASE_PRIORITY) base = 15;
    else if (increment <= -WK_SYSTEM_BASE_PRIORITY) base = 1;
    else base = WK_SYSTEM_BASE_PRIORITY + increment;
    if (t->Saturation) {
        priority = base;
    } else {
        priority = t->Priority + (base - t->BasePriority);
        if (priority > 15) priority = 15;
        else if (priority < 1) priority = 1;
    }
    t->BasePriority = base;
    t->Priority = priority;
    t->BoostPriority = 0;
    WkPlatRestore(token);
    return previous;
}

/* Only the carrier has a VMM execution counter. Its deltas during a
 * hosted slice exclude other VMM threads but include work charged to the
 * carrier. Other hosts still measure elapsed slice time (0040, 0094). */
static ULONG sliceStart;
static ULONG sliceClock;                /* the same start by the system's clock */

static ULONG runtimeClock(VOID)
{
    return win95() ? WkVmmThreadExecTime(passThread) : WkPlatMilliseconds();
}

static ULONG NTAPI keQueryRuntimeThread(PKTHREAD thread, PULONG userTime)
{
    WK_THREAD *t = (WK_THREAD *)thread;
    ULONG ms, token;
    if (userTime) *userTime = 0;
    if (!t) return 0;
    token = WkPlatDisable();
    ms = t->RunMilliseconds;
    if (t == current) ms += runtimeClock() - sliceStart;
    WkPlatRestore(token);
    return ms / 10;
}

/* The running thread waits for the clock alone. */
static VOID restThread(WK_THREAD *thread, LONGLONG interval)
{
    thread->WaitCount = 0;
    thread->TraceWaitTimer = 0;
#if WK_VMM_PORT_TRACE
    thread->TraceWaitPort = FALSE;
#endif
    armTimer(&thread->Timeout, dueToInterruptTime(interval));
    block(thread);
}

static NTSTATUS NTAPI keDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    WK_THREAD *thread = dispatcherThread();
    (void)mode; (void)alertable;
    /* XP SP3 reads the interval unconditionally, so a NULL one faults
     * there; no such fault reaches a caller here, and a caller with no
     * thread cannot wait for ever, so it is refused instead. */
    if (!interval) return STATUS_INVALID_PARAMETER;
#ifdef WK_XP_PRIVATE_TIMERS
    if (thread && passThread == WkPlatCurrentThread() && WkIrql == PASSIVE_LEVEL &&
        !thread->CriticalRegions) {
        if (interval->QuadPart) {
            KEVENT event;
            DISPATCHER_HEADER *target = &event.Header;
            NTSTATUS status;
            WvKeInitializeEvent(&event, NotificationEvent, FALSE);
            status = waitWithTimerApcs(1, &target, FALSE, interval, NULL);
            return status == STATUS_TIMEOUT ? STATUS_SUCCESS : status;
        }
        deliverTimerApc(thread);
    }
#endif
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
        schedSwitch(thread->Context, passContext);
        WkIrql = irql;
        return STATUS_SUCCESS;
    }
    restThread(thread, interval->QuadPart);
    return STATUS_SUCCESS;
}

/* A hosted thread that has not waited for this long lets the others run. */
#define WK_SPIN_MILLISECONDS 50

/* A driver's call that a loop of requests passes through.  A driver's own
 * thread may send a request again and again that fails at once, as to an
 * adapter that was just unplugged, and so never wait; the driver's removal,
 * which would end the loop, is then never reached, and the machine stands.
 * Windows takes the processor from such a thread; here it rests for one
 * millisecond once the call is done, at PASSIVE_LEVEL and holding nothing
 * alone, where Windows could switch too (design record 0214).  Threads of
 * this image, which carry requests of PnP and shutdown, do not rest.  The
 * clock can move on at once and end the rest before another thread was
 * chosen: takeReadyThread gives the others their turn. */
VOID WkSchedSpinRest(VOID)
{
    WK_THREAD *thread;
    /* Another VMM thread than the pass's may not look at CURRENT. */
    if (!win95() || !WkSchedPassHere()) return;
    thread = current;
    if (!thread || !thread->DriverMade || WkIrql != PASSIVE_LEVEL || dispatcherWait || WkFpuDepth ||
        Wk600NormalApcsDisabled() || Wk600GuardedRegion(0) || WkPlatMilliseconds() - sliceClock < WK_SPIN_MILLISECONDS)
        return;
    /* A count of its own: what was made in this slice is owed its turn. */
    thread->RestChoice = thread->LastChoice = ++threadChoices;
    restThread(thread, -10000);
}

static NTSTATUS NTAPI zwYieldExecution(VOID)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return keDelayExecutionThread(KernelMode, FALSE, &zero);
}

PVOID (*WkSchedWaitObject)(PVOID object) = NULL;

#ifdef WK_XP_PRIVATE_TIMERS
static NTSTATUS NTAPI zwWaitForSingleObject(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout);
#include "vxd_xptimers.h"
#endif

static NTSTATUS NTAPI zwWaitForSingleObject(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PVOID object;
    PVOID target;
    NTSTATUS status;
#ifdef WK_XP_PRIVATE_TIMERS
    if (WkVxdIsPrivateTimerHandle(handle))
        return xpWaitPrivateTimers(1, &handle, WaitAny, alertable, timeout);
#endif
    status = WkHandleReferenceObject(handle, WK_HANDLE_OBJECT, 0, &object, NULL);
    if (!NT_SUCCESS(status)) return status;
    /* A file object is no dispatcher object: its Event stands for it
     * (design record 0008, section 3.4), held while the wait lasts, so that
     * a close of the handle meanwhile does not free what is waited on. */
    target = WkSchedWaitObject ? WkSchedWaitObject(object) : NULL;
#ifdef WK_XP_PRIVATE_TIMERS
    if (current && WkIrql == PASSIVE_LEVEL) {
        DISPATCHER_HEADER *header = target ? target : object;
        status = waitWithTimerApcs(1, &header, FALSE, timeout, NULL);
        WkObjectDereference(object);
        return status;
    }
#endif
    status = WvKeWaitForSingleObject(target ? target : object, Executive, KernelMode, alertable, timeout);
    WkObjectDereference(object);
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
        if (WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600) workIdle = entry == NULL;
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

ULONG Wk600WorkLock(VOID) { return WkPlatDisable(); }
VOID Wk600WorkUnlock(ULONG token) { WkPlatRestore(token); }

VOID Wk600QueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    (void)type;
    listInsertTail(&workQueue, &item->List);
}

BOOLEAN Wk600WorkerAvailable(VOID)
{
    return workIdle && listEmpty(&workQueue);
}

VOID Wk600SignalWork(VOID) { WvKeSetEvent(&workEvent, 0, FALSE); }

typedef struct {
    WORK_QUEUE_ITEM Item;
    PDEVICE_OBJECT Device;
    PIO_WORKITEM_ROUTINE Routine;
    PVOID Context;
} WK_IO_WORKITEM;

static VOID NTAPI legacyWorkItemRun(PVOID parameter)
{
    WK_IO_WORKITEM *item = parameter;
    PDEVICE_OBJECT device = item->Device;
    item->Routine(device, item->Context);
    WkObjectDereference(device);
}

static PIO_WORKITEM NTAPI legacyAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_IO_WORKITEM *item = WkPoolAllocate(sizeof(*item));
    if (item) item->Device = device;
    return (PIO_WORKITEM)item;
}

static VOID NTAPI legacyFreeWorkItem(PIO_WORKITEM work) { WkPoolFree(work); }

/* The device stays referenced until the routine has run (NT does so). */
static VOID NTAPI legacyQueueWorkItem(PIO_WORKITEM work, PIO_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    WK_IO_WORKITEM *item = (WK_IO_WORKITEM *)work;
    WkObjectReference(item->Device);
    item->Routine = routine;
    item->Context = context;
    item->Item.WorkerRoutine = legacyWorkItemRun;
    item->Item.Parameter = item;
    WvExQueueWorkItem(&item->Item, type);
}

static VOID NTAPI ioWorkItemRun(PVOID parameter)
{
    WK_600_WORK_ITEM *item = parameter;
    ULONG token = WkPlatDisable();
    PDEVICE_OBJECT device = item->Object;
    PVOID context = item->Context;
    PIO_WORKITEM_ROUTINE routine = item->Call.Legacy;
    item->Queued = FALSE;
    WkPlatRestore(token);
    routine(device, context);
    WkObjectDereference(device);
}

static PIO_WORKITEM NTAPI ioAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_600_WORK_ITEM *item;
    if (WkPlat31WdmLevel() != WK_WDM_IMPLEMENTED_600) return legacyAllocateWorkItem(device);
    item = WkPoolAllocate(sizeof(*item));
    if (item) Wk600InitWorkItem(item, device);
    return (PIO_WORKITEM)item;
}

static VOID NTAPI ioFreeWorkItem(PIO_WORKITEM work) { legacyFreeWorkItem(work); }

/* The device stays referenced until the routine has run (NT does so). */
static VOID NTAPI ioQueueWorkItem(PIO_WORKITEM work, PIO_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    WK_600_WORK_ITEM *item = (WK_600_WORK_ITEM *)work;
    ULONG token;
    if (WkPlat31WdmLevel() != WK_WDM_IMPLEMENTED_600) {
        legacyQueueWorkItem(work, routine, type, context);
        return;
    }
    token = WkPlatDisable();
    if (!item->Object || item->Queued) {
        WkPlatRestore(token);
        return;
    }
    WkObjectReference(item->Object);
    item->Call.Legacy = routine;
    item->Context = context;
    item->Work.WorkerRoutine = ioWorkItemRun;
    item->Queued = TRUE;
    listInsertTail(&workQueue, &item->Work.List);
    WkPlatRestore(token);
    WvKeSetEvent(&workEvent, 0, FALSE);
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
    WK_THREAD *worker;
    if (initialized) return TRUE;
    listInit(&dpcQueue);
    listInit(&timerList);
    listInit(&readyQueue);
    listInit(&workQueue);
    initHeader(&systemThread.Header, WK_TYPE_THREAD, sizeof(WK_THREAD) / sizeof(LONG), 0);
    systemThread.Blocks = systemThread.Inline;
    systemThread.Priority = systemThread.BasePriority = WK_SYSTEM_BASE_PRIORITY;
    systemThread.Saturation = 0;
    WkIrql = PASSIVE_LEVEL;
    passCaller = WkPlatNewContext(0, NULL);
    passContext = WkPlatNewContext(WK_THREAD_STACK, passEntry);
    worker = passCaller && passContext ? newThread(workThread, NULL) : NULL;
    if (!worker) {
        PCSTR message = passCaller && passContext ?
            "WINWDM: no system worker\r\n" : "WINWDM: no dispatch stack\r\n";
        WkPlatFreeContext(passCaller);
        WkPlatFreeContext(passContext);
        passCaller = passContext = NULL;
        WkPlatDebug(message);
        return FALSE;
    }
    WvKeInitializeEvent(&workEvent, SynchronizationEvent, FALSE);
    initialized = TRUE;
    startThread(worker);
    WkObjectDereference(worker);
    updateTickCount();
    return TRUE;
}

static BOOLEAN passWorked;

/* The ready thread of the highest priority.  Where that is one that
 * WkSchedSpinRest put to rest, every other that has not run since its rest
 * began goes first, once, the one that ran longest ago before the others:
 * two spinning threads would else hand the processor to each other alone
 * (record 0214). */
static PLIST_ENTRY takeReadyThread(VOID)
{
    PLIST_ENTRY best, entry;
    WK_THREAD *thread;
    ULONGLONG since;
    if (!win95()) return listRemoveHead(&readyQueue);
    if (listEmpty(&readyQueue)) return NULL;
    best = readyQueue.Flink;
    for (entry = best->Flink; entry != &readyQueue; entry = entry->Flink)
        if (effectivePriority(CONTAINER(entry, WK_THREAD, ReadyEntry)) >
            effectivePriority(CONTAINER(best, WK_THREAD, ReadyEntry)))
            best = entry;
    since = CONTAINER(best, WK_THREAD, ReadyEntry)->RestChoice;
    if (since) {
        for (entry = readyQueue.Flink; entry != &readyQueue; entry = entry->Flink) {
            thread = CONTAINER(entry, WK_THREAD, ReadyEntry);
            if (thread->LastChoice < since) {
                since = thread->LastChoice;
                best = entry;
            }
        }
    }
    thread = CONTAINER(best, WK_THREAD, ReadyEntry);
    thread->LastChoice = ++threadChoices;
    thread->RestChoice = 0;
    listRemove(best);
    return best;
}

static VOID passBody(VOID)
{
    ULONG slices = 0, passStart, inSlices = 0;
    BOOLEAN work = TRUE;
    passWorked = FALSE;
    passStart = runtimeClock();
    updateTickCount();
    while (work && slices < WK_PASS_SLICES) {
        PLIST_ENTRY entry;
        work = expireTimers();
        /* The normal pass can be pumped by a caller above PASSIVE_LEVEL. */
        work |= runDpcs(PASSIVE_LEVEL);
        entry = takeReadyThread();
        if (entry) {
            WK_THREAD *thread = CONTAINER(entry, WK_THREAD, ReadyEntry);
            ULONG token, slice;
            work = TRUE;
            ++slices;
            token = WkPlatDisable();
            current = thread;
            thread->State = THREAD_RUNNING;
            WkIrql = PASSIVE_LEVEL;
            sliceStart = runtimeClock();
            sliceClock = WkPlatMilliseconds();
            WkPlatRestore(token);
            schedSwitch(passContext, thread->Context);
            token = WkPlatDisable();
            slice = runtimeClock() - sliceStart;
            thread->RunMilliseconds += slice;
            thread->BoostPriority = 0;
            current = NULL;
            WkIrql = PASSIVE_LEVEL;
            WkPlatRestore(token);
            inSlices += slice;
            if (thread->State == THREAD_ENDED)
                WkObjectDereference(thread);   /* the running reference */
        }
        passWorked |= work;
    }
    systemThread.RunMilliseconds += runtimeClock() - passStart - inSlices;
    /* A pass that its limit ended has not asked for the timer that its last
     * slice armed. */
    if (work || !listEmpty(&readyQueue) || !listEmpty(&dpcQueue))
        WkPlatRequestPass();
}

static VOID passEntry(VOID)
{
    for (;;) {
        passBody();
        schedSwitch(passContext, passCaller);
    }
}

VOID WkSchedPumpLink(WK_SCHED_PUMP *pump)
{
    ULONG token;
    pump->Thread = WkPlatCurrentThread();
    token = WkPlatDisable();
    pump->Next = pumps;
    pumps = pump;
    WkPlatRestore(token);
}

VOID WkSchedPumpUnlink(WK_SCHED_PUMP *pump)
{
    WK_SCHED_PUMP **link;
    ULONG token;
    /* Not always the newest: a loop that blocks lets another thread's start. */
    token = WkPlatDisable();
    for (link = &pumps; *link; link = &(*link)->Next)
        if (*link == pump) {
            *link = pump->Next;
            break;
        }
    WkPlatRestore(token);
}

static BOOLEAN pumpOf(ULONG_PTR thread)
{
    WK_SCHED_PUMP *pump;
    ULONG token = WkPlatDisable();
    for (pump = pumps; pump && pump->Thread != thread; pump = pump->Next) ;
    WkPlatRestore(token);
    return pump != NULL;
}

BOOLEAN WkSchedPumpHere(VOID) { return pumps && pumpOf(WkPlatCurrentThread()); }
BOOLEAN WkSchedPassHere(VOID) { return inPass && passThread == WkPlatCurrentThread(); }
ULONG WkSchedCallerPasses(VOID) { return callerPasses; }
BOOLEAN WkSchedPassPumped(VOID) { return inPass && !eventPass && pumpOf(passThread); }

BOOLEAN WkSchedPass(VOID)
{
    BOOLEAN empty;
    KIRQL old = WkIrql;
    if (!initialized || inPass || dpcBarrier || dispatcherWait) return FALSE;
    /* Record 0184, section 4.2, item 2: no pass under an open pair. */
    if (WkFpuDepth) {
        ++WkFpuPassRefusals;
        return TRUE;
    }
    if (!eventPass && WkSchedCallerServe && old == PASSIVE_LEVEL) WkSchedCallerServe();
    if (WkSchedLogServe && !inPass && !eventPass && old == PASSIVE_LEVEL && WkSchedPumpHere() && !WkSchedLogServe()) return FALSE;
    if (inPass) return FALSE;          /* an event's pass, while the call blocked */
    if (WkSchedLogServe && !eventPass) ++callerPasses;
    inPass = TRUE;
    passThread = WkPlatCurrentThread();
    schedSwitch(passCaller, passContext);
    if (win95()) WkIrql = old;
    empty = !passWorked;
    inPass = FALSE;
    return empty;
}

BOOLEAN WkSchedPassFromEvent(VOID)
{
    BOOLEAN empty;
    if (inPass) return FALSE;          /* the outer pass keeps its own kind */
    eventPass = TRUE;
    empty = WkSchedPass();
    eventPass = FALSE;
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
        schedSwitch(entry->Context, entry->Caller);
    }
}

/* The VMM can switch to another caller while a gateway waits on a VMM
 * semaphore. Its stack and return context therefore belong to its thread,
 * not to a global gateway invocation (record 0040, 3.3). */
#include "vxd_identity.h"

ULONG WkSchedEntryProcess(ULONG (*action)(PVOID), PVOID argument, ULONG_PTR process)
{
    ULONG token = WkPlatDisable(), result;
    ULONG_PTR id = WkPlatCurrentThread();
    WK_ENTRY_STACK *entry = findEntry(id);
    WK_GATE_PROCESS *attached = NULL, *previous = NULL;
    WkPlatRestore(token);
    if (!entry) {
        /* Made unmasked: only this VMM thread adds a record of its handle,
         * and DESTROY_THREAD comes for the handle only once it is gone. */
        entry = WkPoolAllocate(sizeof(*entry));
        if (entry) {
            entry->Context = WkPlatNewContext(WK_THREAD_STACK, gatewayEntry);
            entry->Caller = WkPlatNewContext(0, NULL);
            entry->Thread = win95() ?
                WkObjectCreate(sizeof(*entry->Thread), WK_OBJECT_THREAD, removeThread) : NULL;
            if (!entry->Context || !entry->Caller || (win95() && !entry->Thread)) {
                WkObjectDereference(entry->Thread);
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
        if (entry->Thread) {
            initHeader(&entry->Thread->Header, WK_TYPE_THREAD, sizeof(WK_THREAD) / sizeof(LONG), 0);
            entry->Thread->Priority = entry->Thread->BasePriority = WK_SYSTEM_BASE_PRIORITY;
            entry->Thread->Saturation = 0;
            entry->Thread->OutsideOwner = NULL;
        }
        entry->Id = id;
        entry->Depth = 0;
        entry->Identity = NULL;
        entry->Creator = entry->Attached = NULL;
        token = WkPlatDisable();
        entry->Next = entryStacks;
        entryStacks = entry;
        WkPlatRestore(token);
    }
    if (process) {
        attached = gatewayProcess(process);
        if (!attached) return (ULONG)STATUS_INSUFFICIENT_RESOURCES;
        if (!identifyGatewayThread(entry, attached)) {
            dropGatewayProcess(attached);
            return (ULONG)STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    token = WkPlatDisable();
    previous = entry->Attached;
    if (attached) entry->Attached = attached;
    if (entry->Depth++) {
        WkPlatRestore(token);
        result = action(argument);
    } else {
        entry->Action = action;
        entry->Argument = argument;
        WkPlatRestore(token);
        schedSwitch(entry->Caller, entry->Context);
        result = entry->Result;
    }
    token = WkPlatDisable();
    --entry->Depth;
    entry->Attached = previous;
    WkPlatRestore(token);
    dropGatewayProcess(attached);
    return result;
}

ULONG WkSchedEntry(ULONG (*action)(PVOID), PVOID argument)
{
    return WkSchedEntryProcess(action, argument, 0);
}

VOID WkSchedReapProcesses(BOOLEAN (*ending)(ULONG))
{
    ULONG token = WkPlatDisable();
    WK_GATE_PROCESS **link = &gatewayProcesses, *process, *retired = NULL;
    /* The exiting thread need not have used the gateway. Check the
     * qualified Win95 process exit state while the native object is live. */
    while ((process = *link) != NULL) {
        if (!ending((ULONG)process->Native)) {
            link = &process->Next;
            continue;
        }
        *link = process->Next;
        process->Header.SignalState = 1;
        signalObject(&process->Header, 0);
        process->Next = retired;
        retired = process;
    }
    WkPlatRestore(token);
    while (retired) {
        process = retired;
        retired = process->Next;
        dropGatewayProcess(process);
    }
}

VOID WK_CDECL WkSchedDestroyThread(ULONG_PTR id)
{
    ULONG token = WkPlatDisable();
    WK_ENTRY_STACK **link = &entryStacks, *entry;
    WK_NATIVE_ACTIVITY *retired = NULL;
    WK_NATIVE_REGION **region = nativeRegionLink(id), *retiredRegion = *region;
    if (retiredRegion) *region = retiredRegion->Next;
    if (WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600) {
        WK_NATIVE_ACTIVITY **activity = &nativeActivities;
        while (*activity && (*activity)->Thread != id) activity = &(*activity)->Next;
        retired = *activity;
        if (retired) *activity = retired->Next;
    }
    if (win95()) abandonHeld(&systemThread, id);
    while (*link && (*link)->Id != id) link = &(*link)->Next;
    entry = *link;
    if (entry && !entry->Depth) *link = entry->Next;
    else entry = NULL;                /* never release a running stack */
    WkPlatRestore(token);
    if (retired) WkPoolFree(retired);
    if (retiredRegion) WkPoolFree(retiredRegion);
    if (entry) {
        if (entry->Identity) {
            entry->Identity->State = THREAD_ENDED;
            entry->Identity->HardErrorsDisabled = FALSE;
            WkSchedSetDeviceToVerify(entry->Identity, NULL);
            token = WkPlatDisable();
            entry->Identity->Header.SignalState = 1;
            signalObject(&entry->Identity->Header, 0);
            WkPlatRestore(token);
            WkObjectDereference(entry->Identity);
        }
        dropGatewayProcess(entry->Creator);
        if (entry->Thread) {
            entry->Thread->State = THREAD_ENDED;
            entry->Thread->HardErrorsDisabled = FALSE;
            WkSchedSetDeviceToVerify(entry->Thread, NULL);
            token = WkPlatDisable();
            entry->Thread->Header.SignalState = 1;
            signalObject(&entry->Thread->Header, 0);
            WkPlatRestore(token);
            WkObjectDereference(entry->Thread);
        }
        WkPlatFreeContext(entry->Context);
        WkPlatFreeContext(entry->Caller);
        WkPoolFree(entry);
    }
}

/* A suspended callout follows its logical thread in the scheduler. Native
 * callers can also have an expanded stack while outside the dispatcher. */
static WK_EXPANDED_STACK *findExpanded(ULONG_PTR id, WK_THREAD *thread)
{
    WK_EXPANDED_STACK *entry;
    for (entry = expandedStacks; entry; entry = entry->Next)
        if (entry->HostedThread == thread && (thread || entry->Thread == id)) return entry;
    return NULL;
}

static PVOID *activeContext(ULONG_PTR id)
{
    WK_ENTRY_STACK *entry;
    if (inPass && passThread == id) return current ? &current->Context : &passContext;
    entry = findEntry(id);
    return entry && entry->Depth ? &entry->Context : NULL;
}

static VOID expandedEntry(VOID)
{
    ULONG token = WkPlatDisable();
    ULONG_PTR id = WkPlatCurrentThread();
    WK_EXPANDED_STACK *entry = findExpanded(id, hostedThread(id));
    WkPlatRestore(token);
    entry->Callout(entry->Argument);
    schedSwitch(entry->Context, entry->Caller);
}

static VOID NTAPI ioGetStackLimits(ULONG_PTR *low, ULONG_PTR *high);

NTSTATUS Wk600ExpandStack(WK_600_CALLOUT routine, PVOID argument, SIZE_T bytes)
{
    WK_EXPANDED_STACK entry, **link;
    PVOID *slot;
    ULONG token;
    ULONG_PTR low, high, here = (ULONG_PTR)&entry;
    if (bytes > WK_600_MAX_EXPANSION) return (NTSTATUS)0xc00000f1L;
    if (WkIrql > DISPATCH_LEVEL) return STATUS_INVALID_PARAMETER;
    ioGetStackLimits(&low, &high);
    if (low && here >= low && here < high && here - low >= bytes + 128) {
        routine(argument);
        return STATUS_SUCCESS;
    }
    /* Allow the requested usable space plus the switch frame and dispatcher
     * calls. Use the same context and SEH switching as the scheduler. */
    entry.Context = WkPlatNewContext((ULONG)bytes + 4096, expandedEntry);
    if (!entry.Context) return (NTSTATUS)0xc0000017L;
    entry.Thread = WkPlatCurrentThread();
    entry.HostedThread = hostedThread(entry.Thread);
    slot = activeContext(entry.Thread);
    entry.Caller = slot ? *slot : WkPlatNewContext(0, NULL);
    if (!entry.Caller) {
        WkPlatFreeContext(entry.Context);
        return (NTSTATUS)0xc0000017L;
    }
    entry.Callout = routine;
    entry.Argument = argument;
    token = WkPlatDisable();
    entry.Next = expandedStacks;
    expandedStacks = &entry;
    if (slot) *slot = entry.Context;
    WkPlatRestore(token);
    schedSwitch(entry.Caller, entry.Context);
    token = WkPlatDisable();
    if (slot) *slot = entry.Caller;
    for (link = &expandedStacks; *link != &entry; link = &(*link)->Next) ;
    *link = entry.Next;
    WkPlatRestore(token);
    if (!slot) WkPlatFreeContext(entry.Caller);
    WkPlatFreeContext(entry.Context);
    return STATUS_SUCCESS;
}

/* An ISR uses the limits of the stack it interrupted. */
static VOID NTAPI ioGetStackLimits(ULONG_PTR *low, ULONG_PTR *high)
{
    ULONG token = WkPlatDisable();
    ULONG_PTR id = WkPlatCurrentThread();
    PVOID *slot = activeContext(id);
    WK_THREAD *thread = hostedThread(id);
    WK_EXPANDED_STACK *entry;
    PVOID context = slot ? *slot : NULL;
    ULONG_PTR sp = (ULONG_PTR)&token;
    for (entry = expandedStacks; entry; entry = entry->Next) {
        if (entry->HostedThread != thread || (!thread && entry->Thread != id)) continue;
        WkPlatContextLimits(entry->Context, low, high);
        if (*low <= sp && sp < *high) break;
        context = entry->Caller;
    }
    if (!entry) WkPlatContextLimits(context, low, high);
    WkPlatRestore(token);
}

VOID WkSchedStackLimits(ULONG_PTR *low, ULONG_PTR *high)
{
    ioGetStackLimits(low, high);
}

#define WK_FRAME_STACK_LIMITS ioGetStackLimits
#define WK_FRAME_ROUTINE VOID NTAPI WkVxdXpCallersAddress
#include "wdxp9xframe.h"

#ifdef _MSC_VER
#include "vxd_xpframe.h"
#endif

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
    dpcRequestRate = (dpcRequestRate + dpcRequests) >> 1;
    dpcRequests = 0;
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

typedef struct {
    ULONG Halts, Spins, Refusals, StartTicks, Chained, Unproven;
} WK_IDLE_TRACE;

static VOID traceIdle(const WK_IDLE_TRACE *idle, const char *reason, BOOLEAN port, BOOLEAN ring)
{
    BOOLEAN armed;
    ULONG ticks = WkPlatTickCount(&armed);
    (void)port;
    WkCmTracePair(port, ring, "WkSchedRunUntil idle %s evidence %lu halts %lu fallbacks %lu refusals %lu callbacks %lu armed %u chained %lu unproven %lu",
        reason, idle->Halts + idle->Refusals, idle->Halts,
        idle->Spins, idle->Refusals, ticks - idle->StartTicks, (unsigned)armed,
        idle->Chained, idle->Unproven);
}

static BOOLEAN runUntil(volatile LONG *done, ULONG milliseconds, BOOLEAN idle)
{
    ULONGLONG spinStart = WkSchedInterruptTime();
    ULONGLONG deadline = spinStart + (ULONGLONG)milliseconds * 10000;
    BOOLEAN wakeProven = FALSE;
    ULONG mask = WK_VMM_TRACE_MASK;
    BOOLEAN shutdownTrace = (WK_VMM_PORT_TRACE || mask) && WkCmTraceShutdownActive();
    BOOLEAN port = WK_VMM_PORT_TRACE && shutdownTrace;
    BOOLEAN trace = (mask & WK_TRACE_IRP) && shutdownTrace;
    BOOLEAN tickTrace = (mask & WK_TRACE_TICK) && idle && shutdownTrace;
    WK_CM_WAIT_PASSES passes = { 0, 0 };
    WK_IDLE_TRACE idleTrace = { 0 };
    if ((port && idle) || tickTrace) {
        BOOLEAN armed;
        idleTrace.StartTicks = WkPlatTickCount(&armed);
    }
    if (port || trace)
        WkCmTracePair(port, trace, "WkSchedRunUntil enter clock %I64u deadline %I64u (100 ns) IF %u",
            spinStart, deadline, WkCmTracePhysicalIf());
    while (!*done) {
        BOOLEAN empty;
        ULONGLONG passTime = WkSchedInterruptTime();
        BOOLEAN ring = trace && (WK_VMM_TRACE_MASK & WK_TRACE_IRP);
        BOOLEAN tickRing = tickTrace && (WK_VMM_TRACE_MASK & WK_TRACE_TICK);
        if (passTime >= deadline) {
            if (port || ring)
                WkCmTracePair(port, ring, "WkSchedRunUntil timeout entered %lu returned %lu clock %I64u deadline %I64u (100 ns) IF %u",
                    passes.Entered, passes.Returned, passTime, deadline, WkCmTracePhysicalIf());
            if ((port && idle) || tickRing) traceIdle(&idleTrace, "timeout", port, tickRing);
            return FALSE;
        }
        if (port || ring)
            empty = traceWaitPass("WkSchedRunUntil", &passes, passTime, deadline, port, ring);
        else
            empty = WkSchedPass();
        if (idle && empty) {
            BOOLEAN chained = wakeProven;
            WK_IDLE_RESULT result = idleAfterPass(done, deadline, &spinStart, &wakeProven);
            tickRing = tickTrace && (WK_VMM_TRACE_MASK & WK_TRACE_TICK);
            if (port || tickRing) {
                if (result == WK_IDLE_HALTED) {
                    if (chained) ++idleTrace.Chained;
                    if (!wakeProven) ++idleTrace.Unproven;
                    if ((++idleTrace.Halts & 255) == 1) traceIdle(&idleTrace, "halt", port, tickRing);
                } else {
                    if (result == WK_IDLE_REFUSED) ++idleTrace.Refusals;
                    if ((++idleTrace.Spins & 65535) == 1) traceIdle(&idleTrace, "fallback", port, tickRing);
                }
            }
        }
    }
    trace = trace && (WK_VMM_TRACE_MASK & WK_TRACE_IRP);
    tickTrace = tickTrace && (WK_VMM_TRACE_MASK & WK_TRACE_TICK);
    if (port || trace)
        WkCmTracePair(port, trace, "WkSchedRunUntil done entered %lu returned %lu clock %lu ms IF %u",
            passes.Entered, passes.Returned, WkPlatMilliseconds(), WkCmTracePhysicalIf());
    if ((port && idle) || tickTrace) traceIdle(&idleTrace, "done", port, tickTrace);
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
    WkPlatDebugPair(line, "WINWDM: shutdown thread still running\r\n");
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

#ifdef WK_XP_PRIVATE_TIMERS
/* The region also holds back a private timer's completion on this thread. */
static VOID NTAPI enterTimerCriticalRegion(VOID)
{
    keEnterCriticalRegion();
    if (current && passThread == WkPlatCurrentThread()) ++current->CriticalRegions;
}

static VOID NTAPI leaveTimerCriticalRegion(VOID)
{
    keLeaveCriticalRegion();
    if (current && passThread == WkPlatCurrentThread() && current->CriticalRegions &&
        !--current->CriticalRegions && WkIrql == PASSIVE_LEVEL)
        deliverTimerApc(current);
}

#define WK_ENTER_CRITICAL_REGION enterTimerCriticalRegion
#define WK_LEAVE_CRITICAL_REGION leaveTimerCriticalRegion
#else
#define WK_ENTER_CRITICAL_REGION keEnterCriticalRegion
#define WK_LEAVE_CRITICAL_REGION keLeaveCriticalRegion
#endif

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
    { "ExAcquireFastMutexUnsafe", (PVOID)Wk600AcquireMutex },
    { "ExReleaseFastMutexUnsafe", (PVOID)Wk600ReleaseMutex },
    { "KeWaitForSingleObject", (PVOID)WvKeWaitForSingleObject },
    { "KeWaitForMultipleObjects", (PVOID)keWaitForMultipleObjects },
    { "KeWaitForMutexObject", (PVOID)keWaitForMutexObject },
    { "ZwWaitForSingleObject", (PVOID)zwWaitForSingleObject },
    { "KeDelayExecutionThread", (PVOID)keDelayExecutionThread },
    { "KeEnterCriticalRegion", (PVOID)WK_ENTER_CRITICAL_REGION },
    { "KeLeaveCriticalRegion", (PVOID)WK_LEAVE_CRITICAL_REGION },
    { "KeAreApcsDisabled", (PVOID)Wk600NormalApcsDisabled },
    { "ZwYieldExecution", (PVOID)zwYieldExecution },
    { "KeInitializeTimer", (PVOID)WvKeInitializeTimer },
    { "KeInitializeTimerEx", (PVOID)keInitializeTimerEx },
    { "KeSetTimer", (PVOID)WvKeSetTimer },
    { "KeSetTimerEx", (PVOID)keSetTimerEx },
    { "KeCancelTimer", (PVOID)WvKeCancelTimer },
    { "KeReadStateTimer", (PVOID)keReadStateTimer },
    { "KeQuerySystemTime", (PVOID)WvKeQuerySystemTime },
    { "KeQueryInterruptTime", (PVOID)keQueryInterruptTime },
    { "KeQueryTimeIncrement", (PVOID)keQueryTimeIncrement },
    { "KeQueryTickCount", (PVOID)keQueryTickCount },
    { "KeTickCount", (PVOID)&tickCount },
    { "PsCreateSystemThread", (PVOID)psCreateSystemThread },
    { "PsTerminateSystemThread", (PVOID)psTerminateSystemThread },
    { "KeGetCurrentThread", (PVOID)keGetCurrentThread },
    { "PsGetCurrentThread", (PVOID)psGetCurrentThread },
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
