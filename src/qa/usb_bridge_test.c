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
static WH_USBDEV usb;
static WH_PDO pdo;
static PIRP activeIrp;
static UC_XFER *active;
static UC_ISO_PACKET *packets;
static ULONG submissions, cancellations, controls, aborts;
static unsigned mode;
static USBD_CONFIGURATION_HANDLE selected;
static USB_ENDPOINT_DESCRIPTOR endpoint = {7, 5, 0x81, 1, 0x1380, 1};

static int control(ULONG id, UCHAR type, UCHAR request, USHORT value, USHORT index, PVOID data,
                   USHORT length, ULONG timeout, PULONG actual)
{
    assert(id == usb.Id && timeout && KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    ++controls;
    if (request == USB_REQUEST_SET_CONFIGURATION) {
        assert(type == 0 && value <= 1 && !index && !length);
    } else if (request == USB_REQUEST_SET_INTERFACE) {
        assert(type == 1 && value <= 1 && index == 1 && !length);
        if (mode == 1) return -1;
    } else if (type == 2 && request == USB_REQUEST_CLEAR_FEATURE) {
        assert(type == 2 && index == 0x81 && !value && !length);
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
    assert(x);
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
    assert(!active && x->Id == usb.Id && x->Endpoint == 0x81 && x->Len == 48);
    assert(n == 3 && list[0].Length == 16 && list[1].Length == 16 && list[2].Length == 16);
    ++submissions;
    if (mode == 4) return UC_ERR_BUSY;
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
                                    .SubmitIso = submitIso, .Cancel = cancel, .Abort = abortPipe};
const WINUSB_DEV_IF *WhUsbInterface = &bridge;
BOOLEAN WhUsbIso = TRUE;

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
    t->IsoPacket[1].Offset = 16;
    t->IsoPacket[2].Offset = 32;
}

static VOID isoTransfer(USBD_PIPE_HANDLE pipe)
{
    URB urb, request;
    struct _URB_ISOCH_TRANSFER *t = &urb.UrbIsochronousTransfer;
    UCHAR data[48];
    PIRP irp;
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
    mode = 2;
    expect(submit(&urb, STATUS_PENDING), STATUS_SUCCESS);
    assert(t->ErrorCount == 1 && t->TransferBufferLength == 6);
    assert(t->IsoPacket[0].Length == 6 && t->IsoPacket[0].Status == USBD_STATUS_SUCCESS);
    assert(t->IsoPacket[1].Offset == 16 && t->IsoPacket[1].Length == 0 && t->IsoPacket[1].Status == ISO_ERROR);
    assert(t->IsoPacket[2].Length == 0 && t->IsoPacket[2].Status == USBD_STATUS_SUCCESS);
    mode = 0;
    startIso(&urb, pipe, data);
    irp = submit(&urb, STATUS_PENDING);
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
    expect(submit(&request, STATUS_NOT_SUPPORTED), STATUS_NOT_SUPPORTED);
    memset(&request, 0, sizeof(request));
    request.UrbHeader.Function = URB_FUNCTION_SELECT_INTERFACE;
    request.UrbHeader.Length = FIELD_OFFSET(struct _URB_SELECT_INTERFACE, Interface.Pipes);
    request.UrbSelectInterface.ConfigurationHandle = selected;
    request.UrbSelectInterface.Interface.Length = FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes);
    request.UrbSelectInterface.Interface.InterfaceNumber = 1;
    expect(submit(&request, STATUS_SUCCESS), STATUS_SUCCESS);
    startIso(&urb, pipe, data);
    expect(submit(&urb, STATUS_INVALID_PARAMETER), STATUS_INVALID_PARAMETER);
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

int main(void)
{
    USBD_PIPE_HANDLE pipe;
    PIRP irp;
    ULONG port;
    K_Init();
    usb.Id = 8;
    pdo.Usb = &usb;
    KeInitializeMutex(&usb.Control, 0);
    KeInitializeSpinLock(&usb.PipeLock);
    busInterface();
    pipe = configure();
    classControl();
    isoTransfer(pipe);
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_GET_PORT_STATUS, &port) == STATUS_SUCCESS);
    assert(port == (USBD_PORT_ENABLED | USBD_PORT_CONNECTED));
    expect(irp, STATUS_SUCCESS);
    irp = K_NewIrp();
    IoSetNextIrpStackLocation(irp);
    assert(send(irp, IOCTL_INTERNAL_USB_RESET_PORT, NULL) == STATUS_NOT_SUPPORTED);
    expect(irp, STATUS_NOT_SUPPORTED);
    ExFreePool(usb.Config);
    K_Settle();
    assert(!K_PoolLive() && !K_Violations && !K_SpinLocksHeld());
    K_Shutdown();
    puts("usb_bridge_test: class controls, alternate settings, isochronous IN and cancel passed");
    return 0;
}
