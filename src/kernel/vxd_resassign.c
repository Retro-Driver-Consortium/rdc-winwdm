/* CONFIGMG resource and bus description snapshots.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_tree.h"
#include "vxd_pnp.h"

#include "wdxpbusquery.h"

static int WK_CDECL snapshot(WK_XP_CM_VISIT visit, PVOID context)
{
    WK_XP_CM_TREE tree;
    if (WkIrql != PASSIVE_LEVEL || WkTree != &WkTreeCm95) return 0;
    tree.Locate = WkTree->LocateDevNode;
    tree.Id = WkTree->GetDeviceID;
    tree.Child = WkCmGetChild;
    tree.Sibling = WkCmGetSibling;
    tree.Parent = WkCmGetParent;
    return WkXpCmWalk(&tree, visit, context);
}

typedef struct {
    ULONG Bus, Irq;
    BOOLEAN Found;
} WK_PCI_IRQ;

static VOID recordIrq(WK_DEVNODE node, const char *id, PVOID context)
{
    WK_PCI_IRQ *request = context;
    WK_CMCONFIG config;
    ULONG bus, dev, fun, i;
    if (request->Found || !WkPnpParsePciInstance(id, &bus, &dev, &fun) || bus != request->Bus ||
        WkTree->GetAllocLogConf(&config, node, WK_CM_GET_ALLOC_LOG_CONF_ALLOC) != WK_CR_SUCCESS ||
        config.wNumIRQs > WK_MAX_IRQS) return;
    for (i = 0; i < config.wNumIRQs; ++i)
        if (config.bIRQRegisters[i] == request->Irq) request->Found = TRUE;
}

BOOLEAN WkResPciIrq(ULONG bus, ULONG irq)
{
    WK_PCI_IRQ request;
    if (bus > 255 || irq < 3 || irq > 15) return FALSE;
    request.Bus = bus;
    request.Irq = irq;
    request.Found = FALSE;
    return snapshot(recordIrq, &request) && request.Found;
}

typedef struct {
    ULONG Bus, Slot;
    PDRIVER_OBJECT Driver;
    WK_CMCONFIG Config;
    BOOLEAN Found, Duplicate;
} WK_SLOT_ASSIGNMENT;

static VOID recordSlot(WK_DEVNODE node, const char *id, PVOID context)
{
    WK_SLOT_ASSIGNMENT *request = context;
    ULONG bus, device, function;
    if (!WkPnpParsePciInstance(id, &bus, &device, &function) || bus != request->Bus ||
        device > 31 || function > 7 || (device | (function << 5)) != request->Slot)
        return;
    if (request->Found) {
        request->Duplicate = TRUE;
        return;
    }
    request->Found = TRUE;
    /* CONFIGMG already owns the decode and claim for an attached hosted
     * stack. Reading that grant is safe even when BAR sizing would not be. */
    if (!WkPnpDevnodeHostedBy(node, request->Driver) ||
        WkTree->GetAllocLogConf(&request->Config, node, WK_CM_GET_ALLOC_LOG_CONF_ALLOC) != WK_CR_SUCCESS)
        request->Duplicate = TRUE;
}

/* XP DDK ntddk.h HalAssignSlotResources. Only an existing PCI assignment
 * owned by this driver is admissible until CONFIGMG allocation is qualified. */
NTSTATUS NTAPI WkAssignSlotResources(PUNICODE_STRING registryPath, PUNICODE_STRING className,
    PDRIVER_OBJECT driver, PDEVICE_OBJECT device, INTERFACE_TYPE type, ULONG bus, ULONG slot,
    PCM_RESOURCE_LIST *allocated)
{
    WK_SLOT_ASSIGNMENT request;
    PCM_RESOURCE_LIST list;
    ULONG bytes;

    (void)className;
    if (!registryPath || !driver || !allocated || (device && device->DriverObject != driver))
        return STATUS_INVALID_PARAMETER;
    if (type != PCIBus || bus > 255 || slot > 255) return STATUS_NOT_SUPPORTED;
    request.Bus = bus;
    request.Slot = slot;
    request.Driver = driver;
    request.Found = request.Duplicate = FALSE;
    if (!snapshot(recordSlot, &request)) return STATUS_UNSUCCESSFUL;
    if (!request.Found || request.Duplicate || request.Config.wNumMemWindows > WK_MAX_MEM_REGISTERS ||
        request.Config.wNumIOPorts > WK_MAX_IO_PORTS || request.Config.wNumIRQs > WK_MAX_IRQS ||
        request.Config.wNumDMAs > WK_MAX_DMA_CHANNELS)
        return STATUS_NOT_SUPPORTED;
    bytes = WkPnpBuildResources(&request.Config, bus, FALSE, NULL, 0);
    if (!bytes) return STATUS_NOT_SUPPORTED;
    list = WkPoolAllocate(bytes);
    if (!list) return STATUS_INSUFFICIENT_RESOURCES;
    WkPnpBuildResources(&request.Config, bus, FALSE, list, bytes);
    *allocated = list;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI WkQueryDeviceDescription(INTERFACE_TYPE *type, PULONG number,
    PCONFIGURATION_TYPE controller, PULONG controllerNumber, PCONFIGURATION_TYPE peripheral,
    PULONG peripheralNumber, PIO_QUERY_DEVICE_ROUTINE callout, PVOID context)
{
    WK_XP_CM_SOURCE source = WkIrql == PASSIVE_LEVEL && WkTree == &WkTreeCm95 ? snapshot : NULL;
    /* A root driver can query while CONFIGMG still has only its root node. */
    return WkXpQueryBuses(source, WkPciRoot, type, number, controller, controllerNumber, peripheral,
        peripheralNumber, callout, context);
}
