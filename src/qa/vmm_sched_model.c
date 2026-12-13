/* Stand-ins for the scheduler's platform selection and exception raiser.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdlib.h>
#include "vxd_plat31.h"

jmp_buf WkTestRaise;
int WkTestRaiseArmed;
unsigned long WkTestRaisedStatus;

ULONG __attribute__((weak)) WkPlat31VmmVersion(VOID) { return 0x0400; }

BOOLEAN WkPlat31IsWindows95(VOID)
{
    ULONG version = WkPlat31VmmVersion();
    return version >= 0x0400 && version < 0x040A;
}

ULONG WK_CDECL __attribute__((weak)) WkVmmThreadExecTime(ULONG_PTR thread)
{
    (void)thread;
    return WkPlatMilliseconds();
}

void WkExRaiseStatus(unsigned long status)
{
    if (!WkTestRaiseArmed) abort();
    WkTestRaisedStatus = status;
    longjmp(WkTestRaise, 1);
}
