/* Stream IRPs, frame ownership and stream pointers (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "ks_avstream_trace.h"

#define AVS_STREAM_HEADERS 0x10000UL
#define AVS_STREAM_FRAMES 64
#define AVS_STREAM_BYTES 0x2000000UL

struct AVS_FRAME {
    AVS_STREAM *Stream;
    PKSSTREAM_HEADER Header;
    ULONG HeaderOffset, HeaderSize, Extent, InputBytes;
    ULONG LeadingIn, LeadingOut, TrailingIn, TrailingOut, Refs;
    PVOID CallerData, Data, Map;
    PMDL Mdl;
    AVS_ALLOCATION *Allocation;
    BOOLEAN Passed, Trailed;
    LIST_ENTRY Clones;
};

struct AVS_STREAM {
    LIST_ENTRY Link;
    AVS_REQUEST *Request;
    ULONG Count, Capacity, HeaderBytes, Bytes, Charge, ReservedFrames;
    BOOLEAN Cancelled, Write;
    NTSTATUS Status;
    AVS_FRAME Frames[1];
};

static VOID NTAPI releaseClone(PVOID context)
{
    AVS_POINTER *clone = context;
    AVS_OBJECT *pin = clone->Pin;
    WkAvsFree(clone);
    WkAvsDereference(pin);
}

static VOID selectEdge(AVS_POINTER *pointer, AVS_FRAME *frame);

static VOID forgetEdge(AVS_POINTER *pointer, AVS_STREAM *stream)
{
    if (!pointer->Locked && pointer->Frame && pointer->Frame->Stream == stream)
        selectEdge(pointer, NULL);
}

static VOID disposeClone(AVS_POINTER *clone)
{
    /* The pin's final reference can run bag teardown at PASSIVE_LEVEL. */
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) releaseClone(clone);
    else ExQueueWorkItem(&clone->Release, DelayedWorkQueue);
}

VOID WkAvsInitStreaming(AVS_OBJECT *object)
{
    KeInitializeSpinLock(&object->StreamLock);
    InitializeListHead(&object->StreamQueue);
    object->Leading.Pin = object->Trailing.Pin = object;
    object->Trailing.Trailing = TRUE;
    object->Gate.Count = 1;
    object->StreamDiscontinuity = TRUE;
}

static AVS_FRAME *nextFrame(AVS_OBJECT *pin, AVS_FRAME *after, BOOLEAN trailing, BOOLEAN clone)
{
    PLIST_ENTRY link = &pin->StreamQueue;
    ULONG start = 0;
    if (after) {
        link = &after->Stream->Link;
        start = (ULONG)(after - after->Stream->Frames) + 1;
    } else link = link->Flink;
    for (; link != &pin->StreamQueue; link = link->Flink, start = 0) {
        AVS_STREAM *stream = CONTAINING_RECORD(link, AVS_STREAM, Link);
        ULONG i;
        if (stream->Cancelled) continue;
        for (i = start; i < stream->Count; ++i) {
            AVS_FRAME *frame = &stream->Frames[i];
            if (clone || (trailing ? !frame->Trailed : !frame->Passed)) return frame;
        }
    }
    return NULL;
}

/* Only one worker can return an IRP for a pin at a time. In FIFO mode a
 * retained first IRP also prevents a later ready IRP from being selected. */
VOID WkAvsStreamReady(AVS_OBJECT *pin)
{
    AVS_REQUEST *done = NULL;
    KIRQL old;
    PLIST_ENTRY link;
#ifdef WK_AVS_QEMU_TRACE
    AVS_REQUEST *first = NULL;
    AVS_FRAME *blocked = NULL;
    ULONG blockedIndex = 0;
#endif
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (!pin->StreamCompleting) {
        for (link = pin->StreamQueue.Flink; link != &pin->StreamQueue; link = link->Flink) {
            AVS_STREAM *stream = CONTAINING_RECORD(link, AVS_STREAM, Link);
            ULONG i;
            for (i = 0; i < stream->Count; ++i) {
                AVS_FRAME *frame = &stream->Frames[i];
                if (!frame->Passed || !frame->Trailed || frame->Refs) break;
            }
            if (i == stream->Count) {
                forgetEdge(&pin->Leading, stream);
                forgetEdge(&pin->Trailing, stream);
                RemoveEntryList(link);
                done = stream->Request;
                pin->StreamCompleting = done->StreamCompleting = TRUE;
                done->Inner->IoStatus.Status = stream->Status;
                break;
            }
#ifdef WK_AVS_QEMU_TRACE
            if (!first) {
                first = stream->Request;
                blocked = &stream->Frames[i];
                blockedIndex = i;
            }
#endif
            if (pin->Public.Pin.Descriptor->Flags & KSPIN_FLAG_ENFORCE_FIFO) break;
        }
    }
#ifdef WK_AVS_QEMU_TRACE
    if (done) {
        WkAvsTraceValue("AVStream: stream ready selected request=0x", (ULONG)(ULONG_PTR)done);
        WkAvsTraceValue("AVStream: stream ready selected inner IRP=0x", (ULONG)(ULONG_PTR)done->Inner);
    } else {
        WkAvsTraceValue(pin->StreamCompleting ? "AVStream: stream ready none (completion in flight) pin=0x" :
                        first ? "AVStream: stream ready none (blocked frame) pin=0x" :
                                "AVStream: stream ready none (empty queue) pin=0x", (ULONG)(ULONG_PTR)pin);
        if (first) {
            WkAvsTraceValue("AVStream: stream ready first request=0x", (ULONG)(ULONG_PTR)first);
            WkAvsTraceValue("AVStream: stream ready blocked frame index=0x", blockedIndex);
            WkAvsTraceValue("AVStream: stream ready frame Passed=0x", blocked->Passed);
            WkAvsTraceValue("AVStream: stream ready frame Trailed=0x", blocked->Trailed);
            WkAvsTraceValue("AVStream: stream ready frame Refs=0x", blocked->Refs);
            WkAvsTraceValue("AVStream: stream ready FIFO=0x",
                !!(pin->Public.Pin.Descriptor->Flags & KSPIN_FLAG_ENFORCE_FIFO));
        }
    }
#endif
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (done) {
        AVS_TRACE(("host: AVStream dequeue pin %p request %p inner IRP %p\n", pin, done, done->Inner));
        KsCompletePendingRequest(done->Inner);
    }
}

VOID WkAvsStreamReturned(AVS_OBJECT *pin)
{
    KIRQL old;
    WkAvsTraceValue("AVStream: WkAvsStreamReturned pin=0x", (ULONG)(ULONG_PTR)pin);
    KeAcquireSpinLock(&pin->StreamLock, &old);
    pin->StreamCompleting = FALSE;
    KeReleaseSpinLock(&pin->StreamLock, old);
    WkAvsStreamReady(pin);
}

static VOID cancelStream(AVS_REQUEST *request)
{
    AVS_STREAM *stream = request->Stream;
    AVS_OBJECT *pin = request->Object;
    KIRQL old, callbackIrql;
    ULONG i;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (request->StreamCompleting) {
        KeReleaseSpinLock(&pin->StreamLock, old);
        WkAvsTraceValue("AVStream: cancelStream already completing request=0x", (ULONG)(ULONG_PTR)request);
        return;
    }
    WkAvsTraceValue("AVStream: cancelStream request=0x", (ULONG)(ULONG_PTR)request);
    WkAvsTraceValue("AVStream: cancelStream pin=0x", (ULONG)(ULONG_PTR)pin);
    stream->Cancelled = TRUE;
    stream->Status = STATUS_CANCELLED;
    forgetEdge(&pin->Leading, stream);
    forgetEdge(&pin->Trailing, stream);
    pin->StreamDiscontinuity = TRUE;
    for (i = 0; i < stream->Count; ++i) {
        AVS_FRAME *frame = &stream->Frames[i];
        frame->Passed = frame->Trailed = TRUE;
        for (;;) {
            AVS_POINTER *notify = NULL;
            PLIST_ENTRY link;
            for (link = frame->Clones.Flink; link != &frame->Clones; link = link->Flink) {
                AVS_POINTER *clone = CONTAINING_RECORD(link, AVS_POINTER, Link);
                if (clone->Cancel && !clone->Notified) { notify = clone; break; }
            }
            if (!notify) break;
            notify->Notified = notify->Notifying = TRUE;
            KeReleaseSpinLock(&pin->StreamLock, old);
            AVS_TRACE(("host: AVStream stream cancel callback %p pointer %p\n",
                       (PVOID)notify->Cancel, &notify->Public));
            KeRaiseIrql(DISPATCH_LEVEL, &callbackIrql);
            WkAvsTraceValue("AVStream: cancelStream clone callback request=0x", (ULONG)(ULONG_PTR)request);
            notify->Cancel(&notify->Public);
            WkAvsTraceValue("AVStream: cancelStream clone callback returned request=0x", (ULONG)(ULONG_PTR)request);
            KeLowerIrql(callbackIrql);
            AVS_TRACE(("host: AVStream stream cancel callback returned pointer %p\n", &notify->Public));
            KeAcquireSpinLock(&pin->StreamLock, &old);
            notify->Notifying = FALSE;
            if (notify->Deleted) {
                --frame->Refs;
                KeReleaseSpinLock(&pin->StreamLock, old);
                disposeClone(notify);
                KeAcquireSpinLock(&pin->StreamLock, &old);
            }
        }
    }
    ++pin->StreamProgress;
    KeReleaseSpinLock(&pin->StreamLock, old);
    WkAvsTraceValue("AVStream: cancelStream checking readiness request=0x", (ULONG)(ULONG_PTR)request);
    WkAvsStreamReady(pin);
    WkAvsTraceValue("AVStream: cancelStream readiness returned request=0x", (ULONG)(ULONG_PTR)request);
    if (WkAvsHasFrames(pin)) {
        WkAvsTraceValue("AVStream: cancelStream triggering pin request=0x", (ULONG)(ULONG_PTR)request);
        WkAvsTriggerPin(pin);
    }
}

/* Apply the same cancellation claim used by cleanup, without cancelling
 * unrelated control requests on a STOP or reset. */
VOID WkAvsCancelStream(AVS_OBJECT *pin)
{
    WkAvsCancelRequestsOfType(pin, TRUE);
}

VOID WkAvsFreeStream(AVS_REQUEST *request)
{
    AVS_STREAM *stream = request->Stream;
    AVS_OBJECT *pin = request->Object;
    ULONG i;
    KIRQL old;
    if (!stream) return;
    AVS_TRACE(("host: AVStream free stream %p request %p pin %p\n", stream, request, pin));
    for (i = 0; i < stream->Count; ++i) {
        WkAvsUnmap(stream->Frames[i].Mdl, stream->Frames[i].Map);
        if (stream->Frames[i].Allocation) WkAvsDropAllocation(stream->Frames[i].Allocation);
    }
    WkAvsUnmap(request->OutMdl, request->OutMap);
    request->OutMdl = NULL;
    request->OutMap = NULL;
    if (stream->Charge) {
        KeAcquireSpinLock(&pin->StreamLock, &old);
        pin->StreamBytes -= stream->Charge;
        pin->StreamFrames -= stream->ReservedFrames;
        KeReleaseSpinLock(&pin->StreamLock, old);
    }
    WkAvsFree(stream);
}

static NTSTATUS finishStream(AVS_REQUEST *request, NTSTATUS status)
{
    AVS_STREAM *stream = request->Stream;
    AVS_OBJECT *pin = request->Object;
    AVS_OBJECT *device = pin->Device;
    PFNKSPINIRPCOMPLETION callback;
    KIRQL old;
    ULONG i;
    KeAcquireSpinLock(&device->RemovalLock, &old);
    if (device->Removing || device->Surprise) status = STATUS_DEVICE_REMOVED;
    KeReleaseSpinLock(&device->RemovalLock, old);
    if (!NT_SUCCESS(status)) request->Inner->IoStatus.Information = 0;
    if (NT_SUCCESS(status) && stream->Write) {
        for (i = 0; i < stream->Count; ++i)
            request->Inner->IoStatus.Information += stream->Frames[i].LeadingIn;
    } else if (NT_SUCCESS(status)) {
        for (i = 0; i < stream->Count; ++i) {
            AVS_FRAME *frame = &stream->Frames[i];
            PKSSTREAM_HEADER h = frame->Header;
            if (h->DataUsed > frame->Extent) { status = STATUS_INVALID_BUFFER_SIZE; break; }
        }
        if (NT_SUCCESS(status)) {
            for (i = 0; i < stream->Count; ++i) {
                AVS_FRAME *frame = &stream->Frames[i];
                PKSSTREAM_HEADER h = frame->Header;
                h->Size = frame->HeaderSize;
                h->FrameExtent = frame->Extent;
                h->Data = frame->CallerData;
                WkAvsStampFrame(pin, h);
                RtlCopyMemory((PUCHAR)request->OutAddress + frame->HeaderOffset, h, frame->HeaderSize);
            }
            request->Inner->IoStatus.Information = stream->HeaderBytes;
        }
    }
    request->OutAddress = NULL;
    AVS_TRACE(("host: AVStream finish pin %p IRP %p status %08x bytes %u\n",
               pin, request->Outer, (ULONG)status, (ULONG)request->Inner->IoStatus.Information));
    KeAcquireSpinLock(&pin->StreamLock, &old);
    callback = pin->StreamCompletion;
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (callback && request->StreamCompleting) {
        request->Outer->IoStatus.Status = status;
        request->Outer->IoStatus.Information = request->Inner->IoStatus.Information;
        AVS_TRACE(("host: AVStream completion callback %p pin %p IRP %p\n",
                   (PVOID)callback, &pin->Public.Pin, request->Outer));
        WkAvsTraceValue("AVStream: finishStream completion callback request=0x", (ULONG)(ULONG_PTR)request);
        callback(&pin->Public.Pin, request->Outer);
        WkAvsTraceValue("AVStream: finishStream completion callback returned request=0x", (ULONG)(ULONG_PTR)request);
        AVS_TRACE(("host: AVStream completion callback returned pin %p\n", &pin->Public.Pin));
    }
    WkAvsTraceValue("AVStream: finishStream free stream request=0x", (ULONG)(ULONG_PTR)request);
    WkAvsFreeStream(request);
    request->Stream = NULL;
    WkAvsTraceValue("AVStream: finishStream control rundown request=0x", (ULONG)(ULONG_PTR)request);
    return WkAvsFinishControl(request, status);
}

static NTSTATUS captureFrames(AVS_REQUEST *request, PVOID headerArray, ULONG bytes)
{
    AVS_STREAM *stream = request->Stream;
    AVS_OBJECT *pin = request->Object;
    PIRP irp = request->Outer;
    ULONG offset = 0, storage = 0, limit = AVS_STREAM_FRAMES, i, charge;
    PVOID headers;
    KIRQL old;
    NTSTATUS status;
    charge = bytes + 2 * PAGE_SIZE;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (charge <= AVS_STREAM_BYTES - pin->StreamBytes) {
        pin->StreamBytes += charge;
        stream->Charge = charge;
    }
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (!stream->Charge) return STATUS_INSUFFICIENT_RESOURCES;
    /* Windows 95: a UserMode stream IRP comes only from the gateway's
     * section 3.12 path (record 0029), whose locked ranges WINWDM's
     * MmProbeAndLockPages serves; any other user range fails that probe. */
    status = WkAvsMap(headerArray, bytes, irp->RequestorMode,
                      stream->Write ? IoReadAccess : IoModifyAccess,
                      &request->OutMdl, &request->OutMap, &headers);
    if (!NT_SUCCESS(status)) return status;
    request->Input = WkAvsAlloc(bytes);
    if (!request->Input) return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(request->Input, headers, bytes);
    request->OutAddress = headers;
    stream->HeaderBytes = bytes;
    /* The original array can be unaligned and each header can have a
     * different extension. Keep each private header naturally aligned. */
    while (offset < bytes) {
        KSSTREAM_HEADER h;
        AVS_FRAME *frame;
        ULONG frameLimit;
        if (bytes - offset < sizeof(h) || stream->Count == stream->Capacity)
            return STATUS_INVALID_BUFFER_SIZE;
        RtlCopyMemory(&h, (PUCHAR)request->Input + offset, sizeof(h));
        if (h.Size < sizeof(h) || h.Size < pin->Public.Pin.StreamHeaderSize || h.Size > bytes - offset) {
            WkAvsTraceValue("AVStream: rejected stream header size=0x", h.Size);
            WkAvsTraceValue("AVStream: required stream header size=0x", pin->Public.Pin.StreamHeaderSize);
            AVS_TRACE(("host: AVStream pin %p IRP %p header size %u, pin minimum %u, available %u\n",
                       pin, irp, h.Size, pin->Public.Pin.StreamHeaderSize, bytes - offset));
            return STATUS_INVALID_BUFFER_SIZE;
        }
        if (h.DataUsed > h.FrameExtent || h.FrameExtent > AVS_STREAM_BYTES - stream->Bytes)
            return STATUS_INVALID_BUFFER_SIZE;
        if (h.OptionsFlags & KSSTREAM_HEADER_OPTIONSF_LOOPEDDATA) return STATUS_NOT_SUPPORTED;
        status = WkAvsFrameLimits(pin, h.FrameExtent, h.Data, &frameLimit);
        if (!NT_SUCCESS(status)) return status;
        if (frameLimit < limit) limit = frameLimit;
        frame = &stream->Frames[stream->Count++];
        frame->Stream = stream;
        frame->HeaderOffset = offset;
        frame->HeaderSize = h.Size;
        frame->Extent = h.FrameExtent;
        frame->InputBytes = stream->Write ? h.DataUsed : 0;
        frame->CallerData = h.Data;
        frame->Trailed = !(pin->Public.Pin.Descriptor->Flags & KSPIN_FLAG_DISTINCT_TRAILING_EDGE);
        InitializeListHead(&frame->Clones);
        stream->Bytes += h.FrameExtent;
        offset += h.Size;
        storage += (h.Size + 7) & ~7UL;
    }
    charge = stream->Bytes + stream->Count * 2 * PAGE_SIZE;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (pin->StreamFrames + stream->Count <= limit &&
        charge <= AVS_STREAM_BYTES - pin->StreamBytes) {
        pin->StreamBytes += charge;
        pin->StreamFrames += stream->Count;
        stream->Charge += charge;
        stream->ReservedFrames = stream->Count;
    }
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (!stream->ReservedFrames) return STATUS_INSUFFICIENT_RESOURCES;
    request->Output = WkAvsAlloc(storage);
    if (!request->Output) return STATUS_INSUFFICIENT_RESOURCES;
    offset = 0;
    for (i = 0; i < stream->Count; ++i) {
        AVS_FRAME *frame = &stream->Frames[i];
        ULONG length = stream->Write ? frame->InputBytes : frame->Extent;
        PKSSTREAM_HEADER h = frame->Header = (PKSSTREAM_HEADER)((PUCHAR)request->Output + offset);
        RtlCopyMemory(h, (PUCHAR)request->Input + frame->HeaderOffset, frame->HeaderSize);
        if (length) {
            ULONG_PTR begin = (ULONG_PTR)frame->CallerData;
            ULONG_PTR end = begin + length;
            ULONG_PTR header = (ULONG_PTR)headerArray;
            if (end < begin) return STATUS_INVALID_USER_BUFFER;
            if (!stream->Write && begin < header + bytes && header < end) return STATUS_INVALID_USER_BUFFER;
            if (irp->RequestorMode == KernelMode) {
                status = WkAvsHoldAllocation(pin, frame->CallerData, length, &frame->Allocation);
                if (!NT_SUCCESS(status)) return status;
            }
            status = WkAvsMap(frame->CallerData, length, irp->RequestorMode,
                              stream->Write ? IoReadAccess : IoWriteAccess,
                              &frame->Mdl, &frame->Map, &frame->Data);
            if (!NT_SUCCESS(status)) return status;
        }
        h->Data = frame->Data;
        if (!stream->Write) h->DataUsed = 0;
        offset += (frame->HeaderSize + 7) & ~7UL;
    }
    return STATUS_SUCCESS;
}

NTSTATUS WkAvsStreamIo(AVS_OBJECT *pin, PIRP irp, BOOLEAN write)
{
    AVS_REQUEST *request;
    AVS_STREAM *stream;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    BOOLEAN attempt;
    KIRQL old;
    ULONG bytes, frames;
    PVOID headers;
    const KSPIN_DESCRIPTOR_EX *descriptor;
    irp->IoStatus.Information = 0;
    if (pin->Type != AvsPin ||
        pin->Public.Pin.DataFlow != (write ? KSPIN_DATAFLOW_IN : KSPIN_DATAFLOW_OUT))
        return WkAvsComplete(irp, STATUS_INVALID_DEVICE_REQUEST);
    descriptor = pin->Public.Pin.Descriptor;
    if (!(descriptor->Flags & KSPIN_FLAG_USE_STANDARD_TRANSPORT) &&
        ((descriptor->Flags & KSPIN_FLAG_DO_NOT_USE_STANDARD_TRANSPORT) ||
         pin->Public.Pin.Communication == KSPIN_COMMUNICATION_NONE ||
         pin->Public.Pin.Communication == KSPIN_COMMUNICATION_BRIDGE))
        return WkAvsComplete(irp, STATUS_INVALID_DEVICE_REQUEST);
    bytes = stack->Parameters.DeviceIoControl.OutputBufferLength;
    headers = irp->UserBuffer;
    /* Accept the header array in either METHOD_NEITHER argument, as the
     * existing KS clients and the documented input form both use it. */
    if (!bytes) {
        bytes = stack->Parameters.DeviceIoControl.InputBufferLength;
        headers = stack->Parameters.DeviceIoControl.Type3InputBuffer;
    } else if (stack->Parameters.DeviceIoControl.InputBufferLength)
        return WkAvsComplete(irp, STATUS_INVALID_BUFFER_SIZE);
    if (bytes < sizeof(KSSTREAM_HEADER) || bytes > AVS_STREAM_HEADERS)
        return WkAvsComplete(irp, STATUS_INVALID_BUFFER_SIZE);
    frames = bytes / sizeof(KSSTREAM_HEADER);
    if (frames > AVS_STREAM_FRAMES) frames = AVS_STREAM_FRAMES;
    request = WkAvsNewRequest(pin, irp, NULL);
    if (!request) return WkAvsComplete(irp, STATUS_INSUFFICIENT_RESOURCES);
    stream = request->Stream = WkAvsAlloc(FIELD_OFFSET(AVS_STREAM, Frames) + frames * sizeof(AVS_FRAME));
    if (!stream) return WkAvsReturnRequest(request, STATUS_INSUFFICIENT_RESOURCES);
    stream->Request = request;
    stream->Capacity = frames;
    stream->Write = write;
    WkAvsLockControl(&pin->Filter->Control);
    status = captureFrames(request, headers, bytes);
    WkAvsUnlockControl(&pin->Filter->Control);
    if (!NT_SUCCESS(status)) {
        AVS_TRACE(("host: AVStream capture pin %p IRP %p status %08x header bytes %u\n",
                   pin, irp, (ULONG)status, bytes));
        return WkAvsReturnRequest(request, status);
    }
    WkAvsTraceValue("AVStream: captured stream header bytes=0x", bytes);
    WkAvsTraceValue("AVStream: stream to queue outer IRP=0x", (ULONG)(ULONG_PTR)irp);
    WkAvsTraceValue("AVStream: stream to queue thread=0x", (ULONG)(ULONG_PTR)irp->Tail.Overlay.Thread);
    request->Cancel = cancelStream;
    if (!WkAvsAdmit(request)) return WkAvsReturnRequest(request, STATUS_DELETE_PENDING);
    request->Finish = finishStream;
    if (!WkAvsArmCancel(request)) return WkAvsReturnRequest(request, STATUS_CANCELLED);
    KeAcquireSpinLock(&pin->StreamLock, &old);
    attempt = !nextFrame(pin, NULL, FALSE, FALSE) ||
              (descriptor->Flags & KSPIN_FLAG_INITIATE_PROCESSING_ON_EVERY_ARRIVAL);
    InsertTailList(&pin->StreamQueue, &stream->Link);
    KeReleaseSpinLock(&pin->StreamLock, old);
    AVS_TRACE(("host: AVStream queued pin %p IRP %p frames %u header bytes %u pin minimum %u trigger %u\n",
               pin, irp, stream->Count, bytes, pin->Public.Pin.StreamHeaderSize, (ULONG)attempt));
    WkAvsStreamReady(pin);
    if (attempt) WkAvsTriggerPin(pin);
    return WkAvsReturnRequest(request, STATUS_PENDING);
}

static VOID setOffset(PKSSTREAM_POINTER_OFFSET offset, PUCHAR data, ULONG count, ULONG used)
{
    offset->Data = data ? data + used : NULL;
    offset->Count = count;
    offset->Remaining = count - used;
}

static VOID describe(AVS_POINTER *pointer)
{
    AVS_FRAME *frame = pointer->Frame;
    PKSSTREAM_POINTER pub = &pointer->Public;
    pub->Pin = &pointer->Pin->Public.Pin;
    pub->StreamHeader = frame ? frame->Header : NULL;
    pub->Offset = pub->Pin->DataFlow == KSPIN_DATAFLOW_IN ? &pub->OffsetIn : &pub->OffsetOut;
    setOffset(&pub->OffsetIn, frame && frame->Stream->Write ? frame->Data : NULL,
              frame ? frame->InputBytes : 0, pointer->InUsed);
    setOffset(&pub->OffsetOut, frame && !frame->Stream->Write ? frame->Data : NULL,
              frame && !frame->Stream->Write ? frame->Extent : 0, pointer->OutUsed);
}

static VOID selectEdge(AVS_POINTER *pointer, AVS_FRAME *frame)
{
    pointer->Frame = frame;
    pointer->InUsed = frame ? (pointer->Trailing ? frame->TrailingIn : frame->LeadingIn) : 0;
    pointer->OutUsed = frame ? (pointer->Trailing ? frame->TrailingOut : frame->LeadingOut) : 0;
    describe(pointer);
}

static AVS_POINTER *streamPointer(PKSSTREAM_POINTER pointer)
{
    return pointer ? CONTAINING_RECORD(pointer, AVS_POINTER, Public) : NULL;
}

static PKSSTREAM_POINTER getEdge(PKSPIN publicPin, KSSTREAM_POINTER_STATE state, BOOLEAN trailing)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin);
    AVS_POINTER *pointer;
    KIRQL old;
    BOOLEAN have;
    if (!pin || pin->Type != AvsPin || (trailing && !(publicPin->Descriptor->Flags & KSPIN_FLAG_DISTINCT_TRAILING_EDGE)))
        return NULL;
    pointer = trailing ? &pin->Trailing : &pin->Leading;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (!pointer->Locked) {
        selectEdge(pointer, nextFrame(pin, NULL, trailing, FALSE));
        if (pointer->Frame && state == KSSTREAM_POINTER_STATE_LOCKED) {
            pointer->Locked = TRUE;
            ++pointer->Frame->Refs;
        }
    }
    have = pointer->Frame && !pointer->Frame->Stream->Cancelled;
    KeReleaseSpinLock(&pin->StreamLock, old);
    return have ? &pointer->Public : NULL;
}

PKSSTREAM_POINTER NTAPI KsPinGetLeadingEdgeStreamPointer(PKSPIN pin, KSSTREAM_POINTER_STATE state)
{
    return getEdge(pin, state, FALSE);
}

PKSSTREAM_POINTER NTAPI KsPinGetTrailingEdgeStreamPointer(PKSPIN pin, KSSTREAM_POINTER_STATE state)
{
    return getEdge(pin, state, TRUE);
}

NTSTATUS NTAPI KsStreamPointerLock(PKSSTREAM_POINTER publicPointer)
{
    AVS_POINTER *pointer = streamPointer(publicPointer);
    AVS_OBJECT *pin;
    BOOLEAN locked;
    KIRQL old;
    if (!pointer) return STATUS_INVALID_PARAMETER;
    pin = pointer->Pin;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    locked = pointer->Frame && !pointer->Deleted && !pointer->Frame->Stream->Cancelled;
    if (locked && !pointer->Locked) {
        pointer->Locked = TRUE;
        if (!pointer->Clone) ++pointer->Frame->Refs;
    }
    KeReleaseSpinLock(&pin->StreamLock, old);
    return locked ? STATUS_SUCCESS : STATUS_DEVICE_NOT_READY;
}

static NTSTATUS advance(AVS_POINTER *pointer, ULONG input, ULONG output, BOOLEAN eject,
                        BOOLEAN unlock, BOOLEAN move)
{
    AVS_OBJECT *pin;
    AVS_FRAME *frame, *next;
    KIRQL old;
    NTSTATUS status = STATUS_DEVICE_NOT_READY;
    if (!pointer) return STATUS_INVALID_PARAMETER;
    pin = pointer->Pin;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    frame = pointer->Frame;
    if (!pointer->Locked || !frame || pointer->Deleted) goto done;
    if (frame->Stream->Cancelled) {
        unlock = TRUE;
        eject = FALSE;
    } else if (input > frame->InputBytes - pointer->InUsed ||
        output > (frame->Stream->Write ? 0 : frame->Extent) - pointer->OutUsed) {
        status = STATUS_INVALID_PARAMETER;
        eject = move = FALSE;
    } else {
        status = STATUS_SUCCESS;
        pointer->InUsed += input;
        pointer->OutUsed += output;
        if (output && frame->Header->DataUsed < pointer->OutUsed)
            frame->Header->DataUsed = pointer->OutUsed;
        if (!pointer->Clone) {
            if (pointer->Trailing) {
                frame->TrailingIn = pointer->InUsed;
                frame->TrailingOut = pointer->OutUsed;
            } else {
                frame->LeadingIn = pointer->InUsed;
                frame->LeadingOut = pointer->OutUsed;
                if (input || output) ++pin->StreamProgress;
            }
        }
        describe(pointer);
        /* XP DDK: offset advancement ejects at exhaustion. Eject also
         * permits an early advance, including with zero bytes used. */
        if (move && !pointer->Public.Offset->Remaining) eject = TRUE;
    }
    if (eject && !pointer->Notifying) {
        if (!pointer->Clone) {
            if (pointer->Trailing) frame->Trailed = TRUE;
            else {
                frame->Passed = TRUE;
                ++pin->StreamProgress;
            }
        }
        next = nextFrame(pin, frame, pointer->Trailing, pointer->Clone);
        --frame->Refs;
        if (pointer->Clone) {
            RemoveEntryList(&pointer->Link);
            if (next) {
                InsertTailList(&next->Clones, &pointer->Link);
                ++next->Refs;
            }
        } else if (next && !unlock) ++next->Refs;
        if (pointer->Clone) {
            pointer->Frame = next;
            pointer->InUsed = pointer->OutUsed = 0;
            describe(pointer);
        } else selectEdge(pointer, next);
        pointer->Locked = next && !unlock;
        if (!next && !unlock) status = STATUS_DEVICE_NOT_READY;
    } else if (unlock) {
        pointer->Locked = FALSE;
        if (!pointer->Clone) {
            --frame->Refs;
            if (frame->Stream->Cancelled) selectEdge(pointer, NULL);
        }
    }
done:
    KeReleaseSpinLock(&pin->StreamLock, old);
    WkAvsStreamReady(pin);
    return status;
}

NTSTATUS NTAPI KsStreamPointerAdvanceOffsets(PKSSTREAM_POINTER pointer, ULONG in, ULONG out, BOOLEAN eject)
{
    return advance(streamPointer(pointer), in, out, eject, FALSE, TRUE);
}

VOID NTAPI KsStreamPointerAdvanceOffsetsAndUnlock(PKSSTREAM_POINTER pointer, ULONG in, ULONG out, BOOLEAN eject)
{
    advance(streamPointer(pointer), in, out, eject, TRUE, TRUE);
}

VOID NTAPI KsStreamPointerUnlock(PKSSTREAM_POINTER pointer, BOOLEAN eject)
{
    advance(streamPointer(pointer), 0, 0, eject, TRUE, FALSE);
}

static BOOLEAN referenceClonePin(AVS_OBJECT *pin)
{
    KIRQL old;
    BOOLEAN acquired;
    KeAcquireSpinLock(&pin->RefLock, &old);
    acquired = pin->Refs < 0x7fffffffL;
    if (acquired) ++pin->Refs;
    KeReleaseSpinLock(&pin->RefLock, old);
    return acquired;
}

NTSTATUS NTAPI KsStreamPointerClone(PKSSTREAM_POINTER publicPointer, PFNKSSTREAMPOINTER cancel,
                                   ULONG contextSize, PKSSTREAM_POINTER *result)
{
    AVS_POINTER *pointer = streamPointer(publicPointer), *clone;
    AVS_OBJECT *pin;
    KIRQL old;
    if (!result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    if (!pointer) return STATUS_INVALID_PARAMETER;
    if (contextSize > MAXULONG - sizeof(*clone)) return STATUS_INSUFFICIENT_RESOURCES;
    pin = pointer->Pin;
    clone = WkAvsAlloc(sizeof(*clone) + contextSize);
    if (!clone) return STATUS_INSUFFICIENT_RESOURCES;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (!pointer->Frame || pointer->Frame->Stream->Cancelled || pointer->Deleted) {
        KeReleaseSpinLock(&pin->StreamLock, old);
        WkAvsFree(clone);
        return STATUS_DEVICE_NOT_READY;
    }
    if (!referenceClonePin(pin)) {
        KeReleaseSpinLock(&pin->StreamLock, old);
        WkAvsFree(clone);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    ExInitializeWorkItem(&clone->Release, releaseClone, clone);
    clone->Clone = TRUE;
    clone->Pin = pin;
    clone->Cancel = cancel;
    clone->Locked = pointer->Locked;
    clone->Frame = pointer->Frame;
    clone->InUsed = pointer->InUsed;
    clone->OutUsed = pointer->OutUsed;
    clone->Public.Context = contextSize ? &clone->Public + 1 : NULL;
    describe(clone);
    ++clone->Frame->Refs;
    InsertTailList(&clone->Frame->Clones, &clone->Link);
    *result = &clone->Public;
    KeReleaseSpinLock(&pin->StreamLock, old);
    return STATUS_SUCCESS;
}

VOID NTAPI KsStreamPointerDelete(PKSSTREAM_POINTER publicPointer)
{
    AVS_POINTER *pointer = streamPointer(publicPointer);
    AVS_OBJECT *pin;
    KIRQL old;
    BOOLEAN freePointer;
    if (!pointer || !pointer->Clone) return;
    pin = pointer->Pin;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    if (pointer->Deleted) {
        KeReleaseSpinLock(&pin->StreamLock, old);
        return;
    }
    pointer->Deleted = TRUE;
    freePointer = !pointer->Notifying;
    if (pointer->Frame) {
        RemoveEntryList(&pointer->Link);
        if (freePointer) --pointer->Frame->Refs;
    }
    KeReleaseSpinLock(&pin->StreamLock, old);
    WkAvsStreamReady(pin);
    if (freePointer) disposeClone(pointer);
}

PIRP NTAPI KsStreamPointerGetIrp(PKSSTREAM_POINTER publicPointer, PBOOLEAN first, PBOOLEAN last)
{
    AVS_POINTER *pointer = streamPointer(publicPointer);
    AVS_FRAME *frame;
    KIRQL old;
    PIRP irp = NULL;
    if (first) *first = FALSE;
    if (last) *last = FALSE;
    if (!pointer) return NULL;
    KeAcquireSpinLock(&pointer->Pin->StreamLock, &old);
    frame = pointer->Locked && !pointer->Deleted ? pointer->Frame : NULL;
    if (frame) {
        if (first) *first = frame == frame->Stream->Frames;
        if (last) *last = frame == frame->Stream->Frames + frame->Stream->Count - 1;
        irp = frame->Stream->Request->Outer;
    }
    KeReleaseSpinLock(&pointer->Pin->StreamLock, old);
    return irp;
}

NTSTATUS NTAPI KsStreamPointerSetStatusCode(PKSSTREAM_POINTER publicPointer, NTSTATUS status)
{
    AVS_POINTER *pointer = streamPointer(publicPointer);
    AVS_FRAME *frame;
    KIRQL old;
    if (!pointer || status == STATUS_PENDING) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&pointer->Pin->StreamLock, &old);
    frame = pointer->Deleted ? NULL : pointer->Frame;
    if (frame && frame->Stream->Cancelled) frame = NULL;
    if (frame) frame->Stream->Status = status;
    KeReleaseSpinLock(&pointer->Pin->StreamLock, old);
    return frame ? STATUS_SUCCESS : STATUS_DEVICE_NOT_READY;
}

BOOLEAN WkAvsHasFrames(AVS_OBJECT *pin)
{
    KIRQL old;
    BOOLEAN have;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    have = nextFrame(pin, NULL, FALSE, FALSE) != NULL;
    KeReleaseSpinLock(&pin->StreamLock, old);
    return have;
}

NTSTATUS NTAPI KsPinGetAvailableByteCount(PKSPIN publicPin, PLONG input, PLONG output)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin);
    AVS_FRAME *f;
    LONG in = 0, out = 0;
    KIRQL old;
    if (!pin || pin->Type != AvsPin) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    for (f = nextFrame(pin, NULL, FALSE, FALSE); f; f = nextFrame(pin, f, FALSE, FALSE)) {
        if (f->Stream->Write) in += f->InputBytes - f->LeadingIn;
        else out += f->Extent - f->LeadingOut;
    }
    KeReleaseSpinLock(&pin->StreamLock, old);
    if (input) *input = in;
    if (output) *output = out;
    return STATUS_SUCCESS;
}

VOID NTAPI KsPinRegisterIrpCompletionCallback(PKSPIN publicPin, PFNKSPINIRPCOMPLETION callback)
{
    AVS_OBJECT *pin = WkAvsObject(publicPin);
    KIRQL old;
    if (!pin || pin->Type != AvsPin) return;
    KeAcquireSpinLock(&pin->StreamLock, &old);
    pin->StreamCompletion = callback;
    KeReleaseSpinLock(&pin->StreamLock, old);
}
