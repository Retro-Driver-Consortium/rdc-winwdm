# Hosted USB audio on Windows NT 4.0 with a Sound Blaster X4

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This single emulator reading covers the NT wave playback and capture
part of [design record 0049](../design/0049-hosted-winmm-wave-and-midi.md),
section 4 step 2 (roadmap task 5.4-R). Queue job `avs-ntx4-nt40-7` ran
the rig's `nt40 ehci real-x4` profile and exited 0.

## Setup and payload

Windows NT 4.0 ran in QEMU 11.1.0 on a Windows host with libusb
1.0.30.12037 and the X4 bound to libusbK. QEMU emulated the ICH9
EHCI controller and passed through the physical Creative Sound Blaster
X4 (USB Audio 2.0, `USB\VID_041E&PID_3278`) with `usb-host`. QMP
attached it to `hc.0` port 1 with the exact filter `vendorid=0x041e`,
`productid=0x3278`, and `isobufs=16` with the default `isobsize`.
`usb-info.txt` reported high speed (480 Mb/s).

`debugcon.log` records successful starts under WDMHOST for
`rdcuehci.sys` on ICH9 EHCI and `rdcuaud.sys` on the X4 audio function
`USB\VID_041E&PID_3278&MI_03` (hosted node 9). WDMHOST supplied KS
and PortCls. HOSTCTL registered WDMWAVE.DLL in the numbered `wave1`
slot and WinMM exposed `WINWDM Wave Out 1` and `WINWDM Wave In 1`.

`result.json` records these payload SHA-256 values, which match the
`pkg-real-x4/SHA256.txt` manifest. The X4's `rdcuaud.sys` came from
rdc-usb-function-drivers via the X4 package. The rig README identifies
rdc-winwdm `b3219d779f709ba27d77feda03d608dcca2b6a02` as the base
build. The WDMHOST.SYS hash matches the refreshed rig package with the
later PortCls service notification fix, as recorded in
[Hosted NT WinMM MIDI host checks](hosted-nt-midi.md#timer-paced-follow-up).
The exact build commit for that WDMHOST.SYS is unrecorded.

| File | SHA-256 |
| --- | --- |
| `WDMHOST.SYS` | `34ec9dc998ac1345456fd8419ef5033e89e7af6c1a2c278fb63cec57e1f19db6` |
| `HOSTCTL.EXE` | `697d127e9825a03676166e33c8f7fe9acfaddc202e0a5e455643ba47cc713106` |
| `WDMWAVE.DLL` | `8e06740e78ea219117914a054197bec5da296cd666663ee61abcce6e8cdf7034` |
| `rdcuaud.sys` | `9d1a4ec7701ba8a90f45b64838966c3329e228e2b26ac2cba0c1dd41ef70a9f0` |
| `rdcuehci.sys` | `d9abc2151c112f3813c0d3b5f1dd924341d4983673d5ab491d7b381d8275bbe7` |
| `audio.exe` | `6d44227173aae897f6bcc685bda8ca069f21b4343e88b01c3fd9b40ad73f89d1` |

## What the run read

The rig made one five-second play of a 1 kHz tone and one five-second
capture, with no loop or loopback. Both used stereo 16-bit PCM at
48 kHz. `com1.log` recorded `done=1` for both. Playback passed in
5,375 ms. Capture completed all 960,000 bytes in 37,062 ms. The rig
reported `realtime=false` (its real-time threshold is under 7,500 ms).
The input had nothing connected and the capture was near silence
(RMS 0.9, peak 4). The reading establishes that the hosted stack moves
bytes to and from a real UAC2 function. Audio quality remains unmeasured.

The wave alias was removed, the Drivers32 snapshot matched the baseline
byte for byte, and the guest shut down in order. The rig's stop rules
held. `qemu.log` contains 32 instances of the ignored diagnostic
`libusb_kernel_driver_active: -12 [NOT_SUPPORTED]` and zero other
libusb lines. The watchdog saw no 60-second COM1 silence or USB
warning or error in the host System log.

Live device removal and replug were not read. The rig skipped QMP
`device_del` because it crashed QEMU in `libusb-1.0.dll` on the Windows
host with the libusbK backend. The controller's removal was also
unread. Standby and resume were not read because ACPI was disabled in
this guest profile. The X4 has no MIDI function.

## Capture timing

The diagnosis in `diag-capture.txt` counted roughly 86 to 91 percent
empty isochronous IN completions in earlier attempts while the guest
kept polling endpoint `0x81` at nearly 2,000 requests per second. In
the passing run's `usbhost.pcap`, filtering isochronous completions on
`0x81` by actual length gives 63,468 empty of 73,442 total (86.42
percent). The payload deficit is already present at the Windows QEMU
`usb-host`/libusb boundary, matching the empty-packet symptom in the
earlier Windows XP and Windows 2000 X4 sessions. The capture points to
QEMU's Windows polling for isochronous transfers. A host-side trace is
still needed to distinguish an empty QEMU buffer queue from empty
libusb completion descriptors. The proposed fix is in QEMU's
`hw/usb/host-libusb.c` to keep the fast poll active while isochronous
transfers are in flight.

## Earlier attempts

| Queue job suffix | Saved result |
| --- | --- |
| `-1` | Playback completed. Capture timed out at 814,076 bytes. QEMU crashed at `device_del`. |
| `-2` | Playback and the 960,000-byte capture completed. QEMU crashed at `device_del`. |
| `-3` | Playback and the 960,000-byte capture completed. QEMU crashed at `device_del`. |
| `-4` | The rig stopped with a Python syntax error before the guest run. |
| `-5` | Playback and capture completed. Guest cleanup failed because the controller node was still live. |
| `-6` | Playback and capture completed and the guest reached `DONE`. The assessment failed solely because it still required a surprise-remove IRP. |

The crashes in `-1` through `-3` all reported an access violation in
`libusb-1.0.dll` at fault offset `0x1589c`.
