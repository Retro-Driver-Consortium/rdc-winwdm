# Hosted sound readings for 1.8: breaks, the first program on NT 3.1, and the cost of the conversion qualities

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

All readings are on QEMU. Except where a section says otherwise, they are with its `intel-hda` device and the kernel's WDMHDA driver, recorded by QEMU's `wav` audio backend. No real hardware was read. The baseline is the 1.7 kit; "changed" is that kit with the changed `WDMHOST.SYS`, `WDMWAVE.DLL` or `PORTCLS.SYS` put over it. NT guests had NTFS system disks. Except in the last section, each configuration was run once, on a machine that ran other guests at the same time.

## 10 ms breaks on NT (record 0199)

Six tones of 20 s of one program, and two of two programs at once (the second tone 12 s), with the software mixer on; then six with it off after a restart. A break is a 10 ms window under half the tone's median level.

| System | Run | Mixer on, one program (120 s) | Mixer on, two programs (24 s) | Mixer off (120 s) |
|---|---|---|---|---|
| NT 3.51 | 1.7 | 14 | 1 | 8 |
| NT 3.51 | changed | 7 | 0 | 8 |
| NT 4.0 | 1.7 | 45 | 51 | 3 |
| NT 4.0 | changed | 15 | 23 | 6 |

In the 1.7 runs with the mixer on, the breaks inside a tone were mostly exactly 480 frames of silence, the tone continuing 480 frames late: silence inserted, nothing lost. None of that form is left in the changed runs' single tones. What is left on NT 3.51 is at the start of tones, with the mixer off as well. On NT 4.0 there are also a few short groups of breaks of uneven length; their cause is not known.

The changed host also passed the software mixer's full legs on NT 3.1, 3.50, 3.51 and 4.0 (two programs, Volume Control, levels kept over restarts, mixer off). On Windows 95 OSR2 the changed `PORTCLS.SYS` passed one leg with two programs; that is a check against a regression, not a measure of breaks.

## The first program after `HOSTCTL early off` (record 0203)

The first program to use sound after the restart, one that links `WINMM.DLL` or one that loads it.

| System | 1.7 | changed |
|---|---|---|
| NT 3.1 | no device, after 11.5 s (read for the loading program) | the device, in 2.0 to 2.1 s |
| NT 3.50 | not read | the device, in 1.5 s |
| NT 3.51, 4.0 | the device, in 1.5 s | the device, in 1.5 s |

The times are of the whole program and include loading `WINMM.DLL`. Whether `NET.EXE`'s console shows on the screen for a moment was not looked at.

## The cost of the conversion qualities on Windows 95

`WAVETEST cpu` on Windows 95 OSR2 with the 1.7 kit, an emulated Pentium held to 125 million instructions a second (`-icount shift=3`). The load is the share of the processor that an idle-priority thread does not get.

| Quality | 1 stream at 22,050 Hz | 1 stream at 96,000 Hz | 4 streams at 22,050 and 32,000 Hz |
|---|---|---|---|
| Good | 30.5 % | 42.8 % | 83.5 %, all buffers played |
| Better | 53.8 % | 84.2 % | falls behind, 65 of 100 buffers |
| Best | 85.2 % | falls behind, 68 of 100 buffers | falls behind, 33 of 100 buffers |

The same at twice the speed (`-icount shift=2`, 250 million instructions a second):

| Quality | 1 stream at 22,050 Hz | 1 stream at 96,000 Hz | 4 streams at 22,050 and 32,000 Hz |
|---|---|---|---|
| Good | 16.4 % | 23.6 % | 43.4 %, all buffers played |
| Better | 28.7 % | 45.2 % | 82.1 %, all buffers played |
| Best | 43.7 % | 84.3 % | falls behind, 68 of 100 buffers |

At both speeds one stream at 22,050 Hz takes about 30 million instructions a second more with Better than with Good, and about 68 million more with Best. A first run at this speed stopped with a Windows 95 fatal exception 0E in `VFAT` at the first start with the sound driver, once, with the 1.7 kit; its cause was not looked into, and the repeat ran through.

So Best is a matter of computing cost: at these speeds the converter did not keep up with Best in the readings marked "falls behind" above (one stream at 96,000 Hz at the lower speed, four streams at both). Which real processor is enough was not measured.

## The kit's `WDMHOST.SYS` and `WDMWAVE.DLL` together

The runs of the changed host above (the 10 ms breaks and the software mixer's full legs) used the changed `WDMHOST.SYS` with the 1.7 `WDMWAVE.DLL`. These ran a test kit built from the sources that hold both changes (commit d5e3ed970).

### Full legs on NT

The legs that ran to their end had no failed check: NT 3.1 23 checks, NT 3.50 29, NT 3.51 28 and, repeated on a less loaded machine, 25, NT 4.0 28 and 25. A first NT 3.1 run stopped at the boot logo of its third start, before the logon dialog, and the guest shut down. Four repeats with the kit and four with 1.7 reached the desktop at every start, and so did a later full run. Its cause is not known.

With the host stopped, the first program on NT 3.1 ran `NET.EXE`; no console window was seen in any of the 27 screen frames taken meanwhile, which a deliberately visible `net start` did show. On NT 3.50 to 4.0 the host was already running, so nothing was learnt there.

On NT 4.0 a user who is not an administrator played a tone with the host running. After `HOSTCTL early off` and a restart that user's programs found no sound device: that user could not start the host. The 1.7 `WDMWAVE.DLL` asks the Service Control Manager for the same start; this user was not run with 1.7.

### USB sound on NT

The `usbaudio` streams of the RDC USB drivers, one tone per reading: silence inside a tone of 3.7 to 5 s, 1.7 then the kit.

| System | UAC1 | UAC2 |
|---|---|---|
| NT 3.50 | 60 to 70 ms, 16 to 24 ms | 100 to 157 ms, none |
| NT 3.51 | 197 ms, none | 397 to 591 ms, 12 to 24 ms |
| NT 4.0 | 170 ms, none | 841 ms, 6 ms |

A first NT 4.0 run of the kit on a loaded machine read 204 ms for UAC1 and none for UAC2. NT 3.1 was not read.

### First starts on Windows 95

First starts with the sound driver on Windows 95 OSR2 at `-icount shift=2` stopped with fatal exception 0E at `VFAT(01)+7FC6` in about 7 of 18 starts with the kit and 7 of 18 with 1.7, with the same registers. One stopped guest of each was looked at in memory: both hold the mark of the emulator's fault that stores part of the FPU state into an unrelated page when a save area crosses a page end (`access_ptr` of QEMU's `target/i386/tcg/access.c`). That the stray bytes led to the fault in `VFAT` is not proven. A leg with two programs passed with the kit.
