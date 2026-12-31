/* WDM 6.00 services for Windows NT 3.1 through 4.0 (record 0083,
 * section 3.2). The WDK 7.1 wdm.h and win7/i386/ntoskrnl.lib give the
 * layouts, IRQL and calling conventions.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WH_COV2_TEST
#include "../qa/hcov2a_host.h"
#else
#include "host.h"
#endif
#include "hcov2a.h"
#include "h600pure.h"
#include "../kernel/wkcc.h"
#include "../kernel/wdmsvc.h"

WK_STATIC_ASSERT(sizeof(WK_600_GROUP_AFFINITY) == 12);
WK_STATIC_ASSERT(sizeof(WH_COV2_PROCESSOR_CHANGE) == 16);
WK_STATIC_ASSERT(sizeof(WH_COV2_DPC_WATCHDOG) == 20);

static KAFFINITY activeProcessors;
static USHORT maximumProcessors;

VOID WhCov2Init(KAFFINITY mask, ULONG count)
{
    /* Legacy NT has one node and no processor hot-add. Cache the verified
     * mask at startup so callers at raised IRQL never enter the resolver. */
    if (!mask && count == 1) mask = 1;
    activeProcessors = mask;
    maximumProcessors = (USHORT)(mask ? Wh600ProcessorCount(mask) : count);
}

BOOLEAN WhCov2HasActiveMask(VOID)
{
    return (BOOLEAN)(activeProcessors != 0);
}

NTSTATUS NTAPI WhCov2IoGetDeviceNumaNode(PDEVICE_OBJECT pdo, PUSHORT node)
{
    WH_NODE *record;
    BOOLEAN isPdo;

    if (!pdo || !node) return STATUS_INVALID_PARAMETER;
    record = WhNodeFromDevice(pdo);
    isPdo = (BOOLEAN)(record != NULL && record->Pdo == pdo);
    WhNodeRelease(record);
    if (!isPdo) return STATUS_INVALID_PARAMETER;
    *node = 0;
    return STATUS_SUCCESS;
}

USHORT NTAPI WhCov2KeGetCurrentNodeNumber(VOID)
{
    return 0;
}

VOID NTAPI WhCov2KeQueryNodeActiveAffinity(USHORT node, WK_600_GROUP_AFFINITY *affinity, PUSHORT count)
{
    KAFFINITY mask = node == 0 ? activeProcessors : 0;
    if (affinity) {
        affinity->Mask = mask;
        affinity->Group = 0;
        affinity->Reserved[0] = affinity->Reserved[1] = affinity->Reserved[2] = 0;
    }
    if (count) *count = (USHORT)Wh600ProcessorCount(mask);
}

USHORT NTAPI WhCov2KeQueryNodeMaximumProcessorCount(USHORT node)
{
    return node == 0 ? maximumProcessors : 0;
}

static VOID notifyProcessor(WH_COV2_PROCESSOR_CALLBACK callback, PVOID context,
                            WH_COV2_PROCESSOR_STATE state, ULONG cpu, NTSTATUS status, PNTSTATUS result)
{
    WH_COV2_PROCESSOR_CHANGE change;
    change.State = state;
    change.NtNumber = cpu;
    change.Status = status;
    change.ProcNumber.Group = 0;
    change.ProcNumber.Number = (UCHAR)cpu;
    change.ProcNumber.Reserved = 0;
    callback(context, &change, result);
}

/* WDK 7.1: registration and removal run at <= APC_LEVEL. Legacy NT
 * has no hot-add, so all callbacks finish before the handle is published.
 * The allocated handle stays live until its caller deregisters it.
 * Windows 7 sends all start notifications before reporting the result
 * to the processors whose starts succeeded. A veto still leaves a handle. */
PVOID NTAPI WhCov2KeRegisterProcessorChangeCallback(WH_COV2_PROCESSOR_CALLBACK callback, PVOID context, ULONG flags)
{
    PVOID handle;
    KAFFINITY remaining, started = 0;
    ULONG cpu;
    NTSTATUS status = STATUS_SUCCESS, result;
    WH_COV2_PROCESSOR_STATE state;

    if (!callback) return NULL;
    if ((flags & WH_COV2_PROCESSOR_ADD_EXISTING) && !activeProcessors) return NULL;

    handle = WhAlloc(NonPagedPool, 1);
    if (!handle || !(flags & WH_COV2_PROCESSOR_ADD_EXISTING)) return handle;

    for (cpu = 0, remaining = activeProcessors; remaining; ++cpu, remaining >>= 1) {
        if (!(remaining & 1)) continue;
        status = STATUS_SUCCESS;
        notifyProcessor(callback, context, WhCov2ProcessorAddStart, cpu, STATUS_SUCCESS, &status);
        if (!NT_SUCCESS(status)) break;
        started |= Wh600ProcessorBit(cpu);
    }

    state = NT_SUCCESS(status) ? WhCov2ProcessorAddComplete : WhCov2ProcessorAddFailure;
    result = status;
    for (cpu = 0; started; ++cpu, started >>= 1)
        if (started & 1) notifyProcessor(callback, context, state, cpu, status, &result);

    return handle;
}

VOID NTAPI WhCov2KeDeregisterProcessorChangeCallback(PVOID handle)
{
    if (handle) WhFree(handle);
}

/* The counter is that of the host's own PoRegisterDeviceForIdleDetection
 * (record 0185), the only one on NT 3.1 to 4.0. The number of busy periods
 * under way stands beside it. All three may be called at any IRQL. */
VOID NTAPI WhCov2PoSetDeviceBusyEx(PULONG idle)
{
    if (idle) WK_XCHG((volatile LONG *)idle, 0);
}

VOID NTAPI WhCov2PoStartDeviceBusy(PULONG idle)
{
    if (idle) WhInterlockedAdd((volatile LONG *)idle + WK_IDLE_BUSY, 1);
}

/* The counter starts anew with the end of the last period: it is set first,
 * while a period still holds the tick off. */
VOID NTAPI WhCov2PoEndDeviceBusy(PULONG idle)
{
    if (!idle) return;
    WhCov2PoSetDeviceBusyEx(idle);
    WhInterlockedAdd((volatile LONG *)idle + WK_IDLE_BUSY, -1);
}

/* No power IRP watchdog is active. Windows 7 leaves the output untouched
 * on FALSE (WDK 7.1 wdm.h: <= DISPATCH_LEVEL). */
BOOLEAN NTAPI WhCov2PoQueryWatchdogTime(PDEVICE_OBJECT pdo, PULONG seconds)
{
    (void)pdo;
    (void)seconds;
    return FALSE;
}

/* Windows 7 at DISPATCH_LEVEL without watchdog data on this processor
 * returns STATUS_UNSUCCESSFUL before writing the output. */
NTSTATUS NTAPI WhCov2KeQueryDpcWatchdogInformation(WH_COV2_DPC_WATCHDOG *information)
{
    (void)information;
    return STATUS_UNSUCCESSFUL;
}

LOGICAL NTAPI WhCov2MmIsDriverVerifyingByAddress(PVOID address)
{
    /* Driver Verifier was introduced after NT 4.0. */
    (void)address;
    return FALSE;
}

ULONGLONG NTAPI WhCov2RtlGetEnabledExtendedFeatures(ULONGLONG selection)
{
    /* This is the set of OS-managed XSAVE components, regardless of
     * whether the hardware has extended registers. */
    (void)selection;
    return 0;
}

ULONG NTAPI WhCov2RtlNumberOfSetBitsUlongPtr(ULONG_PTR value)
{
    return Wh600ProcessorCount((unsigned long)value);
}

/* Windows 7 x86 succeeds without rewriting either input. */
NTSTATUS NTAPI WhCov2PsWrapApcWow64Thread(PVOID *context, PVOID *routine)
{
    (void)context;
    (void)routine;
    return STATUS_SUCCESS;
}
