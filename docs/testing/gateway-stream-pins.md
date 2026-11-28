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

## Guest readings owed

The release images refuse video operations. The QA image `build/kitload/WINWDM.386` advertises the video capability for these readings. If VWIN32 can unwind a blocked DIOC, its wait and copy rundown must be observed before the release capability can be enabled.

- Windows 95 retail and OSR2 need the ownership and process-exit readings in record 0029 section 5 and record 0053 sections 3 and 6. Run `GATETEST` for independent handles, separate processes and reuse. Run `STRMTEST /path <capture-interface> alias` to read two live bindings, wrong-handle token refusal, duplicate-handle behavior, and reopening with a stale token. Then use `STRMTEST /path <capture-interface> exit-blocked`, or the AVStream client with `/exit-active`. Record whether WAIT was unwound or returned, the per-handle close notices, CLEANUP and CLOSE, and the recovery of handle and read places in a new client.
- Windows 95 OSR2 task 5.3-R clause c needs the Win32 STREAM.SYS lifecycle. Run STRMTEST against the patterned WKSTRM source for discovery, pin properties and state, capture and sentinels, two held reads with targeted cancel, STOP and restart, and filter-before-pin close with instance recovery. The `large` case uses WKSTRML.SYS, the same synthetic source built for a 614400-byte sample. It verifies the complete pattern and the surrounding sentinels after acceptance.
- For Windows 95 OSR2 AVStream, use AVSTEST with an enabled synthetic capture interface and `/synthetic /lifecycle`. Record patterned frames, state transitions, targeted cancel, restart and instance recovery. The synthetic AVStream descriptor fixture has host coverage in this tree and needs a guest-loadable binding for this reading. The camera legs are in record 0050 section 7 and task 5.5-R.
- On the OSR2 stream removal rig, bind the capture source to WKBUS child 2 and run STRMTEST's `remove` case. Withdraw the same child with one WAIT blocked and a second read queued, verify both removal results and zero delivered sample bytes, then close and read reuse on a new capture instance.

No Windows 95 emulator readings were run for this change.
