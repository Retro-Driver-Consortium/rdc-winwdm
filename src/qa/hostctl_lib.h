/* hostctl_lib.h - what HOSTCTL install does to place a library the installed
 * driver imports (design record 0033, section 3.9, question 327): the
 * import scan of a PE image and the no-replace placement of the library in
 * System32\Drivers. Both are plain C over a buffer and a table of file
 * operations, so that the host test qa/hostctl_test.c runs them on a fake
 * disk and HOSTCTL.EXE runs them on the real one. The adoption transactions
 * of record 0044 (the NDIS 5.1 stubs) and record 0039, section 3.2 (the WDM
 * 1.20 stubs) run over one core with testable registry and file operations,
 * and the WDM 1.20 setting's key choice (record 0042, section 4.1) is a pure
 * function of the major version.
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

static int hcSame(const char *a, const char *b)
{
    while (*a && hcLower(*a) == hcLower(*b)) { ++a; ++b; }
    return hcLower(*a) == hcLower(*b);
}

/* HOSTCTL wdm120's setting (record 0042, sections 4.1 and 4.7): on NT 3.1 to
 * 4.0 (major 3 and 4) the host's service key, on Windows 2000 (major 5 and
 * later) the kit's settings key, the one place the installers write on all
 * four systems. Returns 1 when the host IOCTL applies (the NT host) and 0
 * when it does not (2000, which has no WDMHOST to call); KEY receives the
 * key, given without a leading backslash. */
static int HcWdm120Key(unsigned major, const char **key)
{
    if (major >= 5) {
        *key = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
        return 0;
    }
    *key = "System\\CurrentControlSet\\Services\\WDMHOST";
    return 1;
}

/* HOSTCTL wdm120 placed: what the kit's record says it placed on Windows
 * 2000 (record 0039, section 3.2), for the uninstaller, whose own registry
 * reads cannot tell an absent value from one it may not read. Each read is
 * given as found: KEY 0 the key opened, 1 not there, -1 any other failure;
 * a value as 1 read (its type, size and number), 0 not there, -1 any other
 * failure. Exit 0: no record of the kit's (no key, or no Wdm120Supplement);
 * 100 + N: the record (Wdm120Supplement a REG_DWORD 2) and its count N of
 * WKW120.SYS, WKW120L.SYS, WKW120U.SYS and WKW120A.SYS moved (Wdm120Moved, a REG_DWORD 0
 * to 4); 2 anything else, which leaves the kit unable to tell its files. */
#define HC_PLACED_NONE 0
#define HC_PLACED_UNSURE 2
#define HC_PLACED_BASE 100
typedef struct { int found; unsigned long type, size, value; } HcDword;

static int HcWdm120Placed(int key, const HcDword *record, const HcDword *count)
{
    if (key == 1) return HC_PLACED_NONE;
    if (key != 0) return HC_PLACED_UNSURE;
    if (record->found == 0) return HC_PLACED_NONE;
    if (record->found != 1 || record->type != 4 || record->size != 4 || record->value != 2)
        return HC_PLACED_UNSURE;
    if (count->found != 1 || count->type != 4 || count->size != 4 || count->value > 4)
        return HC_PLACED_UNSURE;
    return HC_PLACED_BASE + (int)count->value;
}

/* The kit's mark for its WDM 1.20 stubs, the key Software\WdmKit\Wdm120Busy
 * in HKEY_LOCAL_MACHINE, outside the kit's key, held by the uninstaller from before its scan for an adopted
 * driver until the stubs are deleted, and by HOSTCTL wdm120 adopt through
 * its checks and its write: one of them at a time. Its take, from the
 * create of the key: 0 when this call made it (the caller holds the mark),
 * 1 when it was there already (another holds it), 2 when the create failed.
 * A key's create tells the two apart in one step, which a value's write
 * cannot. */
#define HC_MARK_MADE 0
#define HC_MARK_TAKEN 1
#define HC_MARK_FAILED 2
static int HcWdm120Mark(int created, int existed)
{
    if (created) return HC_MARK_MADE;
    if (existed) return HC_MARK_TAKEN;
    return HC_MARK_FAILED;
}

/* The byte a PE32 image has at a relative virtual address once loaded, as the
 * loader maps it: a section covers its virtual size (its raw size when that
 * is zero); the first raw-size bytes of it come from the file and the rest,
 * where the virtual size is the larger, is zero. 1 with the byte in OUT;
 * 0 when no section covers the address or the file is cut short of the bytes
 * the section takes from it. */
static int hcByte(const unsigned char *image, unsigned long size, unsigned long sections,
                  unsigned count, unsigned long rva, unsigned *out)
{
    unsigned i;
    for (i = 0; i < count; ++i) {
        const unsigned char *s;
        unsigned long start, extent, backed, raw, inside;
        if (sections > size || size - sections < (unsigned long)(i + 1) * 40) return 0;
        s = image + sections + (unsigned long)i * 40;
        start = hcU32(s + 12);
        extent = hcU32(s + 8);
        backed = hcU32(s + 16);
        raw = hcU32(s + 20);
        if (!extent) extent = backed;
        if (backed > extent) backed = extent;
        if (rva < start || rva - start >= extent) continue;
        inside = rva - start;
        if (!backed) { *out = 0; return 1; }
        if (raw >= size || size - raw < backed) return 0;    /* the file ends inside the raw data */
        *out = inside < backed ? image[raw + inside] : 0;
        return 1;
    }
    return 0;
}

/* Whether a PE32 image (a file read whole) imports the module NAME, compared
 * without regard to case: 1 when it does, 0 when it does not, -1 when the
 * image is not a PE32 file or its tables run past what the loader maps or
 * what the file holds. The descriptors read are those the directory's size
 * holds, and a name must end inside the mapped image. */
static int HcImportsModule(const unsigned char *image, unsigned long size, const char *name)
{
    unsigned long pe, opt, sections, dir, dirSize, n;
    unsigned count, optSize;
    int found = 0;
    if (size < 0x40 || image[0] != 'M' || image[1] != 'Z') return -1;
    pe = hcU32(image + 0x3C);
    if (pe > size || size - pe < 24 || memcmp(image + pe, "PE\0\0", 4)) return -1;
    count = hcU16(image + pe + 6);
    if (count > 96) return -1;                              /* the most a Windows image has; bounds the scan */
    optSize = hcU16(image + pe + 20);
    opt = pe + 24;
    if (optSize < 112 || size - opt < optSize || hcU16(image + opt) != 0x10B) return -1;
    if (hcU32(image + opt + 92) < 2) return 0;              /* no import directory entry */
    dir = hcU32(image + opt + 104);
    dirSize = hcU32(image + opt + 108);
    if (!dir || !dirSize) return 0;
    sections = opt + optSize;
    for (n = 0; (n + 1) * 20 <= dirSize; ++n) {
        unsigned long nameRva = 0, i;
        unsigned c, k, nonzero = 0;
        int same = 1;
        if (n >= 1024 || dir > 0xFFFFFFFFUL - 20 - n * 20) return -1;
        for (k = 0; k < 20; ++k) {                           /* the whole descriptor must be mapped */
            if (!hcByte(image, size, sections, count, dir + n * 20 + k, &c)) return -1;
            nonzero |= c;
            if (k >= 12 && k < 16) nameRva |= (unsigned long)c << ((k - 12) * 8);
        }
        if (!nonzero) return found;                         /* the all-zero terminating descriptor */
        if (!nameRva) return -1;
        for (i = 0; ; ++i) {
            int a, b;
            if (i > 255 || nameRva > 0xFFFFFFFFUL - i || !hcByte(image, size, sections, count, nameRva + i, &c)) return -1;
            a = hcLower((int)c);
            b = hcLower((unsigned char)name[i]);
            if (a != b) same = 0;
            if (!a || !b) break;
        }
        if (same) found = 1;
    }
    return -1;                                              /* the directory ended with no terminator */
}

/* The imported module names of a PE32 image, walked with HcImportsModule's
 * bounds checks: VISIT(CONTEXT, NAME) is called once per imported module
 * name, lower-cased and NUL-ended in NAME (HC_IMPORT_CAP bytes). 1 when the
 * walk reached the all-zero terminating descriptor, 0 when the image is
 * valid but has no import directory, -1 when the image is not a PE32 file or
 * its tables run past what the loader maps or what the file holds. */
#define HC_IMPORT_CAP 256

static int HcWalkImports(const unsigned char *image, unsigned long size,
                         void (*visit)(void *context, const char *name), void *context)
{
    unsigned long pe, opt, sections, dir, dirSize, n;
    unsigned count, optSize;
    if (size < 0x40 || image[0] != 'M' || image[1] != 'Z') return -1;
    pe = hcU32(image + 0x3C);
    if (pe > size || size - pe < 24 || memcmp(image + pe, "PE\0\0", 4)) return -1;
    count = hcU16(image + pe + 6);
    if (count > 96) return -1;                              /* the most a Windows image has; bounds the scan */
    optSize = hcU16(image + pe + 20);
    opt = pe + 24;
    if (optSize < 112 || size - opt < optSize || hcU16(image + opt) != 0x10B) return -1;
    if (hcU32(image + opt + 92) < 2) return 0;              /* no import directory entry */
    dir = hcU32(image + opt + 104);
    dirSize = hcU32(image + opt + 108);
    if (!dir || !dirSize) return 0;
    sections = opt + optSize;
    for (n = 0; (n + 1) * 20 <= dirSize; ++n) {
        unsigned long nameRva = 0;
        unsigned c, k, nonzero = 0, i;
        char name[HC_IMPORT_CAP];
        if (n >= 1024 || dir > 0xFFFFFFFFUL - 20 - n * 20) return -1;
        for (k = 0; k < 20; ++k) {                           /* the whole descriptor must be mapped */
            if (!hcByte(image, size, sections, count, dir + n * 20 + k, &c)) return -1;
            nonzero |= c;
            if (k >= 12 && k < 16) nameRva |= (unsigned long)c << ((k - 12) * 8);
        }
        if (!nonzero) return 1;                              /* the all-zero terminating descriptor */
        if (!nameRva) return -1;
        for (i = 0; ; ++i) {
            if (i > 255 || nameRva > 0xFFFFFFFFUL - i ||
                !hcByte(image, size, sections, count, nameRva + i, &c)) return -1;
            if (!c) break;
            if (i + 1 >= HC_IMPORT_CAP) return -1;
            name[i] = (char)hcLower((int)c);
        }
        name[i] = 0;
        visit(context, name);
    }
    return -1;                                              /* the directory ended with no terminator */
}

/* The first imported module name not in the ALLOWED list (COUNT names,
 * compared without regard to case), into OUT (HC_IMPORT_CAP bytes,
 * lower-cased). 1 with OUT filled, 0 when every import is allowed or the
 * image imports none, -1 when the image cannot be read. */
typedef struct {
    const char *const *allowed;
    int count;
    char *out;
    int outCap;
    int found;
} HcForeign;

static void hcForeignVisit(void *context, const char *name)
{
    HcForeign *f = (HcForeign *)context;
    int i, n;
    if (f->found) return;
    for (i = 0; i < f->count; ++i)
        if (hcSame(f->allowed[i], name)) return;
    n = (int)strlen(name);
    if (n + 1 > f->outCap) n = f->outCap - 1;
    memcpy(f->out, name, (size_t)n);
    f->out[n] = 0;
    f->found = 1;
}

static int HcForeignImport(const unsigned char *image, unsigned long size,
                           const char *const *allowed, int count, char *out, int outCap)
{
    HcForeign f;
    int r;
    f.allowed = allowed;
    f.count = count;
    f.out = out;
    f.outCap = outCap;
    f.found = 0;
    out[0] = 0;
    r = HcWalkImports(image, size, hcForeignVisit, &f);
    if (r < 0) return -1;
    return f.found ? 1 : 0;
}

/* The file operations of HcPlaceLibrary. makeTemp creates an empty file with
 * a name nothing else has, in FOLDER, and writes its path to OUT (HC_PATH_CAP
 * bytes), as GetTempFileName does; moveNew moves FROM to TO and fails when
 * TO exists, as MoveFile does; copy makes TO from FROM, replacing a file
 * already named so and keeping the source's attributes, a read-only one
 * included; writable clears a read-only attribute, so that remove, which
 * deletes a file and answers whether it is gone, can delete a copy of a
 * read-only source. */
typedef struct {
    void *context;
    int (*makeTemp)(void *context, const char *folder, char *out);
    int (*exists)(void *context, const char *path);
    int (*copy)(void *context, const char *from, const char *to);
    int (*moveNew)(void *context, const char *from, const char *to);
    int (*writable)(void *context, const char *path);
    int (*remove)(void *context, const char *path);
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

/* Takes away a staging file this run made; 1 when it is gone. */
static int hcDiscard(const HcFiles *files, const char *path)
{
    files->writable(files->context, path);
    return files->remove(files->context, path) != 0;
}

/* Places NAME (e.g. "STREAM.SYS") from SOURCE_DIR in DRIVERS unless the
 * drivers folder holds that name. A file there is never replaced, not even
 * one that appears while this runs: the copy is staged in a temporary file
 * this call made and owns, its name given by nothing else, and moved by a
 * move that does not replace; a failed move leaves the file that won. Only
 * that temporary file is ever copied over or removed, so two runs at once,
 * or a file of any name already in the folder, are never disturbed. When a
 * staging file could not be removed its path is written to STRAY
 * (HC_PATH_CAP bytes), otherwise STRAY is empty; the result is as it would
 * be had it been removed. Both folders are given with no trailing
 * backslash. */
static int HcPlaceLibrary(const HcFiles *files, const char *drivers, const char *sourceDir,
                          const char *name, char *stray)
{
    char dest[HC_PATH_CAP], tmp[HC_PATH_CAP], from[HC_PATH_CAP];
    stray[0] = 0;
    if (!hcJoin(dest, drivers, name) || !hcJoin(from, sourceDir, name)) return HC_FAILED;
    if (files->exists(files->context, dest)) return HC_PRESENT;
    if (!files->exists(files->context, from)) return HC_NO_SOURCE;
    if (!files->makeTemp(files->context, drivers, tmp)) return HC_FAILED;
    if (!files->copy(files->context, from, tmp)) {
        if (!hcDiscard(files, tmp)) strcpy(stray, tmp);
        return HC_FAILED;
    }
    if (!files->moveNew(files->context, tmp, dest)) {
        if (!hcDiscard(files, tmp)) strcpy(stray, tmp);
        return files->exists(files->context, dest) ? HC_PRESENT : HC_FAILED;
    }
    return HC_PLACED;
}

/* The adoption transaction (record 0044, section 3.4). Read returns 1 for
 * present, 0 for absent, -1 for failure; write also removes absent values.
 * Keep exact bytes and types so undo and rollback do not rewrite the INF's
 * choice of ImagePath. Operations run with the service already open. */
#define HC_VALUE_CAP 1024
typedef struct {
    int present;
    unsigned long type, size;
    unsigned char data[HC_VALUE_CAP];
} HcValue;
typedef struct {
    void *context;
    int (*read)(void *, int, HcValue *);
    int (*write)(void *, int, const HcValue *);
    int (*imports)(void *, const char *, const char *); /* module: -1 unreadable, 0 no, 1 yes */
    int (*exists)(void *, const char *);
    /* The module rule (record 0039, section 3.2): the first imported module
     * outside the allowed set, into OUT (HC_IMPORT_CAP bytes); 1 found, 0
     * none, 2 KS imported with no foreign module, -1 unreadable. NULL when the scheme has no rule. */
    int (*foreign)(void *, const char *, char *out, int outCap);
} HcAdoption;

static int hcString(const HcValue *v)
{
    return v->present && (v->type == 1 || v->type == 2) && v->size > 1 &&
           v->size <= HC_VALUE_CAP && v->data[v->size - 1] == 0 &&
           strlen((const char *)v->data) == v->size - 1;
}

/* Only files in System32\Drivers can be loaded by the stub. Accept the
 * three INF path forms without silently adopting a different same-name file. */
static const char *hcDriverName(const char *path)
{
    static const char prefix[] = "System32\\Drivers\\";
    unsigned i;
    int rooted = 0;
    if (strlen(path) >= 12) {
        char root[13];
        memcpy(root, path, 12); root[12] = 0;
        if (hcSame(root, "\\SystemRoot\\")) { path += 12; rooted = 1; }
    }
    if (rooted || strchr(path, '\\')) {
        for (i = 0; prefix[i]; ++i)
            if (hcLower(path[i]) != hcLower(prefix[i])) return NULL;
        path += i;
    }
    if (!*path || !strcmp(path, ".") || !strcmp(path, "..") ||
        strchr(path, '\\') || strchr(path, '/') || strchr(path, ':') || strchr(path, '"')) return NULL;
    return path;
}

/* A buffer for the refusals that name a file or module; the core is not
 * reentrant, as HOSTCTL is single-threaded and its tests call it once at a
 * time. */
static char hcWhy[HC_VALUE_CAP];

static void hcWhy2(const char *a, const char *b)
{
    strcpy(hcWhy, a);
    strcat(hcWhy, b);
}

/* One loader-stub adoption: the value names and stubs a scheme shares and
 * the checks a record adds. The NDIS 5.1 scheme (record 0044, section 3.4)
 * sets only valueName, stubL, stubU and stubK; the WDM 1.20 scheme (record 0039,
 * section 3.2) adds the other scheme's stubs and values (a service already
 * adopted by either is refused), the supplement WKW120.SYS (which must be
 * present beside the chosen stub), checkStart (a boot-start service is
 * refused) and checkImports (the module rule of ops->foreign). */
typedef struct {
    const char *valueName[3];        /* ImagePath, saved ImagePath, image name */
    const char *stubL, *stubU, *stubK;   /* this scheme's stubs */
    const char *otherStubL, *otherStubU, *otherStubK;   /* the other scheme's stubs, or NULL */
    const char *otherSaved, *otherImage;   /* the other scheme's saved and image values, or NULL */
    const char *supplement;          /* the supplement the stubs import, or NULL */
    int checkStart;                  /* 1: read and check Start (0 boot start refused) */
    int checkImports;                /* 1: the module rule (ops->foreign) */
} HcAdopt;

/* 1 success, 0 refused/failed, -1 rollback failed. WHY is printable. */
static int HcAdoptCore(const HcAdoption *ops, const HcAdopt *d, const char *drivers,
                       int release, const char **why)
{
    HcValue before[3], after[3]; /* ImagePath, saved ImagePath, image name */
    HcValue start, other[2];
    int order[3], i, n = 0, usb = 0, wdf = 0, rollback = 1;
    const char *name, *stub = NULL, *avsStub = "WKW120A.SYS";
    char path[HC_PATH_CAP], module[HC_IMPORT_CAP];
    *why = "cannot read service values";
    memset(before, 0, sizeof(before));
    memset(&start, 0, sizeof(start));
    memset(other, 0, sizeof(other));
    for (i = 0; i < 3; ++i) {
        int r = ops->read(ops->context, i, &before[i]);
        if (r < 0) return 0;
        before[i].present = r;
    }
    memcpy(after, before, sizeof(after));
    if (release) {
        hcWhy2("no saved ", d->valueName[1]);
        *why = hcWhy;
        if (!before[1].present) return 0;
        *why = "saved ImagePath is not a string";
        if (!hcString(&before[1])) return 0;
        after[0] = before[1];
        after[1].present = after[2].present = 0;
        order[0] = 0; order[1] = 2; order[2] = 1;
    } else {
        if (d->otherSaved) {
            for (i = 0; i < 2; ++i) {
                int r = ops->read(ops->context, 4 + i, &other[i]);
                if (r < 0) return 0;
                other[i].present = r;
            }
        }
        *why = "ImagePath is not a supported driver path";
        if (!hcString(&before[0]) || !(name = hcDriverName((const char *)before[0].data))) return 0;
        *why = "service is already adopted";
        if (hcSame(name, avsStub) || hcSame(name, d->stubL) || hcSame(name, d->stubU) ||
            (d->stubK && hcSame(name, d->stubK)) ||
            (d->otherStubK && hcSame(name, d->otherStubK)) ||
            (d->otherStubL && hcSame(name, d->otherStubL)) ||
            (d->otherStubU && hcSame(name, d->otherStubU)) ||
            before[1].present || before[2].present ||
            (d->otherSaved && other[0].present) ||
            (d->otherImage && other[1].present)) return 0;
        if (d->checkStart) {
            int r = ops->read(ops->context, 3, &start);
            *why = "service Start cannot be read as a REG_DWORD";
            if (r < 0 || !r || start.type != 4 || start.size != 4) return 0;
            /* System (1) and demand (3) start only; boot start (0) and
             * every other value are refused (record 0039, section 3.2). */
            *why = "service Start is not system (1) or demand (3)";
            if (hcU32(start.data) != 1 && hcU32(start.data) != 3) return 0;
        }
        *why = "driver image cannot be read as PE32";
        if (!hcJoin(path, drivers, name)) return 0;
        if (d->stubK && (wdf = ops->imports(ops->context, path, "wdfldr.sys")) < 0) return 0;
        if (wdf) stub = d->stubK;
        else {
            if ((usb = ops->imports(ops->context, path, "usbd.sys")) < 0) return 0;
            stub = usb ? d->stubU : d->stubL;
        }
        if (d->checkImports) {
            int fr = ops->foreign(ops->context, path, module, sizeof(module));
            *why = "driver image cannot be read as PE32";
            if (fr < 0) return 0;
            if (fr == 2) {
                *why = "the AVStream loader stub requires a driver importing ks.sys and usbd.sys";
                if (!usb) return 0;
                stub = avsStub;
            }
            if (fr == 1) {
                hcWhy2("the driver image imports ", module);
                strcat(hcWhy, ", which is not supported");
                *why = hcWhy;
                return 0;
            }
        }
        if (!hcJoin(path, drivers, stub) || !ops->exists(ops->context, path)) {
            if (d->supplement) {
                hcWhy2("required ", stub);
                strcat(hcWhy, " is missing from System32\\Drivers");
                *why = hcWhy;
            } else {
                *why = "required loader stub is missing from System32\\Drivers";
            }
            return 0;
        }
        if (d->supplement) {
            if (!hcJoin(path, drivers, d->supplement) || !ops->exists(ops->context, path)) {
                hcWhy2(d->supplement, " is missing from System32\\Drivers");
                *why = hcWhy;
                return 0;
            }
        }
        after[1] = before[0];
        after[2].present = 1; after[2].type = 1;
        after[2].size = (unsigned long)strlen(name) + 1;
        memcpy(after[2].data, name, after[2].size);
        after[0].present = 1; after[0].type = 2;
        strcpy((char *)after[0].data, "System32\\Drivers\\");
        strcat((char *)after[0].data, stub);
        after[0].size = (unsigned long)strlen((char *)after[0].data) + 1;
        order[0] = 1; order[1] = 2; order[2] = 0;
    }
    for (i = 0; i < 3; ++i) {
        if (!ops->write(ops->context, order[i], &after[order[i]])) break;
        ++n;
    }
    if (n == 3) {
        if (release) *why = "released; original ImagePath restored";
        else {
            hcWhy2("adopted through ", stub);
            strcat(hcWhy, "; original ImagePath saved");
            *why = hcWhy;
        }
        return 1;
    }
    while (n) {
        --n;
        if (!ops->write(ops->context, order[n], &before[order[n]])) rollback = 0;
    }
    *why = rollback ? "registry write failed; service values restored" : "registry write and rollback failed; check service values";
    return rollback ? 0 : -1;
}

static const HcAdopt HcNdis51Desc = {
    { "ImagePath", "WkNdis51OriginalImagePath", "WkNdis51Image" },
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
    NULL, NULL, NULL, NULL, NULL, NULL, 0, 0
};

static const HcAdopt HcWdm120Desc = {
    { "ImagePath", "WkW120OriginalImagePath", "WkW120Image" },
    "WKW120L.SYS", "WKW120U.SYS", NULL,
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
    "WkNdis51OriginalImagePath", "WkNdis51Image",
    "WKW120.SYS", 1, 1
};

/* A 9x Net instance is one component of the class key. An NT service
 * names its own Parameters key. The caller supplies a 512-byte buffer. */
static int HcNdis51VersionKey(char key[512], const char *target, int win9x)
{
    unsigned i;
    if (win9x) {
        if (strlen(target) != 4) return 0;
        for (i = 0; i < 4; ++i)
            if (target[i] < '0' || target[i] > '9') return 0;
        strcpy(key, "System\\CurrentControlSet\\Services\\Class\\Net\\");
    } else {
        if (!*target || strchr(target, '\\') || strchr(target, '/') || strlen(target) > 400) return 0;
        strcpy(key, "System\\CurrentControlSet\\Services\\");
    }
    strcat(key, target);
    if (!win9x) strcat(key, "\\Parameters");
    return 1;
}

/* An INF may omit DeviceVxDs or name the same SYS image there. Refuse
 * lists and other bindings rather than replacing an independent VxD. */
static const char *hcNetImage(const HcValue *v)
{
    const char *name = (const char *)v->data;
    unsigned i, n;
    if (!hcString(v) || v->type != 1 || v->size > 256) return NULL;
    n = (unsigned)v->size - 1;
    if (n < 5 || !hcSame(name + n - 4, ".sys")) return NULL;
    for (i = 0; i < n; ++i) {
        char c = hcLower(name[i]);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') continue;
        if (c != '.' || !i || name[i - 1] == '.') return NULL;
    }
    return name;
}

#include "../include/wkn51path.h"

enum {
    HC_NET_DRIVER, HC_NET_VXDS, HC_NET_SAVED_DRIVER, HC_NET_SAVED_VXDS,
    HC_NET_IMAGE, HC_NET_COMPANION, HC_NET_VALUES
};
static const char *const hcNetNames[HC_NET_VALUES] = {
    "NTMPDriver", "DeviceVxDs", "WkNdis51OriginalDriver", "WkNdis51OriginalVxDs",
    "WkNdis51Image", "WkNdis51Companion"
};
static const char hcNetCompanion[] = ".W51.SYS";

static int HcNdis51Net(const HcAdoption *ops, int (*shortName)(const char *, char *, unsigned),
                       const char *system, const char *instance, int release, const char **why)
{
    static const int adoptOrder[] = {HC_NET_SAVED_DRIVER, HC_NET_SAVED_VXDS,
        HC_NET_IMAGE, HC_NET_COMPANION, HC_NET_VXDS, HC_NET_DRIVER};
    static const int releaseOrder[] = {HC_NET_DRIVER, HC_NET_VXDS,
        HC_NET_COMPANION, HC_NET_IMAGE, HC_NET_SAVED_VXDS, HC_NET_SAVED_DRIVER};
    const int *order = release ? releaseOrder : adoptOrder;
    HcValue before[HC_NET_VALUES], after[HC_NET_VALUES], stub;
    char path[HC_PATH_CAP], stubName[] = "WK510000.SYS";
    const char *driver, *vxds;
    int i, which, rollback = 1;

    *why = "invalid Net class instance";
    if (!HcNdis51VersionKey(path, instance, 1)) return 0;
    memcpy(stubName + 4, instance, 4);
    *why = "cannot read Net class values";
    memset(before, 0, sizeof(before));
    for (i = 0; i < HC_NET_VALUES; ++i) {
        int r = ops->read(ops->context, i, &before[i]);
        if (r < 0) return 0;
        before[i].present = r;
    }
    memset(after, 0, sizeof(after));
    driver = hcNetImage(&before[HC_NET_DRIVER]);
    vxds = hcNetImage(&before[HC_NET_VXDS]);
    if (release) {
        const char *saved = hcNetImage(&before[HC_NET_SAVED_DRIVER]);
        const char *savedVxds = hcNetImage(&before[HC_NET_SAVED_VXDS]);
        const char *image = hcNetImage(&before[HC_NET_IMAGE]);
        *why = "saved adoption or current binding does not match this stub";
        if (!driver || !hcSame(driver, stubName) || !vxds || !hcSame(vxds, stubName) ||
            !saved || !image || !hcSame(saved, image) ||
            (before[HC_NET_SAVED_VXDS].present && (!savedVxds || !hcSame(savedVxds, saved)))) return 0;
        after[HC_NET_DRIVER] = before[HC_NET_SAVED_DRIVER];
        after[HC_NET_VXDS] = before[HC_NET_SAVED_VXDS];
    } else {
        HcValue *companion = &after[HC_NET_COMPANION];
        int length;
        *why = "Net instance needs a single native SYS binding with no existing adoption";
        if (!driver || hcSame(driver, stubName) ||
            (before[HC_NET_VXDS].present && (!vxds || !hcSame(vxds, driver))) ||
            before[HC_NET_SAVED_DRIVER].present || before[HC_NET_SAVED_VXDS].present ||
            before[HC_NET_IMAGE].present || before[HC_NET_COMPANION].present) return 0;
        *why = "original image, companion or private stub missing from SYSTEM";
        if (strlen(system) + 1 + strlen(driver) + sizeof(hcNetCompanion) > sizeof(path)) return 0;
        strcpy(path, system); strcat(path, "\\"); strcat(path, driver);
        if (!ops->exists(ops->context, path)) return 0;
        strcat(path, hcNetCompanion);
        if (!ops->exists(ops->context, path)) return 0;
        length = shortName(path, (char *)companion->data, 13);
        *why = "cannot form a DOS name for the companion";
        if (length <= 0 || !WkN51DosCompanion((char *)companion->data, (unsigned)length)) return 0;
        companion->data[length] = 0;
        companion->present = 1;
        companion->type = 1;
        companion->size = (unsigned long)length + 1;
        *why = "original image, companion or private stub missing from SYSTEM";
        strcpy(path, system); strcat(path, "\\"); strcat(path, stubName);
        if (!ops->exists(ops->context, path)) return 0;
        after[HC_NET_IMAGE] = after[HC_NET_SAVED_DRIVER] = before[HC_NET_DRIVER];
        after[HC_NET_SAVED_VXDS] = before[HC_NET_VXDS];
        memset(&stub, 0, sizeof(stub));
        stub.present = 1; stub.type = 1; stub.size = sizeof(stubName);
        memcpy(stub.data, stubName, sizeof(stubName));
        after[HC_NET_DRIVER] = after[HC_NET_VXDS] = stub;
    }
    for (i = 0; i < HC_NET_VALUES; ++i) {
        which = order[i];
        if (!ops->write(ops->context, which, &after[which])) break;
    }
    if (i == HC_NET_VALUES) {
        *why = release ? "released; original Net binding restored" : "adopted; original Net binding saved";
        return 1;
    }
    while (i) {
        which = order[--i];
        if (!ops->write(ops->context, which, &before[which])) rollback = 0;
    }
    *why = rollback ? "registry write failed; Net values restored" : "registry write and rollback failed; check Net values";
    return rollback ? 0 : -1;
}

static int HcNdis51(const HcAdoption *ops, const char *drivers, int release, const char **why)
{
    return HcAdoptCore(ops, &HcNdis51Desc, drivers, release, why);
}

static int HcWdm120(const HcAdoption *ops, const char *drivers, int release, const char **why)
{
    return HcAdoptCore(ops, &HcWdm120Desc, drivers, release, why);
}

/* The in-use scan (record 0044, section 3.4, question 466, and record 0039,
 * section 3.2): whether any service under System\CurrentControlSet\Services
 * is still adopted through a scheme's loader stubs, read from each service's
 * Parameters image value, which adopt writes and release removes. The
 * operations map one registry call each; next maps the enumeration's
 * ERROR_NO_MORE_ITEMS to a clean end and any other failure to -1, and
 * openParameters and readImage map ERROR_FILE_NOT_FOUND (no Parameters key,
 * no value) to absent and any other failure to -1, so the scan never takes a
 * key or value it could not read for free, as NSIS's EnumRegKey could. A
 * service whose ImagePath still names a loader stub counts as adopted
 * whatever its Parameters say, so that a release whose own undo failed
 * half-way, the value gone and the stub's ImagePath left, keeps the stubs. */
#define HC_INUSE_NONE 0
#define HC_INUSE_FOUND 1
#define HC_INUSE_UNREADABLE 2

typedef struct {
    void *context;
    /* The next service name: 1 with NAME (CAPACITY bytes), 0 at the clean
     * end, -1 unreadable. */
    int (*next)(void *context, unsigned index, char *name, int capacity);
    /* Open service NAME: 1 opened, -1 unreadable. */
    int (*openService)(void *context, const char *name);
    /* ImagePath of the service opened by openService: 1 present (VALUE
     * filled), 0 no value, -1 unreadable. */
    int (*readImagePath)(void *context, char *value, int capacity);
    /* Open Parameters under the service opened by openService: 1 opened,
     * 0 no Parameters key, -1 unreadable. */
    int (*openParameters)(void *context);
    /* The scheme's image value of that Parameters key (WkNdis51Image or
     * WkW120Image): 1 present (VALUE filled), 0 no value, -1 unreadable. */
    int (*readImage)(void *context, char *value, int capacity);
    /* Close what openService and openParameters opened. */
    void (*closeKeys)(void *context);
} HcInuse;

/* Appends TEXT to OUT as far as CAPACITY holds, leaving OUT whole when it
 * does not fit. */
static void hcAppend(char *out, int capacity, const char *text)
{
    size_t a = strlen(out), b = strlen(text);
    if (a + b + 1 > (size_t)capacity) return;
    memcpy(out + a, text, b + 1);
}

/* Whether PATH's last component is one of the two loader stubs. */
static int hcIsStubPathOf(const char *path, const char *stubL, const char *stubU, const char *stubA)
{
    const char *leaf = path, *p;
    for (p = path; *p; ++p) if (*p == '\\' || *p == '/' || *p == ':') leaf = p + 1;
    return hcSame(leaf, stubL) || hcSame(leaf, stubU) || (stubA && hcSame(leaf, stubA));
}

/* Walks the services for an adopted service of one scheme. NAMES receives
 * the adopted services' names, space-separated, as far as they fit; WHAT
 * receives the first unreadable key or value, or stays empty. The result is
 * HC_INUSE_NONE when none is left, HC_INUSE_FOUND when one or more remain,
 * HC_INUSE_UNREADABLE when a key or value could not be read. */
static int HcInUseCore(const HcInuse *ops, const char *stubL, const char *stubU, const char *stubA,
                       const char *imageValue, char *names, int namesCapacity,
                       char *what, int whatCapacity)
{
    unsigned index = 0;
    int found = 0;
    names[0] = what[0] = 0;
    for (;;) {
        char name[256], value[HC_VALUE_CAP];
        int r = ops->next(ops->context, index, name, sizeof(name));
        if (r < 0) {
            hcAppend(what, whatCapacity, "cannot enumerate the services");
            return HC_INUSE_UNREADABLE;
        }
        if (r == 0) return found ? HC_INUSE_FOUND : HC_INUSE_NONE;
        r = ops->openService(ops->context, name);
        if (r < 0) {
            hcAppend(what, whatCapacity, name);
            hcAppend(what, whatCapacity, ": cannot open the service key");
            return HC_INUSE_UNREADABLE;
        }
        r = ops->readImagePath(ops->context, value, sizeof(value));
        if (r < 0) {
            hcAppend(what, whatCapacity, name);
            hcAppend(what, whatCapacity, ": cannot read ImagePath");
            ops->closeKeys(ops->context);
            return HC_INUSE_UNREADABLE;
        }
        if (r == 1) {
            value[sizeof(value) - 1] = 0;
            if (hcIsStubPathOf(value, stubL, stubU, stubA)) {
                ops->closeKeys(ops->context);
                if (found) hcAppend(names, namesCapacity, " ");
                hcAppend(names, namesCapacity, name);
                found = 1;
                ++index;
                continue;
            }
        }
        r = ops->openParameters(ops->context);
        if (r == 0) { ops->closeKeys(ops->context); ++index; continue; }
        if (r < 0) {
            hcAppend(what, whatCapacity, name);
            hcAppend(what, whatCapacity, ": cannot open Parameters");
            ops->closeKeys(ops->context);
            return HC_INUSE_UNREADABLE;
        }
        r = ops->readImage(ops->context, value, sizeof(value));
        ops->closeKeys(ops->context);
        if (r < 0) {
            hcAppend(what, whatCapacity, name);
            hcAppend(what, whatCapacity, ": cannot read ");
            hcAppend(what, whatCapacity, imageValue);
            return HC_INUSE_UNREADABLE;
        }
        if (r == 1) {
            if (found) hcAppend(names, namesCapacity, " ");
            hcAppend(names, namesCapacity, name);
            found = 1;
        }
        ++index;
    }
}

static int HcNdis51InUse(const HcInuse *ops, char *names, int namesCapacity,
                         char *what, int whatCapacity)
{
    return HcInUseCore(ops, "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS", "WkNdis51Image",
                       names, namesCapacity, what, whatCapacity);
}

static int HcWdm120InUse(const HcInuse *ops, char *names, int namesCapacity,
                         char *what, int whatCapacity)
{
    return HcInUseCore(ops, "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS", "WkW120Image",
                       names, namesCapacity, what, whatCapacity);
}

/* The operations behind HcHostInstall, HcHostRegister and
 * HcHostUnregister: the copy and removal of the host's image and the
 * Service Control Manager calls. copy copies the image into DRIVERS,
 * replacing a file already there, as install's CopyFile does; remove deletes
 * it, a delete delayed to the next reboot when the file is in use
 * (DeleteFile, then MoveFileEx MOVEFILE_DELAY_UNTIL_REBOOT); open opens the
 * local Service Control Manager into *out; create makes the WDMHOST service
 * with install's values and returns 1 when it made it, 0 when a service of
 * the name is already there, -1 on another failure; stop asks the service
 * to stop and its answer is not the call's; delete removes the service and
 * returns 1 when it is gone or was not there, 0 when it cannot be removed;
 * close closes a handle made by open. */
typedef struct {
    void *context;
    int (*copy)(void *context, const char *from, const char *to);
    int (*remove)(void *context, const char *path);
    int (*open)(void *context, void **out);
    int (*create)(void *context, void *scm);
    int (*stop)(void *context, void *scm);
    int (*deleteService)(void *context, void *scm);
    void (*close)(void *context, void *handle);
} HcHost;

#define HC_HOST_NAME "WDMHOST.SYS"
#define HC_HOST_CREATED 0    /* the service was made by this call */
#define HC_HOST_PRESENT 1    /* a service of the name was already there, left as found */
#define HC_HOST_FAILED  2    /* the copy or the manager failed */

/* The exit code HOSTCTL host register returns for a registration result, so
 * the command and its host test share the one mapping: 0 made the service,
 * 1 found it already there, 2 failed. */
static int HcHostExit(int result)
{
    return result == HC_HOST_CREATED ? 0 : result == HC_HOST_PRESENT ? 1 : 2;
}

/* Installs the WDMHOST driver host as HOSTCTL install always did: the image
 * is copied from SOURCE_DIR into DRIVERS, replacing a file already there,
 * and the service is made through the manager, a kernel driver, demand
 * start, with install's values. The result is HC_HOST_CREATED when this
 * call made the service, HC_HOST_PRESENT when a service of the name was
 * already there and is left as found, HC_HOST_FAILED otherwise. Both
 * folders are given with no trailing backslash. */
static int HcHostInstall(const HcHost *ops, const char *drivers, const char *sourceDir)
{
    char from[HC_PATH_CAP], dest[HC_PATH_CAP];
    void *scm = NULL;
    int result;
    if (!hcJoin(dest, drivers, HC_HOST_NAME) || !hcJoin(from, sourceDir, HC_HOST_NAME))
        return HC_HOST_FAILED;
    if (!ops->copy(ops->context, from, dest)) return HC_HOST_FAILED;
    if (!ops->open(ops->context, &scm)) return HC_HOST_FAILED;
    result = ops->create(ops->context, scm);
    ops->close(ops->context, scm);
    return result == 1 ? HC_HOST_CREATED : result == 0 ? HC_HOST_PRESENT : HC_HOST_FAILED;
}

/* Registers the WDMHOST driver host alone: the service is made or found
 * through the manager first, and only a service this call made gets the
 * image copied from SOURCE_DIR into DRIVERS. A service of the name already
 * there leaves the image and the service as they are; a copy that fails
 * after the service is made takes the service back. The result is
 * HC_HOST_CREATED when this call made the service, HC_HOST_PRESENT when a
 * service of the name was already there and is left as found, HC_HOST_FAILED
 * otherwise. Both folders are given with no trailing backslash. */
static int HcHostRegister(const HcHost *ops, const char *drivers, const char *sourceDir)
{
    char from[HC_PATH_CAP], dest[HC_PATH_CAP];
    void *scm = NULL;
    int result;
    if (!hcJoin(dest, drivers, HC_HOST_NAME) || !hcJoin(from, sourceDir, HC_HOST_NAME))
        return HC_HOST_FAILED;
    if (!ops->open(ops->context, &scm)) return HC_HOST_FAILED;
    result = ops->create(ops->context, scm);
    if (result == 0) { ops->close(ops->context, scm); return HC_HOST_PRESENT; }
    if (result < 0) { ops->close(ops->context, scm); return HC_HOST_FAILED; }
    if (!ops->copy(ops->context, from, dest)) {
        ops->deleteService(ops->context, scm);      /* take back the service this call made */
        ops->close(ops->context, scm);
        return HC_HOST_FAILED;
    }
    ops->close(ops->context, scm);
    return HC_HOST_CREATED;
}

#define HC_HOST_REMOVED 0    /* the service was deleted and the image removed */
#define HC_HOST_REFUSED 1    /* the service or the image could not be removed */

/* Unregisters the WDMHOST driver host: the service is asked to stop and
 * then deleted, and the image in DRIVERS is removed. A service or an image
 * that cannot be removed refuses the whole call (HC_HOST_REFUSED); the
 * manager not being opened fails it the same way. Otherwise the image is
 * removed and HC_HOST_REMOVED is returned. */
static int HcHostUnregister(const HcHost *ops, const char *drivers)
{
    char dest[HC_PATH_CAP];
    void *scm = NULL;
    int removed;
    if (!hcJoin(dest, drivers, HC_HOST_NAME)) return HC_HOST_REFUSED;
    if (!ops->open(ops->context, &scm)) return HC_HOST_REFUSED;
    ops->stop(ops->context, scm);               /* best effort */
    removed = ops->deleteService(ops->context, scm);
    ops->close(ops->context, scm);
    if (!removed) return HC_HOST_REFUSED;
    if (!ops->remove(ops->context, dest)) return HC_HOST_REFUSED;   /* the image could not be removed */
    return HC_HOST_REMOVED;
}


/* Drivers32 transactions (record 0049). A slot marker identifies the one
 * installed by this command. Keep it until all removal writes succeed. */
#define HC_MIDI_SLOT "wdmmidi.slot"
#define HC_MIDI_PREV "wdmmidi.prev"
#define HC_MIDI_DLL "wdmwave.dll"
#define HC_MIDI_VALUE 260
enum { HC_MIDI_OK, HC_MIDI_FULL, HC_MIDI_FAILED };

typedef struct {
    void *context;
    int (*read)(void *, const char *, char *, unsigned);
    int (*write)(void *, const char *, const char *);
    int (*place)(void *);
} HcMidiProfile;

static int HcMidiRegister(const HcMidiProfile *p, int remove, int primaryOnly, int takeover)
{
    static const char *slots[] = {
        "midi", "midi1", "midi2", "midi3", "midi4", "midi5", "midi6", "midi7", "midi8", "midi9"
    };
    char slot[HC_MIDI_VALUE], old[HC_MIDI_VALUE], backup[HC_MIDI_VALUE];
    void *c = p->context;
    int i, selected = -1, freeSlot = -1;

    if (!p->read(c, HC_MIDI_SLOT, slot, sizeof(slot))) return HC_MIDI_FAILED;
    if (slot[0]) {
        for (i = 0; i < 10 && !hcSame(slots[i], slot); ++i) {}
        if (i == 10 && remove) return HC_MIDI_OK;
        old[0] = 0;
        if (i < 10 && !p->read(c, slots[i], old, sizeof(old))) return HC_MIDI_FAILED;
        if (!remove && hcSame(old, HC_MIDI_DLL))
            return p->place(c) ? HC_MIDI_OK : HC_MIDI_FAILED;
        if (!p->read(c, HC_MIDI_PREV, backup, sizeof(backup))) return HC_MIDI_FAILED;
        if (remove && hcSame(old, HC_MIDI_DLL) &&
            !p->write(c, slots[i], !i && backup[0] ? backup : NULL)) return HC_MIDI_FAILED;
        if ((backup[0] && !p->write(c, HC_MIDI_PREV, NULL)) ||
            !p->write(c, HC_MIDI_SLOT, NULL)) return HC_MIDI_FAILED;
    }
    if (remove) return HC_MIDI_OK;

    for (i = 0; i < (primaryOnly ? 1 : 10); ++i) {
        if (!p->read(c, slots[i], old, sizeof(old))) return HC_MIDI_FAILED;
        if (!old[0]) { freeSlot = i; break; }
    }
    selected = freeSlot;
    if (selected < 0 && primaryOnly && takeover && !hcSame(old, HC_MIDI_DLL)) selected = 0;
    if (selected < 0) return HC_MIDI_FULL;
    if (!p->place(c) || !p->write(c, HC_MIDI_SLOT, slots[selected])) return HC_MIDI_FAILED;
    if (freeSlot < 0 && !p->write(c, HC_MIDI_PREV, old)) {
        p->write(c, HC_MIDI_SLOT, NULL);
        return HC_MIDI_FAILED;
    }
    if (!p->write(c, slots[selected], HC_MIDI_DLL)) {
        /* Leave the marker for retry if the backup could not be cleared. */
        if (freeSlot >= 0 || p->write(c, HC_MIDI_PREV, NULL)) p->write(c, HC_MIDI_SLOT, NULL);
        return HC_MIDI_FAILED;
    }
    return HC_MIDI_OK;
}

#endif
