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

VOID NTAPI KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d)
{
    fprintf(stderr, "Unexpected bug check %#lx (%#lx, %#lx, %#lx, %#lx)\n",
            (unsigned long)code, (unsigned long)a, (unsigned long)b,
            (unsigned long)c, (unsigned long)d);
    abort();
}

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
static int refuseRegistration;
BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver)
{
    (void)driver;
    if (refuseRegistration) return FALSE;
    ++driverRefs;
    return TRUE;
}
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver) { (void)driver; --driverRefs; }

BOOLEAN WhApproximate600;
unsigned WhSystemLevel;
static unsigned callEnters, callLeaves, callHolds, callbackCalls;
static int refuseCall;
static PVOID removeOnEnter;
static char callDriver;
static __thread char threadIdentity;

PKTHREAD KeGetCurrentThread(VOID) { return (PKTHREAD)&threadIdentity; }
VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    (void)type;
    event->Header.SignalState = state;
}
LONG KeSetEvent(PKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    LONG previous = event->Header.SignalState;
    (void)increment; (void)wait;
    event->Header.SignalState = 1;
    return previous;
}
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    (void)object; (void)reason; (void)mode; (void)alertable; (void)timeout;
    CHECK(0);   /* These scenarios have no cross-thread drain. */
    return STATUS_NOT_IMPLEMENTED;
}

PVOID WkSvcCallEnter(PDRIVER_OBJECT driver)
{
    CHECK(!holding && driver == (PDRIVER_OBJECT)&callDriver);
    ++callEnters;
    if (refuseCall) return NULL;
    ++callHolds;
    if (removeOnEnter) CHECK(WkNotifyRemoveEx(removeOnEnter) == STATUS_SUCCESS);
    return &callDriver;
}

VOID WkSvcCallLeave(PVOID token)
{
    CHECK(!holding && token == &callDriver && callHolds == 1);
    --callHolds;
    ++callLeaves;
}

static PVOID find(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkSvcExports; e->Name; ++e) if (!strcmp(e->Name, name)) return (PVOID)e->Address;
    printf("FAIL: %s not exported\n", name);
    exit(1);
}

static int cpuMode, hintCount;
static PVOID hinted[8];
int WkCpuServiceRead(unsigned int leaf, unsigned int words[4])
{
    memset(words, 0, 4 * sizeof(*words));
    if (!cpuMode)
        return 0;
    if (leaf == 0) {
        words[0] = 2;
        words[1] = 0x756e6547;
        words[2] = 0x6c65746e;
        words[3] = 0x49656e69;
    } else if (leaf == 1) {
        words[3] = cpuMode == 1 ? 0 : cpuMode == 3 ? 0x02000000 : 0x03000000;
    } else if (leaf == 2) {
        words[0] = 0x0000f101;
        words[1] = 0x80000022;
        if (cpuMode != 4) words[2] = 0x22;
    }
    return 1;
}

void WkCpuServiceHint(PVOID address)
{
    if (hintCount < 8) hinted[hintCount] = address;
    ++hintCount;
}

static void cpuServices(void)
{
    ULONG (*alignment)(void) = find("KeGetRecommendedSharedDataAlignment");
    VOID (FASTCALL *hint)(PVOID, ULONG) = find("RtlPrefetchMemoryNonTemporal");
    unsigned char bytes[300];
    CHECK(alignment() == 64);
    hint(bytes, sizeof(bytes));
    cpuMode = 1;
    CHECK(alignment() == 128);
    hint(bytes, sizeof(bytes));
    cpuMode = 3;
    hint(bytes, sizeof(bytes));
    CHECK(!hintCount);
    cpuMode = 4;
    CHECK(alignment() == 64);
    cpuMode = 2;
    hint(bytes, 0);
    CHECK(hintCount == 1 && hinted[0] == bytes);
    hintCount = 0;
    hint(bytes, sizeof(bytes));
    CHECK(hintCount == 3 && hinted[0] == bytes && hinted[1] == bytes + 128 &&
          hinted[2] == bytes + 256);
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
    typedef NTSTATUS (NTAPI *OPEN)(GUID *, ULONG, PVOID *);
    typedef NTSTATUS (NTAPI *CALL3)(PVOID, PVOID, PVOID);
    typedef NTSTATUS (*CALL4)(PVOID, PVOID, PVOID, PVOID);
    typedef NTSTATUS (*CALL5)(PVOID, PVOID, PVOID, PVOID, PVOID);
    typedef NTSTATUS (*CALL6)(PVOID, PVOID, PVOID, PVOID, PVOID, PVOID);
    typedef NTSTATUS (*TRACE)(ULONGLONG, ULONG, PVOID, USHORT, ...);
    typedef NTSTATUS (*TRACE_VA)(ULONGLONG, ULONG, PVOID, USHORT, PVOID);
    typedef PVOID (*ALLOC)(ULONG, ULONG, ULONG, ULONG);
    static const char *const blocks3[] = { "IoWMIQueryAllData", "IoWMISetNotificationCallback", "IoWMIHandleToInstanceName",
                                           "IoWMIDeviceObjectToInstanceName", NULL };
    GUID guid = { 1, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };
    PVOID object = (PVOID)&guid, p, q;
    DRIVER_OBJECT driver = {0};
    ULONG flags = 7, size = 1;
    UCHAR buffer = 0xab;
    int i;
    CHECK(((OPEN)find("IoWMIOpenBlock"))(&guid, 1, &object) == (NTSTATUS)0xc0000295 && object == NULL);
    CHECK(((OPEN)find("IoWMIOpenBlock"))(&guid, 1, NULL) == (NTSTATUS)0xc0000295);
    for (i = 0; blocks3[i]; ++i) CHECK(((CALL3)find(blocks3[i]))(NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL4)find("IoWMIQueryAllDataMultiple"))(NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL4)find("IoWMIQuerySingleInstance"))(NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL5)find("IoWMIQuerySingleInstanceMultiple"))(NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL5)find("IoWMISetSingleInstance"))(NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL6)find("IoWMISetSingleItem"))(NULL, NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL3)find("IoWMIQueryAllData"))(&guid, &size, &buffer) == STATUS_INVALID_HANDLE);
    CHECK(size == 1 && buffer == 0xab);
    CHECK(((CALL6)find("IoWMIExecuteMethod"))(&guid, NULL, NULL, NULL, &size, &buffer) == STATUS_INVALID_HANDLE);
    CHECK(size == 1 && buffer == 0xab);
    CHECK(((TRACE)find("WmiTraceMessage"))(1, 2, NULL, 3, 4, 5) == STATUS_INVALID_HANDLE);
    CHECK(((TRACE_VA)find("WmiTraceMessageVa"))(1, 2, NULL, 3, NULL) == STATUS_INVALID_HANDLE);
    CHECK(((CALL5)find("WmiQueryTraceInformation"))(NULL, NULL, NULL, NULL, NULL) == STATUS_NOT_SUPPORTED);
    CHECK(!((BOOLEAN (*)(ULONG))find("ExVerifySuite"))(4));
    CHECK(((ULONG (*)(PVOID))find("MmIsDriverVerifying"))(NULL) == 0);
    CHECK(((ULONG (*)(PDRIVER_OBJECT))find("MmIsDriverVerifying"))(&driver) == 0);
    CHECK(((NTSTATUS (*)(PULONG))find("MmIsVerifierEnabled"))(&flags) == STATUS_NOT_SUPPORTED && flags == 0);
    CHECK(((NTSTATUS (*)(PVOID, ULONG))find("MmAddVerifierThunks"))(NULL, 0) == STATUS_NOT_SUPPORTED);
    CHECK(((NTSTATUS (*)(PVOID, ULONG))find("MmProtectMdlSystemAddress"))(NULL, 2) == STATUS_NOT_SUPPORTED);
    CHECK(((ULONG (*)(VOID))find("KeGetRecommendedSharedDataAlignment"))() == 64);
    ((VOID (*)(PVOID, ULONG))find("RtlPrefetchMemoryNonTemporal"))(&guid, sizeof(guid));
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

static NTSTATUS NTAPI checkCallHold(PVOID structure, PVOID context)
{
    PVOID *self = context;
    (void)structure;
    ++callbackCalls;
    CHECK(!holding && callHolds == 1 && callEnters == callLeaves + 1);
    if (self) {
        CHECK(WkNotifyRemoveEx(*self) == STATUS_SUCCESS);
        CHECK(WkNotifyRemoveEx(*self) == STATUS_INVALID_PARAMETER);
        CHECK(callHolds == 1 && driverRefs == 1);
    }
    return STATUS_SUCCESS;
}

static void rundownCalls(void)
{
    static char target;
    PDRIVER_OBJECT driver = (PDRIVER_OBJECT)&callDriver;
    PVOID reg;
    long before = nonpagedOut;
    CHECK(!callEnters && !callLeaves && !driverRefs);
    WhApproximate600 = TRUE;
    WhSystemLevel = WH_LEVEL_600;

    CHECK(WkNotifyAdd(WK_NOTIFY_TARGET, NULL, &target, NULL, driver,
        checkCallHold, NULL, FALSE, &reg) == STATUS_SUCCESS);
    CHECK(WkNotifyTarget(&target, WK_TARGET_COMPLETE) == STATUS_SUCCESS);
    CHECK(callEnters == 1 && callLeaves == 1 && callbackCalls == 1 && !callHolds);
    CHECK(WkNotifyRemoveEx(reg) == STATUS_SUCCESS && nonpagedOut == before && !driverRefs);

    CHECK(WkNotifyAdd(WK_NOTIFY_TARGET, NULL, &target, NULL, driver,
        checkCallHold, &reg, FALSE, &reg) == STATUS_SUCCESS);
    CHECK(WkNotifyTarget(&target, WK_TARGET_COMPLETE) == STATUS_SUCCESS);
    CHECK(callEnters == 2 && callLeaves == 2 && callbackCalls == 2 && !callHolds);
    CHECK(nonpagedOut == before && !driverRefs);

    refuseCall = 1;
    CHECK(WkNotifyAdd(WK_NOTIFY_TARGET, NULL, &target, NULL, driver,
        checkCallHold, NULL, FALSE, &reg) == STATUS_SUCCESS);
    CHECK(WkNotifyTarget(&target, WK_TARGET_COMPLETE) == STATUS_SUCCESS);
    CHECK(callEnters == 3 && callLeaves == 2 && callbackCalls == 2 && !callHolds);
    CHECK(WkNotifyRemoveEx(reg) == STATUS_SUCCESS && nonpagedOut == before && !driverRefs);

    /* Removal can win admission while the service lock is dropped. */
    refuseCall = 0;
    CHECK(WkNotifyAdd(WK_NOTIFY_TARGET, NULL, &target, NULL, driver,
        checkCallHold, NULL, FALSE, &reg) == STATUS_SUCCESS);
    removeOnEnter = reg;
    CHECK(WkNotifyTarget(&target, WK_TARGET_COMPLETE) == STATUS_SUCCESS);
    removeOnEnter = NULL;
    CHECK(callEnters == 4 && callLeaves == 3 && callbackCalls == 2 && !callHolds);
    CHECK(nonpagedOut == before && !driverRefs);
}

/* Hardware profile changes (record 0185, section 4). */
typedef struct { char Name; NTSTATUS Answer; int Action; PVOID Entry; } PROFILE;
static char profileLog[128];
static unsigned profileRefusals;
static PVOID profileLate;
static PROFILE profileFourth = { 'd', 0, 0, NULL };
static NTSTATUS NTAPI profileCall(PVOID structure, PVOID context)
{
    struct { USHORT Version, Size; GUID Event; } *change = structure;
    PROFILE *p = context;
    size_t used = strlen(profileLog);
    char event = "?QXC"[change->Event.Data1 & 3];
    CHECK(!holding && change->Version == 1 && change->Size == 20);
    profileLog[used] = p->Name;
    profileLog[used + 1] = event;
    profileLog[used + 2] = 0;
    if (p->Action == 1 && event == 'Q') CHECK(WkNotifyRemove(p->Entry) == STATUS_SUCCESS);
    if (p->Action == 2 && event == 'Q') {
        p->Action = 0;
        CHECK(WkNotifyAdd(WK_NOTIFY_PROFILE, NULL, NULL, NULL, NULL, profileCall, &profileFourth, FALSE,
            &profileLate) == STATUS_SUCCESS);
    }
    return p->Answer;
}
static VOID profileRefused(PDRIVER_OBJECT driver, NTSTATUS status)
{
    CHECK(!holding && driver == (PDRIVER_OBJECT)&callDriver && status == STATUS_UNSUCCESSFUL && driverRefs > 0);
    ++profileRefusals;
}
static int profileIs(const char *text)
{
    int same = !strcmp(profileLog, text);
    if (!same) printf("told %s, expected %s\n", profileLog, text);
    profileLog[0] = 0;
    return same;
}
static void profiles(void)
{
    PROFILE a = { 'a', 0, 0, NULL }, b = { 'b', STATUS_UNSUCCESSFUL, 0, NULL }, c = { 'c', 0, 0, NULL };
    PDRIVER_OBJECT driver = (PDRIVER_OBJECT)&callDriver;
    long before = nonpagedOut, refs = driverRefs;
    CHECK(WkNotifyAdd(WK_NOTIFY_PROFILE, NULL, NULL, NULL, driver, profileCall, &a, FALSE, &a.Entry) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_PROFILE, NULL, NULL, NULL, driver, profileCall, &b, FALSE, &b.Entry) == STATUS_SUCCESS);
    CHECK(WkNotifyAdd(WK_NOTIFY_PROFILE, NULL, NULL, NULL, driver, profileCall, &c, FALSE, &c.Entry) == STATUS_SUCCESS);
    WkNotifyProfile(WK_PROFILE_CANCELLED, profileRefused);
    WkNotifyProfile(WK_PROFILE_LOST, profileRefused);
    CHECK(profileIs(""));
    /* In the order registered; a refusal is told on and stops nothing. */
    WkNotifyProfile(WK_PROFILE_QUERY, profileRefused);
    CHECK(profileIs("aQbQcQ") && profileRefusals == 1);
    WkNotifyProfile(WK_PROFILE_CHANGED, profileRefused);
    CHECK(profileIs("aCbCcC") && profileRefusals == 1);
    WkNotifyProfile(WK_PROFILE_CANCELLED, profileRefused);
    CHECK(profileIs(""));
    /* One that registers in the walk is not in the query, so is not told
     * of its cancellation; it is told of the change that follows. */
    a.Action = 2;
    WkNotifyProfile(WK_PROFILE_QUERY, profileRefused);
    CHECK(profileIs("aQbQcQ"));
    WkNotifyProfile(WK_PROFILE_LOST, profileRefused);
    CHECK(profileIs("aXbXcX"));
    WkNotifyProfile(WK_PROFILE_QUERY, profileRefused);
    CHECK(profileIs("aQbQcQdQ"));
    WkNotifyProfile(WK_PROFILE_QUERY, profileRefused);
    CHECK(profileIs("aXbXcXdXaQbQcQdQ"));
    WkNotifyProfile(WK_PROFILE_CANCELLED, profileRefused);
    WkNotifyProfile(WK_PROFILE_CANCELLED, profileRefused);
    CHECK(profileIs("aXbXcXdX"));
    /* One that unregisters itself, and refuses, is named to refused with
     * its driver still held, and is gone after. */
    b.Action = 1;
    profileRefusals = 0;
    WkNotifyProfile(WK_PROFILE_QUERY, profileRefused);
    CHECK(profileIs("aQbQcQdQ") && profileRefusals == 1);
    WkNotifyProfile(WK_PROFILE_CHANGED, profileRefused);
    CHECK(profileIs("aCcCdC"));
    CHECK(WkNotifyRemove(a.Entry) == STATUS_SUCCESS && WkNotifyRemove(c.Entry) == STATUS_SUCCESS &&
          WkNotifyRemove(profileLate) == STATUS_SUCCESS);
    CHECK(nonpagedOut == before && driverRefs == refs);
}

static void refusedRegistration(void)
{
    int option;
    for (option = 0; option < 2; ++option) {
        static char target;
        PVOID reg = &target;
        long before = nonpagedOut;
        unsigned calls = callbackCalls;
        WhApproximate600 = (BOOLEAN)option;
        refuseRegistration = 1;
        CHECK(WkNotifyAdd(WK_NOTIFY_TARGET, NULL, &target, NULL, (PDRIVER_OBJECT)&callDriver,
            checkCallHold, NULL, FALSE, &reg) == STATUS_DELETE_PENDING);
        CHECK(!reg && nonpagedOut == before && !driverRefs);
        CHECK(WkNotifyTarget(&target, WK_TARGET_COMPLETE) == STATUS_SUCCESS && callbackCalls == calls);
        refuseRegistration = 0;
    }
    WhApproximate600 = FALSE;
}

int main(void)
{
    paged = mmap(NULL, ARENA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    alarm(60);
    numbers();
    notification();
    noMemory();
    rundownCalls();
    refusedRegistration();
    profiles();
    wdm120();
    cpuServices();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the shared services over a spin lock that paged memory cannot be touched under: "
           "instance numbers, notification across threads, allocations that fail.\n", checks);
    return 0;
}
