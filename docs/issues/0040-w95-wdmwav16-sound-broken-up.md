# 0040 - Windows 95: sound through WDMWAV16 plays broken up, finished buffers come back late

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. Read in the emulator only, on Windows 95 OSR2 with 1.7, single runs. Not read on a real machine, on Windows 95 RTM, or against a system that uses its own wave driver in the same emulator. The cause is not known. `WDMWAV16.DRV` is the same in 1.8.

## How it is met

A program plays through a hosted sound device on Windows 95. A 1000 Hz tone comes out in pieces with 400 to 500 ms of silence between them, and takes two to four times its length. Recording is complete but slow (5 seconds took 24 to 29 seconds).

## What was read

- USB Audio 1.0 and 2.0 test devices and a playback-only USB audio device (rdc-usb-windows 0.2.1.0), and the HD Audio sample driver on a machine with no USB at all: all broken up. It is therefore not the USB path.
- 10 seconds in 200 ms buffers, four queued: 27 seconds with HD Audio, 36 seconds with USB Audio 1.0. 5 seconds in 40 ms buffers, eight queued: 12 and 18 seconds.
- The finished buffers come back in groups about one second apart. On USB the wire shows about 180 ms of sound, the eight 20 ms packets the driver queues, then about 400 ms of silent packets.
- The same program on Windows NT 4.0 (`WDMWAVE.DLL`) played without breaks. That run used a different emulator clock setting (no `-icount`); Windows 95 did not get through its start without it, and NT 4.0 did not with it, so the setting is not ruled out.
- Turning the software mixer and volume control off changed nothing. winwdm's saved log has no lines about the streams.

## Where to look

`WDMWAV16.DRV` has no completion event. Its own Win16 task (`pumpTask`) calls `SetTimer` with 10 ms and, on each `WM_TIMER`, asks `WINWDM.386` for finished packets (`retire`), returns finished headers to the program (`finishPlayed`) and queues new packets (`render`). Eight packets of 20 ms are queued, so the sound breaks whenever the task runs less often than every 160 ms. Both sides of the reading, the late headers and the silent packets, follow if the task's timer message arrives only about once a second. That is a hypothesis: the times at which the timer arrives were not measured.

What could make it come late, none of it checked:

- another Win16 program or the system holds the Win16 lock, so the task is not scheduled;
- the 16-bit timer service is itself late, as the VMM time-outs under it are (a stopped VMM time-out list was seen on Windows 98 SE and Me in the emulator while reading another product; that was a full stop, not a delay, and no link is shown);
- a call into `WINWDM.386` from the task takes long.

## Next readings

1. The same program on Windows 98 SE with Windows' own wave driver on the same emulator settings: tells the emulator from this driver.
2. Times of each `WM_TIMER` in the pump and of each device request it makes.

## What a fix could be

Not decided. If the timer is the cause, waking the task from the driver on completion, or queueing more sound ahead, are the two directions.
