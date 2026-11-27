# NDIS final-round guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Each run is a single QEMU emulator reading for roadmap tasks 6.2-R
(hosted miniport), 6.3-R (Windows 95 translator), 6.4-R (NT translators)
and 6.7 (traffic through the system's own protocols).
The USB network runs used `qemu-xhci` with `rdcuxhci.sys` from
rdc-usb-windows `caf04fac` and the emulated `usb-net` device (0525:a4a2).
`WKNDIS.SYS` provided `ndis.sys` to the NDIS 5.0 CDC-ECM miniport
`rdcutnet.sys` from rdc-usb-class-drivers `6dd749aa`. The ping target
was `10.0.2.2`. The NT guests used `WDMHOST.SYS` and the Windows 95
guest used `WINWDM.386`.

## Windows NT 4.0 (6.2-R, 6.4-R, 6.7)

On NT 4.0 build 1381 without a service pack, the single passing reading
used QEMU 11.1.0 and rdc-winwdm `566ea05` with `WKNDIS3.SYS` from `6b10db4`. All
20 rig checks passed. The controller and miniport started, the hosted
adapter became ready, and Network Setup took `OEMSETUP.INF` and bound
TCP/IP to `WkNdisA1` through `WKNDIS3.SYS`. All 100 x 32-byte,
100 x 982-byte, 500 x 1472-byte and 100 x 8000-byte pings were answered.
Surprise removal and removal returned zero. The replug made a new USB
node and logged `wkndis: adapter ready, number 1`. The network adapter
instance was kept and all 100 x 32-byte pings after the replug were
answered.

Two earlier single readings stopped before traffic:

- On the rig's earlier `rdcuehci.sys` configuration, the first failure
  was CDC-ECM miniport initialization. The guest logged
  `wkndis: InitializeHandler failed (c0010006)` and
  `host: node 2 rdcutnet start device -> c0000001`. The controller
  path refused selection of the CDC-ECM configuration. The passing
  reading used xHCI.
- On xHCI before `6b10db4`, the first failure was at Network Setup's
  "Click Next to start the network". The guest stopped with
  `STOP 0x0000000A IRQL_NOT_LESS_OR_EQUAL (0x00000000, 0x00000002, 0x00000000, 0xFE52BC09)`
  in `NDIS.SYS`, with `WKNDIS3.SYS` on the stack. NDIS tried to
  synchronize an interrupt handler against a null interrupt object.
  The passing build left the interrupt handlers unset. Whether NDIS
  was resetting or halting the adapter was not read.

NT's Network Setup was read with files placed by the rig. Running
WINWDM Setup itself was not read.

## Windows NT 3.51 (6.2-R, 6.4-R, 6.7)

On NT 3.51 build 1057, the single final reading
`wkndis/wwrel-nt351-usbnet-f1` used rdc-winwdm `c2b2a51`. All 17
rig checks passed. The controller and miniport started and the hosted
adapter became ready. Network Setup took `OEMSETUP.INF` and used
`WKNDIS3.SYS`. The guest's `ipconfig` showed `WkNdisA1`
("WINWDM NDIS 5 adapter"), address `10.0.2.15` and MAC
`52-54-00-12-34-56`. All 100 x 32-byte, 100 x 982-byte,
500 x 1472-byte and 100 x 8000-byte pings were answered. Surprise
removal returned zero, the adapter became ready again, and all 100
pings after replug were answered through the kept instance. No check
failed. The guest's 8000-byte ping output has 100 replies.

A separate single manual reading passed installation, four 982-byte
pings and four pings after replug. The NT 3.x Network Setup registry
keys were not exported in these readings.

## Windows NT 3.1 (6.2-R, 6.4-R, 6.7)

On NT 3.1 build 511, Network Setup took `OEMSETUP.INF` for
`WKNDIS31.SYS`. TCP/IP was added separately and set to static
address `10.0.2.15` with gateway `10.0.2.2`.

The first single reading, `wkndis/wwrel-nt31-usbnet-f1` on
`c2b2a51`, passed 9 of 14 checks. The controller and hosted
miniport started and the host saw the unplug and replug. The first
failed check was the 100 x 32-byte ping. The guest printed
`IP handshake error` for every ping set, including the set after
replug. In the diagnostic reading, `net start wkndis31` printed
`System error 127 has occurred. The specified procedure could not be found.`
NT 3.1's `NDIS.SYS` did not export the four names then imported by
`WKNDIS31.SYS`: `NdisAllocateSpinLock`, `NdisFreeSpinLock`,
`NdisAcquireSpinLock` and `NdisReleaseSpinLock`.

The single rerun `wkndis/wwrel-nt31-usbnet-f2` used rdc-winwdm
`b94c975`, including the spin-lock import fix `9586635`. All
100 x 32-byte, 100 x 982-byte, 500 x 1472-byte and 100 x 8000-byte
pings were answered, as were all 100 x 32-byte pings after unplug
and replug. The guest printed
`Host 10.0.2.2 replied to all 100 of the 100 pings`
for the first set. The rig initially counted 9 of 14 because it
looked for `Reply from`. Rechecking the same run with the NT 3.1
reply text gave 14 of 14. Registry key export and a DHCP path were
not read on NT 3.1.

## Windows 95 OSR2 (6.2-R, 6.3-R, 6.7)

On Windows 95 OSR2 (4.00.950B), an earlier single reading passed
7 of 13 rig checks. `WINWDM.386` loaded `WKNDIS.SYS`, the hosted
adapter started, the wizard took `WKNDIS95.INF` and `NDIS.VXD`
loaded `WKNDIS95.SYS`. The translator could find the host but failed
to find its adapter node after `NDIS.VXD` refused to write the node
mark. Device Manager showed `Code 10`. The first traffic check
failed with `transmit failed, error code 10043`, and `winipcfg`
reported `Cannot read IP configuration`.

The two later single readings used rdc-winwdm `c2b2a51` (which
included the `WkNdisAddress` change, `3644840`) and `b94c975`,
respectively. In each, the hosted miniport started and the node was
installed from `WKNDIS95.INF`, with `DevLoader *ndis` and
`DeviceVxDs wkndis95.sys`. The translator found the node by
`WkNdisAddress`, TCP/IP bound, and traffic passed through
`NDIS.VXD` and `WKNDIS95.SYS`. All 100 x 32-byte, 100 x 982-byte
and 500 x 1472-byte pings were answered in both runs. The first
failed check in both was the 100 x 8000-byte set (six fragments per
echo), with 99 replies. The guest printed
`Pinging 10.0.2.2 with 8000 bytes of data:` and
`Request timed out.` The lane report identified the lost echo as
the first fragmented echo. Both saved ping outputs show one reply
line before the timeout. The cause of the loss was not read.

- `wkndis/wwrel-w95-usbnet-f1`, 10 of 13 checks passed. The rig
  plugged the device back after 15 seconds, before the guest had
  finished processing the removal. The guest logged
  `REMOVE_DEVICE 00000000` for the adapter node. It recorded no
  second port status change, no new `START_DEVICE` and no new
  adapter ready message. The adapter-return check failed and the
  post-replug pings were not read.
- `wkndis/wwrel-w95-usbnet-f2b`, 11 of 13 checks passed. The rig
  waited for `REMOVE_DEVICE 00000000` and held for 60 more seconds
  before replugging. The guest logged the port change,
  `START_DEVICE 00000000` and `wkndis: adapter ready, number 1`.
  After creation of the new node and its `WkNdisAddress`, the last
  line was `rdcutnet.sys, child, Register_Device_Driver 0`. The
  guest stalled and its displayed clock stopped advancing. The
  pings after replug never ran and the rig timed out. The stall's
  cause and traffic through the returned instance were not read.

Windows 95 retail, OSR1, OSR2.1 and OSR2.5 were not read in this
round. Task 6.7 stays open with NT 4.0, 3.51 and 3.1 read and
Windows 95 OSR2 partial. NT 3.50 was not run.

## Real RTL8157 in the NT 4.0 guest (6.2-R, host half)

The rig passed a real RTL8157 (0bda:8157) through to a QEMU NT 4.0
guest at 5000 Mb/s on `qemu-xhci` with `rdcuxhci.sys`. The single
host-side reading gave the device to `RTL815X.SYS` (the Windows
2000 image from usb-wdm-free `8f8ad83`). DriverEntry and AddDevice
through `WKNDIS.SYS` ran, the start returned zero, the guest logged
`wkndis: adapter ready, number 0`, and no blue screen was seen.

The first setup interruption was NT's "DHCP client could not obtain
an IP address" dialog, which took the rig's keystrokes. In the
single retry the dialog closed but left no active window, and the
wizard's keystrokes were lost. The report records a further retry
queued. It records no traffic or unplug/replug result for the
physical device.

## NDIS 5.1 (6.10-R)

Task 6.10's host is built. Both available miniports,
`rdcutnet.sys` and `RTL815X.SYS`, register NDIS 5.0 and import
no `NdisGetVersion`. A 5.1 test miniport is needed. Task 6.10-R
was not read, including the version returned to a 5.1 miniport,
its traffic and orderly shutdown, and the readings of the layer
on Windows 98, Me and 2000.
