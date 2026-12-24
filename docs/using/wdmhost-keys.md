# The registry keys of WDMHOST.SYS on Windows NT 3.1 to 4.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The wording is accepted as drafted (maintainers; roadmap task 4.5). What `WDMHOST.SYS`, the driver host, reads from the registry and writes into it, for an installer that installs a WDM driver to be hosted, as rdc-usb-windows' installer does (maintainers: "rdc-usb-windows installer writes them (Recommended)"). The form is design record 0003, section 3.12; the level settings are design record 0006.

Every key named here is under `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST`, unless it says otherwise.

## The host's own service: `Services\WDMHOST`

The host is an ordinary kernel driver service. `HOSTCTL install` makes it with these values, through the Service Control Manager; an installer that does not use `HOSTCTL` writes the same.

| Value | Type | Value written | What it does |
|---|---|---|---|
| `Type` | REG_DWORD | 1 | a kernel driver |
| `Start` | REG_DWORD | 1 by Setup, `HOSTCTL install` and `HOSTCTL early on` (early start); 3 after `HOSTCTL early off`; 1 by `HOSTCTL boot`, 2 by `HOSTCTL boot auto`; 0 for a boot start, as text-mode Setup is expected to make the service from a driver disk (below, "The system's start") | 3: started on demand (`HOSTCTL start`, or `WDMWAVE.DLL` the first time a program asks for wave or MIDI devices); 1: started with the system; drivers for keyboards, mice and touch screens load at once, all others after Windows has given the drive letters; 2: started by the Service Control Manager |
| `Group` | REG_SZ | `Keyboard Port` by early start; absent otherwise | starts the host before Windows' keyboard and pointer class drivers |
| `ErrorControl` | REG_DWORD | 1 | the system goes on if the host does not start |
| `ImagePath` | REG_EXPAND_SZ | `\SystemRoot\System32\drivers\WDMHOST.SYS` | the host's file, where `HOSTCTL install` copies it |
| `DisplayName` | REG_SZ | `WINWDM driver host` | its display name, as the Service Control Manager keeps it |

The host reads `Start` at its start: with 1, on NT 3.1 to 4.0, drivers that do not lead to a keyboard or pointer wait for the drive letters. It reads none of the other values itself; NT's own loader does.

## Early start

`HOSTCTL early` shows whether it is on, `HOSTCTL early on` and `HOSTCTL early off` change it from the next restart. Setup turns it on and leaves it off after `early off`. It also leaves a start setting that you chose. The key `EarlyStart` below the service holds what was there before (`PreviousStart`, `PreviousGroup`, `PreviousTag`, `State`, `UserOff`); do not change it.

## Whether the host is installed

An installer that needs the host, as rdc-usb-windows' does on NT 3.1 to 4.0 (its question 497), finds it by the key `Services\WDMHOST` with a `Start` other than 4 and the file its `ImagePath` names. The WDM level the host reports does not have to be read: it is 1.10 on every NT release, by the maintainers' decision (maintainers: "Report 1.10 (Recommended)"; design record 0003, section 3.7), or 1.20 or 6.00 at a start with `WdmApproximate` 1 or 2 in force (below), lowered by `WdmMaxLevel`, by the system-wide `WdmLevel`, or for one driver by its own `WdmLevel` (below); the host writes no value that says it.

## A hosted driver: `Drivers\<NAME>`

One key for each driver the host loads. `<NAME>` is the driver's name, which the host also gives it as its service name.

| Value | Type | Who writes it | What it does |
|---|---|---|---|
| `ImagePath` | REG_SZ | the installer, or `HOSTCTL install` | the driver's file. The host maps it itself; NT's own loader does not load it |
| `HardwareIds` | REG_MULTI_SZ | the same | the hardware IDs the driver is the function driver for, as its INF lists them |
| `Start` | REG_DWORD | the same | 4: the host does not load the driver; any other value or none: it does |
| `PortQuirks` | REG_DWORD | by hand, for troubleshooting | bit 0: the driver's port writes are written to the host's log; bit 2: its port reads as well; bit 1: each byte or word write goes as a read and write of the whole DWORD, for an emulated device that only decodes DWORDs. 0 or none in ordinary use |
| `WinMM` | REG_DWORD | `HOSTCTL install` | 1: a sound driver that `HOSTCTL` connects to Windows programs. The host does not read it |
| `WdmLevel` | REG_DWORD | by hand or `HOSTCTL level`, for troubleshooting | the WDM level the driver is told: 0x100 for 1.0, 0x105 for 1.05, 0x110 for 1.10, 0x120 for 1.20, 0x600 for 6.00 (the last only with `WdmApproximate` = 2). None in ordinary use: the driver is told what the host reports, 1.10, 1.20 with `WdmApproximate` = 1 in force, or 6.00 with `WdmApproximate` = 2. It can only lower; a value above what the host reports, or another number, is not honoured and the host's log says so. It takes effect when the driver is next loaded, in practice at the next start of the system. See "What 1.0 does" below |
| `HostStatus`, `HostDevices` | REG_DWORD | the host, at each start | what the driver's start ended with, and in how many device stacks it is |

The key's path is what the host gives the driver's `DriverEntry` as its registry path, so a driver's own settings that it reads from its registry path go here too.

`Drivers\<NAME>\AddReg\<ID>` holds the settings an INF's install section gives a device the driver is installed for, `<ID>` the hardware ID with `\` written as `#`: a value `Function` (REG_DWORD), the values `Class` and `ClassGuid` (REG_SZ) with the class and class GUID of the INF's `[Version]` section, which the host gives a driver that asks for its device's class, and subkeys `Driver`, `Hardware` and `Interfaces\<reference>` with the INF's `HKR` values. `HOSTCTL install /inf` writes them; the host copies them into the keys of each device it starts.

The subkeys `Driver.NoClobber` and `Hardware.NoClobber` hold, under the same subkeys, a REG_DWORD of 1 with the name of each value that the INF marks as not to be replaced (`FLG_ADDREG_NOCLOBBER`, 0x00000002 in the line's flags). The host writes such a value into a device's key only when the key has none of that name, so a setting changed there stays at the next start; a value without a mark is written again at each start. Marks are honoured by the host of 1.7 and later: until the restart after an upgrade the earlier host still runs and writes such a value again. Settings installed by 1.6 or earlier have no marks until `HOSTCTL install /inf` is run again for the driver. To have the INF's value back, delete the value in the device's key. `HOSTCTL install /inf` writes and removes the marks; an installer that writes these keys itself writes the marks first and then the values.

`HOSTCTL remove NAME` deletes the `AddReg` subtree first, then deletes `Drivers\<NAME>`.
The removal takes effect at the next host start. Driver-created subkeys
outside the INF subtree are preserved and prevent deletion of the driver
key. If removal fails, some or all INF settings may already be gone.

A library (an export driver) that a hosted driver imports and the host loads for it is told its own level, never its user's: from its own key `Drivers\<NAME>`, `<NAME>` the library's file name without its extension (`WKLVLIB` for `WKLVLIB.SYS`), with a `WdmLevel` value as above, else the system-wide value, else what the host reports. `HOSTCTL level <NAME> ...` makes that key when the library is in `System32\Drivers` and has none. On Windows 2000 and later `HOSTCTL install`, `HOSTCTL host register` and `HOSTCTL level <NAME> ...` are refused and write nothing, since no driver host reads the service or these entries there.

A driver that reads settings from `Services\<NAME>` itself (with `RTL_REGISTRY_SERVICES`) reads a key the host neither makes nor reads. The installer writes there only the driver's own settings, with no `ImagePath`, `Type` or `Start` that would let NT's own loader start the driver beside the host, or with `Start` 4.

## What the host keeps for itself

| Key or value | Type | What it is |
|---|---|---|
| `Devices\<key>` and its `Device Parameters` | keys | each device's keys, which a hosted driver opens with `IoOpenDeviceRegistryKey`; `<key>` is `Pci.<bus>.<device>.<function>` (in decimal) for a PCI function, the same key each time a function is found at that place, or a hosted driver's child's device and instance IDs. A driver gets `<key>` from `IoGetDeviceProperty` as `DevicePropertyDriverKeyName`. `UpperFilters` and `LowerFilters` in either of them name the device's filters |
| `Interfaces\<n>` | keys | the device interfaces of the drivers, made again at each start of the host: `Category` (the interface class GUID as text) and `CategoryGuid` (the same, REG_BINARY), `Path` (`\.\WDMIF<n>`, the name a program opens), `Target` (the device object it leads to), `Driver` (the function driver's name), `Enabled` (REG_DWORD, 0 or 1), `Reference` (the reference string, where there is one), with the INF's `HKR` values of that interface |
| `SavedLog` | REG_BINARY | the host's log, saved at the system's shutdown; `HOSTCTL log /saved` shows it |

## The system's start

For a system that starts from a disk behind a hosted driver, or that text-mode Setup installs from a driver disk (design record 0035). The host reads each hosted image from its file if it opens. If the open fails, the host can ask a boot provider, a kernel driver of the installer's that holds the files in memory and answers on `\Device\WdmHostImages`.

Use system start (`Start=1`, set by `HOSTCTL boot`) for drivers stored on disk. If the file open returns `STATUS_OBJECT_PATH_NOT_FOUND` or `STATUS_OBJECT_NAME_NOT_FOUND` and the provider device is absent, the host logs `host: WDMHOST boot start needs a boot image provider when the hosted image path is unavailable. Use Start=1 or supply a provider. Later load requests are honoured.` once. It writes the failed image load's status to the affected driver's `HostStatus` and sets `HostDevices` to zero. Other provider lookup failures are logged with their status. A kernel driver can issue `WK_BOOT_IOCTL_HOST` to retry after the volume becomes available or the provider loads.

| Value | Type | Who writes it | What it does |
|---|---|---|---|
| `BootQuietMs` | REG_DWORD | the installer of the boot case | after its start loaded drivers, and after a provider's request, the host waits until no hosted device has been added and no enumeration is pending for this long |
| `BootWaitMs` | REG_DWORD | the same | the longest tree wait. Either tree wait value absent or 0, no tree wait |
| `BootDiskWaitMs` | REG_DWORD | the installer or boot provider for a system on a hosted USB boot disk | replaces the tree wait with a wait for a successfully started USB storage function whose driver has created a SCSI port. Recommended 25,000 ms, also the maximum. Absent or 0 selects the tree wait |

The installer sets `BootDiskWaitMs` only on a system whose NT volume is on hosted USB storage and whose boot recipe supplies the storage driver and keys before the first wait. The boot disk's controller must be driven by a driver hosted by WDMHOST. Leave `BootDiskWaitMs` unset if WINUSB owns that controller, since the WINUSB bridge starts after the initial wait. Use a single hosted USB storage device for this boot route so a different device cannot end the wait. After either wait ends, a device that has yet to attach may be unavailable when the system's disk and keyboard class drivers enumerate.

## WINUSB's settings, read and not written

Where WINUSB's NT driver is installed, the host reads, never writes, its service key `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\winusbnt` (design record 0026): its `Start`, and its `DisableControllers` and `DisableTbt` from `Parameters` under that key, else from the key itself, as WINUSB reads them. A controller those settings give to WINUSB gets no hosted driver; one they leave out may. To have a hosted driver take, say, the xHCI controllers while WINUSB keeps the others, `DisableControllers` is set to 8 (WINUSB's own documentation gives the bits: 1 UHCI, 2 OHCI, 4 EHCI, 8 xHCI); `DisableTbt` set to 1 leaves the Thunderbolt and USB4 host interfaces to the host. WINUSB reads them once, at its own start, so the host honours them only when it starts before WINUSB (both started with the system, the host first); when WINUSB has already started, every controller it can take is left to it. A key or value the host cannot read leaves the controllers to WINUSB. After changing either setting, restart the system before starting WINUSB. Installing, enabling or starting WINUSB while hosted drivers drive controllers is not covered and can give a controller to both stacks.

## The level settings for the whole system

For troubleshooting only (design record 0006); none is there in ordinary use.

| Value | Type | What it does |
|---|---|---|
| `WdmMaxLevel` | REG_DWORD | the maximum WDM level reported: 0x100, 0x105, 0x110 or 0x120. It lowers what the host reports, 1.10 or with `WdmApproximate` 1.20, for every driver, and is a ceiling over every `WdmLevel`; a value above what the host reports, or another number, is ignored and logged. Unlike a system-wide `WdmLevel`, 0x100 is honoured. `HOSTCTL maxlevel wdm` writes it; `docs/using/maximum-level.md` describes it |
| `WdmLevel` | REG_DWORD | the level told to every driver that has no `WdmLevel` of its own: 0x105 for 1.05, 0x110 for 1.10. A system-wide 0x100, 1.0, is not honoured on NT: it would put every hosted driver on paths written for Windows 98 |
| `IgnoreLevels` | REG_DWORD | 1: every `WdmLevel`, `WdmMaxLevel` and `WdmApproximate` is ignored and every driver is told what the host reports |
| `WdmApproximate` | REG_DWORD | 2: the approximate WDM 6.00 option, the level of Windows 7 (design record 0086): everything 1 gives, and the host supplies the services of WDM 1.30, 6.00 and the Windows 7 kernel additions that NT 3.1 to 4.0 lack, reports 6.00, so that a driver built for Windows 7 finds them; some of those are approximations (`docs/using/approximate-apis.md`). Every driver the host serves sees the level at once; `WdmMaxLevel` still only lowers it. Written by `HOSTCTL wdm120 600`; the same rules as 1 for the mark and for ignoring. 1: the approximate WDM 1.20 option (a draft, design record 0040, section 5.2): the host supplies approximations of `MmAllocateMappingAddress`, `MmFreeMappingAddress`, `MmMapLockedPagesWithReservedMapping` and `MmUnmapReservedMapping` and reports WDM 1.20, its partial names counted toward it. 0 or none: the default, 1.10, without the four. Another number, size or type is ignored and logged. Written by `HOSTCTL install` from setup's choice when it creates the service, and by `HOSTCTL wdm120 on`, `600` and `off`; read once at the host's start, and ignored with the other level settings by `IgnoreLevels` and a `LevelsPending` mark. `docs/using/maximum-level.md` describes it |
| `LevelsPending` | REG_DWORD | written by the host while it starts drivers that are told a level of their own (or a level lowered by `WdmMaxLevel`), and at every start with `WdmApproximate` in force, and taken away once they have started. Found at a start, it means the last start did not get that far: the WDM level settings (`WdmLevel`, `WdmMaxLevel`) and `WdmApproximate` are ignored for that start, and the log and `HOSTCTL level` say "Level settings were ignored: the last start did not finish." |

`HOSTCTL level` lists every driver the host has loaded with the level it is told and why, and for a library the drivers that use it. If the host cannot write and flush `LevelsPending` before the first driver told a level of its own, no driver is told a level of its own in that start, and the log says so.

## The audio settings for the whole system

Also directly under `HKLM\System\CurrentControlSet\Services\WDMHOST` (design record 0181). A change applies after the next restart.

| Value | Type | What it does |
|---|---|---|
| `VolumeControl` | REG_DWORD | 1, the default, gives Windows' own Volume Control and the taskbar speaker a volume and mute for each WDM sound device. 0 turns this off. |
| `SoftwareMixer` | REG_DWORD | 1, the default, mixes several programs for a sound device that plays one stream at a time. 2 mixes for every WDM sound device. 0 turns mixing off. |
| `RateConversionQuality` | REG_DWORD | 0 Good, 1 Better, 2 Best. Best: a Pentium or later processor is recommended. It takes far more computing than Good: if sound stutters, choose a lower quality. |

`WinMMAuto`, a REG_DWORD of `HOSTCTL`'s own, says which parts of the connection to Windows programs `HOSTCTL install` made (1 wave, 2 MIDI, 4 mixer) and `HOSTCTL remove` takes back.

The host keeps each device's levels under the `Levels` key beside them. USB devices of the same model that have no serial number share one volume and mute.

## What 1.0 does

A driver told 1.0 takes the system for Windows 98 and goes the ways it has for Windows 98, which may use what only Windows 98 has and fail on NT: rdc-usb-windows' drivers, told 1.0, end their threads through Windows 98's kernel and fail at the first stop of a device (design record 0006, section 4.1). The value is for a driver whose fault is on its NT way and whose Windows 98 way uses only what NT also has. The level is the one thing that changes: the system's version (`PsGetVersion`) still says 3.10 to 4.0, so a driver that reads both sees 1.0 on an NT version, which no real system gives, and may not understand it (record 0006, section 5).
