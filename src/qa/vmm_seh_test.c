/* Host test of the load check for structured exceptions (src/kernel/vxd_seh.c;
 * design record 0007, section 3): images made here, of one code section and
 * one of data.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_seh.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define SIZE 0x600
static unsigned char image[SIZE];
static void put32(unsigned at, unsigned long v)
{
    image[at] = (unsigned char)v;
    image[at + 1] = (unsigned char)(v >> 8);
    image[at + 2] = (unsigned char)(v >> 16);
    image[at + 3] = (unsigned char)(v >> 24);
}
/* Code at file 200h, RVA 1000h; data at file 400h, RVA 2000h. */
static void make(const char *code, unsigned length)
{
    memset(image, 0, SIZE);
    memset(image + 0x200, 0x90, 0x200);
    image[0] = 'M';
    image[1] = 'Z';
    put32(0x3c, 0x40);
    put32(0x40, 0x4550);
    image[0x46] = 2;
    image[0x54] = 0xe0;
    put32(0x40 + 24 + 92, 16);
    put32(0x138 + 8, 0x200);  put32(0x138 + 12, 0x1000); put32(0x138 + 16, 0x200); put32(0x138 + 20, 0x200); put32(0x138 + 36, 0x60000020);
    put32(0x160 + 8, 0x200);  put32(0x160 + 12, 0x2000); put32(0x160 + 16, 0x200); put32(0x160 + 20, 0x400); put32(0x160 + 36, 0xc0000040);
    memcpy(image + 0x210, code, length);
}
static int scan(unsigned long *where) { return WkSehScan(image, SIZE, where); }
static int of(const char *code, unsigned length)
{
    unsigned long where;
    int r;
    make(code, length);
    r = scan(&where);
    /* At its first byte, or behind what comes before FS's prefixes. */
    if (r == WK_SEH_STORES) CHECK(where >= 0x1010 && where < 0x1010 + length);
    return r;
}
#define OF(s) of(s, sizeof(s) - 1)

int main(void)
{
    unsigned long where;
    unsigned char *copy;
    unsigned n;
    make("", 0);
    CHECK(scan(&where) == WK_SEH_NONE);
    /* What compilers and assemblers put a frame on the chain, and take it
     * off, with. */
    CHECK(OF("\x64\x89\x25\0\0\0\0") == WK_SEH_STORES);              /* mov fs:[0],esp */
    CHECK(OF("\x64\x89\x0d\0\0\0\0") == WK_SEH_STORES);              /* mov fs:[0],ecx */
    CHECK(OF("\x64\xa3\0\0\0\0") == WK_SEH_STORES);                  /* mov fs:[0],eax */
    CHECK(OF("\x64\x8f\x05\0\0\0\0") == WK_SEH_STORES);              /* pop fs:[0] */
    CHECK(OF("\x64\xc7\x05\0\0\0\0\xff\xff\xff\xff") == WK_SEH_STORES);
    CHECK(OF("\x67\x64\x89\x26\0\0") == WK_SEH_STORES);              /* 16-bit addresses */
    CHECK(OF("\x64\x67\x8f\x06\0\0") == WK_SEH_STORES);
    /* The same address by a SIB byte with neither base nor index (the long
     * form some assemblers write), whatever its scale. */
    CHECK(OF("\x64\x89\x24\x25\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x64\x89\x04\x65\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x64\x8f\x04\x25\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x64\xc7\x04\x25\0\0\0\0\xff\xff\xff\xff") == WK_SEH_STORES);
    CHECK(OF("\x64\x87\x04\x25\0\0\0\0") == WK_SEH_STORES);
    /* xchg, bytes and words, prefixes in other orders and the 16-bit forms. */
    CHECK(OF("\x64\x87\x25\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x64\xa2\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x64\xc6\x05\0\0\0\0\x01") == WK_SEH_STORES);
    CHECK(OF("\x66\x64\xa3\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x64\x66\x89\x05\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\xf0\x64\x87\x05\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x3e\x64\xa3\0\0\0\0") == WK_SEH_STORES);
    CHECK(OF("\x67\x64\xa3\0\0\x90\x90") == WK_SEH_STORES);
    CHECK(OF("\x64\x67\xa3\0\0\x90\x90") == WK_SEH_STORES);
    CHECK(OF("\x67\x64\x8f\x06\0\0\x90\x90") == WK_SEH_STORES);
    CHECK(OF("\x67\x64\xc7\x06\0\0\xff\xff\xff\xff") == WK_SEH_STORES);
    /* No store: a SIB byte with a base or an index (one under a 16-bit
     * address is taken from its second byte on), another segment last, pushes, other digits of the opcodes. */
    CHECK(OF("\x64\x89\x24\x24\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\x89\x04\x05\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x67\x64\x89\x04\x25\0\0\0\0") == WK_SEH_STORES);   /* as from its second byte */
    CHECK(OF("\x64\x65\xa3\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\xff\x34\x25\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\x8f\x0d\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\x8b\x24\x25\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\x89\x24\x25\0\0\0\x01") == WK_SEH_NONE);
    /* Data among code is not told from it: refused, as stated. */
    CHECK(OF("text\x64\xa3\0\0\0\0") == WK_SEH_STORES);
    /* What is no store there: reads, another address, another segment, a
     * register's address, and text that begins with the prefix's letter. */
    CHECK(OF("\x64\xa1\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\xff\x35\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\xa3\x24\x01\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\x89\x25\0\0\0\x01") == WK_SEH_NONE);
    CHECK(OF("\x65\x89\x25\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("\x64\x89\x65\0\0\0\0") == WK_SEH_NONE);
    CHECK(OF("device\0\0\0\0\0\0") == WK_SEH_NONE);
    /* In data it is data. */
    make("", 0);
    memcpy(image + 0x420, "\x64\x89\x25\0\0\0\0", 7);
    CHECK(scan(&where) == WK_SEH_NONE);
    /* At the section's end, whole and cut. */
    make("", 0);
    memcpy(image + 0x3f9, "\x64\x89\x25\0\0\0\0", 7);
    CHECK(scan(&where) == WK_SEH_STORES && where == 0x11f9);
    make("", 0);
    memcpy(image + 0x3fa, "\x64\x89\x25\0\0\0", 6);
    CHECK(scan(&where) == WK_SEH_NONE);
    /* A SafeSEH table, and a load configuration without one. */
    make("", 0);
    put32(0x58 + 96 + 80, 0x2010);
    put32(0x410, 72);
    CHECK(scan(&where) == WK_SEH_NONE);
    put32(0x410 + 68, 2);
    CHECK(scan(&where) == WK_SEH_TABLE && where == 0x2010);
    put32(0x410, 64);
    CHECK(scan(&where) == WK_SEH_NONE);
    /* Images cut or bent anywhere: no read outside (the copy is exact). */
    make("\x64\x89\x25\0\0\0\0", 7);
    put32(0x58 + 96 + 80, 0x2010);
    for (n = 1; n <= SIZE; ++n) {
        copy = malloc(n);
        memcpy(copy, image, n);
        WkSehScan(copy, n, &where);
        free(copy);
    }
    put32(0x138 + 20, 0xfffffff0);
    CHECK(scan(&where) == WK_SEH_BAD_IMAGE);
    put32(0x3c, 0xfffffff0);
    CHECK(scan(&where) == WK_SEH_BAD_IMAGE);
    /* The chain's segment's descriptor (record 0007, step 2): each field
     * taken back out of the two doublewords as the processor reads them. */
    {
        static const unsigned long bases[] = { 0x12345678UL, 0xc13fa000UL, 0x00000000UL, 0xffffffffUL, 0x80ff00a5UL };
        unsigned i;
        for (i = 0; i < sizeof(bases) / sizeof(bases[0]); ++i) {
            unsigned long hi = WkSehDescriptorHigh(bases[i]), lo = WkSehDescriptorLow(bases[i]);
            unsigned long base = ((lo >> 16) & 0xffffUL) | ((hi & 0xffUL) << 16) | (hi & 0xff000000UL);
            unsigned long limit = (lo & 0xffffUL) | (hi & 0x000f0000UL);
            CHECK(base == bases[i]);
            CHECK(limit == 0xfffUL);
            CHECK(((hi >> 8) & 0xffUL) == 0x92UL);
            CHECK(((hi >> 20) & 0xfUL) == 0x4UL);              /* D/B set, G, L and AVL clear */
            CHECK(hi <= 0xffffffffUL && lo <= 0xffffffffUL);
        }
    }
    CHECK(WkSehFaultStackWords(0xc104336cUL, 0) == WK_SEH_FAULT_STACK_WORDS);
    CHECK(WkSehFaultStackWords(0xc1043ffcUL, 0xc1044080UL) == 1);
    CHECK(WkSehFaultStackWords(0xc1043ffeUL, 0) == 0);
    CHECK(WkSehFaultStackWords(0xc104336cUL, 0xc1043378UL) == 3);
    CHECK(WkSehFaultStackWords(0xc104336cUL, 0xc104336cUL) == 0);
    CHECK(WkSehFaultStackWords(0xc104336cUL, 0xc1043368UL) == 0);
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the load check for structured exceptions: stores at FS:[0] of both address sizes, what is none, "
           "handler tables, cut images, the chain's segment's descriptor, fault stack bounds.\n", checks);
    return 0;
}
