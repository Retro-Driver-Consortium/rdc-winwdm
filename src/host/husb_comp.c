/* Composite USB function PDOs for the hosted RDC USB controllers.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_HUSB_TEST
#include "../qa/usb_bridge_host/bridge.h"
#include <usb.h>
#else
#include "host.h"
#ifdef _MSC_VER
#include <usbdi.h>
#else
#include <usb.h>
#endif
#endif
#include <usbioctl.h>
#include "husb_bridge.h"
#include "../kernel/wkcc.h"

#define IAD_TYPE 11                    /* USB Interface Association Descriptor */
#define INTERFACE_HEADER FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes)
#define CONFIG_HEADER FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface)
#define SELECT_HEADER FIELD_OFFSET(struct _URB_SELECT_INTERFACE, Interface)

typedef struct {
    UC_FUNCTION_ID Id[256];             /* Indexed by the first interface number */
    PUSB_INTERFACE_DESCRIPTOR Default[256];
    USHORT First[256];                 /* Owning function's first interface plus one */
} WH_USB_FUNCTIONS;

struct WH_USB_COMPOSITE_FUNCTION {
    PDEVICE_OBJECT Target;
    PUSB_CONFIGURATION_DESCRIPTOR View;
    USBD_CONFIGURATION_HANDLE Configuration;
    KMUTEX Select;
    volatile LONG Online;
    UCHAR FirstInterface, InterfaceCount;
    BOOLEAN Selected;
    WORK_QUEUE_ITEM RetireWork;
};

static BOOLEAN groupInterfaces(PUSB_CONFIGURATION_DESCRIPTOR cfg, WH_USB_FUNCTIONS *set)
{
    PUCHAR d = (PUCHAR)cfg + cfg->bLength, end = (PUCHAR)cfg + cfg->wTotalLength;
    ULONG i, interfaces = 0;
    UCHAR seen[256] = {0};
    while (d < end) {
        if (end - d < 2 || d[0] < 2 || d[0] > end - d) return FALSE;
        if (d[1] == IAD_TYPE) {
            UC_FUNCTION_ID *id;
            ULONG limit;
            if (d[0] < 8 || !d[3]) return FALSE;
            limit = (ULONG)d[2] + d[3];
            if (limit > 256) return FALSE;
            id = &set->Id[d[2]];
            id->FirstInterface = d[2]; id->InterfaceCount = d[3];
            id->Class = d[4]; id->SubClass = d[5]; id->Protocol = d[6];
            for (i = d[2]; i < limit; ++i) {
                if (set->First[i]) return FALSE;  /* Overlapping IADs */
                set->First[i] = (USHORT)(d[2] + 1);
            }
        } else if (d[1] == USB_INTERFACE_DESCRIPTOR_TYPE) {
            if (d[0] < sizeof(USB_INTERFACE_DESCRIPTOR)) return FALSE;
            seen[d[2]] = TRUE;
            if (d[3] == 0) {
                if (set->Default[d[2]]) return FALSE;
                set->Default[d[2]] = (PUSB_INTERFACE_DESCRIPTOR)d;
                ++interfaces;
            }
        }
        d += d[0];
    }
    if (interfaces != cfg->bNumInterfaces || interfaces < 2) return FALSE;
    for (i = 0; i < 256; ++i) {
        PUSB_INTERFACE_DESCRIPTOR iface = set->Default[i];
        UC_FUNCTION_ID *id = &set->Id[i];
        if (!iface) {
            if (seen[i] || set->First[i]) return FALSE;
        } else if (!set->First[i]) {
            set->First[i] = (USHORT)(i + 1);
            id->FirstInterface = (UCHAR)i;
            id->InterfaceCount = 1;
            id->Class = iface->bInterfaceClass;
            id->SubClass = iface->bInterfaceSubClass;
            id->Protocol = iface->bInterfaceProtocol;
        }
    }
    return TRUE;
}

static USHORT copyView(PUSB_CONFIGURATION_DESCRIPTOR cfg, const WH_USB_FUNCTIONS *set,
                       const UC_FUNCTION_ID *id, PUCHAR out)
{
    PUCHAR base = (PUCHAR)cfg, d = base + cfg->bLength, end = base + cfg->wTotalLength;
    USHORT bytes = cfg->bLength;
    BOOLEAN keep = TRUE;
    if (out) WhCopy(out, base, bytes);
    for (; d < end; d += d[0]) {
        if (d[1] == IAD_TYPE) keep = d[2] == id->FirstInterface;
        if (d[1] == USB_INTERFACE_DESCRIPTOR_TYPE) keep = set->First[d[2]] == id->FirstInterface + 1;
        if (keep) {
            if (out) WhCopy(out + bytes, d, d[0]);
            bytes += d[0];
        }
    }
    return bytes;
}

static NTSTATUS submitUrb(PDEVICE_OBJECT target, PURB urb)
{
    PIRP irp = IoAllocateIrp(target->StackSize, FALSE);
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    stack->Parameters.Others.Argument1 = urb;
    status = WhCallSync(target, irp);
    IoFreeIrp(irp);
    if (NT_SUCCESS(status) && urb->UrbHeader.Status != USBD_STATUS_SUCCESS) return STATUS_UNSUCCESSFUL;
    return status;
}

static BOOLEAN readDescriptor(PDEVICE_OBJECT target, UCHAR type, PVOID buffer, ULONG bytes)
{
    URB urb;
    struct _URB_CONTROL_DESCRIPTOR_REQUEST *r = &urb.UrbControlDescriptorRequest;
    WhZero(r, sizeof(*r));
    r->Hdr.Length = sizeof(*r);
    r->Hdr.Function = URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE;
    r->DescriptorType = type;
    r->TransferBuffer = buffer;
    r->TransferBufferLength = bytes;
    return NT_SUCCESS(submitUrb(target, &urb)) && r->TransferBufferLength == bytes;
}

static BOOLEAN validConfig(PUSB_CONFIGURATION_DESCRIPTOR cfg, ULONG bytes)
{
    return bytes >= sizeof(*cfg) && cfg->bLength >= sizeof(*cfg) &&
        cfg->bLength <= bytes && cfg->bDescriptorType == USB_CONFIGURATION_DESCRIPTOR_TYPE &&
        cfg->wTotalLength >= bytes && cfg->bNumInterfaces >= 2 && cfg->bConfigurationValue != 0;
}

static NTSTATUS configureParent(PDEVICE_OBJECT target, PUSB_CONFIGURATION_DESCRIPTOR cfg,
                                const WH_USB_FUNCTIONS *set, USBD_CONFIGURATION_HANDLE *handle)
{
    PUSBD_INTERFACE_INFORMATION info;
    PURB urb;
    ULONG i, bytes = CONFIG_HEADER;
    NTSTATUS status;
    for (i = 0; i < 256; ++i)
        if (set->Default[i]) bytes += INTERFACE_HEADER + set->Default[i]->bNumEndpoints * sizeof(USBD_PIPE_INFORMATION);
    if (bytes > 0xffff) return STATUS_INVALID_PARAMETER;
    urb = WhAlloc(NonPagedPool, bytes);
    if (!urb) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(urb, bytes);
    urb->UrbHeader.Length = (USHORT)bytes;
    urb->UrbHeader.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    urb->UrbSelectConfiguration.ConfigurationDescriptor = cfg;
    info = &urb->UrbSelectConfiguration.Interface;
    for (i = 0; i < 256; ++i) {
        PUSB_INTERFACE_DESCRIPTOR d = set->Default[i];
        ULONG j;
        if (!d) continue;
        info->Length = (USHORT)(INTERFACE_HEADER + d->bNumEndpoints * sizeof(USBD_PIPE_INFORMATION));
        info->InterfaceNumber = (UCHAR)i;
        info->NumberOfPipes = d->bNumEndpoints;
        for (j = 0; j < info->NumberOfPipes; ++j) info->Pipes[j].MaximumTransferSize = 4096;
        info = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)info + info->Length);
    }
    status = submitUrb(target, urb);
    *handle = urb->UrbSelectConfiguration.ConfigurationHandle;
    WhFree(urb);
    return NT_SUCCESS(status) && !*handle ? STATUS_UNSUCCESSFUL : status;
}

static VOID NTAPI retireFunction(PVOID context)
{
    WH_PDO *pdo = context;
    WH_USB_COMPOSITE_FUNCTION *f = pdo->UsbFunction;
    UNICODE_STRING link;
    ObDereferenceObject(f->Target);
    WhFree(f->View);
    RtlInitUnicodeString(&link, pdo->Link);
    IoDeleteSymbolicLink(&link);
    WhIoDeleteDevice(pdo->Self);
}

void WhUsbCompositeRetire(WH_PDO *pdo)
{
    WH_USB_COMPOSITE_FUNCTION *f = pdo->UsbFunction;
    WK_XCHG(&f->Online, FALSE);
    pdo->Node = NULL;
    ExInitializeWorkItem(&f->RetireWork, retireFunction, pdo);
    ExQueueWorkItem(&f->RetireWork, DelayedWorkQueue);
}

static NTSTATUS createFunction(WH_NODE *parent, const UC_DEVINFO *dev, const UC_FUNCTION_ID *id,
                               PUSB_CONFIGURATION_DESCRIPTOR view)
{
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    WH_USB_COMPOSITE_FUNCTION *f;
    NTSTATUS status = WhPnpCreateUsbPdo(NULL, sizeof(*f), &device);
    if (!NT_SUCCESS(status)) { WhFree(view); return status; }
    pdo = device->DeviceExtension;
    f = (WH_USB_COMPOSITE_FUNCTION *)(pdo + 1);
    WhZero(f, sizeof(*f));
    pdo->UsbFunction = f;
    pdo->Interface = PNPBus;
    pdo->Function = id->FirstInterface;
    f->Target = parent->Pdo;
    f->View = view;
    f->FirstInterface = id->FirstInterface;
    f->InterfaceCount = id->InterfaceCount;
    KeInitializeMutex(&f->Select, 0);
    ObReferenceObjectByPointer(f->Target, 0, NULL, KernelMode);
    device->StackSize = (CCHAR)(f->Target->StackSize + 1);
    WhUsbBuildIds(dev, id, pdo->HardwareIds, pdo->CompatibleIds);
    WhWcsCopy(pdo->InstanceId, L"", 16);
    WhWcsAppendHex(pdo->InstanceId, id->FirstInterface, 2, 16);
    pdo->Node = WhNodeCreate(parent, device, pdo);
    if (pdo->Node) return STATUS_SUCCESS;
    WhUsbCompositeRetire(pdo);
    return STATUS_INSUFFICIENT_RESOURCES;
}

/* Called with the PnP lock held before any of these nodes can start. */
BOOLEAN WhUsbCompositeStart(WH_NODE *parent)
{
    PDEVICE_OBJECT target = parent->Pdo;
    USB_DEVICE_DESCRIPTOR dev;
    USB_CONFIGURATION_DESCRIPTOR header;
    PUSB_CONFIGURATION_DESCRIPTOR cfg = NULL;
    USBD_CONFIGURATION_HANDLE handle;
    WH_USB_FUNCTIONS *set = NULL;
    UC_DEVINFO ids;
    WH_NODE *child;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    ULONG i;
    if (!readDescriptor(target, USB_DEVICE_DESCRIPTOR_TYPE, &dev, sizeof(dev)) ||
        dev.bLength != sizeof(dev) || dev.bDescriptorType != USB_DEVICE_DESCRIPTOR_TYPE ||
        !readDescriptor(target, USB_CONFIGURATION_DESCRIPTOR_TYPE, &header, sizeof(header)) ||
        !validConfig(&header, sizeof(header))) goto done;
    cfg = WhAlloc(NonPagedPool, header.wTotalLength);
    set = WhAlloc(NonPagedPool, sizeof(*set));
    if (!cfg || !set) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    if (!readDescriptor(target, USB_CONFIGURATION_DESCRIPTOR_TYPE, cfg, header.wTotalLength) ||
        !validConfig(cfg, header.wTotalLength) || cfg->wTotalLength != header.wTotalLength) goto done;
    WhZero(set, sizeof(*set));
    if (!groupInterfaces(cfg, set)) goto done;
    WhZero(&ids, sizeof(ids));
    ids.Vid = dev.idVendor; ids.Pid = dev.idProduct; ids.BcdDevice = dev.bcdDevice;
    for (i = 0; i < 256; ++i) {
        const UC_FUNCTION_ID *id = &set->Id[i];
        PUSB_CONFIGURATION_DESCRIPTOR view;
        USHORT bytes;
        if (!id->InterfaceCount) continue;
        bytes = copyView(cfg, set, id, NULL);
        view = WhAlloc(NonPagedPool, bytes);
        if (!view) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
        copyView(cfg, set, id, (PUCHAR)view);
        view->bNumInterfaces = id->InterfaceCount;
        view->wTotalLength = bytes;
        status = createFunction(parent, &ids, id, view);
        if (!NT_SUCCESS(status)) goto done;
    }
    status = configureParent(target, cfg, set, &handle);
    if (!NT_SUCCESS(status)) goto done;
    for (child = parent->Child; child; child = child->Sibling)
        child->HostPdo->UsbFunction->Configuration = handle;
done:
    WhFree(cfg);
    WhFree(set);
    if (!NT_SUCCESS(status)) {
        while (parent->Child) WhNodeDepart(parent->Child);
        WhLog("host: node %u composite USB enumeration -> %x\n", parent->Number, status);
    }
    return NT_SUCCESS(status);
}

void WhUsbCompositeOnline(WH_PDO *pdo, BOOLEAN online)
{
    WH_USB_COMPOSITE_FUNCTION *f = pdo->UsbFunction;
    KeWaitForSingleObject(&f->Select, Executive, KernelMode, FALSE, NULL);
    if (!online) f->Selected = FALSE;
    WK_XCHG(&f->Online, online);
    KeReleaseMutex(&f->Select, FALSE);
}

static BOOLEAN ownsInterface(const WH_USB_COMPOSITE_FUNCTION *f, UCHAR number)
{
    return number >= f->FirstInterface && number - f->FirstInterface < f->InterfaceCount;
}

static BOOLEAN validInterface(const WH_USB_COMPOSITE_FUNCTION *f, PUSBD_INTERFACE_INFORMATION info, ULONG bytes)
{
    PUCHAR d = (PUCHAR)f->View, end = d + f->View->wTotalLength;
    if (bytes < INTERFACE_HEADER || info->Length > bytes || info->Length < INTERFACE_HEADER ||
        (info->Length - INTERFACE_HEADER) % sizeof(USBD_PIPE_INFORMATION)) return FALSE;
    for (d += d[0]; d < end; d += d[0]) {
        if (d[1] != USB_INTERFACE_DESCRIPTOR_TYPE || d[2] != info->InterfaceNumber ||
            d[3] != info->AlternateSetting) continue;
        return info->Length >= INTERFACE_HEADER + d[4] * sizeof(USBD_PIPE_INFORMATION);
    }
    return FALSE;
}

static NTSTATUS selectInterface(WH_USB_COMPOSITE_FUNCTION *f, PUSBD_INTERFACE_INFORMATION info, PURB lower)
{
    NTSTATUS status;
    WhZero(lower, SELECT_HEADER);
    lower->UrbHeader.Length = (USHORT)(SELECT_HEADER + info->Length);
    lower->UrbHeader.Function = URB_FUNCTION_SELECT_INTERFACE;
    lower->UrbSelectInterface.ConfigurationHandle = f->Configuration;
    WhCopy(&lower->UrbSelectInterface.Interface, info, info->Length);
    status = submitUrb(f->Target, lower);
    if (NT_SUCCESS(status)) WhCopy(info, &lower->UrbSelectInterface.Interface, info->Length);
    return status;
}

static NTSTATUS selectConfiguration(WH_USB_COMPOSITE_FUNCTION *f, PURB urb)
{
    struct _URB_SELECT_CONFIGURATION *r = &urb->UrbSelectConfiguration;
    PUCHAR d, end = (PUCHAR)urb + urb->UrbHeader.Length;
    ULONG maxEntry = 0;
    UCHAR seen[256] = {0};
    PURB lower;
    if (urb->UrbHeader.Length < CONFIG_HEADER) return STATUS_INVALID_PARAMETER;
    r->ConfigurationHandle = NULL;
    if (!r->ConfigurationDescriptor) {
        f->Selected = FALSE;
        return STATUS_SUCCESS;
    }
    if (r->ConfigurationDescriptor->bConfigurationValue != f->View->bConfigurationValue)
        return STATUS_INVALID_PARAMETER;
    for (d = (PUCHAR)&r->Interface; d < end;) {
        PUSBD_INTERFACE_INFORMATION info = (PVOID)d;
        if (!validInterface(f, info, (ULONG)(end - d)) || seen[info->InterfaceNumber])
            return STATUS_INVALID_PARAMETER;
        seen[info->InterfaceNumber] = TRUE;
        if (maxEntry < info->Length) maxEntry = info->Length;
        d += info->Length;
    }
    if (maxEntry) {
        NTSTATUS status = STATUS_SUCCESS;
        if (SELECT_HEADER + maxEntry > 0xffff) return STATUS_INVALID_PARAMETER;
        lower = WhAlloc(NonPagedPool, SELECT_HEADER + maxEntry);
        if (!lower) return STATUS_INSUFFICIENT_RESOURCES;
        for (d = (PUCHAR)&r->Interface; d < end && NT_SUCCESS(status);) {
            PUSBD_INTERFACE_INFORMATION info = (PVOID)d;
            USHORT length = info->Length;
            status = selectInterface(f, info, lower);
            d += length;
        }
        WhFree(lower);
        if (!NT_SUCCESS(status)) return status;
    }
    f->Selected = TRUE;
    r->ConfigurationHandle = (USBD_CONFIGURATION_HANDLE)f;
    return STATUS_SUCCESS;
}

static NTSTATUS select(WH_USB_COMPOSITE_FUNCTION *f, PURB urb)
{
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    KeWaitForSingleObject(&f->Select, Executive, KernelMode, FALSE, NULL);
    if (!f->Online) status = STATUS_DEVICE_NOT_CONNECTED;
    else if (urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION) status = selectConfiguration(f, urb);
    else if (urb->UrbHeader.Length >= SELECT_HEADER &&
        urb->UrbSelectInterface.ConfigurationHandle == (USBD_CONFIGURATION_HANDLE)f && f->Selected &&
        validInterface(f, &urb->UrbSelectInterface.Interface, urb->UrbHeader.Length - SELECT_HEADER)) {
        urb->UrbSelectInterface.ConfigurationHandle = f->Configuration;
        status = submitUrb(f->Target, urb);
        urb->UrbSelectInterface.ConfigurationHandle = (USBD_CONFIGURATION_HANDLE)f;
    }
    KeReleaseMutex(&f->Select, FALSE);
    return status;
}

static NTSTATUS completeUrb(PIRP irp, PURB urb, NTSTATUS status)
{
    if (urb && urb->UrbHeader.Length >= sizeof(urb->UrbHeader)) {
        if (NT_SUCCESS(status)) urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
        else if (status == STATUS_CANCELLED) urb->UrbHeader.Status = USBD_STATUS_CANCELED;
        else if (status == STATUS_DEVICE_NOT_CONNECTED) urb->UrbHeader.Status = USBD_STATUS_DEV_NOT_RESPONDING;
        else if (status == STATUS_INVALID_PARAMETER) urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER;
        else if (urb->UrbHeader.Status == USBD_STATUS_SUCCESS) urb->UrbHeader.Status = USBD_STATUS_REQUEST_FAILED;
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

typedef struct {
    WORK_QUEUE_ITEM Work;
    WH_PDO *Pdo;
    PIRP Irp;
    PURB Urb;
} WH_USB_SELECT_WORK;

static VOID NTAPI selectWorker(PVOID context)
{
    WH_USB_SELECT_WORK *w = context;
    NTSTATUS status = w->Irp->Cancel ? STATUS_CANCELLED : select(w->Pdo->UsbFunction, w->Urb);
    completeUrb(w->Irp, w->Urb, status);
    ObDereferenceObject(w->Pdo->Self);
    WhFree(w);
}

static NTSTATUS dispatchSelect(WH_PDO *pdo, PIRP irp, PURB urb)
{
    WH_USB_SELECT_WORK *w;
    if (irp->Cancel) return completeUrb(irp, urb, STATUS_CANCELLED);
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) return completeUrb(irp, urb, select(pdo->UsbFunction, urb));
    w = WhAlloc(NonPagedPool, sizeof(*w));
    if (!w) return completeUrb(irp, urb, STATUS_INSUFFICIENT_RESOURCES);
    w->Pdo = pdo;
    w->Irp = irp;
    w->Urb = urb;
    ObReferenceObjectByPointer(pdo->Self, 0, NULL, KernelMode);
    IoMarkIrpPending(irp);
    ExInitializeWorkItem(&w->Work, selectWorker, w);
    ExQueueWorkItem(&w->Work, DelayedWorkQueue);
    return STATUS_PENDING;
}

static NTSTATUS readView(WH_USB_COMPOSITE_FUNCTION *f, UCHAR index, PVOID buffer, PMDL mdl, PULONG length)
{
    ULONG bytes = *length;
    *length = 0;
    if (index != 0) return STATUS_INVALID_PARAMETER;
    if (mdl) {
        if (bytes > MmGetMdlByteCount(mdl)) return STATUS_INVALID_PARAMETER;
        if (!buffer && bytes) buffer = MmGetSystemAddressForMdl(mdl);
    }
    if (bytes > f->View->wTotalLength) bytes = f->View->wTotalLength;
    if (bytes && !buffer) return STATUS_INVALID_PARAMETER;
    if (bytes) WhCopy(buffer, f->View, bytes);
    *length = bytes;
    return STATUS_SUCCESS;
}

static BOOLEAN allowedControl(WH_USB_COMPOSITE_FUNCTION *f, PURB urb)
{
    switch (urb->UrbHeader.Function) {
    case URB_FUNCTION_CLASS_INTERFACE:
    case URB_FUNCTION_VENDOR_INTERFACE:
        return urb->UrbHeader.Length >= sizeof(urb->UrbControlVendorClassRequest) &&
            ownsInterface(f, (UCHAR)urb->UrbControlVendorClassRequest.Index);
    case URB_FUNCTION_GET_INTERFACE:
        return urb->UrbHeader.Length >= sizeof(urb->UrbControlGetInterfaceRequest) &&
            ownsInterface(f, (UCHAR)urb->UrbControlGetInterfaceRequest.Interface);
    case URB_FUNCTION_GET_DESCRIPTOR_FROM_INTERFACE:
    case URB_FUNCTION_SET_DESCRIPTOR_TO_INTERFACE:
        return urb->UrbHeader.Length >= sizeof(urb->UrbControlDescriptorRequest) &&
            ownsInterface(f, (UCHAR)urb->UrbControlDescriptorRequest.LanguageId);
    case URB_FUNCTION_GET_STATUS_FROM_INTERFACE:
        return urb->UrbHeader.Length >= sizeof(urb->UrbControlGetStatusRequest) &&
            ownsInterface(f, (UCHAR)urb->UrbControlGetStatusRequest.Index);
    case URB_FUNCTION_SET_FEATURE_TO_INTERFACE:
    case URB_FUNCTION_CLEAR_FEATURE_TO_INTERFACE:
        return urb->UrbHeader.Length >= sizeof(urb->UrbControlFeatureRequest) &&
            ownsInterface(f, (UCHAR)urb->UrbControlFeatureRequest.Index);
    default:
        return TRUE;
    }
}

NTSTATUS WhUsbCompositeDispatch(WH_PDO *pdo, PIRP irp)
{
    WH_USB_COMPOSITE_FUNCTION *f = pdo->UsbFunction;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PURB urb = NULL;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    if (s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
        s->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB) {
        urb = s->Parameters.Others.Argument1;
        if (!urb || urb->UrbHeader.Length < sizeof(urb->UrbHeader)) goto complete;
    }
    if (!WK_LOAD(&f->Online)) {
        status = STATUS_DEVICE_NOT_CONNECTED;
        goto complete;
    }
    if (urb) {
        switch (urb->UrbHeader.Function) {
        case URB_FUNCTION_SELECT_CONFIGURATION:
        case URB_FUNCTION_SELECT_INTERFACE:
            return dispatchSelect(pdo, irp, urb);
        case URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE: {
            struct _URB_CONTROL_DESCRIPTOR_REQUEST *r = &urb->UrbControlDescriptorRequest;
            if (urb->UrbHeader.Length < sizeof(*r)) goto complete;
            if (r->DescriptorType != USB_CONFIGURATION_DESCRIPTOR_TYPE) break;
            status = readView(f, r->Index, r->TransferBuffer, r->TransferBufferMDL, &r->TransferBufferLength);
            goto complete;
        }
        case URB_FUNCTION_CONTROL_TRANSFER: {
            struct _URB_CONTROL_TRANSFER *r = &urb->UrbControlTransfer;
            PUCHAR setup = r->SetupPacket;
            if (urb->UrbHeader.Length < sizeof(*r)) goto complete;
            if ((setup[0] & 0x60) == 0) {
                if (setup[1] == USB_REQUEST_SET_CONFIGURATION || setup[1] == USB_REQUEST_SET_INTERFACE) goto complete;
                if (setup[0] == 0x80 && setup[1] == USB_REQUEST_GET_DESCRIPTOR &&
                    setup[3] == USB_CONFIGURATION_DESCRIPTOR_TYPE) {
                    ULONG bytes = setup[6] | (setup[7] << 8);
                    if (r->TransferBufferLength > bytes) r->TransferBufferLength = bytes;
                    status = readView(f, setup[2], r->TransferBuffer, r->TransferBufferMDL, &r->TransferBufferLength);
                    goto complete;
                }
            }
            if ((setup[0] & 0x1f) == 1 && !ownsInterface(f, setup[4])) goto complete;
            break;
        }
        default:
            if (!allowedControl(f, urb)) goto complete;
            break;
        }
    }
    /* The controller completes and cancels the original transfer IRP. */
    IoCopyCurrentIrpStackLocationToNext(irp);
    return IoCallDriver(f->Target, irp);

complete:
    return completeUrb(irp, urb, status);
}
