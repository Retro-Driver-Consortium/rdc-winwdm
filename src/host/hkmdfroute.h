/* NT 3.1 to 4.0 hosted KMDF route (record 0101, sections 9 and 11).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HKMDFROUTE_H
#define WINWDM_HKMDFROUTE_H
#include "../kmdf/wkwdfboot.h"
extern int WhKmdfBootRoute;
VOID WhKmdfRouteStart(VOID);
VOID WhKmdfRoutePublish(VOID);
VOID WhKmdfRouteRefused(NTSTATUS status);
NTSTATUS WhKmdfOwnPath(BOOLEAN library, PWSTR path, ULONG capacity);
NTSTATUS WhKmdfOwnVerify(BOOLEAN library, const VOID *file, ULONG size);
#endif
