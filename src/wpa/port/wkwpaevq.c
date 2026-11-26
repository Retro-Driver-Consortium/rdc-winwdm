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
        /* The old association's local backlog cannot survive the loss. */
        q->lost = 0;
        q->head = q->count = 0;
        memset(out, 0, sizeof(*out));
        out->event.Kind = WKN_WPA_EVENT_STATE;
        out->event.State = WKN_WPA_STATE_ASSOC_LOST;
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
