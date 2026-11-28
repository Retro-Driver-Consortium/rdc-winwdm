# First NT AVStream camera guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 5.5-R, [design record 0050, sections 5 and 7](../design/0050-avstream.md),
covers these two single QEMU readings on NT 4.0 and NT 3.51. The rig is
prepared for `avs-55-nt40-1` and `avs-55-nt351-1`. Guest results are pending.

## Inputs and setup

Use the NT bases, `harness.py`, its NT helpers, `USBINST.EXE`, `WINUSBNT.SYS`
and `UVCSIM.PY` of the 5.3-R stream rigs. The reader pins their SHA-256
hashes. Install WINUSB in a fresh overlay and boot a second overlay backed
by the first. The guest gets a single xHCI controller and a simulated
high-speed UVC 1.1 camera on its first port through QEMU usbredir. The
model presents one video function, with VideoControl 0 and VideoStreaming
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
and build `host` with `--usb-bridge-trace` into a separate output directory.
Supply `AVSTEST.EXE`, `HOSTCTL.EXE`, and the tracing build of `WDMHOST.SYS`
in the package directory. The tracing build records existing bridge
answers for frame-time requests and refused isochronous submissions. The
reader records the hashes of the package, camera, bases and prior rig
inputs in each result.

Use `python -I -B src/qa/avstream_camera_read.py --help` for the reader's
arguments. The queue wrapper passes the job's QMP port. The simulator
uses the next port. The jobs use the local machine because the matching
bases, prior rig and test input are available there and this run uses no
remote staging. `--prepare` creates and checks the floppy inputs without
booting a guest.

## Evidence in each run folder

- `result.json` gives the package hashes, per-check booleans, sample byte
  counts, checksums, reported presentation times and bridge observations.
- `nt/debugcon.log` must show `WINUSB client interface version 4, register -> 0`,
  `usbvideo DriverEntry -> 0`, the `usbvideo` USB start on `046d:094c`, and
  the enabled capture link that AVSTEST opens. The successful driver entry
  follows import resolution by WDMHOST. Read any unresolved-name lines in
  the same log if startup fails.
- `uvcsim.jsonl` shows the probe, commit, alternate, actual isochronous
  stream, simulator frame sizes and disconnect. `nt/floppy/CAPTURE.TXT`
  gives the selected guest format, eight `frame` lines with byte counts
  and payload checksums, their change count and `AVSTEST: PASS 8 of 8 frames`.
- `nt/floppy/CYCLE.TXT` must show `PASS cancel on issuing thread exit`,
  `PASS STOP with another thread's read pending`, `PASS read after restart`,
  and `PASS close from another thread`.
- `nt/session.log` records the pending-read marker and QMP `device_del`
  for the simulated camera. AVSTEST creates the marker after verifying
  that a read remains pending in ACQUIRE. `nt/floppy/UNPLUG.TXT` must show
  `PASS pending read cancelled on removal: status c0000120 bytes 0` and
  `AVSTEST: PASS unplug`. The host log must show the same USB device depart,
  the capture link disabled and surprise and final removal of the same node.

When the camera stage fails, the guest batch ends the leg at the failed
stage. Record any actual v4 refusal from `nt/debugcon.log` and
`v4_iso_refusals` in `result.json`. A frame-time query or an early refusal
can be followed by successful capture if the driver falls back. Compare
the guest and simulator traces before attributing a failure to the bridge.
