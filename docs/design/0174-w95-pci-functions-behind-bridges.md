# 0174 - Windows 95: hosted drivers of PCI functions behind a bridge

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision, an independent review agreeing. Adds to record 0004 (the VMM backend's second stage, its PDO of an owned devnode), for v1.5.

## What it is

Under the Windows 95 host, a hosted WDM driver of a PCI function that sits behind a PCI-to-PCI bridge gets no configuration space: `IRP_MN_READ_CONFIG` and `IRP_MN_WRITE_CONFIG` fail, `BUS_INTERFACE_STANDARD`'s `GetBusData` returns 0, and the start does not turn on memory decoding and bus mastering. rdc-usb-windows' USB4 connection manager `rdcucm.sys` goes inert for it, and `rdcuxhci.sys` refuses the USB 3 controller of the same router (issue 0032). This record finds the cause and proposes the change.

## What it rests on

- Record 0004, section 3 ("The PDO"): the PDO answers configuration requests with mechanism 1 at the bus, device and function read from the instance part of Windows 95's PCI device id, `BUS_00&DEV_05&FUNC_00`. `src/kernel/vxd_pci.c` is that access (record 0004, section 3.3).
- `src/kernel/vxd_pnpid.c`, `WkPnpParsePciInstance`: the only source of `PciKnown`, set once when a devnode is first registered (`src/kernel/vxd_pnp.c`, the `Register_Device_Driver` path).
- rdc-usb-windows' trace and registry export of its emulator run `ndis3net2-fin-w95` (Windows 95 OSR2, QEMU with the usb4-emu Alpine Ridge model behind the `pci-bridge` at 00:08.0) and its earlier run r79 (`read-w95r79/start3-debugcon.log`), as rdc-usb-windows issue 0099 cites them.
- rdc-usb-windows `src/wdm/cm/cm_ports.h`, `CmPortsIdPath`: the second instance form Windows 98 SE gives a function behind a bridge, read there on the same emulated tree.
- The PCI-to-PCI Bridge Architecture Specification, type 1 header: Header Type at 0Eh and Primary, Secondary and Subordinate Bus Numbers at 18h through 1Ah.

## The cause

Windows 95's PCI enumerator names a function on a root bus by location, `BUS_00&DEV_05&FUNC_00`, but a function behind a bridge by its path. The registry of the OSR2 guest above holds:

| Instance key | Function |
|---|---|
| `PCI\VEN_1B36&DEV_000C\BUS_00&DEV_08&FUNC_00` | the root bridge, 00:08.0 |
| `PCI\VEN_8086&DEV_15C0\004000` | the router's upstream port, 01:00.0 |
| `PCI\VEN_8086&DEV_15C0\00004000`, `08004000`, `10004000` | its downstream ports, 02:00.0, 02:01.0, 02:02.0 |
| `PCI\VEN_8086&DEV_15BF\0000004000` | the NHI, 03:00.0 |
| `PCI\VEN_8086&DEV_15C1\0010004000` | the USB 3 controller, behind 02:02.0 |

The path is two hexadecimal digits per element, leaf first: the function's own device and function byte (device in bits 7:3, function in 2:0), then each bridge's above it up to the bridge on the root bus, then the root bus number. `0000004000` reads 00 (the NHI, device 0 function 0), 00 (02:00.0), 00 (01:00.0), 40 (00:08.0), 00 (root bus 0). This is the form rdc-usb-windows records for Windows 98 SE (`CmPortsIdPath`); on Windows 95 it is read here from the registry export above.

`WkPnpParsePciInstance` accepts only the `BUS_&DEV_&FUNC_` form, so for these devnodes `PciKnown` stays FALSE and the host's trace labels them "not PCI". Every PCI service of the PDO is keyed on `PciKnown`: `IRP_MN_READ_CONFIG` and `IRP_MN_WRITE_CONFIG` return `STATUS_INVALID_PARAMETER`, `GetBusData` and `SetBusData` return 0, `QUERY_ID` gives no device or hardware id, the start does not set memory, I/O and bus master in the Command register, the bus number of the start's resource lists and of `QUERY_BUS_INFORMATION` is 0, and `IoGetDeviceProperty` refuses `DevicePropertyBusNumber` and `DevicePropertyAddress`. The r79 trace shows the consequences: `rdcuxhci: bus master: Command register unreadable - refusing` (START_DEVICE `c0000182`) and `rdcucm`'s `cm.inert=00000005`, configuration space unreadable.

### The interrupt

The host already gives a hosted driver the interrupt of the devnode's allocated logical configuration, raw and translated, at START_DEVICE (`WkPnpBuildResources`, `WkPnpTranslateInterrupt`); the r79 trace shows it for the USB 3 controller, `IRQ 10 attributes 03`. For the NHI the configuration manager allocated two memory ranges and no interrupt: its `LogConfig` in the export holds no IRQ resource, and the host lists none. That is not the host's doing. As far as read, it comes from rdc-usb-windows' `RDCUPFW.VXD`, whose line pass (`RdcUsbPfwNhiLine`, default 1) writes FFh, no interrupt, into the NHI's Interrupt Line register at `Sys_Critical_Init` so that Windows assigns a free IRQ: the trace's `rdcupfw line bus/devfn/role 00000003 00000000 00000001`, `outcome/before/after 00000001 0000000b 000000ff`. Windows 95's PCI enumerator gave the NHI no IRQ after that, where the USB 3 controller, whose line the pass leaves at 0Ah, got IRQ 10. Whether Windows 95 then assigns one when the line is left alone is to be read (section "Readings").

The host does not make an interrupt up for a devnode the configuration manager gave none: it would bypass the configuration manager's arbitration of the IRQ, and a level-triggered line shared without its knowledge is a hang. No interrupt change is proposed here; the rdc-usb-windows side is raised in its issue 0099.

### Deferred enumeration

Record 0267 of rdc-usb-windows, section 4.3, records that the host queues `BusRelations` for later on Windows 95, and the r79 trace shows `BusRelations c00000bb, 0 device(s)`. That answer is `rdcucm`'s: it publishes its network PDO only once the NHI is running, which an inert connection manager never is. It is a consequence of the cause above, not a second one; the readings show what it does once the connection manager runs.

## The design

1. **The path form is parsed.** `vxd_pnpid.c` gains `WkPnpParsePciPath(id, path, capacity, &count)`: TRUE when the id starts `PCI\` (any case), has exactly two backslashes, and its instance part is an even number, four or more, of hexadecimal digits and nothing else, with the elements in `path[0..count-1]` leaf first, the root bus last; at most `WK_PNP_PCI_PATH_MAX` (16) elements; FALSE otherwise. Pure, host-tested.
2. **The path is resolved by walking the bridges.** `vxd_pnp.c`, on Windows 95 only (`isWindows95`, VMM 4.00 to 4.09), for a devnode whose id fails `WkPnpParsePciInstance` and passes `WkPnpParsePciPath`: start at the root bus; for each bridge element from the root down, the function at that bus and device/function byte must be present, its Header Type (0Eh, bit 7 masked) must be 1 (PCI-to-PCI bridge), and its Primary Bus Number must match the current bus. Its Secondary Bus Number must be greater than the current bus and no greater than its Subordinate Bus Number. The secondary bus is the next bus and must be within every ancestor bridge's forwarding range (secondary through subordinate, with 0 through 255 allowed at the root). The leaf is the last device/function byte on the last bus. Its Vendor ID and Device ID must equal the id's `VEN_` and `DEV_`. Each read goes through `WkPciRead` (mechanism 1, as for every other node). On success the node's `Bus`, `Device` and `Function` are set and `PciKnown` is TRUE; on any failure `PciKnown` stays FALSE and one log line says which step failed.
3. **When.** The host resolves a path-form node at registration and resolves every path-form node again before its first AddDevice callback so drivers can query the PDO's current PCI properties. The host resolves again before each START_DEVICE, so a bus renumbered while the node was stopped is followed. A resolution that fails at a restart clears `PciKnown`, and the start goes on as for a node that is not PCI. A resolved node's `QUERY_ID` instance id and hardware ids are formed from the resolved bus, device and function and its configuration space, as for a root-bus node, so a renumbered bus also changes the instance id it answers.
   The VMM host publishes `PciKnown` and the location together under the interrupt guard. Readers take one snapshot under the same guard and use it for any configuration access after restoring interrupts.
4. **What it gives.** Nothing new is added to the PDO: a resolved node gets every service a root-bus node already gets, unchanged, through `PciKnown`. `IRP_MN_READ_CONFIG` and `IRP_MN_WRITE_CONFIG` keep their answer: `STATUS_SUCCESS` with `Information` the requested length when the whole range was transferred; otherwise `STATUS_INVALID_PARAMETER` with `Information` the bytes transferred (a range is cut at byte 256, the end of PCI configuration space). The start's raw and translated lists carry the interrupt of the allocated configuration, as now, and the resolved bus number.
5. **The trace label** of a resolved node is "PCI", as for a root-bus node, and the resolution logs the bus, device and function it found.

### Why not PCI.VXD

`PCI.VXD`'s `_PCI_Read_Config` (rdc-usb-windows' `rdcu_cm_cfgmg.c` calls it by dynalink) also takes a bus, device and function, so the path would still have to be resolved; reading `CM_Get_Bus_Info`'s PCI data has no layout in the DDK headers (record 0004). The host's own mechanism 1 access is what every hosted PCI node already uses, holds its interrupt-masked address and data cycle, and stops at byte 256. A chipset with configuration mechanism 2 is not handled, as before.

### What stays

- Windows 98 and Me under the VMM backend: the path form is not resolved there (`isWindows95` is FALSE); behaviour unchanged.
- The NT host (`WDMHOST.SYS`) and the NT backend: untouched.
- Root-bus nodes on Windows 95 (`BUS_&DEV_&FUNC_` form): unchanged.
- `HalAssignSlotResources` and the PCI IRQ check of `vxd_resassign.c` still find a devnode by its `BUS_&DEV_&FUNC_` id only; a legacy driver calling them for a function behind a bridge is not served. No hosted driver read so far does that; it is an open point.

## How it is tested

Host tests, each failing before the change:

- `vmm_pnp_test`: `WkPnpParsePciPath` on the ids of the table above, odd and short lengths, non-hexadecimal digits, a `BUS_` id, a non-PCI enumerator and too many elements.
- `vmm_pnplife_test`, with a PCI model that knows buses and bridges (root bridge 00:08.0 to bus 1, 01:00.0 to bus 2, 02:00.0 to bus 3, the function at 03:00.0): on Windows 95 a devnode `PCI\VEN_8086&DEV_15BF\0000004000` is labelled PCI; `IRP_MN_READ_CONFIG` of 64 bytes at 0 returns `STATUS_SUCCESS`, 64, and the function's vendor and device; `IRP_MN_WRITE_CONFIG` reaches bus 3 and not bus 0; a read across byte 256 returns the partial count and `STATUS_INVALID_PARAMETER`; the start's raw and translated lists carry bus 3 and the configuration's IRQ (raw vector and translated level and vector); the start sets memory and bus master in the function's Command register. A wrong vendor at the leaf, a bridge that is not type 1 and a secondary bus not above its own leave the node not PCI. A wrong primary bus, a subordinate bus below the secondary bus and a nested secondary bus outside an outer bridge's range also leave the node not PCI. If the path is repaired after registration, the function driver's AddDevice reads bus 3 from `DevicePropertyBusNumber`. On VMM 4.10 the same devnode stays not PCI.

Readings, on the emulator (QEMU, usb4-emu), with rdc-usb-windows' USB4 networking pair rig: Windows 95 OSR2 (and the first release where its base exists) under the changed host, the connection manager reading the NHI's configuration space and not going inert; the rig's default (`RdcUsbPfwNhiLine` 1) and a variant with `RdcUsbPfwNhiLine` 0, which shows whether the NHI then has an IRQ. One regression leg on Windows 95 with an existing hosted driver on a root-bus function. The readings are recorded in issue 0032.

## Open points

- `vxd_resassign.c` for functions behind bridges (above).
- Windows 98 and Me under the VMM backend share the path form; whether to resolve it there is for a later record.
