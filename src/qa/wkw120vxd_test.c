/* Host test of WKW120.VXD's core (src/kernel/wkw120vxd.c; design records
 * 0039, sections 3.5 and 3.6, 0041, sections 6 and 7, and 0042, sections
 * 4.1 to 4.6 and 4.9), over a fake loader: the table list, the detections
 * choosing the names registered, an initializer's failure, a registration's
 * rollback, a removal's failure, the question-502 flag, the split name, the
 * libraries' independence and SetRegistered, the option read once, the
 * option names, the level entry and SetOptions.
 *
 * The detections stand for what the VxD reads on the 98 family: a detector
 * of 0 is the name's detector image refused with
 * PELDR_ERR_IMAGE_UNDEFINEDIMPORT (absent), 1 its image bound (present). The
 * map from that answer to the loader's is wkw120vxd_plat.c's; it is read on
 * the systems, not here.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/wkw120vxd.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* One name under two modules: ntoskrnl.exe with a present name (a
 * supplement registered before ours), two absent names, one synthetic
 * held name, and the split pair; hal.dll with one absent name. */
static const WKW120_NAME ntNames[] = {
    { "NameA", 1, 0, -1 },   /* present: left to the system */
    { "NameB", 2, 0, -1 },   /* absent: registered */
    { "NameC", 3, WKW120_FLAG_HELD, -1 },   /* synthetic hold: detected, never registered */
    { "NameD", 4, 0, -1 },   /* absent: registered */
    { "NameE", 5, 0, 5 },    /* the split name: needs NameF absent */
    { "NameF", 6, 0, -1 },   /* its partner: present on SE, absent on FE */
};
static const WKW120_NAME halNames[] = {
    { "NameH", 7, 0, -1 },   /* absent: registered under hal.dll */
};
static const WKW120_ENTRY entries[] = {
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", ntNames, 6 },
    { "hal.dll", "WKW120.SYS", "WkW120Initialize", halNames, 1 },
};

/* The option name and the level entry, for the option tests (0042, sections
 * 4.2 and 4.3): NameOpt detected and registered only with the option, the
 * level name has its own entry and no detector. The VxD withholds it. */
static const WKW120_NAME ntOptNames[] = {
    { "NameA", 1, 0, -1 },
    { "NameB", 2, 0, -1 },
    { "NameC", 3, WKW120_FLAG_HELD, -1 },
    { "NameD", 4, 0, -1 },
    { "NameE", 5, 0, 5 },
    { "NameF", 6, 0, -1 },
    { "NameOpt", 8, WKW120_FLAG_OPTION, -1 },
};
static const WKW120_NAME levelName[] = {
    { "IoIsWdmVersionAvailable", 0, WKW120_FLAG_LEVEL, -1 },
};
/* The default names and the level entry, no option name: without the
 * option the set may be complete, and the level entry is still not
 * registered. */
static const WKW120_ENTRY entriesLevel[] = {
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", ntNames, 6 },
    { "hal.dll", "WKW120.SYS", "WkW120Initialize", halNames, 1 },
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", levelName, 1 },
};
static const WKW120_ENTRY entriesOpt[] = {
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", ntOptNames, 7 },
    { "hal.dll", "WKW120.SYS", "WkW120Initialize", halNames, 1 },
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", levelName, 1 },
};

/* Three entries of one library, for no table tried after a failure that
 * keeps the library (a removal failing). */
static const WKW120_NAME thirdName[] = { { "NameT", 8, 0, -1 } };
static const WKW120_ENTRY entries3[] = {
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", ntNames, 6 },
    { "hal.dll", "WKW120.SYS", "WkW120Initialize", halNames, 1 },
    { "sample.sys", "WKW120.SYS", "WkW120Initialize", thirdName, 1 },
};

/* Two libraries, for the independence of a failure of one from the other. */
static const WKW120_NAME oneName[] = { { "NameB", 2, 0, -1 } };
static const WKW120_NAME sampleName[] = { { "SampleExport", 8, 0, -1 } };
static const WKW120_ENTRY entries2[] = {
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", oneName, 1 },
    { "sample.sys", "SAMPLE.SYS", "SampleInitialize", sampleName, 1 },
};

typedef struct {
    long LoadRc, InitStatus;
    const char *LoadFailFor;
    int FailAddAt, FailedAddHandle, NoHandleAt, FailRemoveAt, NoMemory;
    int ThreadPrepares, ThreadActivates, ThreadReadyChecks, ThreadAliases;
    int FailPrepare, FailActivate, FailReady, MissingStateCallback, ThreadAddAt;
    unsigned long CommittedLevel;
    void *NativeQueue, *BoundQueue;
    int Present[11];              /* per detector number */
    int Loads, Frees, Detects, Adds, Removes, Inits, SetRegistered, DetectsAtFirstAdd;
    const char *MissingName;
    int Platform, NoSetter, NoSetOptions, FailAllocAt, Allocs, Outstanding;
    int Option, ReadOptions, SetOptions, InitsAtSetOptions, Cx8, Cx8Checks;
    unsigned long SetOptionValue;
    char AddModule[4][16];
    const char *AddNames[4][WKW120_THREAD_COUNT];
    unsigned long AddCount[4];
    WKW120_REGISTERED Registered[16];
    unsigned long RegisteredCount;
    char LogBuf[1024];
    const char *Log;
} WORLD;

static WORLD world;
static unsigned char *captureDetectionArray;
static unsigned char capturedDetections[4];
static unsigned captureCount;
static unsigned long highestUserAddress = 0x7fffffffUL;
static const WKW120_KMDF_API *testKmdfApi;

static void *tAlloc(void *c, unsigned long n)
{
    WORLD *w = (WORLD *)c;
    void *p;
    ++w->Allocs;
    if (w->NoMemory || w->FailAllocAt == w->Allocs) return NULL;
    /* Not zeroed, as a heap without HEAPZEROINIT would give it: the
     * adapter asks the VMM for zeroed memory, the core must not rely on the
     * fake's. A byte pattern stands for what the heap held. */
    p = malloc(n);
    if (p) { memset(p, 0, n); ++w->Outstanding; }
    if (captureCount && w->Allocs == 3 && n == captureCount)
        captureDetectionArray = p;
    return p;
}
static void tFree(void *c, void *p)
{
    WORLD *w = (WORLD *)c;
    if (!p) return;
    if (p == captureDetectionArray) {
        memcpy(capturedDetections, p, captureCount);
        captureDetectionArray = NULL;
    }
    --w->Outstanding;
    free(p);
}
static long tLoad(void *c, const char *f, unsigned long *m)
{
    WORLD *w = (WORLD *)c;
    ++w->Loads;
    *m = 0;
    if (w->LoadFailFor && !strcmp(f, w->LoadFailFor)) return -1;
    if (w->LoadRc) return w->LoadRc;
    *m = 0x12345678;
    return 0;
}
static long WKW120_STDCALL tInit(void) { ++world.Inits; return world.InitStatus; }
static void WKW120_STDCALL tSetRegistered(const WKW120_REGISTERED *n, unsigned long count)
{
    ++world.SetRegistered;
    world.RegisteredCount = count;
    if (count <= sizeof(world.Registered) / sizeof(world.Registered[0]))
        memcpy(world.Registered, n, count * sizeof(*n));
}
static void WKW120_STDCALL tSetRegisteredLevel(const WKW120_REGISTERED *n, unsigned long count,
    unsigned long level)
{
    if (count == WKW120_KMDF_REGISTERED && testKmdfApi) {
        WKW120_KMDF_BRIDGE *bridge = (WKW120_KMDF_BRIDGE *)(void *)n;
        bridge->Api = testKmdfApi;
        /* WKW120.SYS takes the own route's offer (wkw120kmdf.c). */
        if (bridge->Level & WKW120_KMDF_OWN_OFFER)
            bridge->Level = (bridge->Level & ~WKW120_KMDF_OWN_OFFER) | WKW120_KMDF_OWN_ACCEPTED;
        return;
    }
    tSetRegistered(n, count);
    world.CommittedLevel = level;
}
static void WKW120_STDCALL tSetNativeWorkFamily(void *queue, void *release) { world.BoundQueue = queue; (void)release; }
static void *tNativeAddress(unsigned short detector) { CHECK(detector == 1); return world.NativeQueue; }
static void WKW120_STDCALL tSetOptions(unsigned long options)
{
    ++world.SetOptions;
    world.SetOptionValue = options;
    world.InitsAtSetOptions = world.Inits;
}
static long tReadOption(void *c)
{
    WORLD *w = (WORLD *)c;
    ++w->ReadOptions;
    return w->Option;
}
static unsigned long WKW120_STDCALL tHasCx8(void)
{
    ++world.Cx8Checks;
    return (unsigned long)world.Cx8;
}

static unsigned WKW120_STDCALL tCanSupply98(const char *name)
{
    CHECK(!strcmp(name, "A") || !strcmp(name, "B") ||
        !strcmp(name, "ExEnterCriticalRegionAndAcquireResourceExclusive") ||
        !strcmp(name, "ExEnterCriticalRegionAndAcquireResourceShared") ||
        !strcmp(name, "ExReleaseResourceAndLeaveCriticalRegion") ||
        !strcmp(name, "IoReportTargetDeviceChangeAsynchronous") || !strcmp(name, "MmBadPointer") ||
        !strcmp(name, "MmAllocateMappingAddress") || !strcmp(name, "MmFreeMappingAddress") ||
        !strcmp(name, "MmMapLockedPagesWithReservedMapping") || !strcmp(name, "MmUnmapReservedMapping"));
    if (!strcmp(name, "IoReportTargetDeviceChangeAsynchronous"))
        return world.Platform > 0 && (world.SetOptionValue == 1 || world.SetOptionValue == 2);
    return world.Platform > 0;
}

static int ejectAvailable, ejectChecks;

static int WK_CDECL tBindDeviceEject(unsigned long module)
{
    CHECK(module == 0x12345678);
    ++ejectChecks;
    return ejectAvailable;
}

static void WKW120_STDCALL tSetSeLater(void)
{
    CHECK(!world.Inits && !world.Adds);
    highestUserAddress = 0xbfffffffUL;
}

static unsigned long firstEdition;
static int olderSupplement;     /* a WKW120.SYS without the edition's export */
static unsigned long WKW120_STDCALL tIsFirstEdition(void) { return firstEdition; }

static void *tResolve(void *c, unsigned long m, const char *n)
{
    (void)c; (void)m;
    if (!strncmp(n, "WkW120Thread_", 13)) {
        ++world.ThreadAliases;
        if (world.MissingName && !strcmp(n, world.MissingName)) return NULL;
        return (void *)0x61000000UL;
    }
    if (!strcmp(n, WKW120_CAN_SUPPLY98))
        return world.Platform < 0 ? NULL : (void *)tCanSupply98;
    if (!strcmp(n, "WkW120Initialize")) return (void *)tInit;
    if (!strcmp(n, WKW120_BIND_DEVICE_EJECT)) return (void *)tBindDeviceEject;
    if (!strcmp(n, "WkW120HasCx8")) return world.Cx8 < 0 ? NULL : (void *)tHasCx8;
    if (!strcmp(n, WKW120_SET_REGISTERED_LEVEL)) return world.NoSetter ? NULL : (void *)tSetRegisteredLevel;
    if (!strcmp(n, "WkW120SetNativeWorkFamily")) return (void *)tSetNativeWorkFamily;
    if (!strcmp(n, "WkW120SetRegistered")) return world.NoSetter ? NULL : (void *)tSetRegistered;
    if (!strcmp(n, "WkW120SetOptions")) return world.NoSetOptions ? NULL : (void *)tSetOptions;
    if (!strcmp(n, "MmHighestUserAddress")) return &highestUserAddress;
    if (!strcmp(n, "WkW120SetSeLater")) return (void *)tSetSeLater;
    if (!strcmp(n, "zWkW120IsFirstEdition"))
        return olderSupplement ? (void *)0 : (void *)tIsFirstEdition;
    if (world.MissingName && !strcmp(n, world.MissingName)) return NULL;
    return (void *)0x60000000UL;
}
static long tDetect(void *c, unsigned short num)
{
    WORLD *w = (WORLD *)c;
    ++w->Detects;
    return w->Present[num];
}
static long tAdd(void *c, unsigned long *table, const char *module, unsigned long functions,
    unsigned long names, unsigned long base, const char **nameList, const unsigned short *ordinals,
    void **addresses)
{
    WORLD *w = (WORLD *)c;
    unsigned long i;
    (void)functions; (void)base; (void)ordinals; (void)addresses;
    ++w->Adds;
    if (w->Adds == 1) w->DetectsAtFirstAdd = w->Detects;
    *table = 0;
    if (names == WKW120_THREAD_COUNT && w->ThreadPrepares) {
        CHECK(functions == names && base == 1 && !w->ThreadActivates);
        for (i = 0; i < names; ++i)
            CHECK(ordinals[i] == i && addresses[i] == (void *)0x61000000UL);
    }
    if (w->FailAddAt && w->Adds == w->FailAddAt) {
        if (w->FailedAddHandle) *table = (unsigned long)w->Adds;
        return -1;
    }
    if (w->NoHandleAt && w->Adds == w->NoHandleAt) return 0;
    *table = (unsigned long)w->Adds;
    if (w->Adds <= 4) {
        strcpy(w->AddModule[w->Adds - 1], module);
        w->AddCount[w->Adds - 1] = names;
        for (i = 0; i < names; ++i) w->AddNames[w->Adds - 1][i] = nameList[i];
    }
    return 0;
}
static long tRemove(void *c, unsigned long t)
{
    WORLD *w = (WORLD *)c;
    (void)t;
    ++w->Removes;
    if (w->FailRemoveAt && w->Removes == w->FailRemoveAt) return -1;
    return 0;
}
static long tFreeLib(void *c, unsigned long m)
{
    WORLD *w = (WORLD *)c;
    (void)m;
    ++w->Frees;
    return 0;
}
static void tLog(void *c, const char *t)
{
    WORLD *w = (WORLD *)c;
    size_t used = strlen(w->LogBuf);
    snprintf(w->LogBuf + used, sizeof(w->LogBuf) - used, "%s\n", t);
    w->Log = w->LogBuf;
}

static const WKW120_LOADER loader = {
    &world, tAlloc, tFree, tLoad, tResolve, tDetect, tAdd, tRemove, tFreeLib, tLog, tReadOption, tNativeAddress, 0, 0
};

static void reset(long loadRc, long initStatus)
{
    memset(&world, 0, sizeof(world));
    world.LoadRc = loadRc;
    world.InitStatus = initStatus;
}

/* Whether the add at index kept exactly the given names. */
static int addedIs(int index, const char *module, const char *const *names, int count)
{
    int i;
    if (index < 0 || index >= (int)world.Adds) return 0;
    if (strcmp(world.AddModule[index], module)) return 0;
    if ((int)world.AddCount[index] != count) return 0;
    for (i = 0; i < count; ++i)
        if (strcmp(world.AddNames[index][i], names[i])) return 0;
    return 1;
}

static const char *const ntKept2[] = { "NameB", "NameD" };
static const char *const ntKept4[] = { "NameB", "NameD", "NameE", "NameF" };
static const char *const ntKept5[] = { "NameB", "NameD", "NameE", "NameF", "NameOpt" };
static const char *const halKept1[] = { "NameH" };
static const char *const oneKept[] = { "NameB" };

static void testBaseline(void)
{
    reset(0, 0);
    world.Present[1] = 1;      /* NameA: a supplement registered before ours */
    world.Present[2] = 0;
    world.Present[3] = 0;
    world.Present[4] = 0;
    world.Present[5] = 0;
    world.Present[6] = 1;      /* NameF present: NameE not registered (fake SE) */
    world.Present[7] = 0;
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.ReadOptions == 1 && world.Option == 0);
    CHECK(world.SetOptions == 1 && world.SetOptionValue == 0);
    CHECK(world.Loads == 1 && world.Inits == 1 && world.Detects == 7 && world.DetectsAtFirstAdd == 7);
    CHECK(world.Adds == 2 && world.Frees == 0 && world.Removes == 0);
    CHECK(addedIs(0, "ntoskrnl.exe", ntKept2, 2));
    CHECK(addedIs(1, "hal.dll", halKept1, 1));
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 3);
    CHECK(!strcmp(world.Registered[0].Name, "NameB") && !strcmp(world.Registered[0].Module, "ntoskrnl.exe"));
    CHECK(!strcmp(world.Registered[1].Name, "NameD"));
    CHECK(!strcmp(world.Registered[2].Name, "NameH") && !strcmp(world.Registered[2].Module, "hal.dll"));
    /* Kept: three arrays for each of the two tables and the publication. */
    CHECK(world.Outstanding == 7);
}

/* WKW120.SYS without its setter registers nothing; a failed allocation of
 * the publication's storage does the same. */
static void testPublicationNeeded(void)
{
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[6] = 1;
    world.NoSetter = 1;
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Adds == 0 && world.Inits == 0 && world.Frees == 1 && world.Outstanding == 0);
    CHECK(world.Log && strstr(world.Log, "no WkW120SetRegisteredLevel in WKW120.SYS") != NULL);
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[6] = 1;
    world.FailAllocAt = 5;     /* libs, states, two detections, then the publication */
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Adds == 0 && world.Frees == 1 && world.Outstanding == 0);
}

/* WKW120.SYS without WkW120SetOptions registers nothing, as without its
 * setter (0042, section 4.1). */
static void testNoSetOptions(void)
{
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[6] = 1;
    world.NoSetOptions = 1;
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Adds == 0 && world.Inits == 0 && world.Frees == 1 && world.Outstanding == 0);
    CHECK(world.Log && strstr(world.Log, "no WkW120SetOptions in WKW120.SYS") != NULL);
}

static void testSplitName(void)
{
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[2] = 0;
    world.Present[4] = 0;
    world.Present[5] = 0;
    world.Present[6] = 0;      /* NameF absent: a fake 98 first edition */
    world.Present[7] = 0;
    WkW120VxdRun(&loader, entries, 2);
    CHECK(addedIs(0, "ntoskrnl.exe", ntKept4, 4));
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 5);
    CHECK(!strcmp(world.Registered[2].Name, "NameE"));
}

static void testInitializerFails(void)
{
    reset(0, 0xC0000001L);
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Loads == 1 && world.Inits == 1 && world.Frees == 1);
    CHECK(world.Adds == 0 && world.SetRegistered == 0 && world.Outstanding == 0);
    CHECK(world.Log && strstr(world.Log, "initializer of WKW120.SYS") != NULL);
}

static void testRollback(void)
{
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[2] = 0;
    world.Present[4] = 0;
    world.Present[6] = 1;
    world.Present[7] = 0;
    world.FailAddAt = 2;       /* hal.dll's table fails */
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Adds == 2 && world.Removes == 1 && world.Frees == 1);
    CHECK(world.SetRegistered == 0 && world.Outstanding == 0);
    CHECK(world.Log && strstr(world.Log, "table of hal.dll") != NULL);
}

static void testRemovalFails(void)
{
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[2] = 0;
    world.Present[4] = 0;
    world.Present[6] = 1;
    world.Present[7] = 0;
    world.FailAddAt = 2;
    world.FailRemoveAt = 1;    /* the removal of ntoskrnl.exe's table fails */
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Removes == 1 && world.Frees == 0);
    /* The table still in is published, its exports being callable (0042,
     * section 4.9). */
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 2);
    CHECK(!strcmp(world.Registered[0].Name, "NameB") && !strcmp(world.Registered[1].Name, "NameD"));
    CHECK(world.Log && strstr(world.Log, "removal of ntoskrnl.exe") != NULL);
}

/* A listed name the library does not export stops the library's
 * registration: the earlier entry's table is removed and the library freed. */
static void testMissingExport(void)
{
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[6] = 1;
    world.MissingName = "NameH";
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Adds == 1 && world.Removes == 1 && world.Frees == 1);
    CHECK(world.SetRegistered == 0);
    CHECK(world.Log && strstr(world.Log, "no NameH") != NULL);
}

/* After a registration fails no further entry of that library is tried. */
static void testStopAfterFailure(void)
{
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[6] = 1;
    world.FailAddAt = 1;       /* ntoskrnl.exe's table fails */
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Adds == 1 && world.Removes == 0 && world.Frees == 1);
    CHECK(world.SetRegistered == 0);
    /* The library kept by a failed removal: the third entry is not tried. */
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[6] = 1;
    world.FailAddAt = 2;
    world.FailRemoveAt = 1;
    WkW120VxdRun(&loader, entries3, 3);
    CHECK(world.Adds == 2 && world.Removes == 1 && world.Frees == 0);
}

static void testLibraries(void)
{
    reset(0, 0);
    world.LoadFailFor = "SAMPLE.SYS";
    world.Present[2] = 0;
    world.Present[8] = 0;
    WkW120VxdRun(&loader, entries2, 2);
    CHECK(world.Loads == 2 && world.Frees == 0);
    CHECK(world.Adds == 1 && addedIs(0, "ntoskrnl.exe", oneKept, 1));
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 1);
    CHECK(!strcmp(world.Registered[0].Name, "NameB"));
    CHECK(world.Log && strstr(world.Log, "load of SAMPLE.SYS") != NULL);
}

/* An entry with no initializer (record 0044's, for one) is registered with
 * none called. */
static const WKW120_ENTRY entriesNoInit[] = {
    { "sample.sys", "SAMPLE.SYS", 0, sampleName, 1 },
};
static void testNoInitializer(void)
{
    reset(0, 0xC0000001L);     /* an initializer called would fail */
    WkW120VxdRun(&loader, entriesNoInit, 1);
    CHECK(world.Loads == 1 && world.Inits == 0 && world.Adds == 1 && world.Frees == 0 && world.Outstanding == 4);  /* its fake has the setter: the publication kept too */
}

static void testNoMemory(void)
{
    reset(0, 0);
    world.NoMemory = 1;
    WkW120VxdRun(&loader, entries, 2);
    CHECK(world.Adds == 0 && world.SetRegistered == 0);
    CHECK(world.Log && strstr(world.Log, "no memory for the table list") != NULL);
}

/* Without the option nothing flagged option is detected or registered, and
 * the level entry is not registered (0042, sections 4.2 and 4.3). */
static void testOptionOff(void)
{
    const WKW120_ENTRY other = { "sample.sys", "SAMPLE.SYS", NULL, &ntOptNames[6], 1 };

    reset(0, 0);
    world.Present[1] = 1;
    world.Present[2] = 0;
    world.Present[3] = 1;      /* NameC present: not held absent */
    world.Present[4] = 0;
    world.Present[5] = 0;
    world.Present[6] = 0;
    world.Present[7] = 0;
    world.Present[8] = 0;      /* NameOpt: not detected without the option */
    WkW120VxdRun(&loader, entriesOpt, 3);
    CHECK(world.ReadOptions == 1 && world.SetOptions == 1 && world.SetOptionValue == 0);
    CHECK(world.InitsAtSetOptions == 0 && world.Inits == 1);   /* before the initializer */
    CHECK(world.Detects == 7); /* NameOpt (8) not detected */
    CHECK(!strcmp(world.LogBuf, "WKW120: refusing NameOpt\n"));
    CHECK(world.Adds == 2);    /* no level entry */
    CHECK(addedIs(0, "ntoskrnl.exe", ntKept4, 4));
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 5);
    /* No option name listed, every default name kept: the set is complete,
     * and without the option the level entry is still not registered. */
    reset(0, 0);
    world.Present[1] = 1;
    world.Present[2] = 0;
    world.Present[3] = 1;
    world.Present[4] = 0;
    world.Present[5] = 0;
    world.Present[6] = 0;
    world.Present[7] = 0;
    WkW120VxdRun(&loader, entriesLevel, 3);
    CHECK(world.Adds == 2);
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 5);
    CHECK(!world.LogBuf[0]);

    reset(0, 0);
    WkW120VxdRun(&loader, &other, 1);
    CHECK(world.Detects == 0 && world.Adds == 0 && !world.LogBuf[0]);
}

/* Each option supplies its internal tier. The loader receives the level
 * entry but withholds it from registration and the snapshot (0042, 4.2 and 4.6). */
static void testOptionOnComplete(void)
{
    int option;
    for (option = 1; option <= 2; ++option) {
        reset(0, 0);
        world.Option = option;
        world.Present[1] = 1;
        world.Present[3] = 1;
        WkW120VxdRun(&loader, entriesOpt, 3);
        CHECK(world.ReadOptions == 1 && world.SetOptions == 1 &&
            world.SetOptionValue == (unsigned long)option);
        CHECK(world.InitsAtSetOptions == 0 && world.Inits == 1);
        CHECK(world.Detects == 8);
        CHECK(world.Adds == 2);
        CHECK(addedIs(0, "ntoskrnl.exe", ntKept5, 5));
        CHECK(addedIs(1, "hal.dll", halKept1, 1));
        CHECK(world.SetRegistered == 1 && world.RegisteredCount == 6);
        CHECK(world.CommittedLevel == (option == 2 ? 0x600UL : 0x120UL));
    }
}

/* Unknown detection leaves the binding set incomplete and the internal
 * compatibility tier unset (0042, section 4.6). */
static void testOptionOnUnknown(void)
{
    reset(0, 0);
    world.Option = 1;
    world.Present[1] = 1;
    world.Present[2] = -1;     /* NameB: the detector not found */
    world.Present[3] = 1;
    world.Present[4] = 0;
    world.Present[5] = 0;
    world.Present[6] = 0;
    world.Present[7] = 0;
    world.Present[8] = 0;
    WkW120VxdRun(&loader, entriesOpt, 3);
    CHECK(world.Adds == 2);
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 5);
    CHECK(world.CommittedLevel == 0);
    CHECK(world.Registered[0].Name && strcmp(world.Registered[0].Name, "NameB") != 0);
}

static void testXpHalRegistration(void)
{
    static const WKW120_NAME busWrite[] = {
        { "HalSetBusData", 1, WKW120_FLAG_XP_EXTRA, -1 },
    };
    static const WKW120_ENTRY busEntries[] = {
        { "hal.dll", "WKW120.SYS", "WkW120Initialize", busWrite, 1 },
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", levelName, 1 },
    };
    static const char *const writeKept[] = { "HalSetBusData" };
    int option, detection;

    for (option = 0; option <= 1; ++option) {
        for (detection = -1; detection <= 1; ++detection) {
            reset(0, 0);
            world.Option = option;
            world.Present[1] = detection;
            WkW120VxdRun(&loader, busEntries, 2);
            CHECK(world.Detects == 1);
            CHECK(world.Adds == (detection == 0));
            if (!detection)
                CHECK(addedIs(0, "hal.dll", writeKept, 1));
        }
    }
}

static void testXpRtlRegistration(void)
{
    static const WKW120_NAME names[] = {
        { "RtlCopyString", 1, WKW120_FLAG_XP_EXTRA, -1 },
        { "RtlUpperString", 2, WKW120_FLAG_XP_EXTRA | WKW120_FLAG_OPTION, -1 },
    };
    static const WKW120_ENTRY entries[] = {
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", names, 2 },
    };
    static const char *const kept[] = { "RtlCopyString", "RtlUpperString" };
    int option;

    for (option = 0; option <= 1; ++option) {
        reset(0, 0);
        world.Option = option;
        WkW120VxdRun(&loader, entries, 1);
        CHECK(world.Detects == 1 + option);
        CHECK(world.Adds == 1 && addedIs(0, "ntoskrnl.exe", kept, 1 + option));
        CHECK(world.SetRegistered == 1 && world.RegisteredCount == (unsigned long)(1 + option));
    }
}

static void testXpStep9Registration(void)
{
    static const WKW120_NAME names[] = {
        { "ExExtendZone", 1, WKW120_FLAG_XP_EXTRA, -1 },
        { "ExInitializeZone", 2, WKW120_FLAG_XP_EXTRA, -1 },
        { "RtlCheckRegistryKey", 3, WKW120_FLAG_XP_EXTRA | WKW120_FLAG_OPTION, -1 },
        { "RtlCreateRegistryKey", 4, WKW120_FLAG_XP_EXTRA | WKW120_FLAG_OPTION, -1 },
    };
    static const WKW120_ENTRY entries[] = {
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", names, 4 },
    };
    static const char *const kept[] = {
        "ExExtendZone", "ExInitializeZone", "RtlCheckRegistryKey", "RtlCreateRegistryKey"
    };
    int option, nativeZone;
    for (option = 0; option <= 1; ++option) {
        for (nativeZone = 0; nativeZone <= 1; ++nativeZone) {
            unsigned long count = (nativeZone ? 0 : 2) + (option ? 2 : 0);
            reset(0, 0);
            world.Option = option;
            world.Present[1] = world.Present[2] = nativeZone;
            WkW120VxdRun(&loader, entries, 1);
            CHECK(world.Detects == 2 + 2 * option);
            CHECK(world.Adds == (count != 0));
            if (count) CHECK(addedIs(0, "ntoskrnl.exe", kept + 2 * nativeZone, count));
            CHECK(world.RegisteredCount == count);
        }
    }
}

static void testXpCpuRegistration(void)
{
    static const WKW120_NAME cpuName[] = {
        { "ExfInterlockedCompareExchange64", 1, WKW120_FLAG_XP_EXTRA | WKW120_FLAG_CX8, -1 },
    };
    static const WKW120_ENTRY cpuEntries[] = {
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", cpuName, 1 },
        { "hal.dll", "WKW120.SYS", "WkW120Initialize", halNames, 1 },
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", levelName, 1 },
    };
    int option, probe;
    for (option = 0; option <= 1; ++option) {
        for (probe = -1; probe <= 1; ++probe) {
            reset(0, 0);
            world.Option = option;
            world.Cx8 = probe;
            WkW120VxdRun(&loader, cpuEntries, 3);
            CHECK(world.Cx8Checks == (probe >= 0));
            CHECK(world.Adds == 1 + (probe > 0));
            CHECK(world.SetRegistered == 1 && world.RegisteredCount == (unsigned long)world.Adds);
            if (probe > 0)
                CHECK(!strcmp(world.Registered[0].Name, "ExfInterlockedCompareExchange64"));
            else
                CHECK(!strcmp(world.Registered[0].Name, "NameH"));
        }
    }
}

static void testControllerRegistration(void)
{
#define SE_FLAGS (WKW120_FLAG_XP_EXTRA | WKW120_FLAG_SE_LATER)
#define CONTROLLER_FLAGS (SE_FLAGS | WKW120_FLAG_CONTROLLER)
    static const WKW120_NAME names[] = {
        { "IoAcquireRemoveLockEx", 1, WKW120_FLAG_HELD, -1 },
        { "IoAllocateController", 2, CONTROLLER_FLAGS, -1 },
        { "IoCreateController", 3, CONTROLLER_FLAGS, -1 },
        { "IoDeleteController", 4, CONTROLLER_FLAGS, -1 },
        { "IoFreeController", 5, CONTROLLER_FLAGS, -1 },
    };
    static const WKW120_NAME beep[] = { { "HalMakeBeep", 6, SE_FLAGS, -1 } };
#undef SE_FLAGS
#undef CONTROLLER_FLAGS
    static const WKW120_ENTRY entries[] = {
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", names, 5 },
        { "hal.dll", "WKW120.SYS", "WkW120Initialize", beep, 1 },
    };
    int option, prerequisite, controller, first;
    for (first = 0; first <= 1; ++first) for (option = 0; option <= 1; ++option) {
        for (prerequisite = -1; prerequisite <= 1; ++prerequisite) {
            for (controller = -1; controller <= 1; ++controller) {
                reset(0, 0);
                world.Option = option;
                firstEdition = (unsigned long)first;
                world.Present[1] = prerequisite;
                world.Present[3] = controller;
                WkW120VxdRun(&loader, entries, 2);
                if ((prerequisite == 1 || first) && controller == 0) {
                    CHECK(world.Adds == 2 && world.RegisteredCount == 5);
                } else if (prerequisite == 1 || first) {
                    CHECK(world.Adds == 1 && world.RegisteredCount == 1);
                } else {
                    CHECK(world.Adds == 0 && world.RegisteredCount == 0);
                }
            }
        }
    }
    firstEdition = 0;
}

static void testOptionOnIncomplete(void)
{
    reset(0, 0);
    world.Option = 1;
    world.Present[1] = 1;
    world.Present[2] = 0;
    world.Present[3] = 0;      /* NameC held and absent: not kept */
    world.Present[4] = 0;
    world.Present[5] = 0;
    world.Present[6] = 0;
    world.Present[7] = 0;
    world.Present[8] = 0;
    WkW120VxdRun(&loader, entriesOpt, 3);
    CHECK(world.Adds == 2);
    CHECK(addedIs(0, "ntoskrnl.exe", ntKept5, 5));
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 6);
    CHECK(strcmp(world.Registered[5].Name, "IoIsWdmVersionAvailable") != 0);
    CHECK(!strcmp(world.Registered[5].Name, "NameH"));
}

static void testDataExport(void)
{
    static const WKW120_NAME names[] = { { "MmHighestUserAddress", 1, 0, -1 } };
    static const WKW120_ENTRY data[] = {
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", names, 1 },
    };

    reset(0, 0);
    world.Present[1] = 1;
    WkW120VxdRun(&loader, data, 1);
    CHECK(world.Detects == 1 && world.Adds == 0);

    reset(0, 0);
    WkW120VxdRun(&loader, data, 1);
    CHECK(world.Adds == 1 && world.RegisteredCount == 1);
    CHECK(world.Registered[0].Address == &highestUserAddress);
}

static void testRefusal(void)
{
    WKW120_NAME name = { "NameC", 3, 0, -1 };
    const WKW120_ENTRY entry = {
        "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", &name, 1
    };
    static const unsigned short flags[] = {
        WKW120_FLAG_HELD, WKW120_FLAG_HELD | WKW120_FLAG_OPTION,
        WKW120_FLAG_HELD | WKW120_FLAG_XP_EXTRA
    };
    unsigned int i;
    int option, present;
    for (i = 0; i < sizeof(flags) / sizeof(flags[0]); ++i) {
        name.Flags = flags[i];
        for (option = 0; option <= 1; ++option) {
            for (present = -1; present <= 1; ++present) {
                reset(0, 0);
                world.Option = option;
                world.Present[3] = present;
                WkW120VxdRun(&loader, &entry, 1);
                CHECK(world.Detects == 1 && world.Adds == 0 && world.SetRegistered == 0);
                CHECK(!strcmp(world.LogBuf, present <= 0 ? "WKW120: refusing NameC\n" : ""));
            }
        }
    }
}

static void testRangeFamily(void)
{
    static const WKW120_NAME names[] = {
        { "NameA", 1, WKW120_FLAG_XP_EXTRA | WKW120_FLAG_RANGE, -1 },
        { "NameB", 2, WKW120_FLAG_XP_EXTRA | WKW120_FLAG_RANGE, -1 },
    };
    static const WKW120_ENTRY entry[] = {
        { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", names, 2 },
    };
    int option, other;
    for (option = 0; option <= 1; ++option) {
        for (other = -1; other <= 1; ++other) {
            reset(0, 0);
            world.Option = option;
            world.Present[2] = other;
            WkW120VxdRun(&loader, entry, 1);
            CHECK(world.Detects == 2);
            CHECK(world.Adds == (other == 0));
            CHECK(world.RegisteredCount == (other == 0 ? 2UL : 0UL));
            CHECK((world.Log && strstr(world.Log, "mixed range provider for NameA")) ==
                  (other != 0));
        }
    }
}

static void testGeneratedBindings(const char *const *names, unsigned int count, int optionOnly)
{
    unsigned int i;
    for (i = 0; i < count; ++i) {
        const WKW120_NAME *generated = NULL;
        unsigned short j;
        int option, present, platform;
        for (j = 0; j < WkW120EntryCount; ++j) {
            const WKW120_ENTRY *entry = &WkW120Entries[j];
            unsigned short k;
            if (strcmp(entry->Module, "ntoskrnl.exe") ||
                strcmp(entry->Library, WKW120_SUPPLEMENT))
                continue;
            for (k = 0; k < entry->Count; ++k)
                if (!strcmp(entry->Names[k].Name, names[i]))
                    generated = &entry->Names[k];
        }
        CHECK(generated != NULL && generated->Detect != 0);
        if (!generated || !generated->Detect)
            continue;
        if (optionOnly)
            CHECK((generated->Flags & (WKW120_FLAG_OPTION | WKW120_FLAG_HELD | WKW120_FLAG_REFUSED))
                  == WKW120_FLAG_OPTION);
        platform = (generated->Flags & WKW120_FLAG_PLATFORM) != 0;
        for (option = 0; option <= 2; ++option) {
            for (present = -1; present <= 1; ++present) {
                int qualified;
                for (qualified = -1; qualified <= 1; ++qualified) {
                    char diagnostic[128] = "";
                    int unverified = platform && option && present == 0 && qualified <= 0;
                    int binds = optionOnly && option && present == 0 && !unverified;
                    WKW120_NAME name = *generated;
                    const WKW120_ENTRY entry = {
                        "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", &name, 1
                    };
                    name.Detect = 1;
                    reset(0, 0);
                    world.Option = option;
                    world.Platform = qualified;
                    world.Present[1] = present;
                    WkW120VxdRun(&loader, &entry, 1);
                    CHECK(world.Detects == (!optionOnly || option));
                    CHECK(world.Adds == binds && world.SetRegistered == binds);
                    CHECK(world.RegisteredCount == (unsigned long)binds);
                    if (optionOnly ? !option : present <= 0)
                        snprintf(diagnostic, sizeof(diagnostic), "WKW120: refusing %s\n", names[i]);
                    else if (unverified)
                        snprintf(diagnostic, sizeof(diagnostic),
                            "WKW120: refusing unverified platform binding for %s\n", names[i]);
                    CHECK(!strcmp(world.LogBuf, diagnostic));
                }
            }
        }
    }
}

static void testGeneratedRefusals(void)
{
    static const char *const refused[] = {
        "KeReadStateMutex",
        "IoWMIDeviceObjectToInstanceName", "IoWMIExecuteMethod",
        "IoWMIHandleToInstanceName", "IoWMIOpenBlock", "IoWMIQueryAllData",
        "IoWMIQueryAllDataMultiple", "IoWMIQuerySingleInstance",
        "IoWMIQuerySingleInstanceMultiple", "IoWMISetNotificationCallback",
        "IoWMISetSingleInstance", "IoWMISetSingleItem"
    };
    static const char *const optionOnly[] = {
        "IoGetInitialStack", "MmAllocateMappingAddress", "MmFreeMappingAddress",
        "MmMapLockedPagesWithReservedMapping", "MmUnmapReservedMapping"
    };
    testGeneratedBindings(refused, sizeof(refused) / sizeof(refused[0]), 0);
    testGeneratedBindings(optionOnly, sizeof(optionOnly) / sizeof(optionOnly[0]), 1);
}

static void testPlatformGate(void)
{
    static const WKW120_NAME names[] = {
        { "A", 1, WKW120_FLAG_PLATFORM, 1 },
        { "B", 2, WKW120_FLAG_PLATFORM, 0 },
    };
    static const WKW120_ENTRY entry = {
        "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", names, 2
    };
    int mode;
    for (mode = -1; mode <= 1; ++mode) {
        reset(0, 0);
        world.Platform = mode;
        WkW120VxdRun(&loader, &entry, 1);
        if (mode > 0) {
            CHECK(world.Adds == 1 && world.RegisteredCount == 2);
        } else {
            CHECK(!world.Adds && !world.RegisteredCount && world.Frees == 1);
            CHECK(strstr(world.LogBuf, "platform binding for A") != NULL);
            CHECK(strstr(world.LogBuf, "platform binding for B") != NULL);
        }
    }
    reset(0, 0);
    world.Platform = 1;
    world.Present[1] = 1;
    WkW120VxdRun(&loader, &entry, 1);
    CHECK(!world.Adds && !world.RegisteredCount);
    reset(0, 0);
    world.Platform = 1;
    world.Present[2] = -1;
    WkW120VxdRun(&loader, &entry, 1);
    CHECK(!world.Adds && !world.RegisteredCount);
}

/* A reload of the supplement that no longer qualifies removes the table of
 * the four reserved-mapping names (and only that table) and registers
 * nothing for them; a reload that still qualifies keeps it. */
static void testReservationWithdrawal(void)
{
    static const char *const mapping = "MmAllocateMappingAddress";
    const WKW120_NAME *generated = NULL;
    unsigned short j, k;
    int before;
    for (j = 0; j < WkW120EntryCount; ++j) {
        const WKW120_ENTRY *entry = &WkW120Entries[j];
        if (strcmp(entry->Module, "ntoskrnl.exe") || strcmp(entry->Library, WKW120_SUPPLEMENT))
            continue;
        for (k = 0; k < entry->Count; ++k)
            if (!strcmp(entry->Names[k].Name, mapping))
                generated = &entry->Names[k];
    }
    CHECK(generated != NULL);
    if (generated) {
        WKW120_NAME name = *generated;
        const WKW120_ENTRY entry = {
            "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", &name, 1
        };
        name.Detect = 1;
        reset(0, 0);
        world.Option = 1;
        world.Platform = 1;
        world.Present[1] = 0;
        WkW120VxdRun(&loader, &entry, 1);
        CHECK(world.Adds == 1 && world.Removes == 0 && world.RegisteredCount == 1);
        /* Still qualified: nothing is removed (the two tables stay listed). */
        reset(0, 0);
        world.Option = 1;
        world.Platform = 1;
        world.Present[1] = 0;
        WkW120VxdRun(&loader, &entry, 1);
        CHECK(world.Removes == 0 && world.Adds == 1);
        /* No longer qualified: the table goes and nothing is registered. */
        reset(0, 0);
        world.Option = 1;
        world.Platform = 0;
        world.Present[1] = 0;
        WkW120VxdRun(&loader, &entry, 1);
        before = world.Removes;
        CHECK(before == 2 && world.Adds == 0 && world.RegisteredCount == 0);
        /* Nothing is left to remove. */
        reset(0, 0);
        world.Option = 1;
        world.Platform = 0;
        world.Present[1] = 0;
        WkW120VxdRun(&loader, &entry, 1);
        CHECK(world.Removes == 0 && world.Adds == 0);
    }
}

static void test98Corrections(void)
{
    static const char *const names[] = {
        "KeAcquireSpinLockRaiseToSynch", "KeDelayExecutionThread", "KeWaitForMutexObject",
        "SeSinglePrivilegeCheck"
    };
    unsigned i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        const WKW120_NAME *generated = NULL;
        const char *module = i == 0 ? "hal.dll" : "ntoskrnl.exe";
        unsigned short j;
        int option, present;

        for (j = 0; j < WkW120EntryCount; ++j) {
            const WKW120_ENTRY *entry = &WkW120Entries[j];
            unsigned short k;
            if (strcmp(entry->Module, module) || strcmp(entry->Library, WKW120_SUPPLEMENT))
                continue;
            for (k = 0; k < entry->Count; ++k)
                if (!strcmp(entry->Names[k].Name, names[i]))
                    generated = &entry->Names[k];
        }
        CHECK(generated != NULL && generated->Detect != 0);
        if (!generated || !generated->Detect)
            continue;
        if (i == 0)
            CHECK(generated->Flags == WKW120_FLAG_XP_EXTRA);
        else if (i == 1)
            CHECK(generated->Flags == (WKW120_FLAG_XP_EXTRA | WKW120_FLAG_SCOPED));
        else if (i == 3)
            CHECK(generated->Flags == WKW120_FLAG_XP_EXTRA);
        else
            CHECK(!(generated->Flags & WKW120_FLAG_HELD));
        for (option = 0; option <= 1; ++option) {
            for (present = -1; present <= 1; ++present) {
                int keep = (i == 0 || i >= 2) && present == 0;
                WKW120_NAME name = *generated;
                const WKW120_ENTRY entry = {
                    module, WKW120_SUPPLEMENT, "WkW120Initialize", &name, 1
                };
                name.Detect = 1;
                reset(0, 0);
                world.Option = option;
                world.Present[1] = present;
                WkW120VxdRun(&loader, &entry, 1);
                CHECK(world.Detects == 1);
                CHECK(world.Adds == keep && world.SetRegistered == keep);
                CHECK(world.RegisteredCount == (unsigned long)keep);
                if (keep && world.RegisteredCount) {
                    CHECK(!strcmp(world.Registered[0].Name, names[i]));
                    CHECK(!strcmp(world.Registered[0].Module, module));
                    CHECK(world.Registered[0].Address == tResolve(NULL, 0, names[i]));
                }
                if (i == 1 || (i == 0 && present != 0)) {
                    char native;
                    void *nativeAddress = present == 1 ? &native : NULL;
                    /* Model name lookup in the loader: a registered alias
                     * takes precedence over the existing native address. */
                    void *binding = world.Adds ? world.Registered[0].Address : nativeAddress;
                    CHECK(binding == nativeAddress && world.Frees == 1);
                }
            }
        }
    }
}

static void testRemoveLockFamily(void)
{
    static const WKW120_NAME locks[] = {
        { "IoAcquireRemoveLockEx", 1, WKW120_FLAG_REMOVE_LOCK, -1 },
        { "IoInitializeRemoveLockEx", 2, WKW120_FLAG_REMOVE_LOCK, -1 },
        { "IoReleaseRemoveLockAndWaitEx", 3, WKW120_FLAG_REMOVE_LOCK, 0 },
        { "IoReleaseRemoveLockEx", 4, WKW120_FLAG_REMOVE_LOCK, -1 },
    };
    static const char *const names[] = {
        "IoAcquireRemoveLockEx", "IoInitializeRemoveLockEx",
        "IoReleaseRemoveLockAndWaitEx", "IoReleaseRemoveLockEx"
    };
    static const WKW120_ENTRY list[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", locks, 4 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 },
        { "hal.dll", WKW120_SUPPLEMENT, "WkW120Initialize", halNames, 1 },
    };
    int option, wait;
    for (option = 0; option <= 2; ++option) {
        for (wait = -1; wait <= 1; ++wait) {
            reset(0, 0);
            world.Option = option;
            world.Present[1] = world.Present[2] = world.Present[4] = 1;
            world.Present[3] = wait;
            WkW120VxdRun(&loader, list, 2);
            CHECK(world.Adds == (option && wait == 0));
            CHECK(world.RegisteredCount == (option && wait == 0 ? 4UL : 0UL));
            if (option && !wait) CHECK(addedIs(0, "ntoskrnl.exe", names, 4));
        }
    }
    reset(0, 0);
    world.Option = 2;
    world.Present[1] = world.Present[2] = 1;
    world.Present[4] = -1;
    WkW120VxdRun(&loader, list, 2);
    CHECK(!world.Adds && !world.RegisteredCount && !world.CommittedLevel);

    reset(0, 0);
    world.FailAddAt = 2;
    world.Option = 2;
    world.Present[1] = world.Present[2] = world.Present[4] = 1;
    WkW120VxdRun(&loader, list, 3);
    CHECK(world.Adds == 2 && world.Removes == 1 && !world.RegisteredCount);
}

static int nativeLockBinds;
static char nativeRelease, kmdfWait;

static int WKW120_STDCALL lockAtPassive(void) { return 1; }
static void *WKW120_STDCALL lockCurrentThread(void) { return NULL; }
static void WKW120_STDCALL lockYield(void) { CHECK(0); }
static void *WKW120_STDCALL lockLookup(const char *name)
{
    CHECK(!strcmp(name, "IoReleaseRemoveLockAndWaitEx"));
    return &kmdfWait;
}
static void *tNativeLockRelease(void)
{
    ++nativeLockBinds;
    return &nativeRelease;
}
static long tKmdfWaitDetect(void *ctx, unsigned short detector)
{
    unsigned long i;
    CHECK(detector == 3);
    (void)ctx;
    for (i = 0; i < world.RegisteredCount; ++i)
        if (!strcmp(world.Registered[i].Name, "IoReleaseRemoveLockAndWaitEx")) return 1;
    return 0;
}
/* The own route maps its images only on the first passive call, never at
 * publication; these tests stop before any call. */
static long WK_CDECL tLoadOwn(int framework, const char *path, unsigned long *module)
{
    (void)framework; (void)path; (void)module;
    CHECK(0);
    return -1;
}

static long tAddKmdfWait(void *ctx, unsigned long *table, const char *module, unsigned long functions,
    unsigned long names, unsigned long base, const char **list, const unsigned short *ordinals, void **addresses)
{
    CHECK(!strcmp(module, "wdfldr.sys") || names == 0 ||
        (names == 1 && !strcmp(list[0], "IoReleaseRemoveLockAndWaitEx") && addresses[0] == &kmdfWait));
    return tAdd(ctx, table, module, functions, names, base, list, ordinals, addresses);
}

static void testKmdfRemoveLockRouting(void)
{
    static const WKW120_NAME names[] = {
        { "IoAcquireRemoveLockEx", 1, WKW120_FLAG_REMOVE_LOCK, -1 },
        { "IoInitializeRemoveLockEx", 2, WKW120_FLAG_REMOVE_LOCK, -1 },
        { "IoReleaseRemoveLockAndWaitEx", 3, WKW120_FLAG_REMOVE_LOCK, 0 },
        { "IoReleaseRemoveLockEx", 4, WKW120_FLAG_REMOVE_LOCK, -1 },
        { "Other", 5, WKW120_FLAG_OPTION, -1 },
        { "Held", 6, WKW120_FLAG_OPTION | WKW120_FLAG_HELD, -1 },
    };
    static const WKW120_ENTRY list[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", names, 6 },
    };
    static const WKW120_KMDF_API api = {
        lockLookup, lockAtPassive, NULL, NULL, lockCurrentThread, lockYield
    };
    static const WKW120_LOADER kmdfLoader = {
        &world, tAlloc, tFree, tLoad, tResolve, tKmdfWaitDetect, tAddKmdfWait,
        tRemove, tFreeLib, tLog, tReadOption, tNativeAddress, 0, 0
    };
    static const WKW120_KMDF_LOADER platform = {
        &kmdfLoader, NULL, NULL, tNativeLockRelease, tLoadOwn, NULL
    };
    int native, option;
    testKmdfApi = &api;
    for (native = 0; native <= 1; ++native) {
        for (option = 0; option <= 2; ++option) {
            int adapter = native && !option;
            unsigned long supplement;
            reset(0, 0);
            world.Option = WKW120_KMDF_OPTION + option;
            world.Present[1] = world.Present[2] = world.Present[4] = native;
            world.Present[6] = 1;
            supplement = WkW120VxdRun(&loader, list, 1);
            CHECK(supplement != 0 && world.Adds == 1);
            CHECK(world.RegisteredCount == (adapter ? 1UL : 5UL));
            if (world.RegisteredCount)
                CHECK(!strcmp(world.Registered[world.RegisteredCount - 1].Name, "Other"));
            nativeLockBinds = 0;
            /* Stop at the loader table, after the KMDF table decision, so
             * that each boot can start fresh. */
            world.FailAddAt = 3;
            CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\Kit\\KMDF\\B\\", NULL, 0));
            WkW120KmdfPublish(supplement, 0, &names[2], 1);
            CHECK(nativeLockBinds == adapter);
            CHECK(world.Adds == 3 && world.AddCount[1] == (unsigned long)adapter);
        }
    }
    testKmdfApi = NULL;
}

/* Every refusal of the KMDF publication is logged with its step and name.
 * A run whose supplement registration stopped (a VxD list naming a form the
 * staged WKW120.SYS lacks, as a 98 SE reading found) hands back no
 * supplement; the publication said nothing then. */
static void *WKW120_STDCALL missingLookup(const char *name) { (void)name; return NULL; }
static void testKmdfPublishRefusalsLogged(void)
{
    static const WKW120_NAME names[] = {
        { "KeQueryActiveProcessors", 0, 0, -1 },
    };
    static const WKW120_KMDF_API api = {
        missingLookup, lockAtPassive, NULL, NULL, lockCurrentThread, lockYield
    };
    static const WKW120_KMDF_LOADER platform = {
        &loader, NULL, NULL, tNativeLockRelease, tLoadOwn, NULL
    };
    reset(0, 0);
    CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\Kit\\KMDF\\B\\", NULL, 0));
    WkW120KmdfPublish(0, 0, names, 1);
    CHECK(world.Log && strstr(world.Log, "KMDF publication skipped: no registered supplement") != NULL);
    CHECK(!world.Adds);

    reset(0, 0);
    testKmdfApi = &api;
    CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\Kit\\KMDF\\B\\", NULL, 0));
    WkW120KmdfPublish(10, 0, names, 1);
    CHECK(world.Log && strstr(world.Log,
        "KMDF publication failed at the supplement's form of KeQueryActiveProcessors") != NULL);
    CHECK(!world.Adds);
    testKmdfApi = NULL;
}

/* For the internal compatibility tier, completeness skips record 0109
 * refusals (maintainers: "Level, skip refused"). Those names are still
 * refused at load and logged. A question 502 hold (HELD alone) still
 * keeps the set incomplete. */
static void testRefusedOutsideGate(void)
{
    static const WKW120_NAME refused[] = {
        { "NameA", 1, 0, -1 },
        { "NameR", 2, WKW120_FLAG_HELD | WKW120_FLAG_REFUSED, -1 },
    };
    static const WKW120_NAME held[] = {
        { "NameA", 1, 0, -1 },
        { "NameR", 2, WKW120_FLAG_HELD, -1 },
    };
    static const char *const kept[] = { "NameA" };
    const WKW120_ENTRY withRefused[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", refused, 2 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 },
    };
    const WKW120_ENTRY withHeld[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", held, 2 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 },
    };
    int option;
    for (option = 1; option <= 2; ++option) {
        reset(0, 0);
        world.Option = option;
        WkW120VxdRun(&loader, withRefused, 2);
        CHECK(world.Adds == 1 && world.RegisteredCount == 1);
        CHECK(addedIs(0, "ntoskrnl.exe", kept, 1));
        CHECK(!strcmp(world.Registered[0].Name, "NameA"));
        CHECK(world.CommittedLevel == (option == 2 ? 0x600UL : 0x120UL));
        CHECK(strstr(world.LogBuf, "WKW120: refusing NameR") != NULL);

        reset(0, 0);
        world.Option = option;
        WkW120VxdRun(&loader, withHeld, 2);
        CHECK(world.Adds == 1 && world.RegisteredCount == 1 && addedIs(0, "ntoskrnl.exe", kept, 1));
    }
}

static void tier600(void)
{
    static const WKW120_NAME extra[] = {
        { "NameNew", 9, WKW120_FLAG_600, -1 },
        { "NameNative", 10, WKW120_FLAG_600, -1 },
    };
    static const WKW120_ENTRY list[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", oneName, 1 },
        { "hal.dll", WKW120_SUPPLEMENT, "WkW120Initialize", halNames, 1 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", extra, 2 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 },
    };
    static const char *newName[] = { "NameNew" };
    int option, mode;
    for (option = 0; option <= 2; ++option) {
        memset(&world, 0, sizeof(world));
        world.Option = option;
        world.Present[10] = 1;
        WkW120VxdRun(&loader, list, 4);
        CHECK(world.Loads == 1 && world.Inits == 1 && world.SetOptionValue == (unsigned long)option);
        CHECK(world.Detects == (option == 2 ? 4 : 2) && world.DetectsAtFirstAdd == world.Detects);
        CHECK(world.Adds == 2 + (option == 2));
        if (option == 2) CHECK(addedIs(2, "ntoskrnl.exe", newName, 1));
        CHECK(world.CommittedLevel == (option == 2 ? 0x600UL : option ? 0x120UL : 0));
    }
    for (mode = 0; mode < 3; ++mode) {
        memset(&world, 0, sizeof(world));
        world.Option = 2;
        world.Present[10] = 1;
        if (mode == 0) world.Present[10] = -1;
        if (mode == 1) world.InitStatus = -1;
        if (mode >= 2) world.FailAddAt = mode + 1;
        WkW120VxdRun(&loader, list, 4);
        if (mode == 0) {
            CHECK(world.Adds == 3 && addedIs(2, "ntoskrnl.exe", newName, 1));
            CHECK(world.CommittedLevel == 0);
            CHECK(world.Frees == 0 && world.RegisteredCount == 3);
        } else {
            CHECK(world.Frees == 1 && world.SetRegistered == 0 && world.Outstanding == 0);
            CHECK(world.Adds == (mode == 1 ? 0 : mode + 1));
            CHECK(world.Removes == (mode == 1 ? 0 : mode));
        }
    }
}

static void testRequiredVersionForms(void)
{
    static const WKW120_NAME version[] = { { "RtlGetVersion", 9, WKW120_FLAG_OPTION, -1 } };
    static const WKW120_ENTRY list[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", oneName, 1 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", version, 1 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 },
    };
    int option;
    for (option = 1; option <= 2; ++option) {
        reset(0, 0);
        world.Option = option;
        world.Present[9] = -1;
        WkW120VxdRun(&loader, list, 3);
        CHECK(world.CommittedLevel == 0 && world.RegisteredCount == 1);
    }
}

static void testNativeWorkQueue(void)
{
    static const WKW120_NAME queue[] = { { "IoQueueWorkItem", 1, WKW120_FLAG_WORK_QUEUE, -1 } };
    static const WKW120_NAME extended[] = {
        { "IoQueueWorkItemEx", 9, WKW120_FLAG_600 | WKW120_FLAG_WORK_EXTENDED, -1 }
    };
    static const WKW120_ENTRY list[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", queue, 1 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", extended, 1 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 },
        { "hal.dll", WKW120_SUPPLEMENT, "WkW120Initialize", halNames, 1 },
    };
    reset(0, 0);
    world.Option = 2;
    world.Present[1] = 1;
    world.NativeQueue = (void *)0x1234;
    WkW120VxdRun(&loader, list, 3);
    CHECK(world.BoundQueue == world.NativeQueue && world.RegisteredCount == 2);
    CHECK(world.CommittedLevel == 0x600);
    reset(0, 0);
    world.Option = 2;
    world.Present[1] = 1;
    WkW120VxdRun(&loader, list, 3);
    CHECK(world.RegisteredCount == 0 && world.CommittedLevel == 0);
    reset(0, 0);
    world.Option = 2;
    world.FailAddAt = 3;
    world.FailRemoveAt = 1;
    WkW120VxdRun(&loader, list, 4);
    CHECK(world.RegisteredCount == 2 && world.SetRegistered && world.CommittedLevel == 0);
    CHECK(!strcmp(world.Registered[0].Name, "IoQueueWorkItem") &&
        !strcmp(world.Registered[1].Name, "IoQueueWorkItemEx"));
}

static void testDeviceEject(void)
{
    static const WKW120_NAME ejectName[] = {
        { "IoRequestDeviceEjectEx", 1, WKW120_FLAG_600 | WKW120_FLAG_DEVICE_EJECT, -1 },
    };
    static const WKW120_ENTRY list[] = {
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", ejectName, 1 },
        { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 },
    };
    static const struct {
        int Option, Present, Available, Probes, Count;
        unsigned long Level;
    } cases[] = {
        { 0, 0, 1, 0, 0, 0 },
        { 1, 0, 1, 0, 0, 0 },
        { 2, 0, 0, 1, 0, 0 },
        { 2, 0, 1, 1, 1, 0x600 },
        { 2, 1, 1, 0, 0, 0 },
        { 2, -1, 1, 0, 0, 0 },
        { 2, 0, -1, 1, 0, 0 },
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        reset(0, 0);
        world.Option = cases[i].Option;
        world.Present[1] = cases[i].Present;
        ejectAvailable = cases[i].Available;
        ejectChecks = 0;
        WkW120VxdRun(&loader, list, 2);
        CHECK(ejectChecks == cases[i].Probes);
        CHECK(world.RegisteredCount == (unsigned long)cases[i].Count);
        CHECK(world.CommittedLevel == cases[i].Level);
        if (world.RegisteredCount)
            CHECK(!strcmp(world.Registered[0].Name, ejectName[0].Name));
    }
}

static void testKmdfFormsBeforePublication(void)
{
    static const WKW120_KMDF_LOADER platform = { .Loader = &loader, .LoadOwn = tLoadOwn };
    reset(0, 0);
    world.Option = WKW120_KMDF_OPTION;
    CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\Kit\\KMDF\\B\\", NULL, 0));
    CHECK(WkW120VxdRun(&loader, entriesOpt, 3) != 0);
    CHECK(world.Loads == 1 && world.Detects == 8);
    CHECK(world.SetRegistered == 1 && world.SetOptions == 1 && world.SetOptionValue == 1);
}

/* Capture the core's first per-entry state array when it is released. */
static void testResourceCompositeAndEjectGate(void)
{
    static const char *targets[] = {
        "ExEnterCriticalRegionAndAcquireResourceExclusive",
        "ExEnterCriticalRegionAndAcquireResourceShared",
        "ExReleaseResourceAndLeaveCriticalRegion",
        "IoRequestDeviceEject"
    };
    WKW120_ENTRY list[2];
    WKW120_NAME names[4];
    unsigned e, n, k, count = 0;
    int platform, native;
    for (e = 0; e < WkW120EntryCount; ++e) {
        for (n = 0; n < WkW120Entries[e].Count; ++n) {
            const WKW120_NAME *name = &WkW120Entries[e].Names[n];
            for (k = 0; k < 4; ++k) {
                if (strcmp(targets[k], name->Name)) continue;
                names[k] = *name;
                names[k].Detect = (unsigned short)(k + 1);
                ++count;
            }
        }
    }
    CHECK(count == 4);
    if (count != 4) return;
    list[0] = (WKW120_ENTRY){ "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", names, 4 };
    list[1] = (WKW120_ENTRY){ "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", levelName, 1 };
    for (platform = 0; platform <= 1; ++platform) {
        for (native = -1; native <= 1; ++native) {
            reset(0, 0);
            world.Option = 2;
            world.Platform = platform;
            world.Present[4] = native;
            captureCount = 4;
            memset(capturedDetections, 0xff, sizeof(capturedDetections));
            WkW120VxdRun(&loader, list, 2);
            captureCount = 0;
            CHECK(world.CommittedLevel == (platform ? 0x600UL : 0));
            CHECK(world.RegisteredCount == (platform ? 3UL : 0));
            for (n = 0; n < 3; ++n) {
                const char *logged = strstr(world.LogBuf, names[n].Name);
                CHECK(capturedDetections[n] == (platform ? 0 : 3)); /* absent / inapplicable */
                CHECK((logged != NULL) == !platform);
                if (logged) CHECK(strstr(logged + strlen(names[n].Name), names[n].Name) == NULL);
            }
            /* A native export stays present; unknown is distinct from
             * a detected absence of a name the supplement refuses. */
            CHECK(capturedDetections[3] == (native < 0 ? 2 : native ? 1 : 3));
            CHECK((strstr(world.LogBuf, names[3].Name) != NULL) == (native <= 0));
        }
    }
}

static void testTargetChangePublication(void)
{
    static const char target[] = "IoReportTargetDeviceChangeAsynchronous";
    WKW120_NAME name;
    WKW120_ENTRY entry = { "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", &name, 1 };
    unsigned e, n, found = 0;
    int option, bridge, kmdf;
    for (e = 0; e < WkW120EntryCount; ++e)
        for (n = 0; n < WkW120Entries[e].Count; ++n)
            if (!strcmp(WkW120Entries[e].Names[n].Name, target)) {
                name = WkW120Entries[e].Names[n];
                ++found;
            }
    CHECK(found == 1);
    if (found != 1) return;
    CHECK(name.Flags == (WKW120_FLAG_OPTION | WKW120_FLAG_PLATFORM | WKW120_FLAG_REFUSED));
    name.Detect = 1;
    for (option = 0; option <= 2; ++option) {
        for (bridge = 0; bridge <= 1; ++bridge) {
            for (kmdf = 0; kmdf <= 1; ++kmdf) {
                int publish = option && bridge;
                reset(0, 0);
                world.Option = option + kmdf * WKW120_KMDF_OPTION;
                world.Platform = bridge;
                WkW120VxdRun(&loader, &entry, 1);
                CHECK(world.RegisteredCount == (unsigned long)publish);
                if (world.RegisteredCount) CHECK(!strcmp(world.Registered[0].Name, target));
                CHECK((strstr(world.LogBuf, target) != NULL) == !publish);
            }
        }
    }
}

/* Record 0090's 98-family forms: each its own detector in the generated
 * list, an XP addition registered by default where its detector reports
 * the import undefined, withheld where it binds or cannot tell. */
static void testRecord0090Forms(void)
{
    static const char *const names[][2] = {
        { "hal.dll", "ExTryToAcquireFastMutex" },
        { "ntoskrnl.exe", "RtlLargeIntegerDivide" },
        { "ntoskrnl.exe", "ExUuidCreate" },
    };
    unsigned i, e, n;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        WKW120_NAME name;
        WKW120_ENTRY entry;
        unsigned found = 0;
        int option, detection;
        for (e = 0; e < WkW120EntryCount; ++e)
            for (n = 0; n < WkW120Entries[e].Count; ++n)
                if (!strcmp(WkW120Entries[e].Names[n].Name, names[i][1])) {
                    name = WkW120Entries[e].Names[n];
                    entry = WkW120Entries[e];
                    ++found;
                }
        CHECK(found == 1);
        if (found != 1) continue;
        CHECK(!strcmp(entry.Module, names[i][0]) && !strcmp(entry.Library, WKW120_SUPPLEMENT));
        CHECK(name.Flags == WKW120_FLAG_XP_EXTRA && name.Detect == 330 + i && name.Requires == -1);
        name.Detect = 1;
        entry.Names = &name;
        entry.Count = 1;
        for (option = 0; option <= 1; ++option) {
            for (detection = -1; detection <= 1; ++detection) {
                reset(0, 0);
                world.Option = option;
                world.Present[1] = detection;
                WkW120VxdRun(&loader, &entry, 1);
                CHECK(world.Detects == 1);
                CHECK(world.RegisteredCount == (unsigned long)(detection == 0));
                if (world.RegisteredCount) {
                    CHECK(!strcmp(world.Registered[0].Name, names[i][1]));
                    CHECK(!strcmp(world.Registered[0].Module, names[i][0]));
                }
            }
        }
    }
}

static void testFormatterReplacement(void)
{
    static const WKW120_NAME names[] = { { "_snprintf", 0, WKW120_FLAG_REPLACE, -1 } };
    static const char *const expected[] = { "_snprintf" };
    WKW120_ENTRY list[4];
    int option, fail;
    memcpy(list, entriesOpt, sizeof(entriesOpt));
    list[3] = list[2];
    list[3].Names = names;
    for (option = 0; option <= 1; ++option) {
        for (fail = 0; fail <= 2; ++fail) {
            int last = 2;
            reset(0, 0);
            world.Option = option;
            world.Present[3] = 1;
            if (fail == 1) world.FailAddAt = last + 1;
            if (fail == 2) world.NoHandleAt = last + 1;
            WkW120VxdRun(&loader, list, 4);
            CHECK(world.Adds == last + 1);
            CHECK(world.Removes == 0 && world.Frees == 0 && world.SetRegistered == 1);
            if (fail) {
                CHECK(strstr(world.LogBuf, "table of _snprintf") != NULL);
                CHECK(world.RegisteredCount && strcmp(world.Registered[world.RegisteredCount - 1].Name, "_snprintf"));
            } else {
                CHECK(addedIs(last, "ntoskrnl.exe", expected, 1));
                CHECK(world.RegisteredCount && !strcmp(world.Registered[world.RegisteredCount - 1].Name, "_snprintf"));
            }
        }
    }
}

/* The flags the generated table gives an ntoskrnl name of the supplement. */
static unsigned long generatedFlags(const char *wanted)
{
    unsigned long e, n;
    for (e = 0; e < WkW120EntryCount; ++e) {
        const WKW120_ENTRY *entry = &WkW120Entries[e];
        if (strcmp(entry->Module, "ntoskrnl.exe") || strcmp(entry->Library, "WKW120.SYS"))
            continue;
        for (n = 0; n < entry->Count; ++n)
            if (!strcmp(entry->Names[n].Name, wanted) &&
                !(entry->Names[n].Flags & WKW120_FLAG_THREAD_GROUP))
                return entry->Names[n].Flags;
    }
    CHECK(!"a name of the supplement's table");
    return 0;
}

static void testSecurityVersionRegistration(void)
{
    static WKW120_NAME names[] = {
        { "IoAcquireRemoveLockEx", 1, WKW120_FLAG_HELD, -1 },
        { "ObGetObjectSecurity", 2, WKW120_FLAG_FE_OPTION, -1 },
        { "ObReleaseObjectSecurity", 3, WKW120_FLAG_FE_OPTION, -1 },
        { "PsGetVersion", 4, 0, -1 },   /* flags from the generated table */
        { "MmHighestUserAddress", 5, 0, -1 },
    };
    static const WKW120_ENTRY entry = {
        "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", names, 5
    };
    int present, option;
    names[3].Flags = generatedFlags("PsGetVersion");
    for (present = -1; present <= 1; ++present) {
        for (option = 0; option <= 1; ++option) {
            reset(0, 0);
            highestUserAddress = 0x7fffffffUL;
            world.Present[1] = present;
            world.Option = option;
            WkW120VxdRun(&loader, &entry, 1);
            CHECK(world.RegisteredCount == (present == 1 || option ? 4UL : 2UL));
            CHECK(highestUserAddress == (present == 1 ? 0xbfffffffUL : 0x7fffffffUL));

            /* The first edition takes PsGetVersion and the user address as
             * the later ones do; its security pair stays under the option. */
            reset(0, 0);
            highestUserAddress = 0x7fffffffUL;
            world.Present[1] = present;
            world.Option = option;
            firstEdition = 1;
            WkW120VxdRun(&loader, &entry, 1);
            firstEdition = 0;
            CHECK(world.RegisteredCount == (option ? 4UL : 2UL));
            CHECK(highestUserAddress == 0xbfffffffUL);

            /* An older supplement refuses PsGetVersion without the option:
             * on the later editions too it is then not published. */
            reset(0, 0);
            highestUserAddress = 0x7fffffffUL;
            world.Present[1] = present;
            world.Option = option;
            olderSupplement = 1;
            WkW120VxdRun(&loader, &entry, 1);
            olderSupplement = 0;
            CHECK(world.RegisteredCount == (option ? (present == 1 ? 3UL + 1 : 4UL) :
                                            present == 1 ? 3UL : 1UL));
        }
    }
    highestUserAddress = 0x7fffffffUL;
}

static void testCallersAddressRegistration(void)
{
    static const WKW120_NAME names[] = {
        { "IoAcquireRemoveLockEx", 1, WKW120_FLAG_HELD, -1 },
        { "RtlGetCallersAddress", 2, WKW120_FLAG_SE_LATER | WKW120_FLAG_XP_EXTRA, -1 },
    };
    static const WKW120_ENTRY entry = {
        "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", names, 2
    };
    int option;

    for (option = 0; option <= 1; ++option) {
        reset(0, 0);
        world.Option = option;
        WkW120VxdRun(&loader, &entry, 1);
        CHECK(world.RegisteredCount == 0);

        reset(0, 0);
        world.Option = option;
        world.Present[1] = 1;
        WkW120VxdRun(&loader, &entry, 1);
        CHECK(world.RegisteredCount == 1 && !strcmp(world.Registered[0].Name, "RtlGetCallersAddress"));

        reset(0, 0);
        world.Option = option;
        world.Present[1] = 1;
        world.Present[2] = 1;
        WkW120VxdRun(&loader, &entry, 1);
        CHECK(world.RegisteredCount == 0);

        /* The first edition takes it without the remove-lock marker. */
        reset(0, 0);
        world.Option = option;
        firstEdition = 1;
        WkW120VxdRun(&loader, &entry, 1);
        firstEdition = 0;
        CHECK(world.RegisteredCount == 1 && !strcmp(world.Registered[0].Name, "RtlGetCallersAddress"));
    }
}

static unsigned WKW120_STDCALL tThreadActivate(void)
{
    CHECK(world.ThreadPrepares == 1);
#ifndef WK_W120_THREAD_CANDIDATE
    CHECK(world.Adds == world.ThreadAddAt);
#endif
    ++world.ThreadActivates;
    return !world.FailActivate;
}

static unsigned WKW120_STDCALL tThreadReady(void)
{
    CHECK(world.ThreadActivates == 1);
    ++world.ThreadReadyChecks;
    return !world.FailReady;
}

static int WK_CDECL tPrepareThread(void *ctx, unsigned long module,
    WKW120_THREAD_STATE_FN *activate, WKW120_THREAD_STATE_FN *ready)
{
    CHECK(ctx == &world && module == 0x12345678 && world.Inits == 1);
    CHECK(world.ThreadAliases == WKW120_THREAD_COUNT);
    world.ThreadAddAt = world.Adds + 1;
    ++world.ThreadPrepares;
    *activate = tThreadActivate;
    *ready = world.MissingStateCallback ? NULL : tThreadReady;
    return !world.FailPrepare;
}

static void testThreadGroup(void)
{
    static const char *const names[] = {
        "KeWaitForMultipleObjects", "KeWaitForSingleObject",
        "ObReferenceObjectByHandle", "ObReferenceObjectByPointer",
        "ObfDereferenceObject", "ObfReferenceObject", "PsCreateSystemThread",
        "PsTerminateSystemThread", "ZwClose", "ZwWaitForSingleObject",
    };
    static const struct {
        int Option, Failure, Adds, Removes, Activates, Count;
        unsigned long Level;
    } cases[] = {
        {0, 0, 1, 0, 0, 1, 0}, {4, 0, 1, 0, 0, 1, 0},
        {1, 0, 2, 0, 1, 11, 0x120}, {2, 0, 2, 0, 1, 11, 0x600},
        {5, 0, 2, 0, 1, 11, 0x120}, {6, 0, 2, 0, 1, 11, 0x600},
        {1, 1, 1, 0, 0, 1, 0x120},   /* invalid native profile or preparation */
        {1, 2, 1, 0, 0, 1, 0x120},   /* private alias missing */
        {1, 3, 2, 0, 0, 1, 0x120},   /* AddTable failure without handle */
        {1, 4, 2, 0, 0, 1, 0x120},   /* nominal success without handle */
        {1, 5, 2, 1, 1, 1, 0x120},   /* activation failed, rollback succeeds */
        {1, 6, 2, 1, 1, 11, 0x120},  /* known full table survives rollback */
        {1, 7, 2, 0, 1, 11, 0x120},  /* level insertion must never be attempted */
        {1, 8, 1, 0, 0, 1, 0x120},   /* allocation failure */
        {1, 9, 2, 1, 0, 1, 0x120},   /* AddTable error with handle, rollback fails */
        {1, 10, 2, 1, 1, 1, 0x120},  /* activation did not make the sidecar ready */
        {2, 11, 2, 0, 1, 11, 0},     /* unknown ordinary 6.00 prerequisite */
        {1, 12, 2, 1, 0, 1, 0x120},  /* AddTable error with handle, rollback succeeds */
        {1, 13, 2, 0, 1, 11, 0x120}, /* a zero-handle third insertion must not be reached */
        {1, 14, 1, 0, 0, 1, 0x120},  /* one name missing from the generated group */
    };
    static const WKW120_NAME tier[] = { { "Tier600", 10, WKW120_FLAG_600, -1 } };
    WKW120_ENTRY list[4];
    WKW120_NAME invalid[WKW120_THREAD_COUNT];
    WKW120_LOADER primary = loader;
    unsigned i, e;
    int found = 0;

    primary.PrepareThreadGroup = tPrepareThread;
    for (e = 0; e + 1 < WkW120EntryCount; ++e)
        if (WkW120Entries[e].Names[0].Flags & WKW120_FLAG_THREAD_GROUP) {
            ++found;
            list[1] = WkW120Entries[e];
            list[2] = WkW120Entries[e + 1];
        }
    CHECK(found == 1);
    if (found != 1) return;
    CHECK(list[1].Count == WKW120_THREAD_COUNT && list[2].Names[0].Flags == WKW120_FLAG_LEVEL);
    list[0] = (WKW120_ENTRY){ "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", oneName, 1 };
    list[3] = (WKW120_ENTRY){ "ntoskrnl.exe", WKW120_SUPPLEMENT, "WkW120Initialize", tier, 1 };
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        unsigned mode = cases[i].Failure;
        reset(0, 0);
        world.Option = cases[i].Option;
        world.FailPrepare = mode == 1;
        world.MissingName = mode == 2 ? "WkW120Thread_ObReferenceObjectByPointer" : NULL;
        world.FailAddAt = mode == 3 || mode == 9 || mode == 12 ? 2 : mode == 7 ? 3 : 0;
        world.FailedAddHandle = mode == 9 || mode == 12;
        world.NoHandleAt = mode == 4 ? 2 : mode == 13 ? 3 : 0;
        world.FailActivate = mode == 5 || mode == 6;
        world.FailRemoveAt = mode == 6 || mode == 9;
        world.FailReady = mode == 10;
        world.FailAllocAt = mode == 8 ? 10 : 0;
        world.Present[10] = mode == 11 ? -1 : 0;
        list[1].Count = mode == 14 ? WKW120_THREAD_COUNT - 1 : WKW120_THREAD_COUNT;
        CHECK(WkW120VxdRun(&primary, list, mode == 11 ? 4 : 3) == 0x12345678);
        CHECK(world.Frees == 0 && world.Adds == cases[i].Adds && world.Removes == cases[i].Removes);
        CHECK(world.ThreadActivates == cases[i].Activates);
        CHECK(world.CommittedLevel == cases[i].Level && world.SetRegistered == 1);
        CHECK(world.RegisteredCount == (unsigned long)cases[i].Count);
        CHECK(world.Registered[0].Name && !strcmp(world.Registered[0].Name, "NameB"));
        CHECK(world.Detects == (mode == 11 ? 2 : 1));
        if (world.RegisteredCount == 1 + WKW120_THREAD_COUNT) {
            unsigned k;
            CHECK(addedIs(1, "ntoskrnl.exe", names, WKW120_THREAD_COUNT));
            for (k = 0; k < WKW120_THREAD_COUNT; ++k)
                CHECK(!strcmp(world.Registered[k + 1].Name, names[k]));
        }
        if (!world.ThreadPrepares || mode == 1 || mode == 5 || mode == 10 || mode == 12)
            CHECK(world.Outstanding == 4); /* ordinary arrays and snapshot only */
        else if (mode == 3 || mode == 4 || mode == 6 || mode == 9)
            CHECK(world.Outstanding == 7); /* uncertain or surviving table remains resident */
        if (mode == 14) CHECK(strstr(world.LogBuf, "invalid thread wait override table"));
    }

    list[1].Count = WKW120_THREAD_COUNT;
    reset(0, 0);
    CHECK(!WkW120VxdRun(&primary, &list[1], 1));
    CHECK(!world.Loads && !world.ThreadPrepares && !world.Outstanding);

    reset(0, 0);
    world.Option = 1;
    world.Present[2] = 1;
    world.NoHandleAt = 1;
    CHECK(!WkW120VxdRun(&primary, list, 3));
    CHECK(world.ThreadPrepares == 1 && !world.Frees && !world.SetRegistered);
    CHECK(world.Outstanding == 3); /* uncertain table arrays, no publication */

    reset(0, 0);
    world.Option = 1;
    world.Present[2] = 1;
    world.MissingStateCallback = 1;
    CHECK(!WkW120VxdRun(&primary, list, 3));
    CHECK(world.ThreadPrepares == 1 && !world.Adds && !world.Frees && !world.Outstanding);
    CHECK(strstr(world.LogBuf, "missing thread wait activation or readiness callback"));

    reset(0, 0);
    world.Option = 2;
    world.FailAddAt = 3;
    CHECK(!WkW120VxdRun(&primary, list, 4));
    CHECK(world.ThreadActivates == 1 && world.Removes == 2 && !world.SetRegistered);
    CHECK(!world.Frees && !world.Outstanding); /* prepared callback keeps the module alive */

    for (i = 1; i <= 2; ++i) {
        reset(0, 0);
        world.Option = i;
        world.FailPrepare = 1; /* FE has no qualified provider. */
        CHECK(WkW120VxdRun(&primary, list, 3) == 0x12345678);
        CHECK(world.ThreadPrepares == 1 && !world.ThreadActivates);
        CHECK(world.Adds == 1 && world.CommittedLevel == (i == 1 ? 0x120UL : 0x600UL) && world.RegisteredCount == 1);

        reset(0, 0);
        world.Option = i;
        primary.PrepareThreadGroup = NULL;
        CHECK(WkW120VxdRun(&primary, list, 3) == 0x12345678);
        CHECK(!world.ThreadPrepares && !world.ThreadActivates);
        CHECK(world.Adds == 1 && world.CommittedLevel == (i == 1 ? 0x120UL : 0x600UL) && world.RegisteredCount == 1);
        primary.PrepareThreadGroup = tPrepareThread;
    }

    reset(0, 0);
    world.Option = 1;
    memcpy(invalid, list[1].Names, sizeof(invalid));
    invalid[0].Flags |= WKW120_FLAG_LEVEL;
    list[1].Names = invalid;
    CHECK(WkW120VxdRun(&primary, list, 3) == 0x12345678);
    CHECK(!world.ThreadPrepares && world.Adds == 1 && world.CommittedLevel == 0x120);
    CHECK(strstr(world.LogBuf, "invalid thread wait override KeWaitForMultipleObjects"));
}

#ifdef WK_W120_THREAD_CANDIDATE
static void testCandidateThreadGroup(void)
{
    static const char missing[] = "WkW120Thread_ObReferenceObjectByPointer";
    WKW120_LOADER primary = loader;
    const WKW120_ENTRY *entry = NULL;
    unsigned i, option;
    for (i = 0; i < WkW120EntryCount; ++i)
        if (WkW120Entries[i].Names[0].Flags == WKW120_FLAG_THREAD_GROUP)
            entry = &WkW120Entries[i];
    CHECK(entry != NULL);
    if (!entry) return;

    primary.PrepareThreadGroup = tPrepareThread;
    for (option = 0; option <= 2; ++option) {
        int enabled = option != 0;
        reset(0, 0);
        world.Option = option;
        WkW120VxdRun(&primary, entry, 1);
        CHECK(world.ThreadAliases == enabled * WKW120_THREAD_COUNT);
        CHECK(world.ThreadPrepares == enabled && world.ThreadActivates == enabled);
        CHECK(world.ThreadReadyChecks == enabled);
        CHECK(!world.Adds && !world.RegisteredCount && !world.CommittedLevel);
    }

    reset(0, 0);
    world.Option = 1;
    world.MissingName = missing;
    WkW120VxdRun(&primary, entry, 1);
    CHECK(world.ThreadAliases == 4 && !world.ThreadPrepares && !world.ThreadActivates);
    CHECK(world.Log && strstr(world.Log, "WKW120: no WkW120Thread_ObReferenceObjectByPointer"));

    reset(0, 0);
    world.Option = 1;
    primary.PrepareThreadGroup = NULL;
    WkW120VxdRun(&primary, entry, 1);
    CHECK(!world.ThreadAliases && !world.ThreadPrepares && !world.ThreadActivates);
    CHECK(world.Log && strstr(world.Log, "private thread-wait candidate has no PrepareThreadGroup"));
}
#endif

int main(void)
{
#ifdef WK_W120_THREAD_CANDIDATE
    testCandidateThreadGroup();
    printf("private thread VxD registration: %d checks, %d failures\n", checks, failures);
    return failures != 0;
#endif
    testThreadGroup();
    test98Corrections();
    testRefusal();
    testGeneratedRefusals();
    testDeviceEject();
    testNativeWorkQueue();
    testRequiredVersionForms();
    tier600();
    testRefusedOutsideGate();
    testDataExport();
    testPlatformGate();
    testResourceCompositeAndEjectGate();
    testTargetChangePublication();
    testReservationWithdrawal();
    testCallersAddressRegistration();
    testSecurityVersionRegistration();
    testRecord0090Forms();
    testFormatterReplacement();
    testBaseline();
    testSplitName();
    testInitializerFails();
    testRollback();
    testRemovalFails();
    testMissingExport();
    testStopAfterFailure();
    testLibraries();
    testNoInitializer();
    testPublicationNeeded();
    testNoSetOptions();
    testOptionOnUnknown();
    testNoMemory();
    testOptionOff();
    testKmdfFormsBeforePublication();
    testOptionOnComplete();
    testXpHalRegistration();
    testXpCpuRegistration();
    testControllerRegistration();
    testXpRtlRegistration();
    testXpStep9Registration();
    testRangeFamily();
    testOptionOnIncomplete();
    testRemoveLockFamily();
    testKmdfRemoveLockRouting();
    testKmdfPublishRefusalsLogged();
    if (failures) { printf("FAIL: %d of %d WKW120.VXD checks\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.VXD checks: one name under two modules, only the absent names registered,\n"
        "a synthetic held name detected and skipped during registration, the split name on a fake 98 first edition and not on\n"
        "a fake Second Edition, an initializer's failure freeing the library, a second registration's failure\n"
        "removing the first and freeing the library, a removal's failure keeping it and publishing the table left,\n"
        "a missing export stopping the library, no table tried after a failure, detection before any table, two libraries independent,\n"
        "no memory stopping with nothing registered, and SetRegistered called once with the registered names\n"
        "and never on a rollback; the option read once, the option name only with it, the level entry withheld even with\n"
        "the option and a complete set, and SetOptions called with the option before the initializer.\n", checks);
    return 0;
}
