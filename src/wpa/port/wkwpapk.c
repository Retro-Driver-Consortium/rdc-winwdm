/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#include "ntddndis.h"
#include "wkwpajoin.h"
#include <stddef.h>

/* driver_ndis.c builds NDIS_802_11_KEY itself (its own declaration, from
 * WDK 7.1's inc/api/ntddndis.h) and sets Length to 32 plus the key's length,
 * so the miniport reads KeyRSC at offset 24 and KeyMaterial at 32 only if this
 * compiler lays the structure out as the DDK's compilers do: a ULONGLONG
 * aligned to 8 inside a structure. The same member types, checked here, fail
 * the library's build where that is not so. */
typedef struct {
    ULONG Length;
    ULONG KeyIndex;
    ULONG KeyLength;
    UCHAR BSSID[6];
    ULONGLONG KeyRSC;
    UCHAR KeyMaterial[1];
} WKWPA_KEY_LAYOUT;
typedef char WkWpaKeyRscAt24[offsetof(WKWPA_KEY_LAYOUT, KeyRSC) == 24 ? 1 : -1];
typedef char WkWpaKeyMaterialAt32[offsetof(WKWPA_KEY_LAYOUT, KeyMaterial) == 32 ? 1 : -1];

char *PacketGetVersion(void) { return "WINWDM"; }

BOOLEAN PacketGetAdapterNames(PTSTR names, PULONG length)
{
    size_t dlen, needed;
    if (!length || !WkWpaPortChosen)
        return FALSE;
    dlen = os_strlen(WkWpaPortAdapter.Description);
    needed = sizeof(WKWPA_IFNAME) + 1 + dlen + 2;
    if (!names || *length < needed) {
        *length = (ULONG) needed;
        return FALSE;
    }
    os_memcpy(names, WKWPA_IFNAME, sizeof(WKWPA_IFNAME));
    ((char *) names)[sizeof(WKWPA_IFNAME)] = 0;
    os_memcpy((char *) names + sizeof(WKWPA_IFNAME) + 1,
              WkWpaPortAdapter.Description, dlen + 1);
    ((char *) names)[needed - 1] = 0;
    /* *length is left as the caller's buffer size: driver_ndis.c's parser
     * (wpa_driver_ndis_get_names) fails a list that ends at the length it
     * is given, as WinPcap's answer never does. */
    return TRUE;
}

/* Between the tries of a HOLDING whose binding's address is still asked. */
static void port_pause(void *ctx)
{
    (void) ctx;
    Sleep(50);
}

LPADAPTER PacketOpenAdapter(const char *name)
{
    unsigned long result;
    /* driver_ndis.c adds the historical Packet32 prefix when opening. */
    if (name && !os_strncmp(name, "\\Device\\NPF_", 12))
        name += 12;
    if (!name || os_strcmp(name, WKWPA_IFNAME) || !WkWpaPortChosen)
        return NULL;
    if (WkWpaPortReopening && WkWpaPortLink.Open)
        return (LPADAPTER) &WkWpaPortLink;
    if (WkWpaPortLink.Open)
        return NULL;
    result = WkWpaLinkOpen(&WkWpaPortLink, &WkWpaWin32Ops, NULL,
                           WkWpaPortAdapter.Number);
    WkWpaPortLink.Pause = port_pause;
    /* The XP family's door: the session made a held one, so that at each
     * return nothing is written to the binding it is given back until that
     * binding has been asked about (record 0036, section 3.11). */
    if (result == WKN_WPA_OK && WkWpaHolds()) {
        result = WkWpaLinkTakeHold(&WkWpaPortLink, WkWpaPortAdapter.Number);
        if (result != WKN_WPA_OK)
            WkWpaLinkClose(&WkWpaPortLink);
    }
    WkWpaPortLink.SetupOids = !(GetVersion() & 0x80000000UL);
    WkWpaPortInfo(result == WKN_WPA_DENIED ? WKWPA_INFO_DENIED : 0,
                  result == WKN_WPA_DENIED ? 0 : WKWPA_INFO_DENIED);
    return result == WKN_WPA_OK ? (LPADAPTER) &WkWpaPortLink : NULL;
}

void PacketCloseAdapter(LPADAPTER adapter)
{
    if (adapter && !WkWpaPortReopening)
        WkWpaLinkClose((WKWPA_LINK *) adapter);
}

BOOLEAN PacketRequest(LPADAPTER adapter, BOOLEAN set, PPACKET_OID_DATA oid)
{
    unsigned long result, done = 0, ndisStatus = 0;
    WKWPA_LINK *link = (WKWPA_LINK *) adapter;
    if (!link || !link->Open || !oid)
        return FALSE;
    if (set && oid->Oid == OID_802_3_MULTICAST_LIST)
        return TRUE;
    if (set) {
        result = WkWpaLinkSetStatus(link, oid->Oid, oid->Data, oid->Length, &ndisStatus);
        /* The network the adapter was asked to join, for STATUS. */
        if (oid->Oid == WKWPA_OID_802_11_SSID)
            WkWpaJoinTarget(oid->Data, oid->Length, WkWpaLinkSucceeded(result, ndisStatus));
    } else {
        result = WkWpaLinkQuery(link, oid->Oid, oid->Data, oid->Length,
                                &done, NULL, &ndisStatus);
        oid->Length = done;
    }
    return WkWpaLinkSucceeded(result, ndisStatus) ? TRUE : FALSE;
}
