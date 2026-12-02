/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__IoVolumeDeviceToDosName)(PVOID, PUNICODE_STRING);
extern NTSTATUS (NTAPI *_imp__RtlVolumeDeviceToDosName)(PVOID, PUNICODE_STRING);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    UNICODE_STRING path, ioName = {0}, rtlName = {0};
    PFILE_OBJECT file;
    PDEVICE_OBJECT volume;
    ULONG failures = 0;
    NTSTATUS status;
    (void)driver;
    (void)registry;

    RtlInitUnicodeString(&path, L"\\DosDevices\\C:");
    status = IoGetDeviceObjectPointer(&path, FILE_READ_ATTRIBUTES, &file, &volume);
    if (!NT_SUCCESS(status)) ++failures;
    else {
        status = _imp__IoVolumeDeviceToDosName(volume, &ioName);
        if (!NT_SUCCESS(status) || !ioName.Length || !ioName.Buffer) ++failures;
        status = _imp__RtlVolumeDeviceToDosName(volume, &rtlName);
        if (!NT_SUCCESS(status) || !rtlName.Buffer || !ioName.Buffer || ioName.Buffer == rtlName.Buffer ||
            !RtlEqualUnicodeString(&ioName, &rtlName, TRUE))
            ++failures;
        if (rtlName.Buffer && rtlName.Buffer != ioName.Buffer) ExFreePool(rtlName.Buffer);
        if (ioName.Buffer) ExFreePool(ioName.Buffer);
        ObDereferenceObject(file);
    }
    DbgPrint("WWXPVOL: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
