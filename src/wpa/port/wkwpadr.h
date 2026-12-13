/* The supplicant port's door client, its "link" (design record 0036, step 4,
 * sections 3.3 and 3.6): the pure transport core over the door of
 * include/wknwpaif.h, driven through a table of door operations so that the
 * build host's test can model the door. It opens the session's two handles
 * (Open on the control handle, Attach on a second), carries the 802.11 OIDs
 * (Query and Set), the EAPOL frames (Send) and the events (Wait) between the
 * supplicant and the door, keeps the session's epoch, and turns each event
 * into the actions the port's glue applies in order (WkWpaLinkActions).
 *
 * Plain C over the caller's records and buffers, with no call of the system:
 * no C library name beyond memcpy, memset, memcmp and strlen, so it builds
 * both with the build host's compiler and, later, with Open Watcom against
 * src/rt. The Win32 layer supplies the door operations (WKWPA_DOOR_OPS):
 * Open a handle, Control (DeviceIoControl, the gateway's controls or the VxD
 * door's), Close, and Sleep for the reset retries.
 *
 * Threads (section 3.6): WkWpaLinkQuery, WkWpaLinkSet, WkWpaLinkSend and
 * WkWpaLinkEpoch run on the supplicant's thread alone, the owner of the link's
 * Epoch; WkWpaLinkWait runs on the reader thread and touches nothing of the
 * link but the event handle, the operations and their context, which
 * WkWpaLinkOpen sets and WkWpaLinkClose clears after the reader has ended.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPADR_H
#define WINWDM_WKWPADR_H

#include "../../include/wknwpaif.h"

/* The statuses WkWpaLinkActions reads of a status event (WDK 7.1's
 * inc/ddk/ndis.h, record 0036, section 2; the same values ndis/wknwpa.h
 * keeps). */
#define WKWPA_STATUS_MEDIA_CONNECT      0x4001000BUL
#define WKWPA_STATUS_MEDIA_DISCONNECT   0x4001000CUL
#define WKWPA_STATUS_MEDIA_SPECIFIC     0x40010012UL

/* The door operations: the Win32 layer gives them, the test models them. */
typedef struct WKWPA_DOOR_OPS {
    /* A fresh handle bound to the door (CreateFileA, and on Windows 95 the
     * gateway's open of "WKNWPA"): NULL when the door does not open. */
    void *(*Open)(void *ctx, const char *kind);
    /* One control on the handle: nonzero when the call itself succeeded
     * (DeviceIoControl returned nonzero); *outLength is then the reply's
     * length, else untouched. */
    int (*Control)(void *ctx, void *handle, unsigned long code, const void *in, unsigned long inLength,
                   void *out, unsigned long outCapacity, unsigned long *outLength);
    void (*Close)(void *ctx, void *handle);
    void (*Sleep)(void *ctx, unsigned long ms);
} WKWPA_DOOR_OPS;

/* The link: the session the port holds (one, since one adapter is served).
 * Scratch holds one control's input and output: the largest the door takes,
 * an OID's request and answer of WKN_WPA_MAX_OID_DATA bytes (section 3.3). */
typedef struct WKWPA_LINK {
    const WKWPA_DOOR_OPS *Ops;
    void *Ctx;
    void *Control;                       /* the control handle */
    void *Event;                         /* the event handle */
    unsigned long Token;
    unsigned long Adapter;
    unsigned long Epoch;                 /* the session's epoch, as last answered */
    int Open;
    unsigned char Current[6];
    unsigned char Permanent[6];
    int SetupOids;
    /* The XP family's ownership gate (record 0036, section 3.11): when Gate
     * is set, it is asked immediately before the door is taken (Open) and
     * before every radio write (a Set, a Send); an answer of 0 fences the
     * link: from then on no Set and no Send reaches the door, each answered
     * WKN_WPA_REFUSED, until the link is opened again. Queries, the Epoch
     * control and the close still pass, so that a teardown changes nothing
     * of the radio. Gate and GateCtx are the caller's and kept by Open;
     * Withdrawn is the glue's, set while the door has told a withdrawal: a
     * Set or Send then is refused without asking the gate or fencing. */
    int (*Gate)(void *gateCtx);
    void *GateCtx;
    int Fenced;
    int Withdrawn;
    unsigned long Binding;               /* the binding's generation admitted by the last RESUME, or read at the open */
    /* The caller's, kept by Open: called with Ctx between the tries of a
     * HOLDING the door answers PROBING (WKWPA_HOLDING_TRIES in all); none
     * set, the tries follow each other at once. */
    void (*Pause)(void *ctx);
    unsigned char Scratch[sizeof(WKN_WPA_OID_REPLY) + WKN_WPA_MAX_OID_DATA];
} WKWPA_LINK;

/* What WkWpaLinkActions answers: the actions the glue applies to an event, in
 * this order: NEW_EPOCH first (WkWpaLinkEpoch), then REMOVAL or DISCONNECT,
 * then ARRIVAL, then CONNECT. FRAME and MEDIA_SPECIFIC stand alone. */
#define WKWPA_ACT_NEW_EPOCH      0x00000001UL
#define WKWPA_ACT_CONNECT        0x00000002UL
#define WKWPA_ACT_DISCONNECT     0x00000004UL
#define WKWPA_ACT_REMOVAL        0x00000008UL
#define WKWPA_ACT_ARRIVAL        0x00000010UL
#define WKWPA_ACT_FRAME          0x00000020UL
#define WKWPA_ACT_MEDIA_SPECIFIC 0x00000040UL
#define WKWPA_ACT_NONE           0x00000000UL

/* The door's list of ready adapters: opens a fresh handle, asks List, closes
 * it. Count adapters are copied into out (at most max); *count says how many.
 * WKN_WPA_OK, or the reply's result, WKN_WPA_RESOURCES when no handle opens,
 * the call fails or the reply is short. */
unsigned long WkWpaLinkList(const WKWPA_DOOR_OPS *ops, void *ctx,
                            WKN_WPA_ADAPTER *out, unsigned max, unsigned *count);

/* The interface GUID of the binding of one adapter of the door's list
 * (BINDING on a fresh handle): WKN_WPA_OK and name ("{...}", NUL-ended), or
 * the reply's result, WKN_WPA_RESOURCES when no handle opens, the call fails
 * or the reply is short (a door without the control fails the call), and
 * WKN_WPA_REFUSED for a name that is not NUL-ended within its field; name is
 * then empty. */
unsigned long WkWpaLinkBinding(const WKWPA_DOOR_OPS *ops, void *ctx, unsigned long adapter,
                               char name[WKN_WPA_NAME]);

/* HOLDING on the control handle: the binding the session holds now (see
 * wknwpaif.h), and from then on each return of it held until RESUME.
 * WKN_WPA_OK with *out filled (its Name NUL-ended, its generation not 0),
 * else the reply's result (WKN_WPA_PROBING still after WKWPA_HOLDING_TRIES
 * tries, Pause called between them), or WKN_WPA_RESOURCES when the call
 * fails or the reply is short. */
#define WKWPA_HOLDING_TRIES 20
unsigned long WkWpaLinkHolding(WKWPA_LINK *link, WKN_WPA_HOLDING_REPLY *out);

/* A session just opened on the XP family made a held one (record 0036,
 * section 3.11): HOLDING asked, and the session kept only when the door
 * names the adapter it was opened on and has not given it another binding
 * since (no HELD flag); Binding then takes the generation. WKN_WPA_OK, else
 * HOLDING's failure or WKN_WPA_NO_ADAPTER; the caller closes the link on a
 * failure. Not asked on other systems, whose doors may have no HOLDING. */
unsigned long WkWpaLinkTakeHold(WKWPA_LINK *link, unsigned long adapter);

/* RESUME on the control handle for generation: WKN_WPA_OK when the door
 * admits the session's writes again, and Binding becomes generation; else
 * the reply's result (WKN_WPA_WITHDRAWN: no longer that binding), or
 * WKN_WPA_RESOURCES. */
unsigned long WkWpaLinkResume(WKWPA_LINK *link, unsigned long generation);

/* Fences the link at once (see Gate): no Set or Send reaches the door after it. */
void WkWpaLinkFence(WKWPA_LINK *link);

/* Opens the session of one adapter: the control handle (Open) and the event
 * handle (a second Open, then Attach with the token). Keeps the token, the
 * addresses and the epoch the door answered (1). Any failure closes what it
 * opened and answers the door's result (WKN_WPA_DENIED, WKN_WPA_IN_USE,
 * WKN_WPA_NO_ADAPTER and the rest), or WKN_WPA_RESOURCES. With a Gate that
 * answers 0 nothing is opened, the link is fenced and WKN_WPA_REFUSED
 * answered. */
unsigned long WkWpaLinkOpen(WKWPA_LINK *link, const WKWPA_DOOR_OPS *ops, void *ctx, unsigned long adapter);

/* The link's adapter read again from the door's list, for an adapter that
 * has returned: found by its permanent address, since a door may number it
 * afresh, its current address possibly changed while it was withdrawn, and
 * the door holds the session's frames to the new one. WKN_WPA_OK with Adapter
 * and Current replaced; WKN_WPA_NO_ADAPTER when the list does not hold it,
 * the link then kept; or the list's failure. */
unsigned long WkWpaLinkRefresh(WKWPA_LINK *link);

/* One OID: a Query (the answer copied into buffer, at most length bytes) or a
 * Set (length bytes of buffer). The request carries the link's epoch; the
 * reply's epoch is kept when nonzero. A WKN_WPA_RESETTING reply is retried
 * after ops->Sleep(200), at most 25 times; WKN_WPA_EPOCH_ENDED and
 * WKN_WPA_EARLIER_FAILED begin a new epoch (WkWpaLinkEpoch) at once and are
 * then answered, so the caller fails its request and ends the attempt
 * (section 3.3, "The send fence"). *done and *needed are the reply's, for a
 * query *done the bytes copied; *ndisStatus its NdisStatus when the result is
 * WKN_WPA_NDIS. */
unsigned long WkWpaLinkQuery(WKWPA_LINK *link, unsigned long oid, unsigned char *buffer, unsigned long length,
                             unsigned long *done, unsigned long *needed, unsigned long *ndisStatus);
unsigned long WkWpaLinkSet(WKWPA_LINK *link, unsigned long oid, const unsigned char *buffer, unsigned long length);
/* A Set as WkWpaLinkSet, *ndisStatus the reply's NdisStatus when the result
 * is WKN_WPA_NDIS. */
unsigned long WkWpaLinkSetStatus(WKWPA_LINK *link, unsigned long oid, const unsigned char *buffer,
                                 unsigned long length, unsigned long *ndisStatus);
/* Whether a Query's or a Set's answer is the miniport's success: a door
 * answers an OID the miniport completed with WKN_WPA_NDIS and its status,
 * NDIS_STATUS_SUCCESS (0) when it succeeded. */
int WkWpaLinkSucceeded(unsigned long result, unsigned long ndisStatus);

/* One EAPOL frame: WKN_WPA_SEND_REQUEST and the frame, the link's epoch. A
 * WKN_WPA_RESETTING reply is retried as a Query is; WKN_WPA_EPOCH_ENDED begins
 * a new epoch and sends the frame once more in it. */
unsigned long WkWpaLinkSend(WKWPA_LINK *link, const unsigned char *frame, unsigned long length);

/* The Epoch control on the control handle: the link's epoch becomes the one
 * the door answered. */
unsigned long WkWpaLinkEpoch(WKWPA_LINK *link);

/* One Wait on the event handle: the event into *event, its bytes (at most
 * capacity) into data. The reader thread only; touches nothing of the link
 * but the event handle and the operations. Answers the reply's result
 * (WKN_WPA_OK, WKN_WPA_NONE, WKN_WPA_ENDED and the rest), WKN_WPA_RESOURCES
 * when the call fails or the reply is short, or when the event's bytes did not
 * all arrive or exceed capacity (the event then cleared, nothing given). */
unsigned long WkWpaLinkWait(WKWPA_LINK *link, WKN_WPA_EVENT *event, unsigned char *data, unsigned long capacity);

/* Ends the session: the control handle first (that ends the session and wakes
 * a pending Wait with WKN_WPA_ENDED), then the event handle. */
void WkWpaLinkClose(WKWPA_LINK *link);

/* The actions an event asks of the glue (section 3.3, "Events, loss and
 * reset", and the epoch rules). A state event: WITHDRAWN adds NEW_EPOCH and
 * REMOVAL; RETURNED adds NEW_EPOCH and ARRIVAL;
 * ASSOC_LOST, a reset's start, end or failure, or a nonzero count of lost
 * frames or statuses adds NEW_EPOCH and DISCONNECT; MEDIA_CHANGED adds CONNECT
 * when CONNECTED, else NEW_EPOCH and DISCONNECT. Several may combine; NEW_EPOCH
 * is set at most once, and where it is set CONNECT is not (a fresh join waits
 * for the next media connect). A frame event answers FRAME; a status event
 * MEDIA_SPECIFIC for NDIS_STATUS_MEDIA_SPECIFIC_INDICATION, CONNECT for
 * NDIS_STATUS_MEDIA_CONNECT, NEW_EPOCH and DISCONNECT for
 * NDIS_STATUS_MEDIA_DISCONNECT, else NONE. */
unsigned long WkWpaLinkActions(const WKN_WPA_EVENT *event);

#endif
