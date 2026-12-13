/* Shared native adopted-driver route election (record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFCLIENT_H
#define WINWDM_WKWDFCLIENT_H
#include "wkwdfboot.h"

VOID WkWdfLogDecision(PCWSTR step, NTSTATUS status);
NTSTATUS WkWdfChoosePair(int *pair, WK_WDFH_V1 *table);
BOOLEAN WkWdfMicrosoftLibrary(PUNICODE_STRING path);
#endif
