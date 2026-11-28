/* PortCls adapter driver support: driver and device initialization, the
 * IRP dispatcher, subdevice and physical connection registration, power
 * management and the miscellaneous Pc* services. */
#include "pcint.h"
#ifndef WK_PCLIB
#include "hdevqueue.h"

void WhPortClsSurprise(PVOID adapter, PCWSTR nodeName)
{
    PC_DEVICE *dev = adapter;
    LIST_ENTRY done;
    InitializeListHead(&done);
    KeWaitForSingleObject(&dev->FilesLock, Executive, KernelMode, FALSE, NULL);
    dev->Removed = TRUE;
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

static NTSTATUS forwardSync(PC_DEVICE *dev, PIRP irp)
{
    IoCopyCurrentIrpStackLocationToNext(irp);
    return WhCallSync(dev->Next, irp);
}

static NTSTATUS forward(PC_DEVICE *dev, PIRP irp)
{
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(dev->Next, irp);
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
        if (NT_SUCCESS(status)) dev->Started = TRUE;
        return complete(irp, status, 0);
    }
    case IRP_MN_REMOVE_DEVICE:
        dev->Started = FALSE;
        status = forward(dev, irp);
        IoDetachDevice(dev->Next);
        return status;
    case IRP_MN_STOP_DEVICE:
        dev->Started = FALSE;
        irp->IoStatus.Status = STATUS_SUCCESS;
        return forward(dev, irp);
    case IRP_MN_QUERY_STOP_DEVICE: case IRP_MN_QUERY_REMOVE_DEVICE: case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE: case IRP_MN_SURPRISE_REMOVAL:
        irp->IoStatus.Status = STATUS_SUCCESS;
        return forward(dev, irp);
    default:
        return forward(dev, irp);
    }
}

static NTSTATUS dispatchPower(PC_DEVICE *dev, PIRP irp, PIO_STACK_LOCATION s)
{
    if (s->MinorFunction == IRP_MN_SET_POWER && s->Parameters.Power.Type == DevicePowerState)
        setPower(dev, s->Parameters.Power.State.DeviceState);
    if (s->MinorFunction == IRP_MN_QUERY_POWER && dev->Power && s->Parameters.Power.Type == DevicePowerState) {
        NTSTATUS status = dev->Power->lpVtbl->QueryPowerChangeState(dev->Power, s->Parameters.Power.State);
        if (!NT_SUCCESS(status)) return complete(irp, status, 0);
    }
    irp->IoStatus.Status = STATUS_SUCCESS;
    return forward(dev, irp);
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
        if (filter->Type != PC_OBJ_FILTER) return STATUS_INVALID_DEVICE_REQUEST;
        return PcPinCreate(filter, irp, file);
    }
    if (name.Length && name.Buffer[0] == L'\\') { ++name.Buffer; name.Length -= 2; }
    for (i = 0; i < dev->SubCount; ++i)
        if (sameName(name.Buffer, dev->Sub[i].Name, name.Length / 2u))
            return PcFilterCreate(dev->Sub[i].Port, irp, file);
    WhLog("portcls: no subdevice %Z\n", &file->FileName);
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS NTAPI PcDispatchIrp(PDEVICE_OBJECT device, PIRP irp)
{
    PC_DEVICE *dev = PcDeviceFromFdo(device);
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    if (!dev) return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    switch (s->MajorFunction) {
    case IRP_MJ_PNP: return dispatchPnp(dev, irp, s);
    case IRP_MJ_POWER: return dispatchPower(dev, irp, s);
    case IRP_MJ_SYSTEM_CONTROL: return forward(dev, irp);
    case IRP_MJ_CREATE: case IRP_MJ_CLOSE: case IRP_MJ_CLEANUP: {
        NTSTATUS status = STATUS_SUCCESS;
#ifndef WK_PCLIB
        KeWaitForSingleObject(&dev->FilesLock, Executive, KernelMode, FALSE, NULL);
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

static VOID NTAPI ioTimerDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PC_DEVICE *dev = context;
    ULONG i;
    LARGE_INTEGER due;
    (void)dpc; (void)a; (void)b;
    for (i = 0; i < dev->TimerCount; ++i) dev->Timers[i].Routine(dev->Fdo, dev->Timers[i].Context);
    due.QuadPart = -10000000;
    if (dev->TimerCount) KeSetTimer(&dev->IoTimer, due, &dev->IoTimerDpc);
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

PC_EXPORT NTSTATUS NTAPI x_PcRegisterIoTimeout(PDEVICE_OBJECT fdo, PC_IO_TIMER routine, PVOID context)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    LARGE_INTEGER due;
    if (!dev || !routine) return STATUS_INVALID_PARAMETER;
    if (dev->TimerCount >= 4) return STATUS_INSUFFICIENT_RESOURCES;
    dev->Timers[dev->TimerCount].Routine = routine;
    dev->Timers[dev->TimerCount].Context = context;
    if (!dev->TimerCount++) { due.QuadPart = -10000000; KeSetTimer(&dev->IoTimer, due, &dev->IoTimerDpc); }
    return STATUS_SUCCESS;
}

PC_EXPORT NTSTATUS NTAPI x_PcUnregisterIoTimeout(PDEVICE_OBJECT fdo, PC_IO_TIMER routine, PVOID context)
{
    PC_DEVICE *dev = PcDeviceFromFdo(fdo);
    ULONG i;
    if (!dev) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < dev->TimerCount; ++i)
        if (dev->Timers[i].Routine == routine && dev->Timers[i].Context == context) {
            dev->Timers[i] = dev->Timers[--dev->TimerCount];
            if (!dev->TimerCount) KeCancelTimer(&dev->IoTimer);
            return STATUS_SUCCESS;
        }
    return STATUS_NOT_FOUND;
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

/* Digital rights management: content is accepted without restrictions. */
PC_EXPORT NTSTATUS NTAPI x_PcAddContentHandlers(ULONG id, PVOID *handlers, ULONG count)
{ (void)id; (void)handlers; (void)count; return STATUS_SUCCESS; }
PC_EXPORT NTSTATUS NTAPI x_PcCreateContentMixed(PULONG ids, ULONG count, PULONG mixed)
{ (void)ids; (void)count; if (mixed) *mixed = 0; return STATUS_SUCCESS; }
PC_EXPORT NTSTATUS NTAPI x_PcDestroyContent(ULONG id) { (void)id; return STATUS_SUCCESS; }
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToDeviceObject(ULONG id, PVOID reason, PDRMFORWARD info)
{ (void)id; (void)reason; (void)info; return STATUS_SUCCESS; }
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToFileObject(ULONG id, PFILE_OBJECT file) { (void)id; (void)file; return STATUS_SUCCESS; }
PC_EXPORT NTSTATUS NTAPI x_PcForwardContentToInterface(ULONG id, PUNKNOWN unknown, ULONG methods)
{ (void)id; (void)unknown; (void)methods; return STATUS_SUCCESS; }
PC_EXPORT NTSTATUS NTAPI x_PcGetContentRights(ULONG id, PDRMRIGHTS rights)
{
    (void)id;
    if (rights) { rights->CopyProtect = FALSE; rights->Reserved = 0; rights->DigitalOutputDisable = FALSE; }
    return STATUS_SUCCESS;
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
