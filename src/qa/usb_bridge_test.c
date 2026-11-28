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
#include <stdio.h>

#define ISO_ERROR ((USBD_STATUS)0xc0030000)
extern unsigned AvsReferences;
static WH_USBDEV usb;
static WH_PDO pdo;
static PIRP activeIrp;
static UC_XFER *active, *secondActive;
static UC_ISO_PACKET *packets, *secondPackets;
static UC_FUNCTION_ISO *functionSchedule;
static const UC_CLIENT *client;
static UC_DEVINFO arrivalInfo = {.Id = 81, .Vid = 0x1234, .Pid = 0x5678};
static unsigned arrivalMode, descriptorReads, starts, departures, retired, linkDeletes;
static WH_PDO *arrivingPdo, *functionPdos[2];
static unsigned functionStarts, functionDepartures, failAudio;
static const UC_FUNCTION_CLIENT *functionClient;
struct WH_NODE { WH_PDO *Pdo; };
static WH_NODE node, functionNodes[2];
static WCHAR hardwareIds[] = L"USB\\VID_1234&PID_5678\0";
static WH_DRIVER driver = {.HardwareIds = hardwareIds, .Service = L"usb", .CanAdd = TRUE};
WH_DRIVER *WhDrivers = &driver;

BOOLEAN WhUsbTestStart(const WINUSB_DEV_IF *bridge);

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
static BOOLEAN filterOnly;
BOOLEAN WhDriverIsFunction(WH_DRIVER *d, PCWSTR id)
{
    assert(d == &driver && id && !K_SpinLocksHeld());
    return !filterOnly;
}

void WhLog(const char *format, ...) { (void)format; }
void WhPnpLock(void) {}
void WhPnpUnlock(void) {}

NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING name)
{
    assert(name && name->Length && KeGetCurrentIrql() == PASSIVE_LEVEL);
    ++linkDeletes;
    return STATUS_SUCCESS;
}

void WhNodeDepart(WH_NODE *gone)
{
    if (gone != &node) {
        unsigned side = gone == &functionNodes[1];
        assert(gone == &functionNodes[side] && gone->Pdo == functionPdos[side]);
        assert(((WH_USBDEV *)gone->Pdo->Usb)->Gone);
        assert(!functionPdos[!side] || ((WH_USBDEV *)functionPdos[!side]->Usb)->Gone);
        ++functionDepartures;
        WhUsbRetire(gone->Pdo);
        functionPdos[side] = NULL;
        return;
    }
    assert(gone->Pdo == arrivingPdo);
    assert(((WH_USBDEV *)gone->Pdo->Usb)->Gone);
    ++departures;
    WhUsbRetire(gone->Pdo);
    arrivingPdo = NULL;
}

NTSTATUS WhPnpStartUsb(WH_DRIVER *match, ULONG id, USHORT vid, USHORT pid, USHORT rev,
                       UCHAR cls, UCHAR sub, UCHAR proto, UCHAR speed, ULONG generation)
{
    PDEVICE_OBJECT device;
    WH_PDO *newPdo;
    WH_USBDEV *state;
    (void)rev; (void)cls; (void)sub; (void)proto;
    assert(match == &driver && id == arrivalInfo.Id && vid == arrivalInfo.Vid && pid == arrivalInfo.Pid);
    assert(IoCreateDevice(NULL, sizeof(*newPdo) + sizeof(*state), NULL, 0, 0, FALSE, &device) == STATUS_SUCCESS);
    newPdo = device->DeviceExtension;
    state = (WH_USBDEV *)(newPdo + 1);
    newPdo->Usb = state;
    newPdo->Self = device;
    newPdo->Link[0] = 'L';
    state->Pdo = newPdo;
    state->Id = id;
    state->Speed = speed;
    KeInitializeMutex(&state->Control, 0);
    KeInitializeSpinLock(&state->PipeLock);
    if (arrivalMode == 2) {
        client->Removal(client->Context, id);
        arrivalMode = 0;
    }
    if (!WhUsbPublish(newPdo, generation)) {
        WhUsbRetire(newPdo);
        ++retired;
        return STATUS_DEVICE_NOT_CONNECTED;
    }
    assert(!arrivingPdo && speed == arrivalInfo.Speed);
    ++starts;
    arrivingPdo = newPdo;
    node.Pdo = newPdo;
    newPdo->Node = &node;
    if (arrivalMode == 3) {
        client->Removal(client->Context, id);
        arrivalMode = 0;
    }
    return STATUS_SUCCESS;
}

NTSTATUS WhPnpStartUsbFunction(const UC_FUNCTION_INFO *info)
{
    unsigned side = info->Token.FirstInterface != 0;
    PDEVICE_OBJECT device;
    WH_PDO *newPdo;
    WH_USBDEV *state;
    WCHAR hardware[70], compatible[80];
    assert(!K_SpinLocksHeld());
    if (side && failAudio) return STATUS_INSUFFICIENT_RESOURCES;
    WhUsbBuildIds(&info->Device, &info->Iad, hardware, compatible);
    assert(!memcmp(hardware, side ? L"USB\\VID_046D&PID_094C&REV_0123&MI_02" :
                                   L"USB\\VID_046D&PID_094C&REV_0123&MI_00",
                   sizeof(L"USB\\VID_046D&PID_094C&REV_0123&MI_00")));
    assert(!memcmp(hardware + WhWcsLen(hardware) + 1, side ? L"USB\\VID_046D&PID_094C&MI_02" :
                                                           L"USB\\VID_046D&PID_094C&MI_00",
                   sizeof(L"USB\\VID_046D&PID_094C&MI_00")));
    assert(!memcmp(compatible, side ? L"USB\\Class_01&SubClass_02&Prot_00" :
                                     L"USB\\Class_0E&SubClass_03&Prot_00",
                   sizeof(L"USB\\Class_0E&SubClass_03&Prot_00")));
    assert(IoCreateDevice(NULL, sizeof(*newPdo) + sizeof(*state), NULL, 0, 0, FALSE, &device) == STATUS_SUCCESS);
    newPdo = device->DeviceExtension;
    state = (WH_USBDEV *)(newPdo + 1);
    newPdo->Usb = state;
    newPdo->Self = device;
    newPdo->Link[0] = 'F';
    state->Pdo = newPdo;
    state->Id = info->Device.Id;
    state->Speed = info->Device.Speed;
    KeInitializeMutex(&state->Control, 0);
    KeInitializeSpinLock(&state->PipeLock);
    WhUsbInitFunction(state, info);
    if (!WhUsbPublish(newPdo, 0)) {
        WhUsbRetire(newPdo);
        return STATUS_DEVICE_NOT_CONNECTED;
    }
    assert(!functionPdos[side]);
    functionPdos[side] = newPdo;
    functionNodes[side].Pdo = newPdo;
    newPdo->Node = &functionNodes[side];
    ++functionStarts;
    return STATUS_SUCCESS;
}

static int registerClient(const UC_CLIENT *registered)
{
    client = registered;
    return 0;
}

static int readDescriptor(ULONG id, UCHAR type, UCHAR index, PVOID buffer, ULONG length, PULONG actual)
{
    PUCHAR desc = buffer;
    assert(id == arrivalInfo.Id && type == 1 && index == 0 && length == 18);
    ++descriptorReads;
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
static USB_ENDPOINT_DESCRIPTOR endpoint = {7, 5, 0x81, 1, 0x1380, 1};

static int control(ULONG id, UCHAR type, UCHAR request, USHORT value, USHORT index, PVOID data,
                   USHORT length, ULONG timeout, PULONG actual)
{
    assert(timeout && KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    if (id == arrivalInfo.Id) {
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
    assert(registered == client && !functionClient);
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
    assert(!submissions);
    startIso(&urb, pipe, data);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    expect(submit(&urb, STATUS_INVALID_DEVICE_STATE), STATUS_INVALID_DEVICE_STATE);
    KeLowerIrql(old);
    assert(t->Hdr.Status == USBD_STATUS_REQUEST_FAILED && !submissions);
    mode = 4;
    expect(submit(&urb, STATUS_PENDING), STATUS_DEVICE_BUSY);
    startIso(&urb, pipe, data);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    expect(submit(&urb, STATUS_INVALID_DEVICE_STATE), STATUS_INVALID_DEVICE_STATE);
    KeLowerIrql(old);
    assert(t->Hdr.Status == USBD_STATUS_REQUEST_FAILED && submissions == 1);
    mode = 2;
    startIso(&urb, pipe, data);
    expect(submit(&urb, STATUS_PENDING), STATUS_SUCCESS);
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
        active = first;
        packets = firstPackets;
    }
    completeIso(TRUE);
    expect(irp, STATUS_UNSUCCESSFUL);
    assert(t->ErrorCount == 3 && t->Hdr.Status == USBD_STATUS_ISOCH_REQUEST_FAILED);
    startIso(&urb, pipe, data);
    mode = 3;
    irp = submit(&urb, STATUS_PENDING);
    K_Settle();
    expect(irp, STATUS_CANCELLED);
    assert(cancellations == 1 && t->ErrorCount == 3 && t->IsoPacket[0].Status == USBD_STATUS_CANCELED);
    startIso(&urb, pipe, data);
    mode = 4;
    expect(submit(&urb, STATUS_PENDING), STATUS_DEVICE_BUSY);
    mode = 0;
    startIso(&urb, pipe, data);
    irp = submit(&urb, STATUS_PENDING);
    K_CancelIrp(irp);
    completeIso(FALSE);
    assert(!irp->Completed);
    K_Settle();
    expect(irp, STATUS_CANCELLED);
    assert(cancellations == 1);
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
}

static VOID busInterface(void)
{
    static const GUID guid = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 1, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
    struct {
        USHORT Size, Version;
        PVOID Context;
        VOID (*Reference)(PVOID), (*Dereference)(PVOID);
        VOID (*GetVersion)(PVOID, PUSBD_VERSION_INFORMATION, PULONG);
        NTSTATUS (*Time)(PVOID, PULONG), (*IsoOut)(PVOID, PURB);
        NTSTATUS (*Information)(PVOID, ULONG, PVOID, PULONG, PULONG);
        BOOLEAN (*HighSpeed)(PVOID);
    } bus;
    IO_STACK_LOCATION stack = {0};
    USBD_VERSION_INFORMATION version;
    ULONG capabilities = 1, frame = 81;
    stack.Parameters.QueryInterface.InterfaceType = &guid;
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
    unsigned i;
    PDEVICE_OBJECT retiredDevice;
    arrivalMode = 1;
    client->Arrival(client->Context, &arrivalInfo);
    K_Settle();
    assert(descriptorReads == 2 && starts == 1 && retired == 1 && linkDeletes == 1);
    assert(arrivingPdo && ((WH_USBDEV *)arrivingPdo->Usb)->Speed == UC_SPEED_HIGH);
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
        client->Arrival(client->Context, &arrivalInfo);
        K_Settle();
        assert(arrivingPdo && !arrivingPdo->Self->Deleted);
        retiredDevice = arrivingPdo->Self;
        client->Removal(client->Context, arrivalInfo.Id);
        K_Settle();
        assert(!arrivingPdo && retiredDevice->Deleted);
        if (i % 10 == 9) {
            K_FreeDevices();
            assert(!AvsReferences && !K_PoolLive() && !K_Violations);
            K_Shutdown();
            K_Init();
        }
    }
    assert(starts == 72 && departures == starts && linkDeletes == starts + retired);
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
static int registerFailure, selectFailure, submitFailure;
static unsigned selectedCalls, descriptorMode, functionControls, operations[8], busMode;
static ULONG frameNow = 0xfffffffeUL, scheduledFrame;
static UCHAR functionView[UC_CONFIG_MAX];

static int registerFunctions(ULONG action, const UC_FUNCTION_CLIENT *f)
{
    assert(client && f->Size == sizeof(*f) && f->Interest && f->Arrival && f->Removal);
    if (action == UC_FUNCTION_REGISTER) {
        ++functionsAttempts;
        if (registerFailure) return registerFailure;
        assert(!functionClient);
        functionClient = registeredAddress = f;
    } else {
        assert(action == UC_FUNCTION_UNREGISTER && f == registeredAddress);
        ++functionsUnregisters;
        if (active) cancel(active);
        f->Removal(f->Context, &video.Token);
        f->Removal(f->Context, &audio.Token);
        functionClient = NULL;
    }
    return 0;
}

static void checkVideoToken(const UC_FUNCTION_TOKEN *token)
{
    assert(token->Registration == video.Token.Registration && token->Attachment == video.Token.Attachment &&
           token->FirstInterface == video.Token.FirstInterface && !K_SpinLocksHeld());
}

static void makeView(void)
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
    ULONG i = sizeof(descriptors);
    memcpy(functionView, descriptors, i);
    while (i < sizeof(functionView)) {
        ULONG remaining = sizeof(functionView) - i;
        ULONG bytes = remaining > 200 ? 200 : remaining;
        assert(bytes >= 2);
        functionView[i] = (UCHAR)bytes;
        functionView[i + 1] = 0x24;
        i += bytes;
    }
}

static int functionDescriptor(const UC_FUNCTION_TOKEN *token, UCHAR type, UCHAR index, USHORT language,
                              PVOID data, ULONG len, PULONG actual)
{
    checkVideoToken(token);
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL);
    if (type == 3) {
        assert(index == 2 && language == 0x409 && len == 4);
        memcpy(data, "\x04\x03X\x00", 4);
        *actual = 4;
        return 0;
    }
    assert(type == 2 && index == 0 && language == 0 && len <= sizeof(functionView));
    if (len) memcpy(data, functionView, len);
    if (descriptorMode == 1 && len >= 4) ((PUCHAR)data)[2] = 1;
    if (descriptorMode == 2 && len > 9) --len;
    if (descriptorMode == 3 && len > 52) ((PUCHAR)data)[52] = 0;
    *actual = len;
    return 0;
}

static int selectFunction(const UC_FUNCTION_TOKEN *token, ULONG mode, const UC_FUNCTION_ALT *pairs, ULONG count)
{
    checkVideoToken(token);
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL);
    ++selectedCalls;
    switch (mode) {
    case UC_SELECT_ALL:
        assert(count == 2 && pairs[0].Interface == 0 && pairs[1].Interface == 1 && !pairs[0].Alternate &&
               !pairs[1].Alternate);
        break;
    case UC_SELECT_ONE:
        assert(count == 1 && pairs[0].Interface == 1 && pairs[0].Alternate <= 1);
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
    checkVideoToken(token);
    assert(x->Id == token->Attachment && !x->Private && !active);
    assert(!x->Pad[0] && !x->Pad[1] && !x->Pad[2]);
    if (!iso) {
        assert(x->Endpoint == 0x87 && x->Len == 16);
        x->Actual = 4;
        x->Status = 0;
        x->Complete(x);
        return 0;
    }
    assert(x->Endpoint == 0x81 && x->Len == 48);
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
    checkVideoToken(token);
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL && op->Code >= 1 && op->Code <= 7 &&
           !op->Reserved[0] && !op->Reserved[1] && !op->Reserved[2]);
    ++operations[op->Code];
    if (op->Code <= 4) assert(!port && op->Endpoint == 0x81);
    else assert(!op->Endpoint);
    if (op->Code == UC_OP_PORT_STATUS) *port = UC_PORT_CONNECTED;
    else assert(!port);
    if (op->Code == UC_OP_PORT_RESET) return UC_ERR_TIMEOUT;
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
        assert(WhUsbTestStart(&table) == legacy && WhUsbIso == iso && !functionClient && !functionsAttempts);
        WhUsbBridgeStop(FALSE);
    }
    table = version5();
    registerFailure = UC_ERR_BUSY;
    assert(WhUsbTestStart(&table) && WhUsbIso && !functionClient && functionsAttempts == 1);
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

static USBD_PIPE_HANDLE selectVideo(USBD_PIPE_HANDLE *interrupt, USBD_CONFIGURATION_HANDLE *selectedConfig)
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
    ULONG i;
    makeView();
    config->Hdr.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    config->Hdr.Length = sizeof(selection.Extent);
    config->ConfigurationDescriptor = (PUSB_CONFIGURATION_DESCRIPTOR)functionView;
    first->Length = sizeof(*first);
    second->Length = header;
    second->InterfaceNumber = 1;
    for (i = 1; i <= 3; ++i) {
        descriptorMode = i;
        expect(submit(urb, STATUS_IO_DEVICE_ERROR), STATUS_IO_DEVICE_ERROR);
    }
    descriptorMode = 0;
    second->InterfaceNumber = 0;
    expect(submit(urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
    second->InterfaceNumber = 1;
    assert(!selectedCalls);
    expect(submit(urb, STATUS_SUCCESS), STATUS_SUCCESS);
    handle = config->ConfigurationHandle;
    assert(handle && first->Class == 0x0e && second->Class == 0x0e);
    assert(first->NumberOfPipes == 1 && first->Pipes[0].EndpointAddress == 0x87);
    *interrupt = first->Pipes[0].PipeHandle;
    *selectedConfig = handle;
    change.UrbSelectInterface.Hdr.Function = URB_FUNCTION_SELECT_INTERFACE;
    change.UrbSelectInterface.Hdr.Length = sizeof(change.UrbSelectInterface);
    change.UrbSelectInterface.ConfigurationHandle = handle;
    alternate->Length = sizeof(*alternate);
    alternate->InterfaceNumber = 1;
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
    driver.HardwareIds = wholeOnly;
    assert(WhUsbTestStart(&table) && WhUsbIso && functionClient);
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

    failAudio = 1;
    announcePair();
    assert(functionStarts == 1 && functionDepartures == 1 && !functionPdos[0] && !functionPdos[1]);
    failAudio = 0;
    old = video.Token;
    functionClient->Removal(NULL, &old);
    video.Token.Attachment = video.Device.Id = audio.Token.Attachment = audio.Device.Id = 501;
    announcePair();
    assert(functionStarts == 3 && functionPdos[0] && functionPdos[1]);
    functionClient->Removal(NULL, &old);
    K_Settle();
    assert(functionPdos[0] && functionPdos[1]);

    pdo = *functionPdos[0];
    pipe = selectVideo(&interrupt, &config);
    bulkInterrupt(interrupt, 4);
    functionQueries();
    functionControlsAndRecovery(pipe);
    functionTransfers(pipe);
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
    pipe = selectVideo(&interrupt, &config);
    startIso(&urb, pipe, buffer);
    pending = submit(&urb, STATUS_PENDING);
    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    cycle = portRequest(IOCTL_INTERNAL_USB_CYCLE_PORT, NULL, STATUS_PENDING);
    KeLowerIrql(irql);
    K_Settle();
    expect(cycle, STATUS_SUCCESS);
    expect(pending, STATUS_DEVICE_NOT_CONNECTED);
    assert(!functionPdos[0] && !functionPdos[1] && functionDepartures == 3);
    WhUsbBridgeStop(TRUE);
    K_Settle();
    assert(!functionClient && client && functionsUnregisters == 1);
    WhUsbBridgeStop(FALSE);
    assert(!client);
    driver.HardwareIds = hardwareIds;
}

int main(void)
{
    USBD_PIPE_HANDLE pipe;
    PIRP irp;
    ULONG port;
    URB frame = {0};
    K_Init();
    assert(WhUsbTestStart(&bridge) && WhUsbIso);
    usb.Id = 8;
    usb.Pdo = &pdo;
    pdo.Usb = &usb;
    pdo.Self = K_NewPdo(NULL);
    KeInitializeMutex(&usb.Control, 0);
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
    ExFreePool(usb.Config);
    arrivalRundown();
    K_Settle();
    WhUsbBridgeStop(FALSE);
    negotiation();
    functionPaths();
    assert(!K_PoolLive() && !K_Violations && !K_SpinLocksHeld());
    K_FreeDevices();
    K_Shutdown();
    puts("usb_bridge_test: legacy and function routing, selection, iso, bus queries and recovery passed");
    return 0;
}
