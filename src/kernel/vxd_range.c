/* The range-list exports on the Windows 95 host below WDM level 6.00.
 *
 * Written clean-room from public material only: the Windows 2000 and XP
 * DDK ntddk.h range-list declarations, ReactOS sdk/lib/rtl/rangelist.c
 * (behaviour) and a disassembly of the retail Windows XP SP3 x86
 * ntoskrnl.exe range exports. The specification is in record 0094,
 * section "Range lists", which lists the retail addresses read.
 *
 * Each entry is its own pool node on the list's ListHead, kept in
 * ascending start order (equal starts in insertion order). Entries are
 * never merged; overlapping entries stay separate nodes. No call takes a
 * lock: the caller serializes every call on a list, callbacks included.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"

#ifndef STATUS_RANGE_LIST_CONFLICT
#define STATUS_RANGE_LIST_CONFLICT ((NTSTATUS)0xC0000282L)
#endif
#ifndef STATUS_RANGE_NOT_FOUND
#define STATUS_RANGE_NOT_FOUND ((NTSTATUS)0xC000028CL)
#endif

#ifndef STATUS_UNSUCCESSFUL
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001L)
#endif

typedef struct RANGE_NODE {
    LIST_ENTRY Link;            /* first: a LIST_ENTRY pointer is the node */
    RTL_RANGE Range;
} RANGE_NODE;

static RANGE_NODE *nodeOf(PLIST_ENTRY link)
{
    return (RANGE_NODE *)link;
}

static BOOLEAN overlaps(ULONGLONG s1, ULONGLONG e1, ULONGLONG s2, ULONGLONG e2)
{
    return (BOOLEAN)(s1 <= e2 && s2 <= e1);
}

static void unlinkNode(RANGE_NODE *node)
{
    node->Link.Blink->Flink = node->Link.Flink;
    node->Link.Flink->Blink = node->Link.Blink;
}

/* Links node before the first entry whose start is above its start. */
static void linkSorted(PRTL_RANGE_LIST list, RANGE_NODE *node)
{
    PLIST_ENTRY at = list->ListHead.Flink;
    while (at != &list->ListHead && nodeOf(at)->Range.Start <= node->Range.Start)
        at = at->Flink;
    node->Link.Flink = at;
    node->Link.Blink = at->Blink;
    at->Blink->Flink = &node->Link;
    at->Blink = &node->Link;
}

static RANGE_NODE *newNode(ULONGLONG start, ULONGLONG end, UCHAR attributes, UCHAR flags,
                           PVOID userData, PVOID owner)
{
    RANGE_NODE *node = WkPoolAllocate(sizeof(*node));
    if (!node) return NULL;
    node->Range.Start = start;
    node->Range.End = end;
    node->Range.UserData = userData;
    node->Range.Owner = owner;
    node->Range.Attributes = attributes;
    node->Range.Flags = flags;
    return node;
}

static BOOLEAN pairConflicts(const RTL_RANGE *a, const RTL_RANGE *b)
{
    return (BOOLEAN)(overlaps(a->Start, a->End, b->Start, b->End) &&
        !((a->Flags & RTL_RANGE_SHARED) && (b->Flags & RTL_RANGE_SHARED)));
}

/* Recomputes every entry's conflict bit from the entries now present. */
static void refreshConflicts(PRTL_RANGE_LIST list)
{
    PLIST_ENTRY a, b;
    for (a = list->ListHead.Flink; a != &list->ListHead; a = a->Flink) {
        RTL_RANGE *range = &nodeOf(a)->Range;
        BOOLEAN conflict = FALSE;
        for (b = list->ListHead.Flink; b != &list->ListHead && !conflict; b = b->Flink)
            conflict = (BOOLEAN)(b != a && pairConflicts(range, &nodeOf(b)->Range));
        range->Flags = (UCHAR)(conflict ? range->Flags | RTL_RANGE_CONFLICT
                                        : range->Flags & ~RTL_RANGE_CONFLICT);
    }
}

static BOOLEAN conflictsWithList(PRTL_RANGE_LIST list, const RTL_RANGE *range)
{
    PLIST_ENTRY at;
    for (at = list->ListHead.Flink; at != &list->ListHead; at = at->Flink)
        if (pairConflicts(range, &nodeOf(at)->Range)) return TRUE;
    return FALSE;
}

static VOID NTAPI initializeList(PRTL_RANGE_LIST list)
{
    list->ListHead.Flink = list->ListHead.Blink = &list->ListHead;
    list->Flags = 0;
    list->Count = 0;
    list->Stamp = 0;
}

static VOID NTAPI freeList(PRTL_RANGE_LIST list)
{
    PLIST_ENTRY at = list->ListHead.Flink;
    while (at != &list->ListHead) {
        PLIST_ENTRY next = at->Flink;
        WkPoolFree(nodeOf(at));
        at = next;
    }
    list->ListHead.Flink = list->ListHead.Blink = &list->ListHead;
    list->Flags = 0;
    list->Count = 0;
}

static NTSTATUS NTAPI addRange(PRTL_RANGE_LIST list, ULONGLONG start, ULONGLONG end,
                               UCHAR attributes, ULONG flags, PVOID userData, PVOID owner)
{
    RANGE_NODE *node;
    /* Flag bits other than ADD_IF_CONFLICT and ADD_SHARED are ignored. */
    if (start > end) return STATUS_INVALID_PARAMETER;
    node = newNode(start, end, attributes,
                   (UCHAR)((flags & RTL_RANGE_LIST_ADD_SHARED) ? RTL_RANGE_SHARED : 0), userData, owner);
    if (!node) return STATUS_INSUFFICIENT_RESOURCES;
    if (!(flags & RTL_RANGE_LIST_ADD_IF_CONFLICT) && conflictsWithList(list, &node->Range)) {
        WkPoolFree(node);
        return STATUS_RANGE_LIST_CONFLICT;
    }
    linkSorted(list, node);
    ++list->Count;
    ++list->Stamp;
    refreshConflicts(list);
    return STATUS_SUCCESS;
}

static void deleteNode(PRTL_RANGE_LIST list, RANGE_NODE *node)
{
    unlinkNode(node);
    WkPoolFree(node);
    --list->Count;
    ++list->Stamp;
}

static NTSTATUS NTAPI deleteRange(PRTL_RANGE_LIST list, ULONGLONG start, ULONGLONG end, PVOID owner)
{
    PLIST_ENTRY at;
    for (at = list->ListHead.Flink; at != &list->ListHead; at = at->Flink) {
        RANGE_NODE *node = nodeOf(at);
        if (node->Range.Start == start && node->Range.End == end && node->Range.Owner == owner) {
            deleteNode(list, node);
            refreshConflicts(list);
            return STATUS_SUCCESS;
        }
    }
    return STATUS_RANGE_NOT_FOUND;
}

static NTSTATUS NTAPI deleteOwnersRanges(PRTL_RANGE_LIST list, PVOID owner)
{
    PLIST_ENTRY at = list->ListHead.Flink;
    while (at != &list->ListHead) {
        PLIST_ENTRY next = at->Flink;
        if (nodeOf(at)->Range.Owner == owner) deleteNode(list, nodeOf(at));
        at = next;
    }
    refreshConflicts(list);
    return STATUS_SUCCESS;
}

/* Retail: a target with a non-zero count is refused; the source's flags,
 * count and stamp are taken first and the entries appended in order; on
 * an allocation failure the target is freed (RtlFreeRangeList), which
 * leaves it empty with flags and count 0 and the source's stamp. */
static NTSTATUS NTAPI copyList(PRTL_RANGE_LIST copy, PRTL_RANGE_LIST source)
{
    PLIST_ENTRY at;
    if (copy->Count) return STATUS_INVALID_PARAMETER;
    copy->Flags = source->Flags;
    copy->Count = source->Count;
    copy->Stamp = source->Stamp;
    for (at = source->ListHead.Flink; at != &source->ListHead; at = at->Flink) {
        const RTL_RANGE *from = &nodeOf(at)->Range;
        RANGE_NODE *node = newNode(from->Start, from->End, from->Attributes, from->Flags,
                                   from->UserData, from->Owner);
        if (!node) {
            freeList(copy);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        node->Link.Flink = &copy->ListHead;
        node->Link.Blink = copy->ListHead.Blink;
        copy->ListHead.Blink->Flink = &node->Link;
        copy->ListHead.Blink = &node->Link;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI getFirstRange(PRTL_RANGE_LIST list, PRTL_RANGE_LIST_ITERATOR iterator, PRTL_RANGE *range)
{
    iterator->RangeListHead = &list->ListHead;
    iterator->MergedHead = NULL;
    iterator->Stamp = list->Stamp;
    if (list->ListHead.Flink == &list->ListHead) {
        iterator->Current = NULL;
        *range = NULL;
        return STATUS_NO_MORE_ENTRIES;
    }
    iterator->Current = list->ListHead.Flink;
    *range = &nodeOf(list->ListHead.Flink)->Range;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI getNextRange(PRTL_RANGE_LIST_ITERATOR iterator, PRTL_RANGE *range, BOOLEAN forwards)
{
    /* ListHead is the list's first member, so its address is the list's. */
    PRTL_RANGE_LIST list = (PRTL_RANGE_LIST)iterator->RangeListHead;
    PLIST_ENTRY step;
    if (iterator->Stamp != list->Stamp) return STATUS_INVALID_PARAMETER;
    if (!iterator->Current) {
        *range = NULL;
        return STATUS_NO_MORE_ENTRIES;
    }
    step = forwards ? ((PLIST_ENTRY)iterator->Current)->Flink : ((PLIST_ENTRY)iterator->Current)->Blink;
    if (step == iterator->RangeListHead) {
        iterator->Current = NULL;
        *range = NULL;
        return STATUS_NO_MORE_ENTRIES;
    }
    iterator->Current = step;
    *range = &nodeOf(step)->Range;
    return STATUS_SUCCESS;
}

/* The scans of RtlIsRangeAvailable and RtlFindRange follow the retail
 * XP SP3 walk (record 0094, "Range lists"). An entry blocks the window
 * [start, end] when it overlaps it by the retail test below and no
 * excuse applies: SHARED_OK with a shared entry, an attribute in the
 * mask, NULL_CONFLICT_OK with a NULL owner, or, asked last, the caller's
 * routine returning TRUE. The walk steps the way RtlGetNextRange does and
 * ignores its status: once the list's stamp differs from the stamp the
 * walk began with, a step does not move and the same entry is looked at
 * again. A routine must therefore not change the list (record 0094). */
static BOOLEAN scanOverlaps(const RTL_RANGE *entry, ULONGLONG start, ULONGLONG end)
{
    return (BOOLEAN)(start >= entry->Start ? entry->End >= start : end >= entry->Start);
}

typedef struct SCAN {
    PRTL_RANGE_LIST List;
    ULONG Stamp;
    BOOLEAN SharedOk, NullOk;
    UCHAR Mask;
    PVOID Context;
    PRTL_CONFLICT_RANGE_CALLBACK Routine;
} SCAN;

static BOOLEAN excused(const SCAN *scan, RTL_RANGE *entry)
{
    if (scan->SharedOk && (entry->Flags & RTL_RANGE_SHARED)) return TRUE;
    if (entry->Attributes & scan->Mask) return TRUE;
    if (scan->NullOk && !entry->Owner) return TRUE;
    return (BOOLEAN)(scan->Routine && scan->Routine(scan->Context, entry));
}

#define SCAN_BLOCKED 0
#define SCAN_FREE 1
#define SCAN_STUCK 2

/* Walks from *at towards the head: SCAN_FREE when nothing blocks [start,
 * end]; SCAN_BLOCKED with *at the blocking entry. Forwards, the walk ends
 * at the first entry starting above end (nothing later overlaps).
 * Backwards (RtlFindRange) with a stale stamp, an entry that does not
 * overlap the window gives SCAN_STUCK: retail would look at it again
 * forever without calling anything (record 0094, deviation). */
static int scanFree(const SCAN *scan, PLIST_ENTRY *at, ULONGLONG start, ULONGLONG end, BOOLEAN forwards)
{
    PLIST_ENTRY head = &scan->List->ListHead, cur = *at;
    while (cur != head) {
        RTL_RANGE *entry = &nodeOf(cur)->Range;
        BOOLEAN stale = (BOOLEAN)(scan->List->Stamp != scan->Stamp);
        if (forwards && end < entry->Start) return SCAN_FREE;
        if (!scanOverlaps(entry, start, end)) {
            if (stale && !forwards) return SCAN_STUCK;
        } else if (!excused(scan, entry)) {
            *at = cur;
            return SCAN_BLOCKED;
        }
        if (scan->List->Stamp == scan->Stamp) cur = forwards ? cur->Flink : cur->Blink;
    }
    return SCAN_FREE;
}

static void scanBegin(SCAN *scan, PRTL_RANGE_LIST list, ULONG flags, UCHAR mask, PVOID context,
                      PRTL_CONFLICT_RANGE_CALLBACK routine)
{
    scan->List = list;
    scan->Stamp = list->Stamp;
    scan->SharedOk = (BOOLEAN)((flags & RTL_RANGE_LIST_SHARED_OK) != 0);
    scan->NullOk = (BOOLEAN)((flags & RTL_RANGE_LIST_NULL_CONFLICT_OK) != 0);
    scan->Mask = mask;
    scan->Context = context;
    scan->Routine = routine;
}

/* No check of start against end: retail applies its overlap test as it
 * is, and always returns STATUS_SUCCESS. */
static NTSTATUS NTAPI isRangeAvailable(PRTL_RANGE_LIST list, ULONGLONG start, ULONGLONG end, ULONG flags,
                                       UCHAR mask, PVOID context, PRTL_CONFLICT_RANGE_CALLBACK routine,
                                       PBOOLEAN available)
{
    SCAN scan;
    PLIST_ENTRY at = list->ListHead.Flink;
    scanBegin(&scan, list, flags, mask, context, routine);
    *available = (BOOLEAN)(scanFree(&scan, &at, start, end, TRUE) == SCAN_FREE);
    return STATUS_SUCCESS;
}

static ULONGLONG alignDown(ULONGLONG value, ULONG alignment)
{
    return value - value % alignment;
}

/* Retail: bad arguments give STATUS_INVALID_PARAMETER, no room gives
 * STATUS_UNSUCCESSFUL. The search starts at the top of the window, walks
 * the list from its last entry down and, at each blocking entry, moves
 * the window below that entry's start and walks on from it. */
static NTSTATUS NTAPI findRange(PRTL_RANGE_LIST list, ULONGLONG minimum, ULONGLONG maximum, ULONG length,
                                ULONG alignment, ULONG flags, UCHAR mask, PVOID context,
                                PRTL_CONFLICT_RANGE_CALLBACK routine, ULONGLONG *found)
{
    SCAN scan;
    PLIST_ENTRY at;
    ULONGLONG candidate;
    /* Deviation 1: retail divides by the alignment before testing it (a
     * zero alignment faults there); here it is refused with the status
     * retail's own test gives. */
    if (!length || !alignment) return STATUS_INVALID_PARAMETER;
    if (minimum > maximum || maximum - minimum < (ULONGLONG)length - 1 || minimum + alignment < minimum)
        return STATUS_INVALID_PARAMETER;
    candidate = alignDown(maximum - ((ULONGLONG)length - 1), alignment);
    if (candidate < minimum) return STATUS_INVALID_PARAMETER;
    scanBegin(&scan, list, flags, mask, context, routine);
    at = list->ListHead.Blink;
    for (;;) {
        ULONGLONG blocker;
        int result = scanFree(&scan, &at, candidate, candidate + ((ULONGLONG)length - 1), FALSE);
        if (result == SCAN_FREE) {
            *found = candidate;
            return STATUS_SUCCESS;
        }
        /* Deviation 2: the routine changed the list and the walk is stuck
         * on an entry below which it cannot move; retail never returns. */
        if (result == SCAN_STUCK) return STATUS_UNSUCCESSFUL;
        blocker = nodeOf(at)->Range.Start;
        if (blocker < length) return STATUS_UNSUCCESSFUL;
        candidate = alignDown(blocker - length, alignment);
        if (candidate < minimum) return STATUS_UNSUCCESSFUL;
    }
}

/* Retail: each gap of the 64-bit space not covered by a source entry is
 * added to the target in ascending order by RtlAddRange (attributes,
 * flags, user data and owner 0); the first failing add ends the call
 * with its status and the gaps already added stay. An empty source adds
 * nothing. */
static NTSTATUS NTAPI invertList(PRTL_RANGE_LIST inverted, PRTL_RANGE_LIST source)
{
    PLIST_ENTRY at;
    ULONGLONG next = 0;                 /* the lowest address not yet covered */
    BOOLEAN done = FALSE;               /* covered up to the top of the space */
    NTSTATUS status;
    if (source->ListHead.Flink == &source->ListHead) return STATUS_SUCCESS;
    for (at = source->ListHead.Flink; at != &source->ListHead && !done; at = at->Flink) {
        const RTL_RANGE *entry = &nodeOf(at)->Range;
        if (entry->End < next) continue;               /* inside what is covered */
        if (entry->Start > next) {
            status = addRange(inverted, next, entry->Start - 1, 0, 0, NULL, NULL);
            if (status < 0) return status;
        }
        if (entry->End == ~(ULONGLONG)0) done = TRUE;
        else next = entry->End + 1;
    }
    if (!done) {
        status = addRange(inverted, next, ~(ULONGLONG)0, 0, 0, NULL, NULL);
        if (status < 0) return status;
    }
    return STATUS_SUCCESS;
}

PVOID WkVxd95RangeLookup(const char *name, int (*same)(const char *, const char *))
{
    static const WK_EXPORT WkVxd95RangeExports[] = {
        { "RtlInitializeRangeList", (PVOID)initializeList },
        { "RtlFreeRangeList", (PVOID)freeList },
        { "RtlCopyRangeList", (PVOID)copyList },
        { "RtlAddRange", (PVOID)addRange },
        { "RtlDeleteRange", (PVOID)deleteRange },
        { "RtlDeleteOwnersRanges", (PVOID)deleteOwnersRanges },
        { "RtlFindRange", (PVOID)findRange },
        { "RtlIsRangeAvailable", (PVOID)isRangeAvailable },
        { "RtlGetFirstRange", (PVOID)getFirstRange },
        { "RtlGetNextRange", (PVOID)getNextRange },
        { "RtlInvertRangeList", (PVOID)invertList },
        { NULL, NULL }
    };
    const WK_EXPORT *entry;
    for (entry = WkVxd95RangeExports; entry->Name; ++entry)
        if (same(name, entry->Name)) return entry->Address;
    return NULL;
}
