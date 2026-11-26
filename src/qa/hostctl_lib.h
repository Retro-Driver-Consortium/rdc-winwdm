/* hostctl_lib.h - what HOSTCTL install does to place a library the installed
 * driver imports (design record 0033, section 3.9, question 327): the
 * import scan of a PE image and the no-replace placement of the library in
 * System32\Drivers. Both are plain C over a buffer and a table of file
 * operations, so that the host test qa/hostctl_test.c runs them on a fake
 * disk and HOSTCTL.EXE runs them on the real one.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_HOSTCTL_LIB_H
#define WK_HOSTCTL_LIB_H

#include <string.h>

/* The library placed when a driver imports it. */
#define HC_STREAM_NAME "STREAM.SYS"

static unsigned long hcU32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static unsigned hcU16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int hcLower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

/* The file offset of a relative virtual address and how many bytes of the
 * file follow it inside the same section's mapped raw data (the smaller of
 * the section's virtual size, where it has one, and its raw size, and what
 * the file holds). ~0 when no section holds the address. */
static unsigned long hcMap(const unsigned char *image, unsigned long size, unsigned long sections,
                           unsigned count, unsigned long rva, unsigned long *avail)
{
    unsigned i;
    for (i = 0; i < count; ++i) {
        const unsigned char *s;
        unsigned long start, span, raw, rawSize;
        if (sections > size || size - sections < (unsigned long)(i + 1) * 40) break;
        s = image + sections + (unsigned long)i * 40;
        start = hcU32(s + 12);
        rawSize = hcU32(s + 16);
        raw = hcU32(s + 20);
        span = hcU32(s + 8);
        if (!span || span > rawSize) span = rawSize;
        if (raw > size) continue;
        if (size - raw < span) span = size - raw;
        if (rva >= start && rva - start < span) {
            *avail = span - (rva - start);
            return raw + (rva - start);
        }
    }
    return ~0UL;
}

/* Whether a PE32 image (a file read whole) imports the module NAME, compared
 * without regard to case: 1 when it does, 0 when it does not, -1 when the
 * image is not a PE32 file or its tables run past what a section maps. The
 * descriptors read are those the directory's size holds, each whole inside
 * one section's data, and a name must end inside its section's data. */
static int HcImportsModule(const unsigned char *image, unsigned long size, const char *name)
{
    unsigned long pe, opt, sections, dir, dirSize, n;
    unsigned count, optSize;
    if (size < 0x40 || image[0] != 'M' || image[1] != 'Z') return -1;
    pe = hcU32(image + 0x3C);
    if (pe > size || size - pe < 24 || memcmp(image + pe, "PE\0\0", 4)) return -1;
    count = hcU16(image + pe + 6);
    optSize = hcU16(image + pe + 20);
    opt = pe + 24;
    if (optSize < 112 || size - opt < optSize || hcU16(image + opt) != 0x10B) return -1;
    if (hcU32(image + opt + 92) < 2) return 0;              /* no import directory entry */
    dir = hcU32(image + opt + 104);
    dirSize = hcU32(image + opt + 108);
    if (!dir || !dirSize) return 0;
    sections = opt + optSize;
    for (n = 0; (n + 1) * 20 <= dirSize; ++n) {
        const unsigned char *d;
        unsigned long at, room, i, offset;
        int same = 1;
        if (n >= 1024 || dir + n * 20 < dir) return -1;
        offset = hcMap(image, size, sections, count, dir + n * 20, &room);
        if (offset == ~0UL || room < 20) return -1;
        d = image + offset;
        if (!hcU32(d + 12)) return 0;                        /* the terminating descriptor */
        at = hcMap(image, size, sections, count, hcU32(d + 12), &room);
        if (at == ~0UL) return -1;
        for (i = 0; ; ++i) {
            int a, b;
            if (i >= room) return -1;                        /* the name does not end inside its section */
            a = hcLower(image[at + i]);
            b = hcLower((unsigned char)name[i]);
            if (a != b) same = 0;
            if (!a || !b) break;
        }
        if (same) return 1;
    }
    return 0;                                               /* the directory ended with no terminator */
}

/* The file operations of HcPlaceLibrary. makeTemp creates an empty file with
 * a name nothing else has, in FOLDER, and writes its path to OUT (HC_PATH_CAP
 * bytes), as GetTempFileName does; moveNew moves FROM to TO and fails when
 * TO exists, as MoveFile does; copy makes TO from FROM, replacing a file
 * already named so. */
typedef struct {
    void *context;
    int (*makeTemp)(void *context, const char *folder, char *out);
    int (*exists)(void *context, const char *path);
    int (*copy)(void *context, const char *from, const char *to);
    int (*moveNew)(void *context, const char *from, const char *to);
    void (*remove)(void *context, const char *path);
} HcFiles;

#define HC_PLACED 1          /* the library was put in the drivers folder */
#define HC_PRESENT 0         /* a file of that name was already there and is left as it is */
#define HC_NO_SOURCE 2       /* none is there and the folder of HOSTCTL has none to put */
#define HC_FAILED 3          /* the copy or the move failed; nothing of the library is left */

#define HC_PATH_CAP 520

/* FOLDER, a backslash and NAME in OUT; 0 when it does not fit. */
static int hcJoin(char *out, const char *folder, const char *name)
{
    size_t a = strlen(folder), b = strlen(name);
    if (a + b + 2 > HC_PATH_CAP) return 0;
    memcpy(out, folder, a);
    out[a] = '\\';
    memcpy(out + a + 1, name, b + 1);
    return 1;
}

/* Places NAME (e.g. "STREAM.SYS") from SOURCE_DIR in DRIVERS unless the
 * drivers folder holds that name. A file there is never replaced, not even
 * one that appears while this runs: the copy is staged in a temporary file
 * this call made and owns, its name given by nothing else, and moved by a
 * move that does not replace; a failed move leaves the file that won. Only
 * that temporary file is ever copied over or removed, so two runs at once,
 * or a file of any name already in the folder, are never disturbed. Both
 * folders are given with no trailing backslash. */
static int HcPlaceLibrary(const HcFiles *files, const char *drivers, const char *sourceDir, const char *name)
{
    char dest[HC_PATH_CAP], tmp[HC_PATH_CAP], from[HC_PATH_CAP];
    if (!hcJoin(dest, drivers, name) || !hcJoin(from, sourceDir, name)) return HC_FAILED;
    if (files->exists(files->context, dest)) return HC_PRESENT;
    if (!files->exists(files->context, from)) return HC_NO_SOURCE;
    if (!files->makeTemp(files->context, drivers, tmp)) return HC_FAILED;
    if (!files->copy(files->context, from, tmp)) {
        files->remove(files->context, tmp);
        return HC_FAILED;
    }
    if (!files->moveNew(files->context, tmp, dest)) {
        files->remove(files->context, tmp);
        return files->exists(files->context, dest) ? HC_PRESENT : HC_FAILED;
    }
    return HC_PLACED;
}

#endif
