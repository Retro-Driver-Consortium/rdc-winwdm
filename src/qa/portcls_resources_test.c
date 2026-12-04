/* Host test of kernel/portcls_resources.c, PortCls's resource lists:
 * a device started with no hardware resources (both lists NULL, as WINWDM
 * starts a USB child) gets an empty list; one list without the other is
 * refused; a list of entries is copied and searched by type; a sublist takes
 * entries from its parent.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include "portcls_x86.h"

static int failures, checks, live, failAt = -1, allocations;

#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

PVOID ExAllocatePool(POOL_TYPE pool, size_t bytes)
{
    PVOID p;
    (void)pool;
    if (allocations++ == failAt) return NULL;
    p = malloc(bytes ? bytes : 1);
    if (p) ++live;
    return p;
}
VOID ExFreePool(PVOID p)
{
    if (p) --live;
    free(p);
}
VOID KeInitializeSpinLock(PKSPIN_LOCK lock) { *lock = 0; }
VOID KeInitializeSemaphore(KSEMAPHORE *s, LONG count, LONG limit)
{
    s->Count = count;
    s->Limit = limit;
}
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable,
                               PVOID timeout)
{
    KSEMAPHORE *s = object;
    (void)reason; (void)mode; (void)alertable; (void)timeout;
    if (s->Count <= 0) {
        ++failures;
        printf("FAIL: semaphore taken twice\n");
    }
    --s->Count;
    return STATUS_SUCCESS;
}
LONG KeReleaseSemaphore(KSEMAPHORE *s, LONG increment, LONG adjustment, BOOLEAN wait)
{
    LONG before = s->Count;
    (void)increment; (void)wait;
    s->Count += adjustment;
    return before;
}
ULONG NTAPI ExInterlockedAddUlong(PULONG value, ULONG increment, PKSPIN_LOCK lock)
{
    ULONG before = *value;
    (void)lock;
    *value += increment;
    return before;
}

#include "portcls_resources.c"

/* One group of three entries, laid out as a CM_RESOURCE_LIST. */
typedef struct {
    CM_RESOURCE_LIST Head;
    CM_PARTIAL_RESOURCE_DESCRIPTOR More[2];
} THREE;

static void fill(THREE *three, ULONG base)
{
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d = three->Head.List[0].PartialResourceList.PartialDescriptors;
    memset(three, 0, sizeof(*three));
    three->Head.Count = 1;
    three->Head.List[0].PartialResourceList.Count = 3;
    d[0].Type = CmResourceTypePort;
    d[0].u.Port.Start.LowPart = base;
    d[0].u.Port.Length = 0x40;
    d[1].Type = CmResourceTypeInterrupt;
    d[1].u.Interrupt.Vector = base + 1;
    d[2].Type = CmResourceTypePort;
    d[2].u.Port.Start.LowPart = base + 0x100;
    d[2].u.Port.Length = 0x10;
}

static void noResources(void)
{
    PRESOURCELIST list = (PRESOURCELIST)1, sub = (PRESOURCELIST)1;
    CM_PARTIAL_RESOURCE_DESCRIPTOR a, b;
    NTSTATUS status = PcNewResourceList(&list, NULL, NonPagedPool, NULL, NULL);
    CHECK(status == STATUS_SUCCESS);
    if (!NT_SUCCESS(status)) return;
    CHECK(list != NULL);
    CHECK(list->lpVtbl->NumberOfEntries(list) == 0);
    CHECK(list->lpVtbl->NumberOfEntriesOfType(list, CmResourceTypePort) == 0);
    CHECK(list->lpVtbl->FindTranslatedEntry(list, CmResourceTypePort, 0) == NULL);
    CHECK(list->lpVtbl->FindUntranslatedEntry(list, CmResourceTypeInterrupt, 0) == NULL);
    CHECK(list->lpVtbl->TranslatedList(list) == NULL);
    CHECK(list->lpVtbl->UntranslatedList(list) == NULL);
    memset(&a, 0, sizeof(a));
    b = a;
    CHECK(list->lpVtbl->AddEntry(list, &a, &b) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(list->lpVtbl->NumberOfEntries(list) == 0);
    CHECK(PcNewResourceSublist(&sub, NULL, NonPagedPool, list, 2) == STATUS_NOT_SUPPORTED);
    CHECK(sub == NULL);
    CHECK(live == 1);
    CHECK(list->lpVtbl->AddRef(list) == 2);
    CHECK(list->lpVtbl->Release(list) == 1);
    CHECK(list->lpVtbl->Release(list) == 0);
    CHECK(live == 0);
}

static void oneListMissing(void)
{
    THREE three;
    PRESOURCELIST list = (PRESOURCELIST)1;
    fill(&three, 0x220);
    CHECK(PcNewResourceList(&list, NULL, NonPagedPool, &three.Head, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(list == NULL);
    list = (PRESOURCELIST)1;
    CHECK(PcNewResourceList(&list, NULL, NonPagedPool, NULL, &three.Head) == STATUS_INVALID_PARAMETER);
    CHECK(list == NULL);
    CHECK(PcNewResourceList(NULL, NULL, NonPagedPool, NULL, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(live == 0);
}

static void outOfPool(void)
{
    PRESOURCELIST list = (PRESOURCELIST)1;
    allocations = 0;
    failAt = 0;
    CHECK(PcNewResourceList(&list, NULL, NonPagedPool, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(list == NULL);
    failAt = -1;
    CHECK(live == 0);
}

static void withEntries(void)
{
    THREE cooked, raw;
    PRESOURCELIST list, sub;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
    fill(&cooked, 0x1000);
    fill(&raw, 0x220);
    CHECK(PcNewResourceList(&list, NULL, NonPagedPool, &cooked.Head, &raw.Head) == STATUS_SUCCESS);
    CHECK(list->lpVtbl->NumberOfEntries(list) == 3);
    CHECK(list->lpVtbl->NumberOfEntriesOfType(list, CmResourceTypePort) == 2);
    d = list->lpVtbl->FindTranslatedEntry(list, CmResourceTypePort, 1);
    CHECK(d && d->u.Port.Start.LowPart == 0x1100);
    d = list->lpVtbl->FindUntranslatedEntry(list, CmResourceTypePort, 1);
    CHECK(d && d->u.Port.Start.LowPart == 0x320);
    CHECK(list->lpVtbl->FindTranslatedEntry(list, CmResourceTypePort, 2) == NULL);
    CHECK(list->lpVtbl->TranslatedList(list) && list->lpVtbl->TranslatedList(list)->Count == 1);
    CHECK(PcNewResourceSublist(&sub, NULL, NonPagedPool, list, 1) == STATUS_SUCCESS);
    CHECK(sub->lpVtbl->NumberOfEntries(sub) == 0);
    CHECK(sub->lpVtbl->AddEntryFromParent(sub, list, CmResourceTypeInterrupt, 0) == STATUS_SUCCESS);
    d = sub->lpVtbl->FindTranslatedEntry(sub, CmResourceTypeInterrupt, 0);
    CHECK(d && d->u.Interrupt.Vector == 0x1001);
    CHECK(sub->lpVtbl->AddEntryFromParent(sub, list, CmResourceTypePort, 0) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(sub->lpVtbl->Release(sub) == 0);
    CHECK(list->lpVtbl->Release(list) == 0);
    CHECK(live == 0);
    /* Groups of different lengths are refused. */
    raw.Head.List[0].PartialResourceList.Count = 2;
    CHECK(PcNewResourceList(&list, NULL, NonPagedPool, &cooked.Head, &raw.Head) == STATUS_INVALID_PARAMETER);
    CHECK(live == 0);
}

int main(void)
{
    noResources();
    oneListMissing();
    outOfPool();
    withEntries();
    printf("portcls_resources_test: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
