/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "wdmrange.h"
#include "wdmsd.h"

#define RANGE_OK 0
#define RANGE_MISS ((int)0xc0000001)
#define RANGE_INVALID ((int)0xc000000d)
#define RANGE_NO_MEMORY ((int)0xc000009a)
#define RANGE_NO_MORE ((int)0x8000001a)
#define RANGE_CLASH ((int)0xc0000282)
#define RANGE_NOT_FOUND ((int)0xc000028c)
#define RANGE_MAX (~(WK_RANGE_BOUND)0)

/* Only the range is borrowed by callers. A single ordered chain retains
 * every member of an overlap, including duplicates owned by different
 * devices. The caller serializes traversal and mutation, as on XP. */
typedef struct {
    WK_RANGE Range;
    WK_RANGE_LINK Link;
} RANGE_NODE;

static RANGE_NODE *nodeOf(WK_RANGE_LINK *link)
{
    return (RANGE_NODE *)((char *)link - offsetof(RANGE_NODE, Link));
}

static void insertBefore(WK_RANGE_LINK *position, WK_RANGE_LINK *link)
{
    link->Next = position;
    link->Previous = position->Previous;
    link->Previous->Next = link;
    position->Previous = link;
}

static void release(WK_RANGE_LINK *link)
{
    link->Previous->Next = link->Next;
    link->Next->Previous = link->Previous;
    WkSdFree(nodeOf(link));
}

static int overlaps(const WK_RANGE *range, WK_RANGE_BOUND start, WK_RANGE_BOUND end)
{
    return start <= range->End && range->Start <= end;
}

static int conflicts(const WK_RANGE *left, const WK_RANGE *right)
{
    return !(left->Flags & right->Flags & WK_RANGE_SHARED) &&
        overlaps(left, right->Start, right->End);
}

static void WK_RANGE_CALL rangeInitialize(WK_RANGE_LIST *list)
{
    list->Head.Next = list->Head.Previous = &list->Head;
    list->Flags = list->Count = list->Stamp = 0;
}

static void WK_RANGE_CALL rangeClear(WK_RANGE_LIST *list)
{
    while (list->Head.Next != &list->Head)
        release(list->Head.Next);
    list->Flags = list->Count = 0;
}

static int WK_RANGE_CALL rangeAdd(WK_RANGE_LIST *list, WK_RANGE_BOUND start,
    WK_RANGE_BOUND end, unsigned char attributes, unsigned int flags, void *data, void *owner)
{
    RANGE_NODE *node;
    WK_RANGE_LINK *link, *position = &list->Head;
    /* XP SP3 RtlAddRange (RVA 0xeced5) rejects reversed endpoints at
     * 0xecf41. Its flag tests select sharing and insertion on conflict. */
    if (start > end)
        return RANGE_INVALID;
    node = WkSdAllocate(sizeof(*node));
    if (!node)
        return RANGE_NO_MEMORY;
    node->Range.Start = start;
    node->Range.End = end;
    node->Range.Attributes = attributes;
    node->Range.Flags = (flags & WK_RANGE_ADD_SHARED) ? WK_RANGE_SHARED : 0;
    node->Range.UserData = data;
    node->Range.Owner = owner;
    for (link = list->Head.Next; link != &list->Head; link = link->Next) {
        WK_RANGE *other = &nodeOf(link)->Range;
        if (other->Start > start && position == &list->Head)
            position = link;
        if (other->Start > end)
            break;
        if (conflicts(other, &node->Range)) {
            if (!(flags & WK_RANGE_ADD_IF_CONFLICT)) {
                WkSdFree(node);
                return RANGE_CLASH;
            }
            other->Flags |= WK_RANGE_CONFLICT;
            node->Range.Flags |= WK_RANGE_CONFLICT;
        }
    }
    insertBefore(position, &node->Link);
    ++list->Count;
    ++list->Stamp;
    return RANGE_OK;
}

static int WK_RANGE_CALL rangeCopy(WK_RANGE_LIST *dest, WK_RANGE_LIST *source)
{
    WK_RANGE_LINK *link;
    if (dest->Count)
        return RANGE_INVALID;
    dest->Flags = source->Flags;
    dest->Stamp = source->Stamp;
    for (link = source->Head.Next; link != &source->Head; link = link->Next) {
        RANGE_NODE *node = WkSdAllocate(sizeof(*node));
        if (!node) {
            rangeClear(dest);
            return RANGE_NO_MEMORY;
        }
        node->Range = nodeOf(link)->Range;
        insertBefore(&dest->Head, &node->Link);
        ++dest->Count;
    }
    return RANGE_OK;
}

static void rangeRemove(WK_RANGE_LIST *list, WK_RANGE_LINK *link)
{
    WK_RANGE removed = nodeOf(link)->Range;
    WK_RANGE_LINK *scan;
    release(link);
    --list->Count;
    ++list->Stamp;
    if (!(removed.Flags & WK_RANGE_CONFLICT))
        return;
    for (link = list->Head.Next; link != &list->Head; link = link->Next) {
        WK_RANGE *range = &nodeOf(link)->Range;
        if (range->Start > removed.End)
            break;
        if (!(range->Flags & WK_RANGE_CONFLICT) || !conflicts(range, &removed))
            continue;
        for (scan = list->Head.Next; scan != &list->Head; scan = scan->Next) {
            WK_RANGE *other = &nodeOf(scan)->Range;
            if (other->Start > range->End)
                break;
            if (scan != link && conflicts(range, other))
                break;
        }
        if (scan == &list->Head || nodeOf(scan)->Range.Start > range->End)
            range->Flags &= ~WK_RANGE_CONFLICT;
    }
}

static int WK_RANGE_CALL rangeDelete(WK_RANGE_LIST *list, WK_RANGE_BOUND start,
    WK_RANGE_BOUND end, void *owner)
{
    WK_RANGE_LINK *link;
    for (link = list->Head.Next; link != &list->Head; link = link->Next) {
        WK_RANGE *range = &nodeOf(link)->Range;
        if (range->Start > start)
            break;
        if (range->Start == start && range->End == end && range->Owner == owner) {
            rangeRemove(list, link);
            return RANGE_OK;
        }
    }
    return RANGE_NOT_FOUND;
}

static int WK_RANGE_CALL rangeDeleteOwners(WK_RANGE_LIST *list, void *owner)
{
    WK_RANGE_LINK *link = list->Head.Next;
    while (link != &list->Head) {
        WK_RANGE_LINK *next = link->Next;
        if (nodeOf(link)->Range.Owner == owner)
            rangeRemove(list, link);
        link = next;
    }
    return RANGE_OK;
}

static int setRange(WK_RANGE_ITERATOR *it, WK_RANGE_LINK *link, WK_RANGE **out)
{
    RANGE_NODE *node = link == it->Head ? NULL : nodeOf(link);
    it->Current = node;
    *out = node ? &node->Range : NULL;
    return node ? RANGE_OK : RANGE_NO_MORE;
}

static int WK_RANGE_CALL rangeFirst(WK_RANGE_LIST *list, WK_RANGE_ITERATOR *it, WK_RANGE **out)
{
    it->Head = &list->Head;
    it->MergedHead = NULL;
    it->Stamp = list->Stamp;
    return setRange(it, it->Head->Next, out);
}

static int WK_RANGE_CALL rangeNext(WK_RANGE_ITERATOR *it, WK_RANGE **out, unsigned char forwards)
{
    WK_RANGE_LIST *list = (WK_RANGE_LIST *)it->Head;
    RANGE_NODE *node = it->Current;
    if (it->Stamp != list->Stamp)
        return RANGE_INVALID;
    if (!node || !list->Count)
        return setRange(it, it->Head, out);
    return setRange(it, forwards ? node->Link.Next : node->Link.Previous, out);
}

static int blocks(WK_RANGE *range, WK_RANGE_BOUND start, WK_RANGE_BOUND end,
    unsigned int flags, unsigned char mask, void *context, WK_RANGE_CHECK callback)
{
    return overlaps(range, start, end) && !(range->Attributes & mask) &&
        !((flags & WK_RANGE_SHARED_OK) && (range->Flags & WK_RANGE_SHARED)) &&
        !((flags & WK_RANGE_NULL_CONFLICT_OK) && !range->Owner) &&
        !(callback && callback(context, range));
}

static int WK_RANGE_CALL rangeAvailable(WK_RANGE_LIST *list, WK_RANGE_BOUND start,
    WK_RANGE_BOUND end, unsigned int flags, unsigned char mask, void *context,
    WK_RANGE_CHECK callback, unsigned char *available)
{
    WK_RANGE_LINK *link;
    *available = 1;
    for (link = list->Head.Next; link != &list->Head; link = link->Next) {
        WK_RANGE *range = &nodeOf(link)->Range;
        if (range->Start > end)
            break;
        if (blocks(range, start, end, flags, mask, context, callback)) {
            *available = 0;
            break;
        }
    }
    return RANGE_OK;
}

static int WK_RANGE_CALL rangeFind(WK_RANGE_LIST *list, WK_RANGE_BOUND minimum,
    WK_RANGE_BOUND maximum, unsigned int length, unsigned int alignment,
    unsigned int flags, unsigned char mask, void *context, WK_RANGE_CHECK callback,
    WK_RANGE_BOUND *out)
{
    WK_RANGE_LINK *link;
    WK_RANGE_BOUND start, span;
    /* XP SP3 RtlFindRange (RVA 0xed545) returns INVALID_PARAMETER at
     * 0xe6521 for invalid bounds or an aligned start below Minimum.
     * Exhausting candidates after a conflict exits at 0xe6517 with
     * UNSUCCESSFUL instead. Subtracting the span from Maximum before
     * aligning lets a valid range end at RANGE_MAX. Reject zero
     * alignment before modulo. */
    if (!alignment || !length || minimum > maximum ||
        maximum - minimum < length - 1)
        return RANGE_INVALID;
    span = length - 1;
    start = maximum - span;
    start -= start % alignment;
    if (start < minimum)
        return RANGE_INVALID;
    /* Descending starts let us discard a blocker once the candidate ends
     * below it. No decrement-by-alignment loop across huge occupied spans. */
    for (link = list->Head.Previous; link != &list->Head; link = link->Previous) {
        WK_RANGE *range = &nodeOf(link)->Range;
        if (blocks(range, start, start + span, flags, mask, context, callback)) {
            if (range->Start < length)
                return RANGE_MISS;
            start = range->Start - length;
            start -= start % alignment;
            if (start < minimum)
                return RANGE_MISS;
        }
    }
    *out = start;
    return RANGE_OK;
}

static int WK_RANGE_CALL rangeInvert(WK_RANGE_LIST *dest, WK_RANGE_LIST *source)
{
    WK_RANGE_BOUND start = 0;
    WK_RANGE_LINK *link;
    int status;
    /* XP SP3 RVA 0x15B3DF tests the forward link against the list head. */
    link = source->Head.Next;
    if (link == &source->Head)
        return RANGE_OK;
    /* As on XP, the destination owns any gaps already added on failure. */
    for (; link != &source->Head; link = link->Next) {
        WK_RANGE *range = &nodeOf(link)->Range;
        if (start < range->Start) {
            status = rangeAdd(dest, start, range->Start - 1, 0, 0, NULL, NULL);
            if (status)
                return status;
        }
        if (range->End == RANGE_MAX)
            return RANGE_OK;
        if (start <= range->End)
            start = range->End + 1;
    }
    return rangeAdd(dest, start, RANGE_MAX, 0, 0, NULL, NULL);
}

const WK_RTL_EXPORT WkRangeExports[] = {
    { "RtlAddRange", (void *)rangeAdd },
    { "RtlCopyRangeList", (void *)rangeCopy },
    { "RtlDeleteOwnersRanges", (void *)rangeDeleteOwners },
    { "RtlDeleteRange", (void *)rangeDelete },
    { "RtlFindRange", (void *)rangeFind },
    { "RtlFreeRangeList", (void *)rangeClear },
    { "RtlGetFirstRange", (void *)rangeFirst },
    { "RtlGetNextRange", (void *)rangeNext },
    { "RtlInitializeRangeList", (void *)rangeInitialize },
    { "RtlInvertRangeList", (void *)rangeInvert },
    { "RtlIsRangeAvailable", (void *)rangeAvailable },
    { NULL, NULL }
};
