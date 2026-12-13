# Installing RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md, where it was the section "Install". Wording approval is recorded in roadmap question 566.

Vista is not supported in v1.3; support comes in a later release ([Known limitations](known-limitations.md)). Where this page still mentions Vista, it describes implementation deferred to that release, not a v1.3 procedure.

## Install

This guide covers the RDC WinWDM kit. See the [RDC USB release scope](release-notes.md#release-scope).

There is no installation disk. The kit is the release zip, `rdc-winwdm-<version>.zip`; the source is the repository at the release's tag. Unzip the whole package, keeping its folders together, then run `SETUP.EXE` at the top of it. That parent Setup reads the system and starts the installer in the folder beside it: `NT3\SETUP.EXE` on Windows NT 3.1, 3.50 and 3.51, `DESKTOP\SETUP.EXE` on Windows 95, 98, Me, NT 4.0, 2000, XP and Server 2003, including their x64 editions. It runs the installer from the package's own folder, whatever the current folder, and passes its command line through, so `SETUP.EXE /S /NDIS` means the same as running the folder's installer with those switches. Windows 3.x cannot run Setup. On Windows XP and Server 2003 DESKTOP Setup installs the kit, then runs the WPA and NDIS 6.20 Setup, `DESKTOP\WPA\SETUP.EXE`, when you choose it (below). On Windows 2000, the starter routes `/NDISLEVEL=6.20` to that Setup. On later systems the starter says so and does nothing. On the systems named above, running the folder's own installer directly still works. Setup makes no desktop shortcuts. On Windows 95, 98 and Me, the **RDC WinWDM** group goes in the user's Start menu (`C:\WINDOWS\Start Menu\Programs\RDC WinWDM`). On NT 4.0 and later systems with Explorer, including Windows 2000, it goes in the All Users Start menu. The Program Manager installer uses a Program Manager group. An earlier kit's desktop shortcut is left as it is. The table names each folder. What each release held is recorded in [releases](../../releases/).

Draft wording for the maintainers. The steps in order:

1. Unzip the whole package and run `SETUP.EXE` at the top of it (the table below names the installer it starts):

   ![Welcome page on Windows NT 3.51](../images/usage/setup-nt351-welcome.png)
   ![Welcome page on Windows NT 4.0](../images/usage/setup-nt40-welcome.png)
   ![Welcome page on Windows 95 OSR2](../images/usage/setup-95osr2-welcome.png)

2. On the components page, choose the components. On a first installation DESKTOP Setup opens with every optional component this system offers ticked, **NDIS layer (optional)** included; untick what you do not need (see [The first window's defaults](#the-first-windows-defaults)). NT3 Setup's **NDIS layer (optional)** starts unticked. On Windows 2000, it is named **NDIS 5.1 layer (optional)**. On Windows 98 Second Edition and Me, it keeps the name **NDIS layer (optional)**, and its description names the NDIS 6.20 route for Windows 7 network drivers.

   ![Choose components page on Windows NT 3.51](../images/usage/setup-nt351-components.png)
   ![Choose components page on Windows NT 4.0](../images/usage/setup-nt40-components.png)
   ![Choose Components page, NDIS layer ticked on Windows 95 OSR2](../images/usage/setup-95osr2-components.png)
   ![Choose Components page on Windows 98 Second Edition, with the NDIS layer and the KMDF framework ticked](../images/usage/setup-98se-components.png)
   ![Choose Components page on Windows Me, with the NDIS layer and the KMDF framework ticked](../images/usage/setup-me-components.png)

3. On **Reported levels**, choose the **WDM level** and the **NDIS level**. On a first installation DESKTOP Setup starts this page at the highest levels this system offers, with **WPA and WPA2 for Wi-Fi**, under the NDIS level, ticked where it is offered; NT3 Setup starts at the system's defaults with the box unticked. Lower each level to the lowest your drivers can work with. If you install rdc-winwdm only for rdc-usb-windows, choose WDM 1.0 on Windows 95, WDM 1.10 on NT 3.1 to 4.0, and NDIS 5.0. On Windows 95, Setup may skip this page (under investigation); then run `SETUP.EXE /WDM=6.00 /NDIS /NDISLEVEL=6.20` to choose these levels. On Windows 98 Second Edition and Me the page, headed "Choose reported levels.", has no NDIS 6.20 choice; its line "NDIS 6.20 drivers: through the NDIS layer." says those drivers run through the NDIS layer ticked in step 2. That is what Setup shows; in v1.3 Windows 7 network drivers work that way on Windows Me with PCI adapters only, and on Windows 98 Second Edition converted network drivers do not work yet ([Known limitations](known-limitations.md)).

   ![Reported levels page on Windows NT 3.51](../images/usage/setup-nt351-levels.png)
   ![Reported levels page on Windows NT 4.0](../images/usage/setup-nt40-levels.png)
   ![Reported levels page on Windows 98 Second Edition, with the line NDIS 6.20 drivers: through the NDIS layer](../images/usage/setup-98se-levels.png)
   ![Reported levels page on Windows Me, with the line NDIS 6.20 drivers: through the NDIS layer](../images/usage/setup-me-levels.png)

4. Finish Setup. On Windows 95, restart Windows before opening Info.

   ![Setup complete page on Windows NT 3.51](../images/usage/setup-nt351-finish.png)
   ![Completing Setup page on Windows 95 OSR2](../images/usage/setup-95osr2-finish.png)

5. On Windows NT 3.x, NT 4.0 and Windows 95, open **RDC WinWDM Info** to check the driver:

   ![RDC WinWDM Info on Windows NT 3.51](../images/usage/info-nt351.png)
   ![RDC WinWDM Info on Windows NT 4.0](../images/usage/info-nt40.png)
   ![RDC WinWDM Info on Windows 95 OSR2](../images/usage/info-95osr2.png)

On Windows XP and Server 2003, x86 and x64, the steps are:

1. Unzip the whole package and run `SETUP.EXE` at the top of it. It starts DESKTOP Setup.
2. On the components page, keep or clear **KMDF framework (optional)** where it is shown. On a first installation it starts ticked.
3. On **Reported levels**, choose the WDM level. On x86, choose **WDM 6.00** here to report WDM 6.00 to adopted drivers. To install the Wi-Fi supplicant or NDIS 6.20, tick **WPA and WPA2 for Wi-Fi**. On a first installation x86 starts at **WDM 6.00** and the box starts ticked; clearing the box also clears NDIS 6.20. <!-- TODO(win95lvl): the box name "WPA and WPA2 for Wi-Fi" waits for wt/win95lvl. -->
4. Tick **NDIS 6.20 (Windows 7)** on DESKTOP Setup's NDIS 6.20 page if you need it. On a first installation it starts ticked where Setup can supply the framework it needs, and you can clear it. On x64, Setup also selects the kit's own KMDF framework. On x86, Setup leaves out its own KMDF component and supplies the compatible RDC WinWDM framework pair and the WkWdf01000 service. Setup reuses matching files and a matching service. If the kit's own KMDF is already installed, Setup refuses NDIS 6.20. Run DESKTOP Setup, untick KMDF or use `/REMOVE-KMDF`, restart Windows, then run Setup again.
5. Setup installs the kit and RDC INF Converter. If you chose the WPA child, tick the supplicant there if you need it.
6. Finish Setup. If you chose NDIS 6.20, restart Windows before using it. Open the Start menu, Programs, **RDC WinWDM**, for **RDC INF Converter** and, with the supplicant installed, **Wireless networks**.

Unattended: `SETUP.EXE /S` installs the kit. Add `/WPA` for the supplicant and `/NDISLEVEL=6.20` for NDIS 6.20. On XP x64 and Server 2003 x64, that level automatically selects `/KMDF=own`. An explicit `/KMDF=none` with that level exits with code 2 before changes. If an earlier kit installed only the supplicant or NDIS 6.20 here, remove those in Add or Remove Programs before choosing them again.

| Windows guest | Installer to run | Access after installation |
| --- | --- | --- |
| Windows NT 3.1, 3.50 or 3.51 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the RDC WinWDM group for Info and Uninstall. |
| Windows NT 4.0 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the RDC WinWDM group for Info. To remove the kit, run Uninstall from the group or select RDC WinWDM in Control Panel's Add/Remove Programs. |
| Windows 95, 98, Me, NT 4.0 or 2000 with Explorer (`DESKTOP`) | `DESKTOP\SETUP.EXE` | Open the Start menu, Programs, RDC WinWDM: RDC INF Converter, and on 95 and NT 4.0 also RDC WinWDM Info. To remove the kit, use Control Panel, Add/Remove Programs. |
| Windows XP and Server 2003 (x86 and x64) | `DESKTOP\SETUP.EXE`, then `DESKTOP\WPA\SETUP.EXE` when chosen | Open the Start menu, Programs, RDC WinWDM: RDC INF Converter, and Wireless networks with WPA installed. To remove the kit, use Add or Remove Programs: it removes the supplicant and NDIS 6.20 first. |

DESKTOP and NT3 Setup show the system's native levels and mark the fully supported defaults.

| System | WDM choices | NDIS choices |
| --- | --- | --- |
| Windows 95 retail and OSR2 | 1.00 (default); 1.05, 1.10 and 1.20 with the approximate opt-in; 6.00 with its own approximate option | Optional layer: 5.0, 5.1 (default) or 6.20 |
| NT 3.1, 3.50, 3.51 and 4.0 | 1.00, 1.05, 1.10 (default); 1.20 and 6.00 with the approximate opt-in | Optional layer: 5.0, 5.1 (default) or 6.20 |
| Windows 98 First Edition | Native 1.00, with optional WKW120 exports | Native 4.1 (default), optional 5.0 supplement with 5.1 functions. The 5.1 radio is disabled. |
| Windows 98 Second Edition | Native 1.00, with optional WKW120 exports | Native 5.0 (default); optional 5.1 with WKN51 and HOSTCTL adoption |
| Windows Me | Native 1.05, with optional WKW120 exports | Native 5.0 (default); optional 5.1 with WKN51 and HOSTCTL adoption |
| Windows 2000 | Native 1.10 (default); approximate 1.20 for adopted drivers; 6.00 for adopted drivers when you opt in (below) | Native 5.0 (default); optional 5.1 with WKN51 and Setup adoption |

The 98-family WDM 1.20 supplement is system-wide, not per adopted driver. Native defaults need no RDC WinWDM components. The optional NDIS layer runs newer NDIS 5 and Windows 7 (NDIS 6.20) network adapter drivers on older Windows. For hosted adapters on 95 and NT 3.x/4.0, use the kit's `NDIS` folder when Windows asks for the adapter driver. On Windows 98 First Edition, `/S /NDIS` selects the 5.0 supplement. `/S /NDIS /NDISLEVEL=5.0` makes the same selection. On 98 SE and Me, select **NDIS layer (optional)**, and on 2000 select **NDIS 5.1 layer (optional)**, to make NDIS 5.1 selectable. The system keeps its native 5.0 report. On Windows Me, an adapter is adopted after Setup and its report set with HOSTCTL; in v1.3 that is adoption only, as no traffic has been shown. On Windows 98 Second Edition, converted NDIS 5 drivers do not work yet, so the adoption steps are reference only there ([NDIS 5.1 drivers on Windows 98 Second Edition and Me](ndis.md#ndis-51-drivers-on-windows-98-second-edition-and-me)). On 2000, give Setup the installed driver's service name for adoption; the adoption takes the NDIS level chosen in Setup. Each adopted miniport gets its own copy of the stub and is stopped while it is adopted or released. See [NDIS](ndis.md).

The **Reported levels** page of both installers shows two separate groups: **WDM level**, with the WDM choices (DESKTOP Setup on a system with no native WDM also shows the **Enable approximate WDM** box and its warning here), and **NDIS level**, with the NDIS choices, which stay greyed until the NDIS layer is selected. On Windows 98 Second Edition and Me, a line under the NDIS radios, left of the WPA box, says "NDIS 6.20 drivers: through the NDIS layer", with nothing to choose on the page; it changes no setting. Route B provides NDIS 6.20 per adapter through the INF Converter. The page header is the same on every system: "Choose reported levels." On NT3's **Choose components** page, **Allow approximate WDM 1.20 and 6.00** comes before **NDIS layer (optional)**.

On Windows 95 and NT 3.1 to 4.0 the **NDIS level** group has a third choice, **NDIS 6.20 (Windows 7)**, for a network adapter whose driver is made for Windows 7 (an NDIS 6 driver). It is never the default and is enabled only with the NDIS layer. Choosing it installs the NDIS 6 layer, `WKNDIS6.SYS`, beside the NDIS layer (in `System32\Drivers` on NT, in the RDC WinWDM folder on Windows 95), and the Windows 7 drivers it runs are told NDIS 6.20; NDIS 5 drivers are still told 5.1. On Windows 95 the Windows 7 drivers need the approximate WDM functions, so with NDIS 6.20 Setup raises a WDM choice below 1.20 to WDM 6.00 (approximate); a choice of WDM 1.20 or 6.00 stays, and a `WdmMaxLevel` below 1.20 in `SYSTEM.INI` that Setup did not write makes Setup refuse NDIS 6.20. Setup does not replace a `WKNDIS6.SYS` that it did not install; it stops and says so. Choosing 5.0 or 5.1 again later removes the layer, and so do removing the NDIS layer and removing the kit. On Windows 2000, choose it as a separate optional component in the WPA child. On XP and Server 2003, choose it in DESKTOP Setup as described above. On Windows 98 SE and Me, the optional NDIS layer installs the route B template instead. On Windows Me, follow the [route B adoption steps](ndis.md#route-b-on-windows-98-se-and-me) for each adapter with a Windows 7 (NDIS 6) driver; on Windows 98 Second Edition, adapters with converted drivers do not work yet in v1.3, so those steps are reference only there. On the other systems the choice is not shown ([NDIS](ndis.md#ndis-620-drivers-windows-7-network-drivers) says what each has). How to add a Windows 7 network driver is in [NDIS](ndis.md#ndis-620-drivers-windows-7-network-drivers).

Both installers put **WPA and WPA2 for Wi-Fi** below **NDIS 5.1** in the **NDIS level** group on **Reported levels**. In both installers the box starts unticked, even when NDIS 5.1 is chosen, and choosing a level leaves it as you set it (maintainers: the Wi-Fi client choice starts unticked by default, even when NDIS 5.1 is chosen). It starts ticked in three cases only: Setup was started with the exact switch `/WPA`, Setup is run again over an installed supplicant, or DESKTOP Setup opens on a first installation without switches, where it is ticked wherever it is enabled ([The first window's defaults](#the-first-windows-defaults)). You can change the box whenever it is enabled. On Windows 98 SE, Me and 2000, WPA can use the system's NDIS with the optional layer off; on a first installation, clearing the optional layer clears the box, and you can tick it again. Windows 95 and NT 3.x/4.0 require the NDIS layer. Windows 98 First Edition requires its NDIS supplement when offered. In maintenance, the box starts checked if WPA is installed and available. Clearing it removes WPA when you proceed.

Both installers accept `/S`, `/WDM=version`, `/NDISLEVEL=version`, `/NDIS` and, on legacy hosts, `/WDM120`. Use `1.00` (or `1.0`), `1.05`, `1.10`, `1.20` or `6.00` (or `6.0`) for WDM and `5.0`, `5.1` or `6.20` for NDIS where offered. `/WDM120` enables the approximate WDM choices on Windows 95 and NT 3.x/4.0. Pair it with `/WDM=version` to choose an approximate level. On NT, use it with `/WDM=6.00` just as with `/WDM=1.20`. On Windows 95, 98 and Me, `/WDM=6.00` can be used on its own.

For NDIS 6.20, use `/NDISLEVEL=6.20` with the NDIS component selected. On a first installation, run `SETUP.EXE /S /NDIS /NDISLEVEL=6.20` on Windows 95 or NT 3.1 to 4.0. Setup refuses `/NDIS6`, `/NDIS620` and `/REMOVE-NDIS6`.

### The first window's defaults

On a first installation, DESKTOP Setup's window opens with every optional component this system offers ticked and each level on **Reported levels** at the highest choice this system offers. These are the combinations the kit's all-options readings install. Components that Setup hides or refuses on this system stay off. You can untick any box and lower any level before you continue.

`/S` without switches keeps its earlier, minimal set, so unattended scripts install what they installed before: the base kit at the system's default levels, with the own KMDF where it was ticked before. Switches still choose exactly what they name. A command line with any level, component or KMDF switch (`/WDM=`, `/WDM120`, `/NDIS`, `/NDISLEVEL=`, `/NDIS51=`, `/WPA`, `/REMOVE-NDIS`, `/REMOVE-WPA`, `/KMDF=`, `/KMDFDIR=`, `/ACCEPTMSLICENSE`, `/REMOVE-KMDF`) opens the window with the earlier defaults plus what the switches choose. Setup run again over an installed kit (maintenance or repair) starts from what is installed, as before.

| System | Components ticked | WDM level | NDIS level |
| --- | --- | --- | --- |
| Windows 95 and OSR2 | NDIS layer, WPA | 6.00 (approximate) | 6.20 |
| Windows 98 First Edition | NDIS 5.0 layer, WPA | Add WDM 6.00 services (approximate) | 5.0 |
| Windows 98 SE and Me | NDIS layer, KMDF (own), WPA | Add WDM 6.00 services (approximate) | 5.1 |
| Windows NT 4.0 (DESKTOP) | NDIS layer, KMDF (own), WPA | 6.00 (approximate) | 6.20 |
| Windows 2000 | NDIS 5.1 layer, KMDF (own), WPA | 6.00 | 5.1 |
| Windows XP and Server 2003 x86 | WPA (carried into the Wi-Fi and NDIS 6.20 Setup); NDIS 6.20 on the NDIS 6.20 page, whose native pair replaces KMDF (own) while it stays ticked; KMDF (own) otherwise | 6.00 | NDIS 6.20 through the Wi-Fi and NDIS 6.20 Setup |
| Windows XP and Server 2003 x64 | KMDF (own), WPA (carried into the Wi-Fi and NDIS 6.20 Setup); NDIS 6.20 on the NDIS 6.20 page | The system's default | NDIS 6.20 through the Wi-Fi and NDIS 6.20 Setup |

On XP and Server 2003, the ticked or cleared WPA box goes with the run of the Wi-Fi and NDIS 6.20 Setup: when it is ticked, that Setup opens with its own supplicant box ticked, and you can still clear it there. On 32-bit XP and Server 2003, NDIS 6.20 starts ticked only when the kit's own KMDF is not installed and Setup's framework check finds nothing in the way, and choosing it leaves out the own KMDF component as described above. On x64 it starts ticked when the kit carries the amd64 own KMDF or that framework is installed. On Windows 2000, NDIS 6.20 stays the separate choice of the Wi-Fi and NDIS 6.20 Setup, run after a restart. The child refuses NDIS 6.20 while the kit's own KMDF is installed, so the default keeps that route as before: untick **KMDF framework (optional)** first if you plan to add NDIS 6.20 on Windows 2000. WDM 6.00 on 98 SE and Me also follows from the own KMDF. On NT 4.0 with a WDMHOST service already registered, which keeps its settings, the window starts at WDM 1.20 (approximate) and NDIS 5.1. When a WINWDM folder is already in place, Setup repairs or refuses as before, starting from the earlier defaults.
On Windows 2000, DESKTOP Setup offers NDIS 5.1. Run `DESKTOP\WPA\SETUP.EXE`
separately and select **NDIS 6.20 (Windows 7)** on its components page.
The default Windows 2000 DESKTOP installation includes the kit's own
KMDF, so the child Setup refuses NDIS 6.20 while it is installed. Run
DESKTOP Setup, untick KMDF or use `/REMOVE-KMDF`, restart Windows, then run
the child again.

On 32-bit XP and Server 2003, select NDIS 6.20 in DESKTOP Setup or
run the kit's top-level `SETUP.EXE /S /NDISLEVEL=6.20`. Setup leaves
out the private KMDF component, places the kit's `WDFLDR.SYS` and
`WDF01000.SYS` in `System32\Drivers`, and registers `WkWdf01000`.
Setup reuses matching files and a matching service. A different file
or conflicting service configuration stops Setup before installation.
Uninstall or maintenance removes the items Setup placed once the NDIS
6.20 layer is gone and Setup can verify that no loaded client or
present device still needs the files. A pending rename or an incomplete
ownership check leaves the files and their records in place. Kit Uninstall
continues and logs the reason. To retry framework cleanup after uninstall,
remove the dependent devices and drivers, restart Windows, then run this
kit's Setup and Uninstall again.
Silent Setup returns 3010 when NDIS 6.20 installation succeeds and
Windows must restart. When you run the Wi-Fi and NDIS child directly
on Windows 2000, it also returns 3010 on successful NDIS 6.20 installation
if a restart is required.

Add `/WPA` to install the supplicant in the same run. On Windows 2000
or when running `DESKTOP\WPA\SETUP.EXE` directly on XP or Server 2003 x86,
provide the compatible framework pair and service before running the
child, following the [NDIS guide](ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003).
The option to install Microsoft's framework files is available only
on NT 4.0. Windows 2000 requires the installed kit only for WPA.
On XP x64 and Server 2003 x64, the child requires the own KMDF installed by DESKTOP Setup. Restart before using
NDIS 6.20 so the own pair can be selected at boot. A native Microsoft
framework is left untouched and cannot serve as a fallback for WKN6 there.
Remove NDIS 6.20 and finish any pending restart before removing the
own KMDF. See the
[NDIS guide](ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003).

Remove any adapter using `WKN6.SYS` in Device Manager before removing
the NDIS 6.20 component. Uninstall checks the converter's ownership
marks before removing orphan services, their verified vendor driver
files, and matching Event Log sources. See the
[adapter installation instructions](ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003).
Unsupported level requests exit with code 2 before either component
installs.

On Windows 2000, XP and Server 2003, select WDM 6.00 on the
Reported levels page or pass `/S /WDM=6.00` to `DESKTOP\SETUP.EXE`.
Windows keeps its native defaults until you opt in. Setup stages the
loader stubs and `HOST\HOSTCTL.EXE`. To use the configured level for a
driver, stop it and run `HOSTCTL.EXE wdm120 adopt SERVICE`. To remove the
option, stop and release each adopted driver with
`HOSTCTL.EXE wdm120 release SERVICE`, then select the native level in
Setup or uninstall the kit. On Windows 2000, restart Windows after
changing the level.

The adopted-driver option is limited to these systems (maintainers).
Windows 7 and later are outside its scope. Vista is not supported in v1.3:
its adoption stubs, the signed stub for 64-bit Vista included, are deferred
with Vista's NDIS route D to a later release (maintainers). On 64-bit Vista, Setup refuses WDM 6.00 before staging
any payload. Silent Setup exits with code 2 and attempts to record the
reason in `WINWDM-SETUP.LOG` in the temporary folder.

A fresh unattended Windows 2000 installation selecting NDIS 5.1 requires `/NDIS51=SERVICE` with `/NDISLEVEL=5.1`. This selects WKN51 and adopts the named service. Both installers reject repeated `/WDM=` or `/NDISLEVEL=` switches. DESKTOP also rejects repeated `/NDIS51=` switches. Repeating a component flag has the same effect as supplying it once. Invalid or unavailable level requests also exit with code 2 before installing files. Examples in DESKTOP Setup include WDM 1.30 and NDIS 6.20 on Windows 98 First Edition or Windows 2000. If the selected stub requires `USBD.SYS` and the file is missing, Setup skips adoption and finishes. In silent mode, Setup attempts to log the skip to `WINWDM-SETUP.LOG` in the temporary folder. Once `USBD.SYS` is in place, run `HOSTCTL.EXE ndis51 adopt SERVICE` from the kit's `HOST` folder. A service that uses `WKN51.SYS` can still be adopted while the file is absent.

For example, `SETUP.EXE /S /WDM120 /WDM=1.10 /NDIS /NDISLEVEL=5.0` selects those ceilings on Windows 95. To choose both Windows 7 levels on NT, run `SETUP.EXE /S /WDM120 /WDM=6.00 /NDIS /NDISLEVEL=6.20`. On Windows 95, use `SETUP.EXE /S /WDM=6.00 /NDIS /NDISLEVEL=6.20`.

On Windows 2000, use `SETUP.EXE /S /WDM=1.20` to stage WKW120, then adopt the driver as described below. `/NDIS51=SERVICE` selects the separate WKN51 supplement and asks HOSTCTL to adopt that installed adapter service on Windows 2000, which gives the miniport its own stub copy and needs it stopped (see [NDIS](ndis.md)). On Windows 2000, `/NDIS51=SERVICE` (and the adoption Setup offers when the NDIS layer is installed) stops a running NDIS 5.1 miniport for you: Setup disables its adapter's device, adopts the service, and enables the device again, as Windows does when it updates a network driver. The network drops for a few seconds; Windows is not restarted. Setup runs the whole sequence as one HOSTCTL process, `HOSTCTL ndis51 transact`, under one lock. Each call, with its result, is appended to `WINWDM-Setup.log` in the temporary folder, also with `/S`, as far as the file can be written. If HOSTCTL cannot finish (an adapter could not be enabled again, or the change could not be completed or undone), Setup says so, exits with code 2 and keeps the kit, `HOSTCTL.EXE` and the uninstall entry. Run `HOSTCTL ndis51 transact recover` first; if it still reports that the change could not be completed, leave the adapter disabled until the service is repaired (see [NDIS](ndis.md)), then run Setup or the uninstaller again: before a new adoption or release, a run first settles what an interrupted run left, finishing or undoing it, and enables an adapter it left disabled once the service is settled. On Windows 2000 the uninstaller does the same around its release of a service that is still adopted, with one `HOSTCTL ndis51 transact uninstall` that also reads the state and scans for adopted miniports under the lock; on Windows XP and Server 2003, the uninstaller can release a stopped service that uses a shared stub after recovery succeeds. If the service uses a private stub copy, the uninstaller keeps the kit and exits 2. Follow the manual release procedure in the [NDIS guide](ndis.md), then run the uninstaller again.

DESKTOP installs and registers WDMHOST on NT 4.0. NT3 stages its choices for `HOSTCTL install` or `HOSTCTL host register` to apply when creating WDMHOST. A host registered earlier keeps its settings. See [maximum-level.md](maximum-level.md) for manual configuration.

RDC WinWDM Info shows the installed diagnostic image target. The maximum settings apply to levels reported by the hosting components.

The experimental Windows 3.1 and Windows for Workgroups 3.11 hosts and their `WIN3` installer return in release 3 (maintainers; roadmap question 304 and the release 3 decision in roadmap-release-2.md).

Use an administrator account on NT. The wizard installs into the WINWDM directory under Windows. On Windows 95, restart Windows before opening Info. The **Refresh** button issues another live kernel request. The two icon sizes (16 and 32 pixels) and the wizard illustration use the 16-color VGA palette. The removal icon draws a red cross over the application icon.

### Loading a SYS on native NT

Open **RDC WinWDM Info -> Drivers -> Load SYS** and select the original x86 file. On NT 3.1, use the names shown by its FAT file picker. The Info application asks the Service Control Manager to start the driver from its existing path. The same operation is available as `INFO.EXE /load "C:\DRIVERS\EXAMPLE.SYS"`. **Unload SYS** and `/unload` use the same path. Run these commands with driver-management privileges. Each command returns the Windows error code to its caller.

The registration is demand-start. A driver without an unload entry can require a restart before its registration can be removed. The selected image must be acceptable to that NT loader and its dependencies must be present.

## Changing installed components

Run the same version of DESKTOP or NT3 Setup again. The components page
checks the installed choices, and the levels page marks the current levels.
Tick a component to add it or clear its box to remove it. Changing a
component keeps the reported levels unless you choose new ones.

On Windows 98 SE and Me, Setup and Uninstall exit with code 2 if an
adoption prevents removal of the NDIS layer, the WDM supplement or the
kit. Disable the adapter, restart, and [release it with HOSTCTL](ndis.md#route-b-on-windows-98-se-and-me)
before retrying.

### Removing the kit on Windows 98 SE and Me

Draft wording for the maintainers.

With route B adapters and the supplicant installed, remove the kit in this order:

1. For each adapter adopted through route B, disable it in Device Manager, restart Windows, run **Release network adapters** from the Start menu group **RDC WinWDM** (or `HOSTCTL ndis6 release NNNN` from `SYSTEM\WKN51` in the Windows folder), then remove the adapter in Device Manager ([route B](ndis.md#route-b-on-windows-98-se-and-me)).
2. In Control Panel, Network, select "WINWDM WPA supplicant protocol" and choose **Remove**.
3. Restart Windows.
4. Remove RDC WinWDM in Add/Remove Programs, or run `UNINST.EXE` in the kit's folder.

If one of the uninstaller's checks before removal keeps the kit, it says why, appends the reason to `WINWDM-SETUP.LOG` in the temporary folder (also with `/S`), and exits with code 2. A route B cleanup left by an earlier kit or an interrupted removal is finished by the uninstaller where it can be; one that stays is named with its Net number, for `HOSTCTL ndis6 settle-removed NNNN`. A `WKNWPA.VXD` left in `SYSTEM` by the removed protocol is deleted with the supplicant; if Windows still holds it, it is left there and `WINWDM-SETUP.LOG` says to delete it after Windows restarts. Restart Windows before installing the supplicant again.

If you installed a kit before the rename, use its original uninstaller before running Setup again. In Program Manager, open the WINWDM group and choose Uninstall WINWDM. In Add/Remove Programs, select WINWDM. If the installed kit is a different version, use its original uninstaller before running Setup again.
The RDC WinWDM kit includes DESKTOP and NT3 Setup.
On NT 3.x, use HOSTCTL to change the levels of an existing WDMHOST service.

With the NDIS component selected, choose **NDIS 6.20 (Windows 7)** or
pass `/NDISLEVEL=6.20` to add the layer. To remove just the 6.20 layer,
choose 5.0 or 5.1. Removing the NDIS component with `/REMOVE-NDIS` also
removes the 6.20 layer and resets a 6.20 level Setup saved. If saving a new level fails,
Setup restores the prior setting when it can. If Setup cannot take back the new layer
after a failure, it keeps the layer and its record for a retry.

Setup refuses a change to WDM 6.00 or a new NDIS 6.20 placement if the
installed kit files cannot supply the requested level. Use the installed
kit's uninstaller before installing the current kit. On NT, Setup refuses
a transition to WDM 6.00 or a new NDIS 6.20 placement before making changes
if WDMHOST belongs to another installation.

Remove hosted adapters through the system's network settings before removing
NDIS in Setup. If the supplicant uses a protocol installed through those
settings, remove the protocol there before removing the supplicant.
On Windows 98 SE, Me and 2000, clearing the optional NDIS layer in the wizard also clears the WPA box, even when WPA is installed. Tick the WPA box again to keep it; if you clear the layer and add it again later, tick WPA again too.
On Windows 95 and NT 3.x/4.0 the supplicant depends on the optional layer.
Removing NDIS also removes its supplicant and saved wireless networks.
`/REMOVE-NDIS` cannot be combined with `/WPA`. On Windows 98 SE, Me and 2000 an unattended `/REMOVE-NDIS`
deselects WPA too, so when both are installed it also removes WPA and its saved networks and keys
(on 98 SE, Me and 2000 only after its protocol is removed in the network settings). To keep them, use the interactive wizard
and keep the WPA box selected.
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

### Exit codes

DESKTOP Setup (`SETUP.EXE`) and the kit's uninstaller (`UNINST.EXE`) end with:

| Code | Meaning |
|------|---------|
| 0 | Completed: the installation, the component change or the removal is done. A warning Setup showed and went on after (a KMDF warning that the kit's drive keeps no access rights, say) still ends with 0. |
| 1 | Cancelled by the user in the wizard. |
| 2 | Stopped or refused. Either nothing was changed (an invalid switch, an installation of another kit version, a folder already in use) or a chosen component failed while the rest was kept (KMDF or WPA not installed while WDM and NDIS stay, for example); the message says which. Uninstall ends with 2 when it keeps the kit. |
| 3 | Windows 98 and Me only: the WDM 1.20 supplement could not be replaced or recovered, and the installed one is kept in `System\WKW120.OLD`. Run Setup again, or remove the kit, before restarting. |
| 3010 | Silent Setup installed NDIS 6.20 successfully. Restart Windows before using it. |

A silent run shows no message; some parts also write theirs to `WINWDM-SETUP.LOG` in the temporary folder. On Windows NT 3.x and 4.0, read the exit code by running `SETUP.EXE` or `UNINST.EXE` directly from the batch file and testing `if errorlevel` after it: there `start /wait` leaves `ERRORLEVEL` as it was.

## The approximate WDM 6.00 option

Design records 0083 and 0086 describe this option.

On NT 3.1 to 4.0, enable the approximate WDM option on NT3 Setup's
Components page or DESKTOP Setup's Reported levels page, then select WDM
6.00. This level supplies some Windows 7 driver functions. DESKTOP sets
`WdmApproximate` to 2 in the kit's WDMHOST service and clears a remaining
effective `WdmMaxLevel`. NT3 Setup stages the choice for HOSTCTL to apply
when it creates the service. To change an independently registered host's
level, use `HOSTCTL wdm120 600`. See [Maximum reported levels](maximum-level.md).

On Windows 95, 98 and Me, select WDM 6.00 directly on the Reported levels
page. Setup sets `WdmApproximate` to 2 in the `[WINWDM]` section of
`SYSTEM.INI` on Windows 95, and in the kit's registry key on Windows 98
and Me.
On Windows 98 and Me the choice adds the 6.00 services and the version
calls answer Windows 7, while `IoIsWdmVersionAvailable` keeps the
system's answer (see the 98 and Me section below).
Both Windows 7 levels are opt-in choices. For network drivers, see
[NDIS 6.20](ndis.md#ndis-620-drivers-windows-7-network-drivers).

## The approximate WDM 1.20 option on NT

Wording approval for this section and option is recorded in roadmap question 566 (design record 0040, section 5.2).

Enable the approximate option on the NT3 Components page or the DESKTOP Reported levels page, then select WDM 1.20. Some services supplied under the option are limited. DESKTOP writes the opt-in to the new WDMHOST service. NT3 stages it with the ceilings for HOSTCTL to apply when creating the service. Use `HOSTCTL wdm120 on` or `HOSTCTL wdm120 off` to change it later.

On Windows 95, 98 and Me, Setup flushes its registry changes and checks the new boot registrations before offering a restart. A registry flush or read-back failure stops Setup. If Setup cannot confirm an own KMDF digest, the setup log names the registry value and reports the API error, registry type and byte count.
KITCHK's "KMDF registration missing" warning refers to the own KMDF registration created by Setup. If KITCHK reports this warning, "WKW120 registration missing" or "WKN51 registration missing", run Setup again. If the warning remains, remove and reinstall the kit. After a removal, KITCHK can report a missing registration until the restart that deletes the remaining files.

## The approximate WDM option on Windows 95

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 3.6).

Enable approximate WDM on the **Reported levels** page to choose WDM 1.05, 1.10 or 1.20. The 6.00 choice has its own approximate opt-in described above.

Ticked, setup writes the line `WdmApproximate=1` into the `[WINWDM]` section of `SYSTEM.INI`, beside `WdmMaxLevel`, and records `WdmApproximate` = 1 in the kit's own settings, the REG_DWORD of `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. Removing the kit takes the `SYSTEM.INI` entry out when that key records it, then removes the key. `WINWDM.386` reads the line when Windows starts; a change takes effect at the next start. You can also edit the line by hand in `SYSTEM.INI` (`HOSTCTL wdm120` and `HOSTCTL maxlevel` do not run on Windows 95; `HOSTCTL ndis6` does, for the NDIS 6.20 layer).

The option supplies three names that Windows 95 does not have as approximations: `ExSystemTimeToLocalTime` and `ExLocalTimeToSystemTime` take the system time as local time, and `ExIsProcessorFeaturePresent` does not test one processor feature. How it combines with the maximum reported level, and how to take the line out if a start fails, is in [maximum-level.md](maximum-level.md).

## The approximate WDM option on Windows 98 and Me

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 4.7).

DESKTOP offers two tiers of supplemental WDM services on Windows 98 First Edition, Second Edition and Me. With either option, `IoIsWdmVersionAvailable` gives the native answer: 1.00 on both editions of Windows 98 and 1.05 on Me. Drivers must probe the exports they need. A driver that requires 1.10, 1.20 or 6.00 through that call still refuses to load, as on the system without the supplement. A driver that uses the version helpers to choose a Windows 7 path can still take that path at option 2.

With either option selected, Setup installs the WDM supplement beside the system's own WDM (design records 0039, 0041 and 0042): `WKW120.VXD`, `WKW120.SYS`, the numbered detector images starting at `WKD00001.SYS`, the `WKDUSBD.SYS` class-library detector, and the staged `WKW1209.SYS` devnode probe, all in `SYSTEM\WKW120` under the Windows folder, the VxD loaded at every start from a key of its own, `StaticVxD` of `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WKW120`. It records that it placed them, the REG_DWORD `Wdm120Supplement` = 1, and the choice, `WdmApproximate` = 1 or 2, in the kit's own settings, `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. A supplement already there (the folder or the VxD's key) is left as found, and the option is not set. Removing the kit takes back the supplement it placed: the VxD's key at once, the files at the next start, since the VxD is loaded until then. Setup leaves each devnode on its current loader.

At every start the VxD uses detector images to identify missing names. It supplies its default WDM routines and the `MmHighestUserAddress` data export where absent. If `USBD_CreateConfigurationRequestEx` is absent and the native USB library exports the decorated spelling, it adds the undecorated spelling as an alias for that routine. With `WdmApproximate` set to 1 or 2, it adds the approximations for that tier and can supply a limited USB configuration request builder when both spellings are absent from the resident USB library.

Afterwards the choice is changed with the registry editor: set the REG_DWORD `WdmApproximate` of that key to 1 for the 1.20 services or 2 for the 6.00 services. Delete it or set it to 0 to turn the option off. Other values and types are ignored. A change takes effect at the next start. The export rules and failed-start recovery are described in [maximum-level.md](maximum-level.md).

### KMDF image metadata on Windows 98 and Me

Use the standalone `WKWDFX.EXE` from the source build for the
[9x framework procedure](../design/0084-kmdf-on-windows-9x.md#31-what-the-user-supplies-how-the-files-come-out-and-where-they-go).
See the [RTL8157 example](ndis.md#route-b-on-windows-98-se-and-me)
for the WDM and KMDF prerequisites for that USB Ethernet driver (a record of earlier readings: a USB Ethernet adapter is not read on Me on this release, and USB adapters with Windows 7 drivers do not work yet on 98 SE, see [Known limitations](known-limitations.md)).

On Windows 95, 98 and Me, WKWDFX records the folder containing the installed KMDF pair in the kit's settings key above as the binary value `KmdfFiles` (the ledger of record 0095: its version, the folder, and the installed and earlier digests of both files; the supplement still reads the older string form). It also records four REG_DWORD values from the files' PE32 headers. `KmdfLdrEntryRva` and `KmdfLdrImageSize` describe `wdfldr.sys`. `KmdfLibEntryRva` and `KmdfLibImageSize` describe `wdf01000.sys`. The supplement uses these values at startup to locate the mapped images. Missing or invalid metadata disables KMDF. If a WKWDFX install or remove was interrupted, its pending record (`KmdfPending`, record 0095) keeps KMDF off at every start until WKWDFX is run again and finishes or rolls back the operation. Run WKWDFX with the installed pair to write the values for an existing installation. WKWDFX removes the values when it removes the pair.

For Microsoft's pair on Windows NT, WKWDFX registers the library at `HKLM\System\CurrentControlSet\Services\Wdf01000\ImagePath`. Under `HKLM\System\CurrentControlSet\Control\WkWdf\Microsoft` it records the loader and library's PE32 entry RVAs, unrounded image sizes and 32-byte SHA-256 hashes, along with its ownership and recovery records. WDMHOST uses the service's directory for its loader fallback and checks both Microsoft images against the protected metadata. Setup calls WKWDFX to install and remove this registration. WKWDFX uses the System hive for NT recovery and refuses to proceed while an older NT transaction remains in the Software hive. To repair a complete legacy NT installation, run the current WKWDFX with the original trusted source and the same destination and owner (Setup uses `/OWNER=WdmKit` with its selected `/VERSION` and `/SOURCE`). The repair checks the service registration and existing files against the supplied pair and keeps the pre-existing files and backups as administrator-owned.

## The approximate WDM option on Windows 2000

Wording approval for this section and option is recorded in roadmap question 566 (design record 0042, section 4.7; design record 0039, section 3.2; design record 0050, section 4).

`DESKTOP\SETUP.EXE` offers WDM 1.20 and WDM 6.00 as opt-in levels on Windows 2000. Both use the WDM supplement `WKW120.SYS` and its loader stubs `WKW120L.SYS`, `WKW120U.SYS` and `WKW120A.SYS` in `System32\Drivers`. Setup refuses a fresh placement if any of those file names is occupied. It records the placement as REG_DWORD `Wdm120Supplement` = 2 under `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. The selected level is stored as REG_DWORD `WdmApproximate`, with 1 for WDM 1.20 and 2 for WDM 6.00.

Before it places the stubs, Setup puts Windows' own `USBD.SYS` into `System32\Drivers` if that folder has none (a Windows 2000 installed without USB hardware can lack it, and the `WKW120U.SYS` and `WKW120A.SYS` stubs import it). It takes the file from the Driver Cache with `expand.exe`: the cab of the installed service pack (`SP3.CAB`, `SP4.CAB`, and so on) first, then `DRIVER.CAB`. A `USBD.SYS` already there is never replaced, and Uninstall leaves the file, which is Windows' own. If Setup cannot place `USBD.SYS`, it warns and continues. The stubs that import it cannot load until Windows' own copy is in `System32\Drivers`, and HOSTCTL refuses to adopt a driver through `WKW120U.SYS`, `WKW120A.SYS`, `WKN51U.SYS` or `WKN51K.SYS` until it is; the refusal comes before HOSTCTL makes the service's private copy of the stub or writes any value, so nothing is left behind, and HOSTCTL exits with 3 (with 1 and a message when the lookup of the file itself fails). The private copy belongs to WDM 1.20 adoption; the NDIS 5.1 adoption uses its selected shared stub. The NDIS layer's Setup does the same before it places its stubs on Windows 2000; `WKN51U.SYS` and `WKN51K.SYS` import `USBD.SYS`. A Setup run over a kit that already has the stubs places it too.

Windows 2000 keeps its own WDM for every driver; only a driver you adopt is loaded through a stub, which binds the names the system lacks to the supplement's. After installing such a driver, adopt it by its service name:

```
HOSTCTL wdm120 adopt SERVICE
```

`HOSTCTL` is in the kit's `HOST` folder. It points the service at `WKW120A.SYS` for KS and USBD imports, `WKW120U.SYS` for USBD imports alone, or `WKW120L.SYS` for a driver without either module, through a copy of that stub made for this service alone (Windows 2000 loads one image file for one service only), named `WK`, the stub's letter and five hexadecimal digits, then `.SYS`, in `System32\Drivers`, keeping the service's own `ImagePath` in its `Parameters` key (`WkW120OriginalImagePath`), the driver's file name beside it (`WkW120Image`), the copy's name (`WkW120StubCopy`) and its identity (`WkW120StubCopyId`: its size and two content hashes); the driver's file stays as it is. A boot-start service, a service already adopted (by these stubs or the NDIS 5.1 ones, copies of either included), and a driver with an unsupported module combination are refused. The supported modules are `ntoskrnl.exe`, `hal.dll`, `usbd.sys` and `ks.sys`. The KS stub requires USBD and binds the adopted driver's KS imports as a group (design record 0050, section 4). On Windows 2000, `HOSTCTL wdm120 release SERVICE` restores the original service configuration and deletes the recorded copy if its fingerprint matches. It refuses, changing nothing, if the saved original path is missing or invalid, the saved driver name disagrees with it, or the live `ImagePath` no longer names the recorded copy or a loader stub for an older adoption. HOSTCTL reports a copy that was already gone and a copy it left in place (another file, one with no recorded identity or an identity that cannot be read, an unreadable file, or one that cannot be deleted). Before deleting a retained file by hand, verify that it is the kit's stub copy. When the identity cannot be read, release leaves `WkW120StubCopyId` in the service's `Parameters` key; delete that value by hand before adopting the service again. Stop the service before either operation (`net stop SERVICE`). Adoption and release hold the Service Control Manager's database lock and check that the service is stopped for private-copy changes. For a device driver, keep the device disabled or disconnected throughout the operation because Plug and Play can load the driver independently of the Service Control Manager. If the driver cannot be unloaded or starts again during boot, record its current `Start` value, set `Start` to `4` (or disable its device in Device Manager), and restart Windows before running `HOSTCTL wdm120 release SERVICE`. After a successful release, restore `Start` or re-enable the device. `HOSTCTL wdm120 inuse` lists the services still adopted. To use the stub of a newer kit, release each adopted service, remove the kit and install the newer one, then adopt each service again, so that its copy is made from the new stub.

On Windows XP and Server 2003, Setup stages the architecture-matched
`WKS600L.SYS` and `WKS600U.SYS` templates in the native `System32\Drivers`
directory (design record 0088, section 4.3). HOSTCTL uses L for drivers without
a `USBD.SYS` import and U for drivers with that import. It makes a private
`WKS600L_<service>.SYS` or `WKS600U_<service>.SYS` copy and records its SHA-256
in `WkW120StubCopyId`. Release verifies the recorded copy before restoring the
service and removing the copy. Older registrations using the fixed template
names can also be released. (Deferred with Vista support to a later release:
on Vista, HOSTCTL protects the native `WdfLdr` and `Wdf01000` services.)

`HOSTCTL wdm120 on` sets `WdmApproximate` to 1 and `HOSTCTL wdm120 off` removes it. `HOSTCTL wdm120 600` is the only HOSTCTL command that sets it to 2 (maintainers, question 750). Bare `HOSTCTL wdm120 adopt SERVICE` uses the configured level and leaves it unchanged. Setup and HOSTCTL write both the kit's SOFTWARE value and `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\WdmKit\WdmApproximate`. The stub reads SYSTEM first. `HOSTCTL wdm120` shows the configured value. On Windows 2000, restart after changing the level. On XP and Server 2003, the change takes effect the next time the adopted driver loads. Removing the kit first asks `HOSTCTL wdm120 inuse`: while a driver is still adopted, the kit and its stubs are kept, so release each adopted driver first; then, before anything else of the kit, the supplement and the stubs placed by the kit are deleted; one that cannot be deleted keeps the kit, to be removed again after the next start. While the kit is being installed or removed, `HOSTCTL wdm120 adopt` and `release` refuse, and while an adoption or a release is under way, setup leaves the stubs out and removing the kit stops and keeps it: each holds the key `HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy` while it works, one at a time; a second removal started meanwhile stops too. If one of them was cut off (by a power failure, say) and the key stayed, each of them stops with a message naming it; delete the key with the registry editor, then try again.

## Requirements and access after installation, by system

| Windows | What to have first |
|---|---|
| NT 3.1, 3.50, 3.51 with Program Manager (`NT3`) | An administrator account. |
| NT 4.0 (`NT3` with Program Manager, or `DESKTOP` with Explorer) | An administrator account. The starter `SETUP.EXE` always runs `DESKTOP\SETUP.EXE` here; with Program Manager, run `NT3\SETUP.EXE` yourself. |
| 95, 98, Me, 2000 with Explorer (`DESKTOP`) | On 2000, an administrator account. On Windows 95, restart Windows after Setup and before opening Info. Setup does not install Info on 98, Me and 2000. |
| 98 SE, Me, 2000 | Nothing more: the native WDM defaults need no RDC WinWDM components. The NDIS layer and the `WKN51` supplement are optional. The approximate WDM 1.20 option is optional too. |
| 98 First Edition | Nothing more: it runs WDM drivers natively through `NTKERN.VXD`. Setup offers the approximate WDM 1.20 option and the NDIS supplement with WPA, unticked in a silent or switch-driven run; a first interactive DESKTOP Setup ticks the NDIS supplement and WPA and starts at the highest levels ([The first window's defaults](#the-first-windows-defaults)). |
| Windows 3.x and the systems after Windows 2000 | Windows 3.x cannot run Setup. On Windows XP and Server 2003, including their x64 editions, the starter runs `DESKTOP\SETUP.EXE`, which installs the kit and then runs `DESKTOP\WPA\SETUP.EXE` when chosen. DESKTOP Setup offers NDIS 6.20 and the child offers the WPA supplicant. On Windows 2000, the starter routes `/NDISLEVEL=6.20` to the same child. On later systems the starter says so and does nothing. |

On Windows 95 and Windows NT 3.1 to 4.0 the WDM drivers of rdc-usb-windows need RDC WinWDM. Install rdc-winwdm first, then rdc-usb-windows.

See the [installer table](#install) for where to find Info and Uninstall.

## Download contents

There is no installation disk. The kit is one download:

| Download | What it holds |
|---|---|
| `rdc-winwdm-<version>.zip` | The programs only: the starter `SETUP.EXE`, the `NT3` and `DESKTOP` installers, the WPA supplicant installer (`DESKTOP\WPA\SETUP.EXE`), the driver host (`HOST\`), the own KMDF files and NT 3.x console helper (`KMDF\WKWDFX.EXE`), the optional class modules (`AUDIO\`, `USB\`), the SDK libraries, `KITCHK.EXE`, `INFCONV.EXE` and `INFCONVC.EXE`, the `SHA256SUMS` listing of its files and the licence notices ([The package](package.md)). |

- The source is this repository at the release's tag.
- [Releases](../../releases/) records what each release held.

## Setup options

What each Setup choice does, who needs it and where it is shown. Where two names are given, the first is on the earlier systems. Anything not shown on your system is not offered there. The Default column gives what NT3 Setup, a silent `SETUP.EXE /S` without switches and Setup run over an installed kit start from. On a first installation, DESKTOP Setup's window instead opens with every optional component it offers ticked and the highest levels chosen; see [The first window's defaults](#the-first-windows-defaults).

| Option (where shown) | What it does | Who needs it | Default | Shown on |
|---|---|---|---|---|
| **Allow approximate WDM 1.20 and 6.00** (NT3 Setup, components page) | Lets the WDM level choices include 1.20 and 6.00 services that are approximations of Windows XP and Windows 7 functions. | Drivers that import Windows XP or Windows 7 kernel functions. | Unticked | NT 3.1, 3.50, 3.51 and NT 4.0 with Program Manager |
| **NDIS layer (optional)**, **NDIS 5.0 layer (optional)**, or **NDIS 5.1 layer (optional)** | Installs the NDIS layer for newer NDIS 5 network adapter drivers (see [The NDIS layer](ndis.md)). On 98 SE, Me and 2000 it makes NDIS 5.1 selectable and installs the adoption tools; on 98 SE and Me it also installs the route B template. Outcomes in v1.3: on 98 SE converted network drivers do not work yet; on Me, WKN51 adoption works but no traffic has been shown, and route B works with adapters with Windows 7 drivers; on 2000, Setup adopts a named service. | Only a network adapter whose driver needs a newer NDIS than the system has. | Unticked | **NDIS layer** on 95, NT 3.x and NT 4.0; **NDIS 5.0 layer** on 98 First Edition; **NDIS 5.1 layer** on 2000; **NDIS layer** also on 98 Second Edition and Me, where it also carries the NDIS 6.20 route B template. Not shown on XP or Server 2003, which keep their own NDIS 5. |
| **KMDF framework (optional)** | Installs the framework that KMDF drivers run on (see [KMDF](wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111)). | Drivers built on the Kernel-Mode Driver Framework. | Ticked, the RDC framework; on 98 SE and Me ticked on a first interactive DESKTOP Setup, unticked otherwise ([The first window's defaults](#the-first-windows-defaults)) | NT 4.0, 2000, XP and Server 2003 (x86 and x64), 98 Second Edition and Me. Not shown on 95, 98 First Edition or NT 3.x. |
| **KMDF framework** page (route) | **RDC framework (KMDF 1.9 and 1.11), recommended** installs the kit's own framework, built from Microsoft's open-source framework code. **Microsoft's framework files (KMDF 1.9)** lays Microsoft's own files from the coinstaller Setup carries, and a page with Microsoft's licence terms follows. | Choose Microsoft's files only if you want Microsoft's framework; on NT 4.0 they need WDM 6.00, which Setup then selects. | RDC framework | NT 4.0 only. The other systems take the RDC framework without a page; on 98 SE and Me, ticking the component takes it. |
| **Reported levels**: **WDM level** | The WDM level drivers are told. Choose the lowest level your drivers can work with. 98 and Me keep the system's own level, and WDM 1.20 and 6.00 only add services. | Most drivers need no change. | The system's own level, or WDM 1.00 on 95 and 1.10 on NT 3.x/4.0 | All systems |
| **Enable approximate WDM** | Switches on the WDM 1.20 and 6.00 choices that are approximations. | Drivers that need Windows XP or Windows 7 kernel functions. | Unticked | **Reported levels** page of DESKTOP Setup on NT 4.0 (NT 3.x has the box above). On 95, 98 and Me the choices are radio buttons: **Report WDM 1.20 (approximate)** and **Report WDM 6.00 (approximate)** (98 and Me: **Add WDM 1.20 services (approximate)**, **Add WDM 6.00 services (approximate)**). On 2000, XP and Server 2003, **WDM 6.00 (Windows 7)** is a plain choice. |
| **Reported levels**: **NDIS level** | **NDIS 5.0**, **NDIS 5.1** or **NDIS 6.20 (Windows 7)**: the NDIS level drivers are told. Choose the lowest your drivers can work with. | Windows 7 network drivers need NDIS 6.20. | NDIS 5.1 on 95 and NT 3.x/4.0; 5.0 on 98 SE, Me and 2000; the system's own on XP and Server 2003 | 95, NT 3.x/4.0, 98 FE, 98 SE, Me and 2000, once the NDIS layer is ticked. On 95 and NT 3.x/4.0, this group also offers NDIS 6.20. |
| **Service to adopt (optional)** | The installed network driver's service name; Setup adopts it with the NDIS layer. | A first Windows 2000 install that selects NDIS 5.1 and adopts an adapter then. | Empty | 2000 |
| **WPA and WPA2 for Wi-Fi** | Installs the Wi-Fi supplicant, with [Wireless networks](wireless.md). | Wi-Fi adapters. | Unticked (ticked when Setup runs again over an installed supplicant, with `/WPA`, or on a first interactive DESKTOP Setup without switches, wherever it is enabled) | **Reported levels** page, below the NDIS level group, wherever the supplicant is offered: 95, NT 3.x/4.0, 98 FE, 98 SE, Me, 2000, XP and Server 2003. It needs the NDIS layer on 95 and NT 3.x/4.0, and the WKN50F supplement on 98 FE. |
| **NDIS 6.20 (Windows 7)** (DESKTOP or child Setup) | Installs the NDIS 6.20 layer for Windows 7 network drivers on 2000, XP and Server 2003 (see [NDIS 6.20 drivers on Windows 2000, XP and Server 2003](ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003)). Convert the driver with RDC INF Converter. On XP and Server 2003 x86, DESKTOP Setup provides the kit's native KMDF pair and WkWdf01000 service. | Windows 7 network drivers, including USB Wi-Fi. | Unticked on a first install | On Windows 2000, on the components page of `DESKTOP\WPA\SETUP.EXE`. On XP and Server 2003 (x86 and x64), on DESKTOP Setup's NDIS 6.20 page after choosing Wi-Fi. |
| **RDC INF Converter** | Installs `INFCONV.EXE` and `INFCONVC.EXE` and a Start menu item (see [RDC INF Converter](inf-converter.md)). | Anyone installing a newer driver on older Windows. | Always installed | All systems |
| **RDC WinWDM Info** | Installs the diagnostic window that shows the active WDM target. | Checking the driver. | Always installed | 95, NT 3.x and NT 4.0 |

On 32-bit Windows XP and Server 2003, choosing NDIS 6.20 in DESKTOP Setup leaves out the kit's own KMDF component. Setup places the kit's `WDFLDR.SYS` and `WDF01000.SYS` in `System32\Drivers` and registers `WkWdf01000`. It reuses matching files and registration, and refuses a different pair or conflicting registration. Uninstall removes the items Setup placed when the NDIS 6.20 layer is gone and the framework is no longer in use. If the kit's own KMDF is already installed, run DESKTOP Setup, untick KMDF or use `/REMOVE-KMDF`, restart Windows, then run Setup again. On XP x64 and Server 2003 x64, choosing NDIS 6.20 selects the kit's own KMDF.

On Windows 2000, run `DESKTOP\WPA\SETUP.EXE` separately to choose NDIS 6.20. The default DESKTOP installation includes the kit's own KMDF, so the child Setup refuses NDIS 6.20 while it is installed. Run DESKTOP Setup, untick KMDF or use `/REMOVE-KMDF`, restart Windows, then run the child again. Windows 2000 uses the same framework pair and service in Windows' standard location. Follow the [NDIS guide](ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003) to put them in place.

On Windows 95, 98 and Me, the **RDC WinWDM** group goes in the user's Start menu (`C:\WINDOWS\Start Menu\Programs\RDC WinWDM`). On NT 4.0 and later systems with Explorer, including Windows 2000, it goes in the All Users Start menu. The Program Manager installer uses a Program Manager group.

## Notes by system

| Windows | What to do |
|---|---|
| NT 3.1 to 3.51 | Setup opens `NT3\SETUP.EXE`. Add hosted adapters from the installed `NDIS` folder. |
| NT 4.0 | Setup opens `DESKTOP\SETUP.EXE` with Explorer. With Program Manager, run `NT3\SETUP.EXE` directly. Add hosted adapters from the installed `NDIS` folder. |
| 95, 98 and Me | Setup opens `DESKTOP\SETUP.EXE`. Compatible adapters installed with a converted INF can be adopted during Found New Hardware on Windows 95, 98 SE and Me; after a Device Manager install on Me, adoption is a separate step (**Adopt network adapters**); on 98 SE adoption is reference only, with release and removal kept for recovery; on 98 SE, adapters with converted network drivers do not work yet in v1.3 ([Known limitations](known-limitations.md)). |
| 2000 | Use `DESKTOP\SETUP.EXE` for the WDM supplement. Use `DESKTOP\WPA\SETUP.EXE` for the separate NDIS 6.20 component. |
| XP and Server 2003 (x86 and x64) | The top-level Setup starts `DESKTOP\SETUP.EXE`, which installs the kit and then runs `DESKTOP\WPA\SETUP.EXE` for NDIS 6.20 and the supplicant when you choose it. |

To uninstall, remove hosted adapters in Windows network settings first. In Program Manager, run **Uninstall** from the **RDC WinWDM** group. In Explorer, use **Add/Remove Programs** in Control Panel. Follow the [steps for removing the NDIS layer](ndis.md#removing-it) for your system.
