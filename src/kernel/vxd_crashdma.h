/* Resident map-register storage for normal DMA and hosted bug checks.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_CRASHDMA_H
#define WINWDM_VXD_CRASHDMA_H
#include "vxd_host.h"

#define WK_DMA_PAGE 4096UL
#define WK_DMA_RESERVE 32

VOID WkDmaReserveStart(VOID);
VOID WkDmaReserveStop(VOID);
VOID WkDmaCrashEnter(VOID);
VOID WkDmaBeginCrash(VOID);
BOOLEAN WkDmaCrashReady(VOID);
BOOLEAN WkDmaCrashed(VOID);
PVOID WkDmaReserveRun(ULONG count, ULONG boundary, PULONG physical);
VOID WkDmaReturnRun(PVOID page, ULONG count);
VOID WkDmaSetPageActive(PVOID page, BOOLEAN active);
VOID WkDmaReturnPage(PVOID page);
BOOLEAN WkDmaFindCrashRun(ULONG busy, ULONG active, ULONG count, PULONG start);
PVOID WkDmaCrashReserve(PVOID owner, ULONG count, PULONG physical);
PVOID NTAPI WkHalAllocateCrashDumpRegisters(PVOID adapter, PULONG count);

#endif
