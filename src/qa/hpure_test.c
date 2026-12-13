/* Host test of the driver host's pieces that touch nothing of the system
 * (src/host/hpure.h), and of the module hook both backends' import lookups
 * share (src/kernel/wdmmodhook.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/hpure.h"
#include "../kernel/wdmmodhook.h"
#include "../include/wkdevcap.h"

static int failures, checks;
#define CHECK(c) do { __atomic_add_fetch(&checks, 1, __ATOMIC_RELAXED); if (!(c)) { __atomic_add_fetch(&failures, 1, __ATOMIC_RELAXED); printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#include "hpure_io_tests.h"

static void testPreviousModeOffset(void)
{
    static const unsigned char getters[][14] = {
        { 0xa1, 0x24, 0xf1, 0xdf, 0xff, 0x0f, 0xb6, 0x80, 0xd4, 1, 0, 0, 0xc3 },
        { 0xa1, 0x24, 0xf1, 0xdf, 0xff, 0x0f, 0xb6, 0x80, 0xa8, 1, 0, 0, 0xc3 },
        { 0xa1, 0x24, 0xf1, 0xdf, 0xff, 0x0f, 0xb6, 0x80, 0x37, 1, 0, 0, 0xc3 },
        { 0xa1, 0x24, 0xf1, 0xdf, 0xff, 0x0f, 0xb6, 0x80, 0x37, 1, 0, 0, 0xc3 },
        { 0x64, 0xa1, 0x24, 1, 0, 0, 0x0f, 0xb6, 0x80, 0xd4, 1, 0, 0, 0xc3 },
        { 0x64, 0xa1, 0x24, 1, 0, 0, 0x0f, 0xb6, 0x80, 0xa8, 1, 0, 0, 0xc3 },
        { 0x64, 0xa1, 0x24, 1, 0, 0, 0x0f, 0xb6, 0x80, 0x37, 1, 0, 0, 0xc3 },
        { 0x64, 0xa1, 0x24, 1, 0, 0, 0x0f, 0xb6, 0x80, 0x37, 1, 0, 0, 0xc3 }
    };
    static const unsigned offsets[] = { 0x1d4, 0x1a8, 0x137, 0x137, 0x1d4, 0x1a8, 0x137, 0x137 };
    unsigned char bad[14];
    unsigned i, k;

    CHECK(!WhPreviousModeOffset(NULL, sizeof(bad)));
    for (k = 0; k < sizeof(offsets) / sizeof(offsets[0]); ++k) {
        unsigned length = k < 4 ? 13 : 14, disp = length - 5;
        CHECK(WhPreviousModeOffset(getters[k], length) == offsets[k]);
        for (i = 0; i < length; ++i) CHECK(!WhPreviousModeOffset(getters[k], i));
        memcpy(bad, getters[k], length);
        for (i = 0; i < disp; ++i) {
            bad[i] ^= 1;
            CHECK(!WhPreviousModeOffset(bad, length));
            bad[i] ^= 1;
        }
        bad[length - 1] = 0x90;
        CHECK(!WhPreviousModeOffset(bad, length));
        bad[length - 1] = 0xc3;
        memset(bad + disp, 0, 4);
        CHECK(!WhPreviousModeOffset(bad, length));
        bad[disp] = 0xff;
        bad[disp + 1] = 3;
        CHECK(WhPreviousModeOffset(bad, length) == 0x3ff);
        bad[disp] = 0;
        bad[disp + 1] = 4;
        CHECK(!WhPreviousModeOffset(bad, length));
        bad[disp + 3] = 0x80;
        CHECK(!WhPreviousModeOffset(bad, length));
    }
}

static void testSeExports(void)
{
    static const unsigned sidOffsets[] = {
        0x104, 0x108, 0x10c, 0x128, 0x12c, 0x170, 0x174, 0x178, 0x17c, 0x180, 0x184, 0x188
    };
    static const unsigned luidOffsets[] = {
        0x110, 0x118, 0x120, 0x130, 0x138, 0x140, 0x148, 0x150, 0x158, 0x160, 0x168
    };
    static const unsigned char sidValues[][12] = {
        { 1, 1, 0, 0, 0, 0, 0, 5, 11 }, { 1, 1, 0, 0, 0, 0, 0, 5, 12 },
        { 1, 1, 0, 0, 0, 0, 0, 5, 7 },  { 1, 1, 0, 0, 0, 0, 0, 5, 19 },
        { 1, 1, 0, 0, 0, 0, 0, 5, 20 }, { 1, 1, 0, 0, 0, 0, 0, 5, 17 },
        { 1, 1, 0, 0, 0, 0, 0, 16, 0, 0 },    { 1, 1, 0, 0, 0, 0, 0, 16, 0, 0x10 },
        { 1, 1, 0, 0, 0, 0, 0, 16, 0, 0x20 }, { 1, 1, 0, 0, 0, 0, 0, 16, 0, 0x30 },
        { 1, 1, 0, 0, 0, 0, 0, 16, 0, 0x40 }, { 1, 1, 0, 0, 0, 0, 0, 3, 4 }
    };
    static const unsigned char allPackages[16] = { 1, 2, 0, 0, 0, 0, 0, 15, 2, 0, 0, 0, 1 };
    static const unsigned char userDrivers[32] = { 1, 6, 0, 0, 0, 0, 0, 5, 84 };
    unsigned char source[0x198];
    unsigned int block[0x198 / 4];
    unsigned i;

    CHECK(WH_SE_EXPORTS_WIN7_BYTES == 0x18c && WH_SE_EXPORTS_BYTES == 0x194);
    for (i = 0; i < sizeof(source); ++i) source[i] = (unsigned char)(i * 17 + 3);
    memset(block, 0xcc, sizeof(block));
    WhBuildSeExports(block, source, 0x104);
    CHECK(!memcmp(block, source, 0x104));
    CHECK(block[0x194 / 4] == 0xcccccccc);
    for (i = 0; i < sizeof(sidOffsets) / sizeof(sidOffsets[0]); ++i) {
        CHECK(block[sidOffsets[i] / 4] == (unsigned int)(size_t)&WhSeExportsSids[i]);
        CHECK(!memcmp(&WhSeExportsSids[i], sidValues[i], sizeof(sidValues[i])));
    }
    for (i = 0; i < sizeof(luidOffsets) / sizeof(luidOffsets[0]); ++i) {
        CHECK(block[luidOffsets[i] / 4] == 25 + i);
        CHECK(block[luidOffsets[i] / 4 + 1] == 0);
    }
    CHECK(block[0x18c / 4] == (unsigned int)(size_t)&WhSeAllAppPackagesSid);
    CHECK(!memcmp(&WhSeAllAppPackagesSid, allPackages, sizeof(allPackages)));
    CHECK(block[0x190 / 4] == (unsigned int)(size_t)&WhSeUserModeDriversSid);
    CHECK(!memcmp(&WhSeUserModeDriversSid, userDrivers, sizeof(userDrivers)));

    WhBuildSeExports(block, source, 0x100);
    CHECK(!memcmp(block, source, 0x100) && !block[0x100 / 4]);
    WhBuildSeExports(block, source, sizeof(source));
    CHECK(!memcmp(block, source, 0x104) && block[0x110 / 4] == 25);
}

static void testSetSecurityIrql(void)
{
    CHECK(WhSetSecurityIrqlAllowed(0, 1)); /* PASSIVE_LEVEL */
    CHECK(WhSetSecurityIrqlAllowed(1, 1)); /* APC_LEVEL */
    CHECK(!WhSetSecurityIrqlAllowed(2, 1));
    CHECK(!WhSetSecurityIrqlAllowed(31, 1));
}

static int number(const char *text, unsigned long *value)
{
    unsigned short wide[64];
    unsigned long n = 0;
    while (text[n]) { wide[n] = (unsigned char)text[n]; ++n; }
    return WhInterfaceNumber(wide, n, value);
}

/* Threads of the host's own, as a system would run them: each a flag that
 * is set while it runs, and what was done, in order. */
typedef struct { int Running, Referenced, HandleOpen; } FAKE;
static FAKE threads[2];
static char done[128];
static int refuse;
static void note(const char *s) { strcat(done, s); }
static long reference(void *context, void *handle, void **object)
{
    FAKE *t = handle;
    (void)context;
    note("r");
    if (refuse) return -1;
    ++t->Referenced;
    *object = t;
    return 0;
}
static void tell(void *context) { (void)context; note("t"); }
/* A wait returns when the thread has ended, which needs it told first. */
static void waitObject(void *context, void *object)
{
    FAKE *t = object;
    (void)context;
    CHECK(done[strlen(done) - 1] == 't' && t->Referenced);
    note("o");
    t->Running = 0;
    --t->Referenced;
}
static void waitHandle(void *context, void *handle)
{
    FAKE *t = handle;
    (void)context;
    CHECK(done[strlen(done) - 1] == 't' && t->HandleOpen);
    note("h");
    t->Running = 0;
}
static void closeHandle(void *context, void *handle) { FAKE *t = handle; (void)context; note("c"); t->HandleOpen = 0; }
static const WH_OWN_THREAD_OPS ops = { NULL, reference, tell, waitObject, waitHandle, closeHandle };
static FAKE *start(int n) { threads[n].Running = threads[n].HandleOpen = 1; threads[n].Referenced = 0; return &threads[n]; }

static void ownThreads(void)
{
    WH_OWN_THREAD a, b;
    /* The reference refused: the handle is kept, and the end waited for by
     * it before it is closed; then a later step fails with a thread that was
     * referenced. Neither runs when the host would go. */
    refuse = 1;
    done[0] = 0;
    CHECK(WhOwnThreadTake(&ops, &a, start(0)) < 0 && a.Handle == &threads[0] && !a.Object && threads[0].HandleOpen);
    WhOwnThreadEnd(&ops, &a);
    CHECK(!strcmp(done, "rthc") && !threads[0].Running && !threads[0].HandleOpen);
    refuse = 0;
    done[0] = 0;
    CHECK(WhOwnThreadTake(&ops, &b, start(1)) == 0 && b.Object == &threads[1] && !b.Handle && !threads[1].HandleOpen);
    WhOwnThreadEnd(&ops, &b);
    CHECK(!strcmp(done, "rcto") && !threads[1].Running && !threads[1].Referenced);
    /* Ended twice: nothing more. */
    WhOwnThreadEnd(&ops, &a);
    WhOwnThreadEnd(&ops, &b);
    CHECK(!strcmp(done, "rcto"));
}

/* Module names compared as the two lookups compare them, case aside. */
static int sameName(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

static int ndisExport;
static void *ndisLookup(const char *name) { return !strcmp(name, "NdisMRegisterMiniport") ? (void *)&ndisExport : NULL; }
static void *otherLookup(const char *name) { (void)name; return (void *)&failures; }

/* The resolution vxd_loader.c and hexport.c make: a module in the table by
 * its lookup alone; any other by what follows (here a stand-in for the
 * system's module, which gives every name). */
static void *resolve(const WK_MODULE_HOOK *table, const char *module, const char *name)
{
    static int systemExport;
    const WK_MODULE_HOOK *hook = WkModuleHookFind(table, module, sameName);
    if (hook) return hook->Lookup(name);
    return (void *)&systemExport;
}

/* The NT host's linker (hload.c, link) as a model: the kernel, the HAL, the
 * class modules and a module of the host's table take their names from
 * WhResolveImport (here resolve, whose stand-in for the kernel and the HAL is
 * the system's export); any other module is the system's loaded module, or is
 * missing when there is none. systemHas says whether the system's module of
 * that name is there and gives every name. The model, not hload.c, is what
 * runs here: link needs the DDK. */
static void *linkImport(const WK_MODULE_HOOK *table, const char *dll, const char *name, int systemHas)
{
    static int systemModuleExport;
    int virtualModule = sameName(dll, "ntoskrnl.exe") || sameName(dll, "hal.dll") ||
                        WkModuleHookFind(table, dll, sameName) != NULL;
    if (virtualModule) return resolve(table, dll, name);
    return systemHas ? (void *)&systemModuleExport : NULL;
}

/* The count both lookups test before they ask a table. */
static const WK_MODULE_HOOK countNone[] = { { NULL, NULL } };
static const WK_MODULE_HOOK countTwo[] = { { "a.sys", otherLookup }, { "b.sys", otherLookup }, { NULL, NULL } };

static void moduleHooks(void)
{
    static const WK_MODULE_HOOK empty[] = { { NULL, NULL } };
    static const WK_MODULE_HOOK filled[] = { { "ndis.sys", ndisLookup }, { "ndis.sys", otherLookup }, { NULL, NULL } };
    CHECK(WK_MODULE_HOOKS(countNone) == 0 && WK_MODULE_HOOKS(countTwo) == 2);
    /* The tables as both lookups have them now: nothing found, every module
     * resolved as before. */
    CHECK(!WkModuleHookFind(empty, "ndis.sys", sameName) && !WkModuleHookFind(empty, "ntoskrnl.exe", sameName));
    CHECK(resolve(empty, "NDIS.SYS", "NdisMRegisterMiniport") != NULL && resolve(empty, "NDIS.SYS", "NdisMRegisterMiniport") != (void *)&ndisExport);
    /* A filled table: the module found whatever its case, the first entry
     * taken, other modules not found. */
    CHECK(WkModuleHookFind(filled, "NDIS.SYS", sameName) == &filled[0] && WkModuleHookFind(filled, "ndis.sys", sameName) == &filled[0]);
    CHECK(!WkModuleHookFind(filled, "ndis", sameName) && !WkModuleHookFind(filled, "ndis.sys2", sameName) && !WkModuleHookFind(filled, "hal.dll", sameName));
    CHECK(resolve(filled, "Ndis.Sys", "NdisMRegisterMiniport") == (void *)&ndisExport);
    /* A name its lookup lacks is missing, not taken from the system's module. */
    CHECK(resolve(filled, "ndis.sys", "NdisNoSuchName") == NULL);
    /* Through the linker: a module of the table by its lookup alone, whether
     * the system's module of the same name is there or not. */
    CHECK(linkImport(filled, "NDIS.SYS", "NdisMRegisterMiniport", 1) == (void *)&ndisExport);
    CHECK(linkImport(filled, "ndis.sys", "NdisMRegisterMiniport", 0) == (void *)&ndisExport);
    CHECK(linkImport(filled, "ndis.sys", "NdisNoSuchName", 1) == NULL && linkImport(filled, "ndis.sys", "NdisNoSuchName", 0) == NULL);
    /* With the table empty, as now: the system's module, or missing without it. */
    CHECK(linkImport(empty, "ndis.sys", "NdisMRegisterMiniport", 1) != NULL && linkImport(empty, "ndis.sys", "NdisMRegisterMiniport", 1) != (void *)&ndisExport);
    CHECK(linkImport(empty, "ndis.sys", "NdisMRegisterMiniport", 0) == NULL);
}

/* usbd.sys: a file before the host's own table (design record 0024). */
/* Which images get the host's set of the compiler's handlers (record 0007,
 * section 4a): an image laid out here, its import directory at 100h, each
 * descriptor's names after it. */
static unsigned char image[4096];
static unsigned long imageAt;

static void put32(unsigned long at, unsigned long v)
{
    image[at] = (unsigned char)v; image[at + 1] = (unsigned char)(v >> 8);
    image[at + 2] = (unsigned char)(v >> 16); image[at + 3] = (unsigned char)(v >> 24);
}

static unsigned long putText(const char *s)
{
    unsigned long at = imageAt;
    strcpy((char *)image + at, s);
    imageAt += (unsigned long)strlen(s) + 1;
    return at;
}

/* A descriptor of module, naming each of names (a name "#5" is ordinal 5),
 * its lookup table in OriginalFirstThunk or, with iatOnly, in FirstThunk. */
static void descriptor(int index, const char *module, const char *const *names, int iatOnly)
{
    unsigned long d = 0x100 + 20 * (unsigned long)index, table, i, n = 0;
    while (names[n]) ++n;
    table = imageAt;
    imageAt += 4 * (n + 1);
    for (i = 0; i < n; ++i) {
        unsigned long entry;
        if (names[i][0] == '#') entry = 0x80000000UL | (unsigned long)(names[i][1] - '0');
        else { entry = imageAt; imageAt += 2; putText(names[i]); }
        put32(table + 4 * i, entry);
    }
    put32(table + 4 * n, 0);
    put32(d, iatOnly ? 0 : table);
    put32(d + 12, putText(module));
    put32(d + 16, table);
    put32(d + 32, 0);                                   /* the next one's Name, cleared */
}

static void layout(void) { memset(image, 0, sizeof(image)); imageAt = 0x400; }

static void sehImages(void)
{
    static const char *const handler[] = { "_except_handler3", 0 };
    static const char *const helpers[] = { "_local_unwind2", "_abnormal_termination", 0 };
    static const char *const both[] = { "DbgPrint", "_except_handler3", "_local_unwind2", 0 };
    static const char *const old[] = { "_except_handler2", "_local_unwind2", "_abnormal_termination", 0 };
    static const char *const ordinal[] = { "#3", "DbgPrint", 0 };
    static const char *const hal[] = { "_except_handler3", 0 };
    layout(); descriptor(0, "ntoskrnl.exe", both, 0);
    CHECK(WhSehImageImports(image, 0x100));
    layout(); descriptor(0, "ntoskrnl.exe", handler, 0); descriptor(1, "NTOSKRNL.EXE", helpers, 0);
    CHECK(WhSehImageImports(image, 0x100));
    layout(); descriptor(0, "ntoskrnl.exe", helpers, 0); descriptor(1, "ntoskrnl.exe", handler, 1);
    CHECK(WhSehImageImports(image, 0x100));
    layout(); descriptor(0, "hal.dll", helpers, 0); descriptor(1, "NtosKrnl.Exe", handler, 0);
    CHECK(WhSehImageImports(image, 0x100));
    layout(); descriptor(0, "ntoskrnl.exe", old, 0);
    CHECK(!WhSehImageImports(image, 0x100));
    layout(); descriptor(0, "ntoskrnl.exe", ordinal, 0); descriptor(1, "hal.dll", hal, 0);
    CHECK(!WhSehImageImports(image, 0x100));
    layout();
    CHECK(!WhSehImageImports(image, 0x100) && !WhSehImageImports(image, 0));
}

static void dependencies(void)
{
    const unsigned long absent[] = { 0xC000000FUL, 0xC0000034UL, 0xC000003AUL };
    const unsigned long found[] = { 0xC000007BUL /* not an image */, 0xC0000022UL /* access denied */,
        0xC0000043UL /* sharing */, 0xC000009AUL /* no pool */, 0xC0000904UL /* too large */,
        0xC0000011UL /* end of file */, 0xC000007AUL /* its own names unlinked */ };
    unsigned i;
    const long unsuccessful = -0x3fffffffL; /* STATUS_UNSUCCESSFUL */
    const long objectNameNotFound = -0x3fffffccL; /* STATUS_OBJECT_NAME_NOT_FOUND */
    CHECK(WhDepInitStatus(0, 1, unsuccessful) == unsuccessful);
    CHECK(WhDepInitStatus(0, 1, objectNameNotFound) == objectNameNotFound);
    CHECK(WhDepInitStatus(0, 0, unsuccessful) == 0);
    CHECK(WhDepInitStatus(0, 1, 0) == 0);
    CHECK(WhDepInitStatus(0, 1, 0x40000000L) == 0);
    CHECK(WhDepInitStatus(objectNameNotFound, 1, unsuccessful) == objectNameNotFound);
    CHECK(WhDepReadFailure(0xc0000034UL, 0xc000000fUL) == 0xc0000034UL);
    CHECK(WhDepReadFailure(0xc0000034UL, 0xc000007bUL) == 0xc000007bUL);
    CHECK(WhDepReadFailure(0xc0000034UL, 0xc000009aUL) == 0xc000009aUL);
    CHECK(WhDepReadFailure(0xc0000022UL, 0xc000009aUL) == 0xc0000022UL);
    CHECK(WhDepReadFailure(0xc0000034UL, 0xc000000eUL) == 0xc0000034UL);
    CHECK(WhDepReadFailure(0xc000003aUL, 0xc0000033UL) == 0xc000003aUL);
    CHECK(WhDepFileFirst("usbd.sys") && WhDepFileFirst("USBD.SYS") && WhDepFileFirst("Usbd.Sys"));
    CHECK(!WhDepFileFirst("usbd.sy") && !WhDepFileFirst("usbd.sys2") && !WhDepFileFirst("xusbd.sys") && !WhDepFileFirst(""));
    CHECK(!WhDepFileFirst("portcls.sys") && !WhDepFileFirst("ks.sys") && !WhDepFileFirst("hidclass.sys"));
    /* cng.sys, by any case, is answered by RDCCNG.SYS (record 0116); any other name by itself. */
    CHECK(!strcmp(WhDependencyFile("cng.sys"), "rdccng.sys") && !strcmp(WhDependencyFile("CNG.SYS"), "rdccng.sys"));
    CHECK(!strcmp(WhDependencyFile("cng.sy"), "cng.sy") && !strcmp(WhDependencyFile("xcng.sys"), "xcng.sys"));
    CHECK(!strcmp(WhDependencyFile("cng.sys2"), "cng.sys2") && !strcmp(WhDependencyFile("ks.sys"), "ks.sys"));
    CHECK(!strcmp(WhDependencyFile("rdccng.sys"), "rdccng.sys") && !strcmp(WhDependencyFile(""), ""));
    for (i = 0; i < sizeof(absent) / sizeof(absent[0]); ++i) {
        CHECK(WhDepAbsent(absent[i]));
        /* usbd.sys absent in the first folder: the second is tried; absent
         * in both: the table. */
        CHECK(WhDepTryNext(1, absent[i]) && WhDepTryNext(0, absent[i]));
        CHECK(WhDepAnswer(1, 0, absent[i]) == WH_DEP_TABLE);
        /* Any other library absent: refused, as before. */
        CHECK(WhDepAnswer(0, 0, absent[i]) == WH_DEP_REFUSED);
    }
    for (i = 0; i < sizeof(found) / sizeof(found[0]); ++i) {
        CHECK(!WhDepAbsent(found[i]));
        /* A usbd.sys found and refused: not passed over, never the table. */
        CHECK(!WhDepTryNext(1, found[i]) && WhDepTryNext(0, found[i]));
        CHECK(WhDepAnswer(1, 0, found[i]) == WH_DEP_REFUSED && WhDepAnswer(0, 0, found[i]) == WH_DEP_REFUSED);
    }
    CHECK(!WhDepAbsent(0) && WhDepAnswer(1, 1, 0) == WH_DEP_FILE && WhDepAnswer(0, 1, 0) == WH_DEP_FILE);
    CHECK(WhDepAnswer(1, 1, 0xC0000034UL) == WH_DEP_FILE);
    /* The importing image's folder, over the whole path. */
    {
        static unsigned short path[400];
        unsigned long n, cut;
        int fits = 7;
        for (n = 0; n < 300; ++n) path[n] = 'a';
        path[0] = '\\';
        path[260] = '\\';
        /* A last backslash past the 200th character is found (it was not). */
        cut = WhDepFolderEnd(path, 300, 8, 250, &fits);
        CHECK(cut == 261 && !fits);
        /* At the limit: a folder of 241 and a name of 8 fit in 250, 242 do not. */
        path[260] = 'a';
        path[240] = '\\';
        CHECK(WhDepFolderEnd(path, 300, 8, 250, &fits) == 241 && fits);
        path[240] = 'a';
        path[241] = '\\';
        CHECK(WhDepFolderEnd(path, 300, 8, 250, &fits) == 242 && !fits);
        /* No backslash: no folder, the name alone. */
        for (n = 0; n < 20; ++n) path[n] = 'b';
        CHECK(WhDepFolderEnd(path, 20, 8, 250, &fits) == 0 && fits);
        path[5] = '\\';
        CHECK(WhDepFolderEnd(path, 20, 8, 250, &fits) == 6 && fits);
        CHECK(WhDepFolderEnd(path, 0, 8, 250, &fits) == 0 && fits);
    }
}

/* Which image gets the host's MmProbeAndLockPages (design record 0033,
 * section 3.10, question 348): stream.sys by name, in any case, and the mark
 * WinWdmStreamClass in its export table, exactly; neither alone. An image
 * mapped as the loader maps it: an export directory whose AddressOfNames
 * lists the names given. */
static unsigned char lockImage[1024];
static void lockPut32(unsigned long rva, unsigned long value)
{
    lockImage[rva] = (unsigned char)value;
    lockImage[rva + 1] = (unsigned char)(value >> 8);
    lockImage[rva + 2] = (unsigned char)(value >> 16);
    lockImage[rva + 3] = (unsigned char)(value >> 24);
}
static unsigned long exportsOf(const char *const *names, unsigned long written, unsigned long count)
{
    unsigned long i, at = 0x200;
    memset(lockImage, 0, sizeof(lockImage));
    lockPut32(0x40 + 24, count);                            /* NumberOfNames */
    lockPut32(0x40 + 32, 0x100);                            /* AddressOfNames */
    for (i = 0; i < written; ++i) {
        lockPut32(0x100 + 4 * i, at);
        strcpy((char *)lockImage + at, names[i]);
        at += (unsigned long)strlen(names[i]) + 1;
    }
    return 0x40;
}
static void streamLock(void)
{
    static const char *const marked[] = { "StreamClassCallAtNewPriority", "StreamClassRegisterAdapter", "WinWdmStreamClass" };
    static const char *const first[] = { "WinWdmStreamClass", "StreamClassRegisterAdapter" };
    static const char *const unmarked[] = { "StreamClassCallAtNewPriority", "StreamClassRegisterAdapter", "StreamClassScheduleTimer" };
    static const char *const near[] = { "WinWdmStreamClas", "winwdmstreamclass", "WinWdmStreamClassX", "WINWDMSTREAMCLASS", "_WinWdmStreamClass" };
    static const char *const names[] = { "stream.sys", "STREAM.SYS", "Stream.Sys" };
    static const char *const others[] = { "ks.sys", "portcls.sys", "mystream.sys", "stream.sy", "stream.sys2", "stream", "stream.dll", "xstream.sys", "" };
    unsigned long rva, i;
    rva = exportsOf(marked, 3, 3);
    for (i = 0; i < 3; ++i) CHECK(WhStreamLockImage(names[i], lockImage, rva));
    /* The mark is enough only with the name. */
    for (i = 0; i < sizeof(others) / sizeof(others[0]); ++i) CHECK(!WhStreamLockImage(others[i], lockImage, rva));
    /* No export directory: none read, even where offset 0 would read as one. */
    memcpy(lockImage, lockImage + rva, 40);
    CHECK(!WhStreamLockImage("stream.sys", lockImage, 0));
    rva = exportsOf(first, 2, 2);
    CHECK(WhStreamLockImage("stream.sys", lockImage, rva));
    /* The last name counted, not one past it: the mark, third in the table, is
     * not read when the count is two. */
    rva = exportsOf(marked, 3, 2);
    CHECK(!WhStreamLockImage("stream.sys", lockImage, rva));
    /* The name alone: another's stream.sys keeps the kernel's routine. */
    rva = exportsOf(unmarked, 3, 3);
    for (i = 0; i < 3; ++i) CHECK(!WhStreamLockImage(names[i], lockImage, rva));
    rva = exportsOf(marked, 3, 0);
    CHECK(!WhStreamLockImage("stream.sys", lockImage, rva));
    /* A name like the mark is not the mark. */
    for (i = 0; i < sizeof(near) / sizeof(near[0]); ++i) {
        rva = exportsOf(&near[i], 1, 1);
        CHECK(!WhStreamLockImage("stream.sys", lockImage, rva));
    }
}

/* The fields of a node's line of the host's tree, and the capability word
 * both device lists carry (design record 0034, sections 3.1 and 3.2). */
typedef struct {
    unsigned DeviceD1:1, DeviceD2:1, LockSupported:1, EjectSupported:1, Removable:1, DockDevice:1, UniqueID:1,
        SilentInstall:1, RawDeviceOK:1, SurpriseRemovalOK:1, WakeFromD0:1, WakeFromD1:1, WakeFromD2:1,
        WakeFromD3:1, HardwareDisabled:1, NonDynamic:1, WarmEjectSupported:1;
} CAPS;

static const unsigned short *wide(const char *text, unsigned short *buffer)
{
    unsigned long n = 0;
    if (!text) return NULL;
    while (text[n]) { buffer[n] = (unsigned char)text[n]; ++n; }
    buffer[n] = 0;
    return buffer;
}

static int fields(const char *name, const char *guid, int haveCaps, unsigned long word, unsigned long room, const char *want)
{
    char out[256];
    unsigned short n[96], g[96];
    unsigned long used, i;
    memset(out, '#', sizeof(out));
    used = WhTreeFields(out, room, wide(name, n), wide(guid, g), haveCaps, word);
    if (used != strlen(want) || memcmp(out, want, used)) return 0;
    for (i = used; i < sizeof(out); ++i) if (out[i] != '#') return 0;
    return 1;
}

/* The reader's rule of design record 0034, section 3.2, written here over a
 * line's text: past the number, state, service, filters, the held removal and
 * the device id, a bracketed instance id, then a PDO name (a word that begins
 * with a backslash), then <key>:<value> words, the known keys taken and any
 * other passed over. 0 for a line it cannot read. */
typedef struct { char Id[128], Inst[128], Name[128], Class[128], Guid[128], Caps[128]; int Unknown; } READ_LINE;

static int nextWord(const char **p, char *word, size_t size)
{
    size_t n = 0;
    while (**p == ' ') ++*p;
    while (**p && **p != ' ' && **p != '\r') { if (n + 1 < size) word[n++] = **p; ++*p; }
    word[n] = 0;
    return n != 0;
}

static int readLine(const char *line, READ_LINE *r)
{
    char w[128];
    const char *p = line;
    memset(r, 0, sizeof(*r));
    if (!nextWord(&p, w, sizeof(w)) || !nextWord(&p, w, sizeof(w)) || !nextWord(&p, w, sizeof(w))) return 0;
    for (;;) {
        if (!nextWord(&p, w, sizeof(w))) return 0;
        if (!strncmp(w, "lower:", 6) || !strncmp(w, "upper:", 6) || !strcmp(w, "(removal") || !strcmp(w, "held)")) continue;
        break;
    }
    strcpy(r->Id, w);
    if (!nextWord(&p, w, sizeof(w))) return 1;
    if (w[0] == '[') {
        strcpy(r->Inst, w);
        if (!nextWord(&p, w, sizeof(w))) return 1;
    }
    if (w[0] == '\\') {
        strcpy(r->Name, w);
        if (!nextWord(&p, w, sizeof(w))) return 1;
    }
    do {
        char *colon = strchr(w, ':');
        if (!colon || colon == w) return 0;
        *colon = 0;
        if (!strcmp(w, "class")) strcpy(r->Class, colon + 1);
        else if (!strcmp(w, "guid")) strcpy(r->Guid, colon + 1);
        else if (!strcmp(w, "caps")) strcpy(r->Caps, colon + 1);
        else ++r->Unknown;
    } while (nextWord(&p, w, sizeof(w)));
    return 1;
}

/* A line as WhTreeText writes it: the head given, then the PDO name as one
 * word and the fields, at most room characters of the whole. */
static unsigned long makeLine(char *out, unsigned long room, const char *head, const char *name,
                              const char *cls, const char *guid, int haveCaps, unsigned long word)
{
    unsigned short n[96], c[96], g[96];
    unsigned long used = 0;
    for (; *head && used < room; ++head) out[used++] = *head;
    if (name) {
        if (used < room) out[used++] = ' ';
        used += WhTreeWord(out + used, room - used, wide(name, n));
    }
    used += WhTreeFields(out + used, room - used, wide(cls, c), wide(guid, g), haveCaps, word);
    out[used] = 0;
    return used;
}

static void treeLines(void)
{
    char line[400];
    READ_LINE r;
    unsigned short odd[16];
    unsigned long i, n;
    /* The whole line: every part read back. */
    makeLine(line, 300, "  7 started wkbus upper:wkfilt (removal held) WKBUS\\CHILD1 [1]", "\\Device\\00000001", "DiskDrive", "{G}", 1, 0x84);
    CHECK(readLine(line, &r) && !strcmp(r.Id, "WKBUS\\CHILD1") && !strcmp(r.Inst, "[1]") && !strcmp(r.Name, "\\Device\\00000001") &&
          !strcmp(r.Class, "DiskDrive") && !strcmp(r.Guid, "{G}") && !strcmp(r.Caps, "00000084") && !r.Unknown);
    /* No instance id and no PDO name; no fields at all. */
    makeLine(line, 300, "2 added - PCI\\VEN_1B36&DEV_0005", NULL, NULL, NULL, 1, 0x20);
    CHECK(readLine(line, &r) && !strcmp(r.Id, "PCI\\VEN_1B36&DEV_0005") && !r.Inst[0] && !r.Name[0] && !strcmp(r.Caps, "00000020"));
    makeLine(line, 300, "2 added - PCI\\X [2]", "\\Device\\WdmPdo2", NULL, NULL, 0, 0);
    CHECK(readLine(line, &r) && !strcmp(r.Name, "\\Device\\WdmPdo2") && !r.Class[0] && !r.Guid[0] && !r.Caps[0]);
    /* A PDO name a driver chose with a blank in it stays one word, so the
     * field it holds is not taken for one. */
    makeLine(line, 300, "3 started x X\\Y [0]", "\\Device\\X class:DiskDrive", NULL, NULL, 0, 0);
    CHECK(!strcmp(line, "3 started x X\\Y [0] \\Device\\X?class:DiskDrive"));
    CHECK(readLine(line, &r) && !strcmp(r.Name, "\\Device\\X?class:DiskDrive") && !r.Class[0]);
    odd[0] = '\\'; odd[1] = 'D'; odd[2] = 0x20; odd[3] = 0x7f; odd[4] = 0x0101; odd[5] = 0x0d; odd[6] = '~'; odd[7] = 0;
    memset(line, '#', sizeof(line));
    CHECK(WhTreeWord(line, sizeof(line), odd) == 7 && !memcmp(line, "\\D????~", 7) && line[7] == '#');
    CHECK(WhTreeWord(line, 3, odd) == 3 && WhTreeWord(line, 0, odd) == 0 && WhTreeWord(line, 10, NULL) == 0);
    /* A field the reader does not know is passed over. */
    strcpy(line, "4 started x X\\Y [0] \\Device\\Z class:Net later:1 caps:00000004");
    CHECK(readLine(line, &r) && !strcmp(r.Class, "Net") && !strcmp(r.Caps, "00000004") && r.Unknown == 1);
    /* Cut anywhere in the fields: what is there reads, nothing more. */
    n = makeLine(line, 300, "5 started x X\\Y [0]", "\\Device\\Z", "USB", "{G}", 1, 0x84);
    for (i = (unsigned long)strlen("5 started x X\\Y [0] \\Device\\Z"); i <= n; ++i) {
        char cut[400];
        makeLine(cut, i, "5 started x X\\Y [0]", "\\Device\\Z", "USB", "{G}", 1, 0x84);
        CHECK(strlen(cut) == i && !strncmp(cut, line, i));
        /* A cut key is no field and the line is refused; a cut value reads
         * as the start of the value, and nothing else is read. */
        if (readLine(cut, &r))
            CHECK(!strncmp("USB", r.Class, strlen(r.Class)) && !strncmp("{G}", r.Guid, strlen(r.Guid)) &&
                  !strncmp("00000084", r.Caps, strlen(r.Caps)) && !r.Unknown && !strcmp(r.Name, "\\Device\\Z"));
    }
    CHECK(readLine(line, &r) && !strcmp(r.Class, "USB") && !strcmp(r.Caps, "00000084"));
}

static void treeFields(void)
{
    static const char all[] = " class:DiskDrive guid:{4D36E967-E325-11CE-BFC1-08002BE10318} caps:00000084";
    unsigned short odd[8];
    char out[32];
    CAPS c;
    unsigned long i;
    /* Each field alone, the three in their order, none. */
    CHECK(fields("DiskDrive", NULL, 0, 0, 200, " class:DiskDrive"));
    CHECK(fields(NULL, "{X}", 0, 0, 200, " guid:{X}"));
    CHECK(fields(NULL, NULL, 1, 0x84, 200, " caps:00000084"));
    CHECK(fields("DiskDrive", "{4D36E967-E325-11CE-BFC1-08002BE10318}", 1, 0x84, 200, all));
    CHECK(fields(NULL, NULL, 0, 0x84, 200, "") && fields("", "", 0, 0, 200, ""));
    /* The word: eight digits, upper case, 0 written too. */
    CHECK(fields(NULL, NULL, 1, 0, 200, " caps:00000000") && fields(NULL, NULL, 1, 0x3fa, 200, " caps:000003FA"));
    CHECK(fields(NULL, NULL, 1, 0xabcdef12UL, 200, " caps:ABCDEF12"));
    /* One word each: a blank, a control character and one above 7Eh as '?'. */
    odd[0] = 'A'; odd[1] = ' '; odd[2] = 0x09; odd[3] = 0x7f; odd[4] = 0x00e9; odd[5] = '~'; odd[6] = '!'; odd[7] = 0;
    memset(out, '#', sizeof(out));
    CHECK(WhTreeFields(out, sizeof(out), odd, NULL, 0, 0) == 14 && !memcmp(out, " class:A????~!", 14) && out[14] == '#');
    /* A buffer that ends anywhere: what fits, nothing past it. */
    for (i = 0; i <= sizeof(all) - 1; ++i) {
        char cut[sizeof(all)];
        memcpy(cut, all, i);
        cut[i] = 0;
        CHECK(fields("DiskDrive", "{4D36E967-E325-11CE-BFC1-08002BE10318}", 1, 0x84, i, cut));
    }
    /* The capability word: each field alone its bit, the fields with no bit
     * none, all ten together 3FFh. */
    memset(&c, 0, sizeof(c));
    CHECK(WK_DEVCAP_WORD(&c) == 0);
    c.LockSupported = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_LOCKSUPPORTED && WK_DEVCAP_LOCKSUPPORTED == 0x1); c.LockSupported = 0;
    c.EjectSupported = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_EJECTSUPPORTED && WK_DEVCAP_EJECTSUPPORTED == 0x2); c.EjectSupported = 0;
    c.Removable = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_REMOVABLE && WK_DEVCAP_REMOVABLE == 0x4); c.Removable = 0;
    c.DockDevice = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_DOCKDEVICE && WK_DEVCAP_DOCKDEVICE == 0x8); c.DockDevice = 0;
    c.UniqueID = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_UNIQUEID && WK_DEVCAP_UNIQUEID == 0x10); c.UniqueID = 0;
    c.SilentInstall = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_SILENTINSTALL && WK_DEVCAP_SILENTINSTALL == 0x20); c.SilentInstall = 0;
    c.RawDeviceOK = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_RAWDEVICEOK && WK_DEVCAP_RAWDEVICEOK == 0x40); c.RawDeviceOK = 0;
    c.SurpriseRemovalOK = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_SURPRISEREMOVALOK && WK_DEVCAP_SURPRISEREMOVALOK == 0x80); c.SurpriseRemovalOK = 0;
    c.HardwareDisabled = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_HARDWAREDISABLED && WK_DEVCAP_HARDWAREDISABLED == 0x100); c.HardwareDisabled = 0;
    c.NonDynamic = 1; CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_NONDYNAMIC && WK_DEVCAP_NONDYNAMIC == 0x200); c.NonDynamic = 0;
    c.DeviceD1 = c.DeviceD2 = c.WakeFromD0 = c.WakeFromD1 = c.WakeFromD2 = c.WakeFromD3 = c.WarmEjectSupported = 1;
    CHECK(WK_DEVCAP_WORD(&c) == 0);
    c.LockSupported = c.EjectSupported = c.Removable = c.DockDevice = c.UniqueID = c.SilentInstall = 1;
    c.RawDeviceOK = c.SurpriseRemovalOK = c.HardwareDisabled = c.NonDynamic = 1;
    CHECK(WK_DEVCAP_WORD(&c) == WK_DEVCAP_ALL && WK_DEVCAP_ALL == 0x3ff);
}

/* The ranges of MmAllocatePagesForMdl (kernel/wdmpages.h), both backends'. */
static void pageRanges(void)
{
    WK_PAGE_RANGES r;
    CHECK(!WkPageRangesStart(&r, 0, 0xffffffffULL, 0x800));           /* SkipBytes not page aligned */
    CHECK(WkPageRangesStart(&r, 0x1800, 0x3fff, 0));                   /* the pages wholly inside */
    CHECK(WkPageRangesNext(&r) && r.First == 2 && r.Last == 3 && !WkPageRangesNext(&r));
    CHECK(WkPageRangesStart(&r, 0x500000, 0x500fff, 0x400000));        /* each the last moved up */
    CHECK(WkPageRangesNext(&r) && r.First == 0x500 && r.Last == 0x500);
    CHECK(WkPageRangesNext(&r) && r.First == 0x900 && r.Last == 0x900);
    CHECK(WkPageRangesStart(&r, 0x100000000ULL, 0x1ffffffffULL, 0));  /* at 4 GB: none */
    CHECK(!WkPageRangesNext(&r));
    CHECK(WkPageRangesStart(&r, 0x2000000, 0x7fffffffffULL, 0));       /* cut at 4 GB */
    CHECK(WkPageRangesNext(&r) && r.First == 0x2000 && r.Last == 0xfffff);
    CHECK(WkPageRangesStart(&r, 0xfff00000ULL, 0xffffffffULL, 0x100000));   /* the next starts at 4 GB */
    CHECK(WkPageRangesNext(&r) && r.Last == 0xfffff && !WkPageRangesNext(&r));
    CHECK(WkPageRangesStart(&r, 0x5000, 0x5fff, 0xfffffffffffff000ULL));     /* a step that would overflow */
    CHECK(WkPageRangesNext(&r) && r.First == 5 && !WkPageRangesNext(&r));
    CHECK(WkPageRangesStart(&r, 0x1000, 0x1ffe, 0));                   /* no whole page */
    CHECK(!WkPageRangesNext(&r));
    CHECK(WkPageRangesStart(&r, 0x0, 0xffffffffffffffffULL, 0));
    CHECK(WkPageRangesNext(&r) && r.First == 0 && r.Last == 0xfffff);
}

/* A model of MmAllocateContiguousMemory: its pages in the order it gives
 * them, each filled before it is given, the highest address it was asked
 * for, and what was given back. */
typedef struct { unsigned long long Physical; int Used; unsigned char Bytes[4096]; } MODEL_PAGE;
static MODEL_PAGE modelPages[6];
static int modelCount, modelFrees;
static unsigned long long modelHighest;
static void *modelAllocate(void *context, WK_U64 highest)
{
    int i;
    (void)context;
    modelHighest = highest;
    for (i = 0; i < modelCount; ++i)
        if (!modelPages[i].Used && modelPages[i].Physical + 4095 <= highest) {
            modelPages[i].Used = 1;
            memset(modelPages[i].Bytes, 0xab, 4096);
            return modelPages[i].Bytes;
        }
    return 0;
}
static WK_U64 modelPhysical(void *context, void *page)
{
    int i;
    (void)context;
    for (i = 0; i < modelCount; ++i) if (modelPages[i].Bytes == page) return modelPages[i].Physical;
    return 0;
}
static void modelFree(void *context, void *page)
{
    int i;
    (void)context;
    for (i = 0; i < modelCount; ++i) if (modelPages[i].Bytes == page) { modelPages[i].Used = 0; ++modelFrees; }
}
static void model(const unsigned long long *physical, int count)
{
    int i;
    memset(modelPages, 0, sizeof(modelPages));
    for (i = 0; i < count; ++i) modelPages[i].Physical = physical[i];
    modelCount = count;
    modelFrees = 0;
}
static int zeroPage(const unsigned char *p)
{
    int i;
    for (i = 0; i < 4096; ++i) if (p[i]) return 0;
    return 1;
}

/* The host's pages for an MDL (hpure.h): the filtering by the lowest
 * address with the refused pages held and then given back, the ranges with
 * a nonzero SkipBytes, the zeroing over a page the model fills first, the
 * refusal above APC_LEVEL, and the table. */
static void pagesForMdl(void)
{
    static const unsigned long long low[] = { 0x100000, 0x200000, 0x180000, 0x300000 };
    static const unsigned long long spaced[] = { 0x500000, 0x700000, 0x900000 };
    const WH_PAGES_OPS ops = { 0, modelAllocate, modelPhysical, modelFree };
    WK_PAGE_RANGES r;
    unsigned long frames[4];
    void *pages[4];
    WH_PAGES_RECORD a, b, *list = 0;
    model(low, 4);
    CHECK(WkPageRangesStart(&r, 0x200000, 0x3fffff, 0));
    CHECK(WhPagesTake(&ops, &r, 2, frames, pages) == 2 && modelHighest == 0x3fffff);
    CHECK(frames[0] == 0x200 && frames[1] == 0x300 && pages[0] == modelPages[1].Bytes && pages[1] == modelPages[3].Bytes);
    CHECK(zeroPage(pages[0]) && zeroPage(pages[1]));
    /* The two below the lowest address were held, not handed back again,
     * and given back at the end. */
    CHECK(modelFrees == 2 && !modelPages[0].Used && !modelPages[2].Used && modelPages[1].Used && modelPages[3].Used);
    /* More wanted than the range has: what it has. */
    model(low, 4);
    CHECK(WkPageRangesStart(&r, 0x200000, 0x3fffff, 0));
    CHECK(WhPagesTake(&ops, &r, 4, frames, pages) == 2 && modelFrees == 2);
    /* A first range of one page and SkipBytes 4 MB: the rest found in the
     * next range up, the page between the ranges held and given back. */
    model(spaced, 3);
    CHECK(WkPageRangesStart(&r, 0x500000, 0x500fff, 0x400000));
    CHECK(WhPagesTake(&ops, &r, 2, frames, pages) == 2 && frames[0] == 0x500 && frames[1] == 0x900);
    CHECK(modelHighest == 0x900fff && modelFrees == 1 && !modelPages[1].Used && modelPages[2].Used);
    /* SkipBytes ignored would stop at the first range. */
    model(spaced, 3);
    CHECK(WkPageRangesStart(&r, 0x500000, 0x500fff, 0));
    CHECK(WhPagesTake(&ops, &r, 2, frames, pages) == 1);
    /* Windows XP's limit. */
    CHECK(WhPagesIrqlServed(0) && WhPagesIrqlServed(1) && !WhPagesIrqlServed(2));
    /* The table: each MDL's record found and taken once. */
    a.Mdl = &a; b.Mdl = &b;
    WhPagesRecordPut(&list, &a);
    WhPagesRecordPut(&list, &b);
    CHECK(WhPagesRecordFind(list, &a) == &a && WhPagesRecordFind(list, &b) == &b && !WhPagesRecordFind(list, frames));
    CHECK(WhPagesRecordTake(&list, &a) == &a && !WhPagesRecordFind(list, &a) && WhPagesRecordFind(list, &b) == &b);
    CHECK(!WhPagesRecordTake(&list, &a) && WhPagesRecordTake(&list, &b) == &b && !list);
}

/* MmAdvanceMdl's span and the host's record of an advanced MDL. */
static void advancedMdls(void)
{
    static unsigned char memory[8 * 4096];
    unsigned char *page0 = memory + (4096 - ((unsigned long long)(size_t)memory & 4095)) % 4096;
    unsigned long frames[5] = { 10, 11, 12, 13, 14 };
    static unsigned long store[64];          /* a record with room for five frames */
    WH_ADVANCED *rec = (WH_ADVANCED *)store;
    WH_ADVANCED *list = 0;
    WH_SPAN s, other;
    unsigned long i;
    s.StartVa = page0; s.ByteOffset = 0x100; s.ByteCount = 0x4000; s.MappedVa = page0 + 0x100;
    rec->Mdl = rec;
    rec->Original = s;
    rec->Pages = 5;
    for (i = 0; i < 5; ++i) rec->Frames[i] = frames[i];
    CHECK(WhSpanAdvance(&s, frames, 0x200, 1));               /* within the first page */
    CHECK(s.StartVa == page0 && s.ByteOffset == 0x300 && s.ByteCount == 0x3e00 && s.MappedVa == page0 + 0x300 && frames[0] == 10);
    CHECK(WhSpanAdvance(&s, frames, 0x1000, 1));              /* across pages: the frames moved on */
    CHECK(s.StartVa == page0 + 4096 && s.ByteOffset == 0x300 && frames[0] == 11 && frames[3] == 14);
    CHECK(!WhSpanAdvance(&s, frames, 0x2e01, 1) && s.ByteCount == 0x2e00);   /* past the end */
    rec->Now = s;
    WhAdvancedUnlink(&list, rec);                          /* not linked: nothing */
    rec->Next = list;
    list = rec;
    CHECK(WhAdvancedFind(list, rec, &s) == rec && WhAdvancedBytes(rec) == 0x1200);
    other = s;
    other.ByteCount = 5;                                      /* another MDL at the same address */
    CHECK(!WhAdvancedFind(list, rec, &other) && !WhAdvancedFind(list, &other, &s));
    WhAdvancedRestore(rec, &other, frames);                /* put back whole */
    CHECK(other.StartVa == page0 && other.ByteOffset == 0x100 && other.ByteCount == 0x4000 && other.MappedVa == page0 + 0x100);
    for (i = 0; i < 5; ++i) CHECK(frames[i] == 10 + i);
    /* Advanced again by the bytes the record holds: the same span. */
    CHECK(WhSpanAdvance(&other, frames, WhAdvancedBytes(rec), 0) && WhSpanSame(&other, &s) && frames[0] == 11);
    CHECK(WhSpanAdvance(&other, frames, other.ByteCount, 0) && other.ByteCount == 0);   /* exactly to the end */
    WhAdvancedUnlink(&list, rec);
    CHECK(!list);
}

/* The complete mapping and the re-advanced span of unmapping an advanced,
 * mapped MDL (WhAdvancedUnmapSpan, then WhAdvancedAfterSpan), the frames
 * of each written in turn. */
static void unmapSpans(void)
{
    unsigned char *page0 = (unsigned char *)0x200000;
    unsigned long frames[5] = { 10, 11, 12, 13, 14 };
    static unsigned long store[64];
    WH_ADVANCED *rec = (WH_ADVANCED *)store;
    WH_SPAN original, now, unmap, after;
    unsigned long i;
    original.StartVa = page0; original.ByteOffset = 0x100; original.ByteCount = 0x4000; original.MappedVa = page0 + 0x100;
    rec->Original = original;
    rec->Pages = 5;
    for (i = 0; i < 5; ++i) rec->Frames[i] = frames[i];
    now = original;
    CHECK(WhSpanAdvance(&now, frames, 0x1200, 1));       /* across a page, the mapping moved on */
    rec->Now = now;
    rec->Mapping = original;                             /* the mapping predates the advance */
    CHECK(WhAdvancedBytes(rec) == 0x1200);
    CHECK(WhAdvancedUnmapSpan(rec, &unmap, frames));
    CHECK(unmap.StartVa == page0 && unmap.ByteOffset == 0x100 && unmap.ByteCount == 0x4000 && unmap.MappedVa == page0 + 0x100);
    CHECK(frames[0] == 10 && frames[4] == 14);           /* the mapping's own frames for the unmap */
    WhAdvancedAfterSpan(rec, &after, frames);
    CHECK(after.StartVa == page0 + 0x1000 && after.ByteOffset == 0x300 && after.ByteCount == 0x2e00 && after.MappedVa == NULL);
    CHECK(frames[0] == 11 && frames[4] == 14);
    /* A mapping made after the advance has no separate span: the current
     * span is the whole mapping. */
    rec->Mapping.MappedVa = NULL;
    CHECK(!WhAdvancedUnmapSpan(rec, &unmap, frames));
}

static void reservedMappingLookup(void)
{
    WH_MAPPING first = { 0 }, second = { 0 };
    first.Base = (void *)0xa0000000UL;
    second.Base = (void *)0xa0010000UL;
    first.Next = &second;

    CHECK(WhMappingFind(&first, second.Base, 0) == &second);
    CHECK(!WhMappingFind(&first, (void *)0xa0010100UL, 1));
    second.Mapped = (void *)0xa0010100UL;
    CHECK(WhMappingFind(&first, second.Mapped, 1) == &second);
    CHECK(!WhMappingFind(&first, second.Mapped, 0));
    CHECK(!WhMappingFind(&first, (void *)0xa0010200UL, 1));
}

static int bootName(const char *path, char *out, unsigned long capacity)
{
    unsigned short wide[300];
    unsigned long n = 0;
    while (path[n]) { wide[n] = (unsigned char)path[n]; ++n; }
    return WhBootName(wide, n, out, capacity);
}

/* The boot provider's name from a path and the host's wait for its tree
 * (design record 0035, sections 2 and 4). */
static void bootStart(void)
{
    static const unsigned short empty[1] = { 0 };
    char name[32];
    unsigned long base = 0xfffff000UL;
    CHECK(bootName("\\SystemRoot\\System32\\drivers\\RDCUXHCI.SYS", name, sizeof(name)) && !strcmp(name, "rdcuxhci.sys"));
    CHECK(bootName("hidclass.sys", name, sizeof(name)) && !strcmp(name, "hidclass.sys"));
    CHECK(bootName("\\DosDevices\\A:WDMHOST.SYS", name, sizeof(name)) && !strcmp(name, "wdmhost.sys"));
    CHECK(bootName("C:/x/usbd", name, sizeof(name)) && !strcmp(name, "usbd"));
    CHECK(bootName("\\a\\12345678.123", name, 13) && !strcmp(name, "12345678.123"));
    /* Not asked: no name, too long, not 8.3, a mark no 8.3 name holds, no room. */
    strcpy(name, "kept");
    CHECK(!bootName("\\SystemRoot\\System32\\drivers\\", name, sizeof(name)) && !strcmp(name, "kept"));
    CHECK(!bootName("", name, sizeof(name)) && !bootName("\\a\\123456789.sys", name, sizeof(name)));
    CHECK(!bootName("\\a\\12345678.1234", name, sizeof(name)) && !bootName("\\a\\a.b.c", name, sizeof(name)));
    CHECK(!bootName("\\a\\.sys", name, sizeof(name)) && !bootName("\\a\\name.", name, sizeof(name)));
    CHECK(!bootName("\\a\\na me.sys", name, sizeof(name)) && !bootName("\\a\\n*.sys", name, sizeof(name)));
    CHECK(!bootName("\\a\\12345678.123", name, 12) && bootName("\\a\\x", name, 2) && !bootName("\\a\\xy", name, 2));
    CHECK(!WhBootName(NULL, 4, name, sizeof(name)) && !WhBootName(empty, 0, NULL, 8));
    /* Only missing device lookups paired with a missing file or path
     * warrant boot-start guidance. Other probe failures retain their status
     * for the diagnostic, even after an unrelated file open failure. */
    CHECK(WhBootProviderOpenFailure(0xC000003AUL, 0xC0000034UL) == WH_BOOT_PROVIDER_NEEDED);
    CHECK(WhBootProviderOpenFailure(0xC0000034UL, 0xC000000EUL) == WH_BOOT_PROVIDER_NEEDED);
    CHECK(WhBootProviderOpenFailure(0xC0000022UL, 0xC0000034UL) == WH_BOOT_PROVIDER_ABSENT);
    CHECK(WhBootProviderOpenFailure(0xC000003AUL, 0xC000003AUL) == WH_BOOT_PROVIDER_ERROR);
    CHECK(WhBootProviderOpenFailure(0xC000003AUL, 0xC000009AUL) == WH_BOOT_PROVIDER_ERROR);
    CHECK(WhBootProviderOpenFailure(0xC0000022UL, 0xC0000022UL) == WH_BOOT_PROVIDER_ERROR);

    /* The wait: none where either value is 0; the total ends it, pending or not; pending holds
     * it past the quiet time; quiet reached ends it; the clock may wrap. */
    CHECK(WhBootWaitDone(1500, 0, 0, 0, 0, 1));
    CHECK(!WhBootWaitDone(1500, 10000, 0, 0, 1499, 0) && WhBootWaitDone(1500, 10000, 0, 0, 1500, 0));
    CHECK(!WhBootWaitDone(1500, 10000, 0, 0, 5000, 1) && WhBootWaitDone(1500, 10000, 0, 0, 10000, 1));
    CHECK(!WhBootWaitDone(1500, 10000, 0, 4000, 5000, 0) && WhBootWaitDone(1500, 10000, 0, 4000, 5500, 0));
    CHECK(!WhBootWaitDone(1500, 10000, base, base + 4000, base + 5000, 0) && WhBootWaitDone(1500, 10000, base, base, base + 1500, 0));
    CHECK(WhBootWaitDone(1500, 10000, base, base + 9000, base + 10000, 0) && !WhBootWaitDone(1500, 10000, base, base + 9000, base + 9999, 1));
    CHECK(WhBootWaitDone(0, 10000, 0, 7, 7, 1) && WhBootWaitDone(0, 10000, 0, 0, 0, 1));

    /* A USB boot can outlast both of the ordinary tree wait's limits. */
    CHECK(WhBootDiskBudget(0) == 0 && WhBootDiskBudget(20000) == 20000);
    CHECK(WhBootDiskBudget(25000) == 25000 && WhBootDiskBudget(0xffffffffUL) == 25000);
    CHECK(WhBootDiskResult(25000, 0, 1) == WH_BOOT_DISK_STARTED);
    CHECK(WhBootDiskResult(25000, 4000, 0) == WH_BOOT_DISK_WAIT);
    CHECK(WhBootDiskResult(25000, 12000, 0) == WH_BOOT_DISK_WAIT);
    CHECK(WhBootDiskResult(25000, 12000, 1) == WH_BOOT_DISK_STARTED);
    CHECK(WhBootDiskResult(25000, 24999, 0) == WH_BOOT_DISK_WAIT);
    CHECK(WhBootDiskResult(25000, 25000, 0) == WH_BOOT_DISK_TIMEOUT);
    CHECK(WhBootDiskResult(25000, 25000, 1) == WH_BOOT_DISK_STARTED);
    {
        static const unsigned short zero[] = { '0', 0 };
        static const unsigned short number[] = { '1', '2', 0 };
        static const unsigned short trailing[] = { '1', 'a', 0 };
        static const unsigned short signedNumber[] = { '-', '1', 0 };
        CHECK(WhBootPortNumbered(zero) && WhBootPortNumbered(number));
        CHECK(!WhBootPortNumbered(NULL) && !WhBootPortNumbered(empty));
        CHECK(!WhBootPortNumbered(trailing) && !WhBootPortNumbered(signedNumber));
    }
    {
        static const unsigned short usb[] = {
            'U', 's', 'B', '\\', 'V', 'i', 'D', '_', '1', '2', '3', '4',
            '&', 'P', 'I', 'D', '_', '5', '6', '7', '8', 0
        };
        static const unsigned short pci[] = {
            'P', 'C', 'I', '\\', 'V', 'E', 'N', '_', '1', '2', '3', '4', 0
        };
        static const unsigned short prefixOnly[] = {
            'U', 'S', 'B', '\\', 'V', 'I', 'D', '_', 0
        };
        CHECK(WhBootStorageStarted(usb, 1, 1));
        CHECK(!WhBootStorageStarted(usb, 0, 1));
        CHECK(!WhBootStorageStarted(usb, 1, 0));
        CHECK(!WhBootStorageStarted(pci, 1, 1));
        CHECK(!WhBootStorageStarted(prefixOnly, 1, 1));
        CHECK(!WhBootStorageStarted(empty, 1, 1));
        CHECK(!WhBootStorageStarted(NULL, 1, 1));
    }
}

/* Memory as the system's high addresses: a span read from a buffer that
 * stands at base; a read outside it fails, as the scan never needs one. */
typedef struct { unsigned long Base, Size; unsigned char *Bytes; int Reads; } FAKE_MEMORY;
static int readFake(void *context, unsigned long address, void *out, unsigned long bytes)
{
    FAKE_MEMORY *m = context;
    ++m->Reads;
    if (address < m->Base || address - m->Base > m->Size || bytes > m->Size - (address - m->Base)) return 0;
    memcpy(out, m->Bytes + (address - m->Base), bytes);
    return 1;
}
static void putImage(unsigned char *at, int lfanew, unsigned int size)
{
    at[0] = 'M';
    at[1] = 'Z';
    memcpy(at + 0x3c, &lfanew, 4);
    memcpy(at + lfanew, "PE\0\0", 4);
    memcpy(at + lfanew + 4 + 20 + 56, &size, 4);
}

/* A system as the host finds its kernel and HAL in it: whether its own
 * record reads, what the loader's list gives, what a scan finds. */
typedef struct {
    int RecordReads, ListGives[2], ScanFinds[2];
    int Found[2], Walked, Scanned[2], ReadOfRecord;
} FAKE_SYSTEM;
static int fakeReadable(void *context, void *record)
{
    FAKE_SYSTEM *s = context;
    (void)record;
    ++s->ReadOfRecord;
    return s->RecordReads;
}
static void fakeWalk(void *context, void *record)
{
    FAKE_SYSTEM *s = context;
    (void)record;
    ++s->Walked;
    s->Found[0] |= s->ListGives[0];
    s->Found[1] |= s->ListGives[1];
}
static int fakeFound(void *context, int hal) { return ((FAKE_SYSTEM *)context)->Found[hal]; }
static void fakeScan(void *context, int hal)
{
    FAKE_SYSTEM *s = context;
    ++s->Scanned[hal];
    s->Found[hal] |= s->ScanFinds[hal];
}
static unsigned findIn(FAKE_SYSTEM *s, void *section)
{
    WH_SYSTEM_MODULES_OPS ops;
    ops.Context = s;
    ops.Readable = fakeReadable;
    ops.Walk = fakeWalk;
    ops.Found = fakeFound;
    ops.Scan = fakeScan;
    return WhSystemModules(&ops, section);
}

/* The kernel and the HAL at a boot start (design record 0035, section 5):
 * the driver object's DriverSection NULL and DriverStart 0, as NT 3.51 and
 * 4.0 give a boot driver in its DriverEntry; the scan finds both and the
 * host goes on. With a record, the list first and the scan only for what
 * it lacked (NT 3.1's record gives neither). */
static void systemModules(void)
{
    static unsigned char memory[0x6000];
    FAKE_MEMORY m;
    FAKE_SYSTEM s;
    struct { void *DriverSection, *DriverStart; } object = { NULL, NULL };
    unsigned long size = 0;
    int record = 0;
    unsigned how;

    memset(&s, 0, sizeof(s));
    s.RecordReads = 1;
    s.ListGives[0] = s.ListGives[1] = 1;
    s.ScanFinds[0] = s.ScanFinds[1] = 1;
    how = findIn(&s, object.DriverSection);
    CHECK(how == (WH_MODS_NO_RECORD | WH_MODS_SCAN_KERNEL | WH_MODS_SCAN_HAL));
    CHECK(!s.ReadOfRecord && !s.Walked && s.Scanned[0] == 1 && s.Scanned[1] == 1 && s.Found[0] && s.Found[1]);
    CHECK(object.DriverStart == NULL);

    memset(&s, 0, sizeof(s));
    s.ScanFinds[0] = s.ScanFinds[1] = 1;
    how = findIn(&s, &record);
    CHECK(how == (WH_MODS_NO_RECORD | WH_MODS_SCAN_KERNEL | WH_MODS_SCAN_HAL) && s.ReadOfRecord == 1 && !s.Walked);

    memset(&s, 0, sizeof(s));
    s.RecordReads = 1;
    s.ListGives[0] = s.ListGives[1] = 1;
    how = findIn(&s, &record);
    CHECK(how == WH_MODS_LIST && s.Walked == 1 && !s.Scanned[0] && !s.Scanned[1]);

    memset(&s, 0, sizeof(s));
    s.RecordReads = 1;
    s.ListGives[0] = 1;
    s.ScanFinds[1] = 1;
    how = findIn(&s, &record);
    CHECK(how == (WH_MODS_LIST | WH_MODS_SCAN_HAL) && !s.Scanned[0] && s.Scanned[1] == 1);

    memset(&s, 0, sizeof(s));
    s.RecordReads = 1;
    s.ScanFinds[0] = s.ScanFinds[1] = 1;
    how = findIn(&s, &record);
    CHECK(how == (WH_MODS_LIST | WH_MODS_SCAN_KERNEL | WH_MODS_SCAN_HAL));

    memset(&s, 0, sizeof(s));
    s.ScanFinds[0] = 1;
    how = findIn(&s, NULL);
    CHECK((how & WH_MODS_INCOMPLETE) && (how & WH_MODS_NO_RECORD) && s.Scanned[1] == 1);
    memset(&s, 0, sizeof(s));
    s.ScanFinds[1] = 1;
    CHECK(findIn(&s, NULL) & WH_MODS_INCOMPLETE);

    /* The scan: an image at 0x80001000 of 0x4000 bytes, a routine inside it
     * at its fourth page; a page above the header that looks like an MZ
     * header but whose image does not reach the routine is passed over. */
    memset(memory, 0, sizeof(memory));
    m.Base = 0x80000000UL;
    m.Size = sizeof(memory);
    m.Bytes = memory;
    m.Reads = 0;
    putImage(memory + 0x1000, 0x80, 0x4000);
    putImage(memory + 0x3000, 0xc8, 0x1000);
    CHECK(WhScanImage(0x80004123UL, readFake, &m, &size) == 0x80001000UL && size == 0x4000);
    size = 7;
    /* Its header's image ends before the routine: none found. */
    CHECK(WhScanImage(0x80005123UL, readFake, &m, &size) == 0 && size == 7);
    CHECK(WhScanImage(0x80005000UL, readFake, &m, &size) == 0 && WhScanImage(0x80004fffUL, readFake, &m, &size) == 0x80001000UL);
    /* A routine on the header's own page; a routine below 0x80000000. */
    CHECK(WhScanImage(0x80001ffcUL, readFake, &m, &size) == 0x80001000UL);
    CHECK(WhScanImage(0x7ffff000UL, readFake, &m, &size) == 0);
    /* A header whose e_lfanew is past 0x0f00, or negative, or whose
     * signature is not PE: not an image. */
    memset(memory, 0, sizeof(memory));
    putImage(memory + 0x1000, 0xf04, 0x4000);
    CHECK(WhScanImage(0x80002000UL, readFake, &m, &size) == 0);
    memset(memory, 0, sizeof(memory));
    putImage(memory + 0x1000, 0x80, 0x4000);
    memory[0x1080] = 'N';
    CHECK(WhScanImage(0x80002000UL, readFake, &m, &size) == 0);
    memset(memory, 0, sizeof(memory));
    putImage(memory + 0x1000, 0x80, 0x4000);
    record = -8;
    memcpy(memory + 0x103c, &record, 4);
    CHECK(WhScanImage(0x80002000UL, readFake, &m, &size) == 0);
    /* A page that does not read is passed over, the walk going on below it. */
    memset(memory, 0, sizeof(memory));
    putImage(memory, 0x80, 0x7000);
    m.Base = 0x80001000UL;
    m.Reads = 0;
    CHECK(WhScanImage(0x80007100UL, readFake, &m, &size) == 0x80001000UL && size == 0x7000 && m.Reads > 6);
    /* An image below 0x80000000 is not the system's: the walk stops there. */
    m.Base = 0x7fffe000UL;
    CHECK(WhScanImage(0x80000100UL, readFake, &m, &size) == 0);
}

/* NT 3.51's kernel as a boot start read it: the export directory at a0680
 * in .edata, on a page shared with the pageable PAGEKD and PAGEPO; INIT
 * discardable (the section table of its NTOSKRNL.EXE). */
static void touchSections(void)
{
    static const WH_SECTION_SPAN kernel[] = {
        { 0x340, 0x3d4d7, 0x68000020 },     /* .text */
        { 0x9d6c0, 0x2f57, 0x60000020 },    /* PAGEKD */
        { 0xa0640, 0x8, 0x60000020 },       /* PAGEPO */
        { 0xa0680, 0x654c, 0x40000040 },    /* .edata */
        { 0xa9300, 0x110ae, 0xe2000020 },   /* INIT */
    };
    const unsigned long n = sizeof(kernel) / sizeof(kernel[0]), size = 0xbbb80;
    CHECK(WhTouchSection(0, 1, 0xa0680, 40, size, kernel, n) == 3);
    CHECK(WhTouchSection(0, 1, 0xa0680 + 0x654c - 40, 40, size, kernel, n) == 3);
    /* A hosted image, a raised IRQL: never. */
    CHECK(WhTouchSection(1, 1, 0xa0680, 40, size, kernel, n) == -1);
    CHECK(WhTouchSection(0, 0, 0xa0680, 40, size, kernel, n) == -1);
    /* Discardable INIT; across the end of .edata; outside every section. */
    CHECK(WhTouchSection(0, 1, 0xa9300, 40, size, kernel, n) == -1);
    CHECK(WhTouchSection(0, 1, 0xa0680 + 0x654c - 39, 40, size, kernel, n) == -1);
    CHECK(WhTouchSection(0, 1, 0xa7000, 4, size, kernel, n) == -1);
    /* Past the image's end, a length past it, no bytes. */
    CHECK(WhTouchSection(0, 1, 0xa0680, 40, 0xa0680 + 39, kernel, n) == -1);
    CHECK(WhTouchSection(0, 1, 0xa0680, 0xffffffffUL, 0xffffffffUL, kernel, n) == -1);
    CHECK(WhTouchSection(0, 1, 0xa0680, 0, size, kernel, n) == -1);
    /* A pageable code section is read the same way. */
    CHECK(WhTouchSection(0, 1, 0x9d6c0, 4, size, kernel, n) == 1);
}

typedef struct {
    WK_U64 Physical;
    int Live;
} CONTIGUOUS_CANDIDATE;

typedef struct {
    CONTIGUOUS_CANDIDATE Candidates[WH_CONTIGUOUS_TRIES];
    unsigned Available, Allocations, Frees;
    unsigned long Bytes;
    WK_U64 Highest;
} CONTIGUOUS_FAKE;

static void *contiguousFakeAllocate(void *context, unsigned long bytes, WK_U64 highest)
{
    CONTIGUOUS_FAKE *fake = context;
    unsigned i;
    ++fake->Allocations;
    fake->Bytes = bytes;
    fake->Highest = highest;
    for (i = 0; i < fake->Available; ++i) {
        CONTIGUOUS_CANDIDATE *candidate = &fake->Candidates[i];
        if (!candidate->Live) {
            candidate->Live = 1;
            return candidate;
        }
    }
    return NULL;
}

static WK_U64 contiguousFakePhysical(void *context, void *block)
{
    CONTIGUOUS_CANDIDATE *candidate = block;
    (void)context;
    return candidate->Physical;
}

static void contiguousFakeFree(void *context, void *block)
{
    CONTIGUOUS_FAKE *fake = context;
    CONTIGUOUS_CANDIDATE *candidate = block;
    CHECK(candidate->Live);
    candidate->Live = 0;
    ++fake->Frees;
}

static void contiguousSearch(void)
{
    CONTIGUOUS_FAKE fake = {0};
    WH_CONTIGUOUS_OPS ops = { &fake, contiguousFakeAllocate, contiguousFakePhysical, contiguousFakeFree };
    WK_U64 phys = 0;
    unsigned i, remaining;
    fake.Available = 3;
    fake.Candidates[0].Physical = 0x10000;
    fake.Candidates[1].Physical = 0x1f000;
    fake.Candidates[2].Physical = 0x20000;

    remaining = WhContiguousTries(0x2000);
    CHECK(WhContiguousSearch(&ops, 0x2000, 0, 0x1ffffffffULL, 0, &phys, &remaining) == &fake.Candidates[0]);
    CHECK(fake.Highest == 0xffffffffUL && fake.Bytes == 0x2000 && phys == 0x10000);
    CHECK(fake.Allocations == 1 && fake.Frees == 0 && fake.Candidates[0].Live);
    contiguousFakeFree(&fake, &fake.Candidates[0]);
    fake.Allocations = fake.Frees = 0;

    remaining = WhContiguousTries(0x2000);
    CHECK(WhContiguousSearch(&ops, 0x2000, 0x11000, 0x2ffff, 0x10000, &phys, &remaining) == &fake.Candidates[2]);
    CHECK(phys == 0x20000 && fake.Highest == 0x2ffff);
    CHECK(fake.Allocations == 3 && fake.Frees == 2);
    CHECK(!fake.Candidates[0].Live && !fake.Candidates[1].Live && fake.Candidates[2].Live);
    contiguousFakeFree(&fake, &fake.Candidates[2]);

    fake.Allocations = fake.Frees = 0;
    fake.Available = WH_CONTIGUOUS_TRIES;
    for (i = 0; i < fake.Available; ++i) fake.Candidates[i].Physical = i * 0x2000;
    remaining = WhContiguousTries(0x2000);
    CHECK(!WhContiguousSearch(&ops, 0x2000, 0x30000, 0x3ffff, 0, &phys, &remaining));
    CHECK(fake.Allocations == WH_CONTIGUOUS_TRIES && fake.Frees == WH_CONTIGUOUS_TRIES);
    for (i = 0; i < fake.Available; ++i) CHECK(!fake.Candidates[i].Live);

    fake.Allocations = fake.Frees = 0;
    remaining = WhContiguousTries(0x500001);
    CHECK(!WhContiguousSearch(&ops, 0x500001, 0x100000, 0xffffff, 0, &phys, &remaining));
    CHECK(fake.Allocations == 3 && fake.Frees == 3);
    for (i = 0; i < fake.Available; ++i) CHECK(!fake.Candidates[i].Live);

    fake.Allocations = fake.Frees = 0;
    fake.Available = 1;
    fake.Candidates[0].Physical = 0xfffff000UL;
    remaining = WhContiguousTries(0x1001);
    CHECK(!WhContiguousSearch(&ops, 0x1001, 0, 0x1ffffffffULL, 0, &phys, &remaining));
    CHECK(fake.Allocations == 2 && fake.Frees == 1 && !fake.Candidates[0].Live);

    fake.Allocations = 0;
    CHECK(!WhContiguousSearch(&ops, 0, 0, 0xffffffffUL, 0, &phys, &remaining));
    CHECK(!WhContiguousSearch(&ops, 0x1000, 0x20000, 0x1ffff, 0, &phys, &remaining));
    CHECK(!WhContiguousSearch(&ops, 0x1000, 0, 0xffffffffUL, 0x100001000ULL, &phys, &remaining));
    CHECK(!fake.Allocations);

    /* Keep the first two candidates as failed retags, then spend the rest of
     * the same budget on placement misses. The fitting fifth block is unused. */
    fake.Frees = 0;
    fake.Available = 5;
    fake.Candidates[0].Physical = 0x400000;
    fake.Candidates[1].Physical = 0x800000;
    fake.Candidates[2].Physical = 0;
    fake.Candidates[3].Physical = 0;
    fake.Candidates[4].Physical = 0xc00000;
    remaining = WhContiguousTries(0x400000);
    CHECK(WhContiguousSearch(&ops, 0x400000, 0x400000, 0xffffffffUL, 0, &phys, &remaining) == &fake.Candidates[0]);
    CHECK(WhContiguousSearch(&ops, 0x400000, 0x400000, 0xffffffffUL, 0, &phys, &remaining) == &fake.Candidates[1]);
    CHECK(!WhContiguousSearch(&ops, 0x400000, 0x400000, 0xffffffffUL, 0, &phys, &remaining));
    CHECK(remaining == 0 && fake.Allocations == 4 && fake.Frees == 2);
    CHECK(fake.Candidates[0].Live && fake.Candidates[1].Live && !fake.Candidates[4].Live);
    contiguousFakeFree(&fake, &fake.Candidates[0]);
    contiguousFakeFree(&fake, &fake.Candidates[1]);
    CHECK(WhContiguousTries(WH_CONTIGUOUS_BUDGET + 1) == 1);
}

static void contiguousRecords(void)
{
    WH_CONTIGUOUS table[WH_CONTIGUOUS_SLOTS] = {{0}};
    char blocks[WH_CONTIGUOUS_SLOTS + 1];
    WH_CONTIGUOUS *slot;
    unsigned i;
    slot = WhContiguousInsert(table, &blocks[0], 4096, WH_NONCACHED, 0x123000);
    CHECK(slot == &table[0]);
    CHECK(WhContiguousLookup(table, &blocks[0]) == slot);
    CHECK(slot && slot->Physical == 0x123000 && slot->Bytes == 4096 && slot->Cache == WH_NONCACHED);
    CHECK(!WhContiguousInsert(table, &blocks[0], 4096, WH_CACHED, 0x123000));
    CHECK(!WhContiguousMatch(table, &blocks[0], 4096, WH_NONCACHED_UNORDERED));
    CHECK(WhContiguousMatch(table, &blocks[0], 4095, WH_NONCACHED) == slot);
    CHECK(!WhContiguousMatch(table, &blocks[0], 0, WH_NONCACHED));
    CHECK(!WhContiguousMatch(table, &blocks[0], 4097, WH_NONCACHED));
    CHECK(!WhContiguousMatch(table, &blocks[1], 4096, WH_NONCACHED));
    CHECK(!WhContiguousLookup(table, NULL));
    for (i = 1; i < WH_CONTIGUOUS_SLOTS; ++i)
        CHECK(WhContiguousInsert(table, &blocks[i], 4096, WH_CACHED, i * 4096));
    CHECK(!WhContiguousInsert(table, &blocks[i], 4096, WH_CACHED, i * 4096));

    slot = WhContiguousMatch(table, &blocks[0], 4096, WH_NONCACHED);
    CHECK(slot == &table[0]);
    if (slot) WhContiguousRemove(slot);
    CHECK(!WhContiguousMatch(table, &blocks[0], 4096, WH_NONCACHED));
    CHECK(WhContiguousInsert(table, &blocks[i], 8192, WH_CACHED, i * 4096) == &table[0]);
    CHECK(WhContiguousMatch(table, &blocks[i], 8192, WH_CACHED) == &table[0]);
}

static void contiguousCachePolicy(void)
{
    unsigned mp, pae;
    const unsigned long cached = 0x00abf367UL;
    unsigned long uncached = 0, restored = 0, old = 0;
    for (mp = 0; mp < 2; ++mp) {
        for (pae = 0; pae < 2; ++pae) {
            int policy = mp || pae ? WH_CACHE_REFUSE : WH_CACHE_RETAG;
            CHECK(WhContiguousCache(WH_CACHED, !mp, pae) == WH_CACHE_NATIVE);
            CHECK(WhContiguousCache(WH_HARDWARE_COHERENT, !mp, pae) == WH_CACHE_NATIVE);
            CHECK(WhContiguousCache(WH_NONCACHED, !mp, pae) == policy);
            CHECK(WhContiguousCache(WH_NONCACHED_UNORDERED, !mp, pae) == policy);
            CHECK(WhContiguousCache(WH_WRITE_COMBINED, !mp, pae) == WH_CACHE_REFUSE);
            CHECK(WhContiguousCache(WH_USWC, !mp, pae) == WH_CACHE_REFUSE);
        }
    }
    CHECK(WhContiguousCache(6, 1, 0) == WH_CACHE_REFUSE);
    CHECK(WhContiguousRetagPages(1) == 1);
    CHECK(WhContiguousRetagPages(63) == 63);
    CHECK(WhContiguousRetagPages(64) == 64);
    CHECK(WhContiguousRetagPages(65) == 64);
    CHECK(WhContiguousRetagPages(0x80000) == 64);
    CHECK(WhContiguousPte(0x77, cached, WH_X86_CACHE, &uncached, &old));
    CHECK(old == 0 && (uncached ^ cached) == WH_X86_CACHE);
    CHECK(WhContiguousPte(0x77, uncached, old, &restored, &old));
    CHECK(restored == cached && old == WH_X86_CACHE);
    CHECK(!WhContiguousPte(0x77, cached & ~1UL, WH_X86_CACHE, &restored, &old));
    CHECK(!WhContiguousPte(0x76, cached, WH_X86_CACHE, &restored, &old));
    CHECK(!WhContiguousPte(0xf7, cached, WH_X86_CACHE, &restored, &old));
    CHECK(restored == cached && old == WH_X86_CACHE);
    CHECK(WhContiguousPte(0x77, cached | WH_X86_PS, WH_X86_CACHE, &uncached, &old));
    CHECK(uncached == (cached | WH_X86_PS | WH_X86_CACHE));
    CHECK(WhContiguousLargeAlias(0x80400083, 0x803ff000, 0x80400000));
    CHECK(WhContiguousLargeAlias(0x80400083, 0x807ff000, 0x80800000));
    CHECK(!WhContiguousLargeAlias(0x80400083, 0x80800000, 0x80801000));
}

static void ntVersionClassification(void)
{
    int before = failures;
    CHECK(WhNtVersionClassify(0x0100, 0, 0, 0) == 0x0310);
    CHECK(WhNtVersionClassify(0x0100, 0, 0, 1) == 0x0350);
    CHECK(WhNtVersionClassify(0x0333, 1, 1057, 1) == 0x0351);
    CHECK(WhNtVersionClassify(0x0400, 1, 1381, 1) == 0x0400);
    CHECK(WhNtVersionClassify(0x0400, 1, 0xc565, 0) == 0x0400);
    CHECK(WhNtVersionClassify(0x0500, 1, 2195, 1) == 0x0500);
    CHECK(WhNtVersionClassify(0x0501, 1, 2600, 1) == 0x0501);
    CHECK(WhNtVersionClassify(0x0600, 0, 0, 1) == 0x0600);
    printf("NT kernel version classification: %d failures\n", failures - before);
}

int main(void)
{
    unsigned long v = 77;
    testSeExports();
    testPreviousModeOffset();
    testSetSecurityIrql();
    ioPureTests();
    CHECK(number("\\DosDevices\\WDMIF0", &v) && v == 0);
    CHECK(number("\\dosdevices\\wdmif123456789", &v) && v == 123456789);
    v = 77;
    /* What a link is not: each was taken for interface 0 or a wrong number. */
    CHECK(!number("\\DosDevices\\WDMIF", &v) && !number("\\DosDevices\\OTHER00", &v) && !number("\\DosDevices\\WDMIF1x", &v));
    CHECK(!number("\\DosDevices\\WDMIF1\\ref", &v) && !number("\\DosDevices\\WDMIF1234567890", &v) && !number("\\DosDevices\\WDM", &v));
    CHECK(!WhInterfaceNumber(NULL, 20, &v) && v == 77);
    ownThreads();
    moduleHooks();
    dependencies();
    sehImages();
    streamLock();
    CHECK(WhVersionScope("wdfldr.sys") == 0x0500);
    CHECK(WhVersionScope("WdFLdR.SyS") == 0x0500);
    CHECK(!WhVersionScope("wdfldr.sys.bak") && !WhVersionScope("wdfldr"));
    CHECK(!WhVersionScope("mywdfldr.sys") && !WhVersionScope(""));
    CHECK(!WhVersionScope("wdf01000.sys") && !WhVersionScope("client.sys"));
    systemModules();
    ntVersionClassification();
    touchSections();
    treeFields();
    treeLines();
    pageRanges();
    pagesForMdl();
    advancedMdls();
    unmapSpans();
    reservedMappingLookup();
    bootStart();
    /* A device's class: the INF's whenever it names one, a USB host
     * controller's included (it was MEDIA); MEDIA only for a multimedia
     * function of the host's without one; else none, a child's included. */
    CHECK(WhClassSource(1, 1, 0x0c) == WH_CLASS_INF && WhClassSource(1, 1, 0x04) == WH_CLASS_INF);
    CHECK(WhClassSource(1, 0, 0x00) == WH_CLASS_INF);
    CHECK(WhClassSource(0, 1, 0x04) == WH_CLASS_MEDIA);
    CHECK(WhClassSource(0, 1, 0x0c) == WH_CLASS_NONE && WhClassSource(0, 1, 0x06) == WH_CLASS_NONE);
    CHECK(WhClassSource(0, 0, 0x04) == WH_CLASS_NONE && WhClassSource(0, 0, 0x00) == WH_CLASS_NONE);
    /* MmAllocateContiguousMemorySpecifyCache's limits on the host: the lowest
     * address, a boundary window, none for a boundary of 0 or of 4 GB and
     * more, a boundary not a power of two refused. */
    CHECK(WhContiguousFits(0x100000, 0x2000, 0, 0));
    CHECK(WhContiguousFits(0x100000, 0x2000, 0x100000, 0));
    CHECK(!WhContiguousFits(0xff000, 0x2000, 0x100000, 0));
    CHECK(WhContiguousFits(0x10000, 0x10000, 0, 0x10000));
    CHECK(!WhContiguousFits(0x10000, 0x10001, 0, 0x10000));
    CHECK(!WhContiguousFits(0x1f000, 0x2000, 0, 0x10000));
    CHECK(WhContiguousFits(0x1e000, 0x2000, 0, 0x20000));
    CHECK(WhContiguousFits(0xfff000, 0x2000, 0, 0x100000000ULL));
    CHECK(!WhContiguousFits(0x10000, 0x1000, 0, 0x3000));
    CHECK(!WhContiguousFits(0x10000, 0, 0, 0));
    CHECK(!WhContiguousFits(0xfffffffffffff000ULL, 0x2000, 0, 0));
    /* An empty slot exposes only the two vendor ID bytes. */
    {
        unsigned long want;
        CHECK(!WhPubPrefixWant(256, 4, 256, &want) && !WhPubPrefixWant(0x10, 0, 256, &want));
        CHECK(WhPubPrefixWant(0xf0, 0xffffffffUL, 256, &want) && want == 256);
        CHECK(WhPubPrefixWant(4, 4, 256, &want) && want == 8);
        CHECK(WhPubPrefixTail(8, 4, 8) == 4);
        CHECK(WhPubPrefixTail(2, 0, 8) == 2);
        CHECK(WhPubPrefixTail(2, 1, 2) == 1);
        CHECK(WhPubPrefixTail(2, 2, 8) == 0);
        CHECK(WhPubPrefixTail(2, 4, 8) == 0);
        CHECK(WhPubPrefixTail(2, 0, 1) == 1);
        CHECK(WhPubPrefixTail(0, 0, 4) == 0);
        CHECK(WhPubPrefixTail(6, 4, 8) == 2);
    }
    contiguousSearch();
    contiguousRecords();
    contiguousCachePolicy();
    /* An image file read on a new thread below the stack margin only. */
    CHECK(WhReadOnNewThread(0, 0x1800) && WhReadOnNewThread(0x17ff, 0x1800));
    CHECK(!WhReadOnNewThread(0x1800, 0x1800) && !WhReadOnNewThread(0x3000, 0x1800));
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the driver host's pure pieces: extended SeExports, PreviousMode offset, interface links, the host's own threads ended before it goes, the module hook, usbd.sys from a file before the table, the image that gets the host's MmProbeAndLockPages, WDFLDR's version scope, a device's class, the images given the compiler's handlers, contiguous placement, ownership and cache policy, the ranges and pages for an MDL, an advanced MDL's span and record, the tree line's class and capability fields, the boot provider's name and the wait for the tree, the kernel and the HAL found with no record of the host's own, a system module's bytes read where they are not valid, an image file read on a new thread below the stack margin.\n", checks);
    return 0;
}
