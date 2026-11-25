/* rtfind32.c - the folder search of WINWDM's Win32 programs
 * (_dos_findfirst, _dos_findnext, _dos_findclose), over KERNEL32 (design record 0023).
 * Written for this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

/* As MS-DOS searches: a hidden, system or folder entry is found only when
 * the search asks for it. */
static unsigned take(struct find_t *item, unsigned want, WIN32_FIND_DATAA *d)
{
    HANDLE h = (HANDLE)item->handle;
    for (;;) {
        DWORD a = d->dwFileAttributes & 0x3F;
        if (!(a & (_A_HIDDEN | _A_SYSTEM | _A_SUBDIR) & ~want)) {
            unsigned i;
            item->attrib = (unsigned)a;
            for (i = 0; i < sizeof(item->name) - 1 && d->cFileName[i]; ++i) item->name[i] = d->cFileName[i];
            item->name[i] = 0;
            return 0;
        }
        if (!FindNextFileA(h, d)) return (unsigned)GetLastError();
    }
}

unsigned _dos_findfirst(const char *pattern, unsigned attrib, struct find_t *item)
{
    WIN32_FIND_DATAA d;
    unsigned error;
    HANDLE h = FindFirstFileA(pattern, &d);
    if (h == INVALID_HANDLE_VALUE) { item->handle = NULL; return (unsigned)GetLastError(); }
    item->handle = h;
    item->want = attrib;
    error = take(item, attrib, &d);
    if (error) { FindClose(h); item->handle = NULL; }
    return error;
}

unsigned _dos_findnext(struct find_t *item)
{
    WIN32_FIND_DATAA d;
    if (!item->handle) return ERROR_NO_MORE_FILES;
    if (!FindNextFileA((HANDLE)item->handle, &d)) return (unsigned)GetLastError();
    return take(item, item->want, &d);
}

unsigned _dos_findclose(struct find_t *item)
{
    if (item->handle) FindClose((HANDLE)item->handle);
    item->handle = NULL;
    return 0;
}
