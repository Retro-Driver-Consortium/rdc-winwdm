/* Read the borrowed process and thread identities in one context.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef PVOID (NTAPI *IDENTITY)(VOID);
extern IDENTITY _imp__PsGetCurrentProcess;
extern IDENTITY _imp__PsGetCurrentThread;
extern IDENTITY _imp__IoGetCurrentProcess;
extern IDENTITY _imp__KeGetCurrentThread;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PVOID process = _imp__PsGetCurrentProcess();
    PVOID thread = _imp__PsGetCurrentThread();
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (!process || process != _imp__IoGetCurrentProcess()) ++failures;
    if (!thread || thread != _imp__KeGetCurrentThread() || thread == process) ++failures;
    if (_imp__PsGetCurrentProcess() != process || _imp__PsGetCurrentThread() != thread)
        ++failures;
    DbgPrint("WWXPID: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
