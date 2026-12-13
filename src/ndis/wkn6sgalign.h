/* Caller storage for a raw scatter-gather list (record 0119, hard-names
 * amendment): pointer alignment, 4 bytes on x86 and 8 on x64. The DDI
 * states none; a list embedded in caller storage may sit at a 4-byte
 * offset on x86.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6_SG_ALIGN_H
#define WINWDM_WKN6_SG_ALIGN_H

#define WK6_SG_LIST_ALIGNED(p) ((((ULONG_PTR)(p)) & (sizeof(PVOID) - 1)) == 0)

#endif
