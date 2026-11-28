/* Windows 95's optional boot-level handoff (record 0006, section 13.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_LIBINIT_H
#define WINWDM_VXD_LIBINIT_H

#include "vxd_plat31.h"
#include "vxd_modlib.h"

typedef NTSTATUS (NTAPI *DLL_INITIALIZE)(PUNICODE_STRING);
typedef void *(*WK_LIB_EXPORT_LOOKUP)(const unsigned char *, unsigned long,
    const char *, unsigned, int, int *);

static __inline NTSTATUS WkLibInitialize(const WK_LIBRARY *library, DLL_INITIALIZE initialize,
    PUNICODE_STRING path, WK_LIB_EXPORT_LOOKUP lookup)
{
    if (WkPlatKind() == WK_PLATFORM_95 && WkLibSameName(library->Name, "wkndis.sys")) {
        int forwarded;
        typedef VOID (NTAPI *SET_BOOT_LEVELS)(ULONG, ULONG);
        SET_BOOT_LEVELS setLevels = (SET_BOOT_LEVELS)
            lookup(library->Base, library->Size, "WkNdisSetBootLevels", 0, 0, &forwarded);
        if (setLevels) {
            ULONG cap, ignore;
            WkPlat95BootNdisLevels(&cap, &ignore);
            setLevels(cap, ignore);
        }
    }
    return initialize(path);
}

#endif
