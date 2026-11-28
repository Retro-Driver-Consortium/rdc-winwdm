# Windows 95 hosted WDM device filters

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' blanket decision, an independent design review agreeing.

## Binding and order

This extends [record 0004, section 3.9](0004-vmm-stage-2.md#39-the-plug-and-play-manager-on-configmg)
for reading 3.3-R. CONFIGMG still assigns the devnode to WINWDM through
its Windows 95 `DevLoader` binding. The device package's INF supplies
`NTMPDriver` and may supply `LowerFilters` and `UpperFilters` in its
hardware AddReg section or class installation. FTDI's `FTDIBUS.INF`
(version 1.00.2162) puts `ftserial.sys` in `NTMPDriver` and
`ftsenum.sys` in the hardware key's `UpperFilters`.

Use the Windows 95 DDK's `CONFIGMG.H`, `CM_Read_Registry_Value` with
`CM_REGISTRY_HARDWARE` for the device key and `CM_Get_DevNode_Key` with
`CM_REGISTRY_SOFTWARE` to find the class key. The latter returns the
device's software key under `HKLM\System\CurrentControlSet\Services\Class`.
Its parent is the setup class key. Read the class values through the
existing VMM registry services. The lists are `REG_BINARY` containing
NUL-terminated ANSI image names and an additional NUL, as described in
Programming the Microsoft Windows Driver Model, second edition,
chapter 2, "How the System Finds and Loads Drivers." Use its documented
order: device lower, class lower, `NTMPDriver`, device upper, class upper.
Preserve list order and pass the same PDO to each `AddDevice`.

Reuse the VMM image cache, import resolver, and first devnode software
`RegistryPath` for every hosted image. Existing ownership rules, the
Windows 3.x tree, image lifetime, and resource and power IRP routing
continue as in record 0004. Stopping and restarting reuse the attached stack.

## Failure and verification

Missing filter values mean an empty list. Reject malformed data and fail
assembly if a listed image fails to load or initialize, lacks `AddDevice`,
or fails `AddDevice`. Do not issue START_DEVICE on a partial stack. Remove
objects already attached above the PDO through the existing PnP path.
Retry assembly only while the PDO remains usable. A bus driver may delete
its child PDO on REMOVE_DEVICE. A failed START_DEVICE on a
filtered stack sends STOP_DEVICE, as Microsoft documents for Windows 98/Me
in [Understanding when Remove IRPs are Issued](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/understanding-when-remove-irps-are-issued).
The exact NTKERN response to malformed data or a failed filter attachment
has no guest reading here.

Use the VMM PnP lifecycle host test to cover list order, absent and invalid
values, a failing filter, partial attachment cleanup, and restart. Build
and check imports for the Windows 95 VMM image. The 3.3-R guests must
show FTDI's two images and their ordered AddDevice calls, successful
START_DEVICE, and a vendor control request reaching the USB device model.
