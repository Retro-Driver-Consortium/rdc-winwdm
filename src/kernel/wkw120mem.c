/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkddk.h"
#ifdef WKW120_TEST_HOOKS
PVOID NTAPI MmMapIoSpace(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE cache);
VOID NTAPI MmUnmapIoSpace(PVOID address, SIZE_T bytes);
#endif
#include "wdxpmemory.h"
#include "wkcc.h"
#include "wdxp9xpages.h"
#ifdef WK_W120_THREAD_CANDIDATE
#include "wkw120thprint.h"
#endif

static WK_W120_COPY_PTES w120CopyPtes;
static const WK_XP_9X_PAGES *w120PageServices;
static const WK_XP_9X_PAGES *w120MdlPages;
static BOOLEAN w120DirectPageQuery;
static ULONG w120MdlGeneration = 1;

#ifdef WKW120_TEST_HOOKS
VOID WkW120TestResetPageServices(VOID)
{
    w120CopyPtes = NULL;
    w120PageServices = w120MdlPages = NULL;
    w120DirectPageQuery = FALSE;
}
#endif

typedef struct W120_FIXED {
    struct W120_FIXED *Next;
    ULONG Base;
    SIZE_T Bytes;
    const WK_XP_9X_PAGES *Pages;
    BOOLEAN Contiguous;
} W120_FIXED;

static W120_FIXED *fixedBlocks;
static KSPIN_LOCK fixedLock;
static BOOLEAN fixedLockInitialized;

#ifdef WK_XP_MEMORY_TEST
ULONG_PTR WkTestVmmPageTables(const volatile ULONG **directory,
                            const volatile ULONG **tables);
#endif

/* VMM's 32-bit recursive window, described in Windows 95 System
 * Programming Secrets, "Page Tables and Global Memory". The supplement
 * selects this form only on 98 SE and Me. NT's window differs. */
static BOOLEAN w120PageViews(const volatile ULONG **directory,
                             const volatile ULONG **tables)
{
    ULONG_PTR root;
    ULONG self;

    /* Windows 98 DDK VMM.H and Windows 95 DDK KERNEL.DOC:
     * _CopyPageTable accepts the whole linear page-number range, fails
     * on an absent PDE and does not fault the target page in. Verify
     * that the directory view is present and maps CR3 before using it. */
    if (!w120CopyPtes || !w120CopyPtes(0xffbfeUL, 1, &self, 0))
        return FALSE;
#ifdef WK_XP_MEMORY_TEST
    root = WkTestVmmPageTables(directory, tables);
#else
    *directory = (const volatile ULONG *)0xffbfe000UL;
    *tables = (const volatile ULONG *)0xff800000UL;
#ifdef _MSC_VER
    __asm { mov eax, cr3 }
    __asm { mov root, eax }
#else
    __asm__ volatile ("mov %%cr3, %0" : "=r"(root));
#endif
#endif
    return WkVmmRecursiveDirectory32(self, (ULONG)root) && *directory && *tables &&
        WkVmmRecursiveDirectory32((*directory)[WK_VMM_RECURSIVE_SLOT], (ULONG)root);
}

ULONG NTAPI WkW120QualifyPageQuery(WK_W120_COPY_PTES copyPtes)
{
    const volatile ULONG *directory, *tables;
    w120CopyPtes = copyPtes;
    w120DirectPageQuery = w120PageViews(&directory, &tables);
    return w120DirectPageQuery;
}

ULONG NTAPI WkW120SetPageServices(const WK_XP_9X_PAGES *services)
{
    const WK_XP_9X_PAGES *previous = w120MdlPages;
    if (!services || !w120CopyPtes || !services->Reserve || !services->Commit || !services->Free) {
        /* Live aliases keep being retired through the services stored in their record. */
        w120MdlPages = w120PageServices = NULL;
        if (previous) ++w120MdlGeneration;
        return FALSE;
    }
    if (w120DirectPageQuery && !fixedLockInitialized) {
        KeInitializeSpinLock(&fixedLock);
        fixedLockInitialized = TRUE;
    }
    w120MdlPages = services->CommitPhys && services->Decommit && services->Lock &&
        services->Unlock ? services : NULL;
    if (previous && !w120MdlPages) ++w120MdlGeneration;
    w120PageServices = w120DirectPageQuery ? services : NULL;
    return w120PageServices != NULL;
}

#ifdef WK_W120_THREAD_CANDIDATE
int WK_CDECL WkW120ReadThreadPrint(WK_W120_THREAD_WORD address, unsigned char *bytes)
{
    ULONG page, last, entry;
    unsigned i;
    const volatile unsigned char *source = (const volatile unsigned char *)address;

    /* The caller bounds the window. Check both pages before reading it
     * so an absent mapping cannot fault during candidate preparation. */
    if (!w120CopyPtes) return 0;
    last = (ULONG)((address + WK_THREAD_PRINT_BYTES - 1) >> 12);
    for (page = (ULONG)(address >> 12); page <= last; ++page)
        if (!w120CopyPtes(page, 1, &entry, 0) || !(entry & WK_X86_PRESENT))
            return 0;
    for (i = 0; i < WK_THREAD_PRINT_BYTES; ++i)
        bytes[i] = source[i];
    return 1;
}
#endif

/* Reserved MDL aliases use _CopyPageTable for each source and target
 * entry. They never read the recursive page-table window directly.
 * WKW120.VXD installs this table on qualified builds only. Both its
 * publication probe and the direct providers test this same pointer. */
const WK_XP_9X_PAGES *WkW120MdlReservationServices(void)
{
    return w120CopyPtes ? w120MdlPages : NULL;
}

WK_W120_COPY_PTES WkW120MdlReservationQuery(void)
{
    return w120CopyPtes;
}

ULONG WkW120MdlReservationGeneration(void)
{
    return WkW120MdlReservationServices() ? w120MdlGeneration : 0;
}

const WK_XP_9X_PAGES *WkW120ReservedPageServices(void)
{
    if (w120PageServices && w120PageServices->CommitPhys && w120PageServices->Decommit &&
        w120PageServices->Lock && w120PageServices->Unlock)
        return w120PageServices;
    return NULL;
}

BOOLEAN WkW120QueryPageEntry(ULONG page, PULONG entry)
{
    return w120CopyPtes && w120CopyPtes(page, 1, entry, 0);
}

static VOID releaseFixed(W120_FIXED *block)
{
    KIRQL old;
    if (block->Pages->Free(block->Base, 0)) {
        ExFreePool(block);
        return;
    }
    /* A failed free still owns its reservation. Allow the caller to
     * retry, or retry a never-published reservation on the next call. */
    KeAcquireSpinLock(&fixedLock, &old);
    block->Next = fixedBlocks;
    fixedBlocks = block;
    KeReleaseSpinLock(&fixedLock, old);
}

static VOID retryFailedFixedRelease(void)
{
    KIRQL old;
    W120_FIXED **link, *retry = NULL;
    KeAcquireSpinLock(&fixedLock, &old);
    for (link = &fixedBlocks; *link; link = &(*link)->Next)
        if (!(*link)->Bytes) {
            retry = *link;
            *link = retry->Next;
            break;
        }
    KeReleaseSpinLock(&fixedLock, old);
    if (retry) releaseFixed(retry);
}

/* Windows 98 DDK VMM.H: PR_SYSTEM, PR_FIXED, PD_FIXED and PC_CACHEDIS.
 * KERNEL.DOC, _PageFree takes the linear base returned by _PageReserve.
 * Commit new fixed pages in their final mapping. The VMM owns cache
 * setup and the extended attributes. Verify the uncached PTE before
 * publishing any part of the allocation. */
PVOID NTAPI W120_MmAllocateNonCachedMemory(SIZE_T bytes)
{
    const ULONG flags = 0x00120008UL; /* PC_CACHEDIS | PC_WRITEABLE | PC_FIXED */
    const WK_XP_9X_PAGES *pagesApi = w120PageServices;
    ULONG pages, base, entry, i;
    KIRQL old;
    W120_FIXED *block;
    if (!pagesApi || KeGetCurrentIrql() > APC_LEVEL ||
        !bytes || bytes > 0xfffff000UL)
        return NULL;

    retryFailedFixedRelease();

    block = ExAllocatePoolWithTag(NonPagedPool, sizeof(*block), 0x63556b57UL);
    if (!block) return NULL;
    pages = (ULONG)((bytes + PAGE_SIZE - 1) / PAGE_SIZE);
    base = pagesApi->Reserve(0x80080000UL, pages, 8);
    if (!base || base == 0xffffffffUL) {
        ExFreePool(block);
        return NULL;
    }
    block->Base = base;
    block->Bytes = 0;
    block->Pages = pagesApi;
    block->Contiguous = FALSE;
    if ((base & (PAGE_SIZE - 1)) || base < 0xc0000000UL ||
        pages > ((0xffffffffUL - base) >> 12) + 1 ||
        !pagesApi->Commit(base >> 12, pages, 4, 0, flags)) {
        releaseFixed(block);
        return NULL;
    }
    for (i = 0; i < pages; ++i)
        if (!w120CopyPtes((base >> 12) + i, 1, &entry, 0) || (entry & 0x9fUL) != 0x13UL) {
            releaseFixed(block);
            return NULL;
        }
    block->Bytes = bytes;
    KeAcquireSpinLock(&fixedLock, &old);
    block->Next = fixedBlocks;
    fixedBlocks = block;
    KeReleaseSpinLock(&fixedLock, old);
    return (PVOID)(ULONG_PTR)base;
}

static VOID freeFixedMemory(PVOID base, SIZE_T bytes, BOOLEAN contiguous)
{
    KIRQL old;
    W120_FIXED **link, *block = NULL;
    if (!fixedLockInitialized || !base || !bytes || KeGetCurrentIrql() > APC_LEVEL)
        return;
    KeAcquireSpinLock(&fixedLock, &old);
    for (link = &fixedBlocks; *link; link = &(*link)->Next)
        if ((*link)->Base == (ULONG_PTR)base && (*link)->Bytes == bytes &&
            (*link)->Contiguous == contiguous) {
            block = *link;
            *link = block->Next;
            break;
        }
    KeReleaseSpinLock(&fixedLock, old);
    if (block) releaseFixed(block);
}

VOID NTAPI W120_MmFreeNonCachedMemory(PVOID base, SIZE_T bytes)
{
    freeFixedMemory(base, bytes, FALSE);
}

/* XP DDK ntddk.h:14316 and Windows 95 DDK KERNEL.DOC, _PageAllocate.
 * PG_SYS and PAGEFIXED keep the VMM's original WB mapping resident.
 * Verify the entire physical run, including placement and cache, before
 * handing it out. Never build a differently cached second mapping. */
PVOID NTAPI W120_MmAllocateContiguousMemorySpecifyCache(SIZE_T bytes, PHYSICAL_ADDRESS low,
    PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{
    const WK_XP_9X_PAGES *pagesApi = w120PageServices;
    ULONG pages, first, limit, base, frame, entry, i, align = 1;
    ULONG highest = high.HighPart ? 0xffffffffUL : high.LowPart;
    ULONG multiple = boundary.HighPart ? 0 : boundary.LowPart;
    ULONGLONG span = (ULONGLONG)boundary.QuadPart;
    KIRQL old;
    W120_FIXED *block;

    if (!pagesApi || !pagesApi->Allocate || KeGetCurrentIrql() > APC_LEVEL ||
        cache != MmCached || !bytes || bytes > 0x40000000UL || low.HighPart ||
        (high.QuadPart < 0 && high.QuadPart != -1) ||
        (span && (span & (span - 1))) || (multiple && bytes > multiple))
        return NULL;
    pages = (ULONG)((bytes + PAGE_SIZE - 1) / PAGE_SIZE);
    first = (low.LowPart >> 12) + ((low.LowPart & (PAGE_SIZE - 1)) != 0);
    /* The VMM's upper limit is exclusive. Exclude a final partial PFN. */
    limit = (highest >> 12) + ((highest & (PAGE_SIZE - 1)) == PAGE_SIZE - 1);
    if (first >= limit || pages > limit - first)
        return NULL;
    retryFailedFixedRelease();
    block = ExAllocatePoolWithTag(NonPagedPool, sizeof(*block), 0x63556b57UL);
    if (!block) return NULL;
    block->Bytes = 0;
    block->Pages = pagesApi;
    block->Contiguous = TRUE;

    for (;;) {
        base = pagesApi->Allocate(pages, 1, 0, align - 1, first, limit, NULL, 15);
        if (!base) break;
        block->Base = base;
        if (base < 0xc0000000UL || (base & (PAGE_SIZE - 1)) ||
            pages > (0xffffffffUL - base) / PAGE_SIZE + 1 ||
            !WkW120QueryPageEntry(base >> 12, &entry)) {
            releaseFixed(block);
            return NULL;
        }
        frame = entry >> 12;
        if (frame < first || frame >= limit || pages > limit - frame || (frame & (align - 1))) {
            releaseFixed(block);
            return NULL;
        }
        for (i = 0; i < pages; ++i) {
            if ((entry & 0x9fUL) != 3 || (entry >> 12) != frame + i)
                break;
            if (i + 1 != pages && !WkW120QueryPageEntry((base >> 12) + i + 1, &entry))
                break;
        }
        if (i != pages) {
            releaseFixed(block);
            return NULL;
        }
        if (!multiple || ((frame << 12) & (multiple - 1)) <= multiple - bytes) {
            block->Bytes = bytes;
            KeAcquireSpinLock(&fixedLock, &old);
            block->Next = fixedBlocks;
            fixedBlocks = block;
            KeReleaseSpinLock(&fixedLock, old);
            return (PVOID)(ULONG_PTR)base;
        }
        if (align != 1 || pages == 1 || !pagesApi->Free(base, 0)) {
            releaseFixed(block);
            return NULL;
        }
        while (align < pages) align <<= 1;
    }
    ExFreePool(block);
    return NULL;
}

VOID NTAPI W120_MmFreeContiguousMemorySpecifyCache(PVOID base, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    if (cache == MmCached) freeFixedMemory(base, bytes, TRUE);
}

BOOLEAN NTAPI W120_MmIsNonPagedSystemAddressValid(PVOID address)
{
    ULONG_PTR query = (ULONG_PTR)address;
    W120_FIXED *block;
    BOOLEAN valid = FALSE;
    KIRQL old;
    if (!w120PageServices || !query || KeGetCurrentIrql() > DISPATCH_LEVEL)
        return FALSE;
    KeAcquireSpinLock(&fixedLock, &old);
    for (block = fixedBlocks; block; block = block->Next)
        if (block->Bytes && query >= block->Base &&
            query - block->Base < ((block->Bytes + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1))) {
            ULONG entry;
            valid = (BOOLEAN)(w120CopyPtes((ULONG)(query >> 12), 1, &entry, 0) &&
                              (entry & 0x9fUL) == (block->Contiguous ? 3UL : 0x13UL));
            break;
        }
    KeReleaseSpinLock(&fixedLock, old);
    return valid;
}

BOOLEAN NTAPI W120_MmIsAddressValid(PVOID address)
{
    const volatile ULONG *directory, *tables;
    if (!w120PageViews(&directory, &tables)) return FALSE;
    return WkXpAddressValid32(directory, tables, (ULONG)(ULONG_PTR)address);
}

/* Windows 98 DDK wdm.h supplies all three I/O cache types. NTKERN
 * owns the mapping and must also release it, with the original length. */
PVOID NTAPI W120_MmMapVideoDisplay(PHYSICAL_ADDRESS physical, SIZE_T bytes,
                                  MEMORY_CACHING_TYPE type)
{
    ULONG cache = WkXpVideoCache((ULONG)type);
    if (cache == WK_VIDEO_INVALID || !WkXpVideoRange(physical, bytes)) return NULL;
    return MmMapIoSpace(physical, bytes, (MEMORY_CACHING_TYPE)cache);
}

VOID NTAPI W120_MmUnmapVideoDisplay(PVOID address, SIZE_T bytes)
{
    MmUnmapIoSpace(address, bytes);
}
