/* The ntoskrnl.exe names the NDIS 5.1 loader stubs answer themselves
 * (design record 0044, sections 3.2.1 and 3.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN51FMT_H
#define WINWDM_WKN51FMT_H
#include <stdarg.h>
#include "../kernel/wkcc.h"

#if defined(_MSC_VER)
typedef unsigned int WK51_SIZE;
#else
typedef __SIZE_TYPE__ WK51_SIZE;
#endif

/* ntoskrnl.exe!_vsnwprintf: cdecl, (wchar_t *, size_t, const wchar_t *, va_list). */
int WK_CDECL Wk51Vsnwprintf(unsigned short *out, WK51_SIZE count, const unsigned short *f, va_list args);
#endif
