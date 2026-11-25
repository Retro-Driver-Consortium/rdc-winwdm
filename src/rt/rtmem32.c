/* rtmem32.c - malloc and free for WINWDM's Win32 programs (design record 0023).
 * Written for this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

/* The heap of the Win32 programs that ask for one (HOSTCTL.EXE, LOADTEST.EXE,
 * WAVETEST.EXE and the console start-up's argument vector): a few large
 * blocks, each its own VirtualAlloc, the call Open Watcom's run time made
 * for its heap, so that no new import is asked of NT 3.1. */
void *malloc(size_t n)
{
    return VirtualAlloc(NULL, n ? n : 1, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

void free(void *p)
{
    if (p) VirtualFree(p, 0, MEM_RELEASE);
}
