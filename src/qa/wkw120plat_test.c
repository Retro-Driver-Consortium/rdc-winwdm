/* Host test of WKW120.VXD's platform adapter (src/kernel/wkw120vxd_plat.c;
 * design records 0039, section 3.5, 0041, section 6, and 0042, sections 4.1
 * and 4.5), with the VMM's and VXDLDR's thunks replaced: the heap asked for
 * zeroed memory (HEAPZEROINIT), the paths built under <Windows>\SYSTEM\WKW120\
 * with or without the directory's trailing backslash, the library loaded
 * with PELDR_LOADFLAG_KEEP_INIT as _PELDR_LoadModuleEx's last argument, a
 * detector refused with -9 taken as absent, nothing loaded at all when the
 * Windows directory is unknown, empty or too long, and the option and mark
 * read and written by the registry thunks.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const char *configDir;
static unsigned long heapFlags, loadFlags, loadList;
static char loaded[300];
static int loads, loadExs, frees;
static long loadAnswer, loadExAnswer, addAnswer;
static int adds, bridgeEnabled, keepTable, haveEntry;
static const char *workingDetector;
static int usbdTest, usbdAdds, usbdFailAdd;
static unsigned long usbdResident, usbdDrivers, usbdSystem, freedModules[4];
static int usbdUndecorated, usbdDecorated, usbdFallback;
static void *usbdAddress;
static int decoratedRoutine, fallbackRoutine;
static int portClsTest, portClsAdds, portClsFailAdd, portClsMissingFactory;
static int portClsFailSetter, portClsMissingShim, portClsSets, portClsLookups;
static int portClsFactory, portClsShim;
static void *portClsFactorySet;
static unsigned long portClsResident, portClsDrivers, portClsSystem, portClsSupplement;
static unsigned long ksModule, drmModule, ksResident, drmResident;
static long drmLoadFailure;
static const char *portClsPaths[8];

static long portClsSetFactory(void *factory)
{
    ++portClsSets;
    if (portClsFailSetter) return -1;
    portClsFactorySet = factory;
    return 0;
}

#include "../kernel/wkw120vxd.h"
void *WK_CDECL WkW120HeapAllocate(unsigned long bytes, unsigned long flags)
{ heapFlags = flags; return calloc(1, bytes); }
void WK_CDECL WkW120HeapFree(void *address, unsigned long flags) { (void)flags; free(address); }
long WK_CDECL WkW120PeldrLoadModuleEx(unsigned long *module, const char *file, unsigned long list, unsigned long flags)
{
    ++loadExs;
    strcpy(loaded, file);
    loadList = list;
    loadFlags = flags;
    *module = 1;
    if (portClsTest) {
        CHECK(flags == 4 && list == 0);
        static const char *const paths[] = {
            "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\KS.SYS", "C:\\WINDOWS\\SYSTEM\\KS.SYS",
            "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\DRMK.SYS", "C:\\WINDOWS\\SYSTEM\\DRMK.SYS",
            "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\PORTCLS.SYS", "C:\\WINDOWS\\SYSTEM\\PORTCLS.SYS",
            "C:\\WINDOWS\\SYSTEM\\WKW120\\WKW120.SYS"
        };
        unsigned long modules[] = { ksModule, 0, drmModule, 0,
            portClsDrivers, portClsSystem, portClsSupplement };
        unsigned i;
        for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
            if (!strcmp(file, paths[i])) break;
        CHECK(i < sizeof(paths) / sizeof(paths[0]) && loadExs <= 8);
        if (i == sizeof(paths) / sizeof(paths[0]) || loadExs > 8) return -1;
        portClsPaths[loadExs - 1] = paths[i];
        *module = modules[i];
        if (i == 2 && !*module) return drmLoadFailure;
        if (i == 3) return -3;
        return *module ? 0 : -12;
    }
    if (usbdTest) {
        if (strstr(file, "SYSTEM32")) *module = usbdDrivers;
        else if (strstr(file, "USBD.SYS")) *module = usbdSystem;
        else *module = usbdFallback ? 4 : 0;
        return *module ? 0 : -12;
    }
    return strstr(file, "WKD") && (!workingDetector || strcmp(file, workingDetector)) ? loadExAnswer : 0;
}
long WK_CDECL WkW120PeldrLoadModule(unsigned long *module, const char *file, unsigned long list)
{ (void)list; ++loads; strcpy(loaded, file); *module = 2; return loadAnswer; }
unsigned long WK_CDECL WkW120PeldrGetModuleHandle(const char *name)
{
    if (portClsTest) {
        ++portClsLookups;
        if (!strcmp(name, "ks.sys")) return ksResident;
        if (!strcmp(name, "drmk.sys")) return drmResident;
        CHECK(!strcmp(name, "portcls.sys"));
        return portClsResident;
    }
    CHECK(!strcmp(name, "usbd.sys"));
    return usbdResident;
}
long WK_CDECL WkW120PeldrFreeModule(unsigned long module, unsigned long list)
{
    (void)list;
    if ((usbdTest || portClsTest) && frees < (int)(sizeof(freedModules) / sizeof(freedModules[0]))) freedModules[frees] = module;
    ++frees;
    return 0;
}
static void *WKW120_STDCALL provider(const char *name)
{ return !strcmp(name, "KsGetParent") ? (void *)0xC0001780UL : NULL; }
static long WKW120_STDCALL initialize(void) { return 0; }
static void *WK_CDECL addressEntry(void) { return (void *)0xC0001120UL; }
void *(WK_CDECL *WK_CDECL WkW120PeldrGetEntryPoint(unsigned long module))(void)
{ return module == 1 && haveEntry ? addressEntry : NULL; }
void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list)
{
    (void)list;
    if (portClsTest) {
        if (module == portClsSupplement && !strcmp(name, "WkW120SetPortClsFactory"))
            return (void *)portClsSetFactory;
        if (module == portClsSupplement && !strcmp(name, "W120_PcNewInterruptSync"))
            return portClsMissingShim ? NULL : &portClsShim;
        if ((module == portClsDrivers || module == portClsSystem) && !strcmp(name, "PcNewInterruptSync"))
            return portClsMissingFactory ? NULL : &portClsFactory;
    }
    if (module == 4 && !strcmp(name, "WkW120BuildUsbRequest")) return &fallbackRoutine;
    if (usbdUndecorated && !strcmp(name, "USBD_CreateConfigurationRequestEx")) return &decoratedRoutine;
    if (usbdDecorated && !strcmp(name, "_USBD_CreateConfigurationRequestEx@8")) return &decoratedRoutine;
    if (!bridgeEnabled) return NULL;
    if (!strcmp(name, "WkW120AvsAddress")) return (void *)provider;
    if (!strcmp(name, "WkW120Initialize")) return (void *)initialize;
    return NULL;
}
long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list)
{
    if (!strcmp(module, "portcls.sys")) {
        ++portClsAdds;
        CHECK(portClsFactorySet == &portClsFactory);
        CHECK(functions == 1 && names == 1 && ordinalBase == 0x100 && !list && ordinals[0] == 0);
        CHECK(!strcmp(nameList[0], "PcNewInterruptSync") && addresses[0] == &portClsShim);
        if (portClsFailAdd) return portClsFailAdd < 0 ? -10 : 0;
        *table = 6;
        return 0;
    }
    if (!usbdTest) {
        ++adds;
        CHECK(!strcmp(module, "wkavs9x.sys"));
        CHECK(functions == 1 && names == 1 && ordinalBase == 1);
        CHECK(!strcmp(nameList[0], "WkAvs9xApi") && ordinals[0] == 0 && addresses[0]);
        if (keepTable) *table = 2;
        return addAnswer;
    }
    ++usbdAdds;
    CHECK(functions == 1 && names == 1 && ordinalBase == 1 && !list && ordinals[0] == 0);
    CHECK(!strcmp(module, "usbd.sys") && !strcmp(nameList[0], "USBD_CreateConfigurationRequestEx"));
    usbdAddress = addresses[0];
    if (usbdFailAdd) return -1;
    *table = 5;
    return 0;
}
long WK_CDECL WkW120PeldrRemoveExportTable(unsigned long table, unsigned long list) { (void)table; (void)list; return 0; }
const char *WK_CDECL WkW120ConfigDirectory(void) { return configDir; }

/* A fake registry of two values (0042, sections 4.1 and 4.5), and the log. */
static long regOpenRc, regQueryRc, regSetRc, regDeleteRc, regFlushRc, markQueryRc;
static int regOpens, regCloses, regQueries, regSets, regDeletes, regFlushes;
static int haveApproximate, haveLevels;
static unsigned long approximateType, approximateData, approximateSize;
static unsigned long levelsType, levelsData, levelsSize;
static char logBuf[2048];
void WK_CDECL WkW120Debug(const char *text) { strcat(logBuf, text); }

long WK_CDECL WkW120RegOpenKey(unsigned long key, const char *subkey, unsigned long *result)
{ (void)key; (void)subkey; ++regOpens; if (regOpenRc) return regOpenRc; *result = 1; return 0; }
long WK_CDECL WkW120RegCloseKey(unsigned long key) { (void)key; ++regCloses; return 0; }
long WK_CDECL WkW120RegQueryValueEx(unsigned long key, const char *name, unsigned long *reserved,
    unsigned long *type, void *data, unsigned long *bytes)
{
    (void)key; (void)reserved;
    ++regQueries;
    if (regQueryRc) return regQueryRc;
    /* As the VMM's service: *bytes is the buffer's size on the way in; a
     * value longer than it answers ERROR_MORE_DATA (234) with its length,
     * nothing copied. */
    if (!strcmp(name, "WdmApproximate")) {
        if (!haveApproximate) return 2;
        *type = approximateType;
        if (*bytes < approximateSize) { *bytes = approximateSize; return 234; }
        *bytes = approximateSize;
        if (data) memcpy(data, &approximateData, approximateSize < 4 ? approximateSize : 4);
        return 0;
    }
    if (!strcmp(name, "LevelsPending")) {
        if (markQueryRc) return markQueryRc;
        if (!haveLevels) return 2;
        *type = levelsType;
        if (*bytes < levelsSize) { *bytes = levelsSize; return 234; }
        *bytes = levelsSize;
        if (data) memcpy(data, &levelsData, levelsSize < 4 ? levelsSize : 4);
        return 0;
    }
    return 2;
}
long WK_CDECL WkW120RegSetValueEx(unsigned long key, const char *name, unsigned long reserved,
    unsigned long type, const void *data, unsigned long bytes)
{
    (void)key; (void)reserved;
    ++regSets;
    if (regSetRc) return regSetRc;
    if (!strcmp(name, "LevelsPending")) {
        haveLevels = 1; levelsType = type; levelsSize = bytes;
        if (data && bytes >= 4) memcpy(&levelsData, data, 4);
    }
    return 0;
}
long WK_CDECL WkW120RegDeleteValue(unsigned long key, const char *name)
{ (void)key; ++regDeletes; if (regDeleteRc) return regDeleteRc; if (!strcmp(name, "LevelsPending")) haveLevels = 0; return 0; }
long WK_CDECL WkW120RegFlushKey(unsigned long key) { (void)key; ++regFlushes; return regFlushRc; }

const WKW120_ENTRY WkW120Entries[1];
const unsigned short WkW120EntryCount = 0;

#define WkW120VxdDeviceInit WkW120VxdDeviceInitUnderTest
#include "../kernel/wkw120vxd_plat.c"

static void fresh(const char *dir)
{
    configDir = dir;
    wkFolderReady = 0; wkFolderOk = 0;
    loads = loadExs = frees = adds = 0;
    bridgeEnabled = keepTable = haveEntry = 0;
    workingDetector = NULL;
    loaded[0] = logBuf[0] = 0;
    loadAnswer = loadExAnswer = addAnswer = 0;
}

static void regReset(void)
{
    regOpenRc = regQueryRc = regSetRc = regDeleteRc = regFlushRc = markQueryRc = 0;
    regOpens = regCloses = regQueries = regSets = regDeletes = regFlushes = 0;
    haveApproximate = haveLevels = 0;
    approximateType = approximateData = approximateSize = 0;
    levelsType = levelsData = levelsSize = 0;
    logBuf[0] = 0;
    wkMarkDelete = 0;
}

/* The option is 1 when the setting is DWORD 1 with no mark, which is then
 * written and flushed; 0 when it is absent, the wrong type, the wrong size
 * or 0 (0042, sections 4.1 and 4.5). */
static void optionTests(void)
{
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 1);
    CHECK(regSets == 1 && regFlushes == 1 && haveLevels && levelsType == 4 && levelsSize == 4 && levelsData == 1);
    CHECK(wkMarkDelete == 1);

    regReset();
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* absent */

    regReset();
    haveApproximate = 1; approximateType = 3; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* wrong type */

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 8; approximateData = 1;
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* wrong size */

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 0;
    CHECK(wkReadOption(0) == 0 && regSets == 0);       /* off */
}

/* The mark found ignores the option for the start (logged) and is deleted
 * at Kernel32_Initialized, which also flushes (0042, section 4.5). */
static void markFoundTests(void)
{
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    haveLevels = 1; levelsType = 4; levelsSize = 4; levelsData = 1;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 0 && regFlushes == 0 && haveLevels);
    CHECK(wkMarkDelete == 1);
    CHECK(strstr(logBuf, "LevelsPending found") != NULL);
    WkW120VxdKernel32();
    CHECK(regDeletes == 1 && regFlushes == 1 && !haveLevels);
    CHECK(wkMarkDelete == 0);
}

/* The mark written and flushed gives 1; Kernel32_Initialized then deletes
 * it and flushes again (0042, section 4.5). */
static void markWrittenTests(void)
{
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    CHECK(wkReadOption(0) == 1);
    CHECK(regSets == 1 && regFlushes == 1 && haveLevels && wkMarkDelete == 1);
    WkW120VxdKernel32();
    CHECK(regDeletes == 1 && regFlushes == 2 && !haveLevels && wkMarkDelete == 0);
    CHECK(logBuf[0] == 0);
}

/* A write or a flush that fails ignores the option for that start (0042,
 * section 4.5); the mark written is still deleted at Kernel32_Initialized. */
static void markFailureTests(void)
{
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    regSetRc = -1;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 1 && regFlushes == 0 && wkMarkDelete == 0);

    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    regFlushRc = -1;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 1 && regFlushes == 1 && haveLevels && wkMarkDelete == 1);
    WkW120VxdKernel32();
    CHECK(regDeletes == 1 && regFlushes == 2 && !haveLevels);

    /* A mark that cannot be read (ERROR_REGISTRY_IO_FAILED) is not written
     * over: the option is off for the start, nothing to delete. */
    regReset();
    haveApproximate = 1; approximateType = 4; approximateSize = 4; approximateData = 1;
    markQueryRc = 1016;
    CHECK(wkReadOption(0) == 0);
    CHECK(regSets == 0 && regFlushes == 0 && wkMarkDelete == 0);
}

static void probeCases(void)
{
    unsigned long leases[WK_AVS_9X_LEASES] = {0};
    void *address = NULL;
    const WK_AVS_9X_API *api;

    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    wkInstallAvsProbe(); /* The bridge name already has a provider. */
    CHECK(loads == 1 && adds == 0 && frees == 2);
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    loadAnswer = -2;      /* Indeterminate detection also keeps it out. */
    wkInstallAvsProbe();
    CHECK(loads == 1 && adds == 0 && frees == 1);
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    loadAnswer = -9;
    addAnswer = -1;
    wkInstallAvsProbe();
    CHECK(loads == 1 && adds == 1 && frees == 1 && strstr(logBuf, "table of wkavs9x.sys"));
    fresh("C:\\WINDOWS");
    bridgeEnabled = 1;
    loadAnswer = WKW120_PELDR_UNDEFINEDDLL;
    keepTable = 1;
    wkInstallAvsProbe();
    CHECK(loads == 1 && adds == 1 && !frees);
    CHECK(!wkAvsApi(WK_AVS_9X_ABI + 1));
    api = wkAvsApi(WK_AVS_9X_ABI);
    CHECK(api && api->PrivateKs("KsGetParent") == (void *)0xC0001780UL);

    loadExAnswer = -9;
    CHECK(api->Resolve("ks.sys", "KsGetParent", leases, &address) == 0 && !address);
    loadExAnswer = -2;
    CHECK(api->Resolve("ks.sys", "KsGetParent", leases, &address) == -1 && !address);
    CHECK(api->Resolve("ks.sys", "KsUnknown", leases, &address) == -1 && !address);
    loadExAnswer = 0;
    CHECK(api->Resolve("ks.sys", "KsGenerateEvent", leases, &address) == -1 && !address); /* no entry */
    haveEntry = 1;
    CHECK(api->Resolve("KS.SYS", "KsGenerateEvent", leases, &address) == 1 &&
          address == (void *)0xC0001120UL);
    CHECK(loadExs == 4 && loadFlags == WKW120_PELDR_KEEP_INIT);
    api->Release(leases);
    CHECK(frees == 1);
    api->Release(leases);
    CHECK(frees == 1);
    {
        unsigned i;
        char path[280];
        for (i = 0; i < sizeof(wkAvsNames) / sizeof(wkAvsNames[0]); ++i)
            if (!strcmp(wkAvsNames[i].Name, "USBD_ParseDescriptors")) break;
        CHECK(i < sizeof(wkAvsNames) / sizeof(wkAvsNames[0]) && wkAvsNames[i].Alias);
        CHECK(wkDetectorPath(path, wkAvsNames[i].Alias));
        workingDetector = path;
        loadExAnswer = -9;
        CHECK(api->Resolve("usbd.sys", "USBD_ParseDescriptors", leases, &address) == 1);
        CHECK(address == (void *)0xC0001120UL && !strcmp(loaded, path));
        CHECK(loadExs == 6);
        api->Release(leases);
        CHECK(frees == 2);
        workingDetector = NULL;
    }
}

static void resetUsbd(void)
{
    fresh("C:\\WINDOWS");
    usbdAdds = usbdFailAdd = 0;
    usbdUndecorated = usbdDecorated = usbdFallback = 0;
    usbdResident = usbdDrivers = usbdSystem = 0;
    usbdAddress = NULL;
    wkUsbdTable = 0;
    loadAnswer = -9;
    logBuf[0] = 0;
}

static void usbdTests(void)
{
    char longDir[249];

    usbdTest = 1;
    resetUsbd();
    usbdResident = usbdUndecorated = 1;
    wkAddUsbdAlias(1);
    CHECK(loadExs == 0 && frees == 0 && usbdAdds == 0);

    resetUsbd();
    wkAddUsbdAlias(1);
    CHECK(loadExs == 2 && frees == 0 && usbdAdds == 0 && loads == 0);

    resetUsbd();
    usbdSystem = 3;
    usbdDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 2 && loads == 1 && frees == 0 && usbdAdds == 1);
    CHECK(usbdAddress == &decoratedRoutine && wkUsbdTable == 5);

    resetUsbd();
    memset(longDir, 'A', sizeof(longDir) - 1);
    longDir[sizeof(longDir) - 1] = 0;
    fresh(longDir);
    wkAddUsbdAlias(0);
    CHECK(loadExs == 0 && loads == 0 && frees == 0 && usbdAdds == 0);

    resetUsbd();
    usbdDrivers = 1;
    usbdSystem = 3;
    usbdDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 1 && frees == 0 && usbdAdds == 1 && loads == 1);
    CHECK(usbdAddress == &decoratedRoutine && wkUsbdTable == 5);
    wkAddUsbdAlias(0);
    CHECK(loadExs == 1 && usbdAdds == 1);

    resetUsbd();
    usbdDrivers = 1;
    usbdSystem = usbdResident = 3;
    usbdDecorated = 1;
    wkAddUsbdAlias(0);
    CHECK(loadExs == 2 && frees == 1 && freedModules[0] == 1 && usbdAdds == 1);
    CHECK(usbdAddress == &decoratedRoutine);

    resetUsbd();
    usbdDrivers = 1;
    usbdDecorated = 1;
    loadAnswer = 0;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 0 && frees == 2 && freedModules[0] == 2 && freedModules[1] == 1);

    resetUsbd();
    usbdDrivers = 1;
    usbdFallback = 1;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 0 && frees == 1 && loadExs == 1);

    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdFallback = 1;
    wkAddUsbdAlias(0);
    CHECK(usbdAdds == 0 && frees == 1 && loadExs == 1);
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && frees == 1 && loadExs == 3 && usbdAddress == &fallbackRoutine);

    resetUsbd();
    usbdDrivers = usbdResident = 1;
    usbdFallback = usbdFailAdd = 1;
    wkAddUsbdAlias(1);
    CHECK(usbdAdds == 1 && wkUsbdTable == 0 && frees == 2);
    CHECK(freedModules[0] == 4 && freedModules[1] == 1);

    usbdTest = 0;
}

static void resetPortCls(void)
{
    fresh("C:\\WINDOWS");
    wkPortClsTable = 0;
    logBuf[0] = 0;
    portClsAdds = portClsLookups = portClsSets = 0;
    portClsFailAdd = portClsMissingFactory = portClsFailSetter = portClsMissingShim = 0;
    portClsFactorySet = NULL;
    portClsResident = portClsDrivers = 2;
    portClsSystem = 3;
    portClsSupplement = 4;
    ksModule = ksResident = 7;
    drmModule = drmResident = 8;
    drmLoadFailure = -3;
    memset(portClsPaths, 0, sizeof(portClsPaths));
}

static void portClsTests(void)
{
    portClsTest = 1;
    resetPortCls();
    wkAddPortClsAlias(0);
    CHECK(portClsLookups == 0 && loadExs == 0 && portClsAdds == 0 && !logBuf[0]);

    portClsResident = 3;
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 3 && loadExs == 5 && frees == 1 && freedModules[0] == 2);
    CHECK(!strcmp(portClsPaths[0], "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\KS.SYS"));
    CHECK(!strcmp(portClsPaths[1], "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\DRMK.SYS"));
    CHECK(!strcmp(portClsPaths[2], "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\PORTCLS.SYS"));
    CHECK(!strcmp(portClsPaths[3], "C:\\WINDOWS\\SYSTEM\\PORTCLS.SYS"));
    CHECK(!strcmp(portClsPaths[4], "C:\\WINDOWS\\SYSTEM\\WKW120\\WKW120.SYS"));
    CHECK(portClsAdds == 1 && portClsSets == 1 && wkPortClsTable == 6);
    CHECK(strstr(logBuf, "alias registered, native=0x") && strstr(logBuf, " registered=0x"));
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 3 && loadExs == 5 && portClsAdds == 1);

    resetPortCls();
    drmModule = drmResident = 0;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 5 && !frees && wkPortClsTable == 6);
    CHECK(strstr(logBuf, "DRMK.SYS failed, rc=0xFFFFFFFD") != NULL);

    resetPortCls();
    ksModule = 0;
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 1 && loadExs == 2 && !frees && !portClsAdds);
    CHECK(strstr(logBuf, "KS.SYS failed, rc=0xFFFFFFF4") != NULL);

    resetPortCls();
    drmModule = drmResident = 0;
    drmLoadFailure = -12;
    wkAddPortClsAlias(1);
    CHECK(portClsLookups == 2 && loadExs == 3 && frees == 1 && freedModules[0] == 7);
    CHECK(!portClsAdds && strstr(logBuf, "DRMK.SYS failed, rc=0xFFFFFFF4"));

    resetPortCls();
    portClsResident = portClsDrivers = portClsSystem = 0;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 4 && frees == 2 && freedModules[0] == 8 && freedModules[1] == 7);
    CHECK(!portClsAdds && !portClsSets && !wkPortClsTable);
    CHECK(strstr(logBuf, "PORTCLS.SYS failed, rc=0xFFFFFFF4") != NULL);

    resetPortCls();
    portClsMissingFactory = 1;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 3 && frees == 3 && freedModules[0] == 2 && !portClsAdds && !portClsSets);
    CHECK(strstr(logBuf, "_PELDR_GetProcAddress PORTCLS.SYS!PcNewInterruptSync") != NULL);

    resetPortCls();
    portClsSupplement = 0;
    wkAddPortClsAlias(1);
    CHECK(loadExs == 4 && frees == 3 && freedModules[0] == 2 && !portClsAdds && !portClsSets);
    CHECK(strstr(logBuf, "WKW120.SYS failed, rc=0xFFFFFFF4") != NULL);

    resetPortCls();
    portClsMissingShim = 1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && freedModules[0] == 4 && freedModules[1] == 2 && !portClsAdds && !portClsSets);

    resetPortCls();
    portClsFailSetter = 1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && !portClsAdds && portClsSets == 1 && !wkPortClsTable);
    CHECK(strstr(logBuf, "WkW120SetPortClsFactory WKW120.SYS failed, rc=0xFFFFFFFF") != NULL);

    resetPortCls();
    portClsFailAdd = -1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && freedModules[0] == 4 && freedModules[1] == 2 &&
        freedModules[2] == 8 && freedModules[3] == 7);
    CHECK(portClsSets == 2 && portClsAdds == 1 && !portClsFactorySet && !wkPortClsTable);
    CHECK(strstr(logBuf, "_PELDR_AddExportTable PORTCLS.SYS failed, rc=0xFFFFFFF6") != NULL);
    CHECK(strstr(logBuf, "alias registration failed") != NULL);

    resetPortCls();
    portClsFailAdd = 1;
    wkAddPortClsAlias(1);
    CHECK(frees == 4 && portClsSets == 2 && !portClsFactorySet && !wkPortClsTable);
    CHECK(strstr(logBuf, "_PELDR_AddExportTable PORTCLS.SYS failed, rc=0x00000000") != NULL);
    portClsTest = 0;
}

int main(void)
{
    unsigned long module = 0;
    void *p;
    static char longDir[300];

    p = wkAllocate(0, 16);
    CHECK(p && heapFlags == 1);
    wkFree(0, p);

    fresh("C:\\WINDOWS");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0 && module == 1);
    CHECK(!strcmp(loaded, "C:\\WINDOWS\\SYSTEM\\WKW120\\WKW120.SYS"));
    CHECK(loadFlags == 4 && loadList == 0);
    fresh("C:\\WIN98\\");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == 0);
    CHECK(!strcmp(loaded, "C:\\WIN98\\SYSTEM\\WKW120\\WKW120.SYS"));
    loadAnswer = -9;
    CHECK(wkDetect(0, 42) == 0 && !strcmp(loaded, "C:\\WIN98\\SYSTEM\\WKW120\\WKD00042.SYS") && frees == 0);
    loadAnswer = 0;
    CHECK(wkDetect(0, 7) == 1 && frees == 1);
    loadAnswer = -2;
    CHECK(wkDetect(0, 7) == -1 && frees == 1);
    loadAnswer = WKW120_PELDR_UNDEFINEDDLL;
    CHECK(wkDetect(0, 7) == -1 && frees == 1);

    fresh(NULL);
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    CHECK(wkDetect(0, 1) == -1 && loads == 0);
    fresh("");
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    memset(longDir, 'A', 250); longDir[250] = 0;
    fresh(longDir);
    CHECK(wkLoad(0, "WKW120.SYS", &module) == -1 && loadExs == 0);
    CHECK(wkDetect(0, 1) == -1 && loads == 0);

    optionTests();
    markFoundTests();
    markWrittenTests();
    markFailureTests();
    probeCases();
    usbdTests();
    portClsTests();

    if (failures) { printf("FAIL: %d of %d WKW120.VXD adapter checks\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.VXD adapter checks: zeroed heap, the paths under SYSTEM\\WKW120 with and without\n"
        "the directory's backslash, KEEP_INIT as the last argument, a detector refused as absent, nothing\n"
        "loaded when the Windows directory is unknown, empty or too long, the option read (1 on, absent,\n"
        "wrong type, wrong size and off), the mark found giving 0 and deleted at Kernel32_Initialized, the mark\n"
        "written and flushed giving 1, a write or flush failing giving 0, the deletion and its flush,\n"
        "the AVStream probe, the USBD alias and fallback paths, and the PortCls alias paths.\n", checks);
    return 0;
}
