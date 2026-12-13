/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * RDCCNG.SYS's own entry points (design record 0116), kept apart from
 * wkcng.c so that a loader stub, which has a DriverEntry of its own, can
 * link wkcng.c and wkcngtab.c. RDCCNG.SYS is an export driver: the system
 * loads it for its importers and never starts it as a service. From
 * Windows 2000 the system calls DllInitialize when it loads the image for
 * an importer and DllUnload when the last importer has gone, so the image
 * is unloaded then; it holds nothing global, so neither has work to do.
 */
#include <ntddk.h>

NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path);
NTSTATUS NTAPI DllUnload(VOID);

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)path;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path)
{
    (void)path;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DllUnload(VOID)
{
    return STATUS_SUCCESS;
}
