/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WPA_NTDDNDIS_H
#define WINWDM_WPA_NTDDNDIS_H
/* WDK 7.1 inc/api/ntddndis.h, record 0036 section 2. The upstream
 * driver supplies its own complete 802.11 declarations when BSSID is absent. */
#define OID_802_3_CURRENT_ADDRESS 0x01010102UL
#define OID_802_3_MULTICAST_LIST  0x01010103UL
#endif
