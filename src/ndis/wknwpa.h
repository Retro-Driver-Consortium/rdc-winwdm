/* The pure part of the supplicant's door (design record 0036, section 3.3),
 * shared by the door of WKNDIS.SYS and the protocol doors WKNWPAP.SYS and
 * WKNWPA.VXD: the OIDs passed and their directions (section 3.5), the frame
 * checks, the session's epoch and its send fence, its admission, and its
 * latched state and queue of frames and statuses. Plain C over the caller's
 * records, with no kernel call, so that the build host's test reads the same
 * code (qa/wknwpa_test.c); every routine expects the caller to hold the lock
 * that guards the session it is given.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNWPA_H
#define WINWDM_WKNWPA_H

#include "../include/wknwpaif.h"

/* The OIDs of section 3.5, from WDK 7.1's inc/api/ntddndis.h (record 0036,
 * section 2). */
#define WKN_OID_GEN_VENDOR_DESCRIPTION      0x0001010DUL
#define WKN_OID_GEN_MEDIA_CONNECT_STATUS    0x00010114UL
#define WKN_OID_802_3_PERMANENT_ADDRESS     0x01010101UL
#define WKN_OID_802_3_CURRENT_ADDRESS       0x01010102UL
#define WKN_OID_802_3_MULTICAST_LIST        0x01010103UL
#define WKN_OID_802_11_BSSID                0x0D010101UL
#define WKN_OID_802_11_SSID                 0x0D010102UL
#define WKN_OID_802_11_RSSI                 0x0D010206UL
#define WKN_OID_802_11_INFRASTRUCTURE_MODE  0x0D010108UL
#define WKN_OID_802_11_ADD_WEP              0x0D010113UL
#define WKN_OID_802_11_REMOVE_WEP           0x0D010114UL
#define WKN_OID_802_11_DISASSOCIATE         0x0D010115UL
#define WKN_OID_802_11_BSSID_LIST           0x0D010217UL
#define WKN_OID_802_11_AUTHENTICATION_MODE  0x0D010118UL
#define WKN_OID_802_11_PRIVACY_FILTER       0x0D010119UL
#define WKN_OID_802_11_BSSID_LIST_SCAN      0x0D01011AUL
#define WKN_OID_802_11_ENCRYPTION_STATUS    0x0D01011BUL
#define WKN_OID_802_11_ADD_KEY              0x0D01011DUL
#define WKN_OID_802_11_REMOVE_KEY           0x0D01011EUL
#define WKN_OID_802_11_ASSOCIATION_INFORMATION 0x0D01011FUL
#define WKN_OID_802_11_TEST                 0x0D010120UL
#define WKN_OID_802_11_CAPABILITY           0x0D010122UL
#define WKN_OID_802_11_PMKID                0x0D010123UL

/* Status values not in ndispure.h: WDK 7.1's inc/ddk/ndis.h (record 0036,
 * section 2), and NDIS_STATUS_INVALID_OID and NDIS_STATUS_INVALID_LENGTH of
 * the Windows 2000 DDK's ndis.h. */
#define WKN_MEDIA_SPECIFIC_INDICATION 0x40010012UL
#define WKN_INVALID_OID               0xC0010017UL
#define WKN_INVALID_LENGTH            0xC0010014UL
#define WKN_BUFFER_TOO_SHORT          0xC0010016UL

/* Whether the door passes this OID in this direction (set nonzero for a
 * set): the two lists of section 3.5 alone, each OID only in its direction
 * (question 390). */
int WkWpaOidAllowed(WKN_WPA_ULONG oid, int set);

/* Whether an adapter is an 802.11 one from its answer to OID_802_11_BSSID
 * or OID_802_11_SSID (section 3.3, "List"): WKN_WPA_YES on success with an
 * answer of the OID's size (6 for the BSSID, 36 for NDIS_802_11_SSID),
 * WKN_WPA_NO on NOT_SUPPORTED or INVALID_OID, else WKN_WPA_UNKNOWN. */
WKN_WPA_ULONG WkWpaWireless(WKN_WPA_ULONG oid, WKN_WPA_ULONG status, WKN_WPA_ULONG done);
/* The interface GUID of a binding's adapter name ("\Device\{GUID}", count
 * 16-bit characters, no NUL needed): 1 and its 38 characters and a NUL in
 * out when the name's last component is exactly a GUID in braces (hexadecimal
 * digits of either case, kept as given), else 0 and out empty. */
int WkWpaBindingGuid(const unsigned short *name, WKN_WPA_ULONG count, char out[WKN_WPA_NAME]);

/* Whether a received frame is EAPOL (type 888Eh at bytes 12 and 13). */
int WkWpaIsEapol(const unsigned char *frame, WKN_WPA_ULONG length);
/* A frame a session may send: 14 to 1514 bytes, type 888Eh, its source the
 * adapter's current address. WKN_WPA_OK or WKN_WPA_REFUSED. */
WKN_WPA_ULONG WkWpaCheckSend(const unsigned char *frame, WKN_WPA_ULONG length, const unsigned char current[6]);

/* ------------------------------------------------------------ the session */

#define WKN_WPA_SENDS_OPEN 16               /* sends of the epoch not yet settled */

/* A request of the session, held in it or given to the adapter's request
 * queue: the caller embeds it in its own record. */
typedef struct WKN_WPA_REQ {
    struct WKN_WPA_REQ *Next;
    WKN_WPA_ULONG Epoch;
    WKN_WPA_ULONG Boundary;                 /* the sends before it: those numbered below this */
    int Set;
    int Given;
} WKN_WPA_REQ;

/* One queue entry: a frame or a status. */
typedef struct {
    WKN_WPA_ULONG Kind;                     /* WKN_WPA_EVENT_FRAME or _STATUS */
    WKN_WPA_ULONG Status;
    WKN_WPA_ULONG Length;
    WKN_WPA_ULONG Truncated;
    unsigned char Data[WKN_WPA_MAX_FRAME];
} WKN_WPA_ENTRY;

/* Admission states of the session's adapter (section 3.3). */
#define WKN_WPA_LIVE       0
#define WKN_WPA_GONE       1                /* withdrawn, waiting for its return */
#define WKN_WPA_IN_RESET   2                /* between a reset's start and its end */
#define WKN_WPA_RESET_DEAD 3                /* a failed reset: closed until a new binding */

typedef struct {
    int Open;
    WKN_WPA_ULONG Token;
    int Admission;
    /* The epoch and its fence (questions 389 and 491). */
    WKN_WPA_ULONG Epoch;
    WKN_WPA_ULONG NextSequence;
    WKN_WPA_ULONG OpenSends[WKN_WPA_SENDS_OPEN];
    unsigned OpenCount;
    int Spoiled;
    unsigned GivenCurrent;                  /* requests of this epoch given, not settled */
    unsigned GivenOld;                      /* requests of ended epochs given, not settled */
    WKN_WPA_REQ *HeldHead, *HeldTail;
    /* The latched state (question 488). */
    WKN_WPA_ULONG State;
    WKN_WPA_ULONG LostFrames, LostStatuses;
    int Changed;
    /* The queue: a ring of WKN_WPA_QUEUE entries. */
    unsigned QueueFirst, QueueCount;
    WKN_WPA_ENTRY Queue[WKN_WPA_QUEUE];
} WKN_WPA_SESSION;

/* A session begins: open, its token (nonzero, the caller's), epoch 1, the
 * media state as last known, an empty queue. */
void WkWpaSessionBegin(WKN_WPA_SESSION *s, WKN_WPA_ULONG token, int connected);
/* The session ends: the held requests, for the caller to drop (nothing of
 * the session is completed to it after this); the session is closed and its
 * queue cleared. Requests already given settle into the caller's records. */
WKN_WPA_REQ *WkWpaSessionEnd(WKN_WPA_SESSION *s);

/* Whether a control may go to the adapter now: WKN_WPA_OK, WKN_WPA_WITHDRAWN
 * or WKN_WPA_RESETTING (a failed reset too, until a new binding). */
WKN_WPA_ULONG WkWpaAdmit(const WKN_WPA_SESSION *s);

/* A send: its sequence number in the epoch in *sequence and WKN_WPA_OK;
 * WKN_WPA_EPOCH_ENDED when epoch is not the session's; WKN_WPA_RESOURCES when
 * WKN_WPA_SENDS_OPEN are open. A send of a spoiled epoch is still taken: the
 * fence stops sets, not frames. */
WKN_WPA_ULONG WkWpaSendPut(WKN_WPA_SESSION *s, WKN_WPA_ULONG epoch, WKN_WPA_ULONG *sequence);
/* A send reached its terminal status (ok nonzero for success). A send of an
 * ended epoch changes nothing. A failure spoils its epoch. The caller then
 * takes the held requests that may now go (WkWpaNextHeld). */
void WkWpaSendSettled(WKN_WPA_SESSION *s, WKN_WPA_ULONG epoch, WKN_WPA_ULONG sequence, int ok);
/* Whether a send of this epoch may still be given to the miniport: a send
 * taken but not yet given when its epoch ended is discarded instead. */
int WkWpaSendCurrent(const WKN_WPA_SESSION *s, WKN_WPA_ULONG epoch);

/* A request: WKN_WPA_OK when it is to be given now (r->Given set),
 * WKN_WPA_HELD when held in the session (WkWpaNextHeld gives it later), or
 * the failure:
 * WKN_WPA_EPOCH_ENDED, WKN_WPA_EARLIER_FAILED (a set of a spoiled epoch).
 * Requests go in order: once one is held, the later ones wait behind it. */
#define WKN_WPA_HELD 0xFFFFFFFFUL
WKN_WPA_ULONG WkWpaRequestPut(WKN_WPA_SESSION *s, WKN_WPA_REQ *r, WKN_WPA_ULONG epoch, int set);
/* A given request settled (its completion, a failure or its discard). */
void WkWpaRequestSettled(WKN_WPA_SESSION *s, WKN_WPA_REQ *r);
/* Whether a given request is still of the session's epoch, so that a
 * request given but not yet in the miniport when its epoch ended is failed
 * with WKN_WPA_EPOCH_ENDED instead, and an answer is marked as of an ended
 * epoch. */
int WkWpaRequestCurrent(const WKN_WPA_SESSION *s, const WKN_WPA_REQ *r);
/* The next held request whose turn has come, taken out of the session, and
 * in *result what to do with it: WKN_WPA_OK (given: r->Given set) or the
 * failure to answer it with; 0 when none may go yet. */
WKN_WPA_REQ *WkWpaNextHeld(WKN_WPA_SESSION *s, WKN_WPA_ULONG *result);

/* A new epoch (the Epoch control): the held requests, to be failed with
 * WKN_WPA_EPOCH_ENDED; the old epoch's open sends and failure forgotten; the
 * queue cleared. The latched state is kept. Answers the new epoch. */
WKN_WPA_ULONG WkWpaNewEpoch(WKN_WPA_SESSION *s, WKN_WPA_REQ **failed);

/* ------------------------------------------------------------ the events */

/* A received EAPOL frame, a status indication (its buffer, up to
 * WKN_WPA_MAX_STATUS kept), and the adapter's events. Media connect and
 * disconnect and the reset's start and end go into the latched state; every
 * other status is queued. A reset's end whose buffer holds a 4-byte failure
 * status is a failed reset. */
void WkWpaFrame(WKN_WPA_SESSION *s, const unsigned char *frame, WKN_WPA_ULONG length);
void WkWpaStatus(WKN_WPA_SESSION *s, WKN_WPA_ULONG status, const void *buffer, WKN_WPA_ULONG length);
void WkWpaWithdrawn(WKN_WPA_SESSION *s);
void WkWpaReturned(WKN_WPA_SESSION *s, int connected);
void WkWpaResetBegun(WKN_WPA_SESSION *s);
/* A frame (frame nonzero) or a status the host could not keep before it
 * reached the session (no memory for it): counted and the association taken
 * as lost, as a queue overflow is (question 488). */
void WkWpaLost(WKN_WPA_SESSION *s, int frame);
/* ok zero for a failed reset, which keeps the admission closed (a protocol
 * door's binding) until WkWpaReturned. */
void WkWpaResetEnded(WKN_WPA_SESSION *s, int ok);

/* Whether an event is ready for a Wait. */
int WkWpaEventReady(const WKN_WPA_SESSION *s);
/* The next event into out (header) and data (its bytes, capacity at least
 * WKN_WPA_MAX_FRAME): the latched state first whenever it changed, clearing
 * what it latched, else the oldest entry. WKN_WPA_OK, WKN_WPA_NONE, or
 * WKN_WPA_ENDED for a closed session. */
WKN_WPA_ULONG WkWpaTakeEvent(WKN_WPA_SESSION *s, WKN_WPA_EVENT *out, unsigned char *data);

#endif
