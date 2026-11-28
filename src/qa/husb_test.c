/* IRP and WINUSB models for the host USB transfer dispatch.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/hiso.h"
#include "../kernel/wkcc.h"

typedef int NTSTATUS, USBD_STATUS, BOOLEAN;
typedef uint8_t UCHAR;
typedef uint16_t USHORT;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG;
typedef uintptr_t ULONG_PTR, USBD_PIPE_HANDLE;
typedef void VOID, *PVOID, *PMDL, *PDEVICE_OBJECT, *PUSB_CONFIGURATION_DESCRIPTOR;
typedef struct { PVOID Usb; } WH_PDO;
typedef struct { int Unused; } WORK_QUEUE_ITEM;

#define NTAPI
#define __cdecl
#define WhZero(p, n) memset(p, 0, n)
#define MmGetSystemAddressForMdl(mdl) (mdl)

enum {
    STATUS_SUCCESS, STATUS_PENDING, STATUS_UNSUCCESSFUL, STATUS_CANCELLED,
    STATUS_DEVICE_NOT_CONNECTED, STATUS_DEVICE_BUSY, STATUS_NOT_SUPPORTED,
    STATUS_INVALID_PARAMETER, STATUS_INSUFFICIENT_RESOURCES
};
enum {
    USBD_STATUS_SUCCESS, USBD_STATUS_CANCELED, USBD_STATUS_DEV_NOT_RESPONDING,
    USBD_STATUS_STALL_PID, USBD_STATUS_INVALID_URB_FUNCTION,
    USBD_STATUS_INVALID_PARAMETER, USBD_STATUS_ERROR_BUSY,
    USBD_STATUS_ISO_TD_ERROR, USBD_STATUS_ISOCH_REQUEST_FAILED
};
enum {
    URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER, URB_FUNCTION_ISOCH_TRANSFER,
    IOCTL_INTERNAL_USB_SUBMIT_URB, IOCTL_INTERNAL_USB_GET_PORT_STATUS,
    IOCTL_INTERNAL_USB_RESET_PORT, IOCTL_INTERNAL_USB_CYCLE_PORT
};
enum {
    PASSIVE_LEVEL = 0, NonPagedPool = 0, IO_NO_INCREMENT = 0,
    CriticalWorkQueue = 0, DelayedWorkQueue = 1,
    USBD_PORT_ENABLED = 1, USBD_PORT_CONNECTED = 2
};

typedef struct { USHORT Function; USBD_STATUS Status; } URB_HEADER;
typedef union {
    URB_HEADER UrbHeader;
    struct _URB_BULK_OR_INTERRUPT_TRANSFER {
        URB_HEADER Hdr;
        USBD_PIPE_HANDLE PipeHandle;
        ULONG TransferBufferLength;
        PVOID TransferBuffer;
        PMDL TransferBufferMDL;
    } UrbBulkOrInterruptTransfer;
    struct _URB_ISOCH_TRANSFER {
        URB_HEADER Hdr;
        USBD_PIPE_HANDLE PipeHandle;
        ULONG TransferBufferLength;
        PVOID TransferBuffer;
        PMDL TransferBufferMDL;
        ULONG NumberOfPackets, StartFrame, ErrorCount;
        struct { ULONG Offset, Length; USBD_STATUS Status; } IsoPacket[1];
    } UrbIsochronousTransfer;
} URB, *PURB;

typedef struct {
    struct {
        struct { ULONG IoControlCode; } DeviceIoControl;
        struct { PVOID Argument1; } Others;
    } Parameters;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;

typedef struct _IRP IRP, *PIRP;
typedef void (*CANCEL_ROUTINE)(PDEVICE_OBJECT, PIRP);
struct _IRP {
    struct { NTSTATUS Status; ULONG_PTR Information; } IoStatus;
    struct { struct { PVOID DriverContext[4]; } Overlay; } Tail;
    IO_STACK_LOCATION Stack;
    BOOLEAN Cancel, Pending;
    UCHAR CancelIrql;
    CANCEL_ROUTINE CancelRoutine;
    NTSTATUS ExpectedStatus;
    int Completions;
};

static int allocations;

static PVOID WhAlloc(int pool, size_t bytes)
{
    PVOID p = malloc(bytes);
    assert(pool == NonPagedPool && p);
    ++allocations;
    return p;
}

static void ExFreePool(PVOID p)
{
    assert(allocations > 0);
    --allocations;
    free(p);
}

static PIO_STACK_LOCATION IoGetCurrentIrpStackLocation(PIRP irp) { return &irp->Stack; }
static void IoMarkIrpPending(PIRP irp) { irp->Pending = 1; }
static CANCEL_ROUTINE IoSetCancelRoutine(PIRP irp, CANCEL_ROUTINE next)
{
    CANCEL_ROUTINE previous = irp->CancelRoutine;
    irp->CancelRoutine = next;
    return previous;
}

static void IoCompleteRequest(PIRP irp, int boost)
{
    assert(boost == IO_NO_INCREMENT);
    assert(!irp->CancelRoutine);
    assert(irp->IoStatus.Status == irp->ExpectedStatus);
    assert(irp->IoStatus.Information == 0);
    assert(irp->Completions == 0);
    ++irp->Completions;
}

static int KeGetCurrentIrql(void) { return PASSIVE_LEVEL; }
static void IoReleaseCancelSpinLock(UCHAR irql) { (void)irql; }
static void ExInitializeWorkItem(WORK_QUEUE_ITEM *work, void (*worker)(PVOID), PVOID context)
{
    (void)work; (void)worker; (void)context;
}

static void ExQueueWorkItem(WORK_QUEUE_ITEM *work, int queue)
{
    (void)work; (void)queue;
    assert(0 && "unexpected work item");
}

static NTSTATUS urbPassive(PVOID device, PURB urb)
{
    (void)device; (void)urb;
    assert(0 && "unexpected endpoint zero URB");
    return STATUS_NOT_SUPPORTED;
}

#include "husb_under_test.h"

static UC_XFER *queued;
static int completeInline, submissions;

static void finishIso(UC_XFER *x)
{
    x->Status = 0;
    x->Actual = x->Len;
    x->Complete(x);
}

static int submitIso(UC_XFER *x, UC_ISO_PACKET *packets, ULONG count)
{
    assert(count == 1 && packets[0].Length == x->Len);
    ++submissions;
    packets[0].Actual = packets[0].Length;
    if (completeInline) finishIso(x);
    else queued = x;
    return 0;
}

static void initRequest(PIRP irp, PURB urb, NTSTATUS expected)
{
    memset(irp, 0, sizeof(*irp));
    irp->Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    irp->Stack.Parameters.Others.Argument1 = urb;
    irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
    irp->IoStatus.Information = 123;
    irp->ExpectedStatus = expected;
}

static void checkRejected(WH_PDO *pdo, PURB urb, NTSTATUS expected, USBD_STATUS usbStatus)
{
    IRP irp;
    NTSTATUS status;
    initRequest(&irp, urb, expected);
    status = WhUsbInternalControl(pdo, &irp);
    assert(!irp.Pending && irp.Completions == 1);
    assert(status == expected && irp.IoStatus.Status == status);
    assert(urb->UrbHeader.Status == usbStatus);
    assert(!allocations && !submissions);
}

int main(void)
{
    static const WINUSB_DEV_IF bridge = { .SubmitIso = submitIso };
    const UCHAR endpoint = 0x81;
    unsigned int pipe = WhIsoEndpoint(endpoint);
    unsigned char data[8];
    WH_USBDEV device = { .Id = 1, .Speed = 2 };
    WH_PDO pdo = { .Usb = &device };
    URB urb = { .UrbIsochronousTransfer = {
        .Hdr = { .Function = URB_FUNCTION_ISOCH_TRANSFER },
        .PipeHandle = PIPE_TAG | (1 << 8) | endpoint,
        .TransferBufferLength = sizeof(data), .TransferBuffer = data, .NumberOfPackets = 1
    } };
    IRP irp;
    NTSTATUS status;

    usbIf = &bridge;
    usbIso = 1;
    device.Iso[pipe].Interval = 4;
    device.Iso[pipe].NextFrame = 7;

    /* An in-progress SubmitIso holds this endpoint's submission slot. */
    device.Iso[pipe].Submitting = 1;
    checkRejected(&pdo, &urb, STATUS_DEVICE_BUSY, USBD_STATUS_ERROR_BUSY);
    assert(device.Iso[pipe].Submitting == 1 && device.Iso[pipe].NextFrame == 7);
    device.Iso[pipe].Submitting = 0;

    device.Gone = 1;
    checkRejected(&pdo, &urb, STATUS_DEVICE_NOT_CONNECTED, USBD_STATUS_DEV_NOT_RESPONDING);
    device.Gone = 0;
    urb.UrbIsochronousTransfer.TransferBufferLength = 0;
    checkRejected(&pdo, &urb, STATUS_INVALID_PARAMETER, USBD_STATUS_INVALID_PARAMETER);
    urb.UrbIsochronousTransfer.TransferBufferLength = sizeof(data);

    initRequest(&irp, &urb, STATUS_SUCCESS);
    status = WhUsbInternalControl(&pdo, &irp);
    assert(status == STATUS_PENDING && irp.Pending && !irp.Completions);
    assert(queued && submissions == 1 && allocations == 1);
    finishIso(queued);
    queued = NULL;
    assert(irp.Completions == 1 && !allocations);

    completeInline = 1;
    initRequest(&irp, &urb, STATUS_SUCCESS);
    status = WhUsbInternalControl(&pdo, &irp);
    assert(status == STATUS_PENDING && irp.Pending && irp.Completions == 1);
    assert(submissions == 2 && !queued && !allocations);
    puts("WINUSB transfer completion passed");
    return 0;
}
