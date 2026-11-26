/* Host tests of the event queue and the reader's transfer of ownership.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../wpa/port/wkwpaevq.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) {     printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static void put(WKWPA_EVQ *q, unsigned long id)
{
    WKN_WPA_EVENT event;
    unsigned char data[WKN_WPA_MAX_FRAME];
    memset(&event, 0, sizeof event);
    memset(data, (unsigned char)id, sizeof data);
    event.Kind = WKN_WPA_EVENT_FRAME;
    event.Reply.Epoch = id;
    event.Length = sizeof data;
    WkWpaEvqPut(q, &event, data);
}

static void take(WKWPA_EVQ *q, unsigned long id)
{
    struct port_event out;
    unsigned char data[WKN_WPA_MAX_FRAME];
    memset(&out, 0, sizeof out);
    memset(data, (unsigned char)id, sizeof data);
    CHECK(WkWpaEvqTake(q, &out) == 1);
    CHECK(out.event.Kind == WKN_WPA_EVENT_FRAME);
    CHECK(out.event.Reply.Epoch == id);
    CHECK(out.event.Length == sizeof data);
    CHECK(memcmp(out.data, data, sizeof data) == 0);
}

static void loss(WKWPA_EVQ *q)
{
    struct port_event out, expected;
    memset(&out, 0xa5, sizeof out);
    memset(&expected, 0, sizeof expected);
    expected.event.Kind = WKN_WPA_EVENT_STATE;
    expected.event.State = WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaEvqTake(q, &out) == 1);
    CHECK(memcmp(&out, &expected, sizeof out) == 0);
    CHECK(q->lost == 0);
    CHECK(q->count == 0 && q->head == 0);
    CHECK(WkWpaEvqTake(q, &out) == 0);
    put(q, 97);
    take(q, 97);
    CHECK(WkWpaEvqTake(q, &out) == 0);
}

static void queue_test(void)
{
    WKWPA_EVQ q;
    WKN_WPA_EVENT event;
    struct port_event out;
    unsigned i;
    memset(&q, 0, sizeof q);
    CHECK(WkWpaEvqTake(&q, &out) == 0);
    for (i = 1; i <= 40; ++i)
        put(&q, i);
    for (i = 1; i <= 30; ++i)
        take(&q, i);
    /* Head is nonzero; the next puts cross the end of the ring. */
    for (i = 41; i <= 90; ++i)
        put(&q, i);
    for (i = 31; i <= 90; ++i)
        take(&q, i);
    CHECK(WkWpaEvqTake(&q, &out) == 0);
    for (i = 0; i < EVENT_QUEUE; ++i)
        put(&q, i);
    CHECK(q.count == EVENT_QUEUE && !q.lost);
    put(&q, 99);
    CHECK(q.lost == 1 && q.count == EVENT_QUEUE);
    /* Further arrivals cannot turn the pending loss back into ordinary data. */
    put(&q, 100);
    loss(&q);
    put(&q, 1);
    memset(&event, 0, sizeof event);
    event.Length = WKN_WPA_MAX_FRAME + 1;
    WkWpaEvqPut(&q, &event, NULL);
    CHECK(q.lost == 1 && q.count == 1);
    loss(&q);
    /* Zero-length entries need no data pointer. */
    event.Length = 0;
    WkWpaEvqPut(&q, &event, NULL);
    CHECK(WkWpaEvqTake(&q, &out) == 1 && out.event.Length == 0);
    CHECK(WkWpaEvqTake(&q, &out) == 0);
}

static void put_state(WKWPA_EVQ *q, unsigned long state)
{
    WKN_WPA_EVENT event;
    memset(&event, 0, sizeof event);
    event.Kind = WKN_WPA_EVENT_STATE;
    event.State = state;
    WkWpaEvqPut(q, &event, NULL);
}

/* A loss keeps the withdrawals and returns of the state events it discards
 * and of those it could not queue, and the state now of the last of them. */
static void loss_state_test(void)
{
    WKWPA_EVQ q;
    struct port_event out;
    unsigned i;

    /* A withdrawal queued, the queue then full, the return not queued. */
    memset(&q, 0, sizeof q);
    put_state(&q, WKN_WPA_STATE_WITHDRAWN);
    for (i = 1; i < EVENT_QUEUE; ++i)
        put(&q, i);
    put_state(&q, WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_WAS_WITHDRAWN | WKN_WPA_STATE_CONNECTED);
    CHECK(q.lost == 1);
    CHECK(WkWpaEvqTake(&q, &out) == 1);
    CHECK(out.event.Kind == WKN_WPA_EVENT_STATE);
    CHECK(out.event.State == (WKN_WPA_STATE_ASSOC_LOST | WKN_WPA_STATE_RETURNED |
                              WKN_WPA_STATE_WAS_WITHDRAWN | WKN_WPA_STATE_CONNECTED));
    CHECK(WkWpaEvqTake(&q, &out) == 0 && q.lostLatched == 0 && !q.lostHasNow);

    /* A withdrawal in the backlog discarded by the loss: told, withdrawn now. */
    memset(&q, 0, sizeof q);
    for (i = 0; i < EVENT_QUEUE - 1; ++i)
        put(&q, i);
    put_state(&q, WKN_WPA_STATE_WITHDRAWN);
    put(&q, 99);
    CHECK(WkWpaEvqTake(&q, &out) == 1);
    CHECK(out.event.State == (WKN_WPA_STATE_ASSOC_LOST | WKN_WPA_STATE_WITHDRAWN));

    /* A return in the backlog discarded by the loss: still told. */
    memset(&q, 0, sizeof q);
    put_state(&q, WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_WAS_WITHDRAWN);
    for (i = 1; i < EVENT_QUEUE; ++i)
        put(&q, i);
    put(&q, 99);
    CHECK(WkWpaEvqTake(&q, &out) == 1);
    CHECK(out.event.State == (WKN_WPA_STATE_ASSOC_LOST | WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_WAS_WITHDRAWN));
}

static void stale_test(void)
{
    WKN_WPA_EVENT event;
    unsigned i, j;
    const unsigned long kinds[] = { WKN_WPA_EVENT_FRAME,
        WKN_WPA_EVENT_STATUS, WKN_WPA_EVENT_STATE };
    const unsigned long epochs[] = { 0, 4, 5 };
    memset(&event, 0, sizeof event);
    for (i = 0; i < sizeof kinds / sizeof kinds[0]; ++i) {
        event.Kind = kinds[i];
        for (j = 0; j < sizeof epochs / sizeof epochs[0]; ++j) {
            event.Reply.Epoch = epochs[j];
            CHECK(WkWpaEvqStale(&event, 4) == (i != 2 && epochs[j] == 5));
            CHECK(WkWpaEvqStale(&event, 0) == (i != 2 && epochs[j] != 0));
        }
    }
}

/* Model the wrapper separately from the records: closing the control wakes
 * Wait but does not destroy the event wrapper. A snapshot still owns that
 * wrapper after the session's Event has been cleared. No real threads run. */
struct wrapper {
    int controlCloses, eventCloses, waitEnded;
};
struct records {
    WKWPA_EVQ q;
    WKWPA_LINK snapshot;
    int thread;
};
struct ownership {
    int frees, readerFrees, deinitFrees, availableCloses, threadCloses;
};

static void close_handle(void *ctx, void *handle)
{
    struct wrapper *w = ctx;
    if (handle == &w->controlCloses) {
        CHECK(++w->controlCloses == 1);
        w->waitEnded = 1;
    } else {
        CHECK(handle == &w->eventCloses);
        CHECK(w->waitEnded);
        CHECK(++w->eventCloses == 1);
    }
}

static void session_close(WKWPA_LINK *link)
{
    /* Same order as WkWpaLinkClose; this test links only the queue unit. */
    if (link->Control) {
        link->Ops->Close(link->Ctx, link->Control);
        link->Control = 0;
    }
    if (link->Event) {
        link->Ops->Close(link->Ctx, link->Event);
        link->Event = 0;
    }
}

static void release(struct ownership *o, int reader)
{
    CHECK(++o->frees == 1);
    CHECK(++o->availableCloses == 1);
    if (reader)
        ++o->readerFrees;
    else
        ++o->deinitFrees;
}

static void reader_ends(struct records *p, struct ownership *o)
{
    struct wrapper *w = p->snapshot.Ctx;
    CHECK(w->waitEnded);
    if (WkWpaEvqReaderEnds(&p->q)) {
        p->snapshot.Ops->Close(p->snapshot.Ctx, p->snapshot.Event);
        release(o, 1);
    }
}

/* 0: successful normal join; 1: timed out but reader already ending;
 * 2: timed out with Wait pending, then session close, then reader's end. */
static void end_test(int path)
{
    static const WKWPA_DOOR_OPS ops = { NULL, NULL, close_handle, NULL };
    struct wrapper w;
    struct records p;
    struct ownership o;
    WKWPA_LINK link;
    int thread, handed = 0;
    memset(&w, 0, sizeof w);
    memset(&p, 0, sizeof p);
    memset(&o, 0, sizeof o);
    memset(&link, 0, sizeof link);
    link.Ops = &ops;
    link.Ctx = &w;
    link.Control = &w.controlCloses;
    link.Event = &w.eventCloses;
    p.snapshot = link;
    p.thread = 17;
    if (path != 2) {
        w.waitEnded = 1;
        reader_ends(&p, &o);
        CHECK(p.q.exiting == 1 && !p.q.orphaned);
        CHECK(o.frees == 0);
    }
    /* Deinit copies the thread before the wait and the locked decision. */
    thread = p.thread;
    if (path != 0) {
        int answer = WkWpaEvqHandOver(&p.q);
        CHECK(answer == (path == 2 ? WKWPA_EVQ_HANDED : WKWPA_EVQ_JOIN));
        if (answer == WKWPA_EVQ_HANDED) {
            link.Event = NULL;
            handed = 1;
        }
    }
    if (handed) {
        CHECK(thread == 17);
        ++o.threadCloses;
        /* Deinit has returned: it must not touch p again. */
    } else {
        CHECK(p.q.exiting);
        CHECK(p.thread == thread);
        ++o.threadCloses;
        release(&o, 0);
    }
    CHECK(w.eventCloses == 0);
    session_close(&link);
    CHECK(w.controlCloses == 1);
    CHECK(link.Control == NULL && link.Event == NULL);
    if (path == 2) {
        CHECK(w.eventCloses == 0);
        CHECK(o.frees == 0);
        CHECK(p.q.orphaned == 1 && !p.q.exiting);
        reader_ends(&p, &o);
    }
    CHECK(w.eventCloses == 1);
    CHECK(o.frees == 1 && o.availableCloses == 1 && o.threadCloses == 1);
    CHECK(o.readerFrees == (path == 2));
    CHECK(o.deinitFrees == (path != 2));
}

int main(void)
{
    queue_test();
    stale_test();
    loss_state_test();
    end_test(0);
    end_test(1);
    end_test(2);
    printf("wpaev: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
