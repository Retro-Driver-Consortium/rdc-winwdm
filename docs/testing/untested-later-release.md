# WINWDM coverage gaps for a later release

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Questions 574 and 580 place all WINWDM work in release 2. The [reading matrix](release-1-readings.md) tracks remaining readings alongside prior results. The [test plan](test-plan.md#3-the-readings-per-kind) lists the readings by kind.

### Windows 95 (later release)

- **0.10-R.** Finish the retail and OSR2 desktop Setup and Uninstall cleanup checks and the full installed-kit `KITCHK.EXE` diagnostics. [Guest readings](release-1-guest-readings.md#010-r---desktop-setup-and-uninstall).
- **1.3 / 1.3-R.** [Issue 0001](../issues/0001-osr2-stops-before-init-complete.md) still lists the retail pre-`Init_Complete` stop and the no-devnode boot as open. Worker startup and the file-service probe passed on retail and OSR2, but the exact cause of the original stop and a hosted open of a system file remain unread. [File services](vmm-file-services.md).
- **1.4 / 1.4-R.** A physical machine, VMM services beyond the six in section 3, guest SafeSEH metadata, stage 1 loading an image with those handlers, and another VxD's handler running after an interrupt with another selector in FS remain unread. Retail and OSR2.1 fault and narrowed-load readings stand. [Structured exceptions](vmm-seh-load-check.md#12-not-read).
- **1.5-R.** Read the legacy opt-in start and refusal with a driver importing the three approximate names, the Explorer choice and removal, and the Windows 95 last-close delete, attribute set and flush cases. [Windows 95 WDM option](wdm-120-w95-option.md), [file operations](wdm-120-s5.md).
- **1.6-R.** On OSR2 complete the opt-in WDM 1.20 storage write and completion verdict and eight NDIS traffic and registration rows with a 5.1 probe. The retail and OSR2 WDM and NDIS cap rounds passed. [Level-cap readings](release-1-guest-readings.md#16-r---hostctl-level-caps).
- **3.2-R.** Read xHCI post-restart keyboard input on retail and OSR2, explicit retail interrupt delivery and xHCI resource checks. Complete the normal OSR2 CONFIGMG regression after the resident devloader amendment, and on both editions trace the interactive wizard's delayed appy delivery, the full inline CONFIGMG call set with scheduler and DPC progress, and parent restart with removal work queued. Read an OSR2 FTDI write while removed, bytes received before removal and shutdown in the serial fixture. [Guest readings](release-1-guest-readings.md#32-r---windows-95-usb-keyboard-and-removal), [stage 2](vmm-stage-2.md#5-removal-after-the-scheduler-pass).
- **3.2.** Read hosted libraries on retail and the VMM library cases for ordinal imports, forwarders, cycles, depth limits, the folder from `StaticVxD`, stage 1 and VxD callbacks beyond `DbgPrint`. A locked early-boot registry can deny Parameters reads or hide a library in a custom installation folder. [Library readings](vmm-libraries.md), [level settings](../using/maximum-level.md#windows-95).
- **3.2 / 3.3-R.** OSR2 USB storage child enumeration remains open under record 0059 (rdc-usb-function-drivers task 5.3-R). Trace the registration return with the default IDE CD-ROM, then verify the disk devnode, IOS attachment and drive, both data comparisons, pull and replug on the shipping image. The unchanged USBSTOR start on both editions exercised no storage I/O. [Storage reading](vmm-stage-2.md#windows-95-osr2-storage-child-enumeration).
- **3.4 / 3.4-R.** Complete the six record 0029 gateway readings on retail and OSR2 (`gate-retail-r1` to `gate-retail-r6` and `gate-osr2-r1` to `gate-osr2-r6`), including identity, blocking, cancellation and CLEANUP, concurrency, handle reuse and process exit, and USB Tree controls and safe removal. Read the node capability word from record 0034, appy-time removal on both editions after a direct Win32-thread call faulted on retail, and `CFGMGR32.DLL` availability without the USB supplement. Reading 5's held child was read in emulators on both editions ([test record](vmm-gateway.md#7-reading-5s-held-child-on-windows-95-retail-and-osr2)). The rest of the named checks remain owed. [Gateway readings](vmm-gateway.md), [device list fields](device-list-fields.md).
- **3.5-R.** Read the normal APM suspend callbacks, retail hosted APM and bounded pending shutdown, xHCI APM, shutdown and restart to MS-DOS on both editions, and the OSR2 hosted reboot/preremove trace. [Issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md) tracks the normal suspend stall on both editions, also reproduced without WINWDM. [Guest readings](release-1-guest-readings.md#35-r---windows-95-apm-and-shutdown).
- **3.6 / 3.6-R / 5.3-R.** Finish record 0053's binding and exit checks on retail and OSR2 and qualify the OSR2 video operations, including blocked-DIOC unwind on client exit. The QA STREAM.SYS client covered the lifecycle, a frame above 256 KiB and targeted cancellation. WAIT returned at its deadline before the exit close notices. Release video operations stay disabled pending the named enablement checks in question 323. [Gateway test record](gateway-stream-pins.md#coverage-limits).
- **5.1-R.** Read OSR2 audio playback, capture and device removal through the PortCls library. The existing run covered library mapping, import linking and driver start. [PortCls library reading](portcls-library-reading.md).
- **5.4 / 5.4-R.** With live hosted wave and MIDI filters, read WinMM on retail, OSR2 and OSR2.5 with Win16 and Win32 clients. Cover legacy and MEDIA registration, VMM page services, device IDs, capabilities and pin numbering across replug, wave playback and capture, MIDI and SysEx in both directions, burst timestamps, reset, callback timing and context, shared lifetime, safe client exit, SETUPX removal and removal across restart. [WinMM readings](winmm95.md#guest-legs-owed).
- **5.5-R.** Complete the OSR2 XP UVC camera lifecycle and the video enablement checks under question 323, including blocked-DIOC exit rundown. The QA synthetic stream passed its recorded frame and lifecycle checks. Retail is outside the planned AVStream capture matrix. [AVStream reading](gateway-stream-pins.md#windows-95-osr2-synthetic-avstream).
- **6.2-R / 6.3-R / 6.7.** Complete the hosted CDC-ECM readings, including OSR2 `WkNdisAddress` after restart, 8000-byte pings after replug, and traffic and node checks on retail, OSR1, OSR2.1 and OSR2.5 where guests are available. Confirm translator timer cancellation when a firing was not stopped. [Issue 0002](../issues/0002-osr2-8000-byte-ping-loss.md) tracks the unresolved pre-replug 8000-byte ping loss accepted under the earlier scope. [NDIS readings](ndis-final-round-readings.md), [translator checks](ndis-win95.md).
- **6.9-R.** Read WPA and WPA2 association, transition mode and WPA3-only rejection, wrong passphrase, rekey, TKIP MIC failure, gateway and protocol doors, random-service availability, addressing and install/removal on retail and OSR2. Read the USB Wi-Fi and access-point leg where applicable. Retail's lack of a system random service is recorded; the guest refusal path is owed. Read the retail window's system-font fallback as well. [Supplicant record](../design/0036-wpa-supplicant.md).
- **6.10 / 6.10-R.** Complete the OSR2 NDIS 5.1 host reading with the full orderly shutdown trace, native preremove function and subfunction, and once-only function, hub and controller shutdown order. A single fixed-image run reached the shutdown handler. [NDIS readings](ndis-final-round-readings.md#readings-owed-for-610-r).
- **7.4-R.** Check interactive desktop NDIS choices and defaults, adapter addition and removal before kit uninstall on retail and OSR2, and the retail new hardware wizard using `WKNDIS95.INF`, translator start and traffic. Silent NDIS off/on, cleanup and forced-copy rollback passed. [Later-release reading matrix](release-1-readings.md).
- **7.6.** Write the outstanding Windows 95 guest wrappers over the QA rigs, including the NDIS, stage 2 and stand-in readings. [Roadmap task 7.6](../roadmap.md#phase-7---the-first-release-from-this-repository).

- **5.6-R.** Read stream class interrupts and bus-master DMA on Windows 95. Earlier edu stream readings used software transfers.

### Windows 3.x (release 3)

- The driver host on Windows 3.1 and Windows for Workgroups 3.11 is experimental. It was tried in an emulator only, where test drivers and the package's USB controller driver started and the controller driver found a USB device. The emulator readings covered controller enumeration. A driver for a USB device and its integration with Windows 3.x programs remain outside those readings.
- The devices a driver is given are named by lines added to `SYSTEM.INI` by hand; Setup does not write them.
- The standard Windows 3.11 was not tried. Windows 3.0 ended by itself after its drivers had started, and is not part of this release.

The WIN3 installer and experimental host return in release 3 (maintainers), with all Windows 3.x work; release 2 was their earlier placement. Roadmap question 246 and the question 304 follow-up cover the release scope. The [maintainers' release 1 guest readings decision](../roadmap.md#decided) records the placement of the Windows 3.x notification and level readings.

- 2.2-R: The Windows 3.0 exit, including a boot without `WINWDM.386`, the standard Windows 3.11, and `PageUseAlign` after VMM initialization.
- 2.3: Start unchanged WDM 1.0 binaries on each Windows 3.x target. See the [release 2 task](../roadmap-release-2.md#phase-2---windows-30-and-31x-in-386-enhanced-mode).
- 0.10-R: `WIN3` Setup, Info and Uninstall and the `W16CHECK.EXE` install and live checks on Windows 3.0 and 3.1 in 386 enhanced mode and Windows for Workgroups 3.11 (record 0023, section 8.3). This includes Setup's `SYSTEM.INI` edits and the `/cleanup` path.
- 1.4-R: Windows 3.x target device notification.
- 1.6-R: `[WINWDM]` in `SYSTEM.INI` for `WdmMaxLevel` and `NdisMaxLevel`, and the NDIS host's reading of the cap on Windows 3.x.

### Windows NT 3.1 to 4.0 (later release)

- **4.9-R.** Read in the third run of lane C on NT 3.1, 3.50, 3.51 and 4.0 (rows 1 to 6; row 7 on NT 3.50 to 4.0): [wwusb4-usb-readings.md](wwusb4-usb-readings.md). Not read: the standalone `MSI4HLPR.SYS` or `rdcuhlpr.sys` as the first owner of a name, and the collision row on NT 3.1.

- Task 4.10-R still owes the guest readings of the WDMHOST controller inventory, including v2 disk numbers and SCSI addresses, port association, shared ports and removal or restart (design record 0056).

- The class name, class GUID and capability word at the end of each line of the driver host's tree (`HOSTCTL tree`), were not tried on Windows NT 3.1, 3.50, 3.51 or 4.0 (design record 0034; task 4.6; `treeclass-nt40-tree`).
- The NT 3.51 stream class readings used floppy-staged kit files. They cover preservation and loading of an existing `STREAM.SYS` after `HOSTCTL install` and removal with reads outstanding, as do the NT 4.0 readings. A separate NT 4.0 emulator run read changing frames from the simulated camera. The NT 3.51 Program Manager installer path is outside these readings ([stream class final-round readings](stream-class-final-round-readings.md)).
- For task 5.5-R, [NT 4.0 passed its simulated UVC 1.0 checks](avstream-nt-camera.md#nt-40-simulated-camera-passes) in QEMU (`avs-55-nt40-8` and `avs-55-nt40-9`, historical WINUSB bridge). The [single QEMU reading with the real Logitech Brio 100](avstream-nt-camera.md#nt-40-real-camera-pass) (`avs-brio-nt40-6`) passed its checks via `rdcuehci.sys` under WDMHOST. Both configurations used XP `usbvideo.sys`. The [simulated camera](avstream-nt-camera.md#nt-351-pin-close) passed every recorded check on NT 3.51 in `avs-nt351-fix-1` with the earlier shape-matching `IoInitializeIrp` fix. NT 3.51 simulated camera and Brio reruns with allocation tracking are owed. NT 3.1 and 3.5 have no guest reading of the fix. Unplug with a pending read through the hosted Brio path remains owed.
- The hosted synthetic AVStream and process exit with active I/O readings are owed on NT, including 3.1 and 3.50. XP camera capture on NT 3.1 and 3.50 is outside the planned WINWDM readings. The hosted USB stack is the qualification path ([record 0050, sections 3.5 and 7](../design/0050-avstream.md)). Camera capture through the NT WINUSB bridge is not applicable (maintainers: "anyone using WDMHOST or RDC USB Windows will not have WINUSB or USBNT installed").

- **5.6-R.** Read stream class interrupts and bus-master DMA on Windows NT 3.1 through 4.0. Earlier edu stream readings used software transfers.

### WINWDM supplements on Windows 98, Me and 2000

- For task 5.5-R, the [single Windows 2000 RTM QEMU reading](avstream-native-rig.md#twelfth-qemu-readings) (`avs-9x-w2k-12`) passed with the supplement, XP `usbvideo.sys` and simulated UVC 1.0. It covered eight changing frames, the capture lifecycle and withdrawal of the camera interface on removal after the pin closed. Adopted-service unload and mapping rundown remain owed.
- With the same simulated camera, [Windows 98 Second Edition and Me](avstream-native-rig.md#fourteenth-qemu-readings) each captured eight changing frames in single QEMU readings `avs-9x-98se-14` and `avs-9x-me-14`. Camera detach and guest-side interface withdrawal are owed on both. Me still owes issuing-thread cancellation, STOP with a pending read, restart and pending close.
- The [native supplement rig](avstream-native-rig.md#running-the-rig) still owes removal with a pending read and a native KS audio-filter control. Camera power transitions, both idle and active where supported, and a second capture driver with matching hardware or an emulator model if available are also owed under [record 0050, section 7](../design/0050-avstream.md#7-guest-readings-owed-and-limits-question-559).
- Windows 98 Second Edition and 2000 still owe clean refusal when a required import group is missing. Me still owes a check that the supplement adds no KS export for the camera when all required native names are present. The private 98-family path still owes a forced mapping-failure reading to verify a NULL result and restoration of the caller's `MDL_MAPPING_CAN_FAIL` bit. Qualification of the staged devnode loader for routine use, including final mapping and detector rundown, and a Windows 98 First Edition camera reading are owed before claiming camera compatibility there.

### NDIS

- Task 6.10-R's shutdown traces for WINWDM-hosted devnodes on Windows 98 First and Second Edition and Me are owed ([NDIS final round readings](ndis-final-round-readings.md#readings-owed-for-610-r)).
- For release 2 task 6.10-R, a single QEMU reading passed native major-5 registration on Windows 98 First Edition. Its NDIS 5.0 supplement still owes the provider, control, traffic and unplug checks in the [First Edition reading procedure](ndis-host.md#21-windows-98-first-edition-supplement-reading). Sections 12 and 14 of that record cover the Second Edition loader gate and the traffic readings on Second Edition and Me. The full NDIS.VXD table lookup is tracked in release 2 task 6.12.
- [NDIS final-round readings](ndis-final-round-readings.md) records the NDIS host, translators and hosted CDC-ECM traffic on Windows 95 OSR2 and Windows NT 3.1, 3.51 and 4.0 (tasks 6.2-R, 6.3-R, 6.4-R and 6.7). See the Windows 95 list above for the Windows 95 gaps. Windows NT 3.50 readings are still owed in the [later-release reading matrix](release-1-readings.md).

### Installer maintenance

Task 7.7-R owes guest readings of same-version maintenance on Windows 95,
NT 4.0 and NT 3.x, including level preservation and the adapter-removal guard.
It also owes the DESKTOP supplement maintenance and supplicant protocol guard
where offered. Windows 98 Second Edition, Me and 2000 owe a fresh native
component install, a maintenance add and remove cycle, and adoption of the
kit built from f278b91d with its components, levels and saved values kept.
Each sequence checks that Setup leaves native WDM in place and writes
neither WdmMaxLevel nor NdisMaxLevel. The Windows 98 First Edition sequences
are held until the NDIS 5.0 gate opens (task 6.10-R).
