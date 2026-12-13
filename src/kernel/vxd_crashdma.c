/* Resident map-register storage for normal DMA and hosted bug checks.
 * XP DDK ntddk.h, HalAllocateCrashDumpRegisters; XP SP3 PC HAL 0x80013492.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_crashdma.h"

static PUCHAR arena;
static ULONG arenaPhysical;
static ULONG busy, active;
static BOOLEAN frozen;
static PVOID crashOwner;
static ULONG crashCount, crashStart;

VOID WkDmaReserveStart(VOID)
{
    if (!arena)
        arena = WkContiguousAllocateBoundary(WK_DMA_RESERVE * WK_DMA_PAGE, 0xffffffUL,
                                              0x20000UL, &arenaPhysical);
}

VOID WkDmaReserveStop(VOID)
{
    if (arena && !busy && !frozen) {
        WkContiguousFree(arena);
        arena = NULL;
    }
}

BOOLEAN WkDmaCrashReady(VOID)
{
    return arena != NULL;
}

VOID WkDmaCrashEnter(VOID)
{
    /* The caller has stopped normal dispatch and masked interrupts. */
    frozen = TRUE;
}

BOOLEAN WkDmaCrashed(VOID)
{
    return frozen;
}

/* The adapter serializes these operations on the VMM's single processor. */
PVOID WkDmaReserveRun(ULONG count, ULONG boundary, PULONG physical)
{
    ULONG i, mask, token;
    PVOID result = NULL;
    if (!count || count > WK_DMA_RESERVE) return NULL;
    token = WkPlatDisable();
    if (!arena || frozen) goto done;
    mask = count == WK_DMA_RESERVE ? 0xffffffffUL : (1UL << count) - 1;
    for (i = 0; i <= WK_DMA_RESERVE - count; ++i) {
        ULONG address = arenaPhysical + i * WK_DMA_PAGE;
        if ((busy & (mask << i)) ||
            (boundary && (address & (boundary - 1)) + count * WK_DMA_PAGE > boundary))
            continue;
        busy |= mask << i;
        *physical = address;
        result = arena + i * WK_DMA_PAGE;
        break;
    }
done:
    WkPlatRestore(token);
    return result;
}

VOID WkDmaSetPageActive(PVOID page, BOOLEAN inFlight)
{
    ULONG_PTR delta = (ULONG_PTR)page - (ULONG_PTR)arena;
    if (arena && delta < WK_DMA_RESERVE * WK_DMA_PAGE) {
        ULONG bit = 1UL << (delta / WK_DMA_PAGE);
        ULONG token = WkPlatDisable();
        if (inFlight) active |= bit;
        else active &= ~bit;
        WkPlatRestore(token);
    }
}

VOID WkDmaReturnRun(PVOID page, ULONG count)
{
    ULONG_PTR delta = (ULONG_PTR)page - (ULONG_PTR)arena;
    ULONG token = WkPlatDisable();
    BOOLEAN release = FALSE;
    if (!frozen) {
        if (arena && delta < WK_DMA_RESERVE * WK_DMA_PAGE) {
            ULONG first = (ULONG)(delta / WK_DMA_PAGE);
            if (!(delta & (WK_DMA_PAGE - 1)) && count && count <= WK_DMA_RESERVE - first) {
                ULONG mask = count == WK_DMA_RESERVE ? 0xffffffffUL : (1UL << count) - 1;
                mask <<= first;
                active &= ~mask;
                busy &= ~mask;
            }
        } else
            release = TRUE;
    }
    WkPlatRestore(token);
    if (release) WkContiguousFree(page);
}

VOID WkDmaReturnPage(PVOID page)
{
    WkDmaReturnRun(page, 1);
}

BOOLEAN WkDmaFindCrashRun(ULONG occupied, ULONG inFlight, ULONG count, PULONG start)
{
    ULONG i, run = 0, mask;
    if (!count || count > WK_DMA_RESERVE) return FALSE;
    for (i = 0; i < WK_DMA_RESERVE; ++i) {
        if (occupied & (1UL << i)) run = 0;
        else if (++run == count) {
            *start = i + 1 - count;
            return TRUE;
        }
    }
    /* The pool base is the XP fallback for occupied, quiesced slots.
     * A stopped CPU does not stop an outstanding bus-master DMA. */
    mask = count == WK_DMA_RESERVE ? 0xffffffffUL : (1UL << count) - 1;
    if (inFlight & mask) return FALSE;
    *start = 0;
    return TRUE;
}

PVOID WkDmaCrashReserve(PVOID owner, ULONG count, PULONG physical)
{
    if (!frozen || !arena || !owner || !count || count > WK_DMA_RESERVE)
        return NULL;
    if (crashOwner && (owner != crashOwner || count != crashCount))
        return NULL;
    if (!crashOwner) {
        if (!WkDmaFindCrashRun(busy, active, count, &crashStart)) return NULL;
        crashOwner = owner;
        crashCount = count;
    }
    *physical = arenaPhysical + crashStart * WK_DMA_PAGE;
    return arena + crashStart * WK_DMA_PAGE;
}
