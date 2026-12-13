/* XP x86 standard PC HAL vector numbers for the physical 8259 IRQs.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPPIC_H
#define WINWDM_WDXPPIC_H

/* XP SP3 standard PC HAL RVA 4ee0 adds 30h to the bus interrupt
 * level and subtracts the resulting vector from 4bh for IRQL.
 * The VMM backend exposes only the physical 16-line PIC subset.
 */
#define WK_XP_PIC_BASE 0x30UL
#define WK_XP_PIC_LINES 16UL

static __inline BOOLEAN WkXpPicVectors(ULONG vmmVersion)
{
    return vmmVersion >= 0x0400 && vmmVersion < 0x040a;
}

#endif
