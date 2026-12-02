/* Host test of the VMM resource reports (design record 0064).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_res.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define EX CmResourceShareDeviceExclusive
#define DX CmResourceShareDriverExclusive
#define SH CmResourceShareShared
#define PORT CmResourceTypePort
#define MEM CmResourceTypeMemory
#define IRQ CmResourceTypeInterrupt
#define DMA CmResourceTypeDma

typedef struct {
    CM_RESOURCE_LIST List;
    CM_PARTIAL_RESOURCE_DESCRIPTOR Extra[3];
} LIST;

static DRIVER_OBJECT a, b, c;
static DEVICE_OBJECT a1, a2;
static WK_RES_CLAIM *table;
static int failAfter = -1, live;

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID p;
    if (failAfter == 0) return NULL;
    if (failAfter > 0) --failAfter;
    p = calloc(1, bytes);
    CHECK(p);
    ++live;
    return p;
}

VOID WkPoolFree(PVOID p)
{
    CHECK(p && live > 0);
    --live;
    free(p);
}

static void release(PDRIVER_OBJECT driver)
{
    wkResRemove(&table, driver, NULL, WK_RES_USAGE, WK_RES_REMOVE_ALL);
}

static void reset(void)
{
    release(&a);
    release(&b);
    release(&c);
    CHECK(!live);
}

static CM_PARTIAL_RESOURCE_DESCRIPTOR desc(UCHAR type, ULONG start, ULONG length, UCHAR share)
{
    CM_PARTIAL_RESOURCE_DESCRIPTOR d;
    memset(&d, 0, sizeof(d));
    d.Type = type;
    d.ShareDisposition = share;
    switch (type) {
    case PORT:
        d.u.Port.Start.QuadPart = start;
        d.u.Port.Length = length;
        break;
    case MEM:
        d.u.Memory.Start.QuadPart = start;
        d.u.Memory.Length = length;
        break;
    case IRQ:
        d.u.Interrupt.Level = d.u.Interrupt.Vector = start;
        break;
    case DMA:
        d.u.Dma.Channel = start;
        break;
    }
    return d;
}

static LIST single(UCHAR type, ULONG start, ULONG length, UCHAR share)
{
    LIST list;
    memset(&list, 0, sizeof(list));
    list.List.Count = 1;
    list.List.List[0].PartialResourceList.Count = 1;
    list.List.List[0].PartialResourceList.PartialDescriptors[0] = desc(type, start, length, share);
    return list;
}

static ULONG listBytes(const LIST *list)
{
    return (ULONG)(offsetof(CM_RESOURCE_LIST, List) +
        offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors) +
        list->List.List[0].PartialResourceList.Count * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR));
}

static NTSTATUS report(PDRIVER_OBJECT driver, PVOID dl, ULONG ds, PDEVICE_OBJECT device,
    PVOID vl, ULONG vs, UCHAR kind, BOOLEAN override, PBOOLEAN conflict)
{
    return wkResReport(&table, driver, dl, ds, device, vl, vs, kind, override, conflict, NULL);
}

static void expectAt(int line, PDRIVER_OBJECT driver, LIST *dl, PDEVICE_OBJECT device, LIST *vl,
    UCHAR kind, BOOLEAN override, NTSTATUS expected, BOOLEAN hit)
{
    BOOLEAN conflict = !hit;
    NTSTATUS status = report(driver, dl, dl ? listBytes(dl) : 0, device, vl, vl ? listBytes(vl) : 0,
        kind, override, &conflict);
    if (status != expected || conflict != hit) {
        fprintf(stderr, "line %d: status %08x/%08x, conflict %u/%u\n", line,
            (unsigned)status, (unsigned)expected, (unsigned)conflict, (unsigned)hit);
        exit(1);
    }
}

static void usageAt(int line, PDRIVER_OBJECT driver, LIST *list, BOOLEAN hit)
{
    expectAt(line, driver, list, NULL, NULL, WK_RES_USAGE, FALSE,
        hit ? STATUS_CONFLICTING_ADDRESSES : STATUS_SUCCESS, hit);
}

static void detectAt(int line, PDRIVER_OBJECT driver, LIST *list, BOOLEAN hit)
{
    expectAt(line, driver, list, NULL, NULL, WK_RES_DETECTION, FALSE,
        hit ? STATUS_CONFLICTING_ADDRESSES : STATUS_SUCCESS, hit);
}

#define expect(driver, dl, device, vl, kind, override, status, hit) \
    expectAt(__LINE__, driver, dl, device, vl, kind, override, status, hit)
#define usage(driver, list, hit) usageAt(__LINE__, driver, list, hit)
#define detect(driver, list, hit) detectAt(__LINE__, driver, list, hit)

static void testTypesAndSharing(void)
{
    UCHAR type, first, second;
    for (type = PORT; type <= DMA; ++type) {
        for (first = EX; first <= SH; ++first) {
            for (second = EX; second <= SH; ++second) {
                LIST left = single(type, 6, 2, first);
                LIST same = single(type, 6, 2, second);
                LIST apart = single(type, 8, 2, second);
                /* Bus and interface identify no separate resource space. */
                same.List.List[0].BusNumber = 3;
                same.List.List[0].InterfaceType = PCIBus;
                usage(&a, &left, FALSE);
                usage(&b, &same, type == DMA || first != SH || second != SH);
                usage(&b, &apart, FALSE);
                reset();
            }
        }
    }
    {
        WK_RES_RANGE end = { MEM, EX, ~(ULONGLONG)0 - 2, 4 };
        WK_RES_RANGE inside = { MEM, EX, ~(ULONGLONG)0, 1 };
        CHECK(wkResConflict(&end, &inside) && wkResConflict(&inside, &end));
        inside.Length = 0;
        CHECK(!wkResConflict(&end, &inside));
    }
}

static void testOwnersAndRollback(void)
{
    LIST port = single(PORT, 0x300, 8, EX), inside = single(PORT, 0x307, 1, EX);
    LIST next = single(PORT, 0x308, 8, EX), mem = single(MEM, 0x300, 8, EX);
    LIST dma = single(DMA, 1, 1, EX), irq = single(IRQ, 6, 1, SH);
    LIST first = single(PORT, 0x300, 1, EX);
    LIST mixed = port;
    LIST empty = port;
    ULONG size = listBytes(&port);
    empty.List.Count = 0;
    mixed.List.List[0].PartialResourceList.Count = 4;
    mixed.Extra[0] = desc(MEM, 0x300, 8, EX);
    mixed.Extra[1] = desc(IRQ, 6, 1, EX);
    mixed.Extra[2] = desc(DMA, 1, 1, EX);
    usage(&a, &mixed, FALSE);
    usage(&b, &first, TRUE);
    usage(&b, &inside, TRUE);
    usage(&b, &mem, TRUE);
    usage(&b, &irq, TRUE);
    usage(&b, &dma, TRUE);
    usage(&b, &next, FALSE);
    usage(&a, &port, FALSE);
    usage(&c, &mem, FALSE);
    expect(&a, NULL, &a1, &inside, WK_RES_USAGE, FALSE, STATUS_SUCCESS, FALSE);
    expect(&a, NULL, &a2, &inside, WK_RES_USAGE, FALSE, STATUS_SUCCESS, FALSE);
    expect(&a, &next, &a1, &dma, WK_RES_USAGE, FALSE, STATUS_CONFLICTING_ADDRESSES, TRUE);
    usage(&c, &first, TRUE);
    usage(&c, &inside, TRUE);
    usage(&c, &dma, FALSE);
    expect(&a, &next, &a1, &dma, WK_RES_USAGE, TRUE, STATUS_SUCCESS, TRUE);
    release(&b);
    release(&c);
    usage(&b, &next, TRUE);
    expect(&a, NULL, &a2, NULL, WK_RES_USAGE, FALSE, STATUS_SUCCESS, FALSE);
    usage(&b, &next, FALSE);
    usage(&b, &dma, TRUE);
    CHECK(report(&a, &port, 0, &a1, &empty, sizeof(empty.List.Count), WK_RES_USAGE,
        FALSE, NULL) == STATUS_SUCCESS);
    usage(&b, &dma, FALSE);
    usage(&b, &inside, FALSE);
    CHECK(report(&a, &port, size, NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) ==
        STATUS_CONFLICTING_ADDRESSES);
    reset();
}

static void testDetection(void)
{
    LIST p = single(PORT, 0x300, 1, DX), q = single(PORT, 0x301, 1, EX);
    LIST r = single(PORT, 0x302, 1, EX), empty = p;
    empty.List.Count = 0;
    usage(&a, &p, FALSE);
    detect(&b, &p, TRUE);
    expect(&b, &q, &a1, &r, WK_RES_DETECTION, FALSE, STATUS_SUCCESS, FALSE);
    detect(&b, &p, TRUE);
    usage(&c, &r, TRUE);
    detect(&c, &q, TRUE);
    usage(&b, &q, FALSE);
    detect(&b, &r, FALSE);
    detect(&c, &q, TRUE);
    usage(&b, NULL, FALSE);
    detect(&c, &q, FALSE);
    detect(&b, &empty, FALSE);
    usage(&c, &r, FALSE);
    detect(&a, &p, FALSE);
    usage(&a, NULL, FALSE);
    usage(&b, &p, TRUE);
    detect(&a, NULL, FALSE);
    usage(&b, &p, FALSE);
    detect(&c, NULL, FALSE);
    detect(&a, &q, FALSE);
    CHECK(report(&a, &q, 0, NULL, NULL, 0, WK_RES_DETECTION, FALSE, NULL) == STATUS_SUCCESS);
    detect(&b, &q, FALSE);
    usage(&c, NULL, FALSE);
    usage(&b, NULL, FALSE);
    usage(&a, &r, FALSE);
    expect(&a, NULL, &a1, &p, WK_RES_USAGE, FALSE, STATUS_SUCCESS, FALSE);
    detect(&a, &r, FALSE);
    release(&a);
    usage(&c, &p, FALSE);
    usage(&c, &r, FALSE);
    detect(&c, &q, TRUE);
    reset();
}

static void testMalformedAndAllocation(void)
{
    LIST p = single(PORT, 0x300, 1, EX), q = single(PORT, 0x301, 1, EX);
    LIST bad = q;
    ULONG size = listBytes(&p);
    usage(&a, &p, FALSE);
    CHECK(report(NULL, &q, size, NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(report(NULL, NULL, 0, NULL, NULL, 0, WK_RES_DETECTION, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(report(&a, &q, 1, NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(report(&a, &q, size - 1, NULL, NULL, 0, WK_RES_DETECTION, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    bad.List.Count = (ULONG)-1;
    CHECK(report(&a, &q, size, &a1, &bad, size, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    bad.List.Count = 1;
    bad.List.List[0].PartialResourceList.Count = (ULONG)-1;
    CHECK(report(&a, &bad, size, NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(report(&a, NULL, 0, NULL, &q, size, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    failAfter = 1;
    CHECK(report(&a, &q, size, &a1, &q, size, WK_RES_USAGE, TRUE, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(live == 1);
    CHECK(report(&a, &q, size, NULL, NULL, 0, WK_RES_DETECTION, FALSE, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    failAfter = -1;
    usage(&b, &p, TRUE);
    usage(&b, &q, FALSE);
    reset();
}

static void testListLayout(void)
{
    LIST p = single(PORT, 0x300, 1, EX), ignored = single(CmResourceTypeDeviceSpecific, 0, 0, EX);
    LIST q = single(PORT, 0x301, 1, EX);
    UCHAR buffer[sizeof(LIST) * 2];
    ULONG listHeader = (ULONG)offsetof(CM_RESOURCE_LIST, List);
    ULONG size = listBytes(&p), bytes = size + 3 + size - listHeader;
    ULONG count = 2;
    ignored.List.List[0].PartialResourceList.PartialDescriptors[0].u.DeviceSpecificData.DataSize = 3;
    memcpy(buffer, &ignored, size);
    memcpy(buffer, &count, sizeof(count));
    memset(buffer + size, 0xcc, 3);
    memcpy(buffer + size + 3, (UCHAR *)&p + listHeader, size - listHeader);
    CHECK(report(&a, buffer, bytes, NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) == STATUS_SUCCESS);
    usage(&b, &p, TRUE);
    usage(&b, &q, FALSE);
    CHECK(report(&a, buffer, bytes - 1, NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(report(&a, &ignored, size, NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    ignored.List.List[0].PartialResourceList.Count = 2;
    CHECK(report(&a, &ignored, sizeof(ignored), NULL, NULL, 0, WK_RES_USAGE, FALSE, NULL) == STATUS_INVALID_PARAMETER);
    ignored = single(6, 0, 0, EX); /* CmResourceTypeBusNumber */
    usage(&a, &ignored, FALSE);
    usage(&b, &p, FALSE);
    reset();
}

int main(void)
{
    testTypesAndSharing();
    testOwnersAndRollback();
    testDetection();
    testMalformedAndAllocation();
    testListLayout();
    puts("vmm_res_test: resource lists, conflicts, replacement and unload passed");
    return 0;
}
