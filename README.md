# rdc-winwdm

rdc-winwdm brings the Windows Driver Model (WDM) to Windows 95 and Windows NT 3.1 to 4.0. Through optional WDM and Kernel-Mode Driver Framework (KMDF) support it also runs newer drivers on Windows 98, Me, 2000, XP and Server 2003.

It is designed to be used with [rdc-usb-windows](https://github.com/Retro-Driver-Consortium/rdc-usb-windows), which supplies the USB host controller and device drivers. WDM and KMDF drivers for other buses can use rdc-winwdm on its own. For rdc-usb-windows on Windows 95 and NT 3.1 to 4.0, install rdc-winwdm first, restart, then run rdc-usb-windows Setup. From Windows 98 on, rdc-usb-windows uses the system's own WDM.

**Use rdc-winwdm only as a last resort, or where rdc-usb-windows requires it.** A driver built for your Windows comes first; rdc-winwdm adds a translation layer that can cost performance and add faults.

**This project is new.** It is a community project with AI assistance, so bugs or blue screens are not unexpected. **Back up your system before you use it.** It has been tested mostly in QEMU emulators. Bug reports are welcome: [Reporting a bug](#reporting-a-bug).

Supported:

- WDM drivers on Windows 95 and NT 3.1 to 4.0, and optional WDM services through 6.00 with selected Windows 7 additions on the systems in the [support matrix](#support-matrix).
- KMDF 1.9 and 1.11 drivers.
- Audio (PortCls) and capture (AVStream) drivers on systems that lack them.
- RDC INF Converter, which rewrites a newer driver's INF for an older Windows and, on NT 3.1 to 4.0, installs the driver.

Important limitations:

- Windows Vista (32-bit and 64-bit) is not supported.

More: [Known limitations](#known-limitations).

It provides a practical subset of each interface, chosen from surveys of real drivers. A driver that imports a missing function is refused at load; some functions are approximate: [Approximate WDM names](docs/using/approximate-apis.md).

**Contents:** [Installation](#installation) - [For driver makers](#for-driver-makers) - [HD Audio with WDMHDA](#hd-audio-with-wdmhda) - [Settings](#settings) - [The package](#the-package) - [Reporting a bug](#reporting-a-bug) - [Known limitations](#known-limitations) - [Which Windows and what it provides](#which-windows-and-what-it-provides) - [Architecture](#architecture) - [Building](#building) - [Repository layout](#repository-layout) - [Documentation](#documentation) - [AI usage](#ai-usage) - [Credits](#credits) - [Licence](#licence)

## Installation

### Downloads

Each release is one download, `rdc-winwdm-<version>.zip`. The source is this repository at the release's tag; [releases](releases/) records what each release held. What changed: the [release notes](docs/using/release-notes.md).

### Requirements

- One of the systems in the [support matrix](#support-matrix). Windows 3.x cannot run Setup, and Windows Vista and later are not supported.
- On Windows NT 3.1 to 4.0, 2000, XP and Server 2003, an administrator account.

### Install with SETUP.EXE

1. Unzip the whole package, keeping its folders together, and run `SETUP.EXE` at the top. It starts the right installer for your Windows.
2. On **Reported levels**, choose the lowest WDM level your drivers can work with. For rdc-usb-windows alone, choose WDM 1.0 on Windows 95 or WDM 1.10 on NT 3.1 to 4.0. Where Setup offers **KMDF framework (optional)** on this page, tick it if your drivers are built on KMDF. On Windows 95 and NT 3.1 to 4.0 a **WDM audio** page follows; its settings suit most computers. Click **Install** on the last page.

   ![RDC WinWDM Setup on Windows 95, Reported levels: the WDM level the system reports.](docs/images/usage/setup-95-levels.png)

3. Finish Setup and restart when asked. On Windows 95, 98 and Me, restart before using the kit.
4. On NT 3.x, NT 4.0 and Windows 95, open **RDC WinWDM Info** to check the active WDM target.

Setup makes no desktop shortcuts. Its tools are in the Start menu, Programs, **RDC WinWDM**, or the Program Manager group on NT 3.x.

- Step-by-step with screenshots: [Installing RDC WinWDM](docs/using/guides/setup.md).
- Every page, option and default, the unattended switches and manual steps: [Installing rdc-winwdm](docs/using/install.md), [Setup options](docs/using/install.md#setup-options).
- To uninstall, use Add/Remove Programs or **Uninstall** in the Program Manager group.

### Upgrading from an earlier release

**v1.5 to v1.10:** run `SETUP.EXE`, at the top of the unzipped new package, over the installed kit. Then restart Windows. Do not remove the earlier kit first. Your WDM level, KMDF, drivers and settings are kept; on Windows 95 the WDM sound driver stays on unless you turned it off.

- On Windows NT 4.0, use the installer you used before: `nt3-4\nt4\SETUP.EXE` for Explorer, `nt3-4\SETUP.EXE` for Program Manager.
- If the upgrade stops before the end, run Setup again.
- On Windows 95: if an upgrade to 1.7 left you without sound, restart Windows and install 1.11.0.0 over it.
- One exception on Windows 95, 98 and Me: KMDF drivers that ran on Microsoft's files move to the kit's own framework.

**v1.2, v1.3 or v1.4:** Setup refuses to install over them. Remove the earlier kit first: see [Moving from an earlier kit](docs/using/install.md#moving-from-an-earlier-kit).

More: [Upgrading](docs/using/install.md#upgrading-from-v15-to-v110).

### Installing a driver on top

First install rdc-winwdm and restart. Then follow the part for your Windows.

#### Windows NT 3.1 to 4.0

Log on as an administrator.

1. Open **RDC WinWDM Info** (Start menu, **Programs**, **RDC WinWDM**; in Program Manager, the **RDC WinWDM** group) and choose **Drivers**.
2. Choose **Install...** and pick the driver's INF file. Info converts it for your Windows; the driver's own folder is not changed.
3. Read what Info shows, then choose **Install**.
4. Restart Windows if Info asks.

If you converted the driver with **RDC INF Converter** first, for this computer's Windows, choose **Install...** beside **Convert** instead of steps 1 and 2.

To remove the driver, open **Drivers**, select it, choose **Uninstall...** and restart Windows. See [Installing a driver from Info](docs/using/wdm-driver-host.md#installing-a-driver-from-info).

#### Windows 95, 98, Me, 2000, XP and Server 2003

Convert the driver first:

1. Open **RDC INF Converter** (Start menu, **Programs**, **RDC WinWDM**).
2. Choose the **Driver folder** and the **Output folder**. On Windows 95, keep the proposed output folder or use another short path.
3. Check the **Target system**. To convert only some devices, press **List devices** and select them.
4. Click **Convert**. The report `INFCONV.TXT` in the output folder lists the steps to install. See [RDC INF Converter](docs/using/inf-converter.md).

   ![RDC INF Converter on Windows 98 Second Edition after Convert: the driver folder of an Xbox 360 controller package for Windows 98, the target Windows 98 Second Edition, 25 devices selected, the box of what was done and the empty list of missing or not-checked functions.](docs/images/usage/infconv-98se-xbox360-warnings.png)

   RDC INF Converter after Convert on Windows 98 Second Edition, with a Windows 98-era driver package (Xbox 360 controllers) converted for Windows 98 SE. Nothing is listed under Missing functions. A kernel function listed there, such as one from `usbd.sys`, means that this edition of Windows lacks it or that the converter could not check it.

Then install the converted driver:

- **Windows 95 and 98 First Edition:** from Found New Hardware or with **Have Disk**, give the output folder. Restart when Windows asks.
- **Windows 98 Second Edition, Me, 2000, XP and Server 2003:** in Device Manager, choose **Update Driver**, then **Have Disk**, and give the output folder. Restart when Windows asks. If the driver needs the optional WDM services on Windows 2000, XP or Server 2003, [adopt it by its service name](docs/using/install.md#the-approximate-wdm-option-on-windows-2000).

## For driver makers

Your installer can bring rdc-winwdm with it. Ship `SETUP.EXE`, `LICENSE`, `licenses`, `readme.txt` and the folders of the Windows versions you support, and run:

```
SETUP.EXE /REDIST
```

Without `/WDM=` a new installation gets WDM 1.00 on Windows 95 and 1.10 on NT 3.1 to 4.0. Add `/WDM=level` only if your driver needs a higher one.

Setup asks nothing, installs or upgrades only if needed, and its exit code says whether you can go on. Files, exit codes and examples: [Installing RDC WinWDM from another program](docs/using/redistributable.md).

## HD Audio with WDMHDA

WDMHDA is a separate download from its author, Andrew Hoffman. With RDC WinWDM it plays sound on Windows 95 and Windows NT 3.1 to 4.0. This was tested only in the QEMU emulator, not on a real computer. See [HD Audio with WDMHDA](docs/using/hd-audio.md) for the steps.

On Windows 95 and NT 3.1 to 4.0 you do not need to type any commands.

<table>
<tr>
<td width="50%" valign="top"><img src="docs/images/usage/wdmhda-95.png" alt="WDMHDA on Windows 95" width="100%"><br><b>Windows 95:</b> Device Manager, Volume Control and RDC INF Converter.</td>
<td width="50%" valign="top"><img src="docs/images/usage/wdmhda-nt31.png" alt="WDMHDA on Windows NT 3.1" width="100%"><br><b>Windows NT 3.1:</b> the version box, the volume window, and the Drivers tab of RDC WinWDM Info with the driver running.</td>
</tr>
<tr>
<td width="50%" valign="top"><img src="docs/images/usage/wdmhda-nt351.png" alt="WDMHDA on Windows NT 3.51" width="100%"><br><b>Windows NT 3.51:</b> the version box, the volume window, and the Drivers tab of RDC WinWDM Info with the driver running.</td>
<td width="50%" valign="top"><img src="docs/images/usage/wdmhda-nt40.png" alt="WDMHDA on Windows NT 4.0" width="100%"><br><b>Windows NT 4.0:</b> Volume Control, Multimedia Properties and RDC INF Converter.</td>
</tr>
</table>

## Settings

Most drivers need no setting. `HOSTCTL.EXE` changes the levels and shows the status; on NT run it as an administrator.

- Levels and the KMDF route: [Setting the reported levels](docs/using/maximum-level.md#setting-the-reported-levels-by-system).
- Status: [Checking driver status with HOSTCTL](docs/using/wdm-driver-host.md#checking-driver-status-with-hostctl).
- Registry values and logging: [Driver host registry keys](docs/using/wdmhost-keys.md), [Windows 9x log and trace switch](docs/using/windows-9x-log.md).
- **RDC WinWDM Info** shows the active kernel's selection, the drivers, and the driver host's devices and log. It can also [load an original x86 SYS on native NT](docs/using/install.md#loading-a-sys-on-native-nt).

RDC WinWDM Info opens from the RDC WinWDM group in the Start menu, or in Program Manager on NT 3.x and 4.0. On Windows 98 and later it has the tabs Summary, Drivers, KMDF and Logs. On Windows 2000, XP and Server 2003 the Drivers tab also has Adopt and Release for a driver service; they need an administrator. On Windows 95 it has **Summary** (the active WDM target and the drivers that use RDC WinWDM) and **Audio** (the sound settings). On NT 3.1 to 4.0 it has **Summary**, **Drivers**, where you can also install and uninstall drivers, and **Audio**.

![RDC WinWDM Info on Windows XP, Summary tab: kit version, system and configured levels.](docs/images/usage/rdc-info-xp-summary.png)

![RDC WinWDM Info on Windows 95 OSR2, Audio tab: Volume Control, the software mixer and the sample rate conversion quality.](docs/images/usage/info-95osr2-audio.png)
## The package

| Path | Contents |
|---|---|
| `SETUP.EXE` | Starts the installer for the Windows you are running |
| `95\` | Windows 95 Setup and the Win16 wave driver |
| `98-me\` | Windows 98 and Me Setup; `98-me\fe\` holds the optional USB audio INF for First Edition |
| `nt3-4\` | Windows NT 3.1 to 3.51 Setup; `nt3-4\nt4\` holds the NT 4.0 Setup. The host, class modules and x86 KMDF files are in `host\`, `audio\`, `usb\` and `kmdf\` under `nt3-4\` |
| `nt-x86\` | Windows 2000, XP and Server 2003 (32-bit) Setup |
| `nt-x64\` | Windows XP x64 and Server 2003 x64 Setup and its amd64 KMDF files |
| `sdk\` | `winwdm.lib` and `winwdm-vmm.lib` |
| `tools\` | `HOSTCTL.EXE`, `KITCHK.EXE`, `INFCONV.EXE` and `INFCONVC.EXE` |
| `SHA256SUMS`, `readme.txt`, `LICENSE`, `licenses\` | Checksums, release information and licence notices |

Every file: [The package](docs/using/package.md).

## Reporting a bug

Open an issue on the [issues page](https://github.com/Retro-Driver-Consortium/rdc-winwdm/issues). Give the Windows name, edition and service pack, whether it was a real machine or an emulator, the hardware, the Setup options and, for a driver problem, the driver's name and version.

Attach the report of `HOSTCTL log collect FILE`, after reading it. `HOSTCTL.EXE` is in the `WINWDM` folder under your Windows folder and in `tools\` of the package: [Collect a diagnostic report](docs/using/log-collect.md). If Windows 95, 98 or Me hangs, turn on [the log that survives a hang](docs/using/windows-9x-log.md#a-log-that-survives-a-hang) and send it too. Known issues: [docs/issues](docs/issues/README.md).

## Known limitations

The full list, with workarounds: [Known limitations](docs/using/known-limitations.md).

**May be fixed in a later version**

- Full WDM 6.0 compatibility is not claimed. See [Approximate WDM names](docs/using/approximate-apis.md).
- Network drivers are not supported.
- Camera drivers: only selected ones for Windows XP (32-bit), on NT 3.1 to 4.0.
- On Windows 98 and Me, drivers that need `cng.sys` work only if you choose WDM 6.00 in Setup. Only AES and SHA-1 are available.
- NT 3.1 to 4.0: do not switch the computer off while a driver is installed. Windows may not start again.

**Caused by Windows itself**

- Windows 95 can hang at shutdown in rare cases, also without RDC WinWDM. If the screen stays for several minutes, switch the computer off and on again.
- Windows 98 and Me: if the power fails within minutes after Setup, Windows can lose what Setup registered. Run Setup again.

## Which Windows and what it provides

### Support matrix

n/a means Windows supplies the feature itself. Setup, uninstall, the log collector and the INF Converter run on every system in the table. Windows Vista is not supported.

| Feature | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 95 (RTM/OSR2) | 98 FE | 98 SE | Me | 2000 | XP | XP x64 | 2003 | 2003 x64 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| WDM 1.0/1.10 host [1] | Yes | Yes | Yes | Yes | Yes | n/a | n/a | n/a | n/a | n/a | n/a | n/a | n/a |
| WDM 1.20 services [2] | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | n/a | n/a | n/a | n/a |
| WDM 6.00 + Windows 7 additions [2] | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| Exact WDM 1.20/6.00 services [3] | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes | Yes |
| KMDF 1.9/1.11 (own route) [4] | Option (emulator) | Option (emulator) | Option (emulator) | Yes | Yes | Option (emulator) | Option (emulator) | Option (emulator) | Yes | Yes | Yes | Yes | Yes |
| KMDF 1.9 (Microsoft route) [4] | Yes | Yes | Yes | Yes | No | No | No | No | Yes | Yes | Yes | Yes | Yes |
| KMDF 1.11 (Microsoft route) [4] | Yes | Yes | Yes | Yes | No | No | No | No | Yes | Yes | Yes | Yes | Yes |

1. Windows 95 reports WDM 1.0 by default and supplies the WDM 1.10 names separately. The NT host defaults to 1.10.
2. Optional: for hosted drivers on 95 and NT, as added exports on 98 and Me (the native level stays), for adopted drivers on 2000, XP and Server 2003. See [Setting the reported levels](docs/using/maximum-level.md#setting-the-reported-levels-by-system).
3. Exact where the host allows it. The [API guide](docs/using/approximate-apis.md) lists the remaining limits.
4. Setup offers the own framework unticked on a new installation: tick it, or use `/KMDF=own` in a silent run. On 98 FE it is offered on version 4.10.1998, on 98 SE on 4.10.2222 and on Me on 4.90.3000; other 98 and Me versions are not offered it. The Microsoft 1.9 route uses the coinstaller payload or a pair you supply; the 1.11 route needs a pair you supply. On NT 3.1 to 3.51, the Program Manager wizard installs the own framework ([steps](docs/using/wdm-driver-host.md#installing-the-own-kmdf-pair-on-nt-3x)) on any number of processors and with the kit on any local volume that Setup can open and flush, FAT on NT 3.1 included; Microsoft's route there is the [manually installed pair](docs/using/wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111). On Windows 95, 98 FE, 98 SE and Me, KMDF drivers run on the own route only; Microsoft's files are not used there. Differences: [KMDF 1.9 and 1.11](docs/using/approximate-apis.md#kmdf-19-and-111).

## Architecture

![Architecture of RDC WinWDM v1.11.0.0 showing Setup, HOSTCTL and the INF Converter above the WDM hosts and supplements, class modules, KMDF pair and native system services](docs/architecture.svg)

Setup, HOSTCTL and the INF Converter manage WDM and KMDF support. The WDM host or supplement depends on the Windows system. [Architecture](docs/architecture.md) explains the drawing.

## Building

| Target | Toolchain |
|---|---|
| x86 kernel images and driver host | MSVC 6.0, Windows 2000 DDK headers and NT 4.0 DDK import libraries |
| VMM assembly and link | NASM and JWlink |
| KMDF library and XP and Server 2003 WDM adoption stubs | WDK 7.1 |
| Win16 and Win32 programs | Open Watcom 2 |
| Explorer installer | ANSI NSIS |

Build the driver images on Windows first. On Linux, `sh src/installer/cloud-build.sh` rebuilds the kit and verifies the installer folders; from `src`, `make check` runs the host tests. Commands: [build guide](docs/build.md). Kit hashes: [reference kits](docs/references/README.md). Operating system images and vendor driver packages are supplied by the tester.

## Repository layout

| Path | Contents |
|---|---|
| `src/kernel`, `src/include` | The kernel library, its NT and VMM backends and the SDK headers |
| `src/host`, `src/mmdrv` | The WDM driver host and WinMM wave driver |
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

- **Using rdc-winwdm.** [Installation](docs/using/install.md), [Guides](docs/using/guides/README.md), [Driver host](docs/using/wdm-driver-host.md), [HD Audio with WDMHDA](docs/using/hd-audio.md), [RDC INF Converter](docs/using/inf-converter.md), [The maximum reported level](docs/using/maximum-level.md), [Approximate WDM names](docs/using/approximate-apis.md), [Driver host registry keys](docs/using/wdmhost-keys.md), [Collect a diagnostic report](docs/using/log-collect.md), [Scope](docs/using/scope.md), [The package](docs/using/package.md), [Installing it from another program](docs/using/redistributable.md), [Known limitations](docs/using/known-limitations.md), [Release notes](docs/using/release-notes.md)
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
- `src/kmdf/upstream` holds Microsoft's Windows Driver Frameworks source, under the MIT License, from which rdc-winwdm's own KMDF framework is built (design record 0101).
- Their notices are in [licenses](licenses/). Windows guest screenshots document interoperability.

Third-party notices and what was taken from other projects are recorded in [docs/legal-provenance.md](docs/legal-provenance.md). The repository contains no Windows framework binaries. `nt3-4\nt4\SETUP.EXE` carries Microsoft's unmodified KMDF 1.9 coinstaller and its licence text. `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` here are this project's own code with the framework's names and exports.

The kit's only Microsoft files are the unmodified KMDF 1.9 coinstaller and its licence text. The KMDF pairs in `nt3-4\kmdf\` and `nt-x64\kmdf\` are built by rdc-winwdm from Microsoft's published source.
