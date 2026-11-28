# Untested in release 1

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This list records gaps in release 1 coverage, including Windows 3.x work deferred to release 2 and other outstanding readings. [Release 1 readings](release-1-readings.md) tracks the readings moved into release 1 and the final-round readings for those tasks. The [test plan](test-plan.md#3-the-readings-per-kind) lists the readings by kind.

### Windows 95

- The named record 0029, section 5 gateway readings 1 to 6 remain unrecorded on Windows 95 retail and OSR2 (task 3.4; `gate-osr2-r1`, `gate-osr2-r2`, `gate-osr2-r3`, `gate-osr2-r4`, `gate-osr2-r5`, `gate-osr2-r6`, `gate-retail-r1`, `gate-retail-r2`, `gate-retail-r3`, `gate-retail-r4`, `gate-retail-r5`, `gate-retail-r6`). Record 0053 aliasing and blocked-exit runs on both guests are in the [gateway test record](gateway-stream-pins.md#windows-95-retail-and-osr2-aliasing-and-blocked-exit).
- Structured exceptions on the VMM backend: the VMM's own faults and the narrowed load check (steps 7 and 8 of record 0007) were read on Windows 95 OSR2.1 and repeated on retail. The retail boots are in the [release 1 guest readings](release-1-guest-readings.md#14-r---vmm-structured-exceptions). A physical machine, VMM services beyond the six in section 3 of the test record, a SafeSEH table on a guest, stage 1's loader with an image that holds them, and a handler of another VxD's while an interrupt is taken with another selector in FS were not read (task 1.4; `docs/testing/vmm-seh-load-check.md`, section 12).
- Audio playback, capture and device removal through the PortCls library on Windows 95 OSR2 remain unread. The passing run covered library mapping, import linking and driver start (task 5.1-R, [PortCls library reading](portcls-library-reading.md)).
- On Windows 95 OSR2, `avs-53r-osr2-2` verified Explorer installer placement of `STREAM.SYS` beside `WINWDM.386` and stage 2 loading that copy after a clean restart. The single QEMU reading `avs-53s-osr2-3` completed clause b on OSR2 by confirming surprise removal of child 2 with four reads held, completion of all four with `STATUS_DEVICE_REMOVED` while the pin and filter handles were open, and successful `REMOVE_DEVICE` ([stream class final-round readings](stream-class-final-round-readings.md#osr2-removal-with-outstanding-kernel-reads)). The single QEMU job `avs-c-osr2-strm-3` completed clause c with the [Win32 STREAM.SYS lifecycle on the QA gateway](stream-class-final-round-readings.md#windows-95-osr2-win32-gateway). Release images refuse video operations. Client exit was observed with WAIT returning at its deadline before the close notices. Rundown when VWIN32 unwinds a blocked DIOC remains unobserved ([gateway test record](gateway-stream-pins.md#coverage-limits)).
- Task 5.5-R has a single [Windows 95 OSR2 QEMU reading of synthetic AVStream](gateway-stream-pins.md#windows-95-osr2-synthetic-avstream) through the record 0053 QA gateway (`avs-c-osr2-avs-1`). It passed six patterned frames, targeted cancellation, STOP and restart, and pin instance recovery after filter-before-pin close. The OSR2 XP UVC camera reading and the release-image gate (question 323) are owed. Windows 95 retail is outside the AVStream capture matrix (record 0050, section 7).
- Task 3.5-R's normal-suspend callbacks remain unread in a guest. The OSR2 normal-suspend row records the Windows 95 stall in QEMU ([issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md)). The [guest readings](release-1-guest-readings.md#35-r---windows-95-apm-and-shutdown) cover standby/resume, veto and critical resume with the hosted test stacks. The xHCI readings, shutdown and restart to MS-DOS on both editions, the OSR2 hosted reboot trace, and the retail hosted APM and pending-shutdown readings remain owed.

### Windows 3.x (release 2)

- The driver host on Windows 3.1 and Windows for Workgroups 3.11 is experimental. It was tried in an emulator only, where test drivers and the package's USB controller driver started and the controller driver found a USB device. The emulator readings covered controller enumeration. A driver for a USB device and its integration with Windows 3.x programs remain outside those readings.
- The devices a driver is given are named by lines added to `SYSTEM.INI` by hand; Setup does not write them.
- The standard Windows 3.11 was not tried. Windows 3.0 ended by itself after its drivers had started, and is not part of this release.

The WIN3 installer and experimental host return in release 2. Roadmap question 246 and the question 304 follow-up cover the release scope. The [maintainers' release 1 guest readings decision](../roadmap.md#decided) records the placement of the Windows 3.x notification and level readings.

- 2.2-R: The Windows 3.0 exit, including a boot without `WINWDM.386`, the standard Windows 3.11, and `PageUseAlign` after VMM initialization.
- 2.3: Start unchanged WDM 1.0 binaries on each Windows 3.x target. See the [release 2 task](../roadmap-release-2.md#phase-2---windows-30-and-31x-in-386-enhanced-mode).
- 0.10-R: `WIN3` Setup, Info and Uninstall and the `W16CHECK.EXE` install and live checks on Windows 3.0 and 3.1 in 386 enhanced mode and Windows for Workgroups 3.11 (record 0023, section 8.3). This includes Setup's `SYSTEM.INI` edits and the `/cleanup` path.
- 1.4-R: Windows 3.x target device notification.
- 1.6-R: `[WINWDM]` in `SYSTEM.INI` for `WdmMaxLevel` and `NdisMaxLevel`, and the NDIS host's reading of the cap on Windows 3.x.

### Windows NT 3.1 to 4.0

- Task 4.10-R still owes the guest readings of the WDMHOST controller inventory, including v2 disk numbers and SCSI addresses, port association, shared ports and removal or restart (design record 0056).

- The class name, class GUID and capability word at the end of each line of the driver host's tree (`HOSTCTL tree`), and the capability word in the gateway's node list, were not tried on Windows NT 3.1, 3.50, 3.51, 4.0 or Windows 95 (design record 0034; tasks 4.6 and 3.4; `treeclass-nt40-tree`, `treeclass-osr2-nodes`).
- The NT 3.51 stream class readings used floppy-staged kit files. They cover preservation and loading of an existing `STREAM.SYS` after `HOSTCTL install` and removal with reads outstanding, as do the NT 4.0 readings. A separate NT 4.0 emulator run read changing frames from the simulated camera. The NT 3.51 Program Manager installer path is outside these readings ([stream class final-round readings](stream-class-final-round-readings.md)).
- For task 5.5-R, [NT 4.0 passed its simulated UVC 1.0 checks](avstream-nt-camera.md#nt-40-simulated-camera-passes) in QEMU (`avs-55-nt40-8` and `avs-55-nt40-9`, historical WINUSB bridge). The [single QEMU reading with the real Logitech Brio 100](avstream-nt-camera.md#nt-40-real-camera-pass) (`avs-brio-nt40-6`) passed its checks via `rdcuehci.sys` under WDMHOST. Both configurations used XP `usbvideo.sys`. [Pin close on NT 3.51](avstream-nt-camera.md#nt-351-pin-close-remains-open) remains an open fault after both cameras delivered frames.
- The hosted synthetic AVStream reading is owed on NT, including 3.1 and 3.50. XP camera capture on NT 3.1 and 3.50 is outside the planned release 1 readings. The hosted USB stack is the qualification path ([record 0050, sections 3.5 and 7](../design/0050-avstream.md)). Camera capture through the NT WINUSB bridge is not applicable (maintainers: "anyone using WDMHOST or RDC USB Windows will not have WINUSB or USBNT installed").

### Windows 98, Me and 2000

- For task 5.5-R, the [single Windows 2000 RTM QEMU reading](avstream-native-rig.md#twelfth-qemu-readings) (`avs-9x-w2k-12`) passed with the supplement, XP `usbvideo.sys` and simulated UVC 1.0. It covered eight changing frames, the capture lifecycle and withdrawal of the camera interface on removal.
- With the same simulated camera, [Windows 98 Second Edition and Me](avstream-native-rig.md#fourteenth-qemu-readings) each captured eight changing frames in single QEMU readings `avs-9x-98se-14` and `avs-9x-me-14`. Camera detach and guest-side interface withdrawal are owed on both. Me also owes cancellation from the issuing thread.
- Qualification of the staged devnode loader for routine use and a Windows 98 First Edition camera reading are owed before claiming camera compatibility there ([record 0050, section 7](../design/0050-avstream.md#7-guest-readings-owed-and-limits-question-559)). A second video capture input is to be read if one is available.

### NDIS

- Task 6.10-R's full Windows 95 OSR2 shutdown trace and the shutdown traces for WINWDM-hosted devnodes on Windows 98 First and Second Edition and Me are owed ([NDIS final round readings](ndis-final-round-readings.md#readings-owed-for-610-r)).
- Task 6.10-R's Windows 98 Second Edition loader gate, Second Edition and Me traffic, and First Edition major-5 registration readings are owed ([NDIS final round readings](ndis-final-round-readings.md#readings-owed-for-610-r)).
- [NDIS final-round readings](ndis-final-round-readings.md) records the NDIS host, translators and hosted CDC-ECM traffic on Windows 95 OSR2 and Windows NT 3.1, 3.51 and 4.0 (tasks 6.2-R, 6.3-R, 6.4-R and 6.7). On Windows 95 OSR2, the value of `WkNdisAddress` in the node's software key after a restart and 8000-byte pings after replug remain unread. Task 6.3-R also owes the node checks on Windows 95 retail, OSR1, OSR2.1 and OSR2.5 where guests are available. The [maintainer decision](../roadmap.md#decided) covers the single pre-replug timeout in `wwrel4-w95-usbnet-r-1`. Windows NT 3.50 and Windows 95 retail readings are still owed in the [release 1 readings](release-1-readings.md).
