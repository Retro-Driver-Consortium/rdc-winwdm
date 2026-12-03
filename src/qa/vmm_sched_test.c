/* Host test of the stage-2 scheduler (src/kernel/vxd_sched.c; design record
 * 0004, section 3.2): WINWDM threads on host stacks (ucontext), a manual
 * clock, and a stand-in for every platform and object function it calls.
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
static int passRequests, masked, maskDepth;
static ULONG armedMs;
static long blocksOut;

ULONG WkPlatMilliseconds(VOID) { return clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID) { ++passRequests; }
VOID WkPlatArmTimer(ULONG ms) { armedMs = ms; }
ULONG WkPlatDisable(VOID) { ULONG t = (ULONG)masked; masked = 1; ++maskDepth; return t; }
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
VOID WkPlatRestore(ULONG t) { masked = (int)t; }
VOID WkPlatDebug(PCSTR text) { (void)text; }

typedef struct { ucontext_t uc; void *stack; } CONTEXT_;
static long contextsOut;
static int contextFail, poolFail;
static ULONG_PTR vmmThread = 1;
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID))
{
    CONTEXT_ *c;
    if (contextFail && !--contextFail) return NULL;
    CHECK(!bytes || bytes == 16 * 1024);
    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    ++contextsOut;
    if (bytes) {
        /* The host's own calls need more than the 16 KB a VxD thread gets. */
        c->stack = malloc(bytes + 65536);
        getcontext(&c->uc);
        c->uc.uc_stack.ss_sp = c->stack;
        c->uc.uc_stack.ss_size = bytes + 65536;
        c->uc.uc_link = NULL;
        makecontext(&c->uc, entry, 0);
    }
    return c;
}
ULONG_PTR WkPlatCurrentThread(VOID) { return vmmThread; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; --contextsOut; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

PVOID WkPoolAllocate(SIZE_T n) { if (poolFail) { --poolFail; return NULL; } ++blocksOut; return calloc(1, n); }
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } }

/* --------------------------------------------------- objects and handles */

typedef struct { LONG refs; void (*remove)(PVOID); long long pad; } HEAD;
static long objectsOut;
PVOID WkObjectCreate(ULONG bytes, UCHAR kind, VOID (*remove)(PVOID))
{
    HEAD *h = calloc(1, sizeof(HEAD) + bytes);
    (void)kind;
    h->refs = 1;
    h->remove = remove;
    ++objectsOut;
    return h + 1;
}
VOID WkObjectReference(PVOID body) { ((HEAD *)body - 1)->refs++; }
VOID WkObjectDereference(PVOID body)
{
    HEAD *h = (HEAD *)body - 1;
    if (--h->refs == 0) { if (h->remove) h->remove(body); free(h); --objectsOut; }
}
static ULONG_PTR handles[64];
static int failHandleCreate;      /* test hook: the next handle allocation fails */
HANDLE WkHandleCreate(UCHAR kind, ULONG_PTR value)
{
    int i;
    (void)kind;
    if (failHandleCreate) { failHandleCreate = 0; return NULL; }
    for (i = 0; i < 64; ++i) if (!handles[i]) { handles[i] = value; return (HANDLE)(ULONG_PTR)((i + 1) * 4); }
    return NULL;
}
BOOLEAN WkHandleLookup(HANDLE h, UCHAR kind, ULONG_PTR *value)
{
    ULONG_PTR i = (ULONG_PTR)h / 4 - 1;
    (void)kind;
    if (i >= 64 || !handles[i]) return FALSE;
    *value = handles[i];
    return TRUE;
}
static void closeHandle(HANDLE h)
{
    ULONG_PTR i = (ULONG_PTR)h / 4 - 1;
    WkObjectDereference((PVOID)handles[i]);
    handles[i] = 0;
}

/* ------------------------------------------------- reaching the exports */

static PVOID find(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkSchedExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: export %s missing\n", name);
    exit(1);
}
#define CALL(type, name) ((type)find(name))

typedef BOOLEAN (*SET_TIMER)(PKTIMER, LARGE_INTEGER, PKDPC);
typedef VOID (*INIT_TIMER)(PKTIMER);
typedef NTSTATUS (*DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (*CREATE_THREAD)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
typedef NTSTATUS (*TERMINATE)(NTSTATUS);
typedef NTSTATUS (*WAIT_MULTIPLE)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
typedef VOID (*INIT_SEM)(PRKSEMAPHORE, LONG, LONG);
typedef LONG (*RELEASE_SEM)(PRKSEMAPHORE, KPRIORITY, LONG, BOOLEAN);
typedef VOID (*INIT_MUTEX)(PRKMUTEX, ULONG);
typedef LONG (*RELEASE_MUTEX)(PRKMUTEX, BOOLEAN);
typedef VOID (*FAST)(PFAST_MUTEX);
typedef BOOLEAN (*CANCEL_TIMER)(PKTIMER);
typedef VOID (*QUERY_TIME)(PLARGE_INTEGER);
typedef ULONGLONG (*INTERRUPT_TIME)(VOID);
typedef PVOID (*IO_ALLOC_WORK)(PDEVICE_OBJECT);
typedef VOID (*IO_QUEUE_WORK)(PVOID, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID);
typedef VOID (*IO_FREE_WORK)(PVOID);
typedef KIRQL (*ACQUIRE)(PKSPIN_LOCK);
typedef VOID (*RELEASE)(PKSPIN_LOCK, KIRQL);
typedef BOOLEAN (*REMOVE_DPC)(PRKDPC);
typedef NTSTATUS (*ZWAIT)(HANDLE, BOOLEAN, PLARGE_INTEGER);

typedef VOID (NTAPI *SET_DPC_TARGET)(PRKDPC, CCHAR);
typedef VOID (NTAPI *SET_DPC_IMPORTANCE)(PRKDPC, KDPC_IMPORTANCE);

static unsigned probeRemoveCalls, probeMissedRemove, probeFailures, probeCallbacks;
static SET_DPC_TARGET probeTarget;
static PDRIVER_OBJECT probeDriver;
static DEVICE_OBJECT probeDevice;
static BOOLEAN probeCreateFails;

static NTSTATUS probeCreate(PDRIVER_OBJECT driver, ULONG bytes, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    (void)name; (void)type; (void)characteristics; (void)exclusive;
    CHECK(WkIrql == PASSIVE_LEVEL && !driver->DeviceObject);
    if (probeCreateFails) return STATUS_INSUFFICIENT_RESOURCES;
    probeDevice.DeviceExtension = calloc(1, bytes);
    if (!probeDevice.DeviceExtension) return STATUS_INSUFFICIENT_RESOURCES;
    probeDriver = driver;
    *device = driver->DeviceObject = &probeDevice;
    return STATUS_SUCCESS;
}

static VOID probeDelete(PDEVICE_OBJECT device)
{
    CHECK(WkIrql == PASSIVE_LEVEL && probeDriver->DeviceObject == device);
    free(device->DeviceExtension);
    device->DeviceExtension = NULL;
    probeDriver->DeviceObject = NULL;
}

static BOOLEAN probeRemove(PRKDPC dpc)
{
    CHECK(WkIrql == DISPATCH_LEVEL);
    if (++probeRemoveCalls == probeMissedRemove) return FALSE;
    return WvKeRemoveQueueDpc(dpc);
}

static VOID probePrint(const char *format, ...)
{
    char message[128];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (strstr(message, "callback ran")) ++probeCallbacks;
    else if (strstr(message, "failures=1")) ++probeFailures;
    else CHECK(strstr(message, "failures=0") != NULL);
}

typedef ULONG_PTR KAFFINITY;
#define DriverEntry dpcProbeEntry
#define FILE_DEVICE_UNKNOWN 0x22
#define IoCreateDevice probeCreate
#define IoDeleteDevice probeDelete
#define KeQueryActiveProcessors() ((KAFFINITY)1)
#define KeInitializeDpc WvKeInitializeDpc
#define KeInsertQueueDpc WvKeInsertQueueDpc
#define KeRemoveQueueDpc probeRemove
#define KeSetTargetProcessorDpc probeTarget
#define KeSetImportanceDpc CALL(SET_DPC_IMPORTANCE, "KeSetImportanceDpc")
#define KeRaiseIrqlToDpcLevel() WvKfRaiseIrql(DISPATCH_LEVEL)
#define KeLowerIrql WvKfLowerIrql
#define DbgPrint probePrint
#include "wwxpdpc.c"
#undef DriverEntry
#undef FILE_DEVICE_UNKNOWN
#undef IoCreateDevice
#undef IoDeleteDevice
#undef KeQueryActiveProcessors
#undef KeInitializeDpc
#undef KeInsertQueueDpc
#undef KeRemoveQueueDpc
#undef KeSetTargetProcessorDpc
#undef KeSetImportanceDpc
#undef KeRaiseIrqlToDpcLevel
#undef KeLowerIrql
#undef DbgPrint

static void runPasses(int n) { while (n--) WkSchedPass(); }
static void runFor(ULONG ms)
{
    ULONG end = clockMs + ms;
    while (clockMs < end) { WkSchedPass(); ++clockMs; }
    WkSchedPass();
}

/* -------------------------------------------------------------- the cases */

static int order[32], orderCount;
static void note(int v) { if (orderCount < 32) order[orderCount++] = v; }

static ULONG_PTR gatewayLow, gatewayHigh;
static int stackSeen;
static void checkStack(void)
{
    ULONG_PTR low, high, local;
    ((VOID (*)(ULONG_PTR *, ULONG_PTR *))find("IoGetStackLimits"))(&low, &high);
    local = (ULONG_PTR)&low;
    CHECK(low < local && local < high);
    CHECK((PVOID)high == ((PVOID (*)(VOID))find("IoGetInitialStack"))());
    ++stackSeen;
}
static ULONG nestedGateway(PVOID unused)
{
    ULONG_PTR low, high;
    (void)unused;
    checkStack();
    ((VOID (*)(ULONG_PTR *, ULONG_PTR *))find("IoGetStackLimits"))(&low, &high);
    CHECK(low == gatewayLow && high == gatewayHigh);
    return 17;
}
static ULONG secondGateway(PVOID unused)
{
    ULONG_PTR low, high;
    (void)unused;
    checkStack();
    ((VOID (*)(ULONG_PTR *, ULONG_PTR *))find("IoGetStackLimits"))(&low, &high);
    CHECK(high <= gatewayLow || low >= gatewayHigh);
    WkSchedDestroyThread(2);           /* active: must not release this stack */
    checkStack();
    return 29;
}
static ucontext_t suspendedVmm, anotherVmm;
static VOID secondVmmCaller(VOID)
{
    vmmThread = 2;
    CHECK(WkSchedEntry(secondGateway, NULL) == 29);
    vmmThread = 1;
}
static ULONG firstGateway(PVOID unused)
{
    long before = contextsOut;
    PVOID otherStack = malloc(65536);
    (void)unused;
    checkStack();
    ((VOID (*)(ULONG_PTR *, ULONG_PTR *))find("IoGetStackLimits"))(&gatewayLow, &gatewayHigh);
    CHECK(WkSchedEntry(nestedGateway, NULL) == 17 && contextsOut == before);
    /* While the first VMM caller is suspended, a second enters, keeps a
     * distinct context, returns, and leaves the first caller's frame live. */
    getcontext(&anotherVmm);
    anotherVmm.uc_stack.ss_sp = otherStack;
    anotherVmm.uc_stack.ss_size = 65536;
    anotherVmm.uc_link = &suspendedVmm;
    makecontext(&anotherVmm, secondVmmCaller, 0);
    swapcontext(&suspendedVmm, &anotherVmm);
    free(otherStack);
    checkStack();
    return 41;
}
/* A WINWDM thread's VMM thread blocks inside the pass (a VMM semaphore)
 * and another VMM thread enters: its answer is its own entry's stack, not
 * the thread the pass left current. */
static ucontext_t passSuspended, otherInPass;
static ULONG inPassGateway(PVOID unused)
{
    PVOID event = (PVOID)1;
    (void)unused;
    checkStack();
    /* The pass's VMM thread is suspended in a WINWDM thread; this gateway
     * caller is another VMM thread, so a shutdown request is refused and the
     * suspended thread is not registered (record 0040, 3.7). */
    CHECK(((NTSTATUS (*)(PVOID *))find("PoRequestShutdownEvent"))(&event) == STATUS_INVALID_PARAMETER && event == NULL);
    return 5;
}
static VOID otherDuringPass(VOID)
{
    vmmThread = 3;
    CHECK(WkSchedEntry(inPassGateway, NULL) == 5);
    vmmThread = 1;
}
static VOID stackThread(PVOID unused)
{
    PVOID otherStack = malloc(65536);
    (void)unused;
    checkStack();
    getcontext(&otherInPass);
    otherInPass.uc_stack.ss_sp = otherStack;
    otherInPass.uc_stack.ss_size = 65536;
    otherInPass.uc_link = &passSuspended;
    makecontext(&otherInPass, otherDuringPass, 0);
    swapcontext(&passSuspended, &otherInPass);
    free(otherStack);
    checkStack();
}
static VOID stackDpc(PKDPC dpc, PVOID c, PVOID a, PVOID b)
{
    (void)dpc; (void)c; (void)a; (void)b;
    checkStack();
}

static VOID dpcRoutine(PKDPC dpc, PVOID ctx, PVOID a1, PVOID a2)
{
    (void)dpc; (void)a2;
    CHECK(WkIrql == DISPATCH_LEVEL);
    note((int)(ULONG_PTR)ctx);
    (void)a1;
}

typedef VOID (NTAPI *FLUSH_DPCS)(VOID);
static FLUSH_DPCS flushDpcs;
static KDPC flushFirst, flushLast, flushCancelled, flushLater;
static int flushDone, flushLateDone, flushLatePassRequests;

static int same(const char *a, const char *b) { return !strcmp(a, b); }

static VOID NTAPI flushRoutine(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)context; (void)a1; (void)a2;
    CHECK(WkIrql == DISPATCH_LEVEL && !masked);
    if (dpc == &flushFirst) {
        CHECK(WvKeRemoveQueueDpc(&flushCancelled));
        CHECK(WvKeInsertQueueDpc(&flushLater, NULL, NULL));
        WkSchedPass();                 /* no nested dispatcher during the drain */
        flushDpcs();                   /* dispatch-level invocation is refused */
        CHECK(!flushDone && !flushLateDone && WkIrql == DISPATCH_LEVEL);
        flushLatePassRequests = passRequests;
    } else if (dpc == &flushLast) {
        flushDone = 1;
    } else {
        CHECK(dpc == &flushLater && flushDone);
        flushLateDone = 1;
    }
}

static ULONG flushGateway(PVOID unused)
{
    (void)unused;
    flushDpcs();
    CHECK(flushDone);
    CHECK(passRequests == flushLatePassRequests + 1);
    CHECK(!flushLateDone && WkIrql == PASSIVE_LEVEL && !masked);
    return 0;
}

static VOID NTAPI flushThread(PVOID unused)
{
    (void)unused;
    flushDone = 0;
    CHECK(WvKeInsertQueueDpc(&flushLast, NULL, NULL));
    flushDpcs();
    CHECK(flushDone && WkIrql == PASSIVE_LEVEL);
}

static VOID flushCases(VOID)
{
    const char *name = "KeFlushQueuedDpcs";
    CHECK(!WkVxdXpDpcLookup(0x0400, FALSE, FALSE, name, same));
    CHECK(!WkVxdXpDpcLookup(0x0400, TRUE, TRUE, name, same));
    CHECK(!WkVxdXpDpcLookup(0x030a, FALSE, TRUE, name, same));
    flushDpcs = (FLUSH_DPCS)WkVxdXpDpcLookup(0x0400, FALSE, TRUE, name, same);
    CHECK(flushDpcs != NULL);
    if (!flushDpcs) return;
    flushDpcs();                       /* empty queue */
    WvKeInitializeDpc(&flushLast, flushRoutine, NULL);
    flushLast.Importance = LowImportance;
    CHECK(WvKeInsertQueueDpc(&flushLast, NULL, NULL));
    flushDpcs();                       /* no normal pass or tick requested yet */
    CHECK(flushDone && WkIrql == PASSIVE_LEVEL);
    CHECK(!WvKeRemoveQueueDpc(&flushLast));
    flushDone = 0;
    WvKeInitializeDpc(&flushFirst, flushRoutine, NULL);
    WvKeInitializeDpc(&flushLast, flushRoutine, NULL);
    WvKeInitializeDpc(&flushCancelled, flushRoutine, NULL);
    WvKeInitializeDpc(&flushLater, flushRoutine, NULL);
    flushLater.Importance = HighImportance;
    CHECK(WvKeInsertQueueDpc(&flushFirst, NULL, NULL));
    CHECK(WvKeInsertQueueDpc(&flushCancelled, NULL, NULL));
    CHECK(WvKeInsertQueueDpc(&flushLast, NULL, NULL));
    CHECK(WkSchedEntry(flushGateway, NULL) == 0);
    CHECK(!WvKeRemoveQueueDpc(&flushCancelled) && !WvKeRemoveQueueDpc(&flushLast));
    WkSchedPass();
    CHECK(flushLateDone && WkIrql == PASSIVE_LEVEL);
    WkSchedDestroyThread(vmmThread);
    CHECK(NT_SUCCESS(WkSchedCreateThread(flushThread, NULL, NULL)));
    WkSchedPass();
    CHECK(flushDone && WkIrql == PASSIVE_LEVEL);

    /* A raised caller can pump the normal pass outside the drain. */
    flushDone = 0;
    WkIrql = DISPATCH_LEVEL;
    CHECK(WvKeInsertQueueDpc(&flushLast, NULL, NULL));
    WkSchedPass();
    CHECK(flushDone && WkIrql == PASSIVE_LEVEL);
}

/* KeQueryRuntimeThread's cases: the thread moves the test's clock itself
 * while it runs. */
static KEVENT runGate;
static ULONG runSeen[3] = { 99, 99, 99 }, runUser = 99;
static VOID runner(PVOID ctx)
{
    typedef ULONG (*RUNTIME)(PKTHREAD, PULONG);
    typedef PKTHREAD (*CURRENT)(VOID);
    RUNTIME runtime = (RUNTIME)find("KeQueryRuntimeThread");
    PKTHREAD me = ((CURRENT)find("KeGetCurrentThread"))();
    (void)ctx;
    runSeen[0] = runtime(me, &runUser);
    clockMs += 50;
    runSeen[1] = runtime(me, NULL);
    WvKeWaitForSingleObject(&runGate, Executive, KernelMode, FALSE, NULL);
    clockMs += 25;
    runSeen[2] = runtime(me, NULL);
}
static VOID slowDpc(PKDPC dpc, PVOID ctx, PVOID a1, PVOID a2)
{
    (void)dpc; (void)ctx; (void)a1; (void)a2;
    clockMs += 30;
}
static VOID slowThread(PVOID ctx)
{
    (void)ctx;
    clockMs += 40;
}

static KEVENT ev, sync, done;
static KTIMER timer;
static NTSTATUS waitResult;
static ULONG wokeAt;

static VOID waiter(PVOID ctx)
{
    LARGE_INTEGER t;
    (void)ctx;
    CHECK(WkSchedInThread());
    CHECK(WkIrql == PASSIVE_LEVEL);
    waitResult = WvKeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
    wokeAt = clockMs;
    t.QuadPart = -50 * 10000;          /* 50 ms */
    waitResult |= WvKeWaitForSingleObject(&sync, Executive, KernelMode, FALSE, &t) == STATUS_TIMEOUT ? 0 : 0x10;
    note(100);
    WvKeSetEvent(&done, 0, FALSE);
}

static int syncWakes;
static VOID syncWaiter(PVOID ctx)
{
    (void)ctx;
    WvKeWaitForSingleObject(&sync, Executive, KernelMode, FALSE, NULL);
    ++syncWakes;
}

static VOID sleeper(PVOID ctx)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)(ULONG_PTR)ctx * 10000;
    CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
    note((int)(ULONG_PTR)ctx);
}

static KSEMAPHORE sem;
static int semTaken;
static VOID semWaiter(PVOID ctx)
{
    (void)ctx;
    WvKeWaitForSingleObject(&sem, Executive, KernelMode, FALSE, NULL);
    ++semTaken;
}

static KMUTEX mutex;
static int inside, maxInside, mutexRounds;
static VOID mutexUser(PVOID ctx)
{
    int i;
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    (void)ctx;
    for (i = 0; i < 3; ++i) {
        WvKeWaitForSingleObject(&mutex, Executive, KernelMode, FALSE, NULL);
        WvKeWaitForSingleObject(&mutex, Executive, KernelMode, FALSE, NULL);   /* recursive */
        ++inside; if (inside > maxInside) maxInside = inside;
        CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &zero);
        --inside;
        CALL(RELEASE_MUTEX, "KeReleaseMutex")(&mutex, FALSE);
        CALL(RELEASE_MUTEX, "KeReleaseMutex")(&mutex, FALSE);
        ++mutexRounds;
    }
}

static FAST_MUTEX fast;
static int fastInside, fastMax, fastRounds;
static VOID fastUser(PVOID ctx)
{
    int i;
    LARGE_INTEGER t;
    t.QuadPart = -10000;
    (void)ctx;
    for (i = 0; i < 4; ++i) {
        CALL(FAST, "ExAcquireFastMutex")(&fast);
        CHECK(WkIrql == APC_LEVEL);
        ++fastInside; if (fastInside > fastMax) fastMax = fastInside;
        /* A wait while holding it (allowed at APC_LEVEL for the unsafe form
         * only); here: give the others a chance through the clock. */
        WkIrql = PASSIVE_LEVEL;
        CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
        WkIrql = APC_LEVEL;
        --fastInside;
        CALL(FAST, "ExReleaseFastMutex")(&fast);
        ++fastRounds;
    }
}

static KEVENT a, b;
static NTSTATUS multiAny, multiAll;
static VOID multiWaiter(PVOID ctx)
{
    PVOID objs[2];
    (void)ctx;
    objs[0] = &a; objs[1] = &b;
    multiAny = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(2, objs, WaitAny, Executive, KernelMode, FALSE, NULL, NULL);
    multiAll = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(2, objs, WaitAll, Executive, KernelMode, FALSE, NULL, NULL);
}

static KEVENT zeroed;
static NTSTATUS zeroedStatus;
static VOID zeroedWaiter(PVOID ctx)
{
    (void)ctx;
    zeroedStatus = WvKeWaitForSingleObject(&zeroed, Executive, KernelMode, FALSE, NULL);
}

static KEVENT zeroedGood;
static NTSTATUS zeroedMultiStatus;
static ULONG zeroedMultiCount;
static KEVENT zeroedMany[5];
static VOID zeroedMultiWaiter(PVOID ctx)
{
    PVOID objects[5];
    ULONG i;
    (void)ctx;
    objects[0] = &zeroedGood;
    for (i = 1; i < 5; ++i) objects[i] = &zeroedMany[i];
    objects[1] = &zeroed;
    zeroedMultiStatus = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(zeroedMultiCount, objects, WaitAny, Executive,
        KernelMode, FALSE, NULL, NULL);
}

static int terminated;
typedef PVOID (NTAPI *IDENTITY)(VOID);
typedef HANDLE (NTAPI *IDENTIFIER)(VOID);
static PVOID endingIdentity;

static VOID ender(PVOID ctx)
{
    PCLIENT_ID client = ctx;
    HANDLE id = CALL(IDENTIFIER, "PsGetCurrentThreadId")();
    endingIdentity = CALL(IDENTITY, "PsGetCurrentThread")();
    CHECK(endingIdentity == WkSchedSelf());
    CHECK(id && id == client->UniqueThread && id != endingIdentity);
    CHECK(CALL(IDENTIFIER, "PsGetCurrentProcessId")() == client->UniqueProcess);
    terminated = 1;
    CALL(TERMINATE, "PsTerminateSystemThread")(STATUS_SUCCESS);
    terminated = 2;                    /* never reached */
}

static int workRan, ioWorkRan;
static VOID workRoutine(PVOID p) { CHECK(WkSchedInThread()); workRan += (int)(ULONG_PTR)p; }
static VOID ioWorkRoutine(PDEVICE_OBJECT d, PVOID p) { (void)d; ioWorkRan += (int)(ULONG_PTR)p; }

int main(void)
{
    KDPC d1, d2, d3, td;
    LARGE_INTEGER due;
    PVOID thread = NULL;
    HANDLE h, outsideId;
    CLIENT_ID client, nextClient;
    LONG prev;

    /* Each dispatch-stack allocation's failure leaves the scheduler down. */
    contextFail = 1;
    CHECK(!WkSchedInitialize());
    contextFail = 2;
    CHECK(!WkSchedInitialize());
    contextFail = 0;
    CHECK(contextsOut == 0);
    CHECK(WkSchedInitialize());
    WkSchedPass();                     /* the work thread parks */

    /* A low DPC waits for the next scheduler tick unless another source
     * requests a pass first. Unsupported targets preserve the old value. */
    {
        SET_DPC_TARGET target = (SET_DPC_TARGET)
            WkVxdXpDpcLookup(0x0400, FALSE, FALSE, "KeSetTargetProcessorDpc", same);
        int before = passRequests;
        WvKeInitializeDpc(&d1, dpcRoutine, (PVOID)9);
        d1.Number = 7;
        CHECK(target != NULL);
        if (target) {
            target(&d1, 1);
            CHECK(d1.Number == 7);
            target(&d1, 0);
            CHECK(d1.Number == 0);
        }
        CHECK((SET_DPC_TARGET)WkVxdXpDpcLookup(0x0400, FALSE, TRUE,
            "KeSetTargetProcessorDpc", same) == target);
        CHECK(!WkVxdXpDpcLookup(0x0400, TRUE, FALSE, "KeSetTargetProcessorDpc", same));
        CHECK(!WkVxdXpDpcLookup(0x040a, FALSE, FALSE, "KeSetTargetProcessorDpc", same));
        CALL(SET_DPC_IMPORTANCE, "KeSetImportanceDpc")(&d1, LowImportance);
        CHECK(WvKeInsertQueueDpc(&d1, NULL, NULL));
        CHECK(passRequests == before);
        masked = 1;
        WkSchedTick();
        CHECK(masked == 1);
        masked = 0;
        CHECK(passRequests == before + 1);
        WkSchedPass();
        CHECK(orderCount == 1 && order[0] == 9);
        orderCount = 0;
        if (target) {
            DRIVER_OBJECT driver = { 0 };
            probeTarget = target;
            CHECK(dpcProbeEntry(&driver, NULL) == STATUS_SUCCESS);
            WkSchedPass();
            CHECK(!driver.DeviceObject && probeRemoveCalls == 3 && probeFailures == 0 && probeCallbacks == 0);
            probeRemoveCalls = 0;
            probeCreateFails = TRUE;
            CHECK(dpcProbeEntry(&driver, NULL) == STATUS_UNSUCCESSFUL);
            CHECK(!driver.DeviceObject && probeRemoveCalls == 0 && probeFailures == 1);
            probeCreateFails = FALSE;
            probeMissedRemove = 1;
            CHECK(dpcProbeEntry(&driver, NULL) == STATUS_SUCCESS);
            CHECK(driver.DeviceObject == &probeDevice && probeRemoveCalls == 3 &&
                  probeFailures == 2 && WkIrql == PASSIVE_LEVEL);
            WkSchedPass();
            CHECK(probeCallbacks == 1);
            if (driver.DeviceObject) probeDelete(driver.DeviceObject);
        }
    }

    {
        VOID (NTAPI *acquire)(PKSPIN_LOCK, PKIRQL) = (VOID (NTAPI *)(PKSPIN_LOCK, PKIRQL))
            WkVxdXpDpcLookup(0x0400, TRUE, FALSE, "KeAcquireSpinLock", same);
        VOID (NTAPI *release)(PKSPIN_LOCK, KIRQL) = (VOID (NTAPI *)(PKSPIN_LOCK, KIRQL))
            WkVxdXpDpcLookup(0x0400, TRUE, FALSE, "KeReleaseSpinLock", same);
        LONG (FASTCALL *decrement)(PLONG) = (LONG (FASTCALL *)(PLONG))
            WkVxdXpDpcLookup(0x0400, FALSE, FALSE, "Exfi386InterlockedDecrementLong", same);
        KSPIN_LOCK lock = 0;
        KIRQL old = 0xff;
        LONG value = 2;
        CHECK(acquire && release && decrement);
        if (acquire && release && decrement) {
            acquire(&lock, &old);
            CHECK(old == PASSIVE_LEVEL && WkIrql == DISPATCH_LEVEL && lock == 0);
            release(&lock, old);
            CHECK(WkIrql == PASSIVE_LEVEL);
            CHECK(decrement(&value) == 0 && value == 1);
            CHECK(decrement(&value) == 0x4000 && value == 0);
            CHECK(decrement(&value) == 0x8000 && value == -1);
            value = (-2147483647L - 1);
            CHECK(decrement(&value) == 0 && value == 2147483647L);
        }
    }

    /* DPCs: order, once-only queueing, importance, removal. */
    WvKeInitializeDpc(&d1, dpcRoutine, (PVOID)1);
    WvKeInitializeDpc(&d2, dpcRoutine, (PVOID)2);
    WvKeInitializeDpc(&d3, dpcRoutine, (PVOID)3);
    CALL(SET_DPC_IMPORTANCE, "KeSetImportanceDpc")(&d3, HighImportance);
    CHECK(WvKeInsertQueueDpc(&d1, NULL, NULL));
    CHECK(!WvKeInsertQueueDpc(&d1, NULL, NULL));
    CHECK(WvKeInsertQueueDpc(&d2, NULL, NULL));
    CHECK(WvKeInsertQueueDpc(&d3, NULL, NULL));
    CHECK(CALL(REMOVE_DPC, "KeRemoveQueueDpc")(&d2));
    CHECK(!CALL(REMOVE_DPC, "KeRemoveQueueDpc")(&d2));
    WkSchedPass();
    CHECK(orderCount == 2 && order[0] == 3 && order[1] == 1);
    CHECK(WkIrql == PASSIVE_LEVEL);
    orderCount = 0;

    flushCases();

    /* Timers: relative, ordering, cancel, periodic, absolute, signal state. */
    CALL(INIT_TIMER, "KeInitializeTimer")(&timer);
    WvKeInitializeDpc(&td, dpcRoutine, (PVOID)7);
    due.QuadPart = -30 * 10000;
    CHECK(!CALL(SET_TIMER, "KeSetTimer")(&timer, due, &td));
    WkSchedPass();
    CHECK(armedMs >= 1 && armedMs <= 31);
    runFor(29);
    CHECK(orderCount == 0);
    runFor(2);
    CHECK(orderCount == 1 && order[0] == 7);
    CHECK(((BOOLEAN (*)(PKTIMER))find("KeReadStateTimer"))(&timer));
    due.QuadPart = -10 * 10000;
    CALL(SET_TIMER, "KeSetTimer")(&timer, due, &td);
    CHECK(CALL(CANCEL_TIMER, "KeCancelTimer")(&timer));
    CHECK(!CALL(CANCEL_TIMER, "KeCancelTimer")(&timer));
    runFor(20);
    CHECK(orderCount == 1);
    {
        typedef BOOLEAN (*SET_EX)(PKTIMER, LARGE_INTEGER, LONG, PKDPC);
        due.QuadPart = -5 * 10000;
        CALL(SET_EX, "KeSetTimerEx")(&timer, due, 10, &td);
        runFor(36);                    /* 5, 15, 25, 35 */
        CHECK(orderCount == 5);
        CALL(CANCEL_TIMER, "KeCancelTimer")(&timer);
    }
    {
        LARGE_INTEGER now;
        CALL(QUERY_TIME, "KeQuerySystemTime")(&now);
        due.QuadPart = now.QuadPart + 20 * 10000;   /* absolute */
        orderCount = 0;
        CALL(SET_TIMER, "KeSetTimer")(&timer, due, &td);
        runFor(19);
        CHECK(orderCount == 0);
        runFor(2);
        CHECK(orderCount == 1);
        CHECK(CALL(INTERRUPT_TIME, "KeQueryInterruptTime")() == (ULONGLONG)clockMs * 10000);
    }
    orderCount = 0;

    /* Events and timeouts in a WINWDM thread. */
    WvKeInitializeEvent(&ev, NotificationEvent, FALSE);
    WvKeInitializeEvent(&sync, SynchronizationEvent, FALSE);
    WvKeInitializeEvent(&done, NotificationEvent, FALSE);
    CHECK(NT_SUCCESS(WkSchedCreateThread(waiter, NULL, NULL)));
    runFor(5);
    CHECK(wokeAt == 0);
    prev = WvKeSetEvent(&ev, 0, FALSE);
    CHECK(prev == 0);
    WkSchedPass();
    CHECK(wokeAt == clockMs);
    CHECK(waitResult == STATUS_SUCCESS);
    runFor(49);
    CHECK(done.Header.SignalState == 0);
    runFor(2);
    CHECK(done.Header.SignalState == 1);
    CHECK(orderCount == 1 && order[0] == 100);
    orderCount = 0;

    /* A synchronization pulse wakes one queued waiter and preserves
     * the prior-state return while clearing the event for future waits. */
    {
        LONG (*pulse)(PRKEVENT, KPRIORITY, BOOLEAN) =
            (LONG (*)(PRKEVENT, KPRIORITY, BOOLEAN))find("KePulseEvent");
        CHECK(NT_SUCCESS(WkSchedCreateThread(syncWaiter, NULL, NULL)));
        WkSchedPass();
        CHECK(pulse(&sync, 0, FALSE) == 0);
        WkSchedPass();
        CHECK(syncWakes == 1 && sync.Header.SignalState == 0);
        CHECK(WvKeSetEvent(&sync, 0, FALSE) == 0);
        CHECK(pulse(&sync, 0, FALSE) == 1 && sync.Header.SignalState == 0);
        syncWakes = 0;
    }

    /* A synchronization event wakes one waiter per set. */
    CHECK(NT_SUCCESS(WkSchedCreateThread(syncWaiter, NULL, NULL)));
    CHECK(NT_SUCCESS(WkSchedCreateThread(syncWaiter, NULL, NULL)));
    WkSchedPass();
    WvKeSetEvent(&sync, 0, FALSE);
    WkSchedPass();
    CHECK(syncWakes == 1 && sync.Header.SignalState == 0);
    WvKeSetEvent(&sync, 0, FALSE);
    WkSchedPass();
    CHECK(syncWakes == 2 && sync.Header.SignalState == 0);
    WvKeSetEvent(&sync, 0, FALSE);
    CHECK(sync.Header.SignalState == 1);
    /* Outside a thread, a signalled synchronization event is taken. */
    CHECK(WvKeWaitForSingleObject(&sync, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(sync.Header.SignalState == 0);
    due.QuadPart = 0;
    CHECK(WvKeWaitForSingleObject(&sync, Executive, KernelMode, FALSE, &due) == STATUS_TIMEOUT);

    /* Sleepers wake in deadline order. */
    WkSchedCreateThread(sleeper, (PVOID)30, NULL);
    WkSchedCreateThread(sleeper, (PVOID)10, NULL);
    WkSchedCreateThread(sleeper, (PVOID)20, NULL);
    runFor(40);
    CHECK(orderCount == 3 && order[0] == 10 && order[1] == 20 && order[2] == 30);
    orderCount = 0;

    /* Semaphores. */
    CALL(INIT_SEM, "KeInitializeSemaphore")(&sem, 1, 3);
    WkSchedCreateThread(semWaiter, NULL, NULL);
    WkSchedCreateThread(semWaiter, NULL, NULL);
    WkSchedCreateThread(semWaiter, NULL, NULL);
    WkSchedPass();
    CHECK(semTaken == 1);
    CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, 2, FALSE) == 0);
    WkSchedPass();
    CHECK(semTaken == 3 && sem.Header.SignalState == 0);
    CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, 4, FALSE) == 0);   /* over the limit: refused */
    CHECK(sem.Header.SignalState == 0);

    /* Mutexes: exclusion and recursion. */
    CALL(INIT_MUTEX, "KeInitializeMutex")(&mutex, 0);
    WkSchedCreateThread(mutexUser, NULL, NULL);
    WkSchedCreateThread(mutexUser, NULL, NULL);
    runFor(10);
    CHECK(mutexRounds == 6 && maxInside == 1 && mutex.Header.SignalState == 1 && !mutex.OwnerThread);

    /* Fast mutexes. */
    fast.Count = 1; fast.Owner = NULL; fast.Contention = 0;
    WvKeInitializeEvent(&fast.Event, SynchronizationEvent, FALSE);
    WkSchedCreateThread(fastUser, NULL, NULL);
    WkSchedCreateThread(fastUser, NULL, NULL);
    WkSchedCreateThread(fastUser, NULL, NULL);
    runFor(30);
    CHECK(fastRounds == 12 && fastMax == 1 && fast.Count == 1 && fast.Contention == 0);
    CHECK(WkIrql == PASSIVE_LEVEL);

    /* Waits on several objects. */
    WvKeInitializeEvent(&a, NotificationEvent, FALSE);
    WvKeInitializeEvent(&b, SynchronizationEvent, FALSE);
    WkSchedCreateThread(multiWaiter, NULL, NULL);
    WkSchedPass();
    WvKeSetEvent(&b, 0, FALSE);
    WkSchedPass();
    CHECK(multiAny == STATUS_WAIT_0 + 1 && b.Header.SignalState == 0);
    WvKeSetEvent(&a, 0, FALSE);
    WkSchedPass();
    CHECK(multiAll == STATUS_PENDING || multiAll == 0);   /* still waiting for b */
    multiAll = STATUS_PENDING;
    WvKeSetEvent(&b, 0, FALSE);
    WkSchedPass();
    CHECK(multiAll == STATUS_SUCCESS && b.Header.SignalState == 0 && a.Header.SignalState == 1);

    /* System threads: handle, termination, waiting on the thread object. */
    CHECK(CALL(IDENTITY, "PsGetCurrentThread")() == WkSchedSelf());
    outsideId = CALL(IDENTIFIER, "PsGetCurrentThreadId")();
    CHECK(outsideId && outsideId != WkSchedSelf());
    CHECK(CALL(IDENTIFIER, "PsGetCurrentProcessId")() == (HANDLE)(ULONG_PTR)4);
    CHECK(NT_SUCCESS(CALL(CREATE_THREAD, "PsCreateSystemThread")(&h, 0, NULL, NULL, &client, ender, &client)));
    CHECK(client.UniqueThread != outsideId && client.UniqueProcess == (HANDLE)(ULONG_PTR)4);
    CHECK(WkHandleLookup(h, WK_HANDLE_OBJECT, (ULONG_PTR *)&thread));
    WkSchedPass();
    CHECK(terminated == 1);
    CHECK(endingIdentity == thread && endingIdentity != WkSchedSelf());
    CHECK(WvKeWaitForSingleObject(thread, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    due.QuadPart = 0;
    CHECK(CALL(ZWAIT, "ZwWaitForSingleObject")(h, FALSE, &due) == STATUS_SUCCESS);
    closeHandle(h);
    CHECK(CALL(IDENTIFIER, "PsGetCurrentThreadId")() == outsideId);
    CHECK(NT_SUCCESS(CALL(CREATE_THREAD, "PsCreateSystemThread")(&h, 0, NULL, NULL,
                                                               &nextClient, ender, &nextClient)));
    CHECK(nextClient.UniqueThread != client.UniqueThread && nextClient.UniqueThread != outsideId);
    terminated = 0;
    WkSchedPass();
    CHECK(terminated == 1);
    closeHandle(h);
    CHECK(CALL(TERMINATE, "PsTerminateSystemThread")(0) == STATUS_INVALID_PARAMETER);

    /* A handle that cannot be made leaves no thread: it never runs, nothing
       it would use is held, and a later create still works. */
    {
        long objects = objectsOut, contexts = contextsOut;
        int pending = passRequests;
        HANDLE bad = (HANDLE)(ULONG_PTR)0x77;
        terminated = 0;
        failHandleCreate = 1;
        CHECK(CALL(CREATE_THREAD, "PsCreateSystemThread")(&bad, 0, NULL, NULL, NULL, ender, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(bad == NULL && !failHandleCreate);
        CHECK(passRequests == pending);
        WkSchedPass();
        WkSchedPass();
        CHECK(terminated == 0);
        CHECK(objectsOut == objects && contextsOut == contexts);
        terminated = 0;
        CHECK(NT_SUCCESS(CALL(CREATE_THREAD, "PsCreateSystemThread")(&h, 0, NULL, NULL,
                                                                   &nextClient, ender, &nextClient)));
        WkSchedPass();
        CHECK(terminated == 1);
        closeHandle(h);
        CHECK(objectsOut == objects && contextsOut == contexts);
    }

    /* The work queue and I/O work items, the device kept referenced. */
    {
        WORK_QUEUE_ITEM w1, w2;
        PDEVICE_OBJECT dev = WkObjectCreate(sizeof(DEVICE_OBJECT), WK_OBJECT_DEVICE, NULL);
        PVOID wi;
        w1.WorkerRoutine = workRoutine; w1.Parameter = (PVOID)1;
        w2.WorkerRoutine = workRoutine; w2.Parameter = (PVOID)10;
        WvExQueueWorkItem(&w1, DelayedWorkQueue);
        WvExQueueWorkItem(&w2, CriticalWorkQueue);
        wi = CALL(IO_ALLOC_WORK, "IoAllocateWorkItem")(dev);
        CALL(IO_QUEUE_WORK, "IoQueueWorkItem")(wi, ioWorkRoutine, DelayedWorkQueue, (PVOID)5);
        CHECK(((HEAD *)dev - 1)->refs == 2);
        WkSchedPass();
        CHECK(workRan == 11 && ioWorkRan == 5);
        CHECK(((HEAD *)dev - 1)->refs == 1);
        CALL(IO_FREE_WORK, "IoFreeWorkItem")(wi);
        WkObjectDereference(dev);
    }

    /* Spin locks raise and restore the IRQL; nothing is masked. */
    {
        KSPIN_LOCK l = 0;
        KIRQL old;
        int before = maskDepth;
        old = CALL(ACQUIRE, "KfAcquireSpinLock")(&l);
        CHECK(old == PASSIVE_LEVEL && WkIrql == DISPATCH_LEVEL);
        CALL(RELEASE, "KfReleaseSpinLock")(&l, old);
        CHECK(WkIrql == PASSIVE_LEVEL && maskDepth == before);
        /* Above DISPATCH_LEVEL interrupts are masked until it comes back. */
        CHECK(!masked);
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        CHECK(!masked);
        WvKfRaiseIrql(16);
        CHECK(masked);
        WvKfRaiseIrql(20);
        WvKfLowerIrql(16);
        CHECK(masked);
        WvKfLowerIrql(DISPATCH_LEVEL);
        CHECK(!masked);
        WvKfLowerIrql(old);
        CHECK(WkIrql == PASSIVE_LEVEL && !masked);
    }

    /* The tick count and the time increment agree. */
    {
        typedef ULONG (*INC)(VOID);
        LARGE_INTEGER ticks;
        ((VOID (*)(PLARGE_INTEGER))find("KeQueryTickCount"))(&ticks);
        CHECK((ULONGLONG)ticks.QuadPart * CALL(INC, "KeQueryTimeIncrement")() / 10000 == (ULONGLONG)clockMs / 10 * 10);
        CHECK(*(ULONG *)find("KeTickCount") == clockMs / 10);
    }

    /* KeQueryRuntimeThread (design record 0040, section 3.7): a thread's
     * slices in 10 ms ticks, its running slice included when it asks about
     * itself, its wait not counted; the passes' time outside the slices for
     * callers outside the threads; UserTime 0. */
    {
        typedef ULONG (*RUNTIME)(PKTHREAD, PULONG);
        typedef PKTHREAD (*CURRENT)(VOID);
        RUNTIME runtime = CALL(RUNTIME, "KeQueryRuntimeThread");
        PKTHREAD outside = CALL(CURRENT, "KeGetCurrentThread")();
        PVOID thread = NULL;
        ULONG user = 7, before, inside;
        KDPC dpc;
        WvKeInitializeEvent(&runGate, NotificationEvent, FALSE);
        CHECK(WkSchedCreateThread(runner, NULL, &thread) == STATUS_SUCCESS);
        runPasses(1);
        CHECK(runSeen[0] == 0 && runSeen[1] == 5 && runUser == 0);
        CHECK(runtime((PKTHREAD)thread, &user) == 5 && user == 0);
        clockMs += 1000;                /* waiting: not its time */
        runPasses(2);
        CHECK(runtime((PKTHREAD)thread, NULL) == 5);
        WvKeSetEvent(&runGate, 0, FALSE);
        runPasses(2);
        CHECK(runSeen[2] == 7);
        CHECK(runtime((PKTHREAD)thread, NULL) == 7);   /* ended: its count stays */
        /* The outside callers' count: a DPC's 30 ms in a pass counts, a
         * thread's slice and the time between passes do not. */
        before = runtime(outside, &user);
        WvKeInitializeDpc(&dpc, slowDpc, NULL);
        WvKeInsertQueueDpc(&dpc, NULL, NULL);
        WkSchedPass();
        CHECK(runtime(outside, &user) - before == 3 && user == 0);
        inside = runtime(outside, NULL);
        WkSchedCreateThread(slowThread, NULL, NULL);
        WkSchedPass();
        clockMs += 500;
        WkSchedPass();
        CHECK(runtime(outside, NULL) == inside);
        WkObjectDereference(thread);
    }

    {
        KDPC dpc;
        long before = contextsOut;
        poolFail = 1;
        CHECK(WkSchedEntry(firstGateway, NULL) == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
        CHECK(contextsOut == before);
        contextFail = 2;
        CHECK(WkSchedEntry(firstGateway, NULL) == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
        CHECK(contextsOut == before);
        contextFail = 1;
        CHECK(WkSchedEntry(firstGateway, NULL) == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
        CHECK(contextsOut == before);
        CHECK(WkSchedEntry(firstGateway, NULL) == 41);
        CHECK(contextsOut == before + 4);
        WkSchedDestroyThread(1);
        WkSchedDestroyThread(2);
        CHECK(contextsOut == before);
        CHECK(WkSchedCreateThread(stackThread, NULL, NULL) == STATUS_SUCCESS);
        WvKeInitializeDpc(&dpc, stackDpc, NULL);
        WvKeInsertQueueDpc(&dpc, NULL, NULL);
        WkSchedPass();
        CHECK(stackSeen == 9);
        WkSchedDestroyThread(3);
        CHECK(contextsOut == before);
    }

    /* An event in zeroed memory, never initialised (ftserial.sys sets one;
     * design record 0052): set without a fault, a thread that waits on one
     * is woken by the set, and a list that is not a zeroed head is left
     * as it is. */
    {
        LIST_ENTRY foreign[4];
        memset(&zeroed, 0, sizeof(zeroed));
        CHECK(WvKeSetEvent(&zeroed, 0, FALSE) == 0);
        CHECK(zeroed.Header.SignalState == 1);
        CHECK(zeroed.Header.WaitListHead.Flink == &zeroed.Header.WaitListHead);
        memset(&zeroed, 0, sizeof(zeroed));
        zeroedStatus = STATUS_PENDING;
        WkSchedCreateThread(zeroedWaiter, NULL, NULL);
        WkSchedPass();
        CHECK(zeroedStatus == STATUS_PENDING);
        CHECK(zeroed.Header.WaitListHead.Flink != &zeroed.Header.WaitListHead);
        WvKeSetEvent(&zeroed, 0, FALSE);
        WkSchedPass();
        CHECK(zeroedStatus == STATUS_SUCCESS);
        CHECK(zeroed.Header.WaitListHead.Flink == &zeroed.Header.WaitListHead);
        /* Flink NULL, Blink set: refused by a set and by a wait. */
        memset(&zeroed, 0, sizeof(zeroed));
        zeroed.Header.WaitListHead.Blink = &zeroed.Header.WaitListHead;
        WvKeSetEvent(&zeroed, 0, FALSE);
        CHECK(zeroed.Header.WaitListHead.Flink == NULL && zeroed.Header.WaitListHead.Blink == &zeroed.Header.WaitListHead);
        zeroed.Header.SignalState = 0;
        zeroedStatus = STATUS_PENDING;
        WkSchedCreateThread(zeroedWaiter, NULL, NULL);
        WkSchedPass();
        CHECK(zeroedStatus == STATUS_INVALID_PARAMETER);
        CHECK(zeroed.Header.WaitListHead.Flink == NULL && zeroed.Header.WaitListHead.Blink == &zeroed.Header.WaitListHead);
        /* Flink set, Blink NULL: the same, and the empty-looking head too. */
        memset(&zeroed, 0, sizeof(zeroed));
        zeroed.Header.WaitListHead.Flink = &zeroed.Header.WaitListHead;
        WvKeSetEvent(&zeroed, 0, FALSE);
        CHECK(zeroed.Header.WaitListHead.Flink == &zeroed.Header.WaitListHead && zeroed.Header.WaitListHead.Blink == NULL);
        zeroed.Header.SignalState = 0;
        zeroedStatus = STATUS_PENDING;
        WkSchedCreateThread(zeroedWaiter, NULL, NULL);
        WkSchedPass();
        CHECK(zeroedStatus == STATUS_INVALID_PARAMETER);
        CHECK(zeroed.Header.WaitListHead.Flink == &zeroed.Header.WaitListHead && zeroed.Header.WaitListHead.Blink == NULL);
        /* A foreign entry: not woken from, not waited behind. */
        memset(foreign, 0, sizeof(foreign));
        memset(&zeroed, 0, sizeof(zeroed));
        zeroed.Header.WaitListHead.Flink = zeroed.Header.WaitListHead.Blink = &foreign[0];
        WvKeSetEvent(&zeroed, 0, FALSE);
        CHECK(zeroed.Header.WaitListHead.Flink == &foreign[0] && zeroed.Header.WaitListHead.Blink == &foreign[0]);
        zeroed.Header.SignalState = 0;
        zeroedStatus = STATUS_PENDING;
        WkSchedCreateThread(zeroedWaiter, NULL, NULL);
        WkSchedPass();
        CHECK(zeroedStatus == STATUS_INVALID_PARAMETER);
        CHECK(zeroed.Header.WaitListHead.Flink == &foreign[0] && zeroed.Header.WaitListHead.Blink == &foreign[0]);
        /* A wait on a good and an unusable object: refused, the good list as it was. */
        memset(&zeroed, 0, sizeof(zeroed));
        zeroed.Header.WaitListHead.Blink = &zeroed.Header.WaitListHead;
        WvKeInitializeEvent(&zeroedGood, NotificationEvent, FALSE);
        zeroedMultiStatus = STATUS_PENDING;
        zeroedMultiCount = 2;
        WkSchedCreateThread(zeroedMultiWaiter, NULL, NULL);
        WkSchedPass();
        CHECK(zeroedMultiStatus == STATUS_INVALID_PARAMETER);
        CHECK(zeroedGood.Header.WaitListHead.Flink == &zeroedGood.Header.WaitListHead);
        /* The same on five objects: the pooled wait blocks are given back. */
        {
            ULONG i;
            long before = blocksOut;
            for (i = 0; i < 5; ++i) WvKeInitializeEvent(&zeroedMany[i], NotificationEvent, FALSE);
            zeroedMultiStatus = STATUS_PENDING;
            zeroedMultiCount = 5;
            WkSchedCreateThread(zeroedMultiWaiter, NULL, NULL);
            WkSchedPass();
            CHECK(zeroedMultiStatus == STATUS_INVALID_PARAMETER);
            CHECK(blocksOut == before);
            for (i = 0; i < 5; ++i) CHECK(i == 1 || zeroedMany[i].Header.WaitListHead.Flink == &zeroedMany[i].Header.WaitListHead);
        }
        /* A queued waiter, then the head loses Blink: the set wakes nobody. */
        memset(&zeroed, 0, sizeof(zeroed));
        zeroedStatus = STATUS_PENDING;
        WkSchedCreateThread(zeroedWaiter, NULL, NULL);
        WkSchedPass();
        CHECK(zeroedStatus == STATUS_PENDING);
        {
            PLIST_ENTRY keep = zeroed.Header.WaitListHead.Blink;
            zeroed.Header.WaitListHead.Blink = NULL;
            WvKeSetEvent(&zeroed, 0, FALSE);
            WkSchedPass();
            CHECK(zeroedStatus == STATUS_PENDING && zeroed.Header.WaitListHead.Blink == NULL);
            zeroed.Header.WaitListHead.Blink = keep;
            WvKeSetEvent(&zeroed, 0, FALSE);
            WkSchedPass();
            CHECK(zeroedStatus == STATUS_SUCCESS);
        }
    }

    CHECK(blocksOut == 0);
    /* Every thread made here has ended or waits forever: the work thread,
     * one mutex-free waiter set; count only what must be gone. */
    if (failures) {
        printf("FAIL: %d of %d scheduler checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d scheduler checks: DPC order, importance and flush, timers relative, absolute, periodic and cancelled, "
           "events, semaphores, mutexes, fast mutexes, waits on several objects, timeouts, sleeps, thread ends, "
           "work items, spin locks, the tick count, KeQueryRuntimeThread's slices "
           "and the stacks of a thread, the pass and gateway entries (nested, overlapping, made and freed).\n", checks);
    return 0;
}
