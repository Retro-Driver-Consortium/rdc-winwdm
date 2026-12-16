/* The two test images of the probe of design record 0039, step 0
 * (qa/pldrprobe.c), loaded by it with _PELDR_LoadModule on Windows 98 first
 * edition, 98 Second Edition and Millennium Edition; never shipped.
 *
 *   WKPRBSYS.SYS (WK_PRB_SYS)  one name of each VxD that registers names
 *       under ntoskrnl.exe or hal.dll on all three systems (rdc-usb-windows'
 *       docs/gap-analysis/wdm9x.csv): NTKERN.VXD IofCallDriver and, under
 *       hal.dll, KfAcquireSpinLock; the VMM KeInitializeDpc and, under
 *       hal.dll, KeGetCurrentIrql; VTD KeQuerySystemTime and, under hal.dll,
 *       KeQueryPerformanceCounter; VWIN32 KeCancelTimer; VMCPD
 *       KeSaveFloatingPointState; VXDLDR MmPageEntireDriver. Its entry writes
 *       the address each import was bound to; none is called.
 *   WKPRBIMP.SYS (WK_PRB_IMP)  the probe's test names: ntoskrnl.exe
 *       WkProbeName, hal.dll KeFlushWriteBuffer (which the three systems
 *       register under ntoskrnl.exe only) and sample.sys WkProbeSampleName, each
 *       a routine of the probe's returning a magic value, which the entry
 *       calls; and ntoskrnl.exe IofCallDriver and hal.dll
 *       KeQueryPerformanceCounter, whose bound addresses show which table a
 *       duplicate name is taken from. None of the system's routines is called.
 *
 * The entry is the image's DriverEntry by name only: the probe calls it
 * through _PELDR_GetEntryPoint with an output array and a key, and it writes
 * nothing unless the key is the probe's, in case the loader calls it.
 * The imports are declared without the DDK's types, as cdecl names with no
 * decoration (the import libraries of build_msvc.py's import_lib); only
 * WKPRBIMP's own test names are called.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef unsigned long ULONG;

#define WK_PRB_KEY 0x5750524FUL

#define IMPORT(name) __declspec(dllimport) ULONG __cdecl name(void)

#ifdef WK_PRB_SYS
IMPORT(IofCallDriver);
IMPORT(KeInitializeDpc);
IMPORT(KeQuerySystemTime);
IMPORT(KeCancelTimer);
IMPORT(KeSaveFloatingPointState);
IMPORT(MmPageEntireDriver);
IMPORT(KfAcquireSpinLock);
IMPORT(KeGetCurrentIrql);
IMPORT(KeQueryPerformanceCounter);

long __stdcall DriverEntry(ULONG *out, ULONG key)
{
    if (key == WK_PRB_KEY) {
        out[0] = (ULONG)IofCallDriver;
        out[1] = (ULONG)KeInitializeDpc;
        out[2] = (ULONG)KeQuerySystemTime;
        out[3] = (ULONG)KeCancelTimer;
        out[4] = (ULONG)KeSaveFloatingPointState;
        out[5] = (ULONG)MmPageEntireDriver;
        out[6] = (ULONG)KfAcquireSpinLock;
        out[7] = (ULONG)KeGetCurrentIrql;
        out[8] = (ULONG)KeQueryPerformanceCounter;
    }
    return 0;
}
#endif

#ifdef WK_PRB_IMP
IMPORT(WkProbeName);
IMPORT(KeFlushWriteBuffer);
IMPORT(WkProbeSampleName);
IMPORT(IofCallDriver);
IMPORT(KeQueryPerformanceCounter);

long __stdcall DriverEntry(ULONG *out, ULONG key)
{
    if (key == WK_PRB_KEY) {
        out[0] = (ULONG)WkProbeName;
        out[1] = (ULONG)KeFlushWriteBuffer;
        out[2] = (ULONG)WkProbeSampleName;
        out[3] = (ULONG)IofCallDriver;
        out[4] = (ULONG)KeQueryPerformanceCounter;
        out[5] = WkProbeName();
        out[6] = KeFlushWriteBuffer();
        out[7] = WkProbeSampleName();
    }
    return 0;
}
#endif
