/* Host PDO creation and WINUSB device publication.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_HUSB_TEST
#include "../qa/usb_bridge_host/bridge.h"
#else
#include "host.h"
#endif
#include "husb_bridge.h"
#include "htree.h"

ULONG multiBytes(PCWSTR multi)
{
    SIZE_T n = 0;
    while (multi[n]) n += WhWcsLen(multi + n) + 1;
    return (ULONG)((n + 1) * sizeof(WCHAR));
}

/* The PDO object has a name and link before it gets a node. */
NTSTATUS WhPnpCreatePdoObject(WH_DRIVER *driver, ULONG bus, ULONG slot, ULONG function, PUCHAR config, ULONG index,
                                ULONG extra, PDEVICE_OBJECT *out)
{
    WCHAR name[32], link[32];
    UNICODE_STRING n, l;
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    NTSTATUS status;
    WhWcsCopy(name, L"\\Device\\WdmPdo", 32); WhWcsAppendDec(name, index, 32);
    WhWcsCopy(link, L"\\DosDevices\\WDMPDO", 32); WhWcsAppendDec(link, index, 32);
    RtlInitUnicodeString(&n, name);
    status = IoCreateDevice(WhHostDriver, sizeof(WH_PDO) + extra, &n, FILE_DEVICE_BUS_EXTENDER, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    WhAdoptDevice(WhBusDriver, device);
    pdo = device->DeviceExtension;
    WhZero(pdo, sizeof(*pdo));
    pdo->Tag = WH_TAG_PDO;
    pdo->Index = index;
    pdo->Bus = bus; pdo->Slot = slot; pdo->Function = function;
    pdo->Driver = driver;
    pdo->Self = device;
    pdo->Power = PowerDeviceD0;
    WhWcsCopy(pdo->Name, name, 32);
    WhWcsCopy(pdo->Link, link, 32);
    WhWcsCopy(pdo->InstanceId, L"", 16); WhWcsAppendDec(pdo->InstanceId, index, 16);
    if (config) WhPnpInitPciPdo(pdo, config);
    device->Flags |= DO_POWER_PAGABLE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    RtlInitUnicodeString(&l, link);
    IoCreateSymbolicLink(&l, &n);
    *out = device;
    return STATUS_SUCCESS;
}

/* A node is listed before it has its key, and a driver's thread may read the
 * key while the PnP thread writes it. The first character goes in last, so a
 * reader that finds one finds the whole key (publishedKey, hpnp.c). Every
 * store is volatile, so the compiler keeps them all and their order, and x86
 * shows them to other processors in that order. A key is written once and
 * stays until the node is freed (record 0189). */
void WhNodePublishKey(WH_NODE *n, PCWSTR key)
{
    volatile WCHAR *to = n->KeyPath;
    ULONG length = (ULONG)WhWcsLen(key), i;
    if (length > sizeof(n->KeyPath) / sizeof(WCHAR) - 1) length = sizeof(n->KeyPath) / sizeof(WCHAR) - 1;
    if (!length) return;
    to[length] = 0;
    for (i = 1; i < length; ++i) to[i] = key[i];
    to[0] = key[0];
}

/* The registry uses the PCI location even when the PDO's object number changes. */
void WhNodeFromPdo(WH_PDO *pdo, PCWSTR usbKey)
{
    WH_NODE *n = pdo->Node;
    WCHAR key[160];
    WhWcsCopy(n->DeviceId, pdo->HardwareIds, 128);
    WhCopy(n->HardwareIds, pdo->HardwareIds, multiBytes(pdo->HardwareIds));
    WhCopy(n->CompatibleIds, pdo->CompatibleIds, multiBytes(pdo->CompatibleIds));
    WhWcsCopy(n->InstanceId, pdo->InstanceId, 64);
    WhWcsCopy(n->Location, pdo->Location, 64);
    WhWcsCopy(n->Description, WhPdoIsUsb(pdo) ? L"USB device" : L"PCI device", 64);
    n->AttachmentKey = usbKey && !usbKey[0];
    if (usbKey) {
        WhWcsCopy(key, n->AttachmentKey ? pdo->InstanceId : usbKey, 160);
    } else {
        WhPubKeyName(pdo->Bus, pdo->Slot, pdo->Function, (WH_WCHAR *)key, 160);
    }
    WhNodePublishKey(n, key);
}

static NTSTATUS startStack(WH_PDO *pdo)
{
    WH_NODE *n = pdo->Node;
    NTSTATUS status;
    WhNodeChooseDrivers(n);
    if (pdo->Driver && n->Function && n->Function != pdo->Driver)
        WhLog("host: node %u: %S ranks before %S for %S\n", n->Number, n->Function->Service, pdo->Driver->Service, n->DeviceId);
    status = WhNodeStart(n, pdo->Raw, pdo->Translated);
    if (NT_SUCCESS(status)) WhPnpSetStarted(pdo, TRUE);
    return status;
}

/* USB arrivals have their own instances outside the PCI table. The PnP
 * lock serializes both hosted-controller and WINUSB arrivals. */
NTSTATUS WhPnpCreateUsbPdo(WH_DRIVER *driver, ULONG extra, PDEVICE_OBJECT *out)
{
    static ULONG nextUsbPdo = WH_MAX_PDOS;
    return WhPnpCreatePdoObject(driver, 0, 0, 0, NULL, nextUsbPdo++, extra, out);
}

/* USB 2.0 sections 9.4.3, 9.6.1 and 9.6.7: string zero supplies a
 * language ID, and iSerialNumber selects the UTF-16LE string. */
static int usbIdentityDescriptor(const UC_DEVINFO *info, const UC_FUNCTION_INFO *function, UCHAR type,
                                  UCHAR index, USHORT language, UCHAR *data, USHORT length, ULONG *actual)
{
    *actual = 0;
    if (function)
        return WhUsbInterface->GetFunctionDescriptor(&function->Token, type, index, language, data, length, actual);
    return WhUsbInterface->Control(info->Id, 0x80, 6, (USHORT)(type << 8 | index),
                                   language, data, length, 1000, actual);
}

/* Scope the exact serial bytes by VID/PID and by the first interface of
 * a function. Only the digest enters the case-insensitive registry key. */
static void usbSerialKey(PWCHAR key, const UC_DEVINFO *info, const UC_FUNCTION_INFO *function,
                         const UCHAR *serial, ULONG bytes)
{
    const ULONGLONG prime = ((ULONGLONG)0x100UL << 32) | 0x1b3UL;
    ULONGLONG hash = ((ULONGLONG)0xcbf29ce4UL << 32) | 0x84222325UL;
    ULONG i;
    for (i = 0; i < bytes; ++i) hash = (hash ^ serial[i]) * prime;
    WhWcsCopy(key, L"Usb.Serial.", 160);
    WhWcsAppendHex(key, info->Vid, 4, 160);
    WhWcsAppendHex(key, info->Pid, 4, 160);
    WhWcsAppend(key, L".", 160);
    WhWcsAppendHex(key, (ULONG)(hash >> 32), 8, 160);
    WhWcsAppendHex(key, (ULONG)hash, 8, 160);
    if (function) {
        WhWcsAppend(key, L".", 160);
        WhWcsAppendHex(key, function->Iad.FirstInterface, 2, 160);
    }
}

static void winUsbKey(PWCHAR key, const UC_DEVINFO *info, const UC_FUNCTION_INFO *function)
{
    UCHAR data[254], serial;
    ULONG actual;
    USHORT language;
    key[0] = 0;
    if (!WhUsbAcquire(NULL, (BOOLEAN)(function != NULL))) return;
    if (usbIdentityDescriptor(info, function, 1, 0, 0, data, 18, &actual) || actual != 18 ||
        data[0] != 18 || data[1] != 1 || !data[16]) goto done;
    serial = data[16];
    if (usbIdentityDescriptor(info, function, 3, 0, 0, data, sizeof(data), &actual) ||
        actual < 4 || actual > sizeof(data) || data[0] < 4 || data[0] > actual || data[1] != 3 || (data[0] & 1)) goto done;
    language = (USHORT)(data[2] | data[3] << 8);
    if (usbIdentityDescriptor(info, function, 3, serial, language, data, sizeof(data), &actual) ||
        actual < 4 || actual > sizeof(data) || data[0] < 4 || data[0] > actual ||
        data[1] != 3 || (data[0] & 1)) goto done;
    usbSerialKey(key, info, function, data + 2, data[0] - 2);
done:
    /* The client attachment token has no mapping to the topology IOCTL's
     * device indices. Without a serial there is no safe persistent key. */
    WhUsbRelease((BOOLEAN)(function != NULL));
}

/* The WINUSB worker publishes whole-device and function PDOs. Their URBs
 * go to WhUsbInternalControl, and they have no PCI resources. */
static NTSTATUS startUsbPdo(WH_DRIVER *driver, const UC_DEVINFO *info, ULONG generation,
                            const UC_FUNCTION_INFO *function)
{
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    WH_USBDEV *usb;
    NTSTATUS status;
    WCHAR key[160];
    winUsbKey(key, info, function);
    WhPnpLock();
    __try {
        do {
            status = WhPnpCreateUsbPdo(driver, sizeof(*usb), &device);
            if (!NT_SUCCESS(status)) break;
            pdo = device->DeviceExtension;
            usb = (WH_USBDEV *)(pdo + 1);
            WhZero(usb, sizeof(*usb));
            pdo->UsbId = info->Id;
            pdo->Usb = usb;
            usb->Id = info->Id;
            usb->Speed = info->Speed;
            usb->Pdo = pdo;
            /* NT 3.1 rejects a level-zero mutex on the first control or retire wait. */
            KeInitializeEvent(&usb->Control, SynchronizationEvent, TRUE);
            KeInitializeSpinLock(&usb->PipeLock);
            if (function) WhUsbInitFunction(usb, function);
            pdo->Interface = PNPBus;
            pdo->Legacy = FALSE;
            WhUsbBuildIds(info, function ? &function->Iad : NULL, pdo->HardwareIds, pdo->CompatibleIds);
            WhWcsCopy(pdo->Location, L"WINUSB device ", 64);
            WhWcsAppendDec(pdo->Location, info->Id, 64);
            pdo->Node = WhNodeCreate(NULL, device, pdo);
            if (!pdo->Node) {
                WhUsbRetire(pdo);
                status = STATUS_INSUFFICIENT_RESOURCES;
                break;
            }
            if (!WhUsbPublish(pdo, generation)) {
                WhNodeDepart(pdo->Node);
                status = STATUS_DEVICE_NOT_CONNECTED;
                break;
            }
            WhNodeFromPdo(pdo, key);
            status = startStack(pdo);
            if (function) WhLog("host: WINUSB function %S on device %u -> %x\n", pdo->HardwareIds, info->Id, status);
            else WhLog("host: %S on USB device %u (%04x:%04x) -> %x\n",
                       driver->Service, info->Id, info->Vid, info->Pid, status);
            WhPnpRun();
            /* A function remains enumerable even if it has no installed driver. */
            if (function) status = STATUS_SUCCESS;
        } while (0);
    } __finally {
        WhPnpUnlock();
    }
    return status;
}

NTSTATUS WhPnpStartUsb(WH_DRIVER *driver, ULONG usbId, USHORT vid, USHORT pid, USHORT rev, UCHAR cls, UCHAR sub,
                       UCHAR proto, UCHAR speed, ULONG generation)
{
    UC_DEVINFO info;
    WhZero(&info, sizeof(info));
    info.Id = usbId;
    info.Vid = vid; info.Pid = pid; info.BcdDevice = rev;
    info.Class = cls; info.SubClass = sub; info.Protocol = proto; info.Speed = speed;
    return startUsbPdo(driver, &info, generation, NULL);
}

NTSTATUS WhPnpStartUsbFunction(const UC_FUNCTION_INFO *info)
{
    return startUsbPdo(NULL, &info->Device, 0, info);
}
