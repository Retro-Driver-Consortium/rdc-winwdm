/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <strings.h>
#include <unistd.h>
#include "../kernel/vxd_plat31.h"
#include "../kernel/wdxpqlock.h"
#include "../kernel/wkcc.h"

static ULONG vmmVersion = 0x0403;
BOOLEAN WkPlat31IsWindows95(VOID)
{
    return vmmVersion >= 0x0400 && vmmVersion < 0x040A;
}

static atomic_int pauseEnqueue, tailExchanged, releaseLostTail;
static atomic_int pauseRelease, tailCleared, acquiredAfterClear;

static KSPIN_LOCK exchangeTail(PKSPIN_LOCK lock, KSPIN_LOCK value)
{
    KSPIN_LOCK previous = WK_XCHG(lock, value);
    if (previous && atomic_load(&pauseEnqueue)) {
        atomic_store(&tailExchanged, 1);
        while (!atomic_load(&releaseLostTail))
            sched_yield();
    }
    return previous;
}

static KSPIN_LOCK clearTail(PKSPIN_LOCK lock, KSPIN_LOCK value, KSPIN_LOCK expected)
{
    KSPIN_LOCK previous = WK_CMPXCHG(lock, value, expected);
    if (previous != expected)
        atomic_store(&releaseLostTail, 1);
    else if (atomic_load(&pauseRelease)) {
        atomic_store(&tailCleared, 1);
        while (!atomic_load(&acquiredAfterClear))
            sched_yield();
    }
    return previous;
}

/* Control which side wins the race between exchange and tail clear. */
#undef WK_XCHG
#undef WK_CMPXCHG
#define WK_XCHG(p, v) exchangeTail(p, v)
#define WK_CMPXCHG(p, v, c) clearTail(p, v, c)
#include "../kernel/wdxpqlock.c"

enum { WAITERS = 3, ITERATIONS = 12000 };
static KSPIN_LOCK lock;
static KLOCK_QUEUE_HANDLE handles[WAITERS];
static unsigned order[WAITERS], acquired, counter;
static atomic_int entered;

static void *waiter(void *context)
{
    unsigned slot = *(const unsigned *)context;
    if (atomic_load(&pauseRelease)) {
        while (!atomic_load(&tailCleared))
            sched_yield();
    }
    WkXpAcquireQueuedLock(&lock, &handles[slot]);
    if (atomic_load(&pauseRelease))
        atomic_store(&acquiredAfterClear, 1);
    assert(acquired < WAITERS);
    order[acquired++] = slot;
    WkXpReleaseQueuedLock(&handles[slot], NULL);
    return NULL;
}

static void *contender(void *context)
{
    KLOCK_QUEUE_HANDLE handle;
    unsigned i;
    (void)context;
    for (i = 0; i < ITERATIONS; ++i) {
        WkXpAcquireQueuedLock(&lock, &handle);
        assert(atomic_fetch_add(&entered, 1) == 0);
        ++counter;
        assert(atomic_fetch_sub(&entered, 1) == 1);
        WkXpReleaseQueuedLock(&handle, NULL);
    }
    return NULL;
}

static KIRQL irql;
static ULONG interruptMask, comparisons;

KIRQL FASTCALL WvKfRaiseIrql(KIRQL level)
{
    KIRQL previous = irql;
    assert(level >= previous);
    irql = level;
    return previous;
}

VOID FASTCALL WvKfLowerIrql(KIRQL level)
{
    assert(level <= irql);
    irql = level;
}

ULONG WkPlatDisable(VOID)
{
    assert(!interruptMask && irql == DISPATCH_LEVEL);
    ++comparisons;
    return ++interruptMask;
}

VOID WkPlatRestore(ULONG token)
{
    assert(interruptMask == 1 && token == 1);
    --interruptMask;
}

static int same(const char *a, const char *b)
{
    return !strcasecmp(a, b);
}

static void testVmmBinding(void)
{
    const char *normalAcquire = "KeAcquireInStackQueuedSpinLock";
    const char *normalRelease = "KeReleaseInStackQueuedSpinLock";
    const char *dpcAcquire = "KeAcquireInStackQueuedSpinLockAtDpcLevel";
    const char *dpcRelease = "KeReleaseInStackQueuedSpinLockFromDpcLevel";
    WK_XP_QUEUE_ACQUIRE acquire = (WK_XP_QUEUE_ACQUIRE)WkVxdXpLockLookup(1, normalAcquire, same);
    WK_XP_QUEUE_RELEASE release = (WK_XP_QUEUE_RELEASE)WkVxdXpLockLookup(1, normalRelease, same);
    WK_XP_QUEUE_ACQUIRE acquireDpc = (WK_XP_QUEUE_ACQUIRE)WkVxdXpLockLookup(0, dpcAcquire, same);
    WK_XP_QUEUE_RELEASE releaseDpc = (WK_XP_QUEUE_RELEASE)WkVxdXpLockLookup(0, dpcRelease, same);
    KSPIN_LOCK outerLock = 0, innerLock = 0;
    KLOCK_QUEUE_HANDLE outer, inner;

    assert(acquire && release && acquireDpc && releaseDpc);
    assert(!WkVxdXpLockLookup(0, normalAcquire, same));
    assert(!WkVxdXpLockLookup(0, normalRelease, same));
    assert(!WkVxdXpLockLookup(1, dpcAcquire, same));
    assert(!WkVxdXpLockLookup(1, dpcRelease, same));
    vmmVersion = 0x0310;
    assert(!WkVxdXpLockLookup(1, normalAcquire, same));
    vmmVersion = 0x040a;
    assert(!WkVxdXpLockLookup(1, normalAcquire, same));
    vmmVersion = 0x0410;
    assert(!WkVxdXpLockLookup(1, normalAcquire, same));
    vmmVersion = 0x0403;

    irql = 1;
    inner.OldIrql = 0x5a;
    acquire(&outerLock, &outer);
    assert(irql == DISPATCH_LEVEL && outer.OldIrql == 1);
    acquireDpc(&innerLock, &inner);
    assert(irql == DISPATCH_LEVEL && inner.OldIrql == 0x5a);
    releaseDpc(&inner);
    assert(irql == DISPATCH_LEVEL && !innerLock && outerLock);
    release(&outer);
    assert(irql == 1 && !outerLock && !interruptMask && comparisons == 2);
}

int main(void)
{
    KLOCK_QUEUE_HANDLE owner, nested;
    KSPIN_LOCK second = 0;
    PKSPIN_LOCK_QUEUE previous = &owner.LockQueue;
    pthread_t threads[WAITERS];
    unsigned i, slots[WAITERS] = { 0, 1, 2 };

    alarm(30);
    owner.OldIrql = 1;
    nested.OldIrql = 2;
    WkXpAcquireQueuedLock(&lock, &owner);
    WkXpAcquireQueuedLock(&second, &nested);
    WkXpReleaseQueuedLock(&nested, NULL);
    assert(!second && lock && owner.OldIrql == 1 && nested.OldIrql == 2);
    WkXpReleaseQueuedLock(&owner, NULL);
    assert(!lock);

    WkXpAcquireQueuedLock(&lock, &owner);
    for (i = 0; i < WAITERS; ++i) {
        assert(!pthread_create(&threads[i], NULL, waiter, &slots[i]));
        while (!WK_LOAD_PTR(&previous->Next))
            sched_yield();
        assert(WK_LOAD_PTR(&previous->Next) == &handles[i].LockQueue);
        previous = &handles[i].LockQueue;
    }
    WkXpReleaseQueuedLock(&owner, NULL);
    for (i = 0; i < WAITERS; ++i)
        assert(!pthread_join(threads[i], NULL));
    assert(acquired == WAITERS && !lock);
    for (i = 0; i < WAITERS; ++i)
        assert(order[i] == i);

    acquired = 0;
    atomic_store(&releaseLostTail, 0);
    atomic_store(&pauseEnqueue, 1);
    WkXpAcquireQueuedLock(&lock, &owner);
    assert(!pthread_create(&threads[0], NULL, waiter, &slots[0]));
    while (!atomic_load(&tailExchanged))
        sched_yield();
    assert(!WK_LOAD_PTR(&owner.LockQueue.Next));
    WkXpReleaseQueuedLock(&owner, NULL);
    assert(!pthread_join(threads[0], NULL));
    assert(atomic_load(&releaseLostTail) && acquired == 1 && !lock);
    atomic_store(&pauseEnqueue, 0);

    acquired = 0;
    atomic_store(&pauseRelease, 1);
    WkXpAcquireQueuedLock(&lock, &owner);
    assert(!pthread_create(&threads[0], NULL, waiter, &slots[0]));
    WkXpReleaseQueuedLock(&owner, NULL);
    assert(!pthread_join(threads[0], NULL));
    assert(atomic_load(&acquiredAfterClear) && acquired == 1 && !lock);
    atomic_store(&pauseRelease, 0);

    for (i = 0; i < WAITERS; ++i)
        assert(!pthread_create(&threads[i], NULL, contender, NULL));
    for (i = 0; i < WAITERS; ++i)
        assert(!pthread_join(threads[i], NULL));
    assert(counter == WAITERS * ITERATIONS && !lock);
    testVmmBinding();
    puts("XP queued lock handoff and VMM binding: ok");
    return 0;
}
