/* Bridge from the driver host to WINUSB's NT client interface (first stage).
 *
 * WINUSB (WINUSBNT.SYS, a separate package) drives the USB host controllers
 * of NT 3.1 - 4.0 and exposes every device it enumerates through
 * \Device\WinUsbDev with a table of functions (winusbcli.h, interface
 * version 3: Register, GetInfo, GetDescriptor, Control, Transfer, Submit,
 * Cancel, Abort). This stage registers the host as a WINUSB client, keeps
 * the list of present devices, reads each device descriptor through the
 * bridge and reports which hosted drivers' INF hardware IDs
 * (USB\VID_xxxx&PID_yyyy, USB\CLASS_xx) match.
 *
 * Second stage: for a match the host makes a USB physical device object
 * (hpnp.c, WhPnpStartUsb) and starts the hosted driver's stack on it; the
 * driver's URBs (IOCTL_INTERNAL_USB_SUBMIT_URB) become bridge calls here:
 * descriptors, configuration and interface selection (with pipe handles),
 * standard / class / vendor control requests, feature and status requests on
 * endpoint 0 through Control (at PASSIVE_LEVEL, from a worker when the URB
 * comes at a higher level), bulk and interrupt transfers through Submit
 * (asynchronous, cancellable), abort and reset of pipes, and isochronous
 * transfers through SubmitIso when WINUSB has it (client interface 4).
 *
 * The structure layouts below follow winusbcli.h of WINUSB (GPL-2.0, same
 * author), version 3. */
#include "host.h"
#include "htree.h"
#include "hiso.h"
#ifdef _MSC_VER
/* The Windows 2000 DDK has no usb.h; usbdi.h holds what it declares. */
#include <usbdi.h>
#else
#include <usb.h>
#endif
/* Names of Windows XP's usb.h (WDK 7.1 inc/api/usb.h) the 2000 DDK lacks. */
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
#include <usbioctl.h>

#define UC_CALL __cdecl
typedef struct {
    ULONG Id;
    USHORT Vid, Pid, BcdDevice;
    UCHAR Class, SubClass, Protocol, Speed, NumInterfaces, Pad;
    char Manufacturer[32];
    char Product[48];
} UC_DEVINFO;
typedef struct {
    void *Context;
    void (UC_CALL *Arrival)(void *context, const UC_DEVINFO *info);
    void (UC_CALL *Removal)(void *context, ULONG id);
} UC_CLIENT;
typedef struct UC_XFER_ {
    ULONG Id;
    UCHAR Endpoint, Pad[3];
    void *Buf;
    ULONG Len, Actual;
    int Status;
    void (UC_CALL *Complete)(struct UC_XFER_ *x);
    void *Context, *Private;
} UC_XFER;
typedef struct UC_ISO_PACKET_ { ULONG Offset, Length, Actual; int Status; } UC_ISO_PACKET;
typedef struct {
    ULONG Version, Size;
    int (UC_CALL *Register)(const UC_CLIENT *client);
    void (UC_CALL *Unregister)(const UC_CLIENT *client);
    int (UC_CALL *GetInfo)(ULONG id, UC_DEVINFO *info);
    int (UC_CALL *GetDescriptor)(ULONG id, UCHAR type, UCHAR index, void *buffer, ULONG length, ULONG *actual);
    int (UC_CALL *Control)(ULONG id, UCHAR requestType, UCHAR request, USHORT value, USHORT index, void *buffer,
                           USHORT length, ULONG timeoutMs, ULONG *actual);
    int (UC_CALL *Transfer)(ULONG id, UCHAR endpoint, void *buffer, ULONG length, ULONG timeoutMs, ULONG *actual);
    int (UC_CALL *Claim)(ULONG id, int claim);
    int (UC_CALL *Submit)(UC_XFER *x);           /* version 3 */
    void (UC_CALL *Cancel)(UC_XFER *x);
    int (UC_CALL *Abort)(ULONG id, UCHAR endpoint);
    int (UC_CALL *SubmitIso)(UC_XFER *x, struct UC_ISO_PACKET_ *packets, ULONG count);   /* version 4 */
} WINUSB_DEV_IF;
#define UC_ISO_MAX 256
#define UC_XFER_MAX 0x40000
#define UC_ERR_NODEV (-5)
#define UC_ERR_BUSY (-9)
#define UC_ERR_CANCELLED (-10)
typedef struct {
    ULONG Kind, Number;
    void *Self;
    ULONG Magic;
    const WINUSB_DEV_IF *If;
} WINUSB_DEV_EXT;
#define WINUSB_DEV_EXT_MAGIC 0x56444E55UL

/* What HOSTCTL usb receives for each device (WH_IOCTL_USB). */
typedef struct {
    ULONG Id;
    USHORT Vid, Pid, BcdDevice, BcdUsb;
    UCHAR Class, SubClass, Protocol, Speed;
    UCHAR NumInterfaces, MaxPacket0, Configurations, DescriptorStatus;   /* 0: descriptor read through the bridge */
    ULONG DeviceStatus;                                                    /* GET_STATUS(device), or ~0 */
    char Product[48];
    char Match[64];                                                        /* hosted service whose INF lists the device */
} WH_USB_DEVICE;

#define WH_USB_MAX 16
static const WINUSB_DEV_IF *usbIf;
static BOOLEAN usbIso;                         /* WINUSB has SubmitIso (version 4) */
static PFILE_OBJECT usbFile;
static WH_USB_DEVICE usbDevices[WH_USB_MAX];
static ULONG usbCount;
static KSPIN_LOCK usbLock;
static BOOLEAN usbRegistered;

static void hex4(char *out, ULONG v)
{
    static const char digits[] = "0123456789ABCDEF";
    int i;
    for (i = 3; i >= 0; --i) { out[i] = digits[v & 15]; v >>= 4; }
}

/* Hosted drivers whose HardwareIds contain USB\VID_vvvv&PID_pppp or USB\CLASS_cc. */
static void matchDriver(WH_USB_DEVICE *d)
{
    char vidpid[] = "USB\\VID_0000&PID_0000", cls[] = "USB\\CLASS_00";
    WH_DRIVER *driver;
    hex4(vidpid + 8, d->Vid);
    hex4(vidpid + 17, d->Pid);
    cls[10] = "0123456789ABCDEF"[d->Class >> 4];
    cls[11] = "0123456789ABCDEF"[d->Class & 15];
    for (driver = WhDrivers; driver; driver = driver->Next) {
        PWCHAR p = driver->HardwareIds;
        if (!p) continue;
        for (; *p; p += WhWcsLen(p) + 1) {
            ULONG i;
            BOOLEAN a = TRUE, b = TRUE;
            for (i = 0; vidpid[i] && p[i]; ++i) if (p[i] != (WCHAR)vidpid[i]) { a = FALSE; break; }
            if (vidpid[i]) a = FALSE;
            for (i = 0; cls[i] && p[i]; ++i) if (p[i] != (WCHAR)cls[i]) { b = FALSE; break; }
            if (cls[i]) b = FALSE;
            if (a || b) {
                for (i = 0; driver->Service[i] && i < sizeof(d->Match) - 1; ++i) d->Match[i] = (char)driver->Service[i];
                d->Match[i] = 0;
                return;
            }
        }
    }
}

/* ------------------------------------------------------ USB device objects */

/* The host's state of a WINUSB device that a hosted driver runs on. */
typedef struct {
    ULONG Id;
    BOOLEAN Gone;
    UCHAR Speed;
    PUSB_CONFIGURATION_DESCRIPTOR Config;      /* the selected configuration (a copy) */
    WH_PDO *Pdo;
    struct {
        volatile LONG Submitting;
        ULONG NextFrame;
        UCHAR Interval;
    } Iso[32];
} WH_USBDEV;
static WH_USBDEV *usbHosted[WH_USB_MAX];

#define PIPE_TAG 0x55000000UL
static USBD_PIPE_HANDLE pipeHandle(WH_USBDEV *u, UCHAR ep) { return (USBD_PIPE_HANDLE)(PIPE_TAG | (u->Id & 0xffff) << 8 | ep); }
static int pipeEndpoint(USBD_PIPE_HANDLE h)
{
    ULONG v = (ULONG)(ULONG_PTR)h;
    return (v & 0xff000000UL) == PIPE_TAG ? (int)(v & 0xff) : -1;
}

static WH_DRIVER *driverOf(const char *service)
{
    WH_DRIVER *driver;
    for (driver = WhDrivers; driver; driver = driver->Next) {
        ULONG i;
        for (i = 0; service[i] && driver->Service[i] == (WCHAR)service[i]; ++i) ;
        if (!service[i] && !driver->Service[i]) return driver;
    }
    return NULL;
}

/* A device a hosted driver's INF lists: its physical device object and stack (once). */
static void startHosted(WH_USB_DEVICE *d)
{
    WH_DRIVER *driver = driverOf(d->Match);
    WH_USBDEV *u;
    PDEVICE_OBJECT pdo = NULL;
    ULONG i, slot = WH_USB_MAX;
    NTSTATUS status;
    for (i = 0; i < WH_USB_MAX; ++i) {
        if (usbHosted[i] && usbHosted[i]->Id == d->Id && !usbHosted[i]->Gone) return;
        if (!usbHosted[i] && slot == WH_USB_MAX) slot = i;
    }
    if (!driver || slot == WH_USB_MAX || !driver->CanAdd) return;
    u = WhAlloc(NonPagedPool, sizeof(*u));
    if (!u) return;
    WhZero(u, sizeof(*u));
    u->Id = d->Id;
    u->Speed = d->Speed;
    usbHosted[slot] = u;
    status = WhPnpStartUsb(driver, d->Id, d->Vid, d->Pid, d->BcdDevice, d->Class, d->SubClass, d->Protocol, u, &pdo);
    if (NT_SUCCESS(status) || (status == STATUS_DEVICE_NOT_READY && pdo))
        u->Pdo = WhPdoFromDevice(pdo);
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
    if (*length > 0xffff) *length = 0xffff;
    r = u->Gone ? UC_ERR_NODEV : usbIf->Control(u->Id, type, request, value, index, data, (USHORT)*length, 5000, &actual);
    *length = r == 0 ? actual : 0;
    urb->UrbHeader.Status = usbdStatus(r);
    return ntStatus(r);
}

static PUSB_INTERFACE_DESCRIPTOR findInterface(PUSB_CONFIGURATION_DESCRIPTOR c, UCHAR number, UCHAR alternate)
{
    PUCHAR p = (PUCHAR)c, end = p + c->wTotalLength;
    while (p + 2 <= end && p[0] >= 2 && p + p[0] <= end) {
        if (p[1] == USB_INTERFACE_DESCRIPTOR_TYPE && p[0] >= 9 && p[2] == number && p[3] == alternate)
            return (PUSB_INTERFACE_DESCRIPTOR)p;
        p += p[0];
    }
    return NULL;
}

/* fills a USBD_INTERFACE_INFORMATION from the selected configuration (usbd's way) */
static NTSTATUS fillInterface(WH_USBDEV *u, PUSBD_INTERFACE_INFORMATION info)
{
    PUSB_INTERFACE_DESCRIPTOR id = u->Config ? findInterface(u->Config, info->InterfaceNumber, info->AlternateSetting) : NULL;
    PUCHAR p, end;
    ULONG n = 0;
    if (!id) return STATUS_INVALID_PARAMETER;
    if (info->Length < sizeof(USBD_INTERFACE_INFORMATION) + (id->bNumEndpoints ? id->bNumEndpoints - 1 : 0) * sizeof(USBD_PIPE_INFORMATION))
        return STATUS_BUFFER_TOO_SMALL;
    info->Class = id->bInterfaceClass;
    info->SubClass = id->bInterfaceSubClass;
    info->Protocol = id->bInterfaceProtocol;
    info->NumberOfPipes = id->bNumEndpoints;
    info->InterfaceHandle = (USBD_INTERFACE_HANDLE)(ULONG_PTR)(0x49000000UL | id->bInterfaceNumber << 8 | id->bAlternateSetting);
    end = (PUCHAR)u->Config + u->Config->wTotalLength;
    for (p = (PUCHAR)id + id->bLength; p + 2 <= end && p[0] >= 2 && n < id->bNumEndpoints; p += p[0]) {
        PUSB_ENDPOINT_DESCRIPTOR e = (PUSB_ENDPOINT_DESCRIPTOR)p;
        PUSBD_PIPE_INFORMATION pipe = &info->Pipes[n];
        if (p[1] == USB_INTERFACE_DESCRIPTOR_TYPE) break;
        if (p[1] != USB_ENDPOINT_DESCRIPTOR_TYPE || p[0] < 7) continue;
        pipe->MaximumPacketSize = e->wMaxPacketSize & 0x7ff;
        pipe->EndpointAddress = e->bEndpointAddress;
        pipe->Interval = e->bInterval;
        pipe->PipeType = (USBD_PIPE_TYPE)(e->bmAttributes & 3);
        u->Iso[WhIsoEndpoint(e->bEndpointAddress)].Interval =
            pipe->PipeType == UsbdPipeTypeIsochronous ? e->bInterval : 0;
        pipe->PipeHandle = pipeHandle(u, e->bEndpointAddress);
        if (!pipe->MaximumTransferSize || pipe->MaximumTransferSize > UC_XFER_MAX) pipe->MaximumTransferSize = UC_XFER_MAX;
        ++n;
    }
    info->NumberOfPipes = n;
    return STATUS_SUCCESS;
}

static NTSTATUS selectConfiguration(WH_USBDEV *u, PURB urb)
{
    PUSB_CONFIGURATION_DESCRIPTOR c = urb->UrbSelectConfiguration.ConfigurationDescriptor;
    PUSBD_INTERFACE_INFORMATION info = &urb->UrbSelectConfiguration.Interface;
    PUCHAR end = (PUCHAR)urb + urb->UrbHeader.Length;
    ULONG zero = 0, i;
    NTSTATUS status;
    if (!c) {                                          /* unconfigured */
        status = control(u, urb, 0x00, USB_REQUEST_SET_CONFIGURATION, 0, 0, NULL, NULL, &zero);
        urb->UrbSelectConfiguration.ConfigurationHandle = NULL;
        return status;
    }
    status = control(u, urb, 0x00, USB_REQUEST_SET_CONFIGURATION, c->bConfigurationValue, 0, NULL, NULL, &zero);
    if (!NT_SUCCESS(status)) return status;
    if (u->Config) ExFreePool(u->Config);
    u->Config = WhAlloc(NonPagedPool, c->wTotalLength);
    if (!u->Config) { urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER; return STATUS_INSUFFICIENT_RESOURCES; }
    WhCopy(u->Config, c, c->wTotalLength);
    for (i = 0; i < c->bNumInterfaces && (PUCHAR)info + sizeof(*info) <= end; ++i) {
        if (info->AlternateSetting) {
            zero = 0;
            control(u, urb, 0x01, USB_REQUEST_SET_INTERFACE, info->AlternateSetting, info->InterfaceNumber, NULL, NULL, &zero);
        }
        status = fillInterface(u, info);
        if (!NT_SUCCESS(status)) { urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER; return status; }
        info = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)info + info->Length);
    }
    urb->UrbSelectConfiguration.ConfigurationHandle = (USBD_CONFIGURATION_HANDLE)u;
    urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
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
    switch (f) {
    case URB_FUNCTION_SELECT_CONFIGURATION:
        return selectConfiguration(u, urb);
    case URB_FUNCTION_SELECT_INTERFACE: {
        PUSBD_INTERFACE_INFORMATION info = &urb->UrbSelectInterface.Interface;
        ULONG zero = 0;
        NTSTATUS status = control(u, urb, 0x01, USB_REQUEST_SET_INTERFACE, info->AlternateSetting,
                                  info->InterfaceNumber, NULL, NULL, &zero);
        if (NT_SUCCESS(status)) status = fillInterface(u, info);
        urb->UrbHeader.Status = NT_SUCCESS(status) ? USBD_STATUS_SUCCESS : urb->UrbHeader.Status;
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
        UCHAR type = (UCHAR)(v->RequestTypeReservedBits | r |
                             (f >= URB_FUNCTION_CLASS_DEVICE && f != URB_FUNCTION_VENDOR_OTHER ? 0x20 : 0x40) |
                             (v->TransferFlags & USBD_TRANSFER_DIRECTION_IN ? 0x80 : 0));
        return control(u, urb, type, v->Request, v->Value, v->Index, v->TransferBuffer, v->TransferBufferMDL,
                       &v->TransferBufferLength);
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
        int ep = pipeEndpoint(urb->UrbPipeRequest.PipeHandle);
        if (ep < 0) break;
        if (!u->Gone) usbIf->Abort(u->Id, (UCHAR)ep);
        urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
        return STATUS_SUCCESS;
    }
    case URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL: case URB_FUNCTION_SYNC_RESET_PIPE:
    case URB_FUNCTION_SYNC_CLEAR_STALL: {
        int ep = pipeEndpoint(urb->UrbPipeRequest.PipeHandle);
        ULONG zero = 0;
        if (ep < 0) break;
        if (!u->Gone) usbIf->Abort(u->Id, (UCHAR)ep);
        if (f == URB_FUNCTION_SYNC_RESET_PIPE) { urb->UrbHeader.Status = USBD_STATUS_SUCCESS; return STATUS_SUCCESS; }
        return control(u, urb, 0x02, USB_REQUEST_CLEAR_FEATURE, USB_FEATURE_ENDPOINT_STALL, (USHORT)ep, NULL, NULL, &zero);
    }
    case URB_FUNCTION_GET_CURRENT_FRAME_NUMBER:
        /* WINUSB v4 exposes no controller frame clock. The per-pipe
         * logical positions on completed iso transfers are not that clock. */
        urb->UrbGetCurrentFrameNumber.FrameNumber = 0;
        urb->UrbHeader.Status = USBD_STATUS_SUCCESS;
        return STATUS_SUCCESS;
    }
    urb->UrbHeader.Status = USBD_STATUS_INVALID_URB_FUNCTION;
    return STATUS_NOT_SUPPORTED;
}

/* a bulk / interrupt transfer through Submit; the IRP completes from the Complete callback */
typedef struct {
    UC_XFER X;
    PIRP Irp;
    PURB Urb;
    LONG Refs;                                         /* the completion, and the cancel routine */
    WORK_QUEUE_ITEM CancelWork;
    ULONG IsoCount;                                    /* isochronous: the packets below */
    ULONG IsoStartFrame;
    UC_ISO_PACKET Iso[1];
} WH_XFER;

static void xferPut(WH_XFER *w) { if (!WK_ADD_FETCH(&w->Refs, -1)) ExFreePool(w); }

static VOID NTAPI cancelWorker(PVOID context)
{
    WH_XFER *w = context;
    usbIf->Cancel(&w->X);                              /* PASSIVE_LEVEL: Complete follows */
    xferPut(w);
}

static VOID NTAPI cancelXfer(PDEVICE_OBJECT device, PIRP irp)
{
    WH_XFER *w = (WH_XFER *)irp->Tail.Overlay.DriverContext[0];
    (void)device;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    ExInitializeWorkItem(&w->CancelWork, cancelWorker, w);
    ExQueueWorkItem(&w->CancelWork, CriticalWorkQueue);
}

static void UC_CALL xferDone(UC_XFER *x)
{
    WH_XFER *w = (WH_XFER *)x;
    PIRP irp = w->Irp;
    PURB urb = w->Urb;
    if (w->IsoCount) {                                 /* each packet's result (usbport's way) */
        struct _URB_ISOCH_TRANSFER *t = &urb->UrbIsochronousTransfer;
        ULONG i, errors = 0;
        BOOLEAN in = (x->Endpoint & 0x80) != 0;
        for (i = 0; i < w->IsoCount; ++i) {
            BOOLEAN ok = x->Status == 0 && w->Iso[i].Status == 0;
            t->IsoPacket[i].Status = ok ? USBD_STATUS_SUCCESS : x->Status == UC_ERR_CANCELLED ? USBD_STATUS_CANCELED :
                                     USBD_STATUS_ISO_TD_ERROR;
            if (in) t->IsoPacket[i].Length = ok ? w->Iso[i].Actual : 0;
            if (!ok) ++errors;
        }
        t->ErrorCount = errors;
        t->StartFrame = w->IsoStartFrame;
        if (in) t->TransferBufferLength = x->Status == 0 ? x->Actual : 0;
        urb->UrbHeader.Status = x->Status == 0 && errors < w->IsoCount ? USBD_STATUS_SUCCESS :
                                x->Status ? usbdStatus(x->Status) : USBD_STATUS_ISOCH_REQUEST_FAILED;
        irp->IoStatus.Status = urb->UrbHeader.Status == USBD_STATUS_SUCCESS ? STATUS_SUCCESS : ntStatus(x->Status ? x->Status : -8);
        if (IoSetCancelRoutine(irp, NULL)) WK_FETCH_ADD(&w->Refs, -1);
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        xferPut(w);
        return;
    }
    urb->UrbBulkOrInterruptTransfer.TransferBufferLength = x->Status == 0 ? x->Actual : 0;
    urb->UrbHeader.Status = usbdStatus(x->Status);
    irp->IoStatus.Status = ntStatus(x->Status);
    if (IoSetCancelRoutine(irp, NULL)) WK_FETCH_ADD(&w->Refs, -1);   /* the cancel routine will not run */
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    xferPut(w);
}

/* bulk / interrupt (Submit), or isochronous (SubmitIso, the URB's packet list) */
static NTSTATUS bulkTransfer(WH_USBDEV *u, PIRP irp, PURB urb)
{
    struct _URB_BULK_OR_INTERRUPT_TRANSFER *t = &urb->UrbBulkOrInterruptTransfer;
    struct _URB_ISOCH_TRANSFER *iso = urb->UrbHeader.Function == URB_FUNCTION_ISOCH_TRANSFER ? &urb->UrbIsochronousTransfer : NULL;
    int ep = pipeEndpoint(iso ? iso->PipeHandle : t->PipeHandle), r;
    unsigned int isoPipe = 0;
    PVOID data = iso ? urbBuffer(iso->TransferBuffer, iso->TransferBufferMDL) : urbBuffer(t->TransferBuffer, t->TransferBufferMDL);
    ULONG length = iso ? iso->TransferBufferLength : t->TransferBufferLength, n = iso ? iso->NumberOfPackets : 0, i;
    WH_XFER *w;
    if (ep < 0 || !data || !length || length > UC_XFER_MAX || (iso && (!usbIso || !n || n > UC_ISO_MAX))) {
        urb->UrbHeader.Status = iso && !usbIso ? USBD_STATUS_INVALID_URB_FUNCTION : USBD_STATUS_INVALID_PARAMETER;
        return iso && !usbIso ? STATUS_NOT_SUPPORTED : STATUS_INVALID_PARAMETER;
    }
    if (u->Gone) { urb->UrbHeader.Status = USBD_STATUS_DEV_NOT_RESPONDING; return STATUS_DEVICE_NOT_CONNECTED; }
    w = WhAlloc(NonPagedPool, sizeof(*w) + (n ? n - 1 : 0) * sizeof(UC_ISO_PACKET));
    if (!w) { urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER; return STATUS_INSUFFICIENT_RESOURCES; }
    WhZero(w, sizeof(*w));
    w->IsoCount = n;
    for (i = 0; i < n; ++i) {                          /* a packet runs to the next one's offset */
        ULONG off = iso->IsoPacket[i].Offset, end = i + 1 < n ? iso->IsoPacket[i + 1].Offset : length;
        if (off > end || end > length) { ExFreePool(w); urb->UrbHeader.Status = USBD_STATUS_INVALID_PARAMETER; return STATUS_INVALID_PARAMETER; }
        w->Iso[i].Offset = off;
        w->Iso[i].Length = end - off;
        w->Iso[i].Actual = 0;
        w->Iso[i].Status = 0;
    }
    if (n) {
        isoPipe = WhIsoEndpoint((unsigned int)ep);
        /* Submit order is the only timeline the v4 interface exposes.
         * Take the position before calling SubmitIso, which can complete
         * inline. Keep the reservation ordered with submission, without
         * spinning on a completion that resubmits on this endpoint. A
         * failed SubmitIso leaves its reserved position as a gap. */
        if (WK_XCHG(&u->Iso[isoPipe].Submitting, 1)) {
            ExFreePool(w);
            urb->UrbHeader.Status = USBD_STATUS_ERROR_BUSY;
            return STATUS_DEVICE_BUSY;
        }
        w->IsoStartFrame = u->Iso[isoPipe].NextFrame;
        u->Iso[isoPipe].NextFrame += WhIsoFrameSpan(u->Speed, u->Iso[isoPipe].Interval, n);
    }
    w->X.Id = u->Id;
    w->X.Endpoint = (UCHAR)ep;
    w->X.Buf = data;
    w->X.Len = length;
    w->X.Complete = xferDone;
    w->Irp = irp;
    w->Urb = urb;
    w->Refs = 2;
    irp->Tail.Overlay.DriverContext[0] = w;
    IoMarkIrpPending(irp);
    (void)IoSetCancelRoutine(irp, cancelXfer);
    if (irp->Cancel && IoSetCancelRoutine(irp, NULL)) {
        if (n) WK_XCHG(&u->Iso[isoPipe].Submitting, 0);
        ExFreePool(w);
        urb->UrbHeader.Status = USBD_STATUS_CANCELED;
        irp->IoStatus.Status = STATUS_CANCELLED;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_PENDING;
    }
    r = n ? usbIf->SubmitIso(&w->X, w->Iso, n) : usbIf->Submit(&w->X);
    if (n) WK_XCHG(&u->Iso[isoPipe].Submitting, 0);
    if (r) {                                           /* not queued: Complete will not come */
        if (IoSetCancelRoutine(irp, NULL)) {
            ExFreePool(w);
        } else {
            WK_FETCH_ADD(&w->Refs, -1);            /* the cancel routine holds the other reference */
        }
        urb->UrbHeader.Status = n && r == UC_ERR_BUSY ? USBD_STATUS_ERROR_BUSY : usbdStatus(r);
        irp->IoStatus.Status = r == UC_ERR_BUSY ? STATUS_DEVICE_BUSY : ntStatus(r);
        IoCompleteRequest(irp, IO_NO_INCREMENT);
    }
    return STATUS_PENDING;
}

/* the URBs of a higher IRQL than PASSIVE_LEVEL that need endpoint 0: a worker */
typedef struct {
    WORK_QUEUE_ITEM Work;
    WH_USBDEV *Usb;
    PIRP Irp;
    PURB Urb;
} WH_URBWORK;

static VOID NTAPI urbWorker(PVOID context)
{
    WH_URBWORK *w = context;
    w->Irp->IoStatus.Status = urbPassive(w->Usb, w->Urb);
    IoCompleteRequest(w->Irp, IO_NO_INCREMENT);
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
        if (!urb || !u) { status = STATUS_INVALID_PARAMETER; break; }
        if (urb->UrbHeader.Function == URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER ||
            urb->UrbHeader.Function == URB_FUNCTION_ISOCH_TRANSFER) {
            status = bulkTransfer(u, irp, urb);
            /* The pending path owns completion, which can run inline. */
            if (status == STATUS_PENDING) return status;
            break;
        }
        if (KeGetCurrentIrql() > PASSIVE_LEVEL) {
            WH_URBWORK *w = WhAlloc(NonPagedPool, sizeof(*w));
            if (!w) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
            w->Usb = u; w->Irp = irp; w->Urb = urb;
            IoMarkIrpPending(irp);
            ExInitializeWorkItem(&w->Work, urbWorker, w);
            ExQueueWorkItem(&w->Work, DelayedWorkQueue);
            return STATUS_PENDING;
        }
        status = urbPassive(u, urb);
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

/* The descriptor and status reads of new devices run in a system worker thread: WINUSB's
 * callbacks must not block (winusbcli.h), and a control transfer from inside one could wait
 * for the worker that called it. */
static WORK_QUEUE_ITEM usbWork;
static LONG usbWorkQueued;

static VOID NTAPI readDevices(PVOID context)
{
    ULONG i;
    (void)context;
    WK_XCHG(&usbWorkQueued, 0);
    for (i = 0; i < WH_USB_MAX; ++i) {
        WH_USB_DEVICE d;
        UCHAR descriptor[18];
        ULONG actual = 0;
        USHORT status = 0;
        KIRQL old;
        KeAcquireSpinLock(&usbLock, &old);
        if (i >= usbCount || usbDevices[i].DescriptorStatus != 0xfd) { KeReleaseSpinLock(&usbLock, old); continue; }
        d = usbDevices[i];
        KeReleaseSpinLock(&usbLock, old);
        WhZero(descriptor, sizeof(descriptor));
        d.DescriptorStatus = (UCHAR)-usbIf->GetDescriptor(d.Id, 1, 0, descriptor, sizeof(descriptor), &actual);
        if (!d.DescriptorStatus && actual >= 18) {
            d.BcdUsb = (USHORT)(descriptor[2] | descriptor[3] << 8);
            d.MaxPacket0 = descriptor[7];
            d.Configurations = descriptor[17];
            if ((USHORT)(descriptor[8] | descriptor[9] << 8) != d.Vid) d.DescriptorStatus = 0xfe;
        } else if (!d.DescriptorStatus) d.DescriptorStatus = 0xff;
        d.DeviceStatus = usbIf->Control(d.Id, 0x80, 0, 0, 0, &status, 2, 1000, &actual) == 0 ? status : ~0UL;
        matchDriver(&d);
        if (d.Match[0]) startHosted(&d);
        WhLog("host: USB device %u %04x:%04x class %02x (%s), descriptor %u, bcdUSB %x%s%s\n", d.Id, d.Vid, d.Pid,
              d.Class, d.Product, d.DescriptorStatus, d.BcdUsb, d.Match[0] ? ", matches " : "", d.Match);
        KeAcquireSpinLock(&usbLock, &old);
        if (i < usbCount && usbDevices[i].Id == d.Id) usbDevices[i] = d;     /* still there */
        KeReleaseSpinLock(&usbLock, old);
    }
}

/* Called by WINUSB's worker thread at PASSIVE_LEVEL: record the device, read it later. */
static void UC_CALL arrival(void *context, const UC_DEVINFO *info)
{
    WH_USB_DEVICE d;
    ULONG i;
    KIRQL old;
    (void)context;
    WhZero(&d, sizeof(d));
    d.Id = info->Id;
    d.Vid = info->Vid; d.Pid = info->Pid; d.BcdDevice = info->BcdDevice;
    d.Class = info->Class; d.SubClass = info->SubClass; d.Protocol = info->Protocol; d.Speed = info->Speed;
    d.NumInterfaces = info->NumInterfaces;
    d.DescriptorStatus = 0xfd;                  /* not read yet */
    d.DeviceStatus = ~0UL;
    for (i = 0; i < sizeof(d.Product) - 1 && info->Product[i]; ++i) d.Product[i] = info->Product[i];
    KeAcquireSpinLock(&usbLock, &old);
    if (usbCount < WH_USB_MAX) usbDevices[usbCount++] = d;
    KeReleaseSpinLock(&usbLock, old);
    if (!WK_XCHG(&usbWorkQueued, 1)) ExQueueWorkItem(&usbWork, DelayedWorkQueue);
}

static void UC_CALL removal(void *context, ULONG id)
{
    ULONG i;
    KIRQL old;
    (void)context;
    KeAcquireSpinLock(&usbLock, &old);
    for (i = 0; i < usbCount; ++i)
        if (usbDevices[i].Id == id) { usbDevices[i] = usbDevices[--usbCount]; break; }
    for (i = 0; i < WH_USB_MAX; ++i)
        if (usbHosted[i] && usbHosted[i]->Id == id) usbHosted[i]->Gone = TRUE;   /* URBs fail from now on */
    KeReleaseSpinLock(&usbLock, old);
    WhLog("host: USB device %u removed\n", id);
}

static const UC_CLIENT client = { NULL, arrival, removal };

/* Connects to WINUSB when its device exists; returns quietly otherwise. */
NTSTATUS WhUsbBridgeStart(void)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    WINUSB_DEV_EXT *x;
    NTSTATUS status;
    int r;
    KeInitializeSpinLock(&usbLock);
    ExInitializeWorkItem(&usbWork, readDevices, NULL);
    RtlInitUnicodeString(&name, L"\\Device\\WinUsbDev");
    status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &usbFile, &device);
    if (!NT_SUCCESS(status)) { WhLog("host: WINUSB not present (%x)\n", status); return status; }
    x = device->DeviceExtension;
    if (!x || x->Magic != WINUSB_DEV_EXT_MAGIC || !x->If || x->If->Version < 3 ||
        x->If->Size < FIELD_OFFSET(WINUSB_DEV_IF, SubmitIso)) {
        WhLog("host: \\Device\\WinUsbDev has no client interface\n");
        ObDereferenceObject(usbFile); usbFile = NULL;
        return STATUS_NOT_SUPPORTED;
    }
    usbIf = x->If;
    usbIso = usbIf->Version >= 4 && usbIf->Size >= sizeof(WINUSB_DEV_IF);
    r = usbIf->Register(&client);
    WhLog("host: WINUSB client interface version %u, register -> %d\n", usbIf->Version, r);
    usbRegistered = r == 0;
    return r == 0 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

/* WINUSB's keys are read, never written: opened for reading only, an absent
 * key told from one that could not be opened. */
static int winUsbOpen(HANDLE root, PCWSTR path, PHANDLE key)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    NTSTATUS status;
    *key = NULL;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, root, NULL);
    status = ZwOpenKey(key, KEY_READ, &attributes);
    if (NT_SUCCESS(status)) return WH_REG_VALUE;
    *key = NULL;
    return status == STATUS_OBJECT_NAME_NOT_FOUND ? WH_REG_ABSENT : WH_REG_UNKNOWN;
}

/* One REG_DWORD of a key, as WH_REG_READ: absent when the key or the value
 * is not there, unknown for another type or size or any other failure. */
static WH_REG_READ winUsbValue(HANDLE key, int keyKind, PCWSTR name)
{
    WH_REG_READ r;
    ULONG type = 0, value = 0, bytes = sizeof(value);
    NTSTATUS status;
    r.Kind = keyKind == WH_REG_VALUE ? WH_REG_UNKNOWN : keyKind;
    r.Value = 0;
    if (keyKind != WH_REG_VALUE) return r;
    status = WhQueryValue(key, name, &type, &value, &bytes);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) r.Kind = WH_REG_ABSENT;
    else if (NT_SUCCESS(status) && type == REG_DWORD && bytes == sizeof(value)) { r.Kind = WH_REG_VALUE; r.Value = value; }
    return r;
}

/* Whether WINUSB's NT driver is loaded, or installed to start, before the
 * bridge registers, and which controllers its own settings leave out (design
 * record 0026). Its service is winusbnt on NT 3.1 - 4.0 (WINUSB 1.4's
 * MANUAL-NT.md, "Configuration"); its settings are read as it reads them
 * (src/nt/src/ntos.c, ReadConfig and QueryDword). WINUSB reads them once, at
 * its own start, so the host honours them only when WINUSB has not started:
 * when its device \Device\WinUsbDev is not there by name. A WINUSB already
 * loaded, or one whose device could not be looked up for another reason,
 * may have read other values, and its settings count as not set, which
 * leaves every controller it can take to it. What cannot be read for certain
 * counts the same way. */
void WhWinUsbRead(struct WH_WINUSB *w)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    PFILE_OBJECT file;
    HANDLE service, parameters = NULL;
    int deviceKind, serviceKind, parametersKind = WH_REG_ABSENT, fromService;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WinUsbDev");
    status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &file, &device);
    if (NT_SUCCESS(status)) {
        ObDereferenceObject(file);
        deviceKind = WH_REG_VALUE;
    } else deviceKind = status == STATUS_OBJECT_NAME_NOT_FOUND ? WH_REG_ABSENT : WH_REG_UNKNOWN;
    serviceKind = winUsbOpen(NULL, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\winusbnt", &service);
    if (serviceKind == WH_REG_VALUE) parametersKind = winUsbOpen(service, L"Parameters", &parameters);
    w->Present = WhWinUsbPresent(WhWinUsbLoaded(deviceKind), serviceKind, winUsbValue(service, serviceKind, L"Start"));
    w->DisableControllers = WhWinUsbSetting(winUsbValue(parameters, parametersKind, L"DisableControllers"),
                                            winUsbValue(service, serviceKind, L"DisableControllers"), &fromService);
    w->DisableTbt = WhWinUsbSetting(winUsbValue(parameters, parametersKind, L"DisableTbt"),
                                    winUsbValue(service, serviceKind, L"DisableTbt"), &fromService);
    if (WhWinUsbLoaded(deviceKind) && (w->DisableControllers != WH_WINUSB_NOT_SET || w->DisableTbt != WH_WINUSB_NOT_SET)) {
        WhLog("host: WINUSB may have started before the host (its device lookup gave %x): its settings are taken as not set\n",
              status);
        w->DisableControllers = w->DisableTbt = WH_WINUSB_NOT_SET;
    }
    if (parameters) ZwClose(parameters);
    if (service) ZwClose(service);
    if (w->Present)
        WhLog("host: WINUSB is %s; its DisableControllers %x, DisableTbt %x (ffffffff: not set)\n",
              deviceKind == WH_REG_VALUE ? "loaded" :
              deviceKind == WH_REG_UNKNOWN ? "of uncertain state (its device lookup failed)" :
              "installed to start, or its key not readable",
              w->DisableControllers, w->DisableTbt);
}

/* WH_IOCTL_USB: the device list. */
ULONG WhUsbList(PVOID buffer, ULONG capacity)
{
    ULONG n, bytes;
    KIRQL old;
    KeAcquireSpinLock(&usbLock, &old);
    n = capacity / sizeof(WH_USB_DEVICE);
    if (n > usbCount) n = usbCount;
    bytes = n * sizeof(WH_USB_DEVICE);
    WhCopy(buffer, usbDevices, bytes);
    KeReleaseSpinLock(&usbLock, old);
    return bytes;
}
