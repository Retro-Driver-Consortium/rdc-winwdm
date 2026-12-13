/* Windows 98 family guest probe: IoMakeAssociatedIrp.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9ASIRP"
#include "wwxpe9.h"

extern PIRP (NTAPI *_imp__IoMakeAssociatedIrp)(PIRP, CCHAR);
extern PKTHREAD (NTAPI *_imp__KeGetCurrentThread)(VOID);

static ULONG masterCompletions;

static NTSTATUS NTAPI MasterComplete(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    CHECK(irp == context);
    ++masterCompletions;
    /* Keep the master and its count readable after native completion unwinds. */
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static BOOLEAN ChildValid(PIRP child, PIRP master, CCHAR stackSize)
{
    return child && child->StackCount == stackSize &&
        (child->Flags & IRP_ASSOCIATED_IRP) &&
        child->AssociatedIrp.MasterIrp == master &&
        child->Tail.Overlay.Thread == master->Tail.Overlay.Thread;
}

static NTSTATUS NTAPI Dispatch(PDEVICE_OBJECT device, PIRP master)
{
    PIRP first, second;
    BOOLEAN firstValid, secondValid;
    (void)device;

    first = _imp__IoMakeAssociatedIrp(master, 1);
    second = _imp__IoMakeAssociatedIrp(master, 3);
    firstValid = ChildValid(first, master, 1);
    secondValid = ChildValid(second, master, 3);
    CHECK(firstValid && secondValid && first != second);
    CHECK(master->AssociatedIrp.IrpCount == 2);
    if (!firstValid || !secondValid || first == second || master->AssociatedIrp.IrpCount != 2) {
        if (first)
            IoFreeIrp(first);
        if (second && second != first)
            IoFreeIrp(second);
        return STATUS_UNSUCCESSFUL;
    }

    first->IoStatus.Status = STATUS_SUCCESS;
    first->IoStatus.Information = 0;
    second->IoStatus.Status = STATUS_SUCCESS;
    second->IoStatus.Information = 0;
    IoCompleteRequest(first, IO_NO_INCREMENT);
    CHECK(master->AssociatedIrp.IrpCount == 1 && masterCompletions == 0);
    if (masterCompletions == 0) {
        IoCompleteRequest(second, IO_NO_INCREMENT);
        CHECK(master->AssociatedIrp.IrpCount == 0 && masterCompletions == 1);
    } else {
        IoFreeIrp(second);
        CHECK(FALSE);
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PDEVICE_OBJECT device;
    PIRP master;
    NTSTATUS status;

    (void)registry;
    BEGIN();
    driver->MajorFunction[IRP_MJ_FLUSH_BUFFERS] = Dispatch;
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    CHECK(NT_SUCCESS(status));
    if (NT_SUCCESS(status)) {
        device->Flags &= ~DO_DEVICE_INITIALIZING;
        master = IoAllocateIrp(device->StackSize, FALSE);
        CHECK(master != NULL);
        if (master) {
            master->AssociatedIrp.IrpCount = 2;
            master->Tail.Overlay.Thread = (PETHREAD)_imp__KeGetCurrentThread();
            master->IoStatus.Status = STATUS_SUCCESS;
            master->IoStatus.Information = 0;
            IoGetNextIrpStackLocation(master)->MajorFunction = IRP_MJ_FLUSH_BUFFERS;
            IoSetCompletionRoutine(master, MasterComplete, master, TRUE, TRUE, TRUE);
            CHECK(IoCallDriver(device, master) == STATUS_SUCCESS);
            IoFreeIrp(master);
        }
        IoDeleteDevice(device);
    }
    FINISH();
}

