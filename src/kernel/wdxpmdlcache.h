/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPMDLCACHE_H
#define WINWDM_WDXPMDLCACHE_H

/* Windows 2000 DDK wdm.h: the PFN array follows the MDL header.
 * XP SP3 maps with the established PFN cache type (RVA 178f4).
 * A VMM source PTE with the same PFN is our witness for WB backing. */
static __inline ULONG WkXpMdlSpanFrameCount(PMDL mdl)
{
    ULONG last;
    if (!mdl->ByteCount || mdl->ByteOffset >= 4096 ||
        mdl->ByteCount - 1 > 0xffffffffUL - mdl->ByteOffset)
        return 0;
    last = mdl->ByteCount - 1 + mdl->ByteOffset;
    return (last >> 12) + 1;
}

/* Require a representable lower bound before walking an inline array.
 * A wrapped Size is indistinguishable from a short allocation here. */
static __inline ULONG WkXpMdlFrameCount(PMDL mdl)
{
    ULONG count = WkXpMdlSpanFrameCount(mdl);
    if (!count || sizeof(*mdl) + count * sizeof(PFN_NUMBER) > (ULONG)(USHORT)mdl->Size)
        return 0;
    return count;
}

static __inline BOOLEAN WkXpMdlWbEntry(ULONG entry, PFN_NUMBER frame)
{
    /* A 4 KB PTE: present, PCD/PWT/PAT clear. */
    return (entry & 0x99UL) == 1 && (entry >> 12) == frame;
}

#endif
