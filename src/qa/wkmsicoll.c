/* Native boot-time name owner for guest QA, design record 0046.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/nt_legacy.h"
#include "../host/hmsihlpr.h"
#include "wkmsiq.h"

#ifdef WK_MSIQ_COLLIDE_RDC
#define OWNER_NAME "RdcuHelper"
#define OWNER_PATH WK_RDCHLPR_DEVICE_NAME
#else
#define OWNER_NAME "Msi4Hlpr"
#define OWNER_PATH WK_MSIHLPR_DEVICE_NAME
#endif

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    UCHAR major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    (void)device;
    if (major == IRP_MJ_CREATE || major == IRP_MJ_CLEANUP || major == IRP_MJ_CLOSE)
        status = STATUS_SUCCESS;
    else if (major == IRP_MJ_INTERNAL_DEVICE_CONTROL)
        status = WK_MSIQ_COLLISION_STATUS;
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    NTSTATUS status;

    (void)path;
    driver->MajorFunction[IRP_MJ_CREATE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLEANUP] = dispatch;
    driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = dispatch;
    RtlInitUnicodeString(&name, OWNER_PATH);
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (NT_SUCCESS(status)) device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WKMSICOLL: " OWNER_NAME " status 0x%08lx\n", status);
    return status;
}
