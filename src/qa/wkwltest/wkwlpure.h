/* wkwlpure.h - the radio WKWLTEST.SYS plays, kept apart from NDIS and USB
 * so that the build host's compiler tests it (design record 0036, section 5,
 * "Emulator readings"; docs/testing/wpa-test-miniport.md).
 *
 * WKWLTEST.SYS is a test build only, never part of a release: an NDIS 5
 * miniport over QEMU's usb-net that answers the 802.11 OIDs of record 0036,
 * section 3.5, as an adapter would. This part holds everything but the
 * driver's frame: the networks it offers, the OIDs' answers and sets, the
 * association, the keys it is given, the frames it lets through, and the
 * frames of wkwlwire.h it sends to the build host's authenticator.
 *
 * The NDIS structures are written and read byte by byte at the offsets the
 * Windows XP DDK's and WDK 7.1's ntddndis.h give them on x86 (and
 * wpa_supplicant 2.11's driver_ndis.c declares again), so that the same code
 * runs on a 64-bit build host. Nothing here calls anything; the caller holds
 * whatever serializes it (the miniport is serialized: NDIS calls its
 * handlers and its timer one at a time).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKWLPURE_H
#define WKWLPURE_H

#include "wkwlwire.h"

typedef unsigned char WKWL_U8;
typedef unsigned short WKWL_U16;
typedef unsigned int WKWL_U32;     /* 32 bits on x86 and on the build host */

/* NDIS's statuses (the 2000 DDK's ndis.h). */
#define WKWL_SUCCESS            0x00000000u
#define WKWL_FAILURE            0xC0000001u
#define WKWL_NOT_SUPPORTED      0xC00000BBu
#define WKWL_ADAPTER_NOT_READY  0xC0010011u
#define WKWL_INVALID_LENGTH     0xC0010014u
#define WKWL_INVALID_DATA       0xC0010015u
#define WKWL_BUFFER_TOO_SHORT   0xC0010016u
#define WKWL_INVALID_OID        0xC0010017u
#define WKWL_MULTICAST_FULL     0xC0010009u

/* The OIDs (ntddndis.h; record 0036, section 3.5). */
#define WKWL_OID_GEN_SUPPORTED_LIST         0x00010101u
#define WKWL_OID_GEN_HARDWARE_STATUS        0x00010102u
#define WKWL_OID_GEN_MEDIA_SUPPORTED        0x00010103u
#define WKWL_OID_GEN_MEDIA_IN_USE           0x00010104u
#define WKWL_OID_GEN_MAXIMUM_LOOKAHEAD      0x00010105u
#define WKWL_OID_GEN_MAXIMUM_FRAME_SIZE     0x00010106u
#define WKWL_OID_GEN_LINK_SPEED             0x00010107u
#define WKWL_OID_GEN_TRANSMIT_BUFFER_SPACE  0x00010108u
#define WKWL_OID_GEN_RECEIVE_BUFFER_SPACE   0x00010109u
#define WKWL_OID_GEN_TRANSMIT_BLOCK_SIZE    0x0001010Au
#define WKWL_OID_GEN_RECEIVE_BLOCK_SIZE     0x0001010Bu
#define WKWL_OID_GEN_VENDOR_ID              0x0001010Cu
#define WKWL_OID_GEN_VENDOR_DESCRIPTION     0x0001010Du
#define WKWL_OID_GEN_CURRENT_PACKET_FILTER  0x0001010Eu
#define WKWL_OID_GEN_CURRENT_LOOKAHEAD      0x0001010Fu
#define WKWL_OID_GEN_DRIVER_VERSION         0x00010110u
#define WKWL_OID_GEN_MAXIMUM_TOTAL_SIZE     0x00010111u
#define WKWL_OID_GEN_PROTOCOL_OPTIONS       0x00010112u
#define WKWL_OID_GEN_MAC_OPTIONS            0x00010113u
#define WKWL_OID_GEN_MEDIA_CONNECT_STATUS   0x00010114u
#define WKWL_OID_GEN_MAXIMUM_SEND_PACKETS   0x00010115u
#define WKWL_OID_GEN_VENDOR_DRIVER_VERSION  0x00010116u
#define WKWL_OID_GEN_PHYSICAL_MEDIUM        0x00010202u
#define WKWL_OID_GEN_XMIT_OK                0x00020101u
#define WKWL_OID_GEN_RCV_OK                 0x00020102u
#define WKWL_OID_GEN_XMIT_ERROR             0x00020103u
#define WKWL_OID_GEN_RCV_ERROR              0x00020104u
#define WKWL_OID_GEN_RCV_NO_BUFFER          0x00020105u
#define WKWL_OID_802_3_PERMANENT_ADDRESS    0x01010101u
#define WKWL_OID_802_3_CURRENT_ADDRESS      0x01010102u
#define WKWL_OID_802_3_MULTICAST_LIST       0x01010103u
#define WKWL_OID_802_3_MAXIMUM_LIST_SIZE    0x01010104u
#define WKWL_OID_802_3_RCV_ERROR_ALIGNMENT  0x01020101u
#define WKWL_OID_802_3_XMIT_ONE_COLLISION   0x01020102u
#define WKWL_OID_802_3_XMIT_MORE_COLLISIONS 0x01020103u
#define WKWL_OID_802_11_BSSID               0x0D010101u
#define WKWL_OID_802_11_SSID                0x0D010102u
#define WKWL_OID_802_11_NETWORK_TYPES_SUPPORTED 0x0D010203u
#define WKWL_OID_802_11_NETWORK_TYPE_IN_USE 0x0D010204u
#define WKWL_OID_802_11_RSSI                0x0D010206u
#define WKWL_OID_802_11_INFRASTRUCTURE_MODE 0x0D010108u
#define WKWL_OID_802_11_SUPPORTED_RATES     0x0D01020Eu
#define WKWL_OID_802_11_CONFIGURATION       0x0D010211u
#define WKWL_OID_802_11_ADD_WEP             0x0D010113u
#define WKWL_OID_802_11_REMOVE_WEP          0x0D010114u
#define WKWL_OID_802_11_DISASSOCIATE        0x0D010115u
#define WKWL_OID_802_11_AUTHENTICATION_MODE 0x0D010118u
#define WKWL_OID_802_11_PRIVACY_FILTER      0x0D010119u
#define WKWL_OID_802_11_BSSID_LIST_SCAN     0x0D01011Au
#define WKWL_OID_802_11_ENCRYPTION_STATUS   0x0D01011Bu
#define WKWL_OID_802_11_ADD_KEY             0x0D01011Du
#define WKWL_OID_802_11_REMOVE_KEY          0x0D01011Eu
#define WKWL_OID_802_11_ASSOCIATION_INFORMATION 0x0D01011Fu
#define WKWL_OID_802_11_CAPABILITY          0x0D010122u
#define WKWL_OID_802_11_PMKID               0x0D010123u
#define WKWL_OID_802_11_BSSID_LIST          0x0D010217u

/* The enumerations' values (driver_ndis.c's copies of ntddndis.h's). */
#define WKWL_AUTH_OPEN      0u
#define WKWL_AUTH_SHARED    1u
#define WKWL_AUTH_AUTO      2u
#define WKWL_AUTH_WPA       3u
#define WKWL_AUTH_WPAPSK    4u
#define WKWL_AUTH_WPANONE   5u
#define WKWL_AUTH_WPA2      6u
#define WKWL_AUTH_WPA2PSK   7u
#define WKWL_ENC_WEP        0u      /* Ndis802_11Encryption1Enabled */
#define WKWL_ENC_NONE       1u      /* Ndis802_11EncryptionDisabled */
#define WKWL_ENC_WEP_ABSENT 2u
#define WKWL_ENC_UNSUPPORTED 3u
#define WKWL_ENC_TKIP       4u      /* Ndis802_11Encryption2Enabled */
#define WKWL_ENC_TKIP_ABSENT 5u
#define WKWL_ENC_CCMP       6u      /* Ndis802_11Encryption3Enabled */
#define WKWL_ENC_CCMP_ABSENT 7u

/* NDIS_PACKET_TYPE_ bits of the packet filter. */
#define WKWL_PT_DIRECTED        0x01u
#define WKWL_PT_MULTICAST       0x02u
#define WKWL_PT_ALL_MULTICAST   0x04u
#define WKWL_PT_BROADCAST       0x08u
#define WKWL_PT_PROMISCUOUS     0x20u

#define WKWL_NETS           6u      /* the networks offered */
#define WKWL_MCAST_MAX      32u
#define WKWL_KEYS           5u      /* the pairwise key, then group or WEP keys 0 to 3 */
#define WKWL_CTRL_QUEUE     8u
#define WKWL_FRAME_MAX      (14u + WKWL_WIRE_HEADER + WKWL_WIRE_BODY_MAX)
#define WKWL_STATUS_MAX     20u     /* a status type and one authentication request */
#define WKWL_DRIVER_VERSION 0x00010000u

/* The events the driver indicates, in this order, from WkwlTakeEvents. */
#define WKWL_EV_DISCONNECT  0x01u
#define WKWL_EV_CONNECT     0x02u
#define WKWL_EV_MIC_PAIRWISE 0x04u
#define WKWL_EV_MIC_GROUP   0x08u

/* WkwlFrameIn's answers. */
#define WKWL_IN_DROP        0
#define WKWL_IN_INDICATE    1
#define WKWL_IN_CONTROL     2   /* a frame of wkwlwire.h, taken by the radio */

typedef struct {
    int Valid;
    WKWL_U32 Index;                 /* KeyIndex as given, its high bits included */
    WKWL_U32 Length;
    WKWL_U8 Bssid[6];
    WKWL_U8 Rsc[8];
    WKWL_U8 Kind;                   /* WKWL_KEY_80211 or WKWL_KEY_WEP */
    WKWL_U8 Material[32];
} WKWL_KEY;

typedef struct {
    WKWL_U32 Length;
    WKWL_U8 Data[WKWL_FRAME_MAX];
} WKWL_CTRL;

typedef struct {
    WKWL_U8 Address[6];             /* the station's, from the device */
    WKWL_U32 Infrastructure, Auth, Encryption, Privacy;
    WKWL_U32 PacketFilter, Lookahead;
    WKWL_U32 McastCount;
    WKWL_U8 Mcast[WKWL_MCAST_MAX][6];
    WKWL_U8 DesiredBssid[6];
    int BssidSet;                   /* a BSSID other than the broadcast address was set */
    char NetworkSsids[WKWL_NETS][33];
    WKWL_U8 Ssid[32];               /* the last SSID set */
    WKWL_U32 SsidLength;
    int Associated, Net;            /* the network joined, an index of the table */
    int Shown;                      /* the media state NDIS was last told */
    int NeedDisconnect;             /* a disconnection to tell before a new connection */
    WKWL_U32 MicPending;            /* WKWL_EV_MIC_ bits */
    WKWL_U8 StaIe[32];              /* the element the station sent (association information) */
    WKWL_U32 StaIeLength;
    WKWL_KEY Keys[WKWL_KEYS];
    WKWL_U32 PmkidCount;
    WKWL_CTRL Ctrl[WKWL_CTRL_QUEUE];
    WKWL_U32 CtrlHead, CtrlCount, CtrlLost;
    WKWL_U32 XmitOk, RcvOk, XmitError, RcvError, RcvNoBuffer;
} WKWL_STATE;

typedef struct {
    WKWL_U8 Bssid[6];
    WKWL_U32 Kind;                  /* WKWL_NET_ */
    int Rssi;
    const WKWL_U8 *Ie;              /* the access point's security element, or none */
    WKWL_U32 IeLength;
} WKWL_NET;

#define WKWL_NET_WPA2       1u      /* WPA2-PSK, CCMP */
#define WKWL_NET_WPA        2u      /* WPA-PSK, TKIP */
#define WKWL_NET_MIXED      3u      /* WPA3 transition mode: PSK and SAE, CCMP */
#define WKWL_NET_WPA3       4u      /* SAE only: no NDIS 5 mode joins it */
#define WKWL_NET_OPEN       5u
#define WKWL_NET_WEP        6u

const WKWL_NET *WkwlNet(WKWL_U32 index);
void WkwlInit(WKWL_STATE *s, const WKWL_U8 address[6], const char ssids[WKWL_NETS][33]);
/* An OID request. Answers an NDIS status; *done is the bytes written or read,
 * *needed the bytes the OID needs where the buffer is too short. */
WKWL_U32 WkwlQuery(WKWL_STATE *s, WKWL_U32 oid, WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 *done, WKWL_U32 *needed);
WKWL_U32 WkwlSet(WKWL_STATE *s, WKWL_U32 oid, const WKWL_U8 *buf, WKWL_U32 length, WKWL_U32 *done, WKWL_U32 *needed);
/* A test knob (the miniport's AutoJoin parameter): joins network index as
 * the supplicant would, with its modes set. Answers 0 on success. */
int WkwlAutoJoin(WKWL_STATE *s, WKWL_U32 index);
/* A frame the system sends: nonzero to send it to the wire, 0 to drop it as
 * an unassociated or unkeyed radio would. */
int WkwlFrameOut(WKWL_STATE *s, const WKWL_U8 *frame, WKWL_U32 length);
/* A frame from the wire: WKWL_IN_. */
int WkwlFrameIn(WKWL_STATE *s, const WKWL_U8 *frame, WKWL_U32 length);
/* The events to indicate now, WKWL_EV_ bits, each given once. */
WKWL_U32 WkwlTakeEvents(WKWL_STATE *s);
/* The buffer of NDIS_STATUS_MEDIA_SPECIFIC_INDICATION for one WKWL_EV_MIC_ event. */
WKWL_U32 WkwlMicStatus(const WKWL_STATE *s, WKWL_U32 event, WKWL_U8 *buf, WKWL_U32 length);
/* The next frame of wkwlwire.h to send, copied out; 0 when none. */
WKWL_U32 WkwlTakeControl(WKWL_STATE *s, WKWL_U8 *frame, WKWL_U32 length);
int WkwlHasWork(const WKWL_STATE *s);
/* The miniport halts: the station leaves its network. */
void WkwlHalt(WKWL_STATE *s);

#endif
