# Release notes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The release notes of WINWDM, the first release from this repository. Their wording is a draft until the maintainers approve it (`AGENTS.md`: user-visible texts are the maintainers' wording). The notes say what the package does; what was read on which system is in `docs/testing/`, except the list of what was not tried, carried below so that no one takes an untried part as working.

## What this is

WINWDM is a source-compatible subset of the Windows Driver Model for legacy x86 Windows. The same driver source builds for the Windows Virtual Machine Manager and for the NT I/O Manager, and unchanged WDM driver binaries can be loaded on systems that have no WDM loader of their own (`README.md`; `AGENTS.md`, "Purpose").

This release runs on:

- Windows NT 3.1, 3.50, 3.51 and 4.0, through the driver host `WDMHOST.SYS`.
- Windows 95, through the loader in `WINWDM.386`.
- Windows 3.1 and Windows for Workgroups 3.11 in 386 enhanced mode, as an experimental driver host.

The optional NDIS 5 layer runs on Windows 95 and on Windows NT 3.1 to 4.0. Windows 3.0, the standard Windows 3.11 and WDM 1.20 are release 2 (below). Windows 98 and later carry their own WDM loader; rdc-winwdm is not required there (`AGENTS.md`, "Purpose").

## What's new

There is no earlier release from this repository to compare with. The list is what a user can see of the work since the WINWDM 1.1-pre tree was placed here.

- **A driver host for unchanged WDM drivers on Windows NT 3.1 to 4.0.** `WDMHOST.SYS` maps each driver image itself, links its imports against the running kernel and HAL, and supplies the WDM 1.10 names those systems lack. It runs a Plug and Play manager over PCI: a device object for every matching function, resources through the HAL, and start and power requests. It hosts bus drivers, their children and their filters, with removal, restart and shutdown, and it gives a device the class name and class GUID of the INF that installed its driver (`README.md`, "WDM driver host on native NT").
- **The host reports WDM 1.10**, and a hosted driver can be told a lower level for troubleshooting, with `HOSTCTL level` or the `WdmLevel` value (`docs/using/wdmhost-keys.md`).
- **USB devices through WINUSB.** Where WINUSB's NT driver is installed, a hosted driver's INF can match a USB device, and the driver's requests become WINUSB calls. On one controller either WINUSB or a hosted driver runs, never both (`README.md`, "USB drivers through WINUSB"; `docs/using/wdmhost-keys.md`).
- **A `usbd.sys` in the system's folders is used before the host's own** on NT, so a package that installs one is used.
- **Windows 95: `WINWDM.386` loads WDM drivers with its own loader**, with or without the USB supplement's `NTKERN.VXD`. It finds PCI devices through CONFIGMG, gives them resources and interrupts through VPICD, and starts them. It loads the libraries a driver imports, and a hosted driver can open files through the file worker.
- **Structured exceptions in hosted drivers on Windows 95.** A driver compiled with `__try`, `__except` and `__finally` runs with its handlers served by `WINWDM.386`: a private segment, a chain for each thread, the compiler's handler names, and a handler for a fault in WINWDM's own code or in a hosted image. A fault is reported to a handler as a non-continuable `STATUS_ACCESS_VIOLATION` with address zero and no parameters, so a handler cannot resume the faulting instruction. On Windows NT 3.1 to 4.0, the driver host supplies the `_except_handler3` set such an image imports (`docs/design/0007-vmm-structured-exceptions.md`, sections 4 and 4a; `docs/roadmap.md`, task 1.4).
- **A Win32 program reaches a driver hosted on Windows 95** through `\\.\WDMKIT`, in place of `CreateFile` on the driver's link, which Windows 95 does not route to it. The gateway opens a device, sends its controls, lists interfaces and devices, and asks Windows to remove a device (`docs/using/vmm-gateway.md`).
- **An experimental driver host on Windows 3.1 and Windows for Workgroups 3.11.** `WINWDM.386` starts WDM drivers for PCI devices named in the `[WINWDM]` section of `SYSTEM.INI` (`docs/using/win3x-driver-host.md`).
- **A `PORTCLS.SYS` for Windows 95.** It is the driver host's PortCls built as a library that `WINWDM.386` loads for a hosted audio driver, with the names those drivers import.
- **An optional NDIS 5 layer on Windows 95 and Windows NT 3.1 to 4.0.** `WKNDIS.SYS` hosts an NDIS 5 miniport, and a translator presents each adapter it drives to the system as an ordinary network adapter of the system's own NDIS version, so the system's protocols bind to it and the system's own NDIS drivers keep loading beside it. The translators are `WKNDIS95.SYS` on Windows 95 and `WKNDIS3.SYS` and `WKNDIS31.SYS` on NT (`docs/using/ndis.md`).
- **The NDIS layer is an installer component.** Setup offers it on its components page, not selected by default; WDM is installed either way. `SETUP.EXE /S /NDIS` selects it on the Explorer systems. It cannot be added later: remove the kit and install it again with the box ticked (`docs/using/ndis.md`).
- **A release to copy, not a disk.** The release holds a folder for each system (`WIN3`, `NT3`, `DESKTOP`), and its Setup is run from the folder the kit was copied to; there is no installation disk or floppy image. The archive carries a `SHA256SUMS` listing of its files, made when the release is cut; it is not tracked in this repository (`README.md`, "Install"; `docs/roadmap.md`, question 2).
- **The package is built from source.** The kernel images and the driver host are built with Microsoft's compiler and the DDKs, and the Win16 and Win32 programs no longer need Open Watcom's run-time library.

## Known limitations

The full list of what this release's parts were not tried on, or not tried at all, is `docs/testing/untested-release-1.md`; what was tried is recorded in `docs/testing/`. The items below are, first, the release-1 work this tree does not yet finish, then the parts of that list a user is most likely to meet, and the limits the designs themselves state.

### Release 1 work not yet finished

The item below is a release-1 requirement that the maintainers made a blocker of the release. It is not deferred to release 2; this text will be updated when it is finished.

- **The stream class's release requirements are not complete yet.** `STREAM.SYS` is built and merged; its outstanding readings and packaging verification remain release-blocking (`docs/design/0033-stream-class-library.md`; `docs/roadmap.md`, tasks 5.3 and 5.3-R; `docs/testing/untested-release-1.md`).

### Not tried in this release

- **Windows 95:** hosted drivers were read on Windows 95 OSR2 and OSR2.1. Windows 95 retail with a hosted driver, using a keyboard through a class driver, removing, stopping or restarting a hosted device, and shutdown were not tried. The Win32 gateway was not tried in a guest: its readings 1 to 6 on Windows 95 OSR2 were not made, and it was not tried on Windows 95 retail. The Windows 95 `PORTCLS.SYS` was not tried in a guest, and neither was a file of the system opened, read or written by a hosted driver. The VMM backend's larger image was not read again on Windows 95 OSR2, and the stream class, `STREAM.SYS` with the `WKSTRM.SYS` and `WKSTRMC.SYS` test drivers, was not tried there (`docs/testing/untested-release-1.md`, "Windows 95"; `docs/design/0029-vmm-win32-gateway.md`, section 5; `docs/design/0025-vmm-stage-2-names.md`, section 5; `docs/design/0033-stream-class-library.md`, section 8, step 6).
- **Structured exceptions on Windows 95:** the steps of `docs/design/0007-vmm-structured-exceptions.md`, section 4, are built and merged. Steps 1 to 4 and 6 were read on Windows 95 OSR2, steps 7 and 8 on Windows 95 OSR2.1 only, and step 5 was host-tested only. Windows 95's first release, a real machine, a SafeSEH table in a guest, stage 1's loader with such an image, VMM services other than the six read, and a handler of another VxD's while an interrupt is taken with another selector in FS were not read (`docs/testing/untested-release-1.md`, "Windows 95"; `docs/testing/vmm-seh-load-check.md`, sections 4 to 12).
- **Windows 3.1 and Windows for Workgroups 3.11:** the driver host was tried in an emulator only, with test drivers and the package's USB controller driver, which found a USB device. No driver for a USB device was tried, and nothing in this release makes a USB device usable by Windows 3.x or its programs. The standard Windows 3.11 was not tried. Windows 3.0 ended by itself after its drivers had started, and is not part of this release. The devices a driver is given are named by hand in `SYSTEM.INI`; Setup does not write them (`docs/testing/untested-release-1.md`, "Windows 3.1 and Windows for Workgroups 3.11 (experimental)"; `docs/using/win3x-driver-host.md`).
- **Windows NT 3.1 to 4.0:** the driver host with the package's audio driver was not tried on NT 3.50 and 3.51. Whether a USB controller is left to WINUSB when WINUSB drives it, a hosted class driver on a USB device on NT 3.1, 3.50 and 4.0, and a `usbd.sys` from a file taking precedence over the host's own were not tried; neither were the class name and class GUID from an INF, or the two USB support routines that the `usbd.sys` of rdc-usb-windows imports. The readings `ww-next8` lists were not taken: `rdcuehci.sys` under the host on NT 4.0, `rdcucm.sys` as a bridge's upper filter, the rebuilt host files, and `SharedUserData->NtMajorVersion`. With the images built with MSVC, target device notification and the bus test were not tried on Windows NT 3.1, 3.50, 3.51 and 4.0, and the level override and `WKW110.SYS` were not tried on Windows NT 3.50, 3.51 and 4.0. The level override was tried on all four NT releases with the earlier images, but not on Windows 95; the mark a stopped start leaves and the setting that ignores levels were not tried. The stream class was not tried on Windows NT 3.51, nor with `WKSTRM.SYS` and `WKSTRMU.SYS` on Windows NT 4.0, where the driver host's locking routine was not reached by a program's bad buffer from two threads at once (`docs/testing/untested-release-1.md`, "Windows NT 3.1 to 4.0"; `docs/design/0033-stream-class-library.md`, section 8, steps 5 and 6).
- **The maximum reported level:** `WdmMaxLevel`, `NdisMaxLevel` and `HOSTCTL maxlevel` were not read in a guest: not the NT host with the setting, not the platform reading `[WINWDM]` of `SYSTEM.INI` on Windows 95 and Windows 3.x, and not `WKNDIS.SYS` reading `NdisMaxLevel` on any system (`docs/testing/untested-release-1.md`, "Windows NT 3.1 to 4.0"; `docs/testing/maximum-level.md`; `docs/design/0006-reported-levels.md`, section 13).
- **NDIS:** the host and the translators were host-tested only; none was tried on Windows 95 or NT, and the hosted CDC-ECM miniport's TCP/IP ping was not read on Windows 95 OSR2 or Windows NT 3.51. Installing the NDIS layer with Setup, adding an adapter from its INF in the system's network settings, and removing them were not tried (`docs/testing/untested-release-1.md`, "NDIS").
- **The setup programs:** the NT 3 edition's Setup and Uninstall, and `KITCHK.EXE`, were tried on Windows NT 3.51 only. The package's other programs, and the programs on Windows 95 and on Windows NT 3.1, 3.50 and 4.0, were not tried (`docs/testing/untested-release-1.md`, "The programs").
- **Names:** whether a file this package installs has the same name as a file of Windows 95 or Windows NT 3.1 to 4.0 was not checked (`docs/testing/untested-release-1.md`, "Names and files").
- **Unchanged WDM 1.0 drivers from outside this project:** none was started on Windows 95, retail or OSR2, or on Windows NT 3.1, 3.50, 3.51 or 4.0 (`docs/testing/untested-release-1.md`, "Names and files").

### Limits of the code

- **Windows 95 retail is open.** The stop before `Init_Complete` that issue 0001 records is answered on Windows 95 OSR2 by a single reading; Windows 95 retail is still open for it (`docs/issues/0001-osr2-stops-before-init-complete.md`).
- **WDM 1.20 is not in this release.** The driver host on NT reports WDM 1.10. Windows 95 reports WDM 1.0 to every driver and supplies the WDM 1.10 names separately.
- **The Windows 95 gateway is limited.** `METHOD_NEITHER` and overlapped controls are refused; `ReadFile` and `WriteFile` do not reach a hosted driver; each buffer is at most 256 KB; at most 8 controls run at once; and a control not completed in 30 seconds is cancelled (`docs/using/vmm-gateway.md`).
- **The Windows 3.x host is limited.** It finds PCI devices only and gives them the resources the BIOS gave them. A driver that opens files, maps scattered pages of memory or uses structured exceptions does not start, or fails where it does so. Devices are not removed when Windows ends. No program can open a hosted driver (`docs/using/win3x-driver-host.md`).
- **The NDIS layer is NDIS 5.0.** NDIS 5.1 is not implemented. NDIS 5 task offload, its Plug and Play and power OIDs, and WMI are not passed between the hosted miniport and the system; adapters stay at D0 and a miniport's wake-up capabilities are not offered. A stop and start of a device is seen by the system as a removal and a new arrival. The WPA and WPA2 supplicant planned with the NDIS layer is not in this release (`docs/using/ndis.md`).
- **WINUSB and hosted drivers together.** Installing, enabling or starting WINUSB while hosted drivers drive controllers can give a controller to both stacks. WINUSB's settings are honoured only when the host starts before WINUSB (`docs/using/wdmhost-keys.md`).

## Release 2

The maintainers placed these beyond the first release (`docs/roadmap.md`, "Decided"). The unfinished release-1 requirement above is not among them; moving it would take a recorded decision of the maintainers.

- **The rest of Windows 3.x.** Windows 3.0 in 386 enhanced mode, and the standard Windows 3.11, with unchanged WDM 1.0 binaries started on each (`docs/roadmap-release-2.md`, task 2.3).
- **The Windows 3.x USB stack** that makes a USB device usable by Windows 3.x and its programs: the class drivers' upper sides, and a Setup that writes the `[WINWDM]` section.
- **WDM 1.20 on every host** (`docs/roadmap-release-2.md`, task 1.5).
- **NDIS on Windows 3.x:** the translator for Windows for Workgroups 3.11, and the full NDIS layer for Windows 3.0 in 386 enhanced mode and plain Windows 3.1 (task 6.3 in `docs/roadmap.md`; tasks 6.6 and 6.8 in `docs/roadmap-release-2.md`).

The NDIS 5.1 level and the WPA and WPA2 supplicant planned with it are not part of this release yet; the roadmap now places the supplicant in release 1 (task 6.9 and task 7.4 in `docs/roadmap.md`; design record 0036), its doors for Windows 95, 98, ME, NT 3.1 to 4.0 and 2000, its programs, its desktop installer component for Windows 95 and NT 4.0 and its port of wpa_supplicant written, with a test miniport for its emulator readings. The supplicant targets WPA and WPA2; a WPA3-only network cannot be joined through a hosted driver, and a network in WPA3 transition mode is joined over WPA2.
