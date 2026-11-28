# AVStream Step 3 streaming checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Build-host reading for [design record 0050](../design/0050-avstream.md),
sections 3.3, 3.4 and 6. The target build used MSVC 6.0, the Windows 2000
DDK declarations and the NT 4.0 import libraries as in
[the build guide](../build.md). The Windows 95 library uses the Windows 2000
DDK import libraries. The x86 ABI fixture checks the framing and clock
layouts, including the `IKsReferenceClock` vtable pointer at offset zero
and all nine stdcall method slots. The same fixture compiled with the
project declarations and with the reference `ks.h` and `basetyps.h` from
the XP DDK named in [AVStream provenance](../legal-provenance.md#avstream).
Use the [Step 1 reference compile](avstream-step-1.md#target-abi) with
`stream_lock_trace=False` in the build arguments.

## Stream and processing fixture

From the repository root run `python -B src/installer/build_msvc.py`.
From `src` run `make check`. The `avstream_objects_test` fixture uses the
production file, request, frame, processing, clock and allocator code over
the checked host kernel.

- A read carried variable header sizes and an empty frame, followed by a
  separate read. The fixture counted remaining capacity across both requests,
  advanced within and across frames, checked first and last links to the IRP,
  and verified that the returned header kept its data address and extension.
  Zero-sized header arrays, zero header sizes, invalid byte counts, a null
  data address and a failed user page lock were rejected. The old NT
  page-base mapping convention was exercised with unaligned addresses.
  Both offset-advance calls kept a partial frame with `Eject=FALSE`,
  moved on exact exhaustion, and moved early with `Eject=TRUE`.
- The leading and trailing edges advanced independently. A clone retained
  its offsets and held a frame after both edges passed it. FIFO kept the
  second completed request queued until the first could return. A cancelled
  user read called the clone's cancel handler at dispatch level, held both
  mappings until the edge and clone were released, and completed once.
- An original pin-centric video callback supplied two counted 2-by-2,
  24-bit frames through `IOCTL_KS_READ_STREAM`. The fixture checked every
  byte and the sample time, duration and end-of-stream indication through
  the same AVStream dispatch installed in the target build. It exercised
  the RUN-only, explicit-attempt and dispatch-level flags, the processing
  mutex, a closed gate, callback re-entry and STOP with a pending read.
  The pin state and reset callbacks acquired and released processing and
  requested a synchronous attempt. The pass ran from queued work. An
  undersized frame set the stream IRP status to `STATUS_BUFFER_TOO_SMALL`
  with zero returned bytes and drained both mappings.
- The filter-centric fixture selected an input, an output and a frame-optional
  pin in separate factory entries. A required RUN pin held off the filter
  while paused. Excess input bytes left both frames queued. A later attempt
  transferred three bytes, terminated the output frame, returned the read
  header size and reported three bytes written on the input IRP. The
  state callback requested filter processing while holding filter control.
  For the output pin with a distinct trailing edge, the byte count
  reached zero at the leading edge while the clone and trailing edge
  retained the frame. The read returned after both released it.

The bounds are 64 KiB of header bytes per IRP, 64 queued frames and 32 MiB
charged per pin, with at most 16 MiB for a frame. Charges include page
overhead. Separate requests exercised the aggregate frame and byte caps.
Each cap rejected a further request and cancellation restored capacity.
Filter processing admits up to 64 factories and 64 pin instances in a
snapshot. Control and capture dispatch follow the XP DDK and the
[stream pointer](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/leading-and-trailing-edge-stream-pointers)
and [processing gate](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/flow-control-gates-in-avstream)
contracts.

## Clocks and allocators

- The host clock uses the reported kernel tick increment in 100 ns units.
  Stream time accumulates in RUN, freezes in PAUSE and resets in STOP.
  The fixture observed the fake kernel's 1 ms resolution, correlated time,
  a position notification after resume and a reference retained through pin
  close. It checked discontinuity and that a paused sample received no
  class-supplied valid timestamp. A custom clock supplied its own correlated
  time, resolution, arm and cancel callbacks and drove interval notifications.
- The framing query returned the live descriptor's framing. The fixture
  rejected a bad range step, alignment, excess queued count, DMA flag and
  unsupported memory class. It allocated and freed aligned frames through
  both the default and custom system-memory allocators. Free failed while a
  frame was in flight and custom allocator close waited for cancellation and
  the frame's return before calling Free and DeleteAllocator. Each fixture
  ended with its requests, allocations, mappings and object references drained.
  Two allocator files shared one pin's 64-frame and 32 MiB limits.
  Closing one file restored allocation capacity to the other.

Clock selection uses class-owned clock files. The clock file offers position
and interval notifications, sampled at the host tick with any provided
minidriver timer callbacks. Framing supports standard system-memory transport
with caller-supplied frames and kernel allocator files. The class diagnoses
unsupported DMA, splitter and required memory classes during pin open.
[Clock property](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/ksproperty-stream-masterclock),
[allocator framing](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/ksproperty-connection-allocatorframing-ex).

## Target images and camera import gate

WDMHOST and both KS images supply the 19 Step 3 names. They also supply
`KsPinGetTrailingEdgeStreamPointer` and `KsStreamPointerLock` for the
trailing-edge and unlocked-pointer contracts. The hosted binding fixture
resolved streaming, object and legacy names through the host table and
refused an unknown spelling without using a loaded KS module.

`make check` passed. `make imports` checked 44 images and
`make imports-package` checked 22. `make nsis-check` and the text,
shared-list and toolchain checks passed. On each NT target catalog,
`KS.SYS` resolved all 47 imports and `WDMHOST.SYS` resolved all 115.
The WINWDM loader tables supplied all 68 imports of the Windows 95 KS
library. The staged `AUDIO/KS.SYS` matched the built image byte for byte.
The early NT standalone image still requires WDMHOST to initialize
hosted minidrivers on those systems.

Run the camera gate from `src` against the NT images named in
[Step 1](avstream-step-1.md#camera-imports) and the tester-supplied XP SP3
camera image.

~~~text
python3 -B qa/avstream_imports.py --exports <NT-image-root> --camera <XP-SP3-usbvideo.sys>
~~~

| Catalog | Resolved |
|---|---:|
| NT 3.1 | 90/90 |
| NT 3.50 | 90/90 |
| NT 3.51 | 90/90 |
| NT 4.0 | 90/90 |

The gate passed with the hosted USBD table and again with the built
`USBD.SYS` selected by `--usbd`. No guest or hardware readings were run.
USB device startup and capture remain guest test work.
