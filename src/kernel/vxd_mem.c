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
    ULONG Pages;
} CONTIGUOUS;

static CONTIGUOUS contiguous[WK_CONTIGUOUS_SLOTS];

/* The highest frame whose every byte is at or below highest. */
static ULONG lastFrame(ULONG highest)
{
    if ((highest & WK_PAGE_MASK) == WK_PAGE_MASK)
        return highest >> 12;
    return (highest >> 12) ? (highest >> 12) - 1 : 0;
}

PVOID WkContiguousAllocate(SIZE_T bytes, ULONG highest, PULONG physical)
{
    ULONG pages, handle = 0, frame = 0, slot, token;
    PVOID address;
    if (!bytes || bytes > WK_MDL_MAX_PAGES * WK_PAGE || highest < WK_PAGE_MASK)
        return NULL;
    pages = (ULONG)((bytes + WK_PAGE_MASK) >> 12);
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
    address = WkPlatAllocatePages(pages, lastFrame(highest), 1, &handle);
    /* The platform is asked for the limit; its answer is checked anyway,
     * since a device would write wherever the frame says. */
    if (address && (!WkPlatPageFrame(address, &frame) || frame + pages - 1 > lastFrame(highest) ||
                    frame + pages - 1 < frame)) {
        WkPlatFreePages(handle);
        address = NULL;
    }
    if (!address) {
        contiguous[slot].Address = NULL;
        return NULL;
    }
    contiguous[slot].Handle = handle;
    contiguous[slot].Pages = pages;
    contiguous[slot].Address = address;
    if (physical)
        *physical = frame << 12;
    return address;
}

VOID WkContiguousFree(PVOID address)
{
    ULONG slot, handle = 0, token;
    BOOLEAN found = FALSE;
    if (!address)
        return;
    token = WkPlatDisable();
    for (slot = 0; slot < WK_CONTIGUOUS_SLOTS; ++slot)
        if (contiguous[slot].Address == address) {
            handle = contiguous[slot].Handle;
            contiguous[slot].Address = NULL;
            found = TRUE;
            break;
        }
    WkPlatRestore(token);
    if (found)
        WkPlatFreePages(handle);
    else
        WkPlatDebug("WINWDM: MmFreeContiguousMemory of an unknown address\r\n");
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
    ULONG physical = 0, last;
    PVOID address;
    (void)cache;
    if (lowest.HighPart || lowest.QuadPart < 0)
        return NULL;
    address = WkContiguousAllocate(bytes, highestOf(highest), &physical);
    if (!address)
        return NULL;
    /* The platform takes no lower limit or boundary; a block that misses
     * them is refused rather than handed to a device that cannot use it. */
    last = physical + (ULONG)bytes - 1;
    if (physical < lowest.LowPart ||
        (boundary.LowPart && !boundary.HighPart &&
         (physical & ~(boundary.LowPart - 1)) != (last & ~(boundary.LowPart - 1)))) {
        WkContiguousFree(address);
        return NULL;
    }
    return address;
}

static VOID NTAPI wkMmFreeContiguousMemory(PVOID address)
{
    WkContiguousFree(address);
}

/* The block is known by its address; the length and the type it was asked
 * with change nothing here. */
static VOID NTAPI wkMmFreeContiguousMemorySpecifyCache(PVOID address, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    (void)bytes; (void)cache;
    WkContiguousFree(address);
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

static VOID unmapOwn(PMDL mdl)
{
    if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) {
        WkPlatUnmapFrames((PVOID)((ULONG_PTR)mdl->MappedSystemVa & ~(ULONG_PTR)WK_PAGE_MASK),
            spanPages((ULONG_PTR)mdl->ByteOffset, mdl->ByteCount));
        mdl->MdlFlags &= ~(MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED);
        mdl->MappedSystemVa = NULL;
    }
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

/* Only what MmProbeAndLockPages locked is unlocked: not nonpaged pool, not
 * a partial MDL, which shares its source's pages. */
static VOID NTAPI wkMmUnlockPages(PMDL mdl)
{
    unmapOwn(mdl);
    if ((mdl->MdlFlags & MDL_PAGES_LOCKED) && !(mdl->MdlFlags & (MDL_PARTIAL | MDL_SOURCE_IS_NONPAGED_POOL)))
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
