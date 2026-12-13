/* Windows 98 family guest probe: STREAM.SYS StreamClassFilterReenumerateStreams
 * (import only). WKW120 does not supply the name (98 FE and 98 SE: the
 * native class has no per-filter instance enumeration; class C), so the
 * native loader leaves the import unresolved there; Me's STREAM.SYS exports
 * it, so the probe loads. The probe never calls it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9STRM"
#include "wwxpe9.h"

/* A volatile IAT access retains the import without making an unsafe call. */
extern PVOID volatile _imp__StreamClassFilterReenumerateStreams;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)driver;
    (void)registry;
    BEGIN();
    CHECK(_imp__StreamClassFilterReenumerateStreams != NULL);
    FINISH();
}
