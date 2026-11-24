/* WKLIBT.SYS, WKLIBU.SYS and WKLIBV.SYS: libraries on the VMM backend
 * (design record 0020, section 5). One source, three images:
 *
 *   WK_LIB_LIBRARY   WKLIBT.SYS, a library: its DllInitialize counts its
 *                    calls and notes whether the registry path it was given
 *                    has the 9x form (no \Registry prefix); WkltValue gives
 *                    both
 *   WK_LIB_USER 1    WKLIBU.SYS, a driver that imports WkltValue
 *   WK_LIB_USER 2    WKLIBV.SYS, the same, and WkltAbsent of WKLIBX.SYS, a
 *                    library that is not installed, so it is not started
 *
 * A driver prints the value through DbgPrint and fails DriverEntry with a
 * status that carries it, E00F0000h | value, so that stage 2's own line
 * "DriverEntry returned" shows it too; it keeps nothing. The value:
 * 100h times the DllInitialize calls, 1 for the 9x form, 10h always.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#ifdef WK_LIB_LIBRARY

static ULONG initializations, nineX;

__declspec(dllexport) NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path)
{
    ++initializations;
    nineX = path && path->Buffer && path->Length >= 2 && path->Buffer[0] != L'\\';
    DbgPrint("wklib library: DllInitialize\r\n");
    return STATUS_SUCCESS;
}

__declspec(dllexport) ULONG __cdecl WkltValue(VOID)
{
    return initializations * 0x100 + nineX + 0x10;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver; (void)path;
    return STATUS_SUCCESS;
}

#else

__declspec(dllimport) ULONG __cdecl WkltValue(VOID);
#if WK_LIB_USER == 2
__declspec(dllimport) ULONG __cdecl WkltAbsent(VOID);
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG value = WkltValue();
    (void)driver; (void)path;
#if WK_LIB_USER == 2
    value += WkltAbsent();
#endif
    DbgPrint("wklib driver: DriverEntry\r\n");
    return (NTSTATUS)(0xE00F0000UL | (value & 0xFFFF));
}

#endif
