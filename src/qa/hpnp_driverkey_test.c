/* The driver key name the NT host answers is the key it opens for the device.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTAPI
#define VOID void
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(status) ((status) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_OBJECT_NAME_NOT_FOUND (-1)
#define STATUS_INVALID_DEVICE_REQUEST (-2)
#define STATUS_BUFFER_TOO_SMALL (-3)
#define STATUS_INVALID_PARAMETER_2 (-4)
#define KEY_ALL_ACCESS 1
#define PCIBus 5
#define CHECK(c) do { if (!(c)) { puts(#c); exit(1); } } while (0)

typedef unsigned char BOOLEAN, UCHAR, *PUCHAR;
typedef unsigned short WCHAR;
typedef unsigned int ULONG, *PULONG;
typedef ULONG ACCESS_MASK;
typedef int NTSTATUS;
typedef void *PVOID, *HANDLE, **PHANDLE, *PDEVICE_OBJECT;
typedef size_t SIZE_T;
typedef WCHAR *PWCHAR;
typedef const WCHAR *PCWSTR;
typedef struct { PWCHAR Buffer; } UNICODE_STRING;
typedef struct { ULONG Data1; unsigned short Data2, Data3; UCHAR Data4[8]; } GUID;
typedef enum {
    DevicePropertyDeviceDescription, DevicePropertyHardwareID, DevicePropertyCompatibleIDs,
    DevicePropertyBootConfiguration, DevicePropertyBootConfigurationTranslated, DevicePropertyClassName,
    DevicePropertyClassGuid, DevicePropertyDriverKeyName, DevicePropertyManufacturer,
    DevicePropertyFriendlyName, DevicePropertyLocationInformation, DevicePropertyPhysicalDeviceObjectName,
    DevicePropertyBusTypeGuid, DevicePropertyLegacyBusType, DevicePropertyBusNumber,
    DevicePropertyEnumeratorName, DevicePropertyAddress, DevicePropertyUINumber,
    DevicePropertyInstallState, DevicePropertyRemovalPolicy
} DEVICE_REGISTRY_PROPERTY;
typedef struct WH_NODE WH_NODE;
typedef struct {
    ULONG Bus, Slot, Function, ResourceBytes, UsbId;
    PVOID Raw, Translated, UsbFunction;
    WCHAR HardwareIds[256], CompatibleIds[128], InstanceId[16], Location[64], Name[32];
    WH_NODE *Node;
} WH_PDO;
struct WH_NODE {
    WH_NODE *Parent;
    WH_PDO *HostPdo;
    PVOID Function;
    BOOLEAN AttachmentKey, HaveCaps, HaveBusInfo;
    struct { ULONG Address, UINumber; BOOLEAN Removable, SurpriseRemovalOK, UniqueID; } Caps;
    GUID BusType;
    ULONG LegacyBus, BusNumber;
    WCHAR DeviceId[128], HardwareIds[512], CompatibleIds[256], InstanceId[64], Description[64];
    WCHAR Location[64], Name[48], KeyPath[160];
};

#include "host/htree.h"

static const GUID busTypePci = { 1, 2, 3, { 0 } };
static UNICODE_STRING WhHostRegistryPath;
static WH_NODE *current;
static int lookups, releases;
static char opened[256];               /* the path of the keys opened, joined by backslashes */
static WCHAR last[160];                /* the last key's name as it was given */

static WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device) { if (device) ++lookups; return device ? current : NULL; }
static void WhNodeRelease(WH_NODE *n) { if (n) ++releases; }
static int WhPdoIsUsb(WH_PDO *pdo) { return pdo->UsbId != 0 || pdo->UsbFunction != NULL; }
static void WhCopy(void *out, const void *in, SIZE_T bytes) { memcpy(out, in, bytes); }
static SIZE_T WhWcsLen(PCWSTR text)
{
    SIZE_T n = 0;
    while (text[n]) ++n;
    return n;
}
static void WhWcsCopy(PWCHAR out, PCWSTR in, SIZE_T capacity)
{
    SIZE_T n = WhWcsLen(in);
    if (n >= capacity) n = capacity - 1;
    memcpy(out, in, n * sizeof(WCHAR));
    out[n] = 0;
}
static void WhWcsAppend(PWCHAR out, PCWSTR in, SIZE_T capacity)
{
    SIZE_T n = WhWcsLen(out);
    WhWcsCopy(out + n, in, capacity - n);
}
static void WhWcsAppendHex(PWCHAR out, ULONG number, int digits, SIZE_T capacity)
{
    WCHAR text[9];
    text[digits] = 0;
    for (; digits; number >>= 4) text[--digits] = L"0123456789ABCDEF"[number & 15];
    WhWcsAppend(out, text, capacity);
}
static NTSTATUS classProperty(WH_NODE *n, BOOLEAN guid, ULONG length, PVOID buffer, PULONG result)
{
    (void)n; (void)guid; (void)length; (void)buffer; (void)result;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}
static NTSTATUS WhOpenKeyAccess(PHANDLE key, HANDLE root, PCWSTR name, BOOLEAN create, ACCESS_MASK access)
{
    SIZE_T at, i;
    (void)create; (void)access;
    CHECK(WhWcsLen(name) < 160);
    memcpy(last, name, (WhWcsLen(name) + 1) * sizeof(WCHAR));
    if (!root) opened[0] = 0;
    at = strlen(opened);
    if (at) opened[at++] = '\\';
    for (i = 0; name[i]; ++i) opened[at++] = (char)name[i];
    opened[at] = 0;
    *key = opened;
    return STATUS_SUCCESS;
}
static NTSTATUS WhOpenKey(PHANDLE key, HANDLE root, PCWSTR name, BOOLEAN create)
{
    return WhOpenKeyAccess(key, root, name, create, KEY_ALL_ACCESS);
}
static void ZwClose(HANDLE key) { (void)key; }

static void window(void);
/* Another holder of the same key: hbus_childkey_test. */
static void ownKey(WH_NODE *n, PWCHAR key, ULONG capacity) { (void)n; (void)key; (void)capacity; }
#include "hpnp_driverkey_under_test.h"

/* The property equals `want`, and `want` is the key opened under Devices. */
static void holds(const char *want)
{
    WCHAR text[160];
    char name[160], path[256];
    ULONG bytes = 0, need = (ULONG)(strlen(want) + 1) * sizeof(WCHAR), i;
    HANDLE key;
    int device;
    memset(text, 0x55, sizeof(text));
    CHECK(WhIoGetDeviceProperty(&device, DevicePropertyDriverKeyName, sizeof(text), text, &bytes) == STATUS_SUCCESS);
    for (i = 0; i < 159 && text[i]; ++i) name[i] = (char)text[i];
    CHECK(!text[i]);                   /* the answer's own terminator */
    name[i] = 0;
    if (strcmp(name, want)) { printf("driver key name %s, not %s\n", name, want); exit(1); }
    CHECK(bytes == need);
    CHECK(WhIoGetDeviceProperty(&device, DevicePropertyDriverKeyName, need - 1, text, &bytes) == STATUS_BUFFER_TOO_SMALL &&
          bytes == need);
    CHECK(deviceKeyOf(current, FALSE, KEY_ALL_ACCESS, &key) == STATUS_SUCCESS);
    sprintf(path, "WDMHOST\\Devices\\%s", want);
    if (strcmp(opened, path)) { printf("opened key %s, not %s\n", opened, path); exit(1); }
}

/* No key yet: the name and the key are refused alike, and no key is opened. */
static void refused(void)
{
    WCHAR text[160];
    ULONG bytes = 7;
    HANDLE key;
    int device;
    CHECK(WhIoGetDeviceProperty(&device, DevicePropertyDriverKeyName, sizeof(text), text, &bytes) ==
          STATUS_INVALID_DEVICE_REQUEST);
    CHECK(!bytes);
    opened[0] = 0;
    CHECK(deviceKeyOf(current, FALSE, KEY_ALL_ACCESS, &key) == STATUS_INVALID_DEVICE_REQUEST && !opened[0]);
}

/* Another thread's query, made after each character WhNodePublishKey stores
 * (the test's script puts the call there): no key, or the whole one. */
static char want[160];
static int refusals;
static void window(void)
{
    if (!want[0]) return;
    if (current->KeyPath[0]) holds(want);
    else { refused(); ++refusals; }
}

static WH_PDO pdo;
static WH_NODE node, parent;

static void fresh(PCWSTR instance)
{
    memset(&pdo, 0, sizeof(pdo));
    memset(&node, 0, sizeof(node));
    pdo.Node = &node;
    node.HostPdo = &pdo;
    current = &node;
    WhWcsCopy(pdo.InstanceId, instance, 16);
    WhWcsCopy(pdo.HardwareIds, L"PCI\\VEN_8086&DEV_293A", 256);
}

int main(void)
{
    static WCHAR service[] = L"WDMHOST";
    WCHAR cut[160], text[160];
    char hash[16];
    ULONG bytes;
    HANDLE key;
    int device, i;
    WhHostRegistryPath.Buffer = service;

    /* A PCI function: its key is its location, whatever its object number. */
    fresh(L"3");
    pdo.Slot = 29; pdo.Function = 7;
    refused();
    strcpy(want, "Pci.0.29.7");
    refusals = 0;
    WhNodeFromPdo(&pdo, NULL);
    CHECK(node.InstanceId[0] == '3' && !node.InstanceId[1]);   /* the instance ID stays the object's number */
    CHECK(refusals == (int)strlen(want));     /* its terminator and all characters but the first */
    holds(want);
    fresh(L"0");
    pdo.Slot = 29; pdo.Function = 7;
    strcpy(want, "Pci.0.29.7");
    refusals = 0;
    WhNodeFromPdo(&pdo, NULL);
    CHECK(refusals == (int)strlen(want));     /* its terminator and all characters but the first */
    holds(want);
    fresh(L"12");
    pdo.Bus = 255; pdo.Slot = 31; pdo.Function = 7;
    strcpy(want, "Pci.255.31.7");
    refusals = 0;
    WhNodeFromPdo(&pdo, NULL);
    CHECK(refusals == (int)strlen(want));     /* its terminator and all characters but the first */
    holds(want);

    /* A function a bridge's filter published: both names are the location. */
    fresh(L"Pci.3.0.0");
    pdo.Bus = 3;
    strcpy(want, "Pci.3.0.0");
    refusals = 0;
    WhNodeFromPdo(&pdo, NULL);
    CHECK(refusals == (int)strlen(want));     /* its terminator and all characters but the first */
    holds(want);

    /* A WINUSB device: the serial's key, or without one the attachment's number. */
    fresh(L"64");
    pdo.UsbId = 9;
    strcpy(want, "Usb.Serial.06270001.0123456789ABCDEF");
    refusals = 0;
    WhNodeFromPdo(&pdo, L"Usb.Serial.06270001.0123456789ABCDEF");
    CHECK(!node.AttachmentKey);
    CHECK(refusals == (int)strlen(want));     /* its terminator and all characters but the first */
    holds(want);
    fresh(L"65");
    pdo.UsbId = 9;
    strcpy(want, "65");
    refusals = 0;
    WhNodeFromPdo(&pdo, L"");
    CHECK(node.AttachmentKey);
    CHECK(refusals == (int)strlen(want));     /* its terminator and all characters but the first */
    holds(want);

    /* A child of a hosted bus driver, under a controller at 0:29.7: refused
     * while the host still asks it for its IDs, then its own key, qualified by
     * its parent's unless its instance ID is unique. */
    fresh(L"3");
    pdo.Slot = 29; pdo.Function = 7;
    strcpy(want, "Pci.0.29.7");
    WhNodeFromPdo(&pdo, NULL);
    parent = node;
    memset(&node, 0, sizeof(node));
    node.Parent = &parent;
    WhWcsCopy(node.DeviceId, L"USB\\RDCUEHCI_ROOT_HUB", 128);
    WhWcsCopy(node.InstanceId, L"0", 64);
    refused();
    sprintf(want, "USB#RDCUEHCI_ROOT_HUB#%08X&0", (unsigned)WhKeyHash((const WH_WCHAR *)parent.KeyPath));
    childKey(&node);
    holds(want);
    memset(node.KeyPath, 0, sizeof(node.KeyPath));
    node.HaveCaps = node.Caps.UniqueID = TRUE;
    strcpy(want, "USB#RDCUEHCI_ROOT_HUB#0");
    childKey(&node);
    holds("USB#RDCUEHCI_ROOT_HUB#0");

    /* A function of a composite device, on a PDO of the host's. */
    fresh(L"02");
    pdo.UsbFunction = &pdo;
    node.Parent = &parent;
    WhWcsCopy(node.DeviceId, L"USB\\VID_0627&PID_0001&MI_02", 128);
    WhWcsCopy(node.InstanceId, L"02", 64);
    refused();
    sprintf(want, "USB#VID_0627&PID_0001&MI_02#%08X&02", (unsigned)WhKeyHash((const WH_WCHAR *)parent.KeyPath));
    childKey(&node);
    holds(want);

    /* A key cut at the buffer's end, every character kept as it was: 159 and
     * the terminator, of 127 + 1 + 9 + 63. */
    fresh(L"0");
    node.HostPdo = NULL;
    node.Parent = &parent;
    want[0] = 0;
    for (i = 0; i < 127; ++i) node.DeviceId[i] = (WCHAR)(0x2600 + i);
    node.DeviceId[3] = '\\';
    for (i = 0; i < 63; ++i) node.InstanceId[i] = (WCHAR)(0x4100 + i);
    for (i = 0; i < 127; ++i) cut[i] = (WCHAR)(i == 3 ? '#' : 0x2600 + i);
    sprintf(hash, "#%08X&", (unsigned)WhKeyHash((const WH_WCHAR *)parent.KeyPath));
    for (i = 0; i < 10; ++i) cut[127 + i] = (WCHAR)hash[i];
    for (i = 137; i < 159; ++i) cut[i] = (WCHAR)(0x4100 + i - 137);
    cut[159] = 0;
    childKey(&node);
    CHECK(WhIoGetDeviceProperty(&device, DevicePropertyDriverKeyName, sizeof(text), text, &bytes) == STATUS_SUCCESS);
    CHECK(bytes == sizeof(cut) && !memcmp(text, cut, sizeof(cut)));
    CHECK(deviceKeyOf(&node, FALSE, KEY_ALL_ACCESS, &key) == STATUS_SUCCESS && !memcmp(last, cut, sizeof(cut)));
    CHECK(releases == lookups);
    puts("hpnp_driverkey_test: PASS");
    return 0;
}
