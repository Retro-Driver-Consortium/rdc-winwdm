/* wkn6wglue.h - the NDIS 6 layer's glue to the Native 802.11 face
 * (design record 0115, sections 3.1 to 3.7), its pure part: the state the
 * layer keeps for one Native 802.11 adapter, the upper NDIS 5.1 OID
 * dispatcher, the request pump's next and done, the status intake and the
 * upward indications, and the frame calls the packet paths make.
 *
 * It calls nothing and takes no lock: the layer (src/ndis/wkn6core.c and
 * wkn6nbl.c, built with WKN6_NATIVE_WIFI) holds its lock around every call
 * and issues the requests. Buffers are written at the x86 offsets of the
 * kit's headers, as wkn6wifi.c writes them; src/qa/wkn6wglue_test.c tests
 * it on the build host.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6WGLUE_H
#define WKN6WGLUE_H

#include "wkn6wifi.h"

/* NDIS 5 OIDs the face answers or forwards (ntddndis.h of WDK 7.1). */
#define WK6W_OID_GEN_SUPPORTED_LIST         0x00010101u
#define WK6W_OID_GEN_MEDIA_CONNECT_STATUS   0x00010114u
#define WK6W_OID_GEN_PHYSICAL_MEDIUM        0x00010202u
#define WK6W_OID_802_3_MULTICAST_LIST       0x01010103u
#define WK6W_OID_802_11_BSSID               0x0D010101u
#define WK6W_OID_802_11_SSID                0x0D010102u
#define WK6W_OID_802_11_NETWORK_TYPE_IN_USE 0x0D010204u
#define WK6W_OID_802_11_RSSI                0x0D010206u
#define WK6W_OID_802_11_INFRASTRUCTURE_MODE 0x0D010108u
#define WK6W_OID_802_11_SUPPORTED_RATES     0x0D01020Eu
#define WK6W_OID_802_11_CONFIGURATION       0x0D010211u
#define WK6W_OID_802_11_ADD_WEP             0x0D010113u
#define WK6W_OID_802_11_REMOVE_WEP          0x0D010114u
#define WK6W_OID_802_11_DISASSOCIATE        0x0D010115u
#define WK6W_OID_802_11_POWER_MODE          0x0D010216u
#define WK6W_OID_802_11_BSSID_LIST          0x0D010217u
#define WK6W_OID_802_11_AUTHENTICATION_MODE 0x0D010118u
#define WK6W_OID_802_11_PRIVACY_FILTER      0x0D010119u
#define WK6W_OID_802_11_BSSID_LIST_SCAN     0x0D01011Au
#define WK6W_OID_802_11_ENCRYPTION_STATUS   0x0D01011Bu
#define WK6W_OID_802_11_RELOAD_DEFAULTS     0x0D01011Cu
#define WK6W_OID_802_11_ADD_KEY             0x0D01011Du
#define WK6W_OID_802_11_REMOVE_KEY          0x0D01011Eu
#define WK6W_OID_802_11_ASSOCIATION_INFORMATION 0x0D01011Fu
#define WK6W_OID_802_11_TEST                0x0D010120u
#define WK6W_OID_802_11_CAPABILITY          0x0D010122u
#define WK6W_OID_802_11_PMKID               0x0D010123u

/* Upward NDIS 5 statuses (ndis.h of the 2000 DDK). */
#define WK6W_STATUS_MEDIA_CONNECT           0x4001000Bu
#define WK6W_STATUS_MEDIA_DISCONNECT        0x4001000Cu
#define WK6W_STATUS_MEDIA_SPECIFIC          0x40010012u
#define WK6W_INVALID_OID                    0xC0010017u
#define WK6W_STATUS_TKIPMIC_FAILURE         0x40030009u
#define WK6W_STATUS_PMKID_CANDIDATE_LIST    0x4003000Au
#define WK6W_STATUS_LINK_QUALITY            0x4003000Cu
#define WK6W_STATUS_BUFFER_OVERFLOW         0x80000005u

/* NdisMediaStateConnected 0, NdisMediaStateDisconnected 1. */
#define WK6W_MEDIA_CONNECTED                0u
#define WK6W_MEDIA_DISCONNECTED             1u
/* NdisPhysicalMediumWirelessLan. */
#define WK6W_PHYSICAL_WIRELESS_LAN          1u
/* The NDIS 5 packet filter bits that have an 802.11 data equivalent
 * (windot11.h: NDIS_PACKET_TYPE_802_11_*_DATA are the same values):
 * directed, multicast, all multicast, broadcast, promiscuous. */
#define WK6W_FILTER_DATA_BITS               0x0000002Fu

#define WK6W_BSS_CACHE      16384u          /* one DOT11_BYTE_ARRAY of BSS entries */
#define WK6W_ASSOC_MAX      1024u           /* association completion parameters kept */
#define WK6W_CURRENT_MAX    1024u           /* the associated AP's BSS entry kept */
#define WK6W_FORWARD_DATA   512u
#define WK6W_IND_DATA       128u
#define WK6W_IND_QUEUE      16u
#define WK6W_PAIRS          16u
#define WK6W_PMKIDS         16u
#define WK6W_ENCAPS         8u

/* Upper OID results. */
#define WK6W_NOT_OURS       0               /* the layer's own answer (record 0085) */
#define WK6W_ANSWERED       1               /* *status is final */
#define WK6W_FORWARD        2               /* send *forward to the image, then Wk6wForwardDone */
#define WK6W_HOLD           3               /* *status SUCCESS and *done final, but the upper set
                                             * completes only once Wk6wHeldReady says so */

/* The longest an SSID set that started a connect is held (Wk6wHeldReady):
 * on the real RTL8821CU under Server 2003 x64 the media connect came 3.4
 * to 6.7 seconds after Wireless Zero Configuration's set (record 0115,
 * section 3.4), so 15 seconds leaves a wide margin. */
#define WK6W_HOLD_MS        15000u

/* The longest a pairwise key waits for the EAPOL sends still with the image
 * (Wk6wKeyHold): the 4-way handshake's message 4 goes out before the key
 * that would encrypt it, and a send the image never completes delays the
 * key by this much at most, plus the time to the next look (a send's
 * completion or the hang check) (record 0115, section 3.6). */
#define WK6W_KEY_WAIT_MS    1500u

/* Pump kinds. */
#define WK6W_PUMP_NONE      0
#define WK6W_PUMP_CTL       1               /* the controller's head request */
#define WK6W_PUMP_BSS       2               /* the BSS list refresh (ENUM_BSS_LIST, method) */
#define WK6W_PUMP_KEYID     3               /* a default key id owed after a forwarded key */

typedef struct WK6W_REQUEST {
    WKNW_U32 Oid, Type, Length;             /* Type: WKNW_REQ_SET or WKNW_REQ_METHOD */
    WKNW_U32 OutLength;                     /* a method request's output capacity */
    WKNW_U32 Upper;                         /* the upper OID a forward came from */
    WKNW_U32 UpperLength;                   /* its buffer's length, read whole on success */
    int KeyId;                              /* a default key id to set after it, or -1 */
    WKNW_U32 Epoch;                         /* a forward's association instance (WK6_WIFI.Epoch) */
    int KeyWait;                            /* a pairwise key waiting for EAPOL sends (Wk6wKeyHold) */
    WKNW_U32 KeyWaitAt;                     /* the clock when it began to wait */
    WKNW_U8 Data[WK6W_FORWARD_DATA];
} WK6W_REQUEST;

typedef struct WK6W_INDICATION {
    WKNW_U32 Code, Length;
    WKNW_U8 Data[WK6W_IND_DATA];
} WK6W_INDICATION;

typedef struct WK6_WIFI {
    WKNW_CTL Ctl;
    WKNW_U32 PmkidCache;                    /* DOT11_EXTSTA_ATTRIBUTES.uPMKIDCacheSize */
    WKNW_U32 PairCount;
    WKNW_U32 Pairs[WK6W_PAIRS][2];          /* infrastructure unicast DOT11_AUTH_CIPHER_PAIRs */
    WKNW_U32 MediaStatus;
    int PairwiseKey;                        /* a key-mapping key is set for this association */
    WKNW_U32 Epoch;                         /* the association instance: counts each one published or lost */
    int BssRefresh, BssIssued;              /* pending and issued refresh reasons */
    int ScanOut;                            /* a scan of the face's own awaits its confirm */
    int ScanSent;                           /* that scan has gone to the image (its confirm's wait counts) */
    int ScanAsked;                          /* that scan is one the upper asked for (a scan set, or a list
                                             * read that prompted one), not the first list's after a
                                             * bring-up or a reset */
    int ScanWanted;                         /* a scan asked for (upper scan, list read), not yet queued */
    int ScanEver;                           /* ScanAt holds the last scan's time */
    int ScanFirst;                          /* the ask is the first list's after a reset: due at once */
    int ScanConnectedUpper;                 /* a pending or queued upper ask made while connected */
    WKNW_U32 Now;                           /* latest low 32 bits of system uptime in milliseconds */
    WKNW_U32 ScanAt;                        /* when the face's last scan went to the image */
    WKNW_U32 ScanWantAt;                    /* when a scan was last asked for */
    int BssRefreshedEver;                   /* a scan refresh whose age has yet to reach the ceiling */
    WKNW_U32 BssRefreshedAt;                /* when the last scan refresh replaced the cache */
    int BssTriedEver;                       /* a connected upper scan whose retry window is still open */
    WKNW_U32 BssTriedAt;                    /* when that scan went to the image */
    int TrafficRecent;                      /* LastTrafficAt has yet to expire on the periodic clock */
    WKNW_U32 DiagScanCache, DiagScanLink, DiagBssSample, DiagBssCount;
    WKNW_U32 LastTrafficAt;                 /* last send or receive, or the association's start */
    WKNW_U32 BssLength;                     /* bytes of Bss in use (0: never read) */
    WKNW_U8 Bss[WK6W_BSS_CACHE];            /* the last ENUM_BSS_LIST answer */
    WKNW_U8 BssWork[WK6W_BSS_CACHE];        /* the image writes here while a refresh is out */
    WKNW_U32 CurrentLength;                 /* 0: none kept */
    WKNW_U8 Current[WK6W_CURRENT_MAX];      /* the associated AP's DOT11_BSS_ENTRY, from a list that held it */
    WKNW_U32 AssocLength;
    WKNW_U8 Assoc[WK6W_ASSOC_MAX];          /* the last successful association completion */
    WKNW_U32 EncapCount;
    WKNW_ENCAP Encap[WK6W_ENCAPS];
    /* the latest association completion, published with the BSSID when the
     * controller connects or reconnects */
    WKNW_U32 StagedLength;                  /* 0: none kept (failed, or too large) */
    WKNW_U8 Staged[WK6W_ASSOC_MAX];
    WKNW_U32 StagedEncapCount;
    WKNW_ENCAP StagedEncap[WK6W_ENCAPS];
    int RssiValid;
    WKNW_U32 Rssi;                          /* LONG, from a receive context */
    WKNW_U32 PowerMode;                     /* the NDIS 5.1 value last set */
    WKNW_U32 PmkidLength;
    WKNW_U8 Pmkid[8 + WK6W_PMKIDS * 22];    /* the NDIS_802_11_PMKID last set */
    WK6W_REQUEST Pump;                      /* the request the pump has out */
    int PumpKind;
#ifdef WKN6_TRACE
    WKNW_U32 TracePumpIssueMs;
#endif
    WKNW_U32 ExtraCount;
    WKNW_U32 ExtraKeyId[4];                 /* default key ids owed after a forwarded key */
    WK6W_INDICATION Ind[WK6W_IND_QUEUE];
    unsigned IndCount;
    int Held;                               /* an SSID set answered WK6W_HOLD, not yet dropped */
    WKNW_U32 HoldAt;                        /* the clock when it was held */
    WKNW_U32 EapolPending;                  /* EAPOL sends given to the image, not yet completed */
} WK6_WIFI;

/* The adapter's address and what its Native 802.11 attributes say; the
 * pairs are the ExtSTA attributes' infrastructure unicast list, copied. */
void Wk6wInit(WK6_WIFI *w, const WKNW_U8 mac[6], WKNW_U32 pmkidCache,
    const WKNW_U32 (*pairs)[2], WKNW_U32 pairCount);
/* The image's PHYs from its Native 802.11 attributes: count, and whether
 * each one's hardware and software radio states are both on. */
void Wk6wPhys(WK6_WIFI *w, WKNW_U32 count, const int *on);
/* The layer samples the low 32 bits of system uptime in milliseconds before
 * time-dependent calls. While started it must call Wk6wClock at least once
 * every 30 seconds to age scan refreshes, scan attempts and traffic.
 * Returns 1 when the controller has requests for the pump. A held SSID set's
 * time is read by Wk6wHeldReady against the latest clock sample. */
#define WK6W_CLOCK_MAX_SECONDS 30u
int Wk6wClock(WK6_WIFI *w, WKNW_U32 now);
/* The image reported its link down across a reset of the image. */
void Wk6wLinkLost(WK6_WIFI *w);
/* The bring-up of record 0115, section 3.4 queued; the pump then runs. */
void Wk6wBringUp(WK6_WIFI *w);
int Wk6wOwnsOid(WKNW_U32 oid);
/* True when a mandatory bring-up request failed: initialize fails. */
int Wk6wFailed(const WK6_WIFI *w);

/* An upper NDIS 5 query (set 0) or set (set 1) on the caller's buffer.
 * WK6W_ANSWERED: *status, and *done (bytes written or read) and *needed.
 * WK6W_FORWARD: *forward holds the image request; the upper request
 * completes with what Wk6wForwardDone returns. WK6W_HOLD: as WK6W_ANSWERED,
 * the completion held (Wk6wHeldReady). *kick is set when the
 * controller has requests for the pump. */
int Wk6wUpper(WK6_WIFI *w, WKNW_U32 oid, int set, WKNW_U8 *buffer, WKNW_U32 length,
    WKNW_U32 *done, WKNW_U32 *needed, WKNW_U32 *status, WK6W_REQUEST *forward, int *kick);
/* WK6W_HOLD: an OID_802_11_SSID set of an available network, not the
 * wildcard, that leaves a connect under way or pending (record 0115,
 * section 3.4). Wireless Zero Configuration gives the SSID 2 seconds from
 * the set's completion, and the image may take longer than that to
 * associate, so the layer completes the set (with the status and count
 * Wk6wUpper gave) only once Wk6wHeldReady is true: the connect has ended,
 * connected or not, or WK6W_HOLD_MS have passed; a connect's media connect
 * is queued as an indication by then and goes up first. Wk6wHeldDrop when
 * the set is completed or aborted (a reset, a halt). */
int Wk6wHeldReady(const WK6_WIFI *w);
void Wk6wHeldDrop(WK6_WIFI *w);
/* The image's answer to a forward; returns the upper status and sets the
 * upper byte counts (a success reads the upper buffer whole). */
#ifdef WKN6_TRACE
void Wk6wTraceKeyRequest(const WK6W_REQUEST *);
#endif
WKNW_U32 Wk6wForwardDone(WK6_WIFI *w, const WK6W_REQUEST *forward, WKNW_U32 status,
    WKNW_U32 *done, WKNW_U32 *needed);
/* The OIDs the face adds to OID_GEN_SUPPORTED_LIST; returns the count
 * written (out NULL: the count). */
unsigned Wk6wSupportedOids(WKNW_U32 *out, unsigned capacity);

/* The pump: the next request to issue (copied into w->Pump; BSS refresh
 * buffers are w->BssWork), or WK6W_PUMP_NONE; then its completion with
 * the bytes the image wrote. */
int Wk6wPumpNext(WK6_WIFI *w);
#ifdef WKN6_TRACE
void Wk6wTracePumpIssue(WK6_WIFI *w);
void Wk6wTracePumpComplete(const WK6_WIFI *w, WKNW_U32 status);
#endif
/* True when Wk6wPumpNext would give a request now: the layer schedules its
 * pump on it without taking one. */
int Wk6wPumpReady(const WK6_WIFI *w);
/* Returns the request's status as the face took it: a reset's is the
 * ndisStatus of its DOT11_STATUS_RESET_CONFIRM (a failed initialize's
 * status); a default key id's sets the replayed transmit key only once the
 * image has taken it. */
WKNW_U32 Wk6wPumpDone(WK6_WIFI *w, WKNW_U32 status, WKNW_U32 written);

/* A Native 802.11 status from the image (true for the 40030000h range). */
int Wk6wIsDot11Status(WKNW_U32 code);
void Wk6wStatus(WK6_WIFI *w, WKNW_U32 code, const WKNW_U8 *buffer, WKNW_U32 length);
/* The next upward indication, or 0 (copied into *out). */
int Wk6wIndication(WK6_WIFI *w, WK6W_INDICATION *out);

/* The send conversion's inputs, taken under the lock. */
typedef struct WK6W_SEND {
    WKNW_U8 Bssid[6];
    int Ibss, PairwiseKey;
    WKNW_U32 EncapCount;
    WKNW_ENCAP Encap[WK6W_ENCAPS];
} WK6W_SEND;
void Wk6wSendParameters(const WK6_WIFI *w, WK6W_SEND *p);
/* An Ethernet frame to an MSDU and its DOT11_EXTSTA_SEND_CONTEXT; the
 * MSDU's length, or 0 to fail the send. */
size_t Wk6wSend(const WK6W_SEND *p, const WKNW_U8 *eth, size_t length, WKNW_U8 *out,
    size_t capacity, WKNW_U8 context[WKNW_SEND_CONTEXT_SIZE]);
/* Under the lock: an EAPOL send counted when its send parameters are taken
 * (so before it can reach the image), and again when the image completes it
 * or it fails before reaching it. Wk6wEapolDone returns 1 when none is left
 * out. */
void Wk6wEapolIssued(WK6_WIFI *w);
int Wk6wEapolDone(WK6_WIFI *w);
/* Under the lock, with the clock sampled, before a forward goes to the
 * image: 1 while a pairwise key's forward (OID_DOT11_CIPHER_KEY_MAPPING_KEY
 * from OID_802_11_ADD_KEY, not a delete) must wait, because EAPOL sends are
 * still with the image, for at most WK6W_KEY_WAIT_MS from its first ask; 0
 * when it goes now. Any other forward never waits. Wk6wKeyHeld reads the
 * same answer for a forward already waiting, changing nothing. */
int Wk6wKeyHold(WK6_WIFI *w, WK6W_REQUEST *f);
int Wk6wKeyHeld(const WK6_WIFI *w, const WK6W_REQUEST *f);
/* An indicated MSDU to an Ethernet frame in place (WKNW_RX_ results);
 * *transmitter gets the MSDU's address 2 first (zero when it is short).
 * It reads no state, so the caller converts outside the lock. */
int Wk6wReceive(WKNW_U8 *frame, size_t length, size_t *written, WKNW_U8 transmitter[6]);

/* The caller holds the face's lock and has sampled its clock. */
void Wk6wNoteTraffic(WK6_WIFI *w);
/* A received frame's DOT11_EXTSTA_RECV_CONTEXT (lRSSI at 20): kept as
 * OID_802_11_RSSI's answer when it came from the associated BSS. */
void Wk6wNoteRssi(WK6_WIFI *w, const WKNW_U8 transmitter[6], const WKNW_U8 *context,
    size_t contextLength);

#endif
