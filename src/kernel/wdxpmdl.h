/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXP_MDL_H
#define WK_WDXP_MDL_H

/* XP SP3 RVA 0x5f62e and 0x5f751: stop before the end and release
 * passed ordinary locks immediately. A foreign lock cannot be partially
 * released. A reservation owner can retain its original VA separately. */
static NTSTATUS WkXpAdvanceMdlSpan(PMDL mdl, ULONG bytes, BOOLEAN ownedMapping,
                                  BOOLEAN ownedAllocation)
{
    ULONG offset, passed, count, pages, i;
    PPFN_NUMBER frames;
    if (bytes >= mdl->ByteCount) return STATUS_INVALID_PARAMETER_2;
    if (!bytes) return STATUS_SUCCESS;
    if (!ownedMapping && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)) return STATUS_NOT_SUPPORTED;
    offset = mdl->ByteOffset + bytes;
    passed = offset / PAGE_SIZE;
    if (passed && !ownedAllocation && (mdl->MdlFlags & MDL_PAGES_LOCKED) &&
        !(mdl->MdlFlags & (MDL_PARTIAL | MDL_SOURCE_IS_NONPAGED_POOL)))
        return STATUS_NOT_SUPPORTED;
    count = mdl->ByteCount - bytes;
    pages = ((offset & (PAGE_SIZE - 1)) + count + PAGE_SIZE - 1) / PAGE_SIZE;
    frames = (PPFN_NUMBER)(mdl + 1);
    for (i = 0; i < pages; ++i) frames[i] = frames[i + passed];
    mdl->StartVa = (PUCHAR)mdl->StartVa + passed * PAGE_SIZE;
    mdl->ByteOffset = offset & (PAGE_SIZE - 1);
    mdl->ByteCount = count;
    /* XP SP3 RVA 0x5f67f and 0x5f6db: an inherited or pool VA stays put. */
    if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)
        mdl->MappedSystemVa = (PUCHAR)mdl->MappedSystemVa + bytes;
    return STATUS_SUCCESS;
}

#endif
