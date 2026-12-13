/*
 * wdftriage.h - debugger records populated by GetTriageInfo.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#define WDF_01_TRIAGE_INFO_MAJOR_VERSION 1
#define WDF_01_TRIAGE_INFO_MINOR_VERSION 0

typedef struct _WDFOBJECT_TRIAGE_INFO {
    ULONG RawObjectSize;
    ULONG ObjectType;
    ULONG TotalObjectSize;
    ULONG ChildListHead;
    ULONG ChildEntry;
    ULONG Globals;
    ULONG ParentObject;
} WDFOBJECT_TRIAGE_INFO;

typedef struct _WDFCONTEXT_TRIAGE_INFO {
    ULONG HeaderSize;
    ULONG NextHeader;
    ULONG Object;
    ULONG TypeInfoPtr;
    ULONG Context;
} WDFCONTEXT_TRIAGE_INFO;

typedef struct _WDFCONTEXTTYPE_TRIAGE_INFO {
    ULONG TypeInfoSize;
    ULONG ContextSize;
    ULONG ContextName;
} WDFCONTEXTTYPE_TRIAGE_INFO;

typedef struct _WDFQUEUE_TRIAGE_INFO {
    ULONG QueueSize;
    ULONG IrpQueue1;
    ULONG IrpQueue2;
    ULONG RequestList1;
    ULONG RequestList2;
    ULONG FwdProgressContext;
    ULONG PkgIo;
} WDFQUEUE_TRIAGE_INFO;

typedef struct _WDFFWDPROGRESS_TRIAGE_INFO {
    ULONG ReservedRequestList;
    ULONG ReservedRequestInUseList;
    ULONG PendedIrpList;
} WDFFWDPROGRESS_TRIAGE_INFO;

typedef struct _WDFIRPQUEUE_TRIAGE_INFO {
    ULONG IrpQueueSize;
    ULONG IrpListHeader;
    ULONG IrpListEntry;
    ULONG IrpContext;
} WDFIRPQUEUE_TRIAGE_INFO;

typedef struct _WDFREQUEST_TRIAGE_INFO {
    ULONG RequestSize;
    ULONG CsqContext;
    ULONG FxIrp;
    ULONG ListEntryQueueOwned;
    ULONG ListEntryQueueOwned2;
    ULONG RequestListEntry;
    ULONG FwdProgressList;
} WDFREQUEST_TRIAGE_INFO;

typedef struct _WDFDEVICE_TRIAGE_INFO {
    ULONG DeviceInitSize;
    ULONG DeviceDriver;
} WDFDEVICE_TRIAGE_INFO;

typedef struct _WDFIRP_TRIAGE_INFO {
    ULONG FxIrpSize;
    ULONG IrpPtr;
} WDFIRP_TRIAGE_INFO;

typedef struct _WDF_TRIAGE_INFO {
    ULONG WdfMajorVersion;
    ULONG WdfMinorVersion;
    ULONG TriageInfoMajorVersion;
    ULONG TriageInfoMinorVersion;
    PVOID Reserved;
    WDFOBJECT_TRIAGE_INFO *WdfObjectTriageInfo;
    WDFCONTEXT_TRIAGE_INFO *WdfContextTriageInfo;
    WDFCONTEXTTYPE_TRIAGE_INFO *WdfContextTypeTriageInfo;
    WDFQUEUE_TRIAGE_INFO *WdfQueueTriageInfo;
    WDFFWDPROGRESS_TRIAGE_INFO *WdfFwdProgressTriageInfo;
    WDFIRPQUEUE_TRIAGE_INFO *WdfIrpQueueTriageInfo;
    WDFREQUEST_TRIAGE_INFO *WdfRequestTriageInfo;
    WDFDEVICE_TRIAGE_INFO *WdfDeviceTriageInfo;
    WDFIRP_TRIAGE_INFO *WdfIrpTriageInfo;
} WDF_TRIAGE_INFO, *PWDF_TRIAGE_INFO;

/* x86 sizes and table positions match the versioned WDF triage records. */
#if defined(_X86_)
/* x86 layouts; the amd64 ones are set in record 0101, section 11, step 8. */
C_ASSERT(sizeof(WDFOBJECT_TRIAGE_INFO) == 28);
C_ASSERT(sizeof(WDFCONTEXT_TRIAGE_INFO) == 20);
C_ASSERT(sizeof(WDFCONTEXTTYPE_TRIAGE_INFO) == 12);
C_ASSERT(sizeof(WDFQUEUE_TRIAGE_INFO) == 28);
C_ASSERT(sizeof(WDFFWDPROGRESS_TRIAGE_INFO) == 12);
C_ASSERT(sizeof(WDFIRPQUEUE_TRIAGE_INFO) == 16);
C_ASSERT(sizeof(WDFREQUEST_TRIAGE_INFO) == 28);
C_ASSERT(sizeof(WDFDEVICE_TRIAGE_INFO) == 8);
C_ASSERT(sizeof(WDFIRP_TRIAGE_INFO) == 8);
C_ASSERT(sizeof(WDF_TRIAGE_INFO) == 56);
C_ASSERT(FIELD_OFFSET(WDF_TRIAGE_INFO, Reserved) == 16);
C_ASSERT(FIELD_OFFSET(WDF_TRIAGE_INFO, WdfFwdProgressTriageInfo) == 36);
C_ASSERT(FIELD_OFFSET(WDF_TRIAGE_INFO, WdfIrpTriageInfo) == 52);
#endif
