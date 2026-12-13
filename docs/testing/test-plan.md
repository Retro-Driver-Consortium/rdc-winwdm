# The test plan: each target system, its guests and its readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The following paragraph records the superseded release assignments.

Roadmap task 0.8. For each system WINWDM targets: what is read on it, on what, and what is already recorded. A plan is not a result: the "Recorded in" column names the record that holds a reading, and "to read" means none is recorded in this repository yet. The release scope is the maintainers' (`docs/roadmap.md`, "Decided"): the NT 3.1 to 4.0 and Windows 95 rows are in the first release; the Windows 3.0 and 3.1x rows are release 2 (maintainers: "Out, release 2 (Recommended)", host rows of Phase 2). They have since moved to release 3 with all Windows 3.x work (maintainers; `docs/roadmap-release-2.md`).

All WINWDM readings qualify release 2 (maintainers; roadmap questions 574 and 580).

Roadmap question 566 records approval of the plan's wording.

## 1. What every reading is

Every guest reading so far is on QEMU (`AGENTS.md`, "How work is done": a reading on an emulator is called that; a single reading is called single). No reading on a real machine is recorded here, and none is required: emulator readings may close a hardware exit when the task line says so (question 44). The guests are overlays on read-only base images; a base is never written.

## 2. The systems

| System | Role | Backend | Guest | Release |
|---|---|---|---|---|
| Windows NT 3.1 | target | NT image, driver host | QEMU, one x86 CPU, IDE | later release |
| Windows NT 3.50 (SP3) | target | NT image, driver host | QEMU | later release |
| Windows NT 3.51 | target | NT image, driver host | QEMU | later release |
| Windows NT 4.0 | target | NT image, driver host | QEMU | later release |
| Windows 95 (OSR2 is the base the VMM records name) | target | VMM image, loader | QEMU | later release |
| Windows 98 First Edition | native WDM reference and WINWDM supplement target | optional WDM and NDIS supplements | QEMU | release 2 |
| Windows 3.1, Windows for Workgroups 3.11 (386 enhanced mode) | target | VMM image, loader client | QEMU | release 3, as an experimental driver host (maintainers; release 2 under the roadmap question 304 follow-up) |
| Windows 3.0, standard 3.11 (386 enhanced mode) | target | VMM image | QEMU | release 3 (Windows 3.0 exit still to be explained) |

## 3. The readings, per kind

Each row is a kind of reading, the systems it applies to, and the record that holds what was read. This plan does not repeat the records' results: read the record for what was and was not observed on each system. A reading with no record named is not recorded yet.

| Reading | Applies to | Recorded in | State |
|---|---|---|---|
| Each kernel image (`WINWDM.SYS`, `WINWDM.386`, the `W1xx` targets) loads, answers its control codes, reports its target; the installed image equals the distribution's | NT 3.1 to 4.0; Windows 95; release 3: Windows 3.x | `nt-imported-readings.md`, `win3x-imported-readings.md`, `vmm-stage-2.md`, `readme-results.md` | recorded (imported readings as they stand) |
| The WDM 1.0 surface: the 320 names of the floor resolve | NT 3.1 to 4.0 (the driver host: 320 of 320 on each); the VMM backend (315 of 320: `ExRaiseStatus`, `ProbeForRead`, `ProbeForWrite`, `RtlRaiseException` and `RtlUnwind` are not supplied) | `wdm-10-surface.md`, `wdmhost-surface.md` | recorded, host only; incomplete on the VMM backend |
| The WDM 1.10 surface and target device notification | NT 3.1 to 4.0; the VMM backend | `wdm-110-surface.md`, `wdm-110-notify.md` | recorded (QEMU) |
| The PE loader of the VMM backend: map, relocate, link, `DriverEntry`, create, control, close, unload | Windows 95 (Windows 98 as a reference) | `vmm-pe-loader-readings.md` | recorded (QEMU, first stage) |
| The Windows 3.x loader client: drivers named in `[WINWDM]` read, started, their interrupts and DMA, an unchanged USB controller driver enumerating a device, the system's end | Release 3: Windows 3.1, Windows for Workgroups 3.11 (Windows 3.0 read as well) | `vmm-win3x.md` (section 9) | recorded (QEMU, single) |
| The driver host (`WDMHOST.SYS`): bus drivers, child devices, removal, restart, shutdown | NT 3.1 to 4.0 | `wdmhost-bus-drivers.md` | recorded (QEMU) |
| Libraries, files and the user-mode gateway for hosted drivers | Windows 95 | `vmm-libraries.md`, `vmm-file-services.md`, `vmm-gateway.md` | the records say which parts are host only |
| Hardware paths a driver uses: PCI I/O, DMA, line interrupts | NT 3.1 to 4.0; Windows 95 | `nt-imported-readings.md`, `vmm-stage-2-names.md` | recorded as the files say |
| Class modules `PORTCLS.SYS` and `KS.SYS` | NT 3.1 to 4.0 | `nt-imported-readings.md`, `readme-results.md` | recorded (QEMU) |
| Class module `USBD.SYS` | NT 3.1 to 4.0 | `readme-results.md` ("Native USB descriptor helpers"); the host USB bridge tests are recorded separately in `wdmhost-bus-drivers.md` | build and export names checked; live transfers through the module unverified, to read |
| Unchanged vendor driver binaries on the host | NT 3.1 to 4.0; Windows 95 and 98 (the loader) | `readme-results.md` | recorded for the systems it names |
| Setup, Info and Uninstall: install, run, remove | NT 3.1 to 4.0; Windows 95 | `nt-imported-readings.md`, `programs-runtime.md` (section 7) | NT 3.51 Setup and Uninstall through six targets recorded; the other programs and systems to read |
| The desktop installer: WDM alone by default; the NDIS layer offered as an optional component, off by default, once its images are in the build (task 7.4) | NT 3.1 to 4.0; Windows 95 | none | to read |
| The NDIS 5 miniport host and its translators (Phase 6) | NT 3.1 to 4.0; Windows 95 | `ndis-host.md` (host tests) | host tests only; guests to read |
| Each output name against the system's own files | NT 3.1 to 4.0; Windows 95 | `names-check.md` | to read |

## 4. Order and gating

- Host tests (`make check`) run first on every change; a change a guest cannot show is host only and the record says so.
- A guest reading follows a built, checked image. Readings are batched: one round on the combined image of a batch, not one per branch.
- These readings qualify WINWDM for release 2 (roadmap questions 574 and 580). Read each row on all applicable Windows 95 and NT 3.1, 3.50, 3.51 and 4.0 systems. A row remains open for every applicable system and operation not covered by its cited records, including rows with host-only or partial readings.
- Windows 3.x host and installer readings are release 3 work (maintainers). Windows 98 First Edition also serves as a native WDM reference. Read its WINWDM supplements under tasks 1.5-R, 5.5-R and 6.10-R.
- User-journey gates (maintainers). Each cut is gated by:
  - An all-options Setup reading on every supported system: every component ticked, the highest level of each, the restarts taken, the Start menu entries visible and the programs open.
  - User-journey legs that start from the vendor's original package, go through the GUI converter and Have Disk, and end with the adapter working.
  - Real-hardware 98 SE readings, as release gates when the hardware is available.
- Emulated guests start with a RAM-fill pattern before boot, so a bug in uninitialised memory shows in emulation. Zeroed RAM hid the PELDR layout bug.
- Build checks enforce the platform rules already known, so a rule found once is not found again by a guest. The PELDR layout check is the example.

## 5. What the plan does not decide

Which systems a given release lists as supported is the maintainers'. The plan names what is read; a system with no recorded reading in a row is not described as tested for it.
