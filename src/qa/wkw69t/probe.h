/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef WK_WKW69T_PROBE_H
#define WK_WKW69T_PROBE_H
#include <ntddk.h>

#ifdef _WIN64
#define WK_IMPORT(name) extern PVOID __imp_##name;
#else
#define WK_IMPORT(name) extern PVOID _imp__##name;
#endif
#if defined(WK_LEVEL_ONLY) || defined(WK_BASELINE_ONLY)
WK_IMPORT(IoIsWdmVersionAvailable)
#endif
#ifdef WK_BASELINE_ONLY
WK_IMPORT(ExQueueWorkItem)
WK_IMPORT(MmMapIoSpace)
WK_IMPORT(MmUnmapIoSpace)
#elif defined(WK_LEVEL_ONLY)
WK_IMPORT(MmGetSystemRoutineAddress)
WK_IMPORT(IoCreateDevice)
WK_IMPORT(IoDeleteDevice)
#ifdef WK_VERSION_STATIC
WK_IMPORT(PsGetVersion)
WK_IMPORT(RtlGetVersion)
WK_IMPORT(RtlVerifyVersionInfo)
#endif
#ifdef WK_RELOAD_ONLY
WK_IMPORT(KeDelayExecutionThread)
#endif
#else
#include "version.inc"
#include "services.inc"
#ifndef _WIN64
#include "hal.inc"
#endif
#endif
#include "events.inc"
#undef WK_IMPORT

#ifdef _WIN64
#define CALL(name, type) ((type)__imp_##name)
#else
#define CALL(name, type) ((type)_imp__##name)
#endif
#define CHECK(name, condition) WkProbeCheck(#name, (BOOLEAN)((condition) != 0))

typedef VOID (NTAPI *ACTION)(VOID);
typedef BOOLEAN (NTAPI *QUERY)(VOID);
typedef BOOLEAN (NTAPI *NTDDI_QUERY)(ULONG);
typedef VOID (NTAPI *POINTER_ACTION)(PVOID);

typedef NTSTATUS (NTAPI *CREATE_DEVICE)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, DEVICE_TYPE,
                                        ULONG, BOOLEAN, PDEVICE_OBJECT *);
typedef PIO_WORKITEM (NTAPI *ALLOCATE_WORK)(PDEVICE_OBJECT);
typedef VOID (NTAPI *QUEUE_WORK)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID);
typedef VOID (NTAPI *FREE_WORK)(PIO_WORKITEM);

static __inline VOID initEvent(PKEVENT event)
{
    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(event, NotificationEvent, FALSE);
}

static __inline VOID signalEvent(PKEVENT event)
{
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(event, 0, FALSE);
}

static __inline BOOLEAN waitEvent(PKEVENT event)
{
    return CALL(KeWaitForSingleObject,
        NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        (event, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS;
}

VOID WkProbeDetail(const char *check, const char *key, ULONG value);
VOID WkProbeCheck(const char *name, BOOLEAN ok);
#if !defined(WK_LEVEL_ONLY) && !defined(WK_BASELINE_ONLY)
VOID WkProbeServices(PDRIVER_OBJECT driver);
#endif
VOID WkProbeLevel(const char *key, ULONG number);
#endif
