# The maximum reported level: limiting the WDM and NDIS version WINWDM reports

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The wording is a draft for the maintainers. Setup offers an approximate WDM option on NT; the maximum settings below only lower a level. Each part reports by default the highest version it fully supports, and a setting, the maximum reported level, lets you lower it, for a driver that misbehaves when it is told the newer version. It never raises a version above what WINWDM supports. The design is design record 0006, section 13.

## What is reported by default

| Part | System | Reports by default | Asked through |
|---|---|---|---|
| The driver host, `WDMHOST.SYS` | Windows NT 3.1, 3.50, 3.51 and 4.0 | WDM 1.10 | `IoIsWdmVersionAvailable` |
| `WINWDM.386` | Windows 95 | WDM 1.0, or 1.20 with the option | `IoIsWdmVersionAvailable` |
| The NDIS layer, `WKNDIS.SYS` | the same systems, where it is installed | NDIS 5.0 | the version a network driver registers |

A part reports a version only once it supports it. NDIS 5.1 is not reported by any part of this release, and WDM 1.20 only with the approximate option, on the driver host on NT and on `WINWDM.386` on Windows 95 ("The approximate WDM option" below).

## The setting

There are two values, one for WDM and one for NDIS, and each is its own: a WDM value does not limit NDIS, and the other way round.

| Setting | Meaning | Values |
|---|---|---|
| `WdmMaxLevel` | the highest WDM version a driver is told | `1.0`, `1.10`, `1.20` |
| `NdisMaxLevel` | the highest NDIS version the NDIS layer reports and accepts from a network driver | `5.0`, `5.1` |

- **It can only lower.** A value equal to what is reported changes nothing. A value above what the part supports is ignored: the part goes on reporting what it supports, and its log says that the value was ignored and why.
- **A value that is not one of those** (`1.5`, `4.0`, a number that is not a level, text, a value of the wrong type) is ignored, and the log says so. NDIS 4.0 and 3.0 are not values: the NDIS layer hosts NDIS 5 drivers and nothing is below 5.0.
- **It is read when the system starts** (when the driver host starts on NT, when `WINWDM.386` starts on Windows 95 and 3.x). A change takes effect at the next start of the system.
- **Setup writes none.** There is no value until you make one, and removing it returns the default. On Windows NT `HOSTCTL maxlevel` makes and removes them; on Windows 95 and 3.x they are lines of `SYSTEM.INI` made by hand.

### Windows NT 3.1 to 4.0

The values are in the host's service key, `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST`, as REG_DWORD, made with the registry editor:

| Value | Type | Data |
|---|---|---|
| `WdmMaxLevel` | REG_DWORD | `0x100` for 1.0, `0x110` for 1.10, `0x120` for 1.20 |
| `NdisMaxLevel` | REG_DWORD | `0x500` for 5.0, `0x501` for 5.1 |

Or with `HOSTCTL`: `HOSTCTL maxlevel wdm 1.0`, `HOSTCTL maxlevel ndis 5.0`, `HOSTCTL maxlevel wdm auto` (removes the value), and `HOSTCTL maxlevel` alone to show both; it writes only a level at or below what is reported. `HOSTCTL level` shows the maximum reported WDM level in force and, for each driver, the level it is told and why. The host's log (`HOSTCTL log`) has one line for a value in force and one for a value ignored.

**Setting `WdmMaxLevel` to 0x100 (1.0)** puts every driver the host loads on the paths it has for Windows 98, which may use what only Windows 98 has. rdc-usb-windows' drivers fail at the first stop of a device told 1.0. Use it only to find out whether a driver's fault is on its NT path. The WDM level settings (`WdmMaxLevel` and every `WdmLevel`) are protected as `docs/using/wdmhost-keys.md` describes: a start that did not finish is followed by one that ignores them, which the log and `HOSTCTL level` say. `NdisMaxLevel` is not part of that protection: a refused network driver stops no start. Setting `IgnoreLevels` to 1 in the same key ignores `WdmMaxLevel`, `NdisMaxLevel` and every `WdmLevel`.

The maximum is a ceiling over the per-driver and system-wide `WdmLevel` values of `docs/using/wdmhost-keys.md`: a `WdmLevel` above it is lowered to it, one below it stands.

### Windows 95

The values are lines of the `[WINWDM]` section of `SYSTEM.INI`, read when Windows starts, given as the version:

```
[WINWDM]
WdmMaxLevel=1.0
NdisMaxLevel=5.0
```

The number the registry takes (`0x110`) is accepted as well. `WINWDM.386` must be named in `[386Enh]` (`device=<folder>\WINWDM.386`); Setup does that on Windows 95. The Windows 3.x host and its settings are planned for [release 2](win3x-driver-host.md).

- **WDM:** these systems report 1.0 by default, and with the option `[WINWDM] WdmApproximate=1` (below) 1.20 is reported; `WdmMaxLevel` then lowers it. Without the option nothing is below 1.0, so no value lowers the answer, and `1.10` and `1.20` are above what is reported and are ignored, with a line on the debug port (0E9h).
- **NDIS:** on Windows 95, `WINWDM.386` passes the `SYSTEM.INI` cap to `WKNDIS.SYS` at boot and mirrors it to `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WinWdm`. A registry failure leaves the configured cap in force. A missing setting clears the cap even if an earlier value remains in the registry. An `IgnoreLevels` REG_DWORD of 1 overrides the cap after a verified publication. Make the cap setting in `SYSTEM.INI`.

Other hosted registry reads on Windows 95 can still fail with `STATUS_UNSUCCESSFUL` (0xC0000001) if the registry is locked before the native file worker has started. This can affect a driver's Parameters key. If the loader cannot read the installation folder from `WDMKIT\StaticVxD`, it falls back to `%WINDIR%\WINWDM`. A library in a custom installation folder may then fail to load during early boot.

## What it does to NDIS

The layer reports NDIS 5.0 and, by default, takes the characteristics of a driver that registers 5.1. With `NdisMaxLevel` set to 5.0, a network driver that registers 5.1 is refused with `NDIS_STATUS_BAD_VERSION`, as it is by a layer that implements 5.0 only, and a driver written for that falls back to 5.0. The version the system's own NDIS is told of each adapter (NDIS 3.0 or 4.0, by the translators) is the system's and is not changed.

## What it does not change

The setting limits the WDM and NDIS versions reported and the NDIS version accepted when a miniport registers, and nothing else. What a driver imports is still supplied; `PsGetVersion` still says the system's version; `USBD_GetUSBDIVersion` still says the USB driver interface supplied; a driver built for a version keeps what it was built with.

## The approximate WDM option on NT

The wording is a draft for the maintainers (design record 0040, section 5.2). On Windows NT 3.1 to 4.0 the driver host has one more setting, `WdmApproximate` in its key, made by setup's **Report WDM 1.20 (approximate)** or by `HOSTCTL wdm120 on|off` ([install.md](install.md)). It is the one setting that raises what the host implements, and only to what the host has with its approximations; `WdmMaxLevel` stays a ceiling that only lowers.

The option supplies four names that NT 3.1 to 4.0 do not have, `MmAllocateMappingAddress`, `MmFreeMappingAddress`, `MmMapLockedPagesWithReservedMapping` and `MmUnmapReservedMapping`, as approximations: no address range is reserved, so a mapping is made only when the driver maps, at another address than the one `MmAllocateMappingAddress` gave, and it can fail for want of address space, which a real reservation rules out; only cached mappings are made. Without the option a driver that imports one of them is not loaded. The names the host supplies only in part (design record 0040, section 5) are supplied either way; with the option they count toward WDM 1.20.

| Host start | WDM level the host implements | `WdmMaxLevel` 1.0 or 1.10 | `WdmMaxLevel` 1.20 |
|---|---|---|---|
| without the option (the default) | 1.10 | lowers to it | above what is implemented: ignored, and logged |
| with the option | 1.20 | lowers to it | 1.20: changes nothing |
| with the option, not in force: `IgnoreLevels`, a `LevelsPending` mark found, or the mark not written | 1.10, the four names not supplied | ignored, with every level setting | ignored |

- **The mark.** At every start with the option the host writes `LevelsPending` and makes sure it is on the disk before it tells any driver the level or binds the four names, and takes it away once its drivers are loaded and their devices started. Found at the next start, it means that start did not finish, and the option and the other level settings are ignored once. If the mark cannot be written, the option is not in force for that start.
- **`HOSTCTL maxlevel wdm 1.20`** is written only while the option is on and the host implements 1.20 with it. `HOSTCTL level` and `HOSTCTL maxlevel` show the level implemented for the running start and whether the option is in force, off or ignored.

## The approximate WDM option on Windows 95

The wording is a draft for the maintainers (design record 0042, section 3.6). On Windows 95 `WINWDM.386` has the same setting as the host's, `WdmApproximate`, but as a line of `SYSTEM.INI` beside `WdmMaxLevel`, made by setup's **Report WDM 1.20 (approximate)** ([install.md](install.md)) or by hand. It is the one setting that raises what the backend implements, and only to what it has with its approximations; `WdmMaxLevel` stays a ceiling that only lowers.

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
- **`WdmMaxLevel`:** with the option in force, `1.10` and `1.0` lower the reported level; without it, `1.20` and `1.10` are above what is reported and are ignored.

## The approximate WDM option on Windows 2000

The wording is a draft for the maintainers (design record 0042, sections 4.1 to 4.5). Windows 2000 reports its own WDM level, 1.10, to every driver it loads itself. A driver adopted through the WDM 1.20 loader stubs ([install.md](install.md)) is bound to the names Windows 2000 has, and to the supplement's for the WDM 1.20 names it lacks. With `WdmApproximate` = 1 in the kit's settings, the supplement adds its approximations for the names Windows 2000 lacks altogether, and `IoIsWdmVersionAvailable` answers WDM 1.20 to the adopted drivers, both for a driver that imports it and one that looks it up; drivers that are not adopted keep the system's answer. Without the option an adopted driver that imports a name the supplement supplies only as an approximation is not loaded, its load failing with the name.

- **When it is read.** The setting is read once when the supplement is loaded, with the first adopted driver; every adopted driver loaded while it stays loaded sees that answer. A change takes effect when every adopted driver has been unloaded and one is loaded again, at the latest at the next start.
- **Safe Mode.** In Safe Mode the option is off for every adopted driver, whatever the setting says, so that a start that fails with it can be mended there: turn it off with `HOSTCTL wdm120 off`, or release the driver with `HOSTCTL wdm120 release SERVICE`.
- **What it supplies on Windows 2000:** `CmRegisterCallback` and `CmUnRegisterCallback` (never called back), `KeAreApcsDisabled` (by the IRQL alone), `KeQueryRuntimeThread` (0), `PoRequestShutdownEvent` (an event never set), `MmProtectMdlSystemAddress` (nothing protected), the reserved mappings (made only when the driver maps, and can fail), the `IoWMI` consumer names (no data block found), `WmiTraceMessage` and `WmiTraceMessageVa` (nothing logged), `WmiQueryTraceInformation` (not found), `MmIsVerifierEnabled` (no verifier) and `MmAddVerifierThunks` (not supported).

## The approximate WDM option on Windows 98 and Me

The wording is a draft for the maintainers (design record 0042, sections 4.1 to 4.5). Windows 98, 98 Second Edition and Millennium Edition report their own WDM level, 1.0, 1.0 and 1.05, by default. WINWDM supplies missing WDM routines and the `MmHighestUserAddress` data export, and can supply the missing USB configuration-request routine beside the system's USB library ([install.md](install.md)). The setting is the REG_DWORD `WdmApproximate` = 1 of `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`, made by setup's **Report WDM 1.20 (approximate)** or with the registry editor, read once at every start. `WdmMaxLevel` has no part here: the level is the system's own or, with the option, the supplement's.

- **The level.** With the option and a complete set of detected bindings, including a native or supplemental `MmHighestUserAddress`, the supplement answers `IoIsWdmVersionAvailable` for 1.20 in place of the system's, both for a driver that imports it and one that looks it up; otherwise the system answers. In this release each system keeps its native level with the option enabled. The supplement withholds six bindings on all three systems (`KeReadStateEvent`, `KeRemoveByKeyDeviceQueueIfBusy`, `IoReuseIrp`, `IoCreateNotificationEvent`, `IoCreateSynchronizationEvent`, `ZwDeleteValueKey`) and also withholds `IoReleaseRemoveLockAndWaitEx` on 98 Second Edition and Millennium Edition.
- **The mark.** With the option the supplement first writes the REG_DWORD `LevelsPending` = 1 beside the setting and makes sure it is on the disk before it adds anything of the option's, and takes it away once Windows has started. Found at a start, it means the last start with the option did not finish: the option is ignored for that start, and the mark goes once Windows has started. If a start with the option fails, the next start is made without it; delete `WdmApproximate` with the registry editor then to keep it off.

What the option supplies on these systems, each an approximation that does less than Windows XP does:

- **Executive resources:** `ExAcquireSharedStarveExclusive` and `ExAcquireSharedWaitForExclusive` wait behind a thread waiting for the resource exclusively, so a caller holding what that thread needs can deadlock, and a thread already holding the resource shared is let in again where it should wait; `ExReleaseResourceForThreadLite` releases for the calling thread only; `ExSetResourceOwnerPointer` changes nothing; `ExConvertExclusiveToSharedLite` releases and acquires again, so another thread can take the resource in between.
- **Time:** `ExSystemTimeToLocalTime` and `ExLocalTimeToSystemTime` use the time zone's bias read at the start, `ActiveTimeBias`; the system time is taken as UTC, and the bias stays as it was at the start after a change of time zone or of daylight saving time.
- **Stacks:** `IoGetStackLimits` and `IoGetInitialStack` give the 4 KB page the caller's stack is on, which is less than the stack: a driver that checks its remaining stack is told less than it has.
- **Threads:** `KeAreApcsDisabled` answers by the IRQL alone; `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` (98 first edition) do nothing, so a driver that holds an executive resource inside the region can be re-entered by an APC on its thread and deadlock; `KeQueryPriorityThread` answers 8 for every thread; `KeQueryRuntimeThread` answers 0.
- **Interrupt lock:** `KeAcquireInterruptSpinLock` masks every interrupt instead of raising to the device's level, and gives back a token for `KeReleaseInterruptSpinLock` rather than the old IRQL alone.
- **Memory descriptor lists:** `MmAdvanceMdl` refuses an MDL mapped to a system address, and keeps the pages it passes locked until the next start; `MmProtectMdlSystemAddress` protects nothing; the reserved mappings (`MmAllocateMappingAddress` and its three partners) are made only when the driver maps, at another address, and can fail.
- **Constant answers:** `IoFreeErrorLogEntry` frees nothing (a little pool lost per call); `IoSetStartIoAttributes` is ignored; `IoRequestDeviceEject` (98 first edition) ejects nothing; `PoRegisterSystemState`, `PoUnregisterSystemState` (98 first edition) and `PoSetSystemState` do not tell the power policy; `PoRequestShutdownEvent` gives an event that is never set; `KeRegisterBugCheckCallback` and `CmRegisterCallback` take the routine and never call it; `ZwFlushKey` answers success; `ZwOpenSymbolicLinkObject` finds no link; `ZwSetInformationFile` is not supported; `ObGetObjectSecurity` gives no descriptor; the `IoWMI` names find no data block.
