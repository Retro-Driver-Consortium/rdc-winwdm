/* wkn6wglue.c - the NDIS 6 layer's glue to the Native 802.11 face, its pure
 * part (wkn6wglue.h; design record 0115, sections 3.2 to 3.7).
 *
 * NDIS 5.1 layouts are those of WDK 7.1's ntddndis.h on x86, as
 * src/qa/wkwltest/wkwlpure.c writes them: NDIS_802_11_SSID (SsidLength,
 * then 32 bytes), NDIS_802_11_CAPABILITY (Length, Version, NoOfPMKIDs,
 * NoOfAuthEncryptPairsSupported, then AuthenticationMode and
 * EncryptionStatus pairs), NDIS_802_11_PMKID (Length, BSSIDInfoCount, then
 * BSSID and PMKID, 22 bytes each), NDIS_802_11_STATUS_INDICATION
 * (StatusType) followed by NDIS_802_11_AUTHENTICATION_REQUEST (Length,
 * Bssid at 4, Flags at 12) or NDIS_802_11_PMKID_CANDIDATE_LIST (Version,
 * NumCandidates, then BSSID and Flags at 8, 12 bytes each). The DOT11
 * forms are windot11.h's of WDK 8.1 on x86: DOT11_PMKID_LIST (a list
 * header, then BSSID, PMKID and uFlags at 24, 28 bytes each),
 * DOT11_TKIPMIC_FAILURE_PARAMETERS (bDefaultKeyFailure at 4, uKeyIndex at
 * 8, PeerMac at 12), DOT11_PMKID_CANDIDATE_LIST_PARAMETERS
 * (uCandidateListSize at 4, uCandidateListOffset at 8; DOT11_BSSID_CANDIDATE
 * BSSID and uFlags at 8), DOT11_ASSOCIATION_COMPLETION_PARAMETERS
 * (uEncapTableOffset at 80, uEncapTableSize at 84, the table's length in
 * bytes), DOT11_ENCAP_ENTRY (usEtherType in network order, usEncapType: 4
 * bytes), DOT11_STATUS_INDICATION (uStatusType, ndisStatus at 4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6wglue.h"
#include "wkn6trace.h"

#define BSS_REFRESH_ASSOC   1
#define BSS_REFRESH_SCAN    2

#define SSID_STRUCT         36u
#define CAPABILITY_FIXED    16u
#define PMKID_FIXED         8u
#define PMKID_ENTRY         22u
#define DOT11_PMKID_ENTRY   28u
#define LIST_HEADER         12u
#define BSSID_EX_FIXED      116u
#define ASSOC_ENCAP_END     88u
#define CANDIDATE           12u
#define BSS_ENTRY_FIXED     64u
#define ENCAP_ENTRY         4u
#define STATUS_RESET_CONFIRM 4u             /* DOT11_STATUS_RESET_CONFIRM */
#define RESET_TYPE_PHY_AND_MAC 3u           /* dot11_reset_type_phy_and_mac, the request's own */
#define KEY_PAIRWISE        0x40000000u
#define KEY_TRANSMIT        0x80000000u

static void copyBytes(WKNW_U8 *out, const WKNW_U8 *in, size_t bytes)
{
    while (bytes--) *out++ = *in++;
}

static void clearBytes(WKNW_U8 *out, size_t bytes)
{
    while (bytes--) *out++ = 0;
}

static int sameBytes(const WKNW_U8 *a, const WKNW_U8 *b, size_t bytes)
{
    while (bytes--) if (*a++ != *b++) return 0;
    return 1;
}

static WKNW_U32 get16(const WKNW_U8 *p)
{
    return (WKNW_U32)(p[0] | (p[1] << 8));
}

static WKNW_U32 get32(const WKNW_U8 *p)
{
    return get16(p) | (get16(p + 2) << 16);
}

static WKNW_U32 getBe16(const WKNW_U8 *p)
{
    return (WKNW_U32)((p[0] << 8) | p[1]);
}

static void put16(WKNW_U8 *p, WKNW_U32 v)
{
    p[0] = (WKNW_U8)v;
    p[1] = (WKNW_U8)(v >> 8);
}

static void put32(WKNW_U8 *p, WKNW_U32 v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

static int isBroadcast(const WKNW_U8 *mac)
{
    unsigned i;
    for (i = 0; i < WKNW_MAC; i++) if (mac[i] != 0xFF) return 0;
    return 1;
}

static void indicate(WK6_WIFI *w, WKNW_U32 code, const WKNW_U8 *data, WKNW_U32 length)
{
    WK6W_INDICATION *ind;
    unsigned i, j;
    if (length > WK6W_IND_DATA) return;
    if (w->IndCount >= WK6W_IND_QUEUE) {
        /* full: a media connect or disconnect takes the place of the oldest
         * media-specific indication; a media-specific one is dropped */
        if (code == WK6W_STATUS_MEDIA_SPECIFIC) return;
        for (i = 0; i < w->IndCount && w->Ind[i].Code != WK6W_STATUS_MEDIA_SPECIFIC; i++) ;
        if (i == w->IndCount) i = w->IndCount - 1;      /* all media statuses: the last is superseded */
        for (j = i + 1; j < w->IndCount; j++) w->Ind[j - 1] = w->Ind[j];
        w->IndCount--;
    }
    ind = &w->Ind[w->IndCount++];
    ind->Code = code;
    ind->Length = length;
    if (length) copyBytes(ind->Data, data, length);
}

/* The controller's connect and disconnect, as NDIS 5 media statuses: only
 * a change is indicated, and a new association starts with no key. */
static void publishAssociation(WK6_WIFI *w);

/* A default key id owed after a forwarded key goes out only once the
 * controller is quiet: a connect built meanwhile (an SSID set waiting behind
 * the key, a pending connect after a reset) would send the id of before
 * ahead of its connect request and the new one after it. The newest owed id
 * goes in the sequence instead, asked for (it becomes the replayed one only
 * once the image takes it), and none is owed after it. */
static void carryKeyId(WK6_WIFI *w)
{
    if (!w->ExtraCount || w->Ctl.State != WKNW_CONNECTING || w->Ctl.ConnectIssued) return;
    w->Ctl.WepTransmitAsked = (int)w->ExtraKeyId[w->ExtraCount - 1];
    w->ExtraCount = 0;
    WkNwCtlRebuildConnect(&w->Ctl);
}

static void pullController(WK6_WIFI *w)
{
    unsigned what;
    /* An unsent scan waits while the station is busy. Its ask keeps the
     * same time so the usual pacing applies when the station is free. */
    if (w->ScanOut && !w->ScanSent && !WkNwCtlScanAllowed(&w->Ctl) && WkNwCtlDropScans(&w->Ctl)) {
        w->Ctl.ScanDropped = 0;
        w->ScanOut = 0;
        w->ScanWanted = 1;
    }
    carryKeyId(w);
    if (w->Ctl.ScanDropped) {
        /* a scan dropped unsent never confirms: none of the face's is out,
         * unless a scan request is still out at the image */
        w->Ctl.ScanDropped = 0;
        if (!(w->Ctl.Count && w->Ctl.HeadIssued &&
                w->Ctl.Queue[w->Ctl.Head].Oid == WKNW_OID_DOT11_SCAN_REQUEST))
            w->ScanOut = w->ScanConnectedUpper = 0;
    }
    while ((what = WkNwCtlIndication(&w->Ctl)) != 0) {
        if (what == WKNW_IND_CONNECT) {
            publishAssociation(w);
            if (w->MediaStatus != WK6W_MEDIA_CONNECTED) {
                w->MediaStatus = WK6W_MEDIA_CONNECTED;
                indicate(w, WK6W_STATUS_MEDIA_CONNECT, NULL, 0);
            }
        } else if (what == WKNW_IND_RECONNECT) {
            /* a roam's new association: its keys are set anew, so the old
             * pairwise key goes and MEDIA_CONNECT goes up again, with the new
             * BSSID, association information and encapsulation */
            publishAssociation(w);
            w->MediaStatus = WK6W_MEDIA_CONNECTED;
            indicate(w, WK6W_STATUS_MEDIA_CONNECT, NULL, 0);
        } else if (what == WKNW_IND_DISCONNECT) {
            w->Epoch++;                     /* a key request of the lost association counts no more */
            w->ScanConnectedUpper = 0;
            w->PairwiseKey = 0;
            w->RssiValid = 0;
            w->EncapCount = 0;
            if (w->MediaStatus != WK6W_MEDIA_DISCONNECTED) {
                w->MediaStatus = WK6W_MEDIA_DISCONNECTED;
                indicate(w, WK6W_STATUS_MEDIA_DISCONNECT, NULL, 0);
            }
        }
    }
}

void Wk6wInit(WK6_WIFI *w, const WKNW_U8 mac[6], WKNW_U32 pmkidCache,
    const WKNW_U32 (*pairs)[2], WKNW_U32 pairCount)
{
    WKNW_U32 i;
    clearBytes((WKNW_U8 *)w, sizeof *w);
    WkNwCtlInit(&w->Ctl, mac);
    w->MediaStatus = WK6W_MEDIA_DISCONNECTED;
    w->PmkidCache = pmkidCache;
    if (pairCount > WK6W_PAIRS) pairCount = WK6W_PAIRS;
    for (i = 0; pairs && i < pairCount; i++) {
        w->Pairs[i][0] = pairs[i][0];
        w->Pairs[i][1] = pairs[i][1];
    }
    w->PairCount = pairs ? pairCount : 0;
}

void Wk6wPhys(WK6_WIFI *w, WKNW_U32 count, const int *on)
{
    WKNW_U32 i, seen[2] = { 0, 0 }, off[2] = { 0, 0 };
    if (count > 64) count = 64;
    for (i = 0; i < count; i++) {
        seen[i >> 5] |= 1u << (i & 31u);
        if (!on[i]) off[i >> 5] |= 1u << (i & 31u);
    }
    WkNwCtlPhys(&w->Ctl, seen, off);
}

void Wk6wLinkLost(WK6_WIFI *w)
{
    w->ScanConnectedUpper = 0;
    WkNwCtlLinkLost(&w->Ctl);
    pullController(w);
}

void Wk6wBringUp(WK6_WIFI *w)
{
    WK6_WIFI_TRACE("supported list face oid count", Wk6wSupportedOids(NULL, 0));
    w->ScanOut = w->ScanSent = w->ScanWanted = w->ScanFirst = w->ScanConnectedUpper = 0;
    /* Keep the cached list available while the first scan is owed. */
    w->BssRefresh = 0;
    w->BssRefreshedEver = 0;
    w->BssTriedEver = 0;
    w->TrafficRecent = 0;
    WkNwCtlBringUp(&w->Ctl);
    pullController(w);
}

int Wk6wFailed(const WK6_WIFI *w)
{
    return w->Ctl.InitFailed;
}

static int associated(const WK6_WIFI *w)
{
    return w->Ctl.Associated && (w->Ctl.State == WKNW_CONNECTED || w->Ctl.State == WKNW_ROAMING);
}

/* The associated BSS's NDIS_WLAN_BSSID_EX fixed part, from the cache. */
static int associatedEntry(const WK6_WIFI *w, WKNW_U8 out[BSSID_EX_FIXED])
{
    return associated(w) && w->BssLength && WkNwBssFind(w->Bss, w->BssLength, w->Ctl.Bssid, out);
}

static WKNW_U32 answer(const void *source, WKNW_U32 bytes, WKNW_U8 *buffer, WKNW_U32 length,
    WKNW_U32 *done, WKNW_U32 *needed)
{
    if (length < bytes) {
        *needed = bytes;
        return WKNW_BUFFER_TOO_SHORT;
    }
    copyBytes(buffer, source, bytes);
    *done = bytes;
    return WKNW_SUCCESS;
}

static WKNW_U32 answer32(WKNW_U32 value, WKNW_U8 *buffer, WKNW_U32 length, WKNW_U32 *done,
    WKNW_U32 *needed)
{
    WKNW_U8 b[4];
    put32(b, value);
    return answer(b, 4, buffer, length, done, needed);
}

/* NDIS_802_11_ENCRYPTION_STATUS as a query answers it: the key-absent
 * form (enabled + 1 for WEP's 0, + 1 for TKIP's 4 and AES's 6) while no
 * key is set, and Ndis802_11EncryptionNotSupported (3) for a cipher no
 * infrastructure pair of the image names. */
static WKNW_U32 encryptionStatus(const WK6_WIFI *w)
{
    WKNW_U32 enc = w->Ctl.Latch.Encryption, want, i, keyed;
    unsigned k;
    if (enc == WKNW_ENC_NONE) return enc;
    want = enc == WKNW_ENC_TKIP ? WKNW_DOT11_CIPHER_TKIP :
        enc == WKNW_ENC_CCMP ? WKNW_DOT11_CIPHER_CCMP : 0xFFFFFFFFu;
    if (w->PairCount) {
        for (i = 0; i < w->PairCount; i++) {
            WKNW_U32 c = w->Pairs[i][1];
            if (c == want || (want == 0xFFFFFFFFu &&
                    (c == WKNW_DOT11_CIPHER_WEP || c == WKNW_DOT11_CIPHER_WEP40 ||
                     c == WKNW_DOT11_CIPHER_WEP104)))
                break;
        }
        if (i == w->PairCount) return 3;
    }
    if (enc == WKNW_ENC_WEP) {
        keyed = 0;
        for (k = 0; k < WKNW_WEP_KEYS; k++) if (w->Ctl.Wep[k].Length) keyed = 1;
        return keyed || associated(w) ? WKNW_ENC_WEP : 2u;
    }
    return w->PairwiseKey ? enc : enc + 1u;
}

static WKNW_U32 ndisAuth(WKNW_U32 dot11)
{
    switch (dot11) {
    case WKNW_DOT11_AUTH_OPEN:      return WKNW_AUTH_OPEN;
    case WKNW_DOT11_AUTH_SHARED:    return WKNW_AUTH_SHARED;
    case WKNW_DOT11_AUTH_WPA:       return WKNW_AUTH_WPA;
    case WKNW_DOT11_AUTH_WPA_PSK:   return WKNW_AUTH_WPAPSK;
    case WKNW_DOT11_AUTH_WPA_NONE:  return WKNW_AUTH_WPANONE;
    case WKNW_DOT11_AUTH_RSNA:      return WKNW_AUTH_WPA2;
    case WKNW_DOT11_AUTH_RSNA_PSK:  return WKNW_AUTH_WPA2PSK;
    }
    return 0xFFFFFFFFu;
}

static WKNW_U32 ndisCipher(WKNW_U32 dot11)
{
    switch (dot11) {
    case WKNW_DOT11_CIPHER_NONE:    return WKNW_ENC_NONE;
    case WKNW_DOT11_CIPHER_WEP:
    case WKNW_DOT11_CIPHER_WEP40:
    case WKNW_DOT11_CIPHER_WEP104:  return WKNW_ENC_WEP;
    case WKNW_DOT11_CIPHER_TKIP:    return WKNW_ENC_TKIP;
    case WKNW_DOT11_CIPHER_CCMP:    return WKNW_ENC_CCMP;
    }
    return 0xFFFFFFFFu;
}

/* OID_802_11_CAPABILITY from the ExtSTA attributes' pairs, each pair once. */
static WKNW_U32 capability(const WK6_WIFI *w, WKNW_U8 *buffer, WKNW_U32 length,
    WKNW_U32 *done, WKNW_U32 *needed)
{
    WKNW_U32 pairs[WK6W_PAIRS][2], count = 0, i, j, size, pmkids;
    for (i = 0; i < w->PairCount; i++) {
        WKNW_U32 a = ndisAuth(w->Pairs[i][0]), c = ndisCipher(w->Pairs[i][1]);
        if (a == 0xFFFFFFFFu || c == 0xFFFFFFFFu) continue;
        /* The legacy pairs describe unicast support. */
        if (c == WKNW_ENC_TKIP || a == WKNW_AUTH_WPANONE) continue;
        for (j = 0; j < count && (pairs[j][0] != a || pairs[j][1] != c); j++) ;
        if (j < count) continue;
        pairs[count][0] = a;
        pairs[count][1] = c;
        count++;
    }
    size = CAPABILITY_FIXED + 8u * count;
    if (length < size) {
        *needed = size;
        return WKNW_BUFFER_TOO_SHORT;
    }
    /* NDIS 5.1 allows 3 to 16 PMKIDs; an image with fewer offers none */
    pmkids = w->PmkidCache < 3 ? 0 : w->PmkidCache > WK6W_PMKIDS ? WK6W_PMKIDS : w->PmkidCache;
    put32(buffer, size);
    put32(buffer + 4, 2);
    put32(buffer + 8, pmkids);
    put32(buffer + 12, count);
    for (i = 0; i < count; i++) {
        put32(buffer + CAPABILITY_FIXED + 8 * i, pairs[i][0]);
        put32(buffer + CAPABILITY_FIXED + 8 * i + 4, pairs[i][1]);
    }
    *done = size;
    return WKNW_SUCCESS;
}

/* An XP 802.11 driver scans by itself, and Wireless Zero Configuration and
 * the BSSID list's other readers count on it; a Native 802.11 image scans
 * only when asked (the RTL8821CU on XP listed nothing until asked). The face
 * scans once INIT is reached (the first list), then when asked (an upper
 * scan, or a list read while idle), one scan at a time, and paced (record
 * 0115, section 3.7):
 * - at most one scan a minute, as Windows 7 scans while idle (its traces,
 *   section 3.11): the cache answers in between;
 * - not before a few quiet seconds after the latest ask: Wireless Zero
 *   Configuration reads the list 3 seconds after its scan and sets its SSID
 *   at once, and gives that SSID about 2 seconds to connect; a scan of the
 *   image's then under way is one the connect must end first (on the
 *   MT7612U's emulator reading the image's scan took 30 seconds and the
 *   connect began only when it had left it);
 * - a connect asked for meanwhile takes the ask's place.
 * A confirm that never comes, while idle, is settled by a reset, which ends
 * any scan; the first list follows it. */
#define SCAN_PACE_MS    60000u
#define SCAN_QUIET_MS   6000u
#define SCAN_LOST_MS    120000u
#define SCAN_CONNECTED_MAX_AGE_MS 600000u
#define SCAN_CONNECTED_QUIET_MS    30000u
#define SCAN_CONNECTED_CEILING_MS 1800000u
#define SCAN_CONNECTED_RETRY_MS   600000u

enum {
    SCAN_CACHE_FRESH = -1, SCAN_LINK_ACTIVE = -2,
    SCAN_NO_OTHER_BSS = 3, SCAN_STALE_AND_QUIET = 4, SCAN_STALE_CEILING = 5,
    SCAN_RETRY_WAIT = -6
};

static int connectedScanReason(const WK6_WIFI *w)
{
    WKNW_U32 at, ies;
    if (w->BssTriedEver && w->Now - w->BssTriedAt < SCAN_CONNECTED_RETRY_MS) return SCAN_RETRY_WAIT;
    if (!w->BssRefreshedEver || w->Now - w->BssRefreshedAt >= SCAN_CONNECTED_CEILING_MS)
        return SCAN_STALE_CEILING;
    if (w->Now - w->BssRefreshedAt <= SCAN_CONNECTED_MAX_AGE_MS) return SCAN_CACHE_FRESH;
    for (at = LIST_HEADER; at <= w->BssLength && w->BssLength - at >= BSS_ENTRY_FIXED;
            at += BSS_ENTRY_FIXED + ies) {
        ies = get32(w->Bss + at + 60);
        if (ies > w->BssLength - at - BSS_ENTRY_FIXED) break;
        if (sameBytes(w->Bss + at + 16, w->Ctl.Bssid, WKNW_MAC)) continue;
        if (w->TrafficRecent && w->Now - w->LastTrafficAt < SCAN_CONNECTED_QUIET_MS) return SCAN_LINK_ACTIVE;
        return SCAN_STALE_AND_QUIET;
    }
    return SCAN_NO_OTHER_BSS;
}

static int scanSuppression(const WK6_WIFI *w, int connectedUpper)
{
    int reason;
    if (!connectedUpper || w->ScanFirst || w->Ctl.State != WKNW_CONNECTED || w->Ctl.ConnectOpen)
        return 0;
    reason = connectedScanReason(w);
    return reason < 0 ? -reason : 0;
}

static void countSuppression(WK6_WIFI *w, int reason)
{
    /* The retry wait (6) answers from the cache as a fresh cache does. */
    if (reason == 1 || reason == -SCAN_RETRY_WAIT) ++w->DiagScanCache;
    else if (reason == 2) ++w->DiagScanLink;
}

static int dropSuppressedScan(WK6_WIFI *w, int reason)
{
    if (!reason || (w->ScanOut && w->ScanSent)) return 0;
    /* The controller may already have removed an unsent request. */
    if (w->ScanOut) WkNwCtlDropScans(&w->Ctl);
    w->Ctl.ScanDropped = 0;
    w->ScanOut = w->ScanWanted = w->ScanConnectedUpper = 0;
    countSuppression(w, reason);
    WK6_WIFI_TRACE("scan suppressed while connected", reason);
    return 1;
}

static int queueScan(WK6_WIFI *w)
{
    if (w->ScanOut || w->BssRefresh) return 0;     /* the last scan's list is read first */
    if (!WkNwCtlScan(&w->Ctl)) return 0;
    if (w->ScanFirst || w->Ctl.State != WKNW_CONNECTED) w->ScanConnectedUpper = 0;
    /* its time is taken when it goes to the image (Wk6wPumpNext): a scan
     * dropped unsent paces nothing */
    w->ScanAsked = !w->ScanFirst;
    w->ScanOut = 1;
    w->ScanSent = 0;
    w->ScanWanted = w->ScanFirst = 0;
    return 1;
}

/* An upper scan restarts the quiet seconds (Wireless Zero Configuration
 * sets its SSID 3 seconds after its own scan); a list read only asks, so a
 * reader polling the list cannot hold the scan off for ever. */
static void wantScan(WK6_WIFI *w, int restart)
{
    if (!w->ScanWanted || restart) {
        w->ScanWantAt = w->Now;
        w->ScanConnectedUpper = restart && !w->ScanFirst && w->Ctl.State == WKNW_CONNECTED && !w->Ctl.ConnectOpen;
    }
    w->ScanWanted = 1;
}

/* Connected under WPA or WPA2 with no pairwise key yet: the 4-way
 * handshake is under way. */
static int handshakeOpen(const WK6_WIFI *w)
{
    WKNW_U32 auth = w->Ctl.Latch.Auth;
    return w->Ctl.State == WKNW_CONNECTED && !w->PairwiseKey &&
        (auth == WKNW_AUTH_WPA || auth == WKNW_AUTH_WPAPSK || auth == WKNW_AUTH_WPA2 ||
         auth == WKNW_AUTH_WPA2PSK);
}

/* Returns 1 when a request was queued. */
static int scanDue(WK6_WIFI *w)
{
    if (w->ScanOut) {
        if (!w->ScanSent && dropSuppressedScan(w, scanSuppression(w, w->ScanConnectedUpper))) return 0;
        /* settled only by a reset, so that a late confirm is never taken
         * for a later scan's: while idle; elsewhere it stays the face's
         * (the cache answering) until its confirm, a reset or the return
         * to IDLE */
        if (!w->ScanSent || w->Now - w->ScanAt < SCAN_LOST_MS || w->Ctl.State != WKNW_IDLE ||
                !WkNwCtlSettle(&w->Ctl))
            return 0;
        w->ScanOut = w->ScanConnectedUpper = 0;
        w->BssRefresh = 0;
        return 1;
    }
    if (!w->ScanWanted) return 0;
    /* before any list nothing waits on the image, and the first list after
     * a reset is asked for at once: neither is paced */
    if (w->BssLength && !w->ScanFirst && (w->Now - w->ScanWantAt < SCAN_QUIET_MS ||
            (w->ScanEver && w->Now - w->ScanAt < SCAN_PACE_MS)))
        return 0;
    if (dropSuppressedScan(w, scanSuppression(w, w->ScanConnectedUpper))) return 0;
    /* none from a WPA or WPA2 association to its pairwise key: off its
     * channel the image would miss the 4-way handshake's frames and lose
     * the station's own; the ask stays, paced as usual, until the key is
     * set or the association ends (record 0115, section 3.7) */
    if (handshakeOpen(w)) {
        WK6_WIFI_TRACE("scan waits for the pairwise key", 1);
        return 0;
    }
    return queueScan(w);
}

/* A connect under way, or owed to the end of a reset, a disconnect or a
 * radio-off. */
static int connectWanted(const WK6_WIFI *w)
{
    return w->Ctl.State == WKNW_CONNECTING || w->Ctl.ConnectPending;
}

int Wk6wHeldReady(const WK6_WIFI *w)
{
    return w->Held && (!connectWanted(w) || w->Ctl.InitFailed || w->Now - w->HoldAt >= WK6W_HOLD_MS);
}

void Wk6wHeldDrop(WK6_WIFI *w)
{
    w->Held = 0;
}

int Wk6wClock(WK6_WIFI *w, WKNW_U32 now)
{
    w->Now = now;
    /* The periodic clock expires these before a full tick cycle can
     * make their timestamps look recent again. */
    if (w->BssRefreshedEver && now - w->BssRefreshedAt >= SCAN_CONNECTED_CEILING_MS)
        w->BssRefreshedEver = 0;
    if (w->BssTriedEver && now - w->BssTriedAt >= SCAN_CONNECTED_RETRY_MS)
        w->BssTriedEver = 0;
    if (w->TrafficRecent && now - w->LastTrafficAt >= SCAN_CONNECTED_QUIET_MS)
        w->TrafficRecent = 0;
    if (!scanDue(w)) return 0;
    pullController(w);
    return 1;
}

static WKNW_U32 query(WK6_WIFI *w, WKNW_U32 oid, WKNW_U8 *buffer, WKNW_U32 length,
    WKNW_U32 *done, WKNW_U32 *needed, int *kick)
{
    WKNW_U8 entry[BSSID_EX_FIXED], ssid[SSID_STRUCT];
    size_t bytes;
    WKNW_U32 status;

    switch (oid) {
    case WK6W_OID_GEN_MEDIA_CONNECT_STATUS:
        return answer32(w->MediaStatus, buffer, length, done, needed);
    case WK6W_OID_GEN_PHYSICAL_MEDIUM:
        return answer32(WK6W_PHYSICAL_WIRELESS_LAN, buffer, length, done, needed);
    case WK6W_OID_802_11_BSSID:
        if (!associated(w)) return WKNW_ADAPTER_NOT_READY;
        return answer(w->Ctl.Bssid, WKNW_MAC, buffer, length, done, needed);
    case WK6W_OID_802_11_SSID:
        clearBytes(ssid, sizeof ssid);
        if (w->Ctl.Latch.SsidLength) {
            put32(ssid, w->Ctl.Latch.SsidLength);
            copyBytes(ssid + 4, w->Ctl.Latch.Ssid, w->Ctl.Latch.SsidLength);
        } else if (associatedEntry(w, entry)) {
            copyBytes(ssid, entry + 12, SSID_STRUCT);
        }
        WK6_WIFI_TRACE("query ssid length", get32(ssid));
        return answer(ssid, SSID_STRUCT, buffer, length, done, needed);
    case WK6W_OID_802_11_INFRASTRUCTURE_MODE:
        /* the mode in use while associated (auto names none) */
        if (associatedEntry(w, entry)) return answer(entry + 92, 4, buffer, length, done, needed);
        return answer32(w->Ctl.Latch.Infrastructure, buffer, length, done, needed);
    case WK6W_OID_802_11_AUTHENTICATION_MODE:
        return answer32(w->Ctl.Latch.Auth, buffer, length, done, needed);
    case WK6W_OID_802_11_ENCRYPTION_STATUS:
        return answer32(encryptionStatus(w), buffer, length, done, needed);
    case WK6W_OID_802_11_PRIVACY_FILTER:
        return answer32(w->Ctl.Latch.PrivacyFilter, buffer, length, done, needed);
    case WK6W_OID_802_11_POWER_MODE:
        return answer32(w->PowerMode, buffer, length, done, needed);
    case WK6W_OID_802_11_BSSID_LIST:
        if (w->Ctl.State == WKNW_IDLE && !w->ScanOut && !w->BssRefresh) wantScan(w, 0);
        if (scanDue(w)) *kick = 1;
        /* no entries yet, or the radio off (NDIS 5.1: none while it is off) */
        WK6_WIFI_TRACE("bss cache bytes", w->BssLength);
        WK6_WIFI_TRACE("bss radio off", WkNwCtlRadioOff(&w->Ctl));
        WK6_WIFI_TRACE("scan wanted", w->ScanWanted);
        WK6_WIFI_TRACE("scan outstanding", w->ScanOut);
        WK6_WIFI_TRACE("bss refresh pending", w->BssRefresh);
        if (!w->BssLength || WkNwCtlRadioOff(&w->Ctl)) {
            status = answer32(0, buffer, length, done, needed);
            WK6_WIFI_TRACE("bss returned bytes", *done);
            WK6_WIFI_TRACE("bss returned entries", 0);
            return status;
        }
        status = WkNwBssList(w->Bss, w->BssLength, buffer, length, &bytes);
        if (status == WKNW_SUCCESS) *done = (WKNW_U32)bytes;
        else if (status == WKNW_BUFFER_TOO_SHORT) *needed = (WKNW_U32)bytes;
        return status;
    case WK6W_OID_802_11_ASSOCIATION_INFORMATION:
        if (!w->AssocLength) return WKNW_ADAPTER_NOT_READY;
        status = WkNwAssociationInfo(w->Assoc, w->AssocLength, buffer, length, &bytes);
        if (status == WKNW_SUCCESS) *done = (WKNW_U32)bytes;
        else if (status == WKNW_BUFFER_TOO_SHORT) *needed = (WKNW_U32)bytes;
        return status;
    case WK6W_OID_802_11_RSSI:
        if (associated(w) && w->RssiValid) return answer32(w->Rssi, buffer, length, done, needed);
        if (!associatedEntry(w, entry)) return WKNW_ADAPTER_NOT_READY;
        return answer(entry + 52, 4, buffer, length, done, needed);
    case WK6W_OID_802_11_NETWORK_TYPE_IN_USE:
        if (!associatedEntry(w, entry)) return WKNW_ADAPTER_NOT_READY;
        return answer(entry + 56, 4, buffer, length, done, needed);
    case WK6W_OID_802_11_CONFIGURATION:
        if (!associatedEntry(w, entry)) return WKNW_ADAPTER_NOT_READY;
        return answer(entry + 60, 32, buffer, length, done, needed);
    case WK6W_OID_802_11_SUPPORTED_RATES:
        /* NDIS_802_11_RATES (8 bytes) or NDIS_802_11_RATES_EX (16) */
        if (!associatedEntry(w, entry)) return WKNW_ADAPTER_NOT_READY;
        return answer(entry + 96, length >= 16 ? 16u : 8u, buffer, length, done, needed);
    case WK6W_OID_802_11_CAPABILITY:
        return capability(w, buffer, length, done, needed);
    case WK6W_OID_802_11_PMKID:
        if (!w->PmkidLength) {
            WKNW_U8 empty[PMKID_FIXED];
            put32(empty, PMKID_FIXED);
            put32(empty + 4, 0);
            return answer(empty, PMKID_FIXED, buffer, length, done, needed);
        }
        return answer(w->Pmkid, w->PmkidLength, buffer, length, done, needed);
    }
    return WK6W_INVALID_OID;
}

/* The associated BSSID a key naming the broadcast address resolves to, or
 * NULL while there is no valid association (before the first, after a
 * disassociation, inside a roam): such a key names its peer or is refused. */
static const WKNW_U8 *peerOf(const WK6_WIFI *w)
{
    return associated(w) && w->Ctl.State == WKNW_CONNECTED ? w->Ctl.Bssid : NULL;
}

/* A WEP slot emptied: its transmit key id, and any key id still owed for it. */
static void forgetWep(WK6_WIFI *w, WKNW_U32 index)
{
    WKNW_U32 i, j;
    w->Ctl.Wep[index].Length = 0;
    if (w->Ctl.WepTransmit == (int)index) w->Ctl.WepTransmit = -1;
    if (w->Ctl.WepTransmitAsked == (int)index) w->Ctl.WepTransmitAsked = -1;
    for (i = j = 0; i < w->ExtraCount; i++)
        if (w->ExtraKeyId[i] != index) w->ExtraKeyId[j++] = w->ExtraKeyId[i];
    w->ExtraCount = j;
}

/* ExtSTA's OP: the image holds the keys it was given since the connect */
static int inOp(const WKNW_CTL *c)
{
    return c->State == WKNW_CONNECTED || c->State == WKNW_ROAMING || c->State == WKNW_LEAVING ||
        (c->State == WKNW_CONNECTING && c->ConnectIssued);
}

static int forwardKey(WK6W_REQUEST *f, WKNW_U32 upper, WKNW_U32 oid, size_t bytes)
{
    f->UpperLength = 0;
    f->Oid = oid;
    f->Type = WKNW_REQ_SET;
    f->Length = (WKNW_U32)bytes;
    f->OutLength = 0;
    f->Upper = upper;
    f->KeyId = -1;
    f->KeyWait = 0;
    f->KeyWaitAt = 0;
    return WK6W_FORWARD;
}

/* NDIS_802_11_PMKID to DOT11_PMKID_LIST. */
static size_t pmkidList(const WKNW_U8 *in, WKNW_U32 length, WKNW_U8 *out, size_t capacity,
    WKNW_U32 *status)
{
    WKNW_U32 count, i;
    size_t n;
    *status = WKNW_INVALID_LENGTH;
    if (length < PMKID_FIXED) return 0;
    count = get32(in + 4);
    if (count > WK6W_PMKIDS || count > (length - PMKID_FIXED) / PMKID_ENTRY) return 0;
    n = LIST_HEADER + count * DOT11_PMKID_ENTRY;
    if (n < LIST_HEADER + DOT11_PMKID_ENTRY) n = LIST_HEADER + DOT11_PMKID_ENTRY;
    *status = WKNW_BUFFER_TOO_SHORT;
    if (n > capacity) return 0;
    clearBytes(out, n);
    out[0] = 0x80;                          /* NDIS_OBJECT_TYPE_DEFAULT */
    out[1] = 1;                             /* DOT11_PMKID_LIST_REVISION_1 */
    put16(out + 2, LIST_HEADER + DOT11_PMKID_ENTRY);
    put32(out + 4, count);
    put32(out + 8, count);
    for (i = 0; i < count; i++)
        copyBytes(out + LIST_HEADER + i * DOT11_PMKID_ENTRY, in + PMKID_FIXED + i * PMKID_ENTRY,
            PMKID_ENTRY);                   /* BSSID and PMKID; uFlags stays 0 */
    *status = WKNW_SUCCESS;
    return n;
}

/* Connected only to a network of the list last read (the wildcard to any),
 * as Windows 7 connects only to an available network; before any list is
 * read none is available: the face's own scan reads the first one, and an
 * SSID let through then would reset the image and end that scan, so no list
 * would ever be read (the MT7612U's emulator reading on XP, record 0115,
 * section 3.4). */
static int available(const WK6_WIFI *w, const WKNW_U8 *ssid, WKNW_U32 length)
{
    return !length || (w->BssLength && WkNwBssHasSsid(w->Bss, w->BssLength, ssid, length));
}

static WKNW_U32 setOid(WK6_WIFI *w, WKNW_U32 oid, const WKNW_U8 *buffer, WKNW_U32 length,
    WKNW_U32 *done, WKNW_U32 *needed, WK6W_REQUEST *f, int *kick, int *forward, int *hold)
{
    WKNW_U32 v, status, keyOid;
    size_t bytes;
    WKNW_U8 remove[14];

    *forward = *hold = 0;
    switch (oid) {
    case WK6W_OID_802_11_RELOAD_DEFAULTS:
        /* Ndis802_11ReloadWEPKeys (0), or no buffer at all */
        WkNwCtlReloadDefaults(&w->Ctl);
        w->ScanConnectedUpper = 0;
        w->PmkidLength = 0;
        w->ExtraCount = 0;
        *kick = 1;
        *done = length < 4 ? length : 4;
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_SSID: {
        int found;
        if (length < SSID_STRUCT) {
            *needed = SSID_STRUCT;
            return WKNW_INVALID_LENGTH;
        }
        v = get32(buffer);
        if (v > 32) return WKNW_INVALID_DATA;
        found = available(w, buffer + 4, v);
        WK6_WIFI_TRACE("set ssid available", found);
#ifdef WKN6_TRACE
        if (v && v < 32) {
            w->Ctl.TraceSsidMs = (WKNW_U32)WkN6SysTraceTickMs();
            w->Ctl.TraceHasSsid = 1;
            WK6_WIFI_TRACE("real ssid set accepted", 1);
            WK6_WIFI_TRACE("tick ms", w->Ctl.TraceSsidMs);
        }
#endif
        /* a named network in the list is held while its connect runs
         * (Wk6wHeldReady); the wildcard and an unavailable SSID (Wireless
         * Zero Configuration's random one) are answered at once */
        *hold = v && found;
        /* a connect it starts from INIT while a scan the upper asked for (a
         * scan set, or a list read that prompted one) is with the image
         * leads with the reset that ends that scan, not required; the
         * first list's scan after a bring-up or a reset is left to finish
         * (record 0115, section 3.4); the set is held meanwhile */
        w->Ctl.ScanBusy = *hold && w->ScanOut && w->ScanSent && w->ScanAsked;
        WkNwCtlSetSsid(&w->Ctl, buffer + 4, v, found);
        w->Ctl.ScanBusy = 0;
        if (w->Ctl.State == WKNW_CONNECTING)
            w->ScanWanted = w->ScanFirst = w->ScanConnectedUpper = 0;    /* the connect takes a scan's place */
        *kick = 1;
        *done = SSID_STRUCT;
        return WKNW_SUCCESS;
    }
    case WK6W_OID_802_11_BSSID:
        if (length < WKNW_MAC) {
            *needed = WKNW_MAC;
            return WKNW_INVALID_LENGTH;
        }
        copyBytes(w->Ctl.Latch.Bssid, buffer, WKNW_MAC);
        w->Ctl.Latch.BssidSet = !isBroadcast(buffer);
        *done = WKNW_MAC;
        /* NDIS 5.1: the set starts an association attempt (a reassociation
         * to the same AP too): with an SSID set, the connect is built again
         * as its SSID set built it; with none, it is latched only */
        if (w->Ctl.Latch.SsidSet) {
            WKNW_U8 ssid[32];
            v = w->Ctl.Latch.SsidLength;
            copyBytes(ssid, w->Ctl.Latch.Ssid, v);
            /* the SSID set counted as available when it was set, and a
             * BSSID set (a specific AP, or the restriction cleared) stays in
             * that ESS whatever the cache now says */
            WkNwCtlSetSsid(&w->Ctl, ssid, v, 1);
            if (w->Ctl.State == WKNW_CONNECTING)
                w->ScanWanted = w->ScanFirst = w->ScanConnectedUpper = 0;
            *kick = 1;
        }
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_INFRASTRUCTURE_MODE:
    case WK6W_OID_802_11_AUTHENTICATION_MODE:
    case WK6W_OID_802_11_ENCRYPTION_STATUS:
    case WK6W_OID_802_11_PRIVACY_FILTER:
        if (length < 4) {
            *needed = 4;
            return WKNW_INVALID_LENGTH;
        }
        v = get32(buffer);
        *done = 4;
        if (oid == WK6W_OID_802_11_INFRASTRUCTURE_MODE) {
            /* infrastructure only (record 0115, section 3.3) */
            if (v > WKNW_INFRA_AUTO) return WKNW_INVALID_DATA;
            if (v != WKNW_INFRA_BSS) return WKNW_NOT_SUPPORTED;
            w->Ctl.Latch.Infrastructure = v;
        } else if (oid == WK6W_OID_802_11_AUTHENTICATION_MODE) {
            if (v > WKNW_AUTH_WPA2PSK) return WKNW_INVALID_DATA;
            if (v == WKNW_AUTH_WPANONE) return WKNW_NOT_SUPPORTED;    /* an IBSS mode */
            w->Ctl.Latch.Auth = v;
        } else if (oid == WK6W_OID_802_11_ENCRYPTION_STATUS) {
            if (v != WKNW_ENC_WEP && v != WKNW_ENC_NONE && v != WKNW_ENC_TKIP && v != WKNW_ENC_CCMP)
                return WKNW_INVALID_DATA;
            /* TKIP is supported only as a WPA2-PSK group cipher. */
            if (v == WKNW_ENC_TKIP) return WKNW_NOT_SUPPORTED;
            w->Ctl.Latch.Encryption = v;
        } else {
            if (v > 1) return WKNW_INVALID_DATA;
            w->Ctl.Latch.PrivacyFilter = v;
        }
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_BSSID_LIST_SCAN: {
        int connected = w->Ctl.State == WKNW_CONNECTED && !w->Ctl.ConnectOpen;
        /* completed at once, as NDIS 5.1 allows; while the station is busy
         * the cache answers (record 0115, question 872) */
        *done = length;
        if (connected) {
            int reason = scanSuppression(w, 1);
            if (reason) {
                countSuppression(w, reason);
                WK6_WIFI_TRACE("scan suppressed while connected", reason);
                return WKNW_SUCCESS;
            }
            /* Keep a first scan or a scan already owed outside CONNECTED. */
            if (w->ScanFirst || (w->ScanOut && !w->ScanSent && !w->ScanConnectedUpper)) {
                if (w->ScanFirst && scanDue(w)) *kick = 1;
                return WKNW_SUCCESS;
            }
        }
        /* a scan queued but not yet sent (the hang check's, the worker not
         * yet at it) is asked for again: the quiet seconds start over, as
         * Wireless Zero Configuration may set its SSID 3 seconds after this.
         * A list still to be read holds the request, not the renewed ask.
         * Other asks coalesce while a scan is out or its list is still to be read. */
        if (w->ScanOut && !w->ScanSent && WkNwCtlDropScans(&w->Ctl)) {
            pullController(w);
            wantScan(w, 1);
        } else if (!w->ScanOut && !w->BssRefresh) {
            wantScan(w, 1);
        }
        if (scanDue(w)) *kick = 1;
        return WKNW_SUCCESS;
    }
    case WK6W_OID_802_11_DISASSOCIATE:
        WkNwCtlDisassociate(&w->Ctl);
        *kick = 1;
        *done = length;
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_TEST:
        *done = length;
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_ADD_WEP:
        bytes = WkNwAddWep(buffer, length, &keyOid, f->Data, sizeof f->Data, &status);
        if (!bytes) return status;
        v = get32(buffer + 4);
        if (WkNwCtlWep(&w->Ctl, v & 0xFFu, (v & KEY_TRANSMIT) != 0, f->Data, (WKNW_U32)bytes)) {
            /* latched for the next connect (a queued one is rebuilt); a
             * newer transmit choice supersedes key ids still owed for an
             * older one */
            if (v & KEY_TRANSMIT) w->ExtraCount = 0;
            *kick = 1;
            *done = length;
            return WKNW_SUCCESS;
        }
        *forward = forwardKey(f, oid, keyOid, bytes);
        if (v & KEY_TRANSMIT) f->KeyId = (int)(v & 0xFFu);
        /* kept for the next connect once the image has taken it
         * (Wk6wForwardDone): a refused key changes nothing */
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_REMOVE_WEP:
        if (length < 4) {
            *needed = 4;
            return WKNW_INVALID_LENGTH;
        }
        v = get32(buffer);
        if ((v & 0xFFu) >= WKNW_WEP_KEYS) return WKNW_INVALID_DATA;
        /* latched, the key goes now; in OP, once the image has deleted it
         * (Wk6wForwardDone) */
        if (!inOp(&w->Ctl)) forgetWep(w, v & 0xFFu);
        if (w->Ctl.State == WKNW_CONNECTING && !w->Ctl.ConnectIssued) {
            /* the queued connect still carries the key: rebuild it in place */
            WkNwCtlRebuildConnect(&w->Ctl);
            *kick = 1;
        }
        /* the image may still hold the key from an earlier connect */
        put32(remove, 14);
        put32(remove + 4, v & 0xFFu);
        clearBytes(remove + 8, WKNW_MAC);
        bytes = WkNwRemoveKey(remove, sizeof remove, peerOf(w), &keyOid, f->Data, sizeof f->Data, &status);
        if (!bytes) return status;
        *forward = forwardKey(f, oid, keyOid, bytes);
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_ADD_KEY: {
        const WKNW_U8 *peer = peerOf(w);
        /* Only a completed association can supply the negotiated group
         * cipher, with the attempted policy already checked by the controller. */
        int tkipGroup = peer && w->Ctl.AssocKnown && w->Ctl.AssocMulticast == WKNW_DOT11_CIPHER_TKIP;
        bytes = WkNwAddKey(buffer, length, tkipGroup, peer, &keyOid, f->Data,
            sizeof f->Data, &status);
        if (!bytes) return status;
        *forward = forwardKey(f, oid, keyOid, bytes);
        v = get32(buffer + 4);
        /* a transmit WEP key or an IBSS WPA-None group key names the
         * default key id (record 0115, section 3.6) */
        if ((v & KEY_TRANSMIT) && !(v & KEY_PAIRWISE) &&
                (get32(buffer + 8) == 5 || get32(buffer + 8) == 13 ||
                 w->Ctl.Latch.Auth == WKNW_AUTH_WPANONE))
            f->KeyId = (int)(v & 0xFFu);
        return WKNW_SUCCESS;
    }
    case WK6W_OID_802_11_REMOVE_KEY:
#ifdef WKN6_TRACE
        if (length >= 8) {
            WK6_WIFI_TRACE("remove key pairwise", (get32(buffer + 4) & KEY_PAIRWISE) != 0);
            WK6_WIFI_TRACE("remove key index", get32(buffer + 4) & 0xFFu);
        }
#endif
        bytes = WkNwRemoveKey(buffer, length, peerOf(w), &keyOid, f->Data, sizeof f->Data, &status);
        if (!bytes) return status;
        *forward = forwardKey(f, oid, keyOid, bytes);
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_POWER_MODE:
        if (length < 4) {
            *needed = 4;
            return WKNW_INVALID_LENGTH;
        }
        bytes = WkNwBuildPowerMode(get32(buffer), f->Data, sizeof f->Data);
        if (!bytes) return WKNW_INVALID_DATA;
        *forward = forwardKey(f, oid, WKNW_OID_DOT11_POWER_MGMT_REQUEST, bytes);
        return WKNW_SUCCESS;
    case WK6W_OID_802_11_PMKID:
        bytes = pmkidList(buffer, length, f->Data, sizeof f->Data, &status);
        if (!bytes) return status;
        *forward = forwardKey(f, oid, WKNW_OID_DOT11_PMKID_LIST, bytes);
        return WKNW_SUCCESS;
    }
    return WK6W_INVALID_OID;
}

static int ours(WKNW_U32 oid)
{
    return (oid & 0xFFFF0000u) == 0x0D010000u || (oid & 0xFFFF0000u) == 0x0D020000u ||
        oid == WK6W_OID_GEN_MEDIA_CONNECT_STATUS || oid == WK6W_OID_GEN_PHYSICAL_MEDIUM;
}

int Wk6wOwnsOid(WKNW_U32 oid)
{
    return ours(oid);
}

#ifdef WKN6_TRACE
static void traceLegacyRefusal(WKNW_U32 oid, WKNW_U32 status)
{
    if (status == WKNW_NOT_SUPPORTED || status == WKNW_BUFFER_TOO_SHORT) {
        WkN6SysTraceValue("WKN6T: wifi face legacy refused oid=", (ULONG)oid);
        WkN6SysTraceValue(" status=", (ULONG)status);
        WkN6SysTrace("\n");
    }
}

/* NDIS_802_11_ASSOCIATION_INFORMATION's 40-byte header and IE fields
 * follow the layout written by WkNwAssociationInfo. */
static int associationIesFit(const WKNW_U8 *buffer, WKNW_U32 bytes)
{
    WKNW_U32 reqOffset, respOffset;
    if (bytes < 40) return 0;
    reqOffset = get32(buffer + 20);
    respOffset = get32(buffer + 36);
    return reqOffset <= bytes && get32(buffer + 16) <= bytes - reqOffset &&
        respOffset <= bytes && get32(buffer + 32) <= bytes - respOffset;
}

static void traceLegacyQuery(const WK6_WIFI *w, WKNW_U32 oid, const WKNW_U8 *buffer,
    WKNW_U32 bytes)
{
    if (oid == WK6W_OID_802_11_SSID || oid == WK6W_OID_802_11_BSSID) {
        WK6_WIFI_TRACE("associated()", associated(w));
        WK6_WIFI_TRACE("association known", w->Ctl.AssocKnown != 0);
        if (oid == WK6W_OID_802_11_SSID) {
            WKNW_U8 entry[BSSID_EX_FIXED];
            WKNW_U32 length = bytes >= SSID_STRUCT ? get32(buffer) : 0;
            /* Resolve the connected SSID through the current BSSID. The
             * latched desired SSID may differ from that BSS's SSID. */
            WK6_WIFI_TRACE("answer equals connected ssid", bytes >= SSID_STRUCT &&
                length <= 32 && associatedEntry(w, entry) &&
                length == get32(entry + 12) && sameBytes(buffer + 4, entry + 16, length));
        } else {
            WK6_WIFI_TRACE("answer equals connected bssid", bytes >= WKNW_MAC &&
                associated(w) && sameBytes(buffer, w->Ctl.Bssid, WKNW_MAC));
        }
    }
    if (oid == WK6W_OID_802_11_ASSOCIATION_INFORMATION)
        WK6_WIFI_TRACE("association ie lengths fit", associationIesFit(buffer, bytes));
    if (bytes < 4) return;
    switch (oid) {
    case WK6W_OID_GEN_PHYSICAL_MEDIUM:
    case WK6W_OID_GEN_MEDIA_CONNECT_STATUS:
    case WK6W_OID_802_11_INFRASTRUCTURE_MODE:
    case WK6W_OID_802_11_AUTHENTICATION_MODE:
    case WK6W_OID_802_11_ENCRYPTION_STATUS:
    case WK6W_OID_802_11_PRIVACY_FILTER:
    case WK6W_OID_802_11_NETWORK_TYPE_IN_USE:
    case WK6W_OID_802_11_RSSI:
    case WK6W_OID_802_11_POWER_MODE:
    case WK6W_OID_802_11_BSSID_LIST:
    case WK6W_OID_802_11_SSID:
        WK6_WIFI_TRACE("legacy answer first dword", get32(buffer));
        break;
    }
}
#endif

int Wk6wUpper(WK6_WIFI *w, WKNW_U32 oid, int set, WKNW_U8 *buffer, WKNW_U32 length,
    WKNW_U32 *done, WKNW_U32 *needed, WKNW_U32 *status, WK6W_REQUEST *forward, int *kick)
{
    int fwd = 0, hold = 0;
    *done = *needed = 0;
    *kick = 0;
    if (!ours(oid)) return WK6W_NOT_OURS;
    WK6_WIFI_TRACE("legacy oid", oid);
    WK6_WIFI_TRACE("legacy set", set != 0);
    WK6_WIFI_TRACE("legacy buffer bytes", length);
#ifdef WKN6_TRACE
    if (set && oid == WK6W_OID_802_11_SSID) {
        WK6_WIFI_TRACE("set ssid length is 32 (the disassociate trick)",
            buffer && length >= 4 && get32(buffer) == 32);
        if (buffer && length >= SSID_STRUCT && get32(buffer) == 32) WK6_WIFI_TRACE_TICK();
        WK6_WIFI_TRACE("set ssid ctl state before", w->Ctl.State);
    }
    if (set && (oid == WK6W_OID_802_11_BSSID_LIST_SCAN || oid == WK6W_OID_802_11_ADD_KEY))
        WK6_WIFI_TRACE_TICK();
    if (set && buffer && length >= 4) {
        switch (oid) {
        case WK6W_OID_802_11_SSID:
            WK6_WIFI_TRACE("set ssid length", get32(buffer));
            break;
        case WK6W_OID_802_11_INFRASTRUCTURE_MODE:
        case WK6W_OID_802_11_AUTHENTICATION_MODE:
        case WK6W_OID_802_11_ENCRYPTION_STATUS:
            WK6_WIFI_TRACE("set mode value", get32(buffer));
            break;
        }
    }
#endif
    if (length && !buffer)
        *status = WKNW_INVALID_DATA;
    else if (!set)
        *status = query(w, oid, buffer, length, done, needed, kick);
    else if (oid == WK6W_OID_GEN_MEDIA_CONNECT_STATUS || oid == WK6W_OID_GEN_PHYSICAL_MEDIUM)
        *status = WKNW_NOT_SUPPORTED;
    else {
        *status = setOid(w, oid, buffer, length, done, needed, forward, kick, &fwd, &hold);
        pullController(w);
    }
    WK6_WIFI_TRACE("legacy status", *status);
    WK6_WIFI_TRACE("legacy returned bytes", *done);
    WK6_WIFI_TRACE("legacy needed bytes", *needed);
    WK6_WIFI_TRACE("legacy ctl state", w->Ctl.State);
    WK6_WIFI_TRACE("legacy media state", w->MediaStatus);
    WK6_WIFI_TRACE("legacy forwarded", fwd != 0);
#ifdef WKN6_TRACE
    traceLegacyRefusal(oid, *status);
    if (!set)
        traceLegacyQuery(w, oid, buffer, *status == WKNW_SUCCESS ? *done : 0);
    else if (oid == WK6W_OID_802_11_SSID)
        WK6_WIFI_TRACE("set ssid ctl state after", w->Ctl.State);
#endif
    if (hold && *status == WKNW_SUCCESS && connectWanted(w)) {
        w->Held = 1;
        w->HoldAt = w->Now;
        return WK6W_HOLD;
    }
    if (fwd) {
        forward->UpperLength = length;
        /* the association it was made for: its completion keeps no key
         * state for another (a roam, a reassociation to the same BSSID) */
        forward->Epoch = w->Epoch;
    }
    if (fwd && *status == WKNW_SUCCESS) return WK6W_FORWARD;
    return WK6W_ANSWERED;
}

/* A default key id owed after a forwarded key: only the latest one for the
 * image matters, so an earlier one still owed goes and the queue never
 * overflows (four slots, four key ids) */
static void queueKeyId(WK6_WIFI *w, int id)
{
    WKNW_U32 i, j;
    if (id < 0 || id >= (int)WKNW_WEP_KEYS) return;
    for (i = j = 0; i < w->ExtraCount; i++)
        if (w->ExtraKeyId[i] != (WKNW_U32)id) w->ExtraKeyId[j++] = w->ExtraKeyId[i];
    w->ExtraCount = j;
    if (w->ExtraCount < sizeof w->ExtraKeyId / sizeof w->ExtraKeyId[0])
        w->ExtraKeyId[w->ExtraCount++] = (WKNW_U32)id;
}

/* A forwarded key-mapping request belongs to the association in place: the
 * same association instance as when it was made, and that association's AP
 * as its peer. */
static int keyOfThis(const WK6_WIFI *w, const WK6W_REQUEST *f)
{
    return f->Epoch == w->Epoch && associated(w) && w->Ctl.State == WKNW_CONNECTED &&
        sameBytes(f->Data + LIST_HEADER, w->Ctl.Bssid, WKNW_MAC);
}

/* A default key the image has taken: the WEP keys and the transmit key id
 * replayed at the next connect follow what the image holds (a delete clears
 * the slot and any key id still owed for it; a WEP key fills it). */
static int defaultKeyTaken(WK6_WIFI *w, const WK6W_REQUEST *f)
{
    WKNW_U32 index, algorithm;
    WKNW_REQ *k;
    if (f->Length < 22) return 0;           /* DOT11_CIPHER_DEFAULT_KEY_VALUE's fixed part */
    index = get32(f->Data + 4);
    algorithm = get32(f->Data + 8);
    if (index >= WKNW_WEP_KEYS) return 0;
    if (f->Data[18]) {                      /* bDelete */
        forgetWep(w, index);
    } else {
        if ((algorithm != WKNW_DOT11_CIPHER_WEP40 && algorithm != WKNW_DOT11_CIPHER_WEP104) ||
                f->Length > WKNW_REQ_DATA)
            return 0;
        k = &w->Ctl.Wep[index];
        clearBytes((WKNW_U8 *)k, sizeof *k);
        k->Oid = WKNW_OID_DOT11_CIPHER_DEFAULT_KEY;
        k->Type = WKNW_REQ_SET;
        k->Length = f->Length;
        copyBytes(k->Data, f->Data, f->Length);
    }
    /* a connect queued meanwhile but not yet sent carries the latches of
     * before: rebuilt in place with these, the transmit key id among them
     * (the connect sends it; none is owed after it). Returns 1 then. */
    if (w->Ctl.State == WKNW_CONNECTING && !w->Ctl.ConnectIssued) {
        if (!f->Data[18] && f->KeyId == (int)index) {
            /* the connect sends this transmit id (it becomes the replayed
             * one once the image takes it): none owed before it goes */
            w->Ctl.WepTransmitAsked = (int)index;
            w->ExtraCount = 0;
        }
        WkNwCtlRebuildConnect(&w->Ctl);
        return 1;
    }
    return 0;
}

#ifdef WKN6_TRACE
void Wk6wTraceKeyRequest(const WK6W_REQUEST *f)
{
    if (f->Upper != WK6W_OID_802_11_ADD_KEY) return;
    if (f->Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY)
        WK6_WIFI_TRACE("image key blob bytes", get16(f->Data + LIST_HEADER + 18));
    else {
        WK6_WIFI_TRACE("image key blob bytes", get16(f->Data + 20));
        if (get32(f->Data + 8) == WKNW_DOT11_CIPHER_TKIP)
            WK6_WIFI_TRACE("image TKIP group MIC order (1=RX then TX)", 1);
    }
}
#endif

WKNW_U32 Wk6wForwardDone(WK6_WIFI *w, const WK6W_REQUEST *f, WKNW_U32 status,
    WKNW_U32 *done, WKNW_U32 *needed)
{
    int latched = 0;
    *done = *needed = 0;
    WK6_WIFI_TRACE("forwarded legacy oid", f->Upper);
    WK6_WIFI_TRACE("forwarded dot11 oid", f->Oid);
    WK6_WIFI_TRACE("forwarded status", status);
#ifdef WKN6_TRACE
    traceLegacyRefusal(f->Upper, status);
#endif
    if (status != WKNW_SUCCESS) return status;
    *done = f->UpperLength;
    if (f->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY && defaultKeyTaken(w, f)) latched = 1;
    switch (f->Upper) {
    case WK6W_OID_802_11_ADD_KEY:
        /* DOT11_CIPHER_KEY_MAPPING_KEY_VALUE's PeerMacAddr at 12, bDelete
         * at 12 + 16: the pairwise key of this association's AP */
        if (f->Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY && !f->Data[LIST_HEADER + 16] && keyOfThis(w, f))
            w->PairwiseKey = 1;
        if (!latched) queueKeyId(w, f->KeyId);
        break;
    case WK6W_OID_802_11_ADD_WEP:
        if (!latched) queueKeyId(w, f->KeyId);
        break;
    case WK6W_OID_802_11_REMOVE_KEY:
        if (f->Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY && keyOfThis(w, f)) w->PairwiseKey = 0;
        break;
    case WK6W_OID_802_11_POWER_MODE:
        /* back from the ULONG level the request carried */
        w->PowerMode = get32(f->Data) == 16u ? 1u : get32(f->Data) == 8u ? 2u : 0u;
        break;
    case WK6W_OID_802_11_PMKID: {
        WKNW_U32 count = get32(f->Data + 4), i;
        put32(w->Pmkid, PMKID_FIXED + count * PMKID_ENTRY);
        put32(w->Pmkid + 4, count);
        for (i = 0; i < count; i++)
            copyBytes(w->Pmkid + PMKID_FIXED + i * PMKID_ENTRY,
                f->Data + LIST_HEADER + i * DOT11_PMKID_ENTRY, PMKID_ENTRY);
        w->PmkidLength = PMKID_FIXED + count * PMKID_ENTRY;
        break;
    }
    }
    return WKNW_SUCCESS;
}

static const WKNW_U32 faceOids[] = {
    WK6W_OID_GEN_PHYSICAL_MEDIUM,
    WK6W_OID_802_11_BSSID, WK6W_OID_802_11_SSID, WK6W_OID_802_11_NETWORK_TYPE_IN_USE,
    WK6W_OID_802_11_RSSI, WK6W_OID_802_11_INFRASTRUCTURE_MODE, WK6W_OID_802_11_SUPPORTED_RATES,
    WK6W_OID_802_11_CONFIGURATION, WK6W_OID_802_11_ADD_WEP, WK6W_OID_802_11_REMOVE_WEP,
    WK6W_OID_802_11_DISASSOCIATE, WK6W_OID_802_11_POWER_MODE, WK6W_OID_802_11_BSSID_LIST,
    WK6W_OID_802_11_AUTHENTICATION_MODE, WK6W_OID_802_11_PRIVACY_FILTER,
    WK6W_OID_802_11_BSSID_LIST_SCAN, WK6W_OID_802_11_ENCRYPTION_STATUS,
    WK6W_OID_802_11_RELOAD_DEFAULTS, WK6W_OID_802_11_ADD_KEY, WK6W_OID_802_11_REMOVE_KEY,
    WK6W_OID_802_11_ASSOCIATION_INFORMATION, WK6W_OID_802_11_TEST, WK6W_OID_802_11_CAPABILITY,
    WK6W_OID_802_11_PMKID
};

unsigned Wk6wSupportedOids(WKNW_U32 *out, unsigned capacity)
{
    unsigned i, n = sizeof faceOids / sizeof faceOids[0];
    if (!out) return n;
    if (capacity < n) n = capacity;
    for (i = 0; i < n; i++) out[i] = faceOids[i];
    return n;
}

static int unsentScan(const WKNW_CTL *c)
{
    return c->Count && !c->HeadIssued && c->Queue[c->Head].Oid == WKNW_OID_DOT11_SCAN_REQUEST;
}

#ifdef WKN6_TRACE
static void traceConnectCache(const WK6_WIFI *w)
{
    WKNW_U32 at, count = 0, ieBytes = 0;
    /* Only whole cached entries count, as in the legacy list conversion. */
    for (at = LIST_HEADER; at <= w->BssLength && w->BssLength - at >= BSS_ENTRY_FIXED;) {
        WKNW_U32 ies = get32(w->Bss + at + 60);
        if (ies > w->BssLength - at - BSS_ENTRY_FIXED) break;
        count++;
        ieBytes += ies;
        at += BSS_ENTRY_FIXED + ies;
    }
    WK6_WIFI_TRACE("connect bss cache bytes", w->BssLength);
    WK6_WIFI_TRACE("connect bss cache entries", count);
    WK6_WIFI_TRACE("connect bss cache ie bytes", ieBytes);
}
#endif

int Wk6wPumpNext(WK6_WIFI *w)
{
    const WKNW_REQ *r;
    WK6W_REQUEST *p = &w->Pump;
    unsigned i;
    int listFirst;
    if (w->PumpKind != WK6W_PUMP_NONE) return WK6W_PUMP_NONE;      /* one out at a time */
    if (unsentScan(&w->Ctl)) dropSuppressedScan(w, scanSuppression(w, w->ScanConnectedUpper));
    /* An unsent scan is held to the controller's rule where it goes out.
     * Its ask keeps the same time for when the station is free again. */
    if (unsentScan(&w->Ctl) && !WkNwCtlScanAllowed(&w->Ctl)) {
        WkNwCtlDropScans(&w->Ctl);
        w->Ctl.ScanDropped = 0;
        w->ScanOut = 0;
        w->ScanWanted = 1;
    }
    /* a confirmed scan's list is read before a queued scan replaces it */
    listFirst = w->BssRefresh && w->Ctl.State != WKNW_DOWN && w->Ctl.State != WKNW_BRINGUP && unsentScan(&w->Ctl);
    r = listFirst ? NULL : WkNwCtlNext(&w->Ctl);
    /* the confirm's wait and the minute's pacing start when the scan goes
     * to the image */
    if (r && r->Oid == WKNW_OID_DOT11_SCAN_REQUEST) {
        w->ScanAt = w->Now;
        w->ScanSent = w->ScanEver = 1;
        if (w->ScanConnectedUpper && w->Ctl.State == WKNW_CONNECTED) {
#ifdef WKN6_TRACE
            WK6_WIFI_TRACE("scan allowed while connected", connectedScanReason(w));
#endif
            w->BssTriedAt = w->Now;
            w->BssTriedEver = 1;
        }
    }
    if (r) {
#ifdef WKN6_TRACE
        if (r->Oid == WKNW_OID_DOT11_CONNECT_REQUEST) traceConnectCache(w);
#endif
        p->Oid = r->Oid;
        p->Type = r->Type;
        p->Length = r->Length;
        /* a method request's output: DOT11_RESET_REQUEST answers with a
         * DOT11_STATUS_INDICATION (8 bytes) in the same buffer */
        p->OutLength = r->Type == WKNW_REQ_METHOD ? (r->Length < 8 ? 8u : r->Length) : 0;
        p->Upper = 0;
        p->KeyId = -1;
        clearBytes(p->Data, sizeof p->Data);
        copyBytes(p->Data, r->Data, r->Length);
        return w->PumpKind = WK6W_PUMP_CTL;
    }
    /* key ids and the BSS list only while the controller is quiet, and
     * never between a connect request and its completion's state */
    if (w->Ctl.Count && !listFirst) return WK6W_PUMP_NONE;
    if (w->ExtraCount && !listFirst) {
        p->Oid = WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID;
        p->Type = WKNW_REQ_SET;
        p->Length = 4;
        p->OutLength = 0;
        p->Upper = 0;
        p->KeyId = -1;
        put32(p->Data, w->ExtraKeyId[0]);
        for (i = 1; i < w->ExtraCount; i++) w->ExtraKeyId[i - 1] = w->ExtraKeyId[i];
        w->ExtraCount--;
        return w->PumpKind = WK6W_PUMP_KEYID;
    }
    if (w->BssRefresh && w->Ctl.State != WKNW_DOWN && w->Ctl.State != WKNW_BRINGUP) {
        w->BssIssued = w->BssRefresh;
        w->BssRefresh = 0;
        /* OID_DOT11_ENUM_BSS_LIST (method): the image writes a
         * DOT11_BYTE_ARRAY of DOT11_BSS_ENTRY records into the buffer.
         * Windows 7 sends three zero input bytes (the RTL8821CU trace,
         * record 0115, section 3.11), so the face does too. */
        clearBytes(w->BssWork, LIST_HEADER);
        p->Oid = WKNW_OID_DOT11_ENUM_BSS_LIST;
        p->Type = WKNW_REQ_METHOD;
        p->Length = 3;
        p->OutLength = WK6W_BSS_CACHE;
        p->Upper = 0;
        p->KeyId = -1;
        return w->PumpKind = WK6W_PUMP_BSS;
    }
    return WK6W_PUMP_NONE;
}

int Wk6wPumpReady(const WK6_WIFI *w)
{
    unsigned i;
    if (w->PumpKind != WK6W_PUMP_NONE) return 0;
    if (unsentScan(&w->Ctl) && (!WkNwCtlScanAllowed(&w->Ctl) || scanSuppression(w, w->ScanConnectedUpper))) {
        /* the pump drops the scans and keeps the rest in order */
        for (i = 1; i < w->Ctl.Count; i++)
            if (w->Ctl.Queue[(w->Ctl.Head + i) % WKNW_QUEUE].Oid != WKNW_OID_DOT11_SCAN_REQUEST) return 1;
    } else if (w->Ctl.Count) return !w->Ctl.HeadIssued;
    return w->ExtraCount || (w->BssRefresh && w->Ctl.State != WKNW_DOWN && w->Ctl.State != WKNW_BRINGUP);
}

/* The whole entries at the start of a DOT11_BYTE_ARRAY's bytes: the length
 * they take (an overflow may leave a cut entry after them). */
static WKNW_U32 wholeEntries(const WKNW_U8 *data, WKNW_U32 bytes, WKNW_U32 *count)
{
    WKNW_U32 at = 0, ies;
    *count = 0;
    while (bytes - at >= BSS_ENTRY_FIXED) {
        ies = get32(data + at + 60);
        if (ies > bytes - at - BSS_ENTRY_FIXED) break;
        at += BSS_ENTRY_FIXED + ies;
        ++*count;
    }
    return at;
}

/* OID_DOT11_RESET_REQUEST's output, a DOT11_STATUS_INDICATION: when the
 * image writes one (8 bytes or more), it must be of type
 * DOT11_STATUS_RESET_CONFIRM, and its ndisStatus is the reset's status. An
 * image that writes none leaves the request's own status standing: the
 * RTL8821CU's Windows 7 image (rtwlanu.sys 1030.44) completes the reset with
 * success and fewer than 8 bytes written (record 0115, section 3.4). */
static WKNW_U32 resetConfirm(const WK6_WIFI *w, WKNW_U32 written)
{
    if (written > w->Pump.OutLength) return WKNW_INVALID_LENGTH;
    /* the confirm is in the shared buffer whatever BytesWritten says (an
     * image may set BytesRead only); the request's own reset type (3)
     * left at 0 says the image wrote none */
    if (get32(w->Pump.Data) == STATUS_RESET_CONFIRM) return get32(w->Pump.Data + 4);
    /* no confirm only when the request's input is still there unchanged */
    if (written < 8 && w->Ctl.Count && w->Ctl.Queue[w->Ctl.Head].Oid == WKNW_OID_DOT11_RESET_REQUEST &&
            sameBytes(w->Pump.Data, w->Ctl.Queue[w->Ctl.Head].Data, w->Ctl.Queue[w->Ctl.Head].Length))
        return WKNW_SUCCESS;
    return WKNW_INVALID_DATA;
}

static WKNW_U32 entryAt(const WKNW_U8 *list, WKNW_U32 bytes, const WKNW_U8 bssid[6], WKNW_U32 *length)
{
    WKNW_U32 at = 0, ies;
    while (bytes - at >= BSS_ENTRY_FIXED) {
        ies = get32(list + at + 60);
        if (ies > bytes - at - BSS_ENTRY_FIXED) break;
        if (sameBytes(list + at + 16, bssid, WKNW_MAC)) {
            *length = BSS_ENTRY_FIXED + ies;
            return at;
        }
        at += BSS_ENTRY_FIXED + ies;
    }
    return 0xFFFFFFFFu;
}

/* The first entry for this association that fits stays as Current. */
static void noteCurrent(WK6_WIFI *w, const WKNW_U8 *list, WKNW_U32 bytes)
{
    WKNW_U32 at, length = 0;
    if (w->CurrentLength || !associated(w)) return;
    at = entryAt(list, bytes, w->Ctl.Bssid, &length);
    if (at == 0xFFFFFFFFu || length > WK6W_CURRENT_MAX) return;
    copyBytes(w->Current, list + at, length);
    w->CurrentLength = length;
}

/* NDIS 5.1 lists the associated AP while associated: the first entry that
 * fits is kept for the life of the association (Current). A list that
 * misses the AP (an empty or cut enumeration) gets that entry appended,
 * its last whole entries giving way for its room. Returns the new list's
 * byte count. */
static WKNW_U32 keepAssociated(WK6_WIFI *w, WKNW_U32 bytes)
{
    WKNW_U32 at, ies, unused, room;
    WKNW_U8 *list = w->BssWork + LIST_HEADER;
    if (!associated(w) || bytes > WK6W_BSS_CACHE - LIST_HEADER) return bytes;
    if (entryAt(list, bytes, w->Ctl.Bssid, &unused) != 0xFFFFFFFFu) {
        noteCurrent(w, list, bytes);
        return bytes;
    }
    if (!w->CurrentLength || !sameBytes(w->Current + 16, w->Ctl.Bssid, WKNW_MAC)) return bytes;
    room = WK6W_BSS_CACHE - LIST_HEADER - w->CurrentLength;
    for (at = 0; bytes - at >= BSS_ENTRY_FIXED; at += BSS_ENTRY_FIXED + ies) {
        ies = get32(list + at + 60);
        if (ies > bytes - at - BSS_ENTRY_FIXED || BSS_ENTRY_FIXED + ies > room - at) break;
    }
    bytes = at;
    copyBytes(list + bytes, w->Current, w->CurrentLength);
    bytes += w->CurrentLength;
    put32(w->BssWork + 4, bytes);
    put32(w->BssWork + 8, bytes);
    return bytes;
}

#ifdef WKN6_TRACE
void Wk6wTracePumpIssue(WK6_WIFI *w)
{
    WK6_TRACE_VALUE("wifi pump oid=", w->Pump.Oid);
    w->TracePumpIssueMs = (WKNW_U32)WK6_WIFI_TRACE_TICK();
    WK6_TRACE_VALUE("wifi pump length=", w->Pump.Length);
    if (w->Pump.Oid == WKNW_OID_DOT11_CONNECT_REQUEST) {
        WK6_WIFI_TRACE("dot11 connect request oid", w->Pump.Oid);
        WK6_WIFI_TRACE("tick ms", w->TracePumpIssueMs);
        WK6_WIFI_TRACE("dot11 connect request bytes", w->Pump.Length);
        WK6_WIFI_TRACE("dot11 connect ctl state", w->Ctl.State);
    } else if (w->Pump.Oid == WKNW_OID_DOT11_SCAN_REQUEST) {
        WK6_WIFI_TRACE("dot11 scan request oid", w->Pump.Oid);
        WK6_WIFI_TRACE("tick ms", w->TracePumpIssueMs);
    }
}

void Wk6wTracePumpComplete(const WK6_WIFI *w, WKNW_U32 status)
{
    WKNW_U32 now, elapsed;
    WK6_TRACE_VALUE("wifi pump done oid=", w->Pump.Oid);
    WK6_TRACE_VALUE("wifi pump done status=", status);
    now = (WKNW_U32)WK6_WIFI_TRACE_TICK();
    elapsed = now - w->TracePumpIssueMs;
    WK6_TRACE_VALUE("wifi pump elapsed ms=", elapsed);
    if (w->Pump.Oid == WKNW_OID_DOT11_CONNECT_REQUEST) {
        WK6_WIFI_TRACE("dot11 connect request complete status", status);
        WK6_WIFI_TRACE("tick ms", now);
        WK6_WIFI_TRACE("dot11 connect request elapsed ms from issue", elapsed);
    }
}
#endif

WKNW_U32 Wk6wPumpDone(WK6_WIFI *w, WKNW_U32 status, WKNW_U32 written)
{
    int kind = w->PumpKind;
    WKNW_U32 bytes;
    w->PumpKind = WK6W_PUMP_NONE;
    if (kind == WK6W_PUMP_CTL) {
        enum WKNW_STATE before = w->Ctl.State;
        int connectLedReset = w->Ctl.Count && w->Ctl.HeadIssued &&
            w->Ctl.Queue[w->Ctl.Head].ConnectLedReset;
        if (w->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST && status == WKNW_SUCCESS)
            status = resetConfirm(w, written);
        /* a refused scan request ends the face's scan only if it is the one
         * sent: a newer one queued meanwhile is still to go */
        if (w->Pump.Oid == WKNW_OID_DOT11_SCAN_REQUEST && status != WKNW_SUCCESS && w->ScanSent)
            w->ScanOut = w->ScanConnectedUpper = 0;
        WkNwCtlDone(&w->Ctl, status);
        /* a reset the image confirmed emptied its PMKID cache: the shadow
         * answered to upper queries goes with it */
        if (w->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST && status == WKNW_SUCCESS) {
            w->PmkidLength = 0;
            /* The face's BSS cache survives a reset leading a connect
             * from OP, so its scan timing still applies (record 0143). */
            if (!connectLedReset) {
                w->BssRefreshedEver = 0;
                w->BssTriedEver = 0;
            }
            if (w->BssRefresh == BSS_REFRESH_SCAN) w->BssRefresh = 0;
        }
        /* a reset ends any scan */
        if (w->Ctl.State == WKNW_BRINGUP || (w->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST && status == WKNW_SUCCESS))
            w->ScanOut = w->ScanConnectedUpper = 0;
        /* the first list; with a list read still owed first, an ask due at
         * once, the minute's pacing aside */
        if (before == WKNW_BRINGUP && w->Ctl.State == WKNW_IDLE) {
            w->ScanConnectedUpper = 0;
            if (queueScan(w)) {
                w->ScanAsked = 0;               /* the first list's scan */
            } else if (!w->ScanOut) {
                w->ScanWanted = w->ScanFirst = 1;
                w->ScanWantAt = w->Now;
            }
        }
    } else if (kind == WK6W_PUMP_KEYID) {
        /* the transmit key the next connect replays is the one the image
         * took; a refused key id leaves it as it was */
        if (status == WKNW_SUCCESS && get32(w->Pump.Data) < WKNW_WEP_KEYS &&
                w->Ctl.Wep[get32(w->Pump.Data)].Length &&
                w->Ctl.WepTransmit != (int)get32(w->Pump.Data)) {
            w->Ctl.WepTransmit = (int)get32(w->Pump.Data);
            /* a connect queued but not sent captured the id of before */
            if (w->Ctl.State == WKNW_CONNECTING && !w->Ctl.ConnectIssued && w->Ctl.WepTransmitAsked < 0)
                WkNwCtlRebuildConnect(&w->Ctl);
        }
    } else if (kind == WK6W_PUMP_BSS) {
        WK6_WIFI_TRACE("enum bss status", status);
        WK6_WIFI_TRACE("enum bss written bytes", written);
        /* a success replaces the list, an empty one too; an overflow only
         * with the whole entries it wrote, at least one */
        if ((status == WKNW_SUCCESS || status == WK6W_STATUS_BUFFER_OVERFLOW) &&
                written >= LIST_HEADER && written <= WK6W_BSS_CACHE) {
            bytes = get32(w->BssWork + 4);
            /* an overflow's count may say more than it wrote: what it wrote bounds it */
            if (status == WK6W_STATUS_BUFFER_OVERFLOW && bytes > written - LIST_HEADER)
                bytes = written - LIST_HEADER;
            if (bytes <= written - LIST_HEADER) {
                WKNW_U32 count, whole = wholeEntries(w->BssWork + LIST_HEADER, bytes, &count);
                if (status == WKNW_SUCCESS && whole == bytes) {
                    w->DiagBssCount = count;
                    ++w->DiagBssSample;
                }
                if (status == WK6W_STATUS_BUFFER_OVERFLOW) {
                    bytes = whole;
                    put32(w->BssWork + 4, bytes);
                }
                if (status == WKNW_SUCCESS || bytes) {
                    bytes = keepAssociated(w, bytes);
                    copyBytes(w->Bss, w->BssWork, LIST_HEADER + bytes);
                    w->BssLength = LIST_HEADER + bytes;
                    if (w->BssIssued == BSS_REFRESH_SCAN) {
                        w->BssRefreshedAt = w->Now;
                        w->BssRefreshedEver = 1;
                        indicate(w, WK6W_STATUS_MEDIA_SPECIFIC, NULL, 0);
                    }
                }
            }
        }
        w->BssIssued = 0;
        /* The request already offers the whole cache, which is the bound
         * (WK6W_BSS_CACHE): an overflow that wrote no whole entry is a list
         * larger than that, and asking again at the same size would not
         * change it, so the previous list stands until the next scan. */
        /* the list read owed first is done: the first list's scan after a
         * reset goes now, not at the next clock; refused (the radio off, a
         * connection operation open), it stays an ordinary ask, paced */
        WK6_WIFI_TRACE("enum bss cached bytes", w->BssLength);
        if (w->ScanFirst) {
            scanDue(w);
            w->ScanFirst = 0;
        }
    }
    pullController(w);
    return status;
}

int Wk6wIsDot11Status(WKNW_U32 code)
{
    return (code & 0xFFFF0000u) == 0x40030000u;
}

/* Staged until the controller validates the association; a completion too
 * large to keep stages nothing, so the old association's information is
 * never published for the new one. */
static void keepAssociation(WK6_WIFI *w, const WKNW_U8 *b, WKNW_U32 length)
{
    WKNW_U32 offset, size, count, i;
    /* the controller's own admission: an attempt whose connect request went, or a roam */
    if (!((w->Ctl.State == WKNW_CONNECTING && w->Ctl.ConnectIssued) || w->Ctl.State == WKNW_ROAMING)) return;
    if (length < 16 || get32(b + 12) != 0) return;
    w->StagedLength = 0;
    w->StagedEncapCount = 0;
    if (length > WK6W_ASSOC_MAX) return;
    copyBytes(w->Staged, b, length);
    w->StagedLength = length;
    if (length < ASSOC_ENCAP_END) return;
    /* the encapsulation table replaces the defaults for its EtherTypes */
    offset = get32(b + 80);
    /* uEncapTableSize is the table's length in bytes, whole entries only;
     * usEtherType is in network order, usEncapType in the host's */
    size = get32(b + 84);
    if (offset > length || size > length - offset || size % ENCAP_ENTRY) return;
    count = size / ENCAP_ENTRY;
    for (i = 0; i < count && i < WK6W_ENCAPS; i++) {
        w->StagedEncap[i].EtherType = (WKNW_U16)getBe16(b + offset + ENCAP_ENTRY * i);
        w->StagedEncap[i].Type = (WKNW_U16)get16(b + offset + ENCAP_ENTRY * i + 2);
    }
    w->StagedEncapCount = i;
}

/* The validated association: its information and encapsulation go live with
 * the BSSID the controller published; the old RSSI and pairwise key go. */
static void publishAssociation(WK6_WIFI *w)
{
    WKNW_U32 i;
    copyBytes(w->Assoc, w->Staged, w->StagedLength);
    w->AssocLength = w->StagedLength;
    WK6_WIFI_TRACE("publish association bytes", w->AssocLength);
    WK6_WIFI_TRACE("publish association encap entries", w->StagedEncapCount);
#ifdef WKN6_TRACE
    if (w->AssocLength >= ASSOC_ENCAP_END) {
        WK6_WIFI_TRACE("publish association encap offset", get32(w->Assoc + 80));
        WK6_WIFI_TRACE("publish association encap bytes", get32(w->Assoc + 84));
    }
#endif
    for (i = 0; i < w->StagedEncapCount; i++) w->Encap[i] = w->StagedEncap[i];
    w->EncapCount = w->StagedEncapCount;
    w->RssiValid = 0;
    w->PairwiseKey = 0;
    w->Epoch++;                             /* a new association instance */
    Wk6wNoteTraffic(w);
    /* the new AP's entry, if the cache holds it; else from the next list */
    w->CurrentLength = 0;
    if (w->BssLength >= LIST_HEADER) noteCurrent(w, w->Bss + LIST_HEADER, w->BssLength - LIST_HEADER);
}

static void micFailure(WK6_WIFI *w, const WKNW_U8 *b, WKNW_U32 length)
{
    WKNW_U8 d[20];
    if (length < 18) return;
    clearBytes(d, sizeof d);
    put32(d, 0);                            /* Ndis802_11StatusType_Authentication */
    put32(d + 4, 16);
    copyBytes(d + 8, associated(w) ? w->Ctl.Bssid : b + 12, WKNW_MAC);
    put32(d + 16, b[4] ? 0x0Eu : 0x06u);    /* group or pairwise error */
    indicate(w, WK6W_STATUS_MEDIA_SPECIFIC, d, sizeof d);
}

static void candidates(WK6_WIFI *w, const WKNW_U8 *b, WKNW_U32 length)
{
    WKNW_U8 d[WK6W_IND_DATA];
    WKNW_U32 count, offset, i, max = (WK6W_IND_DATA - 12) / CANDIDATE;
    if (length < 12) return;
    count = get32(b + 4);
    offset = get32(b + 8);
    if (offset < 12 || offset > length || count > (length - offset) / CANDIDATE) return;
    if (count > max) count = max;
    clearBytes(d, sizeof d);
    put32(d, 2);                            /* Ndis802_11StatusType_PMKID_CandidateList */
    put32(d + 4, 1);                        /* Version */
    put32(d + 8, count);
    for (i = 0; i < count; i++) {
        copyBytes(d + 12 + i * CANDIDATE, b + offset + i * CANDIDATE, WKNW_MAC);
        put32(d + 12 + i * CANDIDATE + 8, get32(b + offset + i * CANDIDATE + 8) & 1u);
    }
    indicate(w, WK6W_STATUS_MEDIA_SPECIFIC, d, 12 + count * CANDIDATE);
}

void Wk6wStatus(WK6_WIFI *w, WKNW_U32 code, const WKNW_U8 *b, WKNW_U32 length)
{
    if (!b) length = 0;
    /* staged under the controller's admission as it was before the
     * completion, which may connect at once */
    if (code == WKNW_STATUS_ASSOCIATION_COMPLETION) keepAssociation(w, b, length);
    WkNwCtlStatus(&w->Ctl, code, b, length);
    switch (code) {
    case WKNW_STATUS_SCAN_CONFIRM:
        /* only a whole NDIS_STATUS of success reads the list again. A
         * confirm while the face's scan is still unsent is another scan's.
         * The face's stays out so a roam can drop it, an upper scan can
         * restart the quiet seconds, and the lost-confirm wait starts
         * only when it goes to the image. */
        if (length >= 4 && get32(b) == 0) {
            if (w->ScanOut && w->ScanSent) w->BssRefresh = BSS_REFRESH_SCAN;
            else if (!w->BssRefresh) w->BssRefresh = BSS_REFRESH_ASSOC;
        }
        if (w->ScanOut && w->ScanSent) w->ScanOut = w->ScanConnectedUpper = 0;
        break;
    case WKNW_STATUS_ROAMING_START:
        /* EAPOL of the new association goes exempt until its key is set,
         * and a key request of the old one counts no more */
        w->PairwiseKey = 0;
        w->Epoch++;
        break;
    case WKNW_STATUS_CONNECTION_COMPLETION:
    case WKNW_STATUS_ROAMING_COMPLETION:
        /* the associated BSS's entry answers SSID, RSSI and configuration */
        if (!w->BssRefresh) w->BssRefresh = BSS_REFRESH_ASSOC;
        break;
    case WK6W_STATUS_TKIPMIC_FAILURE:
        micFailure(w, b, length);
        break;
    case WK6W_STATUS_PMKID_CANDIDATE_LIST:
        candidates(w, b, length);
        break;
    default:
        break;                              /* link quality and the rest: dropped */
    }
    pullController(w);
}

int Wk6wIndication(WK6_WIFI *w, WK6W_INDICATION *out)
{
    unsigned i;
    if (!w->IndCount) return 0;
    *out = w->Ind[0];
#ifdef WKN6_TRACE
    if (out->Code == WK6W_STATUS_MEDIA_CONNECT || out->Code == WK6W_STATUS_MEDIA_DISCONNECT) {
        WKNW_U32 now = (WKNW_U32)WkN6SysTraceTickMs();
        WK6_WIFI_TRACE("publish media status", out->Code);
        WK6_WIFI_TRACE("tick ms", now);
        WK6_WIFI_TRACE("connect elapsed ms from ssid set", w->Ctl.TraceHasSsid ? now - w->Ctl.TraceSsidMs : 0xFFFFFFFFu);
        WK6_WIFI_TRACE("publish link state", out->Code == WK6W_STATUS_MEDIA_CONNECT ?
            WK6W_MEDIA_CONNECTED : WK6W_MEDIA_DISCONNECTED);
    }
#endif
    for (i = 1; i < w->IndCount; i++) w->Ind[i - 1] = w->Ind[i];
    w->IndCount--;
    return 1;
}

void Wk6wSendParameters(const WK6_WIFI *w, WK6W_SEND *p)
{
    WKNW_U32 i;
    copyBytes(p->Bssid, w->Ctl.Bssid, WKNW_MAC);
    p->Ibss = w->Ctl.Latch.Infrastructure == WKNW_INFRA_IBSS;
    p->PairwiseKey = w->PairwiseKey;
    p->EncapCount = w->EncapCount;
    for (i = 0; i < w->EncapCount; i++) p->Encap[i] = w->Encap[i];
}

size_t Wk6wSend(const WK6W_SEND *p, const WKNW_U8 *eth, size_t length, WKNW_U8 *out,
    size_t capacity, WKNW_U8 context[WKNW_SEND_CONTEXT_SIZE])
{
    size_t n = WkNwEthToDot11(eth, length, p->Bssid, p->Ibss, p->Encap, p->EncapCount, out, capacity);
    if (n) WkNwSendContext(context, WkNwIsEapol(eth, length));
    return n;
}

void Wk6wEapolIssued(WK6_WIFI *w)
{
    w->EapolPending++;
}

int Wk6wEapolDone(WK6_WIFI *w)
{
    if (w->EapolPending) w->EapolPending--;
    return !w->EapolPending;
}

/* A forward that installs a pairwise key: OID_DOT11_CIPHER_KEY_MAPPING_KEY
 * from OID_802_11_ADD_KEY, bDelete clear (at 12 + 16). */
static int pairwiseKeyAdd(const WK6W_REQUEST *f)
{
    return f->Upper == WK6W_OID_802_11_ADD_KEY && f->Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY &&
        f->Length > LIST_HEADER + 16 && !f->Data[LIST_HEADER + 16];
}

int Wk6wKeyHeld(const WK6_WIFI *w, const WK6W_REQUEST *f)
{
    return f->KeyWait && w->EapolPending && w->Now - f->KeyWaitAt < WK6W_KEY_WAIT_MS;
}

int Wk6wKeyHold(WK6_WIFI *w, WK6W_REQUEST *f)
{
    if (!pairwiseKeyAdd(f)) return 0;
    if (!f->KeyWait) {
        if (!w->EapolPending) return 0;
        f->KeyWait = 1;
        f->KeyWaitAt = w->Now;
        WK6_WIFI_TRACE("pairwise key waits for eapol sends", w->EapolPending);
        return 1;
    }
    if (Wk6wKeyHeld(w, f)) return 1;
    /* the sends done, or the wait's limit reached with some still out:
     * forwarded either way */
    if (w->EapolPending) WK6_WIFI_TRACE("pairwise key forwarded at wait limit eapol sends out", w->EapolPending);
    else WK6_WIFI_TRACE("pairwise key forwarded after eapol sends ms", w->Now - f->KeyWaitAt);
    f->KeyWait = 0;
    return 0;
}

int Wk6wReceive(WKNW_U8 *frame, size_t length, size_t *written, WKNW_U8 transmitter[6])
{
    if (length >= 16) copyBytes(transmitter, frame + 10, WKNW_MAC);
    else clearBytes(transmitter, WKNW_MAC);
    return WkNwDot11ToEth(frame, length, frame, length, written);
}

void Wk6wNoteTraffic(WK6_WIFI *w)
{
    w->LastTrafficAt = w->Now;
    w->TrafficRecent = 1;
}

void Wk6wNoteRssi(WK6_WIFI *w, const WKNW_U8 transmitter[6], const WKNW_U8 *context,
    size_t contextLength)
{
    /* Header type 80h, revision 1; lRSSI at 20 */
    if (!context || contextLength < 24 || context[0] != 0x80 || context[1] != 1 ||
            get16(context + 2) < 24)
        return;
    if (!associated(w) || !sameBytes(transmitter, w->Ctl.Bssid, WKNW_MAC)) return;
    w->Rssi = get32(context + 20);
    w->RssiValid = 1;
}
