/* wkwlpure.c - the radio WKWLTEST.SYS plays (wkwlpure.h; design record 0036,
 * section 5, "Emulator readings"; docs/testing/wpa-test-miniport.md).
 *
 * The structures' offsets are those of ntddndis.h on x86, as wpa_supplicant
 * 2.11's driver_ndis.c declares them again (record 0036, section 2):
 * NDIS_802_11_SSID 36 bytes; NDIS_WLAN_BSSID_EX with its MacAddress at 4,
 * Ssid at 12, Privacy at 48, Rssi at 52, NetworkTypeInUse at 56,
 * Configuration at 60 (32 bytes), InfrastructureMode at 92, SupportedRates at
 * 96 (16 bytes), IELength at 112 and IEs at 116, the IEs starting with the
 * 12 bytes of NDIS_802_11_FIXED_IEs; NDIS_802_11_KEY with KeyIndex at 4,
 * KeyLength at 8, BSSID at 12, KeyRSC (a ULONGLONG, so aligned) at 24 and
 * KeyMaterial at 32; NDIS_802_11_REMOVE_KEY 14 bytes, BSSID at 8;
 * NDIS_802_11_WEP's KeyMaterial at 12; NDIS_802_11_ASSOCIATION_INFORMATION 40
 * bytes; NDIS_802_11_CAPABILITY 16 bytes and 8 a pair;
 * NDIS_802_11_AUTHENTICATION_REQUEST 16 bytes, Bssid at 4 and Flags at 12.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwlpure.h"

#define BSSID_EX_FIXED  116u
#define FIXED_IES       12u
#define KEY_MATERIAL    32u
#define ASSOC_INFO      40u

/* The access points' security elements (IEEE 802.11's RSN element, 30h, and
 * the WPA vendor element, DDh 00 50 F2 01, as wpa_supplicant parses them). */
static const WKWL_U8 IeWpa2[] = { 0x30, 0x14, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04,
                                  0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x00 };
static const WKWL_U8 IeWpa[] = { 0xDD, 0x16, 0x00, 0x50, 0xF2, 0x01, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02,
                                 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02 };
/* Transition mode: PSK (2) and SAE (8), management frame protection capable. */
static const WKWL_U8 IeMixed[] = { 0x30, 0x18, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04,
                                   0x02, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x0F, 0xAC, 0x08, 0x80, 0x00 };
/* SAE only, protection required. */
static const WKWL_U8 IeWpa3[] = { 0x30, 0x14, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04,
                                  0x01, 0x00, 0x00, 0x0F, 0xAC, 0x08, 0xC0, 0x00 };

/* The BSSIDs are locally administered addresses: 02, then "WKWL" in ASCII. */
static const WKWL_NET Nets[WKWL_NETS] = {
    { { 0x02, 0x57, 0x4B, 0x57, 0x4C, 0x01 }, WKWL_NET_WPA2, -40, IeWpa2, sizeof(IeWpa2) },
    { { 0x02, 0x57, 0x4B, 0x57, 0x4C, 0x02 }, WKWL_NET_WPA, -48, IeWpa, sizeof(IeWpa) },
    { { 0x02, 0x57, 0x4B, 0x57, 0x4C, 0x03 }, WKWL_NET_MIXED, -52, IeMixed, sizeof(IeMixed) },
    { { 0x02, 0x57, 0x4B, 0x57, 0x4C, 0x04 }, WKWL_NET_WPA3, -55, IeWpa3, sizeof(IeWpa3) },
    { { 0x02, 0x57, 0x4B, 0x57, 0x4C, 0x05 }, WKWL_NET_OPEN, -60, 0, 0 },
    { { 0x02, 0x57, 0x4B, 0x57, 0x4C, 0x06 }, WKWL_NET_WEP, -65, 0, 0 },
};

static const WKWL_U8 Rates[] = { 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24, 0x30, 0x48, 0x60, 0x6C };
static const WKWL_U8 Broadcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static const char Description[] = "WINWDM test 802.11 adapter (WKWLTEST)";

static const WKWL_U32 Supported[] = {
    WKWL_OID_GEN_SUPPORTED_LIST, WKWL_OID_GEN_HARDWARE_STATUS, WKWL_OID_GEN_MEDIA_SUPPORTED, WKWL_OID_GEN_MEDIA_IN_USE,
    WKWL_OID_GEN_MAXIMUM_LOOKAHEAD, WKWL_OID_GEN_MAXIMUM_FRAME_SIZE, WKWL_OID_GEN_LINK_SPEED,
    WKWL_OID_GEN_TRANSMIT_BUFFER_SPACE, WKWL_OID_GEN_RECEIVE_BUFFER_SPACE, WKWL_OID_GEN_TRANSMIT_BLOCK_SIZE,
    WKWL_OID_GEN_RECEIVE_BLOCK_SIZE, WKWL_OID_GEN_VENDOR_ID, WKWL_OID_GEN_VENDOR_DESCRIPTION,
    WKWL_OID_GEN_CURRENT_PACKET_FILTER, WKWL_OID_GEN_CURRENT_LOOKAHEAD, WKWL_OID_GEN_DRIVER_VERSION,
    WKWL_OID_GEN_MAXIMUM_TOTAL_SIZE, WKWL_OID_GEN_PROTOCOL_OPTIONS, WKWL_OID_GEN_MAC_OPTIONS,
    WKWL_OID_GEN_MEDIA_CONNECT_STATUS, WKWL_OID_GEN_MAXIMUM_SEND_PACKETS, WKWL_OID_GEN_VENDOR_DRIVER_VERSION,
    WKWL_OID_GEN_PHYSICAL_MEDIUM, WKWL_OID_GEN_XMIT_OK, WKWL_OID_GEN_RCV_OK, WKWL_OID_GEN_XMIT_ERROR,
    WKWL_OID_GEN_RCV_ERROR, WKWL_OID_GEN_RCV_NO_BUFFER, WKWL_OID_802_3_PERMANENT_ADDRESS,
    WKWL_OID_802_3_CURRENT_ADDRESS, WKWL_OID_802_3_MULTICAST_LIST, WKWL_OID_802_3_MAXIMUM_LIST_SIZE,
    WKWL_OID_802_3_RCV_ERROR_ALIGNMENT, WKWL_OID_802_3_XMIT_ONE_COLLISION, WKWL_OID_802_3_XMIT_MORE_COLLISIONS,
    WKWL_OID_802_11_BSSID, WKWL_OID_802_11_SSID, WKWL_OID_802_11_NETWORK_TYPES_SUPPORTED,
    WKWL_OID_802_11_NETWORK_TYPE_IN_USE, WKWL_OID_802_11_RSSI, WKWL_OID_802_11_INFRASTRUCTURE_MODE,
    WKWL_OID_802_11_SUPPORTED_RATES, WKWL_OID_802_11_CONFIGURATION, WKWL_OID_802_11_ADD_WEP,
    WKWL_OID_802_11_REMOVE_WEP, WKWL_OID_802_11_DISASSOCIATE, WKWL_OID_802_11_AUTHENTICATION_MODE,
    WKWL_OID_802_11_PRIVACY_FILTER, WKWL_OID_802_11_BSSID_LIST_SCAN, WKWL_OID_802_11_ENCRYPTION_STATUS,
    WKWL_OID_802_11_ADD_KEY, WKWL_OID_802_11_REMOVE_KEY, WKWL_OID_802_11_ASSOCIATION_INFORMATION,
    WKWL_OID_802_11_CAPABILITY, WKWL_OID_802_11_PMKID, WKWL_OID_802_11_BSSID_LIST,
};

/* The pairs OID_802_11_CAPABILITY names: authentication mode, encryption. */
static const WKWL_U32 Pairs[][2] = {
    { WKWL_AUTH_OPEN, WKWL_ENC_NONE }, { WKWL_AUTH_OPEN, WKWL_ENC_WEP }, { WKWL_AUTH_SHARED, WKWL_ENC_WEP },
    { WKWL_AUTH_WPAPSK, WKWL_ENC_TKIP }, { WKWL_AUTH_WPA2PSK, WKWL_ENC_CCMP },
};

static void copy(WKWL_U8 *d, const WKWL_U8 *s, WKWL_U32 n) { while (n--) *d++ = *s++; }
static void zero(void *p, WKWL_U32 n) { WKWL_U8 *d = (WKWL_U8 *)p; while (n--) *d++ = 0; }
static int same(const WKWL_U8 *a, const WKWL_U8 *b, WKWL_U32 n)
{
    while (n--) if (*a++ != *b++) return 0;
    return 1;
}
static void put32(WKWL_U8 *p, WKWL_U32 v) { p[0] = (WKWL_U8)v; p[1] = (WKWL_U8)(v >> 8); p[2] = (WKWL_U8)(v >> 16); p[3] = (WKWL_U8)(v >> 24); }
static void put16(WKWL_U8 *p, WKWL_U32 v) { p[0] = (WKWL_U8)v; p[1] = (WKWL_U8)(v >> 8); }
static WKWL_U32 get32(const WKWL_U8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((WKWL_U32)p[3] << 24); }
static void be32(WKWL_U8 *p, WKWL_U32 v) { p[0] = (WKWL_U8)(v >> 24); p[1] = (WKWL_U8)(v >> 16); p[2] = (WKWL_U8)(v >> 8); p[3] = (WKWL_U8)v; }
static WKWL_U32 getbe32(const WKWL_U8 *p) { return ((WKWL_U32)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static WKWL_U32 slen(const char *s) { WKWL_U32 n = 0; while (s[n]) ++n; return n; }

const WKWL_NET *WkwlNet(WKWL_U32 index) { return index < WKWL_NETS ? &Nets[index] : 0; }

/* A frame of wkwlwire.h queued for the wire; the oldest is kept when the
 * queue is full, the newest counted lost. */
static WKWL_U8 *ctrlBegin(WKWL_STATE *s, const WKWL_U8 *to, WKWL_U32 kind)
{
    WKWL_CTRL *c;
    if (s->CtrlCount == WKWL_CTRL_QUEUE) {
        ++s->CtrlLost;
        return 0;
    }
    c = &s->Ctrl[(s->CtrlHead + s->CtrlCount) % WKWL_CTRL_QUEUE];
    copy(c->Data, to, 6);
    copy(c->Data + 6, s->Address, 6);
    c->Data[12] = (WKWL_U8)(WKWL_ETHERTYPE >> 8);
    c->Data[13] = (WKWL_U8)(WKWL_ETHERTYPE & 0xff);
    copy(c->Data + 14, (const WKWL_U8 *)"WKWL", 4);
    c->Data[18] = WKWL_WIRE_VERSION;
    c->Data[19] = (WKWL_U8)kind;
    return c->Data + 14 + WKWL_WIRE_HEADER;
}

static void ctrlEnd(WKWL_STATE *s, WKWL_U32 body)
{
    WKWL_CTRL *c = &s->Ctrl[(s->CtrlHead + s->CtrlCount) % WKWL_CTRL_QUEUE];
    WKWL_U32 n = 14 + WKWL_WIRE_HEADER + body;
    c->Data[20] = (WKWL_U8)(body >> 8);
    c->Data[21] = (WKWL_U8)body;
    /* The Ethernet minimum: the receiver reads the body's length, not the frame's. */
    while (n < 60) c->Data[n++] = 0;
    c->Length = n;
    ++s->CtrlCount;
}

static const WKWL_U8 *bssidOf(const WKWL_STATE *s)
{
    return s->Associated ? Nets[s->Net].Bssid : Broadcast;
}

static void clearKeys(WKWL_STATE *s)
{
    zero(s->Keys, sizeof(s->Keys));
}

/* An association's keys; the WEP keys stay, as driver_ndis.c gives them
 * before the SSID that joins their network. */
static void clearAssociationKeys(WKWL_STATE *s)
{
    int i;
    for (i = 0; i < (int)WKWL_KEYS; ++i) if (s->Keys[i].Kind == WKWL_KEY_80211) zero(&s->Keys[i], sizeof(s->Keys[i]));
}

static void leave(WKWL_STATE *s, WKWL_U32 why, int tell)
{
    WKWL_U8 *b;
    if (!s->Associated) return;
    if (tell && (b = ctrlBegin(s, Nets[s->Net].Bssid, WKWL_W_DISASSOC)) != 0) {
        copy(b, Nets[s->Net].Bssid, 6);
        b[6] = (WKWL_U8)why;
        ctrlEnd(s, 7);
    }
    s->Associated = 0;
    s->StaIeLength = 0;
    s->MicPending = 0;
    clearAssociationKeys(s);
    if (s->Shown) s->NeedDisconnect = 1;
}

void WkwlInit(WKWL_STATE *s, const WKWL_U8 address[6], const char ssids[WKWL_NETS][33])
{
    WKWL_U8 *b;
    zero(s, sizeof(*s));
    copy((WKWL_U8 *)s->NetworkSsids, (const WKWL_U8 *)ssids, sizeof(s->NetworkSsids));
    copy(s->Address, address, 6);
    s->Infrastructure = 1;          /* Ndis802_11Infrastructure */
    s->Auth = WKWL_AUTH_OPEN;
    s->Encryption = WKWL_ENC_NONE;
    s->Lookahead = 1500;
    copy(s->DesiredBssid, Broadcast, 6);
    if ((b = ctrlBegin(s, Broadcast, WKWL_W_HELLO)) != 0) {
        copy(b, address, 6);
        be32(b + 6, WKWL_DRIVER_VERSION);
        ctrlEnd(s, 10);
    }
}

void WkwlHalt(WKWL_STATE *s)
{
    leave(s, WKWL_WHY_HALT, 1);
}

/* The modes a network is joined with; the WPA3-only network has none in
 * NDIS 5, so it is never joined. */
static int modesFit(const WKWL_STATE *s, const WKWL_NET *n)
{
    switch (n->Kind) {
    case WKWL_NET_WPA2:
    case WKWL_NET_MIXED:
        return s->Auth == WKWL_AUTH_WPA2PSK && s->Encryption == WKWL_ENC_CCMP;
    case WKWL_NET_WPA:
        return s->Auth == WKWL_AUTH_WPAPSK && s->Encryption == WKWL_ENC_TKIP;
    case WKWL_NET_OPEN:
        return (s->Auth == WKWL_AUTH_OPEN || s->Auth == WKWL_AUTH_AUTO) && s->Encryption == WKWL_ENC_NONE;
    case WKWL_NET_WEP:
        return (s->Auth == WKWL_AUTH_OPEN || s->Auth == WKWL_AUTH_SHARED || s->Auth == WKWL_AUTH_AUTO) &&
               s->Encryption == WKWL_ENC_WEP;
    }
    return 0;
}

static int secured(const WKWL_STATE *s)
{
    WKWL_U32 k = s->Associated ? Nets[s->Net].Kind : 0;
    return k == WKWL_NET_WPA2 || k == WKWL_NET_WPA || k == WKWL_NET_MIXED;
}

/* The element the station's association request carries: built by the
 * miniport from the modes set, as an NDIS 5 adapter builds its own. */
static void buildStaIe(WKWL_STATE *s, const WKWL_NET *n)
{
    static const WKWL_U8 rsn[] = { 0x30, 0x14, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04,
                                   0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x00 };
    s->StaIeLength = 0;
    if (n->Kind == WKWL_NET_WPA2 || n->Kind == WKWL_NET_MIXED) {
        copy(s->StaIe, rsn, sizeof(rsn));
        s->StaIeLength = sizeof(rsn);
    } else if (n->Kind == WKWL_NET_WPA) {
        copy(s->StaIe, IeWpa, sizeof(IeWpa));
        s->StaIeLength = sizeof(IeWpa);
    }
}

static void join(WKWL_STATE *s, WKWL_U32 index)
{
    const WKWL_NET *n = &Nets[index];
    WKWL_U32 l = slen(s->NetworkSsids[index]);
    WKWL_U8 *b;
    if (s->Associated) leave(s, WKWL_WHY_OTHER, 1);
    s->Associated = 1;
    s->Net = (int)index;
    buildStaIe(s, n);
    if ((b = ctrlBegin(s, n->Bssid, WKWL_W_ASSOC)) != 0) {
        copy(b, n->Bssid, 6);
        b[6] = (WKWL_U8)s->Auth;
        b[7] = (WKWL_U8)s->Encryption;
        b[8] = (WKWL_U8)l;
        copy(b + 9, (const WKWL_U8 *)s->NetworkSsids[index], l);
        b[9 + l] = (WKWL_U8)s->StaIeLength;
        copy(b + 10 + l, s->StaIe, s->StaIeLength);
        ctrlEnd(s, 10 + l + s->StaIeLength);
    }
}

static void refuse(WKWL_STATE *s, WKWL_U32 index)
{
    const WKWL_NET *n = &Nets[index];
    WKWL_U32 l = slen(s->NetworkSsids[index]);
    WKWL_U8 *b = ctrlBegin(s, n->Bssid, WKWL_W_REFUSED);
    if (!b) return;
    copy(b, n->Bssid, 6);
    b[6] = (WKWL_U8)s->Auth;
    b[7] = (WKWL_U8)s->Encryption;
    b[8] = (WKWL_U8)l;
    copy(b + 9, (const WKWL_U8 *)s->NetworkSsids[index], l);
    ctrlEnd(s, 9 + l);
}

/* OID_802_11_SSID set: the network of that SSID (and of the BSSID set, if
 * one is) is joined when the modes set fit it; else nothing is joined, as an
 * adapter finds no network to associate with. */
static void associate(WKWL_STATE *s)
{
    WKWL_U32 i;
    for (i = 0; i < WKWL_NETS; ++i) {
        const WKWL_NET *n = &Nets[i];
        if (slen(s->NetworkSsids[i]) != s->SsidLength ||
            !same((const WKWL_U8 *)s->NetworkSsids[i], s->Ssid, s->SsidLength)) continue;
        if (s->BssidSet && !same(s->DesiredBssid, n->Bssid, 6)) continue;
        if (s->Infrastructure == 1 && modesFit(s, n)) {
            join(s, i);
        } else {
            leave(s, WKWL_WHY_OTHER, 1);
            refuse(s, i);
        }
        return;
    }
    leave(s, WKWL_WHY_OTHER, 1);
}

int WkwlAutoJoin(WKWL_STATE *s, WKWL_U32 index)
{
    static const WKWL_U32 auth[] = { 0, WKWL_AUTH_WPA2PSK, WKWL_AUTH_WPAPSK, WKWL_AUTH_WPA2PSK, WKWL_AUTH_WPA2PSK,
                                     WKWL_AUTH_OPEN, WKWL_AUTH_OPEN };
    static const WKWL_U32 encr[] = { 0, WKWL_ENC_CCMP, WKWL_ENC_TKIP, WKWL_ENC_CCMP, WKWL_ENC_CCMP, WKWL_ENC_NONE,
                                     WKWL_ENC_WEP };
    const WKWL_NET *n = WkwlNet(index);
    if (!n) return -1;
    s->Infrastructure = 1;
    s->Auth = auth[n->Kind];
    s->Encryption = encr[n->Kind];
    s->SsidLength = slen(s->NetworkSsids[index]);
    copy(s->Ssid, (const WKWL_U8 *)s->NetworkSsids[index], s->SsidLength);
    associate(s);
    return s->Associated && s->Net == (int)index ? 0 : -1;
}

static WKWL_U32 encryptionShown(const WKWL_STATE *s)
{
    int i;
    switch (s->Encryption) {
    case WKWL_ENC_WEP:
        for (i = 1; i < (int)WKWL_KEYS; ++i) if (s->Keys[i].Valid) return WKWL_ENC_WEP;
        return WKWL_ENC_WEP_ABSENT;
    case WKWL_ENC_TKIP:
        return s->Keys[0].Valid ? WKWL_ENC_TKIP : WKWL_ENC_TKIP_ABSENT;
    case WKWL_ENC_CCMP:
        return s->Keys[0].Valid ? WKWL_ENC_CCMP : WKWL_ENC_CCMP_ABSENT;
    }
    return s->Encryption;
}

/* One entry of NDIS_802_11_BSSID_LIST_EX; answers its length. */
static WKWL_U32 bssEntry(const WKWL_NET *n, const char *ssid, WKWL_U8 *p)
{
    WKWL_U32 l = slen(ssid), ie = 0, total;
    WKWL_U8 *e;
    zero(p, BSSID_EX_FIXED);
    copy(p + 4, n->Bssid, 6);
    put32(p + 12, l);
    copy(p + 16, (const WKWL_U8 *)ssid, l);
    put32(p + 48, n->Kind != WKWL_NET_OPEN);
    put32(p + 52, (WKWL_U32)n->Rssi);
    put32(p + 56, 1);               /* Ndis802_11DS */
    put32(p + 60, 32);              /* NDIS_802_11_CONFIGURATION */
    put32(p + 64, 100);
    put32(p + 72, 2437000);         /* channel 6, in kHz */
    put32(p + 76, 16);
    put32(p + 92, 1);               /* Ndis802_11Infrastructure */
    copy(p + 96, Rates, sizeof(Rates));
    e = p + BSSID_EX_FIXED;
    zero(e, FIXED_IES);
    put16(e + 8, 100);              /* beacon interval */
    put16(e + 10, n->Kind != WKWL_NET_OPEN ? 0x0011 : 0x0001);   /* ESS, privacy */
    ie = FIXED_IES;
    e[ie++] = 0;
    e[ie++] = (WKWL_U8)l;
    copy(e + ie, (const WKWL_U8 *)ssid, l);
    ie += l;
    e[ie++] = 1;
    e[ie++] = 8;
    copy(e + ie, Rates, 8);
    ie += 8;
    e[ie++] = 3;
    e[ie++] = 1;
    e[ie++] = 6;
    if (n->Ie) {
        copy(e + ie, n->Ie, n->IeLength);
        ie += n->IeLength;
    }
    put32(p + 112, ie);
    total = (BSSID_EX_FIXED + ie + 3) & ~3u;
    while (BSSID_EX_FIXED + ie < total) e[ie++] = 0;
    put32(p, total);
    return total;
}

static WKWL_U32 bssEntrySize(const WKWL_NET *n, const char *ssid)
{
    WKWL_U32 ie = FIXED_IES + 2 + slen(ssid) + 10 + 3 + n->IeLength;
    return (BSSID_EX_FIXED + ie + 3) & ~3u;
}

static WKWL_U32 answer(WKWL_U8 *buf, WKWL_U32 length, const void *src, WKWL_U32 n, WKWL_U32 *done, WKWL_U32 *needed)
{
    if (length < n) {
        *needed = n;
        return WKWL_INVALID_LENGTH;
    }
    copy(buf, (const WKWL_U8 *)src, n);
    *done = n;
    return WKWL_SUCCESS;
}

static WKWL_U32 answer32(WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 v, WKWL_U32 *done, WKWL_U32 *needed)
{
    WKWL_U8 b[4];
    put32(b, v);
    return answer(buf, length, b, 4, done, needed);
}

WKWL_U32 WkwlQuery(WKWL_STATE *s, WKWL_U32 oid, WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 *done, WKWL_U32 *needed)
{
    WKWL_U8 t[64];
    WKWL_U32 i, n;
    *done = 0;
    *needed = 0;
    switch (oid) {
    case WKWL_OID_GEN_SUPPORTED_LIST:
        n = sizeof(Supported);
        if (length < n) {
            *needed = n;
            return WKWL_INVALID_LENGTH;
        }
        for (i = 0; i < n / 4; ++i) put32(buf + 4 * i, Supported[i]);
        *done = n;
        return WKWL_SUCCESS;
    case WKWL_OID_GEN_HARDWARE_STATUS: return answer32(buf, length, 0, done, needed);   /* NdisHardwareStatusReady */
    case WKWL_OID_GEN_MEDIA_SUPPORTED:
    case WKWL_OID_GEN_MEDIA_IN_USE: return answer32(buf, length, 0, done, needed);      /* NdisMedium802_3 */
    case WKWL_OID_GEN_PHYSICAL_MEDIUM: return answer32(buf, length, 1, done, needed);   /* NdisPhysicalMediumWirelessLan */
    case WKWL_OID_GEN_MAXIMUM_LOOKAHEAD:
    case WKWL_OID_GEN_MAXIMUM_FRAME_SIZE: return answer32(buf, length, 1500, done, needed);
    case WKWL_OID_GEN_LINK_SPEED: return answer32(buf, length, 540000, done, needed);  /* 54 Mbit/s in 100 bit/s */
    case WKWL_OID_GEN_TRANSMIT_BUFFER_SPACE:
    case WKWL_OID_GEN_RECEIVE_BUFFER_SPACE: return answer32(buf, length, 8 * 1514, done, needed);
    case WKWL_OID_GEN_TRANSMIT_BLOCK_SIZE:
    case WKWL_OID_GEN_RECEIVE_BLOCK_SIZE:
    case WKWL_OID_GEN_MAXIMUM_TOTAL_SIZE: return answer32(buf, length, 1514, done, needed);
    case WKWL_OID_GEN_VENDOR_ID:
        t[0] = s->Address[0];
        t[1] = s->Address[1];
        t[2] = s->Address[2];
        t[3] = 0;
        return answer(buf, length, t, 4, done, needed);
    case WKWL_OID_GEN_VENDOR_DESCRIPTION: return answer(buf, length, Description, sizeof(Description), done, needed);
    case WKWL_OID_GEN_CURRENT_PACKET_FILTER: return answer32(buf, length, s->PacketFilter, done, needed);
    case WKWL_OID_GEN_CURRENT_LOOKAHEAD: return answer32(buf, length, s->Lookahead, done, needed);
    case WKWL_OID_GEN_DRIVER_VERSION:
        put16(t, 0x0500);
        return answer(buf, length, t, 2, done, needed);
    case WKWL_OID_GEN_MAC_OPTIONS:
        /* COPY_LOOKAHEAD_DATA, TRANSFERS_NOT_PEND, NO_LOOPBACK */
        return answer32(buf, length, 0x01 | 0x04 | 0x08, done, needed);
    case WKWL_OID_GEN_MEDIA_CONNECT_STATUS: return answer32(buf, length, s->Shown ? 0 : 1, done, needed);
    case WKWL_OID_GEN_MAXIMUM_SEND_PACKETS: return answer32(buf, length, 1, done, needed);
    case WKWL_OID_GEN_VENDOR_DRIVER_VERSION: return answer32(buf, length, WKWL_DRIVER_VERSION, done, needed);
    case WKWL_OID_GEN_XMIT_OK: return answer32(buf, length, s->XmitOk, done, needed);
    case WKWL_OID_GEN_RCV_OK: return answer32(buf, length, s->RcvOk, done, needed);
    case WKWL_OID_GEN_XMIT_ERROR: return answer32(buf, length, s->XmitError, done, needed);
    case WKWL_OID_GEN_RCV_ERROR: return answer32(buf, length, s->RcvError, done, needed);
    case WKWL_OID_GEN_RCV_NO_BUFFER: return answer32(buf, length, s->RcvNoBuffer, done, needed);
    case WKWL_OID_802_3_PERMANENT_ADDRESS:
    case WKWL_OID_802_3_CURRENT_ADDRESS: return answer(buf, length, s->Address, 6, done, needed);
    case WKWL_OID_802_3_MULTICAST_LIST: return answer(buf, length, s->Mcast, 6 * s->McastCount, done, needed);
    case WKWL_OID_802_3_MAXIMUM_LIST_SIZE: return answer32(buf, length, WKWL_MCAST_MAX, done, needed);
    case WKWL_OID_802_3_RCV_ERROR_ALIGNMENT:
    case WKWL_OID_802_3_XMIT_ONE_COLLISION:
    case WKWL_OID_802_3_XMIT_MORE_COLLISIONS: return answer32(buf, length, 0, done, needed);
    case WKWL_OID_802_11_BSSID:
        if (!s->Associated) return WKWL_ADAPTER_NOT_READY;
        return answer(buf, length, Nets[s->Net].Bssid, 6, done, needed);
    case WKWL_OID_802_11_SSID:
        /* Answered, an empty SSID while not associated, so that the door
         * finds an 802.11 adapter (record 0036, section 3.3, List). */
        zero(t, 36);
        if (s->Associated) {
            n = slen(s->NetworkSsids[s->Net]);
            put32(t, n);
            copy(t + 4, (const WKWL_U8 *)s->NetworkSsids[s->Net], n);
        }
        return answer(buf, length, t, 36, done, needed);
    case WKWL_OID_802_11_NETWORK_TYPES_SUPPORTED:
        put32(t, 1);
        put32(t + 4, 1);            /* Ndis802_11DS */
        return answer(buf, length, t, 8, done, needed);
    case WKWL_OID_802_11_NETWORK_TYPE_IN_USE: return answer32(buf, length, 1, done, needed);
    case WKWL_OID_802_11_RSSI:
        if (!s->Associated) return WKWL_ADAPTER_NOT_READY;
        return answer32(buf, length, (WKWL_U32)Nets[s->Net].Rssi, done, needed);
    case WKWL_OID_802_11_INFRASTRUCTURE_MODE: return answer32(buf, length, s->Infrastructure, done, needed);
    case WKWL_OID_802_11_SUPPORTED_RATES:
        zero(t, 8);
        copy(t, Rates, 8);
        return answer(buf, length, t, 8, done, needed);
    case WKWL_OID_802_11_CONFIGURATION:
        zero(t, 32);
        put32(t, 32);
        put32(t + 4, 100);
        put32(t + 12, 2437000);
        put32(t + 16, 16);
        return answer(buf, length, t, 32, done, needed);
    case WKWL_OID_802_11_AUTHENTICATION_MODE: return answer32(buf, length, s->Auth, done, needed);
    case WKWL_OID_802_11_ENCRYPTION_STATUS: return answer32(buf, length, encryptionShown(s), done, needed);
    case WKWL_OID_802_11_BSSID_LIST:
        n = 4;
        for (i = 0; i < WKWL_NETS; ++i) n += bssEntrySize(&Nets[i], s->NetworkSsids[i]);
        if (length < n) {
            *needed = n;
            return WKWL_BUFFER_TOO_SHORT;
        }
        put32(buf, WKWL_NETS);
        n = 4;
        for (i = 0; i < WKWL_NETS; ++i) n += bssEntry(&Nets[i], s->NetworkSsids[i], buf + n);
        *done = n;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_ASSOCIATION_INFORMATION: {
        WKWL_U32 req, rsp = 2 + 8, l;
        if (!s->Associated) return WKWL_ADAPTER_NOT_READY;
        l = slen(s->NetworkSsids[s->Net]);
        req = 2 + l + 2 + 8 + s->StaIeLength;
        n = ASSOC_INFO + req + rsp;
        if (length < n) {
            *needed = n;
            return WKWL_BUFFER_TOO_SHORT;
        }
        zero(buf, ASSOC_INFO);
        put32(buf, ASSOC_INFO);
        put16(buf + 4, 0x07);       /* capabilities, listen interval, current AP address */
        put16(buf + 6, Nets[s->Net].Kind != WKWL_NET_OPEN ? 0x0011 : 0x0001);
        put16(buf + 8, 10);
        copy(buf + 10, Nets[s->Net].Bssid, 6);
        put32(buf + 16, req);
        put32(buf + 20, ASSOC_INFO);
        put16(buf + 24, 0x07);      /* capabilities, status code, association id */
        put16(buf + 26, Nets[s->Net].Kind != WKWL_NET_OPEN ? 0x0011 : 0x0001);
        put16(buf + 30, 0xC001);
        put32(buf + 32, rsp);
        put32(buf + 36, ASSOC_INFO + req);
        i = ASSOC_INFO;
        buf[i++] = 0;
        buf[i++] = (WKWL_U8)l;
        copy(buf + i, (const WKWL_U8 *)s->NetworkSsids[s->Net], l);
        i += l;
        buf[i++] = 1;
        buf[i++] = 8;
        copy(buf + i, Rates, 8);
        i += 8;
        copy(buf + i, s->StaIe, s->StaIeLength);
        i += s->StaIeLength;
        buf[i++] = 1;
        buf[i++] = 8;
        copy(buf + i, Rates, 8);
        i += 8;
        *done = i;
        return WKWL_SUCCESS;
    }
    case WKWL_OID_802_11_CAPABILITY:
        n = 16 + 8 * (WKWL_U32)(sizeof(Pairs) / sizeof(Pairs[0]));
        if (length < n) {
            *needed = n;
            return WKWL_INVALID_LENGTH;
        }
        put32(buf, n);
        put32(buf + 4, 2);
        put32(buf + 8, 4);
        put32(buf + 12, sizeof(Pairs) / sizeof(Pairs[0]));
        for (i = 0; i < sizeof(Pairs) / sizeof(Pairs[0]); ++i) {
            put32(buf + 16 + 8 * i, Pairs[i][0]);
            put32(buf + 20 + 8 * i, Pairs[i][1]);
        }
        *done = n;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_PMKID:
        put32(t, 8);
        put32(t + 4, 0);
        return answer(buf, length, t, 8, done, needed);
    }
    return WKWL_INVALID_OID;
}

static WKWL_U32 need(WKWL_U32 length, WKWL_U32 n, WKWL_U32 *needed)
{
    if (length >= n) return WKWL_SUCCESS;
    *needed = n;
    return WKWL_INVALID_LENGTH;
}

static void keyReport(WKWL_STATE *s, const WKWL_KEY *k)
{
    WKWL_U8 *b = ctrlBegin(s, bssidOf(s), WKWL_W_KEY);
    if (!b) return;
    copy(b, k->Bssid, 6);
    be32(b + 6, k->Index);
    b[10] = k->Kind;
    copy(b + 11, k->Rsc, 8);
    b[19] = (WKWL_U8)k->Length;
    copy(b + 20, k->Material, k->Length);
    ctrlEnd(s, 20 + k->Length);
}

static void keyDelReport(WKWL_STATE *s, WKWL_U32 index, WKWL_U32 kind)
{
    WKWL_U8 *b = ctrlBegin(s, bssidOf(s), WKWL_W_KEYDEL);
    if (!b) return;
    copy(b, bssidOf(s), 6);
    be32(b + 6, index);
    b[10] = (WKWL_U8)kind;
    ctrlEnd(s, 11);
}

/* OID_802_11_ADD_KEY (NDIS_802_11_KEY): bit 31 of KeyIndex the transmit key,
 * bit 30 a pairwise key, bit 29 a receive sequence counter given, the low
 * byte the index (record 0036, section 2, driver_ndis.c's key setting). */
static WKWL_U32 addKey(WKWL_STATE *s, const WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 *done, WKWL_U32 *needed)
{
    WKWL_U32 total, index, klen;
    WKWL_KEY *k;
    if (need(length, KEY_MATERIAL, needed)) return WKWL_INVALID_LENGTH;
    total = get32(buf);
    index = get32(buf + 4);
    klen = get32(buf + 8);
    if (klen != 5 && klen != 13 && klen != 16 && klen != 32) return WKWL_INVALID_DATA;
    if (need(length, KEY_MATERIAL + klen, needed)) return WKWL_INVALID_LENGTH;
    if (total < KEY_MATERIAL + klen || total > length) return WKWL_INVALID_DATA;
    if ((index & 0xFFu) > 3 || (index & 0x1FFFFF00u)) return WKWL_INVALID_DATA;
    if (index & 0x40000000u) {
        /* A pairwise key: index 0, the access point joined. */
        if (!s->Associated || (index & 0xFFu) || !same(buf + 12, Nets[s->Net].Bssid, 6)) return WKWL_INVALID_DATA;
        k = &s->Keys[0];
    } else {
        k = &s->Keys[1 + (index & 3u)];
    }
    k->Valid = 1;
    k->Index = index;
    k->Length = klen;
    k->Kind = WKWL_KEY_80211;
    copy(k->Bssid, buf + 12, 6);
    if (index & 0x20000000u) copy(k->Rsc, buf + 24, 8);
    else zero(k->Rsc, 8);
    copy(k->Material, buf + KEY_MATERIAL, klen);
    keyReport(s, k);
    *done = total;
    return WKWL_SUCCESS;
}

static WKWL_U32 removeKey(WKWL_STATE *s, const WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 *done, WKWL_U32 *needed)
{
    WKWL_U32 index;
    WKWL_KEY *k;
    if (need(length, 14, needed)) return WKWL_INVALID_LENGTH;
    index = get32(buf + 4);
    if ((index & 0xFFu) > 3) return WKWL_INVALID_DATA;
    k = (index & 0x40000000u) ? &s->Keys[0] : &s->Keys[1 + (index & 3u)];
    zero(k, sizeof(*k));
    keyDelReport(s, index, WKWL_KEY_80211);
    *done = 14;
    return WKWL_SUCCESS;
}

/* OID_802_11_ADD_WEP (NDIS_802_11_WEP): bit 31 of KeyIndex the transmit key. */
static WKWL_U32 addWep(WKWL_STATE *s, const WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 *done, WKWL_U32 *needed)
{
    WKWL_U32 index, klen;
    WKWL_KEY *k;
    if (need(length, 12, needed)) return WKWL_INVALID_LENGTH;
    index = get32(buf + 4);
    klen = get32(buf + 8);
    if (klen != 5 && klen != 13) return WKWL_INVALID_DATA;
    if (need(length, 12 + klen, needed)) return WKWL_INVALID_LENGTH;
    if ((index & 0x7FFFFFFFu) > 3) return WKWL_INVALID_DATA;
    k = &s->Keys[1 + (index & 3u)];
    zero(k, sizeof(*k));
    k->Valid = 1;
    k->Index = index;
    k->Length = klen;
    k->Kind = WKWL_KEY_WEP;
    copy(k->Bssid, bssidOf(s), 6);
    copy(k->Material, buf + 12, klen);
    keyReport(s, k);
    *done = 12 + klen;
    return WKWL_SUCCESS;
}

WKWL_U32 WkwlSet(WKWL_STATE *s, WKWL_U32 oid, const WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 *done, WKWL_U32 *needed)
{
    WKWL_U32 v, n;
    *done = 0;
    *needed = 0;
    switch (oid) {
    case WKWL_OID_GEN_CURRENT_PACKET_FILTER:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf);
        if (v & ~(WKWL_PT_DIRECTED | WKWL_PT_MULTICAST | WKWL_PT_ALL_MULTICAST | WKWL_PT_BROADCAST | WKWL_PT_PROMISCUOUS))
            return WKWL_NOT_SUPPORTED;
        s->PacketFilter = v;
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_GEN_CURRENT_LOOKAHEAD:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf);
        if (v > 1500) return WKWL_INVALID_DATA;
        s->Lookahead = v;
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_GEN_PROTOCOL_OPTIONS:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_802_3_MULTICAST_LIST:
        if (length % 6) return WKWL_INVALID_LENGTH;
        if (length / 6 > WKWL_MCAST_MAX) return WKWL_MULTICAST_FULL;
        s->McastCount = length / 6;
        copy(&s->Mcast[0][0], buf, length);
        *done = length;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_BSSID:
        if (need(length, 6, needed)) return WKWL_INVALID_LENGTH;
        copy(s->DesiredBssid, buf, 6);
        s->BssidSet = !same(buf, Broadcast, 6);
        *done = 6;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_SSID:
        if (need(length, 36, needed)) return WKWL_INVALID_LENGTH;
        n = get32(buf);
        if (n > 32) return WKWL_INVALID_DATA;
        s->SsidLength = n;
        copy(s->Ssid, buf + 4, n);
        *done = 36;
        if (n == 0) leave(s, WKWL_WHY_EMPTY, 1);
        else associate(s);
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_INFRASTRUCTURE_MODE:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf);
        if (v > 2) return WKWL_INVALID_DATA;
        s->Infrastructure = v;
        /* Setting it ends the association and clears the keys (record 0036,
         * section 3.5). */
        leave(s, WKWL_WHY_MODE, 1);
        clearKeys(s);
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_AUTHENTICATION_MODE:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf);
        if (v > WKWL_AUTH_WPA2PSK) return WKWL_INVALID_DATA;
        s->Auth = v;
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_ENCRYPTION_STATUS:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf);
        if (v != WKWL_ENC_WEP && v != WKWL_ENC_NONE && v != WKWL_ENC_TKIP && v != WKWL_ENC_CCMP) return WKWL_INVALID_DATA;
        s->Encryption = v;
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_PRIVACY_FILTER:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf);
        if (v > 1) return WKWL_INVALID_DATA;
        s->Privacy = v;
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_BSSID_LIST_SCAN:
        /* The networks are always in the list: the scan ends at once. */
        *done = length;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_DISASSOCIATE:
        leave(s, WKWL_WHY_SET, 1);
        *done = length;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_ADD_KEY: return addKey(s, buf, length, done, needed);
    case WKWL_OID_802_11_REMOVE_KEY: return removeKey(s, buf, length, done, needed);
    case WKWL_OID_802_11_ADD_WEP: return addWep(s, buf, length, done, needed);
    case WKWL_OID_802_11_REMOVE_WEP:
        if (need(length, 4, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf);
        if ((v & 0x7FFFFFFFu) > 3) return WKWL_INVALID_DATA;
        zero(&s->Keys[1 + (v & 3u)], sizeof(WKWL_KEY));
        keyDelReport(s, v, WKWL_KEY_WEP);
        *done = 4;
        return WKWL_SUCCESS;
    case WKWL_OID_802_11_PMKID:
        if (need(length, 8, needed)) return WKWL_INVALID_LENGTH;
        v = get32(buf + 4);
        if (v > 4 || get32(buf) < 8 + 22 * v || length < 8 + 22 * v) return WKWL_INVALID_DATA;
        s->PmkidCount = v;
        *done = 8 + 22 * v;
        return WKWL_SUCCESS;
    }
    return WKWL_INVALID_OID;
}

static int wanted(const WKWL_STATE *s, const WKWL_U8 *dst)
{
    WKWL_U32 i;
    if (s->PacketFilter & WKWL_PT_PROMISCUOUS) return 1;
    if (same(dst, Broadcast, 6)) return (s->PacketFilter & WKWL_PT_BROADCAST) != 0;
    if (dst[0] & 1) {
        if (s->PacketFilter & WKWL_PT_ALL_MULTICAST) return 1;
        if (!(s->PacketFilter & WKWL_PT_MULTICAST)) return 0;
        for (i = 0; i < s->McastCount; ++i) if (same(dst, s->Mcast[i], 6)) return 1;
        return 0;
    }
    return (s->PacketFilter & WKWL_PT_DIRECTED) && same(dst, s->Address, 6);
}

static WKWL_U32 etherType(const WKWL_U8 *f) { return ((WKWL_U32)f[12] << 8) | f[13]; }

/* Until the pairwise key is given, a WPA or WPA2 network passes only EAPOL
 * frames, as the privacy filter of an adapter does. */
static int gated(const WKWL_STATE *s, const WKWL_U8 *f)
{
    return secured(s) && !s->Keys[0].Valid && etherType(f) != WKWL_EAPOL_TYPE;
}

int WkwlFrameOut(WKWL_STATE *s, const WKWL_U8 *frame, WKWL_U32 length)
{
    if (length < 14 || !s->Associated || gated(s, frame) || etherType(frame) == WKWL_ETHERTYPE) {
        ++s->XmitError;
        return 0;
    }
    ++s->XmitOk;
    return 1;
}

static int control(WKWL_STATE *s, const WKWL_U8 *f, WKWL_U32 length)
{
    WKWL_U32 body, kind;
    if (length < 14 + WKWL_WIRE_HEADER || !same(f + 14, (const WKWL_U8 *)"WKWL", 4) || f[18] != WKWL_WIRE_VERSION)
        return WKWL_IN_DROP;
    body = ((WKWL_U32)f[20] << 8) | f[21];
    if (body > length - 14 - WKWL_WIRE_HEADER || !same(f, s->Address, 6)) return WKWL_IN_DROP;
    /* Only the access point joined speaks to the station. */
    if (!s->Associated || !same(f + 6, Nets[s->Net].Bssid, 6)) return WKWL_IN_DROP;
    kind = f[19];
    f += 14 + WKWL_WIRE_HEADER;
    switch (kind) {
    case WKWL_W_DEAUTH:
        if (body < 1) return WKWL_IN_DROP;
        leave(s, WKWL_WHY_DEAUTH, 0);
        return WKWL_IN_CONTROL;
    case WKWL_W_MICFAIL:
        if (body < 4) return WKWL_IN_DROP;
        s->MicPending |= getbe32(f) == 0x0Eu ? WKWL_EV_MIC_GROUP : WKWL_EV_MIC_PAIRWISE;
        return WKWL_IN_CONTROL;
    }
    return WKWL_IN_DROP;
}

int WkwlFrameIn(WKWL_STATE *s, const WKWL_U8 *frame, WKWL_U32 length)
{
    if (length < 14) {
        ++s->RcvError;
        return WKWL_IN_DROP;
    }
    if (etherType(frame) == WKWL_ETHERTYPE) return control(s, frame, length);
    if (!s->Associated || !wanted(s, frame) || gated(s, frame)) return WKWL_IN_DROP;
    ++s->RcvOk;
    return WKWL_IN_INDICATE;
}

WKWL_U32 WkwlTakeEvents(WKWL_STATE *s)
{
    WKWL_U32 e = 0;
    if (s->NeedDisconnect) {
        if (s->Shown) e |= WKWL_EV_DISCONNECT;
        s->Shown = 0;
        s->NeedDisconnect = 0;
    }
    if (s->Associated && !s->Shown) {
        e |= WKWL_EV_CONNECT;
        s->Shown = 1;
    } else if (!s->Associated && s->Shown) {
        e |= WKWL_EV_DISCONNECT;
        s->Shown = 0;
    }
    if (s->Shown) e |= s->MicPending;
    s->MicPending = 0;
    return e;
}

WKWL_U32 WkwlMicStatus(const WKWL_STATE *s, WKWL_U32 event, WKWL_U8 *buf, WKWL_U32 length)
{
    if (length < WKWL_STATUS_MAX || !s->Associated) return 0;
    zero(buf, WKWL_STATUS_MAX);
    put32(buf, 0);                  /* Ndis802_11StatusType_Authentication */
    put32(buf + 4, 16);
    copy(buf + 8, Nets[s->Net].Bssid, 6);
    put32(buf + 16, event == WKWL_EV_MIC_GROUP ? 0x0Eu : 0x06u);
    return WKWL_STATUS_MAX;
}

WKWL_U32 WkwlTakeControl(WKWL_STATE *s, WKWL_U8 *frame, WKWL_U32 length)
{
    WKWL_CTRL *c;
    WKWL_U32 n;
    if (!s->CtrlCount) return 0;
    c = &s->Ctrl[s->CtrlHead];
    n = c->Length;
    if (length < n) return 0;
    copy(frame, c->Data, n);
    s->CtrlHead = (s->CtrlHead + 1) % WKWL_CTRL_QUEUE;
    --s->CtrlCount;
    return n;
}

int WkwlHasWork(const WKWL_STATE *s)
{
    return s->CtrlCount || s->NeedDisconnect || s->MicPending || s->Associated != s->Shown;
}
