# Windows 95 hosted WDM device filters

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed. It is agreed once an independent review agrees it under the
maintainers' blanket decision (maintainers: "Existing and future"; maintainers:
"Yes, covers rdc-winwdm (Recommended)"; `docs/roadmap.md`, question 11).

## Binding and order

This extends [record 0004, section 3.9](0004-vmm-stage-2.md#39-the-plug-and-play-manager-on-configmg)
for reading 3.3-R. CONFIGMG still assigns the devnode to WINWDM through
its Windows 95 `DevLoader` binding. The device package's INF supplies
`NTMPDriver` and may supply `LowerFilters` and `UpperFilters` in its
hardware AddReg section or class installation. FTDI's `FTDIBUS.INF`
(version 1.00.2162, SHA-256
88A6C456E0727D375C5C524DB40FD39D8BC6E08EF2A22773219562A40D852974, from FTDI's
Windows 98SE/Me driver package, file `w98se-me/FTDIBUS.INF`, obtained from
FTDI's driver downloads; no URL was recorded when it was fetched) puts `ftserial.sys` in `NTMPDriver` and `ftsenum.sys` in the
hardware key's `UpperFilters`, written by the AddReg type 0x00010000, which
is `REG_MULTI_SZ`. The Windows 95 DDK's `INC32/CONFIGMG.H` (Microsoft Windows
95 DDK as the tester holds it, SHA-256
842F909F1ADAA0CC7EC7532481D580CDFBE071A4D9857A37ABEA2C9701A3ABC4; no build
number or URL was recorded) was read for the service signatures. Neither file is tracked (`AGENTS.md`,
third-party material).

Use the Windows 95 DDK's `CONFIGMG.H`, `CM_Read_Registry_Value` with
`CM_REGISTRY_HARDWARE` for the device key and `CM_Get_DevNode_Key` with
`CM_REGISTRY_SOFTWARE` to find the class key. The latter returns the
device's software key under `HKLM\System\CurrentControlSet\Services\Class`.
Its parent is the setup class key. Read the class values through the
existing VMM registry services. A list is NUL-separated ANSI image names.
An INF writes it as `REG_MULTI_SZ`; `REG_SZ` (one name) and `REG_BINARY` (the
same bytes) are also read. `CM_Read_Registry_Value` reads the type it is
given, so the device value is asked for as `REG_MULTI_SZ`, then `REG_SZ`, then
`REG_BINARY`, and the class value reports its own type. A list ends in a NUL;
an empty value, or one of NULs only, is an empty list; an unterminated last
name is malformed. Use the order of Programming the Microsoft Windows Driver
Model, second edition, chapter 2, "How the System Finds and Loads Drivers":
device lower, class lower, `NTMPDriver`, device upper, class upper. Preserve
list order and pass the same PDO to each `AddDevice`. A name listed twice, in
any letter case, or equal to the function driver is attached once, as the NT
host does.

On Windows 95 retail, `CM_Get_DevNode_Key` with `CM_REGISTRY_SOFTWARE` failed
for a root-enumerated hosted devnode, where OSR2's did not. Each is a single
emulator reading, and the run logs are not tracked: in guest job
rel1r-3.3r-rtm-uhci-ftdi-r5, debug log line 9, the USB controller's devnode
"cannot open its setup class" (the message of the first version of the class
lookup, which treated the failure as fatal; OSR2's job r5 got past it); in
guest job rel1r-3.5r-rtm-veto-r2, debug log lines 15 to 19, "reading Mode
failed c0000010" and "AddDevice c0000010", the status `IoOpenDeviceRegistryKey`
returned when the service failed (the OSR2 job rel1r-3.5r-osr2-suspend started
both stacks, debug log lines 42 to 57). That CONFIGMG still resolves the same key for `CM_Read_Registry_Value`, which
`WkPnpNewDevnode` uses for `NTMPDriver`, is an assumption the reading is to
confirm; the fallback is no more than that. On the Windows 95 tree only
(the one that holds filter lists), when the service fails, the software key,
for the class lookup, the `RegistryPath` and `IoOpenDeviceRegistryKey` with
`PLUGPLAY_REGKEY_DRIVER`, is `System\CurrentControlSet\Services\Class\` and
the devnode's `Driver` value, which must be `<class>\<instance>`: one
separator and neither part empty. Without such a value there is no software
key. Reading 3.3-R is to read the `RegistryPath` and the class lookup on both
editions.

Reuse the VMM image cache, import resolver, and first devnode software
`RegistryPath` for every hosted image. Existing ownership rules, the
Windows 3.x tree, image lifetime, and resource and power IRP routing
continue as in record 0004. Stopping and restarting reuse the attached stack.

## Failure and verification

Missing filter values mean an empty list. A devnode whose software key
cannot be found, or whose class key cannot be opened for want of it, has no
class key and so no class filters; it still starts, and so does one whose
class key fails to open for any other reason. Reject malformed data and a
list of 32 or more names before any `AddDevice`. At most 31 distinct filters
in all, from the four lists, are attached beside the function driver; one
more fails the assembly after the earlier ones were attached, and they are
removed as below. Fail
assembly if a listed image fails to load or initialize, lacks `AddDevice`,
or fails `AddDevice`. Do not issue START_DEVICE on a partial stack. Remove
objects already attached above the PDO through the existing PnP path.
Start or restart only while the PDO remains usable, whether the stack is
assembled now or was before. A bus driver may delete its child PDO on
REMOVE_DEVICE. A failed START_DEVICE on a filtered stack sends STOP_DEVICE to
the top of the stack. That is this design's choice, not a documented NTKERN
behaviour: the article
[Understanding when Remove IRPs are Issued](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/understanding-when-remove-irps-are-issued)
is about remove IRPs. Drivers below the failing one then receive STOP without
START. NTKERN's response to a failed start, to malformed data and to a failed
filter attachment has no guest reading here; reading 3.3-R is to settle it.

Use the VMM PnP lifecycle host test to cover list order, each value type,
absent, empty and invalid values, a class key with one value absent, a devnode
with no class key, a filter with no AddDevice or whose DriverEntry fails,
partial attachment cleanup, repeated names, a list of 32 names, 31 distinct filters in all and one more,
restart, a
failure to open the class key, a software key taken from the Driver value (and
its refusal for other forms and on the 3.x tree), and a PDO deleted while
stopped: the filters still attached are sent REMOVE_DEVICE when the node is
removed. Build
and check imports for the Windows 95 VMM image. The 3.3-R guests must
show FTDI's two images and their ordered AddDevice calls, successful
START_DEVICE, and a vendor control request reaching the USB device model.
