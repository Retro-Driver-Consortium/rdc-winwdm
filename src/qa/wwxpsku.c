/* Read the advanced-server answer across 9x and NT product profiles.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef BOOLEAN (NTAPI *IS_ADVANCED_SERVER)(VOID);
extern IS_ADVANCED_SERVER _imp__MmIsThisAnNtAsSystem;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    BOOLEAN sku = _imp__MmIsThisAnNtAsSystem();
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (sku > TRUE || sku != _imp__MmIsThisAnNtAsSystem()) ++failures;
    DbgPrint("WWXPSKU: advanced=%lu failures=%lu\r\n", (ULONG)sku, failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
