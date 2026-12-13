/* Exercise the NT periodic timer shim with controlled DPC scheduling.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define NTAPI
#define TRUE 1
#define FALSE 0
#define NonPagedPool 0

typedef void VOID, *PVOID;
typedef unsigned char BOOLEAN, KIRQL;
typedef int KSPIN_LOCK, LONG;
typedef long long LONGLONG;
typedef union { LONGLONG QuadPart; } LARGE_INTEGER;
typedef struct KDPC {
    void (*DeferredRoutine)(struct KDPC *, PVOID, PVOID, PVOID);
    PVOID DeferredContext;
} KDPC, *PKDPC;
typedef struct KTIMER {
    BOOLEAN Queued;
    PKDPC Dpc;
    LONGLONG Due;
} KTIMER, *PKTIMER;

static BOOLEAN keCancelTimer(PKTIMER timer);
static PKTIMER cancelAtRearm;
static BOOLEAN cancelReturned;
static BOOLEAN cancelResult;
static BOOLEAN rearmedAfterCancel;
static int locked;
static int records;
static int warnings;
static BOOLEAN failAlloc;
static PKDPC queuedUserDpc;

static VOID cancelNow(void)
{
    PKTIMER timer = cancelAtRearm;
    cancelAtRearm = NULL;
    cancelResult = keCancelTimer(timer);
    cancelReturned = TRUE;
}

static VOID KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    (void)lock;
    assert(!locked);
    locked = TRUE;
    *old = 0;
}

static VOID KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    (void)lock;
    (void)old;
    assert(locked);
    locked = FALSE;
    if (cancelAtRearm) cancelNow();
}

static VOID KeAcquireSpinLockAtDpcLevel(KSPIN_LOCK *lock)
{
    KIRQL old;
    KeAcquireSpinLock(lock, &old);
}

static VOID KeReleaseSpinLockFromDpcLevel(KSPIN_LOCK *lock)
{
    KeReleaseSpinLock(lock, 0);
}

static VOID KeInitializeDpc(PKDPC dpc,
    void (*routine)(PKDPC, PVOID, PVOID, PVOID), PVOID context)
{
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
}

static PVOID WhAlloc(int pool, size_t size)
{
    PVOID record;
    (void)pool;
    if (failAlloc) return NULL;
    record = calloc(1, size);
    assert(record);
    ++records;
    return record;
}

static VOID WhFree(PVOID record)
{
    assert(record && records > 0);
    --records;
    free(record);
}

static VOID DbgPrint(const char *message)
{
    (void)message;
    ++warnings;
}

static BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a1, PVOID a2)
{
    assert(locked && !a1 && !a2);
    assert(!queuedUserDpc);
    queuedUserDpc = dpc;
    return TRUE;
}

static BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc)
{
    BOOLEAN queued;
    /* Attempt cancellation at the last point before native insertion.
     * A serialized cancel can proceed only after the lock is released. */
    if (cancelAtRearm && !locked) cancelNow();
    if (cancelReturned) rearmedAfterCancel = TRUE;
    queued = timer->Queued;
    timer->Queued = TRUE;
    timer->Dpc = dpc;
    timer->Due = due.QuadPart;
    return queued;
}

static BOOLEAN KeCancelTimer(PKTIMER timer)
{
    BOOLEAN queued = timer->Queued;
    timer->Queued = FALSE;
    return queued;
}

/* The NT 3.x synchronization timers (record 0107) take their own path;
 * the timers here are notification timers. */
static BOOLEAN isLegacySyncTimer(PKTIMER timer) { (void)timer; return FALSE; }
static BOOLEAN detachSyncPeriod(PKTIMER timer) { (void)timer; assert(0); return FALSE; }
static BOOLEAN setSyncPeriod(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    (void)timer; (void)due; (void)period; (void)dpc;
    assert(0);
    return FALSE;
}

#include "../host/htimerpure.h"
#include "htimer_under_test.h"

static PKDPC expire(PKTIMER timer)
{
    assert(timer->Queued);
    timer->Queued = FALSE;
    return timer->Dpc;
}

static VOID dispatch(PKDPC dpc)
{
    void (*routine)(PKDPC, PVOID, PVOID, PVOID) = dpc->DeferredRoutine;
    PVOID context = dpc->DeferredContext;
    routine(dpc, context, NULL, NULL);
}

static int cancelDuringRearm(void)
{
    KTIMER timer = {0};
    LARGE_INTEGER due = {-10000};
    PKDPC privateDpc;

    assert(!keSetTimerEx(&timer, due, 20, NULL));
    privateDpc = expire(&timer);
    cancelAtRearm = &timer;
    dispatch(privateDpc);
    if (cancelReturned && rearmedAfterCancel) {
        puts("FAIL: private DPC reinserted the timer after KeCancelTimer returned");
        return 1;
    }
    assert(cancelReturned && cancelResult && !timer.Queued && !records);
    cancelReturned = FALSE;
    puts("PASS: private DPC cannot reinsert the timer after KeCancelTimer returns");
    return 0;
}

static VOID userDpcRoutine(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    int *calls = context;
    (void)dpc;
    (void)a1;
    (void)a2;
    assert(!locked);
    ++*calls;
}

static VOID cancelBeforeRearm(void)
{
    KTIMER timer = {0};
    LARGE_INTEGER due = {-10000};
    PKDPC pending;

    assert(!keSetTimerEx(&timer, due, 20, NULL));
    pending = expire(&timer);
    assert(!keCancelTimer(&timer));
    assert(records == 1);
    dispatch(pending);
    assert(!timer.Queued && !records);
    puts("PASS: a private DPC pending at cancellation discards the retired arm");
}

static VOID replacePeriodic(void)
{
    KTIMER timer = {0};
    LARGE_INTEGER due = {-10000};
    KDPC oldUser, newUser;
    PKDPC pending, current;
    int oldCalls = 0, newCalls = 0;

    KeInitializeDpc(&oldUser, userDpcRoutine, &oldCalls);
    KeInitializeDpc(&newUser, userDpcRoutine, &newCalls);
    assert(!keSetTimerEx(&timer, due, 20, &oldUser));
    pending = expire(&timer);
    assert(!keSetTimerEx(&timer, due, 30, &newUser));
    current = timer.Dpc;
    assert(pending != current && records == 2);
    dispatch(pending);
    assert(timer.Queued && timer.Dpc == current && timer.Due == due.QuadPart);
    assert(!queuedUserDpc && !oldCalls && !newCalls && records == 1);
    dispatch(expire(&timer));
    assert(timer.Queued && timer.Due == -300000 && queuedUserDpc == &newUser);
    dispatch(queuedUserDpc);
    queuedUserDpc = NULL;
    assert(!oldCalls && newCalls == 1);
    assert(keSetTimer(&timer, due, NULL));
    assert(timer.Queued && !timer.Dpc && !records);
    assert(keCancelTimer(&timer));
    puts("PASS: replacement retires the old generation and uses the new period and DPC");
}

static VOID allocationFailure(void)
{
    KTIMER timer = {0};
    LARGE_INTEGER due = {-10000};
    KDPC user;
    int calls = 0;

    KeInitializeDpc(&user, userDpcRoutine, &calls);
    assert(!keSetTimerEx(&timer, due, 20, NULL));
    failAlloc = TRUE;
    assert(keSetTimerEx(&timer, due, 30, &user));
    failAlloc = FALSE;
    assert(warnings == 1 && !records);
    assert(expire(&timer) == &user);
    dispatch(&user);
    assert(calls == 1 && !timer.Queued);
    puts("PASS: allocation failure warns and preserves the first expiration and queue result");
}

int main(void)
{
    if (cancelDuringRearm()) return 1;
    cancelBeforeRearm();
    replacePeriodic();
    allocationFailure();
    return 0;
}
