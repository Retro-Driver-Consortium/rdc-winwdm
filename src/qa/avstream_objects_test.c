/* AVStream lifetime and automation host fixture (design record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/ks_avstream_private.h"
#include "kern.h"
#include "avstream_video.h"
#include "usb_bridge_host/usbioctl.h"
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
static BOOLEAN pendProperty, earlyProperty;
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

static NTSTATUS NTAPI start(PKSDEVICE d, PIRP irp, PCM_RESOURCE_LIST t, PCM_RESOURCE_LIST u)
{
    (void)t; (void)u;
    assert(d == device && !d->Started && !K_InterfacesOn());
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
    assert(KsGetFirstChild(filter) == NULL);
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
    return formatStatus;
}

static NTSTATUS NTAPI pinCreate(PKSPIN pin, PIRP irp)
{
    assert(pin->Context == &custom && KsGetPinFromIrp(irp) == pin);
    assert(KsGetFilterFromIrp(irp) == KsPinGetParentFilter(pin));
    assert(!KsGetObjectFromFileObject(IoGetCurrentIrpStackLocation(irp)->FileObject));
    return maybePend(irp, pinStatus);
}

static NTSTATUS NTAPI pinClose(PKSPIN pin, PIRP irp)
{
    assert(pin->Context == &custom && KsGetPinFromIrp(irp) == pin);
    assert(KsPinGetParentFilter(pin)->Context == &custom);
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
static const KSEVENT_ITEM events[] = {{1, sizeof(KSEVENTDATA), 16, eventAdd, eventRemove, NULL}};
static const KSEVENT_SET eventsSet[] = {{&custom, 1, events}};
static const KSAUTOMATION_TABLE automation = {
    1, sizeof(LONG_ITEM), propertiesSet, 1, sizeof(KSMETHOD_ITEM), methodsSet,
    1, sizeof(KSEVENT_ITEM), eventsSet, NULL
};
static const KSAUTOMATION_TABLE inheritedAutomation = {
    1, sizeof(KSPROPERTY_ITEM), inheritedSet, 0, 0, NULL, 0, 0, NULL, NULL
};
static const KSDEVICE_DISPATCH deviceDispatch = {.Add = add, .Start = start};
static const KSFILTER_DISPATCH filterDispatch = {.Create = filterCreate, .Close = filterClose};
static const KSPIN_DISPATCH pinDispatch = {.Create = pinCreate, .Close = pinClose, .SetDataFormat = setFormat};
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

static VOID expectAt(PIRP irp, NTSTATUS status, ULONG size, int line)
{
    if (irp->Completed != 1 || irp->IoStatus.Status != status || irp->IoStatus.Information != size)
        fprintf(stderr, "line %d: completed %d, status %08lx, bytes %lu (expected %08lx, %lu)\n",
                line, irp->Completed, (unsigned long)(ULONG)irp->IoStatus.Status,
                (unsigned long)irp->IoStatus.Information, (unsigned long)(ULONG)status, (unsigned long)size);
    assert(irp->Completed == 1 && irp->IoStatus.Status == status && irp->IoStatus.Information == size);
    K_FreeIrp(irp);
}

#define expect(irp, status, size) expectAt((irp), (status), (size), __LINE__)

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

static VOID beginWithDescriptor(const KSDEVICE_DESCRIPTOR *descriptor)
{
    K_Init();
    assert(!AvsReferences && !AvsIrps);
    lowerDriver = K_NewDriver();
    lowerDriver->MajorFunction[IRP_MJ_PNP] = lower;
    driver = K_NewDriver();
    pdo = K_NewPdo(lowerDriver);
    fdo = NULL;
    device = NULL;
    pending = NULL;
    addStatus = startStatus = filterStatus = pinStatus = formatStatus = closeStatus = pinCloseStatus = STATUS_SUCCESS;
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
        expect(send(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL), STATUS_SUCCESS, 0);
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

static VOID setupPinFormat(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name, ULONG id,
                           const KSDATAFORMAT *format)
{
    static const WCHAR prefix[] = KSSTRING_Pin L"\\";
    static const KSPIN_INTERFACE interface = {{STATIC_KSINTERFACESETID_Standard, 0, 0}};
    static const KSPIN_MEDIUM medium = {{STATIC_KSMEDIUMSETID_Standard, 0, 0}};
    KSPIN_CONNECT connect = {0};
    UCHAR *bytes = (UCHAR *)name + sizeof(prefix) - sizeof(WCHAR);
    connect.Interface = interface;
    connect.Medium = medium;
    connect.PinId = id;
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

static VOID setupPinId(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name, ULONG id)
{
    setupPinFormat(file, parent, name, id, &range);
}

static VOID setupPin(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name)
{
    setupPinId(file, parent, name, 0);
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
        for (i = 1; i <= 6; ++i) {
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

static VOID setState(PFILE_OBJECT pin, KSSTATE state)
{
    KSIDENTIFIER id = {.Set = connectionSet, .Id = KSPROPERTY_CONNECTION_STATE, .Flags = KSPROPERTY_TYPE_SET};
    expect(ioctl(pin, IOCTL_KS_PROPERTY, &id, sizeof(id), &state, sizeof(state), KernelMode), STATUS_SUCCESS, 0);
}

static PIRP streamIo(PFILE_OBJECT pin, BOOLEAN write, PVOID headers, ULONG bytes, KPROCESSOR_MODE mode)
{
    return ioctl(pin, write ? IOCTL_KS_WRITE_STREAM : IOCTL_KS_READ_STREAM, NULL, 0, headers, bytes, mode);
}

static VOID openEditedPin(PFILE_OBJECT filter, PFILE_OBJECT pin, WCHAR *path, const KSPIN_DESCRIPTOR_EX *desc)
{
    ULONG id;
    assert(KsFilterCreatePinFactory(filter->FsContext, desc, &id) == STATUS_SUCCESS);
    setupPinId(pin, filter, path, id);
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
    assert(clone->OffsetOut.Remaining == 9);
    assert(KsPinGetAvailableByteCount(live, NULL, &out) == STATUS_SUCCESS && out == 16);
    assert(KsStreamPointerAdvanceOffsets(leading, 0, 5, FALSE) == STATUS_SUCCESS);
    assert(KsStreamPointerGetIrp(leading, &atFirst, &atLast) == irp && !atFirst && atLast);
    assert(!leading->OffsetOut.Remaining);
    assert(KsStreamPointerAdvanceOffsets(leading, 0, 0, FALSE) == STATUS_SUCCESS);
    assert(leading->OffsetOut.Remaining == 11);
    KsStreamPointerAdvanceOffsetsAndUnlock(leading, 0, 11, FALSE);
    assert(!KsPinGetLeadingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED));
    trailing = KsPinGetTrailingEdgeStreamPointer(live, KSSTREAM_POINTER_STATE_LOCKED);
    assert(trailing && KsStreamPointerGetIrp(trailing, NULL, NULL) == irp);
    assert(KsStreamPointerAdvanceOffsets(trailing, 0, 0, TRUE) == STATUS_SUCCESS);
    assert(KsStreamPointerAdvanceOffsets(trailing, 0, 0, TRUE) == STATUS_SUCCESS);
    KsStreamPointerUnlock(trailing, TRUE);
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

static VOID countedVideo(VOID)
{
    const KSPIN_DISPATCH callbacks = {.Process = WkAvsVideoProcess};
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
    assert(!video.Calls);
    setState(&pin, KSSTATE_RUN);
    K_Settle();
    assert(!video.Calls);
    KsPinGetAndGate(live)->Count = 0;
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
    read = streamIo(&pin, FALSE, headers, sizeof(headers), KernelMode);
    setState(&pin, KSSTATE_STOP);
    K_Settle();
    expect(read, STATUS_CANCELLED, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

/* KSDATAFORMAT_VIDEOINFOHEADER from XP DDK 5.1.2600.1106, inc/wxp/ksmedia.h.
 * The RGB24 subtype comes from inc/crt/uuids.h. Four pixels make one DIB row. */
typedef struct {
    KSDATAFORMAT Format;
    LONG Source[4], Target[4];
    ULONG BitRate, BitErrorRate;
    LONGLONG AvgTimePerFrame;
    ULONG BitmapSize;
    LONG Width, Height;
    USHORT Planes, BitCount;
    ULONG Compression, ImageSize;
    LONG XPelsPerMeter, YPelsPerMeter;
    ULONG ClrUsed, ClrImportant;
} CAPTURE_FORMAT;

static const CAPTURE_FORMAT captureFormat = {
    .Format = {.FormatSize = sizeof(CAPTURE_FORMAT), .SampleSize = AVS_VIDEO_BYTES,
               .MajorFormat = {AVS_VIDEO_GUID}, .Specifier = {AVS_VIDEOINFO_GUID},
               .SubFormat = {0xe436eb7d,0x524f,0x11ce,{0x9f,0x53,0,0x20,0xaf,0x0b,0xa7,0x70}}},
    .AvgTimePerFrame = AVS_VIDEO_INTERVAL, .BitmapSize = 40, .Width = 4, .Height = 1,
    .Planes = 1, .BitCount = 24, .ImageSize = AVS_VIDEO_BYTES
};

static NTSTATUS NTAPI videoIntersect(PVOID filter, PIRP irp, PKSP_PIN pin, PKSDATARANGE input,
                                     PKSDATARANGE matching, ULONG available, PVOID out, PULONG size)
{
    assert(filter == KsGetFilterFromIrp(irp) && pin->PinId == 0);
    assert(input->FormatSize == sizeof(*input) && matching->FormatSize == sizeof(*matching));
    *size = sizeof(captureFormat);
    if (available < *size) return available ? STATUS_BUFFER_TOO_SMALL : STATUS_BUFFER_OVERFLOW;
    memcpy(out, &captureFormat, *size);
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

static VOID captureTransport(VOID)
{
    const KSPIN_DISPATCH callbacks = {.Process = captureProcess};
    PKSDATARANGE videoRanges[1];
    KSDATARANGE videoRange = captureFormat.Format;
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
    PIRP first, second, filterCloseIrp;
    KT *worker;
    ULONG i, j, count, filterClosed = filterCloses;

    videoRange.FormatSize = sizeof(videoRange);
    videoRanges[0] = &videoRange;
    desc.PinDescriptor.DataRanges = videoRanges;
    desc.Dispatch = &callbacks;
    desc.IntersectHandler = videoIntersect;
    desc.Flags = KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY | KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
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
    assert(!memcmp(&format, &captureFormat, sizeof(format)));
    setupPinFormat(&rejected, &foreign, otherPath, 0, &format.Format);
    expect(sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode), STATUS_OBJECT_NAME_NOT_FOUND, 0);
    setupPinFormat(&rejected, &filter, otherPath, 0, &format.Format);
    rejected.FileName.Length -= sizeof(WCHAR);
    first = sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode);
    assert(first->Completed == 1 && !NT_SUCCESS(first->IoStatus.Status) && !rejected.FsContext);
    K_FreeIrp(first);
    setupPinFormat(&pin, &filter, name, 0, &format.Format);
    expect(sendMode(IRP_MJ_CREATE, 0, &pin, UserMode), STATUS_SUCCESS, 0);
    setupPinFormat(&rejected, &filter, otherPath, 0, &format.Format);
    expect(sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode), STATUS_INSUFFICIENT_RESOURCES, 0);
    assert(!rejected.FsContext && KsPinGetParentFilter(pin.FsContext) == filter.FsContext);
    ((PKSPIN)pin.FsContext)->Context = &capture;
    expect(sendMode(IRP_MJ_CLEANUP, 0, &filter, UserMode), STATUS_SUCCESS, 0);
    filterCloseIrp = sendMode(IRP_MJ_CLOSE, 0, &filter, UserMode);
    assert(!filterCloseIrp->Completed && filterCloses == filterClosed);
    expect(sendMode(IRP_MJ_CREATE, 0, &rejected, UserMode), STATUS_OBJECT_NAME_NOT_FOUND, 0);

    captureState(&pin, KSSTATE_ACQUIRE);
    captureState(&pin, KSSTATE_PAUSE);
    captureState(&pin, KSSTATE_RUN);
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
    KsPinAttemptProcessing(pin.FsContext, TRUE);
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
    captureState(&pin, KSSTATE_PAUSE);
    captureState(&pin, KSSTATE_RUN);
    first = ioctl(&pin, IOCTL_KS_READ_STREAM, &sample[0], sizeof(sample[0]), NULL, 0, UserMode);
    KsPinAttemptProcessing(pin.FsContext, TRUE);
    K_Settle();
    expect(first, STATUS_SUCCESS, sizeof(sample[0]));
    assert(sample[0].PresentationTime.Time == 3 * AVS_VIDEO_INTERVAL);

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

static VOID filterStreaming(VOID)
{
    const KSFILTER_DISPATCH callbacks = {.Process = processFilter};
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
    LONG in, out;
    ULONG i;
    desc[0].PinDescriptor.DataFlow = KSPIN_DATAFLOW_IN;
    desc[0].InstancesNecessary = desc[1].InstancesNecessary = 1;
    desc[1].Flags = KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY;
    desc[2].Flags = KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING;
    for (i = 0; i < 3; ++i) desc[i].Dispatch = NULL;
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
        setupPinId(&pin[i], &filter, path[i], i);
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
    invalidProcessBytes = FALSE;
    KsFilterAcquireProcessingMutex(filter.FsContext);
    KsFilterAttemptProcessing(filter.FsContext, TRUE);
    KsFilterReleaseProcessingMutex(filter.FsContext);
    K_Settle();
    expect(write, STATUS_SUCCESS, 3);
    expect(read, STATUS_SUCCESS, sizeof(output));
    assert(filterRuns == 2 && output.DataUsed == 3 && !memcmp(source, target, 3) && !K_MdlLive());
    for (i = 0; i < 3; ++i) expect(send(IRP_MJ_CLOSE, 0, &pin[i]), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

typedef struct {
    NTSTATUS (NTAPI *Query)(PIKSREFERENCECLOCK, const GUID *, PVOID *);
    ULONG (NTAPI *AddRef)(PIKSREFERENCECLOCK);
    ULONG (NTAPI *Release)(PIKSREFERENCECLOCK);
    LONGLONG (NTAPI *Time)(PIKSREFERENCECLOCK);
    LONGLONG (NTAPI *Physical)(PIKSREFERENCECLOCK);
    LONGLONG (NTAPI *Correlated)(PIKSREFERENCECLOCK, PLONGLONG);
    LONGLONG (NTAPI *CorrelatedPhysical)(PIKSREFERENCECLOCK, PLONGLONG);
    NTSTATUS (NTAPI *Resolution)(PIKSREFERENCECLOCK, PKSRESOLUTION);
    NTSTATUS (NTAPI *State)(PIKSREFERENCECLOCK, PKSSTATE);
} TEST_CLOCK;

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
    const TEST_CLOCK *vtable;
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
    memcpy(&vtable, reference, sizeof(vtable));

    setState(&pin, KSSTATE_RUN);
    K_Advance(1000);
    assert(vtable->Correlated(reference, &time) == 10000 && time == 10010000);
    setState(&pin, KSSTATE_PAUSE);
    KeInitializeEvent(&signal, NotificationEvent, FALSE);
    mark.EventData.NotificationType = KSEVENTF_EVENT_OBJECT;
    mark.EventData.EventObject.Event = &signal;
    mark.MarkTime = 20000;
    expect(ioctl(&clock, IOCTL_KS_ENABLE_EVENT, &eventId, sizeof(eventId), &mark, sizeof(mark), KernelMode),
           STATUS_SUCCESS, 0);
    K_Advance(5000);
    assert(vtable->Time(reference) == 10000 && vtable->Physical(reference) == 60000 && !signal.State);
    assert(vtable->State(reference, &state) == STATUS_SUCCESS && state == KSSTATE_PAUSE);
    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    pointer = KsPinGetLeadingEdgeStreamPointer(pin.FsContext, KSSTREAM_POINTER_STATE_LOCKED);
    assert(pointer);
    KsStreamPointerUnlock(pointer, TRUE);
    K_Settle();
    expect(irp, STATUS_SUCCESS, sizeof(sample));
    assert(sample.OptionsFlags == KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY);

    setState(&pin, KSSTATE_RUN);
    K_Advance(1000);
    assert(vtable->Time(reference) == 20000 && signal.State);
    sample.OptionsFlags = 0;
    irp = streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode);
    pointer = KsPinGetLeadingEdgeStreamPointer(pin.FsContext, KSSTREAM_POINTER_STATE_LOCKED);
    assert(pointer);
    KsStreamPointerUnlock(pointer, TRUE);
    K_Settle();
    expect(irp, STATUS_SUCCESS, sizeof(sample));
    assert(sample.OptionsFlags == KSSTREAM_HEADER_OPTIONSF_TIMEVALID && sample.PresentationTime.Time == 20000);
    setState(&pin, KSSTATE_STOP);
    assert(!vtable->Time(reference));
    handle = NULL;
    expect(ioctl(&pin, IOCTL_KS_PROPERTY, &master, sizeof(master), &handle, sizeof(handle), KernelMode),
           STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &clock), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    assert(vtable->State(reference, &state) == STATUS_DEVICE_NOT_READY);
    assert(vtable->Release(reference) == 0);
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
    setupPinId(&pin, &filter, path, id);
    expect(send(IRP_MJ_CREATE, 0, &pin), STATUS_NOT_SUPPORTED, 0);
    desc.Flags = KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING;
    framing.FramingItem[0].MemoryType = (GUID){.Data1 = 0x45535641};
    assert(KsFilterCreatePinFactory(filter.FsContext, &desc, &id) == STATUS_SUCCESS);
    setupPinId(&pin, &filter, path, id);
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
    const TEST_CLOCK *vtable;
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
    memcpy(&vtable, reference, sizeof(vtable));
    assert(vtable->Resolution(reference, &resolution) == STATUS_SUCCESS);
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
    assert(vtable->Correlated(reference, &time) == 5000 && time == 10010000);
    KeClearEvent(&signal);
    K_Advance(1000);
    assert(signal.State && clockSets == 3);
    expect(send(IRP_MJ_CLOSE, 0, &clock), STATUS_SUCCESS, 0);
    assert(clockCancels == 1);
    assert(vtable->Release(reference) == 0);
    expect(send(IRP_MJ_CLOSE, 0, &pin), STATUS_SUCCESS, 0);
    expect(send(IRP_MJ_CLOSE, 0, &filter), STATUS_SUCCESS, 0);
    end();
}

static char pathLog[64];
static ULONG pathLength;
static PIRP heldPower, removalIrp, callbackRead;
static KEVENT processEntered, processReleased;
static BOOLEAN holdProcess, holdPower, failPower;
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
        break;
    case IRP_MJ_POWER:
        assert(stack->MinorFunction == IRP_MN_SET_POWER);
        if (stack->Parameters.Power.Type == SystemPowerState) pathStep('Y');
        else if (stack->Parameters.Power.State.DeviceState == PowerDeviceD3) pathStep('D');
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
    pathStep('c');
}

static VOID NTAPI pathCancelRemove(PKSDEVICE d, PIRP irp)
{
    assert(d == device && irp);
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

static PIRP sendPower(POWER_STATE_TYPE type, POWER_STATE state)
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
    PIRP irp, control;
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
    expect(sendPower(SystemPowerState, power), STATUS_SUCCESS, 0);
    expect(irp, STATUS_CANCELLED, 0);
    pathIs("YpdUD");
    assert(device->DevicePowerState == PowerDeviceD3);
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    power.DeviceState = PowerDeviceD0;
    failPower = TRUE;
    expect(sendPower(DevicePowerState, power), STATUS_UNSUCCESSFUL, 0);
    failPower = FALSE;
    pathIs("W");
    assert(device->DevicePowerState == PowerDeviceD3);
    holdPower = TRUE;
    power.SystemState = PowerSystemWorking;
    irp = sendPower(SystemPowerState, power);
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
    removal = K_Spawn("PnP teardown", removeDuringProcess, &minor);
    K_Settle();
    assert(!K_Ended(removal) && !fdo->Deleted && !K_InterfacesOn());
    expect(control, STATUS_CANCELLED, 0);
    pathIs("b");
    expect(streamIo(&pin, FALSE, &sample, sizeof(sample), KernelMode), STATUS_DELETE_PENDING, 0);
    KeSetEvent(&processReleased, IO_NO_INCREMENT, FALSE);
    K_Settle();
    holdProcess = FALSE;
    assert(K_Ended(removal));
    expect(removalIrp, STATUS_SUCCESS, 0);
    expect(callbackRead, STATUS_CANCELLED, 0);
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

int main(void)
{
    faults();
    lifecycle();
    controls();
    eventRundown();
    workRundown();
    streamPointers();
    countedVideo();
    captureTransport();
    filterStreaming();
    clockAndDiscontinuity();
    customClock();
    allocatorFraming();
    usbLifetime(TRUE);
    usbLifetime(FALSE);
    puts("avstream_objects_test: lower USB routing, stop/restart, removal rundown and power order passed");
    puts("avstream_objects_test: stream pointers, frame dispatch, filter selection, clocks and framing passed");
    puts("avstream_objects_test: NT video opens, chunked reads, cancellation and capture teardown passed");
    puts("avstream_objects_test: rollback, callbacks, pin limits, automation, events and workers passed");
    return 0;
}
