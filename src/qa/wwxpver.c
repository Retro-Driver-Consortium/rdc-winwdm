/* Read the opt-in basic NT version verifier with the native build fact.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wdxpversion.h"

typedef NTSTATUS (NTAPI *VERIFY)(const WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
extern VERIFY _imp__RtlVerifyVersionInfo;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    WK_XP_VERSION_EX wanted;
    ULONG build = 0, failures = 0;
    (void)driver;
    (void)registry;
    PsGetVersion(NULL, NULL, &build, NULL);
    wanted.Basic.Size = sizeof(wanted);
    wanted.Basic.Build = build;
    wanted.ServicePackMajor = 0;
    if (!build || _imp__RtlVerifyVersionInfo(&wanted, 4, 1UL << 6) != STATUS_SUCCESS) ++failures;
    wanted.Basic.Build++;
    if (_imp__RtlVerifyVersionInfo(&wanted, 4, 1UL << 6) != (NTSTATUS)0xc0000059UL) ++failures;
    if (_imp__RtlVerifyVersionInfo(&wanted, 4, 0) != STATUS_INVALID_PARAMETER) ++failures;
    if (_imp__RtlVerifyVersionInfo(&wanted, 32, 1UL << 15) != STATUS_NOT_SUPPORTED) ++failures;
    if (wanted.Basic.Build != build + 1) ++failures;
    DbgPrint("WWXPVER: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
