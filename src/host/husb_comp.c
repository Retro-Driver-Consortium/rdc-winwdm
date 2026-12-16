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
    KEVENT Select;
    volatile LONG Online;
    UCHAR FirstInterface, InterfaceCount;
    BOOLEAN Selected;
#ifdef WK_AVSTREAM_TRACE
    BOOLEAN TraceVideo;
    volatile LONG IsoRequests;
#endif
    WORK_QUEUE_ITEM RetireWork;
};

static BOOLEAN groupInterfaces(PUSB_CONFIGURATION_DESCRIPTOR cfg, WH_USB_FUNCTIONS *set)
{
    PUCHAR d = (PUCHAR)cfg + cfg->bLength, end = (PUCHAR)cfg + cfg->wTotalLength;
    ULONG i, interfaces = 0;
    UCHAR seen[256] = {0};
    USHORT endpointOwner[256] = {0}, interfaceOwner = 0;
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
            interfaceOwner = (USHORT)(d[2] + 1);
            seen[d[2]] = TRUE;
            if (d[3] == 0) {
                if (set->Default[d[2]]) return FALSE;
                set->Default[d[2]] = (PUSB_INTERFACE_DESCRIPTOR)d;
                ++interfaces;
            }
        } else if (d[1] == USB_ENDPOINT_DESCRIPTOR_TYPE) {
            USHORT *owner;
            /* All functions select on the same physical USB device. An
             * endpoint address may recur only in the same interface. */
            if (!interfaceOwner || d[0] < 7 || !(d[2] & 15) || (d[2] & 0x70)) return FALSE;
            owner = &endpointOwner[d[2]];
            if (*owner && *owner != interfaceOwner) return FALSE;
            *owner = interfaceOwner;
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

/* The URB, and the buffer it points to, go into the wait block, which
 * keeps them with the IRP until the lower driver is done with them even if
 * this thread unwinds first (record 0098). They are copied back if the
 * request completed before the sender left. */
typedef struct {
    PURB Urb;                          /* the caller's */
    ULONG UrbBytes;
    PVOID Buffer;                      /* the caller's transfer buffer or configuration descriptor */
    ULONG BufferBytes;
    BOOLEAN BufferOut;                 /* the lower driver writes it */
} WH_URB_COPY;

#define URB_COPY_ALIGN(bytes) (((bytes) + 15) & ~(ULONG)15)

static PVOID *urbBuffer(PURB urb)
{
    if (urb->UrbHeader.Function == URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE)
        return &urb->UrbControlDescriptorRequest.TransferBuffer;
    if (urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION)
        return (PVOID *)&urb->UrbSelectConfiguration.ConfigurationDescriptor;
    return NULL;
}

static void urbFill(PVOID storage, PIO_STACK_LOCATION next, PVOID context)
{
    WH_URB_COPY *copy = context;
    PURB urb = storage;
    PVOID *buffer;
    WhCopy(urb, copy->Urb, copy->UrbBytes);
    buffer = urbBuffer(urb);
    if (buffer && copy->Buffer) {
        PUCHAR mine = (PUCHAR)storage + URB_COPY_ALIGN(copy->UrbBytes);
        WhCopy(mine, copy->Buffer, copy->BufferBytes);
        *buffer = mine;
    }
    next->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    next->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    next->Parameters.Others.Argument1 = urb;
}

static void urbClaim(PVOID storage, PVOID context)
{
    WH_URB_COPY *copy = context;
    PURB urb = storage;
    PVOID *buffer = urbBuffer(urb);
    if (buffer && copy->Buffer) {
        if (copy->BufferOut)
            WhCopy(copy->Buffer, (PUCHAR)storage + URB_COPY_ALIGN(copy->UrbBytes), copy->BufferBytes);
        *buffer = copy->Buffer;
    }
    WhCopy(copy->Urb, urb, copy->UrbBytes);
}

static NTSTATUS submitUrb(PDEVICE_OBJECT target, PURB urb)
{
    WH_URB_COPY copy;
    PVOID *buffer = urbBuffer(urb);
    PIRP irp;
    NTSTATUS status;
    copy.Urb = urb;
    copy.UrbBytes = urb->UrbHeader.Length;
    copy.Buffer = buffer ? *buffer : NULL;
    copy.BufferBytes = 0;
    copy.BufferOut = FALSE;
    if (copy.Buffer && urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION)
        copy.BufferBytes = ((PUSB_CONFIGURATION_DESCRIPTOR)copy.Buffer)->wTotalLength;
    else if (copy.Buffer) {
        copy.BufferBytes = urb->UrbControlDescriptorRequest.TransferBufferLength;
        copy.BufferOut = TRUE;
    }
    irp = IoAllocateIrp(target->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    status = WhCallOwned(target, irp, URB_COPY_ALIGN(copy.UrbBytes) + copy.BufferBytes, urbFill, urbClaim, &copy);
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
    /* Retirement has closed admission. Drain any select already inside. */
    WhWaitForSingleObject(&f->Select, Executive, KernelMode, FALSE, NULL);
    KeSetEvent(&f->Select, IO_NO_INCREMENT, FALSE);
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
#ifdef WK_AVSTREAM_TRACE
    f->TraceVideo = id->Class == 0x0e;   /* USB video class */
    if (f->TraceVideo) {
        PUCHAR d = (PUCHAR)view + view->bLength, end = (PUCHAR)view + view->wTotalLength;
        UCHAR number = 0, alt = 0;
        for (; d < end; d += d[0]) {
            if (d[1] == USB_INTERFACE_DESCRIPTOR_TYPE) { number = d[2]; alt = d[3]; }
            if (d[1] == USB_ENDPOINT_DESCRIPTOR_TYPE && d[0] >= 7 && (d[3] & 3) == 1) {
                USHORT maxPacket = (USHORT)(d[4] | (d[5] << 8));
                WhLog("host: composite USB iso descriptor interface %u alt %u ep %02x interval %u wMaxPacketSize %04x\n",
                      number, alt, d[2], d[6], maxPacket);
            }
        }
    }
#endif
    /* NT 3.1 rejects a level-zero KMUTEX at the thread's initial mutex
     * level. A synchronization event serializes these passive-level
     * selects and retirement without the mutex level check. */
    KeInitializeEvent(&f->Select, SynchronizationEvent, TRUE);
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
    WhWaitForSingleObject(&f->Select, Executive, KernelMode, FALSE, NULL);
    if (!online) f->Selected = FALSE;
    WK_XCHG(&f->Online, online);
    KeSetEvent(&f->Select, IO_NO_INCREMENT, FALSE);
}

static BOOLEAN ownsInterface(const WH_USB_COMPOSITE_FUNCTION *f, USHORT number)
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

#ifdef WK_AVSTREAM_TRACE
static void traceAlternate(PUSBD_INTERFACE_INFORMATION info, USHORT length, NTSTATUS status, USBD_STATUS usbd)
{
    ULONG i, capacity = (length - INTERFACE_HEADER) / sizeof(USBD_PIPE_INFORMATION);
    WhLog("host: composite USB lower select interface %u alt %u status %08x USBD %08x\n",
          info->InterfaceNumber, info->AlternateSetting, status, usbd);
    if (!NT_SUCCESS(status)) return;
    for (i = 0; i < info->NumberOfPipes && i < capacity; ++i) {
        PUSBD_PIPE_INFORMATION p = &info->Pipes[i];
        WhLog("host: composite USB pipe %p ep %02x type %u interval %u maximum %u\n",
              p->PipeHandle, p->EndpointAddress, p->PipeType, p->Interval, p->MaximumPacketSize);
    }
}
#endif

static NTSTATUS selectInterface(WH_USB_COMPOSITE_FUNCTION *f, PUSBD_INTERFACE_INFORMATION info, PURB lower)
{
    NTSTATUS status;
    WhZero(lower, SELECT_HEADER);
    lower->UrbHeader.Length = (USHORT)(SELECT_HEADER + info->Length);
    lower->UrbHeader.Function = URB_FUNCTION_SELECT_INTERFACE;
    lower->UrbSelectInterface.ConfigurationHandle = f->Configuration;
    WhCopy(&lower->UrbSelectInterface.Interface, info, info->Length);
    status = submitUrb(f->Target, lower);
#ifdef WK_AVSTREAM_TRACE
    if (f->TraceVideo) traceAlternate(&lower->UrbSelectInterface.Interface, info->Length, status, lower->UrbHeader.Status);
#endif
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
    WhWaitForSingleObject(&f->Select, Executive, KernelMode, FALSE, NULL);
    if (!f->Online) status = STATUS_DEVICE_NOT_CONNECTED;
    else if (urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION) status = selectConfiguration(f, urb);
    else if (urb->UrbHeader.Length >= SELECT_HEADER &&
        urb->UrbSelectInterface.ConfigurationHandle == (USBD_CONFIGURATION_HANDLE)f && f->Selected &&
        validInterface(f, &urb->UrbSelectInterface.Interface, urb->UrbHeader.Length - SELECT_HEADER)) {
#ifdef WK_AVSTREAM_TRACE
        USHORT length = urb->UrbSelectInterface.Interface.Length;
#endif
        urb->UrbSelectInterface.ConfigurationHandle = f->Configuration;
        status = submitUrb(f->Target, urb);
        urb->UrbSelectInterface.ConfigurationHandle = (USBD_CONFIGURATION_HANDLE)f;
#ifdef WK_AVSTREAM_TRACE
        if (f->TraceVideo) traceAlternate(&urb->UrbSelectInterface.Interface, length, status, urb->UrbHeader.Status);
#endif
    }
#ifdef WK_AVSTREAM_TRACE
    if (f->TraceVideo)
        WhLog("host: composite USB select function %04x status %08x\n", urb->UrbHeader.Function, status);
#endif
    KeSetEvent(&f->Select, IO_NO_INCREMENT, FALSE);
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
#ifdef WK_AVSTREAM_TRACE
    if (pdo->UsbFunction->TraceVideo && urb->UrbHeader.Function == URB_FUNCTION_SELECT_INTERFACE &&
        urb->UrbHeader.Length >= SELECT_HEADER + INTERFACE_HEADER) {
        PUSBD_INTERFACE_INFORMATION info = &urb->UrbSelectInterface.Interface;
        WhLog("host: composite USB requested interface %u alt %u length %u IRQL %u\n",
              info->InterfaceNumber, info->AlternateSetting, info->Length, KeGetCurrentIrql());
    }
#endif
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
        /* The lower URB mapping uses driver-supplied LanguageId for USB
         * wIndex (the interface here). Index selects the descriptor. */
        return urb->UrbHeader.Length >= sizeof(urb->UrbControlDescriptorRequest) &&
            ownsInterface(f, urb->UrbControlDescriptorRequest.LanguageId);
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

#ifdef WK_AVSTREAM_TRACE
/* USB Video Class specification, section 2.4.3.3: the payload header's
 * first two bytes are bHeaderLength and bmHeaderInfo (FID, EOF, ERR). */
static NTSTATUS NTAPI traceIsoDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    PURB urb = IoGetCurrentIrpStackLocation(irp)->Parameters.Others.Argument1;
    struct _URB_ISOCH_TRANSFER *t = &urb->UrbIsochronousTransfer;
    ULONG limit = (t->Hdr.Length - FIELD_OFFSET(struct _URB_ISOCH_TRANSFER, IsoPacket)) /
                  sizeof(USBD_ISO_PACKET_DESCRIPTOR);
    ULONG i, ok = 0, empty = 0, bytes = 0, max = 0, headers = 0, eof = 0, err = 0;
    ULONG firstError = 0, sampleLength = 0, sampleFlags = 0;
    ULONG extent = (ULONG)(ULONG_PTR)context;
    PUCHAR data = t->TransferBuffer;
    PMDL mdl = t->TransferBufferMDL;
    (void)device;
    if (mdl) {
        data = NULL;
        if (extent > MmGetMdlByteCount(mdl)) extent = MmGetMdlByteCount(mdl);
        /* The controller has already accessed the buffer. Inspect any
         * existing system mapping without creating one at completion. */
        if (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL))
            data = MmGetSystemAddressForMdl(mdl);
    }
    for (i = 0; i < limit && i < t->NumberOfPackets; ++i) {
        USBD_ISO_PACKET_DESCRIPTOR *p = &t->IsoPacket[i];
        PUCHAR header;
        if (p->Status != USBD_STATUS_SUCCESS) {
            if (!firstError) firstError = p->Status;
            continue;
        }
        ++ok;
        if (!p->Length) ++empty;
        bytes += p->Length;
        if (p->Length > max) max = p->Length;
        if (!data || p->Length < 2 || p->Offset >= extent || p->Length > extent - p->Offset) continue;
        header = data + p->Offset;
        if (header[0] < 2 || header[0] > p->Length) continue;
        if (!headers) { sampleLength = header[0]; sampleFlags = header[1]; }
        ++headers;
        if (header[1] & 0x02) ++eof;
        if (header[1] & 0x40) ++err;
    }
    WhLog("host: composite USB iso IN done IRP %p status %08x USBD %08x start %u packets %u ok %u empty %u bytes %u max %u errors %u first %08x\n",
          irp, irp->IoStatus.Status, t->Hdr.Status, t->StartFrame, t->NumberOfPackets, ok, empty, bytes, max,
          t->ErrorCount, firstError);
    if (headers)
        WhLog("host: composite USB UVC IRP %p headers %u EOF %u ERR %u first length %u flags %02x\n",
              irp, headers, eof, err, sampleLength, sampleFlags);
    if (irp->PendingReturned) IoMarkIrpPending(irp);
    return STATUS_SUCCESS;
}

static void traceForward(WH_USB_COMPOSITE_FUNCTION *f, PIRP irp, PURB urb)
{
    if (!f->TraceVideo || !urb) return;
    if (urb->UrbHeader.Function == URB_FUNCTION_ISOCH_TRANSFER) {
        struct _URB_ISOCH_TRANSFER *t = &urb->UrbIsochronousTransfer;
        ULONG seq;
        if (t->Hdr.Length < FIELD_OFFSET(struct _URB_ISOCH_TRANSFER, IsoPacket) ||
            !(t->TransferFlags & USBD_TRANSFER_DIRECTION_IN)) return;
        /* Bound debug-port output during sustained capture. */
        seq = (ULONG)WhInterlockedFetchAdd(&f->IsoRequests, 1);
        if (seq >= 32 && (seq & 511)) return;
        WhLog("host: composite USB iso IN forward %u IRP %p pipe %p flags %08x start %u packets %u bytes %u\n",
              seq, irp, t->PipeHandle, t->TransferFlags, t->StartFrame, t->NumberOfPackets, t->TransferBufferLength);
        /* The controller may replace TransferBufferLength with actual bytes.
         * Keep the submitted extent for checking packet offsets at completion. */
        IoSetCompletionRoutine(irp, traceIsoDone, (PVOID)(ULONG_PTR)t->TransferBufferLength, TRUE, TRUE, TRUE);
    } else if (urb->UrbHeader.Function == URB_FUNCTION_CLASS_INTERFACE) {
        struct _URB_CONTROL_VENDOR_OR_CLASS_REQUEST *r = &urb->UrbControlVendorClassRequest;
        WhLog("host: composite USB class interface IRP %p request %02x value %04x index %04x bytes %u\n",
              irp, r->Request, r->Value, r->Index, r->TransferBufferLength);
    }
}
#endif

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
        case URB_FUNCTION_ISOCH_TRANSFER: {
            const struct _URB_ISOCH_TRANSFER *r = &urb->UrbIsochronousTransfer;
            ULONG offset = FIELD_OFFSET(struct _URB_ISOCH_TRANSFER, IsoPacket);
            /* XP DDK usbdi.h: NumberOfPackets sizes the variable descriptor
             * array. Keep the original IRP for the controller's cancel path. */
            if (r->Hdr.Length < offset || !r->NumberOfPackets || !r->PipeHandle ||
                r->NumberOfPackets > (r->Hdr.Length - offset) / sizeof(r->IsoPacket[0]))
                goto complete;
            break;
        }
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
#ifdef WK_AVSTREAM_TRACE
    traceForward(f, irp, urb);
#endif
    return WhCallDriver(f->Target, irp);

complete:
    return completeUrb(irp, urb, status);
}
