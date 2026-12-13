/* Private resident PCI reader passed from WKW120.VXD to WKW120.SYS.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXP_PCI_READ_H
#define WINWDM_WDXP_PCI_READ_H

#include "wkw120vxd.h"

typedef unsigned long (WKW120_STDCALL *WK_XP_PCI_READ)(
    unsigned long bus, unsigned long slot, void *buffer,
    unsigned long offset, unsigned long length);

#endif
