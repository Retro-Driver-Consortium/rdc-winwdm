# The WDM 1.10 import surface: names, host tests and guest readings

Copyright (c) 2026 Retro Driver Consortium. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0005 (roadmap task 1.4, in part). Every guest reading here is on QEMU and was taken once: single readings. Captured evidence is under `docs/testing/evidence/`.

## 1. What was read, on what

- **The code:** `wt/wdm110` at `abca17d`, but the two Windows 95 readings and the first NT readings, at `a87384a` or its files before they were committed, as each section says. Built as `docs/testing/build-reproduction.md` (the NT images) and `docs/testing/vmm-stage-2.md`, section 1 (the VMM images) build, the same tools. Built again from a clean folder at `a87384a`, `WDMHOST.SYS`, `WKW110.SYS`, `WKW110V.SYS` and `WINWDM.386` gave the same bytes as those read.

| File | SHA-256 | Read in |
|---|---|---|
| `WDMHOST.SYS` at `abca17d` | `a36631308ef93561a502af14ae24c1c64ed4438143c82c56b0c7a5a95cf6959a` | section 4.3 |
| `WKW110.SYS` at `abca17d` | `388097f166344e0c99bd3c1581e45a71932cb72f131bb0598f7a06a3a113cb50` | sections 4.2 (the last reading) and 4.3 |
| `WDMHOST.SYS` at `a87384a` | `d8459259f4241838e60a6ab9d0f3a363487083df608ab7e95261a9875d557594` | section 4.2 |
| `WKW110.SYS` at `a87384a` | `9ca6de084f8b3df1fcd6d3e7a18210b22771856636a8a62ce67a69a629636e42` | sections 4.1, 4.2, 4.4 |
| `WINWDM.386` at `a87384a` | `ab9179fb29ccd16788716db5069c4af63b073a45425842d7ee24f8afa81bff99` | section 4.4 (the loaded driver) |
| `WKW110V.SYS` at `a87384a` | `75e215c804171550840244e22f6d88a049e611f1fb4fc60652381f0d32a447f5` | section 4.4 (the loaded driver) |

- **QEMU** 11.1.0, machine `pc`, CPU `pentium`, 64 MB, `-device pci-testdev` (1B36:0005) as the device the driver is installed for. The guests: installed NT 3.1 (build 528), 3.5, 3.51 and 4.0 (build 1381), and Windows 95 OSR2 (4.00.1111), each a copy-on-write overlay over a base that was not written.
- **The host** under the guests was loaded (80 to 95 percent) at times; the readings with a time in them say so.

## 2. The names

`python3 qa/wdm_level_surface.py cover` with the Windows 2000 DDK's and the Windows 98 Second Edition DDK's libraries (`docs/references/README.md`): 354 names, 333 of them in the floor's library. The VMM backend: 331 at `abca17d`, 182 at `4d4248d`. The list, name by name, is `evidence/wdm-110-cover.csv`; the 23 left are those of record 0005, section 3.6.

`python3 -I qa/host_resolve.py` with the same 354 names and the systems' `NTOSKRNL.EXE` and `HAL.DLL` (`docs/testing/wdmhost-bus-drivers.md`, section 3):

| | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|
| At `4d4248d` | 72 missing; 100 from the host | 41; 69 | 39; 60 | 19; 41 |
| At `abca17d` | none missing; 175 from the host | none; 116 | none; 105 | none; 60 |

`WDMHOST.SYS` itself imports 73 names from `ntoskrnl.exe` and 20 from `hal.dll` (read at `abca17d`), each exported by all four releases.

## 3. Host tests

`make check` in `src` with the host's gcc 15.2.0 under WSL 2, from a clean folder: every program passed, the new ones among them:

| Program | Its line |
|---|---|
| `wdmrtl_test` | PASS: 205 portable run-time checks: formats, strings of both widths, conversions, sorting, interlocked lists and sums, 64-bit arithmetic, times and GUIDs. |
| `vmm_wdm_test` | PASS: 150 WDM 1.10 service checks: remove locks waited for on the scheduler, device queues and StartIo with cancellation, I/O timers across stops and deletions, share access, lookaside lists, named events, WMI names and numbers, error log entries, MDLs, routine lookup; nothing leaked. |
| `vmm_reg_test` | PASS: 160 registry and string checks (154 before, with `RtlDeleteRegistryValue` now) |
| `wdm_level_surface.py selftest` | wdm_level_surface selftest passed |

The host tests run the interlocked routines without their locks (the test is not an i386 program); the locks are read in the guests only, on one processor. `MmProbeAndLockProcessPages` and, on the host, `IoOpenDeviceInterfaceRegistryKey` and the structured exceptions are in no test and no reading.

## 4. Guest readings

`WKW110.SYS` imports every one of the 354 names and calls a selection through its import table: 28 checks, printed one a line. `HOSTCTL selftest` runs the host's own checks; its one failure in every reading below, `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)`, asks for an audio driver's interface, and no audio driver was installed.

### 4.1 The first readings, before `a87384a`

- **NT 4.0:** 354 names imported, 0 null; 28 checks, 0 failed.
- **NT 3.1:** 28 checks, 2 failed: `_snprintf`, the host's formatter of then (it ignored the flags and the precision), and `IoCreateNotificationEvent`, which found no `ZwCreateEvent`. Both were changed (record 0005, sections 3.2 and 3.5). The host's self-test checks `IoCreateNotificationEvent` in a user's thread, where NT 3.1's `NtCreateEvent` refuses it: the check takes that answer on NT 3.1.

### 4.2 NT 3.1 to 4.0 at `a87384a`

- **NT 3.1:** 28 checks, 0 failed.
- **NT 3.5 and 3.51:** 28 checks, 1 failed, `_snprintf`: these kernels' own. Read again on 3.51 with the driver of `abca17d`, which prints what it formatted: `-0042|ab  |0xff|I64u`, where `%I64u` was asked (`evidence/wdm-110-nt351-kernel-formats.txt`). The host takes its own formatter first on NT 3.1 to 3.51 since `abca17d`.
- **NT 4.0:** 28 checks, 1 failed: the performance counter counted more than one and a half seconds over a wait of one, the host loaded. The check allows four since `abca17d`, and prints the counts.

### 4.3 NT 3.1 to 4.0 at `abca17d`

| | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|
| Names imported | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null |
| Checks | 28, 0 failed | 28, 0 failed | 28, 0 failed | 28, 0 failed |
| I/O timer calls in 3.5 s, after the stop | 3, 0 | 3, 0 | 4, 0 | 4, 0 |
| Counter, and counts over a wait of 1 s | 1193000 Hz, 1197432 | 1193182 Hz, 1195276 | 1193182 Hz, 1193681 | 779300000 Hz, 2996978246 |
| `KeSaveFloatingPointState` | `c000014a`, refused | `c000014a`, refused | `c000014a`, refused | success, the kernel's |
| The host's self-test | 1 failure, the audio interface | 1, the same | 1, the same | 1, the same |

Each guest was shut down from the logon box at the end and stopped normally. NT 4.0's counter is its time stamp counter's, which QEMU runs at the host's rate and the guest measured at boot. Evidence: `evidence/wdm-110-nt31-debugcon.txt`, `wdm-110-nt35-debugcon.txt`, `wdm-110-nt351-debugcon.txt`, `wdm-110-nt40-debugcon.txt`.

### 4.4 Windows 95 OSR2

As `docs/testing/vmm-stage-2.md`, section 4, sets a guest up, with a devnode key for the test device (`PCI\VEN_1B36&DEV_0005\BUS_00&DEV_05&FUNC_00`) naming `wkw110.sys`.

- **All 354 names** (`WKW110.SYS`, with the VMM image as it was before `a87384a`): stage 2 mapped the image, named the 23 missing imports and did not call `DriverEntry`. Evidence: `evidence/wdm-110-osr2-refused.txt`.
- **The 331 names** (`WKW110V.SYS` and `WINWDM.386` of `a87384a`): `331 imports, 0 missing`, `DriverEntry` and `AddDevice` success, `START_DEVICE` with the device's window and ports, and 28 checks, 0 failed: the remover's thread waited and was woken while the others ran, the I/O timer called 3 times in 3.5 s and 0 times after its stop, the counter kept to one second, `KeSaveFloatingPointState` refused. Evidence: `evidence/wdm-110-osr2.txt`.

## 5. Not read

Windows 95's first release; Windows 3.0, 3.1 and Windows for Workgroups 3.11 (no client for the loader); more than one processor; any machine; rdc-usb-windows' drivers with these images (their imports resolved before and resolve to the same routines, but for those record 0005, section 4, names); behaviour of the names already supplied against WDM 1.10's documentation.
