/* The names of filters in the host's settings (host/hmain.c, filterNames)
 * over a registry in memory.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "hhold.h"
#include "hunload.h"

typedef wchar_t WCHAR, *PWCHAR;
typedef const WCHAR *PCWSTR;
typedef unsigned char *PUCHAR;
typedef unsigned int ULONG, *PULONG;
typedef int NTSTATUS, BOOLEAN;
typedef struct NODE *HANDLE;
typedef struct { long long LastWriteTime; ULONG TitleIndex, NameLength; WCHAR Name[1]; } KEY_BASIC_INFORMATION;
#define NT_SUCCESS(s) ((s) >= 0)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define STATUS_NO_MORE_ENTRIES ((NTSTATUS)0x8000001A)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034)
#define REG_SZ 1
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define FALSE 0
#define TRUE 1
#define KeyBasicInformation 0
#define PagedPool 0
#define WhWcsLen(s) ((ULONG)length(s))
#define WhZero(p, n) memset(p, 0, n)

struct NODE { const WCHAR *name, *value, *data; ULONG type, chars; struct NODE *child[4]; };

static unsigned checks, failures, logged;
static int keys, buffers;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; printf("line %d: %s\n", __LINE__, #expr); } } while (0)

static size_t length(const WCHAR *s) { size_t n = 0; while (s[n]) ++n; return n; }
static int noMemory;
static void *WhAlloc(int pool, size_t bytes)
{
    (void)pool;
    if (noMemory) return NULL;
    ++buffers;
    return malloc(bytes);
}
static void WhFree(void *p) { --buffers; free(p); }
static void WhLog(const char *format, ...) { (void)format; ++logged; }
static void ZwClose(HANDLE key) { (void)key; --keys; }

static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, void *data, PULONG bytes)
{
    ULONG need = key->chars * 2;
    if (!key->value || !WhIdEqual((const WH_WCHAR *)key->value, (const WH_WCHAR *)name)) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (need > *bytes) { *bytes = need; return STATUS_BUFFER_OVERFLOW; }
    memcpy(data, key->data, need);
    *bytes = need;
    *type = key->type;
    return 0;
}

static NTSTATUS WhOpenKey(HANDLE *out, HANDLE key, PCWSTR name, int make)
{
    unsigned i;
    (void)make;
    for (i = 0; i < 4 && key->child[i]; ++i)
        if (WhIdEqual((const WH_WCHAR *)key->child[i]->name, (const WH_WCHAR *)name)) { *out = key->child[i]; ++keys; return 0; }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS ZwEnumerateKey(HANDLE key, ULONG index, int kind, KEY_BASIC_INFORMATION *info, ULONG room, PULONG got)
{
    ULONG bytes;
    (void)kind;
    if (index >= 4 || !key->child[index]) return STATUS_NO_MORE_ENTRIES;
    bytes = (ULONG)length(key->child[index]->name) * 2;
    *got = (ULONG)offsetof(KEY_BASIC_INFORMATION, Name) + bytes;
    if (*got > room) return STATUS_BUFFER_OVERFLOW;
    info->NameLength = bytes;
    memcpy(info->Name, key->child[index]->name, bytes);
    return 0;
}

/* What choosing the drivers and building the stack of a device need. */
#define WH_MAX_FILTERS 4
#define KEY_READ 0
#define STATUS_SUCCESS 0
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xC0000184)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xC00000A3)
#define DO_DEVICE_INITIALIZING 0x80
#define KeAcquireSpinLock(lock, old) (*(old) = 0)
#define KeReleaseSpinLock(lock, old) ((void)(old))
#define WhWcsCopy(to, from, room) ((void)(room), memcpy(to, from, (length(from) + 1) * 2))
typedef int KIRQL;
typedef struct DEVICE { struct DEVICE *AttachedDevice; ULONG Flags; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct WH_DRIVER {
    struct WH_DRIVER *Next;
    PCWSTR Service, HardwareIds;
    BOOLEAN Ready, CanAdd, ReloadRequested;
    WH_UNLOAD Unload;
    DEVICE_OBJECT Device;
} WH_DRIVER;
typedef struct {
    ULONG Number, LowerCount, UpperCount;
    PCWSTR HardwareIds, CompatibleIds;
    PDEVICE_OBJECT Pdo;
    WH_DRIVER *Function, *Lower[WH_MAX_FILTERS], *Upper[WH_MAX_FILTERS];
    WH_UNLOAD_DEVICE Membership[2 * WH_MAX_FILTERS + 1];
    BOOLEAN RemoveComplete, ReloadWait, UsbComposite;
} WH_NODE;
static WH_DRIVER *WhDrivers, *heldDrivers;
BOOLEAN WhDriverIsFunction(WH_DRIVER *driver, PCWSTR id);
static BOOLEAN reserving;
static struct NODE *settings;           /* Services\\WDMHOST */
static struct NODE deviceKey = { L"Device Parameters", NULL, NULL, 0, 0, { 0 } };

static NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, int access, HANDLE *key)
{
    (void)device; (void)access;
    if (!hardware) return STATUS_OBJECT_NAME_NOT_FOUND;
    *key = &deviceKey;
    ++keys;
    return 0;
}

static NTSTATUS WhOpenAddReg(WH_DRIVER *driver, PCWSTR id, PCWSTR part, HANDLE *key)
{
    HANDLE at = settings;
    WCHAR name[96];
    PCWSTR path[5] = { L"Drivers", driver->Service, L"AddReg", name, part };
    unsigned i;
    WhWcsCopy(name, id, 96);
    for (i = 0; name[i]; ++i) if (name[i] == '\\') name[i] = '#';
    for (i = 0; i < 5 && path[i]; ++i) {
        if (WhOpenKey(&at, at, path[i], FALSE)) return STATUS_OBJECT_NAME_NOT_FOUND;
        --keys;
    }
    ++keys;
    *key = at;
    return 0;
}

/* The device's key takes the filter list; hpnp_interface_test and the
 * guests read the rest. */
static void WhApplyAddReg(WH_DRIVER *driver, WH_NODE *n, PCWSTR id)
{
    HANDLE key;
    (void)n;
    if (WhOpenAddReg(driver, id, L"Hardware", &key)) return;
    deviceKey.value = key->value;
    deviceKey.data = key->data;
    deviceKey.type = key->type;
    deviceKey.chars = key->chars;
    ZwClose(key);
}

static void WhSetUsbDeviceName(WH_NODE *n) { (void)n; }     /* hpnp_addreg_test reads it */
static BOOLEAN hasStack(WH_NODE *n) { return n->Pdo->AttachedDevice != NULL; }
static void finalRemove(WH_NODE *n) { n->Pdo->AttachedDevice = NULL; }
static void setRemoveComplete(WH_NODE *n, BOOLEAN complete) { n->RemoveComplete = complete; }
static void WhQueueReload(void) {}
static NTSTATUS addOne(WH_NODE *n, WH_DRIVER *d, ULONG slot, const char *role)
{
    PDEVICE_OBJECT top = n->Pdo;
    (void)slot; (void)role;
    while (top->AttachedDevice) top = top->AttachedDevice;
    d->Device.AttachedDevice = NULL;
    top->AttachedDevice = &d->Device;
    return 0;
}

static WCHAR names[WH_HOLD_NAMES];
#include "hhold_filters_under_test.h"

static int named(PCWSTR name) { return holdFilters[WhHoldFind((WH_WCHAR *)holdFilters, (const WH_WCHAR *)name)] != 0; }

#define VALUE(name, type, text) name, text, type, sizeof(text) / 2

/* A USB controller's first start while other drivers wait. An INF of the
 * waiting driver "maker" is for the controller only as a filter and names
 * "filter", a driver of its own, in UpperFilters. */
static void firstStart(void)
{
    static const WCHAR ids[] = L"PCI\\VEN_1033&DEV_0035\0PCI\\CC_0C0310\0";
    static struct NODE hard = { L"Hardware", VALUE(L"UpperFilters", REG_MULTI_SZ, L"filter\0"), { 0 } },
        no = { L"PCI#VEN_1033&DEV_0035", L"Function", L"\0", REG_DWORD, 2, { &hard } },
        reg = { L"AddReg", NULL, NULL, 0, 0, { &no } }, maker = { L"maker", NULL, NULL, 0, 0, { &reg } },
        all = { L"Drivers", NULL, NULL, 0, 0, { &maker } }, host = { L"WDMHOST", NULL, NULL, 0, 0, { &all } };
    WH_DRIVER controller = { .Service = L"rdcuohci", .HardwareIds = L"PCI\\CC_0C0310\0", .Ready = 1, .CanAdd = 1 },
        filter = { .Service = L"filter", .HardwareIds = L"ROOT\\F\0", .Ready = 1, .CanAdd = 1 },
        waiting = { .Service = L"maker", .HardwareIds = L"PCI\\VEN_1033&DEV_0035\0" };
    WH_DRIVER ready = { .Service = L"maker", .HardwareIds = L"PCI\\VEN_1033&DEV_0035\0", .Ready = 1 };
    DEVICE_OBJECT pdo = { NULL, 0 };
    WH_NODE n;
    int late;
    settings = &host;
    memset(names, 0, sizeof(names));
    walk(&host);
    CHECK(named(L"filter") && !named(L"maker"));
    for (late = 0; late < 2; ++late) {
        memset(&n, 0, sizeof(n));
        n.HardwareIds = ids;
        n.CompatibleIds = L"\0";
        n.Pdo = &pdo;
        pdo.AttachedDevice = NULL;
        deviceKey.value = NULL;
        controller.Next = &filter;
        filter.Next = NULL;
        WhDrivers = &controller;
        heldDrivers = &waiting;
        reserving = !late;
        WhNodeChooseDrivers(&n);
        CHECK(!buildStack(&n) && n.Function == &controller && pdo.AttachedDevice == &controller.Device);
        /* after the hold the waiting record says nothing any more: the driver itself is in the list */
        CHECK(controller.Device.AttachedDevice == (late ? NULL : &filter.Device));
    }
    /* the same device when its own driver waits too: nothing is written yet,
     * for a driver that is there with an INF for it as little as for one that waits */
    controller.Next = heldDrivers;
    controller.Ready = 0;
    WhDrivers = &filter;
    filter.Next = &ready;
    heldDrivers = &controller;
    reserving = 1;
    pdo.AttachedDevice = NULL;
    n.LowerCount = n.UpperCount = 1;
    WhNodeChooseDrivers(&n);
    CHECK(!n.Function && !n.UpperCount && !n.LowerCount && !deviceKey.value);
    n.UsbComposite = 1;             /* split already, it is no waiting device: as WhNodeStart */
    WhNodeChooseDrivers(&n);
    CHECK(!n.Function && n.UpperCount == 1 && deviceKey.value);
    n.UsbComposite = 0;
    deviceKey.value = NULL;
    heldDrivers = NULL;             /* control: that INF is applied once the device does not wait */
    WhNodeChooseDrivers(&n);
    CHECK(!n.Function && n.UpperCount == 1 && deviceKey.value);
    deviceKey.value = NULL;
    filter.Next = NULL;
    reserving = 0;
    controller.Next = &filter;
    controller.Ready = 1;
    WhDrivers = &controller;
    waiting.Ready = waiting.CanAdd = 1;
    filter.Next = &waiting;
    pdo.AttachedDevice = NULL;
    WhNodeChooseDrivers(&n);
    CHECK(!buildStack(&n) && controller.Device.AttachedDevice == &filter.Device && !filter.Device.AttachedDevice && !keys);
}

int main(void)
{
    static WCHAR longName[300], many[130];
    /* a device's settings of an earlier start, and what an INF says */
    static struct NODE parameters = { L"Device Parameters", VALUE(L"UpperFilters", REG_MULTI_SZ, L"wkfilt\0second\0"), { 0 } },
        below = { L"Below", VALUE(L"UpperFilters", REG_MULTI_SZ, L"toodeep\0"), { 0 } },
        controller = { L"Pci.0.29.7", VALUE(L"LowerFilters", REG_SZ, L"lower"), { &parameters } },
        number = { L"Usb.1", VALUE(L"UpperFilters", REG_DWORD, L"n"), { 0 } },
        overlong = { longName, NULL, NULL, 0, 0, { 0 } },
        devices = { L"Devices", NULL, NULL, 0, 0, { &overlong, &controller, &number } },
        deeper = { L"Device Parameters", VALUE(L"UpperFilters", REG_MULTI_SZ, L"deeper\0"), { 0 } },
        hardware = { L"Hardware", VALUE(L"upperfilters", REG_MULTI_SZ, L"WKFILT\0infs\0"), { 0 } },
        part = { L"Driver", NULL, NULL, 0, 0, { &deeper } },
        interfaces = { L"Interfaces", VALUE(L"UpperFilters", REG_MULTI_SZ, L"notread\0"), { 0 } },
        id = { L"PCI#VEN_8086&DEV_24CD", VALUE(L"UpperFilters", REG_MULTI_SZ, L"nokey\0"), { &interfaces, &hardware, &part } },
        addreg = { L"AddReg", NULL, NULL, 0, 0, { &id } },
        driver = { L"wkfilt", NULL, NULL, 0, 0, { &addreg } },
        bigHard = { L"Driver", L"UpperFilters", many, REG_MULTI_SZ, 130, { 0 } },
        bigId = { L"ID", NULL, NULL, 0, 0, { &bigHard } }, bigReg = { L"addreg", NULL, NULL, 0, 0, { &bigId } },
        big = { L"big", NULL, NULL, 0, 0, { &bigReg } },
        drivers = { L"Drivers", NULL, NULL, 0, 0, { &driver, &big } },
        root = { L"WDMHOST", NULL, NULL, 0, 0, { &devices, &drivers } }, empty = { L"WDMHOST", NULL, NULL, 0, 0, { 0 } };
    unsigned i;
    for (i = 0; i < 299; ++i) longName[i] = 'x';
    for (i = 0; i < 128; ++i) many[i] = 'y';
    parameters.child[0] = &below;
    walk(&empty);
    CHECK(!holdFilters[0] && !keys && !buffers);
    walk(&root);
    CHECK(named(L"wkfilt") && named(L"SECOND") && named(L"lower") && named(L"infs"));
    CHECK(named(L"deeper") && !named(L"notread") && !named(L"nokey"));
    CHECK(!named(L"toodeep") && !named(L"n") && !named(L"rdcumsc") && !named(many));
    CHECK(!keys && !buffers && !logged);
    firstStart();
    noMemory = 1;
    walk(&root);
    CHECK(logged == 2 && !keys && !buffers);
    printf("hhold_filters_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
