/* hostctl_lib.h - what HOSTCTL install does to place a library the installed
 * driver imports (design record 0033, section 3.9, question 327): the
 * import scan of a PE image and the no-replace placement of the library in
 * System32\Drivers. Both are plain C over a buffer and a table of file
 * operations, so that the host test qa/hostctl_test.c runs them on a fake
 * disk and HOSTCTL.EXE runs them on the real one. WDM adoption (record
 * 0039, section 3.2) uses testable registry and file operations,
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

/* The host's WdmMaxLevel keeps its set on NT (record 0086:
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

typedef int (*HC_IMPORT_READ)(void *context, unsigned long at, void *out, unsigned bytes);

static int hcImportBytes(HC_IMPORT_READ fetch, void *context, unsigned long size,
                         const unsigned char *sections, unsigned count, unsigned long rva,
                         unsigned char *out, unsigned bytes)
{
    unsigned k;
    for (k = 0; k < bytes; ++k) {
        unsigned i;
        for (i = 0; i < count; ++i) {
            const unsigned char *s = sections + i * 40;
            unsigned long start = hcU32(s + 12), extent = hcU32(s + 8);
            unsigned long backed = hcU32(s + 16), raw = hcU32(s + 20), inside;
            if (!extent) extent = backed;
            if (backed > extent) backed = extent;
            if (rva < start || rva - start >= extent) continue;
            inside = rva - start;
            if (backed && (raw >= size || size - raw < backed)) return 0;
            if (inside < backed) {
                if (!fetch(context, raw + inside, out + k, 1)) return 0;
            } else out[k] = 0;
            break;
        }
        if (i == count) return 0;
        ++rva;
    }
    return 1;
}

/* Count imports of NAME, or return -1 for malformed data or an unreadable
 * range. Bound reads to the PE headers, descriptors and module names. */
static int hcReadImageImports(HC_IMPORT_READ fetch, void *context, unsigned long size,
                              const char *name, unsigned machine)
{
    unsigned char dos[64], header[24], optional[128], sections[96 * 40];
    unsigned long pe, opt, table, dir, dirSize, n;
    unsigned count, optSize, directory = machine == 0x8664 ? 112 : 96;
    int found = 0;
    if (size < sizeof(dos) || !fetch(context, 0, dos, sizeof(dos)) ||
        dos[0] != 'M' || dos[1] != 'Z') return -1;
    pe = hcU32(dos + 0x3c);
    if (pe > size || size - pe < sizeof(header) ||
        !fetch(context, pe, header, sizeof(header)) || memcmp(header, "PE\0\0", 4)) return -1;
    if (machine && hcU16(header + 4) != machine) return -1;
    count = hcU16(header + 6);
    if (count > 96) return -1;
    optSize = hcU16(header + 20);
    opt = pe + sizeof(header);
    if (optSize < directory + 16 || size - opt < optSize ||
        !fetch(context, opt, optional, directory + 16) ||
        hcU16(optional) != (machine == 0x8664 ? 0x20B : 0x10B)) return -1;
    if (hcU32(optional + directory - 4) < 2) return 0;
    dir = hcU32(optional + directory + 8);
    dirSize = hcU32(optional + directory + 12);
    if (!dir || !dirSize) return machine && (dir || dirSize) ? -1 : 0;
    table = opt + optSize;
    if (count > (size - table) / 40) count = (unsigned)((size - table) / 40);
    if (!count || !fetch(context, table, sections, count * 40)) return -1;
    for (n = 0; (n + 1) * 20 <= dirSize; ++n) {
        unsigned char entry[20], c;
        unsigned long nameRva, i;
        unsigned k;
        int same = 1;
        if (n >= 1024 || dir > 0xFFFFFFFFUL - 20 - n * 20 ||
            !hcImportBytes(fetch, context, size, sections, count, dir + n * 20, entry, sizeof(entry)))
            return -1;
        for (k = 0; k < sizeof(entry) && !entry[k]; ++k) {}
        if (k == sizeof(entry)) return found;
        nameRva = hcU32(entry + 12);
        if (!nameRva) return -1;
        for (i = 0; ; ++i) {
            int a, b;
            if (i > 255 || nameRva > 0xFFFFFFFFUL - i ||
                !hcImportBytes(fetch, context, size, sections, count, nameRva + i, &c, 1)) return -1;
            a = hcLower(c);
            b = hcLower((unsigned char)name[i]);
            if (a != b) same = 0;
            if (!a || !b) break;
        }
        if (same) ++found;
    }
    return -1;
}

static int hcReadImageMemory(void *context, unsigned long at, void *out, unsigned bytes)
{
    memcpy(out, (const unsigned char *)context + at, bytes);
    return 1;
}

/* The memory walker reads through the same mapped section bounds. */
static int hcByte(const unsigned char *image, unsigned long size, unsigned long sections,
                  unsigned count, unsigned long rva, unsigned *out)
{
    unsigned char byte;
    if (sections > size) return 0;
    if (count > (size - sections) / 40) count = (unsigned)((size - sections) / 40);
    if (!hcImportBytes(hcReadImageMemory, (void *)image, size, image + sections,
                       count, rva, &byte, 1)) return 0;
    *out = byte;
    return 1;
}

static int hcImageImports(const unsigned char *image, unsigned long size, const char *name,
                          unsigned machine)
{
    return hcReadImageImports(hcReadImageMemory, (void *)image, size, name, machine);
}

static int HcImportsModule(const unsigned char *image, unsigned long size, const char *name)
{
    int count = hcImageImports(image, size, name, 0);
    return count > 0 ? 1 : count;
}

/* The native stub's PE32 and PE32+ machine/magic pairs (record 0088). */
#define HC_MACHINE_X86 0x014c
#define HC_MACHINE_AMD64 0x8664

static int hcReadWks600Imports(HC_IMPORT_READ fetch, void *context, unsigned long size,
                               const char *module, unsigned machine)
{
    int count;
    if (machine != HC_MACHINE_X86 && machine != HC_MACHINE_AMD64) return -1;
    count = hcReadImageImports(fetch, context, size, module, machine);
    return count > 0 ? 1 : count;
}

static int HcWks600Imports(const unsigned char *image, unsigned long size, const char *module,
                           unsigned machine)
{
    return hcReadWks600Imports(hcReadImageMemory, (void *)image, size, module, machine);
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

/* The driver host's image, for a registration that replaces no file. The
 * copy is staged and moved as HcPlaceFile does it, so a run cut anywhere
 * leaves no part of an image under the real name and the next run places it
 * whole. The very same image already there, of a run cut before its service
 * was made, is taken; another one might belong to another installer and
 * fails. SAME compares two files. HC_PLACED when this call's move put the
 * image there, HC_IMAGE_THERE when the same one was there, 0 when it failed. */
#define HC_IMAGE_THERE 2
static int HcPlaceHostImage(const HcFiles *files, int (*same)(void *context, const char *from, const char *to),
                            const char *drivers, const char *from, const char *dest, char *stray)
{
    int placed = HcPlaceFile(files, drivers, from, dest, stray);
    if (placed == HC_PLACED) return HC_PLACED;
    return placed == HC_PRESENT && same(files->context, from, dest) ? HC_IMAGE_THERE : 0;
}

static int HcPlaceLibrary(const HcFiles *files, const char *drivers, const char *sourceDir,
                          const char *name, char *stray)
{
    char dest[HC_PATH_CAP], from[HC_PATH_CAP];
    stray[0] = 0;
    if (!hcJoin(dest, drivers, name) || !hcJoin(from, sourceDir, name)) return HC_FAILED;
    return HcPlaceFile(files, drivers, from, dest, stray);
}

/* Puts FROM in the place of a system file that programs may have mapped.
 * The new bytes are whole at STAGE, on TO's volume, before TO is touched:
 * a move over it, or, with TO mapped, TO moved aside to OLD and the stage
 * to its name. A run that is cut leaves TO as it was or, between the two
 * moves, absent, and the next run finishes. STAGE is a new file of the
 * caller's. OLD, room for a path, gets a free name from spare only when TO
 * has to be moved; without one, or when another program's file comes there
 * meanwhile, TO stays as it was. */
typedef struct {
    void *context;
    int (*same)(void *context, const char *a, const char *b);
    int (*copy)(void *context, const char *from, const char *to);       /* flushed */
    int (*replace)(void *context, const char *from, const char *to);
    int (*move)(void *context, const char *from, const char *to);       /* to is not there */
    int (*exists)(void *context, const char *path);
    int (*remove)(void *context, const char *path);
    int (*later)(void *context, const char *path);      /* removed at the next start */
    int (*spare)(void *context, const char *to, char *old);     /* 1: OLD is a free name beside TO */
} HcSwap;
enum { HC_SWAP_LOST = -1, HC_SWAP_FAILED, HC_SWAP_DONE, HC_SWAP_ASIDE };

static int HcSwapFile(const HcSwap *f, const char *from, const char *to, const char *stage, char *old)
{
    old[0] = 0;
    if (f->same(f->context, from, to)) return HC_SWAP_DONE;
    if (!f->copy(f->context, from, stage) || !f->same(f->context, from, stage)) goto failed;
    if (f->replace(f->context, stage, to)) return HC_SWAP_DONE;
    if (f->exists(f->context, to) && (!f->spare(f->context, to, old) || !f->move(f->context, to, old))) goto failed;
    if (f->move(f->context, stage, to)) {
        if (old[0]) (void)f->later(f->context, old);
        return HC_SWAP_ASIDE;
    }
    if (!old[0] || !f->exists(f->context, old) || !f->move(f->context, old, to)) return HC_SWAP_LOST;
failed:
    (void)f->remove(f->context, stage);
    return HC_SWAP_FAILED;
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
void WkSha256(const void *data, size_t size, unsigned char digest[32]);
/* WDM adoption (record 0039, section 3.2). Read returns 1 for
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
     */
    int (*identity)(void *, const char *path, char *out, int cap, int remove);
    int (*stopped)(void *, const char *service); /* 1 stopped, 0 active, -1 unknown */
    int (*wks600Classify)(void *, const char *, int *, char *); /* native PE only */
} HcAdoption;

/* The WDM 1.20 copy record contains the size and two content hashes
 * (record 0039). The fingerprint also reads the volume serial and file
 * index. Old extended records are accepted for content comparisons. */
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

/* Whether ACTUAL begins with the first N characters of RECORDED as whole parts. */
static int hcIdentityPrefix(const char *recorded, size_t n, const char *actual)
{
    return !strncmp(recorded, actual, n) && (actual[n] == '-' || !actual[n]);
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

/* WDM loader-stub adoption keeps the saved ImagePath so release can
 * restore it without changing the original INF's choice of path. */
typedef struct {
    const char *valueName[3];        /* ImagePath, saved ImagePath, image name */
    const char *stubL, *stubU, *stubK, *stubA;   /* this scheme's stubs */
    const char *otherStubL, *otherStubU, *otherStubK;   /* legacy stubs to refuse */
    const char *otherSaved, *otherImage;   /* legacy binding marks to refuse */
    const char *supplement;          /* the supplement the stubs import, or NULL */
    int checkStart;                  /* 1: read and check Start (0 boot start refused) */
    int checkImports;                /* 1: the module rule (ops->foreign) */
    const char *copyValue;            /* private stub file name, or NULL */
    const char *copyIdValue;          /* private stub file identity, or NULL */
    const char *copyLead, *copyKinds; /* two lead letters, three kinds in stub order */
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


/* Refuse legacy loader stubs and bindings so adoption cannot wrap a stub
 * left on disk by an earlier kit. */
static int hcAdoptStub(const HcAdopt *d, const char *name)
{
    return hcIsStubCopy(name, hcWdmCopyLead, hcWdmCopyKinds) ||
           hcIsStubCopy(name, hcWdm600CopyLead, hcWdm600CopyKinds) ||
           hcIsStubCopy(name, "WN", "NUK") ||
           hcIsWks600Copy(name, NULL) || hcSame(name, "WKS600L.SYS") || hcSame(name, "WKS600U.SYS") ||
           hcSame(name, "WKW120A.SYS") || hcSame(name, d->stubL) || hcSame(name, d->stubU) ||
           (d->stubK && hcSame(name, d->stubK)) ||
           (d->otherStubK && hcSame(name, d->otherStubK)) ||
           (d->otherStubL && hcSame(name, d->otherStubL)) ||
           (d->otherStubU && hcSame(name, d->otherStubU));
}

static int HcAdoptCore(const HcAdoption *ops, const HcAdopt *d, const char *drivers,
                       int release, const char **why)
{
    static const int valueIndex[] = {0, 1, 2, 6, 7};
    enum { COPY_SLOT = 3, COPY_ID_SLOT = 4 };
    HcValue before[5], after[5]; /* ImagePath, saved path, image, copy and identity */
    HcValue start, other[2];
    int order[5], count = 3, i, n = 0, usb = 0, wdf = 0, rollback = 1, keepId = 0;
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
                /* The recorded content decides for older WDM copies. */
                if (!identity) copyNote = " was already gone";
                else if (identity < 0) copyNote = " could not be read and was left";
                else if (!hcIdentityContentSame(recorded, currentId))
                    copyNote = " is not the recorded copy and was left";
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
                return d->perService ? -1 : 0;
            }
            /* WDM 1.20 records the content part alone, as before. */
            if (!d->perService) hcIdentityContent((char *)id->data);
            if (!(d->perService ? hcSha256Identity((const char *)id->data) :
                                  hcIdentityText((const char *)id->data))) {
                if (!ops->remove(ops->context, copyPath)) {
                    *why = hcWhyCopy(*why, copyName, deleteFailed);
                    if (d->perService) return -1;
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
            if (d->perService) return -1;
        }
    }
    return rollback ? 0 : -1;
}

static const HcAdopt HcWdm120Desc = {
    { "ImagePath", "WkW120OriginalImagePath", "WkW120Image" },
    "WKW120L.SYS", "WKW120U.SYS", NULL, "WKW120A.SYS",
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
    "WkNdis51OriginalImagePath", "WkNdis51Image",
    "WKW120.SYS", 1, 1, "WkW120StubCopy", "WkW120StubCopyId",
    hcWdmCopyLead, hcWdmCopyKinds, 0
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
    NULL, 1, 0, "WkW120StubCopy", "WkW120StubCopyId",
    NULL, NULL, 1
};

/* Release private KMDF copies made by the earlier 6.00 scheme. */
static const HcAdopt HcWdm600LegacyDesc = {
    { "ImagePath", "WkW120OriginalImagePath", "WkW120Image" },
    "WKS600L.SYS", "WKS600U.SYS", NULL, NULL,
    "WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS",
    "WkNdis51OriginalImagePath", "WkNdis51Image",
    NULL, 1, 1, "WkW120StubCopy", "WkW120StubCopyId",
    hcWdm600CopyLead, hcWdm600CopyKinds, 0
};

/* Whether HOSTCTL maxlevel wdm may write a level (0 for auto). WdmMaxLevel
 * under WDMHOST is read by WDMHOST.SYS alone (NT 3.1 to 4.0). From NT 5.0 on
 * the WDM level is the system's own and the adopted drivers' option is
 * HOSTCTL wdm120. Auto still removes an existing ceiling. */
static int HcMaxLevelWdmApplies(unsigned major, int win9x, unsigned long level)
{
    return win9x || major < 5 || !level;
}

/* Whether HOSTCTL install, host register and level NAME may make the
 * WDMHOST service or its Drivers entries, from GetVersion's value.
 * WDMHOST.SYS, their only reader, runs on NT 3.1 to 4.0; from Windows 2000
 * on they have no reader. 9x is left as it was. */
static int HcHostDriversApply(unsigned long version)
{
    return (version & 0x80000000UL) || (version & 0xff) < 5;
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

/* The in-use scan (record 0039, section 3.2): whether any service under System\CurrentControlSet\Services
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
    /* WkW120Image in that Parameters key: 1 present (VALUE filled), 0 no value, -1 unreadable. */
    int (*readImage)(void *context, char *value, int capacity);
    /* Close what openService and openParameters opened. */
    void (*closeKeys)(void *context);
} HcInuse;

/* Returns 1 if TEXT fits in OUT, or 0 and leaves OUT whole. */
static int hcAppend(char *out, int capacity, const char *text)
{
    size_t a = strlen(out), b = strlen(text);
    if (capacity <= 0 || a + b + 1 > (size_t)capacity) return 0;
    memcpy(out + a, text, b + 1);
    return 1;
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

/* Walks the services using SETS (COUNT of them). NAMES holds complete
 * newline-terminated names. WHAT receives an error or stays empty.
 * Exit 0 means none remain, 1 means found, and 2 means unreadable or too long. */
static int HcInUseScan(const HcInuse *ops, const HcStubSet *sets, int count,
                       const char *imageValue, char *names, int namesCapacity,
                       char *what, int whatCapacity)
{
    unsigned index = 0;
    int found = 0, truncated = 0;
    names[0] = what[0] = 0;
    for (;;) {
        char name[256], value[HC_VALUE_CAP];
        int stub = 0, r = ops->next(ops->context, index, name, sizeof(name));
        if (r < 0) {
            hcAppend(what, whatCapacity, "cannot enumerate the services");
            return HC_INUSE_UNREADABLE;
        }
        if (r == 0) {
            if (truncated) {
                names[0] = 0;
                hcAppend(what, whatCapacity, "the list of adopted drivers is too long to show");
                return HC_INUSE_UNREADABLE;
            }
            return found ? HC_INUSE_FOUND : HC_INUSE_NONE;
        }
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
            int set;
            value[sizeof(value) - 1] = 0;
            for (set = 0; set < count && !stub; ++set)
                stub = hcIsStubPathOf(value, sets[set].stubL, sets[set].stubU, sets[set].stubA,
                                      sets[set].lead, sets[set].kinds);
        }
        if (!stub) {
            r = ops->openParameters(ops->context);
            if (r < 0) {
                hcAppend(what, whatCapacity, name);
                hcAppend(what, whatCapacity, ": cannot open Parameters");
                ops->closeKeys(ops->context);
                return HC_INUSE_UNREADABLE;
            }
            if (r == 1) r = ops->readImage(ops->context, value, sizeof(value));
        }
        ops->closeKeys(ops->context);
        if (r < 0) {
            hcAppend(what, whatCapacity, name);
            hcAppend(what, whatCapacity, ": cannot read ");
            hcAppend(what, whatCapacity, imageValue);
            return HC_INUSE_UNREADABLE;
        }
        if (stub || r == 1) {
            if (strchr(name, '\r') || strchr(name, '\n')) {
                hcAppend(what, whatCapacity, "cannot enumerate the services");
                return HC_INUSE_UNREADABLE;
            }
            if (!hcAppend(names, namesCapacity - 1, name) ||
                !hcAppend(names, namesCapacity, "\n")) truncated = 1;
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

static int HcWdm120InUse(const HcInuse *ops, char *names, int namesCapacity,
                         char *what, int whatCapacity)
{
    return HcInUseCore(ops, "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS",
                       hcWdmCopyLead, hcWdmCopyKinds, "WkW120Image", names, namesCapacity, what, whatCapacity);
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

/* The client entry stubs for KMDF 1.9 and 1.11 import these named loader
 * entry points (record 0101, section 3). */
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
 * close closes a handle made by open; held is asked before a removal; sound
 * takes back the WinMM entries that install made by itself, whose record is
 * in the service's key, 0 when they could not be. */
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
    int (*held)(void *context);     /* 1 while the PC starts from USB through the host, 0 not, -1 error */
    int (*sound)(void *context);
} HcHost;

#define HC_HOST_SERVICE "WDMHOST"
#define HC_HOST_NAME HC_HOST_SERVICE ".SYS"
#define HC_HOST_CREATED 0    /* the service was made by this call */
#define HC_HOST_PRESENT 1    /* a service of the name was already there, left as found */
#define HC_HOST_FAILED  2    /* the copy or the manager failed */

/* WDMHOST's service is reserved for NT 3.1 to 4.0, where the host runs. */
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
#define HC_HOST_HELD    2    /* the PC starts from USB through the host; nothing was touched */

/* Unregisters the WDMHOST driver host: the service is asked to stop and
 * then deleted, and the image in DRIVERS is removed. A service or an image
 * that cannot be removed refuses the whole call (HC_HOST_REFUSED); the
 * manager not being opened fails it the same way. Otherwise the image is
 * removed and HC_HOST_REMOVED is returned. While the PC starts from USB
 * through the host nothing is touched and HC_HOST_HELD is returned. */
static int HcHostUnregister(const HcHost *ops, const char *drivers)
{
    char dest[HC_PATH_CAP];
    void *scm = NULL;
    int removed, held;
    if (!hcJoin(dest, drivers, HC_HOST_NAME)) return HC_HOST_REFUSED;
    held = ops->held ? ops->held(ops->context) : -1;
    if (held) return held == 1 ? HC_HOST_HELD : HC_HOST_REFUSED;
    if (!ops->open(ops->context, &scm)) return HC_HOST_REFUSED;
    if (!ops->sound(ops->context)) {            /* its record goes with the service */
        ops->close(ops->context, scm);
        return HC_HOST_REFUSED;
    }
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
#define HC_MIXER_SLOT "wdmmixer.slot"
#define HC_MIXER_PREV "wdmmixer.prev"  /* read as every slot's; no mixer entry is taken over */

typedef struct {
    void *context;
    int (*read)(void *, const char *, char *, unsigned);
    int (*write)(void *, const char *, const char *);
    int (*place)(void *);
} HcMidiProfile;

/* Registers the driver under the first free of a kind's ten [Drivers32]
 * entries, "midi" and "midi1" to "midi9", or removes the entry it owns.
 * taken: the value, as it was when the caller asked about its driver, that
 * the one entry of primaryOnly may be taken from; NULL, only a free one.
 * Other programs' installers take no mutex, so an entry is read again right
 * before it is written, and one that has changed is left as it is. */
static int hcRegisterSlot(const HcMidiProfile *p, const char *kind, const char *ownKey, const char *prevKey,
                          int remove, int primaryOnly, const char *taken)
{
    char slots[10][8];
    char slot[HC_MIDI_VALUE], old[HC_MIDI_VALUE], backup[HC_MIDI_VALUE];
    void *c = p->context;
    int i, n, result;

    for (i = 0; i < 10; ++i) {
        for (n = 0; kind[n]; ++n) slots[i][n] = kind[n];
        if (i) slots[i][n++] = (char)('0' + i);
        slots[i][n] = 0;
    }
    if (!p->read(c, ownKey, slot, sizeof(slot))) return HC_MIDI_FAILED;
    if (slot[0]) {
        for (i = 0; i < 10 && !hcSame(slots[i], slot); ++i) {}
        if (i == 10 && remove) return HC_MIDI_OK;
        if (!p->read(c, prevKey, backup, sizeof(backup))) return HC_MIDI_FAILED;
        old[0] = 0;
        if (i < 10 && !p->read(c, slots[i], old, sizeof(old))) return HC_MIDI_FAILED;
        if (!remove && hcSame(old, HC_MIDI_DLL))
            return p->place(c) ? HC_MIDI_OK : HC_MIDI_FAILED;
        if (remove && hcSame(old, HC_MIDI_DLL) &&
            !p->write(c, slots[i], !i && backup[0] ? backup : NULL)) return HC_MIDI_FAILED;
        if ((backup[0] && !p->write(c, prevKey, NULL)) ||
            !p->write(c, ownKey, NULL)) return HC_MIDI_FAILED;
    }
    if (remove) return HC_MIDI_OK;

    for (i = 0; i < (primaryOnly ? 1 : 10); ++i) {
        if (!p->read(c, slots[i], old, sizeof(old))) return HC_MIDI_FAILED;
        if (old[0] && !(primaryOnly && taken && hcSame(old, taken) && !hcSame(old, HC_MIDI_DLL))) continue;
        if (!p->place(c) || !p->write(c, ownKey, slots[i])) return HC_MIDI_FAILED;
        if (old[0] && !p->write(c, prevKey, old)) {
            p->write(c, ownKey, NULL);
            return HC_MIDI_FAILED;
        }
        result = HC_MIDI_FAILED;
        if (p->read(c, slots[i], backup, sizeof(backup))) {
            if (!hcSame(backup, old)) result = HC_MIDI_FULL;
            else if (p->write(c, slots[i], HC_MIDI_DLL)) return HC_MIDI_OK;
        }
        /* Leave the marker for retry if the backup could not be cleared. */
        if ((old[0] && !p->write(c, prevKey, NULL)) || !p->write(c, ownKey, NULL) || result == HC_MIDI_FAILED)
            return HC_MIDI_FAILED;
    }
    return HC_MIDI_FULL;
}

static int HcMidiRegister(const HcMidiProfile *p, int remove, int primaryOnly, const char *taken)
{
    return hcRegisterSlot(p, "midi", HC_MIDI_SLOT, HC_MIDI_PREV, remove, primaryOnly, taken);
}

/* The same for the mixer entries (record 0181, section 6.5): where WinMM
 * has mixer functions at all, and never over another driver's entry. */
static int HcMixerRegister(const HcMidiProfile *p, int remove, int hasMixer, int primaryOnly)
{
    if (!remove && !hasMixer) return HC_MIDI_OK;
    return hcRegisterSlot(p, "mixer", HC_MIXER_SLOT, HC_MIXER_PREV, remove, primaryOnly, NULL);
}

/* The automatic WinMM registration of a hosted sound driver (record 0181,
 * section 15), through the wave and MIDI commands. made: the parts that it,
 * and no command of a user, registered; only those are ever taken back. */
enum { HC_WINMM_WAVE = 1, HC_WINMM_MIDI = 2, HC_WINMM_MIXER = 4 };
enum { HC_WINMM_OK, HC_WINMM_LEFT, HC_WINMM_FAILED };
#define HC_INSTALL_NO_SOUND 3          /* install's exit code: installed, not connected to WinMM */

/* Whether the automatic step may take NT 3.1's one entry of a kind: an empty
 * one, or the system's own driver with no device now, out or in; a count
 * below 0 is one that could not be read. Any other driver may only have its
 * device off, and is a user's to replace. */
static int HcWinmmTake(const char *value, int outs, int ins)
{
    return !value[0] || (hcSame(value, "mmdrv.dll") && !outs && !ins);
}

typedef struct {
    void *context;
    int (*there)(void *, unsigned part);           /* 1 registered, 0 not */
    int (*room)(void *);                           /* wave has an entry to take over nobody's */
    int (*change)(void *, unsigned part, int remove);      /* HC_MIDI_*; the wave part's takes the mixer along */
    int (*made)(void *, unsigned long *parts);
    int (*keep)(void *, unsigned long parts);
} HcWinmm;

/* What is made is recorded before it is, so that a run that is cut leaves
 * no registration nobody takes back, and again for what came of it. */
static int hcWinmmPart(const HcWinmm *p, unsigned part, unsigned missing, unsigned long *made)
{
    int result;
    unsigned long before = *made;
    if ((*made | missing) != before && !p->keep(p->context, *made |= missing)) return HC_MIDI_FAILED;
    result = p->change(p->context, part, 0);
    if ((missing & HC_WINMM_WAVE) && !p->there(p->context, HC_WINMM_WAVE)) *made &= ~(unsigned long)HC_WINMM_WAVE;
    if ((missing & HC_WINMM_MIXER) && !p->there(p->context, HC_WINMM_MIXER)) *made &= ~(unsigned long)HC_WINMM_MIXER;
    if ((missing & HC_WINMM_MIDI) && !p->there(p->context, HC_WINMM_MIDI)) *made &= ~(unsigned long)HC_WINMM_MIDI;
    if (missing && *made != (before | missing) && !p->keep(p->context, *made)) return HC_MIDI_FAILED;
    return result;
}

static int HcWinmmRegister(const HcWinmm *p)
{
    void *c = p->context;
    unsigned long made;
    int wave, result = HC_WINMM_OK;
    if (!p->made(c, &made)) return HC_WINMM_FAILED;
    wave = p->there(c, HC_WINMM_WAVE);
    if (!wave && !p->room(c)) result = HC_WINMM_LEFT;
    else {
        wave = hcWinmmPart(p, HC_WINMM_WAVE, (wave ? 0 : HC_WINMM_WAVE) | (p->there(c, HC_WINMM_MIXER) ? 0 : HC_WINMM_MIXER), &made);
        /* Full: another program's installer changed the entry meanwhile. */
        if (wave != HC_MIDI_OK) result = wave == HC_MIDI_FULL ? HC_WINMM_LEFT : HC_WINMM_FAILED;
    }
    /* With no entry free for MIDI, programs still have the sound. */
    if (hcWinmmPart(p, HC_WINMM_MIDI, p->there(c, HC_WINMM_MIDI) ? 0 : HC_WINMM_MIDI, &made) == HC_MIDI_FAILED)
        result = HC_WINMM_FAILED;
    return result;
}

/* When the last marked driver has gone. */
static int HcWinmmRelease(const HcWinmm *p)
{
    void *c = p->context;
    unsigned long made, wave;
    int ok = 1;
    if (!p->made(c, &made)) return 0;
    wave = made & (HC_WINMM_WAVE | HC_WINMM_MIXER);
    if (made & HC_WINMM_MIDI) {
        if (p->change(c, HC_WINMM_MIDI, 1) == HC_MIDI_OK) made &= ~(unsigned long)HC_WINMM_MIDI;
        else ok = 0;
        if (ok && !p->keep(c, made)) return 0;
    }
    if (wave) {
        /* The wave part's removal takes the mixer's entry along. */
        if (p->change(c, wave & HC_WINMM_WAVE ? HC_WINMM_WAVE : HC_WINMM_MIXER, 1) != HC_MIDI_OK) return 0;
        if (!p->keep(c, made & ~wave)) return 0;
    }
    return ok;
}

#endif
