# Installing WINWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md, where it was the section "Install". Wording approval is recorded in roadmap question 566.

## Install

This guide covers the release 2 WINWDM kit. See the [RDC USB release scope](release-notes.md#release-scope).

There is no installation disk. The kit is the release zip, `rdc-winwdm-1.2.zip` (the same files are tracked in [releases/rdc-winwdm-1.2/](../../releases/rdc-winwdm-1.2/)); the source is the repository at the release's tag. Unzip the whole package, keeping its folders together, then run `SETUP.EXE` at the top of it. That parent Setup reads the system and starts the installer in the folder beside it: `NT3\SETUP.EXE` on Windows NT 3.1, 3.50 and 3.51, `DESKTOP\SETUP.EXE` on Windows 95, 98, Me, NT 4.0 and 2000. It runs the installer from the package's own folder, whatever the current folder, and passes its command line through, so `SETUP.EXE /S /NDIS` means the same as running the folder's installer with those switches. Where the system is one the kit does not install on (Windows 3.x, which cannot run it, and the systems after Windows 2000), it shows a message and does nothing. Running the folder's own installer directly still works. The table names each folder. What each release held is recorded in [releases](../../releases/).

| Windows guest | Installer to run | Access after installation |
| --- | --- | --- |
| Windows NT 3.1, 3.50 or 3.51 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the WINWDM group for Info and Uninstall. |
| Windows NT 4.0 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the WINWDM group for Info. To remove the kit, run Uninstall from the group or select WINWDM in Control Panel's Add/Remove Programs. |
| Windows 95 (later release), 98, Me, NT 4.0 or 2000 with Explorer (`DESKTOP`) | `DESKTOP\SETUP.EXE` | On 95 and NT 4.0, open WINWDM Info on the desktop. To remove the kit, use Control Panel, Add/Remove Programs. |

DESKTOP and NT3 Setup show the system's native levels and mark the fully supported defaults.

| System | WDM choices | NDIS choices |
| --- | --- | --- |
| Windows 95 retail and OSR2 (later release) | 1.00 (default); 1.05, 1.10 and 1.20 with the approximate opt-in | Optional layer: 5.0 or 5.1 (default) |
| NT 3.1, 3.50, 3.51 and 4.0 | 1.00, 1.05, 1.10 (default); 1.20 with the approximate opt-in | Optional layer: 5.0 or 5.1 (default) |
| Windows 98 First Edition | Native 1.00 (default); approximate 1.20 (First Edition reports 1.20; Second Edition and Me keep 1.00 and 1.05) | Native 4.1 (default), optional 5.0 supplement with 5.1 functions. The 5.1 radio is disabled. |
| Windows 98 Second Edition | Native 1.00 (default); approximate 1.20 (First Edition reports 1.20; Second Edition and Me keep 1.00 and 1.05) | Native 5.0 (default); optional 5.1 with WKN51 and HOSTCTL adoption |
| Windows Me | Native 1.05 (default); approximate 1.20 (First Edition reports 1.20; Second Edition and Me keep 1.00 and 1.05) | Native 5.0 (default); optional 5.1 with WKN51 and HOSTCTL adoption |
| Windows 2000 | Native 1.10 (default); approximate 1.20 for adopted drivers | Native 5.0 (default); optional 5.1 with WKN51 and Setup adoption |

Native defaults need no WINWDM components. The optional NDIS layer runs newer NDIS 5 network adapter drivers on older Windows. Tick it only if your adapter driver needs it. For hosted adapters on 95 and NT 3.x/4.0, use the kit's `NDIS` folder when Windows asks for the adapter driver. On Windows 98 First Edition, `/S /NDIS` selects the 5.0 supplement. `/S /NDIS /NDISLEVEL=5.0` makes the same selection. On 98 SE, Me and 2000, select the optional WKN51 supplement to make NDIS 5.1 selectable. The system keeps its native 5.0 report. On 98 SE and Me, adopt the adapter after Setup and set its report with HOSTCTL. On 2000, give Setup the installed driver's service name for adoption and version reporting. See [NDIS](ndis.md).

The **Reported levels** page of both installers shows two separate groups: **WDM level**, with the WDM choices (DESKTOP Setup on a system with no native WDM also shows the **Enable approximate WDM** box and its warning here), and **NDIS level**, with the NDIS choices, which stay greyed until the NDIS layer is selected. On NT3's **Choose components** page, **Report WDM 1.20 (approximate)** comes before **NDIS layer (optional)**.

Both installers put **WPA and WPA2 for Wi-Fi** below **NDIS 5.1** in the **NDIS level** group on **Reported levels**. When the optional NDIS layer is selected, choosing 5.1 checks the box and choosing 5.0 clears it. You can change the box whenever it is enabled. On Windows 98 SE, Me and 2000, WPA can use the system's NDIS with the optional layer off. Windows 95 and NT 3.x/4.0 require the NDIS layer. Windows 98 First Edition requires its NDIS supplement when offered. In maintenance, the box starts checked if WPA is installed and available. Clearing it removes WPA when you proceed.

Both installers accept `/S`, `/WDM=version`, `/NDISLEVEL=version`, `/NDIS` and, on legacy hosts, `/WDM120`. Use `1.00` (or `1.0`), `1.05`, `1.10` or `1.20` for WDM and `5.0` or `5.1` for NDIS where offered. `/WDM120` enables the approximate choices on 95 and NT 3.x/4.0. Pair it with the desired `/WDM=version`; omitting that switch keeps the fully supported default. A level switch for NDIS requires the optional component. On a first installation, select the optional component with `/NDIS`. A fresh unattended Windows 2000 installation selecting NDIS 5.1 requires `/NDIS51=SERVICE` with `/NDISLEVEL=5.1`. This selects WKN51 and adopts the named service. Invalid, repeated or unavailable level switches exit with code 2 before installing files, including requests for WDM 1.30 or 6.0.

For example, `SETUP.EXE /S /WDM120 /WDM=1.10 /NDIS /NDISLEVEL=5.0` selects those ceilings on Windows 95. On Windows 2000, use `SETUP.EXE /S /WDM=1.20` to stage WKW120, then adopt the driver as described below. `/NDIS51=SERVICE` selects the separate WKN51 supplement and asks HOSTCTL to adopt that installed adapter service on Windows 2000.

DESKTOP installs and registers WDMHOST on NT 4.0. NT3 stages its choices for `HOSTCTL install` or `HOSTCTL host register` to apply when creating WDMHOST. A host registered earlier keeps its settings. See [maximum-level.md](maximum-level.md) for manual configuration.

WINWDM Info shows the installed diagnostic image target. The maximum settings apply to levels reported by the hosting components.

The experimental Windows 3.1 and Windows for Workgroups 3.11 hosts and their `WIN3` installer return in release 3 (maintainers; roadmap question 304 and the release 3 decision in roadmap-release-2.md).

Use an administrator account on NT. The wizard installs into the WINWDM directory under Windows. On Windows 9x, restart Windows before opening Info. The **Refresh** button issues another live kernel request. The two icon sizes (16 and 32 pixels) and the wizard illustration use the 16-color VGA palette. The removal icon draws a red cross over the application icon.

### Loading a SYS on native NT

Open **WINWDM Info -> Drivers -> Load SYS** and select the original x86 file. On NT 3.1, use the names shown by its FAT file picker. The Info application asks the Service Control Manager to start the driver from its existing path. The same operation is available as `INFO.EXE /load "C:\DRIVERS\EXAMPLE.SYS"`. **Unload SYS** and `/unload` use the same path. Run these commands with driver-management privileges. Each command returns the Windows error code to its caller.

The registration is demand-start. A driver without an unload entry can require a restart before its registration can be removed. The selected image must be acceptable to that NT loader and its dependencies must be present.

## Changing installed components

Draft wording for the maintainers.

Run the same version of DESKTOP or NT3 Setup again. The components page
checks the installed choices, and the levels page marks the current levels.
Tick a component to add it or clear its box to remove it. Changing a
component keeps the reported levels unless you choose new ones. On Windows
98, Me and 2000, DESKTOP Setup also recognises the pre-maintenance WINWDM
kit. Run Setup again to keep the installed components, levels and saved
wireless networks. Setup records the current kit version while leaving
installed drivers and programs in place. For other kit versions, remove
the installed kit with its own uninstaller before running Setup again.
The WINWDM release 2 kit includes DESKTOP and NT3 Setup.
On NT 3.x, use HOSTCTL to change the levels of an existing WDMHOST service.

Remove hosted adapters through the system's network settings before removing
NDIS in Setup. If the supplicant uses a protocol installed through those
settings, remove the protocol there before removing the supplicant.
On Windows 98 SE, Me and 2000 you can keep WPA selected when removing the optional NDIS layer.
On Windows 95 and NT 3.x/4.0 the supplicant depends on the optional layer.
Removing NDIS also removes its supplicant and saved wireless networks.
On Windows 98 First Edition, Second Edition, Me and 2000, Setup can add NDIS and WPA
while keeping the native WDM level. In this configuration it leaves the
system's WDM layer in place and writes neither WdmMaxLevel nor NdisMaxLevel.
Choose the native WDM level to remove the optional WDM 1.20 supplement
where installed. Release adopted drivers and miniports
before removing the corresponding loader stubs.

With `/S`, use `/NDIS` and `/WPA` to add components, or
`/REMOVE-NDIS` and `/REMOVE-WPA` to remove them. For example:

```
SETUP.EXE /S /NDIS /WPA
SETUP.EXE /S /REMOVE-WPA
SETUP.EXE /S /REMOVE-NDIS
```

On Windows 95 and NT 3.x/4.0, the same dependency applies to unattended Setup.
Use `/WPA` with `/NDIS` or when the NDIS component is already installed.
On Windows 98 First Edition, the separate `WPA\SETUP.EXE` also requires
an installed NDIS supplement.
Omitted component switches and level switches keep the installed choices.
To change an NDIS level, keep the NDIS component selected and pass
`/NDISLEVEL=version`. An already adopted Windows 2000 miniport can be
managed directly with HOSTCTL.

## The approximate WDM 1.20 option on NT

Wording approval for this section and option is recorded in roadmap question 566 (design record 0040, section 5.2).

Enable the approximate option on the NT3 Components page or the DESKTOP Reported levels page, then select WDM 1.20. Reserved mappings can fail and some other services are limited. DESKTOP writes the opt-in to the new WDMHOST service. NT3 stages it with the ceilings for HOSTCTL to apply when creating the service. Use `HOSTCTL wdm120 on` or `HOSTCTL wdm120 off` to change it later.

## The approximate WDM option on Windows 95

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 3.6).

Enable approximate WDM on the **Reported levels** page to choose WDM 1.05, 1.10 or 1.20.

Ticked, setup writes the line `WdmApproximate=1` into the `[WINWDM]` section of `SYSTEM.INI`, beside `WdmMaxLevel`, and records `WdmApproximate` = 1 in the kit's own settings, the REG_DWORD of `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. Removing the kit takes the `SYSTEM.INI` entry out when that key records it, then removes the key. `WINWDM.386` reads the line when Windows starts; a change takes effect at the next start. You can also edit the line by hand in `SYSTEM.INI` (there is no `HOSTCTL` on Windows 95).

The option supplies three names that Windows 95 does not have as approximations: `ExSystemTimeToLocalTime` and `ExLocalTimeToSystemTime` take the system time as local time, and `ExIsProcessorFeaturePresent` does not test one processor feature. How it combines with the maximum reported level, and how to take the line out if a start fails, is in [maximum-level.md](maximum-level.md).

## The approximate WDM option on Windows 98 and Me

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 4.7).

DESKTOP offers WDM 1.20 on Windows 98 First Edition, Second Edition and Me as an approximate level, with the same warning as on Windows 2000. Choosing it adds the WDM 1.20 functions on all three; Windows 98 First Edition then reports WDM 1.20, while Second Edition and Me keep reporting 1.00 and 1.05 (the Setup page says so). The supplement details below describe the opt-in.

Ticked, setup installs the WDM 1.20 supplement beside the system's own WDM (design records 0039, 0041 and 0042): `WKW120.VXD`, `WKW120.SYS`, the numbered detector images starting at `WKD00001.SYS`, the `WKDUSBD.SYS` class-library detector, and the staged `WKW1209.SYS` devnode probe, all in `SYSTEM\WKW120` under the Windows folder, the VxD loaded at every start from a key of its own, `StaticVxD` of `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WKW120`. It records that it placed them, the REG_DWORD `Wdm120Supplement` = 1, and the choice, `WdmApproximate` = 1, in the kit's own settings, `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. A supplement already there (the folder or the VxD's key) is left as found, and the option is not set. Removing the kit takes back the supplement it placed: the VxD's key at once, the files at the next start, since the VxD is loaded until then. Setup leaves each devnode on its current loader.

At every start the VxD uses detector images to identify missing names. It supplies its default WDM routines and the `MmHighestUserAddress` data export where absent. If `USBD_CreateConfigurationRequestEx` is absent and the native USB library exports the decorated spelling, it adds the undecorated spelling as an alias for that routine. With `WdmApproximate` = 1 it also adds the WDM approximations and can supply a limited USB configuration request builder when both spellings are absent from the resident USB library.

Afterwards the choice is changed with the registry editor: set the REG_DWORD `WdmApproximate` of that key to 1, or delete it to turn the option off; any other value or type is ignored. A change takes effect at the next start. What the option supplies, which systems report WDM 1.20 with it, and what happens after a start that fails, is in [maximum-level.md](maximum-level.md).

## The approximate WDM option on Windows 2000

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 4.7; design record 0039, section 3.2; design record 0050, section 4).

`DESKTOP\SETUP.EXE` offers **Report WDM 1.20 (approximate)** on Windows 2000 too, off by default, with a warning about limited functions. When selected, Setup places the WDM 1.20 supplement `WKW120.SYS` and its loader stubs `WKW120L.SYS`, `WKW120U.SYS` and `WKW120A.SYS` in `System32\Drivers`, never over a file of those names already there (such a file is left as found, and the option is not set), records that it placed them, the REG_DWORD `Wdm120Supplement` = 2, and the choice, `WdmApproximate` = 1, in the kit's own settings, `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`.

Windows 2000 keeps its own WDM for every driver; only a driver you adopt is loaded through a stub, which binds the names the system lacks to the supplement's. After installing such a driver, adopt it by its service name:

```
HOSTCTL wdm120 adopt SERVICE
```

`HOSTCTL` is in the kit's `HOST` folder. It points the service at `WKW120A.SYS` for KS and USBD imports, `WKW120U.SYS` for USBD imports alone, or `WKW120L.SYS` for a driver without either module, keeping the service's own `ImagePath` in its `Parameters` key (`WkW120OriginalImagePath`) and the driver's file name beside it (`WkW120Image`); the driver's file stays as it is. A boot-start service, a service already adopted (by these stubs or the NDIS 5.1 ones), and a driver with an unsupported module combination are refused. The supported modules are `ntoskrnl.exe`, `hal.dll`, `usbd.sys` and `ks.sys`. The KS stub requires USBD and binds the adopted driver's KS imports as a group (design record 0050, section 4). `HOSTCTL wdm120 release SERVICE` puts the service back; `HOSTCTL wdm120 inuse` names the services still adopted.

Afterwards `HOSTCTL wdm120 on` and `HOSTCTL wdm120 off` set and remove `WdmApproximate` in the kit's settings, and `HOSTCTL wdm120` shows it; a change takes effect when the supplement is next loaded, at the latest at the next start. Removing the kit first asks `HOSTCTL wdm120 inuse`: while a driver is still adopted, the kit and its stubs are kept, so release each adopted driver first; then, before anything else of the kit, the supplement and the stubs placed by the kit are deleted; one that cannot be deleted keeps the kit, to be removed again after the next start. While the kit is being installed or removed, `HOSTCTL wdm120 adopt` and `release` refuse, and while an adoption or a release is under way, setup leaves the stubs out and removing the kit stops and keeps it: each holds the key `HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy` while it works, one at a time; a second removal started meanwhile stops too. If one of them was cut off (by a power failure, say) and the key stayed, each of them stops with a message naming it; delete the key with the registry editor, then try again.
