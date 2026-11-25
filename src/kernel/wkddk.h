/* Names the kernel sources take from a DDK later than the Windows 2000 DDK,
 * which the MSVC build compiles against (design record 0028, section 6):
 * each defined here only when the DDK has not, with the value WDK 7.1 gives
 * it (inc/ddk/wdm.h). Included after the DDK's own headers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_DDK_H
#define WK_DDK_H

#ifndef STATUS_CONTINUE_COMPLETION
#define STATUS_CONTINUE_COMPLETION STATUS_SUCCESS
#endif

#endif
