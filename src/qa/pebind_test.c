/* Host test of the image binder (src/kernel/pebind.c, design record 0044,
 * sections 3.5 and 5): images made in memory, mapped, relocated by the
 * distance to their new base and bound by resolvers in order, the first
 * answer taken; a name no resolver answers failing with its module and
 * name; ordinals; a relocation of another type, a site outside the image,
 * a section past the file, a directory outside the image, an import name
 * outside the image and headers that are not x86 PE32 refused.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/pebind.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

#define FILE_SIZE 0x1000u
#define IMAGE_SIZE 0x4000u
#define BASE 0x10000u

static void w16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void w32(unsigned char *p, unsigned long v) { w16(p, (unsigned)(v & 0xFFFF)); w16(p + 2, (unsigned)(v >> 16)); }
static unsigned long r32(const unsigned char *p) { return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24; }

/* An image of three sections: .text (RVA 1000h, file 400h) with a word to
 * relocate at 1010h holding BASE + 1100h; .idata (RVA 2000h, file 600h)
 * importing two names of A.SYS, NameOne and NameTwo, and ordinal 7 of
 * B.DLL; .reloc (RVA 3000h, file 800h) with one HIGHLOW entry and one
 * ABSOLUTE pad. Offsets of .idata: descriptors at 0, lookup tables at 40h,
 * address tables at 60h, names at 80h. */
static void makeImage(unsigned char *f)
{
    unsigned char *opt, *sec, *id, *rel;
    memset(f, 0, FILE_SIZE);
    f[0] = 'M'; f[1] = 'Z';
    w32(f + 0x3C, 0x40);
    w32(f + 0x40, 0x00004550UL);
    w16(f + 0x44, 0x14C);
    w16(f + 0x46, 3);
    w16(f + 0x54, 0xE0);
    opt = f + 0x58;
    w16(opt, 0x10B);
    w32(opt + 16, 0x1000);              /* entry */
    w32(opt + 28, BASE);
    w32(opt + 56, IMAGE_SIZE);
    w32(opt + 60, 0x400);               /* headers */
    w32(opt + 92, 16);
    w32(opt + 96 + 8 * 1, 0x2000); w32(opt + 100 + 8 * 1, 60);
    w32(opt + 96 + 8 * 5, 0x3000); w32(opt + 100 + 8 * 5, 12);
    sec = opt + 0xE0;
    memcpy(sec, ".text", 5); w32(sec + 8, 0x200); w32(sec + 12, 0x1000); w32(sec + 16, 0x200); w32(sec + 20, 0x400);
    sec += 40;
    memcpy(sec, ".idata", 6); w32(sec + 8, 0x200); w32(sec + 12, 0x2000); w32(sec + 16, 0x200); w32(sec + 20, 0x600);
    sec += 40;
    memcpy(sec, ".reloc", 6); w32(sec + 8, 0x10); w32(sec + 12, 0x3000); w32(sec + 16, 0x200); w32(sec + 20, 0x800);
    w32(f + 0x400 + 0x10, BASE + 0x1100);
    id = f + 0x600;
    /* A.SYS */
    w32(id + 0, 0x2040); w32(id + 12, 0x2080); w32(id + 16, 0x2060);
    /* B.DLL */
    w32(id + 20, 0x204C); w32(id + 32, 0x2088); w32(id + 36, 0x206C);
    w32(id + 0x40, 0x2090); w32(id + 0x44, 0x20A0);   /* A's lookup: NameOne, NameTwo */
    w32(id + 0x4C, 0x80000007UL);                     /* B's lookup: ordinal 7 */
    w32(id + 0x60, 0x2090); w32(id + 0x64, 0x20A0);
    w32(id + 0x6C, 0x80000007UL);
    memcpy(id + 0x80, "A.SYS", 6);
    memcpy(id + 0x88, "B.DLL", 6);
    memcpy(id + 0x92, "NameOne", 8);
    memcpy(id + 0xA2, "NameTwo", 8);
    rel = f + 0x800;
    w32(rel, 0x1000); w32(rel + 4, 12);
    w16(rel + 8, 0x3010);                /* HIGHLOW at 1010h */
    w16(rel + 10, 0x0000);               /* ABSOLUTE pad */
}

static int ordinalCalls;
static void *byOrdinal(void *context, const char *module, const char *name, unsigned ordinal)
{
    (void)context;
    ++ordinalCalls;
    if (!name && ordinal == 7 && !strcmp(module, "B.DLL")) return (void *)0x7777;
    return NULL;
}

static const WKPB_ENTRY overrideTable[] = { { "NameTwo", (void *)0x2222 } };
static const WKPB_ENTRY systemTable[] = { { "NameOne", (void *)0x1111 }, { "NameTwo", (void *)0x9999 } };

static int bind(unsigned char *f, unsigned char *img, unsigned long base, WKPB_RESULT *r)
{
    WKPB_RESOLVER v[3];
    memset(v, 0, sizeof(v));
    v[0].Module = "a.sys"; v[0].Table = overrideTable; v[0].Count = 1;
    v[1].Module = "A.SYS"; v[1].Table = systemTable; v[1].Count = 2;
    v[2].Callback = byOrdinal;
    return WkPbBind(f, FILE_SIZE, img, IMAGE_SIZE, base, v, 3, r);
}

static void good(void)
{
    static unsigned char f[FILE_SIZE], img[IMAGE_SIZE];
    WKPB_RESULT r;
    makeImage(f);
    CHECK(WkPbImageSize(f, FILE_SIZE) == IMAGE_SIZE);
    CHECK(WkPbImageSizeForMachine(f, FILE_SIZE, 0x14c) == IMAGE_SIZE);
    CHECK(WkPbImageSizeForMachine(f, FILE_SIZE, 0x8664) == 0);
    CHECK(WkPbImageSizeForMachine(f, 0x30, 0x14c) == 0);
    memset(img, 0xCC, sizeof(img));
    CHECK(bind(f, img, 0x500000UL, &r) == WKPB_OK);
    CHECK(r.EntryRva == 0x1000 && r.ImageSize == IMAGE_SIZE);
    CHECK(r32(img + 0x1010) == 0x500000UL + 0x1100);       /* moved by the distance */
    CHECK(r32(img + 0x2060) == 0x1111);                     /* the system's, no override */
    CHECK(r32(img + 0x2064) == 0x2222);                     /* the override first */
    CHECK(r32(img + 0x206C) == 0x7777);                     /* the ordinal by the callback */
    CHECK(img[0x1200] == 0 && img[0x3FFF] == 0);            /* the rest zeroed */
    CHECK(img[0] == 'M' && img[1] == 'Z');
    CHECK(bind(f, img, BASE, &r) == WKPB_OK && r32(img + 0x1010) == BASE + 0x1100);  /* no move at its own base */
    CHECK(bind(f, img, 0x0F000UL, &r) == WKPB_OK && r32(img + 0x1010) == 0x0F000UL + 0x1100);  /* downwards */
}

static void unresolved(void)
{
    static unsigned char f[FILE_SIZE], img[IMAGE_SIZE];
    WKPB_RESULT r;
    WKPB_RESOLVER v;
    makeImage(f);
    memset(&v, 0, sizeof(v));
    v.Module = "A.SYS"; v.Table = systemTable; v.Count = 1;   /* NameOne only */
    CHECK(WkPbBind(f, FILE_SIZE, img, IMAGE_SIZE, BASE, &v, 1, &r) == WKPB_UNRESOLVED);
    CHECK(!strcmp(r.Module, "A.SYS") && !strcmp(r.Name, "NameTwo"));
    memset(&v, 0, sizeof(v));
    v.Module = "A.SYS"; v.Table = systemTable; v.Count = 2;
    CHECK(WkPbBind(f, FILE_SIZE, img, IMAGE_SIZE, BASE, &v, 1, &r) == WKPB_UNRESOLVED);
    CHECK(!strcmp(r.Module, "B.DLL") && r.Name[0] == 0 && r.Ordinal == 7);
    CHECK(WkPbBind(f, FILE_SIZE, img, IMAGE_SIZE, BASE, NULL, 0, &r) == WKPB_UNRESOLVED);
}

static void refused(void)
{
    static unsigned char f[FILE_SIZE], img[IMAGE_SIZE];
    WKPB_RESULT r;
    makeImage(f); f[0x44] = 0x64; f[0x45] = 0x86;          /* amd64 */
    memset(&r, 0xff, sizeof(r));
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_HEADERS && WkPbImageSize(f, FILE_SIZE) == 0);
    CHECK(WkPbImageSizeForMachine(f, FILE_SIZE, 0x14c) == 0);
    CHECK(r.Status == WKPB_BAD_HEADERS && !r.Module[0] && !r.Name[0]);
    makeImage(f); f[0x58] = 0x0B; f[0x59] = 0x02;          /* PE32+ */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_HEADERS);
    makeImage(f); f[0] = 'X';
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_HEADERS);
    makeImage(f); w32(f + 0x3C, FILE_SIZE - 4);
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_HEADERS);
    makeImage(f); w32(f + 0x58 + 0xE0 + 20, FILE_SIZE - 0x100);   /* .text's bytes past the file */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_SECTION);
    makeImage(f); w32(f + 0x58 + 0xE0 + 12, IMAGE_SIZE - 0x100);  /* .text past the image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_SECTION);
    makeImage(f); w32(f + 0x58 + 96 + 8 * 5, IMAGE_SIZE - 4);     /* relocations outside the image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_DIRECTORY);
    makeImage(f); w32(f + 0x58 + 96 + 8 * 1, IMAGE_SIZE + 0x10);  /* imports outside the image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_DIRECTORY);
    makeImage(f); w16(f + 0x808, 0xA010);                          /* a DIR64 entry */
    CHECK(bind(f, img, 0x500000UL, &r) == WKPB_BAD_RELOCATION);
    makeImage(f); w16(f + 0x808, 0x3FFE); w32(f + 0x800, IMAGE_SIZE - 0x1000);  /* a site past the end */
    CHECK(bind(f, img, 0x500000UL, &r) == WKPB_BAD_RELOCATION);
    makeImage(f); w32(f + 0x804, 13);                              /* an odd block */
    CHECK(bind(f, img, 0x500000UL, &r) == WKPB_BAD_RELOCATION);
    makeImage(f); w32(f + 0x640, IMAGE_SIZE + 0x100);              /* a name past the image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f); w32(f + 0x600 + 12, IMAGE_SIZE);                 /* a module name past the image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f); w16(f + 0x56, 0x0001);  /* IMAGE_FILE_RELOCS_STRIPPED, even with a directory */
    CHECK(bind(f, img, BASE + 0x1000, &r) == WKPB_BAD_RELOCATION);
    CHECK(bind(f, img, BASE, &r) == WKPB_OK && r32(img + 0x1010) == BASE + 0x1100);
    makeImage(f); w32(f + 0x58 + 96 + 8 * 5, 0); w32(f + 0x58 + 100 + 8 * 5, 0);
    CHECK(bind(f, img, BASE + 0x1000, &r) == WKPB_BAD_RELOCATION);
    CHECK(bind(f, img, BASE, &r) == WKPB_OK && r32(img + 0x1010) == BASE + 0x1100);
    makeImage(f); w32(f + 0x58 + 92, 2); /* no relocation directory entry */
    CHECK(bind(f, img, BASE + 0x1000, &r) == WKPB_BAD_RELOCATION);
    CHECK(bind(f, img, BASE, &r) == WKPB_OK);
    makeImage(f); w32(f + 0x58 + 100 + 8 * 1, 59); /* terminator truncated */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f); w32(f + 0x58 + 100 + 8 * 1, 40); /* terminator outside directory */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f); w32(f + 0x58 + 100 + 8 * 1, 0); /* zero-sized, present directory */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f); w32(f + 0x58 + 100 + 8 * 1, IMAGE_SIZE); /* range exceeds image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_DIRECTORY);
    makeImage(f); w32(f + 0x58 + 100 + 8 * 1, 0xFFFFFFFFUL); /* range would wrap */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_DIRECTORY);
    makeImage(f); w32(f + 0x800, 0xFFFFFFF0UL); w16(f + 0x808, 0x3020); /* wraps to RVA 10h */
    CHECK(bind(f, img, BASE + 0x1000, &r) == WKPB_BAD_RELOCATION);
    makeImage(f); w32(f + 0x600, 0xFFFFFFFCUL); /* lookup outside image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f); w32(f + 0x610, 0xFFFFFFFCUL); /* address table outside image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f); w32(f + 0x640, 0x7FFFFFFFUL); /* hint/name offset outside image */
    CHECK(bind(f, img, BASE, &r) == WKPB_BAD_IMPORT);
    makeImage(f);
    CHECK(WkPbBind(f, FILE_SIZE, img, IMAGE_SIZE - 1, BASE, NULL, 0, &r) == WKPB_SMALL);
    CHECK(WkPbImageSize(f, 0x30) == 0);
}

/* The NDIS 6.20 loader's import list (design record 0089). */
static void importNames(void)
{
    unsigned char f[FILE_SIZE];
    const char *names[2];
    unsigned count;

    makeImage(f);
    CHECK(WkPbImportNames(f, FILE_SIZE, "a.sys", NULL, 0, &count) == WKPB_OK && count == 2);
    CHECK(WkPbImportNames(f, FILE_SIZE, "a.sys", names, 1, &count) == WKPB_SMALL && count == 2);
    CHECK(!strcmp(names[0], "NameOne"));
    CHECK(WkPbImportNames(f, FILE_SIZE, "a.sys", names, 2, &count) == WKPB_OK && count == 2);
    CHECK(!strcmp(names[1], "NameTwo"));
    CHECK(WkPbImportNames(f, FILE_SIZE, "missing", names, 2, &count) == WKPB_OK && count == 0);
    CHECK(WkPbImportNames(f, FILE_SIZE, "b.dll", names, 2, &count) == WKPB_OK && count == 1 && !names[0]);
    w32(f + 0x600, 0);    /* Address table used as lookup table. */
    CHECK(WkPbImportNames(f, FILE_SIZE, "A.SYS", names, 2, &count) == WKPB_OK && count == 2);
    w32(f + 0x660, 0x21fd);
    f[0x7ff] = 'X';       /* The terminator must lie in the mapped section. */
    CHECK(WkPbImportNames(f, FILE_SIZE, "a.sys", names, 2, &count) == WKPB_BAD_IMPORT);
    CHECK(WkPbImportNames(f, 0x650, "a.sys", names, 2, &count) == WKPB_BAD_SECTION);
}

/* The NDIS 6.20 loader's export lookup in a mapped module (design record 0089). */
static void mappedExports(void)
{
    unsigned char img[IMAGE_SIZE];
    unsigned char *exp = img + 0x2000;

    memset(img, 0, sizeof(img));
    makeImage(img);
    w32(img + 0x58 + 96, 0x2000);
    w32(img + 0x58 + 100, 0x100);
    w32(exp + 20, 2); w32(exp + 24, 1);
    w32(exp + 28, 0x2030); w32(exp + 32, 0x2038); w32(exp + 36, 0x203c);
    w32(exp + 0x34, 0x1000); w32(exp + 0x38, 0x2040); w16(exp + 0x3c, 1);
    memcpy(exp + 0x40, "Function", sizeof("Function"));
    CHECK(WkPbFindExportMapped(img, sizeof(img), "Function") == img + 0x1000);
    CHECK(!WkPbFindExportMapped(img, sizeof(img), "function"));
    CHECK(!WkPbFindExportMapped(img, sizeof(img) - 1, "Function"));
    w16(exp + 0x3c, 2);
    CHECK(!WkPbFindExportMapped(img, sizeof(img), "Function"));
    w16(exp + 0x3c, 1);
    w32(exp + 0x34, 0x2080);      /* Forwarder. */
    CHECK(!WkPbFindExportMapped(img, sizeof(img), "Function"));
    w32(exp + 0x34, IMAGE_SIZE);
    CHECK(!WkPbFindExportMapped(img, sizeof(img), "Function"));
    w32(exp + 0x34, 0x1000);
    w32(exp + 0x38, IMAGE_SIZE - 1); img[IMAGE_SIZE - 1] = 'X';
    CHECK(!WkPbFindExportMapped(img, sizeof(img), "Function"));
    w32(exp + 24, 0x40000000UL);
    CHECK(!WkPbFindExportMapped(img, sizeof(img), "Function"));
}

int main(void)
{
    good();
    unresolved();
    refused();
    CHECK(ordinalCalls > 0);
    importNames();
    mappedExports();
    printf("pebind_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
