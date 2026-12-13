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
/* The VMM's version as Get_VMM_Version gave it at that start (AH.AL), 0
 * before; Windows 95 is 4.00, Windows 98's CONFIGMG 4.10 (design record
 * 0038, section 3.1). */
ULONG WkPlat31VmmVersion(VOID);
BOOLEAN WkPlat31IsWindows95(VOID);

/* Stage 2's first step (Device_Init): Get_VMM_Version, the platform for it,
 * and on VMM 3.x the settings read from SYSTEM.INI. Asked once: a later call
 * returns the platform already chosen, a refused version staying refused,
 * and calls no service. */
ULONG WkPlat31Start(VOID);

/* System_Exit: the settings freed on VMM 3.x; the platform stays chosen. */
VOID WkPlat31Exit(VOID);

/* Get_Profile_String and Get_Next_Profile_String: the value, or NULL when
 * the carry is set. Initialisation services: Device_Init only. */
typedef PCSTR (WK_CDECL *WK_PROFILE_FIRST)(PCSTR section, PCSTR key);
typedef PCSTR (WK_CDECL *WK_PROFILE_NEXT)(PCSTR previous, PCSTR key);
PCSTR WK_CDECL WkVmm31ProfileFirst(PCSTR section, PCSTR key);
PCSTR WK_CDECL WkVmm31ProfileNext(PCSTR previous, PCSTR key);

/* The Entry lines of SYSTEM.INI's [WINWDM] section into the settings
 * (vxd_ini31.c); the lines taken, *refused the lines that did not parse,
 * each logged. At most WK_PLAT31_LINES lines are read. */
#define WK_PLAT31_SECTION "WINWDM"
#define WK_PLAT31_KEY     "Entry"
#define WK_PLAT31_LINES   4096UL
ULONG WkPlat31ReadSettings(WK_PROFILE_FIRST first, WK_PROFILE_NEXT next, PULONG refused);

/* The maximum reported level (record 0006, section 13), on both platforms:
 * [WINWDM] WdmMaxLevel= and NdisMaxLevel=, one value each (1.0, 1.05, 1.10, 1.20
 * and 5.0, 5.1, or the registry's number, 0x110). Read at Device_Init by
 * WkPlat31Start. A value that is no level of its kind, or above what is
 * implemented, is ignored and logged. Beside them the WDM 1.20 opt-in
 * (record 0042, section 3.1): WdmApproximate=1 opts in, no entry and 0 are
 * the default, any other text is ignored and logged; on Windows 3.x the
 * entry is ignored with a log line. */
#define WK_PLAT31_WDM_CAP_KEY  "WdmMaxLevel"
#define WK_PLAT31_NDIS_CAP_KEY "NdisMaxLevel"
#define WK_PLAT31_WDM_OPTIN_KEY "WdmApproximate"
VOID WkPlat31ReadCaps(WK_PROFILE_FIRST first);
/* The WDM level to report: WK_WDM_IMPLEMENTED, lowered by the setting. */
ULONG WkPlat31WdmLevel(VOID);
/* What the opt-in implements (record 0042, section 3.2), pure: the opted
 * constant with the option, WK_WDM_IMPLEMENTED without. */
ULONG WkPlat31WdmImplemented(ULONG option);
/* Whether [WINWDM] WdmApproximate=1 was read and taken (never on VMM 3.x). */
ULONG WkPlat31WdmOptedIn(VOID);
/* The approximation table the loader reads with the option alone (record
 * 0042, section 3.4), pure, as the host's WhLevelApproximateTable. */
const WK_EXPORT *WkPlat31ApproximateTable(BOOLEAN optedIn, const WK_EXPORT *table);
/* The NDIS setting as a level (0x500, 0x501), 0 when none or not a level. */
ULONG WkPlat31NdisCap(VOID);
/* For the Win95 loader: the parsed SYSTEM.INI cap and the override captured
 * after native registry verification. The cap survives a registry fault. */
VOID WkPlat95BootNdisLevels(PULONG cap, PULONG ignore);
BOOLEAN WkPlat95BootNdis6Disabled(VOID);
/* The NDIS setting where WKNDIS.SYS reads it, the value NdisMaxLevel of
 * HKLM\System\CurrentControlSet\Services\WinWdm, the key the loader gives
 * a library as its registry path: written (the registry of Windows 95, the
 * settings of Windows 3.x) when set, and a value left by an earlier start
 * taken away when not, so that SYSTEM.INI alone decides. Asked once, at the
 * first devnode or Init_Complete, when the registry is there. */
#define WK_PLAT31_HOST_KEY "System\\CurrentControlSet\\Services\\WinWdm"
VOID WkPlat31PublishCaps(VOID);

/* Nested execution of MS-DOS in the System VM (record 0009, section 3.5):
 * one int 21h with the client's AX, BX, CX, DX and DS as given, inside
 * Push_Client_State, Begin_Nest_V86_Exec, Exec_Int, End_Nest_Exec and
 * Pop_Client_State; the PSP's saved user stack kept as the Windows 3.0
 * DDK's PAGESWAP keeps it. AX, BX, CX and DX come back; the result is the
 * client's carry. vxd_plat31.asm. */
typedef struct {
    ULONG Eax, Ebx, Ecx, Edx;
    ULONG Ds;
} WK_DOS31;
ULONG WK_CDECL WkDos31Int21(WK_DOS31 *registers);

/* _Allocate_Global_V86_Data_Area (100A8h, Device_Init only): the linear
 * address of the area, 0 when none. vxd_plat31.asm. */
ULONG_PTR WK_CDECL WkVmm31GlobalV86(ULONG bytes, ULONG flags);
#define WK_GVDA_PARA_ALIGN 0x00000004UL   /* GVDAParaAlign, VMM.INC */
#define WK_GVDA_ZERO_INIT  0x00000200UL   /* GVDAZeroInit, VMM.INC */

/* The V86 area of the reads: a block of data, then the path. */
#define WK_DOS31_BLOCK 2048UL
#define WK_DOS31_PATH  256UL
#define WK_DOS31_AREA  (WK_DOS31_BLOCK + WK_DOS31_PATH)

/* A whole file through MS-DOS (int 21h 3Dh, 42h, 3Fh, 3Eh) into the pool:
 * *bytes and *size, or FALSE with nothing allocated and the file closed.
 * At Init_Complete only, on VMM 3.x, with the area of Device_Init. */
BOOLEAN WkPlat31ReadFile(PCSTR path, PUCHAR *bytes, PULONG size);

/* VPICD 3.x calls its handler with the IRQ handle in EAX and no reference
 * data; this thunk passes the handle to WkIrqDispatchByHandle. */
extern char WkVpicdHardwareThunk31[];
int WK_CDECL WkIrqDispatchByHandle(unsigned long handle);

#endif
