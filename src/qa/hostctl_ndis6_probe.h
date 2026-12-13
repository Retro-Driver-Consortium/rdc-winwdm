/* PE companion writer for installer/wkn51probe.py --ndis6 (record 0119).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "hostctl_ndis6_names.h"

/* The cng.sys names WKN6R serves from its own binder table (kernel/wkcngtab.c,
 * record 0116): left out of the companion, as wkn51probe.py's cng_names()
 * leaves them out. qa/hostctl_ndis6_probe_test.py holds this list to that
 * table. No 98-family module exports cng.sys, so a companion importing these
 * served names could not load at the first native start. A cng.sys name the
 * table lacks stays in the companion, so the system loader fails the companion
 * itself first (status fffffff4); the loader's by-name refusal applies only
 * once the companion loads. */
static const char *const hcN6Cng[] = {
    "BCryptCloseAlgorithmProvider",
    "BCryptCreateHash",
    "BCryptDecrypt",
    "BCryptDestroyHash",
    "BCryptDestroyKey",
    "BCryptEncrypt",
    "BCryptFinishHash",
    "BCryptGenerateSymmetricKey",
    "BCryptGetProperty",
    "BCryptHashData",
    "BCryptOpenAlgorithmProvider",
    "BCryptSetProperty",
    NULL
};

#define HC_N6_IMAGE_CAP (16UL * 1024 * 1024)
#define HC_N6_FILE_ALIGN 0x200UL
#define HC_N6_RVA 0x1000UL

typedef struct {
    char key[256];
    unsigned moduleLength;
    unsigned long address;
} HcN6Import;

typedef struct {
    const unsigned char *data, *sections;
    unsigned count;
    unsigned long headers;
} HcN6Pe;

/* The Python reader maps only raw file bytes, including SizeOfHeaders. */
static const unsigned char *hcN6Raw(const HcN6Pe *pe, unsigned long rva,
                                    unsigned long size, unsigned long *left)
{
    unsigned i;
    if (rva < pe->headers && size <= pe->headers - rva) {
        *left = pe->headers - rva;
        return pe->data + rva;
    }
    for (i = 0; i < pe->count; ++i) {
        const unsigned char *s = pe->sections + i * 40UL;
        unsigned long start = hcU32(s + 12), span = hcU32(s + 16);
        if (rva < start || rva - start >= span || size > span - (rva - start)) continue;
        *left = span - (rva - start);
        return pe->data + hcU32(s + 20) + (rva - start);
    }
    return NULL;
}

static const char *hcN6String(const HcN6Pe *pe, unsigned long rva)
{
    unsigned long left;
    const unsigned char *s = hcN6Raw(pe, rva, 1, &left), *p = s;
    if (!p) return NULL;
    while (left && *p && *p < 128) { ++p; --left; }
    return left && !*p ? (const char *)s : NULL;
}

static int hcN6Listed(const char *name, const char *const *table)
{
    for (; *table; ++table)
        if (!strcmp(name, *table)) return 1;
    return 0;
}

static int hcN6ImportOrder(const HcN6Import *a, const HcN6Import *b)
{
    unsigned n = a->moduleLength < b->moduleLength ? a->moduleLength : b->moduleLength;
    int cmp = memcmp(a->key, b->key, n);
    if (cmp) return cmp;
    if (a->moduleLength != b->moduleLength) return a->moduleLength < b->moduleLength ? -1 : 1;
    return strcmp(a->key + n + 1, b->key + n + 1);
}

/* Import descriptors sort by (module, name). The export name table sorts
 * by the joined string, which can differ when one module prefixes another. */
static void hcN6Sort(HcN6Import *rows, unsigned count, int exports)
{
    unsigned gap, i, at;
    for (gap = count / 2; gap; gap /= 2)
        for (i = gap; i < count; ++i) {
            HcN6Import row = rows[i];
            for (at = i; at >= gap; at -= gap) {
                HcN6Import *previous = &rows[at - gap];
                if ((exports ? strcmp(previous->key, row.key) : hcN6ImportOrder(previous, &row)) <= 0)
                    break;
                rows[at] = *previous;
            }
            rows[at] = row;
        }
}

static unsigned hcN6Unique(HcN6Import *rows, unsigned count)
{
    unsigned from, to = 0;
    hcN6Sort(rows, count, 0);
    for (from = 0; from < count; ++from)
        if (!to || strcmp(rows[to - 1].key, rows[from].key)) rows[to++] = rows[from];
    return to;
}

/* SLACK: rows a later filter may still drop (the NDIS 5 translation
 * names), so the bound is checked exactly once they are gone. NULL, or why
 * the row cannot be taken. */
static const char *hcN6Append(HcN6Import **rows, unsigned *count, unsigned *capacity,
                              const char *module, const char *name, unsigned slack)
{
    unsigned length = (unsigned)strlen(module);
    HcN6Import *row;
    if (length > 248 || strlen(name) > 254 - length || strchr(module, '!'))
        return "invalid PE import tables";
    if (*count == 65536 + slack) {
        *count = hcN6Unique(*rows, *count);
        if (*count > 65533 + slack) return "too many native imports";
    }
    if (*count == *capacity) {
        unsigned n = *capacity ? *capacity * 2 : 32;
        row = (HcN6Import *)malloc((n + 2) * sizeof(*row));
        if (!row) return "cannot allocate the companion tables";
        if (*count) memcpy(row, *rows, *count * sizeof(*row));
        free(*rows);
        *rows = row;
        *capacity = n;
    }
    row = &(*rows)[(*count)++];
    memset(row, 0, sizeof(*row));
    row->moduleLength = length;
    memcpy(row->key, module, length);
    row->key[length] = '!';
    strcpy(row->key + length + 1, name);
    return NULL;
}

/* The NDIS 5 companion's filter (record 0148, section 3.2), as
 * wkn51probe.py's required_imports applies it: the names WKN51R.SYS serves
 * itself leave at once; the NT-form signature is read from the image's own
 * imports, before any filter, and its translation names leave at the end. */
typedef struct {
    const char *const *local, *const *meLocal, *const *seLocal, *const *kernel;
    int me, allocate, ioFree, nativeFree;
    unsigned slack;
} HcN5Walk;

static const char *hcN6Imports(const unsigned char *file, unsigned long size,
                              HcN6Import **rows, unsigned *count, HcN5Walk *ndis5)
{
    static const char bad[] = "invalid PE import tables";
    const char *why;
    HcN6Pe pe;
    unsigned long offset, optSize, dirCount, table, left, i, at, dir, length, step;
    const unsigned char *opt, *desc, *entry;
    unsigned capacity = 0, slack = ndis5 ? ndis5->slack : 0;
    int registered = 0, dprLock = 0;
    if (size < 64 || file[0] != 'M' || file[1] != 'Z') return bad;
    offset = hcU32(file + 60);
    if (offset > size - 24 || memcmp(file + offset, "PE\0\0", 4)) return bad;
    switch (hcU16(file + offset + 4)) {
    case 0x14c: step = 4; table = 96; break;
    case 0x8664: step = 8; table = 112; break;
    default: return bad;
    }
    pe.data = file;
    pe.count = hcU16(file + offset + 6);
    optSize = hcU16(file + offset + 20);
    offset += 24;
    opt = file + offset;
    if (optSize < table || optSize > size - offset ||
        hcU16(opt) != (step == 4 ? 0x10b : 0x20b)) return bad;
    dirCount = hcU32(opt + table - 4);
    if (dirCount > (optSize - table) / 8) return bad;
    pe.headers = hcU32(opt + 60);
    if (pe.headers > size) pe.headers = size;
    offset += optSize;
    if (pe.count > (size - offset) / 40) return bad;
    pe.sections = file + offset;
    for (i = 0; i < pe.count; ++i) {
        const unsigned char *s = pe.sections + i * 40;
        unsigned long raw = hcU32(s + 20), span = hcU32(s + 16);
        if (span && (raw > size || span > size - raw)) return bad;
    }
    if (dirCount > 13 && (dir = hcU32(opt + table + 13 * 8)) != 0) {
        static const unsigned char zero[32] = {0};
        if (hcU32(opt + table + 13 * 8 + 4) < 32 ||
            !(desc = hcN6Raw(&pe, dir, 32, &left))) return bad;
        if (memcmp(desc, zero, 32)) return "routed miniports cannot use delay imports";
    }
    dir = dirCount > 1 ? hcU32(opt + table + 8) : 0;
    length = dir ? hcU32(opt + table + 12) : 0;
    while (dir) {
        static const unsigned char zero[20] = {0};
        char module[249];
        const char *name, *source;
        int ndis, kernel, hal, cng;
        if (length < 20 || !(desc = hcN6Raw(&pe, dir, 20, &left))) return bad;
        if (!memcmp(desc, zero, 20)) break;
        source = hcN6String(&pe, hcU32(desc + 12));
        if (!source || strlen(source) >= sizeof(module)) return bad;
        for (i = 0; source[i]; ++i) module[i] = hcLower(source[i]);
        module[i] = 0;
        ndis = !strcmp(module, "ndis.sys");
        kernel = !strcmp(module, "ntoskrnl.exe");
        hal = !strcmp(module, "hal.dll");
        cng = !strcmp(module, "cng.sys");
        at = hcU32(desc);
        if (!at) at = hcU32(desc + 16);
        for (;;) {
            unsigned long value, upper;
            char ordinal[8];
            entry = hcN6Raw(&pe, at, step, &left);
            if (!entry) return bad;
            value = hcU32(entry);
            upper = step == 4 ? value : hcU32(entry + 4);
            if (!upper && !value) break;
            if (upper & 0x80000000UL) {
                if (step == 8 && (upper != 0x80000000UL || value > 65535)) return bad;
                sprintf(ordinal, "#%u", (unsigned)(value & 0xffff));
                name = ordinal;
            } else {
                if ((step == 8 && upper) || value > 0x7fffffffUL ||
                    !hcN6Raw(&pe, value, 2, &left) || !(name = hcN6String(&pe, value + 2)))
                    return bad;
            }
            if (ndis5) {
                if (ndis && *name == '#') return "routed miniports must import NDIS functions by name";
                if (ndis && !strcmp(name, "NdisAllocateBuffer")) ndis5->allocate = 1;
                if (ndis && !strcmp(name, "NdisFreeBuffer")) ndis5->nativeFree = 1;
                if (kernel && !strcmp(name, "IoFreeMdl")) ndis5->ioFree = 1;
                if (!(ndis && (hcN6Listed(name, ndis5->local) ||
                               (!ndis5->me && hcN6Listed(name, ndis5->meLocal)) ||
                               (ndis5->me && ndis5->seLocal && hcN6Listed(name, ndis5->seLocal)))) &&
                    !(kernel && hcN6Listed(name, ndis5->kernel)) &&
                    (why = hcN6Append(rows, count, &capacity, module, name, slack))) return why;
            } else if (ndis) {
                if (*name == '#') return "routed miniports must import NDIS functions by name";
                if (!strcmp(name, "NdisMRegisterMiniportDriver")) registered = 1;
                if (!strcmp(name, "NdisDprAcquireReadWriteLock") || !strcmp(name, "NdisDprReleaseReadWriteLock"))
                    dprLock = 1;
                if (!hcN6Listed(name, hcN6Layer)) {
                    if (!hcN6Listed(name, hcN6Forward))
                        return "ndis.sys import outside the NDIS 6 layer";
                    if ((why = hcN6Append(rows, count, &capacity, module, name, 0))) return why;
                }
            } else if ((!kernel || !hcN6Listed(name, hcN6Local)) &&
                       (!hal || !hcN6Listed(name, hcN6LocalHal)) &&
                       (!cng || !hcN6Listed(name, hcN6Cng)) &&
                       (why = hcN6Append(rows, count, &capacity, module, name, 0))) return why;
            if (at > 0xffffffffUL - step) return bad;
            at += step;
        }
        if (dir > 0xffffffffUL - 20) return bad;
        dir += 20;
        length -= 20;
    }
    if (ndis5) return NULL;
    if (!registered) return "not an NDIS 6 miniport: no NdisMRegisterMiniportDriver import";
    if (dprLock &&
        ((why = hcN6Append(rows, count, &capacity, "ndis.sys", "NdisAcquireReadWriteLock", 0)) ||
         (why = hcN6Append(rows, count, &capacity, "ndis.sys", "NdisReleaseReadWriteLock", 0))))
        return why;
    /* The export extent uses two slots even when every import is local. */
    if (!*rows) {
        *rows = (HcN6Import *)malloc(2 * sizeof(**rows));
        if (!*rows) return "cannot allocate the companion tables";
    }
    *count = hcN6Unique(*rows, *count);
    return *count <= 65533 ? NULL : "too many native imports";
}

static void hcN6Put(unsigned char *p, unsigned long value, unsigned bytes)
{
    while (bytes--) {
        *p++ = (unsigned char)value;
        value >>= 8;
    }
}

static unsigned long hcN6Align(unsigned long value, unsigned long alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

static unsigned long hcN6Reserve(unsigned long *end, unsigned long size)
{
    unsigned long start = hcN6Align(*end, 4);
    *end = start + size;
    return start;
}

/* Same data-only x86 detector header as installer/mkdetect.py, with the
 * directory and section extents of this companion. PE/COFF offsets. */
static void hcN6Header(unsigned char *file, unsigned long raw, unsigned long size,
                       unsigned long exports, unsigned long descriptors)
{
    unsigned char *opt = file + 0x58, *section = opt + 0xe0;
    memcpy(file, "MZ", 2);
    hcN6Put(file + 0x3c, 0x40, 4);
    memcpy(file + 0x40, "PE\0\0", 4);
    hcN6Put(file + 0x44, 0x0001014cUL, 4);
    hcN6Put(file + 0x54, 0x210200e0UL, 4);
    hcN6Put(opt, 0x10b, 2);
    hcN6Put(opt + 8, raw, 4);
    hcN6Put(opt + 28, 0x10000, 4);
    hcN6Put(opt + 32, HC_N6_RVA, 4);
    hcN6Put(opt + 36, HC_N6_FILE_ALIGN, 4);
    hcN6Put(opt + 40, 0x000a0003UL, 4);
    hcN6Put(opt + 48, 0x000a0003UL, 4);
    hcN6Put(opt + 56, HC_N6_RVA + hcN6Align(size, HC_N6_RVA), 4);
    hcN6Put(opt + 60, HC_N6_FILE_ALIGN, 4);
    hcN6Put(opt + 68, 1, 2);
    hcN6Put(opt + 72, 0x100000, 4);
    hcN6Put(opt + 76, 0x1000, 4);
    hcN6Put(opt + 80, 0x100000, 4);
    hcN6Put(opt + 84, 0x1000, 4);
    hcN6Put(opt + 92, 16, 4);
    hcN6Put(opt + 96, HC_N6_RVA + exports, 4);
    hcN6Put(opt + 100, size - exports, 4);
    hcN6Put(opt + 104, HC_N6_RVA, 4);
    hcN6Put(opt + 108, descriptors, 4);
    memcpy(section, ".idata", 6);
    hcN6Put(section + 8, size, 4);
    hcN6Put(section + 12, HC_N6_RVA, 4);
    hcN6Put(section + 16, raw, 4);
    hcN6Put(section + 20, HC_N6_FILE_ALIGN, 4);
    hcN6Put(section + 36, 0xc0000040UL, 4);
}

static unsigned char *hcN6Write(HcN6Import *rows, unsigned count, const char *leaf,
                               const unsigned char *driver, unsigned long length,
                               unsigned long *size)
{
    unsigned i, n = count + 2;
    unsigned long start, exports, functions, names, ordinals, raw, end = (count + 1UL) * 20;
    /* Each key appears in both the import and export data. The remainder
     * covers descriptors, thunks, export slots, padding and fixed fields. */
    unsigned long capacity = hcN6Align(length + n * 570UL + strlen(leaf) + 512, HC_N6_FILE_ALIGN);
    unsigned char *file = (unsigned char *)malloc(HC_N6_FILE_ALIGN + capacity), *code;
    if (!file) return NULL;
    memset(file, 0, HC_N6_FILE_ALIGN + capacity);
    code = file + HC_N6_FILE_ALIGN;
    for (i = 0; i < count; ++i) {
        unsigned moduleLength = rows[i].moduleLength;
        const char *name = rows[i].key + moduleLength + 1;
        unsigned long module = end, thunk, lookup, iat;
        unsigned char *descriptor = code + i * 20UL;
        memcpy(code + end, rows[i].key, moduleLength);
        end += moduleLength + 1;
        if (*name == '#') {
            const char *digit = name + 1;
            thunk = 0;
            while (*digit >= '0' && *digit <= '9' && thunk <= 65535)
                thunk = 10 * thunk + (unsigned)(*digit++ - '0');
            if (*digit || digit == name + 1 || thunk > 65535) { free(file); return NULL; }
            thunk |= 0x80000000UL;
        } else {
            end = hcN6Align(end, 2);
            thunk = HC_N6_RVA + end;
            strcpy((char *)code + end + 2, name);
            end += 3 + strlen(name);
        }
        lookup = hcN6Reserve(&end, 8);
        iat = hcN6Reserve(&end, 8);
        hcN6Put(code + lookup, thunk, 4);
        hcN6Put(code + iat, thunk, 4);
        hcN6Put(descriptor, HC_N6_RVA + lookup, 4);
        hcN6Put(descriptor + 12, HC_N6_RVA + module, 4);
        hcN6Put(descriptor + 16, HC_N6_RVA + iat, 4);
        rows[i].address = HC_N6_RVA + iat;
    }
    start = hcN6Reserve(&end, length + 1);
    memcpy(code + start, driver, length);
    memset(rows + count, 0, 2 * sizeof(*rows));
    strcpy(rows[count].key, "WkN51ImageStart");
    rows[count].address = HC_N6_RVA + start;
    strcpy(rows[count + 1].key, "WkN51ImageEnd");
    rows[count + 1].address = HC_N6_RVA + start + length;
    hcN6Sort(rows, n, 1);
    exports = hcN6Reserve(&end, 40);
    functions = hcN6Reserve(&end, n * 4UL);
    names = hcN6Reserve(&end, n * 4UL);
    ordinals = hcN6Reserve(&end, n * 2UL);
    for (i = 0; i < n; ++i) {
        hcN6Put(code + functions + i * 4UL, rows[i].address, 4);
        hcN6Put(code + names + i * 4UL, HC_N6_RVA + end, 4);
        hcN6Put(code + ordinals + i * 2UL, i, 2);
        strcpy((char *)code + end, rows[i].key);
        end += strlen(rows[i].key) + 1;
    }
    hcN6Put(code + exports + 12, HC_N6_RVA + end, 4);
    hcN6Put(code + exports + 16, 1, 4);
    hcN6Put(code + exports + 20, n, 4);
    hcN6Put(code + exports + 24, n, 4);
    hcN6Put(code + exports + 28, HC_N6_RVA + functions, 4);
    hcN6Put(code + exports + 32, HC_N6_RVA + names, 4);
    hcN6Put(code + exports + 36, HC_N6_RVA + ordinals, 4);
    strcpy((char *)code + end, leaf);
    end += strlen(leaf) + 1;
    raw = hcN6Align(end, HC_N6_FILE_ALIGN);
    hcN6Header(file, raw, end, exports, (count + 1UL) * 20);
    *size = HC_N6_FILE_ALIGN + raw;
    return file;
}

static unsigned char *HcNdis6Companion(const unsigned char *driver, unsigned long length,
                                     const char *leaf, unsigned long *size, const char **why)
{
    HcN6Import *rows = NULL;
    unsigned count = 0;
    unsigned char *result = NULL;
    *why = "carried driver image exceeds 16 MiB";
    if (length > HC_N6_IMAGE_CAP) return NULL;
    *why = hcN6Imports(driver, length, &rows, &count, NULL);
    if (!*why) {
        result = hcN6Write(rows, count, leaf, driver, length, size);
        if (!result) *why = "cannot build the companion";
    }
    free(rows);
    return result;
}
