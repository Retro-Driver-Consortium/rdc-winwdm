/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "probe.h"
#include "resource.h"
#include "wdm600.h"
#include "wdm600irq.h"
#include "wdm_csq.h"

typedef ULONG (NTAPI *COUNT_EX)(USHORT);
typedef ULONG (NTAPI *COUNT)(VOID);
typedef USHORT (NTAPI *SHORT_QUERY)(VOID);
#ifdef _WIN64
typedef VOID (NTAPI *MUTEX_ACTION)(PKGUARDED_MUTEX);
typedef BOOLEAN (NTAPI *MUTEX_TRY)(PKGUARDED_MUTEX);
#else
typedef VOID (FASTCALL *MUTEX_ACTION)(PFAST_MUTEX);
typedef BOOLEAN (FASTCALL *MUTEX_TRY)(PFAST_MUTEX);
/* The x86 DDK's KeRaiseIrql and KeLowerIrql macros call these HAL imports. */
#define KfRaiseIrql CALL(KfRaiseIrql, KIRQL (FASTCALL *)(KIRQL))
#define KfLowerIrql CALL(KfLowerIrql, VOID (FASTCALL *)(KIRQL))
#endif

/* Whether a name is the kernel's own export or this kit's supplement (the readings of record 0088 on
 * XP, Server 2003 and Vista run the same probe against both). */
static PVOID nativeAddress(PCWSTR name, USHORT size)
{
    UNICODE_STRING text;
    text.Buffer = (PWSTR)name;
    text.Length = (USHORT)(size - sizeof(WCHAR));
    text.MaximumLength = size;
    return CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&text);
}

#define WK_WIDE_(text) L##text
#define WK_WIDE(text) WK_WIDE_(text)
/* The 9x supplement lookup includes its own exports. Detect NT before
 * treating a matching lookup address as a native system implementation. */
static BOOLEAN nativeNt(VOID)
{
    static const WCHAR name[] = L"PsIsThreadTerminating";
    return nativeAddress(name, sizeof(name)) != NULL;
}

/* The system's module list (SystemModuleInformation, class 11), as the NT
 * kernels from 3.51 to Vista answer it. */
typedef struct {
    PVOID Section, MappedBase, ImageBase;
    ULONG ImageSize, Flags;
    USHORT LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    UCHAR FullPathName[256];
} WK_MODULE;
typedef struct {
    ULONG Count;
    WK_MODULE Modules[1];
} WK_MODULES;
typedef NTSTATUS (NTAPI *QUERY_SYSTEM)(ULONG, PVOID, ULONG, PULONG);
typedef PVOID (NTAPI *ALLOCATE_POOL)(POOL_TYPE, SIZE_T, ULONG);

static ULONG_PTR kernelBase, kernelSize;

/* The image of the kernel that exports PsIsThreadTerminating. A service is the
 * system's own when the address the probe was bound to lies in it. The answer
 * of MmGetSystemRoutineAddress cannot tell: the adopted image's lookup on
 * 2000, XP and Server 2003 answers the work-item family with the routines the
 * stub bound. The routines here are looked up, not imported, as the probe's
 * imports are the same on the 98 family. Read once at PASSIVE_LEVEL, on NT
 * only, before the checks. */
static VOID readKernelImage(VOID)
{
    static const WCHAR marker[] = L"PsIsThreadTerminating";
    static const WCHAR query[] = L"ZwQuerySystemInformation";
    static const WCHAR allocate[] = L"ExAllocatePoolWithTag";
    static const WCHAR release[] = L"ExFreePool";
    QUERY_SYSTEM querySystem;
    ALLOCATE_POOL allocatePool;
    POINTER_ACTION freePool;
    WK_MODULES *list = NULL;
    ULONG_PTR address;
    ULONG size, count, i;
    NTSTATUS status = STATUS_UNSUCCESSFUL;

    address = (ULONG_PTR)nativeAddress(marker, sizeof(marker));
    querySystem = (QUERY_SYSTEM)nativeAddress(query, sizeof(query));
    allocatePool = (ALLOCATE_POOL)nativeAddress(allocate, sizeof(allocate));
    freePool = (POINTER_ACTION)nativeAddress(release, sizeof(release));
    if (!address || !querySystem || !allocatePool || !freePool) return;
    for (size = 0x4000; size <= 0x100000; size *= 2) {
        list = (WK_MODULES *)allocatePool(NonPagedPool, size, 0x54363957);
        if (!list) return;
        status = querySystem(11, list, size, NULL);
        if (status != STATUS_INFO_LENGTH_MISMATCH) break;
        freePool(list);
        list = NULL;
    }
    if (!list) return;
    if (NT_SUCCESS(status)) {
        count = (size - (ULONG)FIELD_OFFSET(WK_MODULES, Modules)) / sizeof(WK_MODULE);
        if (list->Count < count) count = list->Count;
        for (i = 0; i < count; ++i) {
            ULONG_PTR base = (ULONG_PTR)list->Modules[i].ImageBase;
            if (address - base < list->Modules[i].ImageSize) {
                kernelBase = base;
                kernelSize = list->Modules[i].ImageSize;
                break;
            }
        }
    }
    freePool(list);
}

#define NATIVE_SERVICE(name) (CALL(name, PVOID) && kernelSize && \
    (ULONG_PTR)CALL(name, PVOID) - kernelBase < kernelSize)

static VOID mutexChecks(VOID)
{
#ifdef _WIN64
    KGUARDED_MUTEX mutex;
#else
    FAST_MUTEX mutex;
#endif
    QUERY apcs = CALL(KeAreApcsDisabled, QUERY);
    QUERY all = CALL(KeAreAllApcsDisabled, QUERY);
    MUTEX_TRY tryMutex = CALL(KeTryToAcquireGuardedMutex, MUTEX_TRY);
    BOOLEAN entered, left, acquired, released, tried;
#ifdef _WIN64
    BOOLEAN initialAll = all(), initialApcs = apcs(), stillGuarded;
#endif

    CALL(KeInitializeGuardedMutex, MUTEX_ACTION)(&mutex);
#ifndef _WIN64
    CHECK(KeInitializeGuardedMutex, mutex.Count == 1 && !mutex.Contention);
#endif
    CALL(KeEnterGuardedRegion, ACTION)();
    entered = all() && apcs();
    CALL(KeLeaveGuardedRegion, ACTION)();
#ifdef _WIN64
    left = all() == initialAll && apcs() == initialApcs;
#else
    left = !all() && !apcs();
#endif
    CHECK(KeEnterGuardedRegion, entered);
    CHECK(KeLeaveGuardedRegion, left);
    CHECK(KeAreAllApcsDisabled, entered && left);
    CHECK(KeAreApcsDisabled, entered && left);
    CALL(KeAcquireGuardedMutex, MUTEX_ACTION)(&mutex);
    acquired = all();
    CALL(KeReleaseGuardedMutex, MUTEX_ACTION)(&mutex);
#ifdef _WIN64
    released = all() == initialAll && apcs() == initialApcs;
#else
    released = !all() && mutex.Count == 1;
#endif
    CHECK(KeAcquireGuardedMutex, acquired);
    CHECK(KeReleaseGuardedMutex, released);
#ifdef _WIN64
    /* The native unsafe pair requires an existing guarded region at PASSIVE_LEVEL. */
    CALL(KeEnterGuardedRegion, ACTION)();
    CALL(KeAcquireGuardedMutexUnsafe, MUTEX_ACTION)(&mutex);
    stillGuarded = all();
    CALL(KeReleaseGuardedMutexUnsafe, MUTEX_ACTION)(&mutex);
    CHECK(KeAcquireGuardedMutexUnsafe, stillGuarded);
    CHECK(KeReleaseGuardedMutexUnsafe, all());
    CALL(KeLeaveGuardedRegion, ACTION)();
#else
    CALL(KeAcquireGuardedMutexUnsafe, MUTEX_ACTION)(&mutex);
    CHECK(KeAcquireGuardedMutexUnsafe, !all() && mutex.Count == 0);
    CALL(KeReleaseGuardedMutexUnsafe, MUTEX_ACTION)(&mutex);
    CHECK(KeReleaseGuardedMutexUnsafe, mutex.Count == 1);
#endif
    tried = tryMutex(&mutex);
#ifdef _WIN64
    /* Exercise the initialized mutex without interpreting its private fields. */
    CHECK(KeInitializeGuardedMutex, tried);
#endif
    CHECK(KeTryToAcquireGuardedMutex, tried && all());
    if (tried) CALL(KeReleaseGuardedMutex, MUTEX_ACTION)(&mutex);
}

static VOID NTAPI countDpc(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    (void)dpc; (void)arg1; (void)arg2;
    ++*(PULONG)context;
}

static VOID processorChecks(PDEVICE_OBJECT device)
{
    WK_600_PROCESSOR_NUMBER number, indexed;
    WK_600_GROUP_AFFINITY affinity, previous;
    WK_600_RELATIONSHIP topology;
    KAFFINITY mask = 0, saved;
    ULONG length = (ULONG)sizeof(topology), dpcRuns = 0;
    USHORT count = 0, node = 0xffff;
    KDPC dpc;
    KTIMER timer;
    LARGE_INTEGER due;
    BOOLEAN wasSet, cancelled, queued, leftQueued;

    CHECK(KeQueryActiveProcessorCount, CALL(KeQueryActiveProcessorCount, ULONG (NTAPI *)(KAFFINITY *))(&mask) == 1 && mask == 1);
    CHECK(KeQueryActiveProcessorCountEx, CALL(KeQueryActiveProcessorCountEx, COUNT_EX)(0xffff) == 1);
    CHECK(KeQueryMaximumProcessorCount, CALL(KeQueryMaximumProcessorCount, COUNT)() == 1);
    CHECK(KeQueryMaximumProcessorCountEx, CALL(KeQueryMaximumProcessorCountEx, COUNT_EX)(0) == 1);
    CHECK(KeQueryActiveGroupCount, CALL(KeQueryActiveGroupCount, SHORT_QUERY)() == 1);
    CHECK(KeQueryMaximumGroupCount, CALL(KeQueryMaximumGroupCount, SHORT_QUERY)() == 1);
    CHECK(KeGetCurrentProcessorNumberEx, CALL(KeGetCurrentProcessorNumberEx,
        ULONG (NTAPI *)(WK_600_PROCESSOR_NUMBER *))(&number) == 0 &&
        !number.Group && !number.Number && !number.Reserved);
    CHECK(KeQueryGroupAffinity, CALL(KeQueryGroupAffinity, KAFFINITY (NTAPI *)(USHORT))(0) == 1);
    CHECK(KeGetProcessorNumberFromIndex, CALL(KeGetProcessorNumberFromIndex,
        NTSTATUS (NTAPI *)(ULONG, WK_600_PROCESSOR_NUMBER *))(0, &indexed) == STATUS_SUCCESS &&
        !indexed.Group && !indexed.Number && !indexed.Reserved);
    CHECK(KeGetProcessorIndexFromNumber, CALL(KeGetProcessorIndexFromNumber,
        ULONG (NTAPI *)(WK_600_PROCESSOR_NUMBER *))(&number) == 0);
    CALL(KeQueryNodeActiveAffinity, VOID (NTAPI *)(USHORT, WK_600_GROUP_AFFINITY *, PUSHORT))(0, &affinity, &count);
    CHECK(KeQueryNodeActiveAffinity, affinity.Mask == 1 && affinity.Group == 0 && count == 1);
    CHECK(KeQueryNodeMaximumProcessorCount, CALL(KeQueryNodeMaximumProcessorCount, USHORT (NTAPI *)(USHORT))(0) == 1);
    CHECK(KeQueryHighestNodeNumber, CALL(KeQueryHighestNodeNumber, SHORT_QUERY)() == 0);
    CHECK(KeGetCurrentNodeNumber, CALL(KeGetCurrentNodeNumber, SHORT_QUERY)() == 0);
    /* WDK 7.1 RelGroup has one pointer-sized affinity mask per group. */
    CHECK(KeQueryLogicalProcessorRelationship, CALL(KeQueryLogicalProcessorRelationship,
        NTSTATUS (NTAPI *)(WK_600_PROCESSOR_NUMBER *, ULONG, PVOID, PULONG))(&number, 4, &topology, &length) == STATUS_SUCCESS &&
        length == sizeof(topology) && topology.Size == length && topology.Relationship == 4 &&
        topology.u.Group.ActiveGroupCount == 1 && topology.u.Group.ActiveProcessorMask == 1);
    CALL(KeSetSystemGroupAffinityThread, VOID (NTAPI *)(WK_600_GROUP_AFFINITY *, WK_600_GROUP_AFFINITY *))(&affinity, &previous);
    CHECK(KeSetSystemGroupAffinityThread, previous.Mask == 1 && previous.Group == 0);
    CALL(KeRevertToUserGroupAffinityThread, VOID (NTAPI *)(WK_600_GROUP_AFFINITY *))(&previous);
    CHECK(KeRevertToUserGroupAffinityThread, CALL(KeGetCurrentProcessorNumberEx,
        ULONG (NTAPI *)(WK_600_PROCESSOR_NUMBER *))(&number) == 0 && !number.Group);
    saved = CALL(KeSetSystemAffinityThreadEx, KAFFINITY (NTAPI *)(KAFFINITY))(1);
    /* A native kernel returns zero when the thread had no system affinity. */
    CHECK(KeSetSystemAffinityThreadEx, NATIVE_SERVICE(KeSetSystemAffinityThreadEx) ? (saved == 0 || saved == 1) : saved == 1);
    CALL(KeRevertToUserAffinityThreadEx, VOID (NTAPI *)(KAFFINITY))(saved);
    CHECK(KeRevertToUserAffinityThreadEx, CALL(KeQueryGroupAffinity, KAFFINITY (NTAPI *)(USHORT))(0) == 1);
    CHECK(IoGetDeviceNumaNode, device && CALL(IoGetDeviceNumaNode,
        NTSTATUS (NTAPI *)(PDEVICE_OBJECT, PUSHORT))(device, &node) == STATUS_SUCCESS && !node);

    CALL(KeInitializeThreadedDpc, VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))(&dpc, countDpc, &dpcRuns);
    CHECK(KeInitializeThreadedDpc, dpc.DeferredRoutine == countDpc && dpc.DeferredContext == &dpcRuns);
    CHECK(KeSetTargetProcessorDpcEx, CALL(KeSetTargetProcessorDpcEx,
        NTSTATUS (NTAPI *)(PKDPC, WK_600_PROCESSOR_NUMBER *))(&dpc, &number) == STATUS_SUCCESS);
    CALL(KeInitializeTimer, VOID (NTAPI *)(PKTIMER))(&timer);
    due.QuadPart = -600000000;
    wasSet = CALL(KeSetCoalescableTimer, BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, ULONG, ULONG, PKDPC))
        (&timer, due, 0, 5, &dpc);
    cancelled = CALL(KeCancelTimer, BOOLEAN (NTAPI *)(PKTIMER))(&timer);
    CHECK(KeSetCoalescableTimer, !wasSet && cancelled);
    queued = CALL(KeInsertQueueDpc, BOOLEAN (NTAPI *)(PKDPC, PVOID, PVOID))(&dpc, NULL, NULL);
    CALL(KeFlushQueuedDpcs, ACTION)();
    leftQueued = CALL(KeRemoveQueueDpc, BOOLEAN (NTAPI *)(PKDPC))(&dpc);
    CHECK(KeFlushQueuedDpcs, queued && !leftQueued && dpcRuns == 1);
}

typedef VOID (NTAPI *INIT_WORK)(PVOID, PVOID);
typedef VOID (NTAPI *QUEUE_EX)(PVOID, WK_600_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID);
typedef BOOLEAN (NTAPI *TRY_QUEUE)(PVOID, WK_600_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID);

typedef union {
    ULONGLONG Align;
    UCHAR Bytes[256];
} WORK_STORAGE;

typedef struct {
    KEVENT Done;
    PDEVICE_OBJECT Device;
    PVOID Item;
    ULONG Runs;
    BOOLEAN Valid;
} WORK_CHECK;

static VOID initWorkCheck(WORK_CHECK *work, PDEVICE_OBJECT device, PVOID item)
{
    initEvent(&work->Done);
    work->Device = device;
    work->Item = item;
    work->Runs = 0;
    work->Valid = TRUE;
}

static VOID NTAPI freeInRoutine(PDEVICE_OBJECT device, PVOID context)
{
    WORK_CHECK *work = (WORK_CHECK *)context;
    ++work->Runs;
    work->Valid = device == work->Device;
    CALL(IoFreeWorkItem, FREE_WORK)((PIO_WORKITEM)work->Item);
    signalEvent(&work->Done);
}

static VOID NTAPI countWorkEx(PVOID object, PVOID context, PVOID item)
{
    WORK_CHECK *work = (WORK_CHECK *)context;
    ++work->Runs;
    work->Valid = object == work->Device && item == work->Item;
    signalEvent(&work->Done);
}

static VOID allocatedWorkChecks(PDEVICE_OBJECT device)
{
    ALLOCATE_WORK allocate = CALL(IoAllocateWorkItem, ALLOCATE_WORK);
    PIO_WORKITEM basic = device ? allocate(device) : NULL;
    PIO_WORKITEM extended = device ? allocate(device) : NULL;
    WORK_CHECK work;
    BOOLEAN freedInside = FALSE, extendedRan = FALSE;

    CHECK(IoAllocateWorkItem, basic && extended);
    if (basic) {
        initWorkCheck(&work, device, basic);
        CALL(IoQueueWorkItem, QUEUE_WORK)(basic, freeInRoutine, DelayedWorkQueue, &work);
        freedInside = waitEvent(&work.Done) && work.Valid && work.Runs == 1;
    }
    if (extended) {
        initWorkCheck(&work, device, extended);
        CALL(IoQueueWorkItemEx, QUEUE_EX)(extended, countWorkEx, DelayedWorkQueue, &work);
        extendedRan = waitEvent(&work.Done) && work.Valid && work.Runs == 1;
        CALL(IoFreeWorkItem, FREE_WORK)(extended);
    }
    CHECK(IoFreeWorkItemInCallback, freedInside);
    CHECK(IoQueueWorkItemExAllocated, extendedRan);
}

static VOID NTAPI requeueWork(PVOID object, PVOID context, PVOID item)
{
    WORK_CHECK *work = (WORK_CHECK *)context;
    work->Valid = work->Valid && object == work->Device && item == work->Item;
    if (++work->Runs == 1) {
        CALL(IoQueueWorkItemEx, QUEUE_EX)(work->Item, requeueWork, DelayedWorkQueue, work);
        return;
    }
    CALL(IoUninitializeWorkItem, POINTER_ACTION)(work->Item);
    signalEvent(&work->Done);
}

static VOID callerWorkChecks(PDEVICE_OBJECT device, BOOLEAN usable)
{
    WORK_STORAGE storage;
    WORK_CHECK work, unexpected;
    BOOLEAN ran = FALSE, rejected = FALSE;

    if (usable) {
        initWorkCheck(&work, device, storage.Bytes);
        CALL(IoInitializeWorkItem, INIT_WORK)(device, storage.Bytes);
        CALL(IoQueueWorkItemEx, QUEUE_EX)(storage.Bytes, requeueWork, DelayedWorkQueue, &work);
        ran = waitEvent(&work.Done) && work.Valid && work.Runs == 2;
        initWorkCheck(&unexpected, device, storage.Bytes);
        rejected = !CALL(IoTryQueueWorkItem, TRY_QUEUE)
            (storage.Bytes, countWorkEx, DelayedWorkQueue, &unexpected);
    }
    CHECK(IoUninitializeWorkItem, ran && rejected);
    if (usable && !rejected) waitEvent(&unexpected.Done);
    CHECK(IoInitializeWorkItem, ran);
    CHECK(IoQueueWorkItemEx, ran);
    CHECK(IoWorkItemRequeue, ran);
}

typedef struct {
    KEVENT Entered, Release, Done;
    PDEVICE_OBJECT Device;
    ULONG Runs;
    BOOLEAN Valid;
} HELD_WORK;

static VOID NTAPI holdWorker(PDEVICE_OBJECT device, PVOID context)
{
    HELD_WORK *held = (HELD_WORK *)context;
    ++held->Runs;
    /* Pair the wakeup with the wait so the caller sees an occupied worker. */
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&held->Entered, 0, TRUE);
    held->Valid = waitEvent(&held->Release) && device == held->Device;
    signalEvent(&held->Done);
}

#define WORK_BURST 40
/* The burst must fit even when the probe starts on a small kernel stack. */
static WORK_STORAGE burstStorage[WORK_BURST];
static WORK_CHECK burstWork[WORK_BURST];

static BOOLEAN hasNativeExecutive(VOID)
{
    /* The supplement exposes this native export on 98 and Me. */
    static WCHAR apcName[] = L"KeInitializeApc";
    UNICODE_STRING apc = { sizeof(apcName) - sizeof(WCHAR), sizeof(apcName), apcName };
    return CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&apc) != NULL;
}

static VOID busyWorkerChecks(PDEVICE_OBJECT device, BOOLEAN usable)
{
    WORK_STORAGE storage;
    WORK_CHECK work;
    HELD_WORK held;
    PIO_WORKITEM blocker = usable ? CALL(IoAllocateWorkItem, ALLOCATE_WORK)(device) : NULL;
    TRY_QUEUE tryQueue = CALL(IoTryQueueWorkItem, TRY_QUEUE);
    NTSTATUS (NTAPI *delayThread)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER) =
        CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER));
    BOOLEAN native = hasNativeExecutive();
    BOOLEAN busyOk = FALSE, idleOk = FALSE, burstRan = FALSE;
    BOOLEAN busyAccepted;
    KIRQL old;
    ULONG i;
    LARGE_INTEGER delay;

    if (blocker) {
        initEvent(&held.Entered);
        initEvent(&held.Release);
        initEvent(&held.Done);
        held.Device = device;
        held.Runs = 0;
        held.Valid = FALSE;
        CALL(IoQueueWorkItem, QUEUE_WORK)(blocker, holdWorker, DelayedWorkQueue, &held);
        busyOk = waitEvent(&held.Entered) && held.Runs == 1;

        initWorkCheck(&work, device, storage.Bytes);
        CALL(IoInitializeWorkItem, INIT_WORK)(device, storage.Bytes);
        for (i = 0; i < WORK_BURST; ++i) {
            initWorkCheck(&burstWork[i], device, burstStorage[i].Bytes);
            CALL(IoInitializeWorkItem, INIT_WORK)(device, burstStorage[i].Bytes);
        }

        /* On the uniprocessor rigs the burst accumulates before it can run. */
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        busyAccepted = tryQueue(storage.Bytes, countWorkEx, DelayedWorkQueue, &work);
        busyOk = busyOk && !busyAccepted && work.Runs == 0;
        for (i = 0; i < WORK_BURST; ++i) {
            CALL(IoQueueWorkItemEx, QUEUE_EX)
                (burstStorage[i].Bytes, countWorkEx, DelayedWorkQueue, &burstWork[i]);
        }
        burstRan = held.Runs == 1;
        for (i = 0; i < WORK_BURST; ++i)
            if (burstWork[i].Runs) burstRan = FALSE;
        signalEvent(&held.Release);
        KeLowerIrql(old);

        idleOk = waitEvent(&held.Done) && held.Valid && held.Runs == 1;
        CALL(IoFreeWorkItem, FREE_WORK)(blocker);
        for (i = 0; i < WORK_BURST; ++i) {
            WORK_CHECK *entry = &burstWork[i];
            if (!waitEvent(&entry->Done) || !entry->Valid || entry->Runs != 1) burstRan = FALSE;
            CALL(IoUninitializeWorkItem, POINTER_ACTION)(entry->Item);
        }

        busyOk = busyOk && work.Runs == 0;
        /* A completion signal can wake us before the worker is idle again. */
        if (busyOk && idleOk) {
            BOOLEAN accepted = FALSE;
            delay.QuadPart = -100000;
            for (i = 0; i < (native ? 1UL : 100UL); ++i) {
                delayThread(KernelMode, FALSE, &delay);
                accepted = tryQueue(storage.Bytes, countWorkEx, DelayedWorkQueue, &work);
                if (accepted || work.Runs) break;
            }
            if (accepted) {
                BOOLEAN ran = waitEvent(&work.Done) && work.Valid && work.Runs == 1;
                idleOk = !native && ran;
            } else {
                if (native) delayThread(KernelMode, FALSE, &delay);
                idleOk = native && work.Runs == 0;
            }
        } else {
            idleOk = FALSE;
            /* Drain an unexpectedly accepted busy request before uninitializing. */
            if (busyAccepted) waitEvent(&work.Done);
        }
        CALL(IoUninitializeWorkItem, POINTER_ACTION)(storage.Bytes);
    }
    CHECK(IoTryQueueWorkItemBusy, busyOk);
    CHECK(IoTryQueueWorkItemIdle, idleOk);
    CHECK(IoWorkItemBurst40, burstRan);
}

static VOID workChecks(PDEVICE_OBJECT device)
{
    ULONG size = CALL(IoSizeofWorkItem, COUNT)();
    BOOLEAN usable = device && size && size <= sizeof(WORK_STORAGE);
    CHECK(IoSizeofWorkItem, size && size <= sizeof(WORK_STORAGE));
    allocatedWorkChecks(device);
    if (!CALL(IoInitializeWorkItem, INIT_WORK)) {
        CHECK(IoInitializeWorkItem, FALSE);
        return;
    }
    /* 0 where the caller-storage items are this kit's (the 98 family; 2000,
     * XP and Server 2003, where the stub serves the whole family), 1 where
     * they are the kernel's (Vista); the judge requires their checks at 0. */
    WkProbeLevel("work_native", NATIVE_SERVICE(IoInitializeWorkItem));
    if (!NATIVE_SERVICE(IoInitializeWorkItem))
        callerWorkChecks(device, usable);
    else if (usable) {
        WORK_STORAGE storage;
        WORK_CHECK work;
        initWorkCheck(&work, device, storage.Bytes);
        CALL(IoInitializeWorkItem, INIT_WORK)(device, storage.Bytes);
        CALL(IoQueueWorkItemEx, QUEUE_EX)(storage.Bytes, countWorkEx, DelayedWorkQueue, &work);
        CHECK(IoQueueWorkItemEx, waitEvent(&work.Done) && work.Valid && work.Runs == 1);
        CALL(IoUninitializeWorkItem, POINTER_ACTION)(storage.Bytes);
    }
    busyWorkerChecks(device, usable);
}

static PIRP queuedIrp;
static NTSTATUS NTAPI insertIrp(PIO_CSQ queue, PIRP irp, PVOID context)
{
    if (queue != context || queuedIrp) return STATUS_INVALID_PARAMETER;
    queuedIrp = irp;
    return STATUS_SUCCESS;
}
static VOID NTAPI removeIrp(PIO_CSQ queue, PIRP irp)
{
    (void)queue;
    if (queuedIrp == irp) queuedIrp = NULL;
}
static PIRP NTAPI peekIrp(PIO_CSQ queue, PIRP irp, PVOID context)
{
    (void)queue; (void)context;
    return irp ? NULL : queuedIrp;
}
/* The probe owns its IRP until removal; no other caller can cancel it. */
static VOID NTAPI lockCsq(PIO_CSQ queue, PKIRQL irql) { (void)queue; *irql = 0; }
static VOID NTAPI unlockCsq(PIO_CSQ queue, KIRQL irql) { (void)queue; (void)irql; }
static VOID NTAPI cancelIrp(PIO_CSQ queue, PIRP irp) { removeIrp(queue, irp); }

static VOID csqChecks(PIRP irp)
{
    IO_CSQ queue;
    IO_CSQ_IRP_CONTEXT context;
    NTSTATUS status;
    BOOLEAN inserted = FALSE;

    /* Seed probe state explicitly in case the loader leaves the PE data tail dirty. */
    WkProbeDetail("IoCsqInsertIrpEx", "initial_queue_nonnull", queuedIrp != NULL);
    queuedIrp = NULL;
    status = CALL(IoCsqInitializeEx, NTSTATUS (NTAPI *)(PIO_CSQ, PIO_CSQ_INSERT_IRP_EX, PIO_CSQ_REMOVE_IRP,
        PIO_CSQ_PEEK_NEXT_IRP, PIO_CSQ_ACQUIRE_LOCK, PIO_CSQ_RELEASE_LOCK, PIO_CSQ_COMPLETE_CANCELED_IRP))
        (&queue, insertIrp, removeIrp, peekIrp, lockCsq, unlockCsq, cancelIrp);
    CHECK(IoCsqInitializeEx, status == STATUS_SUCCESS && queue.Type == IO_TYPE_CSQ_EX);
    WkProbeDetail("IoCsqInsertIrpEx", "init_status", (ULONG)status);
    WkProbeDetail("IoCsqInsertIrpEx", "irp_allocated", irp != NULL);
    if (NT_SUCCESS(status) && irp) {
        WkProbeDetail("IoCsqInsertIrpEx", "irp_size", irp->Size);
        WkProbeDetail("IoCsqInsertIrpEx", "stack_count", irp->StackCount);
        WkProbeDetail("IoCsqInsertIrpEx", "previous_location", irp->CurrentLocation);
        WkProbeDetail("IoCsqInsertIrpEx", "cancel_before_insert", irp->Cancel);
        IoSetNextIrpStackLocation(irp);
        WkProbeDetail("IoCsqInsertIrpEx", "current_location", irp->CurrentLocation);
        status = CALL(IoCsqInsertIrpEx, NTSTATUS (NTAPI *)(PIO_CSQ, PIRP, PIO_CSQ_IRP_CONTEXT, PVOID))
            (&queue, irp, &context, &queue);
        WkProbeDetail("IoCsqInsertIrpEx", "insert_status", (ULONG)status);
        if (NT_SUCCESS(status)) {
            PIRP removed;
            WkProbeDetail("IoCsqInsertIrpEx", "queue_matches_irp", queuedIrp == irp);
            WkProbeDetail("IoCsqInsertIrpEx", "context_matches_irp", context.Irp == irp);
            inserted = queuedIrp == irp && context.Irp == irp;
            removed = CALL(IoCsqRemoveIrp, PIRP (NTAPI *)(PIO_CSQ, PIO_CSQ_IRP_CONTEXT))(&queue, &context);
            WkProbeDetail("IoCsqInsertIrpEx", "removed_matches_irp", removed == irp);
            WkProbeDetail("IoCsqInsertIrpEx", "queue_empty", queuedIrp == NULL);
            inserted = (BOOLEAN)(removed == irp && !queuedIrp && inserted);
        }
    }
    CHECK(IoCsqInsertIrpEx, inserted);
}

static BOOLEAN NTAPI unusedIsr(PKINTERRUPT interrupt, PVOID context)
{
    (void)interrupt; (void)context;
    return FALSE;
}

static VOID interruptChecks(VOID)
{
    WK_600_CONNECT connect;
    WK_600_DISCONNECT disconnect;
    WK_600_GROUP_AFFINITY affinity;
    PKINTERRUPT interrupt = NULL;
    NTSTATUS status;
    /* The native line/disconnect paths need a PDO and a real connection. */
    if (NATIVE_SERVICE(IoConnectInterruptEx) || NATIVE_SERVICE(IoDisconnectInterruptEx))
        return;
    connect.Version = WK_600_CONNECT_LINE;
    connect.u.line.Pdo = NULL;
    connect.u.line.Interrupt = &interrupt;
    connect.u.line.Routine = unusedIsr;
    connect.u.line.Context = NULL;
    connect.u.line.Lock = NULL;
    connect.u.line.Synchronize = 0;
    connect.u.line.FloatingSave = FALSE;
    status = CALL(IoConnectInterruptEx, NTSTATUS (NTAPI *)(WK_600_CONNECT *))(&connect);
    CHECK(IoConnectInterruptEx, status == (NTSTATUS)0xc0000225UL && !interrupt);
    CHECK(IoGetAffinityInterrupt, CALL(IoGetAffinityInterrupt,
        NTSTATUS (NTAPI *)(PKINTERRUPT, WK_600_GROUP_AFFINITY *))(interrupt, &affinity) ==
            (interrupt ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER));
    disconnect.Version = WK_600_CONNECT_LINE;
    disconnect.Context = interrupt;
    CALL(IoDisconnectInterruptEx, VOID (NTAPI *)(WK_600_DISCONNECT *))(&disconnect);
    CHECK(IoDisconnectInterruptEx, !interrupt);
}


typedef KIRQL (NTAPI *GET_IRQL)(VOID);

static KIRQL currentIrql(VOID)
{
#ifdef _WIN64
    return KeGetCurrentIrql();
#else
    return CALL(KeGetCurrentIrql, GET_IRQL)();
#endif
}

#ifndef _WIN64
static BOOLEAN NTAPI sampleIrql(PVOID context)
{
    *(PKIRQL)context = currentIrql();
    return TRUE;
}

static VOID connectedIrqlChecks(PKINTERRUPT interrupt, KIRQL expected, const char *name)
{
    KIRQL caller = 0xff, old = 0xff, locked = 0xff, released = 0xff;
    KIRQL synchronized = 0xff, returned = 0xff;
    BOOLEAN synced = FALSE;

    if (interrupt) {
        caller = currentIrql();
        old = CALL(KeAcquireInterruptSpinLock, KIRQL (NTAPI *)(PKINTERRUPT))(interrupt);
        locked = currentIrql();
        CALL(KeReleaseInterruptSpinLock, VOID (NTAPI *)(PKINTERRUPT, KIRQL))(interrupt, old);
        released = currentIrql();
        synced = CALL(KeSynchronizeExecution, BOOLEAN (NTAPI *)(PKINTERRUPT, PKSYNCHRONIZE_ROUTINE, PVOID))
            (interrupt, sampleIrql, &synchronized);
        returned = currentIrql();
    }
    WkProbeDetail(name, "expected", expected);
    WkProbeDetail(name, "caller", caller);
    WkProbeDetail(name, "old", old);
    WkProbeDetail(name, "locked", locked);
    WkProbeDetail(name, "released", released);
    WkProbeDetail(name, "synchronized", synchronized);
    WkProbeDetail(name, "returned", returned);
    WkProbeCheck(name, (BOOLEAN)(interrupt && caller == PASSIVE_LEVEL && old == caller && locked == expected &&
        released == caller && synced && synchronized == expected && returned == caller));
}

static VOID connectedInterruptChecks(VOID)
{
    typedef NTSTATUS (NTAPI *CONNECT)(PKINTERRUPT *, PKSERVICE_ROUTINE, PVOID, PKSPIN_LOCK,
                                     ULONG, KIRQL, KIRQL, KINTERRUPT_MODE, BOOLEAN, KAFFINITY, BOOLEAN);
    /* The rig's PC has no ISA sound device on IRQ 5. */
    const ULONG irq = 5;
    KIRQL irql = 0;
    KAFFINITY affinity = 0;
    ULONG vector;
    PKINTERRUPT interrupt = NULL;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    WK_600_CONNECT connect;
    WK_600_DISCONNECT disconnect;
    BOOLEAN route;

    vector = CALL(HalGetInterruptVector, ULONG (NTAPI *)(INTERFACE_TYPE, ULONG, ULONG, ULONG, PKIRQL, PKAFFINITY))
        (Isa, 0, irq, irq, &irql, &affinity);
    route = vector && irql > DISPATCH_LEVEL && affinity;
    WkProbeDetail("IoConnectInterrupt", "irq", irq);
    WkProbeDetail("IoConnectInterrupt", "vector", vector);
    WkProbeDetail("IoConnectInterrupt", "irql", irql);
    WkProbeDetail("IoConnectInterrupt", "affinity", (ULONG)affinity);
    if (route) {
        status = CALL(IoConnectInterrupt, CONNECT)(&interrupt, unusedIsr, NULL, NULL,
            vector, irql, irql, Latched, TRUE, affinity, FALSE);
    }
    CHECK(IoConnectInterrupt, status == STATUS_SUCCESS && interrupt);
    connectedIrqlChecks(NT_SUCCESS(status) ? interrupt : NULL, irql, "ConnectedInterruptIrql");
    if (NT_SUCCESS(status) && interrupt) {
        CALL(IoDisconnectInterrupt, VOID (NTAPI *)(PKINTERRUPT))(interrupt);
        interrupt = NULL;
    }

    connect.Version = WK_600_CONNECT_FULLY;
    /* DriverEntry has no PDO. The explicit vector and affinity identify the line. */
    connect.u.fully.Pdo = NULL;
    connect.u.fully.Interrupt = &interrupt;
    connect.u.fully.Routine = unusedIsr;
    connect.u.fully.Context = NULL;
    connect.u.fully.Lock = NULL;
    connect.u.fully.Synchronize = irql;
    connect.u.fully.FloatingSave = FALSE;
    connect.u.fully.Shared = TRUE;
    connect.u.fully.Vector = vector;
    connect.u.fully.Irql = irql;
    connect.u.fully.Mode = Latched;
    connect.u.fully.Mask = affinity;
    connect.u.fully.Group = 0;
    status = route ? CALL(IoConnectInterruptEx, NTSTATUS (NTAPI *)(WK_600_CONNECT *))(&connect) :
        STATUS_INVALID_PARAMETER;
    CHECK(IoConnectInterruptExFullySpecified, status == STATUS_SUCCESS && interrupt &&
        connect.Version == WK_600_CONNECT_FULLY);
    connectedIrqlChecks(NT_SUCCESS(status) ? interrupt : NULL, irql, "ConnectedInterruptExIrql");
    if (NT_SUCCESS(status) && interrupt) {
        disconnect.Version = WK_600_CONNECT_FULLY;
        disconnect.Context = interrupt;
        CALL(IoDisconnectInterruptEx, VOID (NTAPI *)(WK_600_DISCONNECT *))(&disconnect);
    }
}

#endif

static volatile ULONG callbackRuns;
static NTSTATUS NTAPI powerNotice(const GUID *setting, PVOID value, ULONG length, PVOID context)
{
    (void)setting; (void)value; (void)length;
    ++*(volatile ULONG *)context;
    return STATUS_SUCCESS;
}

static VOID NTAPI etwNotice(const GUID *source, ULONG enabled, UCHAR level,
                            ULONGLONG any, ULONGLONG all, PVOID filter, PVOID context)
{
    (void)source; (void)enabled; (void)level; (void)any; (void)all; (void)filter;
    ++*(volatile ULONG *)context;
}

static volatile ULONG etwRuns;

static VOID registrationChecks(PDEVICE_OBJECT device)
{
    static const GUID id = { 0x878c5e10, 0x8ec9, 0x4960, { 0x82, 0x45, 0xf1, 0x44, 0xca, 0x97, 0x40, 0x12 } };
    typedef NTSTATUS (NTAPI *POWER_REGISTER)(PDEVICE_OBJECT, const GUID *, PVOID, PVOID, PVOID *);
    typedef NTSTATUS (NTAPI *ETW_REGISTER)(const GUID *, PVOID, PVOID, ULONGLONG *);
    typedef NTSTATUS (NTAPI *ETW_WRITE)(ULONGLONG, PVOID, const GUID *, ULONG, PVOID);
    typedef NTSTATUS (NTAPI *ETW_WRITE_TRANSFER)(ULONGLONG, PVOID, const GUID *, const GUID *, ULONG, PVOID);
    typedef struct {
        USHORT Id;
        UCHAR Version, Channel, Level, Opcode;
        USHORT Task;
        ULONGLONG Keyword;
    } EVENT_INFO;
    /* WDK 7.1 COUNTED_REASON_CONTEXT, simple-string form. */
    typedef struct {
        ULONG Version, Flags;
        union {
            UNICODE_STRING Simple;
            struct {
                UNICODE_STRING FileName;
                USHORT Id;
                ULONG Count;
                PUNICODE_STRING Strings;
            } Resource;
        } u;
    } REASON;
    static WCHAR reasonText[] = L"WINWDM test";
    EVENT_INFO event = { 1, 0, 0, 4, 0, 0, 0 };
    REASON reason;
    PVOID power = NULL, request = NULL;
    ULONGLONG provider = 0;
    GUID activity = id;
    ULONG idle = 0;
    NTSTATUS powerStatus, etwStatus, requestStatus;

    /* Record the prior counter value before explicitly seeding both counters. */
    WkProbeDetail("PoUnregisterPowerSettingCallback", "initial_counter", callbackRuns);
    callbackRuns = 0;
    etwRuns = 0;
    powerStatus = CALL(PoRegisterPowerSettingCallback, POWER_REGISTER)
        (device, &id, (PVOID)powerNotice, (PVOID)&callbackRuns, &power);
    CHECK(PoRegisterPowerSettingCallback, powerStatus == STATUS_SUCCESS && power);
    WkProbeDetail("PoUnregisterPowerSettingCallback", "runs_after_register", callbackRuns);
    etwStatus = CALL(EtwRegister, ETW_REGISTER)(&id, (PVOID)etwNotice, (PVOID)&etwRuns, &provider);
    CHECK(EtwRegister, etwStatus == STATUS_SUCCESS && provider);
    WkProbeDetail("EtwUnregister", "runs_after_register", etwRuns);
    CHECK(EtwEventEnabled, provider && !CALL(EtwEventEnabled, BOOLEAN (NTAPI *)(ULONGLONG, PVOID))(provider, &event));
    CHECK(EtwProviderEnabled, provider && !CALL(EtwProviderEnabled, BOOLEAN (NTAPI *)(ULONGLONG, UCHAR, ULONGLONG))
        (provider, 4, 0));
    CHECK(EtwWrite, provider && CALL(EtwWrite, ETW_WRITE)(provider, &event, &activity, 0, NULL) == STATUS_SUCCESS);
    CHECK(EtwWriteTransfer, provider && CALL(EtwWriteTransfer, ETW_WRITE_TRANSFER)
        (provider, &event, &activity, &id, 0, NULL) == STATUS_SUCCESS);
    CHECK(EtwActivityIdControl, CALL(EtwActivityIdControl, NTSTATUS (NTAPI *)(ULONG, GUID *))
        (3, &activity) == STATUS_SUCCESS);
    WkProbeDetail("EtwUnregister", "has_handle", provider != 0);
    WkProbeDetail("EtwUnregister", "runs_before_unregister", etwRuns);
    etwStatus = provider ? CALL(EtwUnregister, NTSTATUS (NTAPI *)(ULONGLONG))(provider) : STATUS_INVALID_HANDLE;
    WkProbeDetail("EtwUnregister", "status", (ULONG)etwStatus);
    WkProbeDetail("EtwUnregister", "runs_after_unregister", etwRuns);
    CHECK(EtwUnregister, etwStatus == STATUS_SUCCESS && callbackRuns == 0 && etwRuns == 0);
    WkProbeDetail("PoUnregisterPowerSettingCallback", "has_handle", power != NULL);
    WkProbeDetail("PoUnregisterPowerSettingCallback", "runs_before_unregister", callbackRuns);
    powerStatus = power ? CALL(PoUnregisterPowerSettingCallback, NTSTATUS (NTAPI *)(PVOID))(power) : STATUS_INVALID_HANDLE;
    WkProbeDetail("PoUnregisterPowerSettingCallback", "status", (ULONG)powerStatus);
    WkProbeDetail("PoUnregisterPowerSettingCallback", "runs_after_unregister", callbackRuns);
    CHECK(PoUnregisterPowerSettingCallback, powerStatus == STATUS_SUCCESS && callbackRuns == 0 && etwRuns == 0);

    reason.Version = 0;
    reason.Flags = 1;
    reason.u.Simple.Buffer = reasonText;
    reason.u.Simple.Length = sizeof(reasonText) - sizeof(WCHAR);
    reason.u.Simple.MaximumLength = sizeof(reasonText);
    requestStatus = CALL(PoCreatePowerRequest, NTSTATUS (NTAPI *)(PVOID *, PDEVICE_OBJECT, PVOID))
        (&request, device, &reason);
    CHECK(PoCreatePowerRequest, requestStatus == STATUS_SUCCESS && request);
    CHECK(PoSetPowerRequest, request && CALL(PoSetPowerRequest, NTSTATUS (NTAPI *)(PVOID, ULONG))(request, 1) == STATUS_SUCCESS);
    CHECK(PoClearPowerRequest, request && CALL(PoClearPowerRequest, NTSTATUS (NTAPI *)(PVOID, ULONG))(request, 1) == STATUS_SUCCESS);
    if (request) CALL(PoDeletePowerRequest, POINTER_ACTION)(request);
    CHECK(PoDeletePowerRequest, request != NULL);
    CALL(PoStartDeviceBusy, VOID (NTAPI *)(PULONG))(&idle);
    CHECK(PoStartDeviceBusy, !idle);
    CALL(PoEndDeviceBusy, VOID (NTAPI *)(PULONG))(&idle);
    CHECK(PoEndDeviceBusy, !idle);
    CALL(PoSetDeviceBusyEx, VOID (NTAPI *)(PULONG))(&idle);
    CHECK(PoSetDeviceBusyEx, !idle);
}

typedef VOID (NTAPI *STACK_LIMITS)(ULONG_PTR *, ULONG_PTR *);
typedef ULONG (NTAPI *WITHIN_STACK)(ULONG_PTR, SIZE_T);

typedef struct {
    SIZE_T Size;
    ULONG_PTR Low, High, Frame;
    ULONG Runs;
    KIRQL Irql;
    BOOLEAN Valid;
} STACK_CHECK;

static VOID NTAPI callout(PVOID context)
{
    STACK_CHECK *stack = (STACK_CHECK *)context;
    ULONG marker;
    ULONG_PTR low, high, frame = (ULONG_PTR)&marker;

    CALL(IoGetStackLimits, STACK_LIMITS)(&low, &high);
    stack->Low = low;
    stack->High = high;
    stack->Frame = frame;
    stack->Irql = currentIrql();
    ++stack->Runs;
    stack->Valid = frame >= low && frame < high && frame - low >= stack->Size - 512 &&
        CALL(IoWithinStackLimits, WITHIN_STACK)(frame, sizeof(marker));
}

typedef NTSTATUS (NTAPI *EXPAND_STACK)(WK_600_CALLOUT, PVOID, SIZE_T);

static VOID stackDetails(const char *name, ULONG_PTR low, ULONG_PTR high, ULONG_PTR frame)
{
    WkProbeDetail(name, "low", (ULONG)low);
    WkProbeDetail(name, "high", (ULONG)high);
    WkProbeDetail(name, "frame", (ULONG)frame);
#ifdef _WIN64
    WkProbeDetail(name, "low_upper", (ULONG)(low >> 32));
    WkProbeDetail(name, "high_upper", (ULONG)(high >> 32));
    WkProbeDetail(name, "frame_upper", (ULONG)(frame >> 32));
#endif
}

static VOID expandStackCheck(const char *name, SIZE_T size, KIRQL irql, NTSTATUS expected)
{
    STACK_CHECK stack = { 0 };
    NTSTATUS status;
    KIRQL old;
    BOOLEAN ok;

    stack.Size = size;
    if (irql == DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = CALL(KeExpandKernelStackAndCallout, EXPAND_STACK)(callout, &stack, size);
    if (irql == DISPATCH_LEVEL) KeLowerIrql(old);
    ok = status == expected && (expected == STATUS_SUCCESS ?
        stack.Runs == 1 && stack.Valid && stack.Irql == irql : stack.Runs == 0);
    if (!ok) {
        WkProbeDetail(name, "size", (ULONG)size);
        stackDetails(name, stack.Low, stack.High, stack.Frame);
        WkProbeDetail(name, "status", (ULONG)status);
        WkProbeDetail(name, "runs", stack.Runs);
        WkProbeDetail(name, "irql", stack.Irql);
    }
    WkProbeCheck(name, ok);
}

/* The exception check runs only on 9x, so only x86 builds carry it: an
 * x64 build has no handler in its unwind data, which the WDM 6.00 adopted
 * stub's binder refuses on x64 (design record 0088, section 4.1). */
#ifndef _WIN64
typedef struct {
    STACK_CHECK Stack;
    BOOLEAN Handled;
} STACK_EXCEPTION_CHECK;

static VOID NTAPI exceptionCallout(PVOID context)
{
    STACK_EXCEPTION_CHECK *check = (STACK_EXCEPTION_CHECK *)context;

    callout(&check->Stack);
    if (!check->Stack.Valid) return;
    __try {
        CALL(ExRaiseAccessViolation, ACTION)();
    } __except (GetExceptionCode() == STATUS_ACCESS_VIOLATION ?
                EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        check->Handled = TRUE;
    }
}

static VOID expandStackExceptionCheck(VOID)
{
    STACK_LIMITS limits = CALL(IoGetStackLimits, STACK_LIMITS);
    STACK_EXCEPTION_CHECK check = { 0 };
    ULONG_PTR low, high, afterLow, afterHigh;
    NTSTATUS status;

    check.Stack.Size = 40000;
    limits(&low, &high);
    status = CALL(KeExpandKernelStackAndCallout, EXPAND_STACK)(exceptionCallout, &check, check.Stack.Size);
    limits(&afterLow, &afterHigh);
    CHECK(KeExpandStackException, status == STATUS_SUCCESS && check.Stack.Runs == 1 &&
        check.Stack.Valid && check.Stack.Irql == PASSIVE_LEVEL && check.Handled &&
        (check.Stack.Frame < low || check.Stack.Frame >= high) &&
        afterLow == low && afterHigh == high);
}
#endif

static ULONG offStack;

static VOID stackChecks(VOID)
{
    WITHIN_STACK within = CALL(IoWithinStackLimits, WITHIN_STACK);
    ULONG marker;
    ULONG_PTR low, high, frame = (ULONG_PTR)&marker;
    BOOLEAN pageBound, limitsOk, localOk, globalOk, upperOk, lowerOk = TRUE;

    expandStackCheck("KeExpandKernelStackAndCallout", 2048, PASSIVE_LEVEL, STATUS_SUCCESS);
    if (!nativeNt()) {
        expandStackCheck("KeExpandStack16384Passive", 16384, PASSIVE_LEVEL, STATUS_SUCCESS);
        expandStackCheck("KeExpandStack40000Passive", 40000, PASSIVE_LEVEL, STATUS_SUCCESS);
        expandStackCheck("KeExpandStack16384Dispatch", 16384, DISPATCH_LEVEL, (NTSTATUS)0xc00000f2L);
        expandStackCheck("KeExpandStack40000Dispatch", 40000, DISPATCH_LEVEL, (NTSTATUS)0xc00000f2L);
        expandStackCheck("KeExpandStackOversize", 0xe801, DISPATCH_LEVEL, (NTSTATUS)0xc00000f1L);
#ifndef _WIN64
        expandStackExceptionCheck();
#endif
    } else if (!NATIVE_SERVICE(KeExpandKernelStackAndCallout)) {
        /* The portable wrapper checks the size first, then refuses
         * DISPATCH_LEVEL, returning its own status for each check. */
        expandStackCheck("KeExpandStackDispatch", 2048, DISPATCH_LEVEL, (NTSTATUS)0xc00000f2L);
        expandStackCheck("KeExpandStackOversize", 0x100000, PASSIVE_LEVEL, (NTSTATUS)0xc00000f1L);
    }

    CALL(IoGetStackLimits, STACK_LIMITS)(&low, &high);
    pageBound = high > low && high - low == PAGE_SIZE && !(low & (PAGE_SIZE - 1));
    if (pageBound) {
        ULONG_PTR pageEnd = frame | (PAGE_SIZE - 1);
        ULONG_PTR previousEnd = pageEnd - PAGE_SIZE;

        /* These callees can reach the page below the marker. The last byte
         * of either page tests containment without using the other callee's
         * bounds. Two bytes at either address always cross a page boundary. */
        limitsOk = frame >= low && frame - low < 2 * PAGE_SIZE;
        localOk = within(pageEnd, 1) || within(previousEnd, 1);
        upperOk = !within(pageEnd, 2) && !within(previousEnd, 2);
    } else {
        limitsOk = frame >= low && frame < high && sizeof(marker) <= high - frame;
        localOk = within(frame, sizeof(marker)) != 0;
        upperOk = !within(high, 1);
        lowerOk = low >= 4 && !within(low - 4, 4);
    }
    globalOk = !within((ULONG_PTR)&offStack, sizeof(offStack));
    if (!limitsOk || !localOk || !globalOk || !upperOk || !lowerOk) {
        stackDetails("IoWithinStackLimits", low, high, frame);
        WkProbeDetail("IoWithinStackLimits", "page_bound", pageBound);
        WkProbeDetail("IoWithinStackLimits", "limits_ok", limitsOk);
        WkProbeDetail("IoWithinStackLimits", "local_ok", localOk);
        WkProbeDetail("IoWithinStackLimits", "global_ok", globalOk);
        WkProbeDetail("IoWithinStackLimits", "upper_ok", upperOk);
        if (!pageBound) WkProbeDetail("IoWithinStackLimits", "lower_ok", lowerOk);
    }
    CHECK(IoWithinStackLimits, limitsOk && localOk && globalOk && upperOk && lowerOk);
}

static VOID miscChecks(PDEVICE_OBJECT device, PIRP irp)
{
    typedef NTSTATUS (NTAPI *GET_PROPERTY)(PVOID, PVOID, ULONG, ULONG, ULONG, PVOID, PULONG, PULONG);
    typedef NTSTATUS (NTAPI *SET_PROPERTY)(PVOID, PVOID, ULONG, ULONG, ULONG, ULONG, PVOID);
    typedef ULONGLONG (NTAPI *TIME_QUERY)(VOID);
    typedef PVOID (NTAPI *ALLOCATE)(SIZE_T, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
                                  PHYSICAL_ADDRESS, MEMORY_CACHING_TYPE, ULONG);
    struct { GUID Format; ULONG Pid; } key = { { 1, 2, 3, { 4 } }, 2 };
    UNICODE_STRING link;
    ULONG required = 5, type = 5, data = 0x1234;
    PHYSICAL_ADDRESS zero, highest;
    ULONGLONG start;
    PVOID contiguous;
    TIME_QUERY time = CALL(KeQueryUnbiasedInterruptTime, TIME_QUERY);
    NTSTATUS property;

    link.Buffer = L"";
    link.Length = 0;
    link.MaximumLength = sizeof(WCHAR);
    CHECK(IoGetIoPriorityHint, irp && CALL(IoGetIoPriorityHint, ULONG (NTAPI *)(PIRP))(irp) == 2);
    CHECK(IoSetIoPriorityHint, irp && CALL(IoSetIoPriorityHint, NTSTATUS (NTAPI *)(PIRP, ULONG))
        (irp, 3) == STATUS_SUCCESS && CALL(IoGetIoPriorityHint, ULONG (NTAPI *)(PIRP))(irp) == 3);
    /* Vista's own PoSetSystemWake and PoGetSystemWake read the IRP's current stack location, which
     * this probe's bare IRP has no use for: they are left to the system there (reading 0088). */
    if (!NATIVE_SERVICE(PoSetSystemWake) && !NATIVE_SERVICE(PoGetSystemWake)) {
        if (irp) CALL(PoSetSystemWake, VOID (NTAPI *)(PIRP))(irp);
        CHECK(PoSetSystemWake, irp != NULL);
        CHECK(PoGetSystemWake, irp && CALL(PoGetSystemWake, BOOLEAN (NTAPI *)(PIRP))(irp));
    }
    /* A device created by this probe is not a PDO: the native property DDIs, and Vista (which has the
     * guarded-region exports natively) checking the device handed to IoGetDeviceProperty, refuse it. */
    if (!NATIVE_SERVICE(IoGetDevicePropertyData) && !NATIVE_SERVICE(KeEnterGuardedRegion))
    {
        property = CALL(IoGetDevicePropertyData, GET_PROPERTY)(device, &key, 0, 0, sizeof(data), &data, &required, &type);
        CHECK(IoGetDevicePropertyData, property == STATUS_OBJECT_NAME_NOT_FOUND && !required && !type && data == 0x1234);
    }
    required = type = 5;
    property = CALL(IoGetDeviceInterfacePropertyData, GET_PROPERTY)(&link, &key, 0, 0, sizeof(data), &data, &required, &type);
    CHECK(IoGetDeviceInterfacePropertyData, property == STATUS_OBJECT_NAME_NOT_FOUND && !required && !type && data == 0x1234);
    if (!NATIVE_SERVICE(IoSetDevicePropertyData) && !NATIVE_SERVICE(KeEnterGuardedRegion))
    {
        CHECK(IoSetDevicePropertyData, CALL(IoSetDevicePropertyData, SET_PROPERTY)
            (device, &key, 0, 0, 7, sizeof(data), &data) == STATUS_NOT_SUPPORTED);
    }
    CHECK(IoSetDeviceInterfacePropertyData, CALL(IoSetDeviceInterfacePropertyData, SET_PROPERTY)
        (&link, &key, 0, 0, 7, sizeof(data), &data) == STATUS_NOT_SUPPORTED);
    start = time();
    CHECK(KeQueryUnbiasedInterruptTime, time() >= start);
    zero.QuadPart = 0;
    CHECK(MmIsIoSpaceActive, !CALL(MmIsIoSpaceActive, ULONG (NTAPI *)(PHYSICAL_ADDRESS, SIZE_T))(zero, 0));
    highest.QuadPart = 0xffffffffUL;
    contiguous = CALL(MmAllocateContiguousMemorySpecifyCacheNode, ALLOCATE)(4096, zero, highest, zero, MmCached, 0);
    CHECK(MmAllocateContiguousMemorySpecifyCacheNode, contiguous != NULL);
    if (contiguous) CALL(MmFreeContiguousMemory, POINTER_ACTION)(contiguous);
}

static VOID textChecks(VOID)
{
    static const UCHAR utf[] = { 0xc3, 0xa9, 0xf0, 0x9f, 0x98, 0x80 };
    static const WCHAR wide[] = { 0xe9, 0xd83d, 0xde00 }, cap[] = { 0xc9, 0xd83d, 0xde00 };
    const WCHAR greekUpper = 0x0391, greekLower = 0x03b1;
    const WCHAR underscore = '_', asciiLower = 'a';
    WCHAR (NTAPI *lower)(WCHAR) = CALL(RtlDowncaseUnicodeChar, WCHAR (NTAPI *)(WCHAR));
    LONG (NTAPI *compare)(const WCHAR *, SIZE_T, const WCHAR *, SIZE_T, BOOLEAN) =
        CALL(RtlCompareUnicodeStrings, LONG (NTAPI *)(const WCHAR *, SIZE_T, const WCHAR *, SIZE_T, BOOLEAN));
    ULONG need, i;
    LONG order;
    WCHAR decoded[3], unit;
    UCHAR encoded[6];
    NTSTATUS status;

    status = CALL(RtlUTF8ToUnicodeN, NTSTATUS (NTAPI *)(WCHAR *, ULONG, PULONG, const UCHAR *, ULONG))
        (decoded, sizeof(decoded), &need, utf, sizeof(utf));
    i = 0;
    if (status == STATUS_SUCCESS && need == sizeof(decoded))
        while (i < 3 && decoded[i] == wide[i]) ++i;
    CHECK(RtlUTF8ToUnicodeN, i == 3);
    status = CALL(RtlUnicodeToUTF8N, NTSTATUS (NTAPI *)(UCHAR *, ULONG, PULONG, const WCHAR *, ULONG))
        (encoded, sizeof(encoded), &need, wide, sizeof(wide));
    i = 0;
    if (status == STATUS_SUCCESS && need == sizeof(encoded))
        while (i < 6 && encoded[i] == utf[i]) ++i;
    CHECK(RtlUnicodeToUTF8N, i == 6);
    CHECK(RtlCompareUnicodeStrings, compare(wide, 3, cap, 3, TRUE) == 0);
    CHECK(RtlDowncaseUnicodeChar, lower(0xc9) == 0xe9);

    unit = lower(greekUpper);
    if (unit != greekLower) WkProbeDetail("RtlDowncaseGreek", "got", unit);
    CHECK(RtlDowncaseGreek, unit == greekLower);

    unit = lower(0x0410);
    if (unit != 0x0430) WkProbeDetail("RtlDowncaseCyrillic", "got", unit);
    CHECK(RtlDowncaseCyrillic, unit == 0x0430);

    unit = lower(0x0531);
    if (unit != 0x0561) WkProbeDetail("RtlDowncaseArmenian", "got", unit);
    CHECK(RtlDowncaseArmenian, unit == 0x0561);

    unit = lower(0x10a0);
    if (unit != 0x2d00) WkProbeDetail("RtlDowncaseGeorgian", "got", unit);
    CHECK(RtlDowncaseGeorgian, unit == 0x2d00);

    unit = lower(0x0130);
    if (unit != 0x0130) WkProbeDetail("RtlDowncaseDottedI", "got", unit);
    CHECK(RtlDowncaseDottedI, unit == 0x0130);

    unit = lower(0xff21);
    if (unit != 0xff41) WkProbeDetail("RtlDowncaseFullwidth", "got", unit);
    CHECK(RtlDowncaseFullwidth, unit == 0xff41);

    order = compare(&greekUpper, 1, &greekLower, 1, TRUE);
    if (order != 0) WkProbeDetail("RtlCompareGreekInsensitive", "got", (ULONG)order);
    CHECK(RtlCompareGreekInsensitive, order == 0);

    /* The underscore sorts between uppercase and lowercase ASCII letters. */
    order = compare(&underscore, 1, &asciiLower, 1, TRUE);
    if (order <= 0) WkProbeDetail("RtlCompareOrderInsensitive", "got", (ULONG)order);
    CHECK(RtlCompareOrderInsensitive, order > 0);

    order = compare(&underscore, 1, &asciiLower, 1, FALSE);
    if (order >= 0) WkProbeDetail("RtlCompareOrderSensitive", "got", (ULONG)order);
    CHECK(RtlCompareOrderSensitive, order < 0);
}

typedef PVOID (NTAPI *ALLOCATE_EX)(POOL_TYPE, SIZE_T, ULONG, PVOID);
typedef VOID (NTAPI *FREE_EX)(PVOID, PVOID);

static GENERAL_LOOKASIDE lookaside;
#ifdef _WIN64
/* WDK 7.1 wdm.h requires 16-byte-aligned SLIST_ENTRY storage on x64. */
static SLIST_ENTRY lookasideEntry;
#else
static SINGLE_LIST_ENTRY lookasideEntry;
#endif
static ULONG allocated, freed;

static PVOID NTAPI allocateEntry(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    if (type != NonPagedPool || bytes != sizeof(lookasideEntry) || tag != 0x30303657 || list != &lookaside)
        return NULL;
    ++allocated;
    return &lookasideEntry;
}

static VOID NTAPI freeEntry(PVOID block, PVOID list)
{
    if (block == &lookasideEntry && list == &lookaside) ++freed;
}

static VOID lookasideChecks(VOID)
{
    typedef NTSTATUS (NTAPI *INIT_LIST)(PVOID, ALLOCATE_EX, FREE_EX, POOL_TYPE, ULONG, SIZE_T, ULONG, USHORT);
#ifdef _WIN64
    typedef PSLIST_ENTRY (NTAPI *POP)(PSLIST_HEADER);
    typedef PSLIST_ENTRY (NTAPI *PUSH)(PSLIST_HEADER, PSLIST_ENTRY);
    POP pop = CALL(ExpInterlockedPopEntrySList, POP);
    PUSH push = CALL(ExpInterlockedPushEntrySList, PUSH);
    PSLIST_ENTRY block, cached;
#else
    typedef PSINGLE_LIST_ENTRY (FASTCALL *POP)(PSLIST_HEADER);
    typedef PSINGLE_LIST_ENTRY (FASTCALL *PUSH)(PSLIST_HEADER, PSINGLE_LIST_ENTRY);
    POP pop = CALL(InterlockedPopEntrySList, POP);
    PUSH push = CALL(InterlockedPushEntrySList, PUSH);
    PSINGLE_LIST_ENTRY block, cached;
#endif
    BOOLEAN recycled = FALSE, cleared = FALSE, deleted = FALSE;
    BOOLEAN native = NATIVE_SERVICE(ExInitializeLookasideListEx);
    PUCHAR head = (PUCHAR)&lookaside;
    ULONG at;
    NTSTATUS status;
    /* The 9x loader leaves the data tail past the file-backed .data unzeroed: seed every probe static. */
    for (at = 0; at < sizeof(lookaside); ++at) head[at] = 0;
    lookasideEntry.Next = NULL;
    allocated = freed = 0;
    status = CALL(ExInitializeLookasideListEx, INIT_LIST)(&lookaside, allocateEntry, freeEntry,
        NonPagedPool, 0, sizeof(lookasideEntry), 0x30303657, 0);
    if (native && NT_SUCCESS(status)) CALL(ExDeleteLookasideListEx, POINTER_ACTION)(&lookaside);
    if (!native && NT_SUCCESS(status)) {
        /* The Win7 inline allocation paths pop the list first, then call
         * the extended allocation callback with the list as argument four. */
        block = pop(&lookaside.ListHead);
        if (!block) block = ((ALLOCATE_EX)lookaside.Allocate)(lookaside.Type, lookaside.Size, lookaside.Tag, &lookaside);
        if (block) push(&lookaside.ListHead, block);
        cached = pop(&lookaside.ListHead);
        recycled = block == &lookasideEntry && cached == block && allocated == 1;
        if (cached) push(&lookaside.ListHead, cached);
        CALL(ExFlushLookasideListEx, POINTER_ACTION)(&lookaside);
#ifdef _WIN64
        /* The AMD64 SLIST_HEADER has no top-level Depth member. */
        cleared = freed == 1 && CALL(ExQueryDepthSList, USHORT (NTAPI *)(PSLIST_HEADER))(&lookaside.ListHead) == 0;
#else
        cleared = freed == 1 && lookaside.ListHead.Depth == 0;
#endif
        block = ((ALLOCATE_EX)lookaside.Allocate)(lookaside.Type, lookaside.Size, lookaside.Tag, &lookaside);
        if (block) push(&lookaside.ListHead, block);
        CALL(ExDeleteLookasideListEx, POINTER_ACTION)(&lookaside);
#ifdef _WIN64
        deleted = freed == 2 && CALL(ExQueryDepthSList, USHORT (NTAPI *)(PSLIST_HEADER))(&lookaside.ListHead) == 0;
#else
        deleted = freed == 2 && lookaside.ListHead.Depth == 0;
#endif
    }
    if (nativeNt()) {
        /* Depth is reserved and must be zero: Vista answers a nonzero one with STATUS_INVALID_PARAMETER_8. */
        static GENERAL_LOOKASIDE other;
        NTSTATUS bad = CALL(ExInitializeLookasideListEx, INIT_LIST)(&other, allocateEntry, freeEntry,
            NonPagedPool, 0, sizeof(lookasideEntry), 0x30303657, 1);
        if (NT_SUCCESS(bad)) CALL(ExDeleteLookasideListEx, POINTER_ACTION)(&other);
        CHECK(ExInitializeLookasideListEx_depth, bad == (NTSTATUS)0xC00000F6UL);
    }
    if (nativeNt()) {
        WkProbeLevel("lookaside_native", native);
        WkProbeLevel("lookaside_status", (ULONG)status);
    }
    CHECK(ExInitializeLookasideListEx, status == STATUS_SUCCESS && (native || recycled));
    if (!native) {
        CHECK(ExFlushLookasideListEx, cleared);
        CHECK(ExDeleteLookasideListEx, deleted);
    }

}

static VOID resourceChecks(VOID)
{
    typedef ULONG (NTAPI *HELD_SHARED)(PERESOURCE);
    typedef PVOID (NTAPI *ACQUIRE)(PERESOURCE);
    WK_PROBE_HELD_EXCLUSIVE exclusive = CALL(ExIsResourceAcquiredExclusiveLite, WK_PROBE_HELD_EXCLUSIVE);
    HELD_SHARED shared = CALL(ExIsResourceAcquiredSharedLite, HELD_SHARED);
    WK_PROBE_RELEASE release = CALL(ExReleaseResourceLite, WK_PROBE_RELEASE);
    ACTION leave = CALL(KeLeaveCriticalRegion, ACTION);
    ERESOURCE resource;
    ULONG_PTR owner = (ULONG_PTR)&resource | 3;
    /* KeInitializeApc is a native export visible through the supplement's
     * lookup on all three NTKERN systems. WINWDM does not supply it, even
     * when the version APIs report the same WDM level. */
    BOOLEAN nt = nativeNt();
    BOOLEAN legacy = hasNativeExecutive() && !nt;
    /* The shared probe must still load on 2000 and XP x86, which lack
     * the release export. The 9x paths supply it with the acquires. */
    static const WCHAR releaseName[] = L"ExReleaseResourceAndLeaveCriticalRegion";
    WK_PROBE_RELEASE releaseRegion = nt ? NULL :
        (WK_PROBE_RELEASE)nativeAddress(releaseName, sizeof(releaseName));
    /* Looked up, not imported: the 98 family refuses this composite for its
     * base name's reason (record 0109), and an import would stop the probe
     * from loading there. Windows 95 supplies it. */
    static WCHAR waitName[] = L"ExEnterCriticalRegionAndAcquireSharedWaitForExclusive";
    UNICODE_STRING waitQuery = { sizeof(waitName) - sizeof(WCHAR), sizeof(waitName), waitName };
    ACQUIRE acquireWaiting = (ACQUIRE)CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&waitQuery);
    BOOLEAN held = FALSE, ownerOk = FALSE, acquired = FALSE, waited = FALSE;
    BOOLEAN releasedExclusive = FALSE, releasedShared = FALSE;
    if (CALL(ExInitializeResourceLite, NTSTATUS (NTAPI *)(PERESOURCE))(&resource) == STATUS_SUCCESS) {
        CALL(ExEnterCriticalRegionAndAcquireResourceExclusive, ACQUIRE)(&resource);
        held = exclusive(&resource);
        if (held)
            ownerOk = WkProbeResourceOwner(&resource, owner,
                CALL(ExSetResourceOwnerPointerEx, WK_PROBE_SET_OWNER), exclusive, release,
                CALL(ExReleaseResourceForThreadLite, WK_PROBE_RELEASE_FOR), legacy);
        leave();
        CALL(ExEnterCriticalRegionAndAcquireResourceShared, ACQUIRE)(&resource);
        acquired = shared(&resource) == 1;
        if (releaseRegion && acquired) {
            releaseRegion(&resource);
            releasedShared = shared(&resource) == 0;
        } else {
            if (shared(&resource)) release(&resource);
            leave();
        }
        if (releaseRegion) {
            CALL(ExEnterCriticalRegionAndAcquireResourceExclusive, ACQUIRE)(&resource);
            if (exclusive(&resource)) {
                releaseRegion(&resource);
                releasedExclusive = shared(&resource) == 0;
            } else {
                if (shared(&resource)) release(&resource);
                leave();
            }
        }
        if (acquireWaiting) {
            acquireWaiting(&resource);
            waited = shared(&resource) == 1;
            if (shared(&resource)) release(&resource);
            leave();
        }
        CALL(ExDeleteResourceLite, NTSTATUS (NTAPI *)(PERESOURCE))(&resource);
    }
    CHECK(ExEnterCriticalRegionAndAcquireResourceExclusive, held);
    CHECK(ExSetResourceOwnerPointerEx, ownerOk);
    CHECK(ExEnterCriticalRegionAndAcquireResourceShared, acquired);
    if (!nt)
        CHECK(ExReleaseResourceAndLeaveCriticalRegion, releasedExclusive && releasedShared);
    /* Refused on 98 FE, SE and Me, where the lookup answers NULL. */
    WkProbeDetail("ExEnterCriticalRegionAndAcquireSharedWaitForExclusive", "refused", acquireWaiting == NULL);
    CHECK(ExEnterCriticalRegionAndAcquireSharedWaitForExclusive, legacy ? acquireWaiting == NULL : (waited || (nativeNt() && !acquireWaiting)));
}

VOID WkProbeServices(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT device = NULL;
    PIRP irp = CALL(IoAllocateIrp, PIRP (NTAPI *)(CCHAR, BOOLEAN))(1, FALSE);
    CALL(IoCreateDevice, CREATE_DEVICE)(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (nativeNt()) {
        readKernelImage();
        WkProbeLevel("kernel_image", kernelSize != 0);
    }
    mutexChecks();
    processorChecks(device);
    workChecks(device);
    csqChecks(irp);
    interruptChecks();
#ifndef _WIN64
    if (!nativeNt())
        connectedInterruptChecks();
#endif
    stackChecks();
    registrationChecks(device);
    miscChecks(device, irp);
    textChecks();
    lookasideChecks();
    resourceChecks();
    if (irp) CALL(IoFreeIrp, VOID (NTAPI *)(PIRP))(irp);
    if (device) CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
}
