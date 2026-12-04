# WINWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

WINWDM brings a source-compatible subset of the Windows Driver Model (WDM) to legacy x86 Windows. It runs on Windows 95 and Windows NT 3.1 to 4.0, and through optional supplements on Windows 98 Second Edition, Me and 2000. The same driver source builds for the Windows Virtual Machine Manager (VMM) and the NT I/O Manager. It is released as rdc-winwdm 1.2.

On NT 3.1 to 4.0 a driver host loads unchanged WDM driver binaries that the system's own loader rejects. An optional NDIS layer runs NDIS 5 network drivers beside each system's own NDIS. An optional WPA and WPA2 supplicant joins Wi-Fi networks through it.

Supported:

- **WDM levels:**
  - DESKTOP and NT3 Setup default to the fully supported level.
  - Setup offers a separate opt-in for approximate WDM **1.20 (Windows XP)**.
  - The floor a release must complete is WDM 1.0. The target is WDM 1.20, with 1.10 first (maintainers: "1.20 (XP) target, 1.10 first (Recommended)").
  - A host reports a level only once that level is implemented on it.
- **Source library:**
  - 26 RTL bitmap routines, six cancel-safe queue routines, four remove-lock operations and IRP reuse.
  - A software driver with a buffered control device, an attached filter, and a PCI function-driver example with local PnP and power dispatch.
- **Two backends:**
  - NT: a native x86 PE driver (`WINWDM.SYS`).
  - Enhanced mode: the same function-driver source linked into a Windows VxD (`WINWDM.386`). The current Win9x installer uses the VxD backend.
- **WDM driver host on NT 3.1 to 4.0:**
  - `WDMHOST.SYS` with its own PortCls and Kernel Streaming, `HOSTCTL.EXE` and the WinMM wave driver `WDMWAVE.DLL`.
  - Hosted USB drivers through WINUSB's NT driver.
- **NDIS:**
  - An NDIS 5 miniport host (`WKNDIS.SYS`) beside the system's own NDIS on Windows 95 and NT 3.1 to 4.0, installed only when ticked.
  - A translator for each system's NDIS: `WKNDIS95.SYS`, `WKNDIS3.SYS` and `WKNDIS31.SYS`.
  - It reports NDIS 5.1, the target (maintainers: "5.1 (XP) target, 5.0 first (Recommended)"), or 5.0 when capped.
  - On Windows 98 Second Edition, Me and 2000 an optional `WKN51` layer gives compatible NDIS 5.1 miniports a limited set of the functions the system's own NDIS 5.0 lacks.
  - There the system and the routed miniport report 5.0, unless a driver is set to report 5.1.
- **WPA and WPA2:**
  - An optional supplicant for the Wi-Fi adapters the NDIS layer hosts (maintainers: "Plan it now"). It is offered only with NDIS and never ticked for you.
  - It joins WPA-PSK, WPA2-PSK, open and WEP networks. A WPA3 transition-mode network is joined over WPA2. A WPA3-only network cannot be joined.
  - On Windows 95 and NT 3.1 to 4.0 it works through the NDIS layer. On Windows 98, Me and 2000 it uses a protocol of its own (`WKNWPA.VXD`, `WKNWPAP.SYS`).
  - It runs as a service on the NT family and as one program before logon on Windows 9x ([docs/using/wireless.md](docs/using/wireless.md)).
- **Installers:** a wizard for each of `NT3` (NT 3.1 to 4.0 with Program Manager) and `DESKTOP` (Windows 95, 98, Me, NT 4.0 and 2000 with Explorer).

The experimental Windows 3.1 and Windows for Workgroups 3.11 hosts and their WIN3 installer return in release 3.

How it fits with the other RDC repositories:

- WINWDM is the base the older systems of rdc-usb-windows run its WDM drivers on.
- On Windows 95 and Windows NT 3.1 to 4.0, install rdc-winwdm first, then rdc-usb-windows.
- Windows 3.x in 386 enhanced mode is carried by rdc-usb-dos's own driver.
- This project depends on none of the RDC USB repositories, and nothing of theirs is copied in.
- The repository is at the imported WINWDM 1.1-pre tree plus the work its roadmap records (`releases/` says what each release held).

Which release holds what:

- RDC USB release 1 ships rdc-usb-core, rdc-usb-windows and rdc-usb-function-drivers for:
  - Windows 98 Second Edition and later supported systems, including Windows Me, Windows 2000 and Windows XP.
  - 32-bit Windows Server 2003, and the 32-bit editions of Windows Vista, 7, 8, 8.1 and 10.
  - Every x64 target the kit supports, including Windows XP x64 and Windows Server 2003 x64.
- Release 2 holds Windows 98 First Edition, Windows 95 retail and OSR2, Windows NT 3.1, 3.50, 3.51 and 4.0, and all of WINWDM.
- Windows 98 First Edition USB support uses native WDM.
- USB disk boot for First Edition and its WINWDM NDIS 5 support also belong to release 2.

The WDM reference and its limits:

- The reference is `wdm.h` from Microsoft.Windows.WDK.x64 **10.0.28000.2526**, which declares WDM major **6**, minor **0** ([Microsoft WDK package](https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.28000.2526)).
- Windows 98 First Edition and Second Edition already provide native WDM 1.00.
- Windows 98 First Edition loads WDM drivers through `NTKERN.VXD` without requiring WINWDM (maintainers: "Don't require it (Recommended)"). Its optional WINWDM NDIS 5 supplement belongs to release 2.
- Independent hardware drivers may need interrupts, DMA, memory management, bus and class drivers, system-wide Plug and Play and power coordination, or more kernel APIs.
- Full WDM 6.0 compatibility remains open.
- Loading independent, unmodified manufacturer WDM binaries on the requested legacy systems remains a release requirement.
- Microsoft's table of native WDM versions: [IoIsWdmVersionAvailable](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable).

This project is developed with AI assistance, so bugs are not unexpected. Please [report them](#reporting-a-bug).

**Contents:** [What works on which Windows](#what-works-on-which-windows) - [Installation Steps](#installation-steps) ([Downloads](#downloads), [Requirements](#requirements), [SETUP.EXE](#install-with-setupexe), [by hand](docs/using/install.md)) - [Using it](#using-it) - [Tested on](#tested-on) - [The package](#the-package) - [Reporting a bug](#reporting-a-bug) - [Known limitations](#known-limitationsissues) - [Approximate APIs](#approximate-apis) - [The WDM driver host](#the-wdm-driver-host-on-native-nt) - [The source interface](#the-source-interface) - [Building](#toolchain-and-building) - [Repository Layout](#repository-layout) - [Documentation](#documentation) - [AI usage](#ai-usage) - [Credits](#credits) - [Licensing](#licensing-and-provenance)

Pages of the installers in guests, each image 640 by 480. Click an image for the full size. The wording differs by system and installer. The install steps are in [docs/using/install.md](docs/using/install.md) and the adapter steps in [docs/using/ndis.md](docs/using/ndis.md).

<table>
<tr>
<td align="center"><a href="docs/images/install/nt31-1-welcome.png"><img src="docs/images/install/nt31-1-welcome.png" width="300" alt="NT 3.1 welcome page"></a><br>NT 3.1 (NT3 Setup): Welcome</td>
<td align="center"><a href="docs/images/install/nt31-2-components.png"><img src="docs/images/install/nt31-2-components.png" width="300" alt="NT 3.1 components page"></a><br>NT 3.1 (NT3 Setup): Choose components, all three optional boxes ticked</td>
<td align="center"><a href="docs/images/install/nt31-3-levels.png"><img src="docs/images/install/nt31-3-levels.png" width="300" alt="NT 3.1 reported levels page"></a><br>NT 3.1 (NT3 Setup): Reported levels</td>
</tr>
<tr>
<td align="center"><a href="docs/images/install/nt31-4-adapter-message.png"><img src="docs/images/install/nt31-4-adapter-message.png" width="300" alt="NT 3.1 hosted adapter message"></a><br>NT 3.1 (NT3 Setup): Message shown after the NDIS layer is installed</td>
<td align="center"><a href="docs/images/install/nt31-5-complete.png"><img src="docs/images/install/nt31-5-complete.png" width="300" alt="NT 3.1 setup complete page"></a><br>NT 3.1 (NT3 Setup): Setup complete</td>
<td></td>
</tr>
<tr>
<td align="center"><a href="docs/images/install/nt40-1-welcome.png"><img src="docs/images/install/nt40-1-welcome.png" width="300" alt="NT 4.0 welcome page"></a><br>NT 4.0 (DESKTOP Setup, Explorer): Welcome</td>
<td align="center"><a href="docs/images/install/nt40-2-components.png"><img src="docs/images/install/nt40-2-components.png" width="300" alt="NT 4.0 components page"></a><br>NT 4.0 (DESKTOP Setup, Explorer): Choose components</td>
<td align="center"><a href="docs/images/install/nt40-3-levels.png"><img src="docs/images/install/nt40-3-levels.png" width="300" alt="NT 4.0 reported levels page"></a><br>NT 4.0 (DESKTOP Setup, Explorer): Reported levels</td>
</tr>
<tr>
<td align="center"><a href="docs/images/install/nt40-4-installing.png"><img src="docs/images/install/nt40-4-installing.png" width="300" alt="NT 4.0 installing page"></a><br>NT 4.0 (DESKTOP Setup, Explorer): Installing</td>
<td align="center"><a href="docs/images/install/nt40-5-adapter-message.png"><img src="docs/images/install/nt40-5-adapter-message.png" width="300" alt="NT 4.0 hosted adapter message"></a><br>NT 4.0 (DESKTOP Setup, Explorer): Hosted adapter message box</td>
<td align="center"><a href="docs/images/install/nt40-6-info.png"><img src="docs/images/install/nt40-6-info.png" width="300" alt="NT 4.0 WINWDM Info"></a><br>NT 4.0 (DESKTOP Setup, Explorer): WINWDM Info</td>
</tr>
<tr>
<td align="center"><a href="docs/images/install/win95-1-welcome.png"><img src="docs/images/install/win95-1-welcome.png" width="300" alt="Windows 95 welcome page"></a><br>Windows 95 (DESKTOP Setup): Welcome</td>
<td align="center"><a href="docs/images/install/win95-2-components.png"><img src="docs/images/install/win95-2-components.png" width="300" alt="Windows 95 components page"></a><br>Windows 95 (DESKTOP Setup): Choose components</td>
<td align="center"><a href="docs/images/install/win95-3-levels.png"><img src="docs/images/install/win95-3-levels.png" width="300" alt="Windows 95 reported levels page"></a><br>Windows 95 (DESKTOP Setup): Reported levels</td>
</tr>
<tr>
<td align="center"><a href="docs/images/install/win95-4-adapter-message.png"><img src="docs/images/install/win95-4-adapter-message.png" width="300" alt="Windows 95 hosted adapter message"></a><br>Windows 95 (DESKTOP Setup): Hosted adapter message box</td>
<td align="center"><a href="docs/images/install/win95-5-finish.png"><img src="docs/images/install/win95-5-finish.png" width="300" alt="Windows 95 finish page"></a><br>Windows 95 (DESKTOP Setup): Finish</td>
<td align="center"><a href="docs/images/install/win95-6-info.png"><img src="docs/images/install/win95-6-info.png" width="300" alt="Windows 95 WINWDM Info"></a><br>Windows 95 (DESKTOP Setup): WINWDM Info</td>
</tr>
</table>

## What works on which Windows

Each table lists, for each Windows release in its rows, the level the system shipped with, the level rdc-winwdm makes available there, and the level recommended.

- A level marked (supplement) is given to drivers beside the system's own NDIS, which goes on reporting its own level.
- The target is WDM 1.20 and NDIS 5.1, the level of Windows XP.
- By default the later-release kit reports WDM 1.10 on Windows NT 3.1 to 4.0 and 1.0 on Windows 95.
- It reports approximate WDM 1.20 on both when the user chooses it in Setup.
- It reports NDIS 5.1 on Windows 95 and NT 3.1 to 4.0.
- It loads NDIS 5.1 drivers beside the own NDIS of Windows 98 Second Edition, Me and 2000.
- Names that are only partly provided are counted in [Approximate APIs](#approximate-apis).

### WDM levels

| Windows | Native | Makes available | Recommended | Note |
| --- | --- | --- | --- | --- |
| Windows 95 RTM (later release) | none | 1.0 (1.20 by option) | 1.0 | reports 1.0; approximate 1.20 by the user's choice |
| Windows 95 OSR2 (later release) | none | 1.0 (1.20 by option) | 1.0 | reports 1.0; approximate 1.20 by the user's choice |
| Windows NT 3.1 | none | 1.10 (1.20 by option) | 1.10 | reports 1.10; approximate 1.20 by the user's choice |
| Windows NT 3.5 | none | 1.10 (1.20 by option) | 1.10 | reports 1.10; approximate 1.20 by the user's choice |
| Windows NT 3.51 | none | 1.10 (1.20 by option) | 1.10 | reports 1.10; approximate 1.20 by the user's choice |
| Windows NT 4.0 | none | 1.10 (1.20 by option) | 1.10 | reports 1.10; approximate 1.20 by the user's choice |
| Windows 98 first edition | 1.00 | none | 1.00 | WDM not needed; NDIS 5.0 supplement in release 2 |
| Windows 98 Second Edition | 1.00 | none | 1.00 | WDM not needed; optional NDIS 5.1 supplement (WKN51) and WPA |
| Windows Millennium Edition | 1.05 | none | 1.05 | WDM not needed; optional NDIS 5.1 supplement (WKN51) and WPA |
| Windows 2000 | 1.10 | 1.20 for adopted drivers, by option | 1.10 | WINWDM not required; other drivers see native 1.10 |
| Windows XP | 1.20 | none | 1.20 | reference only; not in scope |

Native versions: Microsoft, IoIsWdmVersionAvailable (wdm.h), https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable

- On Windows 95 and Windows NT 3.1 to 4.0 there is no WDM of the system's own, so rdc-winwdm is the provider.
  - A host reports a level only once it is implemented.
  - Windows 95 gets 1.0 through `WINWDM.386`. NT gets 1.10 through `WDMHOST.SYS` (design record 0006).
- Windows 98 first edition and later carry WDM of their own and are not in scope. WINWDM's WDM layer is not needed there (maintainers: "Don't require it (Recommended)").
  - On Windows 98 Second Edition, Me and 2000, Setup can still add the optional NDIS layer and WPA, keeping the native WDM level.
- WDM 1.20 is reported by the user's choice, with approximations where a service is not exact:
  - on Windows 95 and NT 3.1 to 4.0;
  - on Windows 2000, to the drivers adopted through its loader stubs.
- On Windows 98, 98 Second Edition and Millennium Edition, Setup shows WDM 1.20 as unavailable. Those systems report their own level: 1.0, 1.0 and 1.05.
- On Windows 3.x, WDM 1.20 is release 3 (roadmap task 1.5 and the release 3 decision in `docs/roadmap-release-2.md`).

### NDIS levels

| Windows | Native | Makes available | Recommended | Note |
| --- | --- | --- | --- | --- |
| Windows 95 RTM (later release) | 3.1 | 5.1 | 5.1 | NDIS 5 host beside the system's NDIS |
| Windows 95 OSR2 (later release) | 4.0 | 5.1 | 5.1 | NDIS 5 host beside the system's NDIS |
| Windows NT 3.1 | 3.0 | 5.1 | 5.1 | NDIS 5 host beside the system's NDIS |
| Windows NT 3.5 | 3.0 | 5.1 | 5.1 | NDIS 5 host beside the system's NDIS |
| Windows NT 3.51 | 3.0 | 5.1 | 5.1 | NDIS 5 host beside the system's NDIS |
| Windows NT 4.0 | 4.0 | 5.1 | 5.1 | NDIS 5 host beside the system's NDIS; 4.1 from Service Pack 3 |
| Windows 98 first edition | 4.1 | none | native | WDM not needed; NDIS 5.0 supplement in release 2 |
| Windows 98 Second Edition | 5.0 | 5.1 (supplement) | 5.0 | optional WKN51 supplement beside the system's NDIS; see [issue 0006](docs/issues/0006-win98-ndis51-cold-boot-problem-02.md) |
| Windows Millennium Edition | 5.0 | 5.1 (supplement) | 5.0 | optional WKN51 supplement beside the system's NDIS; see [issue 0006](docs/issues/0006-win98-ndis51-cold-boot-problem-02.md) |
| Windows 2000 | 5.0 | 5.1 | 5.0 | an NDIS 5.1 driver loaded through the layer's loader |
| Windows XP | 5.1 | none | 5.1 | reference only; not in scope |

Native versions: Microsoft, NDIS versions overview, https://learn.microsoft.com/en-us/windows-hardware/drivers/network/overview-of-ndis-versions

How NDIS 5 is given beside the system's own NDIS (WINWDM is optional on 98 and later):

| Windows | How |
| --- | --- |
| 95, NT 3.1 to 4.0 | `WKNDIS.SYS` hosts NDIS 5 miniports beside the system's NDIS. It reports NDIS 5.1, the target (maintainers: "5.1 (XP) target, 5.0 first (Recommended)"; design record 0043). |
| 98 SE, Me, 2000 | These carry NDIS 5.0 of their own. A Windows XP driver that registers NDIS 5.1 is given the 5.1 functions beside it (design record 0044, roadmap task 6.10). |
| 2000 | Through the layer's loader: `WKN51.SYS`, `WKN51U.SYS` or `WKN51K.SYS`. `HOSTCTL ndis51 adopt` puts it under the driver's service ([docs/using/ndis.md](docs/using/ndis.md)). |
| 98 SE, Me | Through the `WKN51` supplement's `WKN51.VXD` and its routed stubs. Setup places them with the NDIS layer, and `HOSTCTL ndis51 adopt` binds them to the adapter. The system keeps reporting its own NDIS 5.0. |
| 98 First Edition | A separate WINWDM NDIS 5.0 supplement, for release 2. |

- The cold-start Problem 02 of a USB NDIS 5.1 adapter behind the supplement is fixed on 98 Second Edition and Me. That is confirmed on an emulator only.
- 98 First Edition is not closed by that fix ([issue 0006](docs/issues/0006-win98-ndis51-cold-boot-problem-02.md)).

Approximate names, which WINWDM gives only in part, are tabulated in [Approximate APIs](#approximate-apis).

## Installation Steps

Wording approval for the installer summary and the NT 4.0 Program Manager installation and removal is recorded in roadmap question 566.

### Downloads

There is no installation disk. The kit is one download:

| Download | What it holds |
|---|---|
| `rdc-winwdm-1.2.zip` | The programs only: the starter `SETUP.EXE`, the `NT3` and `DESKTOP` installers, the driver host (`HOST\`), the optional class modules (`AUDIO\`, `USB\`), the SDK libraries, `KITCHK.EXE`, the `SHA256SUMS` listing of its files and the licence notices ([The package](#the-package)). |

- The source is this repository at the release's tag.
- The same files as the zip are tracked in [releases/rdc-winwdm-1.2/](releases/rdc-winwdm-1.2/).
- [releases](releases/) records what each release held.

### Requirements

| Windows | What to have first |
|---|---|
| NT 3.1, 3.50, 3.51 with Program Manager (`NT3`) | An administrator account. |
| NT 4.0 (`NT3` with Program Manager, or `DESKTOP` with Explorer) | An administrator account. The starter `SETUP.EXE` always runs `DESKTOP\SETUP.EXE` here; with Program Manager, run `NT3\SETUP.EXE` yourself. |
| 95 (later release), 98, Me, 2000 with Explorer (`DESKTOP`) | On 2000, an administrator account. On Windows 9x, restart Windows after Setup and before opening Info. |
| 98 SE, Me, 2000 | Nothing more: the native WDM defaults need no WINWDM components. The NDIS layer and the `WKN51` supplement are optional. On 2000 only, the WDM 1.20 supplement is optional too. Setup shows WDM 1.20 as unavailable on 98 and Me. |
| 98 First Edition | Not required: it runs WDM drivers natively through `NTKERN.VXD`. |
| Windows 3.x and the systems after Windows 2000 | Windows 3.x cannot run Setup. The systems after Windows 2000 are not installed by it: the starter says so and does nothing. |

On Windows 95 and Windows NT 3.1 to 4.0 the WDM drivers of rdc-usb-windows need WINWDM. Install rdc-winwdm first, then rdc-usb-windows.

### Install with SETUP.EXE

You can also install by hand. [Installing WINWDM](docs/using/install.md) has the platform limits, the unattended switches and the manual steps.

1. Unzip the whole package, keeping its folders together. You may unzip it elsewhere and copy it, folders together, by any medium or network share.
2. Run `SETUP.EXE` at the top of the package. It starts the installer for your system from the folder it sits in, `DESKTOP\SETUP.EXE` or `NT3\SETUP.EXE`. On NT 3.1, 3.50 and 3.51 it starts `NT3`. On NT 4.0 it starts `DESKTOP`, so with Program Manager run `NT3\SETUP.EXE` yourself (see the table below).
3. The starter passes its command line through, so `SETUP.EXE /S /NDIS` works from the top. It tells you plainly when the system is one the kit does not install on. You may run the folder's own installer directly instead.
4. Choose the reported WDM and NDIS levels in DESKTOP or NT3 Setup. On Windows 98, Me and 2000 the native defaults need no WINWDM components.

| Windows guest | Installer to run | Access after installation |
| --- | --- | --- |
| Windows NT 3.1, 3.50 or 3.51 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the WINWDM group for Info and Uninstall. |
| Windows NT 4.0 with Program Manager (`NT3`) | `NT3\SETUP.EXE` | Open the WINWDM group for Info. To remove the kit, run Uninstall from the group or select WINWDM in Control Panel's Add/Remove Programs. |
| Windows 95 (later release), 98, Me, NT 4.0 or 2000 with Explorer (`DESKTOP`) | `DESKTOP\SETUP.EXE` | On 95 and NT 4.0, open WINWDM Info on the desktop. Remove installed components through Control Panel, Add/Remove Programs. |

The NDIS layer and the supplicant:

- On Windows 95 and Windows NT 3.1 to 4.0, `NT3\SETUP.EXE` and `DESKTOP\SETUP.EXE` also offer the NDIS layer. It is not selected by default. `SETUP.EXE /S /NDIS` selects it on Explorer guests.
- The WPA and WPA2 supplicant is a further box under the NDIS layer, also unticked (`/S /NDIS /WPA`). On Windows 98, Me and 2000 its protocol is added through the network settings.
- When the NDIS layer is installed on Windows NT 3.1 to 4.0 and Windows 95, Setup shows a message box. It tells you which folder to give the system when you add the hosted network adapter (see the screenshots above).
- After installing the layer, add each network adapter from the `NDIS` folder inside the folder the kit was installed to, as [docs/using/ndis.md](docs/using/ndis.md) describes.
- The wizard's pages and the rest of the install text, including the memory each target reserves, are in [docs/using/install.md](docs/using/install.md).

To uninstall, first remove each WINWDM network adapter from the network settings if the NDIS layer was installed ([docs/using/ndis.md](docs/using/ndis.md)). Then follow the removal steps for your installer in the table above.

## Using it

- WINWDM Info shows the active kernel's selection, with a **Refresh** button for another live request. It lists the drivers and the driver host's devices and log.
- To load an original x86 `.SYS` on native NT, open **WINWDM Info -> Drivers -> Load SYS**. Or run `INFO.EXE /load "C:\DRIVERS\EXAMPLE.SYS"` (and `/unload`) with driver-management privileges.
  - The registration is demand-start.
  - The image must be acceptable to that NT loader, with its dependencies present.
  - [docs/using/install.md](docs/using/install.md) has the details.
- To join a Wi-Fi network through a hosted adapter, use the supplicant's Wireless networks window ([docs/using/wireless.md](docs/using/wireless.md)).
- To lower the WDM or NDIS level a part reports, see [docs/using/maximum-level.md](docs/using/maximum-level.md).
- The NT host reads the [driver host registry keys](docs/using/wdmhost-keys.md).
- A Win32 program on Windows 95 reaches a hosted driver through [the VMM gateway](docs/using/vmm-gateway.md).
- To host unchanged WDM drivers on NT 3.1 to 4.0, see [The WDM driver host](#the-wdm-driver-host-on-native-nt).

## Tested on

Every guest reading of WINWDM recorded so far is an emulator reading, on QEMU. A reading is called single unless its record says more. The records name each job, system and result, and what is still owed. The ones the 1.2 kit rests on:

| System (QEMU guest) | What was read | Record |
|---|---|---|
| Windows 95 retail and OSR2 | Setup, Info and Uninstall (with cleanup caveats); `WINWDM.386` loading unchanged drivers; USB class stack (keyboard, storage, serial), standby and shutdown; NDIS hosting (the NDIS records say which edition and NDIS version); level caps | [Later-release reading matrix](docs/testing/release-1-readings.md), [guest readings](docs/testing/release-1-guest-readings.md), [Windows 95 USB readings](docs/testing/w95usb-readings.md), [NDIS final-round readings](docs/testing/ndis-final-round-readings.md) |
| Windows NT 3.1, 3.50, 3.51 and 4.0 | `NT3` Setup and Uninstall (partly: the NT 4.0 cycle is owed); the driver host with child devices, removal and restart; WDM 1.10 surface; level caps; audio playback and capture through `WDMWAVE.DLL` (3.50, 3.51); NDIS hosting (the NDIS records say which version) | the same records, and [driver host bus drivers](docs/testing/wdmhost-bus-drivers.md), [WDM 1.10 surface](docs/testing/wdm-110-surface.md) |
| Windows 98 First Edition, Second Edition and Me | Desktop Setup with the WDM 1.20 option off and on, read on earlier Setup builds (current Setup greys the option out on all three) | [Later-release reading matrix](docs/testing/release-1-readings.md) |
| Windows 98 Second Edition and Me | The NDIS 5.1 supplement and its cold-start fix (First Edition is not closed by it) | [issue 0006](docs/issues/0006-win98-ndis51-cold-boot-problem-02.md) |
| Windows 2000 RTM and SP4 | Adoption of drivers into the WDM 1.20 supplement; vendor KMDF NDIS drivers through the stub loader | [Later-release reading matrix](docs/testing/release-1-readings.md), [KMDF on Windows 2000](docs/testing/kmdf-2000-readings.md) |

- Some NDIS readings used a real USB adapter passed through to QEMU; the records say which.
- What is partial or still owed is in [Later-release coverage gaps](docs/testing/untested-later-release.md).
- The imported tree's own results are in [docs/testing/readme-results.md](docs/testing/readme-results.md) and [src/qa/RESULTS.md](src/qa/RESULTS.md).
- Operating system images and vendor driver packages are supplied separately by the tester.

## The package

`rdc-winwdm-1.2.zip` holds these at its root. The same files are in [releases/rdc-winwdm-1.2/](releases/rdc-winwdm-1.2/), each with its size and SHA-256 in [its record](releases/rdc-winwdm-1.2.md).

| Path | Contents |
|---|---|
| `SETUP.EXE` | The starter: run this one. It starts `NT3\SETUP.EXE` or `DESKTOP\SETUP.EXE` for the system it runs on |
| `DESKTOP\SETUP.EXE` | The installer for Windows 95, 98, Me, NT 4.0 and 2000 with Explorer (an NSIS program; the only file in its folder) |
| `NT3\` | The installer for NT 3.1 to 4.0 with Program Manager: `SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` and `OEMSETUP.INF` |
| `NT3\` (kernel images) | `W100.SYS`, `W105.SYS`, `W110.SYS` and `W120.SYS`, one for each reported level |
| `NT3\` (NDIS) | The NDIS host `WKNDIS.SYS` and the translators `WKNDIS3.SYS` and `WKNDIS31.SYS` |
| `NT3\` (supplicant) | `WKWPA.EXE` and its service `WKWPASVC.EXE` |
| `HOST\` | The WDM driver host for NT 3.1 to 4.0: `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `STREAM.SYS` and the test program `WAVETEST.EXE` |
| `AUDIO\` | The optional class modules `PORTCLS.SYS` and `KS.SYS` for native NT |
| `USB\` | The optional class module `USBD.SYS` for native NT |
| `WIN95\` | `WDMWAV16.DRV` and `WDMWAV16.INF`, the Win16 wave driver for hosted Kernel Streaming pins |
| `FEAUDIO\` | `QEMUAUD.INF`, an optional INF for USB audio on Windows 98 First Edition, matching VID 46F4 and PID 0002 |
| `winwdm.lib`, `winwdm-vmm.lib` | The SDK libraries for a native NT driver and for the VMM backend |
| `KITCHK.EXE` | Reports the installed target and checks the kit after installation |
| `SHA256SUMS` | The SHA-256 of each other file of the kit |
| `readme.txt`, `LICENSE` | The release notes in plain text, which point to this README, and the licence |
| `licenses\` | The third-party notices: `GCC-runtime-library-exception.txt`, `MinGW-w64.txt`, `NSIS.txt`, `Open-Watcom.txt` and `wpa_supplicant.txt` |

## Reporting a bug

Open an issue in this repository. Say:

- which Windows (name, edition and service pack);
- whether it was a real machine or an emulator, and which;
- the hardware or virtual device involved.

Attach:

- **What WINWDM reports:** the WINWDM Info window (the selection, the drivers, the driver host's devices and log). If it is installed, add the output of `KITCHK.EXE`.
- **What you did:** the installer you ran and its switches, and the options ticked on the components page.
- **For a driver problem:** the driver's name and version. Vendor drivers are supplied by you and are not tracked here.

A reported issue is recorded under [docs/issues/](docs/issues/README.md) with what was observed, on which system and hardware, and its state.

## Known limitations/issues

The [release notes](docs/using/release-notes.md#known-limitations-of-the-later-release-kit) have the full list. The ones most likely to matter:

- **Compatibility:** full WDM 6.0 compatibility remains open. Which DDIs and external drivers work depends on the implemented services (see [Approximate APIs](#approximate-apis)).
- **Optional class modules** (`AUDIO\PORTCLS.SYS` and `KS.SYS` on native NT). These remain open:
  - general packet capture and queuing;
  - the PortCls Wave and Topology ports and adapter registration;
  - hardware playback on pre-WDM NT;
  - a Win3.x/Win95 PE loader equivalent to NTKERN.

  Use them on a native NT test disk without an existing provider of the same name ([docs/using/source-interface.md](docs/using/source-interface.md)).
- **Hosted PortCls on Windows 95/98:** the host's PortCls and KS helpers are built as the library `WIN95/PORTCLS.SYS` for the VMM backend. The loader's second stage that they need is listed in `docs/roadmap.md`, task 3.2.
- **Windows 3.0 and plain 3.1:** the protected-mode NDIS layer is planned.
- **WPA and WPA2 supplicant:**
  - It does WPA-PSK and WPA2-PSK, besides open and WEP networks. There is no WPA-Enterprise and no WPA3-only network.
  - Where CryptoAPI is absent (NT 3.x and Windows 95 without it), its random values come from a fallback that credits no entropy.
  - The maintainers accepted that weaker source so that WPA and WPA2 work there at all (design record 0076).
  - [docs/using/wireless.md](docs/using/wireless.md) has the rest.
- **Camera and capture:**
  - Pin close can hang on NT 3.51.
  - Hosted KS provides AVStream capture services only for selected x86 Windows XP minidrivers on NT.
  - Windows 95 release images refuse WDMKIT video operations.
  - Camera detach can fault on Windows 98 Second Edition and Me. Cancellation from the issuing thread can fail on Me.
  - See [AVStream capture drivers](docs/using/avstream.md).
- **Windows 98 and Me:** Setup leaves the WDM 1.20 option unavailable.
- **Windows 95 and 98:** the stage-1 driver image loader control is available in the test build of `WINWDM.386`.
- **WINUSB bridge:** controller selective suspend remains outside its scope.
- **Issues and field reports:** [docs/issues/](docs/issues/README.md) lists seven so far.
  - 0005 (a second REMOVE of a failed hosted child on NT) is fixed. The failed-start path is proven by the host test only.
  - 0006 is fixed on 98 Second Edition and Me. First Edition is open.
  - 0001 (Windows 95, stop before `Init_Complete`) is answered on OSR2 by one emulator reading and is open on retail.
  - 0002 to 0004 (Windows 95 OSR2 and retail, on QEMU) are open.
  - 0007 (`WKWPA.EXE` at the first start on 98 Second Edition) is mitigated and not reproduced.
- **Readings:** see [Later-release reading matrix](docs/testing/release-1-readings.md) and [Later-release coverage gaps](docs/testing/untested-later-release.md). The release notes are [docs/using/release-notes.md](docs/using/release-notes.md).

## Approximate APIs

Where WINWDM provides a WDM or NDIS name only in part, the table counts the names of each area by how each system gets them.

- Names WINWDM provides exactly are not counted. Nor are names whose binding the records class as the system's own.
- For the WDM areas the full list, one name a line with the record behind it, is [docs/using/approximate-apis.md](docs/using/approximate-apis.md).
- The NDIS and AVStream rows summarise the cases that page tabulates.

Legend:

- `A`: approximate and bound by default; the contract is narrower than Windows XP's.
- `P`: bound by default, its XP behaviour not yet checked.
- `O`: approximate and bound only when the approximate WDM 1.20 option is on.
- `N`: not provided; a driver that imports the name is not loaded.
- `-`: none of the above. A letter with no number describes the whole feature; `L` is limited and `?` is not determined.
- `95` is Windows 95 RTM and OSR2. `98 SE, Me` is Windows 98 Second Edition and Me.
- `2000` is Windows 2000 RTM, SP1, SP3 and SP4. WDM rows: a driver adopted with `HOSTCTL wdm120 adopt`. NDIS rows: a driver adopted with `HOSTCTL ndis51 adopt`.
- The records give each pair or group the same entry.
- Setup does not offer the approximate option on 98 SE and Me, so their `O` cells describe the supplement as built.

| API area | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | What the approximation does |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Time-zone conversion (2) | O2 | - | - | - | - | O2 | - | 95: the time is returned unchanged (the clock is already local time); 98 SE, Me: a bias read once at start. `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime` |
| Executive resources, fast mutexes, S-lists (7) | - | P1 | P1 | P1 | P1 | O5 N1 | - | 98 SE, Me: shared acquires over the plain acquire (can deadlock), owner pointer ignored; `ExTryToAcquireFastMutex` not provided there. NT: `ExInterlockedFlushSList` not yet checked against XP |
| IRQL, DPC and spin locks (9) | A1 P5 O1 | A5 N2 | A5 N2 | A4 N1 | A4 N1 | O2 N6 | N5 | queued spin locks are plain locks or a uniprocessor form on NT, not provided on 98 SE, Me, 2000; `KeAcquireInterruptSpinLock` masks all interrupts on 98 SE, Me; `KeFlushQueuedDpcs`, `KeSetTargetProcessorDpc` mostly not provided |
| Threads, processors, events, stack bounds (11) | A3 P1 O1 N1 | A1 P1 N3 | A2 P1 N2 | A2 P1 N1 | A2 P1 | A2 O5 N4 | O2 | `KeQueryRuntimeThread` answers 0 on 98 SE, Me and 2000, works only on identified NT 4.0 kernels; `KeAreApcsDisabled` answers by IRQL on 98 SE, Me, 2000; `IoGetStackLimits` gives one page on 98 SE, Me; `KeReadStateEvent` polls and re-sets the event (98 SE, Me) |
| Bug check callbacks (4) | N2 | A2 N2 | N2 | N2 | N2 | O2 N2 | N2 | `KeRegisterBugCheckCallback` takes the routine and never calls it (98 SE, Me, NT 3.1); `KeDeregisterBugCheckCallback` only clears it or returns success; the two reason-callback names are not provided anywhere |
| Registry and registry callbacks (7) | A4 | A4 | A4 | A4 | A4 | O5 | O2 | `CmRegisterCallback`, `CmUnRegisterCallback` see only the host's own registry calls on 95 and NT, and never call back on 98 SE, Me, 2000; `RtlWriteRegistryValue`, `RtlDeleteRegistryValue` partial on NT; `ZwFlushKey` answers success on 98 SE, Me |
| Files and symbolic links (4) | A1 O1 | A1 | - | - | - | O3 | - | `ZwSetInformationFile` refuses end of file and allocation on 95 and, on NT 3.1, rename and link; on 98 SE, Me it is not supported; symbolic-link opens find no link on 98 SE, Me |
| Disks and partitions (13) | N13 | N11 | N11 | N11 | N11 | N13 | N8 | partition-table, disk-signature and volume-name names, mostly not provided on every host (no verified provider) |
| Hard errors and device verify (5) | A2 N3 | N2 | N1 | N1 | - | N5 | - | hard-error and verify names: a retained partial form on 95, otherwise not provided on 95, NT 3.1 to 3.51 (in part) and 98 SE, Me |
| WMI and event tracing (14) | - | - | - | - | - | O11 | O14 | the eleven `IoWMI` consumer names find no data block (98 SE, Me, 2000); `WmiTraceMessage`, `WmiTraceMessageVa`, `WmiQueryTraceInformation` log nothing (2000) |
| Driver Verifier, error log, StartIo attributes (4) | - | - | - | - | - | O2 | O2 | `MmIsVerifierEnabled` says no verifier and `MmAddVerifierThunks` is not supported (2000); on 98 SE, Me `IoFreeErrorLogEntry` frees nothing and `IoSetStartIoAttributes` is ignored |
| Power (2) | - | - | - | - | - | O2 | O1 | `PoRequestShutdownEvent` gives an event that is never set (98 SE, Me, 2000); `PoSetSystemState` does not tell the power policy (98 SE, Me) |
| Resources, detection and reinitialization (9) | A1 P1 N5 | A1 P1 N5 | A1 P1 N3 | A1 P1 N3 | A1 P1 N3 | N6 | - | resource-assignment, detection and boot-reinitialization names mostly not provided on 95, NT 3.1 to 4.0 (in part) and 98 SE, Me; `IoReportResourceUsage` through host wrappers on NT |
| HAL bus data and interrupt vectors (8) | A4 P2 N2 | P2 N1 | P2 N1 | A1 P2 | A1 P2 | N3 | A1 | 95 keeps PCI mechanism 1 and legacy forms; `HalGetBusDataByOffset` not provided on 98 SE, Me; `HalDispatchTable` and `HalMakeBeep` mostly not provided |
| DMA adapters and controller objects (12) | A7 N5 | N1 | - | - | - | N5 | - | 95 keeps seven legacy DMA names (bus masters only, no slave DMA, no cache policy); controller objects not provided on 95 and 98 SE, Me |
| Memory: allocation, MDLs, mappings, sections (24) | A3 P1 O1 N11 | A4 P1 O4 N9 | A4 P1 O4 N9 | A4 O4 N5 | A4 O4 N3 | A1 O6 N16 | O6 | reserved mappings (`MmAllocateMappingAddress` and its three partners) are made only when the driver maps, can fail and are cached only; on NT `MmAdvanceMdl` keeps the pages passed locked; on 95 the SpecifyCache pair returns cached pages only; sections, views and video mapping not provided |
| Security (7) | A2 N3 | A1 N2 | A1 N2 | A3 | A1 | A2 O2 N1 | - | `ObGetObjectSecurity`, `ObReleaseObjectSecurity` not provided on NT 3.1 and 3.5, a handle-query fallback on 3.51, no descriptor on 98 SE, Me; the descriptor validators are partial; `SeAccessCheck` not provided on 95, 98 SE, Me |
| Version, identity, kernel data, name lookup (14) | A4 N8 | A1 N7 | A1 N5 | A1 N5 | O2 N1 | A2 N9 | O2 | `RtlGetVersion`, `RtlVerifyVersionInfo` only with the option and only on NT 4.0 and 2000; hosted process and thread forms on 95; ID names not provided on NT 3.1 to 3.51 and 98 SE, Me |
| Strings, arithmetic, range lists (20) | A3 O5 N12 | N11 | N11 | N11 | N11 | A1 O7 N12 | - | case mapping covers ASCII and Latin-1 only on 95 and 98 SE, Me; the range-list names are not provided except on 2000 |
| Debug output and raised exceptions (9) | A1 O3 N5 | A5 O2 N1 | A5 O2 N1 | A5 N1 | A4 N1 | N7 | N2 | `DbgPrintEx` and `vDbgPrintEx` are fixed-mask or unfiltered forms; the raise and debugger names are option-only or partial on 95 and NT 3.1 to 3.51; not provided on 98 SE, Me |
| Timers and UUIDs (4) | N4 | N4 | N4 | A2 N2 | N4 | N4 | - | `ZwCreateTimer`, `ZwSetTimer`, `ZwCancelTimer`, `ExUuidCreate` not provided on 95, NT and 98 SE, Me except `ZwCreateTimer` and `ZwSetTimer` on NT 3.51; Windows 2000 has all four |
| Names the 98 supplement withholds until a guest reading (6) | - | - | - | - | - | N6 | - | five names held until a guest reading (question 502) and `IoReleaseRemoveLockAndWaitEx` (question 503) |
| NDIS 5.1: intermediate-driver names (`NdisIMGetCurrentPacketStack`, `NdisIMNotifyPnPEvent`, `NdisQueryPendingIOCount`) | A3 | A3 | A3 | A3 | A3 | A3 | A3 | a null packet stack, success without forwarding the event, failure with a count of 0 |
| NDIS 5.1: packet cancel ids (`NdisSetPacketCancelId`, `NdisGetPacketCancelId`, `NdisCancelSendPackets`) | - | - | - | - | - | A3 | - | on the shared supplement path set does nothing, get answers NULL and cancel is a no-op; an adopted (routed) adapter gets working forms |
| NDIS 5.1: names refused (`NdisSetTimerEx`, `NdisGetPoolFromPacket`, `NdisDeregisterTdiCallBack`) | - | - | - | - | - | N3 | N1 | a miniport importing one fails to load by that name; on a routed 98 SE, Me adapter `NdisSetTimerEx` is provided (N2); 2000 refuses only `NdisDeregisterTdiCallBack` |
| NDIS 5.1 OIDs (the 802.11 set and seven others) | - | N | N | N | N | ? | ? | NT: queries answered from what the instance holds, sets refused; 95 passes them |
| NDIS task offload, Plug and Play and power OIDs, WMI | N | N | N | N | N | ? | ? | not passed between the hosted miniport and the system; adapters stay at D0 |
| AVStream and Kernel Streaming capture | N | L | L | L | L | L | L | limited to selected XP minidrivers; the 95 release images refuse the video operations; 98 SE, Me are a qualification path |

## The WDM driver host on native NT

`WDMHOST.SYS` hosts unchanged WDM driver binaries on x86 NT 3.1 through 4.0.

- It maps each image itself. So NT 3.1's rejection of 32-byte section alignment (error 193) and missing kernel exports (error 127) no longer stop a driver before its entry point.
- Names the kernels lack come from the host: WDM 1.10 kernel services, work items, `Po*`, fast mutexes and the C runtime helpers.
- It runs a small Plug and Play manager over the PCI bus.
- Its PortCls (WavePci, WaveCyclic and Topology ports) and Kernel Streaming objects serve audio drivers.

Install with `HOSTCTL.EXE`:

```
HOSTCTL install ICHAUD C:\DRIVERS\ICHAUD.SYS /inf C:\DRIVERS\WDMA_INT.INF
HOSTCTL start
HOSTCTL wave install
HOSTCTL boot
```

- `HOSTCTL wave install` registers `WDMWAVE.DLL` as a WinMM wave driver. Each render and capture pin of a hosted `Wave` filter becomes a waveOut or waveIn device.
- `HOSTCTL midi install` does the same for a hosted streaming MIDI pin ([docs/using/hosted-winmm.md](docs/using/hosted-winmm.md)).
- On NT 3.1 and 3.5 the HAL gives common buffers only below 16 MB.
  - The host tries to take a contiguous reserve of up to 1 MB when it starts, and goes on with the HAL alone if it cannot.
  - So a 32-bit bus master's common buffer, such as an xHCI controller's, can be allocated after the hosted images have loaded (design record 0077).
  - NT 3.51 and 4.0 use the HAL alone.
- With WINUSB's NT driver (`winusbnt.sys`, a separate package) the host can give a matching USB device a physical device object. It translates the device's URBs and sends surprise removal on disconnect.
- Hosted UVC camera capture uses the RDC USB Windows controller driver under WDMHOST, with WINUSB and USBNT absent.
- `AVSTEST.EXE` uses raw KS on NT.
- The optional WDM supplement lets an adopted camera driver use the native USB stack on Windows 2000.

See [the driver host guide](docs/using/wdm-driver-host.md) and [AVStream capture drivers](docs/using/avstream.md).

## The source interface

The same PCI function-driver source builds for NT and VMM. It is `src/kernel/pci_device.c`, compiled into the NT and VMM images by `src/installer/build_msvc.py` with the rules of `src/mk`.

The headers of the SDK, in `src/include`:

- `wdm_bitmap.h`: the 26 RTL bitmap routines. Link the x86 COFF archive for your backend, or compile `src/kernel/bitmap.c` into the driver.
- `wdm_csq.h`: the six cancel-safe queue routines (`IoCsqInitialize`, `IoCsqInitializeEx`, `IoCsqInsertIrp`, `IoCsqInsertIrpEx`, `IoCsqRemoveIrp`, `IoCsqRemoveNextIrp`). Link `winwdm.lib` from the kit for a native NT driver, or `winwdm-vmm.lib` for the VMM backend.
- `wdm_remove_lock.h` and `wdm_irp.h`: the four remove-lock operations and `IoReuseIrp`.
- `wdm_scsi.h`, `wdm_dma.h` and `wdm_interrupt.h`: native NT SCSI miniports (`WkScsiPortInitialize`), common-buffer DMA (`WkDmaAllocateCommonBuffer`) and line interrupts (`IoConnectInterruptEx`). Scatter/gather DMA and the general `IoGetDmaAdapter` interface remain open.

Optional x86 modules for native NT, for a system with no provider of the same name, are `AUDIO\PORTCLS.SYS`, `AUDIO\KS.SYS` and `USB\USBD.SYS` of the kit (experimental). The full interface, each routine's contract and what remains unsupported are in [docs/using/source-interface.md](docs/using/source-interface.md).

## Toolchain and building

Build the kernel images and test drivers first, on Windows.

- The kernel images include the NDIS host `WKNDIS.SYS` with its translators, and the Windows 95 class library `WIN95/PORTCLS.SYS`.
- The compiler is MSVC 6.0 with the DDKs, driven by one script: `python src/installer/build_msvc.py`.
- Its options are `--msvc`, `--w2kddk`, `--nt4ddk`, `--nasm`, `--jwlink` and `--watcom`. The matching `WK_*` environment variables, `WATCOM` for Open Watcom 2, or `tools/` work too.
- The Win16 and Win32 programs are built with Open Watcom 2.

The rest builds on Linux from the WINWDM directory in a provisioned cloud workspace:

```sh
sh src/installer/cloud-build.sh
```

- That rebuilds the kit, verifies the installer folders and stages the kit in `releases/rdc-winwdm-<version>/`.
- By hand, from `src`: `make package build/KITCHK.EXE imports imports-package`, `make check tree-check`, `python3 qa/check_media.py` and `python3 installer/release.py rdc-winwdm-<version>.zip`.
- Kits and tools: MSVC 6.0, the Windows 2000 and NT 4.0 DDKs, NASM, JWlink, Open Watcom 2, GNU Make, a host C compiler, Python 3, the i686 MinGW-w64 GCC, ANSI NSIS 3.11 and mtools.
- [docs/build.md](docs/build.md) has the full procedure, the i386 NSIS build, the PCI test device and the QEMU launcher (`src/qa/qemu_guest.py`).
- [docs/references/README.md](docs/references/README.md) gives the kits' hashes.
- The guest and host test results are in [docs/testing/readme-results.md](docs/testing/readme-results.md) and [src/qa/RESULTS.md](src/qa/RESULTS.md).
- Operating system images and vendor driver packages are supplied separately by the tester.

## Repository Layout

```
src/kernel      The kernel library and its backends (NT and VMM images, PORTCLS, KS, USBD)
src/include     The headers of the SDK and the private protocol with the programs
src/host        WDMHOST.SYS, the WDM driver host for NT 3.1 to 4.0
src/mmdrv       WDMWAVE.DLL, the WinMM wave driver
src/ndis        The NDIS host, the translators and the NDIS 5.1 layers
src/wpa         The WPA and WPA2 supplicant
src/gui         Setup, Info and Uninstall (Win16 and Win32)
src/rt          The run time the programs link in place of Open Watcom's
src/installer   The build's scripts, the NSIS installer and the release archive
src/resources   Icons, the wizard bitmap and the resource script
src/qa          Host tests, guest test programs, QEMU scripts, RESULTS.md and evidence
src/Makefile, src/mk   The build, one fragment per part
releases/       What each release held
licenses/       The third-party notices of what the built files carry
scripts/        The checks of this repository
tests/          The host tests of the scripts
fragments/      Each lane's additions to the shared lists
docs/           Roadmap, design records, test records, issues, provenance, references
external/ tools/   Local reference mirrors and toolchains, made locally and git-ignored
AGENTS.md       Maintainer and AI agent guide
```

## Documentation

Everything is under [docs/](docs/README.md).

- Using WINWDM: [Installing](docs/using/install.md), [The NDIS layer](docs/using/ndis.md), [Wireless networks with WPA and WPA2](docs/using/wireless.md), [The maximum reported level](docs/using/maximum-level.md), [Approximate WDM and NDIS names](docs/using/approximate-apis.md), [The source interface](docs/using/source-interface.md), [The WDM driver host](docs/using/wdm-driver-host.md), [Driver host registry keys](docs/using/wdmhost-keys.md), [The Windows 3.x driver host (release 3)](docs/using/win3x-driver-host.md), [The VMM gateway](docs/using/vmm-gateway.md), [VMM libraries](docs/using/vmm-libraries.md), [AVStream capture drivers](docs/using/avstream.md), [Hosted WinMM wave and MIDI](docs/using/hosted-winmm.md), [Release notes](docs/using/release-notes.md).
- Contributors: [AGENTS.md](AGENTS.md) (the rules for working here), [Building](docs/build.md), [Roadmap](docs/roadmap.md), [Design records](docs/design/README.md), [Test records](docs/testing/README.md), [Issues](docs/issues/README.md), [Legal and provenance](docs/legal-provenance.md).

## AI usage

This project is developed with substantial help from AI coding agents, under the guidance in [AGENTS.md](AGENTS.md). The maintainers direct the work and approve what goes in.

## Credits

- **Yeo Kheng Meng** ([@yeokm1](https://github.com/yeokm1)): co-developer and initial concept
- **Atakan Gesmeli** ([@ages2001](https://github.com/ages2001)): co-developer

## Licensing and provenance

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.

- Original WINWDM source and artwork are under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later`. The licence's text is in [LICENSE](LICENSE).
- The documentation is under the Creative Commons Attribution 4.0 International License, SPDX `CC-BY-4.0`, as [LICENSE-docs.md](LICENSE-docs.md) says.
- The Windows applications are built with Open Watcom's compilers and linker and link none of its library. Its source is available from the [Open Watcom project](https://github.com/open-watcom/open-watcom-v2).
- The Explorer installer includes the NSIS zlib stub and plugins compiled for i386.
- The build uses MinGW-w64 DDK declarations.
- The WPA and WPA2 supplicant is built from wpa_supplicant 2.12, under its BSD licence of three clauses.
- Their licensing and attribution notices are in [licenses](licenses/).
- Windows guest screenshots document interoperability.
- Operating system images and vendor driver packages are supplied separately by the tester.

Third-party notices and what was taken from other projects are recorded in [docs/legal-provenance.md](docs/legal-provenance.md). No framework file of Windows is copied. `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` here are this project's own code with the framework's names and exports.
