/* Native data cells and USBD imports of the XP-to-Vista adoption stub.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/pebind.h"

/* Keep the data declarations separate from the kit's pointer macros.
 * See wkw120stubdata.c and WDK 7.1 ntddk.h for the native data cells. */
extern __declspec(dllimport) unsigned long HalDispatchTable[];
extern __declspec(dllimport) unsigned char KdDebuggerEnabled;
extern __declspec(dllimport) signed char KeNumberProcessors;
extern __declspec(dllimport) void *MmHighestUserAddress;
extern __declspec(dllimport) void *MmSystemRangeStart;
#ifdef WK_PE64
extern __declspec(dllimport) unsigned __int64 MmUserProbeAddress;
#else
extern __declspec(dllimport) unsigned long MmUserProbeAddress;
#endif
extern __declspec(dllimport) unsigned char NlsMbOemCodePageTag;

void *Wk600NativeData(const char *name, int (*same)(const char *, const char *))
{
    if (same(name, "HalDispatchTable")) return HalDispatchTable;
    if (same(name, "KdDebuggerEnabled")) return &KdDebuggerEnabled;
    if (same(name, "KeNumberProcessors")) return &KeNumberProcessors;
    if (same(name, "MmHighestUserAddress")) return &MmHighestUserAddress;
    if (same(name, "MmSystemRangeStart")) return &MmSystemRangeStart;
    if (same(name, "MmUserProbeAddress")) return &MmUserProbeAddress;
    if (same(name, "NlsMbOemCodePageTag")) return &NlsMbOemCodePageTag;
    return 0;
}

#ifdef WKS600_USBD
/* Common named imports of WDK 7.1 usbd.lib for wxp/i386, wnet/i386,
 * wnet/amd64, wlh/i386 and wlh/amd64 (scripts/kitlib-names.py).
 * Generate declarations and rows from the same list. The x86 argument
 * sizes select the import-library symbols as in mkw120stub.py. The table
 * takes addresses only. The adopted image supplies its own call ABI. */
#define WK600_USBD_NAMES(X) \
    X(USBD_CalculateUsbBandwidth, 12) \
    X(USBD_CreateConfigurationRequest, 8) \
    X(USBD_CreateConfigurationRequestEx, 8) \
    X(USBD_GetInterfaceLength, 8) \
    X(USBD_GetPdoRegistryParameter, 20) \
    X(USBD_GetUSBDIVersion, 4) \
    X(USBD_ParseConfigurationDescriptor, 12) \
    X(USBD_ParseConfigurationDescriptorEx, 28) \
    X(USBD_ParseDescriptors, 16) \
    X(USBD_QueryBusTime, 8) \
    X(USBD_RegisterHcFilter, 8)

#ifdef WK_PE64
#define WK600_USBD_DECLARE(name, bytes) __declspec(dllimport) void name(void);
#else
#define WK600_USBD_DECLARE(name, bytes) \
    typedef struct { unsigned char Bytes[bytes]; } WK600_ARGS_##name; \
    __declspec(dllimport) void __stdcall name(WK600_ARGS_##name);
#endif
WK600_USBD_NAMES(WK600_USBD_DECLARE)
#undef WK600_USBD_DECLARE

#define WK600_USBD_ROW(name, bytes) { #name, (void *)&name },
const WKPB_ENTRY Wk600SystemUsbd[] = {
    WK600_USBD_NAMES(WK600_USBD_ROW)
};
#undef WK600_USBD_ROW
#undef WK600_USBD_NAMES

const unsigned long Wk600SystemUsbdCount = sizeof(Wk600SystemUsbd) / sizeof(Wk600SystemUsbd[0]);
#endif
