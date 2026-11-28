# Windows 95 video gateway test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Build and host checks

The Windows build used MSVC 6.0 with the Windows 2000 DDK headers and the NT 4.0 DDK import libraries, NASM and JWlink for the VMM images, and Open Watcom 2 for STRMTEST.EXE and AVSTEST.EXE. The Make checks ran in WSL under the build lock.

The model in `make check` links the record 0053 gateway with the hosted I/O manager, scheduler, file objects and test platform of record 0029. The disabled models refuse the probe and all eight video requests. The supported model returns the full version-2 reply, refuses an unknown function on a bound handle and returns 1306 for an unknown version on every versioned request. The client probe rejects level 1, a shortened reply and a missing capability bit. The model checks private KernelMode PROPERTY GET and SET, a zero-byte SET reply, a size inquiry, and the UserMode CREATE options, access and related-file behavior. It exercises generic METHOD_NEITHER refusal, the allowed property layouts, range and quota arithmetic, process and handle identity and stale tokens.

The model sends the requests produced by STRMTEST's pin property builder through the gateway. The class receives CTYPES as a bare KSPROPERTY and CINSTANCES as a KSP_PIN. The gateway refuses CTYPES with a pin tail, an unreadable input and nonzero Reserved fields in KSP_PIN, KSDATARANGE and KSDATAFORMAT. It accepts the fixture's private major format with SPECIFIER_NONE.

The final `make check` run passed. The supported gateway model ran 582 checks, and the release and `WK_KIT_LOAD` gateway models ran 163 checks each, all with zero failures.

The capture cases check private header and frame addresses, basic and extended scalar metadata, invalid completion lengths and frame results, and the 614400-byte sample drained in three chunks. A three-header basic request and a four-header extended request both complete, drain in order with distinct metadata and payloads, and are accepted. The four-header request uses the full 44-byte SUBMIT input. A DRAIN output remapped read-only after the entry check is refused at copy-out with its sentinels intact. A refused count-page write after a chunk copy also leaves the cursor at the same offset for retry. The scheduler cases cover a WAIT held past the ordinary 30-second watchdog, a timeout followed by completion, separate wait and copy ownership, cancellation before dispatch and after dispatch, cancellation claimed during entry to dispatch, a close before an open copies its input, closed bindings and late driver completion. The tests replenish the charged frame bytes and request places, exercise the seventh read and eighth ordinary place, and force the generation through carry and retirement. The process-exit case models VWIN32's per-handle notices and a WAIT that returns. The host model has no VWIN32 ring-0 thread unwind.

The image and repository checks also passed.

| Check | Result |
|---|---|
| MSVC and Open Watcom builds | VMM release and QA images, test drivers, STRMTEST.EXE and AVSTEST.EXE built |
| `make imports` | 52 images checked, zero failures |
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
the other on STOP. It checked another sample after restart and reopened the
pin after confirming that the pin instance count returned to zero. The
serial log records the lifecycle checks.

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

## Guest readings owed

The release images refuse video operations. The QA image `build/kitload/WINWDM.386` advertises the video capability for these readings. If VWIN32 can unwind a blocked DIOC, its wait and copy rundown must be observed before the release capability can be enabled.

- Windows 95 retail and OSR2 need the ownership and process-exit readings in record 0029 section 5 and record 0053 sections 3 and 6. Run `GATETEST` for independent handles, separate processes and reuse. Run `STRMTEST /path <capture-interface> alias` to read two live bindings, wrong-handle token refusal, duplicate-handle behavior, and reopening with a stale token. Then use `STRMTEST /path <capture-interface> exit-blocked`, or the AVStream client with `/exit-active`. Record whether WAIT was unwound or returned, the per-handle close notices, CLEANUP and CLOSE, and the recovery of handle and read places in a new client.
- Windows 95 OSR2 task 5.3-R clause c needs the Win32 STREAM.SYS lifecycle. Run STRMTEST against the patterned WKSTRM source for discovery, pin properties and state, capture and sentinels, two held reads with targeted cancel, STOP and restart, and filter-before-pin close with instance recovery. The `large` case uses WKSTRML.SYS, the same synthetic source built for a 614400-byte sample. It verifies the complete pattern and the surrounding sentinels after acceptance.
- The AVStream camera legs are in record 0050 section 7 and task 5.5-R.
- On the OSR2 stream removal rig, bind the capture source to WKBUS child 2 and run STRMTEST's `remove` case. Withdraw the same child with one WAIT blocked and a second read queued, verify both removal results and zero delivered sample bytes, then close and read reuse on a new capture instance.
