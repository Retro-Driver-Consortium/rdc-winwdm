# Windows 95 video gateway test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Build and host checks

The Windows build used MSVC 6.0 with the Windows 2000 DDK headers and the NT 4.0 DDK import libraries, NASM and JWlink for the VMM images, and Open Watcom 2 for STRMTEST.EXE and AVSTEST.EXE. The Make checks ran in WSL under the build lock.

The model in `make check` links the record 0053 gateway with the hosted I/O manager, scheduler, file objects and test platform of record 0029. The disabled models refuse the probe and all eight video requests. The supported model returns the full version-2 reply, refuses an unknown function on a bound handle and returns 1306 for an unknown version on every versioned request. The client probe rejects level 1, a shortened reply and a missing capability bit. The model checks private KernelMode PROPERTY GET and SET, a zero-byte SET reply, a size inquiry, and the UserMode CREATE options, access and related-file behavior. It exercises generic METHOD_NEITHER refusal, the allowed property layouts, range and quota arithmetic, process and handle identity and stale tokens.

The model sends the requests produced by STRMTEST's pin property builder through the gateway. The class receives CTYPES as a bare KSPROPERTY and CINSTANCES as a KSP_PIN. The gateway refuses CTYPES with a pin tail, an unreadable input and nonzero Reserved fields in KSP_PIN, KSDATARANGE and KSDATAFORMAT. It accepts the fixture's private major format with SPECIFIER_NONE.

The final `make check` run passed. The supported gateway model runs with
both `WK_KIT_LOAD` and `WK_GATE_VIDEO_TEST`, compiling the QA diagnostics
and verifying the long WAIT messages for timeout (1460) and close-driven
abort (995). It ran 586 checks. The release and load-only gateway models
ran 163 checks each. All three had zero failures.

The capture cases check private header and frame addresses, basic and extended scalar metadata, invalid completion lengths and frame results, and the 614400-byte sample drained in three chunks. A three-header basic request and a four-header extended request both complete, drain in order with distinct metadata and payloads, and are accepted. The four-header request uses the full 44-byte SUBMIT input. A DRAIN output remapped read-only after the entry check is refused at copy-out with its sentinels intact. A refused count-page write after a chunk copy also leaves the cursor at the same offset for retry. The scheduler cases cover a WAIT held past the ordinary 30-second watchdog, a timeout followed by completion, separate wait and copy ownership, cancellation before dispatch and after dispatch, cancellation claimed during entry to dispatch, a close before an open copies its input, closed bindings and late driver completion. The tests replenish the charged frame bytes and request places, exercise the seventh read and eighth ordinary place, and force the generation through carry and retirement. The process-exit case models VWIN32's per-handle notices and a WAIT that returns. The host model has no VWIN32 ring-0 thread unwind.

The image and repository checks also passed.

| Check | Result |
|---|---|
| MSVC and Open Watcom builds | VMM release and QA images, test drivers, STRMTEST.EXE and AVSTEST.EXE built |
| `make imports` | 53 images checked, including WKAVST.SYS, zero failures |
| `make imports-package` | 24 images checked, zero failures |
| `make nsis-check` | Standalone WPA and three desktop installer variants compiled and their payloads matched the build |
| `scripts/check-text.py` and `scripts/check-lists.py` | Both passed |

## Windows 95 OSR2 synthetic AVStream

Job `avs-c-osr2-avs-1` passed in a single local QEMU emulator reading with
the package built from `7830cd88c6dc15d2546d898c346979a21e60f2b7`. The
OSR2 guest used the QA `WINWDM.386`, the project's `KS.SYS` and
`WKAVST.SYS` on QEMU's PCI EDU device. The debug log records the hosted
library load and the fixture's successful entry.

```text
WINWDM loader: library ks.sys loaded, DllInitialize succeeded
WINWDM PnP: WKAVST.SYS: DriverEntry returned 00000000
```

`AVSTEST.EXE /synthetic /lifecycle /frames 6` discovered the enabled
`WDMIF#{65E8773D-8F56-11D0-A3B9-00A0C9223196}#001\GLOBAL` interface and
selected pin 0, format 0 (4 by 1, 24-bit uncompressed video). The client
checked the frame pattern and timing on six 12-byte samples. It set ACQUIRE,
PAUSE and RUN for capture, then held two reads, cancelled one and returned
the other on STOP. It checked another sample after restart and closed the
pin. On a freshly opened filter, `PIN_CINSTANCES` reported a positive
`PossibleCount` and a `CurrentCount` of zero, the initial per-filter
count. The successful `Connect` on that filter shows that a new pin
could be opened after filter-before-pin close. The serial log records
the lifecycle checks.

```text
filter close started before capture on its pin
payload changed between 5 consecutive frame pairs
PASS targeted cancellation with two WDMKIT reads held
PASS read after STOP and restart
PASS pin instance count recovered after filter-before-pin close
AVSTEST: PASS 6 of 6 frames
##STATUS lifecycle PASS##
##CAPTURE DONE##
```

The job exited 0. The [AVStream transport record](avstream-step-5.md#windows-95-osr2-wdmkit-reading)
describes the scope of this run within record 0050.

## Windows 95 retail and OSR2 aliasing and blocked exit

Jobs `avs-c-w95-alias-2` and `avs-c-osr2-alias-2` each exited 0 in a
single local QEMU emulator reading. Both used the QA gateway and
`WKSTRM.SYS` on the PCI EDU device with the supplied `STREAM.SYS`.
The package manifest and both result files pin source
`f80a245b9fb12decfdfd0c1dcde21690c7783135`. The staged package hashes
match both result files.

The retail and OSR2 serial logs contain the same handle and process
witnesses. GATETEST exercised the legacy link, interface, handle reuse
and child exit. STRMTEST exercised video binding ownership.

```text
echo: 33 bytes: WKGATE0 mode=user file= in=first
echo: 38 bytes: WKGATE0 mode=user file=\pin in=second
reuse: first 00000005, second 00000005, same number
child: ending without closing
child: ended
PASS two live WDMKIT handles use distinct bindings
PASS two live processes keep their own WDMKIT bindings
PASS duplicate does not address the original binding: original 00000005 duplicate 00000007 property error 6
PASS closing duplicate leaves original usable
PASS old token refused on the reused handle number: original 00000006 reopened 00000006
```

In both runs the client exited with a WAIT blocked. The WAIT returned
1460 at its deadline, before VWIN32 sent the two close notices. The
debug logs show two CLEANUPs and two CLOSEs before the recovery pin
opened. The same lines occur in both logs, with fixture output between
the lines quoted here.

```text
WINWDM video gateway: long WAIT blocked
WINWDM video gateway: long WAIT returned 1460 and released its reference
WINWDM video gateway: DIOC_CLOSEHANDLE
WINWDM video gateway: CLEANUP sent
WINWDM video gateway: DIOC_CLOSEHANDLE
WINWDM video gateway: CLEANUP sent
WINWDM video gateway: CLOSE sent
WINWDM video gateway: CLOSE sent
```

The recovery client reused the same filter and pin places and captured
a checked sample on each of the seven read places. Both serial logs show:

```text
STRMTEST: exit filter slot 1 pin slot 2
STRMTEST: exiting with WAIT blocked and pin and filter open
STRMTEST: recovery filter slot 1 pin slot 2
PASS all seven gateway read places available to a new client
PASS patterned sample on a recovered read place: status 00000000, 48 bytes, frame 6
##STATUS recover PASS##
```

## Windows 95 OSR2 stream class attempt

Job `avs-c-osr2-strm-2` exited 1 in a single local QEMU emulator reading
with source `8b4f607ce7d5fa3832acce6abc46e99a5f701727`. STRMTEST passed
the pin, state, 24 patterned read, targeted cancellation, STOP/restart,
filter-before-pin, large frame, removal and recovery commands.

```text
PASS patterned sample after STOP and restart: status 00000000, 48 bytes, frame 0
PASS 614400-byte patterned sample and sentinels
PASS blocked WAIT returned device removal
PASS reads completed STATUS_DEVICE_REMOVED with no sample: 2 of 2, pin and filter still open
```

The stream phase used an older QA image that grouped WAIT timeout with
other return statuses. The checker requires a mapped result and the
associated close ordering. The removal phase logged the full sequence
for child 2. The checker anchored its pattern to the whole buffer
because it lacked multiline matching.

```text
WINWDM video gateway: long WAIT returned another result and released its reference
FAIL stream: WAIT returned and I/O manager closed both exit bindings
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: START_DEVICE 00000000
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: SURPRISE_REMOVAL 00000000
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: REMOVE_DEVICE 00000000
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: START_DEVICE 00000000
FAIL remove: same child started, surprise-removed, removed and restarted
```

The retry used the QA image with the numeric timeout diagnostic and
the corrected multiline check.

## Windows 95 OSR2 stream class lifecycle

Job `avs-c-osr2-strm-3` exited 0 in a single QEMU emulator reading with
three phases. The package was built from rdc-winwdm commit
`d671f3b6293144389ba0e27a5137fb3748009473`. The OSR2 base SHA-256 was
`61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`.
The package files match these hashes in `result.json`.

| File | SHA-256 |
|---|---|
| `WINWDM.386` (QA) | `7cac7c1d40b1a01fe4448fc23c070d1e2a8add8db1d18b70a8111073d158d5b9` |
| `GATETEST.EXE` | `99d10154a3fbcbe4351d3682467a72debd8dd303e80ea87b040930e4c1c8e5d6` |
| `STREAM.SYS` | `8a600f9e8d3bb44c706342a12e2b138725c84734d0825b294ac1e484bf1cedd8` |
| `STRMTEST.EXE` | `b982b3f24c241112f43750104f857e37d3bda26a2df5356b3cc948390f1aaa15` |
| `WKSTRM.SYS` | `eed84e5e846165ef9f8cedcef629580949e734a70a54e0943d2a1749e12a789d` |
| `WKSTRML.SYS` | `f4293e649561194dab0e6db0934144ee7e04dd5dccb67a56502ab38d2264e028` |
| `WKBUS.SYS` | `92370154897a22545db3a5f57bc49d3a09dee97a3bd6e04b151eb3c11e39625d` |

The stream phase passed all 20 rig checks on PCI EDU. STRMTEST
discovered the WDMKIT capture filter and checked its pin properties
and format intersections. The debug console shows WKSTRM entering
states 1, 2 and 3 (ACQUIRE, PAUSE and RUN) during capture. The serial
log recorded 24 passing patterned reads and these lifecycle results.

```text
PASS a pin: status 00000000
PASS a new pin's state (KSSTATE_STOP): state 0
PASS the pin's state (KSSTATE_RUN)
PASS read 0 (1 header): status 00000000, 48 bytes, frame 0
PASS read 23 (2 headers): status 00000000, 96 bytes, frame 34, frame 35
PASS two reads held while paused
PASS targeted gateway cancellation
PASS the other read remains held
PASS patterned sample after STOP and restart: status 00000000, 48 bytes, frame 0
PASS the pin closed with reads held while paused: 4 reads, 0 not answered, 0 otherwise (first 00000000)
PASS the pin closed with reads held while running: 7 reads, 0 not answered, 0 otherwise (first 00000000)
PASS the filter's handle closed before the pin's
PASS a read with the filter's handle closed: status 00000000, 96 bytes, frame 0, frame 1
PASS pin 0's instances after both closed: 0
```

The exit client left its pin and filter open with a WAIT blocked.
In the debug log the WAIT returned at its deadline before VWIN32
sent the two close notices. The log records both CLEANUPs and
CLOSEs in this order, with minidriver output between the quoted lines.

```text
WINWDM video gateway: long WAIT blocked
WINWDM video gateway: long WAIT returned 1460 and released its reference
WINWDM video gateway: DIOC_CLOSEHANDLE
WINWDM video gateway: CLEANUP sent
WINWDM video gateway: DIOC_CLOSEHANDLE
WINWDM video gateway: CLEANUP sent
WINWDM video gateway: CLOSE sent
WINWDM video gateway: CLOSE sent
```

The serial log shows reuse of the two binding places and all seven
read places. The recovery client verified a patterned sample in
each read place.

```text
STRMTEST: exit filter slot 1 pin slot 2
STRMTEST: exiting with WAIT blocked and pin and filter open
STRMTEST: recovery filter slot 1 pin slot 2
PASS all seven gateway read places available to a new client
PASS patterned sample on a recovered read place: status 00000000, 48 bytes, frame 6
##STATUS recover PASS##
```

The large-frame phase passed all six rig checks. The debug console
shows that `WKSTRML.SYS` loaded `STREAM.SYS` and started with all 15
imports resolved. The client checked the entire sample and sentinels
after draining and accepting the frame.

```text
PASS 614400-byte patterned sample and sentinels
##STATUS large PASS##
```

The removal phase passed all 12 rig checks. STRMTEST withdrew WKBUS
child 2 with one WAIT blocked and a second read queued. The serial
log shows terminal removal results with no sample, followed by
close, re-add and reuse.

```text
PASS one WAIT blocked and a second read queued
PASS reads pending before bus withdrawal: 2 of 2
PASS test bus withdrew child 2
PASS blocked WAIT returned device removal
PASS reads completed STATUS_DEVICE_REMOVED with no sample: 2 of 2, pin and filter still open
PASS removed pin closed
PASS removed filter closed
##STATUS readd PASS##
PASS all seven gateway read places available to a new client
##STATUS recover PASS##
```

The debug console identifies the same child at start, surprise
removal, final removal and restart, and shows the mapped WAIT result.

```text
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: START_DEVICE 00000000
WINWDM video gateway: long WAIT blocked
WKSTRM: surprise removal with 2 reads held
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: SURPRISE_REMOVAL 00000000
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: REMOVE_DEVICE 00000000
WINWDM video gateway: long WAIT returned 1167 and released its reference
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: START_DEVICE 00000000
```

This is the Win32 STREAM.SYS reading for task 5.3-R clause c. See the
[stream class final-round readings](stream-class-final-round-readings.md#windows-95-osr2-win32-gateway).

## Coverage limits

The release images refuse video operations. The QA image
`build/kitload/WINWDM.386` advertises video for these readings.
The exit logs show WAIT returning before close notices. If VWIN32
can unwind a blocked DIOC, its wait and copy rundown must be observed
before the release capability can be enabled.

The AVStream camera legs are in record 0050 section 7 and task 5.5-R.
