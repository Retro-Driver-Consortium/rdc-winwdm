/* WDM 6.00 processor, power and miscellaneous services on legacy NT.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2A_H
#define WH_COV2A_H

#include "../kernel/wdm600.h"

/* WDK 7.1 wdm.h: processor change notification and watchdog types. */
typedef enum {
    WhCov2ProcessorAddStart, WhCov2ProcessorAddComplete, WhCov2ProcessorAddFailure
} WH_COV2_PROCESSOR_STATE;

typedef struct {
    WH_COV2_PROCESSOR_STATE State;
    ULONG NtNumber;
    NTSTATUS Status;
    WK_600_PROCESSOR_NUMBER ProcNumber;
} WH_COV2_PROCESSOR_CHANGE;

typedef VOID (NTAPI *WH_COV2_PROCESSOR_CALLBACK)(PVOID, WH_COV2_PROCESSOR_CHANGE *, PNTSTATUS);

typedef struct {
    ULONG DpcTimeLimit, DpcTimeCount, DpcWatchdogLimit, DpcWatchdogCount, Reserved;
} WH_COV2_DPC_WATCHDOG;

#define WH_COV2_PROCESSOR_ADD_EXISTING 1u

VOID WhCov2Init(KAFFINITY mask, ULONG count);
BOOLEAN WhCov2HasActiveMask(VOID);
NTSTATUS NTAPI WhCov2IoGetDeviceNumaNode(PDEVICE_OBJECT pdo, PUSHORT node);
USHORT NTAPI WhCov2KeGetCurrentNodeNumber(VOID);
VOID NTAPI WhCov2KeQueryNodeActiveAffinity(USHORT node, WK_600_GROUP_AFFINITY *affinity, PUSHORT count);
USHORT NTAPI WhCov2KeQueryNodeMaximumProcessorCount(USHORT node);
PVOID NTAPI WhCov2KeRegisterProcessorChangeCallback(WH_COV2_PROCESSOR_CALLBACK callback, PVOID context, ULONG flags);
VOID NTAPI WhCov2KeDeregisterProcessorChangeCallback(PVOID handle);
VOID NTAPI WhCov2PoStartDeviceBusy(PULONG idle);
VOID NTAPI WhCov2PoEndDeviceBusy(PULONG idle);
VOID NTAPI WhCov2PoSetDeviceBusyEx(PULONG idle);
BOOLEAN NTAPI WhCov2PoQueryWatchdogTime(PDEVICE_OBJECT pdo, PULONG seconds);
NTSTATUS NTAPI WhCov2KeQueryDpcWatchdogInformation(WH_COV2_DPC_WATCHDOG *information);
LOGICAL NTAPI WhCov2MmIsDriverVerifyingByAddress(PVOID address);
ULONGLONG NTAPI WhCov2RtlGetEnabledExtendedFeatures(ULONGLONG selection);
ULONG NTAPI WhCov2RtlNumberOfSetBitsUlongPtr(ULONG_PTR value);
NTSTATUS NTAPI WhCov2PsWrapApcWow64Thread(PVOID *context, PVOID *routine);

#endif
