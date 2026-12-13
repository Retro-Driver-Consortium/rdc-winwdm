/* wkn6wifi.c - the NDIS 5.1 802.11 face of the NDIS 6 layer, its pure part
 * (wkn6wifi.h; design record 0115).
 *
 * The frame forms are IEEE 802.11's data frame (frame control: protocol
 * version bits 0-1, type bits 2-3, subtype bits 4-7 of the first byte;
 * To DS, From DS, more fragments, retry, power management, more data,
 * protected and order bits 0-7 of the second) and the encapsulation of
 * Microsoft's "802.11 Payload Encapsulation" page: RFC 1042 SNAP, and
 * 802.1H for EtherTypes 80F3h (AppleTalk AARP) and 8137h (IPX).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6wifi.h"
#include "wkn6trace.h"

#define FC0_TYPE_MASK   0x0Cu
#define FC0_TYPE_DATA   0x08u
#define FC0_SUB_QOS     0x80u
#define FC0_SUB_NULL    0x40u
#define FC1_TO_DS       0x01u
#define FC1_FROM_DS     0x02u
#define FC1_ORDER       0x80u
#define OBJECT_TYPE_DEFAULT 0x80u

static void copyBytes(WKNW_U8 *out, const WKNW_U8 *in, size_t bytes)
{
    while (bytes--) *out++ = *in++;
}

static void clearBytes(WKNW_U8 *out, size_t bytes)
{
    while (bytes--) *out++ = 0;
}

static WKNW_U16 be16(const WKNW_U8 *p)
{
    return (WKNW_U16)((p[0] << 8) | p[1]);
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

static unsigned encapFor(WKNW_U16 type, const WKNW_ENCAP *table, unsigned entries)
{
    unsigned i, wildcard = 0;
    /* an entry naming the EtherType, else the wildcard (EtherType 0), else
     * the defaults; an entry of another encapsulation type is ignored */
    for (i = 0; table && i < entries; i++) {
        if (table[i].Type != WKNW_ENCAP_RFC_1042 && table[i].Type != WKNW_ENCAP_802_1H) continue;
        if (table[i].EtherType == type) return table[i].Type;
        if (table[i].EtherType == 0 && !wildcard) wildcard = table[i].Type;
    }
    if (wildcard) return wildcard;
    return type == 0x80F3u || type == 0x8137u ? WKNW_ENCAP_802_1H : WKNW_ENCAP_RFC_1042;
}

size_t WkNwEthToDot11(const WKNW_U8 *eth, size_t length, const WKNW_U8 bssid[6],
    int ibss, const WKNW_ENCAP *table, unsigned entries, WKNW_U8 *out, size_t capacity)
{
    const WKNW_U8 *da, *sa;
    WKNW_U16 type;
    size_t payload, total;
    WKNW_U8 *body;

    if (length < WKNW_ETH_HEADER || length > WKNW_ETH_HEADER + WKNW_ETH_MTU) return 0;
    da = eth;
    sa = eth + WKNW_MAC;
    type = be16(eth + 12);
    payload = length - WKNW_ETH_HEADER;
    if (type < WKNW_ETHERTYPE_MIN) {
        /* An 802.3 length frame: its payload already starts with LLC. The
         * length field bounds it; Ethernet padding beyond it is dropped. */
        if (type > payload || type < 3) return 0;
        payload = type;
        total = WKNW_DOT11_HEADER + payload;
    } else {
        total = WKNW_DOT11_HEADER + WKNW_LLC_SNAP + payload;
    }
    if (total > capacity) return 0;

    out[0] = FC0_TYPE_DATA;
    out[1] = ibss ? 0 : FC1_TO_DS;
    out[2] = out[3] = 0;                     /* duration: the station's */
    if (ibss) {
        copyBytes(out + 4, da, WKNW_MAC);
        copyBytes(out + 10, sa, WKNW_MAC);
        copyBytes(out + 16, bssid, WKNW_MAC);
    } else {
        copyBytes(out + 4, bssid, WKNW_MAC);
        copyBytes(out + 10, sa, WKNW_MAC);
        copyBytes(out + 16, da, WKNW_MAC);
    }
    out[22] = out[23] = 0;                   /* sequence control: the station's */
    body = out + WKNW_DOT11_HEADER;
    if (type < WKNW_ETHERTYPE_MIN) {
        copyBytes(body, eth + WKNW_ETH_HEADER, payload);
        return total;
    }
    body[0] = 0xAA;
    body[1] = 0xAA;
    body[2] = 0x03;
    body[3] = 0x00;
    body[4] = 0x00;
    body[5] = encapFor(type, table, entries) == WKNW_ENCAP_802_1H ? 0xF8 : 0x00;
    body[6] = eth[12];
    body[7] = eth[13];
    copyBytes(body + WKNW_LLC_SNAP, eth + WKNW_ETH_HEADER, payload);
    return total;
}

size_t WkNwDot11HeaderLength(const WKNW_U8 *fc)
{
    size_t n = WKNW_DOT11_HEADER;
    if ((fc[0] & FC0_TYPE_MASK) != FC0_TYPE_DATA) return n;
    if ((fc[1] & (FC1_TO_DS | FC1_FROM_DS)) == (FC1_TO_DS | FC1_FROM_DS)) n += WKNW_MAC;
    if (fc[0] & FC0_SUB_QOS) {
        n += 2;
        if (fc[1] & FC1_ORDER) n += 4;
    }
    return n;
}

int WkNwDot11ToEth(const WKNW_U8 *msdu, size_t length, WKNW_U8 *out, size_t capacity,
    size_t *written)
{
    const WKNW_U8 *da, *sa, *body;
    size_t header, bodyLength, total;
    WKNW_U8 ds, addresses[2 * WKNW_MAC];

    *written = 0;
    if (length < 2) return WKNW_RX_SHORT;
    if ((msdu[0] & 0x03) != 0 || (msdu[0] & FC0_TYPE_MASK) != FC0_TYPE_DATA) return WKNW_RX_NOT_DATA;
    if ((msdu[0] & 0xF0u) == 0xD0u) return WKNW_RX_NOT_DATA;    /* reserved subtype */
    if (msdu[0] & FC0_SUB_NULL) return WKNW_RX_NULL;
    header = WkNwDot11HeaderLength(msdu);
    if (length < header + 3) return WKNW_RX_SHORT;
    /* A station de-aggregates an A-MSDU before it indicates the MSDUs; one
     * that arrives whole (QoS control's A-MSDU present bit) is not ours to
     * split, and is dropped rather than taken for LLC. */
    if ((msdu[0] & FC0_SUB_QOS) && (msdu[header - ((msdu[1] & FC1_ORDER) ? 6 : 2)] & 0x80u))
        return WKNW_RX_NOT_DATA;
    ds = (WKNW_U8)(msdu[1] & (FC1_TO_DS | FC1_FROM_DS));
    switch (ds) {
    case FC1_FROM_DS:                       da = msdu + 4;  sa = msdu + 16; break;
    case FC1_TO_DS:                         da = msdu + 16; sa = msdu + 10; break;
    case FC1_TO_DS | FC1_FROM_DS:           da = msdu + 16; sa = msdu + 24; break;
    default:                                da = msdu + 4;  sa = msdu + 10; break;
    }
    body = msdu + header;
    bodyLength = length - header;
    /* out may be msdu itself (the layer converts in its receive copy): the
     * addresses are taken first, and the body moves down in ascending
     * order, the Ethernet header (14) being shorter than any 802.11 one. */
    copyBytes(addresses, da, WKNW_MAC);
    copyBytes(addresses + WKNW_MAC, sa, WKNW_MAC);
    if (bodyLength >= WKNW_LLC_SNAP && body[0] == 0xAA && body[1] == 0xAA && body[2] == 0x03 &&
            body[3] == 0x00 && body[4] == 0x00 && (body[5] == 0x00 || body[5] == 0xF8) &&
            be16(body + 6) >= WKNW_ETHERTYPE_MIN) {
        total = WKNW_ETH_HEADER + bodyLength - WKNW_LLC_SNAP;
        if (total > capacity || total > WKNW_ETH_HEADER + WKNW_ETH_MTU) return WKNW_RX_TOO_LONG;
        copyBytes(out, addresses, 2 * WKNW_MAC);
        out[12] = body[6];
        out[13] = body[7];
        copyBytes(out + WKNW_ETH_HEADER, body + WKNW_LLC_SNAP, bodyLength - WKNW_LLC_SNAP);
    } else {
        /* Any other LLC: an 802.3 frame whose length field is the body's. */
        total = WKNW_ETH_HEADER + bodyLength;
        if (total > capacity || bodyLength > WKNW_ETH_MTU) return WKNW_RX_TOO_LONG;
        copyBytes(out, addresses, 2 * WKNW_MAC);
        out[12] = (WKNW_U8)(bodyLength >> 8);
        out[13] = (WKNW_U8)bodyLength;
        copyBytes(out + WKNW_ETH_HEADER, body, bodyLength);
    }
    *written = total;
    return WKNW_RX_OK;
}

int WkNwIsEapol(const WKNW_U8 *eth, size_t length)
{
    return length >= WKNW_ETH_HEADER && be16(eth + 12) == WKNW_ETHERTYPE_EAPOL;
}

void WkNwSendContext(WKNW_U8 context[WKNW_SEND_CONTEXT_SIZE], int eapol)
{
    clearBytes(context, WKNW_SEND_CONTEXT_SIZE);
    context[0] = OBJECT_TYPE_DEFAULT;
    context[1] = 1;
    put16(context + 2, WKNW_SEND_CONTEXT_SIZE);
    /* EAPOL always so: the image encrypts it with the key-mapping key it
     * holds when it transmits, and sends it clear when it holds none (record
     * 0115, section 3.5) */
    put16(context + 4, eapol ? WKNW_EXEMPT_NO_KEY : WKNW_EXEMPT_NONE);
    put32(context + 8, WKNW_PHY_ID_ANY);
}

/* ---- The OID converters (record 0115, section 3.3) ----
 *
 * x86 layouts (windot11.h of WDK 8.1; the layout check in the test):
 * NDIS_OBJECT_HEADER Type, Revision, Size (USHORT); the DOT11 lists a
 * header, uNumOfEntries at 4, uTotalNumOfEntries at 8, the entries at 12;
 * DOT11_SSID uSSIDLength then 32 bytes; DOT11_SCAN_REQUEST_V2 dot11BSSType
 * 0, dot11BSSID 4, dot11ScanType 12, bRestrictedScan 16, udot11SSIDsOffset
 * 20, uNumOfdot11SSIDs 24, bUseRequestIE 28, uRequestIDsOffset 32,
 * uNumOfRequestIDs 36, uPhyTypeInfosOffset 40, uNumOfPhyTypeInfos 44,
 * uIEsOffset 48, uIEsLength 52, ucBuffer 56; DOT11_RESET_REQUEST type 0,
 * MAC 4, bSetDefaultMIB 10, 12 bytes; DOT11_POWER_MGMT_MODE mode 0, level
 * 4, listen interval 8, AID 10, bReceiveDTIMs 12, 16 bytes;
 * DOT11_CIPHER_KEY_MAPPING_KEY_VALUE peer 0, algorithm 8, direction 12,
 * bDelete 16, bStatic 17, usKeyLength 18, ucKey 20; DOT11_CIPHER_DEFAULT_KEY_VALUE
 * header 0, uKeyIndex 4, algorithm 8, MAC 12, bDelete 18, bStatic 19,
 * usKeyLength 20, ucKey 22 (sizeof 24); DOT11_BSS_ENTRY uPhyId 0, centre
 * frequency 4, BSSID 16, BSS type 24, lRSSI 28, link quality 32, in
 * regulatory domain 36, beacon period 38, timestamp 40, host timestamp 48,
 * capability 56, uBufferLength 60, ucBuffer 64; DOT11_ASSOCIATION_COMPLETION_PARAMETERS
 * header 0, MAC 4, uStatus 12, bReAssocReq 16, bReAssocResp 17, request
 * offset and size 20 and 24, response 28 and 32, beacon 36 and 40.
 * NDIS 5.1 (ntddndis.h of WDK 7.1, as src/qa/wkwltest/wkwlpure.c): see
 * that file's head comment. */

#define OBJECT_REVISION_1   1u
#define LIST_HEADER         12u
#define SSID_SIZE           36u
#define SCAN_FIXED          56u
#define KEY_ARRAY_HEADER    12u
#define KEY_MAPPING_FIXED   20u
#define DEFAULT_KEY_FIXED   22u
#define BSS_ENTRY_FIXED     64u
#define BSSID_EX_FIXED      116u
#define FIXED_IES           12u
#define ASSOC_INFO          40u
#define ASSOC_PARAMS_MIN    44u
#define KEY_PAIRWISE        0x40000000u
#define KEY_RSC             0x20000000u     /* KeyRSC is valid (ntddndis.h) */
#define KEY_AUTHENTICATOR   0x10000000u     /* Authenticator's key (record 0115) */
#define KEY_TRANSMIT        0x80000000u

static WKNW_U32 get16(const WKNW_U8 *p)
{
    return (WKNW_U32)(p[0] | (p[1] << 8));
}

static WKNW_U32 get32(const WKNW_U8 *p)
{
    return get16(p) | (get16(p + 2) << 16);
}

static void putHeader(WKNW_U8 *out, WKNW_U32 size)
{
    out[0] = OBJECT_TYPE_DEFAULT;
    out[1] = OBJECT_REVISION_1;
    put16(out + 2, size);
}

static size_t putList(WKNW_U8 *out, size_t capacity, WKNW_U32 entries, size_t entrySize,
    WKNW_U32 sizeofStruct)
{
    size_t n;
    if (entries > (capacity - (capacity < LIST_HEADER ? capacity : LIST_HEADER)) / entrySize) return 0;
    n = LIST_HEADER + entries * entrySize;
    if (n < sizeofStruct) n = sizeofStruct;
    if (n > capacity) return 0;
    clearBytes(out, n);
    putHeader(out, sizeofStruct);
    put32(out + 4, entries);
    put32(out + 8, entries);
    return n;
}

void WkNwLatchInit(WKNW_LATCH *latch)
{
    clearBytes((WKNW_U8 *)latch, sizeof *latch);
    latch->Auth = WKNW_AUTH_OPEN;
    latch->Encryption = WKNW_ENC_NONE;
    latch->Infrastructure = WKNW_INFRA_BSS;
}

unsigned WkNwAuthAlgorithms(WKNW_U32 auth, WKNW_U32 out[2])
{
    switch (auth) {
    case WKNW_AUTH_OPEN:    out[0] = WKNW_DOT11_AUTH_OPEN; return 1;
    case WKNW_AUTH_SHARED:  out[0] = WKNW_DOT11_AUTH_SHARED; return 1;
    case WKNW_AUTH_AUTO:    out[0] = WKNW_DOT11_AUTH_OPEN; out[1] = WKNW_DOT11_AUTH_SHARED; return 2;
    case WKNW_AUTH_WPA:     out[0] = WKNW_DOT11_AUTH_WPA; return 1;
    case WKNW_AUTH_WPAPSK:  out[0] = WKNW_DOT11_AUTH_WPA_PSK; return 1;
    case WKNW_AUTH_WPANONE: out[0] = WKNW_DOT11_AUTH_WPA_NONE; return 1;
    case WKNW_AUTH_WPA2:    out[0] = WKNW_DOT11_AUTH_RSNA; return 1;
    case WKNW_AUTH_WPA2PSK: out[0] = WKNW_DOT11_AUTH_RSNA_PSK; return 1;
    }
    return 0;
}

unsigned WkNwUnicastCiphers(WKNW_U32 enc, WKNW_U32 out[2])
{
    switch (enc) {
    case WKNW_ENC_NONE: out[0] = WKNW_DOT11_CIPHER_NONE; return 1;
    case WKNW_ENC_WEP:  out[0] = WKNW_DOT11_CIPHER_WEP; return 1;
    case WKNW_ENC_TKIP: out[0] = WKNW_DOT11_CIPHER_TKIP; return 1;
    case WKNW_ENC_CCMP: out[0] = WKNW_DOT11_CIPHER_CCMP; return 1;
    }
    return 0;
}

unsigned WkNwMulticastCiphers(WKNW_U32 enc, WKNW_U32 out[3])
{
    switch (enc) {
    case WKNW_ENC_NONE: out[0] = WKNW_DOT11_CIPHER_NONE; return 1;
    case WKNW_ENC_WEP:  out[0] = WKNW_DOT11_CIPHER_WEP; return 1;
    case WKNW_ENC_TKIP: out[0] = WKNW_DOT11_CIPHER_TKIP; out[1] = WKNW_DOT11_CIPHER_WEP; return 2;
    case WKNW_ENC_CCMP:
        /* an AP may keep a TKIP (or WEP) group key beside a CCMP pairwise key */
        out[0] = WKNW_DOT11_CIPHER_CCMP; out[1] = WKNW_DOT11_CIPHER_TKIP; out[2] = WKNW_DOT11_CIPHER_WEP;
        return 3;
    }
    return 0;
}

/* The face serves infrastructure networks only (record 0115, section 3.3):
 * dot11_BSS_type_any is for scans, and an IBSS needs its own BSSID kept
 * apart from its peers'. */
WKNW_U32 WkNwBssType(WKNW_U32 infra)
{
    (void)infra;
    return WKNW_DOT11_BSS_INFRA;
}

size_t WkNwBuildU32(WKNW_U32 value, WKNW_U8 *out, size_t capacity)
{
    if (capacity < 4) return 0;
    put32(out, value);
    return 4;
}

size_t WkNwBuildBool(int value, WKNW_U8 *out, size_t capacity)
{
    /* a BOOLEAN set as four bytes, as Windows 7 sets HIDDEN_NETWORK_ENABLED,
     * EXCLUDE_UNENCRYPTED and MEDIA_STREAMING_ENABLED (record 0115, 3.11) */
    return WkNwBuildU32(value ? 1u : 0u, out, capacity);
}

size_t WkNwBuildSsidList(const WKNW_U8 *ssid, WKNW_U32 length, WKNW_U8 *out, size_t capacity)
{
    size_t n;
    if (length > 32) return 0;
    n = putList(out, capacity, 1, SSID_SIZE, LIST_HEADER + SSID_SIZE);
    if (!n) return 0;
    put32(out + LIST_HEADER, length);
    copyBytes(out + LIST_HEADER + 4, ssid, length);
    return n;
}

size_t WkNwBuildBssidList(const WKNW_U8 *bssid, WKNW_U8 *out, size_t capacity)
{
    static const WKNW_U8 wildcard[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    size_t n = putList(out, capacity, 1, WKNW_MAC, 20);
    if (!n) return 0;
    copyBytes(out + LIST_HEADER, bssid ? bssid : wildcard, WKNW_MAC);
    return n;
}

size_t WkNwBuildEmptyMacList(WKNW_U8 *out, size_t capacity)
{
    /* no entries in a 64-byte buffer, as Windows 7 sends it (record 0115,
     * section 3.11); the header names sizeof(DOT11_MAC_ADDRESS_LIST) */
    size_t n = putList(out, capacity, 0, WKNW_MAC, 20);
    if (!n || capacity < 64) return 0;
    clearBytes(out + n, 64 - n);
    return 64;
}

size_t WkNwBuildAlgorithmList(const WKNW_U32 *ids, unsigned count, WKNW_U8 *out, size_t capacity)
{
    unsigned i;
    size_t n = putList(out, capacity, count, 4, 16);
    if (!n) return 0;
    for (i = 0; i < count; i++) put32(out + LIST_HEADER + 4 * i, ids[i]);
    return n;
}

size_t WkNwBuildExemptionList(int eapol, WKNW_U8 *out, size_t capacity)
{
    size_t n = putList(out, capacity, eapol ? 1 : 0, 6, 20);
    /* an empty list is its header alone, as Windows 7 sends it (3.11) */
    if (!n || !eapol) return n ? LIST_HEADER : 0;
    /* as Windows 7 sets it for WPA2-PSK (record 0115, section 3.11): the
     * EtherType in network byte order, exempt while no key-mapping key is
     * set, unicast frames; 18 bytes, the header naming 20 */
    out[LIST_HEADER] = 0x88;
    out[LIST_HEADER + 1] = 0x8E;
    put16(out + LIST_HEADER + 2, WKNW_EXEMPT_NO_KEY);
    put16(out + LIST_HEADER + 4, 1);        /* DOT11_EXEMPT_UNICAST */
    return LIST_HEADER + 6;
}

size_t WkNwBuildAnyPhyList(WKNW_U8 *out, size_t capacity)
{
    size_t n = putList(out, capacity, 1, 4, 16);
    if (!n) return 0;
    put32(out + LIST_HEADER, WKNW_PHY_ID_ANY);
    return n;
}

size_t WkNwBuildScanRequest(WKNW_U8 *out, size_t capacity)
{
    size_t n = SCAN_FIXED + SSID_SIZE;
    if (n > capacity) return 0;
    clearBytes(out, n);
    put32(out, WKNW_DOT11_BSS_ANY);
    clearBytes(out + 4, WKNW_MAC);
    out[4] = out[5] = out[6] = out[7] = out[8] = out[9] = 0xFF;   /* wildcard BSSID */
    put32(out + 12, 3);                     /* dot11_scan_type_auto */
    put32(out + 20, 0);                     /* the SSIDs at ucBuffer + 0 */
    put32(out + 24, 1);                     /* one SSID of length 0: any */
    /* no PHY type entries at offset 0, and uIEsOffset just past the SSID
     * with uIEsLength 0, as Windows 7 sends it to the 4965AGN's and the
     * RTL8821CU's images (record 0115, section 3.11) */
    put32(out + 48, SSID_SIZE);
    return n;
}

size_t WkNwBuildResetRequest(const WKNW_U8 mac[6], WKNW_U8 *out, size_t capacity)
{
    if (capacity < 12) return 0;
    clearBytes(out, 12);
    put32(out, 3);                          /* dot11_reset_type_phy_and_mac */
    copyBytes(out + 4, mac, WKNW_MAC);
    out[10] = 1;                            /* bSetDefaultMIB */
    return 12;
}

size_t WkNwBuildOperationMode(WKNW_U8 *out, size_t capacity)
{
    if (capacity < 8) return 0;
    put32(out, 0);
    put32(out + 4, 4);                      /* DOT11_OPERATION_MODE_EXTENSIBLE_STATION */
    return 8;
}

size_t WkNwBuildPowerMode(WKNW_U32 ndisMode, WKNW_U8 *out, size_t capacity)
{
    /* Windows 7 sets OID_DOT11_POWER_MGMT_REQUEST as one ULONG, the power
     * saving level (the Windows 7 trace: length 4, value 0): 0 none,
     * DOT11_POWER_SAVING_FAST_PSP 8, DOT11_POWER_SAVING_MAX_PSP 16. */
    static const WKNW_U32 level[3] = { 0u, 16u, 8u };   /* CAM 0, MAX_PSP 1, Fast_PSP 2 */
    if (capacity < 4 || ndisMode > 2) return 0;
    put32(out, level[ndisMode]);
    return 4;
}

static WKNW_U32 keyAlgorithm(WKNW_U32 keyLength)
{
    switch (keyLength) {
    case 5:  return WKNW_DOT11_CIPHER_WEP40;
    case 13: return WKNW_DOT11_CIPHER_WEP104;
    case 16: return WKNW_DOT11_CIPHER_CCMP;
    case 32: return WKNW_DOT11_CIPHER_TKIP;
    }
    return 0xFFFFFFFFu;
}

static int isBroadcast(const WKNW_U8 *mac)
{
    unsigned i;
    for (i = 0; i < WKNW_MAC; i++) if (mac[i] != 0xFF) return 0;
    return 1;
}

static size_t putKeyMapping(const WKNW_U8 peer[6], WKNW_U32 algorithm, int del,
    const WKNW_U8 *key, WKNW_U32 keyLength, WKNW_U8 *out, size_t capacity)
{
    size_t value = KEY_MAPPING_FIXED + keyLength, n = KEY_ARRAY_HEADER + value;
    if (n > capacity) return 0;
    clearBytes(out, n);
    putHeader(out, 16);                     /* sizeof(DOT11_BYTE_ARRAY) */
    put32(out + 4, (WKNW_U32)value);
    put32(out + 8, (WKNW_U32)value);
    out += KEY_ARRAY_HEADER;
    copyBytes(out, peer, WKNW_MAC);
    put32(out + 8, algorithm);
    put32(out + 12, 3);                     /* DOT11_DIR_BOTH */
    out[16] = (WKNW_U8)(del ? 1 : 0);
    put16(out + 18, keyLength);
    if (keyLength) copyBytes(out + KEY_MAPPING_FIXED, key, keyLength);
    return n;
}

#define KEY_DELETE  1                       /* bDelete */
#define KEY_STATIC  2                       /* bStatic */

/* A static key (a configured WEP key) stays in the image across roams and
 * reconnections until it is deleted or the image is reset; a key that is not
 * static (a WPA or WPA2 group key) is the association's, and the image drops
 * it when the association ends (DOT11_CIPHER_DEFAULT_KEY_VALUE, windot11.h). */
static size_t putDefaultKey(WKNW_U32 index, WKNW_U32 algorithm, int flags, const WKNW_U8 *key,
    WKNW_U32 keyLength, const WKNW_U8 *mac, WKNW_U8 *out, size_t capacity)
{
    size_t n = DEFAULT_KEY_FIXED + keyLength;
    if (n < 24) n = 24;
    if (n > capacity) return 0;
    clearBytes(out, n);
    putHeader(out, 24);
    put32(out + 4, index);
    put32(out + 8, algorithm);
    /* MacAddr: the associated BSSID, as Windows 7 sets a WPA2 group key
     * (record 0115, section 3.11); zero for a key set before association */
    if (mac) copyBytes(out + 12, mac, WKNW_MAC);
    out[18] = (WKNW_U8)((flags & KEY_DELETE) ? 1 : 0);
    out[19] = (WKNW_U8)((flags & KEY_STATIC) ? 1 : 0);
    put16(out + 20, keyLength);
    if (keyLength) copyBytes(out + DEFAULT_KEY_FIXED, key, keyLength);
    return n;
}

/* The ucKey bytes of a DOT11 key value (windot11.h): a WEP key as it is; a
 * CCMP key as DOT11_KEY_ALGO_CCMP (ucIV48Counter[6], ULONG ulCCMPKeyLength
 * at 8, the key at 12: 28 bytes, as the Windows 7 trace shows it); a TKIP
 * key as DOT11_KEY_ALGO_TKIP_MIC (ucIV48Counter[6], ulTKIPKeyLength at 8,
 * ulMICKeyLength at 12, the 16-byte key and the 16 bytes of MIC keys at 16,
 * receive MIC first and transmit MIC second, as in a legacy station key
 * (record 0115, question 874). ucIV48Counter carries the receive
 * counter (question 875, maintainers: "Pass the real counter
 * (Recommended)"): with bit 29 of the key index set, the low 48 bits of
 * KeyRSC, least significant byte first as the ULONGLONG holds them;
 * otherwise zero. Returns the blob's length. */
static WKNW_U32 keyBlob(WKNW_U32 algorithm, const WKNW_U8 *key, WKNW_U32 keyLength, const WKNW_U8 *rsc,
    WKNW_U8 blob[48])
{
    clearBytes(blob, 48);
    if (rsc && (algorithm == WKNW_DOT11_CIPHER_CCMP || algorithm == WKNW_DOT11_CIPHER_TKIP))
        copyBytes(blob, rsc, 6);
    if (algorithm == WKNW_DOT11_CIPHER_CCMP) {
        put32(blob + 8, 16);
        copyBytes(blob + 12, key, 16);
        return 28;
    }
    if (algorithm == WKNW_DOT11_CIPHER_TKIP) {
        put32(blob + 8, 16);
        put32(blob + 12, 16);
        copyBytes(blob + 16, key, 32);
        return 48;
    }
    copyBytes(blob, key, keyLength);
    return keyLength;
}

size_t WkNwAddKey(const WKNW_U8 *key, size_t length, int tkipGroup,
    const WKNW_U8 assoc[6], WKNW_U32 *oid, WKNW_U8 *out, size_t capacity, WKNW_U32 *status)
{
    WKNW_U32 index, keyLength, algorithm, blobLength;
    const WKNW_U8 *peer;
    WKNW_U8 blob[48];
    size_t n;
    unsigned i;
    int haveAssoc = 0;

    *status = WKNW_INVALID_LENGTH;
    if (length < 32) return 0;
    index = get32(key + 4);
    keyLength = get32(key + 8);
    WK6_WIFI_TRACE("add key index", index & 0xFFu);
    WK6_WIFI_TRACE("add key pairwise", (index & KEY_PAIRWISE) != 0);
    WK6_WIFI_TRACE("add key bytes", keyLength);
    WK6_WIFI_TRACE("add key tkip group negotiated", tkipGroup != 0);
    WK6_WIFI_TRACE("add key cipher", keyAlgorithm(keyLength));
    if (get32(key) > length || keyLength > length - 32 || 32 + keyLength > get32(key)) return 0;
    *status = WKNW_INVALID_DATA;
    algorithm = keyAlgorithm(keyLength);
    if (algorithm == 0xFFFFFFFFu || (index & 0xFFu) > 3) return 0;
    for (i = 0; assoc && i < WKNW_MAC; i++) if (assoc[i]) haveAssoc = 1;
    if (algorithm == WKNW_DOT11_CIPHER_TKIP) {
        if ((index & (KEY_PAIRWISE | KEY_AUTHENTICATOR)) || !tkipGroup || !haveAssoc) {
            *status = WKNW_NOT_SUPPORTED;
            return 0;
        }
        peer = key + 12;
        if (!isBroadcast(peer)) {
            for (i = 0; i < WKNW_MAC && peer[i] == assoc[i]; i++) ;
            if (i < WKNW_MAC) return 0;
        }
    } else if (tkipGroup && !(index & KEY_PAIRWISE)) {
        return 0;                           /* group key disagrees with the accepted association */
    }
    blobLength = keyBlob(algorithm, key + 32, keyLength, (index & KEY_RSC) ? key + 24 : NULL, blob);
    if (index & KEY_PAIRWISE) {
        /* a pairwise key is key 0; its transmit bit is not required */
        if ((index & 0xFFu) != 0) return 0;
        peer = isBroadcast(key + 12) ? assoc : key + 12;
        if (!peer) return 0;                /* no peer named and none associated */
        *oid = WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY;
        n = putKeyMapping(peer, algorithm, 0, blob, blobLength, out, capacity);
    } else {
        /* a WEP key is the profile's, static and with no address; a WPA or
         * WPA2 group key is the association's, with the AP's address */
        int wep = algorithm == WKNW_DOT11_CIPHER_WEP40 || algorithm == WKNW_DOT11_CIPHER_WEP104;
        *oid = WKNW_OID_DOT11_CIPHER_DEFAULT_KEY;
        n = putDefaultKey(index & 0xFFu, algorithm, wep ? KEY_STATIC : 0, blob, blobLength,
            haveAssoc && !wep ? assoc : NULL, out, capacity);
    }
    *status = n ? WKNW_SUCCESS : WKNW_BUFFER_TOO_SHORT;
    return n;
}

size_t WkNwRemoveKey(const WKNW_U8 *key, size_t length, const WKNW_U8 assoc[6],
    WKNW_U32 *oid, WKNW_U8 *out, size_t capacity, WKNW_U32 *status)
{
    WKNW_U32 index;
    size_t n;
    *status = WKNW_INVALID_LENGTH;
    if (length < 14) return 0;
    index = get32(key + 4);
    *status = WKNW_INVALID_DATA;
    if ((index & 0xFFu) > 3) return 0;
    if (index & KEY_PAIRWISE) {
        if (isBroadcast(key + 8) && !assoc) return 0;
        *oid = WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY;
        n = putKeyMapping(isBroadcast(key + 8) ? assoc : key + 8, WKNW_DOT11_CIPHER_NONE, 1,
            NULL, 0, out, capacity);
    } else {
        *oid = WKNW_OID_DOT11_CIPHER_DEFAULT_KEY;
        n = putDefaultKey(index & 0xFFu, WKNW_DOT11_CIPHER_NONE, KEY_DELETE, NULL, 0, NULL, out, capacity);
    }
    *status = n ? WKNW_SUCCESS : WKNW_BUFFER_TOO_SHORT;
    return n;
}

size_t WkNwAddWep(const WKNW_U8 *wep, size_t length, WKNW_U32 *oid, WKNW_U8 *out,
    size_t capacity, WKNW_U32 *status)
{
    WKNW_U32 index, keyLength, algorithm;
    size_t n;
    *status = WKNW_INVALID_LENGTH;
    if (length < 12) return 0;
    index = get32(wep + 4);
    keyLength = get32(wep + 8);
    if (get32(wep) > length || keyLength > length - 12 || 12 + keyLength > get32(wep)) return 0;
    *status = WKNW_INVALID_DATA;
    algorithm = keyLength == 5 ? WKNW_DOT11_CIPHER_WEP40 : keyLength == 13 ? WKNW_DOT11_CIPHER_WEP104 : 0;
    if (!algorithm || (index & 0xFFu) > 3) return 0;
    *oid = WKNW_OID_DOT11_CIPHER_DEFAULT_KEY;
    n = putDefaultKey(index & 0xFFu, algorithm, KEY_STATIC, wep + 12, keyLength, NULL, out, capacity);
    *status = n ? WKNW_SUCCESS : WKNW_BUFFER_TOO_SHORT;
    return n;
}

/* The IEs of a BSS entry: the element with the given id, or NULL. */
static const WKNW_U8 *findIe(const WKNW_U8 *ies, size_t length, WKNW_U8 id, WKNW_U8 *ieLength)
{
    size_t i = 0;
    while (i + 2 <= length && i + 2 + ies[i + 1] <= length) {
        if (ies[i] == id) {
            *ieLength = ies[i + 1];
            return ies + i + 2;
        }
        i += 2u + ies[i + 1];
    }
    return NULL;
}

static size_t bssidExSize(WKNW_U32 ies)
{
    return (BSSID_EX_FIXED + FIXED_IES + ies + 3u) & ~(size_t)3;
}

/* The fixed 116 bytes of an NDIS_WLAN_BSSID_EX (its Length the whole
 * record's size), read from a DOT11_BSS_ENTRY and its IEs. */
static void putBssidExFixed(const WKNW_U8 *entry, WKNW_U32 ies, WKNW_U8 *out, WKNW_U32 size)
{
    const WKNW_U8 *ie = entry + BSS_ENTRY_FIXED, *e;
    WKNW_U32 frequency = get32(entry + 4), rates = 0;
    WKNW_U8 n, i, highest = 0;

    clearBytes(out, BSSID_EX_FIXED);
    put32(out, size);
    copyBytes(out + 4, entry + 16, WKNW_MAC);
    e = findIe(ie, ies, 0, &n);
    if (e && n <= 32) {
        put32(out + 12, n);
        copyBytes(out + 16, e, n);
    }
    put32(out + 48, (get16(entry + 56) & 0x0010u) ? 1u : 0u);
    put32(out + 52, get32(entry + 28));
    put32(out + 60, 32);                                 /* Configuration.Length */
    put32(out + 64, get16(entry + 38));                  /* BeaconPeriod, Kusec */
    put32(out + 72, frequency * 1000u);                  /* DSConfig, kHz */
    put32(out + 76, 16);                                 /* FHConfig.Length */
    put32(out + 92, get32(entry + 24) == WKNW_DOT11_BSS_IBSS ? WKNW_INFRA_IBSS : WKNW_INFRA_BSS);
    for (i = 1; i != 0; i = (WKNW_U8)(i == 1 ? 50 : 0)) {
        WKNW_U8 k;
        e = findIe(ie, ies, i, &n);
        for (k = 0; e && k < n && rates < 16; k++) {
            out[96 + rates++] = e[k];
            if ((e[k] & 0x7F) > highest) highest = (WKNW_U8)(e[k] & 0x7F);
        }
    }
    /* NetworkTypeInUse: Ndis802_11DS 1, OFDM5 2, OFDM24 3 */
    put32(out + 56, frequency >= 4900u ? 2u : highest > 22 ? 3u : 1u);
    put32(out + 112, FIXED_IES + ies);
}

static void putBssidEx(const WKNW_U8 *entry, WKNW_U32 ies, WKNW_U8 *out)
{
    const WKNW_U8 *ie = entry + BSS_ENTRY_FIXED;
    WKNW_U32 size = (WKNW_U32)bssidExSize(ies);

    putBssidExFixed(entry, ies, out, size);
    clearBytes(out + BSSID_EX_FIXED, size - BSSID_EX_FIXED);
    copyBytes(out + BSSID_EX_FIXED, entry + 40, 8);      /* timestamp */
    put16(out + BSSID_EX_FIXED + 8, get16(entry + 38));
    put16(out + BSSID_EX_FIXED + 10, get16(entry + 56));
    copyBytes(out + BSSID_EX_FIXED + FIXED_IES, ie, ies);
}

#ifdef WKN6_TRACE
/* RSN and WPA both start their security parameters with a version, a
 * group suite selector and a counted list of pairwise suite selectors.
 * WPA uses a vendor IE with OUI/type 00:50:F2:01 ahead of the version.
 * Log only recognized selector types, and bound the walk by the IE. */
static void traceSecurityIe(const WKNW_U8 *ie, size_t length, int wpa)
{
    WKNW_U32 count, i;
    WK6_WIFI_TRACE("bss security ie id", wpa ? 221u : 48u);
    WK6_WIFI_TRACE("bss security ie bytes", length);
    if (wpa) {
        ie += 4;
        length -= 4;
    }
    if (length < 8) return;
    if (wpa ? (ie[2] == 0 && ie[3] == 0x50 && ie[4] == 0xF2) :
            (ie[2] == 0 && ie[3] == 0x0F && ie[4] == 0xAC))
        WK6_WIFI_TRACE("bss group suite type", ie[5]);
    count = get16(ie + 6);
    if (count > (length - 8) / 4) return;
    for (i = 0; i < count; i++) {
        const WKNW_U8 *suite = ie + 8 + 4 * i;
        if (wpa ? (suite[0] == 0 && suite[1] == 0x50 && suite[2] == 0xF2) :
                (suite[0] == 0 && suite[1] == 0x0F && suite[2] == 0xAC))
            WK6_WIFI_TRACE("bss pairwise suite type", suite[3]);
    }
}

static void traceBssEntry(const WKNW_U8 *entry, size_t length)
{
    const WKNW_U8 *ies = entry + BSS_ENTRY_FIXED;
    size_t at;
    int rsn = 0, wpa = 0;

    WK6_WIFI_TRACE("bss privacy", (get16(entry + 56) & 0x10u) != 0);
    for (at = 0; length - at >= 2;) {
        WKNW_U8 id = ies[at], bytes = ies[at + 1];
        const WKNW_U8 *ie = ies + at + 2;
        if (bytes > length - at - 2) break;
        if (id == 48) {
            rsn = 1;
            traceSecurityIe(ie, bytes, 0);
        } else if (id == 221 && bytes >= 4 &&
                   ie[0] == 0 && ie[1] == 0x50 && ie[2] == 0xF2 && ie[3] == 1) {
            wpa = 1;
            traceSecurityIe(ie, bytes, 1);
        }
        at += 2u + bytes;
    }
    WK6_WIFI_TRACE("bss rsn present", rsn);
    WK6_WIFI_TRACE("bss wpa present", wpa);
}
#endif

WKNW_U32 WkNwBssList(const WKNW_U8 *array, size_t length, WKNW_U8 *out, size_t capacity,
    size_t *needed)
{
    size_t data, at, total = 4, count = 0;
    *needed = 0;
    if (length < LIST_HEADER) return WKNW_INVALID_DATA;
    data = get32(array + 4);
    if (data > length - LIST_HEADER) return WKNW_INVALID_DATA;
    array += LIST_HEADER;
    /* first pass: sizes; entries follow one another with no padding */
    for (at = 0; at + BSS_ENTRY_FIXED <= data; ) {
        WKNW_U32 ies = get32(array + at + 60);
        if (ies > data - at - BSS_ENTRY_FIXED) return WKNW_INVALID_DATA;
        total += bssidExSize(ies);
        count++;
        at += BSS_ENTRY_FIXED + ies;
    }
    *needed = total;
    if (total > capacity) return WKNW_BUFFER_TOO_SHORT;
    WK6_WIFI_TRACE("bss returned bytes", total);
    WK6_WIFI_TRACE("bss returned entries", count);
    put32(out, (WKNW_U32)count);
    out += 4;
    for (at = 0; at + BSS_ENTRY_FIXED <= data; ) {
        WKNW_U32 ies = get32(array + at + 60);
#ifdef WKN6_TRACE
        traceBssEntry(array + at, ies);
#endif
        putBssidEx(array + at, ies, out);
        out += bssidExSize(ies);
        at += BSS_ENTRY_FIXED + ies;
    }
    return WKNW_SUCCESS;
}

int WkNwBssFind(const WKNW_U8 *array, size_t length, const WKNW_U8 bssid[6],
    WKNW_U8 out[WKNW_BSSID_EX_FIXED])
{
    size_t data, at;
    unsigned i;
    if (length < LIST_HEADER) return 0;
    data = get32(array + 4);
    if (data > length - LIST_HEADER) return 0;
    array += LIST_HEADER;
    for (at = 0; at + BSS_ENTRY_FIXED <= data; ) {
        WKNW_U32 ies = get32(array + at + 60);
        if (ies > data - at - BSS_ENTRY_FIXED) return 0;
        for (i = 0; i < WKNW_MAC && array[at + 16 + i] == bssid[i]; i++) ;
        if (i == WKNW_MAC) {
            putBssidExFixed(array + at, ies, out, (WKNW_U32)bssidExSize(ies));
            return 1;
        }
        at += BSS_ENTRY_FIXED + ies;
    }
    return 0;
}

/* Whether a DOT11_BSS_ENTRY array holds a network of this SSID (its SSID
 * element, id 0, equal in length and bytes). */
int WkNwBssHasSsid(const WKNW_U8 *array, size_t length, const WKNW_U8 *ssid, WKNW_U32 ssidLength)
{
    size_t data, at;
    const WKNW_U8 *e;
    WKNW_U8 n;
    WKNW_U32 i;
    if (length < LIST_HEADER) return 0;
    data = get32(array + 4);
    if (data > length - LIST_HEADER) return 0;
    array += LIST_HEADER;
    for (at = 0; at + BSS_ENTRY_FIXED <= data; ) {
        WKNW_U32 ies = get32(array + at + 60);
        if (ies > data - at - BSS_ENTRY_FIXED) return 0;
        e = findIe(array + at + BSS_ENTRY_FIXED, ies, 0, &n);
        if (e && n == ssidLength) {
            for (i = 0; i < n && e[i] == ssid[i]; i++) ;
            if (i == n) {
                WK6_WIFI_TRACE("connect candidate entry bytes", BSS_ENTRY_FIXED + ies);
                WK6_WIFI_TRACE("connect candidate ie bytes", ies);
                return 1;
            }
        }
        at += BSS_ENTRY_FIXED + ies;
    }
    return 0;
}

WKNW_U32 WkNwAssociationInfo(const WKNW_U8 *p, size_t length, WKNW_U8 *out, size_t capacity,
    size_t *needed)
{
    WKNW_U32 reqOff, reqSize, respOff, respSize, reqFixed, reqIes = 0, respIes = 0;
    *needed = 0;
    if (length < ASSOC_PARAMS_MIN) return WKNW_INVALID_DATA;
    reqOff = get32(p + 20); reqSize = get32(p + 24);
    respOff = get32(p + 28); respSize = get32(p + 32);
    if (reqOff > length || reqSize > length - reqOff || respOff > length || respSize > length - respOff)
        return WKNW_INVALID_DATA;
    reqFixed = p[16] ? 10u : 4u;                       /* capability, listen interval, current AP */
    if (reqSize >= reqFixed) reqIes = reqSize - reqFixed;
    if (respSize >= 6) {
        respIes = respSize - 6;
        WK6_WIFI_TRACE("association response status", get16(p + respOff + 2));
    }
    *needed = ASSOC_INFO + reqIes + respIes;
    if (*needed > capacity) return WKNW_BUFFER_TOO_SHORT;
    clearBytes(out, *needed);
    put32(out, ASSOC_INFO);
    if (reqSize >= reqFixed) {
        put16(out + 4, p[16] ? 7u : 3u);              /* capabilities, listen interval, current AP */
        copyBytes(out + 6, p + reqOff, 4);
        if (p[16]) copyBytes(out + 10, p + reqOff + 4, WKNW_MAC);
        put32(out + 16, reqIes);
        put32(out + 20, ASSOC_INFO);
        copyBytes(out + ASSOC_INFO, p + reqOff + reqFixed, reqIes);
    }
    if (respSize >= 6) {
        put16(out + 24, 7);                            /* capabilities, status, association id */
        copyBytes(out + 26, p + respOff, 6);
        put32(out + 32, respIes);
        put32(out + 36, ASSOC_INFO + reqIes);
        copyBytes(out + ASSOC_INFO + reqIes, p + respOff + 6, respIes);
    }
    WK6_WIFI_TRACE("association returned bytes", *needed);
    WK6_WIFI_TRACE("association request ie bytes", get32(out + 16));
    WK6_WIFI_TRACE("association request ie offset", get32(out + 20));
    WK6_WIFI_TRACE("association response ie bytes", get32(out + 32));
    WK6_WIFI_TRACE("association response ie offset", get32(out + 36));
    return WKNW_SUCCESS;
}

/* ---- The connect controller (record 0115, section 3.4) ----
 *
 * ExtSTA's two states (Microsoft's "Extensible Station Operating States"):
 * INIT, where the connection policy is set, and OP, entered only by a set
 * of OID_DOT11_CONNECT_REQUEST and left only by OID_DOT11_DISCONNECT_REQUEST
 * or a reset. CONNECTING, CONNECTED, ROAMING and LEAVING are OP; BRINGUP
 * and IDLE are INIT. Requests are queued in order and issued one at a time
 * by the caller (WkNwCtlNext, WkNwCtlDone). */

static WKNW_REQ *enqueue(WKNW_CTL *c, WKNW_U32 oid, WKNW_U32 type, int mandatory)
{
    WKNW_REQ *r;
    if (c->Count >= WKNW_QUEUE) return NULL;
    r = &c->Queue[(c->Head + c->Count++) % WKNW_QUEUE];
    clearBytes((WKNW_U8 *)r, sizeof *r);
    r->Oid = oid;
    r->Type = type;
    r->Mandatory = mandatory;
    return r;
}

static void queueU32(WKNW_CTL *c, WKNW_U32 oid, WKNW_U32 v)
{
    WKNW_REQ *r = enqueue(c, oid, WKNW_REQ_SET, 0);
    if (r) r->Length = (WKNW_U32)WkNwBuildU32(v, r->Data, WKNW_REQ_DATA);
}

static void queueBool(WKNW_CTL *c, WKNW_U32 oid, int v)
{
    WKNW_REQ *r = enqueue(c, oid, WKNW_REQ_SET, 0);
    if (r) r->Length = (WKNW_U32)WkNwBuildBool(v, r->Data, WKNW_REQ_DATA);
}

static void indicate(WKNW_CTL *c, unsigned what)
{
    /* two of the same in a row say nothing more */
    if (c->IndCount && c->Ind[c->IndCount - 1] == what) return;
    if (c->IndCount < WKNW_INDICATIONS) c->Ind[c->IndCount++] = what;
}

static void flushQueue(WKNW_CTL *c)
{
    unsigned i;
    /* An issued head stays because its completion is owed. Its sequence
     * is given up, so a refusal no longer stops a connect and a confirmed
     * reset clears the scan markers (record 0143). */
    for (i = c->HeadIssued ? 1u : 0u; i < c->Count; i++)
        if (c->Queue[(c->Head + i) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_SCAN_REQUEST) c->ScanDropped = 1;
    c->Count = c->Count && c->HeadIssued ? 1u : 0u;
    if (c->Count) {
        c->Queue[c->Head].Required = 0;
        c->Queue[c->Head].ConnectLedReset = 0;
    }
}

/* The scans not yet issued are superseded by a disconnect: they go, the
 * rest keeps its order (an issued head stays where it is). */
static void dropScans(WKNW_CTL *c)
{
    unsigned from, to;
    from = to = c->HeadIssued ? 1u : 0u;
    for (; from < c->Count; from++) {
        const WKNW_REQ *r = &c->Queue[(c->Head + from) % WKNW_QUEUE];
        if (r->Oid == WKNW_OID_DOT11_SCAN_REQUEST) {
            c->ScanDropped = 1;
            continue;
        }
        if (to != from) c->Queue[(c->Head + to) % WKNW_QUEUE] = *r;
        to++;
    }
    c->Count = to;
}

static int allPhysOff(const WKNW_CTL *c)
{
    return (c->PhySeen[0] || c->PhySeen[1]) && c->PhyOff[0] == c->PhySeen[0] && c->PhyOff[1] == c->PhySeen[1];
}

static void loseAssociation(WKNW_CTL *c)
{
    if (c->Associated) indicate(c, WKNW_IND_DISCONNECT);
    c->Associated = 0;
}

static void queueDefaults(WKNW_CTL *c)
{
    WKNW_REQ *r;
    /* PHY and MAC auto-configuration on (DOT11_PHY_AUTO_CONFIG_ENABLED_FLAG
     * 1 | DOT11_MAC_AUTO_CONFIG_ENABLED_FLAG 2) */
    queueU32(c, WKNW_OID_DOT11_AUTO_CONFIG_ENABLED, 3);
    queueU32(c, WKNW_OID_DOT11_DESIRED_BSS_TYPE, WKNW_DOT11_BSS_INFRA);
    if ((r = enqueue(c, WKNW_OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST, WKNW_REQ_SET, 0)) != NULL)
        r->Length = (WKNW_U32)WkNwBuildEmptyMacList(r->Data, WKNW_REQ_DATA);
    if ((r = enqueue(c, WKNW_OID_DOT11_DESIRED_PHY_LIST, WKNW_REQ_SET, 0)) != NULL)
        r->Length = (WKNW_U32)WkNwBuildAnyPhyList(r->Data, WKNW_REQ_DATA);
    queueBool(c, WKNW_OID_DOT11_SAFE_MODE_ENABLED, 0);
    queueBool(c, WKNW_OID_DOT11_HIDDEN_NETWORK_ENABLED, 0);
    queueBool(c, WKNW_OID_DOT11_MEDIA_STREAMING_ENABLED, 0);
    queueU32(c, WKNW_OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD, 2000);  /* ms */
    /* No OID_DOT11_NIC_POWER_STATE: the reset leaves the radio on, Windows 7
     * sets it only when the user turns the radio off or on, and the
     * RTL8821CU's image writes the setting to its registry key when it is set
     * (record 0115, section 3.11). */
}

static void queueConnect(WKNW_CTL *c)
{
    WKNW_U32 ids[3], out;
    unsigned n, i;
    int reset, multicastSent, bssidSent, scanBusy = c->ScanBusy;
    WKNW_REQ *r;
    const WKNW_LATCH *l = &c->Latch;

    c->ScanBusy = 0;                    /* the glue's word holds for this connect only */
    /* scans not yet sent go: the connect takes their place (a scan the
     * image has would only delay it); one already sent stays tracked */
    dropScans(c);
    /* the whole sequence or nothing: a policy without its connect request
     * would leave the controller in CONNECTING with nothing to complete it */
    if (WKNW_QUEUE - c->Count < 13u + WKNW_WEP_KEYS + 1u) {
        c->ConnectPending = 1;
        return;
    }
    /* Windows 7's order (the MT7612U and RTL8821CU traces, record 0115,
     * section 3.11). A reset to the default MIB first, as Windows 7 sent it
     * before the RTL8821CU's connect, only where the image is in OP (a
     * connect request went since the last reset or disconnect); from INIT
     * the policy goes at once, as Windows 7 sent it to the MT7612U, since a
     * reset's seconds let Wireless Zero Configuration give the SSID up before
     * the connect completes (record 0115, section 3.4).
     * An issued reset of a sequence given up for this one serves it. The
     * requests the profile depends on are required: a refused one stops the
     * connect (WkNwCtlDone) */
    /* a list set of a sequence given up, still out, may complete after this
     * sequence is built and leave its list in the image: it counts as sent */
    out = c->Count && c->HeadIssued ? c->Queue[c->Head].Oid : 0;
    multicastSent = c->MulticastSent || out == WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM;
    bssidSent = c->BssidSent || out == WKNW_OID_DOT11_DESIRED_BSSID_LIST;
    /* From INIT with a scan the upper asked for (or a list read prompted)
     * still with the image (the glue's ScanBusy, for an SSID set it holds),
     * the same reset leads: it ends the scan, which the image otherwise
     * finishes before it takes the policy (DESIRED_BSS_TYPE waited 7 to 8
     * seconds with one out on the real T2UB under 98 SE and ME), and the
     * SSID set it serves is held until the connect ends (record 0115,
     * section 3.4), so the reset's time no longer runs against Wireless
     * Zero Configuration's 2 seconds. That reset only saves time: it is not
     * required, so an image that refuses it mid-scan connects as before,
     * and the sequence is built as with no reset (the wildcard BSSID list
     * and AES's multicast list undo an earlier connect's either way). */
    reset = 1;
    if (c->Count && c->HeadIssued && c->Queue[c->Head].Oid == WKNW_OID_DOT11_RESET_REQUEST &&
            c->Queue[c->Head].Data[10]) {
        /* Taking over the reset keeps its existing ConnectLedReset value;
         * a scan-ending one stays optional while the image is in INIT */
        if (!c->Queue[c->Head].ScanReset || c->ImageOp) {
            c->Queue[c->Head].Required = 1;
            c->Queue[c->Head].ScanReset = 0;
        } else {
            reset = 0;
        }
    } else if (!c->ImageOp && !scanBusy)
        reset = 0;
    else if ((r = enqueue(c, WKNW_OID_DOT11_RESET_REQUEST, WKNW_REQ_METHOD, 0)) != NULL) {
        r->Length = (WKNW_U32)WkNwBuildResetRequest(c->Mac, r->Data, WKNW_REQ_DATA);
        r->ConnectLedReset = 1;
        if (c->ImageOp) {
            r->Required = 1;
        } else {
            r->ScanReset = 1;
            reset = 0;
        }
    }
    if ((r = enqueue(c, WKNW_OID_DOT11_DESIRED_SSID_LIST, WKNW_REQ_SET, 0)) != NULL) {
        r->Length = (WKNW_U32)WkNwBuildSsidList(l->Ssid, l->SsidLength, r->Data, WKNW_REQ_DATA);
        r->Required = 1;
    }
    queueU32(c, WKNW_OID_DOT11_DESIRED_BSS_TYPE, WkNwBssType(l->Infrastructure));
    queueBool(c, WKNW_OID_DOT11_HIDDEN_NETWORK_ENABLED, 0);
    n = WkNwAuthAlgorithms(l->Auth, ids);
    if (n && (r = enqueue(c, WKNW_OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM, WKNW_REQ_SET, 0)) != NULL) {
        r->Length = (WKNW_U32)WkNwBuildAlgorithmList(ids, n, r->Data, WKNW_REQ_DATA);
        r->Required = 1;
    }
    n = WkNwUnicastCiphers(l->Encryption, ids);
    /* the cipher lists in the buffers Windows 7 sends them in (48 and 40
     * bytes, the rest zero; the MT7612U trace): the RTL8821CU's image refused
     * a 16-byte multicast list as too short */
    if (n && (r = enqueue(c, WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM, WKNW_REQ_SET, 0)) != NULL) {
        r->Required = 1;
        if ((r->Length = (WKNW_U32)WkNwBuildAlgorithmList(ids, n, r->Data, WKNW_REQ_DATA)) != 0 && r->Length < 48)
            r->Length = 48;
    }
    /* Windows 7 leaves the multicast ciphers at their default for WPA2-PSK
     * (record 0115, section 3.11): the image then takes the AP's group
     * cipher. With no reset after an earlier profile's list, AES's list is
     * sent in its place (the association policy still applies, section 3.4). */
    n = l->Encryption == WKNW_ENC_CCMP && (reset || !multicastSent) ? 0 :
        WkNwMulticastCiphers(l->Encryption, ids);
    WK6_WIFI_TRACE("connect queued group cipher count", n);
    if (n && (r = enqueue(c, WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM, WKNW_REQ_SET, 0)) != NULL &&
            (r->Length = (WKNW_U32)WkNwBuildAlgorithmList(ids, n, r->Data, WKNW_REQ_DATA)) != 0 && r->Length < 40)
        r->Length = 40;
    if ((r = enqueue(c, WKNW_OID_DOT11_EXCLUDE_UNENCRYPTED, WKNW_REQ_SET, 0)) != NULL) {
        r->Length = (WKNW_U32)WkNwBuildBool(l->PrivacyFilter || l->Encryption != WKNW_ENC_NONE, r->Data, WKNW_REQ_DATA);
        r->Required = 1;
    }
    if ((r = enqueue(c, WKNW_OID_DOT11_PRIVACY_EXEMPTION_LIST, WKNW_REQ_SET, 0)) != NULL) {
        r->Length = (WKNW_U32)WkNwBuildExemptionList(l->PrivacyFilter != 0 || l->Auth >= WKNW_AUTH_WPA,
            r->Data, WKNW_REQ_DATA);
        r->Required = 1;
    }
    if ((r = enqueue(c, WKNW_OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST, WKNW_REQ_SET, 0)) != NULL)
        r->Length = (WKNW_U32)WkNwBuildEmptyMacList(r->Data, WKNW_REQ_DATA);
    /* Windows 7 sets no BSSID list; one is set for an OID_802_11_BSSID,
     * and the wildcard follows a specific one the image may hold when no
     * reset leads (a reset restores the default), both required */
    if (l->BssidSet || (bssidSent && !reset)) {
        if ((r = enqueue(c, WKNW_OID_DOT11_DESIRED_BSSID_LIST, WKNW_REQ_SET, 0)) != NULL) {
            r->Length = (WKNW_U32)WkNwBuildBssidList(l->BssidSet ? l->Bssid : NULL, r->Data, WKNW_REQ_DATA);
            r->Required = 1;            /* refused, the image may keep a specific list */
        }
    }
    for (i = 0; i < WKNW_WEP_KEYS; i++)
        if (c->Wep[i].Length && (r = enqueue(c, WKNW_OID_DOT11_CIPHER_DEFAULT_KEY, WKNW_REQ_SET, 0)) != NULL)
            *r = c->Wep[i];
    /* a transmit key asked for but not yet taken goes in place of the
     * latched one, which it replaces only once the image takes it */
    if (c->WepTransmitAsked >= 0)
        queueU32(c, WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID, (WKNW_U32)c->WepTransmitAsked);
    else if (c->WepTransmit >= 0)
        queueU32(c, WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID, (WKNW_U32)c->WepTransmit);
    enqueue(c, WKNW_OID_DOT11_CONNECT_REQUEST, WKNW_REQ_SET, 0);
    c->ConnectPending = 0;
    c->ConnectIssued = 0;
    c->AssocKnown = 0;
    /* the policy this attempt asked for, which its associations are held to */
    c->AttemptAuth = l->Auth;
    c->AttemptEncryption = l->Encryption;
    c->AttemptBssidSet = l->BssidSet;
    copyBytes(c->AttemptBssid, l->Bssid, WKNW_MAC);
    c->State = WKNW_CONNECTING;
}

/* A reset (method request) works in INIT and in OP; it returns the image to
 * INIT with its default MIB, so the defaults follow it. Mandatory: if it
 * fails, the image's state is unknown and the adapter is taken down. */
static void queueReset(WKNW_CTL *c)
{
    WKNW_REQ *r;
    if ((r = enqueue(c, WKNW_OID_DOT11_RESET_REQUEST, WKNW_REQ_METHOD, 1)) != NULL)
        r->Length = (WKNW_U32)WkNwBuildResetRequest(c->Mac, r->Data, WKNW_REQ_DATA);
    queueDefaults(c);
    /* owed until the image takes it, whatever happens to the queue meanwhile
     * (a radio-off flushes it) */
    c->ResetOwed = 1;
    c->State = WKNW_BRINGUP;
}

/* The operation mode, the reset and the defaults: the adapter's bring-up. */
static void queueBringUp(WKNW_CTL *c)
{
    WKNW_REQ *r;
    if ((r = enqueue(c, WKNW_OID_DOT11_CURRENT_OPERATION_MODE, WKNW_REQ_SET, 1)) != NULL)
        r->Length = (WKNW_U32)WkNwBuildOperationMode(r->Data, WKNW_REQ_DATA);
    queueReset(c);
}

/* A disconnect: superseded scans go first, and if the queue is still full,
 * everything not issued, so that the disconnect always has its slot before
 * the controller waits in LEAVING for its completion. */
static void queueLeave(WKNW_CTL *c)
{
    dropScans(c);
    if (c->Count >= WKNW_QUEUE) flushQueue(c);
    enqueue(c, WKNW_OID_DOT11_DISCONNECT_REQUEST, WKNW_REQ_SET, 0);
    c->State = WKNW_LEAVING;
}

/* Out of OP: a disconnect, except while the connection operation is still
 * open (its CONNECTION_COMPLETION owed), when the image must refuse one
 * (WDK, OID_DOT11_DISCONNECT_REQUEST): a reset cancels the operation and
 * settles INIT, the defaults after it. */
static void leaveOp(WKNW_CTL *c)
{
    if (!c->ConnectOpen) {
        queueLeave(c);
        return;
    }
    c->ConnectOpen = 0;
    flushQueue(c);
    queueReset(c);
}

/* A failed connection operation. The WDK's guidelines return the image to
 * INIT, where a disconnect is refused; the MT7612U's image instead stayed
 * in OP and associated again by itself after a completion of status 6 (the
 * emulator reading nwifi-mt-xpint-wpa2-r9), where every policy set is
 * refused. A reset settles both: INIT with the defaults, then a connect
 * still pending. */
static void settleFailed(WKNW_CTL *c)
{
    flushQueue(c);
    queueReset(c);
}

void WkNwCtlInit(WKNW_CTL *c, const WKNW_U8 mac[6])
{
    clearBytes((WKNW_U8 *)c, sizeof *c);
    WkNwLatchInit(&c->Latch);
    copyBytes(c->Mac, mac, WKNW_MAC);
    c->WepTransmit = c->WepTransmitAsked = -1;
    c->State = c->Before = WKNW_DOWN;
}

/* The radio back on, nothing of the face's out: the image's state as the
 * completions left it decides (ImageOp), the state before the radio-off
 * only whether a connect follows. */
static void radioOn(WKNW_CTL *c)
{
    enum WKNW_STATE was = c->Before;
    int wanted = was != WKNW_IDLE && was != WKNW_BRINGUP && c->Latch.SsidSet;
    c->Before = WKNW_DOWN;
    c->RadioOnWait = 0;
    if (c->ResetOwed) {
        /* a reset owed while the radio was off (a reload of the defaults),
         * which settles INIT and OP alike */
        queueReset(c);
    } else if (!c->ImageOp) {
        queueDefaults(c);
        c->State = WKNW_BRINGUP;
    } else {
        leaveOp(c);                     /* still in OP: a disconnect, or a reset while its operation is open */
    }
    if (wanted) c->ConnectPending = 1;
}

void WkNwCtlBringUp(WKNW_CTL *c)
{
    c->RadioOnWait = 0;
    flushQueue(c);
    queueBringUp(c);
    indicate(c, WKNW_IND_DISCONNECT);
}

void WkNwCtlSetSsid(WKNW_CTL *c, const WKNW_U8 *ssid, WKNW_U32 length, int available)
{
    if (length > 32) length = 32;
    copyBytes(c->Latch.Ssid, ssid, length);
    c->Latch.SsidLength = length;
    if (!available) {
        /* a network not in the list (Wireless Zero Configuration's random
         * SSID among them): Windows 7 connects to no profile whose network
         * is not available, and with HIDDEN_NETWORK_ENABLED false the image
         * could only fail it, after its whole candidate search */
        WkNwCtlDisassociate(c);
        return;
    }
    c->Latch.SsidSet = 1;
    switch (c->State) {
    case WKNW_IDLE:
        queueConnect(c);
        break;
    case WKNW_CONNECTING:
    case WKNW_CONNECTED:
    case WKNW_ROAMING:
        /* not sent yet, or the image in OP: the sequence's reset settles
         * either, so the sequence is built again in place (a request already
         * out completes first) */
        loseAssociation(c);
        WkNwCtlRebuildConnect(c);
        break;
    default:            /* BRINGUP, LEAVING, DOWN: applied when INIT is reached */
        c->ConnectPending = 1;
        break;
    }
}

void WkNwCtlRebuildConnect(WKNW_CTL *c)
{
    int connectLedReset = c->Count && c->HeadIssued && c->Queue[c->Head].ConnectLedReset;

    flushQueue(c);
    /* The issued reset still leads a connect after the queue is rebuilt. */
    if (connectLedReset) c->Queue[c->Head].ConnectLedReset = 1;
    queueConnect(c);
}

void WkNwCtlDisassociate(WKNW_CTL *c)
{
    c->ConnectPending = 0;
    c->Latch.SsidSet = 0;               /* no connect wanted until the next SSID set */
    switch (c->State) {
    case WKNW_CONNECTING:
        if (!c->ConnectIssued) {
            flushQueue(c);
            /* the image is in INIT, unless a given-up attempt's connect
             * request went and the sequence's reset, now dropped, did not
             * follow it: then it is left as from OP (a reset already out
             * still settles it) */
            if (c->ImageOp && !(c->Count && c->Queue[c->Head].Oid == WKNW_OID_DOT11_RESET_REQUEST)) leaveOp(c);
            else c->State = WKNW_IDLE;
            break;
        }
        /* fall through */
    case WKNW_CONNECTED:
    case WKNW_ROAMING:
        loseAssociation(c);
        leaveOp(c);
        break;
    default:
        break;
    }
    indicate(c, WKNW_IND_DISCONNECT);
}

void WkNwCtlReloadDefaults(WKNW_CTL *c)
{
    unsigned i;
    loseAssociation(c);
    WkNwLatchInit(&c->Latch);
    for (i = 0; i < WKNW_WEP_KEYS; i++) c->Wep[i].Length = 0;
    c->WepTransmit = c->WepTransmitAsked = -1;
    c->ConnectPending = 0;
    indicate(c, WKNW_IND_DISCONNECT);
    if (c->State == WKNW_DOWN) {
        /* radio off: the latches are cleared now, the image reset when it is on */
        if (c->Before != WKNW_DOWN) c->ResetOwed = 1;
        return;
    }
    flushQueue(c);                      /* nothing stale runs before the reset */
    queueReset(c);
}

int WkNwCtlScanAllowed(const WKNW_CTL *c)
{
    /* not while the connection operation is open: connected at the
     * association, the cache answers until CONNECTION_COMPLETION (question 872) */
    return (c->State == WKNW_IDLE || c->State == WKNW_CONNECTED) && !c->ConnectOpen;
}

int WkNwCtlScan(WKNW_CTL *c)
{
    WKNW_REQ *r;
    if (!WkNwCtlScanAllowed(c)) return 0;
    if ((r = enqueue(c, WKNW_OID_DOT11_SCAN_REQUEST, WKNW_REQ_SET, 0)) == NULL) return 0;
    r->Length = (WKNW_U32)WkNwBuildScanRequest(r->Data, WKNW_REQ_DATA);
    c->BssFresh = 0;
    return 1;
}

int WkNwCtlDropScans(WKNW_CTL *c)
{
    unsigned before = c->Count;
    dropScans(c);
    return c->Count != before;
}

int WkNwCtlRadioOff(const WKNW_CTL *c)
{
    return c->State == WKNW_DOWN || allPhysOff(c);
}

int WkNwCtlSettle(WKNW_CTL *c)
{
    /* idle only: a reset there loses nothing, and ends a scan of the
     * image's whose confirm never came; the defaults follow it */
    /* room for the reset and its eight defaults, checked before anything is dropped */
    if (c->State != WKNW_IDLE || c->ImageOp || WKNW_QUEUE - c->Count < 9u) return 0;
    dropScans(c);
    queueReset(c);
    return 1;
}

int WkNwCtlWep(WKNW_CTL *c, WKNW_U32 index, int transmit, const WKNW_U8 *data, WKNW_U32 length)
{
    WKNW_REQ *r;
    /* in OP (LEAVING too, until its disconnect is done) the image takes it */
    if (c->State == WKNW_CONNECTED || c->State == WKNW_ROAMING || c->State == WKNW_LEAVING ||
            (c->State == WKNW_CONNECTING && c->ConnectIssued))
        return 0;
    if (index >= WKNW_WEP_KEYS || length > WKNW_REQ_DATA) return 0;
    r = &c->Wep[index];
    clearBytes((WKNW_U8 *)r, sizeof *r);
    r->Oid = WKNW_OID_DOT11_CIPHER_DEFAULT_KEY;
    r->Type = WKNW_REQ_SET;
    r->Length = length;
    copyBytes(r->Data, data, length);
    if (transmit) {
        /* the newest transmit choice: an earlier one asked of the image and
         * not yet taken is superseded */
        c->WepTransmit = (int)index;
        c->WepTransmitAsked = -1;
    }
    if (c->State == WKNW_CONNECTING) WkNwCtlRebuildConnect(c);
    return 1;
}

static int statusOk(const WKNW_U8 *b, size_t length, size_t at)
{
    return length >= at + 4 && get32(b + at) == 0;
}

/* Intel 4965 reports undefined AuthAlgo on a successful open association.
 * The required policy sets already succeeded for the explicitly selected
 * peer. Only this revision-1 open connect can supply the omitted value
 * from its attempt (record 0130; WDK 7.1 windot11.h). */
static WKNW_U32 associationAuth(const WKNW_CTL *c, const WKNW_U8 *b, size_t length)
{
    WKNW_U32 auth = get32(b + 52);
    if (auth == 0 && c->State == WKNW_CONNECTING &&
        c->ConnectIssued && c->ConnectOpen &&
        c->AttemptAuth == WKNW_AUTH_OPEN && c->AttemptEncryption == WKNW_ENC_NONE &&
        c->AssocCipher == WKNW_DOT11_CIPHER_NONE && c->AssocMulticast == WKNW_DOT11_CIPHER_NONE &&
        c->AttemptBssidSet && get32(b + 4) == get32(c->AttemptBssid) &&
        get16(b + 8) == get16(c->AttemptBssid + 4) &&
        length >= 88 && b[0] == 0x80 && b[1] == 1 && get16(b + 2) == 88)
        return WKNW_DOT11_AUTH_OPEN;
    return auth;
}

#ifdef WKN6_TRACE
static void traceMixedPolicy(const WKNW_CTL *c, int accepted)
{
    if (c->AssocCipher != WKNW_DOT11_CIPHER_CCMP || c->AssocMulticast != WKNW_DOT11_CIPHER_TKIP) return;
    WK6_WIFI_TRACE("mixed policy requested legacy auth", c->AttemptAuth);
    WK6_WIFI_TRACE("mixed policy requested legacy encryption", c->AttemptEncryption);
    WK6_WIFI_TRACE("mixed policy accepted", accepted);
}
#else
#define traceMixedPolicy(c, accepted) ((void)0)
#endif

/* The association completed with an authentication, a unicast and a group
 * cipher of those the connect was built for. */
static int policyHeld(const WKNW_CTL *c)
{
    WKNW_U32 ids[3];
    unsigned n, i;
    int auth = 0, cipher = 0, multicast;
    if (!c->AssocKnown) return 0;
    /* an OID_802_11_BSSID asks for that AP only: the one the attempt was built with */
    if (c->AttemptBssidSet) {
        for (i = 0; i < WKNW_MAC && c->Candidate[i] == c->AttemptBssid[i]; i++) ;
        if (i < WKNW_MAC) {
            traceMixedPolicy(c, 0);
            return 0;
        }
    }
    n = WkNwAuthAlgorithms(c->AttemptAuth, ids);
    for (i = 0; i < n; i++) if (ids[i] == c->AssocAuth) auth = 1;
    n = WkNwUnicastCiphers(c->AttemptEncryption, ids);
    for (i = 0; i < n; i++) if (ids[i] == c->AssocCipher) cipher = 1;
    /* a WEP association may name the generic WEP algorithm */
    if (!cipher && c->AttemptEncryption == WKNW_ENC_WEP &&
        (c->AssocCipher == WKNW_DOT11_CIPHER_WEP || c->AssocCipher == WKNW_DOT11_CIPHER_WEP40 ||
        c->AssocCipher == WKNW_DOT11_CIPHER_WEP104))
        cipher = 1;
    /* TKIP multicast is allowed only with WPA2-PSK and CCMP unicast. */
    switch (c->AttemptEncryption) {
    case WKNW_ENC_CCMP:
        multicast = c->AssocMulticast == WKNW_DOT11_CIPHER_CCMP ||
            (c->AttemptAuth == WKNW_AUTH_WPA2PSK && c->AssocMulticast == WKNW_DOT11_CIPHER_TKIP);
        break;
    case WKNW_ENC_WEP:
        multicast = c->AssocMulticast == WKNW_DOT11_CIPHER_WEP || c->AssocMulticast == WKNW_DOT11_CIPHER_WEP40 ||
            c->AssocMulticast == WKNW_DOT11_CIPHER_WEP104;
        break;
    default:
        multicast = c->AssocMulticast == WKNW_DOT11_CIPHER_NONE;
        break;
    }
    traceMixedPolicy(c, auth && cipher && multicast);
    return auth && cipher && multicast;
}

void WkNwCtlStatus(WKNW_CTL *c, WKNW_U32 code, const WKNW_U8 *b, size_t length)
{
    switch (code) {
    case WKNW_STATUS_SCAN_CONFIRM:
        /* its buffer is the scan's NDIS_STATUS: only a whole one that says
         * success makes the cache fresh; a failed, short or missing one not */
        WK6_WIFI_TRACE("scan confirm bytes", length);
        WK6_WIFI_TRACE("scan confirm status", b && length >= 4 ? get32(b) : WKNW_INVALID_LENGTH);
        WK6_WIFI_TRACE_TICK();
        if (b && length >= 4 && get32(b) == 0) c->BssFresh = 1;
        break;
    case WKNW_STATUS_ASSOCIATION_COMPLETION:
        /* header, MacAddr at 4, uStatus at 12; AuthAlgo at 52, UnicastCipher
         * at 56, MulticastCipher at 60 (DOT11_ASSOCIATION_COMPLETION_PARAMETERS,
         * windot11.h). Staged: the BSSID is published only when the
         * connection or roam completes with the policy held */
        WK6_WIFI_TRACE("association completion code", code);
        WK6_WIFI_TRACE("association completion bytes", length);
        WK6_WIFI_TRACE("association completion status", b && length >= 16 ? get32(b + 12) : WKNW_INVALID_LENGTH);
#ifdef WKN6_TRACE
        {
            WKNW_U32 now = (WKNW_U32)WkN6SysTraceTickMs();
            WK6_WIFI_TRACE("tick ms", now);
            WK6_WIFI_TRACE("connect elapsed ms from ssid set", c->TraceHasSsid ? now - c->TraceSsidMs : 0xFFFFFFFFu);
        }
        if (b && length >= 64) {
            WK6_WIFI_TRACE("association reported auth", get32(b + 52));
            WK6_WIFI_TRACE("association reported pairwise cipher", get32(b + 56));
            WK6_WIFI_TRACE("association reported group cipher", get32(b + 60));
        }
#endif
        if (((c->State == WKNW_CONNECTING && c->ConnectIssued) || c->State == WKNW_ROAMING) && statusOk(b, length, 12)) {
            copyBytes(c->Candidate, b + 4, WKNW_MAC);
            c->AssocKnown = length >= 64;
            if (c->AssocKnown) {
                c->AssocCipher = get32(b + 56);
                c->AssocMulticast = get32(b + 60);
                c->AssocAuth = associationAuth(c, b, length);
            }
            /* A successful association is the station's link: the image
             * indicates its media connect with it, and the connection
             * operation ends with it (WDK, association operation
             * guidelines). Connected now, with the policy held, so the media
             * connect goes up without waiting for CONNECTION_COMPLETION:
             * Wireless Zero Configuration gives an SSID about 2 seconds to
             * connect (record 0115, section 3.4). */
            if (c->State == WKNW_CONNECTING && policyHeld(c)) {
                copyBytes(c->Bssid, c->Candidate, WKNW_MAC);
                c->State = WKNW_CONNECTED;
                c->Associated = 1;
                indicate(c, WKNW_IND_CONNECT);
            }
        }
        break;
    case WKNW_STATUS_CONNECTION_COMPLETION: {
        /* the image's one connection operation has ended, whichever
         * attempt's it was */
        int open = c->ConnectOpen;
        WK6_WIFI_TRACE("connection completion code", code);
        WK6_WIFI_TRACE("connection completion status", b && length >= 8 ? get32(b + 4) : WKNW_INVALID_LENGTH);
        WK6_WIFI_TRACE_TICK();
        WK6_WIFI_TRACE("connection completion state", c->State);
        c->ConnectOpen = 0;
        if (c->State == WKNW_CONNECTED && open) {
            /* the end of the operation whose association connected; a
             * failure returns the image to INIT (WDK) and withdraws the
             * link published at the association, with no disconnect */
            if (!statusOk(b, length, 4)) {
                loseAssociation(c);
                settleFailed(c);
            }
            break;
        }
        if (c->State == WKNW_DOWN && open) {
            /* the radio-on settles the image: after a failure it may be in
             * INIT (WDK) or still in OP (the MT7612U's), so by a reset and
             * the defaults, as settleFailed, never by a disconnect */
            if (!statusOk(b, length, 4)) c->ResetOwed = 1;
            break;
        }
        /* only this attempt's: a late completion of an earlier attempt,
         * before this one's connect request went, is not it */
        if (c->State != WKNW_CONNECTING || !c->ConnectIssued) break;
        if (statusOk(b, length, 4) && policyHeld(c)) {
            /* connected only with the policy asked for */
            copyBytes(c->Bssid, c->Candidate, WKNW_MAC);
            c->State = WKNW_CONNECTED;
            c->Associated = 1;
            indicate(c, WKNW_IND_CONNECT);
        } else if (!statusOk(b, length, 4)) {
            indicate(c, WKNW_IND_DISCONNECT);
            settleFailed(c);
        } else {
            /* associated against the policy: the image is in OP */
            queueLeave(c);
        }
        break;
    }
    case WKNW_STATUS_ROAMING_START:
        /* from an association, or after the image's disassociation that
         * began the roam */
        if (c->State == WKNW_CONNECTED || (c->State == WKNW_CONNECTING && c->ConnectIssued)) {
            c->State = WKNW_ROAMING;
            c->AssocKnown = 0;
            c->ConnectOpen = 0;             /* a roam begins after the connection operation */
        }
        break;
    case WKNW_STATUS_ROAMING_COMPLETION:
        if (c->State != WKNW_ROAMING) break;
        if (statusOk(b, length, 4) && policyHeld(c)) {
            /* a new association: connected again, so its keys are set anew */
            copyBytes(c->Bssid, c->Candidate, WKNW_MAC);
            indicate(c, c->Associated ? WKNW_IND_RECONNECT : WKNW_IND_CONNECT);
            c->State = WKNW_CONNECTED;
            c->Associated = 1;
        } else {
            loseAssociation(c);
            queueLeave(c);
        }
        break;
    case WKNW_STATUS_DISASSOCIATION:
        /* the association is gone: a connection or roam completion needs
         * a new association completion; a roam under way stays one */
        c->AssocKnown = 0;
        if (c->State == WKNW_CONNECTED || c->State == WKNW_ROAMING) {
            loseAssociation(c);
            if (c->State == WKNW_CONNECTED) {
                c->State = WKNW_CONNECTING;
                c->ConnectIssued = 1;
            }
        }
        break;
    case WKNW_STATUS_PHY_STATE_CHANGED:
        /* header, uPhyId at 4, bHardwarePhyState at 8, bSoftwarePhyState at 9 */
        if (length >= 10 && get32(b + 4) < 64u) {
            WKNW_U32 id = get32(b + 4), bit = 1u << (id & 31u);
            int on = b[8] && b[9];
            c->PhySeen[id >> 5] |= bit;
            if (on) c->PhyOff[id >> 5] &= ~bit; else c->PhyOff[id >> 5] |= bit;
            if (c->State == WKNW_BRINGUP) {
                /* the bring-up or a reset under way is finished whatever the
                 * radio says (its mandatory requests decide the adapter's
                 * initialize, and a reset settles INIT and OP alike); a
                 * radio-off takes effect once INIT is reached */
                c->RadioOffPending = !on && allPhysOff(c);
            } else if (!on && allPhysOff(c) && c->State != WKNW_DOWN) {
                /* remember INIT or OP, which is what the radio-on needs; a
                 * connect sequence not yet sent stays owed as a pending
                 * connect, outside the queue the radio-off flushes */
                if (c->State == WKNW_CONNECTING && !c->ConnectIssued) {
                    /* in INIT, or in OP by a given-up attempt's connect
                     * whose settling reset the radio-off drops */
                    c->Before = c->ImageOp ? WKNW_CONNECTING : WKNW_IDLE;
                    c->ConnectPending = 1;
                } else {
                    c->Before = c->State;
                }
                loseAssociation(c);
                flushQueue(c);
                c->State = WKNW_DOWN;
            } else if (on && c->State == WKNW_DOWN && c->Before != WKNW_DOWN) {
                /* a reset, connect or disconnect still out decides INIT or
                 * OP when it completes: the recovery waits for it */
                if (c->Count && c->HeadIssued) c->RadioOnWait = 1;
                else radioOn(c);
            } else if (!on && c->RadioOnWait && allPhysOff(c)) {
                c->RadioOnWait = 0;         /* off again before it settled */
            }
        }
        break;
    default:
        break;
    }
}

#ifdef WKN6_TRACE
/* CONNECT_REQUEST itself is empty. These are the scalar fields of the
 * preceding policy OIDs as issued to the image (record 0115, section 3.4). */
static void traceConnectPolicy(const WKNW_REQ *r)
{
    WKNW_U32 count, i;
    switch (r->Oid) {
    case WKNW_OID_DOT11_DESIRED_SSID_LIST:
        if (r->Length >= LIST_HEADER + 4)
            WK6_WIFI_TRACE("dot11 desired ssid length", get32(r->Data + LIST_HEADER));
        break;
    case WKNW_OID_DOT11_DESIRED_BSSID_LIST:
        WK6_WIFI_TRACE("dot11 desired bssid list bytes", r->Length);
        break;
    case WKNW_OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM:
    case WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM:
    case WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM:
        if (r->Length < LIST_HEADER) break;
        count = get32(r->Data + 4);
        if (count > (r->Length - LIST_HEADER) / 4) break;
        for (i = 0; i < count; i++) {
            WKNW_U32 algorithm = get32(r->Data + LIST_HEADER + 4 * i);
            if (r->Oid == WKNW_OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM)
                WK6_WIFI_TRACE("dot11 requested auth", algorithm);
            else if (r->Oid == WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM)
                WK6_WIFI_TRACE("dot11 requested pairwise cipher", algorithm);
            else
                WK6_WIFI_TRACE("dot11 requested group cipher", algorithm);
        }
        break;
    }
}
#endif

const WKNW_REQ *WkNwCtlNext(WKNW_CTL *c)
{
    const WKNW_REQ *r;
    if (!c->Count || c->HeadIssued) return NULL;
    r = &c->Queue[c->Head];
#ifdef WKN6_TRACE
    traceConnectPolicy(r);
#endif
    if (r->Oid == WKNW_OID_DOT11_CONNECT_REQUEST) c->ConnectIssued = c->ImageOp = c->ConnectOpen = 1;
    c->HeadIssued = 1;
    return r;
}

static void reachedInit(WKNW_CTL *c)
{
    /* every PHY off, by a change during the bring-up or before it (the
     * admission's attributes, an indication of the first restart) */
    if (c->RadioOffPending || allPhysOff(c)) {
        /* the radio went off during the bring-up: down now, from INIT; a
         * pending connect waits for the radio-on */
        c->RadioOffPending = 0;
        c->Before = WKNW_IDLE;
        c->State = WKNW_DOWN;
        indicate(c, WKNW_IND_DISCONNECT);
        return;
    }
    c->State = WKNW_IDLE;
    if (c->ConnectPending) queueConnect(c);
}

void WkNwCtlDone(WKNW_CTL *c, WKNW_U32 status)
{
    WKNW_REQ *r;
    if (!c->Count) return;
    r = &c->Queue[c->Head];
    c->Head = (c->Head + 1) % WKNW_QUEUE;
    c->Count--;
    c->HeadIssued = 0;
    if (status != WKNW_SUCCESS && r->Mandatory && c->State == WKNW_BRINGUP) {
        c->Count = 0;
        c->InitFailed = 1;
        c->State = WKNW_DOWN;
        return;
    }
    /* what the image holds, known once it has taken the request: a specific
     * BSSID list, which a wildcard must undo, or the default after a reset */
    if (r->Oid == WKNW_OID_DOT11_DESIRED_BSSID_LIST) {
        int specific = r->Length >= LIST_HEADER + WKNW_MAC && !(r->Data[LIST_HEADER] == 0xFF &&
            r->Data[LIST_HEADER + 1] == 0xFF && r->Data[LIST_HEADER + 2] == 0xFF &&
            r->Data[LIST_HEADER + 3] == 0xFF && r->Data[LIST_HEADER + 4] == 0xFF &&
            r->Data[LIST_HEADER + 5] == 0xFF);
        /* a refused specific list may still have been taken: the wildcard follows */
        if (status == WKNW_SUCCESS) c->BssidSent = specific;
        else if (specific) c->BssidSent = 1;
    }
    /* a refused multicast list may still have been taken */
    if (r->Oid == WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM) c->MulticastSent = 1;
    if (status == WKNW_SUCCESS && r->Oid == WKNW_OID_DOT11_RESET_REQUEST) {
        unsigned i;
        c->BssidSent = 0;
        c->MulticastSent = 0;
        /* owed no more, unless a later reset is still queued (one queued at
         * a radio-on behind this one, issued before the radio went off) */
        for (i = 0; i < c->Count && c->Queue[(c->Head + i) % WKNW_QUEUE].Oid != WKNW_OID_DOT11_RESET_REQUEST; i++) ;
        if (i == c->Count) c->ResetOwed = 0;
    }
    /* back in INIT: a reset or a disconnect taken, or a connect refused */
    if ((status == WKNW_SUCCESS && (r->Oid == WKNW_OID_DOT11_RESET_REQUEST ||
            r->Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST)) ||
            (status != WKNW_SUCCESS && r->Oid == WKNW_OID_DOT11_CONNECT_REQUEST))
        c->ImageOp = c->ConnectOpen = 0;
    if (status != WKNW_SUCCESS && r->Required && c->State == WKNW_CONNECTING && !c->ConnectIssued) {
        /* the image refused what the profile depends on: no connect with
         * its previous or default policy */
        flushQueue(c);
        indicate(c, WKNW_IND_DISCONNECT);
        if (c->ImageOp) {
            /* its reset refused with a given-up attempt's connect taken:
             * still in OP, which a disconnect leaves (a reset while that
             * attempt's operation is open) */
            leaveOp(c);
            return;
        }
        c->State = WKNW_IDLE;
        /* a newer SSID that did not fit beside the given-up sequence */
        if (c->ConnectPending) queueConnect(c);
        return;
    }
    switch (r->Oid) {
    case WKNW_OID_DOT11_CONNECT_REQUEST:
        /* this attempt's only: one given up for a newer sequence is not */
        if (status != WKNW_SUCCESS && c->State == WKNW_CONNECTING && c->ConnectIssued) {
            /* refused in INIT: nothing to undo */
            c->State = WKNW_IDLE;
            indicate(c, WKNW_IND_DISCONNECT);
        } else if (status != WKNW_SUCCESS && c->State == WKNW_LEAVING && c->Count == 1 &&
                c->Queue[c->Head].Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST) {
            /* a disconnect queued behind it while it was out: the image
             * stayed in INIT, where a disconnect would only be refused */
            c->Count = 0;
            reachedInit(c);
        }
        break;
    case WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID:
        /* the transmit key the image took is the one replayed; an asked one
         * it refused goes, the latched one staying */
        if (c->WepTransmitAsked >= 0 && r->Length >= 4 && get32(r->Data) == (WKNW_U32)c->WepTransmitAsked) {
            if (status == WKNW_SUCCESS && c->Wep[c->WepTransmitAsked].Length) c->WepTransmit = c->WepTransmitAsked;
            c->WepTransmitAsked = -1;
        }
        break;
    case WKNW_OID_DOT11_DISCONNECT_REQUEST:
        if (c->State != WKNW_LEAVING) break;
        if (status == WKNW_SUCCESS) reachedInit(c);
        else queueReset(c);             /* still in OP, or already INIT: a reset settles it */
        break;
    default:
        if (c->State == WKNW_BRINGUP && !c->Count) reachedInit(c);
        break;
    }
    /* the radio came on while this request was out: its result decided */
    if (c->RadioOnWait && c->State == WKNW_DOWN && !c->HeadIssued) {
        dropScans(c);
        radioOn(c);
        return;
    }
    /* IDLE with the image still in OP: a reset left to settle it (a
     * disassociate's, after a given-up attempt's connect) was refused */
    if (c->State == WKNW_IDLE && c->ImageOp) leaveOp(c);
    if (c->State == WKNW_IDLE && c->ConnectPending) queueConnect(c);
}

void WkNwCtlPhys(WKNW_CTL *c, const WKNW_U32 seen[2], const WKNW_U32 off[2])
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        c->PhySeen[i] = seen[i];
        c->PhyOff[i] = off[i] & seen[i];
    }
}

void WkNwCtlLinkLost(WKNW_CTL *c)
{
    switch (c->State) {
    case WKNW_CONNECTING:
        if (!c->ConnectIssued) break;   /* the image is still in INIT */
        /* fall through */
    case WKNW_CONNECTED:
    case WKNW_ROAMING:
        loseAssociation(c);
        c->AssocKnown = 0;
        leaveOp(c);
        if (c->Latch.SsidSet) c->ConnectPending = 1;
        break;
    default:
        break;
    }
}

unsigned WkNwCtlIndication(WKNW_CTL *c)
{
    unsigned what, i;
    if (!c->IndCount) return 0;
    what = c->Ind[0];
    for (i = 1; i < c->IndCount; i++) c->Ind[i - 1] = c->Ind[i];
    c->IndCount--;
    return what;
}
