/* Diagnostic control payloads (record 0145).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_DIAG_SNAPSHOT_H
#define WK_DIAG_SNAPSHOT_H

/* Include the platform declarations of ULONG, USHORT and UCHAR first. */
#include "wk_evlog.h"

#define WH_IOCTL_NDIS_SNAPSHOT 0x00226448UL
#define WK_GATE_NDIS_SNAPSHOT  0x83372844UL
#define WK51_DIAG_BASE         0x833A2400UL
#define WK51_DIAG_SNAPSHOT     WK51_DIAG_BASE
#define IOCTL_WKN_NDIS_SNAPSHOT  0x00126400UL
#define IOCTL_WK51_NDIS_SNAPSHOT 0x00126404UL
#define WK_LOG_EVENTS          0x83372C18UL

#define WK_DIAG_VERSION 1U
#define WK_DIAG_ROWS 64U

#define WK_DIAG_OIDS        0x01U
#define WK_DIAG_ASSOCIATION 0x02U
#define WK_DIAG_BSS_COUNT   0x04U
#define WK_DIAG_BSS_AGE     0x08U
#define WK_DIAG_SCAN_CACHE  0x10U
#define WK_DIAG_SCAN_LINK   0x20U
#define WK_DIAG_VALID       0x3fU

enum { WK_DIAG_ROUTE_A = 1, WK_DIAG_ROUTE_B, WK_DIAG_ROUTE_2000, WK_DIAG_ROUTE_C };
enum { WK_DIAG_WKN6 = 1, WK_DIAG_WKN51, WK_DIAG_HOSTED };
enum { WK_DIAG_STARTING = 1, WK_DIAG_RUNNING, WK_DIAG_STOPPING, WK_DIAG_STOPPED, WK_DIAG_FAILED };
enum { WK_DIAG_DISCONNECTED = 1, WK_DIAG_CONNECTING, WK_DIAG_CONNECTED };

/* The adapter wire fields are DWORDs even in LP64 host fixtures. */
typedef unsigned int WK_DIAG_U32;

typedef struct {
    WK_DIAG_U32 cbSize, Version;
} WK_DIAG_REQUEST;

typedef struct {
    WK_DIAG_U32 Ordinal, Route, Provider, Lifecycle, Valid;
    WK_DIAG_U32 OidSubmitted, OidFailed, Association, BssCount, BssAgeMs;
    WK_DIAG_U32 ScanCacheFresh, ScanLinkActive;
} WK_DIAG_ROW;

typedef struct {
    WK_DIAG_U32 cbSize, Version, Count, Omitted;
    WK_DIAG_ROW Rows[WK_DIAG_ROWS];
} WK_DIAG_REPLY;

typedef struct {
    ULONG cbSize, Version;
    WK_EVLOG_REPLY Header;
    WK_EVLOG_RECORD Records[WK_EVLOG_CAPACITY];
} WK_DIAG_VXD_EVENTS;

typedef char WkDiagRequestSize[sizeof(WK_DIAG_REQUEST) == 8 ? 1 : -1];
typedef char WkDiagRowSize[sizeof(WK_DIAG_ROW) == 48 ? 1 : -1];
typedef char WkDiagReplySize[sizeof(WK_DIAG_REPLY) == 3088 ? 1 : -1];
/* The LP64 adapter test shim also declares the event types, but only the
 * real DWORD builds encode the event wire format. */
typedef char WkDiagVxdEventsSize[sizeof(ULONG) != 4 ||
    sizeof(WK_DIAG_VXD_EVENTS) == 8228 ? 1 : -1];

#endif
