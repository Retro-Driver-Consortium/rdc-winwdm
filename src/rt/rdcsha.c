/* rdcsha.c - RDCSHA.DLL, which DESKTOP Setup and its uninstaller carry and
 * call to take the SHA-256 of a file they hold open. In the script itself one
 * 64 KiB file takes seconds, and minutes on a slow computer. The DLL is not
 * installed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "rtsha256.h"

/* The most Setup asks about, as the script had it. */
#define RDCSHA_MOST 8388608UL

BOOL APIENTRY LibMain(HANDLE module, DWORD reason, LPVOID reserved)
{
    (void)module;
    (void)reason;
    (void)reserved;
    return TRUE;
}

/* The whole file of the handle, from its start: 1 and 64 upper-case hex
 * digits in hex (65 bytes), or 0 and "" when not every byte of it was read. */
int __stdcall RdcSha256Handle(HANDLE file, char *hex)
{
    static const char digits[] = "0123456789ABCDEF";
    unsigned char buffer[2048], digest[32];
    DWORD high = 0, size, done = 0, want, got;
    WK_SHA256 sha;
    unsigned i;

    hex[0] = 0;
    size = GetFileSize(file, &high);
    if (high || size > RDCSHA_MOST) return 0;
    if (SetFilePointer(file, 0, NULL, FILE_BEGIN) != 0) return 0;
    WkSha256Start(&sha);
    while (done < size) {
        want = size - done < sizeof(buffer) ? size - done : sizeof(buffer);
        if (!ReadFile(file, buffer, want, &got, NULL) || !got || got > want) return 0;
        WkSha256Add(&sha, buffer, got);
        done += got;
    }
    WkSha256End(&sha, digest);
    for (i = 0; i < 32; ++i) {
        hex[2 * i] = digits[digest[i] >> 4];
        hex[2 * i + 1] = digits[digest[i] & 15];
    }
    hex[64] = 0;
    return 1;
}
