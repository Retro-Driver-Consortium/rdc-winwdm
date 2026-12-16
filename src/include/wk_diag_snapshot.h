/* WKW120.VXD event log control payload (record 0145).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_DIAG_SNAPSHOT_H
#define WK_DIAG_SNAPSHOT_H

/* Include the platform declarations of ULONG, USHORT and UCHAR first. */
#include "wk_evlog.h"

#define WK_LOG_EVENTS          0x83372C18UL
#define WK_DIAG_VERSION 1U

typedef struct {
    ULONG cbSize, Version;
    WK_EVLOG_REPLY Header;
    WK_EVLOG_RECORD Records[WK_EVLOG_CAPACITY];
} WK_DIAG_VXD_EVENTS;

typedef char WkDiagVxdEventsSize[sizeof(ULONG) != 4 ||
    sizeof(WK_DIAG_VXD_EVENTS) == 8228 ? 1 : -1];

#endif
