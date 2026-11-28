# Untested in release 1

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This list records gaps in release 1 coverage, including Windows 3.x work deferred to release 2 and other outstanding readings. [Release 1 readings owed](release-1-readings.md) tracks the readings moved into release 1 and the final-round readings for those tasks. The [test plan](test-plan.md#3-the-readings-per-kind) lists the readings by kind.

### Windows 95

- The gateway that lets a Windows program reach a hosted driver was not tried on Windows 95 retail, and the OSR2 readings 1 to 6 of record 0029, section 5, were not made (task 3.4; `gate-osr2-r1`, `gate-osr2-r2`, `gate-osr2-r3`, `gate-osr2-r4`, `gate-osr2-r5`, `gate-osr2-r6`, `gate-retail-r1`, `gate-retail-r2`, `gate-retail-r3`, `gate-retail-r4`, `gate-retail-r5`, `gate-retail-r6`).
- Structured exceptions on the VMM backend: the VMM's own faults and the narrowed load check (steps 7 and 8 of record 0007) were read on Windows 95 OSR2.1 only. A physical machine, a SafeSEH table on a guest, stage 1's loader with an image that holds them, and a handler of another VxD's while an interrupt is taken with another selector in FS were not read (task 1.4; `docs/testing/vmm-seh-load-check.md`, section 12).
- The class module that stands in where a system has no PORTCLS of its own was not tried on Windows 95 (task 5.1).
- The stream class, STREAM.SYS loaded from WINWDM.386's folder with the WKSTRM.SYS and WKSTRMC.SYS test drivers, was not tried on Windows 95 OSR2 (task 5.3; record 0033, section 8, step 6, JOB 3; `ww-strm-osr2`).

### Windows 3.1 and Windows for Workgroups 3.11 (experimental)

- The driver host on Windows 3.1 and Windows for Workgroups 3.11 is experimental. It was tried in an emulator only, where test drivers and the package's USB controller driver started and the controller driver found a USB device. No driver for a USB device was tried, and nothing in this release makes a USB device usable by Windows 3.x or its programs.
- The devices a driver is given are named by lines added to `SYSTEM.INI` by hand; Setup does not write them.
- The standard Windows 3.11 was not tried. Windows 3.0 ended by itself after its drivers had started, and is not part of this release.

These readings stay in release 2. Roadmap questions 246 and 304 cover the experimental host and the deferred Windows 3.x setup. The [maintainers' release 1 guest readings decision](../roadmap.md#decided) records the placement of the Windows 3.x notification and level readings.

- 2.2-R: The Windows 3.0 exit, including a boot without `WINWDM.386`, the standard Windows 3.11, and `PageUseAlign` after VMM initialization.
- 0.10-R: `WIN3` Setup, Info and Uninstall and the `W16CHECK.EXE` install and live checks on Windows 3.0 and 3.1 in 386 enhanced mode and Windows for Workgroups 3.11 (record 0023, section 8.3). This includes Setup's `SYSTEM.INI` edits and the `/cleanup` path.
- 1.4-R: Windows 3.x target device notification.
- 1.6-R: `[WINWDM]` in `SYSTEM.INI` for `WdmMaxLevel` and `NdisMaxLevel`, and the NDIS host's reading of the cap on Windows 3.x.

### Windows NT 3.1 to 4.0

- The class name, class GUID and capability word at the end of each line of the driver host's tree (`HOSTCTL tree`), and the capability word in the gateway's node list, were not tried on Windows NT 3.1, 3.50, 3.51, 4.0 or Windows 95 (design record 0034; tasks 4.6 and 3.4; `treeclass-nt40-tree`, `treeclass-osr2-nodes`).
- The stream class, STREAM.SYS with the WKSTRM.SYS test minidriver read by STRMTEST.EXE, was not tried on Windows NT 3.51 (task 5.3; record 0033, section 8, step 6, JOB 2; `ww-strm-nt351`).
- The stream class with WKSTRM.SYS and WKSTRMU.SYS (the build with no synchronization) was not tried on Windows NT 4.0, and neither was the driver host's locking routine reached by a program's bad buffer from two threads at once (task 5.3; record 0033, section 8, steps 5 and 6; `ww-strm-nt40`, `streamb-nt40-badbuf`).

### NDIS

- Task 6.10-R's full Windows 95 OSR2 shutdown trace and the shutdown traces for WINWDM-hosted devnodes on Windows 98 First and Second Edition and Me are owed ([NDIS final round readings](ndis-final-round-readings.md#readings-owed-for-610-r)).
- Task 6.10-R's Windows 98 Second Edition loader gate, Second Edition and Me traffic, First Edition major-5 registration, and Windows 2000 RTM loader stub readings are owed ([NDIS final round readings](ndis-final-round-readings.md#readings-owed-for-610-r)).
- [NDIS final-round readings](ndis-final-round-readings.md) records the NDIS host, translators and hosted CDC-ECM traffic on Windows 95 OSR2 and Windows NT 3.1, 3.51 and 4.0 (tasks 6.2-R, 6.3-R, 6.4-R and 6.7). On Windows 95 OSR2, both runs lost one reply in the initial 8,000-byte ping set. The first run failed the adapter-return check and the second saw the adapter return, then stalled after replugging before the post-replug traffic check. Adapter return and post-replug traffic are still owed under task 6.7. Windows NT 3.50 and Windows 95 retail readings are still owed in the [release 1 readings](release-1-readings.md).
