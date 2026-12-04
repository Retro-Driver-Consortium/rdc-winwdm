/* Distinguish the native binary export from the XP DDK signed inline.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern ULONGLONG (NTAPI *_imp__RtlLargeIntegerDivide)(ULONGLONG, ULONGLONG, ULONGLONG *);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONGLONG remainder = 0;
    ULONGLONG quotient;
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    quotient = _imp__RtlLargeIntegerDivide(0xfffffffffffffff9ui64, 2, &remainder);
    if (quotient != 0x7ffffffffffffffcui64 || remainder != 1) ++failures;
    if (_imp__RtlLargeIntegerDivide(0x100000002ui64, 2, NULL) != 0x80000001ui64)
        ++failures;
    DbgPrint("WWXPDIV: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
