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
static long liveBlocks, liveContiguous, liveMapped, liveObjects;
static int failPool, failPages;
/* Allocations let through before failPool takes effect: a failure aimed at
 * the second of a pair. */
static int passPool;
static ULONG contigBase = 0x200, lastHighestPage, lastAlign;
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
static struct { void *base; ULONG count; } handles[MODEL_HANDLES];

PVOID WkPlatAllocatePages(ULONG count, ULONG highestPage, ULONG alignPages, PULONG handle)
{
    ULONG i;
    char *base;
    lastHighestPage = highestPage;
    lastAlign = alignPages;
    if (failPages) { --failPages; return NULL; }
    if (contigBase + count - 1 > highestPage)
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
        addPage(base + n * 4096, contigBase + n);
    contigBase += count;
    *handle = i;
    ++liveContiguous;
    return base;
}

VOID WkPlatFreePages(ULONG handle)
{
    dropPages(handles[handle].base, handles[handle].count);
    free(handles[handle].base);
    handles[handle].base = NULL;
    --liveContiguous;
}

BOOLEAN WkPlatPageFrame(PVOID address, PULONG frame)
{
    int i;
    void *page = (void *)((uintptr_t)address & ~(uintptr_t)4095);
    for (i = 0; i < MODEL_PAGES; ++i)
        if (pages[i].page == page) { *frame = pages[i].frame; return TRUE; }
    return FALSE;
}

/* Page locks: a count of pages locked, and a page that will not lock. */
static long lockedPages;
static void *unlockablePage;
static int lastLockDirty;
BOOLEAN WkPlatLockPages(PVOID address, ULONG bytes, BOOLEAN dirty)
{
    lastLockDirty = dirty;
    uintptr_t first = (uintptr_t)address & ~(uintptr_t)4095, last, page;
    if (!bytes) return TRUE;
    last = ((uintptr_t)address + bytes - 1) & ~(uintptr_t)4095;
    for (page = first; page <= last; page += 4096)
        if ((void *)page == unlockablePage) return FALSE;
    lockedPages += (long)((last - first) / 4096 + 1);
    return TRUE;
}
VOID WkPlatUnlockPages(PVOID address, ULONG bytes)
{
    uintptr_t first = (uintptr_t)address & ~(uintptr_t)4095, last;
    if (!bytes) return;
    last = ((uintptr_t)address + bytes - 1) & ~(uintptr_t)4095;
    lockedPages -= (long)((last - first) / 4096 + 1);
}

static ULONG lastMapPhysical, lastMapBytes;
PVOID WkPlatMapPhysical(ULONG physical, ULONG bytes)
{
    lastMapPhysical = physical;
    lastMapBytes = bytes;
    return (PVOID)(uintptr_t)(0x40000000ULL + physical);
}

static ULONG lastMapFrames[16], lastMapCount;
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
    dropPages(address, count);
    free(address);
    --liveMapped;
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
static FUNCTION_MODEL functions[8];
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
    for (i = 0; i < width; ++i)
        f->space[(configAddress & 0xfc) + k + i] = (UCHAR)(value >> (8 * i));
}

#endif
