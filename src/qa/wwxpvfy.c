/* Exercise the Windows 95 baseline-retained providers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern BOOLEAN (NTAPI *_imp__IoRaiseInformationalHardError)(NTSTATUS, PUNICODE_STRING, PVOID);
extern VOID (NTAPI *_imp__IoSetHardErrorOrVerifyDevice)(PIRP, PDEVICE_OBJECT);

static IRP packet;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    packet.IoStatus.Status = STATUS_UNSUCCESSFUL;
    packet.IoStatus.Information = 17;
    _imp__IoSetHardErrorOrVerifyDevice(&packet, NULL);
    if (packet.IoStatus.Status != STATUS_UNSUCCESSFUL || packet.IoStatus.Information != 17) ++failures;
    if (_imp__IoRaiseInformationalHardError(STATUS_UNSUCCESSFUL, NULL, NULL)) ++failures;
    DbgPrint("WWXPVFY: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
