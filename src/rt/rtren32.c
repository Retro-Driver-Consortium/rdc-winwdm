/* rtren32.c - rename for WINWDM's Win32 programs, over KERNEL32 (design record 0023).
 * Written for this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

int rename(const char *from, const char *to) { return MoveFileA(from, to) ? 0 : -1; }
