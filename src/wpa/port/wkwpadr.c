/* The supplicant port's door client: see wkwpadr.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpadr.h"
#include <string.h>

/* A control answered WKN_WPA_RESETTING is retried after RESET_SLEEP_MS, at
 * most RESET_TRIES times (section 3.3). */
#define RESET_TRIES 25
#define RESET_SLEEP_MS 200

unsigned long WkWpaLinkList(const WKWPA_DOOR_OPS *ops, void *ctx,
                            WKN_WPA_ADAPTER *out, unsigned max, unsigned *count)
{
    void *handle;
    WKN_WPA_LIST_REPLY reply;
    unsigned char buf[sizeof(WKN_WPA_LIST_REPLY) + WKN_WPA_MAX_ADAPTERS * sizeof(WKN_WPA_ADAPTER)];
    unsigned long outLength = 0;
    unsigned n;

    *count = 0;
    handle = ops->Open(ctx, "LIST");
    if (!handle)
        return WKN_WPA_RESOURCES;
    if (!ops->Control(ctx, handle, WKN_WPA_LIST, 0, 0, buf, sizeof buf, &outLength)) {
        ops->Close(ctx, handle);
        return WKN_WPA_RESOURCES;
    }
    ops->Close(ctx, handle);
    /* A failure is answered with the common header alone. */
    if (outLength < sizeof reply.Reply)
        return WKN_WPA_RESOURCES;
    memcpy(&reply.Reply, buf, sizeof reply.Reply);
    if (reply.Reply.Result != WKN_WPA_OK)
        return reply.Reply.Result;
    if (outLength < sizeof reply)
        return WKN_WPA_RESOURCES;
    memcpy(&reply, buf, sizeof reply);
    n = reply.Count;
    if (n > max)
        n = max;
    if (n > (outLength - sizeof reply) / sizeof(WKN_WPA_ADAPTER))
        n = (unsigned)((outLength - sizeof reply) / sizeof(WKN_WPA_ADAPTER));
    if (n)
        memcpy(out, buf + sizeof reply, n * sizeof(WKN_WPA_ADAPTER));
    *count = n;
    return WKN_WPA_OK;
}

unsigned long WkWpaLinkBinding(const WKWPA_DOOR_OPS *ops, void *ctx, unsigned long adapter,
                               char name[WKN_WPA_NAME])
{
    void *handle;
    WKN_WPA_BINDING_REQUEST req;
    WKN_WPA_BINDING_REPLY reply;
    unsigned long outLength = 0;

    name[0] = 0;
    handle = ops->Open(ctx, "LIST");
    if (!handle)
        return WKN_WPA_RESOURCES;
    req.Adapter = adapter;
    memset(&reply, 0, sizeof reply);
    if (!ops->Control(ctx, handle, WKN_WPA_BINDING, &req, sizeof req, &reply, sizeof reply, &outLength)) {
        ops->Close(ctx, handle);
        return WKN_WPA_RESOURCES;
    }
    ops->Close(ctx, handle);
    if (outLength < sizeof reply.Reply)
        return WKN_WPA_RESOURCES;
    if (reply.Reply.Result != WKN_WPA_OK)
        return reply.Reply.Result;
    if (outLength < sizeof reply)
        return WKN_WPA_RESOURCES;
    if (!memchr(reply.Name, 0, sizeof reply.Name))
        return WKN_WPA_REFUSED;
    memcpy(name, reply.Name, WKN_WPA_NAME);
    return WKN_WPA_OK;
}

unsigned long WkWpaLinkHolding(WKWPA_LINK *link, WKN_WPA_HOLDING_REPLY *out)
{
    WKN_WPA_HOLDING_REPLY reply;
    unsigned long outLength;
    int tries;
    memset(out, 0, sizeof *out);
    if (!link->Control)
        return WKN_WPA_RESOURCES;
    for (tries = 0;; ++tries) {
        memset(&reply, 0, sizeof reply);
        outLength = 0;
        if (!link->Ops->Control(link->Ctx, link->Control, WKN_WPA_HOLDING, 0, 0, &reply, sizeof reply, &outLength))
            return WKN_WPA_RESOURCES;
        if (outLength < sizeof reply.Reply)
            return WKN_WPA_RESOURCES;
        /* the returned binding's address still being asked by the door */
        if (reply.Reply.Result != WKN_WPA_PROBING || tries + 1 >= WKWPA_HOLDING_TRIES)
            break;
        if (link->Pause)
            link->Pause(link->Ctx);
    }
    if (reply.Reply.Result != WKN_WPA_OK)
        return reply.Reply.Result;
    if (outLength < sizeof reply || !reply.Generation || !memchr(reply.Name, 0, sizeof reply.Name))
        return WKN_WPA_RESOURCES;
    memcpy(out, &reply, sizeof reply);
    return WKN_WPA_OK;
}

unsigned long WkWpaLinkTakeHold(WKWPA_LINK *link, unsigned long adapter)
{
    WKN_WPA_HOLDING_REPLY holding;
    unsigned long result = WkWpaLinkHolding(link, &holding);
    if (result != WKN_WPA_OK)
        return result;
    /* given another binding between the gate and this answer: not the one
     * asked about */
    if (holding.Adapter != adapter || (holding.Flags & WKN_WPA_HOLDING_HELD))
        return WKN_WPA_NO_ADAPTER;
    link->Binding = holding.Generation;
    return WKN_WPA_OK;
}

unsigned long WkWpaLinkResume(WKWPA_LINK *link, unsigned long generation)
{
    WKN_WPA_RESUME_REQUEST req;
    WKN_WPA_REPLY reply;
    unsigned long outLength = 0;
    req.Generation = generation;
    if (!link->Control ||
        !link->Ops->Control(link->Ctx, link->Control, WKN_WPA_RESUME, &req, sizeof req, &reply, sizeof reply, &outLength))
        return WKN_WPA_RESOURCES;
    if (outLength < sizeof reply)
        return WKN_WPA_RESOURCES;
    if (reply.Result == WKN_WPA_OK)
        link->Binding = generation;
    return reply.Result;
}

void WkWpaLinkFence(WKWPA_LINK *link)
{
    link->Fenced = 1;
}

/* Whether a radio write may reach the door now: not once fenced, and only
 * when the gate, asked now, allows it. */
static int writeAllowed(WKWPA_LINK *link)
{
    if (link->Fenced)
        return 0;
    /* withdrawn: nothing reaches the radio, the session kept dormant */
    if (link->Withdrawn)
        return 0;
    if (link->Gate && !link->Gate(link->GateCtx)) {
        link->Fenced = 1;
        return 0;
    }
    return 1;
}

unsigned long WkWpaLinkOpen(WKWPA_LINK *link, const WKWPA_DOOR_OPS *ops, void *ctx, unsigned long adapter)
{
    WKN_WPA_OPEN_REQUEST req;
    WKN_WPA_OPEN_REPLY reply;
    WKN_WPA_ATTACH_REQUEST attach;
    WKN_WPA_REPLY head;
    void *control, *event;
    unsigned long outLength;

    link->Ops = ops;
    link->Ctx = ctx;
    link->Control = 0;
    link->Event = 0;
    link->Token = 0;
    link->Adapter = adapter;
    link->Epoch = 0;
    link->Open = 0;
    link->SetupOids = 0;
    link->Fenced = 0;
    link->Withdrawn = 0;
    link->Binding = 0;

    control = ops->Open(ctx, "OPEN");
    if (!control)
        return WKN_WPA_RESOURCES;
    /* Ownership asked immediately before the control that takes the
     * adapter (section 3.11): a refusal opens no session. */
    if (!writeAllowed(link)) {
        ops->Close(ctx, control);
        return WKN_WPA_REFUSED;
    }
    req.Adapter = adapter;
    outLength = 0;
    if (!ops->Control(ctx, control, WKN_WPA_OPEN, &req, sizeof req, &reply, sizeof reply, &outLength)) {
        ops->Close(ctx, control);
        return WKN_WPA_RESOURCES;
    }
    /* A refused open (in use, denied, no adapter) is answered with the
     * common header alone (wkndwpa.c's answer): its result is the answer. */
    if (outLength < sizeof reply.Reply) {
        ops->Close(ctx, control);
        return WKN_WPA_RESOURCES;
    }
    if (reply.Reply.Result != WKN_WPA_OK) {
        ops->Close(ctx, control);
        return reply.Reply.Result;
    }
    if (outLength < sizeof reply) {
        ops->Close(ctx, control);
        return WKN_WPA_RESOURCES;
    }

    event = ops->Open(ctx, "ATTACH");
    if (!event) {
        ops->Close(ctx, control);
        return WKN_WPA_RESOURCES;
    }
    attach.Token = reply.Token;
    outLength = 0;
    if (!ops->Control(ctx, event, WKN_WPA_ATTACH, &attach, sizeof attach, &head, sizeof head, &outLength)) {
        ops->Close(ctx, control);
        ops->Close(ctx, event);
        return WKN_WPA_RESOURCES;
    }
    if (outLength < sizeof head) {
        ops->Close(ctx, control);
        ops->Close(ctx, event);
        return WKN_WPA_RESOURCES;
    }
    if (head.Result != WKN_WPA_OK) {
        ops->Close(ctx, control);
        ops->Close(ctx, event);
        return head.Result;
    }

    link->Control = control;
    link->Event = event;
    link->Token = reply.Token;
    link->Epoch = reply.Reply.Epoch ? reply.Reply.Epoch : 1;
    link->Open = 1;
    memcpy(link->Current, reply.Current, 6);
    memcpy(link->Permanent, reply.Permanent, 6);
    return WKN_WPA_OK;
}

unsigned long WkWpaLinkRefresh(WKWPA_LINK *link)
{
    WKN_WPA_ADAPTER list[WKN_WPA_MAX_ADAPTERS];
    unsigned count = 0, i;
    unsigned long result = WkWpaLinkList(link->Ops, link->Ctx, list, WKN_WPA_MAX_ADAPTERS, &count);

    if (result != WKN_WPA_OK)
        return result;
    /* A door numbers an adapter afresh at each binding and gives the session
     * back to the adapter of the same permanent address: that address names
     * it, and its number is taken again with its current address. */
    for (i = 0; i < count; ++i)
        if (!memcmp(list[i].Permanent, link->Permanent, 6)) {
            link->Adapter = list[i].Number;
            memcpy(link->Current, list[i].Current, 6);
            return WKN_WPA_OK;
        }
    return WKN_WPA_NO_ADAPTER;
}

/* One Query or Set, once: the request built, the reply read and applied. */
static unsigned long oidOnce(WKWPA_LINK *link, unsigned long oid, int set, unsigned char *buffer,
                             unsigned long length, unsigned long *done, unsigned long *needed,
                             unsigned long *ndisStatus)
{
    WKN_WPA_OID_REQUEST req;
    WKN_WPA_OID_REPLY reply;
    unsigned long outLength = 0;
    unsigned long n;

    if (length > WKN_WPA_MAX_OID_DATA)
        return WKN_WPA_BAD_REQUEST;
    req.Epoch = link->Epoch;
    req.Oid = oid;
    req.Length = length;
    req.Reserved = link->SetupOids ? WKN_WPA_OID_SETUP : 0;
    memcpy(link->Scratch, &req, sizeof req);
    if (set && length)
        memcpy(link->Scratch + sizeof req, buffer, length);
    if (!link->Ops->Control(link->Ctx, link->Control, set ? WKN_WPA_SET : WKN_WPA_QUERY,
                            link->Scratch, sizeof req + (set ? length : 0),
                            link->Scratch, sizeof(link->Scratch), &outLength))
        return WKN_WPA_RESOURCES;
    /* An early failure is answered with the common header alone
     * (WKN_WPA_REPLY): its result is read, its Done and Needed taken as 0. */
    if (outLength < sizeof reply.Reply)
        return WKN_WPA_RESOURCES;
    memset(&reply, 0, sizeof reply);
    memcpy(&reply, link->Scratch, outLength < sizeof reply ? sizeof reply.Reply : sizeof reply);
    if (outLength < sizeof reply)
        outLength = sizeof reply;            /* no answer's bytes follow */
    if (reply.Reply.Epoch)
        link->Epoch = reply.Reply.Epoch;      /* the epoch as the door answered it */
    if (ndisStatus)
        *ndisStatus = reply.Reply.NdisStatus;
    if (needed)
        *needed = reply.Needed;
    if (done)
        *done = reply.Done;
    if (!set && reply.Done) {
        n = reply.Done;
        if (n > length)
            n = length;
        if (n > outLength - sizeof reply)
            n = outLength - sizeof reply;
        if (n)
            memcpy(buffer, link->Scratch + sizeof reply, n);
        if (done)
            *done = n;
    }
    return reply.Reply.Result;
}

/* A Query or Set with the reset retries and the epoch's end. */
static unsigned long oidControl(WKWPA_LINK *link, unsigned long oid, int set, unsigned char *buffer,
                                unsigned long length, unsigned long *done, unsigned long *needed,
                                unsigned long *ndisStatus)
{
    unsigned tries;
    unsigned long result = WKN_WPA_RESOURCES;

    for (tries = 0; tries < RESET_TRIES; ++tries) {
        /* every Set, a retry included, asks the gate first */
        if (set && !writeAllowed(link))
            return WKN_WPA_REFUSED;
        result = oidOnce(link, oid, set, buffer, length, done, needed, ndisStatus);
        if (result == WKN_WPA_EPOCH_ENDED || result == WKN_WPA_EARLIER_FAILED) {
            WkWpaLinkEpoch(link);             /* the attempt is over: a fresh epoch for the next */
            return result;
        }
        if (result != WKN_WPA_RESETTING)
            return result;
        if (tries + 1 < RESET_TRIES)
            link->Ops->Sleep(link->Ctx, RESET_SLEEP_MS);
    }
    return result;
}

unsigned long WkWpaLinkQuery(WKWPA_LINK *link, unsigned long oid, unsigned char *buffer, unsigned long length,
                             unsigned long *done, unsigned long *needed, unsigned long *ndisStatus)
{
    return oidControl(link, oid, 0, buffer, length, done, needed, ndisStatus);
}

unsigned long WkWpaLinkSet(WKWPA_LINK *link, unsigned long oid, const unsigned char *buffer, unsigned long length)
{
    return oidControl(link, oid, 1, (unsigned char *)buffer, length, 0, 0, 0);
}

unsigned long WkWpaLinkSetStatus(WKWPA_LINK *link, unsigned long oid, const unsigned char *buffer,
                                 unsigned long length, unsigned long *ndisStatus)
{
    return oidControl(link, oid, 1, (unsigned char *)buffer, length, 0, 0, ndisStatus);
}

int WkWpaLinkSucceeded(unsigned long result, unsigned long ndisStatus)
{
    return result == WKN_WPA_OK || (result == WKN_WPA_NDIS && ndisStatus == 0);
}

/* One Send with the reset retries. */
static unsigned long sendOnce(WKWPA_LINK *link, const unsigned char *frame, unsigned long length)
{
    WKN_WPA_SEND_REQUEST req;
    WKN_WPA_SEND_REPLY reply;
    unsigned long outLength;
    unsigned long result = WKN_WPA_RESOURCES;
    unsigned tries;

    if (length > WKN_WPA_MAX_FRAME)
        return WKN_WPA_BAD_REQUEST;
    for (tries = 0; tries < RESET_TRIES; ++tries) {
        if (!writeAllowed(link))
            return WKN_WPA_REFUSED;
        req.Epoch = link->Epoch;
        req.Length = length;
        memcpy(link->Scratch, &req, sizeof req);
        if (length)
            memcpy(link->Scratch + sizeof req, frame, length);
        outLength = 0;
        if (!link->Ops->Control(link->Ctx, link->Control, WKN_WPA_SEND,
                                link->Scratch, sizeof req + length,
                                &reply, sizeof reply, &outLength))
            return WKN_WPA_RESOURCES;
        /* An early failure is the common header alone, as for an OID. */
        if (outLength < sizeof reply.Reply)
            return WKN_WPA_RESOURCES;
        if (reply.Reply.Epoch)
            link->Epoch = reply.Reply.Epoch;  /* a send's reply carries the epoch too */
        result = reply.Reply.Result;
        if (result != WKN_WPA_RESETTING)
            return result;
        if (tries + 1 < RESET_TRIES)
            link->Ops->Sleep(link->Ctx, RESET_SLEEP_MS);
    }
    return result;
}

unsigned long WkWpaLinkSend(WKWPA_LINK *link, const unsigned char *frame, unsigned long length)
{
    unsigned long result = sendOnce(link, frame, length);
    if (result == WKN_WPA_EPOCH_ENDED) {
        /* a send of the old epoch: once more in the new, and only once a new
         * epoch has been begun */
        unsigned long begun = WkWpaLinkEpoch(link);
        if (begun != WKN_WPA_OK)
            return begun;
        result = sendOnce(link, frame, length);
    }
    return result;
}

unsigned long WkWpaLinkEpoch(WKWPA_LINK *link)
{
    WKN_WPA_REPLY reply;
    unsigned long outLength = 0;
    if (!link->Ops->Control(link->Ctx, link->Control, WKN_WPA_EPOCH, 0, 0, &reply, sizeof reply, &outLength))
        return WKN_WPA_RESOURCES;
    if (outLength < sizeof reply)
        return WKN_WPA_RESOURCES;
    if (reply.Epoch)
        link->Epoch = reply.Epoch;
    return reply.Result;
}

unsigned long WkWpaLinkWait(WKWPA_LINK *link, WKN_WPA_EVENT *event, unsigned char *data, unsigned long capacity)
{
    unsigned char buf[WKN_WPA_EVENT_MAX];
    unsigned long outLength = 0;
    unsigned long n;
    if (!link->Ops->Control(link->Ctx, link->Event, WKN_WPA_WAIT, 0, 0, buf, sizeof buf, &outLength))
        return WKN_WPA_RESOURCES;
    if (outLength < sizeof(WKN_WPA_EVENT))
        return WKN_WPA_RESOURCES;
    memcpy(event, buf, sizeof(WKN_WPA_EVENT));
    n = event->Length;
    if (n > capacity || n > outLength - sizeof(WKN_WPA_EVENT)) {
        /* an event whose bytes did not all arrive, or do not fit, is not given */
        memset(event, 0, sizeof(WKN_WPA_EVENT));
        return WKN_WPA_RESOURCES;
    }
    if (n)
        memcpy(data, buf + sizeof(WKN_WPA_EVENT), n);
    return event->Reply.Result;
}

void WkWpaLinkClose(WKWPA_LINK *link)
{
    if (link->Control) {
        link->Ops->Close(link->Ctx, link->Control);
        link->Control = 0;
    }
    if (link->Event) {
        link->Ops->Close(link->Ctx, link->Event);
        link->Event = 0;
    }
    link->Open = 0;
}

unsigned long WkWpaLinkActions(const WKN_WPA_EVENT *event)
{
    unsigned long actions = WKWPA_ACT_NONE;

    if (event->Kind == WKN_WPA_EVENT_FRAME)
        return WKWPA_ACT_FRAME;
    if (event->Kind == WKN_WPA_EVENT_STATUS) {
        if (event->Status == WKWPA_STATUS_MEDIA_SPECIFIC)
            return WKWPA_ACT_MEDIA_SPECIFIC;
        if (event->Status == WKWPA_STATUS_MEDIA_CONNECT)
            return WKWPA_ACT_CONNECT;
        if (event->Status == WKWPA_STATUS_MEDIA_DISCONNECT)
            return WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT;
        return WKWPA_ACT_NONE;
    }
    /* A state event: the state latched since the last one (wknwpaif.h). */
    /* A withdrawal now, or one latched since the last state event: a
     * withdrawal and a return between two Waits come as WAS_WITHDRAWN and
     * RETURNED, and the removal is applied before the arrival. */
    if (event->State & (WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_WAS_WITHDRAWN))
        actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL;
    /* A return the door latched before a withdrawal that holds now: the
     * adapter is away, so only the removal is taken. */
    if ((event->State & WKN_WPA_STATE_RETURNED) && !(event->State & WKN_WPA_STATE_WITHDRAWN)) {
        actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_ARRIVAL;
        if (event->State & WKN_WPA_STATE_CONNECTED)
            actions |= WKWPA_ACT_CONNECT;
    }
    if ((event->State & (WKN_WPA_STATE_ASSOC_LOST | WKN_WPA_STATE_RESET_BEGUN |
                         WKN_WPA_STATE_RESET_ENDED | WKN_WPA_STATE_RESET_FAILED)) ||
        event->LostFrames || event->LostStatuses)
        actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT;
    if (event->State & WKN_WPA_STATE_MEDIA_CHANGED) {
        if (event->State & WKN_WPA_STATE_CONNECTED)
            actions |= WKWPA_ACT_CONNECT;
        else
            actions |= WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT;
    }
    /* A new epoch is a fresh join: the connect that may come with it is
     * not taken, since a loss, a reset or a return may have left the
     * miniport without the keys; the supplicant associates afresh and the
     * miniport's next media connect (or driver_ndis.c's poll) tells it. */
    if (actions & WKWPA_ACT_NEW_EPOCH)
        actions &= ~WKWPA_ACT_CONNECT;
    return actions;
}
