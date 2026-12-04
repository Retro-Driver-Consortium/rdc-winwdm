/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_PACKET32_H
#define WINWDM_PACKET32_H
#include <windows.h>
struct _ADAPTER;
typedef struct _ADAPTER *LPADAPTER;
typedef struct {
    ULONG Oid;
    ULONG Length;
    UCHAR Data[1];
} PACKET_OID_DATA, *PPACKET_OID_DATA;
char *PacketGetVersion(void);
BOOLEAN PacketGetAdapterNames(PTSTR names, PULONG length);
LPADAPTER PacketOpenAdapter(const char *name);
void PacketCloseAdapter(LPADAPTER adapter);
BOOLEAN PacketRequest(LPADAPTER adapter, BOOLEAN set, PPACKET_OID_DATA oid);
#endif
