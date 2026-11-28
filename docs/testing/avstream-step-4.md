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
The standalone USBD.SYS also exports them. The AVStream lifetime
paths covered here are those of `WDMHOST.SYS` and `WIN95/KS.SYS`. On
standalone early NT, `KS.SYS` exports `KsInitializeDriver` but returns
`STATUS_NOT_SUPPORTED` for AVStream minidriver registration. Early native NT
has no WDM PDO and interface provider. The NT lifecycle leg uses WDMHOST. The class leaves UVC request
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
open handles. Each arrival is published only while its generation is
present. USB PDOs use separate names outside the PCI reservation table.
At final node release, a worker deletes the PDO and its symbolic link.
USBDI interface references and queued control requests keep the PDO
extension alive while they use it. [WDM isochronous transfer contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usb/ns-usb-_urb_isoch_transfer),
[High-speed pipe capacities](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/transfer-data-to-isochronous-endpoints).

AVStream closes file and processing admission before teardown, cancels
pending work and waits for processing callbacks to leave. It calls the
minidriver while the lower attachment is usable for draining transfers.
Start and restart follow lower start. A lower query or cancel failure is
returned to PnP and clears the matching local query state. Removal closes
admission before waiting for queued power or pending start to drain.
Downward device power pauses running pins and invokes the minidriver before powering down the lower
device. Resume waits for lower D0 success before notifying the
minidriver, restoring pins and reopening admission. Hosted system sleep
and wake notify the lower system stack before requesting D3 or D0.
The worker waits for the device IRP as part of the same hosted transition.
If it cannot allocate the device IRP, it fails the system request before
forwarding it and leaves the current system and device states in place.
A failed device wake leaves the device closed while the successful lower
system notification still succeeds. A repeated working-state notification
can retry the wake. The power thread can wait while the VMM executive
processes minidriver work and USB completions.
[WDM system power policy](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/handling-a-system-set-power-irp-in-a-device-power-policy-owner),
[WDM device power order](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/handling-irp-mn-set-power-for-device-power-states),
[AVStream power and pin state](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/power-and-state-changes-in-avstream),
[AVStream PnP callbacks](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nc-ks-pfnksdeviceirpvoid).

## Camera adoption prerequisites

| Path | Missing operation or reading |
|---|---|
| NT WINUSB bridge | The bridge enumerates whole devices and has no video-function PDO for the Brio composite device. It needs function enumeration, IDs and ownership for interfaces 0-1, independent of the audio function. This change does not add a camera INF or a whole-device match. |
| NT WINUSB bridge | Version 4 SubmitIso provides ASAP transfers only, with up to 256 packets, 256 KiB and the selected endpoint's packet capacity per URB. It cannot report the actual ASAP start frame or the current USB frame. Explicit frame scheduling is rejected. Legacy current-frame URBs return the placeholder zero. The bridge requires the first accepted submission per selected pipe at PASSIVE_LEVEL. Verify the XP driver's scheduling, framing and pipelining against these limits. |
| NT WINUSB bridge | Abort and reset-and-clear are available through Abort and endpoint CLEAR_FEATURE. The existing reset-only answer calls endpoint abort and acknowledges success. Port reset and cycle acknowledge a present device. Frame zero, reset acknowledgements and synthetic port status are compatibility answers. The WINUSB interface supplies no actual frame counter, port reset or port cycle operation. Device power IRPs update the hosted PDO's state. USB bus suspend and resume on the WINUSB controller remain to be qualified. |
| Windows 95 and hosted NT hub stacks | Verify the video-function PDO ID and controller ownership in each assigned stack. Read Probe and Commit, alternate setting, including idle alternate selection on stop, speed, bandwidth, multiple in-flight isochronous IN transfers, abort/reset, unplug and power in the target guest. The host fixtures exercise the shared AVStream path and the NT bridge translation with a fake client. They do not establish the assigned hub's operation. |

The function-PDO test must enumerate both Brio functions on the assigned
stack, record their hardware and compatible IDs, select the video
configuration with interfaces 0-1 and exercise endpoints 81 and 87.
The video function must reject opening audio endpoint 86 while the audio
function retains access to it. Unplug must notify both functions and
complete their pending requests. Test the bus-interface query and the
negotiated UVC mode on each target in the same run.

No camera startup or capture reading was taken on the target guests.

## Verification

The Windows build ran with the shared build lock. The hosted NT and
Windows 95 KS paths were built with MSVC 6.0, the Windows 2000 headers and
NT 4.0 import libraries. The x86 USB ABI assertions compiled against the
DDK headers. The same assertions checked the fixture's host-sized
layouts for the raw control, class request and isochronous URB fields.
The Windows 2000 DDK's `usbdi.h` places `SetupPacket` after `UrbLink`
and `hca`, at x86 offset 72.

The Linux host's USB fixture drove the production bridge with a fake
WINUSB client. It exercised device and configuration descriptors, speed,
raw control setup packet decoding, class IN and OUT setup packets, short
and failed controls, multi-interface configuration selection, failed
configuration and alternate selection with rollback, and pipe handle
invalidation after selecting the idle alternate. It checked first
submission at PASSIVE_LEVEL, the URB status for elevated-IRQL rejection,
retry after a failed first submission, two in-flight isochronous URBs
completed out of order, uneven packet
offsets and lengths, and short, failed and zero-byte packets. Cancel,
abort and the legacy reset, stall, frame and port answers were also
checked. Disconnect before and after PDO publication, reuse of an ID
during descriptor reads and 70 further arrival/departure cycles were
exercised with fake PDO allocation and departure.

The Linux AVStream fixture verified internal USB control and bus
interface routing, start and restart, failed query and cancel in both
PnP paths, and pending start and pin create during removal. It exercised
surprise and final removal with processing held and pending work
cancelled, including an already queued wake. A failed device wake left
admission closed while completing the system notification successfully.
An injected device IRP allocation failure left the system request unforwarded.
A lower system power failure released the reserved device IRP. Both failures
left the system and device working with the pending stream request intact.

`make check` passed, including its import check of 25 images.
`make imports` passed for 44 images and `make imports-package` passed for
22. The imported power thread routines were present in WDMHOST.SYS and
WIN95/KS.SYS. The standalone KS.SYS had neither power thread import.
`check-text.py` and `check-lists.py` passed.

Guest readings still owed include selection of the idle alternate by
the real minidriver at stop, negotiated probe and commit, composite
function IDs and ownership, and pipelining through an assigned hub or
WINUSB controller. The host fixture covers their bridge mechanics where
described above. [Build guide](../build.md),
[Step 1 catalog inputs](avstream-step-1.md#camera-imports).
