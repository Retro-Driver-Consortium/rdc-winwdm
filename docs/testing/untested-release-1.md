# Untested in release 1

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These parts were not tried in the systems named, or not tried at all, when this release was made. They are listed so that nothing is taken as working that was not tried. What was tried is in the test records under `docs/testing/`.

The final round of readings is the minimal smoke set, the xHCI98 controls and one picked leg per feature per system family. The readings a lane listed for it that were not otherwise read are named here.

### Names and files

- Whether a file this package installs has the same name as a file of Windows 95 or Windows NT 3.1, 3.50, 3.51 or 4.0 was not checked (task 0.9).
- Unchanged WDM 1.0 drivers from outside this project were not started on Windows 95, retail or OSR2 (task 3.3).
- Unchanged WDM 1.0 drivers from outside this project were not started on Windows NT 3.1, 3.50, 3.51 or 4.0 (task 4.3).

### The programs

- The Setup and Uninstall of the NT 3 edition were tried on Windows NT 3.51 only, and so was KITCHK.EXE, whose PCI diagnostic passed in each of the six targets; on Windows 95, Windows NT 3.1 and 3.50 the Setup and Uninstall were not tried, and the J4 and J5 readings and the package's other programs were not tried (task 0.10; `ww-next6-j4-nt31-351`, `ww-next6-j5-w95`).

### Windows 95

- Reading a hosted driver's image was tried on Windows 95 OSR2 only; a file of the system's opened, read or written by a hosted driver was not tried, and Windows 95 retail was not tried (task 1.3).
- A hosted USB controller driver was tried on Windows 95 OSR2 with a device, and on that system a class driver on a USB keyboard was loaded and started; using the keyboard was not tried. Removing a device, stopping or restarting it, shutdown, and Windows 95 retail with a hosted driver were not tried (task 3.2).
- The gateway that lets a Windows program reach a hosted driver was not tried on Windows 95 retail, and the OSR2 readings 1 to 6 of record 0029, section 5, were not made (task 3.4; `gate-osr2-r1`, `gate-osr2-r2`, `gate-osr2-r3`, `gate-osr2-r4`, `gate-osr2-r5`, `gate-osr2-r6`, `gate-retail-r1`, `gate-retail-r2`, `gate-retail-r3`, `gate-retail-r4`, `gate-retail-r5`, `gate-retail-r6`).
- The VMM backend's larger image, with the names of record 0025, was not read again on Windows 95 OSR2: the regression reading of `docs/testing/vmm-stage-2.md`, section 4.6, was listed for the guest round and not taken (task 3.2; record 0025, section 5; `ww7-osr2-xhci-stage2`).
- APM standby and suspend translated into power requests to the hosted drivers, and the shutdown that tells every hosted driver and waits for the end, were not tried in a guest (task 3.5; design record 0038). Release 1's final round reads a standby and its resume and a shutdown on Windows 95 OSR2 (task 3.5-R); a refused sleep, a suspend, a critical suspend after which the drivers are not told, a driver that does not answer its shutdown, and Windows 95 retail were not tried.
- The Windows 95 OSR2 hosted reboot trace is owed (task 3.5-R, record 0038, section 3.3.1).
- Structured exceptions on the VMM backend: the VMM's own faults and the narrowed load check (steps 7 and 8 of record 0007) were read on Windows 95 OSR2.1 only; Windows 95's first release, any machine, a SafeSEH table on a guest, stage 1's loader with an image that holds them, and a handler of another VxD's while an interrupt is taken with another selector in FS were not read (task 1.4; `docs/testing/vmm-seh-load-check.md`, section 12).
- The class module that stands in where a system has no PORTCLS of its own was not tried on Windows 95 (task 5.1).
- The stream class, STREAM.SYS loaded from WINWDM.386's folder with the WKSTRM.SYS and WKSTRMC.SYS test drivers, was not tried on Windows 95 OSR2 (task 5.3; record 0033, section 8, step 6, JOB 3; `ww-strm-osr2`).

### Windows 3.1 and Windows for Workgroups 3.11 (experimental)

- The driver host on Windows 3.1 and Windows for Workgroups 3.11 is experimental. It was tried in an emulator only, where test drivers and the package's USB controller driver started and the controller driver found a USB device. No driver for a USB device was tried, and nothing in this release makes a USB device usable by Windows 3.x or its programs.
- The devices a driver is given are named by lines added to `SYSTEM.INI` by hand; Setup does not write them.
- The standard Windows 3.11 was not tried. Windows 3.0 ended by itself after its drivers had started, and is not part of this release.

### Windows NT 3.1 to 4.0

- The driver host with the package's audio driver was not tried on Windows NT 3.50 or 3.51 (task 4.1).
- The setting that lowers the version of the driver interface a hosted driver is told was tried on Windows NT 3.1, 3.50, 3.51 and 4.0, but not on Windows 95; the mark left when a start is stopped while such a driver is loading, and the setting that ignores the level, were not tried (task 1.6).
- Whether a USB controller is left to WINUSB when WINUSB drives it was not tried on Windows NT 3.1 to 4.0 (task 4.4; `ww-next8-nt40-winusb-beside`).
- The driver host was tried on Windows NT 3.1, 3.50, 3.51 and 4.0. It was not tried with a usbd.sys file taking precedence over the host's own support, with the class name and class GUID a device's INF gives (`ww-next8-nt40-class`), or with the two USB support routines that the usbd.sys of rdc-usb-windows imports; a class driver on a USB device was not tried on Windows NT 3.1, 3.50 or 4.0 (task 4.6).
- The ww-next8 readings of rdcuehci.sys under the host on Windows NT 4.0, of rdcucm.sys as a bridge's upper filter (Windows NT 3.1, 3.50 and 4.0), of the rebuilt host files on Windows NT 3.1, 3.50 and 3.51, and of SharedUserData->NtMajorVersion on Windows NT 3.1, 3.50, 3.51 and 4.0 (question 20) were not tried (task 4.6; `ww-next8-nt40-ehci`, `ww-next8-nt31-cmfilt`, `ww-next8-nt35-cmfilt`, `ww-next8-nt40-cmfilt`, `ww-next8-nt31-rebuilt`, `ww-next8-nt35-rebuilt`, `ww-next8-nt351-rebuilt`, `ww-next8-ntall-shareduser`).
- The class name, class GUID and capability word at the end of each line of the driver host's tree (`HOSTCTL tree`), and the capability word in the gateway's node list, were not tried on Windows NT 3.1, 3.50, 3.51, 4.0 or Windows 95 (design record 0034; tasks 4.6 and 3.4; `treeclass-nt40-tree`, `treeclass-osr2-nodes`).
- With the images built with MSVC, target device notification and the bus test were not tried on Windows NT 3.1, 3.50, 3.51 or 4.0, the level override was not tried on Windows NT 3.50, 3.51 or 4.0, and WKW110.SYS was not tried on Windows NT 3.50, 3.51 or 4.0 (record 0028, section 9, the M3 readings; `m3-nt31-notify`, `m3-nt35-notify`, `m3-nt35-level`, `m3-nt35-w110`, `m3-nt351-notify`, `m3-nt351-level`, `m3-nt351-w110`, `m3-nt40-notify`, `m3-nt40-level`, `m3-nt40-w110`).
- The stream class, STREAM.SYS with the WKSTRM.SYS test minidriver read by STRMTEST.EXE, was not tried on Windows NT 3.51 (task 5.3; record 0033, section 8, step 6, JOB 2; `ww-strm-nt351`).
- The stream class with WKSTRM.SYS and WKSTRMU.SYS (the build with no synchronization) was not tried on Windows NT 4.0, and neither was the driver host's locking routine reached by a program's bad buffer from two threads at once (task 5.3; record 0033, section 8, steps 5 and 6; `ww-strm-nt40`, `streamb-nt40-badbuf`).
- The maximum reported level (`WdmMaxLevel`, `NdisMaxLevel` and `HOSTCTL maxlevel`) was not read in a guest: not the NT host with the setting, not the platform reading `[WINWDM]` of `SYSTEM.INI` on Windows 95 and Windows 3.x, and not `WKNDIS.SYS` reading `NdisMaxLevel` on any system (task 1.6; record 0006, section 13; `docs/testing/maximum-level.md`).
- PCI functions published to the driver host by rdc-usb-windows' `rdcucm.sys` behind a tunnel (an xHCI placed, published, started and withdrawn), and a hosted driver's configuration calls on a bus numbered after the host's start, were not tried on Windows NT 3.1, 3.50, 3.51 or 4.0; nor was the walk's change that starts every stack after the walk (design record 0037; task 4.7). Only on one processor where the HAL does not handle the tunnel's buses, and only for memory BARs below 4 GB placed inside the window the firmware left on the port.

### NDIS

- Task 6.10-R's full Windows 95 OSR2 shutdown trace and the shutdown traces for WINWDM-hosted devnodes on Windows 98 First and Second Edition and Me are owed ([NDIS final round readings](ndis-final-round-readings.md#readings-owed-for-610-r)).
- Task 6.10-R's Windows 98 Second Edition loader gate, Second Edition and Me traffic, First Edition major-5 registration, and Windows 2000 RTM loader stub readings are owed ([NDIS final round readings](ndis-final-round-readings.md#readings-owed-for-610-r)).
- The NDIS 5 network driver host was not tried on Windows 95 or Windows NT 3.1 to 4.0 (task 6.2).
- The NDIS translators (WKNDIS95.SYS for Windows 95, WKNDIS3.SYS and WKNDIS31.SYS for Windows NT 3.1 to 4.0) were not tried on any system; they are host-tested only, and the hosted CDC-ECM miniport's TCP/IP ping was not read on Windows 95 OSR2 or Windows NT 3.51 (tasks 6.2 to 6.5 and 6.7; `95osr2-net`, `nt351-net`).
- Installing the NDIS layer with Setup, adding its network adapter from the kit's NDIS folder (OEMSETUP.INF on Windows NT 3.1 to 4.0, WKNDIS95.INF on Windows 95) and removing them were not tried on any system (task 7.4).
