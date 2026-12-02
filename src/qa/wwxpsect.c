/* Guest probe for repeated section locks, including a relock from zero.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#pragma data_seg("PAGEDATA")
static volatile ULONG marker = 0x12345678UL;
#pragma data_seg()

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PVOID section;
    ULONG failures = 0;

    (void)driver;
    (void)registry;
    section = MmLockPagableDataSection((PVOID)&marker);
    if (!section) {
        DbgPrint("WWXPSECT: initial section lock failed\r\n");
        return STATUS_UNSUCCESSFUL;
    }
    MmLockPagableSectionByHandle(section);
    MmUnlockPagableImageSection(section);
    if (marker != 0x12345678UL) ++failures;
    MmUnlockPagableImageSection(section);
    MmLockPagableSectionByHandle(section);
    if (marker != 0x12345678UL) ++failures;
    MmUnlockPagableImageSection(section);
    DbgPrint("WWXPSECT: balanced locks and relock failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
