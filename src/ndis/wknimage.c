/* The copy of a driver image that NT 3.1's translator runs from (wknimage.h).
 * Offsets of the PE32 headers: e_lfanew at 3Ch of the DOS header; after the
 * "PE\0\0" signature the 20-byte file header, then the optional header,
 * whose SizeOfImage is at 38h and whose data directories start at 60h, the
 * base relocation directory the sixth (Microsoft PE and COFF
 * specification, "Optional Header Data Directories").
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include "wknimage.h"

static unsigned long u16(const unsigned char *p) { return (unsigned long)p[0] | ((unsigned long)p[1] << 8); }
static unsigned long u32(const unsigned char *p) { return u16(p) | (u16(p + 2) << 16); }
static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

unsigned long WkImageSize(const unsigned char *base)
{
    unsigned long pe;
    if (base[0] != 'M' || base[1] != 'Z') return 0;
    pe = u32(base + 0x3C);
    /* The headers within the first page, as the images of this build have them. */
    if (pe < 0x40 || pe > WKN_IMAGE_PAGE - 24 - 0x60 - 8 * 6) return 0;
    if (base[pe] != 'P' || base[pe + 1] != 'E' || base[pe + 2] || base[pe + 3]) return 0;
    if (u16(base + pe + 24) != 0x10B) return 0;                     /* PE32 */
    return u32(base + pe + 24 + 0x38);
}

const unsigned char *WkImageBase(const unsigned char *inside)
{
    unsigned long at = (unsigned long)(size_t)inside;
    const unsigned char *page = inside - (at & (WKN_IMAGE_PAGE - 1));
    unsigned long i;
    for (i = 0; i < WKN_IMAGE_SCAN; ++i, page -= WKN_IMAGE_PAGE) {
        unsigned long size = WkImageSize(page);
        if (size && (unsigned long)(inside - page) < size) return page;
    }
    return 0;
}

int WkImageRelocate(unsigned char *image, unsigned long size, unsigned long delta)
{
    unsigned long pe, rva, length, done = 0;
    if (!WkImageSize(image) || WkImageSize(image) > size) return 0;
    pe = u32(image + 0x3C);
    if (u32(image + pe + 24 + 0x5C) < 6) return 0;                  /* NumberOfRvaAndSizes */
    rva = u32(image + pe + 24 + 0x60 + 8 * 5);
    length = u32(image + pe + 24 + 0x60 + 8 * 5 + 4);
    if (!length) return 1;
    if (rva > size || length > size - rva) return 0;
    while (done + 8 <= length) {
        const unsigned char *block = image + rva + done;
        unsigned long page = u32(block), bytes = u32(block + 4), i;
        if (bytes < 8 || bytes > length - done || (bytes & 1)) return 0;
        for (i = 8; i + 2 <= bytes; i += 2) {
            unsigned long entry = u16(block + i), site = page + (entry & 0xFFF);
            switch (entry >> 12) {
            case 0:                                                  /* IMAGE_REL_BASED_ABSOLUTE */
                break;
            case 3:                                                  /* IMAGE_REL_BASED_HIGHLOW */
                if (site > size - 4) return 0;
                put32(image + site, (u32(image + site) + delta) & 0xFFFFFFFFUL);
                break;
            default:
                return 0;
            }
        }
        done += bytes;
    }
    return 1;
}
