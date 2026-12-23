# 0086 - WDM 6.00 (the Windows 7 level) and KMDF 1.9 and 1.11 under WDMHOST.SYS on NT 3.1, 3.50, 3.51 and 4.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Lane note:** the maintainers split the work after this record was written (maintainers: more parallel lanes for rdc-winwdm). Lane `wdm6-nt` keeps sections 3, 4 and the NT part of section 8 (the 6.00 level and its readings). Sections 5 and 6 (KMDF on NT 3.1 to 4.0) pass to lane `kmdf-nt`, which takes the code already in the tree (`src/host/hwdmwdf.c`, the KMDF service answer to `ZwLoadDriver`, `HOSTCTL kmdf`) and the audit; the matrix of section 7 and record 0087 (Windows 2000 to Vista, x64) pass to lane `wdm6-xp`. The names of the code stay as they are.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review of the record with its code agreeing. Its questions (740 to 749) are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done"). A later change is agreed once an independent review agrees it.

**Roadmap:** tasks 1.12 and 6.17 and their reading tasks 1.12-R and 6.17-R (the fragment of lane `wdm6-nt` adds them). The maintainers decided that WDM 6.0 and KMDF 1.9 go into release v1.3 on every system at once (maintainers: "Into v1.3"), that the host's default level stays as today with 6.00 offered as an option, documented as approximate (maintainers: "Keep today's, 6.00 by option (Recommended)"), that the target is the Windows 7 level with KMDF up to 1.11 (maintainers: "Windows 7 level (Recommended)"), that every level supports every Windows below its own native one down to NT 3.x (maintainers: "Have them all support OSes lower than them till NT 3.x."), that a level chosen in Setup is seen at once by every driver rdc-winwdm serves (maintainers: "Every driver we serve (Recommended)") and that approximated functions are made exact where the system allows (maintainers: "WINWDM should fix all the approximated functions where possible."). The Windows 9x side is record 0083 (lane `wdm6-9x`); Windows 2000, XP, Server 2003 and Windows Vista are record 0087 (this lane).

## 1. What this record is

Until now the highest level `WDMHOST.SYS` reports is 1.20, by the opt-in of record 0040, section 5.2 (`WdmApproximate` = 1), over the default 1.10 (record 0003). This record adds one level above it and a framework on top:

1. **WDM 6.00 on the NT host** (sections 3 and 4): a second value of the same option, `WdmApproximate` = 2, that supplies the names of WDM 1.30 and 6.00 and the Windows 7 kernel additions that NT 3.1 to 4.0 lack, reports 6.00 and says where a form is not exact.
2. **KMDF 1.9 and 1.11 on NT 3.1 to 4.0** (sections 5 and 6): Microsoft's own `wdfldr.sys` and `wdf01000.sys` from the user's vendor package, hosted by the host as the driver-host dependency modules they are, with the host supplying every kernel name they import.
3. **The matrix** (section 7) of system, level, route and reading for the whole v1.3 scope, so that the sibling records and the readings are held to one table.

It changes nothing by default: without the option the host reports 1.10 and supplies what records 0003 to 0006, 0040 and 0042 give; with `WdmApproximate` = 1 it reports 1.20 as before. The KMDF names of section 5 are not a level: they are names the NT 3.1 to 3.51 kernels lack (and four that NT 4.0 lacks), supplied only where the kernel does not export them, as the host's other fallbacks are (`WhKernelFallback4`, record 0003), whatever level is chosen.

## 2. What it rests on

- **The option machinery of record 0040, section 5.2, and record 0042**: the REG_DWORD `WdmApproximate` of the host's key, read once by `WhLevelBegin` (`src/host/hload.c`), the mark `LevelsPending` written and flushed before the option takes effect, `WdmMaxLevel` a ceiling that only lowers, the per-image `WdmLevel` (record 0006). This record adds a value to the first and a level to the last two; the mark rule is the same for both opted levels.
- **The 1.20 surface and the host's state of it** (`docs/testing/wdm-120-surface/wdm120-state.csv`): 466 names, the host 448 exact and 18 partial (each `option`). WDK 7.1's `wdm.lib` for the Windows 7 target is the same 466-name static surface as the Windows XP target's (it holds none of the later names, which the kit's `ntoskrnl.lib` for `wlh` and `win7` carries as exports), so the 6.00 set cannot be read from a `wdm.lib`: it is the set of names the sources, the KMDF runtimes and the Windows 7 driver corpus import beyond 1.20 (section 3.1).
- **The two frameworks' imports**, read from the files: KMDF 1.9.7600 (`wdf01000.sys` and `wdfldr.sys`, from the study `kmdfstudy`) and KMDF 1.11 (7601.17803, `wdf01000.sys` SHA-256 `b20f7caeea790290072bc170ebeeadb4c19e1c40db0b3fe0d4a640d0d82300d6`, 526952 bytes; `wdfldr.sys` `149de723bf02d8449fb63b71406857db54decf2dae7be0d51d003fbcf5c2a39b`, 47720 bytes), the second taken statically, for this record only, from the Windows 7 servicing package that `WdfCoInstaller01011.dll` of WDK 8.1 (SHA-256 `c7649879a10c9332fc0f9744c7e3224647aee9e7e62c7e21cf9e987462e3dd06`) carries; the files were read and deleted. Version 1.11 adds, over 1.9, the static imports `EtwRegister`, `EtwUnregister`, `EtwWrite`, `KeAreApcsDisabled`, `KeFlushQueuedDpcs`, `PoGetSystemWake`, `PoSetSystemWake`, `RtlGetVersion`, `IoSetCompletionRoutineEx`, `KeAcquireInterruptSpinLock`, `KeReleaseInterruptSpinLock`, `InterlockedPopEntrySList`, `InterlockedPushEntrySList`, `DbgPrintEx`, `WmiQueryTraceInformation`, `WmiTraceMessageVa` and `wcsncmp`, and looks up at run time, through `MmGetSystemRoutineAddress`, the processor-group, interrupt-activity, plug and play notification, device I/O-control access and power-framework (`PoFx`) names listed in section 4.4.
- **The export catalogs of the four systems' own files** (`ntoskrnl.exe` and `hal.dll` of NT 3.1, 3.50, 3.51 and 4.0, read from the guests' installation media): the audit of section 5.1 compares both frameworks' imports with them. The audit's input and output are `audit-nt.csv` of the lane's scratch, summarised here; the method is `src/qa/kmdf_nt_audit.py`'s.
- **Records 0003, 0006, 0024, 0045, 0047, 0048, 0055** (the host, the level override, the dependency loader and its `DllInitialize`, the hosted `ZwLoadDriver`, the unload rule); **record 0071** (KMDF 1.9 on Windows 2000), whose section 8 named the NT 4.0 gaps this record closes by name.
- **xHCI98** (read-only): nothing to take; it reports no WDM level and hosts no framework.
- **ReactOS** (read-only reference): its downlevel Vista kernel routines (`ke.c`, `io.c`, `po.c`, `etw.c`) were read for behaviour; `KeQueryActiveProcessorCount` there is the population count of `KeQueryActiveProcessors`, which is the form used here. Nothing was copied; its tree has no `RtlVerifyVersionInfo` to compare with.

## 3. The 6.00 level

### 3.1 The names

One new file, `src/host/hwdm600.c`, with its pure part `src/host/h600pure.h`, supplies the table `WhWdm600Exports`, read only when the 6.00 level is in force. It holds the names below, beyond what the host's other tables give (the rows of `hwdm600.c`, some written by a macro, are the exact list) (the existing remove locks, `IoReuseIrp`, `RtlGetVersion`, `ExAllocatePoolWithTagPriority`, `IoCsqInitialize`, `IoCsqInsertIrp`, `IoCsqRemoveIrp`, `IoCsqRemoveNextIrp` stay where they are; `KeAreApcsDisabled` and `IoWMIWriteEvent` reuse their existing providers):

- **WDM 1.30**: `IoCsqInitializeEx`, `IoCsqInsertIrpEx`, `KeInitializeGuardedMutex`, `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex`, `KeTryToAcquireGuardedMutex`, `KeAcquireGuardedMutexUnsafe`, `KeReleaseGuardedMutexUnsafe`, `KeEnterGuardedRegion`, `KeLeaveGuardedRegion`, `KeAreAllApcsDisabled`.
- **WDM 6.00**: `RtlIsNtDdiVersionAvailable`, `RtlIsServicePackVersionInstalled`, `KeQueryActiveProcessorCount`, `KeQueryActiveProcessorCountEx`, `KeQueryMaximumProcessorCount`, `KeQueryMaximumProcessorCountEx`, `KeQueryActiveGroupCount`, `KeGetCurrentProcessorNumberEx`, `KeFlushQueuedDpcs`, `IoSizeofWorkItem`, `IoInitializeWorkItem`, `IoUninitializeWorkItem`, `IoQueueWorkItemEx`, `IoTryQueueWorkItem`, `IoConnectInterruptEx`, `IoDisconnectInterruptEx`, the power setting and system wake names, the ETW names, the I/O priority hint names, `KeQueryUnbiasedInterruptTime`, `KeExpandKernelStackAndCallout`, the four property data names, `KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback`.
- **The Windows 7 additions**, measured from what real Windows 7 builds import (the 174 images of the driver corpus read by the study `study-wdm6`, 41 names beyond 1.20 of which 33 are the 6.00 ones above) and from KMDF 1.11's run-time lookups (section 2): the group affinity names (`KeQueryGroupAffinity`, `KeSetSystemGroupAffinityThread`, `KeRevertToUserGroupAffinityThread`, `KeSetSystemAffinityThreadEx`, `KeRevertToUserAffinityThreadEx`, `KeGetProcessorNumberFromIndex`, `KeGetProcessorIndexFromNumber`, `KeQueryMaximumGroupCount`, `KeSetTargetProcessorDpcEx`), `IoReportInterruptActive`, `IoReportInterruptInactive`, `IoUnregisterPlugPlayNotificationEx`, `RtlQueryRegistryValuesEx`, `RtlVerifyVersionInfo` (extended), `ObDereferenceObjectDeferDelete`, `RtlRandomEx`, `ZwDeviceIoControlFile` where the kernel exports it. Names the host already supplied for another level (`KeGetRecommendedSharedDataAlignment`, `KeRaiseIrqlToDpcLevel`, `IoValidateDeviceIoControlAccess`, `WmiQueryTraceInformation`, `WmiTraceMessageVa`, `wcsncmp`) are not repeated.

The set is a superset of the sibling record 0083's 45; the two share one name list through main (question 740).

### 3.2 The level (question 741)

The level is named 6.00 (value 0x600), as WDK 7.1's `wdm.h` defines it: `WDM_MAJORVERSION` 0x06 and `WDM_MINORVERSION` 0x00. At that level `IoIsWdmVersionAvailable` answers TRUE up to (6,0) and FALSE for (6,1), `RtlIsNtDdiVersionAvailable` up to NTDDI_WIN7 (0x06010000), `RtlIsServicePackVersionInstalled` by the same ceiling. Microsoft's own documentation of the function lists Windows 7 as WDM 6.1 while its header says 6.00, so the host first answered TRUE for (6,1) as an allowance, up to release 1.6. Windows 7 was then read to answer TRUE for (6,0) and FALSE for (6,1) ([reading](../testing/wdm-600-names-in-use-readings.md)), and the host follows it (record [0192](0192-wdm-600-names-in-use-nt.md), section 4). The 1.20 approximations stay in force at 6.00 (a driver of the Windows 7 level also needs them).

### 3.3 The option (question 742)

`WdmApproximate` takes a second value (as record 0083 has it for the 9x systems): 1 opts in to 1.20, 2 opts in to 6.00, 0 or absent is the default, any other value is ignored and logged. `WkVerCapOptInLevel` (`src/include/wkvercap.h`) returns 0, 0x120 or 0x600; `WkVerCapOptIn` is left as it is, and merging the two lanes' edits of that header is main's. `HOSTCTL wdm120 600` writes the value; `on` and `off` keep their meaning. The host reads it once at the first loading cycle, writes the mark before the level takes effect, and treats a mark found as ignoring it for that start, exactly as for 1.20. Setup's choice of three (record 0083, section 5) writes `WdmApproximate` = 2; the NT 3.x Setup (`src/gui/service.c`) and the NSIS section are taken up with the sibling's installer change at the merge (the lane writes no installer text of its own: the wording is a draft for the maintainers).

### 3.4 Every driver sees the level (question 743)

A level chosen once reaches every driver the host serves, with no per-driver step: `WhSystemLevel` is the answer of `IoIsWdmVersionAvailable` and `RtlIsNtDdiVersionAvailable` for every image bound by no `WdmLevel` of its own, `MmGetSystemRoutineAddress` answers by the same level, and the version calls (`RtlGetVersion`, `PsGetVersion`) report the system's real NT version, with one scoped exception (section 11, amendment 2): to `wdfldr.sys` alone `PsGetVersion` and `RtlGetVersion` (whichever of its two providers the resolver binds, the 6.00 routine or the v1.3 routine of an approximate host below 6.00) answer major 5, minor 0. A driver's own `WdmLevel` (record 0006) can only lower the answer, as before. The system's own kernel keeps answering its native level to a driver the host does not serve; no native component is patched. This is read in a guest (section 8).

### 3.5 Exact where the system allows (question 744)

On NT 3.1, drivers could already bind the five hosted fast-mutex fallbacks
by their own names at every WDM level. Those fallbacks used instructions
that fault on a 386. They now use record 0104's CPU-selected count
operations. The host supplies the guarded-mutex family only when the
fast-mutex providers are present and the CPU can run them. On a 386
with any processor count other than one, WDMHOST refuses startup, which
supersedes the per-name gates kept as defence in depth. Record 0104 also
covers work-item admission, executive and queued spin locks, activity IDs
and the internal operations used by PnP, USB, logging, and hosted PortCls
and AVStream.

The maintainers' rule is that a form is exact where an NT 3.1 to 4.0 facility allows and an approximation names the facility that is missing. The classification of each name as the code has it (comments in `src/host/hwdm600.c` carry the same words; `docs/using/approximate-apis.md`, a shared file, takes them through main). Two properties hold throughout: `RtlIsNtDdiVersionAvailable` answers by a ceiling (NTDDI_WIN7 at 6.00) while `RtlIsServicePackVersionInstalled` answers for the same version with the reported service pack or an earlier one (record 0192), and device property data is implemented over the registry.

| Names | Classification |
|---|---|
| `IoCsqInitializeEx`, `IoCsqInsertIrpEx` | Exact |
| `KeInitializeGuardedMutex`, `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex`, `KeTryToAcquireGuardedMutex` | Supplied on NT 3.1 to 4.0 with WDM 6.00 enabled. The maintainers chose to supply these four names for the version after v1.3 under the [v1.4 goal list](../roadmap-release-2.md#the-scope-of-v14), task 1.10. They ship if ready and are outside the release gate. The system's export takes precedence. The four host forms require all three fast-mutex routines to resolve, including the existing NT 3.1 fallbacks. |
| `KeAcquireGuardedMutexUnsafe`, `KeReleaseGuardedMutexUnsafe`, `KeEnterGuardedRegion`, `KeLeaveGuardedRegion`, `KeAreAllApcsDisabled` | Native only. Region entry has no storage for a saved IRQL, and the unsafe forms rely on the caller's region. |
| `EtwActivityIdControl` and the device property locks (host-internal) | Binary semaphores (NT 3.1 checks mutex levels). Each critical section keeps kernel APCs out: `KeEnterCriticalRegion`/`KeLeaveCriticalRegion` where both exist, on NT 3.1 the verified thread APC-disable count with the native leave, APC_LEVEL raise for the activity lock. Where neither is available the four property names are not supplied (`WH600_PROPERTY_LOCK`) |
| `KeQueryActiveProcessorCount`, `KeQueryActiveProcessorCountEx`, `KeQueryMaximumProcessorCount`, `KeQueryMaximumProcessorCountEx`, `KeQueryActiveGroupCount`, `KeQueryMaximumGroupCount`, `KeQueryGroupAffinity`, `KeGetCurrentProcessorNumberEx`, `KeGetProcessorNumberFromIndex`, `KeGetProcessorIndexFromNumber` | Exact for the host's single processor group |
| `KeSetSystemAffinityThreadEx`, `KeRevertToUserAffinityThreadEx`, `KeSetSystemGroupAffinityThread`, `KeRevertToUserGroupAffinityThread` | Exact where a kernel setter exists, class C elsewhere. Exact: where the kernel exports `KeSetSystemAffinityThread` and `KeRevertToUserAffinityThread` (none of NT 3.1 to 4.0 does) the host uses them; on NT 4.0, the only one of the four that exports `KeSetAffinityThread` (and `PsGetCurrentProcessId` for the owning-process check), a System thread (current process System, owning process ID the System ID captured at start, mask inside the active processors, so no bugcheck 0x3 `INVALID_AFFINITY_SET`) is bound through it at any IRQL up to `DISPATCH_LEVEL`: the previous mask it returns is the thread's real affinity, the revert applies exactly that mask, and nested sets return the real current mask. The set and its record, and the revert and its release, run with the IRQL raised to `DISPATCH_LEVEL` (the arrival wait after lowering), so a DPC on the same thread can neither see a half-written record nor save the outer mask as the original, and the record also refuses a re-entrant call as a second guard (`Busy`). A final revert the system refused keeps its record and marks it stale: the next set on that thread starts a new first level (it returns 0, not the stale mask) and its final revert restores the true original. xHCI98: its MSI helper resolves only the native `KeSetSystemAffinityThread`/`KeRevertToUserAffinityThread` pair at run time and has no NT 4.0 form. At `DISPATCH_LEVEL` the kernel defers the migration until the IRQL drops, so the host does not wait for arrival there (it waits only at `PASSIVE_LEVEL`); what NT 4.0 does for `KeSetAffinityThread` at `DISPATCH_LEVEL` is taken from the routine's contract, not read in a guest. Class C (no exact form): any other thread on NT 3.1 to 4.0. The facilities missing are (1) no system of the four exports `ZwQueryInformationThread`, so a thread's own affinity can never be read (on NT 3.51 and 4.0 only the process mask is readable through `ZwQueryInformationProcess`, which can be wider than the thread's own, so a revert to it would widen a thread that was narrower) and (2) `KeSetAffinityThread` is unsafe for a non-System thread, because the check against the process affinity needs the process lock, which is not exported, and a concurrent `SetProcessAffinityMask` would bugcheck 0x3 (not read on NT 4.0 whether a thread attached to another process is checked against the attached or the owning one; the owning-process ID gate is what protects a user thread attached to System, and refusing a System thread attached to a user process is conservative). `ZwSetInformationThread` can set the mask but returns no previous one and needs `PASSIVE_LEVEL`. Building the missing facility ourselves is not safe: the thread's mask lives at an offset in `KTHREAD` that differs by system and service pack and is not read from any of the four kernels, and taking the dispatcher or process lock by an unexported address would be a guess on a locked path. So the host does not bind, does not pretend, and does not restore a guessed mask: the set is refused, logged once (`no exact thread affinity setter`) and returns the unchanged mask, so a hosted driver that needs the processor stays unmoved exactly as on a uniprocessor. NT 3.1 and 3.50 have no setter at all and refuse the same way. A set when all 32 record slots are taken is refused and logged (`no affinity record, set refused`), never bound without a record; a final revert the setter refuses (the thread attached elsewhere, say) keeps its record, is logged once and can be retried; an unmatched revert changes nothing. With one active processor nothing is bound. A refusal is host-tested; the two-processor readings are in the readings record (section 3b) |
| `KeSetTargetProcessorDpcEx` | Approximate on a multiprocessor kernel without a DPC target API (STATUS_NOT_IMPLEMENTED there) |
| `KeFlushQueuedDpcs` | Exact where it is supplied: resident per-processor marker DPCs allocated at start, never an early return. Not supplied when the topology is unknown or on a multiprocessor kernel without `KeSetTargetProcessorDpc` (NT 3.1 and 3.50 SMP), because the current processor alone cannot be drained (`WH600_DPC_FLUSH`; KMDF 1.11 does not resolve there) |
| `IoSizeofWorkItem`, `IoInitializeWorkItem`, `IoUninitializeWorkItem`, `IoQueueWorkItemEx` | Exact for the hosted work-item lifecycle |
| `IoTryQueueWorkItem` | Exported, answers FALSE without queuing: the legacy worker queues cannot reserve a worker, so success could not promise forward progress (`Wh600CanTryQueue`) |
| `IoConnectInterruptEx`, `IoDisconnectInterruptEx` | Exact for these systems, which give a device line interrupts only (record 0192, section 3.5): every line is connected, a message request takes the driver's fallback routine or fails as Windows fails it |
| `IoReportInterruptActive`, `IoReportInterruptInactive` | Approximate. Legacy NT lacks interrupt activity reporting |
| `IoSetCompletionRoutineEx` | Exact for lifetime: the thunk holds the registering driver's rundown and device reference through the completion and honours the success, error and cancel flags independently. The thunk applies at every level, option on or off (record 0105, item 3, supersedes the earlier option-off pass-through) |
| `IoUnregisterPlugPlayNotificationEx` | Exact for host registrations: admission closes under the registration lock and unregister waits for running callbacks (a callback unregistering itself closes admission, does not wait for its own return, but still waits for every other thread's running call of the same registration before returning, and the registration is freed by the last caller; a callback holds its driver image for as long as it runs, so a self-unregistered callback cannot have its image retired under it and a `DriverUnload` cannot start until the callbacks have returned. Hazard: a callback that unregisters itself while holding a driver lock that another thread's running call of the same registration waits for deadlocks, because the unregister now waits for that call as Windows 7 does. A second unregister of a handle already removed returns `STATUS_INVALID_PARAMETER`; every live registration also counts against its hosted owner, and a driver with a live registration is not claimed for unload, so a registration never holds a bare `DRIVER_OBJECT` of an owner that was retired, the counter being released when the registration record is freed). Admission is decided under the same global lock as the unload claim: a registration whose hosted owner has been claimed for unload (its image retiring) or is being destroyed is refused with `STATUS_DELETE_PENDING` and logged, and nothing is linked, so a registration made from `DriverUnload` fails instead of keeping the driver resident after its unload ran. Difference from Windows 7: a hosted driver that registers in `DriverEntry` and unregisters only in its `DriverUnload` is never unloaded under the host, because its live registration blocks the unload claim and `DriverUnload` is therefore never called; Windows 7 calls `DriverUnload` and lets the driver unregister there. Where the kernel registers natively the native Ex export is required |
| `IoRegisterDeviceInterface` (6.00) | Exact in outcome: every write of the entry (`Category`, `CategoryGuid`, `Path`, `Target`, `Driver`, `Enabled`, the `interfaceAddReg` keys and values, `Reference`, `PropertyInstance`) is checked at 6.00, and a failure rolls the entry back completely (child keys deleted deepest first, then the entry); if the system refuses that, the values enumeration reads are removed so no enumerable entry stays, and the leftover is logged. The whole registration runs under the interface lock (so two registrations never take one index and a rollback never deletes another caller's entry), `IoGetDeviceInterfaces` and `IoGetDeviceInterfaceAlias` take the same lock, and `CategoryGuid` then `Target`, the values enumeration needs, are written last, so an entry is not enumerable before it is complete. The interface lock is held inside a critical region (`KeEnterCriticalRegion`/`KeLeaveCriticalRegion` on NT 3.50 to 4.0, on the identified NT 3.1 kernels the verified thread APC-disable count with the native leave), as Windows holds its PnP registry lock, so a normal kernel APC on the same thread cannot run inside it and wait for it; a same-thread re-entry, which only an unexcluded APC or a recursion can make (an unidentified NT 3.1 kernel has no exclusion), is refused with `STATUS_INVALID_DEVICE_STATE` and logged once instead of waiting. An AddReg tree cannot overwrite the values the host owns at the root of the entry (`Enabled`, `Category`, `CategoryGuid`, `Path`, `Target`, `Driver`, `Reference`, `PropertyInstance`): those names are skipped at the top level, so an AddReg `Enabled` = 1 cannot make an entry enumerable as active before `IoSetDeviceInterfaceState` publishes it. An AddReg value or subkey name longer than the 1 KB copy buffer is read with a buffer sized from the returned length (up to 64 KB), as Windows copies it. Below 6.00 the v1.3 behaviour (only `Target` checked, the v1.3 order and truncation) is kept |
| `HOSTCTL kmdf register` ledger | One ledger (amendment 5): every change the tool makes to a key is journaled (its intent saved before the registry is touched, its checkpoint after), so an interrupted `register`, `unregister`, `trace on` or `trace off` is finished or undone by the next run. A record that no longer matches its key (a foreign edit, a replaced key, an interrupted change that cannot be proven) is never given up silently: the record is kept and `register`, `unregister` and `trace` refuse that key with error 13, naming it. `HOSTCTL kmdf unregister` tries every key and reports each failure with its key; it removes every value the tool owns, the service's included, and a key the tool made that still holds other entries stays and is named (a scaffolding key without values of its own keeps its record, so a later `unregister` removes it once it is empty). Only `HOSTCTL kmdf repair` drops a record: it keeps one whose key still carries the recorded write time, finishes or undoes a pending change that can be proven, and for a stale or unprovable one shows the key's values, names those the tool may have written, leaves the values and the key in place and drops the whole record, because a changed write time cannot prove that matching data is the tool's (another installer may have recreated the key with the same values) and a value recorded only as intent may never have been written. A later `unregister` then removes nothing from that key |
| `IoGetDevicePropertyData`, `IoSetDevicePropertyData`, `IoGetDeviceInterfacePropertyData`, `IoSetDeviceInterfacePropertyData` | Approximate overall. The registry store implements typed values, sizing, locales, and persistence. Legacy NT lacks the unified PnP property providers and localized system metadata |
| `IoGetIoPriorityHint`, `IoSetIoPriorityHint` | Not supplied (review findings 3 and 12). The hints are callable at any IRQL (no lock, no allocation), and a native stack completes and recycles an IRP without the host seeing it, so no side table can bound a hint to the IRP's life; the IRP has no field the host may reserve. Resolved only from a kernel that exports them (`WH600_NATIVE_ONLY`) |
| `KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback` | Approximate. Registration is retained and removable. The host lacks a reason-callback or dump-writer hook |
| `PoRegisterPowerSettingCallback` | Exact on NT 3.1 to 3.51: the callback gets a fixed value for each setting such a machine has, none for the battery, away mode and the lid, and no value can change. Approximate on NT 4.0, whose display driver can power the display down unseen (record 0192, section 3.4) |
| `PoUnregisterPowerSettingCallback` | Exact for host registrations, including waiting for a running callback |
| `PoSetSystemWake`, `PoGetSystemWake` | Exact: the mark is kept in the IRP (record 0194, section 3) |
| `EtwRegister`, `EtwUnregister`, `EtwEventEnabled`, `EtwProviderEnabled` | Exact only for a system on which no trace session runs: a registration succeeds and is kept until `EtwUnregister`, its enable callback is never invoked and both queries answer FALSE, as Windows answers while no session enables the provider. NT 3.1 to 4.0 have no event-tracing sessions, so no session can enable a provider and no provider-enable notification is ever delivered; a driver that needs its events consumed gets nothing (recorded limit: the missing facility is the ETW session and its enable notification) |
| `EtwWrite` | Exact for a system on which no trace session runs, with the statuses Windows 7 was read to return (record 0192, section 3.3) |
| `EtwWriteTransfer` | Approximate. The optional host log records the event ID and payload length. Legacy NT lacks ETW sessions and trace buffers |
| `EtwActivityIdControl` | Exact per-thread GET, SET, CREATE, GET_SET, and CREATE_SET bookkeeping, with host-generated activity IDs |
| `KeQueryUnbiasedInterruptTime` | Exact. Legacy NT has no sleep state that stops the interrupt count |
| `KeExpandKernelStackAndCallout` | Approximate. Legacy NT lacks a supported kernel stack expansion or switch |
| `RtlGetVersion`, `RtlVerifyVersionInfo` | Exact for the version, service-pack, suite, and product-type metadata the running system supplies. One implementation with record 0098 on NT 3.1 to 4.0: the 6.00 provider answers from the host's cached version facts (record 0098), and the verification and `VerSetConditionMask` follow the Windows XP kernel read in record 0098 (no structure-size check, the minor fields compared as decimal text), at 6.00 and under the option alike |
| `RtlIsNtDdiVersionAvailable`, `RtlIsServicePackVersionInstalled` | Exact for the level the host reports, Windows 7 without a service pack at 6.00 (record 0192, section 3.7) |
| `IoIsWdmVersionAvailable` | Approximate relative to Windows 7. The host reports its configured compatibility level rather than a native Windows 7 NTDDI or service-pack state |
| `RtlQueryRegistryValuesEx` | Approximate. The legacy registry query lacks direct-buffer type enforcement |
| `ObDereferenceObjectDeferDelete` | Exact (record 0192, section 3.1, which supersedes review finding 10): the reference is dropped at `DISPATCH_LEVEL`, where the system leaves the deletion to a thread of its own, so no hand-off by the host and no allocation is needed. A timer object of the host's own is freed at once |
| `RtlRandomEx` | Approximate: the range and the updated seed are Windows 7's, but the generator is the system's `RtlRandom`, whose period Microsoft calls shorter (record 0192, section 3.6) |
| `MmAllocateMappingAddress`, `MmFreeMappingAddress`, `MmMapLockedPagesWithReservedMapping`, `MmUnmapReservedMapping` | Approximate. Legacy NT lacks a system PTE reservation facility, so the host's reserved mapping can still fail at map time |

The guarded mutex uses the x86 `FAST_MUTEX` layout (Windows 2000 DDK
`ntddk.h`; compare WDK 7.1 `wdm.h`'s `KGUARDED_MUTEX`): 32 bytes, with
the synchronization event at offset 12 and the saved IRQL at offset 28
in place of the APC-disable counts. Count is 1 when free, 0 when owned
and negative with waiters. As specified for the guarded-mutex calls,
callers run at IRQL <= APC_LEVEL and a recursive acquire deadlocks.
Release guarded mutexes, fast mutexes and other locks that raise IRQL
in reverse acquisition order (LIFO). Release restores the IRQL saved
at acquisition, so releasing a guarded mutex while a later-acquired
fast mutex is still held lowers IRQL too early.
Mutual exclusion is exact. The approximation is visible through
`KeGetCurrentIrql`: the fast mutex holds IRQL at APC_LEVEL to exclude
kernel APCs, while a native guarded mutex leaves IRQL unchanged.
Release restores the saved IRQL after waking a waiter when needed.
An unsuccessful try restores its caller's IRQL.

`src/qa/h600gmutex_test.c` checks name matching, initialization, both
caller IRQLs, try success and failure, and a contended handoff. The
`h600gmutex-mutations` target in `src/mk/nt.mk` checks that altered
implementations fail. `restrictedExports` in `src/qa/hwdm600_test.c`
checks the export requirements. The `src/qa/wkw600t.c` probe checks
binding and IRQL in the guest. The single NT 3.51 and NT 4.0 QEMU
readings are in [the guarded mutex readings](../testing/nt-guarded-mutex-readings.md).

### Files changed

- `src/host/h600gmutex.h` and `src/host/hwdm600.c` implement the adapter
  and resolve its fast-mutex providers.
- `src/host/h600pure.h` and `src/host/hexport.c` classify and resolve
  the opt-in exports.
- `src/qa/h600gmutex_test.c`, `src/qa/hwdm600_test.c` and `src/mk/nt.mk`
  provide the host checks and mutation target. `src/qa/wkw600t.c`
  provides the guest probe recorded in `docs/testing/nt-guarded-mutex-readings.md`.

### 3.6 What stays

The default level, the 1.20 option and its mark rule, the per-image `WdmLevel` machinery, `WdmMaxLevel` (its level set stays 1.0 to 1.20: a cap above what is implemented is ignored), the system's own names (the kernel's export first, always), the 1.20 tables' order.

Six option-off differences are recorded. First, the KMDF fallback table (`WhKernelFallbackWdf`, `src/host/hwdmwdf.c`, section 5.1) is always on: a name the running kernel does not export is supplied from it at every level, so a driver that imported one of those names and was refused before now loads (the kernel's own export is still first; `KeRevertToUserAffinityThread` is supplied only at 6.00, which is why Microsoft's framework, which imports it, needs the 6.00 option on these systems and Setup selects it with that route, section 5, "Below 6.00"; static `RtlGetVersion` below 6.00 binds as in v1.3, not from this table). Second, the 1.20 run-time lookup of `RtlGetVersion` and the static binding agree because the static binding is unchanged below 6.00. Third, the NT 3.1 retail uniprocessor kernel (stamp 2c921d20, checksum 000c519c) is an identity row of the APC table, so the 1.20 `KeAreApcsDisabled` now binds on that kernel too. The row's offset (194, width 4) is read from that image's own `KeLeaveCriticalRegion` (RVA 16d56) in `docs/testing/wdm-120-s4.md`, the same layout as the other NT 3.1 row, so the query is exact there; before this row an unidentified image never bound it. Fourth, the interface lock (`WhInterfaceLockAcquire`, `src/host/hwdm600.c`) is taken at every level, around interface registration, `IoGetDeviceInterfaces`, `IoGetDeviceInterfaceAlias`, `IoSetDeviceInterfaceState`, the interface disable at removal, the interfaces' readiness at device start and a notification registration that includes existing interfaces, inside the critical region of section 3.5 and with the same-thread re-entry refusal; v1.3 took a plain event in fewer of these paths. Fifth, hosted notification registrations count against their owner at every level: a live registration blocks the owner's unload claim and a registration for an owner claimed for unload is refused (section 3.5, `IoUnregisterPlugPlayNotificationEx`). Sixth, `IoSetCompletionRoutineEx` binds the host's thunk at every level and a lookup answers that thunk (record 0105, item 3), where v1.3 passed the call through below 6.00.

### 3.7 With the NT host audit records (0097, 0098, 0107)

The host carries one implementation of each shared piece; this section is proposed until an independent review agrees it.

- **Level.** The level the option asks for (section 3.3) is chosen first, then record 0097's import gates lower it at every requested level, 6.00 included: no level without `DbgBreakPoint` and `KeInitializeTimerEx`, 1.0 without the critical-region pair, 1.10 without `ExVerifySuite`, and 1.0 for an unverified no-op region pair unless `WdmApproximate` is set. Because 6.00 is asked for only through `WdmApproximate` 2, 6.00 on a kernel whose region pair is not verified is reported only under that option, with a log line. The 6.00 tables are in force only when the level after the gates is 6.00.
- **Version.** Which names are offered stays as section 3.5 and section 5.1 say: `RtlGetVersion` at 6.00 (the 6.00 provider) and under `WdmApproximate` (the XP-shaped provider), not by default; `RtlVerifyVersionInfo` as in v1.3, under `WdmApproximate` only (6.00 needs the option) and not by default, on NT 3.1, 3.5, 3.51 and 4.0 alike; `VerSetConditionMask` by default. Under the option `RtlGetVersion` and `RtlVerifyVersionInfo` are offered on NT 3.1, 3.5 and 3.51 too (in v1.3 they were held there for want of version facts, which record 0098 now supplies; this follows the maintainers' delegated offering rule). On NT 3.1 to 4.0 every one of them is answered by record 0098's single implementation: the cached version facts (the build from the kernel image or a registry read in the System process; product type from `ProductOptions`, suite from the native mask and `ProductSuite`, service pack from the CSD value) and the Windows XP kernel's verification and condition-mask rules.
- **Security names.** `SeCaptureSecurityDescriptor`, `ZwSetSecurityObject` and `RtlGetSaclSecurityDescriptor` are record 0107's providers at every level; the KMDF fallback table no longer carries its own forms of them (section 5.1).
- **Active processors.** `KeQueryActiveProcessors` has one provider (record 0098: the kernel's export, its `KeActiveProcessors` data, or the mask located in an identified kernel); the 6.00 processor names and the KMDF `KeSetTargetProcessorDpc` admission read the mask through it, and the latter still needs a verified mask of one processor.
- **System process.** Work the host must do in the System process (a hosted service's unload, `HOSTCTL` node requests, the shutdown work, the registry writes and deletions of record 0098, the version build lookup) goes through one helper. A caller already in the System process at PASSIVE_LEVEL runs the work directly (a System caller at APC_LEVEL is served like any other); any other caller runs it on a system thread the host creates for that one call and waits for that thread, never on a system worker queue (critical workers can be waiting in hosted dispatch for a lock the caller holds). A thread that cannot be created fails the call with `STATUS_INSUFFICIENT_RESOURCES` and a log line. Only the shutdown work has a bound (120 seconds), after which the caller goes on and the thread finishes on its own; it runs on a system thread reserved for it at the host's start, so no thread is created at shutdown, and it is skipped with a log line, never run inline, if no thread can be started (record 0098 gives the helper's full shape: a persistent System thread that creates each call's thread, so no host handle lands in a program's handle table).

## 4. The code

### 4.1 Files

New: `src/host/hwdm600.c`, `src/host/h600pure.h` (the pure parts: processor masks, interrupt connection modes, version conditions, the run-time lookup rule), `src/host/hwdmwdf.c` and `src/host/hsdpure.h` (section 5.2). Changed: `hload.c` (`WhLevelBegin`: the level read, `WhApproximate600`), `htree.c` and `htree.h` (`WH_LEVEL_600`, the level choice and `WhLevelAvailable`), `hkernel.c` (the level routine, `MmGetSystemRoutineAddress`), `hexport.c` (the table order: the system first, then the 1.20 table, the 6.00 table, the fallbacks), `hmain.c` and `host.h`, `src/qa/hostctl.c` (the `600` form and `kmdf`), the build lists (`build_msvc.py`, `src/mk`), `scripts/imports/hostctl.exe.allow`.

### 4.2 Lookup order

Static imports: `WhResolveImport` keeps the order of records 0003 and 0040: the host's overrides and, for the names they hold, the option tables (1.20 only with the option, `WhWdm600Exports` only at 6.00) first, the kernel's own export for the rest, then the always-on fallbacks of section 5.1 only where the kernel lacks the name. The few names the host binds ahead of the kernel at every level (`RtlGetVersion` and `PoGetSystemWake` among the fallbacks, which no NT 3.1 to 4.0 kernel exports) are the exceptions. A name in none is refused naming it, as today.

### 4.3 The level routine

`IoIsWdmVersionAvailable` is bound by level, one fixed routine per level (record 0006, question 50); a sixth routine answers 6.00, so that no caller's address is looked at.

### 4.4 The run-time lookups

`MmGetSystemRoutineAddress` (which no NT 3.1 to 4.0 kernel exports; the host supplies it) answers a name by the tables in force, so that a static import and a lookup agree for the names of the option tables (the rule record 0042, section 4.2 gives the 98 family); the always-on fallbacks bind statically at every level and a lookup does not answer them: the host's routine at 6.00 for `IoConnectInterruptEx`, `IoDisconnectInterruptEx`, `KeGetCurrentProcessorNumberEx`, `KeQueryActiveGroupCount`, `RtlGetVersion`, `PoGetSystemWake`, and NULL for `IoCreateDeviceSecure` and `KeSetCoalescableTimer`, which the framework answers with its Windows 2000 paths (KMDF supports Windows 2000, so a NULL there is its supported case); at the default level and at 1.20 every one of the eight stays NULL, which is exactly the system the framework supports on Windows 2000 (Microsoft's framework itself runs only at 6.00 on these systems, section 5, "Below 6.00"; the own framework's library gets `RtlGetVersion` by lookup at every level, record 0101, section 9). `IoSetCompletionRoutineEx` is not among them: its static import and a lookup both give the host's thunk at every level (its row above and record 0105, item 3). The power-framework (`PoFx`) names KMDF 1.11 looks up are Windows 8 names and stay NULL.

## 5. KMDF 1.9 and 1.11

### 5.1 The route and what the audit found (question 746)

The route is the maintainers' (the framework's own files from the user's vendor package, never shipped by RDC, the host supplying every kernel API they need): the vendor's NDIS or other KMDF driver imports `wdfldr.sys`; the host's dependency loader (record 0024) finds `wdfldr.sys` as described below, maps it, binds its imports from the host and calls its `DllInitialize`; the driver's `WdfVersionBind` reads `HKLM\System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1`, and `wdfldr.sys` asks for the library's service to be loaded through `ZwLoadDriver`. Record 0055 left a hosted image's `ZwLoadDriver` bound to the kernel's own, which would load `wdf01000.sys` natively, against a kernel that lacks names, and load a second `wdfldr.sys` beside the hosted one. This record therefore adds a host answer to `ZwLoadDriver` and `ZwUnloadDriver` for the KMDF library service only (the service a `Versions` value names): the host loads the image with its own loader, reuses the hosted `wdfldr.sys`, and calls the library's `DriverEntry` at PASSIVE_LEVEL, answering `STATUS_IMAGE_ALREADY_LOADED` for a second load; every other service goes to the kernel's routine as record 0055 has it, apart from the refusals record 0098 lists. The loader and the unload policy follow records 0024, 0047 and 0048. HOSTCTL takes the host's loader admission for its registry changes, so a load or unload cannot act on a partial ledger update. At 6.00, record 0098 defines the IRQL rules, the scope of loader admission, and the conditions under which a call goes to the system. Before this record the loader refused the vendor builds at the first step (`cannot read WDFLDR.SYS`, `docs/testing/ndis-lan-readings.md`), because the files were not placed and no registry route was there.

On Microsoft's route, WDMHOST looks for the `wdfldr.sys` import beside the importing image first and in `\SystemRoot\System32\Drivers` second. If neither loads the dependency, the host uses the directory of `HKLM\System\CurrentControlSet\Services\Wdf01000\ImagePath` and requires protected WKWDFX metadata for that fallback. The loader lookup preserves absolute NT paths such as `\SystemRoot\`, `\??\` and `\Device\`, expands a leading `%SystemRoot%\` and resolves relative paths such as `System32\Drivers\wdf01000.sys` under `\SystemRoot\`. The hosted Microsoft library loads from the service's image path. Both path lookups log and refuse other variable references.

WKWDFX registers the service and writes protected metadata for both files under `HKLM\System\CurrentControlSet\Control\WkWdf\Microsoft`. The loader values are `MicrosoftLdrEntryRva`, `MicrosoftLdrImageSize` and `MicrosoftLdrSha256`. The library values are `MicrosoftLibEntryRva`, `MicrosoftLibImageSize` and `MicrosoftLibSha256`. The host checks the PE32 entry RVA and unrounded SizeOfImage (REG_DWORD) and SHA-256 (32-byte REG_BINARY). It hashes the private file buffer from which it copies the PE headers and sections, without reopening the file. A protected record requires matching metadata for the image being loaded, including when the loader is found in an ordinary search location. Any one of the six image values or `KmdfFiles` is evidence that a protected record exists. The host refuses a recorded image size above its 32 MiB mapping limit. Missing, invalid or mismatched metadata for such a load, or a pending WKWDFX transaction in the protected key, produces a logged refusal. The System hive supplies the registry data because ordinary users can write kit values in the Software hive on NT 3.x and 4.0. Installations made using `HOSTCTL kmdf register` and `HOSTCTL kmdf extract` into `System32\Drivers` have the original loader search and hosted library behavior when there is no protected WKWDFX record. Those installations have no WKWDFX hash check. Record 0095 covers install and removal recovery. Setup keeps Microsoft's pair in the kit's `KMDF` folder because WKWDFX's standalone installer excludes Windows system directories.

**Below 6.00** (amendment). Below 6.00 on NT 3.1 to 4.0, the host binds only the KMDF loader (wdfldr.sys) to its wrappers for the ntoskrnl.exe imports of ZwLoadDriver and ZwUnloadDriver; other images get the system's routine when the kernel exports it and the wrapper otherwise, because function drivers can use the import address as an anchor to find the kernel image. At 6.00 every image binds to the wrappers. A run-time lookup (MmGetSystemRoutineAddress) of either name returns the wrapper at every level. Below 6.00 a wrapper first asks, without the loader admission and without a log line, whether the path names a KMDF library's service (the lookup above, or a key named `Wdf01000` or `WkWdf01000` whatever the route); a path that does not goes to the system's routine exactly as before, with no admission, IRQL rule or log line added (the probe's registry reads are the only cost). A path that does is never given to the system: a library name of the other route is refused as at 6.00, which cannot load a framework library: on the own route (record 0101, section 9) the library is hosted as at 6.00; on Microsoft's route the load is refused with `STATUS_NOT_SUPPORTED` and the log line `Microsoft KMDF library <service> needs the WDM 6.00 option (WdmApproximate 2), refused`, because Microsoft's 1.9 and 1.11 libraries import `KeRevertToUserAffinityThread`, which the host supplies only at 6.00, and 1.11 also the Etw and system-wake names of the 6.00 table (`docs/testing/kmdf-nt-audit.md`). Before this amendment the system's routine loaded `wdf01000.sys` natively below 6.00, the failure this section describes. Microsoft's route on these systems therefore needs the 6.00 option (maintainers: Setup turns it on): when DESKTOP Setup installs Microsoft's framework on NT 4.0 (`/KMDF=1.9` or `/KMDF=1.11`, or the route page) it selects WDM 6.00, the option `WdmApproximate` 2, and logs it; an explicit other `/WDM` level is refused, and so is a maintenance run whose installed host keeps a lower level (the message names `HOSTCTL wdm120 600`). While DESKTOP Setup finds Microsoft's 1.9 or 1.11 installed, it refuses a lower `/WDM` or levels page choice and directs the user to remove Microsoft's framework first. The NT 4.0 levels page selects 6.00, disables the lower choices and the approximate WDM checkbox, and shows the reason for either a new or an installed Microsoft route. At 6.00 a function driver's anchor scan still starts inside WDMHOST (RDCUMSC's `rdcumsnl.c` walks backward from the `ZwLoadDriver` import address), so the remaining fix belongs in the function drivers' `rdcumsnl.c`.

The NT 3.x wizard refuses a lower host level when it would change the level on Microsoft's route. On NT 3.1 to 4.0, HOSTCTL refuses `wdm120 on`, `wdm120 off`, a lower WDM ceiling and lower pending Setup settings while the configured or pending route is Microsoft's. A configured `Route=microsoft` with `PendingRoute=own` still refuses lowering until the pending own route is applied. `PendingRoute=microsoft` also blocks lowering with `Route=own`. HOSTCTL also checks for a protected WKWDFX transaction under the KMDF writer mutex, including after an abandoned wait, and refuses to lower the level while one is pending. An explicit pending `WdmApproximate` of 0 is refused on Microsoft's route. On other routes it selects the default below 6.00 for the newly created service. `HOSTCTL kmdf route microsoft` on NT 4.0 and earlier refuses the switch unless the configured option is 6.00. The host's refusal below 6.00 stays as the safety net. The NT 3.x installer offers no KMDF component. The same answer at a kernel of 5.0 or later stays the system's.

The audit of both frameworks' ntoskrnl and hal imports against the four systems' real export tables (section 2): of the 181 `ntoskrnl.exe` and `hal.dll` imports of `wdf01000.sys` 1.11, 127 are exported by NT 4.0's own files and 81 by NT 3.1's; the rest the host supplies already or, for the names below, now supplies. The names neither a kernel nor any earlier host table gave:

| Name | NT 3.1, 3.50 | NT 3.51 | NT 4.0 | Form now (exact where the system allows) |
|---|---|---|---|---|
| `RtlGetSaclSecurityDescriptor` | absent | absent | absent | exact (a pure walk of the descriptor, absolute and self-relative); one provider, record 0107's, at every level |
| `RtlAnsiCharToUnicodeChar` | absent | absent | present | over the kernel's string converter and the ANSI code page (`RtlMultiByteToUnicodeN` on NT 3.51, `RtlAnsiStringToUnicodeString` on NT 3.1 and 3.50, both on the system's ANSI code page): exact for a single-byte ANSI code page, the only kind the guests ran. For a multibyte ANSI code page the host decides whether a byte is a lead byte (and so consumes two) from the kernel's exported `NlsMbCodePageTag` and `NlsLeadByteInfo` (exported by all four systems' kernels), reading the lead-byte table in the layout the Windows 2000 DDK describes; that the NT 3.x tables have this layout, and the two-byte result on such a system, rest on the code, not on a guest reading, so for a multibyte ANSI code page the row is approximate until read |
| `SeCaptureSecurityDescriptor` | absent | present | present | record 0107's capture, the one provider at every level (no longer in this table): kernel mode as native NT 3.51 and 4.0 read; the user-mode row is open there |
| `ZwSetSecurityObject` | absent | absent | absent | record 0107's call of the kernel's own service through its verified service slot, the one provider at every level (no longer in this table); refused, with a log line, where the slot cannot be verified |
| `IoRegisterLastChanceShutdownNotification` | absent | absent | absent | over `IoRegisterShutdownNotification`; approximate: delivered with the others, not after the file systems. Supplied only to the verified KMDF library image (a 6.00 route), not to other drivers |
| `KeRevertToUserAffinityThread` | absent | absent | absent | over `KeSetSystemAffinityThread` with a per-thread record of the mask changed (section 3.5); supplied at 6.00 only |
| `ZwQuerySystemInformation` | absent | absent | present | class 11 (modules) from the host's own list of hosted images; approximate: the system's own modules are not listed on NT 3.1 to 3.51 (no export gives them); every other class `STATUS_NOT_IMPLEMENTED`; NT 4.0 keeps its own (which does not see host-mapped images) |
| `ZwUnloadDriver` | absent | absent | present | the counterpart of the hosted `ZwLoadDriver`, routed only for a key verified as a KMDF library's service key (the key the path opens, as the system opens it, compared by its object name with the key each `Versions` value names), at 6.00 and, for a library's service, below it (the amendment above); every other service goes to the system's own routine or answers `STATUS_NOT_IMPLEMENTED`, subject to the refusals and statuses in record 0098; dependency libraries stay resident |
| `KiBugCheckData` | absent | absent | present | NT 4.0: the kernel's own export. NT 3.1 to 3.51: the missing facility is the export itself (the live bug-check code and its four arguments, which these kernels do not export); the host supplies a zeroed ULONG[5] data object of its own, so a reader during a bug check sees zero for the code and the arguments rather than the real values: a recorded divergence (class C for the live values: no export gives them, and locating kernel-private data by pattern in each kernel build is not something the host can verify, so it is not safe) |
| `KeSetTargetProcessorDpc` | absent | present | present | a no-op, exact on a uniprocessor (NT 3.1 and 3.50 as the study found them); supplied to every hosted driver (record 0194), only while exactly one processor is active, so a driver or KMDF on NT 3.1 and 3.50 multiprocessor kernels is refused for this name |
| `PoGetSystemWake` (1.11) | absent | absent | absent | in the 6.00 table (section 3.1); the IRP's mark (record 0194) |
| `RtlGetVersion` | absent | absent | absent | the host's, from the real version |

Each name is resolved only where the running kernel does not export it; a system's own routine is always preferred. The table is consulted at every level except where a row above says otherwise (the three rows just named; `RtlGetVersion` below 6.00 keeps the v1.3 provider). `docs/testing/kmdf-nt-audit.md` holds the audit's table.

The native `ZwSetSecurityObject` entry is absent on these four kernels, and
calling the exported `NtSetSecurityObject` directly would use the thread's
caller mode for descriptor probing and handle lookup. The host needs the
private thread field to reproduce the Zw call's kernel-mode semantics. It
derives the byte offset from the running kernel's exported x86
`KeGetPreviousMode` after checking that the full instruction sequence is
readable and is one of the two forms the kernels use. The uniprocessor
kernels read the current thread from the processor block at a fixed
address (`a1 24 f1 df ff`), the multiprocessor kernels through the FS
segment (`64 a1 24 01 00 00`); both then zero-extend the thread's byte at
a 32-bit displacement (`0f b6 80 disp32`) and return (`c3`). The
displacement is 0x1d4 on NT 3.1, 0x1a8 on NT 3.50 and 0x137 on NT 3.51 and
4.0, the same in both kernels of a version. The sequences were read from the
user's media (SHA-256 of each kernel):

| Kernel | Medium | SHA-256 |
|---|---|---|
| NT 3.1 NTKRNLMP.EXE (from NTKRNLMP.EX_) | `winnt31-wks-3.10.511.1.iso` ee2a2715... | 7848c8e6dc7348ff1cb121b9f638fd9d0a5b5b0bc19c94ad618d9d6cd766dbaf |
| NT 3.50 NTKRNLMP.EXE | `winnt35-wks-3.50.807.iso` 109d2c28... | 7f14444861ff70d7998b351d3f570889d8b1425997398871a785e2b3a6c7a0be |
| NT 3.51 NTKRNLMP.EXE | `winnt351-wks-3.51.1057.1-en.iso` b9d0e841... | 4e8a5b5e3c61bf6cd04cf31a6b0df3a2da784bcaeaa2cfafc7aa72718c9bc4dd |
| NT 4.0 NTKRNLMP.EXE | `winnt40-wks-4.00.1381-sp1-en.iso` 4b397a3d... | 5b68d9e7810d531a43b93af66729f7ff5abd19e0b1ae83fea5da353a440c9ca1 |
| NT 3.1 SP3 NTKRNLMP / NTOSKRNL | service pack disk 1 | 8dcf88fe2f6328911b644aefe7eaf8391132927bc3144ee18194ce717a567a14 / 1d1d0b90163c028d82a3e1ddcb6e46e0c8707a3f5ee2313a55e0924b222edc15 |
| NT 3.50 SP3 NTKRNLMP / NTOSKRNL | service pack disk 1 | 53cf167208f08711dd940aae1478a8d4b150e0b308ca47d5de335b69fc474239 / 581af4e7a3d903eab72498ace4a7d8b1486072216e7366665875f7dc652321d9 |
| NT 3.51 SP5 NTKRNLMP / NTOSKRNL | service pack folder | e115ce01c1aa8bfd580299720671bb443cd7ea434a82e2e2e10b1fe6f8bf8739 / fa649919111ea9b25fcc2e91eee7022a0b7c0fe276c665399e0b355f4a393de4 |
| NT 4.0 SP3 ntkrnlmp / ntoskrnl | `winnt40sp3.exe` | f0976363584633423904459695276900049359b2ff915d975a7a4b9d228f61f5 / 7987c15f22b7ec180887472a47069589cda3560039f65d6990d13b4ea0c7d20c |
| NT 4.0 SP6a ntkrnlmp / ntoskrnl | `sp6ai386.exe` | 5013668d9d887f1a723f4bb5adc6e7187eca36ecb428358e4bd16f49709f3b62 / a019784c86f2c8490961e492c6ec888b59a83eb484b53d825b0b5603f6992d12 |

An absent export or an unrecognised sequence leaves the fallback at
`STATUS_NOT_IMPLEMENTED`. The host test checks the eight sequences (four
uniprocessor, four multiprocessor) and rejects malformed ones. The call is
accepted at PASSIVE_LEVEL and APC_LEVEL, as the native routine is; above
APC_LEVEL the host answers `STATUS_INVALID_DEVICE_STATE` (logged once)
where the native routine would touch paged code at a raised IRQL. On a user
thread the forced mode is seen by anything that runs on the thread during
the call, a special kernel APC included, exactly as during the native
`Zw` call, which the system-service dispatch runs with PreviousMode
KernelMode. The guest readings (`docs/testing/kmdf-nt-readings.md`, fifth and
sixth rounds) exercise KMDF's SDDL control-device creation on a system thread on all
four systems, a call on a user thread (the test client's IOCTL from a
program: the thread's PreviousMode read with the kernel's own
`KeGetPreviousMode` is UserMode at entry, after the system worker, after an
attach to the System process and after the detach, the call answers
STATUS_SUCCESS, on NT 3.1, 3.50, 3.51 and 4.0) and the multiprocessor kernel
of NT 4.0 on two processors (`kmdfnt2-nt40-9us-g1`, `kmdfnt3-nt40-9us-f2`, NUMBER_OF_PROCESSORS 2).
`ExGetPreviousMode` is not what the reading uses: no NT 3.x kernel exports
it, and the host's answer for it (the current process is System or not) is
KernelMode while the thread is attached to System, so a reading through it
on NT 3.x does not see the thread's field. The cabinet reader of the
coinstaller form is not part of this call; it is read in the same round.

### 5.2 Placing the runtime (question 747)

Below Windows Vista nothing of RDC lays Microsoft's files. Two cases:

- **KMDF 1.9** (vendor packages that carry `WdfCoInstaller01009.dll` or `01007.dll`): on Windows 2000, XP and Server 2003 the vendor's INF runs the coinstaller, which lays the files and the registry (record 0071). On NT 3.x and 4.0 Setup runs no coinstaller, so the user places the two files from the vendor package's update program by hand, and `HOSTCTL kmdf register 1` (new, `src/qa/hostctl.c`) writes the `KmdfLibrary` value, the service `Wdf01000` and the `SafeBoot` entries `update_win2k.inf` writes, refusing when a file is absent, recording what it wrote under the host's own key so that `kmdf unregister` removes only that. `kmdf status` prints what is there.
- **KMDF 1.11**: the coinstaller of the WDK 8.1 redistributable (`WdfCoInstaller01011.dll`) embeds Windows 6.0 and 6.1 servicing packages (`Windows6.0-KB2685811` and `Windows6.1-KB2685811`, cabinets installed through the servicing stack of Vista and Windows 7) and checks the system version, so below Vista it cannot run and is not made to. The two files are taken from the user's own coinstaller by extracting the cabinet inside it (a nested cabinet, the `wdfldr.sys` and `wdf01000.sys` under the package's `x86_microsoft-windows-wdf-kernellibrary` folder), and then placed and registered as above. The extraction is a tool the lane does not yet carry (a decompressor of the cabinet format in HOSTCTL, or a documented manual step; question 748); the lane's readings extract them by script on the host, on test guests only.

Neither file is ever in a release, a package or a repository of RDC. The user documents say where to get them.

### 5.3 Load and unload order

Load: client image, then `wdfldr.sys` by the dependency loader, then `wdf01000.sys` by `ZwLoadDriver` from inside `WdfVersionBind`. Unload: the client's `DriverUnload` calls `WdfVersionUnbind`; the library then has no clients; the host's unload policy (record 0047, section "Unload rule") unloads the library driver once its last client has gone and `ZwUnloadDriver` is asked for it (it is refused with an access-denied status when the policy cannot establish a safe rundown), and `wdfldr.sys` stays resident as a dependency library (`DllUnload` is not called: the linker has no unbind and rundown contract for libraries, a limit of the host that records 0047 and 0048 already state). A second client of the same major version binds the library already loaded.

### 5.4 Version binding

KMDF's indices are append-only: one major-1 runtime serves clients of the lower minors (section 8 reads a 1.9 client on the 1.11 runtime). The user's vendor package decides which version is placed; the host binds whatever `Versions\1` names.

## 6. Names and their NT systems: the table kept as data

The audit's per-name table, for the 1.9 and the 1.11 runtimes and for the four vendor drivers, with each name's state on each of the four systems (system, host, missing), is `docs/testing/kmdf-nt-audit.md`; `src/qa/kmdf_nt_audit.py` re-derives it from the export catalogs when they are supplied (they are Microsoft files and are not tracked: `docs/references/README.md` gives where to fetch them).

## 7. The matrix (system x level x route x reading)

| System | WDM 6.00 level | KMDF 1.9 | KMDF 1.11 | Route | Reading (emulator) |
|---|---|---|---|---|---|
| NT 3.1 | option 2 | by name, hosted | by name, hosted | `WDMHOST.SYS` (this record) | self-test: owed; KMDF 1.9 and 1.11 test clients read (`docs/testing/kmdf-nt-readings.md`, fifth and sixth rounds); the vendor AX88179 driver: not read |
| NT 3.50 | option 2 | same | same | `WDMHOST.SYS` | same |
| NT 3.51 | option 2 | same | same | `WDMHOST.SYS` | same |
| NT 4.0 | option 2 | first (record 0071's route, hosted) | second | `WDMHOST.SYS` | self-test: owed; KMDF 1.9 and 1.11 test clients read (fifth and sixth rounds, also on two processors and from a user thread); the vendor AX88179 driver: not read |
| Windows 95, 98 FE, 98 SE, Me | record 0083 | the 9x lane | the 9x lane | `WINWDM.386`, `WKW120.VXD` | 9x lane |
| Windows 2000, XP x86, Server 2003 x86 | record 0087 | native for 1.9, laid by the vendor coinstaller | the user's files by section 5.2 | adopted-driver stub | record 0087 |
| XP x64, Server 2003 x64 | record 0087 | as above, x64 | as above | adopted-driver stub, x64 | record 0087 |
| Windows Vista x86 and x64 | native 6.00 | native for 1.9 and 1.11 | native: the coinstaller runs | adopted-driver stub for the Windows 7 additions | record 0087 |

The matrix is held to by the readings' ids and package hashes in `docs/testing/wdm-600-nt-readings.md`; what is not read says so there.

## 8. How it will be tested

Host (in `make check`): `htree_test` and `vercap_test` (the three-way option value, the level choice at 6.00, the mark rule, `IoIsWdmVersionAvailable` (6,0) TRUE and (6,1) FALSE at 6.00 and the default and 1.20 unchanged); `hwdm600_test` (processor masks, interrupt connection modes, version conditions over every VER_ flag, the run-time lookup rule: the nine names at each level, and guarded-mutex export requirements in `restrictedExports`); `h600gmutex_test` and `h600gmutex-mutations` (name matching, fast-mutex contract and rejection of altered implementations); `hsdpure_test` (the descriptor getter over absolute, self-relative, absent and wrong-revision descriptors); `hostctl_test` (the `600` form, `kmdf register` decisions); the fallback table check of `kmdf_nt_audit.py` against the four catalogs (every audited name resolves on each of the four systems, the kernel's own first); the build of `WDMHOST.SYS` with MSVC 6.0 and its import list; the host's own `selftest` ioctl extended for the 6.00 names (guarded mutex, processor numbers, a caller-allocated work item, `RtlIsNtDdiVersionAvailable`, `IoIsWdmVersionAvailable`, the lookup agreeing with the static resolution).

Guest, emulator readings (single QEMU readings; real-device readings only after the maintainers' word): (1) on NT 3.1, 3.50, 3.51 and 4.0, the host's self-test at the default level (the 6.00 names do not resolve; the answer is 1.10), at 1.20, and at 6.00 (every name resolves; (6,0) TRUE, (6,1) FALSE; the readings up to release 1.6 had the allowance of section 3.2, (6,1) TRUE) and a WDM 6.00 test driver (a driver importing every name of section 3.1 and calling each, reporting through the debug console) loaded by the host; `LevelsPending` left behind by a start that did not finish making the next start ignore the option; every hosted driver (one with its own `WdmLevel` and one without) seeing the chosen level at once; (2) the vendor KMDF 1.9 AX88179 build (`ax88179_178a.sys`, the rig `src/qa/kmdf2k` with the emulator `axemu`) started under the host on NT 4.0, then NT 3.51, 3.50 and 3.1, with the user's files placed and registered by section 5.2, reading its install, start, ping and unload; then the same with a KMDF 1.11 client built from the WDK 8.1 kit, and the 1.9 client on the 1.11 runtime. Each reading records the package's and the framework files' SHA-256.

The guarded-mutex probe in `src/qa/wkw600t.c` checks the four bindings,
the native-only refusals and IRQL during and after use. The NT 3.51 and
4.0 QEMU readings are in `docs/testing/nt-guarded-mutex-readings.md`.

## 9. What stays and what is owed

Stays: every default; the system's own export first; `WINWDM.SYS`, `WINWDM.386`, the NDIS layers; the vendor files untouched. Owed after this record: the readings of section 8 on each system; the exactness pass over the approximations of the table in section 3.5 (property data over the registry, the tracing and power callbacks), shared with the lane that works through the approximated rows; the cabinet extraction (question 748); Setup's wording (draft, for the maintainers' approval).

## 10. Questions

740. The 6.00 set: (a) the union of the kit's services, the Windows 7 corpus and KMDF 1.11's needs (section 3.1); (b) the 45 names of record 0083 only. Recommended (a), the one list shared with 0083 through main, the nine extras being the framework's needs. Decided by the recommended option, delegated.

741. The reported level at the option: (a) 6.00 named as `wdm.h` has it, answering 6.1 as an allowance until a Windows 7 reading; (b) 6.1 named, as Microsoft's table lists Windows 7. Recommended (a): the header is what a driver is built against and the one reading that would decide (b) is owed. Decided by the recommended option, delegated.

742. The option's form: (a) a second value of `WdmApproximate`; (b) a second setting. Recommended (a), as record 0083 has it. Decided by the recommended option, delegated.

743. When the level reaches a driver: (a) at once for every driver the host serves, the driver's own `WdmLevel` only lowering; (b) per driver by `HOSTCTL`. Recommended (a), the maintainers' rule. Decided by the recommended option, delegated.

744. Approximations: (a) exact where the NT facility allows and each remaining one named with the missing facility; (b) as the old tree had them. Recommended (a), the maintainers' rule. Decided by the recommended option, delegated.

745. Device property data: (a) over the registry (the device's and the interface's keys, values named by the key's GUID and id, the types kept); (b) not found and not supported as before. Recommended (a), part of the exactness pass of section 9. Decided by the recommended option, delegated.

746. The KMDF route on NT: (a) the framework's own files hosted by the existing dependency loader and `ZwLoadDriver`; (b) an RDC subset framework. Recommended (a), the maintainers' route. Decided by the recommended option, delegated.

747. Placing the runtime below Vista: (a) the user places the files (a HOSTCTL step registers them); (b) RDC lays them. Recommended (a): no Microsoft file in RDC's packages. Decided by the recommended option, delegated.

748. Extracting the files from a coinstaller below Vista: (a) a step of HOSTCTL that decompresses the embedded cabinets; (b) a manual step in the user documents. Recommended (a) when time allows, (b) until then; this lane ships (b). Decided by the recommended option, delegated.

749. `ZwQuerySystemInformation` module class and `ZwUnloadDriver`: (a) over the host's own module list; (b) refused by name. Recommended (a): the framework's loader needs both to bind. Decided by the recommended option, delegated.

## 11. Amendment: the extraction tool and its limit (question 748)

`HOSTCTL kmdf extract SOURCE [DESTDIR] [/FORCE]` is built (src/qa/hostctl.c, src/qa/wkwdfx/). SOURCE is a KMDF 1.9 coinstaller, whose own cabinet it decompresses, or a folder holding `wdfldr.sys` and `wdf01000.sys`. Question 748 (a) is therefore met for KMDF 1.9 only. The KMDF 1.11 coinstaller does not hold the two files as plain cabinet members: they are MSDelta patches against Windows 7's own files, inside `Windows6.1-KB2685811-x86.cab`, so no decompression of the cabinet yields them. For that coinstaller HOSTCTL writes the servicing cabinet out and ends with return code 3; no framework file is laid. Expanding the cabinet gives only the patches, so the folder form needs the two finished `.sys` images, taken from a Windows 7 or later system; the tool's message says so. The limit is stated in `docs/using/wdm-driver-host.md`. Applying the patches in the tool (a delta decompressor over the Windows 7 files, which the target does not hold below Vista) is not built; it is put to the maintainers as a question through main.

Amendment 2: the version `wdfldr.sys` is told (maintainers: "Report 5.0 to wdfldr only"). The rule of section 3.2, that the version calls report the system's real NT version, has one exception. KMDF 1.9's `wdfldr.sys` initialises its AuxKlib helper from the NT version and fails for a major version below 5, and the host's loader used to ignore the status of a dependency's `DllInitialize`. For `wdfldr.sys` alone, `PsGetVersion` (and `RtlGetVersion`, where the host supplies it) answers major 5, minor 0; every other driver, `wdf01000.sys` and the client included, keeps the real NT version. The host now also logs the status each dependency's `DllInitialize` returns (`host: <name>: DllInitialize returned <status>`), and a failing one fails the load: the module stays mapped and hidden (an initializer that failed may already have published a callback into it, so it is never freed) and the importing image reports it as found and not loaded. The readings that follow this change are in `docs/testing/kmdf-nt-readings.md`.

Amendment 3: two limits stated plainly (maintainers: "Document both"). (a) The coinstaller form of `HOSTCTL kmdf extract` needs the system's `cabinet.dll`, which Windows NT 4.0, 3.51, 3.50 and 3.1 do not have; the folder form, a folder that already holds `wdfldr.sys` and `wdf01000.sys`, works on every system and is what to use there. (b) The finished KMDF 1.11 files `wdfldr.sys` and `wdf01000.sys` come from a Windows 7 or later machine (the coinstaller's own contents are MSDelta patches); HOSTCTL does not apply them and no decoder is built. `docs/using/wdm-driver-host.md` says both.

## 12. Amendment 4 - SeExports for hosted images

**Status:** agreed after independent design review under the blanket decision.

KMDF 1.9 looks up well-known SIDs at Windows 7 SE_EXPORTS offsets. The
legacy export points to a shorter block. The NT 3.51 and 4.0 emulator
failures reach RtlLengthSid with an invalid SID pointer. The import needs
the Windows 7 offsets because the hosted image already contains them.

For a hosted ntoskrnl.exe import below NT 5.0, WDMHOST returns the address
of its own pointer variable. At first use it copies bytes 0 through
0x103 from the native block, preserving the existing SID pointers. The
new block ends at 0x194: the Windows 7 SE_EXPORTS (0x18c bytes, WDK 7.1
`ntifs.h`) and the two SID pointers Windows 8 adds after it. Past 0x104 it
holds, as Windows does: the SIDs S-1-5-11 (Authenticated Users), S-1-5-12
(Restricted) and S-1-5-7 (Anonymous Logon) at 0x104, 0x108 and 0x10c; the
privilege LUIDs 25, 26 and 27 (Undock, SyncAgent, EnableDelegation) at
0x110, 0x118 and 0x120; S-1-5-19 (Local Service) and S-1-5-20 (Network
Service) at 0x128 and 0x12c; the LUIDs 28 to 35 (ManageVolume,
Impersonate, CreateGlobal, TrustedCredManAccess, Relabel,
IncreaseWorkingSet, TimeZone, CreateSymbolicLink) at 0x130 to 0x168;
S-1-5-17 (IUser) at 0x170; the mandatory labels S-1-16-0, -4096, -8192,
-12288 and -16384 at 0x174 to 0x184; S-1-3-4 (Owner Rights) at 0x188;
S-1-15-2-1 (All Application Packages) at 0x18c and S-1-5-84-0-0-0-0-0
(User-Mode Drivers) at 0x190 (the Windows 8 tail as ReactOS's
`sdk/include/xdk/setypes.h` lays it out). The SIDs are host storage that
is never freed. On these systems the privileges 25 and above do not exist,
so a privilege check against them fails, as it would for any privilege the
caller does not hold.

What KMDF reads of the block: `wdf01000.sys` resolves an SDDL alias through
one table of entries (kind, offset, a WDM 1.20 gate flag, the two-letter
alias) and one read, `SeExports + offset` (KMDF 1.9.7600.16385, SHA-256
407284d3..., the load at VA 0x7782d of image base 0x10000, table at
0x71ed4; KMDF 1.11.9200.16384, b20f7cae..., the load at VA 0x87ae3, table at
0x8104c). An entry with the gate flag is read only when
`IoIsWdmVersionAvailable(1, 0x20)` answers TRUE, which it does for an image
told WDM 6.00. KMDF 1.9 reads at most 0x12c (LS, NS gated); KMDF 1.11 reads
0x18c (AC) and 0x190 (UD) as well, gated the same way. The block covers
every offset either reads; nothing of the block is an approximation for
these readers. A hosted image that reads a field beyond 0x194 (none is
known) would read host data. Initialization
copies the system data at the caller's IRQL and publishes the completed
block under the host lock. Native kernel clients keep the kernel's
export, as do hosted clients on NT 5.0 and later.

The target offsets are from the x86 layout of SE_EXPORTS in the WDK 7.1
ntifs.h. The four x86 NTOSKRNL.EXE images listed below each initialize
23 LUIDs at offsets 0x00 through 0xb7 and 19 SID pointers at offsets
0xb8 through 0x103. The Backup Operators pointer starts at 0x100.
The legacy SID offsets used by KMDF match the Windows 7 layout on the
inspected NT 3.1, 3.50, 3.51 and 4.0 kernels. To reproduce, disassemble each image with
objdump -d -Mintel, find the store to the SeExports export cell, and
follow the stores to the block named by its immediate operand.

| NT | SHA-256 of NTOSKRNL.EXE | Store VA | Block VA |
|---|---|---|---|
| 3.1 | 3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f | 0x801bf7df | 0x8019c298 |
| 3.50 | 53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58 | 0x801b6fb5 | 0x80196ed0 |
| 3.51 | 16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1 | 0x801b4dfb | 0x80145ce0 |
| 4.0 | 50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af | 0x801cd2bb | 0x8014d1e0 |

The host tests check the byte-for-byte prefix, every LUID, pointer cell
and SID content to 0x194. The import link test checks that
the IAT holds a data cell and skips routine wrapping. The KMDF guest
matrix in section 8 remains the runtime test.

Hosted dependency libraries such as wdfldr.sys, wdf01000.sys when loaded as a
dependency, and hidclass.sys stay pinned for the host's lifetime. The host
has no rundown contract for their imports or callbacks. The shutdown walk
sends power requests to device stacks and leaves the library mappings
resident. A mapped image reserves its name while linking, so a circular
import sees STATUS_DEVICE_BUSY. Ordinary images become visible after linking,
and dependencies become visible after initialization. The linker reports
dependency refusals with their original status and lists the unresolved
imports. Both file searches must report absence before usbd.sys can use the
host table. The host linker test checks circular imports, reuse after
initialization, and fallback after file absence.

The loader also bounds-checks, with sums that cannot wrap, the structures
it walks when it validates imports and applies relocations: the import
directory, each descriptor, the lookup and address tables, each hint and
name string (its terminating NUL inside the image) and the relocation
directory and blocks. A malformed image of that kind fails with
STATUS_INVALID_IMAGE_FORMAT before anything is read past its mapping. The
export walks (hload.c and hpure.h, reading the export directory, its name,
ordinal and address arrays and the name strings) do not have the same
mapped-span checks yet; a hosted image with a malformed export directory is
outside this claim.

These checks are a deliberate difference from NT's own loader, which is
more lenient, and apply to every image the host loads, not only the
framework: the host refuses with STATUS_INVALID_IMAGE_FORMAT an import
directory whose size ends before its null terminating descriptor (NT stops
at the first descriptor with a zero `Name` and does not look at the size),
a terminating descriptor with any nonzero field besides `Name`, and a
relocation directory with an address but no size or a size but no address,
or with a malformed block, also when the image is loaded at its preferred
base (where NT applies nothing and so reads no block). Images linked by
Microsoft's linkers, every hosted driver read so far and the KMDF pair
among them, meet these rules; a third-party image that NT would load and
this host refuses is reported with the status above in the host log. The
host has no use for a malformed structure, so it refuses rather than guess.
The release-candidate guest round covers the other hosted drivers on this
loader.

## 13. Amendment 5 - the HOSTCTL registration ledger after an interruption

**Status:** agreed under the maintainers' blanket decision (maintainers:
"Existing and future"), an independent review of the amendment with its
code agreeing; an independent review asked for it (an interrupted
`kmdf register` could only be cleared by hand, a pending entry stopped
`kmdf status`, and `kmdf trace on` changed the service key's last-write
time so that `unregister` disowned what `register` wrote). Decided by the
recommended option under the maintainers' standing instruction and recorded
as delegated, not as the maintainers' pick. When the WDM 6.00 work for NT
(this record, sections 3 to 5) and this KMDF work met, the two ledgers were
made one, again by the recommended option and recorded as delegated: the
safety rules of the WDM 6.00 work (a record is never given up silently; a
foreign write time keeps the record and reports error 13; `kmdf repair`;
`unregister` goes on past one key's error) together with the intent journal
below.

- `kmdf register` or `kmdf unregister` run again after an interrupted
  register finishes or undoes it. A key or value whose write was not
  checkpointed is adopted only when a pending SET finds the target holding
  exactly what the intent recorded, plus the values an earlier checkpoint
  already covers, and no unexpected value and no subkey. Otherwise the
  command names the key and value, says why, keeps the record and refuses
  the key with error 13; `kmdf repair` shows the key, names what HOSTCTL may
  have written and drops the record, leaving the key as it is. A write by
  someone else of exactly the recorded bytes in that window cannot be told
  from HOSTCTL's own. `kmdf trace on` and `trace off`, which can also create
  or remove owned entries, refuse a pending one the same way.
- A completed registration whose key changed afterwards (its last-write time
  is not the recorded one, or a value HOSTCTL owns no longer holds what it
  wrote) is refused the same way by `register`, `unregister` and `trace`, with
  its record kept: the tool does not guess which writer changed it.
  `unregister` goes on to the other keys, reports each failed key and
  returns the first error. That holds for every error of one key, not
  only error 13: a key it cannot open or read (access denied on a key
  with a pending change, say) keeps its record and is named, and an
  error while checking the framework's values under `Parameters` keeps
  the service, `Parameters` and `Parameters\Wdf` with their records;
  the keys that do not depend on them (the `Versions` mapping, both
  safe-mode keys, `Diagnostics`) are still cleaned. Each failed key is
  printed as `HKLM\<key>: unregister failed (<error>)` and the command
  ends with `KMDF registry operation failed (<first error>)` and exit
  code 1. A key that holds a failed key (its parent and every key above
  it, by registry path: `Parameters` and the service above a failed
  `Parameters\Wdf`, `Control\Wdf\Kmdf` and `Control\Wdf` above a failed
  `Diagnostics`) is left alone by the rest of that run's key walk: its
  values and record stay as they were when the walk reached it (the
  framework's version values, removed under their own journal before the
  walk starts, stay removed), and it is printed as `HKLM\<key>: unregister deferred because a subkey
  failed`. Pending intents are reconciled children first, so a key whose
  intent cannot be reconciled defers its parents the same way. The run
  that follows once the cause is gone (access restored, say) finds every
  record as it was and removes everything. `unregister` also never
  deletes a value of the `Wdf01000` service while the service key still
  has a subkey: a removal under a remaining subkey could not be proven
  after a stop. It keeps the values and the record, prints
  `HKLM\System\CurrentControlSet\Services\Wdf01000 still has subkeys;
  its values and record are kept.` and fails that key with error 13.
  The check counts every subkey, HOSTCTL's and the framework's
  `Parameters` included (both are removed earlier in the run, so one
  that is still there holds something else). The message goes on with
  the ways out: `If Parameters contains foreign values, remove them and
  run HOSTCTL kmdf unregister again; this can leave an empty Parameters
  that HOSTCTL does not own, which still blocks the deletion of the
  service. To leave the service as it is (this always works), delete the
  Service value under HKLM\Software\WINWDM\KmdfRegistration.`
  The first fits foreign values under `Parameters` only and may not be
  enough (the framework's cleanup needs its three version values, so an
  empty unowned `Parameters` still blocks the service deletion); for
  anything else under the service, and always, the second is the way
  out. A `repair` that keeps the record of such a service while
  `unregister` has its deletion pending prints the same ways out, or points at `unregister` when that can finish the
  deletion. Deleting the whole
  `Parameters` key (or another subkey) by hand is not named: it moves the
  service key's write time and leaves the proof stale. `repair` does not
  end the refusal (the service's write time still matches, so its record
  is kept); the host fixtures run each named way out.
  For a key that still matches, `unregister`
  removes every value HOSTCTL owns (the `Wdf01000` service's values too) and
  then the key when HOSTCTL created it and it is empty; a key HOSTCTL created
  that still holds other subkeys or values stays and is named, and its record
  goes, except for the registration scaffolding keys (no values of their
  own), whose record stays so that a later `unregister` removes them once
  they are empty.
- The framework writes its own version under its service's `Parameters`
  key each time it loads (`wdf01000.sys` writes `MajorVersion`,
  `MinorVersion` and `BuildNumber`, REG_DWORD; read in the NT 4.0 and NT 3.1
  guests with `kmdf status` before and after the client started). That moves
  the write time of `Parameters` (or, without `trace on`, the framework makes
  `Parameters` and moves the service key's), which is what left the service
  registered after `unregister` in the earlier readings (the old ledger then
  gave the key up without a word). In a service key HOSTCTL created these
  three values are the framework's state of HOSTCTL's registration: when they
  alone explain a changed write time, `register`, `trace` and `unregister`
  take the new write time as the proof, and `unregister` deletes the three
  values (and a `Parameters` key the framework made that then holds nothing)
  before the service. Any other value or subkey still keeps the record
  (error 13, `kmdf repair`). `kmdf repair` checks the framework's state
  first in the same way, with or without a pending intent: when the
  service's values are as recorded, its write time is unchanged or moved
  only by a `Parameters` key the framework made that is its only subkey
  (the rule `unregister` applies below), and `Parameters` holds exactly the
  three REG_DWORD values (beside at most HOSTCTL's own recorded trace key
  with no change pending), it keeps the records of the service and
  `Parameters` and takes the new write time as the proof, as
  `unregister` would, instead of dropping them; only a change those
  values do not explain is shown and its record dropped. When `repair`
  finishes or undoes a pending change of `Parameters\Wdf` or of
  `Parameters` (a `trace on` stopped after its intent, then the framework
  loaded and wrote its values), it checks the framework's state again
  before it judges the parent, so the parent's record is kept and its
  write time refreshed when the framework's values and the finished
  change explain it; only the ledger is written for that. An error while
  `repair` checks the framework's state (a key it cannot open or read, a
  ledger write that fails) is handled as `unregister` handles it: the
  service, `Parameters` and `Parameters\Wdf` are each printed as
  `HKLM\<key>: repair failed (<error>)` and keep their records, the other
  keys are repaired, and the command ends with `KMDF registry operation
  failed (<first error>)` and exit code 1. `repair` defers the parents of
  a key it fails on the same way (`HKLM\<key>: repair deferred because a
  subkey failed`). Another installer's identical values in a service
  key HOSTCTL created cannot be told from the framework's.
- That deletion is journaled like every other change. Before the first of
  the three values goes, `unregister` checks that the service key is still
  the one it recorded (its write time unchanged, or changed only by a
  `Parameters` key the framework made that is its only subkey and holds
  exactly the three values, the service's own values as recorded; the
  values are never deleted under a service whose record no longer matches),
  then writes a framework-delete intent into the service's record and
  flushes it. While that intent is pending, any later command that changes
  the registry (`unregister`, `repair`, `register`, `trace`) accepts a
  `Parameters` key holding any subset of the three REG_DWORD values and
  nothing else (beside HOSTCTL's own created trace key `Parameters\Wdf`
  with no change pending), or a `Parameters` key the framework made that is
  already gone; it deletes what is left of the values and the empty
  framework-made `Parameters`, flushes the system hive, refreshes the proofs
  and only then clears the intent. A foreign value, a value of another type
  or a foreign subkey keeps the intent and the records, and the command
  reports error 13; `kmdf status` shows the pending intent and writes
  nothing. The message of such a conflict names the service key, the three
  values and the one trace subkey allowed, and says what to restore or
  remove; `kmdf repair` keeps a framework-delete intent it cannot prove.
  When the service key's write time alone differs (someone wrote a
  service value again, even with the same bytes, after an interrupted
  `unregister`), no contents can prove the key again: equal bytes cannot
  tell HOSTCTL's write from another writer's, so the intent stays and
  nothing is deleted. The conflict message names the way out: after
  checking the service with `kmdf status`, delete the value `Service`
  under `HKLM\Software\WINWDM\KmdfRegistration` by hand, which gives
  up HOSTCTL's ownership of the service and leaves its key and values as
  they are.
- When the framework has loaded before `kmdf trace on` (the client started,
  then tracing turned on to look at it), `Parameters` is the framework's,
  not HOSTCTL's. On NT 3.1 and 4.0 (readings `kmdfnt4-nt31-9l-f4` and
  `kmdfnt4-nt40-9l-f4`) `wdf01000.sys` makes that key volatile when it
  writes its values, and NT refuses a stable subkey under a volatile key
  (ERROR_CHILD_MUST_BE_VOLATILE, 1021). `kmdf trace on` makes the
  service's trace key, through its journal, before it touches
  `Diagnostics\DbgPrintOn`, so here it refuses before `DbgPrintOn` is
  changed, with 1021 and a line of its own (the framework made
  `Parameters` a volatile key when it loaded; after a restart, turn tracing
  on before the framework loads). A stop anywhere in that command never
  changes `DbgPrintOn` itself: followed by the command again (refused the
  same way while `Parameters` stays volatile) or by `repair`, `DbgPrintOn`
  stays as it was before the command (absent, another writer's value, or
  HOSTCTL's own value), and followed by `unregister` it is handled as
  `unregister` always handles it (HOSTCTL's own value removed, another
  writer's value left): the prior state is never read back from a value
  the stopped command itself wrote. An ordinary `kmdf trace on` (with
  `Parameters` a stable key) keeps the same order: it sets the service's
  `Parameters\Wdf\DbgPrintOn` first, journaled, and only then
  `Diagnostics\DbgPrintOn`. When the `Diagnostics` step fails (its record
  no longer matches the key, or access is denied), the command ends with
  exit code 1 and leaves the service's trace value on, owned and recorded,
  and `Diagnostics` unchanged; `trace on` again once the cause is gone
  finishes it, `trace off` turns the service's value off and `unregister`
  removes it. `kmdf trace off` under a volatile `Parameters` with
  no trace key turns `DbgPrintOn` off as before. The trace key is not made volatile: the
  framework reads its trace settings when it loads, so a key made after it
  has loaded does nothing until its next load, and a volatile key would be
  gone by then (the next start). The
  readings show the registry unchanged by the refused `trace on`, every key
  gone after `unregister` and a second `register` and `unregister` working.
  Where the framework's `Parameters` is a stable key and holds the trace
  key HOSTCTL made (no NT system read so far; the host fixtures run it),
  `unregister` removes the trace key through the trace journal first, then
  the framework's values and the now-empty `Parameters` as above, then the
  service it registered, so a later `register` starts from a clean key.
- `kmdf status` reads the registry and the ledger and writes nothing. It
  lists pending and unproven entries, a DELETE or DROP whose target changed
  included, and for each key with values its subkeys, the values and key
  HOSTCTL owns there and whether the record still matches the key. The
  commands that change the registry refuse such an entry with the same
  names and remedy.
- The registration mutex orders HOSTCTL's own runs, not the host's
  loading: a hosted framework load already under way could make the
  framework's volatile `Parameters` between `unregister`'s count of the
  service's subkeys and its first value deletion, and the service's
  DELETE intent could then not be proven. So `register`, `unregister`,
  `trace on`, `trace off` and `repair` (not `status`, which writes
  nothing) take the host's loader admission before their first registry
  read and give it back after their last: `\\.\WDMHOST` control code
  `0x0022A43C` (`WH_IOCTL_KMDF_REGISTRY`, `METHOD_BUFFERED`,
  `FILE_WRITE_ACCESS`), a DWORD input of 1 to take it and 0 to give it
  back. The host waits up to five seconds for a load in progress to end
  (`WDMHOST is busy loading a driver or holding KMDF registry access.
  Try again.`, nothing changed), takes the same lock its own loads take,
  and holds it for that handle alone until the release or the handle's
  cleanup, so a HOSTCTL that is stopped never leaves it held; a load
  the host is asked for meanwhile waits (or, from inside a Plug and Play
  step, is answered busy as it is beside any other load). The control
  is accepted from user mode at PASSIVE_LEVEL only on a handle whose
  opener is SYSTEM or an Administrator (checked when the handle is
  opened; the device's other controls keep their access), because write
  access to the device alone could let any user stall the host's
  loading. When `\\.\WDMHOST` does not exist (the host is not running)
  the command goes on without it; a host that does not know the control
  is refused (`HOSTCTL and WDMHOST must come from the same build for
  KMDF registry changes.`), and any other failure is printed with its
  code (`Cannot open WDMHOST for KMDF registry changes (<error>).`,
  `Could not acquire WDMHOST KMDF registry access (<error>).`), each
  before any registry access. A framework load the host does not make
  (a native load on Windows 2000 or XP) or a host started after the
  command found none is not held off; for that, `unregister` finishes
  such a stranded service deletion: when the service's pending DELETE is
  applied, the service's other values are exactly as recorded, HOSTCTL
  owns nothing under it and its only subkey is a `Parameters` holding
  exactly the framework's three values, the next `unregister` replaces
  the DELETE intent with the framework-delete intent above in one ledger
  write, removes the values and `Parameters` under that journal and
  goes on with the service. `repair` in that state keeps the record and
  prints `Pending KMDF service deletion at
  HKLM\System\CurrentControlSet\Services\Wdf01000 still has subkeys. The
  record is kept.` and `Run HOSTCTL kmdf unregister to finish cleanup.`;
  with anything else under the service the same first line is followed
  by the ways out named above (for anything but foreign values under
  `Parameters`, only the second fits), and the record is kept.
- `kmdf trace on` and `kmdf trace off` hold the registration mutex. Making
  or deleting a trace subkey refreshes the proof of its parent key while the
  parent's contents still match, so `unregister` after `trace on` removes
  the trace values and keys and the service it registered. A `DbgPrintOn`
  value that was there before stays someone else's.

`src/qa/hostctl_test.c` runs register, trace on, trace off and unregister
over a fake registry whose last-write times change as NT's do (a parent's
when a subkey is made or deleted), stopped after every registry call; each
stop is followed by the same command again and by `unregister`, and
`status` is run at every stop. `src/qa/hostctl_registry_test.c` also
runs the framework's values in the three orders (trace before the
framework loads, the framework without trace, the framework before trace),
stopped at every registry call of `unregister` including each step of the
framework deletion, each stop followed by `unregister` and `register`; and
every subset of the three values and five foreign edits with the intent
pending. It also stops `trace on` at every registry call under a volatile
framework `Parameters` with each of the three earlier `DbgPrintOn`
states, each stop followed by `trace on`, `repair` and `unregister`; runs
`repair` right after the client started (HOSTCTL's own and a
framework-made `Parameters`, and a service write time moved by its
creation) and with a foreign value beside the framework's; keeps a
framework-delete intent whose service write time alone changed; and
fails one pending key's open and the `Parameters` read inside
`unregister`, the other keys still cleaned and the first error returned;
denies `Parameters\Wdf` (before and after the framework loaded) and
`Diagnostics` during the cleanup walk of `unregister`, stopped at every
registry call, each stop followed by `unregister` and `repair` once access
is back, every key then gone; stops `trace on` after its `Parameters\Wdf`
intent, lets the framework write its values and runs `repair` stopped at
every registry call (HOSTCTL's own and a framework-made `Parameters`, and
a foreign value beside the framework's); and fails the framework's
`Parameters` read and its trace key's open inside `repair`. It also makes
the framework write its volatile `Parameters` between `unregister`'s
subkey count and its first value deletion, stopped at every registry call
of the `unregister` that follows, each stop followed by `unregister` and
`repair` (and the same with a foreign value under `Parameters`, which keeps
the refusal); checks that every command but `status` takes the host's
admission before its first registry read and gives it back on every way
out, goes on without a host and refuses an older one; runs the refusal
under a foreign `Parameters` value through `repair` and `unregister` and
then each way out the message names; and prints `repair failed` only for
keys still blocked after `repair` checks the framework again.
`src/qa/host_kmdf_hold_test.py` builds the host's admission code against
stubs: the opener check, the wait and its timeout, one holder per handle,
release, cleanup and the wake of waiting reloads. The fifth-round readings did not show the
service cleanup this amendment claimed: the `Wdf01000` service key and its
values stayed after `unregister` (the framework's version values had moved
the write time of `Parameters`, see above). The sixth-round readings
(`docs/testing/kmdf-nt-readings.md`) take `status` before `register` and judge
every key `register` and `trace on` write, the service key itself included:
on NT 3.1, 3.50, 3.51 and 4.0 each is absent after `unregister`, as before
`register`, and `unregister` reports nothing.

## 14. Amendment 6 - sscanf_s for Windows 7 drivers

**Status:** proposed; agreed under the maintainers' blanket decision (maintainers: "Existing and future") once an independent review of the amendment with its code agrees.

**The need.** The Windows 7 Wi-Fi driver of the TP-Link Archer T2UB Nano, `rtwlanu.sys` 1030.44 (Realtek RTL8821CU; the x86 image's SHA-256 `2939cea2d2041c9b82fbe34463ecd061a9a828609363ac2f097f31b85cd891d0`), imports one `ntoskrnl.exe` name that Windows XP lacks and that no table of rdc-winwdm served: `sscanf_s`. Its x64 image imports it too. The x86 image calls it once, through its import thunk at VA `0x48472`, from VA `0x169ef`: `sscanf_s(p, "%x", &value)` with the format at VA `0x38a46a`, cdecl (the caller takes its 12 bytes back with `add esp, 0Ch`), inside a loop over a buffer of comma-separated hex bytes. The loop skips CR, LF, space, TAB and comma, keeps the low byte of `value` when the call returns 1, moves to the next comma with `strchr`, and otherwise steps one character on. The tracked export catalogs of Windows 2000, XP, Server 2003 and Vista (`scripts/imports/systems`) hold no `sscanf_s`; Windows 7's kernel exports it.

**What changes.** One form, `src/kernel/wdmscanf.h`, written once and included by both tables:

- `WhWdm600Exports` (`src/host/hwdm600.c`) gains the row `sscanf_s`: `WDMHOST.SYS` on NT 3.1 to 4.0 supplies it at the 6.00 level, as every other row of section 3.1.
- `Wk600Exports` (`src/kernel/wdm600.c`) gains it too. That table is the one the XP, Server 2003 and Vista stubs bind after the system's own export and their NT backend's (record 0088: `w120/wkw600stub.c` reads it last); `WhWdm600Exports` belongs to `WDMHOST.SYS` alone, so without this row no route serves the name on XP. The same table serves the Windows 95 VMM backend and the 98-family tier of `WKW120.SYS`. It is cheap and safe there: the form uses no backend primitive, allocates nothing and runs at any IRQL at which the caller's buffers are resident; and the 98-family list must equal this table (`installer/wkw120list.py`, `native600`), so the name is added to `src/installer/wkw120list-600.txt`. Its 98-family detector follows the 25 KMDF detectors, which keep 284 to 308 (number 309, `WKD00309.SYS`; `LATE_600` in `wkw120list.py` and the checks in its selftest and `mkdetect.py`, which hold the exact numbers), so that no existing detector moves.
- The lists: `src/w120/wkw600names.txt` (now 99 names; record 0088, section 2), `src/qa/infconv/drvnames.h` (regenerated by `installer/mkdrvnames.py`: `VVVV--VVV--`, the columns every other 6.00 name has), `src/qa/native_surface.py` (89 services and the three version forms), and the counts of `wdm600_test`. `docs/testing/wdm-600-surface/win7-delta.csv` is a measurement of the WDK 7.1 libraries against that kit's `wdm.h` and is not changed: this name comes in by a driver's need, not by that measure.

**The subset.** White space, literal characters and `%%`; the conversions `d i o u x X p n c s [`; the suppressor `*`; a field width; the size prefixes `h`, `l`, `ll`, `I`, `I32` and `I64`. `%c`, `%s` and `%[` take a buffer and its size in characters (the `_s` rule); a field that does not fit stores an empty string and stops the scan. Any other conversion (floating point, the wide forms `C S lc ls`, `hh`, `j`, `z`, `t`, `L`, `w`, positional arguments, a scan set left open, a size prefix on `%c`, `%s`, `%[` or `%p`) stops the scan as a failed field would. No locale (bytes; the C locale's white space), no floating point, no allocation, a fixed 32-byte scan set and 64-bit numbers kept as two 32-bit halves, so that no compiler helper (`_allmul`, `_allshl`) is called from an image that has none.

**The return values** follow a reading of `sscanf_s` in user mode on Windows 11 x64: `ntdll.dll` 10.0.26100.9974 (SHA-256 `a0f81bf5c610c0ff0a550adc020a58446f214790c748057bb575042e972e6a34`) and `msvcrt.dll` 7.0.26100.9711 (SHA-256 `fc1447db4e4814cbcb002179a8003a41f383fc417879f628727043cab8c25093`), 208 cases, the two agreeing but for the floating point and wide forms, which `msvcrt.dll` implements and `ntdll.dll` does not. A field that fails at the end of the input before any field matched gives -1 (EOF), a suppressed field or `%n` counting as matched; any other failure gives the number of fields assigned so far. Numbers wrap modulo the width of the target and do not saturate (`"99999999999"` by `%d` gives 1 and `0x4876e7ff`; `"100000000"` by `%x` gives 1 and 0). `0x` is a prefix and not a digit for `%x` and `%i` (`"0x"` by `%x` gives -1, `"0xg"` 0, `"0"` 1); `%p` takes no prefix (`"0x"` by `%p` gives 1 and stores 0, and `"0x10"` by `%p%n` stores 0 and counts one character). The `ntdll.dll` answers are the expected rows of the host test (`src/qa/wdmscanf_rows.inc`). The form departs from them on purpose in four ways, each refusing rather than guessing: a zero-size buffer is not written (the run time clears its first byte); `hh` is refused (the run time stores a full int for it); a scan set left open is refused (the run time reads past the end of the format); a null target stops the scan before anything is stored.

**How it is tested.** Host: `src/qa/wdmscanf_test.c` (built 32-bit in `make check`) runs every reference row with a nonzero canary over the whole of each target's slot past its size, a case with the input's and the format's NUL on the last byte before an inaccessible page, the call pattern of `rtwlanu.sys` over a buffer of hex bytes, the bounds of the buffer forms (a width above the size included), null input, format and targets, and the refusals; `wdm600_test` calls the `Wk600Exports` row through a cdecl pointer with the driver's call and checks it is not given below 6.00; `wkw120list.py` and `mkdetect.py` selftests hold the detector placement; `native_surface.py verify` and `wdm_level_surface.py levelcheck` hold the counts. Guest: the host's self-test at 6.00 resolves every row of `WhWdm600Exports`, this one included (section 8); a reading of `rtwlanu.sys` itself on XP is owed and is the Wi-Fi lane's.

## 15. Amendment 7 - WDM 6.00 in Setup on NT 3.1 to 4.0

Draft wording for the maintainers.

NT3 Setup and DESKTOP Setup on NT 4.0 offer WDM 6.00 as an approximate
level with the same opt-in as 1.20. Enable the option on the NT3 Components
page or the DESKTOP Reported levels page. In unattended Setup use
`/WDM120 /WDM=6.00` (the shorter `6.0` is also accepted). The host's
`WdmMaxLevel` ceilings cover 1.0 through 1.20 (section 3). Setup selects
6.00 through `WdmApproximate` = 2, as `HOSTCTL wdm120 600` does, and
clears any effective WDM ceiling. NT3 Setup stages the choice for HOSTCTL
to apply when creating the service. DESKTOP writes it to the kit's
service.

Setup refuses a transition to 6.00 before changing the installation if
WDMHOST is registered independently or the installed files cannot supply
6.00. DESKTOP records `Wdm600Files` when it installs the capable host.
Before a maintenance transition it verifies the service image against the
installed kit copy associated with that mark. Ordinary maintenance that
keeps 6.00 skips the image check. An explicit 6.00 request also repairs an
effective `WdmMaxLevel` left over when 6.00 is already selected. A zero
value already means there is no ceiling. Setup checks that it cleared the
old ceiling and restores it if saving the opt-in fails.

The Windows 2000 choice is greyed. Windows 95, 98 and Me keep the 6.00
choice of record 0083.

## 16. Amendment 8 - the secure run-time routines and the performance counter library for Windows 7 drivers

**Status:** proposed; agreed under the maintainers' blanket decision (maintainers: "Existing and future") once an independent review of the amendment with its code agrees.

**The need.** Windows 7 Wi-Fi miniports import `ntoskrnl.exe` names that Windows 7's kernel exports and that no kernel below it does, and that no table of rdc-winwdm served: the Intel Wireless 8260 and 8265 driver 19.10.19.2 (`NETwsn04.sys` x86, SHA-256 prefix `c53b4d6c66`, and `NETwsw04.sys` x64, `8cd6c71e50`) imports `memcpy_s`, `sprintf_s`, `strcat_s`, `strcpy_s`, `strncpy_s`, `PcwRegister`, `PcwUnregister`, `PcwCreateInstance` and `PcwCloseInstance`; the Qualcomm Atheros QCA9377 driver 11.0.0.779 (`Qcamain7x86.sys`, `d2246651f3`; `Qcamain7x64.sys`, `2488869e23`) imports `memcpy_s`, `sprintf_s`, `strncpy_s` and `strnlen`. The export catalogs of Windows 2000, XP, Server 2003 and Vista (`scripts/imports/systems`) hold none of the ten.

**What changes.** Two forms, each written once in a header and included by both 6.00 tables, as amendment 6's `sscanf_s`:

- `src/kernel/wdmcrts.h`: `memcpy_s`, `strcpy_s`, `strcat_s`, `strncpy_s`, `strnlen` and `sprintf_s`.
- `src/kernel/wdmpcw.h`: `PcwRegister`, `PcwUnregister`, `PcwCreateInstance` and `PcwCloseInstance`, over primitives the includer names (nonpaged allocation and a spin lock).
- `src/kernel/wdm7rt.h` gives the exported forms, cdecl for the run-time routines (the WDK 7.1 `inc/crt` headers declare them `__cdecl`) and `NTAPI` for the Pcw routines (WDK 7.1 `wdm.h`). `Wk600Exports` (`src/kernel/wdm600.c`, over `WkSvcAllocate` and `WkSvcLock`) and `WhWdm600Exports` (`src/host/hwdm600.c`, over the host's nonpaged pool and its compatibility lock) gain the ten rows. So the names reach every route that reads those tables: `WDMHOST.SYS` on NT 3.1 to 4.0, the Windows 95 VMM backend, the 98-family tier of `WKW120.SYS`, the 2000 stub, the XP, Server 2003 and Vista stubs of record 0088, and route C's kernel resolver (`src/ndis/wkn6xp2.c`, `src/ndis/wkn6w600.c`). Vista's route D is not built in this release; the stubs read the same table there.
- The lists: `src/installer/wkw120list-600.txt` (the 98-family list must equal the table), `src/w120/wkw600names.txt` (now 109 names), `src/qa/infconv/drvnames.h` (regenerated by `installer/mkdrvnames.py`: `VVVV--VVV--`, the columns every other 6.00 name has), `src/qa/native_surface.py` (99 services and the three version forms) and the counts of `wdm600_test`. The ten 98-family detectors follow the record 0090 forms (`TAIL_600` in `installer/wkw120list.py`, the check in `installer/mkdetect.py`), so that no existing detector moves. The four Pcw names are in a group `docs/testing/wdm-600-surface/win7-delta.csv` excludes ("performance counters"); they come in by a driver's need, named in `NEED_600`, and that measurement is not changed.

**The run-time routines.** Each follows the C run time's own algorithm for it as the Windows C run-time reference documents it, the checks in its order, its results (0, `EINVAL` 22, `ERANGE` 34, `STRUNCATE` 80) and its resets. Kernel mode has no invalid-parameter handler: the result is returned and nothing else happens.

- `memcpy_s(dest, size, src, count)`: a zero count succeeds whatever the pointers; a null destination is `EINVAL`; a null source or a destination shorter than the count zeroes the whole destination and is `EINVAL` or `ERANGE`.
- `strcpy_s(dest, size, src)`: a null destination or a zero size is `EINVAL`, nothing written; a null source clears the first byte, `EINVAL`; a source that does not fit with its terminator is copied until the room is used, then the first byte is cleared, `ERANGE` (the bytes already copied stay, as the run time leaves them).
- `strcat_s`: the same checks; a destination with no terminator inside its size is `EINVAL` and cleared; a result that does not fit is `ERANGE` and cleared.
- `strncpy_s(dest, size, src, count)`: `(NULL, 0, any, 0)` succeeds; a zero count clears the destination and succeeds; `_TRUNCATE` copies what fits and gives `STRUNCATE` when the source was cut; otherwise a copy that does not fit with its terminator is `ERANGE` and cleared.
- `strnlen`: the count of characters before the terminator, at most the bound; the string is not tested for null, as the run time does not test it.
- `sprintf_s(buffer, size, format, ...)`: a null format, then a null buffer or a zero size, give -1 with the buffer untouched; a `%n` conversion (which the secure formatters refuse) or an output that does not fit with its terminator clears the first byte and gives -1; otherwise the count of characters written. The conversions are the layer's kernel formatter (`src/kernel/wdmfmt.h`) in its XP form, the form row-tested against XP's `ntoskrnl.exe` (`qa/wdmfmt_xp_test.c`). Unlike the kernel's own XP-form formatter, `%lld`, `%llu` and `%llx` read 64-bit arguments as Windows 7's run time does. It has no code page: wide text above 0x7f prints `?`, where Windows 7 converts it through the system's code page. Its 64-bit division by the base is made of 16-bit steps on 32-bit halves (`WK_FMT_DIVREM`, a hook `wdmfmt.h` gains, its default unchanged), so that no compiler helper and no `hmathc` routine is linked into an image that has none (the WKS600 stubs).

The copies are byte loops, so no image gains an import of `memcpy` or `memmove`. None allocates or calls out of its header but the formatter; each may be called at any IRQL at which the caller's buffers are resident.

**The performance counter library.** On Windows 7 a counter set's registration and instances are read only when a consumer (the performance library) enumerates or collects them: the provider's callback is invoked then, and the instances' data blocks are read then, at no other time. Windows 95 to Vista here have no performance-counter consumer of Windows 7's kind. The forms therefore keep a real registration table that nothing reads: what a Windows 7 machine does when nothing reads the counter set.

- `PcwRegister`: `STATUS_INVALID_PARAMETER_2` for a `Version` other than `PCW_VERSION_1` (0x100) or a `Name` whose `Length` is 0 or odd, as documented; `STATUS_NO_MEMORY` when the registration cannot be allocated; otherwise `STATUS_SUCCESS`, the input captured as documented (the form keeps the number of data blocks the counters use and each block's least size, the end of the last counter in it).
- `PcwCreateInstance`: `STATUS_INVALID_PARAMETER_4` for a `Count` smaller than the registration's number of blocks, `STATUS_INVALID_BUFFER_SIZE` for a block shorter than a counter's `Offset` + `Size` in it, as documented; `STATUS_NO_MEMORY`; otherwise `STATUS_SUCCESS`, the instance recorded under its registration.
- `PcwCloseInstance` releases the instance. `PcwUnregister` releases the registration and the instances still open under it: the documentation says an instance's blocks stay in use until `PcwCloseInstance` or `PcwUnregister`.
- No callback is ever invoked and no data block is ever read.

The departures, each refusing rather than faulting, are recorded in `docs/using/approximate-apis.md`: a null pointer argument where Windows would fault is refused with `STATUS_INVALID_PARAMETER_n` for that argument; a handle the table does not hold, given to `PcwCloseInstance` or `PcwUnregister`, is ignored; `STATUS_INTEGER_OVERFLOW` (documented for more counters than the maximum, a maximum the documentation does not give) is never returned, since the capture's size cannot overflow (at most 65536 blocks); a `Count` larger than the registration's block count is accepted. A registration name with a null buffer is refused. `PcwAddInstance`, which a provider calls only inside its callback with the callback's buffer, is not served: no surveyed image imports it and no such buffer can exist.

*Why not a failure* (question 1055). A documented failure code (for example `STATUS_NO_MEMORY`) from `PcwRegister` was weighed. It is not what Windows 7 answers to a valid registration, and it would put the driver on a path its vendor did not take: a static reading of the Intel image shows why. `NETwsn04.sys` calls `PcwRegister` at VA `0x643d22` with `Version` 0x100, two counters in one block and no callback, and ignores the result; `PcwCreateInstance` at `0x676024` over its adapter block (`Count` 1, 0x2238 bytes), its result also ignored; at halt `PcwCloseInstance` (`0x6443bb`) and `PcwUnregister` (`0x6443c6`), unconditionally. The x64 image does the same (`0x1402e9b1b`; `0x1402ea37f`, `0x1402ea38b`). After a failure it would hand whatever the out-pointers hold to the other three.

**How it is tested.** Host: `src/qa/wdmcrts_test.c`, built 32-bit and 64-bit in `make check`, runs each run-time routine's checks, results and resets, the formatter's 64-bit values and its division against the host's, the `%n` refusal, and the Pcw routines' documented results, the refusals, the Intel image's sequence, the release of every allocation (a live count) and the lock's balance; `wdm600_test` calls the ten `Wk600Exports` rows through their calling conventions with the Intel sequence over the backend's allocation, checks a failed allocation and checks none is given below 6.00; `wkw120list.py` and `mkdetect.py` selftests hold the detector placement; `native_surface.py verify` and `wdm_level_surface.py levelcheck` hold the counts. Guest: the NDIS 6 exerciser of the test plan calls each name on every route; a reading of the Intel or Qualcomm image itself is not owed by this amendment.
