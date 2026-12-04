# AVStream step 5 NT capture transport

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This step implements the NT part of sections 5 and 6 of [design record
0050](../design/0050-avstream.md). The Windows 95 OSR2 reading below uses
the AVSTEST WDMKIT transport from design record 0053.

## Capture client

```text
AVSTEST [/driver NAME | /path LINK] [/pin N] [/format N] [/frames N]
        [/out FILE] [/synthetic] [/lifecycle | /exit-active]
```

AVSTEST reads the host's enabled capture interfaces and opens a
`\\.\WDMIF<n>` link. `/driver` selects the host's recorded driver name.
`/path` supplies a filter link directly. The client lists output capture
pins and their ranges and intersects the first usable VIDEOINFO or
VIDEOINFO2 range within the selected pin and format indices. Both indices
are zero-based. It opens the negotiated pin relative to that filter via
`NtCreateFile`, queries extended allocator framing, and sets ACQUIRE,
PAUSE and RUN. The read queue has up to two overlapped operations. The
client defaults to eight frames.

Each successful read must return the expected stream-header byte count,
data address and extent, a nonempty frame within that extent and an intact
guard after the buffer. The client enforces the negotiated fixed sample
size when the format declares one. It prints each byte count, payload
checksum and valid presentation time, and counts changes between consecutive
payload checksums. Use `/synthetic` for the counted test pattern. It checks
each byte offset, the frame number in the payload and the synthetic time and
duration. `/out` creates a file containing the first frame's negotiated
`KSDATAFORMAT` and its format extension followed immediately by the frame
bytes. The format's first 32-bit little-endian field gives the byte offset
where the frame starts.

`/lifecycle` starts filter close on a helper thread before capture. After
capture it exercises cancellation on the issuing thread's exit, STOP with
another thread's read still queued, capture after restart, and pin close
from another thread with a pending read. It uses ACQUIRE to hold the reads
below the processing threshold. `/exit-active` exits the process with
an open filter, open pin and a held read, leaving cancellation and handle
cleanup to NT. A subsequent capture on the same filter can check that the
pin was reclaimed. The tool bounds waits for asynchronous completions
before ending the process.

## Host fixture

From `src` run `make check`. The `avstream_objects_test` fixture runs
the production AVStream dispatch over the checked host kernel and uses
the Step 3 counted video processing callback. Its NT-style user requests
exercise:

- Video range enumeration and intersection, a malformed range size, a
  truncated relative create, a foreign parent, an exhausted pin instance and
  a new open refused during parent teardown. The existing pin keeps its
  parent alive through filter cleanup and deferred close.
- A two-header read with odd addresses and a header array crossing a page,
  using the old NT page-base mapping convention. Each RGB24 sample arrives
  in three processing chunks. Completion returns both headers together,
  with the caller's data addresses, byte counts, counters, sample bytes and
  guard bytes checked. Truncated arrays and oversized data use are refused.
- Cancellation on a different thread while a second read stays queued,
  STOP giving back that second read, a new completed frame with a timestamp
  beyond the 32-bit limit after restart, and cleanup and close on another
  thread with two live reads. The fixture checks single completion and
  that mappings, file contexts and object references drain. It exercises
  the I/O handed to the driver by NT.

The `guestVideoBinding` case starts the synthetic guest driver's
production binding, enables its capture interface, intersects its format
and creates the pin in UserMode. A KernelMode read stays held in ACQUIRE
and completes after PAUSE and RUN. The fixture checks the sample length,
timestamp, byte pattern and guards, then cleans up and closes the pin and
filter.

## Build and packaging

The Win32 target uses Open Watcom 2 and the runtime from `src/rt`. From the
repository root run `python -B src/installer/build_msvc.py w32`. Like
STRMTEST, AVSTEST is collected with the guest test tools by
`src/installer/collect_rc.py`. The link map is covered by the runtime
check and `make imports` holds the executable to
`scripts/imports/avstest.exe.allow`. The PE is x86 with console subsystem
version 3.10. Its 24 static imports are present in the KERNEL32 and ADVAPI32
tables read from NT 3.1, 3.50, 3.51 and 4.0. The client resolves
`NtCreateFile` at run time.

The target build passed on Windows and through the Makefile on x86-64
Linux. The Linux host ran `make check`, including the capture fixture,
and read 24 import lists. `make imports` read 41 images, including
AVSTEST, and `make imports-package` read 22 images. Every checked image
passed. The NSIS, runtime map, text, roadmap, fragment and toolchain
checks passed. The guest tools collector's 20 Linux tests passed. The
collected AVSTEST and STRMTEST matched their built images and manifest
entries by size and SHA-256. A Windows build-host smoke run rejected
an invalid frame count with exit 2 and a missing filter path with exit 1.

## NT camera readings

The [NT camera record](avstream-nt-camera.md) holds the QEMU readings
under record 0050, section 7. On NT 4.0, the simulated UVC 1.0 camera
passed capture, lifecycle, same-boot reopen and removal with a pending
read through the historical WINUSB bridge. The two jobs
(`avs-55-nt40-8` and `avs-55-nt40-9`) were single readings. The single
NT 4.0 reading with the real Logitech Brio 100 (`avs-brio-nt40-6`)
through `rdcuehci.sys` under WDMHOST passed capture, lifecycle and
same-boot reopen. The hosted Brio path still owes unplug with a pending read.

On NT 3.51, each of the two simulated-camera runs and the real Brio
run was a single QEMU reading. Both cameras delivered frames, and the
simulated camera passed its separate pending-read removal checks. Pin
close stalled before lifecycle and same-boot reopen. The hosted
synthetic stream and process exit with active I/O remain owed on NT.
See the [later-release coverage list](untested-later-release.md#windows-nt-31-to-40-later-release).

## Windows 95 OSR2 WDMKIT reading

The single local QEMU emulator reading `avs-c-osr2-avs-1` passed with
`WKAVST.SYS` bound through the hosted `KS.SYS` and the QA WDMKIT image.
`AVSTEST.EXE /synthetic /lifecycle /frames 6` checked six patterned
frames, the capture states, cancellation of one of two held requests,
capture after STOP and restart, and a successful pin `Connect` on a
freshly opened filter after filter-before-pin close. The job exited 0. The
[gateway test record](gateway-stream-pins.md#windows-95-osr2-synthetic-avstream)
records the build, guest, and proving lines. The OSR2 camera reading and
the release-image gate (question 323) remain owed.
