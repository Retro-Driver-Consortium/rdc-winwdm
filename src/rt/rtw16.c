/* rtw16.c - files and folders for WINWDM's Win16 programs, through MS-DOS
 * (rtint16.asm), as the run time they replace reached them (design record
 * 0023, section 3). Written for this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"

typedef struct { unsigned ax, bx, cx, dx, si, di, ds, es, flags; } WKREGS;
extern int __cdecl WkInt21(WKREGS far *r);

typedef union { const void far *p; struct { unsigned offset, segment; } w; } FARPTR;

/* Registers with DS and ES both the given pointer's segment (a valid
 * selector, as a protected-mode segment register must hold) and DX its
 * offset. */
static void with(WKREGS *r, unsigned ax, const void far *p)
{
    FARPTR f;
    f.p = p;
    memset(r, 0, sizeof(*r));
    r->ax = ax; r->dx = f.w.offset; r->ds = r->es = f.w.segment;
}

static int call(unsigned ax, const char *path)
{
    WKREGS r;
    with(&r, ax, path);
    return WkInt21(&r) ? -1 : 0;
}

long WkOsOpen(const char *path, int write)
{
    WKREGS r;
    with(&r, write ? 0x3C00 : 0x3D00, path);   /* create, normal attributes; or open for reading */
    return WkInt21(&r) ? -1 : (long)r.ax;
}

static long transfer(unsigned ah, long handle, const void *data, unsigned count)
{
    WKREGS r;
    with(&r, ah << 8, data);
    r.bx = (unsigned)handle; r.cx = count;
    return WkInt21(&r) ? -1 : (long)r.ax;
}

long WkOsRead(long handle, void *data, unsigned count) { return transfer(0x3F, handle, data, count); }
long WkOsWrite(long handle, const void *data, unsigned count) { return transfer(0x40, handle, data, count); }

long WkOsSeek(long handle, long offset, int whence)
{
    WKREGS r;
    FARPTR f;
    union { long l; struct { unsigned low, high; } w; } v;
    f.p = &r;
    memset(&r, 0, sizeof(r));
    v.l = offset;
    r.ax = 0x4200 | (unsigned)whence; r.bx = (unsigned)handle;
    r.cx = v.w.high; r.dx = v.w.low; r.ds = r.es = f.w.segment;
    if (WkInt21(&r)) return -1;
    v.w.low = r.ax; v.w.high = r.dx;
    return v.l;
}

int WkOsClose(long handle)
{
    WKREGS r;
    with(&r, 0x3E00, &r);
    r.dx = 0; r.bx = (unsigned)handle;
    return WkInt21(&r) ? -1 : 0;
}

int remove(const char *path) { return call(0x4100, path); }
int mkdir(const char *path) { return call(0x3900, path); }
int rmdir(const char *path) { return call(0x3A00, path); }
int chdir(const char *path) { return call(0x3B00, path); }
int access(const char *path, int mode) { (void)mode; return call(0x4300, path); }

int rename(const char *from, const char *to)
{
    WKREGS r;
    FARPTR f;
    with(&r, 0x5600, from);
    f.p = to;
    r.es = f.w.segment; r.di = f.w.offset;
    return WkInt21(&r) ? -1 : 0;
}

unsigned _dos_getfileattr(const char *path, unsigned *attrib)
{
    WKREGS r;
    with(&r, 0x4300, path);
    if (WkInt21(&r)) return r.ax;
    *attrib = r.cx;
    return 0;
}

/* MS-DOS searches into the disk transfer area; the item is used as one,
 * and the area the program had is put back after each call. */
static unsigned search(unsigned ax, const char *pattern, unsigned attrib, struct find_t *item)
{
    WKREGS r, old;
    unsigned error = 0;
    FARPTR f;
    memset(&old, 0, sizeof(old));
    with(&old, 0x2F00, item);
    WkInt21(&old);                  /* ES:BX: the current area */
    with(&r, 0x1A00, item);
    WkInt21(&r);
    if (pattern) with(&r, ax, pattern); else with(&r, ax, item);
    r.cx = attrib;
    if (WkInt21(&r)) error = r.ax;
    f.p = item;
    memset(&r, 0, sizeof(r));
    r.ax = 0x1A00; r.dx = old.bx; r.ds = old.es; r.es = f.w.segment;
    WkInt21(&r);
    return error;
}

unsigned _dos_findfirst(const char *pattern, unsigned attrib, struct find_t *item)
{
    return search(0x4E00, pattern, attrib, item);
}

unsigned _dos_findnext(struct find_t *item)
{
    return search(0x4F00, NULL, 0, item);
}

unsigned _dos_findclose(struct find_t *item)
{
    (void)item;
    return 0;
}
