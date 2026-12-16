# AVStream capture drivers

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Wording approval is recorded in roadmap question 566.

RDC WinWDM provides AVStream capture services for selected x86 Windows XP
minidrivers. The first target is the unmodified Windows XP SP3 `usbvideo.sys` for USB Video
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

For a USB camera, use a controller owned by the RDC USB Windows
controller driver under WDMHOST, with WINUSB and USBNT absent. For a
composite camera, bind the video function by its function ID so other
functions, such as the microphone, can bind independently. The
Logitech Brio 100 uses `rdcuehci.sys` on the hosted EHCI controller.
See the [driver host guide](wdm-driver-host.md) and
[design record 0050, section 3.5](../design/0050-avstream.md#35-usb-plug-and-play-and-power).

## Windows 95

The desktop kit places the Windows 95 `KS.SYS` library beside
`WINWDM.386` for hosted drivers. The stage-2 loader uses the matching
device's software key with `DevLoader` set to `*WDMKIT` and `NTMPDriver`
naming the driver image, such as `usbvideo.sys`. The loader searches
`SYSTEM32\DRIVERS` and then `SYSTEM` under the Windows directory. See
[the stage-2 loader](../design/0004-vmm-stage-2.md).

The video gateway in the agreed
[record 0053](../design/0053-gateway-stream-pins.md) is implemented in the
QA `WINWDM.386` image only. It uses `\\.\WDMKIT` to open capture filters and
pins, pass selected KS properties and copy bounded system-memory frames.
The release images refuse the video operations pending enablement under
[roadmap question 323](../roadmap.md#open-questions). With a release image,
`AVSTEST.EXE` reports `WDMKIT video transport unavailable`. The
[gateway test record](../testing/gateway-stream-pins.md#windows-95-osr2-synthetic-avstream)
describes the Windows 95 OSR2 synthetic capture path.

## Windows 98, 98 Second Edition, Me and 2000

Use the system's native USB device stack and an INF for the camera's
video function. The supplement uses the system's exports where it can.
An adopted driver with a missing KS import can use the supplement's
private AVStream provider when it supplies the entire KS import group.
The desktop installer offers the supplement on Windows 2000. On
Windows 98, 98 Second Edition and Me, Setup offers WDM 1.20 as an approximate level;
it is system-wide, and Second Edition and Me keep reporting 1.00 and 1.05.

- **Windows 98 Second Edition.** The qualification path uses a test INF
  that directs the selected devnode's `*NTKERN` loader to `WKW1209.SYS`
  and sets `Parameters\WkW120Image` (REG_SZ) to the original driver's
  basename at the registry path NTKERN passes to the driver. The staged
  private path outside the qualification build accepts kernel buffers
  only. Detaching the camera can fault. Windows 98 First Edition camera
  setup is also a qualification path. See the
  [native supplement record](../testing/avstream-step-6.md#qualification-and-limits).
- **Windows 98 First Edition.** A program opens a capture pin through
  Windows' own `KSUSER.DLL`, which First Edition places only when a
  stream device's INF runs its `KS.Registration` (that section also
  places Windows' `KS.SYS`). The camera's INF therefore includes
  `Include=ks.inf` and `Needs=KS.Registration`, as First Edition's own
  camera INFs do. The kit does not supply `KS.SYS` or `KSUSER.DLL`.
- **Windows Me.** The qualification path uses the native camera devnode
  and Me's native KS for `usbvideo.sys`, with the supplement for WDM gaps.
  Detaching the camera can fault, and a pending read can complete
  successfully with zero bytes when the issuing thread attempts to cancel
  it. To open a native capture interface in the test client, use
  `AVSTEST /native` or `AVSTEST /path LINK`.
- **Windows 2000.** Select **Report WDM 1.20 (approximate)** in
  `nt-x86\SETUP.EXE` to place the supplement. Install the driver on the
  native device stack, then run `HOSTCTL wdm120 adopt usbvideo` from the
  unpacked kit's `tools` folder before loading the driver. Substitute the installed
  service name if it differs. The command selects `WKW120A.SYS` for the
  camera's KS and USBD imports. Open its native capture link with
  `AVSTEST /path LINK`.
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
AVSTEST /driver USBVIDEO /yuy2 160 120 /frames 8 /out FRAME.BIN
AVSTEST /path "\\.\WDMIF1" /pin 0 /format 0 /frames 8
```

`/pin` and `/format` take zero-based indices. The client lists the pins
and ranges it considers, negotiates VIDEOINFO or VIDEOINFO2 and reads
eight frames by default. It prints the frame sizes, checksums and any
valid presentation times. `/out` saves the first frame following its
negotiated `KSDATAFORMAT` and format extension. The first four bytes
hold the little-endian `FormatSize` field. It gives the total size of
the format record in bytes and therefore the frame's offset in the file.
Use `/yuy2 WIDTH HEIGHT` to select an exact offered YUY2 frame size.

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
- The Windows 95 QA transport is capture-only, with copied buffers
  and limits of 1 MiB per frame and seven live read requests. The client uses
  KS directly. DirectShow, KSProxy, a viewer and general compatibility
  with arbitrary XP minidrivers are outside the capture scope.
- IEEE 1394 audio and video drivers are refused by name on Windows NT 3.1
  through 4.0: 1394bus.sys, 1394ohci.sys, ohci1394.sys, 61883.sys, avc.sys,
  avcstrm.sys, avcaudio.sys, msdv.sys and sonydcam.sys, and any driver that
  imports from one of them. Those systems have no IEEE 1394 bus driver, OHCI
  1394 controller driver or AV/C stack, and WINWDM does not supply one
  (maintainers: "No, refuse by name"). The driver fails to load and the
  driver host logs the refusal.

[Design record 0050](../design/0050-avstream.md) describes the supported
contracts. The [later-release coverage list](../testing/untested-later-release.md)
links to the guest readings and lists the remaining gaps.
