/* Stage 2 of the VMM backend: the hosted I/O manager (design record 0004,
 * sections 3.3, 3.4 and 3.10). Device and driver objects, device stacks,
 * links, IRPs and their completion, cancellation, the power calls and the
 * WDM version answer, for drivers loaded by stage 2.
 *
 * The kit's own control device keeps the stage-1 functions of vxd_io.c;
 * these have names of their own and are reached through WkIoExports, so a
 * hosted driver's devices never share the kit's device list.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_plat31.h"
#include "wdm600.h"
#include "wdmsvc.h"
#include "wdxpversion.h"

/* AllocationFlags bits this module keeps on IRPs it allocates. */
#define WK_IRP_POOL  0x80              /* IoAllocateIrp's: IoFreeIrp frees the memory */
#define WK_IRP_BUILT 0x40              /* IoBuild*Request's: private allocation after the stack */
#define WK_IRP_AUTO  0x20              /* freed at the end of completion */
#define WK_IRP_ASYNC 0x10              /* IoBuildAsynchronousFsdRequest's: a completion routine that keeps the IRP owns it and its MDLs */
#define WK_IRP_THREAD 0x08             /* holds a reference to Tail.Overlay.Thread */

typedef struct {
    WK_DEVICE_EXTRA Extra;             /* first: DeviceObjectExtension points here */
    UNICODE_STRING Name;               /* the device's name in the name space, or empty */
    PDEVICE_OBJECT NextHeld;           /* deleted while a request of the PnP manager was out */
} WK_DEVICE_PRIVATE;

typedef struct {
    FILE_OBJECT File;
    BOOLEAN Opened;                    /* CREATE succeeded: CLEANUP and CLOSE are owed */
    WORK_QUEUE_ITEM Later;
} WK_FILE_PRIVATE;

typedef struct _WK_DRIVER_EXTENSION_BLOCK {
    struct _WK_DRIVER_EXTENSION_BLOCK *Next;
    PDRIVER_OBJECT Driver;
    PVOID Identification;
    /* the driver's extension follows, 8-byte aligned */
} WK_DRIVER_EXTENSION_BLOCK;

typedef struct _WK_SHUTDOWN_ENTRY {
    struct _WK_SHUTDOWN_ENTRY *Next;
    PDEVICE_OBJECT Device;
} WK_SHUTDOWN_ENTRY;

typedef struct {
    DRIVER_OBJECT Driver;
    DRIVER_EXTENSION Extension;
} WK_DRIVER_PRIVATE;

static WK_DRIVER_EXTENSION_BLOCK *driverExtensions;
static WK_SHUTDOWN_ENTRY *shutdownList, *lastChanceShutdownList;

VOID (NTAPI *WkIoDeleteTimerHook)(PDEVICE_OBJECT) = NULL;

static VOID NTAPI ioUnregisterShutdownNotification(PDEVICE_OBJECT device);

#define ROUND8(n) (((n) + 7UL) & ~7UL)

static VOID zero(PVOID p, ULONG n) { PUCHAR b = p; while (n--) *b++ = 0; }
static VOID copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }

/* ------------------------------------------------------------------ */
/* Device objects                                                      */
/* ------------------------------------------------------------------ */

WK_DEVICE_EXTRA *WkIoExtra(PDEVICE_OBJECT device)
{
    if (!device || !WkObjectIs(device, WK_OBJECT_DEVICE)) return NULL;
    return (WK_DEVICE_EXTRA *)device->DeviceObjectExtension;
}

PDEVICE_OBJECT WkIoBottom(PDEVICE_OBJECT device)
{
    WK_DEVICE_EXTRA *extra;
    while (device && (extra = WkIoExtra(device)) && extra->Lower) device = extra->Lower;
    return device;
}

static VOID removeDevice(PVOID body)
{
    PDEVICE_OBJECT device = body;
    WK_DEVICE_PRIVATE *private = (WK_DEVICE_PRIVATE *)device->DeviceObjectExtension;
    if (private->Name.Buffer) {
        WkNameRemove(&private->Name, WK_NAME_DEVICE);
        WkPoolFree(private->Name.Buffer);
        private->Name.Buffer = NULL;
    }
}

NTSTATUS NTAPI WvIoCreateDevice(PDRIVER_OBJECT driver, ULONG extension,
    PUNICODE_STRING name, DEVICE_TYPE type, ULONG characteristics,
    BOOLEAN exclusive, PDEVICE_OBJECT *result)
{
    ULONG objectBytes = ROUND8(sizeof(DEVICE_OBJECT)), extensionBytes = ROUND8(extension);
    PDEVICE_OBJECT device;
    WK_DEVICE_PRIVATE *private;
    (void)exclusive;
    if (!driver || !result) return STATUS_INVALID_PARAMETER;
    if (extension > 0xffffUL - sizeof(DEVICE_OBJECT)) return STATUS_INVALID_PARAMETER;
    device = WkObjectCreate(objectBytes + extensionBytes + sizeof(WK_DEVICE_PRIVATE), WK_OBJECT_DEVICE, removeDevice);
    if (!device) return STATUS_INSUFFICIENT_RESOURCES;
    private = (WK_DEVICE_PRIVATE *)((PUCHAR)device + objectBytes + extensionBytes);
    device->Type = IO_TYPE_DEVICE;
    device->Size = (USHORT)(sizeof(DEVICE_OBJECT) + extension);
    device->DriverObject = driver;
    device->DeviceType = type;
    device->Characteristics = characteristics;
    device->Flags = DO_DEVICE_INITIALIZING;
    device->StackSize = 1;
    device->AlignmentRequirement = 0;
    device->DeviceExtension = extension ? (PUCHAR)device + objectBytes : NULL;
    device->DeviceObjectExtension = (struct _DEVOBJ_EXTENSION *)private;
    private->Extra.Type = IO_TYPE_DEVICE_OBJECT_EXTENSION;
    private->Extra.Size = sizeof(WK_DEVICE_EXTRA);
    private->Extra.DeviceObject = device;
    private->Extra.DevicePowerState = PowerDeviceD0;
    private->Extra.SystemPowerState = PowerSystemWorking;
    WvKeInitializeEvent(&device->DeviceLock, SynchronizationEvent, TRUE);
    if (name && name->Length) {
        NTSTATUS status = WkNameInsert(name, WK_NAME_DEVICE, device);
        USHORT i;
        if (NT_SUCCESS(status)) {
            private->Name.Buffer = WkPoolAllocate(name->Length + sizeof(WCHAR));
            if (!private->Name.Buffer) {
                WkNameRemove(name, WK_NAME_DEVICE);
                status = STATUS_INSUFFICIENT_RESOURCES;
            } else {
                for (i = 0; i < name->Length / sizeof(WCHAR); ++i) private->Name.Buffer[i] = name->Buffer[i];
                private->Name.Buffer[i] = 0;
                private->Name.Length = name->Length;
                private->Name.MaximumLength = (USHORT)(name->Length + sizeof(WCHAR));
            }
        }
        if (!NT_SUCCESS(status)) {
            WkObjectDereference(device);
            return status;
        }
    }
    device->NextDevice = driver->DeviceObject;
    driver->DeviceObject = device;
    *result = device;
    return STATUS_SUCCESS;
}

/* The devices deleted while a request of the Plug and Play manager is with
 * a driver. A driver's removal may delete the devices of a list and only
 * then read the link to the next one out of the device just deleted: the
 * reference its deletion gives back is kept until the request has ended, and
 * the memory with it (design record 0215). */
static ULONG deletesHeld;               /* requests out, one within another included */
static PDEVICE_OBJECT heldDevices;

VOID WkIoHoldDeletes(VOID)
{
    ULONG token = WkPlatDisable();
    ++deletesHeld;
    WkPlatRestore(token);
}

VOID WkIoReleaseDeletes(VOID)
{
    PDEVICE_OBJECT device = NULL;
    ULONG token = WkPlatDisable();
    if (!--deletesHeld) {
        device = heldDevices;
        heldDevices = NULL;
    }
    WkPlatRestore(token);
    while (device) {
        PDEVICE_OBJECT next = ((WK_DEVICE_PRIVATE *)device->DeviceObjectExtension)->NextHeld;
        WkObjectDereference(device);
        device = next;
    }
}

static BOOLEAN holdDeleted(PDEVICE_OBJECT device, WK_DEVICE_PRIVATE *private)
{
    ULONG token = WkPlatDisable();
    BOOLEAN held = deletesHeld != 0;
    if (held) {
        private->NextHeld = heldDevices;
        heldDevices = device;
    }
    WkPlatRestore(token);
    return held;
}

/* The memory goes with the last reference; the name and the driver's list
 * let go of the device now, as on NT. */
VOID NTAPI WvIoDeleteDevice(PDEVICE_OBJECT device)
{
    WK_DEVICE_PRIVATE *private;
    PDEVICE_OBJECT *link;
    if (!WkIoExtra(device)) return;
    private = (WK_DEVICE_PRIVATE *)device->DeviceObjectExtension;
    if (private->Extra.Deleted) return;
    private->Extra.Deleted = TRUE;
    ioUnregisterShutdownNotification(device);
    if (WkIoDeleteTimerHook) WkIoDeleteTimerHook(device);
#ifdef WK_PO_IDLE
    WkPoIdleForget(device);
#endif
    for (link = &device->DriverObject->DeviceObject; *link; link = &(*link)->NextDevice)
        if (*link == device) {
            *link = device->NextDevice;
            break;
        }
    device->NextDevice = NULL;
    if (private->Name.Buffer) {
        WkNameRemove(&private->Name, WK_NAME_DEVICE);
        WkPoolFree(private->Name.Buffer);
        private->Name.Buffer = NULL;
    }
    if (!holdDeleted(device, private)) WkObjectDereference(device);
}

PDEVICE_OBJECT NTAPI WvIoGetAttachedDevice(PDEVICE_OBJECT device)
{
    while (device->AttachedDevice) device = device->AttachedDevice;
    return device;
}

static PDEVICE_OBJECT NTAPI ioGetAttachedDeviceReference(PDEVICE_OBJECT device)
{
    device = WvIoGetAttachedDevice(device);
    WkObjectReference(device);
    return device;
}

/* The lower device stays referenced while something is attached to it. */
PDEVICE_OBJECT NTAPI WvIoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(source);
    PDEVICE_OBJECT top;
    if (!extra || extra->Lower || !target) return NULL;
    top = WvIoGetAttachedDevice(target);
    if (top == source) return NULL;
    if (WkIoExtra(top) && WkIoExtra(top)->Deleted) return NULL;
    WkObjectReference(top);
    source->StackSize = (CCHAR)(top->StackSize + 1);
    if (top->AlignmentRequirement > source->AlignmentRequirement)
        source->AlignmentRequirement = top->AlignmentRequirement;
    source->SectorSize = top->SectorSize;
    extra->Lower = top;
    top->AttachedDevice = source;
    return top;
}

/* The form that sets the driver's pointer to the device below before any
 * request can reach the device attached (declared from Windows XP in WDK
 * 7.1's ntddk.h; STATUS_NO_SUCH_DEVICE where nothing was attached, as
 * IoAttachDeviceByPointer answers here). One processor with
 * interrupts masked: nothing runs between the attach and the store. */
static NTSTATUS NTAPI ioAttachDeviceToDeviceStackSafe(PDEVICE_OBJECT source, PDEVICE_OBJECT target, PDEVICE_OBJECT *attached)
{
    ULONG token = WkPlatDisable();
    PDEVICE_OBJECT top = WvIoAttachDeviceToDeviceStack(source, target);
    *attached = top;
    WkPlatRestore(token);
    return top ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

static NTSTATUS NTAPI ioAttachDeviceByPointer(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    return WvIoAttachDeviceToDeviceStack(source, target) ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

static VOID NTAPI ioDetachDevice(PDEVICE_OBJECT target)
{
    PDEVICE_OBJECT upper = target->AttachedDevice;
    WK_DEVICE_EXTRA *extra;
    if (!upper) return;
    target->AttachedDevice = NULL;
    extra = WkIoExtra(upper);
    if (extra && extra->Lower == target) {
        extra->Lower = NULL;
        WkObjectDereference(target);
    }
}

static PDEVICE_OBJECT NTAPI ioGetRelatedDeviceObject(PFILE_OBJECT file)
{
    return WvIoGetAttachedDevice(file->DeviceObject);
}

/* ------------------------------------------------------------------ */
/* Links                                                               */
/* ------------------------------------------------------------------ */

static NTSTATUS NTAPI ioCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING target)
{
    if (!link || !target || !target->Buffer) return STATUS_INVALID_PARAMETER;
    return WkNameInsert(link, WK_NAME_LINK, target);
}

static NTSTATUS NTAPI ioDeleteSymbolicLink(PUNICODE_STRING link)
{
    return link && WkNameRemove(link, WK_NAME_LINK) ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

/* ------------------------------------------------------------------ */
/* IRPs                                                                */
/* ------------------------------------------------------------------ */

static VOID NTAPI ioInitializeIrp(PIRP irp, USHORT size, CCHAR count)
{
    zero(irp, size);
    irp->Type = IO_TYPE_IRP;
    irp->Size = size;
    irp->StackCount = count;
    irp->CurrentLocation = (CHAR)(count + 1);
    irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)(irp + 1) + count;
    irp->ThreadListEntry.Flink = irp->ThreadListEntry.Blink = &irp->ThreadListEntry;
}

/* The builder remembers its MDL separately because drivers can attach their
 * own to the same request. The private slot is outside the public IRP size. */
static PMDL *builtMdlSlot(PIRP irp)
{
    return (PMDL *)((PIO_STACK_LOCATION)(irp + 1) + irp->StackCount);
}

static PIRP allocateIrp(CCHAR count, UCHAR flags)
{
    USHORT bytes;
    PIRP irp;
    if (count < 1) return NULL;
    bytes = (USHORT)(sizeof(IRP) + (ULONG)count * sizeof(IO_STACK_LOCATION));
    irp = WkPoolAllocate(bytes + ((flags & WK_IRP_BUILT) ? sizeof(PMDL) : 0));
    if (!irp) return NULL;
    ioInitializeIrp(irp, bytes, count);
    irp->AllocationFlags = WK_IRP_POOL | flags;
    if (flags & WK_IRP_BUILT) *builtMdlSlot(irp) = NULL;
    return irp;
}

PIRP NTAPI WvIoAllocateIrp(CCHAR count, BOOLEAN charge)
{
    (void)charge;
    return allocateIrp(count, 0);
}

static VOID releaseIrpThread(PIRP irp)
{
    if (irp->AllocationFlags & WK_IRP_THREAD) {
        PVOID thread = irp->Tail.Overlay.Thread;
        irp->AllocationFlags &= (UCHAR)~WK_IRP_THREAD;
        irp->Tail.Overlay.Thread = NULL;
        WkObjectDereference(thread);
    }
}

/* The caller releases attached MDLs (WDK documentation, IoFreeIrp). An
 * async caller that stops completion owns the buffer as well. */
VOID NTAPI WvIoFreeIrp(PIRP irp)
{
    if (!irp) return;
    releaseIrpThread(irp);
    if ((irp->AllocationFlags & WK_IRP_BUILT) && !(irp->AllocationFlags & WK_IRP_ASYNC) &&
        (irp->Flags & IRP_DEALLOCATE_BUFFER) && irp->AssociatedIrp.SystemBuffer) {
        WkPoolFree(irp->AssociatedIrp.SystemBuffer);
        irp->AssociatedIrp.SystemBuffer = NULL;
    }
    if (irp->AllocationFlags & WK_IRP_POOL) WkPoolFree(irp);
}

/* Only the builder's own MDL is ours to release at final completion
 * or when construction fails. A direct asynchronous FSD request holds its
 * page lock until then, or until the routine that took ownership unlocks
 * and frees the MDL; its buffer goes with it. */
static VOID freeBuiltIrp(PIRP irp)
{
    PMDL mdl = *builtMdlSlot(irp);
    if (irp->AllocationFlags & WK_IRP_ASYNC) {
        if (mdl) wkMmUnlockPages(mdl);
        if ((irp->Flags & IRP_DEALLOCATE_BUFFER) && irp->AssociatedIrp.SystemBuffer) {
            WkPoolFree(irp->AssociatedIrp.SystemBuffer);
            irp->AssociatedIrp.SystemBuffer = NULL;
        }
    }
    if (mdl) WvIoFreeMdl(mdl);
    WvIoFreeIrp(irp);
}

static VOID NTAPI ioReuseIrp(PIRP irp, NTSTATUS status)
{
    UCHAR flags;
    releaseIrpThread(irp);
    flags = irp->AllocationFlags;
    ioInitializeIrp(irp, irp->Size, irp->StackCount);
    irp->AllocationFlags = flags;
    if (flags & WK_IRP_BUILT) *builtMdlSlot(irp) = NULL;
    irp->IoStatus.Status = status;
}

NTSTATUS FASTCALL WvIofCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack;
    PDRIVER_DISPATCH dispatch;
    if (!device || !device->DriverObject || irp->CurrentLocation <= 1) {
        WkPlatDebug("WINWDM: IofCallDriver without a stack location left\r\n");
        return STATUS_INVALID_DEVICE_STATE;
    }
    --irp->CurrentLocation;
    --irp->Tail.Overlay.CurrentStackLocation;
    stack = irp->Tail.Overlay.CurrentStackLocation;
    stack->DeviceObject = device;
    dispatch = stack->MajorFunction <= IRP_MJ_MAXIMUM_FUNCTION ?
        device->DriverObject->MajorFunction[stack->MajorFunction] : NULL;
    if (dispatch) return dispatch(device, irp);
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* A hosted driver's own call, not one of this image's. */
static NTSTATUS FASTCALL hostedCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    NTSTATUS status = WvIofCallDriver(device, irp);
    WkSchedSpinRest();                 /* here nothing uses DEVICE or IRP any more */
    return status;
}
static NTSTATUS NTAPI ioCallDriver(PDEVICE_OBJECT device, PIRP irp) { return hostedCallDriver(device, irp); }

VOID FASTCALL WvIofCompleteRequest(PIRP irp, CCHAR boost)
{
    (void)boost;
    while (irp->CurrentLocation <= irp->StackCount) {
        PIO_STACK_LOCATION stack = irp->Tail.Overlay.CurrentStackLocation;
        UCHAR control = stack->Control;
        PIO_COMPLETION_ROUTINE routine = stack->CompletionRoutine;
        PVOID context = stack->Context;
        BOOLEAN invoke = (irp->Cancel && (control & SL_INVOKE_ON_CANCEL)) ||
            (control & (NT_SUCCESS(irp->IoStatus.Status) ? SL_INVOKE_ON_SUCCESS : SL_INVOKE_ON_ERROR));
        PDEVICE_OBJECT upper;
        irp->PendingReturned = (control & SL_PENDING_RETURNED) ? TRUE : FALSE;
        stack->Control = 0;
        stack->CompletionRoutine = NULL;
        stack->Context = NULL;
        ++irp->CurrentLocation;
        ++irp->Tail.Overlay.CurrentStackLocation;
        upper = irp->CurrentLocation <= irp->StackCount ?
            irp->Tail.Overlay.CurrentStackLocation->DeviceObject : NULL;
        if (invoke && routine) {
            /* A routine that stops completion may already have freed the IRP. */
            if (routine(upper, irp, context) == STATUS_MORE_PROCESSING_REQUIRED) return;
        } else if (irp->PendingReturned && irp->CurrentLocation <= irp->StackCount) {
            irp->Tail.Overlay.CurrentStackLocation->Control |= SL_PENDING_RETURNED;
        }
    }
    if ((irp->Flags & IRP_BUFFERED_IO) && (irp->Flags & IRP_INPUT_OPERATION) &&
        !NT_ERROR(irp->IoStatus.Status) && irp->UserBuffer && irp->AssociatedIrp.SystemBuffer)
        copy(irp->UserBuffer, irp->AssociatedIrp.SystemBuffer, (ULONG)irp->IoStatus.Information);
    if (irp->UserIosb) *irp->UserIosb = irp->IoStatus;
    if ((irp->AllocationFlags & WK_IRP_BUILT) && irp->Tail.Overlay.OriginalFileObject) {
        PFILE_OBJECT file = irp->Tail.Overlay.OriginalFileObject;
        PKEVENT event = irp->UserEvent;
        BOOLEAN synchronousApi = (BOOLEAN)((irp->Flags & IRP_SYNCHRONOUS_API) != 0);

        /* Only builder-owned requests transfer the file reference here.
         * Internal file IRPs can carry the same pointer and stay caller-owned. */
        if (event && !synchronousApi) {
            WvKeSetEvent(event, 0, FALSE);
            WkObjectDereference(event);
        }
        if (!event || (file->Flags & FO_SYNCHRONOUS_IO)) {
            file->FinalStatus = irp->IoStatus.Status;
            WvKeSetEvent(&file->Event, 0, FALSE);
        }
        WkObjectDereference(file);
        WvIoFreeIrp(irp);
        /* A synchronous API can lend an event on the waiting thread's stack. */
        if (event && synchronousApi) WvKeSetEvent(event, 0, FALSE);
        return;
    }
    if (irp->UserEvent) WvKeSetEvent(irp->UserEvent, 0, FALSE);
    if (irp->AllocationFlags & WK_IRP_AUTO) freeBuiltIrp(irp);
}

static VOID NTAPI ioCompleteRequest(PIRP irp, CCHAR boost) { WvIofCompleteRequest(irp, boost); }

static NTSTATUS NTAPI sendDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    WvKeSetEvent(context, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* The IRP stays the caller's, so it must never be handed back while the
 * stack still holds it: a caller that cannot wait (above APC_LEVEL, or a
 * DPC inside the pass) gets STATUS_INVALID_DEVICE_STATE before anything is
 * sent, and a caller that can waits until the completion routine has run. */
static NTSTATUS sendTo(PDEVICE_OBJECT target, PIRP irp)
{
    KEVENT done;
    NTSTATUS status;
    PIO_STACK_LOCATION next = irp->Tail.Overlay.CurrentStackLocation - 1;
    if (WkIrql > APC_LEVEL || (WkSchedInPass() && !WkSchedInThread())) {
        WkPlatDebug("WINWDM: an IRP that must be waited for, refused where no wait is possible\r\n");
        return STATUS_INVALID_DEVICE_STATE;
    }
    WvKeInitializeEvent(&done, NotificationEvent, FALSE);
    next->CompletionRoutine = sendDone;
    next->Context = &done;
    next->Control = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;
    status = WvIofCallDriver(target, irp);
    if (status == STATUS_PENDING)
        while (!done.Header.SignalState)
            WvKeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    else if (!done.Header.SignalState)
        return status;                     /* refused without completing: nothing will come */
    return irp->IoStatus.Status;
}

/* The caller's IRP goes on to the next device with the caller's stack
 * location copied, and comes back when that device's stack has finished
 * with it: the caller completes it. FALSE where no wait is possible,
 * with nothing sent. */
static BOOLEAN NTAPI ioForwardIrpSynchronously(PDEVICE_OBJECT device, PIRP irp)
{
    if (irp->CurrentLocation <= 1) {
        WkPlatDebug("WINWDM: IoForwardIrpSynchronously without a stack location left\r\n");
        return FALSE;
    }
    if (WkIrql > APC_LEVEL || (WkSchedInPass() && !WkSchedInThread())) {
        WkPlatDebug("WINWDM: IoForwardIrpSynchronously refused where no wait is possible\r\n");
        return FALSE;
    }
    IoCopyCurrentIrpStackLocationToNext(irp);
    (void)sendTo(device, irp);
    return TRUE;
}

/* The device object is what NT holds the driver loaded by, while the
 * routine may run; a hosted driver stays loaded here. */
static NTSTATUS NTAPI ioSetCompletionRoutineEx(PDEVICE_OBJECT device, PIRP irp, PIO_COMPLETION_ROUTINE routine,
    PVOID context, BOOLEAN success, BOOLEAN error, BOOLEAN cancel)
{
    (void)device;
    IoSetCompletionRoutine(irp, routine, context, success, error, cancel);
    return STATUS_SUCCESS;
}

NTSTATUS WkIoSendAndWait(PDEVICE_OBJECT device, PIRP irp)
{
    return sendTo(WvIoGetAttachedDevice(device), irp);
}

/* A send with a bound (design record 0038, section 3.6). The IRP is
 * dispatched from a thread made for the send, so that a dispatch routine
 * that waits before it returns holds that thread and not the waiter. The
 * waiter, the dispatching thread and the completion routine own the record,
 * and after a time-out the IRP: the last to let go frees what is left, so a
 * stack that answers late completes into nothing of the waiter's. The
 * record holds the target until then. */
typedef struct {
    KEVENT Done;                       /* the completion ran, or the driver refused without completing */
    PIRP Irp;
    PDEVICE_OBJECT Target;
    WK_LATE_DONE LateDone;
    PVOID LateContext;
    NTSTATUS Refusal;
    BOOLEAN Refused, GivenUp;
    BOOLEAN Told;                      /* the IRP let go and lateDone called */
    LONG Owners;
} WK_TIMED_SEND;

/* A given-up IRP has come back (its completion ran, or the driver refused
 * it without completing): it is let go and the caller told, once, at that
 * moment, whatever the dispatching thread still does. */
static VOID timedLate(WK_TIMED_SEND *t, NTSTATUS status)
{
    if (t->Told) return;
    t->Told = TRUE;
    WvIoFreeIrp(t->Irp);
    if (t->LateDone) t->LateDone(t->LateContext, status);
}

static VOID timedRelease(WK_TIMED_SEND *t, LONG shares)
{
    ULONG token = WkPlatDisable();
    LONG left = t->Owners -= shares;
    WkPlatRestore(token);
    if (left) return;
    if (t->GivenUp && !t->Told) timedLate(t, t->Refused ? t->Refusal : t->Irp->IoStatus.Status);
    WkObjectDereference(t->Target);
    WkPoolFree(t);
}

static NTSTATUS NTAPI timedDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WK_TIMED_SEND *t = context;
    (void)device;
    WvKeSetEvent(&t->Done, 0, FALSE);
    if (t->GivenUp) timedLate(t, irp->IoStatus.Status);
    timedRelease(t, 1);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* The dispatching thread: nothing of the IRP is read after the call, since
 * the waiter may have it back by then. A refusal without completion is
 * told through the record, and the completion's share let go with ours. */
static VOID NTAPI timedDispatch(PVOID context)
{
    WK_TIMED_SEND *t = context;
    NTSTATUS status = WvIofCallDriver(t->Target, t->Irp);
    if (status != STATUS_PENDING && !t->Done.Header.SignalState) {
        t->Refusal = status;
        t->Refused = TRUE;
        WvKeSetEvent(&t->Done, 0, FALSE);
        timedRelease(t, 2);
    } else
        timedRelease(t, 1);
}

static ULONG nextTraceRequest(VOID)
{
    static ULONG requests;
    ULONG token = WkPlatDisable();
    ULONG request = ++requests;
    WkPlatRestore(token);
    return request;
}

static NTSTATUS timedTo(PDEVICE_OBJECT target, PIRP irp, ULONG milliseconds,
    WK_LATE_DONE lateDone, PVOID lateContext, BOOLEAN *givenUp, ULONG request)
{
    PIO_STACK_LOCATION next = irp->Tail.Overlay.CurrentStackLocation - 1;
    WK_TIMED_SEND *t;
    LARGE_INTEGER wait;
    ULONGLONG deadline;
    NTSTATUS status;
    *givenUp = FALSE;
    if (WkIrql > APC_LEVEL || (WkSchedInPass() && !WkSchedInThread())) {
        WkPlatDebug("WINWDM: an IRP that must be waited for, refused where no wait is possible\r\n");
        return STATUS_INVALID_DEVICE_STATE;
    }
    t = WkPoolAllocate(sizeof(*t));
    if (!t) return STATUS_INSUFFICIENT_RESOURCES;
    deadline = WkSchedInterruptTime() + (ULONGLONG)milliseconds * 10000;   /* from before the dispatch */
    if (WK_VMM_PORT_TRACE && WkCmTraceShutdownActive())
        WkCmTracePort("timedTo target %p IRP %p clock %I64u deadline %I64u (100 ns)",
            (PVOID)target, (PVOID)irp, deadline - (ULONGLONG)milliseconds * 10000, deadline);
    if ((WK_VMM_TRACE_MASK & WK_TRACE_IRP) && WkCmTraceShutdownActive()) {
        if (!request) request = nextTraceRequest();
        WkCmTraceRing("timedTo request %lu clock %I64u deadline %I64u (100 ns)",
            request, deadline - (ULONGLONG)milliseconds * 10000, deadline);
    }
    WvKeInitializeEvent(&t->Done, NotificationEvent, FALSE);
    t->Irp = irp;
    t->Target = target;
    t->LateDone = lateDone;
    t->LateContext = lateContext;
    t->Owners = 3;
    WkObjectReference(target);
    next->CompletionRoutine = timedDone;
    next->Context = t;
    next->Control = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;
    if (!NT_SUCCESS(WkSchedCreateThread(timedDispatch, t, NULL))) {
        /* Nothing dispatched: a dispatch by the waiter would lose the bound. */
        WkPlatDebug("WINWDM: no thread for a bounded send: not sent\r\n");
        WkObjectDereference(target);
        WkPoolFree(t);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    while (!t->Done.Header.SignalState) {
        ULONGLONG now = WkSchedInterruptTime();
        if (now >= deadline) break;
        wait.QuadPart = -(LONGLONG)(deadline - now);
        {
            NTSTATUS wakeStatus = WvKeWaitForSingleObject(&t->Done, Executive, KernelMode, FALSE, &wait);
            if (WK_VMM_PORT_TRACE && WkCmTraceShutdownActive()) {
                WkCmTracePort("timedTo wait target %p event %p clock %I64u deadline %I64u (100 ns)",
                    (PVOID)target, (PVOID)&t->Done, now, deadline);
                WkCmTracePort("timedTo wake target %p event %p status %08lx clock %lu ms",
                    (PVOID)target, (PVOID)&t->Done, (ULONG)wakeStatus, WkPlatMilliseconds());
            }
            if (request && (WK_VMM_TRACE_MASK & WK_TRACE_IRP)) {
                WkCmTraceRing("timedTo wait request %lu clock %I64u deadline %I64u (100 ns)",
                    request, now, deadline);
                WkCmTraceRing("timedTo wake request %lu status %08lx clock %lu ms",
                    request, (ULONG)wakeStatus, WkPlatMilliseconds());
            }
        }
    }
    if (!t->Done.Header.SignalState) {
        /* Not answered in time: the IRP is the stack's from here. */
        t->GivenUp = TRUE;
        *givenUp = TRUE;
        timedRelease(t, 1);
        if (WK_VMM_PORT_TRACE && WkCmTraceShutdownActive())
            WkCmTracePort("timedTo timeout return target %p clock %lu ms deadline %I64u (100 ns)",
                (PVOID)target, WkPlatMilliseconds(), deadline);
        if (request && (WK_VMM_TRACE_MASK & WK_TRACE_IRP))
            WkCmTraceRing("timedTo timeout return request %lu clock %lu ms deadline %I64u (100 ns)",
                request, WkPlatMilliseconds(), deadline);
        return STATUS_IO_TIMEOUT;
    }
    status = t->Refused ? t->Refusal : irp->IoStatus.Status;
    timedRelease(t, 1);
    return status;
}

NTSTATUS WkIoSendAndWaitTimed(PDEVICE_OBJECT device, PIRP irp, ULONG milliseconds,
    WK_LATE_DONE lateDone, PVOID lateContext, BOOLEAN *givenUp)
{
    return timedTo(WvIoGetAttachedDevice(device), irp, milliseconds, lateDone, lateContext, givenUp, 0);
}

/* An IRP with one major for the top of device's stack; NULL when none. */
static PIRP majorIrp(PDEVICE_OBJECT device, UCHAR major, PFILE_OBJECT file)
{
    PIRP irp = WvIoAllocateIrp(device->StackSize, FALSE);
    PIO_STACK_LOCATION next;
    if (!irp) return NULL;
    next = irp->Tail.Overlay.CurrentStackLocation - 1;
    next->MajorFunction = major;
    next->FileObject = file;
    irp->Tail.Overlay.OriginalFileObject = file;
    irp->IoStatus.Status = STATUS_SUCCESS;
    return irp;
}

static NTSTATUS sendMajor(PDEVICE_OBJECT device, UCHAR major, PFILE_OBJECT file)
{
    PIRP irp = majorIrp(device, major, file);
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    status = sendTo(device, irp);
    WvIoFreeIrp(irp);
    return status;
}

/* Requests built for a caller. */
static PIRP builtIrp(PDEVICE_OBJECT device, UCHAR major, PKEVENT event, PIO_STATUS_BLOCK iosb, BOOLEAN autoFree)
{
    PIRP irp = allocateIrp(device->StackSize, (UCHAR)(WK_IRP_BUILT | (autoFree ? WK_IRP_AUTO : 0)));
    if (!irp) return NULL;
    irp->UserEvent = event;
    irp->UserIosb = iosb;
    /* XP's IoBuild*Request name the issuing thread in the request. */
    if (WkPlat31IsWindows95()) {
        BOOLEAN referenced;
        irp->Tail.Overlay.Thread = WkSchedReferenceIrpThread(&referenced);
        if (referenced) irp->AllocationFlags |= WK_IRP_THREAD;
    }
    irp->RequestorMode = KernelMode;
    (irp->Tail.Overlay.CurrentStackLocation - 1)->MajorFunction = major;
    return irp;
}

static BOOLEAN describeOutput(PIRP irp, PVOID buffer, ULONG length)
{
    PMDL mdl = WvIoAllocateMdl(buffer, length, FALSE, FALSE, irp);
    if (!mdl) return FALSE;
    if (irp->MdlAddress != mdl) irp->MdlAddress = mdl;
    *builtMdlSlot(irp) = mdl;
    WvMmBuildMdlForNonPagedPool(mdl);
    return TRUE;
}

static PIRP NTAPI ioBuildDeviceIoControlRequest(ULONG code, PDEVICE_OBJECT device, PVOID input, ULONG inputLength,
    PVOID output, ULONG outputLength, BOOLEAN internal, PKEVENT event, PIO_STATUS_BLOCK iosb)
{
    PIRP irp = builtIrp(device, (UCHAR)(internal ? IRP_MJ_INTERNAL_DEVICE_CONTROL : IRP_MJ_DEVICE_CONTROL), event, iosb, TRUE);
    PIO_STACK_LOCATION next;
    if (!irp) return NULL;
    next = irp->Tail.Overlay.CurrentStackLocation - 1;
    next->Parameters.DeviceIoControl.IoControlCode = code;
    next->Parameters.DeviceIoControl.InputBufferLength = inputLength;
    next->Parameters.DeviceIoControl.OutputBufferLength = outputLength;
    switch (code & 3) {
    case METHOD_BUFFERED: {
        ULONG bytes = inputLength > outputLength ? inputLength : outputLength;
        if (bytes) {
            irp->AssociatedIrp.SystemBuffer = WkPoolAllocate(bytes);
            if (!irp->AssociatedIrp.SystemBuffer) goto fail;
            if (input && inputLength) copy(irp->AssociatedIrp.SystemBuffer, input, inputLength);
            irp->Flags = IRP_BUFFERED_IO | IRP_DEALLOCATE_BUFFER;
            if (output && outputLength) irp->Flags |= IRP_INPUT_OPERATION;
        }
        irp->UserBuffer = output;
        break;
    }
    case METHOD_IN_DIRECT:
    case METHOD_OUT_DIRECT:
        if (input && inputLength) {
            irp->AssociatedIrp.SystemBuffer = WkPoolAllocate(inputLength);
            if (!irp->AssociatedIrp.SystemBuffer) goto fail;
            copy(irp->AssociatedIrp.SystemBuffer, input, inputLength);
            irp->Flags = IRP_BUFFERED_IO | IRP_DEALLOCATE_BUFFER;
        }
        if (output && outputLength && !describeOutput(irp, output, outputLength)) goto fail;
        break;
    default:
        next->Parameters.DeviceIoControl.Type3InputBuffer = input;
        irp->UserBuffer = output;
        break;
    }
    return irp;
fail:
    freeBuiltIrp(irp);
    return NULL;
}

static PIRP buildFsd(UCHAR major, PDEVICE_OBJECT device, PVOID buffer, ULONG length, PLARGE_INTEGER offset,
    PKEVENT event, PIO_STATUS_BLOCK iosb, BOOLEAN asynchronous)
{
    PIRP irp = builtIrp(device, major, event, iosb, (BOOLEAN)(event != NULL));
    PIO_STACK_LOCATION next;
    if (!irp) return NULL;
    /* Set before any step that can fail, so the failure path releases as completion does. */
    if (asynchronous) irp->AllocationFlags |= WK_IRP_ASYNC;
    next = irp->Tail.Overlay.CurrentStackLocation - 1;
    if (major == IRP_MJ_READ || major == IRP_MJ_WRITE) {
        next->Parameters.Read.Length = length;
        if (offset) next->Parameters.Read.ByteOffset = *offset;
        if (device->Flags & DO_BUFFERED_IO) {
            if (length) {
                irp->AssociatedIrp.SystemBuffer = WkPoolAllocate(length);
                if (!irp->AssociatedIrp.SystemBuffer) goto fail;
                irp->Flags = IRP_BUFFERED_IO | IRP_DEALLOCATE_BUFFER;
                if (major == IRP_MJ_WRITE) copy(irp->AssociatedIrp.SystemBuffer, buffer, length);
                else irp->Flags |= IRP_INPUT_OPERATION;
            }
            irp->UserBuffer = buffer;
        } else if (device->Flags & DO_DIRECT_IO) {
            if (length) {
                if (asynchronous) {
                    PMDL mdl = WvIoAllocateMdl(buffer, length, FALSE, FALSE, irp);
                    if (!mdl) goto fail;
                    if (irp->MdlAddress != mdl) irp->MdlAddress = mdl;
                    if (!WkMmLockMdl(mdl, (BOOLEAN)(major == IRP_MJ_READ))) {
                        /* Not locked: released without an unlock. */
                        irp->MdlAddress = NULL;
                        WvIoFreeMdl(mdl);
                        goto fail;
                    }
                    *builtMdlSlot(irp) = mdl;
                } else if (!describeOutput(irp, buffer, length)) goto fail;
            }
        } else
            irp->UserBuffer = buffer;
    } else if (major != IRP_MJ_FLUSH_BUFFERS && major != IRP_MJ_SHUTDOWN &&
               major != IRP_MJ_PNP && major != IRP_MJ_POWER)
        goto fail;
    return irp;
fail:
    freeBuiltIrp(irp);
    return NULL;
}

static PIRP NTAPI ioBuildSynchronousFsdRequest(ULONG major, PDEVICE_OBJECT device, PVOID buffer, ULONG length,
    PLARGE_INTEGER offset, PKEVENT event, PIO_STATUS_BLOCK iosb)
{
    return buildFsd((UCHAR)major, device, buffer, length, offset, event, iosb, FALSE);
}

/* The caller's completion routine can stop completion and release the
 * MDLs and IRP. A request that runs to the end is released here. */
/* Tail.Overlay.Thread names the requestor, referenced as builtIrp does. */
static PIRP NTAPI ioBuildAsynchronousFsdRequest(ULONG major, PDEVICE_OBJECT device, PVOID buffer, ULONG length,
    PLARGE_INTEGER offset, PIO_STATUS_BLOCK iosb)
{
    PIRP irp = buildFsd((UCHAR)major, device, buffer, length, offset, NULL, iosb, TRUE);
    if (irp) {
        irp->AllocationFlags |= WK_IRP_AUTO;
        if (!WkPlat31IsWindows95()) irp->Tail.Overlay.Thread = WkSchedSelf();
    }
    return irp;
}

/* ------------------------------------------------------------------ */
/* Cancellation                                                        */
/* ------------------------------------------------------------------ */

static VOID NTAPI ioAcquireCancelSpinLock(PKIRQL old) { *old = WvKfRaiseIrql(DISPATCH_LEVEL); }
static VOID NTAPI ioReleaseCancelSpinLock(KIRQL old) { WvKfLowerIrql(old); }

static BOOLEAN NTAPI ioCancelIrp(PIRP irp)
{
    KIRQL old;
    PDRIVER_CANCEL routine;
    ULONG token;
    ioAcquireCancelSpinLock(&old);
    irp->Cancel = TRUE;
    token = WkPlatDisable();
    routine = irp->CancelRoutine;
    irp->CancelRoutine = NULL;
    WkPlatRestore(token);
    if (routine) {
        PDEVICE_OBJECT device = irp->CurrentLocation <= irp->StackCount ?
            irp->Tail.Overlay.CurrentStackLocation->DeviceObject : NULL;
        irp->CancelIrql = old;
        routine(device, irp);              /* releases the cancel lock */
        return TRUE;
    }
    ioReleaseCancelSpinLock(old);
    return FALSE;
}

BOOLEAN NTAPI WvIoCancelIrp(PIRP irp) { return ioCancelIrp(irp); }

/* ------------------------------------------------------------------ */
/* File objects and IoGetDeviceObjectPointer                           */
/* ------------------------------------------------------------------ */

static VOID closeFile(WK_FILE_PRIVATE *private)
{
    sendMajor(private->File.DeviceObject, IRP_MJ_CLEANUP, &private->File);
    sendMajor(private->File.DeviceObject, IRP_MJ_CLOSE, &private->File);
    private->Opened = FALSE;
}

static VOID NTAPI closeFileLater(PVOID body)
{
    closeFile(body);
    WkObjectDereference(body);
}

static VOID removeFile(PVOID body)
{
    WK_FILE_PRIVATE *private = body;
    if (private->Opened) {
        if (WkIrql > APC_LEVEL || (WkSchedInPass() && !WkSchedInThread())) {
            /* Keep the file and its device reference across the handoff. */
            WkObjectReference(private);
            private->Later.WorkerRoutine = closeFileLater;
            private->Later.Parameter = private;
            WvExQueueWorkItem(&private->Later, DelayedWorkQueue);
            return;
        }
        closeFile(private);
    }
    WkObjectDereference(private->File.DeviceObject);
}

static NTSTATUS NTAPI ioGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK access,
    PFILE_OBJECT *fileResult, PDEVICE_OBJECT *deviceResult)
{
    PDEVICE_OBJECT device = WkNameResolve(name), top;
    WK_FILE_PRIVATE *private;
    NTSTATUS status;
    (void)access;
    if (!device) return STATUS_OBJECT_NAME_NOT_FOUND;
    top = WvIoGetAttachedDevice(device);
    private = WkObjectCreate(sizeof(WK_FILE_PRIVATE), WK_OBJECT_FILE, removeFile);
    if (!private) return STATUS_INSUFFICIENT_RESOURCES;
    WkObjectReference(top);
    private->File.Type = IO_TYPE_FILE;
    private->File.Size = sizeof(FILE_OBJECT);
    private->File.DeviceObject = top;
    status = sendMajor(top, IRP_MJ_CREATE, &private->File);
    if (!NT_SUCCESS(status)) {
        WkObjectDereference(private);
        return status;
    }
    private->Opened = TRUE;
    *fileResult = &private->File;
    *deviceResult = top;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Driver objects                                                      */
/* ------------------------------------------------------------------ */

static NTSTATUS NTAPI invalidRequest(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static VOID removeDriver(PVOID body)
{
    WK_DRIVER_PRIVATE *private = body;
    WK_DRIVER_EXTENSION_BLOCK **link = &driverExtensions;
    while (*link) {
        if ((*link)->Driver == &private->Driver) {
            WK_DRIVER_EXTENSION_BLOCK *block = *link;
            *link = block->Next;
            WkPoolFree(block);
        } else
            link = &(*link)->Next;
    }
    WkPoolFree(private->Driver.DriverName.Buffer);
}

PDRIVER_OBJECT WkIoCreateDriver(PCWSTR name)
{
    WK_DRIVER_PRIVATE *private = WkObjectCreate(sizeof(WK_DRIVER_PRIVATE), WK_OBJECT_DRIVER, removeDriver);
    ULONG i, chars = 0;
    if (!private) return NULL;
    private->Driver.Type = IO_TYPE_DRIVER;
    private->Driver.Size = sizeof(DRIVER_OBJECT);
    private->Driver.DriverExtension = &private->Extension;
    private->Extension.DriverObject = &private->Driver;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) private->Driver.MajorFunction[i] = invalidRequest;
    if (name) {
        while (name[chars] && chars < 0x7ffe) ++chars;
        private->Driver.DriverName.Buffer = WkPoolAllocate((chars + 1) * sizeof(WCHAR));
        if (!private->Driver.DriverName.Buffer) {
            WkObjectDereference(private);
            return NULL;
        }
        for (i = 0; i < chars; ++i) private->Driver.DriverName.Buffer[i] = name[i];
        private->Driver.DriverName.Length = (USHORT)(chars * sizeof(WCHAR));
        private->Driver.DriverName.MaximumLength = (USHORT)((chars + 1) * sizeof(WCHAR));
    }
    return &private->Driver;
}

static NTSTATUS NTAPI ioAllocateDriverObjectExtension(PDRIVER_OBJECT driver, PVOID identification,
    ULONG size, PVOID *extension)
{
    WK_DRIVER_EXTENSION_BLOCK *block;
    *extension = NULL;
    for (block = driverExtensions; block; block = block->Next)
        if (block->Driver == driver && block->Identification == identification)
            return STATUS_OBJECT_NAME_COLLISION;
    block = WkPoolAllocate(ROUND8(sizeof(*block)) + size);
    if (!block) return STATUS_INSUFFICIENT_RESOURCES;
    block->Driver = driver;
    block->Identification = identification;
    block->Next = driverExtensions;
    driverExtensions = block;
    *extension = (PUCHAR)block + ROUND8(sizeof(*block));
    return STATUS_SUCCESS;
}

static PVOID NTAPI ioGetDriverObjectExtension(PDRIVER_OBJECT driver, PVOID identification)
{
    WK_DRIVER_EXTENSION_BLOCK *block;
    for (block = driverExtensions; block; block = block->Next)
        if (block->Driver == driver && block->Identification == identification)
            return (PUCHAR)block + ROUND8(sizeof(*block));
    return NULL;
}

#define xpReinitLock WkPlatDisable
#define xpReinitUnlock WkPlatRestore
#define xpReinitAlloc WkPoolAllocate
#define xpReinitFree WkPoolFree
#define xpReinitIrql() WkIrql
#include "wdxpreinit.h"

NTSTATUS WkXpRunDriverEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    return xpRunEntry(entry, driver, path);
}

#ifdef WK_KIT_LOAD
NTSTATUS WkXpRunTestEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    return xpRunTestEntry(entry, driver, path);
}
#endif

VOID WkXpDropReinit(PDRIVER_OBJECT driver)
{
    xpDropReinit(driver);
}

VOID WkXpBeginStartup(VOID)
{
    xpBeginStartup();
}

VOID WkXpBeforeStartFor(PDRIVER_OBJECT const *drivers, unsigned driverCount)
{
    xpFlushBeforeStartFor(drivers, driverCount);
}

VOID WkXpEndStartupFor(PDRIVER_OBJECT const *drivers, unsigned driverCount)
{
    xpEndStartupFor(drivers, driverCount);
}

static VOID NTAPI ioRegisterBootDriverReinitialization(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    xpQueueBootReinit(driver, routine, context);
}

static VOID NTAPI ioRegisterDriverReinitialization(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    xpQueueReinit(driver, routine, context);
}

/* ------------------------------------------------------------------ */
/* Shutdown                                                            */
/* ------------------------------------------------------------------ */

static NTSTATUS registerShutdown(WK_SHUTDOWN_ENTRY **list, PDEVICE_OBJECT device)
{
    WK_SHUTDOWN_ENTRY *entry = WkPoolAllocate(sizeof(*entry));
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    WkObjectReference(device);
    entry->Device = device;
    entry->Next = *list;
    *list = entry;
    if (extra) extra->ShutdownNotify = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ioRegisterShutdownNotification(PDEVICE_OBJECT device)
{
    return registerShutdown(&shutdownList, device);
}

NTSTATUS NTAPI WkKmdfRegisterLastChanceShutdown(PDEVICE_OBJECT device)
{
    return registerShutdown(&lastChanceShutdownList, device);
}

static VOID unregisterShutdown(WK_SHUTDOWN_ENTRY **link, PDEVICE_OBJECT device)
{
    while (*link) {
        if ((*link)->Device == device) {
            WK_SHUTDOWN_ENTRY *entry = *link;
            *link = entry->Next;
            WkPoolFree(entry);
            WkObjectDereference(device);
        } else
            link = &(*link)->Next;
    }
}

static VOID NTAPI ioUnregisterShutdownNotification(PDEVICE_OBJECT device)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    unregisterShutdown(&shutdownList, device);
    unregisterShutdown(&lastChanceShutdownList, device);
    if (extra) extra->ShutdownNotify = FALSE;
}

/* The device's driver by the last part of its object's name, for the hang
 * log's points (record 0198). */
static PCSTR hangDriver(PDEVICE_OBJECT device, char *out, ULONG bytes)
{
    PUNICODE_STRING name = device->DriverObject ? &device->DriverObject->DriverName : NULL;
    ULONG chars = name && name->Buffer ? name->Length / sizeof(WCHAR) : 0, i, n = 0;
    for (i = 0; i < chars; ++i) {
        WCHAR c = name->Buffer[i];
        if (c == '\\') n = 0;
        else if (n < bytes - 1) out[n++] = c > 0x20 && c < 0x7f ? (char)c : '?';
    }
    out[n] = 0;
    return n ? out : NULL;
}

/* IRP_MJ_SHUTDOWN with a bound (design record 0038, section 3.3): a
 * driver that does not answer in 10 s is passed over and its IRP left to
 * its completion, which frees it. */
static BOOLEAN sendMajorTimed(PDEVICE_OBJECT device, UCHAR major, WK_LATE_DONE lateDone, PVOID context, ULONG request)
{
    PIRP irp = majorIrp(device, major, NULL);
    BOOLEAN givenUp;
    if (!irp) return FALSE;
    (void)timedTo(device, irp, WK_SHUTDOWN_WAIT_MS, lateDone, context, &givenUp, request);
    if (givenUp) WkPlatDebug("WINWDM: IRP_MJ_SHUTDOWN not answered in 10 s, passed over\r\n");
    else WvIoFreeIrp(irp);
    return givenUp;
}

/* With the hang log on; apart, so that the name's buffer is on no other path. */
static BOOLEAN sendShutdownLogged(PDEVICE_OBJECT device, WK_LATE_DONE lateDone, PVOID context, ULONG request)
{
    char text[24];
    PCSTR name = hangDriver(device, text, sizeof(text));
    BOOLEAN late;
    WkHangCallBegin("IRP_MJ_SHUTDOWN", 0, name);
    late = sendMajorTimed(device, IRP_MJ_SHUTDOWN, lateDone, context, request);
    WkHangCallEnd("IRP_MJ_SHUTDOWN", 0, name, late ? STATUS_IO_TIMEOUT : STATUS_SUCCESS);
    return late;
}

/* NT sends IRP_MJ_SHUTDOWN to the registered device itself, not the top
 * of its stack. Each entry is taken off before its IRP goes, so a driver
 * that unregisters from its dispatch routine finds nothing left to undo.
 * A device leave() names is taken off and sent nothing (design record
 * 0038, section 3.3: a stack left out of the shutdown). The count of those
 * given up on is returned; lateDone is called as each comes back. */
static ULONG dispatchShutdown(WK_SHUTDOWN_ENTRY **list, BOOLEAN (*leave)(PDEVICE_OBJECT device),
    WK_LATE_DONE lateDone, PVOID context)
{
    ULONG givenUp = 0;
    while (*list) {
        WK_SHUTDOWN_ENTRY *entry = *list;
        PDEVICE_OBJECT device = entry->Device;
        WK_DEVICE_EXTRA *extra = WkIoExtra(device);
        *list = entry->Next;
        WkPoolFree(entry);
        if (extra) extra->ShutdownNotify = FALSE;
        if (leave && leave(device)) WkPlatDebug("WINWDM: IRP_MJ_SHUTDOWN left out with its stack\r\n");
        else {
            ULONG before = givenUp;
            ULONG request = 0;
            if (WK_VMM_PORT_TRACE)
                WkCmTracePort("WkIoShutdown send start target %p clock %lu ms",
                    (PVOID)device, WkPlatMilliseconds());
            if (WK_VMM_TRACE_MASK & WK_TRACE_IRP) {
                request = nextTraceRequest();
                WkCmTraceRing("WkIoShutdown send start request %lu clock %lu ms", request, WkPlatMilliseconds());
            }
            if (WK_HANG_CALLS() ? sendShutdownLogged(device, lateDone, context, request) :
                sendMajorTimed(device, IRP_MJ_SHUTDOWN, lateDone, context, request)) ++givenUp;
            if (WK_VMM_PORT_TRACE)
                WkCmTracePort("WkIoShutdown send end target %p clock %lu ms given up %u",
                    (PVOID)device, WkPlatMilliseconds(), givenUp != before);
            if (request && (WK_VMM_TRACE_MASK & WK_TRACE_IRP))
                WkCmTraceRing("WkIoShutdown send end request %lu clock %lu ms given up %u",
                    request, WkPlatMilliseconds(), givenUp != before);
        }
        WkObjectDereference(device);
    }
    return givenUp;
}

ULONG WkIoShutdown(BOOLEAN (*leave)(PDEVICE_OBJECT device), WK_LATE_DONE lateDone, PVOID context)
{
    return dispatchShutdown(&shutdownList, leave, lateDone, context);
}

ULONG WkIoLastChanceShutdown(BOOLEAN (*leave)(PDEVICE_OBJECT device), WK_LATE_DONE lateDone, PVOID context)
{
    return dispatchShutdown(&lastChanceShutdownList, leave, lateDone, context);
}

ULONG WkIoShutdownCount(VOID)
{
    WK_SHUTDOWN_ENTRY *entry;
    ULONG n = 0;
    for (entry = shutdownList; entry; entry = entry->Next) ++n;
    for (entry = lastChanceShutdownList; entry; entry = entry->Next) ++n;
    return n;
}

/* ------------------------------------------------------------------ */
/* Power                                                               */
/* ------------------------------------------------------------------ */

static NTSTATUS NTAPI poCallDriver(PDEVICE_OBJECT device, PIRP irp) { return WvIofCallDriver(device, irp); }
static VOID NTAPI poStartNextPowerIrp(PIRP irp) { (void)irp; }

static POWER_STATE NTAPI poSetPowerState(PDEVICE_OBJECT device, POWER_STATE_TYPE type, POWER_STATE state)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    POWER_STATE old = state;
    if (!extra) return old;
    if (type == SystemPowerState) {
        old.SystemState = (SYSTEM_POWER_STATE)extra->SystemPowerState;
        extra->SystemPowerState = state.SystemState;
    } else {
        old.DeviceState = (DEVICE_POWER_STATE)extra->DevicePowerState;
        extra->DevicePowerState = state.DeviceState;
    }
    return old;
}

typedef struct {
    WORK_QUEUE_ITEM Item;
    PDEVICE_OBJECT Device;
    PDEVICE_OBJECT Top;
    PIRP Irp;
    UCHAR Minor;
    POWER_STATE State;
    PREQUEST_POWER_COMPLETE Completion;
    PVOID Context;
} WK_POWER_REQUEST;

static NTSTATUS NTAPI powerDone(PDEVICE_OBJECT unused, PIRP irp, PVOID context)
{
    WK_POWER_REQUEST *request = context;
    IO_STATUS_BLOCK status = irp->IoStatus;
    (void)unused;
    if (request->Completion)
        request->Completion(request->Device, request->Minor, request->State, request->Context, &status);
    WvIoFreeIrp(irp);
    WkObjectDereference(request->Top);
    WkObjectDereference(request->Device);
    WkPoolFree(request);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* The top of the device's stack, with a reference to it and one to the
 * device, or NULL when the deletion of any device on the way has begun: one
 * step with interrupts masked, so that no detach or deletion comes between
 * the walk and the references (design record 0185, section 1.4). */
static PDEVICE_OBJECT powerTarget(PDEVICE_OBJECT device)
{
    ULONG token = WkPlatDisable();
    PDEVICE_OBJECT top = device, at;
    for (at = device; at; at = at->AttachedDevice) {
        WK_DEVICE_EXTRA *extra = WkIoExtra(at);
        if (extra && extra->Deleted) {
            WkPlatRestore(token);
            return NULL;
        }
        top = at;
    }
    WkObjectReference(device);
    WkObjectReference(top);
    WkPlatRestore(token);
    return top;
}

/* As powerSend, with the hang log on. */
static VOID powerSendLogged(WK_POWER_REQUEST *request)
{
    PCSTR what = request->Minor == IRP_MN_SET_POWER ? "SET_POWER" :
        request->Minor == IRP_MN_QUERY_POWER ? "QUERY_POWER" : "WAIT_WAKE";
    char text[24];
    PCSTR name = hangDriver(request->Top, text, sizeof(text));
    NTSTATUS status;
    WkHangCallBegin(what, 0, name);
    status = WvIofCallDriver(request->Top, request->Irp);
    WkHangCallEnd(what, 0, name, status);      /* the request may be gone by now */
}

/* The stack is not walked again: the request goes to the top it was admitted
 * for. A removal begun since is for the driver's remove lock, as on NT. */
static VOID NTAPI powerSend(PVOID parameter)
{
    WK_POWER_REQUEST *request = parameter;
    if (WK_HANG_CALLS()) powerSendLogged(request);
    else WvIofCallDriver(request->Top, request->Irp);
}

/* Sent from the system work queue, never inline: the requester may hold
 * its own state across the call, as on Windows 98. */
static NTSTATUS NTAPI poRequestPowerIrp(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE state,
    PREQUEST_POWER_COMPLETE completion, PVOID context, PIRP *result)
{
    WK_POWER_REQUEST *request;
    PIO_STACK_LOCATION next;
    PDEVICE_OBJECT top;
    PIRP irp;
    if (minor != IRP_MN_SET_POWER && minor != IRP_MN_QUERY_POWER && minor != IRP_MN_WAIT_WAKE)
        return STATUS_INVALID_PARAMETER_2;
    top = powerTarget(device);
    if (!top) return STATUS_DELETE_PENDING;
    request = WkPoolAllocate(sizeof(*request));
    irp = request ? WvIoAllocateIrp(top->StackSize, FALSE) : NULL;
    if (!irp) {
        if (request) WkPoolFree(request);
        WkObjectDereference(top);
        WkObjectDereference(device);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    request->Device = device;
    request->Top = top;
    request->Irp = irp;
    request->Minor = minor;
    request->State = state;
    request->Completion = completion;
    request->Context = context;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    next = irp->Tail.Overlay.CurrentStackLocation - 1;
    next->MajorFunction = IRP_MJ_POWER;
    next->MinorFunction = minor;
    if (minor == IRP_MN_WAIT_WAKE)
        next->Parameters.WaitWake.PowerState = state.SystemState;
    else {
        next->Parameters.Power.Type = DevicePowerState;
        next->Parameters.Power.State = state;
    }
    next->CompletionRoutine = powerDone;
    next->Context = request;
    next->Control = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;
    if (result) *result = irp;
    request->Item.WorkerRoutine = powerSend;
    request->Item.Parameter = request;
    WvExQueueWorkItem(&request->Item, DelayedWorkQueue);
    return STATUS_PENDING;
}

#ifdef WK_PO_IDLE
/* Idle detection's hooks (wdmpower.c), under WkSvcLock. */
BOOLEAN WkSvcDeviceRefused(PDEVICE_OBJECT device)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    return (BOOLEAN)(!extra || extra->Deleted);
}

DEVICE_POWER_STATE WkSvcDevicePowerState(PDEVICE_OBJECT device)
{
    return (DEVICE_POWER_STATE)WkIoExtra(device)->DevicePowerState;
}

NTSTATUS WkSvcRequestPower(PDEVICE_OBJECT device, DEVICE_POWER_STATE state)
{
    POWER_STATE power;
    power.DeviceState = state;
    return poRequestPowerIrp(device, IRP_MN_SET_POWER, power, NULL, NULL, NULL);
}
#endif

/* The macro of wdm.h: a store through the idle counter. */
static VOID NTAPI poSetDeviceBusy(PULONG idle) { *(volatile ULONG *)idle = 0; }

/* ------------------------------------------------------------------ */
/* The rest                                                            */
/* ------------------------------------------------------------------ */

/* Windows 98's answer, so that the drivers take their Windows 98 paths
 * (record 0004, section 3.3; maintainers: "keep IoIsWdmVersionAvailable
 * answering 1.0"). The ceiling is what is implemented for this start,
 * WkPlat31WdmImplemented selects 1.00, 1.20 or 6.00 (record 0083,
 * section 4), and the caller supplies the configured ceiling. */
static ULONG reportedLevel = WK_WDM_IMPLEMENTED;

VOID WkIoSetReportedLevel(ULONG level, ULONG implemented)
{
    reportedLevel = level > implemented ? implemented : level;
}

ULONG WkIoReportedLevel(VOID) { return reportedLevel; }
ULONG Wk600ReportedLevel(VOID) { return WkIoReportedLevel(); }

static BOOLEAN NTAPI ioIsWdmVersionAvailable(UCHAR major, UCHAR minor)
{
    return (BOOLEAN)WkXpWdmVersionAvailable(reportedLevel, major, minor);
}

/* A driver's own lower level (record 0006, section 3, on the VMM backend;
 * record 0123, section 3.5): its import of IoIsWdmVersionAvailable is linked
 * to the fixed routine of that level, chosen once when it is loaded. */
static BOOLEAN NTAPI ioWdm100(UCHAR major, UCHAR minor) { return (BOOLEAN)WkXpWdmVersionAvailable(0x100, major, minor); }
static BOOLEAN NTAPI ioWdm105(UCHAR major, UCHAR minor) { return (BOOLEAN)WkXpWdmVersionAvailable(0x105, major, minor); }
static BOOLEAN NTAPI ioWdm110(UCHAR major, UCHAR minor) { return (BOOLEAN)WkXpWdmVersionAvailable(0x110, major, minor); }
static BOOLEAN NTAPI ioWdm120(UCHAR major, UCHAR minor) { return (BOOLEAN)WkXpWdmVersionAvailable(0x120, major, minor); }

/* The level a driver's WdmLevel value gives it, or 0 when the value is not
 * honoured: only 1.00, 1.05, 1.10 and 1.20, and only below what the host
 * reports for this start (it lowers, never raises). */
ULONG WkIoImageLevel(ULONG value, ULONG reported)
{
    if (value != 0x100 && value != 0x105 && value != 0x110 && value != 0x120) return 0;
    return value < reported ? value : 0;
}

PVOID WkIoWdmVersionRoutine(ULONG level)
{
    switch (level) {
    case 0x100: return (PVOID)ioWdm100;
    case 0x105: return (PVOID)ioWdm105;
    case 0x110: return (PVOID)ioWdm110;
    case 0x120: return (PVOID)ioWdm120;
    default: return NULL;
    }
}

static NTSTATUS NTAPI ioWMIRegistrationControl(PDEVICE_OBJECT device, ULONG action)
{
    (void)device; (void)action;
    return STATUS_SUCCESS;
}

static VOID NTAPI ioInvalidateDeviceRelations(PDEVICE_OBJECT pdo, DEVICE_RELATION_TYPE type)
{
    WkPnpInvalidateRelations(pdo, type);
}

/* The XP DDK sets the device to verify on the thread the IRP names, and
 * an IRP that names none leaves every thread's state alone (XP SP3 x86,
 * record 0090, section 3.9). No referral path spans hosted I/O and the
 * native file systems (record 0063), so the thread's state is the result. */
static VOID NTAPI ioSetHardErrorOrVerifyDevice(PIRP irp, PDEVICE_OBJECT device)
{
    if (WkPlat31IsWindows95()) WkSchedSetDeviceToVerify(irp->Tail.Overlay.Thread, device);
}
/* The process a gateway entry attached, else the one system process. */
static PVOID NTAPI ioGetCurrentProcess(VOID)
{
    PVOID gateway = WkSchedCurrentProcess();
    return gateway ? gateway : WkGetCurrentProcess();
}

/* One block for every caller, its counts zero at the start: Windows 95's
 * disks, ports and drives are not the second stage's devices, and a driver
 * counting its own there may write it (design record 0025, section 3.4). */
static CONFIGURATION_INFORMATION configuration;
static PCONFIGURATION_INFORMATION NTAPI ioGetConfigurationInformation(VOID) { return &configuration; }

const WK_EXPORT WkIoExports[] = {
    { "IoGetConfigurationInformation", (PVOID)ioGetConfigurationInformation },
    { "IoCreateDevice", (PVOID)WvIoCreateDevice },
    { "IoDeleteDevice", (PVOID)WvIoDeleteDevice },
    { "IoAttachDeviceToDeviceStack", (PVOID)WvIoAttachDeviceToDeviceStack },
    { "IoAttachDeviceToDeviceStackSafe", (PVOID)ioAttachDeviceToDeviceStackSafe },
    { "IoAttachDeviceByPointer", (PVOID)ioAttachDeviceByPointer },
    { "IoDetachDevice", (PVOID)ioDetachDevice },
    { "IoGetAttachedDevice", (PVOID)WvIoGetAttachedDevice },
    { "IoGetAttachedDeviceReference", (PVOID)ioGetAttachedDeviceReference },
    { "IoGetRelatedDeviceObject", (PVOID)ioGetRelatedDeviceObject },
    { "IoCreateSymbolicLink", (PVOID)ioCreateSymbolicLink },
    { "IoCreateUnprotectedSymbolicLink", (PVOID)ioCreateSymbolicLink },
    { "IoDeleteSymbolicLink", (PVOID)ioDeleteSymbolicLink },
    { "IoGetDeviceObjectPointer", (PVOID)ioGetDeviceObjectPointer },
    { "IoAllocateIrp", (PVOID)WvIoAllocateIrp },
    { "IoFreeIrp", (PVOID)WvIoFreeIrp },
    { "IoInitializeIrp", (PVOID)ioInitializeIrp },
    { "IoReuseIrp", (PVOID)ioReuseIrp },
    { "IoBuildDeviceIoControlRequest", (PVOID)ioBuildDeviceIoControlRequest },
    { "IoBuildSynchronousFsdRequest", (PVOID)ioBuildSynchronousFsdRequest },
    { "IoBuildAsynchronousFsdRequest", (PVOID)ioBuildAsynchronousFsdRequest },
    { "IofCallDriver", (PVOID)hostedCallDriver },
    { "IoCallDriver", (PVOID)ioCallDriver },
    { "IoForwardIrpSynchronously", (PVOID)ioForwardIrpSynchronously },
    { "IoSetCompletionRoutineEx", (PVOID)ioSetCompletionRoutineEx },
    { "IofCompleteRequest", (PVOID)WvIofCompleteRequest },
    { "IoCompleteRequest", (PVOID)ioCompleteRequest },
    { "IoCancelIrp", (PVOID)ioCancelIrp },
    { "IoAcquireCancelSpinLock", (PVOID)ioAcquireCancelSpinLock },
    { "IoReleaseCancelSpinLock", (PVOID)ioReleaseCancelSpinLock },
    { "IoAllocateDriverObjectExtension", (PVOID)ioAllocateDriverObjectExtension },
    { "IoGetDriverObjectExtension", (PVOID)ioGetDriverObjectExtension },
    { "IoRegisterBootDriverReinitialization", (PVOID)ioRegisterBootDriverReinitialization },
    { "IoRegisterDriverReinitialization", (PVOID)ioRegisterDriverReinitialization },
    { "IoRegisterShutdownNotification", (PVOID)ioRegisterShutdownNotification },
    { "IoUnregisterShutdownNotification", (PVOID)ioUnregisterShutdownNotification },
    { "IoIsWdmVersionAvailable", (PVOID)ioIsWdmVersionAvailable },
    { "IoWMIRegistrationControl", (PVOID)ioWMIRegistrationControl },
    { "IoInvalidateDeviceRelations", (PVOID)ioInvalidateDeviceRelations },
    { "IoSetHardErrorOrVerifyDevice", (PVOID)ioSetHardErrorOrVerifyDevice },
    { "IoGetDeviceToVerify", (PVOID)WvIoGetDeviceToVerify },
    { "IoSetThreadHardErrorMode", (PVOID)WvIoSetThreadHardErrorMode },
    { "IoGetCurrentProcess", (PVOID)ioGetCurrentProcess },
    { "PsGetCurrentProcess", (PVOID)ioGetCurrentProcess },
    { "PoCallDriver", (PVOID)poCallDriver },
    { "PoStartNextPowerIrp", (PVOID)poStartNextPowerIrp },
    { "PoSetPowerState", (PVOID)poSetPowerState },
    { "PoRequestPowerIrp", (PVOID)poRequestPowerIrp },
#ifdef WK_PO_IDLE
    { "PoRegisterDeviceForIdleDetection", (PVOID)WkPoRegisterDeviceForIdleDetection },
#endif
    { "PoSetDeviceBusy", (PVOID)poSetDeviceBusy },
    { NULL, NULL }
};
