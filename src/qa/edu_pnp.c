/* WKEDUPNP.SYS - a Plug and Play test driver for the QEMU edu device (design
 * record 0009, section 5.4). Hosted by WINWDM.386 on the node the settings
 * name for the edu function (PCI 1234:11E8), it has an AddDevice, and its
 * IRP_MN_START_DEVICE, once the lower driver has completed it, runs
 * edu_pnp_core.c over the translated resources of that IRP: the memory
 * resource is the registers, the interrupt resource the line it connects, and
 * the DMA adapter and common buffer come from IoGetDmaAdapter on the device's
 * own PDO. Unlike WKEDUIRQ.SYS (edu_dma.c, edu_interrupt.c) it reads no
 * configuration space to find the device and no firmware table for its line.
 * Every line it logs goes to the debug port through DbgPrint. START_DEVICE
 * returns the test's status, so a failed test shows as a node not started.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "edu_pnp_core.h"

typedef struct {
    PDEVICE_OBJECT Lower;
    PDEVICE_OBJECT Pdo;
    ULONG Bus;
    ULONG Slot;
    BOOLEAN Located;
    PDMA_ADAPTER Adapter;
    PVOID Buffer;
    PHYSICAL_ADDRESS Logical;
    ULONG BufferLength;
    BOOLEAN MasterUnsure;          /* the last bus master change could not be read back as asked */
} EXT;

static NTSTATUS finish(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* ------------------------------------------------ the core's operations */

static PVOID opMap(PVOID context, PHYSICAL_ADDRESS start, ULONG length)
{
    (void)context;
    return MmMapIoSpace(start, length, MmNonCached);
}

static VOID opUnmap(PVOID context, PVOID registers, ULONG length)
{
    (void)context;
    MmUnmapIoSpace(registers, length);
}

static ULONG opRead(PVOID context, PVOID registers, ULONG offset)
{
    (void)context;
    return READ_REGISTER_ULONG((PULONG)((PUCHAR)registers + offset));
}

static VOID opWrite(PVOID context, PVOID registers, ULONG offset, ULONG value)
{
    (void)context;
    WRITE_REGISTER_ULONG((PULONG)((PUCHAR)registers + offset), value);
}

/* The device's bus and slot come from its PDO, the properties the bus driver
 * answers, not from a scan. Only the 16-bit command register is written. */
static NTSTATUS locate(EXT *e)
{
    ULONG bus = 0, address = 0, got;
    if (e->Located) return STATUS_SUCCESS;
    if (!NT_SUCCESS(IoGetDeviceProperty(e->Pdo, DevicePropertyBusNumber, sizeof(bus), &bus, &got)) ||
        !NT_SUCCESS(IoGetDeviceProperty(e->Pdo, DevicePropertyAddress, sizeof(address), &address, &got)))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    e->Bus = bus;
    e->Slot = ((address >> 16) & 31) | ((address & 7) << 5);
    e->Located = TRUE;
    DbgPrint("WKEDUPNP: PCI bus %lu device %lu function %lu from the PDO\n", bus, (address >> 16) & 31, address & 7);
    return STATUS_SUCCESS;
}

static NTSTATUS opMaster(PVOID context, BOOLEAN enable)
{
    EXT *e = context;
    USHORT command;
    NTSTATUS status = locate(e);
    if (!NT_SUCCESS(status)) return status;
    if (HalGetBusDataByOffset(PCIConfiguration, e->Bus, e->Slot, &command, 4, 2) != 2)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    e->MasterUnsure = FALSE;
    if (enable) command |= PCI_ENABLE_BUS_MASTER;
    else command &= (USHORT)~PCI_ENABLE_BUS_MASTER;
    HalSetBusDataByOffset(PCIConfiguration, e->Bus, e->Slot, &command, 4, 2);
    /* Read back: the bit is shown set, or shown clear. */
    if (HalGetBusDataByOffset(PCIConfiguration, e->Bus, e->Slot, &command, 4, 2) != 2 ||
        ((command & PCI_ENABLE_BUS_MASTER) != 0) != (enable != FALSE)) {
        if (enable) {
            /* Rolled back and read back: the caller keeps its buffer unless this reports off. */
            command &= (USHORT)~PCI_ENABLE_BUS_MASTER;
            HalSetBusDataByOffset(PCIConfiguration, e->Bus, e->Slot, &command, 4, 2);
            if (HalGetBusDataByOffset(PCIConfiguration, e->Bus, e->Slot, &command, 4, 2) == 2 &&
                !(command & PCI_ENABLE_BUS_MASTER))
                return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
        e->MasterUnsure = TRUE;
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    return STATUS_SUCCESS;
}

static VOID opFree(PVOID context)
{
    EXT *e = context;
    if (e->Buffer)
        e->Adapter->DmaOperations->FreeCommonBuffer(e->Adapter, e->BufferLength, e->Logical, e->Buffer, FALSE);
    e->Buffer = NULL;
    if (e->Adapter) e->Adapter->DmaOperations->PutDmaAdapter(e->Adapter);
    e->Adapter = NULL;
}

static NTSTATUS opAllocate(PVOID context, ULONG length, PVOID *address, ULONG *bus)
{
    EXT *e = context;
    DEVICE_DESCRIPTION description;
    ULONG mapRegisters = 0;
    /* A buffer kept after a DMA that did not finish is given back first: mastering
     * was turned off when it was kept. */
    if (e->Buffer) {
        if (!NT_SUCCESS(opMaster(e, FALSE)) || e->MasterUnsure) {
            DbgPrint("WKEDUPNP: bus mastering not shown off, the kept buffer stays\n");
            return STATUS_DEVICE_BUSY;
        }
        opFree(e);
    }
    RtlZeroMemory(&description, sizeof(description));
    description.Version = DEVICE_DESCRIPTION_VERSION;
    description.Master = TRUE;
    description.ScatterGather = TRUE;
    description.Dma32BitAddresses = TRUE;
    description.InterfaceType = PCIBus;
    description.MaximumLength = length;
    e->Adapter = IoGetDmaAdapter(e->Pdo, &description, &mapRegisters);
    DbgPrint("WKEDUPNP: map registers %08lx\n", mapRegisters);
    if (!e->Adapter) return STATUS_INSUFFICIENT_RESOURCES;
    e->Buffer = e->Adapter->DmaOperations->AllocateCommonBuffer(e->Adapter, length, &e->Logical, FALSE);
    if (!e->Buffer) {
        e->Adapter->DmaOperations->PutDmaAdapter(e->Adapter);
        e->Adapter = NULL;
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    e->BufferLength = length;
    *address = e->Buffer;
    *bus = e->Logical.LowPart;
    return STATUS_SUCCESS;
}

static NTSTATUS opConnect(PVOID context, ULONG vector, ULONG level, KAFFINITY affinity, BOOLEAN shared,
    BOOLEAN latched, WK_EDUPNP_ISR routine, PVOID isrContext, PVOID *handle)
{
    PKINTERRUPT interrupt = NULL;
    NTSTATUS status;
    (void)context;
    status = IoConnectInterrupt(&interrupt, (PKSERVICE_ROUTINE)routine, isrContext, NULL, vector,
        (KIRQL)level, (KIRQL)level, latched ? Latched : LevelSensitive, shared, affinity, FALSE);
    if (NT_SUCCESS(status)) *handle = interrupt;
    return status;
}

static VOID opDisconnect(PVOID context, PVOID handle)
{
    (void)context;
    IoDisconnectInterrupt((PKINTERRUPT)handle);
}

static VOID opDelay(PVOID context)
{
    LARGE_INTEGER delay;
    (void)context;
    delay.QuadPart = -100000;                   /* 10 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

static VOID opReport(PVOID context, const char *label, ULONG value)
{
    (void)context;
    DbgPrint("WKEDUPNP: %s%08lx\n", label, value);
}

/* ------------------------------------------------------------- the IRPs */

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        KEVENT done;
        PCM_RESOURCE_LIST translated = s->Parameters.StartDevice.AllocatedResourcesTranslated;
        WK_EDUPNP_OPS ops;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &done, TRUE, TRUE, TRUE);
        if (IoCallDriver(e->Lower, irp) == STATUS_PENDING)
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
        if (NT_SUCCESS(status)) {
            ops.Context = e;
            ops.Map = opMap;
            ops.Unmap = opUnmap;
            ops.Read = opRead;
            ops.Write = opWrite;
            ops.Master = opMaster;
            ops.Allocate = opAllocate;
            ops.Free = opFree;
            ops.Connect = opConnect;
            ops.Disconnect = opDisconnect;
            ops.Delay = opDelay;
            ops.Report = opReport;
            status = WkEduPnpRun(&ops, translated);
        }
        DbgPrint("WKEDUPNP: started %08lx\n", status);
        return finish(irp, status);
    }
    case IRP_MN_REMOVE_DEVICE:
        /* A buffer kept after a DMA that did not finish: mastering off, then freed. */
        if (e->Buffer) {
            if (NT_SUCCESS(opMaster(e, FALSE))) opFree(e);
            else DbgPrint("WKEDUPNP: bus mastering not shown off, the buffer is kept\n");
        }
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(e->Lower, irp);
        IoDetachDevice(e->Lower);
        IoDeleteDevice(device);
        DbgPrint("WKEDUPNP: removed\n");
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI power(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    return finish(irp, STATUS_INVALID_DEVICE_REQUEST);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    EXT *e;
    NTSTATUS status = IoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    e = device->DeviceExtension;
    RtlZeroMemory(e, sizeof(*e));
    e->Pdo = pdo;
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!e->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WKEDUPNP: device added\n");
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
