/* PR98BUS.SYS, the bus probe of reading R2 (design record 0113, sections
 * 3.5 and 7), and of R6's trace of the parent's and child's IRPs. Test code
 * only.
 *
 * The WDM function driver of a PCI function (QEMU's pci-testdev). Its
 * device is named \Device\Pr98Bus, so that the child's miniport can open it
 * with IoGetDeviceObjectPointer, as a translator opens \Device\WkNdis. Once
 * started it reports one child in its BusRelations, device id PR98\CHILD,
 * instance 0000, unique, which the rig binds to the probe miniport
 * PR98MINI.SYS in the Net class. Every PnP and power IRP of the parent and
 * of the child is logged, with the child's device object, so that the
 * miniport's NdisMGetDeviceProperty answer can be compared with it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PR98_TRACE_BODY
#include "pr98.h"

#define TAG "BUS"

typedef struct {
    BOOLEAN IsChild;
    PDEVICE_OBJECT Lower;               /* parent only */
    PDEVICE_OBJECT Pdo;                 /* parent only: its own PDO */
    PDEVICE_OBJECT Child;               /* parent only */
    BOOLEAN Present;                    /* child only */
} EXT;

static PDEVICE_OBJECT parent;

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG_PTR info)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = info;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static PWCHAR multi(const WCHAR *text, ULONG chars)
{
    PWCHAR p = ExAllocatePool(PagedPool, chars * sizeof(WCHAR));
    ULONG i;
    if (p) for (i = 0; i < chars; ++i) p[i] = text[i];
    return p;
}

static NTSTATUS childPnp(PDEVICE_OBJECT pdo, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = irp->IoStatus.Status;
    ULONG_PTR info = irp->IoStatus.Information;
    pr98Line(TAG, "child pnp minor", s->MinorFunction);
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE:
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_REMOVE_DEVICE:
        if (!((EXT *)pdo->DeviceExtension)->Present) {
            pr98Put("PR98 BUS child deleted at its own remove\r\n");
            complete(irp, STATUS_SUCCESS, 0);
            IoDeleteDevice(pdo);
            return STATUS_SUCCESS;
        }
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_ID:
        pr98Line(TAG, "  id type", s->Parameters.QueryId.IdType);
        if (s->Parameters.QueryId.IdType == BusQueryDeviceID) {
            info = (ULONG_PTR)multi(L"PR98\\CHILD", 11);
        } else if (s->Parameters.QueryId.IdType == BusQueryHardwareIDs) {
            info = (ULONG_PTR)multi(L"PR98\\CHILD\0", 12);
        } else if (s->Parameters.QueryId.IdType == BusQueryInstanceID) {
            info = (ULONG_PTR)multi(L"0000", 5);
        } else if (s->Parameters.QueryId.IdType == BusQueryCompatibleIDs) {
            info = (ULONG_PTR)multi(L"\0", 2);
        } else {
            break;
        }
        status = info ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
        break;
    case IRP_MN_QUERY_CAPABILITIES: {
        PDEVICE_CAPABILITIES c = s->Parameters.DeviceCapabilities.Capabilities;
        c->UniqueID = TRUE;
        c->SurpriseRemovalOK = TRUE;
        c->RawDeviceOK = FALSE;
        c->Address = 0;
        c->UINumber = 0;
        c->DeviceState[PowerSystemWorking] = PowerDeviceD0;
        c->DeviceState[PowerSystemSleeping1] = PowerDeviceD3;
        c->DeviceState[PowerSystemSleeping2] = PowerDeviceD3;
        c->DeviceState[PowerSystemSleeping3] = PowerDeviceD3;
        c->DeviceState[PowerSystemHibernate] = PowerDeviceD3;
        c->DeviceState[PowerSystemShutdown] = PowerDeviceD3;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (s->Parameters.QueryDeviceRelations.Type == TargetDeviceRelation) {
            PDEVICE_RELATIONS r = ExAllocatePool(PagedPool, sizeof(DEVICE_RELATIONS));
            if (r) {
                r->Count = 1;
                r->Objects[0] = pdo;
                ObReferenceObject(pdo);
                info = (ULONG_PTR)r;
                status = STATUS_SUCCESS;
            }
        }
        break;
    case IRP_MN_QUERY_RESOURCE_REQUIREMENTS:
    case IRP_MN_QUERY_RESOURCES:
        info = 0;
        status = STATUS_SUCCESS;
        break;
    default:
        break;
    }
    return complete(irp, status, info);
}

static NTSTATUS parentRelations(EXT *x, PIRP irp)
{
    PDEVICE_RELATIONS r = ExAllocatePool(PagedPool, sizeof(DEVICE_RELATIONS));
    if (!r) return STATUS_INSUFFICIENT_RESOURCES;
    r->Count = 0;
    if (x->Child && ((EXT *)x->Child->DeviceExtension)->Present) {
        r->Objects[r->Count++] = x->Child;
        ObReferenceObject(x->Child);
    }
    pr98Line(TAG, "BusRelations count", r->Count);
    irp->IoStatus.Information = (ULONG_PTR)r;
    irp->IoStatus.Status = STATUS_SUCCESS;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT d, PIRP irp, PVOID event)
{
    (void)d;
    (void)irp;
    KeSetEvent((PKEVENT)event, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT d, PIRP irp)
{
    EXT *x = d->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    UCHAR minor = s->MinorFunction;
    NTSTATUS status;
    if (x->IsChild) return childPnp(d, irp);
    pr98Line(TAG, "parent pnp minor", minor);
    if (minor == IRP_MN_START_DEVICE) {
        KEVENT event;
        KeInitializeEvent(&event, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &event, TRUE, TRUE, TRUE);
        status = IoCallDriver(x->Lower, irp);
        if (status == STATUS_PENDING) KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
        if (NT_SUCCESS(status) && !x->Child) {
            PDEVICE_OBJECT pdo;
            UNICODE_STRING name;
            RtlInitUnicodeString(&name, L"\\Device\\Pr98Child0");
            if (NT_SUCCESS(IoCreateDevice(d->DriverObject, sizeof(EXT), &name, FILE_DEVICE_UNKNOWN,
                                          0, FALSE, &pdo))) {
                EXT *c = pdo->DeviceExtension;
                RtlZeroMemory(c, sizeof(*c));
                c->IsChild = TRUE;
                c->Present = TRUE;
                pdo->Flags &= ~DO_DEVICE_INITIALIZING;
                x->Child = pdo;
                pr98Line(TAG, "child device object", (ULONG)pdo);
                IoInvalidateDeviceRelations(x->Pdo, BusRelations);
            }
        }
        return complete(irp, status, 0);
    }
    if (minor == IRP_MN_QUERY_DEVICE_RELATIONS && s->Parameters.QueryDeviceRelations.Type == BusRelations) {
        parentRelations(x, irp);
    } else if (minor == IRP_MN_SURPRISE_REMOVAL || minor == IRP_MN_REMOVE_DEVICE) {
        if (x->Child) {
            EXT *c = x->Child->DeviceExtension;
            c->Present = FALSE;
            pr98Put("PR98 BUS child marked absent\r\n");
        }
    }
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(x->Lower, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(x->Lower);
        IoDeleteDevice(d);
    }
    return status;
}

static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT d, PIRP irp)
{
    EXT *x = d->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    pr98Line(TAG, x->IsChild ? "child power minor" : "parent power minor", s->MinorFunction);
    pr98Line(TAG, "  type", (ULONG)s->Parameters.Power.Type);
    pr98Line(TAG, "  state", (ULONG)s->Parameters.Power.State.DeviceState);
    PoStartNextPowerIrp(irp);
    if (x->IsChild) return complete(irp, STATUS_SUCCESS, 0);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI dispatchOther(PDEVICE_OBJECT d, PIRP irp)
{
    EXT *x = d->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    if (x->IsChild || d == parent) {
        /* Opens of the named parent (and anything at the child) end here. */
        if (s->MajorFunction == IRP_MJ_CREATE) pr98Put("PR98 BUS create on named device\r\n");
        return complete(irp, STATUS_SUCCESS, 0);
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT fdo;
    UNICODE_STRING name;
    EXT *x;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\Pr98Bus");
    status = IoCreateDevice(driver, sizeof(EXT), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &fdo);
    pr98Line(TAG, "AddDevice pdo", (ULONG)pdo);
    pr98Line(TAG, "  named parent device", (ULONG)fdo);
    if (!NT_SUCCESS(status)) return status;
    x = fdo->DeviceExtension;
    RtlZeroMemory(x, sizeof(*x));
    x->Pdo = pdo;
    x->Lower = IoAttachDeviceToDeviceStack(fdo, pdo);
    parent = fdo;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatchOther;
    driver->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    driver->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    driver->DriverExtension->AddDevice = addDevice;
    pr98Put("PR98 BUS DriverEntry\r\n");
    return STATUS_SUCCESS;
}
