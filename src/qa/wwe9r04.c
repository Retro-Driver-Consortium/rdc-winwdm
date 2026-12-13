/* Windows 98 family guest probe: KeDeregisterBugCheckReasonCallback (import only; the
 * supplement refuses the name, so the image is expected not to load).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9R04"
#include "wwxpe9.h"

/* A volatile IAT access retains the import without making an unsafe call. */
extern PVOID volatile _imp__KeDeregisterBugCheckReasonCallback;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)driver;
    (void)registry;
    BEGIN();
    CHECK(_imp__KeDeregisterBugCheckReasonCallback != NULL);
    FINISH();
}
