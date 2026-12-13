/* WDMHOST controls shared by the driver and HOSTCTL.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HCONTROL_H
#define WINWDM_HCONTROL_H

#define WH_IOCTL_REMOVE  0x0022A414UL
#define WH_IOCTL_RESTART 0x0022A418UL
#define WH_IOCTL_RESCAN  0x0022A41CUL
#define WH_IOCTL_EVENTS  0x00226440UL
#define WH_IOCTL_EVENTS_LEVEL 0x0022A444UL
#define WH_IOCTL_KMDF_REGISTRY 0x0022A43CUL
#define WH_KMDF_REGISTRY_RELEASE 0UL
#define WH_KMDF_REGISTRY_ACQUIRE 1UL

#endif
