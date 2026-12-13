/* Windows 98 family guest probe: MmMapLockedPagesWithReservedMapping (import only; the
 * image loads only with the supplement option enabled).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9R07"
#include "wwxpe9.h"

/* A volatile IAT access retains the import without making an unsafe call. */
extern PVOID volatile _imp__MmMapLockedPagesWithReservedMapping;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)driver;
    (void)registry;
    BEGIN();
    CHECK(_imp__MmMapLockedPagesWithReservedMapping != NULL);
    FINISH();
}
