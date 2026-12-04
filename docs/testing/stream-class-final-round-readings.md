# Stream class final-round guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Each run below is a single QEMU emulator reading for roadmap task 5.3-R
and [design record 0033](../design/0033-stream-class-library.md), section 8,
steps 5 to 7. The first final-round runs used overlays of the rig's
Windows NT 4.0, Windows NT 3.51 and Windows 95 OSR2 bases. The NT harness resolves
`qemu-system-i386` on the local rig's PATH, and the OSR2 wrapper specifies
the same executable. Its `--version` reports QEMU 11.1.0, commit
`e470268ff4`. The OSR2 base has SHA-256
`61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`.

## Build and staging

The final-round NT and Windows 95 rig manifests (`PACKAGE-RC.txt`) name
rdc-winwdm commit `566ea05bf13b5ae064741acdfa4201ee6f555a08` for the
unsigned release candidate. The build used MSVC 6.0 for the drivers and
Open Watcom 2 for the Win32 programs. The NT wrapper staged
`WDMHOST.SYS`, `HOSTCTL.EXE`, `STREAM.SYS`, `WKSTRM.INF`, the selected
minidriver and `STRMTEST.EXE` together on a floppy. The hashes below are
from the wrapper and the extracted floppy files for the NT runs, and
from `result.json` for the Windows 95 run.

| File | SHA-256 | Rig |
|---|---|---|
| `WDMHOST.SYS` | `ebf3af98619e0fda8240c4e3402f40745b58a69596c3b5e9533b4b067978d6e1` | NT |
| `HOSTCTL.EXE` | `a57000256a69cee6360ec794e3e5bcc0673622c5157fe3b80ff11f4f492e9bbb` | NT |
| `STREAM.SYS` | `8a600f9e8d3bb44c706342a12e2b138725c84734d0825b294ac1e484bf1cedd8` | NT and OSR2 |
| `WKSTRM.SYS` | `08de2d8c5436ddcaecfc5eebd3583fae8e52c624c32f3bff8621141eb6d81d2d` | NT and OSR2 |
| `WKSTRMU.SYS` | `b274bd11293bb505b26a95a79eded7a8858263cadcd4092973010dff09c30387` | NT |
| `WKSTRM.INF` | `f98e27c817712fca7553b653a308a3757e9eac8f96a01959e563df1328bfe86c` | NT |
| `STRMTEST.EXE` | `87f6633557bec372f320215956c64a0c9359a8b4a1463ac9384f92eb93079ad7` | NT |
| `WINWDM.386` | `d40067fae52a3408db1605d26972a639ff356e75bc5fb7972ebd4c79537ed7d3` | OSR2 |
| `WKSTRMC.SYS` | `c5c752a7f46366290a0d1ccf6d0db7e214092c923389f71c2a971872792673e2` | OSR2 |
| `GATETEST.EXE` | `912df3f6300a449c640935959cc931881355811f0b5b69d8a3e3c92dfdc44571` | OSR2 |

## Windows NT 4.0 and Windows NT 3.51

On each OS the wrapper ran each minidriver on QEMU's PCI `edu` device
(1234:11E8, slot 6). `WKSTRM.SYS` uses class synchronization and
`WKSTRMU.SYS` turns it off. The NT 3.51 rig selected a Pentium with APIC
for these legs because QEMU's `edu` requires MSI support in the machine.
All four queue jobs exited 0. The client output is in `A.TXT` or `B.TXT`
from the floppy. The last two columns give the minidriver's uninitialize
counts from `AEJECT.TXT` or `BEJECT.TXT` and `debugcon.log`.

| System | Queue ID | Client output | Checks | Failed | Ticks | Frames |
|---|---|---|---:|---:|---:|---:|
| NT 4.0 | `final.final.frigs.ww-nt40-strm` | `A.TXT` | 59 | 0 | 494 | 41 |
| NT 4.0 | `final.final.frigs.ww-nt40-strmu` | `B.TXT` | 59 | 0 | 494 | 41 |
| NT 3.51 | `final.final.frigs.ww-nt351-strm` | `A.TXT` | 57 | 0 | 660 | 43 |
| NT 3.51 | `final.final.frigs.ww-nt351-strmu` | `B.TXT` | 57 | 0 | 641 | 44 |

In all four readings the driver started, `Low` ran at IRQL 0 and
`LowToHigh` at IRQL 2, and `SRB_INITIALIZE_DEVICE` completed. The
client opened the capture filter via its WDMIF link, read its pin
properties and intersections, and exercised pin creation, state
changes and patterned reads with unaligned headers and frames,
including sentinel checks and reads with two headers. It read after
closing the filter handle before the pin's, and checked stop and pin
close with held reads. NT 3.51 covered the older MDL mapping path and
cancel on thread exit. It reported that `CancelIo` was unavailable.
The two additional NT 4.0 checks were a read held while paused and
its cancellation by `CancelIo`.

For each reading, both client threads made 100 bad-buffer reads.
Every read returned the Win32 `ERROR_INVALID_USER_BUFFER` for
`STATUS_INVALID_USER_BUFFER`, and a valid read succeeded afterwards.
The test cycles through decommitted, reserved-only, read-only and
kernel-range frame addresses, and a decommitted header array. The
debug console showed that `STREAM.SYS` linked `MmProbeAndLockPages` to
the host's routine and logged failed probes with
`did not lock (c0000005); returned not locked` (160 such entries in
each final-round debug console). On NT 4.0 this reads
the locking path sought by `streamb-nt40-badbuf` through STRMTEST's
two client threads. The [NT 4.0 follow-up](#windows-nt-40) provides the
trace of overlap in the host routine's failure path.

After the client closed its handles, `HOSTCTL eject 0` reported
`eject 0: status 00000000`. Each log has query remove and remove
returning zero, and zero overlaps, IRQL faults, MDL faults and data
faults in the uninitialize counts. The session logs reached shutdown.
These ejects read removal after client close.

The earlier rig readings below used the batch build at rdc-winwdm
`da9f749b545c6363125595f134360a7fbc42cbaa` (source under `src` equal to
`5dc2edda29453fe72e9c71f22b06a3fe9069e1b9`, per its `PACKAGE.txt`).
`STREAM.SYS` and both minidriver hashes match the table above.
Their `WDMHOST.SYS` was
`9b57e35531f29ffe9ee655b113672746a873f87b8269ce22cc493fe47fb616b6`
and `STRMTEST.EXE` was
`bcfd711063c2ac1a4fcc9a7cc39069eabe431c43908c6298daa3ac206125d102`.
Each was a single emulator reading. The floppy and debug console give
these counts, with both bad-buffer threads passing and eject status zero.

| Rig ID | Checks | Failed | Ticks | Frames |
|---|---:|---:|---:|---:|
| `frigs-ww-nt40-strm-sd2` | 59 | 0 | 496 | 41 |
| `frigs-ww-nt40-strmu-sd1` | 59 | 0 | 497 | 41 |
| `frigs-ww-nt351-strm-sd4` | 57 | 0 | 632 | 44 |

## Windows 95 OSR2

`final.final.frigs.osr2-strm95` exited 0 with all 14 rig checks passing
(`result.json`). The rig put `STREAM.SYS` beside `WINWDM.386`.
Stage 2 started `WKSTRM.SYS` on `edu` with all 15 imports resolved,
loaded the library and called its `DllInitialize` successfully.
`run-debugcon.log` shows the SRB sequence, the `Low` and `LowToHigh`
routines at IRQL 0 and 2, successful `SRB_INITIALIZE_DEVICE`, and the
running timer.

`WKSTRMC.SYS` started on QEMU's `pci-testdev` (1B36:0005, slot 7).
It found the capture interface, opened the filter with
`IoGetDeviceObjectPointer`, and logged `WKSTRMC: 12 checks, 0 failed`.
Its checks included pin properties, data ranges, format intersections
(match, size query and no match), and topology categories. Removing
`edu` through the gateway returned `remove: done, CONFIGRET 0` in
`run-serial.log`, and the node disappeared. The minidriver reported
21 ticks, 0 frames, and zero overlaps, IRQL faults, MDL faults and
data faults at uninitialize.

This kernel-client run covers the filter and its advertised pins.
The [Win32 gateway reading](#windows-95-osr2-win32-gateway) covers the
user-mode pin lifecycle separately.

## Follow-up for probe overlap and installer placement

Each follow-up below is a single QEMU emulator reading. The first NT 4.0
and OSR2 follow-ups used rdc-winwdm commit
`30d84c07949ae6c02ae7565b2c0f3ae0624b00a2`. The OSR2 retry used the
same installer, client and library images with the restart change from
commit `c0a50900e564943c0f8ce2ff8540ec6504b98ff0`. Both guests ran the
Explorer installer silently. Their `result.json` files give these hashes.

| File | SHA-256 |
|---|---|
| `SETUP.EXE` | `533a17982c9725946af0153417ca9a7b2f7e6f20a2f16075dde3b5d564ddc188` |
| `STRMTEST.EXE` | `3df75a96d3b9bdabc25c7b810df64fcefc0edaa048311ff93077fb3174c23a80` |
| `STREAM.REF` (built `STREAM.SYS`) | `8a600f9e8d3bb44c706342a12e2b138725c84734d0825b294ac1e484bf1cedd8` |

### Windows NT 4.0

`avs-53r-nt40-1` exited 0 with all ten rig checks passing. Its base
SHA-256 was
`433b8135de12e9e717a23c75768c57a5adb09ab1049972fc24070d7cd7196010`.
The run used `WKSTRM.SYS` on `edu` and the host build with the
stream locking trace enabled. `debugcon.log` showed the host's locking
routine returning from failed probes with two distinct client threads
in its failure path at once.

```text
host: stream.sys: 2 concurrent failed probes, threads 80538ac0 and 80521020
```

`A.TXT` recorded all 100 bad-buffer reads refused on each thread, a
successful read after them, and a passing client run.

```text
PASS thread 1: 100 reads with bad buffers: 0 not refused ERROR_INVALID_USER_BUFFER (first: kind 0, error 0)
PASS thread 0: 100 reads with bad buffers: 0 not refused ERROR_INVALID_USER_BUFFER (first: kind 0, error 0)
PASS a read after the bad buffers: status 00000000, 48 bytes, frame 0
STRMTEST: 59 checks, 0 failed
```

`STAGE.TXT` showed both byte comparisons against `STREAM.REF` passing.
The batch checked that the drivers-folder file was absent after the
installer ran and before `HOSTCTL install`. The client closed before
the test device was ejected successfully.

```text
PASS Explorer installer placed WINWDM\HOST\STREAM.SYS
PASS HOSTCTL placed System32\Drivers\STREAM.SYS
```

### Windows 95 OSR2

`avs-53r-osr2-1` verified the installed library against `STREAM.REF`
once with `STRMTEST.EXE /installed`. `install-serial.log` reported
`PASS Explorer installer placed STREAM.SYS beside WINWDM.386` and
`##INSTALLDONE##`.

`install-final.png` showed the shutdown confirmation for the DOS box.
The rig stopped the guest while the dialog was open. `run-final.png`
showed Windows waiting at the ScanDisk prompt after the unclean stop.
The run boot timed out after 360 seconds and the job exited 2 with empty
run serial and debug logs.

`avs-53r-osr2-2` exited 0 with all 16 rig checks passing on the same
OSR2 base. The install batch checked that `STREAM.SYS` and `WINWDM.386`
were absent before setup. `STRMTEST.EXE /installed` reported PASS once
after comparing the installed library byte for byte with `STREAM.REF`.
The install boot then waited for the guest's restart before the rig
booted the same disk with the test PCI devices attached.

| Log | Evidence |
|---|---|
| `install-serial.log` | `PASS Explorer installer placed STREAM.SYS beside WINWDM.386` followed by `##INSTALLDONE##` |
| `host.log` | `install boot: guest completed its restart` |
| `run-debugcon.log` | `WINWDM: stage 2 started` and `WINWDM loader: library STREAM.SYS loaded, DllInitialize succeeded` |
| `run-debugcon.log` | `WKSTRM: Low routine at IRQL 0`, `WKSTRM: LowToHigh routine at IRQL 2` and `WKSTRM: SRB_INITIALIZE_DEVICE completed` |
| `run-debugcon.log` | `WKSTRMC: 12 checks, 0 failed` |
| `run-serial.log` | `remove: done, CONFIGRET 0` followed by a node list with only the kernel client and `##GATEDONE##` |

The stage 2 boot loaded the installer-placed library and resolved all
15 `WKSTRM.SYS` imports. `WKSTRMC.SYS` opened the capture filter and
checked its pin properties and format intersections. At removal the
minidriver reported 20 ticks, 0 frames and zero overlaps, IRQL faults,
MDL faults and data faults.

## NT preservation and removal

`avs-53s-nt40-2` and `avs-53s-nt351-2` each exited 0 on a single
QEMU overlay using the package staged from rdc-winwdm commit
`41d592a651e4411d2747e6d3bc10eeb8c990f651`. The
seeded library was the package image with a marker appended. The
wrapper checked that their hashes differed before staging. The preseed
SHA-256 was `632b24b4963ac9ca5e5ff13fd8ad6a21e29d42d3b996a303f55dd85591d9fd82`.
On both guests `INST.TXT` reported that `STREAM.SYS is already in`
the drivers folder and `is left as it is`. The following lines were
present on both guests.

| Log | Evidence |
|---|---|
| `STAGE.TXT` | `PASS HOSTCTL kept preseed byte for byte` and `PASS STREAM.SYS still matches preseed after load` |
| `debugcon.log` | `host: loaded STREAM.SYS from \SystemRoot\System32\drivers\STREAM.SYS (45092 file bytes)` |
| `CLIENT.TXT` | `PASS reads pending before bus withdrawal: 4 of 4` and `PASS test bus withdrew child 2` |
| `debugcon.log` | `WKSTRM: surprise removal with 4 reads held`, `host: node 2 surprise removal -> 0`, and `host: node 2 remove -> 0` |
| `CLIENT.TXT` | `PASS reads completed STATUS_DEVICE_REMOVED: 4 of 4, pin and filter still open` |

The minidriver uninitialized after 474 ticks on NT 4.0 and 570 ticks
on NT 3.51. Both reported zero frames, overlaps, IRQL faults, MDL
faults and data faults. This reads preservation and removal with
outstanding reads on both NT guests.

## NT 4.0 simulated camera

`avs-53s-camera-2` exited 0 in a single QEMU reading with the same
host package and the separately staged camera inputs named with their
hashes in `result.json`. The guest loaded `STREAM.SYS` from the drivers
folder. `debugcon.log` reported `host: WINUSB client interface version 4, register -> 0`
and `host: uvcm2 on USB device 1 (046d:094c) -> 0`. The simulator's
`uvcsim.jsonl` records the YUY2 160x120 commit with a 38400-byte frame
size, then `iso_stream` starting on endpoint 129 with status 0 and
32 packets per URB. Its full frames used 214 packets each.
`CLIENT.TXT` recorded the application results below. The client checked
the full payload length and that each frame after the first differed
from its predecessor.

```text
PASS camera YUY2 160x120 intersection and pin open
PASS camera frame read: 1 of 3, 38400 payload bytes, 112 header bytes
PASS camera frame read: 2 of 3, 38400 payload bytes, 112 header bytes
PASS camera frame read: 3 of 3, 38400 payload bytes, 112 header bytes
STRMTEST: 4 checks, 0 failed
```

## OSR2 removal with outstanding kernel reads

`avs-53s-osr2-2` was a single QEMU reading that ended at the guest
boot limit and exited 2. `run-debugcon.log` identifies the selected
child and shows that its pin opened and paused. All four reads were
already complete before the removal gate could withdraw the child.

```text
WKSTRMC: PASS child 2 capture interface selected: status 00000000, 0 bytes
WKSTRMC: PASS relative pin opened for removal: status 00000000, 0 bytes
WKSTRMC: PASS pin paused for removal: status 00000000, 0 bytes
WKSTRMC: FAIL minidriver held reads before bus withdrawal: status 00000000, 0 of 4 reads
WKSTRMC: FAIL reads pending before bus withdrawal: status 00000103, 0 of 4 reads
WKSTRMC: FAIL reads completed STATUS_DEVICE_REMOVED with handles open: status c00002b6, 0 of 4 reads
WKSTRMC: 18 checks, 3 failed
```

The counts identify a failure before the minidriver held any read. The
client logged the expected read status in its summary and omitted
individual dispatch and completion statuses. One candidate is the VMM
mapping call used for each locked frame. The Windows 95 DDK's
`KERNEL.DOC`, `_PageCommitPhys`, lists `PC_INCR`, `PC_USER` and
`PC_WRITEABLE` for this service. The mapping passed `PC_FIXED` in
addition to `PC_WRITEABLE`. It now passes `PC_WRITEABLE` alone for
each already-locked page, and the client logs early dispatch and
unexpected completion statuses. The VMM platform host test checks the
flags, page numbers and rollback after a failed commit.

The local retry `avs-53s-osr2-3` was a single Windows 95 OSR2 QEMU
reading and exited 0. The source for the staged OSR2 package is
available at rdc-winwdm commit
`da1ede90bb4679a459c6ef83c57818d30af9a752`. The run's `result.json`
records the hashes of `WINWDM.386`, `STREAM.SYS`, `WKSTRMC.SYS`,
`WKSTRM.SYS` and `WKBUS.SYS` and the same OSR2 base hash as above.

The kernel client selected WKBUS child 2, opened its pin and paused it.
All four reads were still pending when the test bus withdrew the child.
`run-debugcon.log` shows surprise removal, final removal of that child
and the result for the reads while both client handles were open.

```text
WKSTRMC: PASS reads pending before bus withdrawal: status 00000103, 4 of 4 reads
WKSTRMC: PASS test bus withdrew child 2: status 00000000, 0 bytes
WKSTRM: surprise removal with 4 reads held
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: SURPRISE_REMOVAL 00000000
WINWDM PnP: WKBUS\CHILD2\D9E02504&2: REMOVE_DEVICE 00000000
WKSTRMC: PASS reads completed STATUS_DEVICE_REMOVED with handles open: status c00002b6, 4 of 4 reads
WKSTRMC: 19 checks, 0 failed
```

The minidriver reported zero overlaps, IRQL faults, MDL faults and data
faults at uninitialization. This completes the Windows 95 OSR2 removal
reading for clause b of task 5.3-R.

## Windows 95 OSR2 Win32 gateway

The single QEMU emulator job `avs-c-osr2-strm-3` exited 0 on the same
OSR2 base. It ran STRMTEST through the QA WDMKIT video gateway from
rdc-winwdm commit `d671f3b6293144389ba0e27a5137fb3748009473`.
`result.json` and the staged files agree on the binary hashes.
The stream, large-frame and removal phases passed 20 of 20, 6 of 6 and
12 of 12 rig checks, respectively. The
[gateway test record](gateway-stream-pins.md#windows-95-osr2-stream-class-lifecycle)
gives the fixture hashes and the serial and debug console excerpts.

The stream phase read pin creation, STOP, ACQUIRE, PAUSE and RUN,
24 patterned reads with one or two headers, targeted cancellation
with the other read still held, STOP and restart, pin close with
reads held, and reading after filter-before-pin close with the pin
instance count returning to zero. The large-frame phase verified
all 614400 bytes of the patterned sample and the surrounding
sentinels. The removal phase withdrew WKBUS child 2 with one WAIT
blocked and a second read queued. The WAIT returned 1167 and both
reads reported `STATUS_DEVICE_REMOVED` with no sample while the pin
and filter stayed open. Both handles closed, the same child restarted
and a new client reused all seven read places.

The serial logs give these results across the three phases.

```text
PASS a pin: status 00000000
PASS a new pin's state (KSSTATE_STOP): state 0
PASS the pin's state (KSSTATE_RUN)
PASS read 23 (2 headers): status 00000000, 96 bytes, frame 34, frame 35
PASS targeted gateway cancellation
PASS patterned sample after STOP and restart: status 00000000, 48 bytes, frame 0
PASS the filter's handle closed before the pin's
PASS pin 0's instances after both closed: 0
STRMTEST: exiting with WAIT blocked and pin and filter open
PASS 614400-byte patterned sample and sentinels
PASS one WAIT blocked and a second read queued
PASS reads completed STATUS_DEVICE_REMOVED with no sample: 2 of 2, pin and filter still open
```

On client exit, the blocked WAIT timed out with 1460 and released its
reference before VWIN32 sent the two close notices. The debug log then
shows both CLEANUPs and CLOSEs, and the recovery client reused both
binding places and read a sample on each of the seven read places.
This completes the clause c guest reading. The QA image advertised
video for the run. Release gateway enablement is tracked under record
0053 and tasks 3.6 and 3.6-R.

## Packaging and other coverage limits

The first four NT runs used floppy files and the `INST.TXT` logs show
`HOSTCTL install` placing `STREAM.SYS` in `System32\Drivers`. The
follow-up on NT 4.0 exercised the Explorer installer's `HOST` staging
and the missing-file placement from that folder. The NT 3.51 runs
used floppy-staged kit files. The
[installation instructions](../using/install.md#install) list the
Program Manager installer for NT 3.51 and the Explorer installer for
NT 4.0. The OSR2 retry verified Explorer installer placement and stage
2 use of that copy. Task 5.3, step 7 records the package and installer
host checks.

The recorded QEMU readings cover task 5.3-R and record 0033 section 8,
steps 5 to 7. Step 5 has the overlapping NT 4.0 failed probes and a
successful read afterwards. Step 6 has both NT minidriver variants,
the OSR2 stage 2 kernel client, removal with pending reads on all
three guests, the simulated NT 4.0 camera and the OSR2 Win32 pin
lifecycle. Step 7 has the NT missing-file and existing-file paths and
the OSR2 install and load path for `STREAM.SYS`.
