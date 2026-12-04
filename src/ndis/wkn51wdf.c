/* Windows 2000 loader stub bindings to the driver's installed WDF loader.
 * The WDK 7.1 lib/wdf/kmdf/i386/1.9/wdfldr.lib short import records give
 * the x86 stdcall sizes and undecorated PE names of all four exports.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn51.h"

#ifdef WK51_TEST
#define WK51_WDF_IMPORT
#define NTAPI WK51_API
#else
#define WK51_WDF_IMPORT __declspec(dllimport)
#endif

WK51_WDF_IMPORT NTSTATUS NTAPI WdfVersionBind(PDRIVER_OBJECT, PUNICODE_STRING, PVOID, PVOID *);
WK51_WDF_IMPORT NTSTATUS NTAPI WdfVersionUnbind(PUNICODE_STRING, PVOID, PVOID);
WK51_WDF_IMPORT NTSTATUS NTAPI WdfVersionBindClass(PVOID, PVOID, PVOID);
WK51_WDF_IMPORT NTSTATUS NTAPI WdfVersionUnbindClass(PVOID, PVOID, PVOID);

const WKPB_ENTRY Wk51SystemWdf[] = {
    { "WdfVersionBind", (PVOID)&WdfVersionBind },
    { "WdfVersionUnbind", (PVOID)&WdfVersionUnbind },
    { "WdfVersionBindClass", (PVOID)&WdfVersionBindClass },
    { "WdfVersionUnbindClass", (PVOID)&WdfVersionUnbindClass }
};
const unsigned long Wk51SystemWdfCount = sizeof(Wk51SystemWdf) / sizeof(Wk51SystemWdf[0]);
