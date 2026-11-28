# AVStream step 4b NT WINUSB provider and Brio reading

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Version 4 source reading

The stage 4 host consumes a function table exposed by the separate
`winusbnt.sys` provider. Its version 4 SubmitIso entry accepts an
asynchronous isochronous request with per-packet results. No entry
passes a requested frame or returns the scheduled frame. The EHCI
implementation already assigns a frame to the underlying USB_XFER in
`hcehci.c` (SHA-256
`9a0a22c8ee2f5b0e652323254fc55ab1405034fbf9d639330f8fd9d3c64940ef`),
and a provider extension can expose it. The current-frame and bus
information URB paths are in WDMHOST's `husb_urb.c`, while the
hardware clock and port operations must reach the provider.

The provider's configuration reads cap the data at 2048 bytes.
The captured Brio configuration declares 2453 bytes. The provider also
looks up a generic pipe by its endpoint address without checking the
active alternate setting. On the Brio, address 81 occurs in eleven
streaming alternates, with different capacity. The provider binds
native interface drivers before offering devices to its generic
clients. A new function path needs to decide ownership before those
bindings or use a new attachment. These are source findings.
[Version 5 design and version 4 source identifiers](../design/0026-winusb-beside-the-host.md#7-version-5-client-interface-for-hosted-video-capture),
[Stage 4 Brio descriptor reading](avstream-step-4.md#brio-100-descriptor-reading).

A reread of the existing capture verified its SHA-256 and walked the
2,453-byte configuration by bLength. The function codes are 0E/03/00
for video and 01/02/00 for audio. The video IAD starts at interface 0
and the audio IAD at interface 2, each covering two interfaces. Video
uses interrupt IN 87 and isochronous IN 81. Audio uses isochronous
IN 86. These determine expected function IDs and endpoint ownership in
the proposed bridge. The guest PDO answers are still owed.

## Step 4 baseline verification

Built the existing NT host and release images with MSVC 6.0, the
Windows 2000 DDK headers and NT 4.0 DDK import libraries while holding
the shared build lock. The Linux host's `make check` passed, including
the existing fake WINUSB client fixture for class controls, alternate
settings, isochronous IN and cancellation, and the import scan of 23
images. `make imports` passed for 44 images. `make imports-package`
passed for 22 images. The text and lists checks passed.

These runs establish the step 4 baseline.

## Version 5 consumer verification

The fake WINUSB provider in usb_bridge_test runs through make check.
It exercises exact v3 and v4 table prefixes, truncated or missing
slots, a rejected v5 registration, and the legacy audio, storage
control and bulk/interrupt routes. The v5 fixtures exercise the Brio
match view and the production function PDO constructor. With the PnP
tree and driver start simulated, the fixture checks both nodes' IDs,
withdrawal before publication, sibling rollback, and enumeration after
a failed or absent driver start. Descriptor cases cover a 4096-byte
configuration, malformed lengths and IAD ranges, repeated alternates,
duplicate or shared endpoints, invalid endpoint addresses and periodic
parameters, and an alternate declaring 31 endpoints. The fixture also
checks selection, deselection, interface and endpoint isolation,
unsupported descriptor recipients, scheduled frame zero, ASAP, mixed
packet results, cancellation and counted bus information.

A simulated successful port reset completes a pending transfer and
keeps both PDOs, tokens, configurations, alternates and usable pipe
handles. The timeout and cycle cases also run. Full stop waits for a
legacy descriptor read before unregistering. Function-only stop waits
for an active function call, reaps a pending transfer and leaves the
legacy client registered. The provider implementation and the physical
Brio guest readings are still owed.

## Physical Brio guest reading

Use local QEMU with the rig's ICH9 EHCI controller and its companion
UHCI functions. Start with NT 4.0, then
repeat on NT 3.51. Use a fresh guest image or overlay for each run.
Stage the matching WDMHOST and WINUSB provider and the tester's XP SP3
x86 usbvideo.sys identified in the stage 4 record. Start WINUSB before
WDMHOST connects to its client device. Use the IAD capture above to
identify the tester's USB\VID_046D&PID_094C&MI_00 binding. Stage it before
function registration so WDMHOST has a video match for its callback.
Use a test capture client that opens the hosted KS filter and reports
completed frame data.
A fixture or driver for USB\VID_046D&PID_094C&MI_02 can check the independent
audio path. Verify the IDs returned by each PDO.

Use both attachment orders. In the first, keep the camera disconnected
until WINUSB owns EHCI and WDMHOST has registered using the full v5 table.
In the second, attach the camera to WINUSB-owned EHCI before WDMHOST
registers. Verify that native/legacy ownership continues without a
function PDO when registration completes. Detach, let ordinary
departure finish, and reconnect on the same EHCI path. Verify that the
new attachment has both function PDOs and is inaccessible through the
legacy API, including with a v4 client. Record the ownership transitions
and exercise unrelated legacy audio, storage and network traffic with
the extended host.

Use the QMP `usb-host` attachment method from the real Sound Blaster X4
rig. Its guest uses hosted EHCI and disables winusbnt, so use its
physical device attachment method with a camera-specific guest setup.
On the QEMU host, make the physical Brio available to libusb and reserve
it for the reading. Use one healthy, unambiguous 046D:094C match and
stop competing host uses of the device. The Windows host's PnP inventory
listed one present Brio 100 at that VID/PID, using the WinUSB service
with ConfigManagerErrorCode 0. Confirm QEMU can open the device before
starting the run. With the controller's bus
named `hc.0`, issue:

```json
{"execute":"device_add","arguments":{"driver":"usb-host","id":"brio","bus":"hc.0","port":"1","vendorid":1133,"productid":2380,"pcap":"brio-usb.pcap"}}
```

Confirm 480 Mb/s with QEMU `info usb`, with EHCI still owning the port.
Record the QMP arguments and USB listing. The X4 rig used libusbK and
`isobufs=16` on the host, and its `device_del` run crashed the host libusb DLL.
Record the host binding and isochronous buffer settings used for the
Brio. Record detach as unread if the backend prevents a clean removal leg.

The guest reading should capture:

- Both function PDOs and their IDs, with the video driver bound to MI_00.
  Video access to audio endpoint 86 must fail and the audio function
  must retain access to that endpoint.
- Successful USBDI 1 queries for speed, time and bandwidth, Probe and
  Commit, the selected streaming alternate and its validated endpoint
  capacity. Log the requested and actual starts for the ISO modes used,
  packet results and multiple URBs in flight. Check that the capture
  client receives valid video frames for the negotiated format.
- Stop, with pending transfers drained and video streaming alternate
  zero selected, and a fresh stream on restart. Exercise host-only
  reset separately from endpoint stall clearing. Exercise port reset
  with both functions present, verifying restoration of configuration,
  alternates and handles and completion of the old pending URBs. Then
  cycle the port and verify fresh PDO identities. If possible, unplug
  during capture and verify completion and departure of both functions.
- Keep the component revisions and hashes, negotiated table version and
  size, host-system events, guest serial and controller logs, QEMU logs
  and the USB packet capture beside the verdict.

No physical Brio guest reading is recorded here.
