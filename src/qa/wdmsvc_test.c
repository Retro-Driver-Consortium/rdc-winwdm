/* Host test of the shared services (src/kernel/wdmsvc.c, wdmnotify.c; design
 * record 0005) over hooks of its own: real threads, a mutex for the spin
 * lock, and paged memory that cannot be touched while the lock is held, as
 * on NT, where a page fault at DISPATCH_LEVEL is a stop. A service that
 * touches paged memory there ends the test with a signal.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <ntddk.h>
#include "wdmsvc.h"
#include "wdmnotify.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define ARENA 0x100000
static unsigned char *paged;
static size_t pagedUsed;
static long nonpagedOut, driverRefs;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER, eventLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t eventSet = PTHREAD_COND_INITIALIZER;
static __thread int holding;

static void *pagedAllocate(size_t bytes)
{
    void *p = paged + pagedUsed;
    pagedUsed += (bytes + 15) & ~(size_t)15;
    return p;
}
void *WkRtlAllocate(unsigned long bytes) { return pagedAllocate(bytes); }
PVOID WkSvcAllocate(ULONG bytes) { ++nonpagedOut; return malloc(bytes); }
VOID WkSvcFree(PVOID p)
{
    CHECK(!holding);
    if ((unsigned char *)p >= paged && (unsigned char *)p < paged + ARENA) return;
    --nonpagedOut;
    free(p);
}
KIRQL WkSvcLock(VOID)
{
    pthread_mutex_lock(&lock);
    holding = 1;
    mprotect(paged, ARENA, PROT_NONE);
    return 0;
}
VOID WkSvcUnlock(KIRQL old)
{
    (void)old;
    mprotect(paged, ARENA, PROT_READ | PROT_WRITE);
    holding = 0;
    pthread_mutex_unlock(&lock);
}
ULONG WkSvcTimeIncrement(VOID) { return 100000; }
NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed)
{
    (void)pdo; (void)bytes; (void)buffer; (void)needed;
    return STATUS_NOT_IMPLEMENTED;
}
PVOID WkSvcThread(VOID) { return (PVOID)(ULONG_PTR)pthread_self(); }
BOOLEAN WkSvcCanWait(VOID) { return TRUE; }
VOID WkSvcInitializeEvent(PKEVENT event) { event->Header.SignalState = 0; }
VOID WkSvcSignal(PKEVENT event)
{
    pthread_mutex_lock(&eventLock);
    event->Header.SignalState = 1;
    pthread_cond_broadcast(&eventSet);
    pthread_mutex_unlock(&eventLock);
}
static int waits;
VOID WkSvcWait(PKEVENT event)
{
    CHECK(!holding);
    pthread_mutex_lock(&eventLock);
    ++waits;
    while (!event->Header.SignalState) pthread_cond_wait(&eventSet, &eventLock);
    event->Header.SignalState = 0;
    pthread_mutex_unlock(&eventLock);
}
VOID WkSvcHoldDriver(PDRIVER_OBJECT driver) { (void)driver; ++driverRefs; }
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver) { (void)driver; --driverRefs; }

static PVOID find(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkSvcExports; e->Name; ++e) if (!strcmp(e->Name, name)) return (PVOID)e->Address;
    printf("FAIL: %s not exported\n", name);
    exit(1);
}

static void numbers(void)
{
    NTSTATUS (*ids)(GUID *, ULONG, ULONG *) = (NTSTATUS (*)(GUID *, ULONG, ULONG *))find("IoWMIAllocateInstanceIds");
    GUID *a = pagedAllocate(sizeof(GUID)), *b = pagedAllocate(sizeof(GUID));
    ULONG *first = pagedAllocate(sizeof(ULONG));
    a->Data1 = 1;
    b->Data1 = 2;
    CHECK(ids(a, 3, first) == STATUS_SUCCESS && *first == 0);
    CHECK(ids(b, 1, first) == STATUS_SUCCESS && *first == 0);
    CHECK(ids(a, 1, first) == STATUS_SUCCESS && *first == 3);
    CHECK(nonpagedOut == 2);           /* one record a GUID, and no block more */
}

static GUID *class;
static int entered, released, calls, order[8], orders;
static PVOID second;
static NTSTATUS NTAPI slow(PVOID structure, PVOID context)
{
    (void)structure; (void)context;
    __atomic_store_n(&entered, 1, __ATOMIC_SEQ_CST);
    while (!__atomic_load_n(&released, __ATOMIC_SEQ_CST)) usleep(1000);
    usleep(20000);
    __atomic_store_n(&calls, calls + 1, __ATOMIC_SEQ_CST);
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI ordered(PVOID structure, PVOID context)
{
    (void)structure;
    order[orders++] = (int)(ULONG_PTR)context;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI dropsNext(PVOID structure, PVOID context)
{
    ordered(structure, context);
    CHECK(WkNotifyRemove(second) == STATUS_SUCCESS);
    return STATUS_SUCCESS;
}
static void *teller(void *unused)
{
    UNICODE_STRING *link = pagedAllocate(sizeof(*link));
    WkNotifyInterface(NULL, class, link, TRUE, WkNotifySequence());
    return unused;
}
static void *releaser(void *unused)
{
    while (!__atomic_load_n(&waits, __ATOMIC_SEQ_CST)) usleep(1000);
    __atomic_store_n(&released, 1, __ATOMIC_SEQ_CST);
    return unused;
}

static void notification(void)
{
    UNICODE_STRING *link = pagedAllocate(sizeof(*link));
    pthread_t t, r;
    PVOID a, b, c;
    long before = nonpagedOut;
    class = pagedAllocate(sizeof(GUID));
    class->Data1 = 7;
    /* Unregistering waits for the routine another thread is in. */
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, slow, NULL, &a) == STATUS_SUCCESS && driverRefs == 1);
    pthread_create(&t, NULL, teller, NULL);
    while (!__atomic_load_n(&entered, __ATOMIC_SEQ_CST)) usleep(1000);
    pthread_create(&r, NULL, releaser, NULL);
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && __atomic_load_n(&calls, __ATOMIC_SEQ_CST) == 1 && waits == 1);
    pthread_join(t, NULL);
    pthread_join(r, NULL);
    CHECK(nonpagedOut == before && driverRefs == 0 && WkNotifyRemove(a) == STATUS_INVALID_PARAMETER);
    /* In the order of registration; one dropped by an earlier routine of the
     * same walk is not called; a later registration is not for the event. */
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, dropsNext, (PVOID)1, &a) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)2, &second) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)3, &b) == STATUS_SUCCESS);
    {
        ULONG when = WkNotifySequence();
        CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)4, &c) == STATUS_SUCCESS);
        WkNotifyInterface(NULL, class, link, TRUE, when);
    }
    CHECK(orders == 2 && order[0] == 1 && order[1] == 3);
    WkNotifyInterface(c, class, link, TRUE, 0);
    CHECK(orders == 3 && order[2] == 4);
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && WkNotifyRemove(b) == STATUS_SUCCESS && WkNotifyRemove(c) == STATUS_SUCCESS);
    CHECK(nonpagedOut == before && driverRefs == 0);
}

int main(void)
{
    paged = mmap(NULL, ARENA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    alarm(60);
    numbers();
    notification();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the shared services over a spin lock that paged memory cannot be touched under: "
           "instance numbers, notification across threads.\n", checks);
    return 0;
}
