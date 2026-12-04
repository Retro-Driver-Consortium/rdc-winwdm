/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "../include/wkvercap.h"

typedef int BOOL;
typedef long LONG;
typedef uint32_t DWORD;
typedef unsigned char BYTE;
typedef unsigned UINT;
enum { FALSE, TRUE };
enum { ERROR_SUCCESS = 0, ERROR_FILE_NOT_FOUND = 2, ERROR_ACCESS_DENIED = 5,
       ERROR_MORE_DATA = 234, REG_SZ = 1, REG_DWORD = 4 };

typedef struct {
    DWORD type, bytes, data;
} Value;

typedef struct {
    const char *path;
    int exists, handles;
    Value values[3];
} Key;

typedef Key *HKEY;
#define HKEY_LOCAL_MACHINE ((HKEY)0)
static Key pending = { "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", 0, 0, {{0}} };
static Key host = { "System\\CurrentControlSet\\Services\\WDMHOST", 0, 0, {{0}} };
enum { APPROXIMATE, WDM, NDIS };
static Key driver = { "System\\CurrentControlSet\\Services\\WDMHOST\\Drivers\\TEST", 1, 0, {{0}} };
static HKEY deniedKey;
static unsigned deniedIndex;
static int removals, hostOps;

static unsigned valueIndex(const char *name)
{
    static const char *const names[] = {"WdmApproximate", "WdmMaxLevel", "NdisMaxLevel"};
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
    const Value *value = &key->values[valueIndex(name)];
    assert(key->handles && !reserved);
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
    unsigned i = valueIndex(name);
    Value *value = &key->values[i];
    assert(key->handles && !reserved && type == REG_DWORD && bytes == 4);
    if (key == deniedKey && i == deniedIndex) return ERROR_ACCESS_DENIED;
    value->type = type;
    value->bytes = bytes;
    memcpy(&value->data, data, bytes);
    return ERROR_SUCCESS;
}

static LONG RegDeleteValueA(HKEY key, const char *name)
{
    Value *value = &key->values[valueIndex(name)];
    assert(key->handles);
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

#include "setup_storage_writers.h"

static void expectDword(const Key *key, unsigned index, DWORD data)
{
    const Value *value = &key->values[index];
    assert(value->type == REG_DWORD && value->bytes == 4 && value->data == data);
}

int main(void)
{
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
    pending.values[APPROXIMATE] = (Value){REG_DWORD, 4, 2};
    pending.values[WDM] = (Value){REG_SZ, 4, 0x110};
    pending.values[NDIS] = (Value){REG_DWORD, 8, 0x501};
    assert(applySetupLevels("drivers"));
    assert(!host.values[APPROXIMATE].type && !host.values[WDM].type && !host.values[NDIS].type);
    pending.values[WDM] = (Value){REG_DWORD, 4, 0x106};
    pending.values[NDIS] = (Value){REG_DWORD, 4, 0x500};
    assert(applySetupLevels("drivers"));
    assert(!host.values[WDM].type);
    expectDword(&host, NDIS, 0x500);

    deniedKey = &host;
    assert(!applySetupLevels("drivers"));
    assert(removals == 1 && !host.exists);
    assert(!pending.handles && !host.handles);
    assert(setLevel("TEST", "1.05") == 0);
    expectDword(&driver, WDM, 0x105);
    assert(setLevel("TEST", "1.30") == 2);
    expectDword(&driver, WDM, 0x105);
    assert(setLevel("TEST", "auto") == 0);
    assert(!driver.handles && !driver.values[WDM].type);
    puts("NT3 Setup and HOSTCTL level storage passed");
    return 0;
}
