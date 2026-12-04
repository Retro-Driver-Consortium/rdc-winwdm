/* The names of kernel/wdmext.c: each is exported, once, and reaches the
 * routine of its own name, called through the table as a loader's import
 * does (docs/testing/wdm-120-trivial-names.md).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdm_csq.h"
#include "wdm_bitmap.h"
#include "wdmext.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

void IoReleaseCancelSpinLock(KIRQL irql) { (void)irql; }

static void *find(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkExtExports; e->Name; ++e)
        if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: %s not exported\n", name);
    ++failures;
    return NULL;
}

static const char *const wanted[] = {
    "RtlInitializeBitMap", "RtlSetAllBits", "RtlClearAllBits", "RtlSetBit", "RtlClearBit", "RtlTestBit",
    "RtlSetBits", "RtlClearBits", "RtlAreBitsSet", "RtlAreBitsClear", "RtlNumberOfSetBits", "RtlNumberOfClearBits",
    "RtlFindSetBits", "RtlFindClearBits", "RtlFindSetBitsAndClear", "RtlFindClearBitsAndSet",
    "RtlFindNextForwardRunClear", "RtlFindFirstRunClear",
    "RtlFindLongestRunClear", "RtlFindLastBackwardRunClear", "RtlFindClearRuns", "RtlFindLeastSignificantBit",
    "IoCsqInitialize", "IoCsqInsertIrp", "IoCsqRemoveIrp", "IoCsqRemoveNextIrp", NULL
};

static void names(void)
{
    const WK_RTL_EXPORT *e, *f;
    size_t n = 0, i;
    for (e = WkExtExports; e->Name; ++e, ++n) {
        CHECK(e->Address != NULL);
        for (f = e + 1; f->Name; ++f) CHECK(strcmp(e->Name, f->Name) != 0);
    }
    for (i = 0; wanted[i]; ++i) CHECK(find(wanted[i]) != NULL);
    CHECK(find("SeSinglePrivilegeCheck") != NULL);
    CHECK(n == i + 1);                 /* nothing exported that is not listed here */
}

/* The bitmap routines through the table, against the answers of the DDK's
 * documentation of each. */
static void bitmaps(void)
{
    void (*init)(PRTL_BITMAP, ULONG *, ULONG) = (void (*)(PRTL_BITMAP, ULONG *, ULONG))find("RtlInitializeBitMap");
    void (*setAll)(PRTL_BITMAP) = (void (*)(PRTL_BITMAP))find("RtlSetAllBits");
    void (*clearAll)(PRTL_BITMAP) = (void (*)(PRTL_BITMAP))find("RtlClearAllBits");
    void (*setBit)(PRTL_BITMAP, ULONG) = (void (*)(PRTL_BITMAP, ULONG))find("RtlSetBit");
    void (*clearBit)(PRTL_BITMAP, ULONG) = (void (*)(PRTL_BITMAP, ULONG))find("RtlClearBit");
    BOOLEAN (*test)(PRTL_BITMAP, ULONG) = (BOOLEAN (*)(PRTL_BITMAP, ULONG))find("RtlTestBit");
    void (*setBits)(PRTL_BITMAP, ULONG, ULONG) = (void (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlSetBits");
    void (*clearBits)(PRTL_BITMAP, ULONG, ULONG) = (void (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlClearBits");
    BOOLEAN (*areSet)(PRTL_BITMAP, ULONG, ULONG) = (BOOLEAN (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlAreBitsSet");
    BOOLEAN (*areClear)(PRTL_BITMAP, ULONG, ULONG) = (BOOLEAN (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlAreBitsClear");
    ULONG (*numberSet)(PRTL_BITMAP) = (ULONG (*)(PRTL_BITMAP))find("RtlNumberOfSetBits");
    ULONG (*numberClear)(PRTL_BITMAP) = (ULONG (*)(PRTL_BITMAP))find("RtlNumberOfClearBits");
    ULONG (*findSet)(PRTL_BITMAP, ULONG, ULONG) = (ULONG (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlFindSetBits");
    ULONG (*findClear)(PRTL_BITMAP, ULONG, ULONG) = (ULONG (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlFindClearBits");
    ULONG (*findSetClear)(PRTL_BITMAP, ULONG, ULONG) = (ULONG (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlFindSetBitsAndClear");
    ULONG (*findClearSet)(PRTL_BITMAP, ULONG, ULONG) = (ULONG (*)(PRTL_BITMAP, ULONG, ULONG))find("RtlFindClearBitsAndSet");
    ULONG (*firstRun)(PRTL_BITMAP, ULONG *) = (ULONG (*)(PRTL_BITMAP, ULONG *))find("RtlFindFirstRunClear");
    ULONG (*longest)(PRTL_BITMAP, ULONG *) = (ULONG (*)(PRTL_BITMAP, ULONG *))find("RtlFindLongestRunClear");
    ULONG (*backward)(PRTL_BITMAP, ULONG, ULONG *) = (ULONG (*)(PRTL_BITMAP, ULONG, ULONG *))find("RtlFindLastBackwardRunClear");
    ULONG (*runs)(PRTL_BITMAP, PRTL_BITMAP_RUN, ULONG, BOOLEAN) =
        (ULONG (*)(PRTL_BITMAP, PRTL_BITMAP_RUN, ULONG, BOOLEAN))find("RtlFindClearRuns");
    CCHAR (*least)(ULONGLONG) = (CCHAR (*)(ULONGLONG))find("RtlFindLeastSignificantBit");
    ULONG words[3] = { 0xdeadbeef, 0xdeadbeef, 0xdeadbeef }, start = 99;
    RTL_BITMAP map;
    RTL_BITMAP_RUN found[3];
    init(&map, words, 70);
    CHECK(map.SizeOfBitMap == 70 && map.Buffer == words);
    clearAll(&map);
    CHECK(numberSet(&map) == 0 && numberClear(&map) == 70 && words[2] == 0);
    setAll(&map);
    CHECK(numberSet(&map) == 70 && numberClear(&map) == 0);
    clearAll(&map);
    setBit(&map, 3);
    setBit(&map, 69);
    CHECK(test(&map, 3) && test(&map, 69) && !test(&map, 4) && numberSet(&map) == 2);
    clearBit(&map, 3);
    CHECK(!test(&map, 3));
    setBits(&map, 10, 20);
    CHECK(areSet(&map, 10, 20) && !areSet(&map, 9, 20) && areClear(&map, 30, 39) && !areClear(&map, 30, 40));
    clearBits(&map, 12, 4);
    CHECK(areClear(&map, 12, 4) && areSet(&map, 16, 14));
    CHECK(findSet(&map, 2, 0) == 10 && findSet(&map, 3, 0) == 16 && findSet(&map, 3, 20) == 20);
    CHECK(findClear(&map, 4, 0) == 0 && findClear(&map, 4, 12) == 12 && findClear(&map, 40, 0) == 0xffffffff);
    CHECK(findClearSet(&map, 2, 12) == 12 && areSet(&map, 12, 2) && findSetClear(&map, 2, 12) == 12 && areClear(&map, 12, 2));
    CHECK(firstRun(&map, &start) == 10 && start == 0);
    CHECK(longest(&map, &start) == 39 && start == 30);
    CHECK(backward(&map, 40, &start) == 11 && start == 30);
    CHECK(runs(&map, found, 3, 1) == 3 && found[0].NumberOfBits == 39);
    CHECK(least((ULONGLONG)1 << 40) == 40 && least(0) == -1);
}

/* The queue through the table: one packet in, taken out by the queue's own
 * removal, and another out by its context. */
typedef struct { IRP irp; IO_CSQ_IRP_CONTEXT context; } PACKET;
static PIRP held[4];
static int inHeld;
static void qInsert(PIO_CSQ q, PIRP irp) { (void)q; held[inHeld++] = irp; }
static void qRemove(PIO_CSQ q, PIRP irp)
{
    int i;
    (void)q;
    for (i = 0; i < inHeld; ++i) if (held[i] == irp) { held[i] = held[--inHeld]; return; }
}
static PIRP qPeek(PIO_CSQ q, PIRP irp, PVOID context)
{
    (void)q; (void)irp; (void)context;
    return inHeld ? held[0] : NULL;
}
static void qAcquire(PIO_CSQ q, PKIRQL irql) { (void)q; *irql = 0; }
static void qRelease(PIO_CSQ q, KIRQL irql) { (void)q; (void)irql; }
static void qComplete(PIO_CSQ q, PIRP irp) { (void)q; (void)irp; }

static void queue(void)
{
    NTSTATUS (*init)(void *, void *, void *, void *, void *, void *, void *) =
        (NTSTATUS (*)(void *, void *, void *, void *, void *, void *, void *))find("IoCsqInitialize");
    void (*insert)(void *, void *, void *) = (void (*)(void *, void *, void *))find("IoCsqInsertIrp");
    void *(*removeIrp)(void *, void *) = (void *(*)(void *, void *))find("IoCsqRemoveIrp");
    void *(*removeNext)(void *, void *) = (void *(*)(void *, void *))find("IoCsqRemoveNextIrp");
    static IO_CSQ csq;
    static PACKET a, b;
    CHECK(init(&csq, (void *)qInsert, (void *)qRemove, (void *)qPeek, (void *)qAcquire, (void *)qRelease,
               (void *)qComplete) == STATUS_SUCCESS);
    CHECK(csq.Type == IO_TYPE_CSQ && csq.CsqInsertIrp == qInsert);
    CHECK(init(&csq, NULL, (void *)qRemove, (void *)qPeek, (void *)qAcquire, (void *)qRelease, (void *)qComplete) ==
          STATUS_INVALID_PARAMETER);
    insert(&csq, &a.irp, &a.context);
    insert(&csq, &b.irp, &b.context);
    CHECK(inHeld == 2 && a.context.Irp == &a.irp && a.context.Csq == &csq);
    CHECK(removeIrp(&csq, &b.context) == &b.irp && inHeld == 1);
    CHECK(removeNext(&csq, NULL) == &a.irp && inHeld == 0);
    CHECK(removeNext(&csq, NULL) == NULL);
}

/* The door's privilege check on a system with no rights (record 0036,
 * section 3.3): every privilege held, SeTcbPrivilege (7) from user and kernel
 * mode alike, called through the table as an import is. */
static void privilege(void)
{
    unsigned char (WK_CALL *check)(unsigned long, long, char) =
        (unsigned char (WK_CALL *)(unsigned long, long, char))find("SeSinglePrivilegeCheck");
    CHECK(check(7, 0, 1) == 1);
    CHECK(check(7, 0, 0) == 1);
    CHECK(check(20, 0, 1) == 1);
}

int main(void)
{
    names();
    privilege();
    bitmaps();
    queue();
    if (failures) {
        printf("wdmext_test: %d failures\n", failures);
        return 1;
    }
    printf("wdmext_test: all passed\n");
    return 0;
}
