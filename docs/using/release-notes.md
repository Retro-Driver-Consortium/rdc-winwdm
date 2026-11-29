# Release notes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The release notes of WINWDM, the first release from this repository. Wording approval is recorded in roadmap question 566. The updated AVStream wording is draft. The notes describe the package. Test records are in `docs/testing/`.

## What this is

WINWDM is a source-compatible subset of the Windows Driver Model for legacy x86 Windows. The same driver source builds for the Windows Virtual Machine Manager and for the NT I/O Manager, and unchanged WDM driver binaries can be loaded on systems that have no WDM loader of their own (`README.md`; `AGENTS.md`, "Purpose").

This release runs on:

- Windows NT 3.1, 3.50, 3.51 and 4.0, through the driver host `WDMHOST.SYS`.
- Windows 95 (BETA), through the loader in `WINWDM.386`.

The optional NDIS 5 layer runs on Windows 95 and on Windows NT 3.1 to 4.0. The Windows 3.x hosts and their WIN3 installer return in release 2. Windows 98 and later carry their own WDM loader; rdc-winwdm is not required there (`AGENTS.md`, "Purpose"). DESKTOP keeps the native defaults on Windows 98, Me and 2000. Windows 2000 offers an optional WDM 1.20 supplement for adopted drivers.

## What's new

There is no earlier release from this repository to compare with. The list is what a user can see of the work since the WINWDM 1.1-pre tree was placed here.

- **A driver host for unchanged WDM drivers on Windows NT 3.1 to 4.0.** `WDMHOST.SYS` maps each driver image itself, links its imports against the running kernel and HAL, and supplies the WDM 1.10 names those systems lack. It runs a Plug and Play manager over PCI: a device object for every matching function, resources through the HAL, and start and power requests. It hosts bus drivers, their children and their filters, with removal, restart and shutdown, and it gives a device the class name and class GUID of the INF that installed its driver (`README.md`, "WDM driver host on native NT").
- **The host reports WDM 1.10**, and a hosted driver can be told a lower level for troubleshooting, with `HOSTCTL level` or the `WdmLevel` value (`docs/using/wdmhost-keys.md`).
- **USB devices through WINUSB.** Where WINUSB's NT driver is installed, a hosted driver's INF can match a USB device, and the driver's requests become WINUSB calls. On one controller either WINUSB or a hosted driver runs, never both (`README.md`, "USB drivers through WINUSB"; `docs/using/wdmhost-keys.md`).
- **A `usbd.sys` in the system's folders is used before the host's own** on NT, so a package that installs one is used.
- **Windows 95: `WINWDM.386` loads WDM drivers with its own loader**, with or without the USB supplement's `NTKERN.VXD`. It finds PCI devices through CONFIGMG, gives them resources and interrupts through VPICD, and starts them. It loads the libraries a driver imports, and a hosted driver can open files through the file worker.
- **Structured exceptions in hosted drivers on Windows 95.** A driver compiled with `__try`, `__except` and `__finally` runs with its handlers served by `WINWDM.386`: a private segment, a chain for each thread, the compiler's handler names, and a handler for a fault in WINWDM's own code or in a hosted image. A fault is reported to a handler as a non-continuable `STATUS_ACCESS_VIOLATION` with address zero and no parameters, so a handler cannot resume the faulting instruction. On Windows NT 3.1 to 4.0, the driver host supplies the `_except_handler3` set such an image imports (`docs/design/0007-vmm-structured-exceptions.md`, sections 4 and 4a; `docs/roadmap.md`, task 1.4).
- **A Win32 program reaches a driver hosted on Windows 95** through `\\.\WDMKIT`, in place of `CreateFile` on the driver's link, which Windows 95 does not route to it. The gateway opens a device, sends its controls, lists interfaces and devices, and asks Windows to remove a device (`docs/using/vmm-gateway.md`).
- **A `PORTCLS.SYS` for Windows 95.** It is the driver host's PortCls built as a library that `WINWDM.386` loads for a hosted audio driver, with the names those drivers import.
- **AVStream for selected XP capture minidrivers.** Hosted KS supplies the capture services on Windows NT 3.1 to 4.0. On hosted NT, UVC camera capture uses the RDC USB Windows controller driver, with WINUSB and USBNT absent. The Win32 test client uses raw KS on NT. Windows 95 release images refuse WDMKIT video operations. The optional Windows 2000 WDM supplement binds an adopted driver on the native USB stack. See [AVStream capture drivers](avstream.md).
- **An optional NDIS 5 layer on Windows 95 and Windows NT 3.1 to 4.0.** `WKNDIS.SYS` hosts an NDIS 5 miniport, and a translator presents each adapter it drives to the system as an ordinary network adapter of the system's own NDIS version, so the system's protocols bind to it and the system's own NDIS drivers keep loading beside it. The translators are `WKNDIS95.SYS` on Windows 95 and `WKNDIS3.SYS` and `WKNDIS31.SYS` on NT (`docs/using/ndis.md`).
- **The NDIS layer is an installer component.** Setup offers it on its components page, off by default. `SETUP.EXE /S /NDIS` selects it on the Explorer systems. It cannot be added later: remove the kit and install it again with the box ticked (`docs/using/ndis.md`).
- **A release to copy, not a disk.** The release holds a folder for each system (`NT3` and `DESKTOP`), and its Setup is run from the folder the kit was copied to; there is no installation disk or floppy image. The archive carries a `SHA256SUMS` listing of its files, made when the release is cut; it is not tracked in this repository (`README.md`, "Install"; `docs/roadmap.md`, question 2).
- **Add/Remove Programs on Windows NT 4.0.** After installing with the Program Manager wizard, you can remove WINWDM through Control Panel's Add/Remove Programs or through the WINWDM group. See [Installation](install.md).
- **The package is built from source.** The kernel images and the driver host are built with Microsoft's compiler and the DDKs, and the Win16 and Win32 programs no longer need Open Watcom's run-time library.

## Known limitations

See [Release 1 readings owed](../testing/release-1-readings.md) for the owed readings and [Untested in release 1](../testing/untested-release-1.md) for what remains untested.

### Limits of the code

- **Windows 95 retail is open.** The stop before `Init_Complete` that issue 0001 records is answered on Windows 95 OSR2 by a single reading; Windows 95 retail is still open for it (`docs/issues/0001-osr2-stops-before-init-complete.md`).
- **WDM 1.20 is reported only by the user's choice.** By default the driver host on NT reports WDM 1.10, and Windows 95 reports WDM 1.0 to every driver and supplies the WDM 1.10 names separately. On Windows 95 and NT 3.1 to 4.0, enable approximate WDM and choose **WDM 1.20** in Setup, or use the manual setting `WdmApproximate`. With WDM 1.20 selected, the WDM 1.20 services the system lacks are added and WDM 1.20 is reported; some of those services are approximations that do less than Windows XP does ([install.md](install.md), [maximum-level.md](maximum-level.md)).
- **Windows 98 and Me keep their native WDM levels.** Setup displays WDM 1.20 as unavailable. Windows 98 and 98 Second Edition report WDM 1.00, and Millennium Edition reports 1.05 ([install.md](install.md), [maximum-level.md](maximum-level.md)).
- **On Windows 2000 the WDM 1.20 supplement comes with the option, for the drivers you adopt.** Choosing **WDM 1.20** in Setup places the supplement and its loader stubs; a driver adopted with `HOSTCTL wdm120 adopt` is given the WDM 1.20 services Windows 2000 lacks, some of them approximations, and with the option on it is told WDM 1.20. Every other driver is Windows 2000's own and is told 1.10 ([install.md](install.md), [maximum-level.md](maximum-level.md)).
- **The Windows 95 gateway is limited.** `METHOD_NEITHER` and overlapped controls are refused; `ReadFile` and `WriteFile` do not reach a hosted driver; each buffer is at most 256 KB; at most 8 controls run at once; and a control not completed in 30 seconds is cancelled (`docs/using/vmm-gateway.md`).
- **AVStream camera lifecycle.** On NT 3.51, closing the capture pin can hang. The staged private loader path on Windows 98 and 98 Second Edition accepts kernel buffers only in the standard build. Camera detach can fault on Windows 98 Second Edition and Me, and cancellation from the issuing thread can fail on Me. See [AVStream capture drivers](avstream.md#windows-98-98-second-edition-me-and-2000).
- **The optional WKNDIS layer reports NDIS 5.1 by default.** Select NDIS 5.0 in Setup to cap what it reports and accepts. The optional WKN51 supplement on Windows 98 SE, Me and 2000 keeps the system's 5.0 report. NDIS 5 task offload, its Plug and Play and power OIDs, and WMI are not passed between the hosted miniport and the system; adapters stay at D0 and a miniport's wake-up capabilities are not offered. A stop and start of a device is seen by the system as a removal and a new arrival. The optional supplicant adds WPA and WPA2 support where offered (`docs/using/ndis.md`).
- **Large pings on Windows 95 OSR2.** With a hosted CDC-ECM adapter through `WKNDIS95.SYS`, one or more requests in a burst of 100 pings with 8000-byte payloads can time out before unplugging and reconnecting the adapter.
- **WINUSB and hosted drivers together.** Installing, enabling or starting WINUSB while hosted drivers drive controllers can give a controller to both stacks. WINUSB's settings are honoured only when the host starts before WINUSB (`docs/using/wdmhost-keys.md`).

### Windows 95 behaviour

- **Normal APM suspend on Windows 95 retail and OSR2.** Windows can stall while entering normal system suspend under QEMU with an APM BIOS and emulated VGA, including on a system without WINWDM. See [issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md).

## Release 2

The maintainers placed these beyond the first release (`docs/roadmap.md`, "Decided"). The unfinished release-1 requirement above is not among them; moving it would take a recorded decision of the maintainers.

- **The Windows 3.x driver host.** The experimental host for Windows 3.1 and Windows for Workgroups 3.11 returns with the WIN3 installer. Task 2.3 also covers unchanged WDM 1.0 binaries on Windows 3.0 in 386 enhanced mode and standard Windows 3.11. See the [release 2 roadmap](../roadmap-release-2.md) and the [Windows 3.x host guide](win3x-driver-host.md).
- **The Windows 3.x USB stack** that makes a USB device usable by Windows 3.x and its programs: the class drivers' upper sides, and a Setup that writes the `[WINWDM]` section.
- **WDM 1.20 on Windows 3.x** (`docs/roadmap.md`, task 1.5; question 420). On Windows NT 4.0 and Windows 95 WDM 1.20 is in this release by the user's choice (above); the supplement for Windows 98, 98 Second Edition, Millennium Edition and 2000 is installed by that choice.
- **NDIS on Windows 3.x:** the translator for Windows for Workgroups 3.11, and the full NDIS layer for Windows 3.0 in 386 enhanced mode and plain Windows 3.1 (task 6.3 in `docs/roadmap.md`; tasks 6.6 and 6.8 in `docs/roadmap-release-2.md`).

The NDIS 5.1 level and the WPA and WPA2 supplicant planned with it are not part of this release yet; the roadmap now places the supplicant in release 1 (task 6.9 and task 7.4 in `docs/roadmap.md`; design record 0036), its doors for Windows 95, 98, ME, NT 3.1 to 4.0 and 2000, its programs, its desktop installer component for Windows 95 and NT 4.0 and its port of wpa_supplicant written, with a test miniport for its emulator readings. The supplicant targets WPA and WPA2; a WPA3-only network cannot be joined through a hosted driver, and a network in WPA3 transition mode is joined over WPA2.
