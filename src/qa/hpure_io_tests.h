/* Cases of the host I/O transitions, included by hpure_test.c.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdlib.h>
#include <pthread.h>
#include <sched.h>
#include "../host/hiopure.h"
static long ioBlocks, ioRefs;
static int ioAllocLimit = -1;
static int ioFailAlloc, ioLogFail, ioLost, ioWrites, ioDirty;
static void *ioAlloc(unsigned long n)
{
    void *p;
    if (ioFailAlloc || ioAllocLimit == 0) return NULL;
    if (ioAllocLimit > 0) --ioAllocLimit;
    p = calloc(1, n); if (p) __atomic_add_fetch(&ioBlocks, 1, __ATOMIC_SEQ_CST);
    if (p && ioDirty) memset(p, 0xcc, n);
    return p;
}
static void ioFreeBlock(void *p)
{ if (p) { __atomic_add_fetch(&ioBlocks, -1, __ATOMIC_SEQ_CST); free(p); } }
static void ioRef(void *object) { CHECK(object == &ioRefs); ++ioRefs; }
static void ioDeref(void *object) { CHECK(object == &ioRefs); --ioRefs; }
static unsigned char ioSystemPacket[256];
static void *ioSystemLog(void *object, unsigned char size)
{ CHECK(object == &ioRefs && ioRefs == 1 && size == 32); return ioLogFail ? NULL : ioSystemPacket; }
static void ioSystemWrite(void *p)
{ CHECK(p == ioSystemPacket && ((unsigned char *)p)[7] == 0xa5); ++ioWrites; }
static void ioCopy(void *to, const void *from, unsigned long bytes) { memcpy(to, from, bytes); }
static void ioLostLog(void) { ++ioLost; }
static const WH_LOG_OPS ioLogOps = { ioAlloc, ioFreeBlock, ioRef, ioDeref, ioSystemLog, ioSystemWrite, ioCopy, ioLostLog };

static WH_IRQ_TABLE ioTable;
static pthread_mutex_t ioMutex = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local unsigned char ioIrql;
static int ioConnectFail, ioDisconnected, ioRefused, ioWaited, ioReconnecting, ioReconnected;
static int ioObject, ioOtherObject;
static void *ioGivenLock;
static void ioSerialize(void) { pthread_mutex_lock(&ioMutex); }
static void ioUnserialize(void) { pthread_mutex_unlock(&ioMutex); }
static long ioConnect(void *args, void **object, void *lock)
{
    WH_IRQ_BLOCK *b;
    unsigned i;
    for (b = WK_LOAD_PTR(&ioTable.First); b; b = WK_LOAD_PTR(&b->Next))
        for (i = 0; i < WH_IRQ_SLOTS; ++i) {
            WH_IRQ_ENTRY *e = WK_LOAD_PTR(&b->Slots[i]);
            if (e) CHECK(e->Object && e->Lock && e->Irql);
        }
    CHECK(lock != NULL);
    ioGivenLock = lock;
    if (ioConnectFail) return -1;
    *object = args;
    /* An entry cannot already be visible when the system is called. */
    CHECK(WhIrqFind(&ioTable, args) == NULL);
    return 0;
}
static void ioDisconnect(void *object)
{
    WH_IRQ_ENTRY *e = WhIrqFind(&ioTable, object);
    CHECK(e && WK_LOAD(&e->State) == WH_IRQ_CLOSING && WK_LOAD(&e->Holders) == 0);
    __atomic_add_fetch(&ioDisconnected, 1, __ATOMIC_SEQ_CST);
}
static unsigned char ioRaise(unsigned char level)
{ unsigned char old = ioIrql; CHECK(level >= old); ioIrql = level; return old; }
static void ioLower(unsigned char level) { ioIrql = level; }
static void ioLock(void *lock)
{
    CHECK(ioIrql >= 2);
    while (__atomic_exchange_n((unsigned long *)lock, 1, __ATOMIC_ACQUIRE)) sched_yield();
}
static void ioUnlock(void *lock)
{ CHECK(__atomic_load_n((unsigned long *)lock, __ATOMIC_ACQUIRE) == 1); __atomic_store_n((unsigned long *)lock, 0, __ATOMIC_RELEASE); }
static void ioWait(void) { __atomic_store_n(&ioWaited, 1, __ATOMIC_RELEASE); sched_yield(); }
static void ioRefuse(void) { __atomic_add_fetch(&ioRefused, 1, __ATOMIC_SEQ_CST); }
static const WH_IRQ_OPS ioIrqOps = { ioAlloc, ioFreeBlock, ioSerialize, ioUnserialize, ioConnect, ioDisconnect,
    ioRaise, ioLower, ioLock, ioUnlock, ioWait, ioRefuse };
static void *ioDisconnectWorker(void *object)
{ WhIrqDisconnect(&ioTable, &ioIrqOps, object); return NULL; }
static unsigned long ioReconnectLock;
static void *ioReconnectWorker(void *unused)
{
    void *object;
    (void)unused;
    __atomic_store_n(&ioReconnecting, 1, __ATOMIC_RELEASE);
    CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioObject, &object, &ioReconnectLock, 7) == 0);
    __atomic_store_n(&ioReconnected, 1, __ATOMIC_RELEASE);
    return NULL;
}
static int ioHoldsReady, ioHoldsRelease;
static void *ioHoldWorker(void *object)
{
    unsigned char old = WhIrqAcquire(&ioTable, &ioIrqOps, object, ioIrql);
    CHECK(ioIrql == (object == &ioObject ? 5 : 6));
    __atomic_add_fetch(&ioHoldsReady, 1, __ATOMIC_SEQ_CST);
    while (!__atomic_load_n(&ioHoldsRelease, __ATOMIC_ACQUIRE)) sched_yield();
    WhIrqRelease(&ioTable, &ioIrqOps, object, old);
    CHECK(ioIrql == 0);
    return NULL;
}
static unsigned char ioThread[64];
static unsigned ioApcAt, ioApcWidth;
static void ioApcAdjust(int delta)
{
    unsigned i, value = 0;
    for (i = 0; i < ioApcWidth; ++i) value |= (unsigned)ioThread[ioApcAt + i] << (8 * i);
    value += delta;
    for (i = 0; i < ioApcWidth; ++i) ioThread[ioApcAt + i] = (unsigned char)(value >> (8 * i));
}
static void ioEnter(void) { ioApcAdjust(-1); }
static void ioLeave(void) { ioApcAdjust(1); }
/* The system worker path (WhSecurityRunWorker): a fake Queue defers the
 * routine and runs it inside Wait, so the reference, queue, routine run,
 * dereference and free order is observable; the worker block is calloc'd
 * apart from the descriptor pool (ioBlocks). */
static int wkAllocCount, wkFreeCount, wkRefCount, wkDerefCount, wkQueueCount, wkWaitCount;
static int wkOrder[128], wkOrderAt;
static int wkFailAlloc;
static void *wkRunContext, *wkWorkerBlock;
static void (*wkRunRoutine)(void *);
static void wkNote(int step) { if (wkOrderAt < 128) wkOrder[wkOrderAt++] = step; }
static void *wkAllocate(unsigned long bytes)
{
    if (wkFailAlloc) return NULL;
    ++wkAllocCount;
    wkNote(1);
    wkWorkerBlock = calloc(1, bytes);
    return wkWorkerBlock;
}
static void wkFree(void *p)
{
    ++wkFreeCount;
    wkNote(6);
    free(p);
    wkWorkerBlock = NULL;
}
static void wkReference(void *object) { ++wkRefCount; wkNote(2); CHECK(object == &ioObject); }
static void wkDereference(void *object) { ++wkDerefCount; wkNote(5); CHECK(object == &ioObject); }
static void wkQueue(void *context, void (*routine)(void *))
{
    ++wkQueueCount;
    wkNote(3);
    CHECK(context == wkWorkerBlock);
    wkRunRoutine = routine;
    wkRunContext = context;
}
static void wkWait(void *context)
{
    ++wkWaitCount;
    wkNote(4);
    CHECK(context == wkWorkerBlock);
    wkRunRoutine(wkRunContext);
    wkRunRoutine = NULL;
    wkRunContext = NULL;
}
static const WH_SECURITY_WORKER_OPS wkWorkerOps = { wkAllocate, wkFree, wkReference, wkDereference, wkQueue, wkWait };

/* The descriptor hooks the worker's WhSecurityWork reads; counted apart from
 * the System-process fake so a direct WhSecurityRunWorker call can observe
 * the open, query and close without the inside-System checks. */
static int wkOpenCalls, wkQueryCalls, wkCloseCalls, wkOpenFails;
static int wkInSystem(void) { return 0; }
static long wkOpen(void *object, void **handle)
{
    ++wkOpenCalls;
    if (wkOpenFails) return -1;
    *handle = object;
    return 0;
}
static long wkQuery(void *handle, void *buffer, unsigned long bytes, unsigned long *needed)
{
    (void)handle;
    ++wkQueryCalls;
    *needed = 16;
    if (bytes < 16) return WH_SECURITY_SMALL;
    memset(buffer, 0x7e, bytes);
    return 0;
}
static void wkClose(void *handle) { (void)handle; ++wkCloseCalls; }
static const WH_SECURITY_OPS wkSecurityOps = { wkInSystem, NULL, wkOpen, wkQuery, wkClose, ioAlloc, ioFreeBlock };
static int ioSecurityMode, ioSecurityCalls, ioSecurityCloses, ioSecurityRunCalls, ioSecurityInside, ioSecurityInSystemFlag;
static int ioSecurityInSystem(void) { return ioSecurityInSystemFlag; }
static long ioSecurityRun(WH_SECURITY_WORK *work)
{
    long status;
    ++ioSecurityRunCalls;
    ioSecurityInside = 1;
    status = WhSecurityRunWorker(&wkWorkerOps, work);
    ioSecurityInside = 0;
    return status;
}
static long ioOpenSecurity(void *object, void **handle)
{
    /* Directly when in the System process, inside RunInSystem otherwise. */
    CHECK(ioSecurityInside == !ioSecurityInSystemFlag && object == &ioObject);
    if (ioSecurityMode == 1) return -1;
    *handle = object;
    return 0;
}
static long ioQuerySecurity(void *handle, void *buffer, unsigned long bytes, unsigned long *needed)
{
    CHECK(ioSecurityInside == !ioSecurityInSystemFlag && handle == &ioObject);
    ++ioSecurityCalls;
    if (ioSecurityMode == 5) return 0;
    if (ioSecurityMode == 2 || (ioSecurityMode == 4 && buffer)) return -2;
    *needed = ioSecurityMode == 3 && ioSecurityCalls > 1 ? 64 : 32;
    if (bytes < *needed) return WH_SECURITY_SMALL;
    memset(buffer, 0x7e, bytes); return 0;
}
static void ioCloseSecurity(void *handle)
{
    CHECK(ioSecurityInside == !ioSecurityInSystemFlag && handle == &ioObject);
    ++ioSecurityCloses;
}
static const WH_SECURITY_OPS ioSecurityOps = { ioSecurityInSystem, ioSecurityRun, ioOpenSecurity, ioQuerySecurity, ioCloseSecurity, ioAlloc, ioFreeBlock };
static void ioPureTests(void)
{
    unsigned char *packet, old;
    unsigned long externalLock = 0, thirdLock = 0;
    void *object, *other, *descriptor;
    WH_IRQ_ENTRY *first, *second, *third;
    pthread_t disconnectThread, reconnectThread, holders[2];
    unsigned i, allocatedCount;
    long baseline;
    unsigned char allocated;
    WH_APC_ID ids[] = { { 10, 20, 16, 1 }, { 30, 40, 32, 4 } };
    CHECK(!WhLogAllocate(&ioLogOps, &ioRefs, 0, 16, 240));
    CHECK(!WhLogAllocate(&ioLogOps, &ioRefs, 241, 16, 240));
    CHECK(!WhLogAllocate(&ioLogOps, &ioRefs, 15, 16, 240) && ioRefs == 0 && ioBlocks == 0);
    WhLogFree(&ioLogOps, NULL);
    ioFailAlloc = 1; CHECK(!WhLogAllocate(&ioLogOps, &ioRefs, 32, 16, 240)); ioFailAlloc = 0;
    packet = WhLogAllocate(&ioLogOps, &ioRefs, 32, 16, 240);
    CHECK(packet && ioRefs == 1); WhLogFree(&ioLogOps, packet); CHECK(ioRefs == 0 && ioBlocks == 0);
    /* Handed out zeroed whatever the pool held. */
    ioDirty = 1; packet = WhLogAllocate(&ioLogOps, &ioRefs, 32, 16, 240); ioDirty = 0;
    for (i = 0; packet && i < 32; ++i) CHECK(packet[i] == 0);
    WhLogFree(&ioLogOps, packet); CHECK(ioRefs == 0 && ioBlocks == 0);
    /* The test drops the owner's last reference while the packet owns one. */
    ioRefs = 1; packet = WhLogAllocate(&ioLogOps, &ioRefs, 32, 16, 240); --ioRefs;
    packet[7] = 0xa5; WhLogWrite(&ioLogOps, packet);
    CHECK(ioWrites == 1 && ioRefs == 0 && ioBlocks == 0 && ioLost == 0);
    packet = WhLogAllocate(&ioLogOps, &ioRefs, 32, 16, 240); ioLogFail = 1; WhLogWrite(&ioLogOps, packet);
    CHECK(ioLost == 1 && ioWrites == 1 && ioRefs == 0 && ioBlocks == 0);

    ioFailAlloc = 1;
    CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioObject, &object, NULL, 5) < 0);
    ioFailAlloc = 0; ioAllocLimit = 1;
    CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioObject, &object, NULL, 5) < 0);
    CHECK(ioBlocks == 0 && !ioTable.First); ioAllocLimit = -1;
    ioConnectFail = 1;
    CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioObject, &object, NULL, 5) < 0);
    CHECK(!WhIrqFind(&ioTable, &ioObject)); ioConnectFail = 0;
    CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioObject, &object, NULL, 5) == 0);
    first = WhIrqFind(&ioTable, object);
    CHECK(first && first->Lock == &first->OwnLock && ioGivenLock == first->Lock && first->Irql == 5);
    old = WhIrqAcquire(&ioTable, &ioIrqOps, object, ioIrql);
    CHECK(old == 0 && ioIrql == 5 && first->OwnLock == 1);
    WhIrqRelease(&ioTable, &ioIrqOps, object, old);
    ioIrql = 5; old = WhIrqAcquire(&ioTable, &ioIrqOps, object, ioIrql);
    CHECK(old == 5 && ioIrql == 5); WhIrqRelease(&ioTable, &ioIrqOps, object, old); ioIrql = 0;
    CHECK(WhIrqAcquire(&ioTable, &ioIrqOps, &thirdLock, 0) == 0 && ioRefused == 1);
    CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioOtherObject, &other, &externalLock, 6) == 0);
    pthread_create(&holders[0], NULL, ioHoldWorker, object);
    pthread_create(&holders[1], NULL, ioHoldWorker, other);
    while (__atomic_load_n(&ioHoldsReady, __ATOMIC_ACQUIRE) != 2) sched_yield();
    /* Two active locks do not block a third connection or table growth. */
    for (i = 0; i < WH_IRQ_SLOTS; ++i) {
        void *dummy;
        CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioThread[i], &dummy, &thirdLock, 8) == 0);
    }
    pthread_create(&disconnectThread, NULL, ioDisconnectWorker, object);
    while (!__atomic_load_n(&ioWaited, __ATOMIC_ACQUIRE)) sched_yield();
    CHECK(WK_LOAD(&first->State) == WH_IRQ_CLOSING && WK_LOAD(&first->Holders) == 1 && ioDisconnected == 0);
    /* A lookup made before closing does not gain admission afterwards. */
    CHECK(!WhIrqAdmit(first) && WK_LOAD(&first->Holders) == 1);
    CHECK(WhIrqAcquire(&ioTable, &ioIrqOps, object, 0) == 0 && WK_LOAD(&first->Holders) == 1);
    pthread_create(&reconnectThread, NULL, ioReconnectWorker, NULL);
    while (!__atomic_load_n(&ioReconnecting, __ATOMIC_ACQUIRE)) sched_yield();
    /* Time for an unserialized connect to run before the check. */
    for (i = 0; i < 20000 && !__atomic_load_n(&ioReconnected, __ATOMIC_ACQUIRE); ++i) sched_yield();
    CHECK(!__atomic_load_n(&ioReconnected, __ATOMIC_ACQUIRE));
    __atomic_store_n(&ioHoldsRelease, 1, __ATOMIC_RELEASE);
    pthread_join(holders[0], NULL); pthread_join(holders[1], NULL);
    pthread_join(disconnectThread, NULL); pthread_join(reconnectThread, NULL);
    second = WhIrqFind(&ioTable, object);
    CHECK(WK_LOAD(&first->State) == WH_IRQ_RETIRED && second != first && second->Irql == 7);
    CHECK(!WhIrqAdmit(first) && WK_LOAD(&first->Holders) == 0);
    old = WhIrqAcquire(&ioTable, &ioIrqOps, object, 0);
    CHECK(ioReconnectLock == 1 && ioIrql == 7); WhIrqRelease(&ioTable, &ioIrqOps, object, old);
    baseline = ioBlocks; WhIrqDisconnect(&ioTable, &ioIrqOps, object); CHECK(ioBlocks == baseline);
    CHECK(WhIrqAcquire(&ioTable, &ioIrqOps, object, 0) == 0);
    CHECK(WhIrqConnect(&ioTable, &ioIrqOps, &ioObject, &object, &externalLock, 9) == 0);
    third = WhIrqFind(&ioTable, object);
    CHECK(third != second && third != first && third->Lock == &externalLock);
    old = WhIrqAcquire(&ioTable, &ioIrqOps, object, 0);
    CHECK(ioIrql == 9 && externalLock == 1); WhIrqRelease(&ioTable, &ioIrqOps, object, old);
    WhIrqDisconnect(&ioTable, &ioIrqOps, object);
    /* Only the test, after every reader has joined, reclaims the records. */
    allocatedCount = 0;
    while (ioTable.First) {
        WH_IRQ_BLOCK *b = ioTable.First;
        ioTable.First = b->Next;
        for (i = 0; i < WH_IRQ_SLOTS; ++i) if (b->Slots[i]) { ioFreeBlock(b->Slots[i]); ++allocatedCount; }
        ioFreeBlock(b);
    }
    CHECK(allocatedCount == WH_IRQ_SLOTS + 4 && ioBlocks == 0);
    for (i = 0; i < 2; ++i) {
        const WH_APC_ID *id = WhApcIdentity(ids, 2, ids[i].Stamp, ids[i].Checksum);
        WH_APC_ID wrong = ids[i];
        ioApcAt = id->Offset; ioApcWidth = id->Width;
        CHECK(WhApcVerify(id, ioThread, ioEnter, ioLeave));
        wrong.Offset += 4; CHECK(!WhApcVerify(&wrong, ioThread, ioEnter, ioLeave));
        CHECK(WhApcValue(ioThread, id) == 0);
    }
    CHECK(!WhApcIdentity(ids, 2, 10, 21));
    CHECK(!WhApcIdentity(ids, 2, 11, 20));
    CHECK(!WhApcVerify(NULL, ioThread, ioEnter, ioLeave));
    for (ioSecurityInSystemFlag = 1; ioSecurityInSystemFlag >= 0; --ioSecurityInSystemFlag) {
        /* In the System process the work runs directly and RunInSystem is
         * not called; elsewhere RunInSystem is called once and the open,
         * query and close all run inside it (the hooks check). */
        for (ioSecurityMode = 0; ioSecurityMode < 6; ++ioSecurityMode) {
            long status;
            ioSecurityCalls = ioSecurityCloses = ioSecurityRunCalls = 0;
            status = WhSecurityGet(&ioSecurityOps, &ioObject, &descriptor, &allocated);
            CHECK(ioSecurityRunCalls == (ioSecurityInSystemFlag ? 0 : 1));
            CHECK(ioSecurityCloses == (ioSecurityMode != 1));
            if (ioSecurityMode == 1 || ioSecurityMode == 2 || ioSecurityMode == 4) CHECK(status < 0 && !descriptor && !allocated);
            else if (ioSecurityMode == 5) CHECK(status == 0 && !descriptor && !allocated);
            else {
                CHECK(status == 0 && descriptor && allocated && ((unsigned char *)descriptor)[0] == 0x7e);
                CHECK(ioSecurityCalls == (ioSecurityMode == 3 ? 3 : 2));
                WhSecurityRelease(&ioSecurityOps, descriptor, 0); CHECK(ioBlocks == 1);
                WhSecurityRelease(&ioSecurityOps, descriptor, allocated);
            }
            CHECK(ioBlocks == 0);
        }
        /* An open failure inside the worker leaves nothing: no handle, no
         * query, no descriptor, no block. */
        ioSecurityMode = 1; ioSecurityCalls = ioSecurityCloses = ioSecurityRunCalls = 0;
        CHECK(WhSecurityGet(&ioSecurityOps, &ioObject, &descriptor, &allocated) < 0);
        CHECK(ioSecurityRunCalls == (ioSecurityInSystemFlag ? 0 : 1));
        CHECK(ioSecurityCalls == 0 && ioSecurityCloses == 0 && !descriptor && !allocated && ioBlocks == 0);
    }
    ioSecurityInSystemFlag = 0;
    ioSecurityMode = 3; ioSecurityCalls = ioSecurityCloses = ioSecurityRunCalls = 0; ioAllocLimit = 1;
    CHECK(WhSecurityGet(&ioSecurityOps, &ioObject, &descriptor, &allocated) < 0);
    CHECK(ioSecurityRunCalls == 1 && ioSecurityCloses == 1 && ioSecurityCalls == 2 && !descriptor && !allocated && ioBlocks == 0);
    ioAllocLimit = -1;
    ioSecurityMode = 0; ioSecurityCloses = 0; ioSecurityRunCalls = 0; ioFailAlloc = 1;
    CHECK(WhSecurityGet(&ioSecurityOps, &ioObject, &descriptor, &allocated) < 0);
    CHECK(ioSecurityRunCalls == 1 && ioSecurityCloses == 1 && !descriptor && !allocated && ioBlocks == 0);
    ioFailAlloc = 0;
    /* WhSecurityGet with InSystem false runs the work through the worker
     * fakes: the Queue and Wait hooks are each taken once. */
    ioSecurityInSystemFlag = 0;
    ioSecurityMode = 0; ioSecurityCalls = ioSecurityCloses = ioSecurityRunCalls = 0;
    wkQueueCount = wkWaitCount = wkRefCount = wkDerefCount = 0;
    descriptor = NULL; allocated = 0;
    CHECK(WhSecurityGet(&ioSecurityOps, &ioObject, &descriptor, &allocated) == 0);
    CHECK(ioSecurityRunCalls == 1 && wkQueueCount == 1 && wkWaitCount == 1 && wkRefCount == 1 && wkDerefCount == 1);
    CHECK(descriptor && allocated && ioBlocks == 1);
    WhSecurityRelease(&ioSecurityOps, descriptor, allocated); CHECK(ioBlocks == 0);
    /* WhSecurityRunWorker directly: the order, the exactly-once cleanup, the
     * status and descriptor propagated, an allocation failure and an open
     * failure inside the worker. */
    {
        WH_SECURITY_WORK work;
        work.Ops = &wkSecurityOps;
        work.Object = &ioObject;
        work.Descriptor = &descriptor;
        work.Allocated = &allocated;
        wkOrderAt = 0;
        wkAllocCount = wkFreeCount = wkRefCount = wkDerefCount = wkQueueCount = wkWaitCount = 0;
        wkOpenCalls = wkQueryCalls = wkCloseCalls = 0;
        wkOpenFails = 0; wkFailAlloc = 0;
        wkRunRoutine = NULL; wkRunContext = NULL; wkWorkerBlock = NULL;
        descriptor = NULL; allocated = 0;
        CHECK(WhSecurityRunWorker(&wkWorkerOps, &work) == 0);
        CHECK(descriptor && allocated && ((unsigned char *)descriptor)[0] == 0x7e);
        CHECK(wkOpenCalls == 1 && wkQueryCalls == 2 && wkCloseCalls == 1);
        CHECK(wkAllocCount == 1 && wkRefCount == 1 && wkDerefCount == 1 && wkFreeCount == 1 &&
              wkQueueCount == 1 && wkWaitCount == 1);
        CHECK(wkOrderAt == 6 && wkOrder[0] == 1 && wkOrder[1] == 2 && wkOrder[2] == 3 &&
              wkOrder[3] == 4 && wkOrder[4] == 5 && wkOrder[5] == 6);
        CHECK(!wkRunRoutine && !wkRunContext && !wkWorkerBlock);
        CHECK(ioBlocks == 1);
        WhSecurityRelease(&wkSecurityOps, descriptor, 0); CHECK(ioBlocks == 1);
        WhSecurityRelease(&wkSecurityOps, descriptor, allocated); CHECK(ioBlocks == 0);
        /* The open failing inside the worker: no descriptor, no query, no
         * close, the worker block still referenced and freed exactly once. */
        wkOrderAt = 0;
        wkAllocCount = wkFreeCount = wkRefCount = wkDerefCount = wkQueueCount = wkWaitCount = 0;
        wkOpenCalls = wkQueryCalls = wkCloseCalls = 0;
        wkOpenFails = 1;
        descriptor = NULL; allocated = 0;
        CHECK(WhSecurityRunWorker(&wkWorkerOps, &work) < 0);
        CHECK(!descriptor && !allocated && wkOpenCalls == 1 && wkQueryCalls == 0 && wkCloseCalls == 0);
        CHECK(wkAllocCount == 1 && wkRefCount == 1 && wkDerefCount == 1 && wkFreeCount == 1 && ioBlocks == 0);
        wkOpenFails = 0;
        /* The allocation failure: nothing referenced, nothing queued. */
        wkAllocCount = wkFreeCount = wkRefCount = wkDerefCount = wkQueueCount = wkWaitCount = 0;
        wkOpenCalls = wkQueryCalls = wkCloseCalls = 0;
        wkFailAlloc = 1;
        CHECK(WhSecurityRunWorker(&wkWorkerOps, &work) == -1073741670L);
        CHECK(wkAllocCount == 0 && wkRefCount == 0 && wkDerefCount == 0 && wkFreeCount == 0 &&
              wkQueueCount == 0 && wkWaitCount == 0);
        CHECK(wkOpenCalls == 0 && wkQueryCalls == 0 && wkCloseCalls == 0);
        wkFailAlloc = 0;
    }
}
