/* Raw PE32 import classification and the mapped linker's name predicate.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6_IMPORTS_H
#define WINWDM_WKN6_IMPORTS_H

static __inline int Wk6IsRegistrationName(const char *name, unsigned long bytes)
{
    static const char registration[] = "NdisMRegisterMiniportDriver";
    unsigned i;
    if (bytes < sizeof(registration)) return 0;
    for (i = 0; i < sizeof(registration); ++i)
        if (name[i] != registration[i]) return 0;
    return 1;
}

typedef enum {
    WK6_IMPORT_MALFORMED, WK6_IMPORT_WRONG_ARCH, WK6_IMPORT_DELAY,
    WK6_IMPORT_NDIS_ORDINAL, WK6_IMPORT_MIXED, WK6_IMPORT_OTHER,
    WK6_IMPORT_LEGACY, WK6_IMPORT_NDIS6, WK6_IMPORT_VISITOR_REFUSED
} WK6_IMPORT_CLASS;

/* An ordinal has a null name. Module is the basename as spelled in the PE.
 * IAT receives the RVA of the corresponding four-byte slot. */
typedef int (*WK6_RAW_IMPORT_VISITOR)(void *context, const char *module,
    const char *name, unsigned ordinal, unsigned long iat);

typedef struct {
    const unsigned char *data, *sections;
    unsigned long headers;
    unsigned count;
} WK6_RAW_PE;

static __inline unsigned long Wk6RawU16(const unsigned char *p)
{
    return p[0] | ((unsigned long)p[1] << 8);
}

static __inline unsigned long Wk6RawU32(const unsigned char *p)
{
    return Wk6RawU16(p) | (Wk6RawU16(p + 2) << 16);
}

static __inline const unsigned char *Wk6RawSpan(const WK6_RAW_PE *pe,
    unsigned long rva, unsigned long *left)
{
    unsigned i;
    if (rva < pe->headers) {
        *left = pe->headers - rva;
        return pe->data + rva;
    }
    for (i = 0; i < pe->count; ++i) {
        const unsigned char *s = pe->sections + 40UL * i;
        unsigned long start = Wk6RawU32(s + 12), size = Wk6RawU32(s + 16);
        if (rva >= start && rva - start < size) {
            *left = size - (rva - start);
            return pe->data + Wk6RawU32(s + 20) + (rva - start);
        }
    }
    return 0;
}

static __inline const char *Wk6RawString(const WK6_RAW_PE *pe,
    unsigned long rva, unsigned prefix, unsigned long *bytes)
{
    unsigned long left, n;
    const unsigned char *p = Wk6RawSpan(pe, rva, &left);
    if (!p || left <= prefix) return 0;
    p += prefix;
    left -= prefix;
    for (n = 0; n < left && p[n] && p[n] < 128; ++n) ;
    if (!n || n == left || p[n]) return 0;
    *bytes = n + 1;
    return (const char *)p;
}

static __inline int Wk6RawZeros(const unsigned char *p, unsigned long bytes)
{
    while (bytes--)
        if (*p++) return 0;
    return 1;
}

static __inline int Wk6IsNdisModule(const char *base)
{
    static const char ndis[] = "ndis.sys";
    unsigned i;
    for (i = 0; i < sizeof(ndis); ++i) {
        unsigned c = (unsigned char)base[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != (unsigned char)ndis[i]) return 0;
    }
    return 1;
}

/* PE/COFF specification, Optional Header Data Directories, Section Table
 * and The .idata Section. Only file-backed, unambiguous spans are read.
 * The visitor may see imports before a later entry invalidates the image. */
static __inline WK6_IMPORT_CLASS Wk6ClassifyRawImports(
    const unsigned char *data, unsigned long size,
    WK6_RAW_IMPORT_VISITOR visit, void *context)
{
    static const char legacy[] = "NdisMRegisterMiniport";
    WK6_RAW_PE pe;
    const unsigned char *coff, *opt, *desc, *thunk, *iat;
    unsigned long start, opt_size, directories, table, table_size, left;
    unsigned long iat_rva, names, name_bytes, slots, iat_bytes;
    unsigned i, j;
    int modern = 0, old = 0, ndis_ordinal = 0, refused = 0;
    if (!data || size < 64 || data[0] != 'M' || data[1] != 'Z')
        return WK6_IMPORT_MALFORMED;
    start = Wk6RawU32(data + 60);
    if (start < 64 || start > size - 24) return WK6_IMPORT_MALFORMED;
    coff = data + start;
    if (coff[0] != 'P' || coff[1] != 'E' || coff[2] || coff[3])
        return WK6_IMPORT_MALFORMED;
    opt = coff + 24;
    opt_size = Wk6RawU16(coff + 20);
    start += 24;
    if (opt_size < 2 || opt_size > size - start) return WK6_IMPORT_MALFORMED;
    if (Wk6RawU16(coff + 4) != 0x14c || Wk6RawU16(opt) != 0x10b)
        return WK6_IMPORT_WRONG_ARCH;
    if (opt_size < 96) return WK6_IMPORT_MALFORMED;
    directories = Wk6RawU32(opt + 92);
    if (directories > (opt_size - 96) / 8) return WK6_IMPORT_MALFORMED;
    pe.data = data;
    pe.headers = Wk6RawU32(opt + 60);
    pe.count = (unsigned)Wk6RawU16(coff + 6);
    start += opt_size;
    if (pe.headers > size || start > pe.headers || pe.count > 96 ||
        pe.count > (pe.headers - start) / 40) return WK6_IMPORT_MALFORMED;
    pe.sections = data + start;
    for (i = 0; i < pe.count; ++i) {
        const unsigned char *s = pe.sections + 40UL * i;
        unsigned long va = Wk6RawU32(s + 12), raw = Wk6RawU32(s + 20);
        unsigned long bytes = Wk6RawU32(s + 16);
        unsigned long vbytes = Wk6RawU32(s + 8);
        if (vbytes < bytes) vbytes = bytes;
        if (!vbytes) continue;
        if (va < pe.headers || vbytes - 1 > 0xffffffffUL - va ||
            (bytes && (raw < pe.headers || raw > size || bytes > size - raw)))
            return WK6_IMPORT_MALFORMED;
        for (j = 0; j < i; ++j) {
            const unsigned char *other = pe.sections + 40UL * j;
            unsigned long b = Wk6RawU32(other + 16);
            unsigned long v = Wk6RawU32(other + 12);
            unsigned long r = Wk6RawU32(other + 20);
            unsigned long vb = Wk6RawU32(other + 8);
            if (vb < b) vb = b;
            if ((vb && (va >= v ? va - v < vb : v - va < vbytes)) ||
                (bytes && b && (raw >= r ? raw - r < b : r - raw < bytes)))
                return WK6_IMPORT_MALFORMED;
        }
    }
    if (directories > 13) {
        table = Wk6RawU32(opt + 96 + 13 * 8);
        table_size = Wk6RawU32(opt + 100 + 13 * 8);
        if (table || table_size) {
            if (!table || table_size < 32 ||
                !(desc = Wk6RawSpan(&pe, table, &left)) || table_size > left)
                return WK6_IMPORT_MALFORMED;
            if (!Wk6RawZeros(desc, table_size)) return WK6_IMPORT_DELAY;
        }
    }
    if (directories <= 1) return WK6_IMPORT_OTHER;
    table = Wk6RawU32(opt + 104);
    table_size = Wk6RawU32(opt + 108);
    if (!table && !table_size) return WK6_IMPORT_OTHER;
    if (!table || !(desc = Wk6RawSpan(&pe, table, &left)) || table_size > left)
        return WK6_IMPORT_MALFORMED;
    /* Limit total thunk reads even if descriptors alias the same table. */
    slots = size / 4;
    for (; table_size >= 20; table_size -= 20, desc += 20) {
        const char *module, *base, *p;
        int ndis;
        if (Wk6RawZeros(desc, 20)) {
            if (ndis_ordinal) return WK6_IMPORT_NDIS_ORDINAL;
            if (modern && old) return WK6_IMPORT_MIXED;
            if (refused) return WK6_IMPORT_VISITOR_REFUSED;
            return modern ? WK6_IMPORT_NDIS6 : old ? WK6_IMPORT_LEGACY : WK6_IMPORT_OTHER;
        }
        module = Wk6RawString(&pe, Wk6RawU32(desc + 12), 0, &name_bytes);
        if (!module || !Wk6RawU32(desc + 12)) return WK6_IMPORT_MALFORMED;
        base = module;
        for (p = module; *p; ++p)
            if (*p == '/' || *p == '\\') base = p + 1;
        if (!*base) return WK6_IMPORT_MALFORMED;
        ndis = Wk6IsNdisModule(base);
        iat_rva = Wk6RawU32(desc + 16);
        names = Wk6RawU32(desc);
        if (!names) names = iat_rva;
        if (!iat_rva || !(iat = Wk6RawSpan(&pe, iat_rva, &iat_bytes)) ||
            !(thunk = Wk6RawSpan(&pe, names, &left))) return WK6_IMPORT_MALFORMED;
        for (;;) {
            const char *name = 0;
            unsigned ordinal = 0;
            unsigned long value;
            if (!slots || left < 4 || iat_bytes < 4) return WK6_IMPORT_MALFORMED;
            --slots;
            value = Wk6RawU32(thunk);
            if (!value) {
                if (Wk6RawU32(iat)) return WK6_IMPORT_MALFORMED;
                break;
            }
            if (value & 0x80000000UL) {
                if (value & 0x7fff0000UL) return WK6_IMPORT_MALFORMED;
                ordinal = (unsigned)(value & 0xffff);
                if (ndis) ndis_ordinal = 1;
            } else {
                name = Wk6RawString(&pe, value, 2, &name_bytes);
                if (!name) return WK6_IMPORT_MALFORMED;
                if (ndis && Wk6IsRegistrationName(name, name_bytes)) modern = 1;
                if (ndis && name_bytes == sizeof(legacy)) {
                    for (i = 0; i < sizeof(legacy) && name[i] == legacy[i]; ++i) ;
                    if (i == sizeof(legacy)) old = 1;
                }
            }
            if (visit && !refused && !visit(context, base, name, ordinal, iat_rva))
                refused = 1;
            left -= 4;
            iat_bytes -= 4;
            thunk += 4;
            iat += 4;
            iat_rva += 4;
        }
    }
    return WK6_IMPORT_MALFORMED;
}
#endif
