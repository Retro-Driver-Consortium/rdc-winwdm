/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_plat31.h"
#include "wkcc.h"

ULONGLONG WK_CDECL WkVmmFreePageCounts(ULONG flags);
ULONG WK_CDECL WkVmmPageCommit(ULONG page, ULONG pages, ULONG pager, ULONG data, ULONG flags);
int WkSehActive(void);
VOID NTAPI WkExRaiseStatus(unsigned long status);

typedef struct WK_PRIORITY_BLOCK {
    struct WK_PRIORITY_BLOCK *Next;
    PVOID Address;
    SIZE_T Bytes;
    ULONG Tag;
    PVOID GuardReservation;
} WK_PRIORITY_BLOCK;

static WK_PRIORITY_BLOCK *priorityBlocks;

/* Win95 DDK VMM.H: _PageCommit with PD_FIXEDZERO and PC_WRITEABLE.
 * Only the data page is committed. Keep the guard and allocation
 * metadata outside the caller's accessible page. */
static WK_PRIORITY_BLOCK *allocateGuarded(SIZE_T bytes, ULONG alignment, BOOLEAN underrun)
{
    WK_PRIORITY_BLOCK *block = WkPoolAllocate(sizeof(*block));
    PUCHAR reservation, page;
    if (!block) return NULL;
    reservation = WkPlatReserve(2);
    if (!reservation) {
        WkPoolFree(block);
        return NULL;
    }
    page = reservation + (underrun ? PAGE_SIZE : 0);
    if (!WkVmmPageCommit((ULONG)((ULONG_PTR)page >> 12), 1, 3, 0, 0x00020008UL)) {
        WkPlatRelease(reservation);
        WkPoolFree(block);
        return NULL;
    }
    block->GuardReservation = reservation;
    block->Address = underrun ? page : page + ((PAGE_SIZE - bytes) & ~(SIZE_T)(alignment - 1));
    return block;
}

/* XP DDK wdm.h:7797-7857. Use owned special pool for sub-page and
 * single-page allocations at passive level, with ordinary pool as the
 * fallback. VMM KERNEL.DOC, _GetFreePageCount, returns the available
 * lockable count in EDX; EAX counts only free-list pages. */
PVOID NTAPI WkVxdAllocatePriorityPool(POOL_TYPE type, SIZE_T bytes, ULONG tag, ULONG priority)
{
    ULONG pool = (ULONG)type & ~0x110UL;
    ULONG tier = priority & ~0x9UL;
    ULONG reserve, alignment, total, token, available;
    ULONG_PTR start, address;
    WK_PRIORITY_BLOCK *block;

    if (WkIrql > DISPATCH_LEVEL || ((pool & 1) && WkIrql > APC_LEVEL) ||
        pool > 6 || pool == 3 || !bytes || bytes > 0x7fffffffUL - PAGE_SIZE - sizeof(*block) ||
        (tier != 0 && tier != 16 && tier != 32) || (priority & 9) == 1)
        return NULL;

    /* A sub-page allocation cannot cross a page boundary. Large blocks
     * begin on a page boundary. Keep the tracking header at the raw base. */
    alignment = bytes >= PAGE_SIZE ? PAGE_SIZE : (pool >= 4 ? 64 : 8);
    total = (ULONG)bytes + (ULONG)sizeof(*block) +
        (bytes >= PAGE_SIZE ? PAGE_SIZE - 1 : (ULONG)bytes + alignment - 1);
    reserve = tier == 0 ? 16 : (tier == 16 ? 4 : 0);
    available = reserve ? (ULONG)(WkVmmFreePageCounts(0) >> 32) : 0;
    if (!reserve || available >= reserve + ((total + PAGE_SIZE - 1) / PAGE_SIZE)) {
        block = NULL;
        if ((priority & 8) && pool == NonPagedPool && bytes <= PAGE_SIZE &&
            WkIrql == PASSIVE_LEVEL && WkPlatKind() == WK_PLATFORM_95 &&
            (!reserve || available > reserve))
            block = allocateGuarded(bytes, alignment, (BOOLEAN)(priority & 1));
        if (!block) {
            block = WkPoolAllocate(total);
            if (block) {
                start = (ULONG_PTR)(block + 1);
                address = (start + alignment - 1) & ~(ULONG_PTR)(alignment - 1);
                if (bytes < PAGE_SIZE && (address & (PAGE_SIZE - 1)) + bytes > PAGE_SIZE)
                    address = (address + PAGE_SIZE - 1) & ~(ULONG_PTR)(PAGE_SIZE - 1);
                block->Address = (PVOID)address;
                block->GuardReservation = NULL;
            }
        }
        if (block) {
            block->Bytes = bytes;
            block->Tag = tag;
            token = WkPlatDisable();
            block->Next = priorityBlocks;
            priorityBlocks = block;
            WkPlatRestore(token);
            return block->Address;
        }
    }
    if (((ULONG)type & 16) && WkSehActive()) WkExRaiseStatus(STATUS_INSUFFICIENT_RESOURCES);
    return NULL;
}

/* Caller holds the uniprocessor memory ledger lock through the page query. */
BOOLEAN WkVxdPriorityPoolContains(ULONG_PTR address)
{
    WK_PRIORITY_BLOCK *block;
    for (block = priorityBlocks; block; block = block->Next)
        if (address >= (ULONG_PTR)block->Address && address - (ULONG_PTR)block->Address < block->Bytes)
            return TRUE;
    return FALSE;
}

BOOLEAN WkVxdFreePriorityPool(PVOID address, ULONG tag, BOOLEAN tagged)
{
    WK_PRIORITY_BLOCK **link, *block = NULL;
    BOOLEAN mismatch = FALSE;
    ULONG token = WkPlatDisable();
    for (link = &priorityBlocks; *link; link = &(*link)->Next)
        if ((*link)->Address == address) {
            block = *link;
            mismatch = tagged && tag != block->Tag;
            if (!mismatch) {
                *link = block->Next;
                WkSchedForgetMutants(address, block->Bytes);
            }
            break;
        }
    WkPlatRestore(token);
    if (mismatch) WkPlatDebug("WINWDM: priority pool free with the wrong tag\r\n");
    else if (block) {
        if (block->GuardReservation) WkPlatRelease(block->GuardReservation);
        WkPoolFree(block);
    }
    return (BOOLEAN)(block != NULL);
}
