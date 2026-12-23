/* PortCls adapter driver support: driver and device initialization, the
 * IRP dispatcher, subdevice and physical connection registration, power
 * management and the miscellaneous Pc* services. */
#include "pcint.h"

typedef struct {
    LIST_ENTRY Link;
    PC_IO_TIMER Routine;
    PVOID Context;
} PC_TIMEOUT;

static void setTimeoutActive(PC_DEVICE *dev, BOOLEAN active, BOOLEAN remove);
static NTSTATUS removeAdapter(PC_DEVICE *dev, PIRP irp);

#ifndef WK_PCLIB
#include "hdevqueue.h"

void WhPortClsSurprise(PVOID adapter, PCWSTR nodeName)
{
    PC_DEVICE *dev = adapter;
    LIST_ENTRY done;
    InitializeListHead(&done);
    WhWaitForSingleObject(&dev->FilesLock, Executive, KernelMode, FALSE, NULL);
    setTimeoutActive(dev, FALSE, TRUE);
    WhDisableDeviceInterfaces(nodeName);
    PcDrainRemovedPins(dev, &done);
    KeSetEvent(&dev->FilesLock, IO_NO_INCREMENT, FALSE);
    PcFinishStreamIrps(&done);
}
#endif


PC_DEVICE *PcDeviceFromFdo(PDEVICE_OBJECT fdo)
{
    PC_DEVICE *dev;
    if (!fdo || !fdo->DeviceExtension) return NULL;
    dev = *(PC_DEVICE **)fdo->DeviceExtension;
    if (!dev || ((PULONG)fdo->DeviceExtension)[1] != PC_TAG_DEVICE || dev->Tag != PC_TAG_DEVICE) return NULL;
    return dev;
}

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* The system does not hold a removal back for a power request, nor for the
 * others that may come at any time, so the adapter does (design record 0185,
 * section 1.4): a request is passed to the device below, or worked on with
 * the adapter's power object, only between enterLower and leaveLower, and
 * the removal lets no more in and waits for those inside before it detaches.
 * Each leaveLower is in a __finally: an exception that unwinds out of the
 * driver below or of the power object gives the admission back too, or the
 * removal would wait for ever. */
static BOOLEAN enterLower(PC_DEVICE *dev)
{
    BOOLEAN admitted;
    KIRQL old;
    KeAcquireSpinLock(&dev->LowerLock, &old);
    admitted = (BOOLEAN)!dev->LowerClosed;
    if (admitted) ++dev->LowerCalls;
    KeReleaseSpinLock(&dev->LowerLock, old);
    return admitted;
}

static void leaveLower(PC_DEVICE *dev)
{
    KIRQL old;
    KeAcquireSpinLock(&dev->LowerLock, &old);
    if (!--dev->LowerCalls && dev->LowerClosed) KeSetEvent(&dev->LowerIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&dev->LowerLock, old);
}

static void closeLower(PC_DEVICE *dev)
{
    BOOLEAN wait;
    KIRQL old;
    KeAcquireSpinLock(&dev->LowerLock, &old);
    dev->LowerClosed = TRUE;
    wait = (BOOLEAN)(dev->LowerCalls != 0);
    KeReleaseSpinLock(&dev->LowerLock, old);
    if (wait) WhWaitForSingleObject(&dev->LowerIdle, Executive, KernelMode, FALSE, NULL);
}

/* The caller completes the IRP, refused or not. */
static NTSTATUS forwardSync(PC_DEVICE *dev, PIRP irp)
{
    NTSTATUS status;
    if (!enterLower(dev)) return irp->IoStatus.Status = STATUS_DELETE_PENDING;
    __try {
        IoCopyCurrentIrpStackLocationToNext(irp);
        status = WhCallSync(dev->Next, irp);
    } __finally {
        leaveLower(dev);
    }
    return status;
}

static NTSTATUS passDown(PC_DEVICE *dev, PIRP irp)
{
    IoSkipCurrentIrpStackLocation(irp);
    return WhCallDriver(dev->Next, irp);
}

static NTSTATUS forward(PC_DEVICE *dev, PIRP irp)
{
    NTSTATUS status;
    if (!enterLower(dev)) return complete(irp, STATUS_DELETE_PENDING, 0);
    __try {
        status = passDown(dev, irp);
    } __finally {
        leaveLower(dev);
    }
    return status;
}

static void setPower(PC_DEVICE *dev, DEVICE_POWER_STATE state)
{
    POWER_STATE s;
    if (dev->PowerState == state) return;
    s.DeviceState = state;
    if (dev->Power) dev->Power->lpVtbl->PowerChangeState(dev->Power, s);
    dev->PowerState = state;
}

static NTSTATUS dispatchPnp(PC_DEVICE *dev, PIRP irp, PIO_STACK_LOCATION s)
{
    NTSTATUS status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        PRESOURCELIST list;
        status = forwardSync(dev, irp);
        if (!NT_SUCCESS(status)) return complete(irp, status, 0);
        status = PcNewResourceList(&list, NULL, NonPagedPool, s->Parameters.StartDevice.AllocatedResourcesTranslated,
                                   s->Parameters.StartDevice.AllocatedResources);
        if (!NT_SUCCESS(status)) return complete(irp, status, 0);
        dev->Resources = list;
        dev->PowerState = PowerDeviceD0;
        WhLog("portcls: StartDevice with %u resources\n", list->lpVtbl->NumberOfEntries(list));
        status = dev->Start(dev->Fdo, irp, list);
        WhLog("portcls: StartDevice -> %x, %u subdevice(s)\n", status, dev->SubCount);
        if (NT_SUCCESS(status)) setTimeoutActive(dev, TRUE, FALSE);
        return complete(irp, status, 0);
    }
    case IRP_MN_REMOVE_DEVICE:
        return removeAdapter(dev, irp);
    case IRP_MN_STOP_DEVICE:
        setTimeoutActive(dev, FALSE, FALSE);
        irp->IoStatus.Status = STATUS_SUCCESS;
        return forward(dev, irp);
    case IRP_MN_SURPRISE_REMOVAL:
        setTimeoutActive(dev, FALSE, TRUE);
        irp->IoStatus.Status = STATUS_SUCCESS;
        return forward(dev, irp);
    case IRP_MN_QUERY_STOP_DEVICE: case IRP_MN_QUERY_REMOVE_DEVICE: case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
        irp->IoStatus.Status = STATUS_SUCCESS;
        return forward(dev, irp);
    default:
        return forward(dev, irp);
    }
}

static NTSTATUS dispatchPower(PC_DEVICE *dev, PIRP irp, PIO_STACK_LOCATION s)
{
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN refused = FALSE;
    if (!enterLower(dev)) return complete(irp, STATUS_DELETE_PENDING, 0);
    __try {
        if (s->MinorFunction == IRP_MN_SET_POWER && s->Parameters.Power.Type == DevicePowerState)
            setPower(dev, s->Parameters.Power.State.DeviceState);
        if (s->MinorFunction == IRP_MN_QUERY_POWER && dev->Power && s->Parameters.Power.Type == DevicePowerState) {
            status = dev->Power->lpVtbl->QueryPowerChangeState(dev->Power, s->Parameters.Power.State);
            refused = (BOOLEAN)!NT_SUCCESS(status);
        }
        if (!refused) {
            irp->IoStatus.Status = STATUS_SUCCESS;
            status = passDown(dev, irp);
        }
    } __finally {
        leaveLower(dev);
    }
    return refused ? complete(irp, status, 0) : status;
}

static BOOLEAN sameName(PCWSTR a, PCWSTR b, ULONG chars)
{
    ULONG i;
    for (i = 0; i < chars; ++i) {
        WCHAR x = a[i], y = b[i];
        if (!y) return FALSE;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return FALSE;
    }
    return b[chars] == 0;
}

static NTSTATUS dispatchCreate(PC_DEVICE *dev, PIRP irp, PIO_STACK_LOCATION s)
{
    PFILE_OBJECT file = s->FileObject;
    UNICODE_STRING name = file->FileName;
    ULONG i;
    if (file->RelatedFileObject && file->RelatedFileObject->FsContext) {
        PC_FILTER *filter = file->RelatedFileObject->FsContext;
        if (filter->Type == PC_OBJ_PIN) {
            /* Clocks and allocators are opened relative to a pin. */
            if (PcIsClockCreate(file)) return PcClockCreate((PC_PIN *)filter, file);
            if (PcIsAllocatorCreate(file)) return PcAllocatorCreate((PC_PIN *)filter, file);
            return STATUS_OBJECT_NAME_NOT_FOUND;
        }
        if (filter->Type == PC_OBJ_MIXCLIENT) return STATUS_OBJECT_NAME_NOT_FOUND;
        if (filter->Type != PC_OBJ_FILTER) return STATUS_INVALID_DEVICE_REQUEST;
        return PcPinCreate(filter, irp, file);
    }
    if (name.Length && name.Buffer[0] == L'\\') { ++name.Buffer; name.Length -= 2; }
    for (i = 0; i < dev->SubCount; ++i)
        if (sameName(name.Buffer, dev->Sub[i].Name, name.Length / 2u))
            return PcFilterCreate(dev->Sub[i].Port, irp, file);
    WhLog("portcls: no subdevice %wZ\n", &file->FileName);
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS NTAPI PcDispatchIrp(PDEVICE_OBJECT device, PIRP irp)
{
    PC_DEVICE *dev;
    PIO_STACK_LOCATION s;
    if (!irp) return STATUS_INVALID_PARAMETER;
    if (!device) return complete(irp, STATUS_INVALID_PARAMETER, irp->IoStatus.Information);
    dev = PcDeviceFromFdo(device);
    if (!dev) return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    s = IoGetCurrentIrpStackLocation(irp);
    switch (s->MajorFunction) {
    case IRP_MJ_PNP: return dispatchPnp(dev, irp, s);
    case IRP_MJ_POWER: return dispatchPower(dev, irp, s);
    case IRP_MJ_SYSTEM_CONTROL: return forward(dev, irp);
    case IRP_MJ_CREATE: case IRP_MJ_CLOSE: case IRP_MJ_CLEANUP: {
        NTSTATUS status = STATUS_SUCCESS;
#ifndef WK_PCLIB
        WhWaitForSingleObject(&dev->FilesLock, Executive, KernelMode, FALSE, NULL);
#endif
        if (s->MajorFunction == IRP_MJ_CREATE)
            status = dev->Removed ? STATUS_DEVICE_REMOVED : dispatchCreate(dev, irp, s);
        else if (s->MajorFunction == IRP_MJ_CLOSE)
            status = PcObjectClose(irp, s->FileObject);
        else PcObjectCleanup(s->FileObject);
#ifndef WK_PCLIB
        KeSetEvent(&dev->FilesLock, IO_NO_INCREMENT, FALSE);
#endif
        return complete(irp, status, 0);
    }
    case IRP_MJ_FLUSH_BUFFERS: return complete(irp, dev->Removed ? STATUS_DEVICE_REMOVED : STATUS_SUCCESS, 0);
    case IRP_MJ_DEVICE_CONTROL:
        if (dev->Removed) return complete(irp, STATUS_DEVICE_REMOVED, 0);
        if (!s->FileObject || !s->FileObject->FsContext) return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
        return PcObjectIoctl(irp, s->FileObject);
    default:
        return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }
}

/* ------------------------------------------------------------- exports */

PC_EXPORT NTSTATUS NTAPI x_PcInitializeAdapterDriver(PDRIVER_OBJECT driver, PUNICODE_STRING path, PC_ADD_DEVICE add)
{
    (void)path;
    WhLog("portcls: x_PcInitializeAdapterDriver %p\n", driver);
    driver->DriverExtension->AddDevice = (PDRIVER_ADD_DEVICE)add;
    driver->MajorFunction[IRP_MJ_CREATE] = PcDispatchIrp;
    driver->MajorFunction[IRP_MJ_CLOSE] = PcDispatchIrp;
    driver->MajorFunction[IRP_MJ_CLEANUP] = PcDispatchIrp;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = PcDispatchIrp;
    driver->MajorFunction[IRP_MJ_FLUSH_BUFFERS] = PcDispatchIrp;
    driver->MajorFunction[IRP_MJ_PNP] = PcDispatchIrp;
    driver->MajorFunction[IRP_MJ_POWER] = PcDispatchIrp;
    driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = PcDispatchIrp;
    return STATUS_SUCCESS;
}

static void armIoTimer(PC_DEVICE *dev)
{
    LARGE_INTEGER due;
    due.QuadPart = -10000000;
    KeSetTimer(&dev->IoTimer, due, &dev->IoTimerDpc);
}

static void setTimeoutActive(PC_DEVICE *dev, BOOLEAN active, BOOLEAN remove)
{
    LIST_ENTRY retired, *entry;
    KIRQL old;
    InitializeListHead(&retired);
    KeAcquireSpinLock(&dev->TimerLock, &old);
    dev->Started = active && !dev->Removed;
    if (remove) {
        dev->Removed = TRUE;
        while (!IsListEmpty(&dev->Timers)) {
            entry = RemoveHeadList(&dev->Timers);
            InsertTailList(&retired, entry);
        }
    }
    if (dev->Started && !IsListEmpty(&dev->Timers)) armIoTimer(dev);
    else {
        KeCancelTimer(&dev->IoTimer);
        KeRemoveQueueDpc(&dev->IoTimerDpc);
    }
    KeReleaseSpinLock(&dev->TimerLock, old);
    while (!IsListEmpty(&retired)) {
        entry = RemoveHeadList(&retired);
        WhFree(CONTAINING_RECORD(entry, PC_TIMEOUT, Link));
    }
}

static NTSTATUS removeAdapter(PC_DEVICE *dev, PIRP irp)
{
    NTSTATUS status;
    setTimeoutActive(dev, FALSE, TRUE);
    closeLower(dev);
    status = passDown(dev, irp);
    IoDetachDevice(dev->Next);
    /* The lower remove dispatch can register another timeout while the
     * adapter still exists. Retire those records before teardown ends. */
    setTimeoutActive(dev, FALSE, TRUE);
    return status;
}

static VOID NTAPI ioTimerDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PC_DEVICE *dev = context;
    LIST_ENTRY *entry;
    KIRQL old;
    (void)dpc; (void)a; (void)b;
    /* Unregister runs at PASSIVE_LEVEL and cannot return during a callback. */
    KeAcquireSpinLock(&dev->TimerLock, &old);
    if (dev->Started) {
        for (entry = dev->Timers.Flink; entry != &dev->Timers; entry = entry->Flink) {
            PC_TIMEOUT *timer = CONTAINING_RECORD(entry, PC_TIMEOUT, Link);
            timer->Routine(dev->Fdo, timer->Context);
        }
        if (!IsListEmpty(&dev->Timers)) armIoTimer(dev);
    }
    KeReleaseSpinLock(&dev->TimerLock, old);
}

PC_EXPORT NTSTATUS NTAPI x_PcAddAdapterDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo, PC_START_DEVICE start,
                                         ULONG maxObjects, ULONG extensionSize)
{
    PDEVICE_OBJECT fdo;
    PC_DEVICE *dev;
    NTSTATUS status;
    if (extensionSize < PORT_CLASS_DEVICE_EXTENSION_SIZE) extensionSize = PORT_CLASS_DEVICE_EXTENSION_SIZE;
    dev = WhAlloc(NonPagedPool, sizeof(*dev));
    if (!dev) return STATUS_INSUFFICIENT_RESOURCES;
    status = WhIoCreateDevice(driver, extensionSize, NULL, FILE_DEVICE_KS, 0, FALSE, &fdo);
    if (!NT_SUCCESS(status)) { WhFree(dev); return status; }
    WhZero(fdo->DeviceExtension, extensionSize);
    *(PC_DEVICE **)fdo->DeviceExtension = dev;
    ((PULONG)fdo->DeviceExtension)[1] = PC_TAG_DEVICE;
    dev->Tag = PC_TAG_DEVICE;
    dev->Fdo = fdo;
    dev->Pdo = pdo;
    dev->Start = start;
    dev->MaxObjects = maxObjects;
    dev->PowerState = PowerDeviceD3;
#ifndef WK_PCLIB
    KeInitializeEvent(&dev->FilesLock, SynchronizationEvent, TRUE);
    InitializeListHead(&dev->Pins);
#endif
    KeInitializeSpinLock(&dev->LowerLock);
    KeInitializeEvent(&dev->LowerIdle, NotificationEvent, FALSE);
    KeInitializeSpinLock(&dev->TimerLock);
    InitializeListHead(&dev->Timers);
    KeInitializeTimer(&dev->IoTimer);
    KeInitializeDpc(&dev->IoTimerDpc, ioTimerDpc, dev);
    {
        typedef PDEVICE_OBJECT (NTAPI *ATTACH)(PDEVICE_OBJECT, PDEVICE_OBJECT);
        ATTACH attach = (ATTACH)WhResolveImport("ntoskrnl.exe", "IoAttachDeviceToDeviceStack");
        dev->Next = attach ? attach(fdo, pdo) : NULL;
    }
    if (!dev->Next) { WhIoDeleteDevice(fdo); WhFree(dev); return STATUS_NO_SUCH_DEVICE; }
#ifndef WK_PCLIB
    WhRecordPortCls(fdo, dev);
#endif
    fdo->StackSize = (CCHAR)(dev->Next->StackSize + 1);
    fdo->Flags |= DO_DIRECT_IO | DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    WhLog("portcls: x_PcAddAdapterDevice fdo %p on %p, %u subdevices\n", fdo, pdo, maxObjects);
    return STATUS_SUCCESS;
}

PC_EXPORT NTSTATUS NTAPI x_PcRegisterSubdevice(PDEVICE_OBJECT fdo, PWCHAR name, PUNKNOWN unknown)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    PC_PORT *port = PcPortFromUnknown(unknown);
    ULONG i;
    if (!dev || !name || !port) { WhLog("portcls: x_PcRegisterSubdevice rejected\n"); return STATUS_INVALID_PARAMETER; }
    if (dev->SubCount >= PC_MAX_SUBDEVICES) return STATUS_INSUFFICIENT_RESOURCES;
    i = dev->SubCount++;
    WhWcsCopy(dev->Sub[i].Name, name, 32);
    WhWcsCopy(port->Name, name, 32);
    dev->Sub[i].Port = port;
    dev->Sub[i].Unknown = unknown;
    unknown->lpVtbl->AddRef(unknown);
    WhLog("portcls: subdevice %S registered (%u pins, %u nodes)\n", name,
          port->Description ? port->Description->PinCount : 0, port->Description ? port->Description->NodeCount : 0);
    return PcRegisterPortInterfaces(dev, port, name);
}

static NTSTATUS addConnection(PDEVICE_OBJECT fdo, PUNKNOWN from, ULONG fromPin, PUNKNOWN to, ULONG toPin)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    PC_CONNECTION *c;
    if (!dev) return STATUS_INVALID_PARAMETER;
    if (dev->ConnectionCount >= PC_MAX_CONNECTIONS) return STATUS_INSUFFICIENT_RESOURCES;
    c = &dev->Connections[dev->ConnectionCount++];
    c->From = from; c->FromPin = fromPin; c->To = to; c->ToPin = toPin;
    WhLog("portcls: physical connection pin %u -> pin %u\n", fromPin, toPin);
    return STATUS_SUCCESS;
}

PC_EXPORT NTSTATUS NTAPI x_PcRegisterPhysicalConnection(PDEVICE_OBJECT fdo, PUNKNOWN from, ULONG fromPin, PUNKNOWN to, ULONG toPin)
{
    return addConnection(fdo, from, fromPin, to, toPin);
}

PC_EXPORT NTSTATUS NTAPI x_PcRegisterPhysicalConnectionToExternal(PDEVICE_OBJECT fdo, PUNKNOWN from, ULONG fromPin,
                                                             PUNICODE_STRING to, ULONG toPin)
{
    (void)to;
    return addConnection(fdo, from, fromPin, NULL, toPin);
}

PC_EXPORT NTSTATUS NTAPI x_PcRegisterPhysicalConnectionFromExternal(PDEVICE_OBJECT fdo, PUNICODE_STRING from, ULONG fromPin,
                                                               PUNKNOWN to, ULONG toPin)
{
    (void)from;
    return addConnection(fdo, NULL, fromPin, to, toPin);
}

PC_EXPORT NTSTATUS NTAPI x_PcRegisterAdapterPowerManagement(PUNKNOWN unknown, PVOID fdo)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    PADAPTERPOWERMANAGEMENT power;
    NTSTATUS status;
    if (!dev || !unknown) return STATUS_INVALID_PARAMETER;
    status = unknown->lpVtbl->QueryInterface(unknown, &IID_IAdapterPowerManagement, (PVOID *)&power);
    if (NT_SUCCESS(status)) { if (dev->Power) dev->Power->lpVtbl->Release(dev->Power); dev->Power = power; }
    WhLog("portcls: adapter power management %x\n", status);
    return status;
}

PC_EXPORT NTSTATUS NTAPI x_PcRequestNewPowerState(PDEVICE_OBJECT fdo, DEVICE_POWER_STATE state)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    if (!dev) return STATUS_INVALID_PARAMETER;
    setPower(dev, state);
    return STATUS_SUCCESS;
}

PC_EXPORT NTSTATUS NTAPI x_PcGetDeviceProperty(PVOID fdo, DEVICE_REGISTRY_PROPERTY property, ULONG length, PVOID buffer, PULONG result)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    return WhIoGetDeviceProperty(dev ? dev->Pdo : fdo, property, length, buffer, result);
}

PC_EXPORT NTSTATUS NTAPI x_PcCompleteIrp(PDEVICE_OBJECT device, PIRP irp, NTSTATUS status)
{
    (void)device;
    if (status == STATUS_PENDING) { IoMarkIrpPending(irp); return status; }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

PC_EXPORT NTSTATUS NTAPI x_PcForwardIrpSynchronous(PDEVICE_OBJECT fdo, PIRP irp)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    if (!dev) return STATUS_INVALID_PARAMETER;
    return forwardSync(dev, irp);
}

static PC_TIMEOUT *findTimeout(PC_DEVICE *dev, PC_IO_TIMER routine, PVOID context)
{
    LIST_ENTRY *entry;
    for (entry = dev->Timers.Flink; entry != &dev->Timers; entry = entry->Flink) {
        PC_TIMEOUT *timer = CONTAINING_RECORD(entry, PC_TIMEOUT, Link);
        if (timer->Routine == routine && timer->Context == context) return timer;
    }
    return NULL;
}

PC_EXPORT NTSTATUS NTAPI x_PcRegisterIoTimeout(PDEVICE_OBJECT fdo, PC_IO_TIMER routine, PVOID context)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    PC_TIMEOUT *timer;
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;
    if (!dev || !routine) return STATUS_INVALID_PARAMETER;
    timer = WhAlloc(NonPagedPool, sizeof(*timer));
    if (!timer) return STATUS_INSUFFICIENT_RESOURCES;
    timer->Routine = routine;
    timer->Context = context;
    KeAcquireSpinLock(&dev->TimerLock, &old);
    if (findTimeout(dev, routine, context)) status = STATUS_UNSUCCESSFUL;
    else {
        if (dev->Started && IsListEmpty(&dev->Timers)) armIoTimer(dev);
        InsertTailList(&dev->Timers, &timer->Link);
    }
    KeReleaseSpinLock(&dev->TimerLock, old);
    if (!NT_SUCCESS(status)) WhFree(timer);
    return status;
}

PC_EXPORT NTSTATUS NTAPI x_PcUnregisterIoTimeout(PDEVICE_OBJECT fdo, PC_IO_TIMER routine, PVOID context)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    PC_TIMEOUT *timer;
    KIRQL old;
    if (!dev || !routine) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&dev->TimerLock, &old);
    timer = findTimeout(dev, routine, context);
    if (timer) {
        RemoveEntryList(&timer->Link);
        if (IsListEmpty(&dev->Timers)) {
            KeCancelTimer(&dev->IoTimer);
            KeRemoveQueueDpc(&dev->IoTimerDpc);
        }
    }
    KeReleaseSpinLock(&dev->TimerLock, old);
    if (!timer) return STATUS_NOT_FOUND;
    WhFree(timer);
    return STATUS_SUCCESS;
}

PC_EXPORT NTSTATUS NTAPI x_PcNewPort(PPORT *out, REFCLSID id)
{
    NTSTATUS status = PcCreatePort(out, id);
    WhLog("portcls: x_PcNewPort %G -> %x\n", id, status);
    return status;
}

PC_EXPORT NTSTATUS NTAPI x_PcNewMiniport(PMINIPORT *out, REFCLSID id)
{
    /* The Microsoft UART (MPU-401) miniport is pcmidi.c; the FM synthesizer and the
     * DirectMusic miniports are not part of the host. */
    static const GUID uart = {0xb4c90ae1, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
    NTSTATUS status;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (PcGuidEqual(id, &uart)) {
        status = PcNewUartMiniport(out);
        WhLog("portcls: x_PcNewMiniport UART -> %x\n", status);
        return status;
    }
    WhLog("portcls: x_PcNewMiniport %G not available\n", id);
    return STATUS_INVALID_PARAMETER;
}

PC_EXPORT NTSTATUS NTAPI x_PcNewRegistryKeyExport(PREGISTRYKEY *out, PUNKNOWN outer, ULONG type, ACCESS_MASK access,
    PVOID device, PVOID subdevice, POBJECT_ATTRIBUTES attributes, ULONG options, PULONG disposition)
{
    PC_DEVICE *dev = PcDeviceFromFdo(device);
    return PcNewRegistryKey(out, outer, type, access, dev ? (PVOID)dev->Pdo : device, subdevice, attributes, options, disposition);
}

/* Digital rights management as XP SP3 DRMK.SYS answers it (record 0106).
 * DRMK keeps IDs handed out by a DRM content source below 0x80000000 and
 * mixed IDs from 0x80000001 up. NT 3.1-4.0 and Windows 95 have no DRM
 * source, so a driver can only see ID 0, IDs it never got from a source
 * and mixed IDs made here; each is answered as DRMK answers it. */
#define PC_DRM_HIGH 0x80000000UL
#define PC_DRM_UNKNOWN ((NTSTATUS)0x800000cdUL)
#define PC_DRM_NO_HANDLER ((NTSTATUS)0x80000073UL)
#define PC_DRM_DEPTH 32

typedef struct PC_DRM_MIX {
    struct PC_DRM_MIX *Next;
    ULONG Id, Count;
    ULONG Parts[1];                    /* the nonzero input IDs, in order */
} PC_DRM_MIX;

static KSPIN_LOCK drmLock;
static PC_DRM_MIX *drmMixes;
static ULONG drmNextId = PC_DRM_HIGH + 1;

/* Caller holds drmLock. */
static PC_DRM_MIX *drmFindMix(ULONG id)
{
    PC_DRM_MIX *mix;
    for (mix = drmMixes; mix; mix = mix->Next)
        if (mix->Id == id) return mix;
    return NULL;
}

/* DRMK RVA 466c with drmLock held: ID 0 and an ID below 0x80000000 that
 * no source registered are unrestricted; an unknown mixed ID sets both
 * restrictions and answers 0x800000cd; a mixed ID resolves its parts now,
 * so a part destroyed since counts as unknown. DRMK has no depth bound; a
 * cycle (a mix naming an ID created later) is cut here as unknown. */
static NTSTATUS drmRights(ULONG id, PDRMRIGHTS rights, ULONG depth)
{
    PC_DRM_MIX *mix;
    NTSTATUS status;
    ULONG i;
    if (id < PC_DRM_HIGH) return STATUS_SUCCESS;
    mix = depth < PC_DRM_DEPTH ? drmFindMix(id) : NULL;
    if (!mix) {
        rights->CopyProtect = TRUE;
        rights->DigitalOutputDisable = TRUE;
        return PC_DRM_UNKNOWN;
    }
    for (i = 0; i < mix->Count; ++i) {
        status = drmRights(mix->Parts[i], rights, depth + 1);
        if (status != STATUS_SUCCESS) return status;
    }
    return STATUS_SUCCESS;
}

/* DRMK RVA 49b0 with drmLock held, for a nonzero ID: a known mixed ID
 * accepts the handler (its parts have no source entry to take it); any
 * other ID has no entry and answers 0x80000073. */
static NTSTATUS drmAddHandler(ULONG id)
{
    return id >= PC_DRM_HIGH && drmFindMix(id) ? STATUS_SUCCESS : PC_DRM_NO_HANDLER;
}

/* DRMK RVA 3244. DRMK reads a NULL array unchecked; refused here. */
PC_EXPORT NTSTATUS NTAPI x_PcAddContentHandlers(ULONG id, PVOID *handlers, ULONG count)
{
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;
    ULONG i;
    if (!id) return STATUS_SUCCESS;
    if (count && !handlers) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&drmLock, &old);
    for (i = 0; i < count && NT_SUCCESS(status); ++i)
        if (handlers[i]) status = drmAddHandler(id);
    KeReleaseSpinLock(&drmLock, old);
    return status;
}

/* DRMK RVAs 3140 and 4dea: the inputs are not looked up; zero IDs are
 * dropped and the rest kept in order under the next mixed ID. DRMK reads
 * a NULL array with a nonzero count unchecked; refused here. */
PC_EXPORT NTSTATUS NTAPI x_PcCreateContentMixed(PULONG ids, ULONG count, PULONG mixed)
{
    PC_DRM_MIX *mix;
    KIRQL old;
    ULONG i, parts = 0;
    if (!ids || !mixed) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < count; ++i)
        if (ids[i]) ++parts;
    if (parts > (0xffffffffUL - sizeof(PC_DRM_MIX)) / sizeof(ULONG)) return STATUS_INSUFFICIENT_RESOURCES;
    mix = WhAlloc(NonPagedPool, sizeof(PC_DRM_MIX) + parts * sizeof(ULONG));
    if (!mix) return STATUS_INSUFFICIENT_RESOURCES;
    mix->Count = 0;
    for (i = 0; i < count; ++i)
        if (ids[i]) mix->Parts[mix->Count++] = ids[i];
    KeAcquireSpinLock(&drmLock, &old);
    if (drmNextId < PC_DRM_HIGH) {     /* all 2^31 mixed IDs used */
        KeReleaseSpinLock(&drmLock, old);
        WhFree(mix);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    mix->Id = drmNextId++;
    mix->Next = drmMixes;
    drmMixes = mix;
    *mixed = mix->Id;
    KeReleaseSpinLock(&drmLock, old);
    return STATUS_SUCCESS;
}

/* DRMK RVA 4f84: ID 0 succeeds, an unknown ID answers 0x800000cd. */
PC_EXPORT NTSTATUS NTAPI x_PcDestroyContent(ULONG id)
{
    PC_DRM_MIX **link, *mix;
    KIRQL old;
    if (!id) return STATUS_SUCCESS;
    KeAcquireSpinLock(&drmLock, &old);
    for (link = &drmMixes; *link && (*link)->Id != id; link = &(*link)->Next) ;
    mix = *link;
    if (mix) *link = mix->Next;
    KeReleaseSpinLock(&drmLock, old);
    if (!mix) return PC_DRM_UNKNOWN;
    WhFree(mix);
    return STATUS_SUCCESS;
}

/* DRMK RVAs 3204 and 495e: the rights are cleared, then resolved. DRMK
 * writes a NULL output unchecked; refused here. */
PC_EXPORT NTSTATUS NTAPI x_PcGetContentRights(ULONG id, PDRMRIGHTS rights)
{
    NTSTATUS status;
    KIRQL old;
    if (!rights) return STATUS_INVALID_PARAMETER;
    rights->CopyProtect = FALSE;
    rights->Reserved = 0;
    rights->DigitalOutputDisable = FALSE;
    KeAcquireSpinLock(&drmLock, &old);
    status = drmRights(id, rights, 0);
    KeReleaseSpinLock(&drmLock, old);
    return status;
}

PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToDeviceObject(ULONG id, PVOID reason, PDRMFORWARD info);
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToFileObject(ULONG id, PFILE_OBJECT file);
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToInterface(ULONG id, PUNKNOWN unknown, ULONG methods);

/* XP DDK drmk.h: property payload and callback order for SetContentId. */
typedef struct {
    KSPROPERTY Property;
    PVOID Context;
    NTSTATUS (NTAPI *AddHandlers)(ULONG, PVOID *, ULONG);
    NTSTATUS (NTAPI *CreateMixed)(PULONG, ULONG, PULONG);
    NTSTATUS (NTAPI *Destroy)(ULONG);
    NTSTATUS (NTAPI *ForwardDevice)(ULONG, PVOID, PDRMFORWARD);
    NTSTATUS (NTAPI *ForwardFile)(ULONG, PFILE_OBJECT);
    NTSTATUS (NTAPI *ForwardInterface)(ULONG, PUNKNOWN, ULONG);
    NTSTATUS (NTAPI *GetRights)(ULONG, PDRMRIGHTS);
} PC_DRM_PROPERTY;

/* DRMK RVAs 3678 and 3556: KSPROPERTY_DRMAUDIOSTREAM_CONTENTID set on the
 * target with the ID and its rights; ID 0 is forwarded too. A rights
 * failure is returned without a request. Any failure of the target (for
 * one without DRM, the status it gives an unknown property) is returned
 * as it is, success as STATUS_SUCCESS. DRMK first registers the target
 * driver's entry points as handlers for a nonzero ID; with no source ID
 * there is no entry to take them, so that step has no effect here. */
static NTSTATUS drmSend(ULONG id, PDEVICE_OBJECT device, PFILE_OBJECT file, PVOID context)
{
    static const GUID propertySet = {0x2f2c8ddd, 0x4198, 0x4fac, {0xba, 0x29, 0x61, 0xbb, 0x05, 0xb7, 0xde, 0x06}};
    PC_DRM_PROPERTY property;
    struct { ULONG Id; DRMRIGHTS Rights; } content;
    PIO_STACK_LOCATION stack;
    PIRP irp;
    NTSTATUS status;
    if (!device) return STATUS_INVALID_PARAMETER;
    content.Id = id;
    status = x_PcGetContentRights(id, &content.Rights);
    if (!NT_SUCCESS(status)) return status;
    property.Property.Set = propertySet;
    property.Property.Id = 0;
    property.Property.Flags = KSPROPERTY_TYPE_SET;
    property.Context = context;
    property.AddHandlers = x_PcAddContentHandlers;
    property.CreateMixed = x_PcCreateContentMixed;
    property.Destroy = x_PcDestroyContent;
    property.ForwardDevice = x_PcForwardContentToDeviceObject;
    property.ForwardFile = x_PcForwardContentToFileObject;
    property.ForwardInterface = x_PcForwardContentToInterface;
    property.GetRights = x_PcGetContentRights;
    irp = IoAllocateIrp(device->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->RequestorMode = KernelMode;
    irp->UserBuffer = &content;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    stack->FileObject = file;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_PROPERTY;
    stack->Parameters.DeviceIoControl.InputBufferLength = sizeof(property);
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(content);
    stack->Parameters.DeviceIoControl.Type3InputBuffer = &property;
    status = WhCallSync(device, irp);
    IoFreeIrp(irp);
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

/* DRMK RVA 3678: a non-NULL second argument is the target device (the
 * Windows 2000 form) and the third its context; otherwise DRMFORWARD with
 * zero Flags names the device, file object and context. DRMK reads a
 * NULL DRMFORWARD unchecked; refused here. */
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToDeviceObject(ULONG id, PVOID reason, PDRMFORWARD info)
{
    if (reason) return drmSend(id, reason, NULL, info);
    if (!info || info->Flags) return STATUS_INVALID_PARAMETER;
    return drmSend(id, info->DeviceObject, info->FileObject, info->Context);
}

/* DRMK RVA 3556 (KsSynchronousIoControlDevice on the file object). */
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToFileObject(ULONG id, PFILE_OBJECT file)
{
    if (!file) return STATUS_INVALID_PARAMETER;
    return drmSend(id, IoGetRelatedDeviceObject(file), file, file);
}

/* DRMK RVA 33fa: the IDrmAudioStream query's failure is returned; for a
 * nonzero ID the first `methods` entries of the caller's own vtable are
 * added as handlers (a NULL entry fails with STATUS_INVALID_PARAMETER)
 * and the rights resolved; ID 0 is passed with no restriction. The
 * stream's SetContentId failure is returned as it is. */
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToInterface(ULONG id, PUNKNOWN unknown, ULONG methods)
{
    static const GUID streamId = {0x1915c967, 0x3299, 0x48cb, {0xa3, 0xe4, 0x69, 0xfd, 0x1d, 0x1b, 0x30, 0x6e}};
    typedef NTSTATUS (NTAPI *SET_CONTENT)(PUNKNOWN, ULONG, PCDRMRIGHTS);
    PUNKNOWN stream;
    DRMRIGHTS rights;
    NTSTATUS status;
    if (!unknown) return STATUS_INVALID_PARAMETER;
    status = unknown->lpVtbl->QueryInterface(unknown, &streamId, (PVOID *)&stream);
    if (!NT_SUCCESS(status)) return status;
    rights.CopyProtect = FALSE;
    rights.Reserved = 0;
    rights.DigitalOutputDisable = FALSE;
    if (id) {
        PVOID *handlers = (PVOID *)unknown->lpVtbl;
        KIRQL old;
        ULONG i;
        KeAcquireSpinLock(&drmLock, &old);
        for (i = 0; i < methods && NT_SUCCESS(status); ++i)
            status = handlers[i] ? drmAddHandler(id) : STATUS_INVALID_PARAMETER;
        KeReleaseSpinLock(&drmLock, old);
        if (NT_SUCCESS(status)) status = x_PcGetContentRights(id, &rights);
    }
    if (NT_SUCCESS(status)) status = ((SET_CONTENT *)stream->lpVtbl)[3](stream, id, &rights);
    stream->lpVtbl->Release(stream);
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

#define E(name) { #name, (PVOID)name }
#define X(name) { #name, (PVOID)x_##name }
const WH_EXPORT WhPortClsExports[] = {
    X(PcAddAdapterDevice), X(PcAddContentHandlers), X(PcCompleteIrp), X(PcCreateContentMixed),
    X(PcDestroyContent), E(PcDispatchIrp), X(PcForwardContentToDeviceObject), X(PcForwardContentToFileObject),
    X(PcForwardContentToInterface), X(PcForwardIrpSynchronous), X(PcGetContentRights), X(PcGetDeviceProperty),
    E(PcGetTimeInterval), X(PcInitializeAdapterDriver), E(PcNewDmaChannel), E(PcNewInterruptSync),
    X(PcNewMiniport), X(PcNewPort), { "PcNewRegistryKey", (PVOID)x_PcNewRegistryKeyExport }, E(PcNewResourceList),
    E(PcNewResourceSublist), E(PcNewServiceGroup), X(PcRegisterAdapterPowerManagement), X(PcRegisterIoTimeout),
    X(PcRegisterPhysicalConnection), X(PcRegisterPhysicalConnectionFromExternal),
    X(PcRegisterPhysicalConnectionToExternal), X(PcRegisterSubdevice), X(PcRequestNewPowerState),
    X(PcUnregisterIoTimeout),
    { NULL, NULL }
};

NTSTATUS WhPortClsInit(void) { return STATUS_SUCCESS; }
