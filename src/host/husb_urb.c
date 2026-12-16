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

#ifdef WK_AVSTREAM_TRACE
#define AVS_USB_TRACE(args) WhLog args
#else
#define AVS_USB_TRACE(args) ((void)0)
#endif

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

/* XP DDK 5.1.2600.1106 usb.h status names absent from usbdi.h. */
#ifndef USBD_STATUS_XACT_ERROR
#define USBD_STATUS_XACT_ERROR ((USBD_STATUS)0xC0000011L)
#endif
#ifndef USBD_STATUS_TIMEOUT
#define USBD_STATUS_TIMEOUT ((USBD_STATUS)0xC0006000L)
#endif
#ifndef USBD_STATUS_ISO_NOT_ACCESSED_LATE
#define USBD_STATUS_ISO_NOT_ACCESSED_LATE ((USBD_STATUS)0xC0050000L)
#endif
#ifndef USBD_STATUS_ERROR_BUSY
#define USBD_STATUS_ERROR_BUSY ((USBD_STATUS)0x80000400L)
#endif
#ifndef USBD_STATUS_INSUFFICIENT_RESOURCES
#define USBD_STATUS_INSUFFICIENT_RESOURCES ((USBD_STATUS)0xC0001000L)
#endif

static NTSTATUS functionStatus(int result);
static NTSTATUS functionResult(PURB urb, int result);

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
    WH_USBDEV *u = context;
    NTSTATUS status;
    if (!u->Function.Registration) {
#ifdef WK_USB_BRIDGE_TRACE
        WhLog("host: WINUSB bridge: QueryBusTime unavailable\n");
#endif
        return STATUS_NOT_SUPPORTED;
    }
    if (!frame || ((ULONG_PTR)frame & 3)) return STATUS_INVALID_PARAMETER;
    *frame = 0;
    if (!WhUsbAcquire(u, TRUE)) return STATUS_DEVICE_NOT_CONNECTED;
    status = functionStatus(WhUsbInterface->QueryFunctionFrame(&u->Function, frame));
    WhUsbRelease(TRUE);
    if (!NT_SUCCESS(status)) *frame = 0;
    return status;
}

static NTSTATUS NTAPI busIsoOut(PVOID context, PURB urb)
{
    (void)context;
    (void)urb;
    return STATUS_NOT_SUPPORTED;
}

typedef struct {
    UC_FUNCTION_BUS Header;
    WCHAR Name[UC_BUS_NAME_MAX / sizeof(WCHAR)];
} WH_BUS_SNAPSHOT;

/* USBDI levels 0 and 1 share the two ULONG bandwidth fields. Level 1
 * appends a byte count and the un-terminated name (XP DDK usbbusif.h). */
static NTSTATUS busSnapshot(WH_USBDEV *u, ULONG includeName, WH_BUS_SNAPSHOT *snapshot)
{
    ULONG required = 0;
    int r;
    WhZero(snapshot, sizeof(*snapshot));
    r = WhUsbInterface->QueryFunctionBus(&u->Function, includeName, snapshot,
                                            sizeof(*snapshot), &required);
    if (r) return functionStatus(r);
    if (required < sizeof(snapshot->Header) || snapshot->Header.NameBytes > UC_BUS_NAME_MAX ||
        (snapshot->Header.NameBytes & 1) ||
        required != sizeof(snapshot->Header) + (includeName ? snapshot->Header.NameBytes : 0))
        return STATUS_DATA_ERROR;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI busInformation(PVOID context, ULONG level, PVOID buffer, PULONG length, PULONG actual)
{
    WH_USBDEV *u = context;
    WH_BUS_SNAPSHOT snapshot;
    ULONG capacity, required;
    NTSTATUS status;
    if ((ULONG_PTR)actual & 3) return STATUS_INVALID_PARAMETER;
    if (!u->Function.Registration || level > 1) {
        if (actual) *actual = 0;
        return STATUS_NOT_SUPPORTED;
    }
    if (!length || ((ULONG_PTR)length & 3) || actual == length) return STATUS_INVALID_PARAMETER;
    if (actual) *actual = 0;
    capacity = *length;
    *length = 0;
    if ((capacity && !buffer) || (ULONG_PTR)buffer + capacity < (ULONG_PTR)buffer)
        return STATUS_INVALID_PARAMETER;
    if (!WhUsbAcquire(u, TRUE)) return STATUS_DEVICE_NOT_CONNECTED;
    status = busSnapshot(u, level, &snapshot);
    WhUsbRelease(TRUE);
    if (!NT_SUCCESS(status)) return status;
    required = level ? sizeof(snapshot.Header) + snapshot.Header.NameBytes : 2 * sizeof(ULONG);
    if (actual) *actual = required;
    if (capacity < required) return STATUS_BUFFER_TOO_SMALL;
    WhCopy(buffer, &snapshot, required);
    *length = required;
    return STATUS_SUCCESS;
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

/* A public pipe may be replaced at the same address. Holding an admission
 * reference from handle validation through the provider call prevents a
 * submission for the old selection from reaching the replacement. */
static int beginSubmission(WH_USBDEV *u, USBD_PIPE_HANDLE handle, WH_USB_PIPE *out)
{
    ULONG_PTR token = (ULONG_PTR)handle;
    ULONG slot = (ULONG)token & 31;
    int endpoint = UC_ERR_PARAM;
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    *out = u->Pipes[slot];
    if (u->Gone) endpoint = UC_ERR_NODEV;
    else if (u->ChangingPipes) endpoint = UC_ERR_BUSY;
    else if (token && token == out->Token) {
        if (!u->Submitting++) KeResetEvent(&u->SubmissionsIdle);
        endpoint = (int)((slot & 15) | (slot & 16 ? 0x80 : 0));
    }
    KeReleaseSpinLock(&u->PipeLock, old);
    return endpoint;
}

static void endSubmission(WH_USBDEV *u)
{
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    if (!--u->Submitting) KeSetEvent(&u->SubmissionsIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&u->PipeLock, old);
}

/* The passive control mutex serializes competing changes to the gate. */
static void gateSubmissions(WH_USBDEV *u, BOOLEAN close)
{
    KIRQL old;
    KeAcquireSpinLock(&u->PipeLock, &old);
    u->ChangingPipes = close;
    KeReleaseSpinLock(&u->PipeLock, old);
    if (close) WhWaitForSingleObject(&u->SubmissionsIdle, Executive, KernelMode, FALSE, NULL);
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
    WH_USB_PIPE selection[32];
    ULONG i, count = info->NumberOfPipes;
    UCHAR number = info->InterfaceNumber;
    KIRQL old;
    /* The passive control caller can keep the select URB in paged pool.
     * Publish only the resident endpoint records under PipeLock. */
    WhZero(selection, sizeof(selection));
    for (i = 0; i < count; ++i) {
        PUSBD_PIPE_INFORMATION pipe = &info->Pipes[i];
        ULONG slot = WhIsoEndpoint(pipe->EndpointAddress);
        ULONG serial = (ULONG)WhInterlockedAdd(&pipeSequence, 1);
        ULONG token = 0x80000000UL | (serial << 5) | slot;
        WH_USB_PIPE *selected = &selection[slot];
        selected->Interface = number;
        selected->MaximumPacket = pipe->MaximumPacketSize;
        selected->Type = (UCHAR)pipe->PipeType;
        selected->Interval = pipe->Interval;
        selected->Token = token;
        pipe->PipeHandle = (USBD_PIPE_HANDLE)(ULONG_PTR)token;
    }
    KeAcquireSpinLock(&u->PipeLock, &old);
    for (i = 0; i < sizeof(selection) / sizeof(selection[0]); ++i) {
        WH_USB_PIPE *selected = &selection[i], *active = &u->Pipes[i];
        if (!selected->Token) continue;
        active->Interface = selected->Interface;
        active->MaximumPacket = selected->MaximumPacket;
        active->Type = selected->Type;
        active->Interval = selected->Interval;
        active->Submitted = FALSE;
        active->Token = selected->Token;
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

/* The Windows 2000 DDK MDL flags and extent apply when the WDM client
 * supplies an MDL. A raw TransferBuffer is kernel storage per the URB ABI. */
static PVOID functionBuffer(PVOID buffer, PMDL mdl, ULONG length)
{
    if (mdl) {
        if (!(mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_SOURCE_IS_NONPAGED_POOL)) ||
            length > MmGetMdlByteCount(mdl)) return NULL;
        buffer = MmGetSystemAddressForMdl(mdl);
    }
    if ((ULONG_PTR)buffer + length < (ULONG_PTR)buffer) return NULL;
    return buffer;
}

static NTSTATUS functionStatus(int r)
{
    switch (r) {
    case 0: return STATUS_SUCCESS;
    case UC_ERR_NODEV: return STATUS_DEVICE_NOT_CONNECTED;
    case UC_ERR_CANCELLED: return STATUS_CANCELLED;
    case UC_ERR_PARAM: return STATUS_INVALID_PARAMETER;
    case UC_ERR_NOMEM: return STATUS_INSUFFICIENT_RESOURCES;
    case UC_ERR_BUSY: return STATUS_DEVICE_BUSY;
    case UC_ERR_IO: case UC_ERR_STALL: return STATUS_IO_DEVICE_ERROR;
    case UC_ERR_ACCESS: return STATUS_ACCESS_DENIED;
    case UC_ERR_SHORT_BUFFER: return STATUS_BUFFER_TOO_SMALL;
    case UC_ERR_NOT_SUPPORTED: return STATUS_NOT_SUPPORTED;
    case UC_ERR_TIMEOUT: return STATUS_IO_TIMEOUT;
    }
    return STATUS_UNSUCCESSFUL;
}

static USBD_STATUS functionUsbdStatus(int r)
{
    switch (r) {
    case 0: return USBD_STATUS_SUCCESS;
    case UC_ERR_NODEV: return USBD_STATUS_DEV_NOT_RESPONDING;
    case UC_ERR_CANCELLED: return USBD_STATUS_CANCELED;
    case UC_ERR_PARAM: case UC_ERR_ACCESS: return USBD_STATUS_INVALID_PARAMETER;
    case UC_ERR_NOMEM: return USBD_STATUS_INSUFFICIENT_RESOURCES;
    case UC_ERR_BUSY: return USBD_STATUS_ERROR_BUSY;
    case UC_ERR_IO: return USBD_STATUS_XACT_ERROR;
    case UC_ERR_BAD_FRAME: return USBD_STATUS_BAD_START_FRAME;
    case UC_ERR_LATE: return USBD_STATUS_ISO_NOT_ACCESSED_LATE;
    case UC_ERR_NOT_SUPPORTED: return USBD_STATUS_INVALID_URB_FUNCTION;
    case UC_ERR_TIMEOUT: return USBD_STATUS_TIMEOUT;
    case UC_ERR_STALL: return USBD_STATUS_STALL_PID;
    }
    return USBD_STATUS_REQUEST_FAILED;
}

static NTSTATUS functionResult(PURB urb, int r)
{
    urb->UrbHeader.Status = functionUsbdStatus(r);
    return functionStatus(r);
}

static BOOLEAN memberInterface(WH_USBDEV *u, ULONG number)
{
    return number >= u->Function.FirstInterface && number - u->Function.FirstInterface < u->InterfaceCount;
}

static BOOLEAN activeEndpoint(WH_USBDEV *u, USHORT address)
{
    return !(address & 0xff70) && (address & 15) && u->Pipes[WhIsoEndpoint((UCHAR)address)].Token;
}

static int functionOperation(WH_USBDEV *u, ULONG code, UCHAR endpoint, ULONG *port)
{
    UC_FUNCTION_OPERATION op;
    WhZero(&op, sizeof(op));
    op.Code = code;
    op.Endpoint = endpoint;
    return u->Gone ? UC_ERR_NODEV : WhUsbInterface->FunctionOperation(&u->Function, &op, port);
}

static int functionDescriptor(WH_USBDEV *u, UCHAR type, UCHAR index, USHORT lang, PVOID data, ULONG len, PULONG actual)
{
    int r;
    *actual = 0;
    if (len > UC_CONFIG_MAX || (len && !data)) return UC_ERR_PARAM;
    r = WhUsbInterface->GetFunctionDescriptor(&u->Function, type, index, lang, data, len, actual);
    if (!r && *actual > len) return UC_ERR_IO;
    return r;
}

static NTSTATUS functionControl(WH_USBDEV *u, PURB urb, UCHAR type, UCHAR request, USHORT value,
                                USHORT index, PVOID buffer, PMDL mdl, PULONG length, ULONG setupLength)
{
    UC_FUNCTION_SETUP setup;
    ULONG capacity = *length, actual = 0;
    PVOID data = functionBuffer(buffer, mdl, capacity);
    UCHAR recipient = type & 31;
    int r = UC_ERR_ACCESS;
    *length = 0;
    if (u->Gone) return functionResult(urb, UC_ERR_NODEV);
    if (capacity > UC_CONFIG_MAX || setupLength > capacity || (capacity && !data))
        return functionResult(urb, UC_ERR_PARAM);
    if ((type & 0xe0) == 0x80 && request == USB_REQUEST_GET_DESCRIPTOR) {
        r = recipient == 0 ? functionDescriptor(u, (UCHAR)(value >> 8), (UCHAR)value, index, data, setupLength, &actual) :
                             UC_ERR_NOT_SUPPORTED;
    } else if (type == 0x80 && request == USB_REQUEST_GET_CONFIGURATION) {
        if (value || index || setupLength != 1) r = UC_ERR_PARAM;
        else { *(PUCHAR)data = u->ConfigurationValue; actual = 1; r = 0; }
    } else if (type == 0x81 && request == USB_REQUEST_GET_INTERFACE) {
        if (value || setupLength != 1) r = UC_ERR_PARAM;
        else if (memberInterface(u, index)) {
            *(PUCHAR)data = u->Alternate[index - u->Function.FirstInterface];
            actual = 1;
            r = 0;
        }
    } else if (type == 0x02 && request == USB_REQUEST_CLEAR_FEATURE && value == USB_FEATURE_ENDPOINT_STALL) {
        if (setupLength) r = UC_ERR_PARAM;
        else if (activeEndpoint(u, index)) r = functionOperation(u, UC_OP_CLEAR_STALL, (UCHAR)index, NULL);
    } else if (((type & 0xe0) == 0x80 && request == USB_REQUEST_GET_STATUS && recipient <= 2) ||
               ((type & 0x60) == 0x20 || (type & 0x60) == 0x40)) {
        BOOLEAN standard = !(type & 0x60);
        if (standard && (value || setupLength != 2 || (recipient == 0 && index))) r = UC_ERR_PARAM;
        else if ((recipient == 0 && standard) ||
                 (recipient == 1 && memberInterface(u, standard ? index : (UCHAR)index)) ||
                 (recipient == 2 && activeEndpoint(u, index))) {
            setup.RequestType = type; setup.Request = request; setup.Value = value;
            setup.Index = index; setup.Length = (USHORT)setupLength;
            r = WhUsbInterface->FunctionControl(&u->Function, &setup, data, capacity, 5000, &actual);
            if (!r && actual > setupLength) r = UC_ERR_IO;
        }
    }
    if (!r) *length = actual;
    return functionResult(urb, r);
}

/* endpoint 0: wraps Control with the URB's buffer and result */
static NTSTATUS control(WH_USBDEV *u, PURB urb, UCHAR type, UCHAR request, USHORT value, USHORT index,
                        PVOID buffer, PMDL mdl, PULONG length)
{
    ULONG actual = 0;
    PVOID data;
    int r;
    if (u->Function.Registration)
        return functionControl(u, urb, type, request, value, index, buffer, mdl, length, *length);
    data = urbBuffer(buffer, mdl);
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
                              PUSBD_INTERFACE_INFORMATION info, ULONG available, BOOLEAN write)
{
    PUSB_INTERFACE_DESCRIPTOR id;
    PUCHAR p, end;
    ULONG n = 0;
    if (available < INTF_HEADER || info->Length < INTF_HEADER || info->Length > available)
        return STATUS_INVALID_PARAMETER;
    id = config ? findInterface(config, info->InterfaceNumber, info->AlternateSetting) : NULL;
    if (!id || info->Length < INTF_HEADER + id->bNumEndpoints * sizeof(USBD_PIPE_INFORMATION))
        return STATUS_INVALID_PARAMETER;
    if (write) {
        info->Class = id->bInterfaceClass;
        info->SubClass = id->bInterfaceSubClass;
        info->Protocol = id->bInterfaceProtocol;
        info->NumberOfPipes = id->bNumEndpoints;
        info->InterfaceHandle = (USBD_INTERFACE_HANDLE)(ULONG_PTR)(0x49000000UL | id->bInterfaceNumber << 8 | id->bAlternateSetting);
    }
    end = (PUCHAR)config + config->wTotalLength;
    for (p = (PUCHAR)id + id->bLength; end - p >= 2 && p[0] >= 2 && p[0] <= end - p && n < id->bNumEndpoints; p += p[0]) {
        PUSB_ENDPOINT_DESCRIPTOR e = (PUSB_ENDPOINT_DESCRIPTOR)p;
        PUSBD_PIPE_INFORMATION pipe = &info->Pipes[n];
        ULONG packet;
        USBD_PIPE_TYPE type;
        if (p[1] == USB_INTERFACE_DESCRIPTOR_TYPE) break;
        if (p[1] != USB_ENDPOINT_DESCRIPTOR_TYPE || p[0] < 7) continue;
        packet = e->wMaxPacketSize & 0x7ff;
        type = (USBD_PIPE_TYPE)(e->bmAttributes & 3);
        /* USB 2.0 section 9.6.6 encodes up to three transactions per
         * microframe for high-bandwidth periodic endpoints. */
        if (type == UsbdPipeTypeIsochronous || type == UsbdPipeTypeInterrupt) {
            ULONG transactions = 1 + ((e->wMaxPacketSize >> 11) & 3);
            if (transactions > 3) return STATUS_INVALID_PARAMETER;
            packet *= transactions;
        }
        if (write) {
            pipe->PipeType = type;
            pipe->MaximumPacketSize = (USHORT)packet;
            pipe->EndpointAddress = e->bEndpointAddress;
            pipe->Interval = e->bInterval;
            pipe->PipeHandle = NULL;
            if (!pipe->MaximumTransferSize || pipe->MaximumTransferSize > UC_XFER_MAX) pipe->MaximumTransferSize = UC_XFER_MAX;
        }
        ++n;
    }
    return n == id->bNumEndpoints ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

/* A cached provider view is used to construct public pipe handles. Check
 * the IAD and descriptor extents before making any endpoint address live. */
static BOOLEAN validFunctionView(WH_USBDEV *u, PUSB_CONFIGURATION_DESCRIPTOR c)
{
    UCHAR alternates[UC_FUNCTION_INTERFACES][32], counts[UC_FUNCTION_INTERFACES];
    ULONG endpoints[UC_FUNCTION_INTERFACES], used = 0, expected = 0;
    ULONG member = 0, i;
    PUCHAR p = (PUCHAR)c + c->bLength, end = (PUCHAR)c + c->wTotalLength;
    BOOLEAN haveIad = FALSE, inInterface = FALSE;
    WhZero(alternates, sizeof(alternates));
    WhZero(counts, sizeof(counts));
    WhZero(endpoints, sizeof(endpoints));
    for (; p < end; p += p[0]) {
        if (end - p < 2 || p[0] < 2 || p[0] > end - p) return FALSE;
        switch (p[1]) {
        case USB_CONFIGURATION_DESCRIPTOR_TYPE:
            return FALSE;
        case 11:                           /* USB IAD, section 7.4 of record 0026 */
            if (haveIad || inInterface || p[0] < 8 || p[2] != u->Function.FirstInterface ||
                p[3] != u->InterfaceCount) return FALSE;
            haveIad = TRUE;
            break;
        case USB_INTERFACE_DESCRIPTOR_TYPE: {
            UCHAR alternate, mask;
            if (!haveIad || p[0] < 9 || !memberInterface(u, p[2]) || expected) return FALSE;
            member = p[2] - u->Function.FirstInterface;
            alternate = p[3];
            mask = (UCHAR)(1 << (alternate & 7));
            if ((alternates[member][alternate / 8] & mask) || ++counts[member] > 16 || p[4] > 30)
                return FALSE;
            alternates[member][alternate / 8] |= mask;
            expected = p[4];
            used = 0;
            inInterface = TRUE;
            break;
        }
        case USB_ENDPOINT_DESCRIPTOR_TYPE: {
            ULONG bit, packet, type;
            if (!inInterface || !expected || p[0] < 7 || !(p[2] & 15) || (p[2] & 0x70)) return FALSE;
            bit = 1UL << WhIsoEndpoint(p[2]);
            if ((used & bit) || (endpoints[1 - member] & bit)) return FALSE;
            packet = p[4] | (ULONG)p[5] << 8;
            type = p[3] & 3;
            if (type == UsbdPipeTypeIsochronous || type == UsbdPipeTypeInterrupt) {
                if (!p[6] || p[6] > 16 || !(packet & 0x7ff) || (packet & 0x7ff) > 1024 ||
                    ((packet >> 11) & 3) == 3 || (packet & 0xe000)) return FALSE;
            }
            used |= bit;
            endpoints[member] |= bit;
            --expected;
            break;
        }
        }
    }
    if (expected || !haveIad) return FALSE;
    for (i = 0; i < u->InterfaceCount; ++i)
        if (!(alternates[i][0] & 1)) return FALSE;
    return TRUE;
}

/* The provider returns the function-only view. Stage the nine-byte header
 * before allocating its exact (up to 4096 byte) nonpaged extent. */
static int readFunctionConfig(WH_USBDEV *u, PUSB_CONFIGURATION_DESCRIPTOR *out)
{
    USB_CONFIGURATION_DESCRIPTOR header;
    PUSB_CONFIGURATION_DESCRIPTOR c;
    ULONG actual, n;
    int r;
    *out = NULL;
    WhZero(&header, sizeof(header));
    r = functionDescriptor(u, USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0, &header, sizeof(header), &actual);
    if (r) return r;
    n = header.wTotalLength;
    if (actual != sizeof(header) || header.bLength != sizeof(header) ||
        header.bDescriptorType != USB_CONFIGURATION_DESCRIPTOR_TYPE ||
        n < sizeof(header) || n > UC_CONFIG_MAX || !header.bConfigurationValue ||
        header.bNumInterfaces != u->InterfaceCount) return UC_ERR_IO;
    c = WhAlloc(NonPagedPool, n);
    if (!c) return UC_ERR_NOMEM;
    r = functionDescriptor(u, USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0, c, n, &actual);
    if (r) { WhFree(c); return r; }
    if (actual != n || RtlCompareMemory(c, &header, sizeof(header)) != sizeof(header) ||
        !validFunctionView(u, c)) {
        WhFree(c);
        return UC_ERR_IO;
    }
    *out = c;
    return 0;
}

static NTSTATUS selectFunctionConfiguration(WH_USBDEV *u, PURB urb)
{
    struct _URB_SELECT_CONFIGURATION *request = &urb->UrbSelectConfiguration;
    PUSB_CONFIGURATION_DESCRIPTOR copy = NULL;
    ULONG offset = FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface);
    ULONG bytes = urb->UrbHeader.Length, pos, count = 0, seen = 0;
    UC_FUNCTION_ALT pairs[UC_FUNCTION_INTERFACES];
    NTSTATUS status;
    int r;
    if (bytes < offset) return functionResult(urb, UC_ERR_PARAM);
    if (request->ConfigurationDescriptor) {
        if (request->ConfigurationDescriptor->bLength != sizeof(*copy) ||
            request->ConfigurationDescriptor->bDescriptorType != USB_CONFIGURATION_DESCRIPTOR_TYPE)
            return functionResult(urb, UC_ERR_PARAM);
        r = readFunctionConfig(u, &copy);
        if (r) return functionResult(urb, r);
        if (request->ConfigurationDescriptor->bConfigurationValue != copy->bConfigurationValue) {
            WhFree(copy);
            return functionResult(urb, UC_ERR_PARAM);
        }
        for (pos = offset; pos < bytes;) {
            PUSBD_INTERFACE_INFORMATION info = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)urb + pos);
            ULONG member;
            status = fillInterface(copy, info, bytes - pos, FALSE);
            if (!NT_SUCCESS(status) || !memberInterface(u, info->InterfaceNumber)) break;
            member = info->InterfaceNumber - u->Function.FirstInterface;
            if (seen & (1 << member)) break;
            seen |= 1 << member;
            pairs[count].Interface = info->InterfaceNumber;
            pairs[count++].Alternate = info->AlternateSetting;
            pos += info->Length;
        }
        if (pos != bytes || count != u->InterfaceCount) {
            WhFree(copy);
            return functionResult(urb, UC_ERR_PARAM);
        }
    }
    gateSubmissions(u, TRUE);
    r = u->Gone ? UC_ERR_NODEV : WhUsbInterface->SelectFunctionInterfaces(&u->Function,
                          copy ? UC_SELECT_ALL : UC_DESELECT, copy ? pairs : NULL, count);
    if (!r) {
        WhFree(u->Config);
        u->Config = copy;
        u->ConfigurationValue = copy ? copy->bConfigurationValue : 0;
        request->ConfigurationHandle = copy ? (USBD_CONFIGURATION_HANDLE)u : NULL;
        WhZero(u->Alternate, sizeof(u->Alternate));
        clearPipes(u, -1);
        for (pos = offset; copy && pos < bytes;) {
            PUSBD_INTERFACE_INFORMATION info = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)urb + pos);
            fillInterface(copy, info, bytes - pos, TRUE);
            u->Alternate[info->InterfaceNumber - u->Function.FirstInterface] = info->AlternateSetting;
            publishPipes(u, info);
            pos += info->Length;
        }
    } else WhFree(copy);
    gateSubmissions(u, FALSE);
    return functionResult(urb, r);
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
            status = fillInterface(config, info, bytes - pos, TRUE);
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
    if (u->Function.Registration && u->Gone) return functionResult(urb, UC_ERR_NODEV);
    switch (f) {
    case URB_FUNCTION_SELECT_CONFIGURATION:
        return u->Function.Registration ? selectFunctionConfiguration(u, urb) : selectConfiguration(u, urb);
    case URB_FUNCTION_SELECT_INTERFACE: {
        PUSBD_INTERFACE_INFORMATION info = &urb->UrbSelectInterface.Interface;
        ULONG offset = FIELD_OFFSET(struct _URB_SELECT_INTERFACE, Interface), zero = 0;
        NTSTATUS status;
        if (urb->UrbHeader.Length < offset || urb->UrbSelectInterface.ConfigurationHandle != (USBD_CONFIGURATION_HANDLE)u)
            return STATUS_INVALID_PARAMETER;
        status = fillInterface(u->Config, info, urb->UrbHeader.Length - offset, (BOOLEAN)!u->Function.Registration);
        if (!NT_SUCCESS(status)) return status;
        if (u->Function.Registration) {
            UC_FUNCTION_ALT pair;
            int result;
            if (!memberInterface(u, info->InterfaceNumber)) return functionResult(urb, UC_ERR_ACCESS);
            pair.Interface = info->InterfaceNumber;
            pair.Alternate = info->AlternateSetting;
#ifdef WK_AVSTREAM_TRACE
            if (!pair.Alternate)
                WhLog("host: AVStream USB select-interface alt 0 URB %p waiting for submissions\n", urb);
#endif
            gateSubmissions(u, TRUE);
#ifdef WK_AVSTREAM_TRACE
            if (!pair.Alternate)
                WhLog("host: AVStream USB SelectFunctionInterfaces %p function %p pair %p interface %u alt 0\n",
                      (PVOID)WhUsbInterface->SelectFunctionInterfaces, &u->Function, &pair, (ULONG)pair.Interface);
#endif
            result = u->Gone ? UC_ERR_NODEV :
                     WhUsbInterface->SelectFunctionInterfaces(&u->Function, UC_SELECT_ONE, &pair, 1);
#ifdef WK_AVSTREAM_TRACE
            if (!pair.Alternate)
                WhLog("host: AVStream USB SelectFunctionInterfaces returned URB %p result %d\n", urb, result);
#endif
            if (!result) {
                fillInterface(u->Config, info, urb->UrbHeader.Length - offset, TRUE);
                clearPipes(u, pair.Interface);
                publishPipes(u, info);
                u->Alternate[pair.Interface - u->Function.FirstInterface] = pair.Alternate;
            }
            gateSubmissions(u, FALSE);
            return functionResult(urb, result);
        }
#ifdef WK_AVSTREAM_TRACE
        if (!info->AlternateSetting)
            WhLog("host: AVStream USB SET_INTERFACE URB %p device %p interface %u alt 0\n",
                  urb, u, (ULONG)info->InterfaceNumber);
#endif
        status = control(u, urb, 0x01, USB_REQUEST_SET_INTERFACE, info->AlternateSetting,
                         info->InterfaceNumber, NULL, NULL, &zero);
#ifdef WK_AVSTREAM_TRACE
        if (!info->AlternateSetting)
            WhLog("host: AVStream USB SET_INTERFACE returned URB %p status %08lx\n", urb, (ULONG)status);
#endif
        if (NT_SUCCESS(status)) {
            clearPipes(u, info->InterfaceNumber);
            publishPipes(u, info);
        }
        return status;
    }
    case URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE: case URB_FUNCTION_GET_DESCRIPTOR_FROM_INTERFACE:
    case URB_FUNCTION_GET_DESCRIPTOR_FROM_ENDPOINT: {
        struct _URB_CONTROL_DESCRIPTOR_REQUEST *d = &urb->UrbControlDescriptorRequest;
        if (urb->UrbHeader.Length < sizeof(*d)) return STATUS_INVALID_PARAMETER;
        return control(u, urb, (UCHAR)(0x80 | r), USB_REQUEST_GET_DESCRIPTOR, (USHORT)(d->DescriptorType << 8 | d->Index),
                       d->LanguageId, d->TransferBuffer, d->TransferBufferMDL, &d->TransferBufferLength);
    }
    case URB_FUNCTION_CONTROL_TRANSFER: {
        struct _URB_CONTROL_TRANSFER *t = &urb->UrbControlTransfer;
        PUCHAR sp = t->SetupPacket;
        if (urb->UrbHeader.Length < sizeof(*t)) return STATUS_INVALID_PARAMETER;
        if (u->Function.Registration)
            return functionControl(u, urb, sp[0], sp[1], (USHORT)(sp[2] | sp[3] << 8),
                                   (USHORT)(sp[4] | sp[5] << 8), t->TransferBuffer,
                                   t->TransferBufferMDL, &t->TransferBufferLength, (USHORT)(sp[6] | sp[7] << 8));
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
        if (urb->UrbHeader.Length < sizeof(*g)) return STATUS_INVALID_PARAMETER;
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
        if (urb->UrbHeader.Length < sizeof(*ft)) return STATUS_INVALID_PARAMETER;
        return control(u, urb, r, (UCHAR)(set ? USB_REQUEST_SET_FEATURE : USB_REQUEST_CLEAR_FEATURE), ft->FeatureSelector,
                       ft->Index, NULL, NULL, &zero);
    }
    case URB_FUNCTION_GET_CONFIGURATION: {
        struct _URB_CONTROL_GET_CONFIGURATION_REQUEST *g = &urb->UrbControlGetConfigurationRequest;
        if (urb->UrbHeader.Length < sizeof(*g)) return STATUS_INVALID_PARAMETER;
        return control(u, urb, 0x80, USB_REQUEST_GET_CONFIGURATION, 0, 0, g->TransferBuffer, g->TransferBufferMDL,
                       &g->TransferBufferLength);
    }
    case URB_FUNCTION_GET_INTERFACE: {
        struct _URB_CONTROL_GET_INTERFACE_REQUEST *g = &urb->UrbControlGetInterfaceRequest;
        if (urb->UrbHeader.Length < sizeof(*g)) return STATUS_INVALID_PARAMETER;
        return control(u, urb, 0x81, USB_REQUEST_GET_INTERFACE, 0, g->Interface, g->TransferBuffer,
                       g->TransferBufferMDL, &g->TransferBufferLength);
    }
    case URB_FUNCTION_ABORT_PIPE: {
        WH_USB_PIPE pipe;
        int ep;
        if (urb->UrbHeader.Length < sizeof(urb->UrbPipeRequest)) return STATUS_INVALID_PARAMETER;
        ep = pipeEndpoint(u, urb->UrbPipeRequest.PipeHandle, &pipe);
        if (ep < 0) return STATUS_INVALID_PARAMETER;
        AVS_USB_TRACE(("host: AVStream USB abort pipe device %p URB %p pipe %p endpoint %02x\n",
                       u, urb, urb->UrbPipeRequest.PipeHandle, (ULONG)ep));
        if (u->Function.Registration) {
            int result = functionOperation(u, UC_OP_ABORT, (UCHAR)ep, NULL);
            AVS_USB_TRACE(("host: AVStream USB function abort returned URB %p result %d\n", urb, result));
            return functionResult(urb, result);
        }
        if (!u->Gone) {
            WhUsbInterface->Abort(u->Id, (UCHAR)ep);
            AVS_USB_TRACE(("host: AVStream USB abort returned URB %p\n", urb));
        }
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
        if (u->Function.Registration) {
            ULONG op = f == URB_FUNCTION_SYNC_RESET_PIPE ? UC_OP_RESET_PIPE :
                       f == URB_FUNCTION_SYNC_CLEAR_STALL ? UC_OP_CLEAR_STALL : UC_OP_RESET_CLEAR;
            return functionResult(urb, functionOperation(u, op, (UCHAR)ep, NULL));
        }
        if (!u->Gone) WhUsbInterface->Abort(u->Id, (UCHAR)ep);
        if (f == URB_FUNCTION_SYNC_RESET_PIPE) {
            urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        return control(u, urb, 0x02, USB_REQUEST_CLEAR_FEATURE, USB_FEATURE_ENDPOINT_STALL, (USHORT)ep, NULL, NULL, &zero);
    }
    case URB_FUNCTION_GET_CURRENT_FRAME_NUMBER:
#ifdef WK_USB_BRIDGE_TRACE
        WhLog("host: WINUSB bridge: current-frame URB returns placeholder zero\n");
#endif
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
    PDEVICE_OBJECT Pdo;
    BOOLEAN Function;
    BOOLEAN Submitting, Done, Cancelled, CancelQueued, IsoAccepted;
    WORK_QUEUE_ITEM CancelWork;
    ULONG IsoCount, IsoStartFrame;
    UC_FUNCTION_ISO Schedule;
    UC_ISO_PACKET Iso[1];
} WH_XFER;

static VOID finishXfer(WH_XFER *w)
{
    UC_XFER *x = &w->X;
    PURB urb = w->Urb;
    PIRP irp = w->Irp;
    PDEVICE_OBJECT pdo = w->Pdo;
    BOOLEAN function = w->Function;
    int result = !w->Function && w->Cancelled ? UC_ERR_CANCELLED : x->Status;
    NTSTATUS status;
    if (w->Function) status = functionResult(urb, result);
    else {
        status = result == UC_ERR_BUSY ? STATUS_DEVICE_BUSY : ntStatus(result);
        urb->UrbHeader.Status = usbdStatus(result);
    }
    if (w->IsoCount) {
        struct _URB_ISOCH_TRANSFER *t = &urb->UrbIsochronousTransfer;
        ULONG i, errors = 0, bytes = 0;
        BOOLEAN in = (x->Endpoint & 0x80) != 0;
        for (i = 0; i < w->IsoCount; ++i) {
            UC_ISO_PACKET *packet = &w->Iso[i];
            BOOLEAN ok;
            if (w->Function) {
                int packetResult = result == UC_ERR_LATE ? UC_ERR_LATE : packet->Status;
                if (!packetResult && packet->Actual > packet->Length) packetResult = UC_ERR_IO;
                ok = packetResult == 0;
                t->IsoPacket[i].Status = functionUsbdStatus(packetResult);
                t->IsoPacket[i].Length = packet->Actual <= packet->Length && result != UC_ERR_LATE ?
                                         packet->Actual : 0;
            } else {
                ok = result == 0 && packet->Status == 0 && packet->Actual <= packet->Length;
                t->IsoPacket[i].Status = ok ? USBD_STATUS_SUCCESS : result == UC_ERR_CANCELLED ? USBD_STATUS_CANCELED :
                                         USBD_STATUS_ISO_TD_ERROR;
                if (in) t->IsoPacket[i].Length = ok ? packet->Actual : 0;
            }
            if (ok) bytes += packet->Actual;
            else ++errors;
        }
        t->ErrorCount = errors;
        if (function && (w->Schedule.ResultFlags & UC_ISO_FRAME_VALID)) t->StartFrame = w->Schedule.ActualFrame;
        else if (w->IsoAccepted) t->StartFrame = w->IsoStartFrame;
        if (in || function) t->TransferBufferLength = bytes;
        if (!function && result == UC_ERR_BUSY) urb->UrbHeader.Status = USBD_STATUS_ERROR_BUSY;
        if (!result && errors == w->IsoCount) {
            urb->UrbHeader.Status = USBD_STATUS_ISOCH_REQUEST_FAILED;
            status = STATUS_UNSUCCESSFUL;
        }
    } else {
        if (w->Function && !result && x->Actual > x->Len) status = functionResult(urb, result = UC_ERR_IO);
        urb->UrbBulkOrInterruptTransfer.TransferBufferLength = result == 0 ? x->Actual : 0;
    }
    irp->IoStatus.Status = status;
#ifdef WK_AVSTREAM_TRACE
    if (result == UC_ERR_CANCELLED)
        WhLog("host: AVStream USB cancelled transfer ExFreePool %p IRP %p URB %p\n", w, irp, urb);
#endif
    ExFreePool(w);
    WhUsbTransferDone(function);
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    ObDereferenceObject(pdo);
}

static VOID NTAPI cancelWorker(PVOID context)
{
    WH_XFER *w = context;
    KIRQL old;
    BOOLEAN done;
    IoAcquireCancelSpinLock(&old);
    done = w->Done;
    IoReleaseCancelSpinLock(old);
    /* A PDO going away can still cancel while its client is registered.
     * During bridge stop the unregister call takes over that rundown. */
    if (!done && WhUsbAcquire(NULL, w->Function)) {
        WhUsbInterface->Cancel(&w->X);
        WhUsbRelease(w->Function);
    }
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
    ULONG flags;
    int ep, result;
    PVOID data, buffer;
    PMDL mdl;
    USBD_PIPE_HANDLE handle;
    WH_XFER *w;
    WH_USB_PIPE pipe;
    NTSTATUS status;
    ULONG frames = 0;
    KIRQL old;
    BOOLEAN finish, queue, function = u->Function.Registration != 0;
    BOOLEAN legacyIso = iso && !function;
    urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER;
    if (iso) {
        if (!WhUsbIso) { urb->UrbHeader.Status = USBD_STATUS_INVALID_URB_FUNCTION; return STATUS_NOT_SUPPORTED; }
        if (urb->UrbHeader.Length < offset) return STATUS_INVALID_PARAMETER;
        n = iso->NumberOfPackets;
        if (!n || n > UC_ISO_MAX || n > (urb->UrbHeader.Length - offset) / sizeof(iso->IsoPacket[0]))
            return STATUS_INVALID_PARAMETER;
        if (!function && !(iso->TransferFlags & USBD_START_ISO_TRANSFER_ASAP)) {
#ifdef WK_USB_BRIDGE_TRACE
            WhLog("host: WINUSB bridge: refused scheduled isochronous URB, start frame %u\n", iso->StartFrame);
#endif
            urb->UrbHeader.Status = USBD_STATUS_BAD_START_FRAME;
            return STATUS_NOT_SUPPORTED;
        }
        length = iso->TransferBufferLength;
        buffer = iso->TransferBuffer;
        mdl = iso->TransferBufferMDL;
        handle = iso->PipeHandle;
        flags = iso->TransferFlags;
    } else {
        if (urb->UrbHeader.Length < sizeof(*t)) return STATUS_INVALID_PARAMETER;
        length = t->TransferBufferLength;
        buffer = t->TransferBuffer;
        mdl = t->TransferBufferMDL;
        handle = t->PipeHandle;
        flags = t->TransferFlags;
    }
    if (!length || length > UC_XFER_MAX) return STATUS_INVALID_PARAMETER;
    data = function ? functionBuffer(buffer, mdl, length) : urbBuffer(buffer, mdl);
    if (!data) return STATUS_INVALID_PARAMETER;
    ep = function ? beginSubmission(u, handle, &pipe) : pipeEndpoint(u, handle, &pipe);
    if (ep < 0) return function ? functionResult(urb, ep) : STATUS_INVALID_PARAMETER;
    if ((iso ? pipe.Type != UsbdPipeTypeIsochronous :
               (pipe.Type != UsbdPipeTypeBulk && pipe.Type != UsbdPipeTypeInterrupt)) ||
        (function && ((flags & USBD_TRANSFER_DIRECTION_IN) != 0) != ((ep & 0x80) != 0))) {
        if (function) endSubmission(u);
        return STATUS_INVALID_PARAMETER;
    }
    if (u->Gone) {
        if (function) endSubmission(u);
        urb->UrbHeader.Status = USBD_STATUS_DEV_NOT_RESPONDING;
        return STATUS_DEVICE_NOT_CONNECTED;
    }
    if (!pipe.Submitted && KeGetCurrentIrql() != PASSIVE_LEVEL) {
#ifdef WK_USB_BRIDGE_TRACE
        if (iso && !function) WhLog("host: WINUSB bridge: refused first isochronous URB above PASSIVE_LEVEL\n");
#endif
        if (function) endSubmission(u);
        urb->UrbHeader.Status = USBD_STATUS_REQUEST_FAILED;
        return STATUS_INVALID_DEVICE_STATE;
    }
    w = WhAlloc(NonPagedPool, sizeof(*w) + (n ? n - 1 : 0) * sizeof(UC_ISO_PACKET));
    if (!w) {
        if (function) endSubmission(u);
        return function ? functionResult(urb, UC_ERR_NOMEM) : STATUS_INSUFFICIENT_RESOURCES;
    }
    WhZero(w, sizeof(*w));
    w->Function = function;
    w->IsoCount = n;
    if (function && iso) {
        w->Schedule.Flags = flags & USBD_START_ISO_TRANSFER_ASAP ? UC_ISO_ASAP : 0;
        w->Schedule.RequestedFrame = w->Schedule.Flags ? 0 : iso->StartFrame;
        w->Schedule.PacketCount = n;
        w->Schedule.Packets = w->Iso;
    }
    for (i = 0; i < n; ++i) {
        ULONG off = iso->IsoPacket[i].Offset, end = i + 1 < n ? iso->IsoPacket[i + 1].Offset : length;
        if (off > end || end > length || end - off > pipe.MaximumPacket) {
            if (function) endSubmission(u);
            ExFreePool(w);
            return STATUS_INVALID_PARAMETER;
        }
        w->Iso[i].Offset = off;
        w->Iso[i].Length = end - off;
        w->Iso[i].Actual = 0;
        w->Iso[i].Status = function ? UC_ERR_IO : 0;
    }
    if (legacyIso) {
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
    w->Pdo = u->Pdo->Self;
    WhUsbTransferStart(function);
    ObReferenceObjectByPointer(w->Pdo, 0, NULL, KernelMode);
    w->Submitting = TRUE;
    ExInitializeWorkItem(&w->CancelWork, cancelWorker, w);
    IoAcquireCancelSpinLock(&old);
    if (irp->Cancel) {
        IoReleaseCancelSpinLock(old);
        if (legacyIso) releaseSubmission(u, pipe.Token, TRUE, 0, FALSE);
        w->Cancelled = TRUE;
        w->X.Status = UC_ERR_CANCELLED;
        for (i = 0; function && i < n; ++i) w->Iso[i].Status = UC_ERR_CANCELLED;
        if (function) endSubmission(u);
        WhUsbRelease(function);
        finishXfer(w);
        return STATUS_CANCELLED;
    }
    irp->Tail.Overlay.DriverContext[0] = w;
    IoMarkIrpPending(irp);
    IoSetCancelRoutine(irp, cancelXfer);
    IoReleaseCancelSpinLock(old);
    if (function) result = WhUsbInterface->SubmitFunction(&u->Function, &w->X, n ? &w->Schedule : NULL);
    else result = n ? WhUsbInterface->SubmitIso(&w->X, w->Iso, n) : WhUsbInterface->Submit(&w->X);
    if (legacyIso || (!result && !pipe.Submitted))
        releaseSubmission(u, pipe.Token, legacyIso, frames, (BOOLEAN)(result == 0));
    if (function) endSubmission(u);
    IoAcquireCancelSpinLock(&old);
    w->Submitting = FALSE;
    w->IsoAccepted = legacyIso && !result;
    if (result) {
        w->X.Status = result;
        for (i = 0; function && i < n; ++i) {
            w->Iso[i].Actual = 0;
            w->Iso[i].Status = result;
        }
        w->Done = TRUE;
        IoSetCancelRoutine(irp, NULL);
    }
    finish = w->Done;
    queue = !finish && w->Cancelled;
    w->CancelQueued = queue;
    IoReleaseCancelSpinLock(old);
    WhUsbRelease(function);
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
    if (!u->Function.Registration && function != URB_FUNCTION_SELECT_CONFIGURATION &&
        function != URB_FUNCTION_SELECT_INTERFACE) return urbPassive(u, urb);
    WhWaitForSingleObject(&u->Control, Executive, KernelMode, FALSE, NULL);
    status = urbPassive(u, urb);
    KeSetEvent(&u->Control, IO_NO_INCREMENT, FALSE);
    return status;
}

/* usbioctl.h: these kernel requests use Argument1, including GET_BUS_INFO.
 * Cycle can cause removal while its initiating IRP still owns the PDO. */
static NTSTATUS functionIoctl(WH_USBDEV *u, PIO_STACK_LOCATION s)
{
    PVOID out = s->Parameters.Others.Argument1;
    ULONG code = s->Parameters.DeviceIoControl.IoControlCode;
    ULONG port = 0;
    NTSTATUS status;
    if (code == IOCTL_INTERNAL_USB_GET_BUS_INFO) {
        USB_BUS_NOTIFICATION *notification = out;
        WH_BUS_SNAPSHOT snapshot;
        if (!out || ((ULONG_PTR)out & 3)) return STATUS_INVALID_PARAMETER;
        if (u->Gone) return STATUS_DEVICE_NOT_CONNECTED;
        status = busSnapshot(u, 0, &snapshot);
        if (NT_SUCCESS(status)) {
            notification->NotificationType = AcquireBusInfo;
            notification->TotalBandwidth = snapshot.Header.TotalBitsPerSecond;
            notification->ConsumedBandwidth = snapshot.Header.ConsumedBitsPerSecond;
            notification->ControllerNameLength = snapshot.Header.NameBytes;
        }
        return status;
    }
    if (code == IOCTL_INTERNAL_USB_GET_PORT_STATUS) {
        if (!out || ((ULONG_PTR)out & 3)) return STATUS_INVALID_PARAMETER;
        *(PULONG)out = 0;
        status = functionStatus(functionOperation(u, UC_OP_PORT_STATUS, 0, &port));
        if (NT_SUCCESS(status))
            *(PULONG)out = (port & UC_PORT_CONNECTED ? USBD_PORT_CONNECTED : 0) |
                           (port & UC_PORT_ENABLED ? USBD_PORT_ENABLED : 0);
        return status;
    }
    return functionStatus(functionOperation(u, code == IOCTL_INTERNAL_USB_RESET_PORT ?
                                            UC_OP_PORT_RESET : UC_OP_PORT_CYCLE, 0, NULL));
}

#ifdef WK_AVSTREAM_TRACE
static const char *closeUrbName(PURB urb)
{
    if (urb->UrbHeader.Function == URB_FUNCTION_ABORT_PIPE) return "abort pipe";
    if (urb->UrbHeader.Function == URB_FUNCTION_SELECT_INTERFACE &&
        urb->UrbHeader.Length >= FIELD_OFFSET(struct _URB_SELECT_INTERFACE, Interface) + INTF_HEADER &&
        !urb->UrbSelectInterface.Interface.AlternateSetting)
        return "select-interface alt 0";
    return NULL;
}
#endif

static NTSTATUS passiveRequest(WH_USBDEV *u, PIRP irp, PURB urb)
{
    if (urb) {
#ifdef WK_AVSTREAM_TRACE
        const char *name = closeUrbName(urb);
        if (name) {
            NTSTATUS status;
            WhLog("host: AVStream USB %s enter device %p IRP %p URB %p\n", name, u, irp, urb);
            status = controlUrb(u, urb);
            WhLog("host: AVStream USB %s exit URB %p status %08lx USBD %08lx\n",
                  name, urb, (ULONG)status, (ULONG)urb->UrbHeader.Status);
            return status;
        }
#endif
        return controlUrb(u, urb);
    }
    return functionIoctl(u, IoGetCurrentIrpStackLocation(irp));
}

static VOID NTAPI urbWorker(PVOID context)
{
    WH_URBWORK *w = context;
#ifdef WK_AVSTREAM_TRACE
    const char *name = w->Urb ? closeUrbName(w->Urb) : NULL;
#endif
    if (w->Irp->Cancel) {
        if (w->Urb) w->Urb->UrbHeader.Status = USBD_STATUS_CANCELED;
        w->Irp->IoStatus.Status = STATUS_CANCELLED;
    } else w->Irp->IoStatus.Status = passiveRequest(w->Usb, w->Irp, w->Urb);
    WhUsbRelease((BOOLEAN)(w->Usb->Function.Registration != 0));
    w->Irp->IoStatus.Information = 0;
    IoCompleteRequest(w->Irp, IO_NO_INCREMENT);
    ObDereferenceObject(w->Usb->Pdo->Self);
#ifdef WK_AVSTREAM_TRACE
    if (name) WhLog("host: AVStream USB %s worker ExFreePool %p\n", name, w);
#endif
    ExFreePool(w);
}

static NTSTATUS dispatchPassive(WH_USBDEV *u, PIRP irp, PURB urb)
{
    WH_URBWORK *w;
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) return passiveRequest(u, irp, urb);
    w = WhAlloc(NonPagedPool, sizeof(*w));
    if (!w) return STATUS_INSUFFICIENT_RESOURCES;
    w->Usb = u;
    w->Irp = irp;
    w->Urb = urb;
    ObReferenceObjectByPointer(u->Pdo->Self, 0, NULL, KernelMode);
    IoMarkIrpPending(irp);
    ExInitializeWorkItem(&w->Work, urbWorker, w);
    ExQueueWorkItem(&w->Work, DelayedWorkQueue);
    return STATUS_PENDING;
}

/* The same transport runs directly on a USB PDO or at the bottom of the HC stack. */
static NTSTATUS usbInternalControl(WH_PDO *pdo, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    WH_USBDEV *u = pdo->Usb;
    PDEVICE_OBJECT held = NULL;
    BOOLEAN function = u && u->Function.Registration, acquired = FALSE;
    NTSTATUS status;
    irp->IoStatus.Information = 0;
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_INTERNAL_USB_SUBMIT_URB: {
        PURB urb = (PURB)s->Parameters.Others.Argument1;
        if (!urb || !u || urb->UrbHeader.Length < sizeof(urb->UrbHeader)) { status = STATUS_INVALID_PARAMETER; break; }
        acquired = WhUsbAcquire(function ? u : NULL, function);
        if (!acquired) { status = functionResult(urb, UC_ERR_NODEV); break; }
        if (urb->UrbHeader.Function == URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER ||
            urb->UrbHeader.Function == URB_FUNCTION_ISOCH_TRANSFER) {
            status = bulkTransfer(u, irp, urb);
            /* The transfer path also completes IRPs cancelled before queuing. */
            if (status == STATUS_PENDING || status == STATUS_CANCELLED) return status;
        } else if (function && urb->UrbHeader.Function == URB_FUNCTION_GET_CURRENT_FRAME_NUMBER) {
            if (urb->UrbHeader.Length < sizeof(urb->UrbGetCurrentFrameNumber)) status = functionResult(urb, UC_ERR_PARAM);
            else {
                PULONG frame = &urb->UrbGetCurrentFrameNumber.FrameNumber;
                int r;
                *frame = 0;
                r = WhUsbInterface->QueryFunctionFrame(&u->Function, frame);
                if (r) *frame = 0;
                status = functionResult(urb, r);
            }
        } else {
            status = dispatchPassive(u, irp, urb);
            if (status == STATUS_PENDING) return status;
        }
        break;
    }
    case IOCTL_INTERNAL_USB_GET_PORT_STATUS:
        if (function) goto functionRequest;
        if (s->Parameters.Others.Argument1)
            *(PULONG)s->Parameters.Others.Argument1 = u && !u->Gone ? USBD_PORT_ENABLED | USBD_PORT_CONNECTED : 0;
        status = STATUS_SUCCESS;
        break;
    case IOCTL_INTERNAL_USB_RESET_PORT: case IOCTL_INTERNAL_USB_CYCLE_PORT:
        if (function) goto functionRequest;
        status = u && !u->Gone ? STATUS_SUCCESS : STATUS_DEVICE_NOT_CONNECTED;
        break;
    case IOCTL_INTERNAL_USB_GET_BUS_INFO:
        if (!function) { status = STATUS_NOT_SUPPORTED; break; }
    functionRequest:
        if (s->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_GET_PORT_STATUS &&
            s->Parameters.Others.Argument1 && !((ULONG_PTR)s->Parameters.Others.Argument1 & 3))
            *(PULONG)s->Parameters.Others.Argument1 = 0;
        acquired = WhUsbAcquire(u, TRUE);
        if (!acquired) { status = STATUS_DEVICE_NOT_CONNECTED; break; }
        held = pdo->Self;
        ObReferenceObjectByPointer(held, 0, NULL, KernelMode);
        status = dispatchPassive(u, irp, NULL);
        if (status == STATUS_PENDING) {
            ObDereferenceObject(held);  /* the worker has its own reference */
            return status;
        }
        break;
    default:
        status = STATUS_NOT_SUPPORTED;
        break;
    }
    if (acquired) WhUsbRelease(function);
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    if (held) ObDereferenceObject(held);
    return status;
}

typedef struct {
    PIRP Original, Child;
    PDEVICE_OBJECT Top;
    WH_PDO *Pdo;
    PURB Urb;
    PVOID PreviousHandle;
    BOOLEAN Submitting, Cancelling, Completed;
} WH_HC_IRP;

static NTSTATUS completeHcRequest(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static void finishHcIrp(WH_HC_IRP *work)
{
    PIRP original = work->Original;
    PDEVICE_OBJECT pdo = work->Pdo->Self;

    if (work->Urb) work->Urb->UrbHeader.UsbdDeviceHandle = work->PreviousHandle;
    original->IoStatus = work->Child->IoStatus;
    IoFreeIrp(work->Child);
    WhUsbHcRelease(work->Top);
    WhFree(work);
    IoCompleteRequest(original, IO_NO_INCREMENT);
    ObDereferenceObject(pdo);
}

/* All three owners arbitrate under the cancel spin lock. In particular a
 * filter can finish inline in IoCallDriver or in its child cancel routine. */
static VOID NTAPI cancelHcIrp(PDEVICE_OBJECT device, PIRP irp)
{
    WH_HC_IRP *work = irp->Tail.Overlay.DriverContext[0];
    BOOLEAN finish;
    KIRQL old;
    (void)device;

    work->Cancelling = TRUE;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    IoCancelIrp(work->Child);
    IoAcquireCancelSpinLock(&old);
    work->Cancelling = FALSE;
    finish = work->Completed && !work->Submitting;
    IoReleaseCancelSpinLock(old);
    if (finish) finishHcIrp(work);
}

static NTSTATUS NTAPI hcIrpDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_HC_IRP *work = context;
    BOOLEAN finish;
    KIRQL old;
    (void)device; (void)irp;

    IoAcquireCancelSpinLock(&old);
    work->Completed = TRUE;
    IoSetCancelRoutine(work->Original, NULL);
    work->Original->Tail.Overlay.DriverContext[0] = NULL;
    finish = !work->Submitting && !work->Cancelling;
    IoReleaseCancelSpinLock(old);
    if (finish) finishHcIrp(work);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

NTSTATUS WhUsbHcDispatch(PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp), caller;
    WH_HC_IRP *work;
    PURB urb;

    switch (stack->MajorFunction) {
    case IRP_MJ_CREATE: case IRP_MJ_CLOSE: case IRP_MJ_CLEANUP:
        return completeHcRequest(irp, STATUS_SUCCESS);
    case IRP_MJ_INTERNAL_DEVICE_CONTROL:
        break;
    default:
        return completeHcRequest(irp, STATUS_INVALID_DEVICE_REQUEST);
    }

    /* Only the bridge's forwarded IRPs have its completion at the first
     * dispatched location. This slot stays above the lower stack even
     * when a filter owns DriverContext or copies the request parameters. */
    if (irp->CurrentLocation < 1 || irp->CurrentLocation > irp->StackCount)
        return completeHcRequest(irp, STATUS_INVALID_DEVICE_REQUEST);
    caller = stack - (IoGetNextIrpStackLocation(irp) - stack) *
                     (irp->StackCount - irp->CurrentLocation);
    if (caller->CompletionRoutine != hcIrpDone)
        return completeHcRequest(irp, STATUS_INVALID_DEVICE_REQUEST);
    work = caller->Context;
    if (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB) {
        urb = stack->Parameters.Others.Argument1;
        if (!urb || urb->UrbHeader.Length < sizeof(urb->UrbHeader) ||
            urb->UrbHeader.UsbdDeviceHandle != work->Pdo->Self)
            return completeHcRequest(irp, STATUS_INVALID_PARAMETER);
    }
    if (irp->Cancel) return completeHcRequest(irp, STATUS_CANCELLED);
    return usbInternalControl(work->Pdo, irp);
}

NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp)
{
    PDEVICE_OBJECT top;
    NTSTATUS status = WhUsbHcReference(&top);
    PIO_STACK_LOCATION stack;
    WH_HC_IRP *work;
    PIRP child;
    KIRQL old;
    BOOLEAN finish;

    if (!NT_SUCCESS(status)) return completeHcRequest(irp, status);
    if (!top) return usbInternalControl(pdo, irp);
    work = WhAlloc(NonPagedPool, sizeof(*work));
    child = work ? IoAllocateIrp((CCHAR)(top->StackSize + 1), FALSE) : NULL;
    if (!child) {
        WhFree(work);
        WhUsbHcRelease(top);
        return completeHcRequest(irp, STATUS_INSUFFICIENT_RESOURCES);
    }

    IoAcquireCancelSpinLock(&old);
    if (irp->Cancel) {
        IoReleaseCancelSpinLock(old);
        IoFreeIrp(child);
        WhFree(work);
        WhUsbHcRelease(top);
        return completeHcRequest(irp, STATUS_CANCELLED);
    }

    WhZero(work, sizeof(*work));
    work->Pdo = pdo;
    work->Original = irp;
    work->Child = child;
    work->Top = top;
    work->Submitting = TRUE;
    ObReferenceObjectByPointer(pdo->Self, 0, NULL, KernelMode);
    stack = IoGetNextIrpStackLocation(child);
    *stack = *IoGetCurrentIrpStackLocation(irp);
    stack->FileObject = NULL;
    child->IoStatus.Status = STATUS_NOT_SUPPORTED;
    if (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB) {
        PURB urb = stack->Parameters.Others.Argument1;
        if (urb && urb->UrbHeader.Length >= sizeof(urb->UrbHeader)) {
            work->Urb = urb;
            work->PreviousHandle = urb->UrbHeader.UsbdDeviceHandle;
            urb->UrbHeader.UsbdDeviceHandle = pdo->Self;
        }
    }
    IoSetCompletionRoutine(child, hcIrpDone, work, TRUE, TRUE, TRUE);
    irp->Tail.Overlay.DriverContext[0] = work;
    IoSetCancelRoutine(irp, cancelHcIrp);
    IoMarkIrpPending(irp);
    IoReleaseCancelSpinLock(old);

    IoCallDriver(top, child);

    IoAcquireCancelSpinLock(&old);
    work->Submitting = FALSE;
    finish = work->Completed && !work->Cancelling;
    IoReleaseCancelSpinLock(old);
    if (finish) finishHcIrp(work);
    return STATUS_PENDING;
}
