# AVStream step 4 USB and lifetime checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Camera requirements

The input was XP Professional SP3 x86 usbvideo.sys 5.1.2600.5512, SHA-256
aeb89cf43376709cdd715d844e8cbb8f2be24d39795f45f7c84f21962f3a52ab.
The two PE import readers used by qa/avstream_imports.py agreed with the
90 recorded imports. The USBD.SYS imports are USBD_CreateConfigurationRequestEx,
USBD_ParseConfigurationDescriptorEx and USBD_ParseDescriptors. Kernel imports
include IoBuildDeviceIoControlRequest, IofCallDriver and IoCancelIrp.
The import table identifies callable names. URB function codes and USB setup
packets are data and are not enumerated by this reading.
[Image provenance and import inventory](avstream-inventory.md).

For the isochronous UVC capture path, the lower stack must:

- Return device and configuration descriptors. Select the configuration and
  the video interfaces, including alternate settings, and return pipe and
  configuration handles. Select the streaming alternate setting that supplies
  the negotiated bandwidth and return its IN pipe. Support the idle alternate
  setting on stop.
- Carry endpoint-zero class interface requests in both directions for video
  controls and VideoStreaming Probe and Commit. Preserve the request, value,
  interface and entity fields, direction, returned length and status.
- Accept isochronous IN URBs and return the actual length and USBD status for
  each packet, including short, failed and zero-byte packets. Preserve the
  packet offsets and report the failed packet count. Support pipelining,
  cancellation and pipe abort, and the reset and port-status requests used for
  recovery. Keep the URB and buffer valid until completion returns ownership.
- Route IOCTL_INTERNAL_USB_SUBMIT_URB and other internal USB controls to the
  owning hub stack or NT USB PDO bridge. Preserve the USB function identity
  when the video control and streaming interfaces belong to a composite
  function. Stop and remove must allow the minidriver to drain submitted URBs.

These are transport requirements from the UVC and USB driver interfaces, with
the recovery operations included by design record 0050 section 3.5. The
imports alone do not establish the exact requests or start-frame policy of
any negotiated mode.
[USB-IF Video Class v1.1 document set](https://www.usb.org/documents?type%5B%5D=55),
[USB Video Class implementation](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/usb-video-class-implementation),
[USB configuration selection](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/how-to-select-a-configuration-for-a-usb-device),
[Design record 0050](../design/0050-avstream.md).

The driver also needs the USBDI bus interface requested via
IRP_MN_QUERY_INTERFACE, GUID B1A96A13-3DE0-4574-9B01-C08FEAB318D6. The
GUID in little-endian form occurs once in the tester image. The
rdc-usb-windows reading of the XP SP3 request records version 1 and x86
size 0x24 (docs/gap-analysis/facts.md, F12, commit
499e3a30a668998109cd0241361d07a40d023539). This supplies IsDeviceHighSpeed
for scheduling. The installed hub or PDO supplies the answer.
[USBDI version 1 interface](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbbusif/ns-usbbusif-_usb_bus_interface_usbdi_v1).

## Brio 100 descriptor reading

A single existing QEMU USB capture, brio-b4.pcap (SHA-256
79cea6669abc27025d5ff2557d7791f52db9a428091737b9a5a5265eee399c6d),
contains the device and full configuration descriptor responses for
046D:094C. Read the device and configuration GET_DESCRIPTOR responses in
the USB Linux mmap capture records (link type 220, data from offset 64).
Use the full configuration response with wTotalLength 0x0995. Walk each
descriptor by bLength and decode wMaxPacketSize little-endian.

- The device reports USB 2.0 and class/subclass/protocol EF/02/01. The
  configuration has an interface association for video class 0E, covering
  VideoControl 0 and VideoStreaming 1. The VideoControl header reports UVC
  1.00 and names streaming interface 1. VideoControl has interrupt IN 87.
- VideoStreaming alternate 0 has no endpoint. Alternates 1 through 11
  advertise isochronous IN endpoint 81 at interval 1. The capacities are
  192, 384, 512, 640, 800, 944, 1280, 1600, 1984, 2688 and 3060 bytes per
  high-speed service interval. The final five settings use two or three
  transactions per interval.
- A separate interface association covers AudioControl 2 and AudioStreaming
  3. The Windows host inventory for this capture identifies the physical
  device under USB VID 046D and PID 094C. This establishes the device ID,
  with the function grouping established by the descriptors. A target
  Windows 95 or NT video-function PDO ID has yet to be read.

## Hosted transport and lifecycle

The Windows 95 KS image sends internal USB controls to the next device in
the assigned stack. Its USBD.SYS lookup follows record 0024 and requires a
file that supplies the three imports. The hosted NT KS takes the same
path to its assigned stack. For a WINUSB bridge PDO, the host's built-in
USBD table supplies all three helpers when a USBD.SYS file is absent.
The standalone USBD.SYS also exports them. The class leaves UVC request
contents and video payloads to the minidriver and its USB stack.
[USBD.SYS library selection](../design/0024-usbd-file-before-table.md).

The NT PDO now answers the USBDI query with the version 1 layout and
the speed reported by WINUSB. Its version and speed callbacks are usable.
Bus time and bus information lack a source in the WINUSB client table and
return STATUS_NOT_SUPPORTED. The reserved direct isochronous OUT callback
also returns STATUS_NOT_SUPPORTED.

The NT PDO bridge now validates the variable-length configuration,
interface and isochronous requests used on this path. Selecting an
alternate setting invalidates the previous pipes in that interface.
Class request completion preserves the USB completion length and applies
the short-transfer flag. Isochronous IN completion returns the successful
packet lengths and the count and statuses of failed packets. Cancellation
can cross submission or completion and still returns the IRP once. The
bridge sends the existing NT PnP departure sequence from a worker when
WINUSB reports a disconnect. The PnP manager can defer final removal for
open handles. [WDM isochronous transfer contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usb/ns-usb-_urb_isoch_transfer),
[High-speed pipe capacities](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/transfer-data-to-isochronous-endpoints).

AVStream closes file and processing admission before teardown, cancels
pending work and waits for processing callbacks to leave. It calls the
minidriver while the lower attachment is usable for draining transfers.
Start and restart follow lower start. Downward device power pauses
running pins and invokes the minidriver before powering down the lower
device. Resume waits for lower D0 success before notifying the
minidriver, restoring pins and reopening admission. Hosted system sleep
and wake request D3 and D0 respectively through the assigned lower
stack. The power thread can wait while the VMM executive processes
minidriver work and USB completions.
[WDM device power order](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/handling-irp-mn-set-power-for-device-power-states),
[AVStream power and pin state](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/power-and-state-changes-in-avstream),
[AVStream PnP callbacks](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nc-ks-pfnksdeviceirpvoid).

## Camera adoption prerequisites

| Path | Missing operation or reading |
|---|---|
| NT WINUSB bridge | The bridge enumerates whole devices and has no video-function PDO for the Brio composite device. It needs function enumeration, IDs and ownership for interfaces 0-1, independent of the audio function. This change does not add a camera INF or a whole-device match. |
| NT WINUSB bridge | Version 4 SubmitIso provides ASAP transfers only, with up to 256 packets, 256 KiB and the selected endpoint's packet capacity per URB. It cannot report the actual ASAP start frame or the current USB frame. It rejects explicit frame scheduling and current-frame requests. Verify the XP driver's selected mode and its framing and pipelining against these limits. |
| NT WINUSB bridge | Abort and reset-and-clear are available through Abort and endpoint CLEAR_FEATURE. Version 4 has no controller-side reset-only, port reset or port cycle operation. The synthetic port status reflects bridge presence. Device power IRPs update the hosted PDO's state. USB bus suspend and resume on the WINUSB controller remain to be qualified. |
| Windows 95 and hosted NT hub stacks | Verify the video-function PDO ID and controller ownership in each assigned stack. Read Probe and Commit, alternate setting, speed, bandwidth, multiple in-flight isochronous IN transfers, abort/reset, unplug and power in the target guest. The host fixtures exercise the shared AVStream path and the NT bridge translation with a fake client. They do not establish the assigned hub's operation. |

The function-PDO test must enumerate both Brio functions on the assigned
stack, record their hardware and compatible IDs, select the video
configuration with interfaces 0-1 and exercise endpoints 81 and 87.
The video function must reject opening audio endpoint 86 while the audio
function retains access to it. Unplug must notify both functions and
complete their pending requests. Test the bus-interface query and the
negotiated UVC mode on each target in the same run.

No camera startup or capture reading was taken on the target guests.

## Verification

The build ran with the shared build lock on Windows. MSVC 6.0 and the
Windows 2000 headers and NT 4.0 import libraries built the hosted NT and
Windows 95 KS paths. The release and test prerequisites were built with
the normal kit settings from the build guide. The final class and host
images were rebuilt with `python -B src/installer/build_msvc.py class host`.

`make check` passed on the Linux host. The USB bridge fixture used the
production NT PDO handlers with a fake WINUSB table and test kernel.
It exercised USBDI speed lookup, configuration and alternate settings,
stale pipes, class IN and OUT control, allowed and rejected short control
results, failed controls, partial and failed isochronous IN, abort,
reset-and-clear and cancellation during submission and completion. The
AVStream fixture sent the USB IOCTL and bus-interface query to the
assigned lower device and covered start, query/cancel, stop and restart,
cancellation of admitted control and stream requests, surprise and final
removal with a processing callback held, and system suspend and resume.
It also verified that a failed or pending lower wake did not reopen I/O.
The import check that runs with `make check` read 24 images with zero
failures.

`make imports` passed for 40 images. `make imports-package` passed for
22. `make nsis-check` passed with every packaged file matching its build
input, including all 165 files in the largest variant. The Windows 95 KS
image resolves all 70 of its imports against
WINWDM's export surface. The NT camera import gate, run as in the step 1
record, resolved 90 of 90 names on NT 3.1, 3.50, 3.51 and 4.00 with the
built-in USBD table and again with the standalone USBD.SYS file. Each
catalog also supplies IoCancelIrp, PsCreateSystemThread and
PsTerminateSystemThread. `check-text.py`, `check-lists.py` and
`check-kits.py` passed. [Build guide](../build.md),
[Step 1 catalog inputs](avstream-step-1.md#camera-imports).
