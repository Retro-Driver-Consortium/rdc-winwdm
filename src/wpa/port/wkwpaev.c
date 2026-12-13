/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#include "wkwpaevq.h"
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "drivers/driver.h"
#include "drivers/driver_ndis.h"
#include "eloop.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

struct ndis_events_data {
    WKWPA_LINK link; /* Only Wait uses this snapshot; a later session cannot replace it. */
    HANDLE available, thread;
    CRITICAL_SECTION lock;
    LONG stop;
    WKWPA_EVQ queue;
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
    WkWpaTrace("door event reader thread entry", "", GetCurrentThreadId(), 0, 0);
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
        WkWpaEvqPut(&p->queue, &entry.event, entry.data);
        SetEvent(p->available);
        LeaveCriticalSection(&p->lock);
    }
    EnterCriticalSection(&p->lock);
    orphaned = WkWpaEvqReaderEnds(&p->queue);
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

static void port_arrival(struct wpa_driver_ndis_data *drv);

static void arrival_retry(void *eloop_ctx, void *timeout_ctx)
{
    (void) timeout_ctx;
    port_arrival(eloop_ctx);
}

/* A returned adapter is read again from the door's list before upstream
 * takes its arrival: its number and current address may have changed, and
 * upstream initializes its address and WPA state from it. Until the list
 * holds it, the arrival waits and the read is tried again every second; a
 * withdrawal or the end cancels it. */
/* The NT family's return (record 0036, section 3.11): the binding the door
 * gave the session back to is read from the session itself (HOLDING), not
 * matched by address; its writes stay held at the door until that binding
 * passes the gate and is resumed by its own generation. Withdrawn again
 * meanwhile: dormant still. Anything else (the binding unreadable, the gate
 * refusing, the resume refused): fenced and released. */
static unsigned long return_holding(void *ctx, unsigned long *generation)
{
    WKN_WPA_HOLDING_REPLY holding;
    unsigned long result = WkWpaLinkHolding(&WkWpaPortLink, &holding);
    (void) ctx;
    if (result != WKN_WPA_OK)
        return result;
    /* the binding given back is the one asked about and written to */
    WkWpaPortAdapter.Number = holding.Adapter;
    os_memcpy(WkWpaPortAdapter.Current, holding.Current, 6);
    WkWpaPortLink.Adapter = holding.Adapter;
    os_memcpy(WkWpaPortLink.Current, holding.Current, 6);
    *generation = holding.Generation;
    return WKN_WPA_OK;
}
static int return_gate(void *ctx)
{
    (void) ctx;
    WkWpaPortLink.Withdrawn = 0;
    return !WkWpaPortLink.Gate || WkWpaPortLink.Gate(WkWpaPortLink.GateCtx);
}
static unsigned long return_resume(void *ctx, unsigned long generation)
{
    (void) ctx;
    return WkWpaLinkResume(&WkWpaPortLink, generation);
}
static const WKWZC_RETURN_OPS return_ops = { return_holding, return_gate, return_resume };

static int port_return(void)
{
    switch (WkWzcReturn(&return_ops, NULL)) {
    case WKWZC_RETURN_RESUMED:
        return 1;
    case WKWZC_RETURN_DORMANT:
        WkWpaPortLink.Withdrawn = 1;
        return 0;
    default:
        WkWpaTrace("returned adapter released", "binding or ownership", 0, 0, 0);
        WkWpaPortRelease();
        return 0;
    }
}

static void port_arrival(struct wpa_driver_ndis_data *drv)
{
    if (WkWpaHolds()) {
        if (!port_return())
            return;
    } else {
        /* Windows 95, 98, ME, NT 3.1 to 4.0 and 2000: the adapter found
         * again by its permanent address, as before, then the gate asked
         * (it refuses, and releases the adapter, only where Wireless Zero
         * Configuration manages it). */
        if (WkWpaLinkRefresh(&WkWpaPortLink) != WKN_WPA_OK) {
            eloop_register_timeout(1, 0, arrival_retry, drv, NULL);
            return;
        }
        /* the served adapter's record follows it, for the list's "served"
         * mark and the next open */
        WkWpaPortAdapter.Number = WkWpaPortLink.Adapter;
        os_memcpy(WkWpaPortAdapter.Current, WkWpaPortLink.Current, 6);
        WkWpaPortLink.Withdrawn = 0;
        if (WkWpaPortLink.Gate && !WkWpaPortLink.Gate(WkWpaPortLink.GateCtx))
            return;
    }
    /* Upstream reopens its Packet32 adapter on arrival. The door session
     * already survived withdrawal and must stay the same. */
    WkWpaPortReopening = 1;
    wpa_driver_ndis_event_adapter_arrival(drv);
    WkWpaPortReopening = 0;
}

void ndis_events_deinit(struct ndis_events_data *p)
{
    HANDLE thread;
    if (!p)
        return;
    eloop_cancel_timeout(arrival_retry, ELOOP_ALL_CTX, ELOOP_ALL_CTX);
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
        if (WkWpaEvqHandOver(&p->queue) == WKWPA_EVQ_HANDED) {
            WkWpaPortLink.Event = 0;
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
        if (!WkWpaEvqTake(&p->queue, &entry)) {
            LeaveCriticalSection(&p->lock);
            break;
        }
        LeaveCriticalSection(&p->lock);
        actions = WkWpaLinkActions(&entry.event);
        /* Epoch also discards the door's backlog. Apply that fence to the
         * local copies of frames and statuses already read by this thread. */
        if (WkWpaEvqStale(&entry.event, WkWpaPortLink.Epoch))
            continue;
        if (actions & WKWPA_ACT_NEW_EPOCH)
            WkWpaLinkEpoch(&WkWpaPortLink);
        if (actions & WKWPA_ACT_REMOVAL) {
            WkWpaPortLink.Withdrawn = 1;   /* the door's own word: kept dormant */
            eloop_cancel_timeout(arrival_retry, drv, NULL);
            wpa_driver_ndis_event_adapter_removal(drv);
        }
        if (actions & WKWPA_ACT_DISCONNECT)
            wpa_driver_ndis_event_disconnect(drv);
        if (actions & WKWPA_ACT_ARRIVAL) {
            eloop_cancel_timeout(arrival_retry, drv, NULL);
            port_arrival(drv);
        }
        if (actions & WKWPA_ACT_CONNECT)
            wpa_driver_ndis_event_connect(drv);
        if (actions & WKWPA_ACT_MEDIA_SPECIFIC)
            wpa_driver_ndis_event_media_specific(drv, entry.data, entry.event.Length);
        if (actions & WKWPA_ACT_FRAME)
            WkWpaPortFrame(entry.data, entry.event.Length);
    }
}
