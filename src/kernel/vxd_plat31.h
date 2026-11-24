/*
 * The Windows 3.x platform of the VMM backend (design record 0009, sections
 * 3.1 and 3.2): which platform runs, the settings read from SYSTEM.INI, and
 * the interrupt handler's way to its line without VPICD's reference data.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_PLAT31_H
#define WINWDM_VXD_PLAT31_H

#include "vxd_host.h"

#define WK_PLATFORM_NONE 0UL           /* stage 2 not started */
#define WK_PLATFORM_95   1UL           /* VMM 4.00 and above */
#define WK_PLATFORM_3X   2UL           /* VMM 3.00 to 3.FF */

/* The platform for a Get_Vmm_Version answer (AH.AL). */
ULONG WkPlat31Choose(ULONG version);

/* The platform chosen at stage 2's start; WK_PLATFORM_NONE before, and
 * after a version that is neither. */
ULONG WkPlatKind(VOID);

/* Stage 2's first step (Device_Init): Get_VMM_Version, the platform for it,
 * and on VMM 3.x the settings read from SYSTEM.INI. Asked once: a later call
 * returns the platform already chosen, a refused version staying refused,
 * and calls no service. */
ULONG WkPlat31Start(VOID);

/* System_Exit: the settings freed on VMM 3.x; the platform stays chosen. */
VOID WkPlat31Exit(VOID);

/* Get_Profile_String and Get_Next_Profile_String: the value, or NULL when
 * the carry is set. Initialisation services: Device_Init only. */
typedef PCSTR (*WK_PROFILE_FIRST)(PCSTR section, PCSTR key);
typedef PCSTR (*WK_PROFILE_NEXT)(PCSTR previous, PCSTR key);
PCSTR WkVmm31ProfileFirst(PCSTR section, PCSTR key);
PCSTR WkVmm31ProfileNext(PCSTR previous, PCSTR key);

/* The Entry lines of SYSTEM.INI's [WINWDM] section into the settings
 * (vxd_ini31.c); the lines taken, *refused the lines that did not parse,
 * each logged. At most WK_PLAT31_LINES lines are read. */
#define WK_PLAT31_SECTION "WINWDM"
#define WK_PLAT31_KEY     "Entry"
#define WK_PLAT31_LINES   4096UL
ULONG WkPlat31ReadSettings(WK_PROFILE_FIRST first, WK_PROFILE_NEXT next, PULONG refused);

/* VPICD 3.x calls its handler with the IRQ handle in EAX and no reference
 * data; this thunk passes the handle to WkIrqDispatchByHandle. */
extern char WkVpicdHardwareThunk31[];
int WkIrqDispatchByHandle(unsigned long handle);

#endif
