/* Resident legacy NT address limits for the standard x86 split.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_HXPDATA_H
#define WH_HXPDATA_H

/* Windows 2000 DDK ntddk.h:6049-6051. A user-mode probe uses the
 * first byte of the guard region; the highest user address is inclusive. */
static const ULONG hostUserProbeAddress = 0x7fff0000;
static PVOID const hostHighestUserAddress = (PVOID)0x7ffeffff;

#endif
