/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "wdxp9x.h"
#include <ntddk.h>
#include "wdxp9xpages.h"

PVOID WkAvsMap9xPages(PMDL mdl);
VOID WkAvsUnmap9xPages(PMDL mdl);

static ULONG source = 0x1c2UL;
#define ALIAS 0xc0400UL
enum fault { None, NoServices, BadSource, ReserveFailed, BadAlias,
             SecondCommitFailed, LockFailed, BadAliasPte };
static enum fault fault;
static unsigned acquired, committed, locked, freed, mdlsFreed;
static unsigned failUnlock, failFree;

PVOID ExAllocatePool(ULONG type, SIZE_T bytes) { (void)type; return malloc(bytes); }
VOID ExFreePool(PVOID p) { free(p); }
VOID MmUnlockPages(PMDL mdl) { assert(!acquired && !locked && mdl); }
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock) { assert(!*lock); *lock = 1; return 0; }
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { assert(*lock && !old); *lock = 0; }
VOID IoFreeMdl(PMDL mdl) { assert(mdl && !mdl->MappedSystemVa); ++mdlsFreed; }

static const PFN_NUMBER frames[] = { 23, 11 };

static unsigned long WK_CDECL reserve(unsigned long arena, unsigned long count, unsigned long flags)
{
    assert(arena == 0x80080000UL && count == 2 && flags == 8 && !acquired);
    if (fault == ReserveFailed) return 0xffffffffUL;
    acquired = 1;
    return fault == BadAlias ? 0x90000000UL : ALIAS * PAGE_SIZE;
}

static unsigned long WK_CDECL commit(unsigned long page, unsigned long count,
                                     unsigned long frame, unsigned long flags)
{
    assert(acquired && !locked && committed < 2);
    assert(page == ALIAS + committed && count == 1 && frame == frames[committed] && flags == 0x20000);
    if (fault == SecondCommitFailed && committed == 1) return 0;
    ++committed;
    return 1;
}

static unsigned long WK_CDECL lock(unsigned long page, unsigned long count, unsigned long flags)
{
    assert(acquired && committed == 2 && !locked && page == ALIAS && count == 2 && !flags);
    if (fault == LockFailed) return 0;
    return locked = 1;
}

static unsigned long WK_CDECL unlock(unsigned long page, unsigned long count, unsigned long flags)
{
    assert(page == ALIAS && count == 2 && !flags && locked);
    if (failUnlock) { --failUnlock; return 0; }
    locked = 0;
    return 1;
}

static unsigned long WK_CDECL release(unsigned long linear, unsigned long flags)
{
    assert(acquired && !locked && !flags);
    assert(linear == (fault == BadAlias ? 0x90000000UL : ALIAS * PAGE_SIZE));
    if (failFree) { --failFree; return 0; }
    acquired = committed = 0;
    ++freed;
    return 1;
}

const WK_XP_9X_PAGES *WkW120ReservedPageServices(void)
{
    static const WK_XP_9X_PAGES services = {
        .Reserve = reserve, .Free = release, .CommitPhys = commit, .Lock = lock, .Unlock = unlock
    };
    return fault == NoServices ? NULL : &services;
}

BOOLEAN WkW120QueryPageEntry(ULONG page, PULONG entry)
{
    if (page >= source && page < source + 2) {
        assert(!acquired);
        *entry = (frames[page - source] << 12) | (fault == BadSource ? 0x1f : 7);
        return TRUE;
    }
    assert(page >= ALIAS && page < ALIAS + 2 && locked);
    *entry = (frames[page - ALIAS] << 12) | (fault == BadAliasPte ? 7 : 3);
    return TRUE;
}

int main(void)
{
    struct { MDL Mdl; PFN_NUMBER Pfn[2]; } region = {
        .Mdl = { .StartVa = (PVOID)(ULONG_PTR)(source * PAGE_SIZE), .MdlFlags = MDL_PAGES_LOCKED,
                 .ByteOffset = 4080, .ByteCount = 32 },
        .Pfn = {23, 11}
    };
    PVOID alias = WkAvsMap9xPages(&region.Mdl);
    assert(alias == (PVOID)(ALIAS * PAGE_SIZE));
    assert(locked && acquired && committed == 2 && !freed);
    WkAvsUnmap9xPages(&region.Mdl);
    assert(freed == 1 && !acquired && !committed && !locked);
    for (fault = NoServices; fault <= BadAliasPte; ++fault) {
        freed = 0;
        assert(!WkAvsMap9xPages(&region.Mdl));
        assert(!acquired && !committed && !locked);
        assert(freed == (unsigned)(fault >= BadAlias));
    }
    fault = None;
    region.Pfn[1] = 12;
    assert(!WkAvsMap9xPages(&region.Mdl) && !acquired);
    region.Pfn[1] = 11;
    region.Mdl.MdlFlags = 0;
    assert(!WkAvsMap9xPages(&region.Mdl) && !acquired);
    region.Mdl.MdlFlags = MDL_PAGES_LOCKED | MDL_MAPPED_TO_SYSTEM_VA;
    assert(!WkAvsMap9xPages(&region.Mdl) && !acquired);
    region.Mdl.MdlFlags = MDL_PAGES_LOCKED;
    region.Mdl.ByteCount = 0;
    assert(!WkAvsMap9xPages(&region.Mdl) && !acquired);
    region.Mdl.ByteCount = 32;
    region.Mdl.StartVa = (PVOID)(WK_9X_USER_PROBE - PAGE_SIZE);
    assert(!WkAvsMap9xPages(&region.Mdl) && !acquired);
    source = 0x80000UL;
    region.Mdl.StartVa = (PVOID)(ULONG_PTR)(source * PAGE_SIZE);
    assert(WkAvsMap9xPages(&region.Mdl) == (PVOID)(ALIAS * PAGE_SIZE));
    failUnlock = failFree = 1;
    WkAvsUnmap9xPages(&region.Mdl);
    assert(acquired && locked && mdlsFreed == 1);
    assert(!WkAvsMap9xPages(NULL) && acquired && !locked && mdlsFreed == 1);
    assert(!WkAvsMap9xPages(NULL) && !acquired && mdlsFreed == 2);

    fault = BadAliasPte;
    failUnlock = 2;
    assert(!WkAvsMap9xPages(&region.Mdl) && acquired && locked);
    WkAvsUnmap9xPages(&region.Mdl);
    assert(acquired && locked && mdlsFreed == 2);
    fault = None;
    assert(!WkAvsMap9xPages(NULL) && !acquired && mdlsFreed == 3);
    WkAvsUnmap9xPages(NULL);
    puts("avstream_map9x_test: VMM alias, cache qualification and mapping rollback passed");
    return 0;
}
