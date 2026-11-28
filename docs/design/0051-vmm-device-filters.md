# Windows 95 hosted WDM device filters

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed through commit `90980646` under the maintainers' blanket
decision (maintainers: "Existing and future"; maintainers:
"Yes, covers rdc-winwdm (Recommended)"; `docs/roadmap.md`, question 11).

## Binding and order

This extends [record 0004, section 3.9](0004-vmm-stage-2.md#39-the-plug-and-play-manager-on-configmg)
for reading 3.3-R. CONFIGMG still assigns the devnode to WINWDM through
its Windows 95 `DevLoader` binding. The device package's INF supplies
`NTMPDriver` and may supply `LowerFilters` and `UpperFilters` in its
hardware AddReg section or class installation. FTDI's `FTDIBUS.INF`
(version 1.00.2162, SHA-256
88A6C456E0727D375C5C524DB40FD39D8BC6E08EF2A22773219562A40D852974, from FTDI's
Windows 98SE/Me driver package, file `w98se-me/FTDIBUS.INF`, the copy
the tester holds, from FTDI's driver downloads; its URL is not known to this
record, which is a gap for the maintainers to decide) puts `ftserial.sys` in `NTMPDriver` and `ftsenum.sys` in the
hardware key's `UpperFilters`, written by the AddReg type 0x00010000, which
is `REG_MULTI_SZ`. The Windows 95 DDK's `INC32/CONFIGMG.H` (Microsoft Windows
95 DDK as the tester holds it, SHA-256
842F909F1ADAA0CC7EC7532481D580CDFBE071A4D9857A37ABEA2C9701A3ABC4; its build number
and URL are not known to this record, the same gap) was read for the service signatures. Neither file is tracked (`AGENTS.md`,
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

What the guests show, and what they do not. Two Windows 95 retail guest jobs
failed where OSR2 jobs did not, each a single emulator reading whose run log
is not tracked here: job rel1r-3.3r-rtm-uhci-ftdi-r5, debug log line 9, said
the USB controller's devnode "cannot open its setup class", a message of an
earlier build whose class lookup failed for several reasons, among them the
software key's lookup; job rel1r-3.5r-rtm-veto-r2, debug log lines 15 to 19,
said "reading Mode failed c0000010" and "AddDevice c0000010" from the test
driver, which reads its Mode value from its driver key. Neither line says
which call failed, on which build, or that `CM_Get_DevNode_Key` with
`CM_REGISTRY_SOFTWARE` was it; that is a hypothesis, as is the claim that
CONFIGMG still resolves the key for `CM_Read_Registry_Value`, which
`WkPnpNewDevnode` uses for `NTMPDriver`. The host test only models the
hypothesis. The later retail reading below identifies the failing calls.
Reading the resulting `RegistryPath` and class lookup still requires a guest
using the fallback. On the Windows 95 tree only (the one that holds filter lists),
when the service fails, the software key, for the class lookup, the
`RegistryPath` and `IoOpenDeviceRegistryKey` with `PLUGPLAY_REGKEY_DRIVER`,
is `System\CurrentControlSet\Services\Class\` and the devnode's `Driver`
value, which must be `<class>\<instance>`: one separator and neither part
empty. Without such a value there is no software key.

The retail 3.5-R enumdump-r2 emulator reading showed both staged Driver
values under the exact PCI instance IDs reported by CONFIGMG, and both
existing USB software keys. The devloader had already read NTMPDriver and
registered both nodes. At Init_Complete CONFIGMG returned
CR_NO_REGISTRY_HANDLE for the software key and CR_NO_SUCH_VALUE for Driver.
The dump establishes the registry paths and the failed lookups. The cause
inside CONFIGMG is unknown.

For that pair of return codes, read the same Driver value directly from
the instance key, with the existing VMM registry services. The Windows 95
DDK describes the instance ID as the registry path relative to Enum
([Interaction of Plug and Play Components](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S247D.HTM)).
Use the exact ID supplied by CONFIGMG, read only an existing key and a
complete REG_SZ, and apply the same Driver path validation. No setup key
or binding is created by this lookup. Use the same lookup for
`IoGetDeviceProperty(DevicePropertyDriverKeyName)` when its CONFIGMG
Driver read fails with the same pair of errors. The NDIS address write
still depends on CONFIGMG finding the installed child's Driver value;
the observed errors were on PCI nodes, and the write itself uses CONFIGMG.
The lifecycle test checks the exact instance and software paths, the
driver-key property, both error guards, and failed opens and malformed
or oversized data. The production fallback still needs a retail guest
reading.

Reuse the VMM image cache, import resolver, and first devnode software
`RegistryPath` for every hosted image. Existing ownership rules, the
Windows 3.x tree, image lifetime, and resource and power IRP routing
continue as in record 0004. Stopping and restarting reuse the attached stack.

## Failure and verification

Missing filter values mean an empty list. The deferred Windows 95 boot
start described in [record 0004](0004-vmm-stage-2.md#windows-95-boot-starts-deferred-for-the-software-key)
ends the attempt if its software-key retry fails. On the ordinary path, a devnode whose software key
cannot be found, or whose class key cannot be opened for want of it, has no
class key and so no class filters; it still starts, and so does one whose
class key fails to open for any other reason. Reject malformed data and a
list of 32 or more names before any `AddDevice` that list names; a later list
is read after the earlier ones' drivers have attached. At most 31 distinct filters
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
