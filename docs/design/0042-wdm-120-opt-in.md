# 0042 - The WDM 1.20 opt-in on Windows 95 and beside the system's own WDM on Windows 98, 98 Second Edition, Millennium Edition and 2000

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record once its settings, approximations, gates, interfaces and readings were mended. Section 4.4 is amended by record [0109](0109-wdm-120-98-family-exact-bindings.md) where that record says so (its section 9). Questions 512 to 519 are decided by the recommended option under the maintainers' standing instruction.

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

On the NT driver host, start-up resolves the frame walk's `MmSystemRangeStart` (with the NT 4.0 fallback) and `IoGetStackLimits`, and the memory helpers' `MmMapIoSpace`, `ExAllocatePoolWithTag`, `ExAllocatePool` and `ExRaiseStatus`. The frame walk, video mapping and priority-pool path use these cached values so calls at raised IRQL avoid the pageable export-name table.

Each fact still owed to a guest is named. The 98-family boot, mark and level readings are in `docs/testing/wdm-120-xp-drivers.md` (section 4.11 below).

## 3. Windows 95 (`WINWDM.386`)

### 3.1 The setting (question 512)

`[WINWDM] WdmApproximate=1` in `SYSTEM.INI`, beside `WdmMaxLevel`, read once at `Device_Init` by `WkPlat31ReadCaps`: `1` opts in; no entry and `0` are the default; any other text is ignored and logged. The parser is a new pure text form for profile values, `WkVerCapOptInIni` (`src/include/wkvercap.h`), apart from `WkVerCapOptInText`, which keeps `HOSTCTL`'s `on` and `off`; `vercap_test` tells the two apart. The VMM image serves Windows 3.x too; there the entry is ignored with a log line, Windows 3.x's WDM 1.20 being release 2 (question 420's answer).

### 3.2 The level

A second constant, `WK_WDM_IMPLEMENTED_OPTED` (`vxd_host.h`), 0x120; `WkPlat31WdmImplemented(optedIn)`, pure, gives it with the option and `WK_WDM_IMPLEMENTED` without, and takes `WK_WDM_IMPLEMENTED`'s place as the `implemented` argument of `WkVerCapFromText` and as `WkIoSetReportedLevel`'s ceiling. `WdmMaxLevel` stays a ceiling: with the option, 1.10 and 1.0 lower 1.20; without it, 1.20 is above what is implemented and is ignored with the log's line, as today.

### 3.3 Recovery without a mark (question 513)

The NT host's mark exists because a start that fails under the option would repeat with no way in but the registry. On Windows 95 the setting is a line of `SYSTEM.INI`, which the user can take out at the start menu's "Command prompt only" with any editor, and the VMM has no level mark today. So the option on Windows 95 has no mark; the user documents say how to take the line out.

### 3.4 What the option supplies

With the option off, the VMM 4.x loader refuses unresolved built-in imports identified by `WkXpDataSize` with `STATUS_PROCEDURE_NOT_FOUND`. Other unresolved owned names, including the frame walk, security and private timer functions, link to the existing stub that returns `STATUS_NOT_IMPLEMENTED`. The loader logs the missing name in either case. With the option on, the loader's resolver (`src/kernel/vxd_loader.c`) reads one more table, `WkApproximateExports`, after the stage-2 tables, holding:

- **`ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime`:** the identity. The VMM backend's system time is the CMOS clock's, which Windows 95 keeps in local time (`readBootTime`, `vxd_plat.c`; record 0040, section 3.1), so a time the backend gave converts to itself; a UTC time from elsewhere is off by the bias. Approximate, the exact form (record 0040, section 3.1) being release 2.
- **`ExIsProcessorFeaturePresent`:** the driver host's form (`src/host/hkernel2.c`) moved to the shared `src/kernel/wdmcpu.c` that record 0040, section 3.3, designs, for both backends: CPUID, the SSE forms also by CR4's bit, PAE by CR4, 3DNow by the extended leaf; `PF_FLOATING_POINT_PRECISION_ERRATA` FALSE, the division test being release 2 (answer 4). Approximate for that one feature only.

The ten partial names are supplied with or without the option, as now (record 0040, section 5.1, answer 2), and count toward 1.20 only with it.

For a new VMM directory, callback or timer, the initial security descriptor in `OBJECT_ATTRIBUTES` is optional. At `PASSIVE_LEVEL` on VMM 4.x with the narrowed SEH path active, the object code captures absolute and self-relative descriptors into validated self-relative copies. If capture or storage fails or that path is unavailable, creation proceeds without a descriptor. An explicit security update still reports its failure.

Windows 95 PCI address translation checks the downstream bridge path, including subtractive decoding and VGA forwarding (record 0025, section 3.4).

The WINWDM scheduler exposes the gateway caller's process object and the calling thread's creator process ID on the native gateway entry stack (`WkSchedEntryProcess`). Driver dispatch runs on the request's WINWDM thread, where `IoGetCurrentProcess` and `PsGetCurrentProcessId` report the system process. The gateway carries the request buffers separately (record 0029, sections 3.3 and 3.12).

### 3.5 The gate

Each VMM row not `exact` gets `option` in `wdm120-state.csv`'s `VMM approved` column. `levelcheck` (`src/qa/wdm_level_surface.py`) reads `WK_WDM_IMPLEMENTED_OPTED` as it reads the host's opted constant: it passes the constant at 0x120 only if the surface check passes over the opted-in VMM export set (the tables and `WkApproximateExports`) and every VMM row is `exact` or carries `option`; `WK_WDM_IMPLEMENTED` at 0x120 still needs every row `exact`.

### 3.6 Setup and afterwards (question 514)

The Explorer installer (`src/installer/desktop.nsi`) offers its unselected section `Report WDM 1.20 (approximate)` on Windows 95 as on NT 4.0. On Windows 95 the section writes `WdmApproximate=1` into `SYSTEM.INI`'s `[WINWDM]` section and records `WdmApproximate` = 1 in the kit's settings key; the uninstaller takes the `SYSTEM.INI` entry out only when the kit's key records that Setup wrote it, then removes the key as now. `HOSTCTL` is a tool of the NT host; on Windows 95 the documents say to edit `SYSTEM.INI`. Draft text for the maintainers' approval, the section on Windows 95: "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On Windows 95 some WDM 1.20 services are approximations: the time conversions take the system time as local time, one processor feature is not tested, and some others are limited. Leave this off unless a driver needs WDM 1.20. You can change it later in SYSTEM.INI, [WINWDM] WdmApproximate."

### 3.7 Tests

`vmm_plat31_test` (or the suite that holds `WkPlat31ReadCaps`): the entry `1`, absent, `0`, other text, on Windows 95 and on Windows 3.x; `WkPlat31WdmImplemented` with and without; `WdmMaxLevel` 1.20, 1.10 and 1.0 with and without. The resolver over the approximation table with and without the option (the suite that holds `vxd_loader.c`'s resolver). `wdmcpu.c`'s CPUID and CR4 answers over a fake `cpuid` and CR4 on both backends' suites. `levelcheck`'s selftest: the opted VMM constant passing with `option` rows and failing with a row not marked. `check_nsis.py`: the section's code writing the `SYSTEM.INI` entry on Windows 95 and the uninstaller taking it out only under the kit's record. Altered copies for each rule.

## 4. Windows 98, 98 Second Edition, Millennium Edition and 2000

### 4.1 The setting (question 515)

One place on all four, the place the installers already keep the NT choice: REG_DWORD `WdmApproximate` = 1 under `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`, its forms taken by `WkVerCapOptIn`. On the 98 family `WKW120.VXD` reads it at `Device_Init` by the VMM's registry services (`_RegOpenKey`, `_RegQueryValueEx`), which `WINWDM.386` already calls at that point; on 2000 the stub reads it in `DriverEntry` by `RtlQueryRegistryValues` with `RTL_REGISTRY_ABSOLUTE`. Each gives it to the supplement by a fourth private export, `VOID __stdcall WkW120SetOptions(ULONG)`, called before `WkW120Initialize`; the first initialization fixes it, for the start on the 98 family and for that load of the supplement on 2000, a later call being ignored (the once-guard, record 0039, section 3.5). On the 98 family the VxD reads it once per start. On 2000 each load of the supplement reads it once, at its first initialization (section 4.9); the supplement stays loaded while any adopted driver is loaded, so every driver loaded under one load sees one answer, and a changed setting takes effect at the next load of the supplement, at the latest at the next start (the user documents say so).

### 4.2 The level: `IoIsWdmVersionAvailable` (question 516)

The supplement's `IoIsWdmVersionAvailable` answers TRUE for major 1 and a minor up to 0x20 with the option on a system whose opted-in binding set is complete (section 4.6), and otherwise gives the system's own answer, by its common import of the system's name (record 0039, section 6). A system with an incomplete set keeps its native level and the option supplies the available names. The user documents (wording approval in roadmap question 566) state which systems report 1.20 with the option.

- **On the 98 family** the system's level name is bound by default (record 0039, section 3.6). With the option, and only when the running system's opted-in set is complete (section 4.6), the VxD registers the supplement's `IoIsWdmVersionAvailable` under `ntoskrnl.exe` in a table of its own after the ordinary tables, so that the later table wins (section 2). Without the option it is in no list.
- **On 2000** the name is already in the stub's override list (record 0039, section 3.4); its answer follows the option.
- **The lookup agrees with the bind.** Record 0039, section 3.4's empty override list on the 98 family is the default. With the option, and only once the VxD has registered that table, `MmGetSystemRoutineAddress` answers `IoIsWdmVersionAvailable` with the supplement's before its native table, so that a static import and a lookup at run time get the same answer; the VxD passes it in the registered array (section 4.9) and the supplement takes it as the override for that name alone. Test: the static answer and the lookup's together, with and without the option, and with that table's registration failing.

A driver loaded before the VxD registers keeps the system's answer, as for every name (record 0039, section 3.5, "Order").

#### XP diagnostic names on the 98 family

The maintainers decided to supply the three diagnostic names with XP behavior (maintainers: "Supply them exactly"). The names `DbgPrintEx` and `vDbgPrintEx` are default XP additions (record 0041, section 7). The supplement's `_snprintf` is the second replacement of a system name and is installed by default. XP's x86 formatter understands the `%I`, `%I32` and `%I64` prefixes that NTKERN's formatter lacks. The portable formatter returns the count without a terminator when the text fills the buffer exactly and returns -1 on overflow.

The VxD registers only `_snprintf` in its final table, after the optional level table and the class and private alias tables. If its registration fails, the VxD logs the failure and keeps the native binding and all earlier tables. On the 98 family, `MmGetSystemRoutineAddress` answers the published replacement before its native boot import, as it does for the optional level replacement. The Windows 2000 stub keeps the system's formatter.

Host tests exercise the debug filter and literal output, the formatter's bounds, the final table and lookup on both outcomes of its registration. The linked images are held to their import lists.

#### Interim WDM level on Windows 98 and Me

This subsection supersedes the 98-family level override in this record and
in record 0083, sections 4.2 and 4.3. At options 1 and 2, WKW120.VXD
withholds the level name. IoIsWdmVersionAvailable gives the system's own
answer for every (major, minor) pair, by import and by lookup. It answers
FALSE for WDM 1.10, 1.20 and 6.00 on Windows 98 First Edition, Second
Edition and Me. Drivers must probe the exports they need. All other
exports keep their publication rules. Windows 95 and Windows 2000 keep
their existing level rules.

The supplemental version helpers still use the option's tier when the
required bindings are complete. At option 1, PsGetVersion and RtlGetVersion
report 5.1.2600. At option 2 they report 6.1.7601 Service Pack 1 and
RtlIsNtDdiVersionAvailable answers TRUE through NTDDI_WIN7SP1. A driver
that gates on these version answers can still take its NT path.

The [follow-up emulator readings](../testing/followups13-emulator-readings.md)
confirmed the option 2 version answers and native WDM import replies on
Second Edition and Me. On Second Edition at option 1, the native WDM
import replies passed and the supplemental version helpers returned
4.10.2222 on two boots. The discrepancy with the specified 5.1.2600
and its fix are tracked in
[issue 0012](../issues/0012-win98se-option-1-version-helpers.md).

A raised 1.10 answer selects a thread-object join in the RDC USB function
drivers. Earlier emulator readings tied the raised answer to teardown
faults in VWIN32.VXD at 0028:C00312EE on Windows 98 Second Edition during
controller disable and at C0030BA2 on Me during controller removal. Source
inspection identifies the function-driver joins as likely callers. The
fault readings did not identify the waiting driver or the waited object.
First Edition is withheld with them. No First Edition fault or interim
reading has been made. Restore the override once waits on system-thread
objects are exact on the 98 family.

Emulator readings for the withheld-level build covered options 1 and 2 on
Windows 98 Second Edition and Me and an option 0 control on Second
Edition with the supplement registered. The images were built from
`e58ce8be1` and a rebuild at `7424bf9f0` was byte-identical. All five
jobs printed the same SHA-256 hashes:

- `WKW120.VXD` `929830420daea18784e982956c07cf8270395e482bbb4e09fb5941f00c780cc8`
- `WKW120.SYS` `65acee6d20658060611f1752d1ba0998c22b3bc226ffee483754b105e1866f53`
- `WKW1209.SYS` `751acd5a343869efdde463a2f7c69ba9783e810231227823278acb762d759ea7`

Each line is a single QEMU reading. Exit codes are in
`cm-disable`, `cm-enable`, `cm-remove`, `cm-rescan` order. The endings
followed the later "unplug stick" step while a write was in progress.

- `w120td2-98se-o1`, Windows 98 Second Edition, option 1, exits 0/0/0/0. Repeated disk write/read errors, then an 85-minute queue timeout.
- `w120td2-98se-o2`, Windows 98 Second Edition, option 2, exits 0/0/0/0. Recovered from disk write/read dialogs and reached normal shutdown. The rig returned 1 after withholding input for three keyboard checks.
- `w120td2-me-o1`, Windows Me, option 1, exits 2/0/0/0. The rig stopped on Windows' "The volume that was removed had open files" warning, which it recognised as a blue screen.
- `w120td2-me-o2`, Windows Me, option 2, exits 2/0/0/0. Repeated disk read/write errors, then an 85-minute queue timeout.
- `w120td2-98se-o0`, Windows 98 Second Edition, option 0, exits 0/0/0/0. Disk errors followed by exception 0D at 0028:C00015D9 in VMM(01)+5D9, called from 0028:C004B707 in VFAT(01)+9F4B.

All four controller operations returned on every leg with the expected
codes. Me's disable exit 2 also occurs on plain Me. The inventory and
static registration read back on every captured matrix boot. The option
read back as selected for options 1 and 2, and the option value was
absent for the registered option 0 control. These legs read controller
operations and supplement settings. The
[follow-up emulator readings](../testing/followups13-emulator-readings.md)
include a single Second Edition option 1 KMDF 1.9 reading through
framework registration and AX88179 client bind, and a single Second
Edition option 1 bridge v4 reading with six root probes and one
AVStream target DriverEntry completion. The KMDF reading used a
synthetic root node with no adapter. The third-party driver readings
are limited to those paths. First Edition, KMDF client device start
and camera detach remain unread for the interim.

Earlier Second Edition readings saw a VFAT caller on an exception 0D
at VMM+5DC or 0E at IOS+146E with the supplement registered, and the
VMM+5DC screen with the 439 files staged and the VxD unregistered. An
earlier Me reading stopped on the same open-files warning. The registered
option 0 control also reproduced the unplug-under-write failure. All
five jobs used the withheld-level build. The unplug failure is a baseline
outside this change and needs its own queue line.

### 4.3 What the option supplies (question 517)

The names recorded `none` on a system get the approximations of section 4.4, supplied only with the option:

- **On the 98 family** they join the VxD's lists with a flag `option`: detected like every listed name (each with its detector image, so the images grow from 75 by the names recorded `none` on any 98-family system), registered only with the option and only where detected absent. The question 502 names are registered where absent with or without the option. Question 503 splits the remove-lock group by design. `IoReleaseRemoveLockAndWaitEx` keeps its exact default form on First Edition with its three partners and is unavailable on Second Edition and Me in either mode (section 4.4).
- **On 2000** they join the supplement's table (the third step of record 0039, section 3.4's order) only with the option in force for that load of the supplement (section 4.1).
- **The installer and the binder on 2000** (record 0041, section 5): without the option in force, adoption is refused for every import recorded `none` on 2000, as by default; with it, adoption is refused only for an import outside the opted-in binding set (section 4.6). The binder refuses at load any import its table does not carry for that load: a driver adopted with the option and loaded after the option was turned off, or in Safe Mode (section 4.5), fails its load naming the import, as by default.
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
- **Threads** (98 family; `KeAreApcsDisabled` and `KeQueryRuntimeThread` on 2000 too): `KeAreApcsDisabled` TRUE at APC_LEVEL or above and FALSE below, a critical region not seen; `KeEnterCriticalRegion`, `KeLeaveCriticalRegion` (98 first edition) doing nothing (superseded by record [0109](0109-wdm-120-98-family-exact-bindings.md) section 4, which binds the system's private pair after its fingerprint and otherwise refuses both names as `ntoskrnl.exe` imports, a direct `WKW120.SYS` import getting a logged no-op, its section 8): normal kernel APCs are not excluded, so a driver that enters the region and then holds an executive resource, as the resource contract asks, can be reentered by an APC on that thread and deadlock on the resource it holds; the user documents (wording approval in roadmap question 566) state it, and a host test shows the region excluding nothing; `KeQueryPriorityThread` answering 8, the default priority, for every thread at every IRQL, without changing anything: it does not observe the thread's real priority; `KeQueryRuntimeThread` answering 0 and 0.
- **Interrupt lock** (98 family): `KeAcquireInterruptSpinLock` reads EFLAGS into a local variable (by `pushfd`), masks interrupts (`cli`), and returns the current IRQL (`KeGetCurrentIrql`) with the interrupt flag as it found it in the top bit of the KIRQL (an IRQL is at most 31, so bit 7 is free); `KeReleaseInterruptSpinLock` unmasks interrupts (`sti`) only if that bit is set, and does nothing else. No IRQL is raised or lowered and no shared state is kept, so nesting, of the same or another interrupt's lock, needs no storage, and nothing of `NTKERN.VXD`'s `KeRaiseIrql` or `KeLowerIrql` is relied on. These systems run on one processor, so with interrupts masked no ISR runs: the exclusion the contract gives. The limits, stated: the value returned is a token, not only the old IRQL, which a driver that gives it back unchanged, as the contract has it, never sees; the code inside runs at the caller's IRQL with every interrupt masked rather than at the interrupt's DIRQL, so a call there that is legal at the caller's IRQL but waits for an interrupt (none should, at DIRQL) would hang. Host tests: nested acquisitions released in order, an acquisition entered with interrupts already masked leaving them masked after its release, the token's IRQL bits.
- **Remove lock** (Second Edition, Millennium Edition): the rejected `IoReleaseRemoveLockAndWaitEx` design used the Millennium Edition's declared fields (`Removed`, `IoCount`, `RemoveEvent`; `inc/win_me/wdm.h`, 10199): the caller's acquisition released once by the system's `IoReleaseRemoveLockEx` with the caller's tag; then `Removed` set, the initial count taken away by an interlocked decrement of `IoCount`, and, if that leaves it above zero, a wait on `RemoveEvent`, which the system's release sets when the count reaches zero. That the initial count is one and that the system's release sets `RemoveEvent` at zero are inferred (record 0041, question 503, (c)); a wrong inference hangs the removal or lets the object be freed while a holder remains. Question 503 chose to leave the name unavailable on those systems in both modes. Readings of the supplemental remove-lock group there are therefore not owed.
- **Error log** (98 family): `IoFreeErrorLogEntry` doing nothing, the packet left to the system, a small loss of pool per call.
- **Device queue start attributes** (98 family): `IoSetStartIoAttributes` accepted and ignored, `StartIo` called as the system calls it.
- **Eject and power** (98 family). On 98 first edition, `IoRequestDeviceEject` logs the request and takes no action. Once NTKERN's private execution-state path qualifies, `PoRegisterSystemState` and `PoUnregisterSystemState` update its idle policy and manage the supplement's registration handles (record [0109](0109-wdm-120-98-family-exact-bindings.md), section 9). They refuse the operation when that path is unavailable. `PoSetSystemState` combines valid transient flags and forwards them through a delayed work item to the native idle-policy routine captured at initialization. With no native routine it has no effect.
- **Shutdown** (all four). At `PASSIVE_LEVEL`, `PoRequestShutdownEvent` registers the calling thread and returns the shared notification event when the resident supplement has registered for shutdown (`src/kernel/wdxpshutdown.c`). The shutdown dispatch signals the event and waits for registered threads within the shutdown budget. Without a registered notification device the request returns `STATUS_NOT_SUPPORTED`.
- **Bug check callbacks** (98 family): `KeRegisterBugCheckCallback` and `KeDeregisterBugCheckCallback` accepting and never calling, as the driver host does.
- **Registry callbacks** (all four): `CmRegisterCallback` giving a cookie and never calling, `CmUnRegisterCallback` taking it back.
- **Registry and namespace** (98 family): `ZwFlushKey` answering success, the registry flushed when the system flushes it; `ZwOpenSymbolicLinkObject` answering `STATUS_OBJECT_NAME_NOT_FOUND`, `ZwQuerySymbolicLinkObject` `STATUS_INVALID_HANDLE`; `ZwSetInformationFile` answering `STATUS_NOT_SUPPORTED`.
- **Objects** (98 family): `ObGetObjectSecurity` giving no descriptor and `ObReleaseObjectSecurity` nothing to free, the VMM backend's answer.
- **MDL protection on the 98 family.** `MmProtectMdlSystemAddress` returns `STATUS_NOT_MAPPED_VIEW` when the MDL lacks a system mapping, `STATUS_INVALID_PAGE_PROTECTION` for an unrecognized protection, and `STATUS_NOT_SUPPORTED` for unsupported protections or alias operations. It returns `STATUS_INVALID_PARAMETER` above `DISPATCH_LEVEL` if the protection passes the earlier checks. A qualified, owned reservation can change its VMM alias permissions up to `APC_LEVEL`. Read-only protection needs supervisor write protection. A writable request for an unowned system alias can succeed without changing permissions when supervisor write protection is off.
- **MDL protection on 2000.** `MmProtectMdlSystemAddress` validates the mapped span, changes the system alias PTEs and broadcasts a TLB flush. It preserves the high DWORD of PAE entries. The supplement needs the private x86 system PTE layout because 2000 does not export `MmProtectMdlSystemAddress`. It classifies the Write convention at initialization using a native writable system alias of a locked nonpaged scratch page. An ordinary supervisor PDE and a present writable supervisor PTE for the expected PFN are required. The SP3 native mapper templates are 0063h on UP and 0863h on MP, in both paging modes (template RVAs 6E11Ch and 74580h on UP, 75508h and 78450h on MP). SP4 UP uses 0063h as well. Bit 11 selects the split convention. A failed or ambiguous witness leaves the convention unknown. The alias and its backing are released after the sample. The split (MP) and unknown conventions return `STATUS_NOT_SUPPORTED` for `PAGE_READONLY`, `PAGE_EXECUTE` and `PAGE_EXECUTE_READ` before changing any entry. Split writable requests set software Write along with hardware R/W and Dirty. The UP path clears hardware R/W for the no-write modes. Unknown layouts set hardware R/W and Dirty for writable requests without setting software Write. Host tests use fake ordinary, PAE and invalid entries. The UP guest test must observe a protected store fault. The MP guest test must observe the refusal and a still-writable alias.
- **`MmAdvanceMdl`** (98 family and 2000). The supplement returns `STATUS_NOT_SUPPORTED` for a nonzero advance of a foreign system mapping or one that would pass a page locked by an ordinary foreign MDL (`src/kernel/wdxpmdl.h`). There is no partial release of such a foreign lock. A supported advance shrinks the span and shifts the PFNs. XP SP3 tests `MDL_MAPPED_TO_SYSTEM_VA` before moving `MappedSystemVa` (RVAs 5F67Fh, 5F6A5h and 5F6DBh). A pool-only or inherited-only mapping keeps that field unchanged, as the Windows 95 implementation and host tests do. The XP DDK help describes the span change and leaves the field unspecified.
- **Reserved mappings** (all four): the driver host's approximation (record 0040, section 5.2) over the system's `MmMapLockedPages` and `MmUnmapLockedPages`, with the 98 family's `MDL_MAPPING_CAN_FAIL` rule of record 0041, section 4.7. On the 98 family the form is record 0109's (section 6): system address space reserved through the VMM page services, served up to `APC_LEVEL` on the three released builds; the driver host's approximation stays for 2000 and the hosted NT backend (record 0040).
- **WMI** (all four): the eleven `IoWMI` consumer names answering as `kernel/wdmsvc.c` does where no block is registered (on the 98 family refused instead, in both modes: record 0109, sections 6 and 8); on 2000 `WmiTraceMessage`, `WmiTraceMessageVa` answering success with nothing logged and `WmiQueryTraceInformation` `STATUS_NOT_FOUND`; `MmIsVerifierEnabled` answering no verifier and `MmAddVerifierThunks` `STATUS_NOT_SUPPORTED`.

The opted-in binding sets include the available approximations and preserve the question 503 split (section 4.3).

The Windows 2000 MDL provider (`src/kernel/wkw120mdl2k.c`) reads the ordinary or PAE x86 system page tables, including large-page entries, and uses the processor's PAT where present to interpret cache attributes. At initialization it obtains the RAM ranges from `MmGetPhysicalMemoryRanges` when available and classifies the writable PTE layout as described above. The provider uses the source mapping's cache type where it can establish it, checks RAM for incompatible large-page aliases, and validates the PFNs and cache type of the system alias returned by the native mapper. The explicit-cache and protection paths derive the PFN count from `ByteCount` and `ByteOffset` and still check the address span. If the MDL header and full PFN array exceed the 16-bit `Size` field, the legacy `MmMapLockedPages` call goes to Windows 2000 for mapping and its native failure policy.

### 4.5 The mark (question 518)

As on NT, a start that fails under the option must not repeat where the user has no other way back. The mark is REG_DWORD `LevelsPending` = 1 beside the setting.

- **On the 98 family:** the VxD, when the setting opts in, first looks for the mark: found, the option is ignored for this start (logged) and the mark stays until `Kernel32_Initialized`, where it is deleted and the key flushed; not found, it writes and flushes it (`_RegSetValueEx`, `_RegFlushKey`) before it registers anything of the option's, and deletes it and flushes at `Kernel32_Initialized`, when the base's WDM drivers have loaded (an order a guest reading confirms, section 4.10). The VxD loads once per start, so the mark's state is the start's. A write or flush that fails ignores the option for that start. A delete that fails leaves the mark, and the next start ignores the option once; a delete that succeeds and a flush that fails leave the mark's durable state uncertain, logged, and the next start may ignore the option once.
- **On 2000:** no mark. The option there acts only on the drivers the user adopted (record 0039, section 3.2). Safe Mode can still start an adopted driver, admitted by its service name or its group, so the stub reads the kernel's exported `InitSafeBootMode` (exported by all four 2000 builds, `scripts/imports/systems/w2k-*`; a guest reading owed that it is nonzero in each Safe Mode) and, when it is nonzero, gives the supplement the option off for that load (`WkW120SetOptions(0)`), whatever the setting says: the target binds as by default, and one that needs an approximation fails its load naming it. From Safe Mode the user turns the option off with `HOSTCTL wdm120 off` or the registry editor; the user documents (wording approval in roadmap question 566) say so. This is question 518's (a).

### 4.6 The checks

`native_surface.py` gains an `Approx` column in its kinds table (`src/qa/native_kinds.csv`): the approximation's file or `-`; `verify` fails a row recorded `none` on a system with no approximation, the split remove-lock row excepted. A file name proves nothing, so the build generates, per system, the binding sets (default and opted in: the names registered or bound, each with its implementation) from `native.csv` and the kinds table, and checks each against the export list of the linked `WKW120.SYS` and its import allow list (an approximation's calls are common names, as every supplied row's are); the VxD's list generator (record 0041, section 7) writes the `option` and held flags from those sets, and a separate entry for `IoIsWdmVersionAvailable`. The default exact bindings, the 98 first edition remove-lock group among them, are checked unchanged by the option. The same generation writes, per system, whether its opted-in set is complete (every absent name bound, none held); the supplement's `IoIsWdmVersionAvailable` reports 1.20 with the option only on a system marked complete, which the VxD tells it from the running system's detections and the stub from the 2000 set, and a test fails the image if a system is marked complete while a held name is absent there. Altered copies: an approximation missing from the export list, a held name in an opted-in set, a system marked complete with a held name, a default exact binding changed. No level constant of the supplement's is checked by `levelcheck`: on these systems the reported level is this rule's, and each name's readiness is `native.csv`'s.

Amendment (record 0109, with WDM 6.00 on the 98 family, record 0083; maintainers: "Level, skip refused"). A name that record 0109 refuses on the 98 family with its reason recorded (class C: the eleven `IoWMI` consumers, `ExAcquireSharedWaitForExclusive`, `IoReportTargetDeviceChangeAsynchronous`, `IoRequestDeviceEject` and, among the XP additions, `KeReadStateMutex`, `ZwYieldExecution` and the two bug check reason callbacks) is outside the completeness test, as the XP additions are (record 0063, section 4): it stays held, so it is never registered and a driver importing it is refused at load with the refusal logged, but its absence no longer keeps the set incomplete. The list marks such a name with a refusal flag beside the held flag (`W120_REFUSED` in `src/installer/wkw120list.py`, `WKW120_FLAG_REFUSED` in `src/kernel/wkw120vxd.h`); a hold of question 502 carries the held flag alone and still counts. With the option 98 First Edition, Second Edition and Millennium Edition so report 1.20 (6.00 with the 6.00 option, record 0083). On these systems `MmGetSystemRoutineAddress` answers a refused name from the system alone, never with a form of the supplement's: NULL where the system has none. The generated sets (`wkw120-sets.txt`) and `levelcheck` apply the same rule; host tests fail on the earlier rule.

### 4.7 Setup and afterwards (question 519)

The supplement's installer (record 0039, section 5, step 6) offers the same unselected choice. Draft text for the maintainers' approval: "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On this system the WDM 1.20 services it lacks are added, and some of them are approximations that do less than Windows XP does. Leave this off unless a driver needs WDM 1.20." It writes the setting; the uninstaller removes it with the kit's key. `HOSTCTL wdm120 on|off` on 2000 writes the same value (on NT 3.1 to 4.0 it writes the host's, record 0040, section 5.2); on the 98 family the user changes it with the registry editor, the user documents (wording approval in roadmap question 566) saying where.

### 4.8 Tests

Over the VxD's fake loader: without the option nothing flagged `option` registered and `IoIsWdmVersionAvailable` not registered; with it, the flagged names detected absent registered, held names not, and `IoIsWdmVersionAvailable` registered after the ordinary tables on a fake system whose set is complete, and not registered on one whose set is not, where the static bind and the lookup both keep the system's answer; a mark found ignoring the option; a mark write, flush and delete each failing; each registration and each rollback removal failing, with the array published as section 4.9 says. Over the supplement's fake system: `IoIsWdmVersionAvailable`'s static and looked-up answers together with and without the option, on a complete and an incomplete system; `WkW120SetOptions` after initialization ignored; each approximation's answer and its call of the system's names, as section 4.4 lists. Over the stub's fake 2000: a `none` name bound with the option and refused without, and refused after the option is turned off and the supplement loaded again; the installer's decisions both ways; `InitSafeBootMode` nonzero giving the option off for that load; every adopted service unloaded and another loaded after the setting changed, the new load reading it. The private interfaces' races: a setter racing the initialization (the configuration either taken whole or refused), a caller seeing the state running and reading the kept status, a failure kept; the registered-name snapshot read by a lookup before and after its publication.

### 4.9 The supplement's private interfaces

Records 0039 and 0041 give `WKW120.SYS` two private exports, `WkW120Initialize` and `WkW120SetSystemLookup`. The option adds `WkW120SetOptions` (section 4.1), and the lookup of record 0039, section 3.4, needs to know which supplement names the VxD registered, which no interface of those records carries. None of them is in a table list, registered or answered by the lookup.

- **When they are called.** At PASSIVE_LEVEL only: on the 98 family by `WKW120.VXD` at `Device_Init`, on 2000 by a stub's `DriverEntry` (a system thread). On 2000 two stubs' `DriverEntry` calls may run at once on two processors; nothing relies on the processor count or on the loader serializing them.
- **`VOID __stdcall WkW120SetSystemLookup(PVOID routine)`** and **`VOID __stdcall WkW120SetOptions(ULONG options)`** (bit 0 the option): the configuration and the initialization state are guarded together by one guard word taken by an interlocked compare-exchange and spun on (by `KeDelayExecutionThread` of 1 ms on 2000), held only for the few stores: a setter takes the guard, stores its value only while the state is 0 (not begun), and lets go; the initializer takes the guard, copies both settings, moves the state from 0 to 1, and lets go before it runs. So a setter either is taken whole into the copy or changes nothing. A NULL lookup pointer is the 98 family's path (the capability given, not a version number).
- **`NTSTATUS __stdcall WkW120Initialize(VOID)`:** the state is a LONG, 0 not begun, 1 running, 2 done. The caller that moves it from 0 to 1 under the guard runs the initialization over its copy of the settings, which calls no routine that can call back into the supplement, so no recursive entry can occur; it writes the status, then sets the state to 2 by an interlocked exchange, a full barrier, so that the status, the frozen configuration and every static datum it set are seen by any caller that reads 2. Every caller reads the state by an interlocked operation (a compare-exchange that changes nothing), never by a plain read, before it uses the status or any initialized datum. A caller that reads 1 waits: on 2000 by `KeDelayExecutionThread` of 1 ms in a loop, on the 98 family (one caller, the VxD) never; then it returns the kept status. A failure is kept and returned to every later call of that load and never retried. Initialization sets up only the image's static data, releases anything temporary before it returns, and on failure leaves nothing set up; freeing the image is its whole cleanup.
- **The load's lifetime.** On 2000 the supplement is a static import of the stubs and is unloaded after the last stub unloads (record 0039, section 3.2); a later load is a fresh image and reads the setting afresh (section 4.1). The initialization's only state outside the image is none: it reads the registry and writes nothing. On the 98 family the library is never unloaded once registered, and the mark is the VxD's (section 4.5).
- **`VOID __stdcall WkW120SetRegistered(const WK_W120_REGISTERED *names, ULONG count)`** (98 family): `WK_W120_REGISTERED` is `{ const char *Module; const char *Name; PVOID Address; }`, the module `ntoskrnl.exe` or `hal.dll`. The VxD calls it once per library, when that library's registration has ended, with the names of every table of the library that is registered then: all of them after a success; after a failed registration whose rollback removed every table, not at all; after a rollback whose removal failed, the names of the tables still registered, since their exports stay callable. Failure of the final default replacement leaves the earlier tables registered and published. The array and its strings are in the VxD's locked data for the life of the system and are complete before the call. The supplement publishes them by building a snapshot (the pointer and the count in one record of its own) and storing the snapshot's address with one interlocked exchange; the lookup reads that address once, by an interlocked read, and uses only that snapshot. A name becomes answerable by the lookup only at that publication, after its table is registered; before it, the lookup gives the native import for a replacement and NULL for a new name, a window at `Device_Init` before any driver loads. A second call is ignored. The lookup answers a supplement name on the 98 family only if it is in the array; `IoIsWdmVersionAvailable` and `_snprintf` in it are the replacements of section 4.2. A second argument is not needed for completeness: the VxD tells the supplement whether the running system's opted-in set is complete by registering `IoIsWdmVersionAvailable` only then (section 4.6), and the supplement's level routine answers 1.20 only when its own name is in the published snapshot; on 2000 the stub's generated table says whether the 2000 set is complete. On 2000 it is not called, and the supplement's names the stub may bind are those its generated table carries for 2000 (record 0039, section 3.2).

### 4.10 The readings owed

The question 502 behavior readings are recorded in the [probe record](../testing/wdm-120-q502-probe-plan.md). Readings still owed follow. On each of 98 first edition, Second Edition and Millennium Edition: a start with the option, one without, and the start after a mark was left (the option ignored, then the mark removed); the mark's write and removal surviving a restart; the base's WDM drivers loaded by `Kernel32_Initialized`; a test driver's static `IoIsWdmVersionAvailable` and its lookup answering together with the native level under section 4.2 (the static checks at options 1 and 2 on Second Edition and option 2 on Me are recorded above); an advance of an unmapped MDL and its unlock, and a mapped MDL refused by `MmAdvanceMdl` then unmapped, unlocked and freed by the system as usual; an interrupt lock held across the device's interrupt. On 2000: an adopted driver loaded with and without the option, its static `IoIsWdmVersionAvailable` and its lookup answering 1.20 together with the option and 1.10 without; every adopted service unloaded and one loaded again after the setting changed, the new load taking the new setting; a Safe Mode start, minimal and with networking, with an adopted driver admitted by its service name and one admitted by its group, each loaded with the option off whatever the setting. Acceptance for each: the answer this record states, read in the guest's log.

The PortCls readings on each of the three 98-family guests are listed in
section 4.12. They cover the loader log, the XP driver's first synchronized
call and start, and the option-off binding.

### 4.11 Boot dependencies of the common import table

Record 0041, section 3.1 and question 509, drops four unused WMI
forwarders from the static imports. `WMIDRV.sys` could not bind the
first forwarder at the 98-family VxD's `Device_Init`; see
`docs/testing/wdm-120-xp-drivers.md`. Registration still runs at
`Device_Init` before CONFIGMG. The mark is still removed at
`Kernel32_Initialized`. Test a supplied PE import just after
registration, then the static and lookup levels and the mark at
`Kernel32_Initialized`. The WMI imports are outside the partial
lookup on the 98 family. They are native names and do not enter
the question 502 gates or the opted-in completeness test.

Record 0041, section 3.2 and question 510, also makes the native
imports used by initialization share the common lookup slots.
The loader must bind those slots before the VxD calls
`WkW120Initialize`. The option order and mark lifetime stay as
described in sections 4.5 and 4.9.

### 4.12 PortCls interrupt synchronization before Connect

**Status:** agreed by the maintainers' answer to question 582.

With the option on, the 98-family supplement overrides
`portcls.sys!PcNewInterruptSync`. An XP driver can call
`IInterruptSync::CallSynchronizedRoutine` before `Connect` to access its
device under a lock. The two Windows 98 PortCls versions pass a null
interrupt to `KeSynchronizeExecution`; Millennium Edition invokes the
callback through an uninitialized record. The public PortCls interface
gives no way to replace this one method on a native object. The supplement
uses the native factory and copies the eight slots of
`IInterruptSyncVtbl` plus slot 8 when slot 3 starts with a fixed,
relocation-free prefix from one of the three media images. Slot 8 is
the native `CInterruptSync::Init` method that the factory calls before
returning the object. The two Windows 98 images
share a prefix. The saved native table's slot 4, `GetKInterrupt`,
determines whether the object is connected.

The Windows 98 DDK's `VXDLDR.H` (record 0039, section 2) documents
`_PELDR_LoadModuleEx` and `_PELDR_LoadModule2`. The latter can report
unresolved imports during a load attempt. The loader interface provides
no import-directory reader for an unloaded image. The VxD therefore
takes references in dependency order: KS.SYS, DRMK.SYS when present,
then PORTCLS.SYS. It tries SYSTEM32\\DRIVERS and then SYSTEM, using
KEEP_INIT and matching the handle of any already resident module.
DRMK.SYS imports KS.SYS. PORTCLS.SYS imports KS.SYS on all three media
images and DRMK.SYS on Millennium Edition. If neither folder opens
DRMK.SYS, the VxD lets the PortCls load decide whether it was required.
Other loader errors stop setup if neither folder supplies a matching
module.

The VxD resolves the native factory before publishing the alias. Its
ordinal base of 0x100 is above all three native export ranges. The alias
assumes the loader gives a registered table precedence over a name
exported by the resident PORTCLS.SYS image itself. The guest must read
the bound address to determine precedence. If the image wins, the
native name stays bound. The VxD logs the native and registered
addresses on success. It logs the failed operation and the loader
return code where available, then releases its references in reverse
order on failure. On success the references remain pinned for the life
of the registration, including on opted-in boots without an audio
device. The registration is private to the 98-family VxD and is outside
the WDM level completeness check and the Windows 2000 stub lists.

By question 582, the PortCls alias is an additional opt-in exception
to record 0039, sections 3.1 and 3.6.
The PortCls alias adds no kernel routine lookup override. For
`IoIsWdmVersionAvailable`, see the interim in section 4.2.

The supplement keeps one nonpaged copy per native interface table for
the life of the system. If it cannot allocate a needed copy, it releases
the newly created object and returns insufficient resources. A connected
object calls the saved native slot with its original arguments. Before
connection the callback runs at DISPATCH_LEVEL under one supplement
spin lock. This avoids relying on a private object lock or allocating
per-object state. The lock serializes callbacks across PortCls objects
and does not serialize with Connect or RegisterServiceRoutine. Nested
unconnected calls on different objects would deadlock. The ES1370
callback is a device register accessor and does not make a nested
synchronized call. The supplement passes through the callback status
as a design choice. The native Millennium Edition unconnected path
returns STATUS_SUCCESS, and the XP return behavior is unread. Above
DISPATCH_LEVEL the supplement's unconnected method returns
STATUS_UNSUCCESSFUL. Objects from unrecognized builds keep their
native tables.

The build uses the C declaration in `src/kernel/msvc/portcls.h`,
drawn from mingw-w64's `portcls.h` with WDK 7.1 method order, as that
header records. The x86 build uses stdcall for the factory and callback.
The Windows 2000 DDK's `ntddk.h` gives the spin-lock IRQL contract.

Host tests cover the factory, native GetKInterrupt, the byte-match
path, unconnected calls at and below DISPATCH_LEVEL, refusal above it,
and sharing a copy across instances. Optional media checks read the
prefixes at RVA 0x1940, 0x1DF0 and 0x263E, respectively, verify that
the relocation fixups leave them intact, and verify vtable slot 3 at
RVA 0x6BB4, 0xBC4C and 0xA7FC, respectively. The VxD test covers opt-in,
dependency order, matched resident handles, diagnostics and reverse
release on failure.

On each of the three 98-family guests with the option on, capture the
VxD's registration or failure log at Device_Init. Compare the XP ES1370
driver's bound factory with the native and registered addresses from
that log, then read its first synchronized call and start. Acceptance
requires successful dependency loading and registration, binding to
the registered address, and a successful first synchronized call and
start. With the option off, confirm that the VxD skips PortCls setup
and the stock binding is kept.

## 5. What stays

Without the option, every system as records 0006, 0039, 0040 and 0041 have it: no system name replaced on the 98 family, the system's level answered, the names recorded `none` refused. NT 3.1 to 4.0's option as record 0040 built it. Windows 3.x untouched.

## 6. Steps

1. Windows 95: the setting, the level, the approximation table, `wdmcpu.c`, the gate (section 3), with the user documents and the installer's section.
2. The supplement's approximations and `IoIsWdmVersionAvailable` (section 4.2 to 4.4) in `WKW120.SYS`, after its default build (record 0041).
3. The VxD's option, flags and mark (sections 4.3, 4.5), after the VxD's default build.
4. The stub's option, after the stub.
5. The installers and `HOSTCTL wdm120` on 2000.

## 7. Questions

- **512: the setting on Windows 95** (section 3.1). (a) `[WINWDM] WdmApproximate=1` in `SYSTEM.INI` beside `WdmMaxLevel`, ignored on Windows 3.x; (b) a registry value. **Recommended: (a)**: `WINWDM.386`'s settings are `SYSTEM.INI`'s, read at `Device_Init` where the level is chosen.
- **513: a mark on Windows 95** (section 3.3). (a) None, the line taken out at the command prompt; (b) a mark as on NT, written to the registry at each opted-in start. **Recommended: (a)**: the setting is a text line any start of MS-DOS can reach.
- **514: the Windows 95 setup** (section 3.6). (a) The Explorer installer's section offered on Windows 95, writing `SYSTEM.INI`, removed by the uninstaller only under the kit's record; (b) no setup choice, the documents only. **Recommended: (a)**: the maintainers asked for the same opt-in as NT's, which has a setup choice.
- **515: the setting on the four** (section 4.1). (a) One value in the kit's settings key on all four, given to the supplement by `WkW120SetOptions` before its initialization, read once per start on the 98 family and once per load of the supplement on 2000; (b) a value in each system's own place (the VxD's key, the stub's service key). **Recommended: (a)**: one place, the one the installers already write for NT.
- **516: the level on the 98 family** (section 4.2). (a) The supplement's `IoIsWdmVersionAvailable` registered over the system's with the option, the one system name replaced and only then; (b) the system's answer kept, the option supplying names only. **Recommended: (a)**: the maintainers' answer reports 1.20 with the option, which only the name's answer can do.
- **517: the names not supplied, under the option** (sections 4.3, 4.4). (a) Every name recorded `none` approximated as section 4.4 has it, with the option only; (b) only some, the rest still refused. **Recommended: (a)**: the maintainers' answer supplies the names that are partial or missing under approximations.
- **518: the mark on the four** (section 4.5). (a) `LevelsPending` on the 98 family, written by the VxD and taken away at `Kernel32_Initialized`; none on 2000, where the option touches only the adopted drivers and the stub turns it off in Safe Mode; (b) a mark on 2000 as well, kept across loads of the supplement within a boot. **Recommended: (a)**: the 98 family's setting is reached only through the registry with the system up, while on 2000 Safe Mode, with the option off there, and `HOSTCTL` give the way back, and a mark across loads would need state outlasting the image.
- **519: setup and afterwards on the four** (section 4.7). (a) The supplement's installer's unselected choice, `HOSTCTL wdm120` on 2000, the registry editor on the 98 family; (b) the installer only. **Recommended: (a)**: as NT's option is changed afterwards.


- **582: additional PortCls override on the 98 family** (section 4.12). May the WDM 1.20 opt-in also override `portcls.sys!PcNewInterruptSync` for the recognized native PortCls builds? **Answered** (maintainers): yes.

### Question 565 and the Windows 95 ceilings

The installer decision (maintainers) follows this record where question 53's older 1.00 policy differs. Setup defaults to WDM 1.00. With the explicit approximate opt-in it offers WDM 1.05, 1.10 and 1.20 with a warning. The opt-in enables the approximate services, and WdmMaxLevel sets the reported ceiling independently. See record 0006, section 13.
