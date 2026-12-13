/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdxpmdlcache.h"

/* Windows 95 DDK KERNEL.DOC, _PageReserve, _PageCommitPhys,
 * _LinPageLock and _PageFree. The VMM owns the reservation and its
 * page tables. Only locked MDLs with verifiable write-back system
 * backing can use this provider. CommitPhys does not select cache.
 * Keep the span within _CopyPageTable's page-number limit (VMM.VXD,
 * 98 FE 1:074bf, 98 SE 1:074ef, Me 1:0edd2). */
static BOOLEAN reserveMapping(W120A_MAPPING *record)
{
    ULONG count = (ULONG)((record->Bytes + PAGE_SIZE - 1) / PAGE_SIZE);
    ULONG linear = record->Pages->Reserve(0x80080000UL, count, 8);
    if (!linear || linear == 0xffffffffUL) return FALSE;
    if (linear < 0xc0000000UL || linear > 0xffbff000UL || (linear & (PAGE_SIZE - 1)) ||
        count > (0xffbff000UL - linear) / PAGE_SIZE + 1) {
        record->Pages->Free(linear, 0);
        return FALSE;
    }
    record->Linear = linear;
    return TRUE;
}

#define WK_W120_LIVE_MDL_ALIAS 0xe1200001UL
#define WK_W120_ALIAS_ROLLBACK 1
#define WK_W120_ALIAS_UNMAP    2
#define WK_W120_ALIAS_UNMAP_HIGH_IRQL 3
#define WK_W120_ALIAS_MISSING_SERVICE 4

/* With an absent PDE, _CopyPageTable writes a zero entry and returns
 * failure (VMM.VXD, 98 FE 1:07560, 98 SE 1:07590, Me 1:0ee52).
 * A failure without an entry cannot prove absence. */
static BOOLEAN aliasAbsent(const W120A_MAPPING *record, ULONG page, PULONG entry)
{
    *entry = 0xffffffffUL;
    if (!record->Query(page, 1, entry, 0))
        return *entry == 0;
    return !(*entry & 1);
}

static VOID clearReservation(W120A_MAPPING *record, ULONG count, ULONG step)
{
    ULONG page = record->Linear / PAGE_SIZE;
    ULONG end = page + count;
    ULONG retry, entry;

    /* Returning an MDL is safe only after every alias is gone. Check
     * the callbacks before starting teardown so it cannot stop halfway. */
    if ((count && (!record->Query || (record->Pages->Missing & WK_9X_SLOT_QUERY))) ||
        ((count || record->Committed) &&
         (!record->Pages->Decommit || (record->Pages->Missing & WK_9X_SLOT_DECOMMIT))) ||
        (record->Locked && (!record->Pages->Unlock || (record->Pages->Missing & WK_9X_SLOT_UNLOCK))))
        KeBugCheckEx(WK_W120_LIVE_MDL_ALIAS, record->Linear, page,
                     WK_W120_ALIAS_MISSING_SERVICE, 0);

    if (record->Locked) {
        /* FE _LinPageUnLock failures at 1:04f14..1:04f5c are
         * argument checks before any change. Retry once. If it still
         * fails, verify absence without decommitting a locked alias. */
        if (record->Pages->Unlock(page, record->Committed, 0) ||
            record->Pages->Unlock(page, record->Committed, 0))
            record->Locked = FALSE;
        else
            DbgPrint("WKW120: reserved mapping unlock failed at %08lx\n", record->Linear);
    }
    if (!record->Locked && record->Committed)
        record->Pages->Decommit(page, record->Committed, 0);

    /* VMM.VXD _PageDecommit reloads CR3 synchronously before returning
     * success (98 FE/SE 14:01810, Me 7:01795). FE/SE failures at
     * 14:017a9 and 14:017b6 precede any PTE change. Verify the PTEs
     * regardless of the service results and retry only unresolved pages. */
    while (page < end) {
        if (aliasAbsent(record, page, &entry)) {
            ++page;
            continue;
        }
        retry = page++;
        while (page < end && !aliasAbsent(record, page, &entry))
            ++page;
        if (!record->Locked)
            record->Pages->Decommit(retry, page - retry, 0);
        for (; retry < page; ++retry)
            if (!aliasAbsent(record, retry, &entry))
                KeBugCheckEx(WK_W120_LIVE_MDL_ALIAS, record->Linear, retry, step, entry);
    }
    record->Committed = 0;
    record->Locked = FALSE;
}

static BOOLEAN cachedFrame(WK_W120_COPY_PTES query, ULONG page, PFN_NUMBER frame)
{
    ULONG entry;
    return query(page, 1, &entry, 0) && WkXpMdlWbEntry(entry, frame);
}

static PVOID populateReservation(W120A_MAPPING *record, PMDL mdl)
{
    ULONG_PTR start = (ULONG_PTR)mdl->StartVa;
    ULONG count = WkXpMdlFrameCount(mdl), target, i;
    ULONG_PTR nativeVa = (ULONG_PTR)mdl->MappedSystemVa;
    BOOLEAN owned = (BOOLEAN)(WkW120OwnedMdlPage(mdl, 0) != NULL);
    PPFN_NUMBER frames = (PPFN_NUMBER)(mdl + 1);
    /* A locked page can be in the VMM shared arena as well as the
     * system arena (Windows 95 DDK KERNEL.DOC, PageReserve). Both have
     * stable linear addresses across VM switches. Confirm the PFNs. */
    if (!count || !(mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_PARTIAL)) ||
        (mdl->MdlFlags & (MDL_IO_SPACE | MDL_PARTIAL_HAS_BEEN_MAPPED |
                         MDL_PARENT_MAPPED_SYSTEM_VA)) ||
        (!owned && start < 0x80000000UL) || start > 0xffffffffUL ||
        (start & (PAGE_SIZE - 1)) ||
        mdl->ByteCount - 1 + mdl->ByteOffset > 0xffffffffUL - start)
        return NULL;
    /* A native lock can report the original system VA as its mapping.
     * A distinct mapping is still owned by its original mapper. */
    if ((mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) &&
        (owned || (nativeVa && nativeVa != start && nativeVa != start + mdl->ByteOffset)))
        return NULL;
    if (count > (record->Bytes + PAGE_SIZE - 1) / PAGE_SIZE)
        return NULL;
    target = record->Linear / PAGE_SIZE;
    for (i = 0; i < count; ++i) {
        ULONG_PTR address = owned ? (ULONG_PTR)WkW120OwnedMdlPage(mdl, i) : start + i * PAGE_SIZE;
        if (address < 0x80000000UL || address > 0xffffffffUL ||
            !cachedFrame(record->Query, (ULONG)(address / PAGE_SIZE), frames[i]))
            return NULL;
    }
    for (i = 0; i < count; ++i) {
        if (!record->Pages->CommitPhys(target + i, 1, (ULONG)frames[i], 0x20000UL))
            break;
        ++record->Committed;
    }
    if (i < count) {
        /* Include the failed commit's page in the verification. */
        count = i + 1;
        goto rollback;
    }
    if (!record->Pages->Lock(target, count, 0)) goto rollback;
    record->Locked = TRUE;
    for (i = 0; i < count; ++i) {
        ULONG entry;
        if (!record->Query(target + i, 1, &entry, 0) ||
            !WkXpMdlWbEntry(entry, frames[i]) || (entry & 6) != 2)
            goto rollback;
    }

    record->OriginalVa = mdl->MappedSystemVa;
    record->OriginalFlags = mdl->MdlFlags;
    mdl->MappedSystemVa = (PVOID)(ULONG_PTR)(record->Linear + mdl->ByteOffset);
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    if (mdl->MdlFlags & MDL_PARTIAL) mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
    return mdl->MappedSystemVa;

rollback:
    clearReservation(record, count, WK_W120_ALIAS_ROLLBACK);
    return NULL;
}
