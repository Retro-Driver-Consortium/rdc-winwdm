/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
#include "../kernel/wdxpqlock.h"
#include "../kernel/wkcc.h"

static _Thread_local KIRQL irql;
static atomic_uint spins;

static void KeRaiseIrql(KIRQL level, KIRQL *old)
{
    assert(level == DISPATCH_LEVEL && irql <= level);
    *old = irql;
    irql = level;
}

static void KeLowerIrql(KIRQL old)
{
    assert(irql == DISPATCH_LEVEL && old <= irql);
    irql = old;
}

static void spinCallback(void)
{
    atomic_fetch_add(&spins, 1);
    sched_yield();
}

#define WkCcPause spinCallback
#include "../kernel/wdxpqlock.c"
#undef WkCcPause
#define WhInterlockedCompareExchange WK_CMPXCHG
#include "../host/hqlock.h"

enum { WAITERS = 3, ITERATIONS = 6000 };
static KSPIN_LOCK lock;
static KLOCK_QUEUE_HANDLE handles[WAITERS];
static unsigned order[WAITERS], acquired, counter;

static void *waiter(void *context)
{
    unsigned slot = *(const unsigned *)context;
    irql = DISPATCH_LEVEL;
    handles[slot].OldIrql = 0x5a;
    keAcquireInStackQueuedSpinLockAtDpcLevel(&lock, &handles[slot]);
    assert(irql == DISPATCH_LEVEL && handles[slot].OldIrql == 0x5a);
    order[acquired++] = slot;
    keReleaseInStackQueuedSpinLockFromDpcLevel(&handles[slot]);
    assert(irql == DISPATCH_LEVEL && handles[slot].OldIrql == 0x5a);
    return NULL;
}

static void *contender(void *context)
{
    KLOCK_QUEUE_HANDLE handle;
    unsigned i;
    (void)context;
    for (i = 0; i < ITERATIONS; ++i) {
        keAcquireInStackQueuedSpinLock(&lock, &handle);
        assert(irql == DISPATCH_LEVEL && handle.OldIrql == 0);
        ++counter;
        keReleaseInStackQueuedSpinLock(&handle);
        assert(irql == 0);
    }
    return NULL;
}

int main(void)
{
    KLOCK_QUEUE_HANDLE owner;
    PKSPIN_LOCK_QUEUE previous = &owner.LockQueue;
    pthread_t threads[WAITERS];
    unsigned i, slots[WAITERS] = { 0, 1, 2 };

    alarm(30);
    irql = 1;
    keAcquireInStackQueuedSpinLock(&lock, &owner);
    assert(irql == DISPATCH_LEVEL && owner.OldIrql == 1);
    assert(lock == (KSPIN_LOCK)(ULONG_PTR)&owner.LockQueue);
    for (i = 0; i < WAITERS; ++i) {
        assert(!pthread_create(&threads[i], NULL, waiter, &slots[i]));
        while (!WK_LOAD_PTR(&previous->Next)) sched_yield();
        assert(WK_LOAD_PTR(&previous->Next) == &handles[i].LockQueue);
        previous = &handles[i].LockQueue;
    }
    while (!atomic_load(&spins)) sched_yield();
    keReleaseInStackQueuedSpinLock(&owner);
    assert(irql == 1);
    for (i = 0; i < WAITERS; ++i) {
        assert(!pthread_join(threads[i], NULL));
        assert(order[i] == i);
    }
    assert(!lock && acquired == WAITERS);
    for (i = 0; i < WAITERS; ++i)
        assert(!pthread_create(&threads[i], NULL, contender, NULL));
    for (i = 0; i < WAITERS; ++i)
        assert(!pthread_join(threads[i], NULL));
    assert(counter == WAITERS * ITERATIONS && !lock);
    puts("NT queued spin lock FIFO, contention and IRQL: ok");
    return 0;
}
