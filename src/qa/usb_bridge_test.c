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
static const UC_CLIENT *client;
static UC_DEVINFO arrivalInfo = {.Id = 81, .Vid = 0x1234, .Pid = 0x5678};
static unsigned arrivalMode, descriptorReads, starts, departures, retired, linkDeletes;
static WH_PDO *arrivingPdo;
struct WH_NODE { WH_PDO *Pdo; };
static WH_NODE node;
static WCHAR hardwareIds[] = L"USB\\VID_1234&PID_5678\0";
static WH_DRIVER driver = {.HardwareIds = hardwareIds, .Service = L"usb", .CanAdd = TRUE};
WH_DRIVER *WhDrivers = &driver;

void WhUsbTestStart(const WINUSB_DEV_IF *bridge);

ULONG WhWcsLen(PCWSTR text)
{
    PCWSTR end = text;
    while (*end) ++end;
    return (ULONG)(end - text);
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
    assert(gone == &node && gone->Pdo == arrivingPdo);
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
static USB_ENDPOINT_DESCRIPTOR endpoint = {7, 5, 0x81, 1, 0x1380, 2};
static PURB contendingIso;

static NTSTATUS send(PIRP irp, ULONG code, PVOID argument);
static VOID expect(PIRP irp, NTSTATUS status);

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

static const WINUSB_DEV_IF bridge = {.Version = 4, .Size = sizeof(bridge), .Control = control,
                                    .Register = registerClient, .GetDescriptor = readDescriptor,
                                    .SubmitIso = submitIso, .Cancel = cancel, .Abort = abortPipe};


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
    IoSetNextIrpStackLocation(irp);
    activeIrp = irp;
    assert(send(irp, IOCTL_INTERNAL_USB_SUBMIT_URB, urb) == expected);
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

int main(void)
{
    USBD_PIPE_HANDLE pipe;
    PIRP irp;
    ULONG port;
    URB frame = {0};
    K_Init();
    WhUsbTestStart(&bridge);
    WhUsbIso = TRUE;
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
    assert(!K_PoolLive() && !K_Violations && !K_SpinLocksHeld());
    K_FreeDevices();
    K_Shutdown();
    puts("usb_bridge_test: raw and class controls, alternate settings, isochronous IN and cancel passed");
    return 0;
}
