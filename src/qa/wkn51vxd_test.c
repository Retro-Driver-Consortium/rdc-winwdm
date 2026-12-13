/* Native NDIS table startup over a fake VMM and PE loader (record 0044).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "wkw120vxd.h"
#include "wkn51detect.h"
#include "../ndis/ndisexp.h"

static unsigned checks, failures;
static int failFast;
#define CHECK(x) do { \
    ++checks; \
    if (!(x)) { \
        ++failures; \
        printf("FAIL %d: %s\n", __LINE__, #x); \
        if (failFast) exit(1); \
    } \
} while (0)

static long detectors[WKN51_DETECTOR_COUNT + 1];
static unsigned loads, libraries, released, initialized, added, published;
static unsigned publishedCount, companionAdds, companionRemoves, failCompanion;
static unsigned long companionTables;
static unsigned poolPublished;
static unsigned skipIndex, skipAlso;
static unsigned long expectedBase;
static const WKW120_ENTRY *expected;
static int missingExport, missingPublish, failFree, failLibraryFree, failLoad, failAdd, skipSecond;
static char library[260], companionPath[300];
static char logText[32768];
static int address;
enum { COMPANION_BASE = 0x12340000, COMPANION_BYTES = 0x1000 };
static unsigned char companionHandle[0x40];
static unsigned char companionSections[2][0x14];
#define COMPANION_HANDLE ((unsigned long)(size_t)companionHandle)
#define DRIVER_START ((void *)(size_t)(COMPANION_BASE + 0x80))
#define DRIVER_END ((void *)(size_t)(COMPANION_BASE + 0x100))

enum { PROBE_PAGE = 4096, PROBE_PAGES = 9 };
#define PROBE_BASE 0xc1000000u
static unsigned char probeImage[PROBE_PAGE * PROBE_PAGES];
static unsigned char probePresent[PROBE_PAGES], probeChecked[PROBE_PAGES];
static const unsigned char callSignature[] = { 0xcd, 0x20, 0x0c, 0, 0x27, 0 };
static unsigned probeArgs[WKN_EXP_ARGUMENTS];
static unsigned probeValue, probeType, probeSize, probeDdb;
static unsigned applyValue, applyType, applySize, applyReads;
static long applyQueryStatus, probeAddStatus;
static unsigned probeHooks, probeUnhooks, probeReads, probeLookups, probeState;
static unsigned probeRegOpens, probeRegReads, probeRegCloses, probeCalls, probeAllocations;
static long probeOpenStatus, probeQueryStatus, probeCloseStatus;
static unsigned probeFrame;
static int probeMasked, probeInstalled, probeFailHook, probeFailUnhook;
static int probeHugeRun, probeFailAllocation, probeDropPage;
static unsigned loaderValue, loaderType, loaderSize, loaderHooks, loaderCalls, loaderReject;
static long loaderQueryStatus;
static unsigned earlyValue, earlyType, earlySize, devLoaderCalls, devLoaderUnhooks;
static long earlyQueryStatus;
static int devLoaderInstalled, devLoaderReject, devLoaderRejectUnhook;
/* Record 0119, section 4.8: SYSTEM.INI's [WINWDM] NdisMaxLevel and the kit
 * key's IgnoreLevels, which the VxD reads before it publishes ndis.sys. */
static const char *profileLevel;
static unsigned profileReads, kitOpens, kitCloses, ignoreLevels;
static long kitOpenStatus;
#define KIT_KEY 2UL

const char *WK_CDECL WkN51ProfileString(const char *section, const char *key)
{
    CHECK(!strcmp(section, "WINWDM") && !strcmp(key, "NdisMaxLevel"));
    ++profileReads;
    return profileLevel;
}

void WK_CDECL WkN51TestResetPublication(void);
void WK_CDECL WkN51ObserveDevLoader(unsigned frame);

static int registerHooks, registerReject, selectorReject;
static int handlerHooks, handlerReject;
static unsigned classReads;
int WK_CDECL WkN51HookRegisterDriver(void)
{
    ++registerHooks;
    return !registerReject;
}

int WK_CDECL WkN51HookGetHandler(void)
{
    ++handlerHooks;
    return !handlerReject;
}

unsigned long WK_CDECL WkN51PdoToDevNode(void *pdo)
{
    unsigned long address = (unsigned long)(size_t)pdo;
    return address < 16 ? address : address + 0x100;
}

int WK_CDECL WkN51HookDevLoader(void)
{
    CHECK(!devLoaderInstalled);
    if (devLoaderReject) return 0;
    return devLoaderInstalled = 1;
}

int WK_CDECL WkN51UnhookDevLoader(void)
{
    CHECK(devLoaderInstalled);
    ++devLoaderUnhooks;
    if (devLoaderRejectUnhook) return 0;
    devLoaderInstalled = 0;
    return 1;
}

void WK_CDECL WkN51LoaderObserve(unsigned service, unsigned result, unsigned frame);

long WK_CDECL WkW120RegOpenKey(unsigned long key, const char *name, unsigned long *result)
{
    CHECK(key == 0x80000002UL);
    if (!strcmp(name, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit")) {
        ++kitOpens;
        if (kitOpenStatus) return kitOpenStatus;
        *result = KIT_KEY;
        return 0;
    }
    CHECK(!strcmp(name, "System\\CurrentControlSet\\Services\\VxD\\WKN51"));
    ++probeRegOpens;
    if (probeOpenStatus) return probeOpenStatus;
    *result = 1;
    return 0;
}

long WK_CDECL WkW120RegQueryValueEx(unsigned long key, const char *name, unsigned long *reserved,
    unsigned long *type, void *value, unsigned long *size)
{
    if (key == KIT_KEY) {
        CHECK(!strcmp(name, "IgnoreLevels") && !reserved && *size == 4);
        if (!ignoreLevels) return 2;     /* ERROR_FILE_NOT_FOUND */
        *type = 4;
        *(unsigned *)value = ignoreLevels;
        return 0;
    }
    CHECK(key == 1 && !reserved && *size == 4);
    if (!strcmp(name, "LoaderTrace")) {
        *type = loaderType;
        *size = loaderSize;
        *(unsigned *)value = loaderValue;
        return loaderQueryStatus;
    }
    if (!strcmp(name, "EarlyPublish")) {
        *type = earlyType;
        *size = earlySize;
        *(unsigned *)value = earlyValue;
        return earlyQueryStatus;
    }
    if (!strcmp(name, "FullLookupApply")) {
        ++applyReads;
        *type = applyType;
        *size = applySize;
        *(unsigned *)value = applyValue;
        return applyQueryStatus;
    }
    CHECK(!strcmp(name, "FullLookupProbe"));
    ++probeRegReads;
    if (probeQueryStatus) return probeQueryStatus;
    *type = probeType;
    *size = probeSize;
    *(unsigned *)value = probeValue;
    return 0;
}

long WK_CDECL WkW120RegCloseKey(unsigned long key)
{
    if (key == KIT_KEY) {
        ++kitCloses;
        return 0;
    }
    CHECK(key == 1);
    ++probeRegCloses;
    return probeCloseStatus;
}

unsigned WK_CDECL WkN51ProbeCopyPageTable(unsigned page, unsigned count, unsigned *entry, unsigned flags)
{
    unsigned index = page - PROBE_BASE / PROBE_PAGE;
    CHECK(count == 1 && flags == 0);
    ++probeReads;
    if (probeHugeRun && !probeMasked) {
        *entry = 1;
        return 1;
    }
    if (index >= PROBE_PAGES) return 0;
    if (probeMasked) probeChecked[index] = 1;
    *entry = probeMasked && probeDropPage && index == 5 ? 0 : probePresent[index];
    return 1;
}

const unsigned char *WK_CDECL WkN51ProbeAddress(unsigned address, unsigned length)
{
    unsigned offset = address - PROBE_BASE, page, last;
    CHECK(probeMasked && length && offset < sizeof(probeImage) && length <= sizeof(probeImage) - offset);
    if (!length || offset >= sizeof(probeImage) || length > sizeof(probeImage) - offset) return NULL;
    last = (offset + length - 1) / PROBE_PAGE;
    for (page = offset / PROBE_PAGE; page <= last; ++page) {
        CHECK(probeChecked[page] && (probePresent[page] & 1));
        if (!(probePresent[page] & 1)) return NULL;
    }
    return probeImage + offset;
}

unsigned WK_CDECL WkN51ProbeMask(void)
{
    CHECK(!probeMasked);
    probeMasked = 1;
    memset(probeChecked, 0, sizeof(probeChecked));
    return 0x200;
}

void WK_CDECL WkN51ProbeRestore(unsigned flags)
{
    CHECK(flags == 0x200 && probeMasked);
    probeMasked = 0;
}

unsigned WK_CDECL WkN51ProbeGetDdb(unsigned id)
{
    CHECK(id == 0x28);
    ++probeLookups;
    return probeDdb;
}

int WK_CDECL WkN51ProbeHook(void)
{
    ++probeHooks;
    return probeInstalled = !probeFailHook;
}

int WK_CDECL WkN51ProbeUnhook(void)
{
    CHECK(probeInstalled && !added);
    ++probeUnhooks;
    if (probeFailUnhook) return 0;
    probeInstalled = 0;
    return 1;
}

static int hookLoader(unsigned slot)
{
    CHECK(!(loaderHooks & (1u << slot)));
    if (slot == loaderReject) return 0;
    loaderHooks |= 1u << slot;
    return 1;
}

int WK_CDECL WkN51HookLoadModule(void) { return hookLoader(7); }
int WK_CDECL WkN51HookGetProc(void) { return hookLoader(11); }
int WK_CDECL WkN51HookLoadModuleEx(void) { return hookLoader(17); }
int WK_CDECL WkN51HookLoadModule2(void) { return hookLoader(18); }

unsigned WK_CDECL WkN51ProbeInitState(void)
{
    return probeState;
}

static void putDword(unsigned offset, unsigned value)
{
    unsigned i;
    for (i = 0; i < 4; ++i) probeImage[offset + i] = (unsigned char)(value >> (i * 8));
}

static unsigned registerNativeTable(unsigned caller, const unsigned *args)
{
    unsigned i;
    unsigned frame = PROBE_BASE + probeFrame;
    if (probeInstalled) {
        putDword(probeFrame, caller);
        for (i = 0; i < WKN_EXP_ARGUMENTS; ++i) putDword(probeFrame + 4 + 4 * i, args[i]);
        WkN51ProbeObserve(frame);
    }
    ++probeCalls;
    if (probeInstalled) WkN51ProbeComplete(frame, probeAddStatus);
    return probeAddStatus ? 0 : args[WKN_EXP_BASE];
}

static void makeProbeImage(void)
{
    unsigned i, offset = 0x1ffe;
    memset(probeImage, 0, sizeof(probeImage));
    memset(probePresent, 0, sizeof(probePresent));
    probePresent[1] = probePresent[2] = probePresent[4] = probePresent[5] = 1;
    probePresent[7] = 1;
    probePresent[3] = 2; /* There is a PTE, but its P_PRES bit is clear. */
    probeDdb = PROBE_BASE + 0x1100;
    putDword(0x1100, PROBE_BASE + 0x2900);
    probeImage[0x1106] = 0x28;
    memcpy(probeImage + 0x110c, "NDIS    ", 8);
    putDword(0x1114, 0x54002000);
    putDword(0x1118, PROBE_BASE + 0x4100);
    putDword(0x1130, PROBE_BASE + 0x2150);
    putDword(0x2900, PROBE_BASE + 0x2ff8); /* Straddles the absent page. */
    probeImage[0x2906] = 0x81;
    memcpy(probeImage + 0x290c, "AFTERVXD", 8);
    putDword(0x2914, 0x54002002);
    putDword(0x2918, PROBE_BASE + 0x4500);
    probeArgs[WKN_EXP_HANDLE] = PROBE_BASE + 0x2100;
    probeArgs[WKN_EXP_MODULE] = PROBE_BASE + 0x2110;
    probeArgs[WKN_EXP_FUNCTIONS] = 2;
    probeArgs[WKN_EXP_NAMES] = 1;
    probeArgs[WKN_EXP_BASE] = 4;
    probeArgs[WKN_EXP_NAME_ARRAY] = PROBE_BASE + 0x2120;
    probeArgs[WKN_EXP_ORDINAL_ARRAY] = PROBE_BASE + 0x2130;
    probeArgs[WKN_EXP_ADDRESS_ARRAY] = PROBE_BASE + 0x2140;
    probeArgs[WKN_EXP_LIST] = 0;
    memcpy(probeImage + 0x2110, "NDIS.SYS", 9);
    putDword(0x2120, PROBE_BASE + 0x2160);
    probeImage[0x2130] = 1;
    putDword(0x2140, PROBE_BASE + 0x2200);
    putDword(0x2144, PROBE_BASE + 0x2210);
    memcpy(probeImage + 0x2160, "NdisFoo", 8);
    memcpy(probeImage + offset, callSignature, sizeof(callSignature));
    for (i = 0; i < WKN_EXP_ARGUMENTS; ++i) {
        offset -= 5;
        probeImage[offset] = 0x68;
        putDword(offset + 1, probeArgs[i]);
    }
    memcpy(probeImage + 0x4200, callSignature, sizeof(callSignature));
    memcpy(probeImage + 0x3200, callSignature, sizeof(callSignature)); /* Hidden by the gap. */
}

static unsigned probeClosed, acLine, powerEvents, lastAc;
static int initDirectoryAvailable;
static char initDirectory[32];
static void *(WK_CDECL *nativeLookup)(unsigned, void *, const char *);
static unsigned long kmdfSupplement;
static WKW120_ROUTE_THREAD_TABLE_V1 routeTable;
static unsigned routeResult, routeQueries;
static int routeQueryExport, routeStoppingExport, routeNullTable;

static unsigned WKW120_STDCALL queryRouteTable(const WKW120_ROUTE_THREAD_TABLE_V1 **table)
{
    ++routeQueries;
    *table = routeNullTable || routeResult != WKW120_ROUTE_THREAD_READY ? NULL : &routeTable;
    return routeResult;
}
static long (WK_CDECL *powerHandler)(unsigned long, unsigned long);
/* Bit N set: VPOWERD answers for service N (docs/issues/0010). */
static unsigned vpowerdSlots, vpowerdAsks, powerCalls, registerStatus;
int WK_CDECL WkW120VpowerdService(unsigned long service)
{
    ++vpowerdAsks;
    CHECK(service == 0x0a || service == 0x0c);
    return service < 32 && (vpowerdSlots >> service) & 1;
}
int WK_CDECL WkN51GetPowerStatus(void *buffer)
{
    ++powerCalls;
    CHECK((vpowerdSlots >> 0x0c) & 1);
    *(unsigned char *)buffer = (unsigned char)acLine;
    return 1;
}
long WK_CDECL WkN51RegisterPower(long (WK_CDECL *handler)(unsigned long, unsigned long),
    unsigned long priority)
{
    ++powerCalls;
    CHECK((vpowerdSlots >> 0x0a) & 1);
    CHECK(priority == 0x80000000UL);
    if (registerStatus) return (long)registerStatus;
    powerHandler = handler;
    return 0;
}
static void WKW120_STDCALL powerSource(unsigned ac)
{
    ++powerEvents;
    lastAc = ac;
}
static void WKW120_STDCALL setLookup(void *(WK_CDECL *lookup)(unsigned, void *, const char *))
{
    nativeLookup = lookup;
}

/* The next boot's SYSTEM.INI level (the first has none): a level, then a
 * level the kit key's IgnoreLevels suppresses. */
static void nextLevelCase(void)
{
    static unsigned boot;
    static const char *const texts[] = { "6.1", "6.0" };
    if (boot < 2) profileLevel = texts[boot];
    ignoreLevels = boot == 1;
    ++boot;
}

static void probeAfterInit(const char *expectedDirectory)
{
    const char *directory;
    void *lease;
    CHECK(nativeLookup);
    if (!nativeLookup) return;
    initDirectoryAvailable = 0;
    memset(initDirectory, 0, sizeof(initDirectory));
    CHECK(!nativeLookup(WK51_KMDF_ADOPTED_ENTRY_V1, NULL, NULL));
    kmdfSupplement = 333;
    CHECK(!nativeLookup(WK51_KMDF_ADOPTED_ENTRY_OBSOLETE, NULL, NULL));
    CHECK(nativeLookup(WK51_KMDF_ADOPTED_ENTRY_V1, NULL, NULL) == &address);
    kmdfSupplement = 0;
    directory = nativeLookup(WK51_NATIVE_DIRECTORY, NULL, NULL);
    CHECK(directory && !strcmp(directory, expectedDirectory));
    lease = nativeLookup(WK51_NATIVE_OPEN, NULL, "DRIVER.SYS.W51.SYS");
    CHECK(lease != NULL);
    CHECK(!strcmp(companionPath, "C:\\WINDOWS\\SYSTEM\\DRIVER.SYS.W51.SYS"));
    CHECK(strstr(logText, "WKN51: companion file: C:\\WINDOWS\\SYSTEM\\DRIVER.SYS.W51.SYS\r\n"));
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "ndis.sys!NativeOnly") == &address);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "usbd.sys!#22") == &address);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "unknown.sys!NativeOnly") == NULL);
    CHECK(!nativeLookup(WK51_NATIVE_FIND, NULL, "usbd.sys!#22"));
    CHECK(nativeLookup(WK51_IMAGE_START, lease, NULL) == DRIVER_START);
    CHECK(nativeLookup(WK51_IMAGE_END, lease, NULL) == DRIVER_END);
    CHECK(nativeLookup(WK51_IMAGE_SECTION_BYTES, lease, DRIVER_START) ==
          (void *)(size_t)(COMPANION_BYTES - 0x80));
    CHECK(nativeLookup(WK51_IMAGE_SECTION_BYTES, lease, (void *)(size_t)COMPANION_BASE) ==
          (void *)(size_t)COMPANION_BYTES);
    CHECK(!nativeLookup(WK51_IMAGE_SECTION_BYTES, lease, (void *)(size_t)(COMPANION_BASE - 1)));
    CHECK(!nativeLookup(WK51_IMAGE_SECTION_BYTES, lease, (void *)(size_t)(COMPANION_BASE + COMPANION_BYTES)));
    CHECK(!nativeLookup(WK51_IMAGE_SECTION_BYTES, NULL, DRIVER_START));
    CHECK(!nativeLookup(WK51_IMAGE_SECTION_BYTES, lease, NULL));
    CHECK(!nativeLookup(WK51_IMAGE_START, NULL, NULL));
    nativeLookup(WK51_NATIVE_CLOSE, lease, NULL);
    CHECK(probeClosed == 1);
    CHECK(!nativeLookup(WK51_NATIVE_OPEN, NULL, "ABSENT.SYS.W51.SYS"));
    {
        /* The level text read before the publication, after Get_Profile_String is gone. */
        const char *level = nativeLookup(WK51_NDIS_LEVEL, NULL, NULL);
        const char *expected = !profileLevel || ignoreLevels == 1 ? NULL :
            strlen(profileLevel) < 8 ? profileLevel : "?";
        CHECK(profileReads);
        CHECK(expected ? level && level != profileLevel && !strcmp(level, expected) : !level);
        CHECK(kitOpens == kitCloses);
    }
}

static long WKW120_STDCALL initialize(void)
{
    ++initialized;
    return 0;
}

static void WKW120_STDCALL publish(const WKW120_REGISTERED *names, unsigned long count)
{
    unsigned i;
    ++published;
    publishedCount = (unsigned)count;
    for (i = 0; i < count; ++i) {
        if (strcmp(names[i].Module, "ndis.sys")) {
            CHECK(expected == &WkN50Entry);
            CHECK(!strcmp(names[i].Module, "ntoskrnl.exe") || !strcmp(names[i].Module, "hal.dll"));
            --publishedCount;
        }
        CHECK(names[i].Address == &address);
        if (!strcmp(names[i].Name, "NdisGetPoolFromPacket")) ++poolPublished;
    }
}

void *WK_CDECL WkW120HeapAllocate(unsigned long bytes, unsigned long flags)
{
    CHECK(flags == 1);
    ++probeAllocations;
    if (probeFailAllocation && bytes >= PROBE_PAGE) return NULL;
    return calloc(1, bytes);
}

void WK_CDECL WkW120HeapFree(void *p, unsigned long flags)
{
    (void)flags;
    free(p);
}

long WK_CDECL WkW120PeldrLoadModuleEx(unsigned long *module, const char *file,
    unsigned long list, unsigned long flags)
{
    CHECK(!list && flags == 4);
    if (strstr(file, "DRIVER.SYS.W51.SYS")) {
        CHECK(strlen(file) < sizeof(companionPath));
        snprintf(companionPath, sizeof(companionPath), "%s", file);
        const unsigned char *sections = companionSections[0];
        const unsigned sectionCount = 2, length = COMPANION_BYTES;
        const unsigned firstBase = COMPANION_BASE - 0x2000, secondBase = COMPANION_BASE;
        memcpy(companionHandle + 0x21, &sections, sizeof(sections));
        memcpy(companionHandle + 0x3c, &sectionCount, sizeof(sectionCount));
        memcpy(companionSections[0], &firstBase, sizeof(firstBase));
        memcpy(companionSections[0] + 4, &length, sizeof(length));
        memcpy(companionSections[1], &secondBase, sizeof(secondBase));
        memcpy(companionSections[1] + 4, &length, sizeof(length));
        *module = COMPANION_HANDLE;
        return 0;
    }
    if (strstr(file, "ABSENT.SYS.W51.SYS")) return -9;
    ++libraries;
    strcpy(library, file);
    if (failLoad) return -12;
    *module = 20;
    return 0;
}

long WK_CDECL WkW120PeldrLoadModule(unsigned long *module, const char *file, unsigned long list)
{
    unsigned n = 0;
    const char prefix[] = "C:\\WINDOWS\\SYSTEM\\WKN51\\WKD";
    ++loads;
    CHECK(!list && !strncmp(file, prefix, sizeof(prefix) - 1));
    if (sscanf(file + sizeof(prefix) - 1, "%u", &n) != 1 || !n || n > WKN51_DETECTOR_COUNT) return -1;
    CHECK(n != WKN51_FE_SE_FIRST - 1); /* The preceding detector slot is unused. */
    if (!detectors[n]) *module = 10;
    return detectors[n];
}

long WK_CDECL WkW120PeldrFreeModule(unsigned long module, unsigned long list)
{
    CHECK(!list && (module == 10 || module == 20 || module == COMPANION_HANDLE));
    if (module == COMPANION_HANDLE) { ++probeClosed; return 0; }
    if (module == 20) ++released;
    return (module == 20 ? failLibraryFree : failFree) ? -1 : 0;
}

unsigned long WK_CDECL WkW120PeldrGetModuleHandle(const char *name)
{
    CHECK(!strcmp(name, WKW120_SUPPLEMENT));
    return kmdfSupplement;
}

void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list)
{
    if (module == kmdfSupplement && kmdfSupplement) {
        CHECK(!list);
        if (!strcmp(name, WKW120_KMDF_ADOPTED_ENTRY)) return &address;
        if (!strcmp(name, WKW120_ROUTE_THREAD_QUERY) && routeQueryExport)
            return (void *)queryRouteTable;
        if (!strcmp(name, WKW120_ROUTE_THREAD_STOPPING) && routeStoppingExport)
            return &address;
        return NULL;
    }
    if (module == COMPANION_HANDLE) {
        static void *iat = &address;
        CHECK(!list);
        if (!strcmp(name, "WkN51ImageStart")) return DRIVER_START;
        if (!strcmp(name, "WkN51ImageEnd")) return DRIVER_END;
        return !strcmp(name, "ndis.sys!NativeOnly") || !strcmp(name, "usbd.sys!#22") ? &iat : NULL;
    }
    CHECK(module == 20 && !list);
    if (strstr(library, "WKN50F.SYS")) {
        CHECK(strcmp(name, "WkN51SetNativeLookup") && strcmp(name, "WkN51PowerSource"));
        if (!strcmp(name, "WkN50Initialize")) return (void *)initialize;
        if (!strncmp(name, "Wk", 2) && strcmp(name, WKW120_SET_REGISTERED)) return NULL;
    }
    if (!strcmp(name, "WkN51PowerSource")) return (void *)powerSource;
    if (!strcmp(name, "WkN51Initialize")) return (void *)initialize;
    if (!strcmp(name, "WkN51SetNativeLookup")) return (void *)setLookup;
    if (!strcmp(name, WKW120_SET_REGISTERED)) return missingPublish ? NULL : (void *)publish;
    if (!strcmp(name, WKW120_SET_OPTIONS)) return NULL;
    if (missingExport && !strcmp(name, WkW120Entries[0].Names[0].Name)) return NULL;
    return &address;
}

static int meOwnsName(unsigned index)
{
    unsigned detector;
    if (index >= expected->Count || !strstr(library, "WKN51M.SYS")) return 0;
    detector = expected->Names[index].Detect;
    return detector >= WKN51_FE_SE_FIRST && detector < WKN51_FE_SE_FIRST + WKN51_FE_SE_COUNT;
}

long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long base,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list)
{
    unsigned i, expect = 0, skipped = 0;
    if (strcmp(module, "ndis.sys")) {
        const WKW120_ENTRY *companion = !strcmp(module, "hal.dll") ? &WkN50HalEntry : &WkN50KernelEntry;
        unsigned count = 0;
        CHECK(expected == &WkN50Entry && !strcmp(module, companion->Module));
        CHECK(base == (companion == &WkN50HalEntry ? 0x1200UL : 0x1100UL));
        CHECK(!list && functions == names && !published);
        for (i = 0; i < companion->Count; ++i) {
            unsigned short detector = companion->Names[i].Detect;
            if (detector && !detectors[detector]) continue;
            CHECK(count < names && !strcmp(nameList[count], companion->Names[i].Name));
            CHECK(count < names && ordinals[count] == count && addresses[count] == &address);
            ++count;
        }
        CHECK(count == names);
        if (++companionAdds == failCompanion) return 0; /* missing table handle */
        *table = companion == &WkN50HalEntry ? 42 : 41;
        CHECK(!(companionTables & (1UL << (*table - 40))));
        companionTables |= 1UL << (*table - 40);
        return 0;
    }
    ++added;
    for (i = 0; i < expected->Count; ++i)
        if ((skipSecond && i == skipIndex) || i == skipAlso || meOwnsName(i)) ++skipped;
    CHECK(functions == names && names == expected->Count - skipped);
    CHECK(base == (expected == &WkN50Entry ? 0x1000UL : expectedBase) && !list);
    for (i = 0; i < names; ++i) {
        while ((skipSecond && expect == skipIndex) || expect == skipAlso || meOwnsName(expect)) ++expect;
        CHECK(expect < expected->Count && !strcmp(nameList[i], expected->Names[expect].Name));
        ++expect;
        CHECK(!i || strcmp(nameList[i - 1], nameList[i]) < 0);
        CHECK(ordinals[i] == i && addresses[i] == &address);
    }
    if (failAdd) return failAdd == 1 ? -1 : 0;
    *table = 30;
    return 0;
}

long WK_CDECL WkW120PeldrRemoveExportTable(unsigned long table, unsigned long list)
{
    CHECK(!list && table > 40 && table <= 42);
    if (table > 40 && table <= 42) {
        unsigned long mask = 1UL << (table - 40);
        CHECK(companionTables & mask);
        companionTables &= ~mask;
    }
    ++companionRemoves;
    return 0;
}

const char *WK_CDECL WkW120ConfigDirectory(void)
{
    CHECK(initDirectoryAvailable);
    return initDirectoryAvailable ? initDirectory : NULL;
}
void WK_CDECL WkW120Debug(const char *message)
{
    size_t used = strlen(logText);
    if (used < sizeof(logText) - 1)
        snprintf(logText + used, sizeof(logText) - used, "%s", message);
}
void WK_CDECL WkW120VxdDeviceInit(void);
void WK_CDECL WkW120VxdInitComplete(void);

static const struct {
    unsigned long parent, child, sibling, status, problem;
    const char *className;
} devNodes[] = {
    { 0, 0, 0, 0, 0, NULL },
    { 0, 2, 0, 0, 0, NULL },
    { 1, 3, 6, 0x400, 2, "USB" },
    { 2, 0, 4, 0x088006a4, 2, "Net" },
    { 2, 0, 5, 0, 2, "Net" },
    { 2, 0, 0, 0x400, 10, "Net" },
    { 1, 0, 7, 0x400, 2, "nET" },
    { 1, 0, 8, 0x400, 2, "NetService" },
    { 1, 0, 0, 0x400, 2, NULL }
};
static unsigned devNodeWalks;
static int noFailedNetNodes, cmUnavailable;

unsigned long WK_CDECL WkN51LocateDevNode(unsigned long *node, const char *id, unsigned long flags)
{
    CHECK(!id && !flags);
    ++devNodeWalks;
    if (cmUnavailable) return 0xd;
    *node = 1;
    return 0;
}

unsigned long WK_CDECL WkN51GetParent(unsigned long *parent, unsigned long node, unsigned long flags)
{
    CHECK(node > 1 && node < sizeof(devNodes) / sizeof(devNodes[0]) && !flags);
    *parent = devNodes[node].parent;
    return *parent ? 0 : 0xd;
}

unsigned long WK_CDECL WkN51GetChild(unsigned long *child, unsigned long node, unsigned long flags)
{
    CHECK(node && node < sizeof(devNodes) / sizeof(devNodes[0]) && !flags);
    *child = devNodes[node].child;
    return *child ? 0 : 0xd;
}

unsigned long WK_CDECL WkN51GetSibling(unsigned long *sibling, unsigned long node, unsigned long flags)
{
    CHECK(node > 1 && node < sizeof(devNodes) / sizeof(devNodes[0]) && !flags);
    *sibling = devNodes[node].sibling;
    return *sibling ? 0 : 0xd;
}

unsigned long WK_CDECL WkN51GetDevNodeStatus(unsigned long *status, unsigned long *problem,
    unsigned long node, unsigned long flags)
{
    CHECK(node > 1 && node < sizeof(devNodes) / sizeof(devNodes[0]) && !flags);
    *status = devNodes[node].status;
    *problem = noFailedNetNodes ? 10 : devNodes[node].problem;
    return 0;
}

unsigned long WK_CDECL WkN51ReadRegistryValue(unsigned long node, const char *subkey, const char *name,
    unsigned long type, void *data, unsigned long *bytes, unsigned long flags)
{
    const char *value;
    size_t length;
    CHECK(node > 1 && node < sizeof(devNodes) / sizeof(devNodes[0]) && !subkey && type == 1);
    CHECK(!strcmp(name, "Class") && flags == 0);
    ++classReads;
    value = devNodes[node].className;
    if (!value) return 0x1e;
    length = strlen(value) + 1;
    if (*bytes < length) return 0x1a;
    memcpy(data, value, length);
    *bytes = (unsigned long)length;
    return 0;
}

static void reset(void)
{
    unsigned i;
    WkN51TestResetPublication();
    for (i = 1; i <= WKN51_DETECTOR_COUNT; ++i) detectors[i] = -9;
    detectors[WKN51_NATIVE_NDIS] = 0;
    loads = libraries = released = initialized = added = published = publishedCount = 0;
    poolPublished = 0;
    companionAdds = companionRemoves = failCompanion = 0;
    companionTables = 0;
    skipSecond = missingExport = missingPublish = failFree = failLibraryFree = failLoad = failAdd = 0;
    probeClosed = powerEvents = 0;
    devNodeWalks = 0;
    noFailedNetNodes = cmUnavailable = 0;
    initDirectoryAvailable = 1;
    strcpy(initDirectory, "C:\\WINDOWS");
    nativeLookup = NULL;
    kmdfSupplement = routeResult = routeQueries = 0;
    routeQueryExport = routeStoppingExport = routeNullTable = 0;
    acLine = 1;
    powerHandler = NULL;
    vpowerdSlots = (1u << 0x0a) | (1u << 0x0c);
    vpowerdAsks = powerCalls = registerStatus = 0;
    skipIndex = 1;
    skipAlso = UINT_MAX;
    expectedBase = 1;
    expected = &WkW120Entries[0];
    library[0] = companionPath[0] = logText[0] = 0;
}

static void fallbackPublicationTest(int empty)
{
    const char *begin, *snapshot, *before, *after;

    reset();
    cmUnavailable = 1;
    failAdd = 1;
    WkW120VxdDeviceInit();
    CHECK(added == 1 && !published && devNodeWalks == 1);
    CHECK(strstr(logText, "Device_Init before ndis.sys publication: "
        "CONFIGMG root unavailable, result 0x0000000D"));
    CHECK(strstr(logText, "Device_Init did not publish ndis.sys"));

    reset();
    failAdd = 2;
    WkW120VxdDeviceInit();
    CHECK(added == 1 && !published && devNodeWalks == 1);
    CHECK(strstr(logText, "Device_Init did not publish ndis.sys"));
    CHECK(!strstr(logText, "registered ndis.sys via Device_Init"));

    reset();
    noFailedNetNodes = empty;
    WkW120VxdDeviceInit();
    begin = strstr(logText, "WKN51: Device_Init\r\n");
    snapshot = strstr(logText, empty ?
        "Device_Init before ndis.sys publication: Problem-02 devnodes 0x00000000, Net 0x00000000" :
        "Device_Init before ndis.sys publication: Problem-02 devnodes 0x00000005, Net 0x00000002");
    before = strstr(logText, "Device_Init publishing ndis.sys");
    after = strstr(logText, "registered ndis.sys via Device_Init");
    CHECK(begin && snapshot && before && after && begin < snapshot && snapshot < before && before < after);
    CHECK(added == 1 && published == 1 && devNodeWalks == 1);
}

static void probeSetup(void)
{
    reset();
    makeProbeImage();
    probeValue = 1;
    probeType = probeSize = 4;
    applyType = applySize = 4;
    applyValue = applyReads = 0;
    applyQueryStatus = 2; /* No value unless the scenario supplies one. */
    probeAddStatus = 0;
    probeFailHook = probeFailUnhook = probeInstalled = probeMasked = 0;
    probeHugeRun = probeFailAllocation = probeDropPage = 0;
    probeHooks = probeUnhooks = probeReads = probeLookups = probeCalls = 0;
    probeRegOpens = probeRegReads = probeRegCloses = probeAllocations = 0;
    probeOpenStatus = probeQueryStatus = probeCloseStatus = 0;
    probeState = 0x10000000;
    probeFrame = 0x7100;
    loaderValue = loaderHooks = loaderCalls = loaderReject = 0;
    loaderType = loaderSize = 4;
    loaderQueryStatus = 0;
    earlyValue = devLoaderCalls = devLoaderUnhooks = 0;
    earlyType = earlySize = 4;
    earlyQueryStatus = 0;
    devLoaderInstalled = devLoaderReject = devLoaderRejectUnhook = 0;
}

/* Model the original handler filling only the error buffer it reports. */
static unsigned callLoader(unsigned slot, unsigned result)
{
    CHECK(!probeMasked);
    ++loaderCalls;
    if (slot == 18 && result == (unsigned)-9)
        memcpy(probeImage + 0x2fe0, "NdisMissing", sizeof("NdisMissing"));
    if (slot == 18 && result == (unsigned)-12)
        memcpy(probeImage + 0x2400, "ndis.sys", sizeof("ndis.sys"));
    if (loaderHooks & (1u << slot)) WkN51LoaderObserve(slot, result, PROBE_BASE + probeFrame);
    CHECK(!probeMasked);
    return result;
}

static void loaderTraceTest(void)
{
    const unsigned allHooks = (1u << 7) | (1u << 11) | (1u << 17) | (1u << 18);
    unsigned bad;

    for (bad = 0; bad < 6; ++bad) {
        probeSetup();
        probeValue = 0;
        loaderValue = bad ? 1 : 0;
        if (bad == 1) loaderType = 1;
        if (bad == 2) loaderSize = 3;
        if (bad == 3) loaderQueryStatus = 2;
        if (bad == 4) probeCloseStatus = 6;
        if (bad == 5) loaderValue = 2;
        WkN51ProbeControl(0);
        WkN51ProbeControl(1);
        CHECK(!loaderHooks && !strstr(logText, "loader "));
        CHECK(callLoader(18, (unsigned)-9) == (unsigned)-9 && loaderCalls == 1);
        WkN51LoaderObserve(18, (unsigned)-9, PROBE_BASE + probeFrame);
        CHECK(!probeReads && !strstr(logText, "loader "));
    }

    probeSetup();
    probeValue = 0;
    loaderValue = 1;
    WkN51ProbeControl(0);
    CHECK(loaderHooks == allHooks && !probeHooks);
    CHECK(strstr(logText, "loader LoadModule2 hook install=ok"));
    logText[0] = 0;
    memcpy(probeImage + 0x1ff8, "C:\\WINDOWS\\MINIPORT.SYS", sizeof("C:\\WINDOWS\\MINIPORT.SYS"));
    putDword(probeFrame + 8, PROBE_BASE + 0x1ff8);
    putDword(probeFrame + 16, 8);
    putDword(probeFrame + 20, PROBE_BASE + 0x2400);
    putDword(probeFrame + 24, 11);
    putDword(probeFrame + 28, PROBE_BASE + 0x2fe0);
    CHECK(callLoader(7, 0) == 0);
    CHECK(!strcmp(logText, "WKN51-PROBE loader LoadModule status=00000000 image=\"C:\\WINDOWS\\MINIPORT.SYS\"\r\n"));
    logText[0] = 0;
    CHECK(callLoader(17, (unsigned)-9) == (unsigned)-9);
    CHECK(!strcmp(logText, "WKN51-PROBE loader LoadModuleEx status=fffffff7 image=\"C:\\WINDOWS\\MINIPORT.SYS\"\r\n"));
    logText[0] = 0;
    CHECK(callLoader(18, (unsigned)-9) == (unsigned)-9);
    CHECK(!strcmp(logText, "WKN51-PROBE loader LoadModule2 status=fffffff7 image=\"C:\\WINDOWS\\MINIPORT.SYS\"\r\n"
        "WKN51-PROBE loader LoadModule2 missing-import=\"NdisMissing\"\r\n"));
    logText[0] = 0;
    CHECK(callLoader(18, 0) == 0 && !strstr(logText, "missing-"));
    logText[0] = 0;
    putDword(probeFrame + 24, 4);
    CHECK(callLoader(18, (unsigned)-9) == (unsigned)-9);
    CHECK(strstr(logText, "missing-import=\"Ndis\""));
    logText[0] = 0;
    WkN51ProbeControl(1);
    WkN51ProbeControl(2);
    CHECK(callLoader(18, (unsigned)-12) == (unsigned)-12);
    CHECK(strstr(logText, "loader LoadModule2 status=fffffff4 image=\"C:\\WINDOWS\\MINIPORT.SYS\""));
    CHECK(strstr(logText, "loader LoadModule2 missing-dll=\"ndis.sys\""));
    logText[0] = 0;
    putDword(probeFrame + 4, 0x12345678);
    putDword(probeFrame + 8, PROBE_BASE + 0x2fe0);
    CHECK(callLoader(11, 1) == 1 && !logText[0]);
    CHECK(callLoader(11, 0) == 0);
    CHECK(!strcmp(logText, "WKN51-PROBE loader GetProcAddress status=00000000 handle=12345678 "
        "lookup=c1002fe0 name=\"NdisMissing\"\r\n"));
    logText[0] = 0;
    putDword(probeFrame + 8, 19);
    CHECK(callLoader(11, 0) == 0);
    CHECK(strstr(logText, "lookup=00000013 name=\"?\""));
    CHECK(loaderCalls == 9 && loaderHooks == allHooks && !probeUnhooks);

    probeSetup();
    probeValue = 0;
    loaderValue = 1;
    loaderReject = 18;
    probeOpenStatus = 5;
    WkN51ProbeControl(0);
    CHECK(!loaderHooks && devLoaderInstalled);
    probeOpenStatus = 0;
    WkN51ProbeControl(1);
    CHECK(loaderHooks == (allHooks & ~(1u << 18)) && devLoaderInstalled);
    CHECK(strstr(logText, "loader LoadModule2 hook install=failed"));
    CHECK(callLoader(18, (unsigned)-9) == (unsigned)-9 && loaderCalls == 1);
    CHECK(!strstr(logText, "missing-import"));
}

/* The original service can load a miniport as soon as it runs. Sample
 * publication there and return its status to the simulated caller. */
static unsigned callDevLoader(unsigned id, const char name[8], unsigned tables)
{
    const unsigned offset = 0x1000;
    putDword(probeFrame + 4, PROBE_BASE + offset);
    putDword(offset + 4, id << 16);
    memcpy(probeImage + offset + 12, name, 8);
    if (devLoaderInstalled) WkN51ObserveDevLoader(PROBE_BASE + probeFrame);
    CHECK(!probeMasked && published == tables);
    ++devLoaderCalls;
    return 0x13;
}

static void earlyPublishTest(void)
{
    unsigned bad;

    for (bad = 0; bad < 3; ++bad) {
        probeSetup();
        probeValue = 0;
        if (bad == 1) probeCloseStatus = 5;
        if (bad == 2) {
            earlyQueryStatus = 2;
            devLoaderReject = 1;
        }
        WkN51ProbeControl(0);
        CHECK(!devLoaderInstalled && !loaderHooks);
        CHECK(callDevLoader(0x28, "NDIS    ", 0) == 0x13 && devLoaderCalls == 1);
        if (!devLoaderReject) WkN51ObserveDevLoader(PROBE_BASE + probeFrame);
        CHECK(!probeReads && !loads);
        WkN51ProbeControl(1);
        WkW120VxdDeviceInit();
        WkN51ProbeControl(2);
        CHECK(added == 1 && published == 1 && strstr(logText, "registered ndis.sys via Device_Init"));
        CHECK(devNodeWalks == 1);
    }

    probeSetup();
    probeValue = 0;
    loaderValue = 1;
    WkN51ProbeControl(0);
    CHECK(devLoaderInstalled);
    CHECK(callDevLoader(0x28, "NDIS    ", 0) == 0x13);
    CHECK(strstr(logText, "Register_DevLoader ddb=NDIS\r\n") && !loads);
    WkN51ProbeControl(1);
    CHECK(devLoaderInstalled && !devLoaderUnhooks);
    CHECK(callDevLoader(0x33, "CONFIGMG", 0) == 0x13 && devLoaderCalls == 2);
    CHECK(strstr(logText, "Register_DevLoader ddb=CONFIGMG\r\n"));

    for (bad = 0; bad < 7; ++bad) {
        probeSetup();
        probeValue = 0;
        if (bad == 0) earlyQueryStatus = 2;  /* Value absent. */
        if (bad == 1) earlyValue = 1;
        if (bad == 2) earlyValue = 2;
        if (bad == 3) earlyType = 1;
        if (bad == 4) earlySize = 2;
        if (bad == 5) earlyQueryStatus = 5;
        if (bad == 6) probeOpenStatus = 2;   /* Service key absent. */
        devLoaderRejectUnhook = (bad == 1);
        registerHooks = registerReject = 0;
        WkN51ProbeControl(0);
        CHECK(devLoaderInstalled && !loaderHooks);
        CHECK(callDevLoader(0x33, "NDIS    ", 0) == 0x13);
        CHECK(callDevLoader(0x28, "NDIS2   ", 0) == 0x13);
        CHECK(!loads && !strstr(logText, "Register_DevLoader ddb="));
        CHECK(callDevLoader(0x28, "NDIS    ", 1) == 0x13);
        CHECK(callDevLoader(0x28, "NDIS    ", 1) == 0x13 && devLoaderCalls == 4);
        CHECK(added == 1 && initialized == 1 && !powerHandler);
        CHECK(strstr(logText, "registered ndis.sys via Register_DevLoader"));
        /* The early publication hooks Register_Device_Driver: NDIS.VXD
         * registers the Net devnode's handler, and the routed image asks for
         * the listener, before Device_Init (record 0119, section 4.7). */
        CHECK(registerHooks == 1 && strstr(logText, "WKN51: Register_Device_Driver hooked"));
        WkN51ProbeControl(1);
        WkW120VxdDeviceInit();
        WkN51ProbeControl(2);
        CHECK(added == 1 && published == 1 && powerHandler && powerEvents == 1);
        CHECK(registerHooks == 1);
        CHECK(devLoaderUnhooks == 1 && devLoaderInstalled == devLoaderRejectUnhook);
        CHECK(!devNodeWalks);
    }

    for (bad = 0; bad < 3; ++bad) {
        probeSetup();
        probeValue = 0;
        earlyQueryStatus = 2;
        loaderValue = (bad == 2);
        WkN51ProbeControl(0);
        CHECK(devLoaderInstalled);
        if (bad == 1) {
            failAdd = 1;
            CHECK(callDevLoader(0x28, "NDIS    ", 0) == 0x13);
            failAdd = 0;
        }
        WkN51ProbeControl(1);
        if (bad == 2) {
            CHECK(devLoaderInstalled);
            CHECK(callDevLoader(0x28, "NDIS    ", 0) == 0x13 && !loads);
        }
        WkW120VxdDeviceInit();
        WkN51ProbeControl(2);
        CHECK(published == 1 && added == 1 + (bad == 1));
        CHECK(strstr(logText, "registered ndis.sys via Device_Init"));
        CHECK(devNodeWalks == 1);
    }
}

static void probeTraceTest(void)
{
    static const char prefix[] = "WKN51-PROBE control msg=";
    char expectedLine[48];
    unsigned count = 0, i, message;

    probeSetup();
    probeValue = 0;
    WkN51ProbeControl(0);
    for (i = 0; i < 64; ++i) {
        message = i < 3 ? i : 0x89abc000u + i;
        logText[0] = 0;
        WkN51ProbeTrace(message, &count);
        snprintf(expectedLine, sizeof(expectedLine), "%s%08x\r\n", prefix, message);
        CHECK(!strcmp(logText, expectedLine) && count == i + 1);
    }
    logText[0] = 0;
    WkN51ProbeTrace(0x31, &count);
    WkN51ProbeTrace(0xffffffffu, &count);
    CHECK(!logText[0] && count == 64);
    CHECK(probeRegOpens == 1 && probeRegReads == 1 && probeRegCloses == 1 &&
        !probeHooks && !probeAllocations);
}

/* The Device_Init control dispatch calls these in this order. */
static void probeDeviceInit(void)
{
    WkN51ProbeControl(1);
    WkW120VxdDeviceInit();
}

#define GATE0 "WKN51-PROBE gate msg=0 read="
#define GATE1 "WKN51-PROBE gate msg=1 read="
#define REG_OK "00000000/00000000/00000000 value="

static void probeOff(const char *early, const char *late)
{
    size_t length = strlen(early) + strlen(late);

    WkN51ProbeControl(0);
    CHECK(!strcmp(logText, early));
    CHECK(!probeHooks && !probeInstalled);
    CHECK(registerNativeTable(PROBE_BASE + 0x2004, probeArgs) == 4);
    CHECK(!strcmp(logText, early) && !probeReads && !probeAllocations);
    WkN51ProbeControl(1);
    CHECK(!probeAllocations);
    WkW120VxdDeviceInit();
    WkN51ProbeControl(2);
    CHECK(probeRegOpens == 2 && probeRegReads == 2 && probeRegCloses == 2);
    CHECK(!probeHooks && !probeUnhooks && !probeInstalled);
    CHECK(!probeLookups && !probeReads && !probeMasked);
    CHECK(!strncmp(logText, early, strlen(early)));
    CHECK(!strncmp(logText + strlen(early), late, strlen(late)));
    CHECK(!strstr(logText + length, "WKN51-PROBE "));
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT);
}

static void probeLateReadTest(void)
{
    static const char *const earlyLines[] = {
        GATE0 "00000005/skip/skip value=none\r\n"
        "WKN51-PROBE Register_DevLoader hook install=ok\r\n",
        GATE0 "00000000/00000002/00000000 value=none\r\n",
        GATE0 "00000000/00000000/00000006 value=00000001\r\n"
    };
    unsigned i;

    for (i = 0; i < sizeof(earlyLines) / sizeof(earlyLines[0]); ++i) {
        probeSetup();
        if (i == 0) probeOpenStatus = 5;
        if (i == 1) probeQueryStatus = 2;
        if (i == 2) probeCloseStatus = 6;
        WkN51ProbeControl(0);
        CHECK(!strcmp(logText, earlyLines[i]));
        CHECK(!probeHooks && !probeInstalled && devLoaderInstalled == (i == 0));
        CHECK(probeRegOpens == 1 && probeRegReads == (i != 0) && probeRegCloses == (i != 0));
        CHECK(registerNativeTable(PROBE_BASE + 0x2004, probeArgs) == 4);
        CHECK(!strcmp(logText, earlyLines[i]));
        CHECK(!probeLookups && !probeReads && !probeAllocations && !probeMasked);

        probeOpenStatus = probeQueryStatus = probeCloseStatus = 0;
        probeDeviceInit();
        WkN51ProbeControl(2);
        CHECK(probeRegOpens == 2 && probeRegReads == 1 + (i != 0 ? 1u : 0u));
        CHECK(probeRegCloses == probeRegReads);
        CHECK(!probeHooks && !probeUnhooks && !probeInstalled);
        CHECK(strstr(logText, GATE1 REG_OK "00000001\r\n"));
        CHECK(probeLookups == 1 && probeReads && probeAllocations);
        CHECK(!strstr(logText, "WKN51-PROBE hook install="));
        CHECK(!strstr(logText, "WKN51-PROBE hook phase="));
        CHECK(strstr(logText, "WKN51-PROBE summary scan=yes hook=no hashes=unavailable\r\n"));
        CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT);
    }
}

static void probeTest(void)
{
    unsigned i;

    probeSetup();
    probeValue = 0;
    probeOff(GATE0 REG_OK "00000000\r\n", GATE1 REG_OK "00000000\r\n");
    probeSetup();
    probeValue = 2;
    probeOff(GATE0 REG_OK "00000002\r\n", GATE1 REG_OK "00000002\r\n");
    probeSetup();
    probeType = 1;
    probeOff(GATE0 REG_OK "none\r\n", GATE1 REG_OK "none\r\n");
    probeSetup();
    probeSize = 2;
    probeOff(GATE0 REG_OK "none\r\n", GATE1 REG_OK "none\r\n");
    probeSetup();
    probeQueryStatus = 2;
    probeOff(GATE0 "00000000/00000002/00000000 value=none\r\n",
        GATE1 "00000000/00000002/00000000 value=none\r\n");
    probeLateReadTest();

    probeSetup();
    WkN51ProbeControl(0);
    CHECK(probeHooks == 1 && probeInstalled);
    probeValue = 0;
    WkN51ProbeControl(1);
    WkN51ProbeControl(2);
    CHECK(probeUnhooks == 1 && !probeInstalled);
    CHECK(strstr(logText, GATE1 REG_OK "00000000\r\n"));
    CHECK(!strstr(logText, "hook remove=") && !strstr(logText, "summary "));
    CHECK(!probeLookups && !probeReads && !probeAllocations);

    probeSetup();
    probeFailHook = 1;
    WkN51ProbeControl(0);
    CHECK(probeHooks == 1 && strstr(logText, "WKN51-PROBE hook install=failed\r\n"));
    CHECK(strstr(logText, GATE0 REG_OK "00000001\r\n"));
    probeDeviceInit();
    CHECK(strstr(logText, GATE1 REG_OK "00000001\r\n"));
    WkN51ProbeControl(2);
    CHECK(probeLookups == 1 && !probeUnhooks);
    CHECK(strstr(logText, "WKN51-PROBE Get_DDB id=00000028 ddb=c1001100 order=54002000 "
        "next=c1002900 control=c1004100 services=c1002150\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE chain id=00000028 name=\"NDIS    \" ddb=c1001100 "
        "order=54002000 control=c1004100\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE chain id=00000081 name=\"AFTERVXD\" ddb=c1002900 "
        "order=54002002 control=c1004500\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE chain stopped ddb=c1002ff8 reason=unreadable\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE run ddb start=c1001000 end=c1002fff\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE run control start=c1004000 end=c1005fff\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE scan ddb hit=c1001ffe status=accepted module=\"NDIS.SYS\" "
        "functions=00000002 names=00000001 base=00000004\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE scan ndis.sys site=c1001ffe count=00000001 "
        "highest=00000005 base=00000006 hash=c7a3fac2\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE scan ddb hits=00000001 logged=00000001\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE scan control hit=c1004200 status=pushes module=\"?\""));
    CHECK(strstr(logText, "WKN51-PROBE scan control hits=00000001 logged=00000001\r\n"));
    CHECK(!strstr(logText, "c1003200"));
    CHECK(strstr(logText, "WKN51-PROBE hook saw ndis.sys: no\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE summary scan=yes hook=no hashes=unavailable\r\n"));
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT);

    for (i = 0; i < 2; ++i) {
        probeSetup();
        probeFailUnhook = (int)i;
        WkN51ProbeControl(0);
        CHECK(probeHooks == 1 && strstr(logText, "WKN51-PROBE hook install=ok\r\n"));
        CHECK(!strstr(logText, "summary "));
        probeState = 0;
        probeArgs[WKN_EXP_MODULE] = PROBE_BASE + 0x2200;
        memcpy(probeImage + 0x2200, "another.sys", 12);
        CHECK(registerNativeTable(PROBE_BASE + 0x4444, probeArgs) == 4);
        CHECK(strstr(logText, "WKN51-PROBE hook phase=Sys_Critical_Init state=00000000 "
            "caller=c1004444 status=accepted module=\"another.sys\""));
        probeState = 0x10000000;
        probeArgs[WKN_EXP_MODULE] = PROBE_BASE + 0x2110;
        probeArgs[WKN_EXP_BASE] += i;
        CHECK(registerNativeTable(PROBE_BASE + 0x2004, probeArgs) == 4 + i);
        CHECK(probeCalls == 2 && !probeMasked);
        CHECK(strstr(logText, "WKN51-PROBE hook phase=Device_Init state=10000000 caller=c1002004 "
            "status=accepted module=\"NDIS.SYS\""));
        CHECK(strstr(logText, "WKN51-PROBE hook caller=c1002004 module-address=c1002110 name-array=c1002120 "
            "ordinal-array=c1002130 address-array=c1002140 list=00000000\r\n"));
        CHECK(strstr(logText, i ? "WKN51-PROBE hook ndis.sys site=c1002004 count=00000001 "
            "highest=00000006 base=00000007 hash=7777bbb1\r\n" :
            "WKN51-PROBE hook ndis.sys site=c1002004 count=00000001 "
            "highest=00000005 base=00000006 hash=c7a3fac2\r\n"));
        probeDeviceInit();
        CHECK(probeUnhooks == 1 && probeInstalled == (int)i);
        CHECK(strstr(logText, i ? "WKN51-PROBE hook remove=pass-through\r\n" :
            "WKN51-PROBE hook remove=ok\r\n"));
        CHECK(registerNativeTable(PROBE_BASE + 0xdead, probeArgs) == 4 + i);
        CHECK(probeCalls == 3 && !strstr(logText, "c100dead"));
        WkN51ProbeControl(2);
        CHECK(strstr(logText, "WKN51-PROBE hook saw ndis.sys: yes\r\n"));
        CHECK(strstr(logText, i ? "WKN51-PROBE summary scan=yes hook=yes hashes=disagree\r\n" :
            "WKN51-PROBE summary scan=yes hook=yes hashes=agree\r\n"));
        CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT);
    }

    probeSetup();
    putDword(0x2900, PROBE_BASE + 0x2900); /* A cycle tests the chain cap. */
    for (i = 0; i < 66; ++i)
        memcpy(probeImage + 0x4300 + 8 * i, callSignature, sizeof(callSignature));
    WkN51ProbeControl(0);
    probeArgs[WKN_EXP_ORDINAL_ARRAY] = PROBE_BASE + 0x3000;
    registerNativeTable(PROBE_BASE + 0x2004, probeArgs);
    probeDeviceInit();
    WkN51ProbeControl(2);
    CHECK(strstr(logText, "WKN51-PROBE chain stopped ddb=c1002900 reason=limit\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE scan control hits=00000043 logged=00000040\r\n"));
    CHECK(strstr(logText, "scan control hit=c10044f0") && !strstr(logText, "scan control hit=c10044f8"));
    CHECK(strstr(logText, "caller=c1002004 status=unreadable module=\"NDIS.SYS\""));
    CHECK(strstr(logText, "WKN51-PROBE summary scan=yes hook=yes hashes=unavailable\r\n"));

    probeSetup();
    putDword(0x1118, PROBE_BASE + 0x2200); /* Both anchors share one run. */
    WkN51ProbeControl(0);
    probeDeviceInit();
    WkN51ProbeControl(2);
    CHECK(strstr(logText, "WKN51-PROBE run control start=c1001000 end=c1002fff\r\n"));
    CHECK(!strstr(logText, "WKN51-PROBE scan control "));

    probeSetup();
    WkN51ProbeControl(0);
    probeState = 0x10000000;
    probeFrame = 0x7ffc;
    CHECK(registerNativeTable(PROBE_BASE + 0x2004, probeArgs) == 4);
    CHECK(probeCalls == 1 && !probeMasked);
    CHECK(strstr(logText, "WKN51-PROBE hook phase=Device_Init state=10000000 "
        "frame=c1007ffc status=unreadable\r\n"));
    CHECK(!strstr(logText, "caller=c1002004"));
    probeDeviceInit();
    WkN51ProbeControl(2);
    CHECK(strstr(logText, "WKN51-PROBE summary scan=yes hook=no hashes=unavailable\r\n"));

    probeSetup();
    probeDropPage = 1;
    WkN51ProbeControl(0);
    probeDeviceInit();
    WkN51ProbeControl(2);
    CHECK(strstr(logText, "WKN51-PROBE scan control unavailable reason=page address=c1005000\r\n"));
    CHECK(!strstr(logText, "scan control hit"));

    probeSetup();
    probeHugeRun = probeFailAllocation = 1;
    WkN51ProbeControl(0);
    probeDeviceInit();
    WkN51ProbeControl(2);
    CHECK(strstr(logText, "WKN51-PROBE run ddb start=c0801000 end=c1801fff\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE run control start=c0804000 end=c1804fff\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE scan ddb unavailable reason=allocation\r\n"));
    CHECK(strstr(logText, "WKN51-PROBE scan control unavailable reason=allocation\r\n"));
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT);

    probeSetup();
    probeDdb = PROBE_BASE + 0x3000;
    WkN51ProbeControl(0);
    probeDeviceInit();
    WkN51ProbeControl(2);
    CHECK(strstr(logText, "WKN51-PROBE Get_DDB id=00000028 ddb=c1003000 unavailable\r\n"));
    CHECK(!strstr(logText, "WKN51-PROBE chain "));
    CHECK(strstr(logText, "WKN51-PROBE summary scan=no hook=no hashes=unavailable\r\n"));
}

static void applySetup(void)
{
    probeSetup();
    applyQueryStatus = 0;
    applyValue = 1;
}

static void hookName(const char *name, unsigned base, unsigned functions)
{
    unsigned i;
    strcpy((char *)probeImage + 0x2160, name);
    for (i = 0; i < functions; ++i) putDword(0x2140 + 4 * i, PROBE_BASE + 0x2200);
    probeArgs[WKN_EXP_BASE] = base;
    probeArgs[WKN_EXP_FUNCTIONS] = functions;
    CHECK(registerNativeTable(PROBE_BASE + 0x2004, probeArgs) == (probeAddStatus ? 0 : base));
}

static void checkDisagreement(const char *name)
{
    char line[128];
    snprintf(line, sizeof(line), "WKN51: full lookup disagrees with detector: %s\r\n", name);
    CHECK(strstr(logText, line));
}

static void applyTest(const char *directory)
{
    static const char unavailable[] = "full lookup was not available\r\n";
    const WKW120_NAME *names = WkW120Entries[0].Names;
    unsigned i;

    for (i = 0; i < 6; ++i) {
        applySetup();
        if (i == 0) { applyQueryStatus = 2; applyValue = 0; } /* Missing. */
        if (i == 1) applyValue = 0;
        if (i == 2) applyValue = 2;
        if (i == 3) applyType = 1;
        if (i == 4) applySize = 2;
        if (i == 5) probeValue = 0;
        WkN51ProbeControl(0);
        hookName(names[0].Name, 17, 2);
        probeDeviceInit();
        CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT);
        CHECK(!strstr(logText, "full lookup"));
        CHECK(applyReads == (i == 5 ? 0u : 2u));
    }

    for (i = 0; i < 2; ++i) {
        applySetup();
        /* The failed query still writes DWORD 1. Fail one gate at a time. */
        applyQueryStatus = i == 0 ? 5 : 0;
        WkN51ProbeControl(0);
        hookName(names[0].Name, 35, 2);
        applyQueryStatus = i == 1 ? 5 : 0;
        probeDeviceInit();
        CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT && applyReads == 2);
        CHECK((strstr(logText, unavailable) != NULL) == (i == 0));
        CHECK(!strstr(logText, "full lookup system="));
    }

    applySetup();
    earlyQueryStatus = 2; /* Early publication defaults on. */
    loaderValue = 1;      /* Exercise the devloader hook while apply is active. */
    WkN51ProbeControl(0);
    CHECK(devLoaderInstalled);
    CHECK(callDevLoader(0x28, "NDIS    ", 0) == 0x13 && !loads);
    hookName(names[0].Name, 100, 8);
    hookName("OtherNativeName", 17, 2); /* Reuse the first table's string. */
    memcpy(probeImage + 0x2110, "HAL.DLL", 8);
    hookName(names[2].Name, 200, 2);
    memcpy(probeImage + 0x2110, "NDIS.SYS", 9);
    probeAddStatus = 1;
    hookName(names[2].Name, 300, 2); /* Rejected name and ordinal range. */
    hookName(names[0].Name, UINT_MAX - 1, 2); /* Rejected invalid reading. */
    detectors[names[1].Detect] = 0;
    skipIndex = 0;
    skipSecond = 1;
    skipAlso = 1;
    expectedBase = 108; /* Includes unnamed slots and uses the largest end. */
    probeDeviceInit();
    CHECK(loads == WKN51_EXPORT_COUNT + 2);
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT - 2);
    checkDisagreement(names[0].Name);
    checkDisagreement(names[1].Name);
    {
        char report[96];
        snprintf(report, sizeof(report), "full lookup system=00000002 selected=%08x highest=0000006b",
            WKN51_EXPORT_COUNT - 2);
        CHECK(strstr(logText, report));
    }
    CHECK(!strstr(logText, unavailable));
    probeAfterInit(directory);
    nextLevelCase();
    CHECK(powerHandler && powerEvents == 1 && lastAc == 1);

    applySetup();
    WkN51ProbeControl(0);
    hookName(names[0].Name, 35, 2);
    detectors[names[0].Detect] = 0;
    detectors[WKN51_SAFE_QUERY] = 0;
    skipIndex = 0;
    skipSecond = 1;
    expectedBase = 37;
    probeDeviceInit();
    CHECK(strstr(library, "WKN51M.SYS"));
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT - WKN51_FE_SE_COUNT - 1);
    CHECK(!strstr(logText, "full lookup disagrees"));
    probeAfterInit(directory);
    nextLevelCase();
    CHECK(powerHandler && powerEvents == 1 && lastAc == 1);

    applySetup();
    WkN51ProbeControl(0);
    hookName(names[0].Name, 35, 2);
    probeValue = 0; /* The probe is required at Device_Init too. */
    probeDeviceInit();
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT);
    CHECK(!strstr(logText, "full lookup") && applyReads == 1);

    for (i = 0; i < 7; ++i) {
        applySetup();
        if (i == 0) applyValue = 0; /* Enable too late to retain names. */
        if (i == 1) probeFailHook = 1;
        WkN51ProbeControl(0);
        applyValue = 1;
        if (i == 6) probeAddStatus = 1; /* The only registration was rejected. */
        if (i != 2) hookName(names[0].Name, 30, 2);
        if (i == 3) {
            hookName(names[2].Name, UINT_MAX - 1, 2);
            CHECK(strstr(logText, "status=ordinal module=\"NDIS.SYS\""));
        }
        if (i == 4) {
            probeArgs[WKN_EXP_MODULE] = PROBE_BASE + 0x3000; /* An unreadable module name. */
            hookName(names[2].Name, 40, 2);
        }
        if (i == 5) hookName(names[0].Name, 40, 2); /* Duplicate across registrations. */
        detectors[names[1].Detect] = 0;
        skipSecond = 1;
        probeDeviceInit();
        CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT - 1);
        CHECK(strstr(logText, unavailable));
    }

    applySetup();
    WkN51ProbeControl(0);
    hookName(names[0].Name, UINT_MAX - 2, 2);
    detectors[names[1].Detect] = 0;
    skipIndex = 0;
    skipSecond = 1;
    skipAlso = 1;
    probeDeviceInit();
    CHECK(added == 1 && published == 1 && publishedCount == WKN51_EXPORT_COUNT - 2);
    CHECK(strstr(logText, "supplement exceeds the ordinal range"));
}

static void applyWithoutDetectors(void)
{
    const WKW120_NAME *names = WkW120Entries[0].Names;

    unsigned copy = 0;
    while (copy < WKN51_EXPORT_COUNT && strcmp(names[copy].Name, "NdisCopyFromPacketToPacketSafe"))
        ++copy;
    CHECK(copy < WKN51_EXPORT_COUNT);
    if (copy == WKN51_EXPORT_COUNT) return;
    applySetup();
    CHECK(!names[0].Detect && !names[copy].Detect);
    WkN51ProbeControl(0);
    hookName("OtherNativeName", 36, 2);
    hookName(names[0].Name, 40, 2);
    skipIndex = 0;
    skipSecond = 1;
    expectedBase = 42;
    probeDeviceInit();
    CHECK(loads == WKN51_EXPORT_COUNT);
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT - 1);
    CHECK(!strstr(logText, "full lookup disagrees"));

    applySetup();
    WkN51ProbeControl(0);
    skipIndex = 0;
    skipSecond = 1;
    skipAlso = copy;
    probeDeviceInit();
    CHECK(loads == WKN51_EXPORT_COUNT);
    CHECK(libraries == 1 && added == 1 && published == 1 && publishedCount == WKN51_EXPORT_COUNT - 2);
    CHECK(strstr(logText, "full lookup was not available"));
}

static void refuseFeCompanionWithoutDetector(void)
{
    CHECK(!WkN50KernelEntry.Names[0].Detect);
    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    expected = &WkN50Entry;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "WKN51: detector missing: ExFreePoolWithTag"));
    CHECK(!libraries && !companionAdds && !added && !published);
}

/* Record 0119, section 4.7: a qualified devnode's configuration handler is
 * called through WKN51, and the routed image's listener hears of a removal
 * before the handler does. */
unsigned long WK_CDECL WkN51ObserveRegisterDriver(unsigned long *frame);
void WK_CDECL WkN51RegisterDriverDone(unsigned long result, unsigned long record);
static void *stopAnswer;
static int stopInside;
typedef unsigned long (WK_CDECL *CFG_HANDLER)(unsigned long, unsigned long, unsigned long,
    unsigned long, unsigned long);
static unsigned cfgCalls, cfgOrder, cfgListened, cfgListenOrder;
static unsigned long cfgLast[5], cfgHeard[3];
static int cfgRemoveAccepted;

static unsigned long WK_CDECL cfgNative(unsigned long function, unsigned long sub, unsigned long node,
    unsigned long reference, unsigned long flags)
{
    cfgLast[0] = function, cfgLast[1] = sub, cfgLast[2] = node, cfgLast[3] = reference, cfgLast[4] = flags;
    cfgOrder = ++cfgCalls + cfgListened;
    return function == 4 && cfgRemoveAccepted ? 0 : 0x77;
}

static unsigned cfgOtherCalls;
static CFG_HANDLER cfgSelectFrom, cfgSelectTo;

static CFG_HANDLER WK_CDECL cfgSelect(CFG_HANDLER handler)
{
    return handler == cfgSelectFrom ? cfgSelectTo : handler;
}

CFG_HANDLER (WK_CDECL *WK_CDECL WkN51GetConfigSelector(CFG_HANDLER thunk))(CFG_HANDLER)
{
    CHECK(thunk);
    return selectorReject ? NULL : cfgSelect;
}

static void *listenConfig(unsigned long node, void *listener)
{
    return nativeLookup(WK51_REMOVAL_LISTEN, listener, (const char *)(size_t)node);
}

static void qualifyConfig(unsigned long node)
{
    CHECK(nativeLookup(WK51_ROUTE_DEVNODE_ADD, (void *)(size_t)node, NULL) == (void *)(size_t)node);
}

static unsigned long WK_CDECL cfgOther(unsigned long function, unsigned long sub, unsigned long node,
    unsigned long reference, unsigned long flags)
{
    (void)function, (void)sub, (void)node, (void)reference, (void)flags;
    ++cfgOtherCalls;
    return 0x66;
}

static void WKW120_STDCALL cfgListener(unsigned long node, unsigned long function, unsigned long sub)
{
    cfgHeard[0] = node, cfgHeard[1] = function, cfgHeard[2] = sub;
    cfgListenOrder = ++cfgListened + cfgCalls;
    /* A stop asked while a call is under way is told to wait. */
    if (stopInside && nativeLookup) {
        stopAnswer = nativeLookup(WK51_REMOVAL_LISTEN, NULL, NULL);
        (void)listenConfig(node, (void *)cfgListener);
    }
}

/* The 98 SE order at the early publication: the routed devnode's handler is
 * registered and the image asks for the listener before Device_Init; a
 * removal after Device_Init reaches the listener before the handler. */
static void earlyListenerTest(void)
{
    unsigned long frame[5], record;
    CFG_HANDLER thunk;

    probeSetup();
    probeValue = 0;
    earlyQueryStatus = 2;
    registerHooks = registerReject = 0;
    WkN51ProbeControl(0);
    CHECK(callDevLoader(0x28, "NDIS    ", 1) == 0x13);
    CHECK(published == 1 && registerHooks == 1);
    qualifyConfig(3);
    frame[0] = 0x1234, frame[1] = 3, frame[2] = (unsigned long)(size_t)cfgNative, frame[3] = 0x55, frame[4] = 1;
    record = WkN51ObserveRegisterDriver(frame);
    CHECK(record != 0);
    WkN51RegisterDriverDone(0, record);
    CHECK(frame[2] != (unsigned long)(size_t)cfgNative);
    thunk = (CFG_HANDLER)(size_t)frame[2];
    CHECK(nativeLookup && listenConfig(3, (void *)cfgListener) == (void *)1);
    WkN51ProbeControl(1);
    WkW120VxdDeviceInit();
    WkN51ProbeControl(2);
    CHECK(registerHooks == 1);
    cfgCalls = cfgListened = 0;
    cfgRemoveAccepted = 0;
    CHECK(thunk(4, 0, 3, 0x55, 0) == 0x77 && cfgCalls == 1 && cfgListened == 1);
    CHECK(cfgHeard[0] == 3 && cfgHeard[1] == 4 && cfgListenOrder < cfgOrder);
    if (nativeLookup) CHECK(nativeLookup(WK51_REMOVAL_LISTEN, NULL, NULL) == (void *)1);
}

static int WKW120_STDCALL cfgSeListener(unsigned long node, unsigned long function, unsigned long sub)
{
    cfgListener(node, function, sub);
    return function == 4 && sub == 0;
}

static void seRemovalTest(void)
{
    unsigned long frame[5] = { 0x1234, 3, (unsigned long)(size_t)cfgNative, 0x55, 1 };
    unsigned long record;
    CFG_HANDLER thunk;

    reset();
    WkW120VxdDeviceInit();
    CHECK(nativeLookup);
    if (!nativeLookup) return;
    CHECK(nativeLookup(WK51_SE_REGISTRATION, NULL, NULL) == (void *)1);
    WkN51ProbeControl(2);
    CHECK(nativeLookup(WK51_SE_REGISTRATION, NULL, NULL) == (void *)2);
    CHECK(nativeLookup(WK51_SE_ROUTE_DEVNODE_ADD, (void *)3, (const char *)cfgSeListener) == (void *)3);
    record = WkN51ObserveRegisterDriver(frame);
    CHECK(record);
    WkN51RegisterDriverDone(0, record);
    thunk = (CFG_HANDLER)(size_t)frame[2];
    if (thunk == cfgNative) return;
    cfgCalls = cfgListened = cfgRemoveAccepted = 0;
    CHECK(thunk(2, 0, 3, 0x55, 0) == 0x77 && !cfgListened);
    CHECK(thunk(4, 1, 3, 0x55, 0) == 0x77 && cfgListened == 1 && cfgHeard[1] == 4);
    CHECK(thunk(4, 0, 3, 0x55, 0) == 0x77 && cfgListened == 3 && cfgListenOrder == cfgOrder + 1);
    CHECK(cfgHeard[0] == 3 && cfgHeard[1] == WK51_CONFIG_REMOVE_RESULT && cfgHeard[2] == 0x77);
    cfgRemoveAccepted = 1;
    CHECK(thunk(4, 0, 3, 0x55, 0) == 0 && cfgListened == 5 && cfgListenOrder == cfgOrder + 1);
    CHECK(cfgHeard[1] == WK51_CONFIG_REMOVE_RESULT && cfgHeard[2] == 0);
    CHECK(thunk(4, 0, 3, 0x55, 0) == 1 && cfgListened == 5);
    cfgRemoveAccepted = 0;
    nativeLookup(WK51_ROUTE_DEVNODE_REMOVE, (void *)3, NULL);

    reset();
    detectors[WKN51_SAFE_QUERY] = 0;      /* native safe query is present on Me */
    WkW120VxdDeviceInit();
    if (nativeLookup) {
        CHECK(!nativeLookup(WK51_SE_REGISTRATION, NULL, NULL));
        CHECK(!nativeLookup(WK51_SE_ROUTE_DEVNODE_ADD, (void *)3, (const char *)cfgSeListener));
    }
}

static void checkRouteTable(void *(WK_CDECL *probe)(unsigned, void *, const char *),
    unsigned expectedResult, const WKW120_ROUTE_THREAD_TABLE_V1 *expectedTable)
{
    const WKW120_ROUTE_THREAD_TABLE_V1 *table = &routeTable;

    CHECK(probe(WK51_ROUTE_THREAD_TABLE_V1, &table, NULL) == (void *)(size_t)expectedResult);
    CHECK(table == expectedTable);
}

static void routeThreadProbeTest(void)
{
    void *(WK_CDECL *probe)(unsigned, void *, const char *);
    unsigned addsBefore, publishedBefore;

    reset();
    WkW120VxdDeviceInit();
    probe = nativeLookup;
    CHECK(probe);
    if (!probe) return;
    checkRouteTable(probe, WKW120_ROUTE_THREAD_UNAVAILABLE, NULL);
    kmdfSupplement = 333;
    checkRouteTable(probe, WKW120_ROUTE_THREAD_UNAVAILABLE, NULL);
    CHECK(!probe(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL));
    CHECK(!routeQueries);
    routeQueryExport = routeStoppingExport = 1;
    routeResult = WKW120_ROUTE_THREAD_OPTION_OFF;
    checkRouteTable(probe, WKW120_ROUTE_THREAD_OPTION_OFF, NULL);
    routeResult = WKW120_ROUTE_THREAD_NOT_READY;
    checkRouteTable(probe, WKW120_ROUTE_THREAD_NOT_READY, NULL);
    CHECK(!probe(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL));

    routeResult = WKW120_ROUTE_THREAD_READY;
    routeNullTable = 1;
    checkRouteTable(probe, WKW120_ROUTE_THREAD_NOT_READY, NULL);
    routeNullTable = 0;
    routeTable.Size = sizeof(routeTable);
#define FILL_ROUTE_SLOT(name) routeTable.name = &address;
    WKW120_THREAD_NAMES(FILL_ROUTE_SLOT)
#undef FILL_ROUTE_SLOT
    routeTable.CreateOwned = &address;
    routeTable.NewOwner = &address;
    routeTable.Size -= sizeof(routeTable.NewOwner);
    checkRouteTable(probe, WKW120_ROUTE_THREAD_NOT_READY, NULL);
    routeTable.Size = sizeof(routeTable);
#define CHECK_MISSING_ROUTE_SLOT(name) \
    routeTable.name = NULL; \
    checkRouteTable(probe, WKW120_ROUTE_THREAD_NOT_READY, NULL); \
    routeTable.name = &address;
    WKW120_THREAD_NAMES(CHECK_MISSING_ROUTE_SLOT)
    CHECK_MISSING_ROUTE_SLOT(CreateOwned)
    CHECK_MISSING_ROUTE_SLOT(NewOwner)
#undef CHECK_MISSING_ROUTE_SLOT
    routeStoppingExport = 0;
    CHECK(!probe(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL));
    routeStoppingExport = 1;
    addsBefore = added;
    publishedBefore = publishedCount;
    checkRouteTable(probe, WKW120_ROUTE_THREAD_READY, &routeTable);
    CHECK(probe(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL) == &address);
    CHECK(probe(WK51_KMDF_ADOPTED_ENTRY_V1, NULL, NULL) == &address);
    CHECK(probe(WK51_NATIVE_FIND, (void *)COMPANION_HANDLE, "usbd.sys!#22") == &address);
    CHECK(added == addsBefore && publishedCount == publishedBefore);

    reset();
    detectors[WKN51_SAFE_QUERY] = 0;
    WkW120VxdDeviceInit();
    CHECK(nativeLookup);
    if (nativeLookup) {
        CHECK(!nativeLookup(WK51_SE_REGISTRATION, NULL, NULL));
        kmdfSupplement = 333;
        routeQueryExport = routeStoppingExport = 1;
        routeResult = WKW120_ROUTE_THREAD_READY;
        checkRouteTable(nativeLookup, WKW120_ROUTE_THREAD_READY, &routeTable);
        CHECK(nativeLookup(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL) == &address);
        CHECK(routeQueries == 2);
    }

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    expected = &WkN50Entry;
    WkW120VxdDeviceInit();
    /* The FE library has no native probe. A provider query still screens it. */
    CHECK(!nativeLookup);
    kmdfSupplement = 333;
    routeQueryExport = routeStoppingExport = 1;
    routeResult = WKW120_ROUTE_THREAD_OUT_OF_SCOPE;
    checkRouteTable(probe, WKW120_ROUTE_THREAD_OUT_OF_SCOPE, NULL);
    CHECK(!probe(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL) && routeQueries == 2);
    puts("PASS: WKN51 private route thread pairing, scope and complete table");
}

static void configRemovalTest(void)
{
    unsigned long frame[5], other[5], original[5], record, outer;
    unsigned reads, k;
    CFG_HANDLER thunk;

    reset();
    registerHooks = registerReject = 0;
    WkW120VxdDeviceInit();
    CHECK(published == 1 && registerHooks == 1);
    CHECK(strstr(logText, "WKN51: Register_Device_Driver hooked"));
    CHECK(nativeLookup);
    if (!nativeLookup) return;
    CHECK(nativeLookup(WK51_PDO_DEVNODE, (void *)0x40, NULL) == (void *)0x140);
    CHECK(nativeLookup(WK51_PDO_DEVNODE, NULL, NULL) == NULL);

    /* Even Net nodes pass through until the route qualifies that node. */
    frame[0] = 0x1234, frame[1] = 3, frame[2] = (unsigned long)(size_t)cfgNative, frame[3] = 0x55, frame[4] = 1;
    memcpy(original, frame, sizeof(frame));
    reads = classReads;
    CHECK(WkN51ObserveRegisterDriver(frame) == 0 && !memcmp(frame, original, sizeof(frame)));
    qualifyConfig(3);
    CHECK(!nativeLookup(WK51_ROUTE_DEVNODE_ADD, (void *)3, NULL));
    CHECK(!listenConfig(3, (void *)cfgListener));
    record = WkN51ObserveRegisterDriver(frame);
    CHECK(record != 0);
    CHECK(!listenConfig(3, (void *)cfgListener));
    WkN51RegisterDriverDone(0, record);
    CHECK(frame[0] == 0x1234 && frame[1] == 3 && frame[3] == 0x55 && frame[4] == 1);
    CHECK(frame[2] != (unsigned long)(size_t)cfgNative && frame[2] != 0);
    thunk = (CFG_HANDLER)(size_t)frame[2];
    other[0] = 0x78, other[1] = 6, other[2] = (unsigned long)(size_t)cfgNative, other[3] = 0x12, other[4] = 0x34;
    memcpy(original, other, sizeof(other));
    CHECK(WkN51ObserveRegisterDriver(other) == 0 && !memcmp(other, original, sizeof(other)));
    qualifyConfig(6);
    cfgSelectFrom = cfgNative;
    cfgSelectTo = cfgOther;
    record = WkN51ObserveRegisterDriver(other);
    cfgSelectFrom = cfgSelectTo = NULL;
    CHECK(record && other[2] == frame[2]);
    WkN51RegisterDriverDone(0, record);
    CHECK(classReads == reads);
    CHECK(strstr(logText, "WKN51: reg hook enter devnode=0x00000003 handler="));
    CHECK(strstr(logText, "WKN51: reg hook exit passthrough devnode=0x00000003 handler="));
    CHECK(strstr(logText, "WKN51: reg hook exit devnode=0x00000003 handler="));
    qualifyConfig(5);
    other[1] = 5, other[2] = frame[2];
    CHECK(WkN51ObserveRegisterDriver(other) == 0);       /* the thunk itself is not kept */
    CHECK(other[2] == frame[2]);

    /* Without a listener every call reaches the handler unchanged. */
    cfgCalls = cfgListened = 0;
    CHECK(thunk(1, 2, 3, 0x55, 9) == 0x77 && cfgCalls == 1 && !cfgListened);
    CHECK(cfgLast[0] == 1 && cfgLast[1] == 2 && cfgLast[2] == 3 && cfgLast[3] == 0x55 && cfgLast[4] == 9);
    /* A devnode the table does not hold is answered CR_DEFAULT. */
    cfgOtherCalls = 0;
    CHECK(thunk(1, 0, 6, 0, 0) == 0x66 && cfgOtherCalls == 1);
    CHECK(thunk(1, 0, 5, 0, 0) == 1 && thunk(1, 0, 7, 0, 0) == 1 && cfgCalls == 1);

    CHECK(!listenConfig(7, (void *)cfgListener));
    CHECK(listenConfig(3, (void *)cfgListener) == (void *)1);
    /* A start or a stop is not heard; the query, its failure and the
     * removals are, each before the handler. */
    CHECK(thunk(1, 0, 3, 0x55, 0) == 0x77 && !cfgListened);
    CHECK(thunk(2, 0, 3, 0x55, 0) == 0x77 && !cfgListened);
    CHECK(thunk(3, 1, 3, 0x55, 0) == 0x77 && cfgListened == 1 && cfgListenOrder < cfgOrder);
    CHECK(cfgHeard[0] == 3 && cfgHeard[1] == 3 && cfgHeard[2] == 1);
    CHECK(thunk(9, 0, 3, 0x55, 0) == 0x77 && cfgListened == 2 && cfgHeard[1] == 9);
    CHECK(thunk(0x0c, 0, 3, 0x55, 0) == 0x77 && cfgListened == 3 && cfgHeard[1] == 0x0c);
    CHECK(thunk(0x0e, 0, 3, 0x55, 0) == 0x77 && cfgListened == 4 && cfgHeard[1] == 0x0e);
    CHECK(thunk(4, 0, 3, 0x55, 0) == 0x77 && cfgListened == 5 && cfgHeard[1] == 4 &&
          cfgListenOrder < cfgOrder && cfgLast[0] == 4);
    /* A removal the handler did not accept keeps the registration. */
    CHECK(thunk(1, 0, 3, 0x55, 0) == 0x77 && cfgListened == 5);
    /* An accepted removal ends it. Reuse before teardown passes through. */
    cfgRemoveAccepted = 1;
    CHECK(thunk(4, 0, 3, 0x55, 0) == 0 && cfgListened == 6);
    cfgRemoveAccepted = 0;
    CHECK(thunk(1, 0, 3, 0x55, 0) == 1 && cfgListened == 6);
    frame[2] = (unsigned long)(size_t)cfgNative;
    CHECK(WkN51ObserveRegisterDriver(frame) == 0 && frame[2] == (unsigned long)(size_t)cfgNative);
    nativeLookup(WK51_ROUTE_DEVNODE_REMOVE, (void *)3, NULL);
    qualifyConfig(3);
    record = WkN51ObserveRegisterDriver(frame);
    WkN51RegisterDriverDone(0, record);
    CHECK(frame[2] == (unsigned long)(size_t)thunk);
    CHECK(thunk(1, 0, 3, 0x55, 0) == 0x77);
    stopInside = 1;
    stopAnswer = (void *)7;
    CHECK(thunk(3, 1, 3, 0x55, 0) == 0x77 && stopAnswer == NULL);
    stopInside = 0;
    CHECK(nativeLookup(WK51_REMOVAL_LISTEN, NULL, NULL) == (void *)1);
    /* A registration CONFIGMG refuses leaves the table as it was. */
    qualifyConfig(4);
    frame[1] = 4, frame[2] = (unsigned long)(size_t)cfgNative;
    record = WkN51ObserveRegisterDriver(frame);
    CHECK(frame[2] == (unsigned long)(size_t)thunk);
    WkN51RegisterDriverDone(0x1f, record);
    CHECK(thunk(1, 0, 4, 0, 0) == 1);
    CHECK(!listenConfig(4, (void *)cfgListener));
    frame[2] = (unsigned long)(size_t)cfgNative;
    record = WkN51ObserveRegisterDriver(frame);
    WkN51RegisterDriverDone(0, record);
    CHECK(thunk(1, 0, 4, 0, 0) == 0x77);
    frame[1] = 3;
    CHECK(thunk(4, 0, 3, 0x55, 0) == 0x77 && cfgListened == 7);
    /* A refused registration of a devnode already wrapped keeps its
     * handler: the other handler is never called. */
    frame[2] = (unsigned long)(size_t)cfgOther;
    record = WkN51ObserveRegisterDriver(frame);
    CHECK(frame[2] == (unsigned long)(size_t)thunk);
    WkN51RegisterDriverDone(0x1f, record);
    cfgOtherCalls = 0;
    CHECK(thunk(1, 0, 3, 0x55, 0) == 0x77 && !cfgOtherCalls);
    /* Nested registrations each undo only their own: an inner one that
     * CONFIGMG accepts stays when the outer one is refused. */
    frame[1] = 4, frame[2] = (unsigned long)(size_t)cfgNative;
    outer = WkN51ObserveRegisterDriver(frame);
    other[0] = 0, other[1] = 4, other[2] = (unsigned long)(size_t)cfgOther, other[3] = 0, other[4] = 0;
    record = WkN51ObserveRegisterDriver(other);
    CHECK(outer && record && record != outer);
    WkN51RegisterDriverDone(0, record);
    WkN51RegisterDriverDone(0x1f, outer);
    CHECK(thunk(1, 0, 4, 0, 0) == 0x66 && cfgOtherCalls == 1);
    /* An inner call the observer skips leaves the outer one's record: the
     * outer refusal still puts the slot back. */
    frame[2] = (unsigned long)(size_t)cfgNative;
    outer = WkN51ObserveRegisterDriver(frame);
    other[1] = 7, other[2] = (unsigned long)(size_t)cfgNative;
    CHECK(WkN51ObserveRegisterDriver(other) == 0);
    WkN51RegisterDriverDone(0, 0);
    WkN51RegisterDriverDone(0x1f, outer);
    CHECK(thunk(1, 0, 4, 0, 0) == 0x66 && cfgOtherCalls == 2);
    /* An inner registration of the same handler, accepted, stays when the
     * outer one is refused. */
    frame[2] = (unsigned long)(size_t)cfgNative;
    outer = WkN51ObserveRegisterDriver(frame);
    other[1] = 4, other[2] = (unsigned long)(size_t)cfgNative;
    record = WkN51ObserveRegisterDriver(other);
    CHECK(outer && record);
    WkN51RegisterDriverDone(0, record);
    WkN51RegisterDriverDone(0x1f, outer);
    CHECK(thunk(1, 0, 4, 0, 0) == 0x77 && cfgOtherCalls == 2);
    /* Two registrations under way, both refused, in the order they were
     * made: the slot ends as it was before either. */
    frame[2] = (unsigned long)(size_t)cfgOther;
    outer = WkN51ObserveRegisterDriver(frame);
    other[1] = 4, other[2] = (unsigned long)(size_t)cfgNative;
    record = WkN51ObserveRegisterDriver(other);
    CHECK(outer && record);
    WkN51RegisterDriverDone(0x1f, outer);
    WkN51RegisterDriverDone(0x1f, record);
    CHECK(thunk(1, 0, 4, 0, 0) == 0x77 && cfgOtherCalls == 2);
    /* The same, the first accepted and the second refused: the first stays. */
    frame[2] = (unsigned long)(size_t)cfgOther;
    outer = WkN51ObserveRegisterDriver(frame);
    other[2] = (unsigned long)(size_t)cfgNative;
    record = WkN51ObserveRegisterDriver(other);
    WkN51RegisterDriverDone(0, outer);
    WkN51RegisterDriverDone(0x1f, record);
    CHECK(thunk(1, 0, 4, 0, 0) == 0x66 && cfgOtherCalls == 3);
    /* Every record was given back: eight registrations at once still wrap. */
    {
        unsigned long held[8];
        unsigned k;
        frame[1] = 3, frame[2] = (unsigned long)(size_t)cfgNative;
        for (k = 0; k < 8; ++k) {
            frame[2] = (unsigned long)(size_t)cfgNative;
            held[k] = WkN51ObserveRegisterDriver(frame);
            CHECK(held[k] != 0 && frame[2] == (unsigned long)(size_t)thunk);
        }
        /* A ninth has no record and keeps its own handler. */
        frame[2] = (unsigned long)(size_t)cfgNative;
        CHECK(WkN51ObserveRegisterDriver(frame) == 0 && frame[2] == (unsigned long)(size_t)cfgNative);
        for (k = 8; k-- > 0;) WkN51RegisterDriverDone(0, held[k]);
        CHECK(!listenConfig(3, (void *)cfgListener));
    }

    /* Withdraw the route independently of the live native delegate. */
    nativeLookup(WK51_ROUTE_DEVNODE_REMOVE, (void *)6, NULL);
    CHECK(!listenConfig(6, (void *)cfgListener));
    CHECK(!nativeLookup(WK51_ROUTE_DEVNODE_ADD, (void *)6, NULL));
    other[1] = 6, other[2] = (unsigned long)(size_t)cfgNative;
    CHECK(WkN51ObserveRegisterDriver(other) == 0);
    CHECK(thunk(0x0c, 0, 6, 0, 0) == 0x66 && cfgListened == 7);
    for (k = 0; k < 100; ++k) WkN51ObserveRegisterDriver(other);
    CHECK(classReads == reads);

    /* An uncoordinated SEH chain leaves even the routed PDO alone. */
    reset();
    selectorReject = 1;
    WkW120VxdDeviceInit();
    CHECK(!nativeLookup(WK51_ROUTE_DEVNODE_ADD, (void *)3, NULL));
    CHECK(WkN51ObserveRegisterDriver(other) == 0);
    CHECK(!listenConfig(3, (void *)cfgListener));
    selectorReject = 0;

    /* A refused hook: the image is told removals cannot reach it. */
    reset();
    registerHooks = 0;
    registerReject = 1;
    WkW120VxdDeviceInit();
    CHECK(registerHooks == 1 && strstr(logText, "WKN51: Register_Device_Driver hook refused"));
    CHECK(nativeLookup && !listenConfig(3, (void *)cfgListener));
    /* No listener is kept: a stop finds none under way and none to clear. */
    if (nativeLookup) CHECK(nativeLookup(WK51_REMOVAL_LISTEN, NULL, NULL) == (void *)1);
    registerReject = 0;
}

/* The 98 SE order for a WDM Net devnode: NTKERN registers its handler,
 * NDIS.VXD asks CONFIGMG for the devnode's handler, registers its own and
 * calls the one it was given from its own for every function but CONFIG_STOP
 * and CONFIG_REMOVE (record 0119, section 4.7). */
void WK_CDECL WkN51GetHandlerDone(unsigned long result, unsigned long *arguments);
static CFG_HANDLER cfgChain;
static unsigned cfgUpperCalls, cfgUpperDepth, cfgUpperSelf;

static unsigned long WK_CDECL cfgUpper(unsigned long function, unsigned long sub, unsigned long node,
    unsigned long reference, unsigned long flags)
{
    unsigned long result = 1;

    ++cfgUpperCalls;
    if (cfgUpperDepth) {
        cfgUpperSelf = 1;      /* reached itself through the handler it was given */
        return 0x13;
    }
    ++cfgUpperDepth;
    if (cfgChain && function != 2 && function != 4)
        result = cfgChain(function, sub, node, reference, flags);
    --cfgUpperDepth;
    return result;
}

static void handlerAskedTest(void)
{
    unsigned long frame[5], asked[3], address, record;
    CFG_HANDLER thunk;

    reset();
    registerHooks = registerReject = handlerHooks = handlerReject = 0;
    WkW120VxdDeviceInit();
    CHECK(published == 1 && handlerHooks == 1 && registerHooks == 1);
    CHECK(nativeLookup);
    if (!nativeLookup) return;
    qualifyConfig(3);
    frame[0] = 0x1234, frame[1] = 3, frame[2] = (unsigned long)(size_t)cfgNative, frame[3] = 0x55, frame[4] = 0x0f;
    record = WkN51ObserveRegisterDriver(frame);
    CHECK(record != 0 && frame[2] != (unsigned long)(size_t)cfgNative);
    WkN51RegisterDriverDone(0, record);
    thunk = (CFG_HANDLER)(size_t)frame[2];

    /* CONFIGMG holds the thunk: the asker is given the handler it stands for. */
    address = (unsigned long)(size_t)thunk;
    asked[0] = 3, asked[1] = (unsigned long)(size_t)&address, asked[2] = 0;
    WkN51GetHandlerDone(0, asked);
    CHECK(address == (unsigned long)(size_t)cfgNative);
    CHECK(asked[0] == 3 && asked[1] == (unsigned long)(size_t)&address && asked[2] == 0);
    CHECK(strstr(logText, "WKN51: handler asked devnode=0x00000003 handler="));
    cfgChain = (CFG_HANDLER)(size_t)address;
    frame[2] = (unsigned long)(size_t)cfgUpper, frame[4] = 0x0f;
    record = WkN51ObserveRegisterDriver(frame);
    CHECK(record != 0 && frame[2] == (unsigned long)(size_t)thunk);
    WkN51RegisterDriverDone(0, record);
    /* A start reaches the upper handler once and the lower one once from it. */
    cfgCalls = cfgListened = cfgUpperCalls = cfgUpperSelf = 0;
    CHECK(thunk(1, 0, 3, 0x55, 0) == 0x77 && cfgUpperCalls == 1 && cfgCalls == 1 && !cfgUpperSelf);
    /* A removal is heard once, before the upper handler. */
    CHECK(listenConfig(3, (void *)cfgListener) == (void *)1);
    CHECK(thunk(4, 0, 3, 0x55, 0) == 1 && cfgUpperCalls == 2 && cfgCalls == 1 && cfgListened == 1);
    CHECK(nativeLookup(WK51_REMOVAL_LISTEN, NULL, NULL) == (void *)1);
    /* Asked again, the answer is the newest handler. */
    address = (unsigned long)(size_t)thunk;
    WkN51GetHandlerDone(0, asked);
    CHECK(address == (unsigned long)(size_t)cfgUpper);
    /* A refused question, another handler's address and a devnode the table
     * does not hold are left as CONFIGMG answered. */
    address = (unsigned long)(size_t)thunk;
    WkN51GetHandlerDone(0x1f, asked);
    CHECK(address == (unsigned long)(size_t)thunk);
    address = (unsigned long)(size_t)cfgOther;
    WkN51GetHandlerDone(0, asked);
    CHECK(address == (unsigned long)(size_t)cfgOther);
    asked[0] = 7, address = (unsigned long)(size_t)thunk;
    WkN51GetHandlerDone(0, asked);
    CHECK(address == (unsigned long)(size_t)thunk);
    asked[0] = 3, asked[1] = 0;
    WkN51GetHandlerDone(0, asked);
    /* The handler given is the one WKW120 selected for the registration. */
    qualifyConfig(6);
    frame[1] = 6, frame[2] = (unsigned long)(size_t)cfgNative;
    cfgSelectFrom = cfgNative;
    cfgSelectTo = cfgOther;
    record = WkN51ObserveRegisterDriver(frame);
    cfgSelectFrom = cfgSelectTo = NULL;
    CHECK(record != 0);
    WkN51RegisterDriverDone(0, record);
    asked[0] = 6, asked[1] = (unsigned long)(size_t)&address, address = (unsigned long)(size_t)thunk;
    WkN51GetHandlerDone(0, asked);
    CHECK(address == (unsigned long)(size_t)cfgOther);
    cfgChain = NULL;

    /* A refused Get_DevNode_Handler hook: no registration is hooked, no
     * devnode qualifies and the image is told removals cannot reach it. */
    reset();
    registerHooks = handlerHooks = 0;
    handlerReject = 1;
    WkW120VxdDeviceInit();
    CHECK(handlerHooks == 1 && registerHooks == 0);
    CHECK(strstr(logText, "WKN51: Get_DevNode_Handler hook refused"));
    CHECK(nativeLookup && !nativeLookup(WK51_ROUTE_DEVNODE_ADD, (void *)3, NULL));
    frame[1] = 3, frame[2] = (unsigned long)(size_t)cfgNative;
    CHECK(WkN51ObserveRegisterDriver(frame) == 0 && frame[2] == (unsigned long)(size_t)cfgNative);
    CHECK(nativeLookup && !listenConfig(3, (void *)cfgListener));
    handlerReject = 0;
}

static void bindingDetectorCases(void)
{
    const WKW120_NAME *names = WkW120Entries[0].Names;
    unsigned i, index = WKN51_EXPORT_COUNT;
    for (i = 0; i < WKN51_EXPORT_COUNT; ++i)
        if (names[i].Detect == WKN51_FE_SE_FIRST) index = i;
    CHECK(index < WKN51_EXPORT_COUNT);
    if (index == WKN51_EXPORT_COUNT) return;

    probeSetup();
    WkN51ProbeControl(0);
    probeDeviceInit();
    CHECK(nativeLookup && nativeLookup(WK51_SE_NDIS_ABSENT, NULL, names[index].Name));
    CHECK(nativeLookup && !nativeLookup(WK51_SE_NDIS_ABSENT, NULL, "NdisGetReceivedPacket"));

    probeSetup();
    WkN51ProbeControl(0);
    detectors[names[index].Detect] = 0;
    skipIndex = index;
    skipSecond = 1;
    probeDeviceInit();
    CHECK(nativeLookup && !nativeLookup(WK51_SE_NDIS_ABSENT, NULL, names[index].Name));

    probeSetup();
    WkN51ProbeControl(0);
    detectors[names[index].Detect] = -12;
    probeDeviceInit();
    CHECK(!nativeLookup && !libraries && !added);

    applySetup();
    WkN51ProbeControl(0);
    hookName(names[index].Name, 35, 2);
    skipIndex = index;
    skipSecond = 1;
    expectedBase = 37;
    probeDeviceInit();
    CHECK(nativeLookup && !nativeLookup(WK51_SE_NDIS_ABSENT, NULL, names[index].Name));

    probeSetup();
    WkN51ProbeControl(0);
    detectors[WKN51_SAFE_QUERY] = 0;
    probeDeviceInit();
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT - WKN51_FE_SE_COUNT);
    CHECK(nativeLookup && !nativeLookup(WK51_SE_NDIS_ABSENT, NULL, names[index].Name));
}

int main(int argc, char **argv)
{
    unsigned i, j, cancelIndex = WkN50Entry.Count, poolIndex = WKN51_EXPORT_COUNT, poolDetector = 0;
    unsigned unloadIndex = WKN51_EXPORT_COUNT;
    const char *directory = argc >= 2 ? argv[1] : "C:\\WINDOWS";
    failFast = getenv("WK51_TEST_FAIL_FAST") != NULL;
    if (!strcmp(directory, "--no-detector")) {
        applyWithoutDetectors();
        refuseFeCompanionWithoutDetector();
        printf("wkn51vxd without detectors: %u checks, %u failures\n", checks, failures);
        return failures != 0;
    }
    /* First Edition adds its four own names, NdisInitializeString and
     * NdisQueryBufferSafe to the shared ones, less WkN51NativeProbe and
     * NdisGetPoolFromPacket, four FE gap names, three coverage names and
     * five FE-only binding names; the shared table's FDDI names are First
     * Edition's own (record 0044, 3.3.4). */
    CHECK(WkN50Entry.Count == WKN51_EXPORT_COUNT - WKN51_FDDI_COUNT + 3 + WKN50_GAP_COUNT + 3 + WKN50_BINDING_COUNT);
    /* The FDDI names: detectors from WKN51_FDDI_FIRST in name order, none
     * in the First Edition table, and the highest detector number. */
    {
        unsigned fddi = 0;
        for (i = 0; i < WKN51_EXPORT_COUNT; ++i) {
            const WKW120_NAME *name = &WkW120Entries[0].Names[i];
            if (strncmp(name->Name, "Fddi", 4)) continue;
            CHECK(name->Detect == WKN51_FDDI_FIRST + fddi);
            ++fddi;
            for (j = 0; j < WkN50Entry.Count; ++j) CHECK(strcmp(WkN50Entry.Names[j].Name, name->Name) != 0);
        }
        CHECK(fddi == WKN51_FDDI_COUNT && WKN51_FDDI_COUNT == 18);
        CHECK(WKN51_DETECTOR_COUNT == WKN51_FDDI_FIRST + WKN51_FDDI_COUNT - 1);
    }
    /* Each gap name has its own detector and is published on First Edition only. */
    {
        static const char *const gap[] = { "NdisAcquireReadWriteLock", "NdisInitializeReadWriteLock",
            "NdisMSetMiniportSecondary", "NdisReleaseReadWriteLock" };
        unsigned g, seen = 0;
        CHECK(WKN50_GAP_COUNT == 4 &&
              WKN50_GAP_FIRST == 30 && WKN50_GAP_FIRST + WKN50_GAP_COUNT - 1 == 33 &&
              WKN50_GAP_FIRST + WKN50_GAP_COUNT <= WKN51_FE_SE_FIRST);
        for (g = 0; g < sizeof(gap) / sizeof(gap[0]); ++g) {
            for (i = 0; i < WKN51_EXPORT_COUNT; ++i)
                CHECK(strcmp(WkW120Entries[0].Names[i].Name, gap[g]) != 0);
            for (j = 0; j < WkN50Entry.Count; ++j) {
                if (strcmp(WkN50Entry.Names[j].Name, gap[g])) continue;
                CHECK(WkN50Entry.Names[j].Detect >= WKN50_GAP_FIRST &&
                      WkN50Entry.Names[j].Detect < WKN50_GAP_FIRST + WKN50_GAP_COUNT);
                seen |= 1u << (WkN50Entry.Names[j].Detect - WKN50_GAP_FIRST);
            }
        }
        CHECK(seen == 0x0fu);
    }
    for (i = 0; i < WKN51_EXPORT_COUNT; ++i)
        CHECK(strcmp(WkW120Entries[0].Names[i].Name, "NdisMInitializeScatterGatherDma") != 0);
    /* The First Edition table has no MDL translation (question 1051). */
    for (j = 0; j < WkN50Entry.Count; ++j) {
        CHECK(strcmp(WkN50Entry.Names[j].Name, "NdisMInitializeScatterGatherDma") != 0);
        CHECK(strcmp(WkN50Entry.Names[j].Name, "NdisMRemoveMiniport") != 0);
    }
    for (i = 0; i < WKN51_EXPORT_COUNT; ++i) {
        const WKW120_NAME *name = &WkW120Entries[0].Names[i];
        for (j = 0; j < WkN50Entry.Count; ++j)
            if (!strcmp(name->Name, WkN50Entry.Names[j].Name)) break;
        if (!strncmp(name->Name, "Fddi", 4)) continue;
        if (!strcmp(name->Name, "WkN51NativeProbe") || !strcmp(name->Name, "NdisGetPoolFromPacket")) {
            CHECK(j == WkN50Entry.Count);
            if (!strcmp(name->Name, "NdisGetPoolFromPacket")) {
                poolIndex = i;
                poolDetector = name->Detect;
            }
            continue;
        }
        CHECK(j < WkN50Entry.Count && name->Detect &&
              name->Detect == WkN50Entry.Names[j].Detect);
        if (!strcmp(name->Name, "NdisCancelSendPackets")) cancelIndex = j;
        if (!strcmp(name->Name, "NdisMRegisterUnloadHandler")) {
            unloadIndex = i;
            CHECK(name->Detect == 27);
        }
    }
    CHECK(cancelIndex < WkN50Entry.Count);
    CHECK(poolDetector && poolDetector <= WKN51_DETECTOR_COUNT);
    CHECK(unloadIndex < WKN51_EXPORT_COUNT);
    if (cancelIndex >= WkN50Entry.Count || !poolDetector || poolDetector > WKN51_DETECTOR_COUNT ||
        unloadIndex >= WKN51_EXPORT_COUNT) return 1;

    reset();
    CHECK(strlen(directory) < sizeof(initDirectory));
    if (strlen(directory) >= sizeof(initDirectory)) return 1;
    strcpy(initDirectory, directory);
    WkW120VxdDeviceInit();
    probeAfterInit(directory);
    nextLevelCase();
    CHECK(!strcmp(library, "C:\\WINDOWS\\SYSTEM\\WKN51\\WKN51L.SYS"));
    CHECK(strstr(logText, "WKN51: selected library: WKN51L.SYS"));
    CHECK(loads == WKN51_EXPORT_COUNT + 2 && libraries == 1 && initialized == 1);
    CHECK(added == 1 && published == 1 && publishedCount == WKN51_EXPORT_COUNT && !released);
    CHECK(poolPublished == 1);
    CHECK(powerHandler && powerEvents == 1 && lastAc == 1);
    acLine = 0;
    CHECK(!powerHandler(8, 0) && powerEvents == 1);
    CHECK(!powerHandler(7, 0) && powerEvents == 2 && lastAc == 0);
    acLine = 255;
    CHECK(!powerHandler(7, 0) && powerEvents == 2);
    WkW120VxdInitComplete();          /* registered once: no retry */
    CHECK(powerCalls == 4 && vpowerdAsks == 2);

    /* docs/issues/0010: no VPOWERD, or a provider lacking either service,
     * calls neither service, at Device_Init or at the Init_Complete retry,
     * and the library still publishes. */
    for (i = 0; i < 3; ++i) {
        reset();
        vpowerdSlots = i == 0 ? 0 : i == 1 ? 1u << 0x0a : 1u << 0x0c;
        WkW120VxdDeviceInit();
        CHECK(added == 1 && published == 1 && publishedCount == WKN51_EXPORT_COUNT);
        CHECK(!powerCalls && !powerHandler && !powerEvents);
        CHECK(!strstr(logText, "VPOWERD power services unavailable"));
        WkW120VxdInitComplete();
        CHECK(!powerCalls && !powerHandler && !powerEvents);
        CHECK(strstr(logText, "WKN51: VPOWERD power services unavailable, no AC line reports for: WKN51L.SYS"));
        logText[0] = 0;
        WkW120VxdInitComplete();      /* logged once */
        CHECK(!logText[0] && !powerCalls);
    }

    /* VPOWERD initialized after this VxD: registered at Init_Complete. */
    reset();
    vpowerdSlots = 0;
    WkW120VxdDeviceInit();
    CHECK(!powerCalls && !powerHandler);
    vpowerdSlots = (1u << 0x0a) | (1u << 0x0c);
    acLine = 0;
    WkW120VxdInitComplete();
    CHECK(powerHandler && powerEvents == 1 && lastAc == 0 && powerCalls == 2);
    CHECK(!strstr(logText, "VPOWERD power services unavailable"));
    WkW120VxdInitComplete();
    CHECK(powerCalls == 2);

    /* A refused registration is logged, not retried. */
    reset();
    registerStatus = 1;
    WkW120VxdDeviceInit();
    CHECK(!powerHandler && powerEvents == 1 && powerCalls == 2);
    CHECK(strstr(logText, "WKN51: could not register power callback: WKN51L.SYS"));
    WkW120VxdInitComplete();
    CHECK(powerCalls == 2);

    reset();
    detectors[WKN51_SAFE_QUERY] = 0;
    detectors[27] = 0;
    skipIndex = unloadIndex;
    skipSecond = 1;
    WkW120VxdDeviceInit();
    CHECK(!strcmp(library, "C:\\WINDOWS\\SYSTEM\\WKN51\\WKN51M.SYS"));
    CHECK(strstr(logText, "WKN51: selected library: WKN51M.SYS"));
    CHECK(added == 1 && published == 1 && publishedCount == WKN51_EXPORT_COUNT - WKN51_FE_SE_COUNT - 1);
    CHECK(poolPublished == 1);

    reset();
    detectors[poolDetector] = 0;
    skipIndex = poolIndex;
    skipSecond = 1;
    WkW120VxdDeviceInit();
    CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT - 1 && !poolPublished);

    reset();
    detectors[poolDetector] = -12;
    WkW120VxdDeviceInit();
    CHECK(!libraries && !added && !poolPublished);
    CHECK(strstr(logText, "detector failed: NdisGetPoolFromPacket"));

    reset();
    for (skipIndex = 0; skipIndex < WKN51_EXPORT_COUNT; ++skipIndex)
        if (!strcmp(WkW120Entries[0].Names[skipIndex].Name, "NdisMGetDmaAlignment")) break;
    CHECK(skipIndex < WKN51_EXPORT_COUNT);
    if (skipIndex < WKN51_EXPORT_COUNT) {
        CHECK(WkW120Entries[0].Names[skipIndex].Detect == 20);
        detectors[20] = 0;
        skipSecond = 1;
        WkW120VxdDeviceInit();
        CHECK(added == 1 && publishedCount == WKN51_EXPORT_COUNT - 1);
    }

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "WKN51: native gate absent: NdisMRegisterMiniport"));
    CHECK(!strstr(logText, "could not be determined"));
    CHECK(loads == 4 && !libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = 0;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "WKN51: native gate absent: NdisIMRegisterDevice"));
    CHECK(loads == 4 && !libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = -12;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "detector failed (could not be determined): NdisMRegisterMiniport"));
    CHECK(loads == 4 && !libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = 0;
    detectors[WKN50_IM_DEVICE] = -12;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "detector failed (could not be determined): NdisIMRegisterDevice"));
    CHECK(loads == 4 && !libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN51_SAFE_QUERY] = 0;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "unexpected native gate present: NdisQueryBufferSafe"));
    CHECK(loads == 4 && !libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_IM_DEVICE] = 0;
    WkW120VxdDeviceInit();
    CHECK(!libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    expected = &WkN50Entry;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "WKN51: selected library: WKN50F.SYS"));
    CHECK(libraries == 1 && initialized == 1 && added == 1 && !released);
    CHECK(published == 1 && publishedCount == WkN50Entry.Count);
    CHECK(!nativeLookup && !powerHandler && !probeClosed);
    CHECK(companionAdds == 2 && !companionRemoves && companionTables == 6);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WkN50HalEntry.Names[0].Detect] = 0;
    expected = &WkN50Entry;
    failAdd = 1;
    WkW120VxdDeviceInit();
    CHECK(companionAdds == 2 && companionRemoves == 2 && !companionTables);
    CHECK(added == 1 && released == 1 && !published);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    expected = &WkN50Entry;
    failCompanion = 2;
    WkW120VxdDeviceInit();
    CHECK(companionAdds == 2 && companionRemoves == 1 && !companionTables);
    CHECK(!added && released == 1 && !published);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WkN50KernelEntry.Names[0].Detect] = -12;
    WkW120VxdDeviceInit();
    CHECK(!libraries && !companionAdds && !added && !published);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    expected = &WkN50Entry;
    missingPublish = 1;
    WkW120VxdDeviceInit();
    CHECK(libraries == 1 && released == 1 && !initialized && !added && !published);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WKN50_DEREGISTER] = 0;
    WkW120VxdDeviceInit();
    CHECK(!libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WkN50Entry.Names[cancelIndex].Detect] = 0;
    expected = &WkN50Entry;
    skipSecond = 1;
    skipIndex = cancelIndex;
    WkW120VxdDeviceInit();
    CHECK(libraries == 1 && initialized == 1 && added == 1);
    CHECK(published == 1 && publishedCount == (unsigned)WkN50Entry.Count - 1);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WkN50Entry.Names[cancelIndex].Detect] = -12;
    WkW120VxdDeviceInit();
    CHECK(!libraries && !added);
    CHECK(strstr(logText, "detector failed: NdisCancelSendPackets"));

    reset();
    detectors[WKN51_NATIVE_NDIS] = -12;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "WKN51: native gate could not be determined: NdisMRegisterDevice"));
    CHECK(!strstr(logText, "native gate absent"));
    CHECK(loads == 1 && !libraries && !added);

    reset();
    detectors[WKN51_SAFE_QUERY] = -12;
    WkW120VxdDeviceInit();
    CHECK(loads == 2 && !libraries && !added);
    CHECK(strstr(logText, "WKN51: detector failed: NdisQueryBufferSafe"));

    reset();
    detectors[2] = -12;
    WkW120VxdDeviceInit();
    /* The FDDI names sort first; their detectors are read before it. */
    CHECK(loads == 4 + WKN51_FDDI_COUNT && !libraries && !added);
    CHECK(strstr(logText, "WKN51: detector failed: NdisCancelSendPackets"));

    reset();
    failFree = 1;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "WKN51: could not release detector: C:\\WINDOWS\\SYSTEM\\WKN51\\WKD00018.SYS\r\n"));
    CHECK(strstr(logText, "WKN51: native gate could not be determined: NdisMRegisterDevice"));
    CHECK(!strstr(logText, "native gate absent"));
    CHECK(loads == 1 && !libraries && !added);

    reset();
    detectors[WKN51_SAFE_QUERY] = 0;
    failLoad = 1;
    WkW120VxdDeviceInit();
    CHECK(libraries == 1 && !initialized && !added);
    CHECK(strstr(logText, "load of WKN51M.SYS -12"));
    CHECK(!strstr(logText, "load of WKN51L.SYS"));

    reset();
    missingPublish = 1;
    WkW120VxdDeviceInit();
    CHECK(libraries == 1 && !initialized && !added && released == 1);

    reset();
    missingPublish = failLibraryFree = 1;
    WkW120VxdDeviceInit();
    CHECK(!added && released == 1);
    CHECK(strstr(logText, "WKN51: could not release library: WKN51L.SYS"));

    reset();
    missingExport = 1;
    WkW120VxdDeviceInit();
    CHECK(initialized == 1 && !added && released == 1 && !published);

    reset();
    failAdd = 1;
    WkW120VxdDeviceInit();
    CHECK(added == 1 && released == 1 && !published);

    configRemovalTest();
    seRemovalTest();
    routeThreadProbeTest();
    handlerAskedTest();
    probeTest();
    probeTraceTest();
    loaderTraceTest();
    fallbackPublicationTest(argc == 3);
    earlyPublishTest();
    earlyListenerTest();
    applyTest(directory);
    bindingDetectorCases();
    printf("wkn51vxd: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
