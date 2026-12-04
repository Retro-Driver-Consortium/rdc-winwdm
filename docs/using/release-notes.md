# Release notes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Notes for rdc-winwdm 1.2, released 2026-12-04, the first WINWDM kit. Wording approval for the earlier text is recorded in roadmap question 566.

## Release scope

RDC USB release 1 ships rdc-usb-core, rdc-usb-windows and rdc-usb-function-drivers for Windows 98 Second Edition and later supported systems, including Windows Me, Windows 2000, Windows XP, 32-bit Windows Server 2003, the 32-bit editions of Windows Vista, 7, 8, 8.1 and 10, and every x64 target the kit supports, including Windows XP x64 and Windows Server 2003 x64. The optional WINWDM NDIS supplement and WPA supplicant for Windows 98 First Edition are in scope for release 1 (maintainers, note to roadmap question 580). The rest of WINWDM, native WDM USB support and USB disk boot for Windows 98 First Edition, and support for Windows 95 retail and OSR2 and Windows NT 3.1, 3.50, 3.51 and 4.0 belong to release 2. The Windows 98 Second Edition and Me USB-boot handoff belongs to release 2.

The later-release WINWDM kit covers the following systems and components.

- Windows 95 retail and OSR2, through the loader in WINWDM.386.
- Windows NT 3.1, 3.50, 3.51 and 4.0, through WDMHOST.
- Windows 98 Second Edition, Me and 2000, through optional WINWDM components where available. The Windows 2000 WDM 1.20 supplement applies to adopted drivers.
- Windows 3.x, through the experimental host and WIN3 installer planned for release 3.

On Windows 98 First Edition, DESKTOP Setup offers NDIS 5.0 through `WKN50F.SYS`, which also supplies NDIS 5.1 names and keeps native registration at 5.0. The optional WPA supplicant requires the NDIS component. See [NDIS](ndis.md).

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
- **The NDIS layer is an installer component.** Setup offers it on its components page, off by default. `SETUP.EXE /S /NDIS` selects it on the Explorer systems. To add it to an installed DESKTOP kit, use Setup's [component maintenance](install.md#changing-installed-components).
- **A zip to unpack, not a disk.** `rdc-winwdm-1.2.zip` holds the programs: unpack it whole and run `SETUP.EXE` at the top, which starts the installer for the system it runs on (`NT3` for Windows NT 3.1 to 3.51, `DESKTOP` for Windows 95, 98, Me, NT 4.0 and 2000) and says so when the system is not one of them. There is no installation disk or floppy image. The zip carries a `SHA256SUMS` listing of its files, and the same files are tracked in `releases/rdc-winwdm-1.2/`; the source is this repository at the release tag (`README.md`, "Installation"; `docs/using/install.md`).
- **Add/Remove Programs on Windows NT 4.0.** After installing with the Program Manager wizard, you can remove WINWDM through Control Panel's Add/Remove Programs or through the WINWDM group. See [Installation](install.md).
- **The package is built from source.** The kernel images and the driver host are built with Microsoft's compiler and the DDKs, and the Win16 and Win32 programs no longer need Open Watcom's run-time library.

## Known limitations of the later-release kit

See the [later-release reading matrix](../testing/release-1-readings.md) and [later-release coverage gaps](../testing/untested-later-release.md).

### Limits of the code

- **Windows 95 retail is open.** The stop before `Init_Complete` that issue 0001 records is answered on Windows 95 OSR2 by a single reading; Windows 95 retail is still open for it (`docs/issues/0001-osr2-stops-before-init-complete.md`).
- **WDM 1.20 is reported only by the user's choice.** By default the driver host on NT reports WDM 1.10, and Windows 95 reports WDM 1.0 to every driver and supplies the WDM 1.10 names separately. On Windows 95 and NT 3.1 to 4.0, enable approximate WDM and choose **WDM 1.20** in Setup, or use the manual setting `WdmApproximate`. With WDM 1.20 selected, the WDM 1.20 services the system lacks are added and WDM 1.20 is reported; some of those services are approximations that do less than Windows XP does ([install.md](install.md), [maximum-level.md](maximum-level.md)).
- **Some drivers need the approximate WDM option to load** (draft for the maintainers, design record 0063, section 8.1, from step 3). On Windows 95 and NT 3.1 to 4.0, safe partial WDM services in the two import surfaces are available with the option on. On Windows 95 set `WdmApproximate=1` in `[WINWDM]` in `SYSTEM.INI`. On NT run `HOSTCTL wdm120 on` or set the REG_DWORD `WdmApproximate` to 1 under `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST`. Then restart. On Windows 95, `IoReportResourceUsage` and `IoReportResourceForDetection` are exact (design record 0064): they report a real conflict against the claims of other drivers and the resources CONFIGMG has allocated, so `parport.sys`, `rocket.sys` and `eqn.sys` load with or without the option ([maximum-level.md](maximum-level.md), [wdmhost-keys.md](wdmhost-keys.md)).
- **Windows 98 and Me keep their native WDM levels.** Setup displays WDM 1.20 as unavailable. Windows 98 and 98 Second Edition report WDM 1.00, and Millennium Edition reports 1.05 ([install.md](install.md), [maximum-level.md](maximum-level.md)).
- **On Windows 2000 the WDM 1.20 supplement comes with the option, for the drivers you adopt.** Choosing **WDM 1.20** in Setup places the supplement and its loader stubs; a driver adopted with `HOSTCTL wdm120 adopt` is given the WDM 1.20 services Windows 2000 lacks, some of them approximations, and with the option on it is told WDM 1.20. Every other driver is Windows 2000's own and is told 1.10 ([install.md](install.md), [maximum-level.md](maximum-level.md)).
- **The Windows 95 gateway is limited.** `METHOD_NEITHER` and overlapped controls are refused; `ReadFile` and `WriteFile` do not reach a hosted driver; each buffer is at most 256 KB; at most 8 controls run at once; and a control not completed in 30 seconds is cancelled (`docs/using/vmm-gateway.md`).
- **AVStream camera lifecycle.** On NT 3.51, closing the capture pin can hang. The staged private loader path on Windows 98 and 98 Second Edition accepts kernel buffers only in the standard build. Camera detach can fault on Windows 98 Second Edition and Me, and cancellation from the issuing thread can fail on Me. See [AVStream capture drivers](avstream.md#windows-98-98-second-edition-me-and-2000).
- **The optional WKNDIS layer reports NDIS 5.1 by default.** Select NDIS 5.0 in Setup to cap what it reports and accepts. Setup offers NDIS 5.1 with the optional WKN51 supplement on Windows 98 SE, Me and 2000. The system keeps its native 5.0 report, and the selected report applies to adopted drivers. On 98 SE and Me, set the report with HOSTCTL after adoption. NDIS 5 task offload, its Plug and Play and power OIDs, and WMI are not passed between the hosted miniport and the system; adapters stay at D0 and a miniport's wake-up capabilities are not offered. A stop and start of a device is seen by the system as a removal and a new arrival. The optional supplicant adds WPA and WPA2 support where offered (`docs/using/ndis.md`).
- **Large pings on Windows 95 OSR2.** With a hosted CDC-ECM adapter through `WKNDIS95.SYS`, one or more requests in a burst of 100 pings with 8000-byte payloads can time out before unplugging and reconnecting the adapter.
- **WINUSB and hosted drivers together.** Installing, enabling or starting WINUSB while hosted drivers drive controllers can give a controller to both stacks. WINUSB's settings are honoured only when the host starts before WINUSB (`docs/using/wdmhost-keys.md`).

### Windows 95 behaviour

- **Normal APM suspend on Windows 95 retail and OSR2.** Windows can stall while entering normal system suspend under QEMU with an APM BIOS and emulated VGA, including on a system without WINWDM. See [issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md).

## Release 2

The release 2 plan includes WINWDM work after 1.2. The Windows 3.x items below are release 3 (maintainers; `docs/roadmap-release-2.md`). See the [release decisions](../roadmap.md#decided).

- **The Windows 3.x driver host.** The experimental host for Windows 3.1 and Windows for Workgroups 3.11 returns with the WIN3 installer. Task 2.3 also covers unchanged WDM 1.0 binaries on Windows 3.0 in 386 enhanced mode and standard Windows 3.11. These tasks are planned for release 3 (maintainers); see the [later-release roadmap](../roadmap-release-2.md) and the [Windows 3.x host guide](win3x-driver-host.md).
- **The Windows 3.x USB stack** that makes a USB device usable by Windows 3.x and its programs: the class drivers' upper sides, and a Setup that writes the `[WINWDM]` section.
- **WDM 1.20 on Windows 3.x** (`docs/roadmap.md`, task 1.5; question 420). WDM 1.20 on Windows 95 and NT, and the optional supplement for Windows 98, Windows 98 Second Edition, Me and 2000, also move with WINWDM.
- **NDIS on Windows 3.x:** the translator for Windows for Workgroups 3.11, and the full NDIS layer for Windows 3.0 in 386 enhanced mode and plain Windows 3.1 (task 6.3 in `docs/roadmap.md`; tasks 6.6 and 6.8 in `docs/roadmap-release-2.md`).

The other systems get NDIS 5.1 and the WPA and WPA2 supplicant with the later WINWDM kit (tasks 6.9, 6.10 and 7.4). The supplicant targets WPA and WPA2. A WPA3-only network cannot be joined through a hosted driver. A network in WPA3 transition mode is joined over WPA2.
