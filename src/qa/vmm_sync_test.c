/* Host test of src/kernel/vxd_sync.c (design record 0025, sections 3.1 to
 * 3.3), linked with the real scheduler and objects: the HAL's IRQL forms,
 * the two interlocked routines, events by handle, and executive resources
 * held and waited for by WINWDM threads on host stacks (ucontext), by a DPC
 * and by a caller outside the threads.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "vxd_host.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000;
static int autoClock, masked;
static long blocksOut;

/* With autoClock each reading of the clock moves it on 1 ms, so that a wait
 * with a bound ends for a caller that drives passes itself. */
ULONG WkPlatMilliseconds(VOID) { return autoClock ? clockMs++ : clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID) { }
VOID WkPlatArmTimer(ULONG ms) { (void)ms; }
ULONG WkPlatDisable(VOID) { ULONG t = (ULONG)masked; masked = 1; return t; }
VOID WkPlatRestore(ULONG t) { masked = (int)t; }
static int debugLines;
VOID WkPlatDebug(PCSTR text) { (void)text; ++debugLines; }
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; }

typedef struct { ucontext_t uc; void *stack; } CONTEXT_;
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID))
{
    CONTEXT_ *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (bytes) {
        c->stack = malloc(bytes + 65536);
        getcontext(&c->uc);
        c->uc.uc_stack.ss_sp = c->stack;
        c->uc.uc_stack.ss_size = bytes + 65536;
        c->uc.uc_link = NULL;
        makecontext(&c->uc, entry, 0);
    }
    return c;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

/* Pool, with a refusal planted from the given allocation on. */
static long failFrom = -1, allocations;
PVOID WkPoolAllocate(SIZE_T n)
{
    if (failFrom >= 0 && allocations++ >= failFrom) return NULL;
    ++blocksOut;
    return calloc(1, n);
}
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } }

/* ------------------------------------------------------------- exports */

static PVOID findIn(const WK_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) if (!strcmp(table->Name, name)) return table->Address;
    return NULL;
}
static PVOID find(const char *name)
{
    PVOID p = findIn(WkSyncExports, name);
    if (!p) p = findIn(WkSchedExports, name);
    if (!p) p = findIn(WkObjectExports, name);
    if (!p) { printf("FAIL: export %s missing\n", name); exit(1); }
    return p;
}

typedef VOID (*RAISE)(KIRQL, PKIRQL);
typedef VOID (*LOWER)(KIRQL);
typedef ULONG (*ADD_ULONG)(PULONG, ULONG, PKSPIN_LOCK);
typedef PSINGLE_LIST_ENTRY (*FLUSH)(PSLIST_HEADER);
typedef NTSTATUS (*CREATE_EVENT)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, EVENT_TYPE, BOOLEAN);
typedef NTSTATUS (*OPEN_EVENT)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
typedef NTSTATUS (*SET_EVENT)(HANDLE, PLONG);
typedef NTSTATUS (*CLOSE)(HANDLE);
typedef NTSTATUS (*ZWAIT)(HANDLE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (*REF_HANDLE)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, PVOID);
typedef LONG_PTR (*OBF)(PVOID);
typedef NTSTATUS (*MAKE_DIR)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
typedef LONG (*READ_EVENT)(PRKEVENT);
typedef NTSTATUS (*RES_INIT)(PERESOURCE);
typedef BOOLEAN (*RES_ACQUIRE)(PERESOURCE, BOOLEAN);
typedef BOOLEAN (*RES_TRY)(PERESOURCE);
typedef VOID (*RES_RELEASE)(PERESOURCE);
typedef BOOLEAN (*RES_IS_EXCLUSIVE)(PERESOURCE);
typedef ULONG (*RES_COUNT)(PERESOURCE);
typedef NTSTATUS (*DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);

#define CALL(type, name) ((type)find(name))

static void name(UNICODE_STRING *s, const char *text, WCHAR *buffer)
{
    size_t i;
    for (i = 0; text[i]; ++i) buffer[i] = (WCHAR)text[i];
    buffer[i] = 0;
    s->Buffer = buffer;
    s->Length = (USHORT)(i * 2);
    s->MaximumLength = (USHORT)(i * 2 + 2);
}

static void attributesOf(OBJECT_ATTRIBUTES *a, UNICODE_STRING *n, ULONG flags, HANDLE root)
{
    memset(a, 0, sizeof(*a));
    a->Length = sizeof(*a);
    a->ObjectName = n;
    a->Attributes = flags;
    a->RootDirectory = root;
}

static void runPasses(int n) { while (n--) WkSchedPass(); }
static void runFor(ULONG ms)
{
    ULONG end = clockMs + ms;
    while (clockMs < end) { WkSchedPass(); ++clockMs; }
    WkSchedPass();
}

/* ------------------------------------------------- threads for the cases */

static ERESOURCE res;
static KEVENT gate[8];
static int got[8], held[8];
static ULONG sharedSeen[8];
static BOOLEAN exclusiveSeen[8];

/* Shared, then held until its gate opens; a second shared request while
 * holding (granted to an owner whatever waits); released twice. */
static VOID sharedHolder(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE);
    held[i] = 1;
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    got[i] += CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE);
    sharedSeen[i] = CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}

static VOID exclusiveTaker(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE);
    held[i] = 1;
    exclusiveSeen[i] = CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&res);
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}

static VOID sharedTaker(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE);
    held[i] = 1;
    sharedSeen[i] = CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res);
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}

/* Exclusive for 30 ms of the clock, then released. */
static int briefReleased;
static VOID briefHolder(PVOID context)
{
    LARGE_INTEGER t;
    (void)context;
    got[7] = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE);
    t.QuadPart = -300000;
    CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
    briefReleased = 1;
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
}

static BOOLEAN dpcResult;
static int dpcRan;
static VOID dpcTry(PKDPC dpc, PVOID ctx, PVOID a1, PVOID a2)
{
    (void)dpc; (void)a1; (void)a2;
    dpcResult = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE);
    if (dpcResult && ctx) CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    ++dpcRan;
}

/* A thread holding a spin lock (DISPATCH_LEVEL) cannot wait either. */
static BOOLEAN raisedResult = TRUE;
static int raisedRan;
static VOID raisedTry(PVOID context)
{
    KIRQL old;
    (void)context;
    CALL(RAISE, "KeRaiseIrql")(DISPATCH_LEVEL, &old);
    raisedResult = CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE);
    CALL(LOWER, "KeLowerIrql")(old);
    raisedRan = 1;
}

static HANDLE waitHandle;
static NTSTATUS waitStatus = -1;
static VOID handleWaiter(PVOID context)
{
    (void)context;
    waitStatus = CALL(ZWAIT, "ZwWaitForSingleObject")(waitHandle, FALSE, NULL);
}

int main(void)
{
    long baseline;
    int i;

    WkSchedInitialize();
    WkSchedPass();

    /* ------------------------------------------------ IRQL and interlocked */
    {
        KIRQL old = 0xff, old2 = 0xff;
        CALL(RAISE, "KeRaiseIrql")(DISPATCH_LEVEL, &old);
        CHECK(old == PASSIVE_LEVEL && WkIrql == DISPATCH_LEVEL && !masked);
        CALL(RAISE, "KeRaiseIrql")(16, &old2);
        CHECK(old2 == DISPATCH_LEVEL && WkIrql == 16 && masked);
        CALL(LOWER, "KeLowerIrql")(DISPATCH_LEVEL);
        CHECK(WkIrql == DISPATCH_LEVEL && !masked);
        CALL(LOWER, "KeLowerIrql")(old);
        CHECK(WkIrql == PASSIVE_LEVEL && !masked);
    }
    {
        ULONG v = 5;
        KSPIN_LOCK lock = 0;
        CHECK(CALL(ADD_ULONG, "ExInterlockedAddUlong")(&v, 3, &lock) == 5 && v == 8 && !masked);
        CHECK(CALL(ADD_ULONG, "ExInterlockedAddUlong")(&v, (ULONG)-8, &lock) == 8 && v == 0);
    }
    {
        SLIST_HEADER head;
        SINGLE_LIST_ENTRY e1, e2;
        memset(&head, 0, sizeof(head));
        e2.Next = NULL;
        e1.Next = &e2;
        head.Next.Next = &e1;
        head.Depth = 2;
        head.Sequence = 7;
        CHECK(CALL(FLUSH, "ExInterlockedFlushSList")(&head) == &e1);
        CHECK(head.Next.Next == NULL && head.Depth == 0 && e1.Next == &e2 && !masked);
        CHECK(CALL(FLUSH, "ExInterlockedFlushSList")(&head) == NULL);
    }

    /* ------------------------------------------------------------- events */
    {
        WCHAR b1[64], b2[64], b3[64], b4[64], b5[64];
        UNICODE_STRING n1, n2, dirName, missing, rel;
        OBJECT_ATTRIBUTES a;
        HANDLE h1 = NULL, h2 = NULL, h3 = NULL, h4 = NULL, hs = NULL, hd = NULL, hr = NULL, hx = NULL;
        PVOID p1 = NULL, p2 = NULL;
        LONG previous = -1;
        LARGE_INTEGER zero;

        /* The name space's directories are made at the first named call. */
        name(&missing, "\\BaseNamedObjects\\WkNone", b4);
        attributesOf(&a, &missing, 0, NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&h4, 0, &a) == STATUS_OBJECT_NAME_NOT_FOUND && h4 == NULL);
        baseline = blocksOut;

        zero.QuadPart = 0;
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&h1, 0, NULL, NotificationEvent, FALSE) == STATUS_SUCCESS && h1);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(h1, &previous) == STATUS_SUCCESS && previous == 0);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(h1, &previous) == STATUS_SUCCESS && previous == 1);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(h1, NULL) == STATUS_SUCCESS);
        CHECK(CALL(ZWAIT, "ZwWaitForSingleObject")(h1, FALSE, &zero) == STATUS_SUCCESS);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h1, 0, NULL, KernelMode, &p1, NULL) == STATUS_SUCCESS);
        CHECK(CALL(READ_EVENT, "KeReadStateEvent")((PRKEVENT)p1) == 1);
        WvKeClearEvent((PRKEVENT)p1);
        CHECK(CALL(ZWAIT, "ZwWaitForSingleObject")(h1, FALSE, &zero) == STATUS_TIMEOUT);
        CALL(OBF, "ObfDereferenceObject")(p1);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hx, 0, NULL, (EVENT_TYPE)2, FALSE) == STATUS_INVALID_PARAMETER && hx == NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(NULL, 0, NULL, NotificationEvent, FALSE) == STATUS_INVALID_PARAMETER);

        /* A synchronization event by handle wakes one waiting thread and resets. */
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hs, 0, NULL, SynchronizationEvent, FALSE) == STATUS_SUCCESS);
        waitHandle = hs;
        WkSchedCreateThread(handleWaiter, NULL, NULL);
        runPasses(2);
        CHECK(waitStatus == -1);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(hs, &previous) == STATUS_SUCCESS && previous == 0);
        runPasses(2);
        CHECK(waitStatus == STATUS_SUCCESS);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(hs, 0, NULL, KernelMode, &p1, NULL) == STATUS_SUCCESS);
        CHECK(CALL(READ_EVENT, "KeReadStateEvent")((PRKEVENT)p1) == 0);
        CALL(OBF, "ObfDereferenceObject")(p1);

        /* Named: made, a collision, opened with OBJ_OPENIF and by ZwOpenEvent. */
        name(&n1, "\\BaseNamedObjects\\WkEvent", b1);
        attributesOf(&a, &n1, 0, NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&h2, 0, &a, NotificationEvent, TRUE) == STATUS_SUCCESS && h2);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hx, 0, &a, NotificationEvent, FALSE) == STATUS_OBJECT_NAME_COLLISION && hx == NULL);
        attributesOf(&a, &n1, OBJ_OPENIF, NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&h3, 0, &a, NotificationEvent, FALSE) == STATUS_OBJECT_NAME_EXISTS && h3);
        name(&n2, "\\basenamedobjects\\WKEVENT", b2);
        attributesOf(&a, &n2, 0, NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&h4, 0, &a) == STATUS_SUCCESS && h4);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h2, 0, NULL, KernelMode, &p1, NULL) == STATUS_SUCCESS);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h4, 0, NULL, KernelMode, &p2, NULL) == STATUS_SUCCESS);
        CHECK(p1 == p2 && CALL(READ_EVENT, "KeReadStateEvent")((PRKEVENT)p1) == 1);   /* the opener's state ignored */
        CALL(OBF, "ObfDereferenceObject")(p1);
        CALL(OBF, "ObfDereferenceObject")(p2);

        /* Relative to a directory handle. */
        name(&dirName, "\\BaseNamedObjects", b3);
        attributesOf(&a, &dirName, OBJ_OPENIF, NULL);
        CHECK(CALL(MAKE_DIR, "ZwCreateDirectoryObject")(&hd, 0, &a) == STATUS_OBJECT_NAME_EXISTS && hd);
        name(&rel, "WkRelative", b5);
        attributesOf(&a, &rel, 0, hd);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hr, 0, &a, NotificationEvent, FALSE) == STATUS_SUCCESS && hr);
        name(&rel, "\\BaseNamedObjects\\WkRelative", b5);
        attributesOf(&a, &rel, 0, NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_SUCCESS && hx);
        CHECK(CALL(CLOSE, "ZwClose")(hx) == STATUS_SUCCESS);
        hx = NULL;

        /* Refusals: a missing parent, a name of another kind, a handle of another kind. */
        name(&missing, "\\NoSuchDirectory\\WkEvent", b4);
        attributesOf(&a, &missing, 0, NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hx, 0, &a, NotificationEvent, FALSE) == STATUS_OBJECT_PATH_NOT_FOUND && hx == NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_OBJECT_PATH_NOT_FOUND && hx == NULL);
        attributesOf(&a, &dirName, OBJ_OPENIF, NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hx, 0, &a, NotificationEvent, FALSE) == STATUS_OBJECT_TYPE_MISMATCH && hx == NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_OBJECT_TYPE_MISMATCH && hx == NULL);
        attributesOf(&a, NULL, 0, NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_OBJECT_NAME_INVALID && hx == NULL);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(hd, &previous) == STATUS_OBJECT_TYPE_MISMATCH);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")((HANDLE)(ULONG_PTR)0x7ffc, &previous) == STATUS_INVALID_HANDLE);

        /* A referenced pointer keeps the event, not its name: the name goes
         * with the last handle, and the same name then makes a new event. */
        {
            WCHAR b6[64];
            UNICODE_STRING kept;
            HANDLE hk = NULL, hk2 = NULL;
            PVOID pk = NULL, pk2 = NULL;
            name(&kept, "\\BaseNamedObjects\\WkKept", b6);
            attributesOf(&a, &kept, 0, NULL);
            CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hk, 0, &a, NotificationEvent, FALSE) == STATUS_SUCCESS);
            CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(hk, 0, NULL, KernelMode, &pk, NULL) == STATUS_SUCCESS);
            CHECK(CALL(CLOSE, "ZwClose")(hk) == STATUS_SUCCESS);
            CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_OBJECT_NAME_NOT_FOUND && hx == NULL);
            CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hk2, 0, &a, NotificationEvent, FALSE) == STATUS_SUCCESS);
            CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(hk2, 0, NULL, KernelMode, &pk2, NULL) == STATUS_SUCCESS);
            CHECK(pk2 != pk);
            CHECK(WvKeSetEvent((PRKEVENT)pk, 0, FALSE) == 0 && CALL(READ_EVENT, "KeReadStateEvent")((PRKEVENT)pk2) == 0);
            CALL(OBF, "ObfDereferenceObject")(pk);
            CALL(OBF, "ObfDereferenceObject")(pk2);
            CHECK(CALL(CLOSE, "ZwClose")(hk2) == STATUS_SUCCESS);
        }

        /* The name lasts while any handle holds the object. */
        CHECK(CALL(CLOSE, "ZwClose")(h2) == STATUS_SUCCESS);
        CHECK(CALL(CLOSE, "ZwClose")(h3) == STATUS_SUCCESS);
        attributesOf(&a, &n1, 0, NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_SUCCESS && hx);
        CHECK(CALL(CLOSE, "ZwClose")(hx) == STATUS_SUCCESS);
        CHECK(CALL(CLOSE, "ZwClose")(h4) == STATUS_SUCCESS);
        hx = NULL;
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_OBJECT_NAME_NOT_FOUND && hx == NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&h2, 0, &a, NotificationEvent, FALSE) == STATUS_SUCCESS);
        CHECK(CALL(CLOSE, "ZwClose")(h2) == STATUS_SUCCESS);

        /* A name that cannot be kept: the object goes with it. */
        failFrom = 2;                  /* the name and the object made, the name space's entry refused */
        allocations = 0;
        attributesOf(&a, &n1, 0, NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hx, 0, &a, NotificationEvent, FALSE) == STATUS_INSUFFICIENT_RESOURCES && hx == NULL);
        failFrom = -1;
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, 0, &a) == STATUS_OBJECT_NAME_NOT_FOUND);

        CHECK(CALL(CLOSE, "ZwClose")(h1) == STATUS_SUCCESS);
        CHECK(CALL(CLOSE, "ZwClose")(hs) == STATUS_SUCCESS);
        CHECK(CALL(CLOSE, "ZwClose")(hr) == STATUS_SUCCESS);
        CHECK(CALL(CLOSE, "ZwClose")(hd) == STATUS_SUCCESS);
        runPasses(2);
        CHECK(blocksOut == baseline);
    }

    /* ---------------------------------------------------- executive resources */
    baseline = blocksOut;
    for (i = 0; i < 8; ++i) WvKeInitializeEvent(&gate[i], NotificationEvent, FALSE);
    {
        ERESOURCE stale;
        memset(&stale, 0, sizeof(stale));
        CHECK(!CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&stale, TRUE));   /* never initialized */
    }
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&res) == STATUS_SUCCESS);

    /* Recursion of both kinds by one owner (here, outside the threads). */
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE));
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, FALSE));
    CHECK(CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&res));
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 3);
    for (i = 0; i < 3; ++i) CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CHECK(!CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&res));
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 0);

    /* Exclusive twice, converted: the holds are shared holds now, a thread
     * of another owner may share it and none may have it exclusive, and
     * the same count of releases frees it. */
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE));
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExConvertExclusiveToSharedLite")(&res);
    CHECK(!CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&res));
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 2);
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 1);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 0);
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    debugLines = 0;
    CALL(RES_RELEASE, "ExConvertExclusiveToSharedLite")(&res);       /* holds nothing: refused */
    CHECK(debugLines == 1 && !CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&res));

    /* A sharer and an exclusive taker wait for this owner; the conversion lets
     * the sharer in whatever waits behind it, and the exclusive taker waits for
     * both owners. */
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE));
    WkSchedCreateThread(sharedTaker, (PVOID)5, NULL);
    WkSchedCreateThread(exclusiveTaker, (PVOID)6, NULL);
    runPasses(2);
    CHECK(!held[5] && !held[6] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1 &&
          CALL(RES_COUNT, "ExGetExclusiveWaiterCount")(&res) == 1);
    CALL(RES_RELEASE, "ExConvertExclusiveToSharedLite")(&res);
    WkSchedCreateThread(sharedTaker, (PVOID)4, NULL);                 /* arrives after it: no grant */
    runPasses(2);
    CHECK(held[5] && !held[6] && !held[4] && got[5] == 1);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);                 /* the converted hold */
    runPasses(2);
    CHECK(held[5] && !held[6]);
    WvKeSetEvent(&gate[5], 0, FALSE);
    runPasses(2);
    CHECK(!held[5] && held[6] && got[6] == 1 && !held[4]);
    WvKeSetEvent(&gate[6], 0, FALSE);
    runPasses(2);
    CHECK(!held[6] && held[4] && got[4] == 1);                        /* after the exclusive taker */
    WvKeSetEvent(&gate[4], 0, FALSE);
    runPasses(2);
    CHECK(!held[4] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 0);
    WvKeClearEvent(&gate[4]);
    WvKeClearEvent(&gate[5]);
    WvKeClearEvent(&gate[6]);

    /* A release by a caller that holds nothing changes nothing. */
    debugLines = 0;
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CHECK(debugLines == 1);
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);

    /* Thread 0 holds it shared; thread 1 waits for exclusive; thread 2, a
     * new shared owner, waits behind it; thread 0 is granted it again. */
    WkSchedCreateThread(sharedHolder, (PVOID)0, NULL);
    runPasses(2);
    CHECK(got[0] == 1 && held[0]);
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    WkSchedCreateThread(exclusiveTaker, (PVOID)1, NULL);
    runPasses(2);
    CHECK(!held[1] && CALL(RES_COUNT, "ExGetExclusiveWaiterCount")(&res) == 1);
    WkSchedCreateThread(sharedTaker, (PVOID)2, NULL);
    runPasses(2);
    CHECK(!held[2] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1);
    CHECK(!CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, FALSE));   /* a new owner, Wait FALSE */
    WvKeSetEvent(&gate[0], 0, FALSE);
    runPasses(1);
    /* Thread 0's second request and its two releases ran in that pass;
     * thread 1 was woken by the last release, without the clock moving. */
    CHECK(got[0] == 2 && sharedSeen[0] == 2 && !held[0]);
    runPasses(2);
    CHECK(held[1] && exclusiveSeen[1] && !held[2]);
    CHECK(CALL(RES_COUNT, "ExGetExclusiveWaiterCount")(&res) == 0 && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1);
    WvKeSetEvent(&gate[1], 0, FALSE);
    runPasses(3);
    CHECK(!held[1] && held[2] && sharedSeen[2] == 1);
    CHECK(CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 0);
    WvKeSetEvent(&gate[2], 0, FALSE);
    runPasses(2);
    CHECK(!held[2]);

    /* A DPC cannot wait: refused when it would have to, granted when free. */
    {
        KDPC dpc;
        WvKeInitializeEvent(&gate[3], NotificationEvent, FALSE);
        WkSchedCreateThread(exclusiveTaker, (PVOID)3, NULL);
        runPasses(2);
        CHECK(held[3]);
        WvKeInitializeDpc(&dpc, dpcTry, NULL);
        debugLines = 0;
        WvKeInsertQueueDpc(&dpc, NULL, NULL);
        runPasses(1);
        CHECK(dpcRan == 1 && !dpcResult && debugLines == 1);
        WkSchedCreateThread(raisedTry, NULL, NULL);
        runPasses(2);
        CHECK(raisedRan && !raisedResult && debugLines == 2 && WkIrql == PASSIVE_LEVEL);
        WvKeSetEvent(&gate[3], 0, FALSE);
        runPasses(2);
        CHECK(!held[3]);
        WvKeInitializeDpc(&dpc, dpcTry, (PVOID)1);
        WvKeInsertQueueDpc(&dpc, NULL, NULL);
        runPasses(1);
        CHECK(dpcRan == 2 && dpcResult);
    }

    /* Six shared owners at once: the table grows past its first four. */
    for (i = 0; i < 8; ++i) { WvKeInitializeEvent(&gate[i], NotificationEvent, FALSE); got[i] = 0; sharedSeen[i] = 0; }
    for (i = 0; i < 6; ++i) WkSchedCreateThread(sharedTaker, (PVOID)(ULONG_PTR)i, NULL);
    runPasses(3);
    for (i = 0; i < 6; ++i) CHECK(held[i] && got[i] && sharedSeen[i] == 1);
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 0);   /* not an owner here */
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    for (i = 0; i < 6; ++i) WvKeSetEvent(&gate[i], 0, FALSE);
    runPasses(3);
    for (i = 0; i < 6; ++i) CHECK(!held[i]);
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);

    /* A shared request the table cannot take waits, and is granted once a
     * slot is free: four owners fill the table, the fifth finds no pool. */
    for (i = 0; i < 8; ++i) { WvKeInitializeEvent(&gate[i], NotificationEvent, FALSE); got[i] = 0; held[i] = 0; }
    CHECK(CALL(RES_INIT, "ExReinitializeResourceLite")(&res) == STATUS_SUCCESS);
    {
        RES_INIT del = CALL(RES_INIT, "ExDeleteResourceLite");
        CHECK(del(&res) == STATUS_SUCCESS);
        CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&res) == STATUS_SUCCESS);
    }
    for (i = 0; i < 4; ++i) WkSchedCreateThread(sharedTaker, (PVOID)(ULONG_PTR)i, NULL);
    runPasses(3);
    WkSchedCreateThread(sharedTaker, (PVOID)4, NULL);
    {
        long before = blocksOut;
        failFrom = 0;
        allocations = 0;
        runPasses(2);
        failFrom = -1;
        CHECK(!held[4] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1 && blocksOut == before);
    }
    WvKeSetEvent(&gate[0], 0, FALSE);
    runPasses(3);
    CHECK(!held[0] && held[4] && got[4]);
    for (i = 1; i < 5; ++i) WvKeSetEvent(&gate[i], 0, FALSE);
    runPasses(3);
    for (i = 0; i < 5; ++i) CHECK(!held[i]);

    /* A caller outside the threads waits by driving passes until a thread's
     * release; the 10 ms bound lets it see the moment. */
    got[7] = 0;
    WkSchedCreateThread(briefHolder, NULL, NULL);
    runPasses(1);
    CHECK(got[7] && !briefReleased);
    autoClock = 1;
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE));
    autoClock = 0;
    CHECK(briefReleased && CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);

    /* Reinitialized: free, no waiters; deleted: its table given back. */
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE));
    CHECK(CALL(RES_INIT, "ExReinitializeResourceLite")(&res) == STATUS_SUCCESS);
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 0);
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&res) == STATUS_SUCCESS);
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    failFrom = 0;
    allocations = 0;
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&res) == STATUS_INSUFFICIENT_RESOURCES);
    failFrom = -1;
    runFor(5);
    CHECK(blocksOut == baseline);

    if (failures) {
        printf("FAIL: %d of %d checks of the names beyond WDM 1.0\n", failures, checks);
        return 1;
    }
    printf("PASS: %d checks of the names beyond WDM 1.0 (design record 0025): KeRaiseIrql masking above "
           "DISPATCH_LEVEL and KeLowerIrql, ExInterlockedAddUlong, ExInterlockedFlushSList, events by handle "
           "unnamed, named, relative, opened and refused, waited on and set, their names gone with the last "
           "reference; executive resources: recursion, a shared owner granted while an exclusive waiter waits, "
           "the exclusive waiter woken at the release, waiter counts, a DPC refused, the owner table grown and "
           "a request it cannot take waiting, a caller outside the threads, reinitialize and delete; nothing "
           "leaked.\n", checks);
    return 0;
}
