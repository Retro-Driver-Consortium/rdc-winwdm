/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKWDFX_LAYOUT_H
#define WKWDFX_LAYOUT_H

/* The 9x WDM supplement reads the pages an own KMDF image keeps once
 * PELDR has mapped it from the verified file. Only WKW120 includes it. */
#include "wkwdfx_image.h"

#define WK_WDF_IMAGE_MAX_SECTIONS 16

typedef struct WK_WDF_IMAGE_RANGE {
    unsigned long Rva;
    unsigned long Size;
} WK_WDF_IMAGE_RANGE;

typedef struct WK_WDF_IMAGE_LAYOUT {
    unsigned Count;
    WK_WDF_IMAGE_RANGE Ranges[WK_WDF_IMAGE_MAX_SECTIONS];
} WK_WDF_IMAGE_LAYOUT;

/* winnt.h (public PE/COFF layout): offsets within IMAGE_DOS_HEADER,
 * IMAGE_NT_HEADERS32, IMAGE_OPTIONAL_HEADER32 and IMAGE_SECTION_HEADER. */
enum {
    WK_PE_DOS_LFANEW = 0x3c,
    WK_PE_NT_MACHINE = 4,
    WK_PE_NT_SECTION_COUNT = 6,
    WK_PE_NT_OPTIONAL_SIZE = 20,
    WK_PE_NT_OPTIONAL = 24,
    WK_PE_OPT_MAGIC = 0,
    WK_PE_OPT_ENTRY = 16,
    WK_PE_OPT_IMAGE_SIZE = 56,
    WK_PE_OPT_DIRECTORY_COUNT = 92,
    WK_PE_OPT_EXPORT_RVA = 96,
    WK_PE_OPT_EXPORT_SIZE = 100,
    WK_PE_SEC_VIRTUAL_SIZE = 8,
    WK_PE_SEC_RVA = 12,
    WK_PE_SEC_RAW_SIZE = 16,
    WK_PE_SEC_RAW_OFFSET = 20,
    WK_PE_SEC_FLAGS = 36,
    WK_PE_SECTION_BYTES = 40
};

#define WK_PE_DISCARDABLE 0x02000000UL

static __inline unsigned WkWdfReadLe16(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static __inline unsigned long WkWdfReadLe32(const unsigned char *p)
{
    return WkWdfReadLe16(p) | ((unsigned long)WkWdfReadLe16(p + 2) << 16);
}

static __inline int WkWdfImageFileLayout(const unsigned char *bytes, unsigned long length,
    unsigned long entry, unsigned long imageSize, WK_WDF_IMAGE_LAYOUT *layout)
{
    const unsigned char *nt, *opt, *section;
    unsigned long offset, directories, exportRva = 0, exportSize = 0;
    unsigned count, optSize, i, required = 0;
    int entryFound = 0, exportFound = 0;

    layout->Count = 0;
    if (!WkWdfImageMetadataValid(entry, imageSize) ||
        length < WK_PE_DOS_LFANEW + 4 || WkWdfReadLe16(bytes) != 0x5a4d)
        return 0;
    offset = WkWdfReadLe32(bytes + WK_PE_DOS_LFANEW);
    if (offset < WK_PE_DOS_LFANEW + 4 || offset > 0x7fffffffUL ||
        offset > length || length - offset < WK_PE_NT_OPTIONAL)
        return 0;
    nt = bytes + offset;
    if (WkWdfReadLe32(nt) != 0x00004550UL || WkWdfReadLe16(nt + WK_PE_NT_MACHINE) != 0x014c)
        return 0;
    count = WkWdfReadLe16(nt + WK_PE_NT_SECTION_COUNT);
    optSize = WkWdfReadLe16(nt + WK_PE_NT_OPTIONAL_SIZE);
    offset += WK_PE_NT_OPTIONAL;
    if (!count || count > WK_WDF_IMAGE_MAX_SECTIONS ||
        optSize < WK_PE_OPT_EXPORT_RVA || optSize > length - offset ||
        count * WK_PE_SECTION_BYTES > length - offset - optSize)
        return 0;
    opt = bytes + offset;
    if (WkWdfReadLe16(opt + WK_PE_OPT_MAGIC) != 0x010b ||
        WkWdfReadLe32(opt + WK_PE_OPT_ENTRY) != entry ||
        WkWdfReadLe32(opt + WK_PE_OPT_IMAGE_SIZE) != imageSize)
        return 0;
    directories = WkWdfReadLe32(opt + WK_PE_OPT_DIRECTORY_COUNT);
    if (directories > (optSize - WK_PE_OPT_EXPORT_RVA) / 8u) return 0;
    if (directories) {
        exportRva = WkWdfReadLe32(opt + WK_PE_OPT_EXPORT_RVA);
        exportSize = WkWdfReadLe32(opt + WK_PE_OPT_EXPORT_SIZE);
        if (exportSize && (exportRva >= imageSize || exportSize > imageSize - exportRva))
            return 0;
    }

    section = opt + optSize;
    for (i = 0; i < count; ++i, section += WK_PE_SECTION_BYTES) {
        unsigned long rva = WkWdfReadLe32(section + WK_PE_SEC_RVA);
        unsigned long size = WkWdfReadLe32(section + WK_PE_SEC_VIRTUAL_SIZE);
        unsigned long rawSize = WkWdfReadLe32(section + WK_PE_SEC_RAW_SIZE);
        unsigned long rawOffset = WkWdfReadLe32(section + WK_PE_SEC_RAW_OFFSET);
        int hasEntry;

        /* PELDR places file-backed sections at their file offsets. */
        if (rawSize && (rawOffset != rva || rawOffset > length ||
                        rawSize > length - rawOffset))
            return 0;
        if (!size) size = rawSize;
        if (!size) size = 1;
        if (rva >= imageSize || size > imageSize - rva || rawSize > imageSize - rva)
            return 0;
        hasEntry = entry >= rva && entry - rva < size;
        if (hasEntry) entryFound = 1;
        if (!hasEntry && (WkWdfReadLe32(section + WK_PE_SEC_FLAGS) & WK_PE_DISCARDABLE))
            continue;
        layout->Ranges[required].Rva = rva;
        layout->Ranges[required].Size = size;
        ++required;
        /* A contained export directory is already covered by this range. */
        if (exportSize && exportRva >= rva && exportRva - rva < size &&
            exportSize <= size - (exportRva - rva))
            exportFound = 1;
    }
    if (!entryFound || (exportSize && !exportFound)) return 0;
    layout->Count = required;
    return 1;
}

#endif
