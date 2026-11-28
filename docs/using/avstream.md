# AVStream capture drivers

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The wording is a draft for the maintainers. WINWDM provides AVStream
capture services for selected x86 Windows XP minidrivers. The first
target is the unmodified Windows XP SP3 `usbvideo.sys` for USB Video
Class (UVC) cameras. Supply the driver and an INF for the video function
from your own media. The kit supplies the compatibility code.

## Windows NT 3.1 through 4.0

`WDMHOST.SYS` supplies the KS and AVStream imports for hosted drivers.
Register the minidriver with `HOSTCTL.EXE` as an administrator. Run the
commands from the folder containing `HOSTCTL.EXE` and `WDMHOST.SYS`.
In this example, `CAMERA.INF` matches the video-function ID exposed by
the USB stack and `USBVIDEO.SYS` is the original XP image.

```text
HOSTCTL install USBVIDEO USBVIDEO.SYS /inf CAMERA.INF
HOSTCTL start
HOSTCTL list
```

The device must be on a controller assigned to the chosen USB stack.
For a composite camera, bind the video function by its function ID so
other functions, such as the microphone, can bind independently.
Through the NT WINUSB bridge, capture from a real UVC camera such as the
Logitech Brio 100 requires WINUSB client interface version 5 and the
matching host bridge. Version 4 offers ASAP isochronous transfers on
whole-device attachments. The Brio needs a separate video-function
device object and USB frame scheduling. Follow the controller ownership
rules in [record 0026](../design/0026-winusb-beside-the-host.md). See
[the USB requirements](../testing/avstream-step-4.md) and
[the driver host guide](wdm-driver-host.md) for setup and diagnostics.

## Windows 95

Install the desktop kit and restart. Setup places the Windows 95
`KS.SYS` library beside `WINWDM.386`. Use a Windows 95 INF matching the
video function on the WINWDM-managed USB stack. Its device software key
must name `DevLoader` as `*WDMKIT` and `NTMPDriver` as `usbvideo.sys`.
Place the original image under Windows in `SYSTEM32\DRIVERS`. The
stage-2 loader starts the driver on the matching device. See
[the stage-2 loader](../design/0004-vmm-stage-2.md) and
[the VMM gateway](vmm-gateway.md).

Win32 capture on Windows 95 requires the video operations of
[record 0053](../design/0053-gateway-stream-pins.md), still pending.
That path uses `\\.\WDMKIT` for capture filter and pin opens, selected KS
properties and bounded copies of system-memory frames. The standard
gateway supports ordinary controls. The current `AVSTEST.EXE` reports
`WDMKIT video transport unavailable` on Windows 95.

## Windows 98, 98 Second Edition, Me and 2000

Select **Report WDM 1.20 (approximate)** in `DESKTOP\SETUP.EXE` to place
the supplement. Use the system's native USB device stack and an INF for
the camera's video function. The supplement uses the system's exports
where it can. An adopted driver with a missing KS import can use the
supplement's private AVStream provider only when it supplies the
driver's entire KS import group.

- **Windows 98 and 98 Second Edition.** Setup stages `WKW1209.SYS` and
  detector images in `SYSTEM\WKW120`. For a qualification setup, a test
  INF directs the selected devnode's `*NTKERN` loader to `WKW1209.SYS`
  and sets `Parameters\WkW120Image` (REG_SZ) to the original driver's
  basename at the registry path NTKERN passes to the driver. Routine
  camera installation awaits qualification of that loader. The staged
  private path accepts kernel buffers and refuses user-mode buffers.
  See [the native supplement record](../testing/avstream-step-6.md#qualification-and-limits).
- **Windows Me.** Install the minidriver on its native camera devnode.
  The intended binding uses Me's native KS for `usbvideo.sys` when all
  the names it needs are present and the supplement for WDM gaps.
  Win32 capture on Me needs a native KS client. The current `AVSTEST.EXE`
  selects its pending WDMKIT transport on Windows 9x.
- **Windows 2000.** Install the driver on the native device stack, then
  run `HOSTCTL wdm120 adopt usbvideo` from the kit's `HOST` folder before
  loading the driver. Substitute the installed service name if it
  differs. The command selects `WKW120A.SYS` for the camera's KS and
  USBD imports. Open its native capture link with `AVSTEST /path LINK`.
  To restore the service's original loader, stop the driver and run
  `HOSTCTL wdm120 release usbvideo`.

The [installation guide](install.md) covers setup and removal. The
[WDM level guide](maximum-level.md) lists the supplement's opt-in
approximations.

## Capturing with AVSTEST.EXE

`AVSTEST.EXE` is a Win32 command-line tool from the guest test build.
On hosted NT it searches enabled capture interfaces for the first
usable video pin. Use `/driver` for the name registered with HOSTCTL
or `/path` for an explicit capture filter link.

```text
AVSTEST /driver USBVIDEO /frames 8 /out FRAME.BIN
AVSTEST /path "\\.\WDMIF1" /pin 0 /format 0 /frames 8
```

`/pin` and `/format` take zero-based indices. The client lists the pins
and ranges it considers, negotiates VIDEOINFO or VIDEOINFO2 and reads
eight frames by default. It prints the frame sizes, checksums and any
valid presentation times. `/out` saves the first frame following its
negotiated `KSDATAFORMAT` and format extension. The first four bytes
give the frame's starting offset as a little-endian integer.

`/synthetic` checks the project's counted test pattern. `/lifecycle`
exercises read cancellation, STOP and restart, and close with a read
pending. `/exit-active` exits with a pending read for a cleanup check.
Run it separately from `/lifecycle` and `/out`. See
[the capture client record](../testing/avstream-step-5.md).

## Compatibility limits

- The host reference clock reports its actual tick resolution. State
  changes and scheduling can be coarser than on XP, including explicit
  processing attempts that run as queued work.
- Streaming uses bounded system-memory queues and allocator framing.
  A pin requiring DMA, a splitter or an unsupported memory class is
  refused. The filter-centric path has bounded pin and factory counts.
  See [the streaming record](../testing/avstream-step-3.md).
- The planned Windows 95 transport is capture-only, with copied buffers
  and limits of 1 MiB per frame and seven live read requests. The client uses
  KS directly. DirectShow, KSProxy, a viewer and general compatibility
  with arbitrary XP minidrivers are outside the capture scope.

[Design record 0050](../design/0050-avstream.md) describes the supported
contracts and the guest qualification matrix.
