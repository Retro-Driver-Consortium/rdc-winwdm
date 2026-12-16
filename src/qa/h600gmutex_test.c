/* Host test of the NT guarded-mutex adapter and its fast-mutex contract.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ntddk.h>
#define WhStrICmp strcasecmp
#include "h600gmutex.h"

#define CHECK(test) do { \
    ++checks; \
    if (!(test)) { puts("FAIL " #test); exit(1); } \
} while (0)

static unsigned checks, waits, signals;
static KIRQL irql;
static int owners[2], thread;

static VOID initializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    event->Header.Type = (UCHAR)type;
    event->Header.SignalState = state;
}

static VOID FASTCALL release(PFAST_MUTEX mutex)
{
    CHECK(mutex->Owner == &owners[thread] && irql == APC_LEVEL);
    mutex->Owner = NULL;
    if (++mutex->Count <= 0) {
        ++signals;
        mutex->Event.Header.SignalState = TRUE;
    }
    irql = (KIRQL)mutex->OldIrql;
}

static VOID FASTCALL acquire(PFAST_MUTEX mutex)
{
    KIRQL old = irql;
    irql = APC_LEVEL;
    if (--mutex->Count < 0) {
        KIRQL waitingIrql = irql;
        ++mutex->Contention;
        ++waits;
        CHECK(mutex->Count == -1 && mutex->Owner == &owners[1 - thread]);
        CHECK(!mutex->Event.Header.SignalState);
        /* Let the other thread release while this thread waits. */
        thread = 1 - thread;
        release(mutex);
        CHECK(irql == PASSIVE_LEVEL && mutex->Event.Header.SignalState);
        thread = 1 - thread;
        irql = waitingIrql;
        mutex->Event.Header.SignalState = FALSE;
    }
    mutex->Owner = &owners[thread];
    mutex->OldIrql = old;
}

static BOOLEAN FASTCALL tryAcquire(PFAST_MUTEX mutex)
{
    KIRQL old = irql;
    irql = APC_LEVEL;
    if (mutex->Count != 1) {
        irql = old;
        return FALSE;
    }
    mutex->Count = 0;
    mutex->Owner = &owners[thread];
    mutex->OldIrql = old;
    return TRUE;
}

static unsigned long interruptFlags;
static unsigned saves, restores, nativeCalls, refusals;
static volatile LONG *watchedCount;
static LONG expectedCount;

static unsigned long WkCcSaveDisable(void)
{
    unsigned long flags = interruptFlags;
    interruptFlags &= ~0x200UL;
    ++saves;
    return flags;
}

static void WkCcRestore(unsigned long flags)
{
    CHECK(!(interruptFlags & 0x200) && (!watchedCount || *watchedCount == expectedCount));
    ++restores;
    interruptFlags = flags;
}

static LONG nativeAdd(volatile LONG *value, LONG delta)
{
    LONG old = *value;
    ++nativeCalls;
    *value = (LONG)((ULONG)old + (ULONG)delta);
    return old;
}

static LONG nativeCompare(volatile LONG *value, LONG exchange, LONG compare)
{
    LONG old = *value;
    ++nativeCalls;
    if (old == compare) *value = exchange;
    return old;
}

#define WK_FETCH_ADD nativeAdd
#define WK_CMPXCHG nativeCompare
#define WK_XCHG(p, v) __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
#include "wkx86interlock.h"

#define __fastcall FASTCALL
#define sameImport(a, b) (!strcasecmp((a), (b)))

static void WhLog(const char *message)
{
    CHECK(strstr(message, "multiprocessor 386") != NULL);
    ++refusals;
}

static void KeRaiseIrql(KIRQL level, KIRQL *old)
{
    *old = irql;
    irql = level;
}

static void KeLowerIrql(KIRQL level)
{
    irql = level;
}

PKTHREAD KeGetCurrentThread(void)
{
    return (PKTHREAD)&owners[thread];
}

LONG KeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    CHECK(increment == 0 && !wait);
    ++signals;
    event->Header.SignalState = TRUE;
    return 0;
}

static void WhWaitForSingleObject(PVOID event, KWAIT_REASON reason, MODE mode,
                                  BOOLEAN alertable, PVOID timeout)
{
    CHECK(event != NULL && reason == Executive && mode == KernelMode && !alertable && !timeout);
    ++waits;
}

typedef struct { int References; } WH_DRIVER;
typedef VOID (NTAPI *WH_WORKITEM_EX_ROUTINE)(PVOID, PVOID, PVOID);
static WH_DRIVER driver, objectDriver;
static WORK_QUEUE_ITEM *pending;
static BOOLEAN hasPageCache, WhApproximate600, holdObject, referenceObject;
static ULONG count, probes, WhSystemLevel;
#define WH_LEVEL_600 0x0600

static void WhX86Init(void) { ++probes; }
static BOOLEAN WhX86PageCache(void) { return hasPageCache; }
static ULONG WhProcessorCount(BOOLEAN *known)
{
    CHECK(!known);
    return count;
}

static PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes)
{
    CHECK(pool == NonPagedPool);
    return calloc(1, bytes);
}

static void WhFree(PVOID block) { free(block); }

static BOOLEAN WhHoldIoObjectWork(PVOID object, WH_DRIVER **owner)
{
    CHECK(object == &owners[0]);
    if (!holdObject) return FALSE;
    ++objectDriver.References;
    *owner = &objectDriver;
    return TRUE;
}

static WH_DRIVER *WhHoldDriverWork(PVOID callback)
{
    CHECK(callback != NULL);
    ++driver.References;
    return &driver;
}

static void WhDropDriverWork(WH_DRIVER *owner)
{
    if (owner) CHECK(--owner->References == 0);
}

NTSTATUS NTAPI ObReferenceObjectByPointer(PVOID object, ACCESS_MASK access,
                                         POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    CHECK(object == &owners[0] && !access && !type && mode == KernelMode);
    return referenceObject ? 0 : -1;
}

VOID NTAPI ObDereferenceObject(PVOID object)
{
    CHECK(object == &owners[0] && referenceObject);
}

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(!pending && type == DelayedWorkQueue && !item->List.Flink);
    pending = item;
}

static PVOID Wh600WorkOwnerObject(int extended, PVOID object)
{
    return extended ? object : NULL;
}

static void WkCcPause(void) { CHECK(0); }
#include "h600fast_under_test.h"

#include "hx86stat.h"

/* The Windows declarations use long for 32-bit integers. Model the
 * freestanding runtime's calls with the stand-in DDK's 32-bit LONG. */
typedef ULONG uptr;
#define WK_HOST
#define _MSC_VER 1200
#define WhInterlockedCompareExchange(p, v, c) WhInterlockedCompareExchange((volatile LONG *)(p), (LONG)(v), (LONG)(c))
#include "h386rtl_under_test.h"
#undef WhInterlockedCompareExchange
#undef _MSC_VER
#undef WK_HOST

static unsigned workCalls;

static void NTAPI work(PVOID object, PVOID context, PVOID item)
{
    CHECK(object == &owners[0] && context == &owners[1]);
    CHECK(item && ((WH_WORKITEM *)item)->Queued == 0);
    CHECK(driver.References == 1 && objectDriver.References == 1);
    ++workCalls;
}

static void NTAPI legacyWork(PDEVICE_OBJECT object, PVOID context)
{
    CHECK((PVOID)object == &owners[0] && context == &owners[1]);
    CHECK(driver.References == 1 && objectDriver.References == 0);
    ++workCalls;
}

static void dispatchWork(void)
{
    WORK_QUEUE_ITEM *item = pending;
    CHECK(item != NULL);
    pending = NULL;
    item->WorkerRoutine(item->Parameter);
    CHECK(!driver.References && !objectDriver.References);
}

static void testHostOperations(BOOLEAN native)
{
    WH_WORKITEM item;
    WH_WORKITEM *allocated;
    LARGE_INTEGER statistic;
    LONG value = INT32_MAX;
    unsigned beforeSaves = saves, beforeNative = nativeCalls, beforeProbes = probes;

    count = native ? 2 : 1;
    hasPageCache = native;
    CHECK(WhInterlockedInit() && probes == beforeProbes + 1);
    interruptFlags = 0x246;
    watchedCount = &value;
    expectedCount = INT32_MIN;
    CHECK(WhInterlockedAdd(&value, 1) == INT32_MIN && value == INT32_MIN);
    value = 1;
    expectedCount = 0;
    CHECK(exfi386InterlockedDecrementLong(&value) == 0x4000 && value == 0);
    expectedCount = -1;
    CHECK(exfi386InterlockedDecrementLong(&value) == 0x8000 && value == -1);
    CHECK(interruptFlags == 0x246);

    /* Both half updates may run under the UP mask. Check the restored
     * interrupt state and carry after the pair. */
    statistic.LowPart = UINT32_MAX;
    statistic.HighPart = 4;
    watchedCount = NULL;
    WhAddLargeStatistic(&statistic, 1, WhInterlockedFetchAdd);
    CHECK(statistic.HighPart == 5 && statistic.LowPart == 0 && interruptFlags == 0x246);

    memset(&item, 0, sizeof(item));
    WhInitializeWorkItem(&item, &owners[0]);
    watchedCount = &item.Queued;
    expectedCount = 1;
    CHECK(!WhQueueWorkItemEx(&item, work, DelayedWorkQueue, &owners[1]));
    CHECK(item.Queued == 0 && !pending && !objectDriver.References);
    holdObject = TRUE;
    CHECK(!WhQueueWorkItemEx(&item, work, DelayedWorkQueue, &owners[1]));
    CHECK(item.Queued == 0 && !pending && !driver.References && !objectDriver.References);
    referenceObject = TRUE;
    CHECK(WhQueueWorkItemEx(&item, work, DelayedWorkQueue, &owners[1]));
    CHECK(item.Queued == 1 && pending == &item.Item);
    CHECK(!WhQueueWorkItemEx(&item, work, DelayedWorkQueue, NULL));
    dispatchWork();
    CHECK(item.Queued == 0);

    allocated = ioAllocateWorkItem((PDEVICE_OBJECT)&owners[0]);
    CHECK(allocated != NULL);
    watchedCount = &allocated->Queued;
    WhApproximate600 = TRUE;
    WhSystemLevel = WH_LEVEL_600;
    ioQueueWorkItem(allocated, legacyWork, DelayedWorkQueue, &owners[1]);
    CHECK(allocated->Queued == 1);
    dispatchWork();
    WhApproximate600 = FALSE;
    ioQueueWorkItem(allocated, legacyWork, DelayedWorkQueue, &owners[1]);
    CHECK(allocated->Queued == 0);
    dispatchWork();
    ioFreeWorkItem(allocated);

    CHECK((nativeCalls - beforeNative) == (native ? 10u : 0u));
    CHECK((saves - beforeSaves) == (native ? 0u : 10u) && restores == saves);
    CHECK(interruptFlags == 0x246);
    holdObject = referenceObject = FALSE;
}

static void testCountersAndSpinLock(BOOLEAN native)
{
    LONG spin = 0;
    ULONG lost = UINT32_MAX;
    unsigned beforeSaves = saves, beforeNative = nativeCalls;

    hasPageCache = native;
    count = 1;
    CHECK(WhInterlockedInit());
    interruptFlags = 0x202;
    watchedCount = NULL;
    hostEventLost(&lost);
    CHECK(lost == 0);
    spinExclusive(&spin);
    CHECK(spin == (LONG)EX_EXCLUSIVE);
    spin = 0;
    spinShared(&spin);
    CHECK(spin == 1);
    exReleaseSpinLockSharedFromDpcLevel(&spin);
    CHECK(spin == 0);
    spinShared(&spin);
    CHECK(exTryConvertSharedSpinLockExclusive(&spin) && spin == (LONG)EX_EXCLUSIVE);
    CHECK(interruptFlags == 0x202 && saves == restores);
    CHECK(saves - beforeSaves == (native ? 0u : 6u));
    CHECK(nativeCalls - beforeNative == (native ? 6u : 0u));
}

static void testLockOperations(BOOLEAN native)
{
    uptr bits = 4, flags;
    KSPIN_LOCK tail = 60;
    unsigned beforeSaves = saves, beforeNative = nativeCalls;

    hasPageCache = native;
    count = 1;
    CHECK(WhInterlockedInit());
    watchedCount = NULL;
    interruptFlags = 0x246;
    flags = lockEnter(&bits);
    CHECK(bits == 5 && flags == 0x246 && interruptFlags == 0x46);
    bits |= 2;
    lockLeave(&bits, flags);
    CHECK(bits == 6 && interruptFlags == 0x246);
    CHECK(compareTailHost(&tail, 0, 60) == 60 && tail == 0);
    CHECK(saves - beforeSaves == (native ? 1u : 4u) && saves == restores);
    CHECK(nativeCalls - beforeNative == (native ? 3u : 0u));
}

static void testHostRefusal(void)
{
    WH_WORKITEM item;
    unsigned beforeSaves = saves, beforeNative = nativeCalls;

    memset(&item, 0, sizeof(item));
    WhInitializeWorkItem(&item, &owners[0]);
    watchedCount = NULL;
    holdObject = referenceObject = TRUE;
    hasPageCache = FALSE;
    count = 2;
    CHECK(!WhInterlockedInit());
    CHECK(!WhQueueWorkItemEx(&item, work, DelayedWorkQueue, &owners[1]));
    ioQueueWorkItem(&item, legacyWork, DelayedWorkQueue, &owners[1]);
    CHECK(item.Queued == 0 && !pending && !driver.References && !objectDriver.References);
    count = 0;
    CHECK(!WhInterlockedInit());
    CHECK(saves == beforeSaves && nativeCalls == beforeNative && refusals == 1);
}

static void testFastMutex(int hasXadd)
{
    const WH600_GUARDED_OPS ops = {
        exAcquireFastMutex, exReleaseFastMutex, exTryToAcquireFastMutex, initializeEvent
    };
    FAST_MUTEX mutex;
    unsigned beforeSignals = signals, beforeWaits = waits;

    interlockMode = WkX86InterlockMode(hasXadd, 1);
    CHECK(Wh600GuardedReady(&ops, WhInterlockedSupported()));
    CHECK(fastMutexFallbackAllowed("ExTryToAcquireFastMutex"));
    Wh600GuardedInit(&ops, &mutex);
    watchedCount = &mutex.Count;
    saves = restores = nativeCalls = 0;
    irql = PASSIVE_LEVEL;
    interruptFlags = 0x246;
    expectedCount = 0;
    Wh600GuardedAcquire(&ops, &mutex);
    CHECK(mutex.Count == 0 && mutex.Owner && irql == APC_LEVEL);
    CHECK(interruptFlags == 0x246 && saves == (hasXadd ? 0u : 1u));

    interruptFlags = 0x46;
    CHECK(!Wh600GuardedTry(&ops, &mutex));
    CHECK(mutex.Count == 0 && irql == APC_LEVEL && mutex.OldIrql == PASSIVE_LEVEL);
    CHECK(interruptFlags == 0x46);

    expectedCount = 1;
    Wh600GuardedRelease(&ops, &mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && irql == PASSIVE_LEVEL);
    CHECK(interruptFlags == 0x46 && signals == beforeSignals);

    expectedCount = 0;
    CHECK(Wh600GuardedTry(&ops, &mutex));
    CHECK(mutex.Count == 0 && mutex.Owner == KeGetCurrentThread() && irql == APC_LEVEL);
    CHECK(interruptFlags == 0x46);

    expectedCount = -1;
    exAcquireFastMutexUnsafe(&mutex);
    CHECK(mutex.Count == -1 && waits == beforeWaits + 1 && irql == APC_LEVEL);
    expectedCount = 0;
    exReleaseFastMutexUnsafe(&mutex);
    CHECK(mutex.Count == 0 && signals == beforeSignals + 1 && irql == APC_LEVEL);
    expectedCount = 1;
    Wh600GuardedRelease(&ops, &mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && irql == PASSIVE_LEVEL);
    CHECK(interruptFlags == 0x46);
    CHECK(saves == (hasXadd ? 0u : 7u) && restores == saves);
    CHECK(nativeCalls == (hasXadd ? 7u : 0u));
}

static void test386Refusal(void)
{
    const WH600_GUARDED_OPS ops = {
        exAcquireFastMutex, exReleaseFastMutex, exTryToAcquireFastMutex, initializeEvent
    };

    interlockMode = WkX86InterlockMode(0, 2);
    CHECK(!Wh600GuardedReady(&ops, WhInterlockedSupported()));
    CHECK(!fastMutexFallbackAllowed("ExAcquireFastMutex"));
    CHECK(!fastMutexFallbackAllowed("ExReleaseFastMutex"));
    CHECK(!fastMutexFallbackAllowed("ExTryToAcquireFastMutex"));
    CHECK(!fastMutexFallbackAllowed("ExAcquireFastMutexUnsafe"));
    CHECK(!fastMutexFallbackAllowed("ExReleaseFastMutexUnsafe"));
    CHECK(fastMutexFallbackAllowed("ExFreePool"));
    CHECK(refusals == 1);
}

int main(void)
{
    const WH600_GUARDED_OPS ops = { acquire, release, tryAcquire, initializeEvent };
    WH600_GUARDED_OPS missing = ops;
    FAST_MUTEX mutex;

    CHECK(Wh600IsGuardedName("KeInitializeGuardedMutex"));
    CHECK(Wh600IsGuardedName("KeAcquireGuardedMutex"));
    CHECK(Wh600IsGuardedName("KeReleaseGuardedMutex"));
    CHECK(Wh600IsGuardedName("KeTryToAcquireGuardedMutex"));
    CHECK(Wh600IsGuardedName("kEaCqUiReGuArDeDmUtEx"));
    CHECK(!Wh600IsGuardedName("KeAcquireGuardedMutexUnsafe"));
    CHECK(!Wh600IsGuardedName("KeFlushQueuedDpcs"));

    CHECK(Wh600GuardedReady(&ops, TRUE));
    missing.Acquire = NULL;
    CHECK(!Wh600GuardedReady(&missing, TRUE));
    missing = ops;
    missing.Release = NULL;
    CHECK(!Wh600GuardedReady(&missing, TRUE));
    missing = ops;
    missing.Try = NULL;
    CHECK(!Wh600GuardedReady(&missing, TRUE));

    memset(&mutex, 0xa5, sizeof(mutex));
    Wh600GuardedInit(&ops, &mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && mutex.Contention == 0 && mutex.OldIrql == 0);
    CHECK(mutex.Event.Header.Type == SynchronizationEvent && !mutex.Event.Header.SignalState);

    irql = PASSIVE_LEVEL;
    Wh600GuardedAcquire(&ops, &mutex);
    CHECK(mutex.Count == 0 && mutex.Owner == &owners[0] && irql == APC_LEVEL);
    CHECK(mutex.OldIrql == PASSIVE_LEVEL && !waits);
    Wh600GuardedRelease(&ops, &mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && irql == PASSIVE_LEVEL && !signals);

    irql = APC_LEVEL;
    Wh600GuardedAcquire(&ops, &mutex);
    CHECK(mutex.Count == 0 && mutex.OldIrql == APC_LEVEL && irql == APC_LEVEL);
    thread = 1;
    irql = PASSIVE_LEVEL;
    CHECK(!Wh600GuardedTry(&ops, &mutex));
    CHECK(irql == PASSIVE_LEVEL && mutex.Count == 0 && mutex.Owner == &owners[0]);
    CHECK(mutex.OldIrql == APC_LEVEL && !waits);
    thread = 0;
    irql = APC_LEVEL;
    Wh600GuardedRelease(&ops, &mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && irql == APC_LEVEL);

    irql = PASSIVE_LEVEL;
    CHECK(Wh600GuardedTry(&ops, &mutex));
    CHECK(mutex.Count == 0 && mutex.Owner == &owners[0] && irql == APC_LEVEL);
    CHECK(mutex.OldIrql == PASSIVE_LEVEL);
    Wh600GuardedRelease(&ops, &mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && irql == PASSIVE_LEVEL);

    Wh600GuardedAcquire(&ops, &mutex);
    thread = 1;
    irql = PASSIVE_LEVEL;
    Wh600GuardedAcquire(&ops, &mutex);
    CHECK(waits == 1 && signals == 1 && mutex.Contention == 1);
    CHECK(mutex.Count == 0 && mutex.Owner == &owners[1] && !mutex.Event.Header.SignalState);
    CHECK(irql == APC_LEVEL && mutex.OldIrql == PASSIVE_LEVEL);
    Wh600GuardedRelease(&ops, &mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && irql == PASSIVE_LEVEL && signals == 1);

    testFastMutex(0);
    testFastMutex(1);
    test386Refusal();
    testHostOperations(FALSE);
    testHostOperations(TRUE);
    CHECK(workCalls == 6);
    testCountersAndSpinLock(FALSE);
    testCountersAndSpinLock(TRUE);
    testLockOperations(FALSE);
    testLockOperations(TRUE);
    testHostRefusal();
    printf("h600gmutex_test: %u checks, 0 failures\n", checks);
    return 0;
}
