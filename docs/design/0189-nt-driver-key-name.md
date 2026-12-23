# 0189 - NT 3.1 to 4.0: the driver key name of a PCI function

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision, an independent review of the design and its code agreeing. The guest readings of "Tests" are made.

Amends record [0003](0003-wdmhost-bus-drivers.md), section 3.12, for 1.7. The maintainers chose the fix in the host over a mapping in each program that asks.

## The fault

`IoGetDeviceProperty(DevicePropertyDriverKeyName)` names the key that holds a device's driver values. `WDMHOST.SYS` keeps them under `Services\WDMHOST\Devices\<KeyPath>`, and `IoOpenDeviceRegistryKey` opens that key (`deviceKeyOf`, `src/host/hpnp.c`). For a child of a hosted bus driver, the property is that same `KeyPath`. For a PDO of the host's own, `propertyOf` answered `InstanceId` instead.

| Device | Stored key | Answer before | Answer now |
|---|---|---|---|
| PCI function found by the host's walk | `Pci.<bus>.<device>.<function>` | the PDO's object number, `0`, `1`, ... | the stored key |
| PCI function published by a bridge's filter (record 0037) | `Pci.<bus>.<device>.<function>` | the same text | unchanged |
| WINUSB device with a serial number | `Usb.Serial.<...>` | the PDO's object number | the stored key |
| WINUSB device without one | the PDO's object number | the same text | unchanged |
| Hosted driver's child, or a function of a composite device | device ID, hash and instance ID | the stored key | unchanged |

The location has been the stored key of a walked PCI function since v1.2 (`WhNodeFromPdo`). Record 0003 still named the object number, and the property was not moved with the key. The number also is not stable: it changes when a function before it in the walk is added or removed.

What it broke, read on NT 4.0 on QEMU with rdc-winwdm 1.5 and the ICH9 EHCI controller with its three companions: rdc-usb-windows' `rdcuehci.sys` answered `0` to `3` to `IOCTL_GET_HCD_DRIVERKEY_NAME`, the host's keys were `Pci.0.29.0`, `.1`, `.2` and `.7`, and the USB Tree tied none of the controllers to its device ("driver not read").

## The change

`propertyOf` and `childProperty` both answer through `driverKeyName`: the node's `KeyPath`.

**While the key is being made.** The host lists a node (`WhNodeCreate`) before it fills it, so a query can come early: from a bus driver inside the ID, text and capability requests the host sends its new child, or from any thread that holds the PDO. The number the property gave before was complete by then; `KeyPath` is not. So:

- `WhNodePublishKey` is the one writer. `WhNodeFromPdo` and `childKey` make the key in a buffer of their own and hand it over. It stores the terminator and every character but the first, then the first, each through a volatile access: the compiler keeps the order of volatile accesses, and x86 shows one processor's stores to the others in order.
- Every reader that a driver can reach takes the key through `publishedKey`, which reads the first character through a volatile access. The rest is read afterwards by routines of another file, which MSVC 6.0, compiling a file at a time, cannot start earlier; the compiled code is looked at for it. Without a key, the property and `IoOpenDeviceRegistryKey` answer `STATUS_INVALID_DEVICE_REQUEST`, the status the key's opening had for it already. A child used to get an empty name as a success. An interface registration and the saved instance name are refused as before, and a list of a device's interfaces finds none.
- A key is written once in a node's life. A walked function, a publication and a WINUSB device each get a new node, filled once; a child is filled only in the state a new node has, which every start leaves; nothing clears the key at a stop, a removal or a new enumeration, and the node is freed at its last release.

Listing the node only once it is filled was looked at and is neither as small nor as safe: the host's own requests to a new child find its node while they run, and a driver may ask for its properties from inside them.

The other texts of a node (its IDs, description and location) are still filled after it is listed, as in 1.5 and 1.6; this record does not change them.

The callers take the failure as they take any other. `rdcuxhci.sys` and `rdcuehci.sys` fail the USB request with it, and the USB Tree then shows the controller or the port with no device until its next look. The serial driver uses its next source of an identity. The storage side asks on Windows 95 only.

`DEVPKEY_Device_Driver` of the WDM 6.00 answer (`src/host/hwdm600.c`) gives a value a driver stored under that key; where the key or the value is missing, `legacyProperty` reads this property and follows it. Before the node has a key it is refused with the same status.

Unchanged: the instance ID (`BusQueryInstanceID`, `DEVPKEY_Device_InstanceId`, `HOSTCTL tree`), every registry key, the interface identities and `PropertyInstance`, and the host's imports.

## Upgrade

No persisted name changes. `KeyPath` is made as before, so settings, INF values and interface properties saved under 1.5 or 1.6 are found again. A WINUSB device without a serial number keeps what it had: a key named by a counter that starts again with the host, with no lasting tie to the device. Nothing in the host, HOSTCTL or Setup stores the property's answer.

## Who reads the property

Read by searching the sources of each repository for the property and for the two USB requests that carry it.

- **rdc-winwdm.** `legacyProperty` as above; the bus test driver logs it for a child. `WINWDM.386` answers the property, and the `DEVPKEY_Device_Driver` its own `IoGetDevicePropertyData` maps to it, from Windows 95's `Driver` value and is not touched.
- **rdc-usb-windows.** `rdcuxhci.sys` and `rdcuehci.sys` pass the name on through `IOCTL_GET_HCD_DRIVERKEY_NAME`; neither opens or stores a key by it. Both also pass on the name of the device at a hub's port, through `IOCTL_USB_GET_NODE_CONNECTION_DRIVERKEY_NAME`; that is a hosted child, whose answer is unchanged. The USB Tree compares both. From 0.2.0.0 the Tree expects the location key of a controller found by the walk where the host's inventory (record 0056) names the function, the location key exists and no key named by the number does, so the change repairs it there. Otherwise it expects the number and ties no device to the controller. This host makes no key named by a PCI function's number, but one left by a version before 1.2 has that effect. A controller published behind a bridge is a child in `HOSTCTL tree`, for which the Tree makes a child's key; it was not tied before and is not now, and that is for the Tree to mend. Its earlier releases compare with the bracketed instance ID of `HOSTCTL tree`, a number, and so matched the old answer. With this host they tie no device to a controller found by the walk, as 0.2.0.0 does with the old answer; its root hub and ports are still read. Update rdc-usb-windows to 0.2.0.0 or later with 1.7.
- **rdc-usb-function-drivers.** The storage side reads it on Windows 95 only. The serial driver looks it up below the system's `Enum` key, for the parent of a USB port, which on NT 3.1 to 4.0 is a hosted child. No use for a PCI function.
- **rdc-winhid.** The mouse filter finds its instance below the system's `Enum` key by it, on systems with their own Plug and Play. The touch driver reads it in its Windows 95 fallback alone. The USB report reads both USB requests and matches them against the Configuration Manager's list, which NT 3.1 to 4.0 do not give. No use of the number.
- **Other drivers** see the change if they compare or store the name. For a walked PCI function or a WINUSB device with a serial number, a name stored from the old answer was no key and could move to another device.

## Tests

- **Host.** `src/qa/hpnp_driverkey_test.py` and `.c` compile the real `propertyOf`, `childProperty`, `deviceKeyOf`, `WhNodePublishKey`, `WhNodeFromPdo`, `childKey` and `WhPubKeyName`, and hold the property equal to the key opened for each row of the table, with its length and the short-buffer answer. Both are asked before the key is made and after each character stored, in one thread: refused, or the whole key. A key cut at 159 characters keeps each of them. That the compiler keeps the order is read in the compiled code, not here. The serial number's key and the published function's instance ID are given to the test, not made. Six altered copies must fail: the instance ID in either answer, an empty name answered as a success, the stored key moved to the object number, the key opened by the instance ID, and the first character stored first.
- **Build.** `WDMHOST.SYS` and its import list, held by `scripts/check-imports.py`.
- **Compiled code.** Read in the disassembly of the build's object files; the linked `WDMHOST.SYS` holds the same instructions of `WhNodePublishKey` and `driverKeyName`, the call targets filled in by the linker. In `WhNodePublishKey` the terminator is stored, then the characters after the first, then the first; `driverKeyName` and `deviceKeyOf` call `publishedKey` and test its answer before they call anything that reads the rest.
- **Guest, on QEMU**, one run each: rdc-usb-windows' USB Tree leg with the ICH9 EHCI controller and its three companions, a keyboard and a stick, its Tree, `rdcuehci.sys` and rig the same in every run. `HOSTCTL.EXE` is 1.6's in the NT 4.0 and 3.51 runs with the new host and in the NT 3.51 run with 1.6's, and that of the 1.7 test kit in the NT 3.5 and 3.1 runs (`wdmhostorder-tree0189-nt35`, `-nt31`).

| System | `WDMHOST.SYS` (SHA-256) | Reading |
|---|---|---|
| NT 4.0 | new, `97b360b389c137eabe2131ecbe359c54da92078e3a2007414877475d5f578bfd` | Every row judged passes. The four controllers answer `Pci.0.29.0`, `.1`, `.2` and `.7`; each has its service, root hub and driver log in the report, and both devices are on their ports. The host's `Devices` keys are the same before and after the settings steps |
| NT 4.0 | 1.5's and 1.6's (the same file), `e3e0b49a9b5369b1f339ed768cf8268ca8cfd040b88466de2303e045f329dfbb` | The controllers answer `0` to `3`; the rows for service and root hub, ports, device blocks and driver log fail |
| NT 3.51 | new | Every row judged passes |
| NT 3.5 | new | Every row judged passes |
| NT 3.1 | new | Every row judged passes |
| NT 3.51 | 1.5's and 1.6's | The same rows fail as on NT 4.0 |

The rig's verdict on every run with the new host is NOT READ, not PASS: it leaves the driver settings rows unread, since the host lists no driver keys, and four rows that need other set-ups (the stick's removal reason, two identical devices, the icon removal and the driver veto). The NT 3.51 runs used the rig with two floppies, as its NT 4.0 settings leg does, since the files no longer fit one. Not read: a WINUSB device, a controller behind a bridge, a query made while a key is being written (the host test holds that), and an upgrade in place.
