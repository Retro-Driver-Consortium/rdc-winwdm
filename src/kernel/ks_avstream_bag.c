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
    ULONG Refs;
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
    ref = findItem(owner, item);
    if (ref) {
        if (ref->Shared->Refs == MAXULONG) {
            WkAvsUnlock(&device->BagLock);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        ++ref->Refs;
        ++ref->Shared->Refs;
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
        if (shared && shared->Refs != MAXULONG) {
            ++shared->Refs;
            ref->Shared = shared;
            ref->Refs = 1;
            InsertTailList(&owner->Bag, &ref->Link);
        } else shared = NULL;
    }
    WkAvsUnlock(&device->BagLock);
    if (shared) return STATUS_SUCCESS;
    WkAvsFree(ref);
    return STATUS_INSUFFICIENT_RESOURCES;
}

/* The device's bag mutex protects both lists and the shared count. */
static ULONG detachItem(AVS_ITEM_REF *ref, ULONG count)
{
    AVS_ITEM *shared = ref->Shared;
    ref->Refs -= count;
    shared->Refs -= count;
    if (!ref->Refs) RemoveEntryList(&ref->Link);
    if (!shared->Refs) RemoveEntryList(&shared->Link);
    return shared->Refs;
}

/* XP DDK 5.1.2600.1106 inc/crt/ks.h leaves PFNKSFREE unqualified.
 * ExFreePool pops the argument, while a cdecl callback leaves it on the
 * stack. Both preserve EBP, so it can anchor the thunk's stack frame. */
#if defined(_MSC_VER) && defined(_M_IX86)
static __declspec(naked) VOID __cdecl freeBagItem(PFNKSFREE routine, PVOID item)
{
    (void)routine;
    (void)item;
    __asm {
        push ebp
        mov ebp, esp
        push dword ptr [ebp + 12]
        call dword ptr [ebp + 8]
        mov esp, ebp
        pop ebp
        ret
    }
}
#elif defined(__GNUC__) && defined(__i386__)
static __attribute__((cdecl, naked)) VOID freeBagItem(
    PFNKSFREE routine __attribute__((unused)), PVOID item __attribute__((unused)))
{
    /* Align the stack before the call for GCC's i386 host ABI. */
    __asm__("pushl %ebp\n\t"
            "movl %esp, %ebp\n\t"
            "andl $-16, %esp\n\t"
            "subl $12, %esp\n\t"
            "pushl 12(%ebp)\n\t"
            "call *8(%ebp)\n\t"
            "movl %ebp, %esp\n\t"
            "popl %ebp\n\t"
            "ret");
}
#else
static VOID freeBagItem(PFNKSFREE routine, PVOID item)
{
    routine(item);
}
#endif

static VOID releaseItem(AVS_ITEM_REF *ref, ULONG left, BOOLEAN freeItem)
{
    AVS_ITEM *shared = left ? NULL : ref->Shared;
    WkAvsFree(ref);
    /* Only the last remover owns the shared entry after dropping BagLock.
     * The minidriver can call back into the bag APIs. */
    if (shared) {
        if (freeItem) {
            AVS_TRACE(("host: AVStream bag free item %p routine %p\n", shared->Item, (PVOID)shared->Free));
            if (shared->Free) freeBagItem(shared->Free, shared->Item);
            else WkAvsFree(shared->Item);
            AVS_TRACE(("host: AVStream bag free returned entry %p\n", shared));
        }
        WkAvsFree(shared);
    }
}

ULONG NTAPI KsRemoveItemFromObjectBag(KSOBJECT_BAG bag, PVOID item, BOOLEAN freeItem)
{
    AVS_OBJECT *owner = WkAvsObject(bag);
    AVS_ITEM_REF *ref;
    ULONG left = 0;
    BOOLEAN detached = FALSE;
    if (!owner || !item) return 0;
    WkAvsLock(&owner->Device->BagLock);
    ref = findItem(owner, item);
    if (ref) {
        left = detachItem(ref, 1);
        detached = !ref->Refs;
    }
    WkAvsUnlock(&owner->Device->BagLock);
    if (!ref) return 0;
    if (detached) releaseItem(ref, left, freeItem);
    return left + 1;
}

VOID WkAvsDrainBag(AVS_OBJECT *object)
{
    AVS_MUTEX *lock = &object->Device->BagLock;
    AVS_TRACE(("host: AVStream drain bag %p lock %p\n", object, lock));
    for (;;) {
        AVS_ITEM_REF *ref;
        ULONG left;
        WkAvsLock(lock);
        if (IsListEmpty(&object->Bag)) {
            WkAvsUnlock(lock);
            AVS_TRACE(("host: AVStream drain bag returned %p\n", object));
            return;
        }
        ref = CONTAINING_RECORD(object->Bag.Flink, AVS_ITEM_REF, Link);
        left = detachItem(ref, ref->Refs);
        AVS_TRACE(("host: AVStream bag %p detached item %p routine %p refs %u\n",
                   object, ref->Shared->Item, (PVOID)ref->Shared->Free, left));
        WkAvsUnlock(lock);
        releaseItem(ref, left, TRUE);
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
    /* The last worker or decrement can still be releasing this lock. */
    KeAcquireSpinLock(&worker->Lock, &old);
    KeReleaseSpinLock(&worker->Lock, old);
    WkAvsFree(worker);
}
