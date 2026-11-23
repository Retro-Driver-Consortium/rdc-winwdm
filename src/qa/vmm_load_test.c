/* WKLOADT.SYS: a small WDM driver image for the VMM backend's PE loader
 * (kernel/vxd_loader.c). It is built like any x86 NT driver and imports its
 * kernel services by name from NTOSKRNL.EXE. DriverEntry creates one unnamed
 * device; IRP_MJ_DEVICE_CONTROL code WKLOADT_IOCTL returns the input ULONG
 * XOR 0x57444D21 plus the number of IRP_MJ_CREATE requests seen. */
#include <ntddk.h>

#define WKLOADT_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8a0, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct { ULONG Creates; PVOID Scratch; } EXTENSION;

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    EXTENSION *x = device->DeviceExtension;
    NTSTATUS status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE: x->Creates++; break;
    case IRP_MJ_CLOSE: break;
    case IRP_MJ_DEVICE_CONTROL:
        if (s->Parameters.DeviceIoControl.IoControlCode != WKLOADT_IOCTL ||
            s->Parameters.DeviceIoControl.InputBufferLength < 4 || s->Parameters.DeviceIoControl.OutputBufferLength < 4) {
            status = STATUS_INVALID_DEVICE_REQUEST;
            break;
        }
        *(PULONG)irp->AssociatedIrp.SystemBuffer = (*(PULONG)irp->AssociatedIrp.SystemBuffer ^ 0x57444D21UL) + x->Creates;
        irp->IoStatus.Information = 4;
        break;
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    while (driver->DeviceObject) {
        EXTENSION *x = driver->DeviceObject->DeviceExtension;
        ExFreePool(x->Scratch);
        IoDeleteDevice(driver->DeviceObject);
    }
    DbgPrint("WKLOADT: unloaded\r\n");
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PDEVICE_OBJECT device;
    EXTENSION *x;
    NTSTATUS status;
    (void)registry;
    status = IoCreateDevice(driver, sizeof(EXTENSION), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    x = device->DeviceExtension;
    x->Creates = 0;
    x->Scratch = ExAllocatePoolWithTag(NonPagedPool, 256, 0x744c6b57UL);
    if (!x->Scratch) { IoDeleteDevice(device); return STATUS_INSUFFICIENT_RESOURCES; }
    driver->MajorFunction[IRP_MJ_CREATE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatch;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = dispatch;
    driver->DriverUnload = unload;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WKLOADT: DriverEntry\r\n");
    return STATUS_SUCCESS;
}
