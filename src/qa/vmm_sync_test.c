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
#include <unistd.h>
#include "vxd_host.h"

ULONG WkPlat31WdmLevel(VOID) { return WK_WDM_IMPLEMENTED; }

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
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
static void (*atUnmask)(void);
VOID WkPlatRestore(ULONG t)
{
    masked = (int)t;
    if (!masked && atUnmask) {
        void (*interrupt)(void) = atUnmask;
        atUnmask = NULL;
        interrupt();
    }
}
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
static ULONG_PTR nativeThread = 1;
static ULONG vmmVersion = 0x0400;
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }
ULONG_PTR WkPlatCurrentThread(VOID) { return nativeThread; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

/* Pool, with a refusal planted from the given allocation on. */
static long failFrom = -1, allocations;
PVOID WkPoolAllocate(SIZE_T n)
{
    if (failFrom >= 0 && allocations++ >= failFrom) return NULL;
    ++blocksOut;
    return calloc(1, n);
}
static int deferFree;
static PVOID deferredFree;
VOID WkPoolFree(PVOID p)
{
    if (!p) return;
    --blocksOut;
    if (deferFree) deferredFree = p;
    else free(p);
}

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
typedef VOID (*RES_RELEASE_FOR)(PERESOURCE, ULONG_PTR);
typedef VOID (*RES_SET_OWNER)(PERESOURCE, PVOID);
typedef PVOID (*CURRENT_THREAD)(VOID);
typedef NTSTATUS (*WAIT_MULTIPLE)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);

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

/* WDM 1.20's forms: a shared owner whose second request is the
 * WaitForExclusive form, tried without waiting while an exclusive waiter
 * waits, then with no waiter; an exclusive owner that hands its hold to an
 * owner pointer and ends without releasing it; a StarveExclusive waiter. */
static BOOLEAN ownAgainBehind = TRUE, ownAgainLater;
static VOID waitFormHolder(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE);
    held[i] = 1;
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    ownAgainBehind = CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE);
    if (ownAgainBehind) CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    WvKeClearEvent(&gate[i]);
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    ownAgainLater = CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE);
    sharedSeen[i] = CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res);
    if (ownAgainLater) CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}

#define WK_OWNER_POINTER ((PVOID)(ULONG_PTR)0x5a5a5a5bUL)   /* low two bits set */
static VOID pointerOwner(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE);
    CALL(RES_SET_OWNER, "ExSetResourceOwnerPointer")(&res, WK_OWNER_POINTER);
    exclusiveSeen[i] = CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&res);
    held[i] = 1;
}

static VOID starveTaker(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireSharedStarveExclusive")(&res, TRUE);
    held[i] = 1;
    sharedSeen[i] = CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res);
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}

/* A WaitForExclusive waiter must not overtake an exclusive waiter outside
 * the threads: thread 5 holds it shared, makes thread 6 wait in the
 * WaitForExclusive form once the outside caller waits for exclusive, and
 * releases; the resource is free for a moment in a pass the outside caller
 * drives. */
static int order, outsideAt, waiterAt;
static VOID waitFormTaker(PVOID context)
{
    (void)context;
    got[6] = CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, TRUE);
    waiterAt = ++order;
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
}
static VOID briefShared(PVOID context)
{
    LARGE_INTEGER t;
    (void)context;
    got[5] = CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE);
    t.QuadPart = -100000;
    CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
    WkSchedCreateThread(waitFormTaker, NULL, NULL);
    CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
}

/* A WaitForExclusive waiter behind an exclusive owner and a second
 * exclusive waiter: let in at the owner's release, ahead of that waiter. */
static int takenAt[8];
static VOID waitFormGated(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, TRUE);
    held[i] = 1;
    takenAt[i] = ++order;
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}
static VOID liteGated(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, TRUE);
    held[i] = 1;
    takenAt[i] = ++order;
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}
/* An exclusive waiter notes how many of the shared waiters 4, 6 and 7 it
 * found already in when it came in. */
static int sharedBefore;
static VOID exclusiveSnap(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE);
    sharedBefore = (got[4] != 0) + (got[6] != 0) + (got[7] != 0);
    held[i] = 1;
    takenAt[i] = ++order;
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}
static VOID exclusiveOrdered(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    got[i] = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE);
    held[i] = 1;
    takenAt[i] = ++order;
    WvKeWaitForSingleObject(&gate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    held[i] = 0;
}

/* ExConvertExclusiveToSharedLite's cases (design record 0040, section 3.2),
 * on a resource of their own whose table starts at its first four slots.
 * Each waiter of a form sets its own "in" event once it holds the resource;
 * a converted holder waits for those. */
static ERESOURCE cr;
static KEVENT cgate[12], cin[12];
static int cgot[12], cheld[12], ctakenAt[12], corder;
static int cform[12];                  /* 0 Lite, 1 StarveExclusive, 2 WaitForExclusive, 3 exclusive */
static ULONG csharedSeen[12];

static VOID formTaker(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    static const char *const names[] = { "ExAcquireResourceSharedLite", "ExAcquireSharedStarveExclusive",
        "ExAcquireSharedWaitForExclusive", "ExAcquireResourceExclusiveLite" };
    cgot[i] = CALL(RES_ACQUIRE, names[cform[i]])(&cr, TRUE);
    cheld[i] = 1;
    ctakenAt[i] = ++corder;
    WvKeSetEvent(&cin[i], 0, FALSE);
    WvKeWaitForSingleObject(&cgate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&cr);
    cheld[i] = 0;
}

/* Exclusive twice over (the second a shared request of its own, counted in
 * the recursion); at its gate it converts, notes what it holds, waits up to
 * 100 ms for the "in" events of threads 2 to 4, and at its gate again
 * releases both holds. */
static BOOLEAN convExclusive = TRUE;
static ULONG convShared;
static NTSTATUS convWait = -1;
static VOID converter(PVOID context)
{
    int i = (int)(ULONG_PTR)context;
    PVOID objects[3];
    LARGE_INTEGER bound;
    cgot[i] = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&cr, TRUE);
    cgot[i] += CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&cr, TRUE);
    cheld[i] = 1;
    WvKeWaitForSingleObject(&cgate[i], Executive, KernelMode, FALSE, NULL);
    WvKeClearEvent(&cgate[i]);
    CALL(RES_RELEASE, "ExConvertExclusiveToSharedLite")(&cr);
    convExclusive = CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&cr);
    convShared = CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&cr);
    objects[0] = &cin[2];
    objects[1] = &cin[3];
    objects[2] = &cin[4];
    bound.QuadPart = -1000000;
    convWait = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(3, objects, WaitAll, Executive, KernelMode,
        FALSE, &bound, NULL);
    WvKeWaitForSingleObject(&cgate[i], Executive, KernelMode, FALSE, NULL);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&cr);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&cr);
    cheld[i] = 0;
}

/* Run in a pass while the caller outside the threads waits in the
 * WaitForExclusive form with a share already held: its hold goes to an
 * owner pointer, which releases it. */
#define WK_OWNER_POINTER2 ((PVOID)(ULONG_PTR)0x5a5a5a5fUL)
static int pointerDpcRan;
static VOID pointerDpc(PKDPC dpc, PVOID ctx, PVOID a1, PVOID a2)
{
    (void)dpc; (void)ctx; (void)a1; (void)a2;
    CALL(RES_SET_OWNER, "ExSetResourceOwnerPointer")(&cr, WK_OWNER_POINTER2);
    pointerDpcRan = 1 + (CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&cr) == 0);
    CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&cr, (ULONG_PTR)WK_OWNER_POINTER2);
}

static VOID releaseDpc(PKDPC dpc, PVOID ctx, PVOID a1, PVOID a2)
{
    (void)dpc; (void)ctx; (void)a1; (void)a2;
    CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&cr, (ULONG_PTR)CALL(CURRENT_THREAD, "KeGetCurrentThread")());
    pointerDpcRan = 1;
}

static void resetCases(void)
{
    int k;
    for (k = 0; k < 12; ++k) {
        WvKeInitializeEvent(&cgate[k], NotificationEvent, FALSE);
        WvKeInitializeEvent(&cin[k], NotificationEvent, FALSE);
        cgot[k] = cheld[k] = ctakenAt[k] = cform[k] = 0;
        csharedSeen[k] = 0;
    }
    corder = 0;
}

static HANDLE waitHandle;
static NTSTATUS waitStatus = -1;
static VOID handleWaiter(PVOID context)
{
    (void)context;
    waitStatus = CALL(ZWAIT, "ZwWaitForSingleObject")(waitHandle, FALSE, NULL);
}

static ULONG nativeResourceOwner(PVOID context)
{
    ERESOURCE *resource = context;
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(resource));
    CHECK(CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(resource));
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(resource) == 1);
    CALL(RES_SET_OWNER, "ExSetResourceOwnerPointer")(resource, (PVOID)(ULONG_PTR)0x1001);
    CHECK(CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(resource));
    return 0;
}

static PVOID nativeOwner;
static ULONG nativeResourceObserver(PVOID context)
{
    ERESOURCE *resource = context;
    CHECK(CALL(CURRENT_THREAD, "PsGetCurrentThread")() != nativeOwner);
    CHECK(!CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(resource));
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(resource) == 0);
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(resource));
    CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(resource, (ULONG_PTR)nativeOwner);
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(resource));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(resource);
    return 0;
}

static ERESOURCE interposed;
static void acquireAtUnmask(void)
{
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&interposed));
}

static void reviewResources95(void)
{
    ERESOURCE previous, repeated;
    ULONG i;
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&interposed) == STATUS_SUCCESS);
    atUnmask = acquireAtUnmask;
    CALL(RES_SET_OWNER, "ExSetResourceOwnerPointer")(&interposed, WK_OWNER_POINTER);
    CHECK(!atUnmask && CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&interposed));
    if (!CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite")(&interposed))
        CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&interposed, (ULONG_PTR)WK_OWNER_POINTER);
    else CALL(RES_RELEASE, "ExReleaseResourceLite")(&interposed);
    for (i = 0; i < 65537; ++i)
        if (!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&interposed)) break;
    CHECK(i == 65537 && CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&interposed) == 65537);
    CALL(VOID (*)(PERESOURCE), "ExConvertExclusiveToSharedLite")(&interposed);
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&interposed) == 65537);
    if (CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&interposed) == 65537)
        for (i = 0; i < 65537; ++i) CALL(RES_RELEASE, "ExReleaseResourceLite")(&interposed);
    CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&interposed) == STATUS_SUCCESS);

    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&previous) == STATUS_SUCCESS);
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&repeated) == STATUS_SUCCESS);
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&repeated) == STATUS_SUCCESS);
    alarm(3); /* The old intrusive registry cycles when deleting previous. */
    CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&previous) == STATUS_SUCCESS);
    alarm(60);
    CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&repeated) == STATUS_SUCCESS);
}

static HANDLE racingHandle;
static long blocksAfterClose;

static void closeAtUnmask(void)
{
    /* Keep the backing storage available until the operation returns so the
     * model can report an early release without relying on freed memory. */
    deferFree = 1;
    CHECK(CALL(CLOSE, "ZwClose")(racingHandle) == STATUS_SUCCESS);
    deferFree = 0;
    blocksAfterClose = blocksOut;
}

static void referenceBeforeClose(void)
{
    LARGE_INTEGER zero;
    PVOID object;
    LONG previous;
    long baseline = blocksOut;
    zero.QuadPart = 0;
    CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&racingHandle, EVENT_ALL_ACCESS, NULL,
        NotificationEvent, FALSE) == STATUS_SUCCESS);
    atUnmask = closeAtUnmask;
    CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(racingHandle, 0, NULL, KernelMode, &object, NULL)
        == STATUS_SUCCESS);
    CHECK(blocksAfterClose == baseline + 1);
    WkObjectDereference(object);
    CHECK(blocksOut == baseline);
    free(deferredFree);
    deferredFree = NULL;

    CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&racingHandle, EVENT_ALL_ACCESS, NULL,
        NotificationEvent, TRUE) == STATUS_SUCCESS);
    atUnmask = closeAtUnmask;
    CHECK(CALL(ZWAIT, "ZwWaitForSingleObject")(racingHandle, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(blocksAfterClose == baseline + 1 && blocksOut == baseline);
    free(deferredFree);
    deferredFree = NULL;

    CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&racingHandle, EVENT_ALL_ACCESS, NULL,
        NotificationEvent, FALSE) == STATUS_SUCCESS);
    atUnmask = closeAtUnmask;
    CHECK(CALL(SET_EVENT, "ZwSetEvent")(racingHandle, &previous) == STATUS_SUCCESS && previous == 0);
    CHECK(blocksAfterClose == baseline + 1 && blocksOut == baseline);
    free(deferredFree);
    deferredFree = NULL;
}

int main(void)
{
    long baseline;
    int i;

    /* The bound on the whole run: a resource case that deadlocks ends the
     * test with SIGALRM instead of hanging. */
    alarm(60);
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
        NTSTATUS accessStatus;
        OBJECT_HANDLE_INFORMATION information;
        LARGE_INTEGER zero;

        /* The name space's directories are made at the first named call. */
        name(&missing, "\\BaseNamedObjects\\WkNone", b4);
        attributesOf(&a, &missing, 0, NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&h4, 0, &a) == STATUS_OBJECT_NAME_NOT_FOUND && h4 == NULL);
        baseline = blocksOut;

        zero.QuadPart = 0;
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&h1, EVENT_MODIFY_STATE | SYNCHRONIZE, NULL, NotificationEvent, FALSE) == STATUS_SUCCESS && h1);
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
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hs, GENERIC_ALL, NULL, SynchronizationEvent, FALSE) == STATUS_SUCCESS);
        waitHandle = hs;
        WkSchedCreateThread(handleWaiter, NULL, NULL);
        runPasses(2);
        CHECK(waitStatus == -1);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(hs, &previous) == STATUS_SUCCESS && previous == 0);
        runPasses(2);
        CHECK(waitStatus == STATUS_SUCCESS);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(hs, EVENT_ALL_ACCESS, NULL, KernelMode, &p1, &information) == STATUS_SUCCESS);
        CHECK(information.GrantedAccess == EVENT_ALL_ACCESS);
        CHECK(CALL(READ_EVENT, "KeReadStateEvent")((PRKEVENT)p1) == 0);
        CALL(OBF, "ObfDereferenceObject")(p1);

        /* Named: made, a collision, opened with OBJ_OPENIF and by ZwOpenEvent. */
        name(&n1, "\\BaseNamedObjects\\WkEvent", b1);
        attributesOf(&a, &n1, 0, NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&h2, GENERIC_READ, &a, NotificationEvent, TRUE) == STATUS_SUCCESS && h2);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&hx, 0, &a, NotificationEvent, FALSE) == STATUS_OBJECT_NAME_COLLISION && hx == NULL);
        attributesOf(&a, &n1, OBJ_OPENIF, NULL);
        CHECK(CALL(CREATE_EVENT, "ZwCreateEvent")(&h3, GENERIC_EXECUTE, &a, NotificationEvent, FALSE) == STATUS_OBJECT_NAME_EXISTS && h3);
        name(&n2, "\\basenamedobjects\\WKEVENT", b2);
        attributesOf(&a, &n2, 0, NULL);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&h4, GENERIC_WRITE, &a) == STATUS_SUCCESS && h4);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h2, 0, NULL, KernelMode, &p1, NULL) == STATUS_SUCCESS);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h4, 0, NULL, KernelMode, &p2, NULL) == STATUS_SUCCESS);
        CHECK(p1 == p2 && CALL(READ_EVENT, "KeReadStateEvent")((PRKEVENT)p1) == 1);   /* the opener's state ignored */
        CALL(OBF, "ObfDereferenceObject")(p1);
        CALL(OBF, "ObfDereferenceObject")(p2);

        CHECK(CALL(SET_EVENT, "ZwSetEvent")(h2, NULL) == STATUS_SUCCESS);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h2, EVENT_QUERY_STATE, NULL, KernelMode, &p1, &information) == STATUS_SUCCESS);
        CHECK(information.GrantedAccess == (STANDARD_RIGHTS_READ | EVENT_QUERY_STATE));
        CALL(OBF, "ObfDereferenceObject")(p1);
        accessStatus = CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h2, EVENT_MODIFY_STATE, NULL, UserMode, &p1, NULL);
        CHECK(accessStatus == STATUS_INVALID_HANDLE);   /* record 0029, section 3.14 */
        accessStatus = CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h2, SYNCHRONIZE, NULL, UserMode, &p1, NULL);
        CHECK(accessStatus == STATUS_INVALID_HANDLE);
        if (NT_SUCCESS(accessStatus)) CALL(OBF, "ObfDereferenceObject")(p1);
        accessStatus = CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h2, EVENT_MODIFY_STATE, NULL, KernelMode, &p1, NULL);
        CHECK(accessStatus == STATUS_SUCCESS);
        if (NT_SUCCESS(accessStatus)) CALL(OBF, "ObfDereferenceObject")(p1);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h3, SYNCHRONIZE, NULL, KernelMode, &p1, &information) == STATUS_SUCCESS);
        CHECK(information.GrantedAccess == (STANDARD_RIGHTS_EXECUTE | SYNCHRONIZE));
        CALL(OBF, "ObfDereferenceObject")(p1);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(h4, EVENT_MODIFY_STATE, NULL, KernelMode, &p1, &information) == STATUS_SUCCESS);
        CHECK(information.GrantedAccess == (STANDARD_RIGHTS_WRITE | EVENT_MODIFY_STATE));
        CALL(OBF, "ObfDereferenceObject")(p1);
        CHECK(CALL(ZWAIT, "ZwWaitForSingleObject")(h3, FALSE, &zero) == STATUS_SUCCESS);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(h3, NULL) == STATUS_SUCCESS);
        CHECK(CALL(SET_EVENT, "ZwSetEvent")(h4, NULL) == STATUS_SUCCESS);
        CHECK(CALL(ZWAIT, "ZwWaitForSingleObject")(h4, FALSE, &zero) == STATUS_SUCCESS);
        CHECK(CALL(OPEN_EVENT, "ZwOpenEvent")(&hx, MAXIMUM_ALLOWED, &a) == STATUS_SUCCESS);
        CHECK(CALL(REF_HANDLE, "ObReferenceObjectByHandle")(hx, EVENT_ALL_ACCESS, NULL, KernelMode, &p1, &information) == STATUS_SUCCESS);
        CHECK(information.GrantedAccess == EVENT_ALL_ACCESS);
        CALL(OBF, "ObfDereferenceObject")(p1);
        CHECK(CALL(CLOSE, "ZwClose")(hx) == STATUS_SUCCESS);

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
    /* Woken at its bound, it looks again and waits on: the slot it reserved
     * is no hold (record 0040, section 3.2). */
    runFor(30);
    CHECK(!held[2] && !held[1] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1);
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
     * slot is free: four owners fill the table, the fifth finds no pool.
     * With no slot reserved it is not counted a shared waiter (record 0040,
     * section 3.2) and comes in at its 10 ms bound. */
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
        CHECK(!held[4] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 0 && blocksOut == before);
    }
    WvKeSetEvent(&gate[0], 0, FALSE);
    runPasses(3);
    CHECK(!held[0] && !held[4]);
    runFor(30);
    CHECK(held[4] && got[4]);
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

    /* WDM 1.20's shared forms. Thread 0 holds it shared and thread 1 waits
     * for exclusive: a new owner of the StarveExclusive form comes in past
     * the waiter, one of the WaitForExclusive form does not, nor does thread
     * 0's own second request of that form, asked twice while the waiter
     * waits. */
    for (i = 0; i < 8; ++i) { WvKeInitializeEvent(&gate[i], NotificationEvent, FALSE); got[i] = 0; held[i] = 0; sharedSeen[i] = 0; }
    WkSchedCreateThread(waitFormHolder, (PVOID)0, NULL);
    runPasses(2);
    CHECK(got[0] == 1 && held[0]);
    WkSchedCreateThread(exclusiveTaker, (PVOID)1, NULL);
    runPasses(2);
    CHECK(!held[1] && CALL(RES_COUNT, "ExGetExclusiveWaiterCount")(&res) == 1);
    CHECK(!CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE));
    CHECK(CALL(RES_ACQUIRE, "ExAcquireSharedStarveExclusive")(&res, FALSE));
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 1);
    CHECK(CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE) == FALSE);   /* its own, behind the waiter */
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    WvKeSetEvent(&gate[0], 0, FALSE);
    runPasses(1);
    CHECK(!ownAgainBehind && held[0] && !held[1]);
    CHECK(CALL(RES_COUNT, "ExGetExclusiveWaiterCount")(&res) == 1);
    {
        /* A caller outside the threads comes in by StarveExclusive, asks again
         * in the Lite form (its own request: granted past the waiter), and
         * releases both by ExReleaseResourceForThreadLite with its thread. */
        CHECK(CALL(RES_ACQUIRE, "ExAcquireSharedStarveExclusive")(&res, FALSE));
        CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, FALSE));
        CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 2);
        CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&res, (ULONG_PTR)CALL(CURRENT_THREAD, "PsGetCurrentThread")());
        CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 1);
        CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&res, (ULONG_PTR)CALL(CURRENT_THREAD, "KeGetCurrentThread")());
        CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 0);
    }
    WvKeSetEvent(&gate[0], 0, FALSE);
    runPasses(1);
    CHECK(!held[0] && ownAgainLater == FALSE);
    /* Thread 0's release let thread 1 in. */
    runPasses(2);
    CHECK(held[1] && exclusiveSeen[1]);
    /* An exclusive owner refuses a new owner of either 1.20 form. */
    CHECK(!CALL(RES_ACQUIRE, "ExAcquireSharedStarveExclusive")(&res, FALSE));
    CHECK(!CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE));
    /* A StarveExclusive waiter is let in at the exclusive release. */
    WkSchedCreateThread(starveTaker, (PVOID)2, NULL);
    runPasses(2);
    CHECK(!held[2] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1);
    WvKeSetEvent(&gate[1], 0, FALSE);
    runPasses(3);
    CHECK(!held[1] && held[2] && got[2] && sharedSeen[2] == 1);
    /* A free resource: the WaitForExclusive form is granted. */
    WvKeSetEvent(&gate[2], 0, FALSE);
    runPasses(2);
    CHECK(!held[2]);
    CHECK(CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE));
    CHECK(CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE));   /* its own, no waiter */
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 2);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);

    /* No overtaking: the outside caller gets it exclusive before thread 6. */
    got[5] = got[6] = 0;
    order = outsideAt = waiterAt = 0;
    WkSchedCreateThread(briefShared, NULL, NULL);
    runPasses(1);
    CHECK(got[5]);
    autoClock = 1;
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, TRUE));
    autoClock = 0;
    outsideAt = ++order;
    CHECK(!got[6] && !waiterAt);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    runFor(30);
    CHECK(got[6] && outsideAt == 1 && waiterAt == 2);

    /* Exclusive, then shared, then exclusive: thread 1 holds it exclusive,
     * thread 2 waits for exclusive, thread 3 in the WaitForExclusive form;
     * thread 1's release lets thread 3 in ahead of thread 2, which comes in
     * at thread 3's release. */
    for (i = 0; i < 8; ++i) { WvKeInitializeEvent(&gate[i], NotificationEvent, FALSE); got[i] = 0; held[i] = 0; takenAt[i] = 0; }
    order = 0;
    WkSchedCreateThread(exclusiveOrdered, (PVOID)1, NULL);
    runPasses(2);
    WkSchedCreateThread(exclusiveOrdered, (PVOID)2, NULL);
    runPasses(2);
    WkSchedCreateThread(waitFormGated, (PVOID)3, NULL);
    runPasses(2);
    CHECK(takenAt[1] == 1 && !held[2] && !held[3]);
    CHECK(CALL(RES_COUNT, "ExGetExclusiveWaiterCount")(&res) == 1 && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1);
    WvKeSetEvent(&gate[1], 0, FALSE);
    runFor(30);
    CHECK(!held[1] && held[3] && got[3] && takenAt[3] == 2 && !held[2]);
    CHECK(CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 0);
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    WvKeSetEvent(&gate[3], 0, FALSE);
    runFor(30);
    CHECK(!held[3] && held[2] && got[2] && takenAt[2] == 3);
    WvKeSetEvent(&gate[2], 0, FALSE);
    runPasses(2);
    CHECK(!held[2]);
    /* Let in at the release of a caller outside the threads: no longer
     * counted as waiting, and no exclusive request comes in before it. */
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, FALSE));
    WkSchedCreateThread(waitFormGated, (PVOID)4, NULL);
    runPasses(2);
    CHECK(!held[4] && CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 1);
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CHECK(CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 0 && !CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    runPasses(2);
    CHECK(held[4] && got[4]);
    WvKeSetEvent(&gate[4], 0, FALSE);
    runPasses(2);
    CHECK(!held[4] && CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);

    /* Several shared waiters, one of each form, and an exclusive waiter, all
     * behind an exclusive owner outside the threads: its release lets in
     * every shared waiter, and until each has come in no exclusive request
     * comes in and no new WaitForExclusive owner does either. Twice: the
     * second time the first shared owner to come in releases at once. */
    for (i = 0; i < 2; ++i) {
        int k;
        for (k = 4; k < 8; ++k) { WvKeInitializeEvent(&gate[k], NotificationEvent, FALSE); got[k] = 0; held[k] = 0; takenAt[k] = 0; }
        order = 0;
        sharedBefore = -1;
        CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite")(&res, FALSE));
        WkSchedCreateThread(exclusiveSnap, (PVOID)5, NULL);
        runPasses(2);
        WkSchedCreateThread(waitFormGated, (PVOID)4, NULL);
        runPasses(2);
        WkSchedCreateThread(starveTaker, (PVOID)6, NULL);
        runPasses(2);
        WkSchedCreateThread(liteGated, (PVOID)7, NULL);
        runPasses(2);
        CHECK(CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 3 && CALL(RES_COUNT, "ExGetExclusiveWaiterCount")(&res) == 1);
        if (i) { WvKeSetEvent(&gate[4], 0, FALSE); WvKeSetEvent(&gate[6], 0, FALSE); WvKeSetEvent(&gate[7], 0, FALSE); }
        CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
        /* Before any thread runs: three are let in; nobody new comes in. */
        CHECK(CALL(RES_COUNT, "ExGetSharedWaiterCount")(&res) == 0);
        CHECK(!CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&res, FALSE));
        CHECK(!CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, FALSE));
        CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
        runFor(60);
        CHECK(got[4] && got[6] && got[7]);
        if (!i) {
            CHECK(held[4] && held[6] && held[7] && !held[5]);
            CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
            WvKeSetEvent(&gate[4], 0, FALSE);
            runPasses(2);
            CHECK(!held[5] && !CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
            WvKeSetEvent(&gate[6], 0, FALSE);
            WvKeSetEvent(&gate[7], 0, FALSE);
            runFor(60);
        }
        CHECK(held[5] && !held[4] && !held[6] && !held[7]);
        CHECK(sharedBefore == 3 && takenAt[5] > takenAt[4] && takenAt[5] > takenAt[7]);
        WvKeSetEvent(&gate[5], 0, FALSE);
        runPasses(2);
        CHECK(!held[5] && CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
        CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    }

    /* An owner pointer: thread 3 takes it exclusive, gives its hold to the
     * pointer and ends; no thread owns it, and the pointer releases it. */
    WkSchedCreateThread(pointerOwner, (PVOID)3, NULL);
    runPasses(2);
    CHECK(held[3] && got[3] && !exclusiveSeen[3]);
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    debugLines = 0;
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);                      /* not the owner */
    CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&res, 0x1234567bUL);   /* another pointer */
    CHECK(debugLines == 2 && !CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&res, (ULONG_PTR)WK_OWNER_POINTER);
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    /* A shared hold given to a pointer, released by it. */
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    CHECK(CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite")(&res, FALSE));
    CALL(RES_SET_OWNER, "ExSetResourceOwnerPointer")(&res, WK_OWNER_POINTER);
    CHECK(CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite")(&res) == 0);
    CHECK(!CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE_FOR, "ExReleaseResourceForThreadLite")(&res, (ULONG_PTR)WK_OWNER_POINTER);
    CHECK(CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);
    /* A caller that holds nothing sets no pointer. */
    debugLines = 0;
    CALL(RES_SET_OWNER, "ExSetResourceOwnerPointer")(&res, WK_OWNER_POINTER);
    CALL(RES_SET_OWNER, "ExSetResourceOwnerPointer")(&res, NULL);
    CHECK(debugLines == 2 && CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite")(&res));
    CALL(RES_RELEASE, "ExReleaseResourceLite")(&res);

    /* ------------------------- ExConvertExclusiveToSharedLite (record 0040) */
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&cr) == STATUS_SUCCESS);
    {
        RES_RELEASE convert = CALL(RES_RELEASE, "ExConvertExclusiveToSharedLite");
        RES_ACQUIRE exclusive = CALL(RES_ACQUIRE, "ExAcquireResourceExclusiveLite");
        RES_ACQUIRE lite = CALL(RES_ACQUIRE, "ExAcquireResourceSharedLite");
        RES_TRY tryExclusive = CALL(RES_TRY, "ExTryToAcquireResourceExclusiveLite");
        RES_RELEASE release = CALL(RES_RELEASE, "ExReleaseResourceLite");
        RES_COUNT sharedWaiters = CALL(RES_COUNT, "ExGetSharedWaiterCount");
        RES_COUNT exclusiveWaiters = CALL(RES_COUNT, "ExGetExclusiveWaiterCount");
        RES_COUNT sharedHeld = CALL(RES_COUNT, "ExIsResourceAcquiredSharedLite");
        RES_IS_EXCLUSIVE isExclusive = CALL(RES_IS_EXCLUSIVE, "ExIsResourceAcquiredExclusiveLite");
        WAIT_MULTIPLE waitMany = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects");
        int k;

        /* A call without the exclusive hold changes nothing: on a free
         * resource, by a shared owner. */
        debugLines = 0;
        convert(&cr);
        CHECK(debugLines == 1 && tryExclusive(&cr));
        release(&cr);
        CHECK(lite(&cr, FALSE));
        convert(&cr);
        CHECK(debugLines == 2 && sharedHeld(&cr) == 1 && !isExclusive(&cr));
        release(&cr);

        /* A thread converts a hold of recursion 2 while an exclusive waiter
         * (1) and a shared waiter of each form (2 Lite, 3 StarveExclusive,
         * 4 WaitForExclusive) wait: the three are let in past the exclusive
         * waiter, the hold is shared with its count, and the converted
         * holder's wait for the three "in" events ends; the exclusive waiter
         * comes in only once every share is released. */
        resetCases();
        WkSchedCreateThread(converter, (PVOID)0, NULL);
        runPasses(2);
        CHECK(cheld[0] && cgot[0] == 2);
        convert(&cr);                                  /* by a caller that is not the owner */
        CHECK(debugLines == 3 && !tryExclusive(&cr));
        cform[1] = 3;
        WkSchedCreateThread(formTaker, (PVOID)1, NULL);
        runPasses(2);
        for (k = 2; k <= 4; ++k) {
            cform[k] = k - 2;
            WkSchedCreateThread(formTaker, (PVOID)(ULONG_PTR)k, NULL);
            runPasses(2);
        }
        CHECK(sharedWaiters(&cr) == 3 && exclusiveWaiters(&cr) == 1);
        CHECK(!cheld[1] && !cheld[2] && !cheld[3] && !cheld[4]);
        WvKeSetEvent(&cgate[0], 0, FALSE);
        runPasses(2);                                  /* the clock still: the event let them in */
        CHECK(!convExclusive && convShared == 2 && convWait == STATUS_SUCCESS);
        CHECK(cheld[2] && cheld[3] && cheld[4] && cgot[2] && cgot[3] && cgot[4] && !cheld[1]);
        CHECK(sharedWaiters(&cr) == 0 && exclusiveWaiters(&cr) == 1 && !tryExclusive(&cr));
        WvKeSetEvent(&cgate[0], 0, FALSE);
        runPasses(2);
        CHECK(!cheld[0] && !cheld[1]);
        for (k = 2; k <= 4; ++k) WvKeSetEvent(&cgate[k], 0, FALSE);
        runFor(30);
        CHECK(cheld[1] && ctakenAt[1] > ctakenAt[2] && ctakenAt[1] > ctakenAt[3] && ctakenAt[1] > ctakenAt[4]);
        WvKeSetEvent(&cgate[1], 0, FALSE);
        runPasses(2);
        CHECK(!cheld[1] && tryExclusive(&cr));
        release(&cr);

        /* Six waiting readers, more than the table's first four slots, and
         * an exclusive waiter, behind a caller outside the threads: it
         * converts, every reader is let in, nobody else comes in, and its
         * own wait for the six "in" events ends within its bound. */
        resetCases();
        CHECK(exclusive(&cr, FALSE));
        cform[1] = 3;
        WkSchedCreateThread(formTaker, (PVOID)1, NULL);
        runPasses(2);
        for (k = 2; k <= 7; ++k) WkSchedCreateThread(formTaker, (PVOID)(ULONG_PTR)k, NULL);
        runPasses(2);
        CHECK(sharedWaiters(&cr) == 6 && exclusiveWaiters(&cr) == 1);
        convert(&cr);
        CHECK(!isExclusive(&cr) && sharedHeld(&cr) == 1);
        CHECK(sharedWaiters(&cr) == 0 && !tryExclusive(&cr));
        CHECK(lite(&cr, FALSE) && sharedHeld(&cr) == 2);   /* its own request, granted past the waiter */
        release(&cr);
        {
            PVOID objects[6];
            LARGE_INTEGER bound;
            for (k = 0; k < 6; ++k) objects[k] = &cin[k + 2];
            bound.QuadPart = -10000000;
            autoClock = 1;
            CHECK(waitMany(6, objects, WaitAll, Executive, KernelMode, FALSE, &bound, NULL) == STATUS_SUCCESS);
            autoClock = 0;
        }
        for (k = 2; k <= 7; ++k) CHECK(cheld[k] && cgot[k]);
        CHECK(!cheld[1] && sharedHeld(&cr) == 1);
        release(&cr);
        runPasses(2);
        CHECK(!cheld[1]);
        for (k = 2; k <= 7; ++k) WvKeSetEvent(&cgate[k], 0, FALSE);
        runFor(30);
        CHECK(cheld[1] && ctakenAt[1] == 7);
        WvKeSetEvent(&cgate[1], 0, FALSE);
        runPasses(2);
        CHECK(!cheld[1] && tryExclusive(&cr));
        release(&cr);

        /* The converted holder releases at once, before any reader runs:
         * no exclusive request comes in ahead of the readers let in. */
        resetCases();
        CHECK(exclusive(&cr, FALSE));
        cform[1] = 3;
        WkSchedCreateThread(formTaker, (PVOID)1, NULL);
        runPasses(2);
        cform[2] = 0;
        cform[3] = 2;
        WkSchedCreateThread(formTaker, (PVOID)2, NULL);
        WkSchedCreateThread(formTaker, (PVOID)3, NULL);
        runPasses(2);
        CHECK(sharedWaiters(&cr) == 2 && exclusiveWaiters(&cr) == 1);
        convert(&cr);
        release(&cr);
        CHECK(!tryExclusive(&cr) && !lite(&cr, FALSE));
        runPasses(2);
        CHECK(cheld[2] && cheld[3] && !cheld[1] && ctakenAt[2] && ctakenAt[3]);
        WvKeSetEvent(&cgate[2], 0, FALSE);
        WvKeSetEvent(&cgate[3], 0, FALSE);
        runFor(30);
        CHECK(cheld[1] && ctakenAt[1] == 3);
        WvKeSetEvent(&cgate[1], 0, FALSE);
        runPasses(2);
        CHECK(!cheld[1] && tryExclusive(&cr));
        release(&cr);

        /* The pool refuses the growth a fourth reservation needs: that reader
         * is not counted, the conversion (the pool still refusing) lets in
         * the three counted readers and allocates nothing, and the fourth
         * comes in later at its bound, once the pool gives. */
        CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&cr) == STATUS_SUCCESS);
        CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&cr) == STATUS_SUCCESS);
        resetCases();
        CHECK(exclusive(&cr, FALSE));
        for (k = 2; k <= 4; ++k) WkSchedCreateThread(formTaker, (PVOID)(ULONG_PTR)k, NULL);
        runPasses(2);
        CHECK(sharedWaiters(&cr) == 3);
        WkSchedCreateThread(formTaker, (PVOID)5, NULL);
        {
            long before = blocksOut;
            failFrom = 0;
            allocations = 0;
            runPasses(2);
            CHECK(!cheld[5] && sharedWaiters(&cr) == 3 && blocksOut == before);
            convert(&cr);
            runPasses(2);
            CHECK(cheld[2] && cheld[3] && cheld[4] && !cheld[5] && blocksOut == before);
            CHECK(sharedHeld(&cr) == 1 && sharedWaiters(&cr) == 0);
            failFrom = -1;
        }
        runFor(30);
        CHECK(cheld[5] && cgot[5]);
        release(&cr);
        for (k = 2; k <= 5; ++k) WvKeSetEvent(&cgate[k], 0, FALSE);
        runPasses(2);
        for (k = 2; k <= 5; ++k) CHECK(!cheld[k]);
        CHECK(tryExclusive(&cr));
        release(&cr);

        /* The caller outside the threads holds a share and asks again in the
         * WaitForExclusive form behind an exclusive waiter: its request
         * reserves the slot of its hold. A DPC in a pass it drives moves the
         * hold to an owner pointer and releases it there; the reservation
         * stays, the exclusive waiter comes and goes, and the request is let
         * in by its reserved slot. */
        resetCases();
        CHECK(lite(&cr, TRUE));
        cform[1] = 3;
        WvKeSetEvent(&cgate[1], 0, FALSE);
        WkSchedCreateThread(formTaker, (PVOID)1, NULL);
        runPasses(2);
        CHECK(!cheld[1] && exclusiveWaiters(&cr) == 1);
        {
            KDPC dpc;
            BOOLEAN in;
            WvKeInitializeDpc(&dpc, pointerDpc, NULL);
            WvKeInsertQueueDpc(&dpc, NULL, NULL);
            autoClock = 1;
            in = CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&cr, TRUE);
            autoClock = 0;
            CHECK(in && pointerDpcRan == 2 && ctakenAt[1] == 1 && sharedHeld(&cr) == 1);
        }
        release(&cr);
        CHECK(sharedHeld(&cr) == 0 && tryExclusive(&cr));
        release(&cr);
        runPasses(2);

        /* The same, the DPC releasing the hold itself by the outside
         * callers' thread: the slot, still reserved, stays the owner's. */
        resetCases();
        pointerDpcRan = 0;
        CHECK(lite(&cr, TRUE));
        cform[1] = 3;
        WvKeSetEvent(&cgate[1], 0, FALSE);
        WkSchedCreateThread(formTaker, (PVOID)1, NULL);
        runPasses(2);
        CHECK(!cheld[1] && exclusiveWaiters(&cr) == 1);
        {
            KDPC dpc;
            BOOLEAN in;
            WvKeInitializeDpc(&dpc, releaseDpc, NULL);
            WvKeInsertQueueDpc(&dpc, NULL, NULL);
            autoClock = 1;
            in = CALL(RES_ACQUIRE, "ExAcquireSharedWaitForExclusive")(&cr, TRUE);
            autoClock = 0;
            CHECK(in && pointerDpcRan == 1 && ctakenAt[1] == 1 && sharedHeld(&cr) == 1);
        }
        release(&cr);
        CHECK(sharedHeld(&cr) == 0 && tryExclusive(&cr));
        release(&cr);
        runPasses(2);
    }
    CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&cr) == STATUS_SUCCESS);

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
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&res) == STATUS_SUCCESS);
    CHECK(allocations == 0);
    failFrom = -1;
    CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&res) == STATUS_SUCCESS);
    vmmVersion = 0x0403;
    reviewResources95();
    CHECK(CALL(RES_INIT, "ExInitializeResourceLite")(&res) == STATUS_SUCCESS);
    nativeThread = 2;
    CHECK(!WkSchedEntry(nativeResourceOwner, &res));
    nativeOwner = CALL(CURRENT_THREAD, "PsGetCurrentThread")();
    nativeThread = 3;
    CHECK(!WkSchedEntry(nativeResourceObserver, &res));
    CHECK(CALL(RES_INIT, "ExDeleteResourceLite")(&res) == STATUS_SUCCESS);
    nativeThread = 1;
    WkSchedDestroyThread(2);
    WkSchedDestroyThread(3);
    runFor(5);
    CHECK(blocksOut == baseline);

    referenceBeforeClose();
    if (failures) {
        printf("FAIL: %d of %d checks of the names beyond WDM 1.0\n", failures, checks);
        return 1;
    }
    printf("PASS: %d checks of the names beyond WDM 1.0 (design record 0025): KeRaiseIrql masking above "
           "DISPATCH_LEVEL and KeLowerIrql, ExInterlockedAddUlong, ExInterlockedFlushSList, events by handle "
           "unnamed, named, relative, opened and refused, waited on and set, their names gone with the last "
           "reference; executive resources: recursion, a shared owner granted while an exclusive waiter waits, "
           "the exclusive waiter woken at the release, waiter counts, a DPC refused, the owner table grown and "
           "a request it cannot take waiting, a caller outside the threads, reinitialize and delete; WDM 1.20's "
           "StarveExclusive past an exclusive waiter and WaitForExclusive behind one (an owner's own request "
           "too), ExReleaseResourceForThreadLite by the current thread and by an owner pointer that "
           "ExSetResourceOwnerPointer gave the hold; WDM 1.20's ExConvertExclusiveToSharedLite (record 0040): "
           "shared waiters of each form let in past an exclusive waiter, the recursion carried, six readers past "
           "the table's first four slots, a converted holder that waits for its readers, one that releases at "
           "once, a reader the pool could not give a slot not counted and coming in later with nothing "
           "allocated at the conversion, a reservation kept under an owner pointer, calls without the hold "
           "refused; nothing leaked, under a 60 s bound.\n", checks);
    return 0;
}
