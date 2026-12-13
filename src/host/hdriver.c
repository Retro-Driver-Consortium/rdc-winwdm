/* Driver objects for host-mapped drivers.
 *
 * NT 3.1 - 4.0 offer no IoCreateDriver. The host gives each hosted driver
 * its own DRIVER_OBJECT body placed behind a copy of the host driver's object
 * header, so dispatch through DeviceObject->DriverObject reaches the hosted
 * routines and object-manager reference counting on it stays harmless. Device
 * objects are created by the I/O manager for the host driver and then moved
 * to the hosted driver's device list. */
#include "host.h"
#include "hdevqueue.h"
#include "hpure.h"
#include "h600pure.h"
#include "../include/wk_boot.h"

NTKERNELAPI BOOLEAN NTAPI MmIsAddressValid(PVOID address);

#define HEADER_COPY 0x60

NTSTATUS NTAPI WhInvalidRequest(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

WH_DRIVER *WhDriverFromObject(PDRIVER_OBJECT object)
{
    WH_DRIVER *d;
    for (d = WhDrivers; d; d = d->Next) if (object && d->Object == object) return d;
    return NULL;
}

WH_DRIVER *WhHoldDriverIrp(PDEVICE_OBJECT device)
{
    WH_DRIVER *driver;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDriverFromObject(device->DriverObject);
    if (driver) WhUnloadHold(&driver->Rundown.PendingIrps, &driver->Rundown.IrpsUnknown);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return driver;
}

void WhDropDriverIrp(WH_DRIVER *driver, BOOLEAN pending)
{
    KIRQL old;
    BOOLEAN check;
    if (!driver) return;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (pending) driver->Rundown.IrpsUnknown = 1;
    WhUnloadDrop(&driver->Rundown.PendingIrps, &driver->Rundown.IrpsUnknown);
    check = driver->Ready && driver->Unload.Removed && !driver->Unload.Devices &&
        !driver->Rundown.IrpsUnknown && !driver->Rundown.PendingIrps;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (check) WhRequestUnload();
}

/* A callback published after the unload claim could run from a retired
 * image. Use the same lock for admission and the claim's snapshot. */
BOOLEAN WhHoldDriverCallback(PDRIVER_OBJECT object)
{
    WH_DRIVER *owner;
    if (!WhHoldDriverObjectWork(object, &owner)) return FALSE;
    return owner != NULL ||
        NT_SUCCESS(ObReferenceObjectByPointer(object, 0, NULL, KernelMode));
}

void WhReleaseDriverCallback(PDRIVER_OBJECT object)
{
    WH_DRIVER *driver;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDriverFromObject(object);
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (driver) WhDropDriverWork(driver);
    else ObDereferenceObject(object);
}

static WH_DRIVER *driverForRoutine(PVOID routine)
{
    WH_DRIVER *d;
    ULONG_PTR address = (ULONG_PTR)routine;
    for (d = WhDrivers; d; d = d->Next) {
        WH_MODULE *image = d->Image;
        if (image && address - (ULONG_PTR)image->Base < image->Size) return d;
    }
    return NULL;
}

WH_DRIVER *WhHoldDriverWork(PVOID routine)
{
    WH_DRIVER *d;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    d = driverForRoutine(routine);
    if (d) WhUnloadHold(&d->Rundown.Work, &d->Rundown.WorkUnknown);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return d;
}

/* Look up the synthetic object and reserve its mapping under the same
 * lock used to claim unload. An ordinary object needs no host pin. */
static BOOLEAN holdDriverObjectWork(PDRIVER_OBJECT object, BOOLEAN unloadWork, WH_DRIVER **owner)
{
    WH_DRIVER *driver;
    KIRQL old;
    *owner = NULL;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDriverFromObject(object);
    if (driver && Wh600CanHoldObjectOwner(driver->Image != NULL,
            driver->Image && driver->Image->Retiring, unloadWork)) {
        WhUnloadHold(&driver->Rundown.Work, &driver->Rundown.WorkUnknown);
        *owner = driver;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    return !driver || *owner != NULL;
}

BOOLEAN WhHoldDriverObjectWork(PDRIVER_OBJECT object, WH_DRIVER **owner)
{
    return holdDriverObjectWork(object, FALSE, owner);
}

BOOLEAN WhHoldIoObjectWork(PVOID object, WH_DRIVER **owner)
{
    /* The DDK gives both I/O object headers a leading SHORT Type.
     * Deleting a device releases its own image hold before the object
     * manager releases the work item's reference. */
    BOOLEAN device = (BOOLEAN)(*(PSHORT)object == IO_TYPE_DEVICE);
    PDRIVER_OBJECT driver = Wh600WorkDriverObject(device, object,
        device ? ((PDEVICE_OBJECT)object)->DriverObject : NULL);
    return holdDriverObjectWork(driver, TRUE, owner);
}

/* The caller holds WhGlobalLock through any other admission checks. */
BOOLEAN WhTryHoldDriverWorkLocked(PVOID routine, WH_DRIVER **owner)
{
    WH_DRIVER *d = driverForRoutine(routine);
    BOOLEAN allowed = !d || Wh600CanHoldObjectOwner(d->Image != NULL,
        d->Image && d->Image->Retiring, FALSE);
    if (allowed && d) WhUnloadHold(&d->Rundown.Work, &d->Rundown.WorkUnknown);
    *owner = allowed ? d : NULL;
    return allowed;
}

BOOLEAN WhTryHoldDriverWork(PVOID routine, WH_DRIVER **owner)
{
    BOOLEAN allowed;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    allowed = WhTryHoldDriverWorkLocked(routine, owner);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return allowed;
}

void WhDropDriverWork(WH_DRIVER *driver)
{
    KIRQL old;
    BOOLEAN check;
    if (!driver) return;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhUnloadDrop(&driver->Rundown.Work, &driver->Rundown.WorkUnknown);
    check = driver->Ready && driver->Unload.Removed && !driver->Unload.Devices && !driver->Rundown.Work;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (check) WhRequestUnload();
}

BOOLEAN WhHoldDriverRegistration(PDRIVER_OBJECT object)
{
    WH_DRIVER *driver;
    KIRQL old;
    BOOLEAN admitted = TRUE;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDriverFromObject(object);
    if (driver) {
        /* A detached image with a published object is being destroyed.
         * Unload already requires no registrations at every WDM level. */
        admitted = (BOOLEAN)WhRegistrationAdmit(driver->Image && driver->Image->Retiring,
            driver->Image == NULL);
        if (admitted) ++driver->Registrations;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (!driver) return NT_SUCCESS(ObReferenceObjectByPointer(object, 0, NULL, KernelMode));
    if (!admitted) WhLog("host: notification registration refused for retiring driver %p\n", object);
    return admitted;
}

void WhDropDriverRegistration(PDRIVER_OBJECT object)
{
    WH_DRIVER *driver;
    KIRQL old;
    BOOLEAN check = FALSE;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDriverFromObject(object);
    if (driver && driver->Registrations) {
        --driver->Registrations;
        check = driver->Ready && driver->Unload.Removed && !driver->Unload.Devices &&
            !driver->Rundown.Work;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (!driver) ObDereferenceObject(object);
    if (check) WhRequestUnload();
}

PDRIVER_OBJECT WhRealDriver(PDRIVER_OBJECT object)
{
    return WhDriverFromObject(object) ? WhHostDriver : object;
}

/* Number of MajorFunction entries in a driver object the I/O manager made.
 * NT 3.1's DRIVER_OBJECT is 0x90 bytes with 22 entries (IRP_MJ_SET_SECURITY
 * is its last major function); writing the 28 entries of later kernels ran
 * over the pool block that followed the host's driver object. */
ULONG WhMajorFunctions(PDRIVER_OBJECT object)
{
    ULONG size = (USHORT)object->Size, n;
    if (size <= FIELD_OFFSET(DRIVER_OBJECT, MajorFunction)) return 0;
    n = (size - FIELD_OFFSET(DRIVER_OBJECT, MajorFunction)) / sizeof(PVOID);
    return n > IRP_MJ_MAXIMUM_FUNCTION + 1u ? IRP_MJ_MAXIMUM_FUNCTION + 1u : n;
}

/* A driver object body of the current DDK size behind a copy of the host's
 * object header. Every major function is set, so IRPs the old I/O managers
 * do not know (IRP_MJ_POWER, IRP_MJ_SYSTEM_CONTROL, IRP_MJ_PNP) can be sent
 * to devices that belong to it. */
static PDRIVER_OBJECT newObject(PUNICODE_STRING name, PVOID start, ULONG size, PDRIVER_DISPATCH dispatch, PVOID *blockOut)
{
    PUCHAR block, header = (PUCHAR)WhHostDriver - HEADER_COPY;
    PDRIVER_OBJECT object;
    PDRIVER_EXTENSION extension;
    PLONG count;
    ULONG i, copy = (USHORT)WhHostDriver->Size;
    block = WhAlloc(NonPagedPool, HEADER_COPY + sizeof(DRIVER_OBJECT) + sizeof(DRIVER_EXTENSION) + 64);
    if (!block) return NULL;
    if (MmIsAddressValid(header) && MmIsAddressValid(header + HEADER_COPY - 1)) WhCopy(block, header, HEADER_COPY);
    object = (PDRIVER_OBJECT)(block + HEADER_COPY);
    extension = (PDRIVER_EXTENSION)(object + 1);
    WhCopy(object, WhHostDriver, copy < sizeof(*object) ? copy : sizeof(*object));
    object->Size = sizeof(*object);
    /* OBJECT_HEADER.PointerCount precedes the body by 0x18 bytes on NT 3.x/4.0. */
    count = (PLONG)((PUCHAR)object - 0x18);
    if (*count > 0 && *count < 0x10000) *count += 0x100000;
    object->DeviceObject = NULL;
    object->Flags = 0;
    object->DriverStart = start;
    object->DriverSize = size;
    object->DriverSection = NULL;
    object->DriverExtension = extension;
    object->DriverName = *name;
    object->HardwareDatabase = WhHostDriver->HardwareDatabase;
    object->FastIoDispatch = NULL;
    object->DriverInit = NULL;
    object->DriverStartIo = NULL;
    object->DriverUnload = NULL;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = dispatch;
    extension->DriverObject = object;
    extension->AddDevice = NULL;
    extension->Count = 0;
    *blockOut = block;
    return object;
}

NTSTATUS WhCreateDriver(WH_DRIVER *driver)
{
    PDRIVER_OBJECT object = newObject(&driver->DriverName, driver->Image->Base, driver->Image->Size,
                                      WhInvalidRequest, &driver->ObjectBlock);
    if (!object) return STATUS_INSUFFICIENT_RESOURCES;
    RtlInitUnicodeString(&object->DriverExtension->ServiceKeyName, driver->Service);
    driver->Object = object;
    return STATUS_SUCCESS;
}

void WhDestroyDriver(WH_DRIVER *driver)
{
    WH_EXTENSION *extension;
    PVOID block;
    KIRQL old;
    WhReleaseDetectionClaims(driver->Object, NULL);
    WhXpDropReinit(driver->Object);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    extension = driver->Extensions;
    block = driver->ObjectBlock;
    driver->Object = NULL;
    driver->ObjectBlock = NULL;
    driver->Extensions = NULL;
    driver->Devices = 0;
    KeReleaseSpinLock(&WhGlobalLock, old);
    while (extension) {
        WH_EXTENSION *next = extension->Next;
        WhFree(extension);
        extension = next;
    }
    WhFree(block);
}

/* The owner of the host's physical device objects: PnP and power IRPs to a
 * PDO must find a dispatch routine even where the kernel's own driver object
 * ends before IRP_MJ_PNP (NT 3.1). */
PDRIVER_OBJECT WhBusDriver;

NTSTATUS WhCreateBusDriver(PDRIVER_DISPATCH dispatch)
{
    static UNICODE_STRING name;
    PVOID block;
    RtlInitUnicodeString(&name, L"\\Driver\\WdmHostBus");
    WhBusDriver = newObject(&name, WhHostDriver->DriverStart, WhHostDriver->DriverSize, dispatch, &block);
    return WhBusDriver ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

/* Moves a device the I/O manager created for the host driver to another
 * (host-made) driver object's device list. */
void WhAdoptDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT device)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    {
        PDEVICE_OBJECT *link = &WhHostDriver->DeviceObject;
        WH_DRIVER *driver = WhDriverFromObject(object);
        while (*link && *link != device) link = &(*link)->NextDevice;
        if (*link) *link = device->NextDevice;
        device->NextDevice = object->DeviceObject;
        object->DeviceObject = device;
        device->DriverObject = object;
        if (driver) {
            /* An NT device can retain its driver pointer after deletion was
             * requested. Native dispatch can enter it without a host thunk. */
            driver->Rundown.ReferencesUnknown = 1;
            driver->Rundown.IrpsUnknown = 1;
            WhUnloadHold(&driver->Rundown.DeviceObjects, &driver->Rundown.ReferencesUnknown);
        }
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
}

/* Pool memory with an object header in front, for objects the host makes
 * that drivers dereference (callback objects): a copy of the host driver
 * object's header with its pointer count raised, as for hosted driver
 * objects, so that ObDereferenceObject never takes it to zero. */
PVOID WhObjectBody(ULONG size)
{
    PUCHAR block, header = (PUCHAR)WhHostDriver - HEADER_COPY;
    PLONG count;
    block = WhAlloc(NonPagedPool, HEADER_COPY + size);
    if (!block) return NULL;
    WhZero(block, HEADER_COPY + size);
    if (MmIsAddressValid(header) && MmIsAddressValid(header + HEADER_COPY - 1)) WhCopy(block, header, HEADER_COPY);
    count = (PLONG)(block + HEADER_COPY - 0x18);
    if (*count > 0 && *count < 0x10000) *count += 0x100000;
    else *count = 0x100000;
    return block + HEADER_COPY;
}

#define WH_AUTOGENERATED_NAME 0x00000080   /* FILE_AUTOGENERATED_DEVICE_NAME, Windows 2000 */

/* IoCreateDevice for hosted drivers. The device is made by the host's driver
 * object and moved to the hosted one's; its name is recorded for the PnP
 * manager's services (hbus.c). FILE_AUTOGENERATED_DEVICE_NAME, which
 * Windows 2000's bus drivers give their child PDOs, is unknown to NT 3.1 -
 * 4.0: the host makes the name itself, in the form Windows 2000 uses. */
NTSTATUS NTAPI WhIoCreateDevice(PDRIVER_OBJECT object, ULONG extensionSize, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    static LONG autoNumber;
    WH_DRIVER *driver = WhDriverFromObject(object);
    WCHAR made[32];
    UNICODE_STRING generated;
    NTSTATUS status;
    ULONG extraAt, totalExtension;
    if (!WhStartLayout(extensionSize, &extraAt, &totalExtension)) return STATUS_INVALID_PARAMETER;
    if ((characteristics & WH_AUTOGENERATED_NAME) && (!name || !name->Length)) {
        WhWcsCopy(made, L"\\Device\\", 32);
        WhWcsAppendHex(made, (ULONG)WhInterlockedAdd(&autoNumber, 1), 8, 32);
        RtlInitUnicodeString(&generated, made);
        name = &generated;
    }
    characteristics &= ~WH_AUTOGENERATED_NAME;
    status = IoCreateDevice(driver ? WhHostDriver : object, totalExtension, name, type, characteristics, exclusive, device);
    if (!NT_SUCCESS(status)) return status;
    WhStartRecord(*device, (DQ_START *)((PUCHAR)(*device)->DeviceExtension + extraAt));
    if (!driver) return status;
    WhAdoptDevice(object, *device);
    if (name && name->Length) {
        WCHAR copy[48];
        const WH_WCHAR *port;
        ULONG bytes = name->Length < sizeof(copy) ? name->Length : sizeof(copy) - sizeof(WCHAR);
        WhCopy(copy, name->Buffer, bytes);
        copy[bytes / sizeof(WCHAR)] = 0;
        /* A shared port can be made in DriverEntry before any node exists.
         * Keep the role even if the provider is later closed or deleted. */
        port = type == FILE_DEVICE_CONTROLLER ?
            WhIdSuffix(copy, "\\device\\scsiport") : NULL;
        if (port || WhIdEqual((const WH_WCHAR *)copy, (const WH_WCHAR *)WK_BOOT_PROVIDER_NAME))
            WK_XCHG(&driver->ShutdownStorageRole, 1);
        if (name->Length < sizeof(copy) && WhBootPortNumbered(port))
            WK_XCHG(&driver->BootScsiPort, 1);
        if (name->Length < 47 * sizeof(WCHAR))
            WhRecordDeviceName(*device, copy);
    }
    return status;
}
