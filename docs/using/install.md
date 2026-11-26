# Installing WINWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md, where it was the section "Install". The wording is unchanged; it is a draft for the maintainers.

## Install

There is no installation disk. The kit comes from a release archive or from a build, never from the source tree. Copy the folder for the Windows guest, with everything in it, from the release archive's `bin/` (or from the `bin/` that a build stages, "Build on Linux") to the guest by any means, and run its installer there. The first column of the table names the folder. What each release held is recorded in [releases](../../releases/).

| Windows guest | Installer to run | Access after installation |
| --- | --- | --- |
| Windows 3.0 or 3.1x in 386 enhanced mode (`WIN3`) | `WIN3\SETUP.EXE` | Open the WINWDM group in Program Manager for Info and Uninstall. |
| Windows NT 3.1, 3.50 or 3.51 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the WINWDM group for Info and Uninstall. |
| Windows 95, 98 FE or NT 4.0 with Explorer (`DESKTOP`) | `DESKTOP\SETUP.EXE` | Open WINWDM Info on the desktop. Remove the kit through Control Panel, Add/Remove Programs. |

Choose **1.00, 1.05, 1.10, 1.20, 1.30 or 6.0** on the WDM version page. Setup installs one target-specific kernel image under the standard driver filename. Version 6.0 is the default. On Explorer guests, `SETUP.EXE /S /WDM=1.05` selects the same image without opening the wizard. To switch targets, remove the installed kit, then run Setup again. WINWDM Info queries the active kernel to display the selection.

On Windows 95 and Windows NT 3.1 to 4.0, `NT3\SETUP.EXE` and `DESKTOP\SETUP.EXE` also offer the NDIS layer, which runs NDIS 5 network drivers beside the system's own NDIS. It is not selected by default; `SETUP.EXE /S /NDIS` selects it on Explorer guests. After installing it, add each network adapter in the system's network settings from the kit's `NDIS` folder, as [docs/using/ndis.md](ndis.md) describes.

On Windows NT, `DESKTOP\SETUP.EXE` also installs the WDM driver host, so that a package that needs the `WDMHOST` service (as rdc-usb-windows does) can install over the kit: it copies `WDMHOST.SYS` into `System32\Drivers` and registers the `WDMHOST` service. A `WDMHOST` service that is already there is left as it was found; a service the kit made is removed with the kit.

The 1.x images use two devices with 64-byte extensions for the startup diagnostic and size probe IRPs to the attached stack. The 6.0 image exercises seven devices, a 5,000-byte extension and at least 12 IRP locations. The enhanced-mode 1.x builds reserve four data pages at startup. The 6.0 build reserves sixteen. All can grow the resident pool when the interrupt level permits. Each label identifies the chosen WINWDM target. Availability of individual DDIs and external driver support still depend on the implemented services.

Use an administrator account on NT. The wizard installs into the WINWDM directory under Windows. On Windows 3.x and 9x, restart Windows before opening Info. The **Refresh** button issues another live kernel request. The two icon sizes (16 and 32 pixels) and the wizard illustration use the 16-color VGA palette. The removal icon draws a red cross over the application icon.

### Loading a SYS on native NT

Open **WINWDM Info -> Drivers -> Load SYS** and select the original x86 file. On NT 3.1, use the names shown by its FAT file picker. The Info application asks the Service Control Manager to start the driver from its existing path. The same operation is available as `INFO.EXE /load "C:\DRIVERS\EXAMPLE.SYS"`. **Unload SYS** and `/unload` use the same path. Run these commands with driver-management privileges. Each command returns the Windows error code to its caller.

The registration is demand-start. A driver without an unload entry can require a restart before its registration can be removed. The selected image must be acceptable to that NT loader and its dependencies must be present.
