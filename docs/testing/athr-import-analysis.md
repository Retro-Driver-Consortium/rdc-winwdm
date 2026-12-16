# The Windows 7 Atheros AR9220 driver's kernel imports against each route

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0122, section 5.5, on what, and what was seen. The subject is the vendor's `athr.sys` (x86, 9.2.0.458, SHA-256 `1e549ef760b9d5a1245e76ca936f96472973e1c306bc83abf28fe104e4be7370`) with its `netathr.inf` (the mini-PCI AR9220, `PCI\VEN_168C&DEV_0029&SUBSYS_2091168C`); both are the vendor's files and are not tracked. There is no AR9220 model in QEMU and no AR9220 card was used: nothing below is a reading of the adapter.

## 1. The converter's import analysis

RDC INF Converter's core was built for the host and run on the package, one run per target, each with `/device:PCI\VEN_168C&DEV_0029&SUBSYS_2091168C`. The package's `Include = machine.inf` and `Needs = PciASPMOptIn` lines were taken out of a copy first, as the interim workaround of issue 0028 says (the converter fix of that issue makes the edit unnecessary). The `/WKN6` runs need the running system to be the target and its `WKN6.SYS`. The initial host run used an x86 image as a stand-in for the loader. The `_chkstk` results below describe the converter with a current loader. The host tests represent it with a PE image holding a version 1 `.wk6cap` section and its capability bit 0 set.

| Target | Before this change | After this change |
|---|---|---|
| Windows 95 (`/os w95`) | `_allshl`, `_allmul`, `_aulldiv`, `_aullshr`, `_aullrem`, `_chkstk` and the three guarded mutex names missing | None missing. The six helpers and `DbgPrintEx` and the SList pair: WinWDM. The three guarded mutex names: WinWDM option, WDM 6.00 level. Exit code 3 (an option is required). |
| NT 4.0 (`/os nt4`) | the three guarded mutex names missing | The three guarded mutex names require the WDM 6.00 option. The helpers are native or WinWDM. Exit code 3. |
| Windows 2000 with `/WKN6` | `DbgPrintEx` missing; the SList pair and `_chkstk` under the wrong provider (WinWDM, WinWDM option from the NDIS 5.1 adopt step) | None missing. `DbgPrintEx`, the SList pair, `_chkstk` and the guarded mutex names: WKN6.SYS loader; the five helpers native. |
| XP with `/WKN6` | `_chkstk` missing | `_chkstk` and the guarded mutex names: WKN6.SYS loader; `DbgPrintEx`, the SList pair and the five helpers native. |
| Windows 2000 without `/WKN6` | unchanged | `DbgPrintEx`, the three guarded mutex names and `_chkstk` missing. The NDIS 6 image gets no NDIS 5.1 adoption option for `_chkstk`. |

## 2. Windows 95 cells changed since v1.4

Each name below is an `ntoskrnl.exe` import with the same change in both
the retail and OSR2 columns of `drvnames.h`, relative to v1.4
(`9df78f26d`). There are 113 names and 226 changed cells. A dash denotes an
empty catalog cell.

### `-` to `W`

`ZwCreateSection`, `_alldiv`, `_alldvrm`, `_allmul`, `_allrem`, `_allshl`, `_allshr`,
`_aulldiv`, `_aulldvrm`, `_aullrem`, `_aullshr`, `_chkstk`.

### `-` to `V`

`EtwActivityIdControl`, `EtwEventEnabled`, `EtwProviderEnabled`, `EtwRegister`,
`EtwUnregister`, `EtwWrite`, `EtwWriteTransfer`, `ExDeleteLookasideListEx`,
`ExEnterCriticalRegionAndAcquireResourceExclusive`,
`ExEnterCriticalRegionAndAcquireResourceShared`,
`ExEnterCriticalRegionAndAcquireSharedWaitForExclusive`, `ExFlushLookasideListEx`,
`ExInitializeLookasideListEx`, `ExSetResourceOwnerPointerEx`, `IoConnectInterruptEx`,
`IoCsqInitializeEx`, `IoCsqInsertIrpEx`, `IoDisconnectInterruptEx`,
`IoGetAffinityInterrupt`, `IoGetDeviceInterfacePropertyData`, `IoGetDeviceNumaNode`,
`IoGetDevicePropertyData`, `IoGetIoPriorityHint`, `IoInitializeWorkItem`,
`IoQueueWorkItemEx`, `IoSetDeviceInterfacePropertyData`, `IoSetDevicePropertyData`,
`IoSetIoPriorityHint`, `IoSizeofWorkItem`, `IoTryQueueWorkItem`,
`IoUninitializeWorkItem`, `IoWithinStackLimits`, `KdRefreshDebuggerNotPresent`,
`KeAcquireGuardedMutex`, `KeAcquireGuardedMutexUnsafe`, `KeAreAllApcsDisabled`,
`KeEnterGuardedRegion`, `KeExpandKernelStackAndCallout`, `KeGetCurrentNodeNumber`,
`KeGetCurrentProcessorNumberEx`, `KeGetProcessorIndexFromNumber`,
`KeGetProcessorNumberFromIndex`, `KeInitializeGuardedMutex`, `KeInitializeThreadedDpc`,
`KeLeaveGuardedRegion`, `KeQueryActiveGroupCount`, `KeQueryActiveProcessorCount`,
`KeQueryActiveProcessorCountEx`, `KeQueryGroupAffinity`, `KeQueryHighestNodeNumber`,
`KeQueryLogicalProcessorRelationship`, `KeQueryMaximumGroupCount`,
`KeQueryMaximumProcessorCount`, `KeQueryMaximumProcessorCountEx`,
`KeQueryNodeActiveAffinity`, `KeQueryNodeMaximumProcessorCount`,
`KeQueryUnbiasedInterruptTime`, `KeReleaseGuardedMutex`, `KeReleaseGuardedMutexUnsafe`,
`KeRevertToUserAffinityThreadEx`, `KeRevertToUserGroupAffinityThread`,
`KeSetCoalescableTimer`, `KeSetSystemAffinityThreadEx`,
`KeSetSystemGroupAffinityThread`, `KeSetTargetProcessorDpcEx`,
`KeTryToAcquireGuardedMutex`, `MmAllocateContiguousMemorySpecifyCacheNode`,
`MmIsIoSpaceActive`, `PcwCloseInstance`, `PcwCreateInstance`, `PcwRegister`,
`PcwUnregister`, `PoClearPowerRequest`, `PoCreatePowerRequest`, `PoDeletePowerRequest`,
`PoEndDeviceBusy`, `PoGetSystemWake`, `PoRegisterPowerSettingCallback`,
`PoSetDeviceBusyEx`, `PoSetPowerRequest`, `PoSetSystemWake`, `PoStartDeviceBusy`,
`PoUnregisterPowerSettingCallback`, `RtlCompareUnicodeStrings`,
`RtlDowncaseUnicodeChar`, `RtlIsNtDdiVersionAvailable`,
`RtlIsServicePackVersionInstalled`, `RtlUTF8ToUnicodeN`, `RtlUnicodeToUTF8N`,
`memcpy_s`, `sprintf_s`, `sscanf_s`, `strcat_s`, `strcpy_s`, `strncpy_s`, `strnlen`.

### `W` to `M`

`KeRestoreFloatingPointState`, `KeSaveFloatingPointState`, `MmPageEntireDriver`,
`MmResetDriverPaging`, `RtlAssert`.

### Conditional cells added after the loader comparison

Both Windows 95 profiles use `C` for the following 16 names (32 cells).
These transitions are relative to the start of the loader comparison.

| Module | Previous code | Names | Prerequisite |
|---|---|---|---|
| `ntoskrnl.exe` | `W` | `ExfInterlockedCompareExchange64` | CMPXCHG8B |
| `ntoskrnl.exe` | `V` | `MmBadPointer` | WDM 6.00 and successful address reservation |
| `ntoskrnl.exe` | `O` | `RtlWalkFrameChain` | WDM 6.00 option and narrowed SEH |
| `ntoskrnl.exe` | `W` | `ExRaiseStatus` | Initialized SEH |
| `ntoskrnl.exe` | `O` | `ExRaiseAccessViolation`, `ExRaiseDatatypeMisalignment` | WDM opt-in and initialized SEH |
| `ntoskrnl.exe` | `W` | `PsGetVersion` | Validated Windows 95 kernel version resource or a WDM version profile |
| `ntoskrnl.exe` | `M` | `RtlGetVersion`, `RtlVerifyVersionInfo` | Windows 95 version facts or a WDM version profile |
| `ntoskrnl.exe` | `O` | `SeAccessCheck` | WDM opt-in and narrowed SEH |
| `ntoskrnl.exe` | `-` | `SeCaptureSubjectContext`, `SeFreePrivileges`, `SeLockSubjectContext`, `SeReleaseSubjectContext`, `SeUnlockSubjectContext` | WDM opt-in and narrowed SEH |
| `hal.dll` | `O` | `HalAllocateCrashDumpRegisters` | WDM opt-in and a ready crash-dump DMA map |

## 3. Host tests

Run under WSL (gcc) from `src`: `infconv_test` (every check passes, the new function `athr_import_names` among them, with altered copies: an unknown import still reported missing on 95 retail and OSR2 and on 2000 with `/WKN6`; the guarded mutex names reported under the WDM 6.00 option on NT 4.0; Windows 2000 without `/WKN6` still missing `DbgPrintEx`), the `drvnames-checked` target (the generated catalog equals the tracked one), `wkn6xp2_test` and `wkn6xp2_50_test` (the table entry for `_chkstk`, the system's export answered first), `wkn6names_test.py`, and `hmath_test`. The build host's own self-test (`build_msvc.py selftest`) ran `hmath_test` with MSVC 6.0 on the Windows build host: its `localChkstk` rows run the probe `WKN6.SYS` now serves, over the same sizes and conditions as `_whChkstk` (ESP lowered by exactly the frame size and ECX and EDX preserved), all passing. Each size gets a fresh thread stack. The local probe runs first, so the reference can find the pages it already touched. The 2000 build (`build_msvc.py wkn6`) and the XP build (`build_x64.py wkn6xp`) were built, and `check-imports.py` passed on both against their unchanged lists.

The regression fixtures cover the 95 lookups before the refusal, the
remaining refusals, the wrapped and ordinary imports in a mixed package,
the x86 overrides over native names, and the NDIS 5 and NDIS 6 adoption
cases. The converter reads the capability from its PE section. A literal
`_chkstk` in an old image, wrong magic, a clear capability bit, an
unsupported marker version and a raw section range beyond the file all
leave that import missing. The built Windows 2000 and XP x86 images both
had `.wk6cap` with `WK6CAPS1`, version 1 and flags 0x1. The import checker
passed on both builds and `WKATHP.SYS` (130, 137 and 22 imports).

### Route C resolver comparison

The converter's generated catalog takes the layer, native allowlist and
fallback names from `wkn6sys.c`, the x86 overrides and WDM tables from
their resolver sources, the USB fallbacks from `wkn6usbd.c` and the WDF names
from the x86 system table and the own loader definition. The native columns
for Route C come from the per-module export catalogs. The converter applies
the resolver order at classification time. An export in the native NDIS
catalog is insufficient after the NDIS 6 registration marker selects the
layer. An x86 HAL export can satisfy a kernel-labelled import.

The differential host test executes the real `wkn6load.c` callbacks,
`WkN6SysSelectResolver` and the selected NDIS resolver, `WkXp2Lookup`,
`Wk600LookupWorkItemOverride`, `Wk600NtLookupSupplement` and `WkN6UsbdOwn`.
It builds mapped PE export tables from all four module catalogs for
Windows 2000 SP4, XP and Server 2003 x86 and models the NDIS forwarders
with forwarded RVAs. Every lookup starts with kernel and HAL export
tables set from the fixture, and the NDIS forwarders run before the
first kernel lookup. Server 2003 uses the XP loader table and the
converter's `ws03` x86 target.
It checks every catalog export, both kernel/HAL module spellings for their
exports and table names, and the layer, allowlist and USB fallback names.
Each name is compared with and without the NDIS 6 marker, with and without
loaded USBD and with and without CMPXCHG8B. A supplied name must agree on
native versus local binding, a missing name must resolve to NULL, and the
conditional codes must match the changes in availability. An x64 converter
fixture checks the own KMDF requirement and an unknown WDF name.

None of the three catalogs exports `IoSizeofWorkItem`. A synthetic
variant adds it to the kernel export table and checks that native
allocation, free and queue take precedence. Both variants classify
`IoTryQueueWorkItem` as local. The test verifies which address the
loader selects, the portable fallback or the NT supplement.

The portable WDM 6.00, RTL and service tables use address tokens
generated from their source initializers. Host fixtures supply the
backend primitives and model readiness, the loader capability marker,
USB presence and CPU capability. The test checks name binding and
precedence without calling the bound functions. The matrix uses named
imports and excludes the x64 boot-pair election, a real module discovery
run, other service packs and a guest boot. The separate x64 carrier
host tests exercise own KMDF election, including the off and Microsoft-pair
cases.

| Host check | Result |
|---|---|
| Windows 2000 SP4 x86 differential | 30,960 comparisons, 74 USB-dependent and 4 CPU-dependent cases, 0 failures |
| Windows XP x86 differential | 32,456 comparisons, 68 USB-dependent and 0 CPU-dependent cases, 0 failures |
| Windows Server 2003 x86 differential | 34,528 comparisons, 68 USB-dependent and 0 CPU-dependent cases, 0 failures |
| Converter | 1,724 checks, 0 failures |
| x64 carrier and trace carrier | 4,677 and 4,685 checks respectively, 0 failures |
| Open Watcom converter builds | Import checks passed on 61 imports for `INFCONV.EXE` and 30 for `INFCONVC.EXE`. |
| MSVC 6.0 `wkn6` and `selftest`; WDK 7.1 `wkn6xp` | Built. Import checks passed on 130 imports for the 2000 loader and 137 for the XP loader. |
| MSVC 6.0 `athprobe` | Rebuilt with the debug filter calls. The import check passed on 24 imports. |

## 4. Guest readings

Existing readings that already exercise part of the set:

- The guarded mutex family on Windows 95 retail and OSR2 under the 6.00 option: the `WKW600T` and `WKW69T` probes (`docs/testing/wdm-600-9x-readings.md`, section 3), whose checks call `KeInitializeGuardedMutex`, `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex` and the rest of the family, 0 failures.
- `_allmul` and `_alldiv` on Windows 95 route A: the Windows 7 Intel e1000 driver (`E1G60I32.SYS`) imports both and was hosted on 95 retail and OSR2 (`docs/testing/ndis6-pci.md`). The other four helpers and `_chkstk` are not imported by any driver read on 95 before.
- On Windows 2000 no driver read there imports `DbgPrintEx`, `InterlockedPopEntrySList`, `InterlockedPushEntrySList` or `_chkstk`: `E1G60I32.SYS` and the RTL8157 driver import none of them.

A guest test driver, `WKATHP.SYS` (`src/qa/wkathp.c`, build group `athprobe`), imports statically `_allmul`, `_aulldiv`, `_aullrem`, `_allshl`, `_allshr`, `_aullshr`, `_chkstk`, the guarded mutex calls, `KeGetCurrentIrql`, the SList pair, `DbgPrintEx`, `DbgQueryDebugFilterState` and `DbgSetDebugFilterState`. It prints check results on the debug console and ends with `WKATHP DONE failures=<n>`. On Windows 95 the loader serves the filter calls through its XP debug forms when the probe is opted in. The probe saves and clears the level 31 bit in the global WIN2000 mask before querying the IHVDRIVER bit. It expects a nonzero `DbgPrintEx` result with that component bit set and zero with it cleared. It restores both saved bits, so the result is independent of the Debug Print Filter registry values. Its stack check runs on a system thread with a 16 KB stack on WINWDM. DriverEntry waits for the completion event and joins the thread before returning. The check calls a fastcall function twice with different ECX and EDX arguments, verifies both arguments after the prologue and touches the first, middle and last positions of a 0x2200-byte buffer. The object was checked to reference each helper (`__allmul` twice, `__aulldiv` twice, `__aullrem` twice, `__allshl`, `__allshr`, `__aullshr`, `__chkstk` once each) and the image's imports are the exact list of `scripts/imports/wkathp.sys.allow`.

Readings of `WKATHP.SYS` on Windows 95 OSR2 under the WDM 6.00 option (`WdmApproximate=2`), single QEMU emulator readings with the `WINWDM.386` built from this tree (SHA-256 `c5ac62f965eb6893fafba22c2f1d598b0d57250ff5209e22562ce308a2e7ed79`): job `athimports-w95osr2-six-4` (an earlier `WKATHP.SYS`, 17 of 17 checks passed, both boots, `WKATHP DONE failures=0`) and job `athimports-w95osr2-six-5` (`WKATHP.SYS` `1c0701108149df217342cceef95d4dd4075d22a573e11f949969b4f9e1a33312`, the debug filter state set by the probe and the stack test on a system thread: 17 checks passed, `WKATHP DONE failures=0`). All of `_allmul`, `_aulldiv`, `_aullrem`, `_allshl`, `_aullshr`, `_allshr`, `_chkstk`, the four guarded mutex calls, `KeGetCurrentIrql`, the SList pair and `DbgPrintEx` passed on the guest. Windows 95 retail was not read.

The route C table reading for `_chkstk`, `DbgPrintEx` and the SList pair is still owed on Windows 2000, XP and Server 2003 x86. A synthetic NDIS 6 guest miniport that imports the names and is bound by `WKN6.SYS` can exercise the table independently of any adapter. That miniport is still to be written.
