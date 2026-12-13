/* KMDF imports shared by the native WDM adoption stubs.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFMOD_H
#define WINWDM_WKWDFMOD_H

#ifdef WK_WDF_NATIVE_ROUTE
#include "../kmdf/wkwdfclient.h"
#endif

typedef struct {
    int IsKmdf;
    int IsLoader;
#ifdef WK_WDF_NATIVE_ROUTE
    int Pair;
    BOOLEAN MicrosoftLibrary;
#ifndef _WIN64
    BOOLEAN MicrosoftNative;
#endif
    NTSTATUS RouteStatus;
    WK_WDFH_V1 Owner;
    NTSTATUS ExportStatus;    /* Result of the current WdfLdr import lookup. */
#endif
} WK_WDF_BIND;

typedef struct WK_WDF_LOADER WK_WDF_LOADER;
typedef PVOID (NTAPI *WK_WDF_SYSTEM_LOOKUP)(PUNICODE_STRING name);
typedef PVOID (*WK_WDF_FALLBACK)(const char *name);

typedef struct { const UCHAR *Base; ULONG Size; } WK_WDF_MODULE_IMAGE;

/* Used by the owner with its already identified native mappings. */
PVOID WkWdfOwnerNativeExport(const WK_WDF_MODULE_IMAGE *kernel, const WK_WDF_MODULE_IMAGE *hal,
                            int fromHal, const char *name);

PVOID WkWdfSystemModule(const char *module, PULONG bytes);
PVOID WkWdfImageExport(const UCHAR *image, SIZE_T imageSize, const char *name);
PVOID WkWdfImageExportHeaders(const UCHAR *image, const UCHAR *headers, SIZE_T headerSize,
                             SIZE_T imageSize, const char *name);
void WkWdfPrepare(void *context, const unsigned char *image, unsigned long imageSize);
PVOID WkWdfResolve(PVOID context, const char *module, const char *name, unsigned ordinal);
PVOID WkWdfModuleResolve(PVOID context, const char *module, const char *name, unsigned ordinal);
NTSTATUS WkWdfInitialize(PDRIVER_OBJECT driver, PUNICODE_STRING path, const UCHAR *image,
                        ULONG imageSize, WK_WDF_LOADER **loader);
/* WkWdfInitialize for an image whose headers are not at its base: an image in a carrier, whose
 * headers are the carrier's (design record 0127, section 4.1); headers holds a copy of the image's. */
NTSTATUS WkWdfInitializeHeaders(PDRIVER_OBJECT driver, PUNICODE_STRING path, const UCHAR *image,
                               const UCHAR *headers, ULONG headerSize, ULONG imageSize,
                               WK_WDF_LOADER **loader);
void WkWdfPublish(PDRIVER_OBJECT driver, WK_WDF_LOADER *loader);
void WkWdfAbort(WK_WDF_LOADER *loader);
PVOID WkWdfRoutineAddress(PUNICODE_STRING name, WK_WDF_SYSTEM_LOOKUP system,
                          WK_WDF_FALLBACK fallback);
ULONG __cdecl WkWdfDbgPrintEx(ULONG component, ULONG level, const char *format, ...);
#endif
