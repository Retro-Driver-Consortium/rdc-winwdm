/* Native NDIS table startup over a fake VMM and PE loader (record 0044).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wkw120vxd.h"
#include "wkn51detect.h"

static unsigned checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static long detectors[WKN51_DETECTOR_COUNT + 1];
static unsigned loads, libraries, released, initialized, added, published;
static unsigned publishedCount;
static unsigned skipIndex;
static const WKW120_ENTRY *expected;
static int missingExport, missingPublish, failFree, failLibraryFree, failLoad, failAdd, skipSecond;
static char library[260];
static char logText[2048];
static int address;

static unsigned probeClosed, acLine, powerEvents, lastAc;
static int initDirectoryAvailable;
static char initDirectory[32];
static void *(WK_CDECL *nativeLookup)(unsigned, void *, const char *);
static long longOpenStatus;
static unsigned aliasReads, aliasOpens;
static const char *shortName;
static long (WK_CDECL *powerHandler)(unsigned long, unsigned long);
int WK_CDECL WkN51GetPowerStatus(void *buffer)
{
    *(unsigned char *)buffer = (unsigned char)acLine;
    return 1;
}
long WK_CDECL WkN51RegisterPower(long (WK_CDECL *handler)(unsigned long, unsigned long),
    unsigned long priority)
{
    CHECK(priority == 0x80000000UL);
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

static void probeAfterInit(void)
{
    const char *directory;
    void *lease;
    CHECK(nativeLookup);
    if (!nativeLookup) return;
    initDirectoryAvailable = 0;
    memset(initDirectory, 0, sizeof(initDirectory));
    directory = nativeLookup(WK51_NATIVE_DIRECTORY, NULL, NULL);
    CHECK(directory && !strcmp(directory, "C:\\WINDOWS"));
    lease = nativeLookup(WK51_NATIVE_OPEN, NULL, "DRIVER.SYS.W51.SYS");
    CHECK(lease != NULL);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "ndis.sys!NativeOnly") == &address);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "usbd.sys!#22") == &address);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "unknown.sys!NativeOnly") == NULL);
    CHECK(!nativeLookup(WK51_NATIVE_FIND, NULL, "usbd.sys!#22"));
    nativeLookup(WK51_NATIVE_CLOSE, lease, NULL);
    CHECK(probeClosed == 1);
    CHECK(!nativeLookup(WK51_NATIVE_OPEN, NULL, "ABSENT.SYS.W51.SYS"));
    CHECK(aliasReads == 0 && aliasOpens == 0);

    longOpenStatus = -3;
    lease = nativeLookup(WK51_NATIVE_OPEN, NULL, "DRIVER.SYS.W51.SYS");
    CHECK(lease && aliasReads == 1 && aliasOpens == 1);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "ndis.sys!NativeOnly") == &address);
    nativeLookup(WK51_NATIVE_CLOSE, lease, NULL);
    CHECK(probeClosed == 2);

    shortName = "";
    CHECK(!nativeLookup(WK51_NATIVE_OPEN, NULL, "DRIVER.SYS.W51.SYS"));
    CHECK(aliasReads == 2 && aliasOpens == 1);
    shortName = "X\\OTHER.SYS";
    CHECK(!nativeLookup(WK51_NATIVE_OPEN, NULL, "DRIVER.SYS.W51.SYS"));
    CHECK(aliasReads == 3 && aliasOpens == 1);
    CHECK(!nativeLookup(WK51_NATIVE_OPEN, NULL, "*.SYS.W51.SYS"));
    CHECK(aliasReads == 3 && aliasOpens == 1);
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
        CHECK(!strcmp(names[i].Module, "ndis.sys"));
        CHECK(names[i].Address == &address);
    }
}

void *WK_CDECL WkW120HeapAllocate(unsigned long bytes, unsigned long flags)
{
    CHECK(flags == 1);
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
    if (!strcmp(file, "C:\\WINDOWS\\SYSTEM\\DRIVER.SYS.W51.SYS")) {
        if (longOpenStatus) return longOpenStatus;
        *module = 21;
        return 0;
    }
    if (!strcmp(file, "C:\\WINDOWS\\SYSTEM\\DRIVER~1.SYS")) {
        ++aliasOpens;
        *module = 21;
        return 0;
    }
    if (strstr(file, "ABSENT.SYS.W51.SYS")) return -9;
    ++libraries;
    strcpy(library, file);
    if (failLoad) return -12;
    *module = 20;
    return 0;
}

int WK_CDECL WkN51FindFile(const char *path, WK51_FIND_DATA *found)
{
    unsigned i;
    ++aliasReads;
    CHECK(!strcmp(path, "C:\\WINDOWS\\SYSTEM\\DRIVER.SYS.W51.SYS"));
    memset(found, 0, sizeof(*found));
    for (i = 0; shortName[i]; ++i) found->Alternate[i] = (unsigned char)shortName[i];
    return 1;
}

long WK_CDECL WkW120PeldrLoadModule(unsigned long *module, const char *file, unsigned long list)
{
    unsigned n = 0;
    const char prefix[] = "C:\\WINDOWS\\SYSTEM\\WKN51\\WKD";
    ++loads;
    CHECK(!list && !strncmp(file, prefix, sizeof(prefix) - 1));
    if (sscanf(file + sizeof(prefix) - 1, "%u", &n) != 1 || !n || n > WKN51_DETECTOR_COUNT) return -1;
    if (!detectors[n]) *module = 10;
    return detectors[n];
}

long WK_CDECL WkW120PeldrFreeModule(unsigned long module, unsigned long list)
{
    CHECK(!list && (module == 10 || module == 20 || module == 21));
    if (module == 21) { ++probeClosed; return 0; }
    if (module == 20) ++released;
    return (module == 20 ? failLibraryFree : failFree) ? -1 : 0;
}

void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list)
{
    if (module == 21) {
        static void *iat = &address;
        CHECK(!list);
        return !strcmp(name, "ndis.sys!NativeOnly") || !strcmp(name, "usbd.sys!#22") ? &iat : NULL;
    }
    CHECK(module == 20 && !list);
    if (strstr(library, "WKN50F.SYS")) {
        if (!strcmp(name, "WkN50Initialize")) return (void *)initialize;
        if (!strncmp(name, "Wk", 2)) return NULL;
    }
    if (!strcmp(name, "WkN51PowerSource")) return (void *)powerSource;
    if (!strcmp(name, "WkN51Initialize")) return (void *)initialize;
    if (!strcmp(name, "WkN51SetNativeLookup")) return (void *)setLookup;
    if (!strcmp(name, WKW120_SET_REGISTERED)) return missingPublish ? NULL : (void *)publish;
    if (!strcmp(name, WKW120_SET_OPTIONS)) return NULL;
    if (missingExport && !strcmp(name, WkW120Entries[0].Names[0].Name)) return NULL;
    return &address;
}

long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long base,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list)
{
    unsigned i;
    ++added;
    CHECK(!strcmp(module, "ndis.sys"));
    CHECK(functions == names && names == expected->Count - (unsigned)skipSecond);
    CHECK(base == (expected == &WkN50Entry ? 0x1000UL : 1UL) && !list);
    for (i = 0; i < names; ++i) {
        unsigned expect = i + (skipSecond && i >= skipIndex);
        CHECK(expect < expected->Count && !strcmp(nameList[i], expected->Names[expect].Name));
        CHECK(!i || strcmp(nameList[i - 1], nameList[i]) < 0);
        CHECK(ordinals[i] == i && addresses[i] == &address);
    }
    if (failAdd) return -1;
    *table = 30;
    return 0;
}

long WK_CDECL WkW120PeldrRemoveExportTable(unsigned long table, unsigned long list)
{
    (void)table;
    (void)list;
    CHECK(0); /* a one-table layer has no earlier table to remove */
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
    snprintf(logText + used, sizeof(logText) - used, "%s", message);
}
void WK_CDECL WkW120VxdDeviceInit(void);

static void reset(void)
{
    unsigned i;
    for (i = 1; i <= WKN51_DETECTOR_COUNT; ++i) detectors[i] = -9;
    detectors[WKN51_NATIVE_NDIS] = 0;
    loads = libraries = released = initialized = added = published = publishedCount = 0;
    skipSecond = missingExport = missingPublish = failFree = failLibraryFree = failLoad = failAdd = 0;
    probeClosed = powerEvents = 0;
    initDirectoryAvailable = 1;
    strcpy(initDirectory, "C:\\WINDOWS");
    nativeLookup = NULL;
    longOpenStatus = 0;
    aliasReads = aliasOpens = 0;
    shortName = "DRIVER~1.SYS";
    acLine = 1;
    powerHandler = NULL;
    skipIndex = 1;
    expected = &WkW120Entries[0];
    library[0] = logText[0] = 0;
}

int main(void)
{
    reset();
    WkW120VxdDeviceInit();
    probeAfterInit();
    CHECK(!strcmp(library, "C:\\WINDOWS\\SYSTEM\\WKN51\\WKN51L.SYS"));
    CHECK(strstr(logText, "WKN51: selected library: WKN51L.SYS"));
    CHECK(loads == WKN51_EXPORT_COUNT + 2 && libraries == 1 && initialized == 1);
    CHECK(added == 1 && published == 1 && publishedCount == WKN51_EXPORT_COUNT && !released);
    CHECK(powerHandler && powerEvents == 1 && lastAc == 1);
    acLine = 0;
    CHECK(!powerHandler(8, 0) && powerEvents == 1);
    CHECK(!powerHandler(7, 0) && powerEvents == 2 && lastAc == 0);
    acLine = 255;
    CHECK(!powerHandler(7, 0) && powerEvents == 2);

    reset();
    detectors[WKN51_SAFE_QUERY] = 0;
    detectors[2] = 0;
    skipSecond = 1;
    WkW120VxdDeviceInit();
    CHECK(!strcmp(library, "C:\\WINDOWS\\SYSTEM\\WKN51\\WKN51M.SYS"));
    CHECK(strstr(logText, "WKN51: selected library: WKN51M.SYS"));
    CHECK(added == 1 && published == 1 && publishedCount == WKN51_EXPORT_COUNT - 1);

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
    CHECK(!published && !powerHandler && !probeClosed);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WKN50_DEREGISTER] = 0;
    WkW120VxdDeviceInit();
    CHECK(!libraries && !added);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WkN50Entry.Names[0].Detect] = 0;
    expected = &WkN50Entry;
    skipSecond = 1;
    skipIndex = 0;
    WkW120VxdDeviceInit();
    CHECK(libraries == 1 && initialized == 1 && added == 1);

    reset();
    detectors[WKN51_NATIVE_NDIS] = -9;
    detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
    detectors[WkN50Entry.Names[0].Detect] = -12;
    WkW120VxdDeviceInit();
    CHECK(!libraries && !added);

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
    CHECK(loads == 4 && !libraries && !added);
    CHECK(strstr(logText, "WKN51: detector failed: NdisCancelSendPackets"));

    reset();
    failFree = 1;
    WkW120VxdDeviceInit();
    CHECK(strstr(logText, "WKN51: could not release detector: ") && strstr(logText, "WKD00018.SYS"));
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

    printf("wkn51vxd: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
