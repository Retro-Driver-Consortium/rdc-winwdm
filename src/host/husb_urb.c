/* URB transport for the hosted NT WINUSB PDO.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_HUSB_TEST
#include "../qa/usb_bridge_host/bridge.h"
#else
#include "host.h"
#endif
#include "husb_bridge.h"
#include "hiso.h"
#ifdef _MSC_VER
#include <usbdi.h>
#else
#include <usb.h>
#endif
#include <usbioctl.h>

/* WDK 7.1 inc/api/usb.h names absent from the Windows 2000 DDK. */
#ifndef URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL
#define URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL 0x001E
#endif
#ifndef URB_FUNCTION_SYNC_RESET_PIPE
#define URB_FUNCTION_SYNC_RESET_PIPE 0x0030
#endif
#ifndef URB_FUNCTION_SYNC_CLEAR_STALL
#define URB_FUNCTION_SYNC_CLEAR_STALL 0x0031
#endif
#ifndef USBD_STATUS_ISO_TD_ERROR
#define USBD_STATUS_ISO_TD_ERROR ((USBD_STATUS)0xC0030000L)
#endif

/* Windows 2000 usbdi.h x86 offsets, with the corresponding offsets for
 * the host fixture's native pointer alignment. */
#if defined(_MSC_VER) || defined(WK_HUSB_TEST)
#define WH_USB_OFFSET(tag, field, x86, wide) \
    typedef char WH_USB_ ## field[FIELD_OFFSET(struct tag, field) == (sizeof(PVOID) == 4 ? x86 : wide) ? 1 : -1]
WH_USB_OFFSET(_URB_CONTROL_TRANSFER, SetupPacket, 72, 128);
WH_USB_OFFSET(_URB_CONTROL_VENDOR_OR_CLASS_REQUEST, RequestTypeReservedBits, 72, 128);
WH_USB_OFFSET(_URB_CONTROL_VENDOR_OR_CLASS_REQUEST, Request, 73, 129);
WH_USB_OFFSET(_URB_CONTROL_VENDOR_OR_CLASS_REQUEST, Value, 74, 130);
WH_USB_OFFSET(_URB_CONTROL_VENDOR_OR_CLASS_REQUEST, Index, 76, 132);
WH_USB_OFFSET(_URB_ISOCH_TRANSFER, StartFrame, 72, 128);
WH_USB_OFFSET(_URB_ISOCH_TRANSFER, NumberOfPackets, 76, 132);
WH_USB_OFFSET(_URB_ISOCH_TRANSFER, ErrorCount, 80, 136);
WH_USB_OFFSET(_URB_ISOCH_TRANSFER, IsoPacket, 84, 140);
#undef WH_USB_OFFSET
#endif

/* XP DDK 5.1.2600.1106, inc/ddk/wdm/wxp/usbbusif.h. The 2000
 * DDK used for this build does not declare the version 1 interface. */
static const GUID usbBusInterface = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};

typedef struct {
    USHORT Size, Version;
    PVOID BusContext;
    VOID (NTAPI *InterfaceReference)(PVOID);
    VOID (NTAPI *InterfaceDereference)(PVOID);
    VOID (NTAPI *GetUSBDIVersion)(PVOID, PUSBD_VERSION_INFORMATION, PULONG);
    NTSTATUS (NTAPI *QueryBusTime)(PVOID, PULONG);
    NTSTATUS (NTAPI *SubmitIsoOutUrb)(PVOID, PURB);
    NTSTATUS (NTAPI *QueryBusInformation)(PVOID, ULONG, PVOID, PULONG, PULONG);
    BOOLEAN (NTAPI *IsDeviceHighSpeed)(PVOID);
} WH_USBDI_V1;

#if defined(_MSC_VER)
typedef char WH_USBDI_V1_SIZE[sizeof(WH_USBDI_V1) == 0x24 ? 1 : -1];
#endif

/* The interface keeps its context alive even after the PDO leaves the tree. */
static VOID NTAPI busReference(PVOID context)
{
    WH_USBDEV *u = context;
    ObReferenceObjectByPointer(u->Pdo->Self, 0, NULL, KernelMode);
}

static VOID NTAPI busDereference(PVOID context)
{
    WH_USBDEV *u = context;
    ObDereferenceObject(u->Pdo->Self);
}

static VOID NTAPI busVersion(PVOID context, PUSBD_VERSION_INFORMATION version, PULONG capabilities)
{
    (void)context;
    if (version) {
        version->USBDI_Version = 0x500;
        version->Supported_USB_Version = 0x200;
    }
    if (capabilities) *capabilities = 0;
}

static NTSTATUS NTAPI busTime(PVOID context, PULONG frame)
{
    (void)context;
    (void)frame;
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS NTAPI busIsoOut(PVOID context, PURB urb)
{
    (void)context;
    (void)urb;
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS NTAPI busInformation(PVOID context, ULONG level, PVOID buffer, PULONG length, PULONG actual)
{
    (void)context;
    (void)level;
    (void)buffer;
    (void)length;
    if (actual) *actual = 0;
    return STATUS_NOT_SUPPORTED;
}

static BOOLEAN NTAPI busHighSpeed(PVOID context)
{
    WH_USBDEV *u = context;
    return !u->Gone && u->Speed == UC_SPEED_HIGH;
}

NTSTATUS WhUsbQueryInterface(WH_PDO *pdo, PIO_STACK_LOCATION stack, NTSTATUS unhandled)
{
    USHORT version = stack->Parameters.QueryInterface.Version;
    USHORT size;
    WH_USBDI_V1 *bus;
    WH_USBDEV *u = pdo->Usb;
    if (!stack->Parameters.QueryInterface.InterfaceType ||
        !IsEqualGUID(stack->Parameters.QueryInterface.InterfaceType, &usbBusInterface) || version > 1)
        return unhandled;
    if (!u || u->Gone) return STATUS_DEVICE_NOT_CONNECTED;
    size = (USHORT)(version ? sizeof(*bus) : FIELD_OFFSET(WH_USBDI_V1, IsDeviceHighSpeed));
    bus = (WH_USBDI_V1 *)stack->Parameters.QueryInterface.Interface;
    if (!bus || stack->Parameters.QueryInterface.Size < size) return STATUS_INVALID_PARAMETER;
    bus->Size = size;
    bus->Version = version;
    bus->BusContext = u;
    bus->InterfaceReference = busReference;
    bus->InterfaceDereference = busDereference;
    bus->GetUSBDIVersion = busVersion;
    bus->QueryBusTime = busTime;
    bus->SubmitIsoOutUrb = busIsoOut;
    bus->QueryBusInformation = busInformation;
    if (version) bus->IsDeviceHighSpeed = busHighSpeed;
    bus->InterfaceReference(bus->BusContext);
    return STATUS_SUCCESS;
}

static LONG pipeSequence;

static int pipeEndpoint(WH_USBDEV *u, USBD_PIPE_HANDLE handle, WH_USB_PIPE *out)
{
    ULONG_PTR token = (ULONG_PTR)handle;
    ULONG slot = (ULONG)token & 31;
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    *out = u->Pipes[slot];
    KeReleaseSpinLock(&u->PipeLock, old);
    if (!token || token != out->Token) return -1;
    return (int)((slot & 15) | (slot & 16 ? 0x80 : 0));
}

static VOID clearPipes(WH_USBDEV *u, int interfaceNumber)
{
    ULONG i;
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    for (i = 0; i < 32; ++i)
        if (interfaceNumber < 0 || u->Pipes[i].Interface == interfaceNumber)
            u->Pipes[i].Token = 0;
    KeReleaseSpinLock(&u->PipeLock, old);
}

static VOID publishPipes(WH_USBDEV *u, PUSBD_INTERFACE_INFORMATION info)
{
    ULONG i;
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    for (i = 0; i < info->NumberOfPipes; ++i) {
        PUSBD_PIPE_INFORMATION pipe = &info->Pipes[i];
        ULONG slot = WhIsoEndpoint(pipe->EndpointAddress);
        ULONG serial = (ULONG)WK_ADD_FETCH(&pipeSequence, 1);
        ULONG token = 0x80000000UL | (serial << 5) | slot;
        WH_USB_PIPE *active = &u->Pipes[slot];
        active->Interface = info->InterfaceNumber;
        active->MaximumPacket = pipe->MaximumPacketSize;
        active->Type = (UCHAR)pipe->PipeType;
        active->Interval = pipe->Interval;
        active->Submitted = FALSE;
        active->Token = token;
        pipe->PipeHandle = (USBD_PIPE_HANDLE)(ULONG_PTR)token;
    }
    KeReleaseSpinLock(&u->PipeLock, old);
}

static NTSTATUS reserveIsoFrame(WH_USBDEV *u, ULONG token, PULONG frame)
{
    WH_USB_PIPE *pipe = &u->Pipes[token & 31];
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    if (pipe->Token != token) status = STATUS_INVALID_PARAMETER;
    else if (pipe->IsoSubmitting) status = STATUS_DEVICE_BUSY;
    else {
        /* Serialize through SubmitIso without waiting on a reentrant caller. */
        pipe->IsoSubmitting = TRUE;
        *frame = pipe->NextIsoFrame;
    }
    KeReleaseSpinLock(&u->PipeLock, old);
    return status;
}

static VOID releaseSubmission(WH_USBDEV *u, ULONG token, BOOLEAN iso, ULONG frames, BOOLEAN accepted)
{
    WH_USB_PIPE *pipe = &u->Pipes[token & 31];
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    if (iso) {
        /* Endpoint positions survive pipe reselection. A rejected SubmitIso
         * still consumes its position in submission order. */
        pipe->NextIsoFrame += frames;
        pipe->IsoSubmitting = FALSE;
    }
    if (accepted && pipe->Token == token) pipe->Submitted = TRUE;
    KeReleaseSpinLock(&u->PipeLock, old);
}

static PVOID urbBuffer(PVOID buffer, PMDL mdl)
{
    if (buffer) return buffer;
    return mdl ? MmGetSystemAddressForMdl(mdl) : NULL;
}

static USBD_STATUS usbdStatus(int r)
{
    return r == 0 ? USBD_STATUS_SUCCESS : r == UC_ERR_CANCELLED ? USBD_STATUS_CANCELED :
           r == UC_ERR_NODEV ? USBD_STATUS_DEV_NOT_RESPONDING : USBD_STATUS_STALL_PID;
}

static NTSTATUS ntStatus(int r)
{
    return r == 0 ? STATUS_SUCCESS : r == UC_ERR_CANCELLED ? STATUS_CANCELLED :
           r == UC_ERR_NODEV ? STATUS_DEVICE_NOT_CONNECTED : STATUS_UNSUCCESSFUL;
}

/* endpoint 0: wraps Control with the URB's buffer and result */
static NTSTATUS control(WH_USBDEV *u, PURB urb, UCHAR type, UCHAR request, USHORT value, USHORT index,
                        PVOID buffer, PMDL mdl, PULONG length)
{
    ULONG actual = 0;
    PVOID data = urbBuffer(buffer, mdl);
    int r;
    if (*length && !data) { urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER; return STATUS_INVALID_PARAMETER; }
    if (*length > 0xffff) { urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER; return STATUS_INVALID_PARAMETER; }
    r = u->Gone ? UC_ERR_NODEV : WhUsbInterface->Control(u->Id, type, request, value, index, data, (USHORT)*length, 5000, &actual);
    if (r == 0 && actual > *length) { urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER; return STATUS_DATA_ERROR; }
    *length = r == 0 ? actual : 0;
    urb->UrbHeader.Status = usbdStatus(r);
    return ntStatus(r);
}

static PUSB_INTERFACE_DESCRIPTOR findInterface(PUSB_CONFIGURATION_DESCRIPTOR c, UCHAR number, UCHAR alternate)
{
    PUCHAR p = (PUCHAR)c, end = p + c->wTotalLength;
    while (end - p >= 2 && p[0] >= 2 && p[0] <= end - p) {
        if (p[1] == USB_INTERFACE_DESCRIPTOR_TYPE && p[0] >= 9 && p[2] == number && p[3] == alternate)
            return (PUSB_INTERFACE_DESCRIPTOR)p;
        p += p[0];
    }
    return NULL;
}

#define INTF_HEADER FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes)

/* The USBD request builder uses variable-length interface records, including
 * a header-only record for a zero-bandwidth alternate setting. */
static NTSTATUS fillInterface(PUSB_CONFIGURATION_DESCRIPTOR config,
                              PUSBD_INTERFACE_INFORMATION info, ULONG available)
{
    PUSB_INTERFACE_DESCRIPTOR id;
    PUCHAR p, end;
    ULONG n = 0;
    if (available < INTF_HEADER || info->Length < INTF_HEADER || info->Length > available)
        return STATUS_INVALID_PARAMETER;
    id = config ? findInterface(config, info->InterfaceNumber, info->AlternateSetting) : NULL;
    if (!id || info->Length < INTF_HEADER + id->bNumEndpoints * sizeof(USBD_PIPE_INFORMATION))
        return STATUS_INVALID_PARAMETER;
    info->Class = id->bInterfaceClass;
    info->SubClass = id->bInterfaceSubClass;
    info->Protocol = id->bInterfaceProtocol;
    info->NumberOfPipes = id->bNumEndpoints;
    info->InterfaceHandle = (USBD_INTERFACE_HANDLE)(ULONG_PTR)(0x49000000UL | id->bInterfaceNumber << 8 | id->bAlternateSetting);
    end = (PUCHAR)config + config->wTotalLength;
    for (p = (PUCHAR)id + id->bLength; end - p >= 2 && p[0] >= 2 && p[0] <= end - p && n < id->bNumEndpoints; p += p[0]) {
        PUSB_ENDPOINT_DESCRIPTOR e = (PUSB_ENDPOINT_DESCRIPTOR)p;
        PUSBD_PIPE_INFORMATION pipe = &info->Pipes[n];
        ULONG packet;
        if (p[1] == USB_INTERFACE_DESCRIPTOR_TYPE) break;
        if (p[1] != USB_ENDPOINT_DESCRIPTOR_TYPE || p[0] < 7) continue;
        packet = e->wMaxPacketSize & 0x7ff;
        pipe->PipeType = (USBD_PIPE_TYPE)(e->bmAttributes & 3);
        /* USB 2.0 section 9.6.6 encodes up to three transactions per
         * microframe for high-bandwidth periodic endpoints. */
        if (pipe->PipeType == UsbdPipeTypeIsochronous || pipe->PipeType == UsbdPipeTypeInterrupt) {
            ULONG transactions = 1 + ((e->wMaxPacketSize >> 11) & 3);
            if (transactions > 3) return STATUS_INVALID_PARAMETER;
            packet *= transactions;
        }
        pipe->MaximumPacketSize = (USHORT)packet;
        pipe->EndpointAddress = e->bEndpointAddress;
        pipe->Interval = e->bInterval;
        pipe->PipeHandle = NULL;
        if (!pipe->MaximumTransferSize || pipe->MaximumTransferSize > UC_XFER_MAX) pipe->MaximumTransferSize = UC_XFER_MAX;
        ++n;
    }
    return n == id->bNumEndpoints ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

static NTSTATUS selectConfiguration(WH_USBDEV *u, PURB urb)
{
    PUSB_CONFIGURATION_DESCRIPTOR config, copy = NULL;
    ULONG offset = FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface), pos, zero = 0;
    ULONG bytes = urb->UrbHeader.Length;
    NTSTATUS status;
    if (bytes < offset) return STATUS_INVALID_PARAMETER;
    config = urb->UrbSelectConfiguration.ConfigurationDescriptor;
    urb->UrbSelectConfiguration.ConfigurationHandle = NULL;
    if (config) {
        if (config->bLength < sizeof(*config) || config->wTotalLength < config->bLength ||
            config->bDescriptorType != USB_CONFIGURATION_DESCRIPTOR_TYPE) return STATUS_INVALID_PARAMETER;
        for (pos = offset; pos < bytes;) {
            PUSBD_INTERFACE_INFORMATION info = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)urb + pos);
            status = fillInterface(config, info, bytes - pos);
            if (!NT_SUCCESS(status)) return status;
            pos += info->Length;
        }
        copy = WhAlloc(NonPagedPool, config->wTotalLength);
        if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
        WhCopy(copy, config, config->wTotalLength);
    }
    status = control(u, urb, 0x00, USB_REQUEST_SET_CONFIGURATION,
                     (USHORT)(copy ? copy->bConfigurationValue : 0), 0, NULL, NULL, &zero);
    if (!NT_SUCCESS(status)) { WhFree(copy); return status; }
    WhFree(u->Config);
    u->Config = NULL;
    clearPipes(u, -1);
    for (pos = offset; copy && pos < bytes;) {
        PUSBD_INTERFACE_INFORMATION info = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)urb + pos);
        if (info->AlternateSetting) {
            status = control(u, urb, 0x01, USB_REQUEST_SET_INTERFACE,
                             info->AlternateSetting, info->InterfaceNumber, NULL, NULL, &zero);
            if (!NT_SUCCESS(status)) {
                USBD_STATUS failure = urb->UrbHeader.Status;
                control(u, urb, 0x00, USB_REQUEST_SET_CONFIGURATION, 0, 0, NULL, NULL, &zero);
                urb->UrbHeader.Status = failure;
                WhFree(copy);
                return status;
            }
        }
        pos += info->Length;
    }
    if (copy) {
        u->Config = copy;
        urb->UrbSelectConfiguration.ConfigurationHandle = (USBD_CONFIGURATION_HANDLE)u;
        for (pos = offset; pos < bytes;) {
            PUSBD_INTERFACE_INFORMATION info = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)urb + pos);
            publishPipes(u, info);
            pos += info->Length;
        }
    }
    return STATUS_SUCCESS;
}

static UCHAR recipient(USHORT function)
{
    switch (function) {
    case URB_FUNCTION_VENDOR_INTERFACE: case URB_FUNCTION_CLASS_INTERFACE: case URB_FUNCTION_GET_STATUS_FROM_INTERFACE:
    case URB_FUNCTION_SET_FEATURE_TO_INTERFACE: case URB_FUNCTION_CLEAR_FEATURE_TO_INTERFACE:
    case URB_FUNCTION_GET_DESCRIPTOR_FROM_INTERFACE:
        return 1;
    case URB_FUNCTION_VENDOR_ENDPOINT: case URB_FUNCTION_CLASS_ENDPOINT: case URB_FUNCTION_GET_STATUS_FROM_ENDPOINT:
    case URB_FUNCTION_SET_FEATURE_TO_ENDPOINT: case URB_FUNCTION_CLEAR_FEATURE_TO_ENDPOINT:
    case URB_FUNCTION_GET_DESCRIPTOR_FROM_ENDPOINT:
        return 2;
    case URB_FUNCTION_VENDOR_OTHER: case URB_FUNCTION_CLASS_OTHER: case URB_FUNCTION_GET_STATUS_FROM_OTHER:
    case URB_FUNCTION_SET_FEATURE_TO_OTHER: case URB_FUNCTION_CLEAR_FEATURE_TO_OTHER:
        return 3;
    }
    return 0;
}

/* every URB but bulk / interrupt transfers: PASSIVE_LEVEL */
static NTSTATUS urbPassive(WH_USBDEV *u, PURB urb)
{
    USHORT f = urb->UrbHeader.Function;
    UCHAR r = recipient(f);
    urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER;
    switch (f) {
    case URB_FUNCTION_SELECT_CONFIGURATION:
        return selectConfiguration(u, urb);
    case URB_FUNCTION_SELECT_INTERFACE: {
        PUSBD_INTERFACE_INFORMATION info = &urb->UrbSelectInterface.Interface;
        ULONG offset = FIELD_OFFSET(struct _URB_SELECT_INTERFACE, Interface), zero = 0;
        NTSTATUS status;
        if (urb->UrbHeader.Length < offset || urb->UrbSelectInterface.ConfigurationHandle != (USBD_CONFIGURATION_HANDLE)u)
            return STATUS_INVALID_PARAMETER;
        status = fillInterface(u->Config, info, urb->UrbHeader.Length - offset);
        if (!NT_SUCCESS(status)) return status;
        status = control(u, urb, 0x01, USB_REQUEST_SET_INTERFACE, info->AlternateSetting,
                         info->InterfaceNumber, NULL, NULL, &zero);
        if (NT_SUCCESS(status)) {
            clearPipes(u, info->InterfaceNumber);
            publishPipes(u, info);
        }
        return status;
    }
    case URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE: case URB_FUNCTION_GET_DESCRIPTOR_FROM_INTERFACE:
    case URB_FUNCTION_GET_DESCRIPTOR_FROM_ENDPOINT: {
        struct _URB_CONTROL_DESCRIPTOR_REQUEST *d = &urb->UrbControlDescriptorRequest;
        return control(u, urb, (UCHAR)(0x80 | r), USB_REQUEST_GET_DESCRIPTOR, (USHORT)(d->DescriptorType << 8 | d->Index),
                       d->LanguageId, d->TransferBuffer, d->TransferBufferMDL, &d->TransferBufferLength);
    }
    case URB_FUNCTION_CONTROL_TRANSFER: {
        struct _URB_CONTROL_TRANSFER *t = &urb->UrbControlTransfer;
        PUCHAR sp = t->SetupPacket;
        return control(u, urb, sp[0], sp[1], (USHORT)(sp[2] | sp[3] << 8), (USHORT)(sp[4] | sp[5] << 8),
                       t->TransferBuffer, t->TransferBufferMDL, &t->TransferBufferLength);
    }
    case URB_FUNCTION_VENDOR_DEVICE: case URB_FUNCTION_VENDOR_INTERFACE: case URB_FUNCTION_VENDOR_ENDPOINT:
    case URB_FUNCTION_VENDOR_OTHER: case URB_FUNCTION_CLASS_DEVICE: case URB_FUNCTION_CLASS_INTERFACE:
    case URB_FUNCTION_CLASS_ENDPOINT: case URB_FUNCTION_CLASS_OTHER: {
        struct _URB_CONTROL_VENDOR_OR_CLASS_REQUEST *v = &urb->UrbControlVendorClassRequest;
        ULONG requested;
        NTSTATUS status;
        UCHAR type;
        if (urb->UrbHeader.Length < sizeof(*v)) return STATUS_INVALID_PARAMETER;
        type = (UCHAR)(v->RequestTypeReservedBits | r |
                      (f >= URB_FUNCTION_CLASS_DEVICE && f != URB_FUNCTION_VENDOR_OTHER ? 0x20 : 0x40) |
                      (v->TransferFlags & USBD_TRANSFER_DIRECTION_IN ? 0x80 : 0));
        requested = v->TransferBufferLength;
        status = control(u, urb, type, v->Request, v->Value, v->Index, v->TransferBuffer, v->TransferBufferMDL,
                         &v->TransferBufferLength);
        if (NT_SUCCESS(status) && v->TransferBufferLength < requested &&
            !(v->TransferFlags & USBD_SHORT_TRANSFER_OK)) {
            urb->UrbHeader.Status = USBD_STATUS_ERROR_SHORT_TRANSFER;
            return STATUS_UNSUCCESSFUL;
        }
        return status;
    }
    case URB_FUNCTION_GET_STATUS_FROM_DEVICE: case URB_FUNCTION_GET_STATUS_FROM_INTERFACE:
    case URB_FUNCTION_GET_STATUS_FROM_ENDPOINT: case URB_FUNCTION_GET_STATUS_FROM_OTHER: {
        struct _URB_CONTROL_GET_STATUS_REQUEST *g = &urb->UrbControlGetStatusRequest;
        return control(u, urb, (UCHAR)(0x80 | r), USB_REQUEST_GET_STATUS, 0, g->Index, g->TransferBuffer,
                       g->TransferBufferMDL, &g->TransferBufferLength);
    }
    case URB_FUNCTION_SET_FEATURE_TO_DEVICE: case URB_FUNCTION_SET_FEATURE_TO_INTERFACE:
    case URB_FUNCTION_SET_FEATURE_TO_ENDPOINT: case URB_FUNCTION_SET_FEATURE_TO_OTHER:
    case URB_FUNCTION_CLEAR_FEATURE_TO_DEVICE: case URB_FUNCTION_CLEAR_FEATURE_TO_INTERFACE:
    case URB_FUNCTION_CLEAR_FEATURE_TO_ENDPOINT: case URB_FUNCTION_CLEAR_FEATURE_TO_OTHER: {
        struct _URB_CONTROL_FEATURE_REQUEST *ft = &urb->UrbControlFeatureRequest;
        ULONG zero = 0;
        BOOLEAN set = f == URB_FUNCTION_SET_FEATURE_TO_DEVICE || f == URB_FUNCTION_SET_FEATURE_TO_INTERFACE ||
                      f == URB_FUNCTION_SET_FEATURE_TO_ENDPOINT || f == URB_FUNCTION_SET_FEATURE_TO_OTHER;
        return control(u, urb, r, (UCHAR)(set ? USB_REQUEST_SET_FEATURE : USB_REQUEST_CLEAR_FEATURE), ft->FeatureSelector,
                       ft->Index, NULL, NULL, &zero);
    }
    case URB_FUNCTION_GET_CONFIGURATION: {
        struct _URB_CONTROL_GET_CONFIGURATION_REQUEST *g = &urb->UrbControlGetConfigurationRequest;
        return control(u, urb, 0x80, USB_REQUEST_GET_CONFIGURATION, 0, 0, g->TransferBuffer, g->TransferBufferMDL,
                       &g->TransferBufferLength);
    }
    case URB_FUNCTION_GET_INTERFACE: {
        struct _URB_CONTROL_GET_INTERFACE_REQUEST *g = &urb->UrbControlGetInterfaceRequest;
        return control(u, urb, 0x81, USB_REQUEST_GET_INTERFACE, 0, g->Interface, g->TransferBuffer,
                       g->TransferBufferMDL, &g->TransferBufferLength);
    }
    case URB_FUNCTION_ABORT_PIPE: {
        WH_USB_PIPE pipe;
        int ep;
        if (urb->UrbHeader.Length < sizeof(urb->UrbPipeRequest)) return STATUS_INVALID_PARAMETER;
        ep = pipeEndpoint(u, urb->UrbPipeRequest.PipeHandle, &pipe);
        if (ep < 0) return STATUS_INVALID_PARAMETER;
        if (!u->Gone) WhUsbInterface->Abort(u->Id, (UCHAR)ep);
        urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
        return STATUS_SUCCESS;
    }
    case URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL: case URB_FUNCTION_SYNC_RESET_PIPE:
    case URB_FUNCTION_SYNC_CLEAR_STALL: {
        WH_USB_PIPE pipe;
        int ep;
        ULONG zero = 0;
        if (urb->UrbHeader.Length < sizeof(urb->UrbPipeRequest)) return STATUS_INVALID_PARAMETER;
        ep = pipeEndpoint(u, urb->UrbPipeRequest.PipeHandle, &pipe);
        if (ep < 0) return STATUS_INVALID_PARAMETER;
        if (!u->Gone) WhUsbInterface->Abort(u->Id, (UCHAR)ep);
        if (f == URB_FUNCTION_SYNC_RESET_PIPE) {
            urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        return control(u, urb, 0x02, USB_REQUEST_CLEAR_FEATURE, USB_FEATURE_ENDPOINT_STALL, (USHORT)ep, NULL, NULL, &zero);
    }
    case URB_FUNCTION_GET_CURRENT_FRAME_NUMBER:
        if (urb->UrbHeader.Length < sizeof(urb->UrbGetCurrentFrameNumber)) return STATUS_INVALID_PARAMETER;
        /* Preserve the legacy placeholder for hosted clients of the bridge. */
        urb->UrbGetCurrentFrameNumber.FrameNumber = 0;
        urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
        return STATUS_SUCCESS;
    }
    urb->UrbHeader.Status = USBD_STATUS_INVALID_URB_FUNCTION;
    return STATUS_NOT_SUPPORTED;
}

/* Submit may complete inline. Cancellation is deferred until Submit has
 * returned and retains the transfer until Cancel has stopped using it. */
typedef struct {
    UC_XFER X;
    PIRP Irp;
    PURB Urb;
    BOOLEAN Submitting, Done, Cancelled, CancelQueued, IsoAccepted;
    WORK_QUEUE_ITEM CancelWork;
    ULONG IsoCount;
    ULONG IsoStartFrame;
    UC_ISO_PACKET Iso[1];
} WH_XFER;

static VOID finishXfer(WH_XFER *w)
{
    UC_XFER *x = &w->X;
    PURB urb = w->Urb;
    PIRP irp = w->Irp;
    int result = w->Cancelled ? UC_ERR_CANCELLED : x->Status;
    NTSTATUS status = result == UC_ERR_BUSY ? STATUS_DEVICE_BUSY : ntStatus(result);
    urb->UrbHeader.Status = usbdStatus(result);
    if (w->IsoCount) {
        struct _URB_ISOCH_TRANSFER *t = &urb->UrbIsochronousTransfer;
        ULONG i, errors = 0, bytes = 0;
        BOOLEAN in = (x->Endpoint & 0x80) != 0;
        for (i = 0; i < w->IsoCount; ++i) {
            UC_ISO_PACKET *packet = &w->Iso[i];
            BOOLEAN ok = result == 0 && packet->Status == 0 && packet->Actual <= packet->Length;
            t->IsoPacket[i].Status = ok ? USBD_STATUS_SUCCESS : result == UC_ERR_CANCELLED ? USBD_STATUS_CANCELED :
                                     USBD_STATUS_ISO_TD_ERROR;
            if (in) t->IsoPacket[i].Length = ok ? packet->Actual : 0;
            if (ok) bytes += packet->Actual;
            else ++errors;
        }
        t->ErrorCount = errors;
        if (w->IsoAccepted) t->StartFrame = w->IsoStartFrame;
        if (in) t->TransferBufferLength = bytes;
        if (result == UC_ERR_BUSY) urb->UrbHeader.Status = USBD_STATUS_ERROR_BUSY;
        else if (!result && errors == w->IsoCount) {
            urb->UrbHeader.Status = USBD_STATUS_ISOCH_REQUEST_FAILED;
            status = STATUS_UNSUCCESSFUL;
        }
    } else urb->UrbBulkOrInterruptTransfer.TransferBufferLength = result == 0 ? x->Actual : 0;
    irp->IoStatus.Status = status;
    ExFreePool(w);
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

static VOID NTAPI cancelWorker(PVOID context)
{
    WH_XFER *w = context;
    KIRQL old;
    BOOLEAN done;
    IoAcquireCancelSpinLock(&old);
    done = w->Done;
    IoReleaseCancelSpinLock(old);
    if (!done) WhUsbInterface->Cancel(&w->X);
    IoAcquireCancelSpinLock(&old);
    w->CancelQueued = FALSE;
    done = w->Done;
    IoReleaseCancelSpinLock(old);
    if (done) finishXfer(w);
}

static VOID NTAPI cancelXfer(PDEVICE_OBJECT device, PIRP irp)
{
    WH_XFER *w = (WH_XFER *)irp->Tail.Overlay.DriverContext[0];
    BOOLEAN queue = !w->Submitting;
    (void)device;
    w->Cancelled = TRUE;
    w->CancelQueued = queue;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    if (queue) ExQueueWorkItem(&w->CancelWork, CriticalWorkQueue);
}

static void UC_CALL xferDone(UC_XFER *x)
{
    WH_XFER *w = (WH_XFER *)x;
    KIRQL old;
    BOOLEAN finish;
    IoAcquireCancelSpinLock(&old);
    w->Done = TRUE;
    IoSetCancelRoutine(w->Irp, NULL);
    finish = !w->Submitting && !w->CancelQueued;
    IoReleaseCancelSpinLock(old);
    if (finish) finishXfer(w);
}

static NTSTATUS bulkTransfer(WH_USBDEV *u, PIRP irp, PURB urb)
{
    struct _URB_BULK_OR_INTERRUPT_TRANSFER *t = &urb->UrbBulkOrInterruptTransfer;
    struct _URB_ISOCH_TRANSFER *iso = urb->UrbHeader.Function == URB_FUNCTION_ISOCH_TRANSFER ? &urb->UrbIsochronousTransfer : NULL;
    ULONG length, n = 0, i, offset = FIELD_OFFSET(struct _URB_ISOCH_TRANSFER, IsoPacket);
    int ep, result;
    PVOID data;
    WH_XFER *w;
    WH_USB_PIPE pipe;
    NTSTATUS status;
    ULONG frames = 0;
    KIRQL old;
    BOOLEAN finish, queue;
    urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER;
    if (iso) {
        if (!WhUsbIso) { urb->UrbHeader.Status = USBD_STATUS_INVALID_URB_FUNCTION; return STATUS_NOT_SUPPORTED; }
        if (urb->UrbHeader.Length < offset) return STATUS_INVALID_PARAMETER;
        n = iso->NumberOfPackets;
        if (!n || n > UC_ISO_MAX || n > (urb->UrbHeader.Length - offset) / sizeof(iso->IsoPacket[0]))
            return STATUS_INVALID_PARAMETER;
        if (!(iso->TransferFlags & USBD_START_ISO_TRANSFER_ASAP)) {
            urb->UrbHeader.Status = USBD_STATUS_BAD_START_FRAME;
            return STATUS_NOT_SUPPORTED;
        }
        length = iso->TransferBufferLength;
        data = urbBuffer(iso->TransferBuffer, iso->TransferBufferMDL);
        ep = pipeEndpoint(u, iso->PipeHandle, &pipe);
    } else {
        if (urb->UrbHeader.Length < sizeof(*t)) return STATUS_INVALID_PARAMETER;
        length = t->TransferBufferLength;
        data = urbBuffer(t->TransferBuffer, t->TransferBufferMDL);
        ep = pipeEndpoint(u, t->PipeHandle, &pipe);
    }
    if (ep < 0 || !data || !length || length > UC_XFER_MAX ||
        (iso ? pipe.Type != UsbdPipeTypeIsochronous :
               (pipe.Type != UsbdPipeTypeBulk && pipe.Type != UsbdPipeTypeInterrupt)))
        return STATUS_INVALID_PARAMETER;
    if (u->Gone) { urb->UrbHeader.Status = USBD_STATUS_DEV_NOT_RESPONDING; return STATUS_DEVICE_NOT_CONNECTED; }
    /* WINUSB's v3/v4 client contract permits elevated IRQL only after the
     * first accepted submission on this endpoint. A new pipe starts cold. */
    if (!pipe.Submitted && KeGetCurrentIrql() != PASSIVE_LEVEL) {
        urb->UrbHeader.Status = USBD_STATUS_REQUEST_FAILED;
        return STATUS_INVALID_DEVICE_STATE;
    }
    w = WhAlloc(NonPagedPool, sizeof(*w) + (n ? n - 1 : 0) * sizeof(UC_ISO_PACKET));
    if (!w) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(w, sizeof(*w));
    w->IsoCount = n;
    for (i = 0; i < n; ++i) {
        ULONG off = iso->IsoPacket[i].Offset, end = i + 1 < n ? iso->IsoPacket[i + 1].Offset : length;
        if (off > end || end > length || end - off > pipe.MaximumPacket) {
            ExFreePool(w);
            return STATUS_INVALID_PARAMETER;
        }
        w->Iso[i].Offset = off;
        w->Iso[i].Length = end - off;
        w->Iso[i].Actual = 0;
        w->Iso[i].Status = 0;
    }
    if (iso) {
        status = reserveIsoFrame(u, pipe.Token, &w->IsoStartFrame);
        if (!NT_SUCCESS(status)) {
            ExFreePool(w);
            if (status == STATUS_DEVICE_BUSY) urb->UrbHeader.Status = USBD_STATUS_ERROR_BUSY;
            return status;
        }
        frames = WhIsoFrameSpan(u->Speed, pipe.Interval, n);
    }
    w->X.Id = u->Id;
    w->X.Endpoint = (UCHAR)ep;
    w->X.Buf = data;
    w->X.Len = length;
    w->X.Complete = xferDone;
    w->Irp = irp;
    w->Urb = urb;
    w->Submitting = TRUE;
    ExInitializeWorkItem(&w->CancelWork, cancelWorker, w);
    IoAcquireCancelSpinLock(&old);
    if (irp->Cancel) {
        IoReleaseCancelSpinLock(old);
        if (iso) releaseSubmission(u, pipe.Token, TRUE, 0, FALSE);
        w->Cancelled = TRUE;
        finishXfer(w);
        return STATUS_CANCELLED;
    }
    irp->Tail.Overlay.DriverContext[0] = w;
    IoMarkIrpPending(irp);
    IoSetCancelRoutine(irp, cancelXfer);
    IoReleaseCancelSpinLock(old);
    result = n ? WhUsbInterface->SubmitIso(&w->X, w->Iso, n) : WhUsbInterface->Submit(&w->X);
    if (iso || (!result && !pipe.Submitted))
        releaseSubmission(u, pipe.Token, (BOOLEAN)(iso != NULL), frames, (BOOLEAN)(result == 0));
    IoAcquireCancelSpinLock(&old);
    w->Submitting = FALSE;
    w->IsoAccepted = (BOOLEAN)(iso != NULL && result == 0);
    if (result) {
        w->X.Status = result;
        w->Done = TRUE;
        IoSetCancelRoutine(irp, NULL);
    }
    finish = w->Done;
    queue = !finish && w->Cancelled;
    w->CancelQueued = queue;
    IoReleaseCancelSpinLock(old);
    if (finish) finishXfer(w);
    else if (queue) ExQueueWorkItem(&w->CancelWork, CriticalWorkQueue);
    return STATUS_PENDING;
}

/* the URBs of a higher IRQL than PASSIVE_LEVEL that need endpoint 0: a worker */
typedef struct {
    WORK_QUEUE_ITEM Work;
    WH_USBDEV *Usb;
    PIRP Irp;
    PURB Urb;
} WH_URBWORK;

static NTSTATUS controlUrb(WH_USBDEV *u, PURB urb)
{
    NTSTATUS status;
    USHORT function = urb->UrbHeader.Function;
    if (function != URB_FUNCTION_SELECT_CONFIGURATION && function != URB_FUNCTION_SELECT_INTERFACE)
        return urbPassive(u, urb);
    KeWaitForSingleObject(&u->Control, Executive, KernelMode, FALSE, NULL);
    status = urbPassive(u, urb);
    KeReleaseMutex(&u->Control, FALSE);
    return status;
}

static VOID NTAPI urbWorker(PVOID context)
{
    WH_URBWORK *w = context;
    if (w->Irp->Cancel) {
        w->Urb->UrbHeader.Status = USBD_STATUS_CANCELED;
        w->Irp->IoStatus.Status = STATUS_CANCELLED;
    } else w->Irp->IoStatus.Status = controlUrb(w->Usb, w->Urb);
    IoCompleteRequest(w->Irp, IO_NO_INCREMENT);
    ObDereferenceObject(w->Usb->Pdo->Self);
    ExFreePool(w);
}

/* IRP_MJ_INTERNAL_DEVICE_CONTROL of a USB physical device object (hpnp.c) */
NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    WH_USBDEV *u = pdo->Usb;
    NTSTATUS status;
    irp->IoStatus.Information = 0;
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_INTERNAL_USB_SUBMIT_URB: {
        PURB urb = (PURB)s->Parameters.Others.Argument1;
        if (!urb || !u || urb->UrbHeader.Length < sizeof(urb->UrbHeader)) { status = STATUS_INVALID_PARAMETER; break; }
        if (urb->UrbHeader.Function == URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER ||
            urb->UrbHeader.Function == URB_FUNCTION_ISOCH_TRANSFER) {
            status = bulkTransfer(u, irp, urb);
            /* The transfer path also completes IRPs cancelled before queuing. */
            if (status == STATUS_PENDING || status == STATUS_CANCELLED) return status;
            break;
        }
        if (KeGetCurrentIrql() > PASSIVE_LEVEL) {
            WH_URBWORK *w = WhAlloc(NonPagedPool, sizeof(*w));
            if (!w) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
            w->Usb = u; w->Irp = irp; w->Urb = urb;
            ObReferenceObjectByPointer(pdo->Self, 0, NULL, KernelMode);
            IoMarkIrpPending(irp);
            ExInitializeWorkItem(&w->Work, urbWorker, w);
            ExQueueWorkItem(&w->Work, DelayedWorkQueue);
            return STATUS_PENDING;
        }
        status = controlUrb(u, urb);
        break;
    }
    case IOCTL_INTERNAL_USB_GET_PORT_STATUS:
        if (s->Parameters.Others.Argument1)
            *(PULONG)s->Parameters.Others.Argument1 = u && !u->Gone ? USBD_PORT_ENABLED | USBD_PORT_CONNECTED : 0;
        status = STATUS_SUCCESS;
        break;
    case IOCTL_INTERNAL_USB_RESET_PORT: case IOCTL_INTERNAL_USB_CYCLE_PORT:
        status = u && !u->Gone ? STATUS_SUCCESS : STATUS_DEVICE_NOT_CONNECTED;
        break;
    default:
        status = STATUS_NOT_SUPPORTED;
        break;
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}
