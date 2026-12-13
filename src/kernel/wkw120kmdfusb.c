/* The default control pipe for KMDF's USB targets on the 98 family's USB
 * stack (record 0084, section 3.4). Included by wkw120kmdf.c.
 *
 * KMDF 1.9 (fxusbdevicekm.cpp, FxUsbDevice::InitDevice and
 * FormatControlRequest) asks the device's stack for the USBDI bus interface
 * and, when it is answered, takes the stack for USBPORT: its control
 * transfers then carry USBD_DEFAULT_PIPE_TRANSFER and no pipe handle. When
 * the interface is refused it takes the stack for USBD and gives each
 * control transfer the default pipe handle the stack returned in the
 * device-descriptor request. 98 Second Edition's hub refuses the interface;
 * Me's hub answers it while Me's USBD still requires the handle and fails
 * the transfer with USBD_STATUS_INVALID_PIPE_HANDLE. The framework's
 * IofCallDriver is bound here (WKW120.VXD registers this name only while it
 * loads wdf01000.sys), so such a transfer leaves in the form KMDF itself
 * builds for USBD: the device's default pipe handle and no default-pipe
 * flag. The handle is learnt only at the bus-interface query. A device
 * whose descriptor request succeeds without a handle is remembered until a
 * removal or the next bus-interface query.
 * A probe still pending after 5 s is cancelled and, if it does not
 * complete, abandoned.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* Windows 2000 DDK usb100.h/usb.h/usbioctl.h/usbbusif.h and wdm.h (x86). */
#define WK_KUSB_SUBMIT_URB 0x00220003UL   /* IOCTL_INTERNAL_USB_SUBMIT_URB */
#define WK_KUSB_CONTROL_TRANSFER 0x0008   /* URB_FUNCTION_CONTROL_TRANSFER */
#define WK_KUSB_GET_DESCRIPTOR 0x000b     /* URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE */
#define WK_KUSB_DEFAULT_PIPE 0x00000008UL /* USBD_DEFAULT_PIPE_TRANSFER */
#define WK_KUSB_DEVICE_DESCRIPTOR 1       /* USB_DEVICE_DESCRIPTOR_TYPE */
#define WK_KUSB_DEVICE_DESCRIPTOR_BYTES 18
#define WK_KUSB_MJ_INTERNAL 0x0f          /* IRP_MJ_INTERNAL_DEVICE_CONTROL */
#define WK_KUSB_MJ_PNP 0x1b               /* IRP_MJ_PNP */
#define WK_KUSB_MN_REMOVE 0x02            /* IRP_MN_REMOVE_DEVICE */
#define WK_KUSB_MN_QUERY_INTERFACE 0x08   /* IRP_MN_QUERY_INTERFACE */
#define WK_KUSB_SLOTS 16
/* An answered interface whose descriptor request returned no handle. */
#define WK_KUSB_NONE ((PVOID)(ULONG_PTR)1)
#define WK_KUSB_WAIT_100NS (-50000000L)
#ifndef STATUS_IO_TIMEOUT
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xc00000b5L) /* ntstatus.h */
#endif
#define WK_KUSB_TAG 0x6273754bUL          /* 'Kusb' */

typedef struct {
    USHORT Length;
    USHORT Function;
    LONG Status;
    PVOID UsbdDeviceHandle;
    ULONG UsbdFlags;
} WK_KUSB_HEADER;                         /* _URB_HEADER */

typedef struct {
    WK_KUSB_HEADER Hdr;
    PVOID PipeHandle;
    ULONG TransferFlags;
} WK_KUSB_CONTROL;                        /* _URB_CONTROL_TRANSFER, its head */

typedef struct {
    WK_KUSB_HEADER Hdr;
    PVOID Reserved;                       /* the stack returns the default pipe here */
    ULONG Reserved0;
    ULONG TransferBufferLength;
    PVOID TransferBuffer;
    PVOID TransferBufferMDL;
    PVOID UrbLink;
    PVOID HcdArea[8];
    USHORT Reserved1;
    UCHAR Index;
    UCHAR DescriptorType;
    USHORT LanguageId;
    USHORT Reserved2;
} WK_KUSB_DESCRIPTOR;                     /* _URB_CONTROL_DESCRIPTOR_REQUEST */

typedef struct {
    USHORT Size;
    USHORT Version;
    PVOID Context;
    PVOID InterfaceReference;
    VOID (NTAPI *InterfaceDereference)(PVOID);
    PVOID Rest[8];
} WK_KUSB_BUSIF;                          /* INTERFACE, then USBDI v0 to v3 */

typedef struct {
    KEVENT done;
    LONG state;                           /* 0 waiting, 1 completed, 2 abandoned */
    UCHAR major;
    union {
        struct {
            WK_KUSB_DESCRIPTOR urb;
            UCHAR buffer[WK_KUSB_DEVICE_DESCRIPTOR_BYTES];
        } d;
        WK_KUSB_BUSIF busif;
    } u;
} WK_KUSB_CALL;

#if defined(_M_IX86) || defined(__i386__)
typedef char WK_KUSB_LAYOUT_CHECK[
    sizeof(WK_KUSB_HEADER) == 16 && sizeof(WK_KUSB_DESCRIPTOR) == 0x50 &&
    offsetof(WK_KUSB_CONTROL, PipeHandle) == offsetof(WK_KUSB_DESCRIPTOR, Reserved) ? 1 : -1];
#endif

static const GUID wkKusbUsbdi = {0xb1a96a13, 0x3de0, 0x4574,
    {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};   /* USB_BUS_INTERFACE_USBDI_GUID */

static KSPIN_LOCK wkKusbLock;
static PDEVICE_OBJECT wkKusbDevices[WK_KUSB_SLOTS];
static PVOID wkKusbPipes[WK_KUSB_SLOTS];
static LONG wkKusbFullLogged, wkKusbMissLogged, wkKusbLateLogged;
static ULONG wkKusbStamps[WK_KUSB_SLOTS]; /* when each entry was learnt */
static ULONG wkKusbClock;

static int wkKusbGuidIs(const GUID *a, const GUID *b)
{
    const UCHAR *x = (const UCHAR *)a, *y = (const UCHAR *)b;
    unsigned i;
    if (!a) return 0;
    for (i = 0; i < sizeof(GUID); ++i)
        if (x[i] != y[i]) return 0;
    return 1;
}

static PVOID wkKusbFind(PDEVICE_OBJECT device)
{
    PVOID pipe = NULL;
    KIRQL old;
    unsigned i;
    old = KfAcquireSpinLock(&wkKusbLock);
    for (i = 0; i < WK_KUSB_SLOTS; ++i)
        if (wkKusbDevices[i] == device) {
            pipe = wkKusbPipes[i];
            break;
        }
    KfReleaseSpinLock(&wkKusbLock, old);
    return pipe;
}

static void wkKusbStore(PDEVICE_OBJECT device, PVOID pipe)
{
    KIRQL old;
    unsigned i, slot = WK_KUSB_SLOTS;
    int full;
    old = KfAcquireSpinLock(&wkKusbLock);
    for (i = 0; i < WK_KUSB_SLOTS; ++i) {
        if (wkKusbDevices[i] == device) {
            slot = i;
            break;
        }
        if (!wkKusbDevices[i] && slot == WK_KUSB_SLOTS) slot = i;
    }
    /* A KMDF miniport's target is deleted without a removal IRP through the
     * framework, so a full table gives up its oldest entry; a target that
     * comes back asks the bus again and is learnt again. */
    full = slot == WK_KUSB_SLOTS;
    if (full) {
        /* The entry learnt longest ago: the largest age, which a wrap of
         * the clock does not change. */
        slot = 0;
        for (i = 1; i < WK_KUSB_SLOTS; ++i)
            if (wkKusbClock - wkKusbStamps[i] > wkKusbClock - wkKusbStamps[slot]) slot = i;
    }
    wkKusbDevices[slot] = device;
    wkKusbPipes[slot] = pipe;
    wkKusbStamps[slot] = ++wkKusbClock;
    KfReleaseSpinLock(&wkKusbLock, old);
    if (full && WK_CMPXCHG(&wkKusbFullLogged, 1, 0) == 0)
        DbgPrint("WKW120: KMDF USB default pipe table full; the oldest entry replaced\n");
}

static void wkKusbForget(PDEVICE_OBJECT device)
{
    KIRQL old;
    unsigned i;
    old = KfAcquireSpinLock(&wkKusbLock);
    for (i = 0; i < WK_KUSB_SLOTS; ++i)
        if (wkKusbDevices[i] == device) {
            wkKusbDevices[i] = NULL;
            wkKusbPipes[i] = NULL;
        }
    KfReleaseSpinLock(&wkKusbLock, old);
}

static NTSTATUS NTAPI wkKusbDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WK_KUSB_CALL *call = context;
    KIRQL old;
    LONG state;

    (void)device;
    old = KfAcquireSpinLock(&wkKusbLock);
    state = WK_CMPXCHG(&call->state, 1, 0);
    if (state == 0)
        KeSetEvent(&call->done, IO_NO_INCREMENT, FALSE);
    KfReleaseSpinLock(&wkKusbLock, old);
    if (state == 2) {
        /* A query reaches this path only after its 5 s timeout. Dereference
         * runs at completion IRQL, possibly DISPATCH_LEVEL. USBPORT allows
         * that IRQL. The 98-family hub's dereference is unverified there. */
        if (call->major == WK_KUSB_MJ_PNP && NT_SUCCESS(irp->IoStatus.Status) &&
            call->u.busif.InterfaceDereference)
            call->u.busif.InterfaceDereference(call->u.busif.Context);
        IoFreeIrp(irp);
        ExFreePool(call);
    }
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* One request of this image's own, waited for at PASSIVE_LEVEL for up to
 * 5 s. STATUS_IO_TIMEOUT means completion owns both the IRP and call.
 * On every other return the caller frees call. The stack arguments follow
 * wdm.h's Parameters.DeviceIoControl and Parameters.QueryInterface. */
static NTSTATUS wkKusbSend(PDEVICE_OBJECT device, WK_KUSB_CALL *call, UCHAR minor,
                           PVOID a1, PVOID a2, PVOID a3)
{
    PIRP irp;
    PIO_STACK_LOCATION next;
    NTSTATUS status;
    LARGE_INTEGER timeout;
    KIRQL old;
    int abandoned = 0;

    irp = IoAllocateIrp(device->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeEvent(&call->done, NotificationEvent, FALSE);
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;   /* a PnP IRP's first status */
    irp->IoStatus.Information = 0;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = call->major;
    next->MinorFunction = minor;
    next->Parameters.Others.Argument1 = a1;
    next->Parameters.Others.Argument2 = a2;
    next->Parameters.Others.Argument3 = a3;
    next->Parameters.Others.Argument4 = NULL;
    IoSetCompletionRoutine(irp, wkKusbDone, call, TRUE, TRUE, TRUE);
    status = IofCallDriver(device, irp);
    if (status == STATUS_PENDING) {
        timeout.QuadPart = WK_KUSB_WAIT_100NS;
        status = KeWaitForSingleObject(&call->done, Executive, KernelMode, FALSE, &timeout);
        if (status == STATUS_TIMEOUT) IoCancelIrp(irp);
        /* The completion must finish signalling before call can be freed.
         * IoCancelIrp can itself run completion, so it stays outside the lock. */
        old = KfAcquireSpinLock(&wkKusbLock);
        if (status == STATUS_TIMEOUT)
            abandoned = WK_CMPXCHG(&call->state, 2, 0) == 0;
        KfReleaseSpinLock(&wkKusbLock, old);
        if (abandoned) {
            if (WK_CMPXCHG(&wkKusbLateLogged, 1, 0) == 0)
                DbgPrint("WKW120: KMDF USB default pipe request timed out; abandoned\n");
            return STATUS_IO_TIMEOUT;
        }
    }
    status = irp->IoStatus.Status;
    IoFreeIrp(irp);
    /* Keep a lower driver's timeout distinct from the ownership transfer. */
    return status == STATUS_IO_TIMEOUT ? STATUS_UNSUCCESSFUL : status;
}

/* The device's default pipe handle, from a device-descriptor request of
 * this image's own (the handle KMDF itself keeps as m_ControlPipe). */
static void wkKusbLearn(PDEVICE_OBJECT device)
{
    WK_KUSB_CALL *call;
    WK_KUSB_DESCRIPTOR *urb;
    NTSTATUS status;

    call = ExAllocatePoolWithTag(NonPagedPool, sizeof(*call), WK_KUSB_TAG);
    if (!call) return;
    (void)memset(call, 0, sizeof(*call));
    call->major = WK_KUSB_MJ_INTERNAL;
    urb = &call->u.d.urb;
    urb->Hdr.Length = (USHORT)sizeof(*urb);
    urb->Hdr.Function = WK_KUSB_GET_DESCRIPTOR;
    urb->TransferBufferLength = WK_KUSB_DEVICE_DESCRIPTOR_BYTES;
    urb->TransferBuffer = call->u.d.buffer;
    urb->DescriptorType = WK_KUSB_DEVICE_DESCRIPTOR;
    status = wkKusbSend(device, call, 0, urb, NULL, (PVOID)(ULONG_PTR)WK_KUSB_SUBMIT_URB);
    if (status == STATUS_IO_TIMEOUT) return;
    if (NT_SUCCESS(status))
        wkKusbStore(device, urb->Reserved ? urb->Reserved : WK_KUSB_NONE);
    ExFreePool(call);
}

/* KMDF asks at PASSIVE_LEVEL before its first control transfer. If the
 * interface is answered, learn the handle for later transfers at any IRQL. */
static void wkKusbPrefetch(PDEVICE_OBJECT device, ULONG_PTR sizeAndVersion)
{
    WK_KUSB_CALL *call;
    USHORT size = (USHORT)(sizeAndVersion & 0xffff);
    NTSTATUS status;

    if (size < offsetof(WK_KUSB_BUSIF, Rest) || size > sizeof(WK_KUSB_BUSIF)) return;
    /* A reused address must be probed afresh even after a no-handle reply. */
    wkKusbForget(device);
    call = ExAllocatePoolWithTag(NonPagedPool, sizeof(*call), WK_KUSB_TAG);
    if (!call) return;
    (void)memset(call, 0, sizeof(*call));
    call->major = WK_KUSB_MJ_PNP;
    call->u.busif.Size = size;
    call->u.busif.Version = (USHORT)((sizeAndVersion >> 16) & 0xffff);
    status = wkKusbSend(device, call, WK_KUSB_MN_QUERY_INTERFACE,
                        (PVOID)&wkKusbUsbdi, (PVOID)sizeAndVersion, &call->u.busif);
    if (status == STATUS_IO_TIMEOUT) return;
    if (NT_SUCCESS(status) && call->u.busif.InterfaceDereference)
        call->u.busif.InterfaceDereference(call->u.busif.Context);
    ExFreePool(call);
    if (NT_SUCCESS(status)) wkKusbLearn(device);
}

static void wkKusbFill(PDEVICE_OBJECT device, WK_KUSB_CONTROL *urb)
{
    PVOID pipe;
    if (!urb || urb->Hdr.Function != WK_KUSB_CONTROL_TRANSFER ||
        !(urb->TransferFlags & WK_KUSB_DEFAULT_PIPE) || urb->PipeHandle) return;
    pipe = wkKusbFind(device);
    if (pipe == WK_KUSB_NONE) return;
    if (!pipe) {
        if (WK_CMPXCHG(&wkKusbMissLogged, 1, 0) == 0)
            DbgPrint("WKW120: KMDF USB default pipe not known; control transfer passed unchanged\n");
        return;
    }
    urb->PipeHandle = pipe;
    urb->TransferFlags &= ~WK_KUSB_DEFAULT_PIPE;
}

/* wdf01000.sys's IofCallDriver on the 98 family. */
static NTSTATUS FASTCALL wkKmdfCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    if (next->MajorFunction == WK_KUSB_MJ_INTERNAL &&
        (ULONG)(ULONG_PTR)next->Parameters.Others.Argument3 == WK_KUSB_SUBMIT_URB) {
        wkKusbFill(device, (WK_KUSB_CONTROL *)next->Parameters.Others.Argument1);
    } else if (next->MajorFunction == WK_KUSB_MJ_PNP) {
        if (next->MinorFunction == WK_KUSB_MN_REMOVE) {
            wkKusbForget(device);
        } else if (next->MinorFunction == WK_KUSB_MN_QUERY_INTERFACE &&
                   KeGetCurrentIrql() == PASSIVE_LEVEL &&
                   wkKusbGuidIs((const GUID *)next->Parameters.Others.Argument1, &wkKusbUsbdi)) {
            wkKusbPrefetch(device, (ULONG_PTR)next->Parameters.Others.Argument2);
        }
    }
    return IofCallDriver(device, irp);
}
