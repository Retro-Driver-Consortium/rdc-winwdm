/* The WDK 7.1 wdm.h reason-callback ABI for the Windows 95 binding
 * (design record 0165).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDMBUGREASON_H
#define WK_WDMBUGREASON_H

static BOOLEAN NTAPI wkRegisterBugCheckReason(PVOID record, PVOID routine, ULONG reason, PUCHAR component)
{
    (void)record; (void)routine; (void)reason; (void)component;
    return FALSE;
}

static BOOLEAN NTAPI wkDeregisterBugCheckReason(PVOID record)
{
    (void)record;
    return FALSE;
}

#endif
