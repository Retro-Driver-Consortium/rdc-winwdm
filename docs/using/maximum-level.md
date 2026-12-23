# Highest WDM level

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

On a first interactive installation without switches, Explorer Setup on Windows 95 and NT 4.0 selects the fully supported WDM level: 1.00 on Windows 95 and 1.10 on NT 4.0, with the approximate 1.20 and 6.00 choices offered but not chosen. A silent Setup without switches selects the same levels. The Program Manager wizard on NT 3.1 to 4.0 selects 1.10, with the approximate box unticked. For the other systems see [The first window's defaults](install.md#the-first-windows-defaults). Choose another offered level in Setup or set a ceiling manually. See [Installing RDC WinWDM](install.md) and design record 0006, section 13.

## What is reported by default

| Part | System | Reports by default | Asked through |
|---|---|---|---|
| The driver host, `WDMHOST.SYS` | Windows NT 3.1, 3.50, 3.51 and 4.0 | WDM 1.10 | `IoIsWdmVersionAvailable` |
| `WINWDM.386` | Windows 95 | WDM 1.0, or 1.20 with the option | `IoIsWdmVersionAvailable` |

WDM 1.20 requires the approximate option on the NT driver host and on Windows 95. Windows 95 also requires the opt-in for the 1.05 and 1.10 ceilings. On Windows 98, Me and 2000, Setup writes no ceiling for the native defaults.

## The setting

Use `WdmMaxLevel` to set a ceiling on the WDM level a driver is told.

| Setting | Meaning | Values |
|---|---|---|
| `WdmMaxLevel` | the highest WDM version a driver is told | `1.0`, `1.05`, `1.10`, `1.20`; `6.00` on Windows 95 only |

Setup offers WDM 6.00 on the systems listed in [Installing RDC WinWDM](install.md). On Windows 98 and Me it adds services while keeping the system's reported WDM level. On NT it sets `WdmApproximate` to 2. The NT host accepts ceiling values up to WDM 1.20.

- **It can only lower.** A value equal to what is reported changes nothing. A value above what the part supports is ignored: the part goes on reporting what it supports, and its log says that the value was ignored and why.
- **A value that is not one of those** (`1.5`, `4.0`, a number that is not a level, text, a value of the wrong type) is ignored, and the log says so.
- **It is read when the system starts** (when the driver host starts on NT, when `WINWDM.386` starts on Windows 95 and 3.x). A change takes effect at the next start of the system.
- **Setup saves the choice.** Removing the value returns to the backend default. On NT use `HOSTCTL maxlevel wdm` or the registry editor to change the ceiling later. On Windows 95 edit `SYSTEM.INI`. Setup keeps an existing manual `WdmMaxLevel` there and reports it in its details. On NT 4.0, `nt3-4\nt4\SETUP.EXE` keeps the reporting settings of a WDMHOST service registered by another installation and refuses requests to switch that host to WDM 6.00. Setup notes the retained settings in its details when you choose a different level or the approximate option.

On Windows 2000, XP and Server 2003, `HOSTCTL maxlevel wdm` accepts only `auto`. Use `HOSTCTL wdm120` to configure adopted drivers on those systems.

### Windows NT 3.1 to 4.0

The values are in the host's service key, `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST`, as REG_DWORD, made with the registry editor:

| Value | Type | Data |
|---|---|---|
| `WdmMaxLevel` | REG_DWORD | `0x100` for 1.0, `0x105` for 1.05, `0x110` for 1.10, `0x120` for 1.20 |

Or with `HOSTCTL`: `HOSTCTL maxlevel wdm 1.0`, `HOSTCTL maxlevel wdm auto` (removes the value), and `HOSTCTL maxlevel` alone to show the ceiling; it writes only a level at or below what is reported. `HOSTCTL level` shows the maximum reported WDM level in force and, for each driver, the level it is told and why. The host's log (`HOSTCTL log`) has one line for a value in force and one for a value ignored.

**Setting `WdmMaxLevel` to 0x100 (1.0)** puts every driver the host loads on the paths it has for Windows 98, which may use what only Windows 98 has. rdc-usb-windows' drivers fail at the first stop of a device told 1.0. Use it only to find out whether a driver's fault is on its NT path. The WDM level settings (`WdmMaxLevel` and every `WdmLevel`) are protected as `docs/using/wdmhost-keys.md` describes: a start that did not finish is followed by one that ignores them, which the log and `HOSTCTL level` say. Setting `IgnoreLevels` to 1 in the same key ignores `WdmMaxLevel` and every `WdmLevel`.

The maximum is a ceiling over the per-driver and system-wide `WdmLevel` values of `docs/using/wdmhost-keys.md`: a `WdmLevel` above it is lowered to it, one below it stands.

### Windows 95

The value is a line of the `[WINWDM]` section of `SYSTEM.INI`, read when Windows starts, given as the version:

```
[WINWDM]
WdmMaxLevel=1.00
```

The number the registry takes (`0x110`) is accepted as well. `WINWDM.386` must be named in `[386Enh]` (`device=<folder>\WINWDM.386`); Setup does that on Windows 95. The Windows 3.x host and its settings are planned for [release 3](win3x-driver-host.md).

- **WDM:** these systems report 1.0 by default, and with the option `[WINWDM] WdmApproximate=1` (below) 1.20 is reported; `WdmMaxLevel` then lowers it. Without the option nothing is below 1.0, so no value lowers the answer, and `1.05`, `1.10` and `1.20` are above what is reported and are ignored, with a line on the debug port (0E9h).
- **One driver lower than the rest (Windows 95):** with `WdmApproximate` in force, a driver hosted on a device can be told a lower WDM level than the others by the REG_DWORD `WdmLevel` (or a four-byte REG_BINARY, the form a Windows 95 INF writes) in that device's software key (`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\<class>\<instance>`, the key that names its `NTMPDriver`): 0x100, 0x105, 0x110 or 0x120, and only below the level reported. It is read when the driver is loaded, applies to the device's own driver and not to its filters, and only lowers; any other value is ignored, which `WINWDM.386`'s log says. With WDM 6.00 selected, `rdcuxhci.sys` of RDC USB needs `WdmLevel` = 0x100 on its controller's and root hub's devices until a release of that driver no longer requires it.

Other hosted registry reads on Windows 95 can still fail with `STATUS_UNSUCCESSFUL` (0xC0000001) if the registry is locked before the native file worker has started. This can affect a driver's Parameters key. If the loader cannot read the installation folder from `WDMKIT\StaticVxD`, it falls back to `%WINDIR%\WINWDM`. A library in a custom installation folder may then fail to load during early boot.

## Which version queries the ceiling affects

The ceiling leaves the available imports and the answers from `PsGetVersion` and `USBD_GetUSBDIVersion` as supplied by the host. On Windows 98 and Me the supplement's separate approximate WDM option controls the version helpers as described below.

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

Most drivers need no setting. Use Setup's WDM options to add services, or set a ceiling to lower the reported level. The change takes effect at the next system start, or on XP and Server 2003 when the adopted driver next loads. Run `HOSTCTL.EXE` from `tools\` or the appropriate Windows level folder in the unpacked kit, or from the installed folder. On NT, run it as an administrator.

### What a driver is told, by system

This table says where a level can be set for one driver and where it cannot. The pages named at the end give the values.

| System | WDM level a driver is told |
|---|---|
| NT 3.1 to 4.0 | 1.10 by default; 1.20 or 6.00 with the approximate option (`WdmApproximate`). A per-driver `WdmLevel`, a system-wide `WdmLevel`, and the `WdmMaxLevel` ceiling over both can lower it; `IgnoreLevels` = 1 ignores all of them. |
| Windows 95 | 1.0; 1.20 or 6.00 with the approximate option. With `WdmApproximate`, a per-driver `WdmLevel` in the device's software key can lower one driver; `WdmMaxLevel` lowers all. |
| Windows 98 FE, SE and Me | Always the system's own (1.00 on 98, 1.05 on Me). The Setup options add services only. Own KMDF on 98 FE, SE and Me raises Setup's WDM choice to 6.00 (services only). |
| Windows 2000 | The system's own (1.10). A driver adopted with `HOSTCTL wdm120 adopt SERVICE` is told the configured 1.20 or 6.00. |
| XP and Server 2003 | The system's own. With WDM 6.00 chosen in Setup, a driver adopted with `HOSTCTL wdm120 adopt SERVICE` is told 6.00. |

### Machine-wide levels

The WDM level, by system:

| System | How to set the machine-wide WDM level |
| --- | --- |
| NT 3.1 to 4.0 | Setup (the approximate option for 1.20 or 6.00). Later: `HOSTCTL wdm120 on` (1.20), `HOSTCTL wdm120 600` (6.00) or `HOSTCTL wdm120 off`; `HOSTCTL wdm120` alone shows the setting. To lower it, `HOSTCTL maxlevel wdm 1.0`, `1.05`, `1.10` or `1.20`, or `HOSTCTL maxlevel wdm auto` to remove the ceiling. This is the `WdmMaxLevel` value (REG_DWORD, for example `0x110`) under `Services\WDMHOST`; a system-wide `WdmLevel` of `0x105` or `0x110` there tells every driver without its own. |
| Windows 95 | Setup. Later, in the `[WINWDM]` section of `SYSTEM.INI`: `WdmApproximate=1` for 1.20 or `WdmApproximate=2` for 6.00, and `WdmMaxLevel=1.00` (or `1.05`, `1.10`) to lower it. |
| Windows 98 FE, SE and Me | Setup: choose WDM 1.20 or 6.00 on the Reported levels page to add services. Later, set the REG_DWORD `WdmApproximate` under `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit` to 1 (1.20 services) or 2 (6.00 services), or delete it to turn the option off. The system's own level (1.00, or 1.05 on Me) does not change. |
| Windows 2000, XP and Server 2003 | Windows 2000: WDM 1.20 or 6.00 in `nt-x86\SETUP.EXE`, or `HOSTCTL wdm120 on` (1.20) or `HOSTCTL wdm120 600` (6.00). XP and Server 2003: WDM 6.00 in `nt-x86\SETUP.EXE` or `nt-x64\SETUP.EXE` for the matching architecture, or `HOSTCTL wdm120 600`. `HOSTCTL wdm120 off` turns the option off. It applies to the drivers you adopt, as below. |

KMDF has a machine-wide choice of framework, not a level. Setup's KMDF component, unticked on a new installation, installs the rdc-winwdm framework (KMDF 1.9 and 1.11), on NT 3.1 to 3.51 through the Program Manager wizard; on NT 4.0 it can install Microsoft's framework files instead. A silent Setup installs the framework only with `/KMDF=own`, and on NT 4.0 also `/KMDF=1.9 /ACCEPTMSLICENSE` or `/KMDF=1.11 /KMDFDIR=folder` for Microsoft's. To change the route later on NT 3.1 to 4.0, 2000, XP or Server 2003, run `HOSTCTL kmdf route own` or `HOSTCTL kmdf route microsoft`; it applies from the next Windows start, and it is refused if that route's files are not installed (on NT 4.0, Microsoft's route also needs `HOSTCTL wdm120 600` first). On NT 3.1 to 4.0 without Setup's component, put Microsoft's two framework files in `System32\Drivers` and run `HOSTCTL kmdf register 1`; `HOSTCTL kmdf unregister` takes that back. On 98 FE, 98 SE and Me (versions 4.10.1998, 4.10.2222 and 4.90.3000), Setup's KMDF component (tick it or give `/KMDF=own`) installs the kit's own pair and selects it with `Route` = `own` under `HKLM\System\CurrentControlSet\Control\WkWdf`; with `microsoft` or no value KMDF is off, as Microsoft's files are not used on Windows 95, 98 and Me, and the selection applies for the whole boot. On Windows 95, Setup's KMDF component (tick it or give `/KMDF=own`) installs the kit's own pair under `KMDF\<build>` in the kit folder and selects it with `Route` = `own` under `HKLM\System\CurrentControlSet\Control\WkWdf`, without changing the WDM level. `WINWDM.386` reads the route once when Windows starts, so a change applies from the next start, and its log names the route and build it took. On Windows 95, 98 and Me, Setup changes an earlier kit's choice of Microsoft's files to the kit's own pair, also in a silent run. `HOSTCTL kmdf route` is for NT 3.1 to 4.0, 2000, XP and Server 2003: on Windows 95, 98 and Me it changes nothing and ends with exit code 1. See [KMDF registration](wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111) and [the own KMDF route on the Windows 98 family](kmdf-98-own-route.md).

### For one driver

| What | How |
| --- | --- |
| WDM level, NT 3.1 to 4.0 | `HOSTCTL level NAME 1.10` (or `1.0`, `1.05`, `1.20`; `6.00` at the 6.00 option) tells the driver NAME that level from its next start; `HOSTCTL level NAME auto` removes the setting. This writes `WdmLevel` under `Services\WDMHOST\Drivers\NAME`. It only lowers, and `WdmMaxLevel` is a ceiling over it. `HOSTCTL level` alone lists what every driver is told and why. |
| WDM level, Windows 95 | With `WdmApproximate` on, a `WdmLevel` value (`0x100`, `0x105`, `0x110` or `0x120`) in the device's software key lowers one driver. |
| WDM level, Windows 2000, XP and Server 2003 | `HOSTCTL wdm120 adopt SERVICE` adopts the named driver at the configured level; `HOSTCTL wdm120 release SERVICE` takes it back. |
| KMDF | None. The route, and the framework version Setup installed, apply to every KMDF driver on the system. |

On Windows 2000, XP and Server 2003 (including the x64 editions of XP
and Server 2003), the Drivers tab in Info also offers Adopt and Release.
[Follow the Info steps](install.md#checking-which-drivers-use-rdc-winwdm).

See [Installing rdc-winwdm](install.md), [KMDF support](kmdf.md) and [Driver host registry keys](wdmhost-keys.md) for the adoption steps and every value.
