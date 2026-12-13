# WDM 6.00 on Windows 9x: host tests and QEMU readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What design record 0083 built, what each test and reading checked, and what was not read. Every guest reading is a single emulator reading on QEMU (TCG, no real hardware), taken through the shared guest queue, read from the emulator's debug console (port 0xE9) and the configuration manager's devnode status. The raw captures (serial, debug console, screens, floppy files, `inputs.json` with the SHA-256 of every file staged) are kept by the lane until the maintainers confirm the merge.

## 1. What was built

- `src/kernel/wdm600.c`, `wdm600.h`, `wdm600irq.h`, `wkw600plat.c`: tiers A and B of record 0083, one portable table `Wk600Exports`, each name exact where the system allows and an approximation only where a facility is missing, named in `approximations.md` of this folder's `wdm-600-surface`.
- The level: `WdmApproximate=2` (`SYSTEM.INI` `[WINWDM]` on Windows 95, the REG_DWORD of the kit's key on the 98 family), `WK_WDM_IMPLEMENTED_600` (0x600); `IoIsWdmVersionAvailable(6, 0)` TRUE and `(6, 1)` FALSE; `RtlGetVersion`, `PsGetVersion`, `RtlVerifyVersionInfo`, `RtlIsNtDdiVersionAvailable` and `RtlIsServicePackVersionInstalled` report Windows 7 SP1 (6.1.7601, `NTDDI_WIN7SP1`) under the option and 5.1.2600 under the 1.20 option.
- Windows 95: `WINWDM.386`'s resolver reads the table only under the option (`vxd_lookup.c`, `vxd_loader.c`).
- The 98 family: the 6.00 tier of `WKW120.SYS` and `WKW120.VXD` (name list `wkw120list-600.txt`, detectors), the remove-lock family registered together with the option so that 98 Second Edition and Millennium Edition are complete (record 0083, question 717), the level and the version forms registered last and only from one committed result.
- Setup: a choice of three on Windows 95, 98 First Edition, 98 Second Edition and Millennium Edition (the system's own level, approximate 1.20, approximate 6.0); a user-owned `WdmMaxLevel` below the choice is asked about before anything is written.
- `WKWDFX.EXE`, the extractor of the user's own KMDF framework files, its host tests, its Win32 build: until the rebase onto v1.3 a stop-gap copy, read in sections 3.6 and 3.7; since then the canonical tool of record 0095 from v1.3, whose 9x reading is owed (record 0083, section 6).
- Probes: `WKW69T.SYS` (every tier A and B name, 91 checks), `WKW69L.SYS` (the six version calls), `WKW69B.SYS` (the default-level reader), `src/qa/wkw69t_judge.py`. The readings of sections 3.1 to 3.7 ran them under their earlier names `WKW600T.SYS`, `WKW600L.SYS` and `WKW600B.SYS`, renamed from section 3.8 on so that they do not clash with the NT side's `WKW600T`.

## 2. Host tests

`make -C src check` exits 0 on the branch head (the raw output is kept): `wdm600_test` (1448 checks), the extended `wkw120`, `wkw120opt`, `wkw120plat`, `wkw120stub`, `wkw120vxd` suites, `vmm_sched_test` (368), `vmm_irq_test`, `vmm_pnplife_test`, `wkwdfx_test`, `wkwdfx_remove_test`, `vercap_test`, the surface and level gates over the 6.00 tier (`native_surface.py`, `wdm_level_surface.py`, `native600` generated sets: complete for 98 FE, 98 SE and Me), the installer's checks (`check_nsis.py`, `nsis_option_test.py`, `setup_desktop_policy_test.py`, `tests/test-check-nsis.py`) with their altered copies, `check-imports.py` over every built image and over `WKWDFX.EXE`, `check-text.py`, `check-lists.py`.

## 3. Guest readings

Bases: Windows 95 RTM (4.00.950) and OSR2 (4.00.1111) of the 95 base folder, 98 First Edition, 98 Second Edition and Millennium Edition of the shared bases (SHA-256 of each recorded by the queue). Built from branch commit c23d4492 and its parents (before the rebase onto v1.3; the image hashes identify the build); the staged images are those of the table's hash column.

### 3.1 The 6.00 option, the full probe (every tier A and B name, level at once)

The Windows 98 FE, 98 SE and Me rows reporting wdm60=1 in this and the
following sections were read before the interim in [record 0042, section
4.2](../design/0042-wdm-120-opt-in.md#interim-wdm-level-on-windows-98-and-me).
That interim supersedes their level expectations. Read WDM 1.10, 1.20
and 6.00 as FALSE with either option, and read the version helpers by
the tier: 5.1.2600 with win7=0 at option 1, and 6.1.7601 Service Pack 1
with win7=1 at option 2. Judge the 98-family WKW69T and WKW69L logs with
`--system 98 --expect-level 6.00` for option 2 or
`--system 98 --expect-level 1.20` for the WKW69L option 1 leg. WKW69T
imports the option 2 services. WKW69L looks up the version helpers
independently of the WDM level. These are probe expectations for new
readings.

| Job | Reading | Result | Images |
|---|---|---|---|
| `wdm6-9x-95rtm-six-i1` | Windows 95 RTM, WKW600T, option 6.00 | 91 checks, 0 failures, wdm60=1, version 6.1.7601 | WINWDM.386 65122dff93f7c735, WKW600T.SYS 42337d208af87fb3 |
| `wdm6-9x-95osr2-six-i1` | Windows 95 OSR2, WKW600T, option 6.00 | 91 checks, 0 failures, wdm60=1, version 6.1.7601 | WINWDM.386 65122dff93f7c735, WKW600T.SYS 42337d208af87fb3 |
| `wdm6-9x-98fe-six-i1` | Windows 98 FE, WKW600T, option 6.00 | 91 checks, 0 failures, wdm60=1, version 6.1.7601 | WKW120.SYS 218fdcc62255f1d8, WKW120.VXD 9db30197ee38c451 |
| `wdm6-9x-98se-six-i1` | Windows 98 SE, WKW600T, option 6.00 | 91 checks, 0 failures, wdm60=1, version 6.1.7601 | WKW120.SYS 218fdcc62255f1d8, WKW120.VXD 9db30197ee38c451 |
| `wdm6-9x-me-six-i1` | Windows Me, WKW600T, option 6.00 | 91 checks, 0 failures, wdm60=1, version 6.1.7601 | WKW120.SYS 218fdcc62255f1d8, WKW120.VXD 9db30197ee38c451 |

Each reads the level and the version numbers in the probe's `DriverEntry`, with no step between Setup's choice (staged here as the option value) and the driver's start. All five systems answered 6.0 TRUE, 6.1 FALSE, 1.10 and 1.20 TRUE, `RtlIsNtDdiVersionAvailable` for Windows 7 TRUE and Windows 8 FALSE.

### 3.2 The default level is unchanged (baseline probe, option absent)

| Job | Reading | Result | Images |
|---|---|---|---|
| `wdm6-9x-95rtm-off-b-i1` | Windows 95 RTM, WKW600B, default level | 1 checks, 0 failures, wdm60=0, no version call | WINWDM.386 65122dff93f7c735 |
| `wdm6-9x-95osr2-off-b-i1` | Windows 95 OSR2, WKW600B, default level | 1 checks, 0 failures, wdm60=0, no version call | WINWDM.386 65122dff93f7c735 |
| `wdm6-9x-98fe-off-b-i1` | Windows 98 FE, WKW600B, default level | 1 checks, 0 failures, wdm60=0, no version call | WKW120.SYS 218fdcc62255f1d8, WKW120.VXD 9db30197ee38c451 |
| `wdm6-9x-98se-off-b-i1` | Windows 98 SE, WKW600B, default level | 1 checks, 0 failures, wdm60=0, no version call | WKW120.SYS 218fdcc62255f1d8, WKW120.VXD 9db30197ee38c451 |
| `wdm6-9x-me-off-b-i1` | Windows Me, WKW600B, default level | 1 checks, 0 failures, wdm60=0, no version call | WKW120.SYS 218fdcc62255f1d8, WKW120.VXD 9db30197ee38c451 |

### 3.3 The 1.20 option (version calls)

| Job | Reading | Result | Images |
|---|---|---|---|
| `wdm6-9x-95osr2-on-l-i1` | Windows 95 OSR2, WKW600L, option 1.20 | 6 checks, 0 failures, wdm60=0, version 5.1.2600 | WINWDM.386 65122dff93f7c735, WKW600L.SYS 028320369ba909fe |
| `wdm6-9x-98se-on-l-i1` | Windows 98 SE, WKW600L, option 1.20 | 6 checks, 0 failures, wdm60=0, version 5.1.2600 | WKW120.SYS 218fdcc62255f1d8, WKW120.VXD 9db30197ee38c451 |

### 3.4 Refusal without the option

`WKW600T.SYS` (every tier A and B name) with the option absent on 98 Second Edition, Millennium Edition and 98 First Edition (`wdm6-9x-98se-off-t-b1`, `wdm6-9x-me-off-t-f1`, `wdm6-9x-98fe-off-t-f1`): the devnode ends at configuration manager problem 2 (status 088006a5), no probe line on the debug console: the system's loader refuses the image for its missing imports. `NTKERN.VXD` prints no import name, so the name is not read here; that this is the loader's refusal and not a start failure of the probe is the same inference record 0040's probe-loader rig drew (`docs/testing/probe-loader-98se-rig.md`). On Windows 95 the same image is refused naming the first missing import in `WINWDM.386`'s log (`wdm6-9x-95osr2-off-l-h1`, `wdm6-9x-95rtm-off-l-h1`: `ntoskrnl.exe!RtlIsServicePackVersionInstalled`).

### 3.5 What the earlier readings found

- Windows 95 OSR2 (`wdm6-9x-95osr2-six-1`, early build): 87 of 90 checks, failing `KeEnterGuardedRegion`, `KeAreAllApcsDisabled`, `KeAreApcsDisabled`: the loader found the legacy `KeAreApcsDisabled` (always FALSE) before the 6.00 name; fixed in the resolver, the host test now reproduces it.
- 98 First Edition, Second Edition, Millennium Edition (`wdm6-9x-98se-six-b1`, `-me-six-b1`, `-98fe-six-b1`): 90 of 91, failing `ExSetResourceOwnerPointerEx`: `NTKERN.VXD` exports no owner-pointer routine, so the form cannot hand the resource to another owner; the approximation is named (`approximations.md`) and the probe expects it.
- Windows 95 RTM: the 98 boot floppy's DOS and the OSR2 boot floppy both refuse the RTM disk ("The compression driver cannot be set up correctly"); the rig imports the registry from `AUTOEXEC.BAT` before Windows starts (the disk's own DOS), then answers the startup menu left by the stopped first boot.

### 3.6 The extractor `WKWDFX.EXE` on the user's own coinstallers

Run on each guest (`wdm6-9x-95rtm-wdfx-i1`, `-95osr2-wdfx-i1`, `-98fe-wdfx-i1`, `-98se-wdfx-i1`, `-me-wdfx-i1`) against the Windows Driver Kit 8.1's `WdfCoInstaller01007.dll`, `01009.dll` and `01011.dll` (the user's files, staged on the guest disk only, never tracked): 98 First Edition, 98 Second Edition and Millennium Edition laid `wdfldr.sys` and `wdf01000.sys` of KMDF 1.7.6001.0 and 1.9.7600.16385 into a folder of the guest's own, verified their versions, wrote the registry values (`K*.REG` and `S*.REG` exports kept) and removed them; the 1.11 coinstaller is refused with a message naming the folder form (its cabinets hold the files as delta patches that need the Windows 7 or later `expand.exe`). Windows 95 RTM and OSR2: `cabinet.dll` is not on the base (FDI load code 1157), so the tool refuses with the same folder-form message. The three extractor fixes taken from the sibling lane's reading, the per-open FDI cursor, `/NOREG`, the appended-cabinet rule (the 1.7 update package has a 9697-byte tail) and the removal preflight were each found by a guest or a host run with the real files; the last two small edits (a partial FDI lookup frees `cabinet.dll`, a longer registry text is refused) have host tests and no guest reading.

### 3.7 The option-gated build (images of branch commit 700d6f7e, whose images are those of 80bf1dd4; built before the rebase onto v1.3)

Image SHA-256 (the staged payload): `WINWDM.386` 5a77f1ace099087f489dc13029aca193096d844f28783a7a759f3730e71cae91 (282722 bytes); `WKW120.SYS` cd13f483710882348957b75b90e8f75c421e1327871daa67f1a1b0c5e72babbb (163840); `WKW120.VXD` 9db30197ee38c451a7e721e028c2b855caee091b53e3bd1f77d51d1f9dac00ad (30205, unchanged); `WKW600T.SYS` 42337d208af87fb3dd7b5e94fbe3be2cd3d92c5dcf930e9cadce0107a45d0607 (28672); `WKW600L.SYS` 028320369ba909fedd7445ce7afd7d3711f600cc8fef5cf3abf3a4ed040704f8 (24576); `WKW600B.SYS` 408b4cdf9c4e32895b2155e2b14ec5d5e7bce8b3f1a957775130262dc54b5733 (24576); `WKWDFX.EXE` 0d6583d24da2265ec738fa9f37190ab144f9ac28cd69aed48996332338ee9540 (27136). Each guest job ran on the queue's own copy of these files.

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-95rtm-six-r3` | Windows 95 RTM, WKW600T, option 6.00 | 0 failures, wdm60=1, 6.1.7601, win7_sp1=1, win7_sp2=0 |
| `wdm6-9x-95osr2-six-r4` | Windows 95 OSR2, WKW600T, option 6.00 (the r3 reading failed on this PC for want of the base; rerun on the second machine) | 0 failures, wdm60=1, 6.1.7601, win7_sp1=1, win7_sp2=0 |
| `wdm6-9x-98fe-six-r3`, `-98se-six-r3`, `-me-six-r3` | Windows 98 FE, 98 SE, Me, WKW600T, option 6.00 | 0 failures each, wdm60=1, 6.1.7601, win7_sp1=1, win7_sp2=0 |
| `wdm6-9x-95rtm-off-b-r3`, `-95osr2-off-b-r3`, `-98fe-off-b-r3`, `-98se-off-b-r3`, `-me-off-b-r3` | WKW600B, default level (option absent) | 0 failures each, wdm60=0, wdm100=1, wdm110=0, wdm120=0, no version call |
| `wdm6-9x-95osr2-on-l-r3` | Windows 95 OSR2, WKW600L, option 1.20 | 0 failures, wdm60=0, version 5.1.2600 (PsGetVersion, RtlGetVersion) |
| `wdm6-9x-95osr2-off-l-r3`, `wdm6-9x-95rtm-off-l-r3` | Windows 95 OSR2 and RTM, WKW600L, option absent | refused at load, as expected: the refusal lists `ntoskrnl.exe!PsGetVersion`, `ntoskrnl.exe!RtlGetVersion` and `ntoskrnl.exe!RtlVerifyVersionInfo` (the job's own "missing DONE" is the probe never running) |
| `wdm6-9x-98se-wdfx-r3` | Windows 98 SE, `WKWDFX.EXE` on the 1.7, 1.9 and 1.11 coinstallers | 1.7.6001.0 and 1.9.7600.16385 verified, laid into a guest folder, registry written and removed; 1.11 refused with the folder-form message, as in section 3.6 |

The off-l readings are the guest proof that Windows 95 without an option binds no version call: the earlier build's refusal named only the two NTDDI names; the fixed build also refuses `PsGetVersion`, `RtlGetVersion` and `RtlVerifyVersionInfo` while the option is absent. The 98-family default-level refusal (section 3.4) is unchanged. Earlier passes of the same build (all 0 failures): the 6.00 option on 95 RTM, 98 FE, 98 SE and Me, the default level on 95 RTM and 98 FE.

### 3.8 The WKW69T build (branch commit 17e032e6, built before the rebase onto v1.3), then the rebased build

Image SHA-256 (the staged payload, with the 338 detector images built from the same tree; a detector set from an older build leaves the 98 family without registrations and its probe fails to load, which several earlier readings of this build showed): `WINWDM.386` 7caa65f403c9ff3d5b9dc2e9b9c432850f8f6253cfc95d7be9154c4ed58ad90c (285494 bytes); `WKW120.SYS` 103292f0a8000458b472f1a0dd1300c68ecf433278bd728f08ba408d5f2ee4c4 (167936); `WKW120.VXD` 90f6328f4465d20a1a0b91496b2b54277760d4009712c175f8ec0f035c5891c7 (31577); `WKW69T.SYS` ae3399ed05a5bd41869c58161e3c4b3aa5c53f82b620f175830290c4cf539ae8 (32768); `WKW69L.SYS` 5878f9be2519e857136bd355d73b1d7fc8b774eedc5b6a28cb78190eb4439a36 (24576); `WKW69B.SYS` 48fc0f9437a38909c72f9d9982ab2560440d55b350695273ad79ac8162bb9626 (24576). The Windows Me reading of `WKW69T.SYS` shows that the 9x loader leaves the part of the data section past its file-backed bytes unzeroed, so the probe seeds every static it reads (its queue pointer, callback counters, lookaside list and counters); a driver that relies on zeroed uninitialized data runs into the same loader behaviour on Windows Me.

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-95rtm-six-r15`, `-95osr2-six-r15`, `-98fe-six-r15`, `-98se-six-r15`, `-me-six-r15` | WKW69T, option 6.00 | 0 failures each: every tier A and B check, the stack callout at 2048, 16384 and 40000 bytes, the DISPATCH_LEVEL callout refused with 0xC00000F2 and the oversize request with 0xC00000F1 with no callout run, an exception raised and caught inside a callout on the switched stack, the work item set (40 outstanding items, requeue, free in the callback), `IoTryQueueWorkItem` FALSE while the worker is held (and, on Windows 95, TRUE and run once when it is idle), the connected interrupt on IRQ 5; wdm60=1, 6.1.7601, win7_sp1=1, win7_sp2=0 |
| `wdm6-9x-95rtm-off-b-r12`, `-95osr2-off-b-r12`, `-98fe-off-b-r12`, `-98se-off-b-r12`, `-me-off-b-r12` | WKW69B, default level (option absent) | 0 failures each, wdm60=0, wdm100=1, wdm110=0, wdm120=0 (the baseline work item, MMIO and ROM checks) |
| `wdm6-9x-95osr2-on-l-r12`, `-98se-on-l-r12`, `-me-on-l-r12` | WKW69L, option 1.20 | 0 failures each, wdm60=0 |
| `wdm6-9x-95osr2-off-l-r12`, `wdm6-9x-95rtm-off-l-r12` | WKW69L, option absent on Windows 95 | 0 failures: the version calls are refused as before |

The earlier readings of this build are not evidence for the images above: `-98fe-six-r9`, `-98se-six-r9`, `-me-six-r9`, `-98se-six-r10`, `-98fe-six-r10` and `-98se-six-d1` ran with a probe build or a detector set that did not match (the probe devnode stopped at problem 2), `-me-six-r12` and `-me-six-r13` and `-me-six-r14` failed three probe checks each for the unzeroed data tail described above (the r14 reading's per-step details show the CSQ and unregister checks passing after the first seeding and the lookaside checks failing until the second), and the 98 FE, 98 SE and Me option 6.00 readings of `-r5` and `-r6` stopped at a boot hang of the 6.00 platform setup: at `Device_Init` the `VPOWERD` registration service was called before VPOWERD was ready (the guest stopped at an invalid VxD dynamic link call, device 0026h service 0Ah). `WKW120.VXD` now checks VPOWERD's descriptor and registers at `Device_Init` only when ready, otherwise once at `Init_Complete`; the reading above shows the retry line (`6.00 power handler retry at Init_Complete`, then `power handler registered`).

The rows above are of the build before the branch was rebased onto v1.3 with the NT host's WDM 6.00 work. The rebased build (the opt-in readers under their NT names, `WkVerCapOptInIniLevel` for Windows 95's `SYSTEM.INI` and `WkVerCapOptInLevel` for `WKW120.VXD`; the NT host's `WdmMaxLevel` set kept at 1.0 to 1.20) was read again on a smaller set. Image SHA-256 of the rebased build: `WINWDM.386` 2791ce57c841d2cec3418e784376117cb63eea8a832e1b02d83aea2239e5abf7 (285518 bytes); `WKW120.SYS` bc38e43be722cfc2b8439b71e1799cb74bc94cfcfd572cbe307957f2190baac1 (167936); `WKW120.VXD` 75731a664e9fa86aeea56d2300b88736aea5460855028e1396a398f099c5091b (31617); the probes and the 338 detector images are unchanged from the rows above (`WKW69T.SYS` ae3399ed..., `WKW69L.SYS` 5878f9be..., `WKW69B.SYS` 48fc0f94...). Each reading's staged file hashes are in its `inputs.json`.

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-95rtm-six-r16`, `-98se-six-r16`, `-me-six-r16` | WKW69T, option 6.00, rebased build | 0 failures each; wdm60=1, 6.1.7601, win7_sp1=1, win7_sp2=0 |
| `wdm6-9x-98fe-off-b-r16` | WKW69B, default level (option absent), rebased build | 0 failures, wdm60=0, wdm100=1, wdm110=0, wdm120=0 |
| `wdm6-9x-95osr2-off-l-r16` | WKW69L, option absent on Windows 95, rebased build | 0 failures: the version calls are refused as before (version_routines_found=0), the legacy work item runs |

### 3.9 The build with the Setup maintenance path, the eject and case tables

Images (built from the tree of branch commit d2014e6c): `WINWDM.386` 30b3b6527f86965fe01dfc81647dc0889e6f1a3f6db5013043251ba926b49441; `WKW120.SYS` bc9bb3d18c38a537efccfb95ad1f786c114d7a7cae96655dd180ae5423f666a6; `WKW120.VXD` 8dfe05bce3dbf853c0b64e8bcfeb497322e24b2b18a353dab6b52a3c23eccc86; `WKW69T.SYS` f68c88131415c32e3603326d23d97d3ace3367149f253e3396815b1b271bb055; `WKW69L.SYS` and `WKW69B.SYS` as in section 3.8; the 339 detector images of the same tree. Each job's `inputs.json` holds the staged hashes.

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-95rtm-six-r17`, `-95osr2-six-r17`, `-98fe-six-r17`, `-98se-six-r17`, `-me-six-r17` | WKW69T, option 6.00 | 116 checks each, 0 failures, among them the nine case-mapping checks (Greek, Cyrillic, Armenian, Georgian, the dotted I left unmapped, fullwidth, the case-insensitive compare folding to upper case); wdm60=1, 6.1.7601 |
| `wdm6-9x-98se-on-l-r17`, `-me-on-l-r17` | WKW69L, option 1.20 | 0 failures, wdm60=0, version 5.1.2600 |
| `wdm6-9x-98fe-off-b-r17` | WKW69B, default level | 0 failures, wdm60=0, wdm100=1, wdm110=0, wdm120=0 |
| `wdm6-9x-95osr2-off-l-r17` | WKW69L, option absent on Windows 95 | 0 failures, the version calls refused as before |
| `wdm6-9x-98se-upg-r20`, `-me-upg-r20` | Setup's maintenance path: a kit built from v1.3 (supplement `WKW120.SYS` 8c30902f491377e70cec14d08a585ad8c78e1d527e217612f246632861e2f7bd, `WKW120.VXD` 4242ea32df59eb0273f77f11095d6efb9333924deadc00f0eb68e18cd4842576) installed silently with `/WDM=1.20`, restart, this branch's kit run silently with `/WDM=6.0` in maintenance, restart | both Setups exit 0; after the second the kit's settings hold `WdmApproximate=2` and `Wdm600Files=1`, the supplement folder holds this branch's `WKW120.SYS` and `WKW120.VXD` byte for byte, the VxD key is unchanged and no side folder is left; the next boot loads the probe at 6.00 (0 failures, wdm60=1) and then ends in the fatal exception 0E below; neither boot reached the desktop, so the value after a third boot (the job's own check `boot3_option_2`) was not read and both jobs report `"ok": false` |

The two Setup packages of the upgrade readings were compiled from the two trees with their supplement images and detectors built; the other payloads (the NT, Windows 95 audio, NDIS and WPA files) were stand-ins, which this path does not extract. They are test packages, not release builds.

Found by these readings: on 98 FE, 98 SE and Me, with option 1.20 or 6.00 (Me with 1.20 excepted: `wdm6-9x-me-on-l-r21` of section 3.10 reached the desktop with no free held, which leaves it unexplained; this section's Me 1.20 reading was not watched to the desktop), the boot that runs the probe ends after the probe's last line in a fatal exception 0E (98 SE `0028:C0031AC7`, 98 FE `0028:C00311F3`, Me `0028:C003137B`; with the VxD registered by Setup's key: "While initializing device CONFIGMG: Windows protection error"). The supplement alone with either option and the default-level reader `WKW69B` reach the desktop (`wdm6-9x-98se-on-n-d1`, `-98se-six-n-d1`, `-98se-on-b-d1`), and the earliest readings of section 3.1, before the probe's work-item checks were added, reached it as well. It is a known issue of the system's own `NTKERN.VXD`, diagnosed in record 0083, section 3.3 ("The last device deleted inside `DriverEntry`"), fixed in the build of section 3.12: the probe's work-item checks delete the probe's last device inside a `DriverEntry` that then fails; `NTKERN.VXD`'s `IoDeleteDevice` unloads a driver whose last device goes (it calls `DriverUnload`, frees the service name and dereferences the driver object), and the loader's failure path then dereferences the driver object and frees the name a second time. A lane build of `WKW69L` at the default level with no supplement name in play reproduces it (`wdm6-9x-98se-x1-e1`, `-98fe-x1-e1`, `-me-x1-e1`), and the same build with the driver's unload bit set around the delete reaches the desktop (`-x2-e1`). It is not the image lifetime of section 3.10: the readings there have the image hold bound and never hold a free, and the fault stays. The readings of sections 3.7 and 3.8 stopped at the probe's last line and did not see the boot's end; the rig now waits for the desktop. The probe readings on the 98 family before that fix stand for the checks only, not for a clean boot; section 3.12 reads them again with the fix in.

### 3.10 The build with the image hold (branch commit a4766bb4)

Images: `WKW120.SYS` 6693dfd8f38c1e991984f4cb07f37c7cf652d8fba99fa2f9a4e667ee23c4492b; `WKW120.VXD` 2ed188c0dbc4910f414583fbcb8b2765e04494c9ab9e6cb6a1a564a7b7ee96bc; `WINWDM.386`, `WKW69T.SYS`, `WKW69L.SYS` and `WKW69B.SYS` as in section 3.9. Each job's `inputs.json` holds the staged hashes; the rig waits for the desktop after the probe.

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-95osr2-six-r21` | WKW69T, option 6.00 | 0 failures, wdm60=1; desktop reached |
| `wdm6-9x-98fe-off-b-r21`, `-98se-off-b-r21`, `-me-off-b-r21` | WKW69B, default level | 0 failures, wdm60=0; desktop reached |
| `wdm6-9x-me-on-l-r21` | WKW69L, option 1.20 | 0 failures, wdm60=0; desktop reached |
| `wdm6-9x-98fe-on-l-r21`, `-98se-on-l-r21` | WKW69L, option 1.20 | 0 failures; no desktop: the fatal exception 0E of section 3.9 |
| `wdm6-9x-98fe-six-r21`, `-98se-six-r21`, `-me-six-r21` | WKW69T, option 6.00 | 0 failures, wdm60=1; no desktop: the fatal exception 0E of section 3.9 |
| `wdm6-9x-98se-upg-r21`, `-me-upg-r21` | Setup's maintenance path, as the upgrade readings of section 3.9 | Setup's checks as there; the third boot did not reach the desktop (`"ok": false`) |

The debug log of the 98-family boots shows the hold bound ("image hold bound", on Me "(Me thunks)") and never "image free held": no free was held in these readings, the probe's workers having returned before `NTKERN.VXD` freed the image.

### 3.11 The build with the image hold reservations

Images (built from the tree of the commit that adds this section, which reserves the image hold where an item or request is made, holds the image of an `IoSetCompletionRoutineEx` routine and stores the previous service of the image free hook): `WKW120.SYS` 7d1c9d37581b6d225beac4421b5fbff8b0dea6ab05842ebdaa3fcc1e29e7086d; `WKW120.VXD` 069b08a4664cc52e2702f8460eb09acf0ba95856c918cbc9f853ecf0018706fb; `WINWDM.386`, `WKW69T.SYS`, `WKW69L.SYS` and `WKW69B.SYS` as in section 3.9 (rebuilt, byte for byte the same). Each job's `inputs.json` holds the staged hashes; the rig waits for the desktop after the probe.

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-98se-off-b-g2` | WKW69B, default level | 0 failures, wdm60=0, wdm100=1, wdm110=0, wdm120=0; desktop reached |
| `wdm6-9x-95osr2-six-g2` | WKW69T, option 6.00 | 116 checks, 0 failures, wdm60=1; desktop reached |

Neither reading exercises the reservations: at the default level the supplement's VxD starts (its `Device_Init` line) but binds nothing, and Windows 95 does not use the supplement, whose images are the only ones the change alters. They show that the default level on the 98 family and Windows 95 are unchanged; the reservations and the completion hold are host-tested (section 2), and the 98-family option readings keep the known issue of section 3.9 in this build; its fix is in the build of section 3.12, which reads them again.

### 3.12 The final build: the crash fix, the rebase onto v1.3, the refusals and the critical region pair

Images (built from the tree of the commit that adds this section, rebased onto v1.3): `WINWDM.386` f83385b77644415fe2d52f60a0f86749c8c5e61f16e98fa533ea5d9e05b20e1c; `WKW120.SYS` 86d93bf7e0aa25930d816a82243ea31f7b70f9d223453b75bf2493c898ac0863; `WKW120.VXD` 667aa12d9d8982c04511a29a16fea386f72201ca0f25b8e04bafa3630b72d367; `WKW69T.SYS` 8e49449e622be4001a8f01f2cd204b443d6cdd81c25af940238513631addb5b0 (the `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` check looked up, not imported); `WKW69L.SYS` 5878f9be2519e857136bd355d73b1d7fc8b774eedc5b6a28cb78190eb4439a36; `WKW69B.SYS` 48fc0f9437a38909c72f9d9982ab2560440d55b350695273ad79ac8162bb9626; the 373 detector images of the same tree, among them `WKD00104.SYS` 7f1d18b0ee198a4341d9d5d7a61c3431bc582884cc93af4a3e1836ee5c4e0385 and `WKD00105.SYS` ca1b089d417be2e45dd9373e4d9d213122f0418cd9cee6ae0f350e8d2b54da44 (the critical region pair's detectors, which export their bound import); the test package of the level-change readings `SETUP.EXE` e81f439cd7ea60fc548cc4dddab730ae197b45d73e09aaffedbcb98e650bf9e0. The job input records list hashes for the staged probes and, where staged directly, the supplement images. The level-change records list the Setup hash under both executable names. The detector hashes above identify the saved build files. The rig waits for the desktop after the probe.

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-95osr2-six-k5` | WKW69T, option 6.00 | 116 checks, 0 failures, wdm60=1; `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` found and acquiring (refused=0); desktop reached |
| `wdm6-9x-98fe-six-k5`, `-98se-six-k5`, `-me-six-k5` | WKW69T, option 6.00 | 116 checks each, 0 failures, wdm60=1; the three resource composites read: `ExEnterCriticalRegionAndAcquireResourceExclusive` and `...Shared` acquire inside the system's critical region, `ExSetResourceOwnerPointerEx` as `approximations.md` says, `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` refused (the lookup answers NULL, refused=1, and the supplement's log names it among the refusals); desktop reached |
| `wdm6-9x-98fe-on-l-k5`, `-98se-on-l-k5`, `-me-on-l-k5` | WKW69L, option 1.20 | 0 failures, wdm60=0, wdm120=1; desktop reached |
| `wdm6-9x-98fe-off-b-k5`, `-98se-off-b-k5`, `-me-off-b-k5` | WKW69B, default level | 0 failures, wdm60=0, wdm100=1, wdm110=0, wdm120=0; desktop reached |
| `wdm6-9x-98se-lvl-k5-r2`, `-me-lvl-k5-r2` | Setup's level change with one kit: this package installed silently with `/WDM=1.20`, restart, the same package run silently with `/WDM=6.0` in maintenance, restart | both Setups exit 0; after the first the kit's settings hold `WdmApproximate=1` and `Wdm600Files=1` (this package's supplement files are those of 6.0 at any level) and the VxD key names `WKW120.VXD`; after the second they hold `WdmApproximate=2`, the supplement folder holds this build's `WKW120.SYS` and `WKW120.VXD` byte for byte with its detectors, and no side folder is left; the next boot keeps option 2 and runs WKW69T at 6.00 with 0 failures (wdm60=1); desktop reached |

These readings close the known issue of section 3.9 on all three 98-family systems: every boot that runs a probe reaches the desktop, at the default level, with option 1.20 and with option 6.00.

The companion release, `ExReleaseResourceAndLeaveCriticalRegion`, was read by the build of section 3.13.

Found on the way, by earlier legs of this build (`-k1` to `-k4`, their logs kept with the jobs): after the rebase onto v1.3, whose record 0109 dropped the no-op critical region forms, the 6.00 composites `ExEnterCriticalRegionAndAcquireResourceExclusive` and `...Shared` acquired nothing on 98 Second Edition and Millennium Edition (`-98se-six-k1`, `-me-six-k1`, four failures each). The supplement now hands its 6.00 forms the system's exported `KeEnterCriticalRegion` and `KeLeaveCriticalRegion`; a lookup of `ntoskrnl.exe` through `_PELDR_GetModuleHandle` finds nothing (record 0039 records that it answers 0 for `ntoskrnl.exe`; `-98se-six-k3`, `-k4`, three failures each, the debug log reading "no system critical region pair"), so the VxD reads each address through the name's detector image, which exports its bound import as the work-item queue detectors do. 98 First Edition keeps the private pair of record 0109, section 4 (`-98fe-six-k3` and later, 0 failures).

The upgrade from an earlier kit (an earlier package at 1.20, this one at 6.0; `-98se-upg-k1` to `-k4`, `-me-upg-k1` to `-k4`) is no longer read: no earlier release of the kit is public (maintainers: "Same-kit level change"). The level change with one kit above replaces it.

Addendum: the build that marks an image free while it is made. `wkImageFree` now marks the image's slot as being freed in the same locked step as its check for a later hold, so that a hold or a reservation taken while the previous `_PELDR_FreeModule` service runs holds nothing (record 0083, section 3.3); a load window reopened for another module drops the earlier driver object; the Windows 95 rollback deletes `WINWDM.386` only once the `StaticVxD` value is confirmed absent. Of the images, only `WKW120.VXD` changed: b81800107771d1ac69708aa4e1d84874e7cd639ad32d2f443e491ac5e8a17a2e; `WKW120.SYS`, `WINWDM.386`, `WKW69T.SYS` and the detector images are those listed above. The job input records list `WKW120.VXD` and `WKW120.SYS` on 98 Second Edition and Millennium Edition, `WINWDM.386` and `WKW69T.SYS` on Windows 95 OSR2. The rig waits for the desktop after the probe. The Windows 95 rollback change runs only when a fresh install fails after the `StaticVxD` value is written; it is host-tested only (`setup_level_policy_test.py`).

| Job | Reading | Result |
|---|---|---|
| `wdm6-9x-95osr2-six-k6` | WKW69T, option 6.00 | 116 checks, 0 failures, wdm60=1; desktop reached |
| `wdm6-9x-98se-six-k6`, `-me-six-k6` | WKW69T, option 6.00 | 116 checks each, 0 failures, wdm60=1; `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` refused; desktop reached |

The host test asks for a hold and a reservation from inside the stub for the previous `_PELDR_FreeModule` service and checks that neither returns a token. The 6.00 smoke readings on Windows 98 Second Edition and Millennium Edition show that the changed VxD binds the image hold, registers the `IoDeleteDevice` guard and reaches the desktop.

Addendum: the build that marks every image free and parks a free due in a driver's call. A free of an image is now held by a queued callback, and the free that ends a failed `DriverEntry` also by any work item or request made for the image, not only while a callback is queued; every free the `_PELDR_FreeModule` hook passes on is marked for the whole call of the service, so that a reservation asked then is refused and an `IoInitializeWorkItem` item initialized then is left inactive; a due free keeps its slot until the worker decides, so that it is marked even when the table is full; and a free that falls due inside the driver's own `IoFreeWorkItem`, `IoUninitializeWorkItem` or completion is parked and made by the supplement's timer work item a full period later, with no allocation (record 0083, section 3.3). Of the images, only `WKW120.SYS` and `WKW120.VXD` changed: `WKW120.SYS` 4ca0638b1e3c174dc913d8c78ad55a6b6479670e331475984336d9eb285fd0cc; `WKW120.VXD` 4a9e392ea6a374d772fb10e937adffde8190c8213676af24e996aed4569c50c0; `WINWDM.386`, `WKW69T.SYS` and the detector images are those listed above. The job input records list both of them on 98 Second Edition and Millennium Edition. The rig waits for the desktop after the probe.

| Job | Reading | Result |
|---|---|---|
| `wdm6-race-98se-six-r2`, `wdm6-race-me-six-r2` | WKW69T, option 6.00 | 116 checks each, 0 failures, wdm60=1; no refused imports; desktop reached |

The host adapter tests model the hook sequence in C. They check marking with an empty table and with all 64 reservation slots occupied, refusal of new image reservations during an unslotted free, and which frees a reservation alone holds. The supplement host tests exercise parking when a free falls due in `IoFreeWorkItem` or a completion wrapper, including with immediate worker dispatch and pool allocation failure. The two QEMU readings show that the supplement binds the image hold and the `IoDeleteDevice` guard, runs the probe and reaches the desktop. Neither logged a held free.

Addendum: the build in which the loader holds the image. The supplement takes a counted reference on a driver image through `VXDLDR.VXD` at `NTKERN.VXD`'s entry lookup (or where an item or request is made at PASSIVE_LEVEL), ends its share at `NTKERN.VXD`'s free, and makes the last free at PASSIVE_LEVEL after the last hold; the marks and the parked frees are gone (record 0083, section 3.3). Of the images, only `WKW120.SYS` and `WKW120.VXD` changed: `WKW120.SYS` 13999a021af37204cb8ebb5d4a18f030c7d3942adcdbba802ff1496d7fb55eaf; `WKW120.VXD` ef477bf4ab4e6d4bfa94df207695c2a0b476e0b6c39e032a8ab18e1c13412d1d; `WINWDM.386`, `WKW69T.SYS` and the detector images are those listed above. The job input records list both of them on all three systems.

| Job | Reading | Result |
|---|---|---|
| `wdm6-pin-98fe-six-r1`, `wdm6-pin-98se-six-r1`, `wdm6-pin-me-six-r1` | WKW69T, option 6.00 | 116 checks each, 0 failures, wdm60=1; no refused imports; desktop reached |

These readings are of the build before the `_PELDR_LoadModule2` hook; the load hook's refusal before the count, its post-call refusal (Base lost or the image retired during the call) and the reload probe WKW69R are host tests until the later readings.

The three readings show that the supplement installs the loader hooks of that build and binds the image hold ("image hold bound", on Me "(Me thunks)") and the `IoDeleteDevice` guard, runs the probe, whose work item checks pass, and reaches the desktop. The supplement logs no line for a reference taken or a free made, so these readings do not show which frees the hold kept. The host adapter tests model VXDLDR's counts: the failed `DriverEntry` with a queued callback, the system's unload with nothing held, a hold refused after the free, holds across the free released in either order, a slot taken by another image, a load of the image again while held refused, the reference taken at a PASSIVE_LEVEL binding and refused above it, no reference on an `NTKERN.VXD` whose free is not recognised, and the full table. The supplement host tests run every queue form, the eject and the completion through the hold, and the free made at once in the supplement's worker and from the completion through its static work item.

### 3.13 The companion release on the 98 family

The release is supplied at the 6.00 level on Windows 95 and the 98 family. The WKW69T probe acquires a Lite resource exclusively with the 6.00 composite, releases it with `ExReleaseResourceAndLeaveCriticalRegion` and reads that the resource then reports no holder, then does the same with the shared composite; it also calls the release after an exclusive acquire to read that the system's shared-ownership query counts exclusive holds (`releasedExclusive` and `releasedShared`, both required by `CHECK(ExReleaseResourceAndLeaveCriticalRegion, ...)`).

Image SHA-256 (the staged payload): `WKW120.SYS` 02389de3ad14b43a32b9c22f9f89449cb21aea737a7e16e6971a6e6c7f611826; `WKW120.VXD` 4e41933941dbc4888899c052a0870fcd5c8bbb0b0be071b081b6e563dbeea229; `WKW1209.SYS` f4ed0740c38db71d1061e5ff1985fdd009ca51b74a0e747ef936b44ceff21c10; `WKW69T.SYS` b9c92ae42d3b6c9aa2395a9211512aeeabae1fd92f7be5989cdb2bbac97e041a; `WINWDM.386` eebd50e2686e9ff8ab129ce489d3cc309bafcad703651a50406dda1634dc725d (staged for Windows 95 only; not read in this build).

| Job | Reading | Result |
|---|---|---|
| `exrel9x-98fe-six-r3`, `exrel9x-98se-six-r3`, `exrel9x-me-six-r3` | WKW69T, option 6.00 | 117 checks each, `DONE failures=0`, including `ExReleaseResourceAndLeaveCriticalRegion`; `wkw69t_judge.py --system 98 --expect-level 6.00` passes on each log and `--expect-level default` rejects it; desktop reached |

The legs `-r1` did not start (the 98 SE base is on one machine only) and `-r2` staged the older loader stub name, so the supplement's levels were not read; neither is counted. The rig's own level line (`wdm60=1`) is that of the earlier build; the judge's 98 interim levels (wdm60=0, wdm100=1) are what these systems report.

## 4. Not read

- Real devices: none (maintainers' rule; the user's agreement would be asked first).
- The Setup installer: its maintenance path on 98 SE and Me is read (section 3.9) with test packages; the page itself, a fresh install, the Windows 95 refusal of 6.0 over an earlier `WINWDM.386`, the rollback of a fresh Windows 95 install, the failure paths of the folder swap and the putting right of a swap that was cut off (between or after its two renames) and the rollback's check that the boot registration is gone are host-tested only; a release package of the whole build is not built in this lane.
- `IoRequestDeviceEjectEx` on 98 SE and Me (CONFIGMG service 007Ch): host tests only; a reading needs a device the system can eject, and the probe does not import the name so that it still loads on 98 First Edition, which lacks the service.
- The image hold (record 0083, section 3.3): host tests only, except its binding (the debug line "image hold bound" in the readings of section 3.10 and its addenda) and boots with the loader hooks of that build bound reaching the desktop. The reference taken at `NTKERN.VXD`'s entry lookup and at a PASSIVE_LEVEL binding (the walk of VXDLDR's device list), `NTKERN.VXD`'s free passed on and the supplement's share ended, the image kept by the loader's count while a hold lives and freed after the last release in the supplement's worker or its static work item, the refused hold that dispatches nothing, the slot generations, a load of the image again while held refused, the full table, no reference on an `NTKERN.VXD` whose free is not recognised, the Me thunk decode and the hold of `IoSetCompletionRoutineEx` are host-tested only.
- The 98 family's work item adapter for native items, the interrupt line forms, the message-signalled fallback: host tests only; the probe's work item and interrupt checks read the supplement's own items.
- Windows 95 with `cabinet.dll` present (the extractor's FDI path there) and KMDF itself (loading the framework): the lane `kmdf-9x`'s.
- Windows 3.x (release 3), NT 3.1 to 4.0 (the sibling lane).
