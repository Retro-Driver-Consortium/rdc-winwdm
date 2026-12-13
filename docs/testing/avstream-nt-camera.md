# First NT AVStream camera guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 5.5-R covers these QEMU readings on NT 4.0 and NT 3.51.
NT 4.0 passed every recorded check with the simulated UVC 1.0 camera
in `avs-55-nt40-8` and `avs-55-nt40-9`, and with the physical Logitech
Brio 100 in `avs-brio-nt40-6`. On NT 3.51, both cameras delivered
eight changing frames before pin close stopped, until the host kept the
IRP list mark across a hosted driver's `IoInitializeIrp`; the simulated
camera then passed every recorded check in `avs-nt351-fix-1` with the
earlier shape-matching fix, and with v1.3's allocation tracking in
`wwi-avs351-nt351-v13-1`. The real Brio is not read on NT 3.51 since the fix. See
[design record 0050, sections 5 and 7](../design/0050-avstream.md).

The simulated-camera runs below are historical WINUSB bridge readings.
The qualification path uses the hosted RDC USB stack. Camera capture
through WINUSB is not applicable (maintainers: "anyone using WDMHOST or RDC USB Windows will not have WINUSB or USBNT installed").
See [design record 0050, section 3.5](../design/0050-avstream.md#35-usb-plug-and-play-and-power)
and [design record 0026, section 7](../design/0026-winusb-beside-the-host.md#7-version-5-client-interface-for-hosted-video-capture).

## Simulated camera inputs and setup

Use the NT bases, `harness.py`, its NT helpers, `USBINST.EXE`, `WINUSBNT.SYS`
and `UVCSIM.PY` of the 5.3-R stream rigs. The reader pins their SHA-256
hashes. Install WINUSB in a fresh overlay. Boot each camera leg in its
own overlay backed by that installation and start a fresh simulator for
each leg. The guest gets a single xHCI controller and a simulated
high-speed camera on its first port through QEMU usbredir. Run the pinned
simulator with `--uvc 1.0` for the XP camera driver. This profile advertises
`bcdUVC 0x0100` and uses a 26-byte probe and commit. The earlier runs
used `--uvc 1.1`. The model presents one video function, with
VideoControl 0 and VideoStreaming
1, under VID 046D and PID 094C. The whole-device match applies to this
model. A physical Brio 100 has a separate audio function and needs the
function and scheduling support described in the
[Step 4 record](avstream-step-4.md#camera-adoption-prerequisites).

Supply the unmodified XP Professional SP3 x86 `usbvideo.sys` 5.1.2600.5512
from the tester's media. The reader checks its SHA-256 against the
[AVStream inventory](avstream-inventory.md). The input is read in place
and supplied on the capture floppy in scratch. Keep that floppy and the
vendor image outside the repository. [AVStream provenance](../legal-provenance.md#avstream)

From the repository root, build `w32` with `src/installer/build_msvc.py`
and build `host` with `--usb-bridge-trace --avstream-trace` into a separate
output directory.
Supply `AVSTEST.EXE`, `HOSTCTL.EXE`, and the tracing build of `WDMHOST.SYS`
in the package directory. The tracing build records existing bridge
answers for frame-time requests and refused isochronous submissions. It
also records AVStream read admission, pin processing and read completion.
The reader records the hashes of the package, camera, bases and prior
rig inputs in each result.

Use `python -I -B src/qa/avstream_camera_read.py --help` for the reader's
arguments. The queue wrapper passes the job's base port. Install and
capture use it for QMP. The unplug guest uses the base plus two, and
each simulator uses the port after its guest's QMP port. The jobs use
the local machine because the matching
bases, prior rig and test input are available there and this run uses no
remote staging. `--prepare` creates and checks the floppy inputs without
booting a guest.

## First NT 4.0 and NT 3.51 readings

`avs-55-nt40-1` ended with exit 1. The guest debug console logged
`host: usbvideo DriverEntry -> c000000d` and then
`host: WINUSB client interface version 4, register -> 0`. The host log
in `nt/floppy/USB.TXT` reported `host: NT 4.00, 0 hosted device(s)`
after matching USB device `046d:094c` to `usbvideo`. `CAPTURE.TXT` gave
`FAIL open WDMHOST Interfaces key` and `AVSTEST: FAIL 0 of 8 frames`.
The simulator recorded `"event": "configuration", "simulated": true, "value": 1`
and disconnected with `"frames": 0` and `"streams": 0`. `result.json`
recorded `"bridge_observations": []` and `"v4_iso_refusals": []`.

`avs-55-nt351-1` logged the same `host: usbvideo DriverEntry -> c000000d`
before the fix. Its `USB.TXT` gave `host: NT 3.51, 0 hosted device(s)`
and its `CAPTURE.TXT` gave `FAIL open WDMHOST Interfaces key` and
`AVSTEST: FAIL 0 of 8 frames`.

The earlier diagnosis identified a version-zero descriptor with no
static filter descriptors at entry to `KsInitializeDriver`. The class
accepted only version `0x100` and returned `STATUS_INVALID_PARAMETER`.
The XP DDK `inc/crt/ks.h` documents version zero. Commit `dc073ec` accepts
it, and the host fixture exercises AddDevice, Start and removal with a
version-zero descriptor and no static factories.

## NT 4.0 retry with UVC 1.1

`avs-55-nt40-2` ended with exit 1. Its guest debug console logged:

```text
host: usbvideo DriverEntry -> 0
host: node 0 function usbvideo AddDevice -> 0
host: node 0 usbvideo start device -> c0000001
host: usbvideo on USB device 1 (046d:094c) -> c0000001
```

The simulator's `connected` event recorded `"uvc": "110"` (`bcdUVC 0x0110`).
The last control event reported `"request": 6`, `"value": 512`,
`"requested": 568`, `"status": 0`, and `"actual": 568`. This was a
successful configuration descriptor read. The trace contains no probe
or commit and ends with `"frames": 0` and `"streams": 0`.
`result.json` recorded `"bridge_observations": []` and
`"v4_iso_refusals": []`. The host reported `host: NT 4.00, 0 hosted device(s)`
and the client logged `FAIL open WDMHOST Interfaces key` and
`AVSTEST: FAIL 0 of 8 frames`.

The logs place the failure after the configuration read and before
UVC negotiation. They give the USB start status without identifying the
driver's internal check. The UVC 1.0 profile tests whether the UVC 1.1
descriptor caused the XP driver's startup failure. The jobs for that
profile are `avs-55-nt40-3` and `avs-55-nt351-2`.

## NT 4.0 retry with UVC 1.0

`avs-55-nt40-3` ended with exit 2 after the capture batch timed out.
The guest debug console logged:

```text
host: interface \DosDevices\WDMIF1 enabled (0)
host: node 0 usbvideo start device -> 0
host: usbvideo on USB device 1 (046d:094c) -> 0
```

The host log in `nt/floppy/USB.TXT` reported
`host: NT 4.00, 1 hosted device(s)`. The simulator logged a
`"event": "commit"` for `"kind": "yuy2", "width": 160, "height": 120`,
then `"event": "stream_start"` with `"alternate": 1`. It disconnected
with `"frames": 4889`. `CAPTURE.TXT` was an empty file when the rig read
the floppy. The session logged `TIMEOUT: no DONE.TXT after 180 s`.
There were no frame-time observations or recorded v4 refusals.

The timeout occurred after camera start and streaming negotiation. The
logs do not locate the blocked call or establish that a frame reached
the client. The retry queues capture reads in ACQUIRE before entering
PAUSE and RUN, including on restart, so the minidriver can process the
buffers during startup. AVSTEST writes and flushes progress at setup,
state changes, the first read wait, frame completion and pin close so
the floppy retains the last checkpoint if the guest times out. The
reader checks host interface enablement and the client's selection of
that link independently. The host capture fixture checks that queued
reads are held until RUN and complete on startup and restart.

## NT 4.0 retry with reads queued in ACQUIRE

`avs-55-nt40-4` ended with exit 1. `CAPTURE.TXT` recorded the following:

```text
allocator framing items 1 extent 38400 queue 2
setting state 1
queueing 2 capture reads in ACQUIRE
FAIL submit read error 1784
closing capture pin
AVSTEST: FAIL 0 of 8 frames
```

`nt/debugcon.log` recorded `host: interface \DosDevices\WDMIF1 enabled (0)`
and `host: usbvideo on USB device 1 (046d:094c) -> 0`. `nt/floppy/USB.TXT`
reported `host: NT 4.00, 1 hosted device(s)`. `uvcsim.jsonl` recorded a
`"event": "commit"` for `"kind": "yuy2"` with `"frame_size": 38400`,
then `"interface": 1, "alternate": 1, "capacity": 192` and a disconnect
with `"frames": 0` and `"streams": 0`. Frame-time observations and v4
isochronous refusals were both empty.

The first read returned an error before AVSTEST could enter PAUSE or
RUN. AVSTEST passed a 48-byte `KSSTREAM_HEADER`. The earlier successful
[stream class camera reading](stream-class-final-round-readings.md#nt-40-simulated-camera)
used the 112-byte video header with `KS_FRAME_INFO`. An AVStream pin can
set a minimum header size, and the host returns `STATUS_INVALID_BUFFER_SIZE`
for a shorter header. This is consistent with Win32 error 1784. The log
lacks the underlying NT status and the pin's minimum header size.

The next job submitted the 112-byte video header, including the 64-byte
extension described by the XP DDK's `inc/wxp/ksmedia.h`. The synthetic
client still uses the base header. The host fixture checks refusal of a
short header and completion with both an extended header and a frame.
The tracing host logs the requested and required header sizes so a
recurring rejection can be located, and records queuing, pin processing
and final status for accepted requests.

## NT 4.0 capture and lifecycle with extended video headers

In the single QEMU reading `avs-55-nt40-5`, XP `usbvideo.sys` ran under
WDMHOST and its AVStream layer with the simulated UVC 1.0 camera. The
guest debug console logged `host: WINUSB client interface version 4, register -> 0`,
`host: node 0 usbvideo start device -> 0`, and
`host: interface \DosDevices\WDMIF1 enabled (0)`. It logged capture
requests with `header bytes 112 pin minimum 112`.

`CAPTURE.TXT` ended with `AVSTEST: PASS 8 of 8 frames`. All eight frames
were 160 x 120 YUY2 with 38400 bytes each. Checksums changed across all
seven consecutive frame pairs. The client printed no valid presentation
timestamps. `CYCLE.TXT` passed cancellation on issuing thread exit,
STOP with another thread's read pending, a read after restart, and
close from another thread. The logs recorded no bridge frame-time
observations or v4 isochronous refusals.

The overall job exited 1. `UNPLUG.TXT` ended with:

```text
setting state 1
FAIL set state 1 error 1450
closing capture pin
AVSTEST: FAIL unplug
```

The ACQUIRE request failed before AVSTEST could queue the read or write
the marker. The session recorded no QMP unplug. The simulator recorded
the first two streams stopping with `"why": "stop_iso_stream"`. The third
stream began at lifecycle restart and ran until the simulator disconnected
at guest shutdown. The logs establish the order of events. They leave
the internal cause of the ACQUIRE failure unconfirmed.

The retry runs capture and lifecycle in one guest and pending-read
removal in a fresh guest overlay with a fresh camera model. This isolates
the unplug test from the streaming state left by the earlier pending-close
check. The removal witness matches the capture link, USB device and host
node within the unplug guest. The split retry jobs are
`avs-55-nt40-6` and `avs-55-nt351-3`.

The AVStream close path omitted the ACQUIRE-to-STOP callback when the
client closed in ACQUIRE. The simulator left interface 1 on alternate 1
at 192 bytes per microframe and continued producing isochronous frames.
The next pin reached UVC probe before failing, with no subsequent commit
or alternate selection. [Design record 0058](../design/0058-avstream-pin-stop-on-close.md)
adds the missing state descent. The NT batch now runs a third AVSTEST
process after CYCLE in the same boot. The NT 4.0 results below include
this same-boot reopen check.

The host regression failed on the original close path because the STOP
callback never ran. With the state descent, the synthetic and fake WINUSB
v4 pin tests both capture, cancel a pending read, close, and capture
again on a new pin. After each close the tests check the allocation,
IRP, MDL, work item and pin instance counts. The v4 case also checks iso
cancellation, alternate zero, reservation release, and rejection of the
old pipe handle through the production URB handler.

## Split capture and removal readings with UVC 1.0

The single QEMU emulator reading `avs-55-nt40-6` exited 0. XP
`usbvideo.sys` ran under WDMHOST with WINUSB client interface v4 and the
simulated UVC 1.0 camera. The client received eight 160 x 120 YUY2 frames
of 38400 bytes each. All seven consecutive checksum pairs differed. The
client printed no valid presentation timestamps. The reading predates
the pin stop fix in `5b9b504` and the bag callback fix in `9fce1ee`.
It ran CAPTURE and CYCLE in the same boot and removal in a fresh
overlay. The same-boot REOPEN check was added later in `e796099`.

`nt/floppy/CAPTURE.TXT`

```text
AVSTEST: PASS 8 of 8 frames
```

`nt/floppy/CYCLE.TXT`

```text
PASS cancel on issuing thread exit
PASS STOP with another thread's read pending
PASS read after restart
PASS close from another thread
AVSTEST: PASS 8 of 8 frames
```

`unplug/floppy/UNPLUG.TXT`

```text
PASS pending read cancelled on removal: status c0000120 bytes 0
AVSTEST: PASS unplug
```

`unplug/floppy/STATUS.TXT`

```text
PASS
```

`unplug/session.log` recorded the read pending in ACQUIRE and QMP
accepting `device_del` for the camera. The host log recorded USB device 1
departing, the capture link `\DosDevices\WDMIF1` being disabled, and
surprise and final removal of node 0. `result.json` recorded no bridge
frame-time observations or v4 isochronous refusals.

The single NT 3.51 QEMU emulator reading `avs-55-nt351-3` exited 3.
`nt/floppy/CAPTURE.TXT` records eight 38400-byte frames and
`payload changed between 7 consecutive frame pairs`. Its last line
is `closing capture pin`. The guest stopped during pin close in the
object-bag free path, before the capture verdict or CYCLE. The separate
removal leg passed, cancelling the pending read with status `c0000120`
and zero bytes. The host at that point called `PFNKSFREE` as `__stdcall`.
Commit `9fce1ee` switched the call to `__cdecl` and changed bag detachment
and teardown ordering.

## NT 4.0 pin close bisection

The single NT 4.0 QEMU emulator reading `avs-55-nt40-a1` reverted
`9fce1ee` (`1c599a08`). It exited 0 and passed capture, cycle, same-boot
reopen and removal. The single reading `avs-55-nt40-b1` kept `9fce1ee`
and reverted the stop-on-close change `5b9b504` (`b5acc561`). It exited
3 after `nt/floppy/CAPTURE.TXT` reached `closing capture pin`. The
NT 4.0 reading `avs-55-nt40-7` with both changes also stopped there.

The XP DDK 5.1.2600.1106 `inc/crt/ks.h` leaves `PFNKSFREE` unqualified.
A cdecl minidriver callback leaves its argument on the stack. A
stdcall callback such as `ExFreePool` removes it. On x86 either fixed
assumption can leave the stack pointer off by four bytes. The revised
host calls through a thunk that restores the stack pointer after either
callback returns. Detachment under the bag mutex and the teardown order
from `9fce1ee` are preserved. The x86 host fixture checks stack balance
and one call per item with both conventions. The guest retests are
`avs-55-nt40-8` and `avs-55-nt351-5`.

## NT 4.0 simulated camera passes

The single NT 4.0 QEMU emulator reading `avs-55-nt40-8` used
the build from `e49771cb` and exited 0. The single retest
`avs-55-nt40-9` after `492dea7` also exited 0. Both passed all
13 checks in `result.json`.

- "camera batch passed"
- "WINUSB client v4 registered"
- "USBVIDEO imports linked and DriverEntry passed"
- "simulated camera bound and capture interface enabled"
- "AVSTEST selected the enabled capture interface"
- "camera connected with UVC 1.0"
- "UVC negotiation and isochronous stream"
- "AVSTEST returned complete changing frames"
- "cancel, STOP, restart and pending close passed"
- "same-boot reopen returned complete changing frames"
- "streaming alternate released after each capture"
- "unplug batch passed"
- "pending read cancelled at camera removal"

Both runs recorded the following PASS lines.

`nt/floppy/CAPTURE.TXT`

```text
AVSTEST: PASS 8 of 8 frames
```

`nt/floppy/CYCLE.TXT`

```text
PASS cancel on issuing thread exit
PASS STOP with another thread's read pending
PASS read after restart
PASS close from another thread
AVSTEST: PASS 8 of 8 frames
```

`nt/floppy/REOPEN.TXT`

```text
AVSTEST: PASS 8 of 8 frames
```

## Real Brio on the hosted EHCI stack

In the single NT 4.0 QEMU reading `avs-brio-nt40-2`, rdcuehci enumerated the
physical Brio 100 at high speed and WDMHOST started the video function
`USB\VID_046D&PID_094C&MI_00`. AVSTEST opened the enabled `WDMIF10` capture
interface and logged the failure in `CAPTURE.TXT`.

```text
capture pin 0
FAIL ranges on pin 0 error 122 bytes 0
AVSTEST: FAIL 0 of 8 frames
```

`debugcon.log` shows the property IRP completing with status C0000023
(STATUS_BUFFER_TOO_SMALL). AVSTEST sent a single 16 KiB range-list request.
The short list had no usable size in the completion. The host fixture
reproduces this with 300 ranges and checks zero-length and short queries,
the exact-size read, and the NT-facing warning for a minidriver's short
response with a size.

The NT 4.0 and NT 3.51 Brio retests use `/camera`. Each of CAPTURE, CYCLE
and REOPEN records the negotiated format, pin and range. YUY2 requires
complete frames of width times height times two bytes. MJPEG requires
nonempty frames within the allocator extent. Both require changing payload
checksums, a successful close, and the same mode and interface across the
three stages. CYCLE also checks a frame after restarting.

### NT 4.0 streaming timeout

The single emulator run `avs-brio-nt40-3` used rdc-winwdm `b1802039`
and the same rdcuehci image as the [X4 capture](hosted-nt-real-usb-audio.md).
QMP attached the real Brio 100 to ICH9 EHCI port 1 at 480 Mb/s, with
`usb-host` using `isobufs=16` and the default `isobsize=32`. The host
bound the Brio video function to USBVIDEO and enabled `WDMIF10`.
`CAPTURE.TXT` listed 76 ranges, 38 each for YUY2 and MJPEG. Its last
lines show the negotiated format and the pending read.

```text
video 160 x 120 bits 16 compression 32595559 sample 38400 image 38400
selected pin 0 format 2
allocator framing items 1 extent 38400 queue 2
setting state 1
queueing 2 capture reads in ACQUIRE
setting state 2
setting state 3
waiting for first capture read
```

The capture batch timed out with zero frames. `debugcon.log` records both
queued AVStream reads and a successful completion of the RUN property IRP.
Its last rdcuehci line is `usbdi: device 0: irp 804435a8 ioctl 220013`,
`IOCTL_INTERNAL_USB_GET_PORT_STATUS` in the Windows 2000 DDK's `usbioctl.h`.
The run did not record the selected streaming alternate, the corresponding
endpoint interval and packet size, isochronous URB submits or completions,
EHCI periodic descriptors, or UVC headers. The 48 lines in `qemu.log` all
report `libusb_kernel_driver_active: -12 [NOT_SUPPORTED]`. The X4 reported
the same diagnostic and moved data, with 86.42 percent of its captured
virtual isochronous IN completions empty. The cause of the Brio timeout
remains open.

The `-4` retests keep 160 x 120 YUY2 as the first choice and increase
QEMU's `isobsize` from 32 to 128 at the same `isobufs=16`. This gives
each host transfer four times as many packet slots to test whether
deeper buffering helps during gaps in Windows libusb event polling.
The trace build records the UVC isochronous endpoint descriptors, the
interface/alternate request and result, and the opened pipes. It samples
the first 32 isochronous IN URBs and one in every 512 thereafter, logging
packet counts, lengths, statuses, and candidate UVC header and EOF counts
before the URB completes to USBVIDEO. The host fixture checks that this
trace can read an EOF at a nonzero packet offset even when the controller
reports only the actual bytes transferred, and that a pending completion
continues up the same IRP. QEMU's `usb-trace.log` records SET_INTERFACE,
periodic iTD endpoint, maximum packet and multiplier fields, and virtual
USB completion statuses and lengths. Compare these with the guest trace to
locate the first missing step and measure whether the larger buffer helps.

### NT 4.0 controller transfer-size limit

In the single emulator run `avs-brio-nt40-4`, the physical Brio selected
interface 1 alternate 11, endpoint 0x81, interval 1 and
`wMaxPacketSize=0x13fc`. The selected pipe returned 3060 bytes per
microframe. The host forwarded 128 packets and a buffer of 391,680 bytes
with flags 0x05 (IN and ASAP, per the Windows 2000 DDK's `usbdi.h`).
The controller immediately completed the URBs with
`STATUS_INVALID_PARAMETER` (0xc000000d) and
`USBD_STATUS_INVALID_PARAMETER` (0x80000300). The sampled completions
recorded zero successful packets, zero packet errors counted by the
controller, and a first packet status of `USBD_STATUS_NOT_ACCESSED`.
QEMU's `usb-trace.log` records the alternate selection and no iTD events.

The EHCI WDM device layer in rdc-usb-windows (`8a03ad33`,
`src/wdm/ehci/usbdi.c:186,552-557`) takes one contiguous bounce buffer
for the full isochronous URB. `BufSize` tops out at 0x40000 (262,144
bytes). `StartReq` sets `USB_ERR_PARAM` when `BufClass(r->Len)` has no
fitting class, before calling the core's `RdcuXferSubmit`. This accounts
for the immediate rejection. In the pinned rdc-usb-core EHCI source
(`0f6bc5bd`, `src/ehci/hcehci.c:1255,1858,1931`), the packet count
limit is 128, packet capacity includes the high-speed multiplier, and
the iTD encodes that multiplier. The F10-fixed controller image's
SHA-256 matches the [X4 capture](hosted-nt-real-usb-audio.md).

The `-5` readings use AVSTEST's `/camera-mjpeg` to request the smallest
offered MJPEG format and keep the capture and lifecycle checks. With
128 packet slots, the Brio must negotiate a pipe capacity of at most
2048 bytes per microframe to fit this controller's buffer limit. For
the advertised alternates, this is alternate 9 (1984 bytes) or lower.
Read the selected alternate, submitted length and completion before
judging whether the MJPEG trial avoided the limit.

### NT 4.0 real camera pass

`avs-brio-nt40-6` was a single QEMU emulator reading with a real USB
device on NT 4.0. The x86 release `rdcuehci.sys` owned the emulated
ICH9 EHCI controller. QEMU `usb-host` attached the physical Logitech
Brio 100 (046d:094c) to EHCI port 1 at 480 Mb/s with `isobufs=16` and
`isobsize=128`. WDMHOST split the composite device and bound its
`USB\VID_046D&PID_094C&MI_00` video function to Windows XP
`usbvideo.sys`.

The run used rdc-winwdm `b6aa3ead` and the rdc-usb-windows image built
from `6aa322fa7a93febb9b19621b7516a509e947157c`. The `rdcuehci.sys`
SHA-256 recorded in `result.json` was
`9d664f0904902a2b2dd908032475ce5bdb14ef71e3a1c056fb1846b01491f4ed`.
The large isochronous URB fix needed for this camera is merged into
rdc-usb-windows `dev` as `0aa2a0f7`.

CAPTURE, CYCLE and same-boot REOPEN all opened `WDMIF10` and selected
pin 0, format 2 (160 x 120 YUY2, 16 bits per pixel, 38400 bytes per
frame). The host trace records VideoStreaming interface 1, alternate
11, with isochronous IN endpoint 0x81 at 3060 bytes per microframe.
Each stage returned eight frames with changing checksums across all
seven consecutive pairs. The client reported no valid presentation
timestamps.

All 13 checks in `result.json` passed.

- "QMP Brio port 1 high speed"
- "rdcuehci started ICH9 EHCI"
- "rdcuehci enumerated the Brio at high speed"
- "guest WINUSB bridge absent"
- "XP driver entry completed"
- "video function started"
- "STOP, restart and pending close passed"
- "guest batch passed"
- "CAPTURE returned eight valid changing frames and closed"
- "CYCLE returned eight valid changing frames and closed"
- "REOPEN returned eight valid changing frames and closed"
- "same negotiated format in all stages"
- "same enabled capture interface in all stages"

`CAPTURE.TXT`

```text
AVSTEST: PASS 8 of 8 frames
```

`CYCLE.TXT`

```text
PASS cancel on issuing thread exit
PASS STOP with another thread's read pending
PASS read after restart
PASS close from another thread
AVSTEST: PASS 8 of 8 frames
```

`REOPEN.TXT`

```text
AVSTEST: PASS 8 of 8 frames
```

## NT 3.51 pin close

NT 3.1 and 3.5 have no guest reading of the `IoInitializeIrp` fix.

The simulated-camera runs `avs-55-nt351-6` and `avs-55-nt351-7` and the
real Brio run `avs-brio-nt351-6` were single QEMU readings. All three
returned eight 38400-byte YUY2 frames at 160 x 120, with changing
checksums across seven consecutive pairs. The capture stage stopped at
`closing capture pin`, before the capture verdict, CYCLE or REOPEN.
Both simulated runs exited 3 and passed pending-read cancellation in
their separate removal guests.

The earlier `avs-55-nt351-3` reading stopped in the object-bag free
path. In `avs-55-nt351-7` and `avs-brio-nt351-6`, the text traces
show the pin Close callback returning success and final close entering
the bag drain. Several bag frees returned. Both traces end at a bag
free call with routine `801144ac`, with no matching return logged.

The STOP screen of `avs-55-nt351-7` reads
`*** STOP: 0x0000000A (0x00002C4D,0x00000002,0x00000000,0x8010D247)`.
Routine `801144ac` is NT 3.51's `IoFreeIrp`, and the stack dump shows
`IoFreeIrp` calling `ExFreePool` for item `fcd54c88`. The item lies
among the I/O manager's listed IRPs, `0x130` bytes before the IRP
`fcd54db8` of the same trace. XP's `usbvideo.sys` allocates IRPs with
`IoAllocateIrp`, adds each to its pin's object bag with `IoFreeIrp` as
the free routine and reinitializes them with `IoInitializeIrp`. The
`NTOSKRNL.EXE` of NT 3.1, 3.5 and 3.51 marks a listed IRP in the byte the
NT 4.0 DDK names `AllocationFlags`. Its `IoFreeIrp` returns a marked
packet to the list and gives any other to `ExFreePool`. Its
`IoInitializeIrp` clears the whole packet, so the bag drain at pin close
gave `ExFreePool` a list entry that is not a pool block. NT 4.0's IRPs
are pool blocks, so its `ExFreePool` takes them.

On NT 3.1 through 3.51 the hosted bindings in `src/host/hirp.c` record
each zone packet that `IoAllocateIrp` or `IoMakeAssociatedIrp` returns
(nonzero `AllocationFlags`). Each record holds the allocator's byte, size
and stack count, and the header as the wrappers last left it. The records
sit in a resident 256-entry table under a spin lock. Pool packets are not
recorded. A record counts only while the packet still shows the header
it last left and, when a completion wrapper is armed, the wrapper is
still in its slot. Any other record is stale and is dropped. A native
allocation at a recorded address replaces the record.

`IoInitializeIrp` restores the byte when the new stack count stays in
the allocation's zone class (one slot, or more than one). Across classes
it leaves the native result and logs once. The wrapped `IoFreeIrp`
restores the allocator's header, retires the record and calls the native
free. When the table is full, an ordinary zone allocation goes back to
its allocator and is replaced by an initialized nonpaged pool packet,
with quota charged when requested. An associated zone packet is returned
unrecorded, so a full table never fails the native child. Each of the two
cases logs once. A completion wrapper does not write into the slot the
kernel has popped, and a resubmitted packet whose slot still holds a
stale wrapper does not chain to it. The driver that allocated a regular IRP owns its release.
If a lower driver completes it, the allocating driver's completion
callback stops unwinding with `STATUS_MORE_PROCESSING_REQUIRED` and
retains or frees the IRP. The native synchronous FSD and device-control
builders return their own packets and are outside the table.
[Driver allocation contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioallocateirp)

All three NT 3.x reference kernels export `IoMakeAssociatedIrp`. Its
packets can come from the same zones and can be freed inside native
completion. A hosted submission from the top wraps the last slot that
native completion reaches. The wrapper calls the original callback under
the original invocation conditions, and unless that callback stops
completion it restores the allocator's header and retires the record
before I/O manager disposal. This also covers asynchronous completion by
an unhosted lower driver. A hosted call that completes or resumes a
recorded IRP with no slots left retires the record before entering the
kernel. `PoCallDriver` takes the wrapper's slot back
(`WhNt3UnwrapSlot`) before it wraps that slot itself.
[Associated IRP contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-iomakeassociatedirp)

Provenance: `src/host/hirp.c` was rewritten clean-room. The earlier file
was removed unread and the new one written from a specification. That
specification's sources are the retail NT 3.1 and 3.51 `NTOSKRNL.EXE`
exports `IoFreeIrp`, `IoAllocateIrp` and `IoInitializeIrp`
(disassembled), the public DDK `NTDDK.H` IRP layout and `IoSizeOfIrp`,
Microsoft Learn (`IoInitializeIrp`, `ExAllocatePoolWithQuota`), ReactOS
0.4.16 `ntoskrnl/io/iomgr/irp.c` (`IofCompleteRequest`), and the host's
interface, callers and `src/qa/irp_test.c`.

Guest readings of the rewritten file: the QEMU emulator legs
`hirpcr-nt31-9-r2`, `hirpcr-nt35b-9-r2` and `hirpcr-nt351-9-r2` loaded the
own KMDF and its probe drivers on NT 3.1, NT 3.5 and NT 3.51 under the
rebuilt `WDMHOST.SYS` (SHA-256
`e19adc32cb41079c7998d947f3850c297adbd4ebbc1f7e7608d9db243523f8f7`), and each exited 0 with a
PASS verdict. The earlier `-r1` legs of the same rig, NT 4.0 among them,
also passed.

The x86 `DDK/INC/NTDDK.H` references are NT 3.1 lines 6610 and
7322-7419, NT 3.51 lines 10091 and 10891-10988, and NT 4.0 lines 11684
and 12723-12828. They put Type at +0x00, Size at +0x02, StackCount at
+0x22 and Zoned (AllocationFlags on NT 4.0) at +0x27. The NT 3.50
kernel uses the same offsets. The wrappers run at or below
DISPATCH_LEVEL. WDK 7.1 `inc/ddk/wdm.h` lines 23577-23585 annotate
the initializer. NT 4.0 retains its existing bindings.

To check the associated allocator, read the PE exports with
`objdump -p NTOSKRNL.EXE` and the body with
`objdump -d --start-address=<VA> NTOSKRNL.EXE`.

| Reference NTOSKRNL.EXE | IoMakeAssociatedIrp VA | SHA-256 |
|---|---|---|
| NT 3.1 | 0x80127B76 | `3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f` |
| NT 3.50 | 0x80113BE2 | `53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58` |
| NT 3.51 | 0x8011465A | `16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1` |

xHCI98: handled by the UAS driver's private transfer-IRP pool in `src/uas/uas_mem.c`, which keeps `IoInitializeIrp` away from `IoAllocateIrp` packets.

`src/qa/irp_test.c` models zone and pool frees with real stack-slot
storage and checks pointer reuse after explicit and native completion
frees, full-table pool fallback with and without quota, retirement
after a callback frees the packet and returns success, and both sides
of the NT version gate.

`avs-nt351-fix-1` (NT 3.51) and `avs-nt351-fix-2` (NT 4.0) were single
QEMU emulator readings with the tracing host built from the earlier
shape-matching fix, the simulated UVC 1.0 camera and the same reader.
The NT 3.51 simulated-camera rerun with allocation tracking is below. Both exited 0 and passed
every `result.json` check: camera batch passed, WINUSB client v4
registered, USBVIDEO imports linked and DriverEntry passed, simulated
camera bound and capture interface enabled, AVSTEST selected the enabled
capture interface, camera connected with UVC 1.0, UVC negotiation and
isochronous stream, AVSTEST returned complete changing frames, cancel,
STOP, restart and pending close passed, same-boot reopen returned
complete changing frames, streaming alternate released after each
capture, unplug batch passed, and pending read cancelled at camera
removal. In both, `CAPTURE.TXT` and `REOPEN.TXT` gave
`AVSTEST: PASS 8 of 8 frames`, `CYCLE.TXT` gave
`PASS cancel on issuing thread exit`,
`PASS STOP with another thread's read pending`,
`PASS read after restart` and `PASS close from another thread`, and
`UNPLUG.TXT` gave
`PASS pending read cancelled on removal: status c00002b6 bytes 0` and
`AVSTEST: PASS unplug`. The NT 3.51 trace logs 24 bag frees through
routine `801144ac`, each followed by its return. The real Brio has not
been read on NT 3.51 since the fix.

`wwi-avs351-nt351-v13-1` (NT 3.51) and `wwi-avs351-nt40-v13-1` (NT 4.0)
were single QEMU emulator readings of v1.3 with allocation tracking,
the tracing host, the simulated UVC 1.0 camera and the same reader
(`WDMHOST.SYS` `3d21a0f6d5f4ab10a397f9996a09868bdaa7f21044d7e79d57af42f0e55b6c85`,
`HOSTCTL.EXE` `1341c5804724d3fd1882a70290011ca84559de81235f1e0f453d5d50ae1f91f2`,
`AVSTEST.EXE` `4327132284a0f6ee7b687b362b027a3e2f53be434be3c2fc7c5ef1670939fbbb`).
Both exited 0 and passed all 13 `result.json` checks: `CAPTURE.TXT` and
`REOPEN.TXT` gave `AVSTEST: PASS 8 of 8 frames`, `CYCLE.TXT` passed its
four cases, and `UNPLUG.TXT` gave
`PASS pending read cancelled on removal: status c00002b6 bytes 0`.
The NT 3.51 capture-guest trace logs 12 bag drains and the unplug-guest
trace 8 more, each followed by its return, with no tracker overflow, no
shape log and no STOP. `result.json` SHA-256:
NT 3.51 `bc5a00b78b11bc43a64b56fafac64eb891b73eb0b2b5b8c2f508c9ca8bf36fc9`,
NT 4.0 `0142652111c1515d67931258318eed8d09b391ff7a06b93f2d4d0e751dd7add8`.
With the simulated UVC 1.0 camera through the historical WINUSB bridge,
closing the capture pin no longer stops NT 3.51; the hosted real-Brio
rerun on NT 3.51 is owed.

## Simulated camera evidence in each run folder

- `result.json` gives the selected simulator profile, package hashes,
  per-check booleans, sample byte
  counts, checksums, reported presentation times and bridge observations.
- `nt/debugcon.log` must show `WINUSB client interface version 4, register -> 0`,
  `usbvideo DriverEntry -> 0`, the `usbvideo` USB start on `046d:094c`, and
  the enabled capture link that AVSTEST opens. The successful driver entry
  follows import resolution by WDMHOST. Read any unresolved-name lines in
  the same log if startup fails.
- `uvcsim.jsonl` must record `"uvc": "100"` on connect. It shows the
  probe, commit, alternate, actual isochronous
  stream, simulator frame sizes and disconnect. `nt/floppy/CAPTURE.TXT`
  gives the selected guest format, eight `frame` lines with byte counts
  and payload checksums, their change count and `AVSTEST: PASS 8 of 8 frames`.
- `nt/floppy/CYCLE.TXT` must show `PASS cancel on issuing thread exit`,
  `PASS STOP with another thread's read pending`, `PASS read after restart`,
  and `PASS close from another thread`.
- `nt/floppy/REOPEN.TXT` must identify the same enabled capture link and
  pass the full eight-frame check with complete, changing payloads.
  The simulator must record a nonzero VideoStreaming alternate followed
  by alternate zero for CAPTURE, CYCLE's first run, CYCLE's restart and
  REOPEN, in that order. `result.json` records the reopen samples and the
  two verdicts independently.
- `unplug/session.log` records the pending-read marker and QMP `device_del`
  for the simulated camera. AVSTEST creates the marker after verifying
  that a read remains pending in ACQUIRE. `unplug/floppy/UNPLUG.TXT` must show
  `PASS pending read cancelled on removal` with zero bytes and status
  `c0000120` (cancelled) or `c00002b6` (device removed), followed by
  `AVSTEST: PASS unplug`. The host log must show the same USB device depart,
  the capture link disabled and surprise and final removal of the same node.
  `unplug-uvcsim.jsonl` records the simulated camera events for this leg.

A guest batch ends its leg at the failed stage. Record any actual v4
refusal from `nt/debugcon.log` or `unplug/debugcon.log` and
`v4_iso_refusals` in `result.json`. A frame-time query or an early refusal
can be followed by successful capture if the driver falls back. Compare
the guest and simulator traces before attributing a failure to the bridge.

## Timed uvcsim capture

For the AVStream readings in task 5.10-R, use the timed mode and compare
each run with the simulator trace. The commands, format selection and
per-frame and verdict fields are in [Timed uvcsim capture](stream-test-programs.md#5-timed-uvcsim-capture).
