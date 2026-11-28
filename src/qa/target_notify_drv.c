/* WKNOTIFY.SYS - Windows 95 hosted target notifications (record 0005, 3.7).
 * GATETEST control WKNOTIFY0 222340 - 0 registers and reports a custom
 * event. The first gateway removal is vetoed and the second can finish.
 * Notification and file-object contracts come from the 2000 DDK's wdm.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

static const GUID query = { 0xcb3a4006, 0x46f0, 0x11d0, {0xb0,0x8f,0,0x60,0x97,0x13,0x05,0x3f} };
static const GUID cancel = { 0xcb3a4007, 0x46f0, 0x11d0, {0xb0,0x8f,0,0x60,0x97,0x13,0x05,0x3f} };
static const GUID complete = { 0xcb3a4008, 0x46f0, 0x11d0, {0xb0,0x8f,0,0x60,0x97,0x13,0x05,0x3f} };
static const GUID custom = { 0xa19cf231, 0x68ed, 0x4a5e, {0x91,0x4b,0x57,0x4b,0x4e,0x54,0x46,0x59} };

typedef struct {
    PDEVICE_OBJECT Pdo, Lower;
    PFILE_OBJECT File;
    PVOID Notification;
    ULONG Queries;
} EXT;

static BOOLEAN same(const GUID *a, const GUID *b)
{
    return RtlCompareMemory(a, b, sizeof(*a)) == sizeof(*a);
}

static VOID releaseWatch(EXT *e)
{
    PFILE_OBJECT file = e->File;
    if (e->Notification) {
        IoUnregisterPlugPlayNotification(e->Notification);
        e->Notification = NULL;
    }
    e->File = NULL;
    ObDereferenceObject(file);
}

static NTSTATUS NTAPI notice(PVOID data, PVOID context)
{
    TARGET_DEVICE_REMOVAL_NOTIFICATION *n = data;
    EXT *e = context;
    if (n->FileObject != e->File) return STATUS_UNSUCCESSFUL;
    if (same(&n->Event, &custom))
        DbgPrint("WKNOTIFY: CUSTOM a19cf231-68ed-4a5e-914b-574b4e544659\n");
    else if (same(&n->Event, &query)) {
        ++e->Queries;
        DbgPrint("WKNOTIFY: QUERY_REMOVE %lu %s\n", e->Queries, e->Queries == 1 ? "veto" : "accept");
        if (e->Queries == 1) return STATUS_UNSUCCESSFUL;
    } else if (same(&n->Event, &cancel))
        DbgPrint("WKNOTIFY: REMOVE_CANCELLED after %lu queries\n", e->Queries);
    else if (same(&n->Event, &complete)) {
        DbgPrint("WKNOTIFY: REMOVE_COMPLETE after %lu queries\n", e->Queries);
        /* VMM completes the notification after the remove IRP. The file
         * kept this device extension alive until this last callback. */
        releaseWatch(e);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS finish(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI fileRequest(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    return finish(irp, STATUS_SUCCESS);
}

static NTSTATUS NTAPI control(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    TARGET_DEVICE_CUSTOM_NOTIFICATION report;
    NTSTATUS status;
    if (s->Parameters.DeviceIoControl.IoControlCode !=
        CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8d0, METHOD_BUFFERED, FILE_ANY_ACCESS))
        return finish(irp, STATUS_INVALID_DEVICE_REQUEST);
    if (!s->FileObject || e->Notification) return finish(irp, STATUS_INVALID_DEVICE_STATE);
    e->File = s->FileObject;
    ObReferenceObject(e->File);
    status = IoRegisterPlugPlayNotification(EventCategoryTargetDeviceChange, 0, e->File,
        device->DriverObject, notice, e, &e->Notification);
    DbgPrint("WKNOTIFY: registration %08lx\n", status);
    if (!NT_SUCCESS(status)) {
        releaseWatch(e);
        return finish(irp, status);
    }
    RtlZeroMemory(&report, sizeof(report));
    report.Version = 1;
    report.Size = sizeof(report);
    report.Event = custom;
    report.NameBufferOffset = -1;
    status = IoReportTargetDeviceChange(e->Pdo, &report);
    DbgPrint("WKNOTIFY: custom report %08lx\n", status);
    if (!NT_SUCCESS(status)) releaseWatch(e);
    return finish(irp, status);
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    NTSTATUS status;
    UNICODE_STRING name;
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(e->Lower, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        RtlInitUnicodeString(&name, L"\\DosDevices\\WKNOTIFY0");
        IoDeleteSymbolicLink(&name);
        IoDetachDevice(e->Lower);
        IoDeleteDevice(device);
    }
    return status;
}

static NTSTATUS NTAPI power(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    EXT *e;
    UNICODE_STRING name, link;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WKNOTIFY0");
    RtlInitUnicodeString(&link, L"\\DosDevices\\WKNOTIFY0");
    status = IoCreateDevice(driver, sizeof(*e), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    e = device->DeviceExtension;
    e->Pdo = pdo;
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    status = e->Lower ? IoCreateSymbolicLink(&link, &name) : STATUS_NO_SUCH_DEVICE;
    if (!NT_SUCCESS(status)) {
        if (e->Lower) IoDetachDevice(e->Lower);
        IoDeleteDevice(device);
        return status;
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)path;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->MajorFunction[IRP_MJ_CREATE] = fileRequest;
    driver->MajorFunction[IRP_MJ_CLEANUP] = fileRequest;
    driver->MajorFunction[IRP_MJ_CLOSE] = fileRequest;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = control;
    return STATUS_SUCCESS;
}
