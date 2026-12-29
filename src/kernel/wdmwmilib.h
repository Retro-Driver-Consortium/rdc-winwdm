/* WMILIB.SYS for the systems that have none: Windows NT 3.1 to 4.0 and
 * Windows 95.  A driver hands WmiSystemControl its WMI IRPs and answers its
 * callbacks with WmiCompleteRequest (design record 0213).  The structures are
 * those of the Windows 2000 DDK's wmilib.h and wmistr.h, x86.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMWMILIB_H
#define WINWDM_WDMWMILIB_H

#include <ntddk.h>

typedef struct { const GUID *Guid; ULONG InstanceCount; ULONG Flags; } WK_WMI_GUIDREGINFO;

typedef NTSTATUS (NTAPI *WK_WMI_QUERY_REGINFO)(PDEVICE_OBJECT, PULONG, PUNICODE_STRING, PUNICODE_STRING *,
    PUNICODE_STRING, PDEVICE_OBJECT *);
typedef NTSTATUS (NTAPI *WK_WMI_QUERY_DATABLOCK)(PDEVICE_OBJECT, PIRP, ULONG, ULONG, ULONG, PULONG, ULONG, PUCHAR);
typedef NTSTATUS (NTAPI *WK_WMI_SET_DATABLOCK)(PDEVICE_OBJECT, PIRP, ULONG, ULONG, ULONG, PUCHAR);
typedef NTSTATUS (NTAPI *WK_WMI_SET_DATAITEM)(PDEVICE_OBJECT, PIRP, ULONG, ULONG, ULONG, ULONG, PUCHAR);
typedef NTSTATUS (NTAPI *WK_WMI_EXECUTE_METHOD)(PDEVICE_OBJECT, PIRP, ULONG, ULONG, ULONG, ULONG, ULONG, PUCHAR);
/* The fourth argument: 0 events, 1 data block collection. */
typedef NTSTATUS (NTAPI *WK_WMI_FUNCTION_CONTROL)(PDEVICE_OBJECT, PIRP, ULONG, ULONG, BOOLEAN);

typedef struct {
    ULONG GuidCount;
    WK_WMI_GUIDREGINFO *GuidList;
    WK_WMI_QUERY_REGINFO QueryWmiRegInfo;
    WK_WMI_QUERY_DATABLOCK QueryWmiDataBlock;
    WK_WMI_SET_DATABLOCK SetWmiDataBlock;
    WK_WMI_SET_DATAITEM SetWmiDataItem;
    WK_WMI_EXECUTE_METHOD ExecuteWmiMethod;
    WK_WMI_FUNCTION_CONTROL WmiFunctionControl;
} WK_WMILIB_CONTEXT;

/* SYSCTL_IRP_DISPOSITION */
enum { WK_WMI_IRP_PROCESSED, WK_WMI_IRP_NOT_COMPLETED, WK_WMI_IRP_NOT_WMI, WK_WMI_IRP_FORWARD };

NTSTATUS NTAPI WkWmiSystemControl(WK_WMILIB_CONTEXT *context, PDEVICE_OBJECT device, PIRP irp, ULONG *disposition);
NTSTATUS NTAPI WkWmiCompleteRequest(PDEVICE_OBJECT device, PIRP irp, NTSTATUS status, ULONG used, CCHAR boost);
NTSTATUS NTAPI WkWmiFireEvent(PDEVICE_OBJECT device, const GUID *guid, ULONG instance, ULONG bytes, PVOID data);

/* The lookup of the three names by either loader: NULL for another name. */
void *NTAPI WkWmiLookup(const char *name);

#endif
