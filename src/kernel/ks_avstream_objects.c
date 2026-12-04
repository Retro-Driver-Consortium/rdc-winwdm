/* AVStream driver, device and file objects (design record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "ks_avstream_trace.h"

typedef struct {
    KSPIN_LOCK Lock;
    AVS_OBJECT *Object;
} AVS_FDO;

typedef struct {
    const KSDEVICE_DESCRIPTOR *Descriptor;
} AVS_DRIVER;

static const KSDEVICE_DESCRIPTOR defaultDevice = { NULL, 0, NULL, KSDEVICE_DESCRIPTOR_VERSION };
static const CHAR fileTag = 0;
static const WCHAR defaultRef[] = L"GLOBAL";
static const WCHAR clockName[] = KSSTRING_Clock L"\\";
static const WCHAR allocatorName[] = KSSTRING_Allocator L"\\";

static NTSTATUS NTAPI dispatchCreate(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchCleanup(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchClose(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchControl(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchPass(PDEVICE_OBJECT fdo, PIRP irp);
static VOID cleanFile(AVS_OBJECT *object);
static BOOLEAN startPowerThread(AVS_OBJECT *device);
static VOID stopPowerThread(AVS_OBJECT *device);
static VOID cleanDevice(AVS_OBJECT *device);
static NTSTATUS finishClose(AVS_REQUEST *request, NTSTATUS status);
static NTSTATUS invokeClose(AVS_REQUEST *request);
static VOID NTAPI deferredClose(PVOID context);
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo);

#ifdef WK_HOST
typedef NTSTATUS (NTAPI *AVS_ALLOC_DRIVER)(PDRIVER_OBJECT, PVOID, ULONG, PVOID *);
typedef PVOID (NTAPI *AVS_GET_DRIVER)(PDRIVER_OBJECT, PVOID);
typedef NTSTATUS (NTAPI *AVS_CREATE_DEVICE)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING,
                                           DEVICE_TYPE, ULONG, BOOLEAN, PDEVICE_OBJECT *);
typedef VOID (NTAPI *AVS_DEVICE_VOID)(PDEVICE_OBJECT);
typedef PDEVICE_OBJECT (NTAPI *AVS_ATTACH)(PDEVICE_OBJECT, PDEVICE_OBJECT);
typedef NTSTATUS (NTAPI *AVS_REGISTER)(PDEVICE_OBJECT, const GUID *, PUNICODE_STRING, PUNICODE_STRING);
typedef NTSTATUS (NTAPI *AVS_ENABLE)(PUNICODE_STRING, BOOLEAN);
#define AvsResolve(type, name) ((type)WhResolveImport("ntoskrnl.exe", #name))
#define AvsAllocateDriver AvsResolve(AVS_ALLOC_DRIVER, IoAllocateDriverObjectExtension)
#define AvsGetDriver AvsResolve(AVS_GET_DRIVER, IoGetDriverObjectExtension)
#define AvsCreateDevice AvsResolve(AVS_CREATE_DEVICE, IoCreateDevice)
#define AvsDeleteDevice AvsResolve(AVS_DEVICE_VOID, IoDeleteDevice)
#define AvsAttach AvsResolve(AVS_ATTACH, IoAttachDeviceToDeviceStack)
#define AvsDetach AvsResolve(AVS_DEVICE_VOID, IoDetachDevice)
#define AvsRegister AvsResolve(AVS_REGISTER, IoRegisterDeviceInterface)
#define AvsEnable AvsResolve(AVS_ENABLE, IoSetDeviceInterfaceState)
#define AvsPowerCall IoCallDriver
#define AvsPowerNext(irp) ((void)(irp))
#elif defined(WK_AVS_EARLY_NT)
/* Early native NT has no WDM PDO/interface provider. Hosted minidrivers
 * enter through WDMHOST's implementation on the same systems. */
#define AvsAllocateDriver(driver, key, bytes, ext) (STATUS_NOT_SUPPORTED)
#define AvsGetDriver(driver, key) ((PVOID)NULL)
#define AvsRegister(pdo, category, reference, link) (STATUS_NOT_SUPPORTED)
#define AvsEnable(link, enabled) (STATUS_NOT_SUPPORTED)
#define AvsCreateDevice IoCreateDevice
#define AvsDeleteDevice IoDeleteDevice
#define AvsDetach IoDetachDevice
#define AvsAttach(source, target) ((PDEVICE_OBJECT)NULL)
#define AvsPowerCall IoCallDriver
#define AvsPowerNext(irp) ((void)(irp))
#else
#define AvsAllocateDriver IoAllocateDriverObjectExtension
#define AvsGetDriver IoGetDriverObjectExtension
#define AvsCreateDevice IoCreateDevice
#define AvsDeleteDevice IoDeleteDevice
#define AvsAttach IoAttachDeviceToDeviceStack
#define AvsDetach IoDetachDevice
#define AvsRegister IoRegisterDeviceInterface
#define AvsEnable IoSetDeviceInterfaceState
#define AvsPowerCall PoCallDriver
#define AvsPowerNext PoStartNextPowerIrp
#endif

PVOID WkAvsTaggedAlloc(ULONG size, ULONG tag)
{
    PVOID p;
#if defined(WK_HOST) || defined(WK_AVS_EARLY_NT)
    /* NT 3.1 has the untagged pool entry. */
    (void)tag;
    p = ExAllocatePool(NonPagedPool, size);
#else
    p = ExAllocatePoolWithTag(NonPagedPool, size, tag);
#endif
    if (p) RtlZeroMemory(p, size);
    return p;
}

PVOID WkAvsAlloc(ULONG size) { return WkAvsTaggedAlloc(size, AVS_TAG); }

LONG WkAvsAdjustRef(PKSPIN_LOCK lock, PLONG refs, LONG delta)
{
    KIRQL old;
    LONG value;
    KeAcquireSpinLock(lock, &old);
    value = (*refs += delta);
    KeReleaseSpinLock(lock, old);
    return value;
}

VOID WkAvsFree(PVOID p)
{
    if (!p) return;
    AVS_TRACE(("host: AVStream ExFreePool %p\n", p));
    ExFreePool(p);
    AVS_TRACE(("host: AVStream ExFreePool returned\n"));
}
VOID WkAvsLock(PKMUTEX m) { KeWaitForSingleObject(m, Executive, KernelMode, FALSE, NULL); }
VOID WkAvsUnlock(PKMUTEX m) { KeReleaseMutex(m, FALSE); }

BOOLEAN WkAvsArray(const VOID *base, ULONG count, ULONG stride, ULONG minimum)
{
    if (!count) return TRUE;
    return base && stride >= minimum && !(stride & 3) && count <= AVS_MAX_BUFFER / stride &&
           (ULONG_PTR)base <= ~(ULONG_PTR)0 - count * stride;
}

BOOLEAN WkAvsGuid(const GUID *a, const GUID *b)
{
    return a && b && RtlCompareMemory(a, b, sizeof(*a)) == sizeof(*a);
}

AVS_OBJECT *WkAvsObject(PVOID publicObject)
{
    AVS_OBJECT *object = publicObject;
    return object && object->Tag == AVS_TAG ? object : NULL;
}

AVS_OBJECT *WkAvsFromFile(PFILE_OBJECT file)
{
    return file && file->FsContext2 == &fileTag ? WkAvsObject(file->FsContext) : NULL;
}

AVS_OBJECT *WkAvsFromIrp(PIRP irp)
{
    AVS_REQUEST *request;
    if (!irp) return NULL;
    request = WkAvsRequestFromIrp(irp);
    return request ? request->Object : WkAvsFromFile(IoGetCurrentIrpStackLocation(irp)->FileObject);
}

VOID WkAvsReference(AVS_OBJECT *object) { WkAvsAdjustRef(&object->RefLock, &object->Refs, 1); }

static VOID NTAPI freeObject(PVOID context)
{
    AVS_OBJECT *object = context, *parent;
    ULONG i;
    parent = object->Parent;
    AVS_TRACE(("host: AVStream free object %p type %u parent %p\n", object, (ULONG)object->Type, parent));
    WkAvsDrainBag(object);
    if (object->Peer) {
        AVS_TRACE(("host: AVStream dereference peer %p\n", object->Peer));
        ObDereferenceObject(object->Peer);
        AVS_TRACE(("host: AVStream peer released\n"));
    }
    WkAvsFree(object->Connect);
    WkAvsFree(object->PinDescriptorStorage);
    WkAvsFreeRequest(object->CloseReserve);
    if (object->Type == AvsPin) WkAvsFree(object->Public.Pin.ConnectionFormat);
    if (object->Type == AvsAllocator) WkAvsCloseAllocator(object);
    for (i = 0; i < object->LinkCount; ++i)
        if (object->Links[i].Buffer) {
            AVS_TRACE(("host: AVStream free link buffer %p\n", object->Links[i].Buffer));
            RtlFreeUnicodeString(&object->Links[i]);
            AVS_TRACE(("host: AVStream link buffer freed\n"));
        }
    WkAvsFree(object->Links);
    WkAvsFree(object->Reference.Buffer);
    WkAvsFree(object->CreateItem.SecurityDescriptor);
    if (object->Type == AvsDevice && object->Public.Device.PhysicalDeviceObject)
        ObDereferenceObject(object->Public.Device.PhysicalDeviceObject);
    object->Tag = 0;
    WkAvsFree(object);
    if (parent) WkAvsDereference(parent);
}

VOID WkAvsDereference(AVS_OBJECT *object)
{
    if (WkAvsAdjustRef(&object->RefLock, &object->Refs, -1) != 0) return;
    /* The last dispatch reference can be released at DISPATCH_LEVEL
     * after the FDO's removal. Bag teardown can acquire a mutex. */
    if (KeGetCurrentIrql() > PASSIVE_LEVEL) {
        ExInitializeWorkItem(&object->FreeWork, freeObject, object);
        ExQueueWorkItem(&object->FreeWork, DelayedWorkQueue);
    } else freeObject(object);
}

static AVS_OBJECT *newObject(AVS_TYPE type, AVS_OBJECT *parent)
{
    AVS_OBJECT *object = WkAvsAlloc(sizeof(*object));
    if (!object) return NULL;
    object->Tag = AVS_TAG;
    object->Type = type;
    object->Refs = 1;
    object->Parent = parent;
    object->Device = parent ? parent->Device : object;
    object->Filter = type == AvsFilter ? object : (parent ? parent->Filter : NULL);
    InitializeListHead(&object->Children);
    InitializeListHead(&object->Bag);
    InitializeListHead(&object->Events);
    InitializeListHead(&object->Requests);
    KeInitializeSpinLock(&object->RefLock);
    KeInitializeSpinLock(&object->EventLock);
    KeInitializeMutex(&object->Control, 0);
    KeInitializeMutex(&object->Processing, 0);
    if (type == AvsDevice) {
        InitializeListHead(&object->FilterInstances);
        KeInitializeMutex(&object->BagLock, 0);
        KeInitializeMutex(&object->Transition, 0);
        KeInitializeSpinLock(&object->PowerLock);
        KeInitializeSpinLock(&object->RemovalLock);
        InitializeListHead(&object->PowerQueue);
        KeInitializeEvent(&object->PowerReady, SynchronizationEvent, FALSE);
        KeInitializeEvent(&object->PowerIdle, NotificationEvent, FALSE);
        KeInitializeEvent(&object->PassIdle, NotificationEvent, TRUE);
        KeInitializeEvent(&object->StartIdle, NotificationEvent, TRUE);
        KeInitializeEvent(&object->CreateIdle, NotificationEvent, TRUE);
        KeInitializeEvent(&object->ControlIdle, NotificationEvent, TRUE);
        KeInitializeEvent(&object->ProcessingIdle, NotificationEvent, TRUE);
        InitializeListHead(&object->BagItems);
    }
    KeInitializeEvent(&object->Idle, NotificationEvent, TRUE);
    WkAvsInitStreaming(object);
    WkAvsInitClock(object);
    InitializeListHead(&object->AllocatorFrames);
    KeInitializeEvent(&object->Unlinked, NotificationEvent, FALSE);
    KeInitializeEvent(&object->EventsIdle, NotificationEvent, TRUE);
    if (parent) WkAvsReference(parent);
    switch (type) {
    case AvsDevice: object->Public.Device.Bag = object; break;
    case AvsFactory: object->Public.Factory.Bag = object; break;
    case AvsFilter: object->Public.Filter.Bag = object; break;
    case AvsPin: object->Public.Pin.Bag = object; break;
    default: break;
    }
    return object;
}

static VOID linkChild(AVS_OBJECT *object)
{
    InsertTailList(&object->Parent->Children, &object->Link);
    if (object->Type == AvsFilter)
        InsertTailList(&object->Device->FilterInstances, &object->FilterLink);
    object->Linked = TRUE;
}

VOID WkAvsScheduleClose(AVS_OBJECT *object)
{
    AVS_REQUEST *close = object->DelayedClose;
    if (!close || object->Active || !IsListEmpty(&object->Children)) return;
    object->DelayedClose = NULL;
    AVS_TRACE(("host: AVStream schedule close object %p request %p\n", object, close));
    ExInitializeWorkItem(&object->CloseWork, deferredClose, close);
    ExQueueWorkItem(&object->CloseWork, DelayedWorkQueue);
}

static VOID unlinkChild(AVS_OBJECT *object)
{
    if (object->Linked) {
        AVS_OBJECT *parent = object->Parent;
        RemoveEntryList(&object->Link);
        object->Linked = FALSE;
        if (object->Type == AvsFilter) {
            RemoveEntryList(&object->FilterLink);
            if (!parent->Linked && IsListEmpty(&parent->Children)) WkAvsDrainBag(parent);
        }
        WkAvsScheduleClose(parent);
        KeSetEvent(&object->Unlinked, IO_NO_INCREMENT, FALSE);
    }
}

static AVS_OBJECT *child(AVS_OBJECT *parent, PLIST_ENTRY link)
{
    return link == &parent->Children ? NULL : CONTAINING_RECORD(link, AVS_OBJECT, Link);
}

PVOID NTAPI KsGetFirstChild(PVOID publicObject)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    return object ? child(object, object->Children.Flink) : NULL;
}

PVOID NTAPI KsGetNextSibling(PVOID publicObject)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    return object && object->Linked ? child(object->Parent, object->Link.Flink) : NULL;
}

PVOID NTAPI KsGetParent(PVOID publicObject)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    return object ? object->Parent : NULL;
}

PVOID NTAPI KsGetObjectFromFileObject(PFILE_OBJECT file) { return WkAvsFromFile(file); }

PKSDEVICE NTAPI KsGetDevice(PVOID publicObject)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    return object ? &object->Device->Public.Device : NULL;
}

PKSFILTER NTAPI KsGetFilterFromIrp(PIRP irp)
{
    AVS_OBJECT *object = WkAvsFromIrp(irp);
    return object && object->Filter ? &object->Filter->Public.Filter : NULL;
}

PKSPIN NTAPI KsGetPinFromIrp(PIRP irp)
{
    AVS_OBJECT *object = WkAvsFromIrp(irp);
    return object && object->Type == AvsPin ? &object->Public.Pin : NULL;
}

PKSFILTER NTAPI KsPinGetParentFilter(PKSPIN pin)
{
    AVS_OBJECT *object = WkAvsObject(pin);
    return object && object->Type == AvsPin ? &object->Filter->Public.Filter : NULL;
}

static PKSPIN nextPin(AVS_OBJECT *object, ULONG id)
{
    for (; object; object = KsGetNextSibling(object))
        if (object->Type == AvsPin && object->Public.Pin.Id == id)
            return &object->Public.Pin;
    return NULL;
}

PKSPIN NTAPI KsFilterGetFirstChildPin(PKSFILTER filter, ULONG id)
{
    return nextPin(KsGetFirstChild(filter), id);
}

PKSPIN NTAPI KsPinGetNextSiblingPin(PKSPIN pin)
{
    return pin ? nextPin(KsGetNextSibling(pin), pin->Id) : NULL;
}

ULONG NTAPI KsFilterGetChildPinCount(PKSFILTER filter, ULONG id)
{
    ULONG count = 0;
    PKSPIN pin;
    for (pin = KsFilterGetFirstChildPin(filter, id); pin; pin = KsPinGetNextSiblingPin(pin)) ++count;
    return count;
}

VOID NTAPI KsAcquireControl(PVOID publicObject)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    if (object && object->Filter) WkAvsLock(&object->Filter->Control);
}

VOID NTAPI KsReleaseControl(PVOID publicObject)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    if (object && object->Filter) WkAvsUnlock(&object->Filter->Control);
}

VOID NTAPI KsAcquireDevice(PKSDEVICE device)
{
    AVS_OBJECT *object = WkAvsObject(device);
    if (object && object->Type == AvsDevice) WkAvsLock(&object->Control);
}

VOID NTAPI KsReleaseDevice(PKSDEVICE device)
{
    AVS_OBJECT *object = WkAvsObject(device);
    if (object && object->Type == AvsDevice) WkAvsUnlock(&object->Control);
}

static BOOLEAN topologyEnd(const KSFILTER_DESCRIPTOR *d, ULONG node, ULONG pin)
{
    return node == KSFILTER_NODE ? pin < d->PinDescriptorsCount : node < d->NodeDescriptorsCount;
}

static BOOLEAN connectionsValid(const KSFILTER_DESCRIPTOR *d, ULONG count,
                                const KSTOPOLOGY_CONNECTION *connections)
{
    ULONG i;
    if (!WkAvsArray(connections, count, sizeof(*connections), sizeof(*connections))) return FALSE;
    for (i = 0; i < count; ++i)
        if (!topologyEnd(d, connections[i].FromNode, connections[i].FromNodePin) ||
            !topologyEnd(d, connections[i].ToNode, connections[i].ToNodePin)) return FALSE;
    return TRUE;
}

static BOOLEAN validDescriptor(const KSFILTER_DESCRIPTOR *d)
{
    return d && d->Version == KSFILTER_DESCRIPTOR_VERSION &&
           WkAvsArray(d->PinDescriptors, d->PinDescriptorsCount, d->PinDescriptorSize, sizeof(KSPIN_DESCRIPTOR_EX)) &&
           WkAvsArray(d->NodeDescriptors, d->NodeDescriptorsCount, d->NodeDescriptorSize, sizeof(KSNODE_DESCRIPTOR)) &&
           WkAvsArray(d->Categories, d->CategoriesCount, sizeof(GUID), sizeof(GUID)) &&
           connectionsValid(d, d->ConnectionsCount, d->Connections);
}

const KSPIN_DESCRIPTOR_EX *WkAvsPinDescriptor(AVS_OBJECT *filter, ULONG id)
{
    const KSFILTER_DESCRIPTOR *d = filter->Public.Filter.Descriptor;
    if (!d || id >= d->PinDescriptorsCount ||
        !WkAvsArray(d->PinDescriptors, d->PinDescriptorsCount, d->PinDescriptorSize, sizeof(KSPIN_DESCRIPTOR_EX)))
        return NULL;
    return (const KSPIN_DESCRIPTOR_EX *)((const UCHAR *)d->PinDescriptors + id * d->PinDescriptorSize);
}

const KSNODE_DESCRIPTOR *WkAvsNodeDescriptor(AVS_OBJECT *filter, ULONG id)
{
    const KSFILTER_DESCRIPTOR *d = filter->Public.Filter.Descriptor;
    if (!d || id >= d->NodeDescriptorsCount ||
        !WkAvsArray(d->NodeDescriptors, d->NodeDescriptorsCount, d->NodeDescriptorSize, sizeof(KSNODE_DESCRIPTOR)))
        return NULL;
    return (const KSNODE_DESCRIPTOR *)((const UCHAR *)d->NodeDescriptors + id * d->NodeDescriptorSize);
}

NTSTATUS NTAPI KsFilterAddTopologyConnections(PKSFILTER filter, ULONG count,
                                              const KSTOPOLOGY_CONNECTION * const connections)
{
    AVS_OBJECT *object = WkAvsObject(filter);
    KSFILTER_DESCRIPTOR *d;
    PVOID copy;
    ULONG oldBytes, bytes;
    NTSTATUS status;
    if (!object || object->Type != AvsFilter) return STATUS_INVALID_PARAMETER;
    WkAvsLock(&object->Control);
    status = _KsEdit(filter->Bag, (PVOID *)&filter->Descriptor, sizeof(*d), sizeof(*d), AVS_TAG);
    if (NT_SUCCESS(status)) {
        d = (KSFILTER_DESCRIPTOR *)filter->Descriptor;
        if (!connectionsValid(d, count, connections) ||
            count > AVS_MAX_BUFFER / sizeof(*connections) - d->ConnectionsCount) status = STATUS_INVALID_PARAMETER;
        else if (count) {
            oldBytes = d->ConnectionsCount * sizeof(*connections);
            bytes = count * sizeof(*connections);
            copy = (PVOID)d->Connections;
            status = _KsEdit(filter->Bag, &copy, oldBytes + bytes, oldBytes, AVS_TAG);
            if (NT_SUCCESS(status)) {
                RtlCopyMemory((PUCHAR)copy + oldBytes, connections, bytes);
                d->Connections = copy;
                d->ConnectionsCount += count;
            }
        }
    }
    WkAvsUnlock(&object->Control);
    return status;
}

NTSTATUS NTAPI KsFilterCreatePinFactory(PKSFILTER filter, const KSPIN_DESCRIPTOR_EX * const pin, PULONG id)
{
    AVS_OBJECT *object = WkAvsObject(filter);
    KSFILTER_DESCRIPTOR *d;
    ULONG oldBytes, stride;
    KSPIN_DESCRIPTOR_EX initial;
    PVOID copy;
    NTSTATUS status;
    if (!object || object->Type != AvsFilter || !pin || !id) return STATUS_INVALID_PARAMETER;
    WkAvsLock(&object->Control);
    stride = filter->Descriptor->PinDescriptorSize;
    if (stride < sizeof(*pin) || (stride & 3)) status = STATUS_INVALID_PARAMETER;
    else if (filter->Descriptor->PinDescriptorsCount >= AVS_MAX_BUFFER / stride)
        status = STATUS_INTEGER_OVERFLOW;
    else status = _KsEdit(filter->Bag, (PVOID *)&filter->Descriptor, sizeof(*d), sizeof(*d), AVS_TAG);
    if (NT_SUCCESS(status)) {
        d = (KSFILTER_DESCRIPTOR *)filter->Descriptor;
        oldBytes = d->PinDescriptorsCount * stride;
        copy = (PVOID)d->PinDescriptors;
        initial = *pin; /* The source can be in the array that _KsEdit replaces. */
        status = _KsEdit(filter->Bag, &copy, oldBytes + stride, oldBytes, AVS_TAG);
        if (NT_SUCCESS(status)) {
            /* The API supplies a base descriptor. _KsEdit zeroes any new tail. */
            RtlCopyMemory((PUCHAR)copy + oldBytes, &initial, sizeof(initial));
            d->PinDescriptors = copy;
            *id = d->PinDescriptorsCount++;
        }
    }
    WkAvsUnlock(&object->Control);
    return status;
}

static NTSTATUS setFactory(AVS_OBJECT *factory, BOOLEAN enable)
{
    ULONG i;
    NTSTATUS status = STATUS_SUCCESS;
    const KSFILTER_DESCRIPTOR *d = factory->Public.Factory.FilterDescriptor;
    if (factory->Enabled == enable) return STATUS_SUCCESS;
    for (i = 0; i < factory->LinkCount; ++i) {
        UNICODE_STRING *link = &factory->Links[i];
        NTSTATUS one;
        if (enable && !link->Buffer) {
            one = AvsRegister(factory->Device->Public.Device.PhysicalDeviceObject, &d->Categories[i],
                              &factory->Reference, link);
            WkAvsTraceValue("AVStream: category Data1=0x", d->Categories[i].Data1);
            WkAvsTraceValue("AVStream: IoRegisterDeviceInterface NTSTATUS=0x", one);
            if (!NT_SUCCESS(one)) { status = one; break; }
        }
        if (!enable) WkAvsTraceValue("AVStream: disabling interface category Data1=0x", d->Categories[i].Data1);
        one = AvsEnable(link, enable);
        if (enable) WkAvsTraceValue("AVStream: IoSetDeviceInterfaceState NTSTATUS=0x", one);
        else WkAvsTraceValue("AVStream: interface disable NTSTATUS=0x", one);
        if (!NT_SUCCESS(one)) {
            status = one;
            if (enable) break;
        }
    }
    if (enable && !NT_SUCCESS(status)) {
        while (i) AvsEnable(&factory->Links[--i], FALSE);
        return status;
    }
    factory->Enabled = enable;
    return status;
}

NTSTATUS NTAPI KsFilterFactorySetDeviceClassesState(PKSFILTERFACTORY factory, BOOLEAN enable)
{
    AVS_OBJECT *object = WkAvsObject(factory);
    NTSTATUS status;
    if (!object || object->Type != AvsFactory) return STATUS_INVALID_PARAMETER;
    WkAvsLock(&object->Device->Control);
    status = enable && !object->Device->Public.Device.Started ? STATUS_DEVICE_NOT_READY : setFactory(object, enable);
    WkAvsUnlock(&object->Device->Control);
    return status;
}

static NTSTATUS copyReference(AVS_OBJECT *factory, PWCHAR reference, const GUID *guid)
{
    UNICODE_STRING ref;
    WCHAR text[39];
    if (!reference && guid) {
        static const WCHAR digits[] = L"0123456789ABCDEF";
        UCHAR ordered[16];
        ULONG i, at = 0;
        ordered[0] = (UCHAR)(guid->Data1 >> 24);
        ordered[1] = (UCHAR)(guid->Data1 >> 16);
        ordered[2] = (UCHAR)(guid->Data1 >> 8);
        ordered[3] = (UCHAR)guid->Data1;
        ordered[4] = (UCHAR)(guid->Data2 >> 8);
        ordered[5] = (UCHAR)guid->Data2;
        ordered[6] = (UCHAR)(guid->Data3 >> 8);
        ordered[7] = (UCHAR)guid->Data3;
        RtlCopyMemory(ordered + 8, guid->Data4, 8);
        text[at++] = L'{';
        for (i = 0; i < sizeof(ordered); ++i) {
            if (i == 4 || i == 6 || i == 8 || i == 10) text[at++] = L'-';
            text[at++] = digits[ordered[i] >> 4];
            text[at++] = digits[ordered[i] & 15];
        }
        text[at++] = L'}';
        text[at] = 0;
        reference = text;
    }
    RtlInitUnicodeString(&ref, reference ? reference : (PWCHAR)defaultRef);
    if (!ref.Length || ref.Length > 504) return STATUS_OBJECT_NAME_INVALID;
    factory->Reference.Buffer = ExAllocatePool(PagedPool, ref.Length + sizeof(WCHAR));
    if (!factory->Reference.Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(factory->Reference.Buffer, ref.Buffer, ref.Length);
    factory->Reference.Buffer[ref.Length / sizeof(WCHAR)] = 0;
    factory->Reference.Length = ref.Length;
    factory->Reference.MaximumLength = (USHORT)(ref.Length + sizeof(WCHAR));
    return STATUS_SUCCESS;
}

static NTSTATUS newFactory(AVS_OBJECT *device, const KSFILTER_DESCRIPTOR *descriptor,
                           PWCHAR reference, PSECURITY_DESCRIPTOR security, ULONG flags,
                           PFNKSFILTERFACTORYPOWER sleep, PFNKSFILTERFACTORYPOWER wake,
                           PKSFILTERFACTORY *result)
{
    AVS_OBJECT *factory, *other;
    NTSTATUS status;
    if (!validDescriptor(descriptor) ||
        ((flags & KSCREATE_ITEM_WILDCARD) && (flags & KSCREATE_ITEM_NOPARAMETERS))) return STATUS_INVALID_PARAMETER;
    factory = newObject(AvsFactory, device);
    if (!factory) return STATUS_INSUFFICIENT_RESOURCES;
    status = copyReference(factory, reference, descriptor->ReferenceGuid);
    if (!NT_SUCCESS(status)) goto failure;
    for (other = KsGetFirstChild(device); other; other = KsGetNextSibling(other)) {
        if (RtlEqualUnicodeString(&other->Reference, &factory->Reference, TRUE) ||
            (other->CreateItem.Flags & flags & KSCREATE_ITEM_WILDCARD)) {
            status = STATUS_OBJECT_NAME_COLLISION;
            goto failure;
        }
    }
    if (descriptor->CategoriesCount) {
        factory->Links = WkAvsAlloc(descriptor->CategoriesCount * sizeof(*factory->Links));
        if (!factory->Links) { status = STATUS_INSUFFICIENT_RESOURCES; goto failure; }
        factory->LinkCount = descriptor->CategoriesCount;
    }
    factory->Public.Factory.FilterDescriptor = descriptor;
    factory->CreateItem.Create = dispatchCreate;
    factory->CreateItem.Context = factory;
    factory->CreateItem.ObjectClass = factory->Reference;
    factory->CreateItem.Flags = flags;
    factory->Sleep = sleep;
    factory->Wake = wake;
    factory->AddedDuringStart = device->Starting;
    if (device->Removing) { status = STATUS_DELETE_PENDING; goto failure; }
    if (device->Public.Device.Started) {
        status = setFactory(factory, TRUE);
        if (!NT_SUCCESS(status)) goto failure;
    }
    factory->CreateItem.SecurityDescriptor = security;
    linkChild(factory);
    if (result) *result = &factory->Public.Factory;
    return STATUS_SUCCESS;
failure:
    WkAvsDereference(factory);
    return status;
}

static AVS_OBJECT *referenceDevice(PDEVICE_OBJECT fdo)
{
    AVS_FDO *ext;
    AVS_OBJECT *object;
    KIRQL old;
    if (!fdo || !fdo->DeviceExtension || fdo->DriverObject->MajorFunction[IRP_MJ_CREATE] != dispatchCreate) return NULL;
    ext = fdo->DeviceExtension;
    KeAcquireSpinLock(&ext->Lock, &old);
    object = ext->Object;
    if (object) WkAvsReference(object);
    KeReleaseSpinLock(&ext->Lock, old);
    return object;
}

NTSTATUS NTAPI KsCreateFilterFactory(PDEVICE_OBJECT fdo, const KSFILTER_DESCRIPTOR *descriptor,
                                     PWCHAR reference, PSECURITY_DESCRIPTOR security, ULONG flags,
                                     PFNKSFILTERFACTORYPOWER sleep, PFNKSFILTERFACTORYPOWER wake,
                                     PKSFILTERFACTORY *result)
{
    AVS_OBJECT *device = referenceDevice(fdo);
    NTSTATUS status;
    if (result) *result = NULL;
    if (!device) return STATUS_INVALID_DEVICE_STATE;
    WkAvsLock(&device->Control);
    status = newFactory(device, descriptor, reference, security, flags, sleep, wake, result);
    WkAvsUnlock(&device->Control);
    WkAvsDereference(device);
    return status;
}

static VOID removeFactory(AVS_OBJECT *factory)
{
    setFactory(factory, FALSE);
    unlinkChild(factory);
    WkAvsDereference(factory);
}

NTSTATUS NTAPI KsFreeObjectCreateItemsByContext(KSDEVICE_HEADER header, PVOID context)
{
    AVS_OBJECT *device = WkAvsObject(header), *factory, *next;
    NTSTATUS status = STATUS_NOT_FOUND;
    if (!device || device->Type != AvsDevice) return STATUS_INVALID_PARAMETER;
    WkAvsLock(&device->Control);
    for (factory = KsGetFirstChild(device); factory; factory = next) {
        next = KsGetNextSibling(factory);
        if (factory == context || factory->Public.Factory.Context == context) {
            removeFactory(factory);
            status = STATUS_SUCCESS;
        }
    }
    WkAvsUnlock(&device->Control);
    return status;
}

NTSTATUS NTAPI KsFilterFactoryUpdateCacheData(PKSFILTERFACTORY factory, const KSFILTER_DESCRIPTOR *desc)
{
    AVS_OBJECT *object = WkAvsObject(factory);
    NTSTATUS status;
    if (!object || object->Type != AvsFactory) return STATUS_INVALID_PARAMETER;
    WkAvsLock(&object->Device->Control);
    if (!desc) desc = factory->FilterDescriptor;
    status = validDescriptor(desc) && object->Enabled && desc->CategoriesCount == object->LinkCount ?
             WkAvsUpdateCache(object, desc) : STATUS_INVALID_PARAMETER;
    WkAvsUnlock(&object->Device->Control);
    return status;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI KsInitializeDriver(PDRIVER_OBJECT driver, PUNICODE_STRING path,
                                  const KSDEVICE_DESCRIPTOR *descriptor)
{
    AVS_DRIVER *extension = NULL;
    NTSTATUS status;
    (void)path;
    WkAvsTrace("AVStream: KsInitializeDriver\r\n");
    if (!driver || !driver->DriverExtension) {
        WkAvsTrace("AVStream: KsInitializeDriver missing driver extension\r\n");
        return STATUS_INVALID_PARAMETER;
    }
    if (!descriptor) descriptor = &defaultDevice;
    WkAvsTraceValue("AVStream: device descriptor version=0x", descriptor->Version);
    /* XP's ks.h documents version zero. The later KSDEVICE_DESCRIPTOR
     * contract lets an early provider ignore version 2's Flags tail. */
    if (descriptor->Version != 0 && descriptor->Version != KSDEVICE_DESCRIPTOR_VERSION &&
        descriptor->Version != KSDEVICE_DESCRIPTOR_VERSION_2) return STATUS_INVALID_PARAMETER;
    if (!WkAvsArray(descriptor->FilterDescriptors, descriptor->FilterDescriptorsCount,
                    sizeof(PVOID), sizeof(PVOID))) {
        WkAvsTraceValue("AVStream: invalid device filter array count=0x", descriptor->FilterDescriptorsCount);
        return STATUS_INVALID_PARAMETER;
    }
    status = AvsAllocateDriver(driver, (PVOID)KsInitializeDriver, sizeof(*extension), (PVOID *)&extension);
    if (!NT_SUCCESS(status)) {
        WkAvsTraceValue("AVStream: driver extension allocation NTSTATUS=0x", status);
        return status;
    }
    extension->Descriptor = descriptor;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    driver->MajorFunction[IRP_MJ_CREATE] = dispatchCreate;
    driver->MajorFunction[IRP_MJ_CLEANUP] = dispatchCleanup;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatchClose;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = dispatchControl;
    driver->MajorFunction[IRP_MJ_READ] = dispatchControl;
    driver->MajorFunction[IRP_MJ_WRITE] = dispatchControl;
    driver->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    driver->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = dispatchPass;
    driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = dispatchPass;
    WkAvsTrace("AVStream: KsInitializeDriver completed\r\n");
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    AVS_DRIVER *extension = AvsGetDriver(driver, (PVOID)KsInitializeDriver);
    AVS_OBJECT *device;
    PDEVICE_OBJECT fdo;
    AVS_FDO *ext;
    PKSDEVICE ks;
    NTSTATUS status;
    ULONG i;
    WkAvsTrace("AVStream: AddDevice\r\n");
    if (!extension || !pdo) return STATUS_INVALID_PARAMETER;
    device = newObject(AvsDevice, NULL);
    if (!device) return STATUS_INSUFFICIENT_RESOURCES;
    ks = &device->Public.Device;
    ks->Descriptor = extension->Descriptor;
    ks->SystemPowerState = PowerSystemWorking;
    ks->DevicePowerState = PowerDeviceD0;
    status = ObReferenceObjectByPointer(pdo, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) goto failure;
    ks->PhysicalDeviceObject = pdo;
    status = AvsCreateDevice(driver, sizeof(*ext), NULL, FILE_DEVICE_KS, 0, FALSE, &fdo);
    if (!NT_SUCCESS(status)) goto failure;
    ks->FunctionalDeviceObject = fdo;
    ext = fdo->DeviceExtension;
    KeInitializeSpinLock(&ext->Lock);
    ext->Object = device;
    ks->NextDeviceObject = AvsAttach(fdo, pdo);
    if (!ks->NextDeviceObject) { status = STATUS_NO_SUCH_DEVICE; goto failure; }
    for (i = 0; i < ks->Descriptor->FilterDescriptorsCount; ++i) {
        status = newFactory(device, ks->Descriptor->FilterDescriptors[i], NULL, NULL, 0, NULL, NULL, NULL);
        if (!NT_SUCCESS(status)) goto failure;
    }
    if (!startPowerThread(device)) { status = STATUS_INSUFFICIENT_RESOURCES; goto failure; }
    if (ks->Descriptor->Dispatch && ks->Descriptor->Dispatch->Add) {
        status = ks->Descriptor->Dispatch->Add(ks);
        if (!NT_SUCCESS(status)) {
            stopPowerThread(device);
            KeWaitForSingleObject(&device->PowerIdle, Executive, KernelMode, FALSE, NULL);
            goto failure;
        }
    }
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    WkAvsTrace("AVStream: AddDevice completed\r\n");
    return STATUS_SUCCESS;
failure:
    WkAvsTraceValue("AVStream: AddDevice failed NTSTATUS=0x", status);
    while (!IsListEmpty(&device->Children)) removeFactory(KsGetFirstChild(device));
    if (ks->NextDeviceObject) AvsDetach(ks->NextDeviceObject);
    if (ks->FunctionalDeviceObject) AvsDeleteDevice(ks->FunctionalDeviceObject);
    WkAvsDereference(device);
    return status;
}

static NTSTATUS NTAPI lowerDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS lowerSync(PDEVICE_OBJECT lower, PIRP irp, BOOLEAN power)
{
    KEVENT done;
    NTSTATUS status;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, lowerDone, &done, TRUE, TRUE, TRUE);
    status = power ? AvsPowerCall(lower, irp) : IoCallDriver(lower, irp);
    if (status == STATUS_PENDING) KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    return irp->IoStatus.Status;
}

static NTSTATUS passIrp(AVS_OBJECT *device, PIRP irp, BOOLEAN power)
{
    KIRQL old;
    NTSTATUS status;
    BOOLEAN admitted;
    KeAcquireSpinLock(&device->PowerLock, &old);
    admitted = !device->PassClosed;
    if (admitted && !device->PassCalls++) KeResetEvent(&device->PassIdle);
    KeReleaseSpinLock(&device->PowerLock, old);
    if (!admitted) return WkAvsComplete(irp, STATUS_DELETE_PENDING);
    IoSkipCurrentIrpStackLocation(irp);
    status = power ? AvsPowerCall(device->Public.Device.NextDeviceObject, irp) :
                     IoCallDriver(device->Public.Device.NextDeviceObject, irp);
    KeAcquireSpinLock(&device->PowerLock, &old);
    if (!--device->PassCalls) KeSetEvent(&device->PassIdle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&device->PowerLock, old);
    return status;
}

static NTSTATUS NTAPI dispatchPass(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *device = referenceDevice(fdo);
    NTSTATUS status;
    if (!device) return WkAvsComplete(irp, STATUS_DELETE_PENDING);
    status = passIrp(device, irp, FALSE);
    WkAvsDereference(device);
    return status;
}

BOOLEAN WkAvsDeviceReady(AVS_OBJECT *device)
{
    return device->Public.Device.Started && !device->Quiescing && !device->Removing &&
           !device->Surprise && !device->QueryStop && !device->QueryRemove;
}

VOID WkAvsCreateDone(AVS_OBJECT *device)
{
    WkAvsLock(&device->Control);
    if (!--device->Creates) KeSetEvent(&device->CreateIdle, IO_NO_INCREMENT, FALSE);
    WkAvsUnlock(&device->Control);
}

VOID WkAvsControlDone(AVS_OBJECT *device)
{
    WkAvsLock(&device->Control);
    if (!--device->Controls) KeSetEvent(&device->ControlIdle, IO_NO_INCREMENT, FALSE);
    WkAvsUnlock(&device->Control);
}

/* The device control mutex closes file admission. The spin lock closes
 * processing admission without taking a mutex under a processing mutex. */
static VOID setProcessing(AVS_OBJECT *device, BOOLEAN open)
{
    KIRQL old;
    KeAcquireSpinLock(&device->PowerLock, &old);
    device->ProcessingOpen = open;
    KeReleaseSpinLock(&device->PowerLock, old);
}

static VOID updateProcessing(AVS_OBJECT *device)
{
    setProcessing(device, WkAvsDeviceReady(device));
}

static VOID resumePins(AVS_OBJECT *parent)
{
    AVS_OBJECT *object;
    for (object = KsGetFirstChild(parent); object; object = KsGetNextSibling(object)) {
        if (object->Type == AvsPin && object->File) WkAvsTriggerPin(object);
        resumePins(object);
    }
}

static VOID setQuiescing(AVS_OBJECT *device, BOOLEAN quiescing)
{
    WkAvsLock(&device->Control);
    device->Quiescing = quiescing;
    updateProcessing(device);
    if (!quiescing && WkAvsDeviceReady(device)) resumePins(device);
    WkAvsUnlock(&device->Control);
}

static VOID resetWalk(AVS_OBJECT *parent)
{
    AVS_OBJECT *object;
    for (object = KsGetFirstChild(parent); object; object = KsGetNextSibling(object)) {
        object->RundownSeen = FALSE;
        resetWalk(object);
    }
}

static AVS_OBJECT *nextRundown(AVS_OBJECT *parent)
{
    AVS_OBJECT *object, *found;
    for (object = KsGetFirstChild(parent); object; object = KsGetNextSibling(object)) {
        found = nextRundown(object);
        if (found) return found;
        if (object->Filter && !object->RundownSeen) return object;
    }
    return NULL;
}

typedef enum { AvsCancel, AvsDrain, AvsPause, AvsResume } AVS_RUNDOWN;

static VOID powerPin(AVS_OBJECT *object, BOOLEAN wake)
{
    PKSPIN pin = &object->Public.Pin;
    const KSPIN_DISPATCH *dispatch = pin->Descriptor->Dispatch;
    KSSTATE target = wake ? pin->ClientState : KSSTATE_PAUSE;
    NTSTATUS status;
    if (!object->File || object->Cleaning || pin->DeviceState == target ||
        (!wake && pin->DeviceState != KSSTATE_RUN)) return;
    status = dispatch && dispatch->SetDeviceState ?
        dispatch->SetDeviceState(pin, target, pin->DeviceState) : STATUS_SUCCESS;
    if (NT_SUCCESS(status) && status != STATUS_PENDING) {
        pin->DeviceState = target;
        WkAvsClockState(object, target);
    }
}

/* Each pass takes a reference before leaving the tree lock. File cleanup
 * and close may unlink objects while cancellation and callbacks run. */
static VOID rundown(AVS_OBJECT *device, AVS_RUNDOWN action)
{
    AVS_OBJECT *object;
    PLIST_ENTRY link;
    WkAvsLock(&device->Control);
    for (link = device->FilterInstances.Flink; link != &device->FilterInstances; link = link->Flink) {
        object = CONTAINING_RECORD(link, AVS_OBJECT, FilterLink);
        object->RundownSeen = FALSE;
        resetWalk(object);
    }
    for (;;) {
        object = NULL;
        for (link = device->FilterInstances.Flink; link != &device->FilterInstances; link = link->Flink) {
            AVS_OBJECT *filter = CONTAINING_RECORD(link, AVS_OBJECT, FilterLink);
            object = nextRundown(filter);
            if (!object && !filter->RundownSeen) object = filter;
            if (object) break;
        }
        if (!object) break;
        object->RundownSeen = TRUE;
        WkAvsReference(object);
        WkAvsUnlock(&device->Control);
        if (action == AvsCancel) WkAvsCancelRequests(object);
        else if (action == AvsDrain) KeWaitForSingleObject(&object->Idle, Executive, KernelMode, FALSE, NULL);
        else if (object->Type == AvsPin) {
            WkAvsLock(&device->Control);
            if (!device->Removing && !device->Surprise) {
                WkAvsLock(&object->Filter->Control);
                powerPin(object, (BOOLEAN)(action == AvsResume));
                WkAvsUnlock(&object->Filter->Control);
            }
            WkAvsUnlock(&device->Control);
        }
        WkAvsDereference(object);
        WkAvsLock(&device->Control);
    }
    WkAvsUnlock(&device->Control);
}

static VOID quiesce(AVS_OBJECT *device)
{
    setQuiescing(device, TRUE);
    rundown(device, AvsCancel);
    KeWaitForSingleObject(&device->ProcessingIdle, Executive, KernelMode, FALSE, NULL);
    rundown(device, AvsCancel);
    KeWaitForSingleObject(&device->CreateIdle, Executive, KernelMode, FALSE, NULL);
    KeWaitForSingleObject(&device->ControlIdle, Executive, KernelMode, FALSE, NULL);
}

static VOID stopFactories(AVS_OBJECT *device)
{
    AVS_OBJECT *factory;
    device->Public.Device.Started = FALSE;
    for (factory = KsGetFirstChild(device); factory; factory = KsGetNextSibling(factory))
        setFactory(factory, FALSE);
}

static NTSTATUS finishStart(AVS_REQUEST *request, NTSTATUS status)
{
    AVS_OBJECT *device = request->Object, *factory, *next;
    PKSDEVICE ks = &device->Public.Device;
    WkAvsLock(&device->Control);
    if (device->Removing || device->Surprise) status = STATUS_DELETE_PENDING;
    for (factory = KsGetFirstChild(device); NT_SUCCESS(status) && factory; factory = KsGetNextSibling(factory))
        status = setFactory(factory, TRUE);
    ks->Started = NT_SUCCESS(status);
    if (ks->Started && ks->Descriptor->Dispatch && ks->Descriptor->Dispatch->PostStart)
        status = ks->Descriptor->Dispatch->PostStart(ks);
    if (status == STATUS_PENDING) status = STATUS_INVALID_DEVICE_STATE;
    if (!NT_SUCCESS(status)) stopFactories(device);
    for (factory = KsGetFirstChild(device); factory; factory = next) {
        next = KsGetNextSibling(factory);
        if (factory->AddedDuringStart && !NT_SUCCESS(status)) removeFactory(factory);
        else factory->AddedDuringStart = FALSE;
    }
    device->Starting = FALSE;
    device->QueryStop = device->QueryRemove = FALSE;
    device->Quiescing = ks->DevicePowerState != PowerDeviceD0;
    updateProcessing(device);
    if (WkAvsDeviceReady(device)) resumePins(device);
    KeSetEvent(&device->StartIdle, IO_NO_INCREMENT, FALSE);
    WkAvsUnlock(&device->Control);
    WkAvsTraceValue("AVStream: StartDevice completed NTSTATUS=0x", status);
    return status;
}

/* Roll back a query even when the lower driver rejects the matching cancel.
 * The lower failure is still the status returned to PnP. */
static VOID cancelQuery(AVS_OBJECT *device, PIRP irp, BOOLEAN stop)
{
    PKSDEVICE ks = &device->Public.Device;
    const KSDEVICE_DISPATCH *d = ks->Descriptor->Dispatch;
    PFNKSDEVICEIRPVOID cancel = d ? (stop ? d->CancelStop : d->CancelRemove) : NULL;
    WkAvsLock(&device->Control);
    if (cancel) {
        PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
        UCHAR minor = stack->MinorFunction;
        /* A rejected query has no separate cancel IRP from PnP. */
        stack->MinorFunction = stop ? IRP_MN_CANCEL_STOP_DEVICE : IRP_MN_CANCEL_REMOVE_DEVICE;
        cancel(ks, irp);
        stack->MinorFunction = minor;
    }
    if (stop) device->QueryStop = FALSE;
    else device->QueryRemove = FALSE;
    updateProcessing(device);
    if (WkAvsDeviceReady(device)) resumePins(device);
    WkAvsUnlock(&device->Control);
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *device = referenceDevice(fdo);
    PKSDEVICE ks;
    const KSDEVICE_DISPATCH *d;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
    UCHAR minor = stack->MinorFunction;
    if (minor == IRP_MN_SURPRISE_REMOVAL) WkAvsTrace("AVStream: SURPRISE_REMOVAL dispatch entered\r\n");
    if (minor == IRP_MN_REMOVE_DEVICE) WkAvsTrace("AVStream: REMOVE_DEVICE dispatch entered\r\n");
    if (!device) return WkAvsComplete(irp, STATUS_DELETE_PENDING);
    ks = &device->Public.Device;
    d = ks->Descriptor->Dispatch;
    if (minor == IRP_MN_REMOVE_DEVICE || minor == IRP_MN_SURPRISE_REMOVAL) {
        KIRQL old;
        WkAvsLock(&device->Control);
        if (device->Removing || (device->Surprise && minor == IRP_MN_SURPRISE_REMOVAL)) {
            WkAvsUnlock(&device->Control);
            WkAvsDereference(device);
            return WkAvsComplete(irp, STATUS_DELETE_PENDING);
        }
        /* Control serializes PnP and admission. Stream completion needs
         * this one-way state without waiting for the device mutex. */
        KeAcquireSpinLock(&device->RemovalLock, &old);
        if (minor == IRP_MN_REMOVE_DEVICE) device->Removing = TRUE;
        else device->Surprise = TRUE;
        KeReleaseSpinLock(&device->RemovalLock, old);
        updateProcessing(device);
        WkAvsUnlock(&device->Control);
    }
    if (minor == IRP_MN_REMOVE_DEVICE) {
        stopPowerThread(device);
        KeWaitForSingleObject(&device->PowerIdle, Executive, KernelMode, FALSE, NULL);
    }
    WkAvsLock(&device->Transition);
    KeWaitForSingleObject(&device->StartIdle, Executive, KernelMode, FALSE, NULL);
    if ((device->Removing && minor != IRP_MN_REMOVE_DEVICE) ||
        (device->Surprise && minor != IRP_MN_SURPRISE_REMOVAL && minor != IRP_MN_REMOVE_DEVICE)) {
        status = STATUS_DELETE_PENDING;
        goto complete;
    }
    switch (minor) {
    case IRP_MN_START_DEVICE:
        WkAvsTrace("AVStream: StartDevice\r\n");
    {
        AVS_REQUEST *request = NULL;
        status = lowerSync(ks->NextDeviceObject, irp, FALSE);
        WkAvsTraceValue("AVStream: lower START NTSTATUS=0x", status);
        if (!NT_SUCCESS(status)) break;
        WkAvsLock(&device->Control);
        if (device->Removing || device->Surprise) status = STATUS_DELETE_PENDING;
        else if (device->Starting) status = STATUS_DEVICE_BUSY;
        else {
            request = WkAvsNewRequest(device, irp, finishStart);
            if (!request) status = STATUS_INSUFFICIENT_RESOURCES;
            else {
                device->Starting = TRUE;
                KeResetEvent(&device->StartIdle);
                if (d && d->Start) {
                    status = d->Start(ks, request->Inner,
                        stack->Parameters.StartDevice.AllocatedResourcesTranslated,
                        stack->Parameters.StartDevice.AllocatedResources);
                    WkAvsTraceValue("AVStream: minidriver START NTSTATUS=0x", status);
                }
            }
        }
        WkAvsUnlock(&device->Control);
        if (!request) break;
        WkAvsUnlock(&device->Transition);
        WkAvsDereference(device);
        return WkAvsReturnRequest(request, status);
    }
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
        WkAvsLock(&device->Control);
        if (minor == IRP_MN_QUERY_STOP_DEVICE && d && d->QueryStop) status = d->QueryStop(ks, irp);
        if (minor == IRP_MN_QUERY_REMOVE_DEVICE && d && d->QueryRemove) status = d->QueryRemove(ks, irp);
        if (status == STATUS_PENDING) status = STATUS_INVALID_DEVICE_STATE;
        if (!NT_SUCCESS(status)) {
            WkAvsUnlock(&device->Control);
            break;
        }
        if (minor == IRP_MN_QUERY_STOP_DEVICE) device->QueryStop = TRUE;
        else device->QueryRemove = TRUE;
        updateProcessing(device);
        WkAvsUnlock(&device->Control);
        irp->IoStatus.Status = STATUS_SUCCESS;
        status = lowerSync(ks->NextDeviceObject, irp, FALSE);
        if (!NT_SUCCESS(status)) cancelQuery(device, irp, (BOOLEAN)(minor == IRP_MN_QUERY_STOP_DEVICE));
        break;
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
        irp->IoStatus.Status = STATUS_SUCCESS;
        status = lowerSync(ks->NextDeviceObject, irp, FALSE);
        cancelQuery(device, irp, (BOOLEAN)(minor == IRP_MN_CANCEL_STOP_DEVICE));
        break;
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
    case IRP_MN_REMOVE_DEVICE:
    {
        AVS_OBJECT *factory, *next;
        WkAvsLock(&device->Control);
        stopFactories(device);
        updateProcessing(device);
        WkAvsUnlock(&device->Control);

        quiesce(device);
        if (minor == IRP_MN_REMOVE_DEVICE) WkAvsTrace("AVStream: REMOVE_DEVICE quiesced\r\n");
        if (d) {
            if (minor == IRP_MN_STOP_DEVICE && d->Stop) d->Stop(ks, irp);
            if (minor == IRP_MN_SURPRISE_REMOVAL && d->SurpriseRemoval) d->SurpriseRemoval(ks, irp);
        }
        if (minor != IRP_MN_STOP_DEVICE) cleanDevice(device);
        rundown(device, AvsDrain);
        /* KSFILTERFACTORY's PnP lifetime includes the device Remove
         * callback. The interfaces and file instances are already closed. */
        if (minor == IRP_MN_REMOVE_DEVICE && d && d->Remove) {
            WkAvsTrace("AVStream: minidriver Remove entered\r\n");
            d->Remove(ks, irp);
            WkAvsTrace("AVStream: minidriver Remove returned\r\n");
        }
        WkAvsLock(&device->Control);
        for (factory = KsGetFirstChild(device); factory; factory = next) {
            next = KsGetNextSibling(factory);
            if (minor == IRP_MN_REMOVE_DEVICE) WkAvsDrainBag(factory);
            if (minor == IRP_MN_REMOVE_DEVICE || (minor == IRP_MN_STOP_DEVICE &&
                (factory->CreateItem.Flags & KSCREATE_ITEM_FREEONSTOP) && IsListEmpty(&factory->Children)))
                removeFactory(factory);
        }
        WkAvsUnlock(&device->Control);
        if (minor == IRP_MN_REMOVE_DEVICE) {
            WkAvsDrainBag(device);
            WkAvsTrace("AVStream: removal bags drained\r\n");
        }
        if (minor != IRP_MN_STOP_DEVICE) {
            KIRQL old;
            KeAcquireSpinLock(&device->PowerLock, &old);
            device->PassClosed = TRUE;
            KeReleaseSpinLock(&device->PowerLock, old);
            KeWaitForSingleObject(&device->PassIdle, Executive, KernelMode, FALSE, NULL);
        }
        irp->IoStatus.Status = STATUS_SUCCESS;
        if (minor == IRP_MN_REMOVE_DEVICE) WkAvsTrace("AVStream: lower REMOVE_DEVICE entered\r\n");
        status = lowerSync(ks->NextDeviceObject, irp, FALSE);
        if (minor == IRP_MN_SURPRISE_REMOVAL)
            WkAvsTraceValue("AVStream: lower SURPRISE_REMOVAL NTSTATUS=0x", status);
        if (minor == IRP_MN_REMOVE_DEVICE) {
            AVS_FDO *ext = fdo->DeviceExtension;
            KIRQL old;
            WkAvsTraceValue("AVStream: lower REMOVE_DEVICE NTSTATUS=0x", status);
            KeAcquireSpinLock(&ext->Lock, &old);
            ext->Object = NULL;
            KeReleaseSpinLock(&ext->Lock, old);
            AvsDetach(ks->NextDeviceObject);
            AvsDeleteDevice(fdo);
            WkAvsDereference(device);  /* FDO ownership */
        }
        break;
    }
    default:
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(ks->NextDeviceObject, irp);
        WkAvsUnlock(&device->Transition);
        WkAvsDereference(device);
        return status;
    }
complete:
    WkAvsUnlock(&device->Transition);
    WkAvsDereference(device);
    return WkAvsComplete(irp, status);
}

/* Device power-down is top first. A lower driver must finish D0 before the
 * minidriver can submit URBs again. See the WDM IRP_MN_SET_POWER contract. */
static BOOLEAN notifyPower(AVS_OBJECT *device, PIRP irp, DEVICE_POWER_STATE next, DEVICE_POWER_STATE previous)
{
    PKSDEVICE ks = &device->Public.Device;
    const KSDEVICE_DISPATCH *d = ks->Descriptor->Dispatch;
    AVS_OBJECT *factory;
    WkAvsLock(&device->Control);
    if (!ks->Started || device->Removing || device->Surprise) {
        WkAvsUnlock(&device->Control);
        return FALSE;
    }
    if (d && d->SetPower) d->SetPower(ks, irp, next, previous);
    for (factory = KsGetFirstChild(device); factory; factory = KsGetNextSibling(factory)) {
        PFNKSFILTERFACTORYPOWER callback = next == PowerDeviceD0 ? factory->Wake : factory->Sleep;
        if (callback) callback(&factory->Public.Factory, next);
    }
    WkAvsUnlock(&device->Control);
    return TRUE;
}

static NTSTATUS devicePower(AVS_OBJECT *device, PIRP irp)
{
    PKSDEVICE ks = &device->Public.Device;
    DEVICE_POWER_STATE previous = ks->DevicePowerState;
    DEVICE_POWER_STATE next = IoGetCurrentIrpStackLocation(irp)->Parameters.Power.State.DeviceState;
    NTSTATUS status;
    if (next != previous && next != PowerDeviceD0) {
        quiesce(device);
        rundown(device, AvsPause);
        notifyPower(device, irp, next, previous);
        rundown(device, AvsDrain);
    }
    irp->IoStatus.Status = STATUS_SUCCESS;
    status = lowerSync(ks->NextDeviceObject, irp, TRUE);
    if (NT_SUCCESS(status)) {
        ks->DevicePowerState = next;
        if (next == PowerDeviceD0 && next != previous && notifyPower(device, irp, next, previous)) {
            rundown(device, AvsResume);
            setQuiescing(device, FALSE);
        }
    } else if (next != previous && previous == PowerDeviceD0 &&
               notifyPower(device, irp, previous, next)) {
        rundown(device, AvsResume);
        setQuiescing(device, FALSE);
    }
    return status;
}

static NTSTATUS powerJob(AVS_OBJECT *device, PIRP irp)
{
    PKSDEVICE ks = &device->Public.Device;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    const KSDEVICE_DISPATCH *d = ks->Descriptor->Dispatch;
    NTSTATUS status = STATUS_SUCCESS;
    SYSTEM_POWER_STATE system;
    BOOLEAN isDevice = s->Parameters.Power.Type == DevicePowerState;
#if defined(WK_AVS_VMM) || defined(WK_HOST) || defined(WK_AVS_TEST)
    PIRP child = NULL;
#endif
    WkAvsLock(&device->Control);
    if (device->Removing || device->Surprise) status = STATUS_DELETE_PENDING;
    WkAvsUnlock(&device->Control);
    if (!NT_SUCCESS(status)) return status;
    if (s->MinorFunction == IRP_MN_SET_POWER && isDevice) return devicePower(device, irp);
    if (s->MinorFunction == IRP_MN_QUERY_POWER && d && d->QueryPower) {
        WkAvsLock(&device->Control);
        status = d->QueryPower(ks, irp, isDevice ? s->Parameters.Power.State.DeviceState : ks->DevicePowerState,
            ks->DevicePowerState, isDevice ? PowerSystemUnspecified : s->Parameters.Power.State.SystemState,
            isDevice ? PowerSystemUnspecified : ks->SystemPowerState, s->Parameters.Power.ShutdownType);
        WkAvsUnlock(&device->Control);
        if (status == STATUS_PENDING) return STATUS_INVALID_DEVICE_STATE;
        if (!NT_SUCCESS(status)) return status;
    }
    if (s->MinorFunction == IRP_MN_SET_POWER || s->MinorFunction == IRP_MN_QUERY_POWER)
        irp->IoStatus.Status = STATUS_SUCCESS;
    if (s->MinorFunction != IRP_MN_SET_POWER) return lowerSync(ks->NextDeviceObject, irp, TRUE);
    system = s->Parameters.Power.State.SystemState;
#if defined(WK_AVS_VMM) || defined(WK_HOST) || defined(WK_AVS_TEST)
    {
        DEVICE_POWER_STATE target = system == PowerSystemWorking ? PowerDeviceD0 : PowerDeviceD3;
        if (ks->Started && ks->DevicePowerState != target) {
            PIO_STACK_LOCATION power;
            /* Reserve the device IRP before forwarding system power so an
             * allocation failure leaves both stacks in their current state. */
            child = IoAllocateIrp((CCHAR)(ks->NextDeviceObject->StackSize + 1), FALSE);
            if (!child) return STATUS_INSUFFICIENT_RESOURCES;
            IoSetNextIrpStackLocation(child);
            power = IoGetCurrentIrpStackLocation(child);
            power->MajorFunction = IRP_MJ_POWER;
            power->MinorFunction = IRP_MN_SET_POWER;
            power->Parameters.Power.Type = DevicePowerState;
            power->Parameters.Power.State.DeviceState = target;
            power->Parameters.Power.ShutdownType = s->Parameters.Power.ShutdownType;
        }
    }
#endif
    status = lowerSync(ks->NextDeviceObject, irp, TRUE);
#if defined(WK_AVS_VMM) || defined(WK_HOST) || defined(WK_AVS_TEST)
    if (child) {
        /* Device power follows successful lower system notification. Admission
         * follows the actual D-state even if the device request fails. */
        if (NT_SUCCESS(status)) devicePower(device, child);
        IoFreeIrp(child);
    }
#endif
    if (!NT_SUCCESS(status)) return status;
    ks->SystemPowerState = system;
    return STATUS_SUCCESS;
}

/* VMM has one executive work-item thread. Power must be able to wait for
 * the minidriver's work items and USB completions while it changes state. */
static VOID NTAPI powerThread(PVOID context)
{
    AVS_OBJECT *device = context;
    for (;;) {
        PLIST_ENTRY entry;
        KIRQL old;
        BOOLEAN exit;
        KeAcquireSpinLock(&device->PowerLock, &old);
        entry = IsListEmpty(&device->PowerQueue) ? NULL : RemoveHeadList(&device->PowerQueue);
        exit = device->PowerExit;
        KeReleaseSpinLock(&device->PowerLock, old);
        if (entry) {
            PIRP irp = CONTAINING_RECORD(entry, IRP, Tail.Overlay.ListEntry);
            NTSTATUS status;
            WkAvsLock(&device->Transition);
            KeWaitForSingleObject(&device->StartIdle, Executive, KernelMode, FALSE, NULL);
            AvsPowerNext(irp);
            status = powerJob(device, irp);
            WkAvsUnlock(&device->Transition);
            WkAvsComplete(irp, status);
        } else if (exit) break;
        else KeWaitForSingleObject(&device->PowerReady, Executive, KernelMode, FALSE, NULL);
    }
    KeSetEvent(&device->PowerIdle, IO_NO_INCREMENT, FALSE);
    WkAvsDereference(device);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID stopPowerThread(AVS_OBJECT *device)
{
    KIRQL old;
    KeAcquireSpinLock(&device->PowerLock, &old);
    device->PowerExit = TRUE;
    KeSetEvent(&device->PowerReady, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&device->PowerLock, old);
}

static BOOLEAN startPowerThread(AVS_OBJECT *device)
{
    HANDLE thread;
    WkAvsReference(device);
    if (!NT_SUCCESS(PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, powerThread, device))) {
        WkAvsDereference(device);
        return FALSE;
    }
    ZwClose(thread);
    return TRUE;
}

static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *device = referenceDevice(fdo);
    KIRQL old;
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    BOOLEAN queued = FALSE;
    if (device && minor != IRP_MN_SET_POWER && minor != IRP_MN_QUERY_POWER) {
        NTSTATUS status;
        AvsPowerNext(irp);
        status = passIrp(device, irp, TRUE);
        WkAvsDereference(device);
        return status;
    }
    if (device) {
        KeAcquireSpinLock(&device->PowerLock, &old);
        if (!device->PowerExit) {
            IoMarkIrpPending(irp);
            InsertTailList(&device->PowerQueue, &irp->Tail.Overlay.ListEntry);
            KeSetEvent(&device->PowerReady, IO_NO_INCREMENT, FALSE);
            queued = TRUE;
        }
        KeReleaseSpinLock(&device->PowerLock, old);
        WkAvsDereference(device);
    }
    if (queued) return STATUS_PENDING;
    AvsPowerNext(irp);
    return WkAvsComplete(irp, STATUS_DELETE_PENDING);
}

static BOOLEAN sameName(PUNICODE_STRING name, PCUNICODE_STRING reference)
{
    UNICODE_STRING input = *name;
    if (!input.Buffer || input.Length > input.MaximumLength || (input.Length & 1)) return FALSE;
    if (input.Length && input.Buffer[0] == L'\\') {
        ++input.Buffer;
        input.Length -= sizeof(WCHAR);
    }
    return RtlEqualUnicodeString(&input, reference, TRUE);
}

static const UCHAR *relativeCreate(PUNICODE_STRING name, PCWSTR classname, ULONG bytes)
{
    UNICODE_STRING prefix = *name, expected;
    RtlInitUnicodeString(&expected, classname);
    if (!prefix.Buffer || prefix.Length > prefix.MaximumLength || (prefix.Length & 1)) return NULL;
    if (prefix.Length && prefix.Buffer[0] == L'\\') {
        ++prefix.Buffer;
        prefix.Length -= sizeof(WCHAR);
    }
    if (prefix.Length != expected.Length + bytes) return NULL;
    prefix.Length = expected.Length;
    if (!RtlEqualUnicodeString(&prefix, &expected, TRUE)) return NULL;
    return (const UCHAR *)prefix.Buffer + prefix.Length;
}

static BOOLEAN isClockCreate(PUNICODE_STRING name)
{
    KSCLOCK_CREATE create;
    const UCHAR *data = relativeCreate(name, clockName, sizeof(create));
    if (!data) return FALSE;
    RtlCopyMemory(&create, data, sizeof(create));
    return !create.CreateFlags;
}

static BOOLEAN matchesFactory(AVS_OBJECT *factory, PUNICODE_STRING name)
{
    USHORT length = factory->Reference.Length;
    UNICODE_STRING prefix = *name;
    if (sameName(name, &factory->Reference)) return TRUE;
    if (factory->CreateItem.Flags & KSCREATE_ITEM_NOPARAMETERS) return FALSE;
    if (!prefix.Buffer || prefix.Length > prefix.MaximumLength || (prefix.Length & 1)) return FALSE;
    if (prefix.Length && prefix.Buffer[0] == L'\\') {
        ++prefix.Buffer;
        prefix.Length -= sizeof(WCHAR);
    }
    if (prefix.Length < length + sizeof(WCHAR) || prefix.Buffer[length / sizeof(WCHAR)] != L'\\') return FALSE;
    prefix.Length = length;
    return RtlEqualUnicodeString(&prefix, &factory->Reference, TRUE);
}

/* The close IRP can race removal's internal close. Lock file-context
 * publication so a dispatch can take a reference before either clears it. */
static AVS_OBJECT *referenceFile(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_FDO *ext = fdo->DeviceExtension;
    AVS_OBJECT *object;
    KIRQL old;
    KeAcquireSpinLock(&ext->Lock, &old);
    object = WkAvsFromFile(IoGetCurrentIrpStackLocation(irp)->FileObject);
    if (object) WkAvsReference(object);
    KeReleaseSpinLock(&ext->Lock, old);
    return object;
}

static VOID setFileContext(AVS_OBJECT *object, PFILE_OBJECT file, BOOLEAN opened)
{
    AVS_FDO *ext = object->Device->Public.Device.FunctionalDeviceObject->DeviceExtension;
    KIRQL old;
    KeAcquireSpinLock(&ext->Lock, &old);
    file->FsContext = opened ? object : NULL;
    file->FsContext2 = opened ? (PVOID)&fileTag : NULL;
    KeReleaseSpinLock(&ext->Lock, old);
}

static VOID discardCreate(AVS_OBJECT *object)
{
    WkAvsDrainBag(object);
    WkAvsLock(&object->Device->Control);
    WkAvsLock(&object->Filter->Control);
    unlinkChild(object);
    WkAvsUnlock(&object->Filter->Control);
    WkAvsUnlock(&object->Device->Control);
}

static NTSTATUS finishRollback(AVS_REQUEST *request, NTSTATUS status)
{
    (void)status;
    discardCreate(request->Object);
    request->Inner->IoStatus.Information = 0;
    return request->RollbackStatus;
}

static NTSTATUS finishCreate(AVS_REQUEST *request, NTSTATUS status)
{
    AVS_OBJECT *object = request->Object, *d = object->Device;
    WkAvsLock(&d->Control);
    WkAvsLock(&object->Filter->Control);
    RemoveEntryList(&request->Link);
    if (NT_SUCCESS(status)) {
        object->Created = TRUE;
        if (!WkAvsDeviceReady(d) || object->Parent->Cleaning ||
            (object->Type == AvsFilter && !object->Parent->Enabled))
            status = STATUS_DELETE_PENDING;
    }
    if (NT_SUCCESS(status) && object->Type == AvsPin) {
        PKSPIN pin = &object->Public.Pin;
        const KSPIN_DISPATCH *dispatch = pin->Descriptor->Dispatch;
        if (dispatch && dispatch->Connect) {
            status = dispatch->Connect(pin);
            if (status == STATUS_PENDING) status = STATUS_INVALID_DEVICE_STATE;
            object->Connected = NT_SUCCESS(status);
        }
        if (NT_SUCCESS(status)) status = WkAvsPrepareStreaming(object, request->Outer->RequestorMode);
    }
    if (NT_SUCCESS(status)) {
        WkAvsReference(object); /* file ownership */
        object->File = request->File;
        setFileContext(object, request->File, TRUE);
    } else if (object->Created && (object->Type == AvsPin || object->Type == AvsFilter)) {
        AVS_REQUEST *rollback = object->CloseReserve;
        object->CloseReserve = NULL;
        WkAvsBindRequest(rollback, object, request->Outer, finishRollback);
        IoGetCurrentIrpStackLocation(rollback->Inner)->MajorFunction = IRP_MJ_CLOSE;
        rollback->RollbackStatus = status;
        rollback->CreateRundown = request->CreateRundown;
        request->CreateRundown = FALSE;
        IoMarkIrpPending(request->Outer);
        ExInitializeWorkItem(&object->CloseWork, deferredClose, rollback);
        ExQueueWorkItem(&object->CloseWork, DelayedWorkQueue);
        status = STATUS_PENDING;
    }
    WkAvsUnlock(&object->Filter->Control);
    WkAvsUnlock(&d->Control);
    if (!NT_SUCCESS(status)) discardCreate(object);
    return status;
}

static NTSTATUS preparePin(AVS_OBJECT *object, PIRP irp)
{
    AVS_OBJECT *filter = object->Filter;
    const KSFILTER_DESCRIPTOR *descriptor = filter->Public.Filter.Descriptor;
    ULONG count = descriptor->PinDescriptorsCount, i;
    KSPIN_DESCRIPTOR *pins;
    const KSPIN_DESCRIPTOR_EX *pin;
    PKSPIN live = &object->Public.Pin;
    NTSTATUS status;
    if (!count) return STATUS_NO_MATCH;
    pins = WkAvsAlloc(count * sizeof(*pins));
    if (!pins) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < count; ++i) {
        pin = WkAvsPinDescriptor(filter, i);
        if (!pin) { WkAvsFree(pins); return STATUS_INVALID_PARAMETER; }
        pins[i] = pin->PinDescriptor;
    }
    status = KsValidateConnectRequest(irp, count, pins, &object->Connect);
    WkAvsFree(pins);
    if (!NT_SUCCESS(status)) return status;
    live->Id = object->Connect->PinId;
    pin = WkAvsPinDescriptor(filter, live->Id);
    if (KsFilterGetChildPinCount(&filter->Public.Filter, live->Id) >= pin->InstancesPossible)
        return STATUS_INSUFFICIENT_RESOURCES;
    object->PinDescriptorStorage = WkAvsAlloc(descriptor->PinDescriptorSize);
    if (!object->PinDescriptorStorage) return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(object->PinDescriptorStorage, pin, descriptor->PinDescriptorSize);
    live->Descriptor = object->PinDescriptorStorage;
    live->Communication = pin->PinDescriptor.Communication;
    live->DataFlow = pin->PinDescriptor.DataFlow;
    if (live->DataFlow != KSPIN_DATAFLOW_IN && live->DataFlow != KSPIN_DATAFLOW_OUT)
        return STATUS_INVALID_PARAMETER;
    live->ConnectionInterface = object->Connect->Interface;
    live->ConnectionMedium = object->Connect->Medium;
    live->ConnectionPriority = object->Connect->Priority;
    live->StreamHeaderSize = sizeof(KSSTREAM_HEADER);
    live->ResetState = KSRESET_END;
    if (object->Connect->PinToHandle) {
        AVS_OBJECT *peer;
        status = ObReferenceObjectByHandle(object->Connect->PinToHandle, 0, AVS_TYPE_IMPORT(IoFileObjectType),
                                           irp->RequestorMode, (PVOID *)&object->Peer, NULL);
        if (!NT_SUCCESS(status)) return status;
        peer = WkAvsFromFile(object->Peer);
        if (peer && (peer->Type != AvsPin || peer->Public.Pin.DataFlow == live->DataFlow))
            return STATUS_NO_MATCH;
    }
    live->ConnectionIsExternal = object->Peer && !WkAvsFromFile(object->Peer);
    return WkAvsPrepareStreaming(object, irp->RequestorMode);
}

#ifdef WK_AVS_NATIVE
/* SeAccessCheck's calling convention and parameters follow the 2000 DDK. */
typedef BOOLEAN (NTAPI *AVS_ACCESS_CHECK)(PSECURITY_DESCRIPTOR, PSECURITY_SUBJECT_CONTEXT,
    BOOLEAN, ACCESS_MASK, ACCESS_MASK, PPRIVILEGE_SET *, PGENERIC_MAPPING,
    KPROCESSOR_MODE, PACCESS_MASK, PNTSTATUS);
PVOID WkW120AvsAccessCheckRoutine(VOID);
#endif

static NTSTATUS accessFactory(AVS_OBJECT *factory, PIRP irp, PIO_STACK_LOCATION stack)
{
#if !defined(WK_AVS_VMM) && !defined(WK_AVS_TEST)
    PACCESS_STATE access;
    ACCESS_MASK granted;
    NTSTATUS status;
    GENERIC_MAPPING mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
#ifdef WK_AVS_NATIVE
    AVS_ACCESS_CHECK checkAccess;
#endif
#endif
    if (!factory->CreateItem.SecurityDescriptor || irp->RequestorMode == KernelMode) return STATUS_SUCCESS;
#if defined(WK_AVS_VMM) || defined(WK_AVS_TEST)
    (void)stack;
    /* WINWDM's VMM I/O manager has no security subject or ACL evaluator. */
    return STATUS_ACCESS_DENIED;
#else
    if (!stack->Parameters.Create.SecurityContext) return STATUS_ACCESS_DENIED;
    access = stack->Parameters.Create.SecurityContext->AccessState;
    if (!access) return STATUS_ACCESS_DENIED;
#ifdef WK_AVS_NATIVE
    /* The 98 family has no SeAccessCheck export. */
    checkAccess = (AVS_ACCESS_CHECK)WkW120AvsAccessCheckRoutine();
    if (!checkAccess) return STATUS_ACCESS_DENIED;
    checkAccess(factory->CreateItem.SecurityDescriptor, &access->SubjectSecurityContext, FALSE,
#else
    SeAccessCheck(factory->CreateItem.SecurityDescriptor, &access->SubjectSecurityContext, FALSE,
#endif
                  access->RemainingDesiredAccess, access->PreviouslyGrantedAccess,
                  NULL, &mapping, irp->RequestorMode, &granted, &status);
    return status;
#endif
}

static NTSTATUS NTAPI dispatchCreate(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *device = referenceDevice(fdo), *object = NULL, *parent;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT file = stack->FileObject;
    const UCHAR *allocator = NULL;
    AVS_REQUEST *request = NULL;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (!device) return WkAvsComplete(irp, STATUS_DELETE_PENDING);
    WkAvsLock(&device->Control);
    if (!WkAvsDeviceReady(device)) status = STATUS_DEVICE_NOT_READY;
    else if (!file || file->FsContext || file->FsContext2) status = STATUS_INVALID_PARAMETER;
    else if (file->RelatedFileObject) {
        parent = WkAvsFromFile(file->RelatedFileObject);
        if (parent && parent->Device == device && !parent->Cleaning) {
            if (parent->Type == AvsPin && isClockCreate(&file->FileName)) {
                object = newObject(AvsClock, parent);
                status = object ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
            } else if (parent->Type == AvsPin &&
                       (allocator = relativeCreate(&file->FileName, allocatorName,
                                                   sizeof(KSALLOCATOR_FRAMING))) != NULL) {
                object = newObject(AvsAllocator, parent);
                status = object ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
            } else if (parent->Type == AvsFilter) {
                object = newObject(AvsPin, parent);
                status = object ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
            }
        }
    } else {
        AVS_OBJECT *f, *fallback = NULL;
        for (f = KsGetFirstChild(device); f; f = KsGetNextSibling(f)) {
            if (!f->Enabled) continue;
            if (f->CreateItem.Flags & KSCREATE_ITEM_WILDCARD) fallback = f;
            if (matchesFactory(f, &file->FileName)) break;
        }
        if (!f) f = fallback;
        if (f) {
            status = accessFactory(f, irp, stack);
            if (NT_SUCCESS(status)) {
                object = newObject(AvsFilter, f);
                status = object ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
                if (object) object->Public.Filter.Descriptor = f->Public.Factory.FilterDescriptor;
            }
        }
    }
    if (object) {
        AVS_OBJECT *filter = object->Filter;
        WkAvsLock(&filter->Control);
        if (object->Type == AvsPin) status = preparePin(object, irp);
        if (NT_SUCCESS(status)) {
            object->CloseReserve = WkAvsAllocateRequest();
            if (object->CloseReserve) request = WkAvsNewRequest(object, irp, finishCreate);
            if (!request) status = STATUS_INSUFFICIENT_RESOURCES;
        }
        if (request) {
            linkChild(object); /* Reserve an instance while its create is pending. */
            if (!device->Creates++) KeResetEvent(&device->CreateIdle);
            request->CreateRundown = TRUE;
            InsertTailList(&object->Requests, &request->Link);
            if (!WkAvsArmCancel(request)) status = STATUS_CANCELLED;
            else if (object->Type == AvsPin) {
                PKSPIN pin = &object->Public.Pin;
                PKSDATAFORMAT format = (PKSDATAFORMAT)(object->Connect + 1);
                const KSPIN_DISPATCH *d = pin->Descriptor->Dispatch;
                status = WkAvsFormat(object, format, format->FormatSize, TRUE);
                if (NT_SUCCESS(status) && d && d->Create) status = d->Create(pin, request->Inner);
            } else if (object->Type == AvsFilter) {
                const KSFILTER_DISPATCH *d = object->Public.Filter.Descriptor->Dispatch;
                request->Inner->Tail.Overlay.DriverContext[0] = &object->Parent->CreateItem;
                if (d && d->Create) status = d->Create(&object->Public.Filter, request->Inner);
            } else if (object->Type == AvsAllocator) {
                KSALLOCATOR_FRAMING framing;
                RtlCopyMemory(&framing, allocator, sizeof(framing));
                status = WkAvsInitializeAllocator(object, &framing, irp->RequestorMode);
            }
        }
        WkAvsUnlock(&filter->Control);
        WkAvsDereference(object);
    }
    WkAvsUnlock(&device->Control);
    WkAvsDereference(device);
    if (request) return WkAvsReturnRequest(request, status);
    return WkAvsComplete(irp, status);
}

static VOID cleanFile(AVS_OBJECT *object)
{
    AVS_TRACE(("host: AVStream clean object %p waiting for filter control\n", object));
    WkAvsLock(&object->Filter->Control);
    object->Cleaning = TRUE;
    WkAvsUnlock(&object->Filter->Control);
    WkAvsCloseClock(object);
    AVS_TRACE(("host: AVStream remove events object %p\n", object));
    WkAvsRemoveEvents(object);
    AVS_TRACE(("host: AVStream flush queue object %p\n", object));
    WkAvsCancelRequests(object);
    AVS_TRACE(("host: AVStream flush queue returned object %p\n", object));
}

/* Removing a factory unpublishes it while its filters can stay open.
 * The device keeps track of those filters until their final close. */
static AVS_OBJECT *firstFileLeaf(AVS_OBJECT *device)
{
    AVS_OBJECT *object, *next;
    PLIST_ENTRY filters = &device->FilterInstances;
    if (IsListEmpty(filters)) return NULL;
    object = CONTAINING_RECORD(filters->Flink, AVS_OBJECT, FilterLink);
    while ((next = KsGetFirstChild(object)) != NULL) object = next;
    return object;
}

static VOID cleanDevice(AVS_OBJECT *device)
{
    for (;;) {
        AVS_OBJECT *object;
        AVS_REQUEST *close = NULL;
        BOOLEAN opened = FALSE;
        WkAvsLock(&device->Control);
        object = firstFileLeaf(device);
        if (object) {
            WkAvsReference(object);
            opened = object->File != NULL;
        }
        WkAvsUnlock(&device->Control);
        if (!object) return;
        if (opened) {
            cleanFile(object);
            KeWaitForSingleObject(&object->Idle, Executive, KernelMode, FALSE, NULL);
            WkAvsLock(&object->Filter->Control);
            if (object->File && object->CloseReserve) {
                close = object->CloseReserve;
                object->CloseReserve = NULL;
                WkAvsBindInternalClose(close, object, finishClose);
            }
            WkAvsUnlock(&object->Filter->Control);
            if (close) invokeClose(close);
        }
        /* A pending create rolls back. A close already claimed by the file
         * owns the callbacks. Both signal this event when they unlink. */
        KeWaitForSingleObject(&object->Unlinked, Executive, KernelMode, FALSE, NULL);
        WkAvsDereference(object);
    }
}

static NTSTATUS NTAPI dispatchCleanup(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *object;
    AVS_TRACE(("host: AVStream cleanup dispatch enter FDO %p IRP %p file %p\n",
               fdo, irp, IoGetCurrentIrpStackLocation(irp)->FileObject));
    object = referenceFile(fdo, irp);
    if (object) {
        cleanFile(object);
        WkAvsDereference(object);
    }
    AVS_TRACE(("host: AVStream cleanup dispatch completing IRP %p\n", irp));
    return WkAvsComplete(irp, STATUS_SUCCESS);
}

static NTSTATUS finishClose(AVS_REQUEST *request, NTSTATUS status)
{
    AVS_OBJECT *object = request->Object;
    /* Close has returned and its request still owns the pin and its storage.
     * Run bag callbacks before unlinking and outside device and filter control. */
    AVS_TRACE(("host: AVStream finish close object %p request %p status %08lx\n",
               object, request, (ULONG)status));
    WkAvsDrainBag(object);
    AVS_TRACE(("host: AVStream close object %p waiting for device control\n", object));
    WkAvsLock(&object->Device->Control);
    AVS_TRACE(("host: AVStream close object %p waiting for filter control to unlink\n", object));
    WkAvsLock(&object->Filter->Control);
    AVS_TRACE(("host: AVStream close object %p unlink file %p\n", object, request->File));
    setFileContext(object, request->File, FALSE);
    object->File = NULL;
    unlinkChild(object);
    WkAvsUnlock(&object->Filter->Control);
    WkAvsUnlock(&object->Device->Control);
    AVS_TRACE(("host: AVStream close object %p release file reference\n", object));
    WkAvsDereference(object); /* file ownership */
    AVS_TRACE(("host: AVStream finish close exit request %p\n", request));
    return status;
}

/* With file admission closed and active work drained, release the
 * minidriver's streaming resources before disconnecting the pin
 * (design record 0058). */
static VOID stopClosingPin(AVS_OBJECT *object)
{
    PKSPIN pin = &object->Public.Pin;
    const KSPIN_DISPATCH *d = pin->Descriptor->Dispatch;
    while (pin->DeviceState > KSSTATE_STOP) {
        KSSTATE previous = pin->DeviceState, next = (KSSTATE)(previous - 1);
        NTSTATUS status = STATUS_SUCCESS;
        if (d && d->SetDeviceState) {
            AVS_TRACE(("host: AVStream close SetDeviceState %p pin %p %u -> %u\n",
                       (PVOID)d->SetDeviceState, pin, (ULONG)previous, (ULONG)next));
            status = d->SetDeviceState(pin, next, previous);
            AVS_TRACE(("host: AVStream close SetDeviceState returned pin %p status %08lx\n",
                       pin, (ULONG)status));
        }
        if (!NT_SUCCESS(status) || status == STATUS_PENDING) {
            AVS_TRACE(("host: AVStream close pin %p state %u -> %u failed %08lx\n",
                       pin, (ULONG)previous, (ULONG)next, (ULONG)status));
            break;
        }
        pin->DeviceState = pin->ClientState = next;
        AVS_TRACE(("host: AVStream close set clock state pin %p state %u\n", pin, (ULONG)next));
        WkAvsClockState(object, next);
        AVS_TRACE(("host: AVStream close clock state set pin %p\n", pin));
    }
}

static NTSTATUS invokeClose(AVS_REQUEST *request)
{
    AVS_OBJECT *object = request->Object;
    AVS_OBJECT *device = object->Device;
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN stop = FALSE;
    KIRQL old;
    AVS_TRACE(("host: AVStream invoke close object %p request %p waiting for events\n", object, request));
    /* The last generator can signal rundown just before leaving EventLock. */
    KeWaitForSingleObject(&object->EventsIdle, Executive, KernelMode, FALSE, NULL);
    KeAcquireSpinLock(&object->EventLock, &old);
    KeReleaseSpinLock(&object->EventLock, old);
    /* Admit the descent before quiesce closes the gate. Control rundown
     * protects the callback even after releasing the device mutex. */
    if (object->Type == AvsPin) {
        AVS_TRACE(("host: AVStream invoke close object %p waiting for device control\n", object));
        WkAvsLock(&device->Control);
        stop = device->Public.Device.Started && !device->Quiescing && !device->Removing && !device->Surprise;
        if (stop && !device->Controls++) KeResetEvent(&device->ControlIdle);
        WkAvsUnlock(&device->Control);
    }
    AVS_TRACE(("host: AVStream invoke close object %p waiting for filter control\n", object));
    WkAvsLock(&object->Filter->Control);
    if (stop) {
        stopClosingPin(object);
        /* Control rundown takes the device mutex. Drop filter control
         * first to keep the device-then-filter lock order. */
        WkAvsUnlock(&object->Filter->Control);
        WkAvsControlDone(device);
        WkAvsLock(&object->Filter->Control);
    }
    if (object->Type == AvsPin) {
        PKSPIN pin = &object->Public.Pin;
        const KSPIN_DISPATCH *d = pin->Descriptor->Dispatch;
        if (d && d->Disconnect && object->Connected) {
            AVS_TRACE(("host: AVStream close Disconnect %p pin %p\n", (PVOID)d->Disconnect, pin));
            d->Disconnect(pin);
            AVS_TRACE(("host: AVStream close Disconnect returned pin %p\n", pin));
        }
        if (d && d->Close) {
            AVS_TRACE(("host: AVStream close Close %p pin %p IRP %p\n",
                       (PVOID)d->Close, pin, request->Inner));
            status = d->Close(pin, request->Inner);
            AVS_TRACE(("host: AVStream close Close returned pin %p status %08lx\n", pin, (ULONG)status));
        }
    } else if (object->Type == AvsFilter) {
        PKSFILTER filter = &object->Public.Filter;
        const KSFILTER_DISPATCH *d = filter->Descriptor->Dispatch;
        if (d && d->Close) status = d->Close(filter, request->Inner);
    } else if (object->Type == AvsAllocator) WkAvsCloseAllocator(object);
    WkAvsUnlock(&object->Filter->Control);
    AVS_TRACE(("host: AVStream invoke close returning request %p status %08lx\n", request, (ULONG)status));
    return WkAvsReturnRequest(request, status);
}

static VOID NTAPI deferredClose(PVOID context)
{
    invokeClose(context);
}

static NTSTATUS NTAPI dispatchClose(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *object;
    AVS_REQUEST *request;
    NTSTATUS status;
    AVS_TRACE(("host: AVStream close dispatch enter FDO %p IRP %p file %p\n",
               fdo, irp, IoGetCurrentIrpStackLocation(irp)->FileObject));
    object = referenceFile(fdo, irp);
    if (!object) {
        AVS_TRACE(("host: AVStream close dispatch completing IRP %p with no object\n", irp));
        status = WkAvsComplete(irp, STATUS_SUCCESS);
        AVS_TRACE(("host: AVStream close dispatch exit status %08lx\n", (ULONG)status));
        return status;
    }
    cleanFile(object);
    AVS_TRACE(("host: AVStream close dispatch object %p waiting for filter control\n", object));
    WkAvsLock(&object->Filter->Control);
    request = object->CloseReserve;
    if (!request) {
        WkAvsUnlock(&object->Filter->Control);
        AVS_TRACE(("host: AVStream close dispatch object %p waiting for unlink\n", object));
        KeWaitForSingleObject(&object->Unlinked, Executive, KernelMode, FALSE, NULL);
        WkAvsDereference(object);
        AVS_TRACE(("host: AVStream close dispatch completing IRP %p after unlink\n", irp));
        status = WkAvsComplete(irp, STATUS_SUCCESS);
        AVS_TRACE(("host: AVStream close dispatch exit status %08lx\n", (ULONG)status));
        return status;
    }
    object->CloseReserve = NULL;
    AVS_TRACE(("host: AVStream close bind object %p request %p IRP %p\n", object, request, irp));
    WkAvsBindRequest(request, object, irp, finishClose);
    if (object->Active || !IsListEmpty(&object->Children)) {
        object->DelayedClose = request;
        IoMarkIrpPending(irp);
        AVS_TRACE(("host: AVStream close dispatch deferred object %p request %p active %u children %u\n",
                   object, request, (ULONG)object->Active, (ULONG)!IsListEmpty(&object->Children)));
        WkAvsUnlock(&object->Filter->Control);
        WkAvsDereference(object);
        AVS_TRACE(("host: AVStream close dispatch exit pending\n"));
        return STATUS_PENDING;
    }
    WkAvsUnlock(&object->Filter->Control);
    WkAvsDereference(object);
    status = invokeClose(request);
    AVS_TRACE(("host: AVStream close dispatch exit status %08lx\n", (ULONG)status));
    return status;
}

static NTSTATUS NTAPI dispatchControl(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *object = referenceFile(fdo, irp);
    AVS_REQUEST *request;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    ULONG code;
    if (!object) return WkAvsComplete(irp, STATUS_INVALID_DEVICE_REQUEST);
    if (stack->MajorFunction != IRP_MJ_DEVICE_CONTROL) {
        WkAvsDereference(object);
        return WkAvsComplete(irp, STATUS_INVALID_DEVICE_REQUEST);
    }
    code = stack->Parameters.DeviceIoControl.IoControlCode;
    if (code == IOCTL_KS_READ_STREAM || code == IOCTL_KS_WRITE_STREAM) {
        status = WkAvsStreamIo(object, irp, (BOOLEAN)(code == IOCTL_KS_WRITE_STREAM));
        WkAvsDereference(object);
        return status;
    }
    request = WkAvsNewRequest(object, irp, WkAvsFinishControl);
    WkAvsDereference(object);
    if (!request) return WkAvsComplete(irp, STATUS_INSUFFICIENT_RESOURCES);
    if (!WkAvsAdmit(request)) {
        request->Finish = NULL;
        return WkAvsReturnRequest(request, STATUS_DELETE_PENDING);
    }
    if (!WkAvsArmCancel(request)) return WkAvsReturnRequest(request, STATUS_CANCELLED);
    status = WkAvsCapture(request);
    if (NT_SUCCESS(status))
        status = request->Inner->Cancel ? STATUS_CANCELLED : WkAvsAutomation(request);
    return WkAvsReturnRequest(request, status);
}
