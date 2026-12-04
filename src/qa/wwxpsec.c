/* Read the XP bounded security descriptor contract.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern BOOLEAN (NTAPI *_imp__SeValidSecurityDescriptor)(ULONG, PVOID);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG sd[8] = {0x80040001, 20, 0, 0, 0, 0x101, 0x05000000, 18};
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (!_imp__SeValidSecurityDescriptor(sizeof(sd), sd)) ++failures;
    if (_imp__SeValidSecurityDescriptor(sizeof(sd) - 1, sd)) ++failures;
    sd[1] = 0xfffffffcUL;
    if (_imp__SeValidSecurityDescriptor(sizeof(sd), sd)) ++failures;
    sd[1] = 20;
    sd[0] &= ~0x80000000UL;
    if (_imp__SeValidSecurityDescriptor(sizeof(sd), sd)) ++failures;
    DbgPrint("WWXPSEC: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
