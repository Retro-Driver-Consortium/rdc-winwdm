/* ISA channel modes and address limits (Windows 95 DDK VDMAD.INC).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_vdmad.h"

BOOLEAN WkSlaveDmaOpen(WK_SLAVE_DMA *dma, PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description)
{
    ULONG channel = description->DmaChannel;
    BOOLEAN word = channel > 4;
    INTERFACE_TYPE interfaceType = description->InterfaceType;
    if (pdo && (interfaceType == PNPBus || interfaceType == InterfaceTypeUndefined))
        interfaceType = (INTERFACE_TYPE)WkPnpDmaBusType(pdo);
    /* XP SP3 PC HAL HalGetAdapter (RVA c52a): the non-EISA
     * controller path (c923) ignores DmaSpeed and checks width against
     * the 8237 controller selected by the channel. Channel 4 cascades. */
    if (description->Master || (interfaceType != Isa && interfaceType != Internal &&
        interfaceType != Eisa) || channel == 4 || channel > 7 ||
        description->DmaWidth != (word ? Width16Bits : Width8Bits))
        return FALSE;
    dma->Handle = WkPlatDmaClaim(pdo, channel);
    if (!dma->Handle) return FALSE;
    dma->Channel = channel;
    dma->Width = word ? 2 : 1;
    dma->Boundary = word ? 0x20000UL : 0x10000UL;
    dma->Mode = (description->DemandMode ? 0 : 0x40) | (word ? 0x4000 : 0);
    dma->IgnoreCount = description->IgnoreCount;
    dma->AutoInitialize = description->AutoInitialize;
    if (dma->AutoInitialize) dma->Mode |= 0x10;
    return TRUE;
}

/* Stop DMA before releasing the mask. Unvirtualization runs afterward. */
ULONG WkSlaveDmaDetach(WK_SLAVE_DMA *dma)
{
    ULONG handle = dma->Handle;
    if (handle) WkPlatDmaMaskAndCount(handle);
    dma->Handle = 0;
    return handle;
}

ULONG WkSlaveDmaClip(const WK_SLAVE_DMA *dma, ULONG address, ULONG length)
{
    ULONG remaining = dma->Boundary - (address & (dma->Boundary - 1));
    if (address & (dma->Width - 1)) return 0;
    if (length > remaining) length = remaining;
    return length & ~(dma->Width - 1);
}

VOID WkSlaveDmaStart(const WK_SLAVE_DMA *dma, PVOID linear, ULONG address, ULONG length, BOOLEAN write)
{
    /* 8237 names its direction from the point of view of memory. */
    WkPlatDmaProgram(dma->Handle, linear, address, length, dma->Mode | (write ? 0x08 : 0x04));
}

/* XP SP3 PC HAL, HalReadDmaCounter RVA 0x3a1d: the 16-bit count
 * wraps after adding one, before conversion from words to bytes. */
ULONG WkSlaveDmaStop(const WK_SLAVE_DMA *dma)
{
    ULONG remaining = WkPlatDmaMaskAndCount(dma->Handle);
    return dma->IgnoreCount ? 0 : ((remaining + 1) & 0xffffUL) * dma->Width;
}

ULONG WkSlaveDmaCount(const WK_SLAVE_DMA *dma)
{
    return ((WkPlatDmaCount(dma->Handle) + 1) & 0xffffUL) * dma->Width;
}
