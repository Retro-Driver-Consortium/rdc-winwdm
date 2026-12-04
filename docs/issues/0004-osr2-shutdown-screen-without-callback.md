# 0004 - Windows 95 OSR2 stalls on the shutdown screen before the WINWDM callback

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. One stall in ten runs of the final image. The stall
was not reproduced in nine same-image repeats or four HLT-off controls.

## On what

Windows 95 OSR2 in QEMU with `-icount shift=2`, booted from an
overlay of the OSR2 base image (SHA-256
`61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`).
Job `wwusb5-osr2-cm-noanswer2-h5` used the Start menu to shut down
with both WKCMPOW PCI test stacks in Mode 3, which holds
`IRP_MJ_SHUTDOWN` and the system power shutdown IRP pending when
dispatched. The job used the final `cmtrace/WINWDM.386` package
with HLT idling enabled (SHA-256
`454909060ccae4bb9596b61f93c4fad7969ec909dba4c5edc66182a295b44a0e`).
The queue log identifies the stage shared with passing local repeats.
Cancellation left no per-run manifest for an independent hash check.

## What was observed

The harness logged both stacks started at 165 s into the run boot
and sent the shutdown keys at 207 s, 42 s later by its elapsed
counters. The saved screens all read "Please wait while your computer
shuts down." The queue cancelled the run 834 s after the keys, about 14
minutes, with queue exit -1 and no guest verdict.

The debug console stops at line 148. Its last three lines are:

```text
WINWDM: Kernel32_Initialized, VMM clock 00000aa0
WINWDM PnP: native file worker ready, VMM clock 00000aa0
WINWDM: the file worker made
```

The passing `wwusb5-osr2-cm-noanswer2-h5b` debug console has 252
lines. Its first 148 follow the same startup sequence, with
`00000a8f` on the file worker clock lines. It then logs the
enumerator and CONFIG callbacks for function `12`, followed by
function `d` and `shutdown clock start` at line 160.

The stuck trace has no enumerator or CONFIG callback of any kind
after the file worker line. It has no `CONFIG_SHUTDOWN`,
`shutdown clock start`, `shutdown begun`, scheduler idle or halt
trace, or `WKCMPOW: pending IRP_MJ_SHUTDOWN`. The trace places the
stall before WINWDM's shutdown callback. WINWDM never entered its
shutdown code or dispatched either stack's shutdown IRP, and its
shutdown halt code never ran.

## Evidence

- `fetched/wwusb5-osr2-cm-noanswer2-h5-stuck/` holds
  `run-debugcon.log`, `host.log`, and the three screen captures
  `run-t330.png`, `run-t600.png` and `run-t900.png`. Its
  `run-serial.log` is 0 bytes. The rig does not use COM1 for this case.
- The passing `h5b` debug console is under
  `legs/cm95/results/wwusb5-osr2-cm-noanswer2-h5b/`.
  The [3.5-R test record](../testing/wwusb5-usb-readings.md#qemu-readings-from-the-final-build-960d68ab)
  identifies the other run directories and queue logs. All nine repeats
  and all four HLT-off controls exited 0 and passed all 12 checks.
  Each completed run's `result.json` identifies the staged image.

## What is not known

The cause of the stall is open. Four HLT-off runs cannot rule out a
stall rate of one in ten. The behaviour may predate this change.
[Earlier runs](../testing/wwusb4-usb-readings.md#finding-4-the-35-r-rows-rig-rebuilt)
stalled on the same screen after WinWDM had logged shutdown entry
and the first request timing out. The shared screen does not
establish a common cause.

## Next step if it recurs

Before cancelling, capture the screen and use the QEMU monitor to
save the QMP `info registers` output and a register-based guest
stack trace without saving guest memory. Keep those captures with
the debug console and queue log to locate where the guest stopped.
