/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_XP_VIDEO_H
#define WK_VXD_XP_VIDEO_H

#include "wdxpmemory.h"
#include "wkcc.h"

/* Windows 95 DDK VMM.H, PC_INCR and PC_WRITEABLE. The VMM's ordinary
 * committed physical mapping has no documented cache selector. Inspect
 * the resulting PTEs before returning a mapping for the cached case. */
ULONG WK_CDECL WkVmmPageCommitPhys(ULONG page, ULONG count, ULONG frame, ULONG flags);
ULONG WK_CDECL WkVmmLinPageLock(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmLinPageUnLock(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmCopyPageTable(ULONG page, ULONG count, PULONG entry, ULONG flags);

static PVOID NTAPI WkVxdMapVideoDisplay(PHYSICAL_ADDRESS physical, SIZE_T bytes,
                                       MEMORY_CACHING_TYPE type)
{
    ULONG offset, pages, page, i;
    PVOID base;
    if (WkXpVideoCache((ULONG)type) != WK_VIDEO_WB || !WkXpVideoRange(physical, bytes))
        return NULL;
    offset = physical.LowPart & 4095UL;
    pages = ((offset + (ULONG)(bytes - 1)) >> 12) + 1;
    base = WkPlatReserve(pages);
    if (!base) return NULL;
    page = (ULONG)((ULONG_PTR)base >> 12);
    /* KERNEL.DOC requires _LinPageLock for interrupt-time access to
     * mappings from _PageCommitPhys. I/O space has that guarantee. */
    if (WkVmmPageCommitPhys(page, pages, physical.LowPart >> 12, 0x40020000UL)) {
        if (WkVmmLinPageLock(page, pages, 0)) {
            for (i = 0; i < pages; ++i) {
                ULONG entry;
                /* Require present, writable pages with PCD, PWT and PAT clear. */
                if (!WkVmmCopyPageTable(page + i, 1, &entry, 0) || (entry & 0x9bUL) != 3 ||
                    (entry >> 12) != (physical.LowPart >> 12) + i)
                    break;
            }
            if (i == pages) return (PUCHAR)base + offset;
            WkVmmLinPageUnLock(page, pages, 0);
        }
        WkPlatDecommit(base, pages);
    }
    WkPlatRelease(base);
    return NULL;
}

static BOOLEAN WkVxdReleaseVideoMapping(PVOID address, SIZE_T bytes)
{
    ULONG_PTR linear = (ULONG_PTR)address;
    ULONG pages;
    PVOID base;
    if (!address || linear > 0xffffffffUL || !bytes || bytes - 1 > 0xffffffffUL - linear)
        return FALSE;
    pages = (((linear & 4095UL) + (ULONG)(bytes - 1)) >> 12) + 1;
    base = (PVOID)(linear & ~(ULONG_PTR)4095UL);
    /* KERNEL.DOC requires the range to stay committed through unlock. */
    if (!WkVmmLinPageUnLock((ULONG)(linear >> 12), pages, 0))
        return FALSE;
    WkPlatDecommit(base, pages);
    WkPlatRelease(base);
    return TRUE;
}

PVOID NTAPI WkVxdMapTrackedVideo(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
VOID NTAPI WkVxdUnmapIoSpace(PVOID, SIZE_T);

#endif
