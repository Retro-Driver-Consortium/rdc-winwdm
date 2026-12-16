# 0002 - Windows 95 OSR2 loses 8000-byte pings before replug

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, accepted limit. The VIP fragment allocation failures were observed. The reason for the zero returns is not determined. The virtual NDIS interrupt of [record 0091](../design/0091-windows-95-receive-through-ndis-interrupt.md) did not remove the loss in the mixed delivery that was read. The maintainers accepted the single pre-replug timeout in the normal-build rerun as a known limitation for release 1. See the [maintainer decision](../roadmap.md#decided); removed with networking in v1.4 (record 0172).

## On what

Windows 95 OSR2 (4.00.950B) on QEMU, with the emulated `usb-net`
device (0525:a4a2) served by the hosted CDC-ECM miniport through
`WKNDIS95.SYS` and the guest's own NDIS and TCP/IP.

## What was observed

The single normal-build emulator rerun `wwrel4-w95-usbnet-r-1`
received 99 of 100 replies to the pre-replug 8000-byte pings. It
received every reply to the smaller pre-replug pings and the 100
32-byte pings after replug. The 8000-byte burst after replug remains
unread. Diagnostic builds recorded one or two pre-replug timeouts
per run. In the build 5 run, all six reply fragments for the timed-out
request reached the native NDIS indication boundary in order. The
trace ended there. See the [Windows 95 OSR2 reading and evidence](../testing/ndis-final-round-readings.md#windows-95-osr2-62-r-63-r-67).

## VIP fragment allocations

The Windows 95 OSR2 guest (4.00.950B) used `VIP.386` with SHA-256
`bf13192b7f72916f63aaad42510ae63d685576417cea43b567cc6e853530070c`
and `NDIS.VXD` with SHA-256
`fee533e48213d50adbec074c8ee75bb9784ac964cd1f5de0372b4d468dd347b2`.

From the OSR2 `VIP.386` LE objects, disassemble the call at object:offset
`1:522c` and follow it to `1:b93e` (`vxdcall 0040800Dh`). The Windows
95 DDK's `INC32/IFSMGR.INC` (SHA-256
`b3d407c7a85e858fb6193385ca4d9a06f52728f55d16608ee885396abd4dba40`)
identifies `IFSMgr_GetHeap` as the net heap allocator and documents a
zero return on failure. Read EAX at `1:5231` after the call and check
the branch to the failure path at `1:53a4`. The DDK archive is recorded
in [legal provenance](../legal-provenance.md#ndis).

In the single QEMU emulator reading `w95kd-kd-1`, the QEMU gdbstub
trace of the first ten 8000-byte requests reached `1:53a4` twice,
both for request 2. In the single context-traced emulator reading
`w95kd-ctx-usb-1`, the capture (`usbnet.pcap`) contained all six
reply fragments and the trace (`vip-trace.jsonl`) recorded the
allocation return for each. EAX was zero for fragments 3 and 4
(payload offsets 2960 and 4440 bytes). VIP kept the other four
fragments and the incomplete reassembly expired. The trace counted
600 allocation returns over 100 requests and only those two zero
returns. The trace used `rsptrace.py`, SHA-256
`954190f677e3f66cad17eb6419b7f45448b747ed8718a062e92311c9bc3c989d`.

The context trace recorded the native receive return chain through
NDIS offsets `1:8ed9` and `1:4d43`, the translator, and NDIS timer
dispatch returns at `1:87b6` and `1:8624`. The inbox PCnet control
`w95kd-ctx-pcnet-1`, a single emulator reading, recorded a deferred-IRQ
return at NDIS `1:674f` in the echo send path, no zero allocation
returns and 100/100 replies. The address sequence in the USB run
showed reused chunks. The PCnet run drew from fresh contiguous heap
space. The evidence shows why the datagram was incomplete. The
explanation that the timer context restricted heap growth or spare
refill is inferred. [Record 0061](../design/0061-windows-95-receive-batches.md)
proposes a reading with smaller batches.

## The interrupt delivery attempt

[Record 0091](../design/0091-windows-95-receive-through-ndis-interrupt.md)
added a virtual NDIS interrupt (`NdisMRegisterInterrupt`, drain in the
interrupt handler, 5 ms watchdog and the record 0061 timer path as
fallback). The path is now superseded and inactive: it is compiled out
of drivers and the translator is back on the timer path. The final
interrupt build (`WKNDIS95.SYS` SHA-256
`44d8b25f69e8bcbc71665bd5328a674c12e5389248ce77cae79751f024b58743`,
`WINWDM.386` `b3503647...2d80`, `WKNDIS.SYS` `15377b1d...afe4`) was
read in two single emulator readings on Windows 95 OSR2:

- `wwi-w95net-w95-usbnet-7`, untraced, 21 of 23 checks. 99 of 100
  replies in the pre-replug 8000-byte burst (request 2 lost) and 99 of
  100 after replug (request 1 lost).
- `wwi-w95net-w95-usbnet-ctx-8-rq`, with the VIP tracer, 21 of 25 checks.
  The same two losses (99 of 100 in each burst). The pre-replug tracer
  stopped ("VIP tracer failed"), so the pre-replug allocation count is
  unavailable. After replug, one request had two zero `IFSMgr_GetHeap`
  returns.

The earlier interrupt build (`ac2c0188`, `WKNDIS95.SYS` SHA-256
`17c15d8e2c5962c17f780b90b2122d553d949794a155d2da2d70fb487f28e6f5`)
gave in `wwi-w95net-w95-usbnet-ctx-5` 99 of 100 in each burst
(request 2 lost before replug and 1 after) and one request with a zero
return in 100 before replug; in `ctx-5` both zero returns came
through the timer dispatch. The loss was not cured by these builds,
but the readings do not show that the miniport's interrupt handler
ever ran. In `ctx-8-rq` the delivery was mixed: the stacks captured
for its four post-replug datagrams show eight fragments through the
deferred interrupt dispatch and sixteen through the timer dispatch,
and both of its zero returns came through the deferred dispatch, in
one datagram. So a zero return also occurs on that delivery context,
and mixed delivery still lost a reply; ISR invocation and the order of the hooks on the shared line
were not observed, and the experiment shows no more. The reason for
the zero returns stays undetermined, and the comparison of zero
returns before replug is open. The limit stays as accepted.

The interrupt-enabled build also raised the average round trip at each of the four payload sizes from the
timer-only 0.2, 0.5, 0.4 and 2.6 ms (32, 982, 1472 and 8000 bytes,
`ctx-2`) to about 10.6, 10.5, 10.6 and 12.1 ms (`-7`), so the
interrupt path is disabled.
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
The loss of one 8000-byte reply is thus seen on Windows 95 retail as
well.
The Windows 98 SE regression run of record 0091 is owed: no Windows 98
SE `usb-net` rig exists. Against the base both `WINWDM.386` and
`WKNDIS.SYS` changed (the loader's IRQ query, `WkIrqConnected`,
`WkPnpQueryControllerIrqs`, the larger host table). On 98 SE the only
new code that runs is the loader's extra export lookup and a pointer
store.

## Sends completed when the host has its copy (record 0125)

[Record 0125](../design/0125-windows-95-sends-done-when-copied.md)
changed `WKNDIS95.SYS` to complete each send to the system once the
host holds its copy, which ended the loss of every 8000-byte reply on
route A's NDIS 6 PCI path (`docs/testing/ndis6-pci.md`). On this
issue's route the same rig (`usb-net`, `rdcutnet.sys`) was read, single
emulator readings on the second machine, with `WINWDM.386`
`681eaa5186c2129cd0e3c8cdaf2c41e3368fdcbcf81d1118c9fb54ff741141ff`
and `WKNDIS.SYS`
`78976d8f7149c7df5819342915471078a04e6d8e453e2e86c634fde8f54f4b2f`
(v1.3 `b22fc4c7`):

- v1.3's `WKNDIS95.SYS`
  (`c04743b5b4bcaadac8e475413e837e548abdf6e7356a43f40336376f16bdb8dc`):
  OSR2 `w95big-base-w95osr2-usb-1` and retail
  `w95big-base-w95rtm-usb-1` each answered 99 of 100 8000-byte pings,
  request 2 lost, as before (results
  `c60a03c061d876e88a4f22f81fbd7e73c5b8c17f96b04d2b47d6125545bbb972`
  and
  `40a4d49047aa1c23a18f2e211aad299052010c1a078cc97145a97c260d6acab4`).
- Record 0125's `WKNDIS95.SYS`
  (`38186067f490ff748d4a1648b382fc16aabeb66e323e15a80258cab0e25ae662`):
  OSR2 `w95big-fin-w95osr2-usb-3` answered 99 of 100, request 99 lost
  (result
  `dd11bdefe681c8581a0b5d19302bfdf0e5b500814b86e326231a49cd877d0172`);
  retail `w95big-fin-w95rtm-usb-3` answered 100 of 100 (result
  `d9e5fa11cfeaf861d5c4fa9b8981ad4901d5df9d5937c009c70896a637f23bc2`).
  An earlier form of the change lost request 93 on OSR2 and request 96
  on retail, one in 100 each.

So request 2's loss did not recur in the four readings with the change
(two with each form), and a single later loss did in three of them: the loss on this route is
not the order that record 0125 removes, or not only it, and this issue
stays open as an accepted limit. The pings after the unplug and plug
were not read in either baseline: the rig's post-plug batch file did
not finish within 1800 s. In both retail readings with the change they
were not read either, at an earlier stage: the rig's binding probe did
not answer within 120 s. OSR2 with the change read 100 of 100 32-byte
pings after the plug in both readings (jobs `w95big-fix-w95osr2-usb-1`
and `w95big-fin-w95osr2-usb-3`). Where the others stopped is read in the
next section.

## The pings after the plug not read: the rig's typed commands

The rig starts each batch file after the plug by keys (Start, Run, the
command). Its screens at the stop (the last screen of each reading, at
the timeout) show the rig's command lost, or its batch file still running
when the rig's bound ran out:

- `w95big-base-w95osr2-usb-1`: the binding probe had answered; at the
  timeout the Recycle Bin was open and no Run box, as when the Start
  menu does not open and the keys of `B:\POST.BAT` reach the desktop;
  `POST.BAT` wrote nothing to the floppy.
- `w95big-base-w95rtm-usb-1`: the binding probe had answered; at the
  timeout the Run box was open with the probe's earlier command in it,
  as when the box opens after the keys of `POST.BAT` were typed;
  `POST.BAT` wrote nothing to the floppy.
- `w95big-fix-w95rtm-usb-1` and `w95big-fin-w95rtm-usb-3`: in each the
  probe was typed 11 s after the plug and ran: its window was open, its
  registry export written, its ping not yet ended (no output file), when
  the rig's 120 s bound, counted from the typing, ran out. Why the ping
  had not ended is not read. The rig below settles 30 s after the plug
  before it types the probe; in every retail reading with it the probe
  answered.

The rig of rdc-usb-windows as it stood (`tests/guests/wkndis`, commit
`7d9e500af`), which already settled before the probe and typed the probe
again when no output showed, typed `POST.BAT` once and then waited
1800 s for its end. Read with it on the images of v1.3 `45ac2d9f`
(`WINWDM.386`
`8270b635704c7ee48c5824287b484765c4faffd109d1d9310fcc2a9a445b211c`,
`WKNDIS.SYS`
`522f9e604fe799ed689753f644c5fa73562ea2da093994ff834ce6bde4c5f1a3`,
`WKNDIS95.SYS`
`38186067f490ff748d4a1648b382fc16aabeb66e323e15a80258cab0e25ae662`,
`WKNDIS95.INF`
`70d97d131473a7a350da7fb73b6bda59ddf55029204cfe8ff3e7f0b7a1410ab9`,
`rdcuxhci.sys`
`73f0191af20d51806b17b4fe0a01b17c293e65fc8d1f67a29dd727f900665ae4`,
`rdcutnet.sys`
`78766c39358c966e0d6a65420be0d8582a13dd794b25ae62591fdcc58774afa2`;
single emulator readings), OSR2 `w95replug-cur-w95osr2-usb-1` read 100
of 100 32-byte pings after the plug (result
`3ea091b1db8b24ccd747080f362093eb16b25f0aefac9cef94c299e9ffcbc331`);
retail `w95replug-cur-w95rtm-usb-1` answered its binding probe and then
stopped as before, the keys of `POST.BAT` lost (the Run box holding the
probe's command, an Explorer window of the Recycle Bin open; result
`b50ac1e79a8e950a516fc680bfcea63a38312bd72bba499946531196a3b8243d`).
In both, the probe's first command was lost too and typed again. The
guest was slow after the plug, not stopped: in
`w95replug-cur-w95rtm-usb-1` the taskbar clock read 5:29 on the screen
of the probe's second typing and 5:53 on the screen at the timeout,
which the host took 31 minutes apart, and its debug console showed no
enumeration after the replacement adapter's.

The rig now has each batch file typed after the plug write a start
marker first and end at once when the marker is already there, and it
types the command again until the marker or an output of the batch file
shows (rdc-usb-windows `tests/guests/wkndis/w95_wkndis.py`, commit
`0551fd43e`; its first form, `2767173dc`, looked for the marker only).
With the same images, each a single emulator reading:

- the first form: OSR2 `w95replug-fix-w95osr2-usb-1` and retail
  `w95replug-fix-w95rtm-usb-1` each read 100 of 100 32-byte pings after
  the plug, retail after `POST.BAT` was typed a second time (results
  `e2191cfa01bde9109882fe6b2f1fe7d49c9c55b3e73ffeb12966790a8662f2c6` and
  `2bb4fe900a0aa521fa8677a024a65df2b6e4472010c4a28280c92aa85dca8ad6`);
- `0551fd43e`: OSR2 `w95replug-fin-w95osr2-usb-1` (the probe typed five
  times) and retail `w95replug-fin-w95rtm-usb-1` (the probe typed twice)
  each read 100 of 100 32-byte pings after the plug (results
  `3296d0396728e57d212e9159be492a488b0791d268c4a78f3d2dc6784f56d8ed` and
  `ee8cc1da0fbd49349d646e04421fa2d89ab3934b5189defb44955f66ee2ba5e8`).

Each of the four lost one 8000-byte reply before the plug, this issue's
accepted limit. Nothing in `WINWDM.386`, `WKNDIS.SYS` or `WKNDIS95.SYS` changes
for the plug.

## How xHCI98 handled the like

xHCI98 does not deliver through the controller's own shared line by
default. It claims a free ISA interrupt for the controller and borrows
the controller's line only by an option, because other devices share
it. The translator's shared line (record 0091) is the case it avoids.
This changes nothing for this issue, whose zero returns are in the
guest's allocator calls.
