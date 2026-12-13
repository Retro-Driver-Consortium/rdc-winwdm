/* AVStream driver, device and file objects (design record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "ks_avstream_trace.h"

/* The FDO extension starts with the device header, as KS requires: a
 * minidriver passes *(KSDEVICE_HEADER *)DeviceExtension to the header DDIs
 * (KsFreeObjectCreateItemsByContext). Here the header is the device object. */
typedef struct AVS_FDO {
    AVS_OBJECT *Object;
    KSPIN_LOCK Lock;
#if defined(WK_AVS_QEMU_UHCI) || defined(WK_AVS_NATIVE_TEST)
    struct AVS_FDO *UsbNext;
    PDEVICE_OBJECT UsbLower;
    BOOLEAN UsbRemoving;
#endif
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
PVOID WhSystemRoutine(const char *name);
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
#ifdef WK_HOST
    typedef PVOID (NTAPI *ALLOCATE_TAGGED)(POOL_TYPE, SIZE_T, ULONG);
    /* Only _KsEdit calls this path. It runs at PASSIVE_LEVEL. */
    ALLOCATE_TAGGED allocate = (ALLOCATE_TAGGED)WhSystemRoutine("ExAllocatePoolWithTag");
    p = allocate ? allocate(NonPagedPool, size, tag) : ExAllocatePool(NonPagedPool, size);
#elif defined(WK_AVS_EARLY_NT)
    /* The standalone image can only import the NT 3.1 pool entry. */
    (void)tag;
    p = ExAllocatePool(NonPagedPool, size);
#else
    p = ExAllocatePoolWithTag(NonPagedPool, size, tag);
#endif
    if (p) RtlZeroMemory(p, size);
    return p;
}

PVOID WkAvsAlloc(ULONG size)
{
#ifdef WK_HOST
    PVOID p = ExAllocatePool(NonPagedPool, size);
    if (p) RtlZeroMemory(p, size);
    return p;
#else
    return WkAvsTaggedAlloc(size, AVS_TAG);
#endif
}

#if defined(WK_AVS_QEMU_UHCI) || defined(WK_AVS_NATIVE_TEST)
/* The shim receives the lower device, whose extension belongs to its
 * driver. Protect each registration and its removal state with this lock.
 * An x86 DDK spin lock starts at zero. The host fixture also checks its tag. */
static AVS_FDO *usbDevices;
#ifdef WK_AVS_NATIVE_TEST
static KSPIN_LOCK usbDevicesLock = { K_MAGIC_LOCK, NULL, 0 };
#else
static KSPIN_LOCK usbDevicesLock;
#endif

static VOID registerUsbDevice(AVS_FDO *ext, PDEVICE_OBJECT lower)
{
    KIRQL old;
    ext->UsbLower = lower;
    ext->UsbRemoving = FALSE;
    KeAcquireSpinLock(&usbDevicesLock, &old);
    ext->UsbNext = usbDevices;
    usbDevices = ext;
    KeReleaseSpinLock(&usbDevicesLock, old);
}

static VOID unregisterUsbDevice(AVS_FDO *ext)
{
    AVS_FDO **entry;
    KIRQL old;
    KeAcquireSpinLock(&usbDevicesLock, &old);
    for (entry = &usbDevices; *entry; entry = &(*entry)->UsbNext) {
        if (*entry == ext) {
            *entry = ext->UsbNext;
            break;
        }
    }
    KeReleaseSpinLock(&usbDevicesLock, old);
}

static VOID setUsbRemoving(PDEVICE_OBJECT fdo, BOOLEAN removing)
{
    AVS_FDO *ext = fdo->DeviceExtension;
    KIRQL old;
    KeAcquireSpinLock(&usbDevicesLock, &old);
    ext->UsbRemoving = removing;
    KeReleaseSpinLock(&usbDevicesLock, old);
}

/* The guard assumes the minidriver sends to the FDO's exact lower
 * device. A different target in the same stack follows the usual path. */
BOOLEAN WkAvsUsbIsRemoving(PDEVICE_OBJECT lower)
{
    AVS_FDO *ext;
    KIRQL old;
    BOOLEAN removing = FALSE;
    KeAcquireSpinLock(&usbDevicesLock, &old);
    for (ext = usbDevices; ext; ext = ext->UsbNext) {
        if (ext->UsbLower == lower) {
            removing = ext->UsbRemoving;
            break;
        }
    }
    KeReleaseSpinLock(&usbDevicesLock, old);
    return removing;
}
#ifdef WK_AVS_NATIVE_TEST
VOID WkAvsTestMarkUsbRemoving(PDEVICE_OBJECT fdo)
{
    setUsbRemoving(fdo, TRUE);
}

ULONG WkAvsTestUsbRegistrationCount(VOID)
{
    AVS_FDO *ext;
    KIRQL old;
    ULONG count = 0;
    KeAcquireSpinLock(&usbDevicesLock, &old);
    for (ext = usbDevices; ext; ext = ext->UsbNext) ++count;
    KeReleaseSpinLock(&usbDevicesLock, old);
    return count;
}
#endif
#else
#define registerUsbDevice(ext, lower) ((void)0)
#define unregisterUsbDevice(ext) ((void)0)
#define setUsbRemoving(fdo, removing) ((void)0)
#endif

static VOID deleteFdo(PDEVICE_OBJECT fdo, PDEVICE_OBJECT lower)
{
    if (lower) {
        AvsDetach(lower);
        /* Keep rejecting late URBs through detach. Unlink immediately
         * before deletion, since the list entry lives in the extension. */
        unregisterUsbDevice(fdo->DeviceExtension);
    }
    AvsDeleteDevice(fdo);
}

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
#if defined(WK_AVS_TEST) && !defined(WK_HOST)
BOOLEAN WkAvsTestEventMutex;
#endif

/* See AVS_MUTEX: a kernel mutex, or on NT 3.1 an owned event. */
VOID WkAvsInitializeMutex(AVS_MUTEX *m)
{
    m->Event = AVS_EVENT_MUTEX();
    m->Owner = NULL;
    m->Depth = 0;
    if (m->Event) KeInitializeEvent(&m->Available, SynchronizationEvent, TRUE);
    else KeInitializeMutex(&m->Mutex, 0);
}

/* The owner is kept for both forms so a synchronous processing attempt can
 * tell whether its caller already holds the lock. Only the owner writes it. */
VOID WkAvsLock(AVS_MUTEX *m)
{
    PKTHREAD self = KeGetCurrentThread();
    if (!m->Event) {
        KeWaitForSingleObject(&m->Mutex, Executive, KernelMode, FALSE, NULL);
        if (m->Owner == self) ++m->Depth;
        else {
            m->Owner = self;
            m->Depth = 1;
        }
        return;
    }
    if (m->Owner == self) {
        ++m->Depth;
        return;
    }
    KeWaitForSingleObject(&m->Available, Executive, KernelMode, FALSE, NULL);
    m->Owner = self;
    m->Depth = 1;
}

VOID WkAvsUnlock(AVS_MUTEX *m)
{
    if (!m->Event) {
        if (!--m->Depth) m->Owner = NULL;
        KeReleaseMutex(&m->Mutex, FALSE);
        return;
    }
    if (--m->Depth) return;
    m->Owner = NULL;
    KeSetEvent(&m->Available, IO_NO_INCREMENT, FALSE);
}

PKTHREAD WkAvsMutexOwner(AVS_MUTEX *m) { return m->Owner; }

/* XP SP3 ks.sys 0x14a7d: above PASSIVE_LEVEL the processing mutex is only
 * tried: a mutex not free (KeReadStateMutex != 1), the caller's own hold
 * included, is busy, and a free one is taken with a zero-timeout wait. At
 * PASSIVE_LEVEL the owner takes it again, as a mutex wait would. */
BOOLEAN WkAvsTryLock(AVS_MUTEX *m)
{
    PKTHREAD self = KeGetCurrentThread();
    LARGE_INTEGER zero;
    if (m->Owner == self && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        if (!m->Event) KeWaitForSingleObject(&m->Mutex, Executive, KernelMode, FALSE, NULL);
        ++m->Depth;
        return TRUE;
    }
    if (m->Owner) return FALSE;
    zero.QuadPart = 0;
    /* Only a timeout is a failure: an abandoned mutex is owned all the same. */
    if (KeWaitForSingleObject(m->Event ? (PVOID)&m->Available : (PVOID)&m->Mutex,
                              Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT) return FALSE;
    m->Owner = self;
    m->Depth = 1;
    return TRUE;
}

/* A zero-timeout take of the control event, for paths that cannot wait. */
BOOLEAN WkAvsTryLockControl(AVS_CONTROL_MUTEX *control)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    if (KeWaitForSingleObject(&control->Available, Executive, KernelMode, FALSE, &zero) != STATUS_SUCCESS)
        return FALSE;
    control->Owner = KeGetCurrentThread();
    return TRUE;
}

/* A synchronization event serializes AVStream control without changing
 * the callback's IRQL or granting a second hold to the owning thread. */
VOID WkAvsLockControl(AVS_CONTROL_MUTEX *control)
{
    KeWaitForSingleObject(&control->Available, Executive, KernelMode, FALSE, NULL);
    control->Owner = KeGetCurrentThread();
}

VOID WkAvsUnlockControl(AVS_CONTROL_MUTEX *control)
{
    control->Owner = NULL;
    KeSetEvent(&control->Available, IO_NO_INCREMENT, FALSE);
}

/* Helpers reachable with control already held can use that hold directly. */
BOOLEAN WkAvsEnterControl(AVS_CONTROL_MUTEX *control)
{
    if (control->Owner == KeGetCurrentThread()) return FALSE;
    WkAvsLockControl(control);
    return TRUE;
}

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
    KeInitializeEvent(&object->Control.Available, SynchronizationEvent, TRUE);
    WkAvsInitializeMutex(&object->Processing);
    if (type == AvsDevice) {
        InitializeListHead(&object->FilterInstances);
        WkAvsInitializeMutex(&object->BagLock);
        WkAvsInitializeMutex(&object->Transition);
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

static AVS_OBJECT *nextPin(AVS_OBJECT *object, ULONG id, BOOLEAN reserved)
{
    for (; object; object = KsGetNextSibling(object))
        if (object->Type == AvsPin && object->Public.Pin.Id == id && (reserved || object->File))
            return object;
    return NULL;
}

PKSPIN NTAPI KsFilterGetFirstChildPin(PKSFILTER filter, ULONG id)
{
    AVS_OBJECT *pin = nextPin(KsGetFirstChild(filter), id, FALSE);
    return pin ? &pin->Public.Pin : NULL;
}

PKSPIN NTAPI KsPinGetNextSiblingPin(PKSPIN pin)
{
    AVS_OBJECT *sibling = pin ? nextPin(KsGetNextSibling(pin), pin->Id, FALSE) : NULL;
    return sibling ? &sibling->Public.Pin : NULL;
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
    if (object && object->Filter) WkAvsLockControl(&object->Filter->Control);
}

VOID NTAPI KsReleaseControl(PVOID publicObject)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    if (object && object->Filter) WkAvsUnlockControl(&object->Filter->Control);
}

VOID NTAPI KsAcquireDevice(PKSDEVICE device)
{
    AVS_OBJECT *object = WkAvsObject(device);
    if (object && object->Type == AvsDevice) WkAvsLockControl(&object->Control);
}

VOID NTAPI KsReleaseDevice(PKSDEVICE device)
{
    AVS_OBJECT *object = WkAvsObject(device);
    if (object && object->Type == AvsDevice) WkAvsUnlockControl(&object->Control);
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
    BOOLEAN acquired;
    if (!object || object->Type != AvsFilter) return STATUS_INVALID_PARAMETER;
    acquired = WkAvsEnterControl(&object->Control);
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
    if (acquired) WkAvsUnlockControl(&object->Control);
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
    BOOLEAN acquired;
    if (!object || object->Type != AvsFilter || !pin || !id) return STATUS_INVALID_PARAMETER;
    acquired = WkAvsEnterControl(&object->Control);
    stride = filter->Descriptor->PinDescriptorSize;
    if (!stride && !filter->Descriptor->PinDescriptorsCount) stride = sizeof(*pin);
    if (stride < sizeof(*pin) || (stride & 3)) status = STATUS_INVALID_PARAMETER;
    else if (filter->Descriptor->PinDescriptorsCount >= AVS_MAX_BUFFER / stride)
        status = STATUS_INTEGER_OVERFLOW;
    else status = _KsEdit(filter->Bag, (PVOID *)&filter->Descriptor, sizeof(*d), sizeof(*d), AVS_TAG);
    if (NT_SUCCESS(status)) {
        d = (KSFILTER_DESCRIPTOR *)filter->Descriptor;
        oldBytes = d->PinDescriptorsCount * stride;
        copy = oldBytes ? (PVOID)d->PinDescriptors : NULL;
        initial = *pin; /* The source can be in the array that _KsEdit replaces. */
        status = _KsEdit(filter->Bag, &copy, oldBytes + stride, oldBytes, AVS_TAG);
        if (NT_SUCCESS(status)) {
            /* The API supplies a base descriptor. _KsEdit zeroes any new tail. */
            RtlCopyMemory((PUCHAR)copy + oldBytes, &initial, sizeof(initial));
            d->PinDescriptors = copy;
            d->PinDescriptorSize = stride;
            *id = d->PinDescriptorsCount++;
        }
    }
    if (acquired) WkAvsUnlockControl(&object->Control);
    return status;
}

static NTSTATUS setFactory(AVS_OBJECT *factory, BOOLEAN enable)
{
    ULONG i;
    NTSTATUS status = STATUS_SUCCESS;
    const KSFILTER_DESCRIPTOR *d = factory->Public.Factory.FilterDescriptor;
    PBOOLEAN enabled = factory->Links ? (PBOOLEAN)(factory->Links + factory->LinkCount) : NULL;
    for (i = 0; i < factory->LinkCount; ++i) {
        UNICODE_STRING *link = &factory->Links[i];
        NTSTATUS one;
        if (enabled[i] == enable) continue;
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
        } else enabled[i] = enable;
    }
    if (enable && !factory->Enabled && !NT_SUCCESS(status)) {
        /* Remember failed rollbacks too, so stop can retry those links. */
        while (i) {
            --i;
            if (enabled[i] && NT_SUCCESS(AvsEnable(&factory->Links[i], FALSE)))
                enabled[i] = FALSE;
        }
    }
    if (NT_SUCCESS(status)) factory->Enabled = enable;
    return status;
}

NTSTATUS NTAPI KsFilterFactorySetDeviceClassesState(PKSFILTERFACTORY factory, BOOLEAN enable)
{
    AVS_OBJECT *object = WkAvsObject(factory);
    NTSTATUS status;
    BOOLEAN acquired;
    if (!object || object->Type != AvsFactory) return STATUS_INVALID_PARAMETER;
    acquired = WkAvsEnterControl(&object->Device->Control);
    if (!object->Linked) status = STATUS_DELETE_PENDING;
    else if (enable && !object->Device->Public.Device.Started) status = STATUS_DEVICE_NOT_READY;
    else status = setFactory(object, enable);
    if (acquired) WkAvsUnlockControl(&object->Device->Control);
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
        factory->Links = WkAvsAlloc(descriptor->CategoriesCount * (sizeof(*factory->Links) + sizeof(BOOLEAN)));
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
    BOOLEAN acquired;
    if (result) *result = NULL;
    if (!device) return STATUS_INVALID_DEVICE_STATE;
    acquired = WkAvsEnterControl(&device->Control);
    status = newFactory(device, descriptor, reference, security, flags, sleep, wake, result);
    if (acquired) WkAvsUnlockControl(&device->Control);
    WkAvsDereference(device);
    return status;
}

static VOID removeFactory(AVS_OBJECT *factory)
{
    setFactory(factory, FALSE);
    unlinkChild(factory);
    WkAvsDereference(factory);
}

/* XP SP3 KsFreeObjectCreateItemsByContext (ks.sys 0x23df5, body 0x10a99)
 * builds a create-item template holding only Context and walks the header's
 * create items under its mutex. A NULL Context matches every item. Each match
 * not already marked is marked (entry flag 2) and loses the header's
 * reference; one whose reference count reaches zero moves to a local list,
 * newest first, and after the mutex each is given to its free callback (for a
 * filter factory: device classes off, then the factory released) and freed.
 * The stored context of a factory's create item is the KSFILTERFACTORY
 * (object + 0x6c, ks.sys 0x1e4fd). An item whose create callback is running
 * holds a second reference (0x19f9a): it stays creatable and is freed when
 * that create returns (0x19fe4). With nothing freed now the result is
 * STATUS_OBJECT_NAME_NOT_FOUND, else STATUS_SUCCESS. XP has no check on the
 * header (a bad one faults); here it is refused with STATUS_INVALID_PARAMETER. */
NTSTATUS NTAPI KsFreeObjectCreateItemsByContext(KSDEVICE_HEADER header, PVOID context)
{
    AVS_OBJECT *device = WkAvsObject(header), *factory;
    PLIST_ENTRY link, previous;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    BOOLEAN acquired;
    if (!device || device->Type != AvsDevice) return STATUS_INVALID_PARAMETER;
    acquired = WkAvsEnterControl(&device->Control);
    for (link = device->Children.Flink; link != &device->Children; link = link->Flink) {
        factory = CONTAINING_RECORD(link, AVS_OBJECT, Link);
        if (factory->Type != AvsFactory || factory->FreeMarked) continue;
        if (context && factory->CreateItem.Context != context) continue;
        factory->FreeMarked = TRUE;
        factory->FreeDeferred = factory == device->CreatingFactory;
    }
    /* Rescan from the tail after each removal: the list may change under it. */
    for (link = device->Children.Blink; link != &device->Children; link = previous) {
        previous = link->Blink;
        factory = CONTAINING_RECORD(link, AVS_OBJECT, Link);
        if (factory->Type != AvsFactory || !factory->FreeMarked || factory->FreeDeferred) continue;
        removeFactory(factory);
        status = STATUS_SUCCESS;
        previous = device->Children.Blink;
    }
    if (acquired) WkAvsUnlockControl(&device->Control);
    return status;
}

NTSTATUS NTAPI KsFilterFactoryUpdateCacheData(PKSFILTERFACTORY factory, const KSFILTER_DESCRIPTOR *desc)
{
    AVS_OBJECT *object = WkAvsObject(factory);
    NTSTATUS status;
    BOOLEAN acquired;
    if (!object || object->Type != AvsFactory) return STATUS_INVALID_PARAMETER;
    acquired = WkAvsEnterControl(&object->Device->Control);
    if (!desc) desc = factory->FilterDescriptor;
    status = validDescriptor(desc) && object->Enabled && desc->CategoriesCount == object->LinkCount ?
             WkAvsUpdateCache(object, desc) : STATUS_INVALID_PARAMETER;
    if (acquired) WkAvsUnlockControl(&object->Device->Control);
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
    registerUsbDevice(ext, ks->NextDeviceObject);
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
    if (ks->FunctionalDeviceObject) deleteFdo(ks->FunctionalDeviceObject, ks->NextDeviceObject);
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
    WkAvsLockControl(&device->Control);
    if (!--device->Creates) KeSetEvent(&device->CreateIdle, IO_NO_INCREMENT, FALSE);
    WkAvsUnlockControl(&device->Control);
}

VOID WkAvsControlDone(AVS_OBJECT *device)
{
    WkAvsLockControl(&device->Control);
    if (!--device->Controls) KeSetEvent(&device->ControlIdle, IO_NO_INCREMENT, FALSE);
    WkAvsUnlockControl(&device->Control);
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
    WkAvsLockControl(&device->Control);
    device->Quiescing = quiescing;
    updateProcessing(device);
    if (!quiescing && WkAvsDeviceReady(device)) resumePins(device);
    WkAvsUnlockControl(&device->Control);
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
    WkAvsLockControl(&device->Control);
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
        WkAvsUnlockControl(&device->Control);
        if (action == AvsCancel) WkAvsCancelRequests(object);
        else if (action == AvsDrain) KeWaitForSingleObject(&object->Idle, Executive, KernelMode, FALSE, NULL);
        else if (object->Type == AvsPin) {
            WkAvsLockControl(&device->Control);
            if (!device->Removing && !device->Surprise) {
                WkAvsLockControl(&object->Filter->Control);
                powerPin(object, (BOOLEAN)(action == AvsResume));
                WkAvsUnlockControl(&object->Filter->Control);
            }
            WkAvsUnlockControl(&device->Control);
        }
        WkAvsDereference(object);
        WkAvsLockControl(&device->Control);
    }
    WkAvsUnlockControl(&device->Control);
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

/* XP SP3 ks.sys 0x1e2a5 (after Start) and 0x26df3 (the PostStart work
 * item): PostStart runs first, then the device is started and its factories'
 * interfaces are turned on. A Start or PostStart answer of STATUS_PENDING
 * counts as success. An interface that cannot be turned on still fails the
 * start here (XP ignores that result; kept for the resource-failure path). */
static NTSTATUS finishStart(AVS_OBJECT *device, NTSTATUS status, BOOLEAN post)
{
    AVS_OBJECT *factory, *next;
    PKSDEVICE ks = &device->Public.Device;
    WkAvsLockControl(&device->Control);
    if (NT_SUCCESS(status) && (device->Removing || device->Surprise)) status = STATUS_DELETE_PENDING;
    if (NT_SUCCESS(status) && post) status = ks->Descriptor->Dispatch->PostStart(ks);
    if (NT_SUCCESS(status)) status = STATUS_SUCCESS;
    for (factory = KsGetFirstChild(device); NT_SUCCESS(status) && factory; factory = KsGetNextSibling(factory))
        status = setFactory(factory, TRUE);
    ks->Started = NT_SUCCESS(status);
    if (ks->Started) {
        /* Only the host fixture seeds UsbRemoving before a successful START. */
        setUsbRemoving(ks->FunctionalDeviceObject, FALSE);
    }
    else stopFactories(device);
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
    WkAvsUnlockControl(&device->Control);
    WkAvsTraceValue("AVStream: StartDevice completed NTSTATUS=0x", status);
    return status;
}

static VOID NTAPI postStartWork(PVOID context)
{
    AVS_OBJECT *device = context;
    finishStart(device, STATUS_SUCCESS, TRUE);
    WkAvsDereference(device);
}

/* The cancel IRP PnP sends after a query (also after a refused one) rolls
 * the query back, even when the lower driver rejects the cancel. The lower
 * failure is still the status returned to PnP. */
static VOID cancelQuery(AVS_OBJECT *device, PIRP irp, BOOLEAN stop)
{
    PKSDEVICE ks = &device->Public.Device;
    const KSDEVICE_DISPATCH *d = ks->Descriptor->Dispatch;
    PFNKSDEVICEIRPVOID cancel = d ? (stop ? d->CancelStop : d->CancelRemove) : NULL;
    WkAvsLockControl(&device->Control);
    if (cancel) cancel(ks, irp);
    if (stop) device->QueryStop = FALSE;
    else device->QueryRemove = FALSE;
    updateProcessing(device);
    if (WkAvsDeviceReady(device)) resumePins(device);
    WkAvsUnlockControl(&device->Control);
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
        WkAvsLockControl(&device->Control);
        if (device->Removing || (device->Surprise && minor == IRP_MN_SURPRISE_REMOVAL)) {
            WkAvsUnlockControl(&device->Control);
            WkAvsDereference(device);
            return WkAvsComplete(irp, STATUS_DELETE_PENDING);
        }
        /* Control serializes PnP and admission. Stream completion needs
         * this one-way state without waiting for the device mutex. */
        KeAcquireSpinLock(&device->RemovalLock, &old);
        if (minor == IRP_MN_REMOVE_DEVICE) device->Removing = TRUE;
        else device->Surprise = TRUE;
        KeReleaseSpinLock(&device->RemovalLock, old);
        setUsbRemoving(fdo, TRUE);
        updateProcessing(device);
        WkAvsUnlockControl(&device->Control);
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
        /* XP SP3 ks.sys 0x1dd6a / 0x1e2a5: the lower stack starts first, then
         * the minidriver's Start gets the PnP IRP itself. With a PostStart
         * the rest is a delayed work item (0x2181a) and the IRP is completed
         * with Start's answer at once; without one the device starts now.
         * STATUS_PENDING leaves the IRP to the minidriver, which completes it
         * with KsCompletePendingRequest (0x12efb: IoCompleteRequest). */
        BOOLEAN post = FALSE, admitted = FALSE;
        status = lowerSync(ks->NextDeviceObject, irp, FALSE);
        WkAvsTraceValue("AVStream: lower START NTSTATUS=0x", status);
        if (!NT_SUCCESS(status)) break;
        WkAvsLockControl(&device->Control);
        if (device->Removing || device->Surprise) status = STATUS_DELETE_PENDING;
        else if (device->Starting) status = STATUS_DEVICE_BUSY;
        else {
            admitted = TRUE;
            device->Starting = TRUE;
            KeResetEvent(&device->StartIdle);
            if (d && d->Start) {
                status = d->Start(ks, irp,
                    stack->Parameters.StartDevice.AllocatedResourcesTranslated,
                    stack->Parameters.StartDevice.AllocatedResources);
                WkAvsTraceValue("AVStream: minidriver START NTSTATUS=0x", status);
            }
            post = NT_SUCCESS(status) && d && d->PostStart;
        }
        WkAvsUnlockControl(&device->Control);
        if (!admitted) break;
        if (post) {
            WkAvsReference(device);
            ExInitializeWorkItem(&device->StartWork, postStartWork, device);
            ExQueueWorkItem(&device->StartWork, DelayedWorkQueue);
        } else {
            NTSTATUS started = finishStart(device, status, FALSE);
            if (status != STATUS_PENDING) status = started;
        }
        WkAvsUnlock(&device->Transition);
        WkAvsDereference(device);
        if (status == STATUS_PENDING) return status;
        return WkAvsComplete(irp, status);
    }
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
        /* XP SP3 ks.sys 0x2190d / 0x218da: under the device mutex, Information
         * cleared, the lower stack asked first, and only after its success
         * I/O is held and the minidriver asked. A refusal is rolled back by
         * the cancel IRP PnP then sends. STATUS_PENDING leaves the IRP to the
         * minidriver (KsCompletePendingRequest). */
        WkAvsLockControl(&device->Control);
        irp->IoStatus.Information = 0;
        status = lowerSync(ks->NextDeviceObject, irp, FALSE);
        if (NT_SUCCESS(status)) {
            if (minor == IRP_MN_QUERY_STOP_DEVICE) device->QueryStop = TRUE;
            else device->QueryRemove = TRUE;
            updateProcessing(device);
            if (minor == IRP_MN_QUERY_STOP_DEVICE && d && d->QueryStop) status = d->QueryStop(ks, irp);
            if (minor == IRP_MN_QUERY_REMOVE_DEVICE && d && d->QueryRemove) status = d->QueryRemove(ks, irp);
        }
        WkAvsUnlockControl(&device->Control);
        if (status == STATUS_PENDING) {
            WkAvsUnlock(&device->Transition);
            WkAvsDereference(device);
            return status;
        }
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
        WkAvsLockControl(&device->Control);
        stopFactories(device);
        updateProcessing(device);
        WkAvsUnlockControl(&device->Control);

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
        WkAvsLockControl(&device->Control);
        for (factory = KsGetFirstChild(device); factory; factory = next) {
            next = KsGetNextSibling(factory);
            if (minor == IRP_MN_REMOVE_DEVICE) WkAvsDrainBag(factory);
            if (minor == IRP_MN_REMOVE_DEVICE || (minor == IRP_MN_STOP_DEVICE &&
                (factory->CreateItem.Flags & KSCREATE_ITEM_FREEONSTOP)))
                removeFactory(factory);
        }
        WkAvsUnlockControl(&device->Control);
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
            deleteFdo(fdo, ks->NextDeviceObject);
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
    WkAvsLockControl(&device->Control);
    if (!ks->Started || device->Removing || device->Surprise) {
        WkAvsUnlockControl(&device->Control);
        return FALSE;
    }
    if (d && d->SetPower) d->SetPower(ks, irp, next, previous);
    for (factory = KsGetFirstChild(device); factory; factory = KsGetNextSibling(factory)) {
        PFNKSFILTERFACTORYPOWER callback = next == PowerDeviceD0 ? factory->Wake : factory->Sleep;
        if (callback) callback(&factory->Public.Factory, next);
    }
    WkAvsUnlockControl(&device->Control);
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
    WkAvsLockControl(&device->Control);
    if (device->Removing || device->Surprise) status = STATUS_DELETE_PENDING;
    WkAvsUnlockControl(&device->Control);
    if (!NT_SUCCESS(status)) return status;
    if (s->MinorFunction == IRP_MN_SET_POWER && isDevice) return devicePower(device, irp);
    if (s->MinorFunction == IRP_MN_QUERY_POWER && d && d->QueryPower) {
        WkAvsLockControl(&device->Control);
        status = d->QueryPower(ks, irp, isDevice ? s->Parameters.Power.State.DeviceState : ks->DevicePowerState,
            ks->DevicePowerState, isDevice ? PowerSystemUnspecified : s->Parameters.Power.State.SystemState,
            isDevice ? PowerSystemUnspecified : ks->SystemPowerState, s->Parameters.Power.ShutdownType);
        WkAvsUnlockControl(&device->Control);
        /* XP SP3 ks.sys 0x26871: the answer is stored in the IRP; any
         * success, STATUS_PENDING included, passes the IRP down. */
        irp->IoStatus.Status = status;
        if (!NT_SUCCESS(status)) return status;
        if (s->MinorFunction == IRP_MN_QUERY_POWER) return lowerSync(ks->NextDeviceObject, irp, TRUE);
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
    WkAvsLockControl(&object->Device->Control);
    WkAvsLockControl(&object->Filter->Control);
    unlinkChild(object);
    WkAvsUnlockControl(&object->Filter->Control);
    WkAvsUnlockControl(&object->Device->Control);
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
    WkAvsLockControl(&d->Control);
    WkAvsLockControl(&object->Filter->Control);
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
        if (NT_SUCCESS(status)) {
            PFILE_OBJECT related = request->File->RelatedFileObject;
            /* XP SP3 ks.sys 0x11db0 / 0x11e3d: keep filter CLOSE behind pin CLOSE
             * even when the filter handle is cleaned up first. */
            status = ObReferenceObjectByPointer(related, 0, NULL, KernelMode);
            if (NT_SUCCESS(status)) object->ParentFile = related;
        }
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
    WkAvsUnlockControl(&object->Filter->Control);
    WkAvsUnlockControl(&d->Control);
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
    {
        AVS_OBJECT *instance;
        ULONG count = 0;
        /* Pending creates still consume an admission slot. */
        for (instance = nextPin(KsGetFirstChild(filter), live->Id, TRUE); instance;
             instance = nextPin(KsGetNextSibling(instance), live->Id, TRUE)) ++count;
        if (count >= pin->InstancesPossible) return STATUS_INSUFFICIENT_RESOURCES;
    }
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
        status = ObReferenceObjectByHandle(object->Connect->PinToHandle, FILE_READ_DATA | FILE_WRITE_DATA,
                                           AVS_TYPE_IMPORT(IoFileObjectType),
                                           irp->RequestorMode, (PVOID *)&object->Peer, NULL);
        if (!NT_SUCCESS(status)) return status;
        peer = WkAvsFromFile(object->Peer);
        if (!peer && irp->RequestorMode != KernelMode) return STATUS_ACCESS_DENIED;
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

#if defined(WK_AVS_VMM) || defined(WK_AVS_NATIVE) || defined(WK_AVS_TEST)
/* Windows 95 and 98 have no subject security context, token or
 * SeAccessCheck (the 98 family exports none). A program there has every
 * right a program gets on the system: the XP caller it stands for is an
 * interactive member of the local Administrators, a token of Everyone,
 * LOCAL, INTERACTIVE, Authenticated Users, BUILTIN\Administrators and
 * BUILTIN\Users with no privilege enabled (not SYSTEM: an XP program is
 * not). The factory's descriptor is evaluated against that caller as XP's
 * SeAccessCheck evaluates it: DACL in order, inherit-only ACEs skipped, ACE
 * masks not mapped, the owner's implicit READ_CONTROL and WRITE_DAC, no DACL
 * granting all, ACCESS_SYSTEM_SECURITY needing a privilege the caller does
 * not hold. */
#define AVS_SE_DACL_PRESENT   0x0004
#define AVS_SE_SELF_RELATIVE  0x8000
#define AVS_INHERIT_ONLY_ACE  0x08
#define AVS_ACCESS_ALLOWED    0
#define AVS_ACCESS_DENIED     1
#define AVS_GENERIC_READ      0x80000000UL
#define AVS_GENERIC_WRITE     0x40000000UL
#define AVS_GENERIC_EXECUTE   0x20000000UL
#define AVS_GENERIC_ALL       0x10000000UL
#define AVS_MAXIMUM_ALLOWED   0x02000000UL
#define AVS_SYSTEM_SECURITY   0x01000000UL
#define AVS_READ_CONTROL      0x00020000UL
#define AVS_WRITE_DAC         0x00040000UL
#define AVS_FILE_READ         0x00120089UL     /* FILE_GENERIC_READ (wdm.h) */
#define AVS_FILE_WRITE        0x00120116UL     /* FILE_GENERIC_WRITE */
#define AVS_FILE_EXECUTE      0x001200A0UL     /* FILE_GENERIC_EXECUTE */
#define AVS_FILE_ALL          0x001F01FFUL     /* FILE_ALL_ACCESS */
#define AVS_STATUS_PRIVILEGE_NOT_HELD ((NTSTATUS)0xC0000061L)

typedef struct { UCHAR Revision, Sbz1; USHORT Control; PVOID Owner, Group, Sacl, Dacl; } AVS_SD_ABSOLUTE;
typedef struct { UCHAR Revision, Sbz1; USHORT Control; ULONG Owner, Group, Sacl, Dacl; } AVS_SD_RELATIVE;

static const UCHAR avs9xSids[][16] = {
    {1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0},                         /* S-1-1-0 Everyone */
    {1, 1, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0},                         /* S-1-2-0 LOCAL */
    {1, 1, 0, 0, 0, 0, 0, 5, 4, 0, 0, 0},                         /* S-1-5-4 INTERACTIVE */
    {1, 1, 0, 0, 0, 0, 0, 5, 11, 0, 0, 0},                        /* S-1-5-11 Authenticated Users */
    {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0},         /* S-1-5-32-544 Administrators */
    {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x21, 2, 0, 0}          /* S-1-5-32-545 Users */
};

static BOOLEAN avs9xHasSid(const UCHAR *sid, ULONG room)
{
    ULONG i, j, length;
    if (!sid || room < 8 || sid[0] != 1 || sid[1] > 15) return FALSE;
    length = 8 + 4 * (ULONG)sid[1];
    if (length > room) return FALSE;
    for (i = 0; i < sizeof(avs9xSids) / sizeof(avs9xSids[0]); ++i) {
        if (8 + 4 * (ULONG)avs9xSids[i][1] != length) continue;
        for (j = 0; j < length && sid[j] == avs9xSids[i][j]; ++j) ;
        if (j == length) return TRUE;
    }
    return FALSE;
}

static ACCESS_MASK avsMapFileGeneric(ACCESS_MASK mask)
{
    if (mask & AVS_GENERIC_READ) mask |= AVS_FILE_READ;
    if (mask & AVS_GENERIC_WRITE) mask |= AVS_FILE_WRITE;
    if (mask & AVS_GENERIC_EXECUTE) mask |= AVS_FILE_EXECUTE;
    if (mask & AVS_GENERIC_ALL) mask |= AVS_FILE_ALL;
    return mask & ~(AVS_GENERIC_READ | AVS_GENERIC_WRITE | AVS_GENERIC_EXECUTE | AVS_GENERIC_ALL);
}

/* The owner and DACL of an absolute or self-relative descriptor: NULL when
 * absent, *bad when a self-relative offset points into the header. The
 * descriptor is the minidriver's own kernel memory, trusted as XP's
 * SeAccessCheck trusts it (no length goes with it). */
static const UCHAR *avsSdPart(const UCHAR *sd, BOOLEAN dacl, BOOLEAN *bad)
{
    USHORT control = ((const AVS_SD_ABSOLUTE *)sd)->Control;
    if (control & AVS_SE_SELF_RELATIVE) {
        const AVS_SD_RELATIVE *r = (const AVS_SD_RELATIVE *)sd;
        ULONG offset = dacl ? r->Dacl : r->Owner;
        if (!offset) return NULL;
        if (offset < sizeof(*r)) {
            *bad = TRUE;
            return NULL;
        }
        return sd + offset;
    }
    return (const UCHAR *)(dacl ? ((const AVS_SD_ABSOLUTE *)sd)->Dacl : ((const AVS_SD_ABSOLUTE *)sd)->Owner);
}

NTSTATUS WkAvsCheck9xAccess(PSECURITY_DESCRIPTOR descriptor, ACCESS_MASK desired, ACCESS_MASK *result)
{
    const UCHAR *sd = descriptor, *dacl, *owner, *ace, *end;
    ACCESS_MASK granted = 0, denied = 0, remaining;
    BOOLEAN maximum, bad = FALSE;
    ULONG count, i;
    USHORT size;
    *result = 0;
    if (!sd || sd[0] != 1) return STATUS_ACCESS_DENIED;
    desired = avsMapFileGeneric(desired);
    if (!desired) return STATUS_ACCESS_DENIED;
    if (desired & AVS_SYSTEM_SECURITY) return AVS_STATUS_PRIVILEGE_NOT_HELD;
    maximum = (desired & AVS_MAXIMUM_ALLOWED) != 0;
    desired &= ~AVS_MAXIMUM_ALLOWED;
    dacl = ((const AVS_SD_ABSOLUTE *)sd)->Control & AVS_SE_DACL_PRESENT ? avsSdPart(sd, TRUE, &bad) : NULL;
    if (bad) return STATUS_ACCESS_DENIED;
    if (!dacl) {
        *result = maximum ? desired | AVS_FILE_ALL : desired;
        return STATUS_SUCCESS;
    }
    owner = avsSdPart(sd, FALSE, &bad);
    if (owner && avs9xHasSid(owner, 8 + 4 * 15)) granted = AVS_READ_CONTROL | AVS_WRITE_DAC;
    size = *(const USHORT *)(dacl + 2);
    count = *(const USHORT *)(dacl + 4);
    if (dacl[0] < 2 || size < 8) return STATUS_ACCESS_DENIED;
    remaining = desired & ~granted;
    end = dacl + size;
    for (ace = dacl + 8, i = 0; i < count; ++i, ace += size) {
        ACCESS_MASK mask;
        if ((ULONG)(end - ace) < 8) return STATUS_ACCESS_DENIED;
        size = *(const USHORT *)(ace + 2);
        if (size < 8 || size > (ULONG)(end - ace)) return STATUS_ACCESS_DENIED;
        if (ace[1] & AVS_INHERIT_ONLY_ACE) continue;
        if (ace[0] != AVS_ACCESS_ALLOWED && ace[0] != AVS_ACCESS_DENIED) continue;
        if (size < 16 || !avs9xHasSid(ace + 8, (ULONG)size - 8)) continue;
        mask = *(const ACCESS_MASK *)(ace + 4);
        if (maximum) {
            /* ACCESS_SYSTEM_SECURITY comes only from a privilege */
            if (ace[0] == AVS_ACCESS_ALLOWED) granted |= mask & ~denied & ~AVS_SYSTEM_SECURITY;
            else denied |= mask & ~granted;
        } else if (ace[0] == AVS_ACCESS_ALLOWED) remaining &= ~mask;
        else if (mask & remaining) return STATUS_ACCESS_DENIED;
        if (!maximum && !remaining) break;
    }
    if (maximum) {
        if ((desired & ~granted) || !granted) return STATUS_ACCESS_DENIED;
        *result = granted;
        return STATUS_SUCCESS;
    }
    if (remaining) return STATUS_ACCESS_DENIED;
    *result = desired;
    return STATUS_SUCCESS;
}
#endif

/* XP SP3 ks.sys 0x1a0cf: a create from user mode on a named create item
 * with a security descriptor is checked by SeAccessCheck against
 * IO_SECURITY_CONTEXT.DesiredAccess, nothing previously granted, the file
 * object generic mapping, UserMode; what it grants is added to the access
 * state (0x20c23). */
static NTSTATUS accessFactory(AVS_OBJECT *factory, PIRP irp, PIO_STACK_LOCATION stack)
{
    ACCESS_MASK granted = 0;
#if !defined(WK_AVS_VMM) && !defined(WK_AVS_TEST)
    NTSTATUS status;
    PACCESS_STATE access;
    GENERIC_MAPPING mapping = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
#ifdef WK_AVS_NATIVE
    AVS_ACCESS_CHECK checkAccess;
#endif
#endif
    if (!factory->CreateItem.SecurityDescriptor || irp->RequestorMode == KernelMode ||
        !factory->CreateItem.ObjectClass.Length) return STATUS_SUCCESS;
    if (!stack->Parameters.Create.SecurityContext) return STATUS_ACCESS_DENIED;
#if defined(WK_AVS_VMM) || defined(WK_AVS_TEST)
    /* Windows 95: no access state; the 9x caller (above). */
    return WkAvsCheck9xAccess(factory->CreateItem.SecurityDescriptor,
                              stack->Parameters.Create.SecurityContext->DesiredAccess, &granted);
#else
    access = stack->Parameters.Create.SecurityContext->AccessState;
#ifdef WK_AVS_NATIVE
    /* The 98 family has no SeAccessCheck export: the 9x caller. Where the
     * system has it, a create without an access state is refused. */
    checkAccess = (AVS_ACCESS_CHECK)WkW120AvsAccessCheckRoutine();
    if (checkAccess && !access) return STATUS_ACCESS_DENIED;
    if (!checkAccess) {
        status = WkAvsCheck9xAccess(factory->CreateItem.SecurityDescriptor,
                                    stack->Parameters.Create.SecurityContext->DesiredAccess, &granted);
    } else
        checkAccess(factory->CreateItem.SecurityDescriptor, &access->SubjectSecurityContext, FALSE,
#else
    if (!access) return STATUS_ACCESS_DENIED;
    SeAccessCheck(factory->CreateItem.SecurityDescriptor, &access->SubjectSecurityContext, FALSE,
#endif
                  stack->Parameters.Create.SecurityContext->DesiredAccess, 0,
                  NULL, &mapping, UserMode, &granted, &status);
    if (NT_SUCCESS(status) && access) {
        access->PreviouslyGrantedAccess |= granted;
        access->RemainingDesiredAccess &= ~(granted | MAXIMUM_ALLOWED);
    }
    return status;
#endif
}

static NTSTATUS NTAPI dispatchCreate(PDEVICE_OBJECT fdo, PIRP irp)
{
    AVS_OBJECT *device = referenceDevice(fdo), *object = NULL, *parent, *creating, *outerCreating = NULL;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT file = stack->FileObject;
    const UCHAR *allocator = NULL;
    AVS_REQUEST *request = NULL;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (!device) return WkAvsComplete(irp, STATUS_DELETE_PENDING);
    /* Qualification traces: what the system's I/O manager hands a create. */
    WkAvsTraceValue("AVStream: create name bytes=0x", file ? file->FileName.Length : 0xffffffffUL);
    WkAvsTraceValue("AVStream: create related file=0x", file ? (ULONG)(ULONG_PTR)file->RelatedFileObject : 0);
    WkAvsTraceValue("AVStream: create RequestorMode=0x", (ULONG)irp->RequestorMode);
    WkAvsTraceValue("AVStream: create stack flags=0x", (ULONG)stack->Flags);
    WkAvsLockControl(&device->Control);
    outerCreating = device->CreatingFactory;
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
                device->CreatingFactory = f;
                WkAvsReference(f);
            }
            if (NT_SUCCESS(status)) {
                object = newObject(AvsFilter, f);
                status = object ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
                if (object) object->Public.Filter.Descriptor = f->Public.Factory.FilterDescriptor;
            }
        }
    }
    if (object) {
        AVS_OBJECT *filter = object->Filter;
        WkAvsLockControl(&filter->Control);
        if (object->Type == AvsPin) {
            status = preparePin(object, irp);
            WkAvsTraceValue("AVStream: pin create prepared NTSTATUS=0x", (ULONG)status);
        }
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
        WkAvsUnlockControl(&filter->Control);
        WkAvsDereference(object);
    }
    creating = device->CreatingFactory != outerCreating ? device->CreatingFactory : NULL;
    device->CreatingFactory = outerCreating;
    WkAvsUnlockControl(&device->Control);
    WkAvsTraceValue("AVStream: create dispatch NTSTATUS=0x", (ULONG)status);
    status = request ? WkAvsReturnRequest(request, status) : WkAvsComplete(irp, status);
    if (creating) {
        /* XP drops the create's reference on the item when the factory's
         * create returns (ks.sys 0x19fe4); a free asked for meanwhile
         * completes then. */
        WkAvsLockControl(&device->Control);
        if (creating->FreeDeferred) {
            creating->FreeDeferred = FALSE;
            if (creating->Linked) removeFactory(creating);
        }
        WkAvsUnlockControl(&device->Control);
        WkAvsDereference(creating);
    }
    WkAvsDereference(device);
    return status;
}

static VOID cleanFile(AVS_OBJECT *object)
{
    AVS_TRACE(("host: AVStream clean object %p waiting for filter control\n", object));
    WkAvsLockControl(&object->Filter->Control);
    object->Cleaning = TRUE;
    WkAvsUnlockControl(&object->Filter->Control);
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
        WkAvsLockControl(&device->Control);
        object = firstFileLeaf(device);
        if (object) {
            WkAvsReference(object);
            opened = object->File != NULL;
        }
        WkAvsUnlockControl(&device->Control);
        if (!object) return;
        if (opened) {
            cleanFile(object);
            KeWaitForSingleObject(&object->Idle, Executive, KernelMode, FALSE, NULL);
            WkAvsLockControl(&object->Filter->Control);
            if (object->File && object->CloseReserve) {
                close = object->CloseReserve;
                object->CloseReserve = NULL;
                WkAvsBindInternalClose(close, object, finishClose);
            }
            WkAvsUnlockControl(&object->Filter->Control);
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
    WkAvsTraceValue("AVStream: cleanup file=0x", (ULONG)(ULONG_PTR)IoGetCurrentIrpStackLocation(irp)->FileObject);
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
    PFILE_OBJECT parentFile;
    /* Close has returned and its request still owns the pin and its storage.
     * Run bag callbacks before unlinking and outside device and filter control. */
    AVS_TRACE(("host: AVStream finish close object %p request %p status %08lx\n",
               object, request, (ULONG)status));
    WkAvsDrainBag(object);
    AVS_TRACE(("host: AVStream close object %p waiting for device control\n", object));
    WkAvsLockControl(&object->Device->Control);
    AVS_TRACE(("host: AVStream close object %p waiting for filter control to unlink\n", object));
    WkAvsLockControl(&object->Filter->Control);
    AVS_TRACE(("host: AVStream close object %p unlink file %p\n", object, request->File));
    setFileContext(object, request->File, FALSE);
    object->File = NULL;
    parentFile = object->ParentFile;
    object->ParentFile = NULL;
    unlinkChild(object);
    WkAvsUnlockControl(&object->Filter->Control);
    WkAvsUnlockControl(&object->Device->Control);
    AVS_TRACE(("host: AVStream close object %p release file reference\n", object));
    WkAvsDereference(object); /* file ownership */
    AVS_TRACE(("host: AVStream finish close exit request %p\n", request));
    if (parentFile) {
        /* Releasing the filter file can dispatch its close synchronously. */
        WkAvsTraceValue("AVStream: pin close released filter file=0x", (ULONG)(ULONG_PTR)parentFile);
        ObDereferenceObject(parentFile);
    }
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
        WkAvsLockControl(&device->Control);
        stop = device->Public.Device.Started && !device->Quiescing && !device->Removing && !device->Surprise;
        if (stop && !device->Controls++) KeResetEvent(&device->ControlIdle);
        WkAvsUnlockControl(&device->Control);
    }
    AVS_TRACE(("host: AVStream invoke close object %p waiting for filter control\n", object));
    WkAvsLockControl(&object->Filter->Control);
    if (stop) {
        stopClosingPin(object);
        /* Control rundown takes the device mutex. Drop filter control
         * first to keep the device-then-filter lock order. */
        WkAvsUnlockControl(&object->Filter->Control);
        WkAvsControlDone(device);
        WkAvsLockControl(&object->Filter->Control);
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
    WkAvsUnlockControl(&object->Filter->Control);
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
    WkAvsTraceValue("AVStream: close file=0x", (ULONG)(ULONG_PTR)IoGetCurrentIrpStackLocation(irp)->FileObject);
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
    WkAvsLockControl(&object->Filter->Control);
    request = object->CloseReserve;
    if (!request) {
        WkAvsUnlockControl(&object->Filter->Control);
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
        WkAvsUnlockControl(&object->Filter->Control);
        WkAvsDereference(object);
        AVS_TRACE(("host: AVStream close dispatch exit pending\n"));
        return STATUS_PENDING;
    }
    WkAvsUnlockControl(&object->Filter->Control);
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
