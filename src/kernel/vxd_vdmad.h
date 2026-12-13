/* ISA DMA channel policy over the Windows 95 DDK VDMAD services.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_VDMAD_H
#define WINWDM_VXD_VDMAD_H
#include "vxd_host.h"

typedef struct {
    ULONG Handle, Channel, Boundary, Width, Mode;
    BOOLEAN IgnoreCount, AutoInitialize;
} WK_SLAVE_DMA;

BOOLEAN WkSlaveDmaOpen(WK_SLAVE_DMA *dma, PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description);
ULONG WkSlaveDmaDetach(WK_SLAVE_DMA *dma);
ULONG WkSlaveDmaClip(const WK_SLAVE_DMA *dma, ULONG address, ULONG length);
VOID WkSlaveDmaStart(const WK_SLAVE_DMA *dma, PVOID linear, ULONG address, ULONG length, BOOLEAN write);
ULONG WkSlaveDmaStop(const WK_SLAVE_DMA *dma);
ULONG WkSlaveDmaCount(const WK_SLAVE_DMA *dma);

ULONG WkPlatDmaClaim(PDEVICE_OBJECT pdo, ULONG channel);
VOID WkPlatDmaRelease(ULONG handle);
VOID WkPlatDmaDiscardClaim(ULONG handle);
VOID WkPlatDmaProgram(ULONG handle, PVOID linear, ULONG physical, ULONG bytes, ULONG mode);
ULONG WkPlatDmaMaskAndCount(ULONG handle);
ULONG WkPlatDmaCount(ULONG handle);

#endif
