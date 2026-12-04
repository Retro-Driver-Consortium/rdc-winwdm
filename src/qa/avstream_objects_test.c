/* AVStream lifetime and automation host fixture (design record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/ks_avstream_private.h"
#include "kern.h"
#include "avstream_video.h"
#include "usb_bridge_host/bridge.h"
#include "../host/husb_bridge.h"
#include <usb.h>
#include <usbioctl.h>
#include <assert.h>
#include <stdio.h>

extern unsigned AvsIrps, AvsFailIrpAt, AvsReferences, AvsCacheWrites, AvsMapFaultAt;
extern BOOLEAN AvsSemaphoreLimit;
extern HANDLE AvsSemaphoreHandle;
PVOID NTAPI WkW120AvsAddress(const char *name);
static BOOLEAN use9xMapper;
BOOLEAN WkW120AvsUses9xMapper(VOID) { return use9xMapper; }
static PDRIVER_OBJECT lowerDriver, driver;
static PDEVICE_OBJECT pdo, fdo;
static PKSDEVICE device;
static PIRP pending;
static NTSTATUS addStatus, startStatus, filterStatus, pinStatus, formatStatus, closeStatus, pinCloseStatus;
static unsigned filterCloses, pinCloses, propertyCalls, methodCalls, eventRemoves, intersectionCalls;
static unsigned sequence, pinClosedAt, filterClosedAt;
static unsigned postStarts, queryStops, queryRemoves, queryPowers, setPowers, sleeps, wakes;
static unsigned disconnects, removes;
static PKSFILTERFACTORY removingFactory;
static ULONG factoryFrees;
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
    assert(!fdo->Deleted && pdo->AttachedDevice == fdo && !K_InterfacesOn());
    if (removingFactory) {
        assert(KsGetFirstChild(d) == removingFactory && !KsGetFirstChild(removingFactory));
        assert(!factoryFrees && *(ULONG *)removingFactory->Context == 42);
    }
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

static PIRP sendMode(UCHAR major, UCHAR minor, PFILE_OBJECT file, KPROCESSOR_MODE mode)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = major;
    s->MinorFunction = minor;
    s->FileObject = file;
    irp->RequestorMode = mode;
    NTSTATUS status = K_Send(fdo, irp);
    if (status != STATUS_PENDING) assert(irp->Completed == 1 && irp->IoStatus.Status == status);
    return irp;
}

static PIRP send(UCHAR major, UCHAR minor, PFILE_OBJECT file)
{
    return sendMode(major, minor, file, KernelMode);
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

static VOID expectAt(int line, PIRP irp, NTSTATUS status, ULONG size)
{
    if (irp->Completed != 1 || irp->IoStatus.Status != status || irp->IoStatus.Information != size)
        fprintf(stderr, "line %d completed %u status %x expected %x info %lu expected %lu\n",
                line, irp->Completed, (unsigned)irp->IoStatus.Status, (unsigned)status,
                (unsigned long)irp->IoStatus.Information, (unsigned long)size);
    assert(irp->Completed == 1 && irp->IoStatus.Status == status && irp->IoStatus.Information == size);
    K_FreeIrp(irp);
}

#define expect(...) expectAt(__LINE__, __VA_ARGS__)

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

static VOID newFixture(VOID)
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
}

static VOID beginWithDescriptor(const KSDEVICE_DESCRIPTOR *descriptor)
{
    newFixture();
    assert(KsInitializeDriver(driver, NULL, descriptor) == STATUS_SUCCESS);
}

static VOID begin(VOID) { beginWithDescriptor(&deviceDescriptor); }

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

static VOID legacyDeviceDescriptor(VOID)
{
    const KSDEVICE_DESCRIPTOR descriptor = { &deviceDispatch, 0, NULL, 0 };
    unsigned previousPostStarts = postStarts;

    beginWithDescriptor(&descriptor);
    assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_SUCCESS);
    fdo = pdo->AttachedDevice;
    assert(fdo && device && device->Descriptor == &descriptor && !KsGetFirstChild(device));
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    assert(device->Started && postStarts == previousPostStarts + 1 && !K_InterfacesOn());
    end();
}

static VOID versionTwoDeviceDescriptor(VOID)
{
    const struct {
        KSDEVICE_DESCRIPTOR Base;
        ULONG Flags;
        PVOID Alignment;
    } descriptor = { { &deviceDispatch, 1, filters, KSDEVICE_DESCRIPTOR_VERSION_2 }, 1, NULL };
    KSDEVICE_DESCRIPTOR malformed = descriptor.Base;
    const KSDEVICE_DESCRIPTOR unknown = { &deviceDispatch, 1, filters, 0x120 };
    PDRIVER_OBJECT extraDriver;
    unsigned previousPostStarts = postStarts;

    beginWithDescriptor(&descriptor.Base);
    attach();
    assert(device->Descriptor == &descriptor.Base);
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    assert(device->Started && postStarts == previousPostStarts + 1 && K_InterfacesOn() == 2);

    extraDriver = K_NewDriver();
    assert(KsInitializeDriver(extraDriver, NULL, &unknown) == STATUS_INVALID_PARAMETER);
    assert(!extraDriver->DriverExtension->AddDevice);
    malformed.FilterDescriptors = NULL;
    assert(KsInitializeDriver(extraDriver, NULL, &malformed) == STATUS_INVALID_PARAMETER);
    assert(!extraDriver->DriverExtension->AddDevice);
    K_DestroyDriver(extraDriver);
    end();
}

static VOID setupFilter(PFILE_OBJECT file, PCWSTR name)
{
    memset(file, 0, sizeof(*file));
    file->DeviceObject = fdo;
    RtlInitUnicodeString(&file->FileName, name);
}

static VOID setupPinTo(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name,
                       ULONG id, PFILE_OBJECT peer, const KSDATAFORMAT *format)
{
    static const WCHAR prefix[] = KSSTRING_Pin L"\\";
    static const KSPIN_INTERFACE interface = {{STATIC_KSINTERFACESETID_Standard, 0, 0}};
    static const KSPIN_MEDIUM medium = {{STATIC_KSMEDIUMSETID_Standard, 0, 0}};
    KSPIN_CONNECT connect = {0};
    UCHAR *bytes = (UCHAR *)name + sizeof(prefix) - sizeof(WCHAR);
    connect.Interface = interface;
    connect.Medium = medium;
    connect.PinId = id;
    connect.PinToHandle = peer;
    memcpy(name, prefix, sizeof(prefix) - sizeof(WCHAR));
    memcpy(bytes, &connect, sizeof(connect));
    memcpy(bytes + sizeof(connect), format, format->FormatSize);
    memset(file, 0, sizeof(*file));
    file->DeviceObject = fdo;
    file->RelatedFileObject = parent;
    file->FileName.Buffer = name;
    file->FileName.Length = file->FileName.MaximumLength = sizeof(prefix) - sizeof(WCHAR) +
        sizeof(connect) + format->FormatSize;
}

static VOID setupPin(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name)
{
    setupPinTo(file, parent, name, 0, NULL, &range);
}

static VOID pinConnect9x(VOID)
{
    static const WCHAR prefix[] = KSSTRING_Pin L"\\";
    static WCHAR inlineName[128];
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    UCHAR *request = (UCHAR *)inlineName + sizeof(prefix) - sizeof(WCHAR);
    ULONG invalid = 0;
    ULONG size = sizeof(range);

    begin();
    attach();
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    setupFilter(&filter, L"\\GLOBAL");
    expect(sendMode(IRP_MJ_CREATE, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, inlineName);
    memcpy(name, prefix, sizeof(prefix) - sizeof(WCHAR));
    memcpy((UCHAR *)name + sizeof(prefix) - sizeof(WCHAR), &request, sizeof(request));
    pin.FileName.Buffer = name;
    pin.FileName.Length = pin.FileName.MaximumLength = sizeof(prefix) - sizeof(WCHAR) + sizeof(request);
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
    use9xMapper = TRUE;
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_INVALID_BUFFER_SIZE, 0);
    AvsMapFaultAt = 2;
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_ACCESS_VIOLATION, 0);
    assert(!AvsMapFaultAt && !pin.FsContext);
    memcpy(request + sizeof(KSPIN_CONNECT), &invalid, sizeof(invalid));
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
    memcpy(request + sizeof(KSPIN_CONNECT), &size, sizeof(size));
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_SUCCESS, 0);
    use9xMapper = FALSE;
    expect(send(IRP_MJ_CLEANUP, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLEANUP, 0, &filter), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    end();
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

typedef struct {
    KSOBJECT_BAG Bag;
    PKSPIN Pin;
    unsigned Closes;
    unsigned *Frees;
} BAG_TEST_ITEM;

static VOID __cdecl freeBagItem(PVOID data)
{
    BAG_TEST_ITEM *item = data;
    AVS_OBJECT *owner = WkAvsObject(item->Bag);
    assert(owner && KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    assert(owner->Device->BagLock.Owner != K_ThreadCurrent());
    assert(owner->Device->Control.Owner != K_ThreadCurrent());
    assert(owner->Filter->Control.Owner != K_ThreadCurrent());
    if (item->Pin) {
        assert(item->Pin->Bag == item->Bag && item->Pin->Descriptor->Dispatch);
        assert(item->Pin->ConnectionFormat->FormatSize >= sizeof(KSDATAFORMAT));
    }
    assert(pinCloses == item->Closes && !*item->Frees);
    assert(KsRemoveItemFromObjectBag(item->Bag, data, TRUE) == 0);
    ++*item->Frees;
    ExFreePool(data);
}

#ifdef WK_AVS_TEST_X86
static VOID __attribute__((stdcall)) freeBagItemStdcall(PVOID data)
{
    freeBagItem(data);
}

static VOID bagCallbackConventions(VOID)
{
    static const PFNKSFREE routines[] = {freeBagItem, (PFNKSFREE)freeBagItemStdcall};
    FILE_OBJECT filter;
    KSOBJECT_BAG bag;
    unsigned i;

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    bag = ((PKSFILTER)filter.FsContext)->Bag;
    for (i = 0; i < sizeof(routines) / sizeof(routines[0]); ++i) {
        unsigned removed = 0, drained = 0;
        ULONG left;
        ULONG_PTR before, after;
        BAG_TEST_ITEM *first = ExAllocatePool(PagedPool, sizeof(*first));
        BAG_TEST_ITEM *last = ExAllocatePool(PagedPool, sizeof(*last));

        assert(first && last);
        *first = (BAG_TEST_ITEM){bag, NULL, pinCloses, &removed};
        *last = (BAG_TEST_ITEM){bag, NULL, pinCloses, &drained};
        assert(KsAddItemToObjectBag(bag, first, routines[i]) == STATUS_SUCCESS);
        assert(KsAddItemToObjectBag(bag, last, routines[i]) == STATUS_SUCCESS);

        __asm__ volatile ("movl %%esp, %0" : "=r"(before) : : "memory");
        left = KsRemoveItemFromObjectBag(bag, first, TRUE);
        __asm__ volatile ("movl %%esp, %0" : "=r"(after) : : "memory");
        assert(before == after && left == 1 && removed == 1 && !drained);

        __asm__ volatile ("movl %%esp, %0" : "=r"(before) : : "memory");
        WkAvsDrainBag(WkAvsObject(bag));
        __asm__ volatile ("movl %%esp, %0" : "=r"(after) : : "memory");
        assert(before == after && removed == 1 && drained == 1);
    }
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
    puts("avstream_objects_test: cdecl and stdcall bag callbacks preserved ESP");
}
#endif

static PVOID addBagItem(KSOBJECT_BAG bag, PKSPIN pin, unsigned closes, unsigned *frees)
{
    BAG_TEST_ITEM *item = ExAllocatePool(PagedPool, sizeof(*item));
    assert(item);
    *item = (BAG_TEST_ITEM){bag, pin, closes, frees};
    assert(KsAddItemToObjectBag(bag, item, freeBagItem) == STATUS_SUCCESS);
    return item;
}

static VOID pinBagClose(BOOLEAN pendClose)
{
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    PIRP close;
    PKSPIN live;
    KSOBJECT_BAG bag, filterBag;
    unsigned early = 0, caller = 0, pinOnly = 0, shared = 0, lastAtPin = 0, lastAtFilter = 0;
    PVOID item;

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    filterBag = ((PKSFILTER)filter.FsContext)->Bag;
    setupPin(&pin, &filter, name);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    live = pin.FsContext;
    bag = live->Bag;

    item = addBagItem(bag, live, pinCloses, &early);
    assert(KsRemoveItemFromObjectBag(bag, item, TRUE) == 1 && early == 1);
    assert(KsRemoveItemFromObjectBag(bag, item, TRUE) == 0);
    item = addBagItem(bag, live, pinCloses, &caller);
    assert(KsRemoveItemFromObjectBag(bag, item, FALSE) == 1 && !caller);
    ExFreePool(item);

    addBagItem(bag, live, pinCloses + 1, &pinOnly);
    item = addBagItem(filterBag, NULL, pinCloses + 1, &shared);
    assert(KsAddItemToObjectBag(bag, item, freeBagItem) == STATUS_SUCCESS);
    item = addBagItem(bag, live, pinCloses + 1, &lastAtPin);
    assert(KsAddItemToObjectBag(filterBag, item, freeBagItem) == STATUS_SUCCESS);
    assert(KsRemoveItemFromObjectBag(filterBag, item, FALSE) == 2 && !lastAtPin);
    item = addBagItem(filterBag, NULL, pinCloses + 1, &lastAtFilter);
    assert(KsAddItemToObjectBag(bag, item, freeBagItem) == STATUS_SUCCESS);
    assert(KsRemoveItemFromObjectBag(bag, item, TRUE) == 2 && !lastAtFilter);

    pinCloseStatus = pendClose ? STATUS_PENDING : STATUS_SUCCESS;
    close = send(IRP_MJ_CLOSE, 0, &pin);
    if (pendClose) {
        assert(!close->Completed && pin.FsContext == live && !pinOnly && !lastAtPin);
        completePending(STATUS_SUCCESS, 0);
    }
    expect(close, STATUS_SUCCESS, 0);
    assert(!pin.FsContext && early == 1 && !caller && pinOnly == 1 && lastAtPin == 1);
    assert(!shared && !lastAtFilter);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    assert(shared == 1 && lastAtFilter == 1);
    end();
}

static unsigned failedPinFrees;

static NTSTATUS NTAPI failPinWithBagItem(PKSPIN pin, PIRP irp)
{
    (void)irp;
    addBagItem(pin->Bag, pin, pinCloses, &failedPinFrees);
    return STATUS_UNSUCCESSFUL;
}

static VOID failedPinBagCreate(VOID)
{
    const KSPIN_DISPATCH callbacks = {.Create = failPinWithBagItem};
    KSPIN_DESCRIPTOR_EX descriptor = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    ULONG id;

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    descriptor.Dispatch = &callbacks;
    assert(KsFilterCreatePinFactory(filter.FsContext, &descriptor, &id) == STATUS_SUCCESS);
    setupPinTo(&pin, &filter, name, id, NULL, &range);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_UNSUCCESSFUL, 0);
    assert(failedPinFrees == 1 && !pin.FsContext);
    assert(!KsFilterGetChildPinCount(filter.FsContext, id));
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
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
    {
        AvsMapFaultAt = 2; /* input copied, output MDL locked when mapping raises */
        expect(ioctl(&filter, IOCTL_KS_PROPERTY, &id, sizeof(id), &out, sizeof(out), UserMode),
               STATUS_ACCESS_VIOLATION, 0);
        assert(!K_MdlLive() && !K_MdlLocked() && !K_MdlMapped() && !pending);
    }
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

static VOID nativeSemaphoreLimit(VOID)
{
    unsigned removed = eventRemoves;
    FILE_OBJECT file;
    KEVENT target; /* The test kernel models the semaphore signal as an event. */
    KSEVENTDATA event = {.NotificationType = KSEVENTF_SEMAPHORE_HANDLE};
    KSIDENTIFIER id = {.Set = custom, .Id = 1, .Flags = KSEVENT_TYPE_ENABLE};
    beginStarted();
    setupFilter(&file, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &file), STATUS_SUCCESS, 0);
    KeInitializeEvent(&target, NotificationEvent, FALSE);
    event.SemaphoreHandle.Semaphore = &target;
    event.SemaphoreHandle.Adjustment = 1;
    AvsSemaphoreHandle = &target;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), UserMode), STATUS_SUCCESS, 0);
    AvsSemaphoreLimit = TRUE;
    assert(KsGenerateEvent(eventEntry) == STATUS_SEMAPHORE_LIMIT_EXCEEDED && !target.State);
    AvsSemaphoreLimit = FALSE;
    assert(KsGenerateEvent(eventEntry) == STATUS_SUCCESS && target.State);
    expect(ioctl(&file, IOCTL_KS_DISABLE_EVENT, &event, sizeof(event), NULL, 0, UserMode), STATUS_SUCCESS, 0);
    assert(eventRemoves == removed + 1 && AvsReferences == 1);
    AvsSemaphoreHandle = NULL;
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
    assert(K_Send(fdo, irp) == STATUS_PENDING);
    K_Settle();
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

static VOID setState(PFILE_OBJECT pin, KSSTATE state)
{
    KSIDENTIFIER id = {.Set = connectionSet, .Id = KSPROPERTY_CONNECTION_STATE, .Flags = KSPROPERTY_TYPE_SET};
    expect(ioctl(pin, IOCTL_KS_PROPERTY, &id, sizeof(id), &state, sizeof(state), KernelMode), STATUS_SUCCESS, 0);
}

static PIRP streamIo(PFILE_OBJECT pin, BOOLEAN write, PVOID headers, ULONG bytes, KPROCESSOR_MODE mode)
{
    return ioctl(pin, write ? IOCTL_KS_WRITE_STREAM : IOCTL_KS_READ_STREAM, NULL, 0, headers, bytes, mode);
}

static VOID __cdecl freeRemovingFactoryItem(PVOID item)
{
    assert(*(ULONG *)item == 42);
    ++factoryFrees;
    WkAvsFree(item);
}

static VOID removeNativePrivate(BOOLEAN holdRead)
{
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    UCHAR data[16];
    KSSTREAM_HEADER sample = {.Size = sizeof(sample), .Data = data, .FrameExtent = sizeof(data)};
    PIRP read = NULL;
    ULONG *item;
    unsigned removed = removes, closed = pinCloses;

    beginStarted();
    use9xMapper = TRUE;
    removingFactory = KsGetFirstChild(device);
    item = WkAvsAlloc(sizeof(*item));
    assert(item);
    *item = 42;
    removingFactory->Context = item;
    factoryFrees = 0;
    assert(KsAddItemToObjectBag(removingFactory->Bag, item, freeRemovingFactoryItem) == STATUS_SUCCESS);
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, name);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    if (holdRead) {
        setState(&pin, KSSTATE_ACQUIRE);
        read = streamIo(&pin, FALSE, &sample, sizeof(sample), UserMode);
        assert(!read->Completed);
    } else {
        expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
        expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    }
    expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    if (read) expect(read, STATUS_DEVICE_REMOVED, 0);
    assert(!pin.FsContext && !filter.FsContext);
    assert(fdo->Deleted && removes == removed + 1 && pinCloses == closed + 1 && factoryFrees == 1);
    removingFactory = NULL;
    use9xMapper = FALSE;
    end();
}

static PDEVICE_OBJECT nativeFdo;
static PIRP nativeReadIrp;
static ULONG nativeSurprises, nativeRemoves;
static BOOLEAN nativeCompletesOnRemove;
static PFILE_OBJECT nativePin;
static UNICODE_STRING nativeLink;
static const GUID nativeCapture = {0x65e8773d, 0x8f56, 0x11d0, {0xa3,0xb9,0x00,0xa0,0xc9,0x22,0x31,0x96}};

static VOID NTAPI cancelNativeKsRead(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    assert(nativeReadIrp == irp);
    nativeReadIrp = NULL;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    /* Model the empty successful completion seen after CancelIo on Me. */
    irp->IoStatus.Information = 0;
    WkAvsComplete(irp, STATUS_SUCCESS);
}

static NTSTATUS NTAPI nativeKsFile(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    assert(dev == nativeFdo && stack->FileObject);
    if (stack->MajorFunction == IRP_MJ_CREATE) {
        assert(!nativePin);
        nativePin = stack->FileObject;
    } else {
        assert(nativePin == stack->FileObject && !nativeReadIrp);
        nativePin = NULL;
    }
    return WkAvsComplete(irp, STATUS_SUCCESS);
}

static NTSTATUS NTAPI nativeKsRead(PDEVICE_OBJECT dev, PIRP irp)
{
    assert(dev == nativeFdo && !nativeReadIrp && nativePin);
    assert(IoGetCurrentIrpStackLocation(irp)->FileObject == nativePin);
    nativeReadIrp = irp;
    if (!nativeCompletesOnRemove) IoSetCancelRoutine(irp, cancelNativeKsRead);
    IoMarkIrpPending(irp);
    return STATUS_PENDING;
}

static NTSTATUS NTAPI nativeKsPnp(PDEVICE_OBJECT dev, PIRP irp)
{
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    assert(dev == nativeFdo);
    if (minor == IRP_MN_START_DEVICE) {
        assert(IoRegisterDeviceInterface(pdo, &nativeCapture, NULL, &nativeLink) == STATUS_SUCCESS);
        assert(IoSetDeviceInterfaceState(&nativeLink, TRUE) == STATUS_SUCCESS);
    }
    if (minor == IRP_MN_SURPRISE_REMOVAL || minor == IRP_MN_REMOVE_DEVICE) {
        /* The lower provider owns withdrawal. An upper disable would
         * make this interface inactive before the first removal IRP. */
        assert(K_InterfacesOn() == !nativeSurprises);
        if (!nativeSurprises) assert(IoSetDeviceInterfaceState(&nativeLink, FALSE) == STATUS_SUCCESS);

        if (nativeCompletesOnRemove) {
            PIRP read = nativeReadIrp;
            assert(read && read->Cancel);
            nativeReadIrp = NULL;
            read->IoStatus.Information = 16;
            WkAvsComplete(read, STATUS_UNSUCCESSFUL);
        }
        assert(!nativeReadIrp);
        if (minor == IRP_MN_SURPRISE_REMOVAL) ++nativeSurprises;
        else {
            ++nativeRemoves;
            nativePin = NULL;
            RtlFreeUnicodeString(&nativeLink);
            IoDetachDevice(pdo);
        }
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(pdo, irp);
}

static NTSTATUS NTAPI nativeKsAdd(PDRIVER_OBJECT d, PDEVICE_OBJECT physical)
{
    nativeFdo = K_NewPdo(d);
    assert(IoAttachDeviceToDeviceStack(nativeFdo, physical) == physical);
    return STATUS_SUCCESS;
}

static PIRP sendNativeRead(PFILE_OBJECT file)
{
    PIRP read = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(read);
    stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    stack->FileObject = file;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_READ_STREAM;
    assert(K_Send(fdo, read) == STATUS_PENDING && !read->Completed);
    return read;
}

static VOID nativeKsBinding(BOOLEAN holdRead, BOOLEAN surprise, BOOLEAN delayed)
{
    typedef NTSTATUS (NTAPI *INSTALL_FILTER)(PDRIVER_OBJECT);
    INSTALL_FILTER install = (INSTALL_FILTER)WkW120AvsAddress("WkAvsInstallNativeFilter");
    FILE_OBJECT pin = {0};
    PIRP read;

    K_Init();
    assert(install);
    nativeSurprises = nativeRemoves = 0;
    nativeCompletesOnRemove = FALSE;
    lowerDriver = K_NewDriver();
    lowerDriver->MajorFunction[IRP_MJ_PNP] = lower;
    driver = K_NewDriver();
    pdo = K_NewPdo(lowerDriver);
    driver->DriverExtension->AddDevice = nativeKsAdd;
    driver->MajorFunction[IRP_MJ_PNP] = nativeKsPnp;
    driver->MajorFunction[IRP_MJ_CREATE] = driver->MajorFunction[IRP_MJ_CLOSE] = nativeKsFile;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = nativeKsRead;
    assert(install(driver) == STATUS_SUCCESS);
    assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_SUCCESS);
    fdo = nativeFdo->AttachedDevice;
    assert(pdo->AttachedDevice == nativeFdo && fdo && fdo->AttachedTo == nativeFdo);
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    assert(K_InterfacesOn() == 1);

    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    read = sendNativeRead(&pin);
    K_CancelIrp(read);
    expect(read, STATUS_CANCELLED, 0);
    nativeCompletesOnRemove = delayed;
    read = holdRead ? sendNativeRead(&pin) : NULL;
    if (!holdRead) expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    if (surprise) {
        expect(send(IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL, NULL), STATUS_SUCCESS, 0);
        assert(nativeSurprises == 1 && !nativeRemoves && !K_InterfacesOn() && !fdo->Deleted);
        if (read) expect(read, STATUS_DEVICE_REMOVED, 0);
        read = NULL;
    }
    expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    if (read) expect(read, STATUS_DEVICE_REMOVED, 0);
    assert(nativeSurprises == surprise && nativeRemoves == 1 && fdo->Deleted && !K_InterfacesOn());
    assert(!nativePin && !nativeReadIrp && !nativeFdo->AttachedDevice && !pdo->AttachedDevice);
    IoDeleteDevice(nativeFdo);
    end();
}


static VOID openEditedPin(PFILE_OBJECT filter, PFILE_OBJECT pin, WCHAR *path, const KSPIN_DESCRIPTOR_EX *desc)
{
    ULONG id;
    assert(KsFilterCreatePinFactory(filter->FsContext, desc, &id) == STATUS_SUCCESS);
    setupPinTo(pin, filter, path, id, NULL, &range);
    expect(send(IRP_MJ_CREATE, 0, pin), STATUS_SUCCESS, 0);
}

static ULONG streamCompletions, streamCancellations;
static PIRP firstReturn;

static VOID NTAPI streamReturned(PKSPIN pin, PIRP irp)
{
    assert(KsGetPinFromIrp(irp) == pin && !irp->Completed && !K_SpinLocksHeld());
    if (!streamCompletions) firstReturn = irp;
    ++streamCompletions;
}

static VOID NTAPI streamCancelled(PKSSTREAM_POINTER pointer)
{
    assert(KeGetCurrentIrql() == DISPATCH_LEVEL && !K_SpinLocksHeld());
    assert(pointer->Context && *(PULONG)pointer->Context == 71 && pointer->StreamHeader);
    ++streamCancellations;
}

static VOID streamPointers(VOID)
{
    FILE_OBJECT filter, pin;
    WCHAR path[128];
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    PKSPIN live;
    UCHAR data[32];
    UCHAR raw[1 + 2 * sizeof(KSSTREAM_HEADER) + 3];
    KSSTREAM_HEADER first = {.Size = sizeof(first) + 3, .Data = data + 1, .FrameExtent = 9};
    KSSTREAM_HEADER empty = {.Size = sizeof(empty)};
    KSSTREAM_HEADER extra = {.Size = sizeof(extra), .Data = data + 16, .FrameExtent = 11};
    PKSSTREAM_POINTER leading, trailing, clone;
    PIRP irp, later;
    LONG in, out;
    BOOLEAN atFirst, atLast;
    desc.Flags = KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING | KSPIN_FLAG_ENFORCE_FIFO |
                 KSPIN_FLAG_DISTINCT_TRAILING_EDGE;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, path, &desc);
    live = pin.FsContext;
    KsPinRegisterIrpCompletionCallback(live, streamReturned);
    streamCompletions = streamCancellations = 0;
    firstReturn = NULL;
    memset(raw, 0x5d, sizeof(raw));
    memcpy(raw + 1, &first, sizeof(first));
    memcpy(raw + 1 + first.Size, &empty, sizeof(empty));
    expect(streamIo(&pin, FALSE, raw, 0, KernelMode), STATUS_INVALID_BUFFER_SIZE, 0);
    K_FailLockAt = 2;
    expect(streamIo(&pin, FALSE, raw + 1, sizeof(raw) - 1, UserMode), STATUS_INVALID_USER_BUFFER, 0);
    assert(!K_MdlLive());
    {
        KSSTREAM_HEADER bad = {.Size = sizeof(bad), .FrameExtent = 5};
        expect(streamIo(&pin, FALSE, &bad, sizeof(bad), KernelMode), STATUS_INVALID_USER_BUFFER, 0);
        bad.Size = 0;
        expect(streamIo(&pin, FALSE, &bad, sizeof(bad), KernelMode), STATUS_INVALID_BUFFER_SIZE, 0);
        bad.Size = sizeof(bad);
        bad.OptionsFlags = KSSTREAM_HEADER_OPTIONSF_LOOPEDDATA;
        expect(streamIo(&pin, FALSE, &bad, sizeof(bad), KernelMode), STATUS_NOT_SUPPORTED, 0);
    }
    K_MapAtPageStart = 1;
    irp = streamIo(&pin, FALSE, raw + 1, sizeof(raw) - 1, UserMode);
    later = streamIo(&pin, FALSE, &extra, sizeof(extra), KernelMode);
    assert(!irp->Completed && !later->Completed && K_MdlLive() == 2);
    assert(KsPinGetAvailableByteCount(live, &in, &out) == STATUS_SUCCESS && !in && out == 20);
    leading = KsPinGetLeadingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_UNLOCKED);
    assert(leading && KsStreamPointerLock(leading) == STATUS_SUCCESS && leading->OffsetOut.Data == data + 1);
    assert(KsStreamPointerGetIrp(leading, &atFirst, &atLast) == irp && atFirst && !atLast);
    assert(KsStreamPointerAdvanceOffsets(leading, 1, 0, FALSE) == STATUS_INVALID_PARAMETER);
    assert(KsStreamPointerAdvanceOffsets(leading, 0, 10, FALSE) == STATUS_INVALID_PARAMETER);
    assert(KsStreamPointerClone(leading, streamCancelled, sizeof(ULONG), &clone) == STATUS_SUCCESS);
    *(PULONG)clone->Context = 71;
    assert(KsStreamPointerAdvanceOffsets(leading, 0, 4, FALSE) == STATUS_SUCCESS);
    assert(leading->OffsetOut.Count == 9 && leading->OffsetOut.Remaining == 5);
    assert(KsStreamPointerGetIrp(leading, &atFirst, &atLast) == irp && atFirst && !atLast);
    assert(clone->OffsetOut.Remaining == 9);
    assert(KsPinGetAvailableByteCount(live, NULL, &out) == STATUS_SUCCESS && out == 16);
    assert(KsStreamPointerAdvanceOffsets(leading, 0, 5, FALSE) == STATUS_SUCCESS);
    assert(KsStreamPointerGetIrp(leading, &atFirst, &atLast) == irp && !atFirst && atLast);
    assert(!leading->OffsetOut.Remaining);
    assert(KsStreamPointerAdvanceOffsets(leading, 0, 0, FALSE) == STATUS_SUCCESS);
    assert(leading->OffsetOut.Remaining == 11);
    KsStreamPointerAdvanceOffsetsAndUnlock(leading, 0, 3, FALSE);
    leading = KsPinGetLeadingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED);
    assert(leading && KsStreamPointerGetIrp(leading, NULL, NULL) == later);
    assert(leading->OffsetOut.Remaining == 8);
    KsStreamPointerAdvanceOffsetsAndUnlock(leading, 0, 8, FALSE);
    assert(!KsPinGetLeadingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED));
    trailing = KsPinGetTrailingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED);
    assert(trailing && KsStreamPointerGetIrp(trailing, NULL, NULL) == irp);
    assert(KsStreamPointerAdvanceOffsets(trailing, 0, 1, TRUE) == STATUS_SUCCESS);
    assert(KsStreamPointerGetIrp(trailing, &atFirst, &atLast) == irp && !atFirst && atLast);
    assert(KsStreamPointerAdvanceOffsets(trailing, 0, 0, TRUE) == STATUS_SUCCESS);
    assert(KsStreamPointerGetIrp(trailing, NULL, NULL) == later);
    KsStreamPointerAdvanceOffsetsAndUnlock(trailing, 0, 1, TRUE);
    assert(!KsPinGetTrailingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED));
    K_Settle();
    assert(!irp->Completed && !later->Completed);
    KsStreamPointerDelete(clone);
    K_Settle();
    assert(streamCompletions == 2 && firstReturn == irp && !streamCancellations);
    expect(irp, STATUS_SUCCESS, sizeof(raw) - 1);
    expect(later, STATUS_SUCCESS, sizeof(extra));
    memcpy(&first, raw + 1, sizeof(first));
    assert(first.Data == data + 1 && first.DataUsed == 9 && first.FrameExtent == 9 && raw[1 + sizeof(first)] == 0x5d);
    assert(extra.Data == data + 16 && extra.DataUsed == 11 && !K_MdlLive());

    extra.DataUsed = 0;
    irp = streamIo(&pin, FALSE, &extra, sizeof(extra), UserMode);
    leading = KsPinGetLeadingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED);
    assert(leading && KsStreamPointerClone(leading, streamCancelled, sizeof(ULONG), &clone) == STATUS_SUCCESS);
    *(PULONG)clone->Context = 71;
    K_CancelIrp(irp);
    K_Settle();
    assert(!irp->Completed && K_MdlLive() == 2 && streamCancellations == 1);
    KsStreamPointerUnlock(leading, FALSE);
    K_Settle();
    assert(!irp->Completed);
    KsStreamPointerDelete(clone);
    K_Settle();
    expect(irp, STATUS_CANCELLED, 0);
    assert(streamCompletions == 3 && !K_MdlLive());
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static VOID NTAPI attemptVideo(PKSPIN pin)
{
    AVS_VIDEO *video = pin->Context;
    ULONG calls = video->Calls;
    assert(WkAvsObject(pin)->Processing.Owner != K_ThreadCurrent());
    KsPinAcquireProcessingMutex(pin);
    KsPinReleaseProcessingMutex(pin);
    KsPinAttemptProcessing(pin, FALSE);
    assert(video->Calls == calls);
}

static NTSTATUS NTAPI setVideoState(PKSPIN pin, KSSTATE next, KSSTATE old)
{
    (void)old;
    if (next == KSSTATE_RUN) attemptVideo(pin);
    return STATUS_SUCCESS;
}

static VOID countedVideo(VOID)
{
    const KSPIN_DISPATCH callbacks = {
        .Process = WkAvsVideoProcess, .Reset = attemptVideo, .SetDeviceState = setVideoState
    };
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR path[128];
    AVS_VIDEO video = {0};
    UCHAR samples[2][AVS_VIDEO_BYTES];
    KSSTREAM_HEADER headers[] = {
        {.Size = sizeof(headers[0]), .Data = samples[0], .FrameExtent = sizeof(samples[0])},
        {.Size = sizeof(headers[0]), .Data = samples[1], .FrameExtent = sizeof(samples[1])}
    };
    PIRP read;
    PKSPIN live;
    KSRESET reset = KSRESET_BEGIN;
    KSSTREAM_HEADER shortFrame = {
        .Size = sizeof(shortFrame), .Data = samples[0], .FrameExtent = AVS_VIDEO_BYTES - 1
    };
    unsigned frame, i;
    desc.Dispatch = &callbacks;
    desc.Flags = KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY | KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING |
                 KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, path, &desc);
    live = pin.FsContext;
    live->Context = &video;
    read = streamIo(&pin, FALSE, headers, sizeof(headers), UserMode);
    setState(&pin, KSSTATE_PAUSE);
    KsPinAttemptProcessing(live, FALSE);
    K_Settle();
    assert(!video.Calls);
    KsPinGetAndGate(live)->Count = 0;
    setState(&pin, KSSTATE_RUN);
    K_Settle();
    assert(!video.Calls);
    KsPinAttemptProcessing(live, TRUE);
    K_Settle();
    assert(!video.Calls && !read->Completed);
    KsPinGetAndGate(live)->Count = 1;
    KsPinAcquireProcessingMutex(live);
    KsPinAttemptProcessing(live, TRUE);
    assert(!video.Calls);
    KsPinReleaseProcessingMutex(live);
    K_Settle();
    expect(read, STATUS_SUCCESS, sizeof(headers));
    assert(video.Calls == 2 && video.Frames == 2 && !video.Reentered && video.AtDispatch && !K_MdlLive());
    for (frame = 0; frame < 2; ++frame) {
        const ULONG flags = KSSTREAM_HEADER_OPTIONSF_TIMEVALID | KSSTREAM_HEADER_OPTIONSF_DURATIONVALID |
                            KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM;
        assert(headers[frame].Data == samples[frame] && headers[frame].DataUsed == AVS_VIDEO_BYTES &&
               headers[frame].PresentationTime.Time == (frame + 1) * 333333 &&
               headers[frame].Duration == 333333 && (headers[frame].OptionsFlags & flags) == flags);
        for (i = 0; i < AVS_VIDEO_BYTES; ++i) assert(samples[frame][i] == frame + 1 + i);
    }
    expect(ioctl(&pin, IOCTL_KS_RESET_STATE, &reset, sizeof(reset), NULL, 0, KernelMode),
           STATUS_SUCCESS, 0);
    read = streamIo(&pin, FALSE, &shortFrame, sizeof(shortFrame), UserMode);
    K_Settle();
    assert(!read->Completed && video.Calls == 2);
    reset = KSRESET_END;
    expect(ioctl(&pin, IOCTL_KS_RESET_STATE, &reset, sizeof(reset), NULL, 0, KernelMode),
           STATUS_SUCCESS, 0);
    K_Settle();
    expect(read, STATUS_BUFFER_TOO_SMALL, 0);
    assert(video.Calls == 3 && video.Frames == 2 && !K_MdlLive());
    read = streamIo(&pin, FALSE, headers, sizeof(headers), KernelMode);
    setState(&pin, KSSTATE_STOP);
    K_Settle();
    expect(read, STATUS_CANCELLED, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static NTSTATUS NTAPI videoIntersect(PVOID filter, PIRP irp, PKSP_PIN pin, PKSDATARANGE input,
                                     PKSDATARANGE matching, ULONG available, PVOID out, PULONG size)
{
    assert(filter == KsGetFilterFromIrp(irp) && pin->PinId == 0);
    assert(input->FormatSize == sizeof(*input) && matching->FormatSize == sizeof(*matching));
    *size = sizeof(WkAvsVideoFormat);
    if (available < *size) return available ? STATUS_BUFFER_TOO_SMALL : STATUS_BUFFER_OVERFLOW;
    memcpy(out, &WkAvsVideoFormat, *size);
    return STATUS_SUCCESS;
}

typedef struct {
    AVS_VIDEO Video;
    PIRP Assembly;
} CAPTURE_VIDEO;

static NTSTATUS NTAPI captureProcess(PKSPIN pin)
{
    CAPTURE_VIDEO *c = pin->Context;
    if (c->Assembly && c->Video.Frames < 2) assert(!c->Assembly->Completed);
    return WkAvsVideoProcess(pin);
}

static VOID captureState(PFILE_OBJECT pin, KSSTATE state)
{
    KSIDENTIFIER id = {.Set = connectionSet, .Id = KSPROPERTY_CONNECTION_STATE, .Flags = KSPROPERTY_TYPE_SET};
    expect(ioctl(pin, IOCTL_KS_PROPERTY, &id, sizeof(id), &state, sizeof(state), UserMode), STATUS_SUCCESS, 0);
}

typedef struct {
    PFILE_OBJECT Pin;
    PIRP Cancel, Close;
    KT *Origin;
} CAPTURE_TEARDOWN;

static VOID captureTeardown(PVOID context)
{
    CAPTURE_TEARDOWN *teardown = context;
    assert(K_ThreadCurrent() != teardown->Origin);
    if (teardown->Cancel) {
        K_CancelIrp(teardown->Cancel);
        K_CancelIrp(teardown->Cancel);
    } else {
        expect(sendMode(IRP_MJ_CLEANUP, 0, teardown->Pin, UserMode), STATUS_SUCCESS, 0);
        teardown->Close = sendMode(IRP_MJ_CLOSE, 0, teardown->Pin, UserMode);
    }
}

static NTSTATUS NTAPI sizedRangeHandler(PIRP irp, PKSIDENTIFIER id, PVOID output)
{
    (void)id;
    (void)output;
    irp->IoStatus.Information = 20000;
    return STATUS_BUFFER_TOO_SMALL;
}

static VOID largePinRanges(VOID)
{
    static const GUID pinSet = { STATIC_KSPROPSETID_Pin };
    const KSPROPERTY_ITEM item = {
        .PropertyId = KSPROPERTY_PIN_CONSTRAINEDDATARANGES,
        .GetPropertyHandler = sizedRangeHandler, .MinProperty = sizeof(KSP_PIN)
    };
    const KSPROPERTY_SET set = { &pinSet, 1, &item, 0, NULL };
    const KSAUTOMATION_TABLE table = {1, sizeof(item), &set, 0, 0, NULL, 0, 0, NULL, NULL};
    KSP_PIN query = {.Property = {.Set = pinSet, .Id = KSPROPERTY_PIN_DATARANGES,
                                 .Flags = KSPROPERTY_TYPE_GET}};
    KSPIN_DESCRIPTOR_EX pin = pins[0];
    KSFILTER_DESCRIPTOR filterDesc = filterDescriptor;
    const KSFILTER_DESCRIPTOR *filterDescs[] = {&filterDesc};
    KSDEVICE_DESCRIPTOR deviceDesc = deviceDescriptor;
    PKSDATARANGE many[300];
    struct { KSMULTIPLE_ITEM List; KSDATARANGE Ranges[300]; } out;
    FILE_OBJECT filter;
    ULONG i;

    for (i = 0; i < 300; ++i) many[i] = &range;
    pin.PinDescriptor.DataRanges = many;
    pin.PinDescriptor.DataRangesCount = 300;
    filterDesc.PinDescriptors = &pin;
    filterDesc.AutomationTable = &table;
    deviceDesc.FilterDescriptors = filterDescs;
    beginWithDescriptor(&deviceDesc);
    attach();
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    setupFilter(&filter, L"GLOBAL");
    expect(sendMode(IRP_MJ_CREATE, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), NULL, 0, UserMode),
           STATUS_BUFFER_OVERFLOW, sizeof(out));
    memset(&out, 0xcc, sizeof(out));
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), &out, 16384, UserMode),
           STATUS_BUFFER_OVERFLOW, sizeof(out));
    assert(out.List.Size == 0xcccccccc && out.Ranges[0].FormatSize == 0xcccccccc);
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), &out, sizeof(out), UserMode),
           STATUS_SUCCESS, sizeof(out));
    assert(out.List.Size == sizeof(out) && out.List.Count == 300);
    for (i = 0; i < 300; ++i) assert(!memcmp(&out.Ranges[i], &range, sizeof(range)));
    query.Property.Id = KSPROPERTY_PIN_CONSTRAINEDDATARANGES;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), NULL, 0, UserMode),
           STATUS_BUFFER_OVERFLOW, 20000);
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), &out, 16384, UserMode),
           STATUS_BUFFER_OVERFLOW, 20000);
    assert(out.List.Size == sizeof(out));
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

extern NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);

static VOID guestVideoBinding(VOID)
{
    FILE_OBJECT filter, pin;
    WCHAR path[256];
    struct { KSP_PIN Pin; KSMULTIPLE_ITEM List; KSDATARANGE Range; } query = {0};
    CAPTURE_FORMAT format;
    UCHAR sample[AVS_VIDEO_BYTES + 2];
    KSSTREAM_HEADER header = {.Size = sizeof(header), .Data = sample + 1, .FrameExtent = AVS_VIDEO_BYTES};
    PIRP read;
    ULONG i;

    newFixture();
    assert(DriverEntry(driver, NULL) == STATUS_SUCCESS);
    assert(driver->DriverExtension->AddDevice(driver, pdo) == STATUS_SUCCESS);
    fdo = pdo->AttachedDevice;
    assert(fdo);
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    assert(K_InterfacesOn() == 1);
    setupFilter(&filter, L"GLOBAL");
    expect(sendMode(IRP_MJ_CREATE, 0, &filter, UserMode), STATUS_SUCCESS, 0);

    query.Pin.Property.Set = pinSet;
    query.Pin.Property.Id = KSPROPERTY_PIN_DATAINTERSECTION;
    query.Pin.Property.Flags = KSPROPERTY_TYPE_GET;
    query.List.Size = sizeof(query.List) + sizeof(query.Range);
    query.List.Count = 1;
    query.Range = WkAvsVideoFormat.Format;
    query.Range.FormatSize = sizeof(query.Range);
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), &format, sizeof(format), UserMode),
           STATUS_SUCCESS, sizeof(format));
    assert(!memcmp(&format, &WkAvsVideoFormat, sizeof(format)));
    setupPinTo(&pin, &filter, path, 0, NULL, &format.Format);
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_SUCCESS, 0);

    captureState(&pin, KSSTATE_ACQUIRE);
    memset(sample, 0x5a, sizeof(sample));
    read = streamIo(&pin, FALSE, &header, sizeof(header), KernelMode);
    K_Settle();
    assert(!read->Completed);
    captureState(&pin, KSSTATE_PAUSE);
    captureState(&pin, KSSTATE_RUN);
    K_Settle();
    expect(read, STATUS_SUCCESS, sizeof(header));
    assert(header.DataUsed == AVS_VIDEO_BYTES && header.PresentationTime.Time == AVS_VIDEO_INTERVAL);
    assert(sample[0] == 0x5a && sample[sizeof(sample) - 1] == 0x5a);
    for (i = 0; i < AVS_VIDEO_BYTES; ++i) assert(sample[i + 1] == AVS_VIDEO_BYTE(1, i));

    expect(sendMode(IRP_MJ_CLEANUP, 0, &pin, UserMode), STATUS_SUCCESS, 0);
    expect(sendMode(IRP_MJ_CLOSE, 0, &pin, UserMode), STATUS_SUCCESS, 0);
    expect(sendMode(IRP_MJ_CLEANUP, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    expect(sendMode(IRP_MJ_CLOSE, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    end();
    puts("avstream_objects_test: guest binding negotiated and delivered a patterned frame");
}

static VOID captureTransport(VOID)
{
    const KSPIN_DISPATCH callbacks = {.Process = captureProcess};
    PKSDATARANGE videoRanges[1];
    KSDATARANGE videoRange = WkAvsVideoFormat.Format;
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    KSFILTER_DESCRIPTOR filterDesc = filterDescriptor;
    const KSFILTER_DESCRIPTOR *filterDescs[] = {&filterDesc};
    KSDEVICE_DESCRIPTOR deviceDesc = deviceDescriptor;
    FILE_OBJECT filter, pin, rejected, foreign = {0};
    WCHAR name[256], otherPath[256];
    KSP_PIN property = {.Property = {.Set = pinSet, .Flags = KSPROPERTY_TYPE_GET}};
    struct { KSMULTIPLE_ITEM List; KSDATARANGE Range; } queryRanges;
    struct { KSP_PIN Pin; KSMULTIPLE_ITEM List; KSDATARANGE Range; } query;
    CAPTURE_FORMAT format;
    CAPTURE_VIDEO capture = {.Video = {.ChunkBytes = 5}};
    CAPTURE_TEARDOWN teardown = {.Pin = &pin};
    _Alignas(PAGE_SIZE) UCHAR storage[2 * PAGE_SIZE];
    UCHAR *headers = storage + PAGE_SIZE - 13;
    UCHAR samples[2][AVS_VIDEO_BYTES + 2];
    KSSTREAM_HEADER sample[2] = {
        {.Size = sizeof(sample[0]), .Data = samples[0] + 1, .FrameExtent = AVS_VIDEO_BYTES},
        {.Size = sizeof(sample[0]), .Data = samples[1] + 1, .FrameExtent = AVS_VIDEO_BYTES}
    };
    struct { KSSTREAM_HEADER Header; ULONG FrameInfo[16]; } extended = {0};
    PKSPIN live;
    PIRP first, second, filterCloseIrp;
    KT *worker;
    ULONG i, j, count, filterClosed = filterCloses;

    videoRange.FormatSize = sizeof(videoRange);
    videoRanges[0] = &videoRange;
    desc.PinDescriptor.DataRanges = videoRanges;
    desc.Dispatch = &callbacks;
    desc.IntersectHandler = videoIntersect;
    desc.Flags = KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY;
    filterDesc.PinDescriptors = &desc;
    deviceDesc.FilterDescriptors = filterDescs;
    beginWithDescriptor(&deviceDesc);
    attach();
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    setupFilter(&filter, L"GLOBAL");
    expect(sendMode(IRP_MJ_CREATE, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    property.Property.Id = KSPROPERTY_PIN_CTYPES;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &property, sizeof(KSIDENTIFIER), &count,
                 sizeof(count), UserMode), STATUS_SUCCESS, sizeof(count));
    assert(count == 1);
    property.Property.Id = KSPROPERTY_PIN_DATARANGES;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &property, sizeof(property), &queryRanges,
                 sizeof(queryRanges), UserMode), STATUS_SUCCESS, sizeof(queryRanges));
    assert(queryRanges.List.Count == 1 && queryRanges.List.Size == sizeof(queryRanges));
    query.Pin = property;
    query.Pin.Property.Id = KSPROPERTY_PIN_DATAINTERSECTION;
    query.List = queryRanges.List;
    query.Range = queryRanges.Range;
    --query.Range.FormatSize;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), &format,
                 sizeof(format), UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
    query.Range = queryRanges.Range;
    expect(ioctl(&filter, IOCTL_KS_PROPERTY, &query, sizeof(query), &format,
                 sizeof(format), UserMode), STATUS_SUCCESS, sizeof(format));
    assert(!memcmp(&format, &WkAvsVideoFormat, sizeof(format)));
    setupPinTo(&rejected, &foreign, otherPath, 0, NULL, &format.Format);
    expect(sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode), STATUS_OBJECT_NAME_NOT_FOUND, 0);
    setupPinTo(&rejected, &filter, otherPath, 0, NULL, &format.Format);
    rejected.FileName.Length -= sizeof(WCHAR);
    first = sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode);
    assert(first->Completed == 1 && !NT_SUCCESS(first->IoStatus.Status) && !rejected.FsContext);
    K_FreeIrp(first);
    setupPinTo(&pin, &filter, name, 0, NULL, &format.Format);
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_SUCCESS, 0);
    setupPinTo(&rejected, &filter, otherPath, 0, NULL, &format.Format);
    expect(sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode), STATUS_INSUFFICIENT_RESOURCES, 0);
    assert(!rejected.FsContext && KsPinGetParentFilter(pin.FsContext) == filter.FsContext);
    live = pin.FsContext;
    live->Context = &capture;
    expect(sendMode(IRP_MJ_CLEANUP, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    filterCloseIrp = sendMode(IRP_MJ_CLOSE, 0, &filter, UserMode);
    assert(!filterCloseIrp->Completed && filterCloses == filterClosed);
    expect(sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode), STATUS_OBJECT_NAME_NOT_FOUND, 0);

    captureState(&pin, KSSTATE_ACQUIRE);
    K_MapAtPageStart = 1;
    memset(samples, 0x5a, sizeof(samples));
    memset(storage, 0x5a, sizeof(storage));
    memcpy(headers, sample, sizeof(sample));
    expect(streamIo(&pin, FALSE, headers, sizeof(sample) - 1, UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
    sample[1].DataUsed = sample[1].FrameExtent + 1;
    memcpy(headers, sample, sizeof(sample));
    expect(streamIo(&pin, FALSE, headers, sizeof(sample), UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
    assert(!K_MdlLive() && !capture.Video.Calls);
    sample[1].DataUsed = 0;
    memcpy(headers, sample, sizeof(sample));
    first = streamIo(&pin, FALSE, headers, sizeof(sample), UserMode);
    assert(!first->Completed && K_MdlLocked() == 3);
    capture.Assembly = first;
    captureState(&pin, KSSTATE_PAUSE);
    K_Settle();
    assert(!first->Completed && !capture.Video.Calls);
    captureState(&pin, KSSTATE_RUN);
    K_Settle();
    expect(first, STATUS_SUCCESS, sizeof(sample));
    capture.Assembly = NULL;
    assert(capture.Video.Frames == 2 && capture.Video.Calls == 6 && !K_MdlLive());
    assert(headers[-1] == 0x5a && headers[sizeof(sample)] == 0x5a);
    memcpy(sample, headers, sizeof(sample));
    for (i = 0; i < 2; ++i) {
        assert(sample[i].Data == samples[i] + 1 && sample[i].Size == sizeof(sample[i]) &&
               sample[i].FrameExtent == AVS_VIDEO_BYTES && sample[i].DataUsed == AVS_VIDEO_BYTES &&
               sample[i].PresentationTime.Time == (LONGLONG)(i + 1) * (LONGLONG)AVS_VIDEO_INTERVAL);
        assert(samples[i][0] == 0x5a && samples[i][AVS_VIDEO_BYTES + 1] == 0x5a);
        for (j = 0; j < AVS_VIDEO_BYTES; ++j) assert(samples[i][j + 1] == AVS_VIDEO_BYTE(i + 1, j));
        sample[i].DataUsed = 0;
    }

    captureState(&pin, KSSTATE_PAUSE);
    {
        struct { KSSTREAM_HEADER Header; UCHAR FrameInfo[64]; } extended;
        PKSPIN live = pin.FsContext;
        memset(&extended, 0, sizeof(extended));
        extended.Header = sample[0];
        extended.Header.Size = sizeof(extended);
        live->StreamHeaderSize = sizeof(extended);
        expect(streamIo(&pin, FALSE, &sample[0], sizeof(sample[0]), UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
        assert(!K_MdlLive());
        first = streamIo(&pin, FALSE, &extended, sizeof(extended), UserMode);
        assert(!first->Completed && K_MdlLocked() == 2);
        IoCancelIrp(first);
        K_Settle();
        expect(first, STATUS_CANCELLED, 0);
        assert(!K_MdlLive());
        live->StreamHeaderSize = sizeof(KSSTREAM_HEADER);
    }
    first = streamIo(&pin, FALSE, &sample[0], sizeof(sample[0]), UserMode);
    second = ioctl(&pin, IOCTL_KS_READ_STREAM, &sample[1], sizeof(sample[1]), NULL, 0, UserMode);
    assert(!first->Completed && !second->Completed);
    teardown.Origin = K_ThreadCurrent();
    teardown.Cancel = first;
    worker = K_Spawn("cancel capture", captureTeardown, &teardown);
    K_Settle();
    assert(K_Ended(worker) && !second->Completed && K_MdlLocked() == 2);
    expect(first, STATUS_CANCELLED, 0);
    captureState(&pin, KSSTATE_ACQUIRE);
    captureState(&pin, KSSTATE_STOP);
    K_Settle();
    expect(second, STATUS_CANCELLED, 0);
    captureState(&pin, KSSTATE_ACQUIRE);
    /* A video pin can require the XP DDK's 64-byte KS_FRAME_INFO extension. */
    live->StreamHeaderSize = sizeof(extended);
    expect(streamIo(&pin, FALSE, &sample[0], sizeof(sample[0]), UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
    assert(!K_MdlLive());
    extended.Header = sample[0];
    extended.Header.Size = sizeof(extended);
    extended.FrameInfo[0] = sizeof(extended.FrameInfo);
    /* The next frame's presentation time exceeds 32 bits. */
    capture.Video.Frames = 12884;
    first = ioctl(&pin, IOCTL_KS_READ_STREAM, &extended, sizeof(extended), NULL, 0, UserMode);
    assert(!first->Completed && K_MdlLocked() == 2);
    captureState(&pin, KSSTATE_PAUSE);
    captureState(&pin, KSSTATE_RUN);
    K_Settle();
    expect(first, STATUS_SUCCESS, sizeof(extended));
    assert(capture.Video.Frames == 12885 && extended.Header.PresentationTime.Time == 4294995705LL);
    assert(extended.Header.Size == sizeof(extended) && extended.Header.Data == sample[0].Data &&
           extended.Header.DataUsed == AVS_VIDEO_BYTES && extended.FrameInfo[0] == sizeof(extended.FrameInfo));
    assert(!K_MdlLive());
    live->StreamHeaderSize = sizeof(KSSTREAM_HEADER);

    /* Last-handle cleanup while the issuing thread still owns two reads. */
    captureState(&pin, KSSTATE_PAUSE);
    first = streamIo(&pin, FALSE, &sample[0], sizeof(sample[0]), UserMode);
    second = streamIo(&pin, FALSE, &sample[1], sizeof(sample[1]), UserMode);
    assert(!first->Completed && !second->Completed && K_MdlLocked() == 4);
    teardown.Cancel = NULL;
    worker = K_Spawn("close capture", captureTeardown, &teardown);
    K_Settle();
    assert(K_Ended(worker) && !pin.FsContext && filterCloses == filterClosed + 1);
    expect(teardown.Close, STATUS_SUCCESS, 0);
    expect(filterCloseIrp, STATUS_SUCCESS, 0);
    expect(first, STATUS_CANCELLED, 0);
    expect(second, STATUS_CANCELLED, 0);
    assert(!K_MdlLive());
    end();
}

static ULONG filterRuns;
static BOOLEAN invalidProcessBytes;

static NTSTATUS NTAPI processFilter(PKSFILTER filter, PKSPROCESSPIN_INDEXENTRY index)
{
    PKSPROCESSPIN input, output, optional;
    assert(filter && KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    assert(index[0].Count == 1 && index[1].Count == 1 && index[2].Count == 1);
    input = index[0].Pins[0];
    output = index[1].Pins[0];
    optional = index[2].Pins[0];
    assert(input->Pin->Id == 0 && output->Pin->Id == 1 && optional->Pin->Id == 2);
    assert(input->BytesAvailable == 3 && output->BytesAvailable == 8 && !optional->StreamPointer);
    assert(input->Flags == KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM && KsProcessPinUpdate(optional));
    ++filterRuns;
    if (invalidProcessBytes) {
        input->BytesUsed = 4;
        output->Terminate = TRUE;
        return STATUS_SUCCESS;
    }
    memcpy(output->Data, input->Data, input->BytesAvailable);
    input->BytesUsed = output->BytesUsed = input->BytesAvailable;
    output->Terminate = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI setFilterPinState(PKSPIN pin, KSSTATE next, KSSTATE old)
{
    PKSFILTER filter = KsPinGetParentFilter(pin);
    ULONG calls = filterRuns;
    (void)old;
    if (next == KSSTATE_RUN) {
        assert(WkAvsObject(filter)->Processing.Owner != K_ThreadCurrent());
        KsFilterAcquireProcessingMutex(filter);
        KsFilterReleaseProcessingMutex(filter);
        KsFilterAttemptProcessing(filter, FALSE);
        assert(filterRuns == calls);
    }
    return STATUS_SUCCESS;
}

static VOID filterStreaming(VOID)
{
    const KSFILTER_DISPATCH callbacks = {.Process = processFilter};
    const KSPIN_DISPATCH pinCallbacks = {.SetDeviceState = setFilterPinState};
    KSPIN_DESCRIPTOR_EX desc[3] = {pins[0], pins[0], pins[0]};
    KSFILTER_DESCRIPTOR filterDesc = filterDescriptor;
    const KSFILTER_DESCRIPTOR *list[] = {&filterDesc};
    KSDEVICE_DESCRIPTOR deviceDesc = deviceDescriptor;
    FILE_OBJECT filter, pin[3];
    WCHAR path[3][128];
    UCHAR source[] = {8, 22, 37, 0}, target[8] = {0};
    KSSTREAM_HEADER input = {.Size = sizeof(input), .Data = source, .FrameExtent = sizeof(source),
                             .DataUsed = 3, .OptionsFlags = KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM};
    KSSTREAM_HEADER output = {.Size = sizeof(output), .Data = target, .FrameExtent = sizeof(target)};
    PIRP read, write;
    PKSSTREAM_POINTER leading, trailing, clone;
    LONG in, out;
    ULONG i;
    desc[0].PinDescriptor.DataFlow = KSPIN_DATAFLOW_IN;
    desc[0].InstancesNecessary = desc[1].InstancesNecessary = 1;
    desc[1].Flags = KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY | KSPIN_FLAG_DISTINCT_TRAILING_EDGE |
                    KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
    desc[2].Flags = KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING;
    desc[0].Dispatch = desc[2].Dispatch = NULL;
    desc[1].Dispatch = &pinCallbacks;
    filterDesc.Dispatch = &callbacks;
    filterDesc.PinDescriptorsCount = 3;
    filterDesc.PinDescriptors = desc;
    deviceDesc.FilterDescriptors = list;
    beginWithDescriptor(&deviceDesc);
    attach();
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    for (i = 0; i < 3; ++i) {
        setupPinTo(&pin[i], &filter, path[i], i, NULL, &range);
        expect(send(IRP_MJ_CREATE, 0, &pin[i]), STATUS_SUCCESS, 0);
        setState(&pin[i], KSSTATE_PAUSE);
    }
    invalidProcessBytes = TRUE;
    filterRuns = 0;
    write = ioctl(&pin[0], IOCTL_KS_WRITE_STREAM, &input, sizeof(input), NULL, 0, UserMode);
    read = streamIo(&pin[1], FALSE, &output, sizeof(output), UserMode);
    K_Settle();
    assert(!filterRuns && !read->Completed && !write->Completed);
    setState(&pin[1], KSSTATE_RUN);
    K_Settle();
    assert(filterRuns == 1 && !read->Completed && !write->Completed);
    assert(KsPinGetAvailableByteCount(pin[0].FsContext, &in, &out) == STATUS_SUCCESS && in == 3 && !out);
    leading = KsPinGetLeadingEdgeStreamPointer(pin[1].FsContext, KSSTREAM_POINTER_STATE_LOCKED);
    assert(leading && KsStreamPointerClone(leading, NULL, 0, &clone) == STATUS_SUCCESS);
    KsStreamPointerUnlock(leading, FALSE);
    assert(KsPinGetAvailableByteCount(pin[1].FsContext, &in, &out) == STATUS_SUCCESS && !in && out == 8);
    invalidProcessBytes = FALSE;
    KsFilterAcquireProcessingMutex(filter.FsContext);
    KsFilterAttemptProcessing(filter.FsContext, TRUE);
    KsFilterReleaseProcessingMutex(filter.FsContext);
    K_Settle();
    expect(write, STATUS_SUCCESS, 3);
    assert(!read->Completed && clone->OffsetOut.Remaining == 8);
    assert(KsPinGetAvailableByteCount(pin[1].FsContext, &in, &out) == STATUS_SUCCESS && !in && !out);
    trailing = KsPinGetTrailingEdgeStreamPointer(pin[1].FsContext, KSSTREAM_POINTER_STATE_LOCKED);
    assert(trailing && KsStreamPointerGetIrp(trailing, NULL, NULL) == read);
    KsStreamPointerUnlock(trailing, TRUE);
    K_Settle();
    assert(!read->Completed);
    KsStreamPointerDelete(clone);
    K_Settle();
    expect(read, STATUS_SUCCESS, sizeof(output));
    assert(filterRuns == 2 && output.DataUsed == 3 && !memcmp(source, target, 3) && !K_MdlLive());
    for (i = 0; i < 3; ++i) expect(send(IRP_MJ_CLOSE, 0, &pin[i]), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static VOID relativeFile(PFILE_OBJECT file, PFILE_OBJECT pin, WCHAR *path,
                         PCWSTR prefix, const VOID *data, ULONG bytes)
{
    ULONG length = 0;
    while (prefix[length / sizeof(WCHAR)]) length += sizeof(WCHAR);
    memcpy(path, prefix, length);
    memcpy((PUCHAR)path + length, data, bytes);
    memset(file, 0, sizeof(*file));
    file->RelatedFileObject = pin;
    file->DeviceObject = fdo;
    file->FileName.Buffer = path;
    file->FileName.Length = file->FileName.MaximumLength = length + bytes;
}

static VOID clockAndDiscontinuity(VOID)
{
    static const GUID streamSet = {STATIC_KSPROPSETID_Stream};
    static const GUID events = {STATIC_KSEVENTSETID_Clock};
    FILE_OBJECT filter, pin, clock;
    WCHAR path[128], clockPath[128];
    KSIDENTIFIER id = {.Set = clockSet, .Id = KSPROPERTY_CLOCK_RESOLUTION, .Flags = KSPROPERTY_TYPE_GET};
    KSIDENTIFIER master = {.Set = streamSet, .Id = KSPROPERTY_STREAM_MASTERCLOCK, .Flags = KSPROPERTY_TYPE_GET};
    KSIDENTIFIER eventId = {.Set = events, .Id = KSEVENT_CLOCK_POSITION_MARK, .Flags = KSEVENT_TYPE_ONESHOT};
    KSCLOCK_CREATE create = {0};
    KSEVENT_TIME_MARK mark = {0};
    KSRESOLUTION resolution;
    KEVENT signal;
    KSSTATE state;
    HANDLE handle = &clock;
    PIKSREFERENCECLOCK reference;
    LONGLONG time;
    KSSTREAM_HEADER sample = {.Size = sizeof(sample)};
    PKSSTREAM_POINTER pointer;
    PIRP irp;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, path);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    assert(KsPinGetReferenceClockInterface(pin.FsContext, &reference) == STATUS_DEVICE_NOT_READY && !reference);
    relativeFile(&clock, &pin, clockPath, KSSTRING_Clock L"\\", &create, sizeof(create));
    expect(send(IRP_MJ_CREATE, 0, &clock), STATUS_SUCCESS, 0);
    expect(ioctl(&clock, IOCTL_KS_PROPERTY, &id, sizeof(id), &resolution, sizeof(resolution), KernelMode),
           STATUS_SUCCESS, sizeof(resolution));
    assert(resolution.Granularity == 10000 && resolution.Error == 10000);
    expect(ioctl(&pin, IOCTL_KS_PROPERTY, &master, sizeof(master), &handle, sizeof(handle), KernelMode),
           STATUS_SUCCESS, sizeof(handle));
    assert(!handle);
    handle = &clock;
    master.Flags = KSPROPERTY_TYPE_SET;
    expect(ioctl(&pin, IOCTL_KS_PROPERTY, &master, sizeof(master), &handle, sizeof(handle), KernelMode),
           STATUS_SUCCESS, 0);
    assert(KsPinGetReferenceClockInterface(pin.FsContext, &reference) == STATUS_SUCCESS);

    setState(&pin, KSSTATE_RUN);
    K_Advance(1000);
    assert(reference->lpVtbl->GetCorrelatedTime(reference, &time) == 10000 && time == 10010000);
    setState(&pin, KSSTATE_PAUSE);
    KeInitializeEvent(&signal, NotificationEvent, FALSE);
    mark.EventData.NotificationType = KSEVENTF_EVENT_OBJECT;
    mark.EventData.EventObject.Event = &signal;
    mark.MarkTime = 20000;
    expect(ioctl(&clock, IOCTL_KS_ENABLE_EVENT, &eventId, sizeof(eventId), &mark, sizeof(mark), KernelMode),
           STATUS_SUCCESS, 0);
    K_Advance(5000);
    assert(reference->lpVtbl->GetTime(reference) == 10000 && reference->lpVtbl->GetPhysicalTime(reference) == 60000 && !signal.State);
    assert(reference->lpVtbl->GetState(reference, &state) == STATUS_SUCCESS && state == KSSTATE_PAUSE);
    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    pointer = KsPinGetLeadingEdgeStreamPointer(pin.FsContext, KSSTREAM_POINTER_STATE_LOCKED);
    assert(pointer);
    KsStreamPointerUnlock(pointer, TRUE);
    K_Settle();
    expect(irp, STATUS_SUCCESS, sizeof(sample));
    assert(sample.OptionsFlags == KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY);

    setState(&pin, KSSTATE_RUN);
    K_Advance(1000);
    assert(reference->lpVtbl->GetTime(reference) == 20000 && signal.State);
    sample.OptionsFlags = 0;
    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    pointer = KsPinGetLeadingEdgeStreamPointer(pin.FsContext, KSSTREAM_POINTER_STATE_LOCKED);
    assert(pointer);
    KsStreamPointerUnlock(pointer, TRUE);
    K_Settle();
    expect(irp, STATUS_SUCCESS, sizeof(sample));
    assert(sample.OptionsFlags == KSSTREAM_HEADER_OPTIONSF_TIMEVALID && sample.PresentationTime.Time == 20000);
    setState(&pin, KSSTATE_STOP);
    assert(!reference->lpVtbl->GetTime(reference));
    handle = NULL;
    expect(ioctl(&pin, IOCTL_KS_PROPERTY, &master, sizeof(master), &handle, sizeof(handle), KernelMode),
           STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &clock), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    assert(reference->lpVtbl->GetState(reference, &state) == STATUS_DEVICE_NOT_READY);
    assert(reference->lpVtbl->Release(reference) == 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static ULONG customInit, customAlloc, customFree, customDelete;
static ULONG customFrame[4];

static NTSTATUS NTAPI initAllocator(PKSPIN pin, PKSALLOCATOR_FRAMING frame, PVOID *context)
{
    assert(pin && frame->FrameSize == sizeof(customFrame) && frame->Frames == 1);
    ++customInit;
    *context = customFrame;
    return STATUS_SUCCESS;
}

static PVOID allocFrame(PVOID context)
{
    ++customAlloc;
    return context;
}

static VOID freeFrame(PVOID context, PVOID frame)
{
    assert(frame == context);
    ++customFree;
}

static VOID deleteAllocator(PVOID context)
{
    assert(context == customFrame);
    ++customDelete;
}

static VOID allocatorFraming(VOID)
{
    const GUID allocator = {STATIC_KSMETHODSETID_StreamAllocator};
    const GUID memory = {STATIC_KSMEMORY_TYPE_SYSTEM};
    const KSALLOCATOR_DISPATCH customOps = {initAllocator, deleteAllocator, allocFrame, freeFrame};
    KSPIN_DISPATCH callbacks = pinDispatch;
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    KSALLOCATOR_FRAMING_EX framing = {.CountItems = 1}, result;
    KSALLOCATOR_FRAMING create = {.OptionsFlags = KSALLOCATOR_OPTIONF_SYSTEM_MEMORY, .PoolType = NonPagedPool,
                                 .Frames = 1, .FrameSize = 16, .FileAlignment = 3};
    KSIDENTIFIER prop = {.Set = connectionSet, .Id = KSPROPERTY_CONNECTION_ALLOCATORFRAMING_EX,
                        .Flags = KSPROPERTY_TYPE_GET};
    KSIDENTIFIER method = {.Set = allocator, .Id = KSMETHOD_STREAMALLOCATOR_ALLOC, .Flags = KSMETHOD_TYPE_SEND};
    FILE_OBJECT filter, pin, alloc;
    WCHAR path[128], allocPath[128];
    ULONG id, data[4] = {0};
    KSSTREAM_HEADER sample = {.Size = sizeof(sample), .Data = data, .FrameExtent = sizeof(data)};
    PVOID frame = NULL;
    PIRP read;
    unsigned custom;
    framing.FramingItem[0].MemoryType = memory;
    framing.FramingItem[0].Frames = 1;
    framing.FramingItem[0].FileAlignment = 3;
    framing.FramingItem[0].PhysicalRange = (KS_FRAMING_RANGE){8, 16, 4};
    desc.AllocatorFraming = &framing;
    desc.Flags = KSPIN_FLAG_GENERATE_MAPPINGS;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    assert(KsFilterCreatePinFactory(filter.FsContext, &desc, &id) == STATUS_SUCCESS);
    setupPinTo(&pin, &filter, path, id, NULL, &range);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_NOT_SUPPORTED, 0);
    desc.Flags = KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
    framing.FramingItem[0].MemoryType = (GUID){.Data1 = 0x45535641};
    assert(KsFilterCreatePinFactory(filter.FsContext, &desc, &id) == STATUS_SUCCESS);
    setupPinTo(&pin, &filter, path, id, NULL, &range);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_NOT_SUPPORTED, 0);
    framing.FramingItem[0].MemoryType = memory;
    for (custom = 0; custom < 2; ++custom) {
        PIRP close;
        callbacks.Allocator = custom ? &customOps : NULL;
        desc.Dispatch = &callbacks;
        openEditedPin(&filter, &pin, path, &desc);
        expect(ioctl(&pin, IOCTL_KS_PROPERTY, &prop, sizeof(prop), NULL, 0, KernelMode),
               STATUS_BUFFER_OVERFLOW, sizeof(framing));
        expect(ioctl(&pin, IOCTL_KS_PROPERTY, &prop, sizeof(prop), &result, sizeof(result), KernelMode),
               STATUS_SUCCESS, sizeof(result));
        assert(result.CountItems == 1 && result.FramingItem[0].FileAlignment == 3);
        sample.FrameExtent = 13;
        expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_INVALID_BUFFER_SIZE, 0);
        sample.FrameExtent = sizeof(data);
        sample.Data = (PUCHAR)data + 1;
        expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_INVALID_BUFFER_SIZE, 0);
        sample.Data = data;
        read = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
        expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_INSUFFICIENT_RESOURCES, 0);
        K_CancelIrp(read);
        K_Settle();
        expect(read, STATUS_CANCELLED, 0);

        create.Frames = 2;
        relativeFile(&alloc, &pin, allocPath, KSSTRING_Allocator L"\\", &create, sizeof(create));
        expect(send(IRP_MJ_CREATE, 0, &alloc), STATUS_INVALID_BUFFER_SIZE, 0);
        create.Frames = 1;
        relativeFile(&alloc, &pin, allocPath, KSSTRING_Allocator L"\\", &create, sizeof(create));
        expect(send(IRP_MJ_CREATE, 0, &alloc), STATUS_SUCCESS, 0);
        method.Id = KSMETHOD_STREAMALLOCATOR_ALLOC;
        expect(ioctl(&alloc, IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), UserMode),
               STATUS_ACCESS_DENIED, 0);
        expect(ioctl(&alloc, IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), KernelMode),
               STATUS_SUCCESS, sizeof(frame));
        assert(frame && !((ULONG_PTR)frame & 3));
        if (custom) assert(frame == customFrame);
        expect(ioctl(&alloc, IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), KernelMode),
               STATUS_INSUFFICIENT_RESOURCES, 0);
        sample.Data = frame;
        read = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
        method.Id = KSMETHOD_STREAMALLOCATOR_FREE;
        expect(ioctl(&alloc, IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), KernelMode),
               STATUS_DEVICE_BUSY, 0);
        close = custom ? send(IRP_MJ_CLOSE, 0, &alloc) : NULL;
        if (close) assert(!close->Completed && !customFree);
        K_CancelIrp(read);
        K_Settle();
        expect(read, STATUS_CANCELLED, 0);
        sample.Data = data;
        if (!custom) {
            expect(ioctl(&alloc, IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), KernelMode),
                   STATUS_SUCCESS, 0);
        }
        expect(close ? close : send(IRP_MJ_CLOSE, 0, &alloc), STATUS_SUCCESS, 0);
        expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    }
    assert(customInit == 1 && customAlloc == 1 && customFree == 1 && customDelete == 1);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static VOID streamQueueLimits(VOID)
{
    static UCHAR data[3][12 * 1024 * 1024];
    KSSTREAM_HEADER frames[2][32] = {0};
    KSSTREAM_HEADER large[] = {
        {.Size = sizeof(large[0]), .Data = data[0], .FrameExtent = sizeof(data[0])},
        {.Size = sizeof(large[0]), .Data = data[1], .FrameExtent = sizeof(data[1])},
        {.Size = sizeof(large[0]), .Data = data[2], .FrameExtent = sizeof(data[2])}
    };
    KSSTREAM_HEADER empty = {.Size = sizeof(empty)};
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR path[128];
    PIRP first, second, extra;
    ULONG i;

    desc.Flags = KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, path, &desc);
    for (i = 0; i < 32; ++i) frames[0][i] = frames[1][i] = empty;
    first = streamIo(&pin, FALSE, frames[0], sizeof(frames[0]), KernelMode);
    second = streamIo(&pin, FALSE, frames[1], sizeof(frames[1]), KernelMode);
    assert(!first->Completed && !second->Completed);
    expect(streamIo(&pin, FALSE, &empty, sizeof(empty), KernelMode), STATUS_INSUFFICIENT_RESOURCES, 0);
    K_CancelIrp(first);
    K_Settle();
    expect(first, STATUS_CANCELLED, 0);
    extra = streamIo(&pin, FALSE, &empty, sizeof(empty), KernelMode);
    assert(!extra->Completed);
    K_CancelIrp(second);
    K_CancelIrp(extra);
    K_Settle();
    expect(second, STATUS_CANCELLED, 0);
    expect(extra, STATUS_CANCELLED, 0);

    first = streamIo(&pin, FALSE, &large[0], sizeof(large[0]), KernelMode);
    second = streamIo(&pin, FALSE, &large[1], sizeof(large[1]), KernelMode);
    assert(!first->Completed && !second->Completed);
    expect(streamIo(&pin, FALSE, &large[2], sizeof(large[2]), KernelMode), STATUS_INSUFFICIENT_RESOURCES, 0);
    K_CancelIrp(first);
    K_Settle();
    expect(first, STATUS_CANCELLED, 0);
    extra = streamIo(&pin, FALSE, &large[2], sizeof(large[2]), KernelMode);
    assert(!extra->Completed);
    K_CancelIrp(second);
    K_CancelIrp(extra);
    K_Settle();
    expect(second, STATUS_CANCELLED, 0);
    expect(extra, STATUS_CANCELLED, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static VOID allocatorLimits(VOID)
{
    const GUID allocator = {STATIC_KSMETHODSETID_StreamAllocator};
    KSIDENTIFIER method = {.Set = allocator, .Id = KSMETHOD_STREAMALLOCATOR_ALLOC, .Flags = KSMETHOD_TYPE_SEND};
    KSALLOCATOR_FRAMING create = {.OptionsFlags = KSALLOCATOR_OPTIONF_SYSTEM_MEMORY, .PoolType = NonPagedPool};
    FILE_OBJECT filter, pin, alloc[2];
    WCHAR path[128], allocPath[2][128];
    ULONG cap, i, j, count;
    PVOID frame;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, path);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    for (cap = 0; cap < 2; ++cap) {
        /* Each file remains below its own frame limit at global rejection. */
        create.FrameSize = cap ? 16 * 1024 * 1024 : 16;
        create.Frames = cap ? 2 : 33;
        count = cap ? 1 : 32;
        for (i = 0; i < 2; ++i) {
            relativeFile(&alloc[i], &pin, allocPath[i], KSSTRING_Allocator L"\\", &create, sizeof(create));
            expect(send(IRP_MJ_CREATE, 0, &alloc[i]), STATUS_SUCCESS, 0);
            for (j = 0; j < count; ++j)
                expect(ioctl(&alloc[i], IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), KernelMode),
                       STATUS_SUCCESS, sizeof(frame));
        }
        expect(ioctl(&alloc[1], IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), KernelMode),
               STATUS_INSUFFICIENT_RESOURCES, 0);
        expect(send(IRP_MJ_CLOSE, 0, &alloc[0]), STATUS_SUCCESS, 0);
        expect(ioctl(&alloc[1], IOCTL_KS_METHOD, &method, sizeof(method), &frame, sizeof(frame), KernelMode),
               STATUS_SUCCESS, sizeof(frame));
        expect(send(IRP_MJ_CLOSE, 0, &alloc[1]), STATUS_SUCCESS, 0);
    }
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static ULONG clockSets, clockCancels;

static BOOLEAN NTAPI setClockTimer(PKSPIN pin, PKTIMER timer, LARGE_INTEGER due, PKDPC dpc)
{
    assert(pin && !K_SpinLocksHeld());
    ++clockSets;
    return KeSetTimer(timer, due, dpc);
}

static BOOLEAN NTAPI cancelClockTimer(PKSPIN pin, PKTIMER timer)
{
    assert(pin && !K_SpinLocksHeld());
    ++clockCancels;
    return KeCancelTimer(timer);
}

static LONGLONG FASTCALL customTime(PKSPIN pin, PLONGLONG system)
{
    assert(pin && !K_SpinLocksHeld());
    *system = K_Now() + 10000000;
    return K_Now() / 2;
}

static VOID NTAPI customResolution(PKSPIN pin, PKSRESOLUTION out)
{
    assert(pin && !K_SpinLocksHeld());
    out->Granularity = 20;
    out->Error = 30;
}

static VOID customClock(VOID)
{
    const KSCLOCK_DISPATCH clockOps = {setClockTimer, cancelClockTimer, customTime, customResolution};
    KSPIN_DISPATCH callbacks = pinDispatch;
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin, clock;
    WCHAR path[128], clockPath[128];
    KSCLOCK_CREATE create = {0};
    const GUID events = {STATIC_KSEVENTSETID_Clock};
    KSIDENTIFIER id = {.Set = events, .Id = KSEVENT_CLOCK_INTERVAL_MARK, .Flags = KSEVENT_TYPE_ENABLE};
    KEVENT signal;
    KSEVENT_TIME_INTERVAL interval = {0};
    PIKSREFERENCECLOCK reference;
    KSRESOLUTION resolution;
    LONGLONG time;
    callbacks.Clock = &clockOps;
    desc.Dispatch = &callbacks;
    desc.Flags = KSPIN_FLAG_IMPLEMENT_CLOCK;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, path, &desc);
    assert(KsPinGetReferenceClockInterface(pin.FsContext, &reference) == STATUS_SUCCESS);
    assert(reference->lpVtbl->GetResolution(reference, &resolution) == STATUS_SUCCESS);
    assert(resolution.Granularity == 20 && resolution.Error == 30);
    setState(&pin, KSSTATE_RUN);
    relativeFile(&clock, &pin, clockPath, KSSTRING_Clock L"\\", &create, sizeof(create));
    expect(send(IRP_MJ_CREATE, 0, &clock), STATUS_SUCCESS, 0);
    KeInitializeEvent(&signal, NotificationEvent, FALSE);
    interval.EventData.NotificationType = KSEVENTF_EVENT_OBJECT;
    interval.EventData.EventObject.Event = &signal;
    interval.TimeBase = 2000;
    interval.Interval = 6000;
    expect(ioctl(&clock, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &interval, sizeof(interval), KernelMode),
           STATUS_SUCCESS, 0);
    K_Advance(1000);
    assert(signal.State && clockSets == 2);
    assert(reference->lpVtbl->GetCorrelatedTime(reference, &time) == 5000 && time == 10010000);
    KeClearEvent(&signal);
    K_Advance(1000);
    assert(signal.State && clockSets == 3);
    expect(send(IRP_MJ_CLOSE, 0, &clock), STATUS_SUCCESS, 0);
    assert(clockCancels == 1);
    assert(reference->lpVtbl->Release(reference) == 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static char pathLog[64];
static ULONG pathLength;
static PIRP heldPower, removalIrp, callbackRead;
static KEVENT processEntered, processReleased;
static BOOLEAN holdProcess, holdPower, failPower, failSystemPower;
static UCHAR failPnp = 0xff;
static const ULONG probeToken = 42;

static VOID pathStep(char step)
{
    assert(pathLength < sizeof(pathLog) - 1 && !K_SpinLocksHeld());
    pathLog[pathLength++] = step;
    pathLog[pathLength] = 0;
}

static VOID pathIs(const char *expected)
{
    assert(!strcmp(pathLog, expected));
    pathLength = 0;
    pathLog[0] = 0;
}

static NTSTATUS pathLower(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    assert(dev == pdo && KeGetCurrentIrql() == PASSIVE_LEVEL);
    switch (stack->MajorFunction) {
    case IRP_MJ_INTERNAL_DEVICE_CONTROL:
        assert(stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB);
        assert(stack->Parameters.Others.Argument1 == &probeToken);
        pathStep('U');
        break;
    case IRP_MJ_PNP:
        switch (stack->MinorFunction) {
        case IRP_MN_START_DEVICE: pathStep('L'); break;
        case IRP_MN_QUERY_INTERFACE:
            assert(stack->Parameters.QueryInterface.Version == 1 &&
                   stack->Parameters.QueryInterface.Size == 0x24 &&
                   stack->Parameters.QueryInterface.Interface == &probeToken);
            pathStep('I');
            break;
        case IRP_MN_QUERY_STOP_DEVICE: pathStep('Q'); break;
        case IRP_MN_CANCEL_STOP_DEVICE: pathStep('C'); break;
        case IRP_MN_QUERY_REMOVE_DEVICE: pathStep('E'); break;
        case IRP_MN_CANCEL_REMOVE_DEVICE: pathStep('F'); break;
        case IRP_MN_STOP_DEVICE: pathStep('S'); break;
        case IRP_MN_SURPRISE_REMOVAL: pathStep('X'); break;
        case IRP_MN_REMOVE_DEVICE: pathStep('R'); break;
        }
        if (stack->MinorFunction == failPnp) return WkAvsComplete(irp, STATUS_UNSUCCESSFUL);
        break;
    case IRP_MJ_POWER:
        assert(stack->MinorFunction == IRP_MN_SET_POWER);
        if (stack->Parameters.Power.Type == SystemPowerState) {
            pathStep('Y');
            if (failSystemPower) return WkAvsComplete(irp, STATUS_UNSUCCESSFUL);
        } else if (stack->Parameters.Power.State.DeviceState == PowerDeviceD3) pathStep('D');
        else {
            assert(stack->Parameters.Power.State.DeviceState == PowerDeviceD0);
            pathStep('W');
            if (holdPower) {
                assert(!heldPower);
                heldPower = irp;
                IoMarkIrpPending(irp);
                return STATUS_PENDING;
            }
            if (failPower) return WkAvsComplete(irp, STATUS_UNSUCCESSFUL);
        }
        break;
    }
    return lower(dev, irp);
}

static VOID sendProbe(PKSDEVICE d)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    s->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    s->Parameters.Others.Argument1 = (PVOID)&probeToken;
    assert(K_Send(d->FunctionalDeviceObject, irp) == STATUS_SUCCESS);
    expect(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS NTAPI pathStart(PKSDEVICE d, PIRP irp, PCM_RESOURCE_LIST t, PCM_RESOURCE_LIST u)
{
    pathStep('l');
    sendProbe(d);
    return start(d, irp, t, u);
}

static NTSTATUS NTAPI pathQueryStop(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp);
    pathStep('q');
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI pathQueryRemove(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp);
    pathStep('e');
    return STATUS_SUCCESS;
}

static VOID NTAPI pathCancelStop(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp);
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_CANCEL_STOP_DEVICE);
    pathStep('c');
}

static VOID NTAPI pathCancelRemove(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp);
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_CANCEL_REMOVE_DEVICE);
    pathStep('f');
}

static VOID NTAPI pathStop(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp && !K_InterfacesOn());
    pathStep('s');
    sendProbe(d);
}

static VOID NTAPI pathSurprise(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp && !K_InterfacesOn());
    pathStep('x');
}

static VOID NTAPI pathRemove(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp && !K_InterfacesOn() && !fdo->Deleted);
    pathStep('r');
}

static VOID NTAPI pathPower(PKSDEVICE d, PIRP irp, DEVICE_POWER_STATE to, DEVICE_POWER_STATE from)
{
    assert(d == device && irp && KeGetCurrentIrql() == PASSIVE_LEVEL);
    assert((from == PowerDeviceD0 && to == PowerDeviceD3) ||
           (from == PowerDeviceD3 && to == PowerDeviceD0));
    pathStep(to == PowerDeviceD0 ? 'w' : 'd');
    sendProbe(d);
}

static NTSTATUS NTAPI pathState(PKSPIN pin, KSSTATE to, KSSTATE from)
{
    assert(pin->DeviceState == from);
    if (from == KSSTATE_RUN && to == KSSTATE_PAUSE) pathStep('p');
    if (from == KSSTATE_PAUSE && to == KSSTATE_RUN) pathStep('a');
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI pathProcess(PKSPIN pin)
{
    if (holdProcess) {
        pathStep('b');
        KeSetEvent(&processEntered, IO_NO_INCREMENT, FALSE);
        KeWaitForSingleObject(&processReleased, Executive, KernelMode, FALSE, NULL);
        assert(!fdo->Deleted);
        pathStep('g');
    }
    return WkAvsVideoProcess(pin);
}

static PIRP sendPathPower(POWER_STATE_TYPE type, POWER_STATE state)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    KIRQL old;
    stack->MajorFunction = IRP_MJ_POWER;
    stack->MinorFunction = IRP_MN_SET_POWER;
    stack->Parameters.Power.Type = type;
    stack->Parameters.Power.State = state;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    assert(K_Send(fdo, irp) == STATUS_PENDING);
    KeLowerIrql(old);
    K_Settle();
    return irp;
}

static VOID removeDuringProcess(PVOID context)
{
    UCHAR minor = *(UCHAR *)context;
    removalIrp = send(IRP_MJ_PNP, minor, NULL);
}

static VOID usbLifetime(BOOLEAN surprise)
{
    const KSDEVICE_DISPATCH callbacks = {
        .Add = add, .Start = pathStart, .QueryStop = pathQueryStop, .CancelStop = pathCancelStop,
        .Stop = pathStop, .QueryRemove = pathQueryRemove, .CancelRemove = pathCancelRemove,
        .Remove = pathRemove, .SurpriseRemoval = pathSurprise, .SetPower = pathPower
    };
    const KSPIN_DISPATCH pinCallbacks = {.Process = pathProcess, .SetDeviceState = pathState};
    KSDEVICE_DESCRIPTOR descriptor = deviceDescriptor;
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    AVS_VIDEO video = {0};
    UCHAR data[AVS_VIDEO_BYTES], minor = surprise ? IRP_MN_SURPRISE_REMOVAL : IRP_MN_REMOVE_DEVICE;
    KSSTREAM_HEADER sample = {.Size = sizeof(sample), .Data = data, .FrameExtent = sizeof(data)};
    const KSIDENTIFIER prop = {.Set = custom, .Id = 0, .Flags = KSPROPERTY_TYPE_GET};
    ULONG propertyResult = 0;
    PIRP irp, control, queuedWake, firstWake;
    POWER_STATE power;
    KT *removal;
    descriptor.Dispatch = &callbacks;
    desc.Dispatch = &pinCallbacks;
    desc.Flags = KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY | KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
    beginWithDescriptor(&descriptor);
    lowerDriver->MajorFunction[IRP_MJ_PNP] = pathLower;
    lowerDriver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = pathLower;
    lowerDriver->MajorFunction[IRP_MJ_POWER] = pathLower;
    attach();
    irp = K_NewIrp();
    {
        PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
        stack->MajorFunction = IRP_MJ_PNP;
        stack->MinorFunction = IRP_MN_QUERY_INTERFACE;
        stack->Parameters.QueryInterface.Version = 1;
        stack->Parameters.QueryInterface.Size = 0x24;
        stack->Parameters.QueryInterface.Interface = (PVOID)&probeToken;
    }
    assert(K_Send(fdo, irp) == STATUS_SUCCESS);
    expect(irp, STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    pathIs("ILlU");
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, name, &desc);
    ((PKSPIN)pin.FsContext)->Context = &video;
    setState(&pin, KSSTATE_RUN);
    expect(send(IRP_MJ_PNP, IRP_MN_QUERY_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_CANCEL_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_CANCEL_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    pathIs("qQCceEFf");
    {
        static const UCHAR queries[] = {IRP_MN_QUERY_STOP_DEVICE, IRP_MN_QUERY_REMOVE_DEVICE};
        static const UCHAR cancels[] = {IRP_MN_CANCEL_STOP_DEVICE, IRP_MN_CANCEL_REMOVE_DEVICE};
        FILE_OBJECT reopened;
        ULONG i;
        for (i = 0; i < sizeof(queries); ++i) {
            failPnp = queries[i];
            expect(send(IRP_MJ_PNP, queries[i], NULL), STATUS_UNSUCCESSFUL, 0);
            setupFilter(&reopened, L"GLOBAL");
            expect(send(IRP_MJ_CREATE, 0, &reopened), STATUS_SUCCESS, 0);
            expect(send(IRP_MJ_CLOSE, 0, &reopened), STATUS_SUCCESS, 0);
            failPnp = cancels[i];
            expect(send(IRP_MJ_PNP, queries[i], NULL), STATUS_SUCCESS, 0);
            expect(send(IRP_MJ_CREATE, 0, &reopened), STATUS_DEVICE_NOT_READY, 0);
            expect(send(IRP_MJ_PNP, cancels[i], NULL), STATUS_UNSUCCESSFUL, 0);
            expect(send(IRP_MJ_CREATE, 0, &reopened), STATUS_SUCCESS, 0);
            expect(send(IRP_MJ_CLOSE, 0, &reopened), STATUS_SUCCESS, 0);
        }
        failPnp = 0xff;
        pathIs("qQcqQCceEfeEFf");
    }

    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    expect(send(IRP_MJ_PNP, IRP_MN_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    expect(irp, STATUS_CANCELLED, 0);
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), STATUS_SUCCESS, 0);
    pathIs("sUSLlU");
    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    KsPinAttemptProcessing(pin.FsContext, FALSE);
    K_Settle();
    expect(irp, STATUS_SUCCESS, sizeof(sample));

    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    power.SystemState = PowerSystemSleeping1;
    {
        unsigned liveIrps = AvsIrps;
        AvsFailIrpAt = 1;
        expect(sendPathPower(SystemPowerState, power), STATUS_INSUFFICIENT_RESOURCES, 0);
        pathIs("");
        failSystemPower = TRUE;
        expect(sendPathPower(SystemPowerState, power), STATUS_UNSUCCESSFUL, 0);
        failSystemPower = FALSE;
        pathIs("Y");
        assert(!AvsFailIrpAt && AvsIrps == liveIrps && !irp->Completed);
        assert(device->SystemPowerState == PowerSystemWorking && device->DevicePowerState == PowerDeviceD0);
    }
    expect(sendPathPower(SystemPowerState, power), STATUS_SUCCESS, 0);
    expect(irp, STATUS_CANCELLED, 0);
    pathIs("YpdUD");
    assert(device->DevicePowerState == PowerDeviceD3);
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    power.DeviceState = PowerDeviceD0;
    failPower = TRUE;
    expect(sendPathPower(DevicePowerState, power), STATUS_UNSUCCESSFUL, 0);
    failPower = FALSE;
    pathIs("W");
    assert(device->DevicePowerState == PowerDeviceD3);
    power.SystemState = PowerSystemWorking;
    failPower = TRUE;
    expect(sendPathPower(SystemPowerState, power), STATUS_SUCCESS, 0);
    assert(device->DevicePowerState == PowerDeviceD3 && device->SystemPowerState == PowerSystemWorking);
    pathIs("YW");
    failPower = FALSE;
    holdPower = TRUE;
    irp = sendPathPower(SystemPowerState, power);
    assert(heldPower && !irp->Completed && device->DevicePowerState == PowerDeviceD3);
    pathIs("YW");
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    lower(pdo, heldPower);
    heldPower = NULL;
    holdPower = FALSE;
    K_Settle();
    expect(irp, STATUS_SUCCESS, 0);
    pathIs("wUa");
    assert(device->DevicePowerState == PowerDeviceD0);

    KeInitializeEvent(&processEntered, NotificationEvent, FALSE);
    KeInitializeEvent(&processReleased, NotificationEvent, FALSE);
    holdProcess = TRUE;
    pendProperty = TRUE;
    control = ioctl(&filter, IOCTL_KS_PROPERTY, (PVOID)&prop, sizeof(prop), &propertyResult, sizeof(propertyResult), KernelMode);
    pendProperty = FALSE;
    assert(pending && !control->Completed);
    callbackRead = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    KsPinAttemptProcessing(pin.FsContext, TRUE);
    KeWaitForSingleObject(&processEntered, Executive, KernelMode, FALSE, NULL);
    removalIrp = NULL;
    power.DeviceState = PowerDeviceD0;
    holdPower = TRUE;
    firstWake = sendPathPower(DevicePowerState, power);
    assert(heldPower && !firstWake->Completed);
    queuedWake = sendPathPower(DevicePowerState, power);
    assert(!queuedWake->Completed);
    removal = K_Spawn("PnP teardown", removeDuringProcess, &minor);
    K_Settle();
    assert(!K_Ended(removal) && !fdo->Deleted && !queuedWake->Completed);
    pathIs("bW");
    lower(pdo, heldPower);
    heldPower = NULL;
    holdPower = FALSE;
    K_Settle();
    assert(!K_Ended(removal) && !K_InterfacesOn());
    expect(firstWake, STATUS_SUCCESS, 0);
    if (!surprise) expect(queuedWake, STATUS_DELETE_PENDING, 0);
    expect(control, STATUS_CANCELLED, 0);
    pathIs("");
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    KeSetEvent(&processReleased, IO_NO_INCREMENT, FALSE);
    K_Settle();
    holdProcess = FALSE;
    assert(K_Ended(removal));
    expect(removalIrp, STATUS_SUCCESS, 0);
    if (surprise) expect(queuedWake, STATUS_DELETE_PENDING, 0);
    expect(callbackRead, STATUS_DEVICE_REMOVED, 0);
    pathIs(surprise ? "gxX" : "grR");
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    if (!surprise) {
        assert(fdo->Deleted);
        fdo = NULL;
    }
    end();
    pathIs(surprise ? "rR" : "");
}

/* USBDI V0 and V1 as seen by the old hub and the adopted client. */
typedef struct {
    USHORT Size, Version;
    PVOID Context;
    VOID (NTAPI *Reference)(PVOID);
    VOID (NTAPI *Dereference)(PVOID);
    VOID (NTAPI *GetVersion)(PVOID, PULONG, PULONG);
    NTSTATUS (NTAPI *QueryTime)(PVOID, PULONG);
    NTSTATUS (NTAPI *SubmitIsoOut)(PVOID, PVOID);
    NTSTATUS (NTAPI *QueryInformation)(PVOID, ULONG, PVOID, PULONG, PULONG);
    BOOLEAN (NTAPI *IsHighSpeed)(PVOID);
} TEST_USBDI;

NTSTATUS FASTCALL WkAvsUhciCall(PDEVICE_OBJECT lower, PIRP irp);

static NTSTATUS usbQueryStatus;
static USHORT usbReplyVersion;
static unsigned usbQueries, usbReferences;
static PIRP usbCaller;
static BOOLEAN usbPend, usbSawCaller;

static VOID NTAPI usbReference(PVOID context) { assert(context == pdo); ++usbReferences; }
static VOID NTAPI usbDereference(PVOID context) { assert(context == pdo && usbReferences); --usbReferences; }
static BOOLEAN NTAPI usbHigh(PVOID context) { assert(context == pdo); return TRUE; }

static VOID completeUsbQuery(PVOID context)
{
    PIRP irp = context;
    WkAvsComplete(irp, usbQueryStatus);
}

static NTSTATUS lowerUsbQuery(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    TEST_USBDI *bus = stack->Parameters.QueryInterface.Interface;
    ++usbQueries;
    usbSawCaller = irp == usbCaller;
    if (!usbSawCaller) assert(!stack->Control);
    if (!usbSawCaller && NT_SUCCESS(usbQueryStatus)) {
        bus->Size = usbReplyVersion == 1 ? sizeof(*bus) : FIELD_OFFSET(TEST_USBDI, IsHighSpeed);
        bus->Version = usbReplyVersion;
        bus->Context = dev;
        bus->Reference = usbReference;
        bus->Dereference = usbDereference;
        if (usbReplyVersion == 1) bus->IsHighSpeed = usbHigh;
        bus->Reference(bus->Context);
    }
    if (usbPend) {
        IoMarkIrpPending(irp);
        K_Spawn("USB query completion", completeUsbQuery, irp);
        return STATUS_PENDING;
    }
    return WkAvsComplete(irp, usbQueryStatus);
}

static VOID queryUsb(const GUID *type, USHORT version, TEST_USBDI *bus, NTSTATUS expected)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    usbCaller = irp;
    stack->MajorFunction = IRP_MJ_PNP;
    stack->MinorFunction = IRP_MN_QUERY_INTERFACE;
    stack->Control = 0xe0; /* The caller's SL_INVOKE_* bits. */
    stack->Parameters.QueryInterface.InterfaceType = type;
    stack->Parameters.QueryInterface.Size = sizeof(*bus);
    stack->Parameters.QueryInterface.Version = version;
    stack->Parameters.QueryInterface.Interface = bus;
    assert(WkAvsUhciCall(pdo, irp) == expected);
    expect(irp, expected, 0);
    assert(!AvsIrps);
}

static VOID nativeUhciQuery(VOID)
{
    static const GUID usbBus = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
    TEST_USBDI bus;

    newFixture();
    lowerDriver->MajorFunction[IRP_MJ_PNP] = lowerUsbQuery;
    memset(&bus, 0, sizeof(bus));
    usbQueryStatus = STATUS_SUCCESS;
    queryUsb(&custom, 1, &bus, STATUS_SUCCESS);
    assert(usbSawCaller && !bus.IsHighSpeed);
    queryUsb(&usbBus, 0, &bus, STATUS_SUCCESS);
    assert(usbSawCaller && !bus.IsHighSpeed);
    usbPend = TRUE;
    queryUsb(&usbBus, 1, &bus, STATUS_SUCCESS);
    usbPend = FALSE;
    assert(!usbSawCaller && bus.Size == sizeof(bus) && bus.Version == 1 && bus.Context == pdo);
    assert(bus.Reference == usbReference && bus.Dereference == usbDereference && !bus.IsHighSpeed(bus.Context));
    bus.Dereference(bus.Context);
    usbReplyVersion = 1;
    queryUsb(&usbBus, 1, &bus, STATUS_SUCCESS);
    assert(bus.IsHighSpeed == usbHigh && bus.IsHighSpeed(bus.Context));
    bus.Dereference(bus.Context);
    usbReplyVersion = 2;
    queryUsb(&usbBus, 1, &bus, STATUS_INVALID_DEVICE_STATE);
    assert(!usbReferences && bus.IsHighSpeed == usbHigh);
    usbQueryStatus = STATUS_NOT_SUPPORTED;
    queryUsb(&usbBus, 1, &bus, STATUS_SUCCESS);
    assert(AvsReferences == 1 && bus.Context == pdo && !bus.IsHighSpeed(bus.Context));
    assert(bus.QueryTime(bus.Context, NULL) == STATUS_NOT_SUPPORTED);
    bus.Dereference(bus.Context);
    assert(!AvsReferences);
    queryUsb(&usbBus, 1, &bus, STATUS_SUCCESS);
    assert(AvsReferences == 1);
    bus.Reference(bus.Context);
    assert(AvsReferences == 2);
    bus.Dereference(bus.Context);
    assert(AvsReferences == 1);
    bus.Dereference(bus.Context);
    assert(!AvsReferences);
    usbQueryStatus = STATUS_INVALID_DEVICE_REQUEST;
    queryUsb(&usbBus, 1, &bus, STATUS_INVALID_DEVICE_REQUEST);
    AvsFailIrpAt = 1;
    queryUsb(&usbBus, 1, &bus, STATUS_INSUFFICIENT_RESOURCES);
    assert(usbQueries == 8 && !usbReferences);
    end();
    puts("avstream_objects_test: native USBDI pass-through, V0 adaptation and UHCI fallback passed");
}

/* A v4 provider with one isochronous reservation behind the real USB PDO
 * URB handler. The configured device remains present across pin closes. */
static struct {
    WH_USBDEV Usb;
    WH_PDO Pdo;
    USBD_CONFIGURATION_HANDLE Config;
    USBD_PIPE_HANDLE Pipe;
    UC_XFER *Transfer;
    URB Iso;
    PURB PageableUrb;
    PIRP Irp;
    UCHAR Data[192];
    unsigned Alternate, Reservations, Calls, Transfers;
} reopenUsb;

static struct {
    AVS_VIDEO Video;
    PVOID Frame;
    unsigned Stops, Closes;
    BOOLEAN Usb, CheckIrql;
} reopenPin;

BOOLEAN WhUsbAcquire(WH_USBDEV *usb, BOOLEAN function)
{
    assert(!usb && !function);
    ++reopenUsb.Calls;
    return TRUE;
}

void WhUsbRelease(BOOLEAN function)
{
    assert(!function && reopenUsb.Calls);
    --reopenUsb.Calls;
}

void WhUsbTransferStart(BOOLEAN function)
{
    assert(!function && !reopenUsb.Transfers);
    ++reopenUsb.Transfers;
}

void WhUsbTransferDone(BOOLEAN function)
{
    assert(!function && reopenUsb.Transfers == 1);
    --reopenUsb.Transfers;
}

static int reopenUsbControl(ULONG id, UCHAR type, UCHAR request, USHORT value, USHORT index,
                            PVOID data, USHORT length, ULONG timeout, PULONG actual)
{
    assert(id == reopenUsb.Usb.Id && !data && !length && timeout && KeGetCurrentIrql() == PASSIVE_LEVEL);
    *actual = 0;
    if (request == USB_REQUEST_SET_CONFIGURATION) {
        assert(!type && !index && value <= 1 && !reopenUsb.Reservations);
        return 0;
    }
    assert(type == 1 && request == USB_REQUEST_SET_INTERFACE && index == 0 && value <= 1);
    if (value && reopenUsb.Reservations) return UC_ERR_NOMEM;
    assert(!reopenUsb.Transfer);
    reopenUsb.Alternate = reopenUsb.Reservations = value;
    return 0;
}

static int reopenUsbSubmit(UC_XFER *transfer, UC_ISO_PACKET *packets, ULONG count)
{
    assert(reopenUsb.Reservations == 1 && !reopenUsb.Transfer && transfer->Endpoint == 0x81);
    assert(count == 1 && packets[0].Length == sizeof(reopenUsb.Data));
    reopenUsb.Transfer = transfer;
    return 0;
}

static int reopenUsbAbort(ULONG id, UCHAR endpoint)
{
    UC_XFER *transfer = reopenUsb.Transfer;
    K_RequireIrql("USB provider Abort", PASSIVE_LEVEL);
    assert(id == reopenUsb.Usb.Id && endpoint == 0x81 && transfer);
    reopenUsb.Transfer = NULL;
    transfer->Status = UC_ERR_CANCELLED;
    transfer->Complete(transfer);
    return 0;
}

static const WINUSB_DEV_IF reopenBridge = {
    .Version = 4, .Size = FIELD_OFFSET(WINUSB_DEV_IF, RegisterFunctions),
    .Control = reopenUsbControl, .SubmitIso = reopenUsbSubmit, .Abort = reopenUsbAbort
};
const WINUSB_DEV_IF *WhUsbInterface = &reopenBridge;
BOOLEAN WhUsbIso = TRUE;

static NTSTATUS reopenUsbLower(PDEVICE_OBJECT lower, PIRP irp)
{
    assert(lower == pdo);
    return WhUsbInternalControl(&reopenUsb.Pdo, irp);
}

static PIRP reopenUrb(PURB urb)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    if (urb->UrbHeader.Function == URB_FUNCTION_SELECT_INTERFACE ||
        urb->UrbHeader.Function == URB_FUNCTION_ABORT_PIPE)
        K_RequireIrql("synchronous IoCallDriver for select-interface or abort", PASSIVE_LEVEL);
    stack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    stack->Parameters.Others.Argument1 = urb;
    K_Send(pdo, irp);
    return irp;
}

static VOID reopenUsbConfiguration(BOOLEAN select)
{
    static UCHAR configuration[] = {
        9, 2, 34, 0, 1, 1, 0, 0x80, 1,
        9, 4, 0, 0, 0, 0x0e, 2, 0, 0,
        9, 4, 0, 1, 1, 0x0e, 2, 0, 0,
        7, 5, 0x81, 1, 192, 0, 1
    };
    URB urb = {0};
    struct _URB_SELECT_CONFIGURATION *request = &urb.UrbSelectConfiguration;
    request->Hdr.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    request->Hdr.Length = FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface);
    if (select) {
        reopenUsb.Pdo.Self = pdo;
        reopenUsb.Pdo.Usb = &reopenUsb.Usb;
        reopenUsb.Usb.Pdo = &reopenUsb.Pdo;
        reopenUsb.Usb.Id = 1;
        reopenUsb.Usb.Speed = UC_SPEED_HIGH;
        KeInitializeEvent(&reopenUsb.Usb.Control, SynchronizationEvent, TRUE);
        KeInitializeSpinLock(&reopenUsb.Usb.PipeLock);
        lowerDriver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = reopenUsbLower;
        request->ConfigurationDescriptor = (PUSB_CONFIGURATION_DESCRIPTOR)configuration;
        request->Interface.Length = FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes);
        request->Hdr.Length += request->Interface.Length;
    }
    expect(reopenUrb(&urb), STATUS_SUCCESS, 0);
    reopenUsb.Config = request->ConfigurationHandle;
    assert(!!reopenUsb.Config == select);
}

static NTSTATUS reopenUsbAlternate(UCHAR alternate)
{
    URB local;
    PURB urb = reopenUsb.PageableUrb ? reopenUsb.PageableUrb : &local;
    struct _URB_SELECT_INTERFACE *request = &urb->UrbSelectInterface;
    PIRP irp;
    NTSTATUS status;
    memset(urb, 0, sizeof(*urb));
    request->Hdr.Function = URB_FUNCTION_SELECT_INTERFACE;
    request->Interface.Length = alternate ? sizeof(request->Interface) : FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes);
    request->Hdr.Length = FIELD_OFFSET(struct _URB_SELECT_INTERFACE, Interface) + request->Interface.Length;
    request->ConfigurationHandle = reopenUsb.Config;
    request->Interface.AlternateSetting = alternate;
    irp = reopenUrb(urb);
    status = irp->IoStatus.Status;
    expect(irp, status, 0);
    if (NT_SUCCESS(status)) reopenUsb.Pipe = request->Interface.Pipes[0].PipeHandle;
    return status;
}

static VOID reopenUsbRun(VOID)
{
    struct _URB_ISOCH_TRANSFER *request = &reopenUsb.Iso.UrbIsochronousTransfer;
    memset(request, 0, sizeof(*request));
    request->Hdr.Function = URB_FUNCTION_ISOCH_TRANSFER;
    request->Hdr.Length = sizeof(*request);
    request->PipeHandle = reopenUsb.Pipe;
    request->TransferFlags = USBD_TRANSFER_DIRECTION_IN | USBD_START_ISO_TRANSFER_ASAP;
    request->TransferBuffer = reopenUsb.Data;
    request->TransferBufferLength = sizeof(reopenUsb.Data);
    request->NumberOfPackets = 1;
    reopenUsb.Irp = reopenUrb(&reopenUsb.Iso);
    assert(reopenUsb.Transfer && !reopenUsb.Irp->Completed);
}

static VOID reopenUsbStop(VOID)
{
    URB urb = {0};
    urb.UrbPipeRequest.Hdr.Function = URB_FUNCTION_ABORT_PIPE;
    urb.UrbPipeRequest.Hdr.Length = sizeof(urb.UrbPipeRequest);
    urb.UrbPipeRequest.PipeHandle = reopenUsb.Pipe;
    expect(reopenUrb(&urb), STATUS_SUCCESS, 0);
    expect(reopenUsb.Irp, STATUS_CANCELLED, 0);
    reopenUsb.Irp = NULL;
    assert(reopenUsbAlternate(0) == STATUS_SUCCESS);
    /* The bridge must reject the old handle even with the device still open. */
    expect(reopenUrb(&urb), STATUS_INVALID_PARAMETER, 0);
}

static NTSTATUS NTAPI reopenState(PKSPIN pin, KSSTATE next, KSSTATE previous)
{
    assert(pin->DeviceState == previous && KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    assert(WkAvsObject(pin)->Filter->Control.Owner == K_ThreadCurrent());
    assert(WkAvsObject(pin)->Device->Control.Owner != K_ThreadCurrent());
    assert(next == previous + 1 || next + 1 == previous);
    if (previous == KSSTATE_STOP) {
        if (reopenPin.Usb) {
            NTSTATUS status = reopenUsbAlternate(1);
            if (!NT_SUCCESS(status)) return status;
        } else if (reopenPin.Frame) return STATUS_INSUFFICIENT_RESOURCES;
        assert(!reopenPin.Frame);
        reopenPin.Frame = ExAllocatePool(reopenPin.CheckIrql ? PagedPool : NonPagedPool, AVS_VIDEO_BYTES);
        assert(reopenPin.Frame);
    } else if (next == KSSTATE_RUN && reopenPin.Usb) reopenUsbRun();
    else if (next == KSSTATE_STOP) {
        if (reopenPin.Usb) reopenUsbStop();
        ExFreePool(reopenPin.Frame);
        reopenPin.Frame = NULL;
        ++reopenPin.Stops;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI reopenClose(PKSPIN pin, PIRP irp)
{
    K_RequireIrql("AVStream pin Close", PASSIVE_LEVEL);
    assert(pin->DeviceState == KSSTATE_STOP && pin->ClientState == KSSTATE_STOP);
    assert(reopenPin.Stops == reopenPin.Closes + 1 && !reopenPin.Frame);
    ++reopenPin.Closes;
    if (reopenPin.CheckIrql) assert(!K_MdlLive() && !K_MdlLocked() && !K_MdlMapped());
    return maybePend(irp, reopenPin.CheckIrql ? STATUS_PENDING : STATUS_SUCCESS);
}

static VOID captureReopen(BOOLEAN usb, BOOLEAN checkIrql)
{
    static const KSPIN_DISPATCH callbacks = {
        .Process = WkAvsVideoProcess, .SetDeviceState = reopenState, .Close = reopenClose
    };
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR path[128];
    ULONG id;
    UCHAR data[AVS_VIDEO_BYTES];
    KSSTREAM_HEADER sample = {.Size = sizeof(sample), .Data = data, .FrameExtent = sizeof(data)};
    unsigned i;
    long pool, workItems;
    unsigned refs, irps;
    memset(&reopenPin, 0, sizeof(reopenPin));
    memset(&reopenUsb, 0, sizeof(reopenUsb));
    reopenPin.Usb = usb;
    reopenPin.CheckIrql = checkIrql;
    desc.Dispatch = &callbacks;
    desc.Flags = KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY;
    beginStarted();
    if (usb) reopenUsbConfiguration(TRUE);
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    assert(KsFilterCreatePinFactory(filter.FsContext, &desc, &id) == STATUS_SUCCESS);
    pool = K_PoolLive();
    workItems = K_WorkItemsLive();
    refs = AvsReferences;
    irps = AvsIrps;
    for (i = 0; i < 2; ++i) {
        PIRP read, close;
        PKSPIN live;
        setupPinTo(&pin, &filter, path, id, NULL, &range);
        expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
        live = pin.FsContext;
        live->Context = &reopenPin.Video;
        setState(&pin, KSSTATE_ACQUIRE);
        sample.DataUsed = 0;
        read = streamIo(&pin, FALSE, &sample, sizeof(sample), UserMode);
        assert(!read->Completed);
        setState(&pin, KSSTATE_PAUSE);
        setState(&pin, KSSTATE_RUN);
        K_Settle();
        expect(read, STATUS_SUCCESS, sizeof(sample));
        assert(sample.DataUsed == sizeof(data));
        if (usb) {
            setState(&pin, KSSTATE_PAUSE);
            setState(&pin, KSSTATE_ACQUIRE);
        }
        read = streamIo(&pin, FALSE, &sample, sizeof(sample), UserMode);
        assert(!read->Completed);
        if (checkIrql) {
            PVOID item = ExAllocatePool(PagedPool, 1);
            assert(item && KsAddItemToObjectBag(live->Bag, item, NULL) == STATUS_SUCCESS);
            assert(K_MdlLive() && K_MdlLocked() && K_MdlMapped());
            K_PassiveTeardown = 1;
            reopenUsb.PageableUrb = K_NewPageablePage();
            /* Cover explicit STOP and the descent initiated by Close. */
            if (i) setState(&pin, KSSTATE_STOP);
        } else {
            expect(send(IRP_MJ_CLEANUP, 0, &pin), STATUS_SUCCESS, 0);
            K_Settle();
        }
        close = send(IRP_MJ_CLOSE, 0, &pin);
        K_Settle();
        expect(read, STATUS_CANCELLED, 0);
        if (checkIrql) {
            assert(pending && !close->Completed && pin.FsContext);
            completePending(STATUS_SUCCESS, 0);
            K_FreePageablePage();
            reopenUsb.PageableUrb = NULL;
            K_PassiveTeardown = 0;
        }
        expect(close, STATUS_SUCCESS, 0);
        assert(!pin.FsContext && reopenPin.Closes == i + 1);
        assert(!KsFilterGetChildPinCount(filter.FsContext, id));
        assert(reopenPin.Stops == i + 1 && !reopenPin.Frame);
        assert(!reopenUsb.Alternate && !reopenUsb.Reservations && !reopenUsb.Irp && !reopenUsb.Transfer &&
               !reopenUsb.Calls && !reopenUsb.Transfers && !reopenUsb.Pipe && !reopenUsb.Usb.Pipes[17].Token);
        assert(K_PoolLive() == pool && K_WorkItemsLive() == workItems);
        assert(AvsReferences == refs && AvsIrps == irps);
        assert(!K_MdlLive() && !K_MdlLocked() && !K_MdlMapped());
    }
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    if (usb) reopenUsbConfiguration(FALSE);
    end();
}

static KEVENT *closeStateGate;
static unsigned closeStateCalls;

static NTSTATUS NTAPI closeRaceState(PKSPIN pin, KSSTATE next, KSSTATE previous)
{
    AVS_OBJECT *object = WkAvsObject(pin);
    if (next != KSSTATE_STOP) return STATUS_SUCCESS;
    assert(previous == KSSTATE_ACQUIRE && object->Cleaning);
    assert(object->Filter->Control.Owner == K_ThreadCurrent());
    assert(object->Device->Control.Owner != K_ThreadCurrent());
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL);
    ++closeStateCalls;
    if (closeStateGate) KeWaitForSingleObject(closeStateGate, Executive, KernelMode, FALSE, NULL);
    return STATUS_SUCCESS;
}

static VOID closeDuringPnp(UCHAR minor, BOOLEAN closeFirst)
{
    static const KSPIN_DISPATCH callbacks = {.SetDeviceState = closeRaceState};
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    AVS_OBJECT *v;
    KEVENT gate;
    KT *closer = NULL, *remover;
    unsigned removed = removes;
    desc.Dispatch = &callbacks;
    beginStarted();
    v = WkAvsObject(device);
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, name, &desc);
    setState(&pin, KSSTATE_ACQUIRE);
    closeStateCalls = 0;

    if (closeFirst) {
        KeInitializeEvent(&gate, NotificationEvent, FALSE);
        closeStateGate = &gate;
        closer = K_Spawn("pin close", closeOnThread, &pin);
        K_Settle();
        assert(closeStateCalls == 1 && !K_Ended(closer));
    } else {
        /* Let removal publish its admission flag before stopping factories. */
        WkAvsLock(&v->Transition);
    }
    removalIrp = NULL;
    remover = K_Spawn("PnP teardown", removeDuringProcess, &minor);
    K_Settle();
    assert(!K_Ended(remover) && !fdo->Deleted && removes == removed);
    assert(minor == IRP_MN_REMOVE_DEVICE ? v->Removing : v->Surprise);

    if (closeFirst) {
        assert(pin.FsContext && !K_Ended(closer) && closeStateCalls == 1 && !v->ControlIdle.State);
        KeSetEvent(&gate, IO_NO_INCREMENT, FALSE);
        K_Settle();
        closeStateGate = NULL;
        assert(K_Ended(closer));
    } else {
        assert(device->Started && !v->Quiescing);
        expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
        assert(!closeStateCalls);
        WkAvsUnlock(&v->Transition);
        K_Settle();
    }
    assert(K_Ended(remover) && !pin.FsContext && !filter.FsContext);
    expect(removalIrp, STATUS_SUCCESS, 0);
    assert(fdo->Deleted == (minor == IRP_MN_REMOVE_DEVICE));
    end();
}

static VOID closePoweredDown(VOID)
{
    static const KSPIN_DISPATCH callbacks = {.SetDeviceState = closeRaceState};
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    POWER_STATE power;
    desc.Dispatch = &callbacks;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, name, &desc);
    setState(&pin, KSSTATE_ACQUIRE);
    power.DeviceState = PowerDeviceD3;
    expect(sendPathPower(DevicePowerState, power), STATUS_SUCCESS, 0);
    assert(device->Started && device->DevicePowerState == PowerDeviceD3);
    closeStateCalls = 0;
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    assert(!closeStateCalls && !pin.FsContext);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

int main(void)
{
    pinConnect9x();
    captureReopen(TRUE, TRUE);
    captureReopen(FALSE, FALSE);
    legacyDeviceDescriptor();
    versionTwoDeviceDescriptor();
    faults();
    lifecycle();
#ifdef WK_AVS_TEST_X86
    bagCallbackConventions();
#endif
    pinBagClose(FALSE);
    pinBagClose(TRUE);
    failedPinBagCreate();
    controls();
    eventRundown();
    nativeSemaphoreLimit();
    workRundown();
    deviceMutex();
    pinDescriptors();
    formatRetry();
    connectedControls();
    removal();
    removeNativePrivate(FALSE);
    removeNativePrivate(TRUE);
    nativeKsBinding(FALSE, FALSE, FALSE);
    nativeKsBinding(TRUE, FALSE, FALSE);
    nativeKsBinding(TRUE, TRUE, FALSE);
    nativeKsBinding(TRUE, FALSE, TRUE);
    streamPointers();
    countedVideo();
    largePinRanges();
    captureTransport();
    guestVideoBinding();
    filterStreaming();
    clockAndDiscontinuity();
    customClock();
    allocatorFraming();
    usbLifetime(TRUE);
    usbLifetime(FALSE);
    nativeUhciQuery();
    closeDuringPnp(IRP_MN_REMOVE_DEVICE, TRUE);
    closeDuringPnp(IRP_MN_REMOVE_DEVICE, FALSE);
    closeDuringPnp(IRP_MN_SURPRISE_REMOVAL, FALSE);
    closePoweredDown();
    puts("avstream_objects_test: lower USB routing, stop/restart, removal rundown and power order passed");
    streamQueueLimits();
    allocatorLimits();
    puts("avstream_objects_test: stream pointers, frame dispatch, filter selection, clocks and framing passed");
    puts("avstream_objects_test: NT video opens, chunked reads, cancellation and capture teardown passed");
    puts("avstream_objects_test: lifetimes, callbacks, descriptors, formats, controls, events and workers passed");
    return 0;
}
