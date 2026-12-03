/* Typed native DATA imports for the Windows 2000 adoption stubs.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKW120_TEST
#define DATA __declspec(dllimport)
#else
#define DATA
#endif

/* XP DDK ntddk.h:9290-9297,20354-20400 and wdm.h:113,1428-1440,7754.
 * HalDispatchTable is an object with the version ULONG at offset zero. */
extern DATA unsigned long HalDispatchTable[];
extern DATA unsigned char KdDebuggerEnabled;
extern DATA signed char KeNumberProcessors;
extern DATA void *MmHighestUserAddress;
extern DATA void *MmSystemRangeStart;
extern DATA unsigned long MmUserProbeAddress;
extern DATA unsigned char NlsMbOemCodePageTag;

void *Wk120NativeData(const char *name, int (*same)(const char *, const char *))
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
