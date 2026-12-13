/* The carrier's life cycle shared by WKN6.SYS and the x64 adopted-driver
 * stubs (design records 0121 and 0127, section 4.1); wkcarload.c says how a
 * driver builds it in.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKCARLOAD_H
#define WINWDM_WKCARLOAD_H

#include "../ndis/wkn6carrier.h"

/* The longest carrier name before "_wkc" (wkcarload.c, WkCarName), and the longest registry path. */
#define WKCAR_NAME_MAX 64
#define WKCAR_KEY_MAX 320
/* The longest service name: a registry key name. */
#define WKCAR_SERVICE_MAX 255

/* One carrier: zero before its first load. */
typedef struct WK_CARRIER {
    PUCHAR Base;                        /* the loaded carrier's image, while this start uses it */
    PDRIVER_OBJECT Object;              /* referenced while this start uses the carrier */
    WKN6_CARRIER Plan;
    WCHAR Key[WKCAR_KEY_MAX];           /* the service key, the route's own key with "_wkc" */
    WCHAR File[30 + WKCAR_NAME_MAX + 8];        /* \SystemRoot\System32\Drivers\<service>_wkc.sys */
    WCHAR DriverName[9 + WKCAR_NAME_MAX + 8];   /* \Driver\<service>_wkc */
    WCHAR Service[WKCAR_SERVICE_MAX + 1];       /* the route's own service name, kept in the key */
} WK_CARRIER;

#endif
