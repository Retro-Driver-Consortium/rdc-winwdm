/* wkn6wifi.h - the NDIS 5.1 802.11 face of the NDIS 6 layer, its pure
 * part (design record 0115): the 802.3 and 802.11 frame conversion, the
 * OID converters and the connect controller, kept apart from NDIS so that
 * the build host's compiler tests them.
 *
 * Every structure is written and read byte by byte at the offsets Windows
 * Driver Kit 8.1's windot11.h and ndis.h, and WDK 7.1's ntddndis.h, give it
 * on x86 (read for layouts only; record 0115, section 2), so that the same
 * code runs on a 64-bit build host; src/qa/wkn6wifi_test.c holds the x86
 * layout check. Nothing here calls anything; the caller serializes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6WIFI_H
#define WKN6WIFI_H

#include <stddef.h>

typedef unsigned char WKNW_U8;
typedef unsigned short WKNW_U16;
typedef unsigned int WKNW_U32;     /* 32 bits on x86 and on the build host */

#define WKNW_MAC                6u
#define WKNW_ETH_HEADER         14u
#define WKNW_ETH_MTU            1500u
#define WKNW_DOT11_HEADER       24u     /* frame control to sequence control */
#define WKNW_LLC_SNAP           8u
#define WKNW_ETHERTYPE_MIN      0x0600u
#define WKNW_ETHERTYPE_EAPOL    0x888Eu

/* DOT11_ENCAP_ENTRY's encapsulation types (windot11.h). */
#define WKNW_ENCAP_RFC_1042     1u
#define WKNW_ENCAP_802_1H       2u

/* An encapsulation table entry as the face keeps it: an EtherType (in host
 * order; DOT11_ENCAP_ENTRY holds it in network order) and the encapsulation
 * the image asked for (ASSOCIATION_COMPLETION's table). EtherType 0 is the
 * wildcard: its encapsulation serves every EtherType no other entry names. */
typedef struct WKNW_ENCAP {
    WKNW_U16 EtherType;
    WKNW_U16 Type;
} WKNW_ENCAP;

/* The largest MSDU the send conversion writes: a four-address header is
 * never sent, so the 24-byte header, the LLC/SNAP header and the payload. */
#define WKNW_SEND_MAX   (WKNW_DOT11_HEADER + WKNW_LLC_SNAP + WKNW_ETH_MTU)

/* WkNwEthToDot11: an Ethernet frame (destination, source, type or length,
 * payload) to an 802.11 data MSDU with its LLC/SNAP header. ibss selects
 * the independent BSS addressing (neither DS bit). The encapsulation table,
 * if any, overrides the defaults for the EtherTypes it names. Returns the
 * MSDU's length, or 0 when the frame is too short, too long or does not
 * fit the output. */
size_t WkNwEthToDot11(const WKNW_U8 *eth, size_t length, const WKNW_U8 bssid[6],
    int ibss, const WKNW_ENCAP *table, unsigned entries, WKNW_U8 *out, size_t capacity);

/* WkNwDot11ToEth's answers. */
#define WKNW_RX_OK          0
#define WKNW_RX_NOT_DATA    1   /* management, control or reserved type */
#define WKNW_RX_NULL        2   /* a null-function subtype: no MSDU */
#define WKNW_RX_SHORT       3   /* shorter than its header and an LLC header */
#define WKNW_RX_TOO_LONG    4   /* the Ethernet frame would not fit the output */

/* WkNwDot11ToEth: an indicated 802.11 data MSDU (header, LLC body) to an
 * Ethernet frame; *written gets its length on WKNW_RX_OK. */
int WkNwDot11ToEth(const WKNW_U8 *msdu, size_t length, WKNW_U8 *out, size_t capacity,
    size_t *written);

/* The header length of an 802.11 data frame from its frame control field
 * (the first two bytes): 24, +6 with both DS bits, +2 for a QoS subtype,
 * +4 for HT control on a QoS frame with the order bit. */
size_t WkNwDot11HeaderLength(const WKNW_U8 *frameControl);

/* DOT11_EXTSTA_SEND_CONTEXT, revision 1: Header (Type 80h
 * NDIS_OBJECT_TYPE_DEFAULT, Revision 1, Size the structure's) at 0,
 * usExemptionActionType at 4, uPhyId at 8, uDelayedSleepValue at 12,
 * pvMediaSpecificInfo at 16; on x86 uSendFlags at 20 and 24 bytes in all, on
 * x64 (the pointer 8 bytes) uSendFlags at 24 and 32 bytes in all. The x64
 * form is the target's (_WIN64), or a host test's (WKNW_ABI_X64). */
#if defined(_WIN64) || defined(WKNW_ABI_X64)
#define WKNW_SEND_CONTEXT_SIZE  32u
#define WKNW_SEND_FLAGS_AT      24u
#else
#define WKNW_SEND_CONTEXT_SIZE  24u
#define WKNW_SEND_FLAGS_AT      20u
#endif
#define WKNW_EXEMPT_NONE        0u      /* DOT11_EXEMPT_NO_EXEMPTION */
#define WKNW_EXEMPT_ALWAYS      1u
#define WKNW_EXEMPT_NO_KEY      2u      /* ..._ON_KEY_MAPPING_KEY_UNAVAILABLE */
#define WKNW_PHY_ID_ANY         0xFFFFFFFFu

/* Is the Ethernet frame an EAPOL frame (EtherType 888Eh)? */
int WkNwIsEapol(const WKNW_U8 *eth, size_t length);

/* WkNwSendContext: the send context for one frame; an EAPOL frame gets
 * DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE, every other frame no exemption
 * (record 0115, section 3.5). The pointer field and uSendFlags are left zero. */
void WkNwSendContext(WKNW_U8 context[WKNW_SEND_CONTEXT_SIZE], int eapol);

/* ---- The OID converters (record 0115, section 3.3) ---- */

/* NDIS statuses (the 2000 DDK's ndis.h). */
#define WKNW_SUCCESS            0x00000000u
#define WKNW_FAILURE            0xC0000001u
#define WKNW_NOT_SUPPORTED      0xC00000BBu
#define WKNW_ADAPTER_NOT_READY  0xC0010011u
#define WKNW_INVALID_LENGTH     0xC0010014u
#define WKNW_INVALID_DATA       0xC0010015u
#define WKNW_BUFFER_TOO_SHORT   0xC0010016u

/* NDIS 5.1 enumerations (ntddndis.h of WDK 7.1). */
#define WKNW_AUTH_OPEN          0u
#define WKNW_AUTH_SHARED        1u
#define WKNW_AUTH_AUTO          2u
#define WKNW_AUTH_WPA           3u
#define WKNW_AUTH_WPAPSK        4u
#define WKNW_AUTH_WPANONE       5u
#define WKNW_AUTH_WPA2          6u
#define WKNW_AUTH_WPA2PSK       7u
#define WKNW_ENC_WEP            0u      /* Ndis802_11Encryption1Enabled */
#define WKNW_ENC_NONE           1u      /* Ndis802_11EncryptionDisabled */
#define WKNW_ENC_TKIP           4u      /* Ndis802_11Encryption2Enabled */
#define WKNW_ENC_CCMP           6u      /* Ndis802_11Encryption3Enabled */
#define WKNW_INFRA_IBSS         0u
#define WKNW_INFRA_BSS          1u
#define WKNW_INFRA_AUTO         2u

/* DOT11 values (windot11.h of WDK 8.1). */
#define WKNW_DOT11_AUTH_OPEN        1u
#define WKNW_DOT11_AUTH_SHARED      2u
#define WKNW_DOT11_AUTH_WPA         3u
#define WKNW_DOT11_AUTH_WPA_PSK     4u
#define WKNW_DOT11_AUTH_WPA_NONE    5u
#define WKNW_DOT11_AUTH_RSNA        6u
#define WKNW_DOT11_AUTH_RSNA_PSK    7u
#define WKNW_DOT11_CIPHER_NONE      0x000u
#define WKNW_DOT11_CIPHER_WEP40     0x001u
#define WKNW_DOT11_CIPHER_TKIP      0x002u
#define WKNW_DOT11_CIPHER_CCMP      0x004u
#define WKNW_DOT11_CIPHER_WEP104    0x005u
#define WKNW_DOT11_CIPHER_WEP       0x101u
#define WKNW_DOT11_BSS_INFRA        1u
#define WKNW_DOT11_BSS_IBSS         2u
#define WKNW_DOT11_BSS_ANY          3u

/* The OIDs the converters build requests for (windot11.h, ntddndis.h). */
#define WKNW_OID_DOT11_SCAN_REQUEST                 0x0D01030Bu
#define WKNW_OID_DOT11_CURRENT_OPERATION_MODE       0x0D010308u
#define WKNW_OID_DOT11_RESET_REQUEST                0x0D010310u
#define WKNW_OID_DOT11_NIC_POWER_STATE              0x0D010311u
#define WKNW_OID_DOT11_MULTICAST_LIST               0x0D010704u
#define WKNW_OID_DOT11_AUTO_CONFIG_ENABLED          0x0E010178u
#define WKNW_OID_DOT11_ENUM_BSS_LIST                0x0E010179u
#define WKNW_OID_DOT11_POWER_MGMT_REQUEST           0x0E01017Bu
#define WKNW_OID_DOT11_DESIRED_SSID_LIST            0x0E01017Cu
#define WKNW_OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST    0x0E01017Du
#define WKNW_OID_DOT11_DESIRED_BSSID_LIST           0x0E01017Eu
#define WKNW_OID_DOT11_DESIRED_BSS_TYPE             0x0E01017Fu
#define WKNW_OID_DOT11_CONNECT_REQUEST              0x0E010181u
#define WKNW_OID_DOT11_EXCLUDE_UNENCRYPTED          0x0E010182u
#define WKNW_OID_DOT11_PRIVACY_EXEMPTION_LIST       0x0E010184u
#define WKNW_OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM 0x0E010185u
#define WKNW_OID_DOT11_SUPPORTED_UNICAST_ALGORITHM_PAIR 0x0E010186u
#define WKNW_OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM 0x0E010187u
#define WKNW_OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM 0x0E010189u
#define WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID        0x0E01018Au
#define WKNW_OID_DOT11_CIPHER_DEFAULT_KEY           0x0E01018Bu
#define WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY       0x0E01018Cu
#define WKNW_OID_DOT11_DISCONNECT_REQUEST           0x0E01018Eu
#define WKNW_OID_DOT11_DESIRED_PHY_LIST             0x0E010191u
#define WKNW_OID_DOT11_MEDIA_STREAMING_ENABLED      0x0E010193u
#define WKNW_OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD 0x0E010194u
#define WKNW_OID_DOT11_SAFE_MODE_ENABLED            0x0E01019Du
#define WKNW_OID_DOT11_HIDDEN_NETWORK_ENABLED       0x0E01019Eu
#define WKNW_OID_DOT11_PMKID_LIST                   0x0E010280u

/* The latched NDIS 5.1 settings, as the connect controller applies them. */
typedef struct WKNW_LATCH {
    WKNW_U32 Auth;              /* WKNW_AUTH_ */
    WKNW_U32 Encryption;        /* WKNW_ENC_ */
    WKNW_U32 Infrastructure;    /* WKNW_INFRA_ */
    WKNW_U32 PrivacyFilter;     /* 0 accept all, 1 802.1X filtering */
    WKNW_U8 Ssid[32];
    WKNW_U32 SsidLength;
    int SsidSet;                /* an SSID was set (length 0 is the wildcard) and not disassociated since */
    WKNW_U8 Bssid[6];
    int BssidSet;
} WKNW_LATCH;

void WkNwLatchInit(WKNW_LATCH *latch);

/* The algorithm lists a latch asks for; each returns the count written. */
unsigned WkNwAuthAlgorithms(WKNW_U32 ndisAuth, WKNW_U32 out[2]);
unsigned WkNwUnicastCiphers(WKNW_U32 ndisEncryption, WKNW_U32 out[2]);
unsigned WkNwMulticastCiphers(WKNW_U32 ndisEncryption, WKNW_U32 out[3]);
WKNW_U32 WkNwBssType(WKNW_U32 ndisInfrastructure);

/* Request builders: each writes one OID's InformationBuffer at x86 layout
 * and returns its length, or 0 when it does not fit the capacity. */
size_t WkNwBuildU32(WKNW_U32 value, WKNW_U8 *out, size_t capacity);
size_t WkNwBuildBool(int value, WKNW_U8 *out, size_t capacity);
size_t WkNwBuildSsidList(const WKNW_U8 *ssid, WKNW_U32 length, WKNW_U8 *out, size_t capacity);
size_t WkNwBuildBssidList(const WKNW_U8 *bssid, WKNW_U8 *out, size_t capacity);  /* NULL: the wildcard */
size_t WkNwBuildEmptyMacList(WKNW_U8 *out, size_t capacity);
size_t WkNwBuildAlgorithmList(const WKNW_U32 *ids, unsigned count, WKNW_U8 *out, size_t capacity);
size_t WkNwBuildExemptionList(int eapol, WKNW_U8 *out, size_t capacity);
size_t WkNwBuildAnyPhyList(WKNW_U8 *out, size_t capacity);
size_t WkNwBuildScanRequest(WKNW_U8 *out, size_t capacity);
size_t WkNwBuildResetRequest(const WKNW_U8 mac[6], WKNW_U8 *out, size_t capacity);
size_t WkNwBuildOperationMode(WKNW_U8 *out, size_t capacity);
size_t WkNwBuildPowerMode(WKNW_U32 ndisPowerMode, WKNW_U8 *out, size_t capacity);

/* OID_802_11_ADD_KEY to the DOT11 key OID (section 3.6): the request's OID
 * in *oid and its buffer in out. assoc is the associated BSSID; tkipGroup
 * means that association selected TKIP for its group cipher. Returns the
 * buffer's length, or 0 and *status the refusal. */
size_t WkNwAddKey(const WKNW_U8 *key, size_t length, int tkipGroup,
    const WKNW_U8 assoc[6], WKNW_U32 *oid, WKNW_U8 *out, size_t capacity, WKNW_U32 *status);
/* OID_802_11_REMOVE_KEY (Length, KeyIndex, BSSID at 8; 14 bytes). */
size_t WkNwRemoveKey(const WKNW_U8 *key, size_t length, const WKNW_U8 assoc[6],
    WKNW_U32 *oid, WKNW_U8 *out, size_t capacity, WKNW_U32 *status);
/* OID_802_11_ADD_WEP (Length, KeyIndex, KeyLength, KeyMaterial at 12). */
size_t WkNwAddWep(const WKNW_U8 *wep, size_t length, WKNW_U32 *oid, WKNW_U8 *out,
    size_t capacity, WKNW_U32 *status);

/* OID_DOT11_ENUM_BSS_LIST's answer (a DOT11_BYTE_ARRAY of DOT11_BSS_ENTRY
 * records) to an NDIS_802_11_BSSID_LIST_EX. *needed gets the bytes the full
 * list takes; the status is BUFFER_TOO_SHORT when it does not fit. */
WKNW_U32 WkNwBssList(const WKNW_U8 *array, size_t length, WKNW_U8 *out, size_t capacity,
    size_t *needed);
/* The entry for one BSSID in the same array: its NDIS_WLAN_BSSID_EX fixed
 * part (MAC 4, SSID 12, Privacy 48, Rssi 52, NetworkTypeInUse 56,
 * Configuration 60, InfrastructureMode 92, SupportedRates 96, IELength
 * 112). Returns 0 when the BSSID is not in the list. */
#define WKNW_BSSID_EX_FIXED 116u
int WkNwBssFind(const WKNW_U8 *array, size_t length, const WKNW_U8 bssid[6],
    WKNW_U8 out[WKNW_BSSID_EX_FIXED]);
/* 1 when the same array holds a network of this SSID. */
int WkNwBssHasSsid(const WKNW_U8 *array, size_t length, const WKNW_U8 *ssid, WKNW_U32 ssidLength);

/* NDIS_STATUS_DOT11_ASSOCIATION_COMPLETION's parameters to the
 * NDIS_802_11_ASSOCIATION_INFORMATION OID_802_11_ASSOCIATION_INFORMATION
 * answers (the request and response frame bodies without their MAC
 * header). The same status and *needed rules as WkNwBssList. */
WKNW_U32 WkNwAssociationInfo(const WKNW_U8 *params, size_t length, WKNW_U8 *out,
    size_t capacity, size_t *needed);

/* ---- The connect controller (record 0115, section 3.4) ---- */

#define WKNW_STATUS_SCAN_CONFIRM            0x40030000u
#define WKNW_STATUS_ASSOCIATION_START       0x40030002u
#define WKNW_STATUS_ASSOCIATION_COMPLETION  0x40030003u
#define WKNW_STATUS_CONNECTION_START        0x40030004u
#define WKNW_STATUS_CONNECTION_COMPLETION   0x40030005u
#define WKNW_STATUS_ROAMING_START           0x40030006u
#define WKNW_STATUS_ROAMING_COMPLETION      0x40030007u
#define WKNW_STATUS_DISASSOCIATION          0x40030008u
#define WKNW_STATUS_PHY_STATE_CHANGED       0x4003000Bu

enum WKNW_STATE {
    WKNW_BRINGUP, WKNW_IDLE, WKNW_CONNECTING, WKNW_CONNECTED, WKNW_ROAMING,
    WKNW_LEAVING, WKNW_DOWN
};

#define WKNW_REQ_SET        1u          /* NdisRequestSetInformation */
#define WKNW_REQ_METHOD     12u         /* NdisRequestMethod */
#define WKNW_REQ_DATA       96u
#define WKNW_QUEUE          32u
#define WKNW_INDICATIONS    8u
#define WKNW_WEP_KEYS       4u

/* Upward indications, in the order the controller produced them. */
#define WKNW_IND_CONNECT    1u          /* NDIS_STATUS_MEDIA_CONNECT */
#define WKNW_IND_DISCONNECT 2u          /* NDIS_STATUS_MEDIA_DISCONNECT */
#define WKNW_IND_RECONNECT  3u          /* a roam completed: MEDIA_CONNECT again, for the new keys */

typedef struct WKNW_REQ {
    WKNW_U32 Oid;
    WKNW_U32 Type;
    WKNW_U32 Length;
    int Mandatory;          /* a failure fails the adapter's initialize */
    int Required;           /* a connect's policy: a failure stops the connect */
    int ConnectLedReset;    /* reset enqueued to lead the current connect (from OP, or from INIT to end a scan) */
    int ScanReset;          /* that reset leads from INIT only to end a scan: not required, so a refusal
                             * leaves the connect to go on behind the scan (record 0115, section 3.4) */
    WKNW_U8 Data[WKNW_REQ_DATA];
} WKNW_REQ;

typedef struct WKNW_CTL {
    enum WKNW_STATE State, Before;      /* Before: the state a radio-off left */
    WKNW_LATCH Latch;
    WKNW_U8 Mac[6];
    WKNW_U8 Bssid[6];                   /* of the association, once complete */
    WKNW_U8 Candidate[6];               /* of the latest association completion, not yet validated */
    WKNW_U32 AssocAuth, AssocCipher, AssocMulticast;    /* the algorithms it completed with */
    WKNW_U32 AttemptAuth, AttemptEncryption;    /* the latches the connect sequence was built from */
    int AssocKnown;
    int Associated, ConnectPending, ConnectIssued, HeadIssued, BssFresh, InitFailed;
    int BssidSent;                      /* a DESIRED_BSSID_LIST is in the image */
    int ResetOwed;                      /* a reset (and its defaults) queued or owed, not yet taken */
    int ImageOp;                        /* a connect request went, and no reset or disconnect has taken the image back to INIT since */
    int ScanBusy;                       /* set by the glue around an SSID set it holds: a scan of the face's the
                                         * upper asked for (a scan set, or a list read that prompted one) is with
                                         * the image, so a connect from INIT built in that call leads with the
                                         * reset that ends it, not required (record 0115, section 3.4) */
    int MulticastSent;                  /* a multicast cipher list went since the last reset (only a reset restores the default) */
    int ScanDropped;                    /* a queued scan request was dropped unsent (the glue clears it) */
    int ConnectOpen;                    /* the connect request went and its CONNECTION_COMPLETION is still owed */
    int RadioOnWait;                    /* the radio came on with a request of the face's still out: decided at its completion */
    int AttemptBssidSet;                /* the attempt's OID_802_11_BSSID, as its sequence was built */
    WKNW_U8 AttemptBssid[6];
    int RadioOffPending;                /* the radio went off in BRINGUP: DOWN once INIT is reached */
    WKNW_U32 PhySeen[2], PhyOff[2];     /* by PHY id, 0 to 63 */
    WKNW_REQ Wep[WKNW_WEP_KEYS];        /* latched default keys (Length 0: none) */
    int WepTransmit;                    /* the latched transmit key, or -1 */
    int WepTransmitAsked;               /* a transmit key the next connect sends, not yet taken, or -1 */
    WKNW_REQ Queue[WKNW_QUEUE];
    unsigned Head, Count;
    unsigned Ind[WKNW_INDICATIONS];
    unsigned IndCount;
#ifdef WKN6_TRACE
    WKNW_U32 TraceSsidMs;
    int TraceHasSsid;
#endif
} WKNW_CTL;

void WkNwCtlInit(WKNW_CTL *ctl, const WKNW_U8 mac[6]);
void WkNwCtlBringUp(WKNW_CTL *ctl);
/* An SSID set; available: the network is in the BSS list the caller last
 * read (or the SSID is the wildcard). An SSID not available is latched but
 * connects nothing, as a disassociate (record 0115, section 3.4). */
void WkNwCtlSetSsid(WKNW_CTL *ctl, const WKNW_U8 *ssid, WKNW_U32 length, int available);
/* Rebuild the policy of a queued connect whose connect request is unsent. */
void WkNwCtlRebuildConnect(WKNW_CTL *ctl);
void WkNwCtlDisassociate(WKNW_CTL *ctl);
void WkNwCtlReloadDefaults(WKNW_CTL *ctl);
/* A scan whose confirm never came, while idle: a reset ends it and the
 * defaults follow (1 when queued). */
int WkNwCtlSettle(WKNW_CTL *c);
/* True while idle or connected, once any connection operation is closed. */
int WkNwCtlScanAllowed(const WKNW_CTL *ctl);
/* A scan set: 1 if a scan request was queued, 0 if the cache answers. */
int WkNwCtlScan(WKNW_CTL *ctl);
/* The scan requests not yet issued dropped (ScanDropped set): 1 if any. */
int WkNwCtlDropScans(WKNW_CTL *ctl);
/* True while the radio is off: DOWN, or every PHY off (a bring-up under way
 * finishes first). */
int WkNwCtlRadioOff(const WKNW_CTL *ctl);
/* A WEP default key (a converted OID_802_11_ADD_WEP): 1 if latched for the
 * next connect, 0 if the caller passes it to the image now. */
int WkNwCtlWep(WKNW_CTL *ctl, WKNW_U32 index, int transmit, const WKNW_U8 *data, WKNW_U32 length);
/* A Native 802.11 status indication from the image. */
void WkNwCtlStatus(WKNW_CTL *ctl, WKNW_U32 code, const WKNW_U8 *buffer, size_t length);
/* The next request to issue (it stays queued until WkNwCtlDone), or NULL. */
const WKNW_REQ *WkNwCtlNext(WKNW_CTL *ctl);
/* The completion of the request WkNwCtlNext gave. */
void WkNwCtlDone(WKNW_CTL *ctl, WKNW_U32 status);
/* The next upward indication, or 0. */
unsigned WkNwCtlIndication(WKNW_CTL *ctl);
/* The PHYs the image advertised (bits by PHY ID, 0 to 63) and those of
 * them whose hardware or software radio state is off at admission. */
void WkNwCtlPhys(WKNW_CTL *ctl, const WKNW_U32 seen[2], const WKNW_U32 off[2]);
/* The image's link was lost across a reset of the image: the association is
 * gone; from OP a disconnect, and the SSID set connected again. */
void WkNwCtlLinkLost(WKNW_CTL *ctl);

#endif
