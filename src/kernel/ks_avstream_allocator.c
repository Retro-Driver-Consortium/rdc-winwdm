/* System-memory framing and allocator objects (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

#define AVS_FRAME_MAX 0x1000000UL
#define AVS_ALLOC_BYTES 0x2000000UL
#define AVS_ALLOC_FRAMES 64
#define AVS_FRAMING_ITEMS 16

static const GUID anyMemory = { 0 };
static const GUID systemMemory = { STATIC_KSMEMORY_TYPE_SYSTEM };
static const GUID nonpagedMemory = { STATIC_KSMEMORY_TYPE_KERNEL_NONPAGED };
static const GUID standardInterface = { STATIC_KSINTERFACESETID_Standard };
static const GUID standardMedium = { STATIC_KSMEDIUMSETID_Standard };
static const GUID allocatorSet = { STATIC_KSMETHODSETID_StreamAllocator };

struct AVS_ALLOCATION {
    LIST_ENTRY Link;
    AVS_OBJECT *Owner;
    PVOID Raw;
    PVOID Frame;
    ULONG Users;
};

/* Allocation use is admitted under the filter control mutex, as are
 * allocator methods and the deferred close of an allocator file. */
NTSTATUS WkAvsHoldAllocation(AVS_OBJECT *pin, PVOID address, ULONG bytes, AVS_ALLOCATION **held)
{
    PLIST_ENTRY link;
    ULONG_PTR start = (ULONG_PTR)address;
    for (link = pin->Children.Flink; link != &pin->Children; link = link->Flink) {
        AVS_OBJECT *object = CONTAINING_RECORD(link, AVS_OBJECT, Link);
        PLIST_ENTRY frame;
        if (object->Type != AvsAllocator) continue;
        for (frame = object->AllocatorFrames.Flink; frame != &object->AllocatorFrames; frame = frame->Flink) {
            AVS_ALLOCATION *item = CONTAINING_RECORD(frame, AVS_ALLOCATION, Link);
            ULONG_PTR base = (ULONG_PTR)item->Frame, end = base + object->AllocatorFraming.FrameSize;
            if (start >= end || (start < base && bytes <= base - start)) continue;
            if (start < base || bytes > end - start || object->Cleaning) return STATUS_INVALID_USER_BUFFER;
            if (!object->Active++) KeResetEvent(&object->Idle);
            ++item->Users;
            *held = item;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_SUCCESS;
}

VOID WkAvsDropAllocation(AVS_ALLOCATION *item)
{
    AVS_OBJECT *object = item->Owner, *filter = object->Filter;
    AVS_TRACE(("host: AVStream drop allocation %p allocator %p frame %p\n", item, object, item->Frame));
    WkAvsLockControl(&filter->Control);
    --item->Users;
    if (!--object->Active) {
        KeSetEvent(&object->Idle, IO_NO_INCREMENT, FALSE);
        WkAvsScheduleClose(object);
    }
    WkAvsUnlockControl(&filter->Control);
    AVS_TRACE(("host: AVStream drop allocation returned\n"));
}

static BOOLEAN validRange(const KS_FRAMING_RANGE *range)
{
    return range->MinFrameSize <= range->MaxFrameSize;
}

static BOOLEAN matchesRange(const KS_FRAMING_RANGE *range, ULONG size)
{
    return size >= range->MinFrameSize && size <= range->MaxFrameSize &&
           (!range->Stepping || !((size - range->MinFrameSize) % range->Stepping));
}

static BOOLEAN validAlignment(ULONG mask)
{
    return mask < PAGE_SIZE && !(mask & (mask + 1));
}

static BOOLEAN supportedItem(const KS_FRAMING_ITEM *item)
{
    return (WkAvsGuid(&item->MemoryType, &anyMemory) ||
            WkAvsGuid(&item->MemoryType, &systemMemory) ||
            WkAvsGuid(&item->MemoryType, &nonpagedMemory)) &&
           WkAvsGuid(&item->BusType, &anyMemory) &&
           !(item->Flags & (KSALLOCATOR_REQUIREMENTF_MUST_ALLOCATE | KSALLOCATOR_FLAG_DEVICE_SPECIFIC)) &&
           item->PhysicalRange.MinFrameSize <= AVS_FRAME_MAX &&
           item->FramingRange.Range.MinFrameSize <= AVS_FRAME_MAX;
}

static NTSTATUS framing(const KSALLOCATOR_FRAMING_EX *fr, PULONG bytes)
{
    ULONG i;
    BOOLEAN supported = FALSE;
    *bytes = 0;
    if (!fr) return STATUS_SUCCESS;
    if (!fr->CountItems || fr->CountItems > AVS_FRAMING_ITEMS) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < fr->CountItems; ++i) {
        const KS_FRAMING_ITEM *item = &fr->FramingItem[i];
        if (!item->Frames || !validAlignment(item->FileAlignment) ||
            !validRange(&item->PhysicalRange) || !validRange(&item->FramingRange.Range))
            return STATUS_INVALID_PARAMETER;
        if (supportedItem(item)) supported = TRUE;
    }
    if (!supported) return STATUS_NOT_SUPPORTED;
    *bytes = FIELD_OFFSET(KSALLOCATOR_FRAMING_EX, FramingItem) + fr->CountItems * sizeof(KS_FRAMING_ITEM);
    return STATUS_SUCCESS;
}

NTSTATUS WkAvsPrepareStreaming(AVS_OBJECT *pin, KPROCESSOR_MODE mode)
{
    PKSPIN p = &pin->Public.Pin;
    const KSPIN_DESCRIPTOR_EX *d = p->Descriptor;
    const KSALLOCATOR_DISPATCH *a = d->Dispatch ? d->Dispatch->Allocator : NULL;
    const KSCLOCK_DISPATCH *c = d->Dispatch ? d->Dispatch->Clock : NULL;
    ULONG bytes, flags = d->Flags;
    NTSTATUS status;
    if ((flags & KSPIN_FLAG_DENY_USERMODE_ACCESS) && mode != KernelMode) return STATUS_ACCESS_DENIED;
    status = framing(d->AllocatorFraming, &bytes);
    if (NT_SUCCESS(status) &&
        ((flags & (KSPIN_FLAG_GENERATE_MAPPINGS | KSPIN_FLAG_SPLITTER)) ||
         (a && (!a->InitializeAllocator || !a->DeleteAllocator || !a->Allocate || !a->Free)) ||
         (c && (!!c->SetTimer != !!c->CancelTimer)) ||
         (!(flags & KSPIN_FLAG_USE_STANDARD_TRANSPORT) &&
          !(flags & KSPIN_FLAG_DO_NOT_USE_STANDARD_TRANSPORT) &&
          p->Communication != KSPIN_COMMUNICATION_NONE && p->Communication != KSPIN_COMMUNICATION_BRIDGE &&
          (!WkAvsGuid(&p->ConnectionInterface.Set, &standardInterface) ||
           p->ConnectionInterface.Id != KSINTERFACE_STANDARD_STREAMING ||
           !WkAvsGuid(&p->ConnectionMedium.Set, &standardMedium)))))
        status = STATUS_NOT_SUPPORTED;
    if (!NT_SUCCESS(status))
        DbgPrint("KS: AVStream pin %lu streaming requirements rejected (%08lx)\n", p->Id, (ULONG)status);
    return status;
}

static BOOLEAN matchesItem(const KS_FRAMING_ITEM *item, ULONG size)
{
    const KS_FRAMING_RANGE *range = &item->FramingRange.Range;
    return supportedItem(item) && matchesRange(&item->PhysicalRange, size) &&
           ((!range->MinFrameSize && !range->MaxFrameSize) || matchesRange(range, size));
}

NTSTATUS WkAvsFrameLimits(AVS_OBJECT *pin, ULONG size, PVOID address, PULONG limit)
{
    const KSALLOCATOR_FRAMING_EX *fr = pin->Public.Pin.Descriptor->AllocatorFraming;
    ULONG i, bytes, frames = 0;
    NTSTATUS status;
    *limit = AVS_ALLOC_FRAMES;
    if (size > AVS_FRAME_MAX) return STATUS_INVALID_BUFFER_SIZE;
    if (!fr) return STATUS_SUCCESS;
    status = framing(fr, &bytes);
    if (!NT_SUCCESS(status)) return status;
    for (i = 0; i < fr->CountItems; ++i) {
        const KS_FRAMING_ITEM *item = &fr->FramingItem[i];
        if (item->Frames <= frames) continue;
        if (!size ? supportedItem(item) :
            matchesItem(item, size) && !((ULONG_PTR)address & item->FileAlignment))
            frames = item->Frames;
    }
    if (!frames) return STATUS_INVALID_BUFFER_SIZE;
    if (frames < *limit) *limit = frames;
    return STATUS_SUCCESS;
}

NTSTATUS WkAvsGetFraming(AVS_REQUEST *request)
{
    const KSALLOCATOR_FRAMING_EX *fr = request->Object->Public.Pin.Descriptor->AllocatorFraming;
    ULONG bytes;
    NTSTATUS status = framing(fr, &bytes);
    if (!NT_SUCCESS(status)) return status;
    if (!bytes) return STATUS_NOT_SUPPORTED;
    return WkAvsCopyResult(request->Inner, request->Output, fr, bytes);
}

NTSTATUS WkAvsInitializeAllocator(AVS_OBJECT *object, const KSALLOCATOR_FRAMING *framing,
                                   KPROCESSOR_MODE mode)
{
    AVS_OBJECT *pin = object->Parent;
    const KSPIN_DISPATCH *dispatch = pin->Public.Pin.Descriptor->Dispatch;
    const KSALLOCATOR_DISPATCH *custom = dispatch ? dispatch->Allocator : NULL;
    NTSTATUS status;
    ULONG limit;
    if (mode != KernelMode) return STATUS_ACCESS_DENIED;
    if (framing->PoolType != NonPagedPool || framing->Reserved ||
        (framing->OptionsFlags & ~KSALLOCATOR_OPTIONF_VALID))
        return STATUS_NOT_SUPPORTED;
    if (!framing->FrameSize || !framing->Frames || !validAlignment(framing->FileAlignment) ||
        framing->FrameSize > AVS_FRAME_MAX || framing->Frames > AVS_ALLOC_FRAMES ||
        framing->Frames > AVS_ALLOC_BYTES / (framing->FrameSize + framing->FileAlignment))
        return STATUS_INVALID_BUFFER_SIZE;
    status = WkAvsFrameLimits(pin, framing->FrameSize, NULL, &limit);
    if (!NT_SUCCESS(status)) return status;
    if (framing->Frames > limit) return STATUS_INVALID_BUFFER_SIZE;
    if (pin->Public.Pin.Descriptor->AllocatorFraming) {
        const KSALLOCATOR_FRAMING_EX *fr = pin->Public.Pin.Descriptor->AllocatorFraming;
        ULONG i;
        for (i = 0; i < fr->CountItems; ++i)
            if (matchesItem(&fr->FramingItem[i], framing->FrameSize) &&
                framing->FileAlignment >= fr->FramingItem[i].FileAlignment &&
                framing->Frames <= fr->FramingItem[i].Frames) break;
        if (i == fr->CountItems) return STATUS_INVALID_BUFFER_SIZE;
    }
    object->AllocatorFraming = *framing;
    if (custom) {
        KSALLOCATOR_FRAMING input = *framing;
        status = custom->InitializeAllocator(&pin->Public.Pin, &input, &object->AllocatorContext);
        if (status == STATUS_PENDING) return STATUS_INVALID_DEVICE_STATE;
        if (!NT_SUCCESS(status)) return status;
        object->AllocatorDispatch = custom;
    }
    return STATUS_SUCCESS;
}

static VOID freeFrame(AVS_OBJECT *object, AVS_ALLOCATION *item)
{
    RemoveEntryList(&item->Link);
    --object->AllocatorCount;
    --object->Parent->AllocatorTotal;
    object->Parent->AllocatorBytes -= object->AllocatorFraming.FrameSize + object->AllocatorFraming.FileAlignment;
    if (object->AllocatorDispatch) {
        AVS_TRACE(("host: AVStream allocator Free %p context %p frame %p\n",
                   (PVOID)object->AllocatorDispatch->Free, object->AllocatorContext, item->Raw));
        object->AllocatorDispatch->Free(object->AllocatorContext, item->Raw);
        AVS_TRACE(("host: AVStream allocator Free returned object %p\n", object));
    } else WkAvsFree(item->Raw);
    WkAvsFree(item);
}

VOID WkAvsCloseAllocator(AVS_OBJECT *object)
{
    AVS_TRACE(("host: AVStream close allocator %p parent %p\n", object, object->Parent));
    while (!IsListEmpty(&object->AllocatorFrames))
        freeFrame(object, CONTAINING_RECORD(object->AllocatorFrames.Flink, AVS_ALLOCATION, Link));
    if (object->AllocatorDispatch) {
        AVS_TRACE(("host: AVStream DeleteAllocator %p context %p\n",
                   (PVOID)object->AllocatorDispatch->DeleteAllocator, object->AllocatorContext));
        object->AllocatorDispatch->DeleteAllocator(object->AllocatorContext);
        AVS_TRACE(("host: AVStream DeleteAllocator returned object %p\n", object));
        object->AllocatorDispatch = NULL;
    }
    AVS_TRACE(("host: AVStream close allocator returned %p\n", object));
}

static NTSTATUS allocateFrame(AVS_OBJECT *object, PVOID *result)
{
    AVS_ALLOCATION *item;
    AVS_OBJECT *pin = object->Parent;
    ULONG mask = object->AllocatorFraming.FileAlignment;
    ULONG charge = object->AllocatorFraming.FrameSize + mask;
    if (object->AllocatorCount == object->AllocatorFraming.Frames ||
        pin->AllocatorTotal == AVS_ALLOC_FRAMES || charge > AVS_ALLOC_BYTES - pin->AllocatorBytes)
        return STATUS_INSUFFICIENT_RESOURCES;
    item = WkAvsAlloc(sizeof(*item));
    if (!item) return STATUS_INSUFFICIENT_RESOURCES;
    if (object->AllocatorDispatch) {
        item->Raw = object->AllocatorDispatch->Allocate(object->AllocatorContext);
        if (((ULONG_PTR)item->Raw & mask) ||
            (ULONG_PTR)item->Raw > ~(ULONG_PTR)0 - object->AllocatorFraming.FrameSize) {
            object->AllocatorDispatch->Free(object->AllocatorContext, item->Raw);
            WkAvsFree(item);
            return STATUS_INVALID_USER_BUFFER;
        }
        item->Frame = item->Raw;
    } else {
        item->Raw = WkAvsAlloc(charge);
        item->Frame = (PVOID)(((ULONG_PTR)item->Raw + mask) & ~(ULONG_PTR)mask);
    }
    if (!item->Raw) {
        WkAvsFree(item);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    InsertTailList(&object->AllocatorFrames, &item->Link);
    item->Owner = object;
    ++object->AllocatorCount;
    ++pin->AllocatorTotal;
    pin->AllocatorBytes += charge;
    *result = item->Frame;
    return STATUS_SUCCESS;
}

NTSTATUS WkAvsAllocatorMethod(AVS_REQUEST *request, PKSIDENTIFIER id)
{
    AVS_OBJECT *object = request->Object;
    NTSTATUS status = STATUS_NOT_FOUND;
    PVOID *data = request->Output;
    PLIST_ENTRY link;
    if (!WkAvsGuid(&id->Set, &allocatorSet) || id->Flags != KSMETHOD_TYPE_SEND)
        return STATUS_NOT_FOUND;
    if (request->Outer->RequestorMode != KernelMode) return STATUS_ACCESS_DENIED;
    if (request->OutLength < sizeof(*data)) return STATUS_BUFFER_TOO_SMALL;
    WkAvsLockControl(&object->Filter->Control);
    if (object->Cleaning) status = STATUS_DELETE_PENDING;
    else if (id->Id == KSMETHOD_STREAMALLOCATOR_ALLOC) {
        status = allocateFrame(object, data);
        if (NT_SUCCESS(status)) request->Inner->IoStatus.Information = sizeof(*data);
    } else if (id->Id == KSMETHOD_STREAMALLOCATOR_FREE) {
        for (link = object->AllocatorFrames.Flink; link != &object->AllocatorFrames; link = link->Flink) {
            AVS_ALLOCATION *item = CONTAINING_RECORD(link, AVS_ALLOCATION, Link);
            if (item->Frame == *data) {
                status = item->Users ? STATUS_DEVICE_BUSY : STATUS_SUCCESS;
                if (NT_SUCCESS(status)) freeFrame(object, item);
                break;
            }
        }
    }
    WkAvsUnlockControl(&object->Filter->Control);
    return status;
}
