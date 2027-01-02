# Installing RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md, where it was the section "Install". Wording approval is recorded in roadmap question 566.

## Install

This guide covers the RDC WinWDM v1.11.0.0 kit. See the [release notes](release-notes.md).

Unzip the whole `rdc-winwdm-<version>.zip` package and run `SETUP.EXE` at the top. The starter detects the running Windows, starts the matching installer listed below and passes through its switches. Windows 3.x cannot run Setup. On systems beyond those listed, the starter says so and exits.

To take only the installer for your Windows, copy its whole level folder, including subfolders, and run that folder's Setup directly. On NT 4.0, copy all of `nt3-4\` and run `nt3-4\nt4\SETUP.EXE` for Explorer.

To upgrade v1.5 to v1.10, see [Upgrading from v1.5 to v1.10](#upgrading-from-v15-to-v110). To replace v1.2 to v1.4, see [Moving from an earlier kit](#moving-from-an-earlier-kit).

Setup uses the **RDC WinWDM** group in the user's Start menu on Windows 95, 98 and Me and in the All Users Start menu on NT 4.0 and later systems with Explorer. The Program Manager installer uses a Program Manager group. Setup creates no desktop shortcuts and leaves any earlier kit shortcut as it is. See [The package](package.md) for folder contents and [releases](../../releases/) for what each release held.

The steps in order:

1. Run **Setup** and click **Next** on the welcome page.

   ![Welcome page on Windows NT 3.51](../images/usage/setup-nt351-welcome.png)

2. On **Reported levels**, choose the lowest **WDM level** your drivers can work with. For rdc-usb-windows alone, choose WDM 1.00 on Windows 95 or WDM 1.10 on NT 3.1 to 4.0. Where Setup shows **KMDF framework (optional)** (Explorer Setup, and the Program Manager wizard on NT 3.1, 3.50 and 3.51), tick it if your drivers are built on KMDF. On NT 4.0 the KMDF route page follows when the component is selected, and the licence page follows if you choose Microsoft's KMDF 1.9. In the Program Manager wizard, **Allow approximate WDM 1.20 and 6.00** is on **Reported levels**. On Windows 95 and NT 3.1 to 4.0 the **WDM audio** page follows: choose how programs play sound through WDM audio drivers. Click **Install** on the last of these pages when ready.

3. Finish Setup and restart when asked. On Windows 95, restart Windows before opening Info.

   ![Setup complete page on Windows NT 3.51](../images/usage/setup-nt351-finish.png)
   ![Completing Setup page on Windows 95 OSR2](../images/usage/setup-95osr2-finish.png)

4. Open **RDC WinWDM Info**. In Program Manager on Windows NT 3.x or NT 4.0, open the **RDC WinWDM** group and double-click Info. In Explorer, choose **Start**, **Programs**, **RDC WinWDM**, then **RDC WinWDM Info**. On Windows 95 and NT 3.x and 4.0, the **Summary** page shows the active WDM target, or says the kernel driver is unavailable; the **Audio** page holds the sound settings. The drivers that use RDC WinWDM are on **Summary** on Windows 95 and on the **Drivers** tab on NT. On Windows 98, Me and 2000, follow the [Info steps below](#checking-which-drivers-use-rdc-winwdm). <!-- TODO(infoall): retake Summary on Windows 98 First Edition. -->

   ![RDC WinWDM Info on Windows NT 3.51](../images/usage/info-nt351.png)
   ![RDC WinWDM Info on Windows NT 4.0](../images/usage/info-nt40.png)
   ![RDC WinWDM Info on Windows 95 OSR2](../images/usage/info-95osr2.png)

On Windows XP and Server 2003, x86 and x64, the steps are:

1. Unzip the whole package and run `SETUP.EXE` at the top of it. It starts Explorer Setup.
2. On **Reported levels**, choose the WDM level. On x86, choose **WDM 6.00** here to report WDM 6.00 to adopted drivers. Tick **KMDF framework (optional)**, where it is shown, if your drivers are built on KMDF.
3. Setup installs the kit and RDC INF Converter. Finish Setup, then choose **Start**, **Programs**, **RDC WinWDM**, then **RDC WinWDM Info**. Follow the [Info steps below](#checking-which-drivers-use-rdc-winwdm). The same group has **RDC INF Converter**. <!-- TODO(infoall): retake Summary on Windows Server 2003. -->

Unattended: `SETUP.EXE /S` installs the kit. For a program that brings RDC WinWDM with it: [Installing RDC WinWDM from another program](redistributable.md).

| Windows guest | Installer to run | Access after installation |
| --- | --- | --- |
| Windows NT 3.1, 3.50 or 3.51 with Program Manager | `nt3-4\SETUP.EXE` | Open the RDC WinWDM group for Info, RDC INF Converter and Uninstall. |
| Windows NT 4.0 with Program Manager | `nt3-4\SETUP.EXE` (run directly) | Open the RDC WinWDM group for Info and RDC INF Converter. Run Uninstall there or use Control Panel, Add/Remove Programs. |
| Windows NT 4.0 with Explorer | `nt3-4\nt4\SETUP.EXE` | Open the RDC WinWDM Start menu group for RDC WinWDM Info and RDC INF Converter. Use Control Panel, Add/Remove Programs to remove the kit. |
| Windows 95 | `95\SETUP.EXE` | Open the RDC WinWDM Start menu group for RDC WinWDM Info and RDC INF Converter. Use Control Panel, Add/Remove Programs to remove the kit. |
| Windows 98 and Me | `98-me\SETUP.EXE` | Open the RDC WinWDM Start menu group for RDC WinWDM Info and RDC INF Converter. Use Control Panel, Add/Remove Programs to remove the kit. |
| Windows 2000 | `nt-x86\SETUP.EXE` | Open the RDC WinWDM Start menu group for RDC WinWDM Info and RDC INF Converter. Use Control Panel, Add/Remove Programs to remove the kit. |
| Windows XP and Server 2003 (32-bit) | `nt-x86\SETUP.EXE` | Open the RDC WinWDM Start menu group for RDC WinWDM Info and RDC INF Converter. Use Add or Remove Programs to remove the kit. |
| Windows XP x64 and Server 2003 x64 | `nt-x64\SETUP.EXE` | The same Start menu and removal options apply. |

Explorer Setup and the Program Manager wizard show the system's native WDM level and mark the fully supported defaults.

| System | WDM choices |
| --- | --- |
| Windows 95 retail and OSR2 | 1.00 (default); 1.05, 1.10 and 1.20 with the approximate opt-in; 6.00 with its own approximate option |
| NT 3.1, 3.50, 3.51 and 4.0 | 1.00, 1.05, 1.10 (default); 1.20 and 6.00 with the approximate opt-in |
| Windows 98 First Edition and Second Edition | Native 1.00, with optional WDM 1.20 or 6.00 services |
| Windows Me | Native 1.05, with optional WDM 1.20 or 6.00 services |
| Windows 2000 | Native 1.10, with optional WDM 1.20 or 6.00 for adopted drivers |
| Windows XP and Server 2003 (x86 and x64) | Native 1.20 on XP or 1.30 on Server 2003, with optional WDM 6.00 for adopted drivers |

The 98-family WDM supplement adds services system-wide and leaves the system's WDM report in place.

Both installers accept `/S`, `/WDM=version` and, on legacy hosts, `/WDM120`. Use `1.00` (or `1.0`), `1.05`, `1.10`, `1.20` or `6.00` (or `6.0`) where offered. `/WDM120` enables the approximate WDM choices on Windows 95 and NT 3.x/4.0. On NT, use it with `/WDM=6.00` just as with `/WDM=1.20`. On Windows 95, 98 and Me, `/WDM=6.00` can be used on its own. A repeated `/WDM=` or an invalid or unavailable WDM level exits with code 2.

For example, `SETUP.EXE /S /WDM120 /WDM=1.10` selects WDM 1.10 on Windows 95. To choose WDM 6.00 on NT, run `SETUP.EXE /S /WDM120 /WDM=6.00`. On Windows 95, use `SETUP.EXE /S /WDM=6.00`.

### Checking which drivers use RDC WinWDM

On Windows 98 First Edition, 98 Second Edition, Me, 2000, XP and Server 2003, use these tabs in **RDC WinWDM Info**. The XP and Server 2003 steps also apply on x64.

1. Choose **Summary** to see the kit version, Windows version, configured levels, installed components and current WDM driver adoptions. A base installation still opens this page. <!-- TODO(infoall): retake Summary on Windows 98 First Edition (including base only), 98 Second Edition and Server 2003. -->

2. Choose **Drivers** to see WDM 1.20 driver adoptions grouped by vendor file, with the version where available and the binding state.

3. On Windows 2000, XP or Server 2003 (including the x64 editions of XP and Server 2003), open Info as an administrator to adopt or release a driver. On **Drivers**, type the installed driver's service name in **Service name** and choose **Adopt**. To undo an adoption, select the service from the drop-down and choose **Release**. While HOSTCTL runs, the tabs and **Refresh** are unavailable. If the operation is still running after 60 seconds, Info shows a hint. Read the result on **Drivers**. The change applies at the driver's next start. Choose **Refresh** to update the driver report. See [the WDM supplement instructions](#the-approximate-wdm-option-on-windows-2000) for preparing the service. <!-- TODO(infoall): capture the Drivers tab with Adopt and Release from the next kit. -->

4. Choose **KMDF** to see the configured framework, the boot decision and drivers using the kit's own framework. Windows 98 First Edition shows it as 98 Second Edition does. <!-- TODO(infoall): retake KMDF on Windows 98 First Edition, 98 Second Edition and XP. -->

5. Choose **Logs** to see available event logs and the ends of the Setup logs from your temporary folder. Use **Refresh** to collect a new report. While Info is collecting, choose **Cancel** to return to the previous view. <!-- TODO(infoall): retake Logs on Windows 98 Second Edition. -->

### The first window's defaults

On a new installation, **KMDF framework (optional)** starts unticked on every system. Tick it if you have drivers built on KMDF; you can also add it later by running Setup again. On a first interactive installation without switches, on Windows 95 and NT 4.0 the WDM level starts at the fully supported level, and the approximate choices are offered but not chosen. On Windows 98, Me, 2000 and 32-bit XP and Server 2003 it starts at the highest WDM choice the system offers for this run; XP x64 and Server 2003 x64 keep the system's default. Ticking the RDC framework on XP and Server 2003 selects WDM 6.00 for adopted drivers. You can change the level before you continue.

| System | KMDF framework, unticked | WDM level |
| --- | --- | --- |
| Windows 95 retail and OSR2 | RDC framework | 1.00 |
| Windows 98 First Edition, Second Edition and Me | RDC framework on versions 4.10.1998, 4.10.2222 and 4.90.3000, not offered on others | Add WDM 6.00 services (approximate) |
| Windows NT 3.1, 3.50 and 3.51 (Program Manager wizard) | RDC framework where offered | 1.10 |
| Windows NT 4.0 (Explorer) | RDC framework | 1.10 |
| Windows 2000, XP and Server 2003 x86 | RDC framework where offered | 6.00 for adopted drivers |
| Windows XP x64 and Server 2003 x64 | RDC framework where offered | The system's default; 6.00 for adopted drivers when you tick the RDC framework |

On NT 4.0 with a WDMHOST service registration that this kit did not make, the existing service keeps its settings. When a WINWDM folder is already in place, Setup keeps the earlier defaults while checking the existing folder.

`/S` without other switches installs the base kit at the system's default WDM level, without a KMDF framework; add `/KMDF=own` to install the RDC framework. The Program Manager wizard on NT 3.1, 3.50, 3.51 and 4.0 starts at WDM 1.10, with the approximate box unticked. Setup run over an installed kit starts from what is installed: it keeps an installed KMDF framework and adds none, also with `/S`. Switches select the choices they name.

### Selecting the KMDF framework

On supported systems, Explorer Setup installs the RDC framework under `KMDF\<build>` in the installed kit. On x86 Windows 2000, XP and Server 2003, the framework is offered only when its manifest includes an owner for that architecture. Adopted drivers using the RDC framework on these systems also need the WDM 6.00 level for startup capture. On XP x64 and Server 2003 x64, use `nt-x64\SETUP.EXE` with the kit's amd64 payload and restart Windows to select the installed build. On [Windows 98 First Edition, Second Edition and Me](kmdf-98-own-route.md), choosing the framework also selects WDM 6.00 services. On Windows 95 the framework keeps the WDM level you choose; Setup lays the kit's own pair itself and selects it with the `Route` value under `HKLM\System\CurrentControlSet\Control\WkWdf`. It applies from the next start of Windows, and WINWDM's log names the framework it took. Windows 95, 98 and Me run KMDF drivers on the kit's own framework only. If an earlier kit was set to Microsoft's framework files there, Setup changes it to the kit's own, also in a silent run; there `/KMDF=none`, or the component unticked, turns KMDF off and Setup says so. Where the RDC framework is installed, `/KMDF=none` leaves it as it is, unless the same run takes away the WDM 6.00 services it needs on 98 and Me: then KMDF goes too.

Explorer Setup takes `/KMDF=own` for the RDC framework or `/KMDF=none` to skip it. On NT 4.0, `/KMDF=1.9 /ACCEPTMSLICENSE` selects Microsoft's coinstaller and accepts its terms for silent Setup. Use `/KMDF=1.11 /KMDFDIR=folder` to supply a finished 1.11 pair; `/KMDFDIR` goes with that choice alone. On Windows 95, 98 and Me, `/KMDF=1.9`, `/KMDF=1.11` and `/KMDFDIR` are refused, and so is `/ACCEPTMSLICENSE` beside `/KMDF=own` or `/KMDF=none`; alone it has no effect. See [Changing installed components](#changing-installed-components) for removal.

On NT 3.1, 3.50 and 3.51, the Program Manager wizard (`nt3-4\SETUP.EXE`) offers **KMDF framework (optional)** on **Reported levels** and installs the RDC framework from `nt3-4\kmdf\`. It does not install Microsoft's framework files; see [Drivers built on KMDF](wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111) for that route. In a silent or switch-driven run, `/KMDF=OWN` installs the framework, `/KMDF=NONE` leaves it out and `/REMOVE-KMDF` removes it in a maintenance run; give at most one of them. Run directly on NT 4.0, the wizard does not offer the framework: use `nt3-4\nt4\SETUP.EXE` there.

The box is shown unavailable, with the reason under the page text, when:

- WDMHOST refused the framework on this computer's processors at this start (`HOSTCTL kmdf status` shows `Host state: refused processors`; the host's log names the check);
- the kit's folder could not be found;
- the Setup's `nt3-4\kmdf\` folder lacks the framework's files.

The framework installs on any number of processors. On NT 3.1, 3.50 and 3.51 with more than one processor it was tested only by test programs, not on a running system. The kit has to be on a local volume that Setup can open and flush; FAT on NT 3.1 is one.

When another KMDF installation is present, Setup says "Another KMDF installation is present." when it runs the framework's step, keeps the rest of the kit, leaves that installation as it is and ends with code 2. As Explorer Setup does, the wizard warns, and installs, when the kit's drive keeps no file permissions or when users who are not administrators can change the kit's folder. A switch the system does not offer (`/KMDF=OWN` where the box is unavailable, `/REMOVE-KMDF` on a first installation, any of them on NT 4.0) is refused before Setup changes anything.

On Windows 2000, XP and Server 2003, select WDM 6.00 on **Reported levels** or pass `/S /WDM=6.00` to your level Setup. Use `/S /WDM=1.20` for the WDM 1.20 supplement on Windows 2000. Windows keeps its native defaults for other drivers. See [adopting and releasing a driver](#the-approximate-wdm-option-on-windows-2000) for the HOSTCTL steps.

Setup installs and registers WDMHOST on NT 3.1 to 4.0, in Explorer and in Program Manager, with the choices made on its pages. A host registered earlier keeps its settings. Uninstall removes the host that Setup registered, unless drivers are registered in it. The Program Manager wizard also puts the host's files in `WINWDM\HOST`; on the installation media they are in `nt3-4\host\`. See [maximum-level.md](maximum-level.md) for manual configuration.

On Windows 95 and NT 3.x and 4.0, RDC WinWDM Info shows the active diagnostic image target. On the remaining Win32 systems it shows the kit summary, WDM drivers, KMDF and logs. The maximum settings apply to levels reported by the hosting components.

The experimental Windows 3.1 and Windows for Workgroups 3.11 hosts and their `WIN3` installer return in release 3 (maintainers; roadmap question 304 and the release 3 decision in roadmap-release-2.md).

Use an administrator account on NT. The wizard installs into the WINWDM directory under Windows. On Windows 95, restart Windows before opening Info. On the diagnostic image page, **Refresh** issues another live kernel request. The two icon sizes (16 and 32 pixels) and the wizard illustration use the 16-color VGA palette. The removal icon draws a red cross over the application icon.

### Loading a SYS on native NT

On Windows NT 3.x and 4.0, open **RDC WinWDM Info -> Drivers -> Load SYS** and select the original x86 file. On NT 3.1, use the names shown by its FAT file picker. The Info application asks the Service Control Manager to start the driver from its existing path. The same operation is available as `INFO.EXE /load "C:\DRIVERS\EXAMPLE.SYS"`. **Unload SYS** and `/unload` use the same path. Run these commands with driver-management privileges. Each command returns the Windows error code to its caller.

To install a WDM driver, use the **Drivers** tab instead: see [Installing a driver from Info](wdm-driver-host.md#installing-a-driver-from-info).

The registration is demand-start. A driver without an unload entry can require a restart before its registration can be removed. The selected image must be acceptable to that NT loader and its dependencies must be present.

## Changing installed components

Run the same version of your level Setup again. The **Reported levels** page marks the current WDM choice. Tick **KMDF framework (optional)** to add it, or clear its box to remove it. In an unattended maintenance run, use `/REMOVE-KMDF` to remove the framework. To change the installed KMDF route, remove the framework in a separate maintenance run first. Changing KMDF keeps the reported level unless the route requires a specific WDM level or you choose a different one.

On NT 3.1, 3.50 and 3.51, a maintenance run of the Program Manager wizard with the KMDF box ticked also finishes an earlier KMDF change that was interrupted, and retires an earlier framework build that an upgrade kept for the running Windows. If Setup says "Restart Windows, then run Setup again to retire the earlier KMDF build.", do that; the new build is already selected. If it says "WDMHOST is running without a KMDF snapshot. Restart Windows, then retry.", nothing was changed. On NT 3.x, use HOSTCTL to change the levels of an existing WDMHOST service. On Windows 2000, XP and Server 2003, [release each adopted WDM driver](#the-approximate-wdm-option-on-windows-2000) before removing its loader stubs. Choose the native WDM level in Setup to remove the optional WDM services.

## Upgrading from v1.5 to v1.10

1. Run `SETUP.EXE` from the v1.11.0.0 package. Do not remove the earlier kit first.
2. On **Reported levels**, keep the current choices or change them, then finish Setup.
3. Restart Windows when asked.

Setup replaces the kit's own files and keeps the WDM level, the installed KMDF, adopted and hosted drivers and their settings. Microsoft's KMDF files on Windows 95, 98 and Me are the exception: [Setup moves to the kit's own framework](#microsofts-kmdf-files-on-windows-95-98-and-me), which on 98 and Me needs WDM 6.00. rdc-usb-windows need not be installed again. `SETUP.EXE /S` upgrades with the current choices, apart from that exception. On Windows 95 it also turns the WDM sound driver on, unless you turned it off; see [Hosted WinMM](hosted-winmm.md).

If the upgrade stops before the end, run the v1.11.0.0 Setup again. It finishes what is missing.

On Windows NT 4.0, use the installer that installed the earlier kit: `nt3-4\nt4\SETUP.EXE` for Explorer, `nt3-4\SETUP.EXE` for Program Manager. The other one changes nothing and names the one to run.

Do not run `HOSTCTL install` from an unpacked earlier kit afterwards. It puts that kit's driver host back.

To go back to an earlier kit, remove v1.11.0.0 with its uninstaller, restart Windows and install the earlier kit. An earlier Setup refuses to install over v1.11.0.0.

## Moving from an earlier kit

v1.11.0.0 Setup refuses to install over v1.2 to v1.4 before it makes changes, including in silent mode, and exits with code 2. In an interactive run it says:

> Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again.

On XP and Server 2003, a leftover v1.3 NDIS 6.20 child uninstall record (`WdmKitNdis620`) triggers the same refusal and exit code even if the main kit is gone. The v1.3 uninstaller removes the child first and keeps the kit if that fails. If the child is left behind, remove it in **Add or Remove Programs**.

1. Remove the earlier kit with its own uninstaller. Use **Add or Remove Programs**, or its **Uninstall** item in Program Manager on NT 3.x. The v1.3 uninstaller removes its NDIS layers, the supplicant and the WPA and NDIS 6.20 child with the kit.
2. Restart Windows.
3. On Windows XP or Server 2003 x86, if the v1.3 uninstaller said it kept the native KMDF framework, remove the devices that use it and finish removing the framework (the `WkWdf01000` service and its files).
4. Install v1.11.0.0.

If rdc-usb-windows was installed, run its installer again after installing v1.11.0.0. On Windows 95, the v1.3 uninstaller leaves the device records but removes their loader. The devices have no loader until Setup puts it back. On NT 3.1 to 4.0, the v1.3 uninstaller removes the WDMHOST service if the kit registered it, which can also remove the hosted driver keys. It also removes the wave and MIDI registrations. Running the rdc-usb-windows installer again writes its driver keys back. From `nt3-4\host\`, run `HOSTCTL wave install` and `HOSTCTL midi install` again for any of those registrations you used.

If you need network adapters, keep v1.3 or use drivers for your system's own NDIS. On systems with native WDM, Setup can still adopt the pre-v1.2 kit installed in the default WINWDM folder if its uninstall record has no version.

### Exit codes

Explorer Setup and Uninstall return these codes. The Program Manager wizard also returns code 2 when it refuses an earlier kit or a switch, or when another KMDF installation keeps it from installing the framework; when the framework's step fails otherwise, the wizard ends with 1 and the rest of the kit stays installed.

| Code | Meaning |
|------|---------|
| 0 | Completed: the installation, the upgrade, the component change or the removal is done. A restart can still be needed; `WINWDM-SETUP.LOG` (`WWSETUP.LOG` on NT 3.x) says so. A warning Setup showed and went on after (a KMDF warning that the kit's drive keeps no access rights, say) still ends with 0. |
| 1 | Cancelled by the user in the wizard; or, from the Program Manager wizard, the KMDF framework's step failed and the rest of the kit is installed. |
| 2 | Stopped or refused. Either nothing was changed (an invalid switch, an installation of another kit version, a folder already in use) or a chosen component failed while the rest was kept (KMDF not installed while WDM stays, for example); the message says which. An upgrade that ends with 2 is not finished: run Setup again. On Windows 98 and Me, when the message says that the WDM supplement was not replaced or not registered, run Setup again before restarting. Uninstall ends with 2 when it keeps the kit. |
| 3 | Windows 98 and Me only: the WDM 1.20 supplement could not be recovered from an interrupted replacement, or a failed replacement could not be undone. Its files are in `System\WKW120`, or in `System\WKW120.OLD` when that folder is there; Windows may be set to load the VxD's second copy, `WINWDM\WKW120S.VXD` in the Windows folder, which then stays too. Run Setup again, or remove the kit, before restarting. If Setup 1.10 still stops with this code because an earlier upgrade was interrupted, run the Setup of the version you had installed once more, then Setup 1.10. This keeps your settings. |

A silent run shows no message; some parts also write theirs to `WINWDM-SETUP.LOG` in the temporary folder (`WWSETUP.LOG` on NT 3.1, 3.50 and 3.51). On Windows NT 3.x and 4.0, read the exit code by running `SETUP.EXE` directly from the batch file and testing `if errorlevel` after it: there `start /wait` leaves `ERRORLEVEL` as it was. Run directly, `UNINST.EXE` returns 0 at once; to read its code, add `_?=` followed by the kit's folder.

## The approximate WDM 6.00 option

Design records 0083 and 0086 describe this option.

On NT 3.1 to 4.0, enable the approximate WDM option on the
**Reported levels** page, then select WDM
6.00. This level supplies some Windows 7 driver functions. Explorer sets
`WdmApproximate` to 2 in the kit's WDMHOST service and clears a remaining
effective `WdmMaxLevel`. The Program Manager wizard stages the choice for HOSTCTL to apply
when it creates the service. To change an independently registered host's
level, use `HOSTCTL wdm120 600`. See [Maximum reported levels](maximum-level.md).

On Windows 95, 98 and Me, select WDM 6.00 directly on the Reported levels
page. Setup sets `WdmApproximate` to 2 in the `[WINWDM]` section of
`SYSTEM.INI` on Windows 95, and in the kit's registry key on Windows 98
and Me.
On Windows 98 and Me the choice adds the 6.00 services and the version
calls answer Windows 7, while `IoIsWdmVersionAvailable` keeps the
system's answer (see the 98 and Me section below).
On Windows 95, 98, Me and NT 4.0, Setup installs `RDCCNG.SYS` for drivers that import `cng.sys`. They need WDM 6.00. No supported driver is known to need it.

## The approximate WDM 1.20 option on NT

Wording approval for this section and option is recorded in roadmap question 566 (design record 0040, section 5.2).

Enable the approximate option on the **Reported levels** page, then select WDM 1.20. Some services supplied under the option are limited. Explorer writes the opt-in to the new WDMHOST service. The Program Manager wizard stages it with the ceilings for HOSTCTL to apply when creating the service. Use `HOSTCTL wdm120 on` or `HOSTCTL wdm120 off` to change it later.

On Windows 95, 98 and Me, Setup flushes its registry changes and checks the new boot registrations before offering a restart. A registry flush or read-back failure stops Setup. If Setup cannot confirm an own KMDF digest, the setup log names the registry value and reports the API error, registry type and byte count.
KITCHK's "KMDF registration missing" warning refers to the own KMDF registration created by Setup. If KITCHK reports this warning or "WKW120 registration missing", run Setup again. If the warning remains, remove and reinstall the kit. After a removal, KITCHK can report a missing registration until the restart that deletes the remaining files.

## The approximate WDM option on Windows 95

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 3.6).

Enable approximate WDM on the **Reported levels** page to choose WDM 1.05, 1.10 or 1.20. The 6.00 choice has its own approximate opt-in described above.

Ticked, setup writes the line `WdmApproximate=1` into the `[WINWDM]` section of `SYSTEM.INI`, beside `WdmMaxLevel`, and records `WdmApproximate` = 1 in the kit's own settings, the REG_DWORD of `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. Removing the kit takes the `SYSTEM.INI` entry out when that key records it, then removes the key. `WINWDM.386` reads the line when Windows starts; a change takes effect at the next start. You can also edit the line by hand in `SYSTEM.INI` (`HOSTCTL wdm120` and `HOSTCTL maxlevel` do not run on Windows 95).

The option supplies three names that Windows 95 does not have as approximations: `ExSystemTimeToLocalTime` and `ExLocalTimeToSystemTime` take the system time as local time, and `ExIsProcessorFeaturePresent` does not test one processor feature. How it combines with the maximum reported level, and how to take the line out if a start fails, is in [maximum-level.md](maximum-level.md).

## The approximate WDM option on Windows 98 and Me

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 4.7).

Explorer offers two tiers of supplemental WDM services on Windows 98 First Edition, Second Edition and Me.

On these systems the supplement leaves `IoIsWdmVersionAvailable` to Windows at both tiers, so imports and `MmGetSystemRoutineAddress` lookups get the native answer: 1.00 on both editions of Windows 98 and 1.05 on Me. A driver that requires 1.10, 1.20 or 6.00 through that call still refuses to load. Drivers must probe the exports they need. `RtlIsNtDdiVersionAvailable` and `RtlIsServicePackVersionInstalled` answer for the selected tier, so a driver that uses them can choose its Windows 7 path with **Add WDM 6.00 services (approximate)**.

With either tier selected, Setup installs the WDM supplement beside the system's own WDM (design records 0039, 0041 and 0042): `WKW120.VXD`, `WKW120.SYS`, the numbered detector images starting at `WKD00001.SYS`, the `WKDUSBD.SYS` class-library detector, the staged `WKW1209.SYS` devnode probe, `RDCCNG.SYS` and the `WKDCNG00.SYS` to `WKDCNG11.SYS` detectors, all in `SYSTEM\WKW120` under the Windows folder, the VxD loaded at every start from a key of its own, `StaticVxD` of `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WKW120`. It records that it placed them, the REG_DWORD `Wdm120Supplement` = 1, and the choice, `WdmApproximate` = 1 or 2, in the kit's own settings, `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. A supplement already there that the kit did not place (one of these files in the folder, or the VxD's key) is left as found, and the option is not set. One that the kit placed is replaced when its files in `System\WKW120` differ from those of the Setup you run or cannot be compared, or when the kit's record that the supplement has WDM 6.00 (`Wdm600Files` = 1) is not there, or has another value, and you choose WDM 6.00, or Setup cannot write it. Files of others in that folder stay there, in an upgrade and after a removal; one whose name the kit needs gets a number behind its name. Removing the kit takes back the supplement it placed: the VxD's key first, then the files. If a file cannot be deleted, Uninstall keeps the kit and ends with 2; restart Windows and run it again. If the power fails during Setup or Uninstall and Windows then says that it cannot find a device file, press a key, and run Setup again. Setup leaves each devnode on its current loader.

At every start the VxD uses detector images to identify missing names. It supplies its default WDM routines and the `MmHighestUserAddress` data export where absent. If `USBD_CreateConfigurationRequestEx` is absent and the native USB library exports the decorated spelling, it adds the undecorated spelling as an alias for that routine. With `WdmApproximate` set to 1 or 2, it adds the approximations for that tier and can supply a limited USB configuration request builder when both spellings are absent from the resident USB library.

Afterwards the choice is changed with the registry editor: set the REG_DWORD `WdmApproximate` of that key to 1 for the 1.20 services or 2 for the 6.00 services. Delete it or set it to 0 to turn the option off. Other values and types are ignored. A change takes effect at the next start. The export rules and failed-start recovery are described in [maximum-level.md](maximum-level.md).

### Microsoft's KMDF files on Windows 95, 98 and Me

Microsoft's KMDF files are not used on Windows 95, 98 and Me. KMDF drivers run there on the kit's own framework, which Setup installs where it offers **KMDF framework (optional)**. See [The own KMDF route on the Windows 98 family](kmdf-98-own-route.md). `WKWDFX install` and `HOSTCTL kmdf extract` refuse on these systems.

When the earlier kit's KMDF drivers run on Microsoft's files, Setup selects the kit's own framework by itself, also with `/S`, and on 98 and Me raises a lower WDM level to 6.00. To upgrade without installing the kit's own framework, use `/KMDF=none` or clear **KMDF framework (optional)**. To remove the kit's own framework when it is already installed, clear the box or use `/REMOVE-KMDF`. Either way Setup tries to remove the Microsoft files that WKWDFX laid and recorded, and asks for a restart when the own framework is to start. Files that were changed, that WKWDFX did not record, or that Setup cannot remove stay where they are; the framework does not use them. The details are in [design record 0180](../design/0180-microsoft-kmdf-pair-ends-on-9x.md).

An earlier kit's WKWDFX could lay Microsoft's pair in the kit's `WKWDF` folder. It recorded the pair in the kit's settings key above: `KmdfFiles` names the folder and holds the files' digests, `KmdfPending` is present while an install or removal is unfinished, and `KmdfLdrEntryRva`, `KmdfLdrImageSize`, `KmdfLibEntryRva` and `KmdfLibImageSize` describe the files. This kit reads the values only to remove that pair. `WKWDFX remove` takes the pair out by hand, and `WKWDFX verify` checks it.

### Microsoft's KMDF files on Windows NT

For Microsoft's pair on Windows NT, WKWDFX registers the library at `HKLM\System\CurrentControlSet\Services\Wdf01000\ImagePath`. Under `HKLM\System\CurrentControlSet\Control\WkWdf\Microsoft` it records the loader and library's PE32 entry RVAs, unrounded image sizes and 32-byte SHA-256 hashes, along with its ownership and recovery records. WDMHOST uses the service's directory for its loader fallback and checks both Microsoft images against the protected metadata. Setup calls WKWDFX to install and remove this registration. WKWDFX uses the System hive for NT recovery and refuses to proceed while an older NT transaction remains in the Software hive. To repair a complete legacy NT installation, run the current WKWDFX with the original trusted source and the same destination and owner (Setup uses `/OWNER=WdmKit` with its selected `/VERSION` and `/SOURCE`). The repair checks the service registration and existing files against the supplied pair and keeps the pre-existing files and backups as administrator-owned.

## The approximate WDM option on Windows 2000

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 4.7; design record 0039, section 3.2; design record 0050, section 4).

`nt-x86\SETUP.EXE` offers WDM 1.20 and WDM 6.00 as opt-in levels on Windows 2000. Both use the WDM supplement `WKW120.SYS` and its loader stubs `WKW120L.SYS`, `WKW120U.SYS` and `WKW120A.SYS` in `System32\Drivers`. Setup refuses a fresh placement if any of those file names is occupied. It records the placement as REG_DWORD `Wdm120Supplement` = 2 under `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. The selected level is stored as REG_DWORD `WdmApproximate`, with 1 for WDM 1.20 and 2 for WDM 6.00.

Before it places the stubs, Setup puts Windows' own `USBD.SYS` into `System32\Drivers` if that folder has none (a Windows 2000 installed without USB hardware can lack it, and the `WKW120U.SYS` and `WKW120A.SYS` stubs import it). It takes the file from the Driver Cache with `expand.exe`: the cab of the installed service pack (`SP3.CAB`, `SP4.CAB`, and so on) first, then `DRIVER.CAB`. A `USBD.SYS` already there is never replaced, and Uninstall leaves the file, which is Windows' own. If Setup cannot place `USBD.SYS`, it warns and continues. The stubs that import it cannot load until Windows' own copy is in `System32\Drivers`, and HOSTCTL refuses to adopt a driver through `WKW120U.SYS` or `WKW120A.SYS` until it is; the refusal comes before HOSTCTL makes the service's private copy of the stub or writes any value, so nothing is left behind, and HOSTCTL exits with 3 (with 1 and a message when the lookup of the file itself fails). A Setup run over a kit that already has the stubs places it too.

Windows 2000 keeps its own WDM for every driver; only a driver you adopt is loaded through a stub, which binds the names the system lacks to the supplement's. After installing such a driver, adopt it by its service name:

```
HOSTCTL wdm120 adopt SERVICE
```

Use `tools\HOSTCTL.EXE` from the unpacked kit or `HOST\HOSTCTL.EXE` from the installed kit folder. The host copy on the installation media is in `nt3-4\host`. It points the service at `WKW120A.SYS` for KS and USBD imports, `WKW120U.SYS` for USBD imports alone, or `WKW120L.SYS` for a driver without either module, through a copy of that stub made for this service alone (Windows 2000 loads one image file for one service only), named `WK`, the stub's letter and five hexadecimal digits, then `.SYS`, in `System32\Drivers`, keeping the service's own `ImagePath` in its `Parameters` key (`WkW120OriginalImagePath`), the driver's file name beside it (`WkW120Image`), the copy's name (`WkW120StubCopy`) and its identity (`WkW120StubCopyId`: its size and two content hashes); the driver's file stays as it is. A boot-start service, a service already adopted, and a driver with an unsupported module combination are refused. The supported modules are `ntoskrnl.exe`, `hal.dll`, `usbd.sys` and `ks.sys`. The KS stub requires USBD and binds the adopted driver's KS imports as a group (design record 0050, section 4). On Windows 2000, `HOSTCTL wdm120 release SERVICE` restores the original service configuration and deletes the recorded copy if its fingerprint matches. It refuses, changing nothing, if the saved original path is missing or invalid, the saved driver name disagrees with it, or the live `ImagePath` no longer names the recorded copy or a loader stub for an older adoption. HOSTCTL reports a copy that was already gone and a copy it left in place (another file, one with no recorded identity or an identity that cannot be read, an unreadable file, or one that cannot be deleted). Before deleting a retained file by hand, verify that it is the kit's stub copy. When the identity cannot be read, release leaves `WkW120StubCopyId` in the service's `Parameters` key; delete that value by hand before adopting the service again. Stop the service before either operation (`net stop SERVICE`). Adoption and release hold the Service Control Manager's database lock and check that the service is stopped for private-copy changes. For a device driver, keep the device disabled or disconnected throughout the operation because Plug and Play can load the driver independently of the Service Control Manager. If the driver cannot be unloaded or starts again during boot, record its current `Start` value, set `Start` to `4` (or disable its device in Device Manager), and restart Windows before running `HOSTCTL wdm120 release SERVICE`. After a successful release, restore `Start` or re-enable the device. `HOSTCTL wdm120 inuse` lists the services still adopted. To use the stub of a newer kit, release each adopted service, remove the kit and install the newer one, then adopt each service again, so that its copy is made from the new stub.

On Windows XP and Server 2003, Setup stages the architecture-matched
`WKS600L.SYS` and `WKS600U.SYS` templates in the native `System32\Drivers`
directory (design record 0088, section 4.3). HOSTCTL uses L for drivers without
a `USBD.SYS` import and U for drivers with that import. It makes a private
`WKS600L_<service>.SYS` or `WKS600U_<service>.SYS` copy and records its SHA-256
in `WkW120StubCopyId`. Release verifies the recorded copy before restoring the
service and removing the copy. Older registrations using the fixed template
names can also be released.

`HOSTCTL wdm120 on` sets `WdmApproximate` to 1 and `HOSTCTL wdm120 off` removes it. `HOSTCTL wdm120 600` is the only HOSTCTL command that sets it to 2 (maintainers, question 750). Bare `HOSTCTL wdm120 adopt SERVICE` uses the configured level and leaves it unchanged. Setup and HOSTCTL write both the kit's SOFTWARE value and `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\WdmKit\WdmApproximate`. The stub reads SYSTEM first. `HOSTCTL wdm120` shows the configured value. On Windows 2000, restart after changing the level. On XP and Server 2003, the change takes effect the next time the adopted driver loads. Removing the kit first asks `HOSTCTL wdm120 inuse`: while a driver is still adopted, the kit and its stubs are kept, so release each adopted driver first; then, before anything else of the kit, the supplement and the stubs placed by the kit are deleted; one that cannot be deleted keeps the kit, to be removed again after the next start. While the kit is being installed or removed, `HOSTCTL wdm120 adopt` and `release` refuse, and while an adoption or a release is under way, setup leaves the stubs out and removing the kit stops and keeps it: each holds the key `HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy` while it works, one at a time; a second removal started meanwhile stops too. If one of them was cut off (by a power failure, say) and the key stayed, each of them stops with a message naming it; delete the key with the registry editor, then try again.

## Requirements and access after installation, by system

| Windows | What to have first |
|---|---|
| NT 3.1, 3.50, 3.51 with Program Manager | An administrator account. |
| NT 4.0 (Program Manager or Explorer) | An administrator account. The starter `SETUP.EXE` always runs `nt3-4\nt4\SETUP.EXE` here; with Program Manager, run `nt3-4\SETUP.EXE` yourself. |
| 95, 98, Me, 2000 with Explorer | On 2000, an administrator account. On Windows 95, restart Windows after Setup and before opening Info. |
| 98 First Edition, 98 SE, Me and 2000 | Windows supplies WDM. Choose the WDM supplement if your drivers need additional services. |
| XP and Server 2003 (x86 and x64) | An administrator account. On the x64 editions, use a kit that includes `nt-x64\`. |
| Windows 3.x and systems after Server 2003 | Setup supports only the systems listed in the [installer table](#install). |

On Windows 95 and Windows NT 3.1 to 4.0 the WDM drivers of rdc-usb-windows need RDC WinWDM. Install rdc-winwdm first, then rdc-usb-windows.

See the [installer table](#install) for where to find Info and Uninstall.

## Download contents

There is no installation disk. The kit is one download:

| Download | What it holds |
|---|---|
| `rdc-winwdm-<version>.zip` | The top-level starter, five Windows level folders, `tools\`, `sdk\`, the licences, `readme.txt` and `SHA256SUMS`. See [The package](package.md) for the full layout. |

- The source is this repository at the release's tag.
- [Releases](../../releases/) records what each release held.

## Setup options

What each Setup choice does, who needs it and where it is shown. Where two names are given, the first is on the earlier systems. Anything not shown on your system is not offered there. The Default column gives what the Program Manager wizard, a silent `SETUP.EXE /S` without switches and Setup run over an installed kit start from. On a first installation, Explorer Setup's window instead opens with every optional component it offers ticked, except **KMDF framework (optional)**, and the WDM levels given in [The first window's defaults](#the-first-windows-defaults).

| Option (where shown) | What it does | Who needs it | Default | Shown on |
|---|---|---|---|---|
| **Allow approximate WDM 1.20 and 6.00** (the Program Manager wizard, Reported levels page) | Lets the WDM level choices include 1.20 and 6.00 services that are approximations of Windows XP and Windows 7 functions. | Drivers that import Windows XP or Windows 7 kernel functions. | Unticked | NT 3.1, 3.50, 3.51 and NT 4.0 with Program Manager |
| **KMDF framework (optional)** (Reported levels page) | Installs the framework that KMDF drivers run on (see [KMDF](wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111)). | Drivers built on the Kernel-Mode Driver Framework. | Unticked on a new installation, ticked where it is installed ([The first window's defaults](#the-first-windows-defaults)) | NT 3.1, 3.50 and 3.51 (the Program Manager wizard), NT 4.0 (Explorer), 2000, XP and Server 2003 (x86 and x64), 95, 98 First Edition (version 4.10.1998), 98 Second Edition (version 4.10.2222) and Me (version 4.90.3000). Not shown on NT 4.0 with Program Manager. |
| **KMDF framework** page (route) | **RDC framework (KMDF 1.9 and 1.11), recommended** installs the kit's own framework, built from Microsoft's open-source framework code. **Microsoft's framework files (KMDF 1.9)** lays Microsoft's own files from the coinstaller Setup carries, and a page with Microsoft's licence terms follows. | Choose Microsoft's files only if you want Microsoft's framework; on NT 4.0 they need WDM 6.00, which Setup then selects. | RDC framework | NT 4.0. The other systems take the RDC framework without a page; on Windows 95, 98 FE, 98 SE and Me, ticking the component takes it. |
| **Reported levels**, **WDM level** | The WDM level drivers are told. Choose the lowest level your drivers can work with. 98 and Me keep the system's own level, and WDM 1.20 and 6.00 only add services. | Most drivers need no change. | The system's own level, or WDM 1.00 on 95 and 1.10 on NT 3.x/4.0, also on a first interactive Explorer Setup on 95 and NT 4.0. Setup run over an installed kit starts from the installed level. | All systems |
| **Enable approximate WDM** | Switches on the WDM 1.20 and 6.00 choices that are approximations. | Drivers that need Windows XP or Windows 7 kernel functions. | Unticked | **Reported levels** page of Explorer Setup on NT 4.0 (NT 3.x has the box above). On 95, 98 and Me the choices are radio buttons: **Report WDM 1.20 (approximate)** and **Report WDM 6.00 (approximate)** (98 and Me: **Add WDM 1.20 services (approximate)**, **Add WDM 6.00 services (approximate)**). On 2000, XP and Server 2003, choose WDM 6.00 for adopted drivers. |
| **RDC INF Converter** | Installs `INFCONV.EXE` and `INFCONVC.EXE` and a Start menu item (see [RDC INF Converter](inf-converter.md)). Setup takes them from its own folder; when they are not there, it installs the rest and says so. | Anyone installing a newer driver on older Windows. | Always installed | All systems |
| **RDC WinWDM Info** | Shows the active diagnostic image on Windows 95 and NT 3.x and 4.0, and the kit summary, WDM drivers, KMDF and logs on Windows 98, Me, 2000, XP and Server 2003. On NT 3.1 to 4.0 it also installs and uninstalls WDM drivers. | Checking which drivers use RDC WinWDM. | Always installed | All Win32 kit systems |

On Windows 95, 98 and Me, the **RDC WinWDM** group goes in the user's Start menu (`C:\WINDOWS\Start Menu\Programs\RDC WinWDM`). On NT 4.0 and later systems with Explorer, including Windows 2000, it goes in the All Users Start menu. The Program Manager installer uses a Program Manager group.

## Notes by system

| Windows | What to do |
|---|---|
| NT 3.1 to 3.51 | Setup opens `nt3-4\SETUP.EXE`. It stages the WDM choice for HOSTCTL to apply when creating WDMHOST, and installs the RDC KMDF framework where offered. |
| NT 4.0 | Setup opens `nt3-4\nt4\SETUP.EXE` for Explorer. With Program Manager, run `nt3-4\SETUP.EXE` directly. |
| 95, 98 and Me | The starter opens `95\SETUP.EXE` or `98-me\SETUP.EXE`. Restart Windows after Setup. |
| 2000 | Use `nt-x86\SETUP.EXE` for the WDM supplement. |
| XP and Server 2003 (x86 and x64) | The starter opens `nt-x86\SETUP.EXE` or `nt-x64\SETUP.EXE`. |

In Program Manager, run **Uninstall** from the **RDC WinWDM** group. In Explorer, use **Add/Remove Programs** in Control Panel.

On Windows NT 4.0 with the KMDF framework installed, Uninstall can take two runs. If it says "Setup detached the KMDF framework. Restart Windows and run Uninstall again. The kit will be kept until then." and ends with code 2, restart Windows and run Uninstall again; that run removes the kit. In our tests USB and PS/2 keyboard and mouse input worked between the two runs.

On NT 3.1, 3.50 and 3.51, Uninstall removes the KMDF framework first, before the driver, the settings and the kit's files. When the running Windows still uses the framework, Uninstall clears its selection for the next start and says "Restart Windows, then run Setup or Uninstall again to finish removing the KMDF framework." and stops with the kit and its group in place: restart Windows, then run Uninstall again. If the framework cannot be removed for another reason, Uninstall also stops and keeps the kit, so you can run it again. If it says "Run the newer Setup again, then retry.", a newer kit's Setup installed the framework: run that Setup, then Uninstall.
