/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The link check of design record 0116, section 3: a stand-in for a loader
 * stub, with a DriverEntry of its own, linked by build_msvc.py's group
 * class with wkcng.c, wkcngalg.c and wkcngtab.c. It links only if those
 * objects define no DriverEntry and need nothing beyond the kernel. Built,
 * never loaded.
 */
#include <ntddk.h>
#include "../kernel/pebind.h"

extern const WKPB_ENTRY WkCngExports[];
extern const unsigned long WkCngExportCount;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver; (void)path;
    return WkCngExportCount && WkCngExports[0].Address ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}
