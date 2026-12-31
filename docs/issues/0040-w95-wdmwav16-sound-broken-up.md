# 0040 - Windows 95: sound through WDMWAV16 plays broken up, finished buffers come back late

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Closed: a fault of the emulator's clock setting, not of `WDMWAV16.DRV`. With `-icount shift=auto` sound breaks up on Windows 95 with WinWDM and on Windows 98 SE with Microsoft's own wave driver alike; with a fixed rate the same files on the same disk play without breaks. Read in the emulator only, on Windows 95 OSR2 and with the HD Audio driver WDMHDA; not read on a real machine. No code was changed.

## How it is met

A program plays through a hosted sound device on Windows 95. A 1000 Hz tone comes out in pieces with 400 to 500 ms of silence between them, and takes two to four times its length. Recording is complete but slow (5 seconds took 24 to 29 seconds).

## What was read

- USB Audio 1.0 and 2.0 test devices and a playback-only USB audio device (rdc-usb-windows 0.2.1.0), and the HD Audio sample driver on a machine with no USB at all: all broken up. It is therefore not the USB path.
- 10 seconds in 200 ms buffers, four queued: 27 seconds with HD Audio, 36 seconds with USB Audio 1.0. 5 seconds in 40 ms buffers, eight queued: 12 and 18 seconds.
- The finished buffers come back in groups about one second apart. On USB the wire shows about 180 ms of sound, the eight 20 ms packets the driver queues, then about 400 ms of silent packets.
- The same program on Windows NT 4.0 (`WDMWAVE.DLL`) played without breaks. That run used a different emulator clock setting (no `-icount`); Windows 95 did not get through its start without it, and NT 4.0 did not with it, so the setting is not ruled out.
- Turning the software mixer and volume control off changed nothing. winwdm's saved log has no lines about the streams.

## The clock setting

Every broken-up reading above was taken with QEMU's `-icount shift=auto,sleep=on`. Other readings of the same `WDMWAV16.DRV` on Windows 95 OSR2 were taken with `-icount shift=3,sleep=off`, with the HD Audio driver WDMHDA:

- Three new installations through the wizard (1.8 twice, a build of 1.9 before its release once): `WAVETEST play`, four buffers of 250 ms, came back at even distances, all within 1.00 to 1.11 s, in each of its four formats; with two programs playing at once within 1.00 to 1.24 s. The capture had one unbroken tone.
- The readings of [WDMHDA below Windows 98](../testing/wdmhda-below-98.md) at that setting: unbroken as well. The same record says that with `shift=auto` the capture has gaps with Microsoft's own sound system on Windows 98 SE too.

## The readings that decide it

One disk with a new installation of the released 1.9, a fresh copy of it for each start; then the same with a measuring build of 1.9 that notes the time of each timer message, each turn of the pump and each request. The control is Windows 98 SE with its own sound system and wave driver and no WinWDM, on the same emulated HD Audio device, processor and memory, with the same programs in the same order. The display and the disk format differ. The tone is 10 s in 200 ms buffers, four queued.

| System | Clock setting | Time taken | Capture |
|---|---|---|---|
| Windows 95, released 1.9 | `shift=3,sleep=off` | 10.0 s | no break |
| Windows 95, released 1.9 | `shift=auto,sleep=on` | 20.7 s | 62 breaks, the longest 1220 ms |
| Windows 95, released 1.9 | `shift=2` | 6.4 s | 1 break of 30 ms |
| Windows 98 SE, its own driver | `shift=auto,sleep=on` (two starts) | 27.9 and 30.5 s | 62 and 75 breaks, the longest 1080 and 1500 ms |
| Windows 98 SE, its own driver | none (two starts) | 6.9 and 7.3 s | no break |

5 s in 40 ms buffers, eight queued, went the same way: no break at `shift=3`, 14 breaks on Windows 95 and 39 and 57 on Windows 98 SE at `shift=auto`. At `shift=2` and with no setting the emulated sound device runs faster than the guest's clock, so the sound is over early; the few breaks of 30 to 90 ms on Windows 95 at `shift=2` came while the driver's packets had not run out. Windows 98 SE at `shift=3,sleep=off` was not read: two of three starts stopped before Windows came up, and the third stopped in the test script.

The measuring build, on Windows 95:

| | `shift=3,sleep=off` | `shift=auto,sleep=on` |
|---|---|---|
| Timer messages of the pump apart, at most | 55 ms | 1807 ms |
| One turn of the pump, at most | 11 ms | 1806 ms |
| One request to `WINWDM.386`, at most | 4 ms | 559 ms |
| The 160 ms of queued sound ran out | never | 57 to 113 times in a playback |

These are the three long playbacks. The same turns of the same code take up to a hundred times as long at `shift=auto`, as if the emulated processor slowed down while sound plays. A second Win16 task with a 10 ms timer, which makes no sound itself, got its messages up to 1.8 s apart when it ran beside the playback, and up to 2.0 s apart on Windows 98 SE; alone, 148 ms at most.

## What it means for readings

Sound is read on Windows 95 with `-icount shift=3,sleep=off`. A reading at `shift=auto` says nothing about sound.

`WDMWAV16.DRV` still depends on a timer message at least every 160 ms. Windows 95 gives a 10 ms timer about every 55 ms, 110 ms at times. A real computer that is very slow or very busy could miss that; none is known to, and more queued sound would be the first remedy.
