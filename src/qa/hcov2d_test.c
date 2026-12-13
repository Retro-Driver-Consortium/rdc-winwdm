/* Debug-print callback contract and a concurrent unregister/retire test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hcov2d_host.h"
#include "../host/hcov2d.h"

KSPIN_LOCK WhGlobalLock;
static pthread_mutex_t spin = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t waits = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static _Thread_local KIRQL irql, printIrql;
static WH_MODULE module;
static WH_DRIVER driver;
static atomic_uint allocations;
static unsigned waiting, releaseCallback, callbackEntered;
static BOOLEAN failAllocation, rejectWork, selfRemoval, modulePresent = TRUE;
static char order[8];
static unsigned count;

VOID KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    assert(lock == &WhGlobalLock && irql <= DISPATCH_LEVEL);
    *old = irql;
    pthread_mutex_lock(&spin);
    irql = DISPATCH_LEVEL;
}

VOID KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    assert(lock == &WhGlobalLock && irql == DISPATCH_LEVEL);
    irql = old;
    pthread_mutex_unlock(&spin);
}

KIRQL KeGetCurrentIrql(void) { return irql; }
PKTHREAD KeGetCurrentThread(void) { return (PKTHREAD)&irql; }

VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    assert(type == NotificationEvent);
    event->Header.SignalState = state;
}

LONG KeResetEvent(PRKEVENT event)
{
    LONG old;
    pthread_mutex_lock(&waits);
    old = event->Header.SignalState;
    event->Header.SignalState = 0;
    pthread_mutex_unlock(&waits);
    return old;
}

LONG KeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    LONG old;
    assert(irql == DISPATCH_LEVEL && !increment && !wait);
    pthread_mutex_lock(&waits);
    old = event->Header.SignalState;
    event->Header.SignalState = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&waits);
    return old;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PRKEVENT event = object;
    assert(irql <= APC_LEVEL && reason == Executive && mode == KernelMode && !alertable && !timeout);
    pthread_mutex_lock(&waits);
    ++waiting;
    pthread_cond_broadcast(&changed);
    while (!event->Header.SignalState) pthread_cond_wait(&changed, &waits);
    --waiting;
    pthread_mutex_unlock(&waits);
    return STATUS_SUCCESS;
}

PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes)
{
    PVOID block;
    assert(pool == NonPagedPool);
    if (failAllocation) return NULL;
    block = malloc(bytes);
    if (block) ++allocations;
    return block;
}

VOID WhFree(PVOID block)
{
    assert(block);
    --allocations;
    free(block);
}

WH_MODULE *WhHostedModuleLocked(PVOID address)
{
    assert(address && irql == DISPATCH_LEVEL);
    return modulePresent ? &module : NULL;
}

BOOLEAN WhTryHoldDriverWorkLocked(PVOID routine, WH_DRIVER **owner)
{
    BOOLEAN admit;
    assert(routine && irql == DISPATCH_LEVEL);
    admit = (BOOLEAN)(!rejectWork && !module.Retiring);
    if (admit) ++driver.Holds;
    *owner = admit ? &driver : NULL;
    return admit;
}

VOID WhDropDriverWork(WH_DRIVER *owner)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    assert(owner == &driver && driver.Holds);
    --driver.Holds;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

static VOID print(void)
{
    char line[] = { 'a', 0, 'b' };
    printIrql = irql;
    WhCov2DebugPrint(line, sizeof(line), 79, 3);
}

static VOID NTAPI second(PSTRING output, ULONG component, ULONG level)
{
    assert(irql == printIrql);
    assert(output->Length == 3 && output->MaximumLength == 3 &&
        !memcmp(output->Buffer, "a\0b", 3) && component == 79 && level == 3);
    assert(count < sizeof(order));
    order[count++] = 'b';
}

static VOID NTAPI first(PSTRING output, ULONG component, ULONG level)
{
    assert(output->Length == 3 && component == 79 && level == 3);
    assert(count < sizeof(order));
    order[count++] = 'a';
    print();
    if (selfRemoval)
        assert(WhCov2DbgSetDebugPrintCallback(first, FALSE) == STATUS_INVALID_DEVICE_STATE);
}

static VOID NTAPI changeCallbacks(PSTRING output, ULONG component, ULONG level)
{
    (void)output;
    (void)component;
    (void)level;
    assert(WhCov2DbgSetDebugPrintCallback(second, FALSE) == STATUS_SUCCESS);
    assert(WhCov2DbgSetDebugPrintCallback(second, TRUE) == STATUS_SUCCESS);
}

static VOID NTAPI blocked(PSTRING output, ULONG component, ULONG level)
{
    (void)output;
    (void)component;
    (void)level;
    pthread_mutex_lock(&waits);
    callbackEntered = 1;
    pthread_cond_broadcast(&changed);
    while (!releaseCallback) pthread_cond_wait(&changed, &waits);
    pthread_mutex_unlock(&waits);
}

static void *printWorker(void *context)
{
    (void)context;
    print();
    return NULL;
}

static void *unregisterWorker(void *context)
{
    (void)context;
    assert(WhCov2DbgSetDebugPrintCallback(blocked, FALSE) == STATUS_SUCCESS);
    return NULL;
}

static void *retireWorker(void *context)
{
    (void)context;
    WhCov2ForgetDebugPrint(&module);
    return NULL;
}

static void testConcurrentRemoval(void)
{
    pthread_t printer, unregister, retire;
    KIRQL old;
    assert(WhCov2DbgSetDebugPrintCallback(blocked, TRUE) == STATUS_SUCCESS);
    assert(!pthread_create(&printer, NULL, printWorker, NULL));
    pthread_mutex_lock(&waits);
    while (!callbackEntered) pthread_cond_wait(&changed, &waits);
    pthread_mutex_unlock(&waits);
    irql = DISPATCH_LEVEL;
    assert(WhCov2DbgSetDebugPrintCallback(blocked, FALSE) == STATUS_INVALID_DEVICE_STATE);
    irql = PASSIVE_LEVEL;
    assert(!pthread_create(&unregister, NULL, unregisterWorker, NULL));
    pthread_mutex_lock(&waits);
    while (waiting != 1) pthread_cond_wait(&changed, &waits);
    pthread_mutex_unlock(&waits);
    print();
    KeAcquireSpinLock(&WhGlobalLock, &old);
    module.Retiring = TRUE;
    KeReleaseSpinLock(&WhGlobalLock, old);
    assert(!pthread_create(&retire, NULL, retireWorker, NULL));
    pthread_mutex_lock(&waits);
    while (waiting != 2) pthread_cond_wait(&changed, &waits);
    assert(allocations == 1);
    releaseCallback = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&waits);
    assert(!pthread_join(printer, NULL));
    assert(!pthread_join(unregister, NULL));
    assert(!pthread_join(retire, NULL));
    assert(!allocations && !driver.Holds);
    assert(WhCov2DbgSetDebugPrintCallback(blocked, TRUE) == STATUS_DELETE_PENDING);
}

int main(void)
{
    assert(WhCov2DbgSetDebugPrintCallback(NULL, TRUE) == STATUS_INVALID_PARAMETER);
    assert(WhCov2DbgSetDebugPrintCallback(first, FALSE) == STATUS_NOT_FOUND);
    modulePresent = FALSE;
    assert(WhCov2DbgSetDebugPrintCallback(first, TRUE) == STATUS_INVALID_PARAMETER);
    modulePresent = TRUE;
    failAllocation = TRUE;
    assert(WhCov2DbgSetDebugPrintCallback(first, TRUE) == STATUS_INSUFFICIENT_RESOURCES);
    failAllocation = FALSE;
    assert(WhCov2DbgSetDebugPrintCallback(first, TRUE) == STATUS_SUCCESS);
    assert(WhCov2DbgSetDebugPrintCallback(second, TRUE) == STATUS_SUCCESS);
    assert(WhCov2DbgSetDebugPrintCallback(first, TRUE) == STATUS_SUCCESS);
    print();
    assert(count == 3 && !memcmp(order, "aba", 3) && !driver.Holds);
    assert(WhCov2DbgSetDebugPrintCallback(first, FALSE) == STATUS_SUCCESS);
    irql = DISPATCH_LEVEL + 1;
    print();
    assert(count == 3 && WhCov2DbgSetDebugPrintCallback(second, FALSE) == STATUS_INVALID_DEVICE_STATE);
    irql = DISPATCH_LEVEL;
    selfRemoval = TRUE;
    print();
    assert(count == 5 && !memcmp(order, "ababa", 5));
    assert(WhCov2DbgSetDebugPrintCallback(first, FALSE) == STATUS_SUCCESS);
    irql = PASSIVE_LEVEL;
    rejectWork = TRUE;
    print();
    assert(count == 5);
    rejectWork = FALSE;
    assert(WhCov2DbgSetDebugPrintCallback(second, FALSE) == STATUS_SUCCESS);
    assert(WhCov2DbgSetDebugPrintCallback(changeCallbacks, TRUE) == STATUS_SUCCESS);
    assert(WhCov2DbgSetDebugPrintCallback(second, TRUE) == STATUS_SUCCESS);
    print();
    assert(count == 5);
    assert(WhCov2DbgSetDebugPrintCallback(changeCallbacks, FALSE) == STATUS_SUCCESS);
    print();
    assert(count == 6 && order[5] == 'b');
    WhCov2ForgetDebugPrint(&module);
    print();
    assert(count == 6 && !allocations);

    testConcurrentRemoval();
    puts("hcov2d_test: debug-print callback contract and concurrent rundown passed");
    return 0;
}
