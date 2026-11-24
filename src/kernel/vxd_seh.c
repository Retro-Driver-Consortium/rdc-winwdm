/* Stage 2 of the VMM backend: whether an image uses structured exceptions
 * (design record 0007, section 3). Plain C over the file's bytes, for the
 * VxD and for the host test.
 *
 * A compiler keeps the chain of handlers at FS:[0] and puts a frame on it
 * with a store there, by its absolute address. The bytes of the sections are
 * looked at from each one on, with no disassembly, so that data among code,
 * or an instruction's tail, that has such bytes refuses its image too. Windows 95's FS in ring 0 is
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

/* An instruction at p, size bytes left, that stores to the absolute address 0
 * of FS: the bytes it takes to the end of the address, or 0.
 *
 * Prefixes in any order, the last of the segments being FS; then mov or xchg
 * of a register, mov of an immediate, or pop; then the address, as a moffs
 * (A2, A3), as ModRM's displacement alone, as that of a SIB byte with neither
 * base nor index, and each of 16 bits with the address size prefix (no SIB
 * there). The address's zeros keep most other bytes from being taken for
 * one. Arithmetic on it, and an address in a register, are not looked for. */
static unsigned long storeAt(const unsigned char *p, unsigned long size)
{
    unsigned long n = 0, narrow = 0, fs = 0, width;
    unsigned char op;
    for (; n < size && n < 6; ++n) {
        unsigned char c = p[n];
        if (c == 0x67) narrow = 1;
        else if (c == 0x64) fs = 1;
        else if (c == 0x26 || c == 0x2e || c == 0x36 || c == 0x3e || c == 0x65) fs = 0;
        else if (c != 0x66 && c != 0xf0 && c != 0xf2 && c != 0xf3) break;
    }
    if (!fs || size - n < 2) return 0;
    width = narrow ? 2 : 4;
    op = p[n++];
    if (op != 0xa2 && op != 0xa3) {
        unsigned char modrm = p[n++];
        if (op == 0x8f || op == 0xc6 || op == 0xc7) {
            if (modrm & 0x38) return 0;                  /* /0 */
        } else if (op < 0x86 || op > 0x89) return 0;     /* xchg, mov */
        modrm &= 0xc7;
        if (modrm == 0x04 && !narrow) {
            if (n >= size || (p[n] & 0x3f) != 0x25) return 0;
            ++n;
        } else if (modrm != (narrow ? 0x06 : 0x05)) return 0;
    }
    if (n + width > size) return 0;
    return (narrow ? get16(p + n) : get32(p + n)) ? 0 : n + width;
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
