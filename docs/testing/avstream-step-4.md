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
