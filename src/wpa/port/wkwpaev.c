/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "drivers/driver.h"
#include "drivers/driver_ndis.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

#define EVENT_QUEUE 64
struct port_event {
    WKN_WPA_EVENT event;
    unsigned char data[WKN_WPA_MAX_FRAME];
};
struct ndis_events_data {
    WKWPA_LINK link; /* Only Wait uses this snapshot; a later session cannot replace it. */
    HANDLE available, thread;
    CRITICAL_SECTION lock;
    LONG stop;
    int exiting, orphaned;      /* under lock: the reader's end, and deinit's leaving it */
    unsigned head, count;
    int lost;
    struct port_event queue[EVENT_QUEUE];
};
void wpa_driver_ndis_event_connect(struct wpa_driver_ndis_data *drv);
void wpa_driver_ndis_event_disconnect(struct wpa_driver_ndis_data *drv);
void wpa_driver_ndis_event_adapter_arrival(struct wpa_driver_ndis_data *drv);
void wpa_driver_ndis_event_adapter_removal(struct wpa_driver_ndis_data *drv);
void wpa_driver_ndis_event_media_specific(struct wpa_driver_ndis_data *drv,
                                         const u8 *data, size_t length);

static DWORD WINAPI read_events(void *arg)
{
    struct ndis_events_data *p = arg;
    struct port_event entry;
    unsigned long result;
    int orphaned;
    while (!InterlockedExchange(&p->stop, 0)) {
        result = WkWpaLinkWait(&p->link, &entry.event, entry.data, sizeof(entry.data));
        if (result == WKN_WPA_ENDED)
            break;
        if (result == WKN_WPA_NONE)
            continue;
        if (result != WKN_WPA_OK) {
            Sleep(100);
            continue;
        }
        EnterCriticalSection(&p->lock);
        if (entry.event.Length > sizeof(entry.data) || p->count == EVENT_QUEUE)
            p->lost = 1;
        else {
            p->queue[(p->head + p->count) % EVENT_QUEUE] = entry;
            ++p->count;
        }
        SetEvent(p->available);
        LeaveCriticalSection(&p->lock);
    }
    EnterCriticalSection(&p->lock);
    p->exiting = 1;
    orphaned = p->orphaned;
    LeaveCriticalSection(&p->lock);
    if (orphaned) {
        /* deinit gave up waiting and left the records to this thread, the
         * session's event handle among them: its Wait has ended, so nothing
         * uses that handle now */
        p->link.Ops->Close(p->link.Ctx, p->link.Event);
        CloseHandle(p->available);
        DeleteCriticalSection(&p->lock);
        os_free(p);
    }
    return 0;
}

struct ndis_events_data *ndis_events_init(HANDLE *read_pipe, HANDLE *event,
                                          const char *ifname, const char *desc)
{
    struct ndis_events_data *p;
    DWORD id;
    (void) desc;
    *read_pipe = NULL;
    *event = NULL;
    if (!ifname || os_strcmp(ifname, WKWPA_IFNAME) || !WkWpaPortLink.Open)
        return NULL;
    p = os_zalloc(sizeof(*p));
    if (!p)
        return NULL;
    p->link = WkWpaPortLink;
    InitializeCriticalSection(&p->lock);
    p->available = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (p->available)
        p->thread = CreateThread(NULL, 0, read_events, p, 0, &id);
    if (!p->thread) {
        if (p->available)
            CloseHandle(p->available);
        DeleteCriticalSection(&p->lock);
        os_free(p);
        return NULL;
    }
    *event = p->available;
    return p;
}

void ndis_events_deinit(struct ndis_events_data *p)
{
    HANDLE thread;
    if (!p)
        return;
    thread = p->thread;
    InterlockedExchange(&p->stop, 1);
    if (WaitForSingleObject(thread, 3 * WKN_WPA_WAIT_MS) != WAIT_OBJECT_0) {
        /* A reader still in its Wait: it ends at the session's close, which
         * comes after this (the control handle's close ends the Wait), and
         * then closes the event handle and frees the records itself; so the
         * event handle is taken out of the link the close will see, and
         * nothing of p is touched once it is handed over. One already
         * ending is waited for here. */
        EnterCriticalSection(&p->lock);
        if (!p->exiting) {
            WkWpaPortLink.Event = 0;
            p->orphaned = 1;
            LeaveCriticalSection(&p->lock);
            CloseHandle(thread);
            return;
        }
        LeaveCriticalSection(&p->lock);
        WaitForSingleObject(p->thread, INFINITE);
    }
    CloseHandle(p->thread);
    CloseHandle(p->available);
    DeleteCriticalSection(&p->lock);
    os_free(p);
}

void wpa_driver_ndis_event_pipe_cb(void *eloop_data, void *user_data)
{
    struct wpa_driver_ndis_data *drv = eloop_data;
    struct ndis_events_data *p = drv->events;
    struct port_event entry;
    unsigned long actions;
    (void) user_data;
    ResetEvent(p->available);
    for (;;) {
        EnterCriticalSection(&p->lock);
        if (p->lost) {
            /* Discard the stale local backlog with the association it belongs to. */
            p->lost = 0;
            p->head = p->count = 0;
            os_memset(&entry, 0, sizeof(entry));
            entry.event.Kind = WKN_WPA_EVENT_STATE;
            entry.event.State = WKN_WPA_STATE_ASSOC_LOST;
        } else if (p->count) {
            entry = p->queue[p->head];
            p->head = (p->head + 1) % EVENT_QUEUE;
            --p->count;
        } else {
            LeaveCriticalSection(&p->lock);
            break;
        }
        LeaveCriticalSection(&p->lock);
        actions = WkWpaLinkActions(&entry.event);
        /* Epoch also discards the door's backlog. Apply that fence to the
         * local copies of frames and statuses already read by this thread. */
        if (entry.event.Kind != WKN_WPA_EVENT_STATE && entry.event.Reply.Epoch &&
            entry.event.Reply.Epoch != WkWpaPortLink.Epoch)
            continue;
        if (actions & WKWPA_ACT_NEW_EPOCH)
            WkWpaLinkEpoch(&WkWpaPortLink);
        if (actions & WKWPA_ACT_REMOVAL)
            wpa_driver_ndis_event_adapter_removal(drv);
        if (actions & WKWPA_ACT_DISCONNECT)
            wpa_driver_ndis_event_disconnect(drv);
        if (actions & WKWPA_ACT_ARRIVAL) {
            /* Upstream reopens its Packet32 adapter on arrival. The door
             * session already survived withdrawal and must stay the same. */
            WkWpaPortReopening = 1;
            wpa_driver_ndis_event_adapter_arrival(drv);
            WkWpaPortReopening = 0;
        }
        if (actions & WKWPA_ACT_CONNECT)
            wpa_driver_ndis_event_connect(drv);
        if (actions & WKWPA_ACT_MEDIA_SPECIFIC)
            wpa_driver_ndis_event_media_specific(drv, entry.data, entry.event.Length);
        if (actions & WKWPA_ACT_FRAME)
            WkWpaPortFrame(entry.data, entry.event.Length);
    }
}
