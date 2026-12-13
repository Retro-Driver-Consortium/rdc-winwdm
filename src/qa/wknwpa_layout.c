/* WKNWPAP's fixed wire ABI in both Windows compiler targets (record 0036).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WKN_WPA_WDK_ABI
#include <ntddk.h>
#include <ntddndis.h>
#endif
#include <stddef.h>
#include "wknwpaif.h"

#ifdef _MSC_VER
#define ALIGNOF(type) __alignof(type)
#else
#define ALIGNOF(type) __alignof__(type)
#endif
#define CHECK(name, test) typedef char name[(test) ? 1 : -1]
#define RECORD(type, size) \
    CHECK(size_##type, sizeof(WKN_WPA_##type) == (size)); \
    CHECK(align_##type, ALIGNOF(WKN_WPA_##type) == 4)
#define MEMBER(type, member, offset) \
    CHECK(off_##type##_##member, offsetof(WKN_WPA_##type, member) == (offset))
#define ARRAY(type, member, size) \
    CHECK(len_##type##_##member, sizeof(((WKN_WPA_##type *)0)->member) == (size))

CHECK(pointer_width, sizeof(void *) == WKN_WPA_POINTER_BYTES);
CHECK(long_width, sizeof(unsigned long) == 4);

RECORD(REPLY, 16);
MEMBER(REPLY, Result, 0);
MEMBER(REPLY, NdisStatus, 4);
MEMBER(REPLY, Epoch, 8);
MEMBER(REPLY, Reserved, 12);

RECORD(LIST_REPLY, 32);
MEMBER(LIST_REPLY, Reply, 0);
MEMBER(LIST_REPLY, Level, 16);
MEMBER(LIST_REPLY, Total, 20);
MEMBER(LIST_REPLY, Count, 24);
MEMBER(LIST_REPLY, Reserved, 28);

RECORD(ADAPTER, 152);
MEMBER(ADAPTER, Number, 0);
MEMBER(ADAPTER, Wireless, 4);
MEMBER(ADAPTER, Flags, 8);
MEMBER(ADAPTER, Permanent, 12);
MEMBER(ADAPTER, Current, 18);
MEMBER(ADAPTER, Description, 24);

RECORD(OPEN_REQUEST, 4);
MEMBER(OPEN_REQUEST, Adapter, 0);

RECORD(OPEN_REPLY, 32);
MEMBER(OPEN_REPLY, Reply, 0);
MEMBER(OPEN_REPLY, Token, 16);
MEMBER(OPEN_REPLY, Current, 20);
MEMBER(OPEN_REPLY, Permanent, 26);

RECORD(ATTACH_REQUEST, 4);
MEMBER(ATTACH_REQUEST, Token, 0);

RECORD(OID_REQUEST, 16);
MEMBER(OID_REQUEST, Epoch, 0);
MEMBER(OID_REQUEST, Oid, 4);
MEMBER(OID_REQUEST, Length, 8);
MEMBER(OID_REQUEST, Reserved, 12);

RECORD(OID_REPLY, 24);
MEMBER(OID_REPLY, Reply, 0);
MEMBER(OID_REPLY, Done, 16);
MEMBER(OID_REPLY, Needed, 20);

RECORD(SEND_REQUEST, 8);
MEMBER(SEND_REQUEST, Epoch, 0);
MEMBER(SEND_REQUEST, Length, 4);

RECORD(SEND_REPLY, 24);
MEMBER(SEND_REPLY, Reply, 0);
MEMBER(SEND_REPLY, Sequence, 16);
MEMBER(SEND_REPLY, Reserved, 20);

RECORD(EVENT, 48);
MEMBER(EVENT, Reply, 0);
MEMBER(EVENT, Kind, 16);
MEMBER(EVENT, State, 20);
MEMBER(EVENT, LostFrames, 24);
MEMBER(EVENT, LostStatuses, 28);
MEMBER(EVENT, Status, 32);
MEMBER(EVENT, Length, 36);
MEMBER(EVENT, Truncated, 40);
MEMBER(EVENT, Reserved, 44);

RECORD(BINDING_REQUEST, 4);
MEMBER(BINDING_REQUEST, Adapter, 0);

RECORD(BINDING_REPLY, 56);
MEMBER(BINDING_REPLY, Reply, 0);
MEMBER(BINDING_REPLY, Name, 16);

RECORD(HOLDING_REPLY, 76);
MEMBER(HOLDING_REPLY, Reply, 0);
MEMBER(HOLDING_REPLY, Adapter, 16);
MEMBER(HOLDING_REPLY, Generation, 20);
MEMBER(HOLDING_REPLY, Flags, 24);
MEMBER(HOLDING_REPLY, Current, 28);
MEMBER(HOLDING_REPLY, Reserved, 34);
MEMBER(HOLDING_REPLY, Name, 36);

RECORD(RESUME_REQUEST, 4);
MEMBER(RESUME_REQUEST, Generation, 0);

CHECK(code_LIST, WKN_WPA_LIST == 0x83392400UL);
CHECK(code_OPEN, WKN_WPA_OPEN == 0x83392404UL);
CHECK(code_ATTACH, WKN_WPA_ATTACH == 0x83392408UL);
CHECK(code_QUERY, WKN_WPA_QUERY == 0x8339240CUL);
CHECK(code_SET, WKN_WPA_SET == 0x83392410UL);
CHECK(code_SEND, WKN_WPA_SEND == 0x83392414UL);
CHECK(code_WAIT, WKN_WPA_WAIT == 0x83392418UL);
CHECK(code_EPOCH, WKN_WPA_EPOCH == 0x8339241CUL);
CHECK(code_BINDING, WKN_WPA_BINDING == 0x83392420UL);
CHECK(code_HOLDING, WKN_WPA_HOLDING == 0x83392424UL);
CHECK(code_RESUME, WKN_WPA_RESUME == 0x83392428UL);
CHECK(wait_cap, WKN_WPA_EVENT_MAX == 1562);

ARRAY(ADAPTER, Permanent, 6);
ARRAY(ADAPTER, Current, 6);
ARRAY(ADAPTER, Description, 128);
ARRAY(OPEN_REPLY, Permanent, 6);
ARRAY(OPEN_REPLY, Current, 6);
ARRAY(BINDING_REPLY, Name, 40);
ARRAY(HOLDING_REPLY, Current, 6);
ARRAY(HOLDING_REPLY, Reserved, 2);
ARRAY(HOLDING_REPLY, Name, 40);

#ifdef WKN_WPA_WDK_ABI
/* WDK 7.1 ntddndis.h and the port's driver_ndis.c payload declarations. */
CHECK(key_size, sizeof(NDIS_802_11_KEY) == 40);
CHECK(key_align, ALIGNOF(NDIS_802_11_KEY) == 8);
CHECK(key_bssid, offsetof(NDIS_802_11_KEY, BSSID) == 12);
CHECK(key_rsc, offsetof(NDIS_802_11_KEY, KeyRSC) == 24);
CHECK(key_material, offsetof(NDIS_802_11_KEY, KeyMaterial) == 32);
CHECK(wep_material, offsetof(NDIS_802_11_WEP, KeyMaterial) == 12);
CHECK(remove_size, sizeof(NDIS_802_11_REMOVE_KEY) == 16);
CHECK(remove_bssid, offsetof(NDIS_802_11_REMOVE_KEY, BSSID) == 8);
CHECK(pmkid_list, offsetof(NDIS_802_11_PMKID, BSSIDInfo) == 8);
CHECK(pmkid_stride, sizeof(BSSID_INFO) == 22);
CHECK(bssid_list, offsetof(NDIS_802_11_BSSID_LIST_EX, Bssid) == 4);
CHECK(bssid_ie_length, offsetof(NDIS_WLAN_BSSID_EX, IELength) == 112);
CHECK(bssid_ies, offsetof(NDIS_WLAN_BSSID_EX, IEs) == 116);
CHECK(association_size, sizeof(NDIS_802_11_ASSOCIATION_INFORMATION) == 40);
CHECK(association_request, offsetof(NDIS_802_11_ASSOCIATION_INFORMATION, OffsetRequestIEs) == 20);
CHECK(association_response, offsetof(NDIS_802_11_ASSOCIATION_INFORMATION, OffsetResponseIEs) == 36);
CHECK(capability_list, offsetof(NDIS_802_11_CAPABILITY, AuthenticationEncryptionSupported) == 16);
CHECK(capability_stride, sizeof(NDIS_802_11_AUTHENTICATION_ENCRYPTION) == 8);
#endif
