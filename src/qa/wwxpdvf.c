/* Read the zero-divisor fault of the x86 XP binary export.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern ULONGLONG (NTAPI *_imp__RtlLargeIntegerDivide)(ULONGLONG, ULONGLONG, ULONGLONG *);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONGLONG remainder = 0x100000001ui64;
    NTSTATUS caught = STATUS_SUCCESS;
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    __try {
        (void)_imp__RtlLargeIntegerDivide(7, 0, &remainder);
    } __except (caught = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        if (remainder != 0x100000001ui64) ++failures;
    }
    if (caught != STATUS_INTEGER_DIVIDE_BY_ZERO) ++failures;
    DbgPrint("WWXPDVF: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
