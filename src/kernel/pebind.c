/* The image binder (pebind.h, design records 0044 and 0088).
 *
 * Layouts follow Microsoft's PE Format specification, "Optional Header
 * (Image Only)", "The .idata Section", "The .reloc Section"
 * and "The .pdata Section":
 * https://learn.microsoft.com/en-us/windows/win32/debug/pe-format
 * Every offset read is checked against the buffer it is read from.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include "pebind.h"

static unsigned long rd32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static unsigned rd16(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static void wr32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

#ifdef WK_PE64
#define PE_MACHINE 0x8664
#define PE_MAGIC 0x20B
#define PE_BASE_OFFSET 24
#define PE_DIR_OFFSET 112
#define PE_ADDR_SIZE 8
#define PE_ORDINAL_FLAG 0x8000000000000000ULL
#define PE_NAME_RVA_MAX 0x7FFFFFFFUL
#define PE_RELOCATION 10      /* DIR64 */

static WKPB_ADDR rdAddr(const unsigned char *p)
{
    return (WKPB_ADDR)rd32(p) | (WKPB_ADDR)rd32(p + 4) << 32;
}

static void wrAddr(unsigned char *p, WKPB_ADDR v)
{
    wr32(p, (unsigned long)(v & 0xFFFFFFFFUL));
    wr32(p + 4, (unsigned long)(v >> 32));
}
#else
#define PE_MACHINE 0x14C
#define PE_MAGIC 0x10B
#define PE_BASE_OFFSET 28
#define PE_DIR_OFFSET 96
#define PE_ADDR_SIZE 4
#define PE_ORDINAL_FLAG 0x80000000UL
#define PE_NAME_RVA_MAX (0xFFFFFFFFUL - 2)
#define PE_RELOCATION 3       /* HIGHLOW */
#define rdAddr rd32
#define wrAddr wr32
#endif

/* Whether [offset, offset + length) lies inside size, with no wrap. */
static int inside(unsigned long offset, unsigned long length, unsigned long size)
{
    return offset <= size && length <= size - offset;
}

typedef struct {
    unsigned long Pe, Opt, OptSize, Sections, SectionCount, ImageSize, HeaderSize, Entry, Dirs, Characteristics;
    WKPB_ADDR Base;
    unsigned Machine;
} HEADERS;

static int headers(const unsigned char *file, unsigned long size, HEADERS *h)
{
    if (!inside(0, 0x40, size) || file[0] != 'M' || file[1] != 'Z') return 0;
    h->Pe = rd32(file + 0x3C);
    if (!inside(h->Pe, 24, size) || rd32(file + h->Pe) != 0x00004550UL) return 0;
    h->Machine = rd16(file + h->Pe + 4);
    if (h->Machine != PE_MACHINE) return 0;
    h->SectionCount = rd16(file + h->Pe + 6);
    h->Characteristics = rd16(file + h->Pe + 22);
    h->OptSize = rd16(file + h->Pe + 20);
    h->Opt = h->Pe + 24;
    if (h->OptSize < PE_DIR_OFFSET || !inside(h->Opt, h->OptSize, size) ||
        rd16(file + h->Opt) != PE_MAGIC) return 0;
    h->Entry = rd32(file + h->Opt + 16);
    h->Base = rdAddr(file + h->Opt + PE_BASE_OFFSET);
    h->ImageSize = rd32(file + h->Opt + 56);
#ifdef WK_PE64
    if (h->ImageSize > 0x80000000UL) return 0;
#endif
    h->HeaderSize = rd32(file + h->Opt + 60);
    h->Dirs = rd32(file + h->Opt + PE_DIR_OFFSET - 4);
    if (h->Dirs > (h->OptSize - PE_DIR_OFFSET) / 8) h->Dirs = (h->OptSize - PE_DIR_OFFSET) / 8;
    h->Sections = h->Opt + h->OptSize;
    if (!inside(h->Sections, h->SectionCount * 40UL, size)) return 0;
    if (!h->ImageSize || h->HeaderSize > h->ImageSize || !inside(0, h->HeaderSize, size)) return 0;
    if (h->Sections > h->HeaderSize || h->SectionCount * 40UL > h->HeaderSize - h->Sections) return 0;
    return 1;
}

unsigned long WkPbImageSize(const unsigned char *file, unsigned long fileSize)
{
    HEADERS h;
    return headers(file, fileSize, &h) ? h.ImageSize : 0;
}

unsigned long WkPbImageSizeForMachine(const unsigned char *file, unsigned long fileSize,
                                      unsigned long machine)
{
    HEADERS h;
    return headers(file, fileSize, &h) && h.Machine == machine ? h.ImageSize : 0;
}

static void directory(const unsigned char *image, const HEADERS *h, unsigned index, unsigned long *rva, unsigned long *size)
{
    *rva = *size = 0;
    if (index < h->Dirs) {
        *rva = rd32(image + h->Opt + PE_DIR_OFFSET + 8 * index);
        *size = rd32(image + h->Opt + PE_DIR_OFFSET + 8 * index + 4);
    }
}

#ifndef WK_PE64
static int powerOfTwo(unsigned long n)
{
    return n && !(n & (n - 1));
}

static unsigned long sectionExtent(const unsigned char *s)
{
    unsigned long virtualSize = rd32(s + 8), rawSize = rd32(s + 16);
    return virtualSize > rawSize ? virtualSize : rawSize;
}

static int overlaps(unsigned long a, unsigned long n, unsigned long b, unsigned long m)
{
    return n && m && (a < b ? b - a < n : a - b < m);
}

/* Cold metadata must come from file-backed section bytes. A mapped
 * zero-fill tail or header bytes cannot supply a table or a name. */
static unsigned long copiedRange(const unsigned char *base, const HEADERS *h, unsigned long rva)
{
    unsigned long i;
    if (rva >= h->ImageSize) return 0;
    for (i = 0; i < h->SectionCount; ++i) {
        const unsigned char *s = base + h->Sections + 40 * i;
        unsigned long va = rd32(s + 12), raw = rd32(s + 16), vs = rd32(s + 8);
        unsigned long copied = vs && vs < raw ? vs : raw;
        if (rva >= va && rva - va < copied) {
            unsigned long available = copied - (rva - va);
            return available <= h->ImageSize - rva ? available : 0;
        }
    }
    return 0;
}

static int executableRva(const unsigned char *base, const HEADERS *h, unsigned long rva)
{
    unsigned long i;
    for (i = 0; i < h->SectionCount; ++i) {
        const unsigned char *s = base + h->Sections + 40 * i;
        unsigned long va = rd32(s + 12), raw = rd32(s + 16), vs = rd32(s + 8);
        unsigned long copied = vs && vs < raw ? vs : raw;
        if (rva >= va && rva - va < copied)
            return (rd32(s + 36) & 0x20000000UL) != 0;   /* IMAGE_SCN_MEM_EXECUTE */
    }
    return 0;
}

int WkPbExecutableRva(const unsigned char *base, unsigned long size, unsigned long rva)
{
    HEADERS h;
    return rva < size && headers(base, size, &h) && h.ImageSize == size &&
           executableRva(base, &h, rva);
}

int WkPbColdHeaders(const unsigned char *file, unsigned long length,
                    unsigned long imageSize, unsigned long entryRva)
{
    HEADERS h;
    unsigned long i, j, sectionAlign, fileAlign;
    if (!headers(file, length, &h) || h.ImageSize != imageSize || !entryRva ||
        h.Entry != entryRva || !h.SectionCount || h.SectionCount > 96 ||
        rd32(file + h.Opt + PE_DIR_OFFSET - 4) != h.Dirs || h.Dirs > 16)
        return 0;
    sectionAlign = rd32(file + h.Opt + 32);
    fileAlign = rd32(file + h.Opt + 36);
    if (!powerOfTwo(sectionAlign) || sectionAlign > 0x10000UL ||
        !powerOfTwo(fileAlign) || fileAlign > sectionAlign ||
        (sectionAlign < 0x1000UL ? fileAlign != sectionAlign : fileAlign < 512) ||
        (h.Base & 0xffffUL) || (h.ImageSize & (sectionAlign - 1)) ||
        (h.HeaderSize & (fileAlign - 1))) return 0;
    for (i = 0; i < h.SectionCount; ++i) {
        const unsigned char *s = file + h.Sections + 40 * i;
        unsigned long va = rd32(s + 12), raw = rd32(s + 16), ptr = rd32(s + 20);
        unsigned long span = sectionExtent(s);
        if (!span || va < h.HeaderSize || (va & (sectionAlign - 1)) ||
            !inside(va, span, imageSize) ||
            (raw && (ptr < h.HeaderSize || ((ptr | raw) & (fileAlign - 1)) ||
                     !inside(ptr, raw, length)))) return 0;
        for (j = 0; j < i; ++j) {
            const unsigned char *prev = file + h.Sections + 40 * j;
            if (overlaps(va, span, rd32(prev + 12), sectionExtent(prev)) ||
                overlaps(ptr, raw, rd32(prev + 20), rd32(prev + 16))) return 0;
        }
    }
    for (i = 0; i < h.Dirs; ++i) {
        unsigned long rva, bytes;
        directory(file, &h, (unsigned)i, &rva, &bytes);
        if (!rva && !bytes) continue;
        if (!rva || !bytes || !inside(rva, bytes, i == 4 ? length : imageSize)) return 0;
        if (i == 4) continue;  /* The certificate directory uses a file offset. */
        if (bytes > copiedRange(file, &h, rva)) return 0;
    }
    return executableRva(file, &h, entryRva);
}
#endif

static int sameModule(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
    }
    return *a == *b;
}

static int sameName(const char *a, const char *b)
{
    for (; *a && *a == *b; ++a, ++b) {
    }
    return *a == *b;
}

/* A NUL-terminated string at rva inside the image, or 0. */
static const char *imageString(const unsigned char *image, unsigned long size, unsigned long rva)
{
    unsigned long i;
    if (rva >= size) return 0;
    for (i = rva; i < size; ++i)
        if (!image[i]) return (const char *)image + rva;
    return 0;
}

static void copyCut(char *to, unsigned room, const char *from)
{
    unsigned i = 0;
    if (from)
        for (; from[i] && i + 1 < room; ++i) to[i] = from[i];
    to[i] = 0;
}

static void *resolve(const WKPB_RESOLVER *resolvers, unsigned count, const char *module, const char *name, unsigned ordinal)
{
    unsigned r;
    unsigned long i;
    for (r = 0; r < count; ++r) {
        const WKPB_RESOLVER *v = &resolvers[r];
        if (v->Callback) {
            void *a = v->Callback(v->Context, module, name, ordinal);
            if (a) return a;
            continue;
        }
        if (!v->Module || !sameModule(v->Module, module) || !name) continue;
        for (i = 0; i < v->Count; ++i)
            if (v->Table[i].Name && sameName(v->Table[i].Name, name)) return v->Table[i].Address;
    }
    return 0;
}

static int relocate(unsigned char *image, const HEADERS *h, WKPB_ADDR delta)
{
    unsigned long rva, size, at, end;
    directory(image, h, 5, &rva, &size);
    /* IMAGE_FILE_RELOCS_STRIPPED or no directory permits only the preferred base. */
    if ((h->Characteristics & 0x0001) || !rva || !size)
        return delta ? WKPB_BAD_RELOCATION : WKPB_OK;
    if (!inside(rva, size, h->ImageSize)) return WKPB_BAD_DIRECTORY;
    at = rva;
    end = rva + size;
    while (at < end) {
        unsigned long page, block, i;
        if (end - at < 8) return WKPB_BAD_RELOCATION;
        page = rd32(image + at);
        block = rd32(image + at + 4);
        if (block < 8 || block > end - at || (block & 1)) return WKPB_BAD_RELOCATION;
        for (i = 8; i < block; i += 2) {
            unsigned entry = rd16(image + at + i);
            unsigned type = entry >> 12;
            unsigned long site, offset = entry & 0xFFF;
            if (type == 0) continue;
            if (page > 0xFFFFFFFFUL - offset) return WKPB_BAD_RELOCATION;
            site = page + offset;
            if (type != PE_RELOCATION || !inside(site, PE_ADDR_SIZE, h->ImageSize)) return WKPB_BAD_RELOCATION;
            wrAddr(image + site, rdAddr(image + site) + delta);
        }
        at += block;
    }
    return WKPB_OK;
}

static int bindImports(unsigned char *image, const HEADERS *h, const WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result)
{
    unsigned long rva, size, d, end;
    directory(image, h, 1, &rva, &size);
    if (!size && !rva) return WKPB_OK;
    if (!inside(rva, size, h->ImageSize)) return WKPB_BAD_DIRECTORY;
    end = rva + size;
    for (d = rva; inside(d, 20, end); d += 20) {
        unsigned long lookup, name, first, t;
        const char *module;
        lookup = rd32(image + d);
        name = rd32(image + d + 12);
        first = rd32(image + d + 16);
        if (!lookup && !name && !first && !rd32(image + d + 4) && !rd32(image + d + 8)) return WKPB_OK;
        module = imageString(image, h->ImageSize, name);
        if (!module || !first) return WKPB_BAD_IMPORT;
        if (!lookup) lookup = first;     /* an image bound without a lookup table reads its address table */
        for (t = 0;; t += PE_ADDR_SIZE) {
            WKPB_ADDR entry;
            const char *fn = 0;
            unsigned ordinal = 0;
            void *address;
            if (lookup > 0xFFFFFFFFUL - t || first > 0xFFFFFFFFUL - t ||
                !inside(lookup + t, PE_ADDR_SIZE, h->ImageSize) ||
                !inside(first + t, PE_ADDR_SIZE, h->ImageSize)) return WKPB_BAD_IMPORT;
            entry = rdAddr(image + lookup + t);
            if (!entry) break;
            if (entry & PE_ORDINAL_FLAG) {
#ifdef WK_PE64
                if (entry & 0x7FFFFFFFFFFF0000ULL) return WKPB_BAD_IMPORT;   /* reserved bits of an ordinal thunk */
#endif
                ordinal = (unsigned)(entry & 0xFFFF);
            } else {
                if (entry > PE_NAME_RVA_MAX) return WKPB_BAD_IMPORT;
                fn = imageString(image, h->ImageSize, (unsigned long)entry + 2);
                if (!fn) return WKPB_BAD_IMPORT;
            }
            address = resolve(resolvers, count, module, fn, ordinal);
            if (!address) {
                copyCut(result->Module, sizeof(result->Module), module);
                copyCut(result->Name, sizeof(result->Name), fn);
                result->Ordinal = ordinal;
                return WKPB_UNRESOLVED;
            }
            wrAddr(image + first + t, (WKPB_ADDR)(size_t)address);
        }
    }
    return WKPB_BAD_IMPORT;  /* no all-zero descriptor within the directory */
}

#ifdef WK_PE64
/* The x64 exception directory (PE Format, "The .pdata Section"; x64
 * exception handling, "struct UNWIND_INFO"). The kernels of XP x64, Server
 * 2003 x64 and Vista x64 find a frame's RUNTIME_FUNCTION only in a loaded
 * module and export no call to register a table for an image in pool, so a
 * handler in the image would never be found and its frame would be unwound
 * as a leaf (design record 0088, section 4.1). An entry whose UNWIND_INFO,
 * or one it chains to, has UNW_FLAG_EHANDLER or UNW_FLAG_UHANDLER refuses
 * the image; entries without handlers are accepted. A caller that places
 * the image inside a module the system loaded itself (WKPB_SYSTEM_UNWIND,
 * design record 0121) has its handlers found by the system, and checks the
 * table itself where the system reads it, after the copy. */
#define UNW_HANDLERS 0x03       /* UNW_FLAG_EHANDLER | UNW_FLAG_UHANDLER */
#define UNW_CHAININFO 0x04
#define UNW_CHAIN_MAX 32

static int checkFunction(const unsigned char *image, unsigned long size, unsigned long at)
{
    unsigned depth;
    for (depth = 0; depth <= UNW_CHAIN_MAX; ++depth) {
        unsigned long begin = rd32(image + at), end = rd32(image + at + 4), info = rd32(image + at + 8);
        unsigned flags, codes;
        if (begin >= end || end > size || (info & 3) || !inside(info, 4, size)) return WKPB_BAD_DIRECTORY;
        if ((image[info] & 7) != 1) return WKPB_BAD_DIRECTORY;   /* UNWIND_INFO version 1, the only one these kernels read */
        flags = image[info] >> 3;
        codes = ((unsigned)image[info + 2] + 1) & ~1U;
        if (!inside(info + 4, codes * 2UL, size)) return WKPB_BAD_DIRECTORY;
        if (flags & UNW_HANDLERS) return WKPB_HANDLERS;
        if (!(flags & UNW_CHAININFO)) return WKPB_OK;
        at = info + 4 + codes * 2UL;
        if (!inside(at, 12, size)) return WKPB_BAD_DIRECTORY;
    }
    return WKPB_BAD_DIRECTORY;  /* a chain longer than any compiler writes, or a loop */
}

static int checkExceptions(const unsigned char *image, const HEADERS *h)
{
    unsigned long rva, size, at;
    int status;
    directory(image, h, 3, &rva, &size);
    if (!size && !rva) return WKPB_OK;
    if (!inside(rva, size, h->ImageSize) || size % 12) return WKPB_BAD_DIRECTORY;
    for (at = rva; at < rva + size; at += 12) {
        status = checkFunction(image, h->ImageSize, at);
        if (status != WKPB_OK) return status;
    }
    return WKPB_OK;
}
#endif

static int bindImage(const unsigned char *file, unsigned long fileSize,
                     unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
                     const WKPB_RESOLVER *resolvers, unsigned count, unsigned flags, WKPB_RESULT *result,
                     void (*prepare)(void *, const unsigned char *, unsigned long), void *context)
{
    HEADERS h;
    unsigned long i, s;
    int status;
    result->Status = WKPB_OK;
    result->Module[0] = result->Name[0] = 0;
    result->Ordinal = 0;
    result->EntryRva = result->ImageSize = 0;
    if (!headers(file, fileSize, &h)) return result->Status = WKPB_BAD_HEADERS;
    result->ImageSize = h.ImageSize;
    if (imageSize < h.ImageSize) return result->Status = WKPB_SMALL;
    for (i = 0; i < h.ImageSize; ++i) image[i] = 0;
    for (i = 0; i < h.HeaderSize; ++i) image[i] = file[i];
    for (s = 0; s < h.SectionCount; ++s) {
        const unsigned char *sec = file + h.Sections + 40 * s;
        unsigned long va = rd32(sec + 12), raw = rd32(sec + 16), ptr = rd32(sec + 20);
        unsigned long vsize = rd32(sec + 8), copy = raw < vsize || !vsize ? raw : vsize;
        if (!vsize) vsize = raw;
        if (!inside(va, vsize, h.ImageSize)) return result->Status = WKPB_BAD_SECTION;
        if (copy && !inside(ptr, copy, fileSize)) return result->Status = WKPB_BAD_SECTION;
        for (i = 0; i < copy; ++i) image[va + i] = file[ptr + i];
    }
#ifdef WK_PE64
    status = (flags & WKPB_SYSTEM_UNWIND) ? WKPB_OK : checkExceptions(image, &h);
    if (status == WKPB_OK) status = relocate(image, &h, imageBase - h.Base);
#else
    (void)flags;
    status = relocate(image, &h, imageBase - h.Base);
#endif
    if (status == WKPB_OK) {
        if (prepare) prepare(context, image, h.ImageSize);
        status = bindImports(image, &h, resolvers, count, result);
    }
    if (status == WKPB_OK) result->EntryRva = h.Entry;
    return result->Status = status;
}

int WkPbBind(const unsigned char *file, unsigned long fileSize,
             unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
             const WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result)
{
    return bindImage(file, fileSize, image, imageSize, imageBase, resolvers, count, 0, result, NULL, NULL);
}

int WkPbBindEx(const unsigned char *file, unsigned long fileSize,
               unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
               const WKPB_RESOLVER *resolvers, unsigned count, unsigned flags, WKPB_RESULT *result)
{
    return bindImage(file, fileSize, image, imageSize, imageBase, resolvers, count, flags, result, NULL, NULL);
}

int WkPbBindPrepared(const unsigned char *file, unsigned long fileSize,
                     unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
                     const WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result,
                     void (*prepare)(void *, const unsigned char *, unsigned long), void *context)
{
    return bindImage(file, fileSize, image, imageSize, imageBase, resolvers, count, 0, result, prepare, context);
}

int WkPbBindPreparedEx(const unsigned char *file, unsigned long fileSize,
                       unsigned char *image, unsigned long imageSize, WKPB_ADDR imageBase,
                       const WKPB_RESOLVER *resolvers, unsigned count, unsigned flags, WKPB_RESULT *result,
                       void (*prepare)(void *, const unsigned char *, unsigned long), void *context)
{
    return bindImage(file, fileSize, image, imageSize, imageBase, resolvers, count, flags, result, prepare, context);
}

/* File-backed bytes at an RVA and the contiguous range available there. */
static const unsigned char *fileRange(const unsigned char *file, const HEADERS *h,
                                      unsigned long rva, unsigned long *available)
{
    unsigned long i;
    if (rva < h->HeaderSize) {
        *available = h->HeaderSize - rva;
        return file + rva;
    }
    for (i = 0; i < h->SectionCount; ++i) {
        const unsigned char *sec = file + h->Sections + 40 * i;
        unsigned long va = rd32(sec + 12), raw = rd32(sec + 16), ptr = rd32(sec + 20);
        unsigned long span = rd32(sec + 8);
        unsigned long copy = span && span < raw ? span : raw;
        if (rva < va) break;
        if (rva - va < copy) {
            *available = copy - (rva - va);
            return file + ptr + (rva - va);
        }
    }
    *available = 0;
    return 0;
}

static int fileImports(const unsigned char *file, unsigned long size, const char *module,
                       const char **names, unsigned cap, unsigned *count,
                       WKPB_IMPORT_VISITOR visit, void *context)
{
    HEADERS h;
    unsigned long rva, bytes, d, end, i, previous;
    *count = 0;
    if (!headers(file, size, &h)) return WKPB_BAD_HEADERS;
    if (visit) {
        directory(file, &h, 13, &rva, &bytes);
        if (rva || bytes) return WKPB_BAD_IMPORT;
    }
    directory(file, &h, 1, &rva, &bytes);
    if (!rva && !bytes) return WKPB_OK;
    if (!rva || !inside(rva, bytes, h.ImageSize)) return WKPB_BAD_DIRECTORY;
    /* PE sections are ordered by RVA. Reject overlap so preflight sees
     * the same bytes as bind, which copies sections in table order. */
    previous = h.HeaderSize;
    for (i = 0; i < h.SectionCount; ++i) {
        const unsigned char *sec = file + h.Sections + 40 * i;
        unsigned long va = rd32(sec + 12), raw = rd32(sec + 16);
        unsigned long span = rd32(sec + 8);
        unsigned long copy = span && span < raw ? span : raw;
        if (!span) span = raw;
        if (va < previous || !inside(va, span, h.ImageSize) ||
            (copy && !inside(rd32(sec + 20), copy, size))) return WKPB_BAD_SECTION;
        previous = va + span;
    }

    end = rva + bytes;
    for (d = rva; inside(d, 20, end); d += 20) {
        unsigned long lookup, first, name, available;
        const unsigned char *descriptor = fileRange(file, &h, d, &available);
        const unsigned char *p;
        const char *importModule;
        if (available < 20) return WKPB_BAD_IMPORT;
        lookup = rd32(descriptor);
        name = rd32(descriptor + 12);
        first = rd32(descriptor + 16);
        if (!lookup && !name && !first && !rd32(descriptor + 4) && !rd32(descriptor + 8))
            return names && *count > cap ? WKPB_SMALL : WKPB_OK;
        if (!name || !first) return WKPB_BAD_IMPORT;
        p = fileRange(file, &h, name, &available);
        importModule = imageString(p, available, 0);
        if (!importModule) return WKPB_BAD_IMPORT;
        if (module && !sameModule(importModule, module)) continue;
        if (!lookup) lookup = first;
        while (inside(first, PE_ADDR_SIZE, h.ImageSize)) {
            WKPB_ADDR entry;
            const char *importName = 0;
            p = fileRange(file, &h, lookup, &available);
            if (available < PE_ADDR_SIZE) return WKPB_BAD_IMPORT;
            entry = rdAddr(p);
            if (!entry) break;
            if (entry & PE_ORDINAL_FLAG) {
                if (entry & ~(PE_ORDINAL_FLAG | 0xFFFFUL)) return WKPB_BAD_IMPORT;
            } else {
                if (entry > 0x7FFFFFFFUL) return WKPB_BAD_IMPORT;
                p = fileRange(file, &h, (unsigned long)entry, &available);
                importName = imageString(p, available, 2);
                if (!importName) return WKPB_BAD_IMPORT;
            }
            if (visit && !visit(context, importModule, importName))
                return WKPB_BAD_IMPORT;
            if (*count == (unsigned)-1) return WKPB_BAD_IMPORT;
            if (names && *count < cap) names[*count] = importName;
            ++*count;
            first += PE_ADDR_SIZE;
            lookup += PE_ADDR_SIZE;
        }
        if (!inside(first, PE_ADDR_SIZE, h.ImageSize)) return WKPB_BAD_IMPORT;
    }
    return WKPB_BAD_IMPORT;
}

#ifndef WK_PE64
static const char *coldExportName(const unsigned char *base, const HEADERS *h, unsigned long rva)
{
    unsigned long bytes = rva ? copiedRange(base, h, rva) : 0;
    return bytes ? imageString(base + rva, bytes, 0) : 0;
}

int WkPbColdExports(const unsigned char *base, unsigned long size)
{
    HEADERS h;
    unsigned long rva, bytes, count, names, addresses, nameTable, ordinals, i;
    const unsigned char *table;
    const char *module;
    if (!headers(base, size, &h) || h.ImageSize != size) return 0;
    directory(base, &h, 0, &rva, &bytes);
    if (!rva || bytes < 40 || bytes > copiedRange(base, &h, rva)) return 0;
    table = base + rva;
    module = coldExportName(base, &h, rd32(table + 12));
    count = rd32(table + 20);
    names = rd32(table + 24);
    addresses = rd32(table + 28);
    nameTable = rd32(table + 32);
    ordinals = rd32(table + 36);
    if (!module || !*module || !count || !names || count > bytes / 4 || names > bytes / 4 ||
        addresses < rva || nameTable < rva || ordinals < rva ||
        !inside(addresses - rva, count * 4, bytes) ||
        !inside(nameTable - rva, names * 4, bytes) ||
        !inside(ordinals - rva, names * 2, bytes)) return 0;
    for (i = 0; i < names; ++i) {
        unsigned long nameRva = rd32(base + nameTable + i * 4);
        unsigned long ordinal = rd16(base + ordinals + i * 2), target;
        const char *name = coldExportName(base, &h, nameRva);
        if (!name || !*name || ordinal >= count) return 0;
        target = rd32(base + addresses + ordinal * 4);
        if (!executableRva(base, &h, target) ||
            (target >= rva && target - rva < bytes)) return 0;
    }
    return 1;
}
#endif

int WkPbImportNames(const unsigned char *file, unsigned long size, const char *module,
                    const char **names, unsigned cap, unsigned *count)
{
    return fileImports(file, size, module, names, cap, count, 0, 0);
}

int WkPbVisitImports(const unsigned char *file, unsigned long size,
                     WKPB_IMPORT_VISITOR visit, void *context)
{
    unsigned count;
    return fileImports(file, size, 0, 0, 0, &count, visit, context);
}

const unsigned char *WkPbFindExportMapped(const unsigned char *base, unsigned long size, const char *name)
{
    HEADERS h;
    unsigned long rva, bytes, addresses, names, ordinals, addressCount, nameCount, i;
    const unsigned char *exports;
    if (!headers(base, size, &h) || h.ImageSize > size) return 0;
    size = h.ImageSize;
    directory(base, &h, 0, &rva, &bytes);
    if (!rva || bytes < 40 || !inside(rva, bytes, size)) return 0;
    exports = base + rva;
    addressCount = rd32(exports + 20);
    nameCount = rd32(exports + 24);
    addresses = rd32(exports + 28);
    names = rd32(exports + 32);
    ordinals = rd32(exports + 36);
    if (!addresses || !names || !ordinals || addressCount > size / 4 || nameCount > size / 4 ||
        !inside(addresses, addressCount * 4, size) || !inside(names, nameCount * 4, size) ||
        !inside(ordinals, nameCount * 2, size)) return 0;

    for (i = 0; i < nameCount; ++i) {
        unsigned long nameRva = rd32(base + names + i * 4);
        const char *candidate = imageString(base, size, nameRva);
        unsigned ordinal = rd16(base + ordinals + i * 2);
        unsigned long address;
        if (!nameRva || !candidate || ordinal >= addressCount) return 0;
        if (!sameName(candidate, name)) continue;
        address = rd32(base + addresses + ordinal * 4);
        /* A forwarder RVA names another export and cannot be called. */
        if (!address || address >= size || (address >= rva && address - rva < bytes)) return 0;
        return base + address;
    }
    return 0;
}
