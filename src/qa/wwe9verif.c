/* Windows 98 family guest probe: MmIsDriverVerifying.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9VERIF"
#include "wwxpe9.h"

extern ULONG (NTAPI *_imp__MmIsDriverVerifying)(PDRIVER_OBJECT);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    DRIVER_OBJECT synthetic;
    (void)registry;
    BEGIN();
    CHECK(_imp__MmIsDriverVerifying(driver) == 0);
    RtlZeroMemory(&synthetic, sizeof(synthetic));
    synthetic.Type = IO_TYPE_DRIVER;
    synthetic.Size = sizeof(synthetic);
    CHECK(_imp__MmIsDriverVerifying(&synthetic) == 0);
    FINISH();
}

