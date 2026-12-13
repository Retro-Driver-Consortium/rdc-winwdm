/* Windows 98 family guest probe: ExFreePoolWithTag.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9FTAG"
#include "wwxpe9.h"

extern VOID (NTAPI *_imp__ExFreePoolWithTag)(PVOID, ULONG);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    static const ULONG tags[] = { 'ge9W', 0, 'he9W' };
    volatile UCHAR *block;
    ULONG i;

    (void)driver;
    (void)registry;
    BEGIN();
    for (i = 0; i < sizeof(tags) / sizeof(tags[0]); ++i) {
        block = ExAllocatePoolWithTag(NonPagedPool, 32, tags[0]);
        CHECK(block != NULL);
        if (block) {
            block[0] = (UCHAR)i;
            _imp__ExFreePoolWithTag((PVOID)block, tags[i]);
            CHECK(TRUE);
        }
    }
    block = ExAllocatePoolWithTag(NonPagedPool, 32, tags[0]);
    CHECK(block != NULL);
    if (block) {
        block[0] = 0x5a;
        CHECK(block[0] == 0x5a);
        ExFreePool((PVOID)block);
    }
    FINISH();
}

