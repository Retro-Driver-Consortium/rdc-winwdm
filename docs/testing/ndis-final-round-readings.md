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

Record 0091's virtual NDIS interrupt (`WKNDIS95.SYS` SHA-256
`44d8b25f69e8bcbc71665bd5328a674c12e5389248ce77cae79751f024b58743`)
was read in two single emulator readings. `wwi-w95net-w95-usbnet-7`
passed 21 of 23 checks and `wwi-w95net-w95-usbnet-ctx-8-rq` (with the
VIP tracer, whose pre-replug capture failed) passed 21 of 25. Each
burst of 100 x 8000-byte pings had 99 replies, with request 2 lost
before replug and request 1 lost after. The tracer counted two zero
`IFSMgr_GetHeap` returns, both in one request, after replug. The change
did not cure the loss (build `ac2c0188` gave the same counts), and
the average round trips rose from 0.2, 0.5, 0.4 and 2.6 ms (32, 982,
1472, 8000 bytes, timer-only `ctx-2`) to about 10.6, 10.5, 10.6 and
12.1 ms, so the path was disabled (record 0091).
With registration off (`WKNDIS95.SYS` SHA-256
`7bfa2d0c81535b59eb3587bda047ec886c76dba9e228a08a47dce2ac2a34d9c8`,
`WINWDM.386` and `WKNDIS.SYS` as above), `wwi-w95net-w95-usbnet-9` (a
single emulator reading, 25 of 27 checks) averaged 0.17, 0.44, 0.35
and 2.1 ms (computed from the floppy ping logs, "<10ms" counted as 0),
back at the timer-only level, and behaved as before for this issue: 99
of 100 replies in each 8000-byte burst, request 2 lost before replug
and request 1 after. It ran with the same emulator settings
(`-icount shift=2`) as the earlier readings.
The build that keeps the record per question 285 in drivers and no
longer imports `NdisMRegisterInterrupt` (`WKNDIS95.SYS` SHA-256
`a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a`,
`WINWDM.386`
`2ad274c4b1283be61c2bda330bcea31e29b06058c5379792c9b2628d46b592a9`,
`WKNDIS.SYS`
`b33f2b55acf5a86a6d5b4ed062da7639e60400a3da998e6933539a5b0c0c1f67`)
was read once on OSR2 and once on Windows 95 retail, single emulator
readings, with the rig judging the average round trips (computed from
the floppy ping logs, "<10ms" counted as 0; under 5 ms, 6 ms for 8000
bytes). OSR2, `wwi-w95net-w95-usbnet-10-r2`: 25 of 27 checks, 0.26,
0.49, 0.36 and 2.14 ms, 99 of 100 in each 8000-byte burst (request 2
lost before replug and 1 after), unplug, halt and replug as before.
Retail, `wwi-w95net-w95rtm-usbnet-2`: 16 of 17 checks, 0.22, 0.46,
0.36 and 2.13 ms, 99 of 100 in the 8000-byte burst (request 2 lost),
and after unplug and replug 100 of 100 32-byte pings. The first OSR2
attempt, `wwi-w95net-w95-usbnet-10`, stopped at the replug because the
rig waited for trace lines that only a traced `WINWDM.386` prints; the
rig was corrected and the reading repeated.
The rig waits up to 5400 s after replug for traced runs, because a
traced burst takes about 50 minutes. The Windows 98 SE regression run is
owed (see [issue 0002](../issues/0002-osr2-8000-byte-ping-loss.md)).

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

### Windows 2000 RTM: two miniports through their own stub copies

Purpose: show that two miniport services adopted through `HOSTCTL ndis51
adopt` each load their own copy of `WKN51.SYS`, run together, and are
released one at a time (design record 0044, section 3.4). The base is
the pinned Windows 2000 RTM image named above. The two miniports are
the system's own: the AMD PCnet adapter (service `PCnet`, `ImagePath`
`System32\DRIVERS\pcntn5m.sys`) and the Realtek RTL8139 adapter
(service `rtl8139`, `System32\DRIVERS\RTL8139.SYS`), each on its own
QEMU user network (10.0.2.0/24 and 10.0.3.0/24). The native shakedown
read: both adapters took DHCP addresses (10.0.2.15 and 10.0.3.15) and
answered 4 of 4 pings each. The rig printed the SHA-256 of the base,
both stubs, `HOSTCTL.EXE` and each of its guest scripts before the first
boot.

Five boots, one run on one overlay, each boot ending in a restart:

1. Native baseline: both adapters up through their own drivers, DHCP
   and 4 of 4 pings each. `Start` set to 4 for both services.
2. Both services stopped. `HOSTCTL ndis51 adopt PCnet` and `HOSTCTL
   ndis51 adopt rtl8139`, then `HOSTCTL ndis51 version SERVICE 1` for
   both; the two copies listed in `System32\Drivers`, `HOSTCTL ndis51
   inuse` naming both; both `Start` values put back to 3.
3. Both miniports up through their copies (each `ImagePath` naming its
   own `WN` copy), DHCP and 4 of 4 pings each. `HOSTCTL ndis51 release
   PCnet` on the running service refused with nothing changed. `Start`
   set to 4 for `PCnet`.
4. `HOSTCTL ndis51 release PCnet`: its original `ImagePath` restored,
   its four adoption values gone, its copy deleted, the other copy
   untouched, `inuse` naming `rtl8139` only; `rtl8139` still answering
   4 of 4 pings through its copy. `Start` put back for `PCnet` and set
   to 4 for `rtl8139`.
5. `PCnet` running natively again (4 of 4 pings). `HOSTCTL ndis51
   release rtl8139`: no `WN` file left in `System32\Drivers`, `HOSTCTL
   ndis51 inuse` exit 0; `Start` put back for `rtl8139`.

`WkNdis51ReportVersion` stays in each released service's `Parameters`
key, as `docs/using/ndis.md` says. Whether the stub reported 5.1 to the
two in-box miniports is not read: neither asks for the version.

| Item | Result |
|---|---|
| Job id | `ndis51copy-full2-w2k-rtm` |
| Base image SHA-256 | `84c23f8def5e8737c678e4d8372f09096ad87aef3cadb377cde098d29479d4fd` |
| `HOSTCTL.EXE` SHA-256 | `34d5a04392fcb5a91bef9ce2efb3d3729f703dc2327813de655d4853eb07804a` |
| `WKN51.SYS` SHA-256 | `4b36edd90def3c794dc1b8431e56ad29fdcb018ceb9b6a1e70113f7924118834` |
| Copy names (`PCnet`, `rtl8139`) | `WNNCB2EF.SYS`, `WNN3B716.SYS`, each the name the record's formula gives for the service |
| Boot 3: both up and passing traffic; release while running refused | passed (`service is running or starting; stop it first`, exit 1) |
| Boot 4: one released, the other passing traffic through its copy | passed |
| Boot 5: the first native again; after both releases no copy left, `inuse` exit 0 | passed |
| Judge result | PASS |

An earlier run of the same files (`ndis51copy-full1-w2k-rtm`) showed the
same guest results; its judge counted the kept `WkNdis51ReportVersion`
as a leftover adoption value and was corrected to the documented rule.

### Windows 2000 RTM: Setup and the uninstaller stop the miniport (pre-fix kit)

This reading ran on the kit built before the review fixes that followed it
(the single HOSTCTL transaction with its lock, journal and recovery, the
version write inside the disabled interval, the uninstaller's Windows 2000 gate and the
`WKN51K.SYS` deletion below), so it shows the first form of the
disable, adopt, enable sequence only; the same legs are read again on the
kit that carries the fixes. The kit's `SETUP.EXE` has SHA-256
`3bdddf7d8b48e8fcbff0411c4c789144a96e28ee2df512c467cc69cd1b9a2ca9`,
`DESKTOP/SETUP.EXE` `0b258b5e892d7f452397647e035888a4bdfdce3529a7f6dfd93bf915b853ea8f`
and `HOST/HOSTCTL.EXE` `1e425ee55d60127942ad111a219496eab15f913a921f78b53f6c07faec992f3f`.
The guest is Windows 2000 RTM under QEMU with two emulated PCnet adapters of
one service (`PCnet`, `pcntn5m.sys`), both up and answering four of four
pings.

- **Setup `/S /NDIS /NDIS51=PCnet`:** exit 0 in 2 seconds. The service was
  adopted (its `ImagePath` named one `WN` copy of the stub, and
  `Parameters` held `WkNdis51OriginalImagePath`, `WkNdis51Image`,
  `WkNdis51StubCopy` and `WkNdis51StubCopyId`, with no
  `WkNdis51Disabled` left). Both adapters came back with addresses and
  answered four of four pings, `ndis51 inuse` exited 1 naming `PCnet`, and
  one copy was in `System32\Drivers`. The two adapters re-obtained their
  leases within 2 to 3 seconds (the clock has a resolution of one second),
  which bounds the network drop.
- **Uninstall `/S`:** exit 0 in 2 seconds; `ImagePath` was back to
  `pcntn5m.sys` with its original type (`REG_EXPAND_SZ`), `Parameters` was
  empty, no `WN` copy remained, both adapters were up and again re-obtained
  their leases within 2 to 3 seconds.
- **Defect found:** the uninstaller removed `WKN51.SYS` and `WKN51U.SYS` but
  left `WKN51K.SYS`, which the kit had placed (the `Ndis51K` mark is written
  at install). The deletion read the `Ndis51K` value after the uninstaller
  had deleted the kit's records, so it never saw 1; the next Setup then
  refused with exit code 2 because a stub was already in the Drivers folder.
  The uninstaller now reads the mark before it deletes the records
  (`Ndis51KPlaced`), and an installer check and an altered copy that
  restores the late read pin it. The same order was in the version this
  branch started from.
- **Not read:** an adapter the user had disabled before Setup (the leg could
  not run because of the leftover stub above), a vetoed disable and a service
  that does not stop within 15 seconds (neither happened; both stopped within
  2 to 3 seconds and the rig cannot force them). A rerun of the same kit
  for the user-disabled leg (`ndis51copy-setupstop-w2k-rtm-r2`) did not
  read it either: Setup exited 2 in 1 second before installing anything.
  The rig runs the uninstaller in place (`UNINST.EXE /S _?=` the kit
  folder), where it cannot delete itself, so `UNINST.EXE` stayed in the
  `WINWDM` folder and Setup refused a folder that is not empty ("The
  WINWDM folder is already in use", exit 2 under `/S`); the second
  uninstall then found no kit and exited 2. This is the rig, not the kit:
  the uninstaller started from Add/Remove Programs runs from a temporary
  copy and removes the folder. The rig now deletes the leftover
  `UNINST.EXE` and the folder before that leg.
- **Silent Setup and its log:** a `/S` run shows no details page, so the
  step lines could not be read there, and this pre-fix kit wrote no log. The
  current Setup makes a best-effort entry in `WINWDM-Setup.log` in the
  temporary folder for each HOSTCTL call and its result (a file that cannot
  be written is skipped); that log is read on the kit that carries the
  fixes, not on this one.

### Stopping inside an NDIS 5.1 transaction (host cases)

The host cases `ndis51CrashInjection` and `ndis51CrashRollbackFailed` in
`hostctl_test.c` run `HcNdis51Transact` over the real adoption core and one
fake world: the service values, the stub copy files, the journal, the
uninstall record, the version and the device record. A shared counter
numbers every state-changing step (each registry write, copy, removal,
journal write or delete, record write, version write, disable and enable).
A case lets the first K steps take effect and freezes the world, which is
what a stopped process leaves, then runs `transact recover` and checks four
things: the service is the original or the complete adoption and never
partial; the adapter was enabled only while the binding was resolved; the
journal is empty after exit 0 and kept after exit 4; and a second recovery
changes nothing. For an adoption the version and the uninstall record must
belong to a complete adoption. The scenarios are an adoption with a
version, an adoption without one, a release of a service adopted through
each kind of stub, and a stop inside the recovery itself. A failed rollback
must give exit 4 with the journal and the device record kept, and an
interrupted adoption on Windows XP or Server 2003 must not be completed
when the service is not confirmed stopped.

At `7971776b`, before the fixes, 228 checks failed:

- a stop while the journal was written before its service value or while it
  was cleared left op, level and phase values that recovery never removed
  (steps 1 to 3 and the last three of an adoption, and of a release);
- a stop between the first copy or registry write and the last
  (steps 7 to 11 of each scenario) left a partial binding that recovery
  enabled and cleared, with the copy file left; for a release, the journal
  was reconciled without reading the service;
- a failed rollback exited 4 in the case but the adapter was enabled over a
  half-restored service, and the wrapper in `hostctl.c` mapped the core's
  rollback failure to exit 1;
- the interrupted adoption on a running service on Windows XP completed;
- the standalone `devices enable` did not check the journal.

The reviewers' claims that recovery accepts a partial binding and that an
unresolved binding can be enabled are therefore both read as true; the
orphan journal values were found by the cases and by neither review. The same cases pass on the fixed code, with the transaction cases
for `transact uninstall` and the removal marker added.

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
  fallback for opening the original driver (sections 20 and 22) still
  owed; the Windows 2000 two-miniport check is recorded above, in "Windows
  2000 RTM: two miniports through their own stub copies". Still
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

### Kit7 adopted-boot readings (record 0082)

**Superseded; not acceptance evidence.** The harness that judged the kit7
runs ran its evidence and network batches more than once in a phase without
clearing the previous run's completion mark, and left an older registry
export in place when a key was gone, so a wait could return on an earlier
run's mark and a check could read an earlier export. Kit7 is also not the kit
under test any more. The kit8 to kit10 readings below, judged by the
corrected harness, replace these rows; they are kept for the record.

Kit7 is the unsigned test kit built from commit 0a84f735 (zip SHA-256
0405f86d104e18574b92b66fa3b03297a1c8f8add4451dfaa6d35c0f4265790c). Each
reading is a GUI install of the kit with the NDIS 5.1 supplement and its WPA
box, adoption of the fixture adapter, a restart, and a reading of the routed
miniport at 5.1 and again at 5.0 after HOSTCTL sets the per-adapter value,
with a native PCnet adapter pinging beside it. Every check of the harness
passed in the retained run of each system; no rerun was needed for a Setup or
driver reason.

| System | Job | Checks | SUMMARY.json SHA-256 |
| --- | --- | --- | --- |
| 98 Second Edition | w98se-k7-1 | 38 of 38 | 27352dbd69b491984e54fb7e4c3ddbbd3b685c6b2ae32834979f2a2e51c28541 |
| Me | me-k7-r4 | 39 of 39 | e744fa9a462c5bf9b2f77abcafc46db9b3c7fa4a2546620c2d189ef238b4dc65 |
| 2000 | w2000-k7-1 | 34 of 34 | d2ebcb298c5d53efc671bd83a00642b61bf67c4daaa78980652cf6575a6b7072 |

On 98 SE and Me the already adopted instance now boots to the desktop: the
stub reads the original image from the PE-loader companion (record 0082);
the earlier ZwCreateFile and IFSMgr reads at DriverEntry did not return. On
2000 the machine-wide reporting level is kept in the SYSTEM hive, which the
stub can read when it loads (a SOFTWARE-hive value was not found there in the
earlier readings). Me runs r1 to r3 lost typed keys in the Run box
or failed on a harness path (a screenshot name); r4 is the clean reading.
xHCI98 (docs/contributing/design/08-build-flavours-and-the-log-channel.md,
xHCI98 044021d01): it removed its kernel file log sink, whose ZwCreateFile and
ZwWriteFile calls rest on the same boot-path tier.

Windows 2000 maintenance (job w2000-maint-k7-r4, 43 of 43 checks,
SUMMARY.json SHA-256 16d9b704e2ae4dd3bc3d5ac11bc4d91d85fd434d5641339593cd8d5c651cd64c):
after the install and the 5.1 and 5.0 readings, a second fixture service
(WKMAINT) was installed through Have Disk on another USB port and Setup was
run again as `SETUP.EXE /S /NDIS /NDISLEVEL=5.1 /NDIS51=WKMAINT`. Setup
exited 2 and left WKMAINT unadopted with the recorded service still
WKWLTEST. That is the designed rule: the kit's uninstaller releases one
recorded service, so a second adoption is refused while one service is recorded (the kit was
not removed and retried in this reading). Setup run again with
`/NDIS51=WKWLTEST`, the service it already records and has adopted, exited 0
without a further adoption: it returns before the one-service check.
Earlier maintenance jobs (w2000-maint-k7-1, w2000-maint-k7-r2 and
w2000-maint-k7-r3) failed in the harness (a wizard not cancelled, then the old
exit 0 expectation) and are not acceptance evidence.

### Harness corrections before the kit8 readings

The scratch harness (`ww51rig.py`) was corrected in four ways before the
readings below were taken; each correction came from a failed run whose
evidence showed the harness, not the kit, at fault.

- Every batch run carries its own token, and the harness waits for
  `DONE <token>` in that batch's mark; any older export of a key is deleted
  before `regedit /e` writes the new one, and on 98 SE and Me the export is
  started with `start /w`. xHCI98 (docs/contributing/runs/run-23.md, the
  `IMOD98.BAT` defects) hit the same stale export and fixed it the same way:
  delete the old export, then wait for regedit.
- A guest `del` of a file that is not there printed "File not found", and
  98 SE then left the batch's console open ("Finished - SETUP51"), so the
  desktop check before Start, Run failed (w98se-k8-r2). Each `del` is now
  guarded by `if exist`, and a finished console in front is closed.
- On 2000 the maintenance Setup clears the recorded adapter's per-adapter
  override when it saves the level (`SaveNdis51Report`), as designed; the
  harness now requires that, and sets an override again before the release
  reading (w2000-maint-k8-r2 and -r3 had expected the old override).
- The uninstall reading now reads the uninstall record from its own export
  (before, it read an export that phase never wrote), and a new phase after
  the uninstaller's restart requires every `WKN51*` file to be gone.

Every leg ran on box 2 (WHPX). Box 3, which runs QEMU under TCG only, never
passed this harness, so its legs are not used.

### Kit8 readings (record 0082)

Kit8 is the unsigned test kit built from commit 2b5a8a11 (zip SHA-256
90da6a7614da7be96ab9c874b790072bc3cf939aa97e4a93aa6ab41c1fc85ccc). Each
reading is the kit7 reading above plus the level stages: HOSTCTL release
and readoption, the machine value deleted, Setup maintenance to 5.1 and to
5.0, and the uninstall.

| System | Job | Checks | SUMMARY.json SHA-256 |
| --- | --- | --- | --- |
| 98 Second Edition | w98se-k8-r4 | 84 of 84 | 3d0b472fa9f85d05de0bf157f4eee79ad741042220cd182abab53712c3f85869 |
| Me | me-k8-r4 | 85 of 85 | 6bdd525b538c698564f167f91744c371e1fa12e5828f52346fd1bf6815b9aab3 |
| 2000, with maintenance | w2000-maint-k8-r4 | 87 of 87 | ab2bf05c795cd1f255e2a889e2a452a07f808fa666b51d0920dd709440fba564 |

The Windows 2000 move from the tagged kit 1.2 (w2000-up-k8-r3 and -r4)
found a defect in both kits. Kit 1.2 is installed with 5.1 recorded on the
service; this kit's Setup refuses to maintain it (exit 2, nothing changed);
1.2's own uninstaller removes it. After that uninstall, and after a restart,
`WKN51K.SYS` was still in `System32\Drivers` (`WKN51.SYS` and `WKN51U.SYS`
were gone), and this kit's Setup then refused the NDIS layer with exit 2,
since it never places a stub over a file already there. The cause is in the
uninstaller of both kits: it read the `Ndis51K` mark after deleting the
kit's record, so the mark always read absent and the KMDF stub was never
deleted (kit 1.2's `desktop.nsi` deletes the record at line 2059 and reads
the mark at line 2105). Commit fc12c2d3 reads the mark first, and adds
`HOSTCTL ndis51 oldstub`, through which Setup deletes only kit 1.2's exact
`WKN51K.SYS` (57344 bytes, SHA-256
e367b08b1a4ed5c85ea6860b54ba83c2aea480b4f364582cdb322e42533ccf24) before it
places its own (design record 0044; the v1.3 page `docs/using/ndis.md`, removed in v1.4 (record 0172)).
xHCI98 (read-only check): its installer, `xhciinst/inst_core.c`, is a C
program, not an NSIS script, and orders its uninstall by device and service
rank (`inst_remove_rank`); a read of a record after deleting it has no
counterpart there.

### Kit9 and kit10 readings (record 0082)

Kit9 is built from commit fc12c2d3 (zip SHA-256
300a09222d69a485b2dca1945992ea2d50a8b1d8d9db40e074f6169235ca49a8) and kit10
from 04758a77 (zip SHA-256
5748bbd4d9430a056d63d875d17826e8c3a9b42e675a9071bd2edda87722d92b). The two
kits differ in one Setup log message (the leftover check's exit 1) and in host
tests; every other image differs only in its PE time stamp. Each reading adds
a phase after the uninstaller's restart that requires every `WKN51*` file and
the kit's record to be gone.

| System | Kit | Job | Checks | SUMMARY.json SHA-256 |
| --- | --- | --- | --- | --- |
| 98 Second Edition | kit10 | w98se-k10-1 | 87 of 87 | 8b370f390e0909a950f9117fe2762832b35727daa8f6037dfb4df484ccee6763 |
| 98 Second Edition | kit9 | w98se-k9-1 | 87 of 87 | 92de0b79a67a4b9fede7ac0bee0068ff1b284e8f1552c2d3123b2e2c66e07499 |
| Me | kit9 | me-k9-1 | 88 of 88 | 8b4a4cf246d363915c7bd9fd84b8e33509a20746297c6cc09887e41c5630037b |
| 2000, from kit 1.2 | kit10 | w2000-up-k10-r2 | 35 of 35 | 253285749ec36d2db27ae90bbd3f88e347e9a41a89b6271235a8db7d4c0196dd |
| 2000, with maintenance | kit9 | w2000-maint-k9-1 | 87 passed, then a stop (below) | 9540c5662630c34603d42a4abe06c81b0df67582bc78fc458e758e69f8083a31 |

The move from kit 1.2 now completes: after 1.2's uninstall and a restart
only 1.2's `WKN51K.SYS` is left, this kit's Setup replaces it (exit 0) and
places all three stubs, and after a restart the adopted fixture answers four
pings at 5.0 beside the PCnet adapter. (w2000-up-k9-1 failed only at that last
ping: the harness had left the fixture's device disabled, which the plain
journey's adoption step enables; the harness now enables it.)

**Windows 2000 stops after the kit is removed (w2000-maint-k9-1).** Every
check up to and including the uninstall passed. The uninstaller released the
recorded miniport, which restored the service's `ImagePath` to the fixture's
own Windows XP image, and removed the stubs. At the next start Windows 2000
loaded that image natively and stopped: "STOP: c0000263 {Driver Entry Point
Not Found} The \SystemRoot\System32\DRIVERS\WKWLTEST.SYS device driver could
not locate the entry point NdisGetVersion in driver NDIS.sys" (screenshot
`uninstalled/hardware-timeout.png` of that job, SHA-256
50085899bd22a522f68627069496e9c98652e03f523a6df6d590e7aeda34a0a0). Such a
driver does not merely fail to start. The decision, taken under the
maintainers' delegated rule (not the maintainers' own pick): the uninstaller
keeps the kit (exit 2, nothing removed) while the recorded or any adopted
service's original image cannot load natively on that system, names the
driver, and tells the user to remove its device first. That change is in
commit 3c413f4b, and its readings follow below.

### Kit11 readings (record 0082)

Kit11 is built from commit 3c413f4b (zip SHA-256
dff522a1951eb65f962ae72011ea36b9a66f6ddc8a1c41907eda1ff2483af1ab). It differs
from kit10 in `HOSTCTL.EXE` (`ndis51 native`, and `ndis51 release` refusing on
Windows 2000) and in `DESKTOP\SETUP.EXE` (the uninstaller asks `ndis51 native`
before it removes anything).

| System | Job | Checks | SUMMARY.json SHA-256 |
| --- | --- | --- | --- |
| 98 Second Edition | w98se-k11-1 | 87 of 87 | 35f4b511e04badeb38f8e6cb28fd4a2f8eb5b56d1c4d69b46774bdaf9d601f2d |
| Me | me-k11-1 | 88 of 88 | 97e4fa2c923729ba09a9ccf6dcca8fb8d9ef81fea9554943cb5bb62bd26af202 |
| 2000, from kit 1.2 | w2000-up-k11-1 | 35 of 35 | ad0f3453ecf7f5c35063310a27117d26b03bdf992f59afbf80ff9ac4dcaf7506 |
| 2000, with maintenance | w2000-maint-k11-r3 | 102 of 102 | c6979562a43ae52370e3fc643a4fc08e7328ecbc7820542db82c6f2d59066d3b |

The 98 SE and Me readings are unchanged in count from kit10 and kit9: the
uninstaller's new check is not part of the Windows 9x uninstaller, which never
releases a Net adoption. In the 2000 upgrade reading kit 1.2's Setup
adopts the fixture (`/NDIS51=WKWLTEST`) with its adapter disabled, so kit
1.2's uninstaller releases it while Windows would not load it; this kit's
fresh Setup then adopts it again, and the routed fixture reports 5.0 with
no per-adapter override.

**Windows 2000 with maintenance.** The adopted fixture is a Windows XP
miniport that imports `NdisGetVersion`, which Windows 2000 RTM's `NDIS.SYS`
lacks, and its USB device is present. Read in guest:

- Setup adopted the fixture itself. `HOSTCTL ndis51 release WKWLTEST` was
  refused with the message `kept adopted: WKWLTEST (WKWLTEST.SYS:
  NdisGetVersion in ndis.sys) cannot load on this Windows without the kit`
  (the batch tested only for an exit of 2 or more; the exit 2 itself is read in
  the next item), and the service kept its adoption and its per-adapter
  override (the later check of the stub `ImagePath` is the uninstall's, below).
- Before the uninstall, `HOSTCTL ndis51 native` named the fixture (exit 1),
  `ndis51 release` refused again (exit 2), and the kit's uninstaller ended with
  exit 2 with the kit's record, the service adoption and all three stubs
  (`WKN51.SYS`, `WKN51K.SYS`, `WKN51U.SYS`) still there (screenshot
  `maint50-in/uninstall-refused.png`, SHA-256
  a02867016532db5260e3a569c583ae67e2698eae58ef8d1d279f774fcc718253).
- With the device removed (DevCon `remove`, then unplugged), `ndis51 native`
  exited 0, the uninstaller exited 0 and removed the record, the value and
  every stub; after the restart the service's `ImagePath` was the fixture's
  own `System32\DRIVERS\WKWLTEST.SYS` with no adoption value, Windows 2000
  started normally with no STOP, and the PCnet adapter answered four pings.

The earlier STOP c0000263 did not occur in this reading.

Rig, not product: the first submission (w2000-maint-k11-1) stopped at the
rig's explicit adoption. The rig's adoption batch released the service first,
since Setup may have adopted it; kit11's release now refuses on 2000 for this
fixture, so the adoption that followed answered "service is already adopted"
(the kit worked as designed). The rig now takes the refusal as the reading on
2000 and keeps Setup's adoption (checks `setup_adoption_release_refused`,
`hostctl_release_refused`, `release_refused_changed_nothing`). Its second
submission (w2000-maint-k11-r2, SUMMARY.json SHA-256
a8b5661f4bea338105427f68b979873f3f9152073ea8b3f8f63f1a7c85091150) passed the
refusal, the device removal, the uninstall and the normal start, and failed
four rig expectations only: the per-adapter override that a successful release
would have deleted was still there for the level readings (absent-in_route_1,
absent-in_reported_5_1, absent-out_route_0), and the check of the released
service's `ImagePath` compared the registry export's hex text with a name
(uninstalled_service_released). The rig now deletes the override itself before
the level readings (check `rig_override_cleared`) and decodes the hex value.
The first submission's SUMMARY.json SHA-256 is
c3cd753850452be44ddabed7bd6a491a72f6c20bdcca2b5423795245a580688e. Kit11 files
were not changed between the submissions.

On Windows 2000 the release of the per-adapter override by `HOSTCTL ndis51
release` was read with kit8 (job w2000-maint-k8-r4, before the refusal
existed) and is covered by the host tests since; with this fixture it cannot be
read on 2000 any more, since release is refused while the device is there.
xHCI98 (read-only check): its installer orders removal by device and service
rank in C, and has no counterpart of a native-load check on a released
driver.

### Kit12 readings (record 0082)

Kit12 is built from commit 01991653 (zip SHA-256
19a88ac532ad4b30b5f337373b8495643e94e01d748018e66a0cecc21f13157f; `HOSTCTL.EXE`
SHA-256 bca55d23574e9d0411eee516f796a1a0f60b484dc040937f859c1bbcfdd66a12,
`DESKTOP\SETUP.EXE` SHA-256
15b86f42c653091aa91d9fba14cda29a0c631ab42feaea90f27dc4847a6270e3). Against
kit11 it changes `HOSTCTL.EXE` (`ndis51 native` counts services loaded through
device and class filters and follows dependency imports transitively;
`ndis51 release` keeps a newer vendor binding; `ndis51 oldstub` deletes kit
1.2's `WKN51K.SYS` through its verified handle) and `DESKTOP\SETUP.EXE` (release
and in-use checks before any removal; unique temporary name).

| System | Job | Checks | SUMMARY.json SHA-256 |
| --- | --- | --- | --- |
| 98 Second Edition | w98se-k12-r4 | 87 of 87 | fc8f3199c0d882d7b5f68609c9b3643d3df0a0dfb16ebc1dbc568f02a7138a71 |
| Me | me-k12-r2 | 88 of 88 | e8f1f3ee5a7bbfb72c4b2494f38d6c5ea17c3b8a46019d028cc7696c84fb22d1 |
| 2000, from kit 1.2 | w2000-up-k12-1 | 35 of 35 | 55f3ed327b3da520afa836acf30ad5c362774a07ac85f0ef7cf284b00c95bdab |
| 2000, with maintenance | w2000-maint-k12-r2 | 102 of 102 | 2e56a78ee2465de93d947cacdf9010881a725c107300f7178191a2b943b30173 |
| 2000, kit 1.2 native-check journey | w2000-v12n-k12-r2 | 25 of 25 | 3e188ccc4d91405bcc5df39f14d1a4a026f77167ebfc803ffbd140432e9a562b |

The counts of the four earlier readings equal kit11's. The new journey reads
the documented move from kit 1.2 (record 0044, section 3.4) in a Windows 2000
guest: kit 1.2 adopts WKWLTEST and its adapter is enabled; this kit's
`HOSTCTL.EXE ndis51 native`, run from an unpacked copy of the kit, names the
fixture and exits 1; DevCon removes the device and it is unplugged; the same
command exits 0; kit 1.2's own uninstaller exits 0; the next start is normal
(the service's `ImagePath` is the fixture's own `System32\DRIVERS\WKWLTEST.SYS`,
the PCnet adapter answers pings, and only `WKN51K.SYS` is left); and this kit's
fresh Setup places all three stubs, which exercises the handle delete of
v1.2's `WKN51K.SYS`.

Rig, not product (kit12 files were not changed between submissions):

- w98se-k12-1 and me-k12-1 stopped in the rig: command.com opens a line's
  redirection before it tests the condition, so the rig's `NAME.ERR` mark was
  created empty on 9x and read as an older export that could not be deleted.
  The rig now takes only the text STALE as the mark, and writes the 9x stub
  probes without quotes (command.com does not take them in `if exist`).
- In w2000-v12n-k12-1 (the new journey's first submission, on the third box),
  cmd reported `Program too big to fit in memory` when the rig launched
  `HOSTCTL.EXE` directly from the vvfat medium, and the batch read errorlevel
  0. The listing showed the kit's size (83,968 bytes); the bytes on the medium
  were not compared, and that box's restages removed files from running jobs'
  folders in the same period (below), so the cause is not established. In
  w2000-v12n-k12-r2, the rig copied the 83,968-byte executable from the medium
  to the guest disk and ran it successfully there; the same `HOSTCTL.EXE`
  started from the installed folder works in every other leg, and the kit's
  `SETUP.EXE` starts from the same medium in every leg. The rig now also
  requires HOSTCTL's own success line beside a standalone `NATEXIT=0` line.
- w98se-k12-r2 and w98se-k12-r3 ran on the third box (software emulation).
  A restage of the shared folder removed the medium's INF files from a
  running job's folder there (w2000-maint-k12-1 lost its maintenance INF the
  same way), and the retried boot then showed no PCnet instance before Setup
  although the rig had waited. The rig now reads again, up to ten times 30 s
  apart, before it judges the pre-install PCnet instance; w98se-k12-r4 and
  w2000-maint-k12-r2 ran on the second box and were not restaged while they
  ran.

xHCI98 has no NSIS uninstaller or NDIS adoption path. Its scripts also use unique temporary names.

### Kit13 readings (record 0082)

Kit13 is built from commit 9dc19062 (zip SHA-256
a5253627d76e2a3dfee386b156bb10d666ab9460d943eaf77c900f5f9a411979; `HOSTCTL.EXE`
SHA-256 bdd939567df0cb8d1d1598e60e7527c8b1bf2a3537b2cb671fe0efaf2de067fd,
`DESKTOP\SETUP.EXE` SHA-256
f4a4d9baa97f5ee93af535af84e36f3715b3355c2998ec034b0f71453fffa360, `SETUP.EXE`
SHA-256 853e05125c7770c30a0f0da027527d73b86b6efa2f5474f9eb294b0d9891644a).
Against kit12 it changes `HOSTCTL.EXE` only in what `ndis51 native` reads: a
service whose live `ImagePath` names no stub but whose `Parameters` still hold a
saved `WkNdis51OriginalImagePath` is checked on that saved image (kit 1.2's
uninstaller writes it back over the live value), and registry strings and filter
lists are read as Windows reads them.

| System | Job | Checks | SUMMARY.json SHA-256 |
| --- | --- | --- | --- |
| 98 Second Edition | w98se-k13-2 | 87 of 87 | 84c4d63b5805835cee4740046167d68446bc224fa5fb03a0f09bc1f6b3acea07 |
| Me | me-k13-2 | 88 of 88 | c734e4243270cdfd781da1b272becb5504b2fccb90a4694d778a8541d61bb6c4 |
| 2000, from kit 1.2 | w2000-up-k13-1 | 35 of 35 | 80467be1065914a7cb6f15b53c308d6d6445140e93661345c38425d670843e2d |
| 2000, with maintenance | w2000-maint-k13-2 | 102 of 102 | 20cad6572ae3e3429fde99693b4d3fc7d8f3f0661bede2d675c9024e061ebdec |
| 2000, kit 1.2 native-check journey | w2000-v12n-k13-2 | 25 of 25 | 5f77f86df6908e39cc98dba2d3ed42c47c5c087fc6f40d5a0489960018202d98 |
| 2000, kit 1.2 stale saved values | w2000-v12s-k13-2 | 18 of 18 | a032909acdb2824b1391880f2b806bb88df7fcfe432246b3d24870bedbc0db17 |

The counts of the five earlier readings equal kit12's. The new journey
(`w2000-v12s-k13-2`) reads the case a vendor reinstall leaves behind: kit 1.2
adopts WKWLTEST and its adapter is enabled; the service's live `ImagePath` is
then changed to `System32\DRIVERS\wkvendor.sys`, which names no stub, and the
saved `WkNdis51OriginalImagePath` and `WkNdis51Image` stay in `Parameters`;
this kit's `HOSTCTL.EXE ndis51 native`, run from an unpacked copy of the kit,
names the service with the first import its saved image lacks and exits 1
although the live `ImagePath` is no stub (the check the earlier kits passed in
this state); DevCon removes the device and it is unplugged; the same command
then exits 0. Kit 1.2's uninstaller is not run in this journey.

Unsuccessful submissions (all reruns used the same kit13 files):

- w98se-k13-1 and w2000-v12n-k13-1 ran on the third box (software emulation).
  The first showed no PCnet instance before Setup, as the kit12 runs there did.
  The second timed out waiting for the fresh Setup exit marker within the
  rig's 420 seconds. The log does not establish whether Setup started or why
  the marker was missing; on the second box the same step took 9 seconds, and
  no screen was captured, so a stop inside Setup is not ruled out for that
  run. me-k13-1 and w2000-maint-k13-1 ended in seconds because the second box
  had not yet been given the kit13 folder. All four reran under new ids on the
  second box with the same zip SHA-256 and passed.
- w2000-v12s-k13-1 failed its own precondition check: the rig compared the
  exported `ImagePath`, which is quoted with doubled backslashes, with an
  unquoted single-backslash name. The check was corrected; the product steps
  before it had passed. w2000-v12s-k13-2 passed.
- The rig also changed for this round (not part of the kit): each registry
  export and each stub path now gives an explicit result, the uninstall check
  of the record key also reads its parent key, and the post-removal native
  check needs both a standalone `NATEXIT=0` line and HOSTCTL's success line.
  Since then the evidence reads are stricter again: a guest probe
  (`HOSTCTL probe key` and `probe file`, run from a copy of the kit's
  `HOSTCTL.EXE` that outlives the uninstaller) states the Windows result for
  each exported key (the open result, the value count and the subkey count)
  and for the stub folder, its parent and each stub (the attributes or the
  error). An export or stub counts as absent only on the documented absence
  result (a key: open result 2; a file: error 2; the Windows 98 SE and Me stub
  folder: error 2 or 3 beside a parent that is read as a folder), and an
  export that holds fewer values or subkeys than the probe found is refused as
  partial. The kit13 readings above were taken before this probe existed; they
  were read with the earlier checks.

### Kit15 readings (record 0082)

Kit15 is built from commit 89964a5f (zip SHA-256
128588bd6fdf5e0a68d71effc152f237a877ebd574683fa920d70e83eb8f2682; `HOSTCTL.EXE`
SHA-256 5b0d7b7619ee501d19bf7506324480e40a14cde2380b1e05340d2e6c3d7e8672,
`DESKTOP\SETUP.EXE` SHA-256
2c798ad5c395e50d1a56ced3c72b0b212c96bee473771c89eb61dd373824e172, `SETUP.EXE`
SHA-256 2d47d10ea8e3666639486bb263764ff15e4e17024ab8ea2b960c44f840478892).
Kit15 reads the kernel's `BOOTVID.DLL` beside the kernel in `System32`. In the
Windows 2000 native-check journeys, HOSTCTL named the fixture's missing
`NdisGetVersion` import and exited 1, then printed its success line and exited
0 after the device was removed.

| System | Job | Checks | SUMMARY.json SHA-256 |
| --- | --- | --- | --- |
| 98 Second Edition | w98se-k15-1 | 87 of 87 | 656a11be9f74e1ec3d5364fc8be052483065726795d1e0675be0381a7bf77015 |
| Me | me-k15-1 | 88 of 88 | fa0f8e3e539d3c1965edcb902b0b1f88bb3eb5123fda7df9a18130f57f3ae283 |
| 2000, from kit 1.2 | w2000-up-k15-1 | 35 of 35 | adf64a586db21d1e0845073da90533efa4cd6ed65bcd900a9408839828815083 |
| 2000, with maintenance | w2000-maint-k15-1 | 102 of 102 | ce1b6b31abf595fdb2af17d21340f2e8cda86074423dadbaff4ec1a044c1fc1f |
| 2000, kit 1.2 native-check journey | w2000-v12n-k15-1 | 25 of 25 | 097c8e0a0e1dc1135c9ccec7560e332527f4cb7b4e0ac00b16e8bd77c2e851a2 |
| 2000, kit 1.2 native-check journey, third box | w2000-v12n-k15-b3 | 25 of 25 | 7c3690848b1b1a6b76e98cf00c3a42e9a2581ae5fa0745ab191ebf54de5ce5e3 |
| 2000, kit 1.2 stale saved values | w2000-v12s-k15-1 | 18 of 18 | 776aca10280ed1f957b4bfa8570025490dd70bd7021ea436f1469d7645f8c7c3 |

Every job ran once, with the same zip SHA-256 given to the rig, and passed with
exit 0; no job was rerun. The 98 SE leg ran on the second box (on the third box
the 98 SE guest showed no PCnet instance before Setup in the kit12 and kit13
runs; the cause is not established); the 2000 native-check
journey also ran once on the third box and gave the same 25 checks.
The counts equal kit13's.

xHCI98: not affected; it has no NSIS uninstaller or NDIS adoption path.

### Loaded-module list readings (record 0044)

Before the native-load check was changed to the next-start rules of record
0044, section 3.4, a diagnostic program (not part of any kit; SHA-256
9565b9f828113ef24e254b66b59acf3c9f3e2c291d2cb3439d90b3f426de171b) printed,
on stock guests with no kit installed, every entry of
`NtQuerySystemInformation` class 11 (`InitOrderIndex`, `LoadOrderIndex`,
`OffsetToFileName`, `FullPathName`), every `Start` 0 and 1 service with its
`Group`, `Tag` and `ImagePath`, the group order, `boot.ini` and the 8.3 names
of the Windows folders.

| System | Base SHA-256 | Job | Entries | DIAG.TXT SHA-256 | SUMMARY.json SHA-256 |
| --- | --- | --- | --- | --- | --- |
| 2000 RTM (5.0.2195) | 84c23f8def5e8737c678e4d8372f09096ad87aef3cadb377cde098d29479d4fd | diag-rtm-1 | 74 | 2b79998fbf50ffaeaa08a88d58b314f0e1347541f53d7a8cdcc420b6790378b5 | 508d242124fee450ea49dc9e053b5df03d642aba2160efc68ed93155a97de302 |
| 2000 Service Pack 4 | 6c77e4f02bcdd251b25f2551646a62a5db8cd6f0b6173b15f29838037ccf32df | diag-sp4-2 | 76 | b3f1ffb5882aa11dac56b7d568e8b8aac06bcebe2d34c9a2740043b203c27971 | 7e4547ba41666fd9e96560f771ae9cf8a6b5720e9e7f10f2016fd288583ec8fa |

Both systems show the same forms. Entry 0 is `\WINNT\System32\ntoskrnl.exe`
and entry 1 `\WINNT\System32\hal.dll`. The modules the boot drivers import
(`BOOTVID.DLL`, `PCIIDEX.SYS`, `WMILIB.SYS`, `CLASSPNP.SYS`) are paths from the
root of the boot partition without a drive. Each boot-start driver is a bare
file name, the file part of its service's `ImagePath` (`pci.sys`, `dmio.sys`)
or `<service>.sys` for a service with no `ImagePath` (`NDIS.sys`,
`MountMgr.sys`, `KSecDD.sys`, `Mup.sys`). The boot file system driver,
`Ntfs.sys`, is also a bare name, although its service does not start at boot
(`Start` is not 0 or 1 in either dump): the boot loader loads it as the boot
file system, from its service's `ImagePath` or `System32\Drivers\<service>.sys`.
Every module loaded after the boot
loader is `\SystemRoot\...` (`USBD.SYS` among them), except `win32k.sys`,
which is `\??\C:\WINNT\system32\win32k.sys`. All of these have
`InitOrderIndex` 0. The last entry, `\WINNT\system32\ntdll.dll`, has
`InitOrderIndex` equal to its index: it is the appended second list. The
Windows folders have no 8.3 alias. The first Service Pack 4 job (diag-sp4-1)
stopped before the program ran, at the harness's check for an 800 by 600
desktop (that base runs at 1024 by 768 and opens an AutoPlay window); diag-sp4-2
sent the keys without screen checks.

xHCI98: not affected; it has no native-load check.

### Native-check journeys on the previous check (before-proof)

Kit17 (commit ac193940, zip SHA-256
b7e03f09248de161206a0e58fe15be21cc31137826891aa46d266017fe15d059) places a
bare boot module only through a `Start` 0 service. On stock Windows 2000, whose
boot file system driver `Ntfs.sys` is a bare name that no `Start` 0 service
claims, the check therefore exits 2 for every adopted driver, as the loaded-module
readings predict.

| Job | Result | Log SHA-256 |
| --- | --- | --- |
| w2000-v12n-k17-2 | failed at v12n_native_names_fixture: `ndis51 native: WKWLTEST: cannot read the imports of WKWLTEST.SYS against the system's modules` | eae382a41c7aa20dbb9e1c38e5eebac5a2bd54f1c3e56d68314d4938ef882df3 |
| w2000-v12s-k17-2 | rig error at v12s_native_names_stale_service: the rig could not copy `HOSTCTL.EXE` from the kit medium; the attempted invocation returned 9009; no native-check reading. | 9b3b1e5c8e017b83b1bfb2545b8ea69c422ee87bd0301d4e5963d31a6dd6742c |
| w2000-maint-k17-2 | failed at setup_adoption_release_refused: `release refused: could not establish native-load state` | 83d41310d04e9f22f08f57b4364bf7ea7fab40d30773fbb8d8714c5ee9696cf1 |
| w2000-up-k17-2 | rig error after the fixture swap (a rig file check read a file the rig's medium no longer held); no reading of the check | cbc85ae61b048877afbde1bddcc5cced65b2743c3c5dfdfbcf36d410c1b882bc |

xHCI98: not affected; it has no native-load check.

### Native-check journeys on the boot file system placement (kit18)

Kit18 (commit 61d04ff1, zip SHA-256
a9d570918e8ce34fae5edd5c8447646bec540b27129fef084360a06cf2283732) places the
bare boot file system driver `Ntfs.sys` through its service whatever its
`Start`. On stock Windows 2000 each journey ran once and passed with exit 0. In the three native-check journeys (v12n, v12s and the one with maintenance),
HOSTCTL named the fixture's missing `NdisGetVersion` import and exited 1, then
printed its success line and exited 0 after the device was removed; with
maintenance, `ndis51 release` and the uninstaller also refused the same driver
with exit 2 before the device was removed. The upgrade journey runs no native
check.

| Job | Checks | Log SHA-256 |
| --- | --- | --- |
| w2000-v12n-k18-1 (kit 1.2 native-check journey) | 25 of 25 | 728d29af0843c250a395c3fed173002e02ed6f56c53f625d6549490120fd295a |
| w2000-v12s-k18-1 (kit 1.2 stale saved values) | 18 of 18 | 967ea5e72ef0e43ea099a50ca19c616715113c0a848b8d63fc6b33b05f6064d1 |
| w2000-up-k18-1 (upgrade from kit 1.2) | 35 of 35 | e5b39fac30f90e5e31af93d48545f92a4d55662fdb08c6469ccb576ab56bf771 |
| w2000-maint-k18-1 (with maintenance) | 102 of 102 | 39d9e0c4547e9b402671c133a7d6e946c1a1b19952c099e5f62a682660af0099 |

xHCI98: not affected; it has no native-load check.
