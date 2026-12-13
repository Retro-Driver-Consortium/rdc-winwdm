/*
 * With default XP SP3 x86 masks and no attached kernel debugger,
 * component 77 at levels 0, 1 and 33 returns 1, 0 and 1.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#include <stdarg.h>

extern ULONG (__cdecl *_imp__DbgPrintEx)(ULONG, ULONG, PCSTR, ...);
extern ULONG (NTAPI *_imp__vDbgPrintEx)(ULONG, ULONG, PCSTR, va_list);

static ULONG print(ULONG level, PCSTR format, ...)
{
    ULONG status;
    va_list arguments;
    va_start(arguments, format);
    status = _imp__vDbgPrintEx(77, level, format, arguments);
    va_end(arguments);
    return status;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (_imp__DbgPrintEx(77, 0, "WWXPDBG legacy %u\r\n", 7U) != 1) ++failures;
    if (print(1, "WWXPDBG filtered %u\r\n", 9U) != 0) ++failures;
    if (print(33, "WWXPDBG error %x\r\n", 42U) != 1) ++failures;
    DbgPrint("WWXPDBG: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
