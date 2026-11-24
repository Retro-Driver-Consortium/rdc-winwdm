/*
 * The Windows 3.x platform's own logic (design record 0009, sections 3.1
 * and 3.4): the platform chosen by the VMM's version, and the settings read
 * from SYSTEM.INI. The calls into the VMM are the thunks of vxd_plat31.asm;
 * this file names none, so that its host test drives it with stand-ins.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_plat31.h"
#include "vxd_ini31.h"

/* Get_VMM_Version gives AH.AL: 3.00 to 3.FF is VMM 3.x (Windows 3.0, 3.1 and
 * Windows for Workgroups 3.11), 4.00 and above Windows 95's. Anything else
 * is none, and stage 2 is not started. */
ULONG WkPlat31Choose(ULONG version)
{
    version &= 0xFFFF;
    if (version >= 0x0400) return WK_PLATFORM_95;
    if (version >= 0x0300) return WK_PLATFORM_3X;
    return WK_PLATFORM_NONE;
}

/* Get_Next_Profile_String finds the next entry with a name already known
 * (record 0009, section 3.4), so every line of the section is an Entry. */
ULONG WkPlat31ReadSettings(WK_PROFILE_FIRST first, WK_PROFILE_NEXT next, PULONG refused)
{
    ULONG taken = 0, lines = 0;
    PCSTR value = first(WK_PLAT31_SECTION, WK_PLAT31_KEY);
    *refused = 0;
    while (value && lines < WK_PLAT31_LINES) {
        ++lines;
        if (WkIni31AddLine(value)) {
            ++taken;
        } else {
            ++*refused;
            WkPlatDebug("WINWDM: a [WINWDM] Entry line was not taken: ");
            WkPlatDebug(value);
            WkPlatDebug("\r\n");
        }
        value = next(value, WK_PLAT31_KEY);
    }
    if (value) WkPlatDebug("WINWDM: [WINWDM] has more Entry lines than are read\r\n");
    return taken;
}
