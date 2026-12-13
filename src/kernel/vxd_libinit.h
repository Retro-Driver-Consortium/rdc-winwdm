/* Windows 95's optional library configuration (records 0006 and 0084).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_LIBINIT_H
#define WINWDM_VXD_LIBINIT_H

#include "vxd_plat31.h"
#include "vxd_modlib.h"
#include "wkwdfx_ledger.h"
#include "vxd_kmdf.h"

static __inline int WkLibKmdfBootRegistered(void)
{
    char service[sizeof("Wdf01000")];
    ULONG pending, bytes = sizeof(pending), type = 0;
    WK_HKEY key;
    LONG error;

    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WKWDFX_PENDING_KEY, &key);
    if (error == WK_ERROR_SUCCESS) {
        error = WkPlatRegQueryValue(key, WKWDFX_PENDING_NAME, &type, &pending, &bytes);
        WkPlatRegCloseKey(key);
    }
    if (error != WK_ERROR_FILE_NOT_FOUND) {
        WkPlatDebug("WINWDM loader: KMDF off: KmdfPending present or unreadable; run WKWDFX to recover\r\n");
        return 0;
    }
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE,
        "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1", &key);
    if (error != WK_ERROR_SUCCESS) return 0;
    bytes = sizeof(service);
    type = 0;
    error = WkPlatRegQueryValue(key, "Service", &type, service, &bytes);
    WkPlatRegCloseKey(key);
    return error == WK_ERROR_SUCCESS && type == 1 && bytes == sizeof(service) &&
        !service[bytes - 1] && WkLibSameName(service, "Wdf01000");
}

/* The route of the KMDF pair on Windows 95 (record 0123; record 0101,
 * section 9, question 787: one route per system, read once at the VxD's
 * start, kept for the boot). The kit's key holds Setup's route value and,
 * for the own route, the active build and that build's metadata:
 *   Control\WkWdf               Route (REG_SZ: own | microsoft)
 *                               ActiveBuild (REG_SZ: the build's name)
 *   Control\WkWdf\Builds\<b>    WdfLdrSize, Wdf01000Size (REG_DWORD)
 *                               WdfLdrSha256, Wdf01000Sha256 (REG_BINARY, 32)
 * The images are <WINWDM's folder>\KMDF\<b>\WDFLDR.SYS and WDF01000.SYS.
 * No Route value is the route as it was before the value existed: Microsoft's
 * pair when its registration is there. A route value that cannot be served
 * turns KMDF off for the boot; it never falls back to the other pair. */
static __inline void WkLibKmdfLog(const char *what, const char *value)
{
    WkPlatDebug("WINWDM loader: KMDF ");
    WkPlatDebug(what);
    if (value) WkPlatDebug(value);
    WkPlatDebug("\r\n");
}

/* A REG_SZ value of at most capacity - 1 characters, ended in its data. */
static __inline LONG WkLibRegString(WK_HKEY key, const char *name, char *out, ULONG capacity)
{
    ULONG type = 0, bytes = capacity, i;
    LONG error = WkPlatRegQueryValue(key, name, &type, out, &bytes);
    if (error != WK_ERROR_SUCCESS) return error;
    if (type != 1 || bytes < 2 || bytes > capacity || out[bytes - 1]) return WK_ERROR_MORE_DATA;
    for (i = 0; out[i]; ++i) ;
    return i == bytes - 1 ? WK_ERROR_SUCCESS : WK_ERROR_MORE_DATA;
}

static __inline int WkLibRegExact(WK_HKEY key, const char *name, ULONG wanted, void *out, ULONG length)
{
    ULONG type = 0, bytes = length;
    return WkPlatRegQueryValue(key, name, &type, out, &bytes) == WK_ERROR_SUCCESS &&
        type == wanted && bytes == length;
}

/* The active build's metadata, every value present and well formed. */
static __inline int WkLibKmdfReadBuild(WK_KMDF_OWN *own)
{
    static const char *const sizes[WK_KMDF_OWN_IMAGES] = { WK_KMDF_LDR_SIZE, WK_KMDF_LIB_SIZE };
    static const char *const sums[WK_KMDF_OWN_IMAGES] = { WK_KMDF_LDR_SHA256, WK_KMDF_LIB_SHA256 };
    char path[sizeof(WK_KMDF_KIT_KEY "\\Builds\\") + WK_KMDF_BUILD_CHARS];
    unsigned long n = 0, i;
    WK_HKEY key;
    int ok = 1;
    WkLibCopy(path, sizeof(path), &n, WK_KMDF_KIT_KEY "\\Builds\\");
    WkLibCopy(path, sizeof(path), &n, own->Build);
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS) {
        WkLibKmdfLog("off: no metadata for the active build ", own->Build);
        own->Build[0] = 0;
        for (i = 0; i < WK_KMDF_OWN_IMAGES; ++i) own->Size[i] = 0;
        return 0;
    }
    for (i = 0; i < WK_KMDF_OWN_IMAGES && ok; ++i) {
        ULONG size = 0;
        ok = WkLibRegExact(key, sizes[i], 4, &size, sizeof(size)) && size && size <= WK_LIB_FILE_LIMIT &&
            WkLibRegExact(key, sums[i], 3, own->Sha256[i], sizeof(own->Sha256[i]));
        own->Size[i] = size;
    }
    WkPlatRegCloseKey(key);
    if (!ok) {
        WkLibKmdfLog("off: the active build's metadata is missing or malformed: ", own->Build);
        /* Nothing of a record read in part is left to look like a build. */
        own->Build[0] = 0;
        for (i = 0; i < WK_KMDF_OWN_IMAGES; ++i) own->Size[i] = 0;
    }
    return ok;
}

/* Read once at the VxD's start (WkVxdKmdfStart). */
static __inline int WkLibKmdfRoute(WK_KMDF_OWN *own)
{
    char route[sizeof("microsoft") + 1];
    WK_HKEY key;
    LONG error;
    own->Build[0] = 0;
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_KMDF_KIT_KEY, &key);
    if (error == WK_ERROR_FILE_NOT_FOUND || error == WK_ERROR_PATH_NOT_FOUND)
        return WkLibKmdfBootRegistered() ? WK_KMDF_ROUTE_MICROSOFT : WK_KMDF_ROUTE_OFF;
    if (error != WK_ERROR_SUCCESS) {
        WkLibKmdfLog("off: the kit's key cannot be read", 0);
        return WK_KMDF_ROUTE_OFF;
    }
    error = WkLibRegString(key, "Route", route, sizeof(route));
    if (error == WK_ERROR_FILE_NOT_FOUND || (error == WK_ERROR_SUCCESS && WkLibSameName(route, "microsoft"))) {
        WkPlatRegCloseKey(key);
        return WkLibKmdfBootRegistered() ? WK_KMDF_ROUTE_MICROSOFT : WK_KMDF_ROUTE_OFF;
    }
    if (error != WK_ERROR_SUCCESS || !WkLibSameName(route, "own")) {
        WkPlatRegCloseKey(key);
        WkLibKmdfLog("off: Route is not own or microsoft", 0);
        return WK_KMDF_ROUTE_OFF;
    }
    error = WkLibRegString(key, "ActiveBuild", own->Build, sizeof(own->Build));
    WkPlatRegCloseKey(key);
    if (error != WK_ERROR_SUCCESS || !WkLibKmdfBuildName(own->Build)) {
        own->Build[0] = 0;
        WkLibKmdfLog("off: the own route has no valid ActiveBuild", 0);
        return WK_KMDF_ROUTE_OFF;
    }
    return WkLibKmdfReadBuild(own) ? WK_KMDF_ROUTE_OWN : WK_KMDF_ROUTE_OFF;
}

typedef NTSTATUS (NTAPI *DLL_INITIALIZE)(PUNICODE_STRING);
typedef void *(*WK_LIB_EXPORT_LOOKUP)(const unsigned char *, unsigned long,
    const char *, unsigned, int, int *);

static __inline NTSTATUS WkLibInitialize(const WK_LIBRARY *library, DLL_INITIALIZE initialize,
    PUNICODE_STRING path, WK_LIB_EXPORT_LOOKUP lookup)
{
    typedef VOID (NTAPI *SET_BOOT_LEVELS)(ULONG, ULONG);
    BOOLEAN ndis6;
    int forwarded;
    ULONG cap, ignore;
    NTSTATUS status = STATUS_SUCCESS;
    SET_BOOT_LEVELS setLevels;

    if (WkPlatKind() != WK_PLATFORM_95) return initialize(path);
    ndis6 = (BOOLEAN)WkLibSameName(library->Name, "wkndis6.sys");
    if (!ndis6 && !WkLibSameName(library->Name, "wkndis.sys")) return initialize(path);
    /* Hosted registry access can fail before the native worker starts. */
    if (ndis6 && WkPlat95BootNdis6Disabled()) return STATUS_INVALID_DEVICE_REQUEST;
    setLevels = (SET_BOOT_LEVELS)
        lookup(library->Base, library->Size, "WkNdisSetBootLevels", 0, 0, &forwarded);
    if (!setLevels) return initialize(path);

    /* WKNDIS consumes the levels during initialization. WKNDIS6 may read
     * them there, so apply the native snapshot after initialization. */
    if (ndis6) {
        status = initialize(path);
        if (!NT_SUCCESS(status)) return status;
    }
    WkPlat95BootNdisLevels(&cap, &ignore);
    setLevels(cap, ignore);
    return ndis6 ? status : initialize(path);
}

#endif
