/* Track hosted resource reports alongside CONFIGMG allocations so drivers
 * can check for conflicts on the VMM backend (design record 0064).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_res.h"
#include "vxd_pnp.h"
#include "vxd_tree.h"

#define WK_RES_NODE_LIMIT 4096
#define WK_RES_CM_DESCRIPTORS (WK_MAX_IO_PORTS + WK_MAX_MEM_REGISTERS + WK_MAX_IRQS + WK_MAX_DMA_CHANNELS)

static WK_RES_CLAIM *claims;
static KEVENT reportLock;
static BOOLEAN lockReady;

static NTSTATUS lockReports(VOID)
{
    ULONG token = WkPlatDisable();
    if (!lockReady) {
        WvKeInitializeEvent(&reportLock, SynchronizationEvent, TRUE);
        lockReady = TRUE;
    }
    WkPlatRestore(token);
    /* Keep interrupts enabled across calls into CONFIGMG. */
    return WvKeWaitForSingleObject(&reportLock, Executive, KernelMode, FALSE, NULL);
}

static VOID unlockReports(VOID)
{
    WvKeSetEvent(&reportLock, 0, FALSE);
}

typedef struct {
    const WK_RES_CLAIM *Pending;
    BOOLEAN Conflict;
} WK_RES_SCAN;

static NTSTATUS compareSystemRange(PVOID context, const WK_RES_RANGE *range)
{
    WK_RES_SCAN *scan = context;
    if (wkResMatches(scan->Pending, range)) scan->Conflict = TRUE;
    return STATUS_SUCCESS;
}

static VOID scanNode(WK_DEVNODE node, PDRIVER_OBJECT driver, WK_RES_SCAN *scan)
{
    WK_CMCONFIG config;
    struct {
        CM_RESOURCE_LIST List;
        CM_PARTIAL_RESOURCE_DESCRIPTOR Extra[WK_RES_CM_DESCRIPTORS - 1];
    } resources;
    ULONG bytes;

    if (WkPnpDevnodeHostedBy(node, driver)) return;
    if (WkCmGetAllocLogConf(&config, node, WK_CM_GET_ALLOC_LOG_CONF_ALLOC) != WK_CR_SUCCESS) return;
    /* Use the same raw lengths and IRQ attributes as IRP_MN_START_DEVICE. */
    bytes = WkPnpBuildResources(&config, 0, FALSE, &resources.List, sizeof(resources));
    wkResWalk(&resources.List, bytes, compareSystemRange, scan, NULL);
}

static BOOLEAN scanSystem(PDRIVER_OBJECT driver, const WK_RES_CLAIM *pending)
{
    WK_RES_SCAN scan;
    WK_DEVNODE root, node, next;
    ULONG visits, depth = 0;
    scan.Pending = pending;
    scan.Conflict = FALSE;

    if (WkTree != &WkTreeCm95) {
        WkPlatDebug("WINWDM resource report: no CONFIGMG resource view\r\n");
        return FALSE;
    }
    /* A NULL ID locates the CONFIGMG root, as in wkn95.c's onlyNode. */
    if (WkCmLocateDevNode(&root, NULL, 0) != WK_CR_SUCCESS || !root) return FALSE;
    node = root;
    for (visits = 0; visits < WK_RES_NODE_LIMIT; ++visits) {
        scanNode(node, driver, &scan);
        if (WkCmGetChild(&next, node, 0) == WK_CR_SUCCESS) {
            if (!next || next == node || next == root) break;
            node = next;
            ++depth;
            continue;
        }
        /* Use parent links to unwind without putting a tree-sized stack
         * on the caller's kernel stack. Each ascent spends one descent. */
        for (;;) {
            if (!depth || node == root) return scan.Conflict;
            if (WkCmGetSibling(&next, node, 0) == WK_CR_SUCCESS) {
                if (!next || next == node || next == root) return scan.Conflict;
                node = next;
                break;
            }
            if (WkCmGetParent(&next, node, 0) != WK_CR_SUCCESS || !next || next == node)
                return scan.Conflict;
            node = next;
            --depth;
        }
    }
    return scan.Conflict;
}

static NTSTATUS report(PDRIVER_OBJECT driver, PVOID driverList, ULONG driverSize,
    PDEVICE_OBJECT device, PVOID deviceList, ULONG deviceSize, UCHAR kind,
    BOOLEAN overrideConflict, PBOOLEAN conflict)
{
    NTSTATUS status = lockReports();
    if (status != STATUS_SUCCESS) return status;
    status = wkResReport(&claims, driver, driverList, driverSize, device, deviceList,
        deviceSize, kind, overrideConflict, conflict, scanSystem);
    unlockReports();
    return status;
}

static NTSTATUS NTAPI ioReportResourceUsage(PUNICODE_STRING className, PDRIVER_OBJECT driver, PVOID driverList,
    ULONG driverListSize, PDEVICE_OBJECT device, PVOID deviceList, ULONG deviceListSize,
    BOOLEAN overrideConflict, PBOOLEAN conflict)
{
    (void)className;
    return report(driver, driverList, driverListSize, device, deviceList, deviceListSize,
        WK_RES_USAGE, overrideConflict, conflict);
}

static NTSTATUS NTAPI ioReportResourceForDetection(PDRIVER_OBJECT driver, PVOID driverList, ULONG driverListSize,
    PDEVICE_OBJECT device, PVOID deviceList, ULONG deviceListSize, PBOOLEAN conflict)
{
    return report(driver, driverList, driverListSize, device, deviceList, deviceListSize,
        WK_RES_DETECTION, FALSE, conflict);
}

VOID WkResRelease(PDRIVER_OBJECT driver)
{
    if (lockReports() != STATUS_SUCCESS) return;
    wkResRemove(&claims, driver, NULL, WK_RES_USAGE, WK_RES_REMOVE_ALL);
    unlockReports();
}

const WK_EXPORT WkResExports[] = {
    { "IoReportResourceUsage", (PVOID)ioReportResourceUsage },
    { "IoReportResourceForDetection", (PVOID)ioReportResourceForDetection },
    { NULL, NULL }
};
