# The maximum reported level: limiting the WDM and NDIS version RDC WinWDM reports

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Wording approval is recorded in roadmap question 566. DESKTOP and NT3 Setup select the fully supported default. Choose another offered level in Setup or change the maximum manually. See [install.md](install.md) for switches and design record 0006, section 13, for the design.

## What is reported by default

| Part | System | Reports by default | Asked through |
|---|---|---|---|
| The driver host, `WDMHOST.SYS` | Windows NT 3.1, 3.50, 3.51 and 4.0 | WDM 1.10 | `IoIsWdmVersionAvailable` |
| `WINWDM.386` | Windows 95 | WDM 1.0, or 1.20 with the option | `IoIsWdmVersionAvailable` |
| The NDIS layer, `WKNDIS.SYS` | Windows 95 and NT 3.1 to 4.0, where installed | NDIS 5.1 | `NdisGetVersion` and miniport registration |

WDM 1.20 requires the approximate option on the NT driver host and on Windows 95. Windows 95 also requires the opt-in for the 1.05 and 1.10 ceilings. On Windows 98, Me and 2000, Setup writes no ceiling for the native defaults.

## The setting

There are two values, one for WDM and one for NDIS, and each is its own: a WDM value does not limit NDIS, and the other way round.

| Setting | Meaning | Values |
|---|---|---|
| `WdmMaxLevel` | the highest WDM version a driver is told | `1.0`, `1.05`, `1.10`, `1.20`; `6.00` on Windows 95 only |
| `NdisMaxLevel` | the highest NDIS version the NDIS layer reports and accepts from a network driver | `5.0`, `5.1`; `6.0`, `6.1` and `6.20` with the optional NDIS 6.20 layer |

Setup offers WDM 6.00 and NDIS 6.20 as options on the systems [install.md](install.md) names. On Windows 98 and Me, the WDM 6.00 option adds services and keeps the system's WDM level. On NT, WDM 6.00 is written as `WdmApproximate` = 2 and no `WdmMaxLevel` (the host's ceiling values stay 1.0 to 1.20), and NDIS 6.20 as `NdisMaxLevel` = `0x614` with the layer.

- **It can only lower.** A value equal to what is reported changes nothing. A value above what the part supports is ignored: the part goes on reporting what it supports, and its log says that the value was ignored and why.
- **A value that is not one of those** (`1.5`, `4.0`, a number that is not a level, text, a value of the wrong type) is ignored, and the log says so. NDIS 4.0 and 3.0 are not values: the NDIS layer hosts NDIS 5 drivers and nothing is below 5.0.
- **It is read when the system starts** (when the driver host starts on NT, when `WINWDM.386` starts on Windows 95 and 3.x). A change takes effect at the next start of the system.
- **Setup saves the choices.** Removing a value returns the backend default. On NT use `HOSTCTL maxlevel` or the registry editor. On Windows 95 and 3.x edit `SYSTEM.INI`. On Windows 95, Setup keeps an existing manual WdmMaxLevel or NdisMaxLevel, skips writing the corresponding page choice and reports the kept value in its details. On NT 4.0, DESKTOP refuses a request to change to WDM 6.00 or add NDIS 6.20 when the registered WDMHOST service belongs to another installation. For other choices, Setup keeps that service's existing reporting settings and continues installing the kit and any selected NDIS layer. Setup notes the kept WDM settings in its details when you choose a non-default WDM level or the approximate opt-in. It also notes the kept NDIS settings when you install the NDIS layer. Use `HOSTCTL maxlevel` to change reporting ceilings and `HOSTCTL wdm120 on` or `HOSTCTL wdm120 off` to change the approximate opt-in.

### Windows NT 3.1 to 4.0

The values are in the host's service key, `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST`, as REG_DWORD, made with the registry editor:

| Value | Type | Data |
|---|---|---|
| `WdmMaxLevel` | REG_DWORD | `0x100` for 1.0, `0x105` for 1.05, `0x110` for 1.10, `0x120` for 1.20 |
| `NdisMaxLevel` | REG_DWORD | `0x500` for 5.0, `0x501` for 5.1; with the NDIS 6.20 layer `0x600` for 6.0, `0x601` for 6.1, `0x614` for 6.20 |

Or with `HOSTCTL`: `HOSTCTL maxlevel wdm 1.0`, `HOSTCTL maxlevel ndis 5.0`, `HOSTCTL maxlevel wdm auto` (removes the value), and `HOSTCTL maxlevel` alone to show both; it writes only a level at or below what is reported. `HOSTCTL level` shows the maximum reported WDM level in force and, for each driver, the level it is told and why. The host's log (`HOSTCTL log`) has one line for a value in force and one for a value ignored.

**Setting `WdmMaxLevel` to 0x100 (1.0)** puts every driver the host loads on the paths it has for Windows 98, which may use what only Windows 98 has. rdc-usb-windows' drivers fail at the first stop of a device told 1.0. Use it only to find out whether a driver's fault is on its NT path. The WDM level settings (`WdmMaxLevel` and every `WdmLevel`) are protected as `docs/using/wdmhost-keys.md` describes: a start that did not finish is followed by one that ignores them, which the log and `HOSTCTL level` say. `NdisMaxLevel` is not part of that protection: a refused network driver stops no start. Setting `IgnoreLevels` to 1 in the same key ignores `WdmMaxLevel`, `NdisMaxLevel` and every `WdmLevel`.

The maximum is a ceiling over the per-driver and system-wide `WdmLevel` values of `docs/using/wdmhost-keys.md`: a `WdmLevel` above it is lowered to it, one below it stands.

### Windows 95

The values are lines of the `[WINWDM]` section of `SYSTEM.INI`, read when Windows starts, given as the version:

```
[WINWDM]
WdmMaxLevel=1.00
NdisMaxLevel=5.0
```

The number the registry takes (`0x110`) is accepted as well. `WINWDM.386` must be named in `[386Enh]` (`device=<folder>\WINWDM.386`); Setup does that on Windows 95. The Windows 3.x host and its settings are planned for [release 3](win3x-driver-host.md).

- **WDM:** these systems report 1.0 by default, and with the option `[WINWDM] WdmApproximate=1` (below) 1.20 is reported; `WdmMaxLevel` then lowers it. Without the option nothing is below 1.0, so no value lowers the answer, and `1.05`, `1.10` and `1.20` are above what is reported and are ignored, with a line on the debug port (0E9h).
- **One driver lower than the rest (Windows 95):** with `WdmApproximate` in force, a driver hosted on a device can be told a lower WDM level than the others by the REG_DWORD `WdmLevel` (or a four-byte REG_BINARY, the form a Windows 95 INF writes) in that device's software key (`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\<class>\<instance>`, the key that names its `NTMPDriver`): 0x100, 0x105, 0x110 or 0x120, and only below the level reported. It is read when the driver is loaded, applies to the device's own driver and not to its filters, and only lowers; any other value is ignored, which `WINWDM.386`'s log says. With WDM 6.00 selected, `rdcuxhci.sys` of RDC USB needs `WdmLevel` = 0x100 on its controller's and root hub's devices until a release of that driver no longer requires it.
- **NDIS:** on Windows 95, `WINWDM.386` passes the `SYSTEM.INI` cap to `WKNDIS.SYS` at boot and mirrors it to `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WinWdm`. A registry failure leaves the configured cap in force. A missing setting clears the cap even if an earlier value remains in the registry. An `IgnoreLevels` REG_DWORD of 1 overrides the cap after a verified publication. Make the cap setting in `SYSTEM.INI`.

Other hosted registry reads on Windows 95 can still fail with `STATUS_UNSUCCESSFUL` (0xC0000001) if the registry is locked before the native file worker has started. This can affect a driver's Parameters key. If the loader cannot read the installation folder from `WDMKIT\StaticVxD`, it falls back to `%WINDIR%\WINWDM`. A library in a custom installation folder may then fail to load during early boot.

## What it does to NDIS

The layer defaults to NDIS 5.1. With `NdisMaxLevel` set to 5.0, it refuses 5.1 registration with `NDIS_STATUS_BAD_VERSION`. A miniport that supports 5.0 can fall back to it. The translators continue to use the native NDIS interface.

The NDIS 6.20 Setup box writes NdisMaxLevel as 0x614 in the WDMHOST
service key on NT 3.1 to 4.0 or as NdisMaxLevel=6.20 under [WINWDM] in
SYSTEM.INI on Windows 95. On Windows 2000, XP and Server 2003, Setup
writes the same 0x614 in the WDMHOST service key for WKN6.SYS. Hosted
NDIS 6 miniports then see 6.20 from NdisGetVersion and an integer read
of NdisVersion. NDIS 5 miniports are not told 6.20: the NDIS 5 host
tells them 5.1, the most it serves, and on Windows 2000, XP and Server
2003 they keep the system's own answer (record 0117, question 907).
The NDIS 5 host continues to register NDIS 5 miniports through its
existing ABI. The setting takes effect when the provider loads. Use
HOSTCTL ndis6 version 6.0 or HOSTCTL ndis6 version 6.1 to lower it. HOSTCTL ndis6 version auto removes the value and
restores the defaults of the installed providers. HOSTCTL writes the
level where the layer reads it: NdisMaxLevel in the WDMHOST service key
on every NT system, and the NdisMaxLevel line under [WINWDM] in
SYSTEM.INI on Windows 95, 98 and Me. On Windows 2000, XP and Server 2003, where
WKN6.SYS alone reads the WDMHOST value, HOSTCTL maxlevel ndis takes only
6.0, 6.1, 6.20 or auto and refuses 5.0 and 5.1. HOSTCTL maxlevel wdm
takes only auto there: the WDM level is the system's own, and the
option for adopted drivers is HOSTCTL wdm120.

HOSTCTL ndis6 status reads the configured values. HOSTCTL ndis6 off
sets WkNdis6Disabled (REG_DWORD) to 1 under the WDMHOST service key on
NT 3.1 to 4.0 or the WinWdm service key on Windows 95. HOSTCTL ndis6 on
sets it to zero. On other systems HOSTCTL ndis6 on and off are refused:
no layer there reads the value. Setup sets it to zero when installing
this component, so installation
enables the layer even when it was disabled earlier. On NT route A,
HOSTCTL ndis6 image SERVICE FILE.SYS writes ImagePath for a driver
already registered with WDMHOST. On Windows 95 the corresponding
command takes the four-digit Net class instance of an adapter already
configured with the WINWDM software DevLoader, and writes NTMPDriver.
Keep the named image in the system's driver directory. HOSTCTL ndis6
status SERVICE or HOSTCTL ndis6 status NNNN reads back the image setting.

## What it does not change

`WdmMaxLevel` and `NdisMaxLevel` limit the reported WDM and NDIS levels and the NDIS version accepted at miniport registration. The maximum settings leave the available imports and the answers from `PsGetVersion` and `USBD_GetUSBDIVersion` as supplied by the host. On Windows 98 and Me the supplement's separate approximate WDM option controls the version helpers as described below.

## The approximate WDM option on NT

WDMHOST supplies the four reserved-mapping APIs on NT 3.1 to 4.0 at either reporting level. A successful allocation reserves system address space for later maps. The names the host supplies only in part (design record 0040, section 5) are supplied either way; with the option they count toward WDM 1.20.

| Host start | WDM level the host implements | `WdmMaxLevel` 1.0, 1.05 or 1.10 | `WdmMaxLevel` 1.20 |
|---|---|---|---|
| without the option (the default) | 1.10 | lowers to it | above what is implemented: ignored, and logged |
| with the option | 1.20 | lowers to it | 1.20: changes nothing |
| with the option, not in force: `IgnoreLevels`, a `LevelsPending` mark found, or the mark not written | 1.10 | ignored, with every level setting | ignored |

- **The mark.** At every start with the option the host writes `LevelsPending` and makes sure it is on the disk before it tells any driver the level, and takes it away once its drivers are loaded and their devices started. Found at the next start, it means that start did not finish, and the option and the other level settings are ignored once. If the mark cannot be written, the option is not in force for that start.
- **`HOSTCTL maxlevel wdm 1.20`** is written only while the option is on and the host implements 1.20 with it. `HOSTCTL level` and `HOSTCTL maxlevel` show the level implemented for the running start and whether the option is in force, off or ignored.

## The approximate WDM option on Windows 95

```
[WINWDM]
WdmApproximate=1
```

`1` opts in; no entry and `0` are the default; any other text is ignored with a line on the debug port (0E9h). On Windows 3.x the entry is ignored. Without the option a driver that imports one of the three names below is not loaded.

The option supplies three names that Windows 95 does not have, as approximations:

- **`ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime`:** the identity. The VMM backend's system time is the CMOS clock's, which Windows 95 keeps in local time, so a time the backend gave converts to itself; a UTC time from elsewhere is off by the bias.
- **`ExIsProcessorFeaturePresent`:** the processor's own answer from CPUID and CR4, except that `PF_FLOATING_POINT_PRECISION_ERRATA` is always false (the division test is not made).

The names `WINWDM.386` supplies only in part (design record 0040, section 5) are supplied either way; with the option they count toward WDM 1.20.

- **Recovery.** Windows 95 has no level mark. If a start with the option fails, take the line out: start the machine to the start menu's "Command prompt only", edit `SYSTEM.INI`, and remove the `WdmApproximate=1` line, then start Windows again.
- **`WdmMaxLevel`:** with the option in force, `1.05`, `1.10` and `1.0` lower the reported level; without it, `1.05`, `1.10` and `1.20` are above what is reported and are ignored.

## The approximate WDM option on Windows 2000

- **When it is read.** The setting is read once when the supplement is loaded, with the first adopted driver; every adopted driver loaded while it stays loaded sees that answer. A change takes effect when every adopted driver has been unloaded and one is loaded again, at the latest at the next start.
- **Safe Mode.** In Safe Mode the option is off for every adopted driver, whatever the setting says, so that a start that fails with it can be mended there: turn it off with `HOSTCTL wdm120 off`, or release the driver with `HOSTCTL wdm120 release SERVICE`.
- **What it supplies on Windows 2000:** `CmRegisterCallback` and `CmUnRegisterCallback` (never called back), `KeAreApcsDisabled` (by the IRQL alone), `KeQueryRuntimeThread` (0), `PoRequestShutdownEvent` (an event never set), `MmProtectMdlSystemAddress` (nothing protected), the reserved mappings (made only when the driver maps, and can fail), the `IoWMI` consumer names (no data block found), `WmiTraceMessage` and `WmiTraceMessageVa` (nothing logged), `WmiQueryTraceInformation` (not found), `MmIsVerifierEnabled` (no verifier) and `MmAddVerifierThunks` (not supported).

## The approximate WDM option on Windows 98 and Me

Setup offers two tiers of additional WDM services on Windows 98 First Edition, Second Edition and Me. The supplement registers its exports beside the system's WDM.

- **The level.** Both tiers keep the system's IoIsWdmVersionAvailable answer for imports and lookups: 1.00 on either edition of Windows 98 and 1.05 on Me. A driver that requires 1.10, 1.20 or 6.00 through that call refuses to load, as on the system without the supplement. Drivers must probe the exports they need. On Second Edition and Me the supplement still registers the four remove-lock routines together when it detects that IoReleaseRemoveLockAndWaitEx is absent (design record 0083, question 717). A driver that imports a refused name is refused at load. MmGetSystemRoutineAddress returns NULL for a refused name where the system has no export of its own (design record 0109).
- **Version helpers.** When the supplement publishes the required bindings, `PsGetVersion`, `RtlGetVersion` and `RtlVerifyVersionInfo` use Windows XP 5.1.2600 at option 1 and Windows 7 6.1.7601 Service Pack 1 at option 2. Available helpers fall back to installed-version facts when the tier is unavailable. At the completed option 2 tier, `RtlIsNtDdiVersionAvailable` answers TRUE through `NTDDI_WIN7SP1`. A driver can use these version answers to select its corresponding NT path. [Design record 0042, section 4.2](../design/0042-wdm-120-opt-in.md#interim-wdm-level-on-windows-98-and-me).
- **The mark.** With the option the supplement first writes the REG_DWORD `LevelsPending` = 1 beside the setting and makes sure it is on the disk before it adds anything of the option's, and takes it away once Windows has started. Found at a start, it means the last start with the option did not finish: the option is ignored for that start, and the mark goes once Windows has started. If a start with the option fails, the next start is made without it; delete `WdmApproximate` with the registry editor then to keep it off.

What the option supplies on these systems, each an approximation that does less than Windows XP does:

- **Event state.** Call `KeReadStateEvent` at or below DISPATCH_LEVEL. After a successful poll, the supplement sets the event again. This restores a consumed auto-reset signal and leaves an already signaled notification event set. In the brief interval between the poll and the set, another waiter can miss an auto-reset signal or be released by the set. A concurrent clear or reset of either event kind can be undone, and a reset of the auto-reset event can report a clear prior state.
- **Executive resources:** `ExAcquireSharedStarveExclusive` and `ExAcquireSharedWaitForExclusive` wait behind a thread waiting for the resource exclusively, so a caller holding what that thread needs can deadlock, and a thread already holding the resource shared is let in again where it should wait; `ExReleaseResourceForThreadLite` releases for the calling thread only; `ExSetResourceOwnerPointer` changes nothing; `ExConvertExclusiveToSharedLite` releases and acquires again, so another thread can take the resource in between.
- **Time:** `ExSystemTimeToLocalTime` and `ExLocalTimeToSystemTime` use the time zone's bias read at the start, `ActiveTimeBias`; the system time is taken as UTC, and the bias stays as it was at the start after a change of time zone or of daylight saving time.
- **Stacks:** `IoGetStackLimits` and `IoGetInitialStack` give the 4 KB page the caller's stack is on, which is less than the stack: a driver that checks its remaining stack is told less than it has.
- **Threads:** `KeAreApcsDisabled` answers by the IRQL alone; `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` are the system's pair (on 98 first edition only where its code matches the recorded fingerprint, otherwise a driver that imports them from `ntoskrnl.exe` is not loaded, and one that imports them from `WKW120.SYS` directly runs without the region), which raises the virtual IRQL inside the region and so also holds off special kernel APCs; `KeQueryPriorityThread` answers 8 for every thread; `KeQueryRuntimeThread` answers 0.
- **Interrupt lock:** `KeAcquireInterruptSpinLock` raises to the interrupt's synchronize level, also masks every interrupt, and returns the previous IRQL for `KeReleaseInterruptSpinLock`; only the outermost acquisition gives the interrupts back.
- **Memory descriptor lists:** `MmAdvanceMdl` refuses an MDL mapped to a system address, and keeps the pages it passes locked until the next start; `MmProtectMdlSystemAddress` protects nothing; the reserved mappings (`MmAllocateMappingAddress` and its three partners) are made only when the driver maps, at another address, and can fail.
- **Constant answers:** `IoFreeErrorLogEntry` frees nothing (a little pool lost per call); `IoSetStartIoAttributes` is ignored; `IoRequestDeviceEject` (98 first edition) ejects nothing; `PoSetSystemState` does not tell the power policy; `PoRegisterSystemState` and `PoUnregisterSystemState` (98 first edition) hand the registration to the system's own execution-state routine where its code matches the recorded fingerprint, and are refused otherwise (their effect on the system's idle policy is not established); `PoRequestShutdownEvent` gives an event that is never set; `KeRegisterBugCheckCallback` and `CmRegisterCallback` take the routine and never call it; `ZwFlushKey` answers success; `ZwOpenSymbolicLinkObject` finds no link; `ZwSetInformationFile` is not supported; `ObGetObjectSecurity` gives no descriptor; the `IoWMI` names find no data block.

## Setting the reported levels, by system

Windows Vista (32-bit and 64-bit) is not supported in v1.3; support comes in a later release. Vista is left out of the tables below; its settings are deferred to that release.

Most drivers need no setting. A maximum level or a per-driver WDM level can only lower what a system reports; the approximate WDM option (on 98 and Me it adds services only), the NDIS 6.20 layer and a per-adapter NDIS 5.1 setting can raise it. A change takes effect when the system next starts (on XP and Server 2003, when the adopted driver next loads). Run HOSTCTL from an administrator account on NT. `HOSTCTL.EXE` is in the kit's top-level folder, in `HOST\` and in `NT3\`, and in `SYSTEM\WKN51` of the Windows folder on 98 SE and Me; run it from the folder that holds it. Setup's Reported levels page sets the machine-wide levels; HOSTCTL changes them later and sets the levels for one driver.

### What a driver is told, by system

This table says where a level can be set for one driver and where it cannot. The pages named at the end give the values.

| System | WDM level a driver is told | NDIS level a driver is told |
| --- | --- | --- |
| NT 3.1 to 4.0 | 1.10 by default; 1.20 or 6.00 with the approximate option (`WdmApproximate`). A per-driver `WdmLevel`, a system-wide `WdmLevel`, and the `WdmMaxLevel` ceiling over both can lower it; `IgnoreLevels` = 1 ignores all of them. | 5.1 from the NDIS layer; select 5.0 in Setup or set `NdisMaxLevel` to cap it. `NdisMaxLevel` is machine-wide: there is no per-adapter NDIS value on NT. Windows 7 (NDIS 6) drivers on the NDIS 6.20 layer are told 6.20; `HOSTCTL ndis6 version 6.0\|6.1` lowers it. |
| Windows 95 | 1.0; 1.20 or 6.00 with the approximate option; Setup raises a choice below 1.20 to 6.00 when NDIS 6.20 is chosen. With `WdmApproximate`, a per-driver `WdmLevel` in the device's software key can lower one driver; `WdmMaxLevel` lowers all. | 5.1; `NdisMaxLevel` in `[WINWDM]` caps it, machine-wide. Windows 7 (NDIS 6) drivers on the NDIS 6.20 layer are told 6.20; `HOSTCTL ndis6 version 6.0\|6.1` lowers it. |
| Windows 98 FE, SE and Me | Always the system's own (1.00 on 98, 1.05 on Me). The Setup options add services only. Own KMDF on 98 SE and Me raises Setup's WDM choice to 6.00 (services only). | 98 SE and Me: the machine-wide choice made in Setup (`Ndis51ReportVersion`), 5.0 if none. Override one adapter with `HOSTCTL ndis51 version NNNN 1` or `0` (`WkNdis51ReportVersion` in its Net key). A later adoption inherits Setup's level. If the vendor `.SYS` changes, release the adapter (on 98 SE, release it and do not adopt it again: converted network drivers do not work there in v1.3, so adoption is reference only) and, on Me, adopt it again (for WKN51 this is adoption only, as no traffic has been shown; route B works with PCI adapters with Windows 7 drivers). 98 FE reports 5.0 (WKN50F). NDIS 6 drivers on route B are told 6.20; `HOSTCTL ndis6 version 6.0\|6.1` lowers it (`NdisMaxLevel` in `[WINWDM]` of `SYSTEM.INI`). |
| Windows 2000 | The system's own (1.10). A driver adopted with `HOSTCTL wdm120 adopt SERVICE` is told the configured 1.20 or 6.00. | The choice made in Setup (`Ndis51ReportVersion`). Override one service with `HOSTCTL ndis51 version SERVICE 1` or `0` (`WkNdis51ReportVersion` under its `Parameters`). NDIS 6 drivers through the WKN6 loader are told 6.20; `HOSTCTL ndis6 version 6.0\|6.1` lowers it. |
| XP and Server 2003 | The system's own. With WDM 6.00 chosen in Setup, a driver adopted with `HOSTCTL wdm120 adopt SERVICE` is told 6.00. | The system's own for NDIS 5 drivers; nothing per driver. NDIS 6 drivers through the WKN6 loader (2003 and XP) are told 6.20; `HOSTCTL ndis6 version 6.0\|6.1` lowers it. |

Worked line, for reference only, a plain NDIS 5.1 network card on Windows 98 SE (for example a Realtek PCIe card): in v1.3 converted NDIS 5 drivers do not work on 98 SE, and on Me they are adopted but no traffic has been shown ([Known limitations](known-limitations.md)). Tick **NDIS layer (optional)** and choose NDIS 5.1; leave the own KMDF route off so Setup keeps the native WDM choice. Drivers are told WDM 1.00 either way. Routed adoption needs the `wkn51probe.py` companion (steps 1 to 3 on the NDIS page). Adopt the adapter as in [the NDIS page](ndis.md#ndis-51-drivers-on-windows-98-second-edition-and-me). The 98 SE and Me readings are QEMU emulator readings; none is on a real machine. On Windows Me the Intel 4965 with its Windows 7 driver joined a network, took a DHCP lease and answered ping on the kit 10 build of v1.3 (emulated adapter); on 98 SE, adapters with converted drivers do not work yet. See [The maximum reported level](maximum-level.md), [Driver host registry keys](wdmhost-keys.md) and [Choosing the reported NDIS level](ndis.md#choosing-the-reported-ndis-level).

### Machine-wide levels

The WDM level, by system:

| System | How to set the machine-wide WDM level |
| --- | --- |
| NT 3.1 to 4.0 | Setup (the approximate option for 1.20 or 6.00). Later: `HOSTCTL wdm120 on` (1.20), `HOSTCTL wdm120 600` (6.00) or `HOSTCTL wdm120 off`; `HOSTCTL wdm120` alone shows the setting. To lower it, `HOSTCTL maxlevel wdm 1.0`, `1.05`, `1.10` or `1.20`, or `HOSTCTL maxlevel wdm auto` to remove the ceiling. This is the `WdmMaxLevel` value (REG_DWORD, for example `0x110`) under `Services\WDMHOST`; a system-wide `WdmLevel` of `0x105` or `0x110` there tells every driver without its own. |
| Windows 95 | Setup. Later, in the `[WINWDM]` section of `SYSTEM.INI`: `WdmApproximate=1` for 1.20 or `WdmApproximate=2` for 6.00, and `WdmMaxLevel=1.00` (or `1.05`, `1.10`) to lower it. |
| Windows 98 FE, SE and Me | Setup: choose WDM 1.20 or 6.00 on the Reported levels page to add services. Later, set the REG_DWORD `WdmApproximate` under `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit` to 1 (1.20 services) or 2 (6.00 services), or delete it to turn the option off. The system's own level (1.00, or 1.05 on Me) does not change. |
| Windows 2000, XP and Server 2003 | Windows 2000: WDM 1.20 or 6.00 in `DESKTOP\SETUP.EXE`, or `HOSTCTL wdm120 on` (1.20) or `HOSTCTL wdm120 600` (6.00). XP and Server 2003: WDM 6.00 in `DESKTOP\SETUP.EXE`, or `HOSTCTL wdm120 600`. `HOSTCTL wdm120 off` turns the option off. It applies to the drivers you adopt, as below. |

The NDIS level, by system:

| System | How to set the machine-wide NDIS level |
| --- | --- |
| NT 3.1 to 4.0 | Setup (NDIS 5.0, 5.1, or 6.20 with the NDIS 6.20 layer). Later: `HOSTCTL maxlevel ndis 5.0` (or `5.1`, `6.0`, `6.1`, `6.20`), and `HOSTCTL maxlevel ndis auto` to remove the cap. This is the `NdisMaxLevel` value (REG_DWORD, `0x500`, `0x501`, `0x600`, `0x601`, `0x614`) under `Services\WDMHOST`. `HOSTCTL maxlevel` alone shows both ceilings. |
| Windows 95 | Setup. Later, `NdisMaxLevel=5.0` (or `5.1`, `6.0`, `6.1`, `6.20`) in `[WINWDM]` of `SYSTEM.INI`. |
| Windows 98 SE, Me and 2000 | Setup, once WKN51 is selected: 5.0 (native, the default) or 5.1. Setup records it as `Ndis51ReportVersion` (REG_DWORD, 1 for 5.1, 0 for 5.0); run Setup again to change it. |
| XP and Server 2003 | The system's own; there is no machine-wide NDIS 5 setting. |

Windows 7 (NDIS 6) drivers on the NDIS 6.20 layer are told 6.20 on every system. `HOSTCTL ndis6 version 6.0` or `6.1` lowers the level reported, `HOSTCTL ndis6 version auto` restores 6.20, and `HOSTCTL ndis6 status` shows the configured values. It writes `NdisMaxLevel` under `Services\WDMHOST` on NT 3.1 to 4.0, 2000, XP and Server 2003, x86 and x64, and `NdisMaxLevel` in `[WINWDM]` of `SYSTEM.INI` on Windows 95, 98 SE and Me; the level applies when the layer next loads. NDIS 5 drivers are not told 6.20. See [The maximum reported level](maximum-level.md).

KMDF has a machine-wide choice of framework, not a level. Setup's KMDF component installs the rdc-winwdm framework (KMDF 1.9 and 1.11) by default; on NT 4.0 it can install Microsoft's framework files instead. A silent Setup takes `/KMDF=own` or `/KMDF=none`, and on NT 4.0 also `/KMDF=1.9 /ACCEPTMSLICENSE` or `/KMDF=1.11 /KMDFDIR=folder`. To change the route later on NT 4.0, 2000, XP or Server 2003, run `HOSTCTL kmdf route own` or `HOSTCTL kmdf route microsoft`; it applies from the next Windows start, and it is refused if that route's files are not installed (on NT 4.0, Microsoft's route also needs `HOSTCTL wdm120 600` first). On NT 3.1 to 4.0 without Setup's component, put Microsoft's two framework files in `System32\Drivers` and run `HOSTCTL kmdf register 1`; `HOSTCTL kmdf unregister` takes that back. On 98 SE and Me, Setup's KMDF component (unticked; tick it or give `/KMDF=own`) installs the kit's own pair and selects it with `Route` = `own` under `HKLM\System\CurrentControlSet\Control\WkWdf`; `microsoft` or no value selects Microsoft's pair, and the selection applies for the whole boot. See [KMDF registration](wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111) and [the own KMDF route on the Windows 98 family](kmdf-98-own-route.md).

### For one driver

| What | How |
| --- | --- |
| WDM level, NT 3.1 to 4.0 | `HOSTCTL level NAME 1.10` (or `1.0`, `1.05`, `1.20`; `6.00` at the 6.00 option) tells the driver NAME that level from its next start; `HOSTCTL level NAME auto` removes the setting. This writes `WdmLevel` under `Services\WDMHOST\Drivers\NAME`. It only lowers, and `WdmMaxLevel` is a ceiling over it. `HOSTCTL level` alone lists what every driver is told and why. |
| WDM level, Windows 95 | With `WdmApproximate` on, a `WdmLevel` value (`0x100`, `0x105`, `0x110` or `0x120`) in the device's software key lowers one driver. |
| WDM level, Windows 2000, XP and Server 2003 | `HOSTCTL wdm120 adopt SERVICE` adopts the named driver at the configured level; `HOSTCTL wdm120 release SERVICE` takes it back. |
| NDIS 5 level, Windows 98 SE, Me and 2000 | `HOSTCTL ndis51 version NNNN 1` (98 SE and Me; NNNN is the adapter's four-digit Net class instance) or `HOSTCTL ndis51 version SERVICE 1` (2000) reports 5.1 for that adapter; `0` reports 5.0. It wins over Setup's level. `HOSTCTL ndis51 adopt` and `release` take an adapter in and out of the layer; `release` clears the override. In v1.3, adoption on 98 SE is reference only (converted network drivers do not work there; `release` stays available for recovery), and on Me WKN51 adoption works but no traffic has been shown. |
| NDIS 6 driver | `HOSTCTL ndis6 image SERVICE FILE.SYS` names the driver image for a service already registered with the host (NT 3.1 to 4.0; on Windows 95 give the four-digit NNNN instead of SERVICE). `HOSTCTL ndis6 status SERVICE` or `NNNN` reads it back. On Windows Me, `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` and `HOSTCTL ndis6 release NNNN` adopt and release a compatible adapter with a Windows 7 driver. On 98 SE, adoption is reference only (converted network drivers do not work there yet); `release` stays available for recovery. The level itself is machine-wide (`HOSTCTL ndis6 version`). |
| NDIS 5 level, NT 3.1 to 4.0, Windows 95, XP and Server 2003 | None: `NdisMaxLevel` is machine-wide. |
| KMDF | None. The route, and the framework version Setup installed, apply to every KMDF driver on the system. |

See [Installing rdc-winwdm](install.md), [The NDIS layer](ndis.md) and [Driver host registry keys](wdmhost-keys.md) for the adoption steps and every value.
