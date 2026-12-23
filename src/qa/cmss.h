/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define CMSS_STOP  0x83372800UL
#define CMSS_START 0x83372804UL
#define CMSS_STATUS 0x83372808UL
/* Record 0178: the same phases on the HD Audio function itself,
 * PCI\VEN_8086&DEV_2668 at QEMU address 00:05.0. */
#define CMSS_HDA_STOP 0x8337280cUL
#define CMSS_HDA_START 0x83372810UL
#define CMSS_HDA_STATUS 0x83372814UL
