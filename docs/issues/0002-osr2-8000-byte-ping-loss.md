# 0002 - Windows 95 OSR2 loses 8000-byte pings before replug

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. The cause remains undetermined and a separate investigation continues. The maintainers accepted the single pre-replug timeout in the normal-build rerun as a known limitation for release 1. See the [maintainer decision](../roadmap.md#decided).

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
