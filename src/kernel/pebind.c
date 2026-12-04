/* The image binder (pebind.h; design record 0044, section 3.5).
 *
 * The layout is the PE format's: the DOS header's e_lfanew at 3Ch, the
 * "PE\0\0" signature, the file header (machine 14Ch for x86), the optional
 * header of magic 10Bh with its data directories, the section table after
 * it; base relocations in 4 KB blocks of 16-bit entries, the type in the top
 * four bits (0 ABSOLUTE, 3 HIGHLOW); import descriptors of 20 bytes ending
 * with one of zeros, each naming its module and two thunk arrays, an entry
 * with bit 31 set an ordinal and any other the RVA of a hint and a name.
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

/* Whether [offset, offset + length) lies inside size, with no wrap. */
static int inside(unsigned long offset, unsigned long length, unsigned long size)
{
    return offset <= size && length <= size - offset;
}

typedef struct {
    unsigned long Pe, Opt, OptSize, Sections, SectionCount, ImageSize, HeaderSize, Base, Entry, Dirs, Characteristics;
} HEADERS;

static int headers(const unsigned char *file, unsigned long size, HEADERS *h)
{
    if (!inside(0, 0x40, size) || file[0] != 'M' || file[1] != 'Z') return 0;
    h->Pe = rd32(file + 0x3C);
    if (!inside(h->Pe, 24, size) || rd32(file + h->Pe) != 0x00004550UL) return 0;
    if (rd16(file + h->Pe + 4) != 0x14C) return 0;
    h->SectionCount = rd16(file + h->Pe + 6);
    h->Characteristics = rd16(file + h->Pe + 22);
    h->OptSize = rd16(file + h->Pe + 20);
    h->Opt = h->Pe + 24;
    if (h->OptSize < 96 || !inside(h->Opt, h->OptSize, size) || rd16(file + h->Opt) != 0x10B) return 0;
    h->Entry = rd32(file + h->Opt + 16);
    h->Base = rd32(file + h->Opt + 28);
    h->ImageSize = rd32(file + h->Opt + 56);
    h->HeaderSize = rd32(file + h->Opt + 60);
    h->Dirs = rd32(file + h->Opt + 92);
    if (h->Dirs > (h->OptSize - 96) / 8) h->Dirs = (h->OptSize - 96) / 8;
    h->Sections = h->Opt + h->OptSize;
    if (!inside(h->Sections, h->SectionCount * 40UL, size)) return 0;
    if (!h->ImageSize || h->HeaderSize > h->ImageSize || !inside(0, h->HeaderSize, size)) return 0;
    if (h->Sections + h->SectionCount * 40UL > h->HeaderSize) return 0;
    return 1;
}

unsigned long WkPbImageSize(const unsigned char *file, unsigned long fileSize)
{
    HEADERS h;
    return headers(file, fileSize, &h) ? h.ImageSize : 0;
}

static void directory(const unsigned char *image, const HEADERS *h, unsigned index, unsigned long *rva, unsigned long *size)
{
    *rva = *size = 0;
    if (index < h->Dirs) {
        *rva = rd32(image + h->Opt + 96 + 8 * index);
        *size = rd32(image + h->Opt + 100 + 8 * index);
    }
}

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

static int relocate(unsigned char *image, const HEADERS *h, unsigned long delta)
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
        for (i = 8; i + 2 <= block; i += 2) {
            unsigned entry = rd16(image + at + i);
            unsigned type = entry >> 12;
            unsigned long site, offset = entry & 0xFFF;
            if (type == 0) continue;
            if (page > 0xFFFFFFFFUL - offset) return WKPB_BAD_RELOCATION;
            site = page + offset;
            if (type != 3 || !inside(site, 4, h->ImageSize)) return WKPB_BAD_RELOCATION;
            wr32(image + site, rd32(image + site) + delta);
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
        for (t = 0;; t += 4) {
            unsigned long entry;
            const char *fn = 0;
            unsigned ordinal = 0;
            void *address;
            if (lookup > 0xFFFFFFFFUL - t || first > 0xFFFFFFFFUL - t ||
                !inside(lookup + t, 4, h->ImageSize) || !inside(first + t, 4, h->ImageSize)) return WKPB_BAD_IMPORT;
            entry = rd32(image + lookup + t);
            if (!entry) break;
            if (entry & 0x80000000UL) {
                ordinal = (unsigned)(entry & 0xFFFF);
            } else {
                if (entry > 0xFFFFFFFFUL - 2) return WKPB_BAD_IMPORT;
                fn = imageString(image, h->ImageSize, entry + 2);
                if (!fn) return WKPB_BAD_IMPORT;
            }
            address = resolve(resolvers, count, module, fn, ordinal);
            if (!address) {
                copyCut(result->Module, sizeof(result->Module), module);
                copyCut(result->Name, sizeof(result->Name), fn);
                result->Ordinal = ordinal;
                return WKPB_UNRESOLVED;
            }
            wr32(image + first + t, (unsigned long)(size_t)address);
        }
    }
    return WKPB_BAD_IMPORT;  /* no all-zero descriptor within the directory */
}

int WkPbBind(const unsigned char *file, unsigned long fileSize,
             unsigned char *image, unsigned long imageSize, unsigned long imageBase,
             const WKPB_RESOLVER *resolvers, unsigned count, WKPB_RESULT *result)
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
    status = relocate(image, &h, imageBase - h.Base);
    if (status == WKPB_OK) status = bindImports(image, &h, resolvers, count, result);
    if (status == WKPB_OK) result->EntryRva = h.Entry;
    return result->Status = status;
}
