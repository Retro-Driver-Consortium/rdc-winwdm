/* CONFIGMG bus snapshots used by the Windows 95 query and IRQ paths.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_tree.h"
#include "vxd_pnp.h"

#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bb)
#include "wdxpbusquery_model.h"

volatile KIRQL WkIrql;
static BOOLEAN noRoot, malformed, empty, badConfig, pciRoot;
BOOLEAN WkPciRoot(VOID) { return pciRoot; }
static ULONG configCalls;
static PDRIVER_OBJECT owner;
static BOOLEAN lowPool;

BOOLEAN WkPnpDevnodeHostedBy(WK_DEVNODE node, PDRIVER_OBJECT driver)
{
    return node == 3 && owner == driver;
}
PVOID WkPoolAllocate(SIZE_T bytes) { return lowPool ? NULL : malloc(bytes); }

static WK_CONFIGRET WK_CDECL locate(WK_DEVNODE *node, const char *id, unsigned long flags)
{
    assert(!id && !flags);
    if (noRoot) return WK_CR_NO_SUCH_DEVNODE;
    *node = 1;
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET WK_CDECL getId(WK_DEVNODE node, char *dest, unsigned long len, unsigned long flags)
{
    static const char *const ids[] = {
        "", "HTREE\\ROOT\\0", "ROOT\\*PNP0A00\\0",
        "PCI\\VEN_1234&DEV_5678\\BUS_03&DEV_01&FUNC_00",
        "PCI\\VEN_1234&DEV_2222\\BUS_02&DEV_02&FUNC_00",
        "PCI\\VEN_1234&DEV_5678\\BUS_03&DEV_01&FUNC_01",
        "PCI\\VEN_1234&DEV_5678\\BUS_XX&DEV_01&FUNC_00"
    };
    assert(node && node < sizeof(ids) / sizeof(ids[0]) && !flags && len > strlen(ids[node]));
    strcpy(dest, ids[node]);
    return WK_CR_SUCCESS;
}

static WK_CONFIGRET WK_CDECL config(WK_CMCONFIG *out, WK_DEVNODE node, unsigned long flags)
{
    assert(!flags);
    ++configCalls;
    if (node != 3 && node != 5) return WK_CR_NO_MORE_LOG_CONF;
    memset(out, 0, sizeof(*out));
    out->wNumIRQs = badConfig ? WK_MAX_IRQS + 1 : 1;
    out->bIRQRegisters[0] = 10;
    out->bIRQAttrib[0] = WK_FIRQD_SHARE | WK_FIRQD_LEVEL;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkCmGetChild(WK_DEVNODE *out, WK_DEVNODE node, unsigned long flags)
{
    assert(!flags);
    if (malformed) *out = node;
    else if (node == 1 && !empty) *out = 2;
    else if (node == 3) *out = 5;
    else return WK_CR_NO_SUCH_DEVNODE;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkCmGetSibling(WK_DEVNODE *out, WK_DEVNODE node, unsigned long flags)
{
    assert(!flags);
    if (node == 2 || node == 3) *out = node + 1;
    else if (node == 4) *out = 6;
    else return WK_CR_NO_SUCH_DEVNODE;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET WK_CDECL WkCmGetParent(WK_DEVNODE *out, WK_DEVNODE node, unsigned long flags)
{
    assert(!flags && node > 1);
    *out = node == 5 ? 3 : 1;
    return WK_CR_SUCCESS;
}

const WK_TREE WkTreeCm95 = { .LocateDevNode = locate, .GetDeviceID = getId, .GetAllocLogConf = config };
const WK_TREE *WkTree = &WkTreeCm95;
#include "../kernel/vxd_resassign.c"

typedef struct {
    INTERFACE_TYPE Types[4];
    ULONG Buses[4], Called;
    NTSTATUS Return;
} REPORT;

static NTSTATUS onBus(PVOID context, PUNICODE_STRING path, INTERFACE_TYPE type, ULONG bus,
    PKEY_VALUE_FULL_INFORMATION *data, CONFIGURATION_TYPE controller, ULONG controllerNumber,
    PKEY_VALUE_FULL_INFORMATION *controllerData, CONFIGURATION_TYPE peripheral,
    ULONG peripheralNumber, PKEY_VALUE_FULL_INFORMATION *peripheralData)
{
    REPORT *report = context;
    WCHAR *id;
    assert(path && !path->Length && path->MaximumLength == sizeof(WCHAR));
    assert(controller == ArcSystem && !controllerNumber && !controllerData);
    assert(peripheral == ArcSystem && !peripheralNumber && !peripheralData);
    assert(data && data[0] && data[0]->Type == REG_SZ && data[0]->DataLength == 4 * sizeof(WCHAR));
    assert(!data[1] && !data[2] && report->Called < 4);
    id = (WCHAR *)((PUCHAR)data[0] + data[0]->DataOffset);
    assert(id[0] == (type == PCIBus ? 'P' : 'I') && !id[3]);
    report->Types[report->Called] = type;
    report->Buses[report->Called++] = bus;
    return report->Return;
}

int main(void)
{
    REPORT report = {0};
    INTERFACE_TYPE pci = PCIBus, isa = Isa, absent = MicroChannel;
    CONFIGURATION_TYPE controller = DiskController;
    ULONG bus = 3;
    DRIVER_OBJECT driver = {0}, foreign = {0};
    UNICODE_STRING path = {0};
    PCM_RESOURCE_LIST assigned = NULL;
    assert(WkQueryDeviceDescription(&pci, NULL, NULL, NULL, NULL, NULL, NULL, NULL) == STATUS_INVALID_PARAMETER);
    assert(WkQueryDeviceDescription(NULL, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_NOT_IMPLEMENTED);
    assert(WkQueryDeviceDescription(&pci, NULL, &controller, NULL, NULL, NULL, onBus, &report) == STATUS_NOT_SUPPORTED);
    assert(WkQueryDeviceDescription(&absent, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(WkQueryDeviceDescription(&isa, &bus, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(!report.Called);
    assert(WkQueryDeviceDescription(&isa, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_SUCCESS);
    assert(WkQueryDeviceDescription(&pci, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_SUCCESS);
    assert(report.Called == 3 && report.Types[0] == Isa && report.Types[1] == PCIBus &&
        report.Buses[0] == 0 && report.Buses[1] == 2 && report.Buses[2] == 3);
    report.Called = 0;
    assert(WkQueryDeviceDescription(&pci, &bus, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_SUCCESS);
    assert(report.Called == 1 && report.Types[0] == PCIBus && report.Buses[0] == 3);
    report.Called = 0;
    assert(WkQueryDeviceDescription(&pci, &bus, NULL, &bus, &controller, &bus, onBus, &report) == STATUS_SUCCESS);
    assert(report.Called == 1 && report.Buses[0] == 3);
    report.Called = 0;
    report.Return = STATUS_UNSUCCESSFUL;
    assert(WkQueryDeviceDescription(&pci, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_UNSUCCESSFUL);
    assert(report.Called == 1 && report.Buses[0] == 2);
    report.Called = 0;
    malformed = TRUE;
    assert(WkQueryDeviceDescription(&pci, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_UNSUCCESSFUL);
    assert(!report.Called);
    malformed = FALSE;
    empty = TRUE;
    assert(WkQueryDeviceDescription(&pci, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_OBJECT_NAME_NOT_FOUND);
    assert(!report.Called);
    report.Return = STATUS_SUCCESS;
    pciRoot = TRUE;
    assert(WkQueryDeviceDescription(&pci, NULL, NULL, NULL, NULL, NULL, onBus, &report) == STATUS_SUCCESS);
    assert(report.Called == 1 && report.Buses[0] == 0 && report.Types[0] == PCIBus);
    report.Called = 0;
    pciRoot = FALSE;
    empty = FALSE;
    noRoot = TRUE;
    assert(!WkResPciIrq(3, 10) && !configCalls);
    noRoot = FALSE;
    assert(!WkResPciIrq(256, 10) && !WkResPciIrq(3, 2) && !WkResPciIrq(3, 16) && !configCalls);
    assert(WkResPciIrq(3, 10) && !WkResPciIrq(2, 10) && !WkResPciIrq(3, 11));
    owner = &driver;
    assert(WkAssignSlotResources(&path, NULL, &foreign, NULL, PCIBus, 3, 1, &assigned) == STATUS_NOT_SUPPORTED);
    assert(WkAssignSlotResources(&path, NULL, &driver, NULL, PCIBus, 3, 0x101, &assigned) == STATUS_NOT_SUPPORTED);
    assert(WkAssignSlotResources(&path, NULL, &driver, NULL, Isa, 3, 1, &assigned) == STATUS_NOT_SUPPORTED);
    assert(WkAssignSlotResources(&path, NULL, &driver, NULL, PCIBus, 2, 1, &assigned) == STATUS_NOT_SUPPORTED);
    assert(WkAssignSlotResources(&path, NULL, &driver, NULL, PCIBus, 3, 1, NULL) == STATUS_INVALID_PARAMETER);
    assert(!assigned);
    lowPool = TRUE;
    assert(WkAssignSlotResources(&path, NULL, &driver, NULL, PCIBus, 3, 1, &assigned) == STATUS_INSUFFICIENT_RESOURCES);
    assert(!assigned);
    lowPool = FALSE;
    assert(WkAssignSlotResources(&path, NULL, &driver, NULL, PCIBus, 3, 1, &assigned) == STATUS_SUCCESS);
    assert(assigned && assigned->Count == 1 && assigned->List[0].InterfaceType == PCIBus &&
        assigned->List[0].BusNumber == 3);
    assert(assigned->List[0].PartialResourceList.PartialDescriptors[0].u.Interrupt.Vector == 10);
    assert(assigned->List[0].PartialResourceList.PartialDescriptors[0].ShareDisposition == CmResourceShareShared);
    free(assigned);
    badConfig = TRUE;
    assert(!WkResPciIrq(3, 10));
    WkIrql = DISPATCH_LEVEL;
    assert(!WkResPciIrq(3, 10));
    WkIrql = PASSIVE_LEVEL;
    WkTree = NULL;
    assert(!WkResPciIrq(3, 10));
    puts("vxd_resassign_test: CONFIGMG bus snapshots, selectors, callback failure and assigned IRQs passed");
    return 0;
}
