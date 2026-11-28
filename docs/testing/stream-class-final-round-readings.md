# Stream class final-round guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Each run below is a single QEMU emulator reading for roadmap task 5.3-R
and [design record 0033](../design/0033-stream-class-library.md), section 8,
steps 5 and 6. The runs used overlays of the rig's Windows NT 4.0, Windows
NT 3.51 and Windows 95 OSR2 bases. The NT harness resolves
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
two client threads. The logs do not trace simultaneous entry to the
kernel routine or record a separate job under that name.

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

The Windows 95 client covers the filter and its advertised pins. Pin
creation, states, frame reads and cancellation on Windows 95 remain
outside this reading, as described in record 0033, section 8, step 6.

## Packaging and other coverage limits

The NT `INST.TXT` logs show `HOSTCTL install` placed `STREAM.SYS` in
`System32\Drivers` on all four runs, using the floppy files. This reads
the missing-file placement in record 0033, section 3.9. Preservation of
an existing copy was not exercised in these guests. The Windows 95
rig staged the library beside the VxD itself, so placement by the
Explorer installer remains unread for 5.3-R. The NT wrapper likewise
supplied the files alongside each other on the floppy, so the runs did
not exercise the Explorer installer's NT `HOST` staging. The package
and installer host checks are recorded under task 5.3, step 7.

These readings used the test minidriver. They did not exercise
`uvcm2.sys` with the simulated camera, which record 0033 lists as a
separate driver reading. The guest ejects also did not cover removal
with outstanding reads.
