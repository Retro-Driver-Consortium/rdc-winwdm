/* wkwlwire.h - the frames WKWLTEST.SYS and the build host's authenticator
 * exchange over QEMU's network beside the station's own traffic (design
 * record 0036, section 5, "Emulator readings"; docs/testing/wpa-test-miniport.md).
 *
 * QEMU models no 802.11 adapter, so the test miniport plays the radio: what an
 * access point would learn from the air (the station associating, leaving)
 * and what the test compares (the keys the supplicant gave the miniport) go
 * to the wire as frames of Ethernet type 88B5h, IEEE 802's local experimental
 * type, and what the access point does to the station (a deauthentication, a
 * MIC failure the radio would have seen) comes back the same way. EAPOL
 * frames (888Eh) and every other frame pass as they are.
 *
 * Every field is in network byte order. A frame: the Ethernet header (14
 * bytes), the magic "WKWL", the version, the kind, the body's length (16
 * bits), the body.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKWLWIRE_H
#define WKWLWIRE_H

#define WKWL_ETHERTYPE      0x88B5u
#define WKWL_EAPOL_TYPE     0x888Eu
#define WKWL_WIRE_VERSION   1u
#define WKWL_WIRE_HEADER    8u      /* magic 4, version 1, kind 1, length 2 */
#define WKWL_WIRE_BODY_MAX  200u

/* From the station (the miniport), to the network's BSSID, or to the
 * broadcast address where there is none. */
#define WKWL_W_HELLO        0x01u   /* station address 6, driver version 4 */
#define WKWL_W_ASSOC        0x02u   /* BSSID 6, auth 1, encr 1, SSID length 1, SSID, IE length 1, IE */
#define WKWL_W_DISASSOC     0x03u   /* BSSID 6, reason 1 */
#define WKWL_W_KEY          0x04u   /* BSSID 6, key index 4, kind 1, RSC 8, length 1, material */
#define WKWL_W_KEYDEL       0x05u   /* BSSID 6, key index 4, kind 1 */
#define WKWL_W_REFUSED      0x06u   /* BSSID 6, auth 1, encr 1, SSID length 1, SSID */

/* From the access point (the authenticator), to the station. */
#define WKWL_W_DEAUTH       0x81u   /* reason 1 */
#define WKWL_W_MICFAIL      0x82u   /* flags 4 (NDIS_802_11_AUTH_REQUEST_PAIRWISE_ERROR or _GROUP_ERROR) */

/* WKWL_W_DISASSOC's reasons. */
#define WKWL_WHY_SET        1u      /* OID_802_11_DISASSOCIATE */
#define WKWL_WHY_MODE       2u      /* OID_802_11_INFRASTRUCTURE_MODE set */
#define WKWL_WHY_OTHER      3u      /* a new association, to another network or the same */
#define WKWL_WHY_HALT       4u      /* the miniport halted */
#define WKWL_WHY_DEAUTH     5u      /* the access point's WKWL_W_DEAUTH */
#define WKWL_WHY_EMPTY      6u      /* OID_802_11_SSID set to an empty SSID */

/* WKWL_W_KEY's kinds. */
#define WKWL_KEY_80211      0u      /* OID_802_11_ADD_KEY */
#define WKWL_KEY_WEP        1u      /* OID_802_11_ADD_WEP */

#endif
