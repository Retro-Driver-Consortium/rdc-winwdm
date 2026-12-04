# The NDIS layer: installing it and adding a network adapter

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Wording approval is recorded in roadmap question 566. What the optional NDIS layer installs, how a network adapter of it is added to the system's network settings, the values its drivers read, and how it is removed. The design is design records 0030 and 0031; this page says what to do.

The NDIS layer lets an NDIS 5 network driver run beside the system's own NDIS: `WKNDIS.SYS` hosts the NDIS 5 driver, and a translator presents each adapter it drives to the system as an ordinary network adapter, which the system's protocols, TCP/IP among them, bind to as to any other. The NDIS 5 driver itself, for example a USB network adapter's, is not part of WINWDM: it is installed with the USB stack that drives the adapter (on NT, through the driver host `WDMHOST.SYS`; see `HOSTCTL.EXE` in `README.md`).

The Windows 98 First Edition NDIS supplement and WPA supplicant are in scope for release 1 under the maintainers' decision in the note to roadmap question 580. The rest of the WINWDM NDIS layer belongs to release 2. See the [RDC USB release scope](release-notes.md#release-scope).

## Which NDIS 5 drivers it takes

`WKNDIS.SYS` takes drivers written for NDIS 5.0, the level of Windows 2000, and drivers for Windows XP that register as NDIS 5.1, so long as they use no service of NDIS 5.1 beyond those of 5.0. A driver that asks is told that NDIS is version 5.1 by default, or 5.0 when a 5.0 ceiling is configured. On either setting, an NDIS 5.1 driver is told, as on Windows XP, when its adapter is unplugged, if the driver asks for that, and that the computer runs on mains power: it is told so on a portable computer running on its battery too, so a driver that saves power on battery does not save it here. A driver that needs a service `WKNDIS.SYS` lacks does not start, and the name it lacks is logged. Drivers for NDIS 6, those for Windows Vista and later, do not run.

## Installing it

The NDIS layer starts unticked on the components page where it is offered. On Windows 95 and NT 3.1 to 4.0, Setup installs the base WINWDM driver in either case. Windows 98, Me and 2000 already supply WDM, and their defaults install no WINWDM components. Tick the NDIS box or run `DESKTOP\SETUP.EXE /S /NDIS` to install the network component where it is offered. To add it to an existing kit, remove the kit and install it again with the box ticked.

| System | What Setup puts where |
|---|---|
| Windows NT 3.1 to 4.0 with Program Manager (`NT3\SETUP.EXE`) or NT 4.0 with Explorer (`DESKTOP\SETUP.EXE`) | `WKNDIS.SYS` in `System32\Drivers`; `OEMSETUP.INF`, `WKNDIS3.SYS` and `WKNDIS31.SYS` in the `NDIS` folder of the kit folder (`WINWDM` in the Windows folder) |
| Windows 95 (later release, `DESKTOP\SETUP.EXE`) | `WKNDIS.SYS` beside `WINWDM.386` in the kit folder; `WKNDIS95.INF` and `WKNDIS95.SYS` in its `NDIS` folder |
| Windows 98 First Edition (DESKTOP) | The system supplies NDIS 4.1. Setup offers the optional NDIS 5.0 supplement, `WKN50F.SYS`, which also supplies NDIS 5.1 names. |
| Windows 98 Second Edition and Me (`DESKTOP\SETUP.EXE`) | The shared 5.1 supplement and the routed stub in the Windows `SYSTEM\WKN51` folder: `WKN51.VXD`, `WKN51L.SYS`, `WKN51M.SYS`, `WKN51R.SYS` and the detectors |
| Windows 2000 (`DESKTOP\SETUP.EXE`) | `WKN51.SYS`, `WKN51U.SYS` and `WKN51K.SYS` in `System32\Drivers` for per-service adoption |
| Windows XP or later | No NDIS supplement |

On NT, Setup does not install the NDIS layer if a `WKNDIS.SYS` is already in `System32\Drivers`: it says so, and that file is left as it is. Delete it by hand if it is left from an earlier kit, then run Setup again.

## Adding a network adapter on Windows NT

Do this once for each NDIS 5 adapter you will use, after the NDIS 5 driver for it is installed. One added adapter stands for one hosted adapter; it waits for one to appear when the system starts, since a USB adapter appears only after its bus is enumerated.

1. Windows NT 4.0: Control Panel, Network, the Adapters tab, Add, then Have Disk. Windows NT 3.1, 3.50 and 3.51: Control Panel, Network, Add Adapter, then `<Other> Requires disk from manufacturer` at the end of the list.
2. Give the kit's `NDIS` folder, the `NDIS` folder inside the folder the kit was installed to.
3. Choose the entry for your system: "WINWDM network adapter (Windows NT 3.50, 3.51 and 4.0)" or "WINWDM network adapter (Windows NT 3.1)".
4. Let the network settings bind TCP/IP and the other protocols to it, set its address or DHCP as for any adapter, and restart.

The network settings copy the driver (`WKNDIS3.SYS` or `WKNDIS31.SYS`) into `System32\drivers` and make its services; they show the adapter as "WINWDM network adapter".

## Adding a network adapter on Windows 95

When the NDIS 5 driver's adapter is running, Windows finds a new device, "WINWDM network adapter". When the new hardware wizard asks for its driver, give the kit's `NDIS` folder, inside the folder the kit was installed to (Other Locations, or Have Disk). The wizard copies `WKNDIS95.SYS` into the system folder and installs the adapter; Windows then binds its protocols to it as to any network adapter. The device's instance identifier is made from the adapter's permanent hardware address.

## The values the NT adapter reads

Each adapter added on NT has a key under `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services`, named by the network settings for that adapter, whose `Parameters` key holds these values. Change them with the registry editor, then restart.

| Value | Type | Written by the setup | What it does |
|---|---|---|---|
| `WaitSeconds` | REG_DWORD | 30 | how long, in seconds, the adapter waits at the system's start for the NDIS layer and a hosted adapter to take; 0 to 3600, any other value taken as 30. Past it, the adapter does not start; the driver for NT 3.50 to 4.0 also writes an entry to the system's event log |
| `AdapterNumber` | REG_DWORD | not written | the hosted adapter this one takes, numbered from 0 in the order the hosted adapters became ready. Without it, the adapter takes the first hosted adapter no other one has taken. It selects a number in the order the hosted adapters became ready, not a hardware address: if that order changes, it selects another adapter |
| `BusType` | REG_DWORD | 0 | for the system's NDIS, which is told the adapter is on no bus of the machine; the adapter does not read it; leave it |
| `BusNumber` | REG_DWORD | 0 | for the system's NDIS; the adapter does not read it; leave it |

The Windows 95 adapter has no values of its own to set. WINWDM writes one value into the adapter's driver key (`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\Net\` and the adapter's four-digit number) each time the adapter appears, once its driver is installed: `WkNdisAddress` (REG_SZ), the adapter's permanent hardware address in twelve hexadecimal digits, by which `WKNDIS95.SYS` finds the hosted adapter it stands for. Leave it; it is written again each time. With one hosted adapter the value is not needed; with two, an adapter installed while the system runs starts after the next restart.

## Choosing the reported NDIS level

On Windows 95 and NT 3.1 to 4.0, the optional WKNDIS host defaults to NDIS 5.1. Select 5.0 on the Reported levels page or pass `/S /NDIS /NDISLEVEL=5.0` to cap what it reports and accepts. Tick the layer only if the newer adapter driver you plan to install needs it. See [Installing WINWDM](install.md) and [manual limits](maximum-level.md).

On Windows 98 SE, Me and 2000, the native default is 5.0. WKN51 is a separate opt-in for drivers that need its extra functions. With WKN51 selected, Setup offers 5.1 and checks the WPA and WPA2 box when you choose it. You can clear the box. On Windows 2000, enter the installed driver's service name so Setup can adopt it and set its reporting level. On Windows 98 SE and Me, follow the per-instance preparation below after Setup, run `HOSTCTL ndis51 adopt NNNN`, then run `HOSTCTL ndis51 version NNNN 1` for a 5.1 report (use `0` for 5.0).

On Windows 98 First Edition, tick the NDIS supplement in Setup or run `SETUP.EXE /S /NDIS`. Adding `/NDISLEVEL=5.0` gives the same result. `WKN50F.SYS` supplies NDIS 5.1 names. Miniports register with the system at 5.0 and `NdisGetVersion` reports 5.0. Setup keeps the 5.1 radio disabled. A miniport that imports any of the [13 refused names](../design/0044-ndis-51-beside-ndis-50.md#332-windows-98-first-edition-supplement) fails to load. A miniport that creates a control device must call `NdisMRegisterDevice` after native `NdisMRegisterMiniport`, for example from `MiniportInitialize`, and drain and close its control requests before deregistration or driver unload.

## Limiting the NDIS version reported

The NDIS layer reports NDIS 5.1 to the NDIS 5 drivers it hosts, and takes the characteristics of a driver that registers 5.0 or 5.1. A setting, `NdisMaxLevel`, can only lower what it reports and takes, for a driver that misbehaves at the newer version: with 5.0 set, the layer reports 5.0 and a driver that registers 5.1 is refused with `NDIS_STATUS_BAD_VERSION`, so that a driver that tries 5.0 next runs as on Windows 2000. The values are 5.0 and 5.1; nothing is below 5.0, since the layer hosts NDIS 5 drivers, and a value above what the layer supports, or that is no NDIS version, is ignored and logged. The value is `NdisMaxLevel` (REG_DWORD, 0x500 or 0x501; `HOSTCTL maxlevel ndis 5.0` writes it) in `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST` on Windows NT, and the line `NdisMaxLevel=5.0` of the `[WINWDM]` section of `SYSTEM.INI` on Windows 95. It is read when the system starts. `docs/using/maximum-level.md` describes it, with the one for the WDM level. It does not change the version of the system's own NDIS that each adapter is presented to (NDIS 3.0 or 4.0).

## Files an NDIS 5 driver reads

Some NDIS 5 drivers, wireless ones especially, read firmware or tables from files when their adapter starts. `WKNDIS.SYS` looks for such a file under the system's `System32\Drivers` folder, by the name the driver gives (`rtl8188E\rtl8188Efw.bin`, for example, is `System32\Drivers\rtl8188E\rtl8188Efw.bin`): on NT under the system folder, on Windows 95 under the Windows folder, where `System32\Drivers` may not exist until the driver's installer makes it. The driver's own installer puts its files there; if a file is missing, the driver is told so, and what it does then is the driver's.

## NDIS 5.1 drivers on Windows 2000

Windows 2000 loads NDIS drivers itself, with its own NDIS 5.0, and refuses a driver built for Windows XP that registers NDIS 5.1 or calls an NDIS 5.1 function that Windows 2000 lacks. The layer can load a connectionless driver through its stub and register it with native NDIS as 5.0. Use one adopted service per stub filename on Windows 2000. A driver whose imports cannot be resolved fails to load. The driver's own files and INF are not changed. Install the driver with its own INF first. Setup with the NDIS layer ticked places the stubs on Windows 2000, `WKN51.SYS`, `WKN51U.SYS` and `WKN51K.SYS`, into `System32\Drivers`, never over a file already there; otherwise copy them there by hand. Run `HOSTCTL ndis51 adopt SERVICE`, using the driver's service name. HOSTCTL reads the driver's PE import table. It selects `WKN51K.SYS` for a KMDF driver that imports `wdfldr.sys`, including one that also imports `usbd.sys`. For other drivers it selects `WKN51U.SYS` if they import `usbd.sys` and `WKN51.SYS` otherwise. The KMDF stub needs the Microsoft KMDF files installed by the driver's own coinstaller. The kit ships none of those files. Windows cannot load `WKN51K.SYS` without them. A KMDF driver that has already failed to start on its own needs a restart of Windows after adoption; disabling and enabling the device is not enough (design record 0071). HOSTCTL refuses if the selected stub is missing or the service is already adopted. It writes these values of the service's key, `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\<the driver's service>`:

- `ImagePath` (REG_EXPAND_SZ) points to the selected stub in `System32\Drivers`.
- `WkNdis51OriginalImagePath` in the service's `Parameters` subkey: the original `ImagePath`, with its original type, kept for the undo.
- `WkNdis51Image` (REG_SZ) in the service's `Parameters` subkey: the file name of the driver's own `.SYS` in `System32\Drivers`, as its INF installed it, for example `rtwlanu.sys`; a name with no folder.

A routed driver reports NDIS 5.0 by default. On 98 SE and Me, install the supplement and adopt the Net instance before setting its report with the installed HOSTCTL. To select 5.1 manually, run `HOSTCTL ndis51 version SERVICE 1` on Windows 2000 or `HOSTCTL ndis51 version NNNN 1` for an adopted Net class instance on 98 Second Edition or Me. Use `0` to select 5.0 again. The command writes `WkNdis51ReportVersion` (REG_DWORD) in the service's `Parameters` or in `HKLM\System\CurrentControlSet\Services\Class\Net\NNNN` respectively. Restart Windows to apply the setting.

Restart Windows. To undo adoption and reset the version, run
`HOSTCTL ndis51 version SERVICE 0` before
`HOSTCTL ndis51 release SERVICE` and restart Windows. The version value
persists across release and readoption. HOSTCTL restores the saved
`ImagePath` and deletes `WkNdis51OriginalImagePath` and
`WkNdis51Image` from `Parameters`; it refuses when no original path is saved. If a registry write fails, HOSTCTL rolls back the earlier writes. As a fallback, set the values above by hand, preserving the original path and its type in `WkNdis51OriginalImagePath` before changing `ImagePath`; to undo by hand, restore that saved path and type and delete the two adoption values. Delete `WkNdis51ReportVersion` as well to return to the default. A driver the loader cannot bind (it calls a function neither Windows 2000 nor the loader has) does not start, as any driver that fails its start; the loader's debug output names the function it could not find. The installer's NDIS component places the stubs and adopts a miniport named on its command line: `SETUP.EXE /S /NDIS /NDIS51=SERVICE` adopts `SERVICE` after placing the stubs. Setup records one service per kit installation. To have Setup adopt a different service, remove the kit first. With no `/NDISLEVEL` switch, silent Setup keeps the target service's reporting setting. The uninstaller releases that miniport and asks `HOSTCTL ndis51 inuse` whether any adopted miniport is left (exit 0 when none is, 1 when some remain, 2 when the services cannot be read), and removes the stubs only when none is left, keeping the whole kit otherwise; a miniport already released by hand counts as released. Release each adopted miniport with `HOSTCTL ndis51 release SERVICE` and remove the kit again, and do not adopt a miniport while the kit is being removed: a miniport adopted then could lose its stubs.

## NDIS 5.1 drivers on Windows 98 Second Edition and Me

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

1. Install the driver with its vendor INF. Use the adapter's `Driver`
   value under `HKEY_LOCAL_MACHINE\Enum` to find
   `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\Net\NNNN`.
   Use its four-digit instance number in the commands below.
2. On the build machine, run
   `python -B src/installer/wkn51probe.py DRIVER.SYS OUTPUT_DIRECTORY`
   from the source tree with the miniport image in place of `DRIVER.SYS`.
   Copy the resulting `DRIVER.SYS.W51.SYS` companion beside that image
   in the Windows `SYSTEM` directory. Regenerate the companion for a
   new driver revision. If the generator reports "routed miniports
   must import NDIS functions by name", the image imports from
   `ndis.sys` by ordinal and cannot use routed adoption. Stop before
   running HOSTCTL. The generator prints the error on the build
   machine. HOSTCTL checks the companion file's presence.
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
4. To select 5.1, run `HOSTCTL ndis51 version NNNN 1`. Zero or a
   missing value selects 5.0. Restart Windows.

To undo adoption, run `HOSTCTL ndis51 version NNNN 0` to reset the
persistent choice, then `HOSTCTL ndis51 release NNNN` to restore the
original driver values and remove the saved adoption values. Restart,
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

## Removing it

Remove the WINWDM network adapters in the network settings first (NT: Control Panel, Network, the adapter, Remove; Windows 95: Device Manager or the Network control panel), then remove the kit. Removing the kit deletes the files Setup put in place, `WKNDIS.SYS` in `System32\Drivers` on NT included, but not what the network settings installed from the `NDIS` folder. An NT adapter left in the network settings after the kit is removed does not start, after waiting `WaitSeconds` at each start of the system.

## WPA supplicant (wording approval in roadmap question 566)

On Windows 95 and NT 4.0, a kit built with the supplicant offers
"WPA and WPA2 for Wi-Fi" below the NDIS radios on **Reported levels**.
Selecting 5.1 checks it and selecting 5.0 clears it. You can change the
checkbox while the NDIS layer is selected. The driver search reports
possible WPA adapters. You can tick the checkbox for an adapter you will
add later. For an unattended installation, use
`/S /NDIS /WPA`. `/WPA` without selected or installed NDIS is refused
before installation. Omitting `/WPA` installs no supplicant.

The supplicant setup refuses NT 3.1, 3.5 and 3.51 for now: the NT 3.x
wizard writes no `WdmKit` uninstall key for it to find. The NT 3.x wizard's
supplicant component is a later step.

To add it to an installed kit with NDIS, run `WPA\SETUP.EXE` from the kit's
installation files (`/S` for silence). It finds the installed kit from its
Add/Remove Programs entry. Open "Wireless networks" on the desktop to use
it. On NT its service starts with the system; on Windows 95 its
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

Remove "WINWDM WPA supplicant" in Add/Remove Programs to remove it alone,
including every saved network and key. WDM and NDIS stay installed. Removing
the kit or its NDIS layer removes the supplicant first. A failed NT service
removal retains its files for a retry; a file in use may need a restart to
finish removal. Windows 98, ME, 2000 and XP are refused by this setup;
the protocol doors for 98, ME and 2000 belong to a later installer.
