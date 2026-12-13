/* NT executive and dispatcher guest probe (design record 0097).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkke_imports.h"

/* Named slots keep the Windows 2000 DDK macros from bypassing the host. */
#define CALL(name, type) ((type)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))
#define CURRENT CALL(KeGetCurrentThread, PKTHREAD (NTAPI *)(VOID))
#define INIT_EVENT CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))
#define SET_EVENT CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))
#define WAIT CALL(KeWaitForSingleObject, NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
#define CREATE CALL(PsCreateSystemThread, NTSTATUS (NTAPI *)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID))
#define TERMINATE CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))
#define DEREFERENCE CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))
#define UNICODE CALL(RtlInitUnicodeString, VOID (NTAPI *)(PUNICODE_STRING, PCWSTR))
#define INTERRUPT_TIME CALL(KeQueryInterruptTime, ULONGLONG (NTAPI *)(VOID))
#define SYSTEM_TIME CALL(KeQuerySystemTime, VOID (NTAPI *)(PLARGE_INTEGER))
#define TICKS CALL(KeQueryTickCount, VOID (NTAPI *)(PLARGE_INTEGER))
#define INFO "WKKE: INFO "
#define WORKERS 4
#define ITERATIONS 100000
#define INCREMENT 0xF0000011UL
#define SECOND 10000000L

#include "wkke_timer.h"

static VOID check(PCSTR name, int passed)
{
    PRINT("WKKE: %s %s\n", passed ? "PASS" : "FAIL", name);
}

static LARGE_INTEGER interval(LONG ms)
{
    LARGE_INTEGER result;
    result.QuadPart = -10000 * ms;
    return result;
}

static NTSTATUS waitFor(PVOID object, LONG ms)
{
    LARGE_INTEGER timeout = interval(ms);
    return WAIT(object, Executive, KernelMode, FALSE, &timeout);
}

static VOID pauseFor(LONG ms)
{
    LARGE_INTEGER timeout = interval(ms);
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        (KernelMode, FALSE, &timeout);
}

static PVOID lookup(PCWSTR text)
{
    UNICODE_STRING name;
    UNICODE(&name, text);
    return CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&name);
}

static NTSTATUS joinThread(HANDLE handle)
{
    typedef NTSTATUS (NTAPI *REFERENCE)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE,
        PVOID *, POBJECT_HANDLE_INFORMATION);
    PVOID thread;
    NTSTATUS status = CALL(ObReferenceObjectByHandle, REFERENCE)
        (handle, SYNCHRONIZE, NULL, KernelMode, &thread, NULL);
    if (NT_SUCCESS(status)) {
        status = waitFor(thread, 5000);
        DEREFERENCE(thread);
    }
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(handle);
    return status;
}

static VOID NTAPI recordCallback(PVOID context, PVOID argument1, PVOID argument2)
{
    ULONG *trace = argument1;
    (void)argument2;
    *trace = (*trace << 4) | (ULONG)(ULONG_PTR)context;
}

static VOID testCallbacks(VOID)
{
    typedef NTSTATUS (NTAPI *CREATE_CALLBACK)(PVOID *, POBJECT_ATTRIBUTES, BOOLEAN, BOOLEAN);
    typedef PVOID (NTAPI *REGISTER_CALLBACK)(PVOID, PCALLBACK_FUNCTION, PVOID);
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attrs;
    PVOID object, registrations[3];
    ULONG i, trace = 0;
    NTSTATUS status;
    UNICODE(&name, L"\\Callback\\WkkeOrder");
    InitializeObjectAttributes(&attrs, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = CALL(ExCreateCallback, CREATE_CALLBACK)(&object, &attrs, TRUE, TRUE);
    if (NT_SUCCESS(status)) {
        for (i = 0; i < 3; ++i) {
            registrations[i] = CALL(ExRegisterCallback, REGISTER_CALLBACK)
                (object, recordCallback, (PVOID)(ULONG_PTR)(i + 1));
            if (!registrations[i]) break;
        }
        if (i == 3) CALL(ExNotifyCallback, VOID (NTAPI *)(PVOID, PVOID, PVOID))(object, &trace, NULL);
        while (i) CALL(ExUnregisterCallback, VOID (NTAPI *)(PVOID))(registrations[--i]);
        DEREFERENCE(object);
    }
    PRINT(INFO "ExNotifyCallback create=%08x order=%03x\n", status, trace);
    check("ExNotifyCallback", trace == 0x123);
}

static LARGE_INTEGER statistic;
static KEVENT startGate;

static VOID NTAPI addStatistic(PVOID context)
{
    ULONG i;
    (void)context;
    if (waitFor(&startGate, 5000) == STATUS_SUCCESS) {
        for (i = 0; i < ITERATIONS; ++i)
            CALL(ExInterlockedAddLargeStatistic, VOID (FASTCALL *)(PLARGE_INTEGER, ULONG))(&statistic, INCREMENT);
    }
    TERMINATE(STATUS_SUCCESS);
}

static VOID testStatistic(VOID)
{
    HANDLE threads[WORKERS];
    ULONG i, started;
    BOOLEAN joined = TRUE;
    const ULONGLONG expected = (ULONGLONG)WORKERS * ITERATIONS * INCREMENT + 0xFFFFFFF0UL;
    statistic.QuadPart = 0xFFFFFFF0UL;
    INIT_EVENT(&startGate, NotificationEvent, FALSE);
    for (started = 0; started < WORKERS; ++started) {
        NTSTATUS status = CREATE(&threads[started], SYNCHRONIZE, NULL, NULL, NULL, addStatistic, NULL);
        if (!NT_SUCCESS(status)) {
            PRINT(INFO "ExInterlockedAddLargeStatistic worker=%u status=%08x\n", started, status);
            break;
        }
    }
    SET_EVENT(&startGate, IO_NO_INCREMENT, FALSE);
    for (i = 0; i < started; ++i) {
        NTSTATUS status = joinThread(threads[i]);
        if (status != STATUS_SUCCESS) {
            joined = FALSE;
            PRINT(INFO "ExInterlockedAddLargeStatistic join=%u status=%08x\n", i, status);
        }
    }
    if (joined) PRINT(INFO "ExInterlockedAddLargeStatistic sum=%08x:%08x expected=%08x:%08x workers=%u\n",
                      statistic.HighPart, statistic.LowPart, (ULONG)(expected >> 32), (ULONG)expected, started);
    check("ExInterlockedAddLargeStatistic", joined && started == WORKERS && (ULONGLONG)statistic.QuadPart == expected);
}

static VOID testMutex(VOID)
{
    FAST_MUTEX mutex;
    PKTHREAD thread = CURRENT();
    PVOID owner = NULL;
    BOOLEAN acquired;
    mutex.Count = 1;
    mutex.Owner = NULL;
    mutex.Contention = 0;
    INIT_EVENT(&mutex.Event, SynchronizationEvent, FALSE);
    acquired = CALL(ExTryToAcquireFastMutex, BOOLEAN (FASTCALL *)(PFAST_MUTEX))(&mutex);
    if (acquired) {
        owner = mutex.Owner;
        CALL(ExReleaseFastMutex, VOID (FASTCALL *)(PFAST_MUTEX))(&mutex);
    }
    PRINT(INFO "ExTryToAcquireFastMutex acquired=%u owner=%p current=%p\n", acquired, owner, thread);
    check("ExTryToAcquireFastMutex", acquired && thread && owner == thread);
}

static VOID testClearEvent(VOID)
{
    KEVENT event;
    NTSTATUS before, after, set;
    INIT_EVENT(&event, NotificationEvent, TRUE);
    before = waitFor(&event, 0);
    CALL(KeClearEvent, VOID (NTAPI *)(PKEVENT))(&event);
    after = waitFor(&event, 0);
    SET_EVENT(&event, IO_NO_INCREMENT, FALSE);
    set = waitFor(&event, 0);
    check("KeClearEvent", before == STATUS_SUCCESS && after == STATUS_TIMEOUT && set == STATUS_SUCCESS);
}

static VOID testClock(VOID)
{
    typedef NTSTATUS (NTAPI *SET_TIME)(PLARGE_INTEGER, PLARGE_INTEGER);
    SET_TIME setTime = (SET_TIME)lookup(L"ZwSetSystemTime");
    LARGE_INTEGER low, high, wall, requested, previous, restored, wallAfter;
    ULONGLONG first, next, increment;
    ULONG i;
    BOOLEAN tracks = TRUE, monotonic = TRUE;
    increment = CALL(KeQueryTimeIncrement, ULONG (NTAPI *)(VOID))();
    first = next = INTERRUPT_TIME();
    for (i = 0; i < 8; ++i) {
        ULONGLONG old = next;
        low.QuadPart = high.QuadPart = 0; /* NT 3.1 writes only the low dword. */
        TICKS(&low);
        next = INTERRUPT_TIME();
        TICKS(&high);
        if (next < old) monotonic = FALSE;
        if (!next || next + increment < (ULONGLONG)low.QuadPart * increment ||
            next > ((ULONGLONG)high.QuadPart + 1) * increment) tracks = FALSE;
        pauseFor(25);
    }
    SYSTEM_TIME(&wall);
    PRINT(INFO "KeQueryInterruptTime uptime=%08x:%08x tick=%08x:%08x increment=%u system=%08x:%08x\n",
          (ULONG)(next >> 32), (ULONG)next, high.HighPart, high.LowPart, (ULONG)increment,
          wall.HighPart, wall.LowPart);
    check("KeQueryInterruptTime", monotonic && tracks && next > first && (ULONGLONG)wall.QuadPart > next);
    if (setTime) {
        NTSTATUS change, restore;
        ULONGLONG before, after;
        requested.QuadPart = wall.QuadPart + 120 * (LONGLONG)SECOND;
        before = INTERRUPT_TIME();
        change = setTime(&requested, &previous);
        if (NT_SUCCESS(change)) {
            SYSTEM_TIME(&wallAfter);
            after = INTERRUPT_TIME();
            restored.QuadPart = previous.QuadPart + (after >= before && after - before < 5 * SECOND ? after - before : 0);
            restore = setTime(&restored, NULL);
            PRINT(INFO "KeQueryInterruptTime wall_clock_restore=%08x\n", restore);
            check("KeQueryInterruptTime_wall_clock", NT_SUCCESS(restore) &&
                  wallAfter.QuadPart >= requested.QuadPart && after >= before && after - before < 5 * SECOND);
            return;
        }
        PRINT(INFO "KeQueryInterruptTime wall_clock_change_unavailable status=%08x\n", change);
    } else PRINT(INFO "KeQueryInterruptTime wall_clock_change_unavailable\n");
}

static KAPC regionApc, specialApc;
static KEVENT apcDelivered, specialDelivered;

static VOID apcNormal(PVOID context, PVOID one, PVOID two)
{
    (void)context; (void)one; (void)two;
    SET_EVENT(&apcDelivered, IO_NO_INCREMENT, FALSE);
}

static VOID apcKernel(PKAPC apc, PKNORMAL_ROUTINE *normal, PVOID *context, PVOID *one, PVOID *two)
{
    (void)apc; (void)normal; (void)context; (void)one; (void)two;
}

static VOID specialKernel(PKAPC apc, PKNORMAL_ROUTINE *normal, PVOID *context, PVOID *one, PVOID *two)
{
    (void)apc; (void)normal; (void)context; (void)one; (void)two;
    SET_EVENT(&specialDelivered, IO_NO_INCREMENT, FALSE);
}

static BOOLEAN queueKernelApc(PKAPC apc, PKKERNEL_ROUTINE kernel, PKNORMAL_ROUTINE normal)
{
    typedef VOID (NTAPI *INIT_APC)(PKAPC, PKTHREAD, ULONG, PKKERNEL_ROUTINE,
        PKRUNDOWN_ROUTINE, PKNORMAL_ROUTINE, KPROCESSOR_MODE, PVOID);
    typedef BOOLEAN (NTAPI *QUEUE_APC)(PKAPC, PVOID, PVOID, KPRIORITY);
    CALL(KeInitializeApc, INIT_APC)(apc, CURRENT(), 0, kernel, NULL, normal, KernelMode, NULL);
    return CALL(KeInsertQueueApc, QUEUE_APC)(apc, NULL, NULL, IO_NO_INCREMENT);
}

static VOID NTAPI testRegion(PVOID context)
{
    BOOLEAN queued, specialQueued, startupRegion = FALSE;
    NTSTATUS baseline, nested, innerLeave, finalLeave, special;
    (void)context;
    /* A system thread may start with normal APCs disabled. Establish
     * delivery at the baseline before adding the two regions under test. */
    INIT_EVENT(&apcDelivered, NotificationEvent, FALSE);
    if (!queueKernelApc(&regionApc, apcKernel, apcNormal)) {
        check("critical_region_baseline_queue", FALSE);
        TERMINATE(STATUS_UNSUCCESSFUL);
        return;
    }
    baseline = waitFor(&apcDelivered, 250);
    if (baseline == STATUS_TIMEOUT) {
        CALL(KeLeaveCriticalRegion, VOID (NTAPI *)(VOID))();
        startupRegion = TRUE;
        baseline = waitFor(&apcDelivered, 250);
    }
    if (baseline != STATUS_SUCCESS) {
        check("critical_region_baseline_delivery", FALSE);
        TERMINATE(STATUS_UNSUCCESSFUL);
        return;
    }
    CALL(KeEnterCriticalRegion, VOID (NTAPI *)(VOID))();
    CALL(KeEnterCriticalRegion, VOID (NTAPI *)(VOID))();
    INIT_EVENT(&apcDelivered, NotificationEvent, FALSE);
    INIT_EVENT(&specialDelivered, NotificationEvent, FALSE);
    specialQueued = queueKernelApc(&specialApc, specialKernel, NULL);
    special = specialQueued ? waitFor(&specialDelivered, 250) : STATUS_UNSUCCESSFUL;
    queued = queueKernelApc(&regionApc, apcKernel, apcNormal);
    nested = waitFor(&apcDelivered, 50);
    CALL(KeLeaveCriticalRegion, VOID (NTAPI *)(VOID))();
    innerLeave = waitFor(&apcDelivered, 50);
    CALL(KeLeaveCriticalRegion, VOID (NTAPI *)(VOID))();
    finalLeave = waitFor(&apcDelivered, 500);
    if (startupRegion) CALL(KeEnterCriticalRegion, VOID (NTAPI *)(VOID))();
    PRINT(INFO "KeLeaveCriticalRegion queued=%u startup_region=%u nested=%08x inner=%08x final=%08x\n",
          queued, startupRegion, nested, innerLeave, finalLeave);
    check("KeEnterCriticalRegion_KeLeaveCriticalRegion",
          queued && nested == STATUS_TIMEOUT && innerLeave == STATUS_TIMEOUT && finalLeave == STATUS_SUCCESS);
    PRINT(INFO "critical_region_special_apc queued=%u wait=%08x\n", specialQueued, special);
    check("critical_region_special_apc", specialQueued && special == STATUS_SUCCESS);
    TERMINATE(STATUS_SUCCESS);
}

static VOID testZone(VOID)
{
    ZONE_HEADER zone;
    KSPIN_LOCK lock;
    /* The DDK requires 8-byte alignment for both segments and blocks. */
    static ULONGLONG first[16], second[16];
    NTSTATUS init, extend = STATUS_UNSUCCESSFUL;
    ULONG count = 0, oldSize = 0, size = 0, seen = 0;
    const ULONG blockSize = 32, headerSize = sizeof(ZONE_SEGMENT_HEADER);
    const ULONG blocks = (sizeof(second) - headerSize) / blockSize;
    CALL(KeInitializeSpinLock, VOID (NTAPI *)(PKSPIN_LOCK))(&lock);
    init = CALL(ExInitializeZone, NTSTATUS (NTAPI *)(PZONE_HEADER, ULONG, PVOID, ULONG))(&zone, blockSize, first, sizeof(first));
    if (init == STATUS_SUCCESS) {
        while (!ExIsFullZone(&zone) && count <= blocks) {
            ExAllocateFromZone(&zone);
            ++count;
        }
        oldSize = zone.TotalSegmentSize;
        if (count == blocks && ExIsFullZone(&zone))
            extend = CALL(ExInterlockedExtendZone, NTSTATUS (NTAPI *)(PZONE_HEADER, PVOID, ULONG, PKSPIN_LOCK))
                (&zone, second, sizeof(second), &lock);
        count = 0;
        if (extend == STATUS_SUCCESS) {
            size = zone.TotalSegmentSize;
            while (!ExIsFullZone(&zone) && count <= blocks) {
                ULONG_PTR block, offset;
                ULONG slot;
                block = (ULONG_PTR)ExAllocateFromZone(&zone);
                offset = block - ((ULONG_PTR)second + headerSize);
                slot = (ULONG)(offset / blockSize);
                if (offset % blockSize || slot >= blocks || (seen & (1UL << slot))) break;
                seen |= 1UL << slot;
                ++count;
            }
        }
    }
    PRINT(INFO "ExInterlockedExtendZone init=%08x extend=%08x blocks=%u size=%u->%u\n",
          init, extend, count, oldSize, size);
    /* Native accounting excludes the trailing bytes that cannot form a block. */
    check("ExInterlockedExtendZone", extend == STATUS_SUCCESS && count == blocks &&
          ExIsFullZone(&zone) && size == oldSize + headerSize + blocks * blockSize);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    (void)driver; (void)device;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    typedef BOOLEAN (NTAPI *VERIFY_SUITE)(SUITE_TYPE);
    VERIFY_SUITE suite = (VERIFY_SUITE)lookup(L"ExVerifySuite");
    ULONG major, minor, build;
    INIT_TIMER_EX initEx;
    HANDLE worker;
    NTSTATUS status;
    (void)registry;
    if (driver->DriverExtension) driver->DriverExtension->AddDevice = addDevice;
    CALL(PsGetVersion, BOOLEAN (NTAPI *)(PULONG, PULONG, PULONG, PUNICODE_STRING))(&major, &minor, &build, NULL);
    PRINT(INFO "kernel NT %u.%u build %u\n", major, minor, build);
    PRINT(INFO "DbgBreakPoint address=%p\n", _imp__DbgBreakPoint);
    check("DbgBreakPoint", _imp__DbgBreakPoint != NULL);
    if (suite) PRINT(INFO "ExVerifySuite small_business=%u enterprise=%u terminal=%u\n",
                     suite(SmallBusiness), suite(Enterprise), suite(TerminalServer));
    else PRINT(INFO "ExVerifySuite unavailable\n");
    testCallbacks();
    testStatistic();
    testMutex();
    testClearEvent();
    testClock();
    status = CREATE(&worker, SYNCHRONIZE, NULL, NULL, NULL, testRegion, NULL);
    if (!NT_SUCCESS(status) || joinThread(worker) != STATUS_SUCCESS) check("critical_region_worker", FALSE);
    testZone();
    initEx = (INIT_TIMER_EX)lookup(L"KeInitializeTimerEx");
    if (initEx) testTimer("synchtimer", initEx);
    if (major == 3) testTimer("synchtimer_type_plus1", NULL);
    PRINT(INFO "complete\n");
    return STATUS_SUCCESS;
}
