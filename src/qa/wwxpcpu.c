/* Read the scheduler count through its x86 CCHAR DATA import.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern const CCHAR *_imp__KeNumberProcessors;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    const volatile CCHAR *count = _imp__KeNumberProcessors;
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (!count || *count < 1 || *count > 32) ++failures;
    if (count != _imp__KeNumberProcessors) ++failures;
    DbgPrint("WWXPCPU: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
