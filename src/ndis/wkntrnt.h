/* What both NT translators share beside wkntr.c (design record 0030,
 * sections 3.5 and 3.7): finding the host by \Device\WkNdis, a sleep at
 * PASSIVE_LEVEL, the instance's lock and the walk of an NDIS packet's
 * buffers. Each translator's own front (wkn3mini.c, wkn31mac.c) builds on
 * them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNTRNT_H
#define WINWDM_WKNTRNT_H

#include <ntddk.h>
#include "wkntrabi.h"
#include "wkntr.h"

#define WKT_PIECES 16U                   /* buffers of a packet given to the host as they are */

/* NT 3.1 has no NDIS spin lock exports. The Windows 2000 DDK's
 * ndis.h, NDIS_SPIN_LOCK and USE_KLOCKS macros, use a KSPIN_LOCK followed
 * by KIRQL, as WKN_SPIN_LOCK does on x86. Keep that layout for EthCreateFilter.
 * Use the original HAL entry points, not the DDK's later fastcall aliases
 * (kernel/nt_legacy.h; the NT 3.1 hal.exp catalog).
 */
#if defined(WKT_NT31)
#ifdef _MSC_VER
#undef KeAcquireSpinLock
#undef KeReleaseSpinLock
NTHALAPI VOID NTAPI KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL oldIrql);
NTHALAPI VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL oldIrql);
#endif
void WktNtAcquireLock(WKN_SPIN_LOCK *lock);
void WktNtReleaseLock(WKN_SPIN_LOCK *lock);
#else
#define WktNtAcquireLock NdisAcquireSpinLock
#define WktNtReleaseLock NdisReleaseSpinLock
#endif

/* One translator instance on NT: the shared part, its lock, the file
 * object of \Device\WkNdis it keeps referenced while it holds the host,
 * and the frame a packet of more buffers than WKT_PIECES is gathered in,
 * under a lock of its own. */
typedef struct {
    WKT Core;
    WKT_SYS Sys;
    WKN_SPIN_LOCK Lock;
    WKN_SPIN_LOCK GatherLock;
    PFILE_OBJECT HostFile;
    UCHAR Gather[WKT_ETH_FRAME_MAX];
} WKT_NT;

/* The WKT_SYS routines both translators fill alike. */
void WktNtLock(void *context);
void WktNtUnlock(void *context);
const WKN_HOST_INTERFACE *WktNtFindHost(void *context);
void WktNtReleaseHost(void *context);
void WktNtSleep(void *context, unsigned ms);

/* The instance's registry values (record 0030, section 3.8): AdapterNumber
 * when present, WaitSeconds (30 by default), and, for the miniport,
 * NdisVersion, the reserved keyword the system's NDIS answers with its own
 * version where it does (question 277). */
typedef struct {
    int HasNumber;
    unsigned Number;
    unsigned WaitSeconds;
    unsigned Major, Minor;
} WKT_SETTINGS;

void WktNtSettings(WKT_HANDLE wrapperContext, int askVersion, WKT_SETTINGS *settings);

/* A packet sent: its buffers as pieces for the host, those of a packet of
 * more than WKT_PIECES buffers gathered into the instance's frame first;
 * neither lock of the instance held. */
WKT_STATUS WktNtSendPacket(WKT_NT *n, WKN_PACKET *packet, void *binding);

/* A transfer into a packet from the frame being indicated. */
WKT_STATUS WktNtTransfer(WKT_NT *n, WKN_PACKET *packet, unsigned offset, unsigned bytes, unsigned *transferred);

/* Memory of the system's NDIS, nonpaged. */
PVOID WktNtAllocate(ULONG length);
void WktNtFree(PVOID p, ULONG length);

#endif
