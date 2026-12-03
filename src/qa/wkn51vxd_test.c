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
#include "../ndis/ndisexp.h"

static unsigned checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static long detectors[WKN51_DETECTOR_COUNT + 1];
static unsigned loads, libraries, released, initialized, added, published;
static unsigned publishedCount;
static unsigned skipIndex;
static const WKW120_ENTRY *expected;
static int missingExport, missingPublish, failFree, failLibraryFree, failLoad, failAdd, skipSecond;
static char library[260], companionPath[300];
static char logText[32768];
static int address;

enum { PROBE_PAGE = 4096, PROBE_PAGES = 9 };
#define PROBE_BASE 0xc1000000u
static unsigned char probeImage[PROBE_PAGE * PROBE_PAGES];
static unsigned char probePresent[PROBE_PAGES], probeChecked[PROBE_PAGES];
static const unsigned char callSignature[] = { 0xcd, 0x20, 0x0c, 0, 0x27, 0 };
static unsigned probeArgs[WKN_EXP_ARGUMENTS];
static unsigned probeValue, probeType, probeSize, probeDdb;
static unsigned probeHooks, probeUnhooks, probeReads, probeLookups, probeState;
static unsigned probeRegOpens, probeRegReads, probeRegCloses, probeCalls, probeAllocations;
static long probeOpenStatus, probeQueryStatus, probeCloseStatus;
static unsigned probeFrame;
static int probeMasked, probeInstalled, probeFailHook, probeFailUnhook;
static int probeHugeRun, probeFailAllocation, probeDropPage;

long WK_CDECL WkW120RegOpenKey(unsigned long key, const char *name, unsigned long *result)
{
    CHECK(key == 0x80000002UL);
    CHECK(!strcmp(name, "System\\CurrentControlSet\\Services\\VxD\\WKN51"));
    ++probeRegOpens;
    if (probeOpenStatus) return probeOpenStatus;
    *result = 1;
    return 0;
}

long WK_CDECL WkW120RegQueryValueEx(unsigned long key, const char *name, unsigned long *reserved,
    unsigned long *type, void *value, unsigned long *size)
{
    CHECK(key == 1 && !strcmp(name, "FullLookupProbe") && !reserved && *size == 4);
    ++probeRegReads;
    if (probeQueryStatus) return probeQueryStatus;
    *type = probeType;
    *size = probeSize;
    *(unsigned *)value = probeValue;
    return 0;
}

long WK_CDECL WkW120RegCloseKey(unsigned long key)
{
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
    if (probeInstalled) {
        putDword(probeFrame, caller);
        for (i = 0; i < WKN_EXP_ARGUMENTS; ++i) putDword(probeFrame + 4 + 4 * i, args[i]);
        WkN51ProbeObserve(PROBE_BASE + probeFrame);
    }
    ++probeCalls;
    return args[WKN_EXP_BASE];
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

static void probeAfterInit(const char *expectedDirectory)
{
    const char *directory;
    void *lease;
    CHECK(nativeLookup);
    if (!nativeLookup) return;
    initDirectoryAvailable = 0;
    memset(initDirectory, 0, sizeof(initDirectory));
    directory = nativeLookup(WK51_NATIVE_DIRECTORY, NULL, NULL);
    CHECK(directory && !strcmp(directory, expectedDirectory));
    lease = nativeLookup(WK51_NATIVE_OPEN, NULL, "DRIVER.SYS.W51.SYS");
    CHECK(lease != NULL);
    CHECK(!strcmp(companionPath, "C:\\WINDOWS\\SYSTEM\\DRIVER.SYS.W51.SYS"));
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "ndis.sys!NativeOnly") == &address);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "usbd.sys!#22") == &address);
    CHECK(nativeLookup(WK51_NATIVE_FIND, lease, "unknown.sys!NativeOnly") == NULL);
    CHECK(!nativeLookup(WK51_NATIVE_FIND, NULL, "usbd.sys!#22"));
    nativeLookup(WK51_NATIVE_CLOSE, lease, NULL);
    CHECK(probeClosed == 1);
    CHECK(!nativeLookup(WK51_NATIVE_OPEN, NULL, "ABSENT.SYS.W51.SYS"));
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
    if (failAdd) return failAdd == 1 ? -1 : 0;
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
    if (used < sizeof(logText) - 1)
        snprintf(logText + used, sizeof(logText) - used, "%s", message);
}
void WK_CDECL WkW120VxdDeviceInit(void);
void WK_CDECL WkN51InitComplete(void);

static const struct {
    unsigned long parent, child, sibling, status, problem;
    const char *className, *driver;
} devNodes[] = {
    { 0, 0, 0, 0, 0, NULL, NULL },
    { 0, 2, 0, 0, 0, NULL, NULL },
    { 1, 3, 6, 0x400, 2, "USB", "USB.SYS" },
    { 2, 0, 4, 0x400, 2, "Net", "NET1.SYS" },
    { 2, 0, 5, 0, 2, "Net", "NET2.SYS" },
    { 2, 0, 0, 0x400, 10, "Net", "NET3.SYS" },
    { 1, 0, 7, 0x400, 2, "nET", "NET4.SYS" },
    { 1, 0, 8, 0x400, 2, "NetService", "NET5.SYS" },
    { 1, 0, 9, 0x400, 2, NULL, "NET6.SYS" },
    { 1, 0, 10, 0x400, 2, "Net", NULL },
    { 1, 0, 11, 0x400, 2, "Net", "" },
    { 1, 0, 12, 0x400, 2, "Net", "UNTERMINATED.SYS" },
    { 1, 0, 13, 0x400, 2, "Net", "NOKEY.SYS" },
    { 1, 0, 0, 0x400, 2, "Net", "NET7.SYS" }
};
static void (WK_CDECL *retryCallback)(unsigned long);
static const unsigned long retryNodes[] = { 3, 6, 13 };
static unsigned retrySubmissions, retryWalks, retryRequests, retryStatusReads;
static unsigned reenumerateRequests, reenumerateStatusReads;
static int noFailedNetNodes, cmUnavailable;

unsigned long WK_CDECL WkN51CallAtAppyTime(void (WK_CDECL *handler)(unsigned long),
    unsigned long refData, unsigned long flags)
{
    CHECK(!refData && !flags && handler);
    ++retrySubmissions;
    retryCallback = handler;
    return 0;
}

unsigned long WK_CDECL WkN51LocateDevNode(unsigned long *node, const char *id, unsigned long flags)
{
    CHECK(!id && !flags);
    ++retryWalks;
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
    if (node == 3 && reenumerateRequests) {
        ++reenumerateStatusReads;
        *status = 0;
        *problem = 0;
    }
    if (retryStatusReads < sizeof(retryNodes) / sizeof(retryNodes[0]) &&
        retryRequests > retryStatusReads && node == retryNodes[retryStatusReads]) {
        ++retryStatusReads;
        if (node == 13) return 0xd;
        if (node == 6) *status = 0;
    }
    return 0;
}

unsigned long WK_CDECL WkN51ReadRegistryValue(unsigned long node, const char *subkey, const char *name,
    unsigned long type, void *data, unsigned long *bytes, unsigned long flags)
{
    const char *value;
    size_t length;
    CHECK(node > 1 && node < sizeof(devNodes) / sizeof(devNodes[0]) && !subkey && type == 1);
    if (!strcmp(name, "Class")) {
        CHECK(flags == 0);
        value = devNodes[node].className;
    } else {
        CHECK(!strcmp(name, "NTMPDriver") && flags == 1);
        value = devNodes[node].driver;
    }
    if (!value) return 0x1e;
    length = strlen(value) + 1;
    if (node == 11 && flags == 1) --length;
    if (*bytes < length) return 0x1a;
    memcpy(data, value, length);
    *bytes = (unsigned long)length;
    return 0;
}

unsigned long WK_CDECL WkN51GetDevNodeKey(unsigned long node, const char *subkey, char *key,
    unsigned long bytes, unsigned long flags)
{
    CHECK(!subkey && !flags && bytes >= 24);
    if (node == 12) return 0x13;
    snprintf(key, bytes, "Enum\\USB\\TEST\\%lu", node);
    return 0;
}

unsigned long WK_CDECL WkN51SetupDevNode(unsigned long node, unsigned long flags)
{
    CHECK(!noFailedNetNodes && flags == 0);
    CHECK(retryRequests < sizeof(retryNodes) / sizeof(retryNodes[0]) &&
        node == retryNodes[retryRequests] && retryStatusReads == retryRequests);
    ++retryRequests;
    return node == 13 ? 0x13 : 0;
}

unsigned long WK_CDECL WkN51ReenumerateDevNode(unsigned long node, unsigned long flags)
{
    CHECK(node == devNodes[3].parent && flags == 0);
    CHECK(retryRequests == 1 && retryStatusReads == 1 && reenumerateRequests == 0);
    ++reenumerateRequests;
    return 0;
}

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
    acLine = 1;
    powerHandler = NULL;
    skipIndex = 1;
    expected = &WkW120Entries[0];
    library[0] = companionPath[0] = logText[0] = 0;
}

static void retryTest(int empty)
{
    const char *begin, *snapshot, *before, *after, *retryReport, *request, *statusReport;
    const char *parentReport, *reenumerateReport, *finalReport;

    reset();
    retryWalks = 0;
    cmUnavailable = 1;
    failAdd = 1;
    WkW120VxdDeviceInit();
    WkN51InitComplete();
    CHECK(added == 1 && !retrySubmissions && retryWalks == 1);
    CHECK(strstr(logText, "Device_Init before ndis.sys publication: "
        "CONFIGMG root unavailable, result 0x0000000D"));
    CHECK(strstr(logText, "Device_Init did not publish ndis.sys"));

    reset();
    cmUnavailable = 0;
    failAdd = 2;
    WkW120VxdDeviceInit();
    WkN51InitComplete();
    CHECK(added == 1 && !retrySubmissions && retryWalks == 2);

    reset();
    noFailedNetNodes = empty;
    WkW120VxdDeviceInit();
    begin = strstr(logText, "WKN51: Device_Init\r\n");
    snapshot = strstr(logText, empty ?
        "Device_Init before ndis.sys publication: Problem-02 devnodes 0x00000000, Net 0x00000000" :
        "Device_Init before ndis.sys publication: Problem-02 devnodes 0x0000000A, Net 0x00000007");
    before = strstr(logText, "Device_Init publishing ndis.sys");
    after = strstr(logText, "registered ndis.sys");
    CHECK(begin && snapshot && before && after && begin < snapshot && snapshot < before && before < after);
    CHECK(!retrySubmissions && retryWalks == 3 && !retryRequests);
    WkN51InitComplete();
    WkN51InitComplete();
    CHECK(retrySubmissions == 1 && retryCallback && retryWalks == 3 && !retryRequests);
    if (retryCallback) retryCallback(0);
    CHECK(retryWalks == 4 && retryRequests == (empty ? 0 : 3));
    CHECK(retryStatusReads == retryRequests);
    CHECK(reenumerateRequests == (empty ? 0 : 1));
    CHECK(reenumerateStatusReads == reenumerateRequests);
    CHECK(strstr(logText, "CONFIGMG appy-time queue result 0x00000000"));
    retryReport = strstr(logText, empty ?
        "appy time before retry: Problem-02 devnodes 0x00000000, Net 0x00000000" :
        "appy time before retry: Problem-02 devnodes 0x0000000A, Net 0x00000007");
    CHECK(after && retryReport && after < retryReport);
    if (!empty) {
        request = strstr(logText, "stage 1 READY for Enum\\USB\\TEST\\3, CONFIGRET 0x00000000");
        statusReport = strstr(logText, "stage 1 status for Enum\\USB\\TEST\\3, "
            "CONFIGRET 0x00000000, Problem 02 still present: yes");
        parentReport = strstr(logText, "stage 2 Get_Parent for Enum\\USB\\TEST\\3, CONFIGRET 0x00000000");
        reenumerateReport = strstr(logText, "stage 2 Reenumerate_DevNode for Enum\\USB\\TEST\\3, CONFIGRET 0x00000000");
        finalReport = strstr(logText, "stage 2 status for Enum\\USB\\TEST\\3, "
            "CONFIGRET 0x00000000, Problem 02 still present: no");
        CHECK(retryReport && request && statusReport && retryReport < request && request < statusReport);
        CHECK(statusReport && parentReport && reenumerateReport && finalReport &&
            statusReport < parentReport && parentReport < reenumerateReport && reenumerateReport < finalReport);
        CHECK(strstr(logText, "stage 1 READY for Enum\\USB\\TEST\\6, CONFIGRET 0x00000000"));
        CHECK(strstr(logText, "stage 1 status for Enum\\USB\\TEST\\6, "
            "CONFIGRET 0x00000000, Problem 02 still present: no"));
        CHECK(strstr(logText, "stage 1 READY for Enum\\USB\\TEST\\13, CONFIGRET 0x00000013"));
        CHECK(strstr(logText, "stage 1 status for Enum\\USB\\TEST\\13, "
            "CONFIGRET 0x0000000D, Problem 02 still present: unknown"));
        CHECK(strstr(logText, "could not get registry key for Net devnode 0x0000000C, result 0x00000013"));
    }
    WkN51InitComplete();
    CHECK(retrySubmissions == 1 && retryWalks == 4);
}

static void probeSetup(void)
{
    reset();
    makeProbeImage();
    probeValue = 1;
    probeType = probeSize = 4;
    probeFailHook = probeFailUnhook = probeInstalled = probeMasked = 0;
    probeHugeRun = probeFailAllocation = probeDropPage = 0;
    probeHooks = probeUnhooks = probeReads = probeLookups = probeCalls = 0;
    probeRegOpens = probeRegReads = probeRegCloses = probeAllocations = 0;
    probeOpenStatus = probeQueryStatus = probeCloseStatus = 0;
    probeState = 0x10000000;
    probeFrame = 0x7100;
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
        GATE0 "00000005/skip/skip value=none\r\n",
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
        CHECK(!strcmp(logText, earlyLines[i]) && !probeHooks && !probeInstalled);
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

int main(int argc, char **argv)
{
    const char *directory = argc >= 2 ? argv[1] : "C:\\WINDOWS";
    reset();
    CHECK(strlen(directory) < sizeof(initDirectory));
    if (strlen(directory) >= sizeof(initDirectory)) return 1;
    strcpy(initDirectory, directory);
    WkW120VxdDeviceInit();
    probeAfterInit(directory);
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

    probeTest();
    probeTraceTest();
    retryTest(argc == 3);
    printf("wkn51vxd: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
