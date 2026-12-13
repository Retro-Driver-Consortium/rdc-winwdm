/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__ZwOpenFile)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
    PIO_STATUS_BLOCK, ULONG, ULONG);

/* File calls on Windows 95 are accepted only in a WINWDM thread (not in DriverEntry), and
 * DriverEntry cannot wait for that thread there, so the checks run in a system thread that
 * prints the result line itself. */
static ULONG failures;

static UCHAR pattern[300], back[512];

/* A file written and read back. On Windows 95 the bytes each write and read
 * moved are IFSMgr's count in EAX (record 0008, section 3.4): a write at a
 * position, a write at the end, a read of the whole and a read at the end. */
static VOID writeBack(VOID)
{
    HANDLE file;
    IO_STATUS_BLOCK io;
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING name;
    LARGE_INTEGER offset;
    NTSTATUS status;
    ULONG k, same;
    for (k = 0; k < sizeof(pattern); ++k) pattern[k] = (UCHAR)('A' + k % 26);
    RtlInitUnicodeString(&name, L"\\DosDevices\\C:\\XP11WR.TXT");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateFile(&file, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
                          FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF,
                          FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(status)) { ++failures; DbgPrint("WWXPFIL: create %08lx\r\n", status); return; }
    offset.QuadPart = 0;
    io.Information = 0xdead;
    status = ZwWriteFile(file, NULL, NULL, NULL, &io, pattern, 263, &offset, NULL);
    DbgPrint("WWXPFIL: write at 0 len 263 -> %08lx info %lu (want 263)\r\n", status, (ULONG)io.Information);
    if (status != STATUS_SUCCESS || io.Information != 263) ++failures;
    offset.LowPart = FILE_WRITE_TO_END_OF_FILE;
    offset.HighPart = -1;
    io.Information = 0xdead;
    status = ZwWriteFile(file, NULL, NULL, NULL, &io, pattern + 263, sizeof(pattern) - 263, &offset, NULL);
    DbgPrint("WWXPFIL: write at end len 37 -> %08lx info %lu (want 37)\r\n", status, (ULONG)io.Information);
    if (status != STATUS_SUCCESS || io.Information != sizeof(pattern) - 263) ++failures;
    for (k = 0; k < sizeof(back); ++k) back[k] = 0xee;
    offset.QuadPart = 0;
    io.Information = 0xdead;
    status = ZwReadFile(file, NULL, NULL, NULL, &io, back, sizeof(back), &offset, NULL);
    for (k = 0, same = 0; k < sizeof(pattern); ++k) same += back[k] == pattern[k];
    DbgPrint("WWXPFIL: reread len 512 -> %08lx info %lu (want 300) same %lu next %02x\r\n",
             status, (ULONG)io.Information, same, back[sizeof(pattern)]);
    if (status != STATUS_SUCCESS || io.Information != sizeof(pattern) || same != sizeof(pattern) ||
        back[sizeof(pattern)] != 0xee) ++failures;
    offset.QuadPart = sizeof(pattern);
    io.Information = 0xdead;
    status = ZwReadFile(file, NULL, NULL, NULL, &io, back, 8, &offset, NULL);
    DbgPrint("WWXPFIL: reread at 300 len 8 -> %08lx info %lu (want 0)\r\n", status, (ULONG)io.Information);
    if (status != STATUS_END_OF_FILE || io.Information != 0) ++failures;
    status = ZwClose(file);
    if (!NT_SUCCESS(status)) { ++failures; DbgPrint("WWXPFIL: close %08lx\r\n", status); }
}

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
    DbgPrint("WWXPFIL: thread started\r\n");
    RtlInitUnicodeString(&name, L"\\DosDevices\\C:\\XP11FILE.TXT");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    DbgPrint("WWXPFIL: opening\r\n");
    status = _imp__ZwOpenFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io,
                              FILE_SHARE_READ, FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(status)) { ++failures; DbgPrint("WWXPFIL: open %08lx\r\n", status); }
    else {
        if (io.Status != STATUS_SUCCESS || io.Information != FILE_OPENED) { ++failures; DbgPrint("WWXPFIL: open io %08lx info %lu\r\n", io.Status, (ULONG)io.Information); }
        offset.QuadPart = 0;
        { ULONG k; for (k = 0; k < sizeof(bytes); ++k) bytes[k] = 0xee; }
        status = ZwReadFile(file, NULL, NULL, NULL, &io, bytes, sizeof(bytes), &offset, NULL);
        if (!NT_SUCCESS(status) || io.Information != 2 || bytes[0] != 'O' || bytes[1] != 'K') {
            ++failures;
            DbgPrint("WWXPFIL: read %08lx info %lu bytes %02x %02x %02x %02x %02x %02x %02x %02x\r\n", status, (ULONG)io.Information, bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7]);
        }
        {
            static const ULONG at[6] = { 0, 0, 0, 1, 2, 5 }, len[6] = { 8, 1, 2, 8, 8, 8 }, want[6] = { 2, 1, 2, 1, 0, 0 };
            ULONG k;
            for (k = 0; k < 6; ++k) {
                NTSTATUS expected = want[k] ? STATUS_SUCCESS : STATUS_END_OF_FILE;
                offset.QuadPart = at[k];
                bytes[0] = 0;
                io.Information = 0xdead;
                status = ZwReadFile(file, NULL, NULL, NULL, &io, bytes, len[k], &offset, NULL);
                DbgPrint("WWXPFIL: read at %lu len %lu -> %08lx info %lu (want %lu)\r\n", at[k], len[k], status, (ULONG)io.Information, want[k]);
                if (status != expected || (ULONG)io.Information != want[k] ||
                    (at[k] == 1 && bytes[0] != 'K')) ++failures;
            }
        }
        status = ZwClose(file);
        if (!NT_SUCCESS(status)) { ++failures; DbgPrint("WWXPFIL: close %08lx\r\n", status); }
    }
    writeBack();
    RtlInitUnicodeString(&name, L"\\DosDevices\\C:\\XP11MISS.TXT");
    status = _imp__ZwOpenFile(&file, GENERIC_READ, &attributes, &io, FILE_SHARE_READ, 0);
    if (status != STATUS_OBJECT_NAME_NOT_FOUND) { ++failures; DbgPrint("WWXPFIL: missing-file open %08lx\r\n", status); }
    if (NT_SUCCESS(status)) ZwClose(file);
    DbgPrint("WWXPFIL: failures=%lu\r\n", failures);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    HANDLE thread;
    PDEVICE_OBJECT keeper;
    NTSTATUS status;
    (void)registry;
    /* The VMM probe loader frees the image of a driver that has no device as soon as DriverEntry
     * returns, before the thread can run: a device keeps the image resident. */
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &keeper);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WWXPFIL: device %08lx\r\n", status);
        DbgPrint("WWXPFIL: failures=1\r\n");
        return status;
    }
    status = PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, check, NULL);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WWXPFIL: thread %08lx\r\n", status);
        DbgPrint("WWXPFIL: failures=1\r\n");
        return status;
    }
    ZwClose(thread);
    return STATUS_SUCCESS;       /* the thread prints WWXPFIL: failures=N when its checks end */
}
