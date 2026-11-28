# Untested in release 1

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This list records the parts skipped or still without a reading on the systems named. See [Release 1 readings owed](release-1-readings.md) for the readings moved into release 1. The test records under `docs/testing/` say what was tried.

### Windows 95

- The gateway that lets a Windows program reach a hosted driver was not tried on Windows 95 retail, and the OSR2 readings 1 to 6 of record 0029, section 5, were not made (task 3.4; `gate-osr2-r1`, `gate-osr2-r2`, `gate-osr2-r3`, `gate-osr2-r4`, `gate-osr2-r5`, `gate-osr2-r6`, `gate-retail-r1`, `gate-retail-r2`, `gate-retail-r3`, `gate-retail-r4`, `gate-retail-r5`, `gate-retail-r6`).
- Structured exceptions on the VMM backend: the VMM's own faults and the narrowed load check (steps 7 and 8 of record 0007) were read on Windows 95 OSR2.1 only. A physical machine, a SafeSEH table on a guest, stage 1's loader with an image that holds them, and a handler of another VxD's while an interrupt is taken with another selector in FS were not read (task 1.4; `docs/testing/vmm-seh-load-check.md`, section 12).
- The class module that stands in where a system has no PORTCLS of its own was not tried on Windows 95 (task 5.1).
- The stream class, STREAM.SYS loaded from WINWDM.386's folder with the WKSTRM.SYS and WKSTRMC.SYS test drivers, was not tried on Windows 95 OSR2 (task 5.3; record 0033, section 8, step 6, JOB 3; `ww-strm-osr2`).

### Windows 3.1 and Windows for Workgroups 3.11 (experimental)

- The driver host on Windows 3.1 and Windows for Workgroups 3.11 is experimental. It was tried in an emulator only, where test drivers and the package's USB controller driver started and the controller driver found a USB device. No driver for a USB device was tried, and nothing in this release makes a USB device usable by Windows 3.x or its programs.
- The devices a driver is given are named by lines added to `SYSTEM.INI` by hand; Setup does not write them.
- The standard Windows 3.11 was not tried. Windows 3.0 ended by itself after its drivers had started, and is not part of this release.

The following readings stay in release 2 under roadmap questions 246 and 304, which bring only the experimental driver host into release 1.

- 0.10-R: `WIN3` Setup, Info and Uninstall and the `W16CHECK.EXE` install and live checks on Windows 3.0 and 3.1 in 386 enhanced mode and Windows for Workgroups 3.11 (record 0023, section 8.3). This includes Setup's `SYSTEM.INI` edits and the `/cleanup` path.
- 1.4-R: Windows 3.x target device notification.
- 1.6-R: `[WINWDM]` in `SYSTEM.INI` for `WdmMaxLevel` and `NdisMaxLevel`, and the NDIS host's reading of the cap on Windows 3.x.

### Windows NT 3.1 to 4.0

- The class name, class GUID and capability word at the end of each line of the driver host's tree (`HOSTCTL tree`), and the capability word in the gateway's node list, were not tried on Windows NT 3.1, 3.50, 3.51, 4.0 or Windows 95 (design record 0034; tasks 4.6 and 3.4; `treeclass-nt40-tree`, `treeclass-osr2-nodes`).
- The stream class, STREAM.SYS with the WKSTRM.SYS test minidriver read by STRMTEST.EXE, was not tried on Windows NT 3.51 (task 5.3; record 0033, section 8, step 6, JOB 2; `ww-strm-nt351`).
- The stream class with WKSTRM.SYS and WKSTRMU.SYS (the build with no synchronization) was not tried on Windows NT 4.0, and neither was the driver host's locking routine reached by a program's bad buffer from two threads at once (task 5.3; record 0033, section 8, steps 5 and 6; `ww-strm-nt40`, `streamb-nt40-badbuf`).

### NDIS

- The NDIS 5 network driver host was not tried on Windows 95 or Windows NT 3.1 to 4.0 (task 6.2).
- The NDIS translators (WKNDIS95.SYS for Windows 95, WKNDIS3.SYS and WKNDIS31.SYS for Windows NT 3.1 to 4.0) were not tried on any system; they are host-tested only, and the hosted CDC-ECM miniport's TCP/IP ping was not read on Windows 95 OSR2 or Windows NT 3.51 (tasks 6.2 to 6.5 and 6.7; `95osr2-net`, `nt351-net`).
