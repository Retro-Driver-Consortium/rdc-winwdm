/* Stage 2 of the VMM backend: whether an image uses structured exceptions
 * (design record 0007, section 3). Plain C over the file's bytes, for the
 * VxD and for the host test.
 *
 * A compiler keeps the chain of handlers at FS:[0] and puts a frame on it
 * with a store there, by its absolute address. Windows 95's FS in ring 0 is
 * the flat segment, so the store would go to linear address 0, the interrupt
 * vectors of the current virtual machine (record 0005, section 3.6).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_seh.h"

static unsigned long get32(const unsigned char *p)
{
    return p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}
static unsigned long get16(const unsigned char *p) { return p[0] | ((unsigned long)p[1] << 8); }

/* A store to the absolute address 0 of FS at p, size bytes left: the bytes it
 * takes, or 0. mov fs:[0],reg; mov fs:[0],eax; pop fs:[0]; mov fs:[0],imm32,
 * with a 32-bit address or, with the address size prefix before or behind
 * FS's, a 16-bit one. All but the first bytes are the address's zeros, which
 * is what keeps other bytes from being taken for one. */
static unsigned long storeAt(const unsigned char *p, unsigned long size)
{
    unsigned long n = 0, narrow = 0, modrm;
    if (size < 6) return 0;
    if (p[0] == 0x67 && p[1] == 0x64) narrow = 1, n = 2;
    else if (p[0] == 0x64 && p[1] == 0x67) narrow = 1, n = 2;
    else if (p[0] == 0x64) n = 1;
    else return 0;
    modrm = narrow ? 0x06 : 0x05;      /* an address alone */
    if (p[n] == 0xa3) n += 1;
    else if (p[n] == 0x89 && (p[n + 1] & 0xc7) == modrm) n += 2;
    else if ((p[n] == 0x8f || p[n] == 0xc7) && p[n + 1] == modrm) n += 2;
    else return 0;
    if (n + (narrow ? 2 : 4) > size) return 0;
    if (narrow ? get16(p + n) != 0 : get32(p + n) != 0) return 0;
    return n + (narrow ? 2 : 4);
}

int WkSehScan(const unsigned char *file, unsigned long size, unsigned long *where)
{
    unsigned long pe, sections, optional, header, i, k;
    const unsigned char *s;
    *where = 0;
    if (size < 64 || file[0] != 'M' || file[1] != 'Z') return WK_SEH_BAD_IMAGE;
    pe = get32(file + 0x3c);
    if (pe > size || size - pe < 24 || get32(file + pe) != 0x4550) return WK_SEH_BAD_IMAGE;
    sections = get16(file + pe + 6);
    optional = get16(file + pe + 20);
    header = pe + 24 + optional;
    if (optional < 96 || header > size || sections > (size - header) / 40) return WK_SEH_BAD_IMAGE;
    for (i = 0, s = file + header; i < sections; ++i, s += 40) {
        unsigned long virtualSize = get32(s + 8), raw = get32(s + 16), at = get32(s + 20);
        if (!(get32(s + 36) & 0x20000020UL)) continue;       /* code or executable */
        if (virtualSize && raw > virtualSize) raw = virtualSize;
        if (!raw) continue;
        if (at > size || raw > size - at) return WK_SEH_BAD_IMAGE;
        for (k = 0; k < raw; ++k)
            if (storeAt(file + at + k, raw - k)) {
                *where = get32(s + 12) + k;
                return WK_SEH_STORES;
            }
    }
    /* A table of handlers (SafeSEH) in the load configuration: the linker
     * was given handlers, whatever way the code reaches FS. */
    if (optional >= 96 + 11 * 8 && get32(file + pe + 24 + 92) > 10) {
        unsigned long rva = get32(file + pe + 24 + 96 + 10 * 8);
        for (i = 0, s = file + header; rva && i < sections; ++i, s += 40) {
            unsigned long base = get32(s + 12), raw = get32(s + 16), at = get32(s + 20);
            if (rva < base || rva - base >= raw) continue;
            at += rva - base;
            if (raw - (rva - base) < 72 || at > size || size - at < 72) break;
            if (get32(file + at) >= 72 && get32(file + at + 68)) {
                *where = rva;
                return WK_SEH_TABLE;
            }
            break;
        }
    }
    return WK_SEH_NONE;
}
