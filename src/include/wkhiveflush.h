/* wkhiveflush.h: the one registry commit for programs that run on NT.
 *
 * On NT 3.1 to 4.0 a hive that grew has its new length on the disk only once
 * the file system writes the file's record, seconds later when left to itself,
 * and the OS loader reads the volume without its log: until then a power cut
 * leaves SYSTEM and SYSTEM.ALT cut short and Windows does not start. So
 * Windows' volume is flushed right after the key, and before it too, so that a
 * length the files already have is on the disk before their contents are
 * written (design record 0177). A volume that cannot be opened or flushed (no
 * right to it, for one) fails nothing.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKHIVEFLUSH_H
#define WKHIVEFLUSH_H

#ifdef _WIN32   /* host tests bring their own registry */
#include <windows.h>
#include <string.h>
#endif

/* NT 3.1 to 4.0 only; elsewhere it does nothing. Most callers have no use for
 * the answer, the error of a volume that was not flushed. FlushFileBuffers is looked
 * up by name, so that no program's imports grow by it. */
static __inline LONG WkFlushHiveVolume(void)
{
#ifdef _WIN32
    LONG result = ERROR_SUCCESS;
    char volume[MAX_PATH];
    typedef BOOL (WINAPI *WK_FLUSH_FILE)(HANDLE);
    WK_FLUSH_FILE flush;
    DWORD version = GetVersion();
    UINT n;
    HANDLE h;

    if (!(version & 0x80000000UL) && (version & 0xffUL) < 5) {
        result = ERROR_INVALID_DRIVE;
        n = GetWindowsDirectoryA(volume + 4, sizeof(volume) - 4);
        if (n && n < sizeof(volume) - 4 && volume[5] == ':') {
            memcpy(volume, "\\\\.\\", 4);
            volume[6] = 0;
            h = CreateFileA(volume, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_EXISTING, 0, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                flush = (WK_FLUSH_FILE)(void (*)(void))GetProcAddress(GetModuleHandleA("KERNEL32.DLL"),
                                                                       "FlushFileBuffers");
                result = flush && flush(h) ? ERROR_SUCCESS : ERROR_WRITE_FAULT;
                CloseHandle(h);
            } else
                result = GetLastError();
        }
    }
    return result;
#else
    return 0;
#endif
}

static __inline LONG WkRegFlushKey(HKEY key)
{
    LONG result;

    WkFlushHiveVolume();
    result = RegFlushKey(key);
    if (result == ERROR_SUCCESS)
        WkFlushHiveVolume();
    return result;
}

#ifdef _WIN32
/* The whole SYSTEM hive: after a service is made, whose key the Service Control
 * Manager writes, and at the end of a program with many writes. SOFTWARE too,
 * which holds the WinMM registrations ([Drivers32]). Answers the first error,
 * for a caller that must not say "done" before it is (record 0197). */
static __inline LONG WkCommitSystemHive(void)
{
    static const char *const hives[2] = { "System", "Software" };
    DWORD version = GetVersion();
    HKEY key;
    LONG result, first = ERROR_SUCCESS;
    int i;

    if ((version & 0x80000000UL) || (version & 0xffUL) >= 5)
        return ERROR_SUCCESS;
    WkFlushHiveVolume();
    for (i = 0; i < 2; ++i) {
        result = RegOpenKeyExA(HKEY_LOCAL_MACHINE, hives[i], 0, KEY_QUERY_VALUE, &key);
        if (result == ERROR_SUCCESS) {
            result = RegFlushKey(key);
            RegCloseKey(key);
        }
        if (first == ERROR_SUCCESS)
            first = result;
        result = WkFlushHiveVolume();
        if (first == ERROR_SUCCESS)
            first = result;
    }
    return first;
}
#else
#define WkCommitSystemHive() ((void)0)
#endif

#endif
