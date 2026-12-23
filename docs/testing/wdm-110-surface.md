# The WDM 1.10 import surface: names, host tests and guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0005 (roadmap task 1.4, in part). Every guest reading here is on QEMU. Each was taken once, but for those whose section says they were taken again. Captured evidence is under `docs/testing/evidence/`.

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

`python3 qa/wdm_level_surface.py cover` with the Windows 2000 DDK's and the Windows 98 Second Edition DDK's libraries (`docs/references/README.md`): 354 names, 333 of them in the floor's library. The VMM backend: 344 at `fd247ef`, 331 at `abca17d`, 182 at `4d4248d`. The list, name by name, is `evidence/wdm-110-cover.csv` at `fd247ef`; the 10 left are those of record 0005, section 3.6.

`python3 -I qa/host_resolve.py` with the same 354 names and the systems' `NTOSKRNL.EXE` and `HAL.DLL` (`docs/testing/wdmhost-bus-drivers.md`, section 3):

| | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|
| At `4d4248d` | 72 missing; 100 from the host | 41; 69 | 39; 60 | 19; 41 |
| At `abca17d` | none missing; 175 from the host | none; 116 | none; 105 | none; 60 |

`WDMHOST.SYS` itself imports 73 names from `ntoskrnl.exe` and 20 from `hal.dll` (read at `abca17d`), each exported by all four releases.

Measured again with the source of the 1.7 branch, from `src`: `python3 -I -B qa/wdm_level_surface.py levelcheck` passed, and the 354 names that `docs/testing/wdm-120-surface/wdm120-surface.csv` marks as the 1.10 library's are every one in `WINWDM.386`'s second-stage tables (354 of 354) and in `WDMHOST.SYS`'s or the system's on each release. `python3 -I -B qa/wdm_level_surface.py resolve EXPORTS CSV` over a copy of that list, with the systems' files above, gave for the 354: none missing on any release; from the host 207 on NT 3.1, 154 on NT 3.5, 146 on NT 3.51 and 94 on NT 4.0, the rest the system's. Two of the host's, `RtlWriteRegistryValue` and `RtlDeleteRegistryValue`, are marked partial on every release by the list's state file. The 10 names record 0005, section 3.6, first left out on the VMM backend are supplied: the five file names by record 0008, the five structured-exception names by record 0007's later steps (`docs/testing/vmm-seh-load-check.md`, sections 9 to 11). This is a reading of source and of the systems' files on the build host; no guest was run for it.

## 3. Host tests

`make check` in `src` with the host's gcc 15.2.0 under WSL 2, from a clean folder: every program passed, the new ones among them:

| Program | Its line |
|---|---|
| `wdmrtl_test` | PASS: 205 portable run-time checks: formats, strings of both widths, conversions, sorting, interlocked lists and sums, 64-bit arithmetic, times and GUIDs. |
| `vmm_wdm_test` | PASS: 150 WDM 1.10 service checks: remove locks waited for on the scheduler, device queues and StartIo with cancellation, I/O timers across stops and deletions, share access, lookaside lists, named events, WMI names and numbers, error log entries, MDLs, routine lookup; nothing leaked. |
| `vmm_reg_test` | PASS: 160 registry and string checks (154 before, with `RtlDeleteRegistryValue` now) |
| `wdm_level_surface.py selftest` | wdm_level_surface selftest passed |

At `8be11d8` `make check` passed the same way, with these programs new or longer:

| Program | Its line, in part |
|---|---|
| `wdmsvc_test` | PASS: 23 checks of the shared services over a spin lock that paged memory cannot be touched under. With the records of instance numbers put back in paged memory, or the caller's GUID read under the lock, the same test ends with a segmentation fault (each tried) |
| `hpure_test` | PASS: 10 checks of the driver host's pure pieces: interface links, the byte that follows |
| `vmm_reg_test` | PASS: 184 registry and string checks |
| `vmm_obj_test` | PASS: 66 object checks, directories among them |
| `vmm_wdm_test` | PASS: 171 WDM 1.10 service checks, views of physical memory among them |
| `vmm_pnplife_test` | PASS: 221 Plug and Play lifecycle checks, interfaces and notification among them |
| `vmm_dma_test`, `vmm_mem_test` | PASS, with `IoAllocateAdapterChannel` and `MmProbeAndLockProcessPages` |

The host tests run the interlocked routines without their locks (the test is not an i386 program); the locks are read in the guests only, on one processor and, on NT 4.0, on two. What no test and no reading had at `abca17d` (`MmProbeAndLockProcessPages`, `IoOpenDeviceInterfaceRegistryKey`, the structured exceptions on NT) is in section 4.5.

At `941abbc` (section 4.7) `make check` passed again, with these changed: `wdmsvc_test` 53 checks (the notices' queue and their order, an arrival held for its device's start, one dropped with its device, unregistering inside a call and while another thread's call runs without waiting), `vmm_pnplife_test` 242, `hpure_test` 5 (the finder of the priority's byte is gone).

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

### 4.5 NT 3.1 to 4.0 at `8be11d8`, NT 4.0 with two processors as well

The second part of record 0005 (sections 3.5 to 3.7), in the arrangement of section 4.3, each taken once but the two-processor one, taken as said under the table. The two-processor NT 4.0 is the same installation with the multiprocessor kernel and HAL of its own CD chosen in `boot.ini` (`NTKRNLMP.EXE`, `HALMPS.DLL`; rdc-usb-windows' `tests/guests/nt/lifecycle`), on QEMU with `-smp 2,sockets=2,cores=1,threads=1`; the guest's count of processors was 2. `WKW110.SYS` now makes 60 checks on NT: to the 28 it adds a thread's priority asked while the thread changes it, keys, directories, a view of physical memory, `MmProbeAndLockProcessPages`, interfaces with their list, alias and registry key, notification, and ten of structured exceptions, taken by a frame of the thread's own chain at FS:[0] and unwound with `RtlUnwind`, as a compiler's `__try` does.

| File | SHA-256 | Read on |
|---|---|---|
| `WDMHOST.SYS` at `8be11d8` | `034cdf8800182ada347ff2b48136040f2a08d9880357c87d787713c0128d4f4f` | NT |
| `WKW110.SYS` at `8be11d8` | `a70a4942ff6d5a4f3811fb39a6147ce6c7744cfcdd79f83d2359e6ba66b8100a` | NT, and Windows 95's refusal |
| `WINWDM.386` at `8be11d8` | `b97a0d2cd4e68f9d46906adee3e1ea23c84137329c7caddcee789e2554c93a2a` | Windows 95 |
| `WKW110V.SYS` at `8be11d8` | `30359f2a8193e738b7bbd8d5016539d7cf01eec925050b445ea4f39a7deef80b` | Windows 95 |
| `WDMHOST.SYS` at `abca17d` | `a36631308ef93561a502af14ae24c1c64ed4438143c82c56b0c7a5a95cf6959a` | NT 4.0 with two processors, before |

| | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | NT 4.0, two processors |
|---|---|---|---|---|---|
| Names imported | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null |
| Checks | 60, 0 failed | 60, 0 failed | 60, 0 failed | 60, 0 failed | 60, 1 failed |
| The priority's byte (hexadecimal) | 1cd | 1a1 | 2f | 33 | 33 |
| Priority queries while the thread set its own 200 times; answers other than its two; changes not its own | 398000; 0; 0 | 398000; 0; 0 | 75788; 0; 0 | 398000; 0; 0 | 398000; 0; 0 |
| `ZwMapViewOfSection` asked FE000, 2000h bytes | base 7e000 offset fe000 size 10000 | base 7e000 offset fe000 size 10000 | base 7e000 offset fe000 size 2000 | base 8e000 offset fe000 size 2000 | base 8e000 offset fe000 size 2000 |
| `RtlRaiseException` of E0001101 | e0001101 | e0001101 | e0001101 | e0001101 | e0001101 |
| The host's self-test | 1 failure | 1 failure | 1 failure | 1 failure | 1 failure |

The self-test's failure is the audio interface, as before. Where the two-processor reading failed a check, it is the performance counter over a second, whose rate NT 4.0 measures at boot on a host that was loaded (section 4.2 has the same); the reading was taken twice at `8be11d8`, the table's the second, and once before with the image of `abb8ced`, 60 checks with none failed; every other check passed in all three. NT gives the view's offset back as it was and a base that fits it, where the documentation has it rounded down to 64 KB; a driver's arithmetic is the same for both (record 0005, section 3.7).

**Two processors, before:** the same driver under `WDMHOST.SYS` of `abca17d`, whose `KeQueryPriorityThread` set the thread's priority and set it back: 198003 queries, and the thread saw 57 changes of its priority that were not its own; two of 60 checks failed, that one and "no key for another name" (`\\DosDevices\\NOTALINK0` was read as interface 0's link). Evidence: `evidence/wdm-110b-nt40mp-before-debugcon.txt`. An earlier run on NT 3.1 and 3.5 with the host looking at 256 bytes of the thread object did not find the byte, answered 0 and failed the two priority checks; NT 3.1 has it at 1CDh and NT 3.5 at 1A1h, and the host looks at 512 since `8be11d8`.

Evidence: `evidence/wdm-110b-nt31-debugcon.txt`, `wdm-110b-nt35-debugcon.txt`, `wdm-110b-nt351-debugcon.txt`, `wdm-110b-nt40-debugcon.txt`, `wdm-110b-nt40mp-debugcon.txt`.

### 4.6 Windows 95 OSR2 at `8be11d8`

As section 4.4, on a fresh overlay for each reading.

- **The 344 names** (`WKW110V.SYS`): `344 imports, 0 missing`, and 51 checks, 0 failed: the 28, the priority asked 404000 times with no other answer, keys made, asked and deleted in the VMM's registry, directories, the BIOS's last 8 KB through a view (offset F0000, 10000h bytes) the same as through `MmMapIoSpace`, interfaces, their list, alias and registry key, and notification told in the Plug and Play thread. The same 51 passed once before with the image of `fd247ef`, whose log named an interface by its device.
- **What FS is:** in the driver's system thread, FS is 30h, base 0, limit FFFFFFFFh, access 93h, and the first doubleword there C90F9Eh: linear address 0, the first interrupt vector of the virtual machine it ran in. It is what record 0005, section 3.6, says of structured exceptions.
- **All 354 names** (`WKW110.SYS`): stage 2 mapped the image and named the 10 missing imports, the two groups of record 0005, section 3.6, and did not call `DriverEntry`.

Evidence: `evidence/wdm-110b-osr2.txt`, `evidence/wdm-110b-osr2-refused.txt`.

### 4.7 Notification told later, and the priority by the kernel's file: `abdb735` and `941abbc`

Record 0005, sections 3.5 and 3.7, as changed after independent review: a notice waits for its device's start and is told in order from a thread of the host's (NT) or the PnP thread (Windows 95), unregistering does not wait, and the priority's place is known by the kernel's image and verified at PASSIVE_LEVEL. `WKW110.SYS` makes one check more, an interface enabled in `AddDevice`: 61 on NT, 52 on Windows 95. The guests and arrangement are those of sections 4.5 and 4.6; each reading was taken once, NT 3.1's once with each host.

| File | SHA-256 | Read on |
|---|---|---|
| `WDMHOST.SYS` at `abdb735` | `7da36511ab2d7bf21a832c481fd6f9b0e5a2e5635464e719c11491c0de2dbf6c` | NT 3.1 (the first), 3.5, 3.51, 4.0 |
| `WDMHOST.SYS` at `941abbc` | `d93ce097e756972c8e40f7dbf215d056b5fbcedf6ee43526841b26e9112284d6` | NT 3.1 (the second) |
| `WKW110.SYS`, the same at both | `601e1f8d3a2da6291052af8ae0a40799c40d37ae7bf03062bf943b180ac01e94` | NT, and Windows 95's refusal |
| `WINWDM.386` at `abdb735` | `3d16f9b533e68b3f0e7a77ffc375c922e6f3725e4ed239c29b5db064bdb80a0e` | Windows 95 |
| `WKW110V.SYS` at `abdb735` | `84e183e54b0ea3bae6ab8fdd40039524c1f76951af16a683d61f8e9ac70ad20d` | Windows 95 |

| | NT 3.1, first | NT 3.1, second | NT 3.5 | NT 3.51 | NT 4.0 | NT 4.0, two processors | Windows 95 OSR2 |
|---|---|---|---|---|---|---|---|
| Kernel image: stamp, checksum | 2c921d20 000c519c | 2c921d20 000c519c | 2e6a07f7 000bcfce | 2fc653bc 000cec3e | 3255a915 000d90d0 | 3255a937 000e76ab | - |
| The priority's byte | not known | 1cd | 1a1 | 2f | 33 | 33 | - |
| Names imported | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null | 344, 0 missing |
| Checks | 61, 2 failed | 61 checks, 0 failed | 61 checks, 0 failed | 61 checks, 0 failed | 61 checks, 0 failed | 61 checks, 0 failed | 52 checks, 0 failed |
| Told before the device's start; after | 0; 1 | 0; 1 | 0; 1 | 0; 1 | 0; 1 | 0; 1 | 0; 1 |

The installed NT 3.1's kernel, from its diskettes, is not the file NT 3.1's entry was read from, so the first host did not know it: the service answered 0, and the two checks of a priority failed as the limit says (the self-test's priority check with them). The installed file, whole in the disk image and its checksum good, has the same code at `KeSetPriorityThread` and the byte at the same place, and `941abbc` adds it. The one failure left of the host's self-test is the audio interface, as before. All 354 names on Windows 95 were refused as in section 4.6.

Evidence: `evidence/wdm-110b-nt31-unknown-debugcon.txt` (NT 3.1, the first) and `wdm-110b-osr2-refused.txt`; the others' files are of section 4.8 now, and these readings' in the history.

### 4.8 Notices whose memory is taken first: `e448edc`

The same drivers, after a second independent review: the memory of an interface's arrival and of its removal is taken before it is enabled, a notice that cannot be kept for a registration being primed is told again later, and the NT host does not load without its notices' thread. The guests and arrangement of sections 4.5 and 4.6, each taken once, one after another. That the host's load fails cleanly, and allocations that fail, are in host tests and by reading alone: `wdmsvc_test` 103 checks, `vmm_pnplife_test` 260, the rest of `make check` as before, all passed.

| File | SHA-256 |
|---|---|
| `WDMHOST.SYS` at `e448edc` | `0cb3d6cde54d5edc1abe7796b588c8c5fd13edfb62e8d0d0e5c9e4e3be794b87` |
| `WINWDM.386` at `e448edc` | `24fb473125e9d0f5e1e35bf44dfb42ada10b03ae519f16ee60277ef41cd4c59b` |
| `WKW110.SYS`, `WKW110V.SYS` | as in section 4.7 |

| | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | NT 4.0, two processors | Windows 95 OSR2 |
|---|---|---|---|---|---|---|
| Names imported | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null | 354, 0 null | 344, 0 missing |
| Checks | 61 checks, 0 failed | 61 checks, 0 failed | 61 checks, 0 failed | 61 checks, 0 failed | 61 checks, 1 failed | 52 checks, 0 failed |
| Told before the device's start; after | 0; 1 | 0; 1 | 0; 1 | 0; 1 | 0; 1 | 0; 1 |

NT's self-test has its one failure, the audio interface, as before. The two-processor reading's failed check is the performance counter over a second, which NT 4.0 measures at boot, as in sections 4.2 and 4.5; every other check passed. A first run of these NT readings installed no driver (the floppy's command named the driver without its drive) and read the host's start alone; it is not counted. Evidence: `evidence/wdm-110b-nt31-debugcon.txt`, `wdm-110b-nt35-debugcon.txt`, `wdm-110b-nt351-debugcon.txt`, `wdm-110b-nt40-debugcon.txt`, `wdm-110b-nt40mp-debugcon.txt`, `wdm-110b-osr2.txt`.

**The host's own threads, `5f10c68`:** after a third independent review, a thread of the host's own whose object cannot be referenced is kept by its handle and waited for by it, so that the host never goes while the priority's verifying thread or the notices' thread runs. Host tests: `hpure_test` 12 checks (a reference refused and a later step failing, each thread told and waited for before its handle closes, no reference left), the rest of `make check` as at `e448edc`, all passed. Read once on NT 4.0 (one processor) with `WDMHOST.SYS` of `5f10c68`, SHA-256 `00fab3bb8e6fd790f326d1e933990271ed8843393647320bc26fcc34ccca9c64`, and `WKW110.SYS` as in section 4.7: kernel image 3255a915 000d90d0, the priority's byte 33; 354 names, 0 null; 61 checks, 0 failed; 0 told before the device's start, 1 after; the self-test's one failure, the audio interface. The failing paths themselves are read in the host test alone. Evidence: `evidence/wdm-110b-nt40-own-threads-debugcon.txt`.

## 5. Not read

Windows 95's first release; Windows 3.0, 3.1 and Windows for Workgroups 3.11 (no client for the loader); more than one processor but on NT 4.0; any machine; a target device's removal told on Windows 95 (a host test alone); a hardware fault inside a handler's frame; rdc-usb-windows' drivers with these images (their imports resolved before and resolve to the same routines, but for those record 0005, section 4, names); behaviour of the names already supplied against documentation, but for the rows of record 0005, section 3.6.
