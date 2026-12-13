/* Host test of the PE32+ binder (design record 0088, section 4.1).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/pebind.h"

static int checks, failures;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

#define FILE_SIZE 0xC00
#define IMAGE_SIZE 0x5000
#define OPT_OFFSET 0x58
#define DATA_RAW 0x600
#define IMPORT_RAW 0x800
#define RELOC_RAW 0xA00
#define FILE_BASE 0x180000000ULL
#define LOAD_BASE 0x340000000ULL
#define NAME_ADDRESS 0x123456781234ULL
#define ORDINAL_ADDRESS 0x234567892345ULL

static void writeLE(unsigned char *p, uint64_t value, unsigned width)
{
    unsigned i;
    for (i = 0; i < width; ++i) p[i] = (unsigned char)(value >> (8 * i));
}

static uint64_t r64(const unsigned char *p)
{
    uint64_t value = 0;
    unsigned i;
    for (i = 0; i < 8; ++i) value |= (uint64_t)p[i] << (8 * i);
    return value;
}

#define w16(p, v) writeLE(p, v, 2)
#define w32(p, v) writeLE(p, v, 4)
#define w64(p, v) writeLE(p, v, 8)

static void section(unsigned char *sec, const char *name, unsigned rva, unsigned raw)
{
    memcpy(sec, name, strlen(name));
    w32(sec + 8, 0x200);
    w32(sec + 12, rva);
    w32(sec + 16, 0x200);
    w32(sec + 20, raw);
}

static void makeImage(unsigned char *file, int pe64)
{
    unsigned optSize = pe64 ? 0xF0 : 0xE0;
    unsigned char *opt = file + OPT_OFFSET;
    unsigned char *sec = opt + optSize;
    unsigned char *id = file + IMPORT_RAW;
    unsigned char *rel = file + RELOC_RAW;

    memset(file, 0, FILE_SIZE);
    file[0] = 'M';
    file[1] = 'Z';
    w32(file + 0x3C, 0x40);
    w32(file + 0x40, 0x00004550);
    w16(file + 0x44, pe64 ? 0x8664 : 0x14C);
    w16(file + 0x46, pe64 ? 4 : 1);
    w16(file + 0x54, optSize);
    w16(opt, pe64 ? 0x20B : 0x10B);
    w32(opt + 16, 0x1000);              /* entry */
    w32(opt + 32, 0x1000);              /* section alignment */
    w32(opt + 36, 0x200);               /* file alignment */
    w32(opt + 56, pe64 ? IMAGE_SIZE : 0x2000);
    w32(opt + 60, 0x400);               /* headers */
    w16(opt + 68, 1);                   /* native subsystem */
    section(sec, ".text", 0x1000, 0x400);
    if (!pe64) {
        w32(opt + 28, 0x400000);
        w32(opt + 92, 16);
        return;
    }

    w64(opt + 24, FILE_BASE);
    w32(opt + 108, 16);
    w32(opt + 120, 0x3000);             /* import directory */
    w32(opt + 124, 60);
    w32(opt + 152, 0x4000);             /* relocation directory */
    w32(opt + 156, 16);
    section(sec + 40, ".data", 0x2000, DATA_RAW);
    section(sec + 80, ".idata", 0x3000, IMPORT_RAW);
    section(sec + 120, ".reloc", 0x4000, RELOC_RAW);

    /* A.SYS imports by name. B.DLL reads its ordinal through its IAT. */
    w32(id, 0x3040);
    w32(id + 12, 0x3090);
    w32(id + 16, 0x3060);
    w32(id + 32, 0x3098);
    w32(id + 36, 0x3070);
    w64(id + 0x40, 0x30A0);
    w64(id + 0x60, 0x30A0);
    w64(id + 0x70, 0x8000000000000007ULL);
    memcpy(id + 0x90, "A.SYS", sizeof("A.SYS"));
    memcpy(id + 0x98, "B.DLL", sizeof("B.DLL"));
    memcpy(id + 0xA2, "NameOne", sizeof("NameOne"));

    w64(file + DATA_RAW + 0x10, FILE_BASE + 0x1100);
    w64(file + DATA_RAW + 0x18, FILE_BASE + 0x2200);
    w64(file + DATA_RAW + 0x20, FILE_BASE + 0x3300);
    w32(rel, 0x2000);
    w32(rel + 4, 16);
    w16(rel + 8, 0xA010);              /* DIR64 at RVA 2010h */
    w16(rel + 10, 0xA018);             /* DIR64 at RVA 2018h */
    w16(rel + 12, 0x0020);             /* ABSOLUTE at RVA 2020h */
}

/* Two RUNTIME_FUNCTION entries at RVA 2100h and their UNWIND_INFO at
 * 2140h and 2150h: version 1, no flags, one UWOP_ALLOC_SMALL code. */
#define PDATA_RAW (DATA_RAW + 0x100)
static void exceptions(unsigned char *file)
{
    unsigned char *p = file + PDATA_RAW;
    w32(file + OPT_OFFSET + 136, 0x2100);
    w32(file + OPT_OFFSET + 140, 24);
    w32(p, 0x1000);
    w32(p + 4, 0x1010);
    w32(p + 8, 0x2140);
    w32(p + 12, 0x1010);
    w32(p + 16, 0x1020);
    w32(p + 20, 0x2150);
    p[0x40] = p[0x50] = 0x01;
    p[0x41] = p[0x51] = 4;
    p[0x42] = p[0x52] = 1;
    p[0x44] = p[0x54] = 4;
    p[0x45] = p[0x55] = 0x42;
}

static void *byOrdinal(void *context, const char *module, const char *name, unsigned ordinal)
{
    (void)context;
    if (!name && ordinal == 7 && !strcmp(module, "B.DLL"))
        return (void *)(uintptr_t)ORDINAL_ADDRESS;
    return NULL;
}

static int bind(const unsigned char *file, unsigned long size, unsigned char *image, WKPB_RESULT *result)
{
    const WKPB_ENTRY table[] = { { "NameOne", (void *)(uintptr_t)NAME_ADDRESS } };
    const WKPB_RESOLVER resolvers[] = {
        { "a.sys", table, 1, NULL, NULL },
        { NULL, NULL, 0, byOrdinal, NULL }
    };

    return WkPbBind(file, size, image, IMAGE_SIZE, LOAD_BASE, resolvers, 2, result);
}

/* The bind of an image placed in a module the system loaded (record 0121). */
static int bindSystem(const unsigned char *file, unsigned long size, unsigned char *image, WKPB_RESULT *result)
{
    const WKPB_ENTRY table[] = { { "NameOne", (void *)(uintptr_t)NAME_ADDRESS } };
    const WKPB_RESOLVER resolvers[] = {
        { "a.sys", table, 1, NULL, NULL },
        { NULL, NULL, 0, byOrdinal, NULL }
    };

    return WkPbBindEx(file, size, image, IMAGE_SIZE, LOAD_BASE, resolvers, 2, WKPB_SYSTEM_UNWIND, result);
}

int main(void)
{
    static unsigned char file[FILE_SIZE], image[IMAGE_SIZE];
    WKPB_RESULT result;

    makeImage(file, 1);
    CHECK(WkPbImageSize(file, FILE_SIZE) == IMAGE_SIZE);
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_OK && result.Status == WKPB_OK);
    CHECK(result.EntryRva == 0x1000 && result.ImageSize == IMAGE_SIZE);
    CHECK(r64(image + 0x3060) == NAME_ADDRESS);
    CHECK(r64(image + 0x3070) == ORDINAL_ADDRESS);
    CHECK(r64(image + 0x2010) == LOAD_BASE + 0x1100);
    CHECK(r64(image + 0x2018) == LOAD_BASE + 0x2200);
    CHECK(r64(image + 0x2020) == FILE_BASE + 0x3300);

    w64(file + IMPORT_RAW + 0x78, 0x30B0);
    memcpy(file + IMPORT_RAW + 0xB2, "Missing", sizeof("Missing"));
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_UNRESOLVED && result.Status == WKPB_UNRESOLVED);
    CHECK(!strcmp(result.Module, "B.DLL") && !strcmp(result.Name, "Missing") && result.Ordinal == 0);

    makeImage(file, 1);
    w64(file + IMPORT_RAW + 0x40, 0x1000030A0ULL); /* high bits on a name RVA */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_IMPORT);

    makeImage(file, 1);
    w16(file + RELOC_RAW + 8, 0x3010);  /* HIGHLOW */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_RELOCATION);
    w32(file + RELOC_RAW, 0x4000);
    w16(file + RELOC_RAW + 8, 0xAFFC);  /* only 4 bytes remain at the DIR64 site */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_RELOCATION);

    makeImage(file, 1);
    CHECK(WkPbImageSize(file, OPT_OFFSET + 111) == 0);
    CHECK(bind(file, OPT_OFFSET + 111, image, &result) == WKPB_BAD_HEADERS);
    CHECK(bind(file, FILE_SIZE - 1, image, &result) == WKPB_BAD_SECTION);
    w16(file + 0x44, 0x14C);           /* x86 machine with a PE32+ optional header */
    CHECK(WkPbImageSize(file, FILE_SIZE) == 0);
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_HEADERS);

    makeImage(file, 1);
    w16(file + OPT_OFFSET, 0x10B);     /* AMD64 machine with a PE32 magic */
    CHECK(WkPbImageSize(file, FILE_SIZE) == 0);
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_HEADERS);

    makeImage(file, 1);
    w32(file + OPT_OFFSET + 56, 0x80000001UL);   /* an image size past the 2 GB the kernel maps */
    CHECK(WkPbImageSize(file, FILE_SIZE) == 0);

    makeImage(file, 1);
    w64(file + IMPORT_RAW + 0x70, 0x8000000000010007ULL);   /* reserved bits of an ordinal thunk */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_IMPORT);

    makeImage(file, 1);
    w32(file + OPT_OFFSET + 108, 5);   /* the directories stop before the relocations */
    CHECK(bind(file, FILE_SIZE, image, &result) != WKPB_OK || result.Status != WKPB_OK ||
          r64(image + 0x2010) != LOAD_BASE + 0x1100);

    /* The exception directory (record 0088, section 4.1): handlers refused, leaf data accepted. */
    makeImage(file, 1);
    exceptions(file);
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_OK && result.Status == WKPB_OK);
    file[PDATA_RAW + 0x50] = 0x01 | 1 << 3;            /* UNW_FLAG_EHANDLER */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_HANDLERS && result.Status == WKPB_HANDLERS);
    file[PDATA_RAW + 0x50] = 0x01 | 2 << 3;            /* UNW_FLAG_UHANDLER */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_HANDLERS);
    file[PDATA_RAW + 0x50] = 0x02;                     /* an UNWIND_INFO version these kernels do not read */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    file[PDATA_RAW + 0x50] = 0x01 | 4 << 3;            /* UNW_FLAG_CHAININFO to an entry without a handler */
    w32(file + PDATA_RAW + 0x58, 0x1000);
    w32(file + PDATA_RAW + 0x5C, 0x1010);
    w32(file + PDATA_RAW + 0x60, 0x2140);
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_OK);
    w32(file + PDATA_RAW + 0x60, 0x2170);              /* ... and to one with a handler */
    file[PDATA_RAW + 0x70] = 0x01 | 1 << 3;
    w32(file + PDATA_RAW + 0x74, 0x1000);              /* handler RVA, no unwind codes */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_HANDLERS);
    /* The system-unwind form (record 0121): a handler is not refused here; the caller checks the
     * table on the module the system loaded (wkn6carrier_test). */
    CHECK(bindSystem(file, FILE_SIZE, image, &result) == WKPB_OK && result.Status == WKPB_OK);
    CHECK(r64(image + 0x2010) == LOAD_BASE + 0x1100);  /* the system-unwind bind still relocates */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_HANDLERS);     /* and the plain bind still refuses */
    w32(file + PDATA_RAW + 0x60, 0x2150);              /* a chain back to itself */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);

    makeImage(file, 1);
    exceptions(file);
    w32(file + OPT_OFFSET + 140, 23);                  /* not whole RUNTIME_FUNCTION entries */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    w32(file + OPT_OFFSET + 140, 24);
    w32(file + OPT_OFFSET + 136, IMAGE_SIZE - 12);     /* the directory past the image */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    w32(file + OPT_OFFSET + 136, 0x2100);
    w32(file + PDATA_RAW + 0x14, IMAGE_SIZE - 2);      /* unwind data past the image */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    w32(file + PDATA_RAW + 0x14, 0x2151);              /* unwind data not on a 4-byte boundary */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    w32(file + PDATA_RAW + 0x14, IMAGE_SIZE - 4);      /* a header at the very end, in the zero fill: version 0 */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    w32(file + PDATA_RAW + 0x14, 0x2150);
    w32(file + PDATA_RAW + 0x10, 0x1008);              /* an end before its begin */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    w32(file + PDATA_RAW + 0x10, IMAGE_SIZE + 0x10);   /* an end past the image */
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);

    makeImage(file, 1);                                /* an image that ends with the .reloc section */
    exceptions(file);
    w32(file + OPT_OFFSET + 56, 0x4200);
    file[RELOC_RAW + 0x1FC] = 0x01;
    file[RELOC_RAW + 0x1FE] = 1;                       /* one unwind code past the image */
    w32(file + PDATA_RAW + 0x14, 0x41FC);
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    file[RELOC_RAW + 0x1FC] = 0x01 | 4 << 3;           /* chained entry past the image */
    file[RELOC_RAW + 0x1FE] = 0;
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_DIRECTORY);
    file[RELOC_RAW + 0x1FC] = 0x01;
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_OK);

    makeImage(file, 0);
    CHECK(WkPbImageSize(file, FILE_SIZE) == 0);
    CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_BAD_HEADERS);

    /* The NDIS 6.20 loader's import list and mapped-export lookup (record 0089). */
    {
        const char *names[2];
        unsigned count;
        unsigned char *exp = image + 0x2300;
        makeImage(file, 1);
        CHECK(WkPbImportNames(file, FILE_SIZE, "a.sys", names, 2, &count) == WKPB_OK &&
              count == 1 && !strcmp(names[0], "NameOne"));
        CHECK(WkPbImportNames(file, FILE_SIZE, "b.dll", names, 2, &count) == WKPB_OK &&
              count == 1 && !names[0]);
        w64(file + IMPORT_RAW + 0x70, 0x8000000000010007ULL);   /* reserved bits of an ordinal thunk */
        CHECK(WkPbImportNames(file, FILE_SIZE, "b.dll", names, 2, &count) == WKPB_BAD_IMPORT);
        makeImage(file, 1);
        w32(file + OPT_OFFSET + 124, IMAGE_SIZE);          /* import directory past the image */
        CHECK(WkPbImportNames(file, FILE_SIZE, "b.dll", names, 2, &count) == WKPB_BAD_DIRECTORY);
        makeImage(file, 0);
        CHECK(WkPbImportNames(file, FILE_SIZE, "a.sys", names, 2, &count) == WKPB_BAD_HEADERS);

        makeImage(file, 1);
        CHECK(bind(file, FILE_SIZE, image, &result) == WKPB_OK);
        w32(image + OPT_OFFSET + 112, 0x2300);          /* export directory */
        w32(image + OPT_OFFSET + 116, 0x100);
        w32(exp + 20, 1); w32(exp + 24, 1);
        w32(exp + 28, 0x2330); w32(exp + 32, 0x2338); w32(exp + 36, 0x233C);
        w32(exp + 0x30, 0x1000); w32(exp + 0x38, 0x2340); w16(exp + 0x3C, 0);
        memcpy(exp + 0x40, "Function", sizeof("Function"));
        CHECK(WkPbFindExportMapped(image, IMAGE_SIZE, "Function") == image + 0x1000);
        CHECK(!WkPbFindExportMapped(image, IMAGE_SIZE - 1, "Function"));
        w32(exp + 0x30, 0x2380);                        /* a forwarder */
        CHECK(!WkPbFindExportMapped(image, IMAGE_SIZE, "Function"));
    }

    printf("pebind64_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
