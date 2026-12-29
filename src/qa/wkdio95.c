/* WKDIO.SYS: reads and writes of a direct I/O device through ZwReadFile and
 * ZwWriteFile, for Windows 95 under WINWDM.386 (record 0211).  DriverEntry
 * makes the device and a system thread that opens it, writes and reads it
 * many times and checks every byte.  The result goes to the debug port.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#define BYTES 8192
#define ROUNDS 2000

static UCHAR stored[BYTES], source[BYTES], back[BYTES];
static ULONG good, bad, noMdl;
static KEVENT finished;

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG bytes)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG length, i;
    PUCHAR at;
    (void)device;
    if (stack->MajorFunction != IRP_MJ_READ && stack->MajorFunction != IRP_MJ_WRITE)
        return complete(irp, STATUS_SUCCESS, 0);
    length = stack->Parameters.Read.Length;
    at = irp->MdlAddress ? MmGetSystemAddressForMdl(irp->MdlAddress) : NULL;
    if (!at || length > BYTES) {
        ++noMdl;
        return complete(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    }
    for (i = 0; i < length; ++i)
        if (stack->MajorFunction == IRP_MJ_READ) at[i] = stored[i];
        else stored[i] = at[i];
    return complete(irp, STATUS_SUCCESS, length);
}

static VOID NTAPI work(PVOID context)
{
    UNICODE_STRING string;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER at;
    HANDLE handle;
    ULONG round, i;
    NTSTATUS status;
    (void)context;
    RtlInitUnicodeString(&string, L"\\Device\\WkDio");
    InitializeObjectAttributes(&attributes, &string, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateFile(&handle, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
        0, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    DbgPrint("WKDIO: open %08lx\n", status);
    if (NT_SUCCESS(status)) {
        at.QuadPart = 0;
        for (round = 0; round < ROUNDS; ++round) {
            for (i = 0; i < BYTES; ++i) { source[i] = (UCHAR)(i * 7 + round); back[i] = 0; }
            status = ZwWriteFile(handle, NULL, NULL, NULL, &io, source, BYTES, &at, NULL);
            if (NT_SUCCESS(status) && io.Information != BYTES) status = STATUS_UNSUCCESSFUL;
            if (NT_SUCCESS(status))
                status = ZwReadFile(handle, NULL, NULL, NULL, &io, back, BYTES, &at, NULL);
            for (i = 0; i < BYTES && back[i] == source[i]; ++i) {}
            if (NT_SUCCESS(status) && io.Information == BYTES && i == BYTES) ++good;
            else if (++bad == 1) DbgPrint("WKDIO: round %lu status %08lx at byte %lu\n", round, status, i);
        }
        ZwClose(handle);
    }
    DbgPrint("WKDIO: DONE good %lu bad %lu nomdl %lu of %u\n", good, bad, noMdl, ROUNDS);
    KeSetEvent(&finished, IO_NO_INCREMENT, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    if (driver->DeviceObject) IoDeleteDevice(driver->DeviceObject);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    UNICODE_STRING string;
    PDEVICE_OBJECT device;
    HANDLE thread;
    NTSTATUS status;
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    driver->DriverUnload = unload;
    RtlInitUnicodeString(&string, L"\\Device\\WkDio");
    status = IoCreateDevice(driver, 0, &string, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    device->Flags |= DO_DIRECT_IO;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    KeInitializeEvent(&finished, NotificationEvent, FALSE);
    status = PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, work, NULL);
    DbgPrint("WKDIO: thread %08lx\n", status);
    if (NT_SUCCESS(status)) {
        KeWaitForSingleObject(&finished, Executive, KernelMode, FALSE, NULL);
        ZwClose(thread);
    }
    return STATUS_SUCCESS;
}
