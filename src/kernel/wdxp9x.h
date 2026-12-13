/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_9X_H
#define WK_XP_9X_H

/* Windows 95 and 98 DDK VMM.H, MAXSHAREDLADDR and MINSYSTEMLADDR.
 * The shared application arena is also accessible at ring 3. */
#define WK_9X_SYSTEM_START 0xc0000000UL
#define WK_9X_HIGHEST_USER (WK_9X_SYSTEM_START - 1)
#define WK_9X_USER_PROBE   WK_9X_SYSTEM_START

#endif