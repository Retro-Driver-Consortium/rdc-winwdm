# Architecture of RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

(Draft wording for the maintainers.)

This page is an overview for contributors and maintainers: what the parts of RDC WinWDM are, how they sit on each system, and what the roadmaps plan after 1.3. It explains [architecture.svg](architecture.svg), the drawing of the same parts, and it points at the design record or the user page that holds the detail. It decides nothing: every claim is traceable to a record in [design/](design/README.md), a page in [using/](using/install.md), `AGENTS.md` or a roadmap, named in brackets. Record numbers are four digits. A record's status is not repeated at every citation. Records cited here without a mark include proposed ones: 0059, 0064, 0066, 0068, 0069, 0070, 0071, 0073, 0080, 0081, 0083, 0084, 0087, 0088, 0089, 0090, 0100, 0111, 0112, 0114, 0116, 0117 and 0121 are proposed, and 0122 is agreed in part; each record's own status line is the authority. An agreed record is agreed under the maintainers' blanket decision (`AGENTS.md`, "How work is done").

Contents:

1. Purpose and scope
2. Systems and what each gets
3. The layers, system family by system family
4. WDM levels and the approximate mode
5. The NDIS layer
6. The KMDF stack
7. Class and media pieces
8. The installers and HOSTCTL
9. Diagnostics
10. Build and test model
11. How rdc-usb-windows sits on top
12. After 1.3

## 1. Purpose and scope

RDC WinWDM is a last-resort compatibility layer. It is a source-compatible subset of the Windows Driver Model for legacy x86 Windows, so that one driver source builds for the Windows Virtual Machine Manager (VMM) and for the NT I/O Manager, and so that unchanged WDM driver binaries load where the system has no WDM of its own (`AGENTS.md`, "Purpose"; record 0001).

Among the rules that define it (`AGENTS.md`, "The rules that define this repository"):

- **One source, two backends.** A WDM service is written once and supplied by the NT backend over the NT kernel and HAL, and by the VMM backend over the VMM and its VxDs (`docs/using/source-interface.md`; record 0022).
- **Beside, not instead.** No system file is replaced or removed and no system's NDIS is taken over; the NDIS work sits beside each system's own NDIS (maintainers: "option B"; record 0002).
- **Detect, do not assume.** What a system carries (its WDM loader on Windows 98, its NDIS version, its HAL's PCI support) is found at run time, not inferred from the version number.
- **One stack per controller.** A controller is driven by WINUSB's bridge or by a hosted host controller driver, never both (maintainers: "Either, never both on one controller (Recommended)").

A host reports a level only once that level is implemented on it (record 0006), and a level setting can only lower what is reported (`docs/using/maximum-level.md`).

What it is not: it carries no framework file of Windows. `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` here are this project's own code with the framework's names and exports (`AGENTS.md`, "The rules"; records 0003, 0033). It replaces nothing on a system that already has a provider of the same name; the optional class modules are for a system with none (`docs/using/source-interface.md`, "Kernel Streaming on native NT"). Third-party drivers (WDM function and bus drivers, NDIS 5 and NDIS 6 miniports, KMDF clients) are supplied separately by the user and loaded unchanged; the drawing shows them as its own box.

Windows 3.x in 386 enhanced mode has an experimental host and a protected-mode NDIS plan; both are work for a later release and are described in section 12 (`docs/using/win3x-driver-host.md`; `docs/roadmap-release-2.md`).

## 2. Systems and what each gets

The drawing groups the systems into families. The table says what each family gets in 1.3, from `docs/using/install.md` (the installer tables), `docs/using/scope.md` and `docs/using/ndis.md`.

| System | WDM | NDIS | Loader or host |
|---|---|---|---|
| Windows 95 retail and OSR2 | 1.00 default; 1.05, 1.10, 1.20 with the approximate opt-in; 6.00 with its own approximate option | optional layer 5.0, 5.1 (default) or 6.20 | `WINWDM.386`, a VxD with its own PE loader (records 0004, 0029) |
| NT 3.1, 3.50, 3.51, 4.0 | 1.00, 1.05, 1.10 (default); 1.20 and 6.00 approximate | optional layer 5.0, 5.1 (default) or 6.20 | `WDMHOST.SYS`, the driver host (records 0003, 0086) |
| Windows 98 First Edition | native 1.00 plus optional `WKW120` exports | native 4.1; optional 5.0 supplement `WKN50F.SYS` carrying 5.1 names | `WKW120.VXD` supplement beside `NTKERN.VXD` (record 0039) |
| Windows 98 Second Edition | native 1.00 plus optional `WKW120` exports | native 5.0; optional 5.1 `WKN51` with adoption; NDIS 6.20 by route B (`WKN6R.SYS`) | same |
| Windows Me | native 1.05 plus optional `WKW120` exports | native 5.0; optional 5.1 `WKN51` with adoption; NDIS 6.20 by route B (`WKN6R.SYS`) | same |
| Windows 2000 | native 1.10; approximate 1.20 and 6.00 for adopted drivers | native 5.0; optional 5.1 `WKN51` with Setup adoption; NDIS 6.20 by route B (`WKN6.SYS`, record 0089, section 3a) | `WKW120.SYS` and loader stubs (records 0039, 0087) |
| Windows XP and Server 2003, x86 and x64 | native; 6.00 for adopted drivers by opt-in | native 5.1; NDIS 6.20 by route C and a WPA child Setup | loader stubs `WKS600L.SYS`, `WKS600U.SYS`; `WKN6.SYS` (records 0087, 0088, 0089) |
| Windows Vista, 32-bit | native; Windows 7 additions for adopted drivers (WDM 6.00) | native 6.0 or 6.1; NDIS 6 adoption (route D) is not part of 1.3 | loader stubs (records 0087, 0088) |

Notes on the table:

- Windows 98 First Edition, Second Edition and Me carry a WDM of their own, so RDC WinWDM is not required there for WDM; it adds names system-wide through the supplement (`docs/using/scope.md`; record 0039).
- On 64-bit Vista, Setup refuses WDM 6.00 before staging any payload; the signed stub for it moves with route D to the next release (maintainers; `docs/using/install.md`; `docs/using/release-notes.md`, "Known limits to state at the cut").
- Windows 7 and later are outside the adopted-driver option (`docs/using/install.md`).
- Windows 3.0, 3.1 and Windows for Workgroups 3.11 are not part of 1.3 (section 12).

## 3. The layers, system family by system family

### 3.1 NT 3.1 to 4.0: WDMHOST.SYS and its driver-host model

NT 3.1 to 4.0 have no WDM of their own, so `WDMHOST.SYS` hosts unchanged WDM driver binaries on x86 NT 3.1 through 4.0 (record 0003; `docs/using/wdm-driver-host.md`):

- It maps each image itself, so NT 3.1's rejection of 32-byte section alignment and of missing kernel exports no longer stops a driver before its entry point.
- Imports link against the running `NTOSKRNL` and HAL first; the names those kernels lack come from the host.
- It gives each driver its own driver object and runs a small Plug and Play manager. It enumerates the PCI bus, makes a physical device object for each function whose ID matches the driver's INF, assigns resources through the HAL (or the firmware BARs where NT 3.1 has no PCI bus handler), and sends the query-capabilities, start and power requests (record 0003). Published PCI functions and the buses behind a walked bridge are handled for PCI hot plug (record 0037); the controller inventory is `HOSTCTL controllers` (record 0056).
- It hosts bus drivers, their children and filters, with removal, restart and shutdown (records 0003, 0047, 0048). `HOSTCTL tree` prints the host's device tree.
- Hosted PortCls and KS give audio and capture (section 7).
- The level it reports is 1.10 on every NT release (maintainers: "Report 1.10 (Recommended)"; record 0003, section 3.7). The WDM 1.20 and 6.00 services are the approximate opt-ins of section 4.

NT-specific correctness work that shaped the host: the early common-buffer reserve on NT 3.1 and 3.5, whose HAL keeps common buffers below 16 MB (record 0077), the volatile Services key on 3.50 and 3.51 (record 0092), executive resources on 3.1 (record 0096), executive and dispatcher audit fixes (record 0097), stack, callback, power, handle and PCI services (record 0105), registry operations and native bindings (record 0098), locked-page user mappings (record 0103), security services and synchronization timers (record 0107), the SpecifyCache family and large pages on NT 4.0 (records 0066 to 0068), and the module-list read (record 0124). The host's early start and the boot provider are record 0035.

The registry keys are the interface to the installer (maintainers: "rdc-usb-windows installer writes them (Recommended)"; record 0003, section 3.12; `docs/using/wdmhost-keys.md`):

| Key | What |
|---|---|
| `Services\WDMHOST` | the host's own service: `Type`, `Start` (3 on demand, 1 or 2 for system start), `ErrorControl`, `ImagePath`, `DisplayName` |
| `Services\WDMHOST\Drivers\<NAME>` | one key per hosted driver: `ImagePath`, `HardwareIds`, `Start` (4 means not loaded), `WdmLevel`, `PortQuirks`, and an `AddReg` subtree holding the INF's settings |
| `Services\WDMHOST\Devices`, `Interfaces` | what the host keeps for itself, made again at each start |
| `Services\WDMHOST` level values | `WdmMaxLevel`, `NdisMaxLevel`, `WdmLevel`, `IgnoreLevels`, `WdmApproximate`, `LevelsPending` (record 0006) |
| `BootQuietMs`, `BootWaitMs`, `BootDiskWaitMs` | the system-start waits for a boot disk behind a hosted driver (record 0035) |
| `winusbnt` service (read only) | WINUSB's `Start`, `DisableControllers`, `DisableTbt`, so one controller has one stack (record 0026) |

USB reaches hosted drivers in two ways. Where WINUSB's NT driver is installed the host registers as its client, so an INF match on `USB\VID_xxxx&PID_yyyy` starts a hosted driver on a USB PDO and requests become WINUSB calls (record 0026). Alternatively a hosted host controller driver, such as rdc-usb-windows' controller driver, owns the controller. One controller is driven by one stack, never both (maintainers: "Either, never both on one controller (Recommended)").

`HOSTCTL.EXE` is the command-line face of the host: `install`, `start`, `boot`, `host register`, `list`, `tree`, `level`, `maxlevel`, `wdm120`, `kmdf`, `ndis6`, `ndis51`, `controllers`, `usb`, `log`, `wave` and `midi` (`docs/using/wdm-driver-host.md`).

### 3.2 Windows 95: WINWDM.386

Windows 95 has no WDM. `WINWDM.386` is a VxD that contains a PE loader for x86 WDM driver images and supplies the kernel names over VMM services (records 0004, 0020). Its facts:

- It loads drivers with its own loader on every Windows 95, with or without the USB supplement's `NTKERN.VXD` (maintainers: "Bypass: own loader (Recommended)"; record 0004).
- It finds PCI devices through CONFIGMG, gives resources and interrupts through VPICD and starts them (record 0004). PCI bus data and resource reports are exact (records 0064, 0065). Chain DMA and shared interrupts for PCI NDIS 6 miniports are record 0120.
- Hosted drivers get file access through a file worker made once the Win32 kernel is up (records 0008, 0021), structured exceptions (record 0007), module lookup for libraries a driver imports (records 0020, 0024; `docs/using/vmm-libraries.md`), device filters (record 0051) and the dispatcher, stall and mapping rules (records 0052, 0094).
- Sleep and shutdown follow an APM-aware pass (record 0038). Child start is queued during driver registration (record 0132).
- Win32 programs reach hosted drivers through the gateway device `\\.\WDMKIT`, since Windows 95 does not route `CreateFile` on a driver link (record 0029; `docs/using/vmm-gateway.md`). Stream pins go through it too (record 0053).
- It reports WDM 1.0 by default and supplies the 1.10 names separately (`docs/using/release-notes.md`).
- Its diagnostics are the log ring and the trace switch (section 9).

### 3.3 Windows 98 and Me: the WKW120.VXD supplement

These systems have WDM through `NTKERN.VXD`, so RDC WinWDM does not host there. The WDM 1.20 supplement `WKW120.VXD` with `WKW120.SYS` adds kernel names system-wide, as an opt-in made at Setup (records 0039, 0041, 0042, 0109; `docs/using/approximate-apis.md`):

- The supplement is system-wide, not per driver. On 98 First Edition it supplies exports beside the native 1.00; on Me the native level is 1.05.
- `IoIsWdmVersionAvailable` keeps giving the native answer: a driver that needs 1.10, 1.20 or 6.00 through that call still refuses to load, so drivers must probe the exports they need (`docs/using/release-notes.md`, "Limits of the code").
- The bindings are exact where the system allows and refused with a reason where not (record 0109). Exact system-thread waits on 98 Second Edition and Me are record 0137 (agreed): the release build selects no wait provider, so in 1.3 the 98 family keeps NTKERN's native waits and the native WDM answer, and the release notes list exact waits as a later release (section 12).
- The supplement can carry the own KMDF pair in its cold table on 98 SE and Me (record 0146; section 6).
- `HOSTCTL`, placed in `SYSTEM\WKN51` with the NDIS layer, adopts miniports (section 5); the WDM supplement is system-wide and needs no per-driver adoption here.

### 3.4 Windows 2000, XP, Server 2003 and Vista: loaders and adoption

Windows 2000 and later have a WDM; what they lack is newer kernel names. RDC WinWDM serves them by adoption, per driver:

- On Windows 2000 the WDM 1.20 supplement `WKW120.SYS` and its loader stubs give an adopted driver the 1.20 services Windows 2000 lacks; every other driver is Windows 2000's own and is told 1.10 (record 0039; `docs/using/release-notes.md`). The Windows 2000 stubs are `WKW120L.SYS` for a driver that imports only the kernel and HAL, `WKW120U.SYS` for one that also imports `USBD.SYS`, and `WKW120A.SYS` for an AVStream driver that imports `KS.SYS` and `USBD.SYS` (WDM 1.20 only, without the 6.00 and KMDF tier); the WDM 6.00 stubs for XP, Server 2003 and Vista are `WKS600L.SYS` and `WKS600U.SYS` by the same letters (record 0039, section 3.2; record 0088; `src/installer/build_msvc.py`, groups `w120` and `w600s`).
- On Windows 2000, XP, Server 2003 and 32-bit Vista, WDM 6.00 (the Windows 7 level) is an opt-in for adopted drivers. The loader stub binds the driver's imports; `HOSTCTL wdm120 600` is the only command that writes level 6.00 (maintainers, question 750), and `HOSTCTL wdm120 adopt SERVICE` adopts a stopped driver (records 0039, 0087, 0088).
- On Windows 2000, adoption gives each service its own copy of the chosen stub in `System32\Drivers`, named `WK`, the stub's letter and five hexadecimal digits from a hash of the service name, and records the original `ImagePath` for the release (record 0039, section 3.2; record 0044 does the same for the NDIS 5.1 stubs). On XP, Server 2003 and Vista the service's `ImagePath` names `WKS600L.SYS` or `WKS600U.SYS` itself (record 0088).
- The adopted-driver KMDF 1.11 framework is loaded by the same stubs (record 0099), including x64 carriers (record 0127).

## 4. WDM levels and the approximate mode

The levels RDC WinWDM can report, and where, are set by record 0006, which defines the reported level, its override and its ceiling (section 13 of that record).

| Level | Meaning | Where |
|---|---|---|
| 1.00 | the floor a release must complete (`AGENTS.md`) | Windows 95 default; all backends can be capped to it |
| 1.05, 1.10 | WDM 1.10 first (maintainers: "1.20 (XP) target, 1.10 first (Recommended)"); its surface is record 0005 | NT host reports 1.10 |
| 1.20 | the Windows XP level, the target (record 0063 for the XP standard; records 0039 to 0042 for the supplements) | opt-in on 95 and NT, supplement on the 98 family and 2000 |
| 6.00 | the Windows 7 level, approximate (records 0083, 0086, 0087, 0088) | opt-in on 95, NT 3.1 to 4.0, the 98 family, 2000, XP, 2003, 32-bit Vista |

The approximate mode is the opt-in that supplies services of a level the system lacks, some of them approximations, and is documented per name in `docs/using/approximate-apis.md`:

- It is a system-wide option set in Setup (`/WDM120`, `/WDM=1.20` or `/WDM=6.00`) or manually (`WdmApproximate` = 1 for 1.20, 2 for 6.00) (`docs/using/install.md`; `docs/using/wdmhost-keys.md`).
- The inventory classifies each name in each system's column as exact (`ok`), approximate and bound by default (`A`), bound but unchecked (`P`), bound only under the option (`O`), or not provided (`N`) (`docs/using/approximate-apis.md`, "How to read it").
- Making the approximate names exact in 1.3 is record 0090 (proposed); the 98-family bindings are record 0109; Windows 95 resource reports and PCI bus data are exact by records 0064 and 0065.
- `WdmMaxLevel` and `NdisMaxLevel` can only lower what is reported. They are read when the system starts. A `LevelsPending` mark guards a start that did not finish: the level settings are ignored for the next start (`docs/using/maximum-level.md`; record 0006).
- On Windows 98 and Me the 6.00 option adds services and keeps the system's WDM level (`docs/using/maximum-level.md`).
- XP debug-print formatting and the startup filter masks are record 0108.

## 5. The NDIS layer

The decision is "option B": RDC WinWDM sits beside the system's NDIS, hosts NDIS 5 miniports and presents each to the system as an ordinary miniport of the system's own NDIS version. NDIS 3.0 and 4.0 miniports, full MAC drivers and Windows 95's VxD drivers keep loading through the system's own NDIS; protocols are unchanged (`docs/roadmap.md`, "Decided"; record 0002). The NDIS layer is an optional installer component, off by default (record 0031; maintainers on the installer's choice).

### 5.1 NDIS 5 and 5.1 hosting

- **Windows 95 and NT 3.1 to 4.0.** `WKNDIS.SYS` is the NDIS 5 miniport host, one image loaded as the module `ndis.sys` on both backends. It reports 5.1 by default or 5.0 when capped (records 0030, 0043). Translators present each adapter to the system's own NDIS: `WKNDIS95.SYS` (Windows 95, an NDIS 3.1 VxD miniport), `WKNDIS3.SYS` (NT 3.50 to 4.0, an NDIS 3.0 miniport) and `WKNDIS31.SYS` (NT 3.1, a full MAC driver) (record 0030). PCI NIC hosting, as built, is record 0110 and the hardware names of NDIS 5.1 PCI adapters are record 0069. Windows 95 completes each send once the host holds its copy (record 0125). The superseded receive-through-interrupt idea is record 0091.
- **Windows 98 First Edition.** `WKN50F.SYS` is the optional NDIS 5.0 supplement that also supplies 5.1 names; the miniport registers at 5.0 and Setup keeps the 5.1 radio disabled (record 0044; `docs/using/ndis.md`).
- **Windows 98 Second Edition and Me.** `WKN51.VXD` with `WKN51R.SYS` and companion images routes a miniport that the system's own NDIS loads as NDIS 5.0; the full `NDIS.VXD` export table lookup is designed in record 0070 (proposed; task 6.12, a later release) and the cold-start load order is record 0080. The adopted image is read through the PE-loader companion (record 0082), buffers are NT-form MDLs (record 0129), and the Intel 4965 NDIS 5 additions are record 0138. `HOSTCTL ndis51 adopt NNNN` and `release NNNN` bind and free an adapter (`docs/using/ndis.md`).
- **Windows 2000.** `WKN51.SYS` and its variants adopt a miniport service with a per-service stub copy, so Windows 2000 loads an NDIS 5.1 miniport as 5.0 (record 0044; KMDF NDIS drivers on it are record 0071).
- The supplicant's protocol doors sit alongside (section 5.4).

### 5.2 NDIS 6.20 routes A to D

NDIS 6.20 (the Windows 7 level, with 6.0 and 6.1 miniports along) is planned for every system below Windows 7, and in 1.3 is hosted on all of them but Windows 98 First Edition and Vista (section 12), as an NDIS 6 layer that is an NDIS 5 miniport (maintainers: "add NDIS 6 to v1.3, target level 6.20"; "Have them all support OSes lower than them till NT 3.x."; record 0085, section 1). It is built as the layer `WKNDIS6.SYS` or the loader `WKN6.SYS`, depending on the route (record 0085, section 3.9; record 0089). Four routes, by what the system's native NDIS is:

| Route | Systems | Native NDIS | Parts | Record |
|---|---|---|---|---|
| A | Windows 95; NT 3.1, 3.50, 3.51, 4.0 | 3.x or 4.0 | `WKNDIS6.SYS` over the NDIS 5 host `WKNDIS.SYS` and a translator | 0085, 0112, 0120 |
| B | Windows 98 SE, Me; Windows 2000; Windows 98 First Edition (B-FE, 4.1) | 5.0 (FE 4.1) | `WKN6R.SYS` (98 family) and `WKN6.SYS` over native NDIS 5.0 (2000) as routed stubs; the FE stub is a design (section 12) | 0089, 0119, 0128 |
| C | Windows XP, Server 2003, x86 and x64 | 5.1 | `WKN6.SYS` registering deserialized 5.1 characteristics, with a carrier on x64 | 0089, 0118, 0121 |
| D | Windows Vista, x86 and x64 | 6.0 or 6.1 | the adoption layer over native NDIS 6 | 0089, section 5 |

The shared parts:

- The layer translates net buffer lists and packets both ways, OID requests, status indications and the miniport state machine (record 0085, sections 3.4 to 3.7). It cites the names the images import in a table (section 3.8) and holds an explicit contract set (section 3.8a).
- Route A serves USB and PCI adapters, PCI through the resources, interrupts and DMA that `WKNDIS.SYS` supplies (records 0110, 0112, 0120). Windows 95 has its own KMDF route for route A USB miniports (record 0123; section 6). Large NDIS allocations on NT 4.0 are a route A amendment (record 0085, section 12).
- Route B on Windows 98 SE and Me has an automatic adoption (record 0135), a tagged allocation reserve (record 0134) and native firmware filenames (record 0136); the exact system-thread waits of record 0137 are not active in the release build (section 3.3). `HOSTCTL ndis6 adopt` and `release` bind each adapter, and the converted INF carries the adoption hook (`docs/using/ndis.md`, "Route B on Windows 98 SE and Me").
- On Windows 95 retail, `RDCN95.SYS` is a per-adapter loader stub that `NDIS.VXD` loads in place of a native miniport that imports `NdisGetCurrentSystemTime`, which retail lacks; it supplies the name and loads the vendor image (record 0151; `docs/using/ndis.md`). The drawing shows it inside route A.
- Route C on x64 runs the vendor image inside a carrier that the system loads (record 0121).
- Route D on Vista detects the native level, leaves a registration that the native NDIS accepts on the native path, and otherwise submits revision 1, minor 0 characteristics (record 0089, section 5). Route D is not in 1.3 (section 12); the drawing shows it dashed, and shows route B's NDIS 6 part, `WKN6R.SYS`, for Windows 98 Second Edition and Me only.
- Failed-initialize rundown of timers and work items is record 0144. Intermediate-driver names are approximate (`docs/using/approximate-apis.md`).
- NDIS 6.30 is above the 1.3 level and not planned; the ceiling for 1.3 is 6.20 (maintainers: "Stop at 6.20 to free up capacity"; record 0085, section 3.11 tolerates 6.30 through 6.89 on route A).

`NdisGetVersion` defaults to 6.20 for the installed layer; the `NdisMaxLevel` setting lowers it (record 0085, section 3.9). The Kernel-mode CNG stand-in `RDCCNG.SYS` supplies the BCrypt names some Windows 7 drivers import (record 0116; `docs/using/ndis.md`). Setup's choice of 6.20, its ownership records and rollback are record 0117. XP SP3 x86 readings so far are emulator readings (`docs/using/ndis.md`, "NDIS 6.20 drivers on Windows 2000, XP and Server 2003").

### 5.3 The Native Wi-Fi face

A Native 802.11 miniport (NDIS 6 with the Windows 7 802.11 interfaces) is presented as an NDIS 5.1 Wi-Fi adapter by a face (`wkn6wifi.c`, `wkn6wglue.c`) that is a build option of the NDIS 6 layer, linked into the hosted layer, the Windows 2000 routed layer, the 98 SE and Me route B stub and route C (`docs/using/ndis.md`; records 0115, 0122). Scan completion is record 0141 and no scan while connected is record 0143. In 1.3 the face serves NT 3.1 to 4.0, Windows 95, 2000, XP and Server 2003, x86 and x64; on 98 Second Edition and Me the claim is limited to the Intel 4965 with its Windows 7 `netw5v32.sys` driver; 98 First Edition and Vista come in the next release (record 0122, section 6.5; `docs/using/release-notes.md`, "Scope"). Each system's own Wi-Fi client is used where it exists (record 0122). Status: record 0115's own status line says agreed; record 0122's says agreed in part (route A), its other route sections proposed. The 4965's join on 98 Second Edition is tracked in issue 0015 (`docs/issues/0015-intel4965-98se-join-handler.md`).

### 5.4 The WPA and WPA2 supplicant

One supplicant serves every NDIS 5 Wi-Fi miniport that implements the WPA OIDs through the standard 802.11 OIDs (maintainers: "Plan it now"; record 0036). Its base is wpa_supplicant 2.11 (maintainers: "wpa_supplicant (Recommended)"; `docs/legal-provenance.md`). The ceiling is WPA2; a WPA3 transition network is joined over WPA2 and a WPA3-only network cannot be joined (maintainers: "WPA2 + transition mode only (Recommended)"). It joins WPA-PSK, WPA2-PSK, open and WEP networks; there is no WPA-Enterprise (`docs/using/known-limitations.md`).

The supplicant reaches each system by a door (the drawing's "protocol doors"):

| System | Door |
|---|---|
| Windows 95, NT 3.1 to 4.0 | the NDIS layer, `WKNDIS.SYS` |
| Windows 98, Me | `WKNWPA.VXD`, placed by Setup and added by hand in the network settings from the kit's `NDIS` folder (`docs/using/wireless.md`) |
| Windows 2000, XP, Server 2003 (x86, x64) | `WKNWPAP.SYS` (the x64 source `WKNWPA64.SYS`) |

Programs: `WKWPA.EXE` (one program before logon on Windows 9x), the service `WKWPASVC.EXE` on the NT family, and `RDCWPA3.EXE` on NT 3.x (`docs/using/package.md`; the drawing). Pipe authentication and service lifecycle are record 0075; the random fallback on legacy Win32 is record 0076; start-up and shutdown hazards on 95, 98, Me are record 0078; Windows 95 RTM timing deltas are record 0133; the Wireless networks window and its icons are record 0114; the Wi-Fi client windows below XP are record 0126; open association with an omitted authentication algorithm is record 0130 (`docs/using/wireless.md`). On XP and Server 2003 the supplicant must be the only configurer of an adapter, so Windows' Wireless Zero Configuration is told to let go (`docs/using/wireless.md`, "Windows XP and Server 2003"). The supplicant is offered only with the NDIS layer on Windows 95 and NT, and on 98 First Edition; on 98 SE, Me and 2000 it can use the system's native NDIS (`docs/using/scope.md`).

## 6. The KMDF stack

Many Windows 7 drivers are KMDF clients (1.9 and 1.11). RDC WinWDM serves them on every system below the system's own framework, by two routes (maintainers: KMDF 1.9 goes into v1.3 on all systems; record 0084).

- **Microsoft's route.** The vendor package's own `wdfldr.sys` and `wdf01000.sys` are used, never distributed with RDC WinWDM. On NT 3.1 to 4.0 the host runs a driver that imports `wdfldr.sys` (record 0086); DESKTOP Setup on NT 4.0 can lay KMDF 1.9 from Microsoft's coinstaller on Microsoft's licence terms (record 0100). `HOSTCTL kmdf extract` lays the files from a coinstaller; `HOSTCTL kmdf status` prints the configured route (`docs/using/wdm-driver-host.md`). On 9x, WKWDFX lays the pair and its install recovery is record 0095; the Microsoft framework's PE headers are rewritten on the local copies only, a limited exception that ends when the own framework serves these systems (`AGENTS.md`, "Third-party material and provenance"; record 0084).
- **The own route.** The kit carries its own `WDFLDR.SYS` and `WDF01000.SYS`, built from Microsoft's MIT-licensed WDF source (`src/kmdf`; record 0101; `docs/legal-provenance.md`, "The KMDF framework"). Setup defaults to the own pair when it matches the system, and `/KMDF=none` skips it (`docs/using/ndis.md`, "NDIS 6.20 drivers on Windows 2000, XP and Server 2003"). The kit's `KMDF` folder holds the pair, with `WKWDFH.SYS` and `WKWDFB.SYS` and a package manifest; `WKWDFH.SYS` is the demand-start owner (service `WkWdfH`, loaded from the installed kit) and `WKWDFB.SYS` the boot-start publisher (service `WkWdfBoot`, in `System32\Drivers`, Boot Bus Extender group), which publishes `Boot\Ready` before the stubs choose a pair; on NT 4.0 and on NT 3.1 to 3.51 with a route control key, `WDMHOST.SYS` publishes its own boot capture (record 0101; `docs/using/ndis.md`). The pair is placed under `KMDF/<build>/` in the installed kit (`KMDF/amd64-<build>/` for amd64). XP x64 and Server 2003 x64 use carriers with a translated unwind table (record 0127); Vista x64 uses its native framework.
- **Windows 98 SE and Me own route.** The WKW120 supplement selects a pair at boot from `Control\WkWdf` (`Route` = `own` or `microsoft`), maps the loader when IFSMgr is ready, and checks the active build's size and SHA-256 before each map (`docs/using/kmdf-98-own-route.md`). Setup's KMDF component, offered unticked, installs the pair, the detector `WKDPROV.SYS`, the metadata and the selection, with the WDM supplement at 6.00, and the supplement's cold table carries the build so a vendor driver adopted through route B binds at its first start (record 0146). Setup does not offer the route on 98 First Edition.
- **Windows 95 own route.** The own pair runs on `WINWDM.386`'s loader for route A USB NDIS 6 miniports (record 0123).
- **Windows 2000.** KMDF 1.9 and 1.7 NDIS drivers under WinWDM are record 0071; the 2000 readings are `docs/testing/kmdf-2000-readings.md`.

Under the drawing's "Own KMDF" box, Microsoft's own files remain the other route. The drawing lists where the own pair applies (Windows 95, NT 4.0, 98 SE and Me where owed, 2000, XP and Server 2003 including x64), where it is an option installed by hand with `KMDF\WKWDFX.EXE` and read on emulators (NT 3.1 to 3.51, where Microsoft's framework stays the default), and that on Vista the own pair serves adopted drivers only; 98 First Edition has no own route in 1.3; `WKDPROV.SYS` is the 98 SE and Me detector.

## 7. Class and media pieces

- **PortCls and KS.** `PORTCLS.SYS` and `KS.SYS` are this project's own code with the framework's names; the host's PortCls implements adapter initialization, WavePci, WaveCyclic and Topology ports (`docs/using/wdm-driver-host.md`; records 0003, 0106). A hosted subdevice is a KS filter with pins. On Windows 95 the same code is built as a library `WIN95/PORTCLS.SYS` for the VMM backend (`docs/using/known-limitations.md`). The Windows 95 pair is decided to become `RDCPCLS.SYS` and `RDCKS.SYS` in a later lane (`AGENTS.md`, "Names"); the other stand-ins keep their names, and new stand-ins take an rdc prefix (the first is `RDCCNG.SYS`, record 0116).
- **STREAM.SYS.** The stream class as a library for hosted minidrivers on Windows 95 and NT 3.1 to 4.0 (record 0033).
- **AVStream.** AVStream for selected XP capture minidrivers, the first target the Windows XP SP3 `usbvideo.sys` for UVC cameras (record 0050; `docs/using/avstream.md`). It runs on hosted NT; Windows 95 release images refuse the video operations; pin stop on close is record 0058. IEEE 1394 audio and video drivers are refused on NT 3.1 to 4.0 by name (`docs/using/release-notes.md`).
- **Hosted WinMM.** `WDMWAVE.DLL` registers a hosted wave filter as a waveOut or waveIn device, and `HOSTCTL midi install` registers a hosted streaming MIDI pin (record 0049; `docs/using/hosted-winmm.md`). On Windows 95 the Win16 wave driver `WDMWAV16.DRV` is carried (`docs/using/package.md`).
- **USBD.SYS.** A `usbd.sys` file in the system's folders is used before the host's own, on both backends (record 0024); the Windows 95 `USBD` names are record 0073.
- **Device lists.** The driver host's tree and the gateway's nodes carry a class and capabilities (record 0034).

## 8. The installers and HOSTCTL

The kit is the zip `rdc-winwdm-<version>.zip`; there is no installation disk (record 0027; `docs/using/package.md`). The parts, by what each is (records 0031, 0081; the drawing's top row):

| Piece | Role |
|---|---|
| `SETUP.EXE` at the top | the starter: reads the system and starts the child installer in the folder beside it (record 0081) |
| `NT3\SETUP.EXE` | the Program Manager wizard for NT 3.1 to 4.0 (records 0031, 0054, 0060, 0062) |
| `DESKTOP\SETUP.EXE` | the NSIS installer for 95, 98, Me, NT 4.0 and 2000 with Explorer; also run on XP, Server 2003 and 32-bit Vista to choose WDM 6.00 for adopted drivers |
| `DESKTOP\WPA\SETUP.EXE` | the child for the WPA supplicant on XP and Server 2003, x86 and x64, which also offers the NDIS 6.20 component for Windows 2000 SP4 x86, XP SP3 x86, and XP x64 and Server 2003 x64 SP2, where Setup places the kit's amd64 KMDF pair itself (record 0117; `docs/using/ndis.md`) |
| `HOSTCTL.EXE` | levels, adoption, KMDF route, log collect; staged at the top of the kit and in the installed folder |
| `INFCONV.EXE`, `INFCONVC.EXE` | the RDC INF Converter, rewriting a newer system's driver package for the running or chosen system (record 0111) |

How Setup behaves:

- WDM choices and NDIS choices are kept apart on the Reported levels page. The levels are WDM 1.00 to 6.00 and NDIS 5.0, 5.1 or 6.20, with the NDIS group greyed until the layer is selected (`docs/using/install.md`).
- The NDIS layer, the supplicant and KMDF are components, each unticked by default except where noted; the supplicant's box starts unticked even when 5.1 is chosen (maintainers; `docs/using/install.md`).
- Exit codes are 0 completed, 1 cancelled, 2 stopped or refused, 3 (98 and Me) WDM 1.20 supplement could not be replaced. A silent run writes `WINWDM-SETUP.LOG` where it can.
- Maintenance reruns the same Setup to add or remove a component; `/S /NDIS /WPA` adds and `/REMOVE-NDIS`, `/REMOVE-WPA`, `/REMOVE-KMDF` remove. Removing NDIS removes the supplicant on 95 and NT (`docs/using/install.md`, "Changing installed components").
- Rollback: Setup records the NDIS 6.20 layer it installed with size and SHA-256 and removes only that file; if it fails before saving levels it takes back what it placed (record 0117). WKWDFX's standalone installs have a recovery (record 0095). The uninstaller refuses to remove NDIS, the supplement or the kit while an adoption or pending cleanup remains (`docs/using/install.md`).
- The NT 4.0 Add/Remove Programs entry is record 0054; group creation retries are record 0062; the NT 3.x import-list variants are record 0060.
- Adoption is the repeated pattern: `HOSTCTL wdm120 adopt`, `HOSTCTL ndis51 adopt` and `HOSTCTL ndis6 adopt` each record what they changed and `release` restores it. The adopted driver is released before its stub is removed.

## 9. Diagnostics

- **A shipped log collector.** `HOSTCTL log collect REPORT.TXT` writes a bounded plain-text report (1 MiB) with the event log rings, the NDIS and Wi-Fi state, and an install and configuration snapshot (record 0145; `docs/using/log-collect.md`). Network names are represented by a hash prefix on the NT family. It leaves drivers and state alone and refuses to overwrite an existing file.
- **The common event log.** A common event ring with component tag, level and event name is record 0140. On NT, `HOSTCTL log events` prints it and `HOSTCTL log level N` sets the level; `LogLevel` and `LogMirror` are supplied by Setup (`docs/using/wdm-driver-host.md`, "Common events").
- **The Windows 9x log.** `WINWDM.386` and `WKW120.VXD` keep a 16 KB in-memory log. `KITCHK /LOG` saves `WINWDM.LOG` in the Windows folder, `KITCHK /LOGTEXT` writes `KITLOG.TXT`, and `KITCHK /TRACE=n` sets the trace bits (setup 1, irp 2, tick 4). Tracing is off by default in release builds, and the automatic save is off by default (record 0093; `docs/using/windows-9x-log.md`).
- **`HOSTCTL log` and `log /saved`** collect the NT host's log, which the host saves at shutdown into `SavedLog` (`docs/using/wdmhost-keys.md`).
- **`KITCHK.EXE`** reports the installed target and checks the kit after installation (`docs/using/package.md`).
- Issues found in the field are recorded under `docs/issues/` (`AGENTS.md`).

## 10. Build and test model

Build: the kernel images and the host are built with MSVC 6.0 and the DDKs by `src/installer/build_msvc.py` on a Windows host; the Win16 and Win32 programs with Open Watcom 2 and the kit's own run time (`src/rt`, record 0023); the VMM image's assembly and link with NASM and JWlink; the installers with NSIS; MinGW-w64's GCC stays only for a compile-only layout check and for the WPA library (`AGENTS.md`, "Coding style"; records 0028, 0023). The Makefile and its fragments under `src/mk` run host tests; `make check` in `src/` builds and runs every host test the fragments add to `CHECK_TESTS`, runs the `selftest` of each script in `CHECK_SELFTESTS`, and runs `check-imports` (the import lists of the built images present, or the checker's self-test when none is built), plus the layout and mutation checks the fragments add to `check`; it builds no kernel image (`src/Makefile`, `src/mk/*.mk`). `scripts/` holds the repository's checks, described in `scripts/README.md`. Lanes write fragments of shared lists and a gather commit merges them (record 0032). See [build.md](build.md).

Tests, in two kinds:

- **Host tests** (`src/qa`, run by `make check`) cover the logic that runs on the build host: translation layers, state machines, loaders, the INF reader and the installers' decisions.
- **Guest readings** run the real images on QEMU guests of each system and are recorded in [testing/](testing/README.md). A record says what was read, on what, and whether it was an emulator or a real machine. An emulator reading is called that, and a single reading is called single; nothing is described as tested that was not (`AGENTS.md`, "How work is done"). Emulator readings, custom QEMU models included, may close any hardware exit; a reading on a real machine is extra evidence (maintainers: "Yes, for everything"; roadmap question 44).
- **Real-machine readings** are separate: the 1.3 release notes list a real TP-Link T2UB Wi-Fi adapter reading with its vendor's unmodified Windows 7 driver as owed on each Wi-Fi system (`docs/using/release-notes.md`, "Scope"; record 0122, section 6.5). The readings still owed are in `docs/testing/untested-later-release.md`.
- Test records carry no dates; they name the commit read and the versions of what was run.

## 11. How rdc-usb-windows sits on top

rdc-usb-windows is the layer above. Its USB drivers on Windows 95 and Windows NT 3.1 to 4.0 are WDM drivers that RDC WinWDM hosts: install RDC WinWDM first, restart, then install rdc-usb-windows (`docs/using/scope.md`; `README.md`). rdc-usb-windows retires its own NT host and relies on `WDMHOST.SYS` (maintainers; `docs/roadmap.md`, "Decided"); it writes the keys `WDMHOST.SYS` reads (maintainers: "rdc-usb-windows installer writes them (Recommended)"; `docs/using/wdmhost-keys.md`). It is an external dependency that rdc-usb-windows never bundles or copies in, and nothing here depends on the RDC USB repositories (`AGENTS.md`, "Purpose"). Windows 3.x is carried by rdc-usb-dos. On Windows 98 First Edition USB support uses the native WDM (`docs/using/scope.md`).

The hosted-driver interface that rdc-usb-windows relies on: the level the host reports (record 0006), the registry form (`wdmhost-keys.md`), WINUSB beside the host (record 0026), the controller inventory (record 0056), the early common-buffer reserve on NT 3.1 and 3.5 (record 0077), the hosted-child publication through CONFIGMG on Windows 95 (record 0059, proposed), the boot start (record 0035) and, on Windows 95, the gateway (record 0029) and the USB names (record 0073). The end-gate for the release that holds all of RDC WinWDM installs the released rdc-usb-windows package over this kit on each of Windows 95 and NT 3.1 to 4.0 and reads a keyboard, a mouse, a USB stick behind a hub and a USB network adapter (`docs/roadmap.md`, task 7.8).

## 12. After 1.3

What the roadmaps name for later releases, with the status each carries today. These lists are the roadmaps' (`docs/roadmap.md`, `docs/roadmap-release-2.md`; `docs/using/release-notes.md`, "Known limits to state at the cut"); this section decides nothing.

Named for the release after 1.3:

| Feature | Status | Source |
|---|---|---|
| NDIS 6 route D on Windows Vista, with Vista Wi-Fi | designed (record 0089, section 5); not built for a kit; moves to the next release (maintainers) | `release-notes.md`; record 0089 |
| Signed WDM 6.00 adoption stub for 64-bit Vista | deferred with route D (maintainers); Setup refuses WDM 6.00 on 64-bit Vista | `install.md`; `release-notes.md` |
| NDIS 6.20 route B on Windows 98 First Edition | record 0128 is agreed design; implementation pending (the FE keeps `WKN50F.SYS` NDIS 5.0 meanwhile) | record 0128; `release-notes.md` |
| Windows 95 pair rename: `PORTCLS.SYS` and `KS.SYS` to `RDCPCLS.SYS` and `RDCKS.SYS` | decided for a later lane (maintainers) | `AGENTS.md`, "Names" |
| Exact system-thread waits on Windows 98 SE and Me | record 0137 is agreed; the release build selects no wait provider and keeps the native waits; task 1.16 of the release 2 roadmap carries it | `release-notes.md`; record 0137; task 1.16 |

Open tasks the roadmaps carry beyond that, with their status:

- **Selective suspend on the driver host's USB bridge** (task 1.9, maintainers, question 690): `IOCTL_INTERNAL_USB_SUBMIT_IDLE_NOTIFICATION` is answered `STATUS_NOT_SUPPORTED` today; open, in the release 2 roadmap.
- **Exact WDM 1.30 and 6.00 on NT** (task 1.10, question 691): record 0086 (task 1.12) already supplies them in 1.3 as an approximate option; what remains is making the approximate names exact (record 0090) and a default above 1.10 under record 0006's rule.
- **Full `NDIS.VXD` export table lookup** for the NDIS supplement (task 6.12, question 578; record 0070, proposed).
- **NT-only NDIS 5 miniports on Windows 98 SE and Me** (record 0113, agreed): hosted by `WKNDIS.SYS` behind an NDIS 5 translator. The maintainers placed it in v1.3 (question 869; maintainers: "In v1.3"); nothing of it is built yet (`docs/using/ndis.md`).
- **Native Wi-Fi after 1.3** (tasks 6.23 and 6.30; records 0115 and 0122): task 6.23's earlier future-release answer is superseded by record 0122, question 975 and section 6.5. Next-release work: Native Wi-Fi on 98 First Edition and Vista, the MT7612U on 98 SE and Me (the 98-family CNG integration), and the owed T2UB and v1.3-build readings.
- **Windows 3.x** (release 3, maintainers): the experimental host and `WIN3` installer, its remaining readings (tasks 2.2-R, 2.3), WDM 1.20 there, the full protected-mode NDIS layer for Windows 3.0 and plain 3.1 (tasks 6.6 and 6.8; record 0002, section 5; record 0036, section 3.14) and the Windows 3.x form of the supplicant. Nothing of the NDIS layer is built.
- **NDIS 6.30 and above.** The Windows 8 RTL8157 build (NDIS 6.30) is above the 1.3 level and its reading is deferred (record 0085).
- **Readings and gates owed.** The final-round readings (tasks N-R), the end gate of task 7.8 and the list in `docs/testing/untested-later-release.md`; the real T2UB reading on each Wi-Fi system.
- **Known limits that stay:** WPA-Enterprise and WPA3-only networks are not joined (maintainers); Windows NT 3.1 has no DHCP client in its TCP/IP (maintainers); 5 GHz Wi-Fi was read on the emulator only; v1.3 is not signed; start-of-connection packet loss; the 768 MB warning on Windows 2000 with NDIS 6.20; IEEE 1394 audio and video drivers are refused on NT 3.1 to 4.0.

Several records named above are only proposed, or agreed in part (the list is at the top of this page). Each record's own status line is the authority over the index in [design/README.md](design/README.md), and a design may change before it is agreed.
