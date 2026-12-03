/* Read the ABI and independent fields of the XP condition mask.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef ULONGLONG (NTAPI *SET_MASK)(ULONGLONG, ULONG, UCHAR);
extern SET_MASK _imp__VerSetConditionMask;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONGLONG high = 0x8000000000000000ui64;
    ULONGLONG mask = _imp__VerSetConditionMask(high, 2, 3);
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    mask = _imp__VerSetConditionMask(mask, 1, 3);
    mask = _imp__VerSetConditionMask(mask, 0x80, 1);
    if (mask != (high | 0x20001b)) ++failures;
    if (_imp__VerSetConditionMask(mask, 0, 3) != mask) ++failures;
    if (_imp__VerSetConditionMask(mask, 2, 0) != mask) ++failures;
    DbgPrint("WWXPCOND: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
