/* Stage 2 of the VMM backend: pool, contiguous memory, MDLs, MMIO mapping,
 * register access and the memory routines of the run-time library
 * (design record 0004, section 3.5).
 *
 * Every page this module hands out is locked and below 4 GB: pool is the
 * platform's locked heap, contiguous memory comes from the platform's page
 * allocator with a physical limit, and page frames are read from the
 * platform, never computed. Functions are named wk... (static) or Wv...
 * (shared through vxd_host.h) so that the DDK's macros of the same NT
 * names (RtlZeroMemory, ExAllocatePoolWithTag, ...) never reach them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wdmpages.h"

#define WK_PAGE 4096UL
#define WK_PAGE_MASK (WK_PAGE - 1)
/* Bounds a block to 64 MB, which keeps every page and byte count below in
 * 32 bits; an MDL is bounded further by its CSHORT Size, as on NT. */
#define WK_MDL_MAX_PAGES 16384UL
#define WK_CONTIGUOUS_SLOTS 64

static ULONG spanPages(ULONG_PTR address, ULONG_PTR bytes)
{
    return (ULONG)((((address & WK_PAGE_MASK) + bytes + WK_PAGE_MASK) >> 12));
}

static PPFN_NUMBER mdlFrames(PMDL mdl)
{
    return (PPFN_NUMBER)(mdl + 1);
}

static PUCHAR mdlVirtual(PMDL mdl)
{
    return (PUCHAR)mdl->StartVa + mdl->ByteOffset;
}

#ifndef WK_HOST_TEST
/* The VxD links no C library; the DDK's inline helpers and the hosted
 * drivers' imports reach these. Loop distribution is off so that the
 * compiler does not turn a loop back into a call of the function itself
 * (WK_NO_PATTERNS, wkcc.h). cdecl, as the compiler calls them (design
 * record 0028, section 4.3). */
void *WK_CDECL memset(void *destination, int value, size_t count) WK_NO_PATTERNS;
void *WK_CDECL memmove(void *destination, const void *source, size_t count) WK_NO_PATTERNS;
int WK_CDECL memcmp(const void *first, const void *second, size_t count) WK_NO_PATTERNS;

void *WK_CDECL memset(void *destination, int value, size_t count)
{
    volatile unsigned char *to = destination;
    while (count--)
        *to++ = (unsigned char)value;
    return destination;
}

void *WK_CDECL memmove(void *destination, const void *source, size_t count)
{
    volatile unsigned char *to = destination;
    const unsigned char *from = source;
    if (to <= from || to >= from + count) {
        while (count--)
            *to++ = *from++;
    } else {
        to += count;
        from += count;
        while (count--)
            *--to = *--from;
    }
    return destination;
}

int WK_CDECL memcmp(const void *first, const void *second, size_t count)
{
    const unsigned char *a = first, *b = second;
    for (; count; --count, ++a, ++b)
        if (*a != *b)
            return *a < *b ? -1 : 1;
    return 0;
}
#else
#include <string.h>
#endif

/* ------------------------------------------------------------- pool */

PVOID WkPoolAllocate(SIZE_T bytes)
{
    if (!bytes || bytes > 0x7fffffffUL)
        return NULL;
    return WkPlatAllocate((ULONG)bytes);
}

VOID WkPoolFree(PVOID address)
{
    if (address)
        WkPlatFree(address);
}

static PVOID NTAPI wkExAllocatePool(POOL_TYPE type, SIZE_T bytes)
{
    (void)type;
    return WkPoolAllocate(bytes);
}

static PVOID NTAPI wkExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    (void)tag;
    return wkExAllocatePool(type, bytes);
}

static PVOID NTAPI wkExAllocatePoolWithQuotaTag(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    (void)tag;
    return wkExAllocatePool(type, bytes);
}

static VOID NTAPI wkExFreePool(PVOID address)
{
    WkPoolFree(address);
}

static VOID NTAPI wkExFreePoolWithTag(PVOID address, ULONG tag)
{
    (void)tag;
    WkPoolFree(address);
}

/* ------------------------------------------------------------ zones */

/* The zone routines NT has exported since 3.1 and these systems' WDM did
 * not: the DDK's ZONE_HEADER and ZONE_SEGMENT_HEADER (ntddk.h, facts only),
 * whose free list the header's macros (ExAllocateFromZone, ExFreeToZone)
 * take blocks from and give them back to in the driver's own code. A segment
 * starts with its header; its blocks follow, each pushed on the free list,
 * and the zone's total grows by the bytes the blocks and the header take
 * (NT's sequence, read against ReactOS 0.4.16's ex/zone.c: facts only). The
 * segment, its size and the block size must be 8-byte aligned, the segment
 * holding a block (the block size's alignment keeps each block whole and
 * room for the free list's link in it); a block size of 0 is refused too,
 * where NT's loop would not end. */
typedef struct _WK_SINGLE { struct _WK_SINGLE *Next; } WK_SINGLE;
typedef struct { WK_SINGLE SegmentList; PVOID Reserved; } WK_ZONE_SEGMENT;
typedef struct { WK_SINGLE FreeList; WK_SINGLE SegmentList; ULONG BlockSize; ULONG TotalSegmentSize; } WK_ZONE;

static ULONG carveZone(WK_ZONE *zone, PVOID segment, ULONG bytes)
{
    WK_ZONE_SEGMENT *header = segment;
    PUCHAR block = (PUCHAR)segment + sizeof(WK_ZONE_SEGMENT);
    ULONG at;
    header->SegmentList.Next = zone->SegmentList.Next;
    zone->SegmentList.Next = &header->SegmentList;
    for (at = sizeof(WK_ZONE_SEGMENT); at <= bytes - zone->BlockSize; at += zone->BlockSize) {
        ((WK_SINGLE *)block)->Next = zone->FreeList.Next;
        zone->FreeList.Next = (WK_SINGLE *)block;
        block += zone->BlockSize;
    }
    return at;
}

static BOOLEAN zoneSegmentFits(PVOID segment, ULONG bytes, ULONG blockSize)
{
    return !((ULONG_PTR)segment & 7) && !(bytes & 7) && !(blockSize & 7) && blockSize &&
        bytes >= sizeof(WK_ZONE_SEGMENT) && blockSize <= bytes - sizeof(WK_ZONE_SEGMENT);
}

static NTSTATUS NTAPI wkExInitializeZone(WK_ZONE *zone, ULONG blockSize, PVOID segment, ULONG bytes)
{
    if (!zoneSegmentFits(segment, bytes, blockSize)) return STATUS_INVALID_PARAMETER;
    zone->BlockSize = blockSize;
    zone->FreeList.Next = NULL;
    zone->SegmentList.Next = NULL;
    ((WK_ZONE_SEGMENT *)segment)->Reserved = NULL;
    zone->TotalSegmentSize = carveZone(zone, segment, bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI wkExExtendZone(WK_ZONE *zone, PVOID segment, ULONG bytes)
{
    if (!zoneSegmentFits(segment, bytes, zone->BlockSize) || bytes > 0xFFFFFFFFUL - zone->TotalSegmentSize) return STATUS_INVALID_PARAMETER;
    zone->TotalSegmentSize += carveZone(zone, segment, bytes);
    return STATUS_SUCCESS;
}

/* One processor: masking is the whole lock, as for the backend's spin locks. */
static NTSTATUS NTAPI wkExInterlockedExtendZone(WK_ZONE *zone, PVOID segment, ULONG bytes, PVOID lock)
{
    ULONG token = WkPlatDisable();
    NTSTATUS status = wkExExtendZone(zone, segment, bytes);
    (void)lock;
    WkPlatRestore(token);
    return status;
}

/* ------------------------------------------------- contiguous memory */

typedef struct {
    PVOID Address;
    ULONG Handle;
    SIZE_T Bytes;
    SIZE_T SpecifyBytes;
} CONTIGUOUS;

static CONTIGUOUS contiguous[WK_CONTIGUOUS_SLOTS];

/* The highest frame whose every byte is at or below highest. */
static ULONG lastFrame(ULONG highest)
{
    if ((highest & WK_PAGE_MASK) == WK_PAGE_MASK)
        return highest >> 12;
    return (highest >> 12) ? (highest >> 12) - 1 : 0;
}

static PVOID contiguousAllocate(SIZE_T bytes, ULONG lowest, ULONG highest, ULONG boundary,
    BOOLEAN specify, PULONG physical)
{
    ULONG pages, handle = 0, frame = 0, slot, token, firstPage, lastPage, align = 1, i, next;
    PVOID address;
    if (!bytes || bytes > WK_MDL_MAX_PAGES * WK_PAGE || highest < WK_PAGE_MASK)
        return NULL;
    pages = (ULONG)((bytes + WK_PAGE_MASK) >> 12);
    firstPage = (lowest >> 12) + ((lowest & WK_PAGE_MASK) != 0);
    lastPage = lastFrame(highest);
    if (firstPage > lastPage || pages - 1 > lastPage - firstPage)
        return NULL;
    token = WkPlatDisable();
    for (slot = 0; slot < WK_CONTIGUOUS_SLOTS && contiguous[slot].Address; ++slot)
        ;
    if (slot < WK_CONTIGUOUS_SLOTS)
        contiguous[slot].Address = (PVOID)1;  /* reserved while the pages are sought */
    WkPlatRestore(token);
    if (slot == WK_CONTIGUOUS_SLOTS) {
        WkPlatDebug("WINWDM: contiguous memory table full\r\n");
        return NULL;
    }
    for (;;) {
        address = WkPlatAllocatePages(pages, firstPage, lastPage, align, &handle);
        if (!address)
            break;
        /* Check the VMM's answer before giving it to a DMA client. */
        if (!WkPlatPageFrame(address, &frame) || frame < firstPage ||
            frame > lastPage || pages - 1 > lastPage - frame ||
            (ULONG_PTR)address > (ULONG_PTR)-1 - (pages * WK_PAGE - 1) ||
            ((ULONG_PTR)address & WK_PAGE_MASK) || (frame & (align - 1))) {
            WkPlatFreePages(handle);
            address = NULL;
            break;
        }
        for (i = 1; i < pages; ++i)
            if (!WkPlatPageFrame((PUCHAR)address + i * WK_PAGE, &next) || next != frame + i)
                break;
        if (i != pages) {
            WkPlatFreePages(handle);
            address = NULL;
            break;
        }
        if (!boundary || ((frame << 12) & (boundary - 1)) <= boundary - bytes)
            break;
        WkPlatFreePages(handle);
        address = NULL;
        if (align != 1 || pages == 1)
            break;
        /* A power-of-two alignment at least as wide as the run is enough
         * to keep it within a power-of-two boundary. */
        while (align < pages)
            align <<= 1;
    }
    token = WkPlatDisable();
    contiguous[slot].Handle = address ? handle : 0;
    contiguous[slot].Bytes = address ? bytes : 0;
    contiguous[slot].SpecifyBytes = address && specify ? bytes : 0;
    contiguous[slot].Address = address;
    WkPlatRestore(token);
    if (!address)
        return NULL;
    if (physical)
        *physical = frame << 12;
    return address;
}

PVOID WkContiguousAllocate(SIZE_T bytes, ULONG highest, PULONG physical)
{
    return contiguousAllocate(bytes, 0, highest, 0, FALSE, physical);
}

static VOID contiguousFree(PVOID address, SIZE_T specifyBytes)
{
    ULONG slot, handle = 0, token;
    BOOLEAN found = FALSE;
    if (!address || address == (PVOID)1)
        return;
    token = WkPlatDisable();
    for (slot = 0; slot < WK_CONTIGUOUS_SLOTS; ++slot)
        if (contiguous[slot].Address == address &&
            (!specifyBytes || contiguous[slot].SpecifyBytes == specifyBytes)) {
            handle = contiguous[slot].Handle;
            contiguous[slot].Bytes = 0;
            contiguous[slot].Address = NULL;
            found = TRUE;
            break;
        }
    WkPlatRestore(token);
    if (found)
        WkPlatFreePages(handle);
    else
        WkPlatDebug("WINWDM: contiguous free of an unknown or mismatched allocation\r\n");
}

VOID WkContiguousFree(PVOID address)
{
    contiguousFree(address, 0);
}

/* A highest acceptable address of 4 GB or more means no limit below 4 GB. */
static ULONG highestOf(PHYSICAL_ADDRESS highest)
{
    if (highest.QuadPart < 0 || highest.HighPart)
        return 0xffffffffUL;
    return highest.LowPart;
}

static PVOID NTAPI wkMmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest)
{
    return WkContiguousAllocate(bytes, highestOf(highest), NULL);
}

static PVOID NTAPI wkMmAllocateContiguousMemorySpecifyCache(SIZE_T bytes,
    PHYSICAL_ADDRESS lowest, PHYSICAL_ADDRESS highest, PHYSICAL_ADDRESS boundary,
    MEMORY_CACHING_TYPE cache)
{
    ULONG multiple = boundary.HighPart ? 0 : boundary.LowPart;
    ULONGLONG span = (ULONGLONG)boundary.QuadPart;

    /* _PageAllocate supplies cached RAM. Remapping it with a second
     * cache policy would leave an alias with conflicting attributes. */
    if (cache != MmCached || lowest.HighPart ||
        (highest.QuadPart < 0 && highest.QuadPart != -1) ||
        (span && (span & (span - 1))) || (multiple && bytes > multiple))
        return NULL;
    return contiguousAllocate(bytes, lowest.LowPart, highestOf(highest), multiple, TRUE, NULL);
}

static VOID NTAPI wkMmFreeContiguousMemory(PVOID address)
{
    WkContiguousFree(address);
}

static VOID NTAPI wkMmFreeContiguousMemorySpecifyCache(PVOID address, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    if (cache == MmCached && bytes)
        contiguousFree(address, bytes);
}

/* ------------------------------------------------------- addresses */

PHYSICAL_ADDRESS NTAPI WvMmGetPhysicalAddress(PVOID address)
{
    PHYSICAL_ADDRESS result;
    ULONG frame;
    result.QuadPart = 0;
    if (WkPlatPageFrame((PVOID)((ULONG_PTR)address & ~(ULONG_PTR)WK_PAGE_MASK), &frame))
        result.LowPart = (frame << 12) | (ULONG)((ULONG_PTR)address & WK_PAGE_MASK);
    return result;
}

static BOOLEAN NTAPI wkMmIsAddressValid(PVOID address)
{
    ULONG frame;
    return WkPlatPageFrame((PVOID)((ULONG_PTR)address & ~(ULONG_PTR)WK_PAGE_MASK), &frame);
}

/* The present bit alone says nothing about future residency. Only publish
 * a positive answer for a live PG_SYS/PAGEFIXED allocation in this table. */
static BOOLEAN NTAPI wkMmIsNonPagedSystemAddressValid(PVOID address)
{
    ULONG slot, token = WkPlatDisable();
    ULONG_PTR query = (ULONG_PTR)address;
    BOOLEAN valid = FALSE;
    for (slot = 0; slot < WK_CONTIGUOUS_SLOTS; ++slot) {
        ULONG_PTR base = (ULONG_PTR)contiguous[slot].Address;
        if (query >= base && query - base < contiguous[slot].Bytes) {
            valid = TRUE;
            break;
        }
    }
    WkPlatRestore(token);
    return valid;
}

static PVOID NTAPI wkMmMapIoSpace(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    ULONG base, offset;
    ULONG_PTR span;
    PUCHAR linear;
    (void)cache;
    if (physical.HighPart || physical.QuadPart < 0 || !bytes)
        return NULL;
    offset = physical.LowPart & WK_PAGE_MASK;
    base = physical.LowPart - offset;
    span = ((ULONG_PTR)offset + bytes + WK_PAGE_MASK) & ~(ULONG_PTR)WK_PAGE_MASK;
    if (span > 0xffffffffUL || span - 1 > 0xffffffffUL - base)
        return NULL;
    linear = WkPlatMapPhysical(base, (ULONG)span);
    return linear ? linear + offset : NULL;
}

/* Windows 95 cannot unmap what _MapPhysToLinear mapped (vxd_host.h). */
static VOID NTAPI wkMmUnmapIoSpace(PVOID address, SIZE_T bytes)
{
    (void)address;
    (void)bytes;
}

/* ------------------------------------------------------------ MDLs */

static SIZE_T NTAPI wkMmSizeOfMdl(PVOID base, SIZE_T length)
{
    return sizeof(MDL) + (SIZE_T)spanPages((ULONG_PTR)base, length) * sizeof(PFN_NUMBER);
}

PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    ULONG pages = spanPages((ULONG_PTR)address, length);
    ULONG bytes;
    PMDL mdl;
    (void)charge;
    if (pages > WK_MDL_MAX_PAGES)
        return NULL;
    bytes = (ULONG)(sizeof(MDL) + pages * sizeof(PFN_NUMBER));
    if (bytes > 0x7fff)
        return NULL;                          /* Size is a CSHORT */
    mdl = WkPoolAllocate(bytes);
    if (!mdl)
        return NULL;
    mdl->Size = (CSHORT)bytes;
    mdl->StartVa = (PVOID)((ULONG_PTR)address & ~(ULONG_PTR)WK_PAGE_MASK);
    mdl->ByteOffset = (ULONG)((ULONG_PTR)address & WK_PAGE_MASK);
    mdl->ByteCount = length;
    if (irp) {
        if (!secondary)
            irp->MdlAddress = mdl;
        else {
            PMDL *link = &irp->MdlAddress;
            while (*link)
                link = &(*link)->Next;
            *link = mdl;
        }
    }
    return mdl;
}

/* The records of design record 0040, section 3.6, each list walked and
 * changed with interrupts masked, the one processor's whole lock:
 *
 * the mapping of an MDL that MmAdvanceMdl moved on, kept from the first
 * advance of a mapped MDL to its unmap, which frees the mapping by the base
 * and page count mapLocked mapped, not by the moved address; */
typedef struct WK_ADVANCED_MAP {
    struct WK_ADVANCED_MAP *Next;
    PMDL Mdl;
    PVOID Base;
    ULONG Pages;
} WK_ADVANCED_MAP;
static WK_ADVANCED_MAP *advancedMaps;

/* the reserved mappings (MmAllocateMappingAddress): the range, its tag, and
 * the MDL mapped into it with the pages committed, 0 while none is; */
typedef struct WK_RESERVATION {
    struct WK_RESERVATION *Next;
    PUCHAR Base, Mapping;
    ULONG Pages, Tag, Mapped;
    PMDL Mdl;
    ULONG Frames[1];
} WK_RESERVATION;
static WK_RESERVATION *reservations;

/* and the pages of each MDL MmAllocatePagesForMdl made, by frame, with the
 * handle that frees each. */
typedef struct { ULONG Frame, Handle; } WK_PAGE_HANDLE;
typedef struct WK_PAGES_RECORD {
    struct WK_PAGES_RECORD *Next;
    PMDL Mdl;
    ULONG Count;
    WK_PAGE_HANDLE Pages[1];
} WK_PAGES_RECORD;
static WK_PAGES_RECORD *pagesRecords;

/* The advanced mapping of mdl, taken off its list; NULL for none. */
static WK_ADVANCED_MAP *takeAdvancedMap(PMDL mdl)
{
    WK_ADVANCED_MAP **link, *found = NULL;
    ULONG token = WkPlatDisable();
    for (link = &advancedMaps; *link; link = &(*link)->Next)
        if ((*link)->Mdl == mdl) {
            found = *link;
            *link = found->Next;
            break;
        }
    WkPlatRestore(token);
    return found;
}

static BOOLEAN hasAdvancedMap(PMDL mdl)
{
    WK_ADVANCED_MAP *m;
    BOOLEAN found = FALSE;
    ULONG token = WkPlatDisable();
    for (m = advancedMaps; m && !found; m = m->Next)
        found = m->Mdl == mdl;
    WkPlatRestore(token);
    return found;
}

/* The reservation at base, or the one mdl is mapped into (base NULL). */
static WK_RESERVATION *findReservation(PVOID base, PMDL mdl)
{
    WK_RESERVATION *r;
    ULONG token = WkPlatDisable();
    for (r = reservations; r; r = r->Next)
        if (base ? r->Base == base : (r->Mapped && r->Mdl == mdl))
            break;
    WkPlatRestore(token);
    return r;
}

static BOOLEAN pagesOfMdl(PMDL mdl)
{
    WK_PAGES_RECORD *p;
    BOOLEAN found = FALSE;
    ULONG token = WkPlatDisable();
    for (p = pagesRecords; p && !found; p = p->Next)
        found = p->Mdl == mdl;
    WkPlatRestore(token);
    return found;
}

static VOID unmapOwn(PMDL mdl)
{
    WK_ADVANCED_MAP *moved;
    WK_RESERVATION *reserved;
    if (!(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))
        return;
    moved = takeAdvancedMap(mdl);
    reserved = findReservation(NULL, mdl);
    if (reserved) {
        /* The range stays the reservation's; only its pages are taken out. */
        WkPlatDebug("WINWDM: a reserved mapping unmapped other than by MmUnmapReservedMapping\r\n");
        WkPlatDecommit(reserved->Base, reserved->Mapped);
        reserved->Mapped = 0;
        reserved->Mdl = NULL;
    } else if (moved) {
        WkPlatUnmapFrames(moved->Base, moved->Pages);
    } else {
        WkPlatUnmapFrames((PVOID)((ULONG_PTR)mdl->MappedSystemVa & ~(ULONG_PTR)WK_PAGE_MASK),
            spanPages((ULONG_PTR)mdl->ByteOffset, mdl->ByteCount));
    }
    WkPoolFree(moved);
    mdl->MdlFlags &= ~(MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED);
    mdl->MappedSystemVa = NULL;
}

VOID NTAPI WvIoFreeMdl(PMDL mdl)
{
    if (!mdl)
        return;
    unmapOwn(mdl);
    WkPoolFree(mdl);
}

/* Frames of each page of the buffer the MDL describes; FALSE when one is
 * not present. */
static BOOLEAN fillFrames(PMDL mdl)
{
    PPFN_NUMBER frames = mdlFrames(mdl);
    ULONG pages = spanPages(mdl->ByteOffset, mdl->ByteCount), i, frame;
    BOOLEAN complete = TRUE;
    for (i = 0; i < pages; ++i) {
        if (WkPlatPageFrame((PUCHAR)mdl->StartVa + i * WK_PAGE, &frame))
            frames[i] = frame;
        else {
            frames[i] = 0;
            complete = FALSE;
        }
    }
    return complete;
}

VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl)
{
    if (!fillFrames(mdl))
        WkPlatDebug("WINWDM: MmBuildMdlForNonPagedPool on a page not present\r\n");
    mdl->MappedSystemVa = mdlVirtual(mdl);
    mdl->MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
}

static VOID clearFrames(PMDL mdl)
{
    ULONG pages = spanPages(mdl->ByteOffset, mdl->ByteCount), i;
    for (i = 0; i < pages; ++i)
        mdlFrames(mdl)[i] = 0;
}

/* The pages are made present and locked through the VMM, then their frames
 * read. NT raises an exception for a page that cannot be, which its callers
 * catch with __try; there is no structured exception handling here, so the
 * failure is logged and the MDL marked WK_MDL_LOCK_FAILED, without
 * MDL_PAGES_LOCKED and with no frames, nothing held; mapping it or handing
 * it to a DMA adapter is then refused. */
static VOID NTAPI wkMmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    PVOID start = (PUCHAR)mdl->StartVa + mdl->ByteOffset;
    (void)mode;
    mdl->MdlFlags &= ~WK_MDL_LOCK_FAILED;
    /* A device writes into the pages of IoWriteAccess and IoModifyAccess. */
    if (!WkPlatLockPages(start, mdl->ByteCount, (BOOLEAN)(operation != IoReadAccess))) {
        clearFrames(mdl);
        mdl->MdlFlags |= WK_MDL_LOCK_FAILED;
        WkPlatDebug("WINWDM: MmProbeAndLockPages: a page cannot be locked\r\n");
        return;
    }
    if (!fillFrames(mdl)) {
        WkPlatUnlockPages(start, mdl->ByteCount);
        clearFrames(mdl);
        mdl->MdlFlags |= WK_MDL_LOCK_FAILED;
        WkPlatDebug("WINWDM: MmProbeAndLockPages: a page not present after locking\r\n");
        return;
    }
    mdl->MdlFlags |= MDL_PAGES_LOCKED;
    if (operation != IoReadAccess)
        mdl->MdlFlags |= MDL_WRITE_OPERATION;
}

/* Windows 95's system addresses are one space: a hosted driver's process is
 * always the one it runs in. */
static VOID NTAPI wkMmProbeAndLockProcessPages(PMDL mdl, PVOID process, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    (void)process;
    wkMmProbeAndLockPages(mdl, mode, operation);
}

/* Whether MmProbeAndLockPages locked the MDL's pages: not nonpaged pool,
 * not a partial MDL, which shares its source's pages, not the pages of
 * MmAllocatePagesForMdl, which have no address to unlock. */
static BOOLEAN probeLocked(PMDL mdl)
{
    return (mdl->MdlFlags & MDL_PAGES_LOCKED) && !(mdl->MdlFlags & (MDL_PARTIAL | MDL_SOURCE_IS_NONPAGED_POOL)) &&
        !pagesOfMdl(mdl);
}

/* Only what MmProbeAndLockPages locked is unlocked, by the MDL's span: an
 * MDL that MmAdvanceMdl moved on has had the pages it passed unlocked. */
static VOID NTAPI wkMmUnlockPages(PMDL mdl)
{
    unmapOwn(mdl);
    if (probeLocked(mdl))
        WkPlatUnlockPages((PUCHAR)mdl->StartVa + mdl->ByteOffset, mdl->ByteCount);
    mdl->MdlFlags &= ~(MDL_PAGES_LOCKED | MDL_WRITE_OPERATION);
}

static VOID NTAPI wkIoBuildPartialMdl(PMDL source, PMDL target, PVOID address, ULONG length)
{
    ULONG_PTR offset = (ULONG_PTR)((PUCHAR)address - mdlVirtual(source));
    ULONG pages, first, i;
    if (!length)
        length = source->ByteCount - (ULONG)offset;
    pages = spanPages((ULONG_PTR)address, length);
    first = (ULONG)((source->ByteOffset + offset) >> 12);
    if (offset > source->ByteCount || length > source->ByteCount - offset ||
        sizeof(MDL) + pages * sizeof(PFN_NUMBER) > (ULONG)(USHORT)target->Size) {
        WkPlatDebug("WINWDM: IoBuildPartialMdl outside its source or target\r\n");
        return;
    }
    target->StartVa = (PVOID)((ULONG_PTR)address & ~(ULONG_PTR)WK_PAGE_MASK);
    target->ByteOffset = (ULONG)((ULONG_PTR)address & WK_PAGE_MASK);
    target->ByteCount = length;
    target->Process = source->Process;
    target->MdlFlags = (CSHORT)(MDL_PARTIAL | (source->MdlFlags & (MDL_PAGES_LOCKED | MDL_WRITE_OPERATION | WK_MDL_LOCK_FAILED)));
    target->MappedSystemVa = NULL;
    for (i = 0; i < pages; ++i)
        mdlFrames(target)[i] = mdlFrames(source)[first + i];
    if (source->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARENT_MAPPED_SYSTEM_VA)) {
        target->MappedSystemVa = (PUCHAR)source->MappedSystemVa + offset;
        target->MdlFlags |= MDL_PARENT_MAPPED_SYSTEM_VA |
            (source->MdlFlags & MDL_SOURCE_IS_NONPAGED_POOL);
    }
}

static PVOID mapLocked(PMDL mdl)
{
    ULONG pages, i;
    ULONG *frames;
    PUCHAR linear;
    if (mdl->MdlFlags & WK_MDL_LOCK_FAILED) {
        WkPlatDebug("WINWDM: MmMapLockedPages refused: the MDL's pages were not locked\r\n");
        return NULL;
    }
    if (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARENT_MAPPED_SYSTEM_VA))
        return mdl->MappedSystemVa;
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED))
        return NULL;                           /* no frames to map */
    pages = spanPages(mdl->ByteOffset, mdl->ByteCount);
    if (!pages)
        return NULL;
    /* The MDL's frames are PFN_NUMBERs; the platform takes ULONGs. */
    frames = WkPoolAllocate(pages * sizeof(ULONG));
    if (!frames)
        return NULL;
    for (i = 0; i < pages; ++i)
        frames[i] = (ULONG)mdlFrames(mdl)[i];
    linear = WkPlatMapFrames(frames, pages);
    WkPoolFree(frames);
    if (!linear)
        return NULL;
    mdl->MappedSystemVa = linear + mdl->ByteOffset;
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    if (mdl->MdlFlags & MDL_PARTIAL)
        mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
    return mdl->MappedSystemVa;
}

static PVOID NTAPI wkMmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    (void)mode;
    return mapLocked(mdl);
}

static PVOID NTAPI wkMmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG bugCheck, ULONG priority)
{
    (void)mode; (void)cache; (void)base; (void)bugCheck; (void)priority;
    return mapLocked(mdl);
}

static VOID NTAPI wkMmUnmapLockedPages(PVOID base, PMDL mdl)
{
    if ((mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && base == mdl->MappedSystemVa)
        unmapOwn(mdl);
}

/* ------------------------------------------------ WDM 1.20's MDLs */

/* MmAdvanceMdl (XP wdm.h, 9657; design record 0040, section 3.6, question
 * 433). The contract, from Microsoft's published description of the routine
 * and not from a kit read here: the whole pages advanced past are unlocked
 * at once, and an advance past the end is refused with
 * STATUS_INVALID_PARAMETER_2. ByteOffset, StartVa, ByteCount and the frame
 * array are moved on by the bytes asked; where MmProbeAndLockPages locked
 * the pages, each page that leaves the MDL's span is unlocked, a page at a
 * time, a page only partly passed staying locked while bytes of it remain;
 * MmUnlockPages unlocks by the span, which no longer holds them, so none is
 * unlocked twice. A mapped MDL's MappedSystemVa is moved on with it; its own
 * mapping stays whole until its unmap, recorded here for it (unmapOwn). */
static NTSTATUS NTAPI wkMmAdvanceMdl(PMDL mdl, ULONG bytes)
{
    ULONG oldPages, newPages, passed, offset, count, i;
    PPFN_NUMBER frames = mdlFrames(mdl);
    if (bytes > mdl->ByteCount)
        return STATUS_INVALID_PARAMETER_2;
    if ((mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && !findReservation(NULL, mdl) && !hasAdvancedMap(mdl)) {
        WK_ADVANCED_MAP *map = WkPoolAllocate(sizeof(WK_ADVANCED_MAP));
        ULONG token;
        if (!map)
            return STATUS_INSUFFICIENT_RESOURCES;
        map->Mdl = mdl;
        map->Base = (PVOID)((ULONG_PTR)mdl->MappedSystemVa & ~(ULONG_PTR)WK_PAGE_MASK);
        map->Pages = spanPages(mdl->ByteOffset, mdl->ByteCount);
        token = WkPlatDisable();
        map->Next = advancedMaps;
        advancedMaps = map;
        WkPlatRestore(token);
    }
    /* The pages of the span; none for an empty one. */
    oldPages = mdl->ByteCount ? spanPages(mdl->ByteOffset, mdl->ByteCount) : 0;
    offset = mdl->ByteOffset + bytes;
    passed = offset >> 12;
    count = mdl->ByteCount - bytes;
    newPages = count ? spanPages(offset & WK_PAGE_MASK, count) : 0;
    if (probeLocked(mdl))
        for (i = 0; i < oldPages - newPages; ++i)
            WkPlatUnlockPages((PUCHAR)mdl->StartVa + i * WK_PAGE, 1);
    for (i = 0; i < newPages; ++i)
        frames[i] = frames[i + passed];
    mdl->StartVa = (PUCHAR)mdl->StartVa + passed * WK_PAGE;
    mdl->ByteOffset = offset & WK_PAGE_MASK;
    mdl->ByteCount = count;
    if (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARENT_MAPPED_SYSTEM_VA))
        mdl->MappedSystemVa = (PUCHAR)mdl->MappedSystemVa + bytes;
    return STATUS_SUCCESS;
}

/* The reserved mappings (XP wdm.h, 9719 to 9739; question 433's section).
 * The reservation is _PageReserve(PR_SYSTEM, pages, PR_FIXED), as
 * WkPlatMapFrames makes it; the map commits the MDL's frames into it with
 * _PageCommitPhys and returns the base plus the byte offset, NULL for an MDL
 * larger than the reservation, as ReactOS 0.4.16's mm/ARM3/mdlsup.c does
 * and WDK 7.1's __checkReturn (wdm.h, 19319) allows; the unmap decommits;
 * the free gives the range back. A tag that is not the reservation's is
 * logged and refused, where NT stops the system (a difference stated).
 * _PageCommitPhys takes no cache type among its PC_ flags (VMM.H, 2369 to
 * 2377), so MmCached alone is served and another type gets NULL, as
 * question 369 decided for the contiguous memory. Refused on VMM 3.x, which
 * has no _PageReserve (record 0009, question 71). */
static PVOID NTAPI wkMmAllocateMappingAddress(SIZE_T bytes, ULONG tag)
{
    WK_RESERVATION *r;
    ULONG pages, token;
    PVOID base;
    if (!bytes || bytes > WK_MDL_MAX_PAGES * WK_PAGE)
        return NULL;
    pages = spanPages(0, bytes);
    r = WkPoolAllocate(sizeof(WK_RESERVATION) + pages * sizeof(ULONG));
    if (!r)
        return NULL;
    base = WkPlatReserve(pages);
    if (!base) {
        WkPoolFree(r);
        return NULL;
    }
    r->Base = base;
    r->Mapping = NULL;
    r->Pages = pages;
    r->Tag = tag;
    token = WkPlatDisable();
    r->Next = reservations;
    reservations = r;
    WkPlatRestore(token);
    return base;
}

static VOID NTAPI wkMmFreeMappingAddress(PVOID base, ULONG tag)
{
    WK_RESERVATION **link, *r = NULL;
    ULONG token = WkPlatDisable();
    for (link = &reservations; *link; link = &(*link)->Next)
        if ((*link)->Base == base) {
            r = *link;
            if (r->Tag == tag && !r->Mapped)
                *link = r->Next;
            break;
        }
    WkPlatRestore(token);
    if (!r) {
        WkPlatDebug("WINWDM: MmFreeMappingAddress of an address not reserved\r\n");
        return;
    }
    if (r->Tag != tag) {
        WkPlatDebug("WINWDM: MmFreeMappingAddress refused: not the reservation's tag\r\n");
        return;
    }
    if (r->Mapped) {
        WkPlatDebug("WINWDM: MmFreeMappingAddress refused: an MDL is still mapped there\r\n");
        return;
    }
    WkPlatRelease(r->Base);
    WkPoolFree(r);
}

static PVOID NTAPI wkMmMapLockedPagesWithReservedMapping(PVOID base, ULONG tag, PMDL mdl, MEMORY_CACHING_TYPE cache)
{
    WK_RESERVATION *r = findReservation(base, NULL);
    ULONG pages, i;
    BOOLEAN committed;
    if (!r || r->Tag != tag) {
        WkPlatDebug("WINWDM: MmMapLockedPagesWithReservedMapping refused: not a reservation of that tag\r\n");
        return NULL;
    }
    if (cache != MmCached)
        return NULL;
    if (r->Mapped) {
        WkPlatDebug("WINWDM: MmMapLockedPagesWithReservedMapping refused: the reservation is mapped\r\n");
        return NULL;
    }
    /* Frames the MDL holds: locked or partial, not mapped already. */
    if ((mdl->MdlFlags & WK_MDL_LOCK_FAILED) || !(mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_PARTIAL)) ||
        (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARTIAL_HAS_BEEN_MAPPED)))
        return NULL;
    pages = spanPages(mdl->ByteOffset, mdl->ByteCount);
    if (!pages || pages > r->Pages)
        return NULL;
    /* Conversion storage belongs to the reservation: mapping must not
     * require a fresh pool allocation to make forward progress. */
    for (i = 0; i < pages; ++i)
        r->Frames[i] = (ULONG)mdlFrames(mdl)[i];
    committed = WkPlatCommitFrames(r->Base, r->Frames, pages);
    if (!committed)
        return NULL;
    r->Mapped = pages;
    r->Mdl = mdl;
    r->Mapping = r->Base + mdl->ByteOffset;
    mdl->MappedSystemVa = r->Mapping;
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    if (mdl->MdlFlags & MDL_PARTIAL)
        mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
    return mdl->MappedSystemVa;
}

static VOID NTAPI wkMmUnmapReservedMapping(PVOID base, ULONG tag, PMDL mdl)
{
    WK_RESERVATION *r = findReservation(NULL, mdl);
    /* The address the map returned, or the reservation's base: both name
     * the reservation's first page, as NT finds it by the page. */
    if (!r || ((ULONG_PTR)base & ~(ULONG_PTR)WK_PAGE_MASK) != (ULONG_PTR)r->Base || r->Tag != tag || !r->Mapped || r->Mdl != mdl) {
        WkPlatDebug("WINWDM: MmUnmapReservedMapping refused: not that tag's reservation with that MDL mapped\r\n");
        return;
    }
    WkPlatDecommit(r->Base, r->Mapped);
    r->Mapped = 0;
    r->Mapping = NULL;
    r->Mdl = NULL;
    WkPoolFree(takeAdvancedMap(mdl));
    mdl->MdlFlags &= ~(MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED);
    mdl->MappedSystemVa = NULL;
}

/* MmAllocatePagesForMdl, MmFreePagesFromMdl (XP wdm.h, 9748, 9757;
 * question 436). From the published description, not a kit: the pages are
 * zero-filled, and on Windows XP the call is made at APC_LEVEL or below.
 * Pages one at a time from _PageAllocate with PAGEFIXED, PAGEUSEALIGN and
 * PAGEZEROINIT, the range as the minimum and maximum page, so that they
 * need not be contiguous; the ranges by kernel/wdmpages.h. The MDL from the
 * pool, with the frames, MDL_PAGES_LOCKED, no address; fewer bytes than
 * asked when the ranges run out, NULL when no page was found. The handles
 * by frame in a record of the MDL, which MmFreePagesFromMdl frees each page
 * of, clearing MDL_PAGES_LOCKED, as ReactOS's MmFreePagesFromMdl ends; the
 * MDL itself is the caller's to free (mdlsup.c frees no MDL there). The
 * IRQL is a variable here and _PageAllocate is called as the contiguous
 * memory calls it, so a call above APC_LEVEL is served and logged. */
#define WK_PAGES_MDL_MAX ((0x7fffUL - sizeof(MDL)) / sizeof(PFN_NUMBER))

static PMDL NTAPI wkMmAllocatePagesForMdl(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS skip, SIZE_T total)
{
    WK_PAGE_RANGES ranges;
    WK_PAGES_RECORD *record;
    ULONG want, taken = 0, token;
    PMDL mdl;
    if (WkIrql > APC_LEVEL)
        WkPlatDebug("WINWDM: MmAllocatePagesForMdl above APC_LEVEL, served\r\n");
    if (!total || !WkPageRangesStart(&ranges, (WK_U64)low.QuadPart, (WK_U64)high.QuadPart, (WK_U64)skip.QuadPart))
        return NULL;
    want = total > WK_PAGES_MDL_MAX * WK_PAGE ? (ULONG)WK_PAGES_MDL_MAX : (ULONG)((total + WK_PAGE_MASK) >> 12);
    mdl = WkPoolAllocate(sizeof(MDL) + want * sizeof(PFN_NUMBER));
    record = WkPoolAllocate(sizeof(WK_PAGES_RECORD) + want * sizeof(WK_PAGE_HANDLE));
    if (!mdl || !record) {
        WkPoolFree(mdl);
        WkPoolFree(record);
        return NULL;
    }
    while (taken < want && WkPageRangesNext(&ranges)) {
        while (taken < want) {
            ULONG handle = 0, frame = 0;
            if (!WkPlatAllocatePage(ranges.First, ranges.Last, &handle, &frame))
                break;
            /* The platform is asked for the range; its answer is checked. */
            if (frame < ranges.First || frame > ranges.Last) {
                WkPlatFreePages(handle);
                break;
            }
            record->Pages[taken].Frame = frame;
            record->Pages[taken].Handle = handle;
            mdlFrames(mdl)[taken] = frame;
            ++taken;
        }
    }
    if (!taken) {
        WkPoolFree(mdl);
        WkPoolFree(record);
        return NULL;
    }
    mdl->Size = (CSHORT)(sizeof(MDL) + want * sizeof(PFN_NUMBER));
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->ByteCount = taken * WK_PAGE;
    record->Mdl = mdl;
    record->Count = taken;
    token = WkPlatDisable();
    record->Next = pagesRecords;
    pagesRecords = record;
    WkPlatRestore(token);
    return mdl;
}

static VOID NTAPI wkMmFreePagesFromMdl(PMDL mdl)
{
    WK_PAGES_RECORD **link, *record = NULL;
    ULONG i, token = WkPlatDisable();
    for (link = &pagesRecords; *link; link = &(*link)->Next)
        if ((*link)->Mdl == mdl) {
            record = *link;
            *link = record->Next;
            break;
        }
    WkPlatRestore(token);
    if (!record) {
        WkPlatDebug("WINWDM: MmFreePagesFromMdl of an MDL whose frames are not of the table\r\n");
        return;
    }
    /* A mapping left over the pages would outlive them. */
    if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) {
        WkPlatDebug("WINWDM: MmFreePagesFromMdl of a mapped MDL: unmapped first\r\n");
        unmapOwn(mdl);
    }
    /* Every page of the record, those an advance passed included. */
    for (i = 0; i < record->Count; ++i)
        WkPlatFreePages(record->Pages[i].Handle);
    WkPoolFree(record);
    mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
}

/* --------------------------------------------------- register access */

/* The _BUFFER_ forms copy a range of registers, as NT's x86 HAL does with
 * a string move: register and buffer pointers both advance. */

static UCHAR NTAPI wkReadRegisterUchar(volatile UCHAR *r) { return *r; }
static USHORT NTAPI wkReadRegisterUshort(volatile USHORT *r) { return *r; }
static ULONG NTAPI wkReadRegisterUlong(volatile ULONG *r) { return *r; }
static VOID NTAPI wkWriteRegisterUchar(volatile UCHAR *r, UCHAR v) { *r = v; }
static VOID NTAPI wkWriteRegisterUshort(volatile USHORT *r, USHORT v) { *r = v; }
static VOID NTAPI wkWriteRegisterUlong(volatile ULONG *r, ULONG v) { *r = v; }

static VOID NTAPI wkReadRegisterBufferUchar(volatile UCHAR *r, PUCHAR b, ULONG n) { while (n--) *b++ = *r++; }
static VOID NTAPI wkReadRegisterBufferUshort(volatile USHORT *r, PUSHORT b, ULONG n) { while (n--) *b++ = *r++; }
static VOID NTAPI wkReadRegisterBufferUlong(volatile ULONG *r, PULONG b, ULONG n) { while (n--) *b++ = *r++; }
static VOID NTAPI wkWriteRegisterBufferUchar(volatile UCHAR *r, PUCHAR b, ULONG n) { while (n--) *r++ = *b++; }
static VOID NTAPI wkWriteRegisterBufferUshort(volatile USHORT *r, PUSHORT b, ULONG n) { while (n--) *r++ = *b++; }
static VOID NTAPI wkWriteRegisterBufferUlong(volatile ULONG *r, PULONG b, ULONG n) { while (n--) *r++ = *b++; }

/* ------------------------------------------------ run-time routines */

static SIZE_T NTAPI wkRtlCompareMemory(const VOID *first, const VOID *second, SIZE_T length)
{
    const UCHAR *a = first, *b = second;
    SIZE_T same = 0;
    while (same < length && a[same] == b[same])
        ++same;
    return same;
}

static VOID NTAPI wkRtlZeroMemory(PVOID destination, SIZE_T length)
{
    memset(destination, 0, length);
}

static VOID NTAPI wkRtlFillMemory(PVOID destination, SIZE_T length, UCHAR fill)
{
    memset(destination, fill, length);
}

static VOID NTAPI wkRtlMoveMemory(PVOID destination, const VOID *source, SIZE_T length)
{
    memmove(destination, source, length);
}

const WK_EXPORT WkMemoryExports[] = {
    { "ExAllocatePool", (PVOID)wkExAllocatePool },
    { "ExAllocatePoolWithTag", (PVOID)wkExAllocatePoolWithTag },
    { "ExAllocatePoolWithQuotaTag", (PVOID)wkExAllocatePoolWithQuotaTag },
    { "ExFreePool", (PVOID)wkExFreePool },
    { "ExFreePoolWithTag", (PVOID)wkExFreePoolWithTag },
    { "MmSizeOfMdl", (PVOID)wkMmSizeOfMdl },
    { "IoAllocateMdl", (PVOID)WvIoAllocateMdl },
    { "IoFreeMdl", (PVOID)WvIoFreeMdl },
    { "MmBuildMdlForNonPagedPool", (PVOID)WvMmBuildMdlForNonPagedPool },
    { "IoBuildPartialMdl", (PVOID)wkIoBuildPartialMdl },
    { "MmProbeAndLockPages", (PVOID)wkMmProbeAndLockPages },
    { "MmProbeAndLockProcessPages", (PVOID)wkMmProbeAndLockProcessPages },
    { "MmUnlockPages", (PVOID)wkMmUnlockPages },
    { "MmMapLockedPages", (PVOID)wkMmMapLockedPages },
    { "MmMapLockedPagesSpecifyCache", (PVOID)wkMmMapLockedPagesSpecifyCache },
    { "MmUnmapLockedPages", (PVOID)wkMmUnmapLockedPages },
    { "MmAdvanceMdl", (PVOID)wkMmAdvanceMdl },
    { "MmAllocateMappingAddress", (PVOID)wkMmAllocateMappingAddress },
    { "MmFreeMappingAddress", (PVOID)wkMmFreeMappingAddress },
    { "MmMapLockedPagesWithReservedMapping", (PVOID)wkMmMapLockedPagesWithReservedMapping },
    { "MmUnmapReservedMapping", (PVOID)wkMmUnmapReservedMapping },
    { "MmAllocatePagesForMdl", (PVOID)wkMmAllocatePagesForMdl },
    { "MmFreePagesFromMdl", (PVOID)wkMmFreePagesFromMdl },
    { "MmGetPhysicalAddress", (PVOID)WvMmGetPhysicalAddress },
    { "MmAllocateContiguousMemory", (PVOID)wkMmAllocateContiguousMemory },
    { "MmAllocateContiguousMemorySpecifyCache", (PVOID)wkMmAllocateContiguousMemorySpecifyCache },
    { "MmFreeContiguousMemory", (PVOID)wkMmFreeContiguousMemory },
    { "MmFreeContiguousMemorySpecifyCache", (PVOID)wkMmFreeContiguousMemorySpecifyCache },
    { "ExInitializeZone", (PVOID)wkExInitializeZone },
    { "ExExtendZone", (PVOID)wkExExtendZone },
    { "ExInterlockedExtendZone", (PVOID)wkExInterlockedExtendZone },
    { "MmMapIoSpace", (PVOID)wkMmMapIoSpace },
    { "MmUnmapIoSpace", (PVOID)wkMmUnmapIoSpace },
    { "MmIsAddressValid", (PVOID)wkMmIsAddressValid },
    { "READ_REGISTER_UCHAR", (PVOID)wkReadRegisterUchar },
    { "READ_REGISTER_USHORT", (PVOID)wkReadRegisterUshort },
    { "READ_REGISTER_ULONG", (PVOID)wkReadRegisterUlong },
    { "WRITE_REGISTER_UCHAR", (PVOID)wkWriteRegisterUchar },
    { "WRITE_REGISTER_USHORT", (PVOID)wkWriteRegisterUshort },
    { "WRITE_REGISTER_ULONG", (PVOID)wkWriteRegisterUlong },
    { "READ_REGISTER_BUFFER_UCHAR", (PVOID)wkReadRegisterBufferUchar },
    { "READ_REGISTER_BUFFER_USHORT", (PVOID)wkReadRegisterBufferUshort },
    { "READ_REGISTER_BUFFER_ULONG", (PVOID)wkReadRegisterBufferUlong },
    { "WRITE_REGISTER_BUFFER_UCHAR", (PVOID)wkWriteRegisterBufferUchar },
    { "WRITE_REGISTER_BUFFER_USHORT", (PVOID)wkWriteRegisterBufferUshort },
    { "WRITE_REGISTER_BUFFER_ULONG", (PVOID)wkWriteRegisterBufferUlong },
    { "RtlCompareMemory", (PVOID)wkRtlCompareMemory },
    { "RtlZeroMemory", (PVOID)wkRtlZeroMemory },
    { "RtlFillMemory", (PVOID)wkRtlFillMemory },
    { "RtlMoveMemory", (PVOID)wkRtlMoveMemory },
    { "memmove", (PVOID)memmove },
    { "memcmp", (PVOID)memcmp },
    { "memset", (PVOID)memset },
    { NULL, NULL }
};

const WK_EXPORT WkMemoryApproximateExports[] = {
    { "MmIsNonPagedSystemAddressValid", (PVOID)wkMmIsNonPagedSystemAddressValid },
    { NULL, NULL }
};
