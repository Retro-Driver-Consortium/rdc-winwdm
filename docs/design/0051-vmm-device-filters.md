# Windows 95 hosted WDM device filters

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed. It is agreed once an independent review agrees it under the
maintainers' blanket decision (maintainers: "Existing and future"; maintainers:
"Yes, covers rdc-winwdm (Recommended)"; `docs/roadmap.md`, question 11). A
review of the first version found its value type wrong (below); this version
is not yet reviewed.

## Binding and order

This extends [record 0004, section 3.9](0004-vmm-stage-2.md#39-the-plug-and-play-manager-on-configmg)
for reading 3.3-R. CONFIGMG still assigns the devnode to WINWDM through
its Windows 95 `DevLoader` binding. The device package's INF supplies
`NTMPDriver` and may supply `LowerFilters` and `UpperFilters` in its
hardware AddReg section or class installation. FTDI's `FTDIBUS.INF`
(version 1.00.2162, SHA-256
88A6C456E0727D375C5C524DB40FD39D8BC6E08EF2A22773219562A40D852974, from FTDI's
Windows 98SE/Me package) puts `ftserial.sys` in `NTMPDriver` and `ftsenum.sys`
in the hardware key's `UpperFilters`, written by the AddReg type 0x00010000,
which is `REG_MULTI_SZ`. The Windows 95 DDK's `CONFIGMG.H` was read for the
signatures only; its build and hash are not recorded here and it is not
tracked (`AGENTS.md`, third-party material).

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

Windows 95 retail's CONFIGMG gives a root-enumerated devnode no software
key (OSR2's does). Where `CM_Get_DevNode_Key` fails for it, the software key,
for the class lookup, the `RegistryPath` and `IoOpenDeviceRegistryKey` with
`PLUGPLAY_REGKEY_DRIVER`, is `System\CurrentControlSet\Services\Class\` and
the devnode's `Driver` value, as Windows 98's NTKERN reads it; without a
usable `Driver` value there is none.

Reuse the VMM image cache, import resolver, and first devnode software
`RegistryPath` for every hosted image. Existing ownership rules, the
Windows 3.x tree, image lifetime, and resource and power IRP routing
continue as in record 0004. Stopping and restarting reuse the attached stack.

## Failure and verification

Missing filter values mean an empty list. A devnode whose software key
cannot be found, or whose class key cannot be opened for want of it, has no
class key and so no class filters; it still starts (Windows 95 retail does
this for its controllers). Reject malformed data and fail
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
partial attachment cleanup, repeated names, restart, and a PDO deleted
while stopped. Build
and check imports for the Windows 95 VMM image. The 3.3-R guests must
show FTDI's two images and their ordered AddDevice calls, successful
START_DEVICE, and a vendor control request reaching the USB device model.
