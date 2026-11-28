/* AVStream lifetime and automation host fixture (design record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/ks_avstream_private.h"
#include "kern.h"
#include <assert.h>
#include <stdio.h>

extern unsigned AvsIrps, AvsFailIrpAt, AvsReferences, AvsCacheWrites;
static PDRIVER_OBJECT lowerDriver, driver;
static PDEVICE_OBJECT pdo, fdo;
static PKSDEVICE device;
static PIRP pending;
static NTSTATUS addStatus, startStatus, filterStatus, pinStatus, formatStatus, closeStatus, pinCloseStatus;
static unsigned filterCloses, pinCloses, propertyCalls, methodCalls, eventRemoves, intersectionCalls;
static unsigned sequence, pinClosedAt, filterClosedAt;
static unsigned postStarts, queryStops, queryRemoves, queryPowers, setPowers, sleeps, wakes;
static unsigned disconnects, removes;
static BOOLEAN pendProperty, earlyProperty;
static PKEVENT eventRemoveGate;
static const KSDATARANGE *retryRanges[2];
static unsigned formatCalls;
static NTSTATUS finalFormatStatus;
static PKSEVENT_ENTRY eventEntry;
static const GUID custom = {0xf1ab8031, 0x513a, 0x4ab3, {1,2,3,4,5,6,7,8}};
static const GUID pinSet = {STATIC_KSPROPSETID_Pin};
static const GUID connectionSet = {STATIC_KSPROPSETID_Connection};
static const GUID clockSet = {STATIC_KSPROPSETID_Clock};
static const GUID categories[] = {{0xf1ab8020, 0x513a, 0x4ab3, {1,2,3}}, {0xf1ab8021, 0x513a, 0x4ab3, {1,2,3}}};

static NTSTATUS lower(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI add(PKSDEVICE d)
{
    device = d;
    assert(d->PhysicalDeviceObject == pdo && d->NextDeviceObject == pdo);
    return addStatus;
}

static NTSTATUS maybePend(PIRP irp, NTSTATUS status)
{
    assert(!K_SpinLocksHeld());
    if (status == STATUS_PENDING) {
        assert(!pending);
        pending = irp;
    }
    return status;
}

static VOID assertDeviceMutex(PKSDEVICE d)
{
    PKMUTEX mutex = &WkAvsObject(d)->Control;
    assert(d == device && !d->FunctionalDeviceObject->Deleted);
    assert(mutex->Owner == K_ThreadCurrent() && mutex->Depth && !K_SpinLocksHeld());
}

static NTSTATUS NTAPI postStart(PKSDEVICE d)
{
    assertDeviceMutex(d);
    ++postStarts;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI queryStop(PKSDEVICE d, PIRP irp)
{
    assertDeviceMutex(d);
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_QUERY_STOP_DEVICE);
    ++queryStops;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI queryRemove(PKSDEVICE d, PIRP irp)
{
    assertDeviceMutex(d);
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_QUERY_REMOVE_DEVICE);
    ++queryRemoves;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI queryPower(PKSDEVICE d, PIRP irp, DEVICE_POWER_STATE next, DEVICE_POWER_STATE old,
                                  SYSTEM_POWER_STATE system, SYSTEM_POWER_STATE previous, POWER_ACTION action)
{
    assertDeviceMutex(d);
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_QUERY_POWER);
    assert(next == PowerDeviceD3 && old == PowerDeviceD0);
    (void)system; (void)previous; (void)action;
    ++queryPowers;
    return STATUS_SUCCESS;
}

static VOID NTAPI setPower(PKSDEVICE d, PIRP irp, DEVICE_POWER_STATE next, DEVICE_POWER_STATE old)
{
    assertDeviceMutex(d);
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_SET_POWER);
    assert((next == PowerDeviceD3 && old == PowerDeviceD0) || (next == PowerDeviceD0 && old == PowerDeviceD3));
    ++setPowers;
}

static VOID NTAPI factorySleep(PKSFILTERFACTORY factory, DEVICE_POWER_STATE state)
{
    assertDeviceMutex(KsGetDevice(factory));
    assert(state == PowerDeviceD3);
    ++sleeps;
}

static VOID NTAPI factoryWake(PKSFILTERFACTORY factory, DEVICE_POWER_STATE state)
{
    assertDeviceMutex(KsGetDevice(factory));
    assert(state == PowerDeviceD0);
    ++wakes;
}

static VOID NTAPI removeDevice(PKSDEVICE d, PIRP irp)
{
    assert(d == device && d->FunctionalDeviceObject == fdo);
    assert(!fdo->Deleted && pdo->AttachedDevice == fdo && !KsGetFirstChild(d));
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_REMOVE_DEVICE);
    ++removes;
}

static NTSTATUS NTAPI start(PKSDEVICE d, PIRP irp, PCM_RESOURCE_LIST t, PCM_RESOURCE_LIST u)
{
    (void)t; (void)u;
    assertDeviceMutex(d);
    assert(!d->Started && !K_InterfacesOn());
    return maybePend(irp, startStatus);
}

static NTSTATUS NTAPI filterCreate(PKSFILTER filter, PIRP irp)
{
    assert(KsGetFilterFromIrp(irp) == filter && !KsGetPinFromIrp(irp));
    assert(KsGetDevice(filter) == device);
    assert(!KsGetObjectFromFileObject(IoGetCurrentIrpStackLocation(irp)->FileObject));
    filter->Context = (PVOID)&custom;
    return maybePend(irp, filterStatus);
}

static NTSTATUS NTAPI filterClose(PKSFILTER filter, PIRP irp)
{
    assert(filter->Context == &custom && KsGetFilterFromIrp(irp) == filter);
    assert(KsGetFirstChild(filter) == NULL && !fdo->Deleted && pdo->AttachedDevice == fdo);
    ++filterCloses;
    filterClosedAt = ++sequence;
    return maybePend(irp, closeStatus);
}

static NTSTATUS NTAPI setFormat(PKSPIN pin, PKSDATAFORMAT old, PKSMULTIPLE_ITEM oldAttrs,
                                const KSDATARANGE *range, const KSATTRIBUTE_LIST *attributes)
{
    (void)old; (void)oldAttrs; (void)attributes;
    assert(range && pin->ConnectionFormat && pin->ConnectionFormat->FormatSize >= sizeof(*range));
    pin->Context = (PVOID)&custom;
    if (retryRanges[0]) {
        assert(formatCalls < 2 && range == retryRanges[formatCalls++]);
        if (formatCalls == 1)
            return formatStatus;
        return finalFormatStatus;
    }
    return formatStatus;
}

static NTSTATUS NTAPI pinCreate(PKSPIN pin, PIRP irp)
{
    assert(pin->Context == &custom && KsGetPinFromIrp(irp) == pin);
    assert(KsGetFilterFromIrp(irp) == KsPinGetParentFilter(pin));
    assert(!KsGetObjectFromFileObject(IoGetCurrentIrpStackLocation(irp)->FileObject));
    return maybePend(irp, pinStatus);
}

static NTSTATUS NTAPI pinConnect(PKSPIN pin)
{
    assert(KsGetDevice(pin) == device && !fdo->Deleted);
    return STATUS_SUCCESS;
}

static VOID NTAPI pinDisconnect(PKSPIN pin)
{
    assert(KsGetDevice(pin) == device && !fdo->Deleted && pdo->AttachedDevice == fdo);
    ++disconnects;
}

static NTSTATUS NTAPI pinClose(PKSPIN pin, PIRP irp)
{
    assert(pin->Context == &custom && KsGetPinFromIrp(irp) == pin);
    assert(KsPinGetParentFilter(pin)->Context == &custom);
    assert(!fdo->Deleted && pdo->AttachedDevice == fdo);
    ++pinCloses;
    pinClosedAt = ++sequence;
    return maybePend(irp, pinCloseStatus);
}

static VOID NTAPI cancelProperty(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    assert(pending == irp);
    IoReleaseCancelSpinLock(irp->CancelIrql);
    pending = NULL;
    irp->IoStatus.Status = STATUS_CANCELLED;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, 0);
}

static NTSTATUS property(PIRP irp, PKSIDENTIFIER id, PVOID data)
{
    ULONG *output = data;
    assert(KsGetFilterFromIrp(irp) && !K_SpinLocksHeld());
    ++propertyCalls;
    assert(id->Id == 0);
    if (pendProperty) {
        IoSetCancelRoutine(irp, cancelProperty);
        return maybePend(irp, STATUS_PENDING);
    }
    *output = 0x1721;
    irp->IoStatus.Information = sizeof(*output);
    if (earlyProperty) {
        irp->IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(irp, 0);
        return STATUS_PENDING;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS otherProperty(PIRP irp, PKSIDENTIFIER id, PVOID data)
{
    (void)irp; (void)id; (void)data;
    return STATUS_UNSUCCESSFUL;
}

static NTSTATUS method(PIRP irp, PKSIDENTIFIER id, PVOID data)
{
    ULONG *number = data;
    assert(id->Id == 9 && *number == 3 && irp->Tail.Overlay.DriverContext[2] == (PVOID)(ULONG_PTR)3);
    ++methodCalls;
    *number = 7;
    irp->IoStatus.Information = sizeof(*number);
    return STATUS_SUCCESS;
}

static NTSTATUS eventAdd(PIRP irp, PKSEVENTDATA data, PKSEVENT_ENTRY e)
{
    eventEntry = e;
    return KsDefaultAddEventHandler(irp, data, e);
}

static VOID eventRemove(PFILE_OBJECT file, PKSEVENT_ENTRY entry)
{
    assert(file == entry->FileObject && !K_SpinLocksHeld() && KeGetCurrentIrql() == PASSIVE_LEVEL);
    if (eventRemoveGate) KeWaitForSingleObject(eventRemoveGate, Executive, KernelMode, FALSE, NULL);
    assert(!fdo->Deleted && pdo->AttachedDevice == fdo);
    ++eventRemoves;
}

static NTSTATUS intersect(PVOID filter, PIRP irp, PKSP_PIN pin, PKSDATARANGE input,
                           PKSDATARANGE matching, ULONG available, PVOID out, PULONG size)
{
    assert(filter == KsGetFilterFromIrp(irp) && pin->PinId == 0 && matching && input);
    ++intersectionCalls;
    *size = sizeof(*matching);
    if (!available) return STATUS_BUFFER_OVERFLOW;
    if (available < *size) return STATUS_BUFFER_TOO_SMALL;
    memcpy(out, matching, *size);
    return STATUS_SUCCESS;
}

typedef struct { KSPROPERTY_ITEM Item; ULONG Tail[2]; } LONG_ITEM;
static const LONG_ITEM properties[] = {
    { { .PropertyId = 0, .GetPropertyHandler = property, .MinProperty = sizeof(KSPROPERTY),
        .MinData = sizeof(ULONG) }, {0x581,0x713} },
    { { .PropertyId = 1, .GetPropertyHandler = otherProperty, .MinProperty = sizeof(KSPROPERTY),
        .MinData = sizeof(ULONG) }, {0x236,0x865} }
};
static const KSPROPERTY_ITEM inherited[] = {
    {.PropertyId = 0, .GetPropertyHandler = otherProperty, .MinProperty = sizeof(KSPROPERTY)},
    {.PropertyId = 3, .GetPropertyHandler = otherProperty, .MinProperty = sizeof(KSPROPERTY)}
};
static const KSPROPERTY_SET propertiesSet[] = {{ &custom, 2, &properties[0].Item, 0, NULL }};
static const KSPROPERTY_SET inheritedSet[] = {{ &custom, 2, inherited, 0, NULL }};
static const KSMETHOD_ITEM methods[] = {{9, method, sizeof(KSIDENTIFIER), sizeof(ULONG), NULL, 3}};
static const KSMETHOD_SET methodsSet[] = {{&custom, 1, methods, 0, NULL}};
static const KSEVENT_ITEM events[] = {
    {1, sizeof(KSEVENTDATA), 16, eventAdd, eventRemove, NULL},
    {2, AVS_MAX_BUFFER, 0, eventAdd, eventRemove, NULL},
    {3, sizeof(KSEVENTDATA), AVS_MAX_BUFFER, eventAdd, eventRemove, NULL}
};
static const KSEVENT_SET eventsSet[] = {{&custom, sizeof(events) / sizeof(events[0]), events}};
static const KSAUTOMATION_TABLE automation = {
    1, sizeof(LONG_ITEM), propertiesSet, 1, sizeof(KSMETHOD_ITEM), methodsSet,
    1, sizeof(KSEVENT_ITEM), eventsSet, NULL
};
static const KSAUTOMATION_TABLE inheritedAutomation = {
    1, sizeof(KSPROPERTY_ITEM), inheritedSet, 0, 0, NULL, 0, 0, NULL, NULL
};
static const KSDEVICE_DISPATCH deviceDispatch = {
    .Add = add, .Start = start, .PostStart = postStart, .QueryStop = queryStop,
    .QueryRemove = queryRemove, .Remove = removeDevice, .QueryPower = queryPower, .SetPower = setPower
};
static const KSFILTER_DISPATCH filterDispatch = {.Create = filterCreate, .Close = filterClose};
static const KSPIN_DISPATCH pinDispatch = {
    .Create = pinCreate, .Close = pinClose, .Connect = pinConnect, .Disconnect = pinDisconnect, .SetDataFormat = setFormat
};
static const KSNODE_DESCRIPTOR nodes[] = {{&automation, &custom, &custom, NULL}};
static KSDATARANGE range = {.FormatSize = sizeof(range)};
static PKSDATARANGE ranges[] = {&range};
static const KSPIN_DESCRIPTOR_EX pins[] = {{
    .Dispatch = &pinDispatch,
    .AutomationTable = &automation,
    .PinDescriptor = {.DataRangesCount = 1, .DataRanges = ranges, .DataFlow = KSPIN_DATAFLOW_OUT,
                      .Communication = KSPIN_COMMUNICATION_SINK},
    .InstancesPossible = 1,
    .IntersectHandler = intersect
}};
static const KSFILTER_DESCRIPTOR filterDescriptor = {
    .Dispatch = &filterDispatch, .AutomationTable = &automation, .Version = KSFILTER_DESCRIPTOR_VERSION,
    .PinDescriptorsCount = 1, .PinDescriptorSize = sizeof(pins[0]), .PinDescriptors = pins,
    .CategoriesCount = 2, .Categories = categories,
    .NodeDescriptorsCount = 1, .NodeDescriptorSize = sizeof(nodes[0]), .NodeDescriptors = nodes
};
static const KSFILTER_DESCRIPTOR * const filters[] = {&filterDescriptor};
static const KSDEVICE_DESCRIPTOR deviceDescriptor = { &deviceDispatch, 1, filters, KSDEVICE_DESCRIPTOR_VERSION };

static PIRP send(UCHAR major, UCHAR minor, PFILE_OBJECT file)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = major;
    s->MinorFunction = minor;
    s->FileObject = file;
    NTSTATUS status = K_Send(fdo, irp);
    if (status != STATUS_PENDING) assert(irp->Completed == 1 && irp->IoStatus.Status == status);
    return irp;
}

static PIRP ioctl(PFILE_OBJECT file, ULONG code, PVOID input, ULONG inSize,
                  PVOID output, ULONG outSize, KPROCESSOR_MODE mode)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    s->FileObject = file;
    s->Parameters.DeviceIoControl.IoControlCode = code;
    s->Parameters.DeviceIoControl.Type3InputBuffer = input;
    s->Parameters.DeviceIoControl.InputBufferLength = inSize;
    s->Parameters.DeviceIoControl.OutputBufferLength = outSize;
    irp->RequestorMode = mode;
    irp->UserBuffer = output;
    NTSTATUS status = K_Send(fdo, irp);
    if (status != STATUS_PENDING) assert(irp->Completed == 1 && irp->IoStatus.Status == status);
    return irp;
}

static VOID expect(PIRP irp, NTSTATUS status, ULONG size)
{
    assert(irp->Completed == 1 && irp->IoStatus.Status == status && irp->IoStatus.Information == size);
    K_FreeIrp(irp);
}

static VOID completePending(NTSTATUS status, ULONG bytes)
{
    KIRQL old;
    PIRP irp = pending;
    assert(irp);
    pending = NULL;
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    IoSetCancelRoutine(irp, NULL);
    KsCompletePendingRequest(irp);
    KeLowerIrql(old);
    K_Settle();
}

static VOID begin(VOID)
{
    K_Init();
    assert(!AvsReferences && !AvsIrps);
    lowerDriver = K_NewDriver();
    lowerDriver->MajorFunction[IRP_MJ_PNP] = lower;
    lowerDriver->MajorFunction[IRP_MJ_POWER] = lower;
    driver = K_NewDriver();
    pdo = K_NewPdo(lowerDriver);
    fdo = NULL;
    device = NULL;
    pending = NULL;
    addStatus = startStatus = filterStatus = pinStatus = formatStatus = closeStatus = pinCloseStatus = STATUS_SUCCESS;
    assert(KsInitializeDriver(driver, NULL, &deviceDescriptor) == STATUS_SUCCESS);
}

static VOID attach(VOID)
{
    assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_SUCCESS);
    fdo = pdo->AttachedDevice;
    assert(fdo && KsGetDevice(KsGetFirstChild(device)) == device);
}

static VOID beginStarted(VOID)
{
    begin();
    attach();
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    assert(K_InterfacesOn() == 2);
}

static VOID end(VOID)
{
    if (fdo) {
        if (!fdo->Deleted) expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
        assert(fdo->Deleted && !pdo->AttachedDevice);
    }
    K_Settle();
    K_DestroyDriver(driver);
    K_DestroyDriver(lowerDriver);
    K_FreeDevices();
    assert(!K_PoolLive() && !K_InterfacesOn() && !K_InterfacesLive());
    assert(!AvsReferences && !AvsIrps && !K_Violations && !K_SpinLocksHeld());
    K_Shutdown();
}

static VOID setupFilter(PFILE_OBJECT file, PCWSTR name)
{
    memset(file, 0, sizeof(*file));
    file->DeviceObject = fdo;
    RtlInitUnicodeString(&file->FileName, name);
}

typedef struct { KSPIN_CONNECT Connect; KSDATAFORMAT Format; } OPEN_DATA;
static VOID setupPinTo(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name,
                       ULONG id, PFILE_OBJECT peer, const KSDATAFORMAT *format)
{
    static const WCHAR prefix[] = KSSTRING_Pin L"\\";
    static const KSPIN_INTERFACE interface = {{STATIC_KSINTERFACESETID_Standard, 0, 0}};
    static const KSPIN_MEDIUM medium = {{STATIC_KSMEDIUMSETID_Standard, 0, 0}};
    OPEN_DATA data;
    memset(&data, 0, sizeof(data));
    data.Connect.Interface = interface;
    data.Connect.Medium = medium;
    data.Connect.PinId = id;
    data.Connect.PinToHandle = peer;
    data.Format = *format;
    memcpy(name, prefix, sizeof(prefix) - sizeof(WCHAR));
    memcpy((UCHAR *)name + sizeof(prefix) - sizeof(WCHAR), &data, sizeof(data));
    memset(file, 0, sizeof(*file));
    file->DeviceObject = fdo;
    file->RelatedFileObject = parent;
    file->FileName.Buffer = name;
    file->FileName.Length = file->FileName.MaximumLength = sizeof(prefix) - sizeof(WCHAR) + sizeof(data);
}

static VOID setupPin(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name)
{
    setupPinTo(file, parent, name, 0, NULL, &range);
}

static VOID faults(VOID)
{
    unsigned i;
    for (i = 1; i <= 4; ++i) {
        begin();
        K_FailAllocAt = i;
        assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_INSUFFICIENT_RESOURCES);
        assert(!pdo->AttachedDevice);
        end();
    }
    begin();
    K_FailCreateDeviceAt = 2;
    assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_INSUFFICIENT_RESOURCES);
    K_FailAttach = 1;
    assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_NO_SUCH_DEVICE);
    K_FailAttach = 0;
    addStatus = STATUS_UNSUCCESSFUL;
    assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_UNSUCCESSFUL);
    assert(!pdo->AttachedDevice);
    addStatus = STATUS_SUCCESS;
    attach();
    startStatus = STATUS_UNSUCCESSFUL;
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_UNSUCCESSFUL, 0);
    assert(!K_InterfacesOn() && !device->Started);
    startStatus = STATUS_SUCCESS;
    K_FailRegisterInterfaceAt = 2;
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_UNSUCCESSFUL, 0);
    assert(!K_InterfacesOn() && !device->Started);
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    {
        FILE_OBJECT filter, pin;
        WCHAR name[128];
        for (i = 1; i <= 3; ++i) {
            setupFilter(&filter, L"\\GLOBAL");
            K_FailAllocAt = i;
            expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_INSUFFICIENT_RESOURCES, 0);
            assert(!filter.FsContext);
        }
        for (i = 1; i <= 2; ++i) {
            AvsFailIrpAt = i;
            expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_INSUFFICIENT_RESOURCES, 0);
            assert(!filter.FsContext);
        }
        filterStatus = STATUS_UNSUCCESSFUL;
        expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_UNSUCCESSFUL, 0);
        filterStatus = STATUS_SUCCESS;
        expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
        setupPin(&pin, &filter, name);
        for (i = 1; i <= 7; ++i) {
            K_FailAllocAt = i;
            expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_INSUFFICIENT_RESOURCES, 0);
            assert(!pin.FsContext && KsFilterGetChildPinCount(filter.FsContext, 0) == 0);
        }
        formatStatus = STATUS_NO_MATCH;
        expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_NO_MATCH, 0);
        formatStatus = STATUS_SUCCESS;
        pinStatus = STATUS_UNSUCCESSFUL;
        expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_UNSUCCESSFUL, 0);
        expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    }
    end();
}

static VOID lifecycle(VOID)
{
    FILE_OBJECT filter, pin, second;
    WCHAR name[128], another[128];
    PIRP request, filterCloseIrp;
    PKSFILTER filterObject;
    PKSFILTERFACTORY factory;
    GUID unknown = {.Data1 = 0x1134};
    PVOID noInterface = &unknown;
    begin();
    attach();
    startStatus = STATUS_PENDING;
    request = send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL);
    assert(!request->Completed && request->MarkedPending && !K_InterfacesOn());
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_SUCCESS, 0);
    assert(K_InterfacesOn() == 2);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"dynamic", NULL, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    assert(K_InterfacesOn() == 4);
    assert(KsFilterFactoryUpdateCacheData(factory, NULL) == STATUS_SUCCESS && AvsCacheWrites == 2);
    assert(KsFilterFactorySetDeviceClassesState(factory, FALSE) == STATUS_SUCCESS && K_InterfacesOn() == 2);
    assert(KsFreeObjectCreateItemsByContext(device, factory) == STATUS_SUCCESS);
    setupFilter(&filter, L"\\gLoBaL");
    filterStatus = STATUS_PENDING;
    request = send(IRP_MJ_CREATE, 0, &filter);
    assert(!request->Completed && !filter.FsContext);
    completePending(STATUS_UNSUCCESSFUL, 0);
    expect(request, STATUS_UNSUCCESSFUL, 0);
    assert(!filter.FsContext);
    request = send(IRP_MJ_CREATE, 0, &filter);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_SUCCESS, 0);
    filterObject = KsGetObjectFromFileObject(&filter);
    setupPin(&pin, &filter, name);
    setupPin(&second, &filter, another);
    pinStatus = STATUS_PENDING;
    request = send(IRP_MJ_CREATE, 0, &pin);
    assert(!request->Completed && !pin.FsContext);
    expect(send(IRP_MJ_CREATE, 0, &second), STATUS_INSUFFICIENT_RESOURCES, 0);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_SUCCESS, 0);
    assert(KsFilterGetFirstChildPin(filterObject, 0) == pin.FsContext);
    assert(KsPinGetConnectedFilterInterface(pin.FsContext, &unknown, &noInterface) == STATUS_NOINTERFACE && !noInterface);
    expect(send(IRP_MJ_CLEANUP, 0, &filter), STATUS_SUCCESS, 0);
    filterCloseIrp = send(IRP_MJ_CLOSE, 0, &filter);
    assert(!filterCloseIrp->Completed && filter.FsContext == filterObject);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    closeStatus = STATUS_PENDING;
    K_Settle();
    assert(!filterCloseIrp->Completed && pending && pinClosedAt < filterClosedAt);
    completePending(STATUS_SUCCESS, 0);
    expect(filterCloseIrp, STATUS_SUCCESS, 0);
    assert(!filter.FsContext && !pin.FsContext);

    filterStatus = closeStatus = STATUS_SUCCESS;
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, name);
    request = send(IRP_MJ_CREATE, 0, &pin);
    filterCloseIrp = send(IRP_MJ_CLOSE, 0, &filter);
    assert(pending && !request->Completed && !filterCloseIrp->Completed);
    pinCloseStatus = STATUS_PENDING;
    completePending(STATUS_SUCCESS, 0);
    assert(pending && !request->Completed && !filterCloseIrp->Completed && !pin.FsContext);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_DELETE_PENDING, 0);
    expect(filterCloseIrp, STATUS_SUCCESS, 0);
    assert(pinClosedAt < filterClosedAt);
    end();
}

static VOID controls(VOID)
{
    FILE_OBJECT filter, pin, clock;
    static const WCHAR clockPrefix[] = KSSTRING_Clock L"\\";
    WCHAR name[128], clockPath[sizeof(clockPrefix) / sizeof(WCHAR) + sizeof(KSCLOCK_CREATE) / sizeof(WCHAR)];
    KSIDENTIFIER id = {.Set = custom, .Flags = KSPROPERTY_TYPE_GET};
    KSP_NODE node = {.Property = {.Set = custom, .Flags = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_TOPOLOGY}, .NodeId = 1};
    ULONG out = 0, calls, pinId;
    PIRP irp;
    KSAUTOMATION_TABLE malformed = automation;
    PKSAUTOMATION_TABLE merged = NULL;
    PKSFILTER object;
    const KSFILTER_DESCRIPTOR *old;
    PVOID block, changed;
    struct { KSP_PIN Pin; KSMULTIPLE_ITEM Multiple; KSDATARANGE Range; } rangeQuery;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    object = filter.FsContext;
    old = object->Descriptor;
    malformed.PropertyItemSize = 4;
    assert(KsMergeAutomationTables(&merged, &malformed, NULL, object->Bag) == STATUS_INVALID_PARAMETER && !merged);
    K_FailAllocAt = 1;
    assert(KsMergeAutomationTables(&merged, (PKSAUTOMATION_TABLE)&automation,
                                   (PKSAUTOMATION_TABLE)&inheritedAutomation, object->Bag) == STATUS_INSUFFICIENT_RESOURCES);
    assert(!merged);
    assert(KsMergeAutomationTables(&merged, (PKSAUTOMATION_TABLE)&automation,
                                   (PKSAUTOMATION_TABLE)&inheritedAutomation, object->Bag) == STATUS_SUCCESS);
    assert(merged->PropertySets[0].PropertiesCount == 3);
    assert(merged->PropertySets[0].PropertyItem[0].GetPropertyHandler == property);
    assert(((const LONG_ITEM *)merged->PropertySets[0].PropertyItem)[0].Tail[1] == 0x713);
    assert(((const LONG_ITEM *)merged->PropertySets[0].PropertyItem)[2].Item.PropertyId == 3);
    assert(KsFilterCreatePinFactory(object, pins, &pinId) == STATUS_SUCCESS && pinId == 1);
    assert(object->Descriptor != old && old->PinDescriptorsCount == 1 && object->Descriptor->PinDescriptorsCount == 2);
    block = WkAvsAlloc(sizeof(ULONG));
    *(ULONG *)block = 71;
    assert(KsAddItemToObjectBag(object->Bag, block, NULL) == STATUS_SUCCESS);
    assert(KsAddItemToObjectBag(device->Bag, block, NULL) == STATUS_SUCCESS);
    changed = block;
    K_FailAllocAt = 2;
    assert(_KsEdit(object->Bag, &changed, 2 * sizeof(ULONG), sizeof(ULONG), 0x456) == STATUS_INSUFFICIENT_RESOURCES);
    assert(changed == block && *(ULONG *)block == 71);
    assert(_KsEdit(object->Bag, &changed, 2 * sizeof(ULONG), sizeof(ULONG), 0x456) == STATUS_SUCCESS);
    assert(changed != block && *(ULONG *)changed == 71 && ((ULONG *)changed)[1] == 0);
    assert(KsRemoveItemFromObjectBag(device->Bag, block, TRUE) == 1);
    calls = propertyCalls;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), NULL, 0, KernelMode), STATUS_BUFFER_OVERFLOW, sizeof(out));
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, 2, KernelMode), STATUS_BUFFER_TOO_SMALL, 0);
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &node, sizeof(node), &out, sizeof(out), KernelMode), STATUS_INVALID_PARAMETER, 0);
    assert(propertyCalls == calls);
    node.NodeId = 0;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &node, sizeof(node), &out, sizeof(out), KernelMode), STATUS_SUCCESS, sizeof(out));
    assert(out == 0x1721);
    id.Flags = KSPROPERTY_TYPE_BASICSUPPORT;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), KernelMode), STATUS_SUCCESS, sizeof(out));
    assert(out == (KSPROPERTY_TYPE_BASICSUPPORT | KSPROPERTY_TYPE_GET));
    id.Flags = KSMETHOD_TYPE_SEND;
    id.Id = 9;
    out = 3;
    expect(ioctl(&filter, IOCTL_KS_METHOD, &id, sizeof(id), &out, sizeof(out), KernelMode), STATUS_SUCCESS, sizeof(out));
    assert(out == 7 && methodCalls == 1);
    id.Id = 0;
    out = 0;
    K_FailLockAt = 1;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), UserMode),
           STATUS_INVALID_USER_BUFFER, 0);
    assert(!K_MdlLive() && !pending);
    K_FailLockAt = 0;
    pendProperty = TRUE;
    irp = ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), UserMode);
    assert(!irp->Completed && irp->MarkedPending && pending && K_MdlLocked() == 1);
    id.Id = 88;
    assert(((PKSIDENTIFIER)IoGetCurrentIrpStackLocation(pending)->Parameters.DeviceIoControl.Type3InputBuffer)->Id == 0);
    *(ULONG *)pending->UserBuffer = 0x7001;
    completePending(STATUS_SUCCESS, sizeof(out));
    expect(irp, STATUS_SUCCESS, sizeof(out));
    assert(out == 0x7001 && !K_MdlLive());
    id.Id = 0;
    irp = ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), UserMode);
    assert(pending && !irp->Completed);
    K_CancelIrp(irp);
    K_Settle();
    expect(irp, STATUS_CANCELLED, 0);
    assert(!pending && !K_MdlLive());
    pendProperty = FALSE;
    earlyProperty = TRUE;
    id.Id = 0;
    irp = ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), KernelMode);
    K_Settle();
    expect(irp, STATUS_SUCCESS, sizeof(out));
    earlyProperty = FALSE;
    memset(&rangeQuery, 0, sizeof(rangeQuery));
    rangeQuery.Pin.Property.Set = pinSet;
    rangeQuery.Pin.Property.Flags = KSPROPERTY_TYPE_GET;
    rangeQuery.Pin.Property.Id = KSPROPERTY_PIN_DATAINTERSECTION;
    rangeQuery.Multiple.Size = sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE);
    rangeQuery.Multiple.Count = 2;
    rangeQuery.Range = range;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &rangeQuery, sizeof(rangeQuery), NULL, 0, KernelMode), STATUS_INVALID_BUFFER_SIZE, 0);
    assert(!intersectionCalls);
    rangeQuery.Multiple.Count = 1;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &rangeQuery, sizeof(rangeQuery), NULL, 0, KernelMode), STATUS_BUFFER_OVERFLOW, sizeof(range));
    assert(intersectionCalls == 1);
    setupPin(&pin, &filter, name);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    id.Set = connectionSet;
    id.Id = KSPROPERTY_CONNECTION_STATE;
    id.Flags = KSPROPERTY_TYPE_SET;
    out = KSSTATE_PAUSE;
    expect(ioctl(&pin, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), KernelMode), STATUS_SUCCESS, 0);
    id.Flags = KSPROPERTY_TYPE_GET;
    out = 0;
    expect(ioctl(&pin, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), KernelMode), STATUS_SUCCESS, sizeof(out));
    assert(out == KSSTATE_PAUSE);
    memset(clockPath, 0, sizeof(clockPath));
    memcpy(clockPath, clockPrefix, sizeof(clockPrefix) - sizeof(WCHAR));
    memset(&clock, 0, sizeof(clock));
    clock.FileName.Buffer = clockPath;
    clock.FileName.Length = clock.FileName.MaximumLength = sizeof(clockPath) - sizeof(WCHAR);
    clock.RelatedFileObject = &pin;
    clock.DeviceObject = fdo;
    expect(send(IRP_MJ_CREATE, 0, &clock), STATUS_SUCCESS, 0);
    id.Set = clockSet;
    id.Id = KSPROPERTY_CLOCK_STATE;
    out = 0;
    expect(ioctl(&clock, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), KernelMode), STATUS_SUCCESS, sizeof(out));
    assert(out == KSSTATE_PAUSE);
    expect(send(IRP_MJ_CLOSE, 0, &clock), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static BOOLEAN eventCleanupFinished;
static VOID cleanupEventFile(PVOID context)
{
    expect(send(IRP_MJ_CLEANUP, 0, context), STATUS_SUCCESS, 0);
    eventCleanupFinished = TRUE;
}

static BOOLEAN NTAPI removeDuringMatch(PVOID context, PKSEVENT_ENTRY entry)
{
    assert(KeGetCurrentIrql() == DISPATCH_LEVEL && !K_SpinLocksHeld());
    assert(entry == eventEntry);
    K_Spawn("event cleanup", cleanupEventFile, context);
    K_Yield();
    assert(!eventCleanupFinished);
    return TRUE;
}

static VOID eventRundown(VOID)
{
    FILE_OBJECT file;
    KEVENT target;
    KSEVENTDATA event = {.NotificationType = KSEVENTF_EVENT_HANDLE};
    KSIDENTIFIER id = {.Set = custom, .Id = 1, .Flags = KSEVENT_TYPE_ENABLE};
    beginStarted();
    setupFilter(&file, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &file), STATUS_SUCCESS, 0);
    KeInitializeEvent(&target, NotificationEvent, FALSE);
    event.EventHandle.Event = &target;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), UserMode), STATUS_SUCCESS, 0);
    assert(!target.State && eventEntry);
    assert(KsGenerateEvent(eventEntry) == STATUS_SUCCESS && target.State);
    expect(ioctl(&file, IOCTL_KS_DISABLE_EVENT, &event, sizeof(event), NULL, 0, UserMode), STATUS_SUCCESS, 0);
    assert(eventRemoves == 1 && AvsReferences == 1);
    KeClearEvent(&target);
    KsGenerateEvents(file.FsContext, &custom, 1, 0, NULL, NULL, NULL);
    assert(!target.State);
    id.Flags = KSEVENT_TYPE_ONESHOT;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), KernelMode), STATUS_SUCCESS, 0);
    KsGenerateEvents(file.FsContext, &custom, 1, 0, NULL, NULL, NULL);
    assert(target.State);
    assert(KsGenerateEvent(eventEntry) == STATUS_NOT_FOUND);
    K_Settle();
    assert(eventRemoves == 2 && AvsReferences == 1);
    id.Flags = KSEVENT_TYPE_ENABLE;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), KernelMode), STATUS_SUCCESS, 0);
    KeClearEvent(&target);
    KsGenerateEvents(file.FsContext, &custom, 1, 0, NULL, removeDuringMatch, &file);
    K_Settle();
    assert(eventCleanupFinished && !target.State);
    assert(eventRemoves == 3 && AvsReferences == 1);
    expect(send(IRP_MJ_CLOSE, 0, &file), STATUS_SUCCESS, 0);
    end();
}

static PKSWORKER worker;
static ULONG tasks;
static BOOLEAN unregistered;

static VOID NTAPI runCounted(PVOID ignored)
{
    (void)ignored;
    assert(!K_SpinLocksHeld() && KeGetCurrentIrql() == PASSIVE_LEVEL);
    do { ++tasks; } while (KsDecrementCountedWorker(worker));
}

static VOID stopWorker(PVOID ignored)
{
    (void)ignored;
    KsUnregisterWorker(worker);
    unregistered = TRUE;
}

static VOID workRundown(VOID)
{
    WORK_QUEUE_ITEM item;
    begin();
    ExInitializeWorkItem(&item, runCounted, NULL);
    K_FailAllocAt = 1;
    assert(KsRegisterCountedWorker(DelayedWorkQueue, &item, &worker) == STATUS_INSUFFICIENT_RESOURCES && !worker);
    assert(KsRegisterCountedWorker(DelayedWorkQueue, &item, &worker) == STATUS_SUCCESS);
    K_Spawn("unregister", stopWorker, NULL);
    assert(KsIncrementCountedWorker(worker) == 1);
    assert(KsIncrementCountedWorker(worker) == 2 && !tasks && !unregistered);
    K_Settle();
    assert(tasks == 2 && unregistered);
    end();
}

static VOID sendPower(UCHAR minor, DEVICE_POWER_STATE state)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_POWER;
    stack->MinorFunction = minor;
    stack->Parameters.Power.Type = DevicePowerState;
    stack->Parameters.Power.State.DeviceState = state;
    assert(K_Send(fdo, irp) == STATUS_SUCCESS);
    expect(irp, STATUS_SUCCESS, 0);
}

static VOID deviceMutex(VOID)
{
    PKSFILTERFACTORY factory;
    unsigned starts = postStarts;
    beginStarted();
    assert(postStarts == starts + 1);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"power", NULL, 0,
                                 factorySleep, factoryWake, &factory) == STATUS_SUCCESS);
    expect(send(IRP_MJ_PNP, IRP_MN_QUERY_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    sendPower(IRP_MN_QUERY_POWER, PowerDeviceD3);
    sendPower(IRP_MN_SET_POWER, PowerDeviceD3);
    sendPower(IRP_MN_SET_POWER, PowerDeviceD0);
    assert(queryStops == 1 && queryRemoves == 1 && queryPowers == 1 && setPowers == 2 && sleeps == 1 && wakes == 1);
    end();
}

typedef struct {
    KSPIN_DESCRIPTOR_EX Base;
    ULONG Tail[2];
} EXTENDED_PIN;

static VOID pinDescriptors(VOID)
{
    EXTENDED_PIN extended = {.Base = pins[0], .Tail = {0x417, 0x261}};
    KSFILTER_DESCRIPTOR descriptor = filterDescriptor;
    KSFILTER_DESCRIPTOR malformed = filterDescriptor;
    PKSFILTERFACTORY factory;
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    ULONG id = 0x42;

    beginStarted();
    malformed.PinDescriptors = NULL;
    malformed.PinDescriptorsCount = 0;
    malformed.PinDescriptorSize = sizeof(KSPIN_DESCRIPTOR_EX) / 2;
    assert(KsCreateFilterFactory(fdo, &malformed, L"small", NULL, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    setupFilter(&filter, L"small");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    assert(KsFilterCreatePinFactory(filter.FsContext, pins, &id) == STATUS_INVALID_PARAMETER && id == 0x42);
    assert(((PKSFILTER)filter.FsContext)->Descriptor == &malformed);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);

    descriptor.PinDescriptors = &extended.Base;
    descriptor.PinDescriptorSize = sizeof(extended);
    assert(KsCreateFilterFactory(fdo, &descriptor, L"extended", NULL, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    setupFilter(&filter, L"extended");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, name);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    const EXTENDED_PIN *live = (const EXTENDED_PIN *)((PKSPIN)pin.FsContext)->Descriptor;
    assert(live != &extended && live->Tail[0] == extended.Tail[0] && live->Tail[1] == extended.Tail[1]);
    assert(KsFilterCreatePinFactory(filter.FsContext, pins, &id) == STATUS_SUCCESS && id == 1);
    assert(live->Tail[1] == 0x261);
    const EXTENDED_PIN *table = (const EXTENDED_PIN *)((PKSFILTER)filter.FsContext)->Descriptor->PinDescriptors;
    assert(table[0].Tail[0] == 0x417 && !table[1].Tail[0] && !table[1].Tail[1]);
    assert(KsFilterCreatePinFactory(filter.FsContext, &table[1].Base, &id) == STATUS_SUCCESS && id == 2);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static VOID formatRetry(VOID)
{
    KSDATARANGE first = range, other = range, second = range;
    PKSDATARANGE matching[] = {&first, &other, &second};
    KSPIN_DESCRIPTOR_EX pinDescriptor = pins[0];
    KSFILTER_DESCRIPTOR descriptor = filterDescriptor;
    PKSFILTERFACTORY factory;
    FILE_OBJECT filter, file;
    WCHAR name[128];
    KSIDENTIFIER id = {.Set = connectionSet, .Id = KSPROPERTY_CONNECTION_DATAFORMAT, .Flags = KSPROPERTY_TYPE_SET};
    PKSPIN pin;
    PKSDATAFORMAT prior;

    first.MajorFormat = second.MajorFormat = custom;
    other.MajorFormat = pinSet;
    pinDescriptor.PinDescriptor.DataRanges = matching;
    pinDescriptor.PinDescriptor.DataRangesCount = sizeof(matching) / sizeof(matching[0]);
    descriptor.PinDescriptors = &pinDescriptor;
    beginStarted();
    assert(KsCreateFilterFactory(fdo, &descriptor, L"ranges", NULL, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    setupFilter(&filter, L"ranges");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPinTo(&file, &filter, name, 0, NULL, &first);
    retryRanges[0] = &first;
    retryRanges[1] = &second;
    formatCalls = 0;
    formatStatus = STATUS_NO_MATCH;
    finalFormatStatus = STATUS_SUCCESS;
    expect(send(IRP_MJ_CREATE, 0, &file), STATUS_SUCCESS, 0);
    assert(formatCalls == 2);
    pin = file.FsContext;
    prior = pin->ConnectionFormat;
    first.SampleSize = 8;
    formatCalls = 0;
    formatStatus = STATUS_UNSUCCESSFUL;
    expect(ioctl(&file, IOCTL_KS_PROPERTY, &id, sizeof(id), &first, sizeof(first), KernelMode), STATUS_UNSUCCESSFUL, 0);
    assert(formatCalls == 1 && pin->ConnectionFormat == prior);
    formatCalls = 0;
    formatStatus = finalFormatStatus = STATUS_NO_MATCH;
    expect(ioctl(&file, IOCTL_KS_PROPERTY, &id, sizeof(id), &first, sizeof(first), KernelMode), STATUS_NO_MATCH, 0);
    assert(formatCalls == 2 && pin->ConnectionFormat == prior);
    formatCalls = 0;
    finalFormatStatus = STATUS_SUCCESS;
    expect(ioctl(&file, IOCTL_KS_PROPERTY, &id, sizeof(id), &first, sizeof(first), KernelMode), STATUS_SUCCESS, 0);
    assert(formatCalls == 2 && pin->ConnectionFormat->SampleSize == 8);
    retryRanges[0] = NULL;
    expect(send(IRP_MJ_CLOSE, 0, &file), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

/* IKsControl's vtable order and IID are from XP DDK 5.1.2600.1106 inc/crt/ks.h. */
typedef struct TEST_CONTROL TEST_CONTROL;
typedef NTSTATUS (NTAPI *TEST_CONTROL_CALL)(TEST_CONTROL *, PKSIDENTIFIER, ULONG, PVOID, ULONG, PULONG);
struct TEST_CONTROL {
    const struct {
        NTSTATUS (NTAPI *QueryInterface)(TEST_CONTROL *, const GUID *, PVOID *);
        ULONG (NTAPI *AddRef)(TEST_CONTROL *);
        ULONG (NTAPI *Release)(TEST_CONTROL *);
        TEST_CONTROL_CALL Property, Method, Event;
    } *Vtbl;
};

static VOID connectedControls(VOID)
{
    static const GUID iid = {0x28f54685, 0x06fd, 0x11d2, {0xb2,0x7a,0,0xa0,0xc9,0x22,0x31,0x96}};
    static const GUID zero = {0};
    FILE_OBJECT filter, source, sink;
    WCHAR sourceName[128], sinkName[128];
    KSPIN_DESCRIPTOR_EX sourceDescriptor = pins[0];
    TEST_CONTROL *pinControl, *filterControl;
    PVOID iface;
    ULONG pinId, result, bytes;
    GUID listed;
    KEVENT a, b;
    KSEVENTDATA one = {.NotificationType = KSEVENTF_EVENT_HANDLE};
    KSEVENTDATA two = {.NotificationType = KSEVENTF_EVENT_HANDLE};
    KSIDENTIFIER id = {.Set = custom, .Flags = KSPROPERTY_TYPE_GET};
    static UCHAR oversized[AVS_MAX_BUFFER];
    unsigned removed = eventRemoves;

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    sourceDescriptor.PinDescriptor.Communication = KSPIN_COMMUNICATION_SOURCE;
    sourceDescriptor.PinDescriptor.DataFlow = KSPIN_DATAFLOW_IN;
    assert(KsFilterCreatePinFactory(filter.FsContext, &sourceDescriptor, &pinId) == STATUS_SUCCESS);
    setupPin(&sink, &filter, sinkName);
    expect(send(IRP_MJ_CREATE, 0, &sink), STATUS_SUCCESS, 0);
    setupPinTo(&source, &filter, sourceName, pinId, &sink, &range);
    expect(send(IRP_MJ_CREATE, 0, &source), STATUS_SUCCESS, 0);
    assert(KsPinGetConnectedPinInterface(source.FsContext, &iid, &iface) == STATUS_SUCCESS);
    pinControl = iface;
    assert(KsPinGetConnectedFilterInterface(source.FsContext, &iid, &iface) == STATUS_SUCCESS);
    filterControl = iface;
    result = 0;
    assert(pinControl->Vtbl->Property(pinControl, &id, sizeof(id), &result, sizeof(result), &bytes) == STATUS_SUCCESS);
    assert(result == 0x1721 && bytes == sizeof(result));
    id.Id = 9;
    id.Flags = KSMETHOD_TYPE_SEND;
    result = 3;
    assert(filterControl->Vtbl->Method(filterControl, &id, sizeof(id), &result, sizeof(result), &bytes) == STATUS_SUCCESS);
    assert(result == 7 && bytes == sizeof(result));

    id.Flags = KSEVENT_TYPE_SETSUPPORT;
    assert(filterControl->Vtbl->Event(filterControl, &id, sizeof(id), NULL, 0, &bytes) == STATUS_SUCCESS && !bytes);
    id.Set = pinSet;
    assert(filterControl->Vtbl->Event(filterControl, &id, sizeof(id), NULL, 0, &bytes) == STATUS_NOT_FOUND);
    id.Set = zero;
    assert(filterControl->Vtbl->Event(filterControl, &id, sizeof(id), &listed, sizeof(listed), &bytes) == STATUS_SUCCESS);
    assert(bytes == sizeof(listed) && WkAvsGuid(&listed, &custom));
    id.Set = custom;
    id.Id = 1;
    id.Flags = KSEVENT_TYPE_BASICSUPPORT;
    result = 0;
    assert(pinControl->Vtbl->Event(pinControl, &id, sizeof(id), &result, sizeof(result), &bytes) == STATUS_SUCCESS);
    assert(bytes == sizeof(result) && (result & KSEVENT_TYPE_ENABLE));

    KeInitializeEvent(&a, NotificationEvent, FALSE);
    KeInitializeEvent(&b, NotificationEvent, FALSE);
    one.EventHandle.Event = &a;
    two.EventHandle.Event = &b;
    id.Set = custom;
    id.Flags = KSEVENT_TYPE_ENABLE;
    id.Id = 2;
    assert(pinControl->Vtbl->Event(pinControl, &id, sizeof(id), oversized, sizeof(oversized), &bytes) ==
           STATUS_INVALID_BUFFER_SIZE && !bytes);
    id.Id = 3;
    assert(pinControl->Vtbl->Event(pinControl, &id, sizeof(id), &one, sizeof(one), &bytes) ==
           STATUS_INVALID_BUFFER_SIZE && !bytes);
    id.Id = 1;
    assert(pinControl->Vtbl->Event(pinControl, &id, sizeof(id), &one, sizeof(one), &bytes) == STATUS_SUCCESS);
    assert(pinControl->Vtbl->Event(pinControl, &id, sizeof(id), &two, sizeof(two), &bytes) == STATUS_SUCCESS);
    assert(pinControl->Vtbl->Event(pinControl, NULL, 0, &one, sizeof(one), &bytes) == STATUS_SUCCESS && !bytes);
    KsGenerateEvents(sink.FsContext, &custom, 1, 0, NULL, NULL, NULL);
    assert(!a.State && b.State && eventRemoves == removed + 1);

    assert(pinControl->Vtbl->Release(pinControl) == 0);
    assert(filterControl->Vtbl->Release(filterControl) == 0);
    expect(send(IRP_MJ_CLOSE, 0, &source), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &sink), STATUS_SUCCESS, 0);
    assert(eventRemoves == removed + 2);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static VOID removeOnThread(PVOID unused)
{
    (void)unused;
    expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
}

static VOID closeOnThread(PVOID file)
{
    expect(send(IRP_MJ_CLOSE, 0, file), STATUS_SUCCESS, 0);
}

static VOID removal(VOID)
{
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    KEVENT target, gate;
    KSEVENTDATA event = {.NotificationType = KSEVENTF_EVENT_HANDLE};
    KSIDENTIFIER id = {.Set = custom, .Id = 1, .Flags = KSEVENT_TYPE_ONESHOT};
    KT *remover, *closer;
    PIRP request;
    PKSFILTERFACTORY factory;
    ULONG value = 0;
    unsigned filters = filterCloses, pinsClosed = pinCloses, disconnected = disconnects;
    unsigned removed = removes, retired = eventRemoves;

    beginStarted();
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"retired", NULL, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    setupFilter(&filter, L"retired");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, name);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    assert(KsFreeObjectCreateItemsByContext(device, factory) == STATUS_SUCCESS);
    KeInitializeEvent(&target, NotificationEvent, FALSE);
    KeInitializeEvent(&gate, NotificationEvent, FALSE);
    event.EventHandle.Event = &target;
    expect(ioctl(&pin, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), KernelMode), STATUS_SUCCESS, 0);
    eventRemoveGate = &gate;
    assert(KsGenerateEvent(eventEntry) == STATUS_SUCCESS && target.State);

    id.Id = 0;
    id.Flags = KSPROPERTY_TYPE_GET;
    pendProperty = TRUE;
    request = ioctl(&pin, IOCTL_KS_PROPERTY, &id, sizeof(id), &value, sizeof(value), UserMode);
    assert(pending && !request->Completed);
    pendProperty = FALSE;
    pinCloseStatus = STATUS_PENDING;
    remover = K_Spawn("device remove", removeOnThread, NULL);
    K_Settle();
    expect(request, STATUS_CANCELLED, 0);
    assert(!K_Ended(remover) && !fdo->Deleted && !K_InterfacesOn());
    assert(pinCloses == pinsClosed && eventRemoves == retired && removes == removed && !K_MdlLive());
    expect(ioctl(&pin, IOCTL_KS_PROPERTY, &id, sizeof(id), &value, sizeof(value), KernelMode), STATUS_DELETE_PENDING, 0);
    KeSetEvent(&gate, 0, FALSE);
    K_Settle();
    eventRemoveGate = NULL;
    assert(eventRemoves == retired + 1 && disconnects == disconnected + 1 && pinCloses == pinsClosed + 1);
    assert(pending && !K_Ended(remover) && !fdo->Deleted && filterCloses == filters);
    closer = K_Spawn("file close", closeOnThread, &pin);
    K_Settle();
    assert(!K_Ended(closer) && pinCloses == pinsClosed + 1);
    completePending(STATUS_SUCCESS, 0);
    assert(K_Ended(closer) && K_Ended(remover) && fdo->Deleted && !pdo->AttachedDevice);
    assert(removes == removed + 1 && filterCloses == filters + 1 && pinClosedAt < filterClosedAt);
    assert(!pin.FsContext && !pin.FsContext2 && !filter.FsContext && !filter.FsContext2);
    expect(send(IRP_MJ_CLEANUP, 0, &filter), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    assert(filterCloses == filters + 1);
    end();

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, name);
    pinStatus = pinCloseStatus = STATUS_PENDING;
    request = send(IRP_MJ_CREATE, 0, &pin);
    remover = K_Spawn("device remove", removeOnThread, NULL);
    K_Settle();
    assert(pending && !request->Completed && !K_Ended(remover) && !fdo->Deleted);
    completePending(STATUS_SUCCESS, 0);
    assert(pending && !request->Completed && !K_Ended(remover) && !fdo->Deleted);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_DELETE_PENDING, 0);
    assert(K_Ended(remover) && !pin.FsContext && !filter.FsContext && fdo->Deleted);
    end();

    begin();
    attach();
    startStatus = STATUS_PENDING;
    request = send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL);
    filters = postStarts;
    remover = K_Spawn("device remove", removeOnThread, NULL);
    K_Settle();
    assert(pending && !request->Completed && !K_Ended(remover) && !fdo->Deleted);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_DELETE_PENDING, 0);
    assert(K_Ended(remover) && fdo->Deleted && postStarts == filters);
    end();
}

int main(void)
{
    faults();
    lifecycle();
    controls();
    eventRundown();
    workRundown();
    deviceMutex();
    pinDescriptors();
    formatRetry();
    connectedControls();
    removal();
    puts("avstream_objects_test: lifetimes, callbacks, descriptors, formats, controls, events and workers passed");
    return 0;
}
