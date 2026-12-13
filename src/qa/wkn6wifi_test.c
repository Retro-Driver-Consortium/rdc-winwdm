/* Host tests of the NDIS 5.1 802.11 face's pure part (src/ndis/wkn6wifi.c;
 * design record 0115, section 5). Built with WKN6WIFI_LAYOUT_X86 by the
 * i686 compiler it is the layout check instead: the x86 offsets the face
 * writes, against structures declared again here from the layouts of
 * Windows Driver Kit 8.1's windot11.h and ndis.h (read for layouts only).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WKN6WIFI_LAYOUT_X86
#include <stddef.h>

#define ASSERT_NAME_(line) wknw_assert_##line
#define ASSERT_NAME(line) ASSERT_NAME_(line)
#define ASSERT(expr) typedef char ASSERT_NAME(__LINE__)[(expr) ? 1 : -1]

typedef unsigned char UCHAR;
typedef unsigned short USHORT;
typedef unsigned long ULONG;
typedef long LONG;
typedef unsigned long long ULONGLONG;
typedef void *PVOID;
typedef struct { UCHAR Type, Revision; USHORT Size; } NDIS_OBJECT_HEADER;

typedef struct {
    NDIS_OBJECT_HEADER Header;
    USHORT usExemptionActionType;
    ULONG uPhyId;
    ULONG uDelayedSleepValue;
    PVOID pvMediaSpecificInfo;
    ULONG uSendFlags;
} DOT11_EXTSTA_SEND_CONTEXT;
ASSERT(offsetof(DOT11_EXTSTA_SEND_CONTEXT, usExemptionActionType) == 4);
ASSERT(offsetof(DOT11_EXTSTA_SEND_CONTEXT, uPhyId) == 8);
ASSERT(offsetof(DOT11_EXTSTA_SEND_CONTEXT, uDelayedSleepValue) == 12);
ASSERT(offsetof(DOT11_EXTSTA_SEND_CONTEXT, pvMediaSpecificInfo) == 16);
ASSERT(offsetof(DOT11_EXTSTA_SEND_CONTEXT, uSendFlags) == 20);
ASSERT(sizeof(DOT11_EXTSTA_SEND_CONTEXT) == 24);

typedef struct {
    ULONG uPhyId;
    union { ULONG uChCenterFrequency; struct { ULONG uHopPattern, uHopSet, uDwellTime; } FHSS; } PhySpecificInfo;
    UCHAR dot11BSSID[6];
    ULONG dot11BSSType;
    LONG lRSSI;
    ULONG uLinkQuality;
    UCHAR bInRegDomain;
    USHORT usBeaconPeriod;
    ULONGLONG ullTimestamp;
    ULONGLONG ullHostTimestamp;
    USHORT usCapabilityInformation;
    ULONG uBufferLength;
    UCHAR ucBuffer[1];
} DOT11_BSS_ENTRY;
ASSERT(offsetof(DOT11_BSS_ENTRY, dot11BSSID) == 16);
ASSERT(offsetof(DOT11_BSS_ENTRY, dot11BSSType) == 24);
ASSERT(offsetof(DOT11_BSS_ENTRY, lRSSI) == 28);
ASSERT(offsetof(DOT11_BSS_ENTRY, uLinkQuality) == 32);
ASSERT(offsetof(DOT11_BSS_ENTRY, bInRegDomain) == 36);
ASSERT(offsetof(DOT11_BSS_ENTRY, usBeaconPeriod) == 38);
ASSERT(offsetof(DOT11_BSS_ENTRY, ullTimestamp) == 40);
ASSERT(offsetof(DOT11_BSS_ENTRY, ullHostTimestamp) == 48);
ASSERT(offsetof(DOT11_BSS_ENTRY, usCapabilityInformation) == 56);
ASSERT(offsetof(DOT11_BSS_ENTRY, uBufferLength) == 60);
ASSERT(offsetof(DOT11_BSS_ENTRY, ucBuffer) == 64);

typedef struct { ULONG uSSIDLength; UCHAR ucSSID[32]; } DOT11_SSID;
typedef struct { NDIS_OBJECT_HEADER Header; ULONG uNumOfEntries, uTotalNumOfEntries; DOT11_SSID SSIDs[1]; } DOT11_SSID_LIST;
ASSERT(sizeof(DOT11_SSID_LIST) == 48 && offsetof(DOT11_SSID_LIST, SSIDs) == 12);
typedef struct { NDIS_OBJECT_HEADER Header; ULONG uNumOfEntries, uTotalNumOfEntries; UCHAR BSSIDs[1][6]; } DOT11_BSSID_LIST;
ASSERT(sizeof(DOT11_BSSID_LIST) == 20);
typedef struct { NDIS_OBJECT_HEADER Header; ULONG uNumOfEntries, uTotalNumOfEntries; ULONG AlgorithmIds[1]; } DOT11_AUTH_ALGORITHM_LIST;
ASSERT(sizeof(DOT11_AUTH_ALGORITHM_LIST) == 16);
typedef struct { USHORT usEtherType, usExemptionActionType, usExemptionPacketType; } DOT11_PRIVACY_EXEMPTION;
typedef struct { NDIS_OBJECT_HEADER Header; ULONG uNumOfEntries, uTotalNumOfEntries; DOT11_PRIVACY_EXEMPTION e[1]; } DOT11_PRIVACY_EXEMPTION_LIST;
ASSERT(sizeof(DOT11_PRIVACY_EXEMPTION_LIST) == 20 && offsetof(DOT11_PRIVACY_EXEMPTION_LIST, e) == 12);
typedef struct {
    ULONG dot11BSSType; UCHAR dot11BSSID[6]; ULONG dot11ScanType; UCHAR bRestrictedScan;
    ULONG udot11SSIDsOffset, uNumOfdot11SSIDs; UCHAR bUseRequestIE;
    ULONG uRequestIDsOffset, uNumOfRequestIDs, uPhyTypeInfosOffset, uNumOfPhyTypeInfos, uIEsOffset, uIEsLength;
    UCHAR ucBuffer[1];
} DOT11_SCAN_REQUEST_V2;
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, dot11ScanType) == 12);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, bRestrictedScan) == 16);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, udot11SSIDsOffset) == 20);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, uNumOfdot11SSIDs) == 24);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, bUseRequestIE) == 28);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, uRequestIDsOffset) == 32);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, uPhyTypeInfosOffset) == 40);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, uIEsOffset) == 48);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, uIEsLength) == 52);
ASSERT(offsetof(DOT11_SCAN_REQUEST_V2, ucBuffer) == 56);
typedef struct { ULONG dot11ResetType; UCHAR dot11MacAddress[6]; UCHAR bSetDefaultMIB; } DOT11_RESET_REQUEST;
ASSERT(offsetof(DOT11_RESET_REQUEST, bSetDefaultMIB) == 10 && sizeof(DOT11_RESET_REQUEST) == 12);
typedef struct { ULONG dot11PowerMode, uPowerSaveLevel; USHORT usListenInterval, usAID; UCHAR bReceiveDTIMs; } DOT11_POWER_MGMT_MODE;
ASSERT(offsetof(DOT11_POWER_MGMT_MODE, usAID) == 10 && sizeof(DOT11_POWER_MGMT_MODE) == 16);
typedef struct { NDIS_OBJECT_HEADER Header; ULONG uNumOfBytes, uTotalNumOfBytes; UCHAR ucBuffer[1]; } DOT11_BYTE_ARRAY;
ASSERT(offsetof(DOT11_BYTE_ARRAY, ucBuffer) == 12 && sizeof(DOT11_BYTE_ARRAY) == 16);
typedef struct { UCHAR PeerMacAddr[6]; ULONG AlgorithmId, Direction; UCHAR bDelete, bStatic; USHORT usKeyLength; UCHAR ucKey[1]; } DOT11_CIPHER_KEY_MAPPING_KEY_VALUE;
ASSERT(offsetof(DOT11_CIPHER_KEY_MAPPING_KEY_VALUE, AlgorithmId) == 8);
ASSERT(offsetof(DOT11_CIPHER_KEY_MAPPING_KEY_VALUE, bDelete) == 16);
ASSERT(offsetof(DOT11_CIPHER_KEY_MAPPING_KEY_VALUE, usKeyLength) == 18);
ASSERT(offsetof(DOT11_CIPHER_KEY_MAPPING_KEY_VALUE, ucKey) == 20);
typedef struct { NDIS_OBJECT_HEADER Header; ULONG uKeyIndex, AlgorithmId; UCHAR MacAddr[6]; UCHAR bDelete, bStatic; USHORT usKeyLength; UCHAR ucKey[1]; } DOT11_CIPHER_DEFAULT_KEY_VALUE;
ASSERT(offsetof(DOT11_CIPHER_DEFAULT_KEY_VALUE, MacAddr) == 12);
ASSERT(offsetof(DOT11_CIPHER_DEFAULT_KEY_VALUE, bDelete) == 18);
ASSERT(offsetof(DOT11_CIPHER_DEFAULT_KEY_VALUE, usKeyLength) == 20);
ASSERT(offsetof(DOT11_CIPHER_DEFAULT_KEY_VALUE, ucKey) == 22);
ASSERT(sizeof(DOT11_CIPHER_DEFAULT_KEY_VALUE) == 24);
typedef struct {
    NDIS_OBJECT_HEADER Header; UCHAR MacAddr[6]; ULONG uStatus; UCHAR bReAssocReq, bReAssocResp;
    ULONG uAssocReqOffset, uAssocReqSize, uAssocRespOffset, uAssocRespSize, uBeaconOffset, uBeaconSize, uIHVDataOffset, uIHVDataSize;
} DOT11_ASSOCIATION_COMPLETION_PARAMETERS_HEAD;
ASSERT(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS_HEAD, uStatus) == 12);
ASSERT(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS_HEAD, bReAssocReq) == 16);
ASSERT(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS_HEAD, uAssocReqOffset) == 20);
ASSERT(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS_HEAD, uAssocRespSize) == 32);
ASSERT(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS_HEAD, uIHVDataSize) == 48);

/* NDIS 5.1 (ntddndis.h of WDK 7.1). */
typedef struct { ULONG SsidLength; UCHAR Ssid[32]; } NDIS_802_11_SSID;
typedef struct { ULONG Length, HopPattern, HopSet, DwellTime; } NDIS_802_11_CONFIGURATION_FH;
typedef struct { ULONG Length, BeaconPeriod, ATIMWindow, DSConfig; NDIS_802_11_CONFIGURATION_FH FHConfig; } NDIS_802_11_CONFIGURATION;
typedef struct {
    ULONG Length; UCHAR MacAddress[6]; UCHAR Reserved[2]; NDIS_802_11_SSID Ssid; ULONG Privacy; LONG Rssi;
    ULONG NetworkTypeInUse; NDIS_802_11_CONFIGURATION Configuration; ULONG InfrastructureMode;
    UCHAR SupportedRates[16]; ULONG IELength; UCHAR IEs[1];
} NDIS_WLAN_BSSID_EX;
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, Ssid) == 12);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, Privacy) == 48);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, Rssi) == 52);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, NetworkTypeInUse) == 56);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, Configuration) == 60);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, Configuration.DSConfig) == 72);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, InfrastructureMode) == 92);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, SupportedRates) == 96);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, IELength) == 112);
ASSERT(offsetof(NDIS_WLAN_BSSID_EX, IEs) == 116);
typedef struct { ULONG Length, KeyIndex, KeyLength; UCHAR BSSID[6]; ULONGLONG KeyRSC; UCHAR KeyMaterial[1]; } NDIS_802_11_KEY;
ASSERT(offsetof(NDIS_802_11_KEY, BSSID) == 12 && offsetof(NDIS_802_11_KEY, KeyRSC) == 24 && offsetof(NDIS_802_11_KEY, KeyMaterial) == 32);
typedef struct { USHORT Capabilities, ListenInterval; UCHAR CurrentAPAddress[6]; } NDIS_802_11_AI_REQFI;
typedef struct { USHORT Capabilities, StatusCode, AssociationId; } NDIS_802_11_AI_RESFI;
typedef struct {
    ULONG Length; USHORT AvailableRequestFixedIEs; NDIS_802_11_AI_REQFI RequestFixedIEs; ULONG RequestIELength, OffsetRequestIEs;
    USHORT AvailableResponseFixedIEs; NDIS_802_11_AI_RESFI ResponseFixedIEs; ULONG ResponseIELength, OffsetResponseIEs;
} NDIS_802_11_ASSOCIATION_INFORMATION;
ASSERT(offsetof(NDIS_802_11_ASSOCIATION_INFORMATION, RequestFixedIEs) == 6);
ASSERT(offsetof(NDIS_802_11_ASSOCIATION_INFORMATION, RequestIELength) == 16);
ASSERT(offsetof(NDIS_802_11_ASSOCIATION_INFORMATION, AvailableResponseFixedIEs) == 24);
ASSERT(offsetof(NDIS_802_11_ASSOCIATION_INFORMATION, ResponseFixedIEs) == 26);
ASSERT(offsetof(NDIS_802_11_ASSOCIATION_INFORMATION, OffsetResponseIEs) == 36);
ASSERT(sizeof(NDIS_802_11_ASSOCIATION_INFORMATION) == 40);

#else
#include <stdio.h>
#include <string.h>
#include "../ndis/wkn6wifi.h"

#include "wifi_fixture.h"

static char fixtureSsid1[4];
static char fixtureSsid2[5];
static char fixtureSsid3[4];
static char fixtureSsid4[5];
static char fixtureSsid5[8];
static char fixtureSsid6[4];
static char fixtureSsid7[4];

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#ifdef WKNW_ABI_X64
/* Built with WKNW_ABI_X64 on the 64-bit build host, the test checks the x64
 * send context: DOT11_EXTSTA_SEND_CONTEXT declared again with 32-bit ULONGs
 * and a 64-bit pointer, as the x64 kit's windot11.h lays it out. */
#include <stddef.h>


#define X64_ASSERT_NAME_(line) wknw_x64_assert_##line
#define X64_ASSERT_NAME(line) X64_ASSERT_NAME_(line)
#define X64_ASSERT(expr) typedef char X64_ASSERT_NAME(__LINE__)[(expr) ? 1 : -1]
typedef struct { unsigned char Type, Revision; unsigned short Size; } X64_OBJECT_HEADER;
typedef struct {
    X64_OBJECT_HEADER Header;
    unsigned short usExemptionActionType;
    unsigned int uPhyId;
    unsigned int uDelayedSleepValue;
    void *pvMediaSpecificInfo;
    unsigned int uSendFlags;
} X64_SEND_CONTEXT;
X64_ASSERT(sizeof(void *) == 8);
X64_ASSERT(offsetof(X64_SEND_CONTEXT, pvMediaSpecificInfo) == 16);
X64_ASSERT(offsetof(X64_SEND_CONTEXT, uSendFlags) == 24 && WKNW_SEND_FLAGS_AT == 24);
X64_ASSERT(sizeof(X64_SEND_CONTEXT) == 32 && WKNW_SEND_CONTEXT_SIZE == 32);
#else
typedef char wknw_x86_send_context[WKNW_SEND_CONTEXT_SIZE == 24 && WKNW_SEND_FLAGS_AT == 20 ? 1 : -1];
#endif

static const WKNW_U8 Bssid[6] = { 0x02, 0x49, 0x65, 0x00, 0x00, 0x01 };
static const WKNW_U8 Own[6] = { 0x00, 0x13, 0xE8, 0x11, 0x22, 0x33 };
static const WKNW_U8 Peer[6] = { 0x52, 0x54, 0x00, 0x12, 0x35, 0x02 };

static size_t ethFrame(WKNW_U8 *f, WKNW_U16 type, size_t payload)
{
    size_t i;
    memcpy(f, Peer, 6);
    memcpy(f + 6, Own, 6);
    f[12] = (WKNW_U8)(type >> 8);
    f[13] = (WKNW_U8)type;
    for (i = 0; i < payload; i++) f[14 + i] = (WKNW_U8)(i * 7 + 1);
    return 14 + payload;
}

static void testSendIpv4(void)
{
    WKNW_U8 eth[1514], msdu[WKNW_SEND_MAX + 8], back[1600];
    size_t n = ethFrame(eth, 0x0800, 100), m, w;
    static const WKNW_U8 snap[8] = { 0xAA, 0xAA, 0x03, 0, 0, 0, 0x08, 0x00 };
    m = WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu);
    CHECK(m == 24 + 8 + 100);
    CHECK(msdu[0] == 0x08 && msdu[1] == 0x01);            /* data, To DS */
    CHECK(memcmp(msdu + 4, Bssid, 6) == 0);
    CHECK(memcmp(msdu + 10, Own, 6) == 0);
    CHECK(memcmp(msdu + 16, Peer, 6) == 0);
    CHECK(memcmp(msdu + 24, snap, 8) == 0);
    CHECK(memcmp(msdu + 32, eth + 14, 100) == 0);
    /* the same frame as the AP would send it back: From DS, addr1 us, addr3 source */
    msdu[1] = 0x02;
    memcpy(msdu + 4, Own, 6);
    memcpy(msdu + 10, Bssid, 6);
    memcpy(msdu + 16, Peer, 6);
    CHECK(WkNwDot11ToEth(msdu, m, back, sizeof back, &w) == WKNW_RX_OK);
    CHECK(w == n);
    CHECK(memcmp(back, Own, 6) == 0 && memcmp(back + 6, Peer, 6) == 0);
    CHECK(back[12] == 0x08 && back[13] == 0x00);
    CHECK(memcmp(back + 14, eth + 14, 100) == 0);
}

static void testSend8021H(void)
{
    WKNW_U8 eth[200], msdu[400];
    WKNW_ENCAP table[2] = { { 0x0800, WKNW_ENCAP_802_1H }, { 0x8137, WKNW_ENCAP_RFC_1042 } };
    size_t n = ethFrame(eth, 0x8137, 40);
    CHECK(WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu) == 24 + 8 + 40);
    CHECK(msdu[29] == 0xF8 && msdu[30] == 0x81 && msdu[31] == 0x37);
    n = ethFrame(eth, 0x80F3, 40);
    WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu);
    CHECK(msdu[29] == 0xF8);
    /* the image's table overrides both ways */
    n = ethFrame(eth, 0x8137, 40);
    WkNwEthToDot11(eth, n, Bssid, 0, table, 2, msdu, sizeof msdu);
    CHECK(msdu[29] == 0x00);
    n = ethFrame(eth, 0x0800, 40);
    WkNwEthToDot11(eth, n, Bssid, 0, table, 2, msdu, sizeof msdu);
    CHECK(msdu[29] == 0xF8);
    /* EtherType 0, the wildcard: every EtherType no other entry names */
    {
        WKNW_ENCAP wild[2] = { { 0, WKNW_ENCAP_802_1H }, { 0x8137, WKNW_ENCAP_RFC_1042 } };
        WKNW_ENCAP rfc[1] = { { 0, WKNW_ENCAP_RFC_1042 } }, odd[1] = { { 0, 7 } };
        n = ethFrame(eth, 0x0800, 40);
        WkNwEthToDot11(eth, n, Bssid, 0, wild, 1, msdu, sizeof msdu);
        CHECK(msdu[29] == 0xF8);
        n = ethFrame(eth, 0x8137, 40);
        WkNwEthToDot11(eth, n, Bssid, 0, wild, 2, msdu, sizeof msdu);
        CHECK(msdu[29] == 0x00);                        /* the named entry first */
        n = ethFrame(eth, 0x86DD, 40);
        WkNwEthToDot11(eth, n, Bssid, 0, wild, 2, msdu, sizeof msdu);
        CHECK(msdu[29] == 0xF8);
        n = ethFrame(eth, 0x80F3, 40);
        WkNwEthToDot11(eth, n, Bssid, 0, rfc, 1, msdu, sizeof msdu);
        CHECK(msdu[29] == 0x00);                        /* even over the 802.1H default */
        WkNwEthToDot11(eth, n, Bssid, 0, odd, 1, msdu, sizeof msdu);
        CHECK(msdu[29] == 0xF8);                        /* an unknown encapsulation: the default */
    }
}

static void testLengthFrames(void)
{
    WKNW_U8 eth[200], msdu[400], back[400];
    size_t n = ethFrame(eth, 46, 60), m, w;   /* 46 bytes of LLC data, 14 of padding */
    eth[14] = 0x42;
    eth[15] = 0x42;
    eth[16] = 0x03;
    m = WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu);
    CHECK(m == 24 + 46);
    CHECK(memcmp(msdu + 24, eth + 14, 46) == 0);
    msdu[1] = 0x02;
    CHECK(WkNwDot11ToEth(msdu, m, back, sizeof back, &w) == WKNW_RX_OK);
    CHECK(w == 14 + 46 && back[12] == 0 && back[13] == 46);
    CHECK(memcmp(back + 14, eth + 14, 46) == 0);
    /* a length field beyond the frame, and one below an LLC header */
    n = ethFrame(eth, 70, 60);
    CHECK(WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu) == 0);
    n = ethFrame(eth, 2, 60);
    CHECK(WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu) == 0);
}

static void testSendLimits(void)
{
    WKNW_U8 eth[1600], msdu[WKNW_SEND_MAX];
    size_t n = ethFrame(eth, 0x0800, 1500);
    CHECK(WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu) == WKNW_SEND_MAX);
    CHECK(WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu - 1) == 0);
    n = ethFrame(eth, 0x0800, 1501);
    CHECK(WkNwEthToDot11(eth, n, Bssid, 0, NULL, 0, msdu, sizeof msdu) == 0);
    CHECK(WkNwEthToDot11(eth, 13, Bssid, 0, NULL, 0, msdu, sizeof msdu) == 0);
}

static void testIbss(void)
{
    WKNW_U8 eth[200], msdu[400], back[400];
    size_t n = ethFrame(eth, 0x0806, 28), m, w;
    m = WkNwEthToDot11(eth, n, Bssid, 1, NULL, 0, msdu, sizeof msdu);
    CHECK(msdu[1] == 0x00);
    CHECK(memcmp(msdu + 4, Peer, 6) == 0 && memcmp(msdu + 10, Own, 6) == 0 &&
          memcmp(msdu + 16, Bssid, 6) == 0);
    CHECK(WkNwDot11ToEth(msdu, m, back, sizeof back, &w) == WKNW_RX_OK);
    CHECK(memcmp(back, Peer, 6) == 0 && memcmp(back + 6, Own, 6) == 0);
}

/* A received data frame built by hand: fc, the four addresses, QoS and HT
 * control as asked, then an RFC 1042 body with EtherType 0800h. */
static size_t rxFrame(WKNW_U8 *f, WKNW_U8 fc0, WKNW_U8 fc1, size_t payload)
{
    size_t h = 24, i;
    memset(f, 0, 64);
    f[0] = fc0;
    f[1] = fc1;
    memcpy(f + 4, Own, 6);         /* addr1 */
    memcpy(f + 10, Bssid, 6);      /* addr2 */
    memcpy(f + 16, Peer, 6);       /* addr3 */
    if ((fc1 & 3) == 3) {
        static const WKNW_U8 a4[6] = { 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F };
        memcpy(f + 24, a4, 6);
        h += 6;
    }
    if (fc0 & 0x80) {
        f[h] = 0x05;               /* TID 5 */
        h += 2;
        if (fc1 & 0x80) h += 4;
    }
    f[h] = 0xAA; f[h + 1] = 0xAA; f[h + 2] = 0x03; f[h + 6] = 0x08; f[h + 7] = 0x00;
    for (i = 0; i < payload; i++) f[h + 8 + i] = (WKNW_U8)(0xC0 + i);
    return h + 8 + payload;
}

static void testReceiveForms(void)
{
    WKNW_U8 f[200], e[200];
    size_t n, w;
    n = rxFrame(f, 0x88, 0x02, 20);                       /* QoS data, From DS */
    CHECK(WkNwDot11HeaderLength(f) == 26);
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK && w == 34);
    CHECK(memcmp(e, Own, 6) == 0 && memcmp(e + 6, Peer, 6) == 0 && e[14] == 0xC0);
    n = rxFrame(f, 0x88, 0x82, 20);                       /* QoS with HT control */
    CHECK(WkNwDot11HeaderLength(f) == 30);
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK && w == 34 && e[14] == 0xC0);
    n = rxFrame(f, 0x08, 0x82, 20);                       /* order bit, no QoS: no HT field */
    CHECK(WkNwDot11HeaderLength(f) == 24);
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK && e[14] == 0xC0);
    n = rxFrame(f, 0x08, 0x01, 20);                       /* To DS: da addr3, sa addr2 */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK);
    CHECK(memcmp(e, Peer, 6) == 0 && memcmp(e + 6, Bssid, 6) == 0);
    n = rxFrame(f, 0x08, 0x03, 20);                       /* four addresses */
    CHECK(WkNwDot11HeaderLength(f) == 30);
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK);
    CHECK(memcmp(e, Peer, 6) == 0 && e[6] == 0x0A && e[11] == 0x0F);
    n = rxFrame(f, 0x88, 0x83, 20);                       /* four addresses, QoS and HT control */
    CHECK(WkNwDot11HeaderLength(f) == 36);
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK && w == 34 && e[6] == 0x0A && e[14] == 0xC0);
    CHECK(WkNwDot11ToEth(f, n, e, 34, &w) == WKNW_RX_OK);  /* an exact fit */
    CHECK(WkNwDot11ToEth(f, n, e, 33, &w) == WKNW_RX_TOO_LONG);
    /* in place, as the layer converts its receive copy: the same frame */
    {
        static const WKNW_U8 forms[][2] = { { 0x08, 0x02 }, { 0x08, 0x01 }, { 0x08, 0x00 },
                                            { 0x08, 0x03 }, { 0x88, 0x83 } };
        unsigned k;
        size_t w2;
        for (k = 0; k < sizeof forms / sizeof forms[0]; k++) {
            n = rxFrame(f, forms[k][0], forms[k][1], 20);
            CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK);
            CHECK(WkNwDot11ToEth(f, n, f, n, &w2) == WKNW_RX_OK && w2 == w && memcmp(f, e, w) == 0);
        }
        n = rxFrame(f, 0x08, 0x02, 20);
        f[24 + 2] = 0x42;                                 /* not SNAP: an 802.3 frame, in place */
        CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK);
        CHECK(WkNwDot11ToEth(f, n, f, n, &w2) == WKNW_RX_OK && w2 == w && memcmp(f, e, w) == 0);
    }
    n = rxFrame(f, 0x88, 0x02, 20);
    f[24] |= 0x80;                                        /* A-MSDU present */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_NOT_DATA);
    n = rxFrame(f, 0x80, 0x03, 0);                        /* a management frame: no address 4 */
    CHECK(WkNwDot11HeaderLength(f) == 24);
    n = rxFrame(f, 0xD8, 0x02, 20);                       /* reserved data subtype */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_NOT_DATA);
    n = rxFrame(f, 0x08, 0x42, 20);                       /* protected bit: already decrypted */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK && e[14] == 0xC0);
}

static void testReceiveDrops(void)
{
    WKNW_U8 f[200], e[2000];
    size_t n, w;
    n = rxFrame(f, 0x48, 0x01, 0);                        /* null function */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_NULL && w == 0);
    n = rxFrame(f, 0xC8, 0x01, 0);                        /* QoS null */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_NULL);
    n = rxFrame(f, 0x80, 0x00, 0);                        /* a beacon */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_NOT_DATA);
    n = rxFrame(f, 0x08, 0x02, 20);
    CHECK(WkNwDot11ToEth(f, 26, e, sizeof e, &w) == WKNW_RX_SHORT);
    CHECK(WkNwDot11ToEth(f, 1, e, sizeof e, &w) == WKNW_RX_SHORT);
    CHECK(WkNwDot11ToEth(f, n, e, 21, &w) == WKNW_RX_TOO_LONG);
    f[0] = 0x09;                                          /* protocol version 1 */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_NOT_DATA);
}

static void testReceiveNonSnap(void)
{
    WKNW_U8 f[200], e[200];
    size_t n, w;
    n = rxFrame(f, 0x08, 0x02, 10);
    f[24] = 0xE0; f[25] = 0xE0; f[26] = 0x03;            /* IPX over 802.2 */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK);
    CHECK(w == 14 + 18 && e[12] == 0 && e[13] == 18 && e[14] == 0xE0);
    n = rxFrame(f, 0x08, 0x02, 10);
    f[29] = 0xF8;                                         /* 802.1H */
    CHECK(WkNwDot11ToEth(f, n, e, sizeof e, &w) == WKNW_RX_OK && w == 24 && e[12] == 0x08);
}

static void testSendContext(void)
{
    WKNW_U8 eth[64], c[WKNW_SEND_CONTEXT_SIZE];
    ethFrame(eth, 0x888E, 10);
    CHECK(WkNwIsEapol(eth, 24));
    CHECK(WkNwIsEapol(eth, 14));
    CHECK(!WkNwIsEapol(eth, 13));
    memset(c, 0xEE, sizeof c);
    WkNwSendContext(c, 1);
    /* the header's size is the structure's on the target: 24 on x86, 32 on x64 */
    CHECK(c[0] == 0x80 && c[1] == 1 && c[2] == WKNW_SEND_CONTEXT_SIZE && c[3] == 0);
    CHECK(c[4] == WKNW_EXEMPT_NO_KEY && c[5] == 0);
    CHECK(c[8] == 0xFF && c[9] == 0xFF && c[10] == 0xFF && c[11] == 0xFF);
    CHECK(c[16] == 0 && c[WKNW_SEND_FLAGS_AT] == 0 && c[WKNW_SEND_CONTEXT_SIZE - 1] == 0);
    WkNwSendContext(c, 0);
    CHECK(c[4] == WKNW_EXEMPT_NONE);
}


static WKNW_U32 rd32(const WKNW_U8 *p) { return (WKNW_U32)(p[0] | (p[1] << 8) | (p[2] << 16) | ((WKNW_U32)p[3] << 24)); }
static WKNW_U32 rd16(const WKNW_U8 *p) { return (WKNW_U32)(p[0] | (p[1] << 8)); }
static void wr32(WKNW_U8 *p, WKNW_U32 v) { p[0] = (WKNW_U8)v; p[1] = (WKNW_U8)(v >> 8); p[2] = (WKNW_U8)(v >> 16); p[3] = (WKNW_U8)(v >> 24); }
static void wr16(WKNW_U8 *p, WKNW_U32 v) { p[0] = (WKNW_U8)v; p[1] = (WKNW_U8)(v >> 8); }

static void testAlgorithms(void)
{
    WKNW_U32 a[3];
    CHECK(WkNwAuthAlgorithms(WKNW_AUTH_OPEN, a) == 1 && a[0] == 1);
    CHECK(WkNwAuthAlgorithms(WKNW_AUTH_AUTO, a) == 2 && a[0] == 1 && a[1] == 2);
    CHECK(WkNwAuthAlgorithms(WKNW_AUTH_WPA2PSK, a) == 1 && a[0] == 7);
    CHECK(WkNwAuthAlgorithms(WKNW_AUTH_WPA2, a) == 1 && a[0] == 6);
    CHECK(WkNwAuthAlgorithms(WKNW_AUTH_WPAPSK, a) == 1 && a[0] == 4);
    CHECK(WkNwAuthAlgorithms(9, a) == 0);
    CHECK(WkNwUnicastCiphers(WKNW_ENC_CCMP, a) == 1 && a[0] == 4);
    CHECK(WkNwUnicastCiphers(WKNW_ENC_WEP, a) == 1 && a[0] == 0x101);
    CHECK(WkNwUnicastCiphers(2, a) == 0);           /* a "key absent" form is not a setting */
    CHECK(WkNwMulticastCiphers(WKNW_ENC_CCMP, a) == 3 && a[0] == 4 && a[1] == 2 && a[2] == 0x101);
    CHECK(WkNwMulticastCiphers(WKNW_ENC_TKIP, a) == 2 && a[0] == 2);
    /* infrastructure only: the glue refuses the other modes */
    CHECK(WkNwBssType(WKNW_INFRA_BSS) == 1 && WkNwBssType(WKNW_INFRA_IBSS) == 1 && WkNwBssType(WKNW_INFRA_AUTO) == 1);
}

static void testBuilders(void)
{
    WKNW_U8 b[256];
    WKNW_U32 ids[2] = { 6, 7 };
    WKNW_U8 ssid[7] = { 0, 0, 0, 0, 0, 0, 0 };
    memcpy(ssid, fixtureSsid5, 7);
    CHECK(WkNwBuildSsidList(ssid, 7, b, sizeof b) == 48);
    CHECK(b[0] == 0x80 && b[1] == 1 && rd16(b + 2) == 48 && rd32(b + 4) == 1 && rd32(b + 8) == 1);
    CHECK(rd32(b + 12) == 7 && memcmp(b + 16, fixtureSsid5, 7) == 0 && b[23] == 0);
    CHECK(WkNwBuildSsidList(ssid, 33, b, sizeof b) == 0);
    CHECK(WkNwBuildSsidList(ssid, 7, b, 47) == 0);
    CHECK(WkNwBuildBssidList(NULL, b, sizeof b) == 20 && b[12] == 0xFF && b[17] == 0xFF && rd16(b + 2) == 20);
    CHECK(WkNwBuildBssidList(Bssid, b, sizeof b) == 20 && memcmp(b + 12, Bssid, 6) == 0);
    CHECK(WkNwBuildEmptyMacList(b, sizeof b) == 64 && rd32(b + 4) == 0 && rd16(b + 2) == 20 && b[63] == 0);
    CHECK(WkNwBuildEmptyMacList(b, 63) == 0);
    CHECK(WkNwBuildAlgorithmList(ids, 2, b, sizeof b) == 20 && rd16(b + 2) == 16 && rd32(b + 12) == 6 && rd32(b + 16) == 7);
    CHECK(WkNwBuildAlgorithmList(ids, 1, b, sizeof b) == 16);
    CHECK(WkNwBuildAlgorithmList(ids, 0x40000000u, b, sizeof b) == 0);
    CHECK(WkNwBuildAlgorithmList(ids, 1, b, 8) == 0);
    CHECK(WkNwBuildExemptionList(1, b, sizeof b) == 18 && rd32(b + 4) == 1 && rd16(b + 2) == 20);
    CHECK(b[12] == 0x88 && b[13] == 0x8E && rd16(b + 14) == 2 && rd16(b + 16) == 1);
    CHECK(WkNwBuildExemptionList(0, b, sizeof b) == 12 && rd32(b + 4) == 0 && rd16(b + 2) == 20);
    CHECK(WkNwBuildAnyPhyList(b, sizeof b) == 16 && rd32(b + 12) == 0xFFFFFFFFu);
    CHECK(WkNwBuildScanRequest(b, sizeof b) == 92);
    CHECK(rd32(b) == 3 && b[4] == 0xFF && b[9] == 0xFF && rd32(b + 12) == 3 && b[16] == 0);
    CHECK(rd32(b + 20) == 0 && rd32(b + 24) == 1 && rd32(b + 56) == 0 && rd32(b + 40) == 0 && rd32(b + 44) == 0);
    CHECK(rd32(b + 48) == 36 && rd32(b + 52) == 0);
    CHECK(WkNwBuildResetRequest(Own, b, sizeof b) == 12 && rd32(b) == 3 && memcmp(b + 4, Own, 6) == 0 && b[10] == 1);
    CHECK(WkNwBuildOperationMode(b, sizeof b) == 8 && rd32(b + 4) == 4);
    CHECK(WkNwBuildPowerMode(0, b, sizeof b) == 4 && rd32(b) == 0);
    CHECK(WkNwBuildPowerMode(1, b, sizeof b) == 4 && rd32(b) == 16);
    CHECK(WkNwBuildPowerMode(2, b, sizeof b) == 4 && rd32(b) == 8 && WkNwBuildPowerMode(2, b, 3) == 0);
    CHECK(WkNwBuildPowerMode(3, b, sizeof b) == 0);
    CHECK(WkNwBuildU32(5, b, 4) == 4 && rd32(b) == 5 && WkNwBuildU32(5, b, 3) == 0);
    CHECK(WkNwBuildBool(7, b, 4) == 4 && rd32(b) == 1 && WkNwBuildBool(0, b, 4) == 4 && rd32(b) == 0);
    CHECK(WkNwBuildBool(1, b, 3) == 0);
}

static size_t ndisKey(WKNW_U8 *k, WKNW_U32 index, const WKNW_U8 *bssid, WKNW_U32 keyLength)
{
    WKNW_U32 i;
    memset(k, 0, 32 + keyLength);
    wr32(k, 32 + keyLength);
    wr32(k + 4, index);
    wr32(k + 8, keyLength);
    memcpy(k + 12, bssid, 6);
    for (i = 0; i < keyLength; i++) k[32 + i] = (WKNW_U8)(0x10 + i);
    return 32 + keyLength;
}

static void testKeys(void)
{
    WKNW_U8 k[80], b[128];
    WKNW_U32 oid = 0, st = 0;
    static const WKNW_U8 bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    size_t n;
    /* pairwise CCMP, BSSID given */
    n = ndisKey(k, 0xC0000000u, Bssid, 16);
    /* the Windows 7 WPA2 trace's form: 60 bytes, DOT11_KEY_ALGO_CCMP in ucKey */
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 12 + 20 + 28 && st == WKNW_SUCCESS);
    CHECK(oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    CHECK(b[0] == 0x80 && b[1] == 1 && rd16(b + 2) == 16 && rd32(b + 4) == 48 && rd32(b + 8) == 48);
    CHECK(memcmp(b + 12, Bssid, 6) == 0 && rd32(b + 20) == 4 && rd32(b + 24) == 3 && b[28] == 0 && rd16(b + 30) == 28);
    CHECK(rd32(b + 32) == 0 && rd32(b + 36) == 0 && rd32(b + 40) == 16 && b[44] == 0x10 && b[59] == 0x1F);
    /* pairwise with the broadcast BSSID: the associated BSSID */
    n = ndisKey(k, 0xC0000000u, bcast, 16);
    CHECK(WkNwAddKey(k, n, 0, Own, &oid, b, sizeof b, &st) && memcmp(b + 12, Own, 6) == 0);
    CHECK(WkNwAddKey(k, n, 0, NULL, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_DATA);
    /* group CCMP key 1, and a TKIP group key 2 */
    n = ndisKey(k, 0x20000001u, bcast, 16);
    /* 50 bytes, the associated BSSID named, as in the trace */
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 22 + 28 && oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY);
    CHECK(b[0] == 0x80 && rd16(b + 2) == 24 && rd32(b + 4) == 1 && rd32(b + 8) == 4 && memcmp(b + 12, Bssid, 6) == 0);
    CHECK(b[18] == 0 && rd16(b + 20) == 28 && b[22] == 0 && rd32(b + 30) == 16 && b[34] == 0x10 && b[49] == 0x1F);
    n = ndisKey(k, 0x00000001u, bcast, 16);
    CHECK(WkNwAddKey(k, n, 0, NULL, &oid, b, sizeof b, &st) == 22 + 28 && b[12] == 0 && b[17] == 0);
    /* TKIP requires a matching association and is refused for pairwise. */
    n = ndisKey(k, 0x00000002u, bcast, 32);
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 0 && st == WKNW_NOT_SUPPORTED);
    CHECK(WkNwAddKey(k, n, 1, Bssid, &oid, b, sizeof b, &st) == 70 &&
        st == WKNW_SUCCESS && oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY);
    CHECK(b[54] == 0x20 && b[61] == 0x27 && b[62] == 0x28 && b[69] == 0x2F);
    n = ndisKey(k, 0xC0000000u, Bssid, 32);
    CHECK(WkNwAddKey(k, n, 1, Bssid, &oid, b, sizeof b, &st) == 0 && st == WKNW_NOT_SUPPORTED);
    /* KeyRSC (question 875): a group key with bit 29 carries its receive
     * counter into ucIV48Counter; without bit 29 the counter stays zero */
    n = ndisKey(k, 0x20000001u, bcast, 16);
    k[24] = 0x11; k[25] = 0x22; k[26] = 0x33; k[27] = 0x44; k[28] = 0x55; k[29] = 0x66; k[30] = 0x77;
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 22 + 28 && st == WKNW_SUCCESS);
    CHECK(b[22] == 0x11 && b[23] == 0x22 && b[26] == 0x55 && b[27] == 0x66 && b[28] == 0 && rd32(b + 30) == 16);
    n = ndisKey(k, 0x00000001u, bcast, 16);
    k[24] = 0x11; k[25] = 0x22; k[29] = 0x66;
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 22 + 28);
    CHECK(b[22] == 0 && b[23] == 0 && b[27] == 0 && rd32(b + 30) == 16 && b[34] == 0x10);
    /* a zero counter with bit 29 set stays zero; a pairwise key takes its own */
    n = ndisKey(k, 0x20000001u, bcast, 16);
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 22 + 28 && b[22] == 0 && b[27] == 0);
    n = ndisKey(k, 0xE0000000u, Bssid, 16);
    k[24] = 0x01; k[29] = 0x06;
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 60 && b[32] == 0x01 && b[37] == 0x06 && b[38] == 0);
    CHECK(rd32(b + 40) == 16 && b[44] == 0x10);
    /* refusals: pairwise with index 1, pairwise without transmit, odd length, short, index 4 */
    n = ndisKey(k, 0xC0000001u, Bssid, 16);
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_DATA);
    n = ndisKey(k, 0x40000000u, Bssid, 16);                /* pairwise without the transmit bit */
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 60 && oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    n = ndisKey(k, 0xC0000000u, Bssid, 15);
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_DATA);
    n = ndisKey(k, 0xC0000000u, Bssid, 16);
    CHECK(WkNwAddKey(k, n - 1, 0, Bssid, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_LENGTH);
    CHECK(WkNwAddKey(k, 20, 0, Bssid, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_LENGTH);
    n = ndisKey(k, 0x00000004u, bcast, 16);
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, sizeof b, &st) == 0);
    n = ndisKey(k, 0xC0000000u, Bssid, 16);
    CHECK(WkNwAddKey(k, n, 0, Bssid, &oid, b, 40, &st) == 0 && st == WKNW_BUFFER_TOO_SHORT);
    /* remove: pairwise and group */
    wr32(k, 14); wr32(k + 4, 0x40000000u); memcpy(k + 8, Bssid, 6);
    CHECK(WkNwRemoveKey(k, 14, Own, &oid, b, sizeof b, &st) == 32 && oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    CHECK(memcmp(b + 12, Bssid, 6) == 0 && b[28] == 1 && rd16(b + 30) == 0);
    wr32(k + 4, 0x00000001u);
    CHECK(WkNwRemoveKey(k, 14, Own, &oid, b, sizeof b, &st) == 24 && oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY);
    CHECK(rd32(b + 4) == 1 && b[18] == 1);
    CHECK(WkNwRemoveKey(k, 13, Own, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_LENGTH);
    /* WEP */
    memset(k, 0, 40); wr32(k, 25); wr32(k + 4, 0x80000003u); wr32(k + 8, 13); k[12] = 0xAB;
    CHECK(WkNwAddWep(k, 25, &oid, b, sizeof b, &st) == 22 + 13 && oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY);
    CHECK(rd32(b + 4) == 3 && rd32(b + 8) == 5 && rd16(b + 20) == 13 && b[22] == 0xAB);
    wr32(k, 17); wr32(k + 8, 5);
    CHECK(WkNwAddWep(k, 17, &oid, b, sizeof b, &st) && rd32(b + 8) == 1);
    wr32(k, 18); wr32(k + 8, 6);
    CHECK(WkNwAddWep(k, 18, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_DATA);
    wr32(k, 25);
    wr32(k + 8, 13);
    CHECK(WkNwAddWep(k, 24, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_LENGTH);
    wr32(k, 20);                                            /* Length below the key's end */
    CHECK(WkNwAddWep(k, 25, &oid, b, sizeof b, &st) == 0 && st == WKNW_INVALID_LENGTH);
    wr32(k, 25);
}

/* One DOT11_BSS_ENTRY at x86 layout with the given IEs. */
static size_t bssEntry(WKNW_U8 *e, const WKNW_U8 *bssid, WKNW_U32 freq, WKNW_U32 type, int rssi,
    WKNW_U32 cap, const WKNW_U8 *ies, WKNW_U32 iesLength)
{
    memset(e, 0, 64);
    wr32(e + 4, freq);
    memcpy(e + 16, bssid, 6);
    wr32(e + 24, type);
    wr32(e + 28, (WKNW_U32)rssi);
    wr32(e + 32, 80);
    e[36] = 1;
    wr16(e + 38, 100);
    e[40] = 0x11; e[47] = 0x88;
    wr16(e + 56, cap);
    wr32(e + 60, iesLength);
    memcpy(e + 64, ies, iesLength);
    return 64 + iesLength;
}

static void testBssList(void)
{
    WKNW_U8 ies1[] = { 0, 7, 0, 0, 0, 0, 0, 0, 0, 1, 4, 0x82, 0x84, 0x8B, 0x96, 3, 1, 6,
                                    50, 4, 0x0C, 0x12, 0x18, 0x24 };
    WKNW_U8 ies2[] = { 0, 3, 0, 0, 0, 1, 2, 0x8C, 0x12, 0x30, 2, 1, 0 };
    static const WKNW_U8 other[6] = { 0x02, 0, 0, 0, 0, 0x22 };
    WKNW_U8 a[512], o[1024];
    size_t n = 12, need, e1, e2;
    WKNW_U32 st;
    memcpy(ies1 + 2, fixtureSsid5, 7);
    memcpy(ies2 + 2, fixtureSsid1, 3);
    memset(a, 0, 12);
    a[0] = 0x80; a[1] = 1;
    n += bssEntry(a + n, Bssid, 2437, 1, -40, 0x0411, ies1, sizeof ies1);
    e1 = (116 + 12 + sizeof ies1 + 3) & ~3u;
    n += bssEntry(a + n, other, 5180, 2, -70, 0x0002, ies2, sizeof ies2);
    e2 = (116 + 12 + sizeof ies2 + 3) & ~3u;
    wr32(a + 4, (WKNW_U32)(n - 12));
    wr32(a + 8, (WKNW_U32)(n - 12));
    st = WkNwBssList(a, n, o, sizeof o, &need);
    CHECK(st == WKNW_SUCCESS && need == 4 + e1 + e2);
    CHECK(rd32(o) == 2);
    CHECK(rd32(o + 4) == e1 && memcmp(o + 8, Bssid, 6) == 0);
    CHECK(rd32(o + 4 + 12) == 7 && memcmp(o + 4 + 16, fixtureSsid5, 7) == 0);
    CHECK(rd32(o + 4 + 48) == 1 && (int)rd32(o + 4 + 52) == -40 && rd32(o + 4 + 56) == 3);
    CHECK(rd32(o + 4 + 60) == 32 && rd32(o + 4 + 64) == 100 && rd32(o + 4 + 72) == 2437000 && rd32(o + 4 + 76) == 16);
    CHECK(rd32(o + 4 + 92) == 1 && o[4 + 96] == 0x82 && o[4 + 99] == 0x96 && o[4 + 100] == 0x0C && o[4 + 103] == 0x24);
    CHECK(rd32(o + 4 + 112) == 12 + sizeof ies1 && o[4 + 116] == 0x11 && o[4 + 123] == 0x88);
    CHECK(rd16(o + 4 + 124) == 100 && rd16(o + 4 + 126) == 0x0411 && o[4 + 128] == 0 && o[4 + 129] == 7);
    CHECK(rd32(o + 4 + e1) == e2 && rd32(o + 4 + e1 + 48) == 0 && rd32(o + 4 + e1 + 56) == 2 && rd32(o + 4 + e1 + 92) == 0);
    CHECK(rd32(o + 4 + e1 + 72) == 5180000);
    CHECK(WkNwBssList(a, n, o, need - 1, &need) == WKNW_BUFFER_TOO_SHORT && need == 4 + e1 + e2);
    /* one entry by BSSID: the same fixed part as the list's */
    {
        WKNW_U8 f[WKNW_BSSID_EX_FIXED];
        static const WKNW_U8 absent[6] = { 0x02, 0, 0, 0, 0, 0x33 };
        CHECK(WkNwBssFind(a, n, other, f) == 1 && memcmp(f, o + 4 + e1, WKNW_BSSID_EX_FIXED) == 0);
        CHECK(WkNwBssFind(a, n, Bssid, f) == 1 && memcmp(f, o + 4, WKNW_BSSID_EX_FIXED) == 0);
        CHECK(WkNwBssFind(a, n, absent, f) == 0);
        CHECK(WkNwBssFind(a, 11, Bssid, f) == 0);
    }
    /* an entry claiming more IEs than the array holds */
    wr32(a + 12 + 60, 4000);
    CHECK(WkNwBssList(a, n, o, sizeof o, &need) == WKNW_INVALID_DATA);
    /* an empty list */
    wr32(a + 4, 0);
    CHECK(WkNwBssList(a, 12, o, sizeof o, &need) == WKNW_SUCCESS && need == 4 && rd32(o) == 0);
    CHECK(WkNwBssList(a, 11, o, sizeof o, &need) == WKNW_INVALID_DATA);
    wr32(a + 4, 100);
    CHECK(WkNwBssList(a, 50, o, sizeof o, &need) == WKNW_INVALID_DATA);
}

static void testAssociationInfo(void)
{
    WKNW_U8 p[256], o[256];
    WKNW_U8 req[] = { 0x11, 0x04, 0x0A, 0x00, 0, 7, 0, 0, 0, 0, 0, 0, 0,
                                   0x30, 4, 1, 0, 0, 0x0F };
    static const WKNW_U8 resp[] = { 0x11, 0x04, 0x00, 0x00, 0x01, 0xC0, 1, 1, 0x82 };
    size_t need;
    memcpy(req + 6, fixtureSsid5, 7);
    memset(p, 0, 88);
    p[0] = 0x80; p[1] = 2; wr16(p + 2, 88);
    memcpy(p + 4, Bssid, 6);
    wr32(p + 20, 88); wr32(p + 24, sizeof req);
    wr32(p + 28, 88 + sizeof req); wr32(p + 32, sizeof resp);
    memcpy(p + 88, req, sizeof req);
    memcpy(p + 88 + sizeof req, resp, sizeof resp);
    CHECK(WkNwAssociationInfo(p, 88 + sizeof req + sizeof resp, o, sizeof o, &need) == WKNW_SUCCESS);
    CHECK(need == 40 + 15 + 3);
    CHECK(rd32(o) == 40 && rd16(o + 4) == 3 && rd16(o + 6) == 0x0411 && rd16(o + 8) == 10);
    CHECK(rd32(o + 16) == 15 && rd32(o + 20) == 40 && o[40] == 0 && o[41] == 7 && o[49] == 0x30 && o[50] == 4);
    CHECK(rd16(o + 24) == 7 && rd16(o + 26) == 0x0411 && rd16(o + 28) == 0 && rd16(o + 30) == 0xC001);
    CHECK(rd32(o + 32) == 3 && rd32(o + 36) == 55 && o[55] == 1 && o[57] == 0x82);
    /* a reassociation request carries the current AP */
    p[16] = 1;
    CHECK(WkNwAssociationInfo(p, 88 + sizeof req + sizeof resp, o, sizeof o, &need) == WKNW_SUCCESS);
    CHECK(need == 40 + 9 + 3 && rd16(o + 4) == 7 && o[10] == 0 && o[11] == 7 && rd32(o + 16) == 9);
    p[16] = 0;
    CHECK(WkNwAssociationInfo(p, 88 + sizeof req + sizeof resp, o, 57, &need) == WKNW_BUFFER_TOO_SHORT && need == 58);
    wr32(p + 24, 1000);
    CHECK(WkNwAssociationInfo(p, 88 + sizeof req + sizeof resp, o, sizeof o, &need) == WKNW_INVALID_DATA);
    CHECK(WkNwAssociationInfo(p, 40, o, sizeof o, &need) == WKNW_INVALID_DATA);
}

static const WKNW_REQ *peek(const WKNW_CTL *c) { return c->Count ? &c->Queue[c->Head] : NULL; }
static unsigned queued(const WKNW_CTL *c, WKNW_U32 oid, const WKNW_REQ **found);

/* Issue every queued request, each answered with ok (or fail for the OID
 * named), and record their OIDs. */
static unsigned drain(WKNW_CTL *c, WKNW_U32 *oids, unsigned max, WKNW_U32 failOid, WKNW_U32 failStatus)
{
    unsigned n = 0;
    const WKNW_REQ *r;
    if (c->HeadIssued && c->Count) {           /* a request already out completes first */
        WKNW_U32 oid = c->Queue[c->Head].Oid;
        if (n < max) oids[n] = oid;
        n++;
        WkNwCtlDone(c, oid == failOid ? failStatus : WKNW_SUCCESS);
    }
    while ((r = WkNwCtlNext(c)) != NULL) {
        WKNW_U32 oid = r->Oid;
        if (n < max) oids[n] = oid;
        n++;
        WkNwCtlDone(c, oid == failOid ? failStatus : WKNW_SUCCESS);
        if (n > 100) break;
    }
    return n;
}

static void status(WKNW_CTL *c, WKNW_U32 code, WKNW_U32 st)
{
    WKNW_U8 b[16];
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1; wr16(b + 2, 8);
    wr32(b + 4, st);
    WkNwCtlStatus(c, code, b, 8);
}

static void assocDone(WKNW_CTL *c, const WKNW_U8 *bssid)
{
    WKNW_U8 b[88];
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1;
    memcpy(b + 4, bssid, 6);
    {
        /* AuthAlgo at 52, UnicastCipher at 56: those the connect enabled */
        WKNW_U32 ids[3];
        if (WkNwAuthAlgorithms(c->Latch.Auth, ids)) wr32(b + 52, ids[0]);
        if (WkNwUnicastCiphers(c->Latch.Encryption, ids)) wr32(b + 56, ids[0]);
        wr32(b + 60, rd32(b + 56));                     /* the group cipher the same */
    }
    WkNwCtlStatus(c, WKNW_STATUS_ASSOCIATION_COMPLETION, b, sizeof b);
}

static void phy(WKNW_CTL *c, WKNW_U32 id, int on)
{
    WKNW_U8 b[12];
    memset(b, 0, sizeof b);
    wr32(b + 4, id);
    b[8] = 1;
    b[9] = (WKNW_U8)(on ? 1 : 0);
    WkNwCtlStatus(c, WKNW_STATUS_PHY_STATE_CHANGED, b, sizeof b);
}

static void testCtlBringUp(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    unsigned n, i;
    WkNwCtlInit(&c, Own);
    CHECK(c.State == WKNW_DOWN && peek(&c) == NULL);
    WkNwCtlBringUp(&c);
    CHECK(c.State == WKNW_BRINGUP);
    CHECK(peek(&c)->Oid == WKNW_OID_DOT11_CURRENT_OPERATION_MODE && peek(&c)->Mandatory);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 10);
    CHECK(o[0] == WKNW_OID_DOT11_CURRENT_OPERATION_MODE && o[1] == WKNW_OID_DOT11_RESET_REQUEST);
    CHECK(o[2] == WKNW_OID_DOT11_AUTO_CONFIG_ENABLED && o[9] == WKNW_OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD);
    for (i = 0; i < n; i++) CHECK(o[i] != WKNW_OID_DOT11_NIC_POWER_STATE);   /* not sent: on after the reset */
    CHECK(c.State == WKNW_IDLE && !c.InitFailed);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT && WkNwCtlIndication(&c) == 0);
    /* an optional default refused: still up */
    WkNwCtlInit(&c, Own);
    WkNwCtlBringUp(&c);
    drain(&c, o, 40, WKNW_OID_DOT11_SAFE_MODE_ENABLED, WKNW_NOT_SUPPORTED);
    CHECK(c.State == WKNW_IDLE && !c.InitFailed);
    /* the reset refused: the initialize fails */
    WkNwCtlInit(&c, Own);
    WkNwCtlBringUp(&c);
    n = drain(&c, o, 40, WKNW_OID_DOT11_RESET_REQUEST, WKNW_FAILURE);
    CHECK(n == 2 && c.State == WKNW_DOWN && c.InitFailed);
    /* the reset is a method request carrying our MAC */
    WkNwCtlInit(&c, Own);
    WkNwCtlBringUp(&c);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    CHECK(peek(&c)->Type == WKNW_REQ_METHOD && memcmp(peek(&c)->Data + 4, Own, 6) == 0);
}

static void upIdle(WKNW_CTL *c)
{
    WKNW_U32 o[40];
    WkNwCtlInit(c, Own);
    WkNwCtlBringUp(c);
    drain(c, o, 40, 0, 0);
    while (WkNwCtlIndication(c)) {}
}

/* The cipher lists go in Windows 7's 48- and 40-byte buffers; no multicast
 * list for CCMP. */
static void testCtlCipherBuffers(void)
{
    WKNW_CTL c;
    unsigned i, seen = 0;
    upIdle(&c);
    c.Latch.Encryption = WKNW_ENC_WEP;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    for (i = 0; i < c.Count; i++) {
        const WKNW_REQ *r = &c.Queue[(c.Head + i) % WKNW_QUEUE];
        if (r->Oid == WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM) {
            CHECK(r->Length == 48 && rd32(r->Data + 4) == 1 && rd32(r->Data + 12) == WKNW_DOT11_CIPHER_WEP && !r->Data[47]);
            seen |= 1;
        }
        if (r->Oid == WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM) {
            CHECK(r->Length == 40 && rd32(r->Data + 4) == 1 && !r->Data[39]);
            seen |= 2;
        }
    }
    CHECK(seen == 3);
    upIdle(&c);
    c.Latch.Encryption = WKNW_ENC_CCMP;
    c.Latch.Auth = WKNW_AUTH_WPA2PSK;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    for (i = 0; i < c.Count; i++)
        CHECK(c.Queue[(c.Head + i) % WKNW_QUEUE].Oid != WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM);
}

static void testCtlConnectOpen(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    unsigned n;
    const WKNW_REQ *r;
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
    CHECK(c.State == WKNW_CONNECTING);
    /* Windows 7's order (record 0115, section 3.11), no BSSID list; from
     * INIT no reset leads (the MT7612U trace) */
    CHECK(peek(&c)->Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 10 && o[0] == WKNW_OID_DOT11_DESIRED_SSID_LIST && o[9] == WKNW_OID_DOT11_CONNECT_REQUEST);
    /* with the image in OP (a connect request went since the last reset), a
     * reset to the default MIB first, byte for byte as the RTL8821CU trace
     * has it (type 3, the adapter's address, bSetDefaultMIB 1) */
    upIdle(&c);
    c.ImageOp = 1;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
    r = peek(&c);
    CHECK(r->Oid == WKNW_OID_DOT11_RESET_REQUEST && r->Type == WKNW_REQ_METHOD && r->Length == 12 &&
        rd32(r->Data) == 3 && memcmp(r->Data + 4, c.Mac, 6) == 0 && r->Data[10] == 1 && !r->Data[11] && r->Required);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 11);
    CHECK(o[1] == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    CHECK(o[2] == WKNW_OID_DOT11_DESIRED_BSS_TYPE && o[3] == WKNW_OID_DOT11_HIDDEN_NETWORK_ENABLED);
    CHECK(o[4] == WKNW_OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM);
    CHECK(o[5] == WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM && o[6] == WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM);
    CHECK(o[7] == WKNW_OID_DOT11_EXCLUDE_UNENCRYPTED && o[8] == WKNW_OID_DOT11_PRIVACY_EXEMPTION_LIST);
    CHECK(o[9] == WKNW_OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST && o[10] == WKNW_OID_DOT11_CONNECT_REQUEST);
    CHECK(c.State == WKNW_CONNECTING && c.ConnectIssued);
    CHECK(WkNwCtlIndication(&c) == 0);
    status(&c, WKNW_STATUS_CONNECTION_START, 0);
    status(&c, WKNW_STATUS_ASSOCIATION_START, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && c.Associated && memcmp(c.Bssid, Bssid, 6) == 0);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
    /* a scan while connected goes to the image; while roaming it does not */
    CHECK(WkNwCtlScan(&c) == 1 && peek(&c)->Oid == WKNW_OID_DOT11_SCAN_REQUEST);
    drain(&c, o, 40, 0, 0);
    /* a roam while associated: a new association, so a reconnect (re-key) */
    status(&c, WKNW_STATUS_ROAMING_START, 0);
    CHECK(c.State == WKNW_ROAMING && WkNwCtlScan(&c) == 0);
    status(&c, WKNW_STATUS_ROAMING_COMPLETION, 0);      /* no association completion: refused */
    CHECK(c.State == WKNW_LEAVING && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    drain(&c, o, 40, 0, 0);
    CHECK(c.State == WKNW_IDLE);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
    status(&c, WKNW_STATUS_ROAMING_START, 0);
    assocDone(&c, Own);
    status(&c, WKNW_STATUS_ROAMING_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && memcmp(c.Bssid, Own, 6) == 0);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_RECONNECT && WkNwCtlIndication(&c) == 0);
    /* the old AP's disassociation inside the roam: disconnected, then connected */
    status(&c, WKNW_STATUS_ROAMING_START, 0);
    status(&c, WKNW_STATUS_DISASSOCIATION, 0);
    CHECK(c.State == WKNW_ROAMING && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_ROAMING_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
    /* disassociation first, then the image's roam */
    status(&c, WKNW_STATUS_DISASSOCIATION, 0);
    CHECK(c.State == WKNW_CONNECTING && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    status(&c, WKNW_STATUS_ROAMING_START, 0);
    CHECK(c.State == WKNW_ROAMING);
    assocDone(&c, Own);
    status(&c, WKNW_STATUS_ROAMING_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
    /* the AP goes away: disconnected, the image stays in OP and reconnects
     * by itself; its completion needs the new association's */
    status(&c, WKNW_STATUS_DISASSOCIATION, 0);
    CHECK(c.State == WKNW_CONNECTING && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    status(&c, WKNW_STATUS_ROAMING_COMPLETION, 0);      /* not roaming: ignored */
    CHECK(c.State == WKNW_CONNECTING && WkNwCtlIndication(&c) == 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED);
    WkNwCtlIndication(&c);
    /* the user leaves */
    WkNwCtlDisassociate(&c);
    CHECK(c.State == WKNW_LEAVING && peek(&c)->Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT && WkNwCtlIndication(&c) == 0);
    drain(&c, o, 40, 0, 0);
    CHECK(c.State == WKNW_IDLE);
}

static void testCtlConnectWpa2(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    const WKNW_REQ *r;
    upIdle(&c);
    c.Latch.Auth = WKNW_AUTH_WPA2PSK;
    c.Latch.Encryption = WKNW_ENC_CCMP;
    c.Latch.PrivacyFilter = 1;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
    while ((r = WkNwCtlNext(&c)) != NULL) {
        if (r->Oid == WKNW_OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM) CHECK(rd32(r->Data + 12) == 7);
        if (r->Oid == WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM) CHECK(rd32(r->Data + 12) == 4);
        if (r->Oid == WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM) CHECK(rd32(r->Data + 4) == 3);
        if (r->Oid == WKNW_OID_DOT11_EXCLUDE_UNENCRYPTED) CHECK(r->Data[0] == 1);
        if (r->Oid == WKNW_OID_DOT11_PRIVACY_EXEMPTION_LIST) CHECK(rd32(r->Data + 4) == 1 && r->Data[12] == 0x88);
        WkNwCtlDone(&c, WKNW_SUCCESS);
    }
    /* failed: INIT or, as the MT7612U's image did, still OP: a reset
     * settles either, no disconnect */
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 1);
    CHECK(c.State == WKNW_BRINGUP && !c.ConnectOpen && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST);
    CHECK(!queued(&c, WKNW_OID_DOT11_DISCONNECT_REQUEST, NULL));
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT && WkNwCtlIndication(&c) == 0);
    drain(&c, o, 40, 0, 0);
    CHECK(c.State == WKNW_IDLE && !c.ImageOp);
}

/* The security policy a profile needs is required: a refused set aborts the
 * attempt before the connect request, and an association that did not take
 * the policy asked for is left (record 0115, section 3.4). */
static void testCtlPolicy(void)
{
    static const WKNW_U32 required[6] = {
        WKNW_OID_DOT11_RESET_REQUEST, WKNW_OID_DOT11_DESIRED_SSID_LIST, WKNW_OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM,
        WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM, WKNW_OID_DOT11_EXCLUDE_UNENCRYPTED,
        WKNW_OID_DOT11_PRIVACY_EXEMPTION_LIST
    };
    WKNW_CTL c;
    WKNW_U32 o[40];
    WKNW_U8 b[88];
    unsigned i, j, n;
    /* from INIT (no reset leads; a refused leading reset is the OP case,
     * testCtlReconnect) */
    for (i = 1; i < 6; i++) {
        upIdle(&c);
        c.Latch.Auth = WKNW_AUTH_WPA2PSK;
        c.Latch.Encryption = WKNW_ENC_CCMP;
        c.Latch.PrivacyFilter = 1;
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
        n = drain(&c, o, 40, required[i], WKNW_FAILURE);
        for (j = 0; j < n && j < 40; j++) CHECK(o[j] != WKNW_OID_DOT11_CONNECT_REQUEST);
        CHECK(o[n - 1] == required[i]);
        CHECK(c.State == WKNW_IDLE && !c.ConnectIssued && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
        CHECK(peek(&c) == NULL);
    }
    /* a best-effort set (hidden networks) refused: the connect still goes */
    upIdle(&c);
    c.Latch.Auth = WKNW_AUTH_WPA2PSK;
    c.Latch.Encryption = WKNW_ENC_CCMP;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
    n = drain(&c, o, 40, WKNW_OID_DOT11_HIDDEN_NETWORK_ENABLED, WKNW_FAILURE);
    CHECK(n >= 9 && o[n - 1] == WKNW_OID_DOT11_CONNECT_REQUEST && c.State == WKNW_CONNECTING);
    /* open first, then WPA2 on the same adapter: the open association does
     * not satisfy the WPA2 connect */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid4, 4, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
    c.Latch.Auth = WKNW_AUTH_WPA2PSK;
    c.Latch.Encryption = WKNW_ENC_CCMP;
    c.Latch.PrivacyFilter = 1;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    n = drain(&c, o, 40, 0, 0);
    CHECK(o[n - 1] == WKNW_OID_DOT11_CONNECT_REQUEST && c.State == WKNW_CONNECTING && !c.AssocKnown);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);   /* the open association's report is gone */
    CHECK(c.State == WKNW_LEAVING && WkNwCtlIndication(&c) == 0);
    drain(&c, o, 40, 0, 0);
    /* an association with open authentication or no cipher under WPA2: left */
    for (i = 0; i < 2; i++) {
        upIdle(&c);
        c.Latch.Auth = WKNW_AUTH_WPA2PSK;
        c.Latch.Encryption = WKNW_ENC_CCMP;
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
        drain(&c, o, 40, 0, 0);
        memset(b, 0, sizeof b);
        b[0] = 0x80; b[1] = 1;
        memcpy(b + 4, Bssid, 6);
        wr32(b + 52, i ? WKNW_DOT11_AUTH_RSNA_PSK : WKNW_DOT11_AUTH_OPEN);
        wr32(b + 56, i ? WKNW_DOT11_CIPHER_NONE : WKNW_DOT11_CIPHER_CCMP);
        wr32(b + 60, WKNW_DOT11_CIPHER_CCMP);
        WkNwCtlStatus(&c, WKNW_STATUS_ASSOCIATION_COMPLETION, b, sizeof b);
        status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
        CHECK(c.State == WKNW_LEAVING && !c.Associated && WkNwCtlIndication(&c) == 0);
    }
    /* Mixed ciphers under the attempted WPA2-PSK policy. Latch edits apply
     * to the next attempt, including when the image roams on this one. */
    upIdle(&c);
    c.Latch.Auth = WKNW_AUTH_WPA2PSK;
    c.Latch.Encryption = WKNW_ENC_CCMP;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
    drain(&c, o, 40, 0, 0);
    c.Latch.Auth = WKNW_AUTH_WPAPSK;
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1;
    memcpy(b + 4, Bssid, 6);
    wr32(b + 52, WKNW_DOT11_AUTH_RSNA_PSK);
    wr32(b + 56, WKNW_DOT11_CIPHER_CCMP);
    wr32(b + 60, WKNW_DOT11_CIPHER_TKIP);
    WkNwCtlStatus(&c, WKNW_STATUS_ASSOCIATION_COMPLETION, b, sizeof b);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && c.Associated && WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
    CHECK(memcmp(c.Bssid, Bssid, 6) == 0);
    status(&c, WKNW_STATUS_ROAMING_START, 0);
    memcpy(b + 4, Own, 6);
    WkNwCtlStatus(&c, WKNW_STATUS_ASSOCIATION_COMPLETION, b, sizeof b);
    CHECK(memcmp(c.Bssid, Bssid, 6) == 0);
    status(&c, WKNW_STATUS_ROAMING_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && WkNwCtlIndication(&c) == WKNW_IND_RECONNECT);
    CHECK(memcmp(c.Bssid, Own, 6) == 0);

    /* WPA-PSK and enterprise RSNA cannot select this group. A WPA2-PSK
     * attempt still requires its own authentication and CCMP unicast. */
    for (i = 0; i < 5; i++) {
        upIdle(&c);
        c.Latch.Auth = i == 0 ? WKNW_AUTH_WPAPSK : i == 1 ? WKNW_AUTH_WPA2 : WKNW_AUTH_WPA2PSK;
        c.Latch.Encryption = WKNW_ENC_CCMP;
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid5, 7, 1);
        drain(&c, o, 40, 0, 0);
        WkNwAuthAlgorithms(c.Latch.Auth, o);
        wr32(b + 52, i == 2 ? WKNW_DOT11_AUTH_RSNA : o[0]);
        wr32(b + 56, i == 3 ? WKNW_DOT11_CIPHER_TKIP : WKNW_DOT11_CIPHER_CCMP);
        wr32(b + 60, i == 4 ? WKNW_DOT11_CIPHER_WEP : WKNW_DOT11_CIPHER_TKIP);
        WkNwCtlStatus(&c, WKNW_STATUS_ASSOCIATION_COMPLETION, b, sizeof b);
        status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
        CHECK(c.State == WKNW_LEAVING && !c.Associated && WkNwCtlIndication(&c) == 0);
    }
    /* a completion too short for the algorithms: not known, left */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid4, 4, 1);
    drain(&c, o, 40, 0, 0);
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1;
    memcpy(b + 4, Bssid, 6);
    WkNwCtlStatus(&c, WKNW_STATUS_ASSOCIATION_COMPLETION, b, 63);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_LEAVING);
    /* an SSID set while a required request of the first sequence is out:
     * its refusal belongs to the sequence given up and does not stop the
     * new one */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    CHECK(WkNwCtlNext(&c)->Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    WkNwCtlDone(&c, WKNW_FAILURE);
    CHECK(c.State == WKNW_CONNECTING && WkNwCtlIndication(&c) == 0);
    n = drain(&c, o, 40, 0, 0);
    CHECK(o[n - 1] == WKNW_OID_DOT11_CONNECT_REQUEST && c.State == WKNW_CONNECTING);
    /* an association is held to the policy its connect was built from, not
     * to latches set afterwards */
    assocDone(&c, Bssid);
    c.Latch.Auth = WKNW_AUTH_WPA2PSK;
    c.Latch.Encryption = WKNW_ENC_CCMP;
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED);
    /* a scan confirm needs a whole NDIS_STATUS of success: no buffer, a
     * short one or a failure leaves the cache stale */
    {
        WKNW_U8 st[4] = { 0, 0, 0, 0 };
        c.BssFresh = 0;
        WkNwCtlStatus(&c, WKNW_STATUS_SCAN_CONFIRM, NULL, 4);
        CHECK(!c.BssFresh);
        WkNwCtlStatus(&c, WKNW_STATUS_SCAN_CONFIRM, st, 3);
        CHECK(!c.BssFresh);
        wr32(st, WKNW_FAILURE);
        WkNwCtlStatus(&c, WKNW_STATUS_SCAN_CONFIRM, st, 4);
        CHECK(!c.BssFresh);
        wr32(st, WKNW_SUCCESS);
        WkNwCtlStatus(&c, WKNW_STATUS_SCAN_CONFIRM, st, 4);
        CHECK(c.BssFresh);
    }
    /* WEP: the generic WEP algorithm or either length is accepted */
    upIdle(&c);
    c.Latch.Encryption = WKNW_ENC_WEP;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid7, 3, 1);
    drain(&c, o, 40, 0, 0);
    wr32(b + 52, WKNW_DOT11_AUTH_OPEN);
    wr32(b + 56, WKNW_DOT11_CIPHER_WEP104);
    wr32(b + 60, WKNW_DOT11_CIPHER_WEP);
    WkNwCtlStatus(&c, WKNW_STATUS_ASSOCIATION_COMPLETION, b, sizeof b);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED);
}

static void testCtlReconnect(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    unsigned n, i;
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    WkNwCtlIndication(&c);
    /* a new SSID while connected: the new sequence, whose reset takes the
     * image out of OP (no disconnect request, as Windows 7) */
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    CHECK(c.State == WKNW_CONNECTING && !c.ConnectIssued && !c.Associated);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 11 && o[0] == WKNW_OID_DOT11_RESET_REQUEST && o[10] == WKNW_OID_DOT11_CONNECT_REQUEST);
    CHECK(c.State == WKNW_CONNECTING && memcmp(c.Latch.Ssid, fixtureSsid6, 3) == 0);
    /* a new SSID before the connect request went: rebuilt in place */
    upIdle(&c);
    c.ImageOp = 1;                                      /* a reset leads */
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    WkNwCtlNext(&c);                                    /* the sequence's reset is out */
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);   /* it serves the new sequence */
    CHECK(c.Count == 11 && c.Queue[c.Head].Required);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 11 && o[0] == WKNW_OID_DOT11_RESET_REQUEST && o[1] == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    CHECK(o[10] == WKNW_OID_DOT11_CONNECT_REQUEST && c.State == WKNW_CONNECTING);
    /* the SSID list out instead, after the reset: the image in INIT, the
     * new sequence needs none */
    upIdle(&c);
    c.ImageOp = 1;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    WkNwCtlNext(&c);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    WkNwCtlNext(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 11 && o[0] == WKNW_OID_DOT11_DESIRED_SSID_LIST && o[1] == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    /* the connect request out instead, then given up for a newer SSID: the
     * new sequence's reset waits behind it, and the old completion and its
     * statuses are not the new attempt's */
    for (i = 0; i < 4; i++) {
        const WKNW_REQ *r;
        upIdle(&c);
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
        while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_CONNECT_REQUEST)
            WkNwCtlDone(&c, WKNW_SUCCESS);
        CHECK(r != NULL && c.ConnectIssued && c.ImageOp);
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
        CHECK(c.State == WKNW_CONNECTING && !c.ConnectIssued && c.Count == 12);
        CHECK(c.Queue[(c.Head + 1) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_RESET_REQUEST);
        /* 0, 2: the old connect taken (the image in OP); 1, 3: refused (INIT) */
        WkNwCtlDone(&c, (i & 1) ? WKNW_FAILURE : WKNW_SUCCESS);
        CHECK(c.State == WKNW_CONNECTING && c.Count == 11 && c.ImageOp == !(i & 1));
        assocDone(&c, Bssid);
        status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
        CHECK(c.State == WKNW_CONNECTING && !c.Associated);
        while (WkNwCtlIndication(&c)) CHECK(c.State == WKNW_CONNECTING);
        if (i < 2) {
            /* a disassociate before the new reset went: from OP a disconnect
             * request, from INIT nothing */
            WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid2, 4, 0);
            if (i == 0) {
                CHECK(c.State == WKNW_LEAVING && c.Count == 1 && peek(&c)->Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
                n = drain(&c, o, 40, 0, 0);
                CHECK(n == 1 && c.State == WKNW_IDLE && !c.ImageOp && !c.ConnectPending);
            } else {
                CHECK(c.State == WKNW_IDLE && peek(&c) == NULL);
            }
        } else if (i == 2) {
            /* the new reset out: it settles OP itself */
            WkNwCtlNext(&c);
            WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid2, 4, 0);
            CHECK(c.State == WKNW_IDLE && c.Count == 1 && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST);
            n = drain(&c, o, 40, 0, 0);
            CHECK(n == 1 && c.State == WKNW_IDLE && !c.ImageOp);
        } else {
            /* the new reset refused with the image in INIT: no connect, nothing more */
            n = drain(&c, o, 40, WKNW_OID_DOT11_RESET_REQUEST, WKNW_FAILURE);
            CHECK(n == 1 && c.State == WKNW_IDLE && peek(&c) == NULL);
        }
    }
    /* the new reset refused with the old connect taken: left by a disconnect */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    {
        const WKNW_REQ *r;
        while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_CONNECT_REQUEST)
            WkNwCtlDone(&c, WKNW_SUCCESS);
    }
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    WkNwCtlNext(&c);
    WkNwCtlDone(&c, WKNW_FAILURE);                      /* the new reset refused */
    /* that attempt's operation is still open: a reset again, not a disconnect */
    CHECK(c.State == WKNW_BRINGUP && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 9 && c.State == WKNW_IDLE && !c.ImageOp && peek(&c) == NULL);
    /* the disassociate's settling reset out and refused: still OP, left by a
     * disconnect */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    {
        const WKNW_REQ *r;
        while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_CONNECT_REQUEST)
            WkNwCtlDone(&c, WKNW_SUCCESS);
    }
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    WkNwCtlNext(&c);                                    /* the new reset out */
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid2, 4, 0);
    CHECK(c.State == WKNW_IDLE && c.ImageOp);
    WkNwCtlDone(&c, WKNW_FAILURE);
    CHECK(c.State == WKNW_BRINGUP && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 9 && c.State == WKNW_IDLE && !c.ImageOp && peek(&c) == NULL);
    /* a disassociate with this attempt's connect request still out, which
     * the image then refuses: still INIT, the disconnect behind it dropped */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    {
        const WKNW_REQ *r;
        while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_CONNECT_REQUEST)
            WkNwCtlDone(&c, WKNW_SUCCESS);
    }
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid2, 4, 0);
    /* the connection operation may be open: a reset, not a disconnect the
     * image would refuse, follows it */
    CHECK(c.State == WKNW_BRINGUP && c.ResetOwed && c.Count == 10 && !c.ConnectOpen);
    WkNwCtlDone(&c, WKNW_FAILURE);
    drain(&c, o, 40, 0, 0);
    CHECK(c.State == WKNW_IDLE && !c.ImageOp && peek(&c) == NULL && !c.ResetOwed);
    /* the same after a newer SSID gave that attempt up */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    {
        const WKNW_REQ *r;
        while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_CONNECT_REQUEST)
            WkNwCtlDone(&c, WKNW_SUCCESS);
    }
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid2, 4, 0);
    CHECK(c.State == WKNW_BRINGUP && c.ResetOwed && c.Count == 10);
    WkNwCtlDone(&c, WKNW_FAILURE);
    drain(&c, o, 40, 0, 0);
    CHECK(c.State == WKNW_IDLE && !c.ImageOp && peek(&c) == NULL && !c.ConnectPending);
    /* a network not in the list (a random SSID): connected to nothing; while
     * connected, the association is left */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid2, 4, 0);
    CHECK(c.State == WKNW_IDLE && peek(&c) == NULL && !c.Latch.SsidSet && c.Latch.SsidLength == 4);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    while (WkNwCtlIndication(&c)) {}
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid2, 4, 0);
    CHECK(c.State == WKNW_LEAVING && peek(&c)->Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 1 && c.State == WKNW_IDLE && !c.ConnectPending);
    /* an SSID during bring-up waits for INIT */
    WkNwCtlInit(&c, Own);
    WkNwCtlBringUp(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 10 + 10 && o[10] == WKNW_OID_DOT11_DESIRED_SSID_LIST && o[19] == WKNW_OID_DOT11_CONNECT_REQUEST &&
        c.State == WKNW_CONNECTING);
    /* the connect request refused in INIT */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, WKNW_OID_DOT11_CONNECT_REQUEST, WKNW_FAILURE);
    CHECK(c.State == WKNW_IDLE && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    /* disassociate before the connect request went: dropped, no disconnect request */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    WkNwCtlDisassociate(&c);
    CHECK(c.State == WKNW_IDLE && peek(&c) == NULL);
}

static void testCtlWepAndReset(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    WKNW_U8 key[40];
    unsigned n;
    upIdle(&c);
    memset(key, 0x5A, sizeof key);
    CHECK(WkNwCtlWep(&c, 1, 1, key, 35) == 1);
    CHECK(WkNwCtlWep(&c, 4, 0, key, 35) == 0);
    c.Latch.Encryption = WKNW_ENC_WEP;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid7, 3, 1);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 12 && o[9] == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY && o[10] == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID);
    CHECK(o[11] == WKNW_OID_DOT11_CONNECT_REQUEST);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(WkNwCtlWep(&c, 2, 0, key, 35) == 0);           /* in OP: the caller passes it */
    WkNwCtlIndication(&c);
    WkNwCtlReloadDefaults(&c);
    CHECK(c.State == WKNW_BRINGUP && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    CHECK(peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST && peek(&c)->Mandatory);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 9 && c.State == WKNW_IDLE && c.Wep[1].Length == 0 && c.WepTransmit == -1);
    CHECK(c.Latch.Encryption == WKNW_ENC_NONE && c.Latch.SsidLength == 0);
}

static void testCtlRadio(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    unsigned n;
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    WkNwCtlIndication(&c);
    phy(&c, 0, 1);
    phy(&c, 1, 0);                                      /* one of two PHYs off: still up */
    CHECK(c.State == WKNW_CONNECTED);
    phy(&c, 0, 0);
    CHECK(c.State == WKNW_DOWN && WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
    CHECK(WkNwCtlScan(&c) == 0);
    phy(&c, 0, 1);                                      /* back on: the image was in OP */
    CHECK(c.State == WKNW_LEAVING);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 11 && o[0] == WKNW_OID_DOT11_DISCONNECT_REQUEST && o[10] == WKNW_OID_DOT11_CONNECT_REQUEST);
    /* radio off and on while idle: the defaults again */
    upIdle(&c);
    phy(&c, 0, 0);
    CHECK(c.State == WKNW_DOWN);
    phy(&c, 0, 1);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 8 && c.State == WKNW_IDLE);
    /* a short status buffer changes nothing */
    memset(o, 0, sizeof o);
    WkNwCtlStatus(&c, WKNW_STATUS_PHY_STATE_CHANGED, (const WKNW_U8 *)o, 5);
    CHECK(c.State == WKNW_IDLE);
}

/* The SSID in the image's request is the one given. */
static int ssidIs(const WKNW_REQ *r, const char *ssid)
{
    size_t n = strlen(ssid);
    return r->Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST && rd32(r->Data + 12) == n && memcmp(r->Data + 16, ssid, n) == 0;
}

/* Issue every queued request as drain does, keeping a copy of each. */
static unsigned drainKeep(WKNW_CTL *c, WKNW_REQ *out, unsigned max)
{
    unsigned n = 0;
    const WKNW_REQ *r;
    while ((r = WkNwCtlNext(c)) != NULL && n < max) {
        out[n++] = *r;
        WkNwCtlDone(c, WKNW_SUCCESS);
    }
    return n;
}

/* A radio-off keeps what it flushes from the queue but still owes: a connect
 * sequence not yet sent, and a reset (with its defaults, or the whole
 * bring-up) not yet taken; the radio-on sends them, in order. */
static void testCtlRadioOwed(void)
{
    WKNW_CTL c;
    static WKNW_REQ q[48];
    WKNW_U32 o[40];
    unsigned n;
    /* the SSID set's sequence half sent when the radio goes off */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    WkNwCtlNext(&c);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    WkNwCtlNext(&c);                                    /* out when the radio goes */
    phy(&c, 0, 0);
    CHECK(c.State == WKNW_DOWN && c.ConnectPending && c.Count == 1);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    CHECK(c.State == WKNW_DOWN && !c.Count);
    phy(&c, 0, 1);
    n = drainKeep(&c, q, 48);
    CHECK(n == 8 + 10 && q[0].Oid == WKNW_OID_DOT11_AUTO_CONFIG_ENABLED);
    CHECK(ssidIs(&q[8], fixtureSsid3));
    CHECK(q[17].Oid == WKNW_OID_DOT11_CONNECT_REQUEST && c.State == WKNW_CONNECTING && !c.ConnectPending);
    /* a refused disconnect's recovery reset queued when the radio goes off:
     * the reset and its defaults still go (a reset settles INIT and OP
     * alike), then DOWN; the radio-on sends the defaults and the newer SSID */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    WkNwCtlLinkLost(&c);                                /* a disconnect owed, then a newer SSID */
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    CHECK(WkNwCtlNext(&c)->Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    WkNwCtlDone(&c, WKNW_FAILURE);
    CHECK(c.State == WKNW_BRINGUP && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST && c.ResetOwed);
    phy(&c, 0, 0);
    CHECK(c.State == WKNW_BRINGUP && c.RadioOffPending && c.Count == 9);
    n = drainKeep(&c, q, 48);
    CHECK(n == 9 && q[0].Oid == WKNW_OID_DOT11_RESET_REQUEST && c.State == WKNW_DOWN && !c.ResetOwed);
    CHECK(c.ConnectPending && !c.RadioOffPending);
    phy(&c, 0, 1);
    n = drainKeep(&c, q, 48);
    CHECK(n == 8 + 10 && q[0].Oid == WKNW_OID_DOT11_AUTO_CONFIG_ENABLED);
    CHECK(ssidIs(&q[8], fixtureSsid6));
    CHECK(q[17].Oid == WKNW_OID_DOT11_CONNECT_REQUEST && c.State == WKNW_CONNECTING);
    /* the reset out at the image, the radio off and on again before it
     * completes: nothing changes, the connect follows the defaults */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    WkNwCtlLinkLost(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    WkNwCtlNext(&c);
    WkNwCtlDone(&c, WKNW_FAILURE);
    CHECK(WkNwCtlNext(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST);
    phy(&c, 0, 0);
    phy(&c, 0, 1);
    CHECK(c.State == WKNW_BRINGUP && !c.RadioOffPending && c.Count == 9);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 9 + 10 && o[0] == WKNW_OID_DOT11_RESET_REQUEST && o[9] == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    CHECK(o[18] == WKNW_OID_DOT11_CONNECT_REQUEST);
    CHECK(c.State == WKNW_CONNECTING && !c.ResetOwed);
    /* a radio-off inside the adapter's bring-up, after the operation mode:
     * the bring-up still runs, its mandatory requests still decide the
     * initialize, and the controller is DOWN from INIT once it is done */
    WkNwCtlInit(&c, Own);
    WkNwCtlBringUp(&c);
    WkNwCtlNext(&c);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    phy(&c, 0, 0);
    CHECK(c.State == WKNW_BRINGUP && c.RadioOffPending);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 9 && o[0] == WKNW_OID_DOT11_RESET_REQUEST && c.State == WKNW_DOWN && !c.InitFailed);
    phy(&c, 0, 1);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 8 && c.State == WKNW_IDLE);
    WkNwCtlInit(&c, Own);
    WkNwCtlBringUp(&c);
    WkNwCtlNext(&c);
    phy(&c, 0, 0);                                      /* the operation mode still out */
    WkNwCtlDone(&c, WKNW_SUCCESS);
    n = drain(&c, o, 40, WKNW_OID_DOT11_RESET_REQUEST, WKNW_FAILURE);
    CHECK(n == 1 && c.State == WKNW_DOWN && c.InitFailed);
    /* a wildcard SSID (length 0) set is connected again after a radio-off in OP */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)"", 0, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED);
    phy(&c, 0, 0);
    phy(&c, 0, 1);
    n = drainKeep(&c, q, 48);
    CHECK(n == 1 + 10 && q[0].Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST && ssidIs(&q[1], ""));
    CHECK(c.State == WKNW_CONNECTING);
    /* after a disassociate, no connect at the radio-on */
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    WkNwCtlDisassociate(&c);
    drain(&c, o, 40, 0, 0);
    CHECK(c.State == WKNW_IDLE);
    phy(&c, 0, 0);
    phy(&c, 0, 1);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 8 && c.State == WKNW_IDLE);
    /* a late association and connection completion of the earlier attempt,
     * while the new attempt's policy is still queued: not this attempt's */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    WkNwCtlNext(&c);
    WkNwCtlDone(&c, WKNW_SUCCESS);                      /* the new sequence's reset */
    CHECK(c.State == WKNW_CONNECTING && !c.ConnectIssued && WkNwCtlNext(&c) != NULL);
    assocDone(&c, Peer);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTING && !c.Associated && !c.AssocKnown && memcmp(c.Bssid, Bssid, 6) == 0);
    /* 40 PHYs advertised, every one off but PHY 32: the radio is on; PHY 32
     * off too, down */
    {
        WKNW_U32 seen[2] = { 0xFFFFFFFFu, 0xFFu }, off[2] = { 0xFFFFFFFFu, 0xFEu };
        upIdle(&c);
        WkNwCtlPhys(&c, seen, off);
        phy(&c, 5, 0);
        CHECK(c.State == WKNW_IDLE);
        phy(&c, 32, 0);
        CHECK(c.State == WKNW_DOWN);
        phy(&c, 39, 1);
        n = drain(&c, o, 40, 0, 0);
        CHECK(n == 8 && c.State == WKNW_IDLE);
        phy(&c, 64, 0);                                 /* beyond PHY 63: ignored */
        CHECK(c.State == WKNW_IDLE);
    }
    /* defaults reloaded while the radio is off: a reset at the radio-on */
    upIdle(&c);
    phy(&c, 0, 0);
    WkNwCtlReloadDefaults(&c);
    phy(&c, 0, 1);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 9 && o[0] == WKNW_OID_DOT11_RESET_REQUEST && c.State == WKNW_IDLE);
}

/* A disconnect always gets its slot: scans not yet sent are dropped for it
 * (the issued one stays), and a queue full of anything else is flushed. */
static void testCtlLeaveFull(void)
{
    WKNW_CTL c;
    WKNW_U32 o[48];
    unsigned n, i;
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 48, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    while (WkNwCtlIndication(&c)) {}
    for (i = 0; i < WKNW_QUEUE; i++) CHECK(WkNwCtlScan(&c) == 1);
    CHECK(WkNwCtlScan(&c) == 0 && c.Count == WKNW_QUEUE);
    CHECK(WkNwCtlNext(&c)->Oid == WKNW_OID_DOT11_SCAN_REQUEST);
    WkNwCtlLinkLost(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    CHECK(c.State == WKNW_LEAVING && c.Count == 2 && c.ScanDropped);
    CHECK(c.Queue[(c.Head + 1) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 2 + 10 && o[0] == WKNW_OID_DOT11_SCAN_REQUEST && o[1] == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    CHECK(o[11] == WKNW_OID_DOT11_CONNECT_REQUEST && c.State == WKNW_CONNECTING);
    /* an SSID set with the queue full of scans: the new sequence after the issued one */
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    for (i = 0; i < WKNW_QUEUE; i++) CHECK(WkNwCtlScan(&c) == 1);
    CHECK(WkNwCtlNext(&c)->Oid == WKNW_OID_DOT11_SCAN_REQUEST);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    CHECK(c.State == WKNW_CONNECTING && c.Count == 1 + 11 && c.ScanDropped);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 1 + 11 && o[1] == WKNW_OID_DOT11_RESET_REQUEST && o[11] == WKNW_OID_DOT11_CONNECT_REQUEST);
    /* scans among other requests: only the unsent scans go, the rest keeps
     * its order, the disconnect after them */
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    for (i = 0; i < 6; i++) {
        WKNW_REQ *r = &c.Queue[(c.Head + i) % WKNW_QUEUE];
        memset(r, 0, sizeof *r);
        r->Oid = i % 2 ? WKNW_OID_DOT11_SCAN_REQUEST : WKNW_OID_DOT11_POWER_MGMT_REQUEST;
        r->Type = WKNW_REQ_SET;
        r->Length = 4;
        r->Data[0] = (WKNW_U8)i;
    }
    c.Count = 6;
    c.ScanDropped = 0;
    CHECK(WkNwCtlNext(&c)->Data[0] == 0);
    WkNwCtlDisassociate(&c);
    CHECK(c.Count == 4 && c.ScanDropped);
    for (i = 0; i < 3; i++) {
        const WKNW_REQ *r = &c.Queue[(c.Head + i) % WKNW_QUEUE];
        CHECK(r->Oid == WKNW_OID_DOT11_POWER_MGMT_REQUEST && r->Data[0] == 2 * i);
    }
    CHECK(c.Queue[(c.Head + 3) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 4 && c.State == WKNW_IDLE);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    drain(&c, o, 48, 0, 0);
    /* a queue full of requests that are not scans: flushed for the disconnect */
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    for (i = 0; i < WKNW_QUEUE; i++) {
        WKNW_REQ *r = &c.Queue[(c.Head + i) % WKNW_QUEUE];
        memset(r, 0, sizeof *r);
        r->Oid = WKNW_OID_DOT11_POWER_MGMT_REQUEST;
        r->Type = WKNW_REQ_SET;
    }
    c.Count = WKNW_QUEUE;
    WkNwCtlDisassociate(&c);
    CHECK(c.State == WKNW_LEAVING && c.Count == 1 && peek(&c)->Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 1 && c.State == WKNW_IDLE);
}

static void testCtlBusyQueue(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    const WKNW_REQ *r;
    unsigned n;
    upIdle(&c);
    /* an issued request survives a flush: the completion lands on it */
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    r = WkNwCtlNext(&c);
    CHECK(r->Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    WkNwCtlDisassociate(&c);
    CHECK(c.Count == 1 && c.State == WKNW_IDLE);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    CHECK(c.Count == 0 && c.State == WKNW_IDLE);
    n = drain(&c, o, 40, 0, 0);
    CHECK(n == 0);
}

static void testCtlReviewCases(void)
{
    WKNW_CTL c;
    WKNW_U32 o[48];
    WKNW_U8 key[40];
    unsigned n;
    /* a reload with a connect queued but not sent: the reset runs first, no stale connect */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    WkNwCtlReloadDefaults(&c);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 9 && o[0] == WKNW_OID_DOT11_RESET_REQUEST && c.State == WKNW_IDLE);
    /* a failed reset in a reload takes the adapter down */
    upIdle(&c);
    WkNwCtlReloadDefaults(&c);
    drain(&c, o, 48, WKNW_OID_DOT11_RESET_REQUEST, WKNW_FAILURE);
    CHECK(c.State == WKNW_DOWN);
    /* a failed disconnect: a reset settles the image, then the pending connect */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 48, 0, 0);
    assocDone(&c, Bssid);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    WkNwCtlLinkLost(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    n = drain(&c, o, 48, WKNW_OID_DOT11_DISCONNECT_REQUEST, WKNW_FAILURE);
    CHECK(n == 1 + 9 + 10 && o[1] == WKNW_OID_DOT11_RESET_REQUEST && o[10] == WKNW_OID_DOT11_DESIRED_SSID_LIST &&
        o[19] == WKNW_OID_DOT11_CONNECT_REQUEST);
    CHECK(c.State == WKNW_CONNECTING);
    /* a WEP key while the connect is queued: rebuilt with it */
    upIdle(&c);
    c.Latch.Encryption = WKNW_ENC_WEP;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid7, 3, 1);
    memset(key, 1, sizeof key);
    CHECK(WkNwCtlWep(&c, 0, 1, key, 27) == 1);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 12 && o[9] == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY && o[11] == WKNW_OID_DOT11_CONNECT_REQUEST);
    /* a transmit key latched after an earlier one was asked of the image:
     * the newest wins, the rebuilt connect sends its id */
    upIdle(&c);
    c.Latch.Encryption = WKNW_ENC_WEP;
    CHECK(WkNwCtlWep(&c, 2, 0, key, 27) == 1);
    c.WepTransmitAsked = 2;                             /* asked through the image, not yet taken */
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid7, 3, 1);
    CHECK(WkNwCtlWep(&c, 3, 1, key, 27) == 1);
    CHECK(c.WepTransmitAsked == -1 && c.WepTransmit == 3);
    {
        const WKNW_REQ *r;
        int id = -1;
        while ((r = WkNwCtlNext(&c)) != NULL) {
            if (r->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID) id = (int)rd32(r->Data);
            WkNwCtlDone(&c, WKNW_SUCCESS);
        }
        CHECK(id == 3 && c.WepTransmit == 3);
    }
    /* one request out at a time */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    CHECK(WkNwCtlNext(&c) != NULL && WkNwCtlNext(&c) == NULL);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    CHECK(WkNwCtlNext(&c) != NULL);
    /* radio off before the connect request went: on again, the image is in INIT */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    phy(&c, 0, 0);
    CHECK(c.State == WKNW_DOWN && c.Before == WKNW_IDLE);
    phy(&c, 0, 1);
    CHECK(c.State == WKNW_BRINGUP);
    /* a reload while the radio is off clears the latches at once */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 48, 0, 0);
    phy(&c, 0, 0);
    WkNwCtlReloadDefaults(&c);
    CHECK(c.State == WKNW_DOWN && c.Latch.SsidLength == 0);
    /* no room for a whole connect: it waits */
    upIdle(&c);
    c.Count = WKNW_QUEUE - 3;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    CHECK(c.State == WKNW_IDLE && c.ConnectPending && c.Count == WKNW_QUEUE - 3);
    n = drain(&c, o, 48, 0, 0);                         /* once there is room, it goes */
    CHECK(n == WKNW_QUEUE - 3 + 10 && c.State == WKNW_CONNECTING && !c.ConnectPending);
    /* a BSSID set: its list before the connect, required; after it is
     * cleared, the wildcard, since no reset restores the default list */
    upIdle(&c);
    memcpy(c.Latch.Bssid, Bssid, 6);
    c.Latch.BssidSet = 1;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 11 && o[9] == WKNW_OID_DOT11_DESIRED_BSSID_LIST && o[10] == WKNW_OID_DOT11_CONNECT_REQUEST);
    CHECK(c.BssidSent);
    assocDone(&c, Own);                                 /* another AP: the policy not held */
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_LEAVING);
    drain(&c, o, 48, 0, 0);                             /* left by a disconnect: no reset */
    CHECK(c.State == WKNW_IDLE && !c.Count);
    c.Latch.BssidSet = 0;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 11 && o[9] == WKNW_OID_DOT11_DESIRED_BSSID_LIST && o[10] == WKNW_OID_DOT11_CONNECT_REQUEST && !c.BssidSent);
    /* a refused specific list counts as taken */
    WkNwCtlDisassociate(&c);
    drain(&c, o, 48, 0, 0);
    c.Latch.BssidSet = 1;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 48, WKNW_OID_DOT11_DESIRED_BSSID_LIST, WKNW_FAILURE);
    CHECK(c.BssidSent && c.State == WKNW_IDLE);         /* required: no connect */
    /* the wildcard after it, refused: no connect either, still owed */
    c.Latch.BssidSet = 0;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 48, WKNW_OID_DOT11_DESIRED_BSSID_LIST, WKNW_FAILURE);
    CHECK(c.BssidSent && c.State == WKNW_IDLE);
    /* the AP named by the BSSID set only: another one's association fails */
    {
        static const WKNW_U8 other[6] = { 2, 0, 0, 0, 0, 9 };
        upIdle(&c);
        memcpy(c.Latch.Bssid, Bssid, 6);
        c.Latch.BssidSet = 1;
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
        drain(&c, o, 48, 0, 0);
        assocDone(&c, other);
        status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
        CHECK(c.State == WKNW_LEAVING && !c.Associated);
        drain(&c, o, 48, 0, 0);
        assocDone(&c, Bssid);
        c.Latch.BssidSet = 1;
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
        drain(&c, o, 48, 0, 0);
        assocDone(&c, Bssid);
        status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
        CHECK(c.State == WKNW_CONNECTED);
    }
    /* the radio off with a given-up attempt's connect taken and the new
     * sequence's reset queued: on again, the image is left as from OP */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    {
        const WKNW_REQ *r;
        while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_CONNECT_REQUEST)
            WkNwCtlDone(&c, WKNW_SUCCESS);
    }
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    WkNwCtlDone(&c, WKNW_SUCCESS);
    phy(&c, 0, 0);
    CHECK(c.State == WKNW_DOWN && c.Before == WKNW_CONNECTING && c.ConnectPending);
    phy(&c, 0, 1);
    /* that attempt's operation is still open: a reset, not a disconnect */
    CHECK(c.State == WKNW_BRINGUP && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST);
    n = drain(&c, o, 48, 0, 0);
    CHECK(n == 9 + 10 && o[9] == WKNW_OID_DOT11_DESIRED_SSID_LIST && o[18] == WKNW_OID_DOT11_CONNECT_REQUEST);
    CHECK(c.State == WKNW_CONNECTING && memcmp(c.Latch.Ssid, fixtureSsid6, 3) == 0);
}

/* A superseded sequence's list set still out counts as sent; the attempt
 * keeps its BSSID; the radio-on waits for a request still out. */
static unsigned queued(const WKNW_CTL *c, WKNW_U32 oid, const WKNW_REQ **found)
{
    unsigned i, n = 0;
    for (i = 0; i < c->Count; i++) {
        const WKNW_REQ *r = &c->Queue[(c->Head + i) % WKNW_QUEUE];
        if (r->Oid == oid) { n++; if (found) *found = r; }
    }
    return n;
}

static void testCtlSuperseded(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    const WKNW_REQ *r, *f = NULL;
    static const WKNW_U8 other[6] = { 0x02, 0x49, 0x65, 0x00, 0x00, 0x02 };
    /* an open profile's multicast list out when a WPA2 SSID supersedes it:
     * AES's own list follows in the new sequence */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM)
        WkNwCtlDone(&c, WKNW_SUCCESS);
    CHECK(r && c.HeadIssued && !c.MulticastSent);
    c.Latch.Auth = WKNW_AUTH_WPA2PSK;
    c.Latch.Encryption = WKNW_ENC_CCMP;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
    CHECK(queued(&c, WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM, &f) == 2 && f &&
        rd32(f->Data + 4) == 3 && rd32(f->Data + 12) == WKNW_DOT11_CIPHER_CCMP &&
        rd32(f->Data + 16) == WKNW_DOT11_CIPHER_TKIP);
    drain(&c, o, 40, 0, 0);
    /* a specific BSSID list out when a sequence without one supersedes it:
     * the wildcard follows */
    upIdle(&c);
    c.Latch.BssidSet = 1;
    memcpy(c.Latch.Bssid, other, 6);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    while ((r = WkNwCtlNext(&c)) != NULL && r->Oid != WKNW_OID_DOT11_DESIRED_BSSID_LIST)
        WkNwCtlDone(&c, WKNW_SUCCESS);
    CHECK(r && c.HeadIssued && !c.BssidSent);
    c.Latch.BssidSet = 0;
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    f = NULL;
    CHECK(queued(&c, WKNW_OID_DOT11_DESIRED_BSSID_LIST, &f) == 2 && f && f->Data[12] == 0xFF && f->Data[17] == 0xFF);
    drain(&c, o, 40, 0, 0);
    /* the attempt keeps its BSSID: a later latch change is the next one's */
    c.Latch.BssidSet = 1;
    memcpy(c.Latch.Bssid, Bssid, 6);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    CHECK(c.AttemptBssidSet && !memcmp(c.AttemptBssid, Bssid, 6));
    c.Latch.BssidSet = 0;                               /* a wildcard set latched mid-attempt */
    assocDone(&c, other);
    CHECK(c.State == WKNW_CONNECTING);                  /* another AP: not this attempt's */
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_LEAVING);
    drain(&c, o, 40, 0, 0);
    while (WkNwCtlIndication(&c)) {}
    c.Latch.BssidSet = 1;
    memcpy(c.Latch.Bssid, other, 6);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    memcpy(c.Latch.Bssid, Bssid, 6);                    /* changed after the sequence was built */
    assocDone(&c, other);
    CHECK(c.State == WKNW_CONNECTED && WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED && !c.ConnectOpen && !c.Count);
    /* a roam before the connection's completion closes the operation: a
     * late failed completion does not end the roam's association */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    CHECK(c.State == WKNW_CONNECTED && c.ConnectOpen);
    status(&c, WKNW_STATUS_ROAMING_START, 0);
    CHECK(c.State == WKNW_ROAMING && !c.ConnectOpen);
    assocDone(&c, other);
    status(&c, WKNW_STATUS_ROAMING_COMPLETION, 0);
    CHECK(c.State == WKNW_CONNECTED);
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 1);
    CHECK(c.State == WKNW_CONNECTED && !c.Count);
    /* the operation still open after the early media connect: a
     * disassociate cancels it by a reset; a failed completion withdraws the
     * link with no disconnect; one while the radio is off leaves INIT */
    {
        int k;
        for (k = 0; k < 5; k++) {
            upIdle(&c);
            WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
            drain(&c, o, 40, 0, 0);
            assocDone(&c, Bssid);
            CHECK(c.State == WKNW_CONNECTED && c.ConnectOpen && WkNwCtlIndication(&c) == WKNW_IND_CONNECT);
            if (k == 0) {
                WkNwCtlDisassociate(&c);
                CHECK(c.State == WKNW_BRINGUP && c.ResetOwed && !queued(&c, WKNW_OID_DOT11_DISCONNECT_REQUEST, NULL));
                CHECK(WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
            } else if (k == 1) {
                /* failed: the link withdrawn, the image settled by a reset */
                status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 1);
                CHECK(c.State == WKNW_BRINGUP && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST &&
                    WkNwCtlIndication(&c) == WKNW_IND_DISCONNECT);
            } else if (k == 4) {
                /* the radio off and on before the completion: a reset */
                phy(&c, 0, 0);
                phy(&c, 0, 1);
                CHECK(c.State == WKNW_BRINGUP && c.ConnectPending && !queued(&c, WKNW_OID_DOT11_DISCONNECT_REQUEST, NULL));
            } else if (k == 3) {
                /* the link lost across the image's own reset: the reset,
                 * then the same SSID again */
                WkNwCtlLinkLost(&c);
                CHECK(c.State == WKNW_BRINGUP && c.ConnectPending && !queued(&c, WKNW_OID_DOT11_DISCONNECT_REQUEST, NULL));
                drain(&c, o, 40, 0, 0);
                CHECK(c.State == WKNW_CONNECTING && c.ConnectIssued && !c.ConnectPending);
            } else {
                phy(&c, 0, 0);
                CHECK(c.State == WKNW_DOWN);
                /* failed while off: the image in INIT or still in OP, so a
                 * reset is owed, and the radio-on sends it and the defaults
                 * before the connect again, never a disconnect */
                status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 1);
                CHECK(!c.ConnectOpen && c.ResetOwed);
                phy(&c, 0, 1);
                CHECK(c.State == WKNW_BRINGUP && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST &&
                    c.ConnectPending && !queued(&c, WKNW_OID_DOT11_DISCONNECT_REQUEST, NULL));
                {
                    unsigned m = drain(&c, o, 40, 0, 0), q;
                    for (q = 0; q < m && q < 40; q++) CHECK(o[q] != WKNW_OID_DOT11_DISCONNECT_REQUEST);
                    CHECK(o[0] == WKNW_OID_DOT11_RESET_REQUEST && o[1] == WKNW_OID_DOT11_AUTO_CONFIG_ENABLED);
                    CHECK(c.State == WKNW_CONNECTING && c.ConnectIssued);
                }
            }
            drain(&c, o, 40, 0, 0);
            while (WkNwCtlIndication(&c)) {}
        }
    }
    /* connected at the association, the operation still open: no native
     * scan until CONNECTION_COMPLETION, the cache answering */
    upIdle(&c);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    drain(&c, o, 40, 0, 0);
    assocDone(&c, Bssid);
    CHECK(c.State == WKNW_CONNECTED && c.ConnectOpen);
    CHECK(!WkNwCtlScan(&c) && !queued(&c, WKNW_OID_DOT11_SCAN_REQUEST, NULL));
    status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
    CHECK(!c.ConnectOpen && WkNwCtlScan(&c) && queued(&c, WKNW_OID_DOT11_SCAN_REQUEST, NULL) == 1);
    drain(&c, o, 40, 0, 0);
    while (WkNwCtlIndication(&c)) {}
    /* a connect queued takes the place of a scan not yet sent */
    upIdle(&c);
    CHECK(WkNwCtlScan(&c) && queued(&c, WKNW_OID_DOT11_SCAN_REQUEST, NULL) == 1);
    WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
    CHECK(!queued(&c, WKNW_OID_DOT11_SCAN_REQUEST, NULL) && c.ScanDropped && peek(&c)->Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    drain(&c, o, 40, 0, 0);
    /* the settling reset needs room for its defaults */
    upIdle(&c);
    while (c.Count < WKNW_QUEUE - 8u) WkNwCtlScan(&c);
    c.Count = WKNW_QUEUE - 8u;
    {
        unsigned i;
        for (i = 0; i < c.Count; i++) c.Queue[(c.Head + i) % WKNW_QUEUE].Oid = WKNW_OID_DOT11_EXCLUDE_UNENCRYPTED;
    }
    CHECK(!WkNwCtlSettle(&c) && c.State == WKNW_IDLE);
    c.Count = 0;
    CHECK(WkNwCtlSettle(&c) && c.State == WKNW_BRINGUP && peek(&c)->Oid == WKNW_OID_DOT11_RESET_REQUEST);
}

static void testCtlRadioSettles(void)
{
    WKNW_CTL c;
    WKNW_U32 o[40];
    const WKNW_REQ *r;
    unsigned n;
    int order;
    for (order = 0; order < 4; order++) {
        /* connected, then a new SSID: the sequence's reset goes out, the
         * radio goes off with it out */
        upIdle(&c);
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid3, 3, 1);
        drain(&c, o, 40, 0, 0);
        assocDone(&c, Bssid);
        status(&c, WKNW_STATUS_CONNECTION_COMPLETION, 0);
        while (WkNwCtlIndication(&c)) {}
        WkNwCtlSetSsid(&c, (const WKNW_U8 *)fixtureSsid6, 3, 1);
        r = WkNwCtlNext(&c);
        CHECK(r && r->Oid == WKNW_OID_DOT11_RESET_REQUEST && c.ImageOp);
        phy(&c, 0, 0);
        CHECK(c.State == WKNW_DOWN && c.Count == 1 && c.HeadIssued);
        if (order & 1) {
            /* the reset completes first, then the radio comes on */
            WkNwCtlDone(&c, order & 2 ? WKNW_FAILURE : WKNW_SUCCESS);
            phy(&c, 0, 1);
        } else {
            /* the radio comes on first: nothing until the reset completes */
            phy(&c, 0, 1);
            CHECK(c.State == WKNW_DOWN && c.RadioOnWait && c.Count == 1);
            WkNwCtlDone(&c, order & 2 ? WKNW_FAILURE : WKNW_SUCCESS);
        }
        CHECK(!c.RadioOnWait && c.State != WKNW_DOWN && c.ConnectPending);
        n = drain(&c, o, 40, 0, 0);
        if (order & 2) {
            /* refused: still in OP, so a disconnect leaves it */
            CHECK(o[0] == WKNW_OID_DOT11_DISCONNECT_REQUEST);
        } else {
            /* taken: INIT, the defaults only, no disconnect */
            unsigned k;
            for (k = 0; k < n && k < 40; k++) CHECK(o[k] != WKNW_OID_DOT11_DISCONNECT_REQUEST);
        }
        CHECK(c.State == WKNW_CONNECTING && c.ConnectIssued);
    }
}

int main(void)
{
    WifiFixture(fixtureSsid1, 3, 1);
    WifiFixture(fixtureSsid2, 4, 2);
    WifiFixture(fixtureSsid3, 3, 3);
    WifiFixture(fixtureSsid4, 4, 4);
    WifiFixture(fixtureSsid5, 7, 5);
    WifiFixture(fixtureSsid6, 3, 6);
    WifiFixture(fixtureSsid7, 3, 7);
    testCtlReviewCases();
    testCtlSuperseded();
    testCtlRadioSettles();
    testCtlBringUp();
    testCtlCipherBuffers();
    testCtlConnectOpen();
    testCtlConnectWpa2();
    testCtlPolicy();
    testCtlReconnect();
    testCtlWepAndReset();
    testCtlRadio();
    testCtlBusyQueue();
    testCtlRadioOwed();
    testCtlLeaveFull();
    testAlgorithms();
    testBuilders();
    testKeys();
    testBssList();
    testAssociationInfo();
    testSendIpv4();
    testSend8021H();
    testLengthFrames();
    testSendLimits();
    testIbss();
    testReceiveForms();
    testReceiveDrops();
    testReceiveNonSnap();
    testSendContext();
    if (failures) {
        printf("wkn6wifi_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("wkn6wifi_test: OK\n");
    return 0;
}
#endif
