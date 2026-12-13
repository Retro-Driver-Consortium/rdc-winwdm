/* Route B's 98 SE page-backed nonpaged allocations (record 0134).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6RPAGES_H
#define WKN6RPAGES_H

#include "../kernel/wdxp9xversion.h"

ULONG WK_CDECL WkN6RVmmVersion(void);
long WK_CDECL WkN6RVmmRegOpen(unsigned long, const char *, unsigned long *);
long WK_CDECL WkN6RVmmRegRead(unsigned long, const char *, unsigned long *,
    unsigned long *, void *, unsigned long *);
long WK_CDECL WkN6RVmmRegClose(unsigned long);
ULONG WK_CDECL WkN6RVmmPageAllocate(ULONG pages, PVOID *base);
ULONG WK_CDECL WkN6RVmmPageFree(ULONG handle, ULONG flags);
ULONG WK_CDECL WkN6RVmmCopyPtes(ULONG page, ULONG count, PULONG pte, ULONG flags);
ULONGLONG WK_CDECL WkN6RVmmFreePageCounts(ULONG flags);

#define SYS9X_PAGE 0x1000UL
#define SYS9X_PAGE_MASK (SYS9X_PAGE - 1)
/* The route's own ceiling on the image's page blocks (the reserve apart);
 * below it the machine decides: a block is refused when it would leave
 * fewer lockable pages (VMM's _GetFreePageCount EDX) than the floor, a
 * quarter of those lockable when the route started, 16 MiB at least. */
#define SYS9X_PAGE_CAP 0x8000000UL
#define SYS9X_PAGE_FLOOR_MIN 0x1000UL    /* pages: 16 MiB */

typedef enum { SYS9X_PAGE_LIVE, SYS9X_PAGE_PENDING, SYS9X_PAGE_RELEASING } SYS9X_PAGE_STATE;

typedef struct SYS9X_PAGES {
    struct SYS9X_PAGES *Next;
    ULONG_PTR Base;
    ULONG Handle, Bytes;
    SYS9X_PAGE_STATE State;
    BOOLEAN InteriorReported, RepeatReported;
    BOOLEAN Exempt;                      /* the reserve's: outside SYS9X_PAGE_CAP */
#ifdef WKN6_PAGEWATCH
    PULONG Ptes;                         /* each page's entry when given out */
    ULONG Pages, WatchAt;
    BOOLEAN WatchReported;
#endif
} SYS9X_PAGES;

#ifdef WKN6_PAGEWATCH
#ifndef WKN6_TRACE
#error "WKN6_PAGEWATCH is a trace build: define WKN6_TRACE as well"
#endif
/* DIAGNOSTIC (the 98 SE page swap of me0e/DIAG.md): each block's page
 * entries are kept when it is given out and read again at the layer's
 * entries; the first change is traced with the entry, its caller and the
 * last SYS9X_WATCH_EVENTS allocation and free decisions. */
#define SYS9X_WATCH_EVENTS 16
#define SYS9X_WATCH_STRIDE 16            /* pages read past the first and last per entry */
#define SYS9X_WATCH_TAG 0x57396b57UL     /* 'Wk9W' */

typedef struct SYS9X_WATCH_EVENT {
    const char *What;
    ULONG Address, Pc, Decision;
} SYS9X_WATCH_EVENT;

static SYS9X_WATCH_EVENT sys9xWatchEvents[SYS9X_WATCH_EVENTS];
static ULONG sys9xWatchAt;
static int sys9xWatching;

void WkN6Sys9xWatchNote(const char *what, PVOID address, PVOID pc, ULONG decision)
{
    SYS9X_WATCH_EVENT *event;
    KIRQL old;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    event = &sys9xWatchEvents[sys9xWatchAt++ % SYS9X_WATCH_EVENTS];
    event->What = what;
    event->Address = (ULONG)(ULONG_PTR)address;
    event->Pc = (ULONG)(ULONG_PTR)pc;
    event->Decision = decision;
    KeLowerIrql(old);
    /* Every native free of a page-aligned address, where it came from. */
    if (decision == 'N' && address && !((ULONG_PTR)address & SYS9X_PAGE_MASK)) {
        WkN6SysTrace("WKN6R: native free page-aligned api=");
        WkN6SysTrace(what);
        WkN6SysTraceValue(" va=", (ULONG)(ULONG_PTR)address);
        WkN6SysTraceValue(" pc=", (ULONG)(ULONG_PTR)pc);
        WkN6SysTrace("\n");
    }
}

#endif

static SYS9X_PAGES *sys9xPages;
static ULONG sys9xPageCharge, sys9xPageAcquiring, sys9xBadPageFrees;
/* Bytes of the charge outside SYS9X_PAGE_CAP; lockable pages when the
 * route started; whether this start's first refusal was traced. */
static ULONG sys9xPageExempt, sys9xLockableStart;
static int sys9xPageRefusalTraced;
static int sys9xSePages, sys9xPageDraining, sys9xPageStopped;

#ifdef WKN6_PAGEWATCH
/* 1: page index of record reads as given out (or cannot be read). */
static int sys9xWatchPage(const SYS9X_PAGES *record, ULONG index, PULONG now)
{
    ULONG pte = 0;
    if (!WkN6RVmmCopyPtes((ULONG)(record->Base >> 12) + index, 1, &pte, 0)) return 1;
    *now = pte;
    return (pte & 1) && (pte & ~SYS9X_PAGE_MASK) == (record->Ptes[index] & ~SYS9X_PAGE_MASK);
}

void WkN6Sys9xPageWatch(const char *where, PVOID pc)
{
    SYS9X_PAGES *record;
    SYS9X_WATCH_EVENT events[SYS9X_WATCH_EVENTS];
    ULONG index = 0, i, n, at = 0, before = 0, now = 0, base = 0;
    int changed = 0;
    KIRQL old;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xWatching) {
        KeLowerIrql(old);
        return;
    }
    sys9xWatching = 1;
    for (record = sys9xPages; record && !changed; record = record->Next) {
        if (record->State != SYS9X_PAGE_LIVE || !record->Base || !record->Ptes || record->WatchReported)
            continue;
        n = record->Pages > SYS9X_WATCH_STRIDE + 2 ? SYS9X_WATCH_STRIDE + 2 : record->Pages;
        for (i = 0; i < n && !changed; ++i) {
            /* The first page, the last, then a window that walks the block. */
            index = i == 0 ? 0 : i == 1 ? record->Pages - 1 : record->WatchAt++ % record->Pages;
            if (!sys9xWatchPage(record, index, &now)) changed = 1;
        }
        if (changed) {
            record->WatchReported = TRUE;
            base = (ULONG)record->Base;
            before = record->Ptes[index];
            at = sys9xWatchAt;
            for (i = 0; i < SYS9X_WATCH_EVENTS; ++i) events[i] = sys9xWatchEvents[(at + i) % SYS9X_WATCH_EVENTS];
        }
    }
    sys9xWatching = 0;
    KeLowerIrql(old);
    if (!changed) return;
    /* Each line whole through the trace build's writer (port 0xE9). */
    WkN6SysTraceValue("WKN6R: page owner changed base=", base);
    WkN6SysTraceValue(" page=", index);
    WkN6SysTraceValue(" old=", before);
    WkN6SysTraceValue(" new=", now);
    WkN6SysTrace(" at=");
    WkN6SysTrace(where);
    WkN6SysTraceValue(" pc=", (ULONG)(ULONG_PTR)pc);
    WkN6SysTrace("\n");
    /* Oldest first. */
    for (i = 0; i < SYS9X_WATCH_EVENTS; ++i) {
        if (!events[i].What) continue;
        WkN6SysTraceValue("WKN6R: page owner recent n=", at + i - SYS9X_WATCH_EVENTS);
        WkN6SysTraceValue(" decision=", events[i].Decision);
        WkN6SysTrace(" what=");
        WkN6SysTrace(events[i].What);
        WkN6SysTraceValue(" va=", events[i].Address);
        WkN6SysTraceValue(" pc=", events[i].Pc);
        WkN6SysTrace("\n");
    }
}
#endif

static void sys9xPagesStart(void)
{
    unsigned minor;
    KIRQL old;

    /* Me needs only the VMM version. FE and SE share VMM 4.10. */
    sys9xSePages = WkN6RVmmVersion() == 0x040aUL &&
        Wk9xQueryVersion(WkN6RVmmRegOpen, WkN6RVmmRegRead, WkN6RVmmRegClose, &minor) == 2222 &&
        minor == 10;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    /* Retain accounting and diagnostics across a start with outstanding work. */
    if (!sys9xPages && !sys9xPageAcquiring && !sys9xPageCharge && !sys9xPageDraining)
        sys9xBadPageFrees = 0;
    sys9xPageStopped = 0;
    sys9xPageRefusalTraced = 0;
    KeLowerIrql(old);
    if (sys9xSePages && !sys9xLockableStart)
        sys9xLockableStart = (ULONG)(WkN6RVmmFreePageCounts(0) >> 32);
}

/* Lockable pages the route leaves to the system (SYS9X_PAGE_CAP). */
static ULONG sys9xPageFloor(void)
{
    ULONG floor = sys9xLockableStart / 4;
    return floor > SYS9X_PAGE_FLOOR_MIN ? floor : SYS9X_PAGE_FLOOR_MIN;
}

int WkN6Sys9xSePages(void)
{
    return sys9xSePages;
}

/* The 98 family has one processor. DISPATCH_LEVEL protects the lists and
 * the byte charge, including a VMM call still in progress. VMM's page
 * release can wait on the memory-manager mutex (record 0109). */
static void sys9xDrainPages(void)
{
    SYS9X_PAGES *record, **link;
    ULONG_PTR base;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xPageDraining) {
        KeLowerIrql(old);
        return;
    }
    sys9xPageDraining = 1;
    for (;;) {
        for (record = sys9xPages; record; record = record->Next)
            if (record->State == SYS9X_PAGE_PENDING) break;
        if (!record) break;
        /* VMM can reuse the base before the call returns. Retry by handle. */
        base = record->Base;
        record->Base = 0;
        record->State = SYS9X_PAGE_RELEASING;
        KeLowerIrql(old);
        if (WkN6RVmmPageFree(record->Handle, 0)) {
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            for (link = &sys9xPages; *link && *link != record; link = &(*link)->Next) {}
            if (!*link || record->State != SYS9X_PAGE_RELEASING) break;
            *link = record->Next;
            sys9xPageCharge -= record->Bytes;
            if (record->Exempt) sys9xPageExempt -= record->Bytes;
            KeLowerIrql(old);
#ifdef WKN6_PAGEWATCH
            if (record->Ptes) ExFreePool(record->Ptes);
#endif
            ExFreePool(record);
            KeRaiseIrql(DISPATCH_LEVEL, &old);
        } else {
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            record->Base = base;
        }
    }
    /* A failed release is retried at a later PASSIVE_LEVEL entry. */
    for (record = sys9xPages; record; record = record->Next)
        if (record->State == SYS9X_PAGE_RELEASING) record->State = SYS9X_PAGE_PENDING;
    sys9xPageDraining = 0;
    KeLowerIrql(old);
}

/* PASSIVE_LEVEL only. exempt: the reserve's block, outside the cap. */
static PVOID sys9xAllocatePages(SIZE_T size, int exempt)
{
    SYS9X_PAGES *record;
    ULONG bytes, pages, pte, i, lockable, charge;
    ULONG_PTR base;
    PVOID address = NULL;
    KIRQL old;
    int refused, trace = 0;

    if (size > SYS9X_PAGE_CAP) return NULL;
    bytes = ((ULONG)size + SYS9X_PAGE_MASK) & ~SYS9X_PAGE_MASK;
    lockable = (ULONG)(WkN6RVmmFreePageCounts(0) >> 32);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    charge = sys9xPageCharge - sys9xPageExempt;
    refused = sys9xPageStopped || (!exempt && bytes > SYS9X_PAGE_CAP - charge) ||
        lockable < sys9xPageFloor() || lockable - sys9xPageFloor() < bytes / SYS9X_PAGE;
    if (refused) {
        if (!sys9xPageStopped && !sys9xPageRefusalTraced) trace = sys9xPageRefusalTraced = 1;
        KeLowerIrql(old);
        /* Once a start: what was asked, the route's charge and the lockable pages left. */
        if (trace) {
            WkN6Sys9xTracePair("WKN6R: page route refused bytes=", bytes, " charge=", charge);
            WkN6Sys9xTracePair("WKN6R: page route lockable pages=", lockable, " floor=", sys9xPageFloor());
        }
        return NULL;
    }
    sys9xPageCharge += bytes;
    if (exempt) sys9xPageExempt += bytes;
    sys9xPageAcquiring += bytes;
    KeLowerIrql(old);
    record = ExAllocatePoolWithTag(NonPagedPool, sizeof(*record), SYS_TAG);
    if (record) {
        pages = bytes / SYS9X_PAGE;
#ifdef WKN6_PAGEWATCH
        record->Ptes = ExAllocatePoolWithTag(NonPagedPool, pages * sizeof(ULONG), SYS9X_WATCH_TAG);
        record->Pages = pages;
        record->WatchAt = 0;
        record->WatchReported = FALSE;
#endif
        record->Handle = WkN6RVmmPageAllocate(pages, &address);
        if (record->Handle) {
            base = (ULONG_PTR)address;
            i = 0;
            if (base && !(base & SYS9X_PAGE_MASK) && (ULONG_PTR)-1 - base >= bytes - 1) {
                /* VMM.H PTE flags. The 98 SE ev-diag2 debugcon trace reads
                 * pte=0f890267 for an openhci PG_SYS PAGEFIXED page (record
                 * 0134), so leave U/S out of the present, writable, write-back test. */
                for (; i < pages; ++i) {
                    if (!WkN6RVmmCopyPtes((ULONG)(base >> 12) + i, 1, &pte, 0) ||
                        (pte & 0x9bUL) != 3) break;
#ifdef WKN6_PAGEWATCH
                    if (record->Ptes) record->Ptes[i] = pte;
#endif
                }
            }
            record->Base = i == pages ? base : 0;
            record->Bytes = bytes;
            record->State = i == pages ? SYS9X_PAGE_LIVE : SYS9X_PAGE_PENDING;
            record->InteriorReported = record->RepeatReported = FALSE;
            record->Exempt = exempt != 0;
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            record->Next = sys9xPages;
            sys9xPages = record;
            sys9xPageAcquiring -= bytes;
            KeLowerIrql(old);
            if (i == pages) {
                SYS9X_WATCH_NOTE("page-route alloc", address, NULL, 'A');
                return address;
            }
            sys9xDrainPages();
            return NULL;
        }
#ifdef WKN6_PAGEWATCH
        if (record->Ptes) ExFreePool(record->Ptes);
#endif
        ExFreePool(record);
    }
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    sys9xPageCharge -= bytes;
    if (exempt) sys9xPageExempt -= bytes;
    sys9xPageAcquiring -= bytes;
    KeLowerIrql(old);
    return NULL;
}

/* TRUE means the caller must use the routed result, even on failure. */
int WkN6Sys9xTryPool(POOL_TYPE pool, SIZE_T size, PVOID *result)
{
    if (!sys9xSePages || KeGetCurrentIrql() != PASSIVE_LEVEL) return 0;
    sys9xDrainPages();
    /* The Windows 2000 DDK wdm.h assigns the nonpaged base types 0, 2, 4 and 6. */
    if ((ULONG)pool >= 8 || ((ULONG)pool & 1) || size < SYS9X_PAGE) return 0;
    if (result) *result = sys9xAllocatePages(size, 0);
    return 1;
}

static void sys9xReportBadFree(BOOLEAN *reported, ULONG_PTR address)
{
    if (*reported) return;
    *reported = TRUE;
    ++sys9xBadPageFrees;
    WkN6Sys9xTrace("WKN6R: invalid routed free=", (ULONG)address);
}

static int sys9xQueuePageFree(PVOID address)
{
    SYS9X_PAGES *record;
    ULONG_PTR base = (ULONG_PTR)address;
    KIRQL old;
    int found = 0;

    KeRaiseIrql(DISPATCH_LEVEL, &old);
    for (record = sys9xPages; record; record = record->Next) {
        if (!record->Base || base - record->Base >= record->Bytes) continue;
        if (base != record->Base) sys9xReportBadFree(&record->InteriorReported, base);
        else if (record->State == SYS9X_PAGE_LIVE) record->State = SYS9X_PAGE_PENDING;
        else sys9xReportBadFree(&record->RepeatReported, base);
        found = 1;
        break;
    }
    KeLowerIrql(old);
    return found;
}

int WkN6Sys9xTryFree(PVOID address)
{
    int routed;
    if (!sys9xSePages) return 0;
    routed = sys9xQueuePageFree(address);
    sys9xDrainPages();
    return routed;
}

static void sys9xMissingReserveRecord(PVOID address)
{
    KIRQL old;

    KeRaiseIrql(DISPATCH_LEVEL, &old);
    /* Without a handle, we cannot confirm release or drop the charge. */
    ++sys9xBadPageFrees;
    WkN6Sys9xTrace("WKN6R: reserve page record missing=", (ULONG)(ULONG_PTR)address);
    KeLowerIrql(old);
}

static int sys9xPagesStop(void)
{
    KIRQL old;
    if (sys9xPages) sys9xDrainPages();
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xPageCharge || sys9xPages || sys9xPageAcquiring || sys9xPageDraining) {
        KeLowerIrql(old);
        return 0;
    }
    sys9xPageStopped = 1;
    KeLowerIrql(old);
    return 1;
}

#endif
