/* Win32 registry reads for the KMDF route (design records 0086 and 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFROUTE_REG_H
#define WINWDM_WKWDFROUTE_REG_H

#include "wkwdfroute.h"

#define HC_KMDF_MS_MAPPING "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1"

/* WDMHOST's own decision on NT 3.1 to 4.0: the REG_SZ State of the volatile
 * key Host under the route root: "own", "microsoft", "off", "refused
 * processors", "refused region", "refused 0x<status>" or "failed 0x<status>"
 * (record 0101, amendment for NT 3.1 to 3.51,
 * "Capture and the host's decision"). */
#define WK_WDF_HOST_KEY_A WK_WDF_ROOT_A "\\Host"
#define WK_WDF_HOST_STATE_A "State"
#define WK_WDF_HOST_STATE_CHARS 20

#include "wkwdfroute_str.h"

static LONG kmdfRouteRead(HKEY key, const char *name, int allowOff, int *route)
{
    char text[10];
    LONG error = kmdfRouteString(key, name, text, sizeof(text), 0);
    if (error != ERROR_SUCCESS) return error;
    *route = WkWdfRouteParse(text, (unsigned)strlen(text) + 1, 1, allowOff);
    return *route ? ERROR_SUCCESS : ERROR_INVALID_DATA;
}

static LONG kmdfRouteMsRegistration(void)
{
    HKEY key;
    char service[16];
    LONG error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, HC_KMDF_MS_MAPPING, 0, KEY_READ, &key);
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteString(key, "Service", service, sizeof(service), 0);
    RegCloseKey(key);
    if (error == ERROR_SUCCESS && !WkWdfRouteEqual(service, (unsigned)strlen(service) + 1, 1, "wdf01000")) return ERROR_INVALID_DATA;
    return error;
}

static LONG kmdfRouteMsLegacy(int *route)
{
    HKEY key;
    LONG error = kmdfRouteMsRegistration();
    if (error == ERROR_SUCCESS) {
        error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\Wdf01000", 0, KEY_READ, &key);
        if (error == ERROR_SUCCESS) RegCloseKey(key);
    }
    if (error == ERROR_SUCCESS) {
        *route = WK_WDF_MICROSOFT;
    } else if (kmdfRouteMissing(error) || error == ERROR_INVALID_DATA) {
        *route = WK_WDF_OFF;
        error = ERROR_SUCCESS;
    }
    return error;
}

/* Both the selected route and a pending Microsoft switch need 6.00. */
static LONG kmdfReadConfiguredRoute(int *route)
{
    HKEY root;
    LONG error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, WK_WDF_ROOT_A, 0, KEY_READ, &root);
    if (kmdfRouteMissing(error)) return kmdfRouteMsLegacy(route);
    if (error != ERROR_SUCCESS) return error;
    /* A pending own switch keeps the floor while Route is microsoft.
     * Promotion writes Route before deleting PendingRoute. */
    error = kmdfRouteRead(root, "PendingRoute", 0, route);
    if (kmdfRouteMissing(error) || (error == ERROR_SUCCESS && *route != WK_WDF_MICROSOFT)) {
        error = kmdfRouteRead(root, "Route", 0, route);
        if (kmdfRouteMissing(error)) error = kmdfRouteMsLegacy(route);
    }
    RegCloseKey(root);
    return error;
}

#endif
