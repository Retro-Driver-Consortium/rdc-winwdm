/* The event reader's bounded queue, epoch fence and end ownership.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaevq.h"
#include <string.h>

void WkWpaEvqPut(WKWPA_EVQ *q, const WKN_WPA_EVENT *event,
                 const unsigned char *data)
{
    struct port_event *entry;
    if (event->Length > WKN_WPA_MAX_FRAME || q->count == EVENT_QUEUE) {
        q->lost = 1;
        if (event->Kind == WKN_WPA_EVENT_STATE) {
            q->lostLatched |= event->State & WKN_WPA_STATE_LATCHED;
            q->lostNow = event->State & ~WKN_WPA_STATE_LATCHED;
            q->lostHasNow = 1;
        }
        return;
    }
    entry = &q->queue[(q->head + q->count) % EVENT_QUEUE];
    entry->event = *event;
    if (event->Length)
        memcpy(entry->data, data, event->Length);
    ++q->count;
}

int WkWpaEvqTake(WKWPA_EVQ *q, struct port_event *out)
{
    if (q->lost) {
        /* The old association's local backlog cannot survive the loss; the
         * adapter's withdrawals and returns told in it, and in the state
         * events not queued after it, are kept. */
        unsigned long latched = 0, now = 0;
        unsigned i;
        for (i = 0; i < q->count; ++i) {
            const WKN_WPA_EVENT *e = &q->queue[(q->head + i) % EVENT_QUEUE].event;
            if (e->Kind == WKN_WPA_EVENT_STATE) {
                latched |= e->State & WKN_WPA_STATE_LATCHED;
                now = e->State & ~WKN_WPA_STATE_LATCHED;
            }
        }
        latched |= q->lostLatched;
        if (q->lostHasNow)
            now = q->lostNow;
        q->lost = 0;
        q->lostLatched = q->lostNow = 0;
        q->lostHasNow = 0;
        q->head = q->count = 0;
        memset(out, 0, sizeof(*out));
        out->event.Kind = WKN_WPA_EVENT_STATE;
        out->event.State = WKN_WPA_STATE_ASSOC_LOST | latched | now;
    } else if (q->count) {
        *out = q->queue[q->head];
        q->head = (q->head + 1) % EVENT_QUEUE;
        --q->count;
    } else
        return 0;
    return 1;
}

int WkWpaEvqStale(const WKN_WPA_EVENT *event, unsigned long linkEpoch)
{
    return event->Kind != WKN_WPA_EVENT_STATE && event->Reply.Epoch &&
           event->Reply.Epoch != linkEpoch;
}

int WkWpaEvqReaderEnds(WKWPA_EVQ *q)
{
    q->exiting = 1;
    return q->orphaned;
}

int WkWpaEvqHandOver(WKWPA_EVQ *q)
{
    if (q->exiting)
        return WKWPA_EVQ_JOIN;
    q->orphaned = 1;
    return WKWPA_EVQ_HANDED;
}
