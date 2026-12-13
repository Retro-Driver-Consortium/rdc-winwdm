# The NDIS layer: installing it and adding a network adapter

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Wording approval is recorded in roadmap question 566. What the optional NDIS layer installs, how a network adapter of it is added to the system's network settings, the values its drivers read, and how it is removed. The design is design records 0030 and 0031; this page says what to do.

The NDIS layer lets an NDIS 5 network driver run beside the system's own NDIS: `WKNDIS.SYS` hosts the NDIS 5 driver, and a translator presents each adapter it drives to the system as an ordinary network adapter, which the system's protocols, TCP/IP among them, bind to as to any other. The NDIS 5 driver itself, for example a USB network adapter's, is not part of RDC WinWDM: it is installed with the USB stack that drives the adapter (on NT, through the driver host `WDMHOST.SYS`; see `HOSTCTL.EXE` in `README.md`).

This page covers the NDIS layer on every system the kit supports, including the Windows 98 First Edition NDIS supplement and WPA supplicant. The items still open are listed in the [roadmap](../roadmap.md). See the [release scope](release-notes.md#release-scope).

## Which driver to try first

Use the route with the fewest translation layers that has a driver for your adapter. On Windows 98 Second Edition, use a driver made for Windows 98 (route 1) or, for Wi-Fi, a vendor NDIS 5 driver with the RDC supplicant: in v1.3 converted network drivers, NDIS 5 or Windows 7, do not work there. On Windows Me, prefer the Windows 7 driver (route 3), for PCI and USB adapters alike: converted NDIS 5 drivers are adopted but no traffic has been shown. On Windows 98 First Edition, use a compatible vendor NDIS 5 driver through the `WKN50F.SYS` supplement; Windows 7 drivers are not supported there. See [Known limitations](known-limitations.md).

1. A network driver made for the system itself. It needs no layer from this kit.
2. An NDIS 5 driver made for Windows 2000 or XP, converted with the [INF Converter](inf-converter.md) where its INF needs it. The NDIS layer runs it ([installing it](#installing-it); the NDIS level is chosen on the Reported levels page, see [Install](install.md#install)).
3. An NDIS 6 driver made for Windows 7 (or Vista), through the NDIS 6.20 layer: Setup's NDIS 6.20 choice ([NDIS 6.20 drivers](#ndis-620-drivers-windows-7-network-drivers)), or, on Windows 2000, XP and Server 2003, the WKN6 loader (`/WKN6` in the converter; [NDIS 6.20 drivers on Windows 2000, XP and Server 2003](#ndis-620-drivers-on-windows-2000-xp-and-server-2003) and [the converter's NDIS 6 section](inf-converter.md#ndis-6-network-adapters)).

Use the third route when no NDIS 5 driver exists for the adapter, since many newer adapters have drivers only for Windows 7 or later, or when the NDIS 5 driver fails.

## Which NDIS 5 drivers it takes

`WKNDIS.SYS` takes drivers written for NDIS 5.0, the level of Windows 2000, and drivers for Windows XP that register as NDIS 5.1, with the NDIS 5.1 names it supplies (listed with their limits in [the NDIS 5.1 table](approximate-apis.md#ndis-51)). A driver that asks is told that NDIS is version 5.1 by default, or 5.0 when a 5.0 ceiling is configured. On either setting, an NDIS 5.1 driver is told, as on Windows XP, when its adapter is unplugged, if the driver asks for that, and that the computer runs on mains power: it is told so on a portable computer running on its battery too, so a driver that saves power on battery does not save it here. A driver that needs a service `WKNDIS.SYS` lacks does not start, and the name it lacks is logged. Drivers for NDIS 6, those for Windows Vista and later, do not run on `WKNDIS.SYS` alone; on Windows 95 and NT 3.1 to 4.0, the NDIS 6.20 choice of Setup adds the layer that runs them (see [NDIS 6.20 drivers](#ndis-620-drivers-windows-7-network-drivers)).

## Installing it

The NDIS layer starts unticked in NT3 Setup and in a silent `SETUP.EXE /S` without switches; on a first installation DESKTOP Setup's window opens with it ticked where it is offered ([The first window's defaults](install.md#the-first-windows-defaults)). On Windows 95 and NT 3.1 to 4.0, Setup installs the base RDC WinWDM driver in either case. Windows 98, Me and 2000 already supply WDM, and their silent defaults install no RDC WinWDM components. On Windows 2000, tick **NDIS 5.1 layer (optional)**. On Windows 98 Second Edition and Me, tick **NDIS layer (optional)**, which also carries the NDIS 6.20 route B template. The standard label is **NDIS layer (optional)**. You can also run `SETUP.EXE /S /NDIS` to install the network component where it is offered. To add it to an existing kit, see [Changing installed components](install.md#changing-installed-components).

| System | What Setup puts where |
|---|---|
| Windows NT 3.1 to 4.0 with Program Manager (`NT3\SETUP.EXE`) or NT 4.0 with Explorer (`DESKTOP\SETUP.EXE`) | `WKNDIS.SYS` in `System32\Drivers`; `OEMSETUP.INF`, `WKNDIS3.SYS` and `WKNDIS31.SYS` in the `NDIS` folder of the kit folder (`WINWDM` in the Windows folder) |
| Windows 95 (`DESKTOP\SETUP.EXE`) | `WKNDIS.SYS` beside `WINWDM.386` in the kit folder; `WKNDIS95.INF` and `WKNDIS95.SYS` in its `NDIS` folder, and, on Windows 95 retail only, `RDCN95.SYS` in Windows `SYSTEM` |
| The optional NDIS 6.20 layer, on top of the rows above, on Windows 95 and NT 3.1 to 4.0 only | `WKNDIS6.SYS` and, where needed, `RDCCNG.SYS` beside `WKNDIS.SYS`: in `System32\Drivers` on NT, in the kit folder beside `WINWDM.386` on Windows 95 |
| Windows 98 First Edition (DESKTOP) | The system supplies NDIS 4.1. Setup offers the optional NDIS 5.0 supplement, `WKN50F.SYS`, which also supplies NDIS 5.1 names. |
| Windows 98 Second Edition and Me (`DESKTOP\SETUP.EXE`) | The 5.1 supplement and route B template in Windows `SYSTEM\WKN51`: `WKN51.VXD`, `WKN51L.SYS`, `WKN51M.SYS`, `WKN51R.SYS`, `WKN6R.SYS`, `HOSTCTL.EXE` and the detectors |
| Windows 2000 (`DESKTOP\SETUP.EXE`) | `WKN51.SYS`, `WKN51U.SYS` and `WKN51K.SYS` in `System32\Drivers` for per-service adoption |
| Windows XP and Server 2003 | No NDIS supplement |

On NT, Setup leaves a pre-existing `WKNDIS.SYS` in `System32\Drivers`
in place and refuses a new NDIS installation. When Setup needs to add the
NDIS layer together with 6.20, it checks the parent `WKNDIS.SYS`
destination before writing the kit. DESKTOP also checks the parent's
staging name. When the NDIS layer
is already installed, Setup verifies that its files can provide the base
for 6.20. See [NDIS 6.20 drivers](#ndis-620-drivers-windows-7-network-drivers)
for the level, ownership and removal rules.

## Adding a network adapter on Windows NT

Do this once for each NDIS 5 adapter you will use, after the NDIS 5 driver for it is installed. One added adapter stands for one hosted adapter; it waits for one to appear when the system starts, since a USB adapter appears only after its bus is enumerated.

1. Windows NT 4.0: Control Panel, Network, the Adapters tab, Add, then Have Disk. Windows NT 3.1, 3.50 and 3.51: Control Panel, Network, Add Adapter, then `<Other> Requires disk from manufacturer` at the end of the list.
2. Give the kit's `NDIS` folder, the `NDIS` folder inside the folder the kit was installed to.
3. Choose the entry for your system: "WINWDM network adapter (Windows NT 3.50, 3.51 and 4.0)" or "WINWDM network adapter (Windows NT 3.1)".
4. Let the network settings bind TCP/IP and the other protocols to it, set its address or DHCP as for any adapter, and restart.

The network settings copy the driver (`WKNDIS3.SYS` or `WKNDIS31.SYS`) into `System32\drivers` and make its services; they show the adapter as "WINWDM network adapter".

## Adding a network adapter on Windows 95

When the NDIS 5 driver's adapter is running, Windows finds a new device, "WINWDM network adapter". When the new hardware wizard asks for its driver, give the kit's `NDIS` folder, inside the folder the kit was installed to (Other Locations, or Have Disk). The wizard copies `WKNDIS95.SYS` into the system folder and installs the adapter; Windows then binds its protocols to it as to any network adapter. The device's instance identifier is made from the adapter's permanent hardware address.

### Native miniports that need NdisGetCurrentSystemTime

**Windows 95 retail.** On retail, selecting the optional NDIS layer also installs `RDCN95.SYS` in Windows `SYSTEM`. Install the native adapter with the vendor's INF. Setup, including maintenance with NDIS selected, scans installed adapters and adopts eligible miniports that need `NdisGetCurrentSystemTime` and whose other imports the loader supports. Each adopted adapter uses its own loader copy in `SYSTEM`. The vendor's INF and driver file are kept as installed. Restart Windows to load the adapter through its copy. OSR2 supplies its own `NdisGetCurrentSystemTime`. Setup skips stub placement and adoption on OSR2. If the template is present there, HOSTCTL can adopt an eligible adapter. OSR2 stub support is still open (see [issue 0024](../issues/0024-win95-osr2-lanwin-alone-fails-to-boot.md)); on OSR2 use LANWIN6 on the NDIS 6.20 layer.

If you install or reinstall a native adapter later, run `HOSTCTL ndis95 scan` from the kit folder and restart Windows. The commands below use the adapter's four-digit number `NNNN` under `HKLM\System\CurrentControlSet\Services\Class\Net`.

| Command | What it does |
|---|---|
| `HOSTCTL ndis95 scan` | Adopts all eligible adapters, including ones whose vendor setup rewrote their binding. Exit 0 means every eligible adapter is adopted or there are none. Exit 1 means the scan could not finish. |
| `HOSTCTL ndis95 adopt NNNN` | Checks and adopts one adapter. |
| `HOSTCTL ndis95 release NNNN` | Releases one adapter and restores its saved binding if it still uses the loader copy. |
| `HOSTCTL ndis95 release all` | Releases all adopted adapters. |
| `HOSTCTL ndis95 inuse` | Lists adopted adapters. Exit 0 means none, 1 means at least one, and 2 means the check could not finish. |

HOSTCTL saves the original `DeviceVxDs` value in `WkNdis95OriginalVxDs`, records the vendor's file name in `WkNdis95Image`, and points `DeviceVxDs` to `RDC5NNNN.SYS`. Release removes the saved values and the copy. If the vendor's setup has already changed the binding, release leaves that binding in place.

Removing NDIS in maintenance or uninstalling the kit runs `HOSTCTL ndis95 release all` before removing the template that Setup placed. The uninstaller records the release results in `WINWDM-SETUP.LOG` in the temporary folder. An adapter whose release fails can keep using its own loader copy. Once released on retail Windows 95, a miniport that needs `NdisGetCurrentSystemTime` will fail to load again. Restart Windows after releasing adapters.

An INF that the INF Converter converts for Windows 95 keeps the vendor's `HKR,Ndi,Service` line, a value some network drivers read from their own settings. A network driver written for Windows 2000 or later may also read the value `NetCfgInstanceId` (REG_SZ, a GUID) that those systems' network setup writes when an adapter is installed. Windows 95 writes none, so the NDIS layer writes it into the driver key of the device the network driver runs on (`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\` and the device's class and number), the first time the adapter starts, when the key has none: a GUID made from that key's name, the same at every start. Leave it; a value already there, such as one an INF wrote, is kept.

## The values the NT adapter reads

Each adapter added on NT has a key under `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services`, named by the network settings for that adapter, whose `Parameters` key holds these values. Change them with the registry editor, then restart.

| Value | Type | Written by the setup | What it does |
|---|---|---|---|
| `WaitSeconds` | REG_DWORD | 30 | how long, in seconds, the adapter waits at the system's start for the NDIS layer and a hosted adapter to take; 0 to 3600, any other value taken as 30. Past it, the adapter does not start; the driver for NT 3.50 to 4.0 also writes an entry to the system's event log |
| `AdapterNumber` | REG_DWORD | not written | the hosted adapter this one takes, numbered from 0 in the order the hosted adapters became ready. Without it, the adapter takes the first hosted adapter no other one has taken. It selects a number in the order the hosted adapters became ready, not a hardware address: if that order changes, it selects another adapter |
| `BusType` | REG_DWORD | 0 | for the system's NDIS, which is told the adapter is on no bus of the machine; the adapter does not read it; leave it |
| `BusNumber` | REG_DWORD | 0 | for the system's NDIS; the adapter does not read it; leave it |

The Windows 95 adapter has no values of its own to set. RDC WinWDM writes one value into the adapter's driver key (`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\Net\` and the adapter's four-digit number) each time the adapter appears, once its driver is installed: `WkNdisAddress` (REG_SZ), the adapter's permanent hardware address in twelve hexadecimal digits, by which `WKNDIS95.SYS` finds the hosted adapter it stands for. Leave it; it is written again each time. With one hosted adapter the value is not needed; with two, an adapter installed while the system runs starts after the next restart.

## Choosing the reported NDIS level

On Windows 95 and NT 3.1 to 4.0, the optional WKNDIS host defaults to NDIS 5.1. Select 5.0 on the Reported levels page or pass `/S /NDIS /NDISLEVEL=5.0` to cap what it reports and accepts. Tick the layer only if the newer adapter driver you plan to install needs it. See [Installing RDC WinWDM](install.md) and [manual limits](maximum-level.md).

On Windows 98 SE, Me and 2000, the native default is 5.0. WKN51 is a separate opt-in for drivers that need its extra functions. Tick **NDIS layer (optional)** (on Windows 2000, **NDIS 5.1 layer (optional)**) on the components page to make 5.1 available. Choosing a level leaves the WPA and WPA2 box as you set it; the box starts unticked, except on a first interactive DESKTOP Setup without switches, where it starts ticked wherever it is enabled ([install.md](install.md#the-first-windows-defaults)). Choosing 5.1 in Setup makes every miniport that WINWDM routes or adopts see NDIS 5.1 at once, with no per-adapter HOSTCTL step; the system's own NDIS keeps its native answer to every other driver. Setup records the choice in `HKLM\System\CurrentControlSet\Control\WdmKit\Ndis51ReportVersion` (REG_DWORD, 1 for 5.1, 0 for 5.0). On Windows 2000, enter the installed driver's service name so Setup can adopt it. On Windows Me, follow the per-instance preparation below after Setup and run `HOSTCTL ndis51 adopt NNNN` (adoption only in v1.3: no traffic has been shown); on Windows 98 Second Edition these steps are reference only. `HOSTCTL ndis51 version` remains as a per-adapter override (see below). On Windows 98 Second Edition, converted NDIS 5 drivers do not work yet in v1.3, and on Me they are adopted but no traffic has been shown ([NDIS 5.1 drivers on Windows 98 Second Edition and Me](#ndis-51-drivers-on-windows-98-second-edition-and-me)).

On Windows 98 First Edition, tick **NDIS 5.0 layer (optional)** in Setup or run `SETUP.EXE /S /NDIS`. Adding `/NDISLEVEL=5.0` gives the same result. `WKN50F.SYS` supplies NDIS 5.1 names. Miniports register with the system at 5.0 and `NdisGetVersion` reports 5.0. Setup keeps the 5.1 radio disabled. A miniport that imports any of the [9 refused names](../design/0044-ndis-51-beside-ndis-50.md#332-windows-98-first-edition-supplement) fails to load. The supplement also gives the reader-writer lock functions and `NdisMSetMiniportSecondary`, which answers that adapter bundles are not supported. The supplement serves miniports that use the system's NDIS buffers; a miniport written for the Windows NT buffer layout is not supported on First Edition. A miniport that creates a control device must call `NdisMRegisterDevice` after native `NdisMRegisterMiniport`, for example from `MiniportInitialize`, and drain and close its control requests before deregistration or driver unload.

## Limiting the NDIS version reported

The NDIS layer reports NDIS 5.1 to the NDIS 5 drivers it hosts, and takes the characteristics of a driver that registers 5.0 or 5.1. A setting, `NdisMaxLevel`, can only lower what it reports and takes, for a driver that misbehaves at the newer version: with 5.0 set, the layer reports 5.0 and a driver that registers 5.1 is refused with `NDIS_STATUS_BAD_VERSION`, so that a driver that tries 5.0 next runs as on Windows 2000. The values are 5.0 and 5.1; nothing is below 5.0, since the layer hosts NDIS 5 drivers, and a value above what the layer supports, or that is no NDIS version, is ignored and logged. The value is `NdisMaxLevel` (REG_DWORD, 0x500 or 0x501; `HOSTCTL maxlevel ndis 5.0` writes it) in `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST` on Windows NT, and the line `NdisMaxLevel=5.0` of the `[WINWDM]` section of `SYSTEM.INI` on Windows 95. It is read when the system starts. `docs/using/maximum-level.md` describes it, with the one for the WDM level. It does not change the version of the system's own NDIS that each adapter is presented to (NDIS 3.0 or 4.0).

## Files an NDIS 5 driver reads

Some NDIS 5 drivers, wireless ones especially, read firmware or tables from files when their adapter starts. `WKNDIS.SYS` looks for such a file under the system's `System32\Drivers` folder, by the name the driver gives (`rtl8188E\rtl8188Efw.bin`, for example, is `System32\Drivers\rtl8188E\rtl8188Efw.bin`): on NT under the system folder, on Windows 95 under the Windows folder, where `System32\Drivers` may not exist until the driver's installer makes it. The driver's own installer puts its files there; if a file is missing, the driver is told so, and what it does then is the driver's.

## NDIS 5.1 drivers on Windows 2000

Windows 2000 loads NDIS drivers itself, with its own NDIS 5.0, and refuses a driver built for Windows XP that registers NDIS 5.1 or calls an NDIS 5.1 function that Windows 2000 lacks. The layer can load a connectionless driver through its stub and register it with native NDIS as 5.0. Each adopted service gets its own copy of the stub (below), so several miniports can be adopted. A driver whose imports cannot be resolved fails to load. The driver's own files and INF are not changed. Install the driver with its own INF first. With **NDIS 5.1 layer (optional)** ticked, Setup places the stubs on Windows 2000, `WKN51.SYS`, `WKN51U.SYS` and `WKN51K.SYS`, into `System32\Drivers`, never over a file already there; otherwise copy them there by hand. Before placing the stubs, Setup tries to restore Windows' own `USBD.SYS` from the Driver Cache if it is missing (see install.md, the approximate WDM option on Windows 2000). If Setup cannot restore it, `WKN51U.SYS` and `WKN51K.SYS` cannot load until the file is present, and HOSTCTL refuses to adopt through them meanwhile, with exit code 3, before any copy is made or value written. Run `HOSTCTL ndis51 adopt SERVICE`, using the driver's service name. HOSTCTL reads the driver's PE import table. It selects `WKN51K.SYS` for a KMDF driver that imports `wdfldr.sys`, including one that also imports `usbd.sys`. For other drivers it selects `WKN51U.SYS` if they import `usbd.sys` and `WKN51.SYS` otherwise. The KMDF stub needs the Microsoft KMDF files installed by the driver's own coinstaller. The kit ships none of those files. Windows cannot load `WKN51K.SYS` without them. A KMDF driver that has already failed to start on its own needs a restart of Windows after adoption; disabling and enabling the device is not enough (design record 0071). HOSTCTL refuses a driver whose file name is not a plain name the loader stub opens (no folder, no leading or doubled dot, not a loader stub's own name), if the selected stub is missing or the service is already adopted (by this scheme or by the WDM 1.20 stubs). Windows 2000 loads an image file for one service only, and the stub keeps its state in its image, so HOSTCTL points the service at a copy of the selected stub made for this service alone, named `WN`, the stub's letter (`N` for `WKN51.SYS`, `U` for `WKN51U.SYS`, `K` for `WKN51K.SYS`) and five hexadecimal digits, then `.SYS`, in `System32\Drivers`. The same service gets the same name where it is free; a name already used by a file or recorded by another adopted service (`WkNdis51StubCopy` or `WkW120StubCopy`) is skipped, and adoption is refused if none of 256 names is free. The service must be stopped: HOSTCTL takes the Service Control Manager's database lock (it refuses, changing nothing, if it cannot) and refuses to adopt or release a service that is running. For a miniport, disable its device in Device Manager, or record its `Start` value, set `Start` to `4` and restart Windows, run the command, then restore `Start` or enable the device. `HOSTCTL ndis51 adopt` runs on Windows 2000 only. It writes these values of the service's key, `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\<the driver's service>`:

- `ImagePath` (REG_EXPAND_SZ) points to the service's copy of the selected stub in `System32\Drivers`.
- `WkNdis51OriginalImagePath` in the service's `Parameters` subkey: the original `ImagePath`, with its original type, kept for the undo.
- `WkNdis51Image` (REG_SZ) in the service's `Parameters` subkey: the file name of the driver's own `.SYS` in `System32\Drivers`, as its INF installed it, for example `rtwlanu.sys`; a name with no folder.
- `WkNdis51StubCopy` (REG_SZ) in the service's `Parameters` subkey: the file name of the service's copy of the stub, for example `WNN1A2B3.SYS`.
- `WkNdis51StubCopyId` (REG_SZ) in the service's `Parameters` subkey: the copy's identity, read back from the file just made: its size in decimal, then in hexadecimal two 32-bit hashes of its bytes, the volume serial number, the file index and the copy's ownership token (none on a volume that holds no streams).

A routed driver reports the level chosen in Setup (the machine-wide `Ndis51ReportVersion`), 5.0 when none was chosen. On Windows Me, install the supplement and adopt the Net instance (adoption only in v1.3: no traffic has been shown); on Windows 98 Second Edition converted NDIS 5 drivers do not work yet, so this is reference only there ([NDIS 5.1 drivers on Windows 98 Second Edition and Me](#ndis-51-drivers-on-windows-98-second-edition-and-me)). To override the machine-wide level for one adapter, run `HOSTCTL ndis51 version SERVICE 1` on Windows 2000 or `HOSTCTL ndis51 version NNNN 1` for an adopted Net class instance on 98 Second Edition or Me. Use `0` to report 5.0 for that adapter. A well-formed per-adapter value wins over the machine-wide one in either direction. The command writes `WkNdis51ReportVersion` (REG_DWORD) in the service's `Parameters` or in `HKLM\System\CurrentControlSet\Services\Class\Net\NNNN` respectively. Restart Windows to apply the setting.

Restart Windows. To undo adoption, run
`HOSTCTL ndis51 release SERVICE` and restart Windows. HOSTCTL restores the saved
`ImagePath` and deletes `WkNdis51OriginalImagePath`,
`WkNdis51Image`, `WkNdis51StubCopy`, `WkNdis51StubCopyId` and the per-adapter override `WkNdis51ReportVersion` from `Parameters`, and deletes the copy of the stub when it verifies ownership. HOSTCTL records the copy's size, two content hashes, volume serial number, file index and an ownership token. It deletes a copy automatically only when it verifies ownership while it holds the handle used for deletion and the file has exactly one link. Copies with older content-only records or unverified ownership are left in place. It refuses, changing nothing, when no original path is saved, when the recorded copy is not the one `ImagePath` names, or, for an adoption with no copy, when the service's live `ImagePath` no longer names the stub with the saved values matching it (after a vendor reinstall, for example), so a newer binding is never written over. The override therefore lasts only while the service is adopted, and a later adoption inherits the level chosen in Setup again. Adoption also deletes an override left by an earlier kit's release. When the copy was already gone, or HOSTCTL leaves it (a different file, a recorded identity that is missing or unreadable, an unreadable file, or one that cannot be deleted), the service is restored all the same and the message names the copy; verify that it is the kit's stub copy before deleting it by hand, and when the identity could not be read, delete `WkNdis51StubCopyId` by hand before adopting the service again. On Windows XP and Server 2003, `release` restores a stopped service whose adoption has no `WkNdis51StubCopy` value (an adoption made by an earlier kit), touching no file; if the value is present, HOSTCTL refuses. On any other Windows NT, `adopt` and `release` are refused with exit code 2 before a service is read. If a registry write fails, HOSTCTL rolls back the earlier writes. As a fallback, with the service stopped, set the values above by hand, preserving the original path and its type in `WkNdis51OriginalImagePath` before changing `ImagePath`; to undo by hand, restore that saved path and type, delete the four adoption values, and delete the copy named by `WkNdis51StubCopy` from `System32\Drivers` after verifying that it is the kit's stub copy. Delete `WkNdis51ReportVersion` as well to return to the level chosen in Setup. While a driver is adopted, a driver the stub's loader cannot bind (it calls a function neither Windows 2000 nor the loader has) does not start, as any driver that fails its start; the loader's debug output names the function it could not find. A released driver is different: once `HOSTCTL ndis51 release` or the kit's removal restores its own `ImagePath`, Windows 2000 loads it itself, and a driver that imports an NDIS 5.1 name Windows 2000 lacks stops Windows at the next start with `STOP: c0000263 {Driver Entry Point Not Found}` ([readings](../testing/ndis-final-round-readings.md)). `HOSTCTL ndis51 release SERVICE` and the kit's uninstaller therefore refuse such a driver while Windows would load it: both ask `HOSTCTL ndis51 native`, which reads every import of the saved driver, by name and by ordinal and following forwarders, against the export tables of the system's own modules as Windows 2000 will bind them at the next start (the kernel, the HAL and the drivers Windows 2000's boot loader loads, such as `NDIS.SYS`, read from the running system's module list, count as loaded and supply their exports without a fresh walk of their own imports, because they are loaded before the driver at every start; the boot file system driver is the one the loader takes from the boot volume's file system (Ntfs for NTFS, Fastfat for FAT and FAT32), whatever its service's Start, and only in its stock form: its service's `ImagePath` is absent or matches `System32\Drivers\Ntfs.sys` for NTFS or `System32\Drivers\Fastfat.sys` for FAT and FAT32 (an initial `\SystemRoot\` is allowed and case is ignored), and the corresponding filename must appear bare in the first module list; any other `ImagePath`, a missing entry or a conflicting `Start` 0 folder claim makes it exit 2, as does a boot-loaded module the check cannot place in a folder, such as a file system driver that is not the boot volume's and that no `Start` 0 service names; any other module is read from the folder of the module that imports it, where Windows 2000's loader looks for it, for example `USBD.SYS` beside the driver in `System32\Drivers`; a module the running system loaded from the other of `System32` and `System32\Drivers`, even with the same contents, or from any other folder, makes the check exit 2 because the module the loader binds is not established, and so does an export forwarded to a module that is not certain to be loaded first, a forwarder that a module loaded later could also satisfy, a list the system returns in an unexpected form, and a file over 64 MiB; an adopted driver whose service starts at boot (`Start` 0) is bound by the boot loader, which the check does not follow, and makes it exit 2 as well; the check runs only on x86 Windows 2000 and exits 2 elsewhere, including a 64-bit Windows), and each module it imports for that module's own imports in turn, for every adopted miniport whose service starts with Windows (`Start` below 3), or is named by a device installed on the system, plugged in or not, as its service or as an upper or lower filter, or is named as an upper or lower filter of a device class. A service whose live `ImagePath` names no stub but whose `Parameters` still hold a saved `WkNdis51OriginalImagePath` (a vendor reinstall left it, for example) is checked the same way on that saved image, because kit 1.2's uninstaller writes the saved path back over the vendor's binding without looking at the live value; it is named like any other when the saved image lacks an import, and exits 2 when the saved value is not a plain `System32\Drivers` file name or its image cannot be read. This kit's `ndis51 release` and uninstaller never write that value back over a vendor binding, but they ask the same check and so refuse for such a service too. It exits 0 when every such driver would load, 1 when some would not (each named with the first import the system lacks, for example `WKWLTEST (WKWLTEST.SYS: NdisGetVersion in ndis.sys)`, with each name in the case the registry and the driver's import table give it), and 2 when a key, a value or an image cannot be read or what Windows would bind cannot be established. The release then stops and changes nothing, with exit code 2 when a driver would not load and 3 when the check could not be read; the uninstaller stops before it removes anything, keeps the whole kit, names the drivers and ends with exit code 2. A service whose live `ImagePath` names its own copy of a stub (`WN...SYS`) counts as adopted in the same way. On Windows 2000 the transactions ask the same check under their lock before any release changes `ImagePath`: `HOSTCTL ndis51 transact release` exits 8 when the driver would not load and 9 when the check could not be read, changing nothing; `transact uninstall` checks every adopted miniport the same way before it releases anything (exits 8 and 9); and when an adoption has to be undone because a later write failed, a driver that would not load stays adopted and the change is reported as not finished (exit 4). There is no switch to force either. Uninstall the device in Device Manager (for a device that is unplugged, first choose View, Show hidden devices; for a driver whose service starts with Windows, also set its `Start` to 3), then release the driver or remove the kit again; install a driver made for Windows 2000 before connecting the device again. Removing the NDIS component later in Setup's maintenance mode first creates the removal object and runs `HOSTCTL ndis51 transact scan` (with the kit's own HOSTCTL, not the installed one), which recovers any journal and refuses with exit 7 while a miniport is still adopted, so release each adopted miniport first. The installer's NDIS component places the stubs and adopts a miniport named on its command line: `SETUP.EXE /S /NDIS /NDIS51=SERVICE` adopts `SERVICE` after placing the stubs. Setup records one service per kit installation. To have Setup adopt a different service, remove the kit first. Setup stops a running miniport for you, as Windows does when it updates a network driver: one HOSTCTL process, `HOSTCTL ndis51 transact adopt SERVICE` (with no level: the adoption inherits the machine-wide level Setup saves; `HOSTCTL ndis51 transact adopt SERVICE 0|1` writes an explicit override for the adapter), disables the adapter's device (or devices) of that service, waits up to 15 seconds for the service to stop, adopts it, writes the kit's record of the service, and enables the device again, also when a step failed. The uninstaller holds its removal object and, on Windows 2000 with stubs this kit placed, first runs `HOSTCTL ndis51 native` as above; then it runs `HOSTCTL ndis51 transact uninstall` on Windows 2000, XP and Server 2003, before it removes any component (the WPA supplicant, the WDM supplement) or file: under the same lock it recovers what an earlier run left, releases the recorded service (on Windows 2000 with the same disable and enable around it; on Windows XP and Server 2003 it releases a stopped service directly) and runs the in-use scan. The whole sequence runs under one lock, so no second Setup, uninstaller or HOSTCTL adoption or release can step in; when the lock is not free within 60 seconds, Setup and the uninstaller say so, keep everything and exit 2. Before it disables anything, HOSTCTL notes the step it is in in the uninstall entry (`Ndis51Pending` and its companions), and the next run of Setup, the uninstaller or `HOSTCTL ndis51 transact recover` first settles the service: it finishes or undoes an interrupted adoption or release, removing what a partial change left, while the adapter is still stopped, and enables the adapter again only when the service is back to its original state or to the complete adoption. HOSTCTL's `adopt`, `release`, `version` and `devices` commands refuse while such a note is outstanding. Each call and its result is appended to `WINWDM-Setup.log` in the temporary folder, also with `/S`, as far as the file can be written (a failed write is ignored); HOSTCTL prints each step. HOSTCTL keeps the lock until its own process exits, also when Setup was terminated while it ran. The network of that adapter drops for a few seconds, and Windows is not restarted. A device you had disabled yourself is left disabled. If HOSTCTL exits 4 (an adapter could not be enabled again, or the change could not be completed or undone), Setup says so, exits with code 2 and keeps the kit, `HOSTCTL.EXE` and the uninstall entry, and the uninstaller stops before deleting them: when HOSTCTL could not settle the service it leaves the adapter disabled with its note, so run `HOSTCTL ndis51 transact recover` first; if it still reports that the change could not be completed, leave the adapter disabled until the service is repaired (the manual steps above), and do not enable it in Device Manager; once recover succeeds it enables the adapter itself. `HOSTCTL ndis51 transact recover` keeps the devices it could not enable, in the service's `WkNdis51Disabled` value, and a device that is unplugged stays listed until it is plugged in again; a device that will not be plugged in again can be removed in Device Manager, View, Show hidden devices, then Uninstall, after which it is dropped. Then run Setup or the uninstaller again. A recovery that cannot finish keeps its note and leaves an unsettled service's adapters disabled, and no new adoption or release runs until it does. If the device cannot be disabled (the system vetoes it) or the service does not stop, Setup does not adopt or release, enables the device and reports it. `HOSTCTL ndis51 adopt` and `release` themselves still refuse a running service. With no `/NDISLEVEL` switch, silent Setup writes the machine-wide level it would have preselected: the installed level on maintenance, 5.0 on a new installation. It never writes a per-adapter override. Each Setup maintenance run, whatever it changes (adding WPA only, for example), writes the machine-wide level and deletes the `WkNdis51ReportVersion` override of the miniport Setup recorded, so that adapter then reports the machine-wide level; run `HOSTCTL ndis51 version SERVICE 0|1` again afterwards to restore an override. This Setup maintains only an installation made by the same kit version; for an installation made by kit 1.2 it stops with exit code 2 and changes nothing. Kit 1.2's uninstaller releases the miniport it adopted without the check above, so on Windows 2000 run this kit's `HOST\HOSTCTL.EXE ndis51 native` from the unpacked kit before removing kit 1.2; it reads the values kit 1.2 wrote. If it exits 1, uninstall each device it names in Device Manager as described above (for a driver whose service starts with Windows, also set its `Start` to 3), including a service it names only because a vendor reinstall left a saved original behind the vendor's own `ImagePath` (for such a service you can instead keep the device and delete `WkNdis51OriginalImagePath` and `WkNdis51Image` from the service's `Parameters` key with the registry editor: kit 1.2's uninstaller then has nothing to write back and counts the service as released), and run it again until it exits 0; if it exits 2, find out what it could not read before going on. Then remove kit 1.2 with its own uninstaller, restart Windows, and run this Setup. Kit 1.2's uninstaller leaves `WKN51K.SYS` in `System32\Drivers`; when Setup first installs the NDIS component it asks `HOSTCTL ndis51 oldstub` whether a `WKN51K.SYS` it finds there, with neither of the other two stubs, is that kit's file, by size and SHA-256, and HOSTCTL deletes that exact file itself while it holds it open, so that Setup's own can be placed (exit 0 it was and is deleted, 1 none is there, 2 another file, 3 unreadable, 4 it is but could not be deleted); any other file is refused as before. The uninstaller releases that miniport and runs the in-use scan, the same check as `HOSTCTL ndis51 inuse` (exit 0 when none is adopted, 1 when some remain, 2 when the services cannot be read; `transact uninstall` reports a remaining or unreadable one as exit 7), and removes the stubs only when none is left, keeping the whole kit otherwise; a miniport already released by hand counts as released. When the uninstaller keeps the kit because a miniport could not be stopped or is still adopted, disable that miniport's device (or set its `Start` to `4` and restart Windows), release it with `HOSTCTL ndis51 release SERVICE`, restore the device or `Start`, and remove the kit again. `HOSTCTL ndis51 inuse` also counts a service whose `ImagePath` names one of the copies; `HOSTCTL wdm120 inuse` counts only WDM 1.20 copies. Release each adopted miniport the same way before removing the kit by hand, and do not adopt a miniport while the kit is being removed: HOSTCTL refuses to while the uninstaller runs, and a miniport adopted by hand then could lose its stubs. If the selected stub requires `USBD.SYS` and the file is missing, `transact adopt` exits 3, and Setup skips the adoption and still saves the machine-wide NDIS level. In silent mode, Setup attempts to log the skip to `WINWDM-SETUP.LOG` in the temporary folder. Once `USBD.SYS` is in place, run `HOSTCTL.EXE ndis51 transact adopt SERVICE` from the kit's `HOST` folder. A service that uses `WKN51.SYS` can still be adopted while the file is absent.

## NDIS 5.1 drivers on Windows 98 Second Edition and Me

**State in v1.3.** On Windows 98 Second Edition, converted NDIS 5 drivers adopted through WKN51 do not work yet: an emulated RTL8111F with Realtek's Windows XP NDIS 5 driver (`Rtenic.sys`) is adopted and starts, but Windows' TCP/IP never opens the adapter, so no traffic passes. On Windows Me, adoption through WKN51 works, but no traffic has been shown. The procedures in this section are therefore kept for reference on 98 Second Edition, and on Me they show adoption only. On Me, prefer the adapter's Windows 7 driver ([route B](#route-b-on-windows-98-se-and-me)). Vendor NDIS 5 Wi-Fi drivers with the RDC supplicant, and adapters with their own Windows 98 drivers, are unaffected. See [Known limitations](known-limitations.md).

The WKN51 boot diagnostics setting is the DWORD `FullLookupProbe` in
`HKLM\System\CurrentControlSet\Services\VxD\WKN51`. Set it to 1 and
restart to log the system's NDIS export registration to the debug
console. Set it to 0 and restart to turn off the probe.

The DWORD `FullLookupApply` in the same key defaults to 0. Set both
values to 1 and restart to use the observed NDIS export table when
choosing which names to add. A disagreement with a detector is
logged by name and that name is skipped. If the full lookup is
unavailable, the supplement uses the detector images.

The shared supplement adds missing imports to the system's loader and
reports 5.0. A driver on this path must register as 5.0. To use the
routed path, install the optional NDIS layer and restart Windows.

### NT-form NDIS 5 drivers through the INF Converter

<!-- Draft wording for the maintainers. The steps are owed: they are written ahead of the emulator reading that is to follow them (roadmap task 6.37-R) and are not yet read. -->

Some NDIS 5 network drivers, such as Realtek's Rtenic 5.836 and 5.780 for the RTL8111E and RTL8111F, ship one `.SYS` file for Windows 98 and Windows 2000 that is built for Windows NT. Installed directly on Windows 98 Second Edition or Me it does not work. The INF Converter recognises such a driver and adds a step to its INF, so that the NDIS layer adopts the adapter during installation through its routed stub (design record 0148). Nothing has to be copied by hand.

1. Run the kit's `DESKTOP\SETUP.EXE`, tick **NDIS layer (optional)**, finish Setup and restart Windows.
2. When Found New Hardware opens for the network card, press **Cancel** for now.
3. Start `INFCONV.EXE` from the kit. As the driver folder give the vendor's folder (for Realtek the one holding `Netrtle.inf` and `Rtenic.sys`), leave the target as this system, and type a new output folder, for example `C:\RTLCONV`.
4. Press **List devices**, so that the converter keeps only the network card this computer has, then press **Convert**. The report `INFCONV.TXT` in the output folder has W25 lines for the adoption step.
5. Restart Windows. When the Add New Hardware Wizard opens for the network card, press **Next** (on Windows Me, choose **Specify the location of the driver (Advanced)** and press **Next**), choose **Search for the best driver for your device**, tick **Specify a location**, type the output folder and press **Next**.
6. Press **Next** for the driver the wizard found. If Windows asks for its own files, give the Windows CD. The list of all drivers with **Have Disk** also shows the converted model, because the converter leaves out the `ExcludeFromSelect` line of Realtek's `Netrtle.inf` for Windows 98 Second Edition and Me.
7. Press **Finish** and restart when asked. During the installation the kit placed `SYSTEM\WK51NNNN.SYS` and `SYSTEM\<driver>.SYS.W51.SYS` and bound the adapter to them; the vendor's `.SYS` file is installed unchanged.
8. Check with `winipcfg` whether the adapter has an address, and with `ping` whether the network answers. In v1.3 no traffic has been shown on this path (see the state at the top of this section).

**After a Device Manager install (WKN51).** Prefer Found New Hardware, which adopts the adapter during the wizard. After a Device Manager install the adapter must be adopted before Windows restarts: started on its own before adoption, such a driver can stop Windows (a protection fault on Windows 98 Second Edition, a hang at start on Me). **Adopt network adapters** adopts every converted adapter staged on this computer. Before you run it on Me, run `HOSTCTL ndis6 list` from `SYSTEM\WKN51` and match each entry it names to its hardware ID in Device Manager and to the driver package you converted it from: each must be an adapter you mean to adopt, and none may be an adapter you do not mean to change. If any entry is unknown, or the list reports a read error, do not run it; use Found New Hardware instead. If Windows stops, start it in Safe mode, remove the adapter in Device Manager, restart, and install it again.

To take the adapter back off the routed stub, release it first: disable it in Device Manager, restart, run **Release network adapters** (or `HOSTCTL ndis6 release NNNN`), then remove it in Device Manager; Remove on an adapter that is still adopted is refused. If the driver started before adoption and stopped Windows, start in Safe mode and remove the adapter in Device Manager instead. Setup does not remove the NDIS layer while an adapter is adopted.

If the converter warns that a driver's buffer form cannot be told from its imports, it converts the INF as before and the driver is installed through the system's NDIS. If it refuses an NT-form driver (one importing NDIS functions by ordinal, with delay imports, larger than 16 MiB, or whose INF already names an NDIS installer), use the manual steps below.

### Manual adoption

1. Install the driver with its vendor INF. Use the adapter's `Driver`
   value under `HKEY_LOCAL_MACHINE\Enum` to find
   `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\Net\NNNN`.
   Use its four-digit instance number in the commands below.
2. On the build machine, run
   `python -B src/installer/wkn51probe.py DRIVER.SYS OUTPUT_DIRECTORY`
   from the source tree with the miniport image in place of `DRIVER.SYS`.
   Copy the resulting `DRIVER.SYS.W51.SYS` companion beside that image
   in the Windows `SYSTEM` directory. Regenerate the companion for a
   new driver revision, because the companion carries a copy of the driver. If the generator reports "routed miniports
   must import NDIS functions by name", the image imports from
   `ndis.sys` by ordinal and cannot use routed adoption. Stop before
   running HOSTCTL. The generator prints the error on the build
   machine. HOSTCTL cannot regenerate it: at adoption it reads the driver and the companion and refuses, writing nothing, when the companion lacks the image extent (made by an older generator), or when the bytes it carries differ from the driver file in `SYSTEM`. Regenerate the companion, copy it beside the driver and run HOSTCTL again.
3. Copy `SYSTEM\WKN51\WKN51R.SYS` to `SYSTEM\WK51NNNN.SYS`,
   using the actual four-digit instance number and an unused filename.
   From `SYSTEM\WKN51`, run `HOSTCTL ndis51 adopt NNNN` with that
   four-digit Net class instance. HOSTCTL checks the three files and
   requires a DOS 8.3 name for the companion so the PE loader can open
   it. HOSTCTL writes `NTMPDriver`, `DeviceVxDs`,
   `WkNdis51Image` and the companion's short name in
   `WkNdis51Companion` (REG_SZ) in the Net key. The driver must use one
   native SYS file. HOSTCTL saves its original values as
   `WkNdis51OriginalDriver` and, where present, `WkNdis51OriginalVxDs`.
4. To report 5.1 for this adapter alone (Setup's 5.1 choice already does it for every adopted adapter), run `HOSTCTL ndis51 version NNNN 1`. Zero reports 5.0 for it. A
   missing value inherits the level chosen in Setup. Restart Windows.

To undo adoption, run `HOSTCTL ndis51 release NNNN` to restore the
original driver values and remove the saved adoption values and the
per-adapter `WkNdis51ReportVersion`. A later adoption inherits the level chosen in Setup. The companion is checked against the driver only when HOSTCTL adopts: if the vendor `.SYS` file is replaced afterwards, release the instance, regenerate the companion and adopt again. Restart,
then remove the per-instance stub copy and its generated companion.
Undo adoption before removing the kit on these systems.

Routed 98 Second Edition and Me miniports receive an initial AC or
battery profile. Later changes depend on VPOWERD notifications.
Removal reporting is best effort. If Windows halts the adapter
without an orderly-stop indication, the wrapper may report a surprise
removal. The 5.1 handler receives power-profile and surprise-removal
events only. The routed stub uses the legacy buffer mapper on both
systems. Its safe packet helpers cannot report a failed mapping.
Routed drivers must import NDIS functions by name.

On all three routed systems, packet cancellation requires a cooperating
protocol and miniport using WKN51's routed `NdisSend` and completion
entry points. Prepared shadows require single-packet protocol
submission. Miniports receive a separate opaque cancellation token
per packet and must accept it in place of the original protocol ID.
Shared-table and ordinary native packets have no WKN51 cancel ID.
Drivers importing `NdisDeregisterTdiCallBack` cannot load through
this layer. On 98 Second Edition and Me the same applies to
`NdisRegisterTdiCallBack` and `NdisGetPoolFromPacket`. On all three
routed systems, `NdisPacketSize` returns zero if descriptor allocation
fails or the native packet layout cannot be verified, including when
the descriptor strides differ.

### Planned: NT-only NDIS 5 drivers on Windows 98 Second Edition and Me

The layer is planned to host an NDIS 5 network driver built for Windows NT only on Windows 98 Second Edition and Me, behind its own adapter for the system's protocols (design record 0113; not yet built). Once built, while such a network driver is in use, these limits are planned to apply:

- **Standby will not be available while such a network driver is in use.** While it hosts the driver, the layer vetoes each request it receives to prepare the system or the network card for standby or hibernation, and logs each veto; Windows is expected to refuse the standby. If Windows goes to standby or powers the card down all the same, the adapter stops working. Once Windows is running normally again (after it resumes from standby, or at once if the card was powered down without standby), disable and enable the adapter in Device Manager; if it still does not work, restart Windows.
- **Wake-on-LAN will not be offered.** The driver's own power management is not used.
- **Removing the card while Windows runs will be handled as a removal only.** To use the card again, Windows has to find it again as new hardware, for example after a restart.

Full standby and resume support is planned for a later version.

## NDIS 6.20 drivers (Windows 7 network drivers)

On Windows 95 and NT 3.1 to 4.0, choose **NDIS 6.20 (Windows 7)** in the **NDIS level** group of Setup's **Reported levels** page, with the NDIS layer ticked, or run `SETUP.EXE /S /NDIS /NDISLEVEL=6.20`. Setup then installs `WKNDIS6.SYS`, the NDIS 6 layer, where the NDIS layer loads it: `System32\Drivers` on NT, the RDC WinWDM folder beside `WINWDM.386` on Windows 95. It saves the reported level 6.20 where every level is saved (`NdisMaxLevel` 0x614 in the kit's `WDMHOST` service key on NT, `NdisMaxLevel=6.20` in the `[WINWDM]` section of `SYSTEM.INI` on Windows 95), so every Windows 7 network driver RDC WinWDM runs is told NDIS 6.20 by `NdisGetVersion`. NDIS 5 drivers are still told 5.1, the most the NDIS layer gives them. `HOSTCTL ndis6 version 6.0` or `6.1` lowers what the NDIS 6 layer tells a driver, and `HOSTCTL ndis6 off` turns the layer off, as [maximum-level.md](maximum-level.md) says.

If the system has no `CNG.SYS`, Setup also installs `RDCCNG.SYS` beside the layer. This stand-in provides the supported BCrypt imports used by some Windows 7 network drivers. If an `RDCCNG.SYS` at that path belongs to another installation, Setup refuses the 6.20 choice and leaves the file in place.

Setup records the layer it installed with its size and SHA-256 (DESKTOP uses `Ndis620`, `Ndis620Id`, `Ndis620Stage` and `Ndis620Away` in the kit's uninstall key, and NT3 Setup uses `NDIS\NDIS620.ID`) and removes only that layer, as long as it is the file recorded: when you choose 5.0 or 5.1 again (after the new level is saved), when you remove the NDIS layer and when you remove the kit. The same record holds the stand-in's identity when Setup placed it. Setup removes that copy after removing the layer. If a file is in use, restart Windows and retry so Setup can finish using the saved record.

If Setup fails before it saves the levels, it takes back the layer it placed in that run. If it cannot take back the 6.20 layer, it keeps the NDIS layer it depends on and the ownership record for a retry. It never replaces a `WKNDIS6.SYS` it did not install, nor one put in place of the layer it installed; it stops with a message instead. While it installs or removes the layer it uses two names of its own: `NDIS\WKNDIS6.NEW` in the RDC WinWDM folder, and `WKNDIS6.OLD` beside the layer. A file of either name that Setup did not leave there is not touched: Setup stops while it is there, and you remove it and run Setup again. If the layer it installed has gone, choosing 6.20 again places it again. Removing the NDIS layer also resets a 6.20 level Setup saved, so adding the NDIS layer again installs the NDIS 6 layer only when you choose 6.20 again.

On Windows 95, NDIS 6.20 raises a WDM choice below 1.20 to WDM 6.00 (approximate), which the Windows 7 drivers need (`ZwOpenFile` and other kernel functions of WDM 1.20 and 6.0); WDM 1.20 or 6.00 chosen stays. A `WdmMaxLevel` entry below 1.20 in the `[WINWDM]` section of `SYSTEM.INI` that Setup did not write would hold the drivers below that, so Setup refuses NDIS 6.20 then and keeps the entry; remove it, or choose NDIS 5.0 or 5.1. On NT, choose WDM separately. To opt
in to WDM 6.00 there, enable approximate WDM in Setup or pass
`/WDM120 /WDM=6.00`. See [The approximate WDM 6.00 option](install.md#the-approximate-wdm-600-option).

Choosing 6.20 leaves the **WPA and WPA2 for Wi-Fi** box as selected. The NDIS 6.20 layer includes the Native 802.11 face, which translates Wi-Fi requests between the NDIS host and Native 802.11 miniports. The face is linked into the hosted layer, the Windows 2000 routed layer, the Windows 98 Second Edition and Me route B stub, and the Windows XP and Server 2003 carriers for x86 and amd64. On amd64, the supplicant uses the separate `WKNWPAP.SYS` WPA protocol. The [Native Wi-Fi readings](../testing/native-wifi-readings.md) identify the images used in guest tests and the release-image checks still due. A layer in use (loaded by the driver host) cannot be removed while Windows runs: Setup and the uninstallers keep its record, and you restart Windows and run Setup or remove the kit again.

On NT, install a Windows 7 network driver in these steps. The steps use the T2UB's `rtwlanu.sys` as the example:

1. [Convert the x86 package](inf-converter.md#the-command-line) for `nt4` or the NT 3.x target, and open the output folder in a command prompt. Keep the converted INF and every file the converter wrote beside it, the driver's data tables (for the T2UB `PHY_REG_PG_T2UB_V1_Enc.txt` and `TXPWR_LMT_T2UB_V1_Enc.txt`) included.
2. Run the `HOSTCTL install` line the converter's report gives, for example `HOSTCTL install RtlWlanu rtwlanu.sys /inf netrtwlanu.inf`. Besides the host and the driver, it copies the data files the INF's copy lists send to the drivers folder (`System32\Drivers`) from the INF's folder, and prints each one it copied or left. It keeps a file already there that differs and names it, and names a file missing beside the INF.
3. Look at the lines `HOSTCTL install` printed. If one says a data file is not beside the INF, copy that file into `System32\Drivers` by hand before going on. If one says a data file is not copied because the INF sends it to another directory, copy it to the folder the INF's `DestinationDirs` names for its list. If one says a file differs, the copy already there is kept; replace it only if no other driver uses it. Only copy lists of the INF's own install sections are followed, not those of an `Include` or `Needs` line.
4. Run `HOSTCTL boot` and `HOSTCTL start`.
5. Add the adapter as for an [NDIS 5 driver](#adding-a-network-adapter-on-windows-nt), then use `HOSTCTL ndis6 image SERVICE FILE.SYS`. Use `HOSTCTL ndis6 status SERVICE` to see the configured image.

On Windows 95, install the kit's NDIS 6.20 support and the driver's WDM or KMDF prerequisites. [Convert the x86 package](inf-converter.md#ndis-6-network-adapters) for Windows 95, then choose the converted INF in Found New Hardware or Device Manager. The INF writes `DevLoader=*WDMKIT` and `NTMPDriver=<installed SYS name>` directly to the device's software key using HKR. If Windows asks for a driver for the hosted `WKNDIS\ADAPTER` child, select the kit's `WKNDIS95.INF`. Remove the device in Device Manager and remove the WINWDM network adapter before removing the kit. Windows Setup manages the vendor file. For a separate manual installation on an eligible Net instance, use `HOSTCTL ndis6 image NNNN FILE.SYS` and `HOSTCTL ndis6 status NNNN`.

Read the converter's import report before installing. On Windows 95 a PCI driver that uses bus-master DMA through NDIS scatter-gather is served by the kit's DMA provider (design record 0120).

On Windows 95 and Windows NT 3.1 to 4.0, **Reported levels** offers **NDIS 6.20 (Windows 7)** with the NDIS layer. On Windows 2000, the WPA child offers NDIS 6.20 as a separate component. On XP and Server 2003, choose it in DESKTOP Setup ([below](#ndis-620-drivers-on-windows-2000-xp-and-server-2003)). On Windows Me, v1.3 provides route B for adapters with Windows 7 drivers, such as the e1000, the Intel 4965 and a USB Wi-Fi adapter (read with the real T2UB Nano), with the Me teardown fix of design record 0119 (maintainers). On Windows 98 Second Edition, route B does not work yet in v1.3; see [route B](#route-b-on-windows-98-se-and-me). DESKTOP Setup's **Reported levels** page on Windows 98 Second Edition and Me says this in one line under the NDIS radios ("NDIS 6.20 drivers: through the NDIS layer"; route B provides NDIS 6.20 per adapter through the INF Converter); the page has no NDIS 6.20 choice there and the line changes no setting. On Windows 98 First Edition, this kit installs no NDIS 6 route: Windows 7 network drivers are not supported there in v1.3, and vendor NDIS 5 drivers keep the WKN50F supplement. Windows Vista is not supported in v1.3; its NDIS 6 route (route D) and Native Wi-Fi on 98 First Edition are deferred to a later release (maintainers).

### Route B on Windows 98 SE and Me

**Windows 98 Second Edition: not supported yet.** In v1.3, network adapters with converted drivers do not work on Windows 98 Second Edition, whether the driver is a Windows 7 (NDIS 6) driver through route B or a converted NDIS 5 driver through WKN51, USB or PCI/PCIe alike. A real TP-Link Archer T2UB Nano (USB) stopped Windows at start-up with a fatal exception 0E after Update Driver, **Adopt network adapters** and a restart; an emulated RTL8111F with Realtek's Windows XP NDIS 5 driver is adopted and starts, but TCP/IP never opens the adapter; an emulated Intel 4965 is adopted but has no recorded traffic on a v1.3 build. The steps in this section are the procedure for PCI and PCIe adapters on Windows Me; on 98 Second Edition they are kept for reference only. See [Known limitations](known-limitations.md).

**Prefer Windows 7 drivers on Me.** On Windows Me, choose the adapter's Windows 7 (NDIS 6) driver, which goes through route B, over its Windows XP or 2000 (NDIS 5) driver, which the converter routes through WKN51: in v1.3 a converted NDIS 5 driver is adopted on Me, but no traffic has been shown.

**USB adapters with Windows 7 drivers on Me.** On kit 11, the real TP-Link Archer T2UB Nano (USB Wi-Fi, `rtwlanu.sys`) worked on Windows Me through Update Driver, **Adopt network adapters**, a restart, the WPA protocol and a WPA2-PSK join, with a DHCP address and pings answered (a manual reading by the maintainers). With a USB adapter on Me, start-up pauses about 1 to 2 minutes while its driver initialises, the first scan can be empty (refresh after about 30 seconds), and shutdown or restart can stall at the logo: power off, do not reset ([Known limitations](known-limitations.md); [USB wireless adapter on Windows Me](guides/wifi-usb-me.md)). Recovery after a stop at start-up, such as the T2UB's on 98 Second Edition: unplug the adapter and restart Windows (or start in Safe mode and disable the adapter in Device Manager), then release and remove the adapter as below.

For a compatible x86 NDIS 6 adapter, such as a PCI Ethernet adapter, the Intel 4965 with the Windows 7 `netw5v32.sys` driver or a USB Wi-Fi adapter with its Windows 7 driver, select **NDIS layer (optional)** in DESKTOP Setup and restart. The WKN51 component places the `WKN6R.SYS` template, `HOSTCTL.EXE`, `WKN6ADPT.DLL` and `WKN6A32.DLL` in Windows `SYSTEM\WKN51`. Setup also places the Win16 callback `WKN6ADPT.DLL` in `SYSTEM` for NetDi to find by name. Adoption enables Route B for that adapter independently of Setup's 5.0 and 5.1 choices. Its vendor driver's imports must be supported by the system and the installed supplements. The Intel 4965 uses the RDC supplicant over `WKNWPA.VXD`. Record 0119, section 5, records earlier emulator readings on Windows 98 SE and Me of the Intel 4965 with the Windows 7 `netw5v32.sys` driver, using trace builds with the USB tap. On the kit 10 build of v1.3, the Intel 4965 joined a network on Windows Me, took a DHCP address and answered ping; on 98 Second Edition it is adopted but has no recorded traffic on a v1.3 build. The real T2UB worked on Me on kit 11 (above); the MT7612U also needs the 98-family CNG integration, which comes in the next release (maintainers). The 98 family also keeps the supplicant for vendor NDIS 5 Wi-Fi drivers.

1. Convert the vendor's x86 driver package with [INFCONVC](inf-converter.md#the-command-line). Replace `HARDWARE_ID` with the adapter's hardware ID. (`/os w98se` targets Windows 98 Second Edition, where this route does not work yet.) If the converter report lists wdfldr.sys!KMDF (a KMDF driver), tick **KMDF framework (optional)** in Setup or give `/KMDF=own`; see [kmdf-98-own-route.md](kmdf-98-own-route.md).

   ```
   INFCONVC "<vendor-folder>" /os me /arch x86 /out "<converted-folder>" "/device:HARDWARE_ID"
   ```

2. In Found New Hardware, choose **Search for the best driver for your device**, tick **Specify a location**, give the converted folder and let Windows find the converted INF by the adapter's hardware ID (on Windows Me, choose **Specify the location of the driver (Advanced)** first). **Display a list of all the drivers** with **Have Disk** lists the converted models too: the converter leaves out a vendor INF's `[ControlFlags]` line `ExcludeFromSelect` for Windows 98 Second Edition and Me (TP-Link's Archer T2UB Nano package and Realtek's `Netrtle.inf` have one) and says so in the report (S8). The kit's `WKN6ADPT.DLL` hook verifies the copied vendor SYS and adopts the adapter during installation. It creates or reuses the checked companion `SYSTEM\VENDOR.SYS.W51.SYS` and binds the adapter to its private `SYSTEM\WK6RNNNN.SYS` copy of the template.
3. Follow the wizard's normal restart prompt. Adoption uses at most that one normal install restart of Found New Hardware, with no additional restart, user command or interactive repair for adoption. Bind TCP/IP if needed and check that traffic passes.

**Installing through Device Manager.** Found New Hardware stays automatic. Device Manager's **Update Driver** (and a driver installed for an adapter Windows already knows) installs the converted driver but does not adopt the adapter: the hook leaves that step to you, because Device Manager runs it with too little stack. <PENDING kit 10 reading: Update Driver installs and leaves the adapter unadopted, without a Rundll32 fault>

1. In Device Manager, open the adapter's Properties, choose **Driver**, **Update Driver**, and give the converted folder (the converter's output folder). Answer **No** if the wizard offers to restart.
2. From the Start menu, open **Programs**, **RDC WinWDM**, **Adopt network adapters** (it adopts every converted adapter staged on this computer that is not adopted yet; to adopt only this one, run `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` from `SYSTEM\WKN51`, with the NNNN and vendor SYS that `HOSTCTL ndis6 list` shows). Its window lists each adapter and ends with "Restart Windows now to use the adopted adapters." Press a key to close it.
3. Restart Windows.

If Windows restarts between steps 1 and 2, the vendor's NDIS 6 driver cannot load on its own and the adapter shows a yellow mark. That is expected: run **Adopt network adapters** (it adopts every converted adapter staged on this computer that is not adopted yet; to adopt only this one, run `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` from `SYSTEM\WKN51`, with the NNNN and vendor SYS that `HOSTCTL ndis6 list` shows) and restart. The same holds whichever way the adapter was installed: if it shows a yellow mark after installing (on Windows Me this can include Found New Hardware), adopt it the same way and restart. <PENDING kit 10 reading: Found New Hardware on Windows Me adopts or defers>

For an NDIS 5 driver built for Windows NT that the converter routes through the WKN51 scheme (such as the RTL8111E and RTL8111F), see [NT-form NDIS 5 drivers through the INF Converter](#nt-form-ndis-5-drivers-through-the-inf-converter) instead: that path is adoption only in v1.3.

**Updating the driver, any number of adapters.** Update Driver on an adapter that is still adopted ends on Windows' page saying the driver could not be installed, and leaves the adoption as it was: release the adapter first. <PENDING kit 10 reading: the wizard's exact wording when Update Driver meets an adopted adapter>

1. In Device Manager, disable each adapter to update (Properties, **Disable in this hardware profile**), then restart Windows.
2. Run **Release network adapters** from the Start menu (**Programs**, **RDC WinWDM**).
3. Run **Update Driver** on each adapter with its newly converted folder.
4. Run **Adopt network adapters** (it adopts every converted adapter staged on this computer that is not adopted yet; to adopt only some of them, run, for each, `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` from `SYSTEM\WKN51`, with the NNNN and vendor SYS that `HOSTCTL ndis6 list` shows), enable the adapters again and restart Windows.

**Removing an adapter.** **Remove** in Device Manager on an adapter that is still adopted is refused: windows refuses it (it shows its generic failure) and the adoption stays intact: release the adapter first (disable it in Device Manager, restart, run **Release network adapters**), then remove it in Device Manager. A released adapter, or one never adopted, is removed normally. <PENDING kit 11 reading: Remove of an adopted adapter on 98 SE and Me, refused without a Rundll32 fault>

**The commands.** The two Start menu items run these from `SYSTEM\WKN51` and keep the window open. Each line names the Net instance `NNNN` and the adapter's description.

- `HOSTCTL ndis6 adopt` adopts every adapter whose converted INF recorded `Ndi\WkN6Adopt` (or the NDIS 5 scheme's `Ndi\WkN51Adopt`), whose vendor SYS in `SYSTEM` matches that SHA-256, and that is not adopted yet. One line per adapter: `adopted`, `already adopted` or `refused:` with the reason. The last line says to restart Windows, or that nothing changed and no restart is needed. After an adoption, while the WPA protocol is not installed, a line before it says to add the protocol after the restart for a Wi-Fi adapter ([wireless.md](wireless.md)). It exits 0 when every such adapter is adopted afterwards, or there was none.
- `HOSTCTL ndis6 release` releases every adopted adapter that is disabled in Device Manager (the devnode's `ConfigFlags` or the current hardware profile's `CSConfigFlags` disabled bit) and whose driver is no longer loaded. An enabled adapter is skipped (`enabled: skipped`); a disabled one whose driver is still loaded says `restart first`. It goes on past a failure and exits 0 when every disabled adopted adapter was released, or there was none.
- `HOSTCTL ndis6 list` changes nothing. It prints, for each adapter that is adopted, can be adopted, or has a pending cleanup, its state, vendor SYS and whether it is enabled or disabled. It exits 0 when there is none, 1 when there are some, 2 on a read error.
- `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` and `HOSTCTL ndis6 release NNNN` act on one instance, as below.

In v1.3 route B works only on Windows Me, with adapters with Windows 7 drivers: **Adopt network adapters** adopts every converted adapter that is staged and not adopted yet; to adopt only one, use `HOSTCTL ndis6 adopt NNNN VENDOR.SYS`. On Windows 98 Second Edition adoption is reference only; release and removal stay available for recovery.

**Status and repair.** Find the adapter's four-digit `NNNN` under `HKLM\System\CurrentControlSet\Services\Class\Net`. From `SYSTEM\WKN51`, run `HOSTCTL ndis6 status NNNN` to see the selected image. For an interrupted adoption, disable and unload the adapter before retrying `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` (on Windows Me, for a compatible adapter with a Windows 7 driver; on 98 Second Edition, release the adapter instead). The command reconciles a recoverable interrupted transaction before attempting adoption. To recover and undo it, use `HOSTCTL ndis6 release NNNN`. For missing kit DLLs or template files, run desktop Setup maintenance. Close the command prompt before changing kit components.

The converted INF writes `Ndi\NdiInstaller` and `Ndi\WkN6Adopt` under the selected Net instance for the lifetime of that Windows driver installation. The adoption records the Enum instance in `Ndi\WkN6BoundEnum`, which HOSTCTL clears on release. In the kit's `WdmKit` uninstall entry, Setup records the Win32 helper and the two callback copies as `Ndis6A32`, `Ndis6Adpt` and `Ndis6AdptSystem`. Setup checks those identities during repair and clears the records during removal.

**Intel 4965AGN example (Windows Me).** The Windows 7 driver package's `netw5v32.inf` and `netw5v32.sys`, unchanged:

1. Run the kit's `DESKTOP\SETUP.EXE`. On the components page tick **NDIS layer (optional)** and **WPA and WPA2 for Wi-Fi**, finish Setup and restart Windows.
2. Start `INFCONV.EXE` from the kit. Under Driver folder choose the folder holding `netw5v32.inf` and `netw5v32.sys`, choose Windows Me and x86, press List devices, select the line with your card's hardware ID (for example `PCI\VEN_8086&DEV_4229&SUBSYS_11028086`; Device Manager shows it) and press Convert. On the command line the same is `INFCONVC "<vendor-folder>" /os me /arch x86 /out "<converted-folder>" "/device:PCI\VEN_8086&DEV_4229&SUBSYS_11028086"`.
3. Read the report. It names the install section shortened for the 9x setup engine (W19), the empty lists left out (W22) and the route B hook (W9); nothing has to be edited by hand.
4. In Found New Hardware, use the search route of step 2 of [route B](#route-b-on-windows-98-se-and-me), or, as Intel's INF does not hide its models, choose **Have Disk**, give the converted folder and select the Intel adapter. The hook adopts the adapter during the wizard. Restart when the wizard asks. Through Device Manager's Update Driver instead, run **Adopt network adapters** (it adopts every converted adapter staged on this computer that is not adopted yet; to adopt only this one, run `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` from `SYSTEM\WKN51`, with the NNNN and vendor SYS that `HOSTCTL ndis6 list` shows) before restarting ([Installing through Device Manager](#route-b-on-windows-98-se-and-me)).
5. In Device Manager, under Network adapters, the adapter's Properties should say the device is working properly. The kit's private copy `WK6RNNNN.SYS` is the driver Windows loads for it; it runs the vendor's `netw5v32.sys`, copied unchanged into Windows `SYSTEM`.
6. Add the supplicant's protocol: Control Panel, Network, Add, Protocol, Have Disk, the kit's `NDIS` folder ([wireless.md](wireless.md)); restart when asked. On Windows 98 First Edition and Second Edition, Setup has also put a copy of the protocol's INF in Windows' `INF` folder, so that Windows can bind the protocol to each further network adapter without showing a Select Device list. If a file of that name was already there and is not the protocol's INF, Setup keeps it and says so, and Windows may then show that list for each further adapter.
7. Open "RDC Wireless Networks" from its notification-area icon, choose the network and connect. `winipcfg` then shows the adapter's lease, and `ping` reaches the network.

**RTL8157 USB Ethernet example (not read on this release).** A USB Ethernet adapter with a Windows 7 driver is not read on Windows Me on this release, and adapters with converted drivers do not work on Windows 98 Second Edition (see the notes under "Route B on Windows 98 SE and Me" above); the steps stay as the record of the earlier readings. The Windows 7 x86 driver `rtump62x86.sys` of Realtek's package 7.61.20 requires the KMDF 1.9 pair (`WDFLDR.SYS` and `WDF01000.SYS`). The package's INF carries the RTL8157 lines commented out; the converter enables the line of the device you choose, so the vendor INF is used unchanged.

1. Install the KMDF 1.9 pair with WKWDFX using the [9x framework procedure](../design/0084-kmdf-on-windows-9x.md#31-what-the-user-supplies-how-the-files-come-out-and-where-they-go).
2. Run DESKTOP Setup with **NDIS layer (optional)** and [**Report WDM 1.20 (approximate)**](install.md#the-approximate-wdm-option-on-windows-98-and-me) ticked, and restart. On Me, use the supplement with the [KMDF default control pipe fix](../design/0084-kmdf-on-windows-9x.md#34-the-clients-usb); its `WKW120.SYS` supplies the pipe handle Me's USB stack requires.
3. Convert the package for the RTL8157: `INFCONVC "<vendor-folder>" /os w98se /arch x86 /out "<converted-folder>" "/device:USB\VID_0BDA&PID_8157"` (`/os me` for Windows Me), or in the window choose the row marked "(commented out in the INF)". The report's `S10` line names the line enabled.
4. Plug the adapter in. In Found New Hardware, choose **Search for the best driver for your device**, tick **Specify a location**, give the converted folder and let Windows find the converted INF by the adapter's hardware ID (on Windows Me, choose **Specify the location of the driver (Advanced)** first), and restart when the wizard asks. **Have Disk** with the list of all drivers is the alternative (see step 2 of the [route B procedure](#route-b-on-windows-98-se-and-me)).

**Reported level.** Route B reports NDIS 6.20 by default. An existing `NdisMaxLevel=6.0` or `NdisMaxLevel=6.1` in the `[WINWDM]` section of `SYSTEM.INI` lowers what `NdisGetVersion` and the `NdisVersion` configuration keyword report. Miniport admission and native NDIS 5.0 registration are independent of this setting. `HOSTCTL ndis6 version 6.0` or `6.1` writes that line, and `HOSTCTL ndis6 version auto` removes it. Remove the line or set `NdisMaxLevel=6.20` and restart to restore 6.20.

**Release or update.** Disable the adapter and restart to unload it, then run **Release network adapters** or `HOSTCTL ndis6 release NNNN`. Release restores the prior bindings and removes the files HOSTCTL placed. HOSTCTL preserves changed bindings and files whose contents have changed. Retry release if file deletion fails. Keep the adapter disabled until you remove it, bind it to a known native driver, or (on Windows Me, for a compatible adapter with a Windows 7 driver) adopt it again after updating. On Windows 98 Second Edition, release and remove it. A restored binding to the vendor's NDIS 6 driver cannot run natively. For an older hand-configured adoption, remove the adapter or bind it to a known native driver and verify any leftover copies before deleting them.

To remove a converted adapter, release it first, then remove it in Device Manager ([Removing an adapter](#route-b-on-windows-98-se-and-me)); Device Manager no longer removes an adopted adapter. A cleanup left by an earlier kit or an interrupted removal is finished by restarting Windows so the kit's installed HOSTCTL can run it. That cleanup is the value `NNNN` under `HKLM\Software\WINWDM\Ndis6Pending` (NDIS 6 scheme) or `HKLM\Software\WINWDM\Ndis51Pending` (WKN51 / NDIS 5 scheme); the same `HOSTCTL ndis6 settle-removed NNNN` settles both. If it is still there after the restart (a file was still in use, say), run `HOSTCTL ndis6 settle-removed NNNN` from `SYSTEM\WKN51`; `HOSTCTL ndis6 release NNNN` does the same first, then releases the adapter if it was not removed after all. The kit's uninstaller runs `settle-removed` once for each value before it checks. Setup refuses to remove the NDIS layer, the WDM supplement or the kit while an adoption or pending cleanup remains. Complete Device Manager removal or release the adapter before removing those components or uninstalling.

### NDIS 6.20 drivers on Windows 2000, XP and Server 2003

The XP SP3 x86 readings so far are emulator readings (design record 0117, section 11). The T2UB Wi-Fi reading is owed.

Setup offers NDIS 6.20 on Windows 2000, XP and Server 2003 (x86) and on XP and Server 2003 x64, any service pack. Setup has been read on Windows 2000 SP4, XP SP3 and Server 2003 SP2 x86 (emulated RTL8157 adapter). Earlier x86 service packs are unread. The x64 editions are to be read again with the own KMDF (planned readings). If an earlier service pack lacks a function a driver needs, the driver fails to load and the adapter does not start.

On Windows 2000, select **NDIS 6.20 (Windows 7)** in
`DESKTOP\WPA\SETUP.EXE` or run the kit's top-level
`SETUP.EXE /S /NDISLEVEL=6.20`. Only the supplicant requires the installed kit.
On 32-bit Windows XP and Server 2003, select **NDIS 6.20 (Windows 7)**
in DESKTOP Setup after choosing the Wi-Fi component, or use the same
top-level command.

On XP x64 and Server 2003 x64, run the kit's top-level `SETUP.EXE`.
Choose **NDIS 6.20 (Windows 7)** in DESKTOP Setup after choosing the
Wi-Fi component, or run `SETUP.EXE /S /NDISLEVEL=6.20`. Setup selects
the own KMDF automatically. If you explicitly decline that framework
with `/KMDF=none`, Setup exits with code 2 before making changes.
Interactive and silent Setup also exit with code 2 before installation
if the kit's Microsoft KMDF route is installed, pending or awaiting
cleanup. Remove it with `/REMOVE-KMDF`, restart Windows, then run
Setup again. A pending own KMDF installation can resume.
Restart Windows before starting an NDIS 6.20 adapter so the boot service
can select the own framework.

The child needs the own KMDF already installed if you run it directly.
It carries the x64 WKN6 loader. DESKTOP Setup installs the framework
from `KMDF/amd64/`, and WKN6 uses the own pair selected at boot. If that
pair is unavailable, the adapter cannot bind. There is no fallback to
Microsoft's native KMDF. Setup leaves an existing Microsoft framework
untouched. Remove the adapters and NDIS 6.20, then finish any pending
restart before removing the own KMDF.

The x64 route uses native `System32\Drivers` for WKN6 and the 64-bit
uninstall record.

The kit carries the x86 RDC WinWDM WDFLDR.SYS and WDF01000.SYS in
`KMDF/`, with WKWDFH.SYS, WKWDFB.SYS and the package manifest.
DESKTOP Setup's own KMDF option places the pair in the installed kit's
`KMDF/<build>/` folder. It registers its demand-start owner and its
boot-start publisher. Restart Windows before using drivers adopted
through the KMDF stubs.

On 32-bit XP and Server 2003, DESKTOP Setup places the kit's
`WDFLDR.SYS` and `WDF01000.SYS` in `System32\Drivers` and registers
`WkWdf01000` before running the child. It leaves out the kit's own
KMDF component. If a different file or a conflicting WkWdf01000
configuration is already present, Setup stops before making changes.
Restart Windows before using NDIS 6.20. Silent Setup returns 3010 when
NDIS 6.20 installation succeeds and Windows must restart. Remove the converted adapters
before removing NDIS 6.20. DESKTOP Uninstall or maintenance removes
the files and registration it placed once the layer is gone and the
framework is no longer in use. Setup keeps the framework and its
ownership records if it finds a loaded KMDF client, a present device
that needs KMDF, a foreign provider, or a check it cannot complete.
Kit Uninstall continues and records why in the Setup log. To retry
framework cleanup, remove the devices and drivers that use the pair,
restart Windows, then run this kit's Setup and Uninstall again. A
matching pair or registration that Setup reused stays under its
provider's ownership.

When running `DESKTOP\WPA\SETUP.EXE` directly on Windows 2000, XP x86
or Server 2003 x86, supply the native pair and service by following
the steps below. On Windows 2000, the child returns 3010 after successful
NDIS 6.20 installation when Windows must restart.

On Windows 2000, where DESKTOP Setup installs the kit's own KMDF by
default and does not offer NDIS 6.20, leave KMDF unticked in DESKTOP
Setup and provide the pair as described below before running
`DESKTOP\WPA\SETUP.EXE` with NDIS 6.20.

If neither framework file is present, copy the matching pair from `KMDF/`.
If an existing file
differs, leave it in place. Register the library once if the service
is absent.

```bat
sc create WkWdf01000 type= kernel start= demand binPath= System32\Drivers\WDF01000.SYS
```

Windows 2000 has no `sc.exe`: Microsoft supplied it separately there, in
the Windows 2000 Resource Kit. Without it, register the service with a
registry file. Save these lines as `WKWDF.REG` in Notepad, with an
empty line after the last one:

```text
REGEDIT4

[HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\WkWdf01000]
"Type"=dword:00000001
"Start"=dword:00000003
"ErrorControl"=dword:00000001
"ImagePath"="System32\\Drivers\\WDF01000.SYS"
```

Double-click the file and confirm, or run `regedit /s WKWDF.REG`.
The service manager reads services added this way only at the next
start, so restart Windows before running `DESKTOP\WPA\SETUP.EXE`.
If the key already exists, do not import the file; check its values in
Registry Editor against the requirements below.

If the service already exists, use `sc qc WkWdf01000` to check its
configuration. Setup requires an enabled kernel driver service with an
image path of `System32\Drivers\WDF01000.SYS` or
`\SystemRoot\System32\Drivers\WDF01000.SYS`. The own loader defaults to
`WkWdf01000` if the optional `Service` value under
`HKLM\SYSTEM\CurrentControlSet\Control\WkWdf\Kmdf\KmdfLibrary\Versions\1`
is absent. If the value is present, Setup requires it to name
`WkWdf01000`. Setup exits with code 2 before placing NDIS 6.20 and
records the diagnostic in `%TEMP%\WINWDM-NDIS620.LOG` in these cases.

- The kit's own KMDF route is installed, pending or still loaded, or
  Setup cannot confirm that it is absent. On Windows 2000, XP and
  Server 2003 x86, the WPA child tells you to run DESKTOP Setup, untick
  KMDF (or run DESKTOP Setup with `/REMOVE-KMDF`), restart Windows, then
  run the WPA child again.
- Either framework file is missing or differs from the matching pair.
- The library service is missing or invalid, or the optional mapping
  is unreadable or names another service.

WKN6 imports the loader directly, so a separate loader service is
unnecessary for this path.

On Windows 2000, XP x86 and Server 2003 x86 the WPA child leaves KMDF
provisioning to the prerequisite above. On x86, a vendor's Microsoft KMDF
coinstaller serves the vendor package's own framework requirements, and
the converter keeps the applicable KMDF sections. On XP x64 and Server
2003 x64, the converter leaves Microsoft's KMDF coinstaller out (its
`.Wdf` section, `KmdfService`, `KmdfLibraryVersion`, registration
and DLL) and reports this in `INFCONV.TXT`. The converted driver uses
the kit's own framework through WKN6.

Setup places `System32\Drivers\WKN6.SYS` and uses the shared
`HKLM\SYSTEM\CurrentControlSet\Services\WDMHOST\NdisMaxLevel`
DWORD `0x614`. It creates a configuration value and no WDMHOST service.
`HOSTCTL ndis6 version 6.0` or `6.1` lowers that value for WKN6.SYS, and
`HOSTCTL ndis6 version auto` removes it; WKN6.SYS then reports 6.20.
The layer connects to native NDIS 5.0 on Windows 2000, NDIS 5.1 on XP and
the native NDIS of Server 2003 (which reports 5.2). Server 2003 x86 uses the
XP x86 layer.

Install NDIS 6.20 first, then convert the adapter package on the system it
is for: the converter copies that system's `WKN6.SYS` into the converted
package. Convert the Windows 7 adapter package with the RDC INF
Converter's matching Windows 2000 x86 target (`/os w2k /arch x86`) or
Windows XP or Server 2003 target of either bitness (`/os xp` or `/os ws03`,
with `/arch x86` or `/arch x64`). For the x64 targets the package needs an
`NTamd64` section and a 64-bit driver. Select
**Bind through the WKN6 loader** (`/WKN6` in the command-line converter),
then install the converted INF in Device Manager. Each adapter package registers a
demand-start service and carries its renamed vendor driver and its own copy
of the loader, named `W6` and six letters or digits (for example
`W64K0QJD.SYS`; the report names it). Windows runs one driver file for one
service only, so each converted adapter needs its own copy: several
converted adapters can then run at once.

After installing a newer kit's NDIS 6.20, convert each adapter package again
and update its driver, because each package keeps the `WKN6.SYS` copy it
received when it was converted.

Uninstall every converted adapter in Device Manager before removing
**RDC WinWDM NDIS 6.20** from Add or Remove Programs. An adapter with a
registered device instance still prevents removal if its service is
stopped. An unreadable registration also prevents removal. Plug and Play
may leave a service and an Event Log source after removing an adapter.
Uninstall removes an orphaned service when it can verify the converter's
ownership mark and removes its matching Event Log source when it can
verify that registration. An older converted package may lack those
marks. Uninstall removes the renamed driver in `System32\Drivers` when
the file matches the SHA-256 prefix in its generated name and no other
service references it. It removes the adapter's loader copy the same way,
when the file matches the SHA-256 the converted INF recorded for it and no
other service uses it. Setup can verify files up to 8 MiB. Uninstall
logs a retained file and keeps the service's ownership marks so removal can
be retried. If XP still holds a verified orphan after adapter removal,
Uninstall removes what it can and marks the service for deletion at restart
if it can delete the adapter's loader copy. If XP refuses to delete a loaded
copy, Uninstall keeps the copy, reports it, and asks you to restart Windows
and run Uninstall again.
If it can move the shared driver to its private removal path, it can also
schedule that copy for deletion. Restart and run Uninstall again to finish
removing the entry in Add or Remove Programs.

For unattended removal, run `DESKTOP\WPA\SETUP.EXE /S /WKN6UNINSTALL`
from the kit. The command waits for Uninstall and returns 0 on completion
or when removal is waiting for a restart. A refusal returns 2. Uninstall
attempts to append restart requests, refusals and retained adapter
artifacts to `%TEMP%\WINWDM-NDIS620.LOG`. On x64 it also logs any carrier
files named `*_wkc.sys` after the instance check and leaves them in place.

The kit carries the matching x86 RDC WinWDM files `WDFLDR.SYS` and
`WDF01000.SYS` and their package metadata in `KMDF/`. On a fresh install,
`DESKTOP/SETUP.EXE` defaults to the own pair when the package matches the
system's architecture. On x86 Windows 2000, XP and Server 2003 and on XP x64
and Server 2003 x64, the manifest must
also include the owner for that architecture. Adopted drivers need startup
capture as well. Native drivers continue to use Windows' framework.
Setup places the pair under `KMDF/<build>/` in the installed kit.
Use `/KMDF=none` to skip the component. On NT 4.0,
`/KMDF=1.9 /ACCEPTMSLICENSE` accepts Microsoft's licence for a silent
install of the bundled coinstaller. `/KMDF=1.11 /KMDFDIR=folder` uses the
finished pair you supply. To install a different route through Setup, first
run maintenance with `/REMOVE-KMDF`.

On Windows XP x64 and Server 2003 x64, run `DESKTOP/SETUP.EXE` for
the own KMDF option. A kit with the amd64 payload carries the pair, owner,
boot publisher and both adopted-driver stubs in `KMDF/amd64/`. Setup
installs the pair and its manifest under `KMDF/amd64-<build>/` and
refreshes the kit's existing adopted stub copies. Restart Windows to select
the new build. If NDIS 6.20 is installed, remove it and finish any pending restart before removing the own KMDF.

Later release, not v1.3: Vista x64 uses its native framework.

When removing the amd64 own framework, Setup removes
`System32\Drivers\WkWdfLdr_wkc.sys` and
`System32\Drivers\WkWdf01000_wkc.sys` if they are its private carriers.
If Windows is using them, restart Windows and retry removal.

## Removing it

Remove the WINWDM network adapters in the network settings first (NT: Control Panel, Network, the adapter, Remove; Windows 95: Device Manager or the Network control panel), then remove the kit. Removing the kit deletes the files Setup put in place, `WKNDIS.SYS` in `System32\Drivers` on NT included, but not what the network settings installed from the `NDIS` folder. An NT adapter left in the network settings after the kit is removed does not start, after waiting `WaitSeconds` at each start of the system.

## WPA supplicant (wording approval in roadmap question 566)

On Windows 95 and NT 4.0, a kit built with the supplicant offers
"WPA and WPA2 for Wi-Fi" below the NDIS radios on **Reported levels**.
Setup starts it unticked, even when 5.1 is chosen (on a first interactive DESKTOP Setup without switches it starts ticked wherever it is enabled; see [The first window's defaults](install.md#the-first-windows-defaults)), and choosing a
level leaves it as you set it (maintainers: the Wi-Fi client choice starts
unticked by default, even when NDIS 5.1 is chosen). It starts ticked only
when Setup is started with `/WPA` or is run again over an installed
supplicant. You can change the checkbox while the NDIS layer is selected,
including for an adapter you will add later. For an unattended installation, use
`/S /NDIS /WPA`. `/WPA` without selected or installed NDIS is refused
before installation. Omitting `/WPA` installs no supplicant.

The supplicant's setup, which DESKTOP Setup places in the kit's `WPA` folder when you select WPA, runs on Windows 95, 98, Me, NT 4.0 and 2000. On Windows 98
Second Edition, Me and 2000 it can use the system's native NDIS 5.0, and the
NDIS layer need not be installed. On Windows 98 First Edition it needs the
NDIS supplement installed first. It refuses NT 3.1 to 3.51, where the NT 3.x
wizard's supplicant component installs the supplicant, and Windows XP and
later.

To add it to an installed kit, rerun DESKTOP Setup and select WPA (the
supplicant's setup is embedded in it; `/S` for silence). It finds the installed kit from its
Add/Remove Programs entry. Open "Wireless networks" in the Start menu's
Programs, RDC WinWDM group to use it. On NT its service starts with the system; on Windows 95 its
`WINWDM WPA` value under
`HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\RunServices`
starts `WKWPA.EXE /background` before logon.

Saved networks and their keys are under
`HKEY_LOCAL_MACHINE\SOFTWARE\WINWDM\Supplicant`, in
`configs\default\networks`. A WPA key is kept as its derived PMK, never
its passphrase; WEP keys are kept as given. On NT only Administrators and
LocalSystem have access through the running system; someone who can read
the hive from another system can still read the keys. On Windows 95 any
program or anyone with the disk can read them. "Forget" removes a network.

Remove "RDC WinWDM WPA supplicant" in Add/Remove Programs to remove it alone,
including every saved network and key. WDM and NDIS stay installed. Removing
the kit or its NDIS layer removes the supplicant first. A failed NT service
removal retains its files for a retry; a file in use may need a restart to
finish removal. On Windows 98, Me and 2000 the supplicant's WPA protocol is
removed in the network settings first; the removal is refused while the WPA
protocol is installed.

## KMDF 1.11 drivers on Windows 2000, XP and Server 2003

Vista is not supported in v1.3; support comes in a later release ([Known limitations](known-limitations.md)). The Vista notes in this section describe implementation deferred to that release.

A KMDF driver built against framework 1.11 (with the WDK for Windows 7 or later) asks for it, and Windows 2000 cannot load either of Microsoft's 1.11 files, and Windows XP and Server 2003 cannot load the library `wdf01000.sys`, because the files import names those systems lack. WinWDM's adopted-driver stubs (`WKW120L.SYS` on Windows 2000, `WKS600L.SYS` on XP and Server 2003, x86 and x64 (x64 through the carrier of record 0127); see the later-release note below for Vista) load `wdfldr.sys` and `wdf01000.sys` instead, so that the framework starts; on Windows 2000 they also bind the driver to it. Binding a driver to the framework on XP and Server 2003 is not covered by this page. RDC does not ship the two files and Setup does not bundle them: bring the 1.11 pair from a Windows 7 system (the version 1.11.9200 files of the same architecture as the target) and put them in `System32\Drivers`; where a driver's installer already put an older pair there, keep it and put the 1.11 pair beside it under other names (for example `WDFLDR11.SYS` and `WDF0100011.SYS`), naming those in `WkW120Image`. Until the maintainers decide otherwise this is by hand, and this page's steps are a draft.

- The stubs must be adopted for three services at once: `WdfLdr`, `Wdf01000` and the driver's own. The system loads one driver object per file, so each service needs its own copy of the stub, under its own file name (`<stub>_<service>.SYS`); a driver that imports `usbd.sys`, as USB network drivers do, takes the `U` stub (`WKW120U.SYS`, `WKS600U.SYS`). Set each service's `ImagePath` to its copy and `Parameters\WkW120Image` to the file it adopts (`WDFLDR.SYS`, `WDF01000.SYS`, the driver's `.SYS`), and check that the value reads back: under a `Wdf01000` key made by a vendor's coinstaller the `Parameters` key may not be made until the service key is written again whole.
- Write `Services\Wdf01000` and the value `Service` = `Wdf01000` under `HKLM\System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1`, and set `WdmApproximate` to 2 (the 6.00 level), as the framework asks for names of that level, under both `HKLM\System\CurrentControlSet\Control\WdmKit` (read first: a driver started at boot runs before the SOFTWARE hive is loaded) and `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. `HOSTCTL wdm120 off` removes the value from both places. On Windows 2000 Setup writes the value too, in both places: installing the Report WDM 1.20 option sets it to 1 in both, replacing a value set here, so set it to 2 again afterwards; removing the option or the kit removes it from both.
- A driver built for an earlier KMDF 1.x asks the 1.11 library, which serves earlier minor versions.
- Adopt every KMDF driver of the system: while the stubs serve `WdfLdr` and `Wdf01000`, a KMDF driver that is not adopted cannot bind to the framework.
- On XP x64 and Server 2003 x64 Microsoft's 1.11 pair is served by a carrier with a translated unwind table, because the pair's exception-unwinding data is of a form those systems cannot read for an image the stub maps (record 0127). Read in guests: the KMDF 1.11 legs, the record 0088 probe and route C with the RTL8157. Not read: release stub builds, real hardware, more than one CPU, a third-party KMDF 1.11 x64 client. Stopping the service normally removes `<service>_wkc.sys`, but if the service is never stopped that Microsoft-route file (for example, `WdfLdr_wkc.sys`) remains in `System32\Drivers` as residue after shutdown and Setup's uninstall leaves it there until it is removed by hand or the next service start overwrites it.
- Not exact: `DbgPrintEx` on Windows 2000 prints the error level only, and the Debug Print Filter mask of Windows XP has no effect there. The Windows 8 power-framework names (`PoFx...`) are not supplied, as on Windows 7. On Windows 2000 the framework's own trace provider (WPP) is never enabled. On Windows 2000, XP and Server 2003 the framework's ETW events are not delivered (the provider is reported never enabled), and its system-wake marking of a power request is kept in the request only.

Later release, not v1.3: Vista needs no stub, as it loads 1.11 itself, and re-pointing its own framework services would stop it at the next start; Vista x64 is not read.

Design: record 0099.

## Limits of the NDIS 5 host on Windows 95 and NT 3.1 to 4.0

`WKNDIS.SYS` hosts NDIS 5.0 and 5.1 miniports beside the system's NDIS for adapters on USB or another WDM bus, and for PCI adapters, whose resource, interrupt, port, memory-mapping, shared-memory and DMA calls it serves ([record 0110](../design/0110-pci-nic-hosting-as-built.md)). The EISA, MCA and PCMCIA buses answer as absent. The PCI readings are emulator readings on Windows NT 4.0; Windows 95 and NT 3.1 to 3.51 readings are owed. NDIS 6 PCI drivers use route A on Windows 95 and NT (records 0112 and 0120), or [route B on Windows 98 SE and Me](#route-b-on-windows-98-se-and-me).

Setup shows a message box when it installs the layer on Windows NT 3.1 to 4.0 and Windows 95. It tells you which folder to give the system when you add the hosted network adapter.

The cold-start Problem 02 of a USB NDIS 5.1 adapter behind the supplement is fixed on 98 Second Edition and Me. That is confirmed on an emulator only. 98 First Edition is not closed by that fix ([issue 0006](../issues/0006-win98-ndis51-cold-boot-problem-02.md)).
