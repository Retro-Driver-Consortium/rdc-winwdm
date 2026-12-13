/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6_ROUTE_A_H
#define WINWDM_WKN6_ROUTE_A_H

/* Private join with WKNDIS.SYS. No NDIS 6 handle crosses the NDIS 5 API. */
typedef struct WK_ROUTE_A_CALLBACKS {
    VOID (*BeforeDrain)(PVOID, BOOLEAN);
    VOID (*Stop)(PVOID);
    WKN_STATUS (*Add)(PDRIVER_OBJECT, PDEVICE_OBJECT);
    VOID (*Remove)(PDRIVER_OBJECT, PDEVICE_OBJECT);
} WK_ROUTE_A_CALLBACKS;

typedef struct WK_ROUTE_A_HOST {
    VOID (*Prepare)(PVOID, const WK_ROUTE_A_CALLBACKS *);
    VOID (*Withdraw)(PVOID, VOID (*)(PVOID), PVOID);
    VOID (*Release)(PVOID);
    BOOLEAN (*OwnsDevice)(PVOID, PDEVICE_OBJECT);
    BOOLEAN (*DispatchNode)(PDEVICE_OBJECT, PIRP, NTSTATUS *);
    WKN_STATUS (*OpenDriverKey)(PUNICODE_STRING, PVOID *);
    VOID (NTAPI *IndicateReceivePacket)(PVOID, WKN_PACKET **, UINT);
    WKN_PACKET *(*ReceivePacket)(PVOID, ULONG, WKN_STATUS);
    VOID (*FreePacket)(WKN_PACKET *);
    unsigned (*Version)(void);
} WK_ROUTE_A_HOST;

typedef const WK_ROUTE_A_HOST *(NTAPI *WK_ROUTE_A_QUERY)(void);
typedef VOID (NTAPI *WK_ROUTE_A_REQUEST_RESET)(PVOID);

#endif
