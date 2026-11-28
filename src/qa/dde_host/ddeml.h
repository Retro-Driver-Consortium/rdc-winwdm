/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_DDE_HOST_H
#define WK_DDE_HOST_H

#include <stdint.h>

typedef int BOOL;
typedef uint32_t DWORD;
typedef unsigned int UINT, WPARAM;
typedef uintptr_t ULONG_PTR;
typedef long LPARAM, LRESULT;
typedef void *HWND, *HCONV, *HSZ, *HDDEDATA;
typedef unsigned char *LPBYTE;

#define CALLBACK
#define TRUE 1
#define FALSE 0
#define APPCMD_CLIENTONLY 0x10
#define CP_WINANSI 1004
#define XTYP_EXECUTE 0x4050
#define DMLERR_NO_ERROR 0
#define DMLERR_EXECACKTIMEOUT 0x4005
#define DMLERR_NOTPROCESSED 0x4009
#define DMLERR_NO_CONV_ESTABLISHED 0x400a

#endif
