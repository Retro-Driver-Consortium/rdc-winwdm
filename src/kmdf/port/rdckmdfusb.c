/*
 * rdckmdfusb.c - USB client handles and URBs on a USB stack without the
 * Windows 8 client contract.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <usbdlib.h>
#include <usbbusif.h>

/*
 * Microsoft's KMDF 1.11 for Windows Vista and earlier links these routines
 * from the static library usbdex.lib. On those systems the USB stack does not
 * answer GUID_USBD_INTERFACE, so the library takes its legacy path: version
 * 0x600, ordinary URBs from nonpaged pool, the URB in Argument1, and two
 * capabilities answered from the USBDI version 1 bus interface. The routines
 * below follow that path call for call (statuses, argument checks, the order
 * of the checks, the reference count that keeps a closed handle until its
 * last URB is freed). The Windows 8 contract (GUID_USBD_INTERFACE, URBs the
 * stack allocates, the other capabilities) belongs to the KMDF 1.17 level.
 */

#define RDC_USBD_VERSION_LEGACY 0x600
#define RDC_USBD_VERSION_NONE   0xffffffffUL

/* Reserve the full URB size for clients built with Windows 8 headers.
 * usbdex allocates 104 bytes per URB on x86. */
#ifdef _WIN64
/* WDK 8.1 usb.h with NTDDI_WIN8: UrbIsochronousTransfer sets the union size. */
#define RDC_USBD_URB_BYTES 152
#else
#define RDC_USBD_URB_BYTES 104
#endif
C_ASSERT(sizeof(URB) <= RDC_USBD_URB_BYTES);

typedef struct _RDC_USB_CLIENT {
    ULONG PoolTag;
    ULONG Version;          /* RDC_USBD_VERSION_LEGACY or _NONE */
    LONG References;        /* 1 for the open handle, 1 per URB */
    BOOLEAN Closed;
    BOOLEAN HighSpeed;
} RDC_USB_CLIENT;

static const GUID RdcUsbdiGuid = {0xb1a96a13, 0x3de0, 0x4574,
    {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
static const GUID RdcCapHighSpeed = {0x81a885a6, 0xf239, 0x42a2,
    {0x83, 0x97, 0xa5, 0xd9, 0x5b, 0xea, 0x69, 0x53}};
static const GUID RdcCapSelectiveSuspend = {0x755c630d, 0xc8a0, 0x4765,
    {0x94, 0x6f, 0x90, 0xcc, 0x70, 0x38, 0x56, 0xa4}};

static NTSTATUS NTAPI SyncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    UNREFERENCED_PARAMETER(device);
    UNREFERENCED_PARAMETER(irp);
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* IRP_MN_QUERY_INTERFACE sent to the target, as usbdex sends it. usbdex
 * uses IoSetCompletionRoutineEx where the kernel has it; the routine here
 * only signals a waiter on the stack, so the plain form is equivalent. */
static NTSTATUS QueryInterface(PDEVICE_OBJECT target, const GUID *type,
                               PINTERFACE iface)
{
    KEVENT done;
    PIRP irp;
    PIO_STACK_LOCATION stack;
    NTSTATUS status;

    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp = IoAllocateIrp(target->StackSize, FALSE);
    if (irp == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;

    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_PNP;
    stack->MinorFunction = IRP_MN_QUERY_INTERFACE;
    stack->Parameters.QueryInterface.InterfaceType = type;
    stack->Parameters.QueryInterface.Size = iface->Size;
    stack->Parameters.QueryInterface.Version = iface->Version;
    stack->Parameters.QueryInterface.Interface = iface;
    stack->Parameters.QueryInterface.InterfaceSpecificData = NULL;
    IoSetCompletionRoutine(irp, SyncDone, &done, TRUE, TRUE, TRUE);
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;

    status = IoCallDriver(target, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
    }
    IoFreeIrp(irp);
    return status;
}

static VOID Release(RDC_USB_CLIENT *client)
{
    if (InterlockedDecrement(&client->References) <= 0 && client->Closed)
        ExFreePoolWithTag(client, client->PoolTag);
}

NTSTATUS NTAPI USBD_CreateHandle(PDEVICE_OBJECT device, PDEVICE_OBJECT target,
                                ULONG contract, ULONG tag, USBD_HANDLE *handle)
{
    RDC_USB_CLIENT *client;
    USB_BUS_INTERFACE_USBDI_V1 usbdi;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        status = STATUS_INVALID_LEVEL;
        goto Fail;
    }
    if (device == NULL || target == NULL ||
        contract < USBD_CLIENT_CONTRACT_VERSION_602 || tag == 0) {
        status = STATUS_INVALID_PARAMETER;
        goto Fail;
    }
    if (handle == NULL)
        return STATUS_INVALID_PARAMETER;

    client = ExAllocatePoolWithTag(NonPagedPool, sizeof(*client), tag);
    if (client == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto Fail;
    }
    RtlZeroMemory(client, sizeof(*client));
    client->PoolTag = tag;
    client->References = 1;
    client->Version = RDC_USBD_VERSION_LEGACY;

    /* GUID_USBD_INTERFACE is not asked: no stack this framework runs on
     * answers it (the KMDF 1.17 level adds it). */
    RtlZeroMemory(&usbdi, sizeof(usbdi));
    usbdi.Size = sizeof(usbdi);
    usbdi.Version = USB_BUSIF_USBDI_VERSION_1;
    status = QueryInterface(target, &RdcUsbdiGuid, (PINTERFACE)&usbdi);
    if (NT_SUCCESS(status)) {
        if (usbdi.IsDeviceHighSpeed != NULL)
            client->HighSpeed = usbdi.IsDeviceHighSpeed(usbdi.BusContext) ? TRUE : FALSE;
        if (usbdi.InterfaceDereference != NULL)
            usbdi.InterfaceDereference(usbdi.BusContext);
    } else {
        /* usbdex keeps the handle; every capability is then not implemented. */
        client->Version = RDC_USBD_VERSION_NONE;
    }

    *handle = client;
    return STATUS_SUCCESS;

Fail:
    if (handle != NULL)
        *handle = NULL;
    return status;
}

VOID NTAPI USBD_CloseHandle(USBD_HANDLE handle)
{
    RDC_USB_CLIENT *client = handle;
    if (client == NULL)     /* usbdex faults here; refused quietly */
        return;
    client->Closed = TRUE;
    Release(client);
}

/* Shared by both allocators: the handle stays while it has URBs. */
static NTSTATUS AllocateUrb(USBD_HANDLE handle, ULONG size, PURB *urb)
{
    RDC_USB_CLIENT *client = handle;
    PURB buffer;

    if (client == NULL || urb == NULL) {
        if (urb != NULL)
            *urb = NULL;
        return STATUS_INVALID_PARAMETER;
    }
    if (client->Closed || client->References < 1) {
        *urb = NULL;
        return STATUS_INVALID_DEVICE_STATE;
    }
    InterlockedIncrement(&client->References);

    buffer = ExAllocatePoolWithTag(NonPagedPool, size, client->PoolTag);
    if (buffer == NULL) {
        Release(client);
        *urb = NULL;
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(buffer, size);
    *urb = buffer;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI USBD_UrbAllocate(USBD_HANDLE handle, PURB *urb)
{
    return AllocateUrb(handle, RDC_USBD_URB_BYTES, urb);
}

/* usbdex: (packets + 8) * 12 bytes, zeroed, the header left to the caller
 * (USBD_IsochUrbAllocate's documentation: the caller formats the URB).
 * usbdex lets that product wrap and hands back a block too small for the
 * packets asked; here a count whose size does not fit is refused instead
 * (the one difference, made where usbdex would overrun the pool). */
NTSTATUS NTAPI USBD_IsochUrbAllocate(USBD_HANDLE handle, ULONG packets, PURB *urb)
{
#ifdef _WIN64
    /* WDK 7.1 usb.h: the packet array follows the native pointer-sized header. */
    const ULONG header = FIELD_OFFSET(struct _URB_ISOCH_TRANSFER, IsoPacket);
    const ULONG packet = sizeof(USBD_ISO_PACKET_DESCRIPTOR);
#else
    const ULONG header = 8 * 12;
    const ULONG packet = 12;
#endif
    if (packets > (MAXULONG - header) / packet) {
        if (urb != NULL)
            *urb = NULL;
        return STATUS_INVALID_PARAMETER;
    }
    return AllocateUrb(handle, header + packets * packet, urb);
}

VOID NTAPI USBD_UrbFree(USBD_HANDLE handle, PURB urb)
{
    RDC_USB_CLIENT *client = handle;
    if (client == NULL || urb == NULL)
        return;
    ExFreePoolWithTag(urb, client->PoolTag);
    Release(client);
}

VOID NTAPI USBD_AssignUrbToIoStackLocation(USBD_HANDLE handle,
                                        PIO_STACK_LOCATION stack, PURB urb)
{
    UNREFERENCED_PARAMETER(handle);
    stack->Parameters.Others.Argument1 = urb;
}

NTSTATUS NTAPI USBD_QueryUsbCapability(USBD_HANDLE handle, const GUID *capability,
                                     ULONG length, PUCHAR buffer, PULONG used)
{
    RDC_USB_CLIENT *client = handle;

    if (used != NULL)
        *used = 0;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || client == NULL || capability == NULL)
        return STATUS_INVALID_PARAMETER;
    if ((length != 0 && buffer == NULL) || (length == 0 && buffer != NULL))
        return STATUS_INVALID_PARAMETER;
    if (client->Version == RDC_USBD_VERSION_NONE)
        return STATUS_NOT_IMPLEMENTED;

    if (RtlCompareMemory(capability, &RdcCapHighSpeed, sizeof(GUID)) == sizeof(GUID)) {
        if (buffer != NULL)
            return STATUS_INVALID_PARAMETER;
        return client->HighSpeed ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
    }
    if (RtlCompareMemory(capability, &RdcCapSelectiveSuspend, sizeof(GUID)) == sizeof(GUID)) {
        if (buffer != NULL)
            return STATUS_INVALID_PARAMETER;
        return STATUS_SUCCESS;
    }
    return STATUS_NOT_IMPLEMENTED;
}
