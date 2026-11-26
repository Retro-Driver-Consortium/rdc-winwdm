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
/* Allocation number failAt from here fails, or every one with -1. */
static int failAt;
PVOID WkSvcAllocate(ULONG bytes)
{
    if (failAt < 0 || (failAt > 0 && !--failAt)) return NULL;
    ++nonpagedOut;
    return malloc(bytes);
}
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
    static UNICODE_STRING links[10];
    static WCHAR text[10][4];
    UNICODE_STRING *link = &links[n];
    link->Buffer = text[n];
    link->Buffer[0] = 'L';
    link->Buffer[1] = (WCHAR)('0' + n);
    link->Length = 4;
    link->MaximumLength = 8;
    return link;
}
/* A change as a backend makes it: the arrival's link is the caller's, which
 * may be paged. */
static BOOLEAN post(PVOID owner, BOOLEAN started, int n, BOOLEAN arrival)
{
    UNICODE_STRING *link = linkOf(n), *theirs = pagedAllocate(sizeof(*theirs));
    struct _WK_NOTICE *notice;
    if (!arrival) return WkNoticeRemoval(link);
    theirs->Buffer = pagedAllocate(8);
    memcpy(theirs->Buffer, link->Buffer, 4);
    theirs->Length = 4;
    theirs->MaximumLength = 8;
    notice = WkNoticePrepare(class, theirs);
    CHECK(notice != NULL);
    return notice && WkNoticeArrival(notice, owner, started);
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
        post(NULL, TRUE, 1, FALSE);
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
    CHECK(post(&owner1, TRUE, 1, TRUE));
    pthread_mutex_lock(&held);
    pthread_create(&t, NULL, teller, NULL);
    while (!__atomic_load_n(&entered, __ATOMIC_SEQ_CST)) usleep(1000);
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && driverRefs == 1 && WkNotifyRemove(a) == STATUS_INVALID_PARAMETER);
    pthread_mutex_unlock(&held);
    pthread_join(t, NULL);
    CHECK(nonpagedOut == before + 1 && driverRefs == 0);   /* the interface's removal */
    /* In the order of registration; one dropped by an earlier routine of the
     * same walk is not called; a later registration is not for the event. */
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, dropsNext, (PVOID)1, FALSE, &a) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)2, FALSE, &second) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)3, FALSE, &b) == STATUS_SUCCESS);
    CHECK(post(&owner1, TRUE, 1, TRUE));
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, ordered, (PVOID)4, FALSE, &c) == STATUS_SUCCESS);
    WkNoticeTell();
    CHECK(orders == 2 && order[0] == 1 && order[1] == 3);
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && WkNotifyRemove(b) == STATUS_SUCCESS && WkNotifyRemove(c) == STATUS_SUCCESS);
    /* Held until the owner starts, in order behind what is not; a removal
     * takes a held arrival away; a dropped owner's go. */
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writes, NULL, FALSE, &a) == STATUS_SUCCESS);
    CHECK(!post(&owner1, FALSE, 1, TRUE) && !post(&owner1, FALSE, 2, TRUE));
    CHECK(!post(&owner2, FALSE, 3, TRUE) && post(NULL, TRUE, 4, TRUE));
    CHECK(WkNoticeHeld(linkOf(2)) && !WkNoticeHeld(linkOf(4)));
    CHECK(!post(&owner1, FALSE, 2, FALSE) && !WkNoticeHeld(linkOf(2)));
    WkNoticeTell();
    CHECK(!strcmp(told, "+4"));
    CHECK(WkNoticeStarted(&owner1) && !WkNoticeStarted(&owner1) && post(&owner1, TRUE, 1, FALSE));
    WkNoticeTell();
    CHECK(!strcmp(told, "+4+1-1"));
    WkNoticeDrop(&owner2);
    CHECK(!WkNoticeStarted(&owner2) && WkNotifyRemove(a) == STATUS_SUCCESS && nonpagedOut == before + 1);
    CHECK(!post(&owner2, TRUE, 3, FALSE));      /* its arrival was never told, nor is its end */
    CHECK(post(NULL, TRUE, 4, FALSE) && !post(NULL, TRUE, 4, FALSE));
    WkNoticeTell();
    CHECK(nonpagedOut == before);
    post(NULL, TRUE, 1, TRUE);                  /* two that exist, told to nobody yet */
    post(NULL, TRUE, 2, TRUE);
    WkNoticeTell();
    /* A registration told of existing ones gets what comes meanwhile after
     * them; one that failed, or was dropped meanwhile, gets nothing. */
    told[0] = 0;
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writesAndChanges, NULL, TRUE, &a) == STATUS_SUCCESS);
    WkNotifyExisting(a, class, linkOf(1));
    WkNotifyExisting(a, class, linkOf(2));
    WkNotifyPrimed(a);
    CHECK(!strcmp(told, "+1+2-1"));
    post(NULL, TRUE, 5, TRUE);
    WkNoticeTell();
    CHECK(!strcmp(told, "+1+2-1+5") && WkNotifyRemove(a) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writes, NULL, TRUE, &a) == STATUS_SUCCESS && WkNotifyRemove(a) == STATUS_SUCCESS);
    WkNotifyExisting(a, class, linkOf(1));
    WkNotifyPrimed(a);
    CHECK(!strcmp(told, "+1+2-1+5") && driverRefs == 0);
    post(NULL, TRUE, 2, FALSE);
    post(NULL, TRUE, 5, FALSE);
    WkNoticeTell();
    CHECK(nonpagedOut == before);
}

static int nth;
static NTSTATUS NTAPI failsMeanwhile(PVOID structure, PVOID context)
{
    writes(structure, context);
    if (nth++) return STATUS_SUCCESS;
    /* Its own priming: the other change of now finds no memory to be kept. */
    post(NULL, TRUE, 2, FALSE);
    failAt = -1;
    CHECK(!WkNoticeTell() && !WkNoticeTell());
    failAt = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI writesToo(PVOID structure, PVOID context)
{
    writes(structure, context);
    strcat(told, "'");
    return STATUS_SUCCESS;
}

/* Each allocation made to fail: what is refused is whole, and nothing that
 * was accepted is lost. */
static void noMemory(void)
{
    static int owner;
    PVOID a, b;
    long before = nonpagedOut;
    for (failAt = 1; failAt <= 2; ) {
        int wanted = failAt;
        CHECK(WkNoticePrepare(class, linkOf(1)) == NULL && nonpagedOut == before);
        failAt = wanted + 1;
    }
    failAt = 0;
    WkNoticeDiscard(WkNoticePrepare(class, linkOf(1)));
    WkNoticeDiscard(NULL);
    CHECK(nonpagedOut == before);
    failAt = 1;
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writes, NULL, FALSE, &a) == STATUS_INSUFFICIENT_RESOURCES && !a);
    failAt = 0;
    /* From the enabling on nothing allocates: held, asked about, told, its
     * end and its telling, with every allocation failing. */
    told[0] = 0;
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writes, NULL, FALSE, &a) == STATUS_SUCCESS);
    post(&owner, FALSE, 1, TRUE);
    failAt = -1;
    CHECK(WkNoticeHeld(linkOf(1)));
    CHECK(WkNoticeTell() && !told[0]);
    CHECK(WkNoticeStarted(&owner) && !WkNoticeHeld(linkOf(1)) && post(&owner, TRUE, 1, FALSE) && WkNoticeTell());
    CHECK(!strcmp(told, "+1-1"));
    failAt = 0;
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && nonpagedOut == before);
    /* A change that cannot be kept for a registration that is being primed is
     * first in the list again, and those already told of it are not again. */
    told[0] = 0;
    post(NULL, TRUE, 1, TRUE);
    post(NULL, TRUE, 2, TRUE);
    WkNoticeTell();
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, writesToo, NULL, FALSE, &b) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_INTERFACE, class, NULL, NULL, NULL, failsMeanwhile, NULL, TRUE, &a) == STATUS_SUCCESS);
    WkNotifyExisting(a, class, linkOf(1));
    WkNotifyExisting(a, class, linkOf(2));
    WkNotifyPrimed(a);
    CHECK(!strcmp(told, "+1-2'+2"));
    CHECK(WkNoticeTell() && !strcmp(told, "+1-2'+2-2"));
    CHECK(WkNotifyRemove(a) == STATUS_SUCCESS && WkNotifyRemove(b) == STATUS_SUCCESS);
    post(NULL, TRUE, 1, FALSE);
    CHECK(WkNoticeTell() && nonpagedOut == before);
}

/* The WDM 1.20 names of wdmsvc.c (docs/testing/wdm-120-trivial-names.md):
 * each answers as the table of that note says, called through the table. */
static void wdm120(void)
{
    typedef NTSTATUS (*OPEN)(GUID *, ULONG, PVOID *);
    typedef NTSTATUS (*CALL3)(PVOID, PVOID, PVOID);
    typedef NTSTATUS (*CALL4)(PVOID, PVOID, PVOID, PVOID);
    typedef NTSTATUS (*CALL5)(PVOID, PVOID, PVOID, PVOID, PVOID);
    typedef NTSTATUS (*CALL6)(PVOID, PVOID, PVOID, PVOID, PVOID, PVOID);
    typedef NTSTATUS (*TRACE)(ULONGLONG, ULONG, PVOID, USHORT, ...);
    typedef NTSTATUS (*TRACE_VA)(ULONGLONG, ULONG, PVOID, USHORT, PVOID);
    typedef PVOID (*ALLOC)(ULONG, ULONG, ULONG, ULONG);
    typedef NTSTATUS (*LOG)(PVOID, PVOID *, ULONG);
    static const char *const blocks3[] = { "IoWMIQueryAllData", "IoWMISetNotificationCallback", "IoWMIHandleToInstanceName",
                                           "IoWMIDeviceObjectToInstanceName", NULL };
    GUID guid = { 1, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };
    PVOID object = (PVOID)&guid, p, q, logged = NULL;
    ULONG flags = 7;
    int i;
    CHECK(((OPEN)find("IoWMIOpenBlock"))(&guid, 1, &object) == (NTSTATUS)0xc0000295 && object == NULL);
    CHECK(((OPEN)find("IoWMIOpenBlock"))(&guid, 1, NULL) == (NTSTATUS)0xc0000295);
    for (i = 0; blocks3[i]; ++i) CHECK(((CALL3)find(blocks3[i]))(NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL4)find("IoWMIQueryAllDataMultiple"))(NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL4)find("IoWMIQuerySingleInstance"))(NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL5)find("IoWMIQuerySingleInstanceMultiple"))(NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL5)find("IoWMISetSingleInstance"))(NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL6)find("IoWMISetSingleItem"))(NULL, NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL6)find("IoWMIExecuteMethod"))(NULL, NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((TRACE)find("WmiTraceMessage"))(1, 2, NULL, 3, 4, 5) == STATUS_INVALID_HANDLE);
    CHECK(((TRACE_VA)find("WmiTraceMessageVa"))(1, 2, NULL, 3, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL5)find("WmiQueryTraceInformation"))(NULL, NULL, NULL, NULL, NULL) == STATUS_NOT_SUPPORTED);
    CHECK(!((BOOLEAN (*)(ULONG))find("ExVerifySuite"))(4) && !((BOOLEAN (*)(ULONG))find("ExIsProcessorFeaturePresent"))(3));
    CHECK(!((BOOLEAN (*)(VOID))find("KeAreApcsDisabled"))());
    CHECK(((ULONG (*)(PVOID))find("MmIsDriverVerifying"))(NULL) == 0);
    CHECK(((NTSTATUS (*)(PULONG))find("MmIsVerifierEnabled"))(&flags) == STATUS_NOT_SUPPORTED && flags == 0);
    CHECK(((NTSTATUS (*)(PVOID, ULONG))find("MmAddVerifierThunks"))(NULL, 0) == STATUS_NOT_SUPPORTED);
    CHECK(((NTSTATUS (*)(PVOID, ULONG))find("MmProtectMdlSystemAddress"))(NULL, 2) == STATUS_NOT_SUPPORTED);
    CHECK(((ULONG (*)(VOID))find("KeGetRecommendedSharedDataAlignment"))() == 64);
    ((VOID (*)(PVOID, ULONG))find("RtlPrefetchMemoryNonTemporal"))(&guid, sizeof(guid));
    ((VOID (*)(PVOID, ULONG))find("ObReferenceSecurityDescriptor"))(&guid, 1);
    ((VOID (*)(PVOID, ULONG))find("ObDereferenceSecurityDescriptor"))(&guid, 1);
    CHECK(((LOG)find("ObLogSecurityDescriptor"))(&guid, &logged, 1) == STATUS_SUCCESS && logged == &guid);
    CHECK(((LOG)find("ObLogSecurityDescriptor"))(&guid, NULL, 1) == STATUS_INVALID_PARAMETER);
    /* The pool: paged for the odd types, the other for the even; both freed by WkSvcFree. */
    nonpagedOut = 0;
    p = ((ALLOC)find("ExAllocatePoolWithTagPriority"))(0, 24, 0x74736574, 16);
    q = ((ALLOC)find("ExAllocatePoolWithTagPriority"))(1, 24, 0x74736574, 16);
    CHECK(p && q && nonpagedOut == 1 && (unsigned char *)q >= paged && (unsigned char *)q < paged + ARENA);
    WkSvcFree(p);
    WkSvcFree(q);
    CHECK(nonpagedOut == 0);
    failAt = -1;
    CHECK(((ALLOC)find("ExAllocatePoolWithTagPriority"))(0, 24, 0, 0) == NULL);
    failAt = 0;
}

int main(void)
{
    paged = mmap(NULL, ARENA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    alarm(60);
    numbers();
    notification();
    noMemory();
    wdm120();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the shared services over a spin lock that paged memory cannot be touched under: "
           "instance numbers, notification across threads, allocations that fail.\n", checks);
    return 0;
}
