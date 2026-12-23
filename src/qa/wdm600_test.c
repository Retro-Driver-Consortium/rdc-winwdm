/* Host test of the WDM 6.00 export table and the loader's tier gate.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_plat31.h"
#include "wdm600.h"
#include "wdm600irq.h"
#include "wdmcpu.h"
#include "wdxpversion.h"
#include "wdm_csq.h"
#include "wkcc.h"
#include <limits.h>

static ULONG vmmVersion = 0x0400;
BOOLEAN WkPlat31IsWindows95(VOID)
{
    return vmmVersion >= 0x0400 && vmmVersion < 0x040A;
}

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* Includes the 46 tier A identifiers, 41 tier B identifiers, sscanf_s
 * (record 0086, amendment 6), the ten names of amendment 8 and the five
 * portable additions of record 0083 section 10 and the 26 phase 2 names
 * of section 11 (five of them on 95 and the 98 family only), and the
 * 9x companion resource release. */
enum { NameCount = 130 };
static int used[NameCount];

static PVOID api(const char *name)
{
    unsigned i;
    for (i = 0; i < NameCount && Wk600Exports[i].Name; ++i) {
        if (strcmp(name, Wk600Exports[i].Name)) continue;
        used[i] = 1;
        PVOID found = WkLoaderLookup600(Wk600Exports, FALSE, WK_WDM_IMPLEMENTED_600, name);
        if (found) return found;
        break;
    }
    fprintf(stderr, "missing export: %s\n", name);
    exit(1);
}

static BOOLEAN NTAPI baseAreApcsDisabled(VOID) { return FALSE; }

static void testGuardedImport(VOID)
{
    typedef VOID (NTAPI *ACTION)(VOID);
    typedef BOOLEAN (NTAPI *QUERY)(VOID);
    static const WK_EXPORT base[] = {
        { "KeAreApcsDisabled", (PVOID)baseAreApcsDisabled }, { NULL, NULL }
    };
    static const WK_EXPORT *const tables[] = { base, NULL };
    QUERY apcs = (QUERY)WkLoaderLookupWdm(tables, Wk600Exports, FALSE,
        TRUE, 0x600, "KeAreApcsDisabled");
    QUERY all = (QUERY)api("KeAreAllApcsDisabled");
    ACTION enter = (ACTION)api("KeEnterGuardedRegion");
    ACTION leave = (ACTION)api("KeLeaveGuardedRegion");

    CHECK(WkLoaderLookupWdm(tables, Wk600Exports, FALSE,
        TRUE, 0x120, "KeAreApcsDisabled") == (PVOID)baseAreApcsDisabled);
    enter();
    CHECK(all() && apcs());
    leave();
    CHECK(!all() && !apcs());
}

static void testResolver(void)
{
    static const WK_EXPORT *const base[] = { NULL };
    static const ULONG capped[] = { 0x100, 0x105, 0x110, 0x120 };
    unsigned i, j;

    for (i = 0; i < NameCount && Wk600Exports[i].Name; ++i) {
        const char *name = Wk600Exports[i].Name;
        CHECK(Wk600Exports[i].Address);
        CHECK(WkLoaderLookupTables(base, FALSE, name) == NULL);
        CHECK(WkLoaderLookupTables(base, TRUE, name) == NULL);
        for (j = 0; j < sizeof(capped) / sizeof(capped[0]); ++j)
            CHECK(WkLoaderLookup600(Wk600Exports, FALSE, capped[j], name) == NULL);
        CHECK(WkLoaderLookup600(Wk600Exports, FALSE, 0x600, name) == Wk600Exports[i].Address);
        CHECK(WkLoaderLookup600(Wk600Exports, TRUE, 0x600, name) == NULL);
        vmmVersion = 0x040a;
        CHECK(WkLoaderLookup600(Wk600Exports, FALSE, 0x600, name) == NULL);
        vmmVersion = 0x0400;
    }
    CHECK(i == NameCount && !Wk600Exports[i].Name && !Wk600Exports[i].Address);
    for (i = 0; Wk600VersionExports[i].Name; ++i) {
        const char *name = Wk600VersionExports[i].Name;
        vmmVersion = 0x0403;
        CHECK(!WkLoaderLookupVersions(Wk600VersionExports, FALSE, FALSE, name));
        CHECK(WkLoaderLookupVersions(Wk600VersionExports, FALSE, TRUE, name) ==
            Wk600VersionExports[i].Address);
        CHECK(!WkLoaderLookupVersions(Wk600VersionExports, TRUE, TRUE, name));
        vmmVersion = 0x040a;
        CHECK(!WkLoaderLookupVersions(Wk600VersionExports, FALSE, TRUE, name));
    }
    vmmVersion = 0x0400;
    CHECK(!WkLoaderLookupTables((const WK_EXPORT *const[]){
        (const WK_EXPORT *)Wk600VersionExports, NULL }, FALSE, "RtlIsNtDdiVersionAvailable"));
    CHECK(!WkLoaderLookupTables((const WK_EXPORT *const[]){
        (const WK_EXPORT *)Wk600VersionExports, NULL }, TRUE, "RtlIsServicePackVersionInstalled"));
    CHECK(WkLoaderLookup600(Wk600Exports, FALSE, 0x600, "keareapcsdisabled") == api("KeAreApcsDisabled"));
    CHECK(WkLoaderLookup600(Wk600Exports, FALSE, 0x600, "KeAreApcs") == NULL);
    CHECK(!WkLoaderLookupTables(base, FALSE, "ExSystemTimeToLocalTime"));
    CHECK(WkLoaderLookupTables(base, TRUE, "ExSystemTimeToLocalTime") == WkApproximateExports[0].Address);
}

const WK_EXPORT WkMemoryApproximateExports[] = { { NULL, NULL } };
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info) { memset(info, 0, sizeof(*info)); }

/* This fixture resolves approximations. Their platform calls are exercised by vmm_approx_test. */
ULONG WkPlatDisable(VOID) { abort(); }
VOID WkPlatRestore(ULONG flags) { (void)flags; abort(); }
ULONG WkPlatTimerIncrement95(VOID) { abort(); }
ULONG NTAPI WkVxdSetTimerResolution(ULONG desired, BOOLEAN set) { (void)desired; (void)set; abort(); }
VOID NTAPI WvKeQuerySystemTime(PLARGE_INTEGER time) { (void)time; abort(); }
ULONG WK_CDECL WkPlatTestFdiv(VOID) { abort(); }
ULONG WK_CDECL WkPlatReadTscLow(VOID) { abort(); }
ULONG WkPlatPortRead(USHORT port, ULONG width) { (void)port; (void)width; abort(); }
VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value) { (void)port; (void)width; (void)value; abort(); }
VOID WkPlatPrefetchLeaf(ULONG leaf, PULONG registers) { (void)leaf; (void)registers; abort(); }
VOID WkPlatPrefetchHint(ULONG_PTR address) { (void)address; abort(); }
ULONG WK_CDECL WkPlatFpuEmulated(VOID) { abort(); }
LONG WkPlatRegOpenKey(WK_HKEY root, PCSTR path, WK_HKEY *key)
{
    (void)root; (void)path; (void)key;
    abort();
}
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    (void)key; (void)name; (void)type; (void)data; (void)bytes;
    abort();
}
LONG WkPlatRegCloseKey(WK_HKEY key) { (void)key; abort(); }

static ULONG reported;
ULONG Wk600ReportedLevel(VOID) { return reported; }
ULONGLONG Wk600InterruptTime(VOID) { return UINT64_C(0x123456789); }
NTSTATUS Wk600ExpandStack(WK_600_CALLOUT routine, PVOID argument, SIZE_T bytes)
{
    CHECK(bytes == 4096);
    routine(argument);
    return STATUS_SUCCESS;
}
static _Thread_local GUID threadActivity;
NTSTATUS Wk600ThreadActivity(PVOID previous, const VOID *next)
{
    if (previous) *(GUID *)previous = threadActivity;
    if (next) threadActivity = *(const GUID *)next;
    return STATUS_SUCCESS;
}
ULONG Wk600IoSpaceActive(PHYSICAL_ADDRESS start, SIZE_T bytes)
{
    CHECK(start.QuadPart == 0x1000);
    return bytes == 16;
}
NTSTATUS Wk600InterfaceProperty(PUNICODE_STRING link, ULONG id, ULONG size,
    PVOID data, PULONG required)
{
    CHECK(link && id == 3);
    *required = 1;
    if (!size) return STATUS_BUFFER_TOO_SMALL;
    *(PUCHAR)data = 0xff;
    return STATUS_SUCCESS;
}

typedef BOOLEAN (NTAPI *VERSION_QUERY)(ULONG);
typedef ULONG (NTAPI *ACTIVE_COUNT)(KAFFINITY *);
typedef ULONG (NTAPI *GROUP_COUNT)(USHORT);
typedef ULONG (NTAPI *MAXIMUM_COUNT)(VOID);
typedef USHORT (NTAPI *ACTIVE_GROUPS)(VOID);
typedef ULONG (NTAPI *CURRENT_NUMBER)(WK_600_PROCESSOR_NUMBER *);

static void testVersionsAndCpu(void)
{
    static const ULONG levels[] = { 0x100, 0x105, 0x110, 0x120, 0x600 };
    static const ULONG base[] = { 0x05000000, 0x05000000, 0x05000000, 0x05010000, 0x06010000 };
    VERSION_QUERY version = (VERSION_QUERY)api("RtlIsNtDdiVersionAvailable");
    VERSION_QUERY sp = (VERSION_QUERY)api("RtlIsServicePackVersionInstalled");
    ACTIVE_COUNT active = (ACTIVE_COUNT)api("KeQueryActiveProcessorCount");
    GROUP_COUNT activeEx = (GROUP_COUNT)api("KeQueryActiveProcessorCountEx");
    GROUP_COUNT maximumEx = (GROUP_COUNT)api("KeQueryMaximumProcessorCountEx");
    CURRENT_NUMBER current = (CURRENT_NUMBER)api("KeGetCurrentProcessorNumberEx");
    WK_600_PROCESSOR_NUMBER number = { 1, 2, 3 };
    KAFFINITY affinity = 0;
    static const ULONG builds[] = { 2195, 2195, 2195, 2600, 7601 };
    const WK_EXPORT *const versions[] = { (const WK_EXPORT *)Wk600VersionExports, NULL };
    NTSTATUS (NTAPI *get)(WK_XP_VERSION *) = WkLoaderLookupTables(versions, FALSE, "RtlGetVersion");
    BOOLEAN (NTAPI *ps)(PULONG, PULONG, PULONG, PUNICODE_STRING) =
        WkLoaderLookupTables(versions, FALSE, "PsGetVersion");
    NTSTATUS (NTAPI *verify)(WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS) =
        WkLoaderLookupTables(versions, FALSE, "RtlVerifyVersionInfo");
    unsigned i;

    for (i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        WK_XP_VERSION_EX reply = { .Basic.Size = sizeof(reply) };
        WK_XP_CONDITIONS mask = 0;
        static const WCHAR spText[] = { 'S','e','r','v','i','c','e',' ','P','a','c','k',' ','1',0 };
        ULONG major, minor, build, field;
        UNICODE_STRING csd;
        BOOLEAN win7 = levels[i] == 0x600;
        reported = levels[i];
        int wdm = WkXpWdmVersionAvailable(reported, 6, 0);
        NTSTATUS status = get(&reply.Basic);
        BOOLEAN ntddi = version(0x06010000);
        CHECK(wdm == win7 && status == STATUS_SUCCESS && ntddi == win7);
        CHECK(version(0x06010100) == win7 && !version(0x06010200));
        CHECK(!sp(0x06000000) && sp(0x06010000) == win7);
        CHECK(sp(0x06010100) == win7 && !sp(0x06010200) && !sp(0x06020000));
        CHECK(!WkXpWdmVersionAvailable(reported, 6, 1));
        CHECK(WkXpWdmVersionAvailable(reported, 1, 10) == (levels[i] >= 0x10a));
        CHECK(reply.Basic.Major == (base[i] >> 24) && reply.Basic.Minor == ((base[i] >> 16) & 255));
        CHECK(reply.Basic.Build == builds[i] && reply.Basic.Platform == 2);
        CHECK(reply.ServicePackMajor == win7 && !reply.ServicePackMinor && reply.ProductType == 1);
        CHECK(!ps(&major, &minor, &build, &csd));
        CHECK(major == reply.Basic.Major && minor == reply.Basic.Minor && build == builds[i]);
        CHECK(win7 ? csd.Length == 28 && !memcmp(csd.Buffer, spText, sizeof(spText)) &&
                     !memcmp(reply.Basic.Csd, spText, sizeof(spText)) :
                     !csd.Length && !reply.Basic.Csd[0]);
        for (field = 1; field <= 128; field <<= 1)
            mask = WkXpSetCondition(mask, field, field == 64 ? 6 : 1);
        CHECK(verify(&reply, 255, mask) == STATUS_SUCCESS);
        ++reply.ServicePackMajor;
        CHECK(verify(&reply, 255, mask) == (NTSTATUS)0xc0000059);
        CHECK(version(base[i]) && version(base[i] - 1));
        CHECK(!version(base[i] + (win7 ? 0x101 : 1)));
        CHECK(sp(base[i]) && sp(base[i] + 0x100) == win7 && !sp(0x05000100));
        CHECK(!sp(base[i] + 0x10000) && sp(0x06010000) == win7 && !sp(0x06010200));
    }
    CHECK(active(&affinity) == 1 && affinity == 1 && active(NULL) == 1);
    CHECK(activeEx(0) == 1 && activeEx(0xffff) == 1 && activeEx(1) == 0);
    CHECK(maximumEx(0) == 1 && maximumEx(0xffff) == 1 && maximumEx(1) == 0);
    CHECK(((MAXIMUM_COUNT)api("KeQueryMaximumProcessorCount"))() == 1);
    CHECK(((ACTIVE_GROUPS)api("KeQueryActiveGroupCount"))() == 1);
    CHECK(current(&number) == 0 && !number.Group && !number.Number && !number.Reserved);
    CHECK(current(NULL) == 0);
}

static _Thread_local ULONG guardedDepth;
static pthread_mutex_t gateLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gateReady = PTHREAD_COND_INITIALIZER;
static pthread_cond_t contenderReady = PTHREAD_COND_INITIALIZER;

ULONG Wk600GuardedRegion(LONG change)
{
    if (change > 0) ++guardedDepth;
    else if (change < 0 && guardedDepth) --guardedDepth;
    return guardedDepth;
}
VOID Wk600InitializeGate(PKEVENT gate) { gate->Header.SignalState = 0; }

BOOLEAN Wk600TryMutex(PFAST_MUTEX mutex)
{
    BOOLEAN got;
    pthread_mutex_lock(&gateLock);
    got = mutex->Count == 1;
    if (got) mutex->Count = 0;
    pthread_mutex_unlock(&gateLock);
    return got;
}

VOID FASTCALL Wk600AcquireMutex(PFAST_MUTEX mutex)
{
    pthread_mutex_lock(&gateLock);
    if (!mutex->Count) {
        ++mutex->Contention;
        pthread_cond_signal(&contenderReady);
        while (!mutex->Count) pthread_cond_wait(&gateReady, &gateLock);
        --mutex->Contention;
    }
    mutex->Count = 0;
    pthread_mutex_unlock(&gateLock);
}

VOID FASTCALL Wk600ReleaseMutex(PFAST_MUTEX mutex)
{
    pthread_mutex_lock(&gateLock);
    mutex->Count = 1;
    pthread_cond_signal(&gateReady);
    pthread_mutex_unlock(&gateLock);
}

typedef VOID (FASTCALL *MUTEX_ACTION)(PFAST_MUTEX);
typedef BOOLEAN (FASTCALL *MUTEX_TRY)(PFAST_MUTEX);
typedef BOOLEAN (NTAPI *APC_QUERY)(VOID);
typedef VOID (NTAPI *ACTION)(VOID);

typedef struct {
    PFAST_MUTEX mutex;
    MUTEX_ACTION acquire, release;
    APC_QUERY disabled;
    int before, held, after;
} CONTENDER;

static void *contend(void *argument)
{
    CONTENDER *contender = argument;
    contender->before = contender->disabled();
    contender->acquire(contender->mutex);
    contender->held = contender->disabled();
    contender->release(contender->mutex);
    contender->after = contender->disabled();
    return NULL;
}

static void testGuardedMutex(void)
{
    FAST_MUTEX mutex;
    ACTION enter = (ACTION)api("KeEnterGuardedRegion"), leave = (ACTION)api("KeLeaveGuardedRegion");
    APC_QUERY disabled = (APC_QUERY)api("KeAreApcsDisabled"), all = (APC_QUERY)api("KeAreAllApcsDisabled");
    MUTEX_ACTION init = (MUTEX_ACTION)api("KeInitializeGuardedMutex");
    MUTEX_ACTION acquire = (MUTEX_ACTION)api("KeAcquireGuardedMutex");
    MUTEX_ACTION release = (MUTEX_ACTION)api("KeReleaseGuardedMutex");
    MUTEX_ACTION unsafeAcquire = (MUTEX_ACTION)api("KeAcquireGuardedMutexUnsafe");
    MUTEX_ACTION unsafeRelease = (MUTEX_ACTION)api("KeReleaseGuardedMutexUnsafe");
    MUTEX_TRY try = (MUTEX_TRY)api("KeTryToAcquireGuardedMutex");
    CONTENDER waiter = { &mutex, acquire, release, all, -1, -1, -1 };
    pthread_t thread;

    memset(&mutex, 0x55, sizeof(mutex));
    init(&mutex);
    CHECK(mutex.Count == 1 && !mutex.Owner && !mutex.Contention && !mutex.Event.Header.SignalState);
    CHECK(!disabled() && !all());
    enter();
    enter();
    CHECK(disabled() && all() && guardedDepth == 2);
    leave();
    CHECK(disabled() && all() && guardedDepth == 1);
    leave();
    CHECK(!disabled() && !all());
    unsafeAcquire(&mutex);
    CHECK(!try(&mutex) && !all());
    unsafeRelease(&mutex);
    CHECK(try(&mutex) && all() && guardedDepth == 1);
    release(&mutex);
    CHECK(!all());

    acquire(&mutex);
    CHECK(!try(&mutex) && guardedDepth == 1);
    if (pthread_create(&thread, NULL, contend, &waiter)) exit(1);
    pthread_mutex_lock(&gateLock);
    while (!mutex.Contention) pthread_cond_wait(&contenderReady, &gateLock);
    CHECK(mutex.Count == 0 && mutex.Contention == 1 && all());
    pthread_mutex_unlock(&gateLock);
    release(&mutex);
    if (pthread_join(thread, NULL)) exit(1);
    CHECK(!waiter.before && waiter.held == 1 && !waiter.after);
    CHECK(mutex.Count == 1 && !mutex.Contention && !all());
}

static KIRQL workerIrql;
static int references, workRuns;
static PWORK_QUEUE_ITEM queued;
static PVOID expectedObject;
static VOID (NTAPI *uninitialize)(PVOID);

KIRQL WkSvcLock(VOID) { KIRQL old = workerIrql; CHECK(old <= DISPATCH_LEVEL); workerIrql = DISPATCH_LEVEL; return old; }
VOID WkSvcUnlock(KIRQL old) { workerIrql = old; }
VOID Wk600ReferenceObject(PVOID object) { CHECK(object == expectedObject); ++references; }
/* The adopted driver object a hold references (testHoldImage), dropped by
 * the worker after the device. */
static int holdDriver, driverDrops;
VOID Wk600DereferenceObject(PVOID object)
{
    if (object == &holdDriver) {
        CHECK(!references);     /* the device went first, the driver last */
        ++driverDrops;
        return;
    }
    CHECK(object == expectedObject);
    --references;
}

static ULONG workMasked;
static BOOLEAN workerAvailable = TRUE;
static int duplicateWorkStops;
static VOID NTAPI stopDuplicateWork(ULONG code, ULONG_PTR reason, ULONG_PTR item, ULONG_PTR type, ULONG_PTR extra)
{
    CHECK(code == 0xe4 && reason == 1 && item && type == DelayedWorkQueue && !extra);
    ++duplicateWorkStops;
}
BOOLEAN Wk600WorkerAvailable(VOID) { return workerAvailable; }
ULONG Wk600WorkLock(VOID) { ULONG old = workMasked; workMasked = 1; return old; }
VOID Wk600WorkUnlock(ULONG token) { workMasked = token; }
VOID Wk600SignalWork(VOID) { CHECK(!workMasked); }

VOID Wk600QueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(!queued && type == DelayedWorkQueue && workMasked);
    queued = item;
}

static void runQueuedWork(void)
{
    PWORK_QUEUE_ITEM work = queued;
    CHECK(work);
    if (!work) return;
    queued = NULL;
    work->WorkerRoutine(work->Parameter);
}

static VOID NTAPI work(PVOID object, PVOID context, PVOID item)
{
    CHECK(object == expectedObject && context == &workRuns && references == 1);
    CHECK(workerIrql == PASSIVE_LEVEL && item != NULL);
    ++workRuns;
    uninitialize(item);
}

typedef VOID (NTAPI *WORK_INIT)(PVOID, PVOID);
typedef VOID (NTAPI *WORK_QUEUE)(PVOID, WK_600_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID);
typedef BOOLEAN (NTAPI *WORK_TRY)(PVOID, WK_600_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID);

static void testWork(void)
{
    ULONG bytes = ((MAXIMUM_COUNT)api("IoSizeofWorkItem"))();
    WORK_INIT initialize = (WORK_INIT)api("IoInitializeWorkItem");
    WORK_QUEUE queue = (WORK_QUEUE)api("IoQueueWorkItemEx");
    WORK_TRY try = (WORK_TRY)api("IoTryQueueWorkItem");
    PVOID item = malloc(bytes);
    DEVICE_OBJECT object;

    if (!item) exit(1);
    CHECK(bytes == sizeof(WK_600_WORK_ITEM));
    expectedObject = &object;
    uninitialize = (VOID (NTAPI *)(PVOID))api("IoUninitializeWorkItem");
    workerIrql = DISPATCH_LEVEL + 1;
    initialize(&object, item);
    uninitialize(item);
    CHECK(workerIrql == DISPATCH_LEVEL + 1);
    workerIrql = PASSIVE_LEVEL;
    initialize(&object, item);
    workerAvailable = FALSE;
    CHECK(!try(item, work, DelayedWorkQueue, &workRuns) && !queued && !references);
    workerAvailable = TRUE;
    CHECK(try(item, work, DelayedWorkQueue, &workRuns));
    CHECK(workRuns == 0 && queued != NULL && references == 1);
    CHECK(!try(item, work, DelayedWorkQueue, NULL));
    CHECK(duplicateWorkStops == 1);
    runQueuedWork();
    CHECK(workRuns == 1 && !queued && references == 0);
    CHECK(!try(item, work, DelayedWorkQueue, NULL));
    initialize(&object, item);
    queue(item, work, DelayedWorkQueue, &workRuns);
    runQueuedWork();
    CHECK(workRuns == 2 && references == 0);
    free(item);
}

static IO_CSQ *lockedCsq;
static PIRP inserted;
static PVOID insertArg;

VOID IoReleaseCancelSpinLock(KIRQL irql) { (void)irql; CHECK(0); }

static void csqAcquire(PIO_CSQ csq, PKIRQL irql) { CHECK(!lockedCsq); lockedCsq = csq; *irql = 0; }
static void csqRelease(PIO_CSQ csq, KIRQL irql) { CHECK(lockedCsq == csq && irql == 0); lockedCsq = NULL; }
static NTSTATUS csqInsert(PIO_CSQ csq, PIRP irp, PVOID argument)
{
    CHECK(lockedCsq == csq && argument == insertArg);
    if (!argument) return STATUS_INVALID_PARAMETER;
    inserted = irp;
    return STATUS_SUCCESS;
}
static void csqRemove(PIO_CSQ csq, PIRP irp) { CHECK(lockedCsq == csq && inserted == irp); inserted = NULL; }
static PIRP csqPeek(PIO_CSQ csq, PIRP irp, PVOID argument) { (void)csq; (void)irp; (void)argument; return inserted; }
static void csqCanceled(PIO_CSQ csq, PIRP irp) { (void)csq; (void)irp; CHECK(0); }

typedef NTSTATUS (NTAPI *CSQ_INIT)(PIO_CSQ, PIO_CSQ_INSERT_IRP_EX, PIO_CSQ_REMOVE_IRP,
    PIO_CSQ_PEEK_NEXT_IRP, PIO_CSQ_ACQUIRE_LOCK, PIO_CSQ_RELEASE_LOCK, PIO_CSQ_COMPLETE_CANCELED_IRP);
typedef NTSTATUS (NTAPI *CSQ_INSERT)(PIO_CSQ, PIRP, PIO_CSQ_IRP_CONTEXT, PVOID);

static void testCsq(void)
{
    CSQ_INIT init = (CSQ_INIT)api("IoCsqInitializeEx");
    CSQ_INSERT insert = (CSQ_INSERT)api("IoCsqInsertIrpEx");
    IO_CSQ queue;
    IO_CSQ_IRP_CONTEXT context;
    struct { IRP irp; IO_STACK_LOCATION stack; } request = { 0 };

    request.irp.Tail.Overlay.CurrentStackLocation = &request.stack;
    CHECK(init(&queue, csqInsert, csqRemove, csqPeek, csqAcquire, csqRelease, csqCanceled) == STATUS_SUCCESS);
    CHECK(queue.Type == IO_TYPE_CSQ_EX);
    CHECK(insert(&queue, &request.irp, &context, NULL) == STATUS_INVALID_PARAMETER && !context.Irp);
    insertArg = &queue;
    CHECK(insert(&queue, &request.irp, &context, insertArg) == STATUS_SUCCESS);
    CHECK(context.Irp == &request.irp && context.Csq == &queue && inserted == &request.irp);
    CHECK(request.stack.Control & SL_PENDING_RETURNED);
    CHECK(WkIoCsqRemoveIrp(&queue, &context) == &request.irp && !inserted);
}

static KINTERRUPT interruptObject;
static DEVICE_OBJECT pdo;
static int connectCount, disconnectCount, haveLine = 1;
static NTSTATUS connectStatus;
static KIRQL expectSync;
static ULONG expectVector;
static int expectFloating, expectShared;
static KINTERRUPT_MODE expectMode;
static KSPIN_LOCK spin;

static BOOLEAN NTAPI isr(PKINTERRUPT interrupt, PVOID context)
{
    (void)interrupt; (void)context; CHECK(0); return FALSE;
}

NTSTATUS Wk600InterruptLine(PDEVICE_OBJECT device, WK_600_IRQ *line)
{
    CHECK(device == &pdo);
    if (!haveLine) return STATUS_NOT_FOUND;
    if (haveLine > 1) return STATUS_NOT_SUPPORTED;
    line->Vector = 11;
    line->Irql = 4;
    line->Latched = TRUE;
    line->Shared = FALSE;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI Wk600ConnectInterrupt(PKINTERRUPT *result, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    ++connectCount;
    CHECK(result != NULL && routine == isr && context == &pdo && lock == &spin);
    CHECK(vector == expectVector && irql == 4 && synchronize == expectSync && mode == expectMode);
    CHECK(share == expectShared && mask == 1 && floating == expectFloating);
    if (NT_SUCCESS(connectStatus)) *result = &interruptObject;
    return connectStatus;
}

VOID NTAPI Wk600DisconnectInterrupt(PKINTERRUPT object)
{
    CHECK(object == &interruptObject);
    ++disconnectCount;
}

typedef NTSTATUS (NTAPI *CONNECT)(WK_600_CONNECT *);
typedef VOID (NTAPI *DISCONNECT)(WK_600_DISCONNECT *);

static void testInterrupt(void)
{
    CONNECT connect = (CONNECT)api("IoConnectInterruptEx");
    DISCONNECT disconnect = (DISCONNECT)api("IoDisconnectInterruptEx");
    WK_600_CONNECT p = { 0 };
    WK_600_DISCONNECT d;
    WK_600_FULLY_SPECIFIED translated;
    PKINTERRUPT result = NULL;

    p.Version = WK_600_CONNECT_FULLY;
    p.u.fully = (WK_600_FULLY_SPECIFIED){ &pdo, &result, isr, &pdo, &spin, 5, TRUE, TRUE, 9, 4,
        LevelSensitive, 1, 0 };
    translated = p.u.fully;
    expectVector = 9; expectSync = 5; expectMode = LevelSensitive;
    expectFloating = expectShared = TRUE;
    CHECK(connect(&p) == STATUS_SUCCESS && result == &interruptObject);
    d.Version = p.Version; d.Context = result;
    disconnect(&d);
    p.Version = WK_600_CONNECT_GROUP;
    CHECK(connect(&p) == STATUS_SUCCESS && connectCount == 2);
    p.u.fully.Group = 1;
    CHECK(connect(&p) == STATUS_INVALID_PARAMETER && connectCount == 2);

    p.Version = WK_600_CONNECT_LINE;
    p.u.line = (WK_600_LINE_BASED){ &pdo, &result, isr, &pdo, &spin, 0, FALSE };
    expectVector = 11; expectSync = 4; expectMode = Latched;
    expectFloating = expectShared = FALSE;
    CHECK(connect(&p) == STATUS_SUCCESS && connectCount == 3);
    haveLine = 0;
    result = NULL;
    CHECK(connect(&p) == STATUS_NOT_FOUND && p.Version == WK_600_CONNECT_FULLY);
    CHECK(!result && connectCount == 3);
    p.Version = WK_600_CONNECT_LINE;
    haveLine = 2;
    CHECK(connect(&p) == STATUS_NOT_SUPPORTED && p.Version == WK_600_CONNECT_FULLY);
    CHECK(!result && connectCount == 3);
    haveLine = 1;

    p.Version = WK_600_CONNECT_MESSAGE;
    p.u.message = (WK_600_MESSAGE_BASED){ &pdo, &result, NULL, &pdo, &spin, 6, TRUE, NULL };
    CHECK(connect(&p) == STATUS_NOT_SUPPORTED && p.Version == WK_600_CONNECT_FULLY);
    CHECK(!result && connectCount == 3);
    p.Version = WK_600_CONNECT_FULLY;
    p.u.fully = translated;
    expectVector = 9; expectSync = 5; expectMode = LevelSensitive;
    expectFloating = expectShared = TRUE;
    CHECK(connect(&p) == STATUS_SUCCESS && result == &interruptObject && connectCount == 4);
    d.Version = p.Version; d.Context = result;
    disconnect(&d);

    p.Version = WK_600_CONNECT_MESSAGE;
    p.u.message = (WK_600_MESSAGE_BASED){ &pdo, &result, NULL, &pdo, &spin, 6, TRUE, isr };
    expectVector = 11; expectMode = Latched; expectShared = FALSE;
    expectSync = 6; expectFloating = TRUE;
    connectStatus = STATUS_INSUFFICIENT_RESOURCES;
    CHECK(connect(&p) == connectStatus && p.Version == WK_600_CONNECT_MESSAGE);
    connectStatus = STATUS_SUCCESS;
    CHECK(connect(&p) == STATUS_SUCCESS && p.Version == WK_600_CONNECT_LINE && connectCount == 6);
    d.Version = p.Version; d.Context = result;
    disconnect(&d);
    CHECK(disconnectCount == 3);
    p.Version = 99;
    CHECK(connect(&p) == STATUS_NOT_SUPPORTED && p.Version == WK_600_CONNECT_GROUP);
}

static int liveRegistrations, failAllocation;
static BOOLEAN nativeWorkSize;

typedef PVOID (NTAPI *WORK_ALLOCATE)(PDEVICE_OBJECT);
typedef VOID (NTAPI *WORK_FREE)(PVOID);
typedef VOID (NTAPI *WORK_LEGACY_QUEUE)(PVOID, WK_600_LEGACY_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID);

static WORK_FREE freeWork;
static PVOID allocatedWork;
static int allocatedWorkRuns;

static VOID NTAPI checkAllocatedWork(PVOID object, PVOID context, PVOID item)
{
    CHECK(object == expectedObject && context == &allocatedWorkRuns);
    CHECK(item == allocatedWork && references == 1 && !workMasked);
    ++allocatedWorkRuns;
}

static VOID NTAPI freeLegacyWork(PDEVICE_OBJECT device, PVOID context)
{
    CHECK(device == expectedObject && context == &allocatedWorkRuns);
    CHECK(references == 1 && !workMasked && liveRegistrations == 1);
    ++allocatedWorkRuns;
    freeWork(allocatedWork);
    allocatedWork = NULL;
}

static void testAllocatedWork(void)
{
    WORK_ALLOCATE allocate = (WORK_ALLOCATE)Wk600LookupWorkItemOverride("IoAllocateWorkItem");
    WORK_LEGACY_QUEUE queue = (WORK_LEGACY_QUEUE)Wk600LookupWorkItemOverride("IoQueueWorkItem");
    WORK_QUEUE queueEx = (WORK_QUEUE)api("IoQueueWorkItemEx");
    DEVICE_OBJECT object;
    WK_600_WORK_ITEM callerStorage;

    freeWork = (WORK_FREE)Wk600LookupWorkItemOverride("IoFreeWorkItem");
    CHECK(allocate && queue && freeWork);
    if (!allocate || !queue || !freeWork) return;
    CHECK(!Wk600LookupWorkItemOverride(NULL));
    CHECK(!Wk600LookupWorkItemOverride("IoQueueWorkItemEx"));
    expectedObject = &object;

    failAllocation = 1;
    CHECK(!allocate(&object) && !liveRegistrations);
    failAllocation = 0;
    allocatedWork = allocate(&object);
    CHECK(allocatedWork && liveRegistrations == 1);
    if (!allocatedWork) return;
    queue(allocatedWork, NULL, DelayedWorkQueue, NULL);
    CHECK(!queued && !references);
    queueEx(allocatedWork, checkAllocatedWork, DelayedWorkQueue, &allocatedWorkRuns);
    queue(allocatedWork, freeLegacyWork, DelayedWorkQueue, NULL);
    runQueuedWork();
    CHECK(allocatedWorkRuns == 1 && !queued && !references && liveRegistrations == 1);
    freeWork(allocatedWork);
    CHECK(!liveRegistrations);

    allocatedWork = allocate(&object);
    CHECK(allocatedWork && liveRegistrations == 1);
    if (!allocatedWork) return;
    queue(allocatedWork, freeLegacyWork, DelayedWorkQueue, &allocatedWorkRuns);
    runQueuedWork();
    CHECK(allocatedWorkRuns == 2 && !allocatedWork && !queued && !references && !liveRegistrations);

    ((WORK_INIT)api("IoInitializeWorkItem"))(&object, &callerStorage);
    freeWork(&callerStorage);
    CHECK(!liveRegistrations);

    nativeWorkSize = TRUE;
    CHECK(!Wk600LookupWorkItemOverride("IoAllocateWorkItem"));
    CHECK(!Wk600LookupWorkItemOverride("IoQueueWorkItem"));
    CHECK(!Wk600LookupWorkItemOverride("IoFreeWorkItem"));
    nativeWorkSize = FALSE;
}

/* The adopting stub's image hold: taken as the item is queued, under the
 * lock, with the routine's address; released after the routine, before the
 * device's reference, even when the routine frees its own item. The release
 * answers the driver object the hold referenced, which the worker drops
 * after the device: through the stub's entry, which gets it as the answer of
 * Wk600RunWorkItem, or with no entry on the plain worker's return. Without a
 * hold the entry gets the device's reference to drop. */
static int imageToken, holdsTaken, holdsReleased, heldRuns, noHold, entryRuns;
static PVOID heldRoutine;

static int unheldRuns;
static VOID NTAPI unheldExtendedWork(PVOID object, PVOID context, PVOID item)
{
    CHECK(object == expectedObject && context == &unheldRuns && item && references == 1);
    ++unheldRuns;
}

static VOID NTAPI testEntry(PVOID parameter)
{
    PVOID last = Wk600RunWorkItem(parameter);
    ++entryRuns;
    if (noHold) {
        CHECK(last == expectedObject && references == 1 && driverDrops == holdsReleased);
    } else {
        CHECK(last == &holdDriver && !references && holdsReleased == heldRuns);
        CHECK(driverDrops == heldRuns - 1);     /* not dropped inside the run */
    }
    Wk600DereferenceObject(last);
}

static PVOID testHoldImage(PVOID routine)
{
    CHECK(workMasked);
    heldRoutine = routine;
    if (noHold) return NULL;
    ++holdsTaken;
    return &imageToken;
}

static PVOID testReleaseImage(PVOID hold)
{
    CHECK(hold == &imageToken && !workMasked);
    CHECK(heldRuns == holdsReleased + 1 && references == 1);
    ++holdsReleased;
    return &holdDriver;
}

static VOID NTAPI heldLegacyWork(PDEVICE_OBJECT device, PVOID context)
{
    CHECK(device == expectedObject && context == &heldRuns);
    CHECK(holdsReleased == heldRuns && references == 1);
    ++heldRuns;
    freeWork(allocatedWork);
    allocatedWork = NULL;
}

static VOID NTAPI heldExtendedWork(PVOID object, PVOID context, PVOID item)
{
    CHECK(object == expectedObject && context == &heldRuns && item);
    CHECK(holdsReleased == heldRuns && references == 1);
    ++heldRuns;
}

static void testImageHolds(void)
{
    WORK_ALLOCATE allocate = (WORK_ALLOCATE)Wk600LookupWorkItemOverride("IoAllocateWorkItem");
    WORK_LEGACY_QUEUE queue = (WORK_LEGACY_QUEUE)Wk600LookupWorkItemOverride("IoQueueWorkItem");
    WORK_QUEUE queueEx = (WORK_QUEUE)api("IoQueueWorkItemEx");
    DEVICE_OBJECT object;
    WK_600_WORK_ITEM storage;

    freeWork = (WORK_FREE)Wk600LookupWorkItemOverride("IoFreeWorkItem");
    CHECK(allocate && queue && queueEx && freeWork);
    if (!allocate || !queue || !queueEx || !freeWork) return;
    expectedObject = &object;
    Wk600SetImageHolds(testHoldImage, testReleaseImage, testEntry);

    allocatedWork = allocate(&object);
    CHECK(allocatedWork != NULL);
    if (!allocatedWork) return;
    queue(allocatedWork, heldLegacyWork, DelayedWorkQueue, &heldRuns);
    CHECK(holdsTaken == 1 && heldRoutine == (PVOID)heldLegacyWork && !holdsReleased);
    runQueuedWork();
    CHECK(heldRuns == 1 && holdsReleased == 1 && !allocatedWork && !references);
    CHECK(entryRuns == 1 && driverDrops == 1);
    CHECK(!liveRegistrations);

    ((WORK_INIT)api("IoInitializeWorkItem"))(&object, &storage);
    queueEx(&storage, heldExtendedWork, DelayedWorkQueue, &heldRuns);
    CHECK(holdsTaken == 2 && heldRoutine == (PVOID)heldExtendedWork && holdsReleased == 1);
    runQueuedWork();
    CHECK(heldRuns == 2 && holdsReleased == 2 && !references);
    CHECK(entryRuns == 2 && driverDrops == 2);

    /* No hold from the stub (no adopted image listed): the item is refused,
     * no reference taken, nothing queued. */
    noHold = 1;
    CHECK(!((WORK_TRY)api("IoTryQueueWorkItem"))(&storage, unheldExtendedWork, DelayedWorkQueue, &unheldRuns));
    queueEx(&storage, unheldExtendedWork, DelayedWorkQueue, &unheldRuns);
    CHECK(holdsTaken == 2 && !references && !queued && !unheldRuns && entryRuns == 2);
    noHold = 0;

    /* No entry: the plain worker drops the device, then the driver. */
    Wk600SetImageHolds(testHoldImage, testReleaseImage, NULL);
    queueEx(&storage, heldExtendedWork, DelayedWorkQueue, &heldRuns);
    runQueuedWork();
    CHECK(heldRuns == 3 && holdsReleased == 3 && entryRuns == 2 && driverDrops == 3 && !references);

    Wk600SetImageHolds(NULL, NULL, NULL);
    queueEx(&storage, heldExtendedWork, DelayedWorkQueue, &heldRuns);
    runQueuedWork();
    CHECK(heldRuns == 4 && holdsTaken == 3 && holdsReleased == 3 && driverDrops == 3 && !references);
    ((VOID (NTAPI *)(PVOID))api("IoUninitializeWorkItem"))(&storage);
}
PVOID WkSvcAllocate(ULONG bytes)
{
    PVOID block = failAllocation ? NULL : malloc(bytes);
    if (block) ++liveRegistrations;
    return block;
}
/* NT's ExFreePool(NULL) bug checks: count such calls so a test can refuse them. */
static int nullFrees;
VOID WkSvcFree(PVOID block) { if (block) --liveRegistrations; else ++nullFrees; free(block); }

static VOID NTAPI unexpectedCallback(VOID) { CHECK(0); }

typedef NTSTATUS (NTAPI *PO_REGISTER)(PDEVICE_OBJECT, const GUID *, PVOID, PVOID, PVOID *);
typedef NTSTATUS (NTAPI *PO_UNREGISTER)(PVOID);
typedef NTSTATUS (NTAPI *ETW_REGISTER)(const GUID *, PVOID, PVOID, ULONGLONG *);
typedef NTSTATUS (NTAPI *ETW_UNREGISTER)(ULONGLONG);
typedef BOOLEAN (NTAPI *ETW_EVENT)(ULONGLONG, PVOID);
typedef BOOLEAN (NTAPI *ETW_PROVIDER)(ULONGLONG, UCHAR, ULONGLONG);
typedef NTSTATUS (NTAPI *ETW_WRITE)(ULONGLONG, PVOID, const GUID *, ULONG, PVOID);
typedef NTSTATUS (NTAPI *ETW_TRANSFER)(ULONGLONG, PVOID, const GUID *, const GUID *, ULONG, PVOID);
typedef NTSTATUS (NTAPI *ETW_ACTIVITY)(ULONG, GUID *);
typedef VOID (NTAPI *WAKE_SET)(PIRP);
typedef BOOLEAN (NTAPI *WAKE_GET)(PIRP);

static void testBugCheckReasons(void)
{
    typedef BOOLEAN (NTAPI *REGISTER)(PVOID, PVOID, ULONG, PUCHAR);
    typedef BOOLEAN (NTAPI *DEREGISTER)(PVOID);
    const char *registration = "KeRegisterBugCheckReasonCallback";
    const char *removal = "KeDeregisterBugCheckReasonCallback";
    REGISTER reg = (REGISTER)WkLoaderLookup600(Wk95ReasonExports, FALSE, 0x600, registration);
    DEREGISTER dereg = (DEREGISTER)WkLoaderLookup600(Wk95ReasonExports, FALSE, 0x600, removal);
    ULONG record[8], saved[8];
    UCHAR component[] = "probe";

    CHECK(!WkLoaderLookup600(Wk95ReasonExports, FALSE, 0x120, registration));
    CHECK(!WkLoaderLookup600(Wk95ReasonExports, FALSE, 0x120, removal));
    CHECK(!WkLoaderLookup600(Wk95ReasonExports, TRUE, 0x600, registration));
    CHECK(!WkLoaderLookup600(Wk95ReasonExports, TRUE, 0x600, removal));
    CHECK(reg && dereg);
    if (!reg || !dereg) return;
    memset(record, 0xa5, sizeof(record));
    memcpy(saved, record, sizeof(saved));
    CHECK(!reg(record, (PVOID)unexpectedCallback, 2, component));
    CHECK(!memcmp(record, saved, sizeof(record)));
    CHECK(!dereg(record));
    CHECK(!memcmp(record, saved, sizeof(record)));
}

static void testRegistrations(void)
{
    PO_REGISTER registerPower = (PO_REGISTER)api("PoRegisterPowerSettingCallback");
    PO_UNREGISTER unregisterPower = (PO_UNREGISTER)api("PoUnregisterPowerSettingCallback");
    ETW_REGISTER registerEtw = (ETW_REGISTER)api("EtwRegister");
    ETW_UNREGISTER unregisterEtw = (ETW_UNREGISTER)api("EtwUnregister");
    GUID id = { 1, 2, 3, { 4 } }, activity = id;
    PVOID power[2] = { 0 };
    ULONGLONG provider[2] = { 0 };
    IRP irp = { 0 };

    CHECK(registerPower(&pdo, &id, (PVOID)unexpectedCallback, &irp, &power[0]) == STATUS_SUCCESS);
    CHECK(registerPower(&pdo, &id, (PVOID)unexpectedCallback, NULL, &power[1]) == STATUS_SUCCESS);
    CHECK(power[0] && power[1] && power[0] != power[1]);
    CHECK(registerEtw(&id, (PVOID)unexpectedCallback, &irp, &provider[0]) == STATUS_SUCCESS);
    CHECK(registerEtw(&id, (PVOID)unexpectedCallback, NULL, &provider[1]) == STATUS_SUCCESS);
    CHECK(provider[0] && provider[1] && provider[0] != provider[1] && liveRegistrations == 4);
    workerIrql = DISPATCH_LEVEL + 1;
    CHECK(!((ETW_EVENT)api("EtwEventEnabled"))(provider[0], NULL));
    CHECK(!((ETW_PROVIDER)api("EtwProviderEnabled"))(provider[0], 1, UINT64_C(0xace0123456789)));
    CHECK(workerIrql == DISPATCH_LEVEL + 1);
    workerIrql = PASSIVE_LEVEL;
    CHECK(((ETW_WRITE)api("EtwWrite"))(provider[0], NULL, &id, 0, NULL) == STATUS_SUCCESS);
    CHECK(((ETW_TRANSFER)api("EtwWriteTransfer"))(provider[1], NULL, &id, &id, 0, NULL) == STATUS_SUCCESS);
    CHECK(((ETW_ACTIVITY)api("EtwActivityIdControl"))(3, &activity) == STATUS_SUCCESS);
    CHECK(memcmp(&id, &activity, sizeof(id)) != 0);
    {
        ETW_ACTIVITY control = (ETW_ACTIVITY)api("EtwActivityIdControl");
        GUID previous = id, current = { 0 }, empty = { 0 };
        CHECK(control(2, &activity) == STATUS_SUCCESS);
        CHECK(control(4, &previous) == STATUS_SUCCESS && !memcmp(&previous, &activity, sizeof(id)));
        CHECK(control(5, &previous) == STATUS_SUCCESS && !memcmp(&previous, &id, sizeof(id)));
        CHECK(control(1, &current) == STATUS_SUCCESS && memcmp(&current, &previous, sizeof(id)));
        CHECK(control(2, &empty) == STATUS_SUCCESS);
        CHECK(control(6, &id) == STATUS_INVALID_PARAMETER);
    }
    ((WAKE_SET)api("PoSetSystemWake"))(&irp);
    CHECK(((WAKE_GET)api("PoGetSystemWake"))(&irp));
    irp.Flags = 0;
    CHECK(!((WAKE_GET)api("PoGetSystemWake"))(&irp));
    CHECK(unregisterPower(power[0]) == STATUS_SUCCESS && unregisterPower(power[1]) == STATUS_SUCCESS);
    CHECK(unregisterEtw(provider[0]) == STATUS_SUCCESS && unregisterEtw(provider[1]) == STATUS_SUCCESS);
    CHECK(!liveRegistrations);
    CHECK(unregisterEtw(provider[0]) == STATUS_INVALID_HANDLE);
    CHECK(unregisterPower(power[0]) == STATUS_INVALID_HANDLE);
    failAllocation = 1;
    CHECK(registerPower(NULL, &id, NULL, NULL, &power[0]) == STATUS_INSUFFICIENT_RESOURCES && !power[0]);
    CHECK(registerEtw(&id, NULL, NULL, &provider[0]) == STATUS_INSUFFICIENT_RESOURCES && !provider[0]);
    failAllocation = 0;
}

typedef ULONG (NTAPI *GET_HINT)(PIRP);
typedef NTSTATUS (NTAPI *SET_HINT)(PIRP, ULONG);
typedef ULONGLONG (NTAPI *QUERY_TIME)(VOID);
typedef NTSTATUS (NTAPI *STACK_CALLOUT)(VOID (NTAPI *)(PVOID), PVOID, SIZE_T);
typedef NTSTATUS (NTAPI *GET_PROPERTY)(PVOID, PVOID, ULONG, ULONG, ULONG, PVOID, PULONG, PULONG);
typedef NTSTATUS (NTAPI *SET_PROPERTY)(PVOID, PVOID, ULONG, ULONG, ULONG, ULONG, PVOID);

static VOID NTAPI markCallout(PVOID context) { ++*(int *)context; }

static void testMisc(void)
{
    GET_HINT get = (GET_HINT)api("IoGetIoPriorityHint");
    SET_HINT set = (SET_HINT)api("IoSetIoPriorityHint");
    GET_PROPERTY getDevice = (GET_PROPERTY)api("IoGetDevicePropertyData");
    GET_PROPERTY getInterface = (GET_PROPERTY)api("IoGetDeviceInterfacePropertyData");
    SET_PROPERTY setDevice = (SET_PROPERTY)api("IoSetDevicePropertyData");
    SET_PROPERTY setInterface = (SET_PROPERTY)api("IoSetDeviceInterfacePropertyData");
    UNICODE_STRING link = { 0 };
    IRP irp = { 0 }, separate = { 0 };
    ULONG data = 42, required = 1, type = 1, hint;
    int callout = 0;
    PHYSICAL_ADDRESS mmio;
    ULONG (NTAPI *active)(PHYSICAL_ADDRESS, SIZE_T) = api("MmIsIoSpaceActive");
    struct { GUID Format; ULONG Id; } interfaceEnabled = { { 0x026e516e, 0xb814, 0x414b,
        { 0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22 } }, 3 };
    struct { GUID Format; ULONG Id; } deviceAddress = { { 0xa45c254e, 0xdf1c, 0x4efd,
        { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 30 };
    mmio.QuadPart = 0x1000;
    CHECK(active(mmio, 16) && !active(mmio, 0));

    irp.Flags = 0x1234;
    CHECK(get(&irp) == 2);
    for (hint = 0; hint <= 4; ++hint) {
        CHECK(set(&irp, hint) == STATUS_SUCCESS && get(&irp) == hint);
        CHECK((irp.Flags & 0xffff) == 0x1234 && get(&separate) == 2);
    }
    CHECK(set(&irp, 5) == STATUS_INVALID_PARAMETER && get(&irp) == 4);
    CHECK(((QUERY_TIME)api("KeQueryUnbiasedInterruptTime"))() == UINT64_C(0x123456789));
    CHECK(((STACK_CALLOUT)api("KeExpandKernelStackAndCallout"))(markCallout, &callout, 4096) == STATUS_SUCCESS);
    CHECK(callout == 1);
    workerIrql = DISPATCH_LEVEL;
    CHECK(((STACK_CALLOUT)api("KeExpandKernelStackAndCallout"))(markCallout, &callout, 4096) == (NTSTATUS)0xc00000f2L);
    CHECK(((STACK_CALLOUT)api("KeExpandKernelStackAndCallout"))(markCallout, &callout, 40000) == (NTSTATUS)0xc00000f2L);
    CHECK(((STACK_CALLOUT)api("KeExpandKernelStackAndCallout"))(markCallout, &callout, WK_600_MAX_EXPANSION + 1) ==
          (NTSTATUS)0xc00000f1L);
    CHECK(callout == 1);
    workerIrql = DISPATCH_LEVEL + 1;
    CHECK(((STACK_CALLOUT)api("KeExpandKernelStackAndCallout"))(markCallout, &callout, 4096) == STATUS_INVALID_PARAMETER);
    CHECK(callout == 1);
    workerIrql = PASSIVE_LEVEL;

    CHECK(getDevice(&pdo, NULL, 0, 0, sizeof(data), &data, &required, &type) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(!required && !type && data == 42);
    required = type = 1;
    CHECK(getInterface(&link, NULL, 0, 0, sizeof(data), &data, &required, &type) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(!required && !type && data == 42);
    CHECK(getDevice(&pdo, &deviceAddress, 0, 0, 0, NULL, &required, &type) == STATUS_BUFFER_TOO_SMALL);
    CHECK(required == sizeof(ULONG) && type == WK_600_PROP_UINT32);
    CHECK(getDevice(&pdo, &deviceAddress, 0, 0, sizeof(data), &data, &required, &type) == STATUS_SUCCESS);
    CHECK(data == 0x12345678 && required == sizeof(ULONG) && type == WK_600_PROP_UINT32);
    deviceAddress.Id = 36;
    CHECK(getDevice(&pdo, &deviceAddress, 0, 0, sizeof(data), &data, &required, &type) == STATUS_SUCCESS);
    CHECK(data == 3 && required == sizeof(data) && type == WK_600_PROP_UINT32);
    {
        GUID class;
        LONG ui;
        deviceAddress.Id = 10;
        CHECK(getDevice(&pdo, &deviceAddress, 0, 0, sizeof(class), &class, &required, &type) == STATUS_SUCCESS);
        CHECK(class.Data1 == 0x108 && required == sizeof(class) && type == WK_600_PROP_GUID);
        deviceAddress.Id = 18;
        CHECK(getDevice(&pdo, &deviceAddress, 0, 0, 0, NULL, &required, &type) == STATUS_BUFFER_TOO_SMALL);
        CHECK(required == 4 && type == 6);
        CHECK(getDevice(&pdo, &deviceAddress, 0, 0, sizeof(ui), &ui, &required, &type) == STATUS_SUCCESS);
        CHECK(ui == 42 && required == 4 && type == 6);
    }
    CHECK(getInterface(&link, &interfaceEnabled, 0, 0, sizeof(data), &data, &required, &type) == STATUS_SUCCESS);
    CHECK((data & 0xff) == 0xff && required == 1 && type == WK_600_PROP_BOOLEAN);
    CHECK(setDevice(&pdo, NULL, 0, 0, 0, sizeof(data), &data) == STATUS_NOT_SUPPORTED);
    {
        WCHAR friendly[] = { 'X', 0 };
        deviceAddress.Id = 14;
        CHECK(setDevice(&pdo, &deviceAddress, 0, 1, WK_600_PROP_STRING, sizeof(friendly), friendly) == STATUS_SUCCESS);
        CHECK(setDevice(&pdo, &deviceAddress, 0, 0, WK_600_PROP_STRING, 0, NULL) == STATUS_SUCCESS);
        CHECK(setDevice(&pdo, &deviceAddress, 0, 2, WK_600_PROP_STRING, sizeof(friendly), friendly) == STATUS_INVALID_PARAMETER);
    }
    CHECK(setInterface(&link, NULL, 0, 0, 0, sizeof(data), &data) == STATUS_NOT_SUPPORTED);
}


static int timerCalls, dpcCalls, dpcTargetCalls, flushCalls, busyCalls, regionDepth, ownerCalls;
static int resourceMode, initCalls, emptyCalls, cachedBlocks, contiguousCalls;
static BOOLEAN debuggerAbsent = TRUE;
static KDPC dpcObject;
static KTIMER timerObject;
static ERESOURCE resourceObject;
static int lookasideObject, ownerObject;
static ULONG idleCounter;
static void *const contiguous = &contiguousCalls;

static BOOLEAN NTAPI baseTimer(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    CHECK(timer == &timerObject && due.QuadPart == -123 && period == 10 && dpc == &dpcObject);
    return ++timerCalls == 2;
}

static VOID NTAPI deferred(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    CHECK(dpc == &dpcObject && context == &dpcCalls && !a && !b);
    ++dpcCalls;
}

static VOID NTAPI baseDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
}

static VOID NTAPI baseTarget(PKDPC dpc, CCHAR number)
{
    CHECK(dpc == &dpcObject && number == 0);
    ++dpcTargetCalls;
}

VOID NTAPI Wk600FlushQueuedDpcs(VOID)
{
    ++flushCalls;
    dpcObject.DeferredRoutine(&dpcObject, dpcObject.DeferredContext, NULL, NULL);
}

static VOID NTAPI baseLimits(ULONG_PTR *low, ULONG_PTR *high)
{
    *low = 0x1000;
    *high = 0x2000;
}

static VOID NTAPI baseEnter(VOID) { ++regionDepth; }
static VOID NTAPI baseLeave(VOID) { --regionDepth; }
static KIRQL NTAPI baseIrql(VOID) { return workerIrql; }
ULONG Wk600CriticalRegion(LONG change)
{
    regionDepth += change;
    return (ULONG)regionDepth;
}

BOOLEAN NTAPI Wk600NormalApcsDisabled(VOID) { return Wk600CriticalRegion(0) != 0; }

static BOOLEAN acquireMode(PERESOURCE r, BOOLEAN wait, int mode)
{
    CHECK(r == &resourceObject && wait && regionDepth == 1);
    resourceMode = mode;
    return mode != 3;
}

static BOOLEAN NTAPI baseExclusive(PERESOURCE r, BOOLEAN wait) { return acquireMode(r, wait, 1); }
static BOOLEAN NTAPI baseShared(PERESOURCE r, BOOLEAN wait) { return acquireMode(r, wait, 2); }
static BOOLEAN NTAPI baseSharedWait(PERESOURCE r, BOOLEAN wait) { return acquireMode(r, wait, 3); }

static ULONG NTAPI baseHeld(PERESOURCE r)
{
    CHECK(r == &resourceObject);
    return resourceMode == 1 || resourceMode == 2;
}

static VOID FASTCALL baseRelease(PERESOURCE r)
{
    CHECK(baseHeld(r) && regionDepth == 1);
    resourceMode = 0;
}

static VOID NTAPI baseOwner(PERESOURCE r, PVOID owner)
{
    CHECK(r == &resourceObject && owner == &ownerObject);
    ++ownerCalls;
}

static VOID NTAPI baseBusy(PULONG idle)
{
    CHECK(idle == &idleCounter);
    *idle = 0;
    ++busyCalls;
}

static PVOID NTAPI baseContiguous(SIZE_T bytes, PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
                                 PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{
    CHECK(bytes == 4096 && low.QuadPart == 32 && high.QuadPart == 0xffffffff &&
          boundary.QuadPart == 0x10000 && cache == MmCached);
    ++contiguousCalls;
    return contiguous;
}

VOID Wk600InitLookaside(PVOID list, ULONG type, PVOID allocate, PVOID release,
                       SIZE_T size, ULONG tag, USHORT depth)
{
    CHECK(list == &lookasideObject && (type == 0 || type == (4 | WK_600_POOL_RAISE)) && !allocate && !release);
    CHECK(size == 16 && tag == 0x1234 && depth == 256);
    ++initCalls;
}

VOID Wk600EmptyLookaside(PVOID list)
{
    CHECK(list == &lookasideObject && cachedBlocks > 0);
    cachedBlocks = 0;
    ++emptyCalls;
}

static NTSTATUS NTAPI baseDeviceProperty(PDEVICE_OBJECT device, ULONG property, ULONG size,
    PVOID data, PULONG required)
{
    CHECK(device == &pdo);
    CHECK(property == 6 || property == 16 || property == 17 || property == 18);
    *required = property == 6 ? 39 * sizeof(WCHAR) : sizeof(ULONG);
    if (size < *required) return STATUS_BUFFER_TOO_SMALL;
    if (property == 6) {
        ULONG i;
        for (i = 0; i < 38; ++i) ((PWSTR)data)[i] = '0';
        ((PWSTR)data)[38] = 0;
    } else *(PULONG)data = property == 16 ? 0x12345678 : property == 18 ? 3 : 42;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI baseOpenProperty(PDEVICE_OBJECT device, ULONG key, ACCESS_MASK mask, PHANDLE result)
{
    CHECK(device == &pdo && key == 1 && mask == 2);
    *result = &pdo;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI baseSetProperty(HANDLE key, PUNICODE_STRING name, ULONG index, ULONG type, PVOID value, ULONG size)
{
    CHECK(key == &pdo && name->Length == 24 && name->Buffer[0] == 'F' && !index && type == 1);
    CHECK(size == 4 && ((PWSTR)value)[0] == 'X' && ((PWSTR)value)[1] == 0);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI baseDeleteProperty(HANDLE key, PUNICODE_STRING name)
{
    CHECK(key == &pdo && name->Length == 24);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI baseCloseProperty(HANDLE key)
{
    CHECK(key == &pdo);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI baseGuid(PUNICODE_STRING text, GUID *guid)
{
    CHECK(text->Length == 38 * sizeof(WCHAR) && text->Buffer[38] == 0);
    memset(guid, 0, sizeof(*guid));
    guid->Data1 = 0x108;
    return STATUS_SUCCESS;
}

static unsigned mdlReleased, mdlUnmapped;
static int mdlMapFails;
static UCHAR mdlPages[4096];

static PVOID NTAPI baseTaggedPool(POOL_TYPE type, SIZE_T size, ULONG tag)
{
    CHECK(type == PagedPool && tag == 0x5678);
    return WkSvcAllocate((ULONG)size);
}

static PMDL NTAPI basePages(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS skip, SIZE_T size)
{
    PMDL mdl = WkSvcAllocate(sizeof(*mdl));
    CHECK(low.QuadPart == 0 && high.QuadPart == 0xfffff && skip.QuadPart == 0 && size >= 4096);
    if (mdl) mdl->ByteCount = sizeof(mdlPages);
    memset(mdlPages, 0xa5, sizeof(mdlPages));
    return mdl;
}

static VOID NTAPI baseReleasePages(PMDL mdl)
{
    CHECK(mdl->ByteCount == sizeof(mdlPages));
    ++mdlReleased;
}

static PVOID NTAPI baseMapPages(PMDL mdl, KPROCESSOR_MODE mode, MEMORY_CACHING_TYPE type,
                               PVOID address, ULONG bugcheck, ULONG priority)
{
    CHECK(mdl->ByteCount == sizeof(mdlPages) && !mode && type == MmCached &&
          !address && !bugcheck && priority == 16);
    return mdlMapFails ? NULL : mdlPages;
}

static VOID NTAPI baseUnmapPages(PVOID pages, PMDL mdl)
{
    CHECK(pages == mdlPages && mdl->ByteCount == sizeof(mdlPages));
    ++mdlUnmapped;
}

static const char *unavailable;

/* NTKERN's KfRaiseIrql and KfLowerIrql, over the fixture's IRQL. */
static KIRQL FASTCALL phase2Raise(KIRQL level)
{
    KIRQL previous = workerIrql;
    CHECK(level > previous);
    workerIrql = level;
    return previous;
}

static void FASTCALL phase2Lower(KIRQL level)
{
    CHECK(level < workerIrql);
    workerIrql = level;
}

static NTSTATUS NTAPI baseCheckShare(ACCESS_MASK access, ULONG desiredShare, PFILE_OBJECT file,
                                      PSHARE_ACCESS share, BOOLEAN update)
{
    CHECK(access == 1 && file != NULL);
    if (update) ++share->OpenCount;
    share->Readers = access;
    share->SharedRead = desiredShare;
    return STATUS_UNSUCCESSFUL;
}

static VOID NTAPI baseSetShare(ACCESS_MASK access, ULONG desiredShare, PFILE_OBJECT file,
                               PSHARE_ACCESS share)
{
    CHECK(access == 1 && file != NULL);
    share->OpenCount = 100;
    share->SharedRead = desiredShare;
}

static unsigned registryCalls;
static KAFFINITY processorMask;

static KAFFINITY NTAPI baseActiveProcessors(VOID) { return processorMask; }

static NTSTATUS NTAPI baseQueryRegistry(ULONG relative, PWSTR path,
                                        PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    ++registryCalls;
    CHECK(relative == 3 && path == table[0].Name && table[1].Name == path && !table[1].Flags);
    *(ULONG *)context = *(ULONG *)environment;
    return STATUS_SUCCESS;
}

static unsigned debugPrints;
static ULONG __cdecl baseDbgPrint(const char *format, ...)
{
    (void)format;
    ++debugPrints;
    return 0;
}


PVOID Wk600LookupBase(const char *name)
{
    static const WK_EXPORT names[] = {
        { "KfRaiseIrql", phase2Raise }, { "KfLowerIrql", phase2Lower },
        { "KeBugCheckEx", stopDuplicateWork },
        { "IoCheckShareAccess", baseCheckShare }, { "IoSetShareAccess", baseSetShare },
        { "RtlQueryRegistryValues", baseQueryRegistry },
        { "KeQueryActiveProcessors", baseActiveProcessors },
        { "IoGetDeviceProperty", baseDeviceProperty }, { "RtlGUIDFromString", baseGuid },
        { "IoOpenDeviceRegistryKey", baseOpenProperty }, { "ZwSetValueKey", baseSetProperty },
        { "ZwDeleteValueKey", baseDeleteProperty }, { "ZwClose", baseCloseProperty },
        { "KeSetTimerEx", baseTimer }, { "KeInitializeDpc", baseDpc },
        { "KeSetTargetProcessorDpc", baseTarget }, { "IoGetStackLimits", baseLimits },
        { "KeGetCurrentIrql", baseIrql }, { "ExSetResourceOwnerPointer", baseOwner }, { "KeEnterCriticalRegion", baseEnter },
        { "KeLeaveCriticalRegion", baseLeave }, { "ExAcquireResourceExclusiveLite", baseExclusive },
        { "ExAcquireResourceSharedLite", baseShared }, { "ExAcquireSharedWaitForExclusive", baseSharedWait },
        { "ExReleaseResourceLite", baseRelease }, { "ExIsResourceAcquiredSharedLite", baseHeld },
        { "PoSetDeviceBusy", baseBusy }, { "KdDebuggerNotPresent", &debuggerAbsent },
        { "ExAllocatePoolWithTag", baseTaggedPool }, { "DbgPrint", baseDbgPrint },
        { "MmAllocatePagesForMdl", basePages }, { "MmFreePagesFromMdl", baseReleasePages },
        { "MmMapLockedPagesSpecifyCache", baseMapPages }, { "MmUnmapLockedPages", baseUnmapPages },
        { "MmAllocateContiguousMemorySpecifyCache", baseContiguous }, { NULL, NULL }
    };
    static const WK_EXPORT *const tables[] = { names, NULL };
    PVOID address = WkLoaderLookupTables(tables, FALSE, name);
    if (!strcmp(name, "IoSizeofWorkItem")) return nativeWorkSize ? &nativeWorkSize : NULL;
    if (unavailable && !strcmp(unavailable, name)) return NULL;
    CHECK(address != NULL);
    return address;
}

static unsigned cacheFixture;

BOOLEAN Wk600TestCpuId(ULONG leaf, ULONG subleaf, ULONG registers[4])
{
    memset(registers, 0, 4 * sizeof(*registers));
    if (!cacheFixture) return FALSE;
    if (!leaf) {
        registers[0] = cacheFixture == 1 ? 4 : 2;
        if (cacheFixture == 2) {
            registers[1] = 0x68747541;
            registers[2] = 0x444d4163;
            registers[3] = 0x69746e65;
        }
    } else if (leaf == 4 && !subleaf) {
        registers[0] = 0x21;
        registers[1] = (7u << 22) | 63;
        registers[2] = 63;
    } else if (leaf == 0x80000000 && cacheFixture == 2) {
        registers[0] = 0x80000006;
    } else if (leaf == 0x80000005 && cacheFixture == 2) {
        registers[2] = 0x20080140;
    } else if (leaf == 2 && cacheFixture == 3) {
        registers[0] = 0x002c0001;
    }
    return TRUE;
}

static void testTierBCpu(void)
{
    WK_600_PROCESSOR_NUMBER number = { 3, 3, 3 };
    WK_600_GROUP_AFFINITY want = { 1, 0, { 0 } }, prior = { 0, 5, { 1, 2, 3 } };
    WK_600_RELATIONSHIP reply;
    ULONG bytes = 0;
    USHORT count = 7;
    KAFFINITY saved;
    KAFFINITY (NTAPI *group)(USHORT) = api("KeQueryGroupAffinity");
    ULONG (NTAPI *index)(const WK_600_PROCESSOR_NUMBER *) = api("KeGetProcessorIndexFromNumber");
    NTSTATUS (NTAPI *numberFor)(ULONG, WK_600_PROCESSOR_NUMBER *) = api("KeGetProcessorNumberFromIndex");
    VOID (NTAPI *nodeAffinity)(USHORT, WK_600_GROUP_AFFINITY *, PUSHORT) = api("KeQueryNodeActiveAffinity");
    USHORT (NTAPI *nodeMaximum)(USHORT) = api("KeQueryNodeMaximumProcessorCount");
    NTSTATUS (NTAPI *relation)(const WK_600_PROCESSOR_NUMBER *, ULONG, PVOID, PULONG) =
        api("KeQueryLogicalProcessorRelationship");
    NTSTATUS (NTAPI *target)(PKDPC, const WK_600_PROCESSOR_NUMBER *) = api("KeSetTargetProcessorDpcEx");
    NTSTATUS (NTAPI *numa)(PDEVICE_OBJECT, PUSHORT) = api("IoGetDeviceNumaNode");
    NTSTATUS (NTAPI *irq)(PKINTERRUPT, WK_600_GROUP_AFFINITY *) = api("IoGetAffinityInterrupt");
    PVOID (NTAPI *allocate)(SIZE_T, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
                          MEMORY_CACHING_TYPE, ULONG) = api("MmAllocateContiguousMemorySpecifyCacheNode");

    CHECK(group(0) == 1 && group(1) == 0);
    CHECK(index(&number) == (ULONG)-1 && numberFor(1, &number) == STATUS_INVALID_PARAMETER);
    CHECK(target(&dpcObject, &number) == STATUS_INVALID_PARAMETER && !dpcTargetCalls);
    CHECK(numberFor(0, &number) == STATUS_SUCCESS && index(&number) == 0 && !number.Reserved);
    CHECK(target(&dpcObject, &number) == STATUS_SUCCESS && dpcTargetCalls == 1);
    CHECK(((ACTIVE_GROUPS)api("KeQueryMaximumGroupCount"))() == 1);
    ((VOID (NTAPI *)(const WK_600_GROUP_AFFINITY *, WK_600_GROUP_AFFINITY *))
        api("KeSetSystemGroupAffinityThread"))(&want, &prior);
    CHECK(prior.Mask == 1 && !prior.Group && !prior.Reserved[0] && !prior.Reserved[2]);
    ((VOID (NTAPI *)(const WK_600_GROUP_AFFINITY *))api("KeRevertToUserGroupAffinityThread"))(&prior);
    CHECK(group(prior.Group) == prior.Mask);
    saved = ((KAFFINITY (NTAPI *)(KAFFINITY))api("KeSetSystemAffinityThreadEx"))(1);
    ((VOID (NTAPI *)(KAFFINITY))api("KeRevertToUserAffinityThreadEx"))(saved);
    CHECK(saved == 1 && group(0) == 1);
    CHECK(((ACTIVE_GROUPS)api("KeGetCurrentNodeNumber"))() == 0);
    CHECK(((ACTIVE_GROUPS)api("KeQueryHighestNodeNumber"))() == 0);
    nodeAffinity(0, &prior, &count);
    CHECK(prior.Mask == 1 && prior.Group == 0 && count == 1);
    nodeAffinity(1, &prior, &count);
    CHECK(!prior.Mask && !count && nodeMaximum(0) == 1 && !nodeMaximum(1));
    CHECK(relation(NULL, 2, NULL, &bytes) == STATUS_SUCCESS && bytes == 0);
    for (cacheFixture = 1; cacheFixture <= 3; ++cacheFixture) {
        UCHAR all[260];
        bytes = 0;
        CHECK(relation(NULL, 2, NULL, &bytes) == STATUS_INFO_LENGTH_MISMATCH && bytes == 52);
        CHECK(relation(&number, 2, &reply, &bytes) == STATUS_SUCCESS && reply.Size == 52);
        CHECK(reply.Relationship == 2 && reply.u.Cache.Level == 1 && reply.u.Cache.Type == 2);
        CHECK(reply.u.Cache.Associativity == 8 && reply.u.Cache.LineSize == 64);
        CHECK(reply.u.Cache.CacheSize == 32768 && reply.u.Cache.GroupMask.Mask == 1);
        bytes = sizeof(all);
        CHECK(relation(NULL, 0xffff, all, &bytes) == STATUS_SUCCESS && bytes == sizeof(all));
    }
    cacheFixture = 0;
    CHECK(relation(NULL, 4, NULL, &bytes) == STATUS_INFO_LENGTH_MISMATCH && bytes == 76);
    CHECK(relation(&number, 4, &reply, &bytes) == STATUS_SUCCESS && reply.Size == 76);
    CHECK(reply.Relationship == 4 && reply.u.Group.ActiveGroupCount == 1 &&
        reply.u.Group.MaximumProcessorCount == 1 && reply.u.Group.ActiveProcessorMask == 1);
    CHECK(relation(NULL, 1, &reply, &bytes) == STATUS_SUCCESS &&
        bytes == 44 && !reply.u.Node.NodeNumber && reply.u.Node.GroupMask.Mask == 1);
    CHECK(relation(NULL, 0, &reply, &bytes) == STATUS_SUCCESS &&
        reply.u.Processor.GroupCount == 1 && reply.u.Processor.GroupMask.Mask == 1);
    CHECK(numa(NULL, &count) == STATUS_INVALID_PARAMETER);
    CHECK(numa(&pdo, &count) == STATUS_SUCCESS && !count);
    CHECK(irq(NULL, &prior) == STATUS_INVALID_PARAMETER);
    CHECK(irq(&interruptObject, &prior) == STATUS_SUCCESS && prior.Mask == 1 && !prior.Group);
    CHECK(allocate(4096, (PHYSICAL_ADDRESS){.QuadPart = 32}, (PHYSICAL_ADDRESS){.QuadPart = 0xffffffff},
                   (PHYSICAL_ADDRESS){.QuadPart = 0x10000}, MmCached, 42) == contiguous);
    CHECK(contiguousCalls == 1);
}

static void testTierBBackend(void)
{
    BOOLEAN (NTAPI *timer)(PKTIMER, LARGE_INTEGER, ULONG, ULONG, PKDPC) = api("KeSetCoalescableTimer");
    NTSTATUS (NTAPI *listInit)(PVOID, PVOID, PVOID, ULONG, ULONG, SIZE_T, ULONG, USHORT) =
        api("ExInitializeLookasideListEx");
    ULONG (NTAPI *within)(ULONG_PTR, SIZE_T) = api("IoWithinStackLimits");
    VOID (FASTCALL *release)(PERESOURCE) = api("ExReleaseResourceAndLeaveCriticalRegion");
    static const char *const modeNames[] = {
        "ExEnterCriticalRegionAndAcquireResourceExclusive", "ExEnterCriticalRegionAndAcquireResourceShared",
        "ExEnterCriticalRegionAndAcquireSharedWaitForExclusive" };
    unsigned i;

    ((VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))api("KeInitializeThreadedDpc"))
        (&dpcObject, deferred, &dpcCalls);
    CHECK(dpcObject.DeferredRoutine == deferred && dpcObject.DeferredContext == &dpcCalls);
    ((ACTION)api("KeFlushQueuedDpcs"))();
    CHECK(flushCalls == 1 && dpcCalls == 1);
    CHECK(!timer(&timerObject, (LARGE_INTEGER){.QuadPart = -123}, 10, 99, &dpcObject));
    CHECK(timer(&timerObject, (LARGE_INTEGER){.QuadPart = -123}, 10, 20, &dpcObject) && timerCalls == 2);
    unavailable = "KeSetTimerEx";
    CHECK(!timer(&timerObject, (LARGE_INTEGER){.QuadPart = -123}, 10, 20, &dpcObject));
    CHECK(timerCalls == 2);
    unavailable = "KeInitializeDpc";
    ((VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))api("KeInitializeThreadedDpc"))(NULL, deferred, NULL);
    unavailable = "KdDebuggerNotPresent";
    CHECK(((BOOLEAN (NTAPI *)(VOID))api("KdRefreshDebuggerNotPresent"))());
    unavailable = NULL;
    CHECK(listInit(&lookasideObject, NULL, NULL, 0, 3, 16, 0x1234, 7) == (NTSTATUS)0xc00000f3L && !initCalls);
    CHECK(listInit(&lookasideObject, NULL, NULL, 3, 0, 16, 0x1234, 256) == (NTSTATUS)0xc00000f2L);
    CHECK(listInit(&lookasideObject, NULL, NULL, 0, 0, 16, 0x1234, 256) == STATUS_SUCCESS && initCalls == 1);
    CHECK(listInit(&lookasideObject, NULL, NULL, 4, 1, 16, 0x1234, 256) == STATUS_SUCCESS && initCalls == 2);
    cachedBlocks = 3;
    ((VOID (NTAPI *)(PVOID))api("ExFlushLookasideListEx"))(&lookasideObject);
    CHECK(emptyCalls == 1 && !cachedBlocks);
    cachedBlocks = 2;
    ((VOID (NTAPI *)(PVOID))api("ExDeleteLookasideListEx"))(&lookasideObject);
    CHECK(emptyCalls == 2 && !cachedBlocks);
    for (i = 0; i < 3; ++i) {
        PVOID (NTAPI *acquire)(PERESOURCE) = api(modeNames[i]);
        CHECK(!acquire(&resourceObject) && resourceMode == (int)i + 1 && regionDepth == (i < 2));
        if (regionDepth) {
            unavailable = "KeLeaveCriticalRegion";
            release(&resourceObject);
            CHECK(resourceMode == (int)i + 1 && regionDepth == 1);
            unavailable = "ExReleaseResourceLite";
            release(&resourceObject);
            CHECK(resourceMode == (int)i + 1 && regionDepth == 1);
            unavailable = "ExIsResourceAcquiredSharedLite";
            release(&resourceObject);
            CHECK(resourceMode == (int)i + 1 && regionDepth == 1);
            unavailable = NULL;
            release(&resourceObject);
            CHECK(!resourceMode && !regionDepth);
        }
    }
    baseEnter();
    release(NULL);
    CHECK(!debugPrints);
    release(&resourceObject); /* The failed acquire left no hold. */
    CHECK(regionDepth == 1);
    CHECK(debugPrints == 1);
    baseLeave();
    ((VOID (NTAPI *)(PERESOURCE, PVOID, ULONG))api("ExSetResourceOwnerPointerEx"))
        (&resourceObject, &ownerObject, 1);
    CHECK(ownerCalls == 1);
    unavailable = "ExSetResourceOwnerPointer";
    ((VOID (NTAPI *)(PERESOURCE, PVOID, ULONG))api("ExSetResourceOwnerPointerEx"))
        (&resourceObject, &ownerObject, 0);
    CHECK(ownerCalls == 1);
    unavailable = NULL;
    workerIrql = APC_LEVEL;
    CHECK(((APC_QUERY)api("KeAreAllApcsDisabled"))() && !((APC_QUERY)api("KeAreApcsDisabled"))());
    workerIrql = PASSIVE_LEVEL;
    baseEnter();
    CHECK(!((APC_QUERY)api("KeAreAllApcsDisabled"))() && ((APC_QUERY)api("KeAreApcsDisabled"))());
    baseLeave();
    CHECK(within(0x1000, 0x1000) && within(0x1fff, 1));
    CHECK(!within(0x1000, (SIZE_T)-1) && !within(0xfff, 1) && !within(0x2000, 1));
}

static void testUnicodeCase(void)
{
    static const struct {
        WCHAR input, lower;
    } samples[] = {
        { 0x0041, 0x0061 }, { 0x005a, 0x007a },
        { 0x00c0, 0x00e0 }, { 0x00c9, 0x00e9 }, { 0x00d7, 0x00d7 },
        { 0x0391, 0x03b1 }, { 0x03a3, 0x03c3 },
        { 0x0400, 0x0450 }, { 0x042f, 0x044f },
        { 0x0531, 0x0561 }, { 0x0556, 0x0586 },
        { 0x10a0, 0x2d00 }, { 0x10c5, 0x2d25 }, { 0x10c6, 0x10c6 },
        { 0x0130, 0x0130 }, { 0x01c5, 0x01c5 }, { 0x01c8, 0x01c8 },
        { 0x01cb, 0x01cb }, { 0x01f2, 0x01f2 }, { 0x03f4, 0x03f4 },
        { 0x1e9e, 0x1e9e }, { 0x2126, 0x2126 }, { 0x212a, 0x212a },
        { 0x212b, 0x212b }, { 0xd800, 0xd800 }, { 0xdfff, 0xdfff },
        { 0xff21, 0xff41 }, { 0xfffe, 0xfffe }, { 0xffff, 0xffff }
    };
    WCHAR (NTAPI *lower)(WCHAR) = api("RtlDowncaseUnicodeChar");
    LONG (NTAPI *compare)(const WCHAR *, SIZE_T, const WCHAR *, SIZE_T, BOOLEAN) =
        api("RtlCompareUnicodeStrings");
    const WCHAR ascii = 'a', bracket = '[', georgianUpper = 0x10a0;
    const WCHAR georgianLower = 0x2d00, separator = 0x2000, zero = 0;
    ULONG lowerHash = 2166136261UL, upperHash = 2166136261UL;
    unsigned i;

    for (i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i)
        CHECK(lower(samples[i].input) == samples[i].lower);

    unavailable = "towlower";
    CHECK(lower(0x00c9) == 0x00e9);
    unavailable = "RtlUpcaseUnicodeChar";
    CHECK(compare(&ascii, 1, &bracket, 1, TRUE) == 'A' - '[');
    CHECK(compare(&ascii, 1, &bracket, 1, FALSE) == 'a' - '[');
    CHECK(compare(&georgianLower, 1, &georgianUpper, 1, TRUE) == 0);
    CHECK(compare(&georgianLower, 1, &separator, 1, TRUE) == 0x10a0 - 0x2000);
    unavailable = NULL;

    /* FNV-1a over the code units read from each reference table. */
    for (i = 0; i < 65536; ++i) {
        WCHAR unit = (WCHAR)i;
        lowerHash = (lowerHash ^ lower(unit)) * 16777619UL;
        upperHash = (upperHash ^ (ULONG)compare(&unit, 1, &zero, 1, TRUE)) * 16777619UL;
    }
    CHECK(lowerHash == 0xe7d52701UL);
    CHECK(upperHash == 0x5215a76dUL);
}

static void testTierBTextAndPower(void)
{
    NTSTATUS (NTAPI *decode)(WCHAR *, ULONG, PULONG, const UCHAR *, ULONG) = api("RtlUTF8ToUnicodeN");
    NTSTATUS (NTAPI *encode)(UCHAR *, ULONG, PULONG, const WCHAR *, ULONG) = api("RtlUnicodeToUTF8N");
    LONG (NTAPI *compare)(const WCHAR *, SIZE_T, const WCHAR *, SIZE_T, BOOLEAN) =
        api("RtlCompareUnicodeStrings");
    WCHAR (NTAPI *lower)(WCHAR) = api("RtlDowncaseUnicodeChar");
    NTSTATUS (NTAPI *create)(PVOID *, PDEVICE_OBJECT, PVOID) = api("PoCreatePowerRequest");
    NTSTATUS (NTAPI *set)(PVOID, ULONG) = api("PoSetPowerRequest");
    NTSTATUS (NTAPI *clear)(PVOID, ULONG) = api("PoClearPowerRequest");
    APC_QUERY refresh = api("KdRefreshDebuggerNotPresent");
    UCHAR utf[] = { 65, 0, 0xc3, 0xa9, 0xf0, 0x9f, 0x98, 0x80 }, out[sizeof(utf)];
    WCHAR wide[] = { 65, 0, 0xe9, 0xd83d, 0xde00 }, back[5], upper[] = { 65, 0, 0xc9 };
    ULONG bytes;
    PVOID request = NULL;

    CHECK(decode(NULL, 0, &bytes, utf, sizeof(utf)) == STATUS_SUCCESS && bytes == sizeof(wide));
    CHECK(decode(back, sizeof(back), &bytes, utf, sizeof(utf)) == STATUS_SUCCESS);
    CHECK(bytes == sizeof(wide) && !memcmp(wide, back, bytes));
    CHECK(decode(back, 8, &bytes, utf, sizeof(utf)) == STATUS_BUFFER_TOO_SMALL && bytes == 6);
    CHECK(decode(back, sizeof(back), &bytes, utf + 5, 1) == 0x107 && bytes == 2 && back[0] == 0xfffd);
    CHECK(encode(NULL, 0, &bytes, wide, sizeof(wide)) == STATUS_SUCCESS && bytes == sizeof(utf));
    CHECK(encode(out, sizeof(out), &bytes, wide, sizeof(wide)) == STATUS_SUCCESS);
    CHECK(bytes == sizeof(utf) && !memcmp(utf, out, bytes));
    CHECK(encode(out, 7, &bytes, wide, sizeof(wide)) == STATUS_BUFFER_TOO_SMALL && bytes == 4);
    CHECK(encode(out, sizeof(out), &bytes, wide + 4, 2) == 0x107 && bytes == 3 && out[0] == 0xef);
    CHECK(lower(0xc9) == 0xe9 && compare(wide, 3, upper, 3, TRUE) == 0);
    CHECK(compare(wide, 3, upper, 3, FALSE) > 0 && compare(wide, 2, upper, 3, TRUE) < 0);
    CHECK(compare(wide, 5, upper, 2, FALSE) == 3);
    CHECK(compare(upper, 2, wide, 5, TRUE) == -3);

    CHECK(create(&request, &pdo, &pdo) == STATUS_SUCCESS && request && liveRegistrations == 1);
    CHECK(clear(request, 1) == STATUS_INVALID_PARAMETER);
    CHECK(set(request, 1) == STATUS_SUCCESS && set(request, 1) == STATUS_SUCCESS);
    CHECK(clear(request, 1) == STATUS_SUCCESS && clear(request, 1) == STATUS_SUCCESS);
    CHECK(clear(request, 1) == STATUS_INVALID_PARAMETER && set(request, 3) == STATUS_INVALID_PARAMETER);
    ((VOID (NTAPI *)(PVOID))api("PoDeletePowerRequest"))(request);
    CHECK(!liveRegistrations);
    failAllocation = 1;
    CHECK(create(&request, &pdo, &pdo) == STATUS_INSUFFICIENT_RESOURCES && !request);
    failAllocation = 0;
    ((VOID (NTAPI *)(PULONG))api("PoStartDeviceBusy"))(&idleCounter);
    CHECK(busyCalls == 1 && !idleCounter);
    idleCounter = 7;
    ((VOID (NTAPI *)(PULONG))api("PoEndDeviceBusy"))(&idleCounter);
    CHECK(busyCalls == 1 && idleCounter == 7);
    ((VOID (NTAPI *)(PULONG))api("PoSetDeviceBusyEx"))(&idleCounter);
    CHECK(busyCalls == 2 && !idleCounter);
    CHECK(refresh());
    debuggerAbsent = FALSE;
    CHECK(!refresh());
}

/* The table's sscanf_s is cdecl and answers rtwlanu.sys's call,
 * sscanf_s(p, "%x", &value) on comma-separated hex bytes; the subset itself
 * is qa/wdmscanf_test.c's. */
static void testScan(void)
{
    typedef int (WK_CDECL *SCAN)(const char *, const char *, ...);
    SCAN scan = (SCAN)api("sscanf_s");
    int value = 0x5a5a5a5a;
    char word[4] = { 0x5a, 0x5a, 0x5a, 0x5a };

    CHECK(scan("1A,ff", "%x", &value) == 1 && value == 0x1a);
    CHECK(scan(" ff", "%x", &value) == 1 && value == 0xff);
    value = 0x5a5a5a5a;
    CHECK(scan("", "%x", &value) == -1 && value == 0x5a5a5a5a);
    CHECK(scan(",", "%x", &value) == 0 && value == 0x5a5a5a5a);
    CHECK(scan("abcd", "%s", word, (unsigned)sizeof(word)) == 0 && word[0] == 0);
    CHECK(WkLoaderLookup600(Wk600Exports, FALSE, 0x120, "sscanf_s") == NULL);
}

/* The amendment 8 rows: the run-time routines are cdecl, the Pcw routines
 * NTAPI, and none is given below 6.00. The rules themselves are
 * qa/wdmcrts_test.c's; this follows the Intel 8260's own sequence
 * (NETwsn04.sys: register, create an instance over the adapter, close, then
 * unregister) through the table, the backend's allocation and lock. */
typedef struct { USHORT Id, StructIndex, Offset, Size; } TEST_PCW_COUNTER;
typedef struct { const VOID *Data; ULONG Size; } TEST_PCW_DATA;
typedef struct {
    ULONG Version;
    const UNICODE_STRING *Name;
    ULONG CounterCount;
    const TEST_PCW_COUNTER *Counters;
    PVOID Callback, Context;
} TEST_PCW_INFO;

static void testWin7Rt(void)
{
    typedef int (WK_CDECL *COPY)(void *, size_t, const void *, size_t);
    typedef int (WK_CDECL *STRING)(char *, size_t, const char *);
    typedef int (WK_CDECL *NSTRING)(char *, size_t, const char *, size_t);
    typedef size_t (WK_CDECL *LENGTH)(const char *, size_t);
    typedef int (WK_CDECL *PRINT)(char *, size_t, const char *, ...);
    typedef NTSTATUS (NTAPI *REGISTER)(PVOID *, TEST_PCW_INFO *);
    typedef VOID (NTAPI *RELEASE)(PVOID);
    typedef NTSTATUS (NTAPI *CREATE)(PVOID *, PVOID, const UNICODE_STRING *, ULONG, TEST_PCW_DATA *);
    COPY copy = (COPY)api("memcpy_s");
    STRING strcpyS = (STRING)api("strcpy_s"), strcatS = (STRING)api("strcat_s");
    NSTRING strncpyS = (NSTRING)api("strncpy_s");
    LENGTH strnlenS = (LENGTH)api("strnlen");
    PRINT print = (PRINT)api("sprintf_s");
    REGISTER reg = (REGISTER)api("PcwRegister");
    RELEASE unreg = (RELEASE)api("PcwUnregister"), close = (RELEASE)api("PcwCloseInstance");
    CREATE create = (CREATE)api("PcwCreateInstance");
    static WCHAR setName[] = { 'I', 'n', 't', 'e', 'l', 0 };
    static WCHAR instanceName[] = { 'W', 'i', 'F', 'i', 0 };
    static const TEST_PCW_COUNTER counters[2] = { { 0, 0, 0x100, 4 }, { 1, 0, 0x104, 4 } };
    UNICODE_STRING set = { 10, 12, setName }, instanceString = { 8, 10, instanceName };
    TEST_PCW_INFO info = { 0x100, &set, 2, counters, NULL, NULL };
    UCHAR adapter[0x200];
    TEST_PCW_DATA data = { adapter, sizeof(adapter) };
    PVOID registration = NULL, instance = NULL;
    char text[8];
    const char *names[] = { "memcpy_s", "sprintf_s", "strcat_s", "strcpy_s", "strncpy_s", "strnlen",
                            "PcwRegister", "PcwUnregister", "PcwCreateInstance", "PcwCloseInstance" };
    unsigned i;
    int live = liveRegistrations;

    CHECK(copy(text, sizeof(text), "abc", 4) == 0 && !strcmp(text, "abc"));
    CHECK(copy(text, 2, "abc", 4) == 34 && text[0] == 0 && text[1] == 0);
    CHECK(strcpyS(text, sizeof(text), "ab") == 0 && strcatS(text, sizeof(text), "cd") == 0 && !strcmp(text, "abcd"));
    CHECK(strcatS(text, sizeof(text), "efgh") == 34 && text[0] == 0);
    CHECK(strncpyS(text, 4, "abcdef", (size_t)-1) == 80 && !strcmp(text, "abc"));
    CHECK(strnlenS("abcdef", 3) == 3);
    CHECK(print(text, sizeof(text), "%s-%d", "a", 42) == 4 && !strcmp(text, "a-42"));
    CHECK(print(text, 4, "%d", 1234) == -1 && text[0] == 0);

    CHECK(reg(&registration, &info) == STATUS_SUCCESS && registration);
    CHECK(create(&instance, registration, &instanceString, 1, &data) == STATUS_SUCCESS && instance);
    CHECK(liveRegistrations == live + 2);
    close(instance);
    unreg(registration);
    CHECK(liveRegistrations == live);
    failAllocation = 1;
    registration = NULL;
    CHECK(reg(&registration, &info) == (NTSTATUS)0xC0000017L && !registration);
    failAllocation = 0;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        CHECK(WkLoaderLookup600(Wk600Exports, FALSE, 0x120, names[i]) == NULL);
}

static void testCoverage(void)
{
    PVOID (NTAPI *allocateRundown)(POOL_TYPE, ULONG) = api("ExAllocateCacheAwareRundownProtection");
    VOID (NTAPI *freeRundown)(PVOID) = api("ExFreeCacheAwareRundownProtection");
    PMDL (NTAPI *allocatePages)(PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
                              SIZE_T, MEMORY_CACHING_TYPE, ULONG) = api("MmAllocatePagesForMdlEx");
    PVOID *badPointer = api("MmBadPointer");
    ULONG (NTAPI *random)(PULONG) = api("RtlRandomEx");
    PHYSICAL_ADDRESS zero = { .QuadPart = 0 }, ceiling = { .QuadPart = 0xfffff };
    ULONG_PTR *rundown;
    ULONG seed = 1, other = 1;
    PMDL mdl;
    unsigned i;

    CHECK(!allocateRundown((POOL_TYPE)3, 0x5678));
    failAllocation = 1;
    CHECK(!allocateRundown(PagedPool, 0x5678));
    failAllocation = 0;
    rundown = allocateRundown(PagedPool, 0x5678);
    CHECK(rundown && *rundown == 0 && liveRegistrations == 1);
    if (rundown) freeRundown(rundown);
    CHECK(liveRegistrations == 0);
    CHECK(badPointer == &Wk600BadPointer && *badPointer != NULL);

    CHECK(random(&seed) == 2745024 && seed == 2745024);
    CHECK(random(&other) == seed && other == seed);
    other = 0x67bdc4ecUL;
    CHECK(random(&other) == 0x00235ac6UL && other == 0x00235ac6UL);
    for (i = 0; i < 128; ++i) {
        ULONG value = random(&seed);
        CHECK(value == seed && value < 0x7fffffffUL);
    }

    CHECK(!allocatePages(zero, ceiling, zero, 4096, MmNonCached, 0));
    CHECK(!allocatePages(zero, ceiling, zero, 4096, MmCached, 8));
    CHECK(!allocatePages(zero, ceiling, zero, 4096, MmCached, 0x20));
    CHECK(!allocatePages(zero, ceiling, zero, 0, MmCached, 0));
    CHECK(!allocatePages(zero, ceiling, zero, 8192, MmCached, 4));
    CHECK(mdlReleased == 1 && mdlUnmapped == 0 && liveRegistrations == 0);
    mdlMapFails = 1;
    CHECK(!allocatePages(zero, ceiling, zero, 4096, MmCached, 0));
    CHECK(mdlReleased == 2 && mdlUnmapped == 0 && liveRegistrations == 0);
    mdlMapFails = 0;
    mdl = allocatePages(zero, ceiling, zero, 8192, MmCached, 1);
    CHECK(mdl && mdl->ByteCount == 4096 && mdlUnmapped == 0 && mdlPages[0] == 0xa5);
    if (mdl) { baseReleasePages(mdl); WkSvcFree(mdl); }
    mdl = allocatePages(zero, ceiling, zero, 4096, MmCached, 0x16);
    CHECK(mdl && mdl->ByteCount == 4096 && mdlUnmapped == 1);
    for (i = 0; i < sizeof(mdlPages); ++i)
        if (mdlPages[i]) break;
    CHECK(i == sizeof(mdlPages));
    if (mdl) { baseReleasePages(mdl); WkSvcFree(mdl); }
    CHECK(liveRegistrations == 0);
}

static void testLegacyListsAndResources(void)
{
    typedef PVOID (NTAPI *FIRST)(const SLIST_HEADER *);
    typedef ULONG (NTAPI *BIT_COUNT)(ULONG_PTR);
    typedef NTSTATUS (NTAPI *CM_ENCODE)(PCM_PARTIAL_RESOURCE_DESCRIPTOR, UCHAR, ULONGLONG, ULONGLONG);
    typedef ULONGLONG (NTAPI *CM_DECODE)(PCM_PARTIAL_RESOURCE_DESCRIPTOR, ULONGLONG *);
    typedef NTSTATUS (NTAPI *IO_ENCODE)(PIO_RESOURCE_DESCRIPTOR, UCHAR, ULONGLONG, ULONGLONG,
                                         ULONGLONG, ULONGLONG);
    typedef ULONGLONG (NTAPI *IO_DECODE)(PIO_RESOURCE_DESCRIPTOR, ULONGLONG *, ULONGLONG *, ULONGLONG *);
    typedef NTSTATUS (NTAPI *CLOSEST)(ULONGLONG, ULONGLONG *);
    FIRST first = (FIRST)api("FirstEntrySList");
    BIT_COUNT count = (BIT_COUNT)api("RtlNumberOfSetBitsUlongPtr");
    CM_ENCODE cmEncode = (CM_ENCODE)api("RtlCmEncodeMemIoResource");
    CM_DECODE cmDecode = (CM_DECODE)api("RtlCmDecodeMemIoResource");
    IO_ENCODE ioEncode = (IO_ENCODE)api("RtlIoEncodeMemIoResource");
    IO_DECODE ioDecode = (IO_DECODE)api("RtlIoDecodeMemIoResource");
    CLOSEST closest = (CLOSEST)api("RtlFindClosestEncodableLength");
    const ULONGLONG start = WK_U64C(0x1122334455667788);
    const ULONGLONG large = WK_U64C(0x100000000);
    SLIST_HEADER head = { 0 };
    SINGLE_LIST_ENTRY entry = { NULL };
    CM_PARTIAL_RESOURCE_DESCRIPTOR cm = { 0 }, savedCm;
    IO_RESOURCE_DESCRIPTOR io = { 0 }, savedIo;
    ULONGLONG a, b, c;

    CHECK(first(&head) == NULL);
    head.Next.Next = &entry;
    head.Depth = 1;
    CHECK(first(&head) == &entry && head.Next.Next == &entry && head.Depth == 1);
    CHECK(count(0) == 0 && count(0x10101) == 3 && count((ULONG_PTR)-1) == sizeof(ULONG_PTR) * 8);

    cm.Flags = 0x401;
    cm.ShareDisposition = 2;
    CHECK(cmEncode(&cm, 7, 4096, start) == STATUS_SUCCESS);
    CHECK(cm.Type == 3 && cm.Flags == 1 && cm.ShareDisposition == 2);
    CHECK(cmDecode(&cm, &a) == 4096 && a == start);
    CHECK(cmEncode(&cm, 3, large, start) == STATUS_SUCCESS);
    CHECK(cm.Type == 7 && cm.Flags == 0x201 && cm.u.Memory.Length == 0x1000000);
    CHECK(cmDecode(&cm, NULL) == large);
    savedCm = cm;
    CHECK(cmEncode(&cm, 1, large, start) == STATUS_INVALID_PARAMETER);
    CHECK(cmEncode(&cm, 3, large + 1, start) == STATUS_UNSUCCESSFUL);
    CHECK(!memcmp(&cm, &savedCm, sizeof(cm)));
    cm.Flags = 0;
    CHECK(cmDecode(&cm, &a) == 0 && a == start);
    CHECK(cmEncode(&cm, 3, WK_U64C(0xffffffff0000), start) == STATUS_SUCCESS);
    CHECK(cm.Flags == 0x400 && cmDecode(&cm, &a) == WK_U64C(0xffffffff0000) && a == start);
    CHECK(cmEncode(&cm, 3, WK_U64C(0xffffffff00000000), start) == STATUS_SUCCESS);
    CHECK(cm.Flags == 0x800 && cmDecode(&cm, &a) == WK_U64C(0xffffffff00000000) && a == start);

    io.Flags = 0x404;
    io.Option = 2;
    CHECK(ioEncode(&io, 3, large, 0x81, start, start + large) == STATUS_SUCCESS);
    CHECK(io.Type == 7 && io.Flags == 0x204 && io.Option == 2);
    CHECK(ioDecode(&io, &a, &b, &c) == large && a == 0x8100 && b == start && c == start + large);
    savedIo = io;
    CHECK(ioEncode(&io, 3, large + 1, 1, 0, 0) == STATUS_UNSUCCESSFUL);
    CHECK(ioEncode(&io, 3, large, large << 8, 0, 0) == STATUS_UNSUCCESSFUL);
    CHECK(ioEncode(&io, 2, 5, 1, 0, 0) == STATUS_INVALID_PARAMETER);
    CHECK(ioEncode(&io, 3, 4096, large << 8, 0, 0) == STATUS_UNSUCCESSFUL);
    CHECK(!memcmp(&io, &savedIo, sizeof(io)));
    CHECK(ioEncode(&io, 3, 4096, large, 0, 0) == STATUS_SUCCESS);
    CHECK(io.Type == 7 && ioDecode(&io, &a, NULL, NULL) == 4096 && a == large);
    io = savedIo;
    io.Flags = 0;
    CHECK(ioDecode(&io, &a, &b, &c) == 0 && a == 0 && b == start && c == start + large);
    CHECK(ioEncode(&io, 1, 16, 4, 0x100, 0x1ff) == STATUS_SUCCESS);
    CHECK(ioDecode(&io, &a, &b, &c) == 16 && a == 4 && b == 0x100 && c == 0x1ff);
    io.Flags = 4;
    CHECK(ioEncode(&io, 3, WK_U64C(0xffffffff00000000), large, 0, start) == STATUS_SUCCESS);
    CHECK(io.Flags == 0x804 && ioDecode(&io, &a, &b, &c) == WK_U64C(0xffffffff00000000));
    CHECK(a == large && b == 0 && c == start);

    CHECK(closest(4097, &a) == STATUS_SUCCESS && a == 4097);
    CHECK(closest(large + 1, &a) == STATUS_SUCCESS && a == large + 256);
    CHECK(closest(WK_U64C(0xffffffff01), &a) == STATUS_SUCCESS && a == (large << 8));
    CHECK(closest(WK_U64C(0xffffffff00000000), &a) == STATUS_SUCCESS && a == WK_U64C(0xffffffff00000000));
    CHECK(closest(WK_U64C(0xffffffff00000001), &a) == STATUS_UNSUCCESSFUL && a == 0);
}

static void testLegacyPlatformQueries(void)
{
    typedef ULONGLONG (NTAPI *FEATURES)(ULONGLONG);
    typedef BOOLEAN (NTAPI *POWER_WATCHDOG)(PDEVICE_OBJECT, PULONG);
    typedef NTSTATUS (NTAPI *DPC_WATCHDOG)(PVOID);
    typedef NTSTATUS (NTAPI *CHANGE)(ULONG, ULONG, PVOID, ULONG, PVOID, PULONG);
    typedef NTSTATUS (NTAPI *WRAP)(PVOID *, PVOID *);
    FEATURES features = (FEATURES)api("RtlGetEnabledExtendedFeatures");
    POWER_WATCHDOG power = (POWER_WATCHDOG)api("PoQueryWatchdogTime");
    DPC_WATCHDOG dpc = (DPC_WATCHDOG)api("KeQueryDpcWatchdogInformation");
    CHANGE change = (CHANGE)api("KdChangeOption");
    WRAP wrap = (WRAP)api("PsWrapApcWow64Thread");
    DEVICE_OBJECT pdo = { 0 };
    ULONG seconds = 73, info[5] = { 1, 2, 3, 4, 5 }, needed = 42;
    ULONG expected[] = { 1, 2, 3, 4, 5 };
    UCHAR disable = 1, out = 0x5a;
    PVOID context = &pdo, routine = &out;

    CHECK(features(0) == 0 && features(~WK_U64C(0)) == 0);
    CHECK(!power(&pdo, &seconds) && seconds == 73);
    /* No DPC watchdog: the fallback fails at every level and writes nothing. */
    workerIrql = PASSIVE_LEVEL;
    CHECK(dpc(info) == STATUS_UNSUCCESSFUL && !memcmp(info, expected, sizeof(info)));
    workerIrql = DISPATCH_LEVEL + 1;
    CHECK(dpc(info) == STATUS_UNSUCCESSFUL && !memcmp(info, expected, sizeof(info)));
    workerIrql = DISPATCH_LEVEL;
    CHECK(dpc(info) == STATUS_UNSUCCESSFUL && !memcmp(info, expected, sizeof(info)));
    workerIrql = PASSIVE_LEVEL;
    CHECK(change(0, 1, &disable, 0, NULL, &needed) == (NTSTATUS)0xc0000354L && needed == 42);
    CHECK(change(99, 0, NULL, 1, &out, NULL) == (NTSTATUS)0xc0000354L && out == 0x5a);
    CHECK(wrap(&context, &routine) == STATUS_SUCCESS && context == &pdo && routine == &out);
}

static void testShareAndRundown(void)
{
    typedef NTSTATUS (NTAPI *CHECK_SHARE)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS, BOOLEAN, PBOOLEAN);
    typedef VOID (NTAPI *SET_SHARE)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS, PBOOLEAN);
    typedef SIZE_T (NTAPI *RUNDOWN_SIZE)(VOID);
    typedef VOID (NTAPI *RUNDOWN_INIT)(PVOID, SIZE_T);
    CHECK_SHARE checkShare = (CHECK_SHARE)api("IoCheckShareAccessEx");
    SET_SHARE setShare = (SET_SHARE)api("IoSetShareAccessEx");
    RUNDOWN_SIZE size = (RUNDOWN_SIZE)api("ExSizeOfRundownProtectionCacheAware");
    RUNDOWN_INIT init = (RUNDOWN_INIT)api("ExInitializeRundownProtectionCacheAware");
    FILE_OBJECT file = { 0 };
    SHARE_ACCESS share = { 0 };
    BOOLEAN permission = FALSE;
    ULONG_PTR storage[] = { 12, 34 };

    CHECK(checkShare(1, 2, &file, &share, TRUE, &permission) == STATUS_UNSUCCESSFUL);
    CHECK(share.Readers == 1 && share.OpenCount == 1 && share.SharedRead == (FILE_SHARE_READ | 2));
    CHECK(checkShare(1, 2, &file, &share, FALSE, NULL) == STATUS_UNSUCCESSFUL);
    CHECK(share.OpenCount == 1 && share.SharedRead == 2);
    setShare(1, 4, &file, &share, &permission);
    CHECK(share.OpenCount == 100 && share.SharedRead == (FILE_SHARE_READ | 4));
    permission = TRUE;
    setShare(1, 4, &file, &share, &permission);
    CHECK(share.SharedRead == 4);

    CHECK(size() == sizeof(ULONG_PTR));
    init(storage, size() - 1);
    CHECK(storage[0] == 12 && storage[1] == 34);
    init(storage, sizeof(storage));
    CHECK(storage[0] == 0 && storage[1] == 34);
}

static void testInterruptActivityAndRegistry(void)
{
    typedef VOID (NTAPI *REPORT)(PVOID);
    typedef NTSTATUS (NTAPI *QUERY)(ULONG, PCWSTR, PRTL_QUERY_REGISTRY_TABLE, PVOID, PVOID);
    REPORT active = (REPORT)api("IoReportInterruptActive");
    REPORT inactive = (REPORT)api("IoReportInterruptInactive");
    QUERY query = (QUERY)api("RtlQueryRegistryValuesEx");
    RTL_QUERY_REGISTRY_TABLE table[3] = { 0 };
    WCHAR name[] = { 'x', 0 };
    ULONG parameters[] = { 3, 5, 7 }, env = 42, result = 0;

    active(parameters);
    CHECK(parameters[0] == 3 && parameters[1] == 5 && parameters[2] == 7);
    inactive(parameters);
    CHECK(parameters[0] == 3 && parameters[1] == 5 && parameters[2] == 7);

    registryCalls = 0;
    table[0].Name = table[1].Name = name;
    table[1].Flags = 0x100;
    CHECK(query(3, name, table, &result, &env) == STATUS_NOT_SUPPORTED);
    CHECK(registryCalls == 0 && result == 0);
    table[1].Flags = 0;
    CHECK(query(3, name, table, &result, &env) == STATUS_SUCCESS);
    CHECK(registryCalls == 1 && result == 42);
    unavailable = "RtlQueryRegistryValues";
    CHECK(query(3, name, table, &result, &env) == STATUS_NOT_SUPPORTED && registryCalls == 1);
    unavailable = NULL;
    /* PASSIVE_LEVEL only, and a NULL table is refused without being read. */
    workerIrql = APC_LEVEL;
    CHECK(query(3, name, table, &result, &env) == (NTSTATUS)0xc0000184L && registryCalls == 1);
    workerIrql = PASSIVE_LEVEL;
    CHECK(query(3, name, NULL, &result, &env) == STATUS_INVALID_PARAMETER && registryCalls == 1);
}

typedef struct {
    ULONG State, Number;
    NTSTATUS Status;
    WK_600_PROCESSOR_NUMBER Processor;
} CHANGE_NOTIFICATION;

typedef struct {
    ULONG Count, FailOn;
    CHANGE_NOTIFICATION Calls[6];
    NTSTATUS OperationStatus[6];
} PROCESSOR_CALLBACK_LOG;

static VOID NTAPI logProcessorChange(PVOID context, CHANGE_NOTIFICATION *change,
                                      NTSTATUS *status)
{
    PROCESSOR_CALLBACK_LOG *log = context;
    ULONG index = log->Count++;

    CHECK(index < 6);
    if (index >= 6) return;
    log->Calls[index] = *change;
    log->OperationStatus[index] = *status;
    CHECK(change->Processor.Group == 0 && change->Processor.Reserved == 0);
    CHECK(change->Processor.Number == change->Number);
    if (change->State == 0 && change->Number == log->FailOn)
        *status = STATUS_INSUFFICIENT_RESOURCES;
}

static void testProcessorChange(void)
{
    typedef VOID (NTAPI *NOTIFY)(PVOID, CHANGE_NOTIFICATION *, NTSTATUS *);
    typedef PVOID (NTAPI *REGISTER)(NOTIFY, PVOID, ULONG);
    typedef VOID (NTAPI *DEREGISTER)(PVOID);
    REGISTER reg = (REGISTER)api("KeRegisterProcessorChangeCallback");
    DEREGISTER dereg = (DEREGISTER)api("KeDeregisterProcessorChangeCallback");
    PROCESSOR_CALLBACK_LOG log = { 0 };
    const ULONG last = sizeof(KAFFINITY) * CHAR_BIT - 1;
    const ULONG cpus[] = { 0, 2, last };
    PVOID handle, second;
    ULONG i;

    CHECK(liveRegistrations == 0);
    processorMask = ((KAFFINITY)1 << last) | 5;
    log.FailOn = last + 1;
    handle = reg(logProcessorChange, &log, 1);
    CHECK(handle != NULL && log.Count == 6 && liveRegistrations == 1);
    for (i = 0; i < 6; ++i) {
        CHECK(log.Calls[i].State == i / 3 && log.Calls[i].Number == cpus[i % 3]);
        CHECK(log.Calls[i].Status == STATUS_SUCCESS && log.OperationStatus[i] == STATUS_SUCCESS);
    }
    second = reg(logProcessorChange, &log, 0);
    CHECK(second != NULL && second != handle && log.Count == 6 && liveRegistrations == 2);
    dereg(handle);
    CHECK(log.Count == 6 && liveRegistrations == 1);
    dereg(second);
    CHECK(log.Count == 6 && liveRegistrations == 0);

    log.Count = 0;
    log.FailOn = 2;
    handle = reg(logProcessorChange, &log, 1);
    CHECK(handle != NULL && log.Count == 3 && liveRegistrations == 1);
    CHECK(log.Calls[0].State == 0 && log.Calls[0].Number == 0);
    CHECK(log.Calls[1].State == 0 && log.Calls[1].Number == 2);
    CHECK(log.Calls[2].State == 2 && log.Calls[2].Number == 0);
    CHECK(log.Calls[2].Status == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(log.OperationStatus[2] == STATUS_INSUFFICIENT_RESOURCES);
    dereg(handle);
    CHECK(liveRegistrations == 0);

    log.Count = 0;
    log.FailOn = 0;
    handle = reg(logProcessorChange, &log, 1);
    CHECK(handle != NULL && log.Count == 1 && log.Calls[0].State == 0);
    dereg(handle);

    log.Count = 0;
    failAllocation = TRUE;
    CHECK(reg(logProcessorChange, &log, 1) == NULL && log.Count == 0);
    failAllocation = FALSE;
    unavailable = "KeQueryActiveProcessors";
    CHECK(reg(logProcessorChange, &log, 1) == NULL && log.Count == 0);
    unavailable = NULL;
    CHECK(liveRegistrations == 0);
    i = nullFrees;
    dereg(NULL);
    CHECK(nullFrees == (int)i && liveRegistrations == 0);
}

static unsigned ipiCalls;
static ULONG_PTR NTAPI phase2Ipi(ULONG_PTR value)
{
    CHECK(workerIrql == 29 && workMasked);
    ++ipiCalls;
    return value + 1;
}

/* Record 0083 section 11: the names supplied on 95 and the 98 family only. */
static void testNinexOnly(void)
{
    typedef ULONG_PTR (NTAPI *IPI)(ULONG_PTR (NTAPI *)(ULONG_PTR), ULONG_PTR);
    typedef ULONG (NTAPI *VERIFYING)(PVOID);
    IPI ipi = (IPI)api("KeIpiGenericCall");
    VERIFYING verifying = (VERIFYING)api("MmIsDriverVerifyingByAddress");
    int local;

    workerIrql = APC_LEVEL;
    CHECK(!verifying(&local) && workerIrql == APC_LEVEL);
    ipiCalls = 0;
    CHECK(ipi(phase2Ipi, 0x328) == 0x329 && ipiCalls == 1);
    CHECK(workerIrql == APC_LEVEL && !workMasked);
    workerIrql = DISPATCH_LEVEL;
    CHECK(ipi(phase2Ipi, 99) == 100 && ipiCalls == 2 && workerIrql == DISPATCH_LEVEL);
    workerIrql = 29;
    CHECK(ipi(phase2Ipi, 99) == 0 && ipiCalls == 2 && workerIrql == 29);
    CHECK(ipi(NULL, 99) == 0 && ipiCalls == 2);
    workerIrql = PASSIVE_LEVEL;
}

typedef struct {
    ULONG Size, Flags;
    PVOID Object;
    ULONG EventMask;
    PVOID Context;
} PHASE2_SESSION_NOTIFICATION;

static NTSTATUS NTAPI phase2Session(PVOID object, PVOID context, ULONG state, PVOID data)
{
    (void)object; (void)context; (void)state; (void)data;
    CHECK(FALSE);
    return STATUS_UNSUCCESSFUL;
}

static void testPhase2Container(void)
{
    typedef NTSTATUS (NTAPI *REGISTER)(ULONG, PVOID, const PHASE2_SESSION_NOTIFICATION *, ULONG, PVOID *);
    typedef VOID (NTAPI *UNREGISTER)(PVOID);
    typedef NTSTATUS (NTAPI *GET)(ULONG, PVOID, PVOID, ULONG);
    REGISTER registerSession = (REGISTER)api("IoRegisterContainerNotification");
    UNREGISTER unregisterSession = (UNREGISTER)api("IoUnregisterContainerNotification");
    GET get = (GET)api("IoGetContainerInformation");
    DEVICE_OBJECT device = { 0 };
    PHASE2_SESSION_NOTIFICATION info = { sizeof(info), 0, &device, 0xffffffffu, NULL };
    PVOID handle = NULL, other = &device;
    ULONG buffer[] = { 1, 2, 3 };

    expectedObject = &device;
    device.Type = IO_TYPE_DEVICE;
    CHECK(registerSession(1, phase2Session, &info, sizeof(info), &handle) == (NTSTATUS)0xc00000efL);
    CHECK(registerSession(0, phase2Session, &info, sizeof(info) - 1, &handle) == (NTSTATUS)0xc00000f2L);
    device.Type = 0;
    CHECK(registerSession(0, phase2Session, &info, sizeof(info), &handle) == (NTSTATUS)0xc00000f1L);
    device.Type = IO_TYPE_DEVICE;
    failAllocation = 1;
    CHECK(registerSession(0, phase2Session, &info, sizeof(info), &handle) == STATUS_INSUFFICIENT_RESOURCES);
    failAllocation = 0;
    CHECK(!handle && !references && !liveRegistrations);
    workerIrql = DISPATCH_LEVEL;
    CHECK(registerSession(0, phase2Session, &info, sizeof(info), &handle) == STATUS_INVALID_PARAMETER);
    workerIrql = APC_LEVEL;
    CHECK(registerSession(0, phase2Session, &info, sizeof(info), &handle) == STATUS_INVALID_PARAMETER);
    workerIrql = PASSIVE_LEVEL;
    CHECK(registerSession(0, phase2Session, &info, sizeof(info), &handle) == STATUS_SUCCESS);
    CHECK(handle && references == 1 && liveRegistrations == 1 && workerIrql == PASSIVE_LEVEL);
    CHECK(registerSession(0, phase2Session, &info, sizeof(info), &other) == (NTSTATUS)0xc0000021L);
    CHECK(other == &device && references == 1 && liveRegistrations == 1);
    unregisterSession(other);
    CHECK(references == 1 && liveRegistrations == 1);
    workerIrql = DISPATCH_LEVEL;
    unregisterSession(handle);
    CHECK(!references && !liveRegistrations && workerIrql == DISPATCH_LEVEL);
    workerIrql = PASSIVE_LEVEL;
    CHECK(registerSession(0, phase2Session, &info, sizeof(info), &handle) == STATUS_SUCCESS);
    CHECK(handle && references == 1 && liveRegistrations == 1);
    unregisterSession(handle);
    CHECK(!references && !liveRegistrations);
    CHECK(get(1, NULL, buffer, sizeof(buffer)) == (NTSTATUS)0xc00000efL);
    CHECK(get(0, NULL, buffer, sizeof(buffer) - 1) == (NTSTATUS)0xc00000f2L);
    CHECK(get(0, NULL, buffer, sizeof(buffer)) == (NTSTATUS)0xc00000f0L);
    CHECK(get(0, &device, buffer, sizeof(buffer)) == (NTSTATUS)0xc00000f0L);
    CHECK(buffer[0] == 1 && buffer[1] == 2 && buffer[2] == 3);
}

int main(void)
{
    unsigned i;
    testResolver();
    testGuardedImport();
    testVersionsAndCpu();
    testGuardedMutex();
    testWork();
    testAllocatedWork();
    testImageHolds();
    testCsq();
    testInterrupt();
    testRegistrations();
    testBugCheckReasons();
    testMisc();
    testTierBCpu();
    testTierBBackend();
    testUnicodeCase();
    testTierBTextAndPower();
    testScan();
    testWin7Rt();
    testCoverage();
    testLegacyListsAndResources();
    testLegacyPlatformQueries();
    testShareAndRundown();
    testInterruptActivityAndRegistry();
    testProcessorChange();
    testNinexOnly();
    testPhase2Container();
    for (i = 0; i < NameCount; ++i) CHECK(used[i]);
    printf("wdm600_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
