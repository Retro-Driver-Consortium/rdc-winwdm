/* NT executive and dispatcher regression tests.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

#define NTAPI
#define __fastcall
#define VOID void
#define TRUE 1
#define FALSE 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2
typedef uint32_t ULONG;
typedef uint64_t ULONGLONG;
typedef int32_t LONG, NTSTATUS;
typedef unsigned char BOOLEAN, KIRQL;
typedef void *PVOID;
typedef union {
    struct { ULONG LowPart; LONG HighPart; };
    ULONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct { ULONG LowPart; LONG High1Time, High2Time; } KSYSTEM_TIME;
typedef struct {
    struct { ULONG Tag; volatile LONG SignalState; ULONG WaitList; } Header;
} KEVENT, *PRKEVENT;
typedef struct { volatile LONG Count; PVOID Owner; KIRQL OldIrql; } FAST_MUTEX, *PFAST_MUTEX;
typedef struct { unsigned Extensions; } ZONE_HEADER, *PZONE_HEADER;
typedef unsigned KSPIN_LOCK, *PKSPIN_LOCK;

static KIRQL irql;
static unsigned thread, threadQueries;
static KSPIN_LOCK zoneLock;
static char zoneSegment[16];
static NTSTATUS zoneResult;
static ULONG WhNtVersion;
static LARGE_INTEGER nativeTick;

static void KeQueryTickCount(PLARGE_INTEGER count)
{
    *count = nativeTick;
}

static ULONG KeQueryTimeIncrement(void)
{
    return 100000;
}

static PVOID KeGetCurrentThread(void)
{
    assert(irql == APC_LEVEL);
    ++threadQueries;
    return &thread;
}

static void KeRaiseIrql(KIRQL level, KIRQL *old)
{
    *old = irql;
    irql = level;
}

static void KeLowerIrql(KIRQL old)
{
    irql = old;
}

static void KeAcquireSpinLock(PKSPIN_LOCK lock, KIRQL *old)
{
    assert(lock == &zoneLock && !*lock);
    KeRaiseIrql(DISPATCH_LEVEL, old);
    *lock = 1;
}

static void KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    assert(lock == &zoneLock && *lock && irql == DISPATCH_LEVEL);
    *lock = 0;
    KeLowerIrql(old);
}

static NTSTATUS extendZone(PZONE_HEADER zone, PVOID segment, ULONG bytes)
{
    assert(zoneLock && irql == DISPATCH_LEVEL);
    assert(segment == zoneSegment && bytes == sizeof(zoneSegment));
    if (!zoneResult) ++zone->Extensions;
    return zoneResult;
}

#define WK_CMPXCHG(p, v, c) __sync_val_compare_and_swap((p), (c), (v))
static unsigned tickInterruptMasks;
static unsigned long WkCcSaveDisable(void) { ++tickInterruptMasks; return 0x200; }
static void WkCcRestore(unsigned long flags) { assert(flags == 0x200); }
#define WhInterlockedCompareExchange WK_CMPXCHG
#include "../host/hkelegacy.h"
#include "../host/hclock.h"
#include "../host/hsuite.h"
#include "../host/hx86stat.h"

static void testMutexAndEvent(void)
{
    FAST_MUTEX mutex = { 1, NULL, DISPATCH_LEVEL };
    KEVENT event = { { 123, 1, 456 } };
    VOID (NTAPI *clear)(PRKEVENT) = keClearEvent;
    assert(exTryToAcquireFastMutex(&mutex));
    assert(mutex.Count == 0 && mutex.Owner == &thread);
    assert(mutex.OldIrql == 0 && irql == APC_LEVEL && threadQueries == 1);
    KeLowerIrql(0);
    assert(!exTryToAcquireFastMutex(&mutex));
    assert(mutex.Count == 0 && mutex.Owner == &thread);
    assert(mutex.OldIrql == 0 && irql == 0 && threadQueries == 1);
    irql = DISPATCH_LEVEL;
    clear(&event);
    assert(!event.Header.SignalState && irql == DISPATCH_LEVEL);
    assert(event.Header.Tag == 123 && event.Header.WaitList == 456);
    KeLowerIrql(0);
}

static void testZone(void)
{
    ZONE_HEADER zone = { 0 };
    whExtendZone = extendZone;
    assert(exInterlockedExtendZone(&zone, zoneSegment, sizeof(zoneSegment), &zoneLock) == 0);
    assert(zone.Extensions == 1 && !zoneLock && irql == 0);
    zoneResult = -1;
    irql = APC_LEVEL;
    assert(exInterlockedExtendZone(&zone, zoneSegment, sizeof(zoneSegment), &zoneLock) == -1);
    assert(zone.Extensions == 1 && !zoneLock && irql == APC_LEVEL);
    KeLowerIrql(0);
}

static void testClock(void)
{
    ULONG anchor = WhTickAnchor(0, 0, UINT32_C(0x7fffffff));
    assert(WhExtendedTicks(anchor, UINT32_C(0x80000000)) == UINT64_C(0x80000000));
    anchor = WhTickAnchor(anchor, UINT32_C(0x7fffffff), UINT32_C(0xfffffffe));
    assert(WhExtendedTicks(anchor, UINT32_MAX) == UINT32_MAX);
    assert(WhExtendedTicks(anchor, 3) == UINT64_C(0x100000003));
    anchor = WhTickAnchor(anchor, UINT32_C(0xfffffffe), 2);
    assert(WhExtendedTicks(anchor, 3) == UINT64_C(0x100000003));
    WhNtVersion = 0x0310;
    tickAnchor = anchor;
    nativeTick.QuadPart = 3;
    assert(keQueryInterruptTime() == UINT64_C(429496729900000));
    ++nativeTick.LowPart;
    assert(keQueryInterruptTime() == UINT64_C(429496730000000));
    WhNtVersion = 0x0400;
    nativeTick.QuadPart = UINT64_C(0x200000003);
    assert(keQueryInterruptTime() == UINT64_C(858993459500000));
    WhNtVersion = 0x0310;
    tickAnchor = previousTick = 0;
    nativeTick.QuadPart = UINT32_MAX;
    tickUpdate();
    assert(hostTickCount.LowPart == UINT32_MAX && !hostTickCount.High1Time &&
           !hostTickCount.High2Time && !tickInterruptMasks);
    nativeTick.QuadPart = 0;
    tickUpdate();
    assert(!hostTickCount.LowPart && hostTickCount.High1Time == 1 &&
           hostTickCount.High2Time == 1 && tickInterruptMasks == 1);
}

static void testSuites(void)
{
    ULONG shared = 0x23;
    unsigned char sp3 = 0x0a;
    assert(WhNt4SuiteRva(0x337546bf, 0xe92eb, 0xdf500) == 0x4b2d8);
    assert(WhNt4SuiteRva(0x337546ef, 0xeabe4, 0xe4080) == 0x4ebe8);
    assert(!WhNt4SuiteRva(0x337546bf, 0xe92eb, 0xe4080));
    WhNt4SuiteInit(FALSE, NULL, NULL);
    assert(whSuiteAvailable && !exVerifyNt4Suite(1));
    WhNt4SuiteInit(TRUE, NULL, NULL);
    assert(!whSuiteAvailable);
    WhNt4SuiteInit(TRUE, NULL, &sp3);
    assert(whSuiteAvailable && exVerifyNt4Suite(1) && exVerifyNt4Suite(3));
    assert(!exVerifyNt4Suite(0));
    WhNt4SuiteInit(TRUE, &shared, NULL);
    shared = 0;
    assert(whSuiteAvailable && exVerifyNt4Suite(0) && exVerifyNt4Suite(1));
    assert(exVerifyNt4Suite(5) && !exVerifyNt4Suite(4));
    assert(!exVerifyNt4Suite(32) && !exVerifyNt4Suite(UINT32_MAX));
}

#define ADD_COUNT 300000
static LARGE_INTEGER statistic;
static atomic_uint writersReady;
static atomic_bool startWriters;

static LONG statFetchAdd(volatile LONG *value, LONG add)
{
    return __atomic_fetch_add(value, add, __ATOMIC_SEQ_CST);
}

static void *addRepeatedly(void *unused)
{
    unsigned i;
    (void)unused;
    atomic_fetch_add(&writersReady, 1);
    while (!atomic_load(&startWriters)) sched_yield();
    for (i = 0; i < ADD_COUNT; ++i)
        WhAddLargeStatistic(&statistic, UINT32_MAX, statFetchAdd);
    return NULL;
}

static void testStatistic(void)
{
    pthread_t threads[4];
    unsigned i;
    statistic.QuadPart = UINT64_MAX - 1;
    WhAddLargeStatistic(&statistic, 0, statFetchAdd);
    assert(statistic.QuadPart == UINT64_MAX - 1);
    WhAddLargeStatistic(&statistic, 2, statFetchAdd);
    assert(statistic.QuadPart == 0);
    for (i = 0; i < 4; ++i)
        assert(!pthread_create(&threads[i], NULL, addRepeatedly, NULL));
    while (atomic_load(&writersReady) != 4) sched_yield();
    atomic_store(&startWriters, 1);
    for (i = 0; i < 4; ++i)
        assert(!pthread_join(threads[i], NULL));
    assert(statistic.QuadPart == (ULONGLONG)4 * ADD_COUNT * UINT32_MAX);
}

int main(void)
{
    testMutexAndEvent();
    testZone();
    testClock();
    testSuites();
    testStatistic();
    puts("PASS: legacy NT event, mutex, zone, clock, suites and concurrent statistic");
    return 0;
}
