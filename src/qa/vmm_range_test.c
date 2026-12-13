/* Host test of the Windows 95 range-list exports (src/kernel/vxd_range.c)
 * against the clean-room specification in record 0094, section "Range
 * lists". Each export is reached through WkVxd95RangeLookup, as a hosted
 * image's import is.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"

#ifndef STATUS_RANGE_LIST_CONFLICT
#define STATUS_RANGE_LIST_CONFLICT ((NTSTATUS)0xC0000282L)
#endif
#ifndef STATUS_RANGE_NOT_FOUND
#define STATUS_RANGE_NOT_FOUND ((NTSTATUS)0xC000028CL)
#endif
#define TOP (~(ULONGLONG)0)

static int failures;
#define CHECK(c) do { if (!(c)) { ++failures; fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* The pool: counts live blocks and fails the allocation numbered failAt. */
static long live, allocations, failAt = -1;
PVOID WkPoolAllocate(SIZE_T bytes)
{
    if (allocations++ == failAt) return NULL;
    ++live;
    return calloc(1, bytes);
}
VOID WkPoolFree(PVOID address)
{
    if (address) --live;
    free(address);
}

typedef VOID (NTAPI *INIT)(PRTL_RANGE_LIST);
typedef VOID (NTAPI *FREE)(PRTL_RANGE_LIST);
typedef NTSTATUS (NTAPI *COPY)(PRTL_RANGE_LIST, PRTL_RANGE_LIST);
typedef NTSTATUS (NTAPI *ADD)(PRTL_RANGE_LIST, ULONGLONG, ULONGLONG, UCHAR, ULONG, PVOID, PVOID);
typedef NTSTATUS (NTAPI *DEL)(PRTL_RANGE_LIST, ULONGLONG, ULONGLONG, PVOID);
typedef NTSTATUS (NTAPI *DELOWN)(PRTL_RANGE_LIST, PVOID);
typedef NTSTATUS (NTAPI *FIND)(PRTL_RANGE_LIST, ULONGLONG, ULONGLONG, ULONG, ULONG, ULONG, UCHAR,
                               PVOID, PRTL_CONFLICT_RANGE_CALLBACK, ULONGLONG *);
typedef NTSTATUS (NTAPI *AVAIL)(PRTL_RANGE_LIST, ULONGLONG, ULONGLONG, ULONG, UCHAR, PVOID,
                                PRTL_CONFLICT_RANGE_CALLBACK, PBOOLEAN);
typedef NTSTATUS (NTAPI *FIRST)(PRTL_RANGE_LIST, PRTL_RANGE_LIST_ITERATOR, PRTL_RANGE *);
typedef NTSTATUS (NTAPI *NEXT)(PRTL_RANGE_LIST_ITERATOR, PRTL_RANGE *, BOOLEAN);
typedef NTSTATUS (NTAPI *INVERT)(PRTL_RANGE_LIST, PRTL_RANGE_LIST);

static INIT Init; static FREE Free; static COPY Copy; static ADD Add; static DEL Del;
static DELOWN DelOwn; static FIND Find; static AVAIL Avail; static FIRST First;
static NEXT Next; static INVERT Invert;

static int same(const char *a, const char *b) { return !strcmp(a, b); }

static PVOID get(const char *name)
{
    PVOID p = WkVxd95RangeLookup(name, same);
    CHECK(p != NULL);
    return p;
}

static void bind(void)
{
    Init = (INIT)get("RtlInitializeRangeList");
    Free = (FREE)get("RtlFreeRangeList");
    Copy = (COPY)get("RtlCopyRangeList");
    Add = (ADD)get("RtlAddRange");
    Del = (DEL)get("RtlDeleteRange");
    DelOwn = (DELOWN)get("RtlDeleteOwnersRanges");
    Find = (FIND)get("RtlFindRange");
    Avail = (AVAIL)get("RtlIsRangeAvailable");
    First = (FIRST)get("RtlGetFirstRange");
    Next = (NEXT)get("RtlGetNextRange");
    Invert = (INVERT)get("RtlInvertRangeList");
    CHECK(WkVxd95RangeLookup("RtlMergeRangeLists", same) == NULL);
    CHECK(WkVxd95RangeLookup("RtlGetLastRange", same) == NULL);
    CHECK(WkVxd95RangeLookup("RtlAddRangeX", same) == NULL);
}

/* The list's entries as (start, end, flags) triples, forwards. */
static int entries(PRTL_RANGE_LIST list, ULONGLONG *out, int max)
{
    RTL_RANGE_LIST_ITERATOR it;
    PRTL_RANGE r;
    int n = 0;
    NTSTATUS s;
    for (s = First(list, &it, &r); s == STATUS_SUCCESS; s = Next(&it, &r, TRUE)) {
        if (n < max) { out[3 * n] = r->Start; out[3 * n + 1] = r->End; out[3 * n + 2] = r->Flags; }
        ++n;
    }
    CHECK(s == STATUS_NO_MORE_ENTRIES && r == NULL);
    return n;
}

static void testInitAndIterate(void)
{
    RTL_RANGE_LIST list;
    RTL_RANGE_LIST_ITERATOR it;
    PRTL_RANGE r = (PRTL_RANGE)1;
    ULONGLONG e[12];
    memset(&list, 0xcc, sizeof(list));
    Init(&list);
    CHECK(list.Count == 0 && list.Flags == 0 && list.Stamp == 0);
    CHECK(list.ListHead.Flink == &list.ListHead && list.ListHead.Blink == &list.ListHead);
    CHECK(First(&list, &it, &r) == STATUS_NO_MORE_ENTRIES && r == NULL && it.Current == NULL);
    CHECK(it.RangeListHead == &list.ListHead && it.MergedHead == NULL && it.Stamp == 0);
    r = (PRTL_RANGE)1;
    CHECK(Next(&it, &r, TRUE) == STATUS_NO_MORE_ENTRIES && r == NULL);

    CHECK(Add(&list, 0x300, 0x3ff, 1, 0, (PVOID)0x11, (PVOID)0xa) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x100, 0x1ff, 2, 0, (PVOID)0x22, (PVOID)0xb) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x200, 0x2ff, 3, 0, NULL, NULL) == STATUS_SUCCESS);
    CHECK(list.Count == 3 && list.Stamp == 3);
    CHECK(entries(&list, e, 4) == 3);
    CHECK(e[0] == 0x100 && e[3] == 0x200 && e[6] == 0x300 && e[7] == 0x3ff);

    CHECK(First(&list, &it, &r) == STATUS_SUCCESS && r->Start == 0x100);
    CHECK(r->Attributes == 2 && r->UserData == (PVOID)0x22 && r->Owner == (PVOID)0xb && r->Flags == 0);
    CHECK(Next(&it, &r, TRUE) == STATUS_SUCCESS && r->Start == 0x200);
    CHECK(Next(&it, &r, FALSE) == STATUS_SUCCESS && r->Start == 0x100);
    CHECK(Next(&it, &r, FALSE) == STATUS_NO_MORE_ENTRIES && r == NULL);

    /* A changed list ends the iteration with an error. */
    CHECK(First(&list, &it, &r) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x1000, 0x1000, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    r = (PRTL_RANGE)1;
    CHECK(Next(&it, &r, TRUE) == STATUS_INVALID_PARAMETER && r == (PRTL_RANGE)1);

    Free(&list);
    CHECK(list.Count == 0 && list.Flags == 0 && list.Stamp == 4 && live == 0);
    CHECK(list.ListHead.Flink == &list.ListHead);

    /* The stamp is checked before Current: an iterator at the end of an
     * empty list that has since changed gets STATUS_INVALID_PARAMETER. */
    Init(&list);
    CHECK(First(&list, &it, &r) == STATUS_NO_MORE_ENTRIES && it.Current == NULL);
    CHECK(Add(&list, 0, 0, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    r = (PRTL_RANGE)1;
    CHECK(Next(&it, &r, TRUE) == STATUS_INVALID_PARAMETER && r == (PRTL_RANGE)1);
    Free(&list);
    CHECK(live == 0);
}

static void testAddRules(void)
{
    RTL_RANGE_LIST list;
    RTL_RANGE_LIST_ITERATOR it;
    PRTL_RANGE r;
    ULONGLONG e[24];
    Init(&list);
    CHECK(Add(&list, 5, 4, 0, 0, NULL, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(list.Count == 0 && list.Stamp == 0 && live == 0);
    /* Unknown flag bits are ignored, as retail ignores them. */
    CHECK(Add(&list, 0, 1, 0, 0xfffffffc, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 1, 2, 0, 0xfffffffc, NULL, NULL) == STATUS_RANGE_LIST_CONFLICT);
    CHECK(Add(&list, 2, 3, 0, 0xfffffffe, NULL, NULL) == STATUS_SUCCESS);
    CHECK(entries(&list, e, 8) == 2 && e[2] == 0 && e[5] == RTL_RANGE_SHARED);
    CHECK(list.Count == 2 && list.Stamp == 2);
    Free(&list);
    Init(&list);

    CHECK(Add(&list, 0x10, 0x1f, 0, 0, NULL, (PVOID)1) == STATUS_SUCCESS);
    /* Overlap with an exclusive entry is refused, shared or not. */
    CHECK(Add(&list, 0x1f, 0x2f, 0, 0, NULL, NULL) == STATUS_RANGE_LIST_CONFLICT);
    CHECK(Add(&list, 0x00, 0x10, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_RANGE_LIST_CONFLICT);
    CHECK(list.Count == 1 && list.Stamp == 1 && live == 1);
    /* Adjacent is not an overlap. */
    CHECK(Add(&list, 0x20, 0x2f, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, (PVOID)2) == STATUS_SUCCESS);
    /* Shared with shared is fine. */
    CHECK(Add(&list, 0x28, 0x37, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, (PVOID)3) == STATUS_SUCCESS);
    CHECK(entries(&list, e, 8) == 3);
    CHECK(e[2] == 0 && e[5] == RTL_RANGE_SHARED && e[8] == RTL_RANGE_SHARED);
    /* Exclusive over shared is refused. */
    CHECK(Add(&list, 0x30, 0x30, 0, 0, NULL, NULL) == STATUS_RANGE_LIST_CONFLICT);
    /* Forced: the new entry and those it conflicts with are marked. */
    CHECK(Add(&list, 0x1c, 0x22, 0, RTL_RANGE_LIST_ADD_IF_CONFLICT, NULL, (PVOID)4) == STATUS_SUCCESS);
    CHECK(entries(&list, e, 8) == 4);
    CHECK(e[0] == 0x10 && e[2] == RTL_RANGE_CONFLICT);
    CHECK(e[3] == 0x1c && e[5] == RTL_RANGE_CONFLICT);
    CHECK(e[6] == 0x20 && e[8] == (RTL_RANGE_SHARED | RTL_RANGE_CONFLICT));
    CHECK(e[9] == 0x28 && e[11] == RTL_RANGE_SHARED);
    CHECK(list.Count == 4 && list.Stamp == 4);

    /* Of two entries with the same start, end and owner, the delete takes
     * the first in list order. */
    {
        RTL_RANGE_LIST twin;
        Init(&twin);
        CHECK(Add(&twin, 0x40, 0x4f, 1, 0, NULL, (PVOID)9) == STATUS_SUCCESS);
        CHECK(Add(&twin, 0x40, 0x4f, 2, RTL_RANGE_LIST_ADD_IF_CONFLICT, NULL, (PVOID)9) == STATUS_SUCCESS);
        CHECK(Del(&twin, 0x40, 0x4f, (PVOID)9) == STATUS_SUCCESS && twin.Count == 1);
        CHECK(First(&twin, &it, &r) == STATUS_SUCCESS && r->Attributes == 2 && r->Flags == 0);
        Free(&twin);
    }
    /* Deleting the forced entry clears the bits it caused. */
    CHECK(Del(&list, 0x1c, 0x22, (PVOID)5) == STATUS_RANGE_NOT_FOUND);
    CHECK(Del(&list, 0x1c, 0x21, (PVOID)4) == STATUS_RANGE_NOT_FOUND);
    CHECK(list.Stamp == 4);
    CHECK(Del(&list, 0x1c, 0x22, (PVOID)4) == STATUS_SUCCESS);
    CHECK(entries(&list, e, 8) == 3);
    CHECK(e[2] == 0 && e[5] == RTL_RANGE_SHARED && e[8] == RTL_RANGE_SHARED);
    CHECK(list.Count == 3 && list.Stamp == 5);

    /* Equal starts keep insertion order. */
    Free(&list);
    Init(&list);
    CHECK(Add(&list, 8, 9, 1, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 8, 8, 2, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 8, 12, 3, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 0, TOP, 4, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    CHECK(First(&list, &it, &r) == STATUS_SUCCESS && r->Attributes == 4);
    CHECK(Next(&it, &r, TRUE) == STATUS_SUCCESS && r->Attributes == 1);
    CHECK(Next(&it, &r, TRUE) == STATUS_SUCCESS && r->Attributes == 2);
    CHECK(Next(&it, &r, TRUE) == STATUS_SUCCESS && r->Attributes == 3);
    Free(&list);

    /* An allocation failure leaves the list as it was. */
    Init(&list);
    failAt = allocations;
    CHECK(Add(&list, 0, 1, 0, 0, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    failAt = -1;
    CHECK(list.Count == 0 && list.Stamp == 0 && live == 0);
}

static void testDeleteOwners(void)
{
    RTL_RANGE_LIST list;
    ULONGLONG e[12];
    Init(&list);
    CHECK(Add(&list, 0, 9, 0, 0, NULL, (PVOID)1) == STATUS_SUCCESS);
    CHECK(Add(&list, 5, 15, 0, RTL_RANGE_LIST_ADD_IF_CONFLICT, NULL, (PVOID)2) == STATUS_SUCCESS);
    CHECK(Add(&list, 20, 29, 0, 0, NULL, (PVOID)1) == STATUS_SUCCESS);
    CHECK(Add(&list, 40, 49, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    CHECK(DelOwn(&list, (PVOID)7) == STATUS_SUCCESS && list.Stamp == 4);
    CHECK(DelOwn(&list, (PVOID)1) == STATUS_SUCCESS);
    CHECK(list.Count == 2 && list.Stamp == 6);
    CHECK(entries(&list, e, 4) == 2 && e[0] == 5 && e[2] == 0 && e[3] == 40);
    CHECK(DelOwn(&list, NULL) == STATUS_SUCCESS && list.Count == 1);
    Free(&list);
    CHECK(live == 0);
}

static void testCopy(void)
{
    RTL_RANGE_LIST list, copy;
    ULONGLONG a[12], b[12];
    long base, i;
    Init(&list);
    CHECK(Add(&list, 0, 9, 7, 0, (PVOID)3, (PVOID)1) == STATUS_SUCCESS);
    CHECK(Add(&list, 5, 15, 0, RTL_RANGE_LIST_ADD_IF_CONFLICT, NULL, (PVOID)2) == STATUS_SUCCESS);
    CHECK(Add(&list, 30, 39, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    list.Flags = 0x5a;
    Init(&copy);
    CHECK(Copy(&copy, &list) == STATUS_SUCCESS);
    CHECK(copy.Count == 3 && copy.Stamp == 3 && copy.Flags == 0x5a);
    CHECK(entries(&list, a, 4) == 3 && entries(&copy, b, 4) == 3 && !memcmp(a, b, sizeof(ULONGLONG) * 9));
    {
        RTL_RANGE_LIST_ITERATOR it;
        PRTL_RANGE r;
        CHECK(First(&copy, &it, &r) == STATUS_SUCCESS && r->Attributes == 7 &&
              r->UserData == (PVOID)3 && r->Owner == (PVOID)1);
    }
    /* A non-empty target is refused and left alone. */
    CHECK(Copy(&copy, &list) == STATUS_INVALID_PARAMETER && copy.Count == 3);
    Free(&copy);
    /* Each allocation failing in turn leaves the target freed: empty,
     * flags and count 0, the source's stamp (retail frees the target
     * after taking the source's header). */
    for (i = 0; i < 3; ++i) {
        Init(&copy);
        base = live;
        failAt = allocations + i;
        CHECK(Copy(&copy, &list) == STATUS_INSUFFICIENT_RESOURCES);
        failAt = -1;
        CHECK(live == base && copy.Count == 0 && copy.Stamp == 3 && copy.Flags == 0);
        CHECK(copy.ListHead.Flink == &copy.ListHead);
    }
    /* An empty source gives an empty copy with the source's stamp. */
    Free(&list);
    Init(&copy);
    CHECK(Copy(&copy, &list) == STATUS_SUCCESS && copy.Count == 0 && copy.Stamp == 3);
    CHECK(live == 0);
}

static void testInvert(void)
{
    RTL_RANGE_LIST list, inv;
    ULONGLONG e[24];
    long base, i;
    Init(&list);
    Init(&inv);
    CHECK(Invert(&inv, &list) == STATUS_SUCCESS && inv.Count == 0 && inv.Stamp == 0);

    CHECK(Add(&list, 0x10, 0x1f, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x18, 0x2f, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x12, 0x14, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x30, 0x3f, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x80, 0x80, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Invert(&inv, &list) == STATUS_SUCCESS);
    CHECK(entries(&inv, e, 8) == 3 && inv.Count == 3 && inv.Stamp == 3);
    CHECK(e[0] == 0 && e[1] == 0x0f && e[2] == 0);
    CHECK(e[3] == 0x40 && e[4] == 0x7f);
    CHECK(e[6] == 0x81 && e[7] == TOP);
    {
        RTL_RANGE_LIST_ITERATOR it;
        PRTL_RANGE r;
        CHECK(First(&inv, &it, &r) == STATUS_SUCCESS && r->Attributes == 0 && r->Owner == NULL &&
              r->UserData == NULL);
    }
    /* Into a list that already holds an entry in a gap: the gaps before
     * it are added, then the add of that gap is refused. */
    {
        RTL_RANGE_LIST other;
        Init(&other);
        CHECK(Add(&other, 0x50, 0x50, 0, 0, NULL, NULL) == STATUS_SUCCESS);
        base = live;
        CHECK(Invert(&other, &list) == STATUS_RANGE_LIST_CONFLICT);
        CHECK(live == base + 1 && other.Count == 2 && other.Stamp == 2);
        CHECK(entries(&other, e, 8) == 2 && e[0] == 0 && e[1] == 0x0f && e[3] == 0x50);
        Free(&other);
    }
    Free(&inv);
    /* An allocation failure ends the call; the gaps added before stay. */
    for (i = 0; i < 3; ++i) {
        Init(&inv);
        base = live;
        failAt = allocations + i;
        CHECK(Invert(&inv, &list) == STATUS_INSUFFICIENT_RESOURCES);
        failAt = -1;
        CHECK(live == base + i && inv.Count == (ULONG)i && inv.Stamp == (ULONG)i);
        Free(&inv);
    }
    Free(&list);

    /* The full space and the edges. */
    Init(&list);
    CHECK(Add(&list, 0, TOP, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    Init(&inv);
    CHECK(Invert(&inv, &list) == STATUS_SUCCESS && inv.Count == 0);
    Free(&list);
    Init(&list);
    CHECK(Add(&list, 1, TOP - 1, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Invert(&inv, &list) == STATUS_SUCCESS && entries(&inv, e, 8) == 2);
    CHECK(e[0] == 0 && e[1] == 0 && e[3] == TOP && e[4] == TOP);
    Free(&inv);
    Free(&list);
    CHECK(live == 0);
}

/* The conflict routine's record of what it was asked. */
static int asked;
static PRTL_RANGE_LIST mutate;
static BOOLEAN excuseOwnerTwo(PVOID context, PRTL_RANGE range)
{
    ++asked;
    CHECK(context == (PVOID)0x77);
    if (mutate) {
        CHECK(Add(mutate, 0x100000, 0x100000, 0, 0, NULL, NULL) == STATUS_SUCCESS);
        mutate = NULL;
    }
    return (BOOLEAN)(range->Owner == (PVOID)2);
}

/* Changes the list on its first call and excuses that entry; refuses
 * every later one. Records the ranges it was asked about. */
static PRTL_RANGE seen[4];
static BOOLEAN changeThenRefuse(PVOID context, PRTL_RANGE range)
{
    if (asked < 4) seen[asked] = range;
    CHECK(context == (PVOID)0x77);
    if (asked++) return FALSE;
    CHECK(Add(mutate, 0x100000, 0x100000, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    return TRUE;
}

static void testAvailable(void)
{
    RTL_RANGE_LIST list;
    BOOLEAN ok = 9;
    Init(&list);
    CHECK(Avail(&list, 0, TOP, 0, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok == TRUE);
    /* Start above end is not refused. */
    ok = 9;
    CHECK(Avail(&list, 2, 1, 0, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok == TRUE);
    CHECK(Add(&list, 0x100, 0x1ff, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, (PVOID)1) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x200, 0x2ff, 0x40, 0, NULL, (PVOID)2) == STATUS_SUCCESS);
    CHECK(Add(&list, 0x300, 0x3ff, 0, 0, NULL, NULL) == STATUS_SUCCESS);

    CHECK(Avail(&list, 0, 0xff, 0, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok == TRUE);
    CHECK(Avail(&list, 0x400, TOP, 0, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok == TRUE);
    CHECK(Avail(&list, 0xff, 0x100, 0, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok == FALSE);
    /* Shared entry excused by SHARED_OK. */
    CHECK(Avail(&list, 0x150, 0x160, RTL_RANGE_LIST_SHARED_OK, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok);
    CHECK(Avail(&list, 0x150, 0x250, RTL_RANGE_LIST_SHARED_OK, 0, NULL, NULL, &ok) == STATUS_SUCCESS && !ok);
    /* Attribute mask. */
    CHECK(Avail(&list, 0x150, 0x250, RTL_RANGE_LIST_SHARED_OK, 0x41, NULL, NULL, &ok) == STATUS_SUCCESS && ok);
    CHECK(Avail(&list, 0x250, 0x250, 0, 0x01, NULL, NULL, &ok) == STATUS_SUCCESS && !ok);
    /* NULL owner. */
    CHECK(Avail(&list, 0x380, 0x390, RTL_RANGE_LIST_NULL_CONFLICT_OK, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok);
    CHECK(Avail(&list, 0x180, 0x190, RTL_RANGE_LIST_NULL_CONFLICT_OK, 0, NULL, NULL, &ok) == STATUS_SUCCESS && !ok);
    /* The routine is asked only for entries not already excused. */
    asked = 0;
    CHECK(Avail(&list, 0x150, 0x250, RTL_RANGE_LIST_SHARED_OK, 0, (PVOID)0x77, excuseOwnerTwo, &ok) ==
          STATUS_SUCCESS && ok && asked == 1);
    asked = 0;
    CHECK(Avail(&list, 0x150, 0x350, 0, 0, (PVOID)0x77, excuseOwnerTwo, &ok) == STATUS_SUCCESS && !ok);
    CHECK(asked == 1);
    /* Retail's overlap test with start above end: an entry holding the
     * start blocks; the walk ends at an entry starting above the end. */
    CHECK(Avail(&list, 0x250, 0x10, 0, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok == TRUE);
    CHECK(Avail(&list, 0x250, 0x210, 0, 0, NULL, NULL, &ok) == STATUS_SUCCESS && ok == FALSE);
    /* A list changed by the routine is not detected: the walk stays on the
     * entry it was at and asks about it again. */
    ok = 9;
    asked = 0;
    mutate = &list;
    CHECK(Avail(&list, 0x250, 0x350, 0, 0, (PVOID)0x77, changeThenRefuse, &ok) == STATUS_SUCCESS);
    CHECK(ok == FALSE && asked == 2 && seen[0] == seen[1] && seen[0]->Start == 0x200);
    mutate = NULL;
    Free(&list);
    CHECK(live == 0);
}

static void testFind(void)
{
    RTL_RANGE_LIST list;
    ULONGLONG at = 0x1234;
    Init(&list);
    /* Bad arguments: STATUS_INVALID_PARAMETER, as retail returns. */
    CHECK(Find(&list, 0, 0xffff, 0, 1, 0, 0, NULL, NULL, &at) == STATUS_INVALID_PARAMETER);
    CHECK(Find(&list, 0, 0xffff, 1, 0, 0, 0, NULL, NULL, &at) == STATUS_INVALID_PARAMETER);
    CHECK(Find(&list, 0x10, 0x0f, 1, 1, 0, 0, NULL, NULL, &at) == STATUS_INVALID_PARAMETER);
    CHECK(Find(&list, 0x10, 0x1e, 0x10, 1, 0, 0, NULL, NULL, &at) == STATUS_INVALID_PARAMETER);
    CHECK(Find(&list, TOP - 1, TOP, 1, 2, 0, 0, NULL, NULL, &at) == STATUS_INVALID_PARAMETER);
    CHECK(at == 0x1234);
    /* Empty: top of the window, aligned down. */
    CHECK(Find(&list, 0, 0xffff, 0x100, 0x1000, 0, 0, NULL, NULL, &at) == STATUS_SUCCESS && at == 0xf000);
    CHECK(Find(&list, 0, TOP, 0x10, 1, 0, 0, NULL, NULL, &at) == STATUS_SUCCESS && at == TOP - 0xf);
    CHECK(Find(&list, 0x10, 0x1f, 0x10, 1, 0, 0, NULL, NULL, &at) == STATUS_SUCCESS && at == 0x10);
    /* Non-power-of-two alignment. */
    CHECK(Find(&list, 0, 100, 1, 7, 0, 0, NULL, NULL, &at) == STATUS_SUCCESS && at == 98);
    /* The first aligned candidate below the minimum is a bad argument. */
    CHECK(Find(&list, 99, 100, 1, 7, 0, 0, NULL, NULL, &at) == STATUS_INVALID_PARAMETER);

    CHECK(Add(&list, 0xe000, 0xffff, 0, 0, NULL, (PVOID)1) == STATUS_SUCCESS);
    CHECK(Add(&list, 0xc800, 0xcfff, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, (PVOID)2) == STATUS_SUCCESS);
    CHECK(Add(&list, 0xa000, 0xc7ff, 0x40, 0, NULL, NULL) == STATUS_SUCCESS);
    /* Below e000 the 1000h-aligned slot d000 is free. */
    CHECK(Find(&list, 0, 0xffff, 0x1000, 0x1000, 0, 0, NULL, NULL, &at) == STATUS_SUCCESS && at == 0xd000);
    /* Two pages: skips c800 (shared) and a000 (exclusive) to 8000. */
    CHECK(Find(&list, 0, 0xffff, 0x2000, 0x1000, 0, 0, NULL, NULL, &at) == STATUS_SUCCESS && at == 0x8000);
    /* With shared and the attribute mask allowed, c000 fits. */
    CHECK(Find(&list, 0, 0xffff, 0x2000, 0x1000, RTL_RANGE_LIST_SHARED_OK, 0x40, NULL, NULL, &at) ==
          STATUS_SUCCESS && at == 0xc000);
    /* With the routine excusing owner 2 but not the null-owner entry. */
    CHECK(Find(&list, 0, 0xffff, 0x2000, 0x1000, 0, 0, (PVOID)0x77, excuseOwnerTwo, &at) ==
          STATUS_SUCCESS && at == 0x8000);
    CHECK(Find(&list, 0, 0xffff, 0x2000, 0x1000, RTL_RANGE_LIST_NULL_CONFLICT_OK, 0, (PVOID)0x77,
               excuseOwnerTwo, &at) == STATUS_SUCCESS && at == 0xc000);
    /* The routine is asked walking down from the top: e000 (refused),
     * then c800 (excused), then a000 (refused). */
    asked = 0;
    CHECK(Find(&list, 0, 0xffff, 0x2000, 0x1000, 0, 0, (PVOID)0x77, excuseOwnerTwo, &at) ==
          STATUS_SUCCESS && at == 0x8000 && asked == 3);
    /* Nothing fits above the minimum: STATUS_UNSUCCESSFUL, as retail. */
    at = 0x1234;
    CHECK(Find(&list, 0x9000, 0xffff, 0x2000, 0x1000, 0, 0, NULL, NULL, &at) == STATUS_UNSUCCESSFUL);
    CHECK(at == 0x1234);
    /* A blocker starting below the length ends the search. */
    CHECK(Add(&list, 0x10, 0x9fff, 0, 0, NULL, NULL) == STATUS_SUCCESS);
    CHECK(Find(&list, 0, 0x9fff, 0x10, 1, 0, 0, NULL, NULL, &at) == STATUS_SUCCESS && at == 0x0);
    CHECK(Find(&list, 0, 0x9fff, 0x11, 1, 0, 0, NULL, NULL, &at) == STATUS_UNSUCCESSFUL);
    /* A routine that changes the list: the walk stays on e000 and asks
     * again (as retail); refused, the window moves below e000 and the walk,
     * still on e000, cannot move. Retail never returns there; here the
     * search ends with STATUS_UNSUCCESSFUL (record 0094, deviation). */
    at = 0x1234;
    asked = 0;
    mutate = &list;
    CHECK(Find(&list, 0, 0xffff, 0x2000, 0x1000, 0, 0, (PVOID)0x77, changeThenRefuse, &at) ==
          STATUS_UNSUCCESSFUL);
    CHECK(asked == 2 && seen[0] == seen[1] && seen[0]->Start == 0xe000 && at == 0x1234);
    mutate = NULL;
    Free(&list);
    CHECK(live == 0);
}

int main(void)
{
    bind();
    if (failures) return 1;
    testInitAndIterate();
    testAddRules();
    testDeleteOwners();
    testCopy();
    testInvert();
    testAvailable();
    testFind();
    if (failures) {
        fprintf(stderr, "vmm_range_test: %d failures\n", failures);
        return 1;
    }
    printf("vmm_range_test passed: eleven range exports, merge and last-range unsupplied\n");
    return 0;
}
