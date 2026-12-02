/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__ZwOpenFile)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
    PIO_STATUS_BLOCK, ULONG, ULONG);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING name;
    LARGE_INTEGER offset;
    UCHAR bytes[8];
    ULONG failures = 0;
    NTSTATUS status;
    (void)driver;
    (void)registry;
    RtlInitUnicodeString(&name, L"\\DosDevices\\C:\\XP11FILE.TXT");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = _imp__ZwOpenFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io,
                              FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(status)) ++failures;
    else {
        if (io.Status != STATUS_SUCCESS || io.Information != FILE_OPENED) ++failures;
        offset.QuadPart = 0;
        status = ZwReadFile(file, NULL, NULL, NULL, &io, bytes, sizeof(bytes), &offset, NULL);
        if (!NT_SUCCESS(status) || io.Information != 2 || bytes[0] != 'O' || bytes[1] != 'K') ++failures;
        if (!NT_SUCCESS(ZwClose(file))) ++failures;
    }
    RtlInitUnicodeString(&name, L"\\DosDevices\\C:\\XP11MISS.TXT");
    status = _imp__ZwOpenFile(&file, GENERIC_READ, &attributes, &io, FILE_SHARE_READ, 0);
    if (status != STATUS_OBJECT_NAME_NOT_FOUND) ++failures;
    if (NT_SUCCESS(status)) ZwClose(file);
    DbgPrint("WWXPFIL: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
