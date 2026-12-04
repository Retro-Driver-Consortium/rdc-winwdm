/* The Windows 98 First Edition NDIS 5.0 export supplement (record 0044).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK50_TEST
#include "wkn50fe_host.h"
#else
#include "wkn51.h"
#endif

long __stdcall WkN51Initialize(void);

#define WK50_TAG 0x30356b57UL

typedef struct WK50_DRIVER {
    LIST_ENTRY Link;
    PDRIVER_OBJECT Driver;
    ULONG Devices;
    BOOLEAN Unloading;
    PDRIVER_UNLOAD NativeUnload;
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
            /* Forward native requests using the live device supplied by the
             * I/O manager. Control requests must drain before deregistration. */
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

static VOID NTAPI unloadControl(PDRIVER_OBJECT driver);

static void attachControl(WK50_DEVICE *control, WK50_DRIVER *owner)
{
    PDRIVER_OBJECT driver = owner->Driver;
    unsigned i;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    if (!owner->Devices++) {
        owner->NativeUnload = driver->DriverUnload;
        driver->DriverUnload = unloadControl;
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

/* Called with the changes mutex and dispatch lock held. */
static void detachDriver(WK50_DRIVER *owner)
{
    PDRIVER_OBJECT driver = owner->Driver;
    unsigned i;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        if (driver->MajorFunction[i] == dispatchControl)
            driver->MajorFunction[i] = owner->Native[i];
    if (driver->DriverUnload == unloadControl)
        driver->DriverUnload = owner->NativeUnload;
    RemoveEntryList(&owner->Link);
}

static void deleteControl(WK50_DEVICE *control)
{
    WK50_DRIVER *owner = control->Owner;
    BOOLEAN detach;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    RemoveEntryList(&control->Link);
    detach = !--owner->Devices && !owner->Unloading;
    if (detach) detachDriver(owner);
    KeReleaseSpinLock(&dispatchLock, old);
    if (detach) ExFreePool(owner);
    IoDeleteDevice(control->Device);
}

static NTSTATUS unlinkControl(WK50_DEVICE *control)
{
    if (control->Alias.Length) return IoDeleteSymbolicLink(&control->Alias);
    return STATUS_SUCCESS;
}

static VOID NTAPI unloadControl(PDRIVER_OBJECT driver)
{
    WK50_DRIVER *owner;
    PDRIVER_UNLOAD nativeUnload;
    PLIST_ENTRY entry, next;
    KIRQL old;
    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    owner = findDriver(driver);
    if (owner) owner->Unloading = TRUE;
    nativeUnload = owner ? owner->NativeUnload : driver->DriverUnload;
    KeReleaseMutex(&changes, FALSE);

    /* Native teardown may call deregistration with the hooks still installed. */
    if (nativeUnload && nativeUnload != unloadControl) nativeUnload(driver);
    if (!owner) return;

    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    for (entry = devices.Flink; entry != &devices; entry = next) {
        WK50_DEVICE *control = CONTAINING_RECORD(entry, WK50_DEVICE, Link);
        next = entry->Flink;
        if (control->Owner != owner) continue;
        unlinkControl(control);
        deleteControl(control);
    }
    KeAcquireSpinLock(&dispatchLock, &old);
    detachDriver(owner);
    KeReleaseSpinLock(&dispatchLock, old);
    ExFreePool(owner);
    KeReleaseMutex(&changes, FALSE);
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
    if ((owner && owner->Unloading) ||
        !driver->MajorFunction[IRP_MJ_CREATE]) {
        status = STATUS_INVALID_DEVICE_STATE;
        goto done;
    }
    if (!owner) {
        owner = ExAllocatePoolWithTag(NonPagedPool, sizeof(*owner), WK50_TAG);
        if (!owner) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        owner->Driver = driver;
        owner->Devices = 0;
        owner->Unloading = FALSE;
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
        status = unlinkControl(control);
        if (NT_SUCCESS(status) || status == STATUS_OBJECT_NAME_NOT_FOUND) {
            deleteControl(control);
            status = STATUS_SUCCESS;
        }
    }
    KeReleaseMutex(&changes, FALSE);
    return status;
}

/* Let First Edition's NDIS interpret its own buffer descriptor. */
ULONG __stdcall WkN50BufferLength(PMDL buffer)
{
    PVOID va;
    unsigned len;

    NdisQueryBuffer(buffer, &va, &len);
    return len;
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
    return WkN51Initialize();
}
