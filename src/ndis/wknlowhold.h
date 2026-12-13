/* Shared memory below 1 MB while a miniport initializes on 98 SE and Me.
 * Design record 0129, "Shared memory below 1 MB during Initialize".
 *
 * The 98 family's NDIS.VXD serves NdisMAllocateSharedMemory from the lowest
 * free physical pages first. While the system still initializes, the VMM
 * serves _Allocate_Temp_V86_Data_Area from those same conventional pages,
 * and ESDI_506.PDR's failure path for that request returns through an
 * unbalanced stack. So, while a hold is open (the miniport's initialize), a
 * block whose physical start is below 1 MB is held and the request is made
 * again; every held block goes back when the hold closes. At most
 * WKN_LOW_HOLD_MAX blocks are held, whatever their size; for page-multiple
 * requests each covers at least one of the 256 pages below 1 MB and the
 * held blocks are disjoint, so together they hold at most 1 MB plus one
 * request. Past the bound, with no memory for
 * the list, or with no native free, the low block is given. If NDIS runs
 * out while blocks are held, a held block of the same length and cache
 * type is given instead of none.
 *
 * Header-only: the includer supplies KSPIN_LOCK, KeAcquireSpinLock,
 * ExAllocatePoolWithTag, ExFreePool, PHYSICAL_ADDRESS and NonPagedPool, and
 * may define WKN_LOW_PHYSICAL_LOW/HIGH for a host PHYSICAL_ADDRESS that is
 * not a LARGE_INTEGER. All functions run at PASSIVE_LEVEL, as the
 * allocation itself; no lock is held across a native call or a pool call.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNLOWHOLD_H
#define WINWDM_WKNLOWHOLD_H

#ifndef WKN_LOW_API
#define WKN_LOW_API __stdcall
#endif
#ifndef WKN_LOW_PHYSICAL_LOW
#define WKN_LOW_PHYSICAL_LOW(p) ((ULONG)((p).QuadPart & 0xffffffffUL))
#define WKN_LOW_PHYSICAL_HIGH(p) ((ULONG)((p).QuadPart >> 32))
#endif
#define WKN_LOW_LIMIT 0x100000UL
#define WKN_LOW_HOLD_MAX 256u
#define WKN_LOW_TAG 0x6f4c6b57UL         /* 'WkLo' */
#define WKN_LOW_BELOW_1MB(p) (!WKN_LOW_PHYSICAL_HIGH(p) && WKN_LOW_PHYSICAL_LOW(p) < WKN_LOW_LIMIT)

typedef VOID (WKN_LOW_API *WKN_LOW_ALLOCATE)(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
typedef VOID (WKN_LOW_API *WKN_LOW_FREE)(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);

typedef struct {
    PVOID Address;
    PHYSICAL_ADDRESS Physical;
    ULONG Length;
    BOOLEAN Cached;
} WKN_LOW_BLOCK;

/* Zeroed: closed, nothing held. */
typedef struct {
    KSPIN_LOCK Lock;
    WKN_LOW_BLOCK *Held;
    unsigned Count, Kept, Calls;
    ULONG FirstHigh;
    BOOLEAN Open, HighSeen, Locked;
} WKN_LOW_HOLD;

/* What a closed hold did, for the caller's trace. */
typedef struct {
    unsigned Held, Given, Calls;
    ULONG FirstHigh;
    BOOLEAN HighSeen;
} WKN_LOW_REPORT;

static VOID WknLowOpen(WKN_LOW_HOLD *h)
{
    PUCHAR p = (PUCHAR)h;
    unsigned long n = sizeof(*h);
    while (n--) *p++ = 0;
    KeInitializeSpinLock(&h->Lock);
    h->Locked = TRUE;
    h->Open = TRUE;
}

enum { WKN_LOW_GIVE, WKN_LOW_HELD, WKN_LOW_NEEDS_LIST };

/* Under the hold's lock. */
static int wknLowVerdict(WKN_LOW_HOLD *h, PVOID address, PHYSICAL_ADDRESS physical, ULONG length,
                         BOOLEAN cached, WKN_LOW_BLOCK **list, BOOLEAN noList)
{
    WKN_LOW_BLOCK *block;
    if (!h->Open || !address) return WKN_LOW_GIVE;
    if (!WKN_LOW_BELOW_1MB(physical)) {
        ++h->Calls;
        if (!h->HighSeen) {
            h->HighSeen = TRUE;
            h->FirstHigh = WKN_LOW_PHYSICAL_LOW(physical);
        }
        return WKN_LOW_GIVE;
    }
    if (!h->Held && *list) { h->Held = *list; *list = NULL; }
    if (!h->Held && !noList) return WKN_LOW_NEEDS_LIST;
    if (!h->Held || h->Count >= WKN_LOW_HOLD_MAX) {
        ++h->Calls;
        ++h->Kept;
        return WKN_LOW_GIVE;
    }
    block = &h->Held[h->Count++];
    block->Address = address;
    block->Physical = physical;
    block->Length = length;
    block->Cached = cached;
    return WKN_LOW_HELD;
}

/* NdisMAllocateSharedMemory through the hold: lower and release are the
 * native allocate and free, handle the native miniport handle. With the
 * hold closed (or never opened) this is the native call alone. */
static VOID WknLowAllocate(WKN_LOW_HOLD *h, WKN_LOW_ALLOCATE lower, WKN_LOW_FREE release, PVOID handle,
                           ULONG length, BOOLEAN cached, PVOID *virtualAddress, PHYSICAL_ADDRESS *physicalAddress)
{
    WKN_LOW_BLOCK *list = NULL;
    PVOID address;
    PHYSICAL_ADDRESS physical;
    PUCHAR zero;
    unsigned long n;
    KIRQL old;
    int verdict = WKN_LOW_GIVE;
    BOOLEAN noList = (BOOLEAN)!release;

    *virtualAddress = NULL;
    for (zero = (PUCHAR)physicalAddress, n = sizeof(*physicalAddress); n--; ) *zero++ = 0;
    if (!lower) return;
    if (!h || !h->Locked) {
        lower(handle, length, cached, virtualAddress, physicalAddress);
        return;
    }
    do {
        address = NULL;
        for (zero = (PUCHAR)&physical, n = sizeof(physical); n--; ) *zero++ = 0;
        lower(handle, length, cached, &address, &physical);
        for (;;) {
            KeAcquireSpinLock(&h->Lock, &old);
            verdict = wknLowVerdict(h, address, physical, length, cached, &list, noList);
            KeReleaseSpinLock(&h->Lock, old);
            if (verdict != WKN_LOW_NEEDS_LIST) break;
            list = ExAllocatePoolWithTag(NonPagedPool, WKN_LOW_HOLD_MAX * sizeof(*list), WKN_LOW_TAG);
            if (!list) noList = TRUE;
        }
    } while (verdict == WKN_LOW_HELD);
    if (!address) {
        unsigned i;
        KeAcquireSpinLock(&h->Lock, &old);
        for (i = h->Held ? h->Count : 0; i--; )
            if (h->Held[i].Length == length && h->Held[i].Cached == cached) {
                address = h->Held[i].Address;
                physical = h->Held[i].Physical;
                h->Held[i] = h->Held[--h->Count];
                ++h->Calls;
                ++h->Kept;
                break;
            }
        KeReleaseSpinLock(&h->Lock, old);
    }
    if (list) ExFreePool(list);
    *virtualAddress = address;
    *physicalAddress = physical;
}

/* The hold closes: nothing more is held, every held block goes back through
 * release (the same native free the allocation was checked against). Safe
 * to call again, and on a hold never opened. TRUE when it was open. */
static BOOLEAN WknLowClose(WKN_LOW_HOLD *h, WKN_LOW_FREE release, PVOID handle, WKN_LOW_REPORT *report)
{
    WKN_LOW_BLOCK *list;
    unsigned count, i;
    KIRQL old;
    BOOLEAN wasOpen;

    report->Held = report->Given = report->Calls = 0;
    report->FirstHigh = 0;
    report->HighSeen = FALSE;
    if (!h->Locked) return FALSE;
    KeAcquireSpinLock(&h->Lock, &old);
    wasOpen = h->Open;
    h->Open = FALSE;
    list = h->Held;
    count = h->Count;
    report->Held = count;
    report->Given = h->Kept;
    report->Calls = h->Calls;
    report->FirstHigh = h->FirstHigh;
    report->HighSeen = h->HighSeen;
    h->Held = NULL;
    h->Count = 0;
    KeReleaseSpinLock(&h->Lock, old);
    for (i = 0; release && i < count; ++i)
        release(handle, list[i].Length, list[i].Cached, list[i].Address, list[i].Physical);
    if (list) ExFreePool(list);
    return wasOpen;
}

#endif
