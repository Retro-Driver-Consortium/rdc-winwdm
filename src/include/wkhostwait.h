/* The words of WDMHOST.SYS's log line for a hosted driver that is loaded
 * later (design record 0190, section 6). HOSTCTL looks for them in the
 * installed image: an earlier host, which has them not, would start the
 * disks before Windows gives the drive letters.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKHOSTWAIT_H
#define WKHOSTWAIT_H
#define WK_EARLY_WAITS "waits until Windows has given the drive letters"
#endif
