/* Windows 98 family guest probe: RtlFindFirstRunClear.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9FFRC"
#include "wwxpe9.h"

extern ULONG (NTAPI *_imp__RtlFindFirstRunClear)(PRTL_BITMAP, PULONG);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    RTL_BITMAP bitmap;
    ULONG word = 0xffffffc7UL, start, length;

    (void)driver;
    (void)registry;
    BEGIN();
    bitmap.SizeOfBitMap = 32;
    bitmap.Buffer = &word;
    start = 0x12345678;
    length = _imp__RtlFindFirstRunClear(&bitmap, &start);
    CHECK(length == 3 && start == 3);
    word = ~0UL;
    start = 0x12345678;
    length = _imp__RtlFindFirstRunClear(&bitmap, &start);
    LOG("full bitmap sentinel", start);
    CHECK(length == 0 && start == ~0UL);
    bitmap.SizeOfBitMap = 0;
    start = 0x12345678;
    length = _imp__RtlFindFirstRunClear(&bitmap, &start);
    LOG("empty bitmap sentinel", start);
    CHECK(length == 0 && start == ~0UL);
    FINISH();
}

