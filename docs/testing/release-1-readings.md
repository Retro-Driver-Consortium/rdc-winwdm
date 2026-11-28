# Release 1 readings owed

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This list covers the readings moved into release 1 by the [maintainers' decision](../roadmap.md#decided) and the final-round readings still owed for the same tasks. The [roadmap](../roadmap.md) gives the final-round leg names. [Untested in release 1](untested-release-1.md) records other outstanding readings and gaps in coverage. The [test plan](test-plan.md#3-the-readings-per-kind) lists the readings by kind.

| Item | Systems | What it checks | Status |
|---|---|---|---|
| 0.9-R | Windows 95 retail and OSR2, Windows NT 3.1, 3.50, 3.51 and 4.0 | Compare each output name in `names-check.md` with the guest's system file list and record each collision and whether the stand-in is intentional. | owed |
| 0.10-R | Windows NT 3.1 and 3.51 | Run `NT3` Setup, Info and Uninstall (`ww-next6-j4-nt31-351`). Check startup, the installed target reported by Info and removal. | owed |
| 0.10-R | Windows 95 | Run `INFO.EXE` and check that it reports the installed target (`ww-next6-j5-w95`). | owed |
| 0.10-R | Windows NT 3.50 and 4.0 | Run `NT3` Setup and Uninstall and NT 4.0 Info. Check startup, the installed files and settings, and cleanup. Run `NTSVC.EXE` on NT 4.0 and check that it registers and removes the service. | owed |
| 0.10-R | Windows 95 retail and OSR2 | Run desktop Setup and Uninstall and check the installed files and settings and their cleanup. | owed |
| 0.10-R | Windows 95 retail and OSR2, Windows NT 3.1, 3.50 and 4.0, Windows 98 first edition as a reference | Run `KITCHK.EXE` after installation as in `src/qa/RESULTS.md` and check the reported target and applicable diagnostics. | owed |
| 0.10-R | Windows NT 4.0 | Run `HOSTCTL tree` under `WDMHOST.SYS` and play a sample through `WAVETEST play` and `WDMWAVE.DLL`. | owed |
| 1.3-R | Windows 95 retail | Check whether VWIN32 exposes `_VWIN32_CreateRing0Thread` and the file worker starts. Check that a hosted driver image loads after `Kernel32_Initialized` and compare the byte count in the log with the image size as in record 0008, section 5. | owed |
| 1.3-R | Windows 95 retail and OSR2 | Use a hosted file-service test driver that imports all five names in record 0008, section 5. Create a test file under the Windows folder, write and read back a known pattern, query its size, close it, and open the driver's own device by name. | owed |
| 1.4-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Run MSVC-built `WKBUS.SYS` for target-device notifications and the bus test. Check custom events and the query, veto, cancellation and completion of removal (record 0028, section 9). | owed |
| 1.4-R | Windows NT 3.50, 3.51 and 4.0 | Run MSVC-built `WKW110.SYS` and check the WDM 1.10 surface and reported level (record 0028, section 9). | owed |
| 1.4-R | Windows 95 retail and OSR2 | Use a hosted notification test driver to register on a target PDO and check synchronous custom events, query remove, veto and cancellation, and removal completion against record 0005, section 3.7. | owed |
| 1.4-R | Windows 95 retail | Use `WKSEHV.SYS`, `WKSEHU.SYS` and `WKLIBT.SYS` with `WINWDM.386` to repeat the handled and unhandled fault and narrowed load-check readings of `vmm-seh-load-check.md`, sections 10 and 11. | owed |
| 1.6-R | Windows NT 3.50, 3.51 and 4.0 | Repeat the override reading with the MSVC-built host and level test images (record 0028, section 9). | owed |
| 1.6-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Use `WKLVLA.SYS`, `WKLVLB.SYS` and `WKLVLIB.SYS` to check that a stopped start leaves `LevelsPending`, the next start ignores the override and clears the mark, and `IgnoreLevels=1` bypasses the override. | owed |
| 1.6-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Use `HOSTCTL maxlevel` and the level test images to check that the service-key `WdmMaxLevel` lowers the reported WDM level, invalid or above-level values are ignored, and clearing the cap restores the default. | owed |
| 1.6-R | Windows 95 retail and OSR2 | Set `WdmMaxLevel` in `[WINWDM]` of `SYSTEM.INI` and use a hosted WDM level probe to check the default and any lower supported level, and confirm invalid or above-level values are ignored. | owed |
| 1.6-R | Windows 95 retail and OSR2, Windows NT 3.1, 3.50, 3.51 and 4.0 | With `WKNDIS.SYS` and `WKWLTEST.SYS`, check `NdisGetVersion` and 5.1 registration with the default and with `NdisMaxLevel` set to 5.0, then clear the cap and check that the default returns. Set it through `[WINWDM]` on Windows 95 and `HOSTCTL maxlevel` on NT. | owed |
| 3.2-R | Windows 95 OSR2 | Run `rdcuxhci.sys` under the larger stage-2 `WINWDM.386` and check root-hub and device enumeration (`ww7-osr2-xhci-stage2`). | owed |
| 3.2-R | Windows 95 retail and OSR2 | Start `rdcuxhci.sys` under `WINWDM.386`, check resources, interrupts and USB enumeration, use a USB keyboard through its class driver, then check device removal, stop and restart, and clean shutdown. | owed |
| 3.3-R | Windows 95 retail and OSR2 | Load an unchanged WDM 1.0 driver from outside the project under `WINWDM.386`. Record the image and device, import resolution, `DriverEntry`, `AddDevice`, `IRP_MN_START_DEVICE` and a device operation. | owed |
| 3.5-R | Windows 95 OSR2 | Run `rdcuxhci.sys` and a USB device on QEMU with an APM BIOS. Stand by and resume, logging CONFIGMG calls, context, order and stacks told. Shut down and restart to MS-DOS, checking that every stack is told, the shutdown pass ends and the clock advances. | owed |
| 3.5-R | Windows 95 retail and OSR2 | Use `WINWDM.386` with `rdcuxhci.sys`, a USB device and an APM BIOS. Record CONFIGMG calls, context, stack order and recovery for a vetoed sleep, suspend and resume, and critical suspend, including any missing notification. Repeat standby, resume, shutdown and restart to MS-DOS on retail. | owed |
| 3.5-R | Windows 95 retail and OSR2 | Use a hosted test driver that leaves a shutdown request pending. Check that the shutdown pass is bounded, the interrupt gate and containment complete, and the clock advances. | owed |
| 4.1-R | Windows NT 3.50 and 3.51 | Run the imported-tree audio readings with `ICHAUD.SYS` and `ES1370MP.SYS` under the driver host. Check WinMM playback and capture through `WDMWAVE.DLL` as in `nt-imported-readings.md`. | owed |
| 4.3-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Load an unchanged WDM 1.0 driver from outside the project under `WDMHOST.SYS`. Record the image and device, import resolution, `DriverEntry`, `AddDevice`, `IRP_MN_START_DEVICE` and a device operation. | owed |
| 4.4-R | Windows NT 4.0 | Run the four boots of record 0026 with `winusbnt.sys`, `rdcuxhci.sys` and an EHCI controller. Check that each controller is driven by one stack, and read a mouse through each stack in the split case (`ww-next8-nt40-winusb-beside`). | owed |
| 4.4-R | Windows NT 3.1, 3.50 and 3.51 | Repeat record 0026's four boots with `winusbnt.sys`, `rdcuxhci.sys` and an EHCI controller. Check the host log and controller ownership in each boot and read a mouse through each stack in the split case. | owed |
| 4.6-R | Windows NT 3.1 and 4.0 | Start `rdcuehci.sys` under `WDMHOST.SYS` and check controller start and device enumeration. | owed |
| 4.6-R | Windows NT 3.1, 3.50 and 4.0 | Start `rdcucm.sys` as a bridge's upper filter and check that it attaches to the bridge and starts. | owed |
| 4.6-R | Windows NT 3.1, 3.50 and 3.51 | Start the rebuilt host files and check that the host loads and its tree can be read. | owed |
| 4.6-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Read `SharedUserData->NtMajorVersion` from a hosted driver and compare it with the guest's major version. | owed |
| 4.6-R | Windows NT 4.0 | Read the hosted device's class name and class GUID and compare them with its INF (`ww-next8-nt40-class`). | owed |
| 4.6-R | Windows NT 4.0 | Run a hosted `usbd.sys` importer with no file and check the host table supplies `USBD_CalculateUsbBandwidth` and `USBD_Debug_LogEntry` (`s1-nt40-usbd-table`). | owed |
| 4.6-R | Windows NT 4.0 | Boot without the hosted USB boot disk and with `BootDiskWaitMs` set to 25,000 ms. Check for `host: USB boot disk timeout`. | owed |
| 4.6-R | Windows NT 3.1, 3.50 and 4.0 | Start `rdcuhdu.sys` with its HID class module on a keyboard or mouse behind a hosted `rdcuxhci.sys` controller. Check enumeration, live input through the class driver and device removal. | owed |
| 4.6-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Use a hosted test image importing `usbd.sys` to check that a supplied `usbd.sys` file is used before the driver's host table, and check the diagnostic for a missing dependency as in record 0024. | owed |
| 4.7-R | Windows NT 4.0 | Use `rdcucm.sys` and the USB4 host interface model to publish, start, read and withdraw an xHCI function behind a tunnel. Check a hosted driver's configuration read on a newly numbered bus behind a bridge found by the walk. | owed |
| 4.7-R | Windows NT 3.1, 3.50 and 3.51 | Run `rdcucm.sys` with a USB4 host interface model under the driver host. Check an xHCI function behind a tunnel is published, started, read and withdrawn, and a hosted driver's PCI configuration reads on a newly numbered bus succeed. Use one processor for the configuration path without HAL support and a memory BAR below 4 GB within the firmware bridge window. | owed |
| 4.7-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Check the driver host log shows the PCI bridge walk completes before any discovered stack starts, as in record 0037. | owed |
| 7.4-R | Windows NT 4.0 | Copy the desktop installer to a floppy and check silent Setup, the listing and silent removal (`ww-next9-j1-nt4-desktop-copy`). | owed |
| 7.4-R | Windows NT 4.0 and Windows 95 | Run desktop Setup with and without NDIS through the components page and `/S /NDIS`. Check the default and file placement, force an NDIS-copy failure, then remove the adapter and uninstall both components (record 0031, section 5). | owed |
| 7.4-R | Windows NT 3.1, 3.50, 3.51 and 4.0 | Check the full MAC option on NT 3.1 and both listed choices on NT 3.50 to 4.0. Select the option for the running system (record 0031, section 3.5). Remove the adapter in Network Setup before kit uninstall. | owed |
| 7.4-R | Windows NT 3.50 | Add the adapter from the kit's `OEMSETUP.INF`. Check that `WKNDIS3.SYS` starts, services and bindings are present, and traffic passes. | owed |
| 7.4-R | Windows NT 3.1, 3.50 and 3.51 | Use the `NT3` wizard with NDIS off and on. Check the default, the installed files and a forced copy failure, then remove the adapter and uninstall the kit. | owed |
| 7.4-R | Windows 95 retail | Add `WKNDIS95.SYS` using the new hardware wizard and the kit's `WKNDIS95.INF`. Check that it starts and passes traffic. | owed |
| 7.4-R | Windows 2000 RTM | Run the desktop NDIS component with `/NDIS51=SERVICE`. Check the loader stubs are placed, the named test miniport is adopted, and uninstall releases it. | owed |

[NDIS final-round readings](ndis-final-round-readings.md) records translator start and traffic under tasks 6.2-R, 6.3-R, 6.4-R and 6.7 on Windows NT 3.1, 3.51 and 4.0 and Windows 95 OSR2. On OSR2 one fragmented ping was lost. The installer rows above cover the remaining task 7.4-R checks.
