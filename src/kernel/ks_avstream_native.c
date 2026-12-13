/* The private KS resolver of the WDM supplement (design record 0050, section 4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "pebind.h"
#include "ks_avstream_trace.h"

#if defined(WK_AVS_QEMU_UHCI) || defined(WK_AVS_NATIVE_TEST)
#ifdef _MSC_VER
#include <usbdi.h>
#else
#include <usb.h>
#endif

/* XP DDK 5.1.2600.1106 inc/ddk/wdm/wxp/usbbusif.h. Use the
 * 2000 DDK WDM types where that kit does not yet declare USBDI V1. */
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
} AVS_UHCI_BUS;

static const GUID avsUsbBus = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
#define AVS_UHCI_V0_SIZE FIELD_OFFSET(AVS_UHCI_BUS, IsHighSpeed)
/* CTL_CODE(FILE_DEVICE_USB, USB_SUBMIT_URB, METHOD_NEITHER, FILE_ANY_ACCESS), usbdi.h. */
#define AVS_IOCTL_SUBMIT_URB 0x00220003UL
#ifdef _MSC_VER
typedef char AVS_UHCI_ABI[sizeof(AVS_UHCI_BUS) == 0x24 && AVS_UHCI_V0_SIZE == 0x20 ? 1 : -1];
#endif

static VOID NTAPI uhciReference(PVOID device)
{
    ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
}

static VOID NTAPI uhciDereference(PVOID device) { ObDereferenceObject(device); }

static VOID NTAPI uhciVersion(PVOID device, PULONG version, PULONG capabilities)
{
    (void)device;
    if (version) {
        version[0] = 0; /* No USBDI revision reported by this stack. */
        version[1] = 0x0110; /* USB 1.1 fixture controller. */
    }
    if (capabilities) *capabilities = 0;
}

static NTSTATUS NTAPI uhciTime(PVOID device, PULONG frame)
{ (void)device; (void)frame; return STATUS_NOT_SUPPORTED; }

static NTSTATUS NTAPI uhciIsoOut(PVOID device, PVOID urb)
{ (void)device; (void)urb; return STATUS_NOT_SUPPORTED; }

static NTSTATUS NTAPI uhciInformation(PVOID device, ULONG level, PVOID buffer, PULONG length, PULONG actual)
{ (void)device; (void)level; (void)buffer; (void)length; (void)actual; return STATUS_NOT_SUPPORTED; }

static BOOLEAN NTAPI uhciHighSpeed(PVOID context) { (void)context; return FALSE; }

static NTSTATUS NTAPI uhciQueryDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* Use an owned IRP so a synchronous or pending native query cannot
 * complete the caller's IRP before its interface has been checked. */
static NTSTATUS uhciQuery(PDEVICE_OBJECT lower, PIO_STACK_LOCATION stack, AVS_UHCI_BUS *bus)
{
    PIRP query = IoAllocateIrp(lower->StackSize, FALSE);
    PIO_STACK_LOCATION next;
    KEVENT done;
    NTSTATUS status;
    if (!query) return STATUS_INSUFFICIENT_RESOURCES;
    next = IoGetNextIrpStackLocation(query);
    RtlCopyMemory(next, stack, FIELD_OFFSET(IO_STACK_LOCATION, CompletionRoutine));
    next->Control = 0;
    next->Parameters.QueryInterface.Interface = (PVOID)bus;
    query->IoStatus.Status = STATUS_NOT_SUPPORTED;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoSetCompletionRoutine(query, uhciQueryDone, &done, TRUE, TRUE, TRUE);
    status = IoCallDriver(lower, query);
    if (status == STATUS_PENDING) KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    status = query->IoStatus.Status;
    IoFreeIrp(query);
    WkAvsTraceValue("WKW120: native USBDI query NTSTATUS=0x", status);
    WkAvsTraceValue("WKW120: native USBDI size=0x", bus->Size);
    WkAvsTraceValue("WKW120: native USBDI version=0x", bus->Version);
    return status;
}

NTSTATUS FASTCALL WkAvsUhciCall(PDEVICE_OBJECT lower, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    AVS_UHCI_BUS bus;
    NTSTATUS status;
    if (stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
        stack->Parameters.DeviceIoControl.IoControlCode == AVS_IOCTL_SUBMIT_URB &&
        WkAvsUsbIsRemoving(lower)) {
        struct _URB_HEADER *urb = stack->Parameters.Others.Argument1;
        if (urb && urb->Length >= sizeof(*urb))
            urb->Status = (LONG)0xC0007005UL; /* usbdi.h USBD_STATUS_DEVICE_GONE */
        /* Enter the lower slot as IoCallDriver would so completion unwinds
         * to the caller and runs its completion routine. */
        IoSetNextIrpStackLocation(irp);
        stack->DeviceObject = lower;
        irp->IoStatus.Information = 0;
        return WkAvsComplete(irp, STATUS_DEVICE_NOT_CONNECTED);
    }
    if (stack->MajorFunction != IRP_MJ_PNP || stack->MinorFunction != IRP_MN_QUERY_INTERFACE ||
        stack->Parameters.QueryInterface.Version != 1 ||
        stack->Parameters.QueryInterface.Size != sizeof(bus) ||
        !stack->Parameters.QueryInterface.InterfaceType ||
        RtlCompareMemory(stack->Parameters.QueryInterface.InterfaceType, &avsUsbBus,
                         sizeof(avsUsbBus)) != sizeof(avsUsbBus) ||
        !stack->Parameters.QueryInterface.Interface || stack->Parameters.QueryInterface.InterfaceSpecificData ||
        irp->RequestorMode != KernelMode || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return IoCallDriver(lower, irp);

    RtlZeroMemory(&bus, sizeof(bus));
    status = uhciQuery(lower, stack, &bus);
    if (status == STATUS_NOT_SUPPORTED || status == STATUS_NOINTERFACE) {
        /* IRP_MN_QUERY_INTERFACE transfers one reference on success.
         * The callbacks account for any additional consumer references. */
        status = ObReferenceObjectByPointer(lower, 0, NULL, KernelMode);
        if (NT_SUCCESS(status)) {
            bus.Context = lower;
            bus.Reference = uhciReference;
            bus.Dereference = uhciDereference;
            bus.GetVersion = uhciVersion;
            bus.QueryTime = uhciTime;
            bus.SubmitIsoOut = uhciIsoOut;
            bus.QueryInformation = uhciInformation;
            bus.IsHighSpeed = uhciHighSpeed;
            bus.Size = sizeof(bus);
            bus.Version = 1;
            WkAvsTrace("WKW120: UHCI fixture supplied USBDI V1\r\n");
        }
    } else if (NT_SUCCESS(status)) {
        if (bus.Size == AVS_UHCI_V0_SIZE && bus.Version == 0 && bus.Reference && bus.Dereference) {
            bus.IsHighSpeed = uhciHighSpeed;
            bus.Size = sizeof(bus);
            bus.Version = 1;
            WkAvsTrace("WKW120: UHCI fixture extended native USBDI V0\r\n");
        } else if (bus.Size != sizeof(bus) || bus.Version != 1 || !bus.IsHighSpeed ||
                   !bus.Reference || !bus.Dereference) {
            if (bus.Size >= FIELD_OFFSET(AVS_UHCI_BUS, GetVersion) && bus.Dereference)
                bus.Dereference(bus.Context);
            status = STATUS_INVALID_DEVICE_STATE;
        }
    }
    if (NT_SUCCESS(status)) *(AVS_UHCI_BUS *)stack->Parameters.QueryInterface.Interface = bus;

    /* Complete from the same stack location IofCallDriver would enter. */
    IoSetNextIrpStackLocation(irp);
    stack->DeviceObject = lower;
    return WkAvsComplete(irp, status);
}
#endif

#ifdef WK_AVS_QEMU_KS_START
static PVOID NTAPI fixtureCurrentThread(VOID) { return KeGetCurrentThread(); }
static VOID NTAPI fixtureInitializeLock(PKSPIN_LOCK lock) { KeInitializeSpinLock(lock); }
static KIRQL FASTCALL fixtureAcquireLock(PKSPIN_LOCK lock) { return KfAcquireSpinLock(lock); }
static VOID FASTCALL fixtureReleaseLock(PKSPIN_LOCK lock, KIRQL old) { KfReleaseSpinLock(lock, old); }

static const WK_AVS_START_OPS fixtureStartOps = {
    fixtureCurrentThread, fixtureInitializeLock, fixtureAcquireLock, fixtureReleaseLock
};
#endif

#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
/* Keep the native KS file objects and queue. An upper device gives the
 * supplement a completion slot for the original thread's stream IRP
 * (Windows 2000 DDK ntddk.h, IoSetCompletionRoutine and IoCancelIrp). */
typedef struct {
    PDRIVER_ADD_DEVICE Add;
    PDRIVER_DISPATCH Major[IRP_MJ_MAXIMUM_FUNCTION + 1];
} AVS_NATIVE_DRIVER;

typedef struct {
    ULONG Signature;
    PDEVICE_OBJECT Lower;
    KSPIN_LOCK Lock;
    LIST_ENTRY Reads;
    KEVENT Submitted, Drained;
    ULONG Submitting;
    BOOLEAN Removing, Final;
} AVS_NATIVE_FILTER;

#define AVS_NATIVE_SIGNATURE 0x46414b57UL

typedef struct {
    LIST_ENTRY Link;
    AVS_NATIVE_FILTER *Filter;
    PIRP Irp;
    NTSTATUS Status;
    BOOLEAN Stream, Dispatching, CancelIssued, Cancelling, Completed;
} AVS_NATIVE_READ;

static UCHAR nativeFilterKey;

static VOID nativeReadStatus(AVS_NATIVE_READ *read, PIRP irp)
{
    if (read->Filter->Removing) {
        irp->IoStatus.Status = STATUS_DEVICE_REMOVED;
        irp->IoStatus.Information = 0;
    } else if (read->Stream && irp->Cancel &&
               irp->IoStatus.Status == STATUS_SUCCESS && !irp->IoStatus.Information) {
        /* Some native queues retire a cancelled, empty request as success. */
        irp->IoStatus.Status = STATUS_CANCELLED;
    }
}

static VOID nativeUnlinkRead(AVS_NATIVE_READ *read)
{
    AVS_NATIVE_FILTER *filter = read->Filter;
    RemoveEntryList(&read->Link);
    if (IsListEmpty(&filter->Reads)) KeSetEvent(&filter->Drained, IO_NO_INCREMENT, FALSE);
}

static NTSTATUS NTAPI nativeReadDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    AVS_NATIVE_READ *read = context;
    AVS_NATIVE_FILTER *filter = read->Filter;
    KIRQL old;
    BOOLEAN release;
    (void)device;
    if (irp->PendingReturned) IoMarkIrpPending(irp);
    KeAcquireSpinLock(&filter->Lock, &old);
    nativeReadStatus(read, irp);
    WkAvsTraceValue("WKW120: native KS I/O completion NTSTATUS=0x", irp->IoStatus.Status);
    read->Completed = TRUE;
    read->Status = irp->IoStatus.Status;
    if (read->Cancelling) {
        KeReleaseSpinLock(&filter->Lock, old);
        return STATUS_MORE_PROCESSING_REQUIRED;
    }
    nativeUnlinkRead(read);
    release = !read->Dispatching;
    KeReleaseSpinLock(&filter->Lock, old);
    if (release) WkAvsFree(read);
    return STATUS_SUCCESS;
}

static NTSTATUS nativeRead(AVS_NATIVE_FILTER *filter, PIRP irp, BOOLEAN stream)
{
    AVS_NATIVE_READ *read = WkAvsAlloc(sizeof(*read));
    NTSTATUS status;
    KIRQL old;
    BOOLEAN completed;
    irp->IoStatus.Information = 0;
    if (!read) return WkAvsComplete(irp, STATUS_INSUFFICIENT_RESOURCES);
    read->Filter = filter;
    read->Irp = irp;
    read->Stream = stream;
    read->Dispatching = TRUE;
    KeAcquireSpinLock(&filter->Lock, &old);
    if (filter->Removing || irp->Cancel) {
        status = filter->Removing ? STATUS_DEVICE_REMOVED : STATUS_CANCELLED;
        KeReleaseSpinLock(&filter->Lock, old);
        WkAvsFree(read);
        return WkAvsComplete(irp, status);
    }
    if (!filter->Submitting++) KeResetEvent(&filter->Submitted);
    if (IsListEmpty(&filter->Reads)) KeResetEvent(&filter->Drained);
    InsertTailList(&filter->Reads, &read->Link);
    KeReleaseSpinLock(&filter->Lock, old);

    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, nativeReadDone, read, TRUE, TRUE, TRUE);
    status = IoCallDriver(filter->Lower, irp);

    KeAcquireSpinLock(&filter->Lock, &old);
    read->Dispatching = FALSE;
    completed = read->Completed;
    if (completed && status != STATUS_PENDING) status = read->Status;
    if (!--filter->Submitting) KeSetEvent(&filter->Submitted, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&filter->Lock, old);
    if (completed) WkAvsFree(read);
    return status;
}

/* Cancellation runs outside the lock. Hold completion while IoCancelIrp
 * has the IRP pointer, since native KS can complete inside its cancel routine. */
static VOID nativeCancelReads(AVS_NATIVE_FILTER *filter)
{
    KeWaitForSingleObject(&filter->Submitted, Executive, KernelMode, FALSE, NULL);
    for (;;) {
        KIRQL old;
        PLIST_ENTRY link;
        AVS_NATIVE_READ *read = NULL;
        PIRP irp;
        BOOLEAN completed;
        KeAcquireSpinLock(&filter->Lock, &old);
        for (link = filter->Reads.Flink; link != &filter->Reads; link = link->Flink) {
            AVS_NATIVE_READ *candidate = CONTAINING_RECORD(link, AVS_NATIVE_READ, Link);
            /* A lower provider may pend a control IRP until cancellation.
             * A request with no cancel routine still drains on removal. */
            if (!candidate->CancelIssued) { read = candidate; break; }
        }
        if (read) read->CancelIssued = read->Cancelling = TRUE;
        KeReleaseSpinLock(&filter->Lock, old);
        if (!read) return;
        irp = read->Irp;
        WkAvsTrace("WKW120: cancelling native KS I/O during removal\r\n");
        IoCancelIrp(irp);
        KeAcquireSpinLock(&filter->Lock, &old);
        read->Cancelling = FALSE;
        completed = read->Completed;
        KeReleaseSpinLock(&filter->Lock, old);
        if (completed) {
            /* We stopped completion while IoCancelIrp held the IRP.
             * Keep the entry in the rundown list until it resumes. */
            IoCompleteRequest(irp, IO_NO_INCREMENT);
            KeAcquireSpinLock(&filter->Lock, &old);
            nativeUnlinkRead(read);
            KeReleaseSpinLock(&filter->Lock, old);
            WkAvsFree(read);
        }
    }
}

static NTSTATUS NTAPI nativeRemoveDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS nativeDetach(PDEVICE_OBJECT device, AVS_NATIVE_FILTER *filter, PIRP irp, BOOLEAN final)
{
    KIRQL old;
    KEVENT done;
    NTSTATUS status;

    KeAcquireSpinLock(&filter->Lock, &old);
    if (filter->Final) {
        KeReleaseSpinLock(&filter->Lock, old);
        return WkAvsComplete(irp, STATUS_DELETE_PENDING);
    }
    filter->Removing = TRUE;
    filter->Final = final;
    KeReleaseSpinLock(&filter->Lock, old);
    WkAvsTrace(final ? "WKW120: native KS final removal\r\n" :
                        "WKW120: native KS surprise removal\r\n");
    nativeCancelReads(filter);

    if (!final) {
        IoSkipCurrentIrpStackLocation(irp);
        return IoCallDriver(filter->Lower, irp);
    }

    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, nativeRemoveDone, &done, TRUE, TRUE, TRUE);
    status = IoCallDriver(filter->Lower, irp);
    if (status == STATUS_PENDING) KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    status = irp->IoStatus.Status;
    KeWaitForSingleObject(&filter->Drained, Executive, KernelMode, FALSE, NULL);
    WkAvsTrace("WKW120: native KS I/O drained\r\n");
    IoDetachDevice(filter->Lower);
    IoDeleteDevice(device);
    return WkAvsComplete(irp, status);
}

static NTSTATUS NTAPI nativeDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    AVS_NATIVE_DRIVER *state = IoGetDriverObjectExtension(device->DriverObject, &nativeFilterKey);
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    UCHAR major = stack->MajorFunction;
    AVS_NATIVE_FILTER *filter = device->DeviceExtension;
    KIRQL old;
    NTSTATUS status;
    /* DEVICE_OBJECT.Size includes the driver's extension. The signature
     * identifies our extension even while the upper object is delete pending. */
    if (device->Size < sizeof(*device) + sizeof(*filter) || !filter ||
        filter->Signature != AVS_NATIVE_SIGNATURE)
        return state->Major[major](device, irp);

    if (major == IRP_MJ_DEVICE_CONTROL)
        return nativeRead(filter, irp,
            (BOOLEAN)(stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_READ_STREAM));
    if (major == IRP_MJ_PNP &&
        (stack->MinorFunction == IRP_MN_SURPRISE_REMOVAL || stack->MinorFunction == IRP_MN_REMOVE_DEVICE))
        return nativeDetach(device, filter, irp, (BOOLEAN)(stack->MinorFunction == IRP_MN_REMOVE_DEVICE));

    KeAcquireSpinLock(&filter->Lock, &old);
    if (filter->Final || (filter->Removing && major == IRP_MJ_CREATE)) {
        KeReleaseSpinLock(&filter->Lock, old);
        if (major == IRP_MJ_POWER) PoStartNextPowerIrp(irp);
        irp->IoStatus.Information = 0;
        return WkAvsComplete(irp, major == IRP_MJ_CLEANUP || major == IRP_MJ_CLOSE ?
            STATUS_SUCCESS : STATUS_DEVICE_REMOVED);
    }
    if (!filter->Submitting++) KeResetEvent(&filter->Submitted);
    KeReleaseSpinLock(&filter->Lock, old);
    if (major == IRP_MJ_POWER) PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    status = major == IRP_MJ_POWER ? PoCallDriver(filter->Lower, irp) : IoCallDriver(filter->Lower, irp);
    KeAcquireSpinLock(&filter->Lock, &old);
    if (!--filter->Submitting) KeSetEvent(&filter->Submitted, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&filter->Lock, old);
    return status;
}

static NTSTATUS NTAPI nativeAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    AVS_NATIVE_DRIVER *state = IoGetDriverObjectExtension(driver, &nativeFilterKey);
    PDEVICE_OBJECT device;
    AVS_NATIVE_FILTER *filter;
    NTSTATUS status = state->Add(driver, pdo);
    if (!NT_SUCCESS(status)) return status;
    if (!NT_SUCCESS(IoCreateDevice(driver, sizeof(*filter), NULL, FILE_DEVICE_KS, 0, FALSE, &device))) {
        WkAvsTrace("WKW120: native KS read filter allocation failed\r\n");
        return status;
    }
    filter = device->DeviceExtension;
    filter->Signature = AVS_NATIVE_SIGNATURE;
    KeInitializeSpinLock(&filter->Lock);
    InitializeListHead(&filter->Reads);
    KeInitializeEvent(&filter->Submitted, NotificationEvent, TRUE);
    KeInitializeEvent(&filter->Drained, NotificationEvent, TRUE);

    /* AddDevice and PnP are serialized. The capture interface will not be
     * enabled until START and remains owned by native KS. */
    filter->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!filter->Lower) {
        IoDeleteDevice(device);
        WkAvsTrace("WKW120: native KS read filter attachment failed\r\n");
        return status;
    }
    device->Characteristics = filter->Lower->Characteristics;
    device->Flags |= filter->Lower->Flags & (DO_BUFFERED_IO | DO_DIRECT_IO | DO_POWER_PAGABLE);
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    WkAvsTrace("WKW120: native KS read filter attached\r\n");
    return status;
}

NTSTATUS NTAPI WkAvsInstallNativeFilter(PDRIVER_OBJECT driver)
{
    AVS_NATIVE_DRIVER *state;
    NTSTATUS status;
    unsigned i;
    if (!driver->DriverExtension || !driver->DriverExtension->AddDevice) return STATUS_NOT_SUPPORTED;
    status = IoAllocateDriverObjectExtension(driver, &nativeFilterKey, sizeof(*state), (PVOID *)&state);
    if (!NT_SUCCESS(status)) return status;
    state->Add = driver->DriverExtension->AddDevice;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
        state->Major[i] = driver->MajorFunction[i];
        if (state->Major[i]) driver->MajorFunction[i] = nativeDispatch;
    }
    driver->DriverExtension->AddDevice = nativeAdd;
    return STATUS_SUCCESS;
}
#endif

#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
#include "wkavs9x.h"

/* The AVStream bridge's table, handed over by WKW120.VXD before the
 * supplement's initialization (WK_AVS_9X_SET_API); its user mapper serves
 * WkAvsMap where the system has no MmMapLockedPagesSpecifyCache (record
 * 0050, section 4). A table without the mapper is not kept. On 2000 nothing
 * hands one over. */
static const WK_AVS_9X_API *avs9xApi;

static VOID NTAPI WkAvsSet9xApi(const WK_AVS_9X_API *api)
{
    avs9xApi = api && api->LockUser && api->UnlockUser ? api : NULL;
}

BOOLEAN WkAvsHasUserMapper(VOID) { return (BOOLEAN)(avs9xApi != NULL); }

PVOID WkAvsUserLock(PVOID address, ULONG bytes, BOOLEAN write)
{
    return avs9xApi ? avs9xApi->LockUser(address, bytes, write) : NULL;
}

VOID WkAvsUserUnlock(PVOID alias, ULONG bytes)
{
    if (avs9xApi) avs9xApi->UnlockUser(alias, bytes);
}
#endif

static const WKPB_ENTRY provider[] = {
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
    { "WkAvsInstallNativeFilter", (PVOID)WkAvsInstallNativeFilter },
#endif
#define WK_AVS_EXPORT(owner, step, name, bytes, result, args, failure) { #name, (PVOID)name },
#include "ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
    /* Legacy KS helpers are linked into the supplement. Keep them in the
     * adopted resolver so they follow the provider chosen for the group. */
    { "KsCreatePin", (PVOID)KsCreatePin },
    { "KsValidateConnectRequest", (PVOID)KsValidateConnectRequest },
    { "KsPinDataIntersection", (PVOID)KsPinDataIntersection },
    { "KsPinPropertyHandler", (PVOID)KsPinPropertyHandler },
    { "KsTopologyPropertyHandler", (PVOID)KsTopologyPropertyHandler },
    { "KsCompletePendingRequest", (PVOID)KsCompletePendingRequest },
    { "KsPinGetTrailingEdgeStreamPointer", (PVOID)KsPinGetTrailingEdgeStreamPointer },
    { "KsStreamPointerLock", (PVOID)KsStreamPointerLock },
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
    { WK_AVS_9X_SET_API, (PVOID)WkAvsSet9xApi },
#endif
#ifdef WK_AVS_QEMU_UHCI
    { "WkAvsUhciCall", (PVOID)WkAvsUhciCall },
#endif
#ifdef WK_AVS_QEMU_KS_START
    { "WkAvsFixtureStartOps", (PVOID)&fixtureStartOps },
#endif
};

PVOID NTAPI WkW120AvsAddress(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(provider) / sizeof(provider[0]); ++i) {
        const char *p = provider[i].Name, *q = name;
        while (*p && *p == *q) { ++p; ++q; }
        if (*p == *q) return provider[i].Address;
    }
#ifdef WK_AVS_NATIVE
    return WkW120PrivateIo(name);
#else
    return NULL;
#endif
}
