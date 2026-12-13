/* Registry paths shared by HOSTCTL and its diagnostic collector.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HOSTCTL_REGISTRY_PATHS_H
#define WINWDM_HOSTCTL_REGISTRY_PATHS_H

#define HC_ARP "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
#define HC_DESKTOP_PRODUCT "WdmKit"
#define HC_DESKTOP_ARP HC_ARP HC_DESKTOP_PRODUCT
#define KMDF_OWN_KEY "Software\\WINWDM\\KmdfRegistration"
#define KMDF_MAPPING_RECORD "Version1"
#define KMDF_SERVICE_RECORD "Service"

#endif
