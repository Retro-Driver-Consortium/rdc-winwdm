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
`Request timed out.` Both saved ping outputs show one reply
before the timeout, consistent with request 2 timing out.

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

The single emulator rerun `wwrel4-w95-usbnet-r-1.log` on Windows 95
OSR2 used the normal rdc-winwdm build from
`606d32533935c40060a5e14df907bbd3e9bf02f9`, including design record
0004's ordering fix. The updated rdc-usb-windows rig waited for the
old adapter and USB node to retire before replugging, then waited for
the replacement adapter's MSTCP binding and a successful gateway probe.
The host loaded the miniport, the wizard installed the translator from
`WKNDIS95.INF`, and TCP/IP bound to its node. The hosted CDC-ECM adapter
answered every pre-replug 32-, 982- and 1472-byte ping and all 100
32-byte pings after replugging. The rig reported 12 of 13 checks
passed. Only the pre-replug 8000-byte burst missed its criterion, with
99 of 100 replies. The run log gives the count without identifying
the timed-out request.

Earlier diagnostic build 4 emulator runs differed in their pre-replug
8000-byte bursts. In `wwrel4-w95cmp-imm-2`, requests 2 and 3 timed out
(98 of 100 replies). In `wwrel4-w95cmp-wait-2`, only request 2 timed out
(99 of 100 replies). The build 4 analyses (`w95-net-8000.txt` and
`w95-net-replug8.txt`) recorded ordered indications with full lookahead
lengths and a receive completion for request 2 in both runs. The
immediate run showed ordered indications for request 3, with less
detail on call returns and completion.

In the single diagnostic build 5 emulator reading
`wwrel4-w95-img5-1`, only request 2 timed out in the pre-replug
8000-byte burst (99 of 100 replies). Its six reply fragments reached
the native NDIS indication boundary in order in one receive drain
with one `ReceiveComplete` (`w95-net-8000b.txt`). In the traced window,
there was no receive drain re-entry or overlap with `MiniportSend`.
The trace ends at the indication boundary. Native NDIS dispatch,
MSTCP receipt and reassembly, and echo matching were unobserved, so
the cause remains undetermined.

Task 6.3-R remains open. The earlier `wkndis/wwrel-w95-usbnet-f1`
and `wkndis/wwrel-w95-usbnet-f2b` readings showed the translator
finding the OSR2 node by `WkNdisAddress` and claiming the hosted
adapter. The value in the node's software key after a restart
remains unread. The same node checks on Windows 95 retail, OSR1,
OSR2.1 and OSR2.5 remain owed where guests are available. The
[maintainer decision](../roadmap.md#decided) accepts the normal-build
rerun's 8000-byte check result for release 1. The loss is tracked in
[issue 0002](../issues/0002-osr2-8000-byte-ping-loss.md).

Task 6.7 remains open. NT 4.0, 3.51, 3.1 and Windows 95 OSR2 have
traffic readings. NT 3.50 and Windows 95 retail, OSR1, OSR2.1 and
OSR2.5 were not read in this round.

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

The [NDIS 5.1 build of WKWLTEST](ndis-51-test-miniport.md) ran
through the WINWDM NDIS host in QEMU, over `usb-net` (0525:A4A2)
on `qemu-xhci` with `rdcuxhci.sys`. The rig checked for
`NdisGetVersion 00050001` before `register 5.1 00000000`, four
ping replies from `10.0.2.2` through the hosted adapter, and
`AdapterShutdownHandler 00000000` on the debug console after the
saved orderly shutdown boundary.

| Guest and run log | Result |
|---|---|
| NT 4.0, `wwrel4-wkwl-nt40-1.log` | 3 of 3 passed with the staged `dev` binaries from `b3219d779f709ba27d77feda03d608dcca2b6a02`. Single emulator reading. |
| Windows 95 OSR2, `wwrel4-wkwl-osr2-1.log` | 2 of 3 passed with the staged `dev` binaries. Version and registration and the traffic check passed. The shutdown marker timed out. Single emulator reading. |
| Windows 95 OSR2, `wwrel4-wkwl-osr2-2.log` | 2 of 3 passed with the staged `dev` binaries. The rig selected Shut down the computer in Explorer's shutdown dialog and saved the trace offset before confirming. Version and registration and the traffic check passed again. The marker still timed out. The trace showed the USB function and root hub stopped before the shutdown pass, leaving only the PCI controller started. Single emulator reading. |
| Windows 95 OSR2, `wwrel4-wkwl-osr2-3.log` | 3 of 3 passed using the same Explorer shutdown dialog procedure as run 2, with `WINWDM.386` from `01e13d2`, SHA-256 `0e21c1128a83247d3877bd30fd9d3275d8544325f949be480c77e2bd117d6874`. The rig recorded `WKWLTEST: AdapterShutdownHandler 00000000` after the orderly shutdown request. Single emulator reading of the fix. |

The OSR2 fix keeps the hosted stacks started through shutdown and
reboot preremove so the shutdown pass can reach them. See
[design record 0038, section 3.3.1](../design/0038-windows-95-sleep-and-shutdown-pass.md#331-shutdown-and-reboot-preremove-proposed-tasks-35-r-and-610-r).

### Windows 2000 RTM loader stub

The main and control runs each used fresh QEMU overlays of Windows 2000
Professional 5.00.2195 without a service pack. The pinned base image's
SHA-256 was `84c23f8def5e8737c678e4d8372f09096ad87aef3cadb377cde098d29479d4fd`.
Both stubs and `HOSTCTL.EXE` came from rdc-winwdm
`30c472c528932a80936c85760713eb802df2460a`. The
[build-time import check](ndis-host.md#11-ndis-51-on-windows-2000-the-loader-stub)
checked the stubs' imports against the tracked Windows 2000 export
catalogs, including RTM. Before booting, the rig verified the staged
files against `SHA256.txt` and checked PE import module names. It
required `NDIS.SYS` in every staged driver and `USBD.SYS` only in
`WKN51U.SYS` and the control fixture.

The native `NDIS.SYS` lacks `NdisGetVersion`. SetupAPI first bound
the NDIS 5.0 WKWLTEST build. The rig then disabled the device, replaced
the fixture with the instrumented NDIS 5.1 image named in the rig's
`SHA256.txt` (`pkg/main/WKWLTEST.SYS` or `pkg/ctl/WKWLTEST.SYS`),
adopted the service with `HOSTCTL ndis51 adopt WKWLTEST`, and restarted
the device. See the [RTM fixture build record](ndis-51-test-miniport.md#windows-2000-rtm-rig-fixtures).

Both run logs report PASS labels. The common pass criteria in
`rig/run_rtm.py` were the expected RTM build, the selected stub loaded
after adoption and restart, the expected `NdisGetVersion` response
followed by successful NDIS 5.1 registration, the AC power profile,
the expected ping replies through the USB adapter, and matching nonzero
DPC routine addresses for two independently initialized miniport timers.
The phase-specific criteria below also passed. The per-phase
`serial.log`, `debugcon.log` and `checks.json` for these runs were
unavailable for this record.

| Run log and phase | Result |
|---|---|
| `wwrel4-wkwl-2krtm-3.log`, shutdown | 7 of 7 passed with `WKN51.SYS`. The live adapter shutdown criterion required the shutdown callback after the orderly shutdown request. |
| `wwrel4-wkwl-2krtm-3.log`, surprise removal | 7 of 7 passed with `WKN51.SYS`. The surprise-removal criterion required exactly one callback marker after QMP `device_del`. |
| `wwrel4-wkwl-2krtm-ctl-3.log`, USBD control | 8 of 8 passed with `WKN51U.SYS`. The control required Windows `USBD.SYS` in the loaded module list, a successful call to the imported `USBD_ParseConfigurationDescriptorEx`, and the live adapter shutdown callback after the orderly shutdown request. |

Each phase was a single emulator reading. Whether NDIS calls the
miniport's halt handler after surprise removal remains unread.

### Scope check of 6.10 on Windows 95 and NT 3.1 to 4.0

The roadmap's 6.10-R names Windows 95 OSR2 and NT 4.0 for the host
side, and both are read above. `WKNDIS.SYS` reports `WKN_NDIS_IMPLEMENTED`
5.1 (`src/ndis/ndispure.h`, 0x501) and `make -C src check` passes on the
branch: `ndis_pure_test: 126 checks, 0 failures`,
`PASS: wkndis_test: 1584 scenario runs, 0 scenarios failing`,
`wkn95_test: 3281 checks, 0 failures`, `wkntr_test: 2193 checks, 0 failures`.
No driver code gap was found for these systems.

The other systems of 6.10 have the version and registration read from
the 1.6-R cap cycle, where `WKNDIS.SYS` and `WKWLTEST.SYS` read
`NdisGetVersion` and successful 5.1 registration by default and after
clearing the cap, on NT 3.1, 3.50, 3.51 and Windows 95 retail
([record](release-1-guest-readings.md#16-r---hostctl-level-caps)). The
ping through the hosted adapter and the shutdown handler marker are
not read on NT 3.1, 3.50, 3.51 and Windows 95 retail. The rig that read
them on OSR2 and NT 4.0 (`wwrel4/readings/wkwl-hosted`) was deleted in
the release cleanup, so reading them needs a new rig, including the
NT 3.x network setup procedures; the run folders and logs of the
existing readings stay as evidence.

What remains open for 6.10 is the Windows 98, Me and 2000 layer of
design record 0044, 2000 RTM read above; `WKN51L.SYS` for 98 Second
Edition and Me is not implemented and its loader gate is unread.

### Readings owed for 6.10-R

- **Windows 95 OSR2 shutdown trace (record 0038, section 3.3.1).**
  Identify the native preremove function and subfunction in the full
  guest trace. Verify that no `CONFIG_STOP` or `CONFIG_REMOVE(0)` follows
  for the acknowledged devnode before shutdown begins, that the shutdown
  handler runs exactly once after the saved boundary, and that the power
  pass reaches the function before the hub and controller. Task 3.5-R
  covers the corresponding Windows 95 OSR2 reboot trace.
- **Windows 98 First and Second Edition and Me, WINWDM-hosted shutdown.**
  Read the same native message and subfunction, absence of a follow-up
  stop or dynamic removal before shutdown begins, and once-only,
  children-first power delivery on devnodes hosted by WINWDM's CONFIGMG
  backend (record 0038, section 3.3.1).
- **Windows 98 Second Edition loader gate (record 0044, section 3.1):
  read.** The gate probes are in
  [NDIS host readings, section 12](ndis-host.md) and the production
  layer's boots in section 14. On Second Edition and Me the layer's
  table is registered and a miniport's `ndis.sys` imports bind through
  it.
- **Windows 98 Second Edition and Me on the native-table path
  (`WKN51.VXD` with `WKN51L.SYS` on Second Edition, `WKN51M.SYS` on
  Me), partly read.** The 5.1 fixture's `NdisGetVersion` import bound
  through the layer's table and read 5.0, was refused 5.1 registration with
  `C0010005h`, registered 5.0 on the fallback and exchanged DHCP in both
  directions (section 14; the harness's gateway echo got no reply and
  exited 3). The routed path (`WKN51R.SYS`) has ping, cancellation and
  surprise removal readings on both systems (section 22), with the DOS
  fallback for opening the original driver and the Windows 2000
  shared-filename check (sections 20 and 22) still owed. Still
  owed on the native-table path itself: four ping replies from the
  gateway, and the miniport's shutdown handler called once after an
  orderly shutdown request.
- **Windows 98 First Edition NDIS 5.0 supplement (release 2).** A single
  QEMU reading passed native major-5 registration
  ([NDIS host readings, section 15](ndis-host.md)). The provider
  `WKN50F.SYS` is written and host-tested. The WINWDM supplement
  still owes the Setup gate, provider, control, traffic, unplug,
  unload, refused-import and uninstall checks in
  [section 21](ndis-host.md#21-windows-98-first-edition-supplement-reading).
  Section 15's PCI binding attempt found no PCI enumeration key on the
  stock base, so the reading takes a First Edition base on which the
  PCI bus is installed.

## Routed WKN51 Setup readings

Setup offers NDIS 5.1 on Windows 98 Second Edition, Me and 2000
(maintainers: "enable now, check alongside"). Guest readings are owed
on each of the three systems. On Second Edition and Me, install the
supplement and adopt the Net instance with the installed kit. On 2000,
use Setup to adopt the named service. On each system verify the routed
miniport's 5.0 and 5.1 reports and verify that a native 5.0 miniport
continues to load and run through the system's NDIS.
