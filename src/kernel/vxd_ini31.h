/*
 * The settings of the Windows 3.x platform (design record 0009, section
 * 3.4): the Entry lines of a SYSTEM.INI section, read at Device_Init, as a
 * registry in memory that the platform's WkPlatReg* functions serve.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_INI31_H
#define WINWDM_VXD_INI31_H

#include "vxd_host.h"

#define WK_INI31_TYPE_SZ     1UL       /* REG_SZ */
#define WK_INI31_TYPE_BINARY 3UL       /* REG_BINARY */
#define WK_INI31_TYPE_DWORD  4UL       /* REG_DWORD */

/* One line's value (what follows "Entry="): "<key path>\<value name>=<type>:<data>",
 * the key path from HKEY_LOCAL_MACHINE. FALSE, with nothing changed, when it
 * does not parse or memory runs out; the caller logs it. */
BOOLEAN WkIni31AddLine(PCSTR line);

/* Everything freed, open handles included (System_Exit). */
VOID WkIni31Reset(VOID);

/* The WkPlatReg* functions over the settings, the same arguments and results. */
LONG WkIni31RegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result);
LONG WkIni31RegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result);
LONG WkIni31RegCloseKey(WK_HKEY key);
LONG WkIni31RegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes);
LONG WkIni31RegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes);
LONG WkIni31RegDeleteValue(WK_HKEY key, PCSTR name);
LONG WkIni31RegDeleteKey(WK_HKEY parent, PCSTR subkey);
LONG WkIni31RegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars);
LONG WkIni31RegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars,
    PULONG type, PVOID data, PULONG bytes);

#endif
