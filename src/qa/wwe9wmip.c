/* Windows 98 family guest probe: the native WMI provider names
 * IoWMIAllocateInstanceIds and IoWMIRegistrationControl. Checked: instance
 * ids per GUID from 0 and consecutive (XP SP3 contract). Logged only: the
 * registration status and the system-control requests the provider sees
 * during the call (the handler completes them unchanged; no WMIREGINFO).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <wmistr.h>
#define PROBE "WWE9WMIP"
#include "wwxpe9.h"

extern NTSTATUS (NTAPI *_imp__IoWMIAllocateInstanceIds)(GUID *, ULONG, ULONG *);
extern NTSTATUS (NTAPI *_imp__IoWMIRegistrationControl)(PDEVICE_OBJECT, ULONG);

static const GUID guidA = { 0x5a17e9a1, 0x7d2b, 0x4c1e, { 0x9a, 0x51, 0x2e, 0x61, 0x0b, 0x9c, 0x44, 0x01 } };
static const GUID guidB = { 0x5a17e9a1, 0x7d2b, 0x4c1e, { 0x9a, 0x51, 0x2e, 0x61, 0x0b, 0x9c, 0x44, 0x02 } };
static ULONG systemControls, lastMinor;

static NTSTATUS NTAPI SystemControl(PDEVICE_OBJECT device, PIRP irp)
{
    NTSTATUS status = irp->IoStatus.Status;
    (void)device;
    ++systemControls;
    lastMinor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    GUID a = guidA, b = guidB;
    ULONG first = 0x5a5a5a5a, second = 0x5a5a5a5a, other = 0x5a5a5a5a;
    NTSTATUS s1, s2, s3, status;
    PDEVICE_OBJECT device;

    (void)registry;
    BEGIN();
    s1 = _imp__IoWMIAllocateInstanceIds(&a, 2, &first);
    s2 = _imp__IoWMIAllocateInstanceIds(&a, 1, &second);
    s3 = _imp__IoWMIAllocateInstanceIds(&b, 1, &other);
    LOG("allocate status 1", s1);
    LOG("allocate first 1", first);
    LOG("allocate status 2", s2);
    LOG("allocate first 2", second);
    LOG("allocate status other", s3);
    LOG("allocate first other", other);
    CHECK(s1 == STATUS_SUCCESS && s2 == STATUS_SUCCESS && s3 == STATUS_SUCCESS);
    CHECK(first == 0 && second == 2 && other == 0);

    driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = SystemControl;
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    CHECK(NT_SUCCESS(status));
    if (NT_SUCCESS(status)) {
        device->Flags &= ~DO_DEVICE_INITIALIZING;
        status = _imp__IoWMIRegistrationControl(device, WMIREG_ACTION_REGISTER);
        LOG("register status", status);
        LOG("system control irps after register", systemControls);
        LOG("last minor after register", lastMinor);
        if (NT_SUCCESS(status)) {
            status = _imp__IoWMIRegistrationControl(device, WMIREG_ACTION_DEREGISTER);
            LOG("deregister status", status);
            LOG("system control irps after deregister", systemControls);
        }
        IoDeleteDevice(device);
    }
    FINISH();
}
