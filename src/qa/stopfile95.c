/* WKSTOPF.SYS - a Plug and Play driver whose IRP_MN_STOP_DEVICE writes and
 * reads a file of the system's and reads the registry, for Windows 95 under
 * WINWDM.386 (record 0021, section 3.5). CONFIGMG's caller waits for the
 * stop, and the file worker has to run meanwhile. It uses no resource of its
 * device; QEMU's edu device is enough. Each step goes to the debug port.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef struct { PDEVICE_OBJECT Lower; } EXT;
static ULONG stops;

static NTSTATUS finish(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static VOID name(PUNICODE_STRING string, OBJECT_ATTRIBUTES *attributes, PCWSTR text)
{
    RtlInitUnicodeString(string, text);
    InitializeObjectAttributes(attributes, string, OBJ_CASE_INSENSITIVE, NULL, NULL);
}

static NTSTATUS file(void)
{
    UNICODE_STRING string;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER at;
    HANDLE handle;
    ULONG back = 0;
    NTSTATUS status;
    name(&string, &attributes, L"\\??\\C:\\WKSTOPF.DAT");
    status = ZwCreateFile(&handle, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
        FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(status)) return status;
    at.QuadPart = 0;
    status = ZwWriteFile(handle, NULL, NULL, NULL, &io, &stops, sizeof(stops), &at, NULL);
    if (NT_SUCCESS(status)) status = ZwReadFile(handle, NULL, NULL, NULL, &io, &back, sizeof(back), &at, NULL);
    ZwClose(handle);
    return NT_SUCCESS(status) && back != stops ? STATUS_DATA_ERROR : status;
}

static NTSTATUS registry(void)
{
    UNICODE_STRING string;
    OBJECT_ATTRIBUTES attributes;
    HANDLE handle;
    NTSTATUS status;
    name(&string, &attributes, L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion");
    status = ZwOpenKey(&handle, KEY_READ, &attributes);
    if (NT_SUCCESS(status)) ZwClose(handle);
    return status;
}

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    NTSTATUS status;
    if (minor == IRP_MN_START_DEVICE) {
        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &done, TRUE, TRUE, TRUE);
        if (IoCallDriver(e->Lower, irp) == STATUS_PENDING)
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        DbgPrint("WKSTOPF: started %08lx\n", irp->IoStatus.Status);
        return finish(irp, irp->IoStatus.Status);
    }
    if (minor == IRP_MN_STOP_DEVICE) {
        ++stops;
        DbgPrint("WKSTOPF: stop %lu\n", stops);
        status = file();
        DbgPrint("WKSTOPF: stop %lu file %08lx\n", stops, status);
        status = registry();
        DbgPrint("WKSTOPF: stop %lu registry %08lx\n", stops, status);
    }
    irp->IoStatus.Status = minor == IRP_MN_QUERY_STOP_DEVICE || minor == IRP_MN_QUERY_REMOVE_DEVICE ||
        minor == IRP_MN_STOP_DEVICE || minor == IRP_MN_CANCEL_STOP_DEVICE || minor == IRP_MN_CANCEL_REMOVE_DEVICE ||
        minor == IRP_MN_REMOVE_DEVICE || minor == IRP_MN_SURPRISE_REMOVAL ? STATUS_SUCCESS : irp->IoStatus.Status;
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(e->Lower, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(e->Lower);
        IoDeleteDevice(device);
        DbgPrint("WKSTOPF: removed\n");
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

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    return finish(irp, STATUS_INVALID_DEVICE_REQUEST);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    EXT *e;
    NTSTATUS status = IoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    e = device->DeviceExtension;
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!e->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    device->Flags |= DO_POWER_PAGABLE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    DbgPrint("WKSTOPF: loaded\n");
    return STATUS_SUCCESS;
}
