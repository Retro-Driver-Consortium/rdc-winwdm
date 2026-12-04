/* The stand-in platform of the stage-2 memory, PCI and DMA host tests: a
 * modelled physical memory, a modelled PCI configuration space behind ports
 * CF8h and CFCh, object and IRQL stubs. Included once by each test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_VMM_MEM_MODEL_H
#define WINWDM_QA_VMM_MEM_MODEL_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"

/* Each test uses part of the model. */
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

/* ---------------------------------------------------------- memory */

#define MODEL_PAGES 8192
static struct { void *page; ULONG frame; } pages[MODEL_PAGES];
static ULONG nextFrame = 0x100;
static ULONG gapEvery = 2;                    /* pool pages: skip a frame after this many */
static ULONG poolPagesGiven;
static long liveBlocks, liveContiguous, liveMapped, liveObjects, livePages;
static int failPool, failPages;
/* Allocations let through before failPool takes effect: a failure aimed at
 * the second of a pair. */
static int passPool;
static ULONG contigBase = 0x200, lastHighestPage, lastAlign;
static int gapInContiguous, missingContiguousPage;
static int disableDepth;
static ULONG debugCount;
static char lastDebug[128];

static void addPage(void *page, ULONG frame)
{
    int i;
    for (i = 0; i < MODEL_PAGES; ++i)
        if (!pages[i].page) { pages[i].page = page; pages[i].frame = frame; return; }
    printf("FAIL model page table full\n");
    exit(1);
}

static void dropPages(void *base, ULONG count)
{
    ULONG n;
    int i;
    for (n = 0; n < count; ++n)
        for (i = 0; i < MODEL_PAGES; ++i)
            if (pages[i].page == (char *)base + n * 4096) { pages[i].page = NULL; break; }
}

/* Pool blocks keep their page count in a word before the block. */
PVOID WkPlatAllocate(ULONG bytes)
{
    ULONG count = (bytes + sizeof(ULONG_PTR) + 4095) / 4096, i;
    char *base;
    if (failPool) {
        if (passPool) --passPool;
        else { --failPool; return NULL; }
    }
    base = aligned_alloc(4096, count * 4096);
    memset(base, 0, count * 4096);
    for (i = 0; i < count; ++i) {
        addPage(base + i * 4096, nextFrame++);
        if (++poolPagesGiven % gapEvery == 0)
            ++nextFrame;
    }
    *(ULONG_PTR *)base = count;
    ++liveBlocks;
    return base + sizeof(ULONG_PTR);
}

VOID WkPlatFree(PVOID address)
{
    char *base = (char *)address - sizeof(ULONG_PTR);
    dropPages(base, (ULONG)*(ULONG_PTR *)base);
    free(base);
    --liveBlocks;
}

#define MODEL_HANDLES 64
static struct { void *base; ULONG count; int single; } handles[MODEL_HANDLES];

PVOID WkPlatAllocatePages(ULONG count, ULONG lowestPage, ULONG highestPage, ULONG alignPages, PULONG handle)
{
    ULONG i, first = contigBase;
    char *base;
    lastHighestPage = highestPage;
    lastAlign = alignPages;
    if (failPages) { --failPages; return NULL; }
    if (first < lowestPage) first = lowestPage;
    first = (first + alignPages - 1) & ~(alignPages - 1);
    if (first + count - 1 > highestPage)
        return NULL;
    for (i = 1; i < MODEL_HANDLES && handles[i].base; ++i)
        ;
    if (i == MODEL_HANDLES)
        return NULL;
    base = aligned_alloc(4096, count * 4096);
    memset(base, 0, count * 4096);
    handles[i].base = base;
    handles[i].count = count;
    for (ULONG n = 0; n < count; ++n)
        if (!n || !missingContiguousPage)
            addPage(base + n * 4096, first + n + (n != 0 && gapInContiguous));
    contigBase = first + count;
    *handle = i;
    ++liveContiguous;
    return base;
}

VOID WkPlatFreePages(ULONG handle)
{
    if (!handles[handle].base) { printf("FAIL a page handle freed twice or never given\n"); ++failures; return; }
    dropPages(handles[handle].base, handles[handle].count);
    free(handles[handle].base);
    handles[handle].base = NULL;
    if (handles[handle].single) --livePages;
    else --liveContiguous;
    handles[handle].single = 0;
}

/* Single pages (MmAllocatePagesForMdl): the frames the model has, each
 * given once, the first free one within the range asked; its contents as
 * PAGEZEROINIT leaves them. */
#define MODEL_FREE_FRAMES 16
static ULONG freeFrames[MODEL_FREE_FRAMES], freeFrameCount;
static ULONG pageAsks, lastPageLowest, lastPageHighest;
static int pageOutOfRange;       /* the model answers with a frame outside the range */
PVOID WkPlatAllocatePage(ULONG lowestPage, ULONG highestPage, PULONG handle, PULONG frame)
{
    ULONG i, h;
    char *base;
    ++pageAsks;
    lastPageLowest = lowestPage;
    lastPageHighest = highestPage;
    for (i = 0; i < freeFrameCount; ++i)
        if (freeFrames[i] && (pageOutOfRange || (freeFrames[i] >= lowestPage && freeFrames[i] <= highestPage)))
            break;
    if (i == freeFrameCount)
        return NULL;
    for (h = 1; h < MODEL_HANDLES && handles[h].base; ++h)
        ;
    if (h == MODEL_HANDLES)
        return NULL;
    base = aligned_alloc(4096, 4096);
    memset(base, 0, 4096);
    handles[h].base = base;
    handles[h].count = 1;
    handles[h].single = 1;
    addPage(base, freeFrames[i]);
    *frame = freeFrames[i];
    freeFrames[i] = 0;
    *handle = h;
    ++livePages;
    return base;
}

BOOLEAN WkPlatPageFrame(PVOID address, PULONG frame)
{
    int i;
    void *page = (void *)((uintptr_t)address & ~(uintptr_t)4095);
    for (i = 0; i < MODEL_PAGES; ++i)
        if (pages[i].page == page) { *frame = pages[i].frame; return TRUE; }
    return FALSE;
}

/* Page locks: a count of pages locked, each page's own count (a page
 * unlocked more often than locked counted in unlockedUnder), and a page that
 * will not lock. */
static long lockedPages, unlockedUnder;
static void *unlockablePage;
static int lastLockDirty;
#define MODEL_LOCKS 64
static struct { uintptr_t page; long count; } pageLocks[MODEL_LOCKS];
static long *lockOf(uintptr_t page)
{
    int i, empty = -1;
    for (i = 0; i < MODEL_LOCKS; ++i) {
        if (pageLocks[i].count && pageLocks[i].page == page) return &pageLocks[i].count;
        if (!pageLocks[i].count && empty < 0) empty = i;
    }
    if (empty < 0) { printf("FAIL model lock table full\n"); exit(1); }
    pageLocks[empty].page = page;
    return &pageLocks[empty].count;
}
static long pageLockCount(const void *address)
{
    uintptr_t page = (uintptr_t)address & ~(uintptr_t)4095;
    int i;
    for (i = 0; i < MODEL_LOCKS; ++i)
        if (pageLocks[i].count && pageLocks[i].page == page) return pageLocks[i].count;
    return 0;
}
BOOLEAN WkPlatLockPages(PVOID address, ULONG bytes, BOOLEAN dirty)
{
    lastLockDirty = dirty;
    uintptr_t first = (uintptr_t)address & ~(uintptr_t)4095, last, page;
    if (!bytes) return TRUE;
    last = ((uintptr_t)address + bytes - 1) & ~(uintptr_t)4095;
    for (page = first; page <= last; page += 4096)
        if ((void *)page == unlockablePage) return FALSE;
    for (page = first; page <= last; page += 4096)
        ++*lockOf(page);
    lockedPages += (long)((last - first) / 4096 + 1);
    return TRUE;
}
VOID WkPlatUnlockPages(PVOID address, ULONG bytes)
{
    uintptr_t first = (uintptr_t)address & ~(uintptr_t)4095, last, page;
    if (!bytes) return;
    last = ((uintptr_t)address + bytes - 1) & ~(uintptr_t)4095;
    for (page = first; page <= last; page += 4096) {
        long *n = lockOf(page);
        if (*n) --*n;
        else ++unlockedUnder;
    }
    lockedPages -= (long)((last - first) / 4096 + 1);
}

static ULONG lastMapPhysical, lastMapBytes;
PVOID WkPlatMapPhysical(ULONG physical, ULONG bytes)
{
    lastMapPhysical = physical;
    lastMapBytes = bytes;
    return (PVOID)(uintptr_t)(0x40000000ULL + physical);
}

static ULONG lastMapFrames[16], lastMapCount, lastUnmapCount;
PVOID WkPlatMapFrames(const ULONG *frames, ULONG count)
{
    char *base = aligned_alloc(4096, count * 4096);
    ULONG i;
    for (i = 0; i < count && i < 16; ++i)
        lastMapFrames[i] = frames[i];
    lastMapCount = count;
    ++liveMapped;
    for (i = 0; i < count; ++i)
        addPage(base + i * 4096, frames[i]);
    return base;
}

VOID WkPlatUnmapFrames(PVOID address, ULONG count)
{
    lastUnmapCount = count;
    dropPages(address, count);
    free(address);
    --liveMapped;
}

/* Reserved ranges: each its own block, its pages present only while
 * committed (refused when commitFails is set). */
static long liveReserved, liveCommitted;
static int failReserve, commitFails;
static ULONG lastCommitCount, lastCommitFrames[16];
PVOID WkPlatReserve(ULONG count)
{
    if (failReserve || !count) return NULL;
    ++liveReserved;
    return aligned_alloc(4096, count * 4096);
}
BOOLEAN WkPlatCommitFrames(PVOID base, const ULONG *frames, ULONG count)
{
    ULONG i;
    if (commitFails) return FALSE;
    lastCommitCount = count;
    for (i = 0; i < count; ++i) {
        if (i < 16) lastCommitFrames[i] = frames[i];
        addPage((char *)base + i * 4096, frames[i]);
    }
    liveCommitted += count;
    return TRUE;
}
VOID WkPlatDecommit(PVOID base, ULONG count)
{
    dropPages(base, count);
    liveCommitted -= count;
}
VOID WkPlatRelease(PVOID base)
{
    free(base);
    --liveReserved;
}

ULONG WkPlatDisable(VOID) { return (ULONG)++disableDepth; }
VOID WkPlatRestore(ULONG token) { if ((int)token != disableDepth) { printf("FAIL unbalanced mask\n"); ++failures; } --disableDepth; }

VOID WkPlatDebug(PCSTR text)
{
    ++debugCount;
    strncpy(lastDebug, text, sizeof(lastDebug) - 1);
}

/* ------------------------------------------------- objects and IRQL */

typedef struct { long refs; UCHAR kind; } OBJECT_HEAD;
PVOID WkObjectCreate(ULONG bytes, UCHAR kind, VOID (*remove)(PVOID body))
{
    OBJECT_HEAD *head = calloc(1, sizeof(OBJECT_HEAD) + bytes + 16);
    (void)remove;
    head->refs = 1;
    head->kind = kind;
    ++liveObjects;
    return head + 1;
}
BOOLEAN WkObjectIs(PVOID body, UCHAR kind) { return body && ((OBJECT_HEAD *)body - 1)->kind == kind; }
VOID WkObjectDereference(PVOID body)
{
    OBJECT_HEAD *head = (OBJECT_HEAD *)body - 1;
    if (--head->refs == 0) { free(head); --liveObjects; }
}

volatile KIRQL WkIrql;
static KIRQL highestIrql;
KIRQL FASTCALL WvKfRaiseIrql(KIRQL irql) { KIRQL old = WkIrql; WkIrql = irql; if (irql > highestIrql) highestIrql = irql; return old; }
VOID FASTCALL WvKfLowerIrql(KIRQL irql) { WkIrql = irql; }

/* --------------------------------------------- PCI configuration space */

typedef struct { ULONG bus, device, function; UCHAR space[256]; } FUNCTION_MODEL;
static FUNCTION_MODEL functions[16];
static int functionCount;
static ULONG configAddress;
static struct { ULONG offset, width; } writes[64];
static int writeCount;
static int badPortAccess;

static FUNCTION_MODEL *addFunction(ULONG bus, ULONG device, ULONG function, USHORT vendor, USHORT id)
{
    FUNCTION_MODEL *f = &functions[functionCount++];
    int i;
    f->bus = bus; f->device = device; f->function = function;
    for (i = 0; i < 256; ++i)
        f->space[i] = (UCHAR)(i ^ 0x5a);
    f->space[0] = (UCHAR)vendor; f->space[1] = (UCHAR)(vendor >> 8);
    f->space[2] = (UCHAR)id; f->space[3] = (UCHAR)(id >> 8);
    return f;
}

static FUNCTION_MODEL *addressed(void)
{
    int i;
    if (!(configAddress & 0x80000000UL))
        return NULL;
    for (i = 0; i < functionCount; ++i)
        if (functions[i].bus == ((configAddress >> 16) & 0xff) &&
            functions[i].device == ((configAddress >> 11) & 0x1f) &&
            functions[i].function == ((configAddress >> 8) & 7))
            return &functions[i];
    return NULL;
}

ULONG WkPlatPortRead(USHORT port, ULONG width)
{
    FUNCTION_MODEL *f = addressed();
    ULONG k = port - 0xcfc, value = 0, i;
    if (port == 0xcf8 && width == 4 && disableDepth) return configAddress;
    if (port < 0xcfc || port > 0xcff || k + width > 4 || !disableDepth) { ++badPortAccess; return 0; }
    if (!f)
        return width == 4 ? 0xffffffffUL : (1UL << (8 * width)) - 1;
    for (i = 0; i < width; ++i)
        value |= (ULONG)f->space[(configAddress & 0xfc) + k + i] << (8 * i);
    return value;
}

VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value)
{
    FUNCTION_MODEL *f;
    ULONG k = port - 0xcfc, i;
    if (!disableDepth) { ++badPortAccess; return; }
    if (port == 0xcf8) {
        if (width != 4) ++badPortAccess;
        configAddress = value;
        return;
    }
    if (port < 0xcfc || port > 0xcff || k + width > 4) { ++badPortAccess; return; }
    f = addressed();
    if (!f)
        return;
    if (writeCount < 64) {
        writes[writeCount].offset = (configAddress & 0xfc) + k;
        writes[writeCount].width = width;
        ++writeCount;
    }
    for (i = 0; i < width; ++i) {
        ULONG offset = (configAddress & 0xfc) + k + i;
        if (offset >= 4) f->space[offset] = (UCHAR)(value >> (8 * i));
    }
}

#endif
