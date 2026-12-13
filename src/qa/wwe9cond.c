/* Read the ABI and independent fields of the XP condition mask.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9COND"
#include "wwxpe9.h"

static int CheckedFailure(int failed)
{
    CHECK(!failed);
    return failed;
}

typedef ULONGLONG (NTAPI *SET_MASK)(ULONGLONG, ULONG, UCHAR);
extern SET_MASK _imp__VerSetConditionMask;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONGLONG high = 0x8000000000000000ui64;
    ULONGLONG mask;
    (void)driver;
    (void)registry;
    BEGIN();
    mask = _imp__VerSetConditionMask(high, 2, 3);
    mask = _imp__VerSetConditionMask(mask, 1, 3);
    mask = _imp__VerSetConditionMask(mask, 0x80, 1);
    if (CheckedFailure(!!(mask != (high | 0x20001b)))) {}
    if (CheckedFailure(!!(_imp__VerSetConditionMask(mask, 0, 3) != 0))) {}
    if (CheckedFailure(!!(_imp__VerSetConditionMask(mask, 2, 0) != mask))) {}
    if (CheckedFailure(!!(_imp__VerSetConditionMask(0, 3, 9) != (high | 8)))) {}
    FINISH();
}
