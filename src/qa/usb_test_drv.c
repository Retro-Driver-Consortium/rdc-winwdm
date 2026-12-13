/* WKUSBT.SYS - a WDM USB function driver for the driver host's WINUSB bridge test (second
 * stage). Built as an ordinary WDM driver for QEMU's usb-bulkperf device (46F4:00B5: bulk
 * source 0x81, bulk sink 0x02, interrupt counter 0x83, vendor request C0 01 = the device's
 * byte and transfer counters). At IRP_MN_START_DEVICE it runs, through its lower device
 * (the host's USB physical device object) and IOCTL_INTERNAL_USB_SUBMIT_URB:
 *   GET_DESCRIPTOR device / configuration, SELECT_CONFIGURATION (USBD.SYS's
 *   USBD_CreateConfigurationRequestEx), the vendor counters, a bulk OUT of 4096 bytes,
 *   a bulk IN of 4096 bytes (buffer pointer) and one through an MDL, an interrupt IN,
 *   four bulk INs in flight at once, the counters again (they must show the bytes moved),
 *   GET_STATUS, IoCancelIrp on a 64 KB bulk IN (QEMU's model answers it at once, so it
 *   mostly completes before the cancel: the check is that it completes), RESET_PIPE.
 * On QEMU's usb-audio (46F4:0002, a USB Audio 1.0 speaker: interface 1 alternate 1 has the
 * isochronous OUT endpoint 0x01, 192 bytes a millisecond = 48 kHz 16-bit stereo) it selects
 * the configuration and the streaming alternate setting and plays two seconds of a 1 kHz tone
 * as isochronous URBs of 16 packets, four in flight (the host checks the tone in QEMU's WAV).
 * The results are text that IOCTL 0x222000 on \\.\WKUSBT returns (HOSTCTL usbtest). */
#include <ntddk.h>
#include "../kernel/wkcc.h"
/* The 2000 DDK's pool tagging taken off (wkddk.h): ExAllocatePool imported, as by the GCC image. */
#include "../kernel/wkddk.h"
#ifdef _MSC_VER
/* The Windows 2000 DDK has no usb.h; usbdi.h holds what it declares. */
#include <usbdi.h>
#else
#include <usb.h>
#endif
#ifdef WK_HC_FILTER
/* The Windows 2000 DDK declares this one routine as an export. */
#define USBD_RegisterHcFilter WkUnusedRegisterHcFilter
#endif
#include <usbdlib.h>
#ifdef WK_HC_FILTER
#undef USBD_RegisterHcFilter
#endif
#include <usbioctl.h>
#include <stdarg.h>

int __cdecl _vsnprintf(char *buffer, size_t count, const char *format, va_list args);

#ifdef WK_HC_FILTER
#define HC_LOG_MAX 64
#define USB_TEST_NAME L"\\Device\\WkHcf"
#define USB_TEST_LINK L"\\DosDevices\\WKHCF"
typedef enum { HcPass, HcModify, HcFail, HcHold } HC_MODE;
#else
#define USB_TEST_NAME L"\\Device\\WkUsbT"
#define USB_TEST_LINK L"\\DosDevices\\WKUSBT"
#endif

typedef struct {
    PDEVICE_OBJECT Lower, Pdo;
    char Log[4096];
    ULONG Used, Failures;
    BOOLEAN Done;
    USBD_PIPE_HANDLE BulkIn, BulkOut;
#ifdef WK_HC_FILTER
    PDEVICE_OBJECT Filter, HcLower;
    PFILE_OBJECT HcFile;
    HC_MODE Mode;
    PURB Active;
    PIRP Held;
    WORK_QUEUE_ITEM HoldWork;
    KEVENT HoldDone;
    ULONG SentCount, SeenCount, Bottom;
    USHORT Sent[HC_LOG_MAX], Seen[HC_LOG_MAX];
    BOOLEAN Overflow;
#else
    USBD_PIPE_HANDLE IntIn;
#endif
} EXT;

static void say(EXT *x, const char *format, ...)
{
    va_list a;
    int n;
#ifdef WK_HC_FILTER
    ULONG start = x->Used;
#endif
    va_start(a, format);
    n = _vsnprintf(x->Log + x->Used, sizeof(x->Log) - 1 - x->Used, format, a);
    va_end(a);
    if (n > 0 && x->Used + n < sizeof(x->Log) - 1) x->Used += n;
    x->Log[x->Used] = 0;
#ifdef WK_HC_FILTER
    if (x->Used != start) DbgPrint("WKHCF: %s", x->Log + start);
#endif
}

static void check(EXT *x, const char *what, int ok)
{
    say(x, "%-52s %s\r\n", what, ok ? "PASS" : "FAIL");
    if (!ok) x->Failures++;
}

/* one URB to the lower device, waited for */
static NTSTATUS submit(EXT *x, PURB urb)
{
    KEVENT done;
    IO_STATUS_BLOCK iosb;
    PIRP irp;
    NTSTATUS status;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, x->Lower, NULL, 0, NULL, 0, TRUE, &done, &iosb);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    IoGetNextIrpStackLocation(irp)->Parameters.Others.Argument1 = urb;
#ifdef WK_HC_FILTER
    if (x->HcLower) {
        if (x->SentCount < HC_LOG_MAX) x->Sent[x->SentCount++] = urb->UrbHeader.Function;
        else x->Overflow = TRUE;
        x->Active = urb;
    }
#endif
    status = IoCallDriver(x->Lower, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = iosb.Status;
    }
#ifdef WK_HC_FILTER
    x->Active = NULL;
#endif
    return status;
}

static NTSTATUS bulk(EXT *x, USBD_PIPE_HANDLE pipe, PVOID buffer, PMDL mdl, ULONG length, BOOLEAN in, PULONG actual)
{
    struct _URB_BULK_OR_INTERRUPT_TRANSFER u;
    NTSTATUS status;
    RtlZeroMemory(&u, sizeof(u));
    u.Hdr.Length = sizeof(u);
    u.Hdr.Function = URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER;
    u.PipeHandle = pipe;
    u.TransferFlags = (in ? USBD_TRANSFER_DIRECTION_IN : 0) | USBD_SHORT_TRANSFER_OK;
    u.TransferBuffer = mdl ? NULL : buffer;
    u.TransferBufferMDL = mdl;
    u.TransferBufferLength = length;
    status = submit(x, (PURB)&u);
    *actual = u.TransferBufferLength;
    return status;
}

#ifdef WK_HC_FILTER
/* Design 0073, HC filter chain. The Windows 2000 DDK supplies the IRP,
 * work-item and USB layouts. WDK 7.1 usbdlib.h supplies the stdcall ABI. */
DECLSPEC_IMPORT VOID NTAPI USBD_RegisterHcFilter(PDEVICE_OBJECT controller, PDEVICE_OBJECT filter);

static NTSTATUS hcComplete(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI hcBottomDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    EXT *x = context;
    (void)device;
    ++x->Bottom;
    if (irp->PendingReturned) IoMarkIrpPending(irp);
    return STATUS_SUCCESS;
}

static NTSTATUS hcForward(EXT *x, PIRP irp)
{
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, hcBottomDone, x, TRUE, TRUE, TRUE);
    return IoCallDriver(x->HcLower, irp);
}

static VOID NTAPI hcReleaseHeld(PVOID context)
{
    EXT *x = context;
    LARGE_INTEGER delay;
    PIRP irp = x->Held;
    delay.QuadPart = -WK_S64C(2000000);
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
    hcForward(x, irp);
    KeSetEvent(&x->HoldDone, IO_NO_INCREMENT, FALSE);
}

static NTSTATUS NTAPI hcDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    EXT *x;
    PURB u;

    if (device->DeviceType != FILE_DEVICE_CONTROLLER)
        return hcComplete(irp, STATUS_INVALID_DEVICE_REQUEST);
    x = *(EXT **)device->DeviceExtension;
    u = s->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB ?
        s->Parameters.Others.Argument1 : NULL;
    if (!u || u->UrbHeader.Length < sizeof(u->UrbHeader) ||
        u->UrbHeader.UsbdDeviceHandle != x->Pdo) {
        IoSkipCurrentIrpStackLocation(irp);
        return IoCallDriver(x->HcLower, irp);
    }

    if (x->SeenCount < HC_LOG_MAX) x->Seen[x->SeenCount++] = u->UrbHeader.Function;
    else x->Overflow = TRUE;
    if (u == x->Active && u->UrbHeader.Function == URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE) {
        switch (x->Mode) {
        case HcModify:
            u->UrbControlDescriptorRequest.TransferBufferLength = 8;
            break;
        case HcFail:
            return hcComplete(irp, STATUS_UNSUCCESSFUL);
        case HcHold:
            x->Held = irp;
            IoMarkIrpPending(irp);
            /* The bridge starts USB drivers on its delayed queue. Forward
             * at PASSIVE_LEVEL on the critical queue so it can finish. */
            ExQueueWorkItem(&x->HoldWork, CriticalWorkQueue);
            return STATUS_PENDING;
        default:
            break;
        }
    }
    return hcForward(x, irp);
}

static NTSTATUS hcLink(EXT *x, PDEVICE_OBJECT controller)
{
    x->HcLower = IoAttachDeviceToDeviceStack(x->Filter, controller);
    if (!x->HcLower) return STATUS_NO_SUCH_DEVICE;
    x->Filter->Flags &= ~DO_DEVICE_INITIALIZING;
    USBD_RegisterHcFilter(controller, x->Filter);
    return STATUS_SUCCESS;
}

static NTSTATUS hcAttach(PDEVICE_OBJECT device, EXT *x, PDEVICE_OBJECT *controller)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT filter;
    PFILE_OBJECT file;
    NTSTATUS status;

    RtlInitUnicodeString(&name, L"\\Device\\WdmUsbHcd0");
    status = IoGetDeviceObjectPointer(&name, FILE_READ_ATTRIBUTES, &file, controller);
    if (!NT_SUCCESS(status)) return status;
    x->HcFile = file;
    status = IoCreateDevice(device->DriverObject, sizeof(EXT *), NULL, FILE_DEVICE_CONTROLLER,
                            0, FALSE, &filter);
    if (!NT_SUCCESS(status)) return status;
    x->Filter = filter;
    *(EXT **)filter->DeviceExtension = x;
    return hcLink(x, *controller);
}

static void hcUnlink(EXT *x)
{
    if (x->HcLower) {
        IoDetachDevice(x->HcLower);
        x->HcLower = NULL;
        DbgPrint("WKHCF: detached HC filter\r\n");
    }
}

static void hcDetach(EXT *x)
{
    hcUnlink(x);
    if (x->Filter) {
        IoDeleteDevice(x->Filter);
        x->Filter = NULL;
    }
    if (x->HcFile) {
        ObDereferenceObject(x->HcFile);
        x->HcFile = NULL;
    }
}

static BOOLEAN hcDescriptor(EXT *x, UCHAR type, PVOID data, ULONG size, ULONG expected)
{
    URB u;
    NTSTATUS status;
    RtlZeroMemory(&u, sizeof(u));
    RtlZeroMemory(data, size);
    UsbBuildGetDescriptorRequest(&u, sizeof(u), type, 0, 0, data, NULL, size, NULL);
    status = submit(x, &u);
    return NT_SUCCESS(status) && u.UrbHeader.Status == USBD_STATUS_SUCCESS &&
           u.UrbControlDescriptorRequest.TransferBufferLength == expected;
}

static BOOLEAN hcDeviceDescriptor(EXT *x)
{
    USB_DEVICE_DESCRIPTOR dd;
    return hcDescriptor(x, USB_DEVICE_DESCRIPTOR_TYPE, &dd, sizeof(dd), 18) &&
           dd.bLength == 18 && dd.bDescriptorType == USB_DEVICE_DESCRIPTOR_TYPE &&
           dd.idVendor == 0x46F4 && dd.idProduct == 0x0001;
}

static void hcDescriptorTests(EXT *x)
{
    USB_DEVICE_DESCRIPTOR dd;
    URB u;
    NTSTATUS status;
    ULONG seen, bottom;
    LARGE_INTEGER start, finish;
    BOOLEAN ok;

    ok = hcDeviceDescriptor(x);
    check(x, "PASS device descriptor", ok && x->SeenCount == 1 &&
          x->Seen[0] == URB_FUNCTION_GET_DESCRIPTOR_FROM_DEVICE && x->Bottom == 1);

    x->Mode = HcModify;
    seen = x->SeenCount;
    bottom = x->Bottom;
    ok = hcDescriptor(x, USB_DEVICE_DESCRIPTOR_TYPE, &dd, sizeof(dd), 8);
    check(x, "MODIFY device descriptor to 8 bytes", ok && dd.bLength == 18 &&
          dd.bDescriptorType == USB_DEVICE_DESCRIPTOR_TYPE && x->SeenCount == seen + 1 &&
          x->Bottom == bottom + 1);

    x->Mode = HcFail;
    seen = x->SeenCount;
    bottom = x->Bottom;
    RtlZeroMemory(&u, sizeof(u));
    UsbBuildGetDescriptorRequest(&u, sizeof(u), USB_DEVICE_DESCRIPTOR_TYPE, 0, 0,
                                 &dd, NULL, sizeof(dd), NULL);
    status = submit(x, &u);
    check(x, "FAIL without bottom completion", status == STATUS_UNSUCCESSFUL &&
          x->SeenCount == seen + 1 && x->Bottom == bottom);

    x->Mode = HcHold;
    seen = x->SeenCount;
    bottom = x->Bottom;
    KeQuerySystemTime(&start);
    ok = hcDeviceDescriptor(x);
    KeQuerySystemTime(&finish);
    if (x->Held) {
        KeWaitForSingleObject(&x->HoldDone, Executive, KernelMode, FALSE, NULL);
        x->Held = NULL;
    } else ok = FALSE;
    check(x, "HOLD device descriptor at least 150 ms", ok && x->SeenCount == seen + 1 &&
          x->Bottom == bottom + 1 && finish.QuadPart - start.QuadPart >= WK_S64C(1500000));
    x->Mode = HcPass;
}

static BOOLEAN hcSelect(EXT *x, PUSB_CONFIGURATION_DESCRIPTOR cd, PUCHAR number)
{
    USBD_INTERFACE_LIST_ENTRY list[2];
    PURB u;
    NTSTATUS status;
    ULONG i;

    RtlZeroMemory(list, sizeof(list));
    list[0].InterfaceDescriptor = USBD_ParseConfigurationDescriptorEx(cd, cd, -1, 0, 8, 6, 0x50);
    if (!list[0].InterfaceDescriptor) return FALSE;
    *number = list[0].InterfaceDescriptor->bInterfaceNumber;
    u = USBD_CreateConfigurationRequestEx(cd, list);
    if (!u) return FALSE;
    status = submit(x, u);
    if (NT_SUCCESS(status) && u->UrbHeader.Status == USBD_STATUS_SUCCESS && list[0].Interface) {
        for (i = 0; i < list[0].Interface->NumberOfPipes; ++i) {
            PUSBD_PIPE_INFORMATION pipe = &list[0].Interface->Pipes[i];
            if (pipe->PipeType != UsbdPipeTypeBulk) continue;
            if (pipe->EndpointAddress & 0x80) x->BulkIn = pipe->PipeHandle;
            else x->BulkOut = pipe->PipeHandle;
        }
    }
    ExFreePool(u);
    return x->BulkIn && x->BulkOut;
}

static void hcMassStorageTests(EXT *x)
{
    USB_CONFIGURATION_DESCRIPTOR header;
    PUSB_CONFIGURATION_DESCRIPTOR cd = NULL;
    struct _URB_CONTROL_VENDOR_OR_CLASS_REQUEST lun;
    UCHAR number, maxLun = 0xff;
    /* USB Mass Storage Bulk-Only Transport 1.0 sections 5.1-5.2.
     * Zero data length, LUN 0, and a six-byte TEST UNIT READY CDB. */
    UCHAR cbw[31] = {'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6};
    UCHAR csw[13] = {0};
    ULONG got;
    NTSTATUS status;
    BOOLEAN ok;

    ok = hcDescriptor(x, USB_CONFIGURATION_DESCRIPTOR_TYPE, &header, 9, 9) &&
         header.bLength == 9 && header.bDescriptorType == USB_CONFIGURATION_DESCRIPTOR_TYPE &&
         header.wTotalLength >= 9;
    if (ok) cd = ExAllocatePool(NonPagedPool, header.wTotalLength);
    ok = cd && hcDescriptor(x, USB_CONFIGURATION_DESCRIPTOR_TYPE, cd,
                           header.wTotalLength, header.wTotalLength) &&
         cd->wTotalLength == header.wTotalLength;
    check(x, "PASS configuration descriptor (9, then total)", ok);
    if (ok) ok = hcSelect(x, cd, &number);
    if (cd) ExFreePool(cd);
    check(x, "PASS SELECT_CONFIGURATION with bulk pipes", ok);
    if (!ok) return;

    RtlZeroMemory(&lun, sizeof(lun));
    lun.Hdr.Length = sizeof(lun);
    lun.Hdr.Function = URB_FUNCTION_CLASS_INTERFACE;
    lun.TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    lun.TransferBuffer = &maxLun;
    lun.TransferBufferLength = 1;
    lun.Request = 0xfe;
    lun.Index = number;
    status = submit(x, (PURB)&lun);
    check(x, "PASS GET_MAX_LUN", NT_SUCCESS(status) && lun.Hdr.Status == USBD_STATUS_SUCCESS &&
          lun.TransferBufferLength == 1 && maxLun == 0);

    status = bulk(x, x->BulkOut, cbw, NULL, sizeof(cbw), FALSE, &got);
    ok = NT_SUCCESS(status) && got == sizeof(cbw);
    check(x, "PASS bulk OUT TEST UNIT READY CBW", ok);
    if (!ok) return;
    status = bulk(x, x->BulkIn, csw, NULL, sizeof(csw), TRUE, &got);
    check(x, "PASS bulk IN CSW signature and tag", NT_SUCCESS(status) && got == sizeof(csw) &&
          csw[0] == 'U' && csw[1] == 'S' && csw[2] == 'B' && csw[3] == 'S' &&
          csw[4] == cbw[4] && !csw[5] && !csw[6] && !csw[7]);
}

static void hcOrder(EXT *x)
{
    ULONG i;
    BOOLEAN ok = !x->Overflow && x->SentCount == x->SeenCount;
    for (i = 0; ok && i < x->SentCount; ++i) ok = x->Sent[i] == x->Seen[i];
    check(x, "ORDER each submitted URB seen once in order", ok);
}

static void runTests(PDEVICE_OBJECT device, EXT *x)
{
    PDEVICE_OBJECT controller;
    ULONG seen;
    NTSTATUS status;
    BOOLEAN ok;

    ok = hcDeviceDescriptor(x);
    check(x, "BASELINE device descriptor, zero URBs seen", ok && !x->SeenCount);
    if (ok) {
        KeInitializeEvent(&x->HoldDone, NotificationEvent, FALSE);
        ExInitializeWorkItem(&x->HoldWork, hcReleaseHeld, x);
        status = hcAttach(device, x, &controller);
        check(x, "ATTACH controller and call registration", NT_SUCCESS(status));
        if (NT_SUCCESS(status)) {
            hcDescriptorTests(x);
            hcMassStorageTests(x);
            hcOrder(x);
            seen = x->SeenCount;
            /* Finish the detach reading while the USB PDO and result
             * device are both still available to HOSTCTL usbtest. */
            hcUnlink(x);
            ok = hcDeviceDescriptor(x);
            check(x, "DETACH descriptor succeeds, filter count intact", ok && x->SeenCount == seen);
            /* Leave the filter on the stack for the stop/remove reading. */
            status = hcLink(x, controller);
            check(x, "REATTACH filter for stop/remove", NT_SUCCESS(status));
        }
        if (!NT_SUCCESS(status)) hcDetach(x);
    }
    say(x, "RESULT %s (%lu failure(s))\r\n", x->Failures ? "FAIL" : "PASS", x->Failures);
    x->Done = TRUE;
}
#endif

#ifndef WK_HC_FILTER
static NTSTATUS counters(EXT *x, ULONG c[4])
{
    struct _URB_CONTROL_VENDOR_OR_CLASS_REQUEST u;
    RtlZeroMemory(&u, sizeof(u));
    RtlZeroMemory(c, 16);
    u.Hdr.Length = sizeof(u);
    u.Hdr.Function = URB_FUNCTION_VENDOR_DEVICE;
    u.TransferFlags = USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK;
    u.TransferBuffer = c;
    u.TransferBufferLength = 16;
    u.Request = 1;
    return submit(x, (PURB)&u);
}

/* four bulk INs submitted before any is waited for */
typedef struct { KEVENT Done; struct _URB_BULK_OR_INTERRUPT_TRANSFER Urb; IO_STATUS_BLOCK Iosb; UCHAR Data[512]; } PARALLEL;

static ULONG parallelIn(EXT *x)
{
    PARALLEL *p = ExAllocatePool(NonPagedPool, 4 * sizeof(PARALLEL));
    ULONG i, ok = 0;
    if (!p) return 0;
    for (i = 0; i < 4; ++i) {
        PIRP irp;
        RtlZeroMemory(&p[i], sizeof(p[i]));
        KeInitializeEvent(&p[i].Done, NotificationEvent, FALSE);
        p[i].Urb.Hdr.Length = sizeof(p[i].Urb);
        p[i].Urb.Hdr.Function = URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER;
        p[i].Urb.PipeHandle = x->BulkIn;
        p[i].Urb.TransferFlags = USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK;
        p[i].Urb.TransferBuffer = p[i].Data;
        p[i].Urb.TransferBufferLength = sizeof(p[i].Data);
        irp = IoBuildDeviceIoControlRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, x->Lower, NULL, 0, NULL, 0, TRUE,
                                            &p[i].Done, &p[i].Iosb);
        if (!irp) { KeSetEvent(&p[i].Done, 0, FALSE); continue; }
        IoGetNextIrpStackLocation(irp)->Parameters.Others.Argument1 = &p[i].Urb;
        if (IoCallDriver(x->Lower, irp) != STATUS_PENDING) p[i].Iosb.Status = irp->IoStatus.Status;
    }
    for (i = 0; i < 4; ++i) {
        KeWaitForSingleObject(&p[i].Done, Executive, KernelMode, FALSE, NULL);
        if (NT_SUCCESS(p[i].Iosb.Status) && p[i].Urb.TransferBufferLength == sizeof(p[i].Data)) ++ok;
    }
    ExFreePool(p);
    return ok;
}

/* a 64 KB bulk IN with IoCancelIrp right after it was sent: it must complete (cancelled, or
   with its data when the device was faster) */
static BOOLEAN cancelTest(EXT *x)
{
    KEVENT done;
    IO_STATUS_BLOCK iosb;
    struct _URB_BULK_OR_INTERRUPT_TRANSFER u;
    PUCHAR data = ExAllocatePool(NonPagedPool, 65536);
    PIRP irp;
    LARGE_INTEGER wait;
    NTSTATUS status;
    if (!data) return FALSE;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    RtlZeroMemory(&u, sizeof(u));
    u.Hdr.Length = sizeof(u);
    u.Hdr.Function = URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER;
    u.PipeHandle = x->BulkIn;
    u.TransferFlags = USBD_TRANSFER_DIRECTION_IN;
    u.TransferBuffer = data;
    u.TransferBufferLength = 65536;
    irp = IoBuildDeviceIoControlRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, x->Lower, NULL, 0, NULL, 0, TRUE, &done, &iosb);
    if (!irp) { ExFreePool(data); return FALSE; }
    IoGetNextIrpStackLocation(irp)->Parameters.Others.Argument1 = &u;
    status = IoCallDriver(x->Lower, irp);
    if (status == STATUS_PENDING) {
        IoCancelIrp(irp);                              /* ends early or with its data */
        wait.QuadPart = -WK_S64C(50000000);
        status = KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS ? iosb.Status : STATUS_TIMEOUT;
    }
    say(x, "  cancelled 64 KB bulk IN: status %08lx, %lu bytes\r\n", status, u.TransferBufferLength);
    ExFreePool(data);
    return status != STATUS_TIMEOUT;
}

/* ---------------------------------------------------- isochronous (usb-audio) */
#define ISO_PKTS 16
#define ISO_PKT  192
#define ISO_URBS 4
#define ISO_TOTAL 125                                  /* x 16 ms = 2 s */
typedef struct {
    KEVENT Done;
    IO_STATUS_BLOCK Iosb;
    PURB Urb;
    PUCHAR Data;
    BOOLEAN Busy;
} ISO_SLOT;

static NTSTATUS isoSend(EXT *x, ISO_SLOT *t, USBD_PIPE_HANDLE pipe)
{
    struct _URB_ISOCH_TRANSFER *u = &t->Urb->UrbIsochronousTransfer;
    PIRP irp;
    ULONG i;
    RtlZeroMemory(t->Urb, GET_ISO_URB_SIZE(ISO_PKTS));
    u->Hdr.Length = (USHORT)GET_ISO_URB_SIZE(ISO_PKTS);
    u->Hdr.Function = URB_FUNCTION_ISOCH_TRANSFER;
    u->PipeHandle = pipe;
    u->TransferFlags = USBD_START_ISO_TRANSFER_ASAP;
    u->TransferBuffer = t->Data;
    u->TransferBufferLength = ISO_PKTS * ISO_PKT;
    u->NumberOfPackets = ISO_PKTS;
    for (i = 0; i < ISO_PKTS; ++i) u->IsoPacket[i].Offset = i * ISO_PKT;
    KeInitializeEvent(&t->Done, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(IOCTL_INTERNAL_USB_SUBMIT_URB, x->Lower, NULL, 0, NULL, 0, TRUE, &t->Done, &t->Iosb);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    IoGetNextIrpStackLocation(irp)->Parameters.Others.Argument1 = t->Urb;
    t->Busy = TRUE;
    if (IoCallDriver(x->Lower, irp) != STATUS_PENDING) t->Iosb.Status = irp->IoStatus.Status;
    return STATUS_SUCCESS;
}

static void audioTests(EXT *x, PUSB_CONFIGURATION_DESCRIPTOR cd)
{
    USBD_INTERFACE_LIST_ENTRY list[3];
    PURB sel, si = NULL;
    ISO_SLOT slot[ISO_URBS];
    USBD_PIPE_HANDLE pipe = NULL;
    ULONG i, k, sent = 0, done = 0, okUrbs = 0, badPkts = 0;
    NTSTATUS status;
    static const SHORT sine[48] = {         /* 1 kHz at 48 kHz, one period */
        0, 1044, 2071, 3061, 4000, 4870, 5657, 6347, 6928, 7391, 7727, 7932, 8000, 7932, 7727, 7391,
        6928, 6347, 5657, 4870, 4000, 3061, 2071, 1044, 0, -1044, -2071, -3061, -4000, -4870, -5657, -6347,
        -6928, -7391, -7727, -7932, -8000, -7932, -7727, -7391, -6928, -6347, -5657, -4870, -4000, -3061, -2071, -1044 };
    list[0].InterfaceDescriptor = USBD_ParseConfigurationDescriptorEx(cd, cd, 0, 0, -1, -1, -1);
    list[1].InterfaceDescriptor = USBD_ParseConfigurationDescriptorEx(cd, cd, 1, 0, -1, -1, -1);
    list[0].Interface = list[1].Interface = NULL;
    list[2].InterfaceDescriptor = NULL;
    sel = list[0].InterfaceDescriptor && list[1].InterfaceDescriptor ? USBD_CreateConfigurationRequestEx(cd, list) : NULL;
    status = sel ? submit(x, sel) : STATUS_UNSUCCESSFUL;
    check(x, "SELECT_CONFIGURATION (control and streaming interfaces)", NT_SUCCESS(status));
    if (!NT_SUCCESS(status)) goto out;
    si = ExAllocatePool(NonPagedPool, GET_SELECT_INTERFACE_REQUEST_SIZE(1));
    if (!si) goto out;
    RtlZeroMemory(si, GET_SELECT_INTERFACE_REQUEST_SIZE(1));
    UsbBuildSelectInterfaceRequest(si, (USHORT)GET_SELECT_INTERFACE_REQUEST_SIZE(1),
                                   sel->UrbSelectConfiguration.ConfigurationHandle, 1, 1);
    si->UrbSelectInterface.Interface.Length = (USHORT)(sizeof(USBD_INTERFACE_INFORMATION));
    status = submit(x, si);
    if (NT_SUCCESS(status) && si->UrbSelectInterface.Interface.NumberOfPipes == 1 &&
        si->UrbSelectInterface.Interface.Pipes[0].PipeType == UsbdPipeTypeIsochronous)
        pipe = si->UrbSelectInterface.Interface.Pipes[0].PipeHandle;
    say(x, "  streaming interface 1 alternate 1: %08lx, %lu pipe(s), endpoint %02X, max packet %u\r\n", status,
        si->UrbSelectInterface.Interface.NumberOfPipes, si->UrbSelectInterface.Interface.Pipes[0].EndpointAddress,
        si->UrbSelectInterface.Interface.Pipes[0].MaximumPacketSize);
    check(x, "SELECT_INTERFACE 1/1: an isochronous OUT pipe", pipe != NULL);
    if (!pipe) goto out;
    RtlZeroMemory(slot, sizeof(slot));
    for (k = 0; k < ISO_URBS; ++k) {
        slot[k].Urb = ExAllocatePool(NonPagedPool, GET_ISO_URB_SIZE(ISO_PKTS));
        slot[k].Data = ExAllocatePool(NonPagedPool, ISO_PKTS * ISO_PKT);
        if (!slot[k].Urb || !slot[k].Data) goto free;
        for (i = 0; i < ISO_PKTS * 48; ++i) {
            ((SHORT *)slot[k].Data)[2 * i] = sine[i % 48];
            ((SHORT *)slot[k].Data)[2 * i + 1] = sine[i % 48];
        }
    }
    /* four URBs in flight; each one goes out again when it came back */
    for (k = 0; k < ISO_URBS && sent < ISO_TOTAL; ++k, ++sent) isoSend(x, &slot[k], pipe);
    while (done < sent) {
        ISO_SLOT *t = &slot[done % ISO_URBS];
        struct _URB_ISOCH_TRANSFER *u = &t->Urb->UrbIsochronousTransfer;
        LARGE_INTEGER wait;
        wait.QuadPart = -WK_S64C(20000000);
        if (KeWaitForSingleObject(&t->Done, Executive, KernelMode, FALSE, &wait) != STATUS_SUCCESS) {
            say(x, "  isochronous URB %lu did not complete\r\n", done);
            break;
        }
        t->Busy = FALSE;
        if (NT_SUCCESS(t->Iosb.Status) && u->Hdr.Status == USBD_STATUS_SUCCESS) ++okUrbs;
        badPkts += u->ErrorCount;
        if (done < 2 || !NT_SUCCESS(t->Iosb.Status))
            say(x, "  URB %lu: status %08lx / %08lx, %lu packet error(s)\r\n", done, t->Iosb.Status, u->Hdr.Status, u->ErrorCount);
        ++done;
        if (sent < ISO_TOTAL) { isoSend(x, t, pipe); ++sent; }
    }
    say(x, "  isochronous: %lu URBs (%lu ms of 1 kHz), %lu completed with success, %lu packet error(s)\r\n",
        sent, sent * ISO_PKTS, okUrbs, badPkts);
    check(x, "125 isochronous OUT URBs of 16 packets, no error", okUrbs == ISO_TOTAL && badPkts == 0);
free:
    for (k = 0; k < ISO_URBS; ++k) {
        if (slot[k].Busy) KeWaitForSingleObject(&slot[k].Done, Executive, KernelMode, FALSE, NULL);
        if (slot[k].Urb) ExFreePool(slot[k].Urb);
        if (slot[k].Data) ExFreePool(slot[k].Data);
    }
out:
    if (si) ExFreePool(si);
    if (sel) ExFreePool(sel);
}

static void runTests(EXT *x)
{
    USB_DEVICE_DESCRIPTOR dd;
    PUSB_CONFIGURATION_DESCRIPTOR cd = NULL;
    URB dr;
    PURB sel = NULL;
    USBD_INTERFACE_LIST_ENTRY list[2];
    PUSB_INTERFACE_DESCRIPTOR id;
    PUCHAR out = NULL, in = NULL;
    PMDL mdl = NULL;
    ULONG c0[4], c1[4], got, i, pattern = 0;
    NTSTATUS status;
    UCHAR head[9];

    RtlZeroMemory(&dr, sizeof(dr));
    UsbBuildGetDescriptorRequest(&dr, sizeof(dr), USB_DEVICE_DESCRIPTOR_TYPE, 0, 0, &dd, NULL, sizeof(dd), NULL);
    status = submit(x, &dr);
    say(x, "device descriptor: %08lx, %lu bytes, %04X:%04X\r\n", status, dr.UrbControlDescriptorRequest.TransferBufferLength, dd.idVendor, dd.idProduct);
    check(x, "GET_DESCRIPTOR device (46F4:00B5 / 0002)", NT_SUCCESS(status) && dd.idVendor == 0x46F4 &&
          (dd.idProduct == 0x00B5 || dd.idProduct == 0x0002));

    RtlZeroMemory(&dr, sizeof(dr));
    UsbBuildGetDescriptorRequest(&dr, sizeof(dr), USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0, head, NULL, 9, NULL);
    status = submit(x, &dr);
    if (NT_SUCCESS(status) && (cd = ExAllocatePool(NonPagedPool, ((PUSB_CONFIGURATION_DESCRIPTOR)head)->wTotalLength)) != NULL) {
        ULONG total = ((PUSB_CONFIGURATION_DESCRIPTOR)head)->wTotalLength;
        RtlZeroMemory(&dr, sizeof(dr));
        UsbBuildGetDescriptorRequest(&dr, sizeof(dr), USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0, cd, NULL, total, NULL);
        status = submit(x, &dr);
        check(x, "GET_DESCRIPTOR configuration (9, then wTotalLength)", NT_SUCCESS(status) && dr.UrbControlDescriptorRequest.TransferBufferLength == total);
    } else check(x, "GET_DESCRIPTOR configuration", FALSE);
    if (!cd) goto end;
    if (dd.idProduct == 0x0002) { audioTests(x, cd); goto end; }

    id = USBD_ParseConfigurationDescriptorEx(cd, cd, -1, -1, -1, -1, -1);
    list[0].InterfaceDescriptor = id;
    list[0].Interface = NULL;
    list[1].InterfaceDescriptor = NULL;
    sel = id ? USBD_CreateConfigurationRequestEx(cd, list) : NULL;
    status = sel ? submit(x, sel) : STATUS_UNSUCCESSFUL;
    if (NT_SUCCESS(status) && list[0].Interface) {
        PUSBD_INTERFACE_INFORMATION ii = list[0].Interface;
        for (i = 0; i < ii->NumberOfPipes; ++i) {
            PUSBD_PIPE_INFORMATION p = &ii->Pipes[i];
            say(x, "  pipe %lu: endpoint %02X type %u max packet %u handle %p\r\n", i, p->EndpointAddress, p->PipeType,
                p->MaximumPacketSize, p->PipeHandle);
            if (p->EndpointAddress == 0x81) x->BulkIn = p->PipeHandle;
            if (p->EndpointAddress == 0x02) x->BulkOut = p->PipeHandle;
            if (p->EndpointAddress == 0x83) x->IntIn = p->PipeHandle;
        }
    }
    check(x, "SELECT_CONFIGURATION, three pipes", NT_SUCCESS(status) && x->BulkIn && x->BulkOut && x->IntIn);
    if (!x->BulkIn || !x->BulkOut || !x->IntIn) goto end;

    check(x, "vendor request C0 01 (counters)", NT_SUCCESS(counters(x, c0)));
    out = ExAllocatePool(NonPagedPool, 4096);
    in = ExAllocatePool(NonPagedPool, 4096);
    if (!out || !in) goto end;
    for (i = 0; i < 4096; ++i) out[i] = (UCHAR)(i * 7 + 3);
    status = bulk(x, x->BulkOut, out, NULL, 4096, FALSE, &got);
    check(x, "bulk OUT 4096 bytes", NT_SUCCESS(status) && got == 4096);
    RtlZeroMemory(in, 4096);
    status = bulk(x, x->BulkIn, in, NULL, 4096, TRUE, &got);
    for (i = 0; i < 4096; ++i) pattern |= in[i];
    check(x, "bulk IN 4096 bytes (buffer)", NT_SUCCESS(status) && got == 4096 && pattern);
    mdl = IoAllocateMdl(in, 4096, FALSE, FALSE, NULL);
    if (mdl) {
        MmBuildMdlForNonPagedPool(mdl);
        status = bulk(x, x->BulkIn, NULL, mdl, 4096, TRUE, &got);
        check(x, "bulk IN 4096 bytes (MDL)", NT_SUCCESS(status) && got == 4096);
    }
    status = bulk(x, x->IntIn, in, NULL, 8, TRUE, &got);
    say(x, "  interrupt IN: %08lx, %lu bytes, counter %08lx\r\n", status, got, *(PULONG)in);
    check(x, "interrupt IN 8 bytes", NT_SUCCESS(status) && got == 8);
    check(x, "four bulk INs in flight at once", parallelIn(x) == 4);
    status = counters(x, c1);
    say(x, "  counters before: IN %lu OUT %lu bytes; after: IN %lu OUT %lu bytes\r\n", c0[0], c0[1], c1[0], c1[1]);
    check(x, "the device saw 4096 bytes OUT, 2 x 4096 + 4 x 512 IN",
          NT_SUCCESS(status) && c1[1] - c0[1] == 4096 && c1[0] - c0[0] >= 2 * 4096 + 4 * 512);
    {
        struct _URB_CONTROL_GET_STATUS_REQUEST g;
        USHORT st = 0xffff;
        RtlZeroMemory(&g, sizeof(g));
        g.Hdr.Length = sizeof(g);
        g.Hdr.Function = URB_FUNCTION_GET_STATUS_FROM_DEVICE;
        g.TransferBuffer = &st;
        g.TransferBufferLength = 2;
        status = submit(x, (PURB)&g);
        check(x, "GET_STATUS device", NT_SUCCESS(status) && g.TransferBufferLength == 2 && st != 0xffff);
    }
    check(x, "IoCancelIrp on a 64 KB bulk IN: it completes", cancelTest(x));
    {
        struct _URB_PIPE_REQUEST r;
        RtlZeroMemory(&r, sizeof(r));
        r.Hdr.Length = sizeof(r);
        r.Hdr.Function = URB_FUNCTION_RESET_PIPE;
        r.PipeHandle = x->BulkIn;
        status = submit(x, (PURB)&r);
        check(x, "RESET_PIPE bulk IN", NT_SUCCESS(status));
        status = bulk(x, x->BulkIn, in, NULL, 512, TRUE, &got);
        check(x, "bulk IN after the reset", NT_SUCCESS(status) && got == 512);
    }
end:
    say(x, "RESULT %s (%lu failure(s))\r\n", x->Failures ? "FAIL" : "PASS", x->Failures);
    if (mdl) IoFreeMdl(mdl);
    if (out) ExFreePool(out);
    if (in) ExFreePool(in);
    if (sel) ExFreePool(sel);
    if (cd) ExFreePool(cd);
    x->Done = TRUE;
}

#endif

static NTSTATUS NTAPI started(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent((PKEVENT)context, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *x = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
#ifdef WK_HC_FILTER
    if (device->DeviceType == FILE_DEVICE_CONTROLLER) {
        IoSkipCurrentIrpStackLocation(irp);
        return IoCallDriver((*(EXT **)x)->HcLower, irp);
    }
    if (s->MinorFunction == IRP_MN_STOP_DEVICE || s->MinorFunction == IRP_MN_REMOVE_DEVICE ||
        s->MinorFunction == IRP_MN_SURPRISE_REMOVAL) hcDetach(x);
#endif
    if (s->MinorFunction == IRP_MN_START_DEVICE) {
        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, started, &done, TRUE, TRUE, TRUE);
        if (IoCallDriver(x->Lower, irp) == STATUS_PENDING) KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
#ifdef WK_HC_FILTER
        if (NT_SUCCESS(status) && !x->Done) runTests(device, x);
#else
        if (NT_SUCCESS(status)) runTests(x);
#endif
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    }
    if (s->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        UNICODE_STRING link;
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(x->Lower, irp);
        RtlInitUnicodeString(&link, USB_TEST_LINK);
        IoDeleteSymbolicLink(&link);
        IoDetachDevice(x->Lower);
        IoDeleteDevice(device);
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *x = device->DeviceExtension;
#ifdef WK_HC_FILTER
    PDEVICE_OBJECT lower = device->DeviceType == FILE_DEVICE_CONTROLLER ? (*(EXT **)x)->HcLower : x->Lower;
#else
    PDEVICE_OBJECT lower = x->Lower;
#endif
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(lower, irp);
}

/* create / close / the result text (IOCTL 0x222000) */
static NTSTATUS NTAPI dispatchUser(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *x = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
#ifdef WK_HC_FILTER
    if (device->DeviceType == FILE_DEVICE_CONTROLLER) {
        IoSkipCurrentIrpStackLocation(irp);
        return IoCallDriver((*(EXT **)x)->HcLower, irp);
    }
#endif
    irp->IoStatus.Information = 0;
    if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        ULONG n = x->Used + 1;
        if (s->Parameters.DeviceIoControl.IoControlCode != 0x222000) status = STATUS_INVALID_DEVICE_REQUEST;
        else if (!x->Done) status = STATUS_DEVICE_NOT_READY;
        else {
            if (n > s->Parameters.DeviceIoControl.OutputBufferLength) n = s->Parameters.DeviceIoControl.OutputBufferLength;
            RtlCopyMemory(irp->AssociatedIrp.SystemBuffer, x->Log, n);
            irp->IoStatus.Information = n;
        }
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    UNICODE_STRING name, link;
    PDEVICE_OBJECT device;
    EXT *x;
    NTSTATUS status;
    RtlInitUnicodeString(&name, USB_TEST_NAME);
    status = IoCreateDevice(driver, sizeof(EXT), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    x = device->DeviceExtension;
    RtlZeroMemory(x, sizeof(*x));
    x->Pdo = pdo;
    x->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!x->Lower) { IoDeleteDevice(device); return STATUS_NO_SUCH_DEVICE; }
    RtlInitUnicodeString(&link, USB_TEST_LINK);
#ifdef WK_HC_FILTER
    status = IoCreateSymbolicLink(&link, &name);
    if (!NT_SUCCESS(status)) {
        IoDetachDevice(x->Lower);
        IoDeleteDevice(device);
        return status;
    }
#else
    IoCreateSymbolicLink(&link, &name);
#endif
    device->Flags |= DO_BUFFERED_IO | DO_POWER_PAGABLE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)path;
    driver->DriverExtension->AddDevice = addDevice;
    driver->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    driver->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    driver->MajorFunction[IRP_MJ_CREATE] = dispatchUser;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatchUser;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = dispatchUser;
#ifdef WK_HC_FILTER
    driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = hcDispatch;
    driver->MajorFunction[IRP_MJ_CLEANUP] = dispatchUser;
#endif
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
