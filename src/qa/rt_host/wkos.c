/* wkos.c - the platform file handles of the run time (src/rt/wkrt.h, WkOs*)
 * over POSIX, for its host build under make check (qa/rt_host/names.h).
 * Written for this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"
#undef remove
#undef rename
#include <fcntl.h>
#include <unistd.h>

int rename(const char *from, const char *to);   /* the host's <stdio.h>, whose FILE is not the run time's */

long WkOsOpen(const char *path, int write)
{
    int fd = write ? open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644) : open(path, O_RDONLY);
    return fd < 0 ? -1 : (long)fd;
}

long WkOsRead(long handle, void *data, unsigned count)
{
    ssize_t got = read((int)handle, data, count);
    return got < 0 ? -1 : (long)got;
}

long WkOsWrite(long handle, const void *data, unsigned count)
{
    ssize_t put = write((int)handle, data, count);
    return put < 0 ? -1 : (long)put;
}

long WkOsSeek(long handle, long offset, int whence)
{
    off_t at = lseek((int)handle, offset, whence == SEEK_END ? 2 : whence == SEEK_CUR ? 1 : 0);
    return at < 0 ? -1 : (long)at;
}

int WkOsClose(long handle)
{
    return close((int)handle) ? -1 : 0;
}

long WkOsStandard(int which)
{
    return which == 2 ? 2 : 1;
}

int wk_remove(const char *path)
{
    return unlink(path) ? -1 : 0;
}

int wk_rename(const char *from, const char *to)
{
    return rename(from, to) ? -1 : 0;
}
