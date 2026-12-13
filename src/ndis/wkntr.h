/* The translators' shared part (design record 0030, sections 3.7 to 3.9):
 * one translator instance's side of the host interface (wkndisif.h), what
 * it answers the system's NDIS for itself, and what it keeps for an adapter
 * withdrawn and given back. Plain C over the caller's records with no
 * kernel or NDIS call, so that the build host's test (qa/wkntr_test.c) reads
 * the same code as WKNDIS3.SYS and WKNDIS31.SYS: every call into the system
 * goes through the instance's WKT_SYS, which each translator fills with its
 * own NDIS's routines.
 *
 * The translator answers the system's NDIS at once and never leaves a
 * request, a send or a transfer pending with it (question 274): queries are
 * answered from what the instance holds, sets kept and passed to the host,
 * sends copied by the host before the call returns (question 275). What the
 * host gives the translator later (received frames, status indications, a
 * reset's end, the room to send again) is kept by the instance and given to
 * the system's NDIS by WkTrDrain, which the translator runs from a timer of
 * its own NDIS, in the context that NDIS gives its drivers' timers
 * (question 276).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNTR_H
#define WINWDM_WKNTR_H

#include "ndispure.h"
#include "wkndisif.h"

/* NDIS status values beyond ndispure.h's, from the Windows 2000 DDK's ndis.h. */
#define WKT_INVALID_LENGTH   0xC0010014UL
#define WKT_INVALID_DATA     0xC0010015UL
#define WKT_INVALID_OID      0xC0010017UL

/* The OIDs the translator answers or passes, from the Windows 2000 DDK's ntddndis.h. */
#define WKT_OID_GEN_SUPPORTED_LIST          0x00010101UL
#define WKT_OID_GEN_HARDWARE_STATUS         0x00010102UL
#define WKT_OID_GEN_MEDIA_SUPPORTED         0x00010103UL
#define WKT_OID_GEN_MEDIA_IN_USE            0x00010104UL
#define WKT_OID_GEN_MAXIMUM_LOOKAHEAD       0x00010105UL
#define WKT_OID_GEN_MAXIMUM_FRAME_SIZE      0x00010106UL
#define WKT_OID_GEN_LINK_SPEED              0x00010107UL
#define WKT_OID_GEN_TRANSMIT_BUFFER_SPACE   0x00010108UL
#define WKT_OID_GEN_RECEIVE_BUFFER_SPACE    0x00010109UL
#define WKT_OID_GEN_TRANSMIT_BLOCK_SIZE     0x0001010AUL
#define WKT_OID_GEN_RECEIVE_BLOCK_SIZE      0x0001010BUL
#define WKT_OID_GEN_VENDOR_ID               0x0001010CUL
#define WKT_OID_GEN_VENDOR_DESCRIPTION      0x0001010DUL
#define WKT_OID_GEN_CURRENT_PACKET_FILTER   0x0001010EUL
#define WKT_OID_GEN_CURRENT_LOOKAHEAD       0x0001010FUL
#define WKT_OID_GEN_DRIVER_VERSION          0x00010110UL
#define WKT_OID_GEN_MAXIMUM_TOTAL_SIZE      0x00010111UL
#define WKT_OID_GEN_MAC_OPTIONS             0x00010113UL
#define WKT_OID_GEN_MEDIA_CONNECT_STATUS    0x00010114UL
#define WKT_OID_GEN_MAXIMUM_SEND_PACKETS    0x00010115UL
#define WKT_OID_GEN_XMIT_OK                 0x00020101UL
#define WKT_OID_GEN_RCV_OK                  0x00020102UL
#define WKT_OID_GEN_XMIT_ERROR              0x00020103UL
#define WKT_OID_GEN_RCV_ERROR               0x00020104UL
#define WKT_OID_GEN_RCV_NO_BUFFER           0x00020105UL
#define WKT_OID_802_3_PERMANENT_ADDRESS     0x01010101UL
#define WKT_OID_802_3_CURRENT_ADDRESS       0x01010102UL
#define WKT_OID_802_3_MULTICAST_LIST        0x01010103UL
#define WKT_OID_802_3_MAXIMUM_LIST_SIZE     0x01010104UL
#define WKT_OID_802_3_RCV_ERROR_ALIGNMENT   0x01020101UL
#define WKT_OID_802_3_XMIT_ONE_COLLISION    0x01020102UL
#define WKT_OID_802_3_XMIT_MORE_COLLISIONS  0x01020103UL

/* NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA, _RECEIVE_SERIALIZED,
 * _TRANSFERS_NOT_PEND and _NO_LOOPBACK (ntddndis.h). */
#define WKT_MAC_OPTIONS 0x0000000FUL

#define WKT_ETH_HEADER     14U
#define WKT_ETH_DATA_MAX   1500U
#define WKT_ETH_FRAME_MAX  1514U
#define WKT_MULTICAST_MAX  32U           /* the host keeps 32 for a replay (record 0030, section 3.4b) */
#define WKT_RING           16U           /* frames and statuses kept for WkTrDrain */
#define WKT_SEND_LIMIT     16U           /* sends given to the host and not yet done */
#define WKT_SLOTS          12U           /* the instance's own requests to the host at once */
#define WKT_SLOT_DATA      (WKT_MULTICAST_MAX * 6U)
#define WKT_PUMP_SHARE     4U            /* requests one issuer gives before leaving the rest to WkTrDrain */

/* What the instance needs of its system. Lock and Unlock guard the
 * instance's record (an NDIS spin lock of the translator); every other
 * routine is called with it released. Kick asks for WkTrDrain to be run
 * soon in the system's timer context; FindHost and Sleep are called only at
 * PASSIVE_LEVEL, from WkTrStart and WkTrStop. */
typedef struct {
    void *Context;
    void (*Lock)(void *context);
    void (*Unlock)(void *context);
    void (*Kick)(void *context);
    /* The host's table, or 0 when there is none yet; ReleaseHost lets it go. */
    const WKN_HOST_INTERFACE *(*FindHost)(void *context);
    void (*ReleaseHost)(void *context);
    void (*Sleep)(void *context, unsigned ms);
    /* From WkTrDrain: a whole frame (WkTrCurrent names it during the call),
     * the end of a run of frames, a status, a reset's end, room to send. */
    void (*Indicate)(void *context, const unsigned char *frame, unsigned length);
    void (*IndicateComplete)(void *context);
    void (*Status)(void *context, unsigned long status);
    void (*ResetDone)(void *context, unsigned long status);
    void (*SendResources)(void *context);
} WKT_SYS;

enum { WKT_IDLE, WKT_BOUND, WKT_ORPHAN, WKT_STOPPED };
enum { WKT_SLOT_FREE, WKT_SLOT_QUERY, WKT_SLOT_SET };
enum { WKT_RX_FRAME, WKT_RX_STATUS };
enum { WKT_OID_IDLE, WKT_OID_ISSUING, WKT_OID_PENDING, WKT_OID_DONE };

#define WKT_OID_LIST_BYTES 4096U
#define WKT_OID_DISCOVERY_MS 1000U

/* One request of the instance's own to the host: a query of the start or
 * of a return, or a set passed on. It is free again only once both the call
 * that gave it has returned and, for a pending one, its RequestDone has
 * come, so that the host's buffer is never reused while the host holds it;
 * an answer is kept only for the claim (Generation) that asked it. */
typedef struct {
    struct WKT *Owner;
    unsigned char Kind;
    unsigned char Issuing;               /* the call to the host not yet returned */
    unsigned char Done;                  /* its RequestDone came while Issuing */
    unsigned long Generation;
    unsigned long Oid;
    unsigned long Length;
    unsigned char Data[WKT_SLOT_DATA];
} WKT_SLOT;

typedef struct {
    unsigned char Kind;
    unsigned short Length;
    unsigned long Status;
    unsigned char Frame[WKT_ETH_FRAME_MAX];
} WKT_ENTRY;

typedef struct WKT_OID_REQUEST WKT_OID_REQUEST;

/* Present only for the NT miniport. The MAC's native ABI cannot use it. */
typedef struct {
    WKT_SLOT ListSlot;
    unsigned char ListData[WKT_OID_LIST_BYTES];
    unsigned ListCount;
    unsigned long List[WKT_OID_LIST_BYTES / 4];

    unsigned char Phase, Issuing, Set;
    unsigned long Status, Done, Needed;
    size_t Sequence;
    unsigned long *SystemDone, *SystemNeeded;
    void (*DiscoveryTimer)(void *context);
    unsigned char Reconnecting, ReconnectMedia;
    void (*Complete)(void *context, int set, unsigned long status);
    void *SystemBuffer;
    WKT_OID_REQUEST *Requests;
    void *(*Allocate)(unsigned long size);
    void (*Free)(void *buffer, unsigned long size);
} WKT_OIDS;

typedef struct WKT {
    const WKT_SYS *Sys;
    const WKN_HOST_INTERFACE *Host;
    WKN_CLIENT Client;
    int Id;
    void *Handle;                        /* the host's, while bound */
    unsigned long Generation;            /* moved at each Withdrawn */
    unsigned char State;
    unsigned char Open;                  /* the system's NDIS takes indications */
    unsigned char EverClaimed;           /* a claim was made: the host may have called Kick */
    unsigned SysMajor, SysMinor;         /* the system's NDIS, as detected (question 277) */
    /* what the adapter answered, kept for the queries and an orphan */
    unsigned char Permanent[6], Current[6];
    unsigned long LinkSpeed, FrameSize, Connected;
    unsigned char HavePermanent, HaveCurrent;
    /* what the system set, kept and given back to an adapter returned (question 278) */
    unsigned long Filter, Lookahead, MulticastLength;
    unsigned char Multicast[WKT_MULTICAST_MAX * 6];
    unsigned char FilterSet, LookaheadSet, MulticastSet;
    /* What the instance still has to give the host, one bit each (WKT_DUE_):
     * the three settings, then the five answers it asks; given in that
     * order by one issuer at a time (Pumping), each with its value as it is
     * when it is given, and kept marked while no request of its own is free.
     * Sweep: the marks of the round being given, each given once in it
     * before marks made since; PumpDue: the rest of a round left to
     * WkTrDrain once an issuer has given its share (WKT_PUMP_SHARE). */
    unsigned short Due, Sweep;
    unsigned char Pumping, PumpDue;
    WKT_OIDS *Oids;
    /* counters, the instance's own */
    unsigned long XmitOk, XmitError, RcvOk, RcvError, RcvNoBuffer;
    /* sends */
    unsigned Outstanding;
    unsigned char Refused;               /* NDIS_STATUS_RESOURCES given: tell when there is room */
    /* what WkTrDrain gives the system */
    WKT_ENTRY Ring[WKT_RING];
    unsigned RingHead, RingCount;
    unsigned char ResourcesDue, ResetDue, ResetOwned, Draining, DrainAgain;
    /* a change of the media state that found the ring full: the state as it
     * then is given once the ring has room, never dropped (question 286) */
    unsigned char MediaLate;
    /* a reset whose call to the host has not returned, and a ResetDone or
     * withdrawal that came meanwhile, taken only if the call answers pending */
    unsigned char ResetIssuing, ResetEarly;
    unsigned long ResetStatus, ResetEarlyStatus;
    const unsigned char *CurrentFrame;   /* during Indicate */
    unsigned CurrentLength;
    WKT_SLOT Slot[WKT_SLOTS];
} WKT;

/* The record made ready; id is the instance's (nonzero). sysMajor and
 * sysMinor: the system's NDIS version as the translator detected it. */
void WkTrInit(WKT *t, const WKT_SYS *sys, int id, unsigned sysMajor, unsigned sysMinor);
/* At PASSIVE_LEVEL, from the translator's initialization: waits up to
 * waitSeconds for the host and an adapter to claim, by number when
 * hasNumber (record 0030, section 3.8), then asks the adapter's addresses,
 * speed, frame size and media state. WKN_SUCCESS with the instance bound,
 * or WKN_ADAPTER_NOT_FOUND. */
unsigned long WkTrStart(WKT *t, int hasNumber, unsigned number, unsigned waitSeconds);
/* The system's NDIS may now be given indications: WkTrDrain gives what is
 * kept. */
void WkTrOpen(WKT *t);
void WkTrOidDiscoveryTimeout(WKT *t);
/* At PASSIVE_LEVEL, from the translator's halt: the instance released;
 * no callback of the host runs or comes after it returns, and WkTrDrain
 * gives nothing more. */
void WkTrStop(WKT *t);

unsigned long WkTrQuery(WKT *t, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *written, unsigned long *needed);
unsigned long WkTrForwardOid(WKT *t, int set, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *done, unsigned long *needed);
unsigned long WkTrSet(WKT *t, unsigned long oid, const void *buffer, unsigned long length,
    unsigned long *read, unsigned long *needed);
/* A frame: WKN_SUCCESS once the host has its copy, WKN_RESOURCES (the
 * system told by SendResources when there is room), or WKN_FAILURE. */
unsigned long WkTrSend(WKT *t, const WKN_PIECE *pieces, unsigned count, void *binding);
void WkTrCancelBinding(WKT *t, void *binding);
/* A reset: WKN_SUCCESS, or WKN_PENDING with ResetDone to follow. */
unsigned long WkTrReset(WKT *t);
/* Gives the system what is kept, and the host what an issuer left to it;
 * run from the translator's timer. */
void WkTrDrain(WKT *t);
/* The frame being indicated (during Indicate), for the transfer handler:
 * copies at most length bytes from offset past the header into out, the
 * count copied. */
unsigned WkTrTransfer(WKT *t, unsigned offset, unsigned char *out, unsigned length);

#endif
