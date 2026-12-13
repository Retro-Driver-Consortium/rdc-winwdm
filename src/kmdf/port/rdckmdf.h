/*
 * rdckmdf.h - the compatibility header of rdc-winwdm's own KMDF framework,
 * included first in every translation unit of WDF01000.SYS by build_kmdf.py
 * (/FI). Written here (design record 0101, section 8): the SAL 2 annotations
 * the framework uses that the Windows Driver Kit 7.1's headers do not define,
 * as empty forms; the kernel's declarations; and the declarations of Windows 8
 * and 8.1 the framework names, from the public documentation of those
 * routines (layouts and constants are facts; no Microsoft header is copied).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef RDCKMDF_H
#define RDCKMDF_H

/* SAL 2 annotations the framework uses and WDK 7.1 lacks: no analysis here. */
#ifndef _Acquires_lock_
#define _Acquires_lock_(...)
#endif
#ifndef _Always_
#define _Always_(...)
#endif
#ifndef _Analysis_assume_
#define _Analysis_assume_(...)
#endif
#ifndef _Analysis_mode_
#define _Analysis_mode_(...)
#endif
#ifndef _At_
#define _At_(...)
#endif
#ifndef _Curr_
#define _Curr_
#endif
#ifndef _Deref_out_range_
#define _Deref_out_range_(...)
#endif
#ifndef _Dispatch_type_
#define _Dispatch_type_
#endif
#ifndef _Function_class_
#define _Function_class_(...)
#endif
#ifndef _Global_cancel_spin_lock_
#define _Global_cancel_spin_lock_
#endif
#ifndef _Global_critical_region_
#define _Global_critical_region_
#endif
#ifndef _IRQL_raises_
#define _IRQL_raises_(...)
#endif
#ifndef _IRQL_requires_
#define _IRQL_requires_(...)
#endif
#ifndef _IRQL_requires_max_
#define _IRQL_requires_max_(...)
#endif
#ifndef _IRQL_requires_min_
#define _IRQL_requires_min_(...)
#endif
#ifndef _IRQL_requires_same_
#define _IRQL_requires_same_
#endif
#ifndef _IRQL_restores_
#define _IRQL_restores_
#endif
#ifndef _IRQL_saves_
#define _IRQL_saves_
#endif
#ifndef _In_
#define _In_
#endif
#ifndef _In_opt_
#define _In_opt_
#endif
#ifndef _In_reads_
#define _In_reads_(...)
#endif
#ifndef _In_reads_bytes_
#define _In_reads_bytes_(...)
#endif
#ifndef _In_reads_bytes_opt_
#define _In_reads_bytes_opt_(...)
#endif
#ifndef _In_z_
#define _In_z_
#endif
#ifndef _Inexpressible_
#define _Inexpressible_(...)
#endif
#ifndef _Inout_
#define _Inout_
#endif
#ifndef _Inout_opt_
#define _Inout_opt_
#endif
#ifndef _Inout_updates_bytes_
#define _Inout_updates_bytes_(...)
#endif
#ifndef _Must_inspect_result_
#define _Must_inspect_result_
#endif
#ifndef _Out_
#define _Out_
#endif
#ifndef _Out_opt_
#define _Out_opt_
#endif
#ifndef _Out_writes_bytes_
#define _Out_writes_bytes_(...)
#endif
#ifndef _Out_writes_bytes_all_
#define _Out_writes_bytes_all_(...)
#endif
#ifndef _Out_writes_bytes_all_opt_
#define _Out_writes_bytes_all_opt_(...)
#endif
#ifndef _Out_writes_bytes_opt_
#define _Out_writes_bytes_opt_(...)
#endif
#ifndef _Out_writes_bytes_to_
#define _Out_writes_bytes_to_(...)
#endif
#ifndef _Out_writes_bytes_to_opt_
#define _Out_writes_bytes_to_opt_(...)
#endif
#ifndef _Out_writes_opt_
#define _Out_writes_opt_(...)
#endif
#ifndef _Out_writes_to_
#define _Out_writes_to_(...)
#endif
#ifndef _Outptr_
#define _Outptr_
#endif
#ifndef _Outptr_opt_
#define _Outptr_opt_
#endif
#ifndef _Outptr_opt_result_bytebuffer_
#define _Outptr_opt_result_bytebuffer_(...)
#endif
#ifndef _Outptr_result_bytebuffer_
#define _Outptr_result_bytebuffer_(...)
#endif
#ifndef _Outptr_result_bytebuffer_maybenull_
#define _Outptr_result_bytebuffer_maybenull_(...)
#endif
#ifndef _Post_
#define _Post_
#endif
#ifndef _Post_notnull_
#define _Post_notnull_
#endif
#ifndef _Post_satisfies_
#define _Post_satisfies_(...)
#endif
#ifndef _Pre_notnull_
#define _Pre_notnull_
#endif
#ifndef _Pre_writable_byte_size_
#define _Pre_writable_byte_size_(...)
#endif
#ifndef _Releases_lock_
#define _Releases_lock_(...)
#endif
#ifndef _Requires_lock_held_
#define _Requires_lock_held_(...)
#endif
#ifndef _Requires_lock_not_held_
#define _Requires_lock_not_held_(...)
#endif
#ifndef _Strict_type_match_
#define _Strict_type_match_
#endif
#ifndef _Success_
#define _Success_(...)
#endif
#ifndef _When_
#define _When_(...)
#endif


/* Mx.h also selects these WDK declarations for the framework. */
#define NT_PROCESSOR_GROUPS 1
#ifdef RDC_KMDF_NTIFS
#include <ntifs.h>
#else
#include <ntddk.h>
#endif

#ifdef _X86_
/* The kit's x86 KeQueryTickCount is a macro that reads the KeTickCount data
   export in the KSYSTEM_TIME form of Windows Server 2003 and later, spinning
   on YieldProcessor (PAUSE, above the 386/387 baseline). Every NT system
   exports the routine itself, so the framework calls it. */
#undef KeQueryTickCount
#ifdef __cplusplus
extern "C"
#endif
NTKERNELAPI VOID NTAPI KeQueryTickCount(PLARGE_INTEGER CurrentCount);
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Windows 8: version 3 DMA and USB client interfaces. */
#include "rdckmdfdma.h"

#include <usb.h>
#define USBD_CLIENT_CONTRACT_VERSION_INVALID 0xffffffffUL
#define USBD_CLIENT_CONTRACT_VERSION_602 0x602
typedef PVOID USBD_HANDLE;
NTSTATUS NTAPI USBD_CreateHandle(PDEVICE_OBJECT, PDEVICE_OBJECT, ULONG, ULONG,
                                 USBD_HANDLE *);
VOID NTAPI USBD_CloseHandle(USBD_HANDLE);
NTSTATUS NTAPI USBD_UrbAllocate(USBD_HANDLE, PURB *);
NTSTATUS NTAPI USBD_IsochUrbAllocate(USBD_HANDLE, ULONG, PURB *);
VOID NTAPI USBD_UrbFree(USBD_HANDLE, PURB);
VOID NTAPI USBD_AssignUrbToIoStackLocation(USBD_HANDLE, PIO_STACK_LOCATION, PURB);
NTSTATUS NTAPI USBD_QueryUsbCapability(USBD_HANDLE, const GUID *, ULONG, PUCHAR,
                                       PULONG);

/* Windows 8 names for the original nonpaged pool values. */
#define NonPagedPoolBaseMustSucceed NonPagedPoolMustSucceed
#define NonPagedPoolBaseCacheAligned NonPagedPoolCacheAligned
#define NonPagedPoolBaseCacheAlignedMustS NonPagedPoolCacheAlignedMustS

/* Actions passed to the framework's WMI power-policy helpers. */
enum FxWmiInstanceAction { AddInstance, RemoveInstance };

/* Private request reuse bit paired with WDF_REQUEST_REUSE_SET_NEW_IRP. */
#define WDF_REQUEST_REUSE_MUST_COMPLETE 2

/* Windows 8: wake-capable interrupts, device usage and D3cold (wdm.h). */
#define CM_RESOURCE_INTERRUPT_WAKE_HINT 0x20
#define DeviceUsageTypeBoot ((DEVICE_USAGE_NOTIFICATION_TYPE)4)
#define D3COLD_SUPPORT_INTERFACE_VERSION 1

/* WDK 8 names the low bit of WDK 7.1's DEVICE_CAPABILITIES.Reserved. */
#define RDC_SET_WAKE_FROM_INTERRUPT(caps) ((caps)->Reserved |= 1)

typedef enum _DEVICE_WAKE_DEPTH {
    DeviceWakeDepthNotWakeable,
    DeviceWakeDepthD0,
    DeviceWakeDepthD1,
    DeviceWakeDepthD2,
    DeviceWakeDepthD3hot,
    DeviceWakeDepthD3cold,
    DeviceWakeDepthMaximum
} DEVICE_WAKE_DEPTH, *PDEVICE_WAKE_DEPTH;

typedef enum _D3COLD_LAST_TRANSITION_STATUS {
    LastDStateTransitionStatusUnknown,
    LastDStateTransitionD3hot,
    LastDStateTransitionD3cold
} D3COLD_LAST_TRANSITION_STATUS, *PD3COLD_LAST_TRANSITION_STATUS;

typedef struct _D3COLD_SUPPORT_INTERFACE {
    USHORT Size;
    USHORT Version;
    PVOID Context;
    PINTERFACE_REFERENCE InterfaceReference;
    PINTERFACE_DEREFERENCE InterfaceDereference;
    VOID (NTAPI *SetD3ColdSupport)(PVOID, BOOLEAN);
    NTSTATUS (NTAPI *GetIdleWakeInfo)(PVOID, SYSTEM_POWER_STATE, PDEVICE_WAKE_DEPTH);
    NTSTATUS (NTAPI *GetD3ColdCapability)(PVOID, PBOOLEAN);
    NTSTATUS (NTAPI *GetBusDriverD3ColdSupport)(PVOID, PBOOLEAN);
    VOID (NTAPI *GetLastTransitionStatus)(PVOID, PD3COLD_LAST_TRANSITION_STATUS);
} D3COLD_SUPPORT_INTERFACE, *PD3COLD_SUPPORT_INTERFACE;

EXTERN_C const GUID GUID_D3COLD_SUPPORT_INTERFACE;

static __inline DEVICE_POWER_STATE MapWakeDepthToDstate(DEVICE_WAKE_DEPTH depth)
{
    switch (depth) {
    case DeviceWakeDepthNotWakeable:
    case DeviceWakeDepthD0:
        return PowerDeviceD0;
    case DeviceWakeDepthD1:
        return PowerDeviceD1;
    case DeviceWakeDepthD2:
        return PowerDeviceD2;
    case DeviceWakeDepthD3hot:
    case DeviceWakeDepthD3cold:
        return PowerDeviceD3;
    default:
        return PowerDeviceUnspecified;
    }
}

#define DrvRtPoolNxOptIn 1
/* The WDK inline routine has no work when POOL_NX_OPTIN is disabled. */
#define ExInitializeDriverRuntime(flags) ((void)(flags))

/* Windows 8: runtime power and interrupt state reporting (wdm.h). */
#define PO_FX_VERSION_V1 1
#define PO_FX_VERSION PO_FX_VERSION_V1
#define PO_FX_UNKNOWN_POWER 0xffffffffUL
#define PO_FX_FLAG_BLOCKING 1
#define PO_FX_FLAG_ASYNC_ONLY 2

DECLARE_HANDLE(POHANDLE);

typedef VOID NTAPI PO_FX_COMPONENT_ACTIVE_CONDITION_CALLBACK(PVOID, ULONG);
typedef PO_FX_COMPONENT_ACTIVE_CONDITION_CALLBACK *PPO_FX_COMPONENT_ACTIVE_CONDITION_CALLBACK;
typedef VOID NTAPI PO_FX_COMPONENT_IDLE_CONDITION_CALLBACK(PVOID, ULONG);
typedef PO_FX_COMPONENT_IDLE_CONDITION_CALLBACK *PPO_FX_COMPONENT_IDLE_CONDITION_CALLBACK;
typedef VOID NTAPI PO_FX_COMPONENT_IDLE_STATE_CALLBACK(PVOID, ULONG, ULONG);
typedef PO_FX_COMPONENT_IDLE_STATE_CALLBACK *PPO_FX_COMPONENT_IDLE_STATE_CALLBACK;
typedef VOID NTAPI PO_FX_DEVICE_POWER_REQUIRED_CALLBACK(PVOID);
typedef PO_FX_DEVICE_POWER_REQUIRED_CALLBACK *PPO_FX_DEVICE_POWER_REQUIRED_CALLBACK;
typedef VOID NTAPI PO_FX_DEVICE_POWER_NOT_REQUIRED_CALLBACK(PVOID);
typedef PO_FX_DEVICE_POWER_NOT_REQUIRED_CALLBACK *PPO_FX_DEVICE_POWER_NOT_REQUIRED_CALLBACK;
typedef NTSTATUS NTAPI PO_FX_POWER_CONTROL_CALLBACK(
    PVOID, LPCGUID, PVOID, SIZE_T, PVOID, SIZE_T, PSIZE_T);
typedef PO_FX_POWER_CONTROL_CALLBACK *PPO_FX_POWER_CONTROL_CALLBACK;

typedef struct _PO_FX_COMPONENT_IDLE_STATE {
    ULONGLONG TransitionLatency;
    ULONGLONG ResidencyRequirement;
    ULONG NominalPower;
} PO_FX_COMPONENT_IDLE_STATE, *PPO_FX_COMPONENT_IDLE_STATE;

typedef struct _PO_FX_COMPONENT_V1 {
    GUID Id;
    ULONG IdleStateCount;
    ULONG DeepestWakeableIdleState;
    PPO_FX_COMPONENT_IDLE_STATE IdleStates;
} PO_FX_COMPONENT, *PPO_FX_COMPONENT;

typedef struct _PO_FX_DEVICE_V1 {
    ULONG Version;
    ULONG ComponentCount;
    PPO_FX_COMPONENT_ACTIVE_CONDITION_CALLBACK ComponentActiveConditionCallback;
    PPO_FX_COMPONENT_IDLE_CONDITION_CALLBACK ComponentIdleConditionCallback;
    PPO_FX_COMPONENT_IDLE_STATE_CALLBACK ComponentIdleStateCallback;
    PPO_FX_DEVICE_POWER_REQUIRED_CALLBACK DevicePowerRequiredCallback;
    PPO_FX_DEVICE_POWER_NOT_REQUIRED_CALLBACK DevicePowerNotRequiredCallback;
    PPO_FX_POWER_CONTROL_CALLBACK PowerControlCallback;
    PVOID DeviceContext;
    PO_FX_COMPONENT Components[ANYSIZE_ARRAY];
} PO_FX_DEVICE, *PPO_FX_DEVICE;

typedef struct _IO_REPORT_INTERRUPT_ACTIVE_STATE_PARAMETERS {
    ULONG Version;
    union {
        PVOID Generic;
        PKINTERRUPT InterruptObject;
        PIO_INTERRUPT_MESSAGE_INFO InterruptMessageTable;
    } ConnectionContext;
} IO_REPORT_INTERRUPT_ACTIVE_STATE_PARAMETERS,
  *PIO_REPORT_INTERRUPT_ACTIVE_STATE_PARAMETERS;

/* Windows 8.1: executive timers (wdm.h, ExAllocateTimer/ExSetTimer). */
#define EX_TIMER_HIGH_RESOLUTION 4
#define EX_TIMER_NO_WAKE 8
#define EX_TIMER_UNLIMITED_TOLERANCE ((LONGLONG)-1)

typedef struct _EX_TIMER EX_TIMER, *PEX_TIMER;
typedef VOID NTAPI EXT_CALLBACK(PEX_TIMER, PVOID);
typedef EXT_CALLBACK *PEXT_CALLBACK;
typedef PVOID PEXT_CANCEL_PARAMETERS;
typedef struct _EXT_DELETE_PARAMETERS EXT_DELETE_PARAMETERS, *PEXT_DELETE_PARAMETERS;

typedef struct _EXT_SET_PARAMETERS_V0 {
    ULONG Version;
    ULONG Reserved;
    LONGLONG NoWakeTolerance;
} EXT_SET_PARAMETERS, *PEXT_SET_PARAMETERS;

C_ASSERT(sizeof(PO_FX_COMPONENT_IDLE_STATE) == 24);
#ifdef _WIN64
C_ASSERT(FIELD_OFFSET(PO_FX_DEVICE, Components) == 64);
C_ASSERT(sizeof(IO_REPORT_INTERRUPT_ACTIVE_STATE_PARAMETERS) == 16);
C_ASSERT(sizeof(D3COLD_SUPPORT_INTERFACE) == 72);
#else
C_ASSERT(FIELD_OFFSET(PO_FX_DEVICE, Components) == 36);
C_ASSERT(sizeof(IO_REPORT_INTERRUPT_ACTIVE_STATE_PARAMETERS) == 8);
C_ASSERT(sizeof(D3COLD_SUPPORT_INTERFACE) == 36);
#endif
C_ASSERT(FIELD_OFFSET(EXT_SET_PARAMETERS, NoWakeTolerance) == 8);

/* Optional DDI addresses are filled during framework startup. */
typedef enum _RDC_KMDF_ROUTINE {
    RdcRoutineKeSetCoalescableTimer,
    RdcRoutinePoFxRegisterDevice,
    RdcRoutinePoFxStartDevicePowerManagement,
    RdcRoutinePoFxUnregisterDevice,
    RdcRoutinePoFxReportDevicePoweredOn,
    RdcRoutinePoFxCompleteDevicePowerNotRequired,
    RdcRoutinePoFxActivateComponent,
    RdcRoutinePoFxIdleComponent,
    RdcRoutinePoFxCompleteIdleState,
    RdcRoutinePoFxCompleteIdleCondition,
    RdcRoutinePoFxSetDeviceIdleTimeout,
    RdcRoutineExAllocateTimer,
    RdcRoutineExSetTimer,
    RdcRoutineExCancelTimer,
    RdcRoutineExDeleteTimer,
    RdcRoutinePoGetSystemWake,
    RdcRoutinePoSetSystemWake,
    RdcRoutineIoGetDevicePropertyData,
    RdcRoutineIoSetDevicePropertyData,
    RdcRoutineKdRefreshDebuggerNotPresent,
    RdcRoutineKeGetCurrentProcessorIndex,
    RdcRoutineCount
} RDC_KMDF_ROUTINE;

PVOID NTAPI RdcKmdfResolveRoutine(RDC_KMDF_ROUTINE, PUNICODE_STRING);
VOID NTAPI RdcKmdfInitKernelRoutines(VOID);
BOOLEAN NTAPI RdcKeSetCoalescableTimer(PKTIMER timer, LARGE_INTEGER due, ULONG period,
                                       ULONG delay, PKDPC dpc);
NTSTATUS NTAPI RdcPoFxRegisterDevice(PDEVICE_OBJECT device, PPO_FX_DEVICE settings,
                                     POHANDLE *handle);
VOID NTAPI RdcPoFxStartDevicePowerManagement(POHANDLE handle);
VOID NTAPI RdcPoFxUnregisterDevice(POHANDLE handle);
VOID NTAPI RdcPoFxReportDevicePoweredOn(POHANDLE handle);
VOID NTAPI RdcPoFxCompleteDevicePowerNotRequired(POHANDLE handle);
VOID NTAPI RdcPoFxActivateComponent(POHANDLE handle, ULONG component, ULONG flags);
VOID NTAPI RdcPoFxIdleComponent(POHANDLE handle, ULONG component, ULONG flags);
VOID NTAPI RdcPoFxCompleteIdleState(POHANDLE handle, ULONG component);
VOID NTAPI RdcPoFxCompleteIdleCondition(POHANDLE handle, ULONG component);
VOID NTAPI RdcPoFxSetDeviceIdleTimeout(POHANDLE handle, ULONGLONG timeout);
PEX_TIMER NTAPI RdcExAllocateTimer(PEXT_CALLBACK callback, PVOID context, ULONG attributes);
BOOLEAN NTAPI RdcExSetTimer(PEX_TIMER timer, LONGLONG due, LONGLONG period,
                            PEXT_SET_PARAMETERS params);
BOOLEAN NTAPI RdcExCancelTimer(PEX_TIMER timer, PEXT_CANCEL_PARAMETERS params);
BOOLEAN NTAPI RdcExDeleteTimer(PEX_TIMER timer, BOOLEAN cancel, BOOLEAN wait,
                               PEXT_DELETE_PARAMETERS params);
BOOLEAN NTAPI RdcPoGetSystemWake(PIRP irp);
VOID NTAPI RdcPoSetSystemWake(PIRP irp);
NTSTATUS NTAPI RdcIoGetDevicePropertyData(PDEVICE_OBJECT device, const DEVPROPKEY *key,
                                          LCID locale, ULONG flags,
                                          ULONG size, PVOID data, PULONG needed, PDEVPROPTYPE type);
NTSTATUS NTAPI RdcIoSetDevicePropertyData(PDEVICE_OBJECT device, const DEVPROPKEY *key,
                                          LCID locale, ULONG flags,
                                          DEVPROPTYPE type, ULONG size, PVOID data);
BOOLEAN NTAPI RdcKdRefreshDebuggerNotPresent(VOID);
ULONG NTAPI RdcKeGetCurrentProcessorIndex(VOID);

#define KeSetCoalescableTimer(...) RdcKeSetCoalescableTimer(__VA_ARGS__)
#define PoFxRegisterDevice RdcPoFxRegisterDevice
#define PoFxStartDevicePowerManagement RdcPoFxStartDevicePowerManagement
#define PoFxUnregisterDevice RdcPoFxUnregisterDevice
#define PoFxReportDevicePoweredOn RdcPoFxReportDevicePoweredOn
#define PoFxCompleteDevicePowerNotRequired RdcPoFxCompleteDevicePowerNotRequired
#define PoFxActivateComponent RdcPoFxActivateComponent
#define PoFxIdleComponent RdcPoFxIdleComponent
#define PoFxCompleteIdleState RdcPoFxCompleteIdleState
#define PoFxCompleteIdleCondition RdcPoFxCompleteIdleCondition
#define PoFxSetDeviceIdleTimeout RdcPoFxSetDeviceIdleTimeout
#define ExAllocateTimer RdcExAllocateTimer
#define ExSetTimer RdcExSetTimer
#define ExCancelTimer RdcExCancelTimer
#define ExDeleteTimer RdcExDeleteTimer
#define PoGetSystemWake RdcPoGetSystemWake
#define PoSetSystemWake RdcPoSetSystemWake
#define IoGetDevicePropertyData RdcIoGetDevicePropertyData
#define IoSetDevicePropertyData RdcIoSetDevicePropertyData
#define KdRefreshDebuggerNotPresent RdcKdRefreshDebuggerNotPresent
#define KeGetCurrentProcessorIndex RdcKeGetCurrentProcessorIndex
#include "rdckmdfdpc.h"

static __inline VOID ExInitializeSetTimerParameters(PEXT_SET_PARAMETERS parameters)
{
    RtlZeroMemory(parameters, sizeof(*parameters));
}

#ifdef __cplusplus
}
#endif

/* WDK 7.1 declares the final argument as an enum. */
#define MmMapLockedPagesSpecifyCache(mdl, mode, cache, address, bugcheck, priority) \
    MmMapLockedPagesSpecifyCache(mdl, mode, cache, address, bugcheck, \
                                (MM_PAGE_PRIORITY)(priority))

#define RDC_KMDF_TRACE_OFF 1

/* Generated WPP call sites have no tracing provider in this build. */
#define DoTraceLevelMessage(...) ((void)0)
#define WPP_INIT_TRACING(...) ((void)0)
#define WPP_CLEANUP(...) ((void)0)

#endif /* RDCKMDF_H */
