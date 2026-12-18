# 0032 - Windows 95: hosted drivers of PCI functions behind a bridge get no configuration space

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed on this branch for v1.5 by [design record 0174](../design/0174-w95-pci-functions-behind-bridges.md). Host-tested; read on QEMU on Windows 95 OSR2 (configuration space, bridged xHCI start, the interrupt with the line left alone, a root-bus regression leg); the first release's reading is owed; USB4 networking itself stops at a separate rdc-usb-windows cause (Readings).

## On what

`WINWDM.386` of v1.4, Windows 95 OSR2 (and the first release, same code path), the VMM backend's PDO of an owned devnode. Reported through rdc-usb-windows' issue 0099: its USB4 connection manager `rdcucm.sys` and its xHCI driver `rdcuxhci.sys`, hosted for the Thunderbolt 3 controller (Intel Alpine Ridge, NHI `8086:15BF` and USB 3 controller `8086:15C1`) of the usb4-emu QEMU model, which sits behind the router's PCI-to-PCI bridges.

## What was observed

On QEMU (rdc-usb-windows' emulator runs r79 and `ndis3net2-fin-w95`, Windows 95 OSR2), the host's trace labels both devnodes "not PCI":

```
WINWDM PnP: PCI\VEN_8086&DEV_15BF\0000004000: rdcucm.sys, not PCI, Register_Device_Driver 0
WINWDM PnP: PCI\VEN_8086&DEV_15C1\0010004000: rdcuxhci.sys, not PCI, Register_Device_Driver 0
```

`rdcuxhci.sys` refused the controller (`bus master: Command register unreadable`, START_DEVICE `c0000182`). `rdcucm.sys` started but went inert with `cm.inert=00000005` (configuration space unreadable), `cm.nhi.vendor=00000000`, and no interrupt in its start resources (`cm.irq.resource=00000000`); its BusRelations answer had no device, so no network adapter came up.

## Cause

Windows 95 names a PCI function behind a bridge by its bridge path (`0000004000`: the function's device and function byte, then each bridge's up to the root bus, then the root bus number), not by `BUS_bb&DEV_dd&FUNC_ff`. The host read only the second form, so `PciKnown` stayed FALSE and every PCI service of the PDO refused the node: `IRP_MN_READ_CONFIG` and `IRP_MN_WRITE_CONFIG` (`STATUS_INVALID_PARAMETER`), `BUS_INTERFACE_STANDARD`'s `GetBusData`, the Command register set at the start, the bus number. Design record 0174, "The cause", has the registry export it was read from.

The missing interrupt is not the host's: the configuration manager allocated the NHI two memory ranges and no IRQ, and the host passes on what was allocated. As far as read it follows rdc-usb-windows' `RDCUPFW.VXD`, which writes FFh into the NHI's Interrupt Line at each start (`RdcUsbPfwNhiLine`, default 1); see the readings below.

## Fix

`WkPnpParsePciPath` reads the path form, and on Windows 95 the host walks the bridges from the root bus by their Secondary Bus Number registers to the function's bus, device and function, checking each bridge's header type and the function's vendor and device against its id; it resolves again before each start. A resolved node gets every PCI service a root-bus node gets. Windows 98 and Me under the VMM backend, root-bus nodes and the NT host are unchanged.

## Tests

`pciPaths` in `src/qa/vmm_pnp_test.c`: the parser on the instance ids above, lower-case digits, odd and short lengths, a non-hexadecimal digit, a `BUS_` id, one and three backslashes, another enumerator, too many elements and too small a buffer; and the vendor and device read from a device id. `pciPathLifecycle` in `src/qa/vmm_pnplife_test.c`, with a PCI model of the bridges (00:08.0 to bus 1, 01:00.0 to bus 2, 02:00.0 to bus 3, the function at 03:00.0): on Windows 95 the node is labelled PCI; `IoGetDeviceProperty` gives bus 3 and address 0; `IRP_MN_READ_CONFIG` of 64 bytes gives `STATUS_SUCCESS`, 64 and the function's vendor and device; `IRP_MN_WRITE_CONFIG` reaches the function on bus 3; a read across byte 256 gives `STATUS_INVALID_PARAMETER` and 16; the start's raw and translated lists carry bus 3 and the configuration's IRQ; the start sets memory and bus master in the function's Command register. A bus renumbered while stopped is followed at the restart; a bridge left without a valid secondary bus at a restart makes the node not PCI. An absent bridge, a bridge that is not type 1, a secondary bus not above its own and a wrong vendor leave the node not PCI, each logged; a path that fails at registration and is right at the start is served; on VMM 4.10 the same devnode stays not PCI. Before the fix 9 of the parser's 66 checks and 14 of the bridged scenario's checks fail; with it both suites pass (66, and 3527 lifecycle checks).

## Readings

All on QEMU, with `WINWDM.386` built from this branch (MSVC 6.0, `build_msvc.py vmm`; SHA-256 `1a54f2b7287943a9842fb1ce3a51a8e5153538e8a013376f6518268b115727c2`) and rdc-usb-windows' kit and USB4 networking pair rig as in its issue 0099 (usb4-emu Alpine Ridge model behind a root port at 00:08.0, two guests on one cable). Single readings.

| Reading | System | What was read |
|---|---|---|
| Pair, rig default (`RdcUsbPfwNhiLine` 1) | Windows 95 OSR2 | On both guests, in every start after the install: `PCI\VEN_8086&DEV_15BF\0000004000: PCI path resolved to 03:00.0` and `rdcucm.sys, PCI`; `PCI\VEN_8086&DEV_15C1\0010004000: PCI path resolved to 29:00.0`. `rdcucm` read the NHI's configuration space (`cm.cfg.ids=15BF8086`, `cm.bus-master=00000001`), reached the ICM and did not go inert (no `cm.inert` line); the XDomain peer was seen on both sides (`peer-seen` PASS, FAIL in v1.4). `rdcuxhci.sys` started the router's USB 3 controller (`START_DEVICE 00000000`, IRQ 10, its root hub enumerated), where v1.4 failed it with `c0000182`. No IRQ for the NHI (`cm.irq.resource=00000000`). |
| Pair, `RdcUsbPfwNhiLine` 0 from the second start | Windows 95 OSR2 | `rdcupfw  line outcome/before/after 00000006 0000000b 0000000b`: the line left at 0Bh. The configuration manager then allocated the NHI IRQ 11 (`IRQ 11 attributes 03` in the host's trace), passed raw and translated at START_DEVICE, and `rdcucm` took it (`cm.irq.resource=00011001`). |
| Regression, rdc-usb-windows `inst_w95.py` leg r7 | Windows 95 OSR2 | `rdcuxhci.sys` on QEMU's xHCI at `BUS_00&DEV_05&FUNC_00` (a root-bus node, labelled PCI as before): install, start, uninstall; every check PASS, exit 0. |

Networking did not come up, for a cause outside rdc-winwdm. With a net PDO made (`cm.net.pdo=00000001`), `rdcucm` logs `cm.net.mbox.none=00000000`: it found `RDCUPFW.VXD`'s mailbox but refused it (`cmMboxSlot`, magic, version, size or slot count), so it never published the adapter and never asked the host for its BusRelations again; the NHI's only BusRelations answer stayed `c00000bb, 0 device(s)`, from before the PDO existed. No network adapter, no address, no ping or transfer (`net-binding` FAIL). This, and the interrupt line, are raised for rdc-usb-windows in its issue 0099.
