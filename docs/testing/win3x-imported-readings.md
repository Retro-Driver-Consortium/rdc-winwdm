# The imported tree's readings on Windows 3.x, as they stand

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 2.1: what the imported tree, WINWDM 1.1-pre, records of the VMM kernel images (`WINWDM.386` and the `W1xx.386` targets) on Windows 3.00, 3.10, the standard Windows 3.11 and Windows for Workgroups 3.11 in 386 enhanced mode, brought here from `src/qa/RESULTS.md` as it stands, with what was read named. Nothing here was run again: each line says what that file and its evidence under `src/qa/evidence/` say was read. Every reading is on QEMU, as `src/qa/RESULTS.md` says. Host-only: a record of records, nothing a guest shows.

## 1. What was read

What ran in these guests is the kernel image and the test driver inside it, not a WDM driver binary: `src/kernel/vxd.asm` holds the lines the evidence quotes ("WINWDM: DriverEntry and control device ready, ...", "WINWDM: filter stack, deferred completion and cancellation PASS", "WINWDM: QEMU PCI port counter 2, PnP and D3/D0 PASS, pending I/O drained on removal", lines 343 to 347). On Windows 3.x no PE image is loaded: the tree has no client for the loader there (`README.md`; task 2.2).

The guest helper is `W16CHECK.EXE`, built from `src/qa/win16_target_check.c` (rule in `src/mk/gui.mk`). With `/install=<target>` it starts the distribution's Win16 wizard (`A:\WIN3\SETUP.EXE`, from B: when A: has no such file), operates its version list, installs the target and writes `C:\WDMQA\INSTALL.TXT`; after a restart of Windows in 386 enhanced mode, `/check=<target>` writes `C:\WDMQA\LIVE.TXT` and passes only when `GetWinFlags` has `WF_ENHANCED`, the active target is the one installed, the kernel answers ready and its PCI check passes (`win16_target_check.c`, `WinMain`). `src/qa/RESULTS.md`, "Version selection and shell", gives the steps to repeat a case.

## 2. The kernel images

The tree's first table and its section "Version selection and shell": QEMU 10.0.13 with TCG, one x86 CPU and IDE, Windows on MS-DOS 5.0, QEMU's `pci-testdev` attached (the first lines of three of the four evidence files; the standard 3.11's file does not name the device and records the same PCI port counter). "Twenty-four separate enhanced-mode installations tested all six targets on four Win16 systems" (`src/qa/RESULTS.md`): one fresh disk copy per target, six per system, each a single reading.

| What was read | Windows 3.00 | Windows 3.10 | Windows 3.11, standard six-disk edition | Windows for Workgroups 3.11 | Evidence |
|---|---|---|---|---|---|
| The six targets (1.00, 1.05, 1.10, 1.20, 1.30, 6.0): the wizard's six labels and its default, the selected image installed as `WINWDM.386`, then after a restart the active target, the filter, deferred I/O and the PCI counter; `PASS` on both steps | six of six | six of six | six of six, each from its own copy of a fresh installation | six of six | `win300-targets.txt`, `win310-targets.txt`, `win311-standard-targets.txt`, `win311-targets.txt` |
| The installed image's SHA-256 per target | the same six values on all four systems | | | | the same four files |
| `GetWinFlags` as the helper wrote it | 0x00000429 | 0x00000C29 | 0x00000C29 | 0x00000C29 | the same four files |
| The kernel's test driver: `DriverEntry` and the control device, the filter stack with deferred completion and cancellation, the PCI port counter 2 with PnP and D3/D0, pending I/O drained on removal | read | read | not named | read | `win300-driver.txt`, `win310-driver.txt`, `win311-driver.txt` |
| The device stack the test driver built | two devices | two devices | | seven devices and a 5,000-byte extension | the same three files |
| The shell, as `src/qa/RESULTS.md` describes it | at 640x480 the version list showed all six entries; Esc and Enter on the open list kept the wizard on the version page | Info showed the active 1.20 target | File Manager's About showed "Version 3.11" and "386 Enhanced Mode"; Program Manager launched Info and Uninstall; Info showed the active 6.0 target; removal deleted the installation directory | the removal prompt | `win300-target.png`, `win300-target-list.png`, `win310-info-layout.png`, `win311-standard-about.png`, `win311-standard-group.png`, `win311-standard-info.png`, `win311-standard-uninstall.png`, `win311-remove-layout.png` |
| Further screenshots that `src/qa/RESULTS.md` does not describe | `win300-group.png`, `win300-info.png`, `win300-pci.png`, `win300-setup.png`, `win300-uninstall.png` | `win310-group.png`, `win310-target.png`, `win310-uninstall.png` | | `win311-group.png`, `win311-pci.png`, `win311-uninstall.png` | not read here |

`installed-drivers.txt` names one installed image per system for these guests: 1.00 on Windows 3.00, 1.20 on 3.10 and 6.0 on Windows for Workgroups 3.11, each with the SHA-256 the target files give.

The images read are not the bytes of `bin/` as placed: the six SHA-256 values of the target files (6.0's `dbb17435...`) differ from those of `bin/WIN3/*.386` (`WINWDM.386` `ac712e49...`, as `src/qa/evidence/rebuild-matrix.txt` lists it). The later run of section 3 read the rebuilt image on Windows 3.1 only.

## 3. The rebuilt distribution

The tree's section "Rebuilt distribution" (`src/qa/evidence/rebuild-matrix.txt`): QEMU 8.2.2, one CPU, TCG, `pci-testdev` attached. On Windows 3.1 (as the evidence names it; `src/qa/RESULTS.md` the same), from the rebuilt floppy, `W16CHECK /install=6.0` operated the rebuilt Win16 wizard and `W16CHECK /check=6.0` passed after the restart (`GetWinFlags` 0x00000C29); one reading. Windows 3.00, the standard 3.11 and Windows for Workgroups 3.11 were not run again with the rebuilt images ("their kernel sources did not change; only the compiler did", the evidence says).

## 4. The guests' media

The tree's section "Guest media": the Windows 3.00, 3.10 and Workgroups 3.11 floppies reconstructed from PCjs disk descriptions and checked against their published MD5 values; the standard 3.11 from six 1.44 MB images, whose SHA-256 values, the installed `WINFILE.EXE`, `KRNL386.EXE`, `USER.EXE` and `GDI.EXE` hashes and the source repository's commit `win311-standard-targets.txt` records. The standalone `WINVER` showed 3.10 on the standard 3.11, File Manager's About 3.11. Install images are not tracked here (`AGENTS.md`, "Third-party material and provenance").

## 5. What is not read

- A WDM driver binary on any of the four systems: the loader has no client on Windows 3.x (task 2.2); task 2.3 reads that.
- Full exercise of the VMM backend's stage-2 services (record 0004) on Windows 3.x is not recorded here: `docs/testing/vmm-stage-2.md` reads them on Windows 95. Section 3 records the imported distribution's rebuilt-image check; `docs/testing/vmm-file-services.md`, section 4, records later Windows 3.1 start-up-only readings of images built from this repository's source.
- What the `GetWinFlags` values mean beyond the helper's test of `WF_ENHANCED`: written as recorded, not interpreted.
