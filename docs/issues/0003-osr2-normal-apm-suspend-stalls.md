# 0003 - Windows 95 system-suspend event 02h did not reach BIOS state 2

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open for the original system-suspend event `02h` result.
Bare and hosted suspend and resume completed on Windows 95 OSR2 and
retail in the follow-up rig with scenario 2 and a longer budget.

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

The [earlier guest record](../testing/release-1-guest-readings.md#35-r---windows-95-apm-and-shutdown)
provides the OSR2 trace lines and screenshot observations below.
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
display with `CON`, `AUX` and `PRN` visible. The retail control's queue
log also reports reaching BIOS state 1 on standby and timing out waiting
for BIOS state 2 on normal suspend.

## Follow-up readings

The earlier bare controls used a 300 s limit under QEMU `-icount shift=2`.
The follow-up raised the harness limit to 2400 s and changed the ROM
sequence to scenario 2 in `apm2.rom` (user suspend event `0Ah`). The bare OSR2
`wwusb5-osr2-cm-susp-bare-r2` and retail `wwusb5-rtm-cm-susp-bare-r1`
controls logged event A, state 4, state 2, resume event 3 and done.
Both exited 0, after 406 s and 403 s respectively in the queue.
Suspend and resume completed in the new rig. Both the budget and event
sequence changed, so the cause of the old event-`02h` result remains open.

On both editions, `CONFIG_APM 1` (`TEST_SUSPEND`) queried both stacks at
S3, stack 2 at PCI slot 6 first, then stack 1 at slot 5. `CONFIG_APM 5`
(`TEST_SUSPEND_SUCCEEDED`) put them into S3. After BIOS state 2 and resume
event 3, `CONFIG_APM 7` (`RESUME_SUSPEND`) returned both to S0. A backspace byte
in two harness check expressions caused queue exit 1. The corrected
expressions passed all 10 checks on each saved log. See the
[3.5-R follow-up readings](../testing/wwusb5-usb-readings.md#35-r---windows-95-normal-apm-suspend-and-resume).

The hosted follow-up used WKCMPOW test stacks. Separate QEMU readings
with the real `rdcuxhci.sys` stack reached standby (state 1) and resume
on both editions. Suspend (state 2) with that stack remains NOT READ.
See the [xHCI standby readings](../testing/wwusb5-usb-readings.md#xhci).
