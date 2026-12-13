/* The supplicant's door in WKNDIS.SYS (design record 0036, section 3.3):
 * what wkndis.c and wkndwpa.c give each other. The door is a device of the
 * host, \Device\WkNdisWpa with the link WKNWPA, whose sessions are owners of
 * a second kind beside the translators' claims: their operations carry
 * WKN_OWNER_DOOR and the session's generation as owner, and their
 * completions come to the door, never to a translator. An adapter is an
 * opaque pointer here, so that the door's host test builds wkndwpa.c without
 * the host's records.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNDWPA_H
#define WINWDM_WKNDWPA_H

struct _WKN_ADAPTER;

/* WKN_OWNER.Instance of the door's operations: above every translator's. */
#define WKN_OWNER_DOOR 0x7FFF

/* wkndwpa.c's, called by wkndis.c. */
/* The door's device, made once, with the first registering miniport's
 * wrapper (NdisMRegisterDevice's first argument). */
BOOLEAN WkNdisDoorMake(PVOID wrapper);
/* WKNWPAP.SYS: the door's device and link taken away again (its protocol
 * not registered). */
void WkNdisDoorUnmake(void);
/* An adapter ready (PASSIVE_LEVEL, the end of its start) with its number in
 * the claims and its permanent address, or withdrawn (PASSIVE_LEVEL, once
 * its translators' calls are refused and before its withdrawal is queued to
 * the loop). */
void WkNdisDoorReady(struct _WKN_ADAPTER *a, unsigned number, const UCHAR permanent[6]);
/* The same with the binding's interface GUID (WKN_WPA_NAME, "{...}" and a
 * NUL), which the door answers BINDING with; NULL for none. WKNWPAP.SYS's. */
void WkNdisDoorReadyNamed(struct _WKN_ADAPTER *a, unsigned number, const UCHAR permanent[6], const char *name);
void WkNdisDoorWithdrawn(struct _WKN_ADAPTER *a);
/* From the adapter's loop, no lock held: a received frame, a status the
 * miniport indicated, and the host's own reset's start and end. */
void WkNdisDoorReceive(struct _WKN_ADAPTER *a, const UCHAR *frame, ULONG length);
void WkNdisDoorStatus(struct _WKN_ADAPTER *a, ULONG status, const VOID *buffer, ULONG length);
/* The end of a door's operation, no lock held; the cookie is the door's and
 * is not touched by the host after this. */
void WkNdisDoorSendDone(PVOID cookie, ULONG generation, ULONG status);
void WkNdisDoorRequestDone(PVOID cookie, ULONG generation, ULONG status, const VOID *data, ULONG done, ULONG needed);
/* Whether a door's send or request, taken by the host and not yet given to
 * the miniport, is still of its session's epoch: the host asks before it
 * gives one, and settles one that is not as aborted instead (section 3.3,
 * "The send fence"). */
BOOLEAN WkNdisDoorCurrent(PVOID cookie, ULONG generation);
/* A frame (frame nonzero) or a status the host had no memory to keep: the
 * session counts it lost (any IRQL up to DISPATCH_LEVEL, no lock held). */
void WkNdisDoorLost(struct _WKN_ADAPTER *a, BOOLEAN frame);

/* wkndis.c's, called by the door with its own lock held and an adapter it
 * was told is ready and not yet withdrawn: WKN_PENDING (the completion above
 * follows) or a final status (none follows). A set's data and a frame are
 * copied before the call returns; a query's answer comes with its
 * completion. */
ULONG WkNdisDoorRequest(struct _WKN_ADAPTER *a, ULONG generation, BOOLEAN set, ULONG oid, const VOID *data,
    ULONG length, PVOID cookie);
ULONG WkNdisDoorSend(struct _WKN_ADAPTER *a, ULONG generation, const UCHAR *frame, ULONG length, PVOID cookie);
/* The session's requests queued and not yet given, taken back (up to max,
 * their cookies in cookies): at a new epoch and at the session's end. */
ULONG WkNdisDoorPurge(struct _WKN_ADAPTER *a, ULONG generation, PVOID *cookies, ULONG max);
/* The adapter's admission as a new session starts with it: WKN_WPA_LIVE,
 * WKN_WPA_IN_RESET or WKN_WPA_RESET_DEAD (wknwpa.h). A protocol binding
 * keeps it across sessions, so that a reset begun, or failed, before a
 * session opens holds for it. The door's lock is held. */
ULONG WkNdisDoorAdmission(struct _WKN_ADAPTER *a);

#endif
