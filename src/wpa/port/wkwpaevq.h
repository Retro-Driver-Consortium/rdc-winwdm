/* The event reader's queue and end ownership, independent of the system.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPAEVQ_H
#define WINWDM_WKWPAEVQ_H

#include "wkwpadr.h"

#define EVENT_QUEUE 64
struct port_event {
    WKN_WPA_EVENT event;
    unsigned char data[WKN_WPA_MAX_FRAME];
};
typedef struct WKWPA_EVQ {
    int exiting, orphaned;
    unsigned head, count;
    int lost;
    /* The state events not queued since the loss: their latched bits
     * together, and the state now of the last of them (lostHasNow). */
    unsigned long lostLatched, lostNow;
    int lostHasNow;
    struct port_event queue[EVENT_QUEUE];
} WKWPA_EVQ;

#define WKWPA_EVQ_JOIN   0
#define WKWPA_EVQ_HANDED 1

/* Zero-initialize once. All calls taking q require the caller's lock.
 * Put copies Length bytes; an over-long event or a full queue only sets lost.
 * The caller still signals availability, even when no entry was added. */
void WkWpaEvqPut(WKWPA_EVQ *q, const WKN_WPA_EVENT *event,
                 const unsigned char *data);
/* Lost takes precedence: clear it and discard the whole backlog, returning a
 * zeroed entry with Kind STATE and State ASSOC_LOST, together with what the
 * state events discarded or not queued told: their latched bits (a withdrawal
 * and a return among them) and the state now of the last of them, so that no
 * withdrawal or return is lost with the backlog. Otherwise take the oldest
 * entry. Return one for an entry, zero when empty. */
int WkWpaEvqTake(WKWPA_EVQ *q, struct port_event *out);
/* Drop a non-state event only when its nonzero epoch differs from the link's.
 * State events and epoch zero always pass, including across a new epoch. */
int WkWpaEvqStale(const WKN_WPA_EVENT *event, unsigned long linkEpoch);
/* ReaderEnds marks the reader ending. A nonzero answer means deinit handed
 * over: after unlocking, the reader closes its event wrapper and frees the
 * records. Otherwise deinit joins the reader and frees the records. */
int WkWpaEvqReaderEnds(WKWPA_EVQ *q);
/* After a timed-out wait, JOIN means the reader is ending: unlock, wait for
 * it and free. HANDED sets orphaned: clear the session link's Event while
 * locked, unlock and never touch the records again; the reader owns them. */
int WkWpaEvqHandOver(WKWPA_EVQ *q);

#endif
