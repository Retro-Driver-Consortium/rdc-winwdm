/* rtfd32.c - the Win32 descriptors, termination and single-character output
 * the supplicant adds to src/rt (design record 0036, sections 3.6 and 3.10):
 * open, close, fdopen and abort over KERNEL32's handles, and fputc and
 * putchar over the streams of rtfile.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <fcntl.h>
#include "wkrt.h"

static HANDLE handles[16];
extern FILE *WkStream(long handle, int write, int text);

int open(const char *path, int flags, ...)
{
    HANDLE h;
    int fd, writing = (flags & (O_WRONLY | O_RDWR)) != 0;
    DWORD creation = (flags & O_CREAT) ? ((flags & O_EXCL) ? CREATE_NEW :
                     (flags & O_TRUNC) ? CREATE_ALWAYS : OPEN_ALWAYS) :
                     (flags & O_TRUNC) ? TRUNCATE_EXISTING : OPEN_EXISTING;
    /* The runtime's streams are one-directional. */
    if (flags & O_RDWR) return -1;
    for (fd = 0; fd < 16 && handles[fd]; ++fd) ;
    if (fd == 16) return -1;
    h = CreateFileA(path, writing ? GENERIC_WRITE : GENERIC_READ,
                    FILE_SHARE_READ, NULL, creation, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    if (flags & O_APPEND) {
        SetLastError(0);
        if (SetFilePointer(h, 0, NULL, FILE_END) == INVALID_SET_FILE_POINTER && GetLastError()) {
            CloseHandle(h); return -1;
        }
    }
    handles[fd] = h;
    return fd;
}

int close(int fd)
{
    HANDLE h;
    if (fd < 0 || fd >= 16 || !handles[fd]) return -1;
    h = handles[fd]; handles[fd] = NULL;
    return CloseHandle(h) ? 0 : -1;
}

FILE *fdopen(int fd, const char *mode)
{
    FILE *f;
    int writing;
    if (fd < 0 || fd >= 16 || !handles[fd] || !mode ||
        (mode[0] != 'r' && mode[0] != 'w' && mode[0] != 'a') || strchr(mode, '+')) return NULL;
    writing = mode[0] != 'r';
    f = WkStream((long)handles[fd], writing, strchr(mode, 'b') == NULL);
    if (f) handles[fd] = NULL; /* fclose now owns the handle. */
    return f;
}

int fputc(int c, FILE *f)
{
    unsigned char ch = (unsigned char)c;
    return fwrite(&ch, 1, 1, f) == 1 ? ch : EOF;
}

int putchar(int c)
{
    return fputc(c, stdout);
}

void abort(void) { ExitProcess(3); }
