/* Resident mechanism-1 access for WKW120.VXD (wkw120vxd.lnk).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKW120_VXD_PCI_H
#define WINWDM_WKW120_VXD_PCI_H

#include "wdxppciread.h"

#include "wkw120vxd_types.h"

#define TRUE 1
#define FALSE 0
#define WkPlatDisable WkCcSaveDisable
#define WkPlatRestore WkCcRestore
#define WkPlatPortWrite(port, width, value) WkCcOutDword(port, value)

static ULONG WkPlatPortRead(unsigned short port, ULONG width)
{
    if (width == 1) return WkCcInByte(port);
    if (width == 2) return WkCcInWord(port);
    return WkCcInDword(port);
}

#include "vxd_pci1.h"

static ULONG WKW120_STDCALL wkReadPci(ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length)
{
    if (!buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    return readHalSlot(bus, slot, buffer, offset, length);
}

#endif
