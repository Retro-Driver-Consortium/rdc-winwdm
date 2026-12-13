/* Page-aligned slices of NTKERN contiguous memory on the 98 family.
 * Design records 0119 and 0129. A 64 KB chunk uses one VMM alignment slot
 * regardless of how many small allocations it serves.
 *
 * Header-only: the includer supplies the kernel names as for wknlowhold.h.
 * The caller's lock protects the chunk list and page masks. Pool calls and
 * contiguous allocation and free run outside that lock.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNCHUNK_H
#define WINWDM_WKNCHUNK_H

#include "wknlowhold.h"

#define WKN_CHUNK_BYTES 0x10000UL
#define WKN_CHUNK_PAGES 16u
#define WKN_CHUNK_SLICE_MAX 0x8000UL

typedef struct WKN_CHUNK {
    struct WKN_CHUNK *Next;
    PVOID Address;
    PHYSICAL_ADDRESS Physical;
    ULONG Used;                         /* one bit per page */
} WKN_CHUNK;

/* Zeroed: no chunks. */
typedef struct {
    WKN_CHUNK *Chunks;
} WKN_CHUNK_POOL;

/* Under the lock, return an empty chunk for the caller to free unlocked. */
static WKN_CHUNK *WknChunkRelease(WKN_CHUNK_POOL *pool, WKN_CHUNK *chunk, ULONG pages)
{
    WKN_CHUNK **link;

    chunk->Used &= ~pages;
    if (!chunk->Used)
        for (link = &pool->Chunks; *link; link = &(*link)->Next)
            if (*link == chunk) {
                *link = chunk->Next;
                return chunk;
            }
    return NULL;
}

static VOID WknChunkFree(WKN_CHUNK *chunk, WKN_LOW_FREE release, BOOLEAN cached)
{
    release(NULL, WKN_CHUNK_BYTES, cached, chunk->Address, chunk->Physical);
    ExFreePool(chunk);
}

/* The first run of `pages` free pages in a chunk, as a bit mask; 0 when
 * none. Under the lock. */
static ULONG wknChunkRun(const WKN_CHUNK *chunk, unsigned pages)
{
    ULONG run = (1UL << pages) - 1;
    unsigned first;
    for (first = 0; first + pages <= WKN_CHUNK_PAGES; ++first)
        if (!(chunk->Used & (run << first))) return run << first;
    return 0;
}

static unsigned wknChunkLowestBit(ULONG mask)
{
    unsigned bit = 0;
    while (!(mask & 1)) { mask >>= 1; ++bit; }
    return bit;
}

/* A slice of `length` bytes (at most WKN_CHUNK_SLICE_MAX) from a listed chunk,
 * or from a new one taken through the adapter's hold. */
static BOOLEAN WknChunkSlice(WKN_CHUNK_POOL *pool, KSPIN_LOCK *lock, WKN_LOW_HOLD *hold,
    WKN_LOW_ALLOCATE allocate, WKN_LOW_FREE release, ULONG tag, ULONG length, BOOLEAN cached,
    WKN_CHUNK **sliceChunk, ULONG *slicePages, PVOID *virtualAddress, PHYSICAL_ADDRESS *physicalAddress)
{
    ULONG pages = (length >> 12) + ((length & 0xfffUL) != 0);
    WKN_CHUNK *chunk, *fresh = NULL;
    ULONG mask = 0;
    KIRQL old;
    int tries;

    if (!pages || pages > WKN_CHUNK_PAGES) return FALSE;
    for (tries = 0; tries < 2; ++tries) {
        KeAcquireSpinLock(lock, &old);
        for (chunk = pool->Chunks; chunk; chunk = chunk->Next)
            if ((mask = wknChunkRun(chunk, pages)) != 0) break;
        if (!chunk && fresh) {
            fresh->Next = pool->Chunks;
            pool->Chunks = chunk = fresh;
            mask = wknChunkRun(chunk, pages);
            fresh = NULL;
        }
        if (chunk) {
            unsigned first = wknChunkLowestBit(mask);
            chunk->Used |= mask;
            *sliceChunk = chunk;
            *slicePages = mask;
            *virtualAddress = (PUCHAR)chunk->Address + ((ULONG)first << 12);
            *physicalAddress = chunk->Physical;
            physicalAddress->QuadPart += (ULONG)first << 12;
        }
        KeReleaseSpinLock(lock, old);
        if (fresh) {                    /* another caller made room first */
            WknChunkFree(fresh, release, cached);
        }
        if (chunk) return TRUE;
        if (tries) break;
        fresh = ExAllocatePoolWithTag(NonPagedPool, sizeof(*fresh), tag);
        if (!fresh) break;
        fresh->Next = NULL;
        fresh->Address = NULL;
        fresh->Physical.QuadPart = 0;
        fresh->Used = 0;
        /* The first request supplies the chunk's cached flag. Later slices
         * share the chunk regardless of their flag; NTKERN's
         * MmAllocateContiguousMemory takes no cache argument. */
        WknLowAllocate(hold, allocate, release, NULL, WKN_CHUNK_BYTES, cached,
                       &fresh->Address, &fresh->Physical);
        if (!fresh->Address) break;
    }
    if (fresh) ExFreePool(fresh);
    return FALSE;
}

#endif
