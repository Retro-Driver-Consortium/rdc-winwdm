# 0042 - The WDM 1.20 opt-in on Windows 95 and beside the system's own WDM on Windows 98, 98 Second Edition, Millennium Edition and 2000

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Questions 512 to 519.

**Roadmap:** task 1.5 (WDM 1.20).

## 1. What this record is

The maintainers answered that WDM 1.20 is reported by a user's opt-in, with approximations of what is not exact, on every host of release 1 that does not have it exactly: on NT 3.1 to 4.0 (design record 0040, section 5.1, answers 1 and 2, built as section 5.2's option), on Windows 95 (the same record, section 5.1, answer 4) and on Windows 98, 98 Second Edition, Millennium Edition and 2000 (design record 0041, question 508). By default each keeps its own level: `WINWDM.386` 1.0 on Windows 95, the system's own 1.0, 1.0, 1.05 and 1.10 on the four. Opting in supplies the names that are partial or not supplied there, under approximations, and reports 1.20; the option's text says they are approximate.

Record 0040, section 5.2, designed and built the NT option. This record designs the two that answer 4 and question 508 left open: the option on Windows 95 (section 3) and the option on the four systems with a WDM of their own (section 4), with the approximation of each name, the settings, the setup and the tests. It changes nothing by default: without the option every system reports and supplies what records 0006, 0039, 0040 and 0041 have.

## 2. What it rests on

- **The NT option** (record 0040, section 5.2): `WdmApproximate`, a REG_DWORD, 1 to opt in, any other value or form ignored and logged by the shared rule `WkVerCapOptIn` (`src/include/wkvercap.h`); what is implemented chosen by the option and `WdmMaxLevel` staying a ceiling that only lowers (record 0006, section 13.4, rule 1); the mark `LevelsPending` written before the option takes effect, a mark found ignoring it for that start; the approximations in a table read only with the option; the readiness gate's `option` value; the installers keeping the choice in the kit's settings, REG_DWORD `WdmApproximate` = 1 under `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`.
- **The VMM's level and its setting:** `WK_WDM_IMPLEMENTED` (`src/kernel/vxd_host.h`, 0x100), lowered by `[WINWDM] WdmMaxLevel=` in `SYSTEM.INI`, read at `Device_Init` by `WkPlat31ReadCaps` (`src/kernel/vxd_plat31.c`) through `WkVerCapFromText`; `WkIoSetReportedLevel` (`src/kernel/vxd_hio.c`) never above `WK_WDM_IMPLEMENTED`.
- **The VMM's rows not exact** (`docs/testing/wdm-120-surface/wdm120-state.csv`): partial `CmRegisterCallback`, `CmUnRegisterCallback`, `ExAllocatePoolWithTagPriority`, `IoGetInitialStack`, `IoGetStackLimits`, `KeQueryRuntimeThread`, `RtlHashUnicodeString`, `RtlValidRelativeSecurityDescriptor`, `RtlValidSecurityDescriptor`, `ZwSetInformationFile`; missing `ExIsProcessorFeaturePresent`, `ExLocalTimeToSystemTime`, `ExSystemTimeToLocalTime`.
- **The supplement** (records 0039 and 0041): `WKW120.SYS`, registered on the 98 family by `WKW120.VXD` for the names detected absent, never over a system name; on 2000 bound by the stubs `WKW120L.SYS` and `WKW120U.SYS` for an adopted driver. `docs/testing/wdm-120-surface/native.csv` gives each absent name's state on each system; the names recorded `none` are 50 on 98 first edition, 46 on Second Edition and Millennium Edition, 26 on 2000 (0041, section 9).
- **What the probe read** (record 0039, section 2): on the 98 family a table registered later wins over the system's for the same name, so the supplement can register a name over the system's; and `NTKERN.VXD`'s tables are in by a static VxD's `Device_Init` at `UNDEFINED_INIT_ORDER`.

**Not read:** no guest for this record. Each fact owed to a guest is named.

## 3. Windows 95 (`WINWDM.386`)

### 3.1 The setting (question 512)

`[WINWDM] WdmApproximate=1` in `SYSTEM.INI`, beside `WdmMaxLevel`, read once at `Device_Init` by `WkPlat31ReadCaps`: `1` opts in; no entry and `0` are the default; any other text is ignored and logged. The parser is a new pure text form for profile values, `WkVerCapOptInIni` (`src/include/wkvercap.h`), apart from `WkVerCapOptInText`, which keeps `HOSTCTL`'s `on` and `off`; `vercap_test` tells the two apart. The VMM image serves Windows 3.x too; there the entry is ignored with a log line, Windows 3.x's WDM 1.20 being release 2 (question 420's answer).

### 3.2 The level

A second constant, `WK_WDM_IMPLEMENTED_OPTED` (`vxd_host.h`), 0x120; `WkPlat31WdmImplemented(optedIn)`, pure, gives it with the option and `WK_WDM_IMPLEMENTED` without, and takes `WK_WDM_IMPLEMENTED`'s place as the `implemented` argument of `WkVerCapFromText` and as `WkIoSetReportedLevel`'s ceiling. `WdmMaxLevel` stays a ceiling: with the option, 1.10 and 1.0 lower 1.20; without it, 1.20 is above what is implemented and is ignored with the log's line, as today.

### 3.3 Recovery without a mark (question 513)

The NT host's mark exists because a start that fails under the option would repeat with no way in but the registry. On Windows 95 the setting is a line of `SYSTEM.INI`, which the user can take out at the start menu's "Command prompt only" with any editor, and the VMM has no level mark today. So the option on Windows 95 has no mark; the user documents say how to take the line out.

### 3.4 What the option supplies

Without the option the three missing names are in no table, so an image importing one is refused naming it, as today. With it, the loader's resolver (`src/kernel/vxd_loader.c`) reads one more table, `WkApproximateExports`, after the stage-2 tables, holding:

- **`ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime`:** the identity. The VMM backend's system time is the CMOS clock's, which Windows 95 keeps in local time (`readBootTime`, `vxd_plat.c`; record 0040, section 3.1), so a time the backend gave converts to itself; a UTC time from elsewhere is off by the bias. Approximate, the exact form (record 0040, section 3.1) being release 2.
- **`ExIsProcessorFeaturePresent`:** the driver host's form (`src/host/hkernel2.c`) moved to the shared `src/kernel/wdmcpu.c` that record 0040, section 3.3, designs, for both backends: CPUID, the SSE forms also by CR4's bit, PAE by CR4, 3DNow by the extended leaf; `PF_FLOATING_POINT_PRECISION_ERRATA` FALSE, the division test being release 2 (answer 4). Approximate for that one feature only.

The ten partial names are supplied with or without the option, as now (record 0040, section 5.1, answer 2), and count toward 1.20 only with it.

### 3.5 The gate

Each VMM row not `exact` gets `option` in `wdm120-state.csv`'s `VMM approved` column. `levelcheck` (`src/qa/wdm_level_surface.py`) reads `WK_WDM_IMPLEMENTED_OPTED` as it reads the host's opted constant: it passes the constant at 0x120 only if the surface check passes over the opted-in VMM export set (the tables and `WkApproximateExports`) and every VMM row is `exact` or carries `option`; `WK_WDM_IMPLEMENTED` at 0x120 still needs every row `exact`.

### 3.6 Setup and afterwards (question 514)

The Explorer installer (`src/installer/desktop.nsi`) offers its unselected section `Report WDM 1.20 (approximate)` on Windows 95 as on NT 4.0. On Windows 95 the section writes `WdmApproximate=1` into `SYSTEM.INI`'s `[WINWDM]` section and records `WdmApproximate` = 1 in the kit's settings key; the uninstaller takes the `SYSTEM.INI` entry out only when the kit's key records that Setup wrote it, then removes the key as now. `HOSTCTL` is a tool of the NT host; on Windows 95 the documents say to edit `SYSTEM.INI`. Draft text for the maintainers' approval, the section on Windows 95: "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On Windows 95 some WDM 1.20 services are approximations: the time conversions take the system time as local time, one processor feature is not tested, and some others are limited. Leave this off unless a driver needs WDM 1.20. You can change it later in SYSTEM.INI, [WINWDM] WdmApproximate."

### 3.7 Tests

`vmm_plat31_test` (or the suite that holds `WkPlat31ReadCaps`): the entry `1`, absent, `0`, other text, on Windows 95 and on Windows 3.x; `WkPlat31WdmImplemented` with and without; `WdmMaxLevel` 1.20, 1.10 and 1.0 with and without. The resolver over the approximation table with and without the option (the suite that holds `vxd_loader.c`'s resolver). `wdmcpu.c`'s CPUID and CR4 answers over a fake `cpuid` and CR4 on both backends' suites. `levelcheck`'s selftest: the opted VMM constant passing with `option` rows and failing with a row not marked. `check_nsis.py`: the section's code writing the `SYSTEM.INI` entry on Windows 95 and the uninstaller taking it out only under the kit's record. Altered copies for each rule.

## 4. Windows 98, 98 Second Edition, Millennium Edition and 2000

### 4.1 The setting (question 515)

One place on all four, the place the installers already keep the NT choice: REG_DWORD `WdmApproximate` = 1 under `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`, its forms taken by `WkVerCapOptIn`. On the 98 family `WKW120.VXD` reads it at `Device_Init` by the VMM's registry services (`_RegOpenKey`, `_RegQueryValueEx`), which `WINWDM.386` already calls at that point; on 2000 the stub reads it in `DriverEntry` by `RtlQueryRegistryValues` with `RTL_REGISTRY_ABSOLUTE`. Each gives it to the supplement by a fourth private export, `VOID __stdcall WkW120SetOptions(ULONG)`, called before `WkW120Initialize`; the first initialization fixes it for the life of the system, a later call being ignored (the once-guard, record 0039, section 3.5).

### 4.2 The level: `IoIsWdmVersionAvailable` (question 516)

The supplement's `IoIsWdmVersionAvailable` answers TRUE for major 1 and a minor up to 0x20 with the option, and without it gives the system's own answer, by its common import of the system's name (record 0039, section 6).

- **On the 98 family** the system's name is bound by default, never replaced (record 0039, section 3.6). With the option the VxD registers the supplement's `IoIsWdmVersionAvailable` under `ntoskrnl.exe` in a table of its own after every other table of its own, so that the later table wins (section 2): the one name of the system's that the supplement replaces, and only with the option. Without the option it is in no list.
- **On 2000** the name is already in the stub's override list (record 0039, section 3.4); its answer follows the option.
- **The lookup agrees with the bind.** Record 0039, section 3.4's empty override list on the 98 family is the default. With the option, and only once the VxD has registered that table, `MmGetSystemRoutineAddress` answers `IoIsWdmVersionAvailable` with the supplement's before its native table, so that a static import and a lookup at run time get the same answer; the VxD passes it in the registered array (section 4.9) and the supplement takes it as the override for that name alone. Test: the static answer and the lookup's together, with and without the option, and with that table's registration failing.

A driver loaded before the VxD registers keeps the system's answer, as for every name (record 0039, section 3.5, "Order").

### 4.3 What the option supplies (question 517)

The names recorded `none` on a system get the approximations of section 4.4, supplied only with the option:

- **On the 98 family** they join the VxD's lists with a flag `option`: detected like every listed name (each with its detector image, so the images grow from 75 by the names recorded `none` on any 98-family system), registered only with the option and only where detected absent. A name held by a reading (question 502's six, and `IoReleaseRemoveLockAndWaitEx` on Second Edition and Millennium Edition, section 4.4) stays held with the option: detected, not registered, until its reading is recorded. A name the default already supplies exactly on a system (`IoReleaseRemoveLockAndWaitEx` on 98 first edition, with its three partners) keeps its default form there.
- **On 2000** they join the supplement's table (the third step of record 0039, section 3.4's order) only with the option in force for that load of the supplement (section 4.1).
- **The installer and the binder on 2000** (record 0041, section 5): without the option in force, adoption is refused for every import recorded `none` on 2000, as by default; with it, adoption is refused only for an import outside the opted-in binding set (section 4.6). The binder refuses at load any import its table does not carry for that load: a driver adopted with the option and loaded after the option was turned off, or ignored by the mark, fails its load naming the import, as by default.
- **The lookup:** `MmGetSystemRoutineAddress` answers them as it answers the supplement's other names, on the 98 family only where registered (the array of section 4.9).

The partial names are bound with or without the option (record 0041, section 9).

### 4.4 The approximations

Each is declared approximate where it is written (`src/kernel/wkw120opt.c`), and each is named with its limit in the user documents. On the systems in brackets where the name is recorded `none`:

- **Executive resources** (98 family), each with `Wait` FALSE kept (an acquire that would wait answers FALSE at once):
  - `ExAcquireSharedStarveExclusive` by `ExAcquireResourceSharedLite`. The contract admits another shared owner even past a waiting exclusive owner; the substitute waits behind that waiter, so a caller that holds what the exclusive waiter needs deadlocks where XP would not.
  - `ExAcquireSharedWaitForExclusive` by `ExAcquireResourceSharedLite`. It waits behind exclusive waiters as the contract does, but a recursive shared acquisition by a thread already holding the resource shared is admitted by the substitute where the contract makes it wait behind an exclusive waiter.
  - `ExReleaseResourceForThreadLite` by `ExReleaseResourceLite`: right only when the thread named is the current one; a release for another thread (an owner transferred by `ExSetResourceOwnerPointer`) is not supported and is logged.
  - `ExSetResourceOwnerPointer` doing nothing: the owner stays the acquiring thread, so a release from another thread, which XP allows after this call, is not supported.
  - `ExConvertExclusiveToSharedLite` by `ExReleaseResourceLite` and then `ExAcquireResourceSharedLite` with `Wait` TRUE: the ownership is not kept unbroken, and another thread can take the resource exclusively between the two.
  Host tests: contention with an exclusive waiter, recursive shared ownership, a release from another thread logged.
- **Time** (98 family): `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime` by a bias read once, at `WkW120Initialize` (PASSIVE_LEVEL), from the registry's `ActiveTimeBias` (`System\CurrentControlSet\Control\TimeZoneInformation`, a REG_DWORD taken as a signed count of minutes, local time = UTC - bias) by `RtlQueryRegistryValues`, and kept in resident data; the conversions are arithmetic only, at any IRQL (the contract's). A missing or malformed value is a bias of 0, logged. The system time is taken as UTC (record 0041, question 505, (b)); wrong by the bias if `NTKERN.VXD`'s system time is local, and stale after a change of time zone or of daylight saving time until the next start: limits stated, a guest reading owed. Host test: both conversions with a positive, a negative and a missing bias, called with no registry access.
- **Stacks** (98 family): `IoGetStackLimits` and `IoGetInitialStack` give the 4 KB page that holds the stack pointer at the call: the bottom its start, the top its end. No measured bound of `NTKERN.VXD`'s stacks exists, so the answer claims no more than the page the caller is on: a caller that estimates its remaining stack (`IoGetRemainingStackSize`) is told less than it has, which makes it refuse or defer work it could have done, never overrun; a pointer test against the bounds says a pointer elsewhere on the real stack is outside it; and `IoGetInitialStack` changes when a later call is on another page. Host test: several stack pointers, at and across page boundaries.
- **Threads** (98 family; `KeAreApcsDisabled` and `KeQueryRuntimeThread` on 2000 too): `KeAreApcsDisabled` TRUE at APC_LEVEL or above and FALSE below, a critical region not seen; `KeEnterCriticalRegion`, `KeLeaveCriticalRegion` (98 first edition) doing nothing; `KeQueryPriorityThread` by a set and a restore through `KeSetPriorityThread`, two steps; `KeQueryRuntimeThread` answering 0 and 0.
- **Interrupt lock** (98 family): `KeAcquireInterruptSpinLock` raises to HIGH_LEVEL by `KeRaiseIrql`, above every interrupt's synchronize level, reads the interrupt flag of EFLAGS as it found it, masks interrupts, and returns the old IRQL with that flag in its top bit (an IRQL is at most 31, so bit 7 of the KIRQL is free; the contract has the caller give the value back unchanged). `KeReleaseInterruptSpinLock` restores the flag as found (interrupts stay masked if they were) and lowers to the IRQL in the low bits. Nesting, of the same or another interrupt's lock, needs no storage. Stronger than the interrupt's own lock: every interrupt waits, not only that one. Host tests: nested acquisitions released in order, an acquisition entered with interrupts already masked, the IRQL restored.
- **Remove lock** (Second Edition, Millennium Edition): `IoReleaseRemoveLockAndWaitEx` over the Millennium Edition's declared fields (`Removed`, `IoCount`, `RemoveEvent`; `inc/win_me/wdm.h`, 10199): the caller's acquisition released once by the system's `IoReleaseRemoveLockEx` with the caller's tag; then `Removed` set, the initial count taken away by an interlocked decrement of `IoCount`, and, if that leaves it above zero, a wait on `RemoveEvent`, which the system's release sets when the count reaches zero. That the initial count is one and that the system's release sets `RemoveEvent` at zero are inferred (record 0041, question 503, (c)); a wrong inference hangs the removal or lets the object be freed while a holder remains. So the name is held, as question 502's are, until a guest reading on both systems records the protocol (section 4.10). Host tests over a fake system's lock: outstanding acquisitions, a release racing the removal, the zero transition, tags, the lock's two sizes.
- **Error log** (98 family): `IoFreeErrorLogEntry` doing nothing, the packet left to the system, a small loss of pool per call.
- **Device queue start attributes** (98 family): `IoSetStartIoAttributes` accepted and ignored, `StartIo` called as the system calls it.
- **Eject and power** (as recorded): `IoRequestDeviceEject` (98 first edition) doing nothing, logged; `PoRegisterSystemState` (98 first edition) answering a handle of the supplement's own, `PoUnregisterSystemState` (98 first edition) freeing it, `PoSetSystemState` (98 family) doing nothing; the system's idle policy not told.
- **Shutdown** (all four): `PoRequestShutdownEvent` giving an event of the supplement's own that is never set: the driver is not told of the shutdown.
- **Bug check callbacks** (98 family): `KeRegisterBugCheckCallback` and `KeDeregisterBugCheckCallback` accepting and never calling, as the driver host does.
- **Registry callbacks** (all four): `CmRegisterCallback` giving a cookie and never calling, `CmUnRegisterCallback` taking it back.
- **Registry and namespace** (98 family): `ZwFlushKey` answering success, the registry flushed when the system flushes it; `ZwOpenSymbolicLinkObject` answering `STATUS_OBJECT_NAME_NOT_FOUND`, `ZwQuerySymbolicLinkObject` `STATUS_INVALID_HANDLE`; `ZwSetInformationFile` answering `STATUS_NOT_SUPPORTED`.
- **Objects** (98 family): `ObGetObjectSecurity` giving no descriptor and `ObReleaseObjectSecurity` nothing to free, the VMM backend's answer.
- **MDL protection** (all four): `MmProtectMdlSystemAddress` answering success, nothing protected.
- **`MmAdvanceMdl`** (98 family): an MDL mapped to a system address (`MDL_MAPPED_TO_SYSTEM_VA`, or a partial MDL whose parent is mapped) is refused with `STATUS_NOT_SUPPORTED` and left unchanged, since the system's unmap of a moved mapping cannot be made right without binding the system's own MDL names, which the 98 family does not replace. Otherwise the MDL's span and frames are moved as `WhSpanAdvance` moves them (record 0040, section 4.4), and the pages passed stay locked for good: the system's `MmUnlockPages`, at the driver's unlock or the I/O manager's at completion, unlocks only what is left. Host tests: an advance, repeated advances, a mapped MDL refused unchanged, the unlock of what is left.
- **Reserved mappings** (all four): the driver host's approximation (record 0040, section 5.2) over the system's `MmMapLockedPages` and `MmUnmapLockedPages`, with the 98 family's `MDL_MAPPING_CAN_FAIL` rule of record 0041, section 4.7.
- **WMI** (all four): the eleven `IoWMI` consumer names answering as `kernel/wdmsvc.c` does where no block is registered; on 2000 `WmiTraceMessage`, `WmiTraceMessageVa` answering success with nothing logged and `WmiQueryTraceInformation` `STATUS_NOT_FOUND`; `MmIsVerifierEnabled` answering no verifier and `MmAddVerifierThunks` `STATUS_NOT_SUPPORTED`.

With the option every name the four lack binds except those held by a reading (section 4.3), which bind once their readings are recorded.

### 4.5 The mark (question 518)

As on NT, a start that fails under the option must not repeat. The mark is REG_DWORD `LevelsPending` = 1 beside the setting; each write and each removal is flushed (record 0006, section 13.4).

- **On the 98 family:** the VxD, when the setting opts in, first looks for the mark: found, the option is ignored for this start (logged) and the mark stays until `Kernel32_Initialized`, where it is taken away and flushed; not found, it writes and flushes it (`_RegSetValueEx`, `_RegFlushKey`) before it registers anything of the option's, and takes it away and flushes at `Kernel32_Initialized`, when the base's WDM drivers have loaded (an order a guest reading confirms, section 4.10). A write or flush that fails ignores the option for that start; a removal or flush that fails is logged and leaves the mark, so the next start ignores the option once.
- **On 2000:** the option is read and the mark looked for once per load of the supplement, by the first stub's `DriverEntry` (section 4.1): a mark found ignores the option for that load. With the option in force, every adopted driver's `DriverEntry` is covered: the stub, before it calls its target's `DriverEntry`, raises a count of entries in progress kept by the supplement (a private call, section 4.9) and, at the first raise from zero, writes and flushes the mark; after the target's `DriverEntry` returns, it lowers the count, and at zero, when every entry so far has returned success, removes and flushes the mark. An entry that fails leaves the mark for the next start. A failure after a `DriverEntry` has returned (in a device's start) is not caught, a limit stated. A write or flush that fails ignores the option for that load, before any target's entry.

### 4.6 The checks

`native_surface.py` gains an `Approx` column in its kinds table (`src/qa/native_kinds.csv`): the approximation's file or `-`; `verify` fails a row recorded `none` on a system with no approximation unless it is held by a reading. A file name proves nothing, so the build generates, per system, the binding sets (default and opted in: the names registered or bound, each with its implementation) from `native.csv` and the kinds table, and checks each against the export list of the linked `WKW120.SYS` and against its import allow list (an approximation's calls are common names, as every supplied row's are); the VxD's list generator (record 0041, section 7) writes the `option` and held flags from those sets, and a separate entry for `IoIsWdmVersionAvailable`. The default exact bindings, the 98 first edition remove-lock group among them, are checked unchanged by the option. Altered copies: an approximation missing from the export list, a held name in an opted-in set, a default exact binding changed. No level constant of the supplement's is checked by `levelcheck`: on these systems the reported level is the option's rule, and each name's readiness is `native.csv`'s.

### 4.7 Setup and afterwards (question 519)

The supplement's installer (record 0039, section 5, step 6) offers the same unselected choice. Draft text for the maintainers' approval: "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On this system the WDM 1.20 services it lacks are added, and some of them are approximations that do less than Windows XP does. Leave this off unless a driver needs WDM 1.20." It writes the setting; the uninstaller removes it with the kit's key. `HOSTCTL wdm120 on|off` on 2000 writes the same value (on NT 3.1 to 4.0 it writes the host's, record 0040, section 5.2); on the 98 family the user changes it with the registry editor, the user documents (drafts) saying where.

### 4.8 Tests

Over the VxD's fake loader: without the option nothing flagged `option` registered and `IoIsWdmVersionAvailable` not registered; with it, the flagged names detected absent registered, held names not, and `IoIsWdmVersionAvailable` registered last; a mark found ignoring the option; a mark write failing ignoring it; each registration and each rollback removal failing, with the array published as section 4.9 says. Over the supplement's fake system: `IoIsWdmVersionAvailable`'s static and looked-up answers together with and without the option; `WkW120SetOptions` after initialization ignored; each approximation's answer and its call of the system's names, as section 4.4 lists. Over the stub's fake 2000: a `none` name bound with the option and refused without, and refused after the option is turned off; the installer's decisions both ways; the mark over two overlapping adopted entries, one failing; every adopted service unloaded and another loaded after the setting changed, the new load reading it afresh. `native_surface.py`'s selftest: a `none` row without an approximation refused. Altered copies for each rule.

### 4.10 The readings owed

Not taken in this lane; each is a guest reading, and the names it gates stay as section 4.3 says until it is recorded. On each of 98 first edition, Second Edition and Millennium Edition: a start with the option, one without, and the start after a mark was left (the option ignored, then taken away); the mark's write and removal surviving a restart; the base's WDM drivers loaded by `Kernel32_Initialized`; a test driver's static `IoIsWdmVersionAvailable` and its lookup answering 1.20 together with the option and the system's level without; on Second Edition and Millennium Edition the remove lock's protocol (the initial count, `RemoveEvent` at zero) with a removal under outstanding acquisitions, which ungates `IoReleaseRemoveLockAndWaitEx`; an advance of an unmapped MDL and its unlock. On 2000: an adopted driver loaded with and without the option, the mark over two adopted services, every adopted service unloaded and one loaded again after the setting changed. Acceptance for each: the answer this record states, read in the guest's log.

### 4.9 The supplement's private interfaces

Records 0039 and 0041 give `WKW120.SYS` two private exports, `WkW120Initialize` and `WkW120SetSystemLookup`. The option adds `WkW120SetOptions` (section 4.1) and the stub's count of entries (section 4.5), and the lookup of record 0039, section 3.4, needs to know which supplement names the VxD registered, which no interface of those records carries. None of them is in a table list, registered or answered by the lookup.

- **When they are called.** At PASSIVE_LEVEL only: on the 98 family by `WKW120.VXD` at `Device_Init`, on 2000 by a stub's `DriverEntry` (a system thread). On 2000 two stubs' `DriverEntry` calls may run at once on two processors; nothing relies on the processor count or on the loader serializing them.
- **`VOID __stdcall WkW120SetSystemLookup(PVOID routine)`** and **`VOID __stdcall WkW120SetOptions(ULONG options)`** (bit 0 the option): each stores its value into a configuration word by an interlocked compare-exchange that succeeds only while the initialization state is 0 (not begun); once the state has left 0 the configuration is frozen and a later call changes nothing. A NULL lookup pointer is the 98 family's path (the capability given, not a version number).
- **`NTSTATUS __stdcall WkW120Initialize(VOID)`:** the state is a LONG, 0 not begun, 1 running, 2 done. The caller that moves it from 0 to 1 by an interlocked compare-exchange runs the initialization, which calls no routine that can call back into the supplement, so no recursive entry can occur; it writes the status, then sets the state to 2 by an interlocked exchange, a full barrier, so that the status, the frozen configuration and every static datum it set are seen by any caller that reads 2. A caller that reads 1 waits: on 2000 by `KeDelayExecutionThread` of 1 ms in a loop, on the 98 family (one caller, the VxD) never; then it returns the kept status. A failure is kept and returned to every later call of that load and never retried. Initialization sets up only the image's static data, releases anything temporary before it returns, and on failure leaves nothing set up; freeing the image is its whole cleanup.
- **The load's lifetime.** On 2000 the supplement is a static import of the stubs and is unloaded after the last stub unloads (record 0039, section 3.2); a later load is a fresh image that reads the setting and the mark afresh (section 4.1). Each load answers one frozen configuration to every driver adopted under it; a driver loaded under a later load gets that load's. On the 98 family the library is never unloaded once registered.
- **`VOID __stdcall WkW120EntryCount(LONG delta)`** (2000): the stub's count of section 4.5, +1 before and -1 after a target's `DriverEntry`, with the entry's status in the high bit of the -1 call; the supplement writes and removes the mark at the transitions of section 4.5 and answers nothing.
- **`VOID __stdcall WkW120SetRegistered(const WK_W120_REGISTERED *names, ULONG count)`** (98 family): `WK_W120_REGISTERED` is `{ const char *Module; const char *Name; PVOID Address; }`, the module `ntoskrnl.exe` or `hal.dll`. The VxD calls it once per library, when that library's registration has ended, with the names of every table of the library that is registered then: all of them after a success; after a failed registration whose rollback removed every table, not at all; after a rollback whose removal failed, the names of the tables still registered, since their exports stay callable. The array and its strings are in the VxD's locked data for the life of the system. A second call is ignored. The lookup answers a supplement name on the 98 family only if it is in the array; `IoIsWdmVersionAvailable` in it is the override of section 4.2. On 2000 it is not called, and the supplement's names the stub may bind are those its generated table carries for 2000 (record 0039, section 3.2).

## 5. What stays

Without the option, every system as records 0006, 0039, 0040 and 0041 have it: no system name replaced on the 98 family, the system's level answered, the names recorded `none` refused. NT 3.1 to 4.0's option as record 0040 built it. Windows 3.x untouched.

## 6. Steps

1. Windows 95: the setting, the level, the approximation table, `wdmcpu.c`, the gate (section 3), with the user documents and the installer's section.
2. The supplement's approximations and `IoIsWdmVersionAvailable` (section 4.2 to 4.4) in `WKW120.SYS`, after its default build (record 0041).
3. The VxD's option, flags and mark (sections 4.3, 4.5), after the VxD's default build.
4. The stub's option and mark, after the stub.
5. The installers and `HOSTCTL wdm120` on 2000.

## 7. Questions

- **512: the setting on Windows 95** (section 3.1). (a) `[WINWDM] WdmApproximate=1` in `SYSTEM.INI` beside `WdmMaxLevel`, ignored on Windows 3.x; (b) a registry value. **Recommended: (a)**: `WINWDM.386`'s settings are `SYSTEM.INI`'s, read at `Device_Init` where the level is chosen.
- **513: a mark on Windows 95** (section 3.3). (a) None, the line taken out at the command prompt; (b) a mark as on NT, written to the registry at each opted-in start. **Recommended: (a)**: the setting is a text line any start of MS-DOS can reach.
- **514: the Windows 95 setup** (section 3.6). (a) The Explorer installer's section offered on Windows 95, writing `SYSTEM.INI`, removed by the uninstaller only under the kit's record; (b) no setup choice, the documents only. **Recommended: (a)**: the maintainers asked for the same opt-in as NT's, which has a setup choice.
- **515: the setting on the four** (section 4.1). (a) One value in the kit's settings key on all four, given to the supplement by `WkW120SetOptions` before its initialization; (b) a value in each system's own place (the VxD's key, the stub's service key). **Recommended: (a)**: one place, the one the installers already write for NT.
- **516: the level on the 98 family** (section 4.2). (a) The supplement's `IoIsWdmVersionAvailable` registered over the system's with the option, the one system name replaced and only then; (b) the system's answer kept, the option supplying names only. **Recommended: (a)**: the maintainers' answer reports 1.20 with the option, which only the name's answer can do.
- **517: the names not supplied, under the option** (sections 4.3, 4.4). (a) Every name recorded `none` approximated as section 4.4 has it, with the option only; (b) only some, the rest still refused. **Recommended: (a)**: the maintainers' answer supplies the names that are partial or missing under approximations.
- **518: the mark on the four** (section 4.5). (a) `LevelsPending` as on NT, taken away at `Kernel32_Initialized` on the 98 family and on 2000 when every adopted driver's `DriverEntry` under the option has returned success; (b) no mark. **Recommended: (a)**: a start that fails under the option must not repeat, and on these systems the setting is in the registry.
- **519: setup and afterwards on the four** (section 4.7). (a) The supplement's installer's unselected choice, `HOSTCTL wdm120` on 2000, the registry editor on the 98 family; (b) the installer only. **Recommended: (a)**: as NT's option is changed afterwards.
