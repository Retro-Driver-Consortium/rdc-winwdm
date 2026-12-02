/* Host test of the VMM resource reports (design record 0064).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "vxd_pnp.h"
#include "vxd_tree.h"

enum { WK_RES_USAGE, WK_RES_DETECTION };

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
static const WK_TREE otherTree = { 0 };
const WK_TREE WkTreeCm95 = { 0 };
const WK_TREE *WkTree = &otherTree;
static unsigned masked, locked, noSystemLogs;

ULONG WkPlatDisable(VOID)
{
    return masked++;
}

VOID WkPlatRestore(ULONG token)
{
    CHECK(masked == token + 1);
    masked = token;
}

VOID WkPlatDebug(PCSTR text)
{
    CHECK(locked && !masked);
    CHECK(strstr(text, "no CONFIGMG"));
    ++noSystemLogs;
}

VOID NTAPI WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    CHECK(masked && type == SynchronizationEvent && state);
    event->Header.SignalState = state;
}

NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PRKEVENT event = object;
    CHECK(!masked && !locked && event->Header.SignalState == 1);
    CHECK(reason == Executive && mode == KernelMode && !alertable && !timeout);
    event->Header.SignalState = 0;
    locked = 1;
    return STATUS_SUCCESS;
}

LONG NTAPI WvKeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    CHECK(!masked && locked && !event->Header.SignalState && !increment && !wait);
    event->Header.SignalState = 1;
    locked = 0;
    return 0;
}

enum { FIXED_TREE, LONG_TREE, CYCLE_TREE, SELF_LOOP, BAD_PARENT };
static int topology;
static unsigned configReads, visited;
static BOOLEAN failLocate;
static PDRIVER_OBJECT hostedOwner;
static WK_CMCONFIG configs[6];
static WK_CONFIGRET configResult[6];

WK_CONFIGRET WK_CDECL WkCmLocateDevNode(WK_DEVNODE *node, const char *id, unsigned long flags)
{
    CHECK(locked && !masked && !id && !flags);
    configReads = visited = 0;
    if (failLocate) return WK_CR_NO_SUCH_DEVNODE;
    *node = 1;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkCmGetChild(WK_DEVNODE *child, WK_DEVNODE node, unsigned long flags)
{
    CHECK(locked && !masked && !flags);
    if (topology == LONG_TREE) *child = node + 1;
    else if (topology == SELF_LOOP) *child = node;
    else if (node == 1) *child = 2;
    else if (node == 2 && (topology == FIXED_TREE || topology == BAD_PARENT)) *child = 3;
    else if (node == 4 && topology == FIXED_TREE) *child = 5;
    else return WK_CR_NO_SUCH_DEVNODE;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkCmGetSibling(WK_DEVNODE *sibling, WK_DEVNODE node, unsigned long flags)
{
    CHECK(locked && !masked && !flags);
    if (node == 2) *sibling = 4;
    else if (node == 4 && topology == CYCLE_TREE) *sibling = 2;
    else return WK_CR_NO_SUCH_DEVNODE;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkCmGetParent(WK_DEVNODE *parent, WK_DEVNODE node, unsigned long flags)
{
    CHECK(locked && !masked && !flags && node > 1 && node <= 5);
    if (topology == BAD_PARENT) *parent = node;
    else if (node == 3) *parent = 2;
    else if (node == 5) *parent = 4;
    else *parent = 1;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkCmGetAllocLogConf(WK_CMCONFIG *config, WK_DEVNODE node, unsigned long flags)
{
    CHECK(locked && !masked && flags == WK_CM_GET_ALLOC_LOG_CONF_ALLOC);
    CHECK(++configReads <= 4096);
    if (topology != FIXED_TREE) return WK_CR_NO_MORE_LOG_CONF;
    CHECK(node > 0 && node < 6);
    *config = configs[node];
    return configResult[node];
}

BOOLEAN WkPnpDevnodeHostedBy(WK_DEVNODE node, PDRIVER_OBJECT driver)
{
    CHECK(locked && !masked);
    CHECK(++visited <= 4096);
    return node == 3 && driver == hostedOwner;
}

static int failAfter = -1, live;

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID p;
    CHECK(locked && !masked);
    if (failAfter == 0) return NULL;
    if (failAfter > 0) --failAfter;
    p = calloc(1, bytes);
    CHECK(p);
    ++live;
    return p;
}

VOID WkPoolFree(PVOID p)
{
    CHECK(locked && !masked && p && live > 0);
    --live;
    free(p);
}

static void release(PDRIVER_OBJECT driver)
{
    WkResRelease(driver);
    CHECK(!locked && !masked);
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

typedef NTSTATUS (NTAPI *USAGE)(PUNICODE_STRING, PDRIVER_OBJECT, PVOID, ULONG,
    PDEVICE_OBJECT, PVOID, ULONG, BOOLEAN, PBOOLEAN);
typedef NTSTATUS (NTAPI *DETECTION)(PDRIVER_OBJECT, PVOID, ULONG, PDEVICE_OBJECT, PVOID, ULONG, PBOOLEAN);

static USAGE usageExport;
static DETECTION detectionExport;

static NTSTATUS report(PDRIVER_OBJECT driver, PVOID dl, ULONG ds, PDEVICE_OBJECT device,
    PVOID vl, ULONG vs, UCHAR kind, BOOLEAN override, PBOOLEAN conflict)
{
    NTSTATUS status;
    if (kind == WK_RES_USAGE)
        status = usageExport(NULL, driver, dl, ds, device, vl, vs, override, conflict);
    else status = detectionExport(driver, dl, ds, device, vl, vs, conflict);
    CHECK(!locked && !masked);
    return status;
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
        LIST end = single(MEM, 0, 4, EX), inside = single(MEM, 0, 1, EX);
        end.List.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Start.QuadPart = -3;
        inside.List.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Start.QuadPart = -1;
        usage(&a, &end, FALSE);
        usage(&b, &inside, TRUE);
        release(&a);
        usage(&a, &inside, FALSE);
        usage(&b, &end, TRUE);
        end.List.List[0].PartialResourceList.PartialDescriptors[0].u.Memory.Length = 0;
        usage(&b, &end, FALSE);
        reset();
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

static void testSystem(void)
{
    LIST port = single(PORT, 0x3f7, 1, SH), next = single(PORT, 0x3f8, 1, EX);
    LIST mem = single(MEM, 0xa0100, 2, EX), shared = single(IRQ, 5, 1, SH);
    LIST irq = single(IRQ, 9, 1, SH), dma = single(DMA, 2, 1, SH);
    LIST root = single(PORT, 0x20, 1, EX);
    unsigned logs = noSystemLogs;
    WkTree = &WkTreeCm95;
    configs[1].wNumIOPorts = 1;
    configs[1].wIOPortBase[0] = 0x20;
    configs[1].wIOPortLength[0] = 2;
    configs[2].wNumIRQs = 2;
    configs[2].bIRQRegisters[0] = 5;
    configs[2].bIRQAttrib[0] = WK_FIRQD_SHARE;
    configs[2].bIRQRegisters[1] = 9;
    configs[3].wNumIOPorts = 1;
    configs[3].wIOPortBase[0] = 0x3f0;
    configs[3].wIOPortLength[0] = 8;
    configs[4].wNumMemWindows = 1;
    configs[4].dMemBase[0] = 0xa0000;
    configs[4].dMemLength[0] = 0x1000;
    configs[5].wNumDMAs = 1;
    configs[5].bDMALst[0] = 2;

    usage(&a, &root, TRUE);
    CHECK(visited == 5 && configReads == 5);
    detect(&a, &port, TRUE);
    detect(&a, &next, FALSE);
    usage(&a, &mem, TRUE);
    usage(&a, &shared, FALSE);
    shared.List.List[0].PartialResourceList.PartialDescriptors[0].ShareDisposition = EX;
    usage(&a, &shared, TRUE);
    usage(&a, &irq, TRUE);
    usage(&a, &dma, TRUE);
    expect(&a, &dma, NULL, NULL, WK_RES_USAGE, TRUE, STATUS_SUCCESS, TRUE);
    release(&a);

    hostedOwner = &a;
    usage(&a, &port, FALSE);
    CHECK(visited == 5 && configReads == 4);
    release(&a);
    usage(&b, &port, TRUE);
    CHECK(visited == 5 && configReads == 5);

    configResult[4] = WK_CR_NO_MORE_LOG_CONF;
    configResult[5] = WK_CR_FAILURE;
    usage(&a, &mem, FALSE);
    detect(&a, &dma, FALSE);
    configResult[4] = configResult[5] = WK_CR_SUCCESS;
    usage(&a, &mem, TRUE);
    detect(&a, &dma, TRUE);
    failLocate = TRUE;
    usage(&a, &root, FALSE);
    CHECK(!visited && !configReads);
    failLocate = FALSE;
    release(&a);

    topology = LONG_TREE;
    usage(&b, &root, FALSE);
    CHECK(visited == 4096 && configReads == 4096);
    topology = CYCLE_TREE;
    usage(&b, &root, FALSE);
    CHECK(visited == 4096 && configReads == 4096);
    topology = SELF_LOOP;
    usage(&b, &root, FALSE);
    CHECK(visited == 1);
    topology = BAD_PARENT;
    usage(&b, &root, FALSE);
    CHECK(visited == 3);
    CHECK(noSystemLogs == logs);
    reset();

    WkTree = &otherTree;
    usage(&b, &dma, FALSE);
    CHECK(visited == 3 && noSystemLogs == logs + 1);
    reset();
}

int main(void)
{
    const WK_EXPORT *e;
    for (e = WkResExports; e->Name; ++e) {
        if (!strcmp(e->Name, "IoReportResourceUsage")) usageExport = (USAGE)e->Address;
        else if (!strcmp(e->Name, "IoReportResourceForDetection")) detectionExport = (DETECTION)e->Address;
    }
    CHECK(usageExport && detectionExport);
    testTypesAndSharing();
    testOwnersAndRollback();
    testDetection();
    testMalformedAndAllocation();
    testListLayout();
    testSystem();
    puts("vmm_res_test: resource reports, unload and CONFIGMG tree passed");
    return 0;
}
