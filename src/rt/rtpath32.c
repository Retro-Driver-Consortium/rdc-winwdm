/* rtpath32.c - the file and folder names of WINWDM's Win32 programs:
 * remove, access, mkdir, rmdir, chdir and _dos_getfileattr, over KERNEL32 (design record 0023).
 * Written for this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

int remove(const char *path) { return DeleteFileA(path) ? 0 : -1; }
int access(const char *path, int mode) { (void)mode; return GetFileAttributesA(path) == 0xFFFFFFFFUL ? -1 : 0; }
int mkdir(const char *path) { return CreateDirectoryA(path, NULL) ? 0 : -1; }
int rmdir(const char *path) { return RemoveDirectoryA(path) ? 0 : -1; }
int chdir(const char *path) { return SetCurrentDirectoryA(path) ? 0 : -1; }

unsigned _dos_getfileattr(const char *path, unsigned *attrib)
{
    DWORD a = GetFileAttributesA(path);
    if (a == 0xFFFFFFFFUL) return (unsigned)GetLastError();
    *attrib = (unsigned)(a & 0x3F);
    return 0;
}
