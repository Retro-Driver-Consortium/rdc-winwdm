/* Exercise host INF application with persistent, named registry keys.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndis_host/ntddk.h"
#include "../host/htree.h"
#ifdef WK_NETCFG_NDIS_TEST
#include "wkndis_kern.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef WCHAR *PWCHAR;
/* GUID: the test kernel's ntddk.h declares it (record 0112). */
typedef struct { WCHAR Service[16]; } WH_DRIVER;
typedef struct {
    WH_DRIVER *Function, *AddRegDriver;
    PDEVICE_OBJECT Pdo;
    ULONG Number;
    WCHAR KeyPath[160], DeviceId[128], AddRegId[96];
    BOOLEAN AttachmentKey;
    WCHAR HardwareIds[128], CompatibleIds[128], InstanceId[64], Location[64], Description[64];
} WH_NODE;
typedef struct {
    ULONG Bus, Slot, Function, UsbId;
    WH_NODE *Node;
    WCHAR HardwareIds[128], CompatibleIds[128], InstanceId[16], Location[64];
} WH_PDO;
#include "../host/husb_bridge.h"

#define WH_CLASS_CHARS 64
#define WhPdoIsUsb(pdo) ((pdo)->UsbId)
#define WhCopy memcpy
#define ZwClose fixtureClose

enum KeyKind { Root, Drivers, Service, AddReg, Inf, InfDriver, InfHardware,
               Devices, Instance, Hardware, KeyKinds };
typedef struct {
    WCHAR path[160], value[80];
    ULONG bytes, type;
} ENTRY;
typedef struct {
    enum KeyKind kind;
    ENTRY *entry;
    int open;
} KEY;

static ENTRY entries[12];
static KEY handles[512];
static int checks, writes, logs, attempts[KeyKinds], opens[KeyKinds], closes[KeyKinds], used;
static int failOpen = -1, failAt, failQuery, failWrite, writeAttempts;
static PCWSTR infClass, infGuid, infValue;
static int infHardware;
static int usbCalls;
static WH_DRIVER driver = { L"test" };
static WH_NODE *current;
static int queryingInstance;
static ULONG usbAttachment;
static UCHAR usbSerial;
static UNICODE_STRING WhHostRegistryPath = {0, 0, (WCHAR *)L"host"};
static const WCHAR keyword[] = L"NetCfgInstanceId";

#define CHECK(ok) do { \
    ++checks; \
    if (!(ok)) { fprintf(stderr, "line %d: %s\n", __LINE__, #ok); exit(1); } \
} while (0)

static int equal(PCWSTR a, PCWSTR b)
{
    return WhIdEqual((const WH_WCHAR *)a, (const WH_WCHAR *)b);
}

SIZE_T WhWcsLen(PCWSTR text);
void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity);
static NTSTATUS deviceKeyOf(WH_NODE *node, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key);

static WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT pdo)
{
    return current && current->Pdo == pdo ? current : NULL;
}

static void WhNodeRelease(WH_NODE *node) { CHECK(node == current); }

static ENTRY *findEntry(PCWSTR path, int create)
{
    unsigned i;
    for (i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i) {
        if (equal(entries[i].path, path)) return &entries[i];
        if (!entries[i].path[0]) {
            if (!create) return NULL;
            WhWcsCopy(entries[i].path, path, 160);
            return &entries[i];
        }
    }
    CHECK(0);
    return NULL;
}

static NTSTATUS WhOpenKeyAccess(PHANDLE out, HANDLE parent, PCWSTR path, BOOLEAN create, ACCESS_MASK access);
static NTSTATUS WhOpenKey(PHANDLE out, HANDLE parent, PCWSTR path, BOOLEAN create)
{
    KEY *p = parent, *h;
    enum KeyKind kind;
    ENTRY *entry = NULL;

    CHECK(!p || p->open);
    if (!p) {
        CHECK(equal(path, L"host"));
        kind = Root;
    } else if (p->kind == Root && equal(path, L"Devices")) kind = Devices;
    else if (p->kind == Root && equal(path, L"Drivers")) kind = Drivers;
    else if (p->kind == Drivers) kind = Service;
    else if (p->kind == Service && equal(path, L"AddReg")) kind = AddReg;
    else if (p->kind == AddReg) kind = Inf;
    else if (p->kind == Inf && equal(path, L"Driver") && infValue) kind = InfDriver;
    else if (p->kind == Inf && equal(path, L"Hardware") && infHardware) kind = InfHardware;
    else if (p->kind == Devices) kind = Instance;
    else if (p->kind == Instance && equal(path, L"Device Parameters")) {
        kind = Hardware;
        entry = p->entry;
    } else return STATUS_OBJECT_NAME_NOT_FOUND;

    if (queryingInstance) CHECK(!create);
    else if (kind != Root) CHECK(create == (kind == Devices || kind == Instance || kind == Hardware));
    ++attempts[kind];
    if ((int)kind == failOpen && attempts[kind] == failAt) return STATUS_UNSUCCESSFUL;
    if (kind == Instance) {
        entry = findEntry(path, create);
        if (!entry) return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    CHECK(used < (int)(sizeof(handles) / sizeof(handles[0])));
    h = &handles[used++];
    h->kind = kind;
    h->entry = entry;
    h->open = 1;
    ++opens[kind];
    *out = h;
    return STATUS_SUCCESS;
}

static NTSTATUS WhOpenKeyAccess(PHANDLE out, HANDLE parent, PCWSTR path, BOOLEAN create, ACCESS_MASK access)
{
    if (queryingInstance) CHECK(access == KEY_QUERY_VALUE);
    return WhOpenKey(out, parent, path, create);
}

static NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT pdo, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key)
{
    CHECK(current && current->Pdo == pdo && access == KEY_ALL_ACCESS);
    return deviceKeyOf(current, hardware, access, key);
}

static NTSTATUS fixtureClose(HANDLE key)
{
    KEY *h = key;
    CHECK(h && h->open);
    h->open = 0;
    ++closes[h->kind];
    return STATUS_SUCCESS;
}

static void balanced(void)
{
    int i;
    for (i = 0; i < KeyKinds; ++i) CHECK(opens[i] == closes[i]);
    CHECK(!usbCalls);
    used = 0;
}

static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes)
{
    KEY *h = key;
    PCWSTR value;
    ULONG size, valueType = REG_SZ;
    CHECK(h->open);
    if (h->kind == Inf) {
        value = equal(name, L"Class") ? infClass : infGuid;
        if (!value) return STATUS_OBJECT_NAME_NOT_FOUND;
        size = (WhWcsLen(value) + 1) * sizeof(WCHAR);
    } else {
        CHECK(h->kind == Instance && equal(name, queryingInstance ? L"FriendlyName" : keyword));
        if (failQuery) return STATUS_UNSUCCESSFUL;
        if (!h->entry->bytes) return STATUS_OBJECT_NAME_NOT_FOUND;
        size = h->entry->bytes;
        value = h->entry->value;
        valueType = h->entry->type;
    }
    if (*bytes < size) { *bytes = size; return STATUS_BUFFER_OVERFLOW; }
    memcpy(data, value, size);
    *bytes = size;
    if (type) *type = valueType;
    return STATUS_SUCCESS;
}

static NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    KEY *h = key;
    CHECK(h->open && h->kind == Instance && equal(name, keyword) && bytes <= sizeof(h->entry->value));
    ++writeAttempts;
    if (failWrite) return STATUS_UNSUCCESSFUL;
    memcpy(h->entry->value, data, bytes);
    h->entry->bytes = bytes;
    h->entry->type = type;
#ifdef WK_NETCFG_NDIS_TEST
    CHECK(h->entry == findEntry(current->KeyPath, 0));
    kern_reg_set(current->Pdo, "NetCfgInstanceId", type, data, bytes);
#endif
    ++writes;
    return STATUS_SUCCESS;
}

static void WhLog(const char *format, ...)
{
    if (strstr(format, "supplied NetCfgInstanceId")) ++logs;
}

static NTSTATUS copyTree(HANDLE from, HANDLE to, ULONG depth, BOOLEAN level600)
{
    KEY *source = from, *target = to;
    CHECK(source->open && target->open && depth == 0 && !level600);
    if (source->kind == InfHardware) {
        CHECK(target->kind == Hardware);
        return STATUS_SUCCESS;
    }
    CHECK(source->kind == InfDriver && target->kind == Instance && infValue);
    target->entry->bytes = (WhWcsLen(infValue) + 1) * sizeof(WCHAR);
    memcpy(target->entry->value, infValue, target->entry->bytes);
    target->entry->type = REG_SZ;
    return STATUS_SUCCESS;
}

static int serialDescriptor(UCHAR type, UCHAR index, USHORT language, void *buffer,
                            ULONG length, ULONG *actual)
{
    UCHAR *data = buffer;
    CHECK(usbCalls == 1);
    memset(data, 0, length);
    if (type == 1) {
        CHECK(!index && !language && length == 18);
        data[0] = 18;
        data[1] = 1;
        data[16] = usbSerial ? 2 : 0;
    } else {
        CHECK(type == 3 && length >= 4);
        data[0] = 4;
        data[1] = 3;
        if (!index) {
            CHECK(!language);
            data[2] = 9;
            data[3] = 4;
        } else {
            CHECK(index == 2 && language == 0x409);
            data[2] = usbSerial;
        }
    }
    *actual = data[0];
    return 0;
}

static int UC_CALL control(ULONG id, UCHAR type, UCHAR request, USHORT value, USHORT index,
                            void *buffer, USHORT length, ULONG timeout, ULONG *actual)
{
    CHECK(id == usbAttachment && type == 0x80 && request == 6 && timeout != 0);
    return serialDescriptor(value >> 8, (UCHAR)value, index, buffer, length, actual);
}

static int UC_CALL functionDescriptor(const UC_FUNCTION_TOKEN *token, UCHAR type, UCHAR index,
                                       USHORT language, void *buffer, ULONG length, ULONG *actual)
{
    CHECK(token->Attachment == usbAttachment);
    return serialDescriptor(type, index, language, buffer, length, actual);
}

static const WINUSB_DEV_IF usbInterface = {
    .Control = control, .GetFunctionDescriptor = functionDescriptor
};
const WINUSB_DEV_IF *WhUsbInterface = &usbInterface;

BOOLEAN WhUsbAcquire(WH_USBDEV *usb, BOOLEAN function)
{
    (void)function;
    CHECK(!usb && !usbCalls);
    ++usbCalls;
    return TRUE;
}

void WhUsbRelease(BOOLEAN function)
{
    (void)function;
    CHECK(usbCalls == 1);
    --usbCalls;
}

#ifndef WK_NETCFG_NDIS_TEST
#include "../ndis/ndispure.h"
typedef ULONG WKN_STATUS;
/* The driver record as far as NdisOpenConfiguration reads it (record 0117). */
typedef struct { const void *RouteA; } WKN_DRIVER;
typedef struct { PDEVICE_OBJECT Pdo; WKN_DRIVER *Driver; } WKN_ADAPTER;

#define NDISAPI
#define TAG 0
#define ExFreePool free

static void zero(void *p, size_t size)
{
    memset(p, 0, size);
}

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, SIZE_T size, ULONG tag)
{
    CHECK(pool == NonPagedPool && tag == TAG);
    return malloc(size);
}

static WKN_ADAPTER *enterMiniport(void *context)
{
    return context;
}

static void exitMiniport(WKN_ADAPTER *adapter)
{
    CHECK(adapter->Pdo == current->Pdo);
}

NTSTATUS IoOpenDeviceRegistryKey(PDEVICE_OBJECT pdo, ULONG which, ACCESS_MASK access, PHANDLE key)
{
    CHECK(which == PLUGPLAY_REGKEY_DRIVER);
    return WhOpenDeviceKey(pdo, FALSE, access, key);
}
#endif

#include "hpnp_netcfg_under_test.h"

static void prepare(WH_NODE *node, WH_PDO *pdo, PDEVICE_OBJECT device, ULONG index)
{
    memset(node, 0, sizeof(*node));
    pdo->Node = node;
    pdo->InstanceId[0] = (WCHAR)('0' + index);
    node->Number = index;
    node->Pdo = device;
    node->Function = &driver;
    current = node;
}

#ifndef WK_NETCFG_NDIS_TEST
static void pci(WH_NODE *node, PDEVICE_OBJECT device, ULONG slot, ULONG index)
{
    WH_PDO pdo = {0};
    pdo.Bus = 2;
    pdo.Slot = slot;
    WhWcsCopy(pdo.HardwareIds, L"PCI\\VEN_10EC&DEV_8139", 128);
    prepare(node, &pdo, device, index);
    WhNodeFromPdo(&pdo, NULL);
}

#endif

static void usb(WH_NODE *node, PDEVICE_OBJECT device, ULONG attachment, UCHAR serial, ULONG index, int interface)
{
    WH_PDO pdo = {0};
    UC_FUNCTION_INFO info = {0};
    WCHAR key[160];
    pdo.UsbId = info.Device.Id = usbAttachment = attachment;
    info.Device.Vid = 0x0bda;
    info.Device.Pid = 0x8157;
    info.Token.Attachment = attachment;
    info.Iad.FirstInterface = (UCHAR)interface;
    usbSerial = serial;
    WhWcsCopy(pdo.HardwareIds, L"USB\\VID_0BDA&PID_8157", 128);
    prepare(node, &pdo, device, index);
    winUsbKey(key, &info.Device, interface < 0 ? NULL : &info);
    WhNodeFromPdo(&pdo, key);
}

static void apply(WH_DRIVER *d, WH_NODE *node)
{
    WhApplyAddReg(d, node, node->DeviceId);
    balanced();
    CHECK(writes == logs);
}

static int guidFormat(const ENTRY *entry)
{
    unsigned i;
    const WCHAR *text = entry->value;
    if (entry->type != REG_SZ || entry->bytes != 39 * sizeof(WCHAR) ||
        text[0] != '{' || text[37] != '}' || text[38]) return 0;
    for (i = 1; i < 37; ++i) {
        WCHAR ch = text[i];
        if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (ch != '-') return 0;
        } else if (!(ch >= '0' && ch <= '9') && !(ch >= 'A' && ch <= 'F')) return 0;
    }
    return 1;
}

#ifdef WK_NETCFG_NDIS_TEST
void kern_host_netcfg(PDEVICE_OBJECT device, WCHAR expected[39])
{
    WH_NODE node;
    ENTRY *entry;
    ULONG bytes = 39 * sizeof(WCHAR), type;
    WCHAR value[39];

    memset(entries, 0, sizeof(entries));
    infClass = L"Net";
    usb(&node, device, 41, 'A', 0, -1);
    CHECK(node.KeyPath[0]);
    CHECK(!kern_reg_get(device, "NetCfgInstanceId", &type, value, &bytes));
    apply(&driver, &node);
    entry = findEntry(node.KeyPath, 0);
    CHECK(entry && guidFormat(entry));
    memcpy(expected, entry->value, sizeof(value));
    CHECK(kern_reg_get(device, "NetCfgInstanceId", &type, value, &bytes));
    CHECK(type == REG_SZ && bytes == sizeof(value) && !memcmp(value, expected, sizeof(value)));
}
#else
static ENTRY *installed(WH_NODE *node)
{
    ENTRY *entry = findEntry(node->KeyPath, 0);
    CHECK(entry && guidFormat(entry));
    return entry;
}

static void testPci(void)
{
    WH_NODE node;
    ENTRY *a, *b;
    WCHAR first[39];
    int before;

    infGuid = L"{4d36e972-e325-11ce-bfc1-08002be10318}";
    pci(&node, NULL, 3, 0);
    apply(&driver, &node);
    a = installed(&node);
    memcpy(first, a->value, sizeof(first));
    pci(&node, NULL, 4, 1);
    apply(&driver, &node);
    b = installed(&node);
    CHECK(a != b && memcmp(a->value, b->value, sizeof(first)));

    before = writes;
    pci(&node, NULL, 4, 0);
    apply(&driver, &node);
    CHECK(installed(&node) == b);
    pci(&node, NULL, 3, 1);
    apply(&driver, &node);
    CHECK(installed(&node) == a && writes == before);

    a->bytes = 0;
    apply(&driver, &node);
    CHECK(writes == before + 1 && !memcmp(a->value, first, sizeof(first)));
    infGuid = NULL;
}

static void testUsb(void)
{
    WH_NODE node;
    ENTRY *a, *b;
    WCHAR first[39];
    int before;
    DEVICE_OBJECT device = {0};
    WKN_DRIVER ndisDriver = { NULL };
    WKN_ADAPTER adapter = { &device, &ndisDriver };
    WKN_STATUS status;
    PVOID config;

    infClass = L"nEt";
    usb(&node, NULL, 81, 'A', 0, -1);
    apply(&driver, &node);
    a = installed(&node);
    usb(&node, NULL, 82, 'a', 1, -1);
    apply(&driver, &node);
    b = installed(&node);
    CHECK(a != b && !equal(a->value, b->value));

    before = writes;
    usb(&node, NULL, 83, 'a', 2, -1);
    apply(&driver, &node);
    CHECK(installed(&node) == b);
    usb(&node, NULL, 84, 'A', 3, -1);
    apply(&driver, &node);
    CHECK(installed(&node) == a && writes == before);

    memcpy(first, a->value, sizeof(first));
    a->bytes = 0;
    apply(&driver, &node);
    CHECK(writes == before + 1 && !memcmp(a->value, first, sizeof(first)));
    before = writes;

    usb(&node, NULL, 85, 'A', 4, 0);
    apply(&driver, &node);
    a = installed(&node);
    usb(&node, NULL, 85, 'A', 5, 1);
    apply(&driver, &node);
    b = installed(&node);
    CHECK(a != b && !equal(a->value, b->value));
    usb(&node, &device, 86, 0, 6, -1);
    apply(&driver, &node);
    CHECK(equal(node.KeyPath, L"6") && equal(node.KeyPath, node.InstanceId));
    CHECK(!findEntry(node.KeyPath, 0) && writes == before + 2);
    NdisOpenConfiguration(&status, &config, &adapter);
    CHECK(status == WKN_SUCCESS && config);
    a = findEntry(node.KeyPath, 0);
    CHECK(a && !a->bytes && ((KEY *)((CONFIG *)config)->Key)->entry == a);
    NdisCloseConfiguration(config);
    balanced();
    infClass = NULL;
}

static void testRegistry(void)
{
    static const WCHAR configured[] = L"{12345678-1234-1234-1234-123456789abc}";
    static const enum KeyKind failures[] = {Root, Drivers, Service, AddReg, Inf, Devices, Instance};
    WH_DRIVER filter = { L"filter" };
    WH_NODE node;
    ENTRY *entry;
    unsigned i;
    int before = writes;
    int configAttempts = attempts[Devices];

    pci(&node, NULL, 5, 0);
    infClass = L"NetService";
    apply(&driver, &node);
    infClass = L"Net";
    apply(&filter, &node);
    CHECK(attempts[Devices] == configAttempts && writes == before);

    for (i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        failOpen = failures[i];
        failAt = attempts[failOpen] + (failOpen == Root ? 4 : 1);
        apply(&driver, &node);
        CHECK(attempts[failOpen] == failAt && writes == before);
    }
    failOpen = -1;
    failQuery = 1;
    configAttempts = writeAttempts;
    apply(&driver, &node);
    CHECK(writes == before && writeAttempts == configAttempts);
    failQuery = 0;
    failWrite = 1;
    apply(&driver, &node);
    CHECK(writes == before && writeAttempts == configAttempts + 1);
    failWrite = 0;

    infValue = configured;
    infHardware = 1;
    failOpen = Hardware;
    failAt = attempts[Hardware] + 1;
    apply(&driver, &node);
    CHECK(attempts[Hardware] == failAt);
    failOpen = -1;
    apply(&driver, &node);
    entry = findEntry(node.KeyPath, 0);
    CHECK(entry && entry->bytes == sizeof(configured) && entry->type == REG_SZ);
    CHECK(!memcmp(entry->value, configured, sizeof(configured)) && writes == before);
    CHECK(opens[InfDriver] && opens[InfHardware] && opens[Hardware]);

    infValue = NULL;
    infHardware = 0;
    apply(&driver, &node);
    CHECK(!memcmp(entry->value, configured, sizeof(configured)) && writes == before);
}

static void testInstanceProperty(void)
{
    static const WCHAR name[] = L"Hosted adapter";
    DEVICE_OBJECT pdo = {0};
    WH_NODE node = {0};
    ENTRY *entry;
    WCHAR out[32];
    ULONG bytes;
    node.Pdo = &pdo;
    WhWcsCopy(node.KeyPath, L"missing-for-query", 160);
    current = &node;
    queryingInstance = 1;
    CHECK(WhQueryDeviceInstanceNameProperty(&pdo, DevicePropertyFriendlyName, sizeof(out), out, &bytes)
        == STATUS_OBJECT_NAME_NOT_FOUND && !findEntry(node.KeyPath, 0));
    entry = findEntry(node.KeyPath, 1);
    memcpy(entry->value, name, sizeof(name));
    entry->bytes = sizeof(name);
    entry->type = REG_BINARY;
    CHECK(WhQueryDeviceInstanceNameProperty(&pdo, DevicePropertyFriendlyName, sizeof(out), out, &bytes)
        == STATUS_OBJECT_NAME_NOT_FOUND);
    entry->type = REG_SZ;
    CHECK(WhQueryDeviceInstanceNameProperty(&pdo, DevicePropertyFriendlyName, 0, out, &bytes)
        == STATUS_BUFFER_OVERFLOW && bytes == sizeof(name));
    CHECK(WhQueryDeviceInstanceNameProperty(&pdo, DevicePropertyFriendlyName, sizeof(out), out, &bytes)
        == STATUS_SUCCESS && bytes == sizeof(name) && !memcmp(out, name, bytes));
    queryingInstance = 0;
    current = NULL;
    balanced();
}

int main(void)
{
    testPci();
    testUsb();
    testRegistry();
    testInstanceProperty();
    printf("hpnp_netcfg_test: %d checks passed\n", checks);
    return 0;
}
#endif
