# Architecture of RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

(Draft wording for the maintainers.)

This page describes the WDM and KMDF components of RDC WinWDM and how they fit on each system. See [the architecture diagram](architecture.svg) for the same components at a glance. The NDIS layers and WPA supplicant of v1.3 and earlier were removed in v1.4 ([record 0172](design/0172-wdm-and-kmdf-only.md)).

Contents:

1. Purpose and scope
2. Systems and what each gets
3. The layers, system family by system family
4. WDM levels and the approximate mode
5. The KMDF stack
6. Class and media pieces
7. The installers and HOSTCTL
8. Diagnostics
9. Build and test model
10. How rdc-usb-windows sits on top
11. Later work

## 1. Purpose and scope

RDC WinWDM is a last-resort compatibility layer. It is a source-compatible subset of the Windows Driver Model for legacy x86 Windows, so that one driver source builds for the Windows Virtual Machine Manager (VMM) and for the NT I/O Manager, and so that unchanged WDM driver binaries load where the system has no WDM of its own (`AGENTS.md`, "Purpose"; record 0001).

Among the rules that define it (`AGENTS.md`, "The rules that define this repository"):

- **One source, two backends.** A WDM service is written once and supplied by the NT backend over the NT kernel and HAL, and by the VMM backend over the VMM and its VxDs (`docs/using/source-interface.md`; record 0022).
- **Beside the system.** The kit leaves system files in place and adds WDM and KMDF services where needed.
- **Detect what the system provides.** The loaders identify available WDM and HAL services at run time.
- **One stack per controller.** A controller is driven by WINUSB's bridge or by a hosted host controller driver, never both (maintainers: "Either, never both on one controller (Recommended)").

A host reports a level only once that level is implemented on it (record 0006), and a level setting can only lower what is reported (`docs/using/maximum-level.md`).

The optional `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` class modules are this project's implementations for systems without those providers. Users supply third-party WDM drivers and KMDF clients separately.

Windows 3.x in 386 enhanced mode has an experimental WDM host, described in section 11.

## 2. Systems and what each gets

The table shows which WDM services and loader each system gets. See [Setup](using/install.md) and [scope](using/scope.md) for the available choices.

| System | WDM | Loader or host |
|---|---|---|
| Windows 95 retail and OSR2 | 1.00 default; 1.05, 1.10, 1.20 with the approximate opt-in; 6.00 with its own approximate option | `WINWDM.386`, a VxD with its own PE loader (records 0004, 0029) |
| NT 3.1, 3.50, 3.51, 4.0 | 1.00, 1.05, 1.10 (default); 1.20 and 6.00 approximate | `WDMHOST.SYS`, the driver host (records 0003, 0086) |
| Windows 98 First Edition | native 1.00 plus optional `WKW120` exports | `WKW120.VXD` supplement beside `NTKERN.VXD` (record 0039) |
| Windows 98 Second Edition | native 1.00 plus optional `WKW120` exports | same |
| Windows Me | native 1.05 plus optional `WKW120` exports | same |
| Windows 2000 | native 1.10; approximate 1.20 and 6.00 for adopted drivers | `WKW120.SYS` and loader stubs (records 0039, 0087) |
| Windows XP and Server 2003, x86 and x64 | native; 6.00 for adopted drivers by opt-in | loader stubs `WKS600L.SYS`, `WKS600U.SYS` (records 0087, 0088) |

Notes on the table:

- Windows 98 First Edition, Second Edition and Me carry a WDM of their own, so RDC WinWDM is not required there for WDM; it adds names system-wide through the supplement (`docs/using/scope.md`; record 0039).
- Windows 7 and later are outside the adopted-driver option (`docs/using/install.md`).
- The Windows 3.x host is experimental (section 11).

## 3. The layers, system family by system family

### 3.1 NT 3.1 to 4.0: WDMHOST.SYS and its driver-host model

NT 3.1 to 4.0 have no WDM of their own, so `WDMHOST.SYS` hosts unchanged WDM driver binaries on x86 NT 3.1 through 4.0 (record 0003; `docs/using/wdm-driver-host.md`):

- It maps each image itself, so NT 3.1's rejection of 32-byte section alignment and of missing kernel exports no longer stops a driver before its entry point.
- Imports link against the running `NTOSKRNL` and HAL first; the names those kernels lack come from the host.
- It gives each driver its own driver object and runs a small Plug and Play manager. It enumerates the PCI bus, makes a physical device object for each function whose ID matches the driver's INF, assigns resources through the HAL (or the firmware BARs where NT 3.1 has no PCI bus handler), and sends the query-capabilities, start and power requests (record 0003). Published PCI functions and the buses behind a walked bridge are handled for PCI hot plug (record 0037); the controller inventory is `HOSTCTL controllers` (record 0056).
- It hosts bus drivers, their children and filters, with removal, restart and shutdown (records 0003, 0047, 0048). `HOSTCTL tree` prints the host's device tree.
- Hosted PortCls and KS give audio and capture (section 6).
- The level it reports is 1.10 on every NT release (maintainers: "Report 1.10 (Recommended)"; record 0003, section 3.7). The WDM 1.20 and 6.00 services are the approximate opt-ins of section 4.

NT-specific correctness work that shaped the host: the early common-buffer reserve on NT 3.1 and 3.5, whose HAL keeps common buffers below 16 MB (record 0077), the volatile Services key on 3.50 and 3.51 (record 0092), executive resources on 3.1 (record 0096), executive and dispatcher audit fixes (record 0097), stack, callback, power, handle and PCI services (record 0105), registry operations and native bindings (record 0098), locked-page user mappings (record 0103), security services and synchronization timers (record 0107), the SpecifyCache family and large pages on NT 4.0 (records 0066 to 0068), and the module-list read (record 0124). The host's early start and the boot provider are record 0035.

The registry keys are the interface to the installer (maintainers: "rdc-usb-windows installer writes them (Recommended)"; record 0003, section 3.12; `docs/using/wdmhost-keys.md`):

| Key | What |
|---|---|
| `Services\WDMHOST` | the host's own service: `Type`, `Start` (3 on demand, 1 or 2 for system start), `ErrorControl`, `ImagePath`, `DisplayName` |
| `Services\WDMHOST\Drivers\<NAME>` | one key per hosted driver: `ImagePath`, `HardwareIds`, `Start` (4 means not loaded), `WdmLevel`, `PortQuirks`, and an `AddReg` subtree holding the INF's settings |
| `Services\WDMHOST\Devices`, `Interfaces` | what the host keeps for itself, made again at each start |
| `Services\WDMHOST` level values | `WdmMaxLevel`, `WdmLevel`, `IgnoreLevels`, `WdmApproximate`, `LevelsPending` (record 0006) |
| `BootQuietMs`, `BootWaitMs`, `BootDiskWaitMs` | the system-start waits for a boot disk behind a hosted driver (record 0035) |
| `winusbnt` service (read only) | WINUSB's `Start`, `DisableControllers`, `DisableTbt`, so one controller has one stack (record 0026) |

USB reaches hosted drivers in two ways. Where WINUSB's NT driver is installed the host registers as its client, so an INF match on `USB\VID_xxxx&PID_yyyy` starts a hosted driver on a USB PDO and requests become WINUSB calls (record 0026). Alternatively a hosted host controller driver, such as rdc-usb-windows' controller driver, owns the controller. One controller is driven by one stack, never both (maintainers: "Either, never both on one controller (Recommended)").

`HOSTCTL.EXE` is the command-line face of the host: `install`, `start`, `boot`, `host register`, `list`, `tree`, `level`, `maxlevel`, `wdm120`, `kmdf`, `controllers`, `usb`, `log`, `wave` and `midi` (`docs/using/wdm-driver-host.md`).

### 3.2 Windows 95: WINWDM.386

Windows 95 has no WDM. `WINWDM.386` is a VxD that contains a PE loader for x86 WDM driver images and supplies the kernel names over VMM services (records 0004, 0020). Its facts:

- It loads drivers with its own loader on every Windows 95, with or without the USB supplement's `NTKERN.VXD` (maintainers: "Bypass: own loader (Recommended)"; record 0004).
- It finds PCI devices through CONFIGMG, gives resources and interrupts through VPICD and starts them (record 0004). PCI bus data and resource reports are exact (records 0064, 0065).
- Hosted drivers get file access through a file worker made once the Win32 kernel is up (records 0008, 0021), structured exceptions (record 0007), module lookup for libraries a driver imports (records 0020, 0024; `docs/using/vmm-libraries.md`), device filters (record 0051) and the dispatcher, stall and mapping rules (records 0052, 0094).
- Sleep and shutdown follow an APM-aware pass (record 0038). Child start is queued during driver registration (record 0132).
- Win32 programs reach hosted drivers through the gateway device `\\.\WDMKIT`, since Windows 95 does not route `CreateFile` on a driver link (record 0029; `docs/using/vmm-gateway.md`). Stream pins go through it too (record 0053).
- It reports WDM 1.0 by default and supplies the 1.10 names separately (`docs/using/release-notes.md`).
- Its diagnostics are the log ring and the trace switch (section 8).

### 3.3 Windows 98 and Me: the WKW120.VXD supplement

These systems have WDM through `NTKERN.VXD`, so RDC WinWDM does not host there. The WDM 1.20 supplement `WKW120.VXD` with `WKW120.SYS` adds kernel names system-wide, as an opt-in made at Setup (records 0039, 0041, 0042, 0109; `docs/using/approximate-apis.md`):

- On 98 First Edition it supplies exports beside the native 1.00. On Me the native level is 1.05.
- `IoIsWdmVersionAvailable` keeps giving the native answer: a driver that needs 1.10, 1.20 or 6.00 through that call still refuses to load, so drivers must probe the exports they need (`docs/using/release-notes.md`, "Limits of the code").
- Record 0109 describes which bindings the supplement can supply. Exact system-thread waits are covered by record 0137 and the later work in section 11.
- On 98 Second Edition and Me, the cold table holds metadata for the kit's KMDF pair. Once IFSMgr is ready, WKW120 checks each installed image's size and SHA-256 before mapping it through PELDR (records 0146 and 0172, and section 5).

### 3.4 Windows 2000, XP and Server 2003: loaders and adoption

Windows 2000 and later have a WDM; what they lack is newer kernel names. RDC WinWDM serves them by adoption, per driver:

- On Windows 2000 the WDM 1.20 supplement `WKW120.SYS` and its loader stubs give an adopted driver the 1.20 services Windows 2000 lacks; every other driver is Windows 2000's own and is told 1.10 (record 0039; `docs/using/release-notes.md`). The Windows 2000 stubs are `WKW120L.SYS` for a driver that imports only the kernel and HAL, `WKW120U.SYS` for one that also imports `USBD.SYS`, and `WKW120A.SYS` for an AVStream driver that imports `KS.SYS` and `USBD.SYS` (WDM 1.20 only, without the 6.00 and KMDF tier); the WDM 6.00 stubs for XP and Server 2003 are `WKS600L.SYS` and `WKS600U.SYS` by the same letters (record 0039, section 3.2; record 0088; `src/installer/build_msvc.py`, groups `w120` and `w600s`).
- On Windows 2000, XP and Server 2003, WDM 6.00 (the Windows 7 level) is an opt-in for adopted drivers. The loader stub binds the driver's imports; `HOSTCTL wdm120 600` is the only command that writes level 6.00 (maintainers, question 750), and `HOSTCTL wdm120 adopt SERVICE` adopts a stopped driver (records 0039, 0087, 0088).
- On Windows 2000, adoption gives each service its own copy of the chosen stub in `System32\Drivers`, named `WK`, the stub's letter and five hexadecimal digits from a hash of the service name, and records the original `ImagePath` for the release (record 0039, section 3.2). On XP and Server 2003 the service's `ImagePath` names `WKS600L.SYS` or `WKS600U.SYS` itself (record 0088).
- The adopted-driver KMDF 1.11 framework is loaded by the same stubs (record 0099), including x64 carriers (record 0127).

## 4. WDM levels and the approximate mode

The levels RDC WinWDM can report, and where, are set by record 0006, which defines the reported level, its override and its ceiling (section 13 of that record).

| Level | Meaning | Where |
|---|---|---|
| 1.00 | the floor a release must complete (`AGENTS.md`) | Windows 95 default; all backends can be capped to it |
| 1.05, 1.10 | WDM 1.10 first (maintainers: "1.20 (XP) target, 1.10 first (Recommended)"); its surface is record 0005 | NT host reports 1.10 |
| 1.20 | the Windows XP level, the target (record 0063 for the XP standard; records 0039 to 0042 for the supplements) | opt-in on 95 and NT, supplement on the 98 family and 2000 |
| 6.00 | the Windows 7 level, approximate (records 0083, 0086, 0087, 0088) | opt-in on 95, NT 3.1 to 4.0, the 98 family, 2000, XP and 2003 |

The approximate mode is the opt-in that supplies services of a level the system lacks, some of them approximations, and is documented per name in `docs/using/approximate-apis.md`:

- It is a system-wide option set in Setup (`/WDM120`, `/WDM=1.20` or `/WDM=6.00`) or manually (`WdmApproximate` = 1 for 1.20, 2 for 6.00) (`docs/using/install.md`; `docs/using/wdmhost-keys.md`).
- The inventory classifies each name in each system's column as exact (`ok`), approximate and bound by default (`A`), bound but unchecked (`P`), bound only under the option (`O`), or not provided (`N`) (`docs/using/approximate-apis.md`, "How to read it").
- Making the approximate names exact in 1.3 is record 0090 (proposed); the 98-family bindings are record 0109; Windows 95 resource reports and PCI bus data are exact by records 0064 and 0065.
- `WdmMaxLevel` can only lower what is reported. They are read when the system starts. A `LevelsPending` mark guards a start that did not finish: the level settings are ignored for the next start (`docs/using/maximum-level.md`; record 0006).
- On Windows 98 and Me the 6.00 option adds services and keeps the system's WDM level (`docs/using/maximum-level.md`).
- XP debug-print formatting and the startup filter masks are record 0108.

## 5. The KMDF stack

Many Windows 7 drivers are KMDF clients (1.9 and 1.11). RDC WinWDM serves them on every system below the system's own framework, by two routes (maintainers: KMDF 1.9 goes into v1.3 on all systems; record 0084).

- **Microsoft's route.** The vendor package's own `wdfldr.sys` and `wdf01000.sys` are used, never distributed with RDC WinWDM. On NT 3.1 to 4.0 the host runs a driver that imports `wdfldr.sys` (record 0086); `nt3-4\nt4\SETUP.EXE` can lay KMDF 1.9 from Microsoft's coinstaller on Microsoft's licence terms (record 0100). `HOSTCTL kmdf extract` lays the files from a coinstaller on Windows NT, 2000, XP and Server 2003; `HOSTCTL kmdf status` prints the configured route (`docs/using/wdm-driver-host.md`). On Windows 95, 98 and Me this route has ended: WKWDFX lays no Microsoft pair there and only removes one an earlier kit's WKWDFX laid, and the VxDs serve the kit's framework only (record 0180).
- **The kit's framework.** The kit carries its own `WDFLDR.SYS` and `WDF01000.SYS`, built from Microsoft's MIT-licensed WDF source (record 0101). The unpacked kit carries the x86 pair in `nt3-4/kmdf/` and the amd64 pair in `nt-x64/kmdf/`, with the owner, publisher and package manifest. When KMDF is selected, Setup takes the kit's pair where it matches the system. In the installed kit the pair is under `KMDF/<build>/` for x86 or `KMDF/amd64-<build>/` for amd64. The demand-start owner `WKWDFH.SYS` and boot publisher `WKWDFB.SYS` serve the NT route where applicable. WDMHOST captures the boot selection on NT 4.0 and on NT 3.1 to 3.51 with a route control key. XP x64 and Server 2003 x64 use carriers with translated unwind tables (record 0127). See [KMDF support](using/kmdf.md).
- **Windows 98 and Me.** The WKW120 supplement selects the framework at boot, maps its loader once IFSMgr is ready and checks the active build's size and SHA-256 before each map. See [KMDF on the Windows 98 family](using/kmdf-98-own-route.md).
- **Windows 95.** The kit's framework uses the `WINWDM.386` loader (record 0123).

On NT 3.1 to 3.51, the Program Manager wizard installs the kit's framework through `nt3-4\kmdf\WKWDFX.EXE` (record 0101, amendment for NT 3.1 to 3.51), on any number of processors and with 8.3 names only, so on NT 3.1's FAT too. On NT 3.1 and 3.50 with more than one processor, WDMHOST flushes the DPC queues through one thread bound to each processor and checks those threads at its start; it refuses the framework, with a logged reason, when a check fails. Microsoft's framework there is installed by hand. See [KMDF support](using/kmdf.md) for framework selection and installation.

## 6. Class and media pieces

- **PortCls and KS.** `PORTCLS.SYS` and `KS.SYS` are this project's own code with the framework's names; the host's PortCls implements adapter initialization, WavePci, WaveCyclic and Topology ports (`docs/using/wdm-driver-host.md`; records 0003, 0106). A hosted subdevice is a KS filter with pins. On Windows 95 the same code is built as a library `build/WIN95/PORTCLS.SYS` for the VMM backend (`docs/using/known-limitations.md`). The Windows 95 pair is decided to become `RDCPCLS.SYS` and `RDCKS.SYS` in a later lane (`AGENTS.md`, "Names"); the other stand-ins keep their names, and new stand-ins take an rdc prefix (the first is `RDCCNG.SYS`, record 0116).
- **STREAM.SYS.** The stream class as a library for hosted minidrivers on Windows 95 and NT 3.1 to 4.0 (record 0033).
- **AVStream.** AVStream for selected XP capture minidrivers, the first target the Windows XP SP3 `usbvideo.sys` for UVC cameras (record 0050; `docs/using/avstream.md`). It runs on hosted NT; Windows 95 release images refuse the video operations; pin stop on close is record 0058. IEEE 1394 audio and video drivers are refused on NT 3.1 to 4.0 by name (`docs/using/release-notes.md`).
- **Hosted WinMM.** `WDMWAVE.DLL` registers a hosted wave filter as a waveOut or waveIn device, and `HOSTCTL midi install` registers a hosted streaming MIDI pin (record 0049; `docs/using/hosted-winmm.md`). On Windows 95 the Win16 wave driver `WDMWAV16.DRV` is carried (`docs/using/package.md`).
- **USBD.SYS.** A `usbd.sys` file in the system's folders is used before the host's own, on both backends (record 0024); the Windows 95 `USBD` names are record 0073.
- **RDCCNG.SYS.** The Windows 95 and NT 4.0 hosts bind `cng.sys` imports to this stand-in with the WDM 6.00 option (records 0116 and 0172). No driver the kit supports is known to need it.
- **Device lists.** The driver host's tree and the gateway's nodes carry a class and capabilities (record 0034).

## 7. The installers and HOSTCTL

The kit is the zip `rdc-winwdm-<version>.zip`; there is no installation disk (record 0027; `docs/using/package.md`). The parts, by what each is (records 0031, 0081; the drawing's top row):

| Piece | Role |
|---|---|
| `SETUP.EXE` at the top | detects Windows and starts Setup for the running system (records 0081 and 0153) |
| `nt3-4\SETUP.EXE` | the Program Manager wizard for NT 3.x and NT 4.0 without Explorer (records 0031, 0054, 0060, 0062) |
| `95\SETUP.EXE`, `98-me\SETUP.EXE`, `nt3-4\nt4\SETUP.EXE`, `nt-x86\SETUP.EXE`, `nt-x64\SETUP.EXE` | the Explorer Setups, each with its own payload selection and Windows level guard (record 0153). The x64 Setup provisions the amd64 KMDF pair |
| `tools\HOSTCTL.EXE` | levels, adoption, KMDF route and log collection. The host installation commands use `nt3-4\host\HOSTCTL.EXE`. Setup also puts HOSTCTL in the installed folder |
| `tools\INFCONV.EXE`, `tools\INFCONVC.EXE` | the RDC INF Converter, rewriting a newer system's driver package for the running or chosen system (record 0111) |

How Setup behaves:

- Setup goes from the welcome page to the WDM choices and the optional KMDF choice. The KMDF route and licence pages appear when applicable ([installation options](using/install.md)).
- Exit codes are 0 completed, 1 cancelled (or, from the Program Manager wizard, the KMDF framework's step failed with the rest of the kit installed), 2 stopped or refused, 3 (98 and Me) WDM 1.20 supplement could not be replaced. A silent run writes `WINWDM-SETUP.LOG` where it can (`WWSETUP.LOG` on NT 3.x, an 8.3 name).
- Rerun Setup for component maintenance. Release adopted drivers before removing their stubs. See [KMDF support](using/kmdf.md) for framework removal.
- Record 0054 describes the NT 4.0 Add/Remove Programs entry. Record 0062 describes program group creation retries.
- `HOSTCTL wdm120 adopt` records the WDM driver's original service binding. `HOSTCTL wdm120 release` restores it.

## 8. Diagnostics

- **A shipped log collector.** `HOSTCTL log collect REPORT.TXT` writes a bounded plain-text report with the event log rings and an install and configuration snapshot (record 0145). See [Collect a diagnostic report](using/log-collect.md).
- **The common event log.** A common event ring with component tag, level and event name is record 0140. On NT, `HOSTCTL log events` prints it and `HOSTCTL log level N` sets the level; `LogLevel` and `LogMirror` are supplied by Setup (`docs/using/wdm-driver-host.md`, "Common events").
- **The Windows 9x log.** `WINWDM.386` and `WKW120.VXD` keep a 16 KB in-memory log. `KITCHK /LOG` saves `WINWDM.LOG` in the Windows folder, `KITCHK /LOGTEXT` writes `KITLOG.TXT`, and `KITCHK /TRACE=n` sets the trace bits (setup 1, irp 2, tick 4). Tracing is off by default in release builds, and the automatic save is off by default (record 0093; `docs/using/windows-9x-log.md`).
- **`HOSTCTL log` and `log /saved`** collect the NT host's log, which the host saves at shutdown into `SavedLog` (`docs/using/wdmhost-keys.md`).
- **`tools\KITCHK.EXE`** reports the installed target and checks the kit after installation (`docs/using/package.md`).
- Issues found in the field are recorded under `docs/issues/` (`AGENTS.md`).

## 9. Build and test model

Build: the kernel images and the host are built with MSVC 6.0 and the DDKs by `src/installer/build_msvc.py` on a Windows host; the Win16 and Win32 programs with Open Watcom 2 and the kit's own run time (`src/rt`, record 0023); the VMM image's assembly and link with NASM and JWlink; the installers with NSIS; MinGW-w64 provides the NSIS stub and DDK declarations (`AGENTS.md`, "Coding style"; records 0028, 0023). The Makefile and its fragments under `src/mk` run host tests; `make check` in `src/` builds and runs every host test the fragments add to `CHECK_TESTS`, runs the `selftest` of each script in `CHECK_SELFTESTS`, and runs `check-imports` (the import lists of the built images present, or the checker's self-test when none is built), plus the layout and mutation checks the fragments add to `check`; it builds no kernel image (`src/Makefile`, `src/mk/*.mk`). `scripts/` holds the repository's checks, described in `scripts/README.md`. Lanes write fragments of shared lists and a gather commit merges them (record 0032). See [build.md](build.md).

Tests, in two kinds:

- **Host tests** (`src/qa`, run by `make check`) cover the logic that runs on the build host: translation layers, state machines, loaders, the INF reader and the installers' decisions.
- **Guest readings** run the real images on QEMU guests of each system and are recorded in [testing/](testing/README.md). A record says what was read, on what, and whether it was an emulator or a real machine. An emulator reading is called that, and a single reading is called single; nothing is described as tested that was not (`AGENTS.md`, "How work is done"). Emulator readings, custom QEMU models included, may close any hardware exit; a reading on a real machine is extra evidence (maintainers: "Yes, for everything"; roadmap question 44).
- [Readings still owed](testing/untested-later-release.md) tracks the remaining guest checks.
- Test records carry no dates; they name the commit read and the versions of what was run.

## 10. How rdc-usb-windows sits on top

rdc-usb-windows is the layer above. Its USB drivers on Windows 95 and Windows NT 3.1 to 4.0 are WDM drivers that RDC WinWDM hosts: install RDC WinWDM first, restart, then install rdc-usb-windows (`docs/using/scope.md`; `README.md`). rdc-usb-windows retires its own NT host and relies on `WDMHOST.SYS` (maintainers; `docs/roadmap.md`, "Decided"); it writes the keys `WDMHOST.SYS` reads (maintainers: "rdc-usb-windows installer writes them (Recommended)"; `docs/using/wdmhost-keys.md`). It is an external dependency that rdc-usb-windows never bundles or copies in, and nothing here depends on the RDC USB repositories (`AGENTS.md`, "Purpose"). Windows 3.x is carried by rdc-usb-dos. On Windows 98 First Edition USB support uses the native WDM (`docs/using/scope.md`).

The hosted-driver interface that rdc-usb-windows relies on: the level the host reports (record 0006), the registry form (`wdmhost-keys.md`), WINUSB beside the host (record 0026), the controller inventory (record 0056), the early common-buffer reserve on NT 3.1 and 3.5 (record 0077), the hosted-child publication through CONFIGMG on Windows 95 (record 0059, proposed), the boot start (record 0035) and, on Windows 95, the gateway (record 0029) and the USB names (record 0073). The end-gate for the release that holds all of RDC WinWDM installs the released rdc-usb-windows package over this kit on each of Windows 95 and NT 3.1 to 4.0 and reads a keyboard, a mouse, a USB stick behind a hub  (`docs/roadmap.md`, task 7.8).

## 11. Later work

What the roadmaps name for later releases, with the status each carries today. These lists are the roadmaps' (`docs/roadmap.md`, `docs/roadmap-release-2.md`; `docs/using/release-notes.md`, "Known limits to state at the cut"); this section decides nothing.

Planned WDM work:

| Feature | Status | Source |
|---|---|---|
| Windows 95 pair rename: `PORTCLS.SYS` and `KS.SYS` to `RDCPCLS.SYS` and `RDCKS.SYS` | decided for a later lane (maintainers) | `AGENTS.md`, "Names" |
| Exact system-thread waits on Windows 98 SE and Me | record 0137 is agreed; the release build selects no wait provider and keeps the native waits; task 1.16 of the release 2 roadmap carries it, for the next version after 1.7; record 0191 (proposed) lists the evidence owed | `release-notes.md`; records 0137 and 0191; task 1.16 |

Open tasks the roadmaps carry beyond that, with their status:

- **Selective suspend on the driver host's USB bridge** (task 1.9, maintainers, question 690): `IOCTL_INTERNAL_USB_SUBMIT_IDLE_NOTIFICATION` is answered `STATUS_NOT_SUPPORTED` today; open, in the release 2 roadmap.
- **Exact WDM 1.30 and 6.00 on NT** (task 1.10, question 691): record 0086 (task 1.12) supplies approximate forms; what remains is making the approximate names exact (record 0090) and a default above 1.10 under record 0006's rule.
- **Windows 3.x.** The experimental host, the `WIN3` installer and their remaining WDM readings belong to release 3 (tasks 2.2-R and 2.3).
- **Readings and gates owed.** See task 7.8 and [Later-release readings](testing/untested-later-release.md).
