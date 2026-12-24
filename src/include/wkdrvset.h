/* The one switch of installing drivers from RDC WinWDM Info and RDC INF
 * Converter on NT 3.1 to 4.0 (design record 0197): 1 on, 0 off. Off, Info,
 * the converter and the NT 3.x Setup show and place nothing of it.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_DRIVER_SETUP_ON
#define WK_DRIVER_SETUP_ON 1
#endif
#if WK_DRIVER_SETUP_ON && !defined(WK_DRIVER_SETUP)
#define WK_DRIVER_SETUP
#endif
