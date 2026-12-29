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
#include "vxd_plat31.h"
#include "wdxpzone.h"
#include "wdmpages.h"
int WkSehActive(void);
VOID NTAPI WkExRaiseStatus(unsigned long status);
PVOID NTAPI WkVxdMapIoSpace(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
VOID NTAPI WkVxdUnmapIoSpace(PVOID, SIZE_T);
ULONG WkVxd95IoSpaceActive(PHYSICAL_ADDRESS, SIZE_T);
PVOID NTAPI WkVxdAllocatePriorityPool(POOL_TYPE, SIZE_T, ULONG, ULONG);
BOOLEAN WkVxdFreePriorityPool(PVOID, ULONG, BOOLEAN);
BOOLEAN WkVxdPriorityPoolContains(ULONG_PTR);
ULONG WK_CDECL WkVmmSupervisorWriteProtect(VOID);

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

typedef struct _WK_POOL_HEADER {
    struct _WK_POOL_HEADER *Next;
    PVOID Raw;
    SIZE_T Bytes;                      /* as asked for */
} WK_POOL_HEADER;

/* Track ownership without reading before a pointer from outside this pool.
 * Such a pointer still goes to the VMM heap unchanged. */
#define WK_POOL_BUCKETS 64
static WK_POOL_HEADER *poolBlocks[WK_POOL_BUCKETS] = { 0 };

static ULONG poolBucket(PVOID address)
{
    ULONG_PTR value = (ULONG_PTR)address;
    return (ULONG)(((value >> 3) ^ (value >> 12)) & (WK_POOL_BUCKETS - 1));
}

PVOID WkPoolAllocate(SIZE_T bytes)
{
    const SIZE_T extra = sizeof(WK_POOL_HEADER) + 7;
    PVOID raw, address;
    WK_POOL_HEADER *header;
    ULONG bucket, token;

    /* x86 WDM pool callers may use the low three pointer bits
     * (ExAllocatePoolWithTag, Remarks). The VMM heap zeroes the payload. */
    if (!bytes || bytes > 0x7fffffffUL - extra)
        return NULL;
    raw = WkPlatAllocate((ULONG)(bytes + extra));
    if (!raw)
        return NULL;
    address = (PVOID)(((ULONG_PTR)raw + extra) & ~(ULONG_PTR)7);
    header = (WK_POOL_HEADER *)((PUCHAR)address - sizeof(*header));
    header->Raw = raw;
    header->Bytes = bytes;
    bucket = poolBucket(address);
    token = WkPlatDisable();
    header->Next = poolBlocks[bucket];
    poolBlocks[bucket] = header;
    WkPlatRestore(token);
    return address;
}

static WK_POOL_OWNED *poolOwned;

VOID WkPoolOwn(WK_POOL_OWNED *owned, PVOID block)
{
    ULONG token = WkPlatDisable();
    owned->Block = block;
    owned->Next = poolOwned;
    poolOwned = owned;
    WkPlatRestore(token);
}

BOOLEAN WkPoolDisown(WK_POOL_OWNED *owned)
{
    WK_POOL_OWNED **link;
    ULONG token = WkPlatDisable();
    for (link = &poolOwned; *link; link = &(*link)->Next)
        if (*link == owned) {
            *link = owned->Next;
            break;
        }
    WkPlatRestore(token);
    return owned->Block != NULL;
}

VOID WkPoolFree(PVOID address)
{
    WK_POOL_HEADER **link, *header;
    WK_POOL_OWNED *owned;
    ULONG token;

    if (!address)
        return;
    token = WkPlatDisable();
    for (owned = poolOwned; owned; owned = owned->Next)
        if (owned->Block == address)
            owned->Block = NULL;
    for (link = &poolBlocks[poolBucket(address)]; (header = *link) != NULL; link = &header->Next) {
        if ((PUCHAR)header + sizeof(*header) == address) {
            *link = header->Next;
            WkSchedForgetMutants(address, header->Bytes);
            address = header->Raw;
            break;
        }
    }
    WkPlatRestore(token);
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
    if (!WkVxdFreePriorityPool(address, 0, FALSE)) WkPoolFree(address);
}

/* For a block of a hosted driver's that this image's own code frees. */
VOID WkHostedPoolFree(PVOID address) { wkExFreePool(address); }

static VOID NTAPI wkExFreePoolWithTag(PVOID address, ULONG tag)
{
    if (!WkVxdFreePriorityPool(address, tag, TRUE)) WkPoolFree(address);
}

/* ------------------------------------------------------------ zones */

/* XP accepts trailing bytes in the initial segment (record 0094). */
static NTSTATUS NTAPI vmmExInitializeZone(WK_ZONE *zone, ULONG blockSize, PVOID segment, ULONG bytes)
{
    return WkPlat31IsWindows95() ? initializeZone(zone, blockSize, segment, bytes) :
        wkExInitializeZone(zone, blockSize, segment, bytes);
}

/* One processor: masking is the whole lock, as for the backend's spin locks. */
static NTSTATUS NTAPI wkExInterlockedExtendZone(WK_ZONE *zone, PVOID segment, ULONG bytes, PVOID lock)
{
    ULONG token = WkPlatDisable();
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    if (WkPlat31IsWindows95()) status = wkExExtendZone(zone, segment, bytes);
    else if (zone && bytes >= sizeof(WK_ZONE_SEGMENT) &&
        zone->BlockSize <= bytes - sizeof(WK_ZONE_SEGMENT) &&
        bytes <= 0xFFFFFFFFUL - zone->TotalSegmentSize &&
        NT_SUCCESS(wkExExtendZone(zone, segment, bytes)))
        status = STATUS_SUCCESS;
    (void)lock;
    WkPlatRestore(token);
    return status;
}

/* ------------------------------------------------- contiguous memory */

typedef struct _CONTIGUOUS {
    PVOID Address;
    ULONG Handle;
    SIZE_T Bytes;
    SIZE_T SpecifyBytes;
    struct _CONTIGUOUS *Next;
} CONTIGUOUS;

static CONTIGUOUS contiguous[WK_CONTIGUOUS_SLOTS];
static CONTIGUOUS *contiguous95;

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
    CONTIGUOUS *record;
    BOOLEAN hosted95 = WkPlat31IsWindows95();
    if (!bytes || bytes > 0xffffffffUL || highest < WK_PAGE_MASK ||
        (!hosted95 && bytes > WK_MDL_MAX_PAGES * WK_PAGE))
        return NULL;
    pages = (ULONG)(((bytes - 1) >> 12) + 1);
    firstPage = (lowest >> 12) + ((lowest & WK_PAGE_MASK) != 0);
    lastPage = lastFrame(highest);
    if (firstPage > lastPage || pages - 1 > lastPage - firstPage)
        return NULL;
    if (hosted95) {
        record = WkPoolAllocate(sizeof(*record));
        if (!record) return NULL;
    } else {
        token = WkPlatDisable();
        for (slot = 0; slot < WK_CONTIGUOUS_SLOTS && contiguous[slot].Address; ++slot)
            ;
        record = slot < WK_CONTIGUOUS_SLOTS ? &contiguous[slot] : NULL;
        if (record) record->Address = (PVOID)1;  /* reserved while the pages are sought */
        WkPlatRestore(token);
        if (!record) {
            WkPlatDebug("WINWDM: contiguous memory table full\r\n");
            return NULL;
        }
    }
    for (;;) {
        address = WkPlatAllocatePages(pages, firstPage, lastPage, align, &handle);
        if (!address)
            break;
        /* Check the VMM's answer before giving it to a DMA client. */
        if (!WkPlatPageFrame(address, &frame) || frame < firstPage ||
            frame > lastPage || pages - 1 > lastPage - frame ||
            (ULONG_PTR)address > (ULONG_PTR)-1 - ((ULONG_PTR)(pages - 1) * WK_PAGE + WK_PAGE_MASK) ||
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
    if (hosted95 && !address) {
        WkPoolFree(record);
        return NULL;
    }
    token = WkPlatDisable();
    record->Handle = address ? handle : 0;
    record->Bytes = address ? bytes : 0;
    record->SpecifyBytes = address && specify ? bytes : 0;
    record->Address = address;
    if (hosted95) {
        record->Next = contiguous95;
        contiguous95 = record;
    }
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

PVOID WkContiguousAllocateBoundary(SIZE_T bytes, ULONG highest, ULONG boundary, PULONG physical)
{
    if (boundary && bytes > boundary) return NULL;
    return contiguousAllocate(bytes, 0, highest, boundary, FALSE, physical);
}

static VOID contiguousFree(PVOID address, SIZE_T specifyBytes)
{
    ULONG slot, handle = 0, token;
    CONTIGUOUS **link, *record = NULL;
    BOOLEAN found = FALSE;
    if (!address || address == (PVOID)1)
        return;
    token = WkPlatDisable();
    if (WkPlat31IsWindows95()) {
        for (link = &contiguous95; *link; link = &(*link)->Next)
            if ((*link)->Address == address && (!specifyBytes || (*link)->SpecifyBytes == specifyBytes)) {
                record = *link;
                *link = record->Next;
                handle = record->Handle;
                found = TRUE;
                break;
            }
    } else {
        for (slot = 0; slot < WK_CONTIGUOUS_SLOTS; ++slot)
            if (contiguous[slot].Address == address &&
                (!specifyBytes || contiguous[slot].SpecifyBytes == specifyBytes)) {
                handle = contiguous[slot].Handle;
                contiguous[slot].Bytes = 0;
                contiguous[slot].Address = NULL;
                found = TRUE;
                break;
            }
    }
    WkPlatRestore(token);
    if (found) {
        WkPlatFreePages(handle);
        if (record) WkPoolFree(record);
    } else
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

/* A present PTE is not proof of nonpageable backing. Check the address
 * against the ledgers of the resident allocations that WINWDM owns. */
static BOOLEAN NTAPI wkMmIsNonPagedSystemAddressValid(PVOID address)
{
    ULONG slot, token = WkPlatDisable();
    ULONG_PTR query = (ULONG_PTR)address;
    BOOLEAN valid = FALSE;
    CONTIGUOUS *record;
    for (record = contiguous95; record; record = record->Next) {
        ULONG_PTR base = (ULONG_PTR)record->Address;
        if (query >= base && query - base < record->Bytes) {
            valid = TRUE;
            break;
        }
    }
    for (slot = 0; !valid && slot < WK_CONTIGUOUS_SLOTS; ++slot) {
        ULONG_PTR base = (ULONG_PTR)contiguous[slot].Address;
        if (query >= base && query - base < contiguous[slot].Bytes) {
            valid = TRUE;
            break;
        }
    }
    WkPlatRestore(token);
    if (!valid) valid = WkVxdPriorityPoolContains(query);
    return valid && wkMmIsAddressValid(address);
}

/* Windows 95 (record 0094): MmMapIoSpace reserves system pages and commits
 * the device frames with _PageCommitPhys, so MmUnmapIoSpace gives both back.
 * The 98 family and VMM 3.x keep the cache-typed mappings of wdxpcache.c. */
typedef struct WK_IO95_MAPPING {
    struct WK_IO95_MAPPING *Next;
    PUCHAR Base;
    ULONG Pages;
    ULONG Physical;
    SIZE_T Bytes;
} WK_IO95_MAPPING;
static WK_IO95_MAPPING *io95Mappings;

static PVOID mapIoFrames(ULONG first, ULONG pages)
{
    ULONG i;
    ULONG *frames;
    PVOID linear;

    frames = WkPoolAllocate(pages * sizeof(*frames));
    if (!frames) return NULL;
    for (i = 0; i < pages; ++i)
        frames[i] = first + i;
    linear = WkPlatReserve(pages);
    if (linear && !WkPlatCommitFrames(linear, frames, pages)) {
        WkPlatRelease(linear);          /* the commit helper rolled back the prefix */
        linear = NULL;
    }
    WkPoolFree(frames);
    return linear;
}

static PVOID NTAPI wkMmMapIoSpace(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    ULONG base, offset, pages, token;
    ULONGLONG span;
    PUCHAR linear;
    WK_IO95_MAPPING *mapping;
    if (!WkPlat31IsWindows95())
        return WkVxdMapIoSpace(physical, bytes, cache);
    /* _PageCommitPhys uses the VMM's cache policy; an invalid type is refused. */
    if (physical.HighPart || !bytes || bytes - 1 > 0xffffffffUL - physical.LowPart ||
        (ULONG)cache > (ULONG)MmWriteCombined)
        return NULL;
    offset = physical.LowPart & WK_PAGE_MASK;
    base = physical.LowPart - offset;
    span = ((ULONGLONG)offset + bytes + WK_PAGE_MASK) & ~(ULONGLONG)WK_PAGE_MASK;
    if (span > 0xffffffffUL || span - 1 > 0xffffffffUL - base)
        return NULL;

    mapping = WkPoolAllocate(sizeof(*mapping));
    if (!mapping) return NULL;
    pages = (ULONG)span >> 12;
    linear = mapIoFrames(base >> 12, pages);
    if (!linear) {
        WkPoolFree(mapping);
        return NULL;
    }

    mapping->Base = linear;
    mapping->Pages = pages;
    mapping->Physical = physical.LowPart;
    mapping->Bytes = bytes;
    token = WkPlatDisable();
    mapping->Next = io95Mappings;
    io95Mappings = mapping;
    WkPlatRestore(token);
    return linear + offset;
}

static VOID NTAPI wkMmUnmapIoSpace(PVOID address, SIZE_T bytes)
{
    ULONG token;
    WK_IO95_MAPPING **link, *mapping;
    if (!address) return;
    token = WkPlatDisable();
    for (link = &io95Mappings; *link; link = &(*link)->Next) {
        mapping = *link;
        if (mapping->Base + (mapping->Physical & WK_PAGE_MASK) == address && mapping->Bytes == bytes)
            break;
    }
    mapping = *link;
    if (mapping) *link = mapping->Next;
    WkPlatRestore(token);
    if (!mapping) {
        /* Not a Windows 95 mapping of this ledger: the cache-typed one's. */
        WkVxdUnmapIoSpace(address, bytes);
        return;
    }
    WkPlatDecommit(mapping->Base, mapping->Pages);
    WkPlatRelease(mapping->Base);
    WkPoolFree(mapping);
}

/* The Windows 95 ledger's part of MmIsIoSpaceActive (WDK 7.1 wdm.h: a
 * LOGICAL for a physical byte interval); wdxpcache.c's covers the rest. */
ULONG WkVxd95IoSpaceActive(PHYSICAL_ADDRESS start, SIZE_T bytes)
{
    ULONG token;
    WK_IO95_MAPPING *mapping;
    ULONGLONG end;
    BOOLEAN active = FALSE;
    if (start.HighPart || !bytes) return FALSE;
    end = (ULONGLONG)start.LowPart + bytes;
    token = WkPlatDisable();
    for (mapping = io95Mappings; mapping; mapping = mapping->Next) {
        if (mapping->Physical < end &&
            start.LowPart < (ULONGLONG)mapping->Physical + mapping->Bytes) {
            active = TRUE;
            break;
        }
    }
    WkPlatRestore(token);
    return active;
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
 * the mapping of an MDL, kept from map to unmap so advance can run
 * without allocating and unmap can recover the original reservation; */
typedef struct WK_ADVANCED_MAP {
    struct WK_ADVANCED_MAP *Next;
    PMDL Mdl;
    PVOID Base, OriginalAddress;     /* the mapped pages; the address the map returned */
    ULONG Pages;
    BOOLEAN Busy, MayBeReadOnly;
} WK_ADVANCED_MAP;
static WK_ADVANCED_MAP *advancedMaps;

/* the reserved mappings (MmAllocateMappingAddress): the range, its tag, and
 * the MDL mapped into it with the pages committed, 0 while none is; */
typedef struct WK_RESERVATION {
    struct WK_RESERVATION *Next;
    PUCHAR Base, Mapping;
    ULONG Pages, Tag, Mapped;
    PMDL Mdl;
    BOOLEAN Busy, MayBeReadOnly;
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
            if (!(*link)->Busy) {
                found = *link;
                *link = found->Next;
            }
            break;
        }
    WkPlatRestore(token);
    return found;
}

static BOOLEAN hasAdvancedMap(PMDL mdl, PVOID address)
{
    WK_ADVANCED_MAP *m;
    BOOLEAN found = FALSE;
    ULONG token = WkPlatDisable();
    for (m = advancedMaps; m && !found; m = m->Next)
        found = m->Mdl == mdl && (!address || m->OriginalAddress == address);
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

/* Marking a reservation busy keeps its record alive during VMM calls. */
static VOID clearReservedMdl(WK_RESERVATION *record)
{
    PMDL mdl = record->Mdl;
    ULONG token;
    WkPlatDecommit(record->Base, record->Mapped);
    token = WkPlatDisable();
    record->Mapped = 0;
    record->Mapping = NULL;
    record->Mdl = NULL;
    record->Busy = FALSE;
    mdl->MdlFlags &= ~(MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED);
    mdl->MappedSystemVa = NULL;
    WkPlatRestore(token);
}

static VOID unmapOwn(PMDL mdl)
{
    WK_ADVANCED_MAP *moved;
    WK_RESERVATION *reserved;
    if (!(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))
        return;
    {
        ULONG token = WkPlatDisable();
        reserved = findReservation(NULL, mdl);
        if (reserved && !reserved->Busy) reserved->Busy = TRUE;
        else reserved = NULL;
        WkPlatRestore(token);
    }
    if (reserved) {
        WkPlatDebug("WINWDM: a reserved mapping unmapped other than by MmUnmapReservedMapping\r\n");
        clearReservedMdl(reserved);
        return;
    }
    moved = takeAdvancedMap(mdl);
    if (!moved) return;
    WkPlatUnmapFrames(moved->Base, moved->Pages);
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
    else if (WkPlat31IsWindows95())
        mdl->Process = NULL;
    mdl->MappedSystemVa = mdlVirtual(mdl);
    mdl->MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
}

static VOID clearFrames(PMDL mdl)
{
    ULONG pages = spanPages(mdl->ByteOffset, mdl->ByteCount), i;
    for (i = 0; i < pages; ++i)
        mdlFrames(mdl)[i] = 0;
}

/* ------------------------------------- the gateway's user windows */

/* Record 0029, section 3.12. An MDL built from a window is marked by its
 * Process (which NT sets to the locking process for a user lock and no
 * driver interprets): the request, not the MDL, holds those pages. */
static struct { PVOID Thread; const WK_USER_RANGE *Ranges; ULONG Count; } userWindows[WK_MEM_USER_WINDOWS];
static UCHAR windowProcess;
#define WK_WINDOW_PROCESS ((PVOID)&windowProcess)
#define WK_SYSTEM_ARENA 0xC0000000UL

BOOLEAN WkMemUserWindow(PVOID thread, const WK_USER_RANGE *ranges, ULONG count)
{
    ULONG i, free = WK_MEM_USER_WINDOWS;
    if (!ranges) count = 0;
    /* Only WINWDM threads, which do not preempt one another, set and read
     * the windows (record 0029, section 3.1). */
    for (i = 0; i < WK_MEM_USER_WINDOWS; ++i) {
        if (userWindows[i].Thread == thread && thread) break;
        if (!userWindows[i].Thread && free == WK_MEM_USER_WINDOWS) free = i;
    }
    if (i == WK_MEM_USER_WINDOWS) {
        if (!count) return TRUE;
        if (free == WK_MEM_USER_WINDOWS || !thread) return FALSE;
        i = free;
    }
    userWindows[i].Thread = count ? thread : NULL;
    userWindows[i].Ranges = count ? ranges : NULL;
    userWindows[i].Count = count;
    return TRUE;
}

static const WK_USER_RANGE *windowRange(ULONG_PTR start, ULONG bytes, BOOLEAN write)
{
    PVOID thread = WkSchedCurrentThread();
    ULONG i, j;
    if (!thread) return NULL;
    for (i = 0; i < WK_MEM_USER_WINDOWS; ++i) {
        if (userWindows[i].Thread != thread) continue;
        for (j = 0; j < userWindows[i].Count; ++j) {
            const WK_USER_RANGE *r = &userWindows[i].Ranges[j];
            if (start >= r->User && start - r->User <= r->Bytes && bytes <= r->Bytes - (start - r->User) &&
                (!write || r->Write))
                return r;
        }
    }
    return NULL;
}

/* The frames of a window MDL, read through the alias's pages. */
static BOOLEAN windowFrames(PMDL mdl, ULONG_PTR alias)
{
    PPFN_NUMBER frames = mdlFrames(mdl);
    ULONG pages = spanPages(mdl->ByteOffset, mdl->ByteCount), i, frame;
    for (i = 0; i < pages; ++i) {
        if (!WkPlatPageFrame((PVOID)(alias + i * WK_PAGE), &frame)) return FALSE;
        frames[i] = frame;
    }
    return TRUE;
}

/* The pages are made present and locked through the VMM, then their frames
 * read. NT raises an exception for a page that cannot be, which its callers
 * catch with __try; there is no structured exception handling here, so the
 * failure is logged and the MDL marked WK_MDL_LOCK_FAILED, without
 * MDL_PAGES_LOCKED and with no frames, nothing held; mapping it or handing
 * it to a DMA adapter is then refused. */
BOOLEAN WkMmLockMdl(PMDL mdl, BOOLEAN write)
{
    PVOID start = (PUCHAR)mdl->StartVa + mdl->ByteOffset;
    mdl->MdlFlags &= ~WK_MDL_LOCK_FAILED;
    if ((PVOID)mdl->Process == WK_WINDOW_PROCESS) mdl->Process = NULL;
    /* A device writes into the pages of IoWriteAccess and IoModifyAccess. */
    if (!WkPlatLockPages(start, mdl->ByteCount, write)) {
        clearFrames(mdl);
        mdl->MdlFlags |= WK_MDL_LOCK_FAILED;
        WkPlatDebug("WINWDM: MmProbeAndLockPages: a page cannot be locked\r\n");
        return FALSE;
    }
    if (!fillFrames(mdl)) {
        WkPlatUnlockPages(start, mdl->ByteCount);
        clearFrames(mdl);
        mdl->MdlFlags |= WK_MDL_LOCK_FAILED;
        WkPlatDebug("WINWDM: MmProbeAndLockPages: a page not present after locking\r\n");
        return FALSE;
    }
    mdl->MdlFlags |= MDL_PAGES_LOCKED;
    if (write)
        mdl->MdlFlags |= MDL_WRITE_OPERATION;
    return TRUE;
}

static VOID NTAPI wkMmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    PVOID start = (PUCHAR)mdl->StartVa + mdl->ByteOffset;
    mdl->MdlFlags &= ~WK_MDL_LOCK_FAILED;
    /* A program's address from a driver asking with UserMode: only inside
     * the running thread's user window (record 0029, section 3.12); any
     * other fails as NT's probe does. A system address keeps the lock below
     * (a residual: NT raises an access violation there). */
    if (mode == UserMode && (ULONG_PTR)start < WK_SYSTEM_ARENA) {
        const WK_USER_RANGE *r = windowRange((ULONG_PTR)start, mdl->ByteCount, (BOOLEAN)(operation != IoReadAccess));
        if (!r || !windowFrames(mdl, (r->Alias + ((ULONG_PTR)start - r->User)) & ~(ULONG_PTR)WK_PAGE_MASK)) {
            clearFrames(mdl);
            mdl->MdlFlags |= WK_MDL_LOCK_FAILED;
            WkPlatDebug("WINWDM: MmProbeAndLockPages: a user range outside the caller's locked buffers\r\n");
            return;
        }
        mdl->Process = WK_WINDOW_PROCESS;
        mdl->MdlFlags |= MDL_PAGES_LOCKED;
        if (operation != IoReadAccess)
            mdl->MdlFlags |= MDL_WRITE_OPERATION;
        return;
    }
    (void)WkMmLockMdl(mdl, (BOOLEAN)(operation != IoReadAccess));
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
        !pagesOfMdl(mdl) && (PVOID)mdl->Process != WK_WINDOW_PROCESS;
}

/* Only what MmProbeAndLockPages locked is unlocked, by the MDL's span: an
 * MDL that MmAdvanceMdl moved on has had the pages it passed unlocked. */
VOID NTAPI wkMmUnlockPages(PMDL mdl)
{
    unmapOwn(mdl);
    if (probeLocked(mdl))
        WkPlatUnlockPages((PUCHAR)mdl->StartVa + mdl->ByteOffset, mdl->ByteCount);
    if ((PVOID)mdl->Process == WK_WINDOW_PROCESS)
        mdl->Process = NULL;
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

PVOID WkMapLockedMdl(PMDL mdl)
{
    ULONG pages, i, token;
    ULONG *frames;
    PUCHAR linear;
    WK_ADVANCED_MAP *map;
    if (!mdl) return NULL;
    if (mdl->MdlFlags & WK_MDL_LOCK_FAILED) {
        WkPlatDebug("WINWDM: MmMapLockedPages refused: the MDL's pages were not locked\r\n");
        return NULL;
    }
    if (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARENT_MAPPED_SYSTEM_VA))
        return mdl->MappedSystemVa;
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED))
        return NULL;                           /* no frames to map */
    pages = spanPages(mdl->ByteOffset, mdl->ByteCount);
    if (!mdl->ByteCount || mdl->ByteOffset >= WK_PAGE ||
        mdl->ByteCount > WK_MDL_MAX_PAGES * WK_PAGE ||
        sizeof(*mdl) + pages * sizeof(PFN_NUMBER) > (ULONG)(USHORT)mdl->Size)
        return NULL;
    /* The MDL's frames are PFN_NUMBERs; the platform takes ULONGs. */
    map = WkPoolAllocate(sizeof(*map) + pages * sizeof(ULONG));
    if (!map)
        return NULL;
    frames = (ULONG *)(map + 1);
    for (i = 0; i < pages; ++i)
        frames[i] = (ULONG)mdlFrames(mdl)[i];
    linear = WkPlatMapFrames(frames, pages);
    if (!linear) {
        WkPoolFree(map);
        return NULL;
    }
    map->Mdl = mdl;
    map->Base = linear;
    map->OriginalAddress = linear + mdl->ByteOffset;
    map->Pages = pages;
    map->Busy = FALSE;
    map->MayBeReadOnly = FALSE;
    token = WkPlatDisable();
    map->Next = advancedMaps;
    advancedMaps = map;
    WkPlatRestore(token);
    mdl->MappedSystemVa = linear + mdl->ByteOffset;
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    if (mdl->MdlFlags & MDL_PARTIAL)
        mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
    return mdl->MappedSystemVa;
}

static PVOID NTAPI wkMmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    if (mode == KernelMode) return WkMapLockedMdl(mdl);
    if (WkSehActive()) WkExRaiseStatus((unsigned long)STATUS_NOT_SUPPORTED);
    return NULL;
}

static PVOID NTAPI wkMmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG bugCheck, ULONG priority)
{
    PVOID mapped = NULL;
    (void)base;                    /* XP ignores RequestedAddress in kernel mode. */
    (void)priority;
    if (mode != KernelMode)
        return wkMmMapLockedPages(mdl, mode);

    /* XP SP3 RVAs 178f4 and 47a26: RAM keeps its cache attribute,
     * while I/O PFNs use the requested type. Windows 95 DDK VMM.H
     * provides no UC or WC physical commit. The legacy cache values
     * 3, 4 and 5 translate to WB, UC and WC (XP RVA 7a6a8). */
    if ((ULONG)cache <= 5 && mdl && WkIrql <= DISPATCH_LEVEL &&
        (!(mdl->MdlFlags & MDL_IO_SPACE) || cache == MmCached || (ULONG)cache == 3))
        mapped = WkMapLockedMdl(mdl);
    if (!mapped && bugCheck && (!mdl || !(mdl->MdlFlags & MDL_MAPPING_CAN_FAIL)))
        WkVxdBugCheck(0x3f);       /* NO_MORE_SYSTEM_PTES */
    return mapped;
}

/* XP DDK wdm.h and XP SP3 RVA 5f85e: protect the current MDL
 * span. The ledger retains the original span for eventual unmap. */
static NTSTATUS NTAPI wkMmProtectMdlSystemAddress(PMDL mdl, ULONG protection)
{
    WK_ADVANCED_MAP *map;
    WK_RESERVATION *reservation;
    BOOLEAN writable, wp, *mayBeReadOnly;
    NTSTATUS status = STATUS_NOT_SUPPORTED;
    ULONG token, pages, ownedPages;
    ULONG_PTR va, first, offset;
    if (!mdl || !(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))
        return (NTSTATUS)0xc0000019L;  /* STATUS_NOT_MAPPED_VIEW */
    switch (protection) {
    case 2: case 0x20:                 /* PAGE_READONLY, PAGE_EXECUTE_READ */
        writable = FALSE;
        break;
    case 4: case 0x40:                 /* PAGE_READWRITE, PAGE_EXECUTE_READWRITE */
        writable = TRUE;
        break;
    case 1: case 0x10:                 /* PAGE_NOACCESS, PAGE_EXECUTE */
        return STATUS_NOT_SUPPORTED;
    default:
        return (NTSTATUS)0xc0000045L;  /* STATUS_INVALID_PAGE_PROTECTION */
    }
    if (WkIrql > DISPATCH_LEVEL)
        return STATUS_INVALID_PARAMETER;
    wp = (BOOLEAN)(WkVmmSupervisorWriteProtect() != 0);
    if (!writable && !wp)
        return STATUS_NOT_SUPPORTED;
    token = WkPlatDisable();
    reservation = findReservation(NULL, mdl);
    for (map = advancedMaps; map && map->Mdl != mdl; map = map->Next)
        ;
    if (!reservation && !map) {
        WkPlatRestore(token);
        return writable && !wp ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
    }
    if (reservation ? reservation->Busy : map->Busy)
        goto refused;
    mayBeReadOnly = reservation ? &reservation->MayBeReadOnly : &map->MayBeReadOnly;
    if (writable && !wp && !*mayBeReadOnly) {
        WkPlatRestore(token);
        return STATUS_SUCCESS;
    }
    va = (ULONG_PTR)mdl->MappedSystemVa;
    first = va & ~(ULONG_PTR)WK_PAGE_MASK;
    pages = spanPages(va, mdl->ByteCount);
    ownedPages = reservation ? reservation->Mapped : map->Pages;
    offset = (first - (ULONG_PTR)(reservation ? reservation->Base : map->Base)) >> 12;
    if (!mdl->ByteCount || !pages || offset >= ownedPages || pages > ownedPages - offset)
        goto refused;
    if (reservation) reservation->Busy = TRUE;
    else map->Busy = TRUE;
    WkPlatRestore(token);
    if (WkPlatProtectFrames((PVOID)first, pages, writable))
        status = STATUS_SUCCESS;
    token = WkPlatDisable();
    if (status == STATUS_SUCCESS)
        *mayBeReadOnly = !writable || (*mayBeReadOnly && pages != ownedPages);
    if (reservation) reservation->Busy = FALSE;
    else map->Busy = FALSE;
refused:
    WkPlatRestore(token);
    return status;
}

static VOID NTAPI wkMmUnmapLockedPages(PVOID base, PMDL mdl)
{
    if (mdl && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) &&
        (base == mdl->MappedSystemVa ||
         (base && hasAdvancedMap(mdl, base))))
        unmapOwn(mdl);
}

/* ------------------------------------------------ WDM 1.20's MDLs */

/* XP DDK wdm.h:9657 and XP SP3 RVA 0x5f62e. Advancing to the end
 * is refused. Release passed ordinary locks immediately. Keep the
 * original mapping reservation for unmap even as the visible VA moves. */
static NTSTATUS NTAPI wkMmAdvanceMdl(PMDL mdl, ULONG bytes)
{
    ULONG newPages, passed, offset, count, i;
    PPFN_NUMBER frames;
    if (!mdl) return STATUS_INVALID_PARAMETER;
    frames = mdlFrames(mdl);
    if (bytes >= mdl->ByteCount)
        return STATUS_INVALID_PARAMETER_2;
    if (!bytes) return STATUS_SUCCESS;
    if ((mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && !findReservation(NULL, mdl) && !hasAdvancedMap(mdl, NULL))
        return STATUS_NOT_SUPPORTED;
    offset = mdl->ByteOffset + bytes;
    passed = offset >> 12;
    count = mdl->ByteCount - bytes;
    newPages = spanPages(offset & WK_PAGE_MASK, count);
    if (passed && probeLocked(mdl) && !WkPlatTryUnlockPages(mdl->StartVa, passed * WK_PAGE))
        return STATUS_UNSUCCESSFUL;
    for (i = 0; i < newPages; ++i)
        frames[i] = frames[i + passed];
    mdl->StartVa = (PUCHAR)mdl->StartVa + passed * WK_PAGE;
    mdl->ByteOffset = offset & WK_PAGE_MASK;
    mdl->ByteCount = count;
    /* XP DDK help describes the span only. XP SP3 tests MdlFlags bit 0
     * before updating MappedSystemVa (RVAs 0x5f67f, 0x5f6a5, 0x5f6db).
     * An inherited or pool VA stays put unless that bit is also set. */
    if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)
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
    BOOLEAN hosted95 = WkPlat31IsWindows95();
    if (!tag || !bytes || bytes > (hosted95 ? 0xffffffffUL - WK_PAGE_MASK : WK_MDL_MAX_PAGES * WK_PAGE))
        return NULL;
    pages = spanPages(0, bytes);
    r = WkPoolAllocate(sizeof(*r) + (pages - 1) * sizeof(r->Frames[0]));
    if (!r)
        return NULL;
    base = WkPlatReserve(pages);
    if (!base) {
        WkPoolFree(r);
        return NULL;
    }
    r->Base = base;
    r->Mapping = NULL;
    r->Mdl = NULL;
    r->Mapped = 0;
    r->Busy = FALSE;
    r->MayBeReadOnly = FALSE;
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
    const char *reason = "WINWDM: MmFreeMappingAddress of an address not reserved\r\n";
    ULONG token = WkPlatDisable();
    for (link = &reservations; *link; link = &(*link)->Next)
        if ((*link)->Base == base) {
            if ((*link)->Tag != tag)
                reason = "WINWDM: MmFreeMappingAddress refused: not the reservation's tag\r\n";
            else if ((*link)->Mapped || (*link)->Busy)
                reason = "WINWDM: MmFreeMappingAddress refused: an MDL is still mapped there\r\n";
            else {
                r = *link;
                *link = r->Next;
            }
            break;
        }
    WkPlatRestore(token);
    if (!r) {
        WkPlatDebug(reason);
        return;
    }
    WkPlatRelease(r->Base);
    WkPoolFree(r);
}

static PVOID NTAPI wkMmMapLockedPagesWithReservedMapping(PVOID base, ULONG tag, PMDL mdl, MEMORY_CACHING_TYPE cache)
{
    WK_RESERVATION *r;
    ULONG pages, i, token;
    BOOLEAN committed;

    if (!mdl || cache != MmCached || mdl->ByteOffset >= WK_PAGE ||
        !mdl->ByteCount || mdl->ByteCount > WK_MDL_MAX_PAGES * WK_PAGE ||
        (mdl->MdlFlags & WK_MDL_LOCK_FAILED) || !(mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_PARTIAL)) ||
        (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL |
                         MDL_PARTIAL_HAS_BEEN_MAPPED | MDL_PARENT_MAPPED_SYSTEM_VA)))
        return NULL;
    pages = spanPages(mdl->ByteOffset, mdl->ByteCount);
    if (sizeof(*mdl) + pages * sizeof(PFN_NUMBER) > (ULONG)(USHORT)mdl->Size)
        return NULL;
    token = WkPlatDisable();
    r = findReservation(base, NULL);
    if (!r || r->Tag != tag || r->Mapped || r->Busy || pages > r->Pages) {
        WkPlatRestore(token);
        WkPlatDebug("WINWDM: MmMapLockedPagesWithReservedMapping refused by reservation\r\n");
        return NULL;
    }
    r->Busy = TRUE;
    WkPlatRestore(token);
    /* Conversion storage belongs to the reservation, so mapping never
     * needs to allocate pool or reserve virtual addresses. */
    for (i = 0; i < pages; ++i)
        r->Frames[i] = (ULONG)mdlFrames(mdl)[i];
    committed = WkPlatCommitFrames(r->Base, r->Frames, pages);
    token = WkPlatDisable();
    r->Busy = FALSE;
    if (!committed) {
        WkPlatRestore(token);
        return NULL;
    }
    r->Mapped = pages;
    r->MayBeReadOnly = FALSE;
    r->Mdl = mdl;
    r->Mapping = r->Base + mdl->ByteOffset;
    mdl->MappedSystemVa = r->Mapping;
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    if (mdl->MdlFlags & MDL_PARTIAL)
        mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
    WkPlatRestore(token);
    return mdl->MappedSystemVa;
}

static VOID NTAPI wkMmUnmapReservedMapping(PVOID base, ULONG tag, PMDL mdl)
{
    ULONG token = WkPlatDisable();
    WK_RESERVATION *r = findReservation(NULL, mdl);
    if (!r || r->Busy || r->Tag != tag ||
        (base != r->Base && base != r->Mapping && base != mdl->MappedSystemVa)) {
        WkPlatRestore(token);
        WkPlatDebug("WINWDM: MmUnmapReservedMapping refused: not that tag's reservation with that MDL mapped\r\n");
        return;
    }
    r->Busy = TRUE;
    WkPlatRestore(token);
    clearReservedMdl(r);
}

/* Keep one uncommitted system page resident as an inaccessible sentinel.
 * Stage 2's start reserves it once, at PASSIVE_LEVEL; it stays for the life
 * of the resident loader. */
VOID WkVxd95BadPointerReserve(VOID)
{
    extern PVOID Wk600BadPointer;
    if (!Wk600BadPointer) Wk600BadPointer = WkPlatReserve(1);
}

/* The import binds the cell, whatever the importer's IRQL. Without the
 * reservation the name is refused, never bound to a NULL sentinel. */
PVOID WkVxd95BadPointerAddress(VOID)
{
    extern PVOID Wk600BadPointer;
    return Wk600BadPointer ? &Wk600BadPointer : NULL;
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
    mdl->Next = NULL;
    mdl->Process = NULL;
    mdl->MappedSystemVa = NULL;
    mdl->StartVa = NULL;
    mdl->ByteOffset = 0;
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
    { "MmProtectMdlSystemAddress", (PVOID)wkMmProtectMdlSystemAddress },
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
    { "ExInitializeZone", (PVOID)vmmExInitializeZone },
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
    { "ExAllocatePoolWithTagPriority", (PVOID)WkVxdAllocatePriorityPool },
    { NULL, NULL }
};
