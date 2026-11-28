/* WKSCSIT.SYS - read-only probe of the disk PDO reported by USBSTOR.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <srb.h>
#include <scsi.h>

typedef struct {
    PDEVICE_OBJECT Lower;
    UCHAR Data[512];                         /* one logical block of the QEMU fixture */
} EXT;

static NTSTATUS NTAPI signalCompletion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* Windows 2000 DDK ntddk.h, srb.h and scsi.h: a class request puts the SRB
 * in Parameters.Scsi.Srb and describes its nonpaged data with an MDL.
 * START_DEVICE runs at PASSIVE_LEVEL, so pending requests can be waited for. */
static NTSTATUS sendScsi(EXT *x, PSCSI_REQUEST_BLOCK srb, ULONG length)
{
    UCHAR sense[SENSE_BUFFER_SIZE];
    KEVENT done;
    PIO_STACK_LOCATION next;
    PIRP irp;
    NTSTATUS status;

    irp = IoAllocateIrp(x->Lower->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    if (!IoAllocateMdl(x->Data, length, FALSE, FALSE, irp)) {
        IoFreeIrp(irp);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    MmBuildMdlForNonPagedPool(irp->MdlAddress);
    RtlZeroMemory(x->Data, length);
    RtlZeroMemory(sense, sizeof(sense));
    srb->Length = sizeof(*srb);
    srb->Function = SRB_FUNCTION_EXECUTE_SCSI;
    srb->SrbFlags = SRB_FLAGS_DATA_IN | SRB_FLAGS_NO_QUEUE_FREEZE;
    srb->DataTransferLength = length;
    srb->TimeOutValue = 10;
    srb->DataBuffer = x->Data;
    srb->SenseInfoBuffer = sense;
    srb->SenseInfoBufferLength = sizeof(sense);
    srb->OriginalRequest = irp;

    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_SCSI;
    next->Parameters.Scsi.Srb = srb;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoSetCompletionRoutine(irp, signalCompletion, &done, TRUE, TRUE, TRUE);
    if (IoCallDriver(x->Lower, irp) == STATUS_PENDING)
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    status = irp->IoStatus.Status;
    IoFreeMdl(irp->MdlAddress);
    IoFreeIrp(irp);
    return status;
}

static void probeDisk(EXT *x)
{
    SCSI_REQUEST_BLOCK srb;
    PINQUIRYDATA inquiry = (PINQUIRYDATA)x->Data;
    char vendor[sizeof(inquiry->VendorId) + 1], product[sizeof(inquiry->ProductId) + 1];
    char sector[33];
    static const char hex[] = "0123456789abcdef";
    ULONG i;
    NTSTATUS status;

    RtlZeroMemory(&srb, sizeof(srb));
    srb.CdbLength = CDB6GENERIC_LENGTH;
    srb.Cdb[0] = SCSIOP_INQUIRY;
    srb.Cdb[4] = INQUIRYDATABUFFERSIZE;       /* CDB6INQUIRY AllocationLength */
    status = sendScsi(x, &srb, INQUIRYDATABUFFERSIZE);
    DbgPrint("wkscsit: INQUIRY status %08lx srb %02x scsi %02x bytes %lu\n",
             status, srb.SrbStatus, srb.ScsiStatus, srb.DataTransferLength);
    if (NT_SUCCESS(status) && SRB_STATUS(srb.SrbStatus) == SRB_STATUS_SUCCESS &&
        srb.ScsiStatus == SCSISTAT_GOOD && srb.DataTransferLength >= INQUIRYDATABUFFERSIZE) {
        RtlCopyMemory(vendor, inquiry->VendorId, sizeof(inquiry->VendorId));
        RtlCopyMemory(product, inquiry->ProductId, sizeof(inquiry->ProductId));
        vendor[sizeof(inquiry->VendorId)] = 0;
        product[sizeof(inquiry->ProductId)] = 0;
        DbgPrint("wkscsit: INQUIRY vendor '%s' product '%s'\n", vendor, product);
    }

    RtlZeroMemory(&srb, sizeof(srb));
    srb.CdbLength = CDB10GENERIC_LENGTH;
    srb.Cdb[0] = SCSIOP_READ;
    srb.Cdb[8] = 1;                          /* CDB10 TransferBlocksLsb; LBA is zero */
    status = sendScsi(x, &srb, sizeof(x->Data));
    DbgPrint("wkscsit: READ(10) LBA 0 status %08lx srb %02x scsi %02x bytes %lu\n",
             status, srb.SrbStatus, srb.ScsiStatus, srb.DataTransferLength);
    if (NT_SUCCESS(status) && SRB_STATUS(srb.SrbStatus) == SRB_STATUS_SUCCESS &&
        srb.ScsiStatus == SCSISTAT_GOOD && srb.DataTransferLength == sizeof(x->Data)) {
        for (i = 0; i < 16; ++i) {
            sector[2 * i] = hex[x->Data[i] >> 4];
            sector[2 * i + 1] = hex[x->Data[i] & 15];
        }
        sector[32] = 0;
        DbgPrint("wkscsit: READ(10) LBA 0 first 16 bytes %s\n", sector);
    }
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *x = device->DeviceExtension;
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    NTSTATUS status;

    if (minor == IRP_MN_START_DEVICE) {
        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, signalCompletion, &done, TRUE, TRUE, TRUE);
        if (IoCallDriver(x->Lower, irp) == STATUS_PENDING)
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
        if (NT_SUCCESS(status)) probeDisk(x);
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    }

    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(x->Lower, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(x->Lower);
        IoDeleteDevice(device);
    }
    return status;
}

static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *x = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    EXT *x;
    NTSTATUS status;

    status = IoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_DISK, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    x = device->DeviceExtension;
    x->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!x->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    device->Flags |= x->Lower->Flags & DO_POWER_PAGABLE;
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
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
