/* Legacy NT stand-ins for the WDM 6.00 processor and power host test.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2A_TEST_HOST_H
#define WH_COV2A_TEST_HOST_H

#include "wkw120_host/ntddk.h"

typedef NTSTATUS *PNTSTATUS;
typedef ULONG LOGICAL;
typedef struct { PDEVICE_OBJECT Pdo; } WH_NODE;

WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device);
VOID WhNodeRelease(WH_NODE *node);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
VOID WhFree(PVOID block);
LONG WhInterlockedAdd(volatile LONG *value, LONG add);

#endif
