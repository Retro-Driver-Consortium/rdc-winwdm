/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__ZwOpenFile)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
    PIO_STATUS_BLOCK, ULONG, ULONG);

/* File calls on Windows 95 are accepted only in a WINWDM thread (not in DriverEntry), as in
 * the file reads of the earlier probes, so the checks run in a system thread and
 * DriverEntry waits for it. */
static KEVENT done;
static ULONG failures;

static VOID NTAPI check(PVOID context)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING name;
    LARGE_INTEGER offset;
    UCHAR bytes[8];
    NTSTATUS status;
    (void)context;
    RtlInitUnicodeString(&name, L"\\DosDevices\\C:\\XP11FILE.TXT");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = _imp__ZwOpenFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io,
                              FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(status)) { ++failures; DbgPrint("WWXPFIL: open %08lx\r\n", status); }
    else {
        if (io.Status != STATUS_SUCCESS || io.Information != FILE_OPENED) { ++failures; DbgPrint("WWXPFIL: open io %08lx info %lu\r\n", io.Status, (ULONG)io.Information); }
        offset.QuadPart = 0;
        status = ZwReadFile(file, NULL, NULL, NULL, &io, bytes, sizeof(bytes), &offset, NULL);
        if (!NT_SUCCESS(status) || io.Information != 2 || bytes[0] != 'O' || bytes[1] != 'K') {
            ++failures;
            DbgPrint("WWXPFIL: read %08lx info %lu bytes %02x %02x\r\n", status, (ULONG)io.Information, bytes[0], bytes[1]);
        }
        status = ZwClose(file);
        if (!NT_SUCCESS(status)) { ++failures; DbgPrint("WWXPFIL: close %08lx\r\n", status); }
    }
    RtlInitUnicodeString(&name, L"\\DosDevices\\C:\\XP11MISS.TXT");
    status = _imp__ZwOpenFile(&file, GENERIC_READ, &attributes, &io, FILE_SHARE_READ, 0);
    if (status != STATUS_OBJECT_NAME_NOT_FOUND) { ++failures; DbgPrint("WWXPFIL: missing-file open %08lx\r\n", status); }
    if (NT_SUCCESS(status)) ZwClose(file);
    KeSetEvent(&done, 0, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    HANDLE thread;
    LARGE_INTEGER timeout;
    NTSTATUS status;
    (void)driver;
    (void)registry;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    status = PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, check, NULL);
    if (!NT_SUCCESS(status)) { ++failures; DbgPrint("WWXPFIL: thread %08lx\r\n", status); }
    else {
        timeout.QuadPart = -300000000;        /* 30 s */
        status = KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, &timeout);
        if (status != STATUS_SUCCESS) { ++failures; DbgPrint("WWXPFIL: wait %08lx\r\n", status); }
        ZwClose(thread);
    }
    DbgPrint("WWXPFIL: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
