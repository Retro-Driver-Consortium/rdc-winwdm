# STREAM.SYS's test minidriver and its clients

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0033, section 8, step 6 (question 329): the programs the class's guest readings use, built and checked on the build host. The [stream class final-round readings](stream-class-final-round-readings.md) record their QEMU emulator runs on NT 4.0, NT 3.51 and Windows 95 OSR2 (section 4).

## 1. What was written

- `src/qa/stream_mini.c`: the test minidriver, built twice: `WKSTRM.SYS` with the class's synchronization on and `WKSTRMU.SYS` (`WK_STRM_UNSYNC`) with it off. A capture minidriver bound to QEMU's `edu` device (1234:11E8) that touches no register of it. Its `SRB_INITIALIZE_DEVICE` is held and answered by a `High` routine reached from a `Low` routine by `LowToHigh`; the High routine arms a device timer that sets itself again each time it runs, until `SRB_UNINITIALIZE_DEVICE`. One stream, pin 0, capture, one format (`src/qa/stream_pattern.h`); its reads are held, and each time the timer runs while the stream is in `KSSTATE_RUN` the oldest is filled, each header's frame with the counted pattern, reached through the request's MDL chain (`Srb->Irp->MdlAddress`, one MDL per header with data) as usb-wdm-free's `uvcportn.c` (`UvPortNtMap`) reaches a frame. That the address so found is the header's `Data` and that the MDL holds the frame is counted. A stop gives every held read back with no data, a cancel the read cancelled. With synchronization on, every routine the class calls but the Low one is checked to run alone and at `DISPATCH_LEVEL`, and a fault is logged and counted. Each SRB, the IRQL of the Low and High routines, every thirtieth tick and the counts at `SRB_UNINITIALIZE_DEVICE` go to the debug port.
- `src/qa/wkstrm.inf`: the `edu` device's model for `HOSTCTL install`, for either build.
- `src/qa/stream_client.c`, `STRMTEST.EXE`: the NT client. It finds the filter under the driver host's `Interfaces` key (an enabled interface of `KSCATEGORY_CAPTURE` whose `Driver` is the one named, or begins with `wkstrm`), opens it by its `\\.\WDMIF<n>` link and runs six tests, each named on its command line or all in turn: `info` (pin count, data flow, communication, instances, category, data ranges and their size alone; intersections over two ranges of which the second matches, the size alone, none matching; a pin of a format of no range and a second pin refused), `run` (the pin made relative to the filter by `NtCreateFile` as `WDMWAVE.DLL` makes one, taken through `KSSTATE_ACQUIRE` and `KSSTATE_PAUSE` to `KSSTATE_RUN`; 24 reads of one and of two headers, four at a time, each header array at an odd address across a page bound and each frame at an odd address, 32 sentinel bytes before and after each, every frame's pattern and number, `DataUsed`, each header's `Data` and the sentinels checked; a frame shorter than the format's), `cancel` (a held read cancelled by its thread's end, and by `CancelIo` where the system has it, each answered `STATUS_CANCELLED`; a read filled after), `filterfirst` (the filter's handle closed before the pin's, the pin run and read after), `pending` (held reads given back by a stop, a read made in the stop state, the pin's handle closed with reads held while paused and while running) and `bad` (two threads at once, each 100 reads with a frame in memory decommitted (its range kept reserved, so that no later allocation of the program takes it), reserved only, read-only or in the system's half, or a header array in memory decommitted, each to be refused `STATUS_INVALID_USER_BUFFER`; a read filled after). A read's storage is not used again while the read is pending: a read still pending 10 seconds after its slot is needed again ends the program, exit 1, with no further test run.
- `src/qa/stream_kclient.c`, `WKSTRMC.SYS`: the kernel client for Windows 95, a function driver for QEMU's `pci-testdev` (1B36:0005). Once its device has first started, from one chain of a work item, a timer and its DPC begun once for the driver's life, it asks `IoGetDeviceInterfaces` for `KSCATEGORY_CAPTURE` each second for up to 60 seconds, opens the first interface by `IoGetDeviceObjectPointer` and reads the filter by `IOCTL_KS_PROPERTY` requests of `IoBuildDeviceIoControlRequest`, the file object set in the next stack location: the pin count, pin 0's data flow, communication, instances, category, data ranges and their size alone, the three intersections of `info`, and the filter's topology categories, each a PASS or FAIL line on the debug port.
- `src/qa/stream_pattern.h`: the frame pattern and the sentinels both sides use, with no system header; `src/qa/stream_pattern_test.c` its host test.
- `src/installer/build_msvc.py`'s tests group builds the three drivers against the Windows 2000 DDK's `strmini.h`, `ks.h` and `ntddk.h` and its `libfre/i386` import libraries (`stream.lib` for the minidriver); `src/installer/build_w32.py` and `src/mk/gui.mk` build `STRMTEST.EXE` with Open Watcom 2 and the run time of `src/rt`, and copy `WKSTRM.INF`; `gui.mk` adds the host test to `make check`. The four images' import lists are `scripts/imports/wkstrm.sys.allow`, `wkstrmu.sys.allow`, `wkstrmc.sys.allow` and `strmtest.exe.allow`.

## 2. The build

`python src/installer/build_msvc.py --out <folder> --msvc <MSVC 6.0> --w2kddk <2000 DDK> --nt4ddk <NT 4.0 DDK> --nasm <NASM> --watcom <Open Watcom 2> --keep-going nt class tests w32`, on the Windows build host from branch `wt/streamC` at `bf567de` (the review fixes of `d9f64d8` and `bf567de` on the branch's first commit `e61f92c` with `dev` merged at `cb29022`); every compile and link exited 0, the minidriver and kernel client at `-W3 -WX` and the client at `-wx -we`. A first run of the same command stopped at one compile, of the kernel library's `remove_lock.c` (MSVC 6.0's error C1900, its two compiler passes not matching), which no change here touches; run again unchanged, it exited 0. The images:

| Image | Bytes | SHA-256 |
|---|---|---|
| `WKSTRM.SYS` | 24576 | `08de2d8c5436ddcaecfc5eebd3583fae8e52c624c32f3bff8621141eb6d81d2d` |
| `WKSTRMU.SYS` | 24576 | `b274bd11293bb505b26a95a79eded7a8858263cadcd4092973010dff09c30387` |
| `WKSTRMC.SYS` | 24576 | `c5c752a7f46366290a0d1ccf6d0db7e214092c923389f71c2a971872792673e2` |
| `STRMTEST.EXE` | 19456 | `5591dbae39f290309b2625f3e37c32b985a4a49f98cd82c46adf6722702ddbe7` |

The import lists were drafted with `scripts/check-imports.py --report` from the images of an earlier build of the branch, at `cb29022`; `STRMTEST.EXE`'s list has since lost `WaitForMultipleObjects`, which the client no longer calls. `scripts/check-imports.py` read the four images above and the same build's `STREAM.SYS` against their lists: 5 images, 0 failed (15, 13, 27, 28 and 54 imports). The minidriver imports five of `STREAM.SYS`'s names (`StreamClassRegisterAdapter`, `StreamClassStreamNotification`, `StreamClassCompleteRequestAndMarkQueueReady`, `StreamClassScheduleTimer`, `StreamClassCallAtNewPriority`), each among the names that image exports, read from its export table. Every `ntoskrnl.exe` and `hal.dll` row of the three drivers' lists is a name of `WINWDM.386`'s tables as `src/qa/wdm_level_surface.py`'s `vmm_names` reads them: 0 missing. `STRMTEST.EXE` finds `NtCreateFile` and `CancelIo` by `GetProcAddress`, so that it loads on NT 3.51, which has no `CancelIo`.

The client declares its KS structures itself, as `WDMWAVE.DLL` does. A program compiled with MSVC 6.0 against the 2000 DDK's `inc/ks.h` (that folder ahead of MSVC's own, which holds an older `ks.h`) found the header's sizes for the client's `KSPROPERTY`, `KSP_PIN`, `KSMULTIPLE_ITEM`, `KSPIN_CINSTANCES`, `KSPIN_CONNECT` (64 bytes), `KSDATAFORMAT` and `KSSTREAM_HEADER` (48 bytes), and the header's offsets for `KSP_PIN`'s `PinId`, `KSPIN_CONNECT`'s `PinId` and `Priority`, `KSDATAFORMAT`'s `SampleSize` and `Specifier` and `KSSTREAM_HEADER`'s `FrameExtent` (32) and `Data` (40); the header's values for its two control codes and for six of its GUIDs (`KSPROPSETID_Pin`, `KSPROPSETID_Connection`, `KSINTERFACESETID_Standard`, `KSMEDIUMSETID_Standard`, `KSCATEGORY_CAPTURE`, `KSDATAFORMAT_SPECIFIER_NONE`). Its seventh, `PINNAME_VIDEO_CAPTURE`, and the minidriver's and the kernel client's copy of it are written from `inc/ksmedia.h`'s `STATIC_PINNAME_VIDEO_CAPTURE` and were compared with it by eye, not by a program.

## 3. The host test

`src/qa/stream_pattern_test.c`, built by gcc 15.2 with `-std=c11 -Wall -Wextra -Werror -O2` on Linux on the build host and run: 4098 checks, 0 failed. It reads a frame back as its number at ten lengths from 8 to 9000 bytes for nine frame numbers; a change of any one byte of a 1200-byte frame found at its offset, or at the complement where it is in the number; the last byte's change; frames fewer than 256 apart differing at every offset from 8 on; two neighbouring bytes exchanged; a frame shorter than 8 bytes refused; each sentinel byte's change and a sentinel of another seed.

Eight altered copies of `stream_pattern.h`, each built with the same test, each failed it (exit 1): the last byte left unchecked (4 failed), the complement left unchecked (24), the pattern not of the frame (1), the pattern not of the offset (1), a frame of 4 bytes taken (4), the first sentinel byte unchecked (9), the sentinel not of its seed (9), the number written without its top byte (1232).

## 4. Guest readings

Single QEMU emulator readings ran `STRMTEST.EXE` with `WKSTRM.SYS` and
`WKSTRMU.SYS` on each of NT 4.0 and NT 3.51. They covered pin creation,
state changes, frame reads, cancellation and eject after client close.
On Windows 95 OSR2, stage 2 started `WKSTRM.SYS` with `STREAM.SYS` loaded
from `WINWDM.386`'s folder. The run covered `Low`, `LowToHigh`, the timer,
the SRB sequence, `WKSTRMC.SYS`'s filter and pin property checks, and
device removal.

The single Windows 95 OSR2 QEMU reading `avs-c-osr2-strm-3` exercised
Win32 pin creation, state changes, frame reads, cancellation, restart
and close through the QA WDMKIT gateway. Single QEMU readings also
verified removal with outstanding reads on NT 4.0, NT 3.51 and Windows
95 OSR2. The [stream class final-round readings](stream-class-final-round-readings.md)
collect these logs, including the Win32 gateway reading recorded in
`8c277a1`.
The class's handling of a kernel caller's read is covered by the host
test (record 0033, section 8, step 3).

## 5. Timed uvcsim capture

Use a simulated YUY2 camera with the requested dimensions and default frame
rate. On NT, STRMTEST selects the hosted `rdcuvdu` capture interface by name.
Use `/driver NAME` before `/camera` to select another hosted driver. On
Windows 95, use `/path LINK` before `/camera` to select the WDMKIT interface
when more than one capture filter is available. AVSTEST uses its existing
AVStream interface and pin selection, including `/driver NAME` or `/path LINK`.

~~~text
STRMTEST /camera /seconds 120 /width 160 /height 120 /fps 15 > STREAM.LOG
STRMTEST /camera /seconds 120 /width 320 /height 240 /fps 10 > STREAM.LOG
AVSTEST /camera /seconds 120 /width 160 /height 120 /fps 15 > AVSTREAM.LOG
AVSTEST /camera /seconds 120 /width 320 /height 240 /fps 10 > AVSTREAM.LOG
python src/qa/camera_verdict.py STREAM.LOG UVCSIM.JSONL
python src/qa/camera_verdict.py AVSTREAM.LOG UVCSIM.JSONL --stream 2
~~~

The defaults are 160x120 at 15 fps, or 320x240 at 10 fps when width is 320.
The clients require an intersection with matching YUY2 dimensions and
a default frame interval or advertised interval range supporting the
requested fps. Set uvcsim's default rate with `--fps` for the leg. Capture
starts at the transition to RUN. Each full frame read within the requested
guest time gets a line. The next completion can establish the end of the
interval when it falls between frames. Keep one guest log per run and
retain the uvcsim JSON-lines trace from stream start through stream stop.
Use `--stream N` to select the one-based start/stop pair when reusing a
trace across restarts. Task 5.9-R calls for a stop, restart and removal.
Task 5.10-R calls for three restarts in the same boot.

~~~text
CAMERA FRAME number=N bits=B guest_ms=T bytes=S sha256=HASH
CAMERA VERDICT PASS|FAIL frames=N expected_milliframes=E increasing=0|1 gaps=G rate_millifps=R guest_ms=T fps=F seconds=D width=W height=H
CAMERA HOST PASS stream=N frames=N first_seq=S gaps=G skipped=K model_frames=M guest_ms=T
CAMERA HOST FAIL REASON
~~~

The `number` is the visible part of uvcsim's sequence and `bits` its width.
uvcsim paints 16-pixel cells in the first eight rows of each frame, least
significant bit first. 160x120 carries 10 bits and 320x240 carries 20.
The guest accounts for wraparound and hashes the full payload. The host
script requires one unambiguous alignment of the visible sequence and
hashes to the simulator's full sequence. It checks the guest frame count
against 95% of fps times elapsed guest time, strictly increasing numbers
and at most 1% missing sequence positions between the first and last
received frames. For the selected stream it also checks at most 1%
simulator skips, using the change in the simulator's cumulative skipped
counter and dividing by emitted plus skipped frames. Each guest frame's
size and digest must match the simulator frame at the resolved sequence.

The encoding and trace fields were read in usb-wdm-free's
`src/video/uvc98/uvcsim.py` at commit
`8f8ad83c33aa0f3f916b4b37bfa3caf1bdbee30b` (file SHA-256
`12a46447381a87efc64a0c002261cf0dc446f60721a23c773d4de54fa135f76f`).
The host build and synthetic checks cover this mode. Guest readings for
the timed modes are owed.
