/* Shared read-only KMDF route reporting (records 0101 and 0145).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HOSTCTL_KMDF_REGISTRY_H
#define WINWDM_HOSTCTL_KMDF_REGISTRY_H
#include "../include/wkwdfroute.h"
#include "hostctl_registry_paths.h"

#define HC_KMDF_SERVICES "System\\CurrentControlSet\\Services\\"
#define HC_KMDF_MS_MAPPING "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1"

/* The legacy Win32 headers do not all define the WOW64 access flags. */
#define HC_KMDF_VIEW_32 0x0200
#define HC_KMDF_VIEW_64 0x0100

/* Reporting only. Never store this as a configured or boot route. */
enum { HC_KMDF_BUILT_IN = WK_WDF_OWN + 1 };

#include "../include/wkwdfroute_str.h"

static const char *kmdfRouteToken(int route)
{
    if (route == HC_KMDF_BUILT_IN) return "Microsoft KMDF built into Windows";
    if (route == WK_WDF_OWN) return "own";
    if (route == WK_WDF_MICROSOFT) return "microsoft";
    return route == WK_WDF_OFF ? "off" : "unavailable";
}

static LONG kmdfMicrosoftRegistration(DWORD view)
{
    HKEY key;
    char service[16];
    LONG error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, HC_KMDF_MS_MAPPING, 0, KEY_READ | view, &key);
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteString(key, "Service", service, sizeof(service), 0);
    RegCloseKey(key);
    if (error == ERROR_SUCCESS && stricmp(service, "Wdf01000")) return ERROR_INVALID_DATA;
    return error;
}

/* Probe only the metadata. A long or foreign-format Setup record still
 * prevents a claim that the registered library came with Windows. */
static LONG kmdfSetupRecord(void)
{
    HKEY key;
    DWORD bytes = 0;
    LONG error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, HC_DESKTOP_ARP, 0,
                              KEY_READ | HC_KMDF_VIEW_32, &key);
    if (error != ERROR_SUCCESS) return error;
    error = RegQueryValueExA(key, "KmdfVersion", NULL, NULL, NULL, &bytes);
    RegCloseKey(key);
    return error;
}

static LONG kmdfManualRecord(DWORD view)
{
    static const char *const names[] = {KMDF_MAPPING_RECORD, KMDF_SERVICE_RECORD};
    HKEY key;
    LONG error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, KMDF_OWN_KEY, 0, KEY_READ | view, &key);
    unsigned i;

    if (error != ERROR_SUCCESS) return error;
    for (i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        DWORD type, bytes = 0;
        error = RegQueryValueExA(key, names[i], NULL, &type, NULL, &bytes);
        if (error == ERROR_SUCCESS) {
            if (type == REG_BINARY && bytes) break;
            error = ERROR_FILE_NOT_FOUND;
        } else if (!kmdfRouteMissing(error)) break;
    }
    RegCloseKey(key);
    return error;
}

static LONG kmdfMicrosoftLegacy(DWORD view, int checkBuiltIn, int *route)
{
    HKEY key;
    LONG error = kmdfMicrosoftRegistration(view);
    if (error == ERROR_SUCCESS) {
        error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, HC_KMDF_SERVICES "Wdf01000", 0, KEY_READ | view, &key);
        if (error == ERROR_SUCCESS) RegCloseKey(key);
    }
    if (error == ERROR_SUCCESS) {
        *route = WK_WDF_MICROSOFT;
        /* An optional record read that fails leaves the confirmed route. */
        if (checkBuiltIn && kmdfRouteMissing(kmdfSetupRecord()) &&
            kmdfRouteMissing(kmdfManualRecord(HC_KMDF_VIEW_32)) &&
            kmdfRouteMissing(kmdfManualRecord(HC_KMDF_VIEW_64)))
            *route = HC_KMDF_BUILT_IN;
    } else if (kmdfRouteMissing(error) || error == ERROR_INVALID_DATA) {
        *route = WK_WDF_OFF;
        error = ERROR_SUCCESS;
    }
    return error;
}

#endif
