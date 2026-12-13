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
extern PVOID AvsWatchedObject;
extern unsigned AvsWatchedReferences, AvsWatchedReleases;
extern BOOLEAN AvsRefuseWatchedReference;
extern VOID (*AvsWatchedLastRelease)(PVOID);
extern BOOLEAN AvsSemaphoreLimit;
extern HANDLE AvsSemaphoreHandle;
#include "avstream_rebind_names.h"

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
    AVS_CONTROL_MUTEX *mutex = &WkAvsObject(d)->Control;
    assert(d == device && !d->FunctionalDeviceObject->Deleted);
    assert(mutex->Owner == K_ThreadCurrent() && !K_SpinLocksHeld());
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
    assert(IoGetCurrentIrpStackLocation(irp)->MajorFunction == IRP_MJ_PNP &&
           IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_START_DEVICE);
    if (startStatus == STATUS_PENDING) IoMarkIrpPending(irp);
    return maybePend(irp, startStatus);
}

/* A filter create callback that frees its own factory's create
 * items, as XP SP3 defers (ks.sys 0x19f9a / 0x19fe4). */
static PVOID freeDuringCreate;
static NTSTATUS freeDuringCreateStatus[2];

static NTSTATUS NTAPI filterCreate(PKSFILTER filter, PIRP irp)
{
    assert(KsGetFilterFromIrp(irp) == filter && !KsGetPinFromIrp(irp));
    if (freeDuringCreate) {
        freeDuringCreateStatus[0] = KsFreeObjectCreateItemsByContext(device, freeDuringCreate);
        freeDuringCreateStatus[1] = KsFreeObjectCreateItemsByContext(device, freeDuringCreate);
        freeDuringCreate = NULL;
    }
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

static unsigned eventAddCheck;

static NTSTATUS eventAdd(PIRP irp, PKSEVENTDATA data, PKSEVENT_ENTRY e)
{
    PKSFILTER filter;
    NTSTATUS status;
    eventEntry = e;
    if (!eventAddCheck) return KsDefaultAddEventHandler(irp, data, e);
    filter = KsGetFilterFromIrp(irp);
    assert(filter);
    assert(KsDefaultAddEventHandler(irp, NULL, e) == STATUS_INVALID_PARAMETER);
    if (eventAddCheck == 4) {
        WkAvsRemoveEvents(WkAvsObject(filter));
        return KsDefaultAddEventHandler(irp, data, e);
    }
    if (eventAddCheck == 1) {
        KsAddEvent(filter, e);
        status = STATUS_SUCCESS;
    } else status = KsDefaultAddEventHandler(irp, data, e);
    assert(status == STATUS_SUCCESS);
    KsGenerateEvents(filter, &custom, 1, 0, NULL, NULL, NULL);
    if (eventAddCheck == 3) {
        PKEVENT target = data->EventObject.Event;
        assert(target->State);
        KeClearEvent(target);
        assert(KsGenerateEvent(e) == STATUS_NOT_FOUND && !target->State);
        assert(KsDefaultAddEventHandler(irp, data, e) == STATUS_DELETE_PENDING);
    }
    return eventAddCheck == 2 ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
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

/* XP SP3 ks.sys 0x2181a: PostStart runs in a delayed work item after the
 * Start IRP has been completed; settle so it has run. */
#define startExpect(status) do { expect(send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL), status, 0); K_Settle(); } while (0)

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
    startExpect(STATUS_SUCCESS);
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
    assert(WkAvsTestUsbRegistrationCount() == 0);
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
    startExpect(STATUS_SUCCESS);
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
    startExpect(STATUS_SUCCESS);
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

extern PUNICODE_STRING AvsCreateName;
extern HANDLE AvsCreateRoot;
extern const HANDLE AvsCreateHandle;
extern NTSTATUS AvsCreateStatus;

static VOID attributedConnect(VOID)
{
    static const WCHAR prefix[] = KSSTRING_Pin L"\\";
    const ULONG prefixBytes = sizeof(prefix) - sizeof(WCHAR);
    const ULONG payload = sizeof(KSDATAFORMAT) + 1;
    const ULONG extent = ((payload + 7) & ~7UL) + sizeof(KSMULTIPLE_ITEM) + sizeof(KSATTRIBUTE);
    struct {
        KSPIN_CONNECT Connect;
        KSDATAFORMAT Format;
        UCHAR TailAndPad[8];
        KSMULTIPLE_ITEM List;
        KSATTRIBUTE Attribute;
    } request;
    KSDATARANGE offered;
    const PKSDATARANGE ranges[] = { &offered };
    KSPIN_DESCRIPTOR descriptor = {0};
    PKSPIN_CONNECT captured = NULL;
    FILE_OBJECT file = {0};
    WCHAR name[128];
    UNICODE_STRING createName = {0, sizeof(name), name};
    PIRP irp;
    PIO_STACK_LOCATION stack;
    HANDLE result = NULL, root = &file;

    memset(&request, 0, sizeof(request));
    request.Connect.Interface.Set = (GUID){STATIC_KSINTERFACESETID_Standard};
    request.Connect.Medium.Set = (GUID){STATIC_KSMEDIUMSETID_Standard};
    request.Format = range;
    request.Format.FormatSize = payload;
    request.Format.Flags = KSDATAFORMAT_ATTRIBUTES;
    request.Format.MajorFormat = pinSet;
    request.Format.SubFormat = clockSet;
    request.Format.Specifier = custom;
    request.TailAndPad[0] = 0x53;
    request.List.Size = sizeof(request.List) + sizeof(request.Attribute);
    request.List.Count = 1;
    request.Attribute.Size = sizeof(request.Attribute);
    request.Attribute.Attribute = custom;
    offered = request.Format;
    offered.Specifier = (GUID){0};
    offered.Flags = 0;
    offered.FormatSize = sizeof(offered);
    descriptor.Communication = KSPIN_COMMUNICATION_SINK;
    descriptor.DataRangesCount = 1;
    descriptor.DataRanges = ranges;

    AvsCreateName = &createName;
    AvsCreateStatus = STATUS_SUCCESS;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_SUCCESS);
    assert(result == AvsCreateHandle && result != root);
    assert(AvsCreateRoot == root && createName.Length == prefixBytes + sizeof(request.Connect) + extent);
    assert(!memcmp(name, prefix, prefixBytes));
    assert(!memcmp((UCHAR *)name + prefixBytes, &request, sizeof(request.Connect) + extent));
    assert(!AvsCreateName && AvsCreateStatus == STATUS_NOT_SUPPORTED);
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_NOT_SUPPORTED && !result);
    result = root;
    assert(KsCreatePin(NULL, &request.Connect, 0, &result) == STATUS_INVALID_PARAMETER && !result);
    result = root;
    assert(KsCreatePin(root, NULL, 0, &result) == STATUS_INVALID_PARAMETER && !result);
    assert(KsCreatePin(root, &request.Connect, 0, NULL) == STATUS_INVALID_PARAMETER);

    {
        WCHAR guard = 0x1234;
        UNICODE_STRING shortName = {0, sizeof(guard), &guard};
        AvsCreateName = &shortName;
        AvsCreateStatus = STATUS_SUCCESS;
        result = root;
        assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_BUFFER_TOO_SMALL && !result);
        assert(guard == 0x1234 && !AvsCreateName && AvsCreateStatus == STATUS_NOT_SUPPORTED);
    }
    file.FileName = createName;
    irp = IoAllocateIrp(1, FALSE);
    assert(irp);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetCurrentIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_CREATE;
    stack->FileObject = &file;
    assert(KsValidateConnectRequest(irp, 1, &descriptor, &captured) == STATUS_SUCCESS);
    assert(!memcmp(captured, &request, sizeof(request.Connect) + extent));
    ExFreePool(captured);
    captured = NULL;
    offered.Specifier = custom;
    assert(KsValidateConnectRequest(irp, 1, &descriptor, &captured) == STATUS_SUCCESS);
    ExFreePool(captured);
    captured = NULL;
    offered.Specifier.Data1 ^= 1;
    assert(KsValidateConnectRequest(irp, 1, &descriptor, &captured) == STATUS_NO_MATCH && !captured);
    offered.Specifier = (GUID){0};
    file.FileName.Length -= 2;
    assert(KsValidateConnectRequest(irp, 1, &descriptor, &captured) == STATUS_INVALID_BUFFER_SIZE && !captured);
    file.FileName.Length += 2;
    request.List.Size -= 1;
    result = root;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_INVALID_BUFFER_SIZE && !result);
    memcpy((UCHAR *)name + prefixBytes, &request, sizeof(request.Connect) + extent);
    assert(KsValidateConnectRequest(irp, 1, &descriptor, &captured) == STATUS_INVALID_BUFFER_SIZE && !captured);
    request.List.Size += 1;
    request.List.Count = 0;
    result = root;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_INVALID_BUFFER_SIZE && !result);
    request.List.Count = 1;
    request.Attribute.Size = 0;
    result = root;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_INVALID_BUFFER_SIZE && !result);
    request.Attribute.Size = sizeof(request.Attribute) - 1;
    result = root;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_INVALID_BUFFER_SIZE && !result);
    request.Attribute.Size = sizeof(request.Attribute);
    request.Format.FormatSize = 0xffff;
    result = root;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_NAME_TOO_LONG && !result);
    request.Format.FormatSize = sizeof(KSDATAFORMAT) - 1;
    result = root;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_INVALID_BUFFER_SIZE && !result);
    request.Format.FormatSize = payload;
    K_FailAllocAt = 1;
    result = root;
    assert(KsCreatePin(root, &request.Connect, 0, &result) == STATUS_INSUFFICIENT_RESOURCES && !result);
    assert(!K_FailAllocAt);
    IoFreeIrp(irp);
    puts("avstream_objects_test: attributed relative pin create and connect matching passed");
}

static unsigned legacyIntersections;
static const KSDATARANGE *legacyFirst, *legacyLast;
static NTSTATUS legacyIntersectionResult;

#ifdef WK_AVS_TEST_X86
static NTSTATUS __attribute__((stdcall)) legacyIntersection(PIRP irp, PKSP_PIN pin, PKSDATARANGE request, PVOID output)
#else
static NTSTATUS NTAPI legacyIntersection(PIRP irp, PKSP_PIN pin, PKSDATARANGE request, PVOID output)
#endif
{
    assert(pin->PinId == 0);
    assert(irp->IoStatus.Information == 0);
    if (++legacyIntersections <= 2) {
        assert(request == legacyFirst);
        irp->IoStatus.Information = 17;
        return STATUS_NO_MATCH;
    }
    assert(request == legacyLast);
    if (NT_SUCCESS(legacyIntersectionResult)) {
        *(ULONG *)output = request->SampleSize;
        irp->IoStatus.Information = sizeof(ULONG);
    }
    return legacyIntersectionResult;
}

static VOID legacyIntersectionsByRange(VOID)
{
    struct { KSP_PIN Pin; KSMULTIPLE_ITEM List; KSDATARANGE Ranges[3]; } query = {0};
    const GUID noSpecifier = { STATIC_KSDATAFORMAT_SPECIFIER_NONE };
    KSDATAFORMAT bare;
    struct { KSMULTIPLE_ITEM List; KSATTRIBUTE Attribute; } attributes = {0};
    KSDATARANGE advertised[2];
    const PKSDATARANGE ranges[] = { &advertised[0], &advertised[1] };
    KSPIN_DESCRIPTOR descriptor = {0};
    PFNKSINTERSECTHANDLER callback = (PFNKSINTERSECTHANDLER)(void (*)(void))legacyIntersection;
    ULONG out = 0;
    PIRP irp = IoAllocateIrp(1, FALSE);
    PIO_STACK_LOCATION stack;
    unsigned i;
    assert(irp);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetCurrentIrpStackLocation(irp);
    stack->Parameters.DeviceIoControl.InputBufferLength = sizeof(query);
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(out);
    query.Pin.Property.Id = KSPROPERTY_PIN_DATAINTERSECTION;
    query.Pin.Property.Flags = KSPROPERTY_TYPE_GET;
    query.List.Size = sizeof(query.List) + sizeof(query.Ranges);
    query.List.Count = 3;
    advertised[0] = advertised[1] = range;
    advertised[0].MajorFormat = advertised[1].MajorFormat = pinSet;
    advertised[0].Specifier = (GUID){0};
    descriptor.DataRanges = ranges;
    descriptor.DataRangesCount = 2;
    for (i = 0; i < 3; ++i) {
        query.Ranges[i] = advertised[1];
        query.Ranges[i].SampleSize = i + 1;
    }
    query.Ranges[1].MajorFormat = custom;
    query.Ranges[2].SubFormat = (GUID){0};
    legacyFirst = &query.Ranges[0];
    legacyLast = &query.Ranges[2];
    legacyIntersections = 0;
    legacyIntersectionResult = STATUS_SUCCESS;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_SUCCESS);
    assert(legacyIntersections == 3 && out == 3 && irp->IoStatus.Information == sizeof(out));
    legacyIntersections = 0;
    legacyIntersectionResult = STATUS_BUFFER_TOO_SMALL;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_BUFFER_TOO_SMALL);
    assert(legacyIntersections == 3);
    legacyIntersectionResult = STATUS_SUCCESS;
    legacyIntersections = 0;
    query.List.Count = 1;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(legacyIntersections == 2 && irp->IoStatus.Information == 0);
    legacyIntersections = 0;
    descriptor.DataRanges = NULL;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_PARAMETER);
    descriptor.DataRangesCount = 0;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(!legacyIntersections);
    descriptor.DataRanges = ranges;
    descriptor.DataRangesCount = 2;
    query.Ranges[0].Flags = KSDATARANGE_REQUIRED_ATTRIBUTES;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_PARAMETER);
    query.Ranges[0].Flags = 1;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_PARAMETER);
    query.Ranges[0].Flags = KSDATARANGE_ATTRIBUTES | KSDATARANGE_REQUIRED_ATTRIBUTES;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    query.List.Count = 2;
    query.List.Size = sizeof(query.List) + sizeof(KSDATARANGE) + sizeof(KSMULTIPLE_ITEM) - 1;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    query.List.Size = sizeof(query.List) + sizeof(KSDATARANGE) + sizeof(attributes);
    attributes.List.Size = sizeof(KSMULTIPLE_ITEM) - 1;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    attributes.List.Size = sizeof(attributes) + 1;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    attributes.List.Size = sizeof(attributes);
    attributes.List.Count = 1;
    attributes.Attribute.Size = sizeof(KSATTRIBUTE) + 1;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    attributes.Attribute.Size = sizeof(KSATTRIBUTE) - 1;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    attributes.Attribute.Size = sizeof(KSATTRIBUTE);
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    /* A required-attributes range needs a required attribute. */
    assert(!legacyIntersections);
    query.Ranges[0].Flags = KSDATARANGE_ATTRIBUTES;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(legacyIntersections == 2);
    legacyIntersections = 0;
    attributes.Attribute.Flags = 2;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    attributes.Attribute.Flags = KSATTRIBUTE_REQUIRED;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    /* The required caller attribute matches nothing a plain factory range
     * offers, so no pair reaches the callback. */
    query.Ranges[0].Flags |= KSDATARANGE_REQUIRED_ATTRIBUTES;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(!legacyIntersections);
    attributes.List.Count = 2;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    attributes.List.Count = 0;
    memcpy(&query.Ranges[1], &attributes, sizeof(attributes));
    query.Ranges[0].Flags = KSDATARANGE_ATTRIBUTES;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    assert(!legacyIntersections);
    query.List.Size = sizeof(query.List) + sizeof(query.Ranges);
    query.Ranges[0].Flags = 0;
    query.Ranges[1] = advertised[1];
    query.Ranges[1].FormatSize = sizeof(KSDATARANGE) - 1;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    assert(legacyIntersections == 2);
    legacyIntersections = 0;
    query.List.Count = 1;
    query.Ranges[0].SubFormat = clockSet;
    query.Ranges[0].Specifier = noSpecifier;
    advertised[0].MajorFormat = (GUID){0};
    advertised[0].SubFormat = (GUID){0};
    advertised[0].SampleSize = 19;
    descriptor.DataRangesCount = 1;
    stack->Parameters.DeviceIoControl.OutputBufferLength = 0;
    assert(KsPinDataIntersection(irp, &query.Pin, NULL, 1, &descriptor, callback) == STATUS_BUFFER_OVERFLOW);
    assert(irp->IoStatus.Information == sizeof(bare) && !legacyIntersections);
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(bare) - 1;
    assert(KsPinDataIntersection(irp, &query.Pin, &bare, 1, &descriptor, callback) == STATUS_BUFFER_TOO_SMALL);
    assert(!irp->IoStatus.Information && !legacyIntersections);
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(bare);
    assert(KsPinDataIntersection(irp, &query.Pin, &bare, 1, &descriptor, callback) == STATUS_SUCCESS);
    assert(irp->IoStatus.Information == sizeof(bare) && !legacyIntersections);
    assert(bare.FormatSize == sizeof(bare) && bare.SampleSize == 19);
    assert(IsEqualGUID(&bare.MajorFormat, &pinSet) && IsEqualGUID(&bare.SubFormat, &clockSet));
    assert(IsEqualGUID(&bare.Specifier, &noSpecifier));
    query.Ranges[0].SubFormat = (GUID){0};
    assert(KsPinDataIntersection(irp, &query.Pin, &bare, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(legacyIntersections == 1);
    legacyIntersections = 0;
    query.Ranges[0].FormatSize += 1;
    assert(KsPinDataIntersection(irp, &query.Pin, &bare, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    query.Ranges[0].Specifier = (GUID){0};
    assert(KsPinDataIntersection(irp, &query.Pin, &bare, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    query.Ranges[0].Flags = KSDATARANGE_ATTRIBUTES;
    assert(KsPinDataIntersection(irp, &query.Pin, &bare, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    query.Ranges[0].Specifier = noSpecifier;
    assert(KsPinDataIntersection(irp, &query.Pin, &bare, 1, &descriptor, callback) == STATUS_INVALID_BUFFER_SIZE);
    assert(!legacyIntersections);
    IoFreeIrp(irp);
    puts("avstream_objects_test: legacy intersection screens factory pairs and passes caller ranges");
}

static unsigned attributeCalls;
static NTSTATUS attributeResults[4];
static PVOID attributeStorage[4];

#ifdef WK_AVS_TEST_X86
static NTSTATUS __attribute__((stdcall)) attributeIntersection(PIRP irp, PKSP_PIN pin, PKSDATARANGE request, PVOID output)
#else
static NTSTATUS NTAPI attributeIntersection(PIRP irp, PKSP_PIN pin, PKSDATARANGE request, PVOID output)
#endif
{
    NTSTATUS status;
    assert(attributeCalls < sizeof(attributeResults) / sizeof(attributeResults[0]));
    status = attributeResults[attributeCalls];
    (void)pin;
    (void)request;
    attributeStorage[attributeCalls++] = KSPROPERTY_ATTRIBUTES_IRP_STORAGE(irp);
    if (NT_SUCCESS(status)) {
        PKSDATAFORMAT format = output;
        format->FormatSize = sizeof(*format);
        format->Flags = KSDATAFORMAT_ATTRIBUTES | KSDATARANGE_REQUIRED_ATTRIBUTES;
        irp->IoStatus.Information = sizeof(*format);
    }
    return status;
}

/* XP SP3 negotiates attributes per pair: a factory range with
 * KSDATARANGE_ATTRIBUTES is followed in DataRanges by its KSATTRIBUTE_LIST,
 * matched caller attributes are marked in the caller's buffer, and the
 * callback finds the factory list in the IRP when attributes matched. */
static VOID attributeIntersections(VOID)
{
    static const GUID first = {0xf1ab8040, 0x513a, 0x4ab3, {1,2,3}};
    static const GUID second = {0xf1ab8041, 0x513a, 0x4ab3, {1,2,3}};
    struct {
        KSP_PIN Pin;
        KSMULTIPLE_ITEM List;
        KSDATARANGE Range;
        KSMULTIPLE_ITEM Attributes;
        KSATTRIBUTE Items[2];
    } query = {0};
    KSDATARANGE plain = range, listed = range, other = range;
    KSATTRIBUTE offered = { sizeof(KSATTRIBUTE), KSATTRIBUTE_REQUIRED, first };
    PKSATTRIBUTE offers[] = { &offered };
    KSATTRIBUTE_LIST offeredList = { 1, offers };
    PKSDATARANGE factoryRanges[] = { &plain, &listed, (PKSDATARANGE)(PVOID)&offeredList, &other };
    PFNKSINTERSECTHANDLER callback = (PFNKSINTERSECTHANDLER)(void (*)(void))attributeIntersection;
    KSPIN_DESCRIPTOR descriptor = {0};
    KSDATAFORMAT out;
    PVOID sentinel = &descriptor;
    PIRP irp = IoAllocateIrp(1, FALSE);
    PIO_STACK_LOCATION stack;
    assert(irp);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetCurrentIrpStackLocation(irp);
    stack->Parameters.DeviceIoControl.InputBufferLength = sizeof(query);
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(out);
    query.Pin.Property.Id = KSPROPERTY_PIN_DATAINTERSECTION;
    query.Pin.Property.Flags = KSPROPERTY_TYPE_GET;
    query.List.Size = sizeof(query) - sizeof(query.Pin);
    query.List.Count = 2;
    query.Range = range;
    query.Range.Flags = KSDATARANGE_ATTRIBUTES;
    query.Attributes.Size = sizeof(query.Attributes) + sizeof(query.Items);
    query.Attributes.Count = 2;
    query.Items[0].Size = query.Items[1].Size = sizeof(KSATTRIBUTE);
    query.Items[0].Attribute = first;
    query.Items[1].Attribute = second;
    listed.Flags = KSDATARANGE_ATTRIBUTES;
    descriptor.DataRanges = factoryRanges;
    descriptor.DataRangesCount = 4;

    /* The plain range matches with no attributes and leaves the IRP's
     * attribute storage alone; the listed range matches the first caller
     * attribute, so every caller attribute counts and the callback sees
     * the factory list. A listed range keeps the format's flags. */
    irp->Tail.Overlay.DriverContext[2] = sentinel;
    attributeCalls = 0;
    attributeResults[0] = STATUS_NO_MATCH;
    attributeResults[1] = STATUS_SUCCESS;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_SUCCESS);
    assert(attributeCalls == 2 && attributeStorage[0] == sentinel && attributeStorage[1] == &offeredList);
    assert(out.Flags == (KSDATAFORMAT_ATTRIBUTES | KSDATARANGE_REQUIRED_ATTRIBUTES));
    assert(query.Items[0].Flags == 0 && query.Items[1].Flags == 0);

    /* A plain factory range's format leaves with the attribute flags
     * cleared. */
    irp->Tail.Overlay.DriverContext[2] = sentinel;
    attributeCalls = 0;
    attributeResults[0] = STATUS_SUCCESS;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_SUCCESS);
    assert(attributeCalls == 1 && out.Flags == 0);

    /* The count pass reads only the first caller attribute: with the
     * matched attribute second, nothing counts and its mark stays. */
    query.Items[0].Attribute = second;
    query.Items[1].Attribute = first;
    attributeCalls = 0;
    attributeResults[0] = attributeResults[1] = attributeResults[2] = STATUS_NO_MATCH;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(attributeCalls == 3);
    assert(attributeStorage[0] == sentinel && attributeStorage[1] == sentinel && attributeStorage[2] == sentinel);
    assert(query.Items[0].Flags == 0 && query.Items[1].Flags == 0x80000000UL);
    query.Items[1].Flags = 0;

    /* An unmatched required factory attribute fails the listed pair; the
     * list's entry is skipped, not read as a range. */
    query.Attributes.Count = 1;
    query.Attributes.Size = sizeof(query.Attributes) + sizeof(KSATTRIBUTE);
    query.List.Size = sizeof(query) - sizeof(query.Pin) - sizeof(KSATTRIBUTE);
    attributeCalls = 0;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(attributeCalls == 2);

    /* A required caller attribute fails pairs that do not offer it. */
    query.Range.Flags = KSDATARANGE_ATTRIBUTES | KSDATARANGE_REQUIRED_ATTRIBUTES;
    query.Items[0].Attribute = first;
    query.Items[0].Flags = KSATTRIBUTE_REQUIRED;
    attributeCalls = 0;
    attributeResults[0] = STATUS_SUCCESS;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_SUCCESS);
    assert(attributeCalls == 1 && attributeStorage[0] == &offeredList);
    assert(query.Items[0].Flags == KSATTRIBUTE_REQUIRED);

    /* Without a caller list, a factory list is not consulted unless the
     * factory range requires attributes. */
    query.Range.Flags = 0;
    query.List.Count = 1;
    query.List.Size = sizeof(query.List) + sizeof(query.Range);
    attributeCalls = 0;
    attributeResults[0] = STATUS_NO_MATCH;
    attributeResults[1] = STATUS_SUCCESS;
    irp->Tail.Overlay.DriverContext[2] = sentinel;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_SUCCESS);
    assert(attributeCalls == 2 && attributeStorage[1] == sentinel);
    listed.Flags |= KSDATARANGE_REQUIRED_ATTRIBUTES;
    attributeCalls = 0;
    attributeResults[1] = STATUS_NO_MATCH;
    attributeResults[2] = STATUS_NO_MATCH;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_NO_MATCH);
    assert(attributeCalls == 2);

    /* A listed factory range must be followed by its list. */
    factoryRanges[2] = NULL;
    attributeCalls = 0;
    attributeResults[0] = STATUS_NO_MATCH;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_PARAMETER);
    assert(attributeCalls == 1);
    factoryRanges[2] = (PKSDATARANGE)(PVOID)&offeredList;
    descriptor.DataRangesCount = 2;
    attributeCalls = 0;
    attributeResults[0] = STATUS_NO_MATCH;
    assert(KsPinDataIntersection(irp, &query.Pin, &out, 1, &descriptor, callback) == STATUS_INVALID_PARAMETER);
    assert(attributeCalls == 1);
    IoFreeIrp(irp);
    puts("avstream_objects_test: attribute intersection per factory pair as XP SP3");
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
    startExpect(STATUS_SUCCESS);
    setupFilter(&filter, L"\\GLOBAL");
    expect(sendMode(IRP_MJ_CREATE, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, inlineName);
    memcpy(name, prefix, sizeof(prefix) - sizeof(WCHAR));
    memcpy((UCHAR *)name + sizeof(prefix) - sizeof(WCHAR), &request, sizeof(request));
    pin.FileName.Buffer = name;
    pin.FileName.Length = pin.FileName.MaximumLength = sizeof(prefix) - sizeof(WCHAR) + sizeof(request);
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_INVALID_BUFFER_SIZE, 0);
    use9xMapper = TRUE;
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
    assert(WkAvsTestUsbRegistrationCount() == 0);
    addStatus = STATUS_SUCCESS;
    attach();
    startStatus = STATUS_UNSUCCESSFUL;
    startExpect(STATUS_UNSUCCESSFUL);
    assert(!K_InterfacesOn() && !device->Started);
    startStatus = STATUS_SUCCESS;
    K_FailRegisterInterfaceAt = 2;
    /* The Start IRP carries Start's answer; the PostStart work item then
     * fails to turn the interfaces on and the device stays stopped. */
    startExpect(STATUS_SUCCESS);
    assert(!K_InterfacesOn() && !device->Started);
    startExpect(STATUS_SUCCESS);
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
    assert(!request->Completed && request->MarkedPending && pending == request);
    assert(!device->Started && !K_InterfacesOn());
    /* XP SP3 0x1e2a5: a pending Start counts as success; PostStart is queued
     * and the device starts before the minidriver completes the IRP. */
    K_Settle();
    assert(!request->Completed && device->Started && K_InterfacesOn() == 2);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_SUCCESS, 0);
    assert(K_InterfacesOn() == 2);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"dynamic", NULL, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    assert(K_InterfacesOn() == 4);
    assert(KsFilterFactoryUpdateCacheData(factory, NULL) == STATUS_SUCCESS && AvsCacheWrites == 2);
    K_FailDisableInterfaceAt = 2;
    assert(KsFilterFactorySetDeviceClassesState(factory, FALSE) == STATUS_UNSUCCESSFUL);
    assert(WkAvsObject(factory)->Enabled && K_InterfacesOn() == 3);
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
    KsAcquireControl(filterObject);
    assert(!KsFilterGetChildPinCount(filterObject, 0));
    assert(!KsFilterGetFirstChildPin(filterObject, 0));
    KsReleaseControl(filterObject);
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
    assert(WkAvsMutexOwner(&owner->Device->BagLock) != K_ThreadCurrent());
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

    assert(KsAddItemToObjectBag(NULL, &early, NULL) == STATUS_INVALID_PARAMETER);
    assert(KsAddItemToObjectBag(bag, NULL, NULL) == STATUS_INVALID_PARAMETER);
    K_FailAllocAt = 1;
    assert(KsAddItemToObjectBag(bag, &early, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    K_FailAllocAt = 2;
    assert(KsAddItemToObjectBag(bag, &early, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    assert(!KsRemoveItemFromObjectBag(bag, &early, FALSE));
    item = addBagItem(bag, live, pinCloses, &early);
    assert(KsAddItemToObjectBag(bag, item, freeBagItem) == STATUS_SUCCESS);
    assert(KsRemoveItemFromObjectBag(bag, item, TRUE) == 2 && !early);
    assert(KsRemoveItemFromObjectBag(bag, item, TRUE) == 1 && early == 1);
    assert(KsRemoveItemFromObjectBag(bag, item, TRUE) == 0);
    item = addBagItem(bag, live, pinCloses, &caller);
    assert(KsRemoveItemFromObjectBag(bag, item, FALSE) == 1 && !caller);
    ExFreePool(item);

    item = addBagItem(bag, live, pinCloses + 1, &pinOnly);
    assert(KsAddItemToObjectBag(bag, item, freeBagItem) == STATUS_SUCCESS);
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
    assert(KsMergeAutomationTables(NULL, &malformed, NULL, object->Bag) == STATUS_INVALID_PARAMETER);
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
    {
        PKSAUTOMATION_TABLE prior = merged;
        long live = K_PoolLive();
        assert(KsMergeAutomationTables(&merged, NULL, NULL, object->Bag) == STATUS_SUCCESS);
        assert(merged == prior && K_PoolLive() == live);
        K_FailAllocAt = 2;
        assert(KsMergeAutomationTables(&merged, prior, prior, object->Bag) == STATUS_INSUFFICIENT_RESOURCES);
        assert(merged == prior && K_PoolLive() == live);
        assert(KsMergeAutomationTables(&merged, prior, prior, object->Bag) == STATUS_SUCCESS);
        assert(merged != prior && K_PoolLive() == live);
        assert(WkAvsGuid(merged->PropertySets[0].Set, &custom));
        assert(merged->PropertySets[0].PropertiesCount == 3);
    }
    assert(KsFilterCreatePinFactory(object, pins, &pinId) == STATUS_SUCCESS && pinId == 1);
    assert(object->Descriptor != old && old->PinDescriptorsCount == 1 && object->Descriptor->PinDescriptorsCount == 2);
    block = WkAvsAlloc(sizeof(ULONG));
    *(ULONG *)block = 71;
    assert(KsAddItemToObjectBag(object->Bag, block, NULL) == STATUS_SUCCESS);
    assert(KsAddItemToObjectBag(device->Bag, block, NULL) == STATUS_SUCCESS);
    changed = block;
    assert(_KsEdit(NULL, &changed, sizeof(ULONG), sizeof(ULONG), 0x456) == STATUS_INVALID_PARAMETER);
    assert(_KsEdit(object->Bag, NULL, sizeof(ULONG), sizeof(ULONG), 0x456) == STATUS_INVALID_PARAMETER);
    assert(_KsEdit(object->Bag, &changed, 0, sizeof(ULONG), 0x456) == STATUS_INVALID_PARAMETER);
    K_FailAllocAt = 2;
    assert(_KsEdit(object->Bag, &changed, 2 * sizeof(ULONG), sizeof(ULONG), 0x456) == STATUS_INSUFFICIENT_RESOURCES);
    assert(changed == block && *(ULONG *)block == 71);
    assert(_KsEdit(object->Bag, &changed, 2 * sizeof(ULONG), sizeof(ULONG), 0x456) == STATUS_SUCCESS);
    assert(changed != block && *(ULONG *)changed == 71 && ((ULONG *)changed)[1] == 0);
    assert(KsRemoveItemFromObjectBag(device->Bag, block, TRUE) == 1);
    assert(K_PoolTag(changed) == 0x456);
    block = changed;
    assert(KsAddItemToObjectBag(object->Bag, block, NULL) == STATUS_SUCCESS);
    assert(_KsEdit(object->Bag, &changed, 2 * sizeof(ULONG), 2 * sizeof(ULONG), 0x894) == STATUS_SUCCESS);
    assert(changed != block && *(ULONG *)changed == 71 && K_PoolTag(changed) == 0x894);
    assert(KsRemoveItemFromObjectBag(object->Bag, block, TRUE) == 1);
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

static VOID eventPublication(VOID)
{
    FILE_OBJECT file;
    PKSFILTER filter;
    KEVENT target;
    KSEVENTDATA event = {.NotificationType = KSEVENTF_EVENT_OBJECT};
    KSIDENTIFIER id = {.Set = custom, .Id = 1, .Flags = KSEVENT_TYPE_ENABLE};
    unsigned removed = eventRemoves;
    beginStarted();
    setupFilter(&file, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &file), STATUS_SUCCESS, 0);
    filter = KsGetObjectFromFileObject(&file);
    assert(filter);
    KeInitializeEvent(&target, NotificationEvent, FALSE);
    event.EventObject.Event = &target;

    eventAddCheck = 1;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), KernelMode), STATUS_SUCCESS, 0);
    assert(target.State);
    expect(ioctl(&file, IOCTL_KS_DISABLE_EVENT, &event, sizeof(event), NULL, 0, KernelMode), STATUS_SUCCESS, 0);
    assert(eventRemoves == ++removed);

    KeClearEvent(&target);
    eventAddCheck = 2;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), KernelMode), STATUS_UNSUCCESSFUL, 0);
    assert(target.State && eventRemoves == removed);
    KeClearEvent(&target);
    KsGenerateEvents(filter, &custom, 1, 0, NULL, NULL, NULL);
    assert(!target.State);

    eventAddCheck = 3;
    id.Flags = KSEVENT_TYPE_ONESHOT;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), KernelMode), STATUS_SUCCESS, 0);
    assert(!target.State && eventRemoves == ++removed);

    KeClearEvent(&target);
    eventAddCheck = 4;
    id.Flags = KSEVENT_TYPE_ENABLE;
    expect(ioctl(&file, IOCTL_KS_ENABLE_EVENT, &id, sizeof(id), &event, sizeof(event), KernelMode), STATUS_DELETE_PENDING, 0);
    assert(!target.State && eventRemoves == removed);
    eventAddCheck = 0;
    expect(send(IRP_MJ_CLOSE, 0, &file), STATUS_SUCCESS, 0);
    assert(eventRemoves == removed);
    end();
    puts("avstream_objects_test: immediate event publication, one-shot retirement and rollback passed");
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

typedef struct {
    AVS_OBJECT *Object;
    BOOLEAN Reentered;
} RECURSIVE_CONTROL;

static VOID acquireControlTwice(PVOID context)
{
    RECURSIVE_CONTROL *test = context;
    AVS_OBJECT *object = test->Object;
    if (object->Type == AvsDevice) {
        KsAcquireDevice(&object->Public.Device);
        KsAcquireDevice(&object->Public.Device);
        test->Reentered = TRUE;
        KsReleaseDevice(&object->Public.Device);
    } else {
        KsAcquireControl(&object->Public.Filter);
        KsAcquireControl(&object->Public.Filter);
        test->Reentered = TRUE;
        KsReleaseControl(&object->Public.Filter);
    }
}

static VOID checkNonrecursiveControl(PVOID object)
{
    RECURSIVE_CONTROL test = { WkAvsObject(object), FALSE };
    AVS_CONTROL_MUTEX *mutex = &test.Object->Control;
    KT *thread = K_Spawn("recursive control", acquireControlTwice, &test);
    K_Settle();
    assert(!test.Reentered && !K_Ended(thread) && mutex->Owner == thread);
    /* Give the deliberately stuck waiter its token so the fixture can exit. */
    KeSetEvent(&mutex->Available, IO_NO_INCREMENT, FALSE);
    K_Settle();
    assert(test.Reentered && K_Ended(thread) && !mutex->Owner && mutex->Available.State);
}

static VOID deviceMutex(VOID)
{
    FILE_OBJECT filter;
    PKSFILTERFACTORY factory;
    unsigned starts = postStarts;
    beginStarted();
    assert(postStarts == starts + 1);
    KsAcquireDevice(device);
    assertDeviceMutex(device);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"power", NULL, 0,
                                 factorySleep, factoryWake, &factory) == STATUS_SUCCESS);
    assertDeviceMutex(device);
    KsReleaseDevice(device);
    assert(WkAvsObject(device)->Control.Available.State);
    checkNonrecursiveControl(device);
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    checkNonrecursiveControl(filter.FsContext);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_QUERY_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    sendPower(IRP_MN_QUERY_POWER, PowerDeviceD3);
    sendPower(IRP_MN_SET_POWER, PowerDeviceD3);
    sendPower(IRP_MN_SET_POWER, PowerDeviceD0);
    assert(queryStops == 1 && queryRemoves == 1 && queryPowers == 1 && setPowers == 2 && sleeps == 1 && wakes == 1);
    end();
}

static VOID factoryFreeOnStop(VOID)
{
    PKSFILTERFACTORY factory, replacement;
    FILE_OBJECT filter, another;
    beginStarted();
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"transient", NULL, KSCREATE_ITEM_FREEONSTOP,
                                 NULL, NULL, &factory) == STATUS_SUCCESS);
    setupFilter(&filter, L"transient");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_PNP, IRP_MN_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    assert(filter.FsContext && KsGetParent(filter.FsContext) == factory);
    assert(KsFilterFactorySetDeviceClassesState(KsGetFirstChild(device), TRUE) == STATUS_DEVICE_NOT_READY);
    startExpect(STATUS_SUCCESS);
    assert(KsFilterFactorySetDeviceClassesState(factory, TRUE) == STATUS_DELETE_PENDING);
    setupFilter(&another, L"transient");
    expect(send(IRP_MJ_CREATE, 0, &another), STATUS_OBJECT_NAME_NOT_FOUND, 0);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"transient", NULL, 0,
                                 NULL, NULL, &replacement) == STATUS_SUCCESS);
    assert(replacement != factory);
    expect(send(IRP_MJ_CREATE, 0, &another), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &another), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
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

    malformed.PinDescriptorSize = 0;
    assert(KsCreateFilterFactory(fdo, &malformed, L"empty", NULL, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    setupFilter(&filter, L"empty");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    KsAcquireControl(filter.FsContext);
    K_FailAllocAt = 1;
    assert(KsFilterCreatePinFactory(filter.FsContext, pins, &id) == STATUS_INSUFFICIENT_RESOURCES && id == 0x42);
    assert(KsFilterCreatePinFactory(filter.FsContext, pins, &id) == STATUS_SUCCESS && id == 0);
    assert(((PKSFILTER)filter.FsContext)->Descriptor->PinDescriptorSize == sizeof(*pins));
    KsReleaseControl(filter.FsContext);
    setupPin(&pin, &filter, name);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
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

static VOID pinSiblingReservation(VOID)
{
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, first, reserved, last;
    WCHAR names[3][128];
    PKSFILTER live;
    PIRP request;
    ULONG id;

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    live = filter.FsContext;
    desc.InstancesPossible = 3;
    assert(KsFilterCreatePinFactory(live, &desc, &id) == STATUS_SUCCESS);
    setupPinTo(&first, &filter, names[0], id, NULL, &range);
    setupPinTo(&reserved, &filter, names[1], id, NULL, &range);
    setupPinTo(&last, &filter, names[2], id, NULL, &range);
    expect(send(IRP_MJ_CREATE, 0, &first), STATUS_SUCCESS, 0);
    pinStatus = STATUS_PENDING;
    request = send(IRP_MJ_CREATE, 0, &reserved);
    pinStatus = STATUS_SUCCESS;
    assert(!request->Completed && !reserved.FsContext);
    expect(send(IRP_MJ_CREATE, 0, &last), STATUS_SUCCESS, 0);
    KsAcquireControl(first.FsContext);
    assert(WkAvsObject(live)->Control.Owner == K_ThreadCurrent());
    assert(KsFilterGetChildPinCount(live, id) == 2);
    assert(KsFilterGetFirstChildPin(live, id) == first.FsContext);
    assert(KsPinGetNextSiblingPin(first.FsContext) == last.FsContext);
    KsReleaseControl(live);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_SUCCESS, 0);
    assert(KsFilterGetChildPinCount(live, id) == 3);
    assert(KsPinGetNextSiblingPin(first.FsContext) == reserved.FsContext);
    assert(KsPinGetNextSiblingPin(reserved.FsContext) == last.FsContext);
    assert(!KsPinGetNextSiblingPin(last.FsContext));
    expect(send(IRP_MJ_CLOSE, 0, &first), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &reserved), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &last), STATUS_SUCCESS, 0);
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

NTSTATUS NTAPI KsQueryInformationFile(PFILE_OBJECT, PVOID, ULONG, FILE_INFORMATION_CLASS);

static unsigned fastQueries, irpQueries;
static BOOLEAN fastHandlesQuery;

static BOOLEAN NTAPI fastBasic(PFILE_OBJECT file, BOOLEAN wait, FILE_BASIC_INFORMATION *info,
                               PIO_STATUS_BLOCK io, PDEVICE_OBJECT related)
{
    assert(file->DeviceObject == related && wait);
    ++fastQueries;
    if (!fastHandlesQuery) return FALSE;
    info->FileAttributes = 17;
    io->Status = STATUS_SUCCESS;
    return TRUE;
}

static BOOLEAN NTAPI fastStandard(PFILE_OBJECT file, BOOLEAN wait, FILE_STANDARD_INFORMATION *info,
                                  PIO_STATUS_BLOCK io, PDEVICE_OBJECT related)
{
    assert(file->DeviceObject == related && wait);
    ++fastQueries;
    if (!fastHandlesQuery) return FALSE;
    info->NumberOfLinks = 9;
    io->Status = STATUS_NOT_SUPPORTED;
    return TRUE;
}

static NTSTATUS NTAPI queryByIrp(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    assert(stack->FileObject->DeviceObject == dev && irp->RequestorMode == KernelMode);
    assert(stack->Parameters.QueryFile.Length && irp->AssociatedIrp.SystemBuffer);
    ++irpQueries;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    IoCompleteRequest(irp, 0);
    return STATUS_INVALID_DEVICE_REQUEST;
}

NTSTATUS NTAPI KsReadFile(PFILE_OBJECT, PKEVENT, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG, KPROCESSOR_MODE);
NTSTATUS NTAPI KsWriteFile(PFILE_OBJECT, PKEVENT, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG, KPROCESSOR_MODE);
NTSTATUS NTAPI KsSynchronousIoControlDevice(PFILE_OBJECT, KPROCESSOR_MODE, ULONG, PVOID, ULONG, PVOID, ULONG, PULONG);

static KPROCESSOR_MODE filePreviousMode, fileMode;
static KEVENT *fileEvent;
static unsigned fileFastCalls, fileIrpCalls, fileProbes, fileRefs;
static BOOLEAN fileFastHandled;
static NTSTATUS fileFastStatus, fileProbeStatus;
static UCHAR fileMajor, fileBuffer[8];
static unsigned fileLength;
static PIRP pendingFileIrp;
static PKEVENT fileWaitTarget;
static KT *fileWaitThread;
static unsigned fileWaits;
static int filePend;
static ULONG *fileReturned;
static char filePort;

KPROCESSOR_MODE ExGetPreviousMode(VOID) { return filePreviousMode; }
KPROCESSOR_MODE NTAPI KeGetPreviousMode(VOID) { return filePreviousMode; }

#ifdef WK_AVS_TEST_EARLY_FILE
static ULONG fileUserProbeLimit = 0x7fff0000UL;

ULONG WkAvsTestUserProbeLimit(VOID) { return fileUserProbeLimit; }
NTSTATUS WkAvsTestProbeReadRange(PVOID buffer, ULONG length, ULONG alignment)
    __attribute__((weak));

static VOID earlyFileProbePaths(VOID)
{
    KEVENT event;
    FILE_OBJECT file = {0};
    IO_STATUS_BLOCK io = {0};

    assert(WkAvsTestProbeReadRange);
    assert(WkAvsTestProbeReadRange((PVOID)0xffffffffUL, 0, 4) == STATUS_SUCCESS);
    assert(WkAvsTestProbeReadRange((PVOID)0xffffffffUL, 2, 4) == STATUS_DATATYPE_MISALIGNMENT);
    assert(WkAvsTestProbeReadRange((PVOID)0xfffffff8UL, 16, 4) == STATUS_ACCESS_VIOLATION);
    assert(WkAvsTestProbeReadRange((PVOID)0x7ffefffcUL, 4, 4) == STATUS_SUCCESS);
    assert(WkAvsTestProbeReadRange((PVOID)0x7ffefffcUL, 5, 4) == STATUS_ACCESS_VIOLATION);
    assert(WkAvsTestProbeReadRange((PVOID)0x7fff0000UL, 1, 1) == STATUS_ACCESS_VIOLATION);
    fileUserProbeLimit = 0xbfff0000UL;
    assert(WkAvsTestProbeReadRange((PVOID)0x80000000UL, 1, 1) == STATUS_SUCCESS);
    assert(WkAvsTestProbeReadRange((PVOID)0xbffeffffUL, 1, 1) == STATUS_SUCCESS);
    assert(WkAvsTestProbeReadRange((PVOID)0xbffeffffUL, 2, 1) == STATUS_ACCESS_VIOLATION);
    fileUserProbeLimit = 0;
    assert(WkAvsTestProbeReadRange((PVOID)0x7fff0000UL, 1, 1) == STATUS_NOT_SUPPORTED);
    fileUserProbeLimit = 0x7fff0000UL;

    KeInitializeEvent(&event, NotificationEvent, TRUE);
    KeInitializeEvent(&file.Event, NotificationEvent, TRUE);
    assert(KsWriteFile(&file, &event, NULL, &io, (PVOID)0x7fff0000UL, 1, 0,
                       UserMode) == STATUS_ACCESS_VIOLATION);
    assert(!event.State && file.Event.State);
    puts("avstream_objects_test: early NT user probe boundaries and refusal paths passed");
}
#endif

NTSTATUS WkAvsTestProbeFileBuffer(PVOID buffer, ULONG length, BOOLEAN writeAccess)
{
    assert(buffer == fileBuffer && length == sizeof(fileBuffer));
    assert(writeAccess == (fileMajor == IRP_MJ_READ));
    assert(!fileEvent || !fileEvent->State);
    ++fileProbes;
    return fileProbeStatus;
}

static BOOLEAN NTAPI fastTransfer(PFILE_OBJECT file, PLARGE_INTEGER offset, ULONG length,
                                  BOOLEAN wait, ULONG key, PVOID buffer, PIO_STATUS_BLOCK io,
                                  PDEVICE_OBJECT dev)
{
    assert(dev == file->DeviceObject && offset == &file->CurrentByteOffset && offset->QuadPart == 123);
    assert(wait && key == 19 && buffer == fileBuffer && length == fileLength);
    assert(file->Event.State && (!fileEvent || !fileEvent->State));
    ++fileFastCalls;
    io->Status = fileFastStatus;
    io->Information = 5;
    return fileFastHandled;
}

static BOOLEAN NTAPI fastRead(PFILE_OBJECT file, PLARGE_INTEGER offset, ULONG length,
                              BOOLEAN wait, ULONG key, PVOID buffer, PIO_STATUS_BLOCK io, PDEVICE_OBJECT dev)
{
    assert(fileMajor == IRP_MJ_READ);
    return fastTransfer(file, offset, length, wait, key, buffer, io, dev);
}

static BOOLEAN NTAPI fastWrite(PFILE_OBJECT file, PLARGE_INTEGER offset, ULONG length,
                               BOOLEAN wait, ULONG key, PVOID buffer, PIO_STATUS_BLOCK io, PDEVICE_OBJECT dev)
{
    assert(fileMajor == IRP_MJ_WRITE);
    return fastTransfer(file, offset, length, wait, key, buffer, io, dev);
}

static BOOLEAN NTAPI fastControl(PFILE_OBJECT file, BOOLEAN wait, PVOID in, ULONG inSize,
                                 PVOID out, ULONG outSize, ULONG code, PIO_STATUS_BLOCK io, PDEVICE_OBJECT dev)
{
    assert(fileMajor == IRP_MJ_DEVICE_CONTROL && dev == file->DeviceObject && wait);
    assert(in == fileBuffer && inSize == 2 && out == fileBuffer + 2 && outSize == 6 && code == 3);
    assert(*fileReturned == 99);
    ++fileFastCalls;
    io->Status = fileFastStatus;
    io->Information = 6;
    return fileFastHandled;
}

VOID AvsObserveFileWait(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable,
                        PLARGE_INTEGER timeout)
{
    if (!fileWaitTarget || K_ThreadCurrent() != fileWaitThread) return;
    assert(object == fileWaitTarget && !alertable && !timeout);
    if (fileMajor == IRP_MJ_DEVICE_CONTROL)
        assert(reason == Suspended && mode == KernelMode);
    else
        assert(reason == Executive && mode == fileMode);
    ++fileWaits;
}

static VOID completeFile(PVOID context)
{
    PIRP irp = context;
    PIO_STATUS_BLOCK io = irp->UserIosb;
    pendingFileIrp = NULL;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 3;
    IoCompleteRequest(irp, 0);
    /* Give the two status locations distinct values to verify the wait source. */
    if (fileWaitTarget && fileMajor != IRP_MJ_DEVICE_CONTROL) io->Status = STATUS_UNSUCCESSFUL;
    fileWaitTarget = NULL;
}

static NTSTATUS NTAPI dispatchFile(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT file = stack->FileObject;
    assert(file && dev == file->DeviceObject && stack->MajorFunction == fileMajor);
    assert(irp->RequestorMode == fileMode && irp->Tail.Overlay.OriginalFileObject == file);
    assert(!stack->CompletionRoutine);
    assert(AvsReferences == fileRefs + 1 + (fileEvent != NULL));
    if (fileMajor == IRP_MJ_DEVICE_CONTROL) {
        assert(irp->Flags & IRP_SYNCHRONOUS_API);
        assert(irp->UserEvent && !irp->UserEvent->State && *fileReturned == 99);
        assert(stack->Parameters.DeviceIoControl.IoControlCode == 3);
    } else {
        assert(!file->Event.State && irp->UserEvent == fileEvent);
        assert(irp->Overlay.AsynchronousParameters.UserApcContext == &filePort);
        assert(stack->Parameters.Read.Key == 19 && stack->Parameters.Read.Length == fileLength);
        assert(stack->Parameters.Read.ByteOffset.QuadPart == 123 && irp->UserBuffer == fileBuffer);
    }
    ++fileIrpCalls;
    if (filePend) {
        pendingFileIrp = irp;
        if (filePend == 1) {
            fileWaitThread = K_ThreadCurrent();
            fileWaitTarget = fileMajor == IRP_MJ_DEVICE_CONTROL ? irp->UserEvent : &file->Event;
            K_Spawn("file completion", completeFile, irp);
        }
        return STATUS_PENDING;
    }
    completeFile(irp);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static VOID fileTransferPaths(VOID)
{
    typedef NTSTATUS (NTAPI *TRANSFER)(PFILE_OBJECT, PKEVENT, PVOID, PIO_STATUS_BLOCK, PVOID,
                                      ULONG, ULONG, KPROCESSOR_MODE);
    const TRANSFER transfer[] = { KsReadFile, KsWriteFile };
    const NTSTATUS fastResults[] = { STATUS_SUCCESS, STATUS_BUFFER_OVERFLOW, STATUS_END_OF_FILE,
                                     STATUS_NOT_SUPPORTED, STATUS_SUCCESS };
    FAST_IO_DISPATCH table = { .FastIoRead = fastRead, .FastIoWrite = fastWrite,
                               .FastIoDeviceControl = fastControl };
    FILE_OBJECT file = {0};
    KEVENT event;
    IO_STATUS_BLOCK io;
    ULONG returned;
    unsigned initialIrps, i, j;

    beginStarted();
    file.DeviceObject = fdo;
    file.CurrentByteOffset.QuadPart = 123;
    driver->FastIoDispatch = &table;
    driver->MajorFunction[IRP_MJ_READ] = dispatchFile;
    driver->MajorFunction[IRP_MJ_WRITE] = dispatchFile;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = dispatchFile;
    initialIrps = AvsIrps;
    fileRefs = AvsReferences;
    fileLength = sizeof(fileBuffer);

    for (i = 0; i < 2; ++i) {
        fileMajor = i ? IRP_MJ_WRITE : IRP_MJ_READ;
        file.Flags = FO_SYNCHRONOUS_IO;
        file.PrivateCacheMap = &file;
        fileEvent = &event;
        fileMode = UserMode;
        filePreviousMode = UserMode;
        for (j = 0; j < sizeof(fastResults) / sizeof(fastResults[0]); ++j) {
            BOOLEAN accepted = j == 0 || (!i && j < 3);
            KeInitializeEvent(&event, NotificationEvent, TRUE);
            KeInitializeEvent(&file.Event, NotificationEvent, TRUE);
            fileFastCalls = fileIrpCalls = fileProbes = 0;
            fileFastStatus = fastResults[j];
            fileFastHandled = j != 4;
            assert(transfer[i](&file, &event, &filePort, &io, fileBuffer, fileLength, 19, fileMode) ==
                   (accepted ? fastResults[j] : STATUS_INVALID_DEVICE_REQUEST));
            assert(fileFastCalls == 1 && fileIrpCalls == !accepted && fileProbes == 1);
            assert(io.Information == (accepted ? 5U : 3U) && event.State == !accepted);
            assert(AvsReferences == fileRefs && AvsIrps == initialIrps);
        }

        fileProbeStatus = STATUS_ACCESS_VIOLATION;
        KeInitializeEvent(&file.Event, NotificationEvent, TRUE);
        KeInitializeEvent(&event, NotificationEvent, TRUE);
        fileFastCalls = fileIrpCalls = fileProbes = 0;
        assert(transfer[i](&file, &event, &filePort, &io, fileBuffer, fileLength, 19, fileMode) == fileProbeStatus);
        assert(file.Event.State && !event.State && !fileFastCalls && !fileIrpCalls && fileProbes == 1);
        fileProbeStatus = STATUS_SUCCESS;
        fileMode = KernelMode;
        AvsFailIrpAt = 1;
        assert(transfer[i](&file, &event, &filePort, &io, fileBuffer, fileLength, 19, fileMode) == STATUS_INSUFFICIENT_RESOURCES);
        assert(!AvsFailIrpAt && !file.Event.State && !fileFastCalls && !fileIrpCalls && fileProbes == 1);
        assert(AvsReferences == fileRefs && AvsIrps == initialIrps);

        filePreviousMode = KernelMode;
        fileFastStatus = STATUS_SUCCESS;
        fileFastHandled = TRUE;
        KeInitializeEvent(&file.Event, NotificationEvent, TRUE);
        KeInitializeEvent(&event, NotificationEvent, TRUE);
        assert(transfer[i](&file, &event, &filePort, &io, fileBuffer, fileLength, 19, fileMode) == STATUS_SUCCESS);
        assert(fileFastCalls == 1 && !fileIrpCalls && fileProbes == 1);
        fileFastCalls = 0;

        file.PrivateCacheMap = NULL;
        filePreviousMode = KernelMode;
        fileMode = UserMode;
        fileEvent = NULL;
        filePend = 1;
        file.FinalStatus = STATUS_PENDING;
        fileLength = 0;
        assert(transfer[i](&file, NULL, &filePort, &io, fileBuffer, fileLength, 19, fileMode) == STATUS_INVALID_DEVICE_REQUEST);
        assert(!pendingFileIrp && file.Event.State && file.FinalStatus == STATUS_INVALID_DEVICE_REQUEST);
        assert(io.Status == STATUS_UNSUCCESSFUL && fileWaits == i + 1);
        assert(!fileFastCalls && fileIrpCalls == 1 && fileProbes == 1);
        file.Flags = 0;
        filePend = 2;
        fileLength = sizeof(fileBuffer);
        assert(transfer[i](&file, NULL, &filePort, &io, fileBuffer, fileLength, 19, fileMode) == STATUS_PENDING);
        assert(pendingFileIrp && AvsReferences == fileRefs + 1 && AvsIrps == initialIrps + 1);
        completeFile(pendingFileIrp);
        assert(AvsReferences == fileRefs && AvsIrps == initialIrps);
        filePend = 0;
    }

    fileMajor = IRP_MJ_DEVICE_CONTROL;
    fileReturned = &returned;
    for (i = 0; i < 7; ++i) {
        NTSTATUS expected = STATUS_INVALID_DEVICE_REQUEST;
        fileFastCalls = fileIrpCalls = fileProbes = 0;
        fileMode = i < 2 ? UserMode : KernelMode;
        filePreviousMode = i == 2 ? UserMode : KernelMode;
        fileFastHandled = i == 0;
        fileFastStatus = STATUS_NOT_SUPPORTED;
        filePend = i == 5;
        returned = 99;
        if (i == 3) driver->FastIoDispatch = NULL;
        if (i == 4) {
            driver->FastIoDispatch = &table;
            table.FastIoDeviceControl = NULL;
        }
        if (i == 6) {
            AvsFailIrpAt = 1;
            expected = STATUS_INSUFFICIENT_RESOURCES;
        }
        if (i == 0) expected = fileFastStatus;
        assert(KsSynchronousIoControlDevice(&file, fileMode, 3, fileBuffer, 2,
                                            fileBuffer + 2, 6, &returned) == expected);
        assert(returned == (i == 0 ? 6U : (i == 6 ? 99U : 3U)));
        assert(fileFastCalls == (i < 2) && fileIrpCalls == (i != 0 && i != 6) && !fileProbes);
        assert(!pendingFileIrp && !AvsFailIrpAt && AvsReferences == fileRefs && AvsIrps == initialIrps);
    }
    assert(fileWaits == 3);
    driver->FastIoDispatch = NULL;
    end();
    puts("avstream_objects_test: KS file transfer and synchronous IOCTL paths passed");
}

static VOID fileQueryPaths(VOID)
{
    PDRIVER_DISPATCH saved;
    PFAST_IO_DISPATCH savedFastIo;
    FAST_IO_DISPATCH table = { .SizeOfFastIoDispatch = sizeof(table),
                               .FastIoQueryBasicInfo = fastBasic, .FastIoQueryStandardInfo = fastStandard };
    FILE_BASIC_INFORMATION basic = {0};
    FILE_STANDARD_INFORMATION standard = {0};
    FILE_OBJECT file = {0};
    unsigned initialIrps;
    /* FAST_IO_DISPATCH has three callbacks before the query callbacks. */
    _Static_assert(FIELD_OFFSET(FAST_IO_DISPATCH, FastIoQueryBasicInfo) == 4 * sizeof(void *),
                   "Fast I/O basic query slot");
    _Static_assert(FIELD_OFFSET(FAST_IO_DISPATCH, FastIoQueryStandardInfo) == 5 * sizeof(void *),
                   "Fast I/O standard query slot");
    beginStarted();
    file.DeviceObject = fdo;
    saved = driver->MajorFunction[IRP_MJ_QUERY_INFORMATION];
    savedFastIo = driver->FastIoDispatch;
    driver->MajorFunction[IRP_MJ_QUERY_INFORMATION] = queryByIrp;
    driver->FastIoDispatch = &table;
    initialIrps = AvsIrps;
    fastHandlesQuery = TRUE;
    assert(KsQueryInformationFile(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_SUCCESS);
    assert(basic.FileAttributes == 17 && fastQueries == 1 && !irpQueries && AvsIrps == initialIrps);
    assert(KsQueryInformationFile(&file, &standard, sizeof(standard), FileStandardInformation) == STATUS_NOT_SUPPORTED);
    assert(standard.NumberOfLinks == 9 && fastQueries == 2 && !irpQueries && AvsIrps == initialIrps);

    fastHandlesQuery = FALSE;
    assert(KsQueryInformationFile(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_INVALID_DEVICE_REQUEST);
    assert(AvsIrps == initialIrps && fastQueries == 3 && irpQueries == 1);
    assert(KsQueryInformationFile(&file, &basic, sizeof(basic) - 1, FileBasicInformation) == STATUS_INVALID_DEVICE_REQUEST);
    assert(fastQueries == 3 && irpQueries == 2);
    table.SizeOfFastIoDispatch = FIELD_OFFSET(FAST_IO_DISPATCH, FastIoQueryStandardInfo);
    assert(KsQueryInformationFile(&file, &standard, sizeof(standard), FileStandardInformation) == STATUS_INVALID_DEVICE_REQUEST);
    assert(fastQueries == 3 && irpQueries == 3);
    table.FastIoQueryBasicInfo = NULL;
    assert(KsQueryInformationFile(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_INVALID_DEVICE_REQUEST);
    assert(fastQueries == 3 && irpQueries == 4);
    driver->FastIoDispatch = NULL;
    AvsFailIrpAt = 1;
    assert(KsQueryInformationFile(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_INSUFFICIENT_RESOURCES);
    assert(!AvsFailIrpAt);
    assert(KsQueryInformationFile(&file, &basic, 0, FileBasicInformation) == STATUS_INVALID_PARAMETER);
    assert(irpQueries == 4 && AvsIrps == initialIrps);
    driver->MajorFunction[IRP_MJ_QUERY_INFORMATION] = saved;
    driver->FastIoDispatch = savedFastIo;
    end();
    puts("avstream_objects_test: Fast I/O file query eligibility, results and IRP fallback passed");
}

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
    result = 0;
    assert(pinControl->Vtbl->Property(pinControl, &id, sizeof(id), &result, sizeof(result), NULL) == STATUS_SUCCESS);
    assert(result == 0x1721);
    bytes = 99;
    assert(pinControl->Vtbl->Property(pinControl, NULL, sizeof(id), &result, sizeof(result), &bytes) ==
           STATUS_INVALID_PARAMETER && bytes == 0);
    bytes = 99;
    AvsFailIrpAt = 1;
    assert(pinControl->Vtbl->Property(pinControl, &id, sizeof(id), &result, sizeof(result), &bytes) ==
           STATUS_INSUFFICIENT_RESOURCES && bytes == 0 && !AvsFailIrpAt);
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

static unsigned peerQueries;
static NTSTATUS peerStatus;
static ULONG peerBytes;
static KSSTATE peerState;

static NTSTATUS NTAPI nativePeerControl(PDEVICE_OBJECT dev, PIRP irp)
{
    static const GUID connection = { STATIC_KSPROPSETID_Connection };
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    const KSPROPERTY *property = stack->Parameters.DeviceIoControl.Type3InputBuffer;
    assert(stack->FileObject->DeviceObject == dev && !stack->FileObject->FsContext2);
    assert(irp->RequestorMode == KernelMode && stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_PROPERTY);
    assert(stack->Parameters.DeviceIoControl.InputBufferLength == sizeof(*property));
    assert(WkAvsGuid(&property->Set, &connection) && property->Id == KSPROPERTY_CONNECTION_STATE);
    assert(property->Flags == KSPROPERTY_TYPE_GET && stack->Parameters.DeviceIoControl.OutputBufferLength == sizeof(peerState));
    ++peerQueries;
    irp->IoStatus.Status = peerStatus;
    irp->IoStatus.Information = peerBytes;
    if (peerBytes) *(KSSTATE *)irp->UserBuffer = peerState;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return peerStatus;
}

static VOID nativePeerProxy(VOID)
{
    static const GUID unsupported = {0};
    static const GUID control = {0x28f54685, 0x06fd, 0x11d2, {0xb2,0x7a,0,0xa0,0xc9,0x22,0x31,0x96}};
    FILE_OBJECT filter, source, native = {0};
    WCHAR name[128];
    KSPIN_DESCRIPTOR_EX descriptor = pins[0];
    PDRIVER_OBJECT peer;
    PVOID iface = NULL;
    ULONG id, refs;
    KIRQL old;

    beginStarted();
    peer = K_NewDriver();
    peer->MajorFunction[IRP_MJ_DEVICE_CONTROL] = nativePeerControl;
    native.DeviceObject = K_NewPdo(peer);
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    descriptor.PinDescriptor.Communication = KSPIN_COMMUNICATION_SOURCE;
    descriptor.PinDescriptor.DataFlow = KSPIN_DATAFLOW_IN;
    assert(KsFilterCreatePinFactory(filter.FsContext, &descriptor, &id) == STATUS_SUCCESS);
    setupPinTo(&source, &filter, name, id, &native, &range);
    expect(send(IRP_MJ_CREATE, 0, &source), STATUS_SUCCESS, 0);
    assert(KsPinGetConnectedPinDeviceObject(source.FsContext) == native.DeviceObject);
    refs = AvsReferences;
    assert(KsPinGetConnectedPinInterface(source.FsContext, &unsupported, &iface) == STATUS_NOINTERFACE && !iface);
    assert(KsPinGetConnectedFilterInterface(source.FsContext, &control, &iface) == STATUS_NOINTERFACE && !iface);
    KeRaiseIrql(APC_LEVEL, &old);
    assert(KsPinGetConnectedPinInterface(source.FsContext, &control, &iface) == STATUS_NOINTERFACE && !iface);
    KeLowerIrql(old);
    assert(!peerQueries && AvsReferences == refs);
    peerStatus = STATUS_SUCCESS;
    peerBytes = sizeof(peerState);
    peerState = KSSTATE_RUN;
    assert(KsPinGetConnectedPinInterface(source.FsContext, &control, &iface) == STATUS_NOINTERFACE && !iface);
    assert(!peerQueries && AvsReferences == refs);
    expect(send(IRP_MJ_CLOSE, 0, &source), STATUS_SUCCESS, 0);
    setupPinTo(&source, &filter, name, id, &native, &range);
    expect(sendMode(IRP_MJ_CREATE, 0, &source, UserMode), STATUS_ACCESS_DENIED, 0);
    assert(!peerQueries && !source.FsContext);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    K_DestroyDriver(peer);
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
    filters = postStarts;
    request = send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL);
    remover = K_Spawn("device remove", removeOnThread, NULL);
    K_Settle();
    /* The PnP IRP left pending belongs to the minidriver: removal does not
     * wait for it, and KsCompletePendingRequest completes it afterwards. */
    assert(pending == request && !request->Completed && K_Ended(remover) && fdo->Deleted);
    assert(postStarts == filters + 1);
    completePending(STATUS_SUCCESS, 0);
    expect(request, STATUS_SUCCESS, 0);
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

/* Removal's internal pin close also releases the filter file at PASSIVE_LEVEL
 * with no lock held. */
static VOID checkLastReleaseContext(PVOID file)
{
    (void)file;
    assert(KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
}

static VOID closeFilterOnLastRelease(PVOID file)
{
    PIRP close = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(close);

    assert(KeGetCurrentIrql() == PASSIVE_LEVEL && !K_SpinLocksHeld());
    assert(!KsGetFirstChild(((PFILE_OBJECT)file)->FsContext));
    stack->MajorFunction = IRP_MJ_CLOSE;
    stack->FileObject = file;
    assert(K_Send(fdo, close) == STATUS_SUCCESS);
    expect(close, STATUS_SUCCESS, 0);
}

static VOID pinParentFileRefusal(VOID)
{
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    PIRP irp;
    unsigned refs, closed;

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    AvsWatchedObject = &filter;
    AvsWatchedReferences = AvsWatchedReleases = 0;
    refs = AvsReferences;
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    assert(!AvsWatchedReferences && AvsReferences == refs);

    setupPin(&pin, &filter, name);
    pinStatus = STATUS_UNSUCCESSFUL;
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_UNSUCCESSFUL, 0);
    assert(!pin.FsContext && !AvsWatchedReferences && AvsReferences == refs);
    pinStatus = STATUS_SUCCESS;

    closed = pinCloses;
    AvsRefuseWatchedReference = TRUE;
    irp = send(IRP_MJ_CREATE, 0, &pin);
    K_Settle();
    expect(irp, STATUS_OBJECT_TYPE_MISMATCH, 0);
    assert(pinCloses == closed + 1 && !pin.FsContext && !pin.FsContext2);
    assert(!KsGetFirstChild(filter.FsContext) && !AvsWatchedReferences && AvsReferences == refs);
    AvsRefuseWatchedReference = FALSE;
    AvsWatchedObject = NULL;
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static VOID pinParentFileLifetime(BOOLEAN removeDevice)
{
    FILE_OBJECT filter, pin;
    WCHAR name[128];
    UCHAR data[16];
    KSSTREAM_HEADER sample = {.Size = sizeof(sample), .Data = data, .FrameExtent = sizeof(data)};
    PIRP irp;
    unsigned refs, closed, filters;

    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    AvsWatchedObject = &filter;
    AvsWatchedReferences = AvsWatchedReleases = 0;
    refs = AvsReferences;
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    assert(!AvsWatchedReferences && AvsReferences == refs);
    setupPin(&pin, &filter, name);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    assert(AvsWatchedReferences == 1 && !AvsWatchedReleases && AvsReferences == refs + 1);
    if (!removeDevice) {
        setState(&pin, KSSTATE_ACQUIRE);
        irp = streamIo(&pin, FALSE, &sample, sizeof(sample), UserMode);
        assert(!irp->Completed);
        K_CancelIrp(irp);
        K_Settle();
        expect(irp, STATUS_CANCELLED, 0);
    }

    closed = pinCloses;
    filters = filterCloses;
    expect(send(IRP_MJ_CLEANUP, 0, &filter), STATUS_SUCCESS, 0);
    assert(AvsWatchedReferences == 1 && !AvsWatchedReleases && filterCloses == filters);
    pinCloseStatus = STATUS_PENDING;
    if (removeDevice) {
        AvsWatchedLastRelease = checkLastReleaseContext;
        K_Spawn("device remove", removeOnThread, NULL);
        K_Settle();
        irp = NULL;
    } else {
        /* Model the object manager delivering filter CLOSE only at zero. */
        AvsWatchedLastRelease = closeFilterOnLastRelease;
        expect(send(IRP_MJ_CLEANUP, 0, &pin), STATUS_SUCCESS, 0);
        irp = send(IRP_MJ_CLOSE, 0, &pin);
        assert(!irp->Completed);
    }
    assert(pending && pinCloses == closed + 1 && filterCloses == filters);
    assert(AvsWatchedReferences == 1 && !AvsWatchedReleases);
    completePending(STATUS_SUCCESS, 0);
    if (irp) expect(irp, STATUS_SUCCESS, 0);
    assert(filterCloses == filters + 1 && pinClosedAt < filterClosedAt);
    assert(!pin.FsContext && !filter.FsContext);
    assert(AvsWatchedReferences == 1 && AvsWatchedReleases == 1);
    AvsWatchedLastRelease = NULL;
    AvsWatchedObject = NULL;
    end();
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

static PIRP nativeControl(PFILE_OBJECT file, ULONG code)
{
    PIRP read = K_NewIrp();
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(read);
    stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    stack->FileObject = file;
    stack->Parameters.DeviceIoControl.IoControlCode = code;
    return read;
}

static PIRP sendNativeRead(PFILE_OBJECT file)
{
    PIRP read = nativeControl(file, IOCTL_KS_READ_STREAM);
    assert(K_Send(fdo, read) == STATUS_PENDING && !read->Completed);
    return read;
}

static VOID nativeKsBinding(BOOLEAN holdRead, BOOLEAN surprise, BOOLEAN control, BOOLEAN delayed)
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
    startExpect(STATUS_SUCCESS);
    assert(K_InterfacesOn() == 1);

    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    read = nativeControl(&pin, IOCTL_KS_READ_STREAM);
    read->Cancel = TRUE;
    assert(K_Send(fdo, read) == STATUS_CANCELLED && !nativeReadIrp);
    expect(read, STATUS_CANCELLED, 0);

    read = nativeControl(&pin, IOCTL_KS_READ_STREAM);
    K_FailAllocAt = 1;
    assert(K_Send(fdo, read) == STATUS_INSUFFICIENT_RESOURCES && !nativeReadIrp);
    expect(read, STATUS_INSUFFICIENT_RESOURCES, 0);

    read = sendNativeRead(&pin);
    IoSetCancelRoutine(read, NULL);
    K_CancelIrp(read);
    nativeReadIrp = NULL;
    read->IoStatus.Information = 16;
    WkAvsComplete(read, STATUS_SUCCESS);
    expect(read, STATUS_SUCCESS, 16);

    read = sendNativeRead(&pin);
    K_CancelIrp(read);
    expect(read, STATUS_CANCELLED, 0);
    nativeCompletesOnRemove = delayed;
    read = NULL;
    if (holdRead) {
        read = nativeControl(&pin, control ? IOCTL_KS_PROPERTY : IOCTL_KS_READ_STREAM);
        assert(K_Send(fdo, read) == STATUS_PENDING && !read->Completed);
    }
    if (!holdRead) expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    if (surprise) {
        expect(send(IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL, NULL), STATUS_SUCCESS, 0);
        assert(nativeSurprises == 1 && !nativeRemoves && !K_InterfacesOn() && !fdo->Deleted);
        if (read) expect(read, STATUS_DEVICE_REMOVED, 0);
        read = nativeControl(&pin, IOCTL_KS_PROPERTY);
        assert(K_Send(fdo, read) == STATUS_DEVICE_REMOVED);
        expect(read, STATUS_DEVICE_REMOVED, 0);
        read = NULL;
    }
    expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    if (read) expect(read, STATUS_DEVICE_REMOVED, 0);
    assert(nativeSurprises == surprise && nativeRemoves == 1 && fdo->Deleted && !K_InterfacesOn());
    assert(!nativePin && !nativeReadIrp && !nativeFdo->AttachedDevice && !pdo->AttachedDevice);
    IoDeleteDevice(nativeFdo);
    end();
}


static ULONG queryFastCalls, queryIrpCalls;
static BOOLEAN acceptFastQuery;

static BOOLEAN NTAPI heldFastBasic(PFILE_OBJECT file, BOOLEAN wait, FILE_BASIC_INFORMATION *info,
                                   PIO_STATUS_BLOCK status, PDEVICE_OBJECT dev)
{
    assert(file->DeviceObject == dev && wait && AvsReferences == 1);
    ++queryFastCalls;
    status->Status = STATUS_SUCCESS;
    info->FileAttributes = 16;
    return acceptFastQuery;
}

static BOOLEAN NTAPI heldFastStandard(PFILE_OBJECT file, BOOLEAN wait, FILE_STANDARD_INFORMATION *info,
                                      PIO_STATUS_BLOCK status, PDEVICE_OBJECT dev)
{
    assert(file->DeviceObject == dev && wait && AvsReferences == 1);
    ++queryFastCalls;
    status->Status = STATUS_ACCESS_DENIED;
    info->NumberOfLinks = 2;
    return TRUE;
}

static VOID finishFileQuery(PVOID context)
{
    assert(AvsReferences == 1);
    WkAvsComplete(context, STATUS_SUCCESS);
}

static NTSTATUS NTAPI queryInformation(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    assert(stack->FileObject->DeviceObject == dev && AvsReferences == 1);
    ++queryIrpCalls;
    if (stack->Parameters.QueryFile.Length < sizeof(FILE_BASIC_INFORMATION))
        return WkAvsComplete(irp, STATUS_BUFFER_TOO_SMALL);
    assert(stack->Parameters.QueryFile.FileInformationClass == FileBasicInformation);
    ((PFILE_BASIC_INFORMATION)irp->AssociatedIrp.SystemBuffer)->FileAttributes = 32;
    IoMarkIrpPending(irp);
    K_Spawn("query completion", finishFileQuery, irp);
    return STATUS_PENDING;
}

static VOID fileQuery(VOID)
{
    typedef NTSTATUS (NTAPI *QUERY)(PFILE_OBJECT, PVOID, ULONG, FILE_INFORMATION_CLASS);
    QUERY query = (QUERY)WkW120AvsAddress("KsQueryInformationFile");
    FAST_IO_DISPATCH fast = { .SizeOfFastIoDispatch = sizeof(fast),
                              .FastIoQueryBasicInfo = heldFastBasic, .FastIoQueryStandardInfo = heldFastStandard };
    FILE_OBJECT file = {0};
    FILE_BASIC_INFORMATION basic;
    FILE_STANDARD_INFORMATION standard;

    newFixture();
    lowerDriver->FastIoDispatch = &fast;
    lowerDriver->MajorFunction[IRP_MJ_QUERY_INFORMATION] = queryInformation;
    file.DeviceObject = pdo;
    queryFastCalls = queryIrpCalls = 0;
    acceptFastQuery = TRUE;
    assert(query && WkW120AvsAddress("KsCreatePin") && WkW120AvsAddress("KsValidateConnectRequest"));
    assert(WkW120AvsAddress("KsPinDataIntersection") && WkW120AvsAddress("KsPinPropertyHandler"));
    assert(WkW120AvsAddress("KsTopologyPropertyHandler") && !WkW120AvsAddress("ksCreatePin"));
    assert(query(NULL, &basic, sizeof(basic), FileBasicInformation) == STATUS_INVALID_PARAMETER);
    assert(query(&file, NULL, sizeof(basic), FileBasicInformation) == STATUS_INVALID_PARAMETER);
    assert(query(&file, &basic, 0, FileBasicInformation) == STATUS_INVALID_PARAMETER);
    assert(query(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_SUCCESS && basic.FileAttributes == 16);
    assert(query(&file, &standard, sizeof(standard), FileStandardInformation) == STATUS_ACCESS_DENIED);
    assert(queryFastCalls == 2 && !queryIrpCalls && !AvsReferences && !AvsIrps);

    acceptFastQuery = FALSE;
    assert(query(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_SUCCESS && basic.FileAttributes == 32);
    assert(queryFastCalls == 3 && queryIrpCalls == 1 && !AvsReferences && !AvsIrps);
    fast.SizeOfFastIoDispatch = FIELD_OFFSET(FAST_IO_DISPATCH, FastIoQueryBasicInfo);
    assert(query(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_SUCCESS && basic.FileAttributes == 32);
    assert(queryFastCalls == 3 && queryIrpCalls == 2);
    fast.SizeOfFastIoDispatch = sizeof(fast);
    assert(query(&file, &basic, 1, FileBasicInformation) == STATUS_BUFFER_TOO_SMALL);
    assert(queryFastCalls == 3 && queryIrpCalls == 3);
    AvsFailIrpAt = 1;
    assert(query(&file, &basic, sizeof(basic), FileBasicInformation) == STATUS_INSUFFICIENT_RESOURCES);
    assert(queryFastCalls == 4 && queryIrpCalls == 3 && !AvsReferences && !AvsIrps);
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
    {
        PKSSTREAM_POINTER copies[129];
        ULONG i;
        assert(KsStreamPointerClone(leading, NULL, 0, NULL) == STATUS_INVALID_PARAMETER);
        assert(KsStreamPointerClone(NULL, NULL, 0, &clone) == STATUS_INVALID_PARAMETER && !clone);
        assert(KsStreamPointerClone(leading, NULL, MAXULONG, &clone) == STATUS_INSUFFICIENT_RESOURCES && !clone);
        K_FailAllocAt = 1;
        assert(KsStreamPointerClone(leading, NULL, 0, &clone) == STATUS_INSUFFICIENT_RESOURCES && !clone);
        {
            AVS_OBJECT *object = WkAvsObject(live);
            LONG refs = object->Refs;
            object->Refs = 0x7fffffffL;
            assert(KsStreamPointerClone(leading, NULL, 0, &clone) == STATUS_INSUFFICIENT_RESOURCES && !clone);
            assert(object->Refs == 0x7fffffffL);
            object->Refs = refs;
        }
        for (i = 0; i < 129; ++i)
            assert(KsStreamPointerClone(leading, NULL, i ? 0 : 4097, &copies[i]) == STATUS_SUCCESS);
        assert(copies[0]->Context == copies[0] + 1);
        ((PUCHAR)copies[0]->Context)[4096] = 0x72;
        assert(!copies[1]->Context);
        KsStreamPointerUnlock(copies[0], FALSE);
        atFirst = atLast = TRUE;
        assert(!KsStreamPointerGetIrp(copies[0], &atFirst, &atLast) && !atFirst && !atLast);
        assert(KsStreamPointerLock(copies[0]) == STATUS_SUCCESS);
        assert(KsStreamPointerGetIrp(copies[0], &atFirst, &atLast) == irp && atFirst && !atLast);
        for (i = 0; i < 129; ++i) KsStreamPointerDelete(copies[i]);
    }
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
    assert(KsStreamPointerSetStatusCode(NULL, STATUS_SUCCESS) == STATUS_INVALID_PARAMETER);
    assert(KsStreamPointerSetStatusCode(clone, STATUS_PENDING) == STATUS_INVALID_PARAMETER);
    assert(KsStreamPointerSetStatusCode(clone, STATUS_UNSUCCESSFUL) == STATUS_SUCCESS);
    KsStreamPointerUnlock(leading, FALSE);
    later = streamIo(&pin, FALSE, &extra, sizeof(extra), KernelMode);
    K_CancelIrp(irp);
    K_Settle();
    assert(!irp->Completed && K_MdlLive() == 2 && streamCancellations == 1);
    assert(KsStreamPointerSetStatusCode(clone, STATUS_SUCCESS) == STATUS_DEVICE_NOT_READY);
    assert(KsStreamPointerClone(clone, NULL, 0, &trailing) == STATUS_DEVICE_NOT_READY && !trailing);
    assert(KsStreamPointerLock(leading) == STATUS_DEVICE_NOT_READY);
    KsStreamPointerDelete(clone);
    K_Settle();
    expect(irp, STATUS_CANCELLED, 0);
    assert(streamCompletions == 3 && !K_MdlLive());
    assert(KsStreamPointerLock(leading) == STATUS_DEVICE_NOT_READY);
    assert(KsStreamPointerSetStatusCode(leading, STATUS_SUCCESS) == STATUS_DEVICE_NOT_READY);
    leading = KsPinGetLeadingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED);
    assert(leading && KsStreamPointerGetIrp(leading, NULL, NULL) == later);
    KsStreamPointerUnlock(leading, TRUE);
    trailing = KsPinGetTrailingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED);
    assert(trailing && KsStreamPointerGetIrp(trailing, NULL, NULL) == later);
    KsStreamPointerUnlock(trailing, TRUE);
    K_Settle();
    expect(later, STATUS_SUCCESS, sizeof(extra));
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

/* XP SP3 processes a synchronous attempt at PASSIVE_LEVEL in the caller
 * (ks.sys 0x14999): the passes it ran are counted here. */
static ULONG attemptVideoCalls;

static VOID NTAPI attemptVideo(PKSPIN pin)
{
    AVS_VIDEO *video = pin->Context;
    ULONG calls = video->Calls;
    assert(WkAvsMutexOwner(&WkAvsObject(pin)->Processing) != K_ThreadCurrent());
    KsPinAcquireProcessingMutex(pin);
    KsPinReleaseProcessingMutex(pin);
    KsPinAttemptProcessing(pin, FALSE);
    attemptVideoCalls += video->Calls - calls;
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
    attemptVideoCalls = 0;
    setState(&pin, KSSTATE_RUN);
    K_Settle();
    assert(!video.Calls && !attemptVideoCalls);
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
    assert(attemptVideoCalls == 1 && video.Calls == 3);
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
    startExpect(STATUS_SUCCESS);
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
    startExpect(STATUS_SUCCESS);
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
    startExpect(STATUS_SUCCESS);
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
        assert(WkAvsMutexOwner(&WkAvsObject(filter)->Processing) != K_ThreadCurrent());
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
    startExpect(STATUS_SUCCESS);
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
    /* The state callback's synchronous attempt runs in the callback, before
     * the pin is in KSSTATE_RUN, so it finds nothing to do (XP SP3 processes
     * a synchronous PASSIVE_LEVEL attempt in the caller, ks.sys 0x14999). */
    assert(!filterRuns && !read->Completed && !write->Completed);
    KsFilterAttemptProcessing(filter.FsContext, FALSE);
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

static NTSTATUS NTAPI processGroup(PKSFILTER filter, PKSPROCESSPIN_INDEXENTRY index)
{
    PKSPROCESSPIN filled = index[0].Pins[0], empty = index[0].Pins[1];
    (void)filter;
    assert(index[0].Count == 2 && filled->StreamPointer && !empty->StreamPointer);
    assert(!KsProcessPinUpdate(NULL));
    assert(KsProcessPinUpdate(empty) && !empty->StreamPointer);
    assert(KsProcessPinUpdate(filled) && filled->StreamPointer);
    empty->Pin->DeviceState = KSSTATE_STOP;
    assert(!KsProcessPinUpdate(empty));
    empty->Pin->DeviceState = KSSTATE_PAUSE;
    empty->BytesUsed = 1;
    assert(!KsProcessPinUpdate(empty));
    empty->BytesUsed = 0;
    filled->BytesUsed = filled->BytesAvailable;
    assert(!KsProcessPinUpdate(filled) && !filled->StreamPointer);
    assert(!KsProcessPinUpdate(empty));
    return STATUS_SUCCESS;
}

static VOID filterGroupReadiness(VOID)
{
    const KSFILTER_DISPATCH callbacks = {.Process = processGroup};
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    KSFILTER_DESCRIPTOR filterDesc = filterDescriptor;
    const KSFILTER_DESCRIPTOR *list[] = {&filterDesc};
    KSDEVICE_DESCRIPTOR deviceDesc = deviceDescriptor;
    FILE_OBJECT filter, first, second;
    WCHAR names[2][128];
    UCHAR buffer[8] = {0};
    KSSTREAM_HEADER header = {.Size = sizeof(header), .Data = buffer, .FrameExtent = sizeof(buffer)};
    PIRP read;

    desc.Dispatch = NULL;
    desc.Flags = KSPIN_FLAG_SOME_FRAMES_REQUIRED_FOR_PROCESSING | KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
    desc.InstancesPossible = desc.InstancesNecessary = 2;
    filterDesc.Dispatch = &callbacks;
    filterDesc.PinDescriptors = &desc;
    deviceDesc.FilterDescriptors = list;
    beginWithDescriptor(&deviceDesc);
    attach();
    startExpect(STATUS_SUCCESS);
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&first, &filter, names[0]);
    setupPin(&second, &filter, names[1]);
    expect(send(IRP_MJ_CREATE, 0, &first), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CREATE, 0, &second), STATUS_SUCCESS, 0);
    setState(&first, KSSTATE_PAUSE);
    setState(&second, KSSTATE_PAUSE);
    read = streamIo(&first, FALSE, &header, sizeof(header), KernelMode);
    KsFilterAttemptProcessing(filter.FsContext, TRUE);
    K_Settle();
    expect(read, STATUS_SUCCESS, sizeof(header));
    assert(header.DataUsed == sizeof(buffer));
    expect(send(IRP_MJ_CLOSE, 0, &first), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &second), STATUS_SUCCESS, 0);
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
    unsigned refs;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    setupPin(&pin, &filter, path);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_SUCCESS, 0);
    assert(KsPinGetReferenceClockInterface(pin.FsContext, &reference) == STATUS_DEVICE_NOT_READY && !reference);
    relativeFile(&clock, &pin, clockPath, KSSTRING_Clock L"\\", &create, sizeof(create));
    refs = AvsReferences;
    expect(send(IRP_MJ_CREATE, 0, &clock), STATUS_SUCCESS, 0);
    assert(AvsReferences == refs);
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
        unsigned refs;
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
        refs = AvsReferences;
        expect(send(IRP_MJ_CREATE, 0, &alloc), STATUS_SUCCESS, 0);
        assert(AvsReferences == refs);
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

/* racing: the clock's timer has fired and its DPC is queued when the clock closes, and KeRemoveQueueDpc answers
 * TRUE as NT 5 can while another processor takes the DPC to run it; the close waits for that DPC. */
static VOID customClock(BOOLEAN racing)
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
    if (racing) {
        K_AdvanceHold(1000);
        K_RemoveQueueDpcRaces = 1;
    }
    expect(send(IRP_MJ_CLOSE, 0, &clock), STATUS_SUCCESS, 0);
    K_RemoveQueueDpcRaces = 0;
    assert(clockCancels == 1 && clockSets == 3 && !K_Violations);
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
    startExpect(STATUS_SUCCESS);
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
    /* XP SP3 0x2190d / 0x218da: the lower driver is asked before the minidriver. */
    pathIs("QqCcEeFf");
    {
        static const UCHAR queries[] = {IRP_MN_QUERY_STOP_DEVICE, IRP_MN_QUERY_REMOVE_DEVICE};
        static const UCHAR cancels[] = {IRP_MN_CANCEL_STOP_DEVICE, IRP_MN_CANCEL_REMOVE_DEVICE};
        FILE_OBJECT reopened;
        ULONG i;
        for (i = 0; i < sizeof(queries); ++i) {
            failPnp = queries[i];
            expect(send(IRP_MJ_PNP, queries[i], NULL), STATUS_UNSUCCESSFUL, 0);
            /* A refusal below leaves the minidriver unasked and I/O open;
             * PnP then sends the cancel to the whole stack. */
            setupFilter(&reopened, L"GLOBAL");
            expect(send(IRP_MJ_CREATE, 0, &reopened), STATUS_SUCCESS, 0);
            expect(send(IRP_MJ_CLOSE, 0, &reopened), STATUS_SUCCESS, 0);
            failPnp = 0xff;
            expect(send(IRP_MJ_PNP, cancels[i], NULL), STATUS_SUCCESS, 0);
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
        pathIs("QCcQqCcEFfEeFf");
    }

    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    expect(send(IRP_MJ_PNP, IRP_MN_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    expect(irp, STATUS_CANCELLED, 0);
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    startExpect(STATUS_SUCCESS);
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

static unsigned urbCalls, usbStarts;

static NTSTATUS NTAPI urbDone(PDEVICE_OBJECT dev, PIRP irp, PVOID context)
{
    unsigned *completions = context;
    (void)dev;
    (void)irp;
    ++*completions;
    return STATUS_SUCCESS;
}

static NTSTATUS lowerUrb(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    ++urbCalls;
    return WkAvsComplete(irp, STATUS_SUCCESS);
}

/* The shim's reply to an internal control with a URB: the status it completes
 * with, the URB's own status, and how many requests reached the lower driver. */
static VOID submitUrb(PDEVICE_OBJECT lowerDevice, BOOLEAN fullHeader, NTSTATUS expected)
{
    struct _URB_HEADER urb = {0};
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION current = IoGetCurrentIrpStackLocation(irp);
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    CCHAR location = irp->CurrentLocation;
    unsigned completions = 0, lowerCalls = urbCalls;
    NTSTATUS status;

    urb.Length = fullHeader ? sizeof(urb) : FIELD_OFFSET(struct _URB_HEADER, Status);
    next->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    next->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    next->Parameters.Others.Argument1 = &urb;
    IoSetCompletionRoutine(irp, urbDone, &completions, TRUE, TRUE, TRUE);
    status = WkAvsUhciCall(lowerDevice, irp);
    if (status != expected)
        fprintf(stderr, "URB returned %08x, expected %08x\n", (unsigned)status, (unsigned)expected);
    assert(status == expected);
    assert(completions == 1 && IoGetCurrentIrpStackLocation(irp) == current &&
           irp->CurrentLocation == location);
    expect(irp, expected, 0);
    assert(urb.Status == (fullHeader && !NT_SUCCESS(expected) ? (LONG)0xC0007005UL : 0));
    assert(urbCalls == lowerCalls + NT_SUCCESS(expected));
}

static VOID NTAPI removeUsbDevice(PKSDEVICE ks, PIRP irp)
{
    (void)irp;
    submitUrb(ks->NextDeviceObject, TRUE, STATUS_DEVICE_NOT_CONNECTED);
}

static NTSTATUS NTAPI startUsbDevice(PKSDEVICE ks, PIRP irp, PCM_RESOURCE_LIST translated,
                                    PCM_RESOURCE_LIST raw)
{
    (void)ks;
    (void)irp;
    (void)translated;
    (void)raw;
    ++usbStarts;
    return startStatus;
}

static VOID nativeUhciRemoval(VOID)
{
    static const KSDEVICE_DISPATCH dispatch = { .Start = startUsbDevice, .Remove = removeUsbDevice };
    static const KSDEVICE_DESCRIPTOR descriptor = { &dispatch, 0, NULL, KSDEVICE_DESCRIPTOR_VERSION };
    PDEVICE_OBJECT first, second;

    assert(!AvsFailIrpAt);
    beginWithDescriptor(&descriptor);
    lowerDriver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = lowerUrb;
    first = pdo;
    second = K_NewPdo(lowerDriver);
    assert(driver->DriverExtension->AddDevice(driver, first) == STATUS_SUCCESS);
    assert(driver->DriverExtension->AddDevice(driver, second) == STATUS_SUCCESS);
    assert(WkAvsTestUsbRegistrationCount() == 2);

    fdo = first->AttachedDevice;
    usbStarts = 0;
    /* Both PnP removal minors bar START. Seed only the USB guard so this
     * same FDO can exercise failed START and successful START. */
    WkAvsTestMarkUsbRemoving(fdo);
    submitUrb(first, TRUE, STATUS_DEVICE_NOT_CONNECTED);
    startStatus = STATUS_UNSUCCESSFUL;
    startExpect(STATUS_UNSUCCESSFUL);
    assert(usbStarts == 1);
    submitUrb(first, TRUE, STATUS_DEVICE_NOT_CONNECTED);
    startStatus = STATUS_SUCCESS;
    startExpect(STATUS_SUCCESS);
    assert(usbStarts == 2);
    submitUrb(first, TRUE, STATUS_SUCCESS);
    expect(send(IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL, NULL), STATUS_SUCCESS, 0);
    submitUrb(first, TRUE, STATUS_DEVICE_NOT_CONNECTED);
    submitUrb(first, FALSE, STATUS_DEVICE_NOT_CONNECTED);
    submitUrb(second, TRUE, STATUS_SUCCESS);

    startExpect(STATUS_DELETE_PENDING);
    assert(usbStarts == 2);
    submitUrb(first, TRUE, STATUS_DEVICE_NOT_CONNECTED);
    fdo = second->AttachedDevice;
    startExpect(STATUS_SUCCESS);
    assert(usbStarts == 3);
    submitUrb(first, TRUE, STATUS_DEVICE_NOT_CONNECTED);
    submitUrb(second, TRUE, STATUS_SUCCESS);

    fdo = first->AttachedDevice;
    expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    assert(fdo->Deleted && !first->AttachedDevice);
    assert(WkAvsTestUsbRegistrationCount() == 1);
    submitUrb(first, TRUE, STATUS_SUCCESS);
    submitUrb(second, TRUE, STATUS_SUCCESS);
    fdo = second->AttachedDevice;
    pdo = second;
    end();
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
    assert(usbQueries == 8 && !usbReferences && !AvsFailIrpAt);
    AvsFailIrpAt = 0;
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

NTSTATUS NTAPI KsHandleSizedListQuery(PIRP, ULONG, ULONG, const VOID *);

static NTSTATUS sizedQuery(PIRP irp, ULONG *buffer, ULONG length, ULONG count, ULONG size, const VOID *items)
{
    IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.OutputBufferLength = length;
    irp->IoStatus.Information = 0;
    memset(buffer, 0xCC, 8 * sizeof(ULONG));
    return KsHandleSizedListQuery(irp, count, size, items);
}

/* XP SP3's replies by output length: size only, the size as a ULONG, the
 * header alone, the header before a short-buffer refusal, the whole list. */
static VOID sizedListQuery(VOID)
{
    static const ULONG items[3] = {7, 8, 9};
    ULONG buffer[8];
    PIRP irp = IoAllocateIrp(1, FALSE);
    assert(irp);
    IoSetNextIrpStackLocation(irp);
    irp->AssociatedIrp.SystemBuffer = buffer;
    assert(sizedQuery(irp, buffer, 0, 3, sizeof(ULONG), items) == STATUS_BUFFER_OVERFLOW);
    assert(irp->IoStatus.Information == 20 && buffer[0] == 0xCCCCCCCC);
    assert(sizedQuery(irp, buffer, sizeof(ULONG), 3, sizeof(ULONG), items) == STATUS_SUCCESS);
    assert(irp->IoStatus.Information == sizeof(ULONG) && buffer[0] == 20 && buffer[1] == 0xCCCCCCCC);
    assert(sizedQuery(irp, buffer, 6, 3, sizeof(ULONG), items) == STATUS_BUFFER_TOO_SMALL);
    assert(!irp->IoStatus.Information && buffer[0] == 0xCCCCCCCC);
    assert(sizedQuery(irp, buffer, 8, 3, sizeof(ULONG), items) == STATUS_SUCCESS);
    assert(irp->IoStatus.Information == 8 && buffer[0] == 20 && buffer[1] == 3 && buffer[2] == 0xCCCCCCCC);
    assert(sizedQuery(irp, buffer, 12, 3, sizeof(ULONG), items) == STATUS_BUFFER_TOO_SMALL);
    assert(!irp->IoStatus.Information && buffer[0] == 20 && buffer[1] == 3 && buffer[2] == 0xCCCCCCCC);
    assert(sizedQuery(irp, buffer, 20, 3, sizeof(ULONG), items) == STATUS_SUCCESS);
    assert(irp->IoStatus.Information == 20 && buffer[2] == 7 && buffer[4] == 9 && buffer[5] == 0xCCCCCCCC);
    assert(sizedQuery(irp, buffer, sizeof(buffer), 0, sizeof(ULONG), NULL) == STATUS_SUCCESS);
    assert(irp->IoStatus.Information == 8 && buffer[0] == 8 && buffer[1] == 0 && buffer[2] == 0xCCCCCCCC);
    assert(sizedQuery(irp, buffer, sizeof(buffer), 2, 0, NULL) == STATUS_SUCCESS);
    assert(irp->IoStatus.Information == 8 && buffer[0] == 8 && buffer[1] == 2);
    assert(sizedQuery(irp, buffer, sizeof(buffer), 2, sizeof(ULONG), NULL) == STATUS_INVALID_PARAMETER);
    irp->AssociatedIrp.SystemBuffer = NULL;
    IoFreeIrp(irp);
    puts("avstream_objects_test: sized list query replies by output length as XP SP3");
}

/* KsFreeObjectCreateItemsByContext as XP SP3 ks.sys 0x23df5:
 * matches only the context stored in the create item (the KSFILTERFACTORY),
 * NULL matches every item, nothing freed gives STATUS_OBJECT_NAME_NOT_FOUND,
 * and an item whose create is running is freed when that create returns. */
static ULONG factoryCount(VOID)
{
    PVOID f;
    ULONG n = 0;
    for (f = KsGetFirstChild(device); f; f = KsGetNextSibling(f)) ++n;
    return n;
}

static VOID b1FreeByContext(VOID)
{
    PKSFILTERFACTORY a, b, c;
    FILE_OBJECT filter;
    ULONG marker = 0;
    beginStarted();
    assert(factoryCount() == 1);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"b1a", NULL, 0, NULL, NULL, &a) == STATUS_SUCCESS);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"b1b", NULL, 0, NULL, NULL, &b) == STATUS_SUCCESS);
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"b1c", NULL, 0, NULL, NULL, &c) == STATUS_SUCCESS);
    assert(factoryCount() == 4 && K_InterfacesOn() == 8);
    /* refusals: XP faults on a bad header; here it is refused */
    assert(KsFreeObjectCreateItemsByContext(NULL, b) == STATUS_INVALID_PARAMETER);
    assert(KsFreeObjectCreateItemsByContext((KSDEVICE_HEADER)a, b) == STATUS_INVALID_PARAMETER);
    /* the stored create-item context */
    assert(KsFreeObjectCreateItemsByContext(device, b) == STATUS_SUCCESS);
    assert(factoryCount() == 3 && K_InterfacesOn() == 6);
    /* nothing matches: XP's STATUS_OBJECT_NAME_NOT_FOUND */
    assert(KsFreeObjectCreateItemsByContext(device, b) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(KsFreeObjectCreateItemsByContext(device, &marker) == STATUS_OBJECT_NAME_NOT_FOUND);
    /* the factory's public Context is not the create item's context */
    a->Context = &marker;
    assert(KsFreeObjectCreateItemsByContext(device, &marker) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(factoryCount() == 3);
    /* freed during its own create: deferred, still creatable, freed after */
    freeDuringCreate = c;
    setupFilter(&filter, L"b1c");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    assert(!freeDuringCreate);
    assert(freeDuringCreateStatus[0] == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(freeDuringCreateStatus[1] == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(factoryCount() == 2 && K_InterfacesOn() == 4);
    assert(KsFreeObjectCreateItemsByContext(device, c) == STATUS_OBJECT_NAME_NOT_FOUND);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    /* NULL matches every create item, the device descriptor's one too */
    /* XP: the header a minidriver has is the FDO extension's first pointer */
    assert(KsFreeObjectCreateItemsByContext(*(KSDEVICE_HEADER *)fdo->DeviceExtension, NULL) == STATUS_SUCCESS);
    assert(factoryCount() == 0 && !K_InterfacesOn());
    assert(KsFreeObjectCreateItemsByContext(device, NULL) == STATUS_OBJECT_NAME_NOT_FOUND);
    end();
    puts("avstream_objects_test: KsFreeObjectCreateItemsByContext stored context, NULL, deferred and status as XP SP3");
}

/* KsPinAttemptProcessing and KsFilterAttemptProcessing as XP SP3
 * ks.sys 0x14c01 / 0x13abf / 0x14999: a synchronous attempt at
 * PASSIVE_LEVEL processes in the caller; an asynchronous one, or one above
 * PASSIVE_LEVEL, is queued. */
static VOID b1AttemptProcessing(VOID)
{
    const KSPIN_DISPATCH callbacks = {.Process = WkAvsVideoProcess};
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR path[128];
    AVS_VIDEO video = {0};
    UCHAR samples[4][AVS_VIDEO_BYTES];
    KSSTREAM_HEADER header[4];
    PIRP read[4];
    PKSPIN live;
    KIRQL old;
    ULONG i, calls;
    desc.Dispatch = &callbacks;
    desc.Flags = KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, path, &desc);
    live = pin.FsContext;
    live->Context = &video;
    setState(&pin, KSSTATE_PAUSE);
    K_Settle();
    for (i = 0; i < 4; ++i) {
        memset(&header[i], 0, sizeof(header[i]));
        header[i].Size = sizeof(header[i]);
        header[i].Data = samples[i];
        header[i].FrameExtent = sizeof(samples[i]);
    }
    /* synchronous at PASSIVE_LEVEL: in the caller, before any worker */
    read[0] = streamIo(&pin, FALSE, &header[0], sizeof(header[0]), KernelMode);
    calls = video.Calls;
    KsPinAttemptProcessing(live, FALSE);
    assert(video.Calls > calls);
    K_Settle();
    /* asynchronous: queued */
    read[1] = streamIo(&pin, FALSE, &header[1], sizeof(header[1]), KernelMode);
    calls = video.Calls;
    KsPinAttemptProcessing(live, TRUE);
    assert(video.Calls == calls);
    K_Settle();
    assert(video.Calls > calls);
    /* synchronous above PASSIVE_LEVEL on a passive-only pin: queued */
    read[2] = streamIo(&pin, FALSE, &header[2], sizeof(header[2]), KernelMode);
    calls = video.Calls;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KsPinAttemptProcessing(live, FALSE);
    KeLowerIrql(old);
    assert(video.Calls == calls);
    K_Settle();
    assert(video.Calls > calls);
    /* the caller holds processing but not control: XP takes its own hold
     * again and processes in the caller; control is tried and free */
    read[3] = streamIo(&pin, FALSE, &header[3], sizeof(header[3]), KernelMode);
    calls = video.Calls;
    KsPinAcquireProcessingMutex(live);
    KsPinAttemptProcessing(live, FALSE);
    assert(video.Calls > calls);
    KsPinReleaseProcessingMutex(live);
    K_Settle();
    for (i = 0; i < 4; ++i) expect(read[i], STATUS_SUCCESS, sizeof(header[i]));
    /* refusals: a NULL or wrong object does nothing */
    KsPinAttemptProcessing(NULL, FALSE);
    KsPinAttemptProcessing((PKSPIN)filter.FsContext, FALSE);
    KsFilterAttemptProcessing(NULL, FALSE);
    KsFilterAttemptProcessing((PKSFILTER)live, FALSE);
    setState(&pin, KSSTATE_STOP);
    K_Settle();
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
    puts("avstream_objects_test: KsPinAttemptProcessing synchronous in the caller, queued otherwise, as XP SP3");
}

/* PnP IRPs a minidriver leaves pending, as XP SP3 ks.sys
 * 0x1dd6a / 0x1e2a5 (Start), 0x2190d / 0x218da (QueryStop, QueryRemove),
 * 0x26871 (device QueryPower) and 0x12efb (KsCompletePendingRequest). */
static NTSTATUS b2Answer;
static char b2Log[32];
static unsigned b2Length;
static PIRP b2Held;

static VOID b2Step(char step)
{
    assert(b2Length < sizeof(b2Log) - 1);
    b2Log[b2Length++] = step;
    b2Log[b2Length] = 0;
}

static VOID b2Is(const char *expected)
{
    if (strcmp(b2Log, expected)) fprintf(stderr, "PnP callback log %s expected %s\n", b2Log, expected);
    assert(!strcmp(b2Log, expected));
    b2Length = 0;
    b2Log[0] = 0;
}

static NTSTATUS b2Lower(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    if (s->MajorFunction == IRP_MJ_PNP && (s->MinorFunction == IRP_MN_QUERY_STOP_DEVICE ||
        s->MinorFunction == IRP_MN_QUERY_REMOVE_DEVICE)) assert(irp->IoStatus.Information == 0);
    b2Step(s->MajorFunction == IRP_MJ_PNP ? 'L' : 'P');
    return lower(dev, irp);
}

static NTSTATUS b2Keep(PIRP irp, char step)
{
    b2Step(step);
    if (b2Answer == STATUS_PENDING) {
        assert(!b2Held);
        b2Held = irp;
        IoMarkIrpPending(irp);
    }
    return b2Answer;
}

static NTSTATUS NTAPI b2Start(PKSDEVICE d, PIRP irp, PCM_RESOURCE_LIST t, PCM_RESOURCE_LIST u)
{
    (void)t; (void)u;
    assertDeviceMutex(d);
    assert(IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_START_DEVICE);
    return b2Keep(irp, 's');
}

static NTSTATUS NTAPI b2QueryStop(PKSDEVICE d, PIRP irp)
{
    assertDeviceMutex(d);
    assert(!WkAvsDeviceReady(WkAvsObject(d)));
    return b2Keep(irp, 'q');
}

static NTSTATUS NTAPI b2QueryRemove(PKSDEVICE d, PIRP irp)
{
    assertDeviceMutex(d);
    assert(!WkAvsDeviceReady(WkAvsObject(d)));
    return b2Keep(irp, 'r');
}

static VOID NTAPI b2CancelStop(PKSDEVICE d, PIRP irp)
{
    (void)d; (void)irp;
    b2Step('c');
}

static VOID NTAPI b2CancelRemove(PKSDEVICE d, PIRP irp)
{
    (void)d; (void)irp;
    b2Step('f');
}

static NTSTATUS NTAPI b2QueryPower(PKSDEVICE d, PIRP irp, DEVICE_POWER_STATE next, DEVICE_POWER_STATE old,
                                    SYSTEM_POWER_STATE system, SYSTEM_POWER_STATE previous, POWER_ACTION action)
{
    (void)d; (void)irp; (void)next; (void)old; (void)system; (void)previous; (void)action;
    b2Step('w');
    return b2Answer;
}

static VOID b2Finish(NTSTATUS status)
{
    PIRP irp = b2Held;
    assert(irp);
    b2Held = NULL;
    irp->IoStatus.Status = status;
    KsCompletePendingRequest(irp);
    K_Settle();
}

static VOID b2PendingPnp(BOOLEAN withPostStart)
{
    const KSDEVICE_DISPATCH callbacks = {
        .Add = add, .Start = b2Start, .PostStart = withPostStart ? postStart : NULL,
        .QueryStop = b2QueryStop, .CancelStop = b2CancelStop,
        .QueryRemove = b2QueryRemove, .CancelRemove = b2CancelRemove, .QueryPower = b2QueryPower
    };
    KSDEVICE_DESCRIPTOR descriptor = deviceDescriptor;
    FILE_OBJECT filter;
    PIRP irp;
    unsigned posts = postStarts;
    descriptor.Dispatch = &callbacks;
    beginWithDescriptor(&descriptor);
    lowerDriver->MajorFunction[IRP_MJ_PNP] = b2Lower;
    lowerDriver->MajorFunction[IRP_MJ_POWER] = b2Lower;
    attach();
    b2Length = 0;
    b2Log[0] = 0;
    b2Held = NULL;

    /* Start left pending: the lower stack first, then Start with the PnP IRP
     * itself; the device starts (after PostStart, if any) before the
     * minidriver completes the IRP. */
    b2Answer = STATUS_PENDING;
    irp = send(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL);
    b2Is("Ls");
    assert(irp == b2Held && !irp->Completed && irp->MarkedPending);
    /* without PostStart the device starts in the dispatch; with it, later */
    assert(withPostStart ? !device->Started && !K_InterfacesOn() : device->Started && K_InterfacesOn() == 2);
    K_Settle();
    assert(device->Started && K_InterfacesOn() == 2 && postStarts == posts + (withPostStart ? 1 : 0));
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    assert(!irp->Completed);
    b2Finish(STATUS_SUCCESS);
    expect(irp, STATUS_SUCCESS, 0);

    /* QueryStop left pending: I/O is held, the PnP IRP carries the
     * minidriver's later answer, completed once; the cancel PnP then sends
     * rolls the query back. */
    irp = send(IRP_MJ_PNP, IRP_MN_QUERY_STOP_DEVICE, NULL);
    b2Is("Lq");
    assert(irp == b2Held && !irp->Completed && irp->MarkedPending);
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_DEVICE_NOT_READY, 0);
    b2Finish(STATUS_UNSUCCESSFUL);
    expect(irp, STATUS_UNSUCCESSFUL, 0);
    b2Answer = STATUS_SUCCESS;
    expect(send(IRP_MJ_PNP, IRP_MN_CANCEL_STOP_DEVICE, NULL), STATUS_SUCCESS, 0);
    b2Is("Lc");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);

    /* QueryRemove left pending and granted later */
    b2Answer = STATUS_PENDING;
    irp = send(IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, NULL);
    b2Is("Lr");
    assert(irp == b2Held && !irp->Completed);
    b2Finish(STATUS_SUCCESS);
    expect(irp, STATUS_SUCCESS, 0);
    b2Answer = STATUS_SUCCESS;
    expect(send(IRP_MJ_PNP, IRP_MN_CANCEL_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    b2Is("Lf");

    /* A refused query is answered at once; the minidriver's status is the
     * IRP's, and I/O stays held until the cancel. */
    b2Answer = STATUS_UNSUCCESSFUL;
    expect(send(IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE, NULL), STATUS_UNSUCCESSFUL, 0);
    b2Is("Lr");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_DEVICE_NOT_READY, 0);
    b2Answer = STATUS_SUCCESS;
    expect(send(IRP_MJ_PNP, IRP_MN_CANCEL_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
    b2Is("Lf");

    /* Device QueryPower answered STATUS_PENDING passes down as a success */
    b2Answer = STATUS_PENDING;
    sendPower(IRP_MN_QUERY_POWER, PowerDeviceD3);
    b2Is("wP");
    assert(!b2Held);
    b2Answer = STATUS_SUCCESS;
    end();
    if (withPostStart) puts("avstream_objects_test: pending Start, QueryStop, QueryRemove and QueryPower as XP SP3");
}

/* The try of XP SP3 ks.sys 0x14a51 / 0x14a7d and the rerun on
 * release 0x1438e: a dispatch-level pin attempted synchronously at
 * DISPATCH_LEVEL processes in the caller when the processing mutex is free;
 * a held one (the caller's own hold included) is left to its releaser,
 * which processes in its own context. Control, which XP does not take, is
 * tried too; when busy the work item runs the processing. */
static VOID b2AttemptTry(VOID)
{
    const KSPIN_DISPATCH callbacks = {.Process = WkAvsVideoProcess};
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR path[128];
    AVS_VIDEO video = {0};
    UCHAR samples[3][AVS_VIDEO_BYTES];
    KSSTREAM_HEADER header[3];
    PIRP read[3];
    PKSPIN live;
    KIRQL old;
    ULONG i, calls;
    desc.Dispatch = &callbacks;
    desc.Flags = KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING | KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, path, &desc);
    live = pin.FsContext;
    live->Context = &video;
    setState(&pin, KSSTATE_PAUSE);
    K_Settle();
    for (i = 0; i < 3; ++i) {
        memset(&header[i], 0, sizeof(header[i]));
        header[i].Size = sizeof(header[i]);
        header[i].Data = samples[i];
        header[i].FrameExtent = sizeof(samples[i]);
    }
    /* free mutex at DISPATCH_LEVEL: processed before the call returns */
    read[0] = streamIo(&pin, FALSE, &header[0], sizeof(header[0]), KernelMode);
    calls = video.Calls;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KsPinAttemptProcessing(live, FALSE);
    assert(video.Calls > calls);
    KeLowerIrql(old);
    K_Settle();
    /* held processing mutex: not run; the release runs it in the releaser */
    read[1] = streamIo(&pin, FALSE, &header[1], sizeof(header[1]), KernelMode);
    calls = video.Calls;
    KsPinAcquireProcessingMutex(live);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KsPinAttemptProcessing(live, FALSE);
    KeLowerIrql(old);
    K_Settle();
    assert(video.Calls == calls);
    KsPinReleaseProcessingMutex(live);
    assert(video.Calls > calls);
    K_Settle();
    /* busy control: the work item runs it once control is free */
    read[2] = streamIo(&pin, FALSE, &header[2], sizeof(header[2]), KernelMode);
    calls = video.Calls;
    KsAcquireControl(live);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KsPinAttemptProcessing(live, FALSE);
    KeLowerIrql(old);
    assert(video.Calls == calls);
    KsReleaseControl(live);
    K_Settle();
    assert(video.Calls > calls);
    for (i = 0; i < 3; ++i) expect(read[i], STATUS_SUCCESS, sizeof(header[i]));
    setState(&pin, KSSTATE_STOP);
    K_Settle();
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
    puts("avstream_objects_test: dispatch-level attempt tries the processing mutex, rerun on release, as XP SP3");
}

/* Processing passes as XP SP3 ks.sys 0x14ac4 (pin) and 0x13fcf (filter):
 * after STATUS_PENDING another pass runs whenever a trigger came in during
 * the pass, however many in a row; after success the next pass runs at once
 * while the pin is ready (frames or not, no progress needed); a pin with
 * KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING processes with no frame
 * (0x2c96b: its queue gives the gate no frame input). */
static ULONG b3Calls, b3Triggers;
static NTSTATUS b3Status[8];
static BOOLEAN b3Consume;

static NTSTATUS NTAPI b3Process(PKSPIN pin)
{
    ULONG n = b3Calls++;
    if (b3Consume) {
        /* once: the video callback takes the frame; then pending */
        b3Consume = FALSE;
        return WkAvsVideoProcess(pin);
    }
    if (n < b3Triggers) KsPinAttemptProcessing(pin, FALSE);
    return n < 8 ? b3Status[n] : STATUS_PENDING;
}

static VOID b3Script(ULONG triggers, NTSTATUS first)
{
    ULONG i;
    b3Calls = 0;
    b3Triggers = triggers;
    for (i = 0; i < 8; ++i) b3Status[i] = STATUS_PENDING;
    b3Status[0] = first;
}

static VOID b3ProcessLoop(BOOLEAN framesNotRequired)
{
    const KSPIN_DISPATCH callbacks = {.Process = b3Process};
    KSPIN_DESCRIPTOR_EX desc = pins[0];
    FILE_OBJECT filter, pin;
    WCHAR path[128];
    AVS_VIDEO video = {0};
    UCHAR samples[AVS_VIDEO_BYTES];
    KSSTREAM_HEADER header;
    PIRP read;
    PKSPIN live;
    desc.Dispatch = &callbacks;
    desc.Flags = KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING |
                 (framesNotRequired ? KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING : 0);
    b3Consume = FALSE;
    beginStarted();
    setupFilter(&filter, L"GLOBAL");
    expect(send(IRP_MJ_CREATE, 0, &filter), STATUS_SUCCESS, 0);
    openEditedPin(&filter, &pin, path, &desc);
    live = pin.FsContext;
    live->Context = &video;
    setState(&pin, KSSTATE_PAUSE);
    K_Settle();
    if (framesNotRequired) {
        /* no frame queued: XP calls Process anyway */
        b3Script(0, STATUS_PENDING);
        KsPinAttemptProcessing(live, FALSE);
        K_Settle();
        assert(b3Calls == 1);
        b3Script(2, STATUS_PENDING);
        KsPinAttemptProcessing(live, FALSE);
        K_Settle();
        assert(b3Calls == 3);
    }
    memset(&header, 0, sizeof(header));
    header.Size = sizeof(header);
    header.Data = samples;
    header.FrameExtent = sizeof(samples);
    read = streamIo(&pin, FALSE, &header, sizeof(header), KernelMode);
    K_Settle();
    /* pending passes, each with a trigger during it: rerun every time */
    b3Script(3, STATUS_PENDING);
    KsPinAttemptProcessing(live, FALSE);
    K_Settle();
    assert(b3Calls == 4);
    /* success with the frame left queued: the next pass runs at once */
    b3Script(0, STATUS_SUCCESS);
    KsPinAttemptProcessing(live, FALSE);
    K_Settle();
    assert(b3Calls == 2);
    /* failure: like pending, no trigger, no rerun */
    b3Script(0, STATUS_UNSUCCESSFUL);
    KsPinAttemptProcessing(live, FALSE);
    K_Settle();
    assert(b3Calls == 1);
    b3Consume = TRUE;
    KsPinAttemptProcessing(live, FALSE);
    K_Settle();
    b3Consume = FALSE;
    expect(read, STATUS_SUCCESS, sizeof(header));
    b3Script(0, STATUS_PENDING);
    setState(&pin, KSSTATE_STOP);
    K_Settle();
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
    puts(framesNotRequired ?
         "avstream_objects_test: pin without frames processes with FRAMES_NOT_REQUIRED_FOR_PROCESSING as XP SP3" :
         "avstream_objects_test: processing passes rerun per trigger and after success as XP SP3");
}

/* KsCreateFilterFactory's descriptor on Windows 95 and 98 (no subject
 * context, no SeAccessCheck): XP SP3 0x1a0cf / 0x20bbb checks a user-mode
 * create of a named item with SeAccessCheck; here against the 9x caller,
 * an interactive local administrator with no privilege enabled. */
typedef struct { UCHAR Revision, Sbz1; USHORT Control; PVOID Owner, Group, Sacl, Dacl; } B3_SD;
typedef struct { UCHAR Revision, Sbz1; USHORT Control; ULONG Owner, Group, Sacl, Dacl; } B3_SD_REL;
static const UCHAR b3Everyone[] = {1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};
static const UCHAR b3System[] = {1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0};
static const UCHAR b3Admins[] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0};
static const UCHAR b3Guests[] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x22, 2, 0, 0};

static UCHAR b3Acl[256];

static VOID b3AclStart(VOID)
{
    memset(b3Acl, 0, sizeof(b3Acl));
    b3Acl[0] = 2;
    b3Acl[2] = 8;
}

static VOID b3Ace(UCHAR type, UCHAR flags, ACCESS_MASK mask, const UCHAR *sid, ULONG sidBytes)
{
    USHORT size = *(USHORT *)(b3Acl + 2), aceSize = (USHORT)(8 + sidBytes);
    UCHAR *ace = b3Acl + size;
    assert(size + aceSize <= sizeof(b3Acl));
    ace[0] = type;
    ace[1] = flags;
    memcpy(ace + 2, &aceSize, 2);
    memcpy(ace + 4, &mask, 4);
    memcpy(ace + 8, sid, sidBytes);
    size = (USHORT)(size + aceSize);
    memcpy(b3Acl + 2, &size, 2);
    ++*(USHORT *)(b3Acl + 4);
}

static NTSTATUS b3Check(B3_SD *sd, ACCESS_MASK desired, ACCESS_MASK *granted)
{
    return WkAvsCheck9xAccess(sd, desired, granted);
}

#ifndef GENERIC_READ
#define GENERIC_READ 0x80000000UL
#endif
#ifndef GENERIC_WRITE
#define GENERIC_WRITE 0x40000000UL
#endif
#ifndef GENERIC_ALL
#define GENERIC_ALL 0x10000000UL
#endif
#ifndef MAXIMUM_ALLOWED
#define MAXIMUM_ALLOWED 0x02000000UL
#endif
#ifndef ACCESS_SYSTEM_SECURITY
#define ACCESS_SYSTEM_SECURITY 0x01000000UL
#endif
#ifndef READ_CONTROL
#define READ_CONTROL 0x00020000UL
#endif
#ifndef WRITE_DAC
#define WRITE_DAC 0x00040000UL
#endif
#ifndef FILE_WRITE_DATA
#define FILE_WRITE_DATA 0x0002UL
#endif
#define B3_FILE_READ 0x00120089UL
#define B3_FILE_WRITE 0x00120116UL
#define B3_FILE_ALL 0x001F01FFUL

static NTSTATUS b3Create(PFILE_OBJECT file, PCWSTR name, KPROCESSOR_MODE mode, IO_SECURITY_CONTEXT *security)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION st = IoGetNextIrpStackLocation(irp);
    NTSTATUS status;
    setupFilter(file, name);
    st->MajorFunction = IRP_MJ_CREATE;
    st->FileObject = file;
    st->Parameters.Create.SecurityContext = security;
    irp->RequestorMode = mode;
    status = K_Send(fdo, irp);
    assert(irp->Completed == 1 && irp->IoStatus.Status == status);
    K_FreeIrp(irp);
    return status;
}

static VOID b3FactoryAccess(VOID)
{
    B3_SD sd = {1, 0, 0x0004, NULL, NULL, NULL, b3Acl};
    B3_SD *owned;
    UCHAR relative[sizeof(B3_SD_REL) + sizeof(b3Acl)];
    B3_SD_REL *rel = (B3_SD_REL *)relative;
    IO_SECURITY_CONTEXT security = {0};
    PKSFILTERFACTORY factory;
    FILE_OBJECT filter;
    ACCESS_MASK granted;
    /* no DACL: everything asked */
    sd.Control = 0;
    assert(b3Check(&sd, GENERIC_READ | GENERIC_WRITE, &granted) == STATUS_SUCCESS && granted == (B3_FILE_READ | B3_FILE_WRITE));
    sd.Control = 0x0004;
    sd.Dacl = NULL;
    assert(b3Check(&sd, MAXIMUM_ALLOWED, &granted) == STATUS_SUCCESS && granted == B3_FILE_ALL);
    sd.Dacl = b3Acl;
    /* empty DACL: nothing, except the owner's READ_CONTROL / WRITE_DAC */
    b3AclStart();
    assert(b3Check(&sd, GENERIC_READ, &granted) == STATUS_ACCESS_DENIED && !granted);
    sd.Owner = (PVOID)b3Admins;
    assert(b3Check(&sd, READ_CONTROL | WRITE_DAC, &granted) == STATUS_SUCCESS);
    sd.Owner = (PVOID)b3System;
    assert(b3Check(&sd, READ_CONTROL, &granted) == STATUS_ACCESS_DENIED);
    sd.Owner = NULL;
    /* Everyone read: read granted, write not */
    b3Ace(0, 0, B3_FILE_READ, b3Everyone, sizeof(b3Everyone));
    assert(b3Check(&sd, GENERIC_READ, &granted) == STATUS_SUCCESS && granted == B3_FILE_READ);
    assert(b3Check(&sd, GENERIC_READ | GENERIC_WRITE, &granted) == STATUS_ACCESS_DENIED);
    assert(b3Check(&sd, MAXIMUM_ALLOWED, &granted) == STATUS_SUCCESS && granted == B3_FILE_READ);
    b3Ace(0, 0, ACCESS_SYSTEM_SECURITY, b3Everyone, sizeof(b3Everyone));
    assert(b3Check(&sd, MAXIMUM_ALLOWED, &granted) == STATUS_SUCCESS && granted == B3_FILE_READ);
    /* SYSTEM only: an XP program is not SYSTEM; Guests: not a member */
    b3AclStart();
    b3Ace(0, 0, B3_FILE_ALL, b3System, sizeof(b3System));
    b3Ace(0, 0, B3_FILE_ALL, b3Guests, sizeof(b3Guests));
    assert(b3Check(&sd, GENERIC_READ, &granted) == STATUS_ACCESS_DENIED);
    assert(b3Check(&sd, MAXIMUM_ALLOWED, &granted) == STATUS_ACCESS_DENIED);
    /* Administrators: all */
    b3Ace(0, 0, B3_FILE_ALL, b3Admins, sizeof(b3Admins));
    assert(b3Check(&sd, GENERIC_ALL, &granted) == STATUS_SUCCESS && granted == B3_FILE_ALL);
    /* a deny first wins over a later allow; after it, it does not */
    b3AclStart();
    b3Ace(1, 0, FILE_WRITE_DATA, b3Everyone, sizeof(b3Everyone));
    b3Ace(0, 0, B3_FILE_ALL, b3Admins, sizeof(b3Admins));
    assert(b3Check(&sd, GENERIC_WRITE, &granted) == STATUS_ACCESS_DENIED);
    assert(b3Check(&sd, GENERIC_READ, &granted) == STATUS_SUCCESS);
    assert(b3Check(&sd, MAXIMUM_ALLOWED, &granted) == STATUS_SUCCESS && granted == (B3_FILE_ALL & ~FILE_WRITE_DATA));
    b3AclStart();
    b3Ace(0, 0, B3_FILE_ALL, b3Admins, sizeof(b3Admins));
    b3Ace(1, 0, FILE_WRITE_DATA, b3Everyone, sizeof(b3Everyone));
    assert(b3Check(&sd, GENERIC_WRITE, &granted) == STATUS_SUCCESS);
    /* inherit-only skipped; ACE generic bits not mapped */
    b3AclStart();
    b3Ace(0, 0x08, B3_FILE_ALL, b3Everyone, sizeof(b3Everyone));
    b3Ace(0, 0, GENERIC_ALL, b3Everyone, sizeof(b3Everyone));
    assert(b3Check(&sd, GENERIC_READ, &granted) == STATUS_ACCESS_DENIED);
    /* ACCESS_SYSTEM_SECURITY: privilege not held */
    assert(b3Check(&sd, ACCESS_SYSTEM_SECURITY, &granted) == (NTSTATUS)0xC0000061L);
    /* self-relative descriptor */
    b3AclStart();
    b3Ace(0, 0, B3_FILE_READ, b3Everyone, sizeof(b3Everyone));
    memset(relative, 0, sizeof(relative));
    rel->Revision = 1;
    rel->Control = 0x8004;
    rel->Dacl = sizeof(*rel);
    memcpy(relative + sizeof(*rel), b3Acl, sizeof(b3Acl));
    assert(WkAvsCheck9xAccess(relative, GENERIC_READ, &granted) == STATUS_SUCCESS && granted == B3_FILE_READ);
    assert(WkAvsCheck9xAccess(relative, GENERIC_WRITE, &granted) == STATUS_ACCESS_DENIED);
    /* a DACL offset into the header is refused, not taken as no DACL;
     * a DACL past 64 KB is read */
    rel->Dacl = 8;
    assert(WkAvsCheck9xAccess(relative, GENERIC_READ, &granted) == STATUS_ACCESS_DENIED);
    {
        UCHAR *far = ExAllocatePool(NonPagedPool, 0x10000 + sizeof(*rel) + sizeof(b3Acl));
        B3_SD_REL *farRel = (B3_SD_REL *)far;
        assert(far);
        memset(far, 0, 0x10000 + sizeof(*rel));
        farRel->Revision = 1;
        farRel->Control = 0x8004;
        farRel->Dacl = 0x10000 + sizeof(*rel);
        memcpy(far + farRel->Dacl, b3Acl, sizeof(b3Acl));
        assert(WkAvsCheck9xAccess(far, GENERIC_WRITE, &granted) == STATUS_ACCESS_DENIED);
        assert(WkAvsCheck9xAccess(far, GENERIC_READ, &granted) == STATUS_SUCCESS);
        ExFreePool(far);
    }
    rel->Dacl = sizeof(*rel);
    /* a truncated ACL is refused */
    *(USHORT *)(relative + sizeof(*rel) + 2) = 12;
    assert(WkAvsCheck9xAccess(relative, GENERIC_READ, &granted) == STATUS_ACCESS_DENIED);

    /* through the create: Everyone read */
    beginStarted();
    /* the factory owns the descriptor: pool, freed with it */
    owned = ExAllocatePool(NonPagedPool, sizeof(*owned));
    assert(owned);
    *owned = sd;
    assert(KsCreateFilterFactory(fdo, &filterDescriptor, L"b3s", owned, 0, NULL, NULL, &factory) == STATUS_SUCCESS);
    security.DesiredAccess = GENERIC_READ;
    assert(b3Create(&filter, L"b3s", UserMode, &security) == STATUS_SUCCESS);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    security.DesiredAccess = GENERIC_READ | GENERIC_WRITE;
    assert(b3Create(&filter, L"b3s", UserMode, &security) == STATUS_ACCESS_DENIED);
    assert(b3Create(&filter, L"b3s", UserMode, NULL) == STATUS_ACCESS_DENIED);
    assert(b3Create(&filter, L"b3s", KernelMode, &security) == STATUS_SUCCESS);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
    puts("avstream_objects_test: factory security descriptor against the 9x caller as XP SP3 SeAccessCheck");
}

/* NT 3.1 stops the system on any wait for a level-zero mutex, and on a
 * wait for a mutex not above every one the thread holds. There the
 * AVStream locks are owned events that the owner may take again. */
static VOID nt31Locks(VOID)
{
    AVS_MUTEX m;
    WkAvsTestEventMutex = TRUE;
    K_RejectLevelZeroMutex = 1;
    begin();
    WkAvsInitializeMutex(&m);
    assert(m.Event && m.Available.State && !WkAvsMutexOwner(&m));
    WkAvsLock(&m);
    WkAvsLock(&m);
    assert(WkAvsMutexOwner(&m) == K_ThreadCurrent() && m.Depth == 2 && !m.Available.State);
    WkAvsUnlock(&m);
    assert(WkAvsMutexOwner(&m) == K_ThreadCurrent() && !m.Available.State);
    WkAvsUnlock(&m);
    assert(!WkAvsMutexOwner(&m) && m.Available.State);
    end();
    AvsCacheWrites = 0;
    lifecycle();
    pinBagClose(FALSE);
    filterStreaming();
    closeDuringPnp(IRP_MN_REMOVE_DEVICE, FALSE);
    b1FreeByContext();
    b1AttemptProcessing();
    b2PendingPnp(TRUE);
    b2AttemptTry();
    b3ProcessLoop(FALSE);
    b3ProcessLoop(TRUE);
    K_RejectLevelZeroMutex = 0;
    WkAvsTestEventMutex = FALSE;
    puts("avstream_objects_test: NT 3.1 owned-event locks with no level-zero mutex wait passed");
}

#include "../kernel/wkavs9x.h"

/* The 98 family's user mapper (record 0050, section 4), as WKW120.VXD hands
 * it over: here the alias is the address itself, every lock and unlock
 * counted, a lock refused on request. */
static int mapLocks, mapUnlocks, mapLive, mapRefuse, mapWrites;
static void *mapLastAlias;
static const ULONG_PTR privateConnectAddress = 0x10000;
static const ULONG_PTR sharedConnectAddress = 0xc0100000UL;
static const UCHAR *connectSource;
static ULONG connectSourceBytes;
static unsigned directConnectReads;
static unsigned long mapLastBytes;
static void *WK_CDECL fakeLockUser(void *address, unsigned long bytes, int write)
{
    ULONG_PTR offset = (ULONG_PTR)address - privateConnectAddress;
    ++mapLocks;
    if (mapRefuse) return NULL;
    if (connectSource && offset <= AVS_MAX_BUFFER) {
        if (offset > connectSourceBytes || bytes > connectSourceBytes - offset) return NULL;
        address = (PVOID)(connectSource + offset);
    }
    ++mapLive;
    if (write) ++mapWrites;
    return address;
}
static void WK_CDECL fakeUnlockUser(void *alias, unsigned long bytes)
{
    ++mapUnlocks;
    --mapLive;
    mapLastAlias = alias;
    mapLastBytes = bytes;
}

/* Inject the read fault that the MSVC exception handler would return. */
NTSTATUS WkAvsTestCopyConnect(PVOID destination, const VOID *address, ULONG bytes)
{
    ULONG_PTR offset = (ULONG_PTR)address - sharedConnectAddress;
    ++directConnectReads;
    if (!connectSource || offset > connectSourceBytes || bytes > connectSourceBytes - offset)
        return STATUS_ACCESS_VIOLATION;
    memcpy(destination, connectSource + offset, bytes);
    return STATUS_SUCCESS;
}

static VOID validatePointerConnect(PIRP irp, const KSPIN_DESCRIPTOR *descriptor,
                                   NTSTATUS expected, ULONG capturedBytes)
{
    PKSPIN_CONNECT captured = (PVOID)1;
    long pool = K_PoolLive();
    assert(KsValidateConnectRequest(irp, 1, descriptor, &captured) == expected);
    if (expected == STATUS_SUCCESS) {
        assert(captured && captured != (PVOID)connectSource);
        assert(!memcmp(captured, connectSource, capturedBytes));
        ExFreePool(captured);
    } else {
        assert(!captured);
    }
    assert(!mapLive && !K_MdlLive() && K_PoolLive() == pool);
}

static VOID pointerConnectCapturePaths(VOID)
{
    static const WK_AVS_9X_API api = { NULL, NULL, NULL, NULL, fakeLockUser, fakeUnlockUser, NULL, NULL, NULL };
    typedef VOID (NTAPI *SET_API)(const WK_AVS_9X_API *);
    SET_API set = (SET_API)WkW120AvsAddress(WK_AVS_9X_SET_API);
    static const WCHAR prefix[] = KSSTRING_Pin L"\\";
    const ULONG prefixBytes = sizeof(prefix) - sizeof(WCHAR);
    const PKSDATARANGE ranges[] = { &range };
    KSPIN_DESCRIPTOR descriptor = {0};
    struct {
        KSPIN_CONNECT Connect;
        KSDATAFORMAT Format;
        KSMULTIPLE_ITEM List;
        KSATTRIBUTE Attribute;
    } request = {0};
    const ULONG basicBytes = sizeof(request.Connect) + sizeof(request.Format);
    const ULONG attributedBytes = basicBytes + sizeof(request.List) + sizeof(request.Attribute);
    FILE_OBJECT file = {0};
    WCHAR name[160];
    UNICODE_STRING createName = {0, sizeof(name), name};
    ULONG_PTR address = privateConnectAddress, emitted;
    UCHAR *tail = (UCHAR *)name + prefixBytes;
    PIRP irp;
    PIO_STACK_LOCATION stack;
    HANDLE result = NULL;

    begin();
    set(&api);
    connectSource = (const UCHAR *)&request;
    connectSourceBytes = basicBytes;
    request.Connect.Interface.Set = (GUID){STATIC_KSINTERFACESETID_Standard};
    request.Connect.Medium.Set = (GUID){STATIC_KSMEDIUMSETID_Standard};
    request.Format = range;
    descriptor.Communication = KSPIN_COMMUNICATION_SINK;
    descriptor.DataRangesCount = 1;
    descriptor.DataRanges = ranges;
    memcpy(name, prefix, prefixBytes);
    memcpy(tail, &address, sizeof(address));
    file.FileName = createName;
    file.FileName.Length = prefixBytes + sizeof(address);
    irp = IoAllocateIrp(1, FALSE);
    assert(irp);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetCurrentIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_CREATE;
    stack->FileObject = &file;

    irp->RequestorMode = KernelMode;
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, basicBytes);
    assert(mapLocks == 2 && mapUnlocks == 2 && !directConnectReads);
    irp->RequestorMode = UserMode;
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, basicBytes);
    assert(mapLocks == 4 && mapUnlocks == 4 && !directConnectReads);
    stack->Flags = 0x01; /* SL_FORCE_ACCESS_CHECK in the Windows 2000 DDK. */
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, basicBytes);
    assert(mapLocks == 6 && mapUnlocks == 6 && !directConnectReads);
    mapRefuse = 1;
    validatePointerConnect(irp, &descriptor, STATUS_ACCESS_VIOLATION, 0);
    mapRefuse = 0;

    address = sharedConnectAddress;
    memcpy(tail, &address, sizeof(address));
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, basicBytes);
    irp->RequestorMode = KernelMode;
    stack->Flags = 0;
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, basicBytes);
    assert(mapLocks == 7 && mapUnlocks == 6 && directConnectReads == 4);
    irp->RequestorMode = UserMode;
#ifdef WK_AVS_TEST_X86
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_USER_BUFFER, 0);
    address = 0x80000000UL - AVS_MAX_BUFFER;
    memcpy(tail, &address, sizeof(address));
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_USER_BUFFER, 0);
    assert(mapLocks == 7 && directConnectReads == 4);
#endif

    irp->RequestorMode = KernelMode;
    address = 0;
    memcpy(tail, &address, sizeof(address));
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_USER_BUFFER, 0);
    address = ~(ULONG_PTR)0;
    memcpy(tail, &address, sizeof(address));
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_USER_BUFFER, 0);

    address = sharedConnectAddress + AVS_MAX_BUFFER;
    memcpy(tail, &address, sizeof(address));
    validatePointerConnect(irp, &descriptor, STATUS_ACCESS_VIOLATION, 0);
    address = sharedConnectAddress;
    memcpy(tail, &address, sizeof(address));
    request.Format.FormatSize = sizeof(request.Format) - 1;
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_BUFFER_SIZE, 0);
    request.Format.FormatSize = AVS_MAX_BUFFER - sizeof(request.Connect) + 1;
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_BUFFER_SIZE, 0);
    request.Format.FormatSize = sizeof(request.Format) + 1;
    validatePointerConnect(irp, &descriptor, STATUS_ACCESS_VIOLATION, 0);
    request.Format.FormatSize = sizeof(request.Format);
    K_FailAllocAt = 1;
    validatePointerConnect(irp, &descriptor, STATUS_INSUFFICIENT_RESOURCES, 0);
    assert(!K_FailAllocAt);

    request.Format.Flags = KSDATAFORMAT_ATTRIBUTES;
    request.List.Size = sizeof(request.List) + sizeof(request.Attribute);
    request.List.Count = 1;
    request.Attribute.Size = sizeof(request.Attribute);
    validatePointerConnect(irp, &descriptor, STATUS_ACCESS_VIOLATION, 0);
    connectSourceBytes = attributedBytes;
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, attributedBytes);
    address = privateConnectAddress;
    memcpy(tail, &address, sizeof(address));
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, attributedBytes);
    request.Format.FormatSize = AVS_MAX_BUFFER - sizeof(request.Connect);
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_BUFFER_SIZE, 0);
    request.Format.FormatSize = sizeof(request.Format);
    request.List.Size = sizeof(request.List) - 1;
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_BUFFER_SIZE, 0);
    request.List.Size = AVS_MAX_BUFFER;
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_BUFFER_SIZE, 0);
    request.List.Size = sizeof(request.List) + sizeof(request.Attribute);
    request.Attribute.Size = 0;
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_BUFFER_SIZE, 0);
    request.Attribute.Size = sizeof(request.Attribute);
    connectSourceBytes = basicBytes + sizeof(request.List);
    validatePointerConnect(irp, &descriptor, STATUS_ACCESS_VIOLATION, 0);

    connectSourceBytes = attributedBytes;
    file.FileName.Length = prefixBytes + attributedBytes;
    memcpy(tail, &request, attributedBytes);
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, attributedBytes);
    file.FileName.Length = prefixBytes + sizeof(address) + sizeof(WCHAR);
    validatePointerConnect(irp, &descriptor, STATUS_INVALID_BUFFER_SIZE, 0);
    memmove(name + 1, name, prefixBytes);
    name[0] = L'\\';
    memcpy(tail + sizeof(WCHAR), &address, sizeof(address));
    validatePointerConnect(irp, &descriptor, STATUS_SUCCESS, attributedBytes);

    AvsCreateName = &createName;
    AvsCreateStatus = STATUS_SUCCESS;
    assert(KsCreatePin(&file, &request.Connect, 0, &result) == STATUS_SUCCESS);
    assert(result == AvsCreateHandle && AvsCreateRoot == &file);
    assert(createName.Length == prefixBytes + sizeof(PVOID));
#ifdef WK_AVS_TEST_X86
    assert(createName.Length == prefixBytes + 4);
#endif
    assert(!memcmp(name, prefix, prefixBytes));
    memcpy(&emitted, tail, sizeof(emitted));
    assert(emitted == (ULONG_PTR)&request.Connect);
    assert(KsCreatePin(&file, &request.Connect, 0, &result) == STATUS_NOT_SUPPORTED && !result);
    K_FailAllocAt = 1;
    assert(KsCreatePin(&file, &request.Connect, 0, &result) == STATUS_INSUFFICIENT_RESOURCES && !result);
    assert(!K_FailAllocAt);

    IoFreeIrp(irp);
    set(NULL);
    connectSource = NULL;
    mapLocks = mapUnlocks = 0;
    end();
    puts("avstream_objects_test: 98-family pointer pin create, capture and refusals passed");
}

static VOID userMapper98(VOID)
{
    static const WK_AVS_9X_API api = { NULL, NULL, NULL, NULL, fakeLockUser, fakeUnlockUser, NULL, NULL, NULL };
    static const WK_AVS_9X_API partial = { NULL, NULL, NULL, NULL, fakeLockUser, NULL, NULL, NULL, NULL };
    typedef VOID (NTAPI *SET_API)(const WK_AVS_9X_API *);
    SET_API set = (SET_API)WkW120AvsAddress(WK_AVS_9X_SET_API);
    UCHAR buffer[0x30];
    PMDL mdl;
    PVOID mapped, result;
    assert(set);
    set(&partial);                                  /* a table without the unlock is not kept */
    begin();
    assert(WkAvsMap(buffer, sizeof(buffer), UserMode, IoReadAccess, &mdl, &mapped, &result) == STATUS_SUCCESS);
    assert(!mapLocks && (mdl->MdlFlags & MDL_PAGES_LOCKED));
    WkAvsUnmap(mdl, mapped);
    set(&api);
    assert(WkAvsMap(buffer + 3, 0x20, UserMode, IoModifyAccess, &mdl, &mapped, &result) == STATUS_SUCCESS);
    assert(mapLocks == 1 && mapWrites == 1 && mapped == buffer + 3 && result == buffer + 3);
    assert(!(mdl->MdlFlags & MDL_PAGES_LOCKED) && K_MdlLive() == 1 && !K_MdlLocked());
    WkAvsUnmap(mdl, mapped);
    assert(mapUnlocks == 1 && mapLastAlias == buffer + 3 && mapLastBytes == 0x20 && !mapLive && !K_MdlLive());
    assert(WkAvsMap(buffer, 4, UserMode, IoReadAccess, &mdl, &mapped, &result) == STATUS_SUCCESS);
    assert(mapLocks == 2 && mapWrites == 1);
    WkAvsUnmap(mdl, mapped);
    mapRefuse = 1;                                  /* the probe's failure, nothing held */
    assert(WkAvsMap(buffer, 4, UserMode, IoReadAccess, &mdl, &mapped, &result) == STATUS_ACCESS_VIOLATION);
    assert(mapLocks == 3 && !mapLive && !K_MdlLive());
    mapRefuse = 0;
    assert(WkAvsMap(buffer, 4, KernelMode, IoReadAccess, &mdl, &mapped, &result) == STATUS_SUCCESS);
    assert(mapLocks == 3 && result == buffer && !mdl);
    end();
    mapLocks = mapUnlocks = mapWrites = 0;
    countedVideo();                                 /* user stream reads through the alias */
    assert(mapLocks >= 3 && mapLocks == mapUnlocks && !mapLive && mapWrites >= 3);
    set(NULL);
    puts("avstream_objects_test: 98-family user buffers through the bridge's alias mapper");
}

static void privateResolverExports(void)
{
    unsigned i;
    assert(WkW120AvsAddress(avsRebindNames[0]) == (PVOID)KsCreatePin);
    assert(WkW120AvsAddress(avsRebindNames[1]) == (PVOID)KsValidateConnectRequest);
    assert(WkW120AvsAddress(avsRebindNames[2]) == (PVOID)KsPinDataIntersection);
    assert(WkW120AvsAddress(avsRebindNames[3]) == (PVOID)KsPinPropertyHandler);
    assert(WkW120AvsAddress(avsRebindNames[4]) == (PVOID)KsTopologyPropertyHandler);
    for (i = AVS_LEGACY_REBIND_COUNT; i < AVS_REBIND_COUNT; ++i)
        assert(WkW120AvsAddress(avsRebindNames[i]));
    assert(!WkW120AvsAddress("KsUnknown"));
    puts("avstream_objects_test: private KS resolver includes all additional names");
}

int main(void)
{
#ifdef WK_AVS_TEST_EARLY_FILE
    pinParentFileLifetime(FALSE);
    pinParentFileLifetime(TRUE);
    pinParentFileRefusal();
    fileTransferPaths();
    earlyFileProbePaths();
    return 0;
#endif
    privateResolverExports();
    attributedConnect();
    legacyIntersectionsByRange();
    attributeIntersections();
    pointerConnectCapturePaths();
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
    eventPublication();
    nativeSemaphoreLimit();
    workRundown();
    deviceMutex();
    factoryFreeOnStop();
    pinDescriptors();
    pinSiblingReservation();
    formatRetry();
    connectedControls();
    nativePeerProxy();
    fileQuery();
    fileQueryPaths();
    fileTransferPaths();
    removal();
    removeNativePrivate(FALSE);
    removeNativePrivate(TRUE);
    nativeKsBinding(FALSE, FALSE, FALSE, FALSE);
    nativeKsBinding(TRUE, FALSE, FALSE, FALSE);
    nativeKsBinding(TRUE, TRUE, FALSE, FALSE);
    nativeKsBinding(TRUE, FALSE, TRUE, FALSE);
    nativeKsBinding(TRUE, FALSE, TRUE, TRUE);
    streamPointers();
    countedVideo();
    userMapper98();
    largePinRanges();
    captureTransport();
    guestVideoBinding();
    filterStreaming();
    filterGroupReadiness();
    clockAndDiscontinuity();
    clockSets = clockCancels = 0;
    customClock(FALSE);
    clockSets = clockCancels = 0;
    customClock(TRUE);
    allocatorFraming();
    usbLifetime(TRUE);
    usbLifetime(FALSE);
    nativeUhciQuery();
    nativeUhciRemoval();
    puts("avstream_objects_test: native UHCI URB removal is isolated per device");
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
    sizedListQuery();
    b1FreeByContext();
    b1AttemptProcessing();
    b2PendingPnp(FALSE);
    b2PendingPnp(TRUE);
    b2AttemptTry();
    b3ProcessLoop(FALSE);
    b3ProcessLoop(TRUE);
    b3FactoryAccess();
    nt31Locks();
    pinParentFileLifetime(FALSE);
    pinParentFileLifetime(TRUE);
    pinParentFileRefusal();
    puts("avstream_objects_test: pin parent file references and process-exit close order passed");
    return 0;
}
