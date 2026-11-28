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

typedef struct { KSPIN_CONNECT Connect; KSDATAFORMAT Format; } OPEN_DATA;
static VOID setupPin(PFILE_OBJECT file, PFILE_OBJECT parent, WCHAR *name)
{
    static const WCHAR prefix[] = KSSTRING_Pin L"\\";
    static const KSPIN_INTERFACE interface = {{STATIC_KSINTERFACESETID_Standard, 0, 0}};
    static const KSPIN_MEDIUM medium = {{STATIC_KSMEDIUMSETID_Standard, 0, 0}};
    OPEN_DATA data;
    memset(&data, 0, sizeof(data));
    data.Connect.Interface = interface;
    data.Connect.Medium = medium;
    data.Format = range;
    memcpy(name, prefix, sizeof(prefix) - sizeof(WCHAR));
    memcpy((UCHAR *)name + sizeof(prefix) - sizeof(WCHAR), &data, sizeof(data));
    memset(file, 0, sizeof(*file));
    file->DeviceObject = fdo;
    file->RelatedFileObject = parent;
    file->FileName.Buffer = name;
    file->FileName.Length = file->FileName.MaximumLength = sizeof(prefix) - sizeof(WCHAR) + sizeof(data);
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

int main(void)
{
    faults();
    lifecycle();
    controls();
    eventRundown();
    workRundown();
    puts("avstream_objects_test: rollback, callbacks, pin limits, automation, events and workers passed");
    return 0;
}
