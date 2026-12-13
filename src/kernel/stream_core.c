/* The stream class's core: queues, synchronization, notifications, cancels,
 * time-outs, timers and priority routines (design record 0033, sections 3.4,
 * 3.5 and 3.7; stream_core.h). Written new for this project from the stream
 * class's documentation; no code of another project.
 *
 * The lock. Every change of the class's state is made under the device's
 * spin lock. A minidriver routine the class calls at DISPATCH_LEVEL on its
 * own (a request routine with the class's synchronization on, a cancel, a
 * time-out, a timer, a High or LowToHigh routine) is called with the lock
 * held and the device marked in a call by this thread, so that a
 * notification the routine makes finds the lock already held and only
 * records what it says; the class acts on it when the routine returns. The
 * requests the minidriver gives back are completed with the lock released,
 * before the next SRB is given, so that a completion that sends more never
 * runs inside the minidriver. With class synchronization off, request,
 * cancel, time-out and timer routines run with the lock released (record
 * 0033, section 3.7). A request stays counted while such a call is in
 * progress (Busy). High and LowToHigh priority routines always synchronize,
 * with the adapter interrupt if connected (section 11).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_HOST_TEST
#include "wks_types.h"
#else
#include <ntddk.h>
#endif
#include "stream_core.h"

#ifndef STATUS_CANCELLED
#define STATUS_CANCELLED ((NTSTATUS)0xC0000120L)
#endif
#ifndef STATUS_DEVICE_NOT_READY
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xC00000A3L)
#endif

/* ------------------------------------------------------------- lists */

static VOID listInit(WKS_LINK *head) { head->Next = head->Prev = head; }
static BOOLEAN listEmpty(const WKS_LINK *head) { return head->Next == head; }
static VOID listRemove(WKS_LINK *l)
{
    l->Prev->Next = l->Next;
    l->Next->Prev = l->Prev;
    l->Next = l->Prev = l;
}
static VOID listTail(WKS_LINK *head, WKS_LINK *l)
{
    l->Prev = head->Prev;
    l->Next = head;
    head->Prev->Next = l;
    head->Prev = l;
}

#define REQ_OF(l) ((WKS_REQ *)((PUCHAR)(l) - (ULONG_PTR)&((WKS_REQ *)0)->Link))
#define STREAM_OF(l) ((WKS_STREAM *)((PUCHAR)(l) - (ULONG_PTR)&((WKS_STREAM *)0)->Link))

/* ------------------------------------------------------------- the lock */

typedef struct {
    WKS_DEVICE *Dev;
    BOOLEAN Took;
    UCHAR Old;
} HOLD;

static BOOLEAN nested(WKS_DEVICE *d)
{
    return d->InCall && d->CallOwner == d->Plat->Owner();
}

static VOID enter(WKS_DEVICE *d, HOLD *h)
{
    h->Dev = d;
    h->Took = FALSE;
    h->Old = 0;
    if (nested(d)) return;          /* inside a routine the class called: the lock is held */
    d->Plat->Ref(d->PlatContext);
    d->Plat->Lock(d->PlatContext, &h->Old);
    h->Took = TRUE;
}

static VOID callContextWith(WKS_DEVICE *d, WKS_CONTEXT_ROUTINE routine, PVOID context,
                            VOID (*invoke)(WKS_DEVICE *, WKS_CONTEXT_ROUTINE, PVOID))
{
    PVOID was = d->CallOwner;
    BOOLEAN in = d->InCall;
    d->InCall = TRUE;
    d->CallOwner = d->Plat->Owner();
    if (invoke) invoke(d, routine, context);
    else routine(context);
    d->InCall = in;
    d->CallOwner = was;
}

static VOID callContext(WKS_DEVICE *d, WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    callContextWith(d, routine, context, d->Invoke);
}

typedef struct WKS_SRB_CALL {
    WKS_SRB_ROUTINE Routine;
    WKS_SRB *Srb;
} WKS_SRB_CALL;

static VOID WKS_STREAMAPI invokeSrb(PVOID context)
{
    WKS_SRB_CALL *call = context;
    call->Routine(call->Srb);
}

static VOID callSrb(WKS_DEVICE *d, WKS_SRB_ROUTINE routine, WKS_SRB *srb)
{
    WKS_SRB_CALL call;
    call.Routine = routine;
    call.Srb = srb;
    callContext(d, invokeSrb, &call);
}

static VOID afterBusy(HOLD *h, WKS_REQ *r);

/* A routine of the minidriver with an SRB, called as the class's
 * synchronization says: with the lock held when it is on; with it released,
 * at DISPATCH_LEVEL, the request kept, when it is off. The lock is held on
 * return either way. */
static VOID callSrbAs(HOLD *h, WKS_SRB_ROUTINE routine, WKS_REQ *r)
{
    WKS_DEVICE *d = h->Dev;
    UCHAR irql;
    if (d->Sync || !h->Took) { callSrb(d, routine, &r->Srb); return; }
    ++r->Busy;
    d->Plat->Unlock(d->PlatContext, h->Old);
    d->Plat->Raise(&irql);
    routine(&r->Srb);
    d->Plat->Lower(irql);
    d->Plat->Lock(d->PlatContext, &h->Old);
    if (!--r->Busy) afterBusy(h, r);
}

static VOID callContextAs(HOLD *h, WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    WKS_DEVICE *d = h->Dev;
    UCHAR irql;
    if (d->Sync || !h->Took) { callContext(d, routine, context); return; }
    d->Plat->Unlock(d->PlatContext, h->Old);
    d->Plat->Raise(&irql);
    routine(context);
    d->Plat->Lower(irql);
    d->Plat->Lock(d->PlatContext, &h->Old);
}

static VOID logOnce(WKS_DEVICE *d, ULONG bit, const char *text)
{
    if (d->LoggedEvents & bit) return;
    d->LoggedEvents |= bit;
    if (d->Plat->Log) d->Plat->Log(d->PlatContext, text);
}

static WKS_QUEUE *queueOf(WKS_REQ *r)
{
    if (r->Queue == WKS_Q_DEVICE) return &r->Device->Queue;
    return r->Queue == WKS_Q_DATA ? &r->Stream->Data : &r->Stream->Control;
}

static WKS_SRB_ROUTINE routineOf(WKS_REQ *r)
{
    if (r->Queue == WKS_Q_DEVICE) return r->Device->Init->HwReceivePacket;
    return r->Queue == WKS_Q_DATA ? r->Stream->Object.ReceiveDataPacket : r->Stream->Object.ReceiveControlPacket;
}

/* Under the lock: handed back for its completion, and no longer counted as
 * the stream's, so that a close waiting for the stream's requests goes on
 * only once no routine of the minidriver is still running with it. */
static VOID handBack(WKS_REQ *r)
{
    if (r->Stream && r->Stream->Requests) --r->Stream->Requests;
    listTail(&r->Device->Done, &r->Link);
}

/* Under the lock: the request is the class's again, to be completed. */
static VOID markDone(WKS_REQ *r)
{
    if (r->State == WKS_ST_QUEUED || r->State == WKS_ST_HELD) listRemove(&r->Link);
    r->State = WKS_ST_DONE;
    /* A call with it is in progress (a request routine, a cancel or a
     * time-out with the class's synchronization off): handed back, and
     * counted out of its stream, when the call returns. */
    if (r->Busy) { r->DonePending = TRUE; return; }
    handBack(r);
}

/* Under the lock, the last call with the request returned: a cancel that
 * came meanwhile is given to the minidriver now, and a hand-back that came
 * meanwhile is completed. */
static VOID afterBusy(HOLD *h, WKS_REQ *r)
{
    WKS_SRB_ROUTINE cancel = r->Device->Init->HwCancelPacket;
    if (r->CancelDeferred && r->State == WKS_ST_HELD && !r->CancelAsked && cancel) {
        r->CancelDeferred = FALSE;
        r->CancelAsked = TRUE;
        callSrbAs(h, cancel, r);
        return;                     /* callSrbAs came back through here */
    }
    r->CancelDeferred = FALSE;
    if (r->DonePending) {
        r->DonePending = FALSE;
        handBack(r);
    }
}

static VOID hold(WKS_REQ *r)
{
    r->State = WKS_ST_HELD;
    r->Srb.TimeoutOriginal = r->Srb.TimeoutCounter = WKS_TIMEOUT_SECONDS;
    r->TickGeneration = r->Device->TickGeneration;
    listTail(&r->Device->Held, &r->Link);
}

/* Under the lock, synchronization on: the next SRB of a ready queue given to
 * the minidriver. FALSE when there is none. */
static BOOLEAN deliverOne(WKS_DEVICE *d)
{
    WKS_QUEUE *q = NULL;
    WKS_LINK *l;
    WKS_REQ *r;
    if (d->Queue.Ready && !listEmpty(&d->Queue.Waiting)) q = &d->Queue;
    for (l = d->Streams.Next; !q && l != &d->Streams; l = l->Next) {
        WKS_STREAM *s = STREAM_OF(l);
        if (s->Control.Ready && !listEmpty(&s->Control.Waiting)) q = &s->Control;
        else if (s->Data.Ready && !listEmpty(&s->Data.Waiting)) q = &s->Data;
    }
    if (!q) return FALSE;
    r = REQ_OF(q->Waiting.Next);
    listRemove(&r->Link);
    q->Ready = FALSE;
    hold(r);
    callSrb(d, routineOf(r), &r->Srb);
    return TRUE;
}

static VOID leave(HOLD *h)
{
    WKS_DEVICE *d = h->Dev;
    if (!h->Took) return;           /* the outer call acts on it when it returns */
    for (;;) {
        if (!listEmpty(&d->Done)) {
            WKS_LINK done;
            listInit(&done);
            /* The whole list moved, then completed with the lock released. */
            done.Next = d->Done.Next;
            done.Prev = d->Done.Prev;
            done.Next->Prev = &done;
            done.Prev->Next = &done;
            listInit(&d->Done);
            d->Plat->Unlock(d->PlatContext, h->Old);
            while (!listEmpty(&done)) {
                WKS_REQ *r = REQ_OF(done.Next);
                listRemove(&r->Link);
                r->Magic = 0;
                if (r->Done) r->Done(r);
            }
            d->Plat->Lock(d->PlatContext, &h->Old);
            continue;
        }
        if (d->Sync && deliverOne(d)) continue;
        break;
    }
    d->Plat->Unlock(d->PlatContext, h->Old);
    d->Plat->Unref(d->PlatContext);
}

/* The interrupt DPC applies notifications under the queue lock, but only
 * unwinds completions and resumes delivery once the batch has been read. */
VOID WksRunSerialized(WKS_DEVICE *d, WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    HOLD h;
    enter(d, &h);
    callContextWith(d, routine, context, NULL);
    leave(&h);
}

/* ------------------------------------------------------------- set-up */

static VOID cbInit(WKS_CB *cb, WKS_DEVICE *d)
{
    cb->Device = d;
    cb->TimerRoutine = NULL;
    cb->TimerContext = NULL;
    cb->TimerGeneration = 0;
    cb->TimerSet = FALSE;
    listInit(&cb->Priorities);
    cb->InlinePriority[0].Routine = NULL;
    cb->InlinePriority[1].Routine = NULL;
    cb->PriorityScheduled = FALSE;
    cb->PriorityDraining = FALSE;
    cb->Running = 0;
    cb->Outstanding = 0;
}

VOID WksDeviceInit(WKS_DEVICE *dev, const WKS_PLAT *plat, PVOID platContext, const WKS_INIT_DATA *init, PVOID hwDeviceExtension)
{
    dev->Magic = WKS_DEVICE_MAGIC;
    dev->Plat = plat;
    dev->PlatContext = platContext;
    dev->Init = init;
    dev->Sync = !init->TurnOffSynchronization;
    dev->Invoke = NULL;
    dev->InvokePriority = NULL;
    dev->AllocatePriority = NULL;
    dev->FreePriority = NULL;
    dev->BeforeInitialize = NULL;
    dev->HwDeviceExtension = hwDeviceExtension;
    listInit(&dev->Queue.Waiting);
    dev->Queue.Ready = TRUE;
    listInit(&dev->Held);
    listInit(&dev->Done);
    listInit(&dev->Streams);
    cbInit(&dev->Cb, dev);
    dev->InCall = FALSE;
    dev->CallOwner = NULL;
    dev->TickGeneration = 0;
    dev->LoggedEvents = 0;
}

VOID WksStreamInit(WKS_DEVICE *dev, WKS_STREAM *stream)
{
    HOLD h;
    stream->Magic = WKS_STREAM_MAGIC;
    stream->Device = dev;
    listInit(&stream->Control.Waiting);
    listInit(&stream->Data.Waiting);
    stream->Control.Ready = stream->Data.Ready = TRUE;
    cbInit(&stream->Cb, dev);
    stream->Requests = 0;
    enter(dev, &h);
    listTail(&dev->Streams, &stream->Link);
    leave(&h);
}

VOID WksStreamRemove(WKS_STREAM *stream)
{
    HOLD h;
    enter(stream->Device, &h);
    listRemove(&stream->Link);
    stream->Magic = 0;
    leave(&h);
}

VOID WksReqInit(WKS_REQ *req, WKS_DEVICE *dev, WKS_STREAM *stream, UCHAR queue, ULONG command, WKS_DONE done, PVOID context)
{
    req->Magic = WKS_REQ_MAGIC;
    req->Device = dev;
    req->Stream = stream;
    req->Queue = queue;
    req->State = WKS_ST_NEW;
    req->CancelAsked = FALSE;
    req->TimedOut = FALSE;
    req->CancelPending = FALSE;
    req->CancelDeferred = FALSE;
    req->DonePending = FALSE;
    req->Busy = 0;
    req->TickGeneration = 0;
    req->Done = done;
    req->Context = context;
    listInit(&req->Link);
    req->Srb.SizeOfThisPacket = sizeof(WKS_SRB);
    req->Srb.Command = command;
    req->Srb.Status = (NTSTATUS)0x00000103L;    /* STATUS_PENDING */
    req->Srb.StreamObject = stream ? &stream->Object : NULL;
    req->Srb.HwDeviceExtension = dev->HwDeviceExtension;
    req->Srb.Flags = queue == WKS_Q_DEVICE ? 0 :
        queue == WKS_Q_DATA ? WKS_SRB_HW_FLAGS_STREAM_REQUEST | WKS_SRB_HW_FLAGS_DATA_TRANSFER : WKS_SRB_HW_FLAGS_STREAM_REQUEST;
}

/* ------------------------------------------------------------- requests */

VOID WksSubmit(WKS_REQ *req)
{
    WKS_DEVICE *d = req->Device;
    WKS_SRB_ROUTINE routine;
    HOLD h;
    enter(d, &h);
    if (req->CancelPending) {
        /* Cancelled before it was sent: answered, the minidriver never sees it. */
        req->Srb.Status = STATUS_CANCELLED;
        req->State = WKS_ST_DONE;
        listTail(&d->Done, &req->Link);
        leave(&h);
        return;
    }
    if (req->Stream) ++req->Stream->Requests;
    if (d->Sync) {
        req->State = WKS_ST_QUEUED;
        listTail(&queueOf(req)->Waiting, &req->Link);
        leave(&h);
        return;
    }
    /* Without the class's synchronization: at once, in the sender's thread,
     * the request and the device kept until the routine has returned. */
    hold(req);
    ++req->Busy;
    routine = routineOf(req);
    d->Plat->Ref(d->PlatContext);
    leave(&h);
    if (req->Srb.Command == WKS_SRB_INITIALIZE_DEVICE && d->BeforeInitialize)
        d->BeforeInitialize(d);
    routine(&req->Srb);
    enter(d, &h);
    if (!--req->Busy) afterBusy(&h, req);
    leave(&h);
    d->Plat->Unref(d->PlatContext);
}

WKS_REQ *WksReqFromSrb(WKS_SRB *srb)
{
    WKS_REQ *r = (WKS_REQ *)srb;
    if (!srb || r->Magic != WKS_REQ_MAGIC) return NULL;
    return r;
}

WKS_STREAM *WksStreamFromObject(WKS_STREAM_OBJECT *object)
{
    WKS_STREAM *s = (WKS_STREAM *)object;
    if (!object || s->Magic != WKS_STREAM_MAGIC) return NULL;
    return s;
}

/* Under the lock: a request the minidriver holds, of this device. */
static WKS_REQ *heldReq(WKS_DEVICE *d, WKS_SRB *srb)
{
    WKS_REQ *r = WksReqFromSrb(srb);
    if (!r || r->Device != d || r->State != WKS_ST_HELD) {
        logOnce(d, 1, "stream: a completion of an SRB the minidriver does not hold, ignored\r\n");
        return NULL;
    }
    return r;
}

VOID WksDeviceNotify(WKS_DEVICE *dev, ULONG type, WKS_SRB *srb)
{
    HOLD h;
    WKS_REQ *r;
    enter(dev, &h);
    switch (type) {
    case WKS_DeviceRequestComplete:
        r = heldReq(dev, srb);
        if (r && r->Queue == WKS_Q_DEVICE) markDone(r);
        else if (r) logOnce(dev, 2, "stream: a stream's SRB completed as a device request, ignored\r\n");
        break;
    case WKS_ReadyForNextDeviceRequest:
        dev->Queue.Ready = TRUE;
        break;
    default:
        logOnce(dev, 4, "stream: a device event notification, ignored (no events are served)\r\n");
        break;
    }
    leave(&h);
}

VOID WksStreamNotify(WKS_STREAM *stream, ULONG type, WKS_SRB *srb)
{
    WKS_DEVICE *dev = stream->Device;
    HOLD h;
    WKS_REQ *r;
    enter(dev, &h);
    switch (type) {
    case WKS_StreamRequestComplete:
        r = heldReq(dev, srb);
        if (r && r->Stream == stream) markDone(r);
        else if (r) logOnce(dev, 8, "stream: an SRB completed on another stream, ignored\r\n");
        break;
    case WKS_ReadyForNextStreamDataRequest:
        stream->Data.Ready = TRUE;
        break;
    case WKS_ReadyForNextStreamControlRequest:
        stream->Control.Ready = TRUE;
        break;
    default:
        logOnce(dev, 16, "stream: a stream event or starvation notification, ignored\r\n");
        break;
    }
    leave(&h);
}

VOID WksCompleteAndReady(WKS_SRB *srb)
{
    WKS_REQ *r = WksReqFromSrb(srb);
    HOLD h;
    if (!r) return;
    enter(r->Device, &h);
    if (heldReq(r->Device, srb)) {
        queueOf(r)->Ready = TRUE;
        markDone(r);
    }
    leave(&h);
}

VOID WksCancel(WKS_REQ *req)
{
    WKS_DEVICE *d = req->Device;
    HOLD h;
    enter(d, &h);
    if (req->Magic != WKS_REQ_MAGIC) {
        /* answered already: nothing to cancel */
    } else if (req->State == WKS_ST_NEW) {
        req->CancelPending = TRUE;          /* WksSubmit answers it */
    } else if (req->State == WKS_ST_QUEUED) {
        req->Srb.Status = STATUS_CANCELLED;
        markDone(req);
    } else if (req->State == WKS_ST_HELD && !req->CancelAsked && d->Init->HwCancelPacket) {
        if (req->Busy && !d->Sync) req->CancelDeferred = TRUE;  /* after the request routine returns */
        else {
            req->CancelAsked = TRUE;
            callSrbAs(&h, d->Init->HwCancelPacket, req);
        }
    }
    leave(&h);
}

static VOID failQueue(WKS_QUEUE *q, NTSTATUS status)
{
    while (!listEmpty(&q->Waiting)) {
        WKS_REQ *r = REQ_OF(q->Waiting.Next);
        r->Srb.Status = status;
        markDone(r);
    }
}

VOID WksFailQueued(WKS_DEVICE *dev, WKS_STREAM *stream, NTSTATUS status)
{
    HOLD h;
    WKS_LINK *l;
    enter(dev, &h);
    if (!stream) failQueue(&dev->Queue, status);
    for (l = dev->Streams.Next; l != &dev->Streams; l = l->Next) {
        WKS_STREAM *s = STREAM_OF(l);
        if (stream && s != stream) continue;
        failQueue(&s->Control, status);
        failQueue(&s->Data, status);
    }
    leave(&h);
}

VOID WksCancelHeld(WKS_DEVICE *dev, WKS_STREAM *stream)
{
    HOLD h;
    WKS_LINK *l;
    enter(dev, &h);
    if (dev->Init->HwCancelPacket) {
        /* The list may change inside the call: looked at again from its head
         * each time, every request asked once. */
        for (l = dev->Held.Next; l != &dev->Held;) {
            WKS_REQ *r = REQ_OF(l);
            if (r->Stream == stream && !r->CancelAsked && !r->CancelDeferred) {
                if (r->Busy && !dev->Sync) {
                    r->CancelDeferred = TRUE;   /* after its request routine returns */
                    l = l->Next;
                    continue;
                }
                r->CancelAsked = TRUE;
                callSrbAs(&h, dev->Init->HwCancelPacket, r);
                l = dev->Held.Next;
                continue;
            }
            l = l->Next;
        }
    }
    leave(&h);
}

ULONG WksStreamRequests(WKS_STREAM *stream)
{
    HOLD h;
    ULONG n;
    enter(stream->Device, &h);
    n = stream->Requests;
    leave(&h);
    return n;
}

VOID WksResetDeviceQueue(WKS_DEVICE *dev)
{
    HOLD h;
    enter(dev, &h);
    failQueue(&dev->Queue, STATUS_DEVICE_NOT_READY);
    dev->Queue.Ready = TRUE;
    leave(&h);
}

VOID WksTick(WKS_DEVICE *dev)
{
    HOLD h;
    WKS_LINK *l;
    enter(dev, &h);
    ++dev->TickGeneration;
    for (l = dev->Held.Next; l != &dev->Held;) {
        WKS_REQ *r = REQ_OF(l);
        if (r->TickGeneration == dev->TickGeneration) { l = l->Next; continue; }
        r->TickGeneration = dev->TickGeneration;
        if (r->Srb.TimeoutCounter && !--r->Srb.TimeoutCounter && !r->TimedOut && dev->Init->HwRequestTimeoutHandler) {
            r->TimedOut = TRUE;
            callSrbAs(&h, dev->Init->HwRequestTimeoutHandler, r);
            l = dev->Held.Next;     /* the list may have changed */
            continue;
        }
        l = l->Next;
    }
    leave(&h);
}

/* ------------------------------------------------------------- timers and priorities */

WKS_CB *WksCbFor(WKS_DEVICE *dev, WKS_STREAM_OBJECT *object)
{
    WKS_STREAM *s;
    if (!object) return &dev->Cb;
    s = WksStreamFromObject(object);
    return s && s->Device == dev ? &s->Cb : NULL;
}

VOID WksScheduleTimer(WKS_CB *cb, ULONG microseconds, WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    WKS_DEVICE *d = cb->Device;
    HOLD h;
    enter(d, &h);
    ++cb->TimerGeneration;
    if (cb->TimerSet) {
        if (d->Plat->CancelTimer(d->PlatContext, cb)) --cb->Outstanding;
        cb->TimerSet = FALSE;
    }
    if (microseconds && routine) {
        cb->TimerRoutine = routine;
        cb->TimerContext = context;
        cb->TimerSet = TRUE;
        ++cb->Outstanding;
        d->Plat->SetTimer(d->PlatContext, cb, microseconds, cb->TimerGeneration);
    }
    leave(&h);
}

VOID WksTimerFire(WKS_CB *cb, ULONG generation)
{
    WKS_DEVICE *d = cb->Device;
    HOLD h;
    enter(d, &h);
    if (cb->TimerSet && generation == cb->TimerGeneration) {
        WKS_CONTEXT_ROUTINE routine = cb->TimerRoutine;
        PVOID context = cb->TimerContext;
        cb->TimerSet = FALSE;
        ++cb->Running;
        callContextAs(&h, routine, context);
        --cb->Running;
    }
    --cb->Outstanding;
    leave(&h);
}

/* A holder has only one deferred call queued or running. Defer each head
 * on the right processor context after the preceding routine has returned. */
static VOID deferPriority(WKS_CB *cb)
{
    WKS_DEVICE *d = cb->Device;
    WKS_PRIORITY_CALL *call = (WKS_PRIORITY_CALL *)cb->Priorities.Next;
    cb->PriorityScheduled = TRUE;
    ++cb->Outstanding;
    d->Plat->Defer(d->PlatContext, cb, (BOOLEAN)(call->Priority == WKS_PRIORITY_LOW));
}

static VOID freePriority(WKS_CB *cb, WKS_PRIORITY_CALL *call)
{
    if (call == &cb->InlinePriority[0] || call == &cb->InlinePriority[1]) call->Routine = NULL;
    else cb->Device->FreePriority(call);
}

VOID WksCallAtPriority(WKS_CB *cb, ULONG priority, WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    WKS_DEVICE *d = cb->Device;
    WKS_PRIORITY_CALL *call;
    HOLD h;
    if (!routine || priority > WKS_PRIORITY_LOW_TO_HIGH) return;
    enter(d, &h);
    if (cb->PriorityDraining) { leave(&h); return; }
    if (!cb->InlinePriority[0].Routine) call = &cb->InlinePriority[0];
    else if (!cb->InlinePriority[1].Routine) call = &cb->InlinePriority[1];
    else call = d->AllocatePriority ? d->AllocatePriority(sizeof(*call)) : NULL;
    if (!call) {
        logOnce(d, 32, "stream: no memory for a priority routine\r\n");
        leave(&h);
        return;
    }
    call->Routine = routine;
    call->Context = context;
    call->Priority = priority;
    listTail(&cb->Priorities, &call->Link);
    if (!cb->PriorityScheduled) deferPriority(cb);
    leave(&h);
}

VOID WksPriorityRun(WKS_CB *cb)
{
    WKS_DEVICE *d = cb->Device;
    HOLD h;
    enter(d, &h);
    if (!listEmpty(&cb->Priorities)) {
        WKS_PRIORITY_CALL *call = (WKS_PRIORITY_CALL *)cb->Priorities.Next;
        WKS_CONTEXT_ROUTINE routine = call->Routine;
        PVOID context = call->Context;
        ULONG priority = call->Priority;
        listRemove(&call->Link);
        freePriority(cb, call);
        ++cb->Running;
        if (priority == WKS_PRIORITY_HIGH || priority == WKS_PRIORITY_LOW_TO_HIGH) {
            callContextWith(d, routine, context, d->InvokePriority);
        } else {
            /* Dispatch and Low: with no lock of the class's. */
            leave(&h);
            routine(context);
            enter(d, &h);
        }
        --cb->Running;
    }
    --cb->Outstanding;
    cb->PriorityScheduled = FALSE;
    if (!listEmpty(&cb->Priorities)) deferPriority(cb);
    leave(&h);
}

VOID WksDrain(WKS_CB *cb)
{
    WKS_DEVICE *d = cb->Device;
    HOLD h;
    BOOLEAN busy;
    enter(d, &h);
    ++cb->TimerGeneration;
    if (cb->TimerSet) {
        if (d->Plat->CancelTimer(d->PlatContext, cb)) --cb->Outstanding;
        cb->TimerSet = FALSE;
    }
    cb->PriorityDraining = TRUE;
    while (!listEmpty(&cb->Priorities)) {
        WKS_PRIORITY_CALL *call = (WKS_PRIORITY_CALL *)cb->Priorities.Next;
        listRemove(&call->Link);
        freePriority(cb, call);
    }
    leave(&h);
    for (;;) {
        enter(d, &h);
        busy = cb->Running || cb->Outstanding;
        if (!busy) cb->PriorityDraining = FALSE;
        leave(&h);
        if (!busy) break;
        d->Plat->Pause(d->PlatContext);
    }
}
