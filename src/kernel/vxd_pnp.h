/* Stage 2 of the VMM backend (design record 0004, section 3.9): the pure
 * parts of the Plug and Play manager, kept apart from its CONFIGMG glue
 * (vxd_pnp.c) so that the build host can test them: resource lists from a
 * devnode's allocated configuration, a PCI function's ids, the parsing of
 * Windows 95's PCI device ids, and the conversions between NT's id lists
 * and Windows 95's registry forms.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_PNP_H
#define WINWDM_VXD_PNP_H
#include "vxd_host.h"
#include "vxd_vmm.h"

BOOLEAN WkPnpDevnodeHostedBy(WK_DEVNODE devnode, PDRIVER_OBJECT driver);
/* Callback passed to the Windows 95 NDIS host. */
void WkPnpQueryControllerIrqs(void *pdo, unsigned *connected);

#ifdef WK_HOST_TEST
BOOLEAN WkPnpTestStartWaitContextAvailable(VOID);
ULONG WkPnpTestDeviceState(PDEVICE_OBJECT pdo);
LONG WkPnpTestBusy(PDEVICE_OBJECT pdo);
ULONG WkPnpTestHeldIrps(VOID);
VOID WkPnpTestBeginShutdown(VOID);
VOID WkPnpTestOweRemoval(PDEVICE_OBJECT pdo, BOOLEAN serve);
#endif

/* A CM_RESOURCE_LIST for config on bus, raw or translated; the bytes it
 * needs (0 when config holds no resource, NT's "no resources"). Written
 * only when bytes is large enough. */
VOID WkPnpTranslateInterrupt(const WK_CMCONFIG *config, ULONG index, BOOLEAN translated,
    PCM_PARTIAL_RESOURCE_DESCRIPTOR result);
ULONG WkPnpBuildResources(const WK_CMCONFIG *config, ULONG bus, BOOLEAN translated,
    PCM_RESOURCE_LIST list, ULONG bytes);

/* The fixed IO_RESOURCE_REQUIREMENTS_LIST of config; bytes needed. */
ULONG WkPnpBuildRequirements(const WK_CMCONFIG *config, ULONG bus, ULONG slot,
    PIO_RESOURCE_REQUIREMENTS_LIST list, ULONG bytes);

/* Bus, device and function from a Windows 95 PCI device id, as
 * PCI\VEN_8086&DEV_7020\BUS_00&DEV_01&FUNC_02 (hexadecimal fields). */
BOOLEAN WkPnpParsePciInstance(const char *id, PULONG bus, PULONG device, PULONG function);

/* The hardware (hardware TRUE) or compatible ids of a PCI function from its
 * first 64 bytes of configuration space, as NT's PCI driver forms them, as
 * a REG_MULTI_SZ; the characters it needs, the final NUL included. */
ULONG WkPnpPciIds(const UCHAR *config, BOOLEAN hardware, PWSTR buffer, ULONG chars);

/* NT's device id with its instance id as a Windows 95 devnode id,
 * DEVICE\INSTANCE, upper case, characters CONFIGMG does not take as '_';
 * FALSE when it does not fit. */
BOOLEAN WkPnpDevnodeId(PCWSTR deviceId, PCWSTR instanceId, PSTR out, ULONG bytes);

/* The 32-bit FNV-1a hash of a devnode id, its letters taken upper case, as
 * WDMHOST.SYS's WhKeyHash takes a key's (src/host/htree.c). */
ULONG WkPnpIdHash(const char *text);

/* A hosted child's devnode id. A child whose instance id is unique only
 * among its siblings (its capabilities' UniqueID FALSE, or no answer to
 * IRP_MN_QUERY_CAPABILITIES) is named with parentId, its parent's devnode
 * id: the instance id is qualified as HHHHHHHH&INSTANCE, HHHHHHHH the
 * parent's WkPnpIdHash in hexadecimal, as Windows 2000 qualifies such an
 * id with its parent and WDMHOST.SYS folds the parent's key into the
 * child's (src/host/hbus.c, childKey); so the root hubs of two controllers
 * of one driver, each answering instance id 0, are two devnodes. parentId
 * NULL: the id of WkPnpDevnodeId, for a child whose instance id is unique
 * on the machine. FALSE when it does not fit. */
BOOLEAN WkPnpChildDevnodeId(PCWSTR deviceId, PCWSTR instanceId, const char *parentId, PSTR out, ULONG bytes);

/* The value WINWDM.386 writes into the software key of a WKNDIS\ADAPTER
 * node, WkNdisAddress, for WKNDIS95.SYS to read by NdisReadConfiguration
 * (design record 0030, section 3.8; question 520): TRUE, and out the
 * instance id's twelve hexadecimal digits in upper case, when deviceId is
 * WKNDIS\ADAPTER (in either case) and instanceId is the adapter's address
 * as src/ndis/wkndisnode.c gives it; FALSE for any other child. */
BOOLEAN WkPnpNdisNodeAddress(PCWSTR deviceId, PCWSTR instanceId, PSTR out, ULONG bytes);

/* A REG_MULTI_SZ as Windows 95's comma-separated HardwareID value. */
BOOLEAN WkPnpMultiToComma(PCWSTR multi, PSTR out, ULONG bytes);

/* Characters of a REG_MULTI_SZ, its final NUL included. */
ULONG WkPnpMultiLength(PCWSTR multi);

#endif
