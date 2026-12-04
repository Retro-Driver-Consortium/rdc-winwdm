# 0002 - Windows 95 OSR2 loses 8000-byte pings before replug

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. The VIP fragment allocation failures were observed. The reason for the zero returns remains under investigation. The maintainers accepted the single pre-replug timeout in the normal-build rerun as a known limitation for release 1. See the [maintainer decision](../roadmap.md#decided).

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
