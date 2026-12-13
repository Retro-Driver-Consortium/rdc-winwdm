/* Host seams for the 98-family private KMDF pair (0101, step 7).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/wkw120vxd.c"
#include "../kernel/pebind.h"
#include "../rt/rtsha256.h"

#define FILE_BYTES 0xa00
#define IMAGE_BYTES 0x2000
#define PREFERRED 0x10000000UL
#define RVA(p) ((p) - 0x1000 + 0x200)
#define CHECK(c) do { ++checks; if (!(c)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static _Atomic unsigned failures, checks;
static struct {
    unsigned char disk[2][FILE_BYTES];
    WK_COLD_BUILD build;
    char paths[2][WKW120_KMDF_PATH];
    unsigned acquire, release, alloc, freed, reads, verified, maps, lookups, starts, stops;
    unsigned clients, binds, installs, registrations, waitForPeer;
    unsigned failAlloc, replaceBacking, missingProvider, unresolved, badService, badToken;
    unsigned missingRegistration, failInstall, failEntry, failStop, refuseClient, omitObject;
    unsigned char *base[2];
    void *token;
    WKW120_KMDF_HOST_LOAD callback;
    long context, readError;
} test;
static _Thread_local int threadMarker;

static void word(unsigned char *bytes, unsigned offset, unsigned value)
{
    bytes[offset] = (unsigned char)value;
    bytes[offset + 1] = (unsigned char)(value >> 8);
}

static void dword(unsigned char *bytes, unsigned offset, unsigned long value)
{
    word(bytes, offset, (unsigned)value);
    word(bytes, offset + 2, (unsigned)(value >> 16));
}

static unsigned long get32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 |
           (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static void makePe(unsigned char *file, int framework)
{
    unsigned i, name = 0x1480;
    const unsigned optional = 0x98, section = 0x178;
    memset(file, 0, FILE_BYTES);
    memcpy(file, "MZ", 2);
    dword(file, 0x3c, 0x80);
    memcpy(file + 0x80, "PE", 2);
    word(file, 0x84, 0x14c);
    word(file, 0x86, 1);
    word(file, 0x94, 224);
    word(file, optional, 0x10b);
    dword(file, optional + 16, 0x1000);
    dword(file, optional + 28, PREFERRED);
    dword(file, optional + 32, 0x1000);
    dword(file, optional + 36, 0x200);
    dword(file, optional + 56, IMAGE_BYTES);
    dword(file, optional + 60, 0x200);
    dword(file, optional + 92, 16);
    dword(file, optional + 104, 0x1100);
    dword(file, optional + 108, framework ? 60 : 40);
    dword(file, optional + 136, 0x1400);
    dword(file, optional + 140, 12);
    dword(file, section + 8, 0x800);
    dword(file, section + 12, 0x1000);
    dword(file, section + 16, 0x800);
    dword(file, section + 20, 0x200);
    dword(file, section + 36, 0x60000020);
    dword(file, RVA(0x1060), PREFERRED + 0x1064);

    dword(file, RVA(0x1100), 0x11a0);
    dword(file, RVA(0x110c), 0x1190);
    dword(file, RVA(0x1110), 0x11d0);
    memcpy(file + RVA(0x1190), "ntoskrnl.exe", sizeof("ntoskrnl.exe"));
    dword(file, RVA(0x11a0), 0x1200);
    dword(file, RVA(0x11d0), PREFERRED + 0x1234);
    memcpy(file + RVA(0x1202), "IofCallDriver", sizeof("IofCallDriver"));
    dword(file, RVA(0x1400), 0x1000);
    dword(file, RVA(0x1404), 12);
    word(file, RVA(0x1408), 0x3060);
    word(file, RVA(0x140a), 0x31d0);

    if (framework) {
        dword(file, RVA(0x1114), 0x11a8);
        dword(file, RVA(0x1120), 0x11b0);
        dword(file, RVA(0x1124), 0x11d8);
        dword(file, RVA(0x11a8), 0x1220);
        memcpy(file + RVA(0x11b0), "wdfldr.sys", sizeof("wdfldr.sys"));
        memcpy(file + RVA(0x1222), "WdfRegisterLibrary", sizeof("WdfRegisterLibrary"));
        return;
    }
    dword(file, optional + 96, 0x1280);
    dword(file, optional + 100, 0x500);
    dword(file, RVA(0x128c), 0x1450);
    memcpy(file + RVA(0x1450), "WDFLDR.SYS", sizeof("WDFLDR.SYS"));
    dword(file, RVA(0x1294), WK_WDF_EXPORTS);
    dword(file, RVA(0x1298), WK_WDF_EXPORTS);
    dword(file, RVA(0x129c), 0x12b0);
    dword(file, RVA(0x12a0), 0x12e0);
    dword(file, RVA(0x12a4), 0x1310);
    for (i = 0; i < WK_WDF_EXPORTS; ++i) {
        dword(file, RVA(0x12b0 + i * 4), 0x1000 + i * 4);
        dword(file, RVA(0x12e0 + i * 4), name);
        word(file, RVA(0x1310 + i * 2), i);
        strcpy((char *)file + RVA(name), wkWdfNames[i]);
        name += (unsigned)strlen(wkWdfNames[i]) + 1;
    }
}

static void hashes(void)
{
    unsigned i;
    for (i = 0; i < 2; ++i)
        WkSha256(test.disk[i], FILE_BYTES, test.build.Images[i].Hash);
}

static void fresh(void)
{
    unsigned i;
    memset(&test, 0, sizeof(test));
    test.build.Build = "H98PELD1";
    CHECK(WkColdPaths("C:\\WDMKIT\\KMDF\\H98PELD1", test.build.Build, test.paths));
    for (i = 0; i < 2; ++i) {
        makePe(test.disk[i], (int)i);
        test.build.Images[i].Length = FILE_BYTES;
        test.build.Images[i].Image.EntryRva = 0x1000;
        test.build.Images[i].Image.Size = IMAGE_BYTES;
    }
    hashes();
}

static void *WK_CDECL allocate(void *ctx, unsigned long size)
{
    (void)ctx;
    ++test.alloc;
    if (test.alloc == test.failAlloc) return NULL;
    if (test.failAlloc == 99 && test.alloc == 3) return (void *)((size_t)-1 - 0x1234);
    if (test.alloc > 2) CHECK(test.verified == 2);
    return malloc(size);
}

static void WK_CDECL releaseMemory(void *ctx, void *p)
{
    (void)ctx;
    ++test.freed;
    if (p != (void *)((size_t)-1 - 0x1234)) free(p);
}

static long WK_CDECL acquire(void *ctx, const WK_COLD_BUILD *build, void **lease)
{
    if (WK_LOAD(&wkKmdf.ColdFlight)) CHECK(ctx == &test);
    CHECK(build == &test.build);
    ++test.acquire;
    if (test.waitForPeer) {
        while (WK_LOAD(&wkKmdf.ColdFlight) < 2) sched_yield();
    }
    if (test.missingProvider) return WKW120_KMDF_NOT_READY;
    *lease = &test;
    return 0;
}

static void WK_CDECL releaseLease(void *ctx, void *lease)
{
    (void)ctx;
    CHECK(lease == &test && test.acquire == 1);
    ++test.release;
}

static void *WK_CDECL lookup(void *lease, const char *module, const char *name, unsigned ordinal)
{
    CHECK(lease == &test && !ordinal && test.verified == 2);
    CHECK(!strcmp(module, "ntoskrnl.exe"));
    ++test.lookups;
    if (test.unresolved) return NULL;
    CHECK(name && !strcmp(name, "IofCallDriver"));
    return (void *)0x11223344;
}

static long WK_CDECL readVerified(void *ctx, const char *path, unsigned char *buffer, unsigned long length)
{
    unsigned i = test.reads++;
    if (WK_LOAD(&wkKmdf.ColdFlight)) CHECK(ctx == &test);
    CHECK(i < 2 && !strcmp(path, test.paths[i]));
    if (test.readError) return test.readError;
    if (length != FILE_BYTES) return WK_COLD_HASH;
    memcpy(buffer, test.disk[i], length);
    return 0;
}

static void WK_CDECL trace(const char *message, const char *detail, long value)
{
    if (strstr(message, "SHA-256 verified")) {
        unsigned i = test.verified++;
        CHECK(i < 2 && !strcmp(detail, test.paths[i]) && !test.maps);
        if (test.replaceBacking) test.disk[i][0] = 0;
    } else if (strstr(message, "private map")) {
        CHECK(test.maps < 2 && test.verified == 2);
        test.base[test.maps++] = (unsigned char *)(size_t)value;
    }
}

static const WK_COLD_IO io = { NULL, allocate, releaseMemory, acquire, releaseLease,
                                lookup, readVerified, trace, (void *)0x55667788 };

static void pathsAndContext(void)
{
    static const char *const bad[] = {
        "", "\\\\SERVER\\SHARE\\H98PELD1", "\\\\?\\C:\\H98PELD1", "\\\\.\\C:\\H98PELD1",
        "C:DIR\\H98PELD1", "C:/DIR/H98PELD1", "C:\\..\\H98PELD1", "C:\\.\\H98PELD1",
        "C:\\DIR\\\\H98PELD1", "C:\\TOOLONG01\\H98PELD1", "C:\\OK.ABCD\\H98PELD1",
        "C:\\Nul.sys\\H98PELD1", "C:\\con\\H98PELD1", "C:\\AUX.X\\H98PELD1",
        "C:\\PRN\\H98PELD1", "C:\\COM9.X\\H98PELD1", "C:\\lpt1\\H98PELD1",
        "C:\\ D\\H98PELD1", "C:\\W*\\H98PELD1", "C:\\X:Y\\H98PELD1",
        "C:\\DIR\\DIFF", "C:\\DIR\\H98PELD1\\"
    };
    WK_COLD_BUILD builds[2] = { { "H98PELD1", { { 0 } } }, { 0 } };
    unsigned i;
    fresh();
    CHECK(!strcmp(test.paths[0], "C:\\WDMKIT\\KMDF\\H98PELD1\\WDFLDR.SYS"));
    CHECK(!strcmp(test.paths[1], "C:\\WDMKIT\\KMDF\\H98PELD1\\WDF01000.SYS"));
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
        CHECK(!WkColdPaths(bad[i], test.build.Build, test.paths));
    CHECK(!test.reads);
    CHECK(WkColdSelect(builds, "h98peld1") == builds);
    CHECK(!WkColdSelect(builds, "NEWBUILD") && !WkColdSelect(builds, "CON.X"));
    CHECK(WkColdEdition(0x040a, 10, 2222) && WkColdEdition(0x045a, 90, 3000));
    CHECK(!WkColdEdition(0x040a, 10, 1998) && !WkColdEdition(0x040a, 0, 0));
    CHECK(!WkColdContext(0x10000000, 1, 0, 0));
    CHECK(!WkColdContext(0x10000000, 0, 1, 1));
    CHECK(WkColdContext(0x10000000, 1, 1, 0));
    CHECK(WkColdContext(0x10000000, 1, 0, 1));
    CHECK(!WkColdContext(0x50000000, 1, 1, 1));
}

static long stage(WK_COLD_PAIR *pair, void **targets)
{
    return WkColdPrepare(&io, &test.build, test.paths, wkWdfNames, WK_WDF_EXPORTS,
                         targets, pair);
}

static void mapping(void)
{
    static const long expected[] = {
        0, WK_COLD_HASH, WK_COLD_HASH, WK_COLD_RESOURCES, WK_COLD_RESOURCES,
        WKW120_KMDF_BAD_IMAGE, WKW120_KMDF_BAD_IMAGE, WK_COLD_EXPORT,
        WKW120_KMDF_NOT_READY, WK_COLD_UNABLE, WK_COLD_RESOURCES, WK_COLD_RESOURCES,
        WKW120_KMDF_BAD_IMAGE, WK_COLD_EXPORT, WKW120_KMDF_BAD_IMAGE
    };
    unsigned mode, i;
    for (mode = 0; mode < sizeof(expected) / sizeof(expected[0]); ++mode) {
        WK_COLD_PAIR pair = { 0 };
        void *targets[WK_WDF_EXPORTS] = { 0 };
        fresh();
        switch (mode) {
        case 0: test.replaceBacking = 1; break;
        case 1: test.disk[1][20] ^= 1; break;
        case 2: --test.build.Images[1].Length; break;
        case 3: test.failAlloc = 4; break;
        case 4: test.failAlloc = 99; break;
        case 5: dword(test.disk[1], 0x178 + 16, 0xa00); hashes(); break;
        case 6: dword(test.disk[1], 0x98 + 108, 0x1000); hashes(); break;
        case 7: test.unresolved = 1; break;
        case 8: test.missingProvider = 1; break;
        case 9: test.readError = WK_COLD_UNABLE; break;
        case 10: test.build.Images[1].Image.Size = 0xffffffffUL; break;
        case 11: test.build.Images[1].Length = 0x200000; break;
        case 12: word(test.disk[0], RVA(0x1408), 0x5070); hashes(); break;
        case 14: word(test.disk[0], RVA(0x131e), 99); hashes(); break;
        case 13: test.disk[1][RVA(0x1222)] = 'X'; hashes(); break;
        }
        CHECK(stage(&pair, targets) == expected[mode]);
        if (!mode) {
            unsigned char *ldr = pair.Maps[0].Base, *framework = pair.Maps[1].Base;
            CHECK(test.maps == 2 && test.reads == 2 && test.lookups == 1 && test.freed == 2);
            CHECK(ldr && framework && ldr != framework);
            if (ldr && framework) {
                CHECK(!((size_t)ldr & 0xffff) && !((size_t)framework & 0xffff));
                CHECK((size_t)ldr != PREFERRED && (size_t)framework != PREFERRED);
                CHECK(ldr[0] == 'M' && framework[0] == 'M');
                CHECK(get32(ldr + 0x1060) == ((size_t)ldr + 0x1064) % 0x100000000ULL);
                CHECK(get32(ldr + 0x11d0) == 0x11223344);
                CHECK(get32(framework + 0x11d0) == 0x55667788);
                CHECK(get32(framework + 0x11d8) == ((size_t)ldr + 0x100c) % 0x100000000ULL);
            }
            WkColdRelease(&io, &pair);
            CHECK(test.freed == 4 && test.release == 1);
        } else {
            CHECK(!pair.Lease && !pair.Maps[0].Base && !pair.Maps[1].Base);
            for (i = 0; i < WK_WDF_EXPORTS; ++i) CHECK(!targets[i]);
            if (mode == 3) CHECK(test.maps == 1 && test.freed == 3 && test.release == 1);
            if (mode == 1 || mode == 2) CHECK(test.maps == 0 && test.lookups == 0);
            if (mode == 8 || mode == 10 || mode == 11) CHECK(!test.alloc && !test.reads);
            if (mode == 13) CHECK(test.maps == 1 && test.freed == 4 && test.release == 1);
        }
    }
}

static long WK_CDECL context(void *driver, void **proof)
{
    if (proof) *proof = driver ? &test : NULL;
    return test.context;
}
static int WKW120_STDCALL passive(void) { return 1; }
static void *WKW120_STDCALL thread(void) { return &threadMarker; }
static void WKW120_STDCALL yieldThread(void) { sched_yield(); }
static void *WKW120_STDCALL apiLookup(const char *name)
{
    CHECK(!strcmp(name, "IofCallDriver"));
    return io.CallDriver;
}

static long WKW120_STDCALL start(void *entry, const WKW120_KMDF_IMAGE *image,
                                 int kind, void **object, WKW120_KMDF_ENTRY_TRACE marker)
{
    unsigned id = test.starts++;
    (void)marker;
    CHECK(id < 2 && test.maps == 2);
    CHECK(kind == (WKW120_KMDF_START_OWN | (id ? WKW120_KMDF_START_FRAMEWORK : 0)));
    CHECK(entry == test.base[id] + image->EntryRva);
    *object = test.omitObject && id == 1 ? NULL : &test.base[id];
    if (test.failEntry == id + 1) return -81L - (long)id;
    return 0;
}

static long WKW120_STDCALL stop(void *object)
{
    CHECK(object == &test.base[0]);
    ++test.stops;
    return test.failStop ? -80 : 0;
}

static long WKW120_STDCALL bindClient(void *driver, void *path, void *bind, void **globals)
{
    const char *service = WKW120_KMDF_REGISTRY WKW120_KMDF_OWN_SERVICE;
    unsigned short wide[sizeof(WKW120_KMDF_REGISTRY WKW120_KMDF_OWN_SERVICE)];
    WK_COLD_SERVICE request = { 2 * (sizeof(wide) / sizeof(wide[0]) - 1), sizeof(wide), wide };
    void *duplicate = &test;
    unsigned i;
    long status;
    (void)driver;
    (void)path;

    ++test.binds;
    CHECK(test.installs == 1 && test.reads == 2 && test.maps == 2);
    if (test.binds == 1) {
        for (i = 0; i < sizeof(wide) / sizeof(wide[0]); ++i)
            wide[i] = (unsigned char)service[i];
        if (test.badService) wide[request.Length / 2 - 1] += 0x100;
        status = test.callback((void *)&request, &test.token);
        if (status) return status;
        CHECK(test.token && test.starts == 2);
        CHECK(test.callback((void *)&request, &duplicate) == WK_COLD_INTERNAL && !duplicate);
        if (test.badToken) test.token = &test;
        if (test.missingRegistration) return WK_COLD_INTERNAL;
        test.registrations++;
        if (test.refuseClient) return -87;
    }
    ++test.clients;
    *globals = bind;
    return 0;
}

static long WKW120_STDCALL clientUnbind(void *path, void *bind, void *globals)
{
    (void)path;
    CHECK(bind == globals && test.clients);
    --test.clients;
    return 0;
}

static long WKW120_STDCALL install(void *query, WKW120_KMDF_HOST_LOAD callback)
{
    CHECK(query == test.base[0] + 0x1004 && test.starts == 1);
    ++test.installs;
    if (test.failInstall) return -85;
    test.callback = callback;
    /* These two host substitutions stand in for native WDFLDR. The
     * mapped exports have already been checked by the production mapper. */
    wkKmdf.WdfAddresses[4] = (void *)bindClient;
    wkKmdf.WdfAddresses[6] = (void *)clientUnbind;
    return 0;
}

static long WKW120_STDCALL registered(void *query, void *token, WKW120_KMDF_HOST_LOAD load)
{
    CHECK(query == test.base[0] + 0x1004 && load == test.callback);
    return test.registrations == 1 && token == test.token ? 0 : WK_COLD_INTERNAL;
}

static long WK_CDECL forbiddenLoad(int framework, const char *path, unsigned long *module)
{
    (void)framework;
    (void)path;
    (void)module;
    CHECK(0);
    return -1;
}

static void WK_CDECL logMessage(void *ctx, const char *message)
{
    (void)ctx;
    CHECK(message && *message);
}

static const WKW120_LOADER loader = { .Log = logMessage };
static const WKW120_KMDF_LOADER platform = {
    .Loader = &loader, .LoadOwn = forbiddenLoad, .ColdContext = context, .ColdIo = &io
};
static const WKW120_KMDF_API api = {
    apiLookup, passive, start, stop, thread, yieldThread, install, registered, allocate, releaseMemory
};

static void boot(void)
{
    fresh();
    memset(&wkKmdf, 0, sizeof(wkKmdf));
    CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\WDMKIT\\KMDF\\H98PELD1\\", NULL));
    WkW120KmdfSetColdBuild(&test.build, "C:\\WDMKIT\\KMDF\\H98PELD1", 0);
    CHECK(!test.acquire && !test.reads);
    wkKmdf.Api = &api;
    wkKmdf.Ready = 1;
}

static long bindNode(void *cookie)
{
    void *globals = NULL;
    long rc = wkWdfBind(cookie, NULL, cookie, &globals);
    CHECK(globals == (rc ? NULL : cookie));
    return rc;
}

static void *bindPeer(void *result)
{
    void *globals = NULL;
    *(long *)result = wkWdfBind(result, NULL, result, &globals);
    return globals;
}

static void bridge(void)
{
    static const long expected[] = {
        0, WK_COLD_UNABLE, WKW120_KMDF_NOT_READY, -81, -82, -85,
        WKW120_KMDF_UNSUPPORTED, WK_COLD_INTERNAL, WK_COLD_INTERNAL, -87, -85,
        WK_COLD_PATH, WK_COLD_HASH, -82, WK_COLD_UNABLE, WKW120_KMDF_NOT_READY
    };
    unsigned i;
    for (i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        WKW120_KMDF_LOADER incomplete = platform;
        boot();
        switch (i) {
        case 1: test.context = WK_COLD_UNABLE; break;
        case 2: test.missingProvider = 1; break;
        case 3: test.failEntry = 1; break;
        case 4: test.failEntry = 2; break;
        case 5: test.failInstall = 1; break;
        case 6: test.badService = 1; break;
        case 7: test.badToken = 1; break;
        case 8: test.missingRegistration = 1; break;
        case 9: test.refuseClient = 1; break;
        case 10: test.failInstall = test.failStop = 1; break;
        case 11: WkW120KmdfSetColdBuild(&test.build, "C:\\NUL\\H98PELD1", 0); break;
        case 12: WkW120KmdfSetColdBuild(NULL, "C:\\WDMKIT\\KMDF\\H98PELD1", 0); break;
        case 13: test.failEntry = 2; test.omitObject = 1; break;
        case 14: incomplete.ColdContext = NULL; wkKmdf.Platform = &incomplete; break;
        case 15: incomplete.ColdIo = NULL; wkKmdf.Platform = &incomplete; break;
        }
        CHECK(bindNode(&test.build) == expected[i]);
        if (!i || i == 9) {
            CHECK(wkKmdf.ModuleCount == 2 && wkKmdf.LoaderStarted && test.starts == 2);
            CHECK(bindNode(&test.paths) == 0);
            if (!i) CHECK(wkWdfUnbind(NULL, &test.build, &test.build) == 0 && test.clients == 1);
            CHECK(wkWdfUnbind(NULL, &test.paths, &test.paths) == 0 && !test.clients);
            WkW120KmdfExit();
            CHECK(!test.release && !test.stops && test.freed == 2);
        } else {
            CHECK(!wkKmdf.ModuleCount && !wkKmdf.LoaderStarted);
            if (i == 4 || i == 7 || i == 8 || i == 10 || i == 13) {
                CHECK(wkKmdf.ColdRetained && !test.release && test.freed == 2);
                CHECK(bindNode(&test.paths) == expected[i]);
                WkW120KmdfExit();
                CHECK(test.binds <= 1 && test.stops <= 1 && !test.release && test.freed == 2);
            } else if (i == 3 || i == 5 || i == 6) {
                CHECK(test.stops == 1 && test.freed == 4 && test.release == 1);
            } else if (i == 11 || i == 12) {
                CHECK(!test.acquire && !test.reads);
                CHECK(bindNode(&test.paths) == expected[i] && !test.acquire);
            } else {
                CHECK(!test.reads && !test.starts);
                test.context = WK_COLD_USE_PELDR;
                CHECK(bindNode(&test.paths) == expected[i]);
                test.context = 0;
                test.missingProvider = 0;
                CHECK(bindNode(&test.paths) == expected[i]);
                CHECK(test.acquire == (i == 2));
            }
        }
        if (wkKmdf.ColdPair.Lease) WkColdRelease(&io, &wkKmdf.ColdPair);
    }
    boot();
    test.disk[1][20] ^= 1;
    CHECK(bindNode(&test.build) == WK_COLD_HASH);
    test.disk[1][20] ^= 1;
    CHECK(bindNode(&test.paths) == WK_COLD_HASH && test.acquire == 1 && test.reads == 2);
    /* Both callers see the same refusal. No caller starts it again. */
    boot();
    WK_STORE(&wkKmdf.ColdFlight, 1);
    {
        long result = 0;
        CHECK(wkKmdfJoinCold(&api, &result) && result == WKW120_KMDF_NOT_READY);
        CHECK(WK_LOAD(&wkKmdf.ColdFlight) == 1);
    }
    {
        pthread_t owner, peer;
        long a = 0, b = 0;
        boot();
        test.waitForPeer = test.missingProvider = 1;
        CHECK(!pthread_create(&owner, NULL, bindPeer, &a));
        while (WK_LOAD(&wkKmdf.ColdFlight) < 1) sched_yield();
        CHECK(!pthread_create(&peer, NULL, bindPeer, &b));
        CHECK(!pthread_join(owner, NULL) && !pthread_join(peer, NULL));
        CHECK(a == WKW120_KMDF_NOT_READY && b == a && test.acquire == 1 && !test.reads);
    }
}

static void headerAndExportBounds(void)
{
    static const unsigned optional = 0x98, section = 0x178;
    unsigned char file[FILE_BYTES], image[IMAGE_BYTES];
    fresh();
    memcpy(file, test.disk[0], sizeof(file));
    CHECK(WkPbColdHeaders(file, sizeof(file), IMAGE_BYTES, 0x1000));
    CHECK(!WkPbColdHeaders(file, 0x180, IMAGE_BYTES, 0x1000));
    CHECK(!WkPbColdHeaders(file, sizeof(file), IMAGE_BYTES, 0x1004));
    CHECK(!WkPbColdHeaders(file, sizeof(file), IMAGE_BYTES + 1, 0x1000));
    word(file, 0x86, 2);
    memcpy(file + section + 40, file + section, 40);
    CHECK(!WkPbColdHeaders(file, sizeof(file), IMAGE_BYTES, 0x1000));
    word(file, 0x86, 1);
    dword(file, section + 8, 0x900);
    dword(file, optional + 96, 0x1800);
    dword(file, optional + 100, 40);
    CHECK(!WkPbColdHeaders(file, sizeof(file), IMAGE_BYTES, 0x1000));

    memset(image, 0, sizeof(image));
    memcpy(image, test.disk[0], 0x200);
    memcpy(image + 0x1000, test.disk[0] + 0x200, 0x800);
    CHECK(WkPbColdExports(image, sizeof(image)));
    CHECK(WkPbExecutableRva(image, sizeof(image), 0x1000));
    CHECK(!WkPbExecutableRva(image, sizeof(image), 0x1800));
    dword(image, 0x128c, 0);
    CHECK(!WkPbColdExports(image, sizeof(image)));
    dword(image, 0x128c, 0x1450);
    dword(image, 0x12e0, 0);
    CHECK(!WkPbColdExports(image, sizeof(image)));
    dword(image, 0x12e0, 0x1800);
    image[0x1800] = 'X';
    CHECK(!WkPbColdExports(image, sizeof(image)));
    dword(image, 0x12e0, 0x17ff);
    image[0x17ff] = 'X';
    image[0x1800] = 0;
    CHECK(!WkPbColdExports(image, sizeof(image)));
    dword(image, 0x12e0, 0x1480);
    dword(image, 0x12b0, 0x1450);
    CHECK(!WkPbColdExports(image, sizeof(image)));
    dword(image, 0x12b0, 0x1000);
    dword(image, optional + 100, 0x581);
    CHECK(!WkPbColdExports(image, sizeof(image)));
    test.build.Images[0].Image.Size = 0xfffff000UL;
    CHECK(!WkColdBudget(&test.build));
}

int main(void)
{
    pathsAndContext();
    headerAndExportBounds();
    mapping();
    bridge();
    printf("wkw120cold_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
