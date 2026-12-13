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

#ifndef WKRT_H
#include <assert.h>
#include <stdio.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "../include/wkvercap.h"
#define WK_DEBUG_FILTER_NAMES
#include "../include/wkdebugfilter.h"

/* The library placed when a driver imports it. */
#define HC_STREAM_NAME "STREAM.SYS"

#define HC_KMDF_KEY_CREATED 0x100UL
#define HC_KMDF_DATA_SIZE 64

static size_t HcKmdfExpectedSize(const char *text, size_t numberSize)
{
    size_t length;

    if (!text) return numberSize <= HC_KMDF_DATA_SIZE ? numberSize : 0;
    length = strlen(text);
    return length < HC_KMDF_DATA_SIZE ? length + 1 : 0;
}

static const char *HcKmdfMissingFile(int loader, int library)
{
    if (!loader) return "wdfldr.sys";
    if (!library) return "wdf01000.sys";
    return NULL;
}

static int HcKmdfWriteValue(int service, unsigned long owned, int present)
{
    return !present && (!service || (owned & HC_KMDF_KEY_CREATED));
}

/* Existing foreign service values must already make a usable registration.
 * DisplayName is descriptive, so callers check only the required values. */
static int HcKmdfConflict(int service, unsigned long owned, int present, int usable)
{
    return present ? !usable : !HcKmdfWriteValue(service, owned, present);
}

enum HcKmdfOperation {
    HC_KMDF_IDLE, HC_KMDF_CREATE, HC_KMDF_SET, HC_KMDF_DELETE, HC_KMDF_DROP,
    HC_KMDF_DISOWNED
};

enum { HC_KMDF_UNPROVEN = 2 };

/* Return 2 for a create or set that still needs a contents check, -1 for
 * a conflicting target, 0 for the prior state, and 1 for the intended state. */
static int HcKmdfApplied(unsigned operation, int present, int expected)
{
    switch (operation) {
    case HC_KMDF_CREATE:
        return present ? HC_KMDF_UNPROVEN : 0;
    case HC_KMDF_SET:
        return present ? (expected ? HC_KMDF_UNPROVEN : -1) : 0;
    case HC_KMDF_DELETE:
    case HC_KMDF_DROP:
        return present ? (expected ? 0 : -1) : 1;
    }
    return -1;
}

static unsigned long HcKmdfAfter(unsigned operation, unsigned long prior, unsigned index)
{
    switch (operation) {
    case HC_KMDF_CREATE: return HC_KMDF_KEY_CREATED;
    case HC_KMDF_SET: return prior | (1UL << index);
    case HC_KMDF_DELETE: return prior & ~(1UL << index);
    case HC_KMDF_DROP: return 0;
    }
    return prior;
}

static int HcKmdfSameWrite(unsigned long oldLow, unsigned long oldHigh,
                           unsigned long low, unsigned long high)
{
    return oldLow == low && oldHigh == high;
}

static int HcKmdfRemoveValue(unsigned long owned, unsigned index, int matches)
{
    return matches && (owned & (1UL << index));
}

/* A missing value, like a successful deletion, needs no ledger bit. */
static unsigned long HcKmdfAfterDelete(unsigned long owned, unsigned index, int absent)
{
    return absent ? owned & ~(1UL << index) : owned;
}

static int HcKmdfRemoveKey(unsigned long owned, unsigned subkeys, unsigned values)
{
    return (owned & HC_KMDF_KEY_CREATED) && !subkeys && !values;
}

enum {
    HC_KMDF_REPAIR_UNREADABLE, HC_KMDF_REPAIR_EMPTY, HC_KMDF_REPAIR_GONE,
    HC_KMDF_REPAIR_REPORT_AND_DROP, HC_KMDF_REPAIR_KEEP
};

/* A stale ledger cannot prove ownership, even when the current data matches
 * or an intent bit claims the key: such a record is dropped. A record whose
 * key still carries the recorded write time (current) is not stale and is
 * kept as it is, so repair never touches a key register and unregister accept. */
static int HcKmdfRepairAction(unsigned long owned, int keyPresent, int readable, int current)
{
    if (!readable) return HC_KMDF_REPAIR_UNREADABLE;
    if (!owned) return HC_KMDF_REPAIR_EMPTY;
    if (!keyPresent) return HC_KMDF_REPAIR_GONE;
    if (current) return HC_KMDF_REPAIR_KEEP;
    return HC_KMDF_REPAIR_REPORT_AND_DROP;
}

/* After unregister has removed the values it owns, a key HOSTCTL created
 * that still holds other entries stays. Its record is kept only for a
 * scaffolding key (no values of its own, no timestamp proof), so that a
 * later unregister removes it once the other entries are gone; a key with
 * values of its own gives up its record and is reported. */
static int HcKmdfKeepCreated(unsigned long owned, int scaffolding)
{
    return (owned & HC_KMDF_KEY_CREATED) && scaffolding;
}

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

static const char *hcFileSystemService(const char *volumeName)
{
    if (hcSame(volumeName, "NTFS")) return "Ntfs";
    if (hcSame(volumeName, "FAT") || hcSame(volumeName, "FAT32")) return "Fastfat";
    return NULL;
}

enum { HC_PROBE_USAGE, HC_PROBE_KEY, HC_PROBE_FILE, HC_PROBE_BAD_ROOT };

static int HcProbeArgs(int argc, char *const *argv, const char **subkey)
{
    char root[sizeof("HKEY_LOCAL_MACHINE")];
    const char *split;
    size_t length;

    *subkey = NULL;
    if (argc != 4) return HC_PROBE_USAGE;
    if (hcSame(argv[2], "file")) return HC_PROBE_FILE;
    if (!hcSame(argv[2], "key")) return HC_PROBE_USAGE;

    split = strchr(argv[3], '\\');
    if (!split || !split[1]) return HC_PROBE_BAD_ROOT;
    length = split - argv[3];
    if (length >= sizeof(root)) return HC_PROBE_BAD_ROOT;
    memcpy(root, argv[3], length);
    root[length] = '\0';
    if (!hcSame(root, "HKLM") && !hcSame(root, "HKEY_LOCAL_MACHINE"))
        return HC_PROBE_BAD_ROOT;
    *subkey = split + 1;
    return HC_PROBE_KEY;
}

#define HC_PROBE_INVALID_ATTR 0xFFFFFFFFUL
/* Space for the line apart from the original key or path. */
#define HC_PROBE_LINE_OVERHEAD 80

static void HcProbeKeyLine(char *line, size_t capacity, const char *key,
                           long opened, long info, unsigned long values, unsigned long subkeys)
{
    if (opened)
        snprintf(line, capacity, "PROBE KEY %s OPEN=%ld\n", key, opened);
    else if (info)
        snprintf(line, capacity, "PROBE KEY %s OPEN=0 INFO=%ld\n", key, info);
    else
        snprintf(line, capacity, "PROBE KEY %s OPEN=0 VALUES=%lu SUBKEYS=%lu\n", key, values, subkeys);
}

static void HcProbeFileLine(char *line, size_t capacity, const char *path,
                            unsigned long attributes, unsigned long error)
{
    if (attributes == HC_PROBE_INVALID_ATTR)
        snprintf(line, capacity, "PROBE FILE %s ERROR=%lu\n", path, error);
    else
        snprintf(line, capacity, "PROBE FILE %s ATTR=%08lX\n", path, attributes);
}

static const char *HcDebugFilterName(const char *name)
{
    unsigned i;
    if (hcSame(name, WK_DEBUG_FILTER_GLOBAL)) return WK_DEBUG_FILTER_GLOBAL;
    for (i = 0; i < sizeof(WkDebugComponents) / sizeof(WkDebugComponents[0]); ++i)
        if (hcSame(name, WkDebugComponents[i])) return WkDebugComponents[i];
    return NULL;
}

static int HcDebugFilterMask(const char *text, unsigned long *mask)
{
    unsigned base = 10, digit;
    unsigned long value = 0;
    if (text[0] == '0' && hcLower(text[1]) == 'x') {
        base = 16;
        text += 2;
    }
    if (!*text) return 0;
    while (*text) {
        int c = hcLower(*text++);
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else return 0;
        if (digit >= base || value > (0xffffffffUL - digit) / base) return 0;
        value = value * base + digit;
    }
    *mask = value;
    return 1;
}

enum HcKmdfLedgerCommand {
    HC_KMDF_NO_LEDGER, HC_KMDF_REGISTER, HC_KMDF_UNREGISTER, HC_KMDF_STATUS, HC_KMDF_TRACE,
    HC_KMDF_REPAIR
};

static int HcKmdfLedgerCommand(int argc, char **argv)
{
    if (argc == 4 && hcSame(argv[2], "register") && !strcmp(argv[3], "1"))
        return HC_KMDF_REGISTER;
    if (argc == 3 && hcSame(argv[2], "unregister"))
        return HC_KMDF_UNREGISTER;
    if (argc == 3 && hcSame(argv[2], "status"))
        return HC_KMDF_STATUS;
    if (argc == 3 && hcSame(argv[2], "repair"))
        return HC_KMDF_REPAIR;
    if (argc == 4 && hcSame(argv[2], "trace") &&
        (!strcmp(argv[3], "on") || !strcmp(argv[3], "off")))
        return HC_KMDF_TRACE;
    return HC_KMDF_NO_LEDGER;
}

/* Windows 98 and Me share the kit's registry setting. */
static int HcWdm120Registry98(unsigned long version)
{
    return (version & 0x800000ffUL) == 0x80000004UL && (version & 0xff00) >= 0x0a00;
}

static int HcWdm120Key(unsigned long version, const char **key)
{
    if (HcWdm120Registry98(version) || (version & 0xff) >= 5) {
        *key = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
        return 0;
    }
    *key = "System\\CurrentControlSet\\Services\\WDMHOST";
    return 1;
}

/* The copy of WdmApproximate the NT loader stubs read first on 2000 and
 * later (design record 0099, item 4a): the SYSTEM hive is loaded before any
 * driver starts. The 98 family and NT 3.1 to 4.0 have no such copy. */
static int HcWdm120BootKey(unsigned long version, const char **key)
{
    if ((version & 0x80000000UL) || (version & 0xff) < 5) return 0;
    *key = "System\\CurrentControlSet\\Control\\WdmKit";
    return 1;
}

/* The standalone selector covers the four NT versions with adopted stubs
 * (records 0088 and 0099). WDMHOST has its own option and IOCTL route. */
static int HcWdm120AdoptedLevel(unsigned long version)
{
    version &= 0x8000ffffUL;
    return version == 0x0005 || version == 0x0105 ||
           version == 0x0205 || version == 0x0006;
}

static int HcWdmApproximateChoice(const char *text, int supports600)
{
    if (text && !strcmp(text, "600")) return supports600 ? 2 : -1;
    return WkVerCapOptInText(text);
}

/* WdmLevel is the answer for one image, while WdmMaxLevel uses the
 * shared ceiling's existing set of allowed levels. */
static int HcParseWdmLevel(const char *text, unsigned long *level)
{
    if (!strcmp(text, "6.00")) {
        *level = 0x600u;
        return 1;
    }
    return WkVerCapParseText(WKVC_WDM, text, level);
}

/* The host's WdmMaxLevel and NdisMaxLevel keep their set on NT (record 0086:
 * WdmMaxLevel stays 1.0 to 1.20). The shared set also has 6.00, which only
 * Windows 95's SYSTEM.INI ceiling takes (record 0083). */
static int HcHostCapLevel(unsigned kind, unsigned long level)
{
    return WkVerCapIsLevel(kind, level) && !(kind == WKVC_WDM && level == 0x600UL);
}

static int HcParseHostCap(unsigned kind, const char *text, unsigned long *level)
{
    unsigned long parsed;
    if (!WkVerCapParseText(kind, text, &parsed) || !HcHostCapLevel(kind, parsed)) return 0;
    *level = parsed;
    return 1;
}

/* HOSTCTL wdm120 on 98 and Me prints the level the kit's setting asks for. */
static const char *HcWdmApproximateName(unsigned long version, int found, unsigned long type,
    unsigned long bytes, unsigned long value)
{
    unsigned notes;
    if (HcWdm120Registry98(version)) {
        unsigned level = WkVerCapOptInLevel(found, type, bytes, value, &notes);
        return level ? WkVerCapName(WKVC_WDM, level) : "off";
    }
    {
        /* The NT stubs of 2000 and later take 2 for 6.00 (record 0099,
         * item 4). */
        const char *boot;
        if (HcWdm120BootKey(version, &boot) &&
            WkVerCapOptInLevel(found, type, bytes, value, &notes) == 0x600u) return "6.00";
    }
    return WkVerCapOptIn(found, type, bytes, value, &notes) ? "on" : "off";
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

/* Count import descriptors for NAME, compared without regard to case,
 * or return -1 when the image or its import tables are malformed. The descriptors read are those the directory's size
 * holds, and a name must end inside the mapped image. */
static int hcImageImports(const unsigned char *image, unsigned long size, const char *name,
                          unsigned machine)
{
    unsigned long pe, opt, sections, dir, dirSize, n;
    unsigned count, optSize, directory = machine == 0x8664 ? 112 : 96;
    int found = 0;
    if (size < 0x40 || image[0] != 'M' || image[1] != 'Z') return -1;
    pe = hcU32(image + 0x3C);
    if (pe > size || size - pe < 24 || memcmp(image + pe, "PE\0\0", 4)) return -1;
    if (machine && hcU16(image + pe + 4) != machine) return -1;
    count = hcU16(image + pe + 6);
    if (count > 96) return -1;                              /* the most a Windows image has; bounds the scan */
    optSize = hcU16(image + pe + 20);
    opt = pe + 24;
    if (optSize < directory + 16 || size - opt < optSize ||
        hcU16(image + opt) != (machine == 0x8664 ? 0x20B : 0x10B)) return -1;
    if (hcU32(image + opt + directory - 4) < 2) return 0;              /* no import directory entry */
    dir = hcU32(image + opt + directory + 8);
    dirSize = hcU32(image + opt + directory + 12);
    if (!dir || !dirSize) return machine && (dir || dirSize) ? -1 : 0;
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
        if (same) ++found;
    }
    return -1;                                              /* the directory ended with no terminator */
}

static int HcImportsModule(const unsigned char *image, unsigned long size, const char *name)
{
    int count = hcImageImports(image, size, name, 0);
    return count > 0 ? 1 : count;
}

/* The native stub's PE32 and PE32+ machine/magic pairs (record 0088). */
#define HC_MACHINE_X86 0x014c
#define HC_MACHINE_AMD64 0x8664

static int HcWks600Imports(const unsigned char *image, unsigned long size, const char *module,
                           unsigned machine)
{
    int count;
    if (machine != HC_MACHINE_X86 && machine != HC_MACHINE_AMD64) return -1;
    count = hcImageImports(image, size, module, machine);
    return count > 0 ? 1 : count;
}

/* A template's leaf and USB import must agree before its bytes are copied. */
static int hcWks600Template(const unsigned char *image, unsigned long size,
                            const char *leaf, unsigned machine)
{
    int usb;
    if (machine != HC_MACHINE_X86 && machine != HC_MACHINE_AMD64) return 0;
    usb = hcImageImports(image, size, "usbd.sys", machine);
    return ((usb == 0 && hcSame(leaf, "WKS600L.SYS")) ||
            (usb == 1 && hcSame(leaf, "WKS600U.SYS"))) &&
           hcImageImports(image, size, "ntoskrnl.exe", machine) == 1;
}

/* The imported module names of a PE32 image, walked with HcImportsModule's
 * bounds checks: VISIT(CONTEXT, NAME) is called once per imported module
 * name, lower-cased and NUL-ended in NAME (HC_IMPORT_CAP bytes). 1 when the
 * walk reached the all-zero terminating descriptor, 0 when the image is
 * valid but has no import directory, -1 when the image is not a PE32 file or
 * its tables run past what the loader maps or what the file holds. */
#define HC_IMPORT_CAP 256

static int hcWalkImageImports(const unsigned char *image, unsigned long size,
                         void (*visit)(void *context, const char *name), void *context, unsigned machine)
{
    unsigned long pe, opt, sections, dir, dirSize, n;
    unsigned count, optSize, directory = machine == HC_MACHINE_AMD64 ? 112 : 96;
    if (size < 0x40 || image[0] != 'M' || image[1] != 'Z') return -1;
    pe = hcU32(image + 0x3C);
    if (pe > size || size - pe < 24 || memcmp(image + pe, "PE\0\0", 4)) return -1;
    if (machine && hcU16(image + pe + 4) != machine) return -1;
    count = hcU16(image + pe + 6);
    if (count > 96) return -1;                              /* the most a Windows image has; bounds the scan */
    optSize = hcU16(image + pe + 20);
    opt = pe + 24;
    if (optSize < directory + 16 || size - opt < optSize ||
        hcU16(image + opt) != (machine == HC_MACHINE_AMD64 ? 0x20B : 0x10B)) return -1;
    if (hcU32(image + opt + directory - 4) < 2) return 0;              /* no import directory entry */
    dir = hcU32(image + opt + directory + 8);
    dirSize = hcU32(image + opt + directory + 12);
    if (!dir || !dirSize) return machine && (dir || dirSize) ? -1 : 0;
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
        if (machine && !i) return -1;
        name[i] = 0;
        visit(context, name);
    }
    return -1;                                              /* the directory ended with no terminator */
}

static int HcWalkImports(const unsigned char *image, unsigned long size,
                         void (*visit)(void *context, const char *name), void *context)
{
    return hcWalkImageImports(image, size, visit, context, 0);
}

typedef struct {
    int usb, wdf, ndis, ks;
    char *foreign;
} HcWks600Modules;

static void hcWks600Module(void *context, const char *module)
{
    HcWks600Modules *m = (HcWks600Modules *)context;
    if (hcSame(module, "usbd.sys")) m->usb = 1;
    else if (hcSame(module, "wdfldr.sys")) m->wdf = 1;
    else if (hcSame(module, "ndis.sys")) m->ndis = 1;
    else if (hcSame(module, "ks.sys")) m->ks = 1;
    else if (!m->foreign[0] && !hcSame(module, "ntoskrnl.exe") && !hcSame(module, "hal.dll"))
        strcpy(m->foreign, module);
}

enum { HC_IMPORT_FOREIGN = 1, HC_IMPORT_KS, HC_IMPORT_KMDF, HC_IMPORT_BAD_KMDF };
static int hcWdfClientImports(const unsigned char *image, unsigned long size,
                              unsigned machine, char *out);

/* Match wkw600stub's kernel/USBD resolvers and the KMDF-specific
 * WkWdfResolve and WkWdfModuleResolve resolvers (records 0088 and 0099). */
static int HcWks600Classify(const unsigned char *image, unsigned long size, unsigned machine,
                           int *usb, char foreign[HC_IMPORT_CAP])
{
    HcWks600Modules modules = {0};
    if (machine != HC_MACHINE_X86 && machine != HC_MACHINE_AMD64) return -1;
    modules.foreign = foreign;
    foreign[0] = 0;
    if (hcWalkImageImports(image, size, hcWks600Module, &modules, machine) < 0) return -1;
    *usb = modules.usb;
    if (modules.ks) return 2;
    if (!foreign[0] && modules.ndis && !modules.wdf) strcpy(foreign, "ndis.sys");
    if (foreign[0]) return HC_IMPORT_FOREIGN;
    return modules.wdf ? hcWdfClientImports(image, size, machine, foreign) : 0;
}

/* The first imported module name not in the ALLOWED list (COUNT names,
 * compared without regard to case), into OUT (OUTCAP bytes, at least one,
 * lower-cased). 1 with OUT filled, 0 with OUT empty when every import is
 * allowed or the image imports none, -1 when the image cannot be read. */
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

/* HcPlaceFile places FROM as DEST (full paths, DEST in DRIVERS); HcPlaceLibrary
 * places NAME (e.g. "STREAM.SYS") from SOURCE_DIR in DRIVERS. Neither puts
 * anything where the drivers folder already holds that name. A file there is never replaced, not even
 * one that appears while this runs: the copy is staged in a temporary file
 * this call made and owns, its name given by nothing else, and moved by a
 * move that does not replace; a failed move leaves the file that won. Only
 * that temporary file is ever copied over or removed, so two runs at once,
 * or a file of any name already in the folder, are never disturbed. When a
 * staging file could not be removed its path is written to STRAY
 * (HC_PATH_CAP bytes), otherwise STRAY is empty; the result is as it would
 * be had it been removed. Both folders are given with no trailing
 * backslash. */
static int HcPlaceFile(const HcFiles *files, const char *drivers, const char *from, const char *dest,
                       char *stray)
{
    char tmp[HC_PATH_CAP];
    stray[0] = 0;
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

static int HcPlaceLibrary(const HcFiles *files, const char *drivers, const char *sourceDir,
                          const char *name, char *stray)
{
    char dest[HC_PATH_CAP], from[HC_PATH_CAP];
    stray[0] = 0;
    if (!hcJoin(dest, drivers, name) || !hcJoin(from, sourceDir, name)) return HC_FAILED;
    return HcPlaceFile(files, drivers, from, dest, stray);
}

/* NAME in the folder of the file PATH (OUT HC_PATH_CAP bytes); 0 when it does not fit. */
static int hcSibling(char *out, const char *path, const char *name)
{
    const char *slash = strrchr(path, '\\'), *other = strrchr(path, '/');
    size_t a, b = strlen(name);
    if (other > slash) slash = other;
    a = slash ? (size_t)(slash - path) + 1 : 0;
    if (a + b + 1 > HC_PATH_CAP) return 0;
    memcpy(out, path, a);
    memcpy(out + a, name, b + 1);
    return 1;
}

#define HC_ADOPTION_FILE_CAP (64UL * 1024 * 1024)

typedef struct {
    const unsigned char *file, *sections;
    unsigned count;
} HcCompanionPe;

/* Microsoft PE/COFF, Section Table and .edata Section. Only file-backed
 * section bytes count. PointerToRawData already includes file alignment. */
static const unsigned char *hcCompanionRva(const HcCompanionPe *pe, unsigned long rva,
                                            unsigned long length, unsigned long *available)
{
    unsigned i;
    for (i = 0; i < pe->count; ++i) {
        const unsigned char *s = pe->sections + i * 40;
        unsigned long start = hcU32(s + 12), raw = hcU32(s + 20);
        unsigned long backed = hcU32(s + 16), extent = hcU32(s + 8), offset;
        if (extent && extent < backed) backed = extent;
        if (rva < start || rva - start >= backed) continue;
        offset = rva - start;
        if (length > backed - offset) return NULL;
        if (available) *available = backed - offset;
        return pe->file + raw + offset;
    }
    return NULL;
}

enum { HC_COMPANION_INVALID, HC_COMPANION_NO_EXTENT, HC_COMPANION_MATCH };

static int HcCompanionMatches(const unsigned char *driver, unsigned long driverSize,
                              const unsigned char *file, unsigned long size)
{
    static const char *const names[] = {"WkN51ImageEnd", "WkN51ImageStart"};
    unsigned long peOffset, opt, optSize, sections, headers, imageSize, alignment, sectionAlignment;
    unsigned long dirCount, dir, dirSize, functionCount, nameCount, i, extent[2] = {0, 0};
    unsigned long previousEnd = 0;
    const unsigned char *exports, *functions, *pointers, *ordinals, *bytes;
    unsigned long carriedPe;
    const char *previousName = NULL;
    HcCompanionPe pe;

    if (!driverSize || driverSize > HC_ADOPTION_FILE_CAP || size > HC_ADOPTION_FILE_CAP ||
        size < 0x40 || file[0] != 'M' || file[1] != 'Z') return HC_COMPANION_INVALID;
    peOffset = hcU32(file + 0x3c);
    if (peOffset < 0x40 || peOffset > size || size - peOffset < 24 ||
        memcmp(file + peOffset, "PE\0\0", 4) || hcU16(file + peOffset + 4) != 0x14c)
        return HC_COMPANION_INVALID;
    pe.count = hcU16(file + peOffset + 6);
    optSize = hcU16(file + peOffset + 20);
    opt = peOffset + 24;
    if (!pe.count || pe.count > 96 || optSize < 96 || optSize > size - opt ||
        hcU16(file + opt) != 0x10b) return HC_COMPANION_INVALID;
    sectionAlignment = hcU32(file + opt + 32);
    alignment = hcU32(file + opt + 36);
    imageSize = hcU32(file + opt + 56);
    headers = hcU32(file + opt + 60);
    sections = opt + optSize;
    if (!alignment || (alignment & (alignment - 1)) ||
        sectionAlignment < alignment || (sectionAlignment & (sectionAlignment - 1)) ||
        alignment > 0x10000 || (sectionAlignment >= 0x1000 && alignment < 0x200) ||
        (sectionAlignment < 0x1000 && sectionAlignment != alignment) ||
        headers > size || sections > headers || pe.count * 40 > headers - sections ||
        headers % alignment || imageSize % sectionAlignment)
        return HC_COMPANION_INVALID;
    pe.file = file;
    pe.sections = file + sections;
    for (i = 0; i < pe.count; ++i) {
        const unsigned char *s = pe.sections + i * 40;
        unsigned long start = hcU32(s + 12), backed = hcU32(s + 16), raw = hcU32(s + 20);
        unsigned long span = hcU32(s + 8);
        if (span < backed) span = backed;
        if (start < headers || start < previousEnd || start % sectionAlignment ||
            start > imageSize || span > imageSize - start ||
            (backed && (raw < headers || raw > size || backed > size - raw ||
                        raw % alignment || backed % alignment ||
                        (sectionAlignment < 0x1000 && raw != start))))
            return HC_COMPANION_INVALID;
        previousEnd = start + span;
    }
    dirCount = hcU32(file + opt + 92);
    if (!dirCount) return HC_COMPANION_NO_EXTENT;
    if (dirCount > (optSize - 96) / 8) return HC_COMPANION_INVALID;
    dir = hcU32(file + opt + 96);
    dirSize = hcU32(file + opt + 100);
    if (!dir && !dirSize) return HC_COMPANION_NO_EXTENT;
    if (dirSize < 40 || !(exports = hcCompanionRva(&pe, dir, dirSize, NULL)))
        return HC_COMPANION_INVALID;
    functionCount = hcU32(exports + 20);
    nameCount = hcU32(exports + 24);
    if (!nameCount) return HC_COMPANION_NO_EXTENT;
    if (functionCount > size / 4 || nameCount > size / 4 ||
        !(functions = hcCompanionRva(&pe, hcU32(exports + 28), functionCount * 4, NULL)) ||
        !(pointers = hcCompanionRva(&pe, hcU32(exports + 32), nameCount * 4, NULL)) ||
        !(ordinals = hcCompanionRva(&pe, hcU32(exports + 36), nameCount * 2, NULL)))
        return HC_COMPANION_INVALID;
    for (i = 0; i < nameCount; ++i) {
        unsigned long available, address;
        unsigned ordinal = hcU16(ordinals + i * 2);
        const char *name = (const char *)hcCompanionRva(&pe, hcU32(pointers + i * 4), 1, &available);
        int which;
        /* wkn51probe.py limits export names to 255 bytes. */
        if (!name || ordinal >= functionCount ||
            !memchr(name, 0, available < 256 ? available : 256) ||
            (previousName && strcmp(previousName, name) >= 0)) return HC_COMPANION_INVALID;
        previousName = name;
        if (!strcmp(name, names[0])) which = 0;
        else if (!strcmp(name, names[1])) which = 1;
        else continue;
        address = hcU32(functions + ordinal * 4UL);
        if (!address || (address >= dir && address - dir < dirSize)) return HC_COMPANION_INVALID;
        extent[which] = address;
    }
    if (!extent[0] || !extent[1]) return HC_COMPANION_NO_EXTENT;
    /* wkn51.c companionImage requires a positive extent, 0x40 bytes to
     * 16 MiB inclusive, in one loaded section. VXDLDR resolves both
     * exports inside a section, so End must be strictly inside that same
     * virtual range. The carried DOS header must point to a PE signature
     * and a complete COFF header inside the extent. */
    if (extent[0] <= extent[1] || extent[0] - extent[1] != driverSize ||
        driverSize < 0x40 || driverSize > 0x1000000UL ||
        (extent[1] < dir && extent[0] >= dir)) return HC_COMPANION_INVALID;
    for (i = 0; i < pe.count; ++i) {
        const unsigned char *section = pe.sections + i * 40;
        unsigned long start = hcU32(section + 12), span = hcU32(section + 8);
        if (!span) span = hcU32(section + 16);
        if (extent[1] >= start && extent[0] - start < span) break;
    }
    if (i == pe.count) return HC_COMPANION_INVALID;
    bytes = hcCompanionRva(&pe, extent[1], driverSize, NULL);
    if (!bytes || bytes[0] != 'M' || bytes[1] != 'Z') return HC_COMPANION_INVALID;
    carriedPe = hcU32(bytes + 0x3c);
    if (carriedPe < 0x40 || carriedPe > driverSize || driverSize - carriedPe < 24 ||
        memcmp(bytes + carriedPe, "PE\0\0", 4) || memcmp(driver, bytes, driverSize))
        return HC_COMPANION_INVALID;
    return HC_COMPANION_MATCH;
}

/* The tagged v1.2 kit's WKN51K.SYS (NDIS\WKN51K.TMP in DESKTOP\SETUP.EXE of
 * the v1.2 release zip), 57344 bytes. v1.2's uninstaller read its Ndis51K
 * mark after deleting the kit's key, so on Windows 2000 it left this file in
 * System32\drivers. Setup replaces exactly this file and refuses any other
 * (HOSTCTL ndis51 oldstub). */
#define HC_V12_WKN51K_SIZE 57344UL
static const unsigned char hcV12Wkn51k[32] = {
    0xe3, 0x67, 0xb0, 0x8b, 0x1a, 0x4e, 0xd5, 0xc8,
    0x5e, 0xa6, 0x86, 0x0b, 0x54, 0xba, 0x83, 0xc2,
    0xae, 0xa4, 0x80, 0xb4, 0xf3, 0x64, 0x58, 0x2c,
    0xdb, 0x32, 0x2e, 0x42, 0x53, 0x3c, 0xcf, 0x24
};
#define HC_OLDSTUB_V12 0        /* the file is v1.2's WKN51K.SYS */
#define HC_OLDSTUB_ABSENT 1     /* no WKN51K.SYS */
#define HC_OLDSTUB_OTHER 2      /* a WKN51K.SYS that is not v1.2's */
#define HC_OLDSTUB_UNREADABLE 3 /* present but not read whole */
#define HC_OLDSTUB_DELETE_FAILED 4 /* v1.2 file, deletion could not be confirmed */

static int HcOldStub(unsigned long size, const unsigned char digest[32])
{
    return size == HC_V12_WKN51K_SIZE && !memcmp(digest, hcV12Wkn51k, sizeof(hcV12Wkn51k))
        ? HC_OLDSTUB_V12 : HC_OLDSTUB_OTHER;
}

/* src/rt/rtsha256.c (rtsha256.h), linked into HOSTCTL and its host test. */
void WkSha256(const void *data, size_t size, unsigned char digest[32]);

/* The whole file's bytes, as HOSTCTL ndis51 oldstub read them. */
static int HcOldStubImage(const unsigned char *data, unsigned long size)
{
    unsigned char digest[32];
    if (size != HC_V12_WKN51K_SIZE) return HC_OLDSTUB_OTHER;
    WkSha256(data, size, digest);
    return HcOldStub(size, digest);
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
    const unsigned char *largeData; /* optional snapshot owned by the registry adapter */
} HcValue;
typedef struct {
    void *context;
    int (*read)(void *, int, HcValue *);
    int (*write)(void *, int, const HcValue *);
    int (*imports)(void *, const char *, const char *); /* module: -1 unreadable, 0 no, 1 yes */
    int (*exists)(void *, const char *); /* -1 lookup failed, 0 no file, 1 file */
    /* The module rule (record 0039, section 3.2): the first imported module
     * outside the allowed set, into OUT (HC_IMPORT_CAP bytes); 1 found, 0
     * none, 2 KS, 3 a validated KMDF client, 4 an unsupported KMDF loader
     * import (OUT names it), -1 unreadable or OUTCAP too small. NULL when
     * the scheme has no rule. */
    int (*foreign)(void *, const char *, char *out, int outCap);
    /* Makes TO from FROM only where no file is, and reads the new file back
     * through the handle that made it, which it holds for remove: 1 made,
     * ID (CAP bytes) its identity; 0 nothing made, or what was made removed
     * again; -1 made, then neither read back nor removed. */
    int (*copy)(void *, const char *from, const char *to, char *id, int cap);
    int (*remove)(void *, const char *path); /* 1 deleted or absent, 0 failed */
    const char *service;
    int (*taken)(void *, const char *name); /* 1 recorded, 0 free, -1 unreadable */
    /* 1 read, 2 read but the file has more than one link, 0 absent, -1
     * unreadable. REMOVE: a removal may follow, so the file is opened with
     * delete rights and held for it; else it is opened for reading only.
     * OUT ends with the ownership token the file's stream holds, read while
     * the file is held, when it holds one. */
    int (*identity)(void *, const char *path, char *out, int cap, int remove);
    int (*stopped)(void *, const char *service); /* 1 stopped, 0 active, -1 unknown */
    /* A transaction's journal: COPYID NULL records the stub copy name, else
     * the copy's verified identity (the name recorded already). 1 recorded, 0 failed. */
    int (*intend)(void *, const char *copyName, const char *copyId);
    /* Read a whole file into a buffer the core frees, or return NULL. */
    unsigned char *(*readFile)(void *, const char *, unsigned long *);
    int (*wks600Classify)(void *, const char *, int *, char *); /* native PE only */
} HcAdoption;

#define HC_REPORT_NAME "WkNdis51ReportVersion"
#define HC_ADOPT_REPORT 8

/* The identity text HOSTCTL writes for a stub copy: decimal size and two
 * eight-digit content hashes, then the volume serial number (eight digits)
 * and the file index (sixteen digits, high word first), then the ownership
 * token (sixteen digits) the copy's stream holds, each part after a dash
 * and every hex digit lowercase; at most 69 characters, as the size has
 * at most eight digits. A volume with no streams gives no token. Records
 * an earlier HOSTCTL wrote hold the content part alone, or the content
 * and the index: still valid, but the first names no file and neither
 * proves the copy the kit's own. The WDM 1.20 scheme records the content
 * part alone (hcIdentityContent), the form record 0039 defines. */
#define HC_IDENTITY_CAP 80

static int hcIdentityHex(const char *text, int digits)
{
    int i;
    for (i = 0; i < digits; ++i)
        if (!((text[i] >= '0' && text[i] <= '9') || (text[i] >= 'a' && text[i] <= 'f'))) return 0;
    return 1;
}

/* 3 the whole form with the token, 2 the content and the index, 1 the
 * content part alone, 0 none of these. */
static int hcIdentityForm(const char *text)
{
    int digits = 0;
    while (text[digits] >= '0' && text[digits] <= '9') ++digits;
    if (digits < 1 || digits > 8 || text[digits] != '-') return 0;
    text += digits + 1;
    if (!hcIdentityHex(text, 8) || text[8] != '-' || !hcIdentityHex(text + 9, 8)) return 0;
    text += 17;
    if (!*text) return 1;
    if (text[0] != '-' || !hcIdentityHex(text + 1, 8) || text[9] != '-' || !hcIdentityHex(text + 10, 16)) return 0;
    text += 26;
    if (!*text) return 2;
    return (text[0] == '-' && hcIdentityHex(text + 1, 16) && !text[17]) ? 3 : 0;
}

static int hcIdentityText(const char *text)
{
    return hcIdentityForm(text) != 0;
}

/* Only an identity with the volume and file index names one file. */
static int hcIdentityHasIndex(const char *text)
{
    return hcIdentityForm(text) >= 2;
}

/* Only an identity with the ownership token proves the file the copy the
 * kit made: a file index can be given again to another file. */
static int hcIdentityHasToken(const char *text)
{
    return hcIdentityForm(text) == 3;
}

/* What ID, the identity read back from a copy just given TOKEN, says of
 * it: 1 it holds TOKEN (the copy is the kit's own), 0 it holds no token
 * (kept, never deleted automatically), -1 it holds another token. */
static int hcIdentityTokenIs(const char *id, const char *token)
{
    if (!hcIdentityHasToken(id)) return 0;
    return !strcmp(id + strlen(id) - 16, token) ? 1 : -1;
}

/* What becomes of a copy just given a token: WRITTEN is the stream
 * write's result (1 written and flushed, 0 no stream made, -1 the write or
 * its flush failed), MINE hcIdentityTokenIs of the identity read back.
 * 1 the copy is the kit's own (its token written and read back), 0 kept
 * with no token (never deleted automatically), -1 refused and removed: a
 * token read back after a failed write proves nothing, and another token
 * is not this run's. */
static int HcStubTokenOutcome(int written, int mine)
{
    if (mine == 0) return 0;
    return written == 1 && mine == 1 ? 1 : -1;
}

/* Whether ACTUAL, an identity just read, begins with the first N
 * characters of RECORDED as whole parts. */
static int hcIdentityPrefix(const char *recorded, size_t n, const char *actual)
{
    return !strncmp(recorded, actual, n) && (actual[n] == '-' || !actual[n]);
}

/* Whether ACTUAL, an identity just read, is the one RECORDED: every part
 * the record holds (a shorter record, an earlier HOSTCTL's, its own parts). */
static int hcIdentitySame(const char *recorded, const char *actual)
{
    return hcIdentityPrefix(recorded, strlen(recorded), actual);
}

/* Whether ACTUAL holds the content part (size and hashes) of RECORDED. */
static int hcIdentityContentSame(const char *recorded, const char *actual)
{
    const char *dash = strchr(recorded, '-');
    return dash && hcIdentityPrefix(recorded, (size_t)(dash - recorded) + 18, actual);
}

/* Cuts ID, a well-formed identity, to its content part (size and the two
 * hashes): the record the WDM 1.20 scheme keeps (record 0039), which an
 * earlier HOSTCTL compares whole. */
static void hcIdentityContent(char *id)
{
    char *dash = strchr(id, '-');
    if (dash && strlen(dash) > 18 && dash[18] == '-') dash[18] = 0;
}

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

static const char *hcPathLeaf(const char *path)
{
    const char *leaf = path;
    for (; *path; ++path)
        if (*path == '\\' || *path == '/' || *path == ':') leaf = path + 1;
    return leaf;
}

/* An ordinary driver leaf must not resolve to a DOS device even if
 * the supplied path includes System32\Drivers or a file extension. */
static int hcWks600DosDevice(const char *leaf)
{
    char device[8];
    const char *dot = strchr(leaf, '.');
    size_t length = dot ? (size_t)(dot - leaf) : strlen(leaf);
    while (length && leaf[length - 1] == ' ') --length;
    if (length >= sizeof(device)) return 0;
    memcpy(device, leaf, length);
    device[length] = 0;
    if (hcSame(device, "CON") || hcSame(device, "PRN") || hcSame(device, "AUX") ||
        hcSame(device, "NUL") || hcSame(device, "CONIN$") || hcSame(device, "CONOUT$"))
        return 1;
    if (length != 4 || device[3] < '1' || device[3] > '9') return 0;
    device[3] = 0;
    return hcSame(device, "COM") || hcSame(device, "LPT");
}

/* A native absolute path is accepted only under the same Drivers directory
 * in which the stub opens the adopted image. */
static const char *hcWks600Driver(const char *path, const char *drivers)
{
    const char *leaf = hcDriverName(path);
    size_t i, n = strlen(drivers);
    if (!leaf) {
        if (!strncmp(path, "\\??\\", 4)) path += 4;
        if (strlen(path) <= n || path[n] != '\\') return NULL;
        for (i = 0; i < n; ++i)
            if (hcLower(path[i]) != hcLower(drivers[i])) return NULL;
        leaf = hcDriverName(path + n + 1);
        if (leaf != path + n + 1) return NULL;
    }
    n = strlen(leaf);
    if (n > 255 || leaf[0] == '.' || leaf[n - 1] == '.' || leaf[n - 1] == ' ' ||
        strstr(leaf, "..") || hcWks600DosDevice(leaf)) return NULL;
    for (i = 0; i < n; ++i)
        if ((unsigned char)leaf[i] < 32 || strchr("<>|?*%", leaf[i])) return NULL;
    return leaf;
}

#define HC_NT_PATH_CAP 260
#define HC_WKS600_NAME_CAP 256

static int hcWks600ServiceName(const char *service)
{
    size_t i, n;
    if (!service || !(n = strlen(service)) || n + 12 >= HC_WKS600_NAME_CAP ||
        service[n - 1] == ' ' || service[n - 1] == '.' || strstr(service, "..")) return 0;
    for (i = 0; i < n; ++i)
        if ((unsigned char)service[i] < 32 || (unsigned char)service[i] > 126 ||
            strchr("<>:\\/\"|?*%", service[i])) return 0;
    return 1;
}

static int hcWks600CopyName(const char *service, char kind, char name[HC_WKS600_NAME_CAP])
{
    if (!hcWks600ServiceName(service)) return 0;
    sprintf(name, "WKS600%c_%s.SYS", kind, service);
    return 1;
}

/* Return the variant of a per-service leaf, optionally checking its service. */
static int hcIsWks600Copy(const char *name, const char *service)
{
    size_t n = strlen(name);
    char prefix[7], recorded[HC_WKS600_NAME_CAP];
    int kind;
    if (n <= 12 || n >= HC_WKS600_NAME_CAP || name[7] != '_' ||
        !hcSame(name + n - 4, ".SYS")) return 0;
    memcpy(prefix, name, 6);
    prefix[6] = 0;
    if (!hcSame(prefix, "WKS600")) return 0;
    kind = hcLower(name[6]);
    if (kind != 'l' && kind != 'u') return 0;
    if (!service) return 1;
    /* Use the recorded leaf for release, including names from earlier builds
     * that accepted trailing spaces in a service name. */
    memcpy(recorded, name + 8, n - 12);
    recorded[n - 12] = 0;
    return hcSame(recorded, service);
}

static int HcWks600VistaProtected(const char *service)
{
    return hcSame(service, "WdfLdr") || hcSame(service, "Wdf01000");
}

static void hcSha256Text(const void *data, size_t size, char out[65])
{
    static const char hex[] = "0123456789abcdef";
    unsigned char hash[32];
    unsigned i;
    WkSha256(data, size, hash);
    for (i = 0; i < sizeof(hash); ++i) {
        out[i * 2] = hex[hash[i] >> 4];
        out[i * 2 + 1] = hex[hash[i] & 15];
    }
    out[64] = 0;
}

static int hcSha256Identity(const char *id)
{
    return strlen(id) == 64 && hcIdentityHex(id, 64);
}

static const char hcWdmCopyLead[] = "WK", hcWdmCopyKinds[] = "LUA";
static const char hcWdm600CopyLead[] = "W6", hcWdm600CopyKinds[] = "LU";
static const char hcNdisCopyLead[] = "WN", hcNdisCopyKinds[] = "NUK";

static int hcIsStubCopy(const char *name, const char *lead, const char *kinds)
{
    int i, kind, c;
    if (strlen(name) != 12 || hcLower(name[0]) != hcLower(lead[0]) ||
        hcLower(name[1]) != hcLower(lead[1]) || !hcSame(name + 8, ".SYS")) return 0;
    kind = hcLower(name[2]);
    if (kind != hcLower(kinds[0]) && kind != hcLower(kinds[1]) && kind != hcLower(kinds[2])) return 0;
    for (i = 3; i < 8; ++i) {
        c = hcLower(name[i]);
        if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return 0;
    }
    return 1;
}

static int hcPickStubCopy(const HcAdoption *ops, const char *drivers, const char *lead, char kind,
                          char name[13], char path[HC_PATH_CAP])
{
    static const char hex[] = "0123456789ABCDEF";
    const unsigned char *p = (const unsigned char *)ops->service;
    unsigned long hash = 2166136261UL;
    unsigned probe;
    int i, taken;

    for (; *p; ++p) hash = ((hash ^ hcLower(*p)) * 16777619UL) & 0xFFFFFFFFUL;
    strcpy(name, "00000000.SYS");
    name[0] = lead[0];
    name[1] = lead[1];
    name[2] = kind;
    for (probe = 0; probe < 256; ++probe) {
        unsigned long digits = (hash + probe) & 0xFFFFFUL;
        for (i = 7; i >= 3; --i) {
            name[i] = hex[digits & 0xFUL];
            digits >>= 4;
        }
        if (!hcJoin(path, drivers, name)) return 0;
        if (ops->exists(ops->context, path) == 1) continue;
        taken = ops->taken(ops->context, name);
        if (taken <= 0) return taken < 0 ? -1 : 1;
    }
    return 0;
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

static const char *hcWhyCopy(const char *message, const char *name, const char *suffix)
{
    hcWhy2(message, "; ");
    strcat(hcWhy, name);
    strcat(hcWhy, suffix);
    return hcWhy;
}

static int hcServiceStopped(const HcAdoption *ops, const char **why)
{
    int stopped = ops->stopped && ops->service ? ops->stopped(ops->context, ops->service) : -1;
    if (stopped == 1) return 1;
    *why = stopped == 0 ? "service is running or starting; stop it first" : "cannot query the service state";
    return 0;
}

/* One loader-stub adoption: the value names and stubs a scheme shares and
 * the checks a record adds. Both schemes refuse a service already adopted
 * by either. The NDIS 5.1 scheme (record 0044, section 3.4) also clears its
 * report override. The WDM 1.20 scheme (record 0039, section 3.2) also
 * requires its supplement and checks Start and the imported modules. */
typedef struct {
    const char *valueName[3];        /* ImagePath, saved ImagePath, image name */
    const char *stubL, *stubU, *stubK, *stubA;   /* this scheme's stubs */
    const char *otherStubL, *otherStubU, *otherStubK;   /* the other scheme's stubs, or NULL */
    const char *otherSaved, *otherImage;   /* the other scheme's saved and image values, or NULL */
    const char *supplement;          /* the supplement the stubs import, or NULL */
    int checkStart;                  /* 1: read and check Start (0 boot start refused) */
    int checkImports;                /* 1: the module rule (ops->foreign) */
    const char *copyValue;            /* private stub file name, or NULL */
    const char *copyIdValue;          /* private stub file identity, or NULL */
    const char *report;              /* per-adapter override, or NULL */
    const char *copyLead, *copyKinds; /* two lead letters, three kinds in stub order */
    /* 1 (NDIS 5.1, record 0044): a copy is recorded with its file index,
     * and deleted only on its whole identity with its ownership token and a
     * single link. 0 (WDM 1.20, record 0039): the copy is recorded by its
     * content part alone, which decides. */
    int strictCopy;
    int perService;                 /* WKS600 uses the service leaf and SHA-256 */
} HcAdopt;

static const char hcAdoptMissingUsbd[] = "USBD.SYS is missing from System32\\Drivers; "
                                        "the chosen loader stub imports it and could not load";

/* Setup can continue when only the selected stub's USBD import is missing. */
static int HcAdoptExitCode(int result, const char *why)
{
    if (result == 1) return 0;
    return why == hcAdoptMissingUsbd ? 3 : 1;
}

/* Whether the driver path PATH names one of D's own loader stubs, or with
 * COPIES also a private stub copy of D's scheme: what a live ImagePath of
 * an adoption by D names. */
static int hcAdoptOwnStub(const HcAdopt *d, const char *path, int copies)
{
    const char *name = hcDriverName(path);
    return name && (hcSame(name, d->stubL) || hcSame(name, d->stubU) ||
                    (d->stubK && hcSame(name, d->stubK)) ||
                    (d->stubA && hcSame(name, d->stubA)) ||
                    (copies && d->copyLead && hcIsStubCopy(name, d->copyLead, d->copyKinds)));
}

static const char hcAdoptMismatch[] = "saved adoption or current ImagePath does not match this stub";


static int hcAdoptStub(const HcAdopt *d, const char *name)
{
    return hcIsStubCopy(name, hcWdmCopyLead, hcWdmCopyKinds) ||
           hcIsStubCopy(name, hcWdm600CopyLead, hcWdm600CopyKinds) ||
           hcIsStubCopy(name, hcNdisCopyLead, hcNdisCopyKinds) ||
           hcIsWks600Copy(name, NULL) || hcSame(name, "WKS600L.SYS") || hcSame(name, "WKS600U.SYS") ||
           hcSame(name, "WKW120A.SYS") || hcSame(name, d->stubL) || hcSame(name, d->stubU) ||
           (d->stubK && hcSame(name, d->stubK)) ||
           (d->otherStubK && hcSame(name, d->otherStubK)) ||
           (d->otherStubL && hcSame(name, d->otherStubL)) ||
           (d->otherStubU && hcSame(name, d->otherStubU));
}

/* A loader stub of either scheme (WKW120*.SYS covers the WDM 1.20 stubs and
 * supplement) or a private copy of one. */
static int hcLoaderStub(const HcAdopt *d, const char *name)
{
    size_t n = strlen(name);
    char lead[7];
    if (hcAdoptStub(d, name)) return 1;
    if (n < 10) return 0;
    memcpy(lead, name, 6);
    lead[6] = 0;
    return hcSame(lead, "WKW120") && hcSame(name + n - 4, ".SYS");
}

/* WkNdis51Image as the NT loader stub takes it (src/ndis/wkn51.c, the image
 * value's checks): REG_SZ, 1 to 255 characters, no backslash, slash or
 * colon, no leading or doubled dot. */
static const char *hcNtImage(const HcValue *v)
{
    const char *name = (const char *)v->data;
    unsigned long i, n;
    if (!hcString(v) || v->type != 1 || v->size > 256) return NULL;
    n = v->size - 1;
    for (i = 0; i < n; ++i) {
        char c = name[i];
        if (c == '\\' || c == '/' || c == ':') return NULL;
        if (c == '.' && (!i || name[i - 1] == '.')) return NULL;
    }
    return name;
}

/* The one rule for the driver leaf an NDIS 5.1 binding loads, which
 * adoption holds before any write and settle holds of a binding it finds:
 * the loader stub's own rule for the image value (hcNtImage), and no loader
 * stub or stub copy of either scheme. */
static int hcBoundLeaf(const HcAdopt *d, const char *leaf)
{
    HcValue v;
    size_t n = strlen(leaf);
    if (n + 1 > sizeof(v.data)) return 0;
    memset(&v, 0, sizeof(v));
    v.present = 1;
    v.type = 1;
    v.size = (unsigned long)n + 1;
    memcpy(v.data, leaf, n + 1);
    return hcNtImage(&v) && !hcLoaderStub(d, leaf);
}

/* The adopted driver the stub loads: WkNdis51Image a leaf by hcBoundLeaf's
 * rule, equal (case aside) to the driver name hcDriverName, the parser
 * adoption takes it with, reads from the saved ImagePath, so that a saved
 * path outside System32\Drivers is no binding. */
static int hcAdoptBound(const HcAdopt *d, const HcValue *saved, const HcValue *image)
{
    const char *name = hcNtImage(image), *leaf;
    if (!name || !hcString(saved) || !(leaf = hcDriverName((const char *)saved->data))) return 0;
    return hcSame(name, leaf) && hcBoundLeaf(d, leaf);
}

/* The transaction's journal gets the stub copy name before the copy is made
 * or deleted, and the copy's identity once it is verified, before any
 * service value changes: recovery deletes a leftover copy only when its
 * identity is the one recorded. */
static int hcAdoptIntend(const HcAdoption *ops, const char *name, const char *id, const char **why)
{
    if (!ops->intend || ops->intend(ops->context, name, id)) return 1;
    *why = id ? "cannot record the stub copy identity in the journal" : "cannot record the stub copy name; nothing changed";
    return 0;
}

/* 1 success, 0 refused/failed, -1 rollback or transaction cleanup failed. WHY is printable. */
static int HcAdoptCore(const HcAdoption *ops, const HcAdopt *d, const char *drivers,
                       int release, const char **why)
{
    static const int valueIndex[] = {0, 1, 2, 6, 7, HC_ADOPT_REPORT};
    enum { COPY_SLOT = 3, COPY_ID_SLOT = 4, reportSlot = 5 };
    HcValue before[6], after[6]; /* ImagePath, saved path, image, copy, identity and report */
    HcValue start, other[2];
    int order[6], count = 3, i, n = 0, usb = 0, wdf = 0, rollback = 1, keepId = 0;
    int kmdfCopyOnly = d->copyLead == hcWdm600CopyLead;
    int copy = d->copyValue != NULL;
    const char *name, *stub = NULL;
    const char *copyNote = NULL;
    static const char deleteFailed[] = " could not be deleted; delete it by hand";
    char path[HC_PATH_CAP], module[HC_IMPORT_CAP], copyPath[HC_PATH_CAP], copyName[HC_WKS600_NAME_CAP];
    int deleteError = 0;
    copyName[0] = 0;
    if (d->perService && !release && !hcWks600ServiceName(ops->service)) {
        *why = "invalid or too long service name for a WKS600 copy";
        return 0;
    }
    *why = "cannot read service values";
    memset(before, 0, sizeof(before));
    memset(&start, 0, sizeof(start));
    memset(other, 0, sizeof(other));
    if (d->copyValue) {
        int r;
        r = ops->read(ops->context, valueIndex[COPY_SLOT], &before[COPY_SLOT]);
        if (r < 0) return 0;
        before[COPY_SLOT].present = r;
        if (!release && d->perService &&
            (r || ops->read(ops->context, valueIndex[COPY_ID_SLOT], &before[COPY_ID_SLOT]) != 0)) {
            *why = "an existing or unreadable stub copy record prevents adoption";
            return 0;
        }
        if (!release && r) {
            *why = "service is already adopted";
            return 0;
        }
        if (release && r && (!ops->identity || !ops->remove)) {
            *why = "the stub copy of this service is managed on Windows 2000 only; nothing changed";
            return 0;
        }
    }
    for (i = 0; i < 3; ++i) {
        int r = ops->read(ops->context, i, &before[i]);
        if (r < 0) return 0;
        before[i].present = r;
    }
    if (d->report) {
        int r = ops->read(ops->context, HC_ADOPT_REPORT, &before[reportSlot]);
        if (r < 0) return 0;
        before[reportSlot].present = r;
    }
    memcpy(after, before, sizeof(after));
    if (release) {
        const char *live = hcString(&before[0]) && d->perService
                         ? hcWks600Driver((const char *)before[0].data, drivers) : NULL;
        if (before[COPY_SLOT].present) {
            HcValue *id = &before[COPY_ID_SLOT];
            char *currentId = (char *)after[COPY_ID_SLOT].data;
            int r;
            const char *current = (const char *)before[0].data;
            name = (const char *)before[COPY_SLOT].data;
            *why = "recorded stub copy does not match ImagePath";
            if (before[COPY_SLOT].type != 1 || !hcString(&before[COPY_SLOT]) ||
                !hcString(&before[0])) return 0;
            if (d->perService) {
                const char *leaf = hcWks600Driver(current, drivers);
                if (!leaf || !hcSame(name, leaf) || !hcIsWks600Copy(name, ops->service)) return 0;
            } else if (!hcIsStubCopy(name, d->copyLead, d->copyKinds) ||
                       !hcJoin(path, "System32\\Drivers", name) || !hcSame(path, current)) return 0;
            if (!hcServiceStopped(ops, why)) return 0;
            *why = "cannot read service values";
            r = ops->read(ops->context, valueIndex[COPY_ID_SLOT], id);
            /* A value that cannot be read cannot be saved for a rollback either:
             * it is not touched, no file is opened, and the copy is left. */
            if (d->perService) {
                *why = "cannot verify the service's stub copy";
                id->present = r == 1;
                if (!id->present || id->type != 1 || !hcString(id) ||
                    !hcSha256Identity((const char *)id->data) ||
                    !hcJoin(copyPath, drivers, name) || strlen(copyPath) >= HC_NT_PATH_CAP) return 0;
                if (!ops->taken || ops->taken(ops->context, name) != 0) return 0;
                r = ops->identity(ops->context, copyPath, currentId, sizeof(after[COPY_ID_SLOT].data), 1);
                if (r == 0) copyNote = " was already gone";
                else if (r != 1 || strcmp((const char *)id->data, currentId)) return 0;
            } else if (r < 0) {
                copyNote = " has an identity that could not be read and was left";
                keepId = 1;
            } else {
                id->present = r;
            }
            if (!d->perService && r >= 0 && (id->type != 1 || !hcString(id) || !hcIdentityText((const char *)id->data))) {
                copyNote = " has no recorded identity and was left";
            } else if (!d->perService && r >= 0) {
                const char *recorded = (const char *)id->data;
                int identity;
                *why = "cannot read the recorded stub copy";
                if (!hcJoin(copyPath, drivers, name)) return 0;
                identity = ops->identity(ops->context, copyPath, currentId, sizeof(after[COPY_ID_SLOT].data), 1);
                /* Strict: deleted only when the record names this very file
                 * (its volume and file index), the file shows the recorded
                 * ownership token and no other name links to it. Else the
                 * content recorded decides (record 0039). */
                if (!identity) copyNote = " was already gone";
                else if (identity < 0) copyNote = " could not be read and was left";
                else if (!d->strictCopy) {
                    if (!hcIdentityContentSame(recorded, currentId)) copyNote = " is not the recorded copy and was left";
                } else if (identity > 1) copyNote = " has more than one link and was left";
                else if (!hcIdentityHasIndex(recorded))
                    copyNote = " has a recorded identity that names no file and was left";
                else if (!hcIdentityHasToken(recorded))
                    copyNote = " has no recorded ownership token and was left; delete it by hand if it is the "
                               "kit's stub copy";
                else if (strcmp(currentId, recorded))
                    copyNote = hcIdentityPrefix(recorded, strlen(recorded) - 17, currentId) ?
                               " does not hold the recorded ownership token and was left" :
                               " is not the recorded copy and was left";
            }
            strcpy(copyName, name);
            after[COPY_SLOT].present = after[COPY_ID_SLOT].present = 0;
            if (!keepId) order[count++] = COPY_ID_SLOT;
            order[count++] = COPY_SLOT;
        } else if (copy && !kmdfCopyOnly && !hcServiceStopped(ops, why)) {
            /* Record 0088 allows release of shared 6.00 stubs regardless of service state. */
            return 0;
        }
        hcWhy2("no saved ", d->valueName[1]);
        *why = hcWhy;
        if (!before[1].present) return 0;
        *why = "saved ImagePath is not a string";
        if (!hcString(&before[1])) return 0;
        *why = hcAdoptMismatch;
        name = d->perService ? hcWks600Driver((const char *)before[1].data, drivers)
                             : hcDriverName((const char *)before[1].data);
        if (!before[COPY_SLOT].present) {
            if (d->perService) {
                if (!live || (!hcSame(live, d->stubL) && !hcSame(live, d->stubU))) return 0;
            } else if (!hcString(&before[0]) || !hcAdoptOwnStub(d, (const char *)before[0].data, 0)) return 0;
        }
        if (!name || !hcString(&before[2]) || !hcSame(name, (const char *)before[2].data) ||
            (d->perService && (before[2].type != 1 || hcAdoptStub(d, name)))) return 0;
        after[0] = before[1];
        after[1].present = after[2].present = 0;
        order[0] = 0; order[1] = 2; order[2] = 1;
        /* Only a copy this release deletes is journaled, with the identity
         * just verified; a copy it leaves gets no name recovery could delete. */
        if (copyName[0] && !copyNote &&
            (!hcAdoptIntend(ops, copyName, NULL, why) ||
             !hcAdoptIntend(ops, copyName, (const char *)after[COPY_ID_SLOT].data, why))) {
            *why = "cannot record the stub copy in the journal; nothing changed";
            return 0;
        }
    } else {
        if (d->otherSaved) {
            for (i = 0; i < 2; ++i) {
                int r = ops->read(ops->context, 4 + i, &other[i]);
                if (r < 0) return 0;
                other[i].present = r;
            }
        }
        *why = "ImagePath is not a supported driver path";
        if (!hcString(&before[0])) return 0;
        name = d->perService ? hcWks600Driver((const char *)before[0].data, drivers)
                             : hcDriverName((const char *)before[0].data);
        if (!name) return 0;
        *why = "service is already adopted";
        if (hcAdoptStub(d, name) || (d->stubA && hcSame(name, d->stubA)) ||
            before[1].present || before[2].present ||
            (d->otherSaved && other[0].present) ||
            (d->otherImage && other[1].present)) return 0;
        /* A transaction's recovery settles an NDIS 5.1 binding by
         * hcBoundLeaf, so a leaf it would refuse is never adopted. */
        *why = "ImagePath is not a supported driver path";
        if (d->copyLead == hcNdisCopyLead && !hcBoundLeaf(d, name)) return 0;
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
        if (d->perService) {
            int imports;
            *why = "driver image does not match the native PE machine or has invalid imports";
            if (!ops->wks600Classify || strlen(path) >= HC_NT_PATH_CAP) return 0;
            imports = ops->wks600Classify(ops->context, path, &usb, module);
            if (imports < 0) return 0;
            if (imports == 2) {
                *why = "this scheme has no AVStream loader stub; a driver importing ks.sys is not supported";
                return 0;
            }
            if (imports == HC_IMPORT_BAD_KMDF) {
                hcWhy2("unsupported wdfldr.sys import: ", module);
                *why = hcWhy;
                return 0;
            }
            if (imports == HC_IMPORT_FOREIGN) {
                hcWhy2("the driver image imports ", module);
                strcat(hcWhy, ", which is not supported");
                *why = hcWhy;
                return 0;
            }
            stub = usb ? d->stubU : d->stubL;
        } else {
            if (d->stubK && (wdf = ops->imports(ops->context, path, "wdfldr.sys")) < 0) return 0;
            if (wdf) stub = d->stubK;
            else {
                if ((usb = ops->imports(ops->context, path, "usbd.sys")) < 0) return 0;
                stub = usb ? d->stubU : d->stubL;
            }
        }
        if (d->checkImports) {
            int fr = ops->foreign(ops->context, path, module, sizeof(module));
            *why = "driver image cannot be read as PE32";
            if (fr < 0) return 0;
            if (fr == HC_IMPORT_KS) {
                /* A scheme with no AVStream stub (WDM 6.00, record 0088,
                 * section 4.3) refuses a KS driver before a stub is chosen. */
                *why = "this scheme has no AVStream loader stub; a driver importing ks.sys is not supported";
                if (!d->stubA) return 0;
                *why = "the AVStream loader stub requires a driver importing ks.sys and usbd.sys";
                if (!usb) return 0;
                stub = d->stubA;
            }
            if (fr == HC_IMPORT_FOREIGN) {
                hcWhy2("the driver image imports ", module);
                strcat(hcWhy, ", which is not supported");
                *why = hcWhy;
                return 0;
            }
            if (fr == HC_IMPORT_BAD_KMDF) {
                hcWhy2("unsupported wdfldr.sys import: ", module);
                *why = hcWhy;
                return 0;
            }
            /* Both L and U already bind KMDF. The 6.00 path needs a
             * private copy for KMDF clients while keeping its shared stubs
             * for the ordinary WDM adoption defined in record 0088. */
            if (kmdfCopyOnly) copy = fr == HC_IMPORT_KMDF;
        }
        if (!hcJoin(path, drivers, stub) || ops->exists(ops->context, path) != 1) {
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
            if (!hcJoin(copyPath, drivers, d->supplement) || ops->exists(ops->context, copyPath) != 1) {
                hcWhy2(d->supplement, " is missing from System32\\Drivers");
                *why = hcWhy;
                return 0;
            }
        }
        /* Only the plain loader stub of each scheme omits the USBD import. The check
         * judges the chosen stub, which a private copy repeats, and comes before any
         * copy is made or value written. */
        if (stub != d->stubL) {
            int usbd = hcJoin(copyPath, drivers, "USBD.SYS") ? ops->exists(ops->context, copyPath) : -1;
            if (usbd < 0) {
                *why = "cannot check for USBD.SYS in System32\\Drivers";
                return 0;
            }
            if (usbd == 0) {
                *why = hcAdoptMissingUsbd;
                return 0;
            }
        }
        if (copy) {
            HcValue *id = &after[COPY_ID_SLOT];
            int r;
            if (!ops->copy || !ops->remove || !ops->service || !*ops->service) {
                *why = "stub adoption requires copy and remove operations and a service name";
                return 0;
            }
            *why = "cannot read the other services' stub copy names";
            if (!ops->taken) return 0;
            if (d->perService) {
                char otherName[HC_WKS600_NAME_CAP], otherPath[HC_PATH_CAP];
                *why = "stub copy path is too long";
                if (!hcWks600CopyName(ops->service, stub == d->stubL ? 'L' : 'U', copyName) ||
                    !hcJoin(copyPath, drivers, copyName) || strlen(copyPath) >= HC_NT_PATH_CAP ||
                    strlen(path) >= HC_NT_PATH_CAP ||
                    !hcWks600CopyName(ops->service, stub == d->stubL ? 'U' : 'L', otherName) ||
                    !hcJoin(otherPath, drivers, otherName)) return 0;
                *why = "stub copy path is occupied or cannot be checked";
                if (ops->exists(ops->context, copyPath) != 0 || ops->taken(ops->context, copyName) != 0 ||
                    ops->exists(ops->context, otherPath) != 0 || ops->taken(ops->context, otherName) != 0)
                    return 0;
                r = 1;
            } else {
                r = hcPickStubCopy(ops, drivers, d->copyLead,
                                   d->copyKinds[stub == d->stubL ? 0 : stub == d->stubU ? 1 : 2],
                                   copyName, copyPath);
            }
            if (r < 0) return 0;
            *why = "no free stub copy name in System32\\Drivers";
            if (!r) return 0;
            *why = "cannot read service values";
            r = ops->read(ops->context, valueIndex[COPY_ID_SLOT], &before[COPY_ID_SLOT]);
            if (r < 0) return 0;
            before[COPY_ID_SLOT].present = r;
            if (!hcServiceStopped(ops, why)) return 0;
            if (!hcAdoptIntend(ops, copyName, NULL, why)) return 0;
            *why = "the stub copy could not be made";
            /* Copy creates the file only where none is, so a file there is
             * another party's: left. It reads the new file back through
             * the handle that made it, which it holds through the commit or
             * the rollback, so the identity recorded is that of the file
             * this adoption made, whatever is put at its name meanwhile. */
            r = ops->copy(ops->context, path, copyPath, (char *)id->data, sizeof(id->data));
            if (!r) {
                if (ops->exists(ops->context, copyPath) == 1)
                    *why = hcWhyCopy(*why, copyName, " is a file this adoption did not make and was left");
                return 0;
            }
            *why = "the stub copy could not be read back";
            if (r < 0) {
                *why = hcWhyCopy(*why, copyName, deleteFailed);
                return ops->intend || d->perService ? -1 : 0;
            }
            /* WDM 1.20 records the content part alone, as before. */
            if (!d->strictCopy && !d->perService) hcIdentityContent((char *)id->data);
            /* Strict: the identity names the file; a token is in it when
             * the volume holds streams, else the copy is never deleted
             * automatically. */
            if (!(d->perService ? hcSha256Identity((const char *)id->data) :
                  d->strictCopy ? hcIdentityHasIndex((const char *)id->data) : hcIdentityText((const char *)id->data)) ||
                !hcAdoptIntend(ops, copyName, (const char *)id->data, why)) {
                if (!ops->remove(ops->context, copyPath)) {
                    *why = hcWhyCopy(*why, copyName, deleteFailed);
                    if (ops->intend || d->perService) return -1;
                }
                return 0;
            }
            id->present = 1; id->type = 1;
            id->size = (unsigned long)strlen((const char *)id->data) + 1;
            after[COPY_SLOT].present = 1; after[COPY_SLOT].type = 1;
            after[COPY_SLOT].size = (unsigned long)strlen(copyName) + 1;
            memcpy(after[COPY_SLOT].data, copyName, after[COPY_SLOT].size);
        }
        after[1] = before[0];
        after[2].present = 1; after[2].type = 1;
        after[2].size = (unsigned long)strlen(name) + 1;
        memcpy(after[2].data, name, after[2].size);
        after[0].present = 1; after[0].type = 2;
        strcpy((char *)after[0].data, "System32\\Drivers\\");
        strcat((char *)after[0].data, copy ? copyName : stub);
        after[0].size = (unsigned long)strlen((char *)after[0].data) + 1;
        order[0] = 1; order[1] = 2;
        if (copy) { order[2] = COPY_ID_SLOT; order[3] = COPY_SLOT; count += 2; }
        order[count - 1] = 0;
    }
    if (before[reportSlot].present) {
        /* On release restore the image first. On adopt clear the stale
         * override before switching to the loader stub. */
        int slot = release ? 1 : 2;
        for (i = count; i > slot; --i) order[i] = order[i - 1];
        order[slot] = reportSlot;
        after[reportSlot].present = 0;
        ++count;
    }
    /* Confirm the service is still stopped after staging or verifying its
     * copy. The adapter holds the SCM lock against SCM starts. A direct
     * kernel load outside the SCM can still race the registry writes. */
    if (d->perService && !hcServiceStopped(ops, why)) {
        if (!release && !ops->remove(ops->context, copyPath)) {
            *why = hcWhyCopy(*why, copyName, deleteFailed);
            return -1;
        }
        return 0;
    }
    for (i = 0; i < count; ++i) {
        int slot = order[i];
        if (!ops->write(ops->context, valueIndex[slot], &after[slot])) break;
        ++n;
        if (d->perService) {
            HcValue verify;
            const HcValue *wanted = &after[slot];
            int read = ops->read(ops->context, valueIndex[slot], &verify);
            if (read != wanted->present ||
                (read == 1 && (verify.type != wanted->type || verify.size != wanted->size ||
                               memcmp(verify.data, wanted->data, wanted->size)))) break;
        }
    }
    if (i == count && d->perService && release && copyName[0] && !copyNote &&
        !(ops->remove(ops->context, copyPath))) deleteError = 1;
    if (i == count && !deleteError) {
        if (release) {
            *why = "released; original ImagePath restored";
            if (!d->perService && copyName[0] && !copyNote && !ops->remove(ops->context, copyPath))
                copyNote = deleteFailed;
            if (copyNote) {
                *why = hcWhyCopy(*why, copyName, copyNote);
                /* A transaction's recovery removes the copy it journaled. */
                if (ops->intend && copyNote == deleteFailed) return -1;
            }
        } else {
            hcWhy2("adopted through ", stub);
            if (copyName[0]) {
                strcat(hcWhy, " (copy ");
                strcat(hcWhy, copyName);
                strcat(hcWhy, ")");
            }
            strcat(hcWhy, "; original ImagePath saved");
            *why = hcWhy;
        }
        return 1;
    }
    while (n) {
        int slot = order[--n];
        /* A release must not point back to a stub with incomplete parameters. */
        if (release && slot == 0 && !rollback) break;
        if (!ops->write(ops->context, valueIndex[slot], &before[slot])) rollback = 0;
    }
    *why = rollback ? (deleteError ? "stub copy could not be deleted; service values restored"
                                    : "registry write failed; service values restored") : "registry write and rollback failed; check service values";
    if (!release && copyName[0]) {
        if (!rollback) *why = hcWhyCopy(*why, copyName, " was left and may be named by ImagePath");
        else if (!ops->remove(ops->context, copyPath)) {
            *why = hcWhyCopy(*why, copyName, deleteFailed);
            if (ops->intend || d->perService) return -1;
        }
    }
    return rollback ? 0 : -1;
}

/* A transaction's apply: 4 for a failed rollback or cleanup (unresolved),
 * else the standalone exit (HcAdoptExitCode), so an adoption skipped as
 * USBD.SYS is missing gives 3. */
static int HcAdoptApplyResult(int core, const char *why)
{
    return core < 0 ? 4 : HcAdoptExitCode(core, why);
}

/* An INF may omit DeviceVxDs or name the same SYS image there. Refuse
 * lists and other bindings rather than replacing an independent VxD. This
 * is the 9x Net class rule; an NT binding's image value is held to
 * hcBoundLeaf's rule instead. */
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

/* The binding a stopped transaction left: 1 ORIGINAL (nothing adopted, the
 * leftovers removed), 2 COMPLETE, 0 UNRESOLVED (nothing changed), -1 a
 * removal failed part way. ImagePath is the last write of an adoption and
 * the first of a release, so it tells which side of the commit a stop fell
 * on; everything is checked before anything is removed. JOURNALCOPY is the
 * stub copy name the transaction recorded before making or deleting the
 * copy, JOURNALID the identity it recorded once the copy was made and read
 * back, or verified for deletion, before any service value changed. A
 * leftover file is deleted only when JOURNALID names a file (its volume
 * and file index, not only its content) with its ownership token and is
 * its current identity, token included, read through the handle identity
 * holds for the removal, and the file has one link; any other file, and
 * every copy on a volume with no streams, is left, to be deleted by hand.
 * Identity and exists only read; with no remove (XP and 2003) the identity
 * is read with no delete rights, and leftovers that need removing leave it
 * UNRESOLVED. RELEASE: the journal records a release (or the undo of an
 * adoption, which is one), whose first write restores ImagePath and whose
 * second deletes the report override; with ImagePath original that release
 * committed, so an override left by a stop between the two is deleted
 * first, as the release would have done. */
static int HcAdoptSettle(const HcAdoption *ops, const HcAdopt *d, const char *drivers,
                         const char *journalCopy, const char *journalId, int release,
                         const char **why)
{
    static const int fields[] = { 0, 2, 1, 7, 6 };
    enum { IMAGE_PATH, IMAGE, SAVED, IDENTITY, COPY };
    HcValue values[5], absent, report;
    int reportLeft = 0;
    const char *current, *leaf, *name = journalCopy, *id = NULL;
    char path[HC_PATH_CAP], imagePath[HC_PATH_CAP], actualId[HC_IDENTITY_CAP];
    int file = 0, there = 0, ours = 0, stubPath, ownStub, i;

    *why = "cannot read service values";
    memset(values, 0, sizeof(values));
    for (i = 0; i < 5; ++i) {
        int present = ops->read(ops->context, fields[i], &values[i]);
        if (present < 0) return 0;
        values[i].present = present;
    }
    *why = "ImagePath is not a string";
    if (!hcString(&values[IMAGE_PATH])) return 0;
    current = (const char *)values[IMAGE_PATH].data;
    leaf = hcPathLeaf(current);
    /* This scheme's stubs only: the other scheme's adoption is an original
     * binding here, and any of this scheme's values beside it is refused below. */
    ownStub = hcSame(leaf, d->stubL) || hcSame(leaf, d->stubU) || (d->stubK && hcSame(leaf, d->stubK));
    stubPath = ownStub || hcIsStubCopy(leaf, d->copyLead, d->copyKinds);

    *why = "invalid or conflicting recorded stub copy name";
    if (values[COPY].present) {
        if (values[COPY].type != 1 || !hcString(&values[COPY])) return 0;
        name = (const char *)values[COPY].data;
        if (*journalCopy && !hcSame(name, journalCopy)) return 0;
    }
    if (*name && !hcIsStubCopy(name, d->copyLead, d->copyKinds)) return 0;

    *why = "invalid recorded stub copy identity";
    if (values[IDENTITY].present) {
        if (values[IDENTITY].type != 1 || !hcString(&values[IDENTITY])) return 0;
        id = (const char *)values[IDENTITY].data;
        if (!hcIdentityText(id) || !*name) return 0;
    }
    if (*journalId && (!hcIdentityText(journalId) || !*name)) return 0;
    if (*name) {
        *why = "cannot verify the recorded stub copy";
        if (!ops->identity || !hcJoin(path, drivers, name)) return 0;
        /* Identity tells a missing file (0) from an unreadable one (-1) and
         * holds the file open, so that a removal removes the file it read. */
        file = ops->identity(ops->context, path, actualId, sizeof(actualId), ops->remove != NULL);
        there = file != 0 || ops->exists(ops->context, path);
        ours = file == 1 && hcIdentityHasToken(journalId) && !strcmp(actualId, journalId);
    }

    if (stubPath) {
        *why = "ImagePath points to a loader stub without a complete binding";
        if (!hcAdoptBound(d, &values[SAVED], &values[IMAGE])) return 0;
        if (values[COPY].present) {
            if (!hcJoin(imagePath, "System32\\Drivers", name) || !hcSame(current, imagePath) ||
                !id || file <= 0 || !hcIdentitySame(id, actualId) ||
                (*journalId && !hcIdentitySame(journalId, actualId))) return 0;
        } else if (!ownStub || *name || !hcJoin(imagePath, "System32\\Drivers", leaf) ||
                   !hcSame(current, imagePath)) {
            /* Else a legacy binding through this scheme's shared stub,
             * with no private copy, which a release still handles. */
            return 0;
        }
        *why = "complete adoption";
        return 2;
    }

    *why = "saved ImagePath does not match the current driver";
    if (values[SAVED].present &&
        (!hcString(&values[SAVED]) || values[SAVED].type != values[IMAGE_PATH].type ||
         strcmp(current, (const char *)values[SAVED].data))) return 0;
    /* Read only for a binding found original, so that an override that
     * cannot be read never holds back a complete one. */
    if (release && d->report) {
        reportLeft = ops->read(ops->context, HC_ADOPT_REPORT, &report);
        if (reportLeft < 0) {
            *why = "cannot read the report override";
            return 0;
        }
    }
    if (values[IMAGE].present || values[SAVED].present ||
        values[IDENTITY].present || values[COPY].present || ours || reportLeft) {
        *why = "the leftovers of this adoption are removed on Windows 2000 only; nothing changed";
        if (!ops->remove) return 0;
        /* ImagePath names the original image here, so no stub of this
         * binding runs; a loaded copy fails its removal below (-1). */
        memset(&absent, 0, sizeof(absent));
        *why = "could not remove the report override left by the release";
        if (reportLeft && !ops->write(ops->context, HC_ADOPT_REPORT, &absent)) return -1;
        *why = "could not remove leftover service values or stub copy";
        for (i = IMAGE; i <= COPY; ++i)
            if (values[i].present && !ops->write(ops->context, fields[i], &absent)) return -1;
        if (ours && !ops->remove(ops->context, path)) return -1;
    }
    *why = "original binding";
    if (there && !ours)
        *why = hcWhyCopy(*why, name, file > 1 ? " was left, as another name links to it; delete it by hand if it "
                                                "is the kit's stub copy and nothing else uses it" :
                                     " was left, as nothing recorded proves it the copy this transaction made; "
                                     "delete it by hand if it is the kit's stub copy");
    return 1;
}

static const HcAdopt HcNdis51Desc = {
    { "ImagePath", "WkNdis51OriginalImagePath", "WkNdis51Image" },
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS", NULL,
    "WKW120L.SYS", "WKW120U.SYS", NULL,
    "WkW120OriginalImagePath", "WkW120Image",
    NULL, 0, 0, "WkNdis51StubCopy", "WkNdis51StubCopyId", HC_REPORT_NAME,
    hcNdisCopyLead, hcNdisCopyKinds, 1, 0
};

static const HcAdopt HcWdm120Desc = {
    { "ImagePath", "WkW120OriginalImagePath", "WkW120Image" },
    "WKW120L.SYS", "WKW120U.SYS", NULL, "WKW120A.SYS",
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
    "WkNdis51OriginalImagePath", "WkNdis51Image",
    "WKW120.SYS", 1, 1, "WkW120StubCopy", "WkW120StubCopyId", NULL,
    hcWdmCopyLead, hcWdmCopyKinds, 0, 0
};

/* The WDM 6.00 scheme of Windows XP, Server 2003 and Vista, x86 and x64 (record 0088, section
 * 4.3): the same service values, the stubs WKS600L.SYS and WKS600U.SYS, no supplement driver (the
 * stub carries what the system lacks), no AVStream stub. The WdmApproximate level is read by the
 * stub at each load, so no other write is made. The per-service classifier
 * checks imports in place of the legacy AVStream routing flag. */
static const HcAdopt HcWdm600Desc = {
    { "ImagePath", "WkW120OriginalImagePath", "WkW120Image" },
    "WKS600L.SYS", "WKS600U.SYS", NULL, NULL,
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
    "WkNdis51OriginalImagePath", "WkNdis51Image",
    NULL, 1, 0, "WkW120StubCopy", "WkW120StubCopyId", NULL,
    NULL, NULL, 0, 1
};

/* Release private KMDF copies made by the earlier 6.00 scheme. */
static const HcAdopt HcWdm600LegacyDesc = {
    { "ImagePath", "WkW120OriginalImagePath", "WkW120Image" },
    "WKS600L.SYS", "WKS600U.SYS", NULL, NULL,
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
    "WkNdis51OriginalImagePath", "WkNdis51Image",
    NULL, 1, 1, "WkW120StubCopy", "WkW120StubCopyId", NULL,
    hcWdm600CopyLead, hcWdm600CopyKinds, 0, 0
};

static const char hcNetClassKey[] = "System\\CurrentControlSet\\Services\\Class\\Net";

/* A 9x Net instance is one component of the class key. An NT service
 * names its own Parameters key. The caller supplies a 512-byte buffer. */
static int HcNdis51VersionKey(char key[512], const char *target, int win9x)
{
    unsigned i;
    if (win9x) {
        if (strlen(target) != 4) return 0;
        for (i = 0; i < 4; ++i)
            if (target[i] < '0' || target[i] > '9') return 0;
        strcpy(key, hcNetClassKey);
        strcat(key, "\\");
    } else {
        if (!*target || strchr(target, '\\') || strchr(target, '/') || strlen(target) > 400) return 0;
        strcpy(key, "System\\CurrentControlSet\\Services\\");
    }
    strcat(key, target);
    if (!win9x) strcat(key, "\\Parameters");
    return 1;
}

#define HC_NDIS51_SERVICE_CAP 401
#define HC_NDIS51_ID_CAP 200

typedef struct {
    void *context;
    /* next returns an error code, and sets found to zero at the clean end. */
    unsigned long (*next)(void *, unsigned long, char *, int *);
    unsigned long (*identify)(void *, char *, int *);
    unsigned long (*disable)(void *);
    /* enable returns the error code and sets gone if the instance no longer exists. */
    unsigned long (*enable)(void *, char *, int *);
    /* read returns a malloc-owned MULTI_SZ, or size zero for no value. */
    unsigned long (*read)(void *, char **, size_t *);
    unsigned long (*write)(void *, const char *, size_t);
    int (*compare)(const char *, const char *);
    int (*stopped)(void *, const char *);
    unsigned long (*ticks)(void *);
    void (*sleep)(void *, unsigned long);
} HcNdis51DeviceOps;

static int hcNdis51IdsValid(const char *ids, size_t size)
{
    const char *end;
    if (!size) return 1;
    if (!*ids) return size == 1 || (size == 2 && !ids[1]);
    while (*ids) {
        end = memchr(ids, 0, size);
        if (!end || end - ids >= HC_NDIS51_ID_CAP) return 0;
        size -= (size_t)(end - ids) + 1;
        if (!size) return 0;
        ids = end + 1;
    }
    return size == 1;
}

static int hcNdis51Record(const HcNdis51DeviceOps *ops, const char *name,
                          char **ids, size_t *size, const char *id)
{
    const char *entry;
    char *updated;
    size_t used = 0, length = strlen(id) + 1;
    unsigned long error;
    if (*size) {
        for (entry = *ids; *entry; entry += strlen(entry) + 1) {
            if (!ops->compare(entry, id)) return 1;
        }
        used = (size_t)(entry - *ids);
    }
    if (used > 0xffffffffUL - length - 1 ||
        !(updated = malloc(used + length + 1))) {
        printf("ndis51 devices %s: cannot allocate the disabled-device list\n", name);
        return 0;
    }
    if (used) memcpy(updated, *ids, used);
    memcpy(updated + used, id, length);
    updated[used + length] = 0;
    /* Preserve earlier entries and persist this one before changing the node. */
    error = ops->write(ops->context, updated, used + length + 1);
    if (error) {
        printf("ndis51 devices %s: cannot record %s, error %lu\n", name, id, error);
        free(updated);
        return 0;
    }
    free(*ids);
    *ids = updated;
    *size = used + length + 1;
    return 1;
}

static int hcNdis51WaitStopped(const HcNdis51DeviceOps *ops, const char *name)
{
    void *c = ops->context;
    unsigned long start = ops->ticks(c), elapsed, remaining;
    int stopped;
    for (;;) {
        stopped = ops->stopped(c, name);
        if (stopped > 0) return 0;
        if (stopped < 0) {
            printf("ndis51 devices %s: cannot query service state\n", name);
            return 1;
        }
        elapsed = (ops->ticks(c) - start) & 0xffffffffUL;
        if (elapsed >= 15000) break;
        remaining = 15000 - elapsed;
        ops->sleep(c, remaining < 250 ? remaining : 250);
    }
    printf("ndis51 devices %s: service did not stop within 15 seconds\n", name);
    return 3;
}

static int hcNdis51Enable(const HcNdis51DeviceOps *ops, const char *name, char *ids,
                          int keepOnFailure)
{
    void *c = ops->context;
    char *entry, *failed;
    size_t length;
    unsigned long error;
    int gone;
    if (!ids || !*ids) {
        printf("ndis51 devices %s: no disabled devices recorded\n", name);
        return 0;
    }
    for (entry = failed = ids; *entry; entry += length) {
        length = strlen(entry) + 1;
        printf("ndis51 devices %s: enabling %s\n", name, entry);
        error = ops->enable(c, entry, &gone);
        if (gone) {
            printf("ndis51 devices %s: %s is gone, removing it from the disabled-device list\n", name, entry);
            continue;
        }
        printf("ndis51 devices %s: enable %s, result %lu\n", name, entry, error);
        if (error) {
            memmove(failed, entry, length);
            failed += length;
        }
    }
    /* A failed preflight leaves the original recovery record in place. */
    if (keepOnFailure && failed != ids) return 1;
    *failed = 0;
    /* Keep only instances that can be retried. */
    error = ops->write(c, ids, failed == ids ? 0 : (size_t)(failed - ids) + 1);
    if (error) printf("ndis51 devices %s: cannot update the disabled-device list, error %lu\n", name, error);
    return error || failed != ids;
}

static int hcNdis51Disable(const HcNdis51DeviceOps *ops, const char *name,
                           char **ids, size_t *size, int keepRecord)
{
    void *c = ops->context;
    char service[HC_NDIS51_SERVICE_CAP], id[HC_NDIS51_ID_CAP + 1];
    unsigned long index, error;
    size_t previousSize;
    int found, disabled, matches = 0;
    /* A transaction may need to finish stopping an unresolved adoption.
     * Keep its disabled adapters down while adding any remaining devices. */
    if (!keepRecord) {
        if (*size && **ids && hcNdis51Enable(ops, name, *ids, 1)) {
            printf("ndis51 devices %s: cannot clear the pending disabled-device record; no new disables\n", name);
            return 1;
        }
        *size = 0;
    }
    for (index = 0; ; ++index) {
        error = ops->next(c, index, service, &found);
        if (error) {
            printf("ndis51 devices %s: cannot enumerate Net devices, error %lu\n", name, error);
            return 1;
        }
        if (!found) break;
        if (!*service || ops->compare(service, name)) continue;
        matches = 1;
        error = ops->identify(c, id, &disabled);
        if (error) {
            printf("ndis51 devices %s: cannot identify Net device %lu, error %lu\n",
                   name, index, error);
            return 1;
        }
        if (strlen(id) >= HC_NDIS51_ID_CAP) {
            printf("ndis51 devices %s: Net device %lu has an instance ID that is too long\n", name, index);
            return 1;
        }
        if (disabled) continue;
        previousSize = *size;
        if (!hcNdis51Record(ops, name, ids, size, id)) return 1;
        printf("ndis51 devices %s: disabling %s\n", name, id);
        error = ops->disable(c);
        printf("ndis51 devices %s: disable %s, result %lu\n", name, id, error);
        if (error) {
            char checkedId[HC_NDIS51_ID_CAP + 1];
            if (*size != previousSize &&
                (error == 0x17 || (!ops->identify(c, checkedId, &disabled) && !disabled))) {
                /* CR_REMOVE_VETOED or a confirmed unchanged node: undo the append. */
                if (previousSize) (*ids)[previousSize - 1] = 0;
                error = ops->write(c, *ids, previousSize);
                if (error)
                    printf("ndis51 devices %s: could not remove %s from the disabled-device list, error %lu\n",
                           name, id, error);
            }
            return 1;
        }
    }
    if (!matches) {
        printf("ndis51 devices %s: no matching present Net device\n", name);
        return 0;
    }
    return hcNdis51WaitStopped(ops, name);
}

/* KEEPRECORD: a transaction's disable keeps the adapters an earlier run left
 * disabled down instead of enabling them first; its single enable restores them. */
static int HcNdis51DevicesKeep(const HcNdis51DeviceOps *ops, const char *name, int enable, int keepRecord)
{
    char *ids = NULL;
    size_t size = 0;
    unsigned long error = ops->read(ops->context, &ids, &size);
    int result = 1;
    if (error)
        printf("ndis51 devices %s: cannot read the disabled-device list, error %lu\n", name, error);
    else if (!hcNdis51IdsValid(ids, size))
        printf("ndis51 devices %s: invalid disabled-device list\n", name);
    else if (enable)
        result = hcNdis51Enable(ops, name, ids, 0);
    else
        result = hcNdis51Disable(ops, name, &ids, &size, keepRecord);
    free(ids);
    return result;
}

static int HcNdis51Devices(const HcNdis51DeviceOps *ops, const char *name, int enable)
{
    return HcNdis51DevicesKeep(ops, name, enable, 0);
}

enum { HC_N51_RECOVER, HC_N51_ADOPT, HC_N51_RELEASE, HC_N51_VERSION, HC_N51_UNINSTALL, HC_N51_SCAN };
/* The transact exits of the native-load check on Windows 2000 (record 0044,
 * section 3.8): a released miniport would lack an import the system does
 * not export, or whether it would bind could not be established. */
#define HC_N51_NATIVE_MISSING 8
#define HC_N51_NATIVE_UNREADABLE 9
enum { HC_N51_OP, HC_N51_LEVEL, HC_N51_PHASE, HC_N51_COPY, HC_N51_COPY_ID, HC_N51_PENDING, HC_N51_PRIOR,
       HC_N51_FIELDS };

/* copyId: the identity text of a stub copy (hcIdentityText). prior: the
 * rollback record of a level write, empty when none was asked for: the
 * machine-wide level found ("-" none, "0", "1"), then the override found on
 * the migrated service ("-" none, "0", "1"; "." no service migrated), then,
 * in a level journal (op "level") with a migrated service, that service's
 * name; an adoption's migrated service is the journal's own. */
typedef struct {
    char op[8], level[2], phase[8], copy[13], copyId[HC_IDENTITY_CAP], service[HC_NDIS51_SERVICE_CAP];
    char prior[2 + HC_NDIS51_SERVICE_CAP];
} HcNdis51Journal;

/* The machine-wide NDIS level Ndis51ReportVersion (record 0044, section
 * 3.2.1), set by a transaction under its lock. read: 0 with PRIOR "-" (no
 * value), "0" or "1"; nonzero when it cannot be read or holds anything
 * else. write: VALUE "0" or "1", NULL deletes, then a flush; 0 on success
 * (a failure can follow a change that took effect). value: the level asked
 * for, or NULL for none. readOverride and writeOverride (NULL: no migration)
 * do the same for the override WkNdis51ReportVersion of SERVICE's adapters,
 * which Setup's migration to the machine-wide level deletes on Windows 2000
 * and a rollback puts back; a missing service key reads as no override. */
typedef struct {
    void *context;
    int (*read)(void *, char *prior);
    int (*write)(void *, const char *value);
    const char *value;
    int (*readOverride)(void *, const char *service, char *prior);
    int (*writeOverride)(void *, const char *service, const char *value);
} HcNdis51Machine;

/* A journal value read as present: an empty Pending or Prior would read
 * as absent (no journal, or no rollback record), so it is malformed. */
static int HcNdis51JournalValueValid(int field, const char *value)
{
    return *value || (field != HC_N51_PENDING && field != HC_N51_PRIOR);
}

static int hcNdis51PriorChar(char c, int none)
{
    return c == '-' || c == '0' || c == '1' || (none && c == '.');
}

/* LEVEL: J is a level journal, whose record names its migrated service.
 * An empty record is valid here: an adoption asked for no level (a level
 * journal requires one). */
static int hcNdis51PriorValid(const HcNdis51Journal *j, int level)
{
    const char *p = j->prior;
    char path[512];
    if (!*p) return 1;
    if (!hcNdis51PriorChar(p[0], 0) || !hcNdis51PriorChar(p[1], 1)) return 0;
    if (!level || p[1] == '.') return !p[2];
    return HcNdis51VersionKey(path, p + 2, 0);
}

/* The service whose override J's record holds, "" for none. */
static const char *hcNdis51PriorTarget(const HcNdis51Journal *j)
{
    if (!*j->prior || j->prior[1] == '.') return "";
    return strcmp(j->op, "level") ? j->service : j->prior + 2;
}

/* Puts back the machine-wide level and the override J's record found, each
 * flushed: 0 done. */
static int hcNdis51MachineRestore(const HcNdis51Machine *m, const HcNdis51Journal *j)
{
    char value[2];
    const char *target = hcNdis51PriorTarget(j);
    int error;
    if (!*j->prior) return 0;
    value[1] = 0;
    value[0] = j->prior[0];
    error = !m || m->write(m->context, *value != '-' ? value : NULL);
    printf("ndis51 transact %s: machine-wide level put back to %s, result %d\n", j->service,
           *value != '-' ? value : "none", error);
    if (!error && *target) {
        value[0] = j->prior[1];
        error = !m->writeOverride || m->writeOverride(m->context, target, *value != '-' ? value : NULL);
        printf("ndis51 transact %s: override of %s put back to %s, result %d\n", j->service, target,
               *value != '-' ? value : "none", error);
    }
    return error;
}

/* Fills RECORD with the level found and TARGET's override (with TARGET's
 * name when NAMED): 0 done, 1 when either cannot be read or holds anything
 * but 0 or 1. */
static int hcNdis51PriorRead(const HcNdis51Machine *m, const char *target, char *record, int named)
{
    char found[2];
    if (m->read(m->context, found)) return 1;
    record[0] = found[0];
    record[1] = '.';
    record[2] = 0;
    if (*target && m->readOverride && m->writeOverride) {
        if (m->readOverride(m->context, target, found)) return 1;
        record[1] = found[0];
        if (named) strcpy(record + 2, target);
    }
    return 0;
}

typedef struct {
    void *context;
    /* Return 0 on success, except adopted (-1 unreadable, 0 absent, 1 adopted)
     * and the stopped predicates. A NULL journal value means delete. */
    int (*readJournal)(void *, HcNdis51Journal *);
    int (*writeJournal)(void *, int, const char *);
    int (*readOwner)(void *, char *);
    int (*claim)(void *, const char *);
    int (*adopted)(void *, const char *);
    int (*version)(void *, const char *, const char *);
    int (*apply)(void *, const char *, int, int);
    /* Adapts HcNdis51Devices so the caller can acquire and release its
     * device resources for this service on each call. */
    int (*devices)(void *, const char *, int);
    int (*recordedAndStopped)(void *, const char *);
    int (*stopped)(void *, const char *);
    /* Service, journaled copy name and identity, whether the journal records
     * a release, Windows 2000: HcAdoptSettle result. */
    int (*settle)(void *, const char *, const char *, const char *, int, int);
    /* Nonzero while the uninstaller holds its removal marker; NULL: never. */
    int (*removing)(void *);
    /* For uninstall and scan: 0 no miniport is adopted through the loader
     * stubs, 1 one is, 2 the services could not be read; NULL: clear.
     * ALWAYS (scan): scan whatever the kit's Ndis51 mark says. */
    int (*inuse)(void *, int always);
    /* Windows 2000 only, NULL elsewhere: whether the saved original of SERVICE
     * (native) or of every adopted miniport the system would load
     * (nativeAll) binds once released: 0 it does or nothing loads it,
     * HC_N51_NATIVE_MISSING, HC_N51_NATIVE_UNREADABLE. */
    int (*native)(void *, const char *service);
    int (*nativeAll)(void *);
} HcNdis51TransactionOps;

static int hcNdis51JournalWrite(const HcNdis51TransactionOps *ops, const HcNdis51Journal *j)
{
    void *c = ops->context;
    return ops->writeJournal(c, HC_N51_OP, *j->op ? j->op : NULL) ||
           ops->writeJournal(c, HC_N51_LEVEL, j->level) ||
           ops->writeJournal(c, HC_N51_PHASE, j->phase) ||
           (*j->copy && ops->writeJournal(c, HC_N51_COPY, j->copy)) ||
           (*j->copyId && ops->writeJournal(c, HC_N51_COPY_ID, j->copyId)) ||
           (*j->prior && ops->writeJournal(c, HC_N51_PRIOR, j->prior)) ||
           ops->writeJournal(c, HC_N51_PENDING, j->service);
}

static int hcNdis51JournalClear(const HcNdis51TransactionOps *ops, const HcNdis51Journal *j,
                               int restore)
{
    /* The identity before the name: a clear that stops part way leaves a
     * name alone, which deletes nothing, never an identity with no name,
     * which settle refuses. */
    static const int order[] = { HC_N51_PENDING, HC_N51_OP, HC_N51_LEVEL, HC_N51_PHASE, HC_N51_COPY_ID,
                                 HC_N51_COPY };
    unsigned i;
    for (i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        if (ops->writeJournal(ops->context, order[i], NULL)) {
            /* A failed delete or flush may have changed the live key. */
            if (restore && hcNdis51JournalWrite(ops, j))
                printf("ndis51 transact %s: could not restore the journal after a failed clear\n", j->service);
            printf("ndis51 transact %s: could not clear the journal\n", j->service);
            return 4;
        }
    }
    /* Last, and only when there: Pending gone, a level left alone restores nothing. */
    if (*j->prior && ops->writeJournal(ops->context, HC_N51_PRIOR, NULL)) {
        printf("ndis51 transact %s: could not clear the journal\n", j->service);
        return 4;
    }
    printf("ndis51 transact %s: journal cleared\n", j->service);
    return 0;
}

static int hcNdis51Phase(const HcNdis51TransactionOps *ops, HcNdis51Journal *j, const char *phase)
{
    int error = ops->writeJournal(ops->context, HC_N51_PHASE, phase);
    if (!error) strcpy(j->phase, phase);
    printf("ndis51 transact %s: phase %s, result %d\n", j->service, phase, error);
    return error;
}

/* The service a level journal (operation "level") names: recover and the
 * adoption of a service already adopted change the level and no service.
 * The slash keeps it outside the service names HcNdis51VersionKey accepts,
 * so that no service a transaction adopts or releases can carry it. */
static const char hcNdis51LevelService[] = "/machine-wide level";

/* The commit of a level journal, which keeps its rollback record whole
 * until it is done with: the phase "write" becomes "commit", written and
 * flushed, the commit point; then the journal goes, Pending first, and
 * values left after the commit are removed by the next transact (0). When
 * the commit cannot be written (it may have taken effect), the phase
 * becomes "revert", written and flushed, before anything is put back;
 * then both values go back, each flushed, and the journal goes (1). A
 * rollback that cannot be recorded, or a put-back that fails, keeps the
 * journal and its record for recovery (4), whose phase says which way it
 * goes: "commit" keeps the new values, "write" and "revert" put the
 * found ones back. */
static int hcNdis51LevelCommit(const HcNdis51TransactionOps *ops, const HcNdis51Machine *m,
                               HcNdis51Journal *j)
{
    if (!hcNdis51Phase(ops, j, "commit")) {
        if (hcNdis51JournalClear(ops, j, 0))
            printf("ndis51 transact %s: level committed; the next transact removes the journal left\n",
                   j->service);
        return 0;
    }
    if (hcNdis51Phase(ops, j, "revert") || hcNdis51MachineRestore(m, j)) return 4;
    return hcNdis51JournalClear(ops, j, 0) ? 4 : 1;
}

/* The one write of the machine-wide level, for every path that sets it.
 * The level found and TARGET's override are journaled first (the rollback
 * record): OWN, J is not written yet and this write journals itself
 * (operation "level") and commits that journal when it is done; else J, an
 * adoption's journal that holds the record, is written already and stays.
 * Then the level asked for is written and flushed, TARGET's override is
 * deleted and flushed (Setup's migration on Windows 2000; empty: none), and
 * ADAPTER, an explicit level for TARGET (empty: none), is written. On any
 * failure the level and the override found go back, flushed: 1 when that
 * succeeds and the journal is cleared, else 4 with the journal kept, so that
 * recovery puts them back. 0 done (also with no level asked for). */
static int hcNdis51Level(const HcNdis51TransactionOps *ops, HcNdis51Journal *j, const HcNdis51Machine *m,
                         const char *target, const char *adapter, int own)
{
    int result;
    if (!m || !m->value) return 0;
    if (own) {
        memset(j, 0, sizeof(*j));
        strcpy(j->service, hcNdis51LevelService);
        strcpy(j->op, "level");
        strcpy(j->level, m->value);
        strcpy(j->phase, "write");
        if (hcNdis51PriorRead(m, target, j->prior, 1)) {
            printf("ndis51 transact: cannot read the machine-wide level or the override as 0 or 1; "
                   "nothing changed\n");
            *j->prior = 0;
            return 1;
        }
        result = hcNdis51JournalWrite(ops, j);
        printf("ndis51 transact %s: journal level, result %d\n", j->service, result);
        if (result) return hcNdis51JournalClear(ops, j, 0) ? 4 : 1;
    }
    result = m->write(m->context, m->value);
    printf("ndis51 transact %s: machine-wide level %s, result %d\n", j->service, m->value, result);
    if (!result && *hcNdis51PriorTarget(j)) {
        result = m->writeOverride(m->context, target, NULL);
        printf("ndis51 transact %s: override of %s deleted, result %d\n", j->service, target, result);
    }
    if (!result && *adapter) {
        result = ops->version(ops->context, target, adapter);
        printf("ndis51 transact %s: level %s for %s, result %d\n", j->service, adapter, target, result);
    }
    if (result) {
        /* A write or delete can take effect and then fail its flush. */
        if (hcNdis51MachineRestore(m, j)) return 4;
        return hcNdis51JournalClear(ops, j, 0) ? 4 : 1;
    }
    return own ? hcNdis51LevelCommit(ops, m, j) : 0;
}

static int hcNdis51CycleStep(const HcNdis51TransactionOps *ops, const char *name, int enable)
{
    int result = ops->devices(ops->context, name, enable);
    printf("ndis51 transact %s: %s adapters, result %d\n", name, enable ? "enable" : "disable", result);
    return result;
}

/* The native-load check of NAME before a Windows 2000 release changes its
 * ImagePath: 0 to go on, else the transact exit. */
static int hcNdis51Native(const HcNdis51TransactionOps *ops, const char *name, int win2000)
{
    int result = win2000 && ops->native ? ops->native(ops->context, name) : 0;
    if (result)
        printf("ndis51 transact %s: native-load check, result %d; the adoption stays\n", name, result);
    return result;
}

/* The undo of a complete adoption, by a release: refused by the native-load
 * check (4, the stub keeps loading the driver), 4 when the release fails,
 * else 1, the adoption not done. */
static int hcNdis51Undo(const HcNdis51TransactionOps *ops, const char *name, int win2000)
{
    if (hcNdis51Native(ops, name, win2000)) return 4;
    return ops->apply(ops->context, name, 1, win2000) ? 4 : 1;
}

/* A successful undo leaves no completion work for recovery. The journal's
 * operation becomes undo before the undo starts, so that recovery of a stop
 * inside it settles a release (the override the adoption wrote is deleted)
 * and retries the undo rather than complete the adoption. An undo the
 * native-load check refuses leaves the adoption complete and the journal
 * outstanding (4): the stub keeps loading the driver. */
static int hcNdis51Complete(const HcNdis51TransactionOps *ops, HcNdis51Journal *j, const char *name,
                            const char *level, int win2000)
{
    void *c = ops->context;
    if ((!*level || !ops->version(c, name, level)) && !ops->claim(c, name)) return 0;
    printf("ndis51 transact %s: undoing adoption after a completion write failed\n", name);
    if (ops->writeJournal(c, HC_N51_OP, "undo")) {
        printf("ndis51 transact %s: cannot record the undo in the journal\n", name);
        return 4;
    }
    strcpy(j->op, "undo");
    return hcNdis51Undo(ops, name, win2000);
}

/* UNDONE: set when the journaled adoption did not take place (its binding
 * settled original, or its undo finished), so that the level it set goes. */
static int hcNdis51Reconcile(const HcNdis51TransactionOps *ops, HcNdis51Journal *j,
                             int win2000, int *undone)
{
    void *c = ops->context;
    char owner[HC_NDIS51_SERVICE_CAP];
    int binding, result, release = !strcmp(j->op, "release"), undo = !strcmp(j->op, "undo");
    int skip = !strcmp(j->phase, "skip");
    *undone = 0;
    /* Only an adoption (or its undo) journals a level; a release with one is
     * not this format. Only an adoption that journaled a level records a
     * skip (exit 3), and its binding stayed original. */
    if ((!release && !undo && strcmp(j->op, "adopt")) || !hcNdis51PriorValid(j, 0) ||
        (release && *j->prior) || (skip && (strcmp(j->op, "adopt") || !*j->prior)) ||
        (*j->level && strcmp(j->level, "0") && strcmp(j->level, "1"))) return 4;
    binding = ops->settle(c, j->service, j->copy, j->copyId, release || undo, win2000);
    if (binding == 1) {
        *undone = !release;
        return 0;
    }
    if (binding != 2 || skip) return 4;
    if (release) return 0;
    if (!undo && ops->readOwner(c, owner)) return 4;
    if (!win2000 && ops->stopped(c, j->service) != 1) return 4;
    if (!undo && !*j->level && hcSame(owner, j->service)) return 0;
    if (win2000 && !ops->recordedAndStopped(c, j->service) &&
        (hcNdis51CycleStep(ops, j->service, 0) || ops->stopped(c, j->service) != 1)) return 4;
    /* An undo that had not committed is retried, never completed. */
    result = undo ? hcNdis51Undo(ops, j->service, win2000) :
             hcNdis51Complete(ops, j, j->service, j->level, win2000);
    *undone = result == 1;
    return result;
}

/* The Windows 2000 adoption or release of NAME: journal, disable, apply, enable. */
static int hcNdis51Change(const HcNdis51TransactionOps *ops, HcNdis51Journal *j, int release,
                          const char *name, const char *level, const HcNdis51Machine *machine)
{
    void *c = ops->context;
    int result;
    size_t nameLength = strlen(name), levelLength = strlen(level);

    /* Before anything is journaled or disabled. */
    if (release && (result = hcNdis51Native(ops, name, 1)) != 0) return result;
    memcpy(j->service, name, nameLength + 1);
    strcpy(j->op, release ? "release" : "adopt");
    memcpy(j->level, level, levelLength + 1);
    strcpy(j->phase, "disable");
    *j->copy = *j->copyId = *j->prior = 0;
    /* An adoption that sets the machine-wide level journals the level it
     * found first, so that an adoption that does not take place puts it back. */
    if (!release && machine && machine->value && hcNdis51PriorRead(machine, name, j->prior, 0)) {
        printf("ndis51 transact %s: cannot read the machine-wide level or the override as 0 or 1; "
               "nothing changed\n", name);
        *j->prior = 0;
        return 1;
    }
    result = hcNdis51JournalWrite(ops, j);
    printf("ndis51 transact %s: journal %s, result %d\n", name, j->op, result);
    if (result) return hcNdis51JournalClear(ops, j, 0) ? 4 : 1;
    /* The level and the migration of NAME's override, before the disable. */
    if (*j->prior && (result = hcNdis51Level(ops, j, machine, name, "", 0)) != 0) return result;

    result = hcNdis51CycleStep(ops, name, 0) ? 1 : 0;
    if (!result) {
        if (hcNdis51Phase(ops, j, "apply")) result = 4;
        else {
            result = ops->apply(c, name, release, 1);
            if (!result && !release) result = hcNdis51Complete(ops, j, name, level, 1);
            if (result == 4) return 4;
        }
    }
    /* Not done: the level found goes back before anything is enabled; a
     * put-back that fails keeps the adapters stopped and the journal (4). */
    if (result == 1 && *j->prior && hcNdis51MachineRestore(machine, j)) return 4;
    /* Exit 3 (USBD.SYS missing) keeps the level asked for: the phase "skip",
     * written and flushed before anything is enabled, tells a recovery after
     * a stop to keep it too. When it cannot be written (it may have taken
     * effect), the adapters stay stopped and the journal is kept (4). */
    if (result == 3 && *j->prior) {
        if (hcNdis51Phase(ops, j, "skip")) return 4;
    } else if (hcNdis51Phase(ops, j, "enable")) {
        result = 4;
    }
    if (hcNdis51CycleStep(ops, name, 1) || result == 4) return 4;
    if (hcNdis51JournalClear(ops, j, 1)) return 4;
    return result;
}

/* Run after recovery, whose completion of a pending adoption can record the
 * owner, so the owner is read here. An owner that is not adopted was
 * released already. The in-use scan runs last, under the same mutex, so
 * that no adoption can follow it before the uninstaller removes the stubs. */
static int hcNdis51Uninstall(const HcNdis51TransactionOps *ops, HcNdis51Journal *j, int win2000)
{
    void *c = ops->context;
    char owner[HC_NDIS51_SERVICE_CAP], path[512];
    int adopted, result;

    /* Every adopted miniport the system would load must bind once released,
     * decided under the lock before anything is released or removed. */
    if (win2000 && ops->nativeAll) {
        result = ops->nativeAll(c);
        printf("ndis51 transact uninstall: native-load check, result %d\n", result);
        if (result) return result;
    }
    if (ops->readOwner(c, owner)) return 1;
    if (*owner) {
        if (!HcNdis51VersionKey(path, owner, 0)) {
            printf("ndis51 transact uninstall: invalid recorded service name\n");
            return 1;
        }
        adopted = ops->adopted(c, owner);
        if (adopted < 0) return 1;
        printf("ndis51 transact uninstall: %s %s\n", owner, adopted ? "is adopted, releasing it" : "is not adopted");
        if (adopted) {
            result = win2000 ? hcNdis51Change(ops, j, 1, owner, "", NULL) : ops->apply(c, owner, 1, 0);
            if (result) return result;
        }
    }
    result = ops->inuse ? ops->inuse(c, 0) : 0;
    printf("ndis51 transact uninstall: in-use scan, result %d\n", result);
    return result ? 7 : 0;
}

/* The kit's two ownership marks of the NDIS 5.1 stubs, its uninstall entry's
 * DWORDs Ndis51 (the stubs) and Ndis51K (WKN51K.SYS), each 0 absent, 1 REG_DWORD
 * 1, -1 any other value or one that cannot be read: the uninstall's in-use
 * scan is skipped only when both are absent, as the uninstaller deletes the
 * stubs either mark names. */
static int HcNdis51MarksScan(int ndis51, int ndis51k)
{
    return ndis51 != 0 || ndis51k != 0;
}

/* Uninstall and scan on a system with no NDIS 5.1 transactions (Vista and
 * later), under the transaction mutex: an upgrade can carry an adoption,
 * its journal or owner, or a manual adoption with neither, onto it. Any
 * recovery or owner record keeps the kit (2); else the in-use scan decides,
 * as on 2000, XP and 2003 (7 when a miniport is still adopted through the
 * stubs or the services could not be read). */
static int HcNdis51Elsewhere(const HcNdis51TransactionOps *ops, int command)
{
    void *c = ops->context;
    HcNdis51Journal j;
    char owner[HC_NDIS51_SERVICE_CAP];
    const char *verb = command == HC_N51_SCAN ? "scan" : "uninstall";
    int unreadable, pending, result;
    memset(&j, 0, sizeof(j));
    unreadable = ops->readJournal(c, &j);
    if (ops->readOwner(c, owner) || unreadable) return 2;
    pending = *j.service || *j.op || *j.level || *j.phase || *j.copy || *j.copyId || *j.prior;
    if (pending)
        printf("ndis51 transact %s: recovery is outstanding for %s\n", verb,
               *j.service ? j.service : "an orphan journal value");
    if (*owner)
        printf("ndis51 transact %s: %s is recorded as the NDIS 5.1 owner\n", verb, owner);
    if (pending || *owner) return 2;
    result = ops->inuse ? ops->inuse(c, command == HC_N51_SCAN) : 0;
    printf("ndis51 transact %s: in-use scan, result %d\n", verb, result);
    if (result) return 7;
    printf("ndis51 transact %s: nothing to do on this system\n", verb);
    return 0;
}

/* The exit of a transact command whose lock could not be had: TAKEN is 6
 * when the wait timed out, else the failure of the lock's create or wait.
 * Scan is component removal's safety check, so any failure other than the
 * timeout is a failed check (7); the other commands keep TAKEN. */
static int HcNdis51LockExit(int command, int taken)
{
    return taken != 6 && command == HC_N51_SCAN ? 7 : taken;
}

/* Called under the transaction mutex, including when its previous owner
 * terminated. Recovery must finish before a new operation can touch a
 * service. MACHINE: the machine-wide level, with the value recover or adopt
 * sets once recovery has succeeded (NULL: none, and no level to put back). */
static int HcNdis51TransactMachine(const HcNdis51TransactionOps *ops, const HcNdis51Machine *machine,
                                   int win2000, int command, const char *name, const char *level)
{
    void *c = ops->context;
    HcNdis51Journal j;
    char owner[HC_NDIS51_SERVICE_CAP], path[512];
    int adopted, result, undone, release = command == HC_N51_RELEASE;
    size_t nameLength = strlen(name), levelLength = strlen(level);

    if (nameLength >= sizeof(j.service) || levelLength >= sizeof(j.level) ||
        (levelLength && *level != '0' && *level != '1')) return 2;
    /* A change racing the uninstaller is refused before anything is read. */
    if ((command == HC_N51_ADOPT || release || command == HC_N51_VERSION ||
         (command == HC_N51_RECOVER && machine && machine->value)) &&
        ops->removing && ops->removing(c)) {
        printf("ndis51: the kit is being removed; nothing changed\n");
        return 1;
    }
    memset(&j, 0, sizeof(j));
    if (ops->readJournal(c, &j)) return 4;
    if (*j.service) {
        if (!strcmp(j.op, "level") ? strcmp(j.service, hcNdis51LevelService) :
            !HcNdis51VersionKey(path, j.service, 0)) {
            printf("ndis51 transact %s: invalid pending service name\n", j.service);
            return 4;
        }
        if (!strcmp(j.op, "level")) {
            /* Checked whole before anything changes, its record included.
             * The phase says which way it goes: "commit" keeps the new
             * values; "write" (not committed) and "revert" put the level
             * and the override found back, flushed, before the journal
             * goes. No adapter was disabled. */
            int commit = !strcmp(j.phase, "commit");
            char observed[sizeof(j.phase)];
            result = (!commit && strcmp(j.phase, "write") && strcmp(j.phase, "revert")) ||
                     (strcmp(j.level, "0") && strcmp(j.level, "1")) || *j.copy || *j.copyId ||
                     !*j.prior || !hcNdis51PriorValid(&j, 1) ? 4 : 0;
            /* The phase read may be live and not on disk (its writer's
             * flush failed): it is written and flushed again before
             * anything acts on it, so that a stop after a put-back finds
             * the same phase. */
            strcpy(observed, j.phase);
            if (!result && hcNdis51Phase(ops, &j, observed)) result = 4;
            if (!result && !commit && hcNdis51MachineRestore(machine, &j)) result = 4;
            printf("ndis51 transact %s: reconcile level, result %d\n", j.service, result);
            if (result || hcNdis51JournalClear(ops, &j, 1)) return 4;
        } else {
            result = hcNdis51Reconcile(ops, &j, win2000, &undone);
            printf("ndis51 transact %s: reconcile %s, result %d\n", j.service,
                   *j.op ? j.op : "unknown operation", result);
            if (result == 4) return 4;
            /* The outcome is made durable before anything is enabled: the
             * level found is put back and flushed, or a skip (exit 3, the
             * level asked for kept) is written and flushed again, as the one
             * read may not have reached the disk. */
            if (undone && *j.prior &&
                (!strcmp(j.phase, "skip") ? hcNdis51Phase(ops, &j, "skip") :
                 hcNdis51MachineRestore(machine, &j))) return 4;
            if (hcNdis51CycleStep(ops, j.service, 1)) return 4;
            if (hcNdis51JournalClear(ops, &j, 1)) return 4;
        }
    } else if (*j.op || *j.level || *j.phase || *j.copy || *j.copyId || *j.prior) {
        if (hcNdis51JournalClear(ops, &j, 0)) return 4;
    }
    if (command == HC_N51_RECOVER) {
        if (!machine || !machine->value) return 0;
        /* Setup's migration: the recorded owner's override goes with the
         * level, under this lock (Windows 2000, where the stubs read it). */
        *owner = 0;
        if (win2000 && ops->readOwner(c, owner)) return 1;
        if (*owner && !HcNdis51VersionKey(path, owner, 0)) {
            printf("ndis51 transact recover: invalid recorded service name\n");
            return 1;
        }
        return hcNdis51Level(ops, &j, machine, owner, "", 1);
    }
    /* Component removal: whether any miniport is still adopted, decided
     * under the mutex after recovery, releasing nothing. */
    if (command == HC_N51_SCAN) {
        result = ops->inuse ? ops->inuse(c, 1) : 0;
        printf("ndis51 transact scan: in-use scan, result %d\n", result);
        return result ? 7 : 0;
    }
    if (command == HC_N51_UNINSTALL) return hcNdis51Uninstall(ops, &j, win2000);
    if (release && !win2000) return ops->apply(c, name, 1, 0);
    if (command == HC_N51_ADOPT) {
        if (ops->readOwner(c, owner)) return 1;
        if (*owner && !hcSame(owner, name)) {
            printf("ndis51 transact %s: the kit already records %s\n", name, owner);
            return 5;
        }
    }
    adopted = ops->adopted(c, name);
    if (adopted < 0) return 1;
    printf("ndis51 transact %s: %s\n", name, adopted ? "already adopted" : "not adopted");
    /* Its explicit level goes inside the same journaled write. */
    if (command == HC_N51_ADOPT && adopted && machine && machine->value)
        return hcNdis51Level(ops, &j, machine, name, level, 1);
    if (command == HC_N51_VERSION || (adopted && !release))
        return adopted && *level ? ops->version(c, name, level) : 0;
    if (release && !adopted) return 0;
    return hcNdis51Change(ops, &j, release, name, level, command == HC_N51_ADOPT ? machine : NULL);
}

static int HcNdis51Transact(const HcNdis51TransactionOps *ops, int win2000, int command,
                            const char *name, const char *level)
{
    return HcNdis51TransactMachine(ops, NULL, win2000, command, name, level);
}

#include "../include/wkn51path.h"

enum {
    HC_NET_DRIVER, HC_NET_VXDS, HC_NET_SAVED_DRIVER, HC_NET_SAVED_VXDS,
    HC_NET_IMAGE, HC_NET_COMPANION, HC_NET_REPORT, HC_NET_VALUES
};
static const char *const hcNetNames[HC_NET_VALUES] = {
    "NTMPDriver", "DeviceVxDs", "WkNdis51OriginalDriver", "WkNdis51OriginalVxDs",
    "WkNdis51Image", "WkNdis51Companion", HC_REPORT_NAME
};
static const char hcNetCompanion[] = ".W51.SYS";

#define HC_NDIS6_DISABLED "WkNdis6Disabled"
#define HC_NDIS6_LEVEL "NdisMaxLevel"
#define HC_NDIS6_VENDOR "WkNdis6Image"

typedef enum {
    HC_NDIS6_USAGE, HC_NDIS6_STATUS, HC_NDIS6_ON, HC_NDIS6_OFF,
    HC_NDIS6_VERSION, HC_NDIS6_IMAGE, HC_NDIS6_IMAGE_STATUS,
    HC_NDIS6_ADOPT, HC_NDIS6_RELEASE,
    HC_NDIS6_ADOPT_ALL, HC_NDIS6_RELEASE_ALL, HC_NDIS6_LIST
} HcNdis6Action;

/* The same path and value are used by image and status. On NT 5+
 * the caller may create the final component under an existing service. */
static int HcNdis6ImageKey(char key[512], const char *target, unsigned major,
    int win9x, int ini, const char **value, size_t *parent)
{
    if (!HcNdis51VersionKey(key, target, win9x)) return 0;
    *value = HC_NDIS6_VENDOR;
    *parent = 0;
    if (!win9x && major < 5) {
        strcpy(key, "System\\CurrentControlSet\\Services\\WDMHOST\\Drivers\\");
        strcat(key, target);
        *value = "ImagePath";
    } else if (!win9x) {
        *parent = strlen(key) - strlen("\\Parameters");
    }
    if (ini) *value = "NTMPDriver";
    return 1;
}

static HcNdis6Action HcNdis6Command(int argc, char **argv, unsigned long *level)
{
    if (argc == 2 || (argc == 3 && hcSame(argv[2], "status"))) return HC_NDIS6_STATUS;
    if (argc == 3 && hcSame(argv[2], "on")) return HC_NDIS6_ON;
    if (argc == 3 && hcSame(argv[2], "off")) return HC_NDIS6_OFF;
    if (argc == 4 && hcSame(argv[2], "status")) return HC_NDIS6_IMAGE_STATUS;
    if (argc == 4 && hcSame(argv[2], "version")) {
        if (hcSame(argv[3], "auto")) {
            *level = 0;
            return HC_NDIS6_VERSION;
        }
        if (WkVerCapParseText(WKVC_NDIS, argv[3], level) && WkVerCapNdis6Level(*level))
            return HC_NDIS6_VERSION;
    }
    if (argc == 5 && hcSame(argv[2], "adopt")) return HC_NDIS6_ADOPT;
    if (argc == 3 && hcSame(argv[2], "adopt")) return HC_NDIS6_ADOPT_ALL;
    if (argc == 3 && hcSame(argv[2], "release")) return HC_NDIS6_RELEASE_ALL;
    if (argc == 3 && hcSame(argv[2], "list")) return HC_NDIS6_LIST;
    if (argc == 4 && hcSame(argv[2], "release")) return HC_NDIS6_RELEASE;
    if (argc == 5 && hcSame(argv[2], "image")) {
        HcValue value;
        size_t bytes = strlen(argv[4]) + 1;
        if (bytes <= sizeof(value.data)) {
            value.present = 1;
            value.type = 1;
            value.size = (unsigned long)bytes;
            memcpy(value.data, argv[4], bytes);
            if (hcNetImage(&value)) return HC_NDIS6_IMAGE;
        }
    }
    return HC_NDIS6_USAGE;
}

/* The key of the layer's settings. Every NT layer reads NdisMaxLevel from
 * the WDMHOST service key: WDMHOST.SYS on NT 3.1 to 4.0, WKN6.SYS on 2000,
 * XP, Server 2003 and Vista (record 0117: Setup saves the level there).
 * On 9x the level is not in this key (HcNdis6LevelIni). */
static const char *HcNdis6Key(unsigned major, unsigned minor, int win9x)
{
    if (win9x && major == 4 && minor == 0)
        return "System\\CurrentControlSet\\Services\\WinWdm";
    if (!win9x)
        return "System\\CurrentControlSet\\Services\\WDMHOST";
    return "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit";
}

/* Nonzero where the level is the NdisMaxLevel line of SYSTEM.INI's [WINWDM]
 * section rather than a registry value: Windows 95 (WINWDM.386, record 0006,
 * section 13.3) and Windows 98 and Me, where WKN51.VXD reads it for route B
 * (record 0119, section 4.8). */
static int HcNdis6LevelIni(int win9x)
{
    return win9x != 0;
}

/* Whether WkNdis6Disabled has a reader: route A only, WKNDIS6.SYS under
 * WDMHOST.SYS on NT 3.1 to 4.0 and under WINWDM.386 on Windows 95. */
static int HcNdis6SwitchApplies(unsigned major, unsigned minor, int win9x)
{
    return win9x ? major == 4 && minor == 0 : major < 5;
}

/* Whether HOSTCTL maxlevel ndis may write a level (0 for auto). From NT 5.0
 * on, NdisMaxLevel under WDMHOST is WKN6.SYS's alone, which reports NDIS 6
 * levels only; NDIS 5 drivers keep the system's own answer there (record
 * 0117, question 907), so a 5.x level would serve no reader and would make
 * the NDIS 6.20 Setup refuse the key. */
static int HcMaxLevelNdisApplies(unsigned major, int win9x, unsigned long level)
{
    return win9x || major < 5 || !level || level >= 0x600;
}

/* Whether HOSTCTL maxlevel wdm may write a level (0 for auto). WdmMaxLevel
 * under WDMHOST is read by WDMHOST.SYS alone (NT 3.1 to 4.0). From NT 5.0 on
 * the WDM level is the system's own and the adopted drivers' option is
 * HOSTCTL wdm120; a value there would serve no reader and would make the
 * NDIS 6.20 Setup refuse the key. auto, which removes it, stays. */
static int HcMaxLevelWdmApplies(unsigned major, int win9x, unsigned long level)
{
    return win9x || major < 5 || !level;
}

/* Whether HOSTCTL install, host register and level NAME may make the
 * WDMHOST service or its Drivers entries, from GetVersion's value.
 * WDMHOST.SYS, their only reader, runs on NT 3.1 to 4.0; from Windows 2000
 * on they serve nothing and make the NDIS 6.20 Setup refuse the key. 9x is
 * left as it was. */
static int HcHostDriversApply(unsigned long version)
{
    return (version & 0x80000000UL) || (version & 0xff) < 5;
}

static const char *hcNetCheckCompanion(const HcAdoption *ops, const char *driverPath,
                                       const char *companionPath)
{
    unsigned long driverSize, companionSize;
    unsigned char *driver, *companion;
    int result;
    driver = ops->readFile(ops->context, driverPath, &driverSize);
    if (!driver) return "cannot read the installed driver image (64 MiB file limit)";
    companion = ops->readFile(ops->context, companionPath, &companionSize);
    if (!companion) {
        free(driver);
        return "cannot read the companion (64 MiB file limit)";
    }
    result = HcCompanionMatches(driver, driverSize, companion, companionSize);
    free(companion);
    free(driver);
    if (result == HC_COMPANION_MATCH) return NULL;
    if (result == HC_COMPANION_NO_EXTENT)
        return "companion has no driver image extent: regenerate it with wkn51probe.py";
    return "companion does not match the installed driver image: regenerate it with "
           "wkn51probe.py and copy it beside the driver";
}

#include "hostctl_ndis6_net.h"

static int HcNdis51Net(const HcAdoption *ops, int (*shortName)(const char *, char *, unsigned),
                       int (*routeBValues)(void *),
                       const char *system, const char *instance, int release, const char **why)
{
    static const int adoptOrder[] = {HC_NET_SAVED_DRIVER, HC_NET_SAVED_VXDS,
        HC_NET_IMAGE, HC_NET_COMPANION, HC_NET_REPORT, HC_NET_VXDS, HC_NET_DRIVER};
    static const int releaseOrder[] = {HC_NET_DRIVER, HC_NET_VXDS,
        HC_NET_REPORT, HC_NET_COMPANION, HC_NET_IMAGE, HC_NET_SAVED_VXDS, HC_NET_SAVED_DRIVER};
    const int *order = release ? releaseOrder : adoptOrder;
    HcValue before[HC_NET_VALUES], after[HC_NET_VALUES], stub;
    char path[HC_PATH_CAP], stubName[] = "WK510000.SYS";
    const char *driver, *vxds;
    int i, which, routeB, rollback = 1;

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
    routeB = routeBValues(ops->context);
    if (routeB < 0) {
        *why = "cannot read the route B adoption values";
        return 0;
    }
    /* WkNdis6* values also block NDIS 5.1 release: the instance belongs to
     * the route B (NDIS 6) adoption and must use the route B release path. */
    *why = "Net instance has a route B adoption";
    if (routeB || (!release && driver && hcN6PrivateLeaf(driver))) return 0;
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
        char driverPath[HC_PATH_CAP];
        int length;
        *why = "Net instance needs a single native SYS binding with no existing adoption";
        if (!driver ||
            (before[HC_NET_VXDS].present && (!vxds || !hcSame(vxds, driver))) ||
            before[HC_NET_SAVED_DRIVER].present || before[HC_NET_SAVED_VXDS].present ||
            before[HC_NET_IMAGE].present || before[HC_NET_COMPANION].present) return 0;
        *why = "original image, companion or private stub missing from SYSTEM";
        if (strlen(system) + 1 + strlen(driver) + sizeof(hcNetCompanion) > sizeof(path)) return 0;
        if (!hcJoin(driverPath, system, driver) ||
            ops->exists(ops->context, driverPath) != 1) return 0;
        strcpy(path, driverPath);
        strcat(path, hcNetCompanion);
        if (ops->exists(ops->context, path) != 1) return 0;
        if (!ops->readFile) return 0;
        *why = hcNetCheckCompanion(ops, driverPath, path);
        if (*why) return 0;
        length = shortName(path, (char *)companion->data, 13);
        *why = "cannot form a DOS name for the companion";
        if (length <= 0 || !WkN51DosCompanion((char *)companion->data, (unsigned)length)) return 0;
        companion->data[length] = 0;
        companion->present = 1;
        companion->type = 1;
        companion->size = (unsigned long)length + 1;
        *why = "original image, companion or private stub missing from SYSTEM";
        strcpy(path, system); strcat(path, "\\"); strcat(path, stubName);
        if (ops->exists(ops->context, path) != 1) return 0;
        after[HC_NET_IMAGE] = after[HC_NET_SAVED_DRIVER] = before[HC_NET_DRIVER];
        after[HC_NET_SAVED_VXDS] = before[HC_NET_VXDS];
        memset(&stub, 0, sizeof(stub));
        stub.present = 1; stub.type = 1; stub.size = sizeof(stubName);
        memcpy(stub.data, stubName, sizeof(stubName));
        after[HC_NET_DRIVER] = after[HC_NET_VXDS] = stub;
    }
    for (i = 0; i < HC_NET_VALUES; ++i) {
        which = order[i];
        if (which == HC_NET_REPORT && !before[which].present) continue;
        if (!ops->write(ops->context, which, &after[which])) break;
    }
    if (i == HC_NET_VALUES) {
        *why = release ? "released; original Net binding restored" : "adopted; original Net binding saved";
        return 1;
    }
    while (i) {
        which = order[--i];
        if (which == HC_NET_REPORT && !before[which].present) continue;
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

/* The same on Windows XP and later (the WDM 6.00 stubs). */
static int HcWdm600(const HcAdoption *ops, const char *drivers, int release, const char **why)
{
    return HcAdoptCore(ops, &HcWdm600Desc, drivers, release, why);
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

/* Match a shared loader stub by leaf, or a private copy by its driver path. */
static int hcIsStubPathOf(const char *path, const char *stubL, const char *stubU,
                          const char *stubA, const char *lead, const char *kinds)
{
    const char *leaf = hcPathLeaf(path);
    if (hcSame(leaf, stubL) || hcSame(leaf, stubU) || (stubA && hcSame(leaf, stubA))) return 1;
    if (hcSame(stubL, "WKS600L.SYS") && hcIsWks600Copy(leaf, NULL)) return 1;
    return lead && (leaf = hcDriverName(path)) != NULL && hcIsStubCopy(leaf, lead, kinds);
}

/* One scheme's loader stubs as an ImagePath may name them. */
typedef struct {
    const char *stubL, *stubU, *stubA;
    const char *lead, *kinds;      /* the private copy name pattern; NULL: none */
} HcStubSet;

/* Walks the services for an adopted service of one scheme, whose stubs are
 * SETS (COUNT of them). NAMES receives the adopted services' names,
 * space-separated, as far as they fit; WHAT receives the first unreadable
 * key or value, or stays empty. The result is HC_INUSE_NONE when none is
 * left, HC_INUSE_FOUND when one or more remain, HC_INUSE_UNREADABLE when a
 * key or value could not be read. */
static int HcInUseScan(const HcInuse *ops, const HcStubSet *sets, int count,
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
            int set, stub = 0;
            value[sizeof(value) - 1] = 0;
            for (set = 0; set < count && !stub; ++set)
                stub = hcIsStubPathOf(value, sets[set].stubL, sets[set].stubU, sets[set].stubA,
                                      sets[set].lead, sets[set].kinds);
            if (stub) {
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

static int HcInUseCore(const HcInuse *ops, const char *stubL, const char *stubU, const char *stubA,
                       const char *lead, const char *kinds, const char *imageValue,
                       char *names, int namesCapacity, char *what, int whatCapacity)
{
    HcStubSet set;
    set.stubL = stubL; set.stubU = stubU; set.stubA = stubA; set.lead = lead; set.kinds = kinds;
    return HcInUseScan(ops, &set, 1, imageValue, names, namesCapacity, what, whatCapacity);
}

static int HcNdis51InUse(const HcInuse *ops, char *names, int namesCapacity,
                         char *what, int whatCapacity)
{
    return HcInUseCore(ops, "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
                       hcNdisCopyLead, hcNdisCopyKinds, "WkNdis51Image", names, namesCapacity, what, whatCapacity);
}

static int HcWdm120InUse(const HcInuse *ops, char *names, int namesCapacity,
                         char *what, int whatCapacity)
{
    return HcInUseCore(ops, "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS",
                       hcWdmCopyLead, hcWdmCopyKinds, "WkW120Image", names, namesCapacity, what, whatCapacity);
}

/* The native-load check (record 0044, section 3.4): whether the original
 * image of an adopted NDIS 5.1 miniport binds against the running system's
 * own modules, as Windows 2000 loads it once a release restores its
 * ImagePath. A driver that imports a name the system does not export (an
 * XP miniport's NdisGetVersion on 2000 before Service Pack 3) stops Windows
 * 2000 at the next start with STOP c0000263 when the system loads it; the
 * uninstaller and HOSTCTL ndis51 release refuse that case. Every imported
 * module is read as the loader binds it: by name (exact case, through the
 * name-ordinal table) and by ordinal (inside the export table), with a
 * nonzero address, following a forwarder into its module. */
#define HC_NATIVE_LOADS 0       /* binds natively, or nothing makes the system load it */
#define HC_NATIVE_MISSING 1     /* an import the system lacks */
#define HC_NATIVE_UNREADABLE 2  /* a key, value or image could not be read */

static int HcNativeReleaseCode(int result)
{
    return result == HC_NATIVE_LOADS ? 0 : result == HC_NATIVE_MISSING ? 2 : 3;
}

/* The headers HcWalkImports checks, for the walks below: 1 with the
 * optional header's and the section table's offsets and the section count,
 * -1 when the image is not a PE32 file. */
static int hcPeHeaders(const unsigned char *image, unsigned long size, unsigned long *opt,
                  unsigned long *sections, unsigned *count, unsigned directory)
{
    unsigned long pe;
    unsigned optSize;
    if (size < 0x40 || image[0] != 'M' || image[1] != 'Z') return -1;
    pe = hcU32(image + 0x3C);
    if (pe > size || size - pe < 24 || memcmp(image + pe, "PE\0\0", 4)) return -1;
    *count = hcU16(image + pe + 6);
    if (*count > 96) return -1;
    optSize = hcU16(image + pe + 20);
    *opt = pe + 24;
    if (optSize < directory + 16 || size - *opt < optSize || hcU16(image + *opt) != (directory == 112 ? 0x20B : 0x10B)) return -1;
    *sections = *opt + optSize;
    return 1;
}

static int hcPe32(const unsigned char *image, unsigned long size, unsigned long *opt,
                  unsigned long *sections, unsigned *count)
{
    return hcPeHeaders(image, size, opt, sections, count, 96);
}

/* A 32-bit (or, with BYTES 2, 16-bit) value at a relative virtual address,
 * as the loader maps it. */
static int hcRvaValue(const unsigned char *image, unsigned long size, unsigned long sections,
                      unsigned count, unsigned long rva, unsigned bytes, unsigned long *out)
{
    unsigned long v = 0;
    unsigned k, c;
    if (rva > 0xFFFFFFFFUL - bytes) return 0;
    for (k = 0; k < bytes; ++k) {
        if (!hcByte(image, size, sections, count, rva + k, &c)) return 0;
        v |= (unsigned long)c << (k * 8);
    }
    *out = v;
    return 1;
}

/* The NUL-ended string at RVA into OUT (HC_IMPORT_CAP bytes); 0 when it is
 * not mapped or runs past the buffer. */
static int hcRvaString(const unsigned char *image, unsigned long size, unsigned long sections,
                       unsigned count, unsigned long rva, char *out)
{
    unsigned i, c;
    for (i = 0; i < HC_IMPORT_CAP; ++i) {
        if (rva > 0xFFFFFFFFUL - i || !hcByte(image, size, sections, count, rva + i, &c)) return 0;
        out[i] = (char)c;
        if (!c) return 1;
    }
    return 0;
}

/* Every function a PE32 image imports: VISIT(CONTEXT, MODULE, NAME,
 * ORDINAL) once per import, MODULE the descriptor's module name as written,
 * NAME the imported name and ORDINAL 0, or NAME NULL and ORDINAL the
 * imported ordinal. The lookup table is the descriptor's OriginalFirstThunk,
 * or its FirstThunk when that is 0. VISIT returns 0 to stop the walk. 1 when
 * the walk reached the terminating descriptor (or VISIT stopped it), 0 when
 * the image has no import directory, -1 when the image is not a PE32 file,
 * its directory has an address but no size, or a table runs past what the
 * loader maps. */
static int hcWalkImportedNames(const unsigned char *image, unsigned long size,
                               int (*visit)(void *context, const char *module, const char *name,
                                            unsigned long ordinal),
                               void *context, unsigned machine)
{
    unsigned long opt, sections, dir, dirSize, n;
    unsigned count, width = machine == HC_MACHINE_AMD64 ? 8 : 4;
    unsigned directory = width == 8 ? 112 : 96;
    if (hcPeHeaders(image, size, &opt, &sections, &count, directory) < 0) return -1;
    if (hcU32(image + opt + directory - 4) < 2) return 0;
    dir = hcU32(image + opt + directory + 8);
    dirSize = hcU32(image + opt + directory + 12);
    if (!dir && !dirSize) return 0;
    if (!dir || !dirSize) return -1;
    for (n = 0; (n + 1) * 20 <= dirSize; ++n) {
        unsigned long field[5], thunks, i;
        char module[HC_IMPORT_CAP], name[HC_IMPORT_CAP];
        unsigned k;
        if (n >= 1024 || dir > 0xFFFFFFFFUL - 20 - n * 20) return -1;
        for (k = 0; k < 5; ++k)
            if (!hcRvaValue(image, size, sections, count, dir + n * 20 + k * 4, 4, &field[k])) return -1;
        if (!(field[0] | field[1] | field[2] | field[3] | field[4])) return 1;
        if (!field[3] || !hcRvaString(image, size, sections, count, field[3], module)) return -1;
        if (machine && !hcSame(module, "wdfldr.sys")) continue;
        thunks = field[0] ? field[0] : field[4];
        if (!thunks) return -1;
        for (i = 0; ; ++i) {
            unsigned long entry, high = 0, rva;
            if (i >= 65536 || thunks > 0xFFFFFFFFUL - width - i * width) return -1;
            rva = thunks + i * width;
            if (!hcRvaValue(image, size, sections, count, rva, 4, &entry) ||
                (width == 8 && !hcRvaValue(image, size, sections, count, rva + 4, 4, &high))) return -1;
            if (!entry && !high) break;
            if ((width == 8 ? high : entry) & 0x80000000UL) {
                if (!visit(context, module, NULL, entry & 0xFFFFUL)) return 1;
            } else {
                if (high || entry > 0xFFFFFFFFUL - 2 ||
                    !hcRvaString(image, size, sections, count, entry + 2, name)) return -1;
                if (!visit(context, module, name, 0)) return 1;
            }
        }
    }
    return -1;
}

static int HcWalkImportedNames(const unsigned char *image, unsigned long size,
                               int (*visit)(void *, const char *, const char *, unsigned long),
                               void *context)
{
    return hcWalkImportedNames(image, size, visit, context, 0);
}

/* The client entry stubs for KMDF 1.9 and 1.11 import these named loader
 * entry points (record 0101, section 3). The route and the client's version
 * are resolved by the loader at bind time. */
typedef struct {
    char *problem;
    int bind;
} HcWdfImports;

static int hcWdfClientImport(void *context, const char *module, const char *name,
                             unsigned long ordinal)
{
    HcWdfImports *wdf = context;
    (void)ordinal;
    if (!hcSame(module, "wdfldr.sys")) return 1;
    if (name && !strcmp(name, "WdfVersionBind")) {
        wdf->bind = 1;
        return 1;
    }
    if (name && (!strcmp(name, "WdfVersionUnbind") || !strcmp(name, "WdfVersionBindClass") ||
                 !strcmp(name, "WdfVersionUnbindClass")))
        return 1;
    /* The name walk delivers a NUL-terminated string within HC_IMPORT_CAP. */
    strcpy(wdf->problem, name && *name ? name : name ? "empty name" : "ordinal");
    return 0;
}

static int hcWdfClientImports(const unsigned char *image, unsigned long size,
                              unsigned machine, char *out)
{
    HcWdfImports client;
    client.problem = out;
    client.bind = 0;
    if (hcWalkImportedNames(image, size, hcWdfClientImport, &client, machine) < 0) return -1;
    /* The class bind needs the client registration made by WdfVersionBind. */
    if (!*out && !client.bind) strcpy(out, "missing WdfVersionBind");
    return *out ? HC_IMPORT_BAD_KMDF : HC_IMPORT_KMDF;
}

static int HcWdmImports(const unsigned char *image, unsigned long size, char *out, int outCap)
{
    static const char *const allowed[] = { "ntoskrnl.exe", "hal.dll", "usbd.sys", "ks.sys", "wdfldr.sys" };
    int result, ks, wdf;
    if (outCap < HC_IMPORT_CAP) return -1;
    result = HcForeignImport(image, size, allowed, sizeof(allowed) / sizeof(allowed[0]), out, outCap);
    if (result) return result;
    ks = HcImportsModule(image, size, "ks.sys");
    wdf = HcImportsModule(image, size, "wdfldr.sys");
    if (ks < 0 || wdf < 0) return -1;
    if (wdf == 0) return ks == 1 ? HC_IMPORT_KS : 0;
    if (ks == 1) {
        strcpy(out, "ks.sys with wdfldr.sys");
        return HC_IMPORT_FOREIGN;
    }
    return hcWdfClientImports(image, size, 0, out);
}

/* The export directory of a PE32 image. */
typedef struct {
    const unsigned char *image;
    unsigned long size, sections, dir, dirSize, base, functions, names, addresses, pointers, ordinals;
    unsigned count;
} HcExports;

/* 1 read, 0 the image exports nothing, -1 not a PE32 file or the directory
 * and its three tables do not lie, whole, where the loader maps them. */
static int HcReadExports(HcExports *e, const unsigned char *image, unsigned long size)
{
    unsigned long opt, last;
    if (hcPe32(image, size, &opt, &e->sections, &e->count) < 0) return -1;
    e->image = image;
    e->size = size;
    if (hcU32(image + opt + 92) < 1) return 0;
    e->dir = hcU32(image + opt + 96);
    e->dirSize = hcU32(image + opt + 100);
    if (!e->dir && !e->dirSize) return 0;
    if (!e->dir || e->dirSize < 40 || e->dir > 0xFFFFFFFFUL - e->dirSize) return -1;
    if (!hcRvaValue(image, size, e->sections, e->count, e->dir + 16, 4, &e->base) ||
        !hcRvaValue(image, size, e->sections, e->count, e->dir + 20, 4, &e->functions) ||
        !hcRvaValue(image, size, e->sections, e->count, e->dir + 24, 4, &e->names) ||
        !hcRvaValue(image, size, e->sections, e->count, e->dir + 28, 4, &e->addresses) ||
        !hcRvaValue(image, size, e->sections, e->count, e->dir + 32, 4, &e->pointers) ||
        !hcRvaValue(image, size, e->sections, e->count, e->dir + 36, 4, &e->ordinals)) return -1;
    if (e->functions > 65536 || e->names > 65536 ||
        e->addresses > 0xFFFFFFFFUL - e->functions * 4 ||
        e->pointers > 0xFFFFFFFFUL - e->names * 4 ||
        e->ordinals > 0xFFFFFFFFUL - e->names * 2) return -1;
    /* Each table's first and last entries mapped. */
    if (e->functions && (!hcRvaValue(image, size, e->sections, e->count, e->addresses, 4, &last) ||
                         !hcRvaValue(image, size, e->sections, e->count,
                                     e->addresses + (e->functions - 1) * 4, 4, &last))) return -1;
    if (e->names && (!hcRvaValue(image, size, e->sections, e->count, e->pointers, 4, &last) ||
                     !hcRvaValue(image, size, e->sections, e->count, e->pointers + (e->names - 1) * 4, 4, &last) ||
                     !hcRvaValue(image, size, e->sections, e->count, e->ordinals, 2, &last) ||
                     !hcRvaValue(image, size, e->sections, e->count, e->ordinals + (e->names - 1) * 2, 2, &last)))
        return -1;
    return 1;
}

#define HC_EXPORT_MISSING 0
#define HC_EXPORT_FOUND 1
#define HC_EXPORT_FORWARD 2

/* The export the loader binds for NAME (exact case, through the name-ordinal
 * table) or, with NAME NULL, for ORDINAL: HC_EXPORT_FOUND, HC_EXPORT_MISSING
 * (no such name or ordinal, or a zero address), HC_EXPORT_FORWARD with the
 * forwarder string ("MODULE.rest") in FORWARD (HC_IMPORT_CAP bytes), or -1
 * when a table entry cannot be read. The whole suffix is taken as an
 * export name in every case. */
static int HcExportFind(const HcExports *e, const char *name, unsigned long ordinal, char *forward)
{
    unsigned long index, address, i, rva;
    char have[HC_IMPORT_CAP];
    if (name) {
        for (i = 0; i < e->names; ++i) {
            if (!hcRvaValue(e->image, e->size, e->sections, e->count, e->pointers + i * 4, 4, &rva) ||
                !hcRvaString(e->image, e->size, e->sections, e->count, rva, have)) return -1;
            if (!strcmp(have, name)) break;
        }
        if (i == e->names) return HC_EXPORT_MISSING;
        if (!hcRvaValue(e->image, e->size, e->sections, e->count, e->ordinals + i * 2, 2, &index)) return -1;
        if (index >= e->functions) return -1;              /* a name pointing past the table */
    } else {
        if (ordinal < e->base || ordinal - e->base >= e->functions) return HC_EXPORT_MISSING;
        index = ordinal - e->base;
    }
    if (!hcRvaValue(e->image, e->size, e->sections, e->count, e->addresses + index * 4, 4, &address)) return -1;
    if (!address) return HC_EXPORT_MISSING;
    if (address >= e->dir && address - e->dir < e->dirSize) {
        if (!hcRvaString(e->image, e->size, e->sections, e->count, address, forward)) return -1;
        return HC_EXPORT_FORWARD;
    }
    return HC_EXPORT_FOUND;
}

#include "hostctl_ndis95.h"

/* Read one copy: 1 with allocated data, 0 absent, -1 unreadable. */
typedef int (*HcModuleFileRead)(void *context, const char *name, int inDrivers,
                                unsigned char **data, unsigned long *size);

typedef struct {
    unsigned index, initOrder;
    char file[HC_IMPORT_CAP];
    const char *path;
} HcLoadedImage;

/* NEXT returns a snapshot entry, 0 at the end or -1 on error. PATH
 * remains valid until the next call. SAME_DIRECTORY returns 1 for the
 * same directory, 0 for distinct directories, -1 if unreadable.
 * FILE_SYSTEM writes the boot volume's file system service and returns 1,
 * or returns 0 if unidentified and -1 on read error. */
typedef struct {
    void *context;
    int (*next)(void *context, unsigned index, HcLoadedImage *image);
    HcModuleFileRead read;
    const char *windows, *system;
    int (*sameDirectory)(void *context, const char *path, const char *expected);
    int (*fileSystem)(void *context, char *service, unsigned size);
} HcNativeLoaded;

/* SystemModuleInformation (class 11) on x86, design record 0044. */
#define HC_MODULE_COUNT_SIZE 4
#define HC_MODULE_ENTRY_SIZE 0x11C
#define HC_MODULE_LOAD_ORDER_OFFSET 0x14
#define HC_MODULE_INIT_OFFSET 0x16
#define HC_MODULE_LOAD_COUNT_OFFSET 0x18
#define HC_MODULE_NAME_OFFSET 0x1A
#define HC_MODULE_PATH_OFFSET 0x1C
#define HC_MODULE_PATH_SIZE 256

static int HcParseModuleList(const unsigned char *buffer, unsigned long capacity,
                             unsigned long returned, unsigned long *count)
{
    unsigned long entries;
    if (returned < HC_MODULE_COUNT_SIZE || returned > capacity) return -1;
    entries = hcU32(buffer);
    if (entries > (returned - HC_MODULE_COUNT_SIZE) / HC_MODULE_ENTRY_SIZE) return -1;
    *count = entries;
    return 1;
}

/* COUNT is validated by HcParseModuleList. PATH points into BUFFER. */
static int HcModuleListEntry(const unsigned char *buffer, unsigned long count,
                             unsigned index, HcLoadedImage *image)
{
    const unsigned char *entry;
    const char *end, *file, *last;
    unsigned offset;
    if (index >= count) return 0;
    entry = buffer + HC_MODULE_COUNT_SIZE + index * HC_MODULE_ENTRY_SIZE;
    image->index = index;
    image->initOrder = hcU16(entry + HC_MODULE_INIT_OFFSET);
    if (image->initOrder) {
        image->path = NULL;
        image->file[0] = 0;
        return 1;
    }
    offset = hcU16(entry + HC_MODULE_NAME_OFFSET);
    image->path = (const char *)entry + HC_MODULE_PATH_OFFSET;
    end = (const char *)memchr(image->path, 0, HC_MODULE_PATH_SIZE);
    if (!end || offset >= (size_t)(end - image->path)) return -1;
    file = image->path + offset;
    last = strrchr(image->path, '\\');
    if (file != (last ? last + 1 : image->path) || (size_t)(end - file) >= sizeof(image->file))
        return -1;
    memcpy(image->file, file, (size_t)(end - file) + 1);
    return 1;
}

/* Compare a prefix without reading past either string's NUL. */
static int hcModulePrefix(const char *name, const char *prefix, size_t length)
{
    size_t i;
    for (i = 0; i < length; ++i)
        if (!name[i] || hcLower(name[i]) != hcLower(prefix[i])) return 0;
    return 1;
}

/* The registry and file operations of the native-load check, each one call
 * on the real system. openService opens service NAME (1, 0 no such
 * service, -1 unreadable); openParameters opens its Parameters key (1, 0
 * none, -1 unreadable); readString reads a REG_SZ or REG_EXPAND_SZ value of
 * the service key (WHERE 0) or of Parameters (WHERE 1): 1 present with
 * VALUE filled, 0 absent, HC_STRING_LONG longer than CAPACITY, -1
 * unreadable, another type or an embedded NUL; start reads the service's
 * Start (1, 0 absent, -1 unreadable or not a REG_DWORD); subkey names
 * subkey INDEX of the HKEY_LOCAL_MACHINE key PATH (1, 0 at the end or when
 * PATH is not there, -1 unreadable) and value reads a string value of one
 * (as readString); multiValue reads a REG_MULTI_SZ value of PATH (1 with
 * DATA and SIZE, 0 absent, -1 unreadable or wrong type). The caller frees
 * DATA. readFile reads a file whole into a buffer the caller
 * frees, or returns NULL. loaded supplies the module snapshot and file reads. */
#define HC_STRING_LONG 2
typedef struct {
    void *context;
    int (*next)(void *context, unsigned index, char *name, int capacity);
    int (*openService)(void *context, const char *name);
    int (*openParameters)(void *context);
    int (*readString)(void *context, int where, const char *name, char *value, int capacity);
    int (*start)(void *context, unsigned long *value);
    void (*closeKeys)(void *context);
    int (*subkey)(void *context, const char *path, unsigned index, char *name, int capacity);
    int (*value)(void *context, const char *path, const char *name, char *value, int capacity);
    int (*multiValue)(void *context, const char *path, const char *name, char **data, unsigned long *size);
    unsigned char *(*readFile)(void *context, const char *path, unsigned long *size);
    HcNativeLoaded loaded;
} HcNative;

static size_t hcModuleFolderLength(const char *folder)
{
    size_t length = strlen(folder);
    if (length && folder[length - 1] == '\\') --length;
    return length;
}

/* Classify the folder part of a SystemModuleInformation path. */
static int HcModuleFolder(const char *path, const char *windows, const char *system)
{
    static const char root[] = "\\SystemRoot\\";
    static const char prefix[] = "\\??\\";
    static const char drivers[] = "\\Drivers";
    const char *last;
    size_t systemLength = strlen(system), folderLength;
    if (hcModulePrefix(path, prefix, sizeof(prefix) - 1)) {
        path += sizeof(prefix) - 1;
        if (!path[0] || path[1] != ':' || path[2] != '\\') return 2;
    } else if (hcModulePrefix(path, root, sizeof(root) - 1)) {
        size_t length = hcModuleFolderLength(windows);
        if (!length || !hcModulePrefix(system, windows, length) || system[length] != '\\')
            return 2;
        system += length;
        systemLength -= length;
        path += sizeof(root) - 2;
    } else if (path[0] == '\\' && systemLength > 2 && system[1] == ':') {
        system += 2;
        systemLength -= 2;
    }
    if (systemLength && system[systemLength - 1] == '\\') --systemLength;
    last = strrchr(path, '\\');
    if (!last || !last[1]) return 2;
    folderLength = (size_t)(last - path);
    if (!systemLength || folderLength < systemLength ||
        !hcModulePrefix(path, system, systemLength)) return 2;
    if (folderLength == systemLength) return 0;
    if (folderLength == systemLength + sizeof(drivers) - 1 &&
        hcModulePrefix(path + systemLength, drivers, sizeof(drivers) - 1)) return 1;
    return 2;
}

static int hcDrivePath(const char *path)
{
    int c = hcLower((unsigned char)path[0]);
    return c >= 'a' && c <= 'z' && path[1] == ':' && path[2] == '\\';
}

/* Match directory identities when the path spelling differs.
 * Return -1 for unsupported paths or a failed read. */
static int hcNativeFolder(const HcNativeLoaded *loaded, const char *path)
{
    char directory[HC_PATH_CAP], expected[HC_PATH_CAP];
    const char *root = loaded->windows, *tail = path, *last = strrchr(path, '\\');
    size_t prefix = 0, length, systemLength;
    int folder = HcModuleFolder(path, loaded->windows, loaded->system), r;
    if (folder != 2) return folder;
    if (!last || !last[1] || !loaded->sameDirectory) return -1;
    if (hcModulePrefix(path, "\\SystemRoot\\", 12)) {
        tail += 11;
        prefix = hcModuleFolderLength(root);
    } else if (hcModulePrefix(path, "\\??\\", 4)) {
        tail += 4;
        if (!hcDrivePath(tail)) return -1;
    } else if (path[0] == '\\' && path[1] != '\\' && !hcModulePrefix(path, "\\Device\\", 8)) {
        root = loaded->system;
        if (!hcDrivePath(root)) return -1;
        prefix = 2;
    } else if (!hcDrivePath(tail)) return -1;
    length = (size_t)(last - tail);
    if (prefix + length == 2) ++length; /* Keep the slash of a DOS root. */
    systemLength = hcModuleFolderLength(loaded->system);
    if (prefix + length >= sizeof(directory) || systemLength + sizeof("\\Drivers") > sizeof(expected))
        return -1;
    memcpy(directory, root, prefix);
    memcpy(directory + prefix, tail, length);
    directory[prefix + length] = 0;
    memcpy(expected, loaded->system, systemLength);
    strcpy(expected + systemLength, systemLength == 2 && hcDrivePath(loaded->system) ? "\\" : "");
    r = loaded->sameDirectory(loaded->context, directory, expected);
    if (r != 0) return r < 0 ? -1 : 0;
    strcpy(expected + systemLength, "\\Drivers");
    r = loaded->sameDirectory(loaded->context, directory, expected);
    return r < 0 ? -1 : r ? 1 : 2;
}

/* Case-insensitive ASCII comparison, with -1 when non-ASCII case
 * equivalence cannot be determined from the bytes. A nonzero prefix
 * length restricts the comparison to the part preceding a dot. */
static int hcNativeName(const char *base, const char *name, size_t prefix)
{
    size_t length = strlen(base), i;
    int equal = 1;
    if (prefix) {
        if (length <= prefix || base[prefix] != '.') return 0;
        length = prefix;
    } else if (length != strlen(name)) return 0;
    for (i = 0; i < length; ++i) {
        unsigned char a = (unsigned char)base[i], b = (unsigned char)name[i];
        if (hcLower(a) == hcLower(b)) continue;
        if (a < 0x80 && b < 0x80) return 0;
        equal = -1;
    }
    return equal;
}

#define HC_NATIVE_MODULE_CAP 64
#define HC_NATIVE_DEPTH_CAP 16
#define HC_NATIVE_LOADED_CAP 1024
#define HC_NATIVE_MISSING_CAP (HC_IMPORT_CAP * 3 + 8)

enum { HC_MODULE_UNWALKED, HC_MODULE_RESOLVING, HC_MODULE_RESOLVED, HC_MODULE_FAILED };

typedef struct {
    char file[HC_IMPORT_CAP];
    const char *base;
    int folder;
} HcNativeBinding;

typedef struct {
    HcNativeBinding binding;
    unsigned char *data;
    unsigned long size;
    int state;
} HcNativeModule;

typedef struct {
    HcNativeBinding binding;
    int boot, bare;
} HcNativeLoadedEntry;

typedef struct {
    const HcNativeLoaded *loaded;
    HcNativeModule files[HC_NATIVE_MODULE_CAP];
    HcNativeLoadedEntry entries[HC_NATIVE_LOADED_CAP];
    const HcNativeBinding *order[HC_NATIVE_LOADED_CAP + HC_NATIVE_MODULE_CAP];
    const char *original;
    unsigned count, loadedCount, orderCount, missingCount;
    char *missing;
} HcNativeGraph;

typedef struct {
    HcNativeGraph *graph;
    const char *importer;
    int importerInDrivers;
    unsigned depth;
    int unreadable, missing;
} HcNativeVisit;

static int hcNativeVisit(void *context, const char *module, const char *name, unsigned long ordinal);
static int hcNativeWalk(HcNativeGraph *graph, const unsigned char *image, unsigned long size,
                        const char *importer, int importerInDrivers, unsigned depth);

/* An explicit boot ImagePath is relative to Windows or to SystemRoot. */
static int hcBootImageFolder(const HcNativeLoaded *loaded, const char *path)
{
    char rooted[HC_VALUE_CAP];
    if (hcModulePrefix(path, "\\SystemRoot\\", 12)) return hcNativeFolder(loaded, path);
    if (!*path || *path == '\\' || strchr(path, ':') || strlen(path) + 13 > sizeof(rooted))
        return -1;
    strcpy(rooted, "\\SystemRoot\\");
    strcat(rooted, path);
    return hcNativeFolder(loaded, rooted);
}

/* Require the bare entry for the stock boot file system. Scan services
 * once for all bare entries because another service could claim the same name. */
static int hcNativeBootFolders(HcNativeGraph *graph, const HcNative *ops)
{
    static const char fsFolder[] = "\\SystemRoot\\System32\\Drivers\\";
    const HcNativeLoaded *loaded = graph->loaded;
    char service[HC_IMPORT_CAP], path[HC_VALUE_CAP];
    char fsService[HC_IMPORT_CAP], fsPath[sizeof(fsFolder) + HC_IMPORT_CAP + sizeof(".sys") - 2];
    char *fsFile = fsPath + sizeof(fsFolder) - 1;
    unsigned index, i;
    int r, foundFs = 0;

    if (!loaded->fileSystem ||
        loaded->fileSystem(loaded->context, fsService, sizeof(fsService)) != 1) return 0;
    strcpy(fsPath, fsFolder);
    strcpy(fsFile, fsService);
    strcat(fsFile, ".sys");
    /* The loader brings in the stock boot file system regardless of its Start. */
    if (ops->openService(ops->context, fsService) != 1) return 0;
    r = ops->readString(ops->context, 0, "ImagePath", path, sizeof(path));
    ops->closeKeys(ops->context);
    if (r == 1) {
        if (!hcSame(path, fsPath) &&
            !hcSame(path, fsPath + sizeof("\\SystemRoot\\") - 1)) return 0;
    } else if (r != 0) return 0;

    for (index = 0; ; ++index) {
        const char *file;
        unsigned long start;
        int folder;
        r = ops->next(ops->context, index, service, sizeof(service));
        if (r == 0) break;
        if (r != 1 || ops->openService(ops->context, service) != 1) return 0;
        r = ops->start(ops->context, &start);
        /* The boot file system's ImagePath has already been resolved. */
        if (r != 1 || start != 0 || hcSame(service, fsService)) {
            ops->closeKeys(ops->context);
            if (r < 0) return 0;
            continue;
        }
        r = ops->readString(ops->context, 0, "ImagePath", path, sizeof(path));
        ops->closeKeys(ops->context);
        if (r != 0 && r != 1) return 0;
        folder = r == 0 ? 1 : -1;
        if (r == 0) {
            strcpy(path, service);
            strcat(path, ".sys");
        }
        file = strrchr(path, '\\');
        file = file ? file + 1 : path;
        for (i = 0; i < graph->loadedCount; ++i) {
            HcNativeLoadedEntry *entry = &graph->entries[i];
            if (!entry->bare) continue;
            r = hcNativeName(entry->binding.file, file, 0);
            if (r < 0) return 0;
            if (r == 0) continue;
            if (folder < 0) folder = hcBootImageFolder(graph->loaded, path);
            if (folder < 0 || folder > 1 ||
                (entry->binding.folder >= 0 && entry->binding.folder != folder)) return 0;
            entry->binding.folder = folder;
        }
    }
    for (i = 0; i < graph->loadedCount; ++i) {
        HcNativeLoadedEntry *entry = &graph->entries[i];
        if (!entry->bare) continue;
        r = hcNativeName(entry->binding.file, fsFile, 0);
        if (r < 0) return 0;
        if (r == 1) {
            if (entry->binding.folder >= 0 && entry->binding.folder != 1) return 0;
            entry->binding.folder = 1;
            foundFs = 1;
        } else if (entry->binding.folder < 0) return 0;
    }
    return foundFs;
}

static int hcNativeEnumerate(HcNativeGraph *graph, const HcNative *ops)
{
    const HcNativeLoaded *loaded = graph->loaded;
    unsigned i;
    int pastKernel = 0;
    if (!loaded->next || !loaded->read || !loaded->windows || !loaded->system) return 0;
    for (i = 0; ; ++i) {
        HcLoadedImage image;
        HcNativeLoadedEntry *entry;
        const char *path;
        int r = loaded->next(loaded->context, i, &image);
        if (r == 0) break;
        if (r != 1 || i == HC_NATIVE_LOADED_CAP || image.index != i) return 0;
        if (image.initOrder) {
            if (i < 2) return 0;
            pastKernel = 1;
            continue;
        }
        if (pastKernel) return 0;
        path = image.path;
        if (!path || !image.file[0] || !memchr(image.file, 0, sizeof(image.file))) return 0;
        entry = &graph->entries[graph->loadedCount++];
        strcpy(entry->binding.file, image.file);
        entry->binding.base = i == 0 ? "ntoskrnl.exe" : i == 1 ? "hal.dll" : entry->binding.file;
        if (!strchr(path, '\\')) {
            entry->bare = entry->boot = 1;
            entry->binding.folder = -1;
        } else {
            entry->binding.folder = hcNativeFolder(loaded, path);
            if (entry->binding.folder < 0) return 0;
            entry->boot = i < 2 || (path[0] == '\\' &&
                          !hcModulePrefix(path, "\\SystemRoot\\", 12) &&
                          !hcModulePrefix(path, "\\??\\", 4));
        }
        if (i < 2 && entry->binding.folder != 0) return 0;
    }
    if (i < 2 || !hcNativeBootFolders(graph, ops)) return 0;
    /* Service group order alone does not establish when PnP loads an
     * image. Only the boot images are guaranteed at the binding point. */
    for (i = 0; i < graph->loadedCount; ++i) {
        const HcNativeLoadedEntry *entry = &graph->entries[i];
        if (entry->binding.folder < 0) return 0;
        if (entry->boot) graph->order[graph->orderCount++] = &entry->binding;
    }
    return 1;
}

/* Only ORDER answers loader name lookups. Reading an image does not
 * change its position or give its file cache entry a place in the list. */
static int hcNativeLookup(const HcNativeGraph *graph, const char *name, size_t prefix,
                           const HcNativeBinding **binding)
{
    unsigned i;
    for (i = 0; i < graph->orderCount; ++i) {
        int r = hcNativeName(graph->order[i]->base, name, prefix);
        if (r == 1) *binding = graph->order[i];
        if (r != 0) return r;
    }
    return 0;
}

static int hcNativeFile(HcNativeGraph *graph, const char *name, int folder, HcNativeModule **file)
{
    const HcNativeLoaded *loaded = graph->loaded;
    HcNativeModule *module;
    unsigned i;
    int r;
    for (i = 0; i < graph->count; ++i) {
        module = &graph->files[i];
        if (module->binding.folder == folder && hcSame(module->binding.file, name)) {
            *file = module;
            return 1;
        }
    }
    if (graph->count == HC_NATIVE_MODULE_CAP || folder < 0 || folder > 1) return -1;
    module = &graph->files[graph->count];
    r = loaded->read(loaded->context, name, folder, &module->data, &module->size);
    if (r != 1) return r;
    strcpy(module->binding.file, name);
    module->binding.base = module->binding.file;
    module->binding.folder = folder;
    ++graph->count;
    *file = module;
    return 1;
}

/* A session image from another folder could have different bindings
 * for its own imports even if both copies have identical bytes. */
static int hcNativeLocal(const HcNativeVisit *visit, const char *name, HcNativeModule **file)
{
    HcNativeGraph *graph = visit->graph;
    const char *local = name;
    unsigned i;
    int r, folder = visit->importerInDrivers;
    for (i = 0; i < graph->loadedCount; ++i) {
        const HcNativeLoadedEntry *entry = &graph->entries[i];
        if (entry->boot) continue;
        r = hcNativeName(entry->binding.base, name, 0);
        if (r < 0) return -1;
        if (r == 0) continue;
        if (entry->binding.folder != folder) return -1;
        local = entry->binding.file;
    }
    r = hcNativeFile(graph, local, folder, file);
    return r != 1 && local != name ? -1 : r;
}

/* Return 1 when bound, 0 for a missing file, 2 for a missing import in
 * the dependency, or -1 when the binding cannot be established. */
static int hcNativeModule(HcNativeVisit *visit, const char *name,
                          const HcNativeBinding **binding, HcNativeModule **file)
{
    HcNativeGraph *graph = visit->graph;
    HcNativeModule *module;
    unsigned i;
    int r = hcNativeLookup(graph, name, 0, binding);
    if (r < 0) return -1;
    if (r == 1)
        return hcNativeFile(graph, (*binding)->file, (*binding)->folder, file) == 1 ? 1 : -1;
    if (graph->original && hcNativeName(graph->original, name, 0) != 0) return -1;
    for (i = 0; i < graph->count; ++i)
        if (graph->files[i].state == HC_MODULE_RESOLVING &&
            hcNativeName(graph->files[i].binding.base, name, 0) != 0) return -1;
    r = hcNativeLocal(visit, name, file);
    if (r != 1) return r;
    module = *file;
    if (module->state == HC_MODULE_FAILED) return 2;
    if (visit->depth == HC_NATIVE_DEPTH_CAP) return -1;
    module->state = HC_MODULE_RESOLVING;
    r = hcNativeWalk(graph, module->data, module->size, module->binding.base,
                     module->binding.folder, visit->depth + 1);
    if (r == HC_NATIVE_UNREADABLE) return -1;
    if (r == HC_NATIVE_MISSING) {
        module->state = HC_MODULE_FAILED;
        return 2;
    }
    module->state = HC_MODULE_RESOLVED;
    *binding = &module->binding;
    graph->order[graph->orderCount++] = *binding;
    return 1;
}

static int hcNativeWalk(HcNativeGraph *graph, const unsigned char *image, unsigned long size,
                        const char *importer, int importerInDrivers, unsigned depth)
{
    HcNativeVisit visit;
    visit.graph = graph;
    visit.importer = importer;
    visit.importerInDrivers = importerInDrivers;
    visit.depth = depth;
    visit.unreadable = 0;
    visit.missing = 0;
    if (HcWalkImportedNames(image, size, hcNativeVisit, &visit) < 0 || visit.unreadable)
        return HC_NATIVE_UNREADABLE;
    return visit.missing ? HC_NATIVE_MISSING : HC_NATIVE_LOADS;
}

/* Follow up to four forwarders. Record the first missing symbol and still
 * check the rest of the graph for unreadable modules and imports. */
static int hcBindOne(HcNativeVisit *visit, const char *module, const char *name,
                     unsigned long ordinal)
{
    char wanted[HC_IMPORT_CAP], forward[HC_IMPORT_CAP];
    HcNativeGraph *graph = visit->graph;
    char *why = graph->missing;
    const char *want = name;
    unsigned long number = ordinal;
    int hop, status;
    const HcNativeBinding *binding = NULL;
    HcNativeModule *dependency;
    status = hcNativeModule(visit, module, &binding, &dependency);
    if (status < 0) return 0;
    if (status == 2) {
        visit->missing = 1;
        return 1;
    }
    if (status == 0) {
        visit->missing = 1;
        if (graph->missingCount++ == 0) {
            if (visit->importer) {
                strcpy(why, visit->importer);
                strcat(why, ": ");
            }
            strcat(why, module);
            strcat(why, " is not there");
        }
        return 1;
    }
    if (name) strcpy(wanted, name);
    for (hop = 0; hop < 5; ++hop) {
        HcExports e;
        unsigned i;
        size_t prefix;
        int r, competing = 0;
        const char *dot;
        r = HcReadExports(&e, dependency->data, dependency->size);
        if (r == 1) r = HcExportFind(&e, want ? wanted : NULL, number, forward);
        else if (r == 0) r = HC_EXPORT_MISSING;
        if (r < 0) return 0;
        if (r == HC_EXPORT_MISSING) visit->missing = 1;
        if (r == HC_EXPORT_MISSING && graph->missingCount++ == 0) {
            char digits[12];
            int i = 0;
            if (visit->importer) {
                strcpy(why, visit->importer);
                strcat(why, ": ");
            }
            if (want) strcat(why, wanted);
            else {
                strcat(why, "ordinal ");
                do { digits[i++] = (char)('0' + number % 10); number /= 10; } while (number);
                r = (int)strlen(why);
                while (i) why[r++] = digits[--i];
                why[r] = 0;
            }
            strcat(why, " in ");
            strcat(why, hop ? binding->base : module);
        }
        if (r != HC_EXPORT_FORWARD) return 1;
        if (hop == 4) return 0;
        dot = strchr(forward, '.');
        if (!dot || dot == forward || !dot[1]) return 0;
        prefix = (size_t)(dot - forward);
        if (hcNativeLookup(graph, forward, prefix, &binding) != 1) return 0;
        /* A post-boot image could precede a target appended by the walk. */
        for (i = 0; i < graph->loadedCount; ++i) {
            const HcNativeLoadedEntry *entry = &graph->entries[i];
            if (entry->boot && &entry->binding == binding) break;
            if (!entry->boot && hcNativeName(entry->binding.base, forward, prefix) != 0)
                competing = 1;
        }
        if (i == graph->loadedCount && competing) return 0;
        if (hcNativeFile(graph, binding->file, binding->folder, &dependency) != 1) return 0;
        /* Windows 2000 resolves the whole suffix as an export name. */
        strcpy(wanted, dot + 1);
        want = wanted;
    }
    return 0;
}

static int hcNativeVisit(void *context, const char *module, const char *name, unsigned long ordinal)
{
    HcNativeVisit *visit = (HcNativeVisit *)context;
    visit->unreadable = !hcBindOne(visit, module, name, ordinal);
    return !visit->unreadable;
}

/* MISSING has space for HC_NATIVE_MISSING_CAP bytes. */
static int HcNativeMissingLoaded(const unsigned char *original, unsigned long originalSize,
                                 const char *originalName, const HcNative *ops, char *missing)
{
    HcNativeGraph *graph = (HcNativeGraph *)malloc(sizeof(*graph));
    unsigned i;
    int result = HC_NATIVE_UNREADABLE;
    missing[0] = 0;
    if (!graph) return HC_NATIVE_UNREADABLE;
    memset(graph, 0, sizeof(*graph));
    graph->loaded = &ops->loaded;
    graph->missing = missing;
    graph->original = originalName;
    if (hcNativeEnumerate(graph, ops))
        result = hcNativeWalk(graph, original, originalSize, NULL, 1, 0);
    for (i = 0; i < graph->count; ++i) free(graph->files[i].data);
    free(graph);
    return result;
}

static int hcNativeFail(char *what, int whatCapacity, const char *service, const char *text)
{
    hcAppend(what, whatCapacity, service);
    hcAppend(what, whatCapacity, text);
    return HC_NATIVE_UNREADABLE;
}

/* VALUE has a NUL at SIZE. SIZE is bounded by the registry read buffer. */
static int hcStringLength(const char *value, unsigned long size)
{
    while (size && !value[size - 1]) --size;
    if (strlen(value) != size) return -1;
    return (int)size;
}

#define HC_ENUM_ROOT "System\\CurrentControlSet\\Enum"

#define HC_CLASS_ROOT "System\\CurrentControlSet\\Control\\Class"

/* Validate the whole list even when an earlier entry matches. Registry
 * strings read with RegQueryValueEx need not have stored terminators. */
static int hcMultiHas(const char *data, unsigned long size, const char *service)
{
    size_t serviceLength = strlen(service);
    int found = 0;
    while (size && *data) {
        const char *end = (const char *)memchr(data, 0, size);
        unsigned long length = end ? (unsigned long)(end - data) : size;
        unsigned long i;
        if (length == serviceLength) {
            for (i = 0; i < length; ++i)
                if (hcLower(data[i]) != hcLower(service[i])) break;
            if (i == length) found = 1;
        }
        if (!end) break;
        data += length + 1;
        size -= length + 1;
    }
    return found;
}

static int hcNativeFilters(const HcNative *ops, const char *path, const char *service, int *found,
                           char *what, int whatCapacity)
{
    static const char *const names[] = {"UpperFilters", "LowerFilters"};
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        char *data;
        unsigned long size;
        int r = ops->multiValue(ops->context, path, names[i], &data, &size);
        if (r < 0) {
            hcNativeFail(what, whatCapacity, service, ": cannot read the filters of HKEY_LOCAL_MACHINE\\");
            hcAppend(what, whatCapacity, path);
            return -1;
        }
        if (r == 1) {
            if (hcMultiHas(data, size, service)) *found = 1;
            free(data);
        }
    }
    return 1;
}

static int hcClassGuid(const char *name)
{
    unsigned i;
    if (strlen(name) != 38 || name[0] != '{' || name[37] != '}') return 0;
    for (i = 1; i < 37; ++i) {
        int c = hcLower(name[i]);
        if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (c != '-') return 0;
        } else if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return 0;
    }
    return 1;
}

static int hcClassFilters(const HcNative *ops, const char *service, int *found,
                          char *what, int whatCapacity)
{
    char name[256], path[HC_PATH_CAP];
    unsigned i;
    for (i = 0; ; ++i) {
        int r = ops->subkey(ops->context, HC_CLASS_ROOT, i, name, sizeof(name));
        if (r == 0) return 0;
        if (r < 0) break;
        if (!hcClassGuid(name)) continue;
        if (!hcJoin(path, HC_CLASS_ROOT, name)) break;
        if (hcNativeFilters(ops, path, service, found, what, whatCapacity) < 0) return -1;
    }
    hcNativeFail(what, whatCapacity, service, ": cannot read the class filters under HKEY_LOCAL_MACHINE\\" HC_CLASS_ROOT);
    return -1;
}

/* The system can load a service for any device instance that names it
 * as its service or filter, or any class that names it as a filter.
 * Check all instances, including unplugged devices. Enum\Root\LEGACY_*
 * records services started without a device. */
static int HcDeviceInstances(const HcNative *ops, const char *service, int *found,
                             char *what, int whatCapacity)
{
    char bus[256], id[256], instance[256], value[HC_VALUE_CAP];
    char busPath[HC_PATH_CAP], idPath[HC_PATH_CAP], instancePath[HC_PATH_CAP];
    const char *path;
    unsigned i, j, k;
    int r;
    *found = 0;
    for (i = 0; ; ++i) {
        path = HC_ENUM_ROOT;
        r = ops->subkey(ops->context, path, i, bus, sizeof(bus));
        if (r == 0) break;
        if (r < 0 || !hcJoin(busPath, path, bus)) goto unreadable;
        for (j = 0; ; ++j) {
            path = busPath;
            r = ops->subkey(ops->context, path, j, id, sizeof(id));
            if (r == 0) break;
            if (r < 0 || !hcJoin(idPath, path, id)) goto unreadable;
            if (hcSame(bus, "Root") && strlen(id) >= 7) {
                char legacy[8];
                memcpy(legacy, id, 7);
                legacy[7] = 0;
                if (hcSame(legacy, "LEGACY_")) continue;
            }
            for (k = 0; ; ++k) {
                path = idPath;
                r = ops->subkey(ops->context, path, k, instance, sizeof(instance));
                if (r == 0) break;
                if (r < 0 || !hcJoin(instancePath, path, instance)) goto unreadable;
                r = ops->value(ops->context, instancePath, "Service", value, sizeof(value));
                if (r != 0 && r != 1) {
                    hcNativeFail(what, whatCapacity, service, ": cannot read the Service value of HKEY_LOCAL_MACHINE\\");
                    hcAppend(what, whatCapacity, instancePath);
                    return -1;
                }
                if (r == 1 && hcSame(value, service)) *found = 1;
                if (hcNativeFilters(ops, instancePath, service, found, what, whatCapacity) < 0) return -1;
            }
        }
    }
    if (hcClassFilters(ops, service, found, what, whatCapacity) < 0) return -1;
    return 1;
unreadable:
    hcNativeFail(what, whatCapacity, service, ": cannot read the keys under HKEY_LOCAL_MACHINE\\");
    hcAppend(what, whatCapacity, path);
    return -1;
}

/* Check the saved original even beside a vendor ImagePath because kit
 * 1.2's uninstaller can restore it. A live stub still requires a matching
 * saved original and image name. Return HC_NATIVE_LOADS when there is no
 * stub and no saved original, the service will not load (Start >= 3 and no
 * instance or class names it), or the saved image binds natively.
 * HC_NATIVE_MISSING appends "SERVICE (FILE.SYS: what is missing)" to NAMES.
 * HC_NATIVE_UNREADABLE appends the reason to WHAT. */
static int HcNdis51NativeService(const HcNative *ops, const char *drivers, const char *service,
                                 char *names, int namesCapacity, char *what, int whatCapacity)
{
    char value[HC_VALUE_CAP], saved[HC_VALUE_CAP], path[HC_PATH_CAP];
    char missing[HC_NATIVE_MISSING_CAP];
    const char *file;
    unsigned char *image;
    unsigned long size = 0, start = 0;
    int found, r, stub = 0, image51 = 0, result;
    r = ops->openService(ops->context, service);
    if (r == 0) return HC_NATIVE_LOADS;
    if (r < 0) return hcNativeFail(what, whatCapacity, service, ": cannot open the service key");
    r = ops->readString(ops->context, 0, "ImagePath", value, sizeof(value));
    if (r < 0) { ops->closeKeys(ops->context); return hcNativeFail(what, whatCapacity, service, ": cannot read ImagePath"); }
    /* A stub's ImagePath is short: one longer than the buffer names no stub. */
    if (r == 1) stub = hcAdoptOwnStub(&HcNdis51Desc, value, 1);
    r = ops->openParameters(ops->context);
    if (r < 0) { ops->closeKeys(ops->context); return hcNativeFail(what, whatCapacity, service, ": cannot open Parameters"); }
    if (r == 0) {
        ops->closeKeys(ops->context);
        return stub ? hcNativeFail(what, whatCapacity, service, ": adopted with no Parameters key") : HC_NATIVE_LOADS;
    }
    if (stub) {
        image51 = ops->readString(ops->context, 1, "WkNdis51Image", value, sizeof(value));
        if (image51 != 0 && image51 != 1) {
            ops->closeKeys(ops->context);
            return hcNativeFail(what, whatCapacity, service, ": cannot read WkNdis51Image");
        }
    }
    r = ops->readString(ops->context, 1, "WkNdis51OriginalImagePath", saved, sizeof(saved));
    if (r != 0 && r != 1) {
        ops->closeKeys(ops->context);
        return hcNativeFail(what, whatCapacity, service, ": cannot read WkNdis51OriginalImagePath");
    }
    if (!stub && r == 0) { ops->closeKeys(ops->context); return HC_NATIVE_LOADS; }
    file = r == 1 ? hcDriverName(saved) : NULL;
    if (stub && (!file || image51 != 1 || !hcSame(file, value))) {
        ops->closeKeys(ops->context);
        hcAppend(what, whatCapacity, service);
        hcAppend(what, whatCapacity, ": ");
        hcAppend(what, whatCapacity, hcAdoptMismatch);
        return HC_NATIVE_UNREADABLE;
    }
    r = ops->start(ops->context, &start);
    ops->closeKeys(ops->context);
    if (r != 1) return hcNativeFail(what, whatCapacity, service, ": cannot read Start");
    if (start == 0) return hcNativeFail(what, whatCapacity, service, ": boot loader binding is unreadable");
    if (start >= 3) {
        if (HcDeviceInstances(ops, service, &found, what, whatCapacity) < 0) return HC_NATIVE_UNREADABLE;
        if (!found) return HC_NATIVE_LOADS;
    }
    if (!file || !hcJoin(path, drivers, file))
        return hcNativeFail(what, whatCapacity, service, ": the saved ImagePath is not in System32\\Drivers");
    image = ops->readFile(ops->context, path, &size);
    if (!image) {
        hcNativeFail(what, whatCapacity, service, ": cannot read ");
        hcAppend(what, whatCapacity, file);
        return HC_NATIVE_UNREADABLE;
    }
    result = HcNativeMissingLoaded(image, size, file, ops, missing);
    free(image);
    if (result == HC_NATIVE_UNREADABLE) {
        hcNativeFail(what, whatCapacity, service, ": cannot read the imports of ");
        hcAppend(what, whatCapacity, file);
        hcAppend(what, whatCapacity, " against the system's modules");
        return HC_NATIVE_UNREADABLE;
    }
    if (result == HC_NATIVE_MISSING) {
        if (names[0]) hcAppend(names, namesCapacity, ", ");
        hcAppend(names, namesCapacity, service);
        hcAppend(names, namesCapacity, " (");
        hcAppend(names, namesCapacity, file);
        hcAppend(names, namesCapacity, ": ");
        hcAppend(names, namesCapacity, missing);
        hcAppend(names, namesCapacity, ")");
    }
    return result;
}

/* Every service (HOSTCTL ndis51 native): HC_NATIVE_LOADS when every saved
 * image the system would load binds natively, HC_NATIVE_MISSING with each
 * image that lacks an import in NAMES, HC_NATIVE_UNREADABLE at the first key, value or
 * image it cannot read (WHAT says which). */
static int HcNdis51Native(const HcNative *ops, const char *drivers,
                          char *names, int namesCapacity, char *what, int whatCapacity)
{
    unsigned index;
    int found = 0;
    names[0] = what[0] = 0;
    for (index = 0; ; ++index) {
        char name[256];
        int r = ops->next(ops->context, index, name, sizeof(name));
        if (r < 0) {
            hcAppend(what, whatCapacity, "cannot enumerate the services");
            return HC_NATIVE_UNREADABLE;
        }
        if (r == 0) return found ? HC_NATIVE_MISSING : HC_NATIVE_LOADS;
        r = HcNdis51NativeService(ops, drivers, name, names, namesCapacity, what, whatCapacity);
        if (r == HC_NATIVE_UNREADABLE) return r;
        if (r == HC_NATIVE_MISSING) found = 1;
    }
}

/* On XP, Server 2003 and Vista: the 6.00 stubs, and the 1.20 stubs and their private
 * copies an earlier kit adopted through (record 0039), each found by its
 * ImagePath alone as on 2000, whether or not WkW120Image is set. */
static int HcWdm600InUse(const HcInuse *ops, char *names, int namesCapacity,
                         char *what, int whatCapacity)
{
    HcStubSet sets[2];
    sets[0].stubL = "WKS600L.SYS"; sets[0].stubU = "WKS600U.SYS"; sets[0].stubA = NULL;
    sets[0].lead = hcWdm600CopyLead; sets[0].kinds = hcWdm600CopyKinds;
    sets[1].stubL = "WKW120L.SYS"; sets[1].stubU = "WKW120U.SYS"; sets[1].stubA = "WKW120A.SYS";
    sets[1].lead = hcWdmCopyLead; sets[1].kinds = hcWdmCopyKinds;
    return HcInUseScan(ops, sets, 2, "WkW120Image", names, namesCapacity, what, whatCapacity);
}

/* Level 6.00 is required by adopted KMDF images. An unreadable binding
 * leaves the result unknown so Setup and HOSTCTL preserve the level. */
static int HcWdmKmdfInUse(const HcInuse *ops, const char *drivers,
                          int (*imports)(void *, const char *, const char *), void *context,
                          char *service, int serviceCapacity, char path[HC_PATH_CAP])
{
    unsigned index;
    for (index = 0; ; ++index) {
        char image[HC_VALUE_CAP] = {0};
        const char *leaf;
        int r = ops->next(ops->context, index, service, serviceCapacity);
        if (r <= 0) return r < 0 ? HC_INUSE_UNREADABLE : HC_INUSE_NONE;
        if (ops->openService(ops->context, service) != 1) return HC_INUSE_UNREADABLE;
        r = ops->openParameters(ops->context);
        if (r == 1) r = ops->readImage(ops->context, image, sizeof(image));
        if (!r) {
            /* A framework unload or an incomplete transaction can leave the
             * stub in ImagePath while its Parameters value is absent. */
            r = ops->readImagePath(ops->context, image, sizeof(image));
            ops->closeKeys(ops->context);
            if (r < 0 || (r == 1 && (!memchr(image, 0, sizeof(image)) ||
                hcIsStubPathOf(image, "WKS600L.SYS", "WKS600U.SYS", NULL, NULL, NULL) ||
                hcIsStubPathOf(image, "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS",
                               hcWdmCopyLead, hcWdmCopyKinds)))) return HC_INUSE_UNREADABLE;
            continue;
        }
        ops->closeKeys(ops->context);
        if (r < 0) return HC_INUSE_UNREADABLE;
        if (!memchr(image, 0, sizeof(image)) ||
            !(leaf = hcWks600Driver(image, drivers)) || leaf != image ||
            !hcJoin(path, drivers, leaf) || strlen(path) >= HC_NT_PATH_CAP)
            return HC_INUSE_UNREADABLE;
        r = imports(context, path, "wdfldr.sys");
        if (r < 0) return HC_INUSE_UNREADABLE;
        if (r) return HC_INUSE_FOUND;
    }
}

/* The operations behind HcHostInstall, HcHostRegister and
 * HcHostUnregister: the copy and removal of the host's image and the
 * Service Control Manager calls. prepare places and flushes the image in
 * DRIVERS, replacing it only when requested by HOSTCTL install; remove deletes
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
    int (*remove)(void *context, const char *path);
    int (*open)(void *context, void **out);
    int (*create)(void *context, void *scm);
    int (*stop)(void *context, void *scm);
    int (*deleteService)(void *context, void *scm);
    void (*close)(void *context, void *handle);
    int (*present)(void *context, void *scm); /* 1 present, 0 absent, -1 error */
    int (*prepare)(void *context, const char *from, const char *to, int replace);
} HcHost;

#define HC_HOST_SERVICE "WDMHOST"
#define HC_HOST_NAME HC_HOST_SERVICE ".SYS"
#define HC_HOST_CREATED 0    /* the service was made by this call */
#define HC_HOST_PRESENT 1    /* a service of the name was already there, left as found */
#define HC_HOST_FAILED  2    /* the copy or the manager failed */

/* Whether a command that takes a service name (svcload, ndis6 image,
 * wdm120 adopt, ndis51 adopt) must refuse it: WDMHOST, the driver host's
 * service, from GetVersion's value on Windows 2000 and later, where no
 * driver host runs and the WDMHOST key makes the NDIS 6.20 Setup refuse. */
#define HC_HOST_SERVICE_REFUSAL "WDMHOST is the driver host's service, used on NT 3.1 to 4.0 only; " \
    "nothing was changed.\n"
static int HcHostServiceRefused(const char *name, unsigned long version)
{
    return hcSame(name, HC_HOST_SERVICE) && !HcHostDriversApply(version);
}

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
    if (!ops->prepare || !ops->prepare(ops->context, from, dest, 1)) return HC_HOST_FAILED;
    if (!ops->open(ops->context, &scm)) return HC_HOST_FAILED;
    result = ops->create(ops->context, scm);
    ops->close(ops->context, scm);
    return result == 1 ? HC_HOST_CREATED : result == 0 ? HC_HOST_PRESENT : HC_HOST_FAILED;
}

/* Leave a found service as it is. Prepare includes the durability barrier
 * for the copied image, before CreateService can publish its ImagePath. */
static int HcHostRegister(const HcHost *ops, const char *drivers, const char *sourceDir)
{
    char from[HC_PATH_CAP], dest[HC_PATH_CAP];
    void *scm = NULL;
    int result;
#ifndef WKRT_H
    assert(ops->present && ops->prepare);
#endif
    if (!ops->present || !ops->prepare) return HC_HOST_FAILED;
    if (!hcJoin(dest, drivers, HC_HOST_NAME) || !hcJoin(from, sourceDir, HC_HOST_NAME))
        return HC_HOST_FAILED;
    if (!ops->open(ops->context, &scm)) return HC_HOST_FAILED;
    result = ops->present(ops->context, scm);
    if (result == 0) {
        result = -1;
        if (ops->prepare(ops->context, from, dest, 0))
            result = ops->create(ops->context, scm);
        result = result == 1 ? HC_HOST_CREATED : result == 0 ? HC_HOST_PRESENT : HC_HOST_FAILED;
    } else {
        result = result == 1 ? HC_HOST_PRESENT : HC_HOST_FAILED;
    }
    ops->close(ops->context, scm);
    return result;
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
