/* Verify native hard-error suppression and restore the incoming mode.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern BOOLEAN (NTAPI *_imp__IoRaiseInformationalHardError)(NTSTATUS, PUNICODE_STRING, PVOID);
extern BOOLEAN (NTAPI *_imp__IoSetThreadHardErrorMode)(BOOLEAN);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG failures = 0;
    BOOLEAN saved;
    (void)driver;
    (void)registry;
    saved = _imp__IoSetThreadHardErrorMode(FALSE);
    if (_imp__IoRaiseInformationalHardError(STATUS_UNSUCCESSFUL, NULL, NULL)) ++failures;
    if (_imp__IoSetThreadHardErrorMode(TRUE)) ++failures;
    if (!_imp__IoSetThreadHardErrorMode(saved)) ++failures;
    DbgPrint("WWXPHRD: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
