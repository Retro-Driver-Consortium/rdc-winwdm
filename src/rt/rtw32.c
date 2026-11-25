/* rtw32.c - the file handles under the streams of WINWDM's Win32
 * programs, over KERNEL32 (design record 0023).
 * Written for this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

long WkOsOpen(const char *path, int write)
{
    HANDLE h = write
        ? CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)
        : CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL, NULL);
    return h == INVALID_HANDLE_VALUE ? -1 : (long)h;
}

long WkOsRead(long handle, void *data, unsigned count)
{
    DWORD got = 0;
    return ReadFile((HANDLE)handle, data, count, &got, NULL) ? (long)got : -1;
}

long WkOsWrite(long handle, const void *data, unsigned count)
{
    DWORD put = 0;
    return WriteFile((HANDLE)handle, data, count, &put, NULL) ? (long)put : -1;
}

long WkOsSeek(long handle, long offset, int whence)
{
    DWORD at = SetFilePointer((HANDLE)handle, offset, NULL,
                              whence == SEEK_END ? FILE_END : whence == SEEK_CUR ? FILE_CURRENT : FILE_BEGIN);
    return at == 0xFFFFFFFFUL ? -1 : (long)at;
}

int WkOsClose(long handle)
{
    return CloseHandle((HANDLE)handle) ? 0 : -1;
}

long WkOsStandard(int which)
{
    return (long)GetStdHandle(which == 2 ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
}
