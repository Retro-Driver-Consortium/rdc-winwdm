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
    Value values[6];
} Key;

typedef Key *HKEY;
typedef void *HANDLE;
#define PATH_CAP 260
#define HKEY_LOCAL_MACHINE ((HKEY)0)
static Key pending = { "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", 0, 0, {{0}} };
static Key host = { "System\\CurrentControlSet\\Services\\WDMHOST", 0, 0, {{0}} };
enum { APPROXIMATE, WDM, SETUP_APPROXIMATE, VOLUME, MIXER, QUALITY };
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
    static const char *const names[] = {"WdmApproximate", "WdmMaxLevel", "SetupWdmApproximate",
                                        "VolumeControl", "SoftwareMixer", "RateConversionQuality"};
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
    assert(key->handles && !reserved && (type == REG_DWORD || i == MIXER) && bytes == 4);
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

typedef DWORD REGSAM;
enum { KEY_QUERY_VALUE = 1, KEY_SET_VALUE = 2 };
static LONG RegOpenKeyExA(HKEY root, const char *path, DWORD reserved, REGSAM access, HKEY *key)
{
    assert(!reserved && access);
    return RegOpenKeyA(root, path, key);
}
#define RegOpenKeyEx RegOpenKeyExA
#define WK_AUDREG_FAKE
#include "../include/wkaudreg.h"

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

static void audio(void)
{
    DWORD values[3] = {9, 9, 9};
    static const DWORD first[3] = {1, 1, 0}, second[3] = {0, 2, 1};
    BOOL restart;
    memset(pending.values, 0, sizeof(pending.values));
    memset(host.values, 0, sizeof(host.values));
    pending.exists = host.exists = 0;
    assert(WkReadAudio(values) && values[0] == 1 && values[1] == 1 && values[2] == 0 && !pending.exists);
    /* No host yet: beside the pending level, and HOSTCTL carries them over
     * to the service it makes. */
    assert(WkSaveAudio(second, &restart) && !restart && pending.exists);
    expectDword(&pending, VOLUME, 0);
    expectDword(&pending, MIXER, 2);
    expectDword(&pending, QUALITY, 1);
    assert(WkReadAudio(values) && !memcmp(values, second, sizeof(values)));
    pending.values[QUALITY].data = 7;
    host.exists = 1;
    applySetupAudio();
    expectDword(&host, VOLUME, 0);
    expectDword(&host, MIXER, 2);
    assert(!host.values[QUALITY].type && !pending.handles && !host.handles);
    /* A call cut after the service was made: the next one finishes, and
     * leaves what the key has. */
    memset(&host.values[MIXER], 0, sizeof(Value));
    host.values[VOLUME].data = 1;
    applySetupAudio();
    expectDword(&host, VOLUME, 1);
    expectDword(&host, MIXER, 2);
    host.values[VOLUME].data = 0;
    /* With a host, its key alone, a restart only for a value it did not
     * read, and all or none. */
    assert(WkReadAudio(values) && values[0] == 0 && values[1] == 2 && values[2] == 0);
    assert(WkSaveAudio(values, &restart) && !restart);
    expectDword(&host, QUALITY, 0);
    expectDword(&pending, QUALITY, 7);
    deniedKey = &host;
    deniedIndex = QUALITY;
    assert(!WkSaveAudio(first, &restart));
    expectDword(&host, VOLUME, 0);
    expectDword(&host, MIXER, 2);
    deniedKey = NULL;
    host.values[MIXER].type = REG_SZ;
    assert(WkSaveAudio(first, &restart) && restart);
    expectDword(&host, VOLUME, 1);
    assert(WkRestoreAudio());
    expectDword(&host, VOLUME, 0);
    assert(host.values[MIXER].type == REG_SZ);
    assert(WkRestoreAudio() && WkClearPendingAudio() && WkClearPendingAudio());
    assert(!pending.values[VOLUME].type && !pending.values[MIXER].type && !pending.values[QUALITY].type);
    expectDword(&host, VOLUME, 0);
    /* A key that is gone is not made again. */
    host.exists = 0;
    assert(WkSaveAudio(second, &restart));
    pending.exists = 0;
    assert(WkRestoreAudio() && !pending.exists && WkClearPendingAudio());
    assert(!pending.handles && !host.handles);
}

int main(void)
{
    BOOL kept;
    audio();
    memset(host.values, 0, sizeof(host.values));
    pending.exists = host.exists = 0;
    assert(WkClearPendingLevels());
    assert(applySetupLevels("drivers"));
    assert(!pending.exists && !host.exists);

    assert(WkSaveLevels(0x105));
    expectDword(&pending, WDM, 0x105);
    assert(!WkSaveLevels(0x110));
    expectDword(&pending, WDM, 0x105);
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 1};

    host.exists = 1;
    assert(applySetupLevels("drivers"));
    expectDword(&host, APPROXIMATE, 1);
    expectDword(&host, WDM, 0x105);
    assert(WkClearPendingLevels() && WkClearPendingLevels());
    assert(!pending.values[WDM].type);
    expectDword(&pending, APPROXIMATE, 1);

    deniedKey = &pending;
    deniedIndex = WDM;
    assert(!WkSaveLevels(0x110));
    assert(!pending.values[WDM].type);
    deniedKey = NULL;
    assert(WkSaveLevels(0x110));
    expectDword(&pending, WDM, 0x110);

    memset(host.values, 0, sizeof(host.values));
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 3};    /* neither 1 (1.20) nor 2 (6.00): carried to no one */
    pending.values[WDM] = (Value){REG_SZ, 4, 0x110};
    assert(applySetupLevels("drivers"));
    assert(!host.values[APPROXIMATE].type && !host.values[WDM].type);
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 2};    /* 6.00 is carried as Setup chose it */
    pending.values[WDM] = (Value){REG_DWORD, 4, 0x106};
    host.values[APPROXIMATE] = (Value){REG_DWORD, 4, 2};
    assert(applySetupLevels("drivers"));
    assert(!host.values[SETUP_APPROXIMATE].type);
    memset(host.values, 0, sizeof(host.values));
    assert(applySetupLevels("drivers"));
    assert(!host.values[WDM].type);
    expectDword(&host, APPROXIMATE, 2);
    expectDword(&host, SETUP_APPROXIMATE, 2);

    deniedKey = &host;
    deniedIndex = APPROXIMATE;
    memset(host.values, 0, sizeof(host.values));
    assert(!applySetupLevels("drivers"));
    assert(removals == 1 && !host.exists);
    assert(strstr(output, "could not be saved in the host's service key, error 5."));
    host.exists = 1;
    deniedIndex = SETUP_APPROXIMATE;
    memset(host.values, 0, sizeof(host.values));
    assert(!applySetupLevels("drivers"));
    assert(removals == 2 && !host.exists);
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
    assert(WkSaveLevels(0));
    assert(!pending.values[WDM].type);
    assert(WkClearPendingLevels());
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
    assert(WkApproximateChoice(FALSE, 2));
    assert(!pending.values[APPROXIMATE].type);

    puts("NT3 Setup and HOSTCTL level storage passed");
    return 0;
}
