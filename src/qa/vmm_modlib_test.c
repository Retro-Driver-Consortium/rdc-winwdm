/* Host test of the VMM backend's libraries (src/kernel/vxd_modlib.h; design
 * record 0020): the names taken as file names, WINWDM's own folder, a
 * library's exports by name and by ordinal, and the load of a library with
 * the loader's calls stood in for.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_libinit.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ------------------------------------------------------------ an image */

#define IMAGE_BYTES 4096
#define EXPORTS 0x200
#define FUNCTIONS 0x300
#define NAMES 0x340
#define ORDINALS 0x380
#define STRINGS 0x400
#define CODE 0x800
#define DRIVER_ENTRY (CODE + 0x100)

static const char *const wdfExports[] = {
    "WdfVersionBind", "WdfVersionUnbind", "WdfVersionBindClass", "WdfVersionUnbindClass",
    "WdfRegisterLibrary", "WdfRegisterClassLibrary", "WdfLdrQueryInterface",
    "WdfLdrDiagnosticsValueByNameAsULONG", "DllInitialize"
};

static void put32(unsigned char *p, unsigned long v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }

/* A mapped image (offsets are RVAs) exporting, in this order of its names
 * table (not sorted): HidRegisterMinidriver, DllInitialize, Forwarded (to
 * another module) and, as its fourth function with no name, one by ordinal
 * alone. The ordinal base is 5. withInit 0 leaves DllInitialize out. */
static unsigned char *makeImage(int withInit)
{
    unsigned char *b = calloc(1, IMAGE_BYTES);
    unsigned long s = STRINGS;
    static const char *names[] = { "HidRegisterMinidriver", "DllInitialize", "Forwarded" };
    unsigned i, n = withInit ? 3 : 2, k = 0;
    b[0] = 'M'; b[1] = 'Z';
    put32(b + 0x3C, 0x80);
    memcpy(b + 0x80, "PE\0\0", 4);
    put16(b + 0x98, 0x10B);
    put32(b + 0x98 + 92, 16);
    put32(b + 0x98 + 96, EXPORTS);
    put32(b + 0x98 + 100, 0x300);            /* through 0x4FF: the forwarder's text is inside */
    put32(b + EXPORTS + 16, 5);
    put32(b + EXPORTS + 20, 4);
    put32(b + EXPORTS + 28, FUNCTIONS);
    put32(b + EXPORTS + 32, NAMES);
    put32(b + EXPORTS + 36, ORDINALS);
    put32(b + FUNCTIONS + 0, CODE + 0x00);
    put32(b + FUNCTIONS + 4, CODE + 0x10);
    put32(b + FUNCTIONS + 12, CODE + 0x30);
    for (i = 0; i < 3; ++i) {
        if (i == 1 && !withInit) continue;
        put32(b + NAMES + k * 4, s);
        put16(b + ORDINALS + k * 2, i);
        strcpy((char *)b + s, names[i]);
        s += (unsigned long)strlen(names[i]) + 1;
        ++k;
    }
    put32(b + FUNCTIONS + 8, s);             /* Forwarded: OTHER.Name, inside the directory */
    strcpy((char *)b + s, "OTHER.Name");
    put32(b + EXPORTS + 24, n);
    return b;
}

static void testExports(void)
{
    unsigned char *b = makeImage(1);
    int forwarded = 0;
    CHECK(WkLibExport(b, IMAGE_BYTES, "HidRegisterMinidriver", 0, 0, &forwarded) == b + CODE && !forwarded);
    CHECK(WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded) == b + CODE + 0x10);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "hidregisterminidriver", 0, 0, &forwarded) && !forwarded);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "HidRegister", 0, 0, &forwarded));
    CHECK(!WkLibExport(b, IMAGE_BYTES, "Forwarded", 0, 0, &forwarded) && forwarded);
    CHECK(WkLibExport(b, IMAGE_BYTES, NULL, 5, 1, &forwarded) == b + CODE && !forwarded);
    CHECK(WkLibExport(b, IMAGE_BYTES, NULL, 8, 1, &forwarded) == b + CODE + 0x30);
    CHECK(!WkLibExport(b, IMAGE_BYTES, NULL, 7, 1, &forwarded) && forwarded);
    CHECK(!WkLibExport(b, IMAGE_BYTES, NULL, 4, 1, &forwarded) && !forwarded);
    CHECK(!WkLibExport(b, IMAGE_BYTES, NULL, 9, 1, &forwarded));
    /* A function slot of 0, and one past the image. */
    put32(b + FUNCTIONS + 12, 0);
    CHECK(!WkLibExport(b, IMAGE_BYTES, NULL, 8, 1, &forwarded));
    put32(b + FUNCTIONS + 12, IMAGE_BYTES);
    CHECK(!WkLibExport(b, IMAGE_BYTES, NULL, 8, 1, &forwarded));
    /* A name's text outside the image is skipped, the others still found. */
    put32(b + NAMES, IMAGE_BYTES + 16);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "HidRegisterMinidriver", 0, 0, &forwarded));
    CHECK(WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded) == b + CODE + 0x10);
    /* A name with no terminator before the end of the image. */
    memset(b + IMAGE_BYTES - 8, 'A', 8);
    put32(b + NAMES, IMAGE_BYTES - 8);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "AAAAAAAA", 0, 0, &forwarded));
    free(b);
    /* Tables that do not fit. */
    b = makeImage(1);
    put32(b + EXPORTS + 20, 0x40000000UL);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    put32(b + EXPORTS + 20, 4);
    put32(b + EXPORTS + 24, IMAGE_BYTES);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    CHECK(WkLibExport(b, IMAGE_BYTES, NULL, 5, 1, &forwarded) == b + CODE);   /* the names table is not read by ordinal */
    put32(b + EXPORTS + 24, 3);
    put32(b + EXPORTS + 36, IMAGE_BYTES - 2);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    put32(b + EXPORTS + 36, ORDINALS);
    put32(b + 0x98 + 96, IMAGE_BYTES - 20);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    put32(b + 0x98 + 96, 0);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    put32(b + 0x98 + 96, EXPORTS);
    put32(b + 0x98 + 92, 0);                 /* no data directories */
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    put32(b + 0x98 + 92, 16);
    put16(b + 0x98, 0x20B);                  /* a 64-bit image */
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    put16(b + 0x98, 0x10B);
    b[0x80] = 'X';
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    b[0x80] = 'P';
    put32(b + 0x3C, IMAGE_BYTES - 64);
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    put32(b + 0x3C, 0x80);
    b[0] = 'X';
    CHECK(!WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded));
    b[0] = 'M';
    CHECK(!WkLibExport(b, 0x30, "DllInitialize", 0, 0, &forwarded));
    CHECK(WkLibExport(b, IMAGE_BYTES, "DllInitialize", 0, 0, &forwarded) == b + CODE + 0x10);
    free(b);
}

/* Use the real lookup over a fake PE, with a callable stand-in for its code. */
static ULONG platform, expectedCap, expectedIgnore, seenCap, seenIgnore;
static int initStep, expectedHandoff, lookups, captures;
static UNICODE_STRING initPath;
static BOOLEAN ndis6Disabled;

BOOLEAN WkPlat95BootNdis6Disabled(VOID) { return ndis6Disabled; }

ULONG WkPlatKind(VOID) { return platform; }

VOID WkPlat95BootNdisLevels(PULONG cap, PULONG ignore)
{
    ++captures;
    *cap = expectedCap;
    *ignore = expectedIgnore;
}

static VOID NTAPI setLevels(ULONG cap, ULONG ignore)
{
    CHECK(++initStep == 1);
    seenCap = cap;
    seenIgnore = ignore;
}

static void *lookupBootExport(const unsigned char *base, unsigned long size, const char *name,
    unsigned ordinal, int byOrdinal, int *forwarded)
{
    ++lookups;
    CHECK(!strcmp(name, "WkNdisSetBootLevels") && !byOrdinal);
    return WkLibExport(base, size, name, ordinal, byOrdinal, forwarded) ? (void *)setLevels : NULL;
}

static NTSTATUS NTAPI initializeLibrary(PUNICODE_STRING path)
{
    CHECK(path == &initPath);
    CHECK(initStep == expectedHandoff);
    if (expectedHandoff) CHECK(seenCap == expectedCap && seenIgnore == expectedIgnore);
    ++initStep;
    return (NTSTATUS)0xC0000001UL;
}

static void bootLevelsCase(WK_LIBRARY *library, ULONG kind, const char *name,
    int expectLookup, int expectHandoff)
{
    platform = kind;
    strcpy(library->Name, name);
    expectedHandoff = expectHandoff;
    initStep = lookups = captures = 0;
    seenCap = seenIgnore = 0xFFFFFFFFUL;
    CHECK(WkLibInitialize(library, initializeLibrary, &initPath, lookupBootExport) ==
          (NTSTATUS)0xC0000001UL);
    CHECK(lookups == expectLookup && captures == expectHandoff && initStep == expectHandoff + 1);
}

/* Simulate DllInitialize accepting an early boot where ZwOpenKey failed. */
static NTSTATUS NTAPI initializeNdis6(PUNICODE_STRING path)
{
    CHECK(path == &initPath && !initStep);
    return STATUS_SUCCESS;
}

static void testBootNdis6(WK_LIBRARY *library)
{
    strcpy(library->Name, "wkndis6.sys");
    initStep = lookups = captures = 0;
    platform = WK_PLATFORM_95;
    ndis6Disabled = TRUE;
    CHECK(WkLibInitialize(library, initializeNdis6, &initPath, lookupBootExport) ==
        STATUS_INVALID_DEVICE_REQUEST);
    CHECK(!initStep && !lookups && !captures);

    platform = WK_PLATFORM_3X;
    CHECK(WkLibInitialize(library, initializeNdis6, &initPath, lookupBootExport) == STATUS_SUCCESS);
    CHECK(!initStep && !lookups && !captures);

    platform = WK_PLATFORM_95;
    ndis6Disabled = FALSE;
    expectedCap = 0x614;
    CHECK(WkLibInitialize(library, initializeNdis6, &initPath, lookupBootExport) == STATUS_SUCCESS);
    CHECK(initStep == 1 && captures == 1 && lookups == 1 && seenCap == expectedCap);
}

static void testBootLevels(void)
{
    WK_LIBRARY library = {0};
    library.Base = makeImage(1);
    library.Size = IMAGE_BYTES;
    expectedCap = 0x500;
    bootLevelsCase(&library, WK_PLATFORM_95, "wkndis.sys", 1, 0);
    strcpy((char *)library.Base + STRINGS, "WkNdisSetBootLevels");
    bootLevelsCase(&library, WK_PLATFORM_95, "WKNDIS.SYS", 1, 1);
    expectedIgnore = 1;
    bootLevelsCase(&library, WK_PLATFORM_95, "wkndis.sys", 1, 1);
    expectedCap = expectedIgnore = 0;
    bootLevelsCase(&library, WK_PLATFORM_95, "wkndis.sys", 1, 1);
    bootLevelsCase(&library, WK_PLATFORM_95, "other.sys", 0, 0);
    bootLevelsCase(&library, WK_PLATFORM_3X, "wkndis.sys", 0, 0);
    bootLevelsCase(&library, WK_PLATFORM_NONE, "wkndis.sys", 0, 0);
    testBootNdis6(&library);
    put32(library.Base + FUNCTIONS, EXPORTS + 60);   /* a forwarder, not callable */
    bootLevelsCase(&library, WK_PLATFORM_95, "wkndis.sys", 1, 0);
    free(library.Base);
}

/* ------------------------------------------------------- names, folder */

static void testNames(void)
{
    char long63[64], long64[65];
    memset(long63, 'a', 63); long63[63] = 0;
    memset(long64, 'a', 64); long64[64] = 0;
    CHECK(WkLibNameValid("hidclass.sys"));
    CHECK(WkLibNameValid("HIDPARSE.SYS"));
    CHECK(WkLibNameValid("a"));
    CHECK(!WkLibNameValid(""));
    CHECK(!WkLibNameValid("."));
    CHECK(!WkLibNameValid(".."));
    CHECK(!WkLibNameValid("..\\system\\x.sys"));
    CHECK(!WkLibNameValid("sub\\x.sys"));
    CHECK(!WkLibNameValid("sub/x.sys"));
    CHECK(!WkLibNameValid("c:x.sys"));
    CHECK(!WkLibNameValid("x*.sys"));
    CHECK(!WkLibNameValid("x?.sys"));
    CHECK(!WkLibNameValid("two words.sys"));
    CHECK(!WkLibNameValid("\x81.sys"));
    CHECK(!WkLibNameValid(long64));
    long63[62] = 0;
    CHECK(WkLibNameValid(long63));
    CHECK(WkLibSameName("HIDCLASS.SYS", "hidclass.sys"));
    CHECK(!WkLibSameName("hidclass.sys", "hidclass.sy"));
    CHECK(!WkLibSameName("hidclass", "hidclass.sys"));
}

static void testFolder(void)
{
    char out[64];
    CHECK(WkLibFolder(out, sizeof(out), "C:\\WINDOWS\\WINWDM\\WINWDM.386", "C:\\WINDOWS\\") == 18 && !strcmp(out, "C:\\WINDOWS\\WINWDM\\"));
    CHECK(WkLibFolder(out, sizeof(out), "D:\\KIT\\WINWDM.386", "C:\\WINDOWS\\") && !strcmp(out, "D:\\KIT\\"));
    CHECK(WkLibFolder(out, sizeof(out), NULL, "C:\\WINDOWS\\") && !strcmp(out, "C:\\WINDOWS\\WINWDM\\"));
    CHECK(WkLibFolder(out, sizeof(out), NULL, "C:\\WIN95") && !strcmp(out, "C:\\WIN95\\WINWDM\\"));
    CHECK(WkLibFolder(out, sizeof(out), "WINWDM.386", "C:\\WINDOWS\\") && !strcmp(out, "C:\\WINDOWS\\WINWDM\\"));
    CHECK(WkLibFolder(out, sizeof(out), "C:\\WINWDM.386", "C:\\WINDOWS\\") && !strcmp(out, "C:\\WINDOWS\\WINWDM\\"));
    CHECK(WkLibFolder(out, sizeof(out), "\\\\SERVER\\KIT\\WINWDM.386", "C:\\WINDOWS\\") && !strcmp(out, "C:\\WINDOWS\\WINWDM\\"));
    CHECK(WkLibFolder(out, sizeof(out), "C:\\W\x81N\\WINWDM.386", "C:\\WINDOWS\\") && !strcmp(out, "C:\\WINDOWS\\WINWDM\\"));
    CHECK(WkLibFolder(out, sizeof(out), "", "C:\\WINDOWS\\") && !strcmp(out, "C:\\WINDOWS\\WINWDM\\"));
    CHECK(!WkLibFolder(out, 12, NULL, "C:\\WINDOWS\\"));
    CHECK(WkLibFolder(out, 19, NULL, "C:\\WINDOWS\\") == 18);
    CHECK(!WkLibFolder(out, 18, NULL, "C:\\WINDOWS\\"));
    CHECK(!WkLibFolder(out, 8, "C:\\WINDOWS\\WINWDM\\WINWDM.386", "C:\\"));
}

/* ------------------------------------------------- loading a library */

typedef struct {
    const char *Missing;                    /* a file not found */
    const char *Exceptions;                 /* a file that uses structured exceptions */
    const char *Bad;                        /* a file Map refuses */
    const char *Unlinked;                   /* a file with names that cannot be linked */
    const char *NoInit;                     /* a file with no DllInitialize */
    const char *Cycle;                      /* a file whose link imports this name again */
    const char *CycleA, *CycleB;            /* two files whose links import each other */
    const char *ForwardInit;                /* a file whose DllInitialize is forwarded */
    const char *MissingIn;                  /* a folder in which no file is found */
    const char *ExceptionsIn;               /* a folder whose files use structured exceptions */
    const char *ShortIn;                    /* a folder whose files open and are not read whole */
    const char *WrongMachine;
    const char *ImagePath;
    long InitStatus, DriverStatus, PathStatus;
    int DriverStarts, PathQueries;
    int FailAllocate;
    int Reads, Frees, Maps, Unmaps, Inits, Allocations, Logs, Opened;
    unsigned LastDepth;
    char LastPath[WK_LIB_PATH_CHARS];
    char LastLog[WK_LIB_PATH_CHARS + 64];
    void *ExpectedInit;
    WK_LIBRARY **List;
} WORLD;

static WORLD world;

static void *tAllocate(void *c, unsigned long n) { (void)c; if (world.FailAllocate) return NULL; ++world.Allocations; return calloc(1, n); }
static int named(const char *path, const char *name) { size_t a = strlen(path), b = name ? strlen(name) : 0; return name && a >= b && !strcmp(path + a - b, name); }
static unsigned char *tRead(void *c, const char *path, unsigned long limit, unsigned long *size, int *found)
{
    (void)c;
    CHECK(limit == WK_LIB_FILE_LIMIT);
    strcpy(world.LastPath, path);
    *found = 0;
    if (named(path, world.Missing)) return NULL;
    if (world.MissingIn && !strncmp(path, world.MissingIn, strlen(world.MissingIn))) return NULL;
    *found = 1;
    if (world.ShortIn && !strncmp(path, world.ShortIn, strlen(world.ShortIn))) { ++world.Opened; return NULL; }
    ++world.Reads;
    *size = IMAGE_BYTES;
    {
        unsigned char *b = makeImage(!named(path, world.NoInit));
        if (named(path, WK_KMDF_LOADER) || named(path, WK_KMDF_LIBRARY)) {
            unsigned i, n = sizeof(wdfExports) / sizeof(wdfExports[0]), offset = STRINGS;
            put16(b + 0x84, named(path, world.WrongMachine) ? 0x8664 : 0x014c);
            put16(b + 0x94, 224);
            put32(b + 0x98 + 16, DRIVER_ENTRY);
            put32(b + EXPORTS + 20, n);
            put32(b + EXPORTS + 24, n);
            for (i = 0; i < n; ++i) {
                put32(b + FUNCTIONS + i * 4, CODE + i * 4);
                put32(b + NAMES + i * 4, offset);
                put16(b + ORDINALS + i * 2, i);
                strcpy((char *)b + offset, wdfExports[i]);
                offset += (unsigned)strlen(wdfExports[i]) + 1;
            }
        }
        if (named(path, world.ForwardInit)) put32(b + FUNCTIONS + 4, WkLibGet32(b + FUNCTIONS + 8));
        return b;
    }
}
static void tFree(void *c, unsigned char *b) { (void)c; ++world.Frees; free(b); }
static int tExceptions(void *c, const unsigned char *b, unsigned long n)
{
    (void)c; (void)b; (void)n;
    return named(world.LastPath, world.Exceptions) ||
        (world.ExceptionsIn && !strncmp(world.LastPath, world.ExceptionsIn, strlen(world.ExceptionsIn)));
}
static const WK_LIB_CALLS calls;
static long tMap(void *c, const char *source, const unsigned char *bytes, unsigned long size, unsigned depth,
    unsigned char **base, unsigned long *mapped, unsigned long *pages, unsigned long *missing)
{
    char path[WK_LIB_PATH_CHARS];
    ++world.Maps;
    world.LastDepth = depth;
    strcpy(path, source);
    if (named(path, world.Bad)) return (long)0xC000007BL;   /* STATUS_INVALID_IMAGE_FORMAT */
    *missing = named(path, world.Unlinked) ? 2 : 0;
    if (named(path, WK_KMDF_LIBRARY)) {
        WK_LIBRARY *loader = WkLibFind(*world.List, WK_KMDF_LOADER);
        int forwarded;
        /* Model the framework's import of WdfRegisterLibrary. */
        if (!loader || loader->State != WK_LIB_READY ||
            !WkLibExport(loader->Base, loader->Size, "WdfRegisterLibrary", 0, 0, &forwarded))
            ++*missing;
    }
    if (named(path, world.Cycle)) {
        /* Its import of the same name, while it is being loaded: not given,
         * so its names are missing, as the loader counts them. */
        CHECK(WkLibLoad(world.List, world.Cycle, "C:\\WINDOWS\\WINWDM\\", depth, 1, &calls, c) == NULL);
        CHECK(strstr(world.LastLog, "a cycle") != NULL);
        *missing = 1;
    }
    if (named(path, world.CycleA) && !WkLibLoad(world.List, world.CycleB, "C:\\WINDOWS\\WINWDM\\", depth, 1, &calls, c))
        *missing = 1;
    if (named(path, world.CycleB) && !WkLibLoad(world.List, world.CycleA, "C:\\WINDOWS\\WINWDM\\", depth, 1, &calls, c))
        *missing = 1;
    *base = malloc(size);
    memcpy(*base, bytes, size);
    *mapped = size;
    *pages = 0x1000 + (unsigned long)world.Maps;
    world.ExpectedInit = *base + CODE + 0x10;
    return 0;
}
static void tUnmap(void *c, unsigned long pages) { (void)c; (void)pages; ++world.Unmaps; }
static long tInitialize(void *c, const WK_LIBRARY *library, void *routine)
{
    (void)c;
    ++world.Inits;
    CHECK(library->State == WK_LIB_LOADING && library->Base && routine == world.ExpectedInit);
    return world.InitStatus;
}
static void tLog(void *c, const char *library, const char *what) { (void)c; ++world.Logs; snprintf(world.LastLog, sizeof(world.LastLog), "%s %s", library, what); }
static long tStartDriver(const WK_LIBRARY *library, void *entry, int *started)
{
    ++world.DriverStarts;
    CHECK(library->State == WK_LIB_LOADING && entry == library->Base + DRIVER_ENTRY);
    *started = 1;
    return named(library->Name, WK_KMDF_LIBRARY) ? world.DriverStatus : 0;
}

static long tImagePath(void *context, char *path, unsigned long capacity)
{
    (void)context;
    ++world.PathQueries;
    if (WK_LIB_FAILED(world.PathStatus)) return world.PathStatus;
    CHECK(world.ImagePath && strlen(world.ImagePath) < capacity);
    strcpy(path, world.ImagePath);
    return 0;
}

static const WK_LIB_CALLS calls = { tAllocate, tRead, tFree, tExceptions, tMap, tUnmap, tInitialize, tLog, tStartDriver, NULL };

static void testLoad(void)
{
    WK_LIBRARY *list = NULL, *a, *b;
    const char *f = "C:\\WINDOWS\\WINWDM\\";
    int forwarded;
    memset(&world, 0, sizeof(world));
    world.List = &list;
    world.Missing = "absent.sys";
    world.Exceptions = "seh.sys";
    world.Bad = "bad.sys";
    world.Unlinked = "unlinked.sys";
    world.NoInit = "noinit.sys";
    world.Cycle = "cycle.sys";
    world.CycleA = "cyca.sys";
    world.CycleB = "cycb.sys";
    world.ForwardInit = "fwdinit.sys";

    /* Loaded from the folder, linked one deeper, DllInitialize once. */
    a = WkLibLoad(&list, "hidclass.sys", f, 0, 1, &calls, NULL);
    CHECK(a && a->State == WK_LIB_READY && !strcmp(world.LastPath, "C:\\WINDOWS\\WINWDM\\hidclass.sys"));
    CHECK(world.Reads == 1 && world.Frees == 1 && world.Maps == 1 && world.Inits == 1 && world.LastDepth == 1);
    CHECK(strstr(world.LastLog, "DllInitialize succeeded") != NULL);
    CHECK(a && WkLibExport(a->Base, a->Size, "HidRegisterMinidriver", 0, 0, &forwarded) == a->Base + CODE);
    /* The same library for the next importer, by any case, with no read. */
    b = WkLibLoad(&list, "HIDCLASS.SYS", f, 2, 1, &calls, NULL);
    CHECK(b == a && world.Reads == 1 && world.Inits == 1 && world.Maps == 1);
    /* Not found: refused once, then refused with no second look. */
    CHECK(!WkLibLoad(&list, "absent.sys", f, 0, 1, &calls, NULL));
    CHECK(strstr(world.LastLog, "not found") != NULL && world.Reads == 1);
    world.Logs = 0;
    CHECK(!WkLibLoad(&list, "ABSENT.SYS", f, 0, 1, &calls, NULL) && world.Logs == 0 && !strcmp(world.LastPath, "C:\\WINDOWS\\WINWDM\\absent.sys"));
    /* Structured exceptions: refused before it is mapped, its bytes freed. */
    CHECK(!WkLibLoad(&list, "seh.sys", f, 0, 1, &calls, NULL));
    CHECK(world.Maps == 1 && world.Frees == world.Reads && strstr(world.LastLog, "structured exceptions"));
    /* Refused by the mapping: nothing to give back. */
    CHECK(!WkLibLoad(&list, "bad.sys", f, 0, 1, &calls, NULL));
    CHECK(world.Maps == 2 && world.Unmaps == 0 && strstr(world.LastLog, "not a valid image"));
    /* Names it cannot link: given back, never initialised. */
    CHECK(!WkLibLoad(&list, "unlinked.sys", f, 0, 1, &calls, NULL));
    CHECK(world.Maps == 3 && world.Unmaps == 1 && world.Inits == 1 && strstr(world.LastLog, "cannot be linked"));
    /* No DllInitialize: loaded all the same. */
    a = WkLibLoad(&list, "noinit.sys", f, 0, 1, &calls, NULL);
    CHECK(a && a->State == WK_LIB_READY && world.Inits == 1 && strstr(world.LastLog, "no DllInitialize"));
    /* DllInitialize fails: kept mapped (its code ran), not used, not retried. */
    world.InitStatus = (long)0xC0000001L;
    CHECK(!WkLibLoad(&list, "initfail.sys", f, 0, 1, &calls, NULL));
    CHECK(world.Inits == 2 && world.Unmaps == 1 && strstr(world.LastLog, "DllInitialize failed"));
    CHECK(!WkLibLoad(&list, "initfail.sys", f, 0, 1, &calls, NULL) && world.Inits == 2);
    world.InitStatus = 0;
    /* A cycle: the inner import is not given, so the library is refused,
     * given back and never initialised; two libraries that import each
     * other are both refused. */
    {
        int maps = world.Maps, unmaps = world.Unmaps, inits = world.Inits;
        CHECK(!WkLibLoad(&list, "cycle.sys", f, 0, 1, &calls, NULL));
        CHECK(world.Maps == maps + 1 && world.Unmaps == unmaps + 1 && world.Inits == inits);
        CHECK(!WkLibLoad(&list, "cyca.sys", f, 0, 1, &calls, NULL));
        CHECK(world.Maps == maps + 3 && world.Unmaps == unmaps + 3 && world.Inits == inits);
        b = WkLibFind(list, "cycb.sys");
        a = WkLibFind(list, "cyca.sys");
        CHECK(a && b && a->State == WK_LIB_REFUSED && b->State == WK_LIB_REFUSED);
    }
    /* A forwarded DllInitialize: refused and given back, none of it run. */
    {
        int unmaps = world.Unmaps, inits = world.Inits;
        CHECK(!WkLibLoad(&list, "fwdinit.sys", f, 0, 1, &calls, NULL));
        CHECK(world.Unmaps == unmaps + 1 && world.Inits == inits && strstr(world.LastLog, "forwarded"));
    }
    /* Where no library may be loaded (the first stage): one loaded is given,
     * none is loaded, nothing is recorded. */
    {
        int reads = world.Reads;
        CHECK(WkLibLoad(&list, "hidclass.sys", f, 0, 0, &calls, NULL) != NULL);
        CHECK(!WkLibLoad(&list, "notyet.sys", f, 0, 0, &calls, NULL) && world.Reads == reads);
        CHECK(!WkLibFind(list, "notyet.sys") && strstr(world.LastLog, "not loaded yet"));
        CHECK(WkLibLoad(&list, "notyet.sys", f, 0, 1, &calls, NULL) != NULL);
    }
    /* Depth: at the limit it is not loaded and not recorded, so a shallower
     * import later loads it. */
    CHECK(!WkLibLoad(&list, "deep.sys", f, WK_LIB_DEPTH, 1, &calls, NULL) && strstr(world.LastLog, "too deep"));
    CHECK(!WkLibFind(list, "deep.sys"));
    a = WkLibLoad(&list, "deep.sys", f, WK_LIB_DEPTH - 1, 1, &calls, NULL);
    CHECK(a && world.LastDepth == WK_LIB_DEPTH);
    /* Names that are not file names, and no folder: not looked for. */
    world.Logs = 0;
    CHECK(!WkLibLoad(&list, "..\\SYSTEM\\hidclass.sys", f, 0, 1, &calls, NULL) && world.Logs == 1);
    CHECK(!WkLibLoad(&list, "other.sys", "", 0, 1, &calls, NULL) && strstr(world.LastLog, "folder is not known"));
    CHECK(!WkLibLoad(&list, "other.sys", NULL, 0, 1, &calls, NULL) && !WkLibFind(list, "other.sys"));
    /* A path that does not fit: refused and recorded. */
    {
        char longFolder[WK_LIB_PATH_CHARS];
        memset(longFolder, 'F', sizeof(longFolder) - 8);
        longFolder[sizeof(longFolder) - 8] = 0;
        CHECK(!WkLibLoad(&list, "toolong.sys", longFolder, 0, 1, &calls, NULL) && strstr(world.LastLog, "too long"));
        b = WkLibFind(list, "toolong.sys");
        CHECK(b && b->State == WK_LIB_REFUSED);
    }
    /* No memory for its record: not recorded, loaded once memory is there. */
    world.FailAllocate = 1;
    CHECK(!WkLibLoad(&list, "later.sys", f, 0, 1, &calls, NULL) && !WkLibFind(list, "later.sys"));
    world.FailAllocate = 0;
    CHECK(WkLibLoad(&list, "later.sys", f, 0, 1, &calls, NULL) != NULL);
    CHECK(world.Frees == world.Reads);
}

/* ------------------------------------- usbd.sys from the system's folders */

static void testSystemFolders(void)
{
    char out[WK_LIB_PATH_CHARS];
    const char *list[WK_LIB_FOLDERS + 1];
    const char *drivers = "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\", *system = "C:\\WINDOWS\\SYSTEM\\", *own = "C:\\WINDOWS\\WINWDM\\";
    WK_LIBRARY *list2 = NULL, *a;
    int reads, logs;

    /* The system's folders, with or without the Windows folder's backslash. */
    CHECK(WkLibSystemFolder(out, sizeof(out), "C:\\WINDOWS", "SYSTEM32\\DRIVERS\\") == 28 && !strcmp(out, drivers));
    CHECK(WkLibSystemFolder(out, sizeof(out), "C:\\WINDOWS\\", "SYSTEM\\") && !strcmp(out, system));
    CHECK(!WkLibSystemFolder(out, sizeof(out), "", "SYSTEM\\"));
    CHECK(!WkLibSystemFolder(out, sizeof(out), NULL, "SYSTEM\\"));
    CHECK(WkLibSystemFolder(out, 19, "C:\\WINDOWS", "SYSTEM\\") == 18);
    CHECK(!WkLibSystemFolder(out, 18, "C:\\WINDOWS", "SYSTEM\\"));
    CHECK(!WkLibSystemFolder(out, 10, "C:\\WINDOWS", "SYSTEM\\"));

    /* usbd.sys, by any case: the system's folders first, then WINWDM's. */
    CHECK(WkLibFolders("usbd.sys", own, drivers, system, list) == 3);
    CHECK(list[0] == drivers && list[1] == system && list[2] == own && list[3] == NULL);
    CHECK(WkLibFolders("USBD.SYS", own, drivers, system, list) == 3 && list[0] == drivers);
    /* Every other library: WINWDM's folder alone (record 0020). */
    CHECK(WkLibFolders("hidclass.sys", own, drivers, system, list) == 1 && list[0] == own && list[1] == NULL);
    CHECK(WkLibFolders("usbd.sy", own, drivers, system, list) == 1 && list[0] == own);
    CHECK(WkLibFolders("xusbd.sys", own, drivers, system, list) == 1 && list[0] == own);
    /* An import of cng.sys is answered by RDCCNG.SYS (record 0116), looked
     * for in WINWDM's folder alone, not SYSTEM32\DRIVERS. */
    CHECK(!strcmp(WkLibFileFor("cng.sys"), "rdccng.sys") && !strcmp(WkLibFileFor("CNG.SYS"), "rdccng.sys"));
    CHECK(!strcmp(WkLibFileFor("xcng.sys"), "xcng.sys") && !strcmp(WkLibFileFor("usbd.sys"), "usbd.sys"));
    CHECK(WkLibFolders(WkLibFileFor("cng.sys"), own, drivers, system, list) == 1 && list[0] == own && list[1] == NULL);
    /* A folder not known is left out. */
    CHECK(WkLibFolders("usbd.sys", own, "", system, list) == 2 && list[0] == system && list[1] == own);
    CHECK(WkLibFolders("usbd.sys", "", drivers, NULL, list) == 1 && list[0] == drivers && list[1] == NULL);
    CHECK(WkLibFolders("hidclass.sys", "", drivers, system, list) == 0 && list[0] == NULL);

    memset(&world, 0, sizeof(world));
    world.List = &list2;
    (void)WkLibFolders("usbd.sys", own, drivers, system, list);

    /* Found in SYSTEM32\DRIVERS: read there, once, and said so. */
    a = WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL);
    CHECK(a && a->State == WK_LIB_READY && world.Reads == 1 && !strcmp(world.LastPath, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\usbd.sys"));
    CHECK(world.Logs == 2 && strstr(world.LastLog, "DllInitialize succeeded"));
    CHECK(WkLibLoadFrom(&list2, "USBD.SYS", list, 0, 1, &calls, NULL) == a && world.Reads == 1);

    /* RDCCNG.SYS, for an import of cng.sys, is read from WINWDM's folder;
     * one only in SYSTEM32\DRIVERS is not found. */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    (void)WkLibFolders(WkLibFileFor("cng.sys"), own, drivers, system, list);
    a = WkLibLoadFrom(&list2, WkLibFileFor("cng.sys"), list, 0, 1, &calls, NULL);
    CHECK(a && a->State == WK_LIB_READY && world.Reads == 1 && !strcmp(world.LastPath, "C:\\WINDOWS\\WINWDM\\rdccng.sys"));
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.MissingIn = "C:\\WINDOWS\\WINWDM";
    CHECK(!WkLibLoadFrom(&list2, "rdccng.sys", list, 0, 1, &calls, NULL));
    CHECK(world.Reads == 0 && list2 && list2->State == WK_LIB_ABSENT);
    /* Absent, so the import name is the fallback (the loader's next step). */
    CHECK(WkLibAliasAbsent(list2, "rdccng.sys") && !WkLibAliasAbsent(list2, "cng.sys"));
    world.MissingIn = NULL;
    world.Missing = "rdccng.sys";
    a = WkLibLoadFrom(&list2, "cng.sys", list, 0, 1, &calls, NULL);
    CHECK(a && a->State == WK_LIB_READY && !strcmp(world.LastPath, "C:\\WINDOWS\\WINWDM\\cng.sys"));
    /* Refused (structured exceptions), so not passed over. */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.Exceptions = "rdccng.sys";
    CHECK(!WkLibLoadFrom(&list2, "rdccng.sys", list, 0, 1, &calls, NULL));
    CHECK(list2 && list2->State == WK_LIB_REFUSED && !WkLibAliasAbsent(list2, "rdccng.sys"));
    CHECK(WkAliasFile("cng.sys") && !WkAliasFile("rdccng.sys") && !WkAliasFile("ks.sys") && !WkAliasFile("portcls.sys"));
    /* The pair has one provider: either name, by any case, finds the other,
     * and a library held under either (ready, loading or refused, not
     * absent) answers both, the rdc-prefixed file's first. */
    CHECK(!strcmp(WkAliasPartner("CNG.SYS"), "rdccng.sys") && !strcmp(WkAliasPartner("RdcCng.Sys"), "cng.sys"));
    CHECK(!WkAliasPartner("ks.sys") && !WkAliasPartner("rdccng.sy") && !WkAliasPartner("cng.sysx"));
    {
        WK_LIBRARY held[2];
        memset(held, 0, sizeof(held));
        strcpy(held[0].Name, "CNG.SYS");
        strcpy(held[1].Name, "rdccng.sys");
        held[0].Next = &held[1];
        CHECK(!WkLibAliasHeld(NULL, "cng.sys") && !WkLibAliasHeld(held, "usbd.sys"));
        held[0].State = WK_LIB_READY; held[1].State = WK_LIB_ABSENT;
        CHECK(!strcmp(WkLibAliasHeld(held, "rdccng.sys"), "cng.sys") && !strcmp(WkLibAliasHeld(held, "CNG.SYS"), "CNG.SYS"));
        held[0].State = WK_LIB_LOADING;
        CHECK(!strcmp(WkLibAliasHeld(held, "RDCCNG.SYS"), "cng.sys"));
        held[0].State = WK_LIB_ABSENT;
        CHECK(!WkLibAliasHeld(held, "rdccng.sys") && !WkLibAliasHeld(held, "cng.sys"));
        held[1].State = WK_LIB_REFUSED;
        CHECK(!strcmp(WkLibAliasHeld(held, "cng.sys"), "rdccng.sys"));
        held[0].State = WK_LIB_READY; held[1].State = WK_LIB_READY;
        CHECK(!strcmp(WkLibAliasHeld(held, "cng.sys"), "rdccng.sys") && !strcmp(WkLibAliasHeld(held, "rdccng.sys"), "rdccng.sys"));
    }
    (void)WkLibFolders("usbd.sys", own, drivers, system, list);

    /* Not in SYSTEM32\DRIVERS: SYSTEM's. */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.MissingIn = drivers;
    a = WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL);
    CHECK(a && a->State == WK_LIB_READY && world.Reads == 1 && !strcmp(world.LastPath, "C:\\WINDOWS\\SYSTEM\\usbd.sys"));

    /* In neither: WINWDM's own. */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.MissingIn = "C:\\WINDOWS\\SYSTEM";
    a = WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL);
    CHECK(a && a->State == WK_LIB_READY && !strcmp(world.LastPath, "C:\\WINDOWS\\WINWDM\\usbd.sys"));

    /* In none: all three looked in and the absence cached. */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.Missing = "usbd.sys";
    CHECK(!WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL));
    CHECK(list2 && list2->State == WK_LIB_ABSENT);
    CHECK(strstr(world.LastLog, "any of its folders") != NULL && !strcmp(world.LastPath, "C:\\WINDOWS\\WINWDM\\usbd.sys"));
    logs = world.Logs;
    CHECK(!WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL) && world.Logs == logs);

    /* Read in SYSTEM32\DRIVERS but refused (structured exceptions): not
     * passed over for SYSTEM's or WINWDM's (question 143's rule). */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.ExceptionsIn = drivers;
    CHECK(!WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL));
    CHECK(list2 && list2->State == WK_LIB_REFUSED);
    reads = world.Reads;
    CHECK(reads == 1 && world.Maps == 0 && world.Frees == 1 && strstr(world.LastLog, "structured exceptions"));
    CHECK(!WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL) && world.Reads == reads);

    /* Found in SYSTEM32\DRIVERS and not read whole (too large, a short
     * read): refused there, SYSTEM's and WINWDM's not read, kept refused. */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.ShortIn = drivers;
    CHECK(!WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL));
    CHECK(list2 && list2->State == WK_LIB_REFUSED);
    CHECK(world.Opened == 1 && world.Reads == 0 && strstr(world.LastLog, "not read whole") != NULL);
    CHECK(!strcmp(world.LastPath, "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\usbd.sys"));
    CHECK(!WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL) && world.Opened == 1);
    /* Absent in SYSTEM32\DRIVERS, not read whole in SYSTEM: refused there,
     * WINWDM's not read. */
    list2 = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list2;
    world.MissingIn = drivers;
    world.ShortIn = system;
    CHECK(!WkLibLoadFrom(&list2, "usbd.sys", list, 0, 1, &calls, NULL) && world.Opened == 1);
    CHECK(!strcmp(world.LastPath, "C:\\WINDOWS\\SYSTEM\\usbd.sys"));

    /* A folder whose path does not fit refuses the library, whichever
     * folder would have given it. */
    {
        char longFolder[WK_LIB_PATH_CHARS];
        const char *longList[WK_LIB_FOLDERS + 1];
        memset(longFolder, 'F', sizeof(longFolder) - 8);
        longFolder[sizeof(longFolder) - 8] = 0;
        list2 = NULL;
        memset(&world, 0, sizeof(world));
        world.List = &list2;
        (void)WkLibFolders("usbd.sys", longFolder, drivers, system, longList);
        CHECK(!WkLibLoadFrom(&list2, "usbd.sys", longList, 0, 1, &calls, NULL) && world.Reads == 0 && strstr(world.LastLog, "too long"));
    }
    /* No folder listed: not looked for, not recorded. */
    list2 = NULL;
    (void)WkLibFolders("hidclass.sys", "", drivers, system, list);
    CHECK(!WkLibLoadFrom(&list2, "hidclass.sys", list, 0, 1, &calls, NULL) && !list2 && strstr(world.LastLog, "folder is not known"));
    CHECK(world.Frees == world.Reads);
}

static LONG pendingOpen, pendingRead;
static unsigned bootCloses, bootLogs, serviceReads;

/* Record 0123's route: a registry of keys and values for WkLibKmdfRoute,
 * used while fakeOn is set; the strict model below otherwise. */
typedef struct { const char *Key, *Name; ULONG Type; const void *Data; ULONG Bytes; } FAKE_VALUE;
#define FAKE_KEYS 8
#define FAKE_VALUES 16
static struct {
    int On, Opens, Closes, Logs, Microsoft, PathNotFound;
    const char *Keys[FAKE_KEYS];
    FAKE_VALUE Values[FAKE_VALUES];
    char LastLog[256];
} fake;

static void fakeReset(void) { memset(&fake, 0, sizeof(fake)); fake.On = 1; }
static void fakeKey(const char *key) { unsigned i; for (i = 0; fake.Keys[i]; ++i) ; fake.Keys[i] = key; }
static void fakeValue(const char *key, const char *name, ULONG type, const void *data, ULONG bytes)
{
    unsigned i;
    for (i = 0; fake.Values[i].Key; ++i) ;
    fake.Values[i].Key = key; fake.Values[i].Name = name; fake.Values[i].Type = type;
    fake.Values[i].Data = data; fake.Values[i].Bytes = bytes;
}
static void fakeString(const char *key, const char *name, const char *text) { fakeValue(key, name, 1, text, (ULONG)strlen(text) + 1); }

static LONG fakeOpen(PCSTR name, WK_HKEY *key)
{
    unsigned i;
    if (!strcmp(name, "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1") ||
            !strcmp(name, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit")) {
        /* Microsoft's registration: present when fake.Microsoft, no pending marker. */
        *key = name[0] == 'S' && name[1] == 'y' ? 100 : 101;
        if (*key == 100 && !fake.Microsoft) return WK_ERROR_FILE_NOT_FOUND;
        ++fake.Opens;
        return WK_ERROR_SUCCESS;
    }
    for (i = 0; i < FAKE_KEYS && fake.Keys[i]; ++i)
        if (!strcmp(fake.Keys[i], name)) { *key = 200 + i; ++fake.Opens; return WK_ERROR_SUCCESS; }
    return fake.PathNotFound ? WK_ERROR_PATH_NOT_FOUND : WK_ERROR_FILE_NOT_FOUND;
}

static LONG fakeQuery(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    unsigned i;
    if (key == 101) return WK_ERROR_FILE_NOT_FOUND;            /* no KmdfPending */
    if (key == 100) {
        if (!strcmp(name, "Service")) {
            if (*bytes < sizeof("Wdf01000")) { *bytes = sizeof("Wdf01000"); return WK_ERROR_MORE_DATA; }
            *type = 1; *bytes = sizeof("Wdf01000"); memcpy(data, "Wdf01000", sizeof("Wdf01000"));
            return WK_ERROR_SUCCESS;
        }
        return WK_ERROR_FILE_NOT_FOUND;
    }
    CHECK(key >= 200 && key < 200 + FAKE_KEYS);
    for (i = 0; i < FAKE_VALUES && fake.Values[i].Key; ++i) {
        const FAKE_VALUE *v = &fake.Values[i];
        if (strcmp(v->Key, fake.Keys[key - 200]) || strcmp(v->Name, name)) continue;
        *type = v->Type;
        if (v->Bytes > *bytes) { *bytes = v->Bytes; return WK_ERROR_MORE_DATA; }
        memcpy(data, v->Data, v->Bytes);
        *bytes = v->Bytes;
        return WK_ERROR_SUCCESS;
    }
    return WK_ERROR_FILE_NOT_FOUND;
}

LONG WkPlatRegOpenKey(WK_HKEY root, PCSTR name, WK_HKEY *key)
{
    CHECK(root == WK_HKEY_LOCAL_MACHINE);
    if (fake.On) return fakeOpen(name, key);
    if (!strcmp(name, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit")) {
        *key = 1;
        return pendingOpen;
    }
    CHECK(!strcmp(name, "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1"));
    *key = 2;
    return WK_ERROR_SUCCESS;
}

LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    if (fake.On) return fakeQuery(key, name, type, data, bytes);
    if (key == 1) {
        CHECK(!strcmp(name, "KmdfPending"));
        return pendingRead;
    }
    CHECK(key == 2 && !strcmp(name, "Service") && *bytes == sizeof("Wdf01000"));
    ++serviceReads;
    *type = 1;
    memcpy(data, "Wdf01000", sizeof("Wdf01000"));
    return WK_ERROR_SUCCESS;
}

LONG WkPlatRegCloseKey(WK_HKEY key)
{
    if (fake.On) { ++fake.Closes; return WK_ERROR_SUCCESS; }
    CHECK(key == 1 || key == 2);
    ++bootCloses;
    return WK_ERROR_SUCCESS;
}

VOID WkPlatDebug(PCSTR message)
{
    if (fake.On) {
        if (!strncmp(message, "WINWDM loader: KMDF ", 20)) { ++fake.Logs; fake.LastLog[0] = 0; }
        strncat(fake.LastLog, message, sizeof(fake.LastLog) - strlen(fake.LastLog) - 1);
        return;
    }
    CHECK(!strcmp(message, "WINWDM loader: KMDF off: KmdfPending present or unreadable; run WKWDFX to recover\r\n"));
    ++bootLogs;
}

static void testKmdfPendingBoot(void)
{
    static const LONG presentOrUnreadable[] = { WK_ERROR_SUCCESS, WK_ERROR_MORE_DATA, 5 };
    unsigned i;
    for (i = 0; i < sizeof(presentOrUnreadable) / sizeof(presentOrUnreadable[0]); ++i) {
        pendingRead = presentOrUnreadable[i];
        CHECK(!WkLibKmdfBootRegistered());
        CHECK(serviceReads == 0 && bootLogs == i + 1 && bootCloses == i + 1);
    }
    pendingRead = WK_ERROR_FILE_NOT_FOUND;
    CHECK(WkLibKmdfBootRegistered() && serviceReads == 1 && bootCloses == 5 && bootLogs == 3);
    pendingOpen = WK_ERROR_FILE_NOT_FOUND;
    CHECK(WkLibKmdfBootRegistered() && serviceReads == 2 && bootCloses == 6 && bootLogs == 3);
    pendingOpen = 5;
    CHECK(!WkLibKmdfBootRegistered() && serviceReads == 2 && bootCloses == 6 && bootLogs == 4);
}

static void testKmdf(void)
{
    static const char imagePath[] = "C:\\KIT\\WKWDF\\" WK_KMDF_LIBRARY;
    static const char absoluteKey[] = "\\Registry\\Machine\\" WK_KMDF_SERVICE;
    static const struct {
        const char *missing, *wrongMachine;
        long entryStatus, expected;
        int maps, starts;
    } cases[] = {
        { WK_KMDF_LIBRARY, NULL, 0, 0xC0000034UL, 1, 1 },
        { NULL, WK_KMDF_LIBRARY, 0, 0xC000007BUL, 1, 1 },
        { NULL, NULL, 0xC000000DL, 0xC000000DL, 2, 2 },
        { NULL, NULL, 0, 0, 2, 2 }
    };
    WK_LIBRARY *list = NULL, *loader, *service;
    char folder[WK_LIB_PATH_CHARS];
    unsigned i, k;
    int forwarded;

    CHECK(!WkLibKmdfFolder(folder, "WINWDM\\"));
    CHECK(!WkLibKmdfFolder(folder, "C:KIT\\"));
    CHECK(WkLibKmdfFolder(folder, "C:\\KIT\\"));
    CHECK(!strcmp(folder, "C:\\KIT\\WKWDF\\"));
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        memset(&world, 0, sizeof(world));
        world.List = &list;
        world.Missing = cases[i].missing;
        world.WrongMachine = cases[i].wrongMachine;
        world.DriverStatus = cases[i].entryStatus;
        CHECK(!WkLibKmdfImage(&list, WK_KMDF_LOADER, folder, 0, 0, &calls, NULL));
        CHECK(!list && world.Reads == 0);
        loader = WkLibKmdfImage(&list, WK_KMDF_LOADER, folder, 0, 1, &calls, NULL);
        CHECK(loader && world.DriverStarts == 1 && world.Inits == 0);
        if (!loader) return;
        CHECK(!strcmp(world.LastPath, "C:\\KIT\\WKWDF\\wdfldr.sys"));
        for (k = 0; k < sizeof(wdfExports) / sizeof(wdfExports[0]) - 1; ++k)
            CHECK(WkLibExport(loader->Base, loader->Size, wdfExports[k], 0, 0, &forwarded) ==
                loader->Base + CODE + k * 4);
        CHECK(WkLibKmdfImage(&list, "WDFLDR.SYS", folder, 0, 1, &calls, NULL) == loader && world.Reads == 1);

        CHECK(WkLibKmdfService(&list, 0, 0, absoluteKey, folder, 1, 0, tImagePath, &calls, NULL) == 0xC00000BBUL);
        CHECK(WkLibKmdfService(&list, 1, 0, "System\\CurrentControlSet\\Services\\Other", folder, 1, 0,
            tImagePath, &calls, NULL) == 0xC00000BBUL);
        CHECK(WkLibKmdfService(&list, 1, 0, WK_KMDF_SERVICE "\\Other", folder, 1, 1,
            tImagePath, &calls, NULL) == 0xC00000BBUL);
        CHECK(WkLibKmdfService(&list, 1, 0, absoluteKey, folder, 0, 0, tImagePath, &calls, NULL) == 0xC00000BBUL);
        CHECK(world.PathQueries == 0 && world.Reads == 1);
        world.ImagePath = "C:\\KIT\\WKWDF\\..\\wdf01000.sys";
        CHECK(WkLibKmdfService(&list, 1, 0, absoluteKey, folder, 1, 0, tImagePath, &calls, NULL) == 0xC00000BBUL);
        world.ImagePath = "C:\\KIT\\WKWDF\\different.sys";
        CHECK(WkLibKmdfService(&list, 1, 0, WK_KMDF_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) == 0xC00000BBUL);
        world.PathStatus = 0xC0000034UL;
        CHECK(WkLibKmdfService(&list, 1, 0, absoluteKey, folder, 1, 0, tImagePath, &calls, NULL) == world.PathStatus);
        CHECK(world.PathQueries == 3 && world.Reads == 1);
        world.PathStatus = 0;
        world.ImagePath = i ? "\\??\\c:\\kit\\wkwdf\\WDF01000.SYS" : imagePath;
        CHECK(WkLibKmdfService(&list, 1, 0, absoluteKey, folder, 1, 0, tImagePath, &calls, NULL) == cases[i].expected);
        CHECK(!strcmp(world.LastPath, imagePath));
        CHECK(world.Maps == cases[i].maps && world.DriverStarts == cases[i].starts && world.Inits == 0);
        CHECK(world.Unmaps == 0 && world.Reads == world.Frees);
        service = WkLibFind(list, WK_KMDF_LIBRARY);
        CHECK(service && service->Status == cases[i].expected && !!service->Base == (cases[i].starts == 2));
        CHECK(WkLibKmdfService(&list, 1, 0, absoluteKey, folder, 1, 1, tImagePath, &calls, NULL) ==
            (long)(cases[i].expected ? 0xC0000034UL : 0xC0000010UL));
        CHECK(WkLibKmdfService(&list, 1, 0, WK_KMDF_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) ==
            (cases[i].expected ? cases[i].expected : (long)0xC000010EUL));
        CHECK(world.PathQueries == 4 && world.DriverStarts == cases[i].starts && world.Unmaps == 0);
        while (list) {
            WK_LIBRARY *next = list->Next;
            free(list->Base);
            free(list);
            list = next;
        }
    }
}

/* ------------------------------------------------ record 0123: own route */

#define KIT_KEY "System\\CurrentControlSet\\Control\\WkWdf"
#define BUILD_KEY KIT_KEY "\\Builds\\OWN1"

static unsigned char ownSums[2][32];
static ULONG ownSizes[2];

/* The complete own route: Route, ActiveBuild and the build's four values. */
static void fakeOwn(const char *route, const char *build)
{
    fakeReset();
    fakeKey(KIT_KEY);
    fakeKey(BUILD_KEY);
    if (route) fakeString(KIT_KEY, "Route", route);
    if (build) fakeString(KIT_KEY, "ActiveBuild", build);
    ownSizes[0] = 0x9000; ownSizes[1] = 0x61C00;
    memset(ownSums[0], 0x11, 32); memset(ownSums[1], 0x22, 32);
    fakeValue(BUILD_KEY, "WdfLdrSize", 4, &ownSizes[0], 4);
    fakeValue(BUILD_KEY, "WdfLdrSha256", 3, ownSums[0], 32);
    fakeValue(BUILD_KEY, "Wdf01000Size", 4, &ownSizes[1], 4);
    fakeValue(BUILD_KEY, "Wdf01000Sha256", 3, ownSums[1], 32);
}

static void testKmdfBuildNames(void)
{
    char longest[33], over[34];
    memset(longest, 'b', 32); longest[32] = 0;
    memset(over, 'b', 33); over[33] = 0;
    CHECK(WkLibKmdfBuildName("OWN1"));
    CHECK(WkLibKmdfBuildName("1.11.7600.0"));
    CHECK(WkLibKmdfBuildName("a_b-c.d"));
    CHECK(WkLibKmdfBuildName(longest));
    CHECK(!WkLibKmdfBuildName(over));
    CHECK(!WkLibKmdfBuildName(""));
    CHECK(!WkLibKmdfBuildName("."));
    CHECK(!WkLibKmdfBuildName(".."));
    CHECK(!WkLibKmdfBuildName(".hidden"));
    CHECK(!WkLibKmdfBuildName("-x"));
    CHECK(!WkLibKmdfBuildName("a\\b"));
    CHECK(!WkLibKmdfBuildName("a/b"));
    CHECK(!WkLibKmdfBuildName("a b"));
    CHECK(!WkLibKmdfBuildName("a:b"));
    CHECK(!WkLibKmdfBuildName("\x81"));
    CHECK(!WkLibKmdfBuildName("b."));
    CHECK(!WkLibKmdfBuildName("1.11."));
    CHECK(WkLibKmdfBuildName("b.1"));
}

static void testKmdfOwnFolder(void)
{
    char out[WK_LIB_PATH_CHARS], kit[WK_LIB_PATH_CHARS];
    CHECK(WkLibKmdfOwnFolder(out, "C:\\WINDOWS\\WINWDM\\", "OWN1") && !strcmp(out, "C:\\WINDOWS\\WINWDM\\KMDF\\OWN1\\"));
    CHECK(WkLibKmdfOwnFolder(out, "D:\\KIT", "b.2") && !strcmp(out, "D:\\KIT\\KMDF\\b.2\\"));
    CHECK(!WkLibKmdfOwnFolder(out, "C:\\KIT\\", ".."));
    CHECK(!WkLibKmdfOwnFolder(out, "C:\\KIT\\", ""));
    CHECK(!WkLibKmdfOwnFolder(out, "KIT\\", "OWN1"));
    CHECK(!WkLibKmdfOwnFolder(out, "C:KIT\\", "OWN1"));
    CHECK(!WkLibKmdfOwnFolder(out, "", "OWN1"));
    /* The folder and the longer image name must fit the path. */
    memset(kit, 'K', sizeof(kit));
    kit[0] = 'C'; kit[1] = ':'; kit[2] = '\\';
    kit[WK_LIB_PATH_CHARS - (unsigned)sizeof("KMDF\\OWN1\\") - (unsigned)sizeof(WK_KMDF_LIBRARY)] = 0;
    CHECK(WkLibKmdfOwnFolder(out, kit, "OWN1"));
    kit[strlen(kit)] = 'K';
    kit[WK_LIB_PATH_CHARS - (unsigned)sizeof("KMDF\\OWN1\\") - (unsigned)sizeof(WK_KMDF_LIBRARY) + 1] = 0;
    CHECK(!WkLibKmdfOwnFolder(out, kit, "OWN1"));
}

static void testKmdfRoute(void)
{
    static const ULONG zero = 0, huge = WK_LIB_FILE_LIMIT + 1, dword = 0x9000;
    static const unsigned char shortSum[31] = { 0 };
    char longBuild[40];
    WK_KMDF_OWN own;

    /* No kit key: the route as before the value, Microsoft's when registered. */
    fakeReset();
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && !own.Build[0]);
    fakeReset();
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_MICROSOFT);
    fakeReset();
    fake.Microsoft = 1;
    fake.PathNotFound = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_MICROSOFT && fake.Closes == fake.Opens);
    /* A kit key with no Route value: the same. */
    fakeOwn(NULL, "OWN1");
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF);
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_MICROSOFT);
    /* Route microsoft: Microsoft's registration still required. */
    fakeOwn("microsoft", "OWN1");
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF);
    fakeOwn("MicroSoft", "OWN1");
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_MICROSOFT && fake.Closes == fake.Opens);
    /* Route own: the active build and its metadata, read exactly. */
    fakeOwn("own", "OWN1");
    fake.Microsoft = 1;
    memset(&own, 0x5A, sizeof(own));
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OWN);
    CHECK(!strcmp(own.Build, "OWN1") && own.Size[0] == 0x9000 && own.Size[1] == 0x61C00);
    CHECK(!memcmp(own.Sha256[0], ownSums[0], 32) && !memcmp(own.Sha256[1], ownSums[1], 32));
    CHECK(fake.Closes == fake.Opens && fake.Logs == 0);
    fakeOwn("OWN", "OWN1");
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OWN);
    /* A route that cannot be served turns KMDF off, never to Microsoft's pair. */
    fakeOwn("other", "OWN1");
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && strstr(fake.LastLog, "Route is not own or microsoft"));
    CHECK(fake.Closes == fake.Opens);
    fakeOwn("ownership", "OWN1");
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF);
    fakeReset();
    fakeKey(KIT_KEY);
    fakeValue(KIT_KEY, "Route", 4, &dword, 4);
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && fake.Closes == fake.Opens);
    fakeReset();
    fakeKey(KIT_KEY);
    fakeValue(KIT_KEY, "Route", 1, "own", 3);                  /* not ended in its data */
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF);
    fakeReset();
    fakeKey(KIT_KEY);
    fakeValue(KIT_KEY, "Route", 1, "own\0x", 6);               /* a terminator before its end */
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF);
    /* The active build: missing, invalid, too long. */
    fakeOwn("own", NULL);
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && !own.Build[0] && strstr(fake.LastLog, "no valid ActiveBuild"));
    CHECK(fake.Closes == fake.Opens);
    fakeOwn("own", "..");
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && !own.Build[0] && fake.Closes == fake.Opens);
    fakeOwn("own", "a\\b");
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF);
    fakeOwn("own", "OWN1.");
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && !own.Build[0]);
    memset(longBuild, 'b', 33); longBuild[33] = 0;
    fakeOwn("own", longBuild);
    fake.Microsoft = 1;
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && fake.Closes == fake.Opens);
    /* A build with no metadata key: off, never Microsoft's pair, no build left. */
    fakeOwn("own", "OWN2");
    fake.Microsoft = 1;
    memset(&own, 0x5A, sizeof(own));
    CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && strstr(fake.LastLog, "no metadata for the active build OWN2"));
    CHECK(!own.Build[0] && !own.Size[0] && !own.Size[1] && fake.Closes == fake.Opens);
    /* Each metadata value missing or malformed. */
    {
        static const char *const names[] = { "WdfLdrSize", "WdfLdrSha256", "Wdf01000Size", "Wdf01000Sha256" };
        static const unsigned char longSum[33] = { 0 };
        static const ULONG wide[2] = { 0x9000, 0 };
        unsigned i, form;
        for (i = 0; i < 4; ++i)
            for (form = 0; form < 6; ++form) {
                FAKE_VALUE *v;
                unsigned k;
                fakeOwn("own", "OWN1");
                fake.Microsoft = 1;
                for (k = 0; fake.Values[k].Key; ++k) if (!strcmp(fake.Values[k].Name, names[i])) break;
                v = &fake.Values[k];
                if (form == 0) v->Name = "Absent";
                else if (form == 1) v->Type = v->Type == 4 ? 3 : 4;
                else if (form == 2) { if (i % 2) { v->Data = shortSum; v->Bytes = 31; } else v->Data = &zero; }
                else if (form == 3) { if (i % 2) { v->Type = 1; } else v->Data = &huge; }
                else if (form == 4) { if (i % 2) { v->Data = longSum; v->Bytes = 33; } else { v->Data = wide; v->Bytes = 8; } }
                else v->Bytes = 0;
                memset(&own, 0x5A, sizeof(own));
                CHECK(WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF && strstr(fake.LastLog, "metadata is missing or malformed"));
                CHECK(fake.Closes == fake.Opens && !own.Build[0] && !own.Size[0] && !own.Size[1]);
            }
    }
    memset(&fake, 0, sizeof(fake));
}

/* The verify hook: an own pair's image is mapped only when its bytes are the
 * active build's; refused before its entry point, its exceptions or its
 * mapping are looked at, and its bytes freed. */
static WK_KMDF_OWN verifyOwn;
static int verifyCalls;
static long tVerify(void *c, const char *name, const unsigned char *bytes, unsigned long size)
{
    (void)c;
    ++verifyCalls;
    return WkLibKmdfVerify(&verifyOwn, name, bytes, size);
}
static const WK_LIB_CALLS verifyCallsTable = { tAllocate, tRead, tFree, tExceptions, tMap, tUnmap, tInitialize, tLog,
    tStartDriver, tVerify };

static void freeList(WK_LIBRARY **list)
{
    while (*list) {
        WK_LIBRARY *next = (*list)->Next;
        free((*list)->Base);
        free(*list);
        *list = next;
    }
}

static void testKmdfVerify(void)
{
    const char *folder = "C:\\KIT\\KMDF\\OWN1\\";
    WK_LIBRARY *list = NULL, *loader;
    unsigned char *image;
    unsigned long size;
    int found;
    unsigned form;

    /* The two images as tRead gives them, for the build's record. */
    memset(&world, 0, sizeof(world));
    image = tRead(NULL, "C:\\KIT\\KMDF\\OWN1\\wdfldr.sys", WK_LIB_FILE_LIMIT, &size, &found);
    strcpy(verifyOwn.Build, "OWN1");
    verifyOwn.Size[WK_KMDF_OWN_LOADER] = size;
    WkSha256(image, size, verifyOwn.Sha256[WK_KMDF_OWN_LOADER]);
    free(image);
    image = tRead(NULL, "C:\\KIT\\KMDF\\OWN1\\wdf01000.sys", WK_LIB_FILE_LIMIT, &size, &found);
    verifyOwn.Size[WK_KMDF_OWN_LIBRARY] = size;
    WkSha256(image, size, verifyOwn.Sha256[WK_KMDF_OWN_LIBRARY]);
    CHECK(WkLibKmdfVerify(&verifyOwn, "WDF01000.SYS", image, size) == 0);
    CHECK(WkLibKmdfVerify(&verifyOwn, "wdfldr.sys", image, size - 1) == (long)0xC0000428UL);
    CHECK(WkLibKmdfVerify(&verifyOwn, "other.sys", image, size) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfVerify(&verifyOwn, "wdf01000.sys", image, size - 1) == (long)0xC0000428UL);
    image[size - 1] ^= 1;
    CHECK(WkLibKmdfVerify(&verifyOwn, "wdf01000.sys", image, size) == (long)0xC0000428UL);
    free(image);
    {
        WK_KMDF_OWN none = verifyOwn;
        none.Build[0] = 0;
        image = tRead(NULL, "C:\\KIT\\KMDF\\OWN1\\wdf01000.sys", WK_LIB_FILE_LIMIT, &size, &found);
        CHECK(WkLibKmdfVerify(&none, "wdf01000.sys", image, size) == (long)0xC0000428UL);
        free(image);
    }

    /* The pair loaded through the own service with the record matching. */
    memset(&world, 0, sizeof(world));
    world.List = &list;
    verifyCalls = 0;
    loader = WkLibKmdfImage(&list, WK_KMDF_LOADER, folder, 0, 1, &verifyCallsTable, NULL);
    CHECK(loader && verifyCalls == 1 && world.Maps == 1 && world.DriverStarts == 1);
    CHECK(WkLibKmdfService(&list, 1, 1, "\\Registry\\Machine\\" WK_KMDF_OWN_SERVICE, folder, 1, 0,
        tImagePath, &verifyCallsTable, NULL) == 0);
    CHECK(verifyCalls == 2 && world.Maps == 2 && world.PathQueries == 0 && world.Reads == world.Frees);
    CHECK(!strcmp(world.LastPath, "C:\\KIT\\KMDF\\OWN1\\wdf01000.sys"));
    freeList(&list);

    /* A size and a hash that are not the record's: refused before mapping. */
    for (form = 0; form < 2; ++form) {
        WK_LIBRARY *service;
        memset(&world, 0, sizeof(world));
        world.List = &list;
        verifyCalls = 0;
        if (form == 0) --verifyOwn.Size[WK_KMDF_OWN_LIBRARY];
        else verifyOwn.Sha256[WK_KMDF_OWN_LIBRARY][7] ^= 0x40;
        CHECK(WkLibKmdfImage(&list, WK_KMDF_LOADER, folder, 0, 1, &verifyCallsTable, NULL) != NULL);
        CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 1, 0, tImagePath, &verifyCallsTable, NULL) ==
            (long)0xC0000428UL);
        CHECK(verifyCalls == 2 && world.Maps == 1 && world.DriverStarts == 1 && world.Reads == world.Frees);
        CHECK(strstr(world.LastLog, "its size or SHA-256 is not the active build's: refused") != NULL);
        service = WkLibFind(list, WK_KMDF_LIBRARY);
        CHECK(service && service->State == WK_LIB_REFUSED && !service->Base && service->Status == (long)0xC0000428UL);
        /* Kept for the boot: asked again, the same status and no second read. */
        CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 1, 0, tImagePath, &verifyCallsTable, NULL) ==
            (long)0xC0000428UL && verifyCalls == 2 && world.Reads == 2);
        if (form == 0) ++verifyOwn.Size[WK_KMDF_OWN_LIBRARY];
        else verifyOwn.Sha256[WK_KMDF_OWN_LIBRARY][7] ^= 0x40;
        freeList(&list);
    }
    /* The loader itself refused: its importer gets no library. */
    memset(&world, 0, sizeof(world));
    world.List = &list;
    verifyOwn.Sha256[WK_KMDF_OWN_LOADER][0] ^= 1;
    CHECK(!WkLibKmdfImage(&list, WK_KMDF_LOADER, folder, 0, 1, &verifyCallsTable, NULL) && world.Maps == 0 &&
        world.DriverStarts == 0 && world.Reads == world.Frees);
    verifyOwn.Sha256[WK_KMDF_OWN_LOADER][0] ^= 1;
    freeList(&list);
    /* A library that is not a driver image is not verified. */
    memset(&world, 0, sizeof(world));
    world.List = &list;
    verifyCalls = 0;
    CHECK(WkLibLoad(&list, "hidclass.sys", "C:\\WINDOWS\\WINWDM\\", 0, 1, &verifyCallsTable, NULL) && verifyCalls == 0);
    freeList(&list);
}

/* One route per boot: the own route serves only WkWdf01000, from the build's
 * folder, never through an ImagePath; Microsoft's route never serves it. */
static void testKmdfOwnService(void)
{
    const char *folder = "C:\\KIT\\KMDF\\OWN1\\";
    WK_LIBRARY *list = NULL;
    memset(&world, 0, sizeof(world));
    world.List = &list;
    world.ImagePath = "C:\\KIT\\KMDF\\OWN1\\" WK_KMDF_LIBRARY;
    CHECK(WkLibKmdfImage(&list, WK_KMDF_LOADER, folder, 0, 1, &calls, NULL) != NULL);
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, "\\Registry\\Machine\\" WK_KMDF_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) ==
        (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 0, WK_KMDF_OWN_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE "x", folder, 1, 0, tImagePath, &calls, NULL) ==
        (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, "\\Registry\\Machine\\" WK_KMDF_OWN_SERVICE "x", folder, 1, 0, tImagePath, &calls,
        NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, "\\Registry\\Machine\\" WK_KMDF_OWN_SERVICE "\\", folder, 1, 0, tImagePath, &calls,
        NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, "WkWdf01000", folder, 1, 0, tImagePath, &calls, NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, "System\\ControlSet001\\Services\\WkWdf01000", folder, 1, 0, tImagePath, &calls,
        NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 0, 1, WK_KMDF_OWN_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 0, 0, tImagePath, &calls, NULL) == (long)0xC00000BBUL);
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 1, 1, tImagePath, &calls, NULL) == (long)0xC0000034UL);
    CHECK(world.Maps == 1 && world.PathQueries == 0);
    CHECK(WkLibKmdfService(&list, 1, 1, "\\REGISTRY\\MACHINE\\system\\currentcontrolset\\services\\wkwdf01000", folder, 1, 0,
        tImagePath, &calls, NULL) == 0);
    CHECK(world.Maps == 2 && world.DriverStarts == 2 && world.PathQueries == 0);
    CHECK(!strcmp(world.LastPath, "C:\\KIT\\KMDF\\OWN1\\wdf01000.sys"));
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) == (long)0xC000010EUL);
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 1, 1, tImagePath, &calls, NULL) == (long)0xC0000010UL);
    freeList(&list);
    /* A failed DriverEntry of the own library is kept, not retried. */
    memset(&world, 0, sizeof(world));
    world.List = &list;
    world.DriverStatus = (long)0xC000000DL;
    CHECK(WkLibKmdfImage(&list, WK_KMDF_LOADER, folder, 0, 1, &calls, NULL) != NULL);
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) == (long)0xC000000DL);
    CHECK(WkLibKmdfService(&list, 1, 1, WK_KMDF_OWN_SERVICE, folder, 1, 0, tImagePath, &calls, NULL) == (long)0xC000000DL);
    CHECK(world.DriverStarts == 2 && world.Maps == 2);
    freeList(&list);
}

int main(void)
{
    testExports();
    testBootLevels();
    testNames();
    testFolder();
    testLoad();
    testSystemFolders();
    testKmdf();
    testKmdfPendingBoot();
    testKmdfBuildNames();
    testKmdfOwnFolder();
    testKmdfRoute();
    testKmdfVerify();
    testKmdfOwnService();
    if (failures) { printf("FAIL: %d of %d library checks\n", failures, checks); return 1; }
    printf("PASS: %d library checks: names taken as file names, WINWDM's folder from StaticVxD or the Windows folder,\n"
        "exports by name and ordinal, the Windows 95 boot handoff, bad tables and forwarders refused, a library loaded once and\n"
        "shared, refusals kept (not found, structured exceptions, not an image, names unlinked, DllInitialize failed\n"
        "or forwarded, path too long), cycles of one and of two libraries, the depth limit, no memory for a record,\n"
        "none loaded where loading is not allowed; usbd.sys from SYSTEM32\\DRIVERS, SYSTEM, then WINWDM's folder, one\n"
        "read but refused not passed over; every file read freed.\n"
        "KMDF: DriverEntry once, WDF exports, service and ImagePath checks, missing files, wrong machine,\n"
        "failed DriverEntry, and session residency after ZwUnloadDriver.\n"
        "Own route (record 0123): the route read once (absent, microsoft, own, refused forms), the active build and its\n"
        "metadata, the build's folder, the size and SHA-256 checked before mapping, only WkWdf01000 served.\n", checks);
    return 0;
}
