/* The supplicant's door (design record 0036, section 3.3): the controls a
 * Win32 program sends to the door of WKNDIS.SYS (\\.\WKNWPA on NT 3.1 to
 * 4.0, through \\.\WDMKIT's gateway on Windows 95), of WKNWPAP.SYS on
 * Windows 2000 (\\.\WKNWPA) and of WKNWPA.VXD on Windows 98 and ME
 * (\\.\WKNWPA.VXD), and their structures. One set of controls for the three
 * doors. Plain C types only, so that a Win32 compiler, the NT drivers and the
 * VxD all take it.
 *
 * Every control's output starts with a WKN_WPA_REPLY. A control the door
 * understood completes with success and says how it went in Result; only an
 * input or output buffer too short for the control's own structure fails the
 * call itself.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNWPAIF_H
#define WINWDM_WKNWPAIF_H

/* The native Windows type is 32 bits at both pointer widths. The LP64
 * dispatch model uses the corresponding 32-bit host type. */
#ifdef WKN_WPA_HOST_LLP64
typedef unsigned int WKN_WPA_ULONG;
#else
typedef unsigned long WKN_WPA_ULONG;
#endif

/* Device type 8339h, METHOD_BUFFERED, FILE_ANY_ACCESS, functions from 900h:
 * not 8337h, which the gateway keeps for its own controls (wk_gate.h), so
 * that on Windows 95 every control below passes to the door. */
#define WKN_WPA_DEVICE_TYPE   0x8339UL
#define WKN_WPA_BASE          0x83392400UL
#define WKN_WPA_LIST          (WKN_WPA_BASE + 0x00UL)
#define WKN_WPA_OPEN          (WKN_WPA_BASE + 0x04UL)
#define WKN_WPA_ATTACH        (WKN_WPA_BASE + 0x08UL)
#define WKN_WPA_QUERY         (WKN_WPA_BASE + 0x0CUL)
#define WKN_WPA_SET           (WKN_WPA_BASE + 0x10UL)
#define WKN_WPA_SEND          (WKN_WPA_BASE + 0x14UL)
#define WKN_WPA_WAIT          (WKN_WPA_BASE + 0x18UL)
#define WKN_WPA_EPOCH         (WKN_WPA_BASE + 0x1CUL)
#define WKN_WPA_BINDING       (WKN_WPA_BASE + 0x20UL)   /* the XP family: which interface a binding is */
#define WKN_WPA_HOLDING       (WKN_WPA_BASE + 0x24UL)   /* the session's binding now; holds it at each return */
#define WKN_WPA_RESUME        (WKN_WPA_BASE + 0x28UL)   /* a returned binding verified: writes admitted again */

#define WKN_WPA_LEVEL         1UL           /* WKN_WPA_LIST_REPLY.Level */
#define WKN_WPA_MAX_OID_DATA  0x10000UL     /* a query's or a set's buffer (section 3.3) */
#define WKN_WPA_MAX_FRAME     1514UL        /* an Ethernet frame without its checksum */
#define WKN_WPA_MIN_FRAME     14UL
#define WKN_WPA_MAX_STATUS    512UL         /* a status's buffer kept, the rest marked truncated */
#define WKN_WPA_QUEUE         32UL          /* frames and statuses a session keeps */
#define WKN_WPA_MAX_ADAPTERS  8UL
#define WKN_WPA_WAIT_MS       1000UL        /* the longest a Wait blocks */
#define WKN_WPA_VXD_TIMEOUT_MS 5000UL       /* the VxD door's limit on a pending query or send */
/* The VxD door's limit on a pending set: twice the longest the NDIS 6 face
 * holds an SSID set that starts a connect (WK6W_HOLD_MS, 15 seconds, record
 * 0115, section 3.4), so that the set returns with the connect, as on the
 * NT doors, which set no limit (record 0036, section 3.3). The check that
 * it stays above the hold is in src/qa/wkn6wglue_test.c, not here. */
#define WKN_WPA_VXD_SET_TIMEOUT_MS 30000UL
#define WKN_WPA_SETUP_OID_MS  5000UL         /* limit on a pending interface setup OID */
#define WKN_WPA_DESCRIPTION   128UL         /* OID_GEN_VENDOR_DESCRIPTION kept, with its NUL */
#define WKN_WPA_ETHERTYPE     0x888EUL      /* NDIS_ETH_TYPE_802_1X */
#define WKN_WPA_NAME          40UL          /* a binding's interface GUID, "{...}", with its NUL */

/* WKN_WPA_REPLY.Result */
#define WKN_WPA_OK            0UL
#define WKN_WPA_NDIS          1UL           /* the miniport answered: NdisStatus says how */
#define WKN_WPA_BAD_REQUEST   2UL           /* a field out of range */
#define WKN_WPA_REFUSED       3UL           /* an OID or a direction the door does not pass, a frame not EAPOL */
#define WKN_WPA_NO_ADAPTER    4UL
#define WKN_WPA_IN_USE        5UL           /* the adapter has a session already */
#define WKN_WPA_NO_SESSION    6UL           /* the handle has none, or the token is not one */
#define WKN_WPA_WITHDRAWN     7UL           /* the adapter is gone; the session waits for its return */
#define WKN_WPA_RESETTING     8UL           /* retry after the reset's end */
#define WKN_WPA_EPOCH_ENDED   9UL           /* the control's epoch is not the session's */
#define WKN_WPA_EARLIER_FAILED 10UL         /* a send of this epoch failed: no set is given in it */
#define WKN_WPA_TIMED_OUT     11UL          /* the door reached its deadline */
#define WKN_WPA_ENDED         12UL          /* the session ended */
#define WKN_WPA_NONE          13UL          /* Wait: nothing within its time */
#define WKN_WPA_RESOURCES     14UL
#define WKN_WPA_DENIED        15UL          /* the caller lacks SeTcbPrivilege (NT family) */
#define WKN_WPA_WRONG_HANDLE  16UL          /* a control on the handle of the other kind */
#define WKN_WPA_PROBING       17UL          /* HOLDING, RESUME: the binding's address not known yet; ask again */

typedef struct {
    WKN_WPA_ULONG Result;
    WKN_WPA_ULONG NdisStatus;               /* WKN_WPA_NDIS: the miniport's status */
    WKN_WPA_ULONG Epoch;                    /* the session's current epoch, 0 when none */
    WKN_WPA_ULONG Reserved;
} WKN_WPA_REPLY;

/* WKN_WPA_ADAPTER.Wireless: from its answer to OID_802_11_BSSID or
 * OID_802_11_SSID (section 3.3) */
#define WKN_WPA_UNKNOWN       0UL
#define WKN_WPA_YES           1UL
#define WKN_WPA_NO            2UL

/* WKN_WPA_ADAPTER.Flags */
#define WKN_WPA_ADAPTER_SESSION 0x00000001UL /* a session holds it */

typedef struct {
    WKN_WPA_ULONG Number;                   /* what WKN_WPA_OPEN_REQUEST.Adapter names */
    WKN_WPA_ULONG Wireless;
    WKN_WPA_ULONG Flags;
    unsigned char Permanent[6];
    unsigned char Current[6];
    char Description[WKN_WPA_DESCRIPTION];  /* NUL-ended, "" when not answered */
} WKN_WPA_ADAPTER;

/* LIST (any handle, or a handle with no session): Count records follow,
 * those of the adapters ready now, as many as fit; Total says how many. */
typedef struct {
    WKN_WPA_REPLY Reply;
    WKN_WPA_ULONG Level;
    WKN_WPA_ULONG Total;
    WKN_WPA_ULONG Count;
    WKN_WPA_ULONG Reserved;
} WKN_WPA_LIST_REPLY;

/* OPEN (a fresh handle): the session of one adapter, the handle its control
 * handle. ATTACH (a second fresh handle): Token names the session, the
 * handle becomes its event handle. */
typedef struct {
    WKN_WPA_ULONG Adapter;
} WKN_WPA_OPEN_REQUEST;

typedef struct {
    WKN_WPA_REPLY Reply;
    WKN_WPA_ULONG Token;
    unsigned char Current[6];
    unsigned char Permanent[6];
} WKN_WPA_OPEN_REPLY;

typedef struct {
    WKN_WPA_ULONG Token;
} WKN_WPA_ATTACH_REQUEST;

/* QUERY and SET (the control handle): Reserved can request a bounded
 * interface setup OID. Older doors ignore it. Length bytes follow the header in a
 * set's input and a query's output. */
#define WKN_WPA_OID_SETUP     1UL

typedef struct {
    WKN_WPA_ULONG Epoch;
    WKN_WPA_ULONG Oid;
    WKN_WPA_ULONG Length;
    WKN_WPA_ULONG Reserved;
} WKN_WPA_OID_REQUEST;

typedef struct {
    WKN_WPA_REPLY Reply;
    WKN_WPA_ULONG Done;                     /* bytes written or read */
    WKN_WPA_ULONG Needed;                   /* bytes the miniport needs, when too short */
} WKN_WPA_OID_REPLY;

/* SEND (the control handle): Length bytes of one frame follow. */
typedef struct {
    WKN_WPA_ULONG Epoch;
    WKN_WPA_ULONG Length;
} WKN_WPA_SEND_REQUEST;

typedef struct {
    WKN_WPA_REPLY Reply;
    WKN_WPA_ULONG Sequence;                 /* the frame's number in its epoch, from 1 */
    WKN_WPA_ULONG Reserved;
} WKN_WPA_SEND_REPLY;

/* EPOCH (the control handle): no input; the new epoch in Reply.Epoch. */

/* BINDING (any handle; design record 0036, section 3.11): the interface GUID
 * of the binding of one adapter of the list, as the system named the adapter
 * when it bound the door ("\Device\{GUID}"), so that the supplicant asks
 * Wireless Zero Configuration about that interface and no other. Result
 * WKN_WPA_OK with Name, the 38 characters "{XXXXXXXX-XXXX-XXXX-XXXX-
 * XXXXXXXXXXXX}" and a NUL; WKN_WPA_NO_ADAPTER for a number not in the list;
 * WKN_WPA_REFUSED where the door has no such name (the host's door, a name
 * that is not a GUID's). A door before this control answers it as an invalid
 * parameter, which the supplicant takes as no name. */
typedef struct {
    WKN_WPA_ULONG Adapter;
} WKN_WPA_BINDING_REQUEST;

typedef struct {
    WKN_WPA_REPLY Reply;
    char Name[WKN_WPA_NAME];
} WKN_WPA_BINDING_REPLY;

/* HOLDING (the control handle; record 0036, section 3.11): the binding the
 * session holds now, as the door gave it back at a return (it gives a
 * session back to a binding of the same permanent address, which may be
 * another card's): its number in the list, its generation (moving at each
 * binding, never 0), its current address, its interface GUID ("" when the
 * door has none) and whether its writes are held. The first HOLDING of a
 * session makes it a held session: at each return of its adapter its sets
 * and frames are refused (WKN_WPA_WITHDRAWN) until RESUME names that
 * binding's generation, so that nothing reaches a returned binding before
 * the client has asked about it. WKN_WPA_WITHDRAWN while the session has no
 * binding. RESUME (the control handle): Generation of a HOLDING answer;
 * WKN_WPA_OK when it is still the session's binding, its writes admitted
 * again, else WKN_WPA_WITHDRAWN and they stay held. A door before these
 * controls fails them as invalid parameters. */
#define WKN_WPA_HOLDING_HELD  0x00000001UL

typedef struct {
    WKN_WPA_REPLY Reply;
    WKN_WPA_ULONG Adapter;
    WKN_WPA_ULONG Generation;
    WKN_WPA_ULONG Flags;
    unsigned char Current[6];
    unsigned char Reserved[2];
    char Name[WKN_WPA_NAME];
} WKN_WPA_HOLDING_REPLY;

typedef struct {
    WKN_WPA_ULONG Generation;
} WKN_WPA_RESUME_REQUEST;

/* WAIT (the event handle): one event; Length bytes of a frame or a
 * status's buffer follow. */
#define WKN_WPA_EVENT_STATE   1UL
#define WKN_WPA_EVENT_FRAME   2UL
#define WKN_WPA_EVENT_STATUS  3UL

/* WKN_WPA_EVENT.State: Connected and Withdrawn are the state now; the
 * others are latched since the last state event (section 3.3, question 488),
 * so that a withdrawal and a return between two Waits are both told. */
#define WKN_WPA_STATE_CONNECTED   0x00000001UL
#define WKN_WPA_STATE_WITHDRAWN   0x00000002UL /* withdrawn now */
#define WKN_WPA_STATE_RETURNED    0x00000004UL
#define WKN_WPA_STATE_RESET_BEGUN 0x00000008UL
#define WKN_WPA_STATE_RESET_ENDED 0x00000010UL
#define WKN_WPA_STATE_RESET_FAILED 0x00000020UL
#define WKN_WPA_STATE_ASSOC_LOST  0x00000040UL
#define WKN_WPA_STATE_MEDIA_CHANGED 0x00000080UL
#define WKN_WPA_STATE_WAS_WITHDRAWN 0x00000100UL
#define WKN_WPA_STATE_LATCHED     0x000001FCUL

typedef struct {
    WKN_WPA_REPLY Reply;
    WKN_WPA_ULONG Kind;
    WKN_WPA_ULONG State;                    /* WKN_WPA_EVENT_STATE */
    WKN_WPA_ULONG LostFrames;               /* WKN_WPA_EVENT_STATE */
    WKN_WPA_ULONG LostStatuses;             /* WKN_WPA_EVENT_STATE */
    WKN_WPA_ULONG Status;                   /* WKN_WPA_EVENT_STATUS: the NDIS status */
    WKN_WPA_ULONG Length;                   /* bytes following */
    WKN_WPA_ULONG Truncated;                /* WKN_WPA_EVENT_STATUS: the buffer was longer */
    WKN_WPA_ULONG Reserved;
} WKN_WPA_EVENT;

#define WKN_WPA_EVENT_MAX (sizeof(WKN_WPA_EVENT) + WKN_WPA_MAX_FRAME)

#endif
