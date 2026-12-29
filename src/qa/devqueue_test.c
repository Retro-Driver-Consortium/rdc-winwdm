/* Host-hook test of the shared queues, including the VMM queue cases.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
#undef __cdecl
#include "vxd_host.h"
#include "../host/hdevqueue.h"
static int failures, checks;
#define CHECK(c) do { __atomic_add_fetch(&checks, 1, __ATOMIC_RELAXED); if (!(c)) { __atomic_add_fetch(&failures, 1, __ATOMIC_RELAXED); printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
static _Thread_local KIRQL WkIrqlTest;
#define WkIrql WkIrqlTest
static _Thread_local int cancelHeld, queueHeld, stateHeld, cancelCalls;
static KSPIN_LOCK cancelSpin;
static PKDEVICE_QUEUE flipBusyAtLock, checkedQueue;
static int expectedCancelHeld, queueLockChecks;
#ifdef TEST_VMM_QUEUE_POLICY
#define ALWAYS_CANCEL_LOCK TRUE
#else
#define ALWAYS_CANCEL_LOCK FALSE
#endif
static DRIVER_OBJECT driver;
static PDEVICE_OBJECT cancelDevice;
static void spin(KSPIN_LOCK *p) { while (__atomic_exchange_n(p, 1, __ATOMIC_ACQUIRE)) sched_yield(); }
static void unspin(KSPIN_LOCK *p) { __atomic_store_n(p, 0, __ATOMIC_RELEASE); }
static KIRQL dqRaise(VOID) { KIRQL old = WkIrql; WkIrql = DISPATCH_LEVEL; return old; }
static VOID dqLower(KIRQL old) { WkIrql = old; }
static DQ_START *dqExtra(PDEVICE_OBJECT d) { return d->DeviceExtension; }
static ULONG dqQueueLock(PKDEVICE_QUEUE q, BOOLEAN raise)
{
    KIRQL old = WkIrql;
    CHECK(!stateHeld);
    if (raise) WkIrql = DISPATCH_LEVEL;
    CHECK(WkIrql == DISPATCH_LEVEL);
    spin(&q->Lock); ++queueHeld;
    if (q == checkedQueue) {
        CHECK(cancelHeld == expectedCancelHeld);
        ++queueLockChecks;
    }
    if (q == flipBusyAtLock) { q->Busy = FALSE; flipBusyAtLock = NULL; }
    return old;
}
static VOID dqQueueUnlock(PKDEVICE_QUEUE q, ULONG old, BOOLEAN raise)
{ --queueHeld; unspin(&q->Lock); if (raise) WkIrql = (KIRQL)old; }
static ULONG dqStateLock(DQ_START *s)
{ KIRQL old = dqRaise(); CHECK(!cancelHeld && !queueHeld); spin(&s->StartIoLock); ++stateHeld; return old; }
static VOID dqStateUnlock(DQ_START *s, ULONG old)
{ --stateHeld; unspin(&s->StartIoLock); dqLower((KIRQL)old); }
static KIRQL dqCancelLock(VOID)
{ KIRQL old = dqRaise(); CHECK(!queueHeld && !stateHeld && !cancelHeld); spin(&cancelSpin); ++cancelHeld; ++cancelCalls; return old; }
static VOID dqCancelUnlock(KIRQL old) { --cancelHeld; unspin(&cancelSpin); dqLower(old); }
static int noRecords;
static VOID dqNoRecord(VOID) { ++noRecords; }
#ifndef TEST_VMM_QUEUE_POLICY
#define DQ_NEEDS_CANCEL_LOCK(requested) (requested)
#endif
#include "../kernel/devqueue.c"
static PDEVICE_OBJECT makeDevice(void *unused)
{
    PDEVICE_OBJECT d = calloc(1, sizeof(*d));
    (void)unused;
    d->DeviceExtension = calloc(1, sizeof(DQ_START)); d->DriverObject = &driver;
    return d;
}
static PIRP allocIrp(int size, BOOLEAN quota) { (void)size; (void)quota; return calloc(1, sizeof(IRP)); }
#define WvIoAllocateIrp allocIrp
#define WvIoFreeIrp free
static void deleteDevice(PDEVICE_OBJECT d) { free(d->DeviceExtension); free(d); }
#define WvIoDeleteDevice deleteDevice
static BOOLEAN cancelIrp(PIRP irp)
{
    KIRQL old = dqCancelLock();
    PDRIVER_CANCEL cancel = irp->CancelRoutine;
    irp->CancelRoutine = NULL; irp->Cancel = TRUE; irp->CancelIrql = old;
    if (cancel) cancel(cancelDevice, irp); else dqCancelUnlock(old);
    return cancel != NULL;
}
static void packet(PDEVICE_OBJECT d, PIRP i, PULONG k, PDRIVER_CANCEL c)
{ ioStartPacket(d,i,k,c); }
static void next(PDEVICE_OBJECT d, BOOLEAN c)
{ ioStartNextPacket(d,c); }
static void nextKey(PDEVICE_OBJECT d, BOOLEAN c, ULONG k)
{ ioStartNextPacketByKey(d,c,k); }
static PVOID find(const char *n)
{
#define F(nm,fn) if (!strcmp(n,nm)) return (PVOID)fn
    F("KeInitializeDeviceQueue",keInitializeDeviceQueue);
    F("KeInsertDeviceQueue",keInsertDeviceQueue); F("KeInsertByKeyDeviceQueue",keInsertByKeyDeviceQueue);
    F("KeRemoveDeviceQueue",keRemoveDeviceQueue); F("KeRemoveByKeyDeviceQueue",keRemoveByKeyDeviceQueue);
    F("KeRemoveByKeyDeviceQueueIfBusy",keRemoveByKeyDeviceQueueIfBusy); F("KeRemoveEntryDeviceQueue",keRemoveEntryDeviceQueue);
    F("IoStartPacket",packet); F("IoStartNextPacket",next); F("IoStartNextPacketByKey",nextKey);
    F("IoSetStartIoAttributes",ioSetStartIoAttributes); F("IoReleaseCancelSpinLock",dqCancelUnlock); F("IoCancelIrp",cancelIrp);
#undef F
    abort();
}
#define CALL(type, name) ((type)find(name))
static PIRP started[16];
static PDRIVER_CANCEL startedCancel[16];
static int starts, startNextInStart, depth, deepest;
static PIRP queueInStart;
static VOID startIo(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(WkIrql == DISPATCH_LEVEL && device->CurrentIrp == irp);
    CHECK(!cancelHeld && !queueHeld && !stateHeld);
    { KIRQL old = dqCancelLock(); dqCancelUnlock(old); }
    if (++depth > deepest) deepest = depth;
    startedCancel[starts] = irp->CancelRoutine;
    started[starts++] = irp;
    if (queueInStart) {
        PIRP more = queueInStart;
        queueInStart = NULL;
        CALL(VOID (*)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL), "IoStartPacket")(device, more, NULL, NULL);
    }
    if (startNextInStart) CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
    --depth;
}
static PIRP cancelledIrp;
static VOID cancelRoutine(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(WkIrql == DISPATCH_LEVEL);
    CHECK(CALL(BOOLEAN (*)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY), "KeRemoveEntryDeviceQueue")(&device->DeviceQueue, &irp->Tail.Overlay.DeviceQueueEntry));
    cancelledIrp = irp;
    CALL(VOID (*)(KIRQL), "IoReleaseCancelSpinLock")(irp->CancelIrql);
}

typedef VOID (*START)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL);
typedef BOOLEAN (*INSERT)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY);
typedef BOOLEAN (*INSERT_KEY)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY, ULONG);
typedef PKDEVICE_QUEUE_ENTRY (*REMOVE)(PKDEVICE_QUEUE);
typedef PKDEVICE_QUEUE_ENTRY (*REMOVE_KEY)(PKDEVICE_QUEUE, ULONG);

static void queues(void)
{
    KDEVICE_QUEUE q;
    KDEVICE_QUEUE_ENTRY e[5];
    PDEVICE_OBJECT device = makeDevice(NULL);
    PIRP irps[5];
    ULONG key;
    int i;
    WkIrql = DISPATCH_LEVEL;
    CALL(VOID (*)(PKDEVICE_QUEUE), "KeInitializeDeviceQueue")(&q);
    CHECK(q.Type == 20 && q.Size == (CSHORT)sizeof(q) && !q.Lock && !q.Busy);
    CHECK(!CALL(INSERT, "KeInsertDeviceQueue")(&q, &e[0]) && q.Busy && !e[0].Inserted);
    CHECK(CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[1], 20) && CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[2], 10) &&
          CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[3], 20) && CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[4], 30));
    CHECK(CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueue")(&q, 15) == &e[1] && CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueue")(&q, 99) == &e[2]);
    CHECK(!e[1].Inserted && !e[2].Inserted);
    CHECK(e[3].Inserted && CALL(BOOLEAN (*)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY), "KeRemoveEntryDeviceQueue")(&q, &e[3]) &&
          !CALL(BOOLEAN (*)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY), "KeRemoveEntryDeviceQueue")(&q, &e[3]));
    CHECK(CALL(REMOVE, "KeRemoveDeviceQueue")(&q) == &e[4] && !e[4].Inserted && q.Busy && !CALL(REMOVE, "KeRemoveDeviceQueue")(&q) && !q.Busy);


    /* KeRemoveByKeyDeviceQueueIfBusy: nothing from a queue that is not busy, the key's entry from one that is. */
    CHECK(!CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 0) && !q.Busy);
    CHECK(!CALL(INSERT, "KeInsertDeviceQueue")(&q, &e[0]) && q.Busy);
    CHECK(CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[1], 20) && CALL(INSERT_KEY, "KeInsertByKeyDeviceQueue")(&q, &e[2], 10));
    CHECK(CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 15) == &e[1] && q.Busy);
    CHECK(CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 5) == &e[2] && q.Busy);
    CHECK(!CALL(REMOVE_KEY, "KeRemoveByKeyDeviceQueueIfBusy")(&q, 5) && !q.Busy);

    WkIrql = PASSIVE_LEVEL;
    cancelDevice = device;
    driver.DriverStartIo = startIo;
    for (i = 0; i < 5; ++i) irps[i] = WvIoAllocateIrp(1, FALSE);
    CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
    CHECK(starts == 1 && started[0] == irps[0] && WkIrql == PASSIVE_LEVEL);
    key = 9;
    CALL(START, "IoStartPacket")(device, irps[1], &key, cancelRoutine);
    key = 5;
    CALL(START, "IoStartPacket")(device, irps[2], &key, NULL);
    CHECK(starts == 1 && irps[1]->CancelRoutine == cancelRoutine);
    irps[3]->Cancel = TRUE;            /* cancelled before it was queued */
    CALL(START, "IoStartPacket")(device, irps[3], NULL, cancelRoutine);
    CHECK(cancelledIrp == irps[3] && !irps[3]->CancelRoutine && WkIrql == PASSIVE_LEVEL);
    CHECK(CALL(BOOLEAN (*)(PIRP), "IoCancelIrp")(irps[1]) && cancelledIrp == irps[1] && WkIrql == PASSIVE_LEVEL);
    CALL(START, "IoStartPacket")(device, irps[4], NULL, NULL);
    CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN, ULONG), "IoStartNextPacketByKey")(device, FALSE, 3);
    CHECK(starts == 2 && started[1] == irps[2]);
    CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
    CHECK(starts == 3 && started[2] == irps[4]);
    CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
    CHECK(starts == 3 && !device->CurrentIrp && !device->DeviceQueue.Busy);
    startNextInStart = 1;
    CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
    CHECK(starts == 4 && !device->CurrentIrp && !device->DeviceQueue.Busy && WkIrql == PASSIVE_LEVEL);
    for (i = 0; i < 5; ++i) WvIoFreeIrp(irps[i]);
    WvIoDeleteDevice(device);

    /* IoSetStartIoAttributes (WDM 1.20). Without it, a StartIo that starts
     * the next packet is entered again inside itself; deferred, it is not:
     * the next start waits until it returns, every packet still started in
     * order. Non-cancelable: the cancel routine is cleared before StartIo
     * where the start was cancelable, kept otherwise. */
    {
        typedef VOID (*ATTRIBUTES)(PDEVICE_OBJECT, BOOLEAN, BOOLEAN);
        int round;
        for (round = 0; round < 2; ++round) {
            device = makeDevice(NULL);
            if (round) CALL(ATTRIBUTES, "IoSetStartIoAttributes")(device, TRUE, FALSE);
            for (i = 0; i < 5; ++i) irps[i] = WvIoAllocateIrp(1, FALSE);
            starts = depth = deepest = 0;
            startNextInStart = 0;
            CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
            for (i = 1; i < 4; ++i) CALL(START, "IoStartPacket")(device, irps[i], NULL, NULL);
            CHECK(starts == 1);
            startNextInStart = 1;
            CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
            CHECK(starts == 4 && started[1] == irps[1] && started[2] == irps[2] && started[3] == irps[3]);
            CHECK(deepest == (round ? 1 : 3) && !device->CurrentIrp && !device->DeviceQueue.Busy);
            CHECK(WkIrql == PASSIVE_LEVEL && dqExtra(device)->StartIoCount == 0);
            /* Entered from IoStartPacket: a packet it queues and the next
             * start it asks wait until it returns, when deferred. */
            starts = depth = deepest = 0;
            queueInStart = irps[4];
            CALL(START, "IoStartPacket")(device, irps[0], NULL, NULL);
            CHECK(starts == 2 && started[0] == irps[0] && started[1] == irps[4]);
            CHECK(deepest == (round ? 1 : 2) && !device->CurrentIrp && !device->DeviceQueue.Busy);
            CHECK(dqExtra(device)->StartIoCount == 0 && WkIrql == PASSIVE_LEVEL);
            startNextInStart = 0;
            for (i = 0; i < 5; ++i) WvIoFreeIrp(irps[i]);
            WvIoDeleteDevice(device);
        }
        device = makeDevice(NULL);
        CALL(ATTRIBUTES, "IoSetStartIoAttributes")(device, FALSE, TRUE);
        CALL(ATTRIBUTES, "IoSetStartIoAttributes")(device, FALSE, FALSE);    /* never cleared */
        for (i = 0; i < 5; ++i) irps[i] = WvIoAllocateIrp(1, FALSE);
        starts = 0;
        CALL(START, "IoStartPacket")(device, irps[0], NULL, cancelRoutine);
        CHECK(starts == 1 && !startedCancel[0] && !irps[0]->CancelRoutine);
        CALL(START, "IoStartPacket")(device, irps[1], NULL, cancelRoutine);
        CALL(START, "IoStartPacket")(device, irps[2], NULL, cancelRoutine);
        CHECK(starts == 1 && irps[1]->CancelRoutine == cancelRoutine);    /* queued: still cancelable */
        CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
        CHECK(starts == 2 && started[1] == irps[1] && !startedCancel[1]);
        CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, FALSE);
        CHECK(starts == 3 && started[2] == irps[2] && startedCancel[2] == cancelRoutine);
        irps[2]->CancelRoutine = NULL;
        CALL(VOID (*)(PDEVICE_OBJECT, BOOLEAN), "IoStartNextPacket")(device, TRUE);
        CHECK(starts == 3 && !device->CurrentIrp);
        for (i = 0; i < 5; ++i) WvIoFreeIrp(irps[i]);
        WvIoDeleteDevice(device);
    }
}


static pthread_mutex_t gateLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate = PTHREAD_COND_INITIALIZER;
static int entered, proceed, concurrentStarts;
static PDEVICE_OBJECT concurrentDevice;
static IRP concurrentIrps[2];
static void concurrentStart(PDEVICE_OBJECT d, PIRP irp)
{
    CHECK(WkIrql == DISPATCH_LEVEL && !cancelHeld && !queueHeld && !stateHeld);
    (void)d;
    ++concurrentStarts;
    if (irp == concurrentIrps) {
        pthread_mutex_lock(&gateLock); entered = 1; pthread_cond_broadcast(&gate);
        while (!proceed) pthread_cond_wait(&gate, &gateLock);
        pthread_mutex_unlock(&gateLock);
    }
}
static void *runFirst(void *unused)
{ (void)unused; packet(concurrentDevice, concurrentIrps, NULL, NULL); CHECK(WkIrql == PASSIVE_LEVEL); return NULL; }
int main(void)
{
    pthread_t t;
    KDEVICE_QUEUE q;
    KDEVICE_QUEUE_ENTRY a = {0}, b = {0};
    {
        DQ_START records[3] = {{0}}, *list = NULL;
        DEVICE_OBJECT devices[3] = {{0}};
        ULONG offset, bytes;
        int i;
        CHECK(WhStartLayout(0, &offset, &bytes) && offset == 0 && bytes == sizeof(DQ_START));
        CHECK(WhStartLayout(1, &offset, &bytes) && offset == 4 && bytes == 4 + sizeof(DQ_START));
        CHECK(WhStartLayout(0x10000, &offset, &bytes) && offset == 0x10000);
        CHECK(!WhStartLayout(0xffffffffu, &offset, &bytes));
        /* PoSetPowerState's old state: each device's own, the two kinds apart. */
        CHECK(WhStartPower(records, FALSE, PowerDeviceD3) == PowerDeviceD0);
        CHECK(WhStartPower(records + 1, FALSE, PowerDeviceD2) == PowerDeviceD0);
        CHECK(WhStartPower(records, TRUE, PowerSystemHibernate) == PowerSystemWorking);
        CHECK(WhStartPower(records, FALSE, PowerDeviceD0) == PowerDeviceD3);
        CHECK(WhStartPower(records, TRUE, PowerSystemWorking) == PowerSystemHibernate);
        CHECK(WhStartPower(records + 1, FALSE, PowerDeviceD0) == PowerDeviceD2);
        for (i = 0; i < 3; ++i) WhStartInsert(&list, devices + i, records + i);
        CHECK(WhStartFind(list, devices) == records && WhStartFind(list, devices + 2) == records + 2);
        WhStartRemove(&list, devices + 1);
        CHECK(!WhStartFind(list, devices + 1) && WhStartFind(list, devices) == records);
        WhStartRemove(&list, devices + 2); CHECK(list == records);
        WhStartRemove(&list, devices); WhStartRemove(&list, devices); CHECK(!list);
    }
    queues();
    {
        /* A device without a start record: the attributes are refused with
         * the backend's note, and packets still start, undeferred. */
        DEVICE_OBJECT bare;
        IRP one;
        memset(&bare, 0, sizeof(bare)); memset(&one, 0, sizeof(one));
        bare.DriverObject = &driver;
        driver.DriverStartIo = startIo;
        ioSetStartIoAttributes(&bare, TRUE, TRUE);
        CHECK(noRecords == 1);
        starts = 0; startNextInStart = 0; queueInStart = NULL;
        WkIrql = PASSIVE_LEVEL;
        packet(&bare, &one, NULL, NULL);
        CHECK(starts == 1 && started[0] == &one && WkIrql == PASSIVE_LEVEL);
        next(&bare, TRUE);
        CHECK(starts == 1 && !bare.CurrentIrp && !bare.DeviceQueue.Busy);
    }
    {
        DEVICE_OBJECT bare = {0};
        DRIVER_OBJECT noStart = {0};
        IRP packets[4] = {{0}};
        int before = cancelCalls;
        bare.DriverObject = &noStart;
        checkedQueue = &bare.DeviceQueue;
        expectedCancelHeld = ALWAYS_CANCEL_LOCK;
        packet(&bare, packets, NULL, NULL);
        packet(&bare, packets + 1, NULL, NULL);
        packet(&bare, packets + 2, NULL, NULL);
        CHECK(cancelCalls == before + 3 * ALWAYS_CANCEL_LOCK);
        before = cancelCalls;
        next(&bare, FALSE);
        CHECK(cancelCalls == before + ALWAYS_CANCEL_LOCK);
        CHECK(bare.CurrentIrp == packets + 1);
        before = cancelCalls;
        nextKey(&bare, FALSE, 0);
        CHECK(cancelCalls == before + ALWAYS_CANCEL_LOCK);
        CHECK(bare.CurrentIrp == packets + 2);
        expectedCancelHeld = TRUE;
        packet(&bare, packets + 3, NULL, cancelRoutine);
        nextKey(&bare, TRUE, 0);
        CHECK(bare.CurrentIrp == packets + 3 && queueLockChecks == 7);
        checkedQueue = NULL;
    }
    WkIrql = DISPATCH_LEVEL;
    keInitializeDeviceQueue(&q); keInsertDeviceQueue(&q, &a); keInsertDeviceQueue(&q, &b);
    flipBusyAtLock = &q;
    CHECK(!keRemoveByKeyDeviceQueueIfBusy(&q, 0) && b.Inserted && !q.Busy);
    WkIrql = PASSIVE_LEVEL;
    CHECK(keRemoveEntryDeviceQueue(&q, &b) && WkIrql == PASSIVE_LEVEL);
    concurrentDevice = makeDevice(NULL);
    driver.DriverStartIo = concurrentStart;
    ioSetStartIoAttributes(concurrentDevice, TRUE, FALSE);
    pthread_create(&t, NULL, runFirst, NULL);
    pthread_mutex_lock(&gateLock);
    while (!entered) pthread_cond_wait(&gate, &gateLock);
    pthread_mutex_unlock(&gateLock);
    packet(concurrentDevice, concurrentIrps + 1, NULL, NULL);
    next(concurrentDevice, TRUE);
    CHECK(concurrentStarts == 1 && dqExtra(concurrentDevice)->StartIoCount == 1);
    pthread_mutex_lock(&gateLock); proceed = 1; pthread_cond_broadcast(&gate); pthread_mutex_unlock(&gateLock);
    pthread_join(t, NULL);
    CHECK(concurrentStarts == 2 && dqExtra(concurrentDevice)->StartIoCount == 0);
    next(concurrentDevice, TRUE); deleteDevice(concurrentDevice);
    printf("%s: %d host device queue checks, %d failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
