/*
 * rdckmdfguid.c - data for the WDK 7.1 compatibility declarations.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <initguid.h>

DEFINE_GUID(GUID_D3COLD_SUPPORT_INTERFACE, 0xb38290e5, 0x3cd0, 0x4f9d,
            0x99, 0x37, 0xf5, 0xfe, 0x2b, 0x44, 0xd4, 0x7a);

/* Placeholder identities. FxPkgFdo skips the DSF request in this port. */
const GUID GUID_WDF_DSF_INTERFACE = {0};
const USHORT WDM_DSF_INTERFACE_V1_0 = 0;
