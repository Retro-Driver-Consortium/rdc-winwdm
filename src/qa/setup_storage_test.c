/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "../include/wkvercap.h"
/* The routines of hostctl_lib.h that setLevel and applySetupLevels (extracted from hostctl.c) call;
 * the header itself defines other things this test defines. Same forms as the header's. */
static int HcParseWdmLevel(const char *text, unsigned long *level)
{
    if (!strcmp(text, "6.00")) { *level = 0x600u; return 1; }
    return WkVerCapParseText(WKVC_WDM, text, level);
}

static int HcHostCapLevel(unsigned kind, unsigned long level)
{
    return WkVerCapIsLevel(kind, level) && !(kind == WKVC_WDM && level == 0x600UL);
}

typedef int BOOL;
typedef long LONG;
typedef uint32_t DWORD;
typedef unsigned char BYTE;
typedef unsigned UINT;
enum { FALSE, TRUE };
enum { ERROR_SUCCESS = 0, ERROR_FILE_NOT_FOUND = 2, ERROR_ACCESS_DENIED = 5, ERROR_INVALID_DATA = 13,
       ERROR_ALREADY_EXISTS = 183, ERROR_MORE_DATA = 234, REG_SZ = 1, REG_DWORD = 4 };

typedef struct {
    DWORD type, bytes, data;
} Value;

typedef struct {
    const char *path;
    int exists, handles;
    Value values[5];
} Key;

typedef Key *HKEY;
typedef void *HANDLE;
#define PATH_CAP 260
#define HKEY_LOCAL_MACHINE ((HKEY)0)
static Key pending = { "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", 0, 0, {{0}} };
static Key host = { "System\\CurrentControlSet\\Services\\WDMHOST", 0, 0, {{0}} };
enum { APPROXIMATE, WDM, NDIS, SETUP_APPROXIMATE, SETUP_NDIS };
static Key driver = { "System\\CurrentControlSet\\Services\\WDMHOST\\Drivers\\TEST", 1, 0, {{0}} };
static HKEY deniedKey;
static unsigned deniedIndex;
static int removals, hostOps, arpValuesRemoved, microsoftKmdf;
static const char *const arpNames[]={"DisplayName","Publisher","UninstallString"};
static char arpValues[3][16];
static int deniedArp=-1;

static int arpIndex(const char *name)
{
    int i;
    for (i=0;i<3;++i)
        if (!strcmp(name,arpNames[i])) return i;
    return -1;
}

static unsigned valueIndex(const char *name)
{
    static const char *const names[] = {"WdmApproximate", "WdmMaxLevel", "NdisMaxLevel", "SetupWdmApproximate", "SetupNdisMaxLevel"};
    unsigned i;
    for (i = 0; i < sizeof(names)/sizeof(names[0]); ++i)
        if (!strcmp(name, names[i])) return i;
    if (!strcmp(name, "WdmLevel")) return WDM;
    assert(!"Unexpected registry value");
    return 0;
}

static LONG RegOpenKeyA(HKEY root, const char *path, HKEY *key)
{
    HKEY target;
    assert(root == HKEY_LOCAL_MACHINE);
    assert(!strcmp(path, pending.path) || !strcmp(path, host.path) || !strcmp(path, driver.path));
    target = !strcmp(path, pending.path) ? &pending : !strcmp(path, host.path) ? &host : &driver;
    if (!target->exists) return ERROR_FILE_NOT_FOUND;
    ++target->handles;
    *key = target;
    return ERROR_SUCCESS;
}

static LONG RegCreateKeyA(HKEY root, const char *path, HKEY *key)
{
    assert(!strcmp(path, pending.path));
    pending.exists = 1;
    return RegOpenKeyA(root, path, key);
}

static LONG RegQueryValueExA(HKEY key, const char *name, void *reserved,
                            DWORD *type, BYTE *data, DWORD *bytes)
{
    int arp = arpIndex(name);
    const Value *value;
    assert(key->handles && !reserved);
    if (arp>=0) {
        DWORD length=strlen(arpValues[arp])+1;
        assert(key==&pending);
        if (length==1) return ERROR_FILE_NOT_FOUND;
        if (*bytes<length) return ERROR_MORE_DATA;
        memcpy(data,arpValues[arp],length);
        *bytes=length;
        if (type) *type=REG_SZ;
        return ERROR_SUCCESS;
    }
    value=&key->values[valueIndex(name)];
    if (!value->type) return ERROR_FILE_NOT_FOUND;
    if (type) *type = value->type;
    if (*bytes < value->bytes) return ERROR_MORE_DATA;
    memcpy(data, &value->data, value->bytes);
    *bytes = value->bytes;
    return ERROR_SUCCESS;
}

static LONG RegSetValueExA(HKEY key, const char *name, DWORD reserved,
                          DWORD type, const BYTE *data, DWORD bytes)
{
    int arp=arpIndex(name);
    unsigned i;
    Value *value;
    if (arp>=0) {
        assert(key==&pending && type==REG_SZ && bytes<=sizeof(arpValues[arp]));
        memcpy(arpValues[arp],data,bytes);
        return ERROR_SUCCESS;
    }
    i=valueIndex(name);
    value=&key->values[i];
    assert(key->handles && !reserved && type == REG_DWORD && bytes == 4);
    if (key == deniedKey && i == deniedIndex) return ERROR_ACCESS_DENIED;
    value->type = type;
    value->bytes = bytes;
    memcpy(&value->data, data, bytes);
    return ERROR_SUCCESS;
}

static LONG RegDeleteValueA(HKEY key, const char *name)
{
    Value *value;
    assert(key->handles);
    if (arpIndex(name)>=0) {
        int arp=arpIndex(name);
        assert(key==&pending);
        if (arp==deniedArp) return ERROR_ACCESS_DENIED;
        if (!arpValues[arp][0]) return ERROR_FILE_NOT_FOUND;
        arpValues[arp][0]=0;
        ++arpValuesRemoved;
        return ERROR_SUCCESS;
    }
    value = &key->values[valueIndex(name)];
    if (!value->type) return ERROR_FILE_NOT_FOUND;
    memset(value, 0, sizeof(*value));
    return ERROR_SUCCESS;
}

static void RegCloseKey(HKEY key)
{
    assert(key->handles > 0);
    --key->handles;
}

#define RegOpenKey RegOpenKeyA
#define RegQueryValueEx RegQueryValueExA
#define RegSetValueEx RegSetValueExA
#define RegCreateKey RegCreateKeyA
#define RegDeleteValue RegDeleteValueA
#define stricmp strcasecmp
#define MAX_PATH 260
#define HC_HOST_REMOVED 1

static char output[256];

static int capturePrint(const char *format, ...)
{
    va_list args;
    int count;
    size_t used = strlen(output);

    va_start(args, format);
    count = vsnprintf(output + used, sizeof(output) - used, format, args);
    va_end(args);
    return count;
}

static DWORD fakeVersion = 4;
static DWORD GetVersion(void) { return fakeVersion; }

static int wdmLegacyCanLower(DWORD version, HANDLE *mutex)
{
    assert(version == 4);
    *mutex = NULL;
    if (!microsoftKmdf) return 1;
    capturePrint("Remove Microsoft's KMDF before choosing a WDM level below 6.00.\n");
    return 0;
}

static void wdmLegacyUnlock(HANDLE mutex) { assert(!mutex); }

static DWORD configuredWdmLevel(void) { return 0x110; }
static UINT GetSystemDirectory(char *file, UINT size) { (void)file; (void)size; return 0; }
static DWORD GetFileAttributes(const char *file) { (void)file; return 0xFFFFFFFF; }
static int fail(const char *what) { (void)what; assert(0); return 1; }

static int HcHostUnregister(const int *ops, const char *drivers)
{
    assert(ops == &hostOps && !strcmp(drivers, "drivers"));
    assert(!pending.handles && !host.handles);
    ++removals;
    host.exists = 0;
    memset(host.values, 0, sizeof(host.values));
    return HC_HOST_REMOVED;
}

#define WK_TRACE(step,detail,status) ((void)0)
#define printf capturePrint
#include "setup_storage_writers.h"
#undef printf

static void expectDword(const Key *key, unsigned index, DWORD data)
{
    const Value *value = &key->values[index];
    assert(value->type == REG_DWORD && value->bytes == 4 && value->data == data);
}

int main(void)
{
    BOOL kept;
    assert(WkClearPendingLevels());
    assert(applySetupLevels("drivers"));
    assert(!pending.exists && !host.exists);

    assert(WkSaveLevels(0x105, 0x501));
    expectDword(&pending, WDM, 0x105);
    expectDword(&pending, NDIS, 0x501);
    assert(!WkSaveLevels(0x110, 0x500));
    expectDword(&pending, WDM, 0x105);
    expectDword(&pending, NDIS, 0x501);
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 1};

    host.exists = 1;
    assert(applySetupLevels("drivers"));
    expectDword(&host, APPROXIMATE, 1);
    expectDword(&host, WDM, 0x105);
    expectDword(&host, NDIS, 0x501);
    assert(WkClearPendingLevels() && WkClearPendingLevels());
    assert(!pending.values[WDM].type && !pending.values[NDIS].type);
    expectDword(&pending, APPROXIMATE, 1);
    expectDword(&host, NDIS, 0x501);

    deniedKey = &pending;
    deniedIndex = NDIS;
    assert(!WkSaveLevels(0x110, 0x500));
    assert(!pending.values[WDM].type && !pending.values[NDIS].type);
    assert(WkSaveLevels(0x110, 0));
    expectDword(&pending, WDM, 0x110);
    assert(!pending.values[NDIS].type);

    memset(host.values, 0, sizeof(host.values));
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 3};    /* neither 1 (1.20) nor 2 (6.00): carried to no one */
    pending.values[WDM] = (Value){REG_SZ, 4, 0x110};
    pending.values[NDIS] = (Value){REG_DWORD, 8, 0x501};
    assert(applySetupLevels("drivers"));
    assert(!host.values[APPROXIMATE].type && !host.values[WDM].type && !host.values[NDIS].type);
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 2};    /* 6.00 is carried as Setup chose it */
    pending.values[WDM] = (Value){REG_DWORD, 4, 0x106};
    pending.values[NDIS] = (Value){REG_DWORD, 4, 0x614};
    pending.values[SETUP_NDIS] = (Value){REG_DWORD, 4, 0x501};
    host.values[APPROXIMATE] = (Value){REG_DWORD, 4, 2};
    host.values[NDIS] = (Value){REG_DWORD, 4, 0x614};
    assert(applySetupLevels("drivers"));
    assert(!host.values[SETUP_APPROXIMATE].type && !host.values[SETUP_NDIS].type);
    memset(host.values, 0, sizeof(host.values));
    assert(applySetupLevels("drivers"));
    assert(!host.values[WDM].type);
    expectDword(&host, APPROXIMATE, 2);
    expectDword(&host, NDIS, 0x614);
    expectDword(&host, SETUP_APPROXIMATE, 2);
    expectDword(&host, SETUP_NDIS, 0x501);

    deniedKey = &host;
    memset(host.values, 0, sizeof(host.values));
    assert(!applySetupLevels("drivers"));
    assert(removals == 1 && !host.exists);
    assert(strstr(output, "could not be saved in the host's service key, error 5."));
    host.exists = 1;
    deniedIndex = SETUP_NDIS;
    assert(!applySetupLevels("drivers"));
    assert(removals == 2 && !host.exists);
    expectDword(&pending, SETUP_NDIS, 0x501);
    assert(!pending.handles && !host.handles);
    deniedKey = NULL;
    microsoftKmdf = 1;
    host.exists = 1;
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 1};
    output[0] = '\0';
    assert(!applySetupLevels("drivers"));
    assert(removals == 3 && !host.exists);
    assert(!strcmp(output, "Remove Microsoft's KMDF before choosing a WDM level below 6.00.\n"));
    host.exists = 1;
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 0};
    assert(!applySetupLevels("drivers"));
    assert(removals == 4 && !host.exists);
    host.exists = 1;
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 2};
    assert(applySetupLevels("drivers"));
    expectDword(&host, APPROXIMATE, 2);
    assert(!host.values[WDM].type);
    pending.values[WDM] = (Value){REG_DWORD, 4, 0x120};
    assert(!applySetupLevels("drivers"));
    assert(removals == 5 && !host.exists);

    /* A pending zero leaves the newly created host at its default. */
    microsoftKmdf = 0;
    host.exists = 1;
    memset(pending.values, 0, sizeof(pending.values));
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 0};
    assert(applySetupLevels("drivers"));
    assert(removals == 5 && host.exists && !host.values[APPROXIMATE].type);

    /* The ceiling set excludes WDM 6.00. */
    memset(pending.values, 0, sizeof(pending.values));
    pending.values[WDM] = (Value){REG_DWORD, 4, 0x600};
    assert(applySetupLevels("drivers"));
    assert(removals == 5 && host.exists && !host.values[WDM].type);
    assert(!pending.handles && !host.handles);

    assert(setLevel("TEST", "1.05") == 0);
    expectDword(&driver, WDM, 0x105);
    assert(setLevel("TEST", "1.30") == 2);
    expectDword(&driver, WDM, 0x105);
    assert(setLevel("TEST", "auto") == 0);
    assert(!driver.handles && !driver.values[WDM].type);
    /* From Windows 2000 on (XP: 5.1) no WDMHOST.SYS reads the entry: refused, nothing written. */
    fakeVersion = 0x0A280105;
    output[0] = '\0';
    assert(setLevel("TEST", "1.05") == 2 && setLevel("TEST", "auto") == 2);
    assert(!driver.handles && !driver.values[WDM].type);
    assert(strstr(output, "HOSTCTL wdm120") && strstr(output, "nothing was changed"));
    fakeVersion = 4;
    memset(pending.values, 0, sizeof(pending.values));
    assert(WkApproximateChoice(TRUE, 2));
    assert(!WkApproximateChoice(TRUE, 1));
    assert(WkApproximateChoice(FALSE, 1));
    expectDword(&pending, APPROXIMATE, 2);
    assert(WkSaveLevels(0, 0x614));
    assert(!pending.values[WDM].type);
    expectDword(&pending, NDIS, 0x614);
    assert(WkClearPendingLevels());
    expectDword(&pending, NDIS, 0x614);
    strcpy(arpValues[0],"WINWDM");
    strcpy(arpValues[1],"RDC");
    strcpy(arpValues[2],"UNINST.EXE");
    deniedArp=2;
    assert(!WkKeepSetupRecord(&kept) && kept);
    assert(!strcmp(arpValues[0],"WINWDM") && !strcmp(arpValues[1],"RDC") &&
           !strcmp(arpValues[2],"UNINST.EXE"));
    deniedArp=-1;
    arpValuesRemoved=0;
    assert(WkKeepSetupRecord(&kept) && kept && arpValuesRemoved==3);
    expectDword(&pending, NDIS, 0x614);
    assert(WkApproximateChoice(FALSE, 2));
    assert(!pending.values[APPROXIMATE].type);

    puts("NT3 Setup and HOSTCTL level storage passed");
    return 0;
}
