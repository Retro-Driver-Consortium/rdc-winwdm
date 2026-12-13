# rdc-winwdm

rdc-winwdm brings the Windows Driver Model (WDM) to Windows 95 and Windows NT 3.1 to 4.0. Through optional supplements it also runs newer drivers on Windows 98, Me, 2000, XP and Server 2003.

It is designed to be used with [rdc-usb-windows](https://github.com/Retro-Driver-Consortium/rdc-usb-windows), which supplies the USB host controller and device drivers. Drivers for other buses, such as PCI network cards, can use rdc-winwdm on its own.

**This project is new.** It is a community project with AI assistance, so bugs or blue screens are not unexpected. **Back up your system before you use it.** It has been tested mostly in QEMU emulators. Bug reports are welcome: [Reporting a bug](#reporting-a-bug).

Supported:

- WDM drivers on Windows 95 and NT 3.1 to 4.0, and optional WDM 6.00 services with selected Windows 7 additions.
- NDIS 5 and NDIS 6.20 network drivers beside the system's own NDIS.
- Wi-Fi through Native Wi-Fi and the RDC WPA supplicant, up to WPA2. WPA3 is not supported.
- KMDF 1.9 and 1.11 drivers.
- Audio (PortCls) and capture (AVStream) drivers on systems that lack them.
- RDC INF Converter, which rewrites a newer driver's INF for an older Windows.

Important limitations:

- Windows Vista (32-bit and 64-bit) is not supported in this release.
- Network adapters with converted drivers (Windows 7 or NDIS 5, USB or PCI/PCIe) do not work yet on Windows 98 Second Edition. On Windows Me, USB and PCI adapters with Windows 7 drivers work.
- Windows 7 network drivers are not supported on Windows 98 First Edition. Vendor NDIS 5 drivers through the WKN50F supplement work there as before.
- No WPA3 or WPA-Enterprise.

More: [Known limitations](#known-limitations).

It provides a practical subset of each interface, chosen from surveys of real drivers. A driver that imports a missing function is refused at load; some functions are approximate: [Approximate WDM and NDIS names](docs/using/approximate-apis.md).

**Contents:** [Motivation](#motivation) - [Installation](#installation) - [Settings](#settings) - [The package](#the-package) - [Reporting a bug](#reporting-a-bug) - [Known limitations](#known-limitations) - [Which Windows and what it provides](#which-windows-and-what-it-provides) - [Architecture](#architecture) - [Building](#building) - [Repository layout](#repository-layout) - [Documentation](#documentation) - [AI usage](#ai-usage) - [Credits](#credits) - [Licence](#licence)

![RDC Wireless Networks on Windows Me connected over WPA2-Personal with CCMP through a USB wireless adapter running its Windows 7 driver, beside IP Configuration for that adapter (network names and addresses hidden)](docs/images/usage/wifi-usb-me-connected.png)

*Windows Me joined to a WPA2 network with a real TP-Link Archer T2UB Nano (Realtek RTL8821CU chipset) running its Windows 7 driver, through the RDC WPA supplicant.*

## Motivation

**Use rdc-winwdm only as a last resort, or where rdc-usb-windows requires it.** A driver built for your Windows comes first; rdc-winwdm adds a translation layer that can cost performance and add faults. For example, [RLTKLANT](https://github.com/ages2001/RLTKLANT) is a Realtek network driver for Windows NT 3.1 to 4.0, 2000 and XP. LANWIN, an upcoming Retro Driver Consortium network driver project, is planned for these systems as well.

For rdc-usb-windows on Windows 95 and NT 3.1 to 4.0, install rdc-winwdm first, restart, then run rdc-usb-windows Setup. From Windows 98 on, rdc-usb-windows uses the system's own WDM.

## Installation

### Downloads

Each release is one download, `rdc-winwdm-<version>.zip`. The source is this repository at the release's tag; [releases](releases/) records what each release held. What changed: the [release notes](docs/using/release-notes.md).

### Requirements

- On NT, an administrator account.
- On Windows 2000, 768 MB of RAM or more for USB Wi-Fi through NDIS 6.20. Setup warns below that.

### Install with SETUP.EXE

1. Unzip the whole package, keeping its folders together, and run `SETUP.EXE` at the top. It starts the right installer for your Windows.
2. On the components page, choose what to install. On a first installation DESKTOP Setup ticks every optional component the system offers; untick what you do not need. In NT3 Setup the NDIS layer starts unticked.
3. On **Reported levels**, choose the lowest WDM and NDIS levels your drivers can work with. For rdc-usb-windows alone: WDM 1.0 on Windows 95, WDM 1.10 on NT 3.1 to 4.0, and NDIS 5.0. For a Windows 7 network driver on 95 or NT, choose NDIS 6.20. For Wi-Fi, tick **WPA and WPA2 for Wi-Fi**. <!-- TODO(win95lvl): the box name "WPA and WPA2 for Wi-Fi" waits for wt/win95lvl. --> If Setup skips this page on Windows 95, run `SETUP.EXE /WDM=6.00 /NDIS /NDISLEVEL=6.20` instead.

   ![RDC WinWDM Setup on Windows 95, Reported levels page: WDM 6.00 (approximate) and NDIS 6.20 (Windows 7) chosen, WPA and WPA2 for Wi-Fi ticked](docs/images/usage/install-95-03-levels.png)

4. Finish Setup and restart if asked. On Windows 95, restart before opening Info.
5. On NT 3.x, NT 4.0 and Windows 95, open **RDC WinWDM Info** to check the active WDM target.

Setup makes no desktop shortcuts. Its tools are in the Start menu, Programs, **RDC WinWDM**, or the Program Manager group on NT 3.x.

- Step-by-step with screenshots: [Installing RDC WinWDM](docs/using/guides/setup.md).
- Every page, option and default, the unattended switches and manual steps: [Installing rdc-winwdm](docs/using/install.md), [Setup options](docs/using/install.md#setup-options).
- To uninstall, remove hosted adapters first, then use Add/Remove Programs or **Uninstall** in the Program Manager group: [Notes by system](docs/using/install.md#notes-by-system).

### Installing a driver on top

1. Install rdc-winwdm and restart.
2. Open **RDC INF Converter** (Start menu, **Programs**, **RDC WinWDM**).
3. Give the driver folder and an output folder.
4. Select the device and choose the target system.
5. Click **Convert**. The report `INFCONV.TXT` in the output folder lists the steps to install. See [RDC INF Converter](docs/using/inf-converter.md).
6. Install the converted driver as below for your system.

![RDC INF Converter on Windows XP x64 with Bind through the WKN6 loader ticked and one network device selected](docs/images/usage/infconv-xp-x64.png)

#### Windows NT 3.1 to 4.0

1. Convert the driver with **RDC INF Converter**, choosing NT 4.0 or NT 3.x as the target (on NT 3.x, open it from the **RDC WinWDM** group in Program Manager).
2. From the kit folder that holds `HOSTCTL.EXE`, run, with the files from the output folder:

   ```
   HOSTCTL install SERVICE C:\DRIVERS\DRIVER.SYS /inf C:\DRIVERS\DRIVER.INF
   HOSTCTL start
   HOSTCTL boot
   ```

3. For a network adapter, add it instead in Control Panel, Network, from the kit's `NDIS` folder: [Adding a network adapter on Windows NT](docs/using/ndis.md#adding-a-network-adapter-on-windows-nt).

More: [The WDM driver host](docs/using/wdm-driver-host.md).

#### Windows 95 and 98 First Edition

On Windows 98 First Edition, use a compatible vendor NDIS 5 driver, which runs through the `WKN50F.SYS` supplement; Windows 7 network drivers are not supported there.

1. Convert the driver with **RDC INF Converter**, choosing Windows 95 or 98 First Edition as the target.
2. Install the converted INF from Found New Hardware or with **Have Disk**, giving the output folder.
3. Restart when Windows asks.

See [Adding a network adapter on Windows 95](docs/using/ndis.md#adding-a-network-adapter-on-windows-95).

#### Windows Me (Windows 98 Second Edition: not yet)

On Windows 98 Second Edition, network adapters with converted drivers do not work yet ([Known limitations](#known-limitations)). On Windows Me, for a PCI or USB adapter with a Windows 7 driver:

1. Convert the driver with **RDC INF Converter**, choosing Windows Me as the target.
2. If Found New Hardware appears for the adapter, click **Next** until it finishes without a driver.
3. In Device Manager, open the adapter's **Properties**, the **Driver** tab, **Update Driver**, and give the converter's output folder. If Windows asks to restart, click **No**.
4. Open the Start menu, **Programs**, **RDC WinWDM**, **Adopt network adapters**.
5. Restart Windows.

With a USB wireless adapter, start-up pauses about 1 to 2 minutes, the first scan can be empty (refresh after about 30 seconds), and shutdown can stall at the logo: power off, do not reset. To update or remove an adopted adapter, disable it, restart, run **Release network adapters**, then use Device Manager. Converted Windows XP or 2000 drivers are adopted on Me but no traffic has been shown. Details: [Route B](docs/using/ndis.md#route-b-on-windows-98-se-and-me).

#### Windows 2000, XP and Server 2003

1. Convert the driver with **RDC INF Converter**, choosing your system as the target. For a Windows 7 network driver, tick **Bind through the WKN6 loader**.
2. In Device Manager, choose **Update Driver**, then **Have Disk**, and give the converter's output folder. Click **Continue Anyway** if Windows warns that the driver is not signed.
3. On XP x64 and Server 2003 x64, restart before you use the adapter.

See [NDIS 6.20 drivers on Windows 2000, XP and Server 2003](docs/using/ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003) and [NDIS 5.1 drivers on Windows 2000](docs/using/ndis.md#ndis-51-drivers-on-windows-2000).

#### Joining a Wi-Fi network

1. Add the supplicant's protocol to the adapter, as [Wireless networks](docs/using/wireless.md) describes for your system.
2. Open **Wireless networks** from the Start menu, **RDC WinWDM**.
3. Select a network, click **Connect** and type the key.

Adapter guides: [USB wireless adapter on Windows Me](docs/using/guides/wifi-usb-me.md), [Intel 4965 on Windows Me](docs/using/guides/wifi-intel4965-me.md), [RTL8111F on Windows 98 SE](docs/using/guides/ethernet-rtl8111f-98se.md) (not supported yet), [USB wireless adapter on XP and Server 2003](docs/using/guides/wifi-usb-xp.md).

## Settings

Most drivers need no setting. `HOSTCTL.EXE` changes the levels and shows the status; on NT run it as an administrator.

- Levels and the KMDF route: [Setting the reported levels](docs/using/maximum-level.md#setting-the-reported-levels-by-system).
- Status: [Checking driver status with HOSTCTL](docs/using/wdm-driver-host.md#checking-driver-status-with-hostctl).
- Registry values and logging: [Driver host registry keys](docs/using/wdmhost-keys.md), [Windows 9x log and trace switch](docs/using/windows-9x-log.md).
- **RDC WinWDM Info** shows the active kernel's selection, the drivers, and the driver host's devices and log. It can also [load an original x86 SYS on native NT](docs/using/install.md#loading-a-sys-on-native-nt).

## The package

| Path | Contents |
|---|---|
| `SETUP.EXE`, `NT3\`, `DESKTOP\` | The starter and the installers for Program Manager and Explorer |
| `DESKTOP\WPA\` | The WPA supplicant and the optional NDIS 6.20 installer |
| `HOST\` | The WDM driver host for NT 3.1 to 4.0 |
| `KMDF\` | The rdc-winwdm framework pair |
| `AUDIO\`, `USB\`, `WIN95\`, `FEAUDIO\` | Optional class modules, the Windows 95 wave driver, and a USB audio INF for 98 First Edition |
| `winwdm.lib`, `winwdm-vmm.lib` | The SDK libraries |
| `HOSTCTL.EXE`, `KITCHK.EXE`, `INFCONV.EXE`, `INFCONVC.EXE` | Diagnostics, kit checks and RDC INF Converter |
| `SHA256SUMS`, `readme.txt`, `LICENSE`, `licenses\` | Checksums, release information and licence notices |

Every file: [The package](docs/using/package.md).

## Reporting a bug

Open an issue on the [issues page](https://github.com/Retro-Driver-Consortium/rdc-winwdm/issues). Give the Windows name, edition and service pack, whether it was a real machine or an emulator, the hardware, the Setup options and, for a driver problem, the driver's name and version.

Attach the report of `HOSTCTL log collect FILE`, after reading it: [Collect a diagnostic report](docs/using/log-collect.md). Known issues: [docs/issues](docs/issues/README.md).

## Known limitations

The full list, with workarounds: [Known limitations](docs/using/known-limitations.md).

- Windows Vista (32-bit and 64-bit) is not supported in this release; support comes in a later release.
- **Windows 98 Second Edition: network adapters with converted drivers (Windows 7 or NDIS 5, USB or PCI/PCIe) do not work yet.** Adapters with their own Windows 98 drivers, and the supplicant with vendor NDIS 5 Wi-Fi drivers, are unaffected.
- **Windows Me: USB and PCI adapters with Windows 7 drivers work** (read with a real USB wireless adapter and the Intel 4965). Converted NDIS 5 drivers (WKN51) are adopted, but no traffic has been shown. With a USB wireless adapter on Me:
  - start-up pauses about 1 to 2 minutes while the adapter's driver initialises;
  - the first scan after start can be empty: refresh again after about 30 seconds;
  - shutdown or restart can stall at the logo: power off, do not reset, and check after the next start that your last change, such as an added protocol, is still there.
- **Windows 98 First Edition: Windows 7 network drivers are not supported in v1.3**; vendor NDIS 5 drivers through WKN50F work as before. Its other limits: [Windows 98 First Edition](docs/using/known-limitations.md#windows-98-first-edition).
- Windows XP x86 with a USB wireless adapter: join through the RDC supplicant; a join through Wireless Zero Configuration did not complete.
- The supplicant supports open, WEP, WPA-PSK and WPA2-PSK networks. It refuses WPA3-only networks, joins WPA2/WPA3 transition networks over WPA2, and has no WPA-Enterprise.
- 5 GHz Wi-Fi has been read only on the emulator.
- A Realtek USB wireless adapter does not roam between access points until the link fails.
- On Windows 98 SE and Me, drivers that need `cng.sys` require the 98-family CNG integration, which comes in the next release (maintainers).
- Full WDM 6.0 compatibility is not claimed: [Approximate WDM and NDIS names](docs/using/approximate-apis.md).
- Windows NT 3.1 needs a static IPv4 address; its TCP/IP has no DHCP client.
- Windows 3.0 and plain 3.1 are not covered yet.

## Which Windows and what it provides

### Support matrix

n/a means Windows supplies the feature itself. Owed means the cell has no passing reading yet and the kit does not claim it. Setup, uninstall, the log collector and the INF Converter run on every system in the table. Windows Vista is not supported in this release.

| Feature | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 95 (RTM/OSR2) | 98 FE | 98 SE | Me | 2000 | XP | XP x64 | 2003 | 2003 x64 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| WDM 1.0/1.10 host [1] | Yes | Yes | Yes | Yes | Yes | n/a | n/a | n/a | n/a | n/a | n/a | n/a | n/a |
| WDM 1.20 services [2] | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | n/a | n/a | n/a | n/a |
| WDM 6.00 + Windows 7 additions [2] | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| Exact WDM 1.20/6.00 services [3] | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| KMDF 1.9/1.11 (own route) [4] | Option (emulator) | Option (emulator) | Option (emulator) | Yes | Yes | Later release | Owed | Owed | Yes | Yes | Yes | Yes | Yes |
| KMDF 1.9 (Microsoft route) [4] | Yes | Yes | Yes | Yes | Yes (OSR2) | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| KMDF 1.11 (Microsoft route) [4] | Yes | Yes | Yes | Yes | No | No | No | No | Yes | Yes | Yes | Yes | Yes |
| NDIS 5.x drivers via WKN51 adoption [5] | No | No | No | No | No | No | Not yet | Adoption only | Yes | n/a | n/a | n/a | n/a |
| NDIS 6.20 wired [6] | Yes | Yes | Yes | Yes | Yes | Later release | Not yet | Yes (PCI read) | Yes | Yes | Yes | Yes | Yes |
| Automatic adapter adoption [7] | No | No | No | No | Yes | No | Adopts; no network yet | Yes | No | No | No | No | No |
| Native Wi-Fi (NDIS 5.1 face) [8] | Yes | Yes | Yes | Yes | Yes | Later release | Not yet | Yes | Yes | Yes | Yes | Yes | Yes |
| Hosted Wi-Fi in Windows settings (WZC) [8] | No | No | No | No | No | No | No | No | No | Yes | Yes | Yes | Yes |
| RDC WPA supplicant (WPA/WPA2-PSK) [8] | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| Intel 4965 via 98 SE/Me route B [9] | No | No | No | No | No | No | Not yet | Yes | No | No | No | No | No |
| USB Wi-Fi via NDIS 6.20 [9] | Yes | Yes | Yes | Yes | Yes | Later release | Not yet | Yes | Yes | Yes | Yes | Yes | Yes |

1. Windows 95 reports WDM 1.0 by default and supplies the WDM 1.10 names separately. The NT host defaults to 1.10.
2. Optional: for hosted drivers on 95 and NT, as added exports on 98 and Me (the native level stays), for adopted drivers on 2000, XP and Server 2003. See [Setting the reported levels](docs/using/maximum-level.md#setting-the-reported-levels-by-system).
3. Exact where the host allows it. The [API guide](docs/using/approximate-apis.md) lists the remaining limits.
4. Setup defaults to the own framework. The Microsoft 1.9 route uses the coinstaller payload or a pair you supply; the 1.11 route needs a pair you supply. On NT 3.1 to 3.51, Microsoft's [manually installed pair](docs/using/wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111) stays the default, and the own route is an option installed with `KMDF\WKWDFX.EXE` ([steps](docs/using/wdm-driver-host.md#installing-the-own-kmdf-pair-on-nt-3x)), read on emulators only with a locally built copy. 98 FE has no own route, so no KMDF 1.11. Differences: [KMDF 1.9 and 1.11](docs/using/approximate-apis.md#kmdf-19-and-111).
5. NT 3.1 to 4.0 and Windows 95 use WKNDIS. Windows 98 FE uses the WKN50F NDIS 5.0 supplement. Windows 2000 uses WKN51 for compatible adopted NDIS 5.x miniports. On Windows Me, WKN51 adopts converted NDIS 5 drivers, but no traffic has been shown; on Windows 98 Second Edition converted NDIS 5 drivers do not work yet.
6. Route A on Windows 95 and NT 3.1 to 4.0, route B on Me, the WKN6 loader on 2000, XP and Server 2003, x86 and x64, any service pack. On Me, PCI adapters such as the e1000 work through route B; a USB Ethernet adapter with a Windows 7 driver is not read on this release. On 98 Second Edition, route B does not work yet.
7. For compatible adapters installed from converted INFs. On NT 3.1 to 4.0, add hosted adapters by hand. On 98 Second Edition adapters are adopted, but adapters with converted drivers do not work yet; on Me, PCI adapters with Windows 7 drivers work, and converted NDIS 5 drivers are adopted but no traffic has been shown.
8. On XP and Server 2003 hosted adapters appear in Wireless Zero Configuration, and the RDC supplicant can take them over once released. The supplicant also serves vendor NDIS 5 Wi-Fi adapters on 98 and Me; on 98 FE it needs WKN50F. On XP x86, see [Known limitations](#known-limitations).
9. The Intel 4965 uses its Windows 7 `netw5v32.sys` driver. On Me, a real USB wireless adapter with its Windows 7 driver joined a WPA2 network, took a DHCP address and answered ping; see [Known limitations](#known-limitations) for its start-up pause, first scan and shutdown notes. On Windows 98 Second Edition, adapters with converted drivers do not work yet; support comes in a later release.

- On Windows Me, v1.3 keeps route B Ethernet for PCI adapters such as the e1000, route B Wi-Fi for PCI and USB adapters, and the Me teardown fix (maintainers). On Windows 98 Second Edition converted network drivers do not work yet.


## Architecture

![Architecture of rdc-winwdm v1.3: Setup, HOSTCTL, the INF Converter and the WPA supplicant above native NDIS; NDIS routes A to C with route D dashed as next release; the WDM host or supplement for Windows 95, NT 3.1 to 4.0, 98 and Me, 2000, and XP and 2003, with Vista drawn for a later release; class and library modules; the own KMDF pair; and the system kernel](docs/architecture.svg)

Setup and the supplicant on top, the NDIS routes, the WDM host or supplement for each system, and the own KMDF framework. Route D and Vista are planned for a later release. [Architecture](docs/architecture.md) explains the drawing.

## Building

| Target | Toolchain |
|---|---|
| x86 kernel images and driver host | MSVC 6.0, Windows 2000 DDK headers and NT 4.0 DDK import libraries |
| VMM assembly and link | NASM and JWlink |
| XP and Server 2003 NDIS 6 loaders and the KMDF library | WDK 7.1 |
| Win16 and Win32 programs | Open Watcom 2 |
| Explorer installer | ANSI NSIS |

Build the driver images on Windows first. On Linux, `sh src/installer/cloud-build.sh` rebuilds the kit and verifies the installer folders; from `src`, `make check` runs the host tests. Commands: [build guide](docs/build.md). Kit hashes: [reference kits](docs/references/README.md). Operating system images and vendor driver packages are supplied by the tester.

## Repository layout

| Path | Contents |
|---|---|
| `src/kernel`, `src/include` | The kernel library, its NT and VMM backends and the SDK headers |
| `src/host`, `src/mmdrv` | The WDM driver host and WinMM wave driver |
| `src/ndis`, `src/wpa` | The NDIS hosts, translators and WPA supplicant |
| `src/kmdf` | The rdc-winwdm KMDF framework and its upstream source |
| `src/gui`, `src/installer` | Setup, Info, Uninstall, build and packaging scripts |
| `src/qa` | Host tests, guest test programs and evidence |
| `scripts/` | Repository checks |
| [releases/](releases/) | Releases by version |
| `docs/` | User guides, design records, issues, roadmap, test records and provenance |
| `external/`, `tools/` | Local reference mirrors and toolchains |
| [AGENTS.md](AGENTS.md) | Maintainer and AI agent guide |

## Documentation

Start with the [documentation index](docs/README.md).

- **Using rdc-winwdm.** [Installation](docs/using/install.md), [Guides](docs/using/guides/README.md), [NDIS](docs/using/ndis.md), [Wireless networks](docs/using/wireless.md), [Driver host](docs/using/wdm-driver-host.md), [RDC INF Converter](docs/using/inf-converter.md), [The maximum reported level](docs/using/maximum-level.md), [Approximate WDM and NDIS names](docs/using/approximate-apis.md), [Driver host registry keys](docs/using/wdmhost-keys.md), [Collect a diagnostic report](docs/using/log-collect.md), [Scope](docs/using/scope.md), [The package](docs/using/package.md), [Known limitations](docs/using/known-limitations.md), [Release notes](docs/using/release-notes.md)
- **Writing drivers.** [Source interface](docs/using/source-interface.md), [VMM gateway](docs/using/vmm-gateway.md), [AVStream capture](docs/using/avstream.md)
- **Contributing.** [Working rules](AGENTS.md), [Architecture](docs/architecture.md), [Building](docs/build.md), [Roadmap](docs/roadmap.md), [Design records](docs/design/README.md), [Issues](docs/issues/README.md)
- **Test records.** [Test records](docs/testing/README.md)
- **Source history.** [Legal and provenance](docs/legal-provenance.md)

## AI usage

This project is developed with substantial help from AI coding agents, under the guidance in [AGENTS.md](AGENTS.md). The maintainers direct the work and approve what goes in.

## Credits

- **Yeo Kheng Meng**, co-developer and initial concept. [@yeokm1](https://github.com/yeokm1)
- **Atakan Gesmeli**, co-developer. [@ages2001](https://github.com/ages2001)

## Licence

- Original source and artwork: GNU General Public License version 2 or later (`GPL-2.0-or-later`), text in [LICENSE](LICENSE). Documentation: Creative Commons Attribution 4.0 International (`CC-BY-4.0`), see [LICENSE-docs.md](LICENSE-docs.md).

### Third-party work

- The Windows applications are built with Open Watcom's compilers and linker and link none of its library. The Explorer installer includes the NSIS zlib stub and plugins compiled for i386. The build uses MinGW-w64 DDK declarations.
- The supplicant is built from wpa_supplicant 2.12, under its three-clause BSD licence.
- `src/kmdf/upstream` holds Microsoft's Windows Driver Frameworks source, under the MIT License, from which rdc-winwdm's own KMDF framework is built (design record 0101).
- Their notices are in [licenses](licenses/). Windows guest screenshots document interoperability.

Third-party notices and what was taken from other projects are recorded in [docs/legal-provenance.md](docs/legal-provenance.md). The repository contains no Windows framework binaries. DESKTOP Setup carries Microsoft's unmodified KMDF 1.9 coinstaller and its licence text. `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` here are this project's own code with the framework's names and exports.

The kit's only Microsoft files are the unmodified KMDF 1.9 coinstaller and its licence text. The KMDF pair in `KMDF/` is built by rdc-winwdm from Microsoft's published source.
