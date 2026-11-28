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

/* The host PDO's node takes the IDs, texts and key the PDO has. */
void WhNodeFromPdo(WH_PDO *pdo)
{
    WH_NODE *n = pdo->Node;
    WhWcsCopy(n->DeviceId, pdo->HardwareIds, 128);
    WhCopy(n->HardwareIds, pdo->HardwareIds, multiBytes(pdo->HardwareIds));
    WhCopy(n->CompatibleIds, pdo->CompatibleIds, multiBytes(pdo->CompatibleIds));
    WhWcsCopy(n->InstanceId, pdo->InstanceId, 64);
    WhWcsCopy(n->Location, pdo->Location, 64);
    WhWcsCopy(n->Description, WhPdoIsUsb(pdo) ? L"USB device" : L"PCI device", 64);
    WhWcsCopy(n->KeyPath, pdo->InstanceId, 160);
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

/* The WINUSB worker publishes whole-device and function PDOs. Their URBs
 * go to WhUsbInternalControl, and they have no PCI resources. */
static NTSTATUS startUsbPdo(WH_DRIVER *driver, const UC_DEVINFO *info, ULONG generation,
                            const UC_FUNCTION_INFO *function)
{
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    WH_USBDEV *usb;
    NTSTATUS status;
    WhPnpLock();
    status = WhPnpCreateUsbPdo(driver, sizeof(*usb), &device);
    if (!NT_SUCCESS(status)) { WhPnpUnlock(); return status; }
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
        WhPnpUnlock();
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (!WhUsbPublish(pdo, generation)) {
        WhNodeDepart(pdo->Node);
        WhPnpUnlock();
        return STATUS_DEVICE_NOT_CONNECTED;
    }
    WhNodeFromPdo(pdo);
    status = startStack(pdo);
    if (function) WhLog("host: WINUSB function %S on device %u -> %x\n", pdo->HardwareIds, info->Id, status);
    else WhLog("host: %S on USB device %u (%04x:%04x) -> %x\n",
               driver->Service, info->Id, info->Vid, info->Pid, status);
    WhPnpRun();
    WhPnpUnlock();
    /* A function remains enumerable even if it has no installed driver. */
    return function ? STATUS_SUCCESS : status;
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
