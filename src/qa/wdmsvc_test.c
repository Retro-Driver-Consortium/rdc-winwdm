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
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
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
static UNICODE_STRING *linkOf(int n)
{
    UNICODE_STRING *link = pagedAllocate(sizeof(*link));
    link->Buffer = pagedAllocate(8);
    link->Buffer[0] = 'L';
    link->Buffer[1] = (WCHAR)('0' + n);
    link->Length = 4;
    link->MaximumLength = 8;
    return link;
}
static pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;
static int entered, order[16], orders;
static char told[64];
static PVOID second;
static NTSTATUS NTAPI wantsMutex(PVOID structure, PVOID context)
{
    (void)structure; (void)context;
    __atomic_store_n(&entered, 1, __ATOMIC_SEQ_CST);
    pthread_mutex_lock(&held);
    pthread_mutex_unlock(&held);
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
typedef struct { USHORT Version, Size; GUID Event, Class; PUNICODE_STRING Link; } CHANGE;
static NTSTATUS NTAPI writes(PVOID structure, PVOID context)
{
    CHANGE *c = structure;
    size_t n = strlen(told);
    (void)context;
    told[n] = c->Event.Data1 == 0xcb3a4004 ? '+' : '-';
    told[n + 1] = (char)c->Link->Buffer[1];
    told[n + 2] = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI writesAndChanges(PVOID structure, PVOID context)
{
    writes(structure, context);
    /* While an existing one is told, its end comes: told after, in order. */
    if (strlen(told) == 2) {
        WkNoticePost(NULL, TRUE, class, linkOf(1), FALSE);
        WkNoticeTell();
    }
    return STATUS_SUCCESS;
}
static void *teller(void *unused) { WkNoticeTell(); return unused; }

static void notification(void)
{
    static int owner1, owner2;
    pthread_t t;
    PVOID a, b, c;
    long before = nonpagedOut;
    class = pagedAllocate(sizeof(GUID));
    class->Data1 = 7;
    /* Unregistered by one who holds what the running routine waits for: no
     * wait, and the registration goes when the routine returns. */
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, wantsMutex, NULL, FALSE, &a) == STATUS_SUCCESS && driverRefs == 1);
    CHECK(WkNoticePost(&owner1, TRUE, class, linkOf(1), TRUE));
    pthread_mutex_lock(&held);
    pthread_create(&t, NULL, teller, NULL);
    while (!__atomic_load_n(&entered, __ATOMIC_SEQ_CST)) usleep(1000);
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && driverRefs == 1 && WkNotifyRemove(a) == STATUS_INVALID_PARAMETER);
    pthread_mutex_unlock(&held);
    pthread_join(t, NULL);
    CHECK(nonpagedOut == before && driverRefs == 0);
    /* In the order of registration; one dropped by an earlier routine of the
     * same walk is not called; a later registration is not for the event. */
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, dropsNext, (PVOID)1, FALSE, &a) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)2, FALSE, &second) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)3, FALSE, &b) == STATUS_SUCCESS);
    CHECK(WkNoticePost(&owner1, TRUE, class, linkOf(1), TRUE));
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)4, FALSE, &c) == STATUS_SUCCESS);
    WkNoticeTell();
    CHECK(orders == 2 && order[0] == 1 && order[1] == 3);
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && WkNotifyRemove(b) == STATUS_SUCCESS && WkNotifyRemove(c) == STATUS_SUCCESS);
    /* Held until the owner starts, in order behind what is not; a removal
     * takes a held arrival away; a dropped owner's go. */
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writes, NULL, FALSE, &a) == STATUS_SUCCESS);
    CHECK(!WkNoticePost(&owner1, FALSE, class, linkOf(1), TRUE) && !WkNoticePost(&owner1, FALSE, class, linkOf(2), TRUE));
    CHECK(!WkNoticePost(&owner2, FALSE, class, linkOf(3), TRUE) && WkNoticePost(NULL, TRUE, class, linkOf(4), TRUE));
    CHECK(WkNoticeHeld(linkOf(2)) && !WkNoticeHeld(linkOf(4)));
    CHECK(!WkNoticePost(&owner1, FALSE, class, linkOf(2), FALSE) && !WkNoticeHeld(linkOf(2)));
    WkNoticeTell();
    CHECK(!strcmp(told, "+4"));
    CHECK(WkNoticeStarted(&owner1) && !WkNoticeStarted(&owner1) && WkNoticePost(&owner1, TRUE, class, linkOf(1), FALSE));
    WkNoticeTell();
    CHECK(!strcmp(told, "+4+1-1"));
    WkNoticeDrop(&owner2);
    CHECK(!WkNoticeStarted(&owner2) && WkNotifyRemove(a) == STATUS_SUCCESS && nonpagedOut == before);
    /* A registration told of existing ones gets what comes meanwhile after
     * them; one that failed, or was dropped meanwhile, gets nothing. */
    told[0] = 0;
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writesAndChanges, NULL, TRUE, &a) == STATUS_SUCCESS);
    WkNotifyExisting(a, class, linkOf(1));
    WkNotifyExisting(a, class, linkOf(2));
    WkNotifyPrimed(a);
    CHECK(!strcmp(told, "+1+2-1"));
    WkNoticePost(NULL, TRUE, class, linkOf(5), TRUE);
    WkNoticeTell();
    CHECK(!strcmp(told, "+1+2-1+5") && WkNotifyRemove(a) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writes, NULL, TRUE, &a) == STATUS_SUCCESS && WkNotifyRemove(a) == STATUS_SUCCESS);
    WkNotifyExisting(a, class, linkOf(1));
    WkNotifyPrimed(a);
    CHECK(!strcmp(told, "+1+2-1+5") && nonpagedOut == before && driverRefs == 0);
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
