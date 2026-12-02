/* Read a disposable MBR disk or check that an extended-layout import is held.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <ntdddisk.h>

#ifdef WK_XP_DISK_EXTENDED
extern NTSTATUS (NTAPI *_imp__IoReadPartitionTableEx)(PDEVICE_OBJECT, PVOID *);
#else
extern NTSTATUS (NTAPI *_imp__IoReadPartitionTable)(PDEVICE_OBJECT, ULONG, BOOLEAN, PDRIVE_LAYOUT_INFORMATION *);
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
#ifndef WK_XP_DISK_EXTENDED
    UNICODE_STRING path;
    PFILE_OBJECT file;
    PDEVICE_OBJECT disk;
    ULONG failures = 0;
#endif
    (void)driver;
    (void)registry;
#ifdef WK_XP_DISK_EXTENDED
    /* Arrival here fails the refusal case without touching the disk. */
    DbgPrint("WWXPDSX: failures=%lu\r\n", _imp__IoReadPartitionTableEx ? 1UL : 2UL);
#else
    RtlInitUnicodeString(&path, L"\\Device\\Harddisk1\\Partition0");
    if (!NT_SUCCESS(IoGetDeviceObjectPointer(&path, FILE_READ_ATTRIBUTES, &file, &disk))) ++failures;
    else {
        PDRIVE_LAYOUT_INFORMATION layout = NULL;
        NTSTATUS status = _imp__IoReadPartitionTable(disk, 512, TRUE, &layout);
        if (!NT_SUCCESS(status) || !layout || layout->PartitionCount != 1 ||
            layout->PartitionEntry[0].StartingOffset.QuadPart != 63 * 512 ||
            layout->PartitionEntry[0].PartitionLength.QuadPart != 8192 * 512)
            ++failures;
        if (layout) ExFreePool(layout);
        ObDereferenceObject(file);
    }
    DbgPrint("WWXPDSK: failures=%lu\r\n", failures);
#endif
#ifdef WK_XP_DISK_EXTENDED
    return STATUS_UNSUCCESSFUL;
#else
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
#endif
}
