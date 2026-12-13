/* Windows 98 family guest probe: SeSinglePrivilegeCheck.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9R20"
#include "wwxpe9.h"

extern BOOLEAN (NTAPI *_imp__SeSinglePrivilegeCheck)(LUID, KPROCESSOR_MODE);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    LUID privilege;
    BOOLEAN user;
    privilege.LowPart = 20;    /* SE_DEBUG_PRIVILEGE */
    privilege.HighPart = 0;
    (void)driver;
    (void)registry;
    BEGIN();
    CHECK(_imp__SeSinglePrivilegeCheck(privilege, KernelMode) == TRUE);
    user = _imp__SeSinglePrivilegeCheck(privilege, UserMode);
    LOG("UserMode", user);
    CHECK(user == FALSE);
    FINISH();
}
