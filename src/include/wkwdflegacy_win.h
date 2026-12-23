/* The Win32 reader of the shared legacy KMDF predicate (wkwdflegacy.h) for
 * WKWDFX (design record 0101, amendment for NT 3.1 to 3.51, "The route
 * WKWDFX writes"). Include after <windows.h>.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFLEGACY_WIN_H
#define WINWDM_WKWDFLEGACY_WIN_H

#include "wkwdflegacy.h"

#define WK_WDF_LEGACY_MAPPING_A "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1"
#define WK_WDF_LEGACY_SERVICE_A "System\\CurrentControlSet\\Services\\Wdf01000"

static __inline int WkWdfLegacyStep(LONG *result, LONG error)
{
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return WK_WDF_LEGACY_NONE;
    *result = error;
    return WK_WDF_LEGACY_FAILED;
}

static __inline int WkWdfLegacyReadServiceA(void *context, void *text, unsigned *chars)
{
    HKEY key;
    DWORD type, bytes = WK_WDF_LEGACY_SERVICE_CHARS;
    LONG error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, WK_WDF_LEGACY_MAPPING_A, 0, KEY_READ, &key);

    if (error != ERROR_SUCCESS)
        return WkWdfLegacyStep((LONG *)context, error);
    error = RegQueryValueExA(key, "Service", NULL, &type, (BYTE *)text, &bytes);
    RegCloseKey(key);
    /* Longer than "wdf01000", or of another type: not Microsoft's. */
    if (error == ERROR_MORE_DATA || (error == ERROR_SUCCESS && (type != REG_SZ || !bytes ||
                                                               bytes > WK_WDF_LEGACY_SERVICE_CHARS)))
        return WK_WDF_LEGACY_NONE;
    if (error != ERROR_SUCCESS)
        return WkWdfLegacyStep((LONG *)context, error);
    *chars = (unsigned)bytes;
    return WK_WDF_LEGACY_FOUND;
}

static __inline int WkWdfLegacyServiceKeyA(void *context)
{
    HKEY key;
    LONG error = RegOpenKeyExA(HKEY_LOCAL_MACHINE, WK_WDF_LEGACY_SERVICE_A, 0, KEY_READ, &key);

    if (error != ERROR_SUCCESS)
        return WkWdfLegacyStep((LONG *)context, error);
    RegCloseKey(key);
    return WK_WDF_LEGACY_FOUND;
}

/* ERROR_SUCCESS with *route WK_WDF_MICROSOFT or WK_WDF_OFF, or the error of
 * the read that failed. */
static __inline LONG WkWdfLegacyRouteA(int *route)
{
    LONG error = ERROR_SUCCESS;
    WK_WDF_LEGACY_READER reader;

    reader.Context = &error;
    reader.Width = 1;
    reader.ReadService = WkWdfLegacyReadServiceA;
    reader.ServiceKey = WkWdfLegacyServiceKeyA;
    return WkWdfLegacyRoute(&reader, route) ? ERROR_SUCCESS : error;
}

#endif
