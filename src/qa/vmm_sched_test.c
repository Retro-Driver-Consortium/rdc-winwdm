/* Host test of the stage-2 scheduler (src/kernel/vxd_sched.c; design record
 * 0004, section 3.2): WINWDM threads on host stacks (ucontext), a manual
 * clock, and a stand-in for every platform and object function it calls.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include "vxd_host.h"
#include "wdm600.h"

static ULONG wdmLevel = WK_WDM_IMPLEMENTED_600;
ULONG WkPlat31WdmLevel(VOID) { return wdmLevel; }

extern jmp_buf WkTestRaise;
extern int WkTestRaiseArmed;
extern unsigned long WkTestRaisedStatus;

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000, vmmVersion = 0x0400;
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }
static int passRequests, masked, maskDepth, requestMasked;
static ULONG armedMs;
static long blocksOut;
static PFAST_MUTEX claimBeforeMask;
static PKEVENT setBeforeMask;
static DISPATCHER_HEADER *incrementBeforeMask;
static BOOLEAN requireMaskedPass;

ULONG WkPlatMilliseconds(VOID) { return clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID)
{
    if (requireMaskedPass) CHECK(masked);
    ++passRequests;
    requestMasked = masked;
}
VOID WkPlatArmTimer(ULONG ms) { armedMs = ms; }
ULONG WkPlatDisable(VOID)
{
    ULONG t = (ULONG)masked;
    if (claimBeforeMask) {
        CHECK(!masked && WkIrql == APC_LEVEL && claimBeforeMask->Count == 1);
        claimBeforeMask->Count = 0;
        claimBeforeMask = NULL;
    }
    if (setBeforeMask) {
        CHECK(!masked);
        setBeforeMask->Header.SignalState = 1;
        setBeforeMask = NULL;
    }
    if (incrementBeforeMask) {
        CHECK(!masked);
        ++incrementBeforeMask->SignalState;
        incrementBeforeMask = NULL;
    }
    masked = 1;
    ++maskDepth;
    return t;
}
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
static void (*afterUnmask)(void);
VOID WkPlatRestore(ULONG t)
{
    masked = (int)t;
    if (!masked && afterUnmask) {
        void (*call)(void) = afterUnmask;
        afterUnmask = NULL;
        call();
    }
}
VOID WkPlatDebug(PCSTR text) { (void)text; }

typedef struct { ucontext_t uc; void *stack; } CONTEXT_;
static long contextsOut;
static int contextFail, poolFail;
static ULONG_PTR vmmThread = 1;
static ULONG otherThreadMs;
static ULONG_PTR measuredThread;
ULONG WK_CDECL WkVmmThreadExecTime(ULONG_PTR thread)
{
    measuredThread = thread;
    return clockMs - otherThreadMs;
}
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID))
{
    CONTEXT_ *c;
    if (contextFail && !--contextFail) return NULL;
    CHECK(!bytes || bytes <= 16 * 1024);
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
static void (*switchHook)(void);
VOID WkPlatSwitch(PVOID from, PVOID to)
{
    if (switchHook) switchHook();
    swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc);
    if (switchHook) switchHook();
}

static BOOLEAN poisonNextPool;
PVOID WkPoolAllocate(SIZE_T n)
{
    PVOID p;
    if (poolFail) { --poolFail; return NULL; }
    ++blocksOut;
    p = calloc(1, n);
    if (poisonNextPool) {
        poisonNextPool = FALSE;
        memset(p, 0xa5, n);
    }
    return p;
}
static BOOLEAN checkProcessFreeUnmasked;
VOID WkPoolFree(PVOID p)
{
    if (p) {
        if (checkProcessFreeUnmasked) CHECK(!masked);
        --blocksOut;
        free(p);
    }
}

/* --------------------------------------------------- objects and handles */

typedef struct { LONG refs; void (*remove)(PVOID); UCHAR kind; } HEAD;
static long objectsOut;
static int objectFail;
PVOID WkObjectCreate(ULONG bytes, UCHAR kind, VOID (*remove)(PVOID))
{
    HEAD *h;
    if (objectFail && !--objectFail) return NULL;
    h = calloc(1, sizeof(HEAD) + bytes);
    h->kind = kind;
    h->refs = 1;
    h->remove = remove;
    ++objectsOut;
    return h + 1;
}
BOOLEAN WkObjectIs(PVOID body, UCHAR kind)
{
    return body && ((HEAD *)body - 1)->kind == kind;
}
VOID WkObjectReference(PVOID body) { ((HEAD *)body - 1)->refs++; }
VOID WkObjectDereference(PVOID body)
{
    HEAD *h;
    if (!body) return;
    h = (HEAD *)body - 1;
    if (--h->refs == 0) {
        if (checkProcessFreeUnmasked && h->kind == WK_OBJECT_PROCESS) CHECK(!masked);
        if (h->remove) h->remove(body);
        free(h);
        --objectsOut;
    }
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
NTSTATUS WkHandleReferenceObject(HANDLE h, UCHAR kind, ACCESS_MASK access, PVOID *object, PULONG granted)
{
    ULONG_PTR value;
    (void)access;
    (void)granted;
    if (!WkHandleLookup(h, kind, &value)) return STATUS_INVALID_HANDLE;
    *object = (PVOID)value;
    WkObjectReference(*object);
    return STATUS_SUCCESS;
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
typedef BOOLEAN (*TRY_FAST)(PFAST_MUTEX);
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

static int same(const char *a, const char *b);
static unsigned schInsertions, schHandoffs;
static BOOLEAN schForceTimeout, schThreadFails, schHandoff;
static LONG (NTAPI *schPulseRoutine)(PRKEVENT, KPRIORITY, BOOLEAN);

static BOOLEAN schInsert(PRKDPC dpc, PVOID arg1, PVOID arg2)
{
    ++schInsertions;
    if (schForceTimeout) return TRUE;
    return WvKeInsertQueueDpc(dpc, arg1, arg2);
}

static NTSTATUS schWait(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    if (schForceTimeout) return STATUS_TIMEOUT;
    if (schHandoff) {
        PRKEVENT event = object;
        ++schHandoffs;
        CHECK(!event->Header.SignalState && timeout && timeout->QuadPart < 0);
        schHandoff = FALSE;
    }
    return WvKeWaitForSingleObject(object, reason, mode, alertable, timeout);
}

static LONG NTAPI schPulse(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    schHandoff = wait;
    return schPulseRoutine(event, increment, wait);
}

static NTSTATUS schCreateThread(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    HANDLE process, PVOID id, PKSTART_ROUTINE start, PVOID context)
{
    (void)access; (void)attributes; (void)process; (void)id;
    *handle = NULL;
    if (schThreadFails) return STATUS_INSUFFICIENT_RESOURCES;
    return WkSchedCreateThread(start, context, NULL);
}

static VOID schTerminate(NTSTATUS status) { CHECK(status == STATUS_SUCCESS); }
static NTSTATUS schClose(HANDLE handle) { CHECK(!handle); return STATUS_SUCCESS; }
static LONG schReadEvent(PRKEVENT event) { return event->Header.SignalState; }
static VOID schPrint(const char *format, ...) { (void)format; }

static ULONG schMajor = 4, schMinor = 0, schBuild = 950;
static unsigned schBaseCalls;

static BOOLEAN NTAPI PsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    if (major) *major = schMajor;
    if (minor) *minor = schMinor;
    if (build) *build = schBuild;
    if (csd) {
        csd->Length = 0;
        csd->MaximumLength = 0;
        csd->Buffer = NULL;
    }
    return FALSE;
}

typedef LONG (NTAPI *SET_BASE)(PKTHREAD, LONG);
static SET_BASE schSetBase;

static PVOID NTAPI schGetCurrentThread(VOID)
{
    return CALL(PKTHREAD (NTAPI *)(VOID), "KeGetCurrentThread")();
}

static LONG NTAPI schSetBasePriorityThread(PVOID thread, LONG increment)
{
    ++schBaseCalls;
    return schSetBase(thread, increment);
}

static PVOID (NTAPI *_imp__KeGetCurrentThread)(VOID) = schGetCurrentThread;
static LONG (NTAPI *_imp__KeSetBasePriorityThread)(PVOID, LONG) = schSetBasePriorityThread;
static VOID (NTAPI *_imp__KeFlushQueuedDpcs)(VOID);
static LONG (NTAPI *_imp__KePulseEvent)(PRKEVENT, KPRIORITY, BOOLEAN) = schPulse;

#define DriverEntry schedulingProbeEntry
#define FILE_DEVICE_UNKNOWN 0x22
#define IoCreateDevice probeCreate
#define IoDeleteDevice probeDelete
#define KeInitializeDpc WvKeInitializeDpc
#define KeInsertQueueDpc schInsert
#define KeSetImportanceDpc CALL(SET_DPC_IMPORTANCE, "KeSetImportanceDpc")
#define KeRaiseIrqlToDpcLevel() WvKfRaiseIrql(DISPATCH_LEVEL)
#define KeLowerIrql WvKfLowerIrql
#define KeGetCurrentIrql() WkIrql
#define KeInitializeEvent WvKeInitializeEvent
#define KeReadStateEvent schReadEvent
#define KeSetEvent WvKeSetEvent
#define KeWaitForSingleObject schWait
#define KeDelayExecutionThread CALL(NTSTATUS (*)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER), "KeDelayExecutionThread")
#define PsCreateSystemThread schCreateThread
#define PsTerminateSystemThread schTerminate
#define ZwClose schClose
#define DbgPrint schPrint
#define order schOrder
#define waiter schWaiter
#include "wwxpsch.c"
#undef waiter
#undef order
#undef DbgPrint
#undef ZwClose
#undef PsTerminateSystemThread
#undef PsCreateSystemThread
#undef KeDelayExecutionThread
#undef KeWaitForSingleObject
#undef KeSetEvent
#undef KeReadStateEvent
#undef KeInitializeEvent
#undef KeGetCurrentIrql
#undef KeLowerIrql
#undef KeRaiseIrqlToDpcLevel
#undef KeSetImportanceDpc
#undef KeInsertQueueDpc
#undef KeInitializeDpc
#undef IoDeleteDevice
#undef IoCreateDevice
#undef FILE_DEVICE_UNKNOWN
#undef DriverEntry

static BOOLEAN schFinished;

static void schedulingProbeCases(PVOID unused)
{
    (void)unused;
    CHECK(basePriority() == 0 && schBaseCalls == 8);
    /* The probe must exercise the full sequence on native 2000 and XP. */
    schMajor = 5;
    schBuild = 2195;
    CHECK(basePriority() == 0 && schBaseCalls == 16);
    schMinor = 1;
    schBuild = 2600;
    CHECK(basePriority() == 0 && schBaseCalls == 24);
    schMajor = 4;
    schMinor = 0;
    schBuild = 950;
    CHECK(pulse() == 0 && schHandoffs == 1 && !schHandoff);
    schForceTimeout = TRUE;
    CHECK(flushAndOrder() == 1 && schInsertions == 1);
    schForceTimeout = FALSE;
    schFinished = TRUE;
}

static void testSchedulingProbe(void)
{
    DRIVER_OBJECT driver = {0};

    schSetBase = (SET_BASE)WkVxdXpDpcLookup(FALSE, FALSE, "KeSetBasePriorityThread", same);
    schPulseRoutine = CALL(LONG (NTAPI *)(PRKEVENT, KPRIORITY, BOOLEAN), "KePulseEvent");
    _imp__KeFlushQueuedDpcs = (VOID (NTAPI *)(VOID))WkVxdXpDpcLookup(FALSE, FALSE, "KeFlushQueuedDpcs", same);
    CHECK(schSetBase != NULL && schPulseRoutine != NULL && _imp__KeFlushQueuedDpcs != NULL);
    if (!schSetBase || !schPulseRoutine || !_imp__KeFlushQueuedDpcs) return;
    CHECK(NT_SUCCESS(WkSchedCreateThread(schedulingProbeCases, NULL, NULL)));
    runFor(5100);
    CHECK(schFinished);

    schThreadFails = TRUE;
    CHECK(schedulingProbeEntry(&driver, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(driver.DeviceObject == NULL);
    if (driver.DeviceObject) probeDelete(driver.DeviceObject);
    schThreadFails = FALSE;
}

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
static PKTHREAD nativeIdentity;
static ULONG legacyGateway(PVOID unused)
{
    (void)unused;
    checkStack();
    return 5;
}
static ULONG inPassGateway(PVOID unused)
{
    PVOID event = (PVOID)1;
    (void)unused;
    checkStack();
    /* The pass's VMM thread is suspended in a WINWDM thread; this gateway
     * caller is another VMM thread, so a shutdown request is refused and the
     * suspended thread is not registered (record 0040, 3.7). */
    CHECK(((NTSTATUS (*)(PVOID *))find("PoRequestShutdownEvent"))(&event) == STATUS_INVALID_PARAMETER && event == NULL);
    CHECK(CALL(PKTHREAD (*)(VOID), "KeGetCurrentThread")() == nativeIdentity);
    /* A delay with no interval from this caller is refused, not read. */
    CHECK(CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, NULL) == STATUS_INVALID_PARAMETER);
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

static VOID (NTAPI *queryTicks)(PLARGE_INTEGER);
static LARGE_INTEGER newerTicks;
static void publishNewerTicks(void)
{
    clockMs += 10;
    queryTicks(&newerTicks);
}

static void testTickPublication(void)
{
    LARGE_INTEGER first;
    volatile ULONG *published = find("KeTickCount");
    queryTicks = find("KeQueryTickCount");
    CHECK(queryTicks && published);
    if (!queryTicks || !published) return;
    afterUnmask = publishNewerTicks;
    queryTicks(&first);
    CHECK(newerTicks.QuadPart == first.QuadPart + 1);
    CHECK(published[0] == newerTicks.LowPart);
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
    /* Bound without the option on 95 (record 0090, section 3.3). */
    CHECK(WkVxdXpDpcLookup(FALSE, FALSE, name, same) == WkVxdXpDpcLookup(FALSE, TRUE, name, same));
    CHECK(WkVxdXpDpcLookup(FALSE, FALSE, name, same) != NULL);
    CHECK(!WkVxdXpDpcLookup(TRUE, TRUE, name, same));
    vmmVersion = 0x030a;
    CHECK(!WkVxdXpDpcLookup(FALSE, TRUE, name, same));
    vmmVersion = 0x0400;
    flushDpcs = (FLUSH_DPCS)WkVxdXpDpcLookup(FALSE, TRUE, name, same);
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
    CHECK(flushDone && WkIrql == DISPATCH_LEVEL);
    WkIrql = PASSIVE_LEVEL;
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
    /* The carrier was suspended while a different VMM thread ran. */
    clockMs += 70;
    otherThreadMs += 70;
    vmmThread = 2;
    measuredThread = 0;
    runSeen[1] = runtime(me, NULL);
    CHECK(measuredThread == 1);
    vmmThread = 1;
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

/* Yields until one slice is left of the pass's 64, then waits for the clock:
 * the pass ends before it has asked for that timer, and asks for another. */
static int limitDone;
static VOID limitSleeper(PVOID ctx)
{
    LARGE_INTEGER t;
    int i;
    (void)ctx;
    t.QuadPart = 0;
    for (i = 0; i < 63; ++i) CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
    t.QuadPart = -10000;
    CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
    limitDone = 1;
}
static VOID testPassLimit(VOID)
{
    int before;
    WkSchedPass();
    CHECK(NT_SUCCESS(WkSchedCreateThread(limitSleeper, NULL, NULL)));
    before = passRequests;
    WkSchedPass();
    CHECK(!limitDone && passRequests > before);
    clockMs += 2;
    WkSchedPass();
    CHECK(limitDone);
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

/* The guarded-mutex backend uses the same gate without raising IRQL.
 * A waiting thread must not see another thread's guarded region. */
static FAST_MUTEX guarded;
static int guardedRounds;

static VOID guardedUser(PVOID argument)
{
    LARGE_INTEGER interval;
    (void)argument;
    interval.QuadPart = -10000;
    CHECK(Wk600GuardedRegion(0) == 0);
    Wk600AcquireMutex(&guarded);
    Wk600GuardedRegion(1);
    CHECK(WkIrql == PASSIVE_LEVEL);
    CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &interval);
    CHECK(Wk600GuardedRegion(0) == 1 && WkIrql == PASSIVE_LEVEL);
    CHECK(!Wk600TryMutex(&guarded));
    Wk600GuardedRegion(-1);
    Wk600ReleaseMutex(&guarded);
    ++guardedRounds;
}

static KEVENT fastGate;

static VOID fastOpen(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    (void)dpc; (void)context; (void)arg1; (void)arg2;
    WvKeSetEvent(&fastGate, 0, FALSE);
}

static VOID fastOwner(PVOID context)
{
    (void)context;
    WvExAcquireFastMutex(&fast);
    CHECK(WvKeWaitForSingleObject(&fastGate, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(fast.Count == -1);
    WvExReleaseFastMutex(&fast);
}

static void testExternalFastMutex(void)
{
    KDPC dpc;

    WvKeInitializeDpc(&dpc, fastOpen, NULL);
    WvKeInitializeEvent(&fastGate, NotificationEvent, FALSE);
    CHECK(NT_SUCCESS(WkSchedCreateThread(fastOwner, NULL, NULL)));
    WkSchedPass();
    CHECK(fast.Count == 0 && fast.Owner != NULL);
    CHECK(!CALL(TRY_FAST, "ExTryToAcquireFastMutex")(&fast));
    CHECK(WkIrql == PASSIVE_LEVEL && fast.Count == 0);
    WvKeInsertQueueDpc(&dpc, NULL, NULL);
    WvKfRaiseIrql(APC_LEVEL);
    CALL(FAST, "ExAcquireFastMutexUnsafe")(&fast);
    CHECK(WkIrql == APC_LEVEL && fast.Count == 0 && fast.Owner != NULL);
    CALL(FAST, "ExReleaseFastMutexUnsafe")(&fast);
    CHECK(WkIrql == APC_LEVEL && fast.Count == 1);
    WvKfLowerIrql(PASSIVE_LEVEL);
    CHECK(CALL(TRY_FAST, "ExTryToAcquireFastMutex")(&fast));
    CHECK(WkIrql == APC_LEVEL && fast.Count == 0);
    WvExReleaseFastMutex(&fast);
    CHECK(WkIrql == PASSIVE_LEVEL && fast.Count == 1);

    claimBeforeMask = &fast;
    CHECK(!CALL(TRY_FAST, "ExTryToAcquireFastMutex")(&fast));
    CHECK(!claimBeforeMask && WkIrql == PASSIVE_LEVEL && !masked && fast.Count == 0);
    claimBeforeMask = NULL;
    if (fast.Owner) WvExReleaseFastMutex(&fast);
    fast.Count = 1;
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
    CHECK(!CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    CHECK(id && id == client->UniqueThread && id != endingIdentity);
    CHECK(CALL(IDENTIFIER, "PsGetCurrentProcessId")() == client->UniqueProcess);
    terminated = 1;
    CALL(TERMINATE, "PsTerminateSystemThread")(STATUS_SUCCESS);
    terminated = 2;                    /* never reached */
}

static int workRan, ioWorkRan;
static VOID workRoutine(PVOID p) { CHECK(WkSchedInThread()); workRan += (int)(ULONG_PTR)p; }
static VOID ioWorkRoutine(PDEVICE_OBJECT d, PVOID p) { (void)d; ioWorkRan += (int)(ULONG_PTR)p; }

static void checkSwitchStack(void)
{
    typedef VOID (NTAPI *LIMITS)(ULONG_PTR *, ULONG_PTR *);
    ULONG_PTR low, high, local = (ULONG_PTR)&low;
    if (!masked) {
        ((LIMITS)find("IoGetStackLimits"))(&low, &high);
        CHECK((!low && !high) || (low <= local && local < high));
    }
}

static VOID NTAPI expandedLeaf(PVOID argument)
{
    typedef VOID (NTAPI *LIMITS)(ULONG_PTR *, ULONG_PTR *);
    ULONG_PTR low, high, local = (ULONG_PTR)&low;
    ((LIMITS)find("IoGetStackLimits"))(&low, &high);
    CHECK(low < local && local < high);
    CHECK((ULONG_PTR)argument < low || (ULONG_PTR)argument >= high);
    ++*(int *)argument;
}

static VOID NTAPI stackDirectLeaf(PVOID argument)
{
    typedef VOID (NTAPI *LIMITS)(ULONG_PTR *, ULONG_PTR *);
    ULONG_PTR low, high;
    ((LIMITS)find("IoGetStackLimits"))(&low, &high);
    CHECK(low <= (ULONG_PTR)argument && (ULONG_PTR)argument < high);
    ++*(int *)argument;
}

/* Keep enough room for the host's context switch while making the native
 * direct-call check require a different stack. */
static NTSTATUS expandUnderPressure(WK_600_CALLOUT callout, PVOID argument)
{
    typedef VOID (NTAPI *LIMITS)(ULONG_PTR *, ULONG_PTR *);
    ULONG_PTR low, high, here = (ULONG_PTR)&low;
    volatile UCHAR *space;
    NTSTATUS status;
    ((LIMITS)find("IoGetStackLimits"))(&low, &high);
    if (!low || here < low || here >= high || here - low <= 3200)
        return Wk600ExpandStack(callout, argument, 4096);
    space = __builtin_alloca(here - low - 3200);
    *space = 0x43;
    status = Wk600ExpandStack(callout, argument, 4096);
    CHECK(*space == 0x43);
    return status;
}

static VOID NTAPI expandedOuter(PVOID argument)
{
    int nested = 0;
    CHECK(Wk600ExpandStack(stackDirectLeaf, &nested, 256) == STATUS_SUCCESS && nested == 1);
    CHECK(expandUnderPressure(expandedLeaf, &nested) == STATUS_SUCCESS && nested == 2);
    expandedLeaf(argument);
}

static KEVENT expandedGate;

static VOID NTAPI expandedWait(PVOID argument)
{
    CHECK(WvKeWaitForSingleObject(&expandedGate, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    expandedLeaf(argument);
}

static VOID NTAPI expandedThread(PVOID argument)
{
    CHECK(expandUnderPressure(expandedWait, argument) == STATUS_SUCCESS);
}

static VOID NTAPI blockedWorker(PVOID argument)
{
    CHECK(WvKeWaitForSingleObject(argument, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
}

static unsigned legacyWorkCalls;
static VOID NTAPI legacyWork(PDEVICE_OBJECT device, PVOID argument)
{
    CHECK(WkIrql == PASSIVE_LEVEL && device == argument);
    ++legacyWorkCalls;
}

static void testLegacyWorkOff(ULONG version, BOOLEAN maskRequest)
{
    typedef PIO_WORKITEM (NTAPI *ALLOC)(PDEVICE_OBJECT);
    typedef VOID (NTAPI *QUEUE)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID);
    typedef VOID (NTAPI *RELEASE)(PIO_WORKITEM);
    ALLOC alloc = CALL(ALLOC, "IoAllocateWorkItem");
    QUEUE queue = CALL(QUEUE, "IoQueueWorkItem");
    RELEASE release = CALL(RELEASE, "IoFreeWorkItem");
    PDEVICE_OBJECT object = WkObjectCreate(sizeof(*object), WK_OBJECT_DEVICE, NULL);
    PIO_WORKITEM item;
    ULONG savedVersion = vmmVersion;
    CHECK(object);
    if (!object) return;
    vmmVersion = version;
    wdmLevel = WK_WDM_IMPLEMENTED;
    legacyWorkCalls = 0;
    item = alloc(object);
    CHECK(item != NULL);
    if (item) {
        int before = passRequests;
        queue(item, legacyWork, DelayedWorkQueue, object);
        CHECK(WkIrql == PASSIVE_LEVEL && legacyWorkCalls == 0);
        CHECK(passRequests == before + 1 && requestMasked == maskRequest && !masked);
        WkSchedPass();
        CHECK(legacyWorkCalls == 1);
        release(item);
    }
    WkObjectDereference(object);
    wdmLevel = WK_WDM_IMPLEMENTED_600;
    vmmVersion = savedVersion;
}

static void testWorkerAvailability(void)
{
    WORK_QUEUE_ITEM work = { 0 };
    KEVENT gate;
    ULONG token;

    WkSchedPass();
    token = Wk600WorkLock();
    CHECK(Wk600WorkerAvailable());
    Wk600WorkUnlock(token);
    WvKeInitializeEvent(&gate, NotificationEvent, FALSE);
    work.WorkerRoutine = blockedWorker;
    work.Parameter = &gate;
    WvExQueueWorkItem(&work, DelayedWorkQueue);
    WkSchedPass();
    token = Wk600WorkLock();
    CHECK(!Wk600WorkerAvailable());
    Wk600WorkUnlock(token);
    WvKeSetEvent(&gate, 0, FALSE);
    WkSchedPass();
    token = Wk600WorkLock();
    CHECK(Wk600WorkerAvailable());
    Wk600WorkUnlock(token);
}

static void testWdm600Scheduler(void)
{
    ULONGLONG before = Wk600InterruptTime();
    long contexts = contextsOut, allocations = blocksOut;
    UCHAR first[16] = { 1 }, second[16] = { 2 }, result[16], empty[16] = { 0 };
    int called = 0;

    WkSchedSuspendClock(TRUE);
    clockMs += 500;
    WkSchedSuspendClock(TRUE);
    CHECK(Wk600InterruptTime() == before);
    WkSchedSuspendClock(FALSE);
    WkSchedSuspendClock(FALSE);
    CHECK(Wk600InterruptTime() == before);
    ++clockMs;
    CHECK(Wk600InterruptTime() == before + 10000);
    switchHook = checkSwitchStack;
    CHECK(Wk600ExpandStack(expandedOuter, &called, 4096) == STATUS_SUCCESS && called == 1);
    switchHook = NULL;
    contextFail = 2;
    CHECK(Wk600ExpandStack(expandedLeaf, &called, 4096) == (NTSTATUS)0xc0000017L && called == 1);
    contextFail = 1;
    CHECK(Wk600ExpandStack(expandedLeaf, &called, (SIZE_T)0xfffff001UL) == (NTSTATUS)0xc00000f1L);
    CHECK(Wk600ExpandStack(expandedLeaf, &called, WK_600_MAX_EXPANSION + 1) == (NTSTATUS)0xc00000f1L);
    CHECK(contextFail == 1 && called == 1);
    contextFail = 0;
    CHECK(contextsOut == contexts);
    WvKeInitializeEvent(&expandedGate, NotificationEvent, FALSE);
    CHECK(WkSchedCreateThread(expandedThread, &called, NULL) == STATUS_SUCCESS);
    WkSchedPass();
    CHECK(called == 1);
    vmmThread = 42;
    WvKeSetEvent(&expandedGate, 0, FALSE);
    WkSchedPass();
    CHECK(called == 2 && contextsOut == contexts);
    vmmThread = 1;

    CHECK(Wk600ThreadActivity(NULL, first) == STATUS_SUCCESS);
    vmmThread = 42;
    CHECK(Wk600ThreadActivity(result, second) == STATUS_SUCCESS && !memcmp(result, empty, sizeof(result)));
    vmmThread = 1;
    CHECK(Wk600ThreadActivity(result, empty) == STATUS_SUCCESS && !memcmp(result, first, sizeof(result)));
    vmmThread = 42;
    CHECK(Wk600ThreadActivity(result, NULL) == STATUS_SUCCESS && !memcmp(result, second, sizeof(result)));
    WkSchedDestroyThread(vmmThread);
    CHECK(Wk600ThreadActivity(result, NULL) == STATUS_SUCCESS && !memcmp(result, empty, sizeof(result)));
    vmmThread = 1;
    CHECK(blocksOut == allocations);
}

static void testNativeRegions(void)
{
    vmmThread = 42;
    CHECK(Wk600GuardedRegion(1) == 1 && Wk600CriticalRegion(1) == 1);
    vmmThread = 43;
    CHECK(!Wk600GuardedRegion(0) && !Wk600CriticalRegion(0));
    WkSchedDestroyThread(42);
    vmmThread = 42;
    CHECK(!Wk600GuardedRegion(0) && !Wk600CriticalRegion(0));
    vmmThread = 1;
}

typedef HANDLE (*GATE_ID)(VOID);
static HANDLE issuerProcess, issuerThread;
static PVOID issuingObject, attachedObject;

static ULONG gatewayAttached(PVOID unused)
{
    (void)unused;
    attachedObject = WkSchedCurrentProcess();
    CHECK(attachedObject && attachedObject != issuingObject);
    CHECK(((GATE_ID)find("PsGetCurrentProcessId"))() == issuerProcess);
    CHECK(((GATE_ID)find("PsGetCurrentThreadId"))() == issuerThread);
    return 19;
}

static ULONG gatewayIdentity(PVOID unused)
{
    PVOID thread;
    (void)unused;
    issuingObject = WkSchedCurrentProcess();
    issuerProcess = ((GATE_ID)find("PsGetCurrentProcessId"))();
    issuerThread = ((GATE_ID)find("PsGetCurrentThreadId"))();
    thread = ((PVOID (*)(VOID))find("PsGetCurrentThread"))();
    CHECK(issuingObject && WkObjectIs(issuingObject, WK_OBJECT_PROCESS));
    CHECK(thread && WkObjectIs(thread, WK_OBJECT_THREAD));
    CHECK(issuerProcess != (HANDLE)4 && issuerThread != (HANDLE)1 && thread != issuerThread);
    CHECK(WkSchedEntryProcess(gatewayAttached, NULL, 0x12) == 19);
    CHECK(WkSchedCurrentProcess() == issuingObject);
    CHECK(((GATE_ID)find("PsGetCurrentProcessId"))() == issuerProcess);
    return 23;
}

static BOOLEAN endingGateway(ULONG process)
{
    CHECK(masked);
    return process == 0x11 || process == 0x12;
}

static NTSTATUS exitWaitStatus;

static VOID NTAPI waitForGatewayExit(PVOID process)
{
    KEVENT events[4];
    PVOID objects[5];
    ULONG i;
    for (i = 0; i < 4; ++i) {
        WvKeInitializeEvent(&events[i], NotificationEvent, FALSE);
        objects[i] = &events[i];
    }
    objects[4] = process;
    exitWaitStatus = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(5, objects, WaitAny,
        Executive, KernelMode, FALSE, NULL, NULL);
}

static void gatewayIdentities(void)
{
    HANDLE oldProcess, oldThread;
    PVOID oldObject;
    long before = contextsOut;
    vmmThread = 17;
    objectFail = 1;
    CHECK(WkSchedEntryProcess(gatewayIdentity, NULL, 0x11) == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
    objectFail = 2;
    CHECK(WkSchedEntryProcess(gatewayIdentity, NULL, 0x11) == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!WkSchedCurrentProcess());
    CHECK(WkSchedEntryProcess(gatewayIdentity, NULL, 0x11) == 23);
    CHECK(!WkSchedCurrentProcess());
    oldProcess = issuerProcess;
    oldThread = issuerThread;
    oldObject = issuingObject;
    WkObjectReference(oldObject);
    CHECK(WkSchedEntryProcess(gatewayIdentity, NULL, 0x11) == 23);
    CHECK(issuingObject == oldObject && issuerProcess == oldProcess && issuerThread == oldThread);
    CHECK(!((DISPATCHER_HEADER *)oldObject)->SignalState);
    WkSchedDestroyThread(17);
    vmmThread = 18;
    CHECK(WkSchedEntryProcess(gatewayIdentity, NULL, 0x11) == 23);
    CHECK(issuingObject == oldObject && issuerProcess == oldProcess && issuerThread != oldThread);
    WkSchedDestroyThread(18);
    CHECK(!((DISPATCHER_HEADER *)oldObject)->SignalState);
    exitWaitStatus = STATUS_PENDING;
    CHECK(WkSchedCreateThread(waitForGatewayExit, oldObject, NULL) == STATUS_SUCCESS);
    WkSchedPass();
    CHECK(exitWaitStatus == STATUS_PENDING);
    checkProcessFreeUnmasked = TRUE;
    WkSchedReapProcesses(endingGateway);   /* 0x12 has no handles or creator thread. */
    CHECK(((DISPATCHER_HEADER *)oldObject)->SignalState == 1);
    CHECK(exitWaitStatus == STATUS_PENDING);
    WkSchedPass();
    checkProcessFreeUnmasked = FALSE;
    CHECK(exitWaitStatus == STATUS_WAIT_0 + 4);
    vmmThread = 17;
    CHECK(WkObjectIs(oldObject, WK_OBJECT_PROCESS));
    CHECK(WkSchedEntryProcess(gatewayIdentity, NULL, 0x11) == 23);
    CHECK(issuingObject != oldObject && issuerProcess != oldProcess && issuerThread != oldThread);
    WkSchedDestroyThread(17);
    WkSchedRetireProcess(0x11);
    WkSchedRetireProcess(0x12);
    WkObjectDereference(oldObject);
    CHECK(contextsOut == before);
    vmmThread = 1;
}

static void testDispatcherReleases(PLARGE_INTEGER due)
{
    CHECK(NT_SUCCESS(WkSchedCreateThread(semWaiter, NULL, NULL)));
    WkSchedPass();
    CHECK(semTaken == 3);
    WvKfRaiseIrql(APC_LEVEL);
    WkTestRaiseArmed = 1;
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise)) CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, 4, TRUE);
    CHECK(WkTestRaisedStatus == 0xc0000047UL && sem.Header.SignalState == 0);
    CHECK(WkIrql == APC_LEVEL && !masked);
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise)) CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, 0, TRUE) == 0);
    CHECK(WkTestRaisedStatus == 0 && WkIrql == DISPATCH_LEVEL && masked);
    CHECK(WvKeWaitForSingleObject(&sem, Executive, KernelMode, FALSE, due) == STATUS_TIMEOUT);
    CHECK(WkIrql == APC_LEVEL && !masked);
    {
        KEVENT event;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        CHECK(WvKeSetEvent(&event, 0, TRUE) == 0);
        CHECK(WvKeSetEvent(&event, 0, TRUE) == 1);
        CHECK(WvKeWaitForSingleObject(&event, Executive, KernelMode, FALSE, due) == STATUS_SUCCESS);
        CHECK(WkIrql == APC_LEVEL && !masked);
        CHECK(WvKeSetEvent(&event, 0, TRUE) == 1);
    }
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise)) CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, -1, FALSE);
    CHECK(WkTestRaisedStatus == 0xc0000047UL && sem.Header.SignalState == 0);
    CHECK(WkIrql == APC_LEVEL && !masked);
    WkTestRaiseArmed = 0;
    CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, 2, TRUE) == 0);
    WkTestRaiseArmed = 1;
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise)) CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, 0, FALSE) == 1);
    CHECK(WkTestRaisedStatus == 0);
    WkTestRaiseArmed = 0;
    CHECK(WkIrql == DISPATCH_LEVEL && masked);
    WkSchedPass();
    CHECK(semTaken == 3);
    CHECK(WvKeWaitForSingleObject(&sem, Executive, KernelMode, FALSE, due) == STATUS_SUCCESS);
    CHECK(WkIrql == APC_LEVEL && !masked && sem.Header.SignalState == 0);
    WvKfLowerIrql(PASSIVE_LEVEL);
    WkSchedPass();
    CHECK(semTaken == 4);

    CHECK(WvKeWaitForSingleObject(&mutex, Executive, KernelMode, FALSE, due) == STATUS_SUCCESS);
    vmmThread = 2;
    CHECK(WvKeWaitForSingleObject(&mutex, Executive, KernelMode, FALSE, due) == STATUS_TIMEOUT);
    WkTestRaiseArmed = 1;
    WkTestRaisedStatus = 0;
    WvKeInitializeEvent(&a, NotificationEvent, FALSE);
    CHECK(WvKeSetEvent(&a, 0, TRUE) == 0);
    if (!setjmp(WkTestRaise)) CALL(RELEASE_MUTEX, "KeReleaseMutex")(&mutex, TRUE);
    CHECK(WkTestRaisedStatus == 0xc0000046UL && mutex.Header.SignalState == 0);
    CHECK(WkIrql == PASSIVE_LEVEL && !masked);
    WkTestRaiseArmed = 0;
    vmmThread = 1;
    CHECK(CALL(RELEASE_MUTEX, "KeReleaseMutex")(&mutex, TRUE) == 0);
    CHECK(WkIrql == DISPATCH_LEVEL && masked && mutex.Header.SignalState == 1);
    CHECK(WvKeWaitForSingleObject(&sem, Executive, KernelMode, FALSE, due) == STATUS_TIMEOUT);
    CHECK(WkIrql == PASSIVE_LEVEL && !masked);
}

static VOID releaseMutexWaiter(PVOID context)
{
    CHECK(WvKeWaitForSingleObject(context, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(CALL(RELEASE_MUTEX, "KeReleaseMutex")(context, FALSE) == 0);
}

static void testReleaseMask(void)
{
    KSEMAPHORE semaphore;
    KMUTEX mutant;
    LARGE_INTEGER zero;
    zero.QuadPart = 0;

    CALL(INIT_SEM, "KeInitializeSemaphore")(&semaphore, 0, 2);
    incrementBeforeMask = &semaphore.Header;
    CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&semaphore, 0, 1, FALSE) == 1);
    CHECK(semaphore.Header.SignalState == 2 && !masked);
    incrementBeforeMask = NULL;

    CALL(INIT_MUTEX, "KeInitializeMutex")(&mutant, 0);
    CHECK(WvKeWaitForSingleObject(&mutant, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(WvKeWaitForSingleObject(&mutant, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(NT_SUCCESS(WkSchedCreateThread(releaseMutexWaiter, &mutant, NULL)));
    WkSchedPass();
    CHECK(mutant.Header.SignalState == -1);
    incrementBeforeMask = &mutant.Header;
    requireMaskedPass = TRUE;
    CHECK(CALL(RELEASE_MUTEX, "KeReleaseMutex")(&mutant, FALSE) == 0);
    requireMaskedPass = FALSE;
    CHECK(!masked && mutant.Header.SignalState == 0 && !incrementBeforeMask);
    if (incrementBeforeMask) {
        incrementBeforeMask = NULL;
        CALL(RELEASE_MUTEX, "KeReleaseMutex")(&mutant, FALSE);
    }
    WkSchedPass();
    CHECK(mutant.Header.SignalState == 1 && !mutant.OwnerThread);
}

/* Held mutexes whose memory is freed, used again or overwritten (design
 * record 0215, section 3). The page cannot be touched after its free:
 * whatever still leads into it faults. */
ULONG WkSchedTestHeld(VOID);
static BOOLEAN apcsOff(void) { return CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")(); }
static KMUTEX *gone, heldBefore, heldAfter, heldOther;
static KEVENT goneEvent;
static int goneStep;
static void newGone(void)
{
    char *page = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(page != MAP_FAILED);
    gone = (KMUTEX *)(page + 512);
}
static void freeGone(void)
{
    WkSchedForgetMutants((char *)gone - 512, 4096);
    CHECK(!mprotect((char *)gone - 512, 4096, PROT_NONE));
}
static void makeMutex(PKMUTEX mutex) { CALL(INIT_MUTEX, "KeInitializeMutex")(mutex, 0); }
static void takeMutex(PKMUTEX mutex)
{
    CHECK(WvKeWaitForSingleObject(mutex, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
}
static LONG giveMutex(PKMUTEX mutex) { return CALL(RELEASE_MUTEX, "KeReleaseMutex")(mutex, FALSE); }

enum { GONE_BY_OTHER, GONE_BY_OWNER, GONE_REMADE, GONE_CLEARED_REMADE, GONE_CLEARED_OTHER_MADE,
    GONE_CLEARED_OTHER_FREED, GONE_CLEARED_FREED, GONE_CLEARED_KEPT, GONE_MODES };
/* The owner holds heldBefore, two mutexes of the page and heldAfter. */
static void goneOwned(int mode)
{
    KMUTEX was;
    makeMutex(&heldBefore); makeMutex(gone); makeMutex(gone + 1); makeMutex(&heldAfter);
    CHECK(WkSchedTestHeld() == 0);
    takeMutex(&heldBefore); takeMutex(gone); takeMutex(gone + 1); takeMutex(&heldAfter);
    takeMutex(gone);                   /* once more: one record */
    CHECK(WkSchedTestHeld() == 4 && apcsOff());
    WkSchedForgetMutants((char *)gone - 512, 512);     /* the memory beside them */
    CHECK(WkSchedTestHeld() == 4);
    /* What a driver may look at leads nowhere into another's memory. */
    CHECK(gone->MutantListEntry.Flink && gone->MutantListEntry.Flink == heldAfter.MutantListEntry.Blink);
    if (mode >= GONE_CLEARED_REMADE) memset(gone, mode & 1 ? 0 : 0x5a, 2 * sizeof(*gone));
    goneStep = 1;
    switch (mode) {
    case GONE_BY_OTHER: CHECK(WvKeWaitForSingleObject(&goneEvent, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS); break;
    case GONE_BY_OWNER:
        was = *gone;
        WkSchedForgetMutants(gone, 2 * sizeof(*gone));
        CHECK(!memcmp(&was, gone, sizeof(was)));       /* neither released nor abandoned */
        /* fall through */
    case GONE_CLEARED_FREED: freeGone(); break;
    case GONE_REMADE: case GONE_CLEARED_REMADE:
        makeMutex(gone);
        CHECK(WkSchedTestHeld() == 3);
        makeMutex(gone + 1);
        CHECK(!gone->OwnerThread && gone->Header.SignalState == 1);
        takeMutex(gone);
        CHECK(WkSchedTestHeld() == 3 && giveMutex(gone) == 0 && gone->Header.SignalState == 1);
        break;
    case GONE_CLEARED_OTHER_MADE: makeMutex(&heldOther); break;
    case GONE_CLEARED_OTHER_FREED: WkSchedForgetMutants(&heldOther, sizeof(heldOther)); break;
    default: break;
    }
    CHECK(WkSchedTestHeld() == (mode == GONE_CLEARED_OTHER_MADE || mode == GONE_CLEARED_OTHER_FREED || mode == GONE_CLEARED_KEPT ? 4 : 2));
    makeMutex(&heldOther);
    takeMutex(&heldOther);
    CHECK(apcsOff() && giveMutex(&heldOther) == 0 && giveMutex(&heldAfter) == 0);
    goneStep = 2;                      /* the owner's end abandons heldBefore alone */
}
static VOID goneOwner(PVOID mode) { goneOwned((int)(ULONG_PTR)mode); }

static void testHeldMutants(void)
{
    int mode;
    for (mode = 0; mode < 2 * GONE_MODES; ++mode) {
        int what = mode % GONE_MODES;
        if (mode == GONE_MODES) continue;      /* the native owner cannot wait for itself */
        newGone();
        goneStep = 0;
        WvKeInitializeEvent(&goneEvent, NotificationEvent, FALSE);
        if (mode < GONE_MODES) {
            CHECK(NT_SUCCESS(WkSchedCreateThread(goneOwner, (PVOID)(ULONG_PTR)what, NULL)));
            WkSchedPass();
            if (what == GONE_BY_OTHER) {
                CHECK(goneStep == 1 && !apcsOff());
                freeGone();
                WvKeSetEvent(&goneEvent, 0, FALSE);
                WkSchedPass();
            }
        } else {
            goneOwned(what);           /* a thread of Windows' own */
            WkSchedDestroyThread(vmmThread);
        }
        CHECK(goneStep == 2 && heldBefore.Abandoned && heldBefore.Header.SignalState == 1 && !heldBefore.OwnerThread);
        CHECK(WkSchedTestHeld() == 0 && !apcsOff());
        if (what >= GONE_CLEARED_OTHER_MADE && what != GONE_CLEARED_FREED)
            CHECK(((UCHAR *)gone)[4] == (what & 1 ? 0 : 0x5a));       /* overwritten by its driver, left alone */
    }
}

/* More mutexes held than there is room for: none is recorded above
 * PASSIVE_LEVEL beyond it, or where no memory is had; the others are held by
 * their marker, released as ever and not abandoned. Else the room grows. */
static KMUTEX many[200];
static int manyMode;
static VOID holdMany(PVOID unused)
{
    int i;
    KIRQL old = PASSIVE_LEVEL;
    (void)unused;
    for (i = 0; i < 200; ++i) makeMutex(&many[i]);
    if (!manyMode) old = WvKfRaiseIrql(APC_LEVEL);
    if (manyMode == 1) poolFail = 1000;
    for (i = 0; i < 200; ++i) takeMutex(&many[i]);
    poolFail = 0;
    CHECK(WkSchedTestHeld() == (manyMode < 2 ? 64 : 200));
    if (!manyMode) WvKfLowerIrql(old);
    for (i = 199; i >= 100; --i) CHECK(giveMutex(&many[i]) == 0 && many[i].Header.SignalState == 1);
}
static void testHeldTable(void)
{
    int i;
    for (manyMode = 0; manyMode < 3; ++manyMode) {
        CHECK(NT_SUCCESS(WkSchedCreateThread(holdMany, NULL, NULL)));
        WkSchedPass();
        for (i = 0; i < 100; ++i) CHECK(many[i].Abandoned == (manyMode == 2 || i < 64));
        CHECK(WkSchedTestHeld() == 0);
    }
}

static void testUnlistedNativeMutant(void)
{
    KMUTEX listed, detached;
    LARGE_INTEGER zero;
    zero.QuadPart = 0;

    CALL(INIT_MUTEX, "KeInitializeMutex")(&listed, 0);
    CALL(INIT_MUTEX, "KeInitializeMutex")(&detached, 0);
    CHECK(WvKeWaitForSingleObject(&listed, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    /* Model an owner marker whose list entry is missing. */
    detached.OwnerThread = listed.OwnerThread;
    detached.MutantListEntry.Flink = listed.MutantListEntry.Flink;
    detached.MutantListEntry.Blink = NULL;
    detached.Header.SignalState = 0;
    CHECK(CALL(RELEASE_MUTEX, "KeReleaseMutex")(&detached, FALSE) == 0);
    CHECK(detached.Header.SignalState == 1 && !detached.OwnerThread);
    CHECK(!detached.MutantListEntry.Flink && !detached.MutantListEntry.Blink);
    CHECK(CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    CHECK(CALL(RELEASE_MUTEX, "KeReleaseMutex")(&listed, FALSE) == 0);
    CHECK(!CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
}

static KMUTEX abandonedMutex;
static KEVENT abandonGate;
static NTSTATUS abandonedStatus;

static VOID abandonOwner(PVOID unused)
{
    (void)unused;
    CALL(VOID (*)(VOID), "KeEnterCriticalRegion")();
    CHECK(CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    CHECK(WvKeWaitForSingleObject(&abandonedMutex, Executive, KernelMode, TRUE, NULL) == STATUS_SUCCESS);
    CALL(VOID (*)(VOID), "KeLeaveCriticalRegion")();
    CHECK(CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    CHECK(WvKeWaitForSingleObject(&abandonGate, Executive, KernelMode, TRUE, NULL) == STATUS_SUCCESS);
}

static VOID abandonWaiter(PVOID unused)
{
    (void)unused;
    CHECK(!CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    abandonedStatus = WvKeWaitForSingleObject(&abandonedMutex, Executive, KernelMode, FALSE, NULL);
    CHECK(abandonedStatus != 0x80 || CALL(RELEASE_MUTEX, "KeReleaseMutex")(&abandonedMutex, FALSE) == 0);
}

static VOID outsideMutexInSlice(PVOID unused)
{
    LARGE_INTEGER zero;
    (void)unused;
    zero.QuadPart = 0;
    CHECK(!CALL(BOOLEAN (*)(VOID), "KeAreApcsDisabled")());
    CHECK(WvKeWaitForSingleObject(&abandonedMutex, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);
}

static void testWaitStates(void)
{
    typedef BOOLEAN (*APCS)(VOID);
    typedef VOID (*REGION)(VOID);
    LARGE_INTEGER zero;
    KEVENT event;
    PVOID objects[2];
    APCS apcs = CALL(APCS, "KeAreApcsDisabled");
    REGION enter = CALL(REGION, "KeEnterCriticalRegion"), leave = CALL(REGION, "KeLeaveCriticalRegion");
    zero.QuadPart = 0;
    WvKeInitializeEvent(&event, NotificationEvent, FALSE);
    CALL(VOID (*)(PRKMUTEX, ULONG), "KeInitializeMutex")(&abandonedMutex, 0);
    CHECK(WvKeWaitForSingleObject(&event, Executive, UserMode, TRUE, &zero) == STATUS_TIMEOUT);
    CHECK(CALL(DELAY, "KeDelayExecutionThread")(UserMode, TRUE, &zero) == STATUS_SUCCESS);
    CHECK(CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    objects[0] = &event;
    objects[1] = &abandonedMutex;
    CHECK(CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(65, objects, WaitAny, Executive, UserMode, TRUE,
        &zero, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(2, objects, WaitAny, Executive, UserMode, TRUE,
        &zero, NULL) == STATUS_WAIT_0 + 1);
    CHECK(apcs());
    abandonedMutex.Header.SignalState = (-2147483647L - 1);
    WkTestRaiseArmed = 1;
    WkTestRaisedStatus = 0;
    vmmThread = 2;
    if (!setjmp(WkTestRaise))
        CHECK(WvKeWaitForSingleObject(&abandonedMutex, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);
    if (!setjmp(WkTestRaise))
        CHECK(CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(2, objects, WaitAny, Executive,
            KernelMode, FALSE, &zero, NULL) == STATUS_TIMEOUT);
    CHECK(!WkTestRaisedStatus && !apcs());
    if (!setjmp(WkTestRaise))
        CALL(RELEASE_MUTEX, "KeReleaseMutex")(&abandonedMutex, FALSE);
    CHECK(WkTestRaisedStatus == 0xc0000046UL && !masked);
    WkSchedDestroyThread(vmmThread);
    CHECK(!abandonedMutex.Abandoned && abandonedMutex.Header.SignalState == (-2147483647L - 1));
    vmmThread = 1;
    CHECK(apcs());
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise)) WvKeWaitForSingleObject(&abandonedMutex, Executive, KernelMode, FALSE, &zero);
    CHECK(WkTestRaisedStatus == 0xc0000191UL && abandonedMutex.Header.SignalState == (-2147483647L - 1));
    abandonedMutex.Header.SignalState = (-2147483647L - 1);
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise))
        CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(2, objects, WaitAny, Executive, KernelMode, FALSE, &zero, NULL);
    CHECK(WkTestRaisedStatus == 0xc0000191UL && abandonedMutex.Header.SignalState == (-2147483647L - 1));
    WkTestRaiseArmed = 0;
    abandonedMutex.Header.SignalState = 0;
    CHECK(NT_SUCCESS(WkSchedCreateThread(outsideMutexInSlice, NULL, NULL)));
    WkSchedPass();
    enter();
    enter();
    WkSchedDestroyThread(vmmThread);
    CHECK(!apcs() && abandonedMutex.Abandoned);
    CHECK(CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(2, objects, WaitAny, Executive, UserMode, TRUE,
        &zero, NULL) == 0x81);
    CHECK(!abandonedMutex.Abandoned && CALL(RELEASE_MUTEX, "KeReleaseMutex")(&abandonedMutex, FALSE) == 0);

    enter();
    enter();
    CHECK(apcs());
    vmmThread = 2;
    CHECK(!apcs());
    vmmThread = 1;
    leave();
    CHECK(apcs());
    leave();
    CHECK(!apcs());
    WvKfRaiseIrql(APC_LEVEL);
    CHECK(!apcs());
    WvKfLowerIrql(PASSIVE_LEVEL);

    WvKeInitializeEvent(&abandonGate, NotificationEvent, FALSE);
    CHECK(NT_SUCCESS(WkSchedCreateThread(abandonOwner, NULL, NULL)));
    WkSchedPass();
    CHECK(!apcs());
    CHECK(NT_SUCCESS(WkSchedCreateThread(abandonWaiter, NULL, NULL)));
    WkSchedPass();
    CHECK(abandonedMutex.Header.SignalState == 0);
    WvKeSetEvent(&abandonGate, 0, FALSE);
    WkSchedPass();
    CHECK(abandonedStatus == 0x80 && abandonedMutex.Header.SignalState == 1);
}

static KEVENT batchEvent;
static KPRIORITY batchPriority;
static ULONG batchRun;

static VOID batchWaiter(PVOID context)
{
    PKTHREAD self = CALL(PKTHREAD (*)(VOID), "KeGetCurrentThread")();
    (void)context;
    CHECK(WvKeWaitForSingleObject(&batchEvent, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    batchPriority = CALL(KPRIORITY (*)(PKTHREAD), "KeQueryPriorityThread")(self);
    batchRun = 1;
}

static VOID batchReady(PVOID context)
{
    (void)context;
    CHECK(batchRun == 1);
    batchRun = 2;
}

static KEVENT arrayEvents[5];
static KWAIT_BLOCK suppliedBlocks[5];
static NTSTATUS arrayStatus;

static VOID arrayWaiter(PVOID context)
{
    PVOID objects[5];
    ULONG i;
    (void)context;
    for (i = 0; i < 5; ++i) objects[i] = &arrayEvents[i];
    poolFail = 1;
    arrayStatus = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects")(5, objects, WaitAny,
        Executive, KernelMode, FALSE, NULL, suppliedBlocks);
    poolFail = 0;
}

static void testWaitArray(BOOLEAN windows95)
{
    ULONG i;
    for (i = 0; i < 5; ++i) WvKeInitializeEvent(&arrayEvents[i], SynchronizationEvent, FALSE);
    arrayStatus = STATUS_PENDING;
    CHECK(NT_SUCCESS(WkSchedCreateThread(arrayWaiter, NULL, NULL)));
    WkSchedPass();
    if (!windows95) {
        CHECK(arrayStatus == STATUS_INSUFFICIENT_RESOURCES && poolFail == 0);
        CHECK(arrayEvents[4].Header.WaitListHead.Flink == &arrayEvents[4].Header.WaitListHead);
        return;
    }
    CHECK(arrayStatus == STATUS_PENDING && poolFail == 1);
    CHECK(arrayEvents[4].Header.WaitListHead.Flink == &suppliedBlocks[4].WaitListEntry);
    CHECK(suppliedBlocks[4].WaitKey == 4 && suppliedBlocks[4].WaitType == WaitAny);
    WvKeSetEvent(&arrayEvents[4], 0, FALSE);
    WkSchedPass();
    CHECK(arrayStatus == STATUS_WAIT_0 + 4 && poolFail == 0);
    for (i = 0; i < 5; ++i)
        CHECK(arrayEvents[i].Header.WaitListHead.Flink == &arrayEvents[i].Header.WaitListHead);
}

static void testBatchDispatcher(void)
{
    typedef LONG (*PULSE)(PRKEVENT, KPRIORITY, BOOLEAN);
    typedef VOID (*INIT_EX)(PKTIMER, TIMER_TYPE);
    LARGE_INTEGER zero, past, relative;
    KTIMER timer;

    zero.QuadPart = 0;
    batchRun = 0;
    WvKeInitializeEvent(&batchEvent, NotificationEvent, FALSE);
    CHECK(NT_SUCCESS(WkSchedCreateThread(batchWaiter, NULL, NULL)));
    WkSchedPass();
    CHECK(NT_SUCCESS(WkSchedCreateThread(batchReady, NULL, NULL)));
    WvKfRaiseIrql(APC_LEVEL);
    CHECK(WvKeSetEvent(&batchEvent, 4, TRUE) == 0);
    CHECK(WkIrql == DISPATCH_LEVEL && masked);
    CHECK(WvKeWaitForSingleObject(&batchEvent, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(WkIrql == APC_LEVEL && !masked);
    WkSchedPass();
    CHECK(WkIrql == APC_LEVEL && batchPriority == 12 && batchRun == 2);
    WvKfLowerIrql(PASSIVE_LEVEL);

    WvKeClearEvent(&batchEvent);
    batchRun = 0;
    CHECK(NT_SUCCESS(WkSchedCreateThread(batchWaiter, NULL, NULL)));
    WkSchedPass();
    CHECK(CALL(PULSE, "KePulseEvent")(&batchEvent, 3, TRUE) == 0);
    CHECK(WkIrql == DISPATCH_LEVEL && masked);
    CHECK(WvKeWaitForSingleObject(&batchEvent, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(WkIrql == PASSIVE_LEVEL && !masked);
    WkSchedPass();
    CHECK(batchPriority == 11 && batchRun == 1);
    WvKeSetEvent(&batchEvent, 0, FALSE);
    CHECK(CALL(PULSE, "KePulseEvent")(&batchEvent, 3, FALSE) == 1);
    CHECK(batchEvent.Header.SignalState == 0);
    setBeforeMask = &batchEvent;
    CHECK(WvKeSetEvent(&batchEvent, 0, TRUE) == 1 && !setBeforeMask);
    CHECK(WvKeWaitForSingleObject(&batchEvent, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    WvKeClearEvent(&batchEvent);
    setBeforeMask = &batchEvent;
    CHECK(CALL(PULSE, "KePulseEvent")(&batchEvent, 0, TRUE) == 1 && !setBeforeMask);
    CHECK(WvKeWaitForSingleObject(&batchEvent, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);

    memset(&timer, 0xff, sizeof(timer));
    WvKeInitializeTimer(&timer);
    CHECK(!timer.Header.Inserted);
    memset(&timer, 0xff, sizeof(timer));
    CALL(INIT_EX, "KeInitializeTimerEx")(&timer, SynchronizationTimer);
    CHECK(!timer.Header.Inserted);
    relative.QuadPart = -10000;
    CHECK(!WvKeSetTimer(&timer, relative, NULL) && timer.Header.Inserted);
    CHECK(WvKeCancelTimer(&timer) && !timer.Header.Inserted);
    CHECK(!WvKeCancelTimer(&timer));
    CHECK(!WvKeSetTimer(&timer, relative, NULL) && timer.Header.Inserted);
    past.QuadPart = WkPlatBootSystemTime() + WkSchedInterruptTime() + 50000;
    CHECK(WvKeSetTimer(&timer, past, NULL) && timer.Header.Inserted);
    CHECK(WvKeSetTimer(&timer, relative, NULL) && timer.Header.Inserted);
    past.QuadPart = WkPlatBootSystemTime();
    CHECK(WvKeSetTimer(&timer, past, NULL) && !timer.Header.Inserted);
    CHECK(WvKeWaitForSingleObject(&timer, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(WvKeWaitForSingleObject(&timer, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(!WvKeSetTimer(&timer, relative, NULL));
    runFor(1);
    CHECK(!timer.Header.Inserted && timer.Header.SignalState == 1);
}

static void testDispatcherVersion(ULONG version, BOOLEAN windows95)
{
    KSEMAPHORE semaphore;
    KMUTEX mutant;
    KEVENT event;
    LARGE_INTEGER zero;

    vmmVersion = version;
    zero.QuadPart = 0;
    CALL(INIT_SEM, "KeInitializeSemaphore")(&semaphore, 0, 1);
    CALL(INIT_MUTEX, "KeInitializeMutex")(&mutant, 0);
    WkTestRaiseArmed = 1;
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise))
        CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&semaphore, 0, 2, TRUE) == 0);
    CHECK(WkTestRaisedStatus == (windows95 ? 0xc0000047UL : 0));
    CHECK(semaphore.Header.SignalState == 0);
    WkTestRaisedStatus = 0;
    if (!setjmp(WkTestRaise))
        CHECK(CALL(RELEASE_MUTEX, "KeReleaseMutex")(&mutant, TRUE) == 1);
    CHECK(WkTestRaisedStatus == (windows95 ? 0xc0000046UL : 0));
    CHECK(mutant.Header.SignalState == 1 && WkIrql == PASSIVE_LEVEL && !masked);
    WkTestRaiseArmed = 0;

    WvKeInitializeEvent(&event, NotificationEvent, FALSE);
    CHECK(WvKeSetEvent(&event, 0, TRUE) == 0);
    CHECK(WkIrql == (windows95 ? DISPATCH_LEVEL : PASSIVE_LEVEL) && masked == windows95);
    CHECK(WvKeWaitForSingleObject(&event, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(WkIrql == PASSIVE_LEVEL && !masked);
}

static void testRuntime(void)
{
    typedef ULONG (*RUNTIME)(PKTHREAD, PULONG);
    typedef PKTHREAD (*CURRENT)(VOID);
    RUNTIME runtime = (RUNTIME)find("KeQueryRuntimeThread");
    PKTHREAD outside = ((CURRENT)find("KeGetCurrentThread"))();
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

/* Record 0090, section 3.4: the base-priority setter on 95 and a pulse
 * that satisfies a caller waiting outside a WINWDM thread. */
static KEVENT baseGate, pulseOutside;
static BOOLEAN pulseOutsideNow, pulseOutsideLinked;
static LONG pulseOutsidePrevious;

static KSEMAPHORE boostSemaphore;
static VOID semaphoreParked(PVOID context)
{
    (void)context;
    CHECK(WvKeWaitForSingleObject(&boostSemaphore, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
}

/* Two hosted threads that hand work to and fro, and a third one made
 * meanwhile (record 0212, section 4). */
static KSEMAPHORE handSemaphore[2];
static BOOLEAN handStop;
static ULONG handRounds, thirdRan;
static VOID handOver(PVOID context)
{
    ULONG_PTR mine = (ULONG_PTR)context;
    while (!handStop) {
        ++handRounds;
        CALL(RELEASE_SEM, "KeReleaseSemaphore")(&handSemaphore[!mine], 1, 1, FALSE);
        CHECK(WvKeWaitForSingleObject(&handSemaphore[mine], Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    }
    CALL(RELEASE_SEM, "KeReleaseSemaphore")(&handSemaphore[!mine], 0, 1, FALSE);
}
static VOID thirdThread(PVOID context) { (void)context; thirdRan = handRounds; }
static void testSemaphoreHandOver(void)
{
    ULONG at;
    int i;
    CALL(INIT_SEM, "KeInitializeSemaphore")(&handSemaphore[0], 0, 100);
    CALL(INIT_SEM, "KeInitializeSemaphore")(&handSemaphore[1], 0, 100);
    CHECK(NT_SUCCESS(WkSchedCreateThread(handOver, (PVOID)0, NULL)) && NT_SUCCESS(WkSchedCreateThread(handOver, (PVOID)1, NULL)));
    WkSchedPass();
    at = handRounds;
    CHECK(at > 2 && !thirdRan);
    CHECK(NT_SUCCESS(WkSchedCreateThread(thirdThread, NULL, NULL)));
    for (i = 0; i < 1000 && !thirdRan; ++i) { ++clockMs; WkSchedPass(); }
    CHECK(thirdRan && thirdRan - at <= 3);
    handStop = TRUE;
    for (i = 0; i < 20; ++i) WkSchedPass();
}

static VOID baseParked(PVOID context)
{
    (void)context;
    CHECK(WvKeWaitForSingleObject(&baseGate, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
}

/* Runs inside the pass the outside waiter pumps; the clock passes the
 * waiter's deadline, so a missed pulse shows as a timeout. */
static VOID outsidePulser(PVOID context)
{
    (void)context;
    pulseOutsideLinked = pulseOutside.Header.WaitListHead.Flink != &pulseOutside.Header.WaitListHead;
    if (pulseOutsideLinked) {
        PKWAIT_BLOCK block = (PKWAIT_BLOCK)((char *)pulseOutside.Header.WaitListHead.Flink -
                                             offsetof(KWAIT_BLOCK, WaitListEntry));
        const DISPATCHER_HEADER *header = (const DISPATCHER_HEADER *)block->Thread;
        CHECK(header->SignalState == 0);
    }
    if (pulseOutsideNow)
        pulseOutsidePrevious = CALL(LONG (*)(PRKEVENT, KPRIORITY, BOOLEAN), "KePulseEvent")(&pulseOutside, 0, FALSE);
    clockMs += 1000;
}

static void testSchedulingNames(void)
{
    SET_BASE setBase;
    KPRIORITY (*query)(PKTHREAD) = CALL(KPRIORITY (*)(PKTHREAD), "KeQueryPriorityThread");
    KPRIORITY (*setPriority)(PKTHREAD, KPRIORITY) = CALL(KPRIORITY (*)(PKTHREAD, KPRIORITY), "KeSetPriorityThread");
    PVOID object = NULL;
    PKTHREAD t;
    LARGE_INTEGER timeout;
    NTSTATUS status;
    WAIT_MULTIPLE waitMultiple = CALL(WAIT_MULTIPLE, "KeWaitForMultipleObjects");
    KEVENT other[4];
    PVOID objects[5];
    ULONG i;
    long liveBlocks;

    vmmVersion = 0x0400;
    setBase = (SET_BASE)WkVxdXpDpcLookup(FALSE, FALSE, "KeSetBasePriorityThread", same);
    CHECK(setBase != NULL);
    CHECK(!WkVxdXpDpcLookup(TRUE, FALSE, "KeSetBasePriorityThread", same));
    vmmVersion = 0x030a;
    CHECK(!WkVxdXpDpcLookup(FALSE, TRUE, "KeSetBasePriorityThread", same));
    vmmVersion = 0x0400;
    if (setBase) {
        WvKeInitializeEvent(&baseGate, NotificationEvent, FALSE);
        CHECK(NT_SUCCESS(WkSchedCreateThread(baseParked, NULL, &object)));
        WkSchedPass();
        t = (PKTHREAD)object;
        /* XP SP3: the old increment, or 16 times the saturation sign. */
        CHECK(setBase(t, 2) == 0 && query(t) == 10);
        CHECK(setBase(t, -3) == 2 && query(t) == 5);
        CHECK(setBase(t, 20) == -3 && query(t) == 15);
        CHECK(setBase(t, 0) == 16 && query(t) == 8);
        CHECK(setBase(t, -16) == 0 && query(t) == 1);
        CHECK(setBase(t, -20) == -16 && query(t) == 1);
        CHECK(setBase(t, 7) == -16 && query(t) == 15);
        CHECK(setBase(t, 8) == 7 && query(t) == 15);
        CHECK(setBase(t, -8) == 7 && query(t) == 1);
        CHECK(setBase(t, 0) == -7 && query(t) == 8);
        CHECK(setBase(t, INT32_MAX) == 0 && query(t) == 15);
        CHECK(setBase(t, INT32_MIN) == 16 && query(t) == 1);
        CHECK(setBase(t, 0) == -16 && query(t) == 8);
        /* The priority moves with the base from its set value. */
        CHECK(setPriority(t, 12) == 8);
        CHECK(setBase(t, -2) == 0 && query(t) == 10);
        CHECK(setBase(t, 7) == -2 && query(t) == 15);
        /* The unwait boost starts from the new base, and a base change
         * drops it. */
        CHECK(setPriority(t, 3) == 15);
        CHECK(setBase(t, -3) == 7 && query(t) == 1);
        WvKeSetEvent(&baseGate, 2, FALSE);
        CHECK(query(t) == 7);
        CHECK(setBase(t, 0) == -3 && query(t) == 4);
        WkSchedPass();
        CHECK(baseGate.Header.WaitListHead.Flink == &baseGate.Header.WaitListHead);
        CHECK(baseGate.Header.WaitListHead.Blink == &baseGate.Header.WaitListHead);

        /* A semaphore's release does not boost its waiter, unlike an
         * event's set (record 0212, section 4). */
        CALL(INIT_SEM, "KeInitializeSemaphore")(&boostSemaphore, 0, 1);
        CHECK(NT_SUCCESS(WkSchedCreateThread(semaphoreParked, NULL, &object)));
        WkSchedPass();
        t = (PKTHREAD)object;
        CHECK(query(t) == 8);
        CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&boostSemaphore, 2, 1, FALSE) == 0);
        CHECK(query(t) == 8);
        WkSchedPass();
        testSemaphoreHandOver();
    }

    /* A pulse from a WINWDM thread satisfies a caller waiting outside one. */
    WvKeInitializeEvent(&pulseOutside, NotificationEvent, FALSE);
    pulseOutsideNow = TRUE;
    pulseOutsidePrevious = -1;
    CHECK(NT_SUCCESS(WkSchedCreateThread(outsidePulser, NULL, NULL)));
    timeout.QuadPart = -100 * 10000;
    status = WvKeWaitForSingleObject(&pulseOutside, Executive, KernelMode, FALSE, &timeout);
    CHECK(status == STATUS_SUCCESS && pulseOutsidePrevious == 0);
    CHECK(pulseOutside.Header.SignalState == 0);
    CHECK(pulseOutside.Header.WaitListHead.Flink == &pulseOutside.Header.WaitListHead);
    CHECK(pulseOutside.Header.WaitListHead.Blink == &pulseOutside.Header.WaitListHead);
    /* A synchronization event pulsed for one outside waiter is consumed. */
    WvKeInitializeEvent(&pulseOutside, SynchronizationEvent, FALSE);
    pulseOutsidePrevious = -1;
    CHECK(NT_SUCCESS(WkSchedCreateThread(outsidePulser, NULL, NULL)));
    status = WvKeWaitForSingleObject(&pulseOutside, Executive, KernelMode, FALSE, &timeout);
    CHECK(status == STATUS_SUCCESS && pulseOutsidePrevious == 0 && pulseOutside.Header.SignalState == 0);
    /* WaitAny with pool-backed blocks returns the index and unlinks the
     * whole list on pulse or timeout. The waiting stack frees the blocks. */
    for (i = 0; i < 4; ++i) {
        WvKeInitializeEvent(&other[i], NotificationEvent, FALSE);
        objects[i] = &other[i];
    }
    objects[4] = &pulseOutside;
    liveBlocks = blocksOut;
    CHECK(NT_SUCCESS(WkSchedCreateThread(outsidePulser, NULL, NULL)));
    status = waitMultiple(5, objects, WaitAny, Executive, KernelMode, FALSE, &timeout, NULL);
    CHECK(status == STATUS_WAIT_0 + 4 && pulseOutsideLinked);
    CHECK(blocksOut == liveBlocks);

    pulseOutsideNow = FALSE;
    CHECK(NT_SUCCESS(WkSchedCreateThread(outsidePulser, NULL, NULL)));
    status = waitMultiple(5, objects, WaitAny, Executive, KernelMode, FALSE, &timeout, NULL);
    CHECK(status == STATUS_TIMEOUT && pulseOutsideLinked);
    CHECK(blocksOut == liveBlocks);
    for (i = 0; i < 5; ++i) {
        PRKEVENT event = objects[i];
        CHECK(event->Header.WaitListHead.Flink == &event->Header.WaitListHead);
        CHECK(event->Header.WaitListHead.Blink == &event->Header.WaitListHead);
    }
}

static void checkSharedHardErrorMode(void)
{
    CHECK(WkSchedHardErrorsDisabled(NULL));
    CHECK(!WvIoSetThreadHardErrorMode(TRUE));
}

/* Record 0184, section 4.2: no pass under an open floating-point pair, and
 * the scheduler's stops for a switch (0x100), a DPC (0x102) and a thread
 * (0x103) that leave one open. The stop is recorded here and returns. */
static ULONG fpuStops[0x110];
static VOID fpuHook(ULONG kind, ULONG_PTR p2, ULONG_PTR p3)
{
    (void)p2; (void)p3;
    if (kind < sizeof(fpuStops) / sizeof(fpuStops[0])) ++fpuStops[kind];
}
static int fpuDpcRan;
static VOID NTAPI fpuDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)a1; (void)a2;
    ++fpuDpcRan;
    if (context) ++WkFpuDepth;         /* returns with a pair open */
}
static VOID NTAPI fpuWaiter(PVOID context)
{
    LARGE_INTEGER t;
    t.QuadPart = context ? 0 : -10000;  /* a yield, or a 1 ms delay */
    ++WkFpuDepth;                       /* opens a pair, then waits */
    CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, &t);
    CALL(NTSTATUS (*)(NTSTATUS), "PsTerminateSystemThread")(STATUS_SUCCESS);
}
static VOID NTAPI fpuEnder(PVOID context)
{
    (void)context;
    ++WkFpuDepth;                       /* ends with a pair open */
    CALL(NTSTATUS (*)(NTSTATUS), "PsTerminateSystemThread")(STATUS_SUCCESS);
}
static void testFpuGuards(void)
{
    KDPC d;
    HANDLE h;
    CLIENT_ID client;
    VOID (*saved)(ULONG, ULONG_PTR, ULONG_PTR) = WkFpuStopHook;
    WkFpuStopHook = fpuHook;
    memset(fpuStops, 0, sizeof(fpuStops));
    WvKeInitializeDpc(&d, fpuDpc, NULL);
    CHECK(WvKeInsertQueueDpc(&d, NULL, NULL));
    WkFpuDepth = 1;
    CHECK(WkSchedPass() && !fpuDpcRan);           /* no pass while a pair is open */
    CHECK(!fpuStops[0x100]);
    Wk600FlushQueuedDpcs();                       /* nor the queue's drain, which stops */
    CHECK(fpuStops[0x100] == 1 && !fpuDpcRan && WkIrql == PASSIVE_LEVEL);
    WkFpuDepth = 0;
    Wk600FlushQueuedDpcs();
    CHECK(fpuDpcRan == 1 && !fpuStops[0x102]);
    WkFpuDepth = 1;
    Wk600FlushQueuedDpcs();                       /* nothing queued: nothing to run, no stop */
    CHECK(fpuStops[0x100] == 1);
    WkFpuDepth = 0;
    fpuStops[0x100] = 0;
    WkSchedPass();
    CHECK(fpuDpcRan == 1);
    WvKeInitializeDpc(&d, fpuDpc, (PVOID)1);
    CHECK(WvKeInsertQueueDpc(&d, NULL, NULL));
    WkSchedPass();
    CHECK(fpuDpcRan == 2 && fpuStops[0x102] == 1);
    WkFpuDepth = 0;
    CHECK(NT_SUCCESS(CALL(CREATE_THREAD, "PsCreateSystemThread")(&h, 0, NULL, NULL, &client, fpuWaiter, (PVOID)1)));
    WkSchedPass();
    CHECK(fpuStops[0x100] >= 1);                  /* the yield inside the pair */
    CHECK(WkSchedPass());                         /* and no pass while it stays open */
    WkFpuDepth = 0;                               /* the stop, undone for the test */
    WkSchedPass();
    closeHandle(h);
    fpuStops[0x100] = 0;
    CHECK(NT_SUCCESS(CALL(CREATE_THREAD, "PsCreateSystemThread")(&h, 0, NULL, NULL, &client, fpuWaiter, NULL)));
    WkSchedPass();
    CHECK(fpuStops[0x100] >= 1);                  /* the delay inside the pair */
    WkFpuDepth = 0;
    clockMs += 5;
    WkSchedPass();
    WkSchedPass();
    closeHandle(h);
    /* A waiter resumed by the same pass ended with its pair open (the stop,
     * undone for the test, did not end it). */
    fpuStops[0x103] = 0;
    WkFpuDepth = 0;
    CHECK(NT_SUCCESS(CALL(CREATE_THREAD, "PsCreateSystemThread")(&h, 0, NULL, NULL, &client, fpuEnder, NULL)));
    WkSchedPass();
    closeHandle(h);
    CHECK(fpuStops[0x103] == 1);
    WkFpuDepth = 0;
    WkFpuStopHook = saved;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "runtime")) {
        if (!WkSchedInitialize()) return 1;
        WkSchedPass();
        testRuntime();
        printf("runtime: %d checks, %d failures\n", checks, failures);
        return !!failures;
    }
    testNativeRegions();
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
    afterUnmask = checkSharedHardErrorMode;
    CHECK(WvIoSetThreadHardErrorMode(FALSE));
    CHECK(!afterUnmask && !masked && !WkSchedHardErrorsDisabled(NULL));
    nativeIdentity = CALL(PKTHREAD (*)(VOID), "KeGetCurrentThread")();
    WkSchedPass();                     /* the work thread parks */
    testFpuGuards();

    testDispatcherVersion(0x030a, FALSE);
    testWaitArray(FALSE);
    testDispatcherVersion(0x0403, TRUE);
    testBatchDispatcher();
    testWaitArray(TRUE);
    fast.Count = 1;
    testExternalFastMutex();
    memset(&fast, 0, sizeof(fast));

    testDispatcherVersion(0x0400, TRUE);
    testBatchDispatcher();
    testWaitArray(TRUE);
    testSchedulingNames();
    testSchedulingProbe();

    /* Low importance requests work at a low arrival rate or a full queue. */
    {
        SET_DPC_TARGET target = (SET_DPC_TARGET)
            WkVxdXpDpcLookup(FALSE, FALSE, "KeSetTargetProcessorDpc", same);
        int before = passRequests;
        WvKeInitializeDpc(&d1, dpcRoutine, (PVOID)9);
        d1.Number = 7;
        CHECK(target != NULL);
        if (target) {
            target(&d1, 1);
            CHECK(d1.Number == 33);
            target(&d1, 0);
            CHECK(d1.Number == 32);
        }
        CHECK((SET_DPC_TARGET)WkVxdXpDpcLookup(FALSE, TRUE,
            "KeSetTargetProcessorDpc", same) == target);
        CHECK(!WkVxdXpDpcLookup(TRUE, FALSE, "KeSetTargetProcessorDpc", same));
        vmmVersion = 0x040a;
        CHECK(!WkVxdXpDpcLookup(FALSE, FALSE, "KeSetTargetProcessorDpc", same));
        vmmVersion = 0x0400;
        CALL(SET_DPC_IMPORTANCE, "KeSetImportanceDpc")(&d1, LowImportance);
        CHECK(WvKeInsertQueueDpc(&d1, NULL, NULL));
        CHECK(passRequests == before + 1);
        masked = 1;
        WkSchedTick();
        CHECK(masked == 1);
        masked = 0;
        CHECK(passRequests == before + 2);
        WkSchedPass();
        CHECK(orderCount == 1 && order[0] == 9);
        orderCount = 0;
        {
            KDPC low[4];
            ULONG i;
            for (i = 0; i < 6; ++i) {
                CHECK(WvKeInsertQueueDpc(&d1, NULL, NULL));
                CHECK(WvKeRemoveQueueDpc(&d1));
            }
            WkSchedTick();
            before = passRequests;
            for (i = 0; i < 4; ++i) {
                WvKeInitializeDpc(&low[i], dpcRoutine, (PVOID)(ULONG_PTR)i);
                CALL(SET_DPC_IMPORTANCE, "KeSetImportanceDpc")(&low[i], LowImportance);
                CHECK(WvKeInsertQueueDpc(&low[i], NULL, NULL));
                CHECK(passRequests == before + (i == 3));
            }
            WkSchedPass();
            CHECK(orderCount == 4 && order[0] == 0 && order[3] == 3);
            orderCount = 0;
        }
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
            WkVxdXpDpcLookup(TRUE, FALSE, "KeAcquireSpinLock", same);
        VOID (NTAPI *release)(PKSPIN_LOCK, KIRQL) = (VOID (NTAPI *)(PKSPIN_LOCK, KIRQL))
            WkVxdXpDpcLookup(TRUE, FALSE, "KeReleaseSpinLock", same);
        LONG (FASTCALL *decrement)(PLONG) = (LONG (FASTCALL *)(PLONG))
            WkVxdXpDpcLookup(FALSE, FALSE, "Exfi386InterlockedDecrementLong", same);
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
    testPassLimit();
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
    requireMaskedPass = TRUE;
    CHECK(CALL(RELEASE_SEM, "KeReleaseSemaphore")(&sem, 0, 2, FALSE) == 0);
    requireMaskedPass = FALSE;
    CHECK(!masked);
    WkSchedPass();
    CHECK(semTaken == 3 && sem.Header.SignalState == 0);

    /* Mutexes: exclusion and recursion. */
    CALL(INIT_MUTEX, "KeInitializeMutex")(&mutex, 0);
    WkSchedCreateThread(mutexUser, NULL, NULL);
    WkSchedCreateThread(mutexUser, NULL, NULL);
    runFor(10);
    CHECK(mutexRounds == 6 && maxInside == 1 && mutex.Header.SignalState == 1 && !mutex.OwnerThread);
    testDispatcherReleases(&due);
    testWaitStates();
    testReleaseMask();
    testUnlistedNativeMutant();
    CHECK(WvKfRaiseIrql(HIGH_LEVEL) == PASSIVE_LEVEL && masked);
    CHECK(WvKfRaiseIrql(APC_LEVEL) == HIGH_LEVEL && WkIrql == APC_LEVEL && !masked);
    WvKfLowerIrql(HIGH_LEVEL);
    CHECK(WkIrql == HIGH_LEVEL && masked);
    WvKfLowerIrql(PASSIVE_LEVEL);
    CHECK(WkIrql == PASSIVE_LEVEL && !masked);

    /* Fast mutexes. */
    fast.Count = 1; fast.Owner = NULL; fast.Contention = 0;
    WvKeInitializeEvent(&fast.Event, SynchronizationEvent, FALSE);
    WkSchedCreateThread(fastUser, NULL, NULL);
    WkSchedCreateThread(fastUser, NULL, NULL);
    WkSchedCreateThread(fastUser, NULL, NULL);
    runFor(30);
    CHECK(fastRounds == 12 && fastMax == 1 && fast.Count == 1 && fast.Contention > 0);
    testExternalFastMutex();
    CHECK(WkIrql == PASSIVE_LEVEL);

    guarded.Count = 1;
    Wk600InitializeGate(&guarded.Event);
    CHECK(WkSchedCreateThread(guardedUser, NULL, NULL) == STATUS_SUCCESS);
    CHECK(WkSchedCreateThread(guardedUser, NULL, NULL) == STATUS_SUCCESS);
    WkSchedPass();
    CHECK(!Wk600GuardedRegion(0) && guarded.Contention == 1 && !guardedRounds);
    runFor(5);
    CHECK(guardedRounds == 2 && guarded.Count == 1 && guarded.Contention == 1 && !guarded.Owner);
    CHECK(Wk600TryMutex(&guarded) && WkIrql == PASSIVE_LEVEL);
    Wk600ReleaseMutex(&guarded);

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

    testRuntime();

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
    gatewayIdentities();

    {
        ULONG savedVersion = vmmVersion;
        long before = contextsOut;
        vmmVersion = 0x030a;
        contextFail = 1;
        poisonNextPool = TRUE;
        CHECK(WkSchedEntry(legacyGateway, NULL) == (ULONG)STATUS_INSUFFICIENT_RESOURCES);
        CHECK(contextsOut == before);
        poisonNextPool = TRUE;
        CHECK(WkSchedEntry(legacyGateway, NULL) == 5);
        WkSchedDestroyThread(WkPlatCurrentThread());
        CHECK(contextsOut == before);
        vmmVersion = savedVersion;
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
            WvKeClearEvent(&zeroed);
            WvKeSetEvent(&zeroed, 0, FALSE);
            WkSchedPass();
            CHECK(zeroedStatus == STATUS_SUCCESS);
        }
    }

    CHECK(blocksOut == 0);
    /* Every thread made here has ended or waits forever: the work thread,
     * one mutex-free waiter set; count only what must be gone. */
    testHeldMutants();
    testHeldTable();
    testWdm600Scheduler();
    testWorkerAvailability();
    testLegacyWorkOff(0x030a, FALSE);
    testLegacyWorkOff(0x0400, TRUE);
    testTickPublication();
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
