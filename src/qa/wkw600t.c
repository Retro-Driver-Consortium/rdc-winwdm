/* WDM 6.00 import and call probe for the NT host (design record 0086).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../include/wdm_csq.h"
#include "../host/h600pure.h"

/* The build puts the named exports in a probe import library, as it does
 * for WKW110. The casts below use the WDK 7.1 x86 ABI, including the
 * fastcall guarded mutex functions. */
#include "wkw600t_imports.h"

#define CALL(name, signature) ((signature)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))
#define CHECK(name, ok) check(#name, (ok) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL)
#define CHECK_STATUS(name, status) check(#name, status)
#define INIT_EVENT CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))
#define WAIT CALL(KeWaitForSingleObject, NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))

static ULONG checks, failed;
static BOOLEAN haveDevice, bookkeepingFailed;
static VOID check(PCSTR name, NTSTATUS status)
{
    if (++checks == 0) bookkeepingFailed = TRUE;
    if (status == STATUS_SUCCESS) PRINT("WKW600T: PASS %s\n", name);
    else {
        if (++failed == 0) bookkeepingFailed = TRUE;
        PRINT("WKW600T: FAIL %s %08x\n", name, status);
    }
}

static VOID summary(void)
{
    PRINT("WKW600T: %u checks, %u failed\n", checks, failed);
}

typedef VOID (FASTCALL *MUTEX_OP)(PFAST_MUTEX);
typedef BOOLEAN (FASTCALL *MUTEX_TRY)(PFAST_MUTEX);
typedef VOID (NTAPI *VOID_CALL)(VOID);
typedef BOOLEAN (NTAPI *BOOLEAN_CALL)(VOID);
typedef KIRQL (NTAPI *IRQL_CALL)(VOID);

/* Optional exports are looked up so their absence does not prevent the
 * rest of the probe from loading on a legacy kernel. */
static PVOID findRoutine(PWCHAR name, USHORT bytes)
{
    UNICODE_STRING string;
    string.Buffer = name;
    string.Length = bytes - sizeof(WCHAR);
    string.MaximumLength = bytes;
    return CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&string);
}
#define FIND(name) findRoutine(L##name, sizeof(L##name))

static VOID testMutex(void)
{
    FAST_MUTEX mutex;
    BOOLEAN tried;
    MUTEX_OP init = (MUTEX_OP)FIND("KeInitializeGuardedMutex");
    MUTEX_OP acquire = (MUTEX_OP)FIND("KeAcquireGuardedMutex");
    MUTEX_OP release = (MUTEX_OP)FIND("KeReleaseGuardedMutex");
    MUTEX_TRY tryAcquire = (MUTEX_TRY)FIND("KeTryToAcquireGuardedMutex");
    MUTEX_OP acquireUnsafe = (MUTEX_OP)FIND("KeAcquireGuardedMutexUnsafe");
    MUTEX_OP releaseUnsafe = (MUTEX_OP)FIND("KeReleaseGuardedMutexUnsafe");
    VOID_CALL enter = (VOID_CALL)FIND("KeEnterGuardedRegion");
    VOID_CALL leave = (VOID_CALL)FIND("KeLeaveGuardedRegion");
    BOOLEAN_CALL disabled = (BOOLEAN_CALL)FIND("KeAreAllApcsDisabled");
    IRQL_CALL currentIrql = (IRQL_CALL)FIND("KeGetCurrentIrql");
    KIRQL old;

    CHECK(GuardedMutexExports, init && acquire && release && tryAcquire);
    if (!init || !acquire || !release || !tryAcquire) return;

    init(&mutex);
    CHECK(KeInitializeGuardedMutex, mutex.Count == 1);
    if (!enter) {
        /* NT 3.1 to 4.0: no guarded region, so the unsafe pair is for a caller
         * at APC_LEVEL (record 0218). WK6MORE.SYS calls it. */
        CHECK(GuardedRegionExports, acquireUnsafe && releaseUnsafe && disabled && !leave);
        CHECK(KeGetCurrentIrql, currentIrql != NULL);
        if (!currentIrql) return;
        old = currentIrql();
        acquire(&mutex);
        CHECK(KeAcquireGuardedMutex, mutex.Count == 0 && currentIrql() == APC_LEVEL);
        release(&mutex);
        CHECK(KeReleaseGuardedMutex, mutex.Count == 1 && currentIrql() == old);
        tried = tryAcquire(&mutex);
        CHECK(KeTryToAcquireGuardedMutex, tried && currentIrql() == APC_LEVEL);
        if (tried) {
            release(&mutex);
            CHECK(GuardedMutexRestoresIrql, currentIrql() == old);
        }
        return;
    }

    CHECK(GuardedRegionExports, acquireUnsafe && releaseUnsafe && disabled && leave);
    if (!acquireUnsafe || !releaseUnsafe || !disabled || !leave) return;
    acquire(&mutex);
    CHECK(KeAcquireGuardedMutex, disabled());
    release(&mutex);
    CHECK(KeReleaseGuardedMutex, !disabled());
    tried = tryAcquire(&mutex);
    CHECK(KeTryToAcquireGuardedMutex, tried && disabled());
    if (tried) release(&mutex);
    enter();
    enter();
    CHECK(KeEnterGuardedRegion, disabled());
    acquireUnsafe(&mutex);
    CHECK(KeAcquireGuardedMutexUnsafe, disabled());
    releaseUnsafe(&mutex);
    CHECK(KeReleaseGuardedMutexUnsafe, disabled());
    leave();
    CHECK(KeLeaveGuardedRegion, disabled());
    leave();
    CHECK(KeAreAllApcsDisabled, !disabled());
}

typedef struct { USHORT Group; UCHAR Number, Reserved; } PROCESSOR_NUMBER_7;
typedef struct { KAFFINITY Mask; USHORT Group, Reserved[3]; } GROUP_AFFINITY_7;
static KDPC flushProbe;
static volatile BOOLEAN dpcRan;

static VOID NTAPI probeDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)a; (void)b;
    *(volatile BOOLEAN *)context = TRUE;
}

static VOID testProcessors(void)
{
    typedef ULONG (NTAPI *COUNT_EX)(USHORT);
    typedef ULONG (NTAPI *COUNT)(VOID);
    typedef ULONG (NTAPI *CURRENT)(PROCESSOR_NUMBER_7 *);
    typedef VOID (NTAPI *INIT_DPC)(PRKDPC, PKDEFERRED_ROUTINE, PVOID);
    KAFFINITY mask = 0, previousMask, bit;
    GROUP_AFFINITY_7 requested, previous;
    PROCESSOR_NUMBER_7 number, indexed;
    ULONG count, cpu;
    NTSTATUS status;
    VOID_CALL flush = (VOID_CALL)FIND("KeFlushQueuedDpcs");
    count = CALL(KeQueryActiveProcessorCount, ULONG (NTAPI *)(PKAFFINITY))(&mask);
    CHECK(KeQueryActiveProcessorCount, count != 0 && count == Wh600ProcessorCount(mask));
    CHECK(KeQueryActiveProcessorCountEx, CALL(KeQueryActiveProcessorCountEx, COUNT_EX)(0xffff) == count &&
        CALL(KeQueryActiveProcessorCountEx, COUNT_EX)(1) == 0);
    CHECK(KeQueryMaximumProcessorCount, CALL(KeQueryMaximumProcessorCount, COUNT)() == count);
    CHECK(KeQueryMaximumProcessorCountEx, CALL(KeQueryMaximumProcessorCountEx, COUNT_EX)(0) == count);
    CHECK(KeQueryActiveGroupCount, CALL(KeQueryActiveGroupCount, USHORT (NTAPI *)(VOID))() == 1);
    CHECK(KeQueryMaximumGroupCount, CALL(KeQueryMaximumGroupCount, USHORT (NTAPI *)(VOID))() == 1);
    CHECK(KeQueryGroupAffinity, CALL(KeQueryGroupAffinity, KAFFINITY (NTAPI *)(USHORT))(0) == mask &&
        !CALL(KeQueryGroupAffinity, KAFFINITY (NTAPI *)(USHORT))(1));
    cpu = CALL(KeGetCurrentProcessorNumberEx, CURRENT)(&number);
    bit = Wh600ProcessorBit(cpu);
    CHECK(KeGetCurrentProcessorNumberEx, (mask & bit) && !number.Group && !number.Reserved && number.Number == cpu);
    status = CALL(KeGetProcessorNumberFromIndex, NTSTATUS (NTAPI *)(ULONG, PROCESSOR_NUMBER_7 *))(cpu, &indexed);
    check("KeGetProcessorNumberFromIndex", status == STATUS_SUCCESS && indexed.Number != cpu ?
        STATUS_UNSUCCESSFUL : status);
    CHECK(KeGetProcessorIndexFromNumber, CALL(KeGetProcessorIndexFromNumber,
        ULONG (NTAPI *)(PROCESSOR_NUMBER_7 *))(&number) == cpu);

    if (mask & bit) {
        RtlZeroMemory(&requested, sizeof(requested));
        requested.Mask = bit;
        CALL(KeSetSystemGroupAffinityThread, VOID (NTAPI *)(GROUP_AFFINITY_7 *, GROUP_AFFINITY_7 *))
            (&requested, &previous);
        CHECK(KeSetSystemGroupAffinityThread, CALL(KeGetCurrentProcessorNumberEx, CURRENT)(NULL) == cpu);
        CALL(KeRevertToUserGroupAffinityThread, VOID (NTAPI *)(GROUP_AFFINITY_7 *))(&previous);
        CHECK(KeRevertToUserGroupAffinityThread, previous.Group == 0);
        previousMask = CALL(KeSetSystemAffinityThreadEx, KAFFINITY (NTAPI *)(KAFFINITY))(bit);
        CHECK(KeSetSystemAffinityThreadEx, CALL(KeGetCurrentProcessorNumberEx, CURRENT)(NULL) == cpu);
        CALL(KeRevertToUserAffinityThreadEx, VOID (NTAPI *)(KAFFINITY))(previousMask);
        CHECK(KeRevertToUserAffinityThreadEx, Wh600ProcessorBit(CALL(KeGetCurrentProcessorNumberEx, CURRENT)(NULL)) & mask);
    } else {
        CHECK(KeSetSystemGroupAffinityThread, FALSE);
        CHECK(KeRevertToUserGroupAffinityThread, FALSE);
        CHECK(KeSetSystemAffinityThreadEx, FALSE);
        CHECK(KeRevertToUserAffinityThreadEx, FALSE);
    }
    CALL(KeInitializeDpc, INIT_DPC)(&flushProbe, probeDpc, (PVOID)&dpcRan);
    status = CALL(KeSetTargetProcessorDpcEx, NTSTATUS (NTAPI *)(PKDPC, PROCESSOR_NUMBER_7 *))(&flushProbe, &number);
    if (!flush) {
        CHECK(KeFlushQueuedDpcs, count > 1 && status == STATUS_NOT_IMPLEMENTED);
        return;
    }
    CHECK_STATUS(KeSetTargetProcessorDpcEx, status);
    if (CALL(KeInsertQueueDpc, BOOLEAN (NTAPI *)(PRKDPC, PVOID, PVOID))(&flushProbe, NULL, NULL)) {
        flush();
        CHECK(KeFlushQueuedDpcs, dpcRan);
    } else CHECK(KeFlushQueuedDpcs, FALSE);
}

typedef VOID (NTAPI *WORK_CALLBACK)(PVOID, PVOID, PVOID);
typedef VOID (NTAPI *WORK_QUEUE)(PVOID, WORK_CALLBACK, WORK_QUEUE_TYPE, PVOID);
typedef BOOLEAN (NTAPI *TRY_QUEUE)(PVOID, WORK_CALLBACK, WORK_QUEUE_TYPE, PVOID);
typedef struct {
    KEVENT Done;
    PVOID Object;
    PVOID Item;
    BOOLEAN Ran;
} WORK_CHECK;
static WORK_CHECK work[2];

typedef PVOID (NTAPI *ALLOCATE)(POOL_TYPE, SIZE_T, ULONG);
typedef VOID (NTAPI *FREE)(PVOID);
#define ALLOC(size) CALL(ExAllocatePoolWithTag, ALLOCATE)(NonPagedPool, size, 0x54303657UL)
#define RELEASE(buffer) CALL(ExFreePool, FREE)(buffer)

static VOID NTAPI workRoutine(PVOID object, PVOID context, PVOID item)
{
    WORK_CHECK *w = context;
    w->Ran = (BOOLEAN)(item == w->Item && object == w->Object);
    CALL(IoUninitializeWorkItem, VOID (NTAPI *)(PVOID))(w->Item);
    RELEASE(w->Item);
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&w->Done, 0, FALSE);
}

static VOID testWork(PDRIVER_OBJECT driver)
{
    ULONG i, size = CALL(IoSizeofWorkItem, ULONG (NTAPI *)(VOID))();
    BOOLEAN initialized = TRUE, refused = FALSE, ran[2] = { FALSE, FALSE };
    CHECK(IoSizeofWorkItem, size != 0);
    for (i = 0; i < 2; ++i) {
        WORK_CHECK *w = &work[i];
        LARGE_INTEGER timeout;
        if (!size || !(w->Item = ALLOC(size))) { initialized = FALSE; continue; }
        w->Object = driver;
        INIT_EVENT(&w->Done, NotificationEvent, FALSE);
        CALL(IoInitializeWorkItem, VOID (NTAPI *)(PVOID, PVOID))(driver, w->Item);
        if (i == 0) CALL(IoQueueWorkItemEx, WORK_QUEUE)(w->Item, workRoutine, DelayedWorkQueue, w);
        else if (!CALL(IoTryQueueWorkItem, TRY_QUEUE)(w->Item, workRoutine, DelayedWorkQueue, w)) {
            refused = TRUE;
            /* A refusal must leave the item available for ordinary queueing. */
            CALL(IoQueueWorkItemEx, WORK_QUEUE)(w->Item, workRoutine, DelayedWorkQueue, w);
        }
        timeout.QuadPart = -50000000;
        ran[i] = (BOOLEAN)(WAIT(&w->Done, Executive, KernelMode, FALSE, &timeout) == STATUS_SUCCESS && w->Ran);
    }
    CHECK(IoInitializeWorkItem, initialized && ran[0] && ran[1]);
    CHECK(IoQueueWorkItemEx, ran[0]);
    CHECK(IoTryQueueWorkItem, refused && ran[1]);
    CHECK(IoUninitializeWorkItem, ran[0] && ran[1]);
}

static VOID testVersion(void)
{
    typedef BOOLEAN (NTAPI *DDI)(ULONG);
    typedef BOOLEAN (NTAPI *WDM)(UCHAR, UCHAR);
    typedef NTSTATUS (NTAPI *VERIFY)(WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
    typedef WK_XP_CONDITIONS (NTAPI *SET_CONDITION)(WK_XP_CONDITIONS, ULONG, UCHAR);
    SET_CONDITION condition = CALL(VerSetConditionMask, SET_CONDITION);
    WK_XP_VERSION_EX version;
    WK_XP_CONDITIONS mask = 0;
    ULONG types = (1U << WH600_MAJOR) | (1U << WH600_MINOR) | (1U << WH600_SP_MAJOR) |
        (1U << WH600_SUITE) | (1U << WH600_PRODUCT);
    NTSTATUS status;
    mask = condition(mask, VER_MAJORVERSION, VER_EQUAL);
    mask = condition(mask, VER_MINORVERSION, VER_EQUAL);
    mask = condition(mask, VER_SERVICEPACKMAJOR, VER_EQUAL);
    mask = condition(mask, VER_SUITENAME, VER_AND);
    mask = condition(mask, VER_PRODUCT_TYPE, VER_EQUAL);
    version.Basic.Size = sizeof(version);
    status = CALL(RtlGetVersion, NTSTATUS (NTAPI *)(WK_XP_VERSION *))(&version.Basic);
    CHECK_STATUS(RtlGetVersion, status);
    if (status == STATUS_SUCCESS) {
        status = CALL(RtlVerifyVersionInfo, VERIFY)(&version, types, mask);
        if (status == STATUS_SUCCESS) {
            ++version.Basic.Major;
            if (CALL(RtlVerifyVersionInfo, VERIFY)(&version, types, mask) != STATUS_REVISION_MISMATCH)
                status = STATUS_UNSUCCESSFUL;
            --version.Basic.Major;
            version.Basic.Size = 0;
            if (CALL(RtlVerifyVersionInfo, VERIFY)(&version, types, mask) != STATUS_SUCCESS)
                status = STATUS_UNSUCCESSFUL;
            if (version.Basic.Minor) {
                /* NT 3.x's minor version sorts before 9 as decimal text. */
                version.Basic.Minor = 9;
                if (CALL(RtlVerifyVersionInfo, VERIFY)(&version, VER_MINORVERSION,
                        condition(0, VER_MINORVERSION, VER_LESS)) != STATUS_SUCCESS)
                    status = STATUS_UNSUCCESSFUL;
            }
        }
    }
    CHECK_STATUS(RtlVerifyVersionInfo, status);
    CHECK(RtlIsNtDdiVersionAvailable,
        CALL(RtlIsNtDdiVersionAvailable, DDI)(0x06010000) && !CALL(RtlIsNtDdiVersionAvailable, DDI)(0x06020000));
    CHECK(RtlIsServicePackVersionInstalled, CALL(RtlIsServicePackVersionInstalled, DDI)(0x06010000) &&
        !CALL(RtlIsServicePackVersionInstalled, DDI)(0x06010100));
    CHECK(IoIsWdmVersionAvailable, CALL(IoIsWdmVersionAvailable, WDM)(6, 0) &&
        !CALL(IoIsWdmVersionAvailable, WDM)(6, 1) && !CALL(IoIsWdmVersionAvailable, WDM)(6, 2));
}

static const GUID probeGuid = { 0x46e3392b, 0x5334, 0x4f38, { 0x80,0x21,0xf3,0x66,0x42,0x2a,0x8c,0x01 } };
static const GUID acGuid = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6,0xbd,0xff,0x34,0xff,0x51,0x65,0x48 } };

typedef struct { LIST_ENTRY Entry; PVOID Routine; PUCHAR Component; ULONG Checksum, Reason; UCHAR State; } BUGCHECK_RECORD_7;
typedef struct { USHORT Id; UCHAR Version, Channel, Level, Opcode; USHORT Task; ULONGLONG Keyword; } ETW_EVENT;
typedef struct { ULONGLONG Pointer; ULONG Size, Reserved; } ETW_DATA;
typedef NTSTATUS (NTAPI *POWER_CB)(const GUID *, PVOID, ULONG, PVOID);

static VOID NTAPI bugCheck(ULONG reason, BUGCHECK_RECORD_7 *record, PVOID data, ULONG bytes)
{
    (void)reason; (void)record; (void)data; (void)bytes;
}
typedef VOID (NTAPI *BUGCHECK_CB)(ULONG, BUGCHECK_RECORD_7 *, PVOID, ULONG);

typedef struct { ULONG Calls; BOOLEAN Ac; } POWER_CHECK;

static NTSTATUS NTAPI powerChanged(const GUID *setting, PVOID data, ULONG size, PVOID context)
{
    POWER_CHECK *check = context;
    ++check->Calls;
    check->Ac = (BOOLEAN)(RtlCompareMemory(setting, &acGuid, sizeof(GUID)) == sizeof(GUID) &&
        data && size == sizeof(ULONG) && !*(PULONG)data);
    return STATUS_SUCCESS;
}
typedef VOID (NTAPI *ETW_CB)(const GUID *, ULONG, UCHAR, ULONGLONG, ULONGLONG, PVOID, PVOID);
static VOID NTAPI etwEnable(const GUID *source, ULONG code, UCHAR level, ULONGLONG any,
                            ULONGLONG all, PVOID filter, PVOID context)
{
    (void)source; (void)code; (void)level; (void)any; (void)all; (void)filter;
    ++*(PULONG)context;
}

static VOID testRegistration(void)
{
    static BUGCHECK_RECORD_7 record;
    static UCHAR component[] = "WKW600T";
    typedef NTSTATUS (NTAPI *POWER_REGISTER)(PDEVICE_OBJECT, const GUID *, POWER_CB, PVOID, PVOID *);
    typedef NTSTATUS (NTAPI *POWER_UNREGISTER)(PVOID);
    typedef NTSTATUS (NTAPI *ACTIVITY)(ULONG, GUID *);
    ETW_EVENT event = { 1, 0, 0, 4, 0, 0, 0 };
    ETW_DATA payload;
    ULONG value = 42, enables = 0;
    POWER_CHECK ac = { 0, FALSE }, unknown = { 0, FALSE };
    ULONGLONG handle = 0;
    PVOID power = NULL;
    GUID id, saved = { 0 }, created = { 0 };
    BOOLEAN registered, removed, good;
    NTSTATUS status;
    registered = CALL(KeRegisterBugCheckReasonCallback, BOOLEAN (NTAPI *)(BUGCHECK_RECORD_7 *, BUGCHECK_CB, ULONG, PUCHAR))
        (&record, bugCheck, 2, component);       /* KbCallbackSecondaryDumpData */
    CHECK(KeRegisterBugCheckReasonCallback, registered && record.State == 1 &&
        record.Routine == (PVOID)bugCheck && record.Component == component && record.Reason == 2);
    removed = registered &&
        CALL(KeDeregisterBugCheckReasonCallback, BOOLEAN (NTAPI *)(BUGCHECK_RECORD_7 *))(&record);
    CHECK(KeDeregisterBugCheckReasonCallback, removed && !record.State);
    status = CALL(PoRegisterPowerSettingCallback, POWER_REGISTER)(NULL, &acGuid, powerChanged, &ac, &power);
    check("PoRegisterPowerSettingCallback", status == STATUS_SUCCESS && (!power || ac.Calls != 1 || !ac.Ac) ? STATUS_UNSUCCESSFUL : status);
    CHECK_STATUS(PoUnregisterPowerSettingCallback, power ? CALL(PoUnregisterPowerSettingCallback, POWER_UNREGISTER)(power)
        : STATUS_INVALID_HANDLE);
    power = NULL;
    status = CALL(PoRegisterPowerSettingCallback, POWER_REGISTER)(NULL, &probeGuid, powerChanged, &unknown, &power);
    CHECK(PoRegisterPowerSettingCallbackUnknown, status == STATUS_SUCCESS && power && !unknown.Calls);
    if (power) CALL(PoUnregisterPowerSettingCallback, POWER_UNREGISTER)(power);

    good = CALL(EtwActivityIdControl, ACTIVITY)(1, &saved) == STATUS_SUCCESS;
    id = probeGuid;
    good = CALL(EtwActivityIdControl, ACTIVITY)(2, &id) == STATUS_SUCCESS && good;
    good = CALL(EtwActivityIdControl, ACTIVITY)(1, &id) == STATUS_SUCCESS && good &&
        RtlCompareMemory(&id, &probeGuid, sizeof(id)) == sizeof(id);
    good = CALL(EtwActivityIdControl, ACTIVITY)(3, &created) == STATUS_SUCCESS && good;
    good = CALL(EtwActivityIdControl, ACTIVITY)(1, &id) == STATUS_SUCCESS && good &&
        RtlCompareMemory(&id, &probeGuid, sizeof(id)) == sizeof(id) &&
        RtlCompareMemory(&created, &id, sizeof(id)) != sizeof(id);
    good = CALL(EtwActivityIdControl, ACTIVITY)(2, &saved) == STATUS_SUCCESS && good;
    CHECK(EtwActivityIdControl, good);
    status = CALL(EtwRegister, NTSTATUS (NTAPI *)(const GUID *, ETW_CB, PVOID, PULONGLONG))
        (&probeGuid, etwEnable, &enables, &handle);
    check("EtwRegister", status == STATUS_SUCCESS && (!handle || enables) ? STATUS_UNSUCCESSFUL : status);
    payload.Pointer = (ULONG_PTR)&value;
    payload.Size = sizeof(value);
    payload.Reserved = 0;
    CHECK(EtwEventEnabled, handle && !CALL(EtwEventEnabled, BOOLEAN (NTAPI *)(ULONGLONG, const ETW_EVENT *))(handle, &event));
    CHECK(EtwProviderEnabled, handle && !CALL(EtwProviderEnabled, BOOLEAN (NTAPI *)(ULONGLONG, UCHAR, ULONGLONG))(handle, 4, 0));
    CHECK_STATUS(EtwWrite, CALL(EtwWrite, NTSTATUS (NTAPI *)(ULONGLONG, const ETW_EVENT *, const GUID *, ULONG, const ETW_DATA *))
        (handle, &event, &id, 1, &payload));
    CHECK_STATUS(EtwWriteTransfer, CALL(EtwWriteTransfer, NTSTATUS (NTAPI *)(ULONGLONG, const ETW_EVENT *,
        const GUID *, const GUID *, ULONG, const ETW_DATA *))(handle, &event, &created, &id, 1, &payload));
    CHECK_STATUS(EtwUnregister, CALL(EtwUnregister, NTSTATUS (NTAPI *)(ULONGLONG))(handle));
}
typedef PVOID (NTAPI *MAP_RESERVE)(SIZE_T, ULONG);
typedef VOID (NTAPI *MAP_FREE)(PVOID, ULONG);
typedef PVOID (NTAPI *MAP_PAGES)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE);
typedef VOID (NTAPI *UNMAP_PAGES)(PVOID, ULONG, PMDL);

static VOID testReservedMapping(void)
{
    const ULONG tag = 0x54303657UL;
    PVOID reserve = CALL(MmAllocateMappingAddress, MAP_RESERVE)(2 * PAGE_SIZE, tag);
    PULONG buffer = ALLOC(sizeof(*buffer)), mapped = NULL;
    PMDL mdl = NULL;
    BOOLEAN unmapped = FALSE;
    CHECK(MmAllocateMappingAddress, reserve != NULL);
    if (reserve && buffer)
        mdl = CALL(IoAllocateMdl, PMDL (NTAPI *)(PVOID, ULONG, BOOLEAN, BOOLEAN, PIRP))
            (buffer, sizeof(*buffer), FALSE, FALSE, NULL);
    if (mdl) {
        *buffer = 0x600;
        CALL(MmBuildMdlForNonPagedPool, VOID (NTAPI *)(PMDL))(mdl);
        mapped = CALL(MmMapLockedPagesWithReservedMapping, MAP_PAGES)(reserve, tag, mdl, MmCached);
        CHECK(MmMapLockedPagesWithReservedMapping, mapped && *mapped == *buffer);
        if (mapped) {
            CALL(MmUnmapReservedMapping, UNMAP_PAGES)(mapped, tag, mdl);
            mapped = CALL(MmMapLockedPagesWithReservedMapping, MAP_PAGES)(reserve, tag, mdl, MmCached);
            unmapped = (BOOLEAN)(mapped != NULL);
            if (mapped) CALL(MmUnmapReservedMapping, UNMAP_PAGES)(mapped, tag, mdl);
        }
        CALL(IoFreeMdl, VOID (NTAPI *)(PMDL))(mdl);
    } else CHECK(MmMapLockedPagesWithReservedMapping, FALSE);
    CHECK(MmUnmapReservedMapping, unmapped);
    if (reserve) CALL(MmFreeMappingAddress, MAP_FREE)(reserve, tag);
    CHECK(MmFreeMappingAddress, reserve != NULL);
    if (buffer) RELEASE(buffer);
}

static NTSTATUS NTAPI csqInsert(PIO_CSQ queue, PIRP request, PVOID context)
{
    (void)queue; (void)request; (void)context;
    return STATUS_UNSUCCESSFUL;
}
static VOID NTAPI csqRemove(PIO_CSQ queue, PIRP request) { (void)queue; (void)request; }
static PIRP NTAPI csqPeek(PIO_CSQ queue, PIRP request, PVOID context)
{
    (void)queue; (void)request; (void)context;
    return NULL;
}
static VOID NTAPI csqLock(PIO_CSQ queue, PKIRQL irql) { (void)queue; *irql = PASSIVE_LEVEL; }
static VOID NTAPI csqUnlock(PIO_CSQ queue, KIRQL irql) { (void)queue; (void)irql; }

static NTSTATUS NTAPI completed(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    ++*(PULONG)context;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static VOID testIrp(PDRIVER_OBJECT driver)
{
    typedef NTSTATUS (NTAPI *CSQ_INIT)(PIO_CSQ, PIO_CSQ_INSERT_IRP_EX, PIO_CSQ_REMOVE_IRP,
        PIO_CSQ_PEEK_NEXT_IRP, PIO_CSQ_ACQUIRE_LOCK, PIO_CSQ_RELEASE_LOCK, PIO_CSQ_COMPLETE_CANCELED_IRP);
    typedef ULONG (NTAPI *GET_PRIORITY)(PIRP);
    typedef NTSTATUS (NTAPI *SET_PRIORITY)(PIRP, ULONG);
    GET_PRIORITY getPriority = (GET_PRIORITY)FIND("IoGetIoPriorityHint");
    SET_PRIORITY setPriority = (SET_PRIORITY)FIND("IoSetIoPriorityHint");
    PIRP irp = CALL(IoAllocateIrp, PIRP (NTAPI *)(CCHAR, BOOLEAN))(1, FALSE);
    PDEVICE_OBJECT device = NULL;
    ULONG calls = 0;
    NTSTATUS status;
    WK_XP_VERSION version;
    IO_CSQ queue;
    IO_CSQ_IRP_CONTEXT context;
    version.Size = sizeof(version);
    status = CALL(RtlGetVersion, NTSTATUS (NTAPI *)(WK_XP_VERSION *))(&version);
    CHECK(PriorityHintExports, status == STATUS_SUCCESS &&
        (version.Major < 6 ? !getPriority && !setPriority : getPriority && setPriority));
    status = CALL(IoCsqInitializeEx, CSQ_INIT)(&queue, csqInsert, csqRemove, csqPeek, csqLock, csqUnlock, csqRemove);
    CHECK_STATUS(IoCsqInitializeEx, status);
    CHECK(IoCsqInsertIrpEx, irp && status == STATUS_SUCCESS &&
        CALL(IoCsqInsertIrpEx, NTSTATUS (NTAPI *)(PIO_CSQ, PIRP, PIO_CSQ_IRP_CONTEXT, PVOID))
            (&queue, irp, &context, NULL) == STATUS_UNSUCCESSFUL);
    if (getPriority || setPriority) {
        CHECK(IoGetIoPriorityHint, irp && getPriority && getPriority(irp) == 2);
        CHECK(IoSetIoPriorityHint, irp && setPriority && getPriority &&
            setPriority(irp, 3) == STATUS_SUCCESS && getPriority(irp) == 3);
    }
    if (irp) {
        /* The mark is the IRP's own (record 0194). */
        CHECK(PoGetSystemWake, !CALL(PoGetSystemWake, BOOLEAN (NTAPI *)(PIRP))(irp));
        CALL(PoSetSystemWake, VOID (NTAPI *)(PIRP))(irp);
        CHECK(PoSetSystemWake, CALL(PoGetSystemWake, BOOLEAN (NTAPI *)(PIRP))(irp));
        status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING,
            DEVICE_TYPE, ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
        if (status == STATUS_SUCCESS)
            status = CALL(IoSetCompletionRoutineEx, NTSTATUS (NTAPI *)(PDEVICE_OBJECT, PIRP, PIO_COMPLETION_ROUTINE,
                PVOID, BOOLEAN, BOOLEAN, BOOLEAN))(device, irp, completed, &calls, TRUE, TRUE, TRUE);
        if (status == STATUS_SUCCESS) {
            irp->IoStatus.Status = STATUS_SUCCESS;
            IoSetNextIrpStackLocation(irp);
            CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
        }
        check("IoSetCompletionRoutineEx", status == STATUS_SUCCESS && calls != 1 ? STATUS_UNSUCCESSFUL : status);
        if (getPriority && setPriority)
            CHECK(IoPriorityHintCompletion, status == STATUS_SUCCESS && getPriority(irp) == 3);
        CALL(IoFreeIrp, VOID (NTAPI *)(PIRP))(irp);
        if (device) CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
    } else {
        CHECK(IoSetCompletionRoutineEx, FALSE);
        CHECK(PoSetSystemWake, FALSE);
        CHECK(PoGetSystemWake, FALSE);
    }
}

static VOID NTAPI callout(PVOID argument) { ++*(PULONG)argument; }
typedef VOID (NTAPI *CALLOUT)(PVOID);
static NTSTATUS NTAPI pnpNotice(PVOID notification, PVOID context)
{
    (void)notification; (void)context;
    return STATUS_SUCCESS;
}

static VOID testOther(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    typedef ULONGLONG (NTAPI *CLOCK_READ)(VOID);
    typedef NTSTATUS (NTAPI *REG_QUERY)(ULONG, PCWSTR, PRTL_QUERY_REGISTRY_TABLE, PVOID, PVOID);
    typedef NTSTATUS (NTAPI *PNP_NOTICE)(PVOID, PVOID);
    typedef NTSTATUS (NTAPI *PNP_REGISTER)(ULONG, ULONG, PVOID, PDRIVER_OBJECT, PNP_NOTICE, PVOID, PVOID *);
    ULONGLONG before = CALL(KeQueryInterruptTime, CLOCK_READ)();
    ULONGLONG now = CALL(KeQueryUnbiasedInterruptTime, CLOCK_READ)();
    ULONG calls = 0, seed = 1, value;
    PVOID notification = NULL;
    RTL_QUERY_REGISTRY_TABLE query[1];
    NTSTATUS status;
    CHECK(KeQueryUnbiasedInterruptTime, now >= before && now <= CALL(KeQueryInterruptTime, CLOCK_READ)());
    status = CALL(KeExpandKernelStackAndCallout, NTSTATUS (NTAPI *)(CALLOUT, PVOID, SIZE_T))(callout, &calls, 256);
    check("KeExpandKernelStackAndCallout", status == STATUS_SUCCESS && calls != 1 ? STATUS_UNSUCCESSFUL : status);
    value = CALL(RtlRandomEx, ULONG (NTAPI *)(PULONG))(&seed);
    CHECK(RtlRandomEx, seed != 1 && value <= 0x7fffffffUL);
    RtlZeroMemory(query, sizeof(query));
    CHECK_STATUS(RtlQueryRegistryValuesEx, CALL(RtlQueryRegistryValuesEx, REG_QUERY)
        (RTL_REGISTRY_ABSOLUTE, registry->Buffer, query, NULL, NULL));
    status = CALL(IoRegisterPlugPlayNotification, PNP_REGISTER)
        (2, 0, (PVOID)&probeGuid, driver, pnpNotice, NULL, &notification);
    CHECK_STATUS(IoUnregisterPlugPlayNotificationEx, status == STATUS_SUCCESS ?
        CALL(IoUnregisterPlugPlayNotificationEx, NTSTATUS (NTAPI *)(PVOID))(notification) : status);
    {
        typedef VOID (NTAPI *DEFER)(PVOID);
        DEFER defer = (DEFER)FIND("ObDereferenceObjectDeferDelete");
        PDEVICE_OBJECT device;
        /* When the deletion runs is WK6USE.SYS's question (record 0192). */
        CHECK(DeferDeleteExport, defer != NULL);
        if (defer) {
            status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING,
                DEVICE_TYPE, ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
            if (status == STATUS_SUCCESS) {
                status = CALL(ObReferenceObjectByPointer, NTSTATUS (NTAPI *)(PVOID, ACCESS_MASK,
                    POBJECT_TYPE, KPROCESSOR_MODE))(device, 0, NULL, KernelMode);
                if (status == STATUS_SUCCESS) defer(device);
                CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
            }
            CHECK_STATUS(ObDereferenceObjectDeferDelete, status);
        }
    }
}

static VOID testServiceLoad(void)
{
    typedef NTSTATUS (NTAPI *LOAD_DRIVER)(PUNICODE_STRING);
    static WCHAR cs001[] = L"\\Registry\\Machine\\System\\ControlSet001\\Services\\WDMHOST";
    static WCHAR current[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST";
    UNICODE_STRING cs001Path = { sizeof(cs001) - sizeof(WCHAR), sizeof(cs001), cs001 };
    UNICODE_STRING currentPath = { sizeof(current) - sizeof(WCHAR), sizeof(current), current };
    NTSTATUS status;

    status = CALL(ZwLoadDriver, LOAD_DRIVER)(&cs001Path);
    PRINT("WKW600T: SERVICELOAD %s %08x\n", "cs001", status);
    CHECK(ServiceLoadControlSet001, status == STATUS_IMAGE_ALREADY_LOADED);

    status = CALL(ZwLoadDriver, LOAD_DRIVER)(&currentPath);
    PRINT("WKW600T: SERVICELOAD %s %08x\n", "current", status);
    CHECK(ServiceLoadCurrent, status == STATUS_IMAGE_ALREADY_LOADED);
}

/* WDK 7.1 wdm.h message interrupt request and WDK 8.1 interrupt state
 * reporting share these x86 layouts with the host. */
typedef BOOLEAN (NTAPI *MESSAGE_ROUTINE)(PKINTERRUPT, PVOID, ULONG);
typedef struct {
    ULONG Version;
    PDEVICE_OBJECT Pdo;
    PVOID *Connection;
    MESSAGE_ROUTINE MessageRoutine;
    PVOID Context;
    PKSPIN_LOCK SpinLock;
    KIRQL SynchronizeIrql;
    BOOLEAN FloatingSave;
    PKSERVICE_ROUTINE Fallback;
} MESSAGE_CONNECT;

typedef struct { ULONG Version; PVOID Connection; } LINE_INTERRUPT;

static BOOLEAN NTAPI messageInterrupt(PKINTERRUPT interrupt, PVOID context, ULONG message)
{
    (void)interrupt; (void)context; (void)message;
    return FALSE;
}
static BOOLEAN NTAPI lineInterrupt(PKINTERRUPT interrupt, PVOID context)
{
    (void)interrupt; (void)context;
    return FALSE;
}
static VOID testInterrupt(PDEVICE_OBJECT pdo)
{
    union { MESSAGE_CONNECT Message; ULONG Space[12]; } request;
    LINE_INTERRUPT line;
    PVOID connection = NULL;
    NTSTATUS status;
    BOOLEAN acceptable;
    RtlZeroMemory(&request, sizeof(request));
    request.Message.Version = WH600_CONNECT_MESSAGE;
    request.Message.Pdo = pdo;
    request.Message.Connection = &connection;
    request.Message.MessageRoutine = messageInterrupt;
    request.Message.Fallback = lineInterrupt;
    status = CALL(IoConnectInterruptEx, NTSTATUS (NTAPI *)(PVOID))(&request);
    acceptable = (BOOLEAN)(status == STATUS_NOT_FOUND ||
        (status == STATUS_SUCCESS && request.Message.Version == WH600_CONNECT_LINE && connection));
    check("IoConnectInterruptEx", acceptable ? STATUS_SUCCESS :
        (status == STATUS_SUCCESS ? STATUS_UNSUCCESSFUL : status));
    line.Version = request.Message.Version;
    line.Connection = connection;
    /* On the no-resource fixture these exercise the host's empty
     * connection handling. A line fixture exercises actual disconnect. */
    CALL(IoReportInterruptActive, VOID (NTAPI *)(LINE_INTERRUPT *))(&line);
    CALL(IoReportInterruptInactive, VOID (NTAPI *)(LINE_INTERRUPT *))(&line);
    CALL(IoDisconnectInterruptEx, VOID (NTAPI *)(LINE_INTERRUPT *))(&line);
    CHECK(IoDisconnectInterruptEx, acceptable);
    CHECK(IoReportInterruptActive, acceptable);
    CHECK(IoReportInterruptInactive, acceptable);
}

typedef struct { GUID Format; ULONG Id; } PROPERTY_KEY;
typedef NTSTATUS (NTAPI *GET_PROPERTY)(PVOID, const PROPERTY_KEY *, ULONG, ULONG, ULONG, PVOID, PULONG, PULONG);
typedef NTSTATUS (NTAPI *SET_PROPERTY)(PVOID, const PROPERTY_KEY *, ULONG, ULONG, ULONG, ULONG, PVOID);
static const PROPERTY_KEY probeKey = { { 0x46e3392b, 0x5334, 0x4f38, { 0x80,0x21,0xf3,0x66,0x42,0x2a,0x8c,0x01 } }, 2 };
static const PROPERTY_KEY description = {
    { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80,0x20,0x67,0xd1,0x46,0xa8,0x50,0xe0 } }, 2
};

static VOID testProperty(PVOID object, GET_PROPERTY get, SET_PROPERTY set, PCSTR getName, PCSTR setName)
{
    ULONG value = 0x600, data = 0, bytes, type;
    NTSTATUS status = object ? set(object, &probeKey, 0x409, WH600_PROPERTY_PERSISTENT,
        WH600_PROPERTY_UINT32, sizeof(value), &value) : STATUS_NO_SUCH_DEVICE;
    check(setName, status);
    if (status == STATUS_SUCCESS) {
        status = get(object, &probeKey, 0x409, 0, 0, NULL, &bytes, &type);
        if (status == STATUS_BUFFER_TOO_SMALL && bytes == sizeof(value) && type == WH600_PROPERTY_UINT32) {
            status = get(object, &probeKey, 0x409, 0, sizeof(data), &data, &bytes, &type);
            if (status == STATUS_SUCCESS && (data != value || bytes != sizeof(value) || type != WH600_PROPERTY_UINT32))
                status = STATUS_UNSUCCESSFUL;
        } else if (status == STATUS_BUFFER_TOO_SMALL || status == STATUS_SUCCESS) status = STATUS_UNSUCCESSFUL;
        if (set(object, &probeKey, 0x409, 0, 0, 0, NULL) != STATUS_SUCCESS ||
            get(object, &probeKey, 0x409, 0, sizeof(data), &data, &bytes, &type) != STATUS_OBJECT_NAME_NOT_FOUND)
            status = STATUS_UNSUCCESSFUL;
    }
    check(getName, status);
}

/* The host calls AddDevice after DriverEntry. A devnode is needed for the
 * interrupt resource lookup and for both property stores. */
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    UNICODE_STRING link;
    GET_PROPERTY getDevice = (GET_PROPERTY)FIND("IoGetDevicePropertyData");
    GET_PROPERTY getInterface = (GET_PROPERTY)FIND("IoGetDeviceInterfacePropertyData");
    SET_PROPERTY setDevice = (SET_PROPERTY)FIND("IoSetDevicePropertyData");
    SET_PROPERTY setInterface = (SET_PROPERTY)FIND("IoSetDeviceInterfacePropertyData");
    ULONG bytes, type;
    NTSTATUS status;
    (void)driver;
    if (haveDevice) return STATUS_SUCCESS;
    haveDevice = TRUE;
    testInterrupt(pdo);
    if (!getDevice || !setDevice || !getInterface || !setInterface) {
        CHECK(PropertyExports, !getDevice && !setDevice && !getInterface && !setInterface);
        summary();
        return STATUS_SUCCESS;
    }
    testProperty(pdo, getDevice, setDevice, "IoGetDevicePropertyData", "IoSetDevicePropertyData");
    status = getDevice(pdo, &description, 0, 0, 0, NULL, &bytes, &type);
    CHECK(DeviceDescription, status == STATUS_BUFFER_TOO_SMALL && bytes > sizeof(WCHAR) && type == WH600_PROPERTY_STRING);
    status = CALL(IoRegisterDeviceInterface, NTSTATUS (NTAPI *)(PDEVICE_OBJECT, const GUID *,
        PUNICODE_STRING, PUNICODE_STRING))(pdo, &probeGuid, NULL, &link);
    testProperty(status == STATUS_SUCCESS ? &link : NULL, getInterface, setInterface,
                 "IoGetDeviceInterfacePropertyData", "IoSetDeviceInterfacePropertyData");
    if (status == STATUS_SUCCESS)
        CALL(RtlFreeUnicodeString, VOID (NTAPI *)(PUNICODE_STRING))(&link);
    summary();
    return STATUS_SUCCESS;
}

#ifdef WK_AFFPROBE
static BOOLEAN probeSystemAffinity(void)
{
    typedef ULONG (NTAPI *CURRENT_NUMBER)(PROCESSOR_NUMBER_7 *);
    typedef PKTHREAD (NTAPI *GET_THREAD)(VOID);
    typedef KAFFINITY (NTAPI *SET_THREAD)(PKTHREAD, KAFFINITY);
    typedef PEPROCESS (NTAPI *GET_PROCESS)(VOID);
    WK_XP_VERSION version;
    GET_THREAD getThread;
    SET_THREAD setThread;
    GET_PROCESS getProcess;
    PEPROCESS *system;
    PKTHREAD thread;
    KAFFINITY mask = 0, alternatives, other, original, previous, restored;
    ULONG cpu, bound;
    NTSTATUS status;

    version.Size = sizeof(version);
    status = CALL(RtlGetVersion, NTSTATUS (NTAPI *)(WK_XP_VERSION *))(&version);
    if (status != STATUS_SUCCESS) {
        CHECK_STATUS(AffProbeVersion, status);
        return FALSE;
    }
    /* VER_PLATFORM_WIN32_NT, XP DDK ntddk.h. */
    if (version.Platform != 2 || version.Major != 4 || version.Minor != 0) return TRUE;
    CALL(KeQueryActiveProcessorCount, ULONG (NTAPI *)(PKAFFINITY))(&mask);
    if (Wh600ProcessorCount(mask) < 2) return TRUE;

    setThread = (SET_THREAD)FIND("KeSetAffinityThread");
    getThread = (GET_THREAD)FIND("KeGetCurrentThread");
    getProcess = (GET_PROCESS)FIND("IoGetCurrentProcess");
    system = (PEPROCESS *)FIND("PsInitialSystemProcess");
    thread = getThread ? getThread() : NULL;
    CHECK(AffProbeSystemThread, setThread && thread && getProcess && system &&
        *system && getProcess() == *system);
    if (!setThread || !thread || !getProcess || !system || !*system || getProcess() != *system)
        return FALSE;

    /* Read UserAffinity with the kernel setter, leaving the full mask in
     * place only if it was already the thread's affinity. */
    original = setThread(thread, mask);
    if (original) setThread(thread, original);
    CHECK(AffProbeOriginalMask, original == mask);
    if (original != mask) {
        PRINT("WKW600T: AFFPROBE original %x expected %x\n", (ULONG)original, (ULONG)mask);
        return FALSE;
    }

    cpu = CALL(KeGetCurrentProcessorNumberEx, CURRENT_NUMBER)(NULL);
    alternatives = mask & ~Wh600ProcessorBit(cpu);
    other = alternatives & (0UL - alternatives);
    previous = CALL(KeSetSystemAffinityThreadEx, KAFFINITY (NTAPI *)(KAFFINITY))(other);
    bound = CALL(KeGetCurrentProcessorNumberEx, CURRENT_NUMBER)(NULL);
    CALL(KeRevertToUserAffinityThreadEx, VOID (NTAPI *)(KAFFINITY))(previous);
    restored = setThread(thread, mask);
    if (restored) setThread(thread, restored);
    /* A failed hosted revert must not leave the System thread pinned. */
    if (restored != original) setThread(thread, original);

    PRINT("WKW600T: AFFPROBE System original %x other %x previous %x restored %x cpu %u bound %u\n",
        (ULONG)original, (ULONG)other, (ULONG)previous, (ULONG)restored, cpu, bound);
    CHECK(AffProbeMigrated, (Wh600ProcessorBit(cpu) & mask) && Wh600ProcessorBit(bound) == other);
    CHECK(AffProbeFirstSet, previous == 0);
    CHECK(AffProbeRestored, restored == original);
    return (BOOLEAN)((Wh600ProcessorBit(cpu) & mask) && Wh600ProcessorBit(bound) == other &&
        previous == 0 && restored == original);
}

/* Multiprocessor reading only (build with WK_AFFPROBE=1, not part of the
 * default image): a named device whose control request calls the hosted
 * affinity pair from the caller's own thread, so a user process with a
 * narrow affinity can ask for a processor outside it. Request: one ULONG
 * mask. Reply: previous mask, processor while bound, processor after the
 * revert. */
#define AFFPROBE_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

static NTSTATUS NTAPI probeDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    typedef ULONG (NTAPI *CURRENT_NUMBER)(PROCESSOR_NUMBER_7 *);
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG bytes = 0;
    (void)device;
    if (stack->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        ULONG *io = (ULONG *)irp->AssociatedIrp.SystemBuffer;
        if (stack->Parameters.DeviceIoControl.IoControlCode == AFFPROBE_IOCTL &&
            stack->Parameters.DeviceIoControl.InputBufferLength >= sizeof(ULONG) &&
            stack->Parameters.DeviceIoControl.OutputBufferLength >= 3 * sizeof(ULONG)) {
            KAFFINITY previous = CALL(KeSetSystemAffinityThreadEx, KAFFINITY (NTAPI *)(KAFFINITY))(io[0]);
            ULONG bound = CALL(KeGetCurrentProcessorNumberEx, CURRENT_NUMBER)(NULL);
            ULONG after;
            CALL(KeRevertToUserAffinityThreadEx, VOID (NTAPI *)(KAFFINITY))(previous);
            after = CALL(KeGetCurrentProcessorNumberEx, CURRENT_NUMBER)(NULL);
            PRINT("WKW600T: AFFPROBE request %x previous %x bound on %u after %u\n", io[0], (ULONG)previous, bound, after);
            io[0] = (ULONG)previous;
            io[1] = bound;
            io[2] = after;
            bytes = 3 * sizeof(ULONG);
        } else status = STATUS_INVALID_PARAMETER;
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
    return status;
}

static VOID probeDevice(PDRIVER_OBJECT driver)
{
    UNICODE_STRING name, link;
    PDEVICE_OBJECT device;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WKW600T");
    RtlInitUnicodeString(&link, L"\\DosDevices\\WKW600T");
    driver->MajorFunction[IRP_MJ_CREATE] = probeDispatch;
    driver->MajorFunction[IRP_MJ_CLOSE] = probeDispatch;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = probeDispatch;
    status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING,
        DEVICE_TYPE, ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (status == STATUS_SUCCESS) status = IoCreateSymbolicLink(&link, &name);
    /* The host, not the I/O manager, ends DriverEntry: the device is opened only once this is clear. */
    if (status == STATUS_SUCCESS) device->Flags &= ~DO_DEVICE_INITIALIZING;
    PRINT("WKW600T: AFFPROBE device %08x\n", status);
}
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    if (!driver->DriverExtension) return STATUS_UNSUCCESSFUL;
#ifdef WK_AFFPROBE
    if (!probeSystemAffinity()) {
        summary();
        return STATUS_UNSUCCESSFUL;
    }
    probeDevice(driver);
#endif
    driver->DriverExtension->AddDevice = addDevice;
    testVersion();
    testMutex();
    testProcessors();
    testWork(driver);
    testRegistration();
    testReservedMapping();
    testIrp(driver);
    testOther(driver, registry);
    testServiceLoad();
    /* The combined count is printed by AddDevice. */
    return bookkeepingFailed ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
