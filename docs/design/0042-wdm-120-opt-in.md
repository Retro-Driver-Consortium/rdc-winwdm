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

`[WINWDM] WdmApproximate=1` in `SYSTEM.INI`, beside `WdmMaxLevel`, read once at `Device_Init` by `WkPlat31ReadCaps`; `1` opts in, no entry is the default, and any other text is ignored and logged, by the text form of `WkVerCapOptIn` (record 0040, section 5.2). The VMM image serves Windows 3.x too; there the entry is ignored with a log line, Windows 3.x's WDM 1.20 being release 2 (question 420's answer).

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

The Explorer installer (`src/installer/desktop.nsi`) offers its unselected section `Report WDM 1.20 (approximate)` on Windows 95 as on NT 4.0. On Windows 95 the section writes `WdmApproximate=1` into `SYSTEM.INI`'s `[WINWDM]` section and records `WdmApproximate` = 1 in the kit's settings key; the uninstaller takes the `SYSTEM.INI` entry out only when the kit's key records that Setup wrote it, then removes the key as now. `HOSTCTL` is a tool of the NT host; on Windows 95 the documents say to edit `SYSTEM.INI`. Draft text of the section on Windows 95: "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On Windows 95 some WDM 1.20 services are approximations: the time conversions take the system time as local time, one processor feature is not tested, and some others are limited. Leave this off unless a driver needs WDM 1.20. You can change it later in SYSTEM.INI, [WINWDM] WdmApproximate."

### 3.7 Tests

`vmm_plat31_test` (or the suite that holds `WkPlat31ReadCaps`): the entry `1`, absent, `0`, other text, on Windows 95 and on Windows 3.x; `WkPlat31WdmImplemented` with and without; `WdmMaxLevel` 1.20, 1.10 and 1.0 with and without. The resolver over the approximation table with and without the option (the suite that holds `vxd_loader.c`'s resolver). `wdmcpu.c`'s CPUID and CR4 answers over a fake `cpuid` and CR4 on both backends' suites. `levelcheck`'s selftest: the opted VMM constant passing with `option` rows and failing with a row not marked. `check_nsis.py`: the section's code writing the `SYSTEM.INI` entry on Windows 95 and the uninstaller taking it out only under the kit's record. Altered copies for each rule.

## 4. Windows 98, 98 Second Edition, Millennium Edition and 2000

### 4.1 The setting (question 515)

One place on all four, the place the installers already keep the NT choice: REG_DWORD `WdmApproximate` = 1 under `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`, its forms taken by `WkVerCapOptIn`. On the 98 family `WKW120.VXD` reads it at `Device_Init` by the VMM's registry services (`_RegOpenKey`, `_RegQueryValueEx`), which `WINWDM.386` already calls at that point; on 2000 the stub reads it in `DriverEntry` by `RtlQueryRegistryValues` with `RTL_REGISTRY_ABSOLUTE`. Each gives it to the supplement by a fourth private export, `VOID __stdcall WkW120SetOptions(ULONG)`, called before `WkW120Initialize`; the first initialization fixes it for the life of the system, a later call being ignored (the once-guard, record 0039, section 3.5).

### 4.2 The level: `IoIsWdmVersionAvailable` (question 516)

The supplement's `IoIsWdmVersionAvailable` answers TRUE for major 1 and a minor up to 0x20 with the option, and without it gives the system's own answer (record 0039, section 6).

- **On the 98 family** the system's name is bound by default, never replaced (record 0039, section 3.6). With the option the VxD registers the supplement's `IoIsWdmVersionAvailable` under `ntoskrnl.exe` after every other table of its own, so that the later table wins (section 2): the one name of the system's that the supplement replaces, and only with the option. Without the option it is in no list. On the 98 family the supplement's answer without the option, called by no one, is the system's own, read by its common import of the name.
- **On 2000** the name is already in the stub's override list (record 0039, section 3.4); its answer follows the option.

A driver loaded before the VxD registers keeps the system's answer, as for every name (record 0039, section 3.5, "Order").

### 4.3 What the option supplies (question 517)

The names recorded `none` on a system get the approximations of section 4.4, supplied only with the option:

- **On the 98 family** they join the VxD's lists with a flag `option`: detected like every listed name (each with its detector image, so the images grow from 75 by the names recorded `none` on any 98-family system), registered only with the option and only where detected absent. `IoReleaseRemoveLockAndWaitEx` on Second Edition and Millennium Edition, and `PoSetSystemState`, are of them.
- **On 2000** they join the supplement's table (the third step of record 0039, section 3.4's order) only with the option; the stub binds an adopted driver's import to them as to any supplement name, and refuses at install only a name with no approximation either.
- **The lookup:** `MmGetSystemRoutineAddress` answers them as it answers the supplement's other names, on the 98 family only where registered.

The partial names are bound with or without the option (record 0041, section 9).

### 4.4 The approximations

Each is declared approximate where it is written (`src/kernel/wkw120opt.c`), and each is named with its limit in the user documents. On the systems in brackets where the name is recorded `none`:

- **Executive resources** (98 family): `ExAcquireSharedStarveExclusive`, `ExAcquireSharedWaitForExclusive` by `ExAcquireResourceSharedLite`, waiting behind an exclusive waiter where the contract would not; `ExReleaseResourceForThreadLite` by `ExReleaseResourceLite`, right for the current thread only; `ExConvertExclusiveToSharedLite` by a release and a shared acquire, two steps another thread can come between; `ExSetResourceOwnerPointer` doing nothing, the owner staying the thread.
- **Time** (98 family): `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime` by the bias in minutes of the registry's `ActiveTimeBias` (`System\CurrentControlSet\Control\TimeZoneInformation`), read by `ZwQueryValueKey` at each call, the system time taken as UTC (record 0041, question 505, (b)); wrong by the bias if `NTKERN.VXD`'s system time is local, a guest reading owed.
- **Stacks** (98 family): `IoGetStackLimits`, `IoGetInitialStack` from the stack pointer: the top the next 4 KB boundary above it, the bottom 12 KB below the top (NT 4.0's `KERNEL_STACK_SIZE`, `NTDDK.H`, 6329); the system's real bounds are not known.
- **Threads** (98 family; `KeAreApcsDisabled` on 2000 too): `KeAreApcsDisabled` TRUE at APC_LEVEL or above and FALSE below, a critical region not seen; `KeEnterCriticalRegion`, `KeLeaveCriticalRegion` (98 first edition) doing nothing; `KeQueryPriorityThread` by a set and a restore through `KeSetPriorityThread`, two steps; `KeQueryRuntimeThread` (all four) answering 0 and 0.
- **Interrupt lock** (98 family): `KeAcquireInterruptSpinLock` masking interrupts on the processor and returning the IRQL, `KeReleaseInterruptSpinLock` restoring them: a stronger lock than the interrupt's, these systems running on one processor.
- **Remove lock** (Second Edition, Millennium Edition): `IoReleaseRemoveLockAndWaitEx` over the Millennium Edition's declared fields (`Removed`, `IoCount`, `RemoveEvent`; `inc/win_me/wdm.h`, 10199): `Removed` set, the system's `IoReleaseRemoveLockEx` called for the caller's acquisition and once more for the initial count, then a wait on `RemoveEvent`; the initial count of one is inferred (record 0041, question 503, (c)).
- **Error log** (98 family): `IoFreeErrorLogEntry` doing nothing, the packet left to the system, a small loss of pool per call.
- **Device queue start attributes** (98 family): `IoSetStartIoAttributes` accepted and ignored, `StartIo` called as the system calls it.
- **Eject and power** (as recorded): `IoRequestDeviceEject` (98 first edition) doing nothing, logged; `PoRegisterSystemState` (98 first edition) answering a handle of the supplement's own, `PoUnregisterSystemState` (98 first edition) freeing it, `PoSetSystemState` (98 family) doing nothing; the system's idle policy not told.
- **Shutdown** (all four): `PoRequestShutdownEvent` giving an event of the supplement's own that is never set: the driver is not told of the shutdown.
- **Bug check callbacks** (98 family): `KeRegisterBugCheckCallback` and `KeDeregisterBugCheckCallback` accepting and never calling, as the driver host does.
- **Registry callbacks** (all four): `CmRegisterCallback` giving a cookie and never calling, `CmUnRegisterCallback` taking it back.
- **Registry and namespace** (98 family): `ZwFlushKey` answering success, the registry flushed when the system flushes it; `ZwOpenSymbolicLinkObject` answering `STATUS_OBJECT_NAME_NOT_FOUND`, `ZwQuerySymbolicLinkObject` `STATUS_INVALID_HANDLE`; `ZwSetInformationFile` answering `STATUS_NOT_SUPPORTED`.
- **Objects and memory** (98 family; `MmProtectMdlSystemAddress` all four): `ObGetObjectSecurity` giving no descriptor and `ObReleaseObjectSecurity` nothing to free, the VMM backend's answer; `MmProtectMdlSystemAddress` answering success, nothing protected; `MmAdvanceMdl` moving the MDL's fields and frames as `WhSpanAdvance` does, the pages passed staying locked for good, since the system's `MmUnlockPages` then unlocks only what is left.
- **Reserved mappings** (all four): the driver host's approximation (record 0040, section 5.2) over the system's `MmMapLockedPages` and `MmUnmapLockedPages`, with the 98 family's `MDL_MAPPING_CAN_FAIL` rule of record 0041, section 4.7.
- **WMI** (all four): the eleven `IoWMI` consumer names answering as `kernel/wdmsvc.c` does where no block is registered; on 2000 `WmiTraceMessage`, `WmiTraceMessageVa` answering success with nothing logged and `WmiQueryTraceInformation` `STATUS_NOT_FOUND`; `MmIsVerifierEnabled` answering no verifier and `MmAddVerifierThunks` `STATUS_NOT_SUPPORTED`.

Every name the four lack then binds with the option.

### 4.5 The mark (question 518)

As on NT, a start that fails under the option must not repeat. The mark is REG_DWORD `LevelsPending` = 1 beside the setting.

- **On the 98 family:** the VxD, when the setting opts in, first looks for the mark: found, the option is ignored for this start (logged) and the mark stays until `Kernel32_Initialized`, where it is taken away; not found, it writes and flushes it (`_RegSetValueEx`, `_RegFlushKey`) before it registers anything of the option's, and takes it away at `Kernel32_Initialized`, when the base's WDM drivers have loaded (the order a guest reading confirms). A write or flush that fails ignores the option for that start.
- **On 2000:** the first stub to initialize the supplement with the option does the same before `WkW120SetOptions`, by `RtlWriteRegistryValue` and `ZwFlushKey`, and takes the mark away when its adopted driver's `DriverEntry` has returned success; a failure later in that driver's start is not caught by the mark, a limit stated.

### 4.6 The checks

`native_surface.py` gains an `approx` column in its kinds table (`src/qa/native_kinds.csv`), the approximation's file or `-`, and `verify` fails a row recorded `none` on a system with no approximation. The VxD's list generator (record 0041, section 7) writes the `option` flag for those rows and the separate entry for `IoIsWdmVersionAvailable`. No level constant of the supplement's is checked by `levelcheck`: on these systems the reported level is the option's rule, and the readiness of each name is `native.csv`'s.

### 4.7 Setup and afterwards (question 519)

The supplement's installer (record 0039, section 5, step 6) offers the same unselected choice, its text: "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On this system the WDM 1.20 services it lacks are added, and some of them are approximations that do less than Windows XP does. Leave this off unless a driver needs WDM 1.20." It writes the setting; the uninstaller removes it with the kit's key. `HOSTCTL wdm120 on|off` on 2000 writes the same value (on NT 3.1 to 4.0 it writes the host's, record 0040, section 5.2); on the 98 family the user changes it with the registry editor, the documents saying where.

### 4.8 Tests

Over the VxD's fake loader: without the option nothing flagged `option` registered and `IoIsWdmVersionAvailable` not registered; with it, the flagged names detected absent registered and `IoIsWdmVersionAvailable` registered last; a mark found ignoring the option; a mark write failing ignoring it. Over the supplement's fake system: `IoIsWdmVersionAvailable`'s answers with and without; `WkW120SetOptions` after initialization ignored; each approximation's answer and its call of the system's names. Over the stub's fake 2000: a `none` name bound with the option and refused without; the mark's write before and removal after a successful `DriverEntry`. `native_surface.py`'s selftest: a `none` row without an approximation refused. Altered copies for each rule.

### 4.9 The supplement's private interfaces

Records 0039 and 0041 give `WKW120.SYS` two private exports, `WkW120Initialize` and `WkW120SetSystemLookup`. The option adds `WkW120SetOptions` (section 4.1), and the lookup of record 0039, section 3.4, needs to know which supplement names the VxD registered, which no interface of those records carries. All four are in no table list and never registered or answered by the lookup:

- **`VOID __stdcall WkW120SetSystemLookup(PVOID routine)`:** on 2000 the stub's own `MmGetSystemRoutineAddress`, called before `WkW120Initialize`; a call after initialization has begun is ignored. Not called on the 98 family, where the pointer stays NULL, and the lookup takes the 98 family's path because it is NULL: the capability given, not a version number.
- **`VOID __stdcall WkW120SetOptions(ULONG options)`:** bit 0 the option of section 4.1; called before `WkW120Initialize`, ignored after initialization has begun.
- **`NTSTATUS __stdcall WkW120Initialize(VOID)`:** three states, not begun, running, done, with the first call's status kept: a call while running waits for it (by an interlocked state and a yield, these systems having one processor, the 2000 stubs' calls serialized by the system's loader at `DriverEntry`), a later call returns the kept status, a failure is never retried. It sets up only the image's static data, releases anything temporary before it returns, and on failure leaves nothing set up; freeing the image is its whole cleanup.
- **`VOID __stdcall WkW120SetRegistered(const WK_W120_REGISTERED *names, ULONG count)`** (98 family): `WK_W120_REGISTERED` is `{ const char *Module; const char *Name; PVOID Address; }`, the module `ntoskrnl.exe` or `hal.dll`. The VxD calls it once, after every table of the library is registered, with the array of the names it registered, in its locked data for the life of the system; the lookup answers a supplement name on the 98 family only if it is in that array, so a rollback, which never calls it, leaves no name answerable. On 2000 it is not called, and the supplement's names the stub may bind are those its generated table carries for 2000 (record 0039, section 3.2).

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
- **518: the mark on the four** (section 4.5). (a) `LevelsPending` as on NT, taken away at `Kernel32_Initialized` on the 98 family and after the adopted driver's `DriverEntry` on 2000; (b) no mark. **Recommended: (a)**: a start that fails under the option must not repeat, and on these systems the setting is in the registry.
- **519: setup and afterwards on the four** (section 4.7). (a) The supplement's installer's unselected choice, `HOSTCTL wdm120` on 2000, the registry editor on the 98 family; (b) the installer only. **Recommended: (a)**: as NT's option is changed afterwards.
