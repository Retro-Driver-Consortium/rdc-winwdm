# 0004 - Windows 95 OSR2 stalls on the shutdown screen before the WINWDM callback

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Cause of the later stalls found: a deadlock inside Windows 95,
which also happens without winwdm. Not fixed (maintainers: "Document it
only (Recommended)"). Emulator readings on OSR2 only. The first stall, the
two-stack run described under "On what", left no memory image; its cause is
not shown and stays open.

## Cause

Near the end of a shutdown Windows 95 suspends every thread of every other
process. It does not check whether one of them owns a lock of `KERNEL32`.
The thread that asked for the shutdown takes two such locks again and again
at that time, each for a moment. If it is suspended while it owns one,
Windows then waits for that lock without a limit, and the screen stays.
WINWDM has not yet been told of the shutdown, so its log ends without a
shutdown line.

- All five memory images of stalls with winwdm 1.5 and 1.7 show this wait, on
  `KERNEL32`'s global lock. No address of `WINWDM.386` or of a hosted driver
  is on the ring 0 stack of the two threads concerned.
- Windows 95 without winwdm stalled by itself in 1 of 228 restarts. It was
  the same kind of deadlock on the second lock, a critical section, one step
  later in the shutdown.
- Without winwdm, holding that thread where it owns the lock stalled the
  shutdown in 3 of 3 runs, on the global lock. Holding it just before the
  lock, 5 of 5 ended.
- All stalls that were not forced happened on one test machine. There, 1 of
  103 restarts stalled without winwdm and 4 of 146 with 1.7. That does not
  show whether winwdm changes the rate (p = 0.41).

The [testing record](../testing/windows-95-shutdown-deadlock.md) has the
addresses, the images and the counts.

## A workaround that was not built

`WINWDM.386` could look for this state during a shutdown: Windows' exit
thread waiting for one of the two locks while the lock's owner is suspended.
It could then let the owner run until it gives the lock back, and suspend it
again. This has not been designed or tried. It would depend on addresses
inside one build of `KERNEL32` and would interfere with Windows' own
shutdown, for a fault that is not winwdm's. It was not
chosen (maintainers: "Document it only (Recommended)").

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

## Reading of v1.3

Emulator readings (QEMU, `-icount shift=2`), single boots, each from a
fresh overlay of the same OSR2 base (SHA-256
`61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`),
run through the guest queue on this machine and on the second and third
test machines. The case is the one above: the Start menu's Shut Down
with both WKCMPOW stacks in Mode 3 (`cm-noanswer2`). The image is v1.3's
tracing build (`cmtrace/WINWDM.386`, SHA-256
`cd0c1340c8627c385f34d6fefca5199e3a1518148ba2be4e09faef68a9fa95b5`), with
`WKCMPOW.SYS` `c16e6938a733aa526c8e8b4cce3006f043992ae9f8000d247f68b38b2699d37f`
and `CMSHUT.EXE` `6f196931a085f9938b3f4a491c9578db705fb10f9ccf8c395b75d0d454007a3f`.
It is not the image of the stalled run above (its hash is given there); the
two are the same source line, not the same bytes.

- **Windows with WINWDM:** jobs `wwi-w95-i4-n2-r2-01` to `-30`. All 30
  ended as expected (queue exit 0, 12 of 12 checks, 275 to 347 s of run
  boot); none reached the 420 s the rig waits after the keys before it
  saves the guest's registers, so no `run-stall.txt` exists. 20 ran on
  this machine and 10 on the third test machine. If the stall rate were one
  in ten, 30 clean runs would have a chance of 4.2 per cent (0.9 to the
  30th); 30 runs do not rule out a lower rate.
- **Control, no WINWDM:** jobs `wwi-w95-i4-bare-r2-01` to `-20`, case
  `cm-shutbare` (same base, same Start menu keys, `WINWDM.386` not loaded). All 20 ended as expected: Windows
  left protected mode after the keys (a real-mode APM install check after
  the one at boot; 15 runs here, 5 on the second test machine, 283 to 296 s). A
  proof run of the control came first (`wwi-w95-i4-bare-proof-r2` and
  `-proof-r3`, both pass; the second after the end detection was changed to
  count only checks after the keys were sent).
- The rig's stall capture (QMP `info registers` samples when no end is seen
  420 s after the keys) was ready for a stall and never fired.

So the stall of `h5` was not reproduced. The control cannot say whether the
stall is Windows's or WINWDM's, as no run stalled.

xHCI98: it targets Windows 98 and Me, has no Windows 95 case and no
shutdown-callback stage, and its documents mention no such stall; there is
nothing to compare.

## Seen again by symptom in the release testing of 1.7

Three more stalls on Windows 95 OSR2 in QEMU showed this picture: the shutdown of a restart was not reached, and
WINWDM had not been told of it (its worker asleep, its queue empty). One was with rdc-winwdm 1.5 installed, at
the restart after rdc-usb-windows Setup (`rig95-loop18-3`). Two were with the `WINWDM.386` of 1.7, each at a
restart in a series of restarts (`rig95-loop18-1`, `rig95-loop18-8b`). They are taken as this issue by symptom;
the first reading of their memory is in the [earlier testing record](../testing/windows-95-registry-in-event-pass.md).
Two more (`20-3`, `20-5`) followed with the 1.7 candidate M4a, which lacks the registry fix of record 0021, section 3.5. `Cause` above has what all five
showed.

## What is not known

- The rate on a real computer and on Windows 95 retail.
- Whether winwdm changes the rate.
- Whether the first stall, and the [earlier runs](../testing/wwusb4-usb-readings.md#finding-4-the-35-r-rows-rig-rebuilt)
  that stopped on the same screen after WINWDM had logged the shutdown, had
  this cause. The latter stopped later than this wait and are a different
  case.
