/* The translators' shared part (design record 0030, sections 3.7 to 3.9;
 * wkntr.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkntr.h"

static void zeroBytes(void *p, unsigned long n) { unsigned char *b = p; while (n--) *b++ = 0; }
static void copyBytes(void *d, const void *s, unsigned long n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    while (n--) *a++ = *b++;
}

static void lock(WKT *t) { t->Sys->Lock(t->Sys->Context); }
static void unlock(WKT *t) { t->Sys->Unlock(t->Sys->Context); }
static void kick(WKT *t) { t->Sys->Kick(t->Sys->Context); }

static unsigned long readUlong(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

/* A status for WkTrDrain, if the system's NDIS takes it (question 210);
 * the lock held. 0 when there was no room. */
static int queueStatusLocked(WKT *t, unsigned long status)
{
    WKT_ENTRY *e;
    if (!WkNdisPassStatus(status, t->SysMajor, t->SysMinor)) return 0;
    if (t->RingCount == WKT_RING) return 0;
    e = &t->Ring[(t->RingHead + t->RingCount) % WKT_RING];
    e->Kind = WKT_RX_STATUS;
    e->Status = status;
    e->Length = 0;
    ++t->RingCount;
    return 1;
}

/* The media state as the adapter or the host gave it; a change is told to
 * the system where its NDIS takes it. The lock held; nonzero when a status
 * was queued. */
static int mediaLocked(WKT *t, int connected)
{
    unsigned long status = connected ? WKN_MEDIA_CONNECT : WKN_MEDIA_DISCONNECT;
    if (t->Oids && t->Oids->Reconnecting) {
        t->Oids->ReconnectMedia = connected ? 1 : 0;
        return 0;
    }
    if (!connected == !t->Connected) return 0;
    t->Connected = connected ? 1 : 0;
    if (!WkNdisPassStatus(status, t->SysMajor, t->SysMinor)) return 0;
    if (queueStatusLocked(t, status)) return 1;
    /* The ring full: WkTrDrain gives the state as it then is at the first
     * room, before anything else can take that room, so no later change is
     * queued while this one is late. */
    t->MediaLate = 1;
    return 0;
}

/* A media state left late by a full ring, queued now that the ring has
 * room; the lock held. Nonzero when queued. */
static int mediaLateLocked(WKT *t)
{
    if (!t->MediaLate || t->RingCount == WKT_RING) return 0;
    t->MediaLate = 0;
    return queueStatusLocked(t, t->Connected ? WKN_MEDIA_CONNECT : WKN_MEDIA_DISCONNECT);
}

static const unsigned long supported[] = {
    WKT_OID_GEN_SUPPORTED_LIST, WKT_OID_GEN_HARDWARE_STATUS, WKT_OID_GEN_MEDIA_SUPPORTED, WKT_OID_GEN_MEDIA_IN_USE,
    WKT_OID_GEN_MAXIMUM_LOOKAHEAD, WKT_OID_GEN_MAXIMUM_FRAME_SIZE, WKT_OID_GEN_LINK_SPEED,
    WKT_OID_GEN_TRANSMIT_BUFFER_SPACE, WKT_OID_GEN_RECEIVE_BUFFER_SPACE, WKT_OID_GEN_TRANSMIT_BLOCK_SIZE,
    WKT_OID_GEN_RECEIVE_BLOCK_SIZE, WKT_OID_GEN_VENDOR_ID, WKT_OID_GEN_VENDOR_DESCRIPTION,
    WKT_OID_GEN_CURRENT_PACKET_FILTER, WKT_OID_GEN_CURRENT_LOOKAHEAD, WKT_OID_GEN_DRIVER_VERSION,
    WKT_OID_GEN_MAXIMUM_TOTAL_SIZE, WKT_OID_GEN_MAC_OPTIONS, WKT_OID_GEN_MEDIA_CONNECT_STATUS,
    WKT_OID_GEN_MAXIMUM_SEND_PACKETS, WKT_OID_GEN_XMIT_OK, WKT_OID_GEN_RCV_OK, WKT_OID_GEN_XMIT_ERROR,
    WKT_OID_GEN_RCV_ERROR, WKT_OID_GEN_RCV_NO_BUFFER, WKT_OID_802_3_PERMANENT_ADDRESS,
    WKT_OID_802_3_CURRENT_ADDRESS, WKT_OID_802_3_MULTICAST_LIST, WKT_OID_802_3_MAXIMUM_LIST_SIZE,
    WKT_OID_802_3_RCV_ERROR_ALIGNMENT, WKT_OID_802_3_XMIT_ONE_COLLISION, WKT_OID_802_3_XMIT_MORE_COLLISIONS
};

static void put4(unsigned char *b, unsigned long v)
{
    b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24);
}

#include "wkntr_oid.h"

static int finishDiscoveryLocked(WKT *t)
{
    if (!t->Oids || !t->Oids->Reconnecting) return 0;
    t->Oids->Reconnecting = 0;
    return mediaLocked(t, t->Oids->ReconnectMedia);
}

void WkTrOidDiscoveryTimeout(WKT *t)
{
    int queued;
    lock(t);
    queued = t->State == WKT_BOUND && finishDiscoveryLocked(t) && t->Open;
    unlock(t);
    if (queued) kick(t);
}

/* An answer of the adapter to a query of the instance's own; the lock
 * held. Nonzero when a status was queued. */
static int keepLocked(WKT *t, unsigned long oid, const unsigned char *data, unsigned long done)
{
    switch (oid) {
    case WKT_OID_GEN_SUPPORTED_LIST:
        keepOidList(t, data, done);
        break;
    case WKT_OID_802_3_PERMANENT_ADDRESS:
        if (done >= 6) {
            copyBytes(t->Permanent, data, 6);
            t->HavePermanent = 1;
            if (!t->HaveCurrent) copyBytes(t->Current, data, 6);   /* until the current one answers */
        }
        break;
    case WKT_OID_802_3_CURRENT_ADDRESS:
        if (done >= 6) { copyBytes(t->Current, data, 6); t->HaveCurrent = 1; }
        break;
    case WKT_OID_GEN_LINK_SPEED:
        if (done >= 4 && readUlong(data)) t->LinkSpeed = readUlong(data);
        break;
    case WKT_OID_GEN_MAXIMUM_FRAME_SIZE:
        if (done >= 4 && readUlong(data) && readUlong(data) <= WKT_ETH_DATA_MAX) t->FrameSize = readUlong(data);
        break;
    case WKT_OID_GEN_MEDIA_CONNECT_STATUS:
        /* NdisMediaStateConnected is 0 (ntddndis.h). */
        if (done >= 4) return mediaLocked(t, readUlong(data) == 0);
        break;
    default:
        break;
    }
    return 0;
}

static WKT_SLOT *slotLocked(WKT *t, unsigned char kind)
{
    unsigned i;
    for (i = 0; i < WKT_SLOTS; ++i) {
        if (t->Slot[i].Kind == WKT_SLOT_FREE) {
            t->Slot[i].Kind = kind;
            t->Slot[i].Owner = t;
            t->Slot[i].Issuing = 1;
            t->Slot[i].Done = 0;
            t->Slot[i].Generation = t->Generation;
            return &t->Slot[i];
        }
    }
    return 0;
}

#define WKT_DUE_MULTICAST 0x01
#define WKT_DUE_LOOKAHEAD 0x02
#define WKT_DUE_FILTER    0x04
#define WKT_DUE_SETTINGS  0x07
#define WKT_DUE_OID_LIST  0x100
#define WKT_DUE_ANSWERS   0x1F8           /* permanent and current address, link speed, frame size, media state */

/* The issuer (questions 274 and 278): gives the host what is marked due,
 * the settings first (multicast list, look-ahead, packet filter, the order
 * the host gives them after an addressing reset), then the queries of the
 * adapter's answers, one request of the instance's own each, while the
 * instance is bound and a request is free. One issuer at a time: a caller
 * that finds one running leaves its marks to it, so that the host is given
 * the settings in the order they were taken, each with its value as it is
 * when given, the system's last setting last. Rounds: the marks present
 * when a round begins are each given once before any mark made since, so
 * that a setting made again and again holds nothing else back. An issuer
 * gives at most WKT_PUMP_SHARE requests and leaves the rest to WkTrDrain,
 * so that one called with a lock of the system held (the MAC's filter
 * actions) gives a bounded share there. Called with the lock released;
 * whoever frees a request runs it again. */
static void pump(WKT *t)
{
    static const unsigned long answers[] = {
        WKT_OID_802_3_PERMANENT_ADDRESS, WKT_OID_802_3_CURRENT_ADDRESS, WKT_OID_GEN_LINK_SPEED,
        WKT_OID_GEN_MAXIMUM_FRAME_SIZE, WKT_OID_GEN_MEDIA_CONNECT_STATUS
    };
    unsigned given = 0;
    int later = 0;
    lock(t);
    if (t->Pumping) {
        unlock(t);
        return;
    }
    t->Pumping = 1;
    for (;;) {
        WKT_SLOT *s;
        void *handle;
        unsigned long r, done = 0, needed = 0, oid, length;
        unsigned short bit;
        unsigned i;
        unsigned char *data;
        int set, queued = 0;
        if (!t->Due || t->State != WKT_BOUND || !t->Handle) break;
        t->Sweep &= t->Due;
        if (!t->Sweep) t->Sweep = t->Due;    /* a new round */
        if (given == WKT_PUMP_SHARE) {
            t->PumpDue = 1;              /* the rest from WkTrDrain */
            later = 1;
            break;
        }
        for (i = 0; !(t->Sweep & (1U << i)); ++i) {}
        bit = (unsigned short)(1U << i);
        set = (bit & WKT_DUE_SETTINGS) != 0;
        if (bit == WKT_DUE_OID_LIST) {
            s = &t->Oids->ListSlot;
            if (s->Kind != WKT_SLOT_FREE) break;
            s->Owner = t;
            s->Kind = WKT_SLOT_QUERY;
            s->Issuing = 1;
            s->Done = 0;
            s->Generation = t->Generation;
            data = t->Oids->ListData;
        } else {
            s = slotLocked(t, (unsigned char)(set ? WKT_SLOT_SET : WKT_SLOT_QUERY));
            data = s ? s->Data : 0;
        }
        if (!s) break;                   /* kept marked until a request is free */
        t->Due &= (unsigned short)~bit;
        t->Sweep &= (unsigned short)~bit;
        ++given;
        handle = t->Handle;
        if (bit == WKT_DUE_MULTICAST) {
            oid = WKT_OID_802_3_MULTICAST_LIST;
            length = t->MulticastLength;
            copyBytes(s->Data, t->Multicast, length);
        } else if (bit == WKT_DUE_LOOKAHEAD) {
            oid = WKT_OID_GEN_CURRENT_LOOKAHEAD;
            length = 4;
            put4(s->Data, t->Lookahead);
        } else if (bit == WKT_DUE_FILTER) {
            oid = WKT_OID_GEN_CURRENT_PACKET_FILTER;
            length = 4;
            put4(s->Data, t->Filter);
        } else if (bit == WKT_DUE_OID_LIST) {
            oid = WKT_OID_GEN_SUPPORTED_LIST;
            length = WKT_OID_LIST_BYTES;
        } else {
            oid = answers[i - 3];
            length = oid == WKT_OID_802_3_PERMANENT_ADDRESS || oid == WKT_OID_802_3_CURRENT_ADDRESS ? 6 : 4;
            zeroBytes(s->Data, length);
        }
        s->Oid = oid;
        s->Length = length;
        unlock(t);
        r = t->Host->Request(handle, set, oid, data, length, &done, &needed, s);
        lock(t);
        if (r == WKN_PENDING) {
            /* free once its RequestDone has come too */
            if (s->Done) s->Kind = WKT_SLOT_FREE; else s->Issuing = 0;
        } else {
            if (!set && r == WKN_SUCCESS && s->Generation == t->Generation) queued = keepLocked(t, oid, data, done);
            s->Kind = WKT_SLOT_FREE;
        }
        if (bit == WKT_DUE_OID_LIST && s->Kind == WKT_SLOT_FREE && s->Generation == t->Generation)
            queued |= finishDiscoveryLocked(t);
        if (queued) {
            unlock(t);
            kick(t);
            lock(t);
        }
    }
    t->Pumping = 0;
    unlock(t);
    if (later) kick(t);
}

/* ------------------------------------------------------------ the host's callbacks (wkndisif.h) */

static void cbReceive(void *context, const unsigned char *frame, unsigned length)
{
    WKT *t = context;
    int queued = 0;
    lock(t);
    if (t->State != WKT_BOUND) {
        /* nothing: a frame of a claim being let go */
    } else if (length < WKT_ETH_HEADER || length > WKT_ETH_FRAME_MAX) {
        ++t->RcvError;
    } else if (t->RingCount == WKT_RING) {
        ++t->RcvNoBuffer;
    } else {
        WKT_ENTRY *e = &t->Ring[(t->RingHead + t->RingCount) % WKT_RING];
        e->Kind = WKT_RX_FRAME;
        e->Length = (unsigned short)length;
        copyBytes(e->Frame, frame, length);
        ++t->RingCount;
        queued = 1;
    }
    unlock(t);
    if (queued) kick(t);
}

static void cbStatus(void *context, unsigned long status, const void *buffer, unsigned length)
{
    WKT *t = context;
    int queued;
    (void)buffer; (void)length;
    lock(t);
    if (status == WKN_MEDIA_CONNECT || status == WKN_MEDIA_DISCONNECT) queued = mediaLocked(t, status == WKN_MEDIA_CONNECT);
    else queued = t->State == WKT_BOUND && queueStatusLocked(t, status);
    unlock(t);
    if (queued) kick(t);
}

static void cbStatusComplete(void *context) { (void)context; }

/* Room to send again for a system told NDIS_STATUS_RESOURCES; the lock held. */
static int roomLocked(WKT *t)
{
    if (!t->Refused || t->Outstanding >= WKT_SEND_LIMIT) return 0;
    t->Refused = 0;
    t->ResourcesDue = 1;
    return 1;
}

static void cbSendDone(void *context, void *cookie, unsigned long status)
{
    WKT *t = context;
    int room;
    (void)cookie;
    lock(t);
    if (t->Outstanding) --t->Outstanding;
    if (status == WKN_SUCCESS) ++t->XmitOk; else ++t->XmitError;
    room = roomLocked(t);
    unlock(t);
    if (room) kick(t);
}

static void cbRequestDone(void *context, void *cookie, unsigned long status, unsigned long done, unsigned long needed)
{
    WKT *t = context;
    WKT_SLOT *s = cookie;
    int queued = 0, freed = 0;
    if (t->Oids && ((size_t)cookie & 1)) {
        forwardedOidDone(t, (size_t)cookie, status, done, needed);
        return;
    }
    lock(t);
    if (s && s->Owner == t && s->Kind != WKT_SLOT_FREE && !s->Done) {
        if (s->Kind == WKT_SLOT_QUERY && status == WKN_SUCCESS && s->Generation == t->Generation)
            queued = keepLocked(t, s->Oid, s->Oid == WKT_OID_GEN_SUPPORTED_LIST ? t->Oids->ListData : s->Data, done);
        if (s->Oid == WKT_OID_GEN_SUPPORTED_LIST && s->Generation == t->Generation)
            queued |= finishDiscoveryLocked(t);
        if (s->Issuing) s->Done = 1; else { s->Kind = WKT_SLOT_FREE; freed = t->Due != 0; }
    }
    unlock(t);
    if (queued) kick(t);
    if (freed) pump(t);              /* what waited for a free request */
}

static void cbResetDone(void *context, unsigned long status)
{
    WKT *t = context;
    int due = 0;
    lock(t);
    if (t->ResetOwned) {
        t->ResetOwned = 0;
        t->ResetDue = 1;
        t->ResetStatus = status;
        due = 1;
    } else if (t->ResetIssuing) {
        t->ResetEarly = 1;               /* taken if the call answers pending */
        t->ResetEarlyStatus = status;
    }
    unlock(t);
    if (due) kick(t);
}

/* The claimed adapter withdrawn (record 0030, section 3.9; question 208):
 * the instance kept, holding what it knew, its media disconnected where the
 * system's NDIS takes that; sends fail until an adapter of the same address
 * is given back. */
static void cbWithdrawn(void *context)
{
    WKT *t = context;
    lock(t);
    if (t->State == WKT_BOUND) {
        t->State = WKT_ORPHAN;
        t->Handle = 0;
    }
    ++t->Generation;                     /* answers asked of the old claim not kept */
    if (t->Oids) {
        t->Oids->ListCount = 0;
        t->Oids->Reconnecting = 0;
    }
    t->Sweep = 0;                        /* the next claim begins a round of its own */
    if (t->Refused) { t->Refused = 0; t->ResourcesDue = 1; }
    if (t->ResetOwned) {
        t->ResetOwned = 0;
        t->ResetDue = 1;
        t->ResetStatus = WKN_SUCCESS;
    } else if (t->ResetIssuing) {
        t->ResetEarly = 1;
        t->ResetEarlyStatus = WKN_SUCCESS;
    }
    mediaLocked(t, 0);
    unlock(t);
    kick(t);
}

/* An adapter of the same address given back (question 278): the settings
 * the system made given to it again and its answers asked again, by the
 * issuer, so that a setting the system makes meanwhile reaches it after
 * them; the media connected until it answers. A Returned that comes while
 * the claim that gives it is still being made takes the place of the
 * claim's own handle (WkTrStart). */
static unsigned short answerMask(const WKT *t);

static void cbReturned(void *context, void *adapter)
{
    WKT *t = context;
    int queued, discover;
    lock(t);
    if (t->State != WKT_ORPHAN) {
        unlock(t);
        return;
    }
    t->State = WKT_BOUND;
    t->Handle = adapter;
    t->Sweep = 0;
    t->HaveCurrent = 0;
    t->Due |= (unsigned short)(answerMask(t) | (t->MulticastSet ? WKT_DUE_MULTICAST : 0) |
        (t->LookaheadSet ? WKT_DUE_LOOKAHEAD : 0) | (t->FilterSet ? WKT_DUE_FILTER : 0));
    discover = t->Oids != 0;
    if (discover) t->Oids->Reconnecting = 1;
    queued = mediaLocked(t, 1);
    unlock(t);
    if (discover && t->Oids->DiscoveryTimer) t->Oids->DiscoveryTimer(t->Sys->Context);
    if (queued) kick(t);
    pump(t);
}

/* ------------------------------------------------------------ the instance */

void WkTrInit(WKT *t, const WKT_SYS *sys, int id, unsigned sysMajor, unsigned sysMinor)
{
    zeroBytes(t, sizeof(*t));
    t->Sys = sys;
    t->Id = id;
    t->SysMajor = sysMajor;
    t->SysMinor = sysMinor;
    t->LinkSpeed = 100000;               /* 10 Mbit/s in units of 100 bit/s, until the adapter answers */
    t->FrameSize = WKT_ETH_DATA_MAX;
    t->Connected = 1;
    t->Client.Context = t;
    t->Client.Receive = cbReceive;
    t->Client.Status = cbStatus;
    t->Client.StatusComplete = cbStatusComplete;
    t->Client.SendDone = cbSendDone;
    t->Client.RequestDone = cbRequestDone;
    t->Client.ResetDone = cbResetDone;
    t->Client.Withdrawn = cbWithdrawn;
    t->Client.Returned = cbReturned;
}

#define WKT_STEP_MS 250U

static unsigned short answerMask(const WKT *t)
{
    return t->Oids ? WKT_DUE_ANSWERS : WKT_DUE_ANSWERS & ~WKT_DUE_OID_LIST;
}

/* The instance's claim ending (newState WKT_IDLE or WKT_STOPPED): no new
 * issue begins, what was left to the timer is dropped, and the issuer that
 * may be giving a request (from the timer, a callback or a system call)
 * has finished with the host before the caller lets the host go. */
static void quiesce(WKT *t, unsigned char newState)
{
    int pumping;
    lock(t);
    t->State = newState;
    t->PumpDue = 0;
    t->Sweep = 0;
    unlock(t);
    for (;;) {
        lock(t);
        pumping = t->Pumping || (t->Oids && t->Oids->Issuing);
        unlock(t);
        if (!pumping) return;
        t->Sys->Sleep(t->Sys->Context, 1);
    }
}

/* The instance's own requests all free again, after Release, which drops
 * their completions and after which no callback comes; the adapter's
 * answers and what it gave of the claim let go are forgotten, the system's
 * settings kept. */
static void freeSlots(WKT *t)
{
    unsigned i;
    lock(t);
    for (i = 0; i < WKT_SLOTS; ++i) t->Slot[i].Kind = WKT_SLOT_FREE;
    if (t->Oids) {
        t->Oids->ListSlot.Kind = WKT_SLOT_FREE;
        t->Oids->ListCount = 0;
        t->Oids->Reconnecting = 0;
    }
    t->Due &= WKT_DUE_SETTINGS;
    zeroBytes(t->Permanent, 6);
    zeroBytes(t->Current, 6);
    t->HavePermanent = t->HaveCurrent = 0;
    t->LinkSpeed = 100000;
    t->FrameSize = WKT_ETH_DATA_MAX;
    t->Connected = 1;
    t->RingHead = t->RingCount = 0;
    t->MediaLate = 0;
    unlock(t);
}

/* The start's answers still to come while the instance is bound: the
 * queries marked and not given (*due) and those at the host. */
static unsigned answersBusy(WKT *t, unsigned *due, int includeList)
{
    unsigned busy = 0, i;
    lock(t);
    *due = 0;
    if (t->State == WKT_BOUND) {
        *due = t->Due & WKT_DUE_ANSWERS;
        busy = *due & (includeList ? WKT_DUE_ANSWERS : WKT_DUE_ANSWERS & ~WKT_DUE_OID_LIST);
        for (i = 0; i < WKT_SLOTS; ++i) if (t->Slot[i].Kind == WKT_SLOT_QUERY) ++busy;
        if (includeList && t->Oids && t->Oids->ListSlot.Kind != WKT_SLOT_FREE) ++busy;
    }
    unlock(t);
    return busy;
}

unsigned long WkTrStart(WKT *t, int hasNumber, unsigned number, unsigned waitSeconds)
{
    unsigned long waited, limit = (unsigned long)waitSeconds * 1000UL;
    for (waited = 0;; waited += WKT_STEP_MS) {
        if (!t->Host) t->Host = t->Sys->FindHost(t->Sys->Context);
        if (t->Host && t->Host->Size >= WKN_HOST_BASE_SIZE) {
            void *handle = 0;
            unsigned long s;
            int whole;
            /* Bound before the claim, its handle not yet known: a callback
             * of the claim may come before the call returns, a Withdrawn
             * among them, which leaves the instance an orphan, or a
             * Withdrawn and a Returned, whose handle then stands. */
            lock(t);
            t->State = WKT_BOUND;
            t->Handle = 0;
            unlock(t);
            s = t->Host->Claim(t->Id, hasNumber, number, 0, &t->Client, &handle);
            lock(t);
            if (s == WKN_SUCCESS && handle) {
                t->EverClaimed = 1;
                if (t->State == WKT_BOUND && !t->Handle) t->Handle = handle;
                t->Due |= answerMask(t);
                unlock(t);
                pump(t);
                /* The answers, as long as the adapter takes to give them
                 * (the host resets a miniport that holds a request, record
                 * 0030, section 3.4), while the instance is bound. */
                {
                    unsigned polls = 0;
                    for (;;) {
                        unsigned due = 0;
                        int includeList = polls < WKT_OID_DISCOVERY_MS / 10;
                        if (!answersBusy(t, &due, includeList)) break;
                        /* What the issuer left marked is given from here, not
                         * left to the translator's timer, which the system's
                         * NDIS need not run while the initialization waits
                         * (question 287); here no lock of the system is held. */
                        if (due) {
                            pump(t);
                            if (!answersBusy(t, &due, includeList)) break;
                        }
                        t->Sys->Sleep(t->Sys->Context, 10);
                        if (includeList) ++polls;
                    }
                }
                lock(t);
                whole = t->HavePermanent;
                unlock(t);
                if (whole) return WKN_SUCCESS;
                /* No address (the adapter withdrawn before it answered): the
                 * system's NDIS is told the adapter's address at once, so the
                 * claim is let go and made again. */
                quiesce(t, WKT_IDLE);
                t->Host->Release(t->Id);
                quiesce(t, WKT_IDLE);    /* whatever a callback before the release began */
                freeSlots(t);
                lock(t);
                t->Handle = 0;
                unlock(t);
            } else {
                t->State = WKT_IDLE;
                unlock(t);
            }
        }
        if (waited >= limit) {
            if (t->Host) {
                quiesce(t, WKT_IDLE);
                t->Host->Release(t->Id);
                quiesce(t, WKT_IDLE);
                freeSlots(t);
                t->Host = 0;
                t->Sys->ReleaseHost(t->Sys->Context);
            }
            return WKN_ADAPTER_NOT_FOUND;
        }
        t->Sys->Sleep(t->Sys->Context, WKT_STEP_MS);
    }
}

void WkTrOpen(WKT *t)
{
    lock(t);
    t->Open = 1;
    unlock(t);
    kick(t);
}

void WkTrStop(WKT *t)
{
    WKT_OID_REQUEST *r;
    int draining;
    lock(t);
    t->Open = 0;
    r = abandonForwardedOidLocked(t->Oids);
    unlock(t);
    if (r) freeForwardedOid(t->Oids, r);
    quiesce(t, WKT_STOPPED);             /* before the host is let go */
    if (t->Host) {
        t->Host->Release(t->Id);         /* no callback runs or comes after it */
        quiesce(t, WKT_STOPPED);
        freeSlots(t);
        t->Host = 0;
        t->Sys->ReleaseHost(t->Sys->Context);
    }
    if (t->Oids) {
        /* Release detached any buffers still held by the host. */
        while ((r = t->Oids->Requests) != 0) {
            t->Oids->Requests = r->Next;
            freeForwardedOid(t->Oids, r);
        }
    }
    for (;;) {
        lock(t);
        draining = t->Draining;
        unlock(t);
        if (!draining) return;
        t->Sys->Sleep(t->Sys->Context, 1);
    }
}

/* ------------------------------------------------------------ the system's NDIS */

static const char description[] = "WINWDM NDIS 5 adapter";

/* Every query answered at once from what the instance holds (question
 * 274): the adapter's own answers asked at the start and at a return, the
 * settings the system made, the instance's counters. */
unsigned long WkTrQuery(WKT *t, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *written, unsigned long *needed)
{
    unsigned char bytes[4];
    unsigned long value = 0, n = 4, i;
    const void *from = 0;
    *written = *needed = 0;
    lock(t);
    switch (oid) {
    case WKT_OID_GEN_SUPPORTED_LIST:
        return querySupportedLocked(t, supported, sizeof(supported) / sizeof(supported[0]), buffer,
            length, written, needed);
    case WKT_OID_GEN_HARDWARE_STATUS: value = 0; break;                  /* NdisHardwareStatusReady */
    case WKT_OID_GEN_MEDIA_SUPPORTED:
    case WKT_OID_GEN_MEDIA_IN_USE: value = 0; break;                     /* NdisMedium802_3 */
    case WKT_OID_GEN_MAXIMUM_LOOKAHEAD: value = WKT_ETH_DATA_MAX; break;
    case WKT_OID_GEN_CURRENT_LOOKAHEAD: value = t->LookaheadSet ? t->Lookahead : WKT_ETH_DATA_MAX; break;
    case WKT_OID_GEN_MAXIMUM_FRAME_SIZE: value = t->FrameSize; break;
    case WKT_OID_GEN_MAXIMUM_TOTAL_SIZE: value = t->FrameSize + WKT_ETH_HEADER; break;
    case WKT_OID_GEN_LINK_SPEED: value = t->LinkSpeed; break;
    case WKT_OID_GEN_TRANSMIT_BUFFER_SPACE: value = WKT_ETH_FRAME_MAX * WKT_SEND_LIMIT; break;
    case WKT_OID_GEN_RECEIVE_BUFFER_SPACE: value = WKT_ETH_FRAME_MAX * WKT_RING; break;
    case WKT_OID_GEN_TRANSMIT_BLOCK_SIZE:
    case WKT_OID_GEN_RECEIVE_BLOCK_SIZE: value = WKT_ETH_FRAME_MAX; break;
    case WKT_OID_GEN_VENDOR_ID:
        bytes[0] = t->Permanent[0]; bytes[1] = t->Permanent[1]; bytes[2] = t->Permanent[2]; bytes[3] = 0;
        from = bytes;
        break;
    case WKT_OID_GEN_VENDOR_DESCRIPTION: from = description; n = sizeof(description); break;
    case WKT_OID_GEN_CURRENT_PACKET_FILTER: value = t->Filter; break;
    case WKT_OID_GEN_DRIVER_VERSION: value = 0x0300; n = 2; break;     /* NDIS 3.0, two bytes */
    case WKT_OID_GEN_MAC_OPTIONS: value = WKT_MAC_OPTIONS; break;
    case WKT_OID_GEN_MEDIA_CONNECT_STATUS: value = t->Connected ? 0 : 1; break;   /* NdisMediaStateConnected, _Disconnected */
    case WKT_OID_GEN_MAXIMUM_SEND_PACKETS: value = 1; break;
    case WKT_OID_GEN_XMIT_OK: value = t->XmitOk; break;
    case WKT_OID_GEN_RCV_OK: value = t->RcvOk; break;
    case WKT_OID_GEN_XMIT_ERROR: value = t->XmitError; break;
    case WKT_OID_GEN_RCV_ERROR: value = t->RcvError; break;
    case WKT_OID_GEN_RCV_NO_BUFFER: value = t->RcvNoBuffer; break;
    case WKT_OID_802_3_PERMANENT_ADDRESS: from = t->Permanent; n = 6; break;
    case WKT_OID_802_3_CURRENT_ADDRESS: from = t->Current; n = 6; break;
    case WKT_OID_802_3_MULTICAST_LIST:
        from = t->Multicast;
        n = t->MulticastLength;
        break;
    case WKT_OID_802_3_MAXIMUM_LIST_SIZE: value = WKT_MULTICAST_MAX; break;
    case WKT_OID_802_3_RCV_ERROR_ALIGNMENT:
    case WKT_OID_802_3_XMIT_ONE_COLLISION:
    case WKT_OID_802_3_XMIT_MORE_COLLISIONS: value = 0; break;
    default:
        unlock(t);
        return WKN_NOT_SUPPORTED;
    }
    if (length < n) {
        unlock(t);
        *needed = n;
        return WKT_INVALID_LENGTH;
    }
    if (from) {
        copyBytes(buffer, from, n);
    } else {
        unsigned char *b = buffer;
        for (i = 0; i < n; ++i) b[i] = (unsigned char)(value >> (8 * i));
    }
    unlock(t);
    *written = n;
    return WKN_SUCCESS;
}

/* The packet filter bits a hosted Ethernet adapter is asked for: directed,
 * multicast, all multicast, broadcast and promiscuous (ntddndis.h). */
#define WKT_FILTERS 0x0000002FUL

/* A set: the addressing settings kept and passed to the host, answered at
 * once (question 274); every other OID refused. */
unsigned long WkTrSet(WKT *t, unsigned long oid, const void *buffer, unsigned long length,
    unsigned long *read, unsigned long *needed)
{
    const unsigned char *b = buffer;
    unsigned long value;
    *read = *needed = 0;
    switch (oid) {
    case WKT_OID_GEN_CURRENT_PACKET_FILTER:
    case WKT_OID_GEN_CURRENT_LOOKAHEAD:
        if (length < 4) { *needed = 4; return WKT_INVALID_LENGTH; }
        value = readUlong(b);
        if (oid == WKT_OID_GEN_CURRENT_PACKET_FILTER && (value & ~WKT_FILTERS)) return WKN_NOT_SUPPORTED;
        if (oid == WKT_OID_GEN_CURRENT_LOOKAHEAD && value > WKT_ETH_DATA_MAX) return WKT_INVALID_DATA;
        lock(t);
        if (oid == WKT_OID_GEN_CURRENT_PACKET_FILTER) { t->Filter = value; t->FilterSet = 1; t->Due |= WKT_DUE_FILTER; }
        else { t->Lookahead = value; t->LookaheadSet = 1; t->Due |= WKT_DUE_LOOKAHEAD; }
        unlock(t);
        pump(t);
        *read = 4;
        return WKN_SUCCESS;
    case WKT_OID_802_3_MULTICAST_LIST:
        if (length % 6) { *needed = (length / 6 + 1) * 6; return WKT_INVALID_LENGTH; }
        if (length > WKT_MULTICAST_MAX * 6) return WKN_MULTICAST_FULL;
        lock(t);
        copyBytes(t->Multicast, b, length);
        t->MulticastLength = length;
        t->MulticastSet = 1;
        t->Due |= WKT_DUE_MULTICAST;
        unlock(t);
        pump(t);
        *read = length;
        return WKN_SUCCESS;
    default:
        return WKN_NOT_SUPPORTED;
    }
}

unsigned long WkTrSend(WKT *t, const WKN_PIECE *pieces, unsigned count, void *binding)
{
    void *handle;
    unsigned long s;
    int room;
    lock(t);
    if (t->State != WKT_BOUND) {
        ++t->XmitError;
        unlock(t);
        return WKN_FAILURE;
    }
    if (t->Outstanding >= WKT_SEND_LIMIT) {
        t->Refused = 1;
        unlock(t);
        return WKN_RESOURCES;
    }
    ++t->Outstanding;
    handle = t->Handle;
    unlock(t);
    if (binding && WKN_HAS_BOUND_SENDS(t->Host))
        s = t->Host->SendBound(handle, pieces, count, t, binding);
    else
        s = t->Host->Send(handle, pieces, count, t);
    if (s == WKN_PENDING) return WKN_SUCCESS;    /* the host has its copy; SendDone follows */
    lock(t);
    if (t->Outstanding) --t->Outstanding;
    if (s == WKN_SUCCESS) ++t->XmitOk; else ++t->XmitError;
    room = roomLocked(t);
    unlock(t);
    if (room) kick(t);
    return s == WKN_SUCCESS ? WKN_SUCCESS : WKN_FAILURE;
}

void WkTrCancelBinding(WKT *t, void *binding)
{
    const WKN_HOST_INTERFACE *host;
    void *handle;
    lock(t);
    handle = t->State == WKT_BOUND ? t->Handle : 0;
    host = t->Host;
    unlock(t);
    if (handle && host && WKN_HAS_BOUND_SENDS(host)) host->CancelBinding(handle, binding);
}

unsigned long WkTrReset(WKT *t)
{
    WKT_OID_REQUEST *r = 0;
    void *handle = 0;
    unsigned long s, oidStatus = 0;
    int due = 0, set = 0;
    lock(t);
    if (t->Oids && t->Oids->Phase == WKT_OID_DONE)
        r = takeForwardedOidLocked(t->Oids, &set, &oidStatus);
    else if (t->Oids)
        abandonForwardedOidLocked(t->Oids);
    if (t->State == WKT_BOUND && t->Handle && !t->ResetOwned && !t->ResetIssuing) {
        /* Its ResetDone, or a withdrawal, may come before the call returns:
         * kept until the call says whether the reset is pending. */
        t->ResetIssuing = 1;
        t->ResetEarly = 0;
        handle = t->Handle;
    }
    unlock(t);
    if (r) completeForwardedOid(t, r, set, oidStatus);
    if (!handle) return WKN_SUCCESS;
    s = t->Host->Reset(handle);
    lock(t);
    t->ResetIssuing = 0;
    if (s == WKN_PENDING) {
        if (t->ResetEarly) {
            t->ResetDue = 1;
            t->ResetStatus = t->ResetEarlyStatus;
            due = 1;
        } else {
            t->ResetOwned = 1;
        }
    }
    t->ResetEarly = 0;
    unlock(t);
    if (due) kick(t);
    /* Not pending: one already in the miniport, or the adapter gone. */
    return s == WKN_PENDING ? WKN_PENDING : WKN_SUCCESS;
}

void WkTrDrain(WKT *t)
{
    int frames;
    lock(t);
    if (t->PumpDue) {
        t->PumpDue = 0;
        unlock(t);
        pump(t);
        lock(t);
    }
    if (t->Draining) {
        t->DrainAgain = 1;
        unlock(t);
        return;
    }
    t->Draining = 1;
    do {
        t->DrainAgain = 0;
        frames = 0;
        while (t->Open && t->RingCount) {
            WKT_ENTRY *e = &t->Ring[t->RingHead];
            unlock(t);
            if (e->Kind == WKT_RX_FRAME) {
                t->CurrentFrame = e->Frame;
                t->CurrentLength = e->Length;
                t->Sys->Indicate(t->Sys->Context, e->Frame, e->Length);
                t->CurrentFrame = 0;
                t->CurrentLength = 0;
                frames = 1;
            } else {
                if (frames) { t->Sys->IndicateComplete(t->Sys->Context); frames = 0; }
                t->Sys->Status(t->Sys->Context, e->Status);
            }
            lock(t);
            if (e->Kind == WKT_RX_FRAME) ++t->RcvOk;
            t->RingHead = (t->RingHead + 1) % WKT_RING;
            --t->RingCount;
            mediaLateLocked(t);          /* the first room after a full ring: nothing came in between */
        }
        if (frames) {
            unlock(t);
            t->Sys->IndicateComplete(t->Sys->Context);
            lock(t);
        }
        if (t->Open && t->Oids && t->Oids->Phase == WKT_OID_DONE) {
            int set;
            unsigned long status;
            WKT_OID_REQUEST *r = takeForwardedOidLocked(t->Oids, &set, &status);
            unlock(t);
            completeForwardedOid(t, r, set, status);
            lock(t);
        }
        if (t->Open && t->ResetDue) {
            unsigned long s = t->ResetStatus;
            t->ResetDue = 0;
            unlock(t);
            t->Sys->ResetDone(t->Sys->Context, s);
            lock(t);
        }
        if (t->Open && t->ResourcesDue) {
            t->ResourcesDue = 0;
            unlock(t);
            t->Sys->SendResources(t->Sys->Context);
            lock(t);
        }
    } while (t->DrainAgain);
    t->Draining = 0;
    unlock(t);
}

unsigned WkTrTransfer(WKT *t, unsigned offset, unsigned char *out, unsigned length)
{
    unsigned have;
    if (!t->CurrentFrame || t->CurrentLength < WKT_ETH_HEADER) return 0;
    have = t->CurrentLength - WKT_ETH_HEADER;
    if (offset >= have) return 0;
    if (length > have - offset) length = have - offset;
    copyBytes(out, t->CurrentFrame + WKT_ETH_HEADER + offset, length);
    return length;
}
