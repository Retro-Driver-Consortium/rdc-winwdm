/* AVStream event registration and delivery (XP DDK inc/crt/ks.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

#define EVENT_TAG 0x45535641UL

struct AVS_REGISTRATION {
    ULONG Tag;
    ULONG InFlight;
    ULONGLONG Sequence;
    AVS_OBJECT *Owner;
    PVOID Identity;
    PVOID Target;
    BOOLEAN Referenced;
    BOOLEAN Listed;
    BOOLEAN Adding;
    BOOLEAN RemoveOnFinish;
    BOOLEAN Retired;
    BOOLEAN NotifyQueued;
    KPRIORITY Increment;
    LONG Adjustment;
    KEVENT Idle;
    WORK_QUEUE_ITEM RetireWork;
    WORK_QUEUE_ITEM NotifyWork;
    KSEVENT_ENTRY Entry;
};

static AVS_REGISTRATION *registration(PKSEVENT_ENTRY entry)
{
    AVS_REGISTRATION *r;
    if (!entry) return NULL;
    r = CONTAINING_RECORD(entry, AVS_REGISTRATION, Entry);
    return r->Tag == EVENT_TAG ? r : NULL;
}

static VOID hold(AVS_REGISTRATION *r)
{
    if (!r->InFlight++) KeResetEvent(&r->Idle);
}

static VOID release(AVS_REGISTRATION *r)
{
    KIRQL old;
    KeAcquireSpinLock(&r->Owner->EventLock, &old);
    if (!--r->InFlight) KeSetEvent(&r->Idle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&r->Owner->EventLock, old);
}

static VOID detach(AVS_REGISTRATION *r)
{
    r->Retired = TRUE;
    r->Entry.Flags |= KSEVENT_ENTRY_DELETED;
    if (r->Listed) {
        RemoveEntryList(&r->Entry.ListEntry);
        r->Listed = FALSE;
    }
}

/* A minidriver can remove or fire a one-shot entry from within its add
 * callback. The request owns the entry until the callback completes. */
static BOOLEAN retire(AVS_REGISTRATION *r)
{
    detach(r);
    if (!r->Adding) return TRUE;
    r->RemoveOnFinish = TRUE;
    return FALSE;
}

/* EventLock protects rundown of registrations and active generation passes. */
static VOID holdEvents(AVS_OBJECT *object)
{
    if (!object->EventCount++) KeResetEvent(&object->EventsIdle);
}

static VOID releaseEvents(AVS_OBJECT *object)
{
    if (!--object->EventCount) KeSetEvent(&object->EventsIdle, IO_NO_INCREMENT, FALSE);
}

static VOID destroy(AVS_REGISTRATION *r, BOOLEAN callRemove)
{
    AVS_OBJECT *object = r->Owner;
    PFILE_OBJECT file = r->Entry.FileObject;
    KIRQL old;
    AVS_TRACE(("host: AVStream release event %p object %p file %p waiting for idle\n", r, object, file));
    KeWaitForSingleObject(&r->Idle, Executive, KernelMode, FALSE, NULL);
    /* Synchronize with the last user signalling Idle under EventLock. */
    KeAcquireSpinLock(&object->EventLock, &old);
    KeReleaseSpinLock(&object->EventLock, old);
    if (callRemove && r->Entry.EventItem->RemoveHandler) {
        AVS_TRACE(("host: AVStream event RemoveHandler %p file %p entry %p\n",
                   (PVOID)r->Entry.EventItem->RemoveHandler, file, &r->Entry));
        r->Entry.EventItem->RemoveHandler(r->Entry.FileObject, &r->Entry);
        AVS_TRACE(("host: AVStream event RemoveHandler returned entry %p\n", &r->Entry));
    }
    if (r->Referenced) ObDereferenceObject(r->Target);
    r->Tag = 0;
    WkAvsFree(r);
    KeAcquireSpinLock(&object->EventLock, &old);
    releaseEvents(object);
    KeReleaseSpinLock(&object->EventLock, old);
    /* Dropping the last file reference can itself dispatch Close. */
    ObDereferenceObject(file);
    WkAvsDereference(object);
}

static VOID NTAPI retireWork(PVOID context) { destroy(context, TRUE); }

static VOID NTAPI notifyWork(PVOID context)
{
    AVS_REGISTRATION *r = context;
    PWORK_QUEUE_ITEM client = r->Target;
    KIRQL old;
    client->WorkerRoutine(client->Parameter);
    KeAcquireSpinLock(&r->Owner->EventLock, &old);
    r->NotifyQueued = FALSE;
    KeReleaseSpinLock(&r->Owner->EventLock, old);
    release(r);
}

static NTSTATUS signalEvent(AVS_REGISTRATION *r)
{
    BOOLEAN queue = FALSE;
    KIRQL old;
    PKSEVENTDATA data = r->Entry.EventData;
    switch (r->Entry.NotificationType) {
    case KSEVENTF_EVENT_HANDLE:
    case KSEVENTF_EVENT_OBJECT:
        KeSetEvent(r->Target, r->Increment, FALSE);
        break;
    case KSEVENTF_SEMAPHORE_HANDLE:
    case KSEVENTF_SEMAPHORE_OBJECT:
#ifdef WK_AVS_NATIVE_TEST
        return WkAvsTestNativeSemaphore(r->Target, r->Increment, r->Adjustment);
#elif defined(WK_HOST) || defined(WK_AVS_NATIVE)
        /* The DDK semaphore limit is checked under the dispatcher lock.
         * Catch the exception from that check instead of racing it. */
        __try {
            KeReleaseSemaphore(r->Target, r->Increment, r->Adjustment, FALSE);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return GetExceptionCode();
        }
#else
        KeReleaseSemaphore(r->Target, r->Increment, r->Adjustment, FALSE);
#endif
        break;
    case KSEVENTF_DPC:
        KeInsertQueueDpc(r->Target, NULL, NULL);
        break;
    case KSEVENTF_WORKITEM:
        KeAcquireSpinLock(&r->Owner->EventLock, &old);
        if (!r->NotifyQueued) {
            hold(r);
            queue = r->NotifyQueued = TRUE;
        }
        KeReleaseSpinLock(&r->Owner->EventLock, old);
        if (queue) ExQueueWorkItem(&r->NotifyWork, data->WorkItem.WorkQueueType);
        break;
    default:
        return STATUS_NOT_SUPPORTED;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS deliver(AVS_REGISTRATION *r, BOOLEAN oneShot)
{
    NTSTATUS status = signalEvent(r);
    /* Queue retirement after releasing the generator's reference. Work-item
     * notifications above are admitted before retirement and drain first. */
    release(r);
    if (oneShot) ExQueueWorkItem(&r->RetireWork, DelayedWorkQueue);
    return status;
}

NTSTATUS NTAPI KsGenerateEvent(PKSEVENT_ENTRY entry)
{
    AVS_REGISTRATION *r = registration(entry);
    BOOLEAN oneShot = FALSE;
    KIRQL old;
    if (!r) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&r->Owner->EventLock, &old);
    if (!r->Listed || r->Retired) {
        KeReleaseSpinLock(&r->Owner->EventLock, old);
        return STATUS_NOT_FOUND;
    }
    hold(r);
    if (r->Entry.Flags & KSEVENT_ENTRY_ONESHOT) oneShot = retire(r);
    KeReleaseSpinLock(&r->Owner->EventLock, old);
    return deliver(r, oneShot);
}

static BOOLEAN callMatch(PFNKSGENERATEEVENTCALLBACK callback, PVOID context, PKSEVENT_ENTRY entry)
{
    BOOLEAN keep;
    KIRQL old;
    if (!callback) return TRUE;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    keep = callback(context, entry);
    KeLowerIrql(old);
    return keep;
}

VOID NTAPI KsGenerateEvents(PVOID publicObject, const GUID *set, ULONG id, ULONG size,
                            PVOID data, PFNKSGENERATEEVENTCALLBACK callback, PVOID context)
{
    AVS_OBJECT *object = WkAvsObject(publicObject);
    ULONGLONG after = 0, end;
    KIRQL old;
    (void)size;
    (void)data;
    if (!object) return;
    KeAcquireSpinLock(&object->EventLock, &old);
    if (object->EventsClosed) {
        KeReleaseSpinLock(&object->EventLock, old);
        return;
    }
    holdEvents(object);
    end = object->EventSequence;
    for (;;) {
        AVS_REGISTRATION *r = NULL;
        PLIST_ENTRY link;
        BOOLEAN oneShot = FALSE;
        for (link = object->Events.Flink; link != &object->Events; link = link->Flink) {
            KSEVENT_ENTRY *e = CONTAINING_RECORD(link, KSEVENT_ENTRY, ListEntry);
            AVS_REGISTRATION *entry = registration(e);
            if (entry->Sequence > end) break;
            if (entry->Sequence > after && (!set || WkAvsGuid(set, e->EventSet->Set)) &&
                e->EventItem->EventId == id) { r = entry; break; }
        }
        if (!r) {
            releaseEvents(object);
            KeReleaseSpinLock(&object->EventLock, old);
            return;
        }
        after = r->Sequence;
        hold(r);
        KeReleaseSpinLock(&object->EventLock, old);
        if (callMatch(callback, context, &r->Entry)) {
            KeAcquireSpinLock(&object->EventLock, &old);
            if (!r->Retired) {
                if (r->Entry.Flags & KSEVENT_ENTRY_ONESHOT) oneShot = retire(r);
                KeReleaseSpinLock(&object->EventLock, old);
                deliver(r, oneShot);
            } else {
                KeReleaseSpinLock(&object->EventLock, old);
                release(r);
            }
        } else release(r);
        KeAcquireSpinLock(&object->EventLock, &old);
    }
}

static NTSTATUS addEvent(AVS_OBJECT *object, PKSEVENT_ENTRY entry)
{
    AVS_REGISTRATION *r = registration(entry);
    KIRQL old;
    NTSTATUS status = STATUS_SUCCESS;
    if (!object || !r || r->Owner != object) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&object->EventLock, &old);
    if (object->EventsClosed || r->Retired) status = STATUS_DELETE_PENDING;
    else if (!r->Listed) {
        InsertTailList(&object->Events, &entry->ListEntry);
        r->Listed = TRUE;
        r->Sequence = ++object->EventSequence;
    }
    KeReleaseSpinLock(&object->EventLock, old);
    return status;
}

VOID NTAPI KsAddEvent(PVOID publicObject, PKSEVENT_ENTRY entry)
{
    (void)addEvent(WkAvsObject(publicObject), entry);
}

NTSTATUS NTAPI KsDefaultAddEventHandler(PIRP irp, PKSEVENTDATA data, PKSEVENT_ENTRY entry)
{
    if (!entry || data != entry->EventData) return STATUS_INVALID_PARAMETER;
    return addEvent(WkAvsFromIrp(irp), entry);
}

static VOID removeEvents(AVS_OBJECT *object, PVOID identity, BOOLEAN closing)
{
    KIRQL old;
    for (;;) {
        AVS_REGISTRATION *r = NULL;
        BOOLEAN destroyNow = FALSE;
        PLIST_ENTRY link;
        KeAcquireSpinLock(&object->EventLock, &old);
        if (closing) object->EventsClosed = TRUE;
        for (link = object->Events.Flink; link != &object->Events; link = link->Flink) {
            KSEVENT_ENTRY *e = CONTAINING_RECORD(link, KSEVENT_ENTRY, ListEntry);
            AVS_REGISTRATION *candidate = registration(e);
            if (!identity || candidate->Identity == identity) {
                r = candidate;
                destroyNow = retire(r);
                break;
            }
        }
        KeReleaseSpinLock(&object->EventLock, old);
        if (!r) return;
        if (destroyNow) destroy(r, TRUE);
    }
}

VOID WkAvsRemoveEvents(AVS_OBJECT *object) { removeEvents(object, NULL, TRUE); }

static NTSTATUS refHandle(AVS_REGISTRATION *r, HANDLE handle, BOOLEAN event, KPROCESSOR_MODE mode)
{
    POBJECT_TYPE type;
    NTSTATUS status;
#ifdef WK_HOST
    /* WDMHOST resolves the NT export's cell address, or its own fallback cell. */
    POBJECT_TYPE *cell = (POBJECT_TYPE *)WhResolveImport("ntoskrnl.exe",
        event ? "ExEventObjectType" : "ExSemaphoreObjectType");
    type = cell ? *cell : NULL;
#elif defined(WK_AVS_EARLY_NT)
    type = NULL;
#else
    type = AVS_TYPE_IMPORT(event ? ExEventObjectType : ExSemaphoreObjectType);
#endif
    if (!type) return STATUS_NOT_SUPPORTED;
    status = ObReferenceObjectByHandle(handle, event ? EVENT_MODIFY_STATE : SEMAPHORE_MODIFY_STATE,
                                       type, mode, &r->Target, NULL);
    r->Referenced = NT_SUCCESS(status);
    return status;
}

static NTSTATUS setTarget(AVS_REGISTRATION *r, KPROCESSOR_MODE mode)
{
    PKSEVENTDATA data = r->Entry.EventData;
    switch (data->NotificationType) {
    case KSEVENTF_EVENT_HANDLE:
        return refHandle(r, data->EventHandle.Event, TRUE, mode);
    case KSEVENTF_SEMAPHORE_HANDLE:
        r->Adjustment = data->SemaphoreHandle.Adjustment;
        if (r->Adjustment <= 0) return STATUS_INVALID_PARAMETER;
        return refHandle(r, data->SemaphoreHandle.Semaphore, FALSE, mode);
    }
    if (mode != KernelMode) return STATUS_INVALID_PARAMETER;
    switch (data->NotificationType) {
    case KSEVENTF_EVENT_OBJECT:
        r->Target = data->EventObject.Event;
        r->Increment = data->EventObject.Increment;
        break;
    case KSEVENTF_SEMAPHORE_OBJECT:
        r->Target = data->SemaphoreObject.Semaphore;
        r->Increment = data->SemaphoreObject.Increment;
        r->Adjustment = data->SemaphoreObject.Adjustment;
        if (r->Adjustment <= 0) return STATUS_INVALID_PARAMETER;
        break;
    case KSEVENTF_DPC: r->Target = data->Dpc.Dpc; break;
    case KSEVENTF_WORKITEM:
        if ((ULONG)data->WorkItem.WorkQueueType >= MaximumWorkQueue)
            return STATUS_INVALID_PARAMETER;
        r->Target = data->WorkItem.WorkQueueItem;
        break;
    default: return STATUS_NOT_SUPPORTED;
    }
    return r->Target ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

NTSTATUS WkAvsEventControl(AVS_REQUEST *request, ULONG code, PKSIDENTIFIER id,
                           const KSEVENT_SET *set, const KSEVENT_ITEM *item)
{
    PIRP irp = request->Inner;
    AVS_REGISTRATION *r;
    PKSEVENTDATA data;
    ULONG op, bytes;
    KIRQL old;
    NTSTATUS status;
    if (code == IOCTL_KS_DISABLE_EVENT) {
        PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(request->Outer);
        ULONG length = stack->Parameters.DeviceIoControl.InputBufferLength;
        if (length && length < sizeof(KSEVENTDATA)) return STATUS_INVALID_BUFFER_SIZE;
        removeEvents(request->Object, length ? stack->Parameters.DeviceIoControl.Type3InputBuffer : NULL, FALSE);
        return STATUS_SUCCESS;
    }
    op = id->Flags & ~KSEVENT_TYPE_TOPOLOGY;
    if (op == KSEVENT_TYPE_BASICSUPPORT) {
        ULONG flags = KSEVENT_TYPE_ENABLE | KSEVENT_TYPE_ONESHOT | KSEVENT_TYPE_BASICSUPPORT;
        if (item->SupportHandler) return item->SupportHandler(irp, id, request->Output);
        return WkAvsCopyResult(irp, request->Output, &flags, sizeof(flags));
    }
    if (op != KSEVENT_TYPE_ENABLE && op != KSEVENT_TYPE_ONESHOT) return STATUS_NOT_SUPPORTED;
    bytes = item->DataInput < sizeof(KSEVENTDATA) ? sizeof(KSEVENTDATA) : item->DataInput;
    if (request->OutLength < bytes || !request->Output) return STATUS_INVALID_BUFFER_SIZE;
    if (bytes > AVS_MAX_BUFFER - sizeof(*r) - 7 ||
        item->ExtraEntryData > AVS_MAX_BUFFER - sizeof(*r) - 7 - bytes)
        return STATUS_INVALID_BUFFER_SIZE;
    r = WkAvsAlloc(sizeof(*r) + item->ExtraEntryData + bytes + 7);
    if (!r) return STATUS_INSUFFICIENT_RESOURCES;
    status = ObReferenceObjectByPointer(request->File, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) { WkAvsFree(r); return status; }
    r->Owner = request->Object;
    WkAvsReference(r->Owner);
    KeAcquireSpinLock(&r->Owner->EventLock, &old);
    holdEvents(r->Owner);
    KeReleaseSpinLock(&r->Owner->EventLock, old);
    r->Tag = EVENT_TAG;
    r->Identity = request->Outer->UserBuffer;
    data = (PKSEVENTDATA)(((ULONG_PTR)(r + 1) + item->ExtraEntryData + 7) & ~(ULONG_PTR)7);
    RtlCopyMemory(data, request->Output, bytes);
    InitializeListHead(&r->Entry.ListEntry);
    r->Entry.EventData = data;
    r->Entry.NotificationType = data->NotificationType;
    r->Entry.EventSet = set;
    r->Entry.EventItem = item;
    r->Entry.FileObject = request->File;
    if (op == KSEVENT_TYPE_ONESHOT) r->Entry.Flags |= KSEVENT_ENTRY_ONESHOT;
    KeInitializeEvent(&r->Idle, NotificationEvent, TRUE);
    ExInitializeWorkItem(&r->RetireWork, retireWork, r);
    ExInitializeWorkItem(&r->NotifyWork, notifyWork, r);
    status = setTarget(r, irp->RequestorMode);
    if (!NT_SUCCESS(status)) { destroy(r, FALSE); return status; }
    r->Entry.Object = r->Target;
    r->Entry.SemaphoreAdjustment = r->Adjustment;
    r->Adding = TRUE;
    request->Registration = r;
    irp->Tail.Overlay.DriverContext[0] = &r->Entry;
    return item->AddHandler ? item->AddHandler(irp, data, &r->Entry) : KsDefaultAddEventHandler(irp, data, &r->Entry);
}

NTSTATUS WkAvsFinishEvent(AVS_REQUEST *request, NTSTATUS status)
{
    AVS_REGISTRATION *r = request->Registration;
    KIRQL old;
    BOOLEAN retired, callRemove;
    KeAcquireSpinLock(&r->Owner->EventLock, &old);
    r->Adding = FALSE;
    if (NT_SUCCESS(status) && (r->Owner->EventsClosed || (!r->Listed && !r->Retired)))
        status = STATUS_DELETE_PENDING;
    if (!NT_SUCCESS(status) && !r->Retired) detach(r);
    retired = r->Retired;
    callRemove = r->RemoveOnFinish;
    KeReleaseSpinLock(&r->Owner->EventLock, old);
    if (retired) destroy(r, callRemove);
    else if (request->Object->Type == AvsClock) WkAvsClockSchedule(request->Object);
    return status;
}
