/* Single-import probe for the Windows 95 detection report binding.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    /* Keep the import in the image without making an accidental claim. */
    PVOID volatile report = (PVOID)IoReportResourceForDetection;

    (void)driver;
    (void)registry;
    return report ? STATUS_NOT_SUPPORTED : STATUS_UNSUCCESSFUL;
}
