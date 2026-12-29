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
static int failPool, failPages, poisonPool;
static ULONG lockablePages = 128;
static int exceptionActive, poolRaises, mapRaises;
static ULONG bugCheckCode;
VOID NTAPI WkVxdBugCheck(ULONG code) { bugCheckCode = code; }

ULONGLONG WkVmmFreePageCounts(ULONG flags)
{
    CHECK(!flags);
    return (ULONGLONG)lockablePages << 32;
}

int WkSehActive(void) { return exceptionActive; }

VOID NTAPI WkExRaiseStatus(unsigned long status)
{
    CHECK(exceptionActive);
    if ((NTSTATUS)status == STATUS_NOT_SUPPORTED) ++mapRaises;
    else {
        CHECK((NTSTATUS)status == STATUS_INSUFFICIENT_RESOURCES);
        ++poolRaises;
    }
}
/* Allocations let through before failPool takes effect: a failure aimed at
 * the second of a pair. */
static int passPool;
static ULONG contigBase = 0x200, lastHighestPage, lastAlign, lastContiguousPages;
static int gapInContiguous, missingContiguousPage;
static int disableDepth;

static void checkMemoryServiceMask(const char *service)
{
    if (disableDepth) {
        printf("FAIL %s called with interrupts masked\n", service);
        ++failures;
    }
}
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

/* The scheduler's part of a free (vxd_sched.c): the last call, made with
 * interrupts masked and the block still there. */
static PVOID forgotten;
static SIZE_T forgottenBytes;
static ULONG forgets;
VOID WkSchedForgetMutants(PVOID start, SIZE_T bytes)
{
    forgotten = start;
    forgottenBytes = bytes;
    ++forgets;
    CHECK(disableDepth);
    if (bytes) (void)(*(volatile char *)start + ((volatile char *)start)[bytes - 1]);
}

/* A four-byte page count leaves the raw heap pointer at 4 mod 8. */
static PVOID lastHeapAllocation, lastHeapFree;
static ULONG heapAttempts, heapFrees;

PVOID WkPlatAllocate(ULONG bytes)
{
    ULONG count = (bytes + sizeof(ULONG) + 4095) / 4096, i;
    char *base;
    checkMemoryServiceMask(__func__);
    ++heapAttempts;
    if (failPool) {
        if (passPool) --passPool;
        else { --failPool; return NULL; }
    }
    base = aligned_alloc(4096, count * 4096);
    memset(base, poisonPool ? 0xa5 : 0, count * 4096);
    for (i = 0; i < count; ++i) {
        addPage(base + i * 4096, nextFrame++);
        if (++poolPagesGiven % gapEvery == 0)
            ++nextFrame;
    }
    *(ULONG *)base = count;
    ++liveBlocks;
    lastHeapAllocation = base + sizeof(ULONG);
    return lastHeapAllocation;
}

VOID WkPlatFree(PVOID address)
{
    char *base;
    checkMemoryServiceMask(__func__);
    ++heapFrees;
    lastHeapFree = address;
    CHECK(((ULONG_PTR)address & 4095) == sizeof(ULONG));
    if (((ULONG_PTR)address & 4095) != sizeof(ULONG))
        return;
    base = (char *)address - sizeof(ULONG);
    dropPages(base, *(ULONG *)base);
    free(base);
    --liveBlocks;
}

#define MODEL_HANDLES 128
enum MODEL_PAGE_KIND { MODEL_CONTIGUOUS, MODEL_SINGLE, MODEL_REGION };
static struct { void *base; ULONG count; enum MODEL_PAGE_KIND kind; } handles[MODEL_HANDLES];

PVOID WkPlatAllocatePages(ULONG count, ULONG lowestPage, ULONG highestPage, ULONG alignPages, PULONG handle)
{
    ULONG i, first = contigBase;
    char *base;
    checkMemoryServiceMask(__func__);
    lastContiguousPages = count;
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

PVOID WkPlatAllocateRegion(ULONG count, PULONG handle)
{
    ULONG i;
    void *base;

    checkMemoryServiceMask(__func__);
    *handle = 0;
    if (!count) return NULL;
    if (failPages) { --failPages; return NULL; }
    for (i = 1; i < MODEL_HANDLES && handles[i].base; ++i)
        ;
    if (i == MODEL_HANDLES) return NULL;
    base = aligned_alloc(4096, count * 4096);
    if (!base) return NULL;
    memset(base, 0, count * 4096);
    /* Virtual memory tests only need the linear range, not frame numbers. */
    handles[i].base = base;
    handles[i].count = count;
    handles[i].kind = MODEL_REGION;
    *handle = i;
    livePages += count;
    return base;
}

VOID WkPlatFreePages(ULONG handle)
{
    checkMemoryServiceMask(__func__);
    if (!handles[handle].base) { printf("FAIL a page handle freed twice or never given\n"); ++failures; return; }
    if (handles[handle].kind != MODEL_REGION)
        dropPages(handles[handle].base, handles[handle].count);
    free(handles[handle].base);
    handles[handle].base = NULL;
    if (handles[handle].kind == MODEL_CONTIGUOUS) --liveContiguous;
    else livePages -= handles[handle].count;
    handles[handle].kind = MODEL_CONTIGUOUS;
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
    checkMemoryServiceMask(__func__);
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
    handles[h].kind = MODEL_SINGLE;
    addPage(base, freeFrames[i]);
    *frame = freeFrames[i];
    freeFrames[i] = 0;
    *handle = h;
    ++livePages;
    return base;
}

/* The running WINWDM thread, for the user windows (record 0029, 3.12). */
static PVOID modelThread = (PVOID)1;
PVOID WkSchedCurrentThread(VOID) { return modelThread; }

BOOLEAN WkPlatPageFrame(PVOID address, PULONG frame)
{
    int i;
    void *page = (void *)((uintptr_t)address & ~(uintptr_t)4095);
    checkMemoryServiceMask(__func__);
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
    checkMemoryServiceMask(__func__);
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
    checkMemoryServiceMask(__func__);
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

static int unlockPagesFails;
BOOLEAN WkPlatTryUnlockPages(PVOID address, ULONG bytes)
{
    if (unlockPagesFails) return FALSE;
    WkPlatUnlockPages(address, bytes);
    return TRUE;
}

static ULONG lastMapPhysical, lastMapBytes, mapPhysicalCalls;
static ULONG memoryPlatform = 2;  /* WK_PLATFORM_3X */
ULONG WkPlatKind(VOID) { return memoryPlatform; }
static ULONG vmmVersion = 0x030a;

ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }

BOOLEAN WkPlat31IsWindows95(VOID)
{
    ULONG version = WkPlat31VmmVersion();
    return version >= 0x0400 && version < 0x040A;
}
PVOID WkPlatMapPhysical(ULONG physical, ULONG bytes)
{
    checkMemoryServiceMask(__func__);
    lastMapPhysical = physical;
    lastMapBytes = bytes;
    ++mapPhysicalCalls;
    return (PVOID)(uintptr_t)(0x40000000ULL + physical);
}

static ULONG lastMapFrames[16], lastMapCount, lastUnmapCount;
static BOOLEAN failMap;
PVOID WkPlatMapFrames(const ULONG *frames, ULONG count)
{
    char *base;
    ULONG i;
    checkMemoryServiceMask(__func__);
    if (failMap) return NULL;
    base = aligned_alloc(4096, count * 4096);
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
    checkMemoryServiceMask(__func__);
    lastUnmapCount = count;
    dropPages(address, count);
    free(address);
    --liveMapped;
}

/* Reserved ranges: each its own block, its pages present only while
 * committed. A failed commit rolls back the prefix. */
PVOID Wk600BadPointer;
static long liveReserved, liveCommitted;
static int failReserve, commitFails;
static ULONG failCommitAt;
static ULONG reserveCalls, commitCalls, decommitCalls, releaseCalls;
static ULONG lastCommitCount, lastCommitFrames[16];
static const ULONG ioBase = 0xc1200000UL;
static ULONG ioReserved, ioCommitted, ioLocked, ioFirstFrame;
static int ioLockFails, ioUnlockFails, ioWrongCache;
static ULONG protectedPages;
static PVOID protectedBase;
static BOOLEAN protectedWritable, failProtect, supervisorWp = TRUE;
ULONG WK_CDECL WkVmmSupervisorWriteProtect(VOID) { return supervisorWp; }
BOOLEAN WkPlatProtectFrames(PVOID base, ULONG count, BOOLEAN writable)
{
    checkMemoryServiceMask(__func__);
    if (failProtect || (!writable && !supervisorWp)) return FALSE;
    protectedBase = base;
    protectedPages = count;
    protectedWritable = writable;
    return TRUE;
}

PVOID WkPlatReserve(ULONG count)
{
    PVOID base;
    checkMemoryServiceMask(__func__);
    ++reserveCalls;
    if (failReserve || !count) return NULL;
    if (memoryPlatform == 1 && !ioReserved) {
        ++liveReserved;
        ioReserved = count;
        return (PVOID)(ULONG_PTR)ioBase;
    }
    base = aligned_alloc(4096, count * 4096);
    if (base) ++liveReserved;
    return base;
}

VOID WkPlatDecommit(PVOID base, ULONG count)
{
    checkMemoryServiceMask(__func__);
    ++decommitCalls;
    if ((ULONG_PTR)base == ioBase) {
        CHECK(count == ioCommitted && !ioLocked);
        ioCommitted = 0;
        liveCommitted -= count;
        return;
    }
    dropPages(base, count);
    liveCommitted -= count;
}

BOOLEAN WkPlatCommitFrames(PVOID base, const ULONG *frames, ULONG count)
{
    ULONG i;
    checkMemoryServiceMask(__func__);
    ++commitCalls;
    if (commitFails) return FALSE;
    for (i = 0; i < count; ++i) {
        if (i + 1 == failCommitAt) {
            if (i) WkPlatDecommit(base, i);
            return FALSE;
        }
        if (i < 16) lastCommitFrames[i] = frames[i];
        addPage((char *)base + i * 4096, frames[i]);
        ++liveCommitted;
    }
    lastCommitCount = count;
    return TRUE;
}

VOID WkPlatRelease(PVOID base)
{
    checkMemoryServiceMask(__func__);
    ++releaseCalls;
    if ((ULONG_PTR)base == ioBase) {
        CHECK(ioReserved && !ioLocked && !ioCommitted);
        ioReserved = 0;
    } else free(base);
    --liveReserved;
}

ULONG WkVmmPageCommit(ULONG page, ULONG count, ULONG pager, ULONG data, ULONG flags)
{
    checkMemoryServiceMask(__func__);
    (void)page;
    (void)count;
    (void)pager;
    (void)data;
    (void)flags;
    CHECK(0); /* The guarded path has its own fixture. */
    return 0;
}

ULONG WkVmmPageCommitPhys(ULONG page, ULONG count, ULONG frame, ULONG flags)
{
    checkMemoryServiceMask(__func__);
    CHECK(page == ioBase >> 12 && count == ioReserved && flags == 0x40020000UL);
    if (commitFails) return 0;
    ioCommitted = count;
    ioFirstFrame = frame;
    liveCommitted += count;
    return 1;
}

ULONG WkVmmLinPageLock(ULONG page, ULONG count, ULONG flags)
{
    checkMemoryServiceMask(__func__);
    CHECK(page == ioBase >> 12 && count == ioCommitted && !flags && !ioLocked);
    if (ioLockFails) return 0;
    ioLocked = count;
    return 1;
}

ULONG WkVmmLinPageUnLock(ULONG page, ULONG count, ULONG flags)
{
    checkMemoryServiceMask(__func__);
    CHECK(page == ioBase >> 12 && count == ioLocked && !flags);
    if (ioUnlockFails) return 0;
    ioLocked = 0;
    return 1;
}

ULONG WkVmmCopyPageTable(ULONG page, ULONG count, PULONG entry, ULONG flags)
{
    checkMemoryServiceMask(__func__);
    CHECK(page >= ioBase >> 12 && page - (ioBase >> 12) < ioLocked && count == 1 && !flags);
    *entry = ((ioFirstFrame + page - (ioBase >> 12)) << 12) | (ioWrongCache ? 0x1bUL : 3UL);
    return 1;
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

#ifdef WK_PCI_CMOS_TEST
static UCHAR cmosBytes[256], extendedCmosBytes[65536];
static ULONG cmosIndex, cmosExtendedIndex, cmosOperations;
#endif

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
#ifdef WK_PCI_CMOS_TEST
    if (disableDepth && width == 1 && (port == 0x71 || port == 0x76)) {
        ++cmosOperations;
        return port == 0x71 ? cmosBytes[cmosIndex & 0x7f] : extendedCmosBytes[cmosExtendedIndex];
    }
#endif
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
#ifdef WK_PCI_CMOS_TEST
    if (width == 1 && value <= 255) {
        switch (port) {
        case 0x70: ++cmosOperations; cmosIndex = value; return;
        case 0x71: ++cmosOperations; cmosBytes[cmosIndex & 0x7f] = (UCHAR)value; return;
        case 0x74: ++cmosOperations; cmosExtendedIndex = (cmosExtendedIndex & 0xff00) | value; return;
        case 0x75: ++cmosOperations; cmosExtendedIndex = (value << 8) | (cmosExtendedIndex & 0xff); return;
        case 0x76: ++cmosOperations; extendedCmosBytes[cmosExtendedIndex] = (UCHAR)value; return;
        }
    }
#endif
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
