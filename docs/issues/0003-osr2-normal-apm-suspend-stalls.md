# 0003 - Windows 95 retail and OSR2 stall on normal APM suspend

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open as Windows 95 behaviour on both editions in the QEMU
configuration below.
Task 3.5-R records the OSR2 normal-suspend row as an observed Windows 95 stall.

## On what

The two bare controls were queued through the same `read.ps1` runner
with the `cm-bare` case. The runner selects the rig's `qemu-system-i386`
([reported as QEMU 11.1.0](../testing/portcls-library-reading.md)) and
uses these options on both editions:
`-machine pc,usb=off -cpu pentium -m 64 -vga std -rtc base=localtime -net none -icount shift=2`,
an IDE boot disk and the `APM.ROM` test BIOS. The OSR2 run command
lines confirm those settings for the bare and hosted runs. For retail,
the settings come from the shared runner. The retail queue log
identifies the base image and records the result.

The two OSR2 runs booted Windows 95 OSR2 (4.00.1111) from an overlay of
`dos-win95-osr2.img` (SHA-256
`61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`).
The single bare OSR2 control, `rel1r-3.5r-osr2-bare-r1`, ran without
WINWDM installed and without the WKCMPOW test stacks. The hosted
comparison, `rel1r-3.5r-osr2-suspend-r4`, used the same APM ROM with the
WINWDM CONFIGMG trace build and
`pci-testdev` devices at slots 5 and 6 for its two test stacks.
The single retail control, `rel1r-3.5r-rtm-bare-r1`, ran without WINWDM
and booted Windows 95 retail (4.00.950) from an overlay of
`win95-rtm-first.img` (SHA-256
`bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712`).

## What was observed

In the OSR2 bare control's `run-debugcon.log` (lines 2 to 8),
`APMROM: event 9` led to `APMROM: state 1` (standby), followed
by `APMROM: event B` (resume). After `APMROM: event 2` (normal
system suspend), the only further lines were two
`APMROM: state 4` reports.
The control waited 300 seconds without reaching BIOS state 2.

The hosted comparison's `run-debugcon.log` (lines 68 to 70)
shows the same event 2 and two state 4 reports. The trace ends
before CONFIGMG delivers `CONFIG_APM 1` (`TEST_SUSPEND`) to
WINWDM. Both legs' `run-final.png` show the garbled text-mode
display with `CON`, `AUX` and `PRN` visible. The bare control
places the stall in Windows 95's normal suspend path in this
configuration. The precise point inside Windows is undetermined.
The retail control's queue log also reports reaching BIOS state 1
on standby and timing out waiting for BIOS state 2 on normal suspend.

The [3.5-R guest readings](../testing/release-1-guest-readings.md#35-r---windows-95-apm-and-shutdown)
identify the hosted standby, veto and critical-resume evidence
and the normal-suspend callbacks that remain unread in a guest.
