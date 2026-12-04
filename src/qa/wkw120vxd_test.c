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
 * level name its own entry, no detector, only with the option and a
 * complete set. */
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
    { "ndis.sys", "WKW120.SYS", "WkW120Initialize", thirdName, 1 },
};

/* Two libraries, for the independence of a failure of one from the other. */
static const WKW120_NAME oneName[] = { { "NameB", 2, 0, -1 } };
static const WKW120_NAME ndisName[] = { { "NdisFoo", 8, 0, -1 } };
static const WKW120_ENTRY entries2[] = {
    { "ntoskrnl.exe", "WKW120.SYS", "WkW120Initialize", oneName, 1 },
    { "ndis.sys", "WKN51L.SYS", "WkN51Initialize", ndisName, 1 },
};

typedef struct {
    long LoadRc, InitStatus;
    const char *LoadFailFor;
    int FailAddAt, FailRemoveAt, NoMemory;
    int Present[9];              /* per detector number */
    int Loads, Frees, Detects, Adds, Removes, Inits, SetRegistered, DetectsAtFirstAdd;
    const char *MissingName;
    int NoSetter, NoSetOptions, FailAllocAt, Allocs, Outstanding;
    int Option, ReadOptions, SetOptions, InitsAtSetOptions, Cx8, Cx8Checks;
    unsigned long SetOptionValue;
    char AddModule[4][16];
    const char *AddNames[4][8];
    unsigned long AddCount[4];
    WKW120_REGISTERED Registered[16];
    unsigned long RegisteredCount;
    char LogBuf[256];
    const char *Log;
} WORLD;

static WORLD world;
static unsigned long highestUserAddress = 0x7fffffffUL;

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
    return p;
}
static void tFree(void *c, void *p) { WORLD *w = (WORLD *)c; if (p) { --w->Outstanding; free(p); } }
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

static void *tResolve(void *c, unsigned long m, const char *n)
{
    (void)c; (void)m;
    if (!strcmp(n, "WkW120Initialize")) return (void *)tInit;
    if (!strcmp(n, "WkW120HasCx8")) return world.Cx8 < 0 ? NULL : (void *)tHasCx8;
    if (!strcmp(n, "WkW120SetRegistered")) return world.NoSetter ? NULL : (void *)tSetRegistered;
    if (!strcmp(n, "WkW120SetOptions")) return world.NoSetOptions ? NULL : (void *)tSetOptions;
    if (!strcmp(n, "MmHighestUserAddress")) return &highestUserAddress;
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
    if (w->FailAddAt && w->Adds == w->FailAddAt) return -1;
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
    strcpy(w->LogBuf, t);
    w->Log = w->LogBuf;
}

static const WKW120_LOADER loader = {
    &world, tAlloc, tFree, tLoad, tResolve, tDetect, tAdd, tRemove, tFreeLib, tLog, tReadOption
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
static const char *const levelKept[] = { "IoIsWdmVersionAvailable" };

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
    CHECK(world.Log && strstr(world.Log, "no WkW120SetRegistered in WKW120.SYS") != NULL);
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
    world.LoadFailFor = "WKN51L.SYS";
    world.Present[2] = 0;
    world.Present[8] = 0;
    WkW120VxdRun(&loader, entries2, 2);
    CHECK(world.Loads == 2 && world.Frees == 0);
    CHECK(world.Adds == 1 && addedIs(0, "ntoskrnl.exe", oneKept, 1));
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 1);
    CHECK(!strcmp(world.Registered[0].Name, "NameB"));
    CHECK(world.Log && strstr(world.Log, "load of WKN51L.SYS") != NULL);
}

/* An entry with no initializer (record 0044's, for one) is registered with
 * none called. */
static const WKW120_ENTRY entriesNoInit[] = {
    { "ndis.sys", "WKN51L.SYS", 0, ndisName, 1 },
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
}

/* With the option a complete set registers the option name and the level
 * entry, last (0042, sections 4.2 and 4.6). */
static void testOptionOnComplete(void)
{
    reset(0, 0);
    world.Option = 1;
    world.Present[1] = 1;
    world.Present[2] = 0;
    world.Present[3] = 1;
    world.Present[4] = 0;
    world.Present[5] = 0;
    world.Present[6] = 0;
    world.Present[7] = 0;
    world.Present[8] = 0;
    WkW120VxdRun(&loader, entriesOpt, 3);
    CHECK(world.ReadOptions == 1 && world.SetOptions == 1 && world.SetOptionValue == 1);
    CHECK(world.InitsAtSetOptions == 0 && world.Inits == 1);
    CHECK(world.Detects == 8);
    CHECK(world.Adds == 3);
    CHECK(addedIs(0, "ntoskrnl.exe", ntKept5, 5));
    CHECK(addedIs(1, "hal.dll", halKept1, 1));
    CHECK(addedIs(2, "ntoskrnl.exe", levelKept, 1));   /* registered last */
    CHECK(world.SetRegistered == 1 && world.RegisteredCount == 7);
    CHECK(!strcmp(world.Registered[6].Name, "IoIsWdmVersionAvailable"));
    CHECK(!strcmp(world.Registered[6].Module, "ntoskrnl.exe"));
}

/* With the option a held name absent makes the set incomplete: the option
 * name is registered but the level entry is not, and it is absent from the
 * published array (0042, sections 4.2, 4.6 and 4.9). */
/* With the option a default name whose detection cannot tell is not
 * registered, and the set is not complete: no level entry (0042, 4.6). */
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
            CHECK(world.Adds == (detection == 0) + option);
            if (!detection)
                CHECK(addedIs(0, "hal.dll", writeKept, 1));
            if (option)
                CHECK(addedIs(detection == 0, "ntoskrnl.exe", levelKept, 1));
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
            CHECK(world.Adds == 1 + option + (probe > 0));
            CHECK(world.SetRegistered == 1 && world.RegisteredCount == (unsigned long)world.Adds);
            if (probe > 0)
                CHECK(!strcmp(world.Registered[0].Name, "ExfInterlockedCompareExchange64"));
            else
                CHECK(!strcmp(world.Registered[0].Name, "NameH"));
        }
    }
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

int main(void)
{
    testDataExport();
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
    testOptionOnComplete();
    testXpHalRegistration();
    testXpCpuRegistration();
    testXpRtlRegistration();
    testXpStep9Registration();
    testOptionOnIncomplete();
    if (failures) { printf("FAIL: %d of %d WKW120.VXD checks\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.VXD checks: one name under two modules, only the absent names registered,\n"
        "a synthetic held name detected and skipped during registration, the split name on a fake 98 first edition and not on\n"
        "a fake Second Edition, an initializer's failure freeing the library, a second registration's failure\n"
        "removing the first and freeing the library, a removal's failure keeping it and publishing the table left,\n"
        "a missing export stopping the library, no table tried after a failure, detection before any table, two libraries independent,\n"
        "no memory stopping with nothing registered, and SetRegistered called once with the registered names\n"
        "and never on a rollback; the option read once, the option name only with it, the level entry only with\n"
        "the option and a complete set, and SetOptions called with the option before the initializer.\n", checks);
    return 0;
}
