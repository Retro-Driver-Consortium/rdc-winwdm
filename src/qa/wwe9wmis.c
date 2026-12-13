/* Windows 98 family guest probe: the native WMI provider name
 * IoWMISuggestInstanceName, called as the WDK documents it: from AddDevice
 * of the rig's devnode, with the physical device object NTKERN passes and a
 * symbolic link name returned by IoRegisterDeviceInterface for that object.
 * Calls: PDO alone; link alone (names not combined); PDO and link combined.
 * Logged only: each status and, on success, the suggested name's length and
 * first characters (the caller owns and frees the buffer); an XP SP3 reading
 * is the comparison. A "call" line precedes each call so that a fault shows
 * which one it was. The function driver attaches above the PDO and passes
 * every PnP and power request down unchanged; checked: the device and
 * interface registrations needed for the calls.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9WMIS"
#include "wwxpe9.h"

extern NTSTATUS (NTAPI *_imp__IoWMISuggestInstanceName)(PDEVICE_OBJECT, PUNICODE_STRING, BOOLEAN,
    PUNICODE_STRING);

static const GUID guidI = { 0x5a17e9a1, 0x7d2b, 0x4c1e, { 0x9a, 0x51, 0x2e, 0x61, 0x0b, 0x9c, 0x44, 0x04 } };

typedef struct {
    PDEVICE_OBJECT lower;
} PROBE_EXTENSION;

static void Suggest(ULONG call, PDEVICE_OBJECT pdo, PUNICODE_STRING link, BOOLEAN combine)
{
    UNICODE_STRING name;
    NTSTATUS status;
    USHORT i;

    name.Length = name.MaximumLength = 0;
    name.Buffer = NULL;
    LOG("call", call);
    status = _imp__IoWMISuggestInstanceName(pdo, link, combine, &name);
    LOG("suggest status", status);
    if (status == STATUS_SUCCESS) {
        LOG("suggest length", name.Length);
        for (i = 0; name.Buffer && i < name.Length / sizeof(WCHAR) && i < 24; ++i) {
            LOG("suggest char", name.Buffer[i]);
        }
        if (name.Buffer) {
            ExFreePool(name.Buffer);
        }
    }
}

static NTSTATUS NTAPI PassDown(PDEVICE_OBJECT device, PIRP irp)
{
    PROBE_EXTENSION *ext = (PROBE_EXTENSION *)device->DeviceExtension;
    UCHAR major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    NTSTATUS status;

    if (major == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        IoSkipCurrentIrpStackLocation(irp);
        return PoCallDriver(ext->lower, irp);
    }
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(ext->lower, irp);
    if (major == IRP_MJ_PNP && minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(ext->lower);
        IoDeleteDevice(device);
    }
    return status;
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT fdo;
    PROBE_EXTENSION *ext;
    UNICODE_STRING link;
    NTSTATUS status;

    E9Printf(PROBE ": adddevice\r\n", 0);
    status = IoCreateDevice(driver, sizeof(PROBE_EXTENSION), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &fdo);
    CHECK(NT_SUCCESS(status));
    if (!NT_SUCCESS(status)) {
        LOG("failures", failures);
        return status;
    }
    ext = (PROBE_EXTENSION *)fdo->DeviceExtension;
    ext->lower = IoAttachDeviceToDeviceStack(fdo, pdo);
    CHECK(ext->lower != NULL);
    if (!ext->lower) {
        IoDeleteDevice(fdo);
        LOG("failures", failures);
        return STATUS_NO_SUCH_DEVICE;
    }
    fdo->Flags |= DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;

    Suggest(1, pdo, NULL, FALSE);
    link.Length = link.MaximumLength = 0;
    link.Buffer = NULL;
    status = IoRegisterDeviceInterface(pdo, &guidI, NULL, &link);
    LOG("interface status", status);
    CHECK(NT_SUCCESS(status) && link.Buffer != NULL);
    if (NT_SUCCESS(status) && link.Buffer) {
        LOG("link length", link.Length);
        Suggest(2, NULL, &link, FALSE);
        Suggest(3, pdo, &link, TRUE);
        RtlFreeUnicodeString(&link);
    }
    LOG("failures", failures);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG i;

    (void)registry;
    BEGIN();
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
        driver->MajorFunction[i] = PassDown;
    }
    driver->DriverExtension->AddDevice = AddDevice;
    FINISH();
}
