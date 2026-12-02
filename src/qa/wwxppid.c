/* Read the creator PID and current TID through actual named imports.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef HANDLE (NTAPI *IDENTIFIER)(VOID);
extern IDENTIFIER _imp__PsGetCurrentProcessId;
extern IDENTIFIER _imp__PsGetCurrentThreadId;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    HANDLE process = _imp__PsGetCurrentProcessId();
    HANDLE thread = _imp__PsGetCurrentThreadId();
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (!process || !thread || process == thread) ++failures;
    if (process != _imp__PsGetCurrentProcessId() || thread != _imp__PsGetCurrentThreadId())
        ++failures;
    DbgPrint("WWXPPID: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
