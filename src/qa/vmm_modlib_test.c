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
    long InitStatus;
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
static long tMap(void *c, const unsigned char *bytes, unsigned long size, unsigned depth,
    unsigned char **base, unsigned long *mapped, unsigned long *pages, unsigned long *missing)
{
    char path[WK_LIB_PATH_CHARS];
    ++world.Maps;
    world.LastDepth = depth;
    strcpy(path, world.LastPath);
    if (named(path, world.Bad)) return (long)0xC000007BL;   /* STATUS_INVALID_IMAGE_FORMAT */
    *missing = named(path, world.Unlinked) ? 2 : 0;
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
static const WK_LIB_CALLS calls = { tAllocate, tRead, tFree, tExceptions, tMap, tUnmap, tInitialize, tLog };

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

int main(void)
{
    testExports();
    testBootLevels();
    testNames();
    testFolder();
    testLoad();
    testSystemFolders();
    if (failures) { printf("FAIL: %d of %d library checks\n", failures, checks); return 1; }
    printf("PASS: %d library checks: names taken as file names, WINWDM's folder from StaticVxD or the Windows folder,\n"
        "exports by name and ordinal, the Windows 95 boot handoff, bad tables and forwarders refused, a library loaded once and\n"
        "shared, refusals kept (not found, structured exceptions, not an image, names unlinked, DllInitialize failed\n"
        "or forwarded, path too long), cycles of one and of two libraries, the depth limit, no memory for a record,\n"
        "none loaded where loading is not allowed; usbd.sys from SYSTEM32\\DRIVERS, SYSTEM, then WINWDM's folder, one\n"
        "read but refused not passed over; every file read freed.\n", checks);
    return 0;
}
