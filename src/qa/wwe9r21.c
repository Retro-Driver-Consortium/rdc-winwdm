/* Windows 98 family guest probe: KeReadStateMutex (import only).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9R21"
#include "wwxpe9.h"

extern PVOID volatile _imp__KeReadStateMutex;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)driver;
    (void)registry;
    BEGIN();
    CHECK(_imp__KeReadStateMutex != NULL);
    FINISH();
}
