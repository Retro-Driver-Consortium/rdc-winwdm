/* The Windows 98 First Edition NDIS 5.0 export supplement (record 0044).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK50_TEST
#include "wkn50fe_host.h"
#else
#include <ntddk.h>
#endif

#define WK50_TAG 0x30356b57UL

typedef struct WK50_DRIVER {
    LIST_ENTRY Link;
    PDRIVER_OBJECT Driver;
    ULONG Devices;
    PDRIVER_DISPATCH Native[IRP_MJ_MAXIMUM_FUNCTION + 1];
} WK50_DRIVER;

typedef struct {
    LIST_ENTRY Link;
    PDEVICE_OBJECT Device;
    WK50_DRIVER *Owner;
    UNICODE_STRING Alias;
    PDRIVER_DISPATCH Dispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
} WK50_DEVICE;

static KMUTEX changes;
static KSPIN_LOCK dispatchLock;
static LIST_ENTRY drivers, devices;

static WK50_DRIVER *findDriver(PDRIVER_OBJECT driver)
{
    PLIST_ENTRY entry;
    for (entry = drivers.Flink; entry != &drivers; entry = entry->Flink) {
        WK50_DRIVER *owner = CONTAINING_RECORD(entry, WK50_DRIVER, Link);
        if (owner->Driver == driver) return owner;
    }
    return NULL;
}

static WK50_DEVICE *findDevice(PVOID handle)
{
    PLIST_ENTRY entry;
    for (entry = devices.Flink; entry != &devices; entry = entry->Flink) {
        WK50_DEVICE *control = CONTAINING_RECORD(entry, WK50_DEVICE, Link);
        if (control->Device == handle) return control;
    }
    return NULL;
}

static NTSTATUS NTAPI dispatchControl(PDEVICE_OBJECT device, PIRP irp)
{
    UCHAR major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    PDRIVER_DISPATCH dispatch = NULL;
    WK50_DEVICE *control;
    WK50_DRIVER *owner;
    KIRQL old;
    if (major <= IRP_MJ_MAXIMUM_FUNCTION) {
        KeAcquireSpinLock(&dispatchLock, &old);
        control = findDevice(device);
        if (control) {
            dispatch = control->Dispatch[major];
        } else {
            owner = findDriver(device->DriverObject);
            /* The I/O manager may have fetched this thunk just before the
             * last control device was removed and its slot restored. */
            dispatch = owner ? owner->Native[major] : device->DriverObject->MajorFunction[major];
        }
        KeReleaseSpinLock(&dispatchLock, old);
    }
    if (dispatch && dispatch != dispatchControl) return dispatch(device, irp);
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static void attachControl(WK50_DEVICE *control, WK50_DRIVER *owner)
{
    PDRIVER_OBJECT driver = owner->Driver;
    unsigned i;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    if (!owner->Devices++) {
        InsertTailList(&drivers, &owner->Link);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
            owner->Native[i] = driver->MajorFunction[i];
            if (i != IRP_MJ_PNP && i != IRP_MJ_POWER)
                driver->MajorFunction[i] = dispatchControl;
        }
    }
    InsertTailList(&devices, &control->Link);
    KeReleaseSpinLock(&dispatchLock, old);
}

static void deleteControl(WK50_DEVICE *control)
{
    WK50_DRIVER *owner = control->Owner;
    PDRIVER_OBJECT driver = owner->Driver;
    PDEVICE_OBJECT device = control->Device;
    unsigned i;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    RemoveEntryList(&control->Link);
    if (!--owner->Devices) {
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
            if (driver->MajorFunction[i] == dispatchControl)
                driver->MajorFunction[i] = owner->Native[i];
        RemoveEntryList(&owner->Link);
    }
    KeReleaseSpinLock(&dispatchLock, old);
    if (!owner->Devices) ExFreePool(owner);
    IoDeleteDevice(device);
}

static int validName(const UNICODE_STRING *name)
{
    return name && name->Buffer && name->Length && !(name->Length % sizeof(WCHAR)) &&
        name->Length <= name->MaximumLength;
}

NTSTATUS __stdcall WkN50RegisterDevice(PVOID wrapper, PUNICODE_STRING name,
    PUNICODE_STRING alias, PDRIVER_DISPATCH *dispatch, PDEVICE_OBJECT *result, PVOID *handle)
{
    PDRIVER_OBJECT driver;
    PDEVICE_OBJECT device;
    WK50_DRIVER *owner;
    WK50_DEVICE *control;
    NTSTATUS status;
    unsigned i;
    USHORT length;
    if (result) *result = NULL;
    if (handle) *handle = NULL;
    if (!result || !handle || !wrapper || !dispatch || !validName(name) ||
        (alias && !validName(alias))) return STATUS_INVALID_PARAMETER;

    /* FE NdisInitializeWrapper stores DriverObject in the first word.
     * See the retail array and wrapper reading in ndis-51-catalogs.md. */
    driver = *(PDRIVER_OBJECT *)wrapper;
    if (!driver) return STATUS_INVALID_PARAMETER;
    length = alias ? alias->Length : 0;

    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    owner = findDriver(driver);
    if (!owner) {
        owner = ExAllocatePoolWithTag(NonPagedPool, sizeof(*owner), WK50_TAG);
        if (!owner) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        owner->Driver = driver;
        owner->Devices = 0;
    }
    status = IoCreateDevice(driver, sizeof(*control) + length, name, FILE_DEVICE_NETWORK,
        0, FALSE, &device);
    if (!NT_SUCCESS(status)) {
        if (!owner->Devices) ExFreePool(owner);
        goto done;
    }
    control = device->DeviceExtension;
    control->Owner = owner;
    control->Device = device;
    control->Alias.Length = control->Alias.MaximumLength = length;
    control->Alias.Buffer = (WCHAR *)(control + 1);
    for (i = 0; i < length / sizeof(WCHAR); ++i)
        control->Alias.Buffer[i] = alias->Buffer[i];
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        control->Dispatch[i] = dispatch[i];

    attachControl(control, owner);
    if (alias) {
        status = IoCreateSymbolicLink(&control->Alias, name);
        if (!NT_SUCCESS(status)) {
            deleteControl(control);
            goto done;
        }
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    *result = device;
    *handle = device;
done:
    KeReleaseMutex(&changes, FALSE);
    return status;
}

NTSTATUS __stdcall WkN50DeregisterDevice(PVOID handle)
{
    WK50_DEVICE *control;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    control = findDevice(handle);
    if (control) {
        status = STATUS_SUCCESS;
        if (control->Alias.Length) status = IoDeleteSymbolicLink(&control->Alias);
        if (NT_SUCCESS(status) || status == STATUS_OBJECT_NAME_NOT_FOUND) {
            deleteControl(control);
            status = STATUS_SUCCESS;
        }
    }
    KeReleaseMutex(&changes, FALSE);
    return status;
}

ULONG __stdcall WkN50BufferLength(PMDL buffer)
{
    return MmGetMdlByteCount(buffer);
}

ULONG __stdcall WkN50GetVersion(void)
{
    return 0x00050000UL;
}

long __stdcall WkN50Initialize(void)
{
    KeInitializeMutex(&changes, 0);
    KeInitializeSpinLock(&dispatchLock);
    InitializeListHead(&drivers);
    InitializeListHead(&devices);
    return 0;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
    return STATUS_SUCCESS;
}
