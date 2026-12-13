/* WKNDIS.SYS on Windows 95: one child device per ready adapter, of device
 * id WKNDIS\ADAPTER and instance id the adapter's permanent address, which
 * WINWDM.386 makes a device node of as it makes one for any child a hosted
 * driver reports (design record 0030, section 3.8; question 266). The
 * translator's INF installs on that node, so that NDIS.VXD loads and halts
 * the translator with it. Reported only once the VMM backend's loader has
 * asked for nodes (WkNdisNodes); on NT no child is reported.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNDISNODE_H
#define WINWDM_WKNDISNODE_H

#include "wkndis.h"

/* Exported: the VMM backend's loader calls it once it has loaded the host
 * (kernel/vxd_loader.c, ndisLookup). */
VOID NTAPI WkNdisNodes(VOID);
BOOLEAN WkNdisNodesWanted(VOID);

/* The adapter became ready with its permanent address: its child reported
 * (a new one unless a present one already has that address). */
void WkNdisNodeReady(WKN_ADAPTER *a);
/* The adapter is going (a surprise removal or a removal): its children are
 * no longer reported; each is deleted at its own removal or at the
 * adapter's. */
void WkNdisNodeGone(WKN_ADAPTER *a);
/* BusRelations asked of the adapter's device: the present children added
 * to the answer, which the caller then passes down. */
void WkNdisNodeRelations(WKN_ADAPTER *a, PIRP irp);
/* The adapter's device is being deleted: its children with it. */
void WkNdisNodeParentRemoved(WKN_ADAPTER *a);
/* An IRP sent to a child: TRUE, with the IRP completed and *result its
 * status, when device is one; FALSE otherwise. */
BOOLEAN WkNdisNodeDispatch(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result);

/* wkndis.c (record 0030, section 3.4f): a device the host has just made on a
 * miniport's driver object, recorded as the host's until its backend reports
 * its deletion done (FALSE: no memory for the record; the caller deletes the
 * device); and the deletion of one, which makes it the host's retiring
 * device from then on. */
BOOLEAN WkNdisTrackDevice(PDEVICE_OBJECT device);
VOID WkNdisDeleteHostDevice(PDEVICE_OBJECT device);

#endif
