/* AVStream object bags and counted work.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

typedef struct {
    LIST_ENTRY Link;
    ULONG Refs;
    PVOID Item;
    PFNKSFREE Free;
} AVS_ITEM;

typedef struct {
    LIST_ENTRY Link;
    AVS_ITEM *Shared;
} AVS_ITEM_REF;

static AVS_ITEM_REF *findItem(AVS_OBJECT *owner, PVOID item)
{
    PLIST_ENTRY p;
    for (p = owner->Bag.Flink; p != &owner->Bag; p = p->Flink) {
        AVS_ITEM_REF *ref = CONTAINING_RECORD(p, AVS_ITEM_REF, Link);
        if (ref->Shared->Item == item) return ref;
    }
    return NULL;
}

NTSTATUS NTAPI KsAddItemToObjectBag(KSOBJECT_BAG bag, PVOID item, PFNKSFREE freeItem)
{
    AVS_OBJECT *owner = WkAvsObject(bag);
    AVS_OBJECT *device;
    AVS_ITEM_REF *ref;
    AVS_ITEM *shared = NULL;
    PLIST_ENTRY p;
    if (!owner || !item) return STATUS_INVALID_PARAMETER;
    device = owner->Device;
    WkAvsLock(&device->BagLock);
    if (findItem(owner, item)) {
        WkAvsUnlock(&device->BagLock);
        return STATUS_SUCCESS;
    }
    ref = WkAvsAlloc(sizeof(*ref));
    if (ref) {
        for (p = device->BagItems.Flink; p != &device->BagItems; p = p->Flink) {
            AVS_ITEM *candidate = CONTAINING_RECORD(p, AVS_ITEM, Link);
            if (candidate->Item == item) {
                shared = candidate;
                break;
            }
        }
        if (!shared) {
            shared = WkAvsAlloc(sizeof(*shared));
            if (shared) {
                shared->Item = item;
                shared->Free = freeItem;
                InsertTailList(&device->BagItems, &shared->Link);
            }
        }
        if (shared) {
            ++shared->Refs;
            ref->Shared = shared;
            InsertTailList(&owner->Bag, &ref->Link);
        }
    }
    WkAvsUnlock(&device->BagLock);
    if (shared) return STATUS_SUCCESS;
    WkAvsFree(ref);
    return STATUS_INSUFFICIENT_RESOURCES;
}

ULONG NTAPI KsRemoveItemFromObjectBag(KSOBJECT_BAG bag, PVOID item, BOOLEAN freeItem)
{
    AVS_OBJECT *owner = WkAvsObject(bag);
    AVS_ITEM_REF *ref;
    AVS_ITEM *shared;
    ULONG left;
    if (!owner || !item) return 0;
    WkAvsLock(&owner->Device->BagLock);
    ref = findItem(owner, item);
    if (!ref) {
        WkAvsUnlock(&owner->Device->BagLock);
        return 0;
    }
    shared = ref->Shared;
    RemoveEntryList(&ref->Link);
    left = --shared->Refs;
    if (!left) RemoveEntryList(&shared->Link);
    WkAvsUnlock(&owner->Device->BagLock);
    WkAvsFree(ref);
    if (!left) {
        if (freeItem) {
            if (shared->Free) shared->Free(item);
            else WkAvsFree(item);
        }
        WkAvsFree(shared);
    }
    return left + 1;
}

VOID WkAvsDrainBag(AVS_OBJECT *object)
{
    while (!IsListEmpty(&object->Bag)) {
        AVS_ITEM_REF *ref = CONTAINING_RECORD(object->Bag.Flink, AVS_ITEM_REF, Link);
        KsRemoveItemFromObjectBag(object, ref->Shared->Item, TRUE);
    }
}

NTSTATUS NTAPI _KsEdit(KSOBJECT_BAG bag, PVOID *item, ULONG newSize, ULONG oldSize, ULONG tag)
{
    AVS_OBJECT *owner = WkAvsObject(bag);
    AVS_ITEM_REF *ref;
    PVOID edited, previous;
    NTSTATUS status;
    if (!owner || !item || !newSize) return STATUS_INVALID_PARAMETER;
    previous = *item;
    WkAvsLock(&owner->Device->BagLock);
    ref = findItem(owner, previous);
    if (ref && ref->Shared->Refs == 1 && oldSize == newSize) {
        WkAvsUnlock(&owner->Device->BagLock);
        return STATUS_SUCCESS;
    }
    WkAvsUnlock(&owner->Device->BagLock);
    edited = WkAvsTaggedAlloc(newSize, tag);
    if (!edited) return STATUS_INSUFFICIENT_RESOURCES;
    if (previous && oldSize) RtlCopyMemory(edited, previous, oldSize < newSize ? oldSize : newSize);
    status = KsAddItemToObjectBag(bag, edited, NULL);
    if (!NT_SUCCESS(status)) {
        WkAvsFree(edited);
        return status;
    }
    *item = edited;
    if (previous) KsRemoveItemFromObjectBag(bag, previous, TRUE);
    return STATUS_SUCCESS;
}

typedef struct {
    KSPIN_LOCK Lock;
    KEVENT Idle;
    WORK_QUEUE_ITEM Work;
    PWORK_QUEUE_ITEM Client;
    WORK_QUEUE_TYPE Queue;
    ULONG Count;
    BOOLEAN Running;
    BOOLEAN Closing;
    BOOLEAN Restart;
} AVS_WORKER;

static VOID NTAPI runCounted(PVOID context)
{
    AVS_WORKER *worker = context;
    KIRQL old;
    for (;;) {
        worker->Client->WorkerRoutine(worker->Client->Parameter);
        KeAcquireSpinLock(&worker->Lock, &old);
        if (worker->Restart && worker->Count) {
            worker->Restart = FALSE;
            KeReleaseSpinLock(&worker->Lock, old);
            continue;
        }
        worker->Restart = FALSE;
        worker->Running = FALSE;
        if (!worker->Count) KeSetEvent(&worker->Idle, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&worker->Lock, old);
        return;
    }
}

NTSTATUS NTAPI KsRegisterCountedWorker(WORK_QUEUE_TYPE type, PWORK_QUEUE_ITEM item, PKSWORKER *result)
{
    AVS_WORKER *worker;
    if (!result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    if (!item || !item->WorkerRoutine || (ULONG)type >= MaximumWorkQueue)
        return STATUS_INVALID_PARAMETER;
    worker = WkAvsAlloc(sizeof(*worker));
    if (!worker) return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeSpinLock(&worker->Lock);
    KeInitializeEvent(&worker->Idle, NotificationEvent, TRUE);
    ExInitializeWorkItem(&worker->Work, runCounted, worker);
    worker->Client = item;
    worker->Queue = type;
    *result = (PKSWORKER)worker;
    return STATUS_SUCCESS;
}

ULONG NTAPI KsIncrementCountedWorker(PKSWORKER handle)
{
    AVS_WORKER *worker = (AVS_WORKER *)handle;
    KIRQL old;
    ULONG count = 0;
    BOOLEAN schedule = FALSE;
    if (!worker) return 0;
    KeAcquireSpinLock(&worker->Lock, &old);
    if (!worker->Closing && worker->Count < MAXULONG) {
        count = ++worker->Count;
        if (count == 1) {
            KeResetEvent(&worker->Idle);
            if (worker->Running) worker->Restart = TRUE;
            else schedule = worker->Running = TRUE;
        }
    }
    KeReleaseSpinLock(&worker->Lock, old);
    if (schedule) ExQueueWorkItem(&worker->Work, worker->Queue);
    return count;
}

ULONG NTAPI KsDecrementCountedWorker(PKSWORKER handle)
{
    AVS_WORKER *worker = (AVS_WORKER *)handle;
    ULONG count;
    KIRQL old;
    if (!worker) return 0;
    KeAcquireSpinLock(&worker->Lock, &old);
    if (worker->Count) --worker->Count;
    count = worker->Count;
    if (!count && !worker->Running) KeSetEvent(&worker->Idle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&worker->Lock, old);
    return count;
}

VOID NTAPI KsUnregisterWorker(PKSWORKER handle)
{
    AVS_WORKER *worker = (AVS_WORKER *)handle;
    KIRQL old;
    if (!worker) return;
    KeAcquireSpinLock(&worker->Lock, &old);
    worker->Closing = TRUE;
    KeReleaseSpinLock(&worker->Lock, old);
    KeWaitForSingleObject(&worker->Idle, Executive, KernelMode, FALSE, NULL);
    WkAvsFree(worker);
}
