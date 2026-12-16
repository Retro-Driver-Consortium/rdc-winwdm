/* Bounds checks for PE32 import walks.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKIMPWALK_H
#define WINWDM_WKIMPWALK_H

/* PE32 directory entries and strings must stay inside the mapped image. */
static __inline unsigned long Wk6ImportSlots(unsigned long bytes, unsigned long rva,
    unsigned long size, unsigned long stride)
{
    if (!rva || rva >= bytes || size > bytes - rva) return 0;
    return size / stride;
}

static __inline int Wk6ImportString(const unsigned char *image, unsigned long bytes,
    unsigned long rva, unsigned long prefix)
{
    if (rva >= bytes || prefix >= bytes - rva) return 0;
    for (rva += prefix; rva < bytes; ++rva) if (!image[rva]) return 1;
    return 0;
}

#endif
