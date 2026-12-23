/* Class control and isochronous IN through the hosted NT USB PDO.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "usb_bridge_host/bridge.h"
#include "../host/husb_bridge.h"
#include <usb.h>
#include <usbioctl.h>
#include "kern.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define ISO_ERROR ((USBD_STATUS)0xc0030000)
extern unsigned AvsReferences, AvsIrps, AvsFailIrpAt;
static WH_USBDEV usb;
static WH_PDO pdo;
static PIRP activeIrp;
static UC_XFER *active, *secondActive;
static UC_ISO_PACKET *packets, *secondPackets;
static UC_FUNCTION_ISO *functionSchedule;
static const UC_CLIENT *client;
static UC_DEVINFO arrivalInfo = {.Id = 81, .Vid = 0x1234, .Pid = 0x5678};
static unsigned arrivalMode, descriptorReads, starts, departures, retired, linkDeletes;
static PDEVICE_OBJECT hcController, hcDeletePending;
static unsigned hcRefused;
static WH_PDO *arrivingPdo, *functionPdos[2];
static unsigned functionStarts, functionDepartures, pnpRuns, linksCreated;
static BOOLEAN failAudio, failVideoStart, withdrawVideo, pnpLocked;
static PDEVICE_OBJECT discardedDevice;
static KEVENT providerReleased;
static BOOLEAN holdProviderCall, providerInCall;
static const UC_FUNCTION_CLIENT *functionClient;
static WH_NODE node, functionNodes[2], compositeNodes[4], compositeParent;
static unsigned compositeCount, compositeRetired;
static char compositeHeader[160];
static WCHAR hardwareIds[] = L"USB\\VID_1234&PID_5678\0";
static WH_DRIVER driver = {.HardwareIds = hardwareIds, .Service = L"usb", .CanAdd = TRUE};
WH_DRIVER *WhDrivers = &driver;
static DRIVER_OBJECT hostDriver, busDriver;
PDRIVER_OBJECT WhHostDriver = &hostDriver, WhBusDriver = &busDriver;

static WINUSB_DEV_EXT providerExtension = {.Magic = WINUSB_DEV_EXT_MAGIC};
static DEVICE_OBJECT providerDevice = {.DeviceExtension = &providerExtension};
static FILE_OBJECT providerFile;

void WhUsbRefreshMatches(void);

NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK access,
                                  PFILE_OBJECT *file, PDEVICE_OBJECT *device)
{
    static const WCHAR providerName[] = L"\\Device\\WinUsbDev";
    assert(name->Length == sizeof(providerName) - sizeof(WCHAR));
    assert(!memcmp(name->Buffer, providerName, name->Length) && access == FILE_READ_DATA);
    if (!providerExtension.If) return STATUS_OBJECT_NAME_NOT_FOUND;
    *file = &providerFile;
    *device = &providerDevice;
    return ObReferenceObjectByPointer(*file, 0, NULL, KernelMode);
}

static BOOLEAN startBridge(const WINUSB_DEV_IF *table)
{
    providerExtension.If = table;
    WhUsbBridgeInit();
    return NT_SUCCESS(WhUsbBridgeStart());
}

ULONG WhWcsLen(PCWSTR text)
{
    PCWSTR end = text;
    while (*end) ++end;
    return (ULONG)(end - text);
}

void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity)
{
    while (capacity > 1 && *from) { *to++ = *from++; --capacity; }
    *to = 0;
}
void WhWcsAppend(PWCHAR to, PCWSTR from, SIZE_T capacity)
{
    ULONG used = WhWcsLen(to);
    WhWcsCopy(to + used, from, capacity - used);
}
void WhWcsAppendHex(PWCHAR to, ULONG value, int digits, SIZE_T capacity)
{
    WCHAR buffer[9];
    buffer[digits] = 0;
    while (digits) { buffer[--digits] = "0123456789ABCDEF"[value & 15]; value >>= 4; }
    WhWcsAppend(to, buffer, capacity);
}
void WhWcsAppendDec(PWCHAR to, ULONG value, SIZE_T capacity)
{
    char narrow[11];
    WCHAR wide[11];
    unsigned i;
    int n = snprintf(narrow, sizeof(narrow), "%lu", (unsigned long)value);
    assert(n > 0 && n < (int)sizeof(narrow));
    for (i = 0; i <= (unsigned)n; ++i) wide[i] = (WCHAR)narrow[i];
    WhWcsAppend(to, wide, capacity);
}

static BOOLEAN filterOnly;
BOOLEAN WhDriverIsFunction(WH_DRIVER *d, PCWSTR id)
{
    assert(d == &driver && id && !K_SpinLocksHeld());
    return !filterOnly;
}

void WhLog(const char *format, ...)
{
    static const char prefix[] = "host: composite USB UVC ";
    static const char refused[] = "host: USBD_RegisterHcFilter refused";
    va_list args;
    if (!strncmp(format, refused, sizeof(refused) - 1)) ++hcRefused;
    if (strncmp(format, prefix, sizeof(prefix) - 1)) return;
    va_start(args, format);
    vsnprintf(compositeHeader, sizeof(compositeHeader), format, args);
    va_end(args);
}
void WhPnpLock(void) { assert(!pnpLocked && !K_SpinLocksHeld()); pnpLocked = TRUE; }
void WhPnpUnlock(void) { assert(pnpLocked); pnpLocked = FALSE; }
void WhPnpRun(void) { assert(pnpLocked); ++pnpRuns; }

void WhAdoptDevice(PDRIVER_OBJECT owner, PDEVICE_OBJECT device)
{
    assert((pnpLocked || device->DeviceType == FILE_DEVICE_CONTROLLER) &&
           owner == WhBusDriver && device->DriverObject == WhHostDriver);
    device->DriverObject = owner;
    if (device->DeviceType == FILE_DEVICE_CONTROLLER) {
        hcController = device;
        device->StackSize = 1;
    }
}

VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device)
{
    if (device == hcController && device->AttachedDevice) hcDeletePending = device;
    else IoDeleteDevice(device);
}

PDEVICE_OBJECT NTAPI WhIoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    PDEVICE_OBJECT below = IoAttachDeviceToDeviceStack(source, target);
    if (below) source->StackSize = below->StackSize + 1;
    return below;
}

VOID NTAPI WhIoDetachDevice(PDEVICE_OBJECT device)
{
    IoDetachDevice(device);
    if (device == hcDeletePending) {
        IoDeleteDevice(device);
        hcDeletePending = NULL;
    }
}

void WhPnpInitPciPdo(WH_PDO *unused, PUCHAR config)
{
    (void)unused;
    (void)config;
    assert(!"a USB PDO has no PCI configuration");
}

void WhPnpSetStarted(WH_PDO *p, BOOLEAN started)
{
    assert(pnpLocked && started && p->Node->State == WH_NODE_STARTED);
    p->Started = started;
}

NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING name)
{
    assert(pnpLocked && link->Length && name->Length);
    ++linksCreated;
    return STATUS_SUCCESS;
}

NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING name)
{
    assert(name && name->Length && KeGetCurrentIrql() == PASSIVE_LEVEL);
    ++linkDeletes;
    return STATUS_SUCCESS;
}

WH_NODE *WhNodeCreate(WH_NODE *parent, PDEVICE_OBJECT device, WH_PDO *p)
{
    WH_USBDEV *u = p->Usb;
    WH_NODE *n = &node;
    if (p->UsbFunction) {
        WH_NODE **link = &parent->Child;
        assert(pnpLocked && parent == &compositeParent && !u && compositeCount < 4);
        assert(device->StackSize == parent->Pdo->StackSize + 1);
        n = &compositeNodes[compositeCount++];
        memset(n, 0, sizeof(*n));
        n->Parent = parent;
        n->Pdo = device;
        n->HostPdo = p;
        while (*link) link = &(*link)->Sibling;
        *link = n;
        return n;
    }
    assert(pnpLocked && !parent && p->Self == device && device->DriverObject == WhBusDriver);
    assert(p->Tag == WH_TAG_PDO && p->Index >= WH_MAX_PDOS && p->Interface == PNPBus && !p->Legacy);
    assert(!(device->Flags & DO_DEVICE_INITIALIZING) && (device->Flags & DO_POWER_PAGABLE));
    assert(u == (WH_USBDEV *)(p + 1) && u->Pdo == p && p->UsbId == u->Id && !u->Gone && !u->Config);
    if (u->Function.Registration) {
        unsigned side = u->Function.FirstInterface != 0;
        assert(!p->Driver && u->InterfaceCount == UC_FUNCTION_INTERFACES);
        if (side && failAudio) {
            discardedDevice = device;
            return NULL;
        }
        assert(!functionPdos[side]);
        functionPdos[side] = p;
        n = &functionNodes[side];
        if (!side && withdrawVideo) functionClient->Removal(NULL, &u->Function);
    } else {
        assert(p->Driver == &driver && u->Id == arrivalInfo.Id);
        assert(!arrivingPdo);
        arrivingPdo = p;
        if (arrivalMode == 2) {
            client->Removal(client->Context, u->Id);
            arrivalMode = 0;
        }
    }
    memset(n, 0, sizeof(*n));
    n->Pdo = device;
    n->HostPdo = p;
    return n;
}

void WhNodeChooseDrivers(WH_NODE *n)
{
    const WH_PDO *p = n->HostPdo;
    const WH_USBDEV *u = p->Usb;
    assert(pnpLocked && !n->Function && !memcmp(n->DeviceId, p->HardwareIds, (WhWcsLen(p->HardwareIds) + 1) * sizeof(WCHAR)));
    assert(!memcmp(n->Description, L"USB device", sizeof(L"USB device")));
    assert(!memcmp(n->InstanceId, p->InstanceId, sizeof(p->InstanceId)));
    assert(!memcmp(n->KeyPath, L"Usb.Serial.", 11 * sizeof(WCHAR)));
    assert(!memcmp(n->Location, p->Location, sizeof(p->Location)));
    if (u->Function.Registration) {
        unsigned side = u->Function.FirstInterface != 0;
        const WCHAR *hardware = side ? L"USB\\VID_046D&PID_094C&REV_0123&MI_02\0USB\\VID_046D&PID_094C&MI_02\0" :
                                       L"USB\\VID_046D&PID_094C&REV_0123&MI_00\0USB\\VID_046D&PID_094C&MI_00\0";
        const WCHAR *compatible = side ? L"USB\\Class_01&SubClass_02&Prot_00\0USB\\Class_01&SubClass_02\0USB\\Class_01\0" :
                                         L"USB\\Class_0E&SubClass_03&Prot_00\0USB\\Class_0E&SubClass_03\0USB\\Class_0E\0";
        assert(!memcmp(n->HardwareIds, hardware, multiBytes(hardware)));
        assert(!memcmp(n->CompatibleIds, compatible, multiBytes(compatible)));
        n->Function = side ? NULL : &driver;
    } else n->Function = p->Driver;
}

NTSTATUS WhNodeStart(WH_NODE *n, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    WH_USBDEV *u = n->HostPdo->Usb;
    assert(pnpLocked && !raw && !translated && !n->HostPdo->Started);
    if (u->Function.Registration) {
        ++functionStarts;
        if (!n->Function || failVideoStart) {
            n->State = n->Function ? WH_NODE_FAILED : WH_NODE_NODRIVER;
            return STATUS_UNSUCCESSFUL;
        }
    } else {
        assert(u->Speed == arrivalInfo.Speed);
        ++starts;
        if (arrivalMode == 3) {
            client->Removal(client->Context, u->Id);
            arrivalMode = 0;
        }
    }
    n->State = WH_NODE_STARTED;
    return STATUS_SUCCESS;
}

void WhNodeDepart(WH_NODE *gone)
{
    WH_PDO *p = gone->HostPdo;
    if (gone == &compositeParent) {
        while (gone->Child) WhNodeDepart(gone->Child);
        assert(compositeRetired == compositeCount);
        IoDeleteDevice(gone->Pdo);
        return;
    }
    if (p->UsbFunction) {
        assert(pnpLocked && gone->Parent == &compositeParent && gone == compositeParent.Child);
        assert(!compositeParent.Pdo->Deleted);
        WhUsbCompositeOnline(p, FALSE);
        compositeParent.Child = gone->Sibling;
        ++compositeRetired;
        WhUsbCompositeRetire(p);
        return;
    }
    assert(pnpLocked && ((WH_USBDEV *)p->Usb)->Gone);
    if (gone != &node) {
        unsigned side = gone == &functionNodes[1];
        assert(gone == &functionNodes[side] && p == functionPdos[side]);
        assert(!functionPdos[!side] || ((WH_USBDEV *)functionPdos[!side]->Usb)->Gone);
        if (gone->DeviceId[0]) ++functionDepartures;
        else discardedDevice = p->Self;
        functionPdos[side] = NULL;
    } else {
        assert(p == arrivingPdo);
        if (gone->DeviceId[0]) ++departures;
        else ++retired;
        arrivingPdo = NULL;
    }
    WhUsbRetire(p);
}

static int registerClient(const UC_CLIENT *registered)
{
    client = registered;
    return 0;
}

static void holdProvider(void)
{
    if (!holdProviderCall) return;
    providerInCall = TRUE;
    KeWaitForSingleObject(&providerReleased, Executive, KernelMode, FALSE, NULL);
    providerInCall = FALSE;
}

static void releaseProvider(void *context)
{
    (void)context;
    assert(providerInCall);
    KeSetEvent(&providerReleased, IO_NO_INCREMENT, FALSE);
}

static int readDescriptor(ULONG id, UCHAR type, UCHAR index, PVOID buffer, ULONG length, PULONG actual)
{
    PUCHAR desc = buffer;
    assert(id == arrivalInfo.Id && type == 1 && index == 0 && length == 18);
    ++descriptorReads;
    holdProvider();
    assert(client);
    desc[2] = (UCHAR)descriptorReads;
    desc[8] = (UCHAR)arrivalInfo.Vid;
    desc[9] = (UCHAR)(arrivalInfo.Vid >> 8);
    *actual = length;
    if (arrivalMode == 1) {
        client->Removal(client->Context, id);
        arrivalInfo.Speed = UC_SPEED_HIGH;
        client->Arrival(client->Context, &arrivalInfo);
        arrivalMode = 0;
    }
    return 0;
}
static ULONG submissions, cancellations, controls, aborts, configurations, selectedValue;
static unsigned mode;
static USBD_CONFIGURATION_HANDLE selected;
static USB_ENDPOINT_DESCRIPTOR endpoint = {7, 5, 0x81, 1, 0x1380, 2};
static PURB contendingIso;

static NTSTATUS send(PIRP irp, ULONG code, PVOID argument);
static VOID expect(PIRP irp, NTSTATUS status);

static int serialDescriptor(UCHAR type, UCHAR index, USHORT language, PVOID data, ULONG length, PULONG actual)
{
    if (type == 1) {
        assert(!index && !language && length == 18);
        memset(data, 0, length);
        ((PUCHAR)data)[0] = 18;
        ((PUCHAR)data)[1] = 1;
        ((PUCHAR)data)[16] = 2;
        *actual = 18;
    } else {
        assert(type == 3 && length >= 4);
        if (!index) {
            assert(!language);
            memcpy(data, "\x04\x03\x09\x04", 4);
        } else {
            assert(index == 2 && language == 0x409);
            memcpy(data, "\x04\x03X\x00", 4);
        }
        *actual = 4;
    }
    return 0;
}

static int control(ULONG id, UCHAR type, UCHAR request, USHORT value, USHORT index, PVOID data,
                   USHORT length, ULONG timeout, PULONG actual)
{
    assert(timeout && KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    if (id == arrivalInfo.Id) {
        if (type == 0x80 && request == USB_REQUEST_GET_DESCRIPTOR)
            return serialDescriptor((UCHAR)(value >> 8), (UCHAR)value, index, data, length, actual);
        assert(type == 0x80 && request == USB_REQUEST_GET_STATUS && length == 2);
        *(PUSHORT)data = 0;
        *actual = length;
        return 0;
    }
    assert(id == usb.Id);
    ++controls;
    if (request == USB_REQUEST_GET_DESCRIPTOR) {
        assert(type == 0x80 && !index && length == 9 && (value == 0x0100 || value == 0x0200));
        ((PUCHAR)data)[0] = 9;
        ((PUCHAR)data)[1] = (UCHAR)(value >> 8);
        *actual = length;
        return 0;
    }
    if (request == USB_REQUEST_SET_CONFIGURATION) {
        assert(type == 0 && value <= 1 && !index && !length);
        ++configurations;
        if (mode == 5) return -1;
        selectedValue = value;
    } else if (request == USB_REQUEST_SET_INTERFACE) {
        assert(type == 1 && value <= 1 && index == 1 && !length);
        if (mode == 1) return -1;
    } else if (type == 2 && request == USB_REQUEST_CLEAR_FEATURE) {
        assert(type == 2 && index == 0x81 && !value && !length);
    } else if (type == 0xc0 && request == 0x5b) {
        assert(value == 0x1234 && index == 0x5678 && length == 4);
        memset(data, 0x5a, 2);
        length = 2;
    } else if (type == 0x21 && request == 0xff) {
        assert(!value && index == 1 && !length);
    } else if (type == 0x21) {
        assert(request == 1 && value == 0x0200 && index == 1 && length == 26);
        assert(((UCHAR *)data)[18] == 0x5a);
    } else {
        assert(type == 0xa1 && request == 0x81 && value == 0x0100 && index == 1 && length == 26);
        if (mode == 1) return -1;
        memset(data, 0x5a, 19);
        length = 19;
    }
    *actual = length;
    return 0;
}

static void completeIso(BOOLEAN failAll)
{
    UC_XFER *x = active;
    assert(x && !secondActive);
    active = NULL;
    packets[0].Actual = 6;
    packets[0].Status = failAll ? -1 : 0;
    packets[1].Actual = 9;
    packets[1].Status = -1;
    packets[2].Actual = 0;
    packets[2].Status = failAll ? -1 : 0;
    x->Status = 0;
    x->Complete(x);
}

static int submitIso(UC_XFER *x, UC_ISO_PACKET *list, ULONG n)
{
    assert(x->Id == usb.Id && x->Endpoint == 0x81 && x->Len == 48);
    assert(n == 3 && list[0].Offset == 4 && list[0].Length == 12 &&
           list[1].Offset == 16 && list[1].Length == 19 && list[2].Offset == 35 && list[2].Length == 13);
    ++submissions;
    if (contendingIso) {
        PURB urb = contendingIso;
        PIRP irp = K_NewIrp();
        contendingIso = NULL;
        IoSetNextIrpStackLocation(irp);
        assert(send(irp, IOCTL_INTERNAL_USB_SUBMIT_URB, urb) == STATUS_DEVICE_BUSY);
        assert(!irp->MarkedPending && urb->UrbHeader.Status == USBD_STATUS_ERROR_BUSY);
        expect(irp, STATUS_DEVICE_BUSY);
    }
    if (mode == 4) return UC_ERR_BUSY;
    if (active) {
        assert(!secondActive && KeGetCurrentIrql() == DISPATCH_LEVEL);
        secondActive = x;
        secondPackets = list;
        return 0;
    }
    active = x;
    packets = list;
    if (mode == 2) completeIso(FALSE);
    if (mode == 3) {
        K_CancelIrp(activeIrp);
        assert(!cancellations && !activeIrp->Completed);
    }
    return 0;
}

static void cancel(UC_XFER *x)
{
    assert(x == active && KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    ++cancellations;
    active = NULL;
    if (functionSchedule) {
        ULONG i;
        for (i = 0; i < functionSchedule->PacketCount; ++i)
            functionSchedule->Packets[i].Status = UC_ERR_CANCELLED;
        functionSchedule = NULL;
    }
    x->Status = UC_ERR_CANCELLED;
    x->Complete(x);
}

static int abortPipe(ULONG id, UCHAR ep)
{
    assert(id == usb.Id && ep == 0x81);
    ++aborts;
    if (active) cancel(active);
    return 0;
}

static void unregisterClient(const UC_CLIENT *registered)
{
    assert(registered == client && !functionClient && !providerInCall);
    client = NULL;
}

static int legacyGetInfo(ULONG id, UC_DEVINFO *info)
{
    (void)id; (void)info;
    return UC_ERR_NODEV;
}

static int legacyClaim(ULONG id, int claim)
{
    (void)id; (void)claim;
    return UC_ERR_NODEV;
}

static int legacyTransfer(ULONG id, UCHAR ep, void *buf, ULONG n, ULONG timeout, ULONG *actual)
{
    (void)id; (void)ep; (void)buf; (void)n; (void)timeout; (void)actual;
    return UC_ERR_NODEV;
}

static int legacySubmit(UC_XFER *x)
{
    x->Actual = x->Len;
    x->Status = 0;
    x->Complete(x);
    return 0;
}

static const WINUSB_DEV_IF bridge = {
    .Version = 4, .Size = FIELD_OFFSET(WINUSB_DEV_IF, RegisterFunctions), .Control = control,
    .Register = registerClient, .Unregister = unregisterClient, .GetInfo = legacyGetInfo,
    .GetDescriptor = readDescriptor, .Transfer = legacyTransfer, .Claim = legacyClaim,
    .Submit = legacySubmit, .SubmitIso = submitIso, .Cancel = cancel, .Abort = abortPipe
};


static NTSTATUS send(PIRP irp, ULONG code, PVOID argument)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    irp->IoStatus.Information = 123;
    s->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    s->Parameters.DeviceIoControl.IoControlCode = code;
    s->Parameters.Others.Argument1 = argument;
    return WhUsbInternalControl(&pdo, irp);
}

static PIRP submit(PURB urb, NTSTATUS expected)
{
    PIRP irp = K_NewIrp();
    NTSTATUS actual;
    IoSetNextIrpStackLocation(irp);
    activeIrp = irp;
    actual = send(irp, IOCTL_INTERNAL_USB_SUBMIT_URB, urb);
    if (actual != expected)
        fprintf(stderr, "URB %x: dispatch status %08x, expected %08x\n",
                urb->UrbHeader.Function, (unsigned)actual, (unsigned)expected);
    assert(actual == expected);
    activeIrp = NULL;
    return irp;
}

static VOID expect(PIRP irp, NTSTATUS status)
{
    assert(irp->Completed == 1 && irp->IoStatus.Status == status && !irp->IoStatus.Information);
    K_FreeIrp(irp);
}

static USBD_PIPE_HANDLE configure(void)
{
    struct {
        USB_CONFIGURATION_DESCRIPTOR config;
        USB_INTERFACE_DESCRIPTOR idle, streaming;
        USB_ENDPOINT_DESCRIPTOR endpoint;
    } wire = {{9, 2, sizeof(wire), 1, 1, 0, 0x80, 1},
              {9, 4, 1, 0, 0, 0x0e, 2, 0, 0},
              {9, 4, 1, 1, 1, 0x0e, 2, 0, 0},
              {0}};
    URB urb = {0};
    PUSBD_INTERFACE_INFORMATION info = &urb.UrbSelectConfiguration.Interface;
    USBD_CONFIGURATION_HANDLE config;
    wire.endpoint = endpoint;
    urb.UrbHeader.Length = FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface.Pipes);
    urb.UrbHeader.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    urb.UrbSelectConfiguration.ConfigurationDescriptor = &wire.config;
    info->Length = FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes);
    info->InterfaceNumber = 1;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(info->NumberOfPipes == 0 && info->Class == 0x0e);
    selected = config = urb.UrbSelectConfiguration.ConfigurationHandle;
    assert(config);
    memset(&urb, 0, sizeof(urb));
    urb.UrbHeader.Length = sizeof(urb.UrbSelectInterface);
    urb.UrbHeader.Function = URB_FUNCTION_SELECT_INTERFACE;
    urb.UrbSelectInterface.ConfigurationHandle = config;
    info = &urb.UrbSelectInterface.Interface;
    info->Length = sizeof(*info);
    info->InterfaceNumber = 1;
    info->AlternateSetting = 5;
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    assert(controls == 1);
    info->AlternateSetting = 1;
    mode = 1;
    expect(submit(&urb, STATUS_UNSUCCESSFUL), STATUS_UNSUCCESSFUL);
    assert(urb.UrbHeader.Status == USBD_STATUS_STALL_PID);
    mode = 0;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(info->NumberOfPipes == 1 && info->Pipes[0].PipeType == UsbdPipeTypeIsochronous);
    assert(info->Pipes[0].EndpointAddress == 0x81 && info->Pipes[0].MaximumPacketSize == 2688);
    return info->Pipes[0].PipeHandle;
}

static VOID descriptors(void)
{
    URB urb = {0};
    UCHAR descriptor[9];
    struct _URB_CONTROL_DESCRIPTOR_REQUEST *request = &urb.UrbControlDescriptorRequest;
    UCHAR type;
    request->Hdr.Function = URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE;
    request->Hdr.Length = sizeof(*request);
    request->TransferBuffer = descriptor;
    for (type = 1; type <= 2; ++type) {
        request->DescriptorType = type;
        request->TransferBufferLength = sizeof(descriptor);
        expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
        assert(request->TransferBufferLength == sizeof(descriptor) && descriptor[1] == type);
    }
}

static VOID rawControl(void)
{
    static const UCHAR setup[] = {0xc0, 0x5b, 0x34, 0x12, 0x78, 0x56, 4, 0};
    URB urb = {0};
    struct _URB_CONTROL_TRANSFER *request = &urb.UrbControlTransfer;
    UCHAR bytes[4] = {0};
    request->Hdr.Function = URB_FUNCTION_CONTROL_TRANSFER;
    request->Hdr.Length = sizeof(*request);
    request->TransferFlags = USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK;
    request->TransferBuffer = bytes;
    request->TransferBufferLength = sizeof(bytes);
    memcpy(request->SetupPacket, setup, sizeof(setup));
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(request->Hdr.Status == USBD_STATUS_SUCCESS && request->TransferBufferLength == 2);
    assert(bytes[0] == 0x5a && bytes[1] == 0x5a && !bytes[2] && !bytes[3]);
}

static VOID classControl(void)
{
    URB urb = {0};
    struct _URB_CONTROL_VENDOR_OR_CLASS_REQUEST *r = &urb.UrbControlVendorClassRequest;
    UCHAR bytes[26] = {0};
    KIRQL old;
    PIRP irp;
    r->Hdr.Function = URB_FUNCTION_CLASS_INTERFACE;
    r->Hdr.Length = sizeof(*r);
    r->TransferFlags = USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK;
    r->TransferBuffer = bytes;
    r->TransferBufferLength = sizeof(bytes);
    r->Request = 0x81;
    r->Value = 0x0100;
    r->Index = 1;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    irp = submit(&urb, STATUS_PENDING);
    KeLowerIrql(old);
    K_Settle();
    expect(irp, STATUS_SUCCESS);
    assert(r->TransferBufferLength == 19 && bytes[18] == 0x5a && !bytes[19]);
    r->TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    r->TransferBufferLength = sizeof(bytes);
    expect(submit(&urb, STATUS_UNSUCCESSFUL), STATUS_UNSUCCESSFUL);
    assert(r->Hdr.Status == USBD_STATUS_ERROR_SHORT_TRANSFER && r->TransferBufferLength == 19);
    mode = 1;
    r->TransferBufferLength = sizeof(bytes);
    expect(submit(&urb, STATUS_UNSUCCESSFUL), STATUS_UNSUCCESSFUL);
    assert(r->Hdr.Status == USBD_STATUS_STALL_PID && r->TransferBufferLength == 0);
    mode = 0;
    r->TransferFlags = 0;
    r->TransferBufferLength = sizeof(bytes);
    r->Request = 1;
    r->Value = 0x0200;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(r->TransferBufferLength == sizeof(bytes));
}

static VOID startIso(PURB urb, USBD_PIPE_HANDLE pipe, PVOID buffer)
{
    struct _URB_ISOCH_TRANSFER *t = &urb->UrbIsochronousTransfer;
    memset(urb, 0, sizeof(*urb));
    t->Hdr.Function = URB_FUNCTION_ISOCH_TRANSFER;
    t->Hdr.Length = FIELD_OFFSET(struct _URB_ISOCH_TRANSFER, IsoPacket[3]);
    t->PipeHandle = pipe;
    t->TransferBuffer = buffer;
    t->TransferBufferLength = 48;
    t->TransferFlags = USBD_TRANSFER_DIRECTION_IN | USBD_START_ISO_TRANSFER_ASAP;
    t->NumberOfPackets = 3;
    t->IsoPacket[0].Offset = 4;
    t->IsoPacket[1].Offset = 16;
    t->IsoPacket[2].Offset = 35;
}

static VOID isoTransfer(USBD_PIPE_HANDLE pipe)
{
    URB urb, request;
    struct _URB_ISOCH_TRANSFER *t = &urb.UrbIsochronousTransfer;
    UCHAR data[48], other[48];
    PIRP irp, second;
    KIRQL old;
    startIso(&urb, pipe, data);
    WhUsbIso = FALSE;
    expect(submit(&urb, STATUS_NOT_SUPPORTED), STATUS_NOT_SUPPORTED);
    WhUsbIso = TRUE;
    t->TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    expect(submit(&urb, STATUS_NOT_SUPPORTED), STATUS_NOT_SUPPORTED);
    assert(t->Hdr.Status == USBD_STATUS_BAD_START_FRAME);
    startIso(&urb, pipe, data);
    --t->Hdr.Length;
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    startIso(&urb, pipe, data);
    t->TransferBufferLength = 0;
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    assert(t->Hdr.Status == USBD_STATUS_INVALID_PARAMETER);
    startIso(&urb, pipe, data);
    usb.Gone = TRUE;
    expect(submit(&urb, STATUS_DEVICE_NOT_CONNECTED), STATUS_DEVICE_NOT_CONNECTED);
    assert(t->Hdr.Status == USBD_STATUS_DEV_NOT_RESPONDING);
    usb.Gone = FALSE;
    assert(!submissions);
    startIso(&urb, pipe, data);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    expect(submit(&urb, STATUS_INVALID_DEVICE_STATE), STATUS_INVALID_DEVICE_STATE);
    KeLowerIrql(old);
    assert(t->Hdr.Status == USBD_STATUS_REQUEST_FAILED && !submissions);
    mode = 4;
    t->StartFrame = 99;
    expect(submit(&urb, STATUS_PENDING), STATUS_DEVICE_BUSY);
    assert(t->Hdr.Status == USBD_STATUS_ERROR_BUSY && t->StartFrame == 99);
    startIso(&urb, pipe, data);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    expect(submit(&urb, STATUS_INVALID_DEVICE_STATE), STATUS_INVALID_DEVICE_STATE);
    KeLowerIrql(old);
    assert(t->Hdr.Status == USBD_STATUS_REQUEST_FAILED && submissions == 1);

    t->StartFrame = 99;
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    K_CancelIrp(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_SUBMIT_URB, &urb) == STATUS_CANCELLED);
    assert(!irp->MarkedPending && submissions == 1);
    expect(irp, STATUS_CANCELLED);
    assert(t->Hdr.Status == USBD_STATUS_CANCELED && t->StartFrame == 99);

    mode = 2;
    startIso(&urb, pipe, data);
    startIso(&request, pipe, other);
    contendingIso = &request;
    expect(submit(&urb, STATUS_PENDING), STATUS_SUCCESS);
    assert(!contendingIso && submissions == 2 && t->StartFrame == 6);
    assert(t->ErrorCount == 1 && t->TransferBufferLength == 6);
    assert(t->IsoPacket[0].Length == 6 && t->IsoPacket[0].Status == USBD_STATUS_SUCCESS);
    assert(t->IsoPacket[1].Offset == 16 && t->IsoPacket[1].Length == 0 && t->IsoPacket[1].Status == ISO_ERROR);
    assert(t->IsoPacket[2].Length == 0 && t->IsoPacket[2].Status == USBD_STATUS_SUCCESS);
    mode = 0;
    startIso(&urb, pipe, data);
    irp = submit(&urb, STATUS_PENDING);
    startIso(&request, pipe, other);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    second = submit(&request, STATUS_PENDING);
    KeLowerIrql(old);
    assert(secondActive && !irp->Completed && !second->Completed);
    {
        UC_XFER *first = active;
        UC_ISO_PACKET *firstPackets = packets;
        active = secondActive;
        packets = secondPackets;
        secondActive = NULL;
        completeIso(FALSE);
        expect(second, STATUS_SUCCESS);
        assert(!irp->Completed && request.UrbIsochronousTransfer.ErrorCount == 1);
        assert(request.UrbIsochronousTransfer.StartFrame == 18);
        active = first;
        packets = firstPackets;
    }
    completeIso(TRUE);
    expect(irp, STATUS_UNSUCCESSFUL);
    assert(t->ErrorCount == 3 && t->Hdr.Status == USBD_STATUS_ISOCH_REQUEST_FAILED && t->StartFrame == 12);
    startIso(&urb, pipe, data);
    mode = 3;
    irp = submit(&urb, STATUS_PENDING);
    K_Settle();
    expect(irp, STATUS_CANCELLED);
    assert(cancellations == 1 && t->ErrorCount == 3 && t->IsoPacket[0].Status == USBD_STATUS_CANCELED);
    startIso(&urb, pipe, data);
    mode = 4;
    expect(submit(&urb, STATUS_PENDING), STATUS_DEVICE_BUSY);
    assert(t->Hdr.Status == USBD_STATUS_ERROR_BUSY);
    mode = 0;
    startIso(&urb, pipe, data);
    irp = submit(&urb, STATUS_PENDING);
    K_CancelIrp(irp);
    completeIso(FALSE);
    assert(!irp->Completed);
    K_Settle();
    expect(irp, STATUS_CANCELLED);
    assert(cancellations == 1 && t->StartFrame == 36);
    startIso(&urb, pipe, data);
    irp = submit(&urb, STATUS_PENDING);
    memset(&request, 0, sizeof(request));
    request.UrbPipeRequest.Hdr.Function = URB_FUNCTION_ABORT_PIPE;
    request.UrbPipeRequest.Hdr.Length = sizeof(request.UrbPipeRequest);
    request.UrbPipeRequest.PipeHandle = pipe;
    expect(submit(&request, STATUS_SUCCESS), STATUS_SUCCESS);
    expect(irp, STATUS_CANCELLED);
    assert(aborts == 1);
    request.UrbHeader.Function = URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL;
    expect(submit(&request, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(aborts == 2);
    request.UrbHeader.Function = URB_FUNCTION_SYNC_RESET_PIPE;
    expect(submit(&request, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(aborts == 3);
    request.UrbHeader.Function = URB_FUNCTION_SYNC_CLEAR_STALL;
    expect(submit(&request, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(aborts == 4);
    memset(&request, 0, sizeof(request));
    request.UrbHeader.Function = URB_FUNCTION_SELECT_INTERFACE;
    request.UrbHeader.Length = FIELD_OFFSET(struct _URB_SELECT_INTERFACE, Interface.Pipes);
    request.UrbSelectInterface.ConfigurationHandle = selected;
    request.UrbSelectInterface.Interface.Length = FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes);
    request.UrbSelectInterface.Interface.InterfaceNumber = 1;
    expect(submit(&request, STATUS_SUCCESS), STATUS_SUCCESS);
    startIso(&urb, pipe, data);
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);

    request.UrbHeader.Length = sizeof(request.UrbSelectInterface);
    request.UrbSelectInterface.Interface.Length = sizeof(USBD_INTERFACE_INFORMATION);
    request.UrbSelectInterface.Interface.AlternateSetting = 1;
    expect(submit(&request, STATUS_SUCCESS), STATUS_SUCCESS);
    startIso(&urb, request.UrbSelectInterface.Interface.Pipes[0].PipeHandle, data);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    expect(submit(&urb, STATUS_INVALID_DEVICE_STATE), STATUS_INVALID_DEVICE_STATE);
    KeLowerIrql(old);
    assert(t->Hdr.Status == USBD_STATUS_REQUEST_FAILED);
    mode = 2;
    expect(submit(&urb, STATUS_PENDING), STATUS_SUCCESS);
    assert(t->StartFrame == 48);
    mode = 0;
}

static const GUID busGuid = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 1, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
typedef struct {
    USHORT Size, Version;
    PVOID Context;
    VOID (*Reference)(PVOID), (*Dereference)(PVOID);
    VOID (*GetVersion)(PVOID, PUSBD_VERSION_INFORMATION, PULONG);
    NTSTATUS (*Time)(PVOID, PULONG), (*IsoOut)(PVOID, PURB);
    NTSTATUS (*Information)(PVOID, ULONG, PVOID, PULONG, PULONG);
    BOOLEAN (*HighSpeed)(PVOID);
} TEST_BUS;

static VOID busInterface(void)
{
    TEST_BUS bus;
    IO_STACK_LOCATION stack = {0};
    USBD_VERSION_INFORMATION version;
    ULONG capabilities = 1, frame = 81;
    stack.Parameters.QueryInterface.InterfaceType = &busGuid;
    stack.Parameters.QueryInterface.Interface = &bus;
    stack.Parameters.QueryInterface.Size = sizeof(bus);
    stack.Parameters.QueryInterface.Version = 2;
    assert(WhUsbQueryInterface(&pdo, &stack, STATUS_NOT_SUPPORTED) == STATUS_NOT_SUPPORTED);
    stack.Parameters.QueryInterface.Version = 1;
    --stack.Parameters.QueryInterface.Size;
    assert(WhUsbQueryInterface(&pdo, &stack, STATUS_NOT_SUPPORTED) == STATUS_INVALID_PARAMETER);
    ++stack.Parameters.QueryInterface.Size;
    assert(WhUsbQueryInterface(&pdo, &stack, STATUS_NOT_SUPPORTED) == STATUS_SUCCESS);
    assert(bus.Version == 1 && bus.Size == sizeof(bus));
    bus.GetVersion(bus.Context, &version, &capabilities);
    assert(version.USBDI_Version == 0x500 && version.Supported_USB_Version == 0x200 && !capabilities);
    assert(!bus.HighSpeed(bus.Context));
    usb.Speed = UC_SPEED_HIGH;
    assert(bus.HighSpeed(bus.Context));
    assert(bus.Time(bus.Context, &frame) == STATUS_NOT_SUPPORTED && frame == 81);
    usb.Gone = TRUE;
    assert(!bus.HighSpeed(bus.Context));
    assert(WhUsbQueryInterface(&pdo, &stack, STATUS_NOT_SUPPORTED) == STATUS_DEVICE_NOT_CONNECTED);
    bus.Dereference(bus.Context);
    usb.Gone = FALSE;
    usb.Speed = 0;
}

static VOID configurationRollback(void)
{
    struct {
        USB_CONFIGURATION_DESCRIPTOR config;
        USB_INTERFACE_DESCRIPTOR control;
        USB_ENDPOINT_DESCRIPTOR interruptPipe;
        USB_INTERFACE_DESCRIPTOR idle, stream;
        USB_ENDPOINT_DESCRIPTOR isoPipe;
    } wire = {{9, 2, sizeof(wire), 2, 1, 0, 0x80, 1},
              {9, 4, 0, 0, 1, 0x0e, 1, 0, 0}, {7, 5, 0x87, 3, 0x10, 8},
              {9, 4, 1, 0, 0, 0x0e, 2, 0, 0},
              {9, 4, 1, 1, 1, 0x0e, 2, 0, 0}, {7, 5, 0x81, 1, 0x1380, 1}};
    struct {
        struct _URB_HEADER Hdr;
        PUSB_CONFIGURATION_DESCRIPTOR ConfigurationDescriptor;
        USBD_CONFIGURATION_HANDLE ConfigurationHandle;
        USBD_INTERFACE_INFORMATION Control;
        USBD_INTERFACE_INFORMATION Streaming;
    } request = {0};
    USBD_PIPE_HANDLE original = usb.Pipes[17].Token ? (USBD_PIPE_HANDLE)(ULONG_PTR)usb.Pipes[17].Token : NULL;
    ULONG count = configurations;
    request.Hdr.Length = sizeof(request);
    request.Hdr.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    request.ConfigurationDescriptor = &wire.config;
    request.Control.Length = sizeof(request.Control);
    request.Streaming.Length = sizeof(request.Streaming);
    request.Streaming.InterfaceNumber = 1;
    request.Streaming.AlternateSetting = 1;
    assert(original);
    mode = 5;
    expect(submit((PURB)&request, STATUS_UNSUCCESSFUL), STATUS_UNSUCCESSFUL);
    assert(usb.Config && !request.ConfigurationHandle && usb.Pipes[17].Token == (ULONG_PTR)original);
    mode = 1;
    expect(submit((PURB)&request, STATUS_UNSUCCESSFUL), STATUS_UNSUCCESSFUL);
    assert(!usb.Config && !request.ConfigurationHandle && usb.Pipes[17].Token == 0);
    assert(configurations == count + 3 && selectedValue == 0 && request.Hdr.Status == USBD_STATUS_STALL_PID);
    mode = 0;
    expect(submit((PURB)&request, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(selectedValue == 1 && request.ConfigurationHandle == selected &&
           request.Control.Class == 0x0e && request.Control.NumberOfPipes == 1 &&
           request.Control.Pipes[0].EndpointAddress == 0x87 &&
           request.Streaming.NumberOfPipes == 1 && request.Streaming.Pipes[0].EndpointAddress == 0x81 &&
           usb.Pipes[23].Token && usb.Pipes[17].Token);
}

static VOID arrivalRundown(void)
{
    unsigned i, references = AvsReferences;
    PDEVICE_OBJECT retiredDevice;
    WCHAR key[160];
    ULONG initialIndex;
    arrivalMode = 1;
    client->Arrival(client->Context, &arrivalInfo);
    K_Settle();
    assert(descriptorReads == 2 && starts == 1 && retired == 1 && linkDeletes == 1);
    assert(arrivingPdo && ((WH_USBDEV *)arrivingPdo->Usb)->Speed == UC_SPEED_HIGH);
    initialIndex = arrivingPdo->Index;
    memcpy(key, node.KeyPath, sizeof(key));
    retiredDevice = arrivingPdo->Self;
    client->Removal(client->Context, arrivalInfo.Id);
    K_Settle();
    assert(!arrivingPdo && retiredDevice->Deleted && departures == 1 && linkDeletes == 2);

    arrivalMode = 2;
    client->Arrival(client->Context, &arrivalInfo);
    K_Settle();
    assert(!arrivingPdo && starts == 1 && retired == 2 && linkDeletes == 3);

    arrivalMode = 3;
    client->Arrival(client->Context, &arrivalInfo);
    K_Settle();
    assert(!arrivingPdo && starts == 2 && departures == 2 && linkDeletes == 4);

    for (i = 0; i < 70; ++i) {
        ++arrivalInfo.Id;
        client->Arrival(client->Context, &arrivalInfo);
        K_Settle();
        assert(arrivingPdo && !arrivingPdo->Self->Deleted && arrivingPdo->Index != initialIndex);
        assert(!memcmp(node.KeyPath, key, sizeof(key)));
        retiredDevice = arrivingPdo->Self;
        client->Removal(client->Context, arrivalInfo.Id);
        K_Settle();
        assert(!arrivingPdo && retiredDevice->Deleted);
        if (i % 10 == 9) {
            assert(AvsReferences == references && !K_PoolLive() && !K_Violations);
            K_Shutdown();
            K_Init();
        }
    }
    assert(starts == 72 && departures == starts && linkDeletes == starts + retired);

    KeInitializeEvent(&providerReleased, NotificationEvent, FALSE);
    holdProviderCall = TRUE;
    client->Arrival(client->Context, &arrivalInfo);
    K_Settle();
    assert(providerInCall && !arrivingPdo);
    K_Spawn("release legacy descriptor", releaseProvider, NULL);
    WhUsbBridgeStop(FALSE);
    assert(!client && !arrivingPdo && !providerInCall && starts == 72);
    holdProviderCall = FALSE;
}

static UC_FUNCTION_INFO video = {
    {3, 500, 0, {0}}, {.Id = 500, .Vid = 0x046d, .Pid = 0x094c, .BcdDevice = 0x0123, .Speed = UC_SPEED_HIGH},
    {0, 2, 0x0e, 3, 0, {0}}
};
static UC_FUNCTION_INFO audio = {
    {3, 500, 2, {0}}, {.Id = 500, .Vid = 0x046d, .Pid = 0x094c, .BcdDevice = 0x0123, .Speed = UC_SPEED_HIGH},
    {2, 2, 1, 2, 0, {0}}
};
static const UC_FUNCTION_CLIENT *registeredAddress;
static ULONG functionsAttempts, functionsUnregisters;
static int registerFailure, selectFailure, submitFailure, portResetResult = UC_ERR_TIMEOUT;
static unsigned selectedCalls, descriptorMode, functionControls, operations[8], busMode;
static ULONG frameNow = 0xfffffffeUL, scheduledFrame;
static UCHAR functionView[2][UC_CONFIG_MAX];

enum {
    VIEW_IAD = 9, VIEW_CONTROL = 17, VIEW_CONTROL_EP = 26,
    VIEW_STREAM_ZERO = 33, VIEW_STREAM_ONE = 42, VIEW_STREAM_EP = 51, VIEW_PADDING = 58
};

static const struct {
    unsigned Offset;
    UCHAR Value;
} malformedFields[] = {
    {VIEW_IAD + 2, 1},              /* wrong first interface */
    {VIEW_IAD + 3, 3},              /* range exceeds the function */
    {VIEW_STREAM_ONE + 2, 2},       /* interface outside the IAD */
    {VIEW_STREAM_ONE + 3, 0},       /* duplicate interface/alternate */
    {VIEW_STREAM_EP + 2, 0x87},     /* endpoint shared by two interfaces */
    {VIEW_STREAM_EP + 2, 0x80},     /* endpoint zero */
    {VIEW_STREAM_EP + 2, 0x91},     /* reserved address bits */
    {VIEW_STREAM_EP + 6, 0},        /* zero periodic interval */
    {VIEW_CONTROL_EP + 6, 17},     /* interval above 16 */
    {VIEW_STREAM_EP + 5, 0x1b},     /* reserved multiplier encoding */
    {VIEW_STREAM_EP + 5, 0x14},     /* packet payload above 1024 */
    {VIEW_STREAM_EP + 5, 0x33},     /* reserved packet-size bits */
    {VIEW_STREAM_ONE + 4, 31}       /* more than 30 endpoints */
};
enum {
    VIEW_VALID, VIEW_BAD_TOTAL, VIEW_SHORT, VIEW_ZERO_LENGTH, VIEW_DUP_ENDPOINT, VIEW_BAD_FIELD
};

static int registerFunctions(ULONG action, const UC_FUNCTION_CLIENT *f)
{
    assert(client && f->Size == sizeof(*f) && f->Interest && f->Arrival && f->Removal);
    if (action == UC_FUNCTION_REGISTER) {
        ++functionsAttempts;
        if (registerFailure) return registerFailure;
        assert(!functionClient);
        functionClient = registeredAddress = f;
    } else {
        assert(action == UC_FUNCTION_UNREGISTER && f == registeredAddress && !providerInCall);
        ++functionsUnregisters;
        if (active) cancel(active);
        f->Removal(f->Context, &video.Token);
        f->Removal(f->Context, &audio.Token);
        functionClient = NULL;
    }
    return 0;
}

static unsigned checkFunctionToken(const UC_FUNCTION_TOKEN *token)
{
    unsigned side = token->FirstInterface != 0;
    const UC_FUNCTION_TOKEN *expected = side ? &audio.Token : &video.Token;
    assert(!memcmp(token, expected, sizeof(*token)) && !K_SpinLocksHeld());
    return side;
}

static void checkVideoToken(const UC_FUNCTION_TOKEN *token)
{
    assert(!checkFunctionToken(token));
}

static void padView(UCHAR *view, ULONG i)
{
    while (i < UC_CONFIG_MAX) {
        ULONG remaining = UC_CONFIG_MAX - i;
        ULONG bytes = remaining > 200 ? 200 : remaining;
        assert(bytes >= 2);
        view[i] = (UCHAR)bytes;
        view[i + 1] = 0x24;
        i += bytes;
    }
}

static void makeViews(void)
{
    const UCHAR descriptors[] = {
        9, 2, 0, 16, 2, 1, 0, 0x80, 1,
        8, 11, 0, 2, 0x0e, 3, 0, 0,
        9, 4, 0, 0, 1, 0x0e, 1, 0, 0,
        7, 5, 0x87, 3, 16, 0, 4,
        9, 4, 1, 0, 0, 0x0e, 2, 0, 0,
        9, 4, 1, 1, 1, 0x0e, 2, 0, 0,
        7, 5, 0x81, 1, 0x80, 0x13, 1
    };
    UCHAR *view = functionView[1];
    assert(sizeof(descriptors) == VIEW_PADDING);
    memcpy(functionView[0], descriptors, sizeof(descriptors));
    padView(functionView[0], sizeof(descriptors));
    memcpy(view, functionView[0], UC_CONFIG_MAX);
    view[VIEW_IAD + 2] = view[VIEW_CONTROL + 2] = 2;
    view[VIEW_STREAM_ZERO + 2] = view[VIEW_STREAM_ONE + 2] = 3;
    view[VIEW_IAD + 4] = view[VIEW_CONTROL + 5] = view[VIEW_STREAM_ZERO + 5] = view[VIEW_STREAM_ONE + 5] = 1;
    view[VIEW_IAD + 5] = 2;
    view[VIEW_CONTROL_EP + 2] = 0x88;
    view[VIEW_STREAM_EP + 2] = 0x86;
}

static int functionDescriptor(const UC_FUNCTION_TOKEN *token, UCHAR type, UCHAR index, USHORT language,
                              PVOID data, ULONG len, PULONG actual)
{
    unsigned side = checkFunctionToken(token);
    PUCHAR bytes = data;
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL);
    if (type == 1 || (type == 3 && (!index || len > 4)))
        return serialDescriptor(type, index, language, data, len, actual);
    if (type == 3) {
        assert(index == 2 && language == 0x409 && len == 4);
        memcpy(data, "\x04\x03X\x00", 4);
        *actual = 4;
        return 0;
    }
    assert(type == 2 && index == 0 && language == 0 && len <= UC_CONFIG_MAX);
    if (len) memcpy(data, functionView[side], len);
    if (descriptorMode == VIEW_BAD_TOTAL && len >= 4) bytes[2] = 1;
    if (len == UC_CONFIG_MAX) {
        if (descriptorMode == VIEW_SHORT) --len;
        else if (descriptorMode == VIEW_ZERO_LENGTH) bytes[VIEW_STREAM_EP] = 0;
        else if (descriptorMode == VIEW_DUP_ENDPOINT) {
            bytes[VIEW_STREAM_ONE + 4] = 2;
            memcpy(bytes + VIEW_PADDING, bytes + VIEW_STREAM_EP, 7);
            padView(bytes, VIEW_PADDING + 7);
        } else if (descriptorMode >= VIEW_BAD_FIELD) {
            unsigned i = descriptorMode - VIEW_BAD_FIELD;
            assert(i < sizeof(malformedFields) / sizeof(malformedFields[0]));
            bytes[malformedFields[i].Offset] = malformedFields[i].Value;
        }
    }
    *actual = len;
    return 0;
}

static int selectFunction(const UC_FUNCTION_TOKEN *token, ULONG mode, const UC_FUNCTION_ALT *pairs, ULONG count)
{
    unsigned side = checkFunctionToken(token);
    unsigned first = side ? 2 : 0;
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL);
    ++selectedCalls;
    switch (mode) {
    case UC_SELECT_ALL:
        assert(count == 2 && pairs[0].Interface == first && pairs[1].Interface == first + 1 && !pairs[0].Alternate &&
               !pairs[1].Alternate);
        break;
    case UC_SELECT_ONE:
        assert(count == 1 && pairs[0].Interface == first + 1 && pairs[0].Alternate <= 1);
        break;
    default:
        assert(mode == UC_DESELECT && !pairs && !count);
    }
    return selectFailure;
}

static int controlFunction(const UC_FUNCTION_TOKEN *token, const UC_FUNCTION_SETUP *setup,
                           PVOID data, ULONG len, ULONG timeout, PULONG actual)
{
    checkVideoToken(token);
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL && timeout == 5000);
    ++functionControls;
    assert(len >= setup->Length);
    if (setup->RequestType == 0x80) assert(!setup->Request && !setup->Value && !setup->Index && setup->Length == 2);
    else assert(setup->RequestType == 0xa1 && setup->Request == 0x81 && setup->Index == 0x3101);
    memset(data, 0x71, 2);
    *actual = 2;
    return 0;
}

static int submitFunction(const UC_FUNCTION_TOKEN *token, UC_XFER *x, UC_FUNCTION_ISO *iso)
{
    unsigned side = checkFunctionToken(token);
    assert(x->Id == token->Attachment && !x->Private && !active);
    assert(!x->Pad[0] && !x->Pad[1] && !x->Pad[2]);
    if (!iso) {
        assert(x->Endpoint == (side ? 0x88 : 0x87) && x->Len == 16);
        x->Actual = 4;
        x->Status = 0;
        x->Complete(x);
        return 0;
    }
    assert(x->Endpoint == (side ? 0x86 : 0x81) && x->Len == 48);
    assert(iso->PacketCount == 3 && !iso->ResultFlags && !iso->ActualFrame);
    assert(iso->Packets[0].Offset == 4 && iso->Packets[0].Length == 12 && iso->Packets[2].Length == 13);
    assert(iso->Flags <= UC_ISO_ASAP && (iso->Flags ? !iso->RequestedFrame : iso->RequestedFrame == scheduledFrame));
    ++submissions;
    if (submitFailure) return submitFailure;
    iso->ResultFlags = UC_ISO_FRAME_VALID;
    iso->ActualFrame = scheduledFrame;
    functionSchedule = iso;
    active = x;
    return 0;
}

static int queryFunctionFrame(const UC_FUNCTION_TOKEN *token, PULONG frame)
{
    checkVideoToken(token);
    *frame = frameNow;
    return 0;
}

static int queryFunctionBus(const UC_FUNCTION_TOKEN *token, ULONG withName, PVOID out, ULONG capacity, PULONG required)
{
    UC_FUNCTION_BUS *bus = out;
    static const WCHAR name[] = L"WINUSB EHCI 00:1d.7";
    checkVideoToken(token);
    assert(withName <= 1 && capacity == 140 && !((ULONG_PTR)out & 3));
    bus->TotalBitsPerSecond = 480000000;
    bus->ConsumedBitsPerSecond = 192000;
    bus->NameBytes = sizeof(name) - sizeof(WCHAR);
    *required = sizeof(*bus) + (withName ? bus->NameBytes : 0);
    if (withName) memcpy(bus + 1, name, bus->NameBytes);
    if (busMode == 1) ++*required;
    if (busMode == 2) ++bus->NameBytes;
    return 0;
}

static int recoverFunction(const UC_FUNCTION_TOKEN *token, const UC_FUNCTION_OPERATION *op, PULONG port)
{
    unsigned side = checkFunctionToken(token);
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL && op->Code >= 1 && op->Code <= 7 &&
           !op->Reserved[0] && !op->Reserved[1] && !op->Reserved[2]);
    ++operations[op->Code];
    if (op->Code <= 4) assert(!port && op->Endpoint == (side ? 0x86 : 0x81));
    else assert(!op->Endpoint);
    if (op->Code == UC_OP_PORT_STATUS) {
        holdProvider();
        assert(functionClient);
        *port = UC_PORT_CONNECTED;
    } else assert(!port);
    if (op->Code == UC_OP_PORT_RESET) {
        if (!portResetResult && active) cancel(active);
        return portResetResult;
    }
    if (op->Code == UC_OP_PORT_CYCLE) {
        if (active) {
            UC_XFER *departed = active;
            ULONG i;
            for (i = 0; i < functionSchedule->PacketCount; ++i)
                functionSchedule->Packets[i].Status = UC_ERR_NODEV;
            functionSchedule = NULL;
            active = NULL;
            departed->Status = UC_ERR_NODEV;
            departed->Complete(departed);
        }
        functionClient->Removal(functionClient->Context, &video.Token);
    }
    return 0;
}

static WINUSB_DEV_IF version5(void)
{
    WINUSB_DEV_IF table = bridge;
    table.Version = 5;
    table.Size = sizeof(table);
    table.RegisterFunctions = registerFunctions;
    table.GetFunctionDescriptor = functionDescriptor;
    table.SelectFunctionInterfaces = selectFunction;
    table.FunctionControl = controlFunction;
    table.SubmitFunction = submitFunction;
    table.QueryFunctionFrame = queryFunctionFrame;
    table.QueryFunctionBus = queryFunctionBus;
    table.FunctionOperation = recoverFunction;
    return table;
}

static void negotiation(void)
{
    WINUSB_DEV_IF table = version5();
    unsigned i;
    for (i = 0; i < 8; ++i) {
        BOOLEAN legacy = i != 4 && i != 5;
        BOOLEAN iso = legacy && i != 0 && i != 3 && i != 7;
        table = version5();
        switch (i) {
        case 0: table.Version = 3; table.Size = FIELD_OFFSET(WINUSB_DEV_IF, SubmitIso); break;
        case 1: table.Version = 4; break;
        case 2: table.Size = FIELD_OFFSET(WINUSB_DEV_IF, FunctionOperation); break;
        case 3: table.Size = FIELD_OFFSET(WINUSB_DEV_IF, SubmitIso); break;
        case 4: table.Size = FIELD_OFFSET(WINUSB_DEV_IF, Abort); break;
        case 5: table.GetInfo = NULL; break;
        case 6: table.QueryFunctionBus = NULL; break;
        case 7: table.SubmitIso = NULL; break;
        }
        assert(startBridge(&table) == legacy && WhUsbIso == iso && !functionClient && !functionsAttempts);
        WhUsbBridgeStop(FALSE);
    }
    table = version5();
    registerFailure = UC_ERR_BUSY;
    assert(startBridge(&table) && WhUsbIso && !functionClient && functionsAttempts == 1);
    WhUsbBridgeStop(FALSE);
    registerFailure = 0;
}

static void announcePair(void)
{
    functionClient->Arrival(functionClient->Context, &audio);
    K_Settle();
    assert(!functionPdos[0] && !functionPdos[1]);
    functionClient->Arrival(functionClient->Context, &video);
    K_Settle();
}

static PIRP portRequest(ULONG code, PVOID output, NTSTATUS status)
{
    PIRP irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, code, output) == status);
    return irp;
}

static USBD_PIPE_HANDLE selectView(unsigned side, USBD_PIPE_HANDLE *interrupt, USBD_CONFIGURATION_HANDLE *selectedConfig)
{
    union {
        URB Urb;
        UCHAR Extent[FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface) +
                     sizeof(USBD_INTERFACE_INFORMATION) + FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes)];
    } selection = {0};
    URB *urb = &selection.Urb;
    struct _URB_SELECT_CONFIGURATION *config = &urb->UrbSelectConfiguration;
    PUSBD_INTERFACE_INFORMATION first = &config->Interface;
    ULONG header = FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes);
    PUSBD_INTERFACE_INFORMATION second = (PVOID)((PUCHAR)first + sizeof(*first));
    USBD_CONFIGURATION_HANDLE handle;
    URB change = {0};
    PUSBD_INTERFACE_INFORMATION alternate = &change.UrbSelectInterface.Interface;
    ULONG firstInterface = side ? 2 : 0;
    config->Hdr.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    config->Hdr.Length = sizeof(selection.Extent);
    config->ConfigurationDescriptor = (PUSB_CONFIGURATION_DESCRIPTOR)functionView[side];
    first->Length = sizeof(*first);
    first->InterfaceNumber = (UCHAR)firstInterface;
    second->Length = header;
    second->InterfaceNumber = (UCHAR)(firstInterface + 1);
    if (!side) {
        WH_USBDEV *u = pdo.Usb;
        unsigned calls = selectedCalls, pipeSlot;
        long pool = K_PoolLive();
        for (descriptorMode = VIEW_BAD_TOTAL;
             descriptorMode < VIEW_BAD_FIELD + sizeof(malformedFields) / sizeof(malformedFields[0]);
             ++descriptorMode) {
            expect(submit(urb, STATUS_IO_DEVICE_ERROR), STATUS_IO_DEVICE_ERROR);
            assert(urb->UrbHeader.Status == USBD_STATUS_XACT_ERROR && !config->ConfigurationHandle);
            assert(!u->Config && selectedCalls == calls && K_PoolLive() == pool);
            for (pipeSlot = 0; pipeSlot < 32; ++pipeSlot) assert(!u->Pipes[pipeSlot].Token);
        }
        descriptorMode = VIEW_VALID;
        second->InterfaceNumber = first->InterfaceNumber;
        expect(submit(urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
        second->InterfaceNumber = (UCHAR)(firstInterface + 1);
        assert(selectedCalls == calls);
    }
    expect(submit(urb, STATUS_SUCCESS), STATUS_SUCCESS);
    handle = config->ConfigurationHandle;
    assert(handle && first->Class == (side ? 1 : 0x0e) && second->Class == first->Class);
    assert(first->NumberOfPipes == 1 && first->Pipes[0].EndpointAddress == (side ? 0x88 : 0x87));
    *interrupt = first->Pipes[0].PipeHandle;
    *selectedConfig = handle;
    change.UrbSelectInterface.Hdr.Function = URB_FUNCTION_SELECT_INTERFACE;
    change.UrbSelectInterface.Hdr.Length = sizeof(change.UrbSelectInterface);
    change.UrbSelectInterface.ConfigurationHandle = handle;
    alternate->Length = sizeof(*alternate);
    alternate->InterfaceNumber = (UCHAR)(firstInterface + 1);
    alternate->AlternateSetting = 1;
    selectFailure = UC_ERR_STALL;
    expect(submit(&change, STATUS_IO_DEVICE_ERROR), STATUS_IO_DEVICE_ERROR);
    assert(!alternate->NumberOfPipes && !alternate->Pipes[0].PipeHandle);
    selectFailure = 0;
    expect(submit(&change, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(alternate->NumberOfPipes == 1 && alternate->Pipes[0].MaximumPacketSize == 2688);
    return alternate->Pipes[0].PipeHandle;
}

static void bulkInterrupt(USBD_PIPE_HANDLE pipe, ULONG actual)
{
    URB urb = {0};
    UCHAR bytes[16];
    struct _URB_BULK_OR_INTERRUPT_TRANSFER *transfer = &urb.UrbBulkOrInterruptTransfer;
    transfer->Hdr.Length = sizeof(*transfer);
    transfer->Hdr.Function = URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER;
    transfer->TransferBuffer = bytes;
    transfer->TransferBufferLength = sizeof(bytes);
    transfer->TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    transfer->PipeHandle = pipe;
    expect(submit(&urb, STATUS_PENDING), STATUS_SUCCESS);
    assert(transfer->TransferBufferLength == actual);
}

static void legacyBulkAndReset(void)
{
    URB urb = {0};
    struct _URB_CONTROL_VENDOR_OR_CLASS_REQUEST *r = &urb.UrbControlVendorClassRequest;
    /* The fixture supplies a legacy active bulk or interrupt pipe. */
    usb.Pipes[18].Token = 0x80000032UL;
    usb.Pipes[18].Type = UsbdPipeTypeBulk;
    bulkInterrupt((USBD_PIPE_HANDLE)(ULONG_PTR)usb.Pipes[18].Token, 16);
    usb.Pipes[18].Type = UsbdPipeTypeInterrupt;
    bulkInterrupt((USBD_PIPE_HANDLE)(ULONG_PTR)usb.Pipes[18].Token, 16);
    r->Hdr.Length = sizeof(*r);
    r->Hdr.Function = URB_FUNCTION_CLASS_INTERFACE;
    r->Index = 1;
    r->Request = 0xff;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    usb.Pipes[18].Token = 0;
}

static void functionTransfers(USBD_PIPE_HANDLE pipe)
{
    UCHAR buffer[48];
    URB urb;
    struct _URB_ISOCH_TRANSFER *t = &urb.UrbIsochronousTransfer;
    PIRP irp;
    MDL mdl = {0};
    KIRQL old;
    startIso(&urb, pipe, buffer);
    t->Hdr.Length -= 1;
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    startIso(&urb, pipe, buffer);
    t->TransferBuffer = NULL;
    t->TransferBufferMDL = &mdl;
    mdl.StartVa = buffer;
    mdl.MdlFlags = MDL_PAGES_LOCKED;
    mdl.ByteCount = 47;
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    mdl.ByteCount = sizeof(buffer);
    t->TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    t->StartFrame = 0;
    scheduledFrame = 0;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    expect(submit(&urb, STATUS_INVALID_DEVICE_STATE), STATUS_INVALID_DEVICE_STATE);
    KeLowerIrql(old);
    irp = submit(&urb, STATUS_PENDING);
    assert(functionSchedule && !functionSchedule->Flags && !functionSchedule->RequestedFrame);
    functionSchedule->Packets[0].Actual = 6;
    functionSchedule->Packets[0].Status = 0;
    functionSchedule->Packets[1].Actual = 2;
    functionSchedule->Packets[1].Status = UC_ERR_STALL;
    functionSchedule->Packets[2].Status = UC_ERR_LATE;
    active->Status = 0;
    active->Complete(active);
    active = NULL;
    functionSchedule = NULL;
    expect(irp, STATUS_SUCCESS);
    assert(t->TransferBufferLength == 6 && t->ErrorCount == 2 && t->IsoPacket[1].Length == 2 &&
           t->IsoPacket[1].Status == USBD_STATUS_STALL_PID && t->IsoPacket[2].Status == (USBD_STATUS)0xc0050000);
    startIso(&urb, pipe, buffer);
    t->StartFrame = 80;
    scheduledFrame = 0;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    irp = submit(&urb, STATUS_PENDING);
    KeLowerIrql(old);
    assert(functionSchedule->Flags == UC_ISO_ASAP);
    K_CancelIrp(irp);
    K_Settle();
    expect(irp, STATUS_CANCELLED);
    assert(t->StartFrame == 0 && t->ErrorCount == 3 && !t->TransferBufferLength &&
           t->IsoPacket[0].Status == USBD_STATUS_CANCELED);
    startIso(&urb, pipe, buffer);
    t->TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    t->StartFrame = scheduledFrame = 7;
    submitFailure = UC_ERR_LATE;
    expect(submit(&urb, STATUS_PENDING), STATUS_UNSUCCESSFUL);
    assert(t->StartFrame == 7 && t->ErrorCount == 3 && !t->TransferBufferLength &&
           t->IsoPacket[0].Status == (USBD_STATUS)0xc0050000);
    submitFailure = UC_ERR_BAD_FRAME;
    startIso(&urb, pipe, buffer);
    expect(submit(&urb, STATUS_PENDING), STATUS_UNSUCCESSFUL);
    assert(t->Hdr.Status == USBD_STATUS_BAD_START_FRAME && t->ErrorCount == 3);
    submitFailure = 0;
}

static void functionQueries(void)
{
    typedef struct {
        USHORT Size, Version;
        PVOID Context;
        VOID (NTAPI *Ref)(PVOID), (NTAPI *Unref)(PVOID);
        VOID (NTAPI *VersionInfo)(PVOID, PUSBD_VERSION_INFORMATION, PULONG);
        NTSTATUS (NTAPI *Frame)(PVOID, PULONG);
        NTSTATUS (NTAPI *Iso)(PVOID, PURB);
        NTSTATUS (NTAPI *Bus)(PVOID, ULONG, PVOID, PULONG, PULONG);
        BOOLEAN (NTAPI *HighSpeed)(PVOID);
    } BUS;
    GUID id = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
    IO_STACK_LOCATION stack = {0};
    BUS bus = {0};
    ULONG data[35], length, actual, frame;
    USB_BUS_NOTIFICATION note = {0};
    URB urb = {0};
    KIRQL old;
    stack.Parameters.QueryInterface.Version = 1;
    stack.Parameters.QueryInterface.Size = sizeof(bus);
    stack.Parameters.QueryInterface.InterfaceType = &id;
    stack.Parameters.QueryInterface.Interface = (PVOID)&bus;
    assert(WhUsbQueryInterface(&pdo, &stack, STATUS_NOT_SUPPORTED) == STATUS_SUCCESS);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    assert(bus.Frame(bus.Context, &frame) == STATUS_SUCCESS && frame == frameNow);
    length = 7;
    data[0] = 99;
    assert(bus.Bus(bus.Context, 0, data, &length, &actual) == STATUS_BUFFER_TOO_SMALL);
    assert(!length && actual == 8 && data[0] == 99);
    length = sizeof(data);
    assert(bus.Bus(bus.Context, 0, data, &length, &actual) == STATUS_SUCCESS);
    assert(length == 8 && actual == 8 && data[0] == 480000000 && data[1] == 192000);
    length = sizeof(data);
    assert(bus.Bus(bus.Context, 1, data, &length, &actual) == STATUS_SUCCESS);
    assert(length == actual && length == 12 + data[2] && ((PWCHAR)(data + 3))[0] == 'W');
    busMode = 1;
    assert(bus.Bus(bus.Context, 1, data, &length, &actual) == STATUS_DATA_ERROR && !length && !actual);
    busMode = 2;
    assert(bus.Bus(bus.Context, 0, NULL, &length, &actual) == STATUS_DATA_ERROR);
    busMode = 0;
    urb.UrbGetCurrentFrameNumber.Hdr.Length = sizeof(urb.UrbGetCurrentFrameNumber);
    urb.UrbGetCurrentFrameNumber.Hdr.Function = URB_FUNCTION_GET_CURRENT_FRAME_NUMBER;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(urb.UrbGetCurrentFrameNumber.FrameNumber == frameNow);
    KeLowerIrql(old);
    bus.Unref(bus.Context);
    expect(portRequest(IOCTL_INTERNAL_USB_GET_BUS_INFO, &note, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(note.TotalBandwidth == 480000000 && note.ConsumedBandwidth == 192000 && note.ControllerNameLength == sizeof(L"WINUSB EHCI 00:1d.7") - sizeof(WCHAR));
}

static void unsupportedFunctionDescriptors(void)
{
    static const USHORT requests[] = {
        URB_FUNCTION_GET_DESCRIPTOR_FROM_INTERFACE, URB_FUNCTION_GET_DESCRIPTOR_FROM_ENDPOINT
    };
    URB urb = {0};
    UCHAR buffer[8];
    unsigned i;
    struct _URB_CONTROL_DESCRIPTOR_REQUEST *d = &urb.UrbControlDescriptorRequest;
    d->Hdr.Length = sizeof(*d);
    d->TransferBuffer = buffer;
    d->DescriptorType = 0x22;
    for (i = 0; i < sizeof(requests) / sizeof(requests[0]); ++i) {
        d->Hdr.Function = requests[i];
        d->TransferBufferLength = sizeof(buffer);
        expect(submit(&urb, STATUS_NOT_SUPPORTED), STATUS_NOT_SUPPORTED);
        assert(d->Hdr.Status == USBD_STATUS_INVALID_URB_FUNCTION && !d->TransferBufferLength);
    }
}

static void functionControlsAndRecovery(USBD_PIPE_HANDLE pipe)
{
    URB urb = {0};
    ULONG port;
    UCHAR buffer[8] = {0};
    struct _URB_CONTROL_TRANSFER *t = &urb.UrbControlTransfer;
    t->Hdr.Function = URB_FUNCTION_CONTROL_TRANSFER;
    t->Hdr.Length = sizeof(*t);
    t->TransferBuffer = buffer;
    t->TransferBufferLength = sizeof(buffer);
    memcpy(t->SetupPacket, "\xa1\x81\x00\x01\x01\x31\x08\x00", 8);
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(t->TransferBufferLength == 2 && functionControls == 1 && buffer[0] == 0x71);
    t->TransferBufferLength = sizeof(buffer);
    t->SetupPacket[4] = 2;
    expect(submit(&urb, STATUS_ACCESS_DENIED), STATUS_ACCESS_DENIED);
    t->TransferBufferLength = sizeof(buffer);
    t->SetupPacket[4] = 1;
    t->SetupPacket[0] = 0xa0;
    expect(submit(&urb, STATUS_ACCESS_DENIED), STATUS_ACCESS_DENIED);
    t->TransferBufferLength = sizeof(buffer);
    memcpy(t->SetupPacket, "\x81\x0a\x00\x00\x01\x00\x01\x00", 8);
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(t->TransferBufferLength == 1 && buffer[0] == 1);
    t->TransferBufferLength = sizeof(buffer);
    memcpy(t->SetupPacket, "\x80\x06\x02\x03\x09\x04\x04\x00", 8);
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(t->TransferBufferLength == 4 && buffer[2] == 'X' && functionControls == 1);
    t->TransferBufferLength = sizeof(buffer);
    memcpy(t->SetupPacket, "\x80\x00\x00\x00\x00\x00\x02\x00", 8);
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(t->TransferBufferLength == 2 && functionControls == 2);
    memset(&urb, 0, sizeof(urb));
    urb.UrbPipeRequest.Hdr.Length = sizeof(urb.UrbPipeRequest);
    urb.UrbPipeRequest.PipeHandle = pipe;
    urb.UrbPipeRequest.Hdr.Function = URB_FUNCTION_ABORT_PIPE;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    urb.UrbPipeRequest.Hdr.Function = URB_FUNCTION_SYNC_RESET_PIPE;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    urb.UrbPipeRequest.Hdr.Function = URB_FUNCTION_SYNC_CLEAR_STALL;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    urb.UrbPipeRequest.Hdr.Function = URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(operations[1] == 1 && operations[2] == 1 && operations[3] == 1 && operations[4] == 1);
    expect(portRequest(IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(port == USBD_PORT_CONNECTED);
    expect(portRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_IO_TIMEOUT), STATUS_IO_TIMEOUT);
}

static void successfulPortReset(USBD_PIPE_HANDLE videoPipe, USBD_PIPE_HANDLE videoInterrupt,
                                USBD_CONFIGURATION_HANDLE videoConfig)
{
    WH_USBDEV *u[2] = {functionPdos[0]->Usb, functionPdos[1]->Usb};
    USBD_PIPE_HANDLE pipe[2] = {videoPipe}, interrupt[2] = {videoInterrupt};
    USBD_CONFIGURATION_HANDLE config[2] = {videoConfig};
    PVOID descriptor[2];
    URB urb;
    UCHAR buffer[48];
    PIRP pending;
    unsigned i, selects, runs = pnpRuns;

    pdo = *functionPdos[1];
    pipe[1] = selectView(1, &interrupt[1], &config[1]);
    for (i = 0; i < 2; ++i) {
        descriptor[i] = u[i]->Config;
        assert(descriptor[i] && config[i] == u[i]);
        assert(u[i]->ConfigurationValue == 1 && !u[i]->Alternate[0] && u[i]->Alternate[1] == 1);
    }
    selects = selectedCalls;
    pdo = *functionPdos[0];
    startIso(&urb, pipe[0], buffer);
    pending = submit(&urb, STATUS_PENDING);
    pdo = *functionPdos[1];
    portResetResult = 0;
    expect(portRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_SUCCESS), STATUS_SUCCESS);
    expect(pending, STATUS_CANCELLED);
    portResetResult = UC_ERR_TIMEOUT;
    assert(operations[UC_OP_PORT_RESET] == 2 && !active && selectedCalls == selects && pnpRuns == runs);

    for (i = 0; i < 2; ++i) {
        pdo = *functionPdos[i];
        assert(pdo.Usb == u[i] && !u[i]->Gone && u[i]->Config == descriptor[i]);
        assert(u[i]->ConfigurationValue == 1 && !u[i]->Alternate[0] && u[i]->Alternate[1] == 1);
        assert(checkFunctionToken(&u[i]->Function) == i);
        bulkInterrupt(interrupt[i], 4);
        startIso(&urb, pipe[i], buffer);
        pending = submit(&urb, STATUS_PENDING);
        assert(active && functionSchedule);
        cancel(active);
        expect(pending, STATUS_CANCELLED);
    }
    pdo = *functionPdos[0];
}

static void functionStop(USBD_PIPE_HANDLE pipe)
{
    KIRQL old;
    PIRP status, pending;
    ULONG port;
    URB urb;
    UCHAR buffer[48];

    startIso(&urb, pipe, buffer);
    pending = submit(&urb, STATUS_PENDING);
    KeInitializeEvent(&providerReleased, NotificationEvent, FALSE);
    holdProviderCall = TRUE;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = portRequest(IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port, STATUS_PENDING);
    KeLowerIrql(old);
    K_Settle();
    assert(providerInCall && !status->Completed && !pending->Completed);
    K_Spawn("release function port status", releaseProvider, NULL);
    K_CancelIrp(pending);
    WhUsbBridgeStop(TRUE);
    expect(status, STATUS_SUCCESS);
    expect(pending, STATUS_CANCELLED);
    K_Settle();
    assert(!providerInCall && !active && !functionPdos[0] && !functionPdos[1]);
    assert(!functionClient && client && functionsUnregisters == 1);
    holdProviderCall = FALSE;
}

static void functionPaths(void)
{
    static WCHAR wholeOnly[] = L"USB\\VID_046D&PID_094C\0";
    static WCHAR videoIds[] = L"usb\\vid_046d&pid_094c&mi_00\0";
    WINUSB_DEV_IF table = version5();
    UC_FUNCTION_TOKEN old;
    USBD_PIPE_HANDLE pipe, interrupt;
    USBD_CONFIGURATION_HANDLE config;
    URB urb;
    UCHAR buffer[48];
    PIRP pending, cycle;
    KIRQL irql;
    unsigned runs = pnpRuns;
    driver.HardwareIds = wholeOnly;
    assert(startBridge(&table) && WhUsbIso && functionClient);
    assert(!functionClient->Interest(NULL, &video.Device, &video.Iad));
    driver.HardwareIds = videoIds;
    filterOnly = TRUE;
    WhUsbRefreshMatches();
    assert(!functionClient->Interest(NULL, &video.Device, &video.Iad));
    filterOnly = FALSE;
    WhUsbRefreshMatches();
    assert(functionClient->Interest(NULL, &video.Device, &video.Iad));
    video.Device.Speed = 1;
    assert(!functionClient->Interest(NULL, &video.Device, &video.Iad));
    video.Device.Speed = UC_SPEED_HIGH;

    makeViews();
    withdrawVideo = TRUE;
    announcePair();
    assert(discardedDevice && discardedDevice->Deleted && !functionStarts && pnpRuns == runs);
    assert(!functionPdos[0] && !functionPdos[1]);
    withdrawVideo = FALSE;
    discardedDevice = NULL;
    failAudio = TRUE;
    ++video.Token.Attachment;
    video.Device.Id = audio.Token.Attachment = audio.Device.Id = video.Token.Attachment;
    announcePair();
    assert(discardedDevice && discardedDevice->Deleted);
    assert(functionStarts == 1 && functionDepartures == 1 && !functionPdos[0] && !functionPdos[1]);
    failAudio = FALSE;
    old = video.Token;
    functionClient->Removal(NULL, &old);
    video.Token.Attachment = video.Device.Id = audio.Token.Attachment = audio.Device.Id = 502;
    failVideoStart = TRUE;
    announcePair();
    assert(functionStarts == 3 && pnpRuns == runs + 3 && functionPdos[0] && functionPdos[1]);
    assert(functionNodes[0].State == WH_NODE_FAILED && functionNodes[1].State == WH_NODE_NODRIVER);
    assert(!functionPdos[0]->Started && !functionPdos[1]->Started);
    assert(memcmp(functionNodes[0].KeyPath, functionNodes[1].KeyPath, sizeof(functionNodes[0].KeyPath)));
    failVideoStart = FALSE;
    functionClient->Removal(NULL, &old);
    K_Settle();
    assert(functionPdos[0] && functionPdos[1]);

    pdo = *functionPdos[0];
    pipe = selectView(0, &interrupt, &config);
    bulkInterrupt(interrupt, 4);
    functionQueries();
    functionControlsAndRecovery(pipe);
    unsupportedFunctionDescriptors();
    functionTransfers(pipe);
    successfulPortReset(pipe, interrupt, config);
    memset(&urb, 0, sizeof(urb));
    urb.UrbSelectConfiguration.Hdr.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    urb.UrbSelectConfiguration.Hdr.Length = FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface);
    urb.UrbSelectConfiguration.ConfigurationHandle = config;
    expect(submit(&urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(!urb.UrbSelectConfiguration.ConfigurationHandle);
    startIso(&urb, pipe, buffer);
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    descriptorMode = 0;
    selectedCalls = 0;
    pipe = selectView(0, &interrupt, &config);
    startIso(&urb, pipe, buffer);
    pending = submit(&urb, STATUS_PENDING);
    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    cycle = portRequest(IOCTL_INTERNAL_USB_CYCLE_PORT, NULL, STATUS_PENDING);
    KeLowerIrql(irql);
    K_Settle();
    expect(cycle, STATUS_SUCCESS);
    expect(pending, STATUS_DEVICE_NOT_CONNECTED);
    assert(!functionPdos[0] && !functionPdos[1] && functionDepartures == 3);
    video.Token.Attachment = video.Device.Id = audio.Token.Attachment = audio.Device.Id = 503;
    announcePair();
    assert(functionPdos[0] && functionPdos[0]->Started && functionPdos[1] && !functionPdos[1]->Started);
    pdo = *functionPdos[0];
    pipe = selectView(0, &interrupt, &config);
    functionStop(pipe);
    WhUsbBridgeStop(FALSE);
    assert(!client);
    driver.HardwareIds = hardwareIds;
}

static const UCHAR compositeConfig[] = {
    9, 2, 81, 0, 4, 1, 0, 0x80, 50,
    8, 11, 0, 2, 0x0e, 1, 3, 0,
    9, 4, 0, 0, 0, 0x0e, 1, 0, 0,
    9, 4, 1, 0, 0, 0x0e, 2, 0, 0,
    9, 4, 1, 1, 1, 0x0e, 2, 0, 0,
    7, 5, 0x81, 1, 0, 4, 1,
    8, 11, 2, 2, 1, 1, 0, 0,
    9, 4, 2, 0, 0, 1, 1, 0, 0,
    9, 4, 3, 0, 0, 1, 2, 0, 0,
    4, 0x24, 2, 0xaa
};
static const UCHAR ungroupedConfig[] = {
    9, 2, 27, 0, 2, 1, 0, 0x80, 50,
    9, 4, 3, 0, 0, 0x0e, 1, 3, 0,
    9, 4, 7, 0, 0, 1, 2, 4, 0
};
static const UCHAR repeatedEndpointConfig[] = {
    9, 2, 59, 0, 2, 1, 0, 0x80, 50,
    9, 4, 0, 0, 0, 0x0e, 2, 0, 0,
    9, 4, 0, 1, 1, 0x0e, 2, 0, 0,
    7, 5, 0x81, 1, 0, 4, 1,
    9, 4, 0, 2, 1, 0x0e, 2, 0, 0,
    7, 5, 0x81, 1, 0, 4, 1,
    9, 4, 1, 0, 0, 1, 2, 0, 0
};
static const UCHAR *lowerConfig;
static unsigned lowerReads, lowerSelects, lowerAlternates, lowerFrames, lowerQueries, lowerControls;
static BOOLEAN lowerFailConfiguration;
static PIRP lowerTransfer;
static char physicalHandle, physicalPipe;

static NTSTATUS lowerBusTime(PVOID context, PULONG frame)
{
    assert(context == compositeParent.Pdo);
    *frame = 1234;
    return STATUS_SUCCESS;
}

static BOOLEAN lowerBusSpeed(PVOID context)
{
    assert(context == compositeParent.Pdo);
    return TRUE;
}

NTSTATUS WhCallSync(PDEVICE_OBJECT target, PIRP irp)
{
    NTSTATUS status = IoCallDriver(target, irp);
    assert(status != STATUS_PENDING && irp->Completed == 1);
    return irp->IoStatus.Status;
}

void WhDeferredRelease(ULONG resource) { (void)resource; }

/* The URB the lower driver sees is the block's copy, not the caller's. */
static unsigned ownedCalls;
NTSTATUS WhCallOwned(PDEVICE_OBJECT target, PIRP irp, ULONG extra, WH_SYNC_FILL fill,
    WH_SYNC_CLAIM claim, PVOID context)
{
    PVOID storage = calloc(1, extra ? extra : 1);
    NTSTATUS status;
    assert(storage);
    fill(storage, IoGetNextIrpStackLocation(irp), context);
    status = IoCallDriver(target, irp);
    assert(status != STATUS_PENDING && irp->Completed == 1);
    status = irp->IoStatus.Status;
    claim(storage, context);
    free(storage);
    IoFreeIrp(irp);
    ++ownedCalls;
    return status;
}

static VOID cancelCompositeTransfer(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;                     /* the host harness passes NULL here */
    assert(IoGetCurrentIrpStackLocation(irp)->DeviceObject == compositeParent.Pdo && irp == lowerTransfer);
    lowerTransfer = NULL;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    irp->IoStatus.Status = STATUS_CANCELLED;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

static NTSTATUS lowerCompositeDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    static const USB_DEVICE_DESCRIPTOR desc = {
        18, USB_DEVICE_DESCRIPTOR_TYPE, 0x200, 0xef, 2, 1, 64, 0x046d, 0x094c, 0x0123, 0, 0, 0, 1
    };
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PURB urb = stack->Parameters.Others.Argument1;
    NTSTATUS status = STATUS_SUCCESS;
    assert(device == compositeParent.Pdo && !device->Deleted);
    if (stack->MajorFunction == IRP_MJ_PNP) {
        TEST_BUS *bus = (TEST_BUS *)stack->Parameters.QueryInterface.Interface;
        assert(stack->MinorFunction == IRP_MN_QUERY_INTERFACE);
        ++lowerQueries;
        if (stack->Parameters.QueryInterface.Version != 1) status = STATUS_NOT_SUPPORTED;
        else {
            assert(stack->Parameters.QueryInterface.InterfaceType == &busGuid &&
                   stack->Parameters.QueryInterface.Size == sizeof(*bus));
            bus->Size = sizeof(*bus);
            bus->Version = 1;
            bus->Context = device;
            bus->Time = lowerBusTime;
            bus->HighSpeed = lowerBusSpeed;
        }
    } else {
        assert(stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB);
        switch (urb->UrbHeader.Function) {
        case URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE: {
            struct _URB_CONTROL_DESCRIPTOR_REQUEST *r = &urb->UrbControlDescriptorRequest;
            ++lowerReads;
            if (r->DescriptorType == USB_DEVICE_DESCRIPTOR_TYPE) {
                assert(r->TransferBufferLength == sizeof(desc));
                memcpy(r->TransferBuffer, &desc, sizeof(desc));
            } else {
                assert(r->DescriptorType == USB_CONFIGURATION_DESCRIPTOR_TYPE);
                assert(r->TransferBufferLength == 9 || r->TransferBufferLength == lowerConfig[2]);
                memcpy(r->TransferBuffer, lowerConfig, r->TransferBufferLength);
            }
            break;
        }
        case URB_FUNCTION_SELECT_CONFIGURATION: {
            struct _URB_SELECT_CONFIGURATION *r = &urb->UrbSelectConfiguration;
            const UCHAR *d = (const UCHAR *)r->ConfigurationDescriptor;
            assert(++lowerSelects == 1 && d[4] == lowerConfig[4]);
            assert(!memcmp(d, lowerConfig, lowerConfig[2]));
            if (lowerFailConfiguration) status = STATUS_UNSUCCESSFUL;
            else r->ConfigurationHandle = &physicalHandle;
            break;
        }
        case URB_FUNCTION_SELECT_INTERFACE: {
            struct _URB_SELECT_INTERFACE *r = &urb->UrbSelectInterface;
            assert(r->ConfigurationHandle == &physicalHandle && KeGetCurrentIrql() == PASSIVE_LEVEL);
            ++lowerAlternates;
            if (r->Interface.AlternateSetting) {
                assert(r->Interface.InterfaceNumber == 1 && r->Interface.NumberOfPipes == 1);
                r->Interface.Pipes[0].PipeHandle = &physicalPipe;
            }
            break;
        }
        case URB_FUNCTION_CLASS_INTERFACE:
            assert((UCHAR)urb->UrbControlVendorClassRequest.Index == 1);
            ++lowerControls;
            break;
        case URB_FUNCTION_GET_DESCRIPTOR_FROM_INTERFACE:
        case URB_FUNCTION_SET_DESCRIPTOR_TO_INTERFACE:
            assert(urb->UrbControlDescriptorRequest.LanguageId == 2);
            assert(urb->UrbControlDescriptorRequest.Index == 0);
            ++lowerControls;
            break;
        case URB_FUNCTION_GET_CURRENT_FRAME_NUMBER:
            ++lowerFrames;
            urb->UrbGetCurrentFrameNumber.FrameNumber = 1234;
            break;
        case URB_FUNCTION_ISOCH_TRANSFER:
            assert(urb->UrbIsochronousTransfer.PipeHandle == &physicalPipe && !lowerTransfer);
            lowerTransfer = irp;
            IoSetCancelRoutine(irp, cancelCompositeTransfer);
            IoMarkIrpPending(irp);
            return STATUS_PENDING;
        default:
            assert(!"unexpected URB forwarded");
        }
        urb->UrbHeader.Status = NT_SUCCESS(status) ? USBD_STATUS_SUCCESS : USBD_STATUS_REQUEST_FAILED;
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI dispatchComposite(PDEVICE_OBJECT device, PIRP irp)
{
    return WhUsbCompositeDispatch(device->DeviceExtension, irp);
}

static PIRP compositeBusQuery(PDEVICE_OBJECT device, TEST_BUS *bus, USHORT version, NTSTATUS status)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_PNP;
    stack->MinorFunction = IRP_MN_QUERY_INTERFACE;
    stack->Parameters.QueryInterface.InterfaceType = &busGuid;
    stack->Parameters.QueryInterface.Interface = bus;
    stack->Parameters.QueryInterface.Size = sizeof(*bus);
    stack->Parameters.QueryInterface.Version = version;
    assert(IoCallDriver(device, irp) == status);
    return irp;
}

static PIRP compositeSubmit(PDEVICE_OBJECT device, PURB urb, NTSTATUS status)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    stack->Parameters.Others.Argument1 = urb;
    assert(IoCallDriver(device, irp) == status);
    return irp;
}

static void startComposite(const UCHAR *config, BOOLEAN expected)
{
    static DRIVER_OBJECT lower;
    memset(&compositeParent, 0, sizeof(compositeParent));
    compositeParent.Pdo = K_NewPdo(&lower);
    compositeParent.Pdo->StackSize = 1;
    lower.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = lowerCompositeDispatch;
    lower.MajorFunction[IRP_MJ_PNP] = lowerCompositeDispatch;
    busDriver.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = dispatchComposite;
    busDriver.MajorFunction[IRP_MJ_PNP] = dispatchComposite;
    lowerConfig = config;
    lowerReads = lowerSelects = lowerAlternates = lowerFrames = lowerQueries = lowerControls = 0;
    compositeCount = compositeRetired = 0;
    WhPnpLock();
    assert(WhUsbCompositeStart(&compositeParent) == expected);
    WhPnpUnlock();
    assert(lowerReads == 3);
}

static void departComposite(void)
{
    unsigned i;
    WhPnpLock();
    WhNodeDepart(&compositeParent);
    WhPnpUnlock();
    assert(!compositeParent.Child && compositeRetired == compositeCount);
    K_Settle();
    for (i = 0; i < compositeCount; ++i) assert(compositeNodes[i].Pdo->Deleted);
    assert(!AvsReferences);
}

static void compositePaths(void)
{
    static const USHORT interfaceDescriptors[] = {
        URB_FUNCTION_GET_DESCRIPTOR_FROM_INTERFACE, URB_FUNCTION_SET_DESCRIPTOR_TO_INTERFACE
    };
    static const WCHAR videoIds[] = L"USB\\VID_046D&PID_094C&REV_0123&MI_00\0USB\\VID_046D&PID_094C&MI_00\0";
    static const WCHAR videoClass[] = L"USB\\Class_0E&SubClass_01&Prot_03\0USB\\Class_0E&SubClass_01\0USB\\Class_0E\0";
    static const WCHAR audioIds[] = L"USB\\VID_046D&PID_094C&REV_0123&MI_02\0USB\\VID_046D&PID_094C&MI_02\0";
    static const WCHAR audioClass[] = L"USB\\Class_01&SubClass_01&Prot_00\0USB\\Class_01&SubClass_01\0USB\\Class_01\0";
    static const WCHAR sparseId[] = L"USB\\VID_046D&PID_094C&REV_0123&MI_07\0USB\\VID_046D&PID_094C&MI_07\0";
    static const WCHAR sparseClass[] = L"USB\\Class_01&SubClass_02&Prot_04\0USB\\Class_01&SubClass_02\0USB\\Class_01\0";
    const ULONG infoHeader = FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes);
    WH_PDO *video, *audio;
    USB_CONFIGURATION_DESCRIPTOR *view;
    UCHAR bytes[sizeof(compositeConfig)], malformed[sizeof(compositeConfig)];
    UCHAR collision[sizeof(repeatedEndpointConfig)];
    struct _URB_SELECT_CONFIGURATION *sc;
    struct _URB_SELECT_INTERFACE *si;
    PUSBD_INTERFACE_INFORMATION next;
    USBD_CONFIGURATION_HANDLE videoConfig;
    struct _URB_CONTROL_DESCRIPTOR_REQUEST *dr;
    PIRP pending;
    KIRQL old;
    unsigned i;
    URB urb;

    assert(sizeof(compositeConfig) == compositeConfig[2] && sizeof(ungroupedConfig) == ungroupedConfig[2]);
    startComposite(compositeConfig, TRUE);
    assert(compositeCount == 2 && lowerSelects == 1 && AvsReferences == 2);
    video = compositeNodes[0].HostPdo;
    audio = compositeNodes[1].HostPdo;
    assert(!memcmp(video->HardwareIds, videoIds, sizeof(videoIds)));
    assert(!memcmp(video->CompatibleIds, videoClass, sizeof(videoClass)));
    assert(!memcmp(audio->HardwareIds, audioIds, sizeof(audioIds)));
    assert(!memcmp(audio->CompatibleIds, audioClass, sizeof(audioClass)));
    WhUsbCompositeOnline(video, TRUE);
    WhUsbCompositeOnline(audio, TRUE);

    memset(&urb, 0, sizeof(urb));
    dr = &urb.UrbControlDescriptorRequest;
    dr->Hdr.Length = sizeof(*dr);
    dr->Hdr.Function = URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE;
    dr->DescriptorType = USB_CONFIGURATION_DESCRIPTOR_TYPE;
    dr->TransferBuffer = bytes;
    dr->TransferBufferLength = 9;
    expect(compositeSubmit(video->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    view = (PVOID)bytes;
    assert(view->wTotalLength == 51 && view->bNumInterfaces == 2 && dr->TransferBufferLength == 9);
    dr->TransferBufferLength = sizeof(bytes);
    expect(compositeSubmit(video->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(dr->TransferBufferLength == 51 && !memcmp(bytes + 9, compositeConfig + 9, 42));
    dr->TransferBufferLength = sizeof(bytes);
    expect(compositeSubmit(audio->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(dr->TransferBufferLength == 39 && !memcmp(bytes + 9, compositeConfig + 51, 30) && lowerReads == 3);

    memset(&urb, 0, sizeof(urb));
    sc = &urb.UrbSelectConfiguration;
    sc->Hdr.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    sc->Hdr.Length = FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface) + 2 * infoHeader;
    sc->ConfigurationDescriptor = view;
    sc->Interface.Length = (USHORT)infoHeader;
    next = (PVOID)((PUCHAR)&sc->Interface + infoHeader);
    next->Length = (USHORT)infoHeader;
    next->InterfaceNumber = 2;
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    assert(!sc->ConfigurationHandle && !lowerAlternates && lowerSelects == 1);
    next->InterfaceNumber = 1;
    expect(compositeSubmit(video->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(sc->ConfigurationHandle && sc->ConfigurationHandle != &physicalHandle && lowerAlternates == 2);
    videoConfig = sc->ConfigurationHandle;
    sc->Interface.InterfaceNumber = 2;
    next->InterfaceNumber = 3;
    expect(compositeSubmit(audio->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(sc->ConfigurationHandle && sc->ConfigurationHandle != videoConfig && lowerAlternates == 4);
    sc->ConfigurationDescriptor = NULL;
    sc->Hdr.Length = FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface);
    expect(compositeSubmit(audio->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(!sc->ConfigurationHandle && lowerSelects == 1 && lowerAlternates == 4);

    memset(&urb, 0, sizeof(urb));
    si = &urb.UrbSelectInterface;
    si->Hdr.Length = sizeof(*si);
    si->Hdr.Function = URB_FUNCTION_SELECT_INTERFACE;
    si->ConfigurationHandle = videoConfig;
    si->Interface.Length = sizeof(si->Interface);
    si->Interface.InterfaceNumber = 2;
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    si->Interface.InterfaceNumber = 1;
    si->Interface.AlternateSetting = 2;
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    si->Interface.AlternateSetting = 1;
    si->Interface.NumberOfPipes = 1;
    expect(compositeSubmit(audio->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    assert(lowerAlternates == 4);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    pending = compositeSubmit(video->Self, &urb, STATUS_PENDING);
    KeLowerIrql(old);
    K_Settle();
    expect(pending, STATUS_SUCCESS);
    assert(si->ConfigurationHandle == videoConfig && si->Interface.Pipes[0].PipeHandle == &physicalPipe);
    assert(lowerAlternates == 5 && lowerSelects == 1);

    memset(&urb, 0, sizeof(urb));
    urb.UrbControlVendorClassRequest.Hdr.Length = sizeof(urb.UrbControlVendorClassRequest);
    urb.UrbHeader.Function = URB_FUNCTION_CLASS_INTERFACE;
    urb.UrbControlVendorClassRequest.Index = 0x301;  /* UVC entity ID in the high byte */
    expect(compositeSubmit(video->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    expect(compositeSubmit(audio->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    assert(lowerControls == 1);
    dr = &urb.UrbControlDescriptorRequest;
    for (i = 0; i < sizeof(interfaceDescriptors) / sizeof(interfaceDescriptors[0]); ++i) {
        memset(&urb, 0, sizeof(urb));
        dr->Hdr.Length = sizeof(*dr);
        dr->Hdr.Function = interfaceDescriptors[i];
        dr->DescriptorType = 0x22;    /* HID report descriptor */
        dr->TransferBuffer = bytes;
        dr->TransferBufferLength = sizeof(bytes);
        dr->LanguageId = 2;           /* wIndex targets the audio test function */
        expect(compositeSubmit(audio->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
        expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
        dr->Index = 2;
        dr->LanguageId = 0;
        expect(compositeSubmit(audio->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
        dr->LanguageId = 0x102;
        expect(compositeSubmit(audio->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    }
    assert(lowerControls == 3);
    memset(&urb, 0, sizeof(urb));
    urb.UrbControlTransfer.Hdr.Length = sizeof(urb.UrbControlTransfer);
    urb.UrbHeader.Function = URB_FUNCTION_CONTROL_TRANSFER;
    urb.UrbControlTransfer.SetupPacket[1] = USB_REQUEST_SET_CONFIGURATION;
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    {
        TEST_BUS bus = {0};
        ULONG frame = 0;
        expect(compositeBusQuery(video->Self, &bus, 2, STATUS_NOT_SUPPORTED), STATUS_NOT_SUPPORTED);
        assert(!bus.Time && !bus.HighSpeed);
        expect(compositeBusQuery(video->Self, &bus, 1, STATUS_SUCCESS), STATUS_SUCCESS);
        assert(lowerQueries == 2 && bus.Size == sizeof(bus) && bus.Version == 1);
        assert(bus.Context == compositeParent.Pdo && bus.HighSpeed(bus.Context));
        assert(bus.Time(bus.Context, &frame) == STATUS_SUCCESS && frame == 1234);
    }
    memset(&urb, 0, sizeof(urb));
    urb.UrbIsochronousTransfer.Hdr.Length = sizeof(urb.UrbIsochronousTransfer);
    urb.UrbHeader.Function = URB_FUNCTION_ISOCH_TRANSFER;
    urb.UrbIsochronousTransfer.PipeHandle = &physicalPipe;
    urb.UrbIsochronousTransfer.TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    urb.UrbIsochronousTransfer.NumberOfPackets = 2;
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    urb.UrbIsochronousTransfer.NumberOfPackets = 1;
    urb.UrbIsochronousTransfer.PipeHandle = NULL;
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    urb.UrbIsochronousTransfer.PipeHandle = &physicalPipe;
    urb.UrbHeader.Length = FIELD_OFFSET(struct _URB_ISOCH_TRANSFER, NumberOfPackets);
    expect(compositeSubmit(video->Self, &urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    urb.UrbHeader.Length = sizeof(urb.UrbIsochronousTransfer);
    assert(!lowerTransfer);
    pending = compositeSubmit(video->Self, &urb, STATUS_PENDING);
    assert(pending == lowerTransfer);
    K_CancelIrp(pending);
    expect(pending, STATUS_CANCELLED);
    assert(!lowerTransfer);

    {
        /* The controller reports actual bytes separately from packet offsets. */
        UCHAR payload[128] = {0};
        struct _URB_ISOCH_TRANSFER *iso = &urb.UrbIsochronousTransfer;
        iso->TransferBufferLength = sizeof(payload);
        iso->TransferBuffer = payload;
        iso->NumberOfPackets = 1;
        iso->IsoPacket[0].Offset = 64;
        pending = compositeSubmit(video->Self, &urb, STATUS_PENDING);
        assert(pending == lowerTransfer);
        lowerTransfer = NULL;
        assert(IoSetCancelRoutine(pending, NULL) == cancelCompositeTransfer);
        pending->PendingReturned = TRUE;
        pending->IoStatus.Status = STATUS_SUCCESS;
        iso->Hdr.Status = USBD_STATUS_SUCCESS;
        iso->TransferBufferLength = iso->IsoPacket[0].Length = 3;
        iso->IsoPacket[0].Status = USBD_STATUS_SUCCESS;
        payload[64] = 2;
        payload[65] = 0x83;
        IoCompleteRequest(pending, IO_NO_INCREMENT);
        assert(pending->Stack[1].Control & 1);
        assert(strstr(compositeHeader, "headers 1 EOF 1 ERR 0 first length 2 flags 83"));
        expect(pending, STATUS_SUCCESS);
    }

    memset(&urb, 0, sizeof(urb));
    urb.UrbGetCurrentFrameNumber.Hdr.Length = sizeof(urb.UrbGetCurrentFrameNumber);
    urb.UrbHeader.Function = URB_FUNCTION_GET_CURRENT_FRAME_NUMBER;
    expect(compositeSubmit(audio->Self, &urb, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(lowerFrames == 1 && urb.UrbGetCurrentFrameNumber.FrameNumber == 1234);
    departComposite();
    /* During retirement a late dispatch must fail before it reaches the physical PDO. */
    expect(compositeSubmit(video->Self, &urb, STATUS_DEVICE_NOT_CONNECTED), STATUS_DEVICE_NOT_CONNECTED);
    assert(lowerFrames == 1);

    startComposite(ungroupedConfig, TRUE);
    assert(compositeCount == 2 && lowerSelects == 1);
    assert(compositeNodes[0].HostPdo->Function == 3);
    assert(!memcmp(compositeNodes[1].HostPdo->HardwareIds, sparseId, sizeof(sparseId)));
    assert(!memcmp(compositeNodes[1].HostPdo->CompatibleIds, sparseClass, sizeof(sparseClass)));
    departComposite();

    memcpy(malformed, compositeConfig, sizeof(malformed));
    malformed[53] = 1;                /* Overlapping IADs */
    startComposite(malformed, FALSE);
    assert(!compositeCount && !lowerSelects);
    departComposite();

    assert(sizeof(repeatedEndpointConfig) == repeatedEndpointConfig[2]);
    startComposite(repeatedEndpointConfig, TRUE);
    assert(compositeCount == 2 && lowerSelects == 1);
    departComposite();
    memcpy(collision, repeatedEndpointConfig, sizeof(collision));
    collision[36] = 1;               /* The second alternate now belongs to the other function. */
    startComposite(collision, FALSE);
    assert(!compositeCount && !lowerSelects);
    departComposite();

    lowerFailConfiguration = TRUE;
    startComposite(compositeConfig, FALSE);
    assert(compositeCount == 2 && compositeRetired == 2 && !compositeParent.Child && lowerSelects == 1);
    departComposite();
}


enum HC_ACTION { HcPass, HcFail, HcModify, HcPend, HcBadHandle, HcCancelInDispatch };

static enum HC_ACTION hcAction;
static PDEVICE_OBJECT hcLower, hcUpper, hcLowerNext, hcUpperNext;
static PIRP hcOriginal, hcPending;
static unsigned hcSeen[32], hcCount, hcCancelled;
static BOOLEAN hcRemoving, hcRemoved;

static NTSTATUS NTAPI hcBottom(PDEVICE_OBJECT device, PIRP irp)
{
    assert(device == hcController);
    hcSeen[hcCount++] = 3;
    return WhUsbHcDispatch(irp);
}

static VOID NTAPI hcCancel(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    assert(irp == hcPending && irp->Cancel);
    hcPending = NULL;
    ++hcCancelled;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    irp->IoStatus.Status = STATUS_CANCELLED;
    irp->IoStatus.Information = 17;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

static NTSTATUS NTAPI hcLowerCompletion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)context;
    assert(device == hcLower);
    irp->IoStatus.Information = 52;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI hcFilterDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PURB urb = stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB ?
               stack->Parameters.Others.Argument1 : NULL;
    BOOLEAN upper = device == hcUpper;
    KIRQL old;

    assert(irp != hcOriginal && stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL);
    assert(irp->StackCount == (hcController->AttachedDevice->AttachedDevice ? hcUpper->StackSize : hcLower->StackSize) + 1);
    hcSeen[hcCount++] = upper ? 1 : 2;
    if (upper && hcAction == HcFail) {
        irp->IoStatus.Status = STATUS_ACCESS_DENIED;
        irp->IoStatus.Information = 31;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_ACCESS_DENIED;
    }
    if (upper && (hcAction == HcPend || hcAction == HcCancelInDispatch)) {
        assert(!hcPending);
        hcPending = irp;
        IoAcquireCancelSpinLock(&old);
        IoSetCancelRoutine(irp, hcCancel);
        IoMarkIrpPending(irp);
        IoReleaseCancelSpinLock(old);
        if (hcAction == HcCancelInDispatch) K_CancelIrp(hcOriginal);
        return STATUS_PENDING;
    }
    if (urb && urb->UrbHeader.Length >= sizeof(urb->UrbHeader)) {
        assert(urb->UrbHeader.UsbdDeviceHandle == pdo.Self);
        if (upper && hcAction == HcModify) urb->UrbHeader.Function = URB_FUNCTION_GET_CURRENT_FRAME_NUMBER;
        if (!upper && hcAction == HcBadHandle) urb->UrbHeader.UsbdDeviceHandle = hcController;
    }
    if (upper) {
        IoSkipCurrentIrpStackLocation(irp);
        return IoCallDriver(hcUpperNext, irp);
    }
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, hcLowerCompletion, NULL, TRUE, TRUE, TRUE);
    return IoCallDriver(hcLowerNext, irp);
}

static PIRP hcRequest(ULONG code, PVOID parameter, NTSTATUS immediate, BOOLEAN cancelled)
{
    NTSTATUS status;
    hcOriginal = K_NewIrp();
    IoSetNextIrpStackLocation(hcOriginal);
    hcOriginal->Cancel = cancelled;
    status = send(hcOriginal, code, parameter);
    assert(status == immediate);
    return hcOriginal;
}

static void hcExpect(NTSTATUS status, ULONG information)
{
    assert(hcOriginal->Completed == 1 && hcOriginal->IoStatus.Status == status &&
           hcOriginal->IoStatus.Information == information && !AvsIrps);
    K_FreeIrp(hcOriginal);
    hcOriginal = NULL;
}

static void hcFinishPending(void)
{
    PIRP pending = hcPending;
    KIRQL old;
    assert(pending);
    hcPending = NULL;
    IoAcquireCancelSpinLock(&old);
    assert(IoSetCancelRoutine(pending, NULL) == hcCancel);
    IoReleaseCancelSpinLock(old);
    pending->IoStatus.Status = STATUS_SUCCESS;
    pending->IoStatus.Information = 64;
    IoCompleteRequest(pending, IO_NO_INCREMENT);
}

static void hcRemoveThread(void *context)
{
    hcRemoving = TRUE;
    if (context) {
        WhUsbHcDetach(hcLower);
        WhUsbHcDelete(hcUpper);
    } else WhUsbBridgeStop(FALSE);
    hcRemoved = TRUE;
}

static void hcFilterChain(void)
{
    static DRIVER_OBJECT filterDriver;
    static const ULONG codes[] = {
        IOCTL_INTERNAL_USB_GET_PORT_STATUS, IOCTL_INTERNAL_USB_RESET_PORT,
        IOCTL_INTERNAL_USB_CYCLE_PORT, IOCTL_INTERNAL_USB_GET_BUS_INFO, 0
    };
    unsigned i, baseline = AvsReferences;
    ULONG port = 0;
    URB frame = {0};
    WH_USBDEV otherUsb = {0};
    WH_PDO otherPdo = {0};
    PIRP irp;
    PDEVICE_OBJECT hcd = hcController;
    PDEVICE_OBJECT unattached;

    assert(hcd && !hcd->Deleted && hcd->DeviceType == FILE_DEVICE_CONTROLLER &&
           !(hcd->Flags & DO_DEVICE_INITIALIZING));
    busDriver.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = hcBottom;
    filterDriver.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = hcFilterDispatch;
    hcLower = K_NewPdo(&filterDriver);
    hcUpper = K_NewPdo(&filterDriver);
    unattached = K_NewPdo(&filterDriver);
    K_FailAttach = 1;
    assert(!WhUsbHcAttach(hcLower, hcd) && !hcd->AttachedDevice);
    K_FailAttach = 0;
    hcLowerNext = WhUsbHcAttach(hcLower, hcd);
    hcUpperNext = WhUsbHcAttach(hcUpper, hcd);
    assert(hcLowerNext == hcd && hcUpperNext == hcLower);
    assert(!WhUsbHcAttach(hcLower, hcd));
    WhUsbHcDelete(hcd);
    assert(!hcd->Deleted);
    WhUsbRegisterHcFilter(pdo.Self, hcLower);
    WhUsbRegisterHcFilter(hcd, unattached);
    WhUsbRegisterHcFilter(hcd, NULL);
    WhUsbRegisterHcFilter(NULL, hcUpper);
    hcUpper->StackSize = 126;
    assert(!WhUsbHcAttach(unattached, hcd));
    WhUsbRegisterHcFilter(hcd, hcUpper);
    assert(hcRefused == 5 && AvsReferences == baseline);
    hcUpper->StackSize = hcLower->StackSize + 1;

    AvsFailIrpAt = 1;
    hcRequest(IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port, STATUS_SUCCESS, FALSE);
    hcExpect(STATUS_SUCCESS, 0);
    assert(!hcCount && AvsFailIrpAt == 1 && port == (USBD_PORT_ENABLED | USBD_PORT_CONNECTED));
    AvsFailIrpAt = 0;

    irp = K_NewIrp();
    IoGetNextIrpStackLocation(irp)->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    assert(IoCallDriver(hcd, irp) == STATUS_INVALID_DEVICE_REQUEST);
    expect(irp, STATUS_INVALID_DEVICE_REQUEST);
    hcCount = 0;
    WhUsbRegisterHcFilter(hcd, hcLower);
    WhUsbRegisterHcFilter(hcd, hcUpper);
    WhUsbRegisterHcFilter(hcd, hcLower);
    assert(AvsReferences == baseline + 1);

    for (i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
        hcRequest(codes[i], &port, STATUS_PENDING, FALSE);
        hcExpect(i < 3 ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED, 52);
        assert(hcCount == 3 && hcSeen[0] == 1 && hcSeen[1] == 2 && hcSeen[2] == 3);
        hcCount = 0;
    }

    otherPdo.Usb = &otherUsb;
    otherPdo.Self = K_NewPdo(NULL);
    otherUsb.Pdo = &otherPdo;
    otherUsb.Gone = TRUE;
    hcOriginal = K_NewIrp();
    IoSetNextIrpStackLocation(hcOriginal);
    IoGetCurrentIrpStackLocation(hcOriginal)->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    IoGetCurrentIrpStackLocation(hcOriginal)->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_GET_PORT_STATUS;
    IoGetCurrentIrpStackLocation(hcOriginal)->Parameters.Others.Argument1 = &port;
    assert(WhUsbInternalControl(&otherPdo, hcOriginal) == STATUS_PENDING);
    hcExpect(STATUS_SUCCESS, 52);
    assert(!port && hcCount == 3 && hcSeen[0] == 1 && hcSeen[1] == 2 && hcSeen[2] == 3);
    hcCount = 0;
    IoDeleteDevice(otherPdo.Self);

    frame.UrbHeader.Length = sizeof(frame.UrbGetCurrentFrameNumber);
    frame.UrbHeader.Function = 0xffff;
    frame.UrbHeader.UsbdDeviceHandle = &port;
    frame.UrbGetCurrentFrameNumber.FrameNumber = 19;

    hcAction = HcFail;
    hcRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, &frame, STATUS_PENDING, FALSE);
    hcExpect(STATUS_ACCESS_DENIED, 31);
    assert(hcCount == 1 && hcSeen[0] == 1 && frame.UrbGetCurrentFrameNumber.FrameNumber == 19);

    hcAction = HcModify;
    hcCount = 0;
    hcRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, &frame, STATUS_PENDING, FALSE);
    hcExpect(STATUS_SUCCESS, 52);
    assert(hcCount == 3 && hcSeen[0] == 1 && hcSeen[1] == 2 && hcSeen[2] == 3);
    assert(!frame.UrbGetCurrentFrameNumber.FrameNumber &&
           frame.UrbHeader.UsbdDeviceHandle == &port);

    hcAction = HcBadHandle;
    hcRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, &frame, STATUS_PENDING, FALSE);
    hcExpect(STATUS_INVALID_PARAMETER, 52);
    assert(frame.UrbHeader.UsbdDeviceHandle == &port);
    hcAction = HcPass;
    hcRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, NULL, STATUS_PENDING, FALSE);
    hcExpect(STATUS_INVALID_PARAMETER, 52);
    frame.UrbHeader.Length = 2;
    hcRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, &frame, STATUS_PENDING, FALSE);
    hcExpect(STATUS_INVALID_PARAMETER, 52);

    hcCount = 0;
    K_FailAllocAt = 1;
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_INSUFFICIENT_RESOURCES, FALSE);
    hcExpect(STATUS_INSUFFICIENT_RESOURCES, 0);
    AvsFailIrpAt = 1;
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_INSUFFICIENT_RESOURCES, FALSE);
    hcExpect(STATUS_INSUFFICIENT_RESOURCES, 0);
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_CANCELLED, TRUE);
    hcExpect(STATUS_CANCELLED, 0);
    assert(!hcCount && AvsReferences == baseline + 1);

    hcAction = HcPend;
    hcRequest(IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port, STATUS_PENDING, FALSE);
    assert(!hcOriginal->Completed && hcPending && hcCount == 1 &&
           AvsIrps == 1 && AvsReferences == baseline + 3);
    hcFinishPending();
    hcExpect(STATUS_SUCCESS, 64);

    hcRequest(IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port, STATUS_PENDING, FALSE);
    K_CancelIrp(hcOriginal);
    assert(!hcPending && hcCancelled == 1 && hcCount == 2);
    hcExpect(STATUS_CANCELLED, 17);

    hcAction = HcCancelInDispatch;
    hcRequest(IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port, STATUS_PENDING, FALSE);
    assert(!hcPending && hcCancelled == 2 && hcCount == 3);
    hcExpect(STATUS_CANCELLED, 17);

    hcAction = HcPend;
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_PENDING, FALSE);
    K_Spawn("HC filter unload", hcRemoveThread, hcd);
    K_Settle();
    assert(hcRemoving && !hcRemoved && !hcUpper->Deleted && hcLower->AttachedDevice == hcUpper);
    WhUsbRegisterHcFilter(hcd, hcUpper);
    assert(hcRefused == 6);
    assert(!WhUsbHcAttach(unattached, hcd));
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_RESET_PORT, NULL) == STATUS_DEVICE_BUSY);
    expect(irp, STATUS_DEVICE_BUSY);
    hcFinishPending();
    hcExpect(STATUS_SUCCESS, 64);
    K_Settle();
    assert(hcRemoved && hcUpper->Deleted && !hcLower->AttachedDevice && AvsReferences == baseline + 1);
    hcCount = 0;
    hcAction = HcPass;
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_PENDING, FALSE);
    hcExpect(STATUS_SUCCESS, 52);
    assert(hcCount == 2 && hcSeen[0] == 2 && hcSeen[1] == 3);

    hcUpper = unattached;
    hcUpperNext = WhUsbHcAttach(hcUpper, hcd);
    assert(hcUpperNext == hcLower);
    hcCount = 0;
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_PENDING, FALSE);
    hcExpect(STATUS_SUCCESS, 52);
    assert(hcCount == 3 && hcSeen[0] == 1 && hcSeen[1] == 2 && hcSeen[2] == 3);
    WhUsbHcDetach(hcLower);

    WhUsbHcDelete(hcLower);
    assert(!hcLower->Deleted && AvsReferences == baseline + 1);
    WhUsbHcDetach(hcd);
    WhUsbHcDelete(hcLower);
    assert(hcLower->Deleted);
    hcCount = 0;
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_SUCCESS, FALSE);
    hcExpect(STATUS_SUCCESS, 0);
    assert(!hcCount && AvsReferences == baseline);
    WhUsbHcDelete(unattached);
}

static void hcFilterShutdown(void)
{
    static DRIVER_OBJECT filterDriver;
    unsigned baseline = AvsReferences;
    PDEVICE_OBJECT hcd = hcController;
    filterDriver.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = hcFilterDispatch;
    hcLower = K_NewPdo(&filterDriver);
    hcUpper = K_NewPdo(&filterDriver);
    hcLowerNext = WhUsbHcAttach(hcLower, hcd);
    hcUpperNext = WhUsbHcAttach(hcUpper, hcd);
    WhUsbRegisterHcFilter(hcd, hcUpper);
    hcAction = HcPend;
    hcRequest(IOCTL_INTERNAL_USB_RESET_PORT, NULL, STATUS_PENDING, FALSE);
    hcRemoving = hcRemoved = FALSE;
    K_Spawn("HC bridge shutdown", hcRemoveThread, NULL);
    K_Settle();
    assert(hcRemoving && !hcRemoved && !hcd->Deleted && hcPending && !hcOriginal->Completed);
    assert(!WhUsbHcAttach(K_NewPdo(&filterDriver), hcd));
    WhUsbRegisterHcFilter(hcd, hcUpper);
    assert(hcRefused == 7);
    hcFinishPending();
    hcExpect(STATUS_SUCCESS, 64);
    K_Settle();
    assert(hcRemoved && AvsReferences + 1 == baseline && hcDeletePending == hcd);
    WhUsbHcDetach(hcLower);
    WhUsbHcDelete(hcUpper);
    WhUsbHcDetach(hcd);
    WhUsbHcDelete(hcLower);
    assert(!hcDeletePending && hcd->Deleted);
    assert(!WhUsbHcAttach(K_NewPdo(&filterDriver), hcd));
    puts("usb_bridge_test: HC filter registration, routing, cancellation and rundown passed");
}

int main(void)
{
    USBD_PIPE_HANDLE pipe;
    PIRP irp;
    ULONG port;
    URB frame = {0};
    K_Init();
    K_RejectLevelZeroMutex = 1;
    WhUsbBridgeInit();
    assert(WhUsbBridgeStart() == STATUS_OBJECT_NAME_NOT_FOUND && !AvsReferences);
    providerExtension.If = &bridge;
    K_FailCreateDeviceAt = 1;
    assert(WhUsbBridgeStart() == STATUS_INSUFFICIENT_RESOURCES && !AvsReferences && !hcController);
    K_FailCreateDeviceAt = 0;
    assert(WhUsbBridgeStart() == STATUS_SUCCESS && WhUsbIso && AvsReferences == 1);
    assert(WhUsbBridgeStart() == STATUS_SUCCESS && AvsReferences == 1);
    usb.Id = 8;
    usb.Pdo = &pdo;
    pdo.Usb = &usb;
    pdo.Self = K_NewPdo(NULL);
    KeInitializeEvent(&usb.Control, SynchronizationEvent, TRUE);
    KeInitializeSpinLock(&usb.PipeLock);
    busInterface();
    pipe = configure();
    descriptors();
    rawControl();
    classControl();
    isoTransfer(pipe);
    configurationRollback();
    legacyBulkAndReset();
    frame.UrbGetCurrentFrameNumber.Hdr.Length = sizeof(frame.UrbGetCurrentFrameNumber);
    frame.UrbGetCurrentFrameNumber.Hdr.Function = URB_FUNCTION_GET_CURRENT_FRAME_NUMBER;
    frame.UrbGetCurrentFrameNumber.FrameNumber = 40;
    expect(submit(&frame, STATUS_SUCCESS), STATUS_SUCCESS);
    assert(frame.UrbGetCurrentFrameNumber.FrameNumber == 0);
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port) == STATUS_SUCCESS);
    assert(port == (USBD_PORT_ENABLED | USBD_PORT_CONNECTED));
    expect(irp, STATUS_SUCCESS);
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_RESET_PORT, NULL) == STATUS_SUCCESS);
    expect(irp, STATUS_SUCCESS);
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_CYCLE_PORT, NULL) == STATUS_SUCCESS);
    expect(irp, STATUS_SUCCESS);
    usb.Gone = TRUE;
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_CYCLE_PORT, NULL) == STATUS_DEVICE_NOT_CONNECTED);
    expect(irp, STATUS_DEVICE_NOT_CONNECTED);
    usb.Gone = FALSE;
    hcFilterChain();
    hcFilterShutdown();
    assert(startBridge(&bridge));
    ExFreePool(usb.Config);
    arrivalRundown();
    K_Settle();
    WhUsbBridgeStop(FALSE);
    assert(WhUsbBridgeStart() == STATUS_DEVICE_NOT_READY && !AvsReferences);     /* a late start loses */
    negotiation();
    functionPaths();
    compositePaths();
    assert(!AvsReferences && !K_PoolLive() && !K_Violations &&
           !K_SpinLocksHeld() && linksCreated == linkDeletes);
    K_FreeDevices();
    K_Shutdown();
    puts("usb_bridge_test: legacy and function routing, composite USB, selection, iso, bus queries and recovery passed");
    return 0;
}
