# The driver host at the system's start, host-tested and built

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0035; questions 378 to 382. The original host tests are below, followed by the boot-start tests and the NT 4.0 cold-start readings of the USB disk wait. The text-mode Setup readings are covered by
rdc-usb-windows's task 19.5-R, named in the note to task 4.6.

## The pure pieces

`qa/hpure_test.c`, built with the build host's gcc (`-Wall -Wextra -Werror`) and run: 134 checks, 0 failures, among them `WhBootName` (a path's base name for the provider: with and without a folder, a drive and a slash, a name of 8.3 at its longest; refused: no name, too long, not 8.3, a mark no 8.3 name holds, no room, no path) and `WhBootWaitDone` (no wait where either value is 0, the total ending it pending or not, pending holding it past the quiet time, quiet reached, a clock that wraps).

Altered copies of `host/hpure.h`, each built and run against the same test:

| Copy | Change | Failures |
|---|---|---|
| 1 | a name as long as the room taken | 1 |
| 2 | the total honoured only while work is pending | 1 |
| 3 | pending work not holding the wait | 2 |
| 4 | a name ending in a dot taken | 1 |

## The image

`WDMHOST.SYS` built from commit `7059dc53`'s source (a clean export of that commit, whose code is `6b5c9912`'s) by `installer/build_msvc.py host` with MSVC 6.0, the Windows 2000 DDK's headers and the NT 4.0 DDK's libraries: `build_msvc: host done`, 184,320 bytes, SHA-256 `82759c417440fb113504e0d07f0e5f60f3aafb0441798db275a974c76bbfd68f`. `scripts/check-imports.py` holds its imports to `scripts/imports/wdmhost.sys.allow`: 101 imports, 1 image, 0 failed; the list has 101 rows, so the image imports every row and nothing else. Each row was read as exported by `NTOSKRNL.EXE` or `HAL.DLL` of NT 3.1, 3.5, 3.51 and 4.0 (rdc-usb-windows's `scripts/gap/pe.py`) against an earlier build of this branch, from a working state no commit holds, which imported the same 101; that reading was not repeated for this image. `make check` in the same tree, with this image in `src/build`, ended with exit 0 (`hpure_test` 134 checks, 0 failures, among its suites).

## Boot-start host tests (record 0035, section 5)

The test results recorded in the implementation commits are:

| Source commit | Cases added to `hpure_test` | Checks | Altered copies rejected |
|---|---|---:|---|
| `628f219165b8df961f895dc666e3cb7816bf2ae8` | `WhSystemModules` and `WhScanImage` | 973 passed | Seven, including restoration of the early return when the loader record is absent |
| `82f3a1798f79e1155e171812fd004c3ee29a5521` | `WhTouchSection` | 984 passed | Six new copies and the seven earlier copies |

At both commits, `make check` exited 0 and `make imports` checked 38
images with 0 failures. These counts are for the boot-start changes.
The later 1,003-check run below includes the USB disk wait.

## Boot image open diagnostics

`make check` ran `hpure_test` with 1009 checks and zero failures. The provider lookup cases pair file-open name and path failures with the two absent-device statuses. They also cover an absent provider after an unrelated file-open failure and distinguish other lookup failures, including access denied and insufficient resources. An altered copy with the boot-start diagnostic classification disabled failed both missing-volume cases.

A host-side harness compiled the file read and provider fallback from `hload.c` with stubs for NT I/O and logging. Six reads exercised the file-first path, both absent-device statuses with one diagnostic between them, an unexpected probe failure with its status logged, a provider that opened without the image, and a subsequent successful provider read.

The MSVC 6.0 host build passed and its 116 imports matched the allowlist. The debug output, per-driver registry results, and recovery through a later kernel request are still to be read in a guest.

## Boot-start emulator readings (record 0035, section 5)

The installed NT 3.51 and 4.0 systems booted from USB behind xHCI in
QEMU, one start pair on each system. The host ran with `Start` 0 in
the "SCSI miniport" group. On both systems the host logged zero for
`DriverSection` and `DriverStart`, and found the kernel and HAL by
address scan. On NT 3.51 it logged the read at `a0680` in `.edata`
after the address was reported invalid. It identified each kernel
version, loaded the hosted drivers from the provider and reached logon
without a STOP screen on both systems.

Source: rdc-usb-windows, commit `12d713bce1dc80434683bd77853ddfbd70c30a7a`,
`docs/testing/nt-system-on-usb.md`, "What was read", SHA-256
`83b5e917333291f8d1d177633fbd688f25c10a96757569bdd8a8384594d52288`.

## Host test scope

The host tests cover the pure decisions. The request's locking, the retry
of nodes with no driver, the wait loop and the boot start run in a guest.

## USB boot disk wait (record 0035, section 4.1)

`build_msvc.py host` built `WDMHOST.SYS` from the working tree based on
`b3219d779f709ba27d77feda03d608dcca2b6a02` with MSVC 6.0, the Windows
2000 DDK headers and NT 4.0 DDK libraries. The built changes are in
rdc-winwdm commit `73e99b3`. The image is 245,760 bytes, SHA-256
`5e76c9ec865ee7009fc1efd7ded85c3929309e23f08750278ef4086ba1895a77`.
The import check passed for the image (107 imports, 88 reader self-tests).
The linker repeated the LNK4078 warning for multiple .data section attributes.

The native Windows `hpure_test` passed all 1,003 checks. The 19 USB wait
checks cover the cap, exit conditions, SCSI port suffixes and storage arrival.
The arrival cases cover a mixed-case USB device ID, absence of the port,
a failed start, a PCI ID, the bare USB prefix, an empty ID and a null ID.
The executable used a fixed low image base because its mapping model
represents an address as an unsigned long. `hshutdown_test` passed all 47
checks after the device ID prefix helper moved.

Each of seven altered copies of `src/host/hpure.h` built and was rejected
by `hpure_test`.

| Alteration | Failed checks |
|---|---:|
| Ignore the preset cap | 1 |
| Time out only after the deadline | 1 |
| Ignore arrival at the deadline | 1 |
| Accept a nondecimal SCSI port suffix | 1 |
| Ignore whether the start succeeded | 1 |
| Ignore whether the driver created a numbered SCSI port | 1 |
| Ignore the device ID | 4 |

`make check` stopped before the suites ran because MSYS make could not
create its signal pipe (Win32 error 5). Native Windows runs passed 56 of
the target's 94 C suites, including `hpure_test`. The runner could not
build 37 suites, and `hrundown_test` timed out twice. `wavemidi_test`
failed three checks in the parallel run and passed all 337 in a retry.
Seventeen of the 18 script self-tests passed. The remaining
`pldrprobe_check_test.py` requires working make. The five MSVC self-test
programs passed all 687 checks. The text, lists, kits and fragments checks
passed. The four repository script-test suites passed 101 cases and
skipped two.

### NT 4.0 cold starts

Two sets of five cold starts per controller in QEMU, on two hosts. Each
start used a fresh copy of the same installed NT 4.0 FAT16 image and kept
its original `BOOT.INI`. The USB cases had one disk on root port 1 and
no IDE disk. The EHCI controller had three UHCI companions. The fix used
the `WDMHOST.SYS` image above with `BootDiskWaitMs` set to 25,000.
The same `rdcuboot.sys` (SHA-256
`bed31afab103781bc67891e4d277ff8c0f4da9a7d7f440e9f995d6ca1f87a212`)
was used for every start. A serial `READY 1` from the pre-logon service
counted as a boot. STOP codes were read from the guest screen.

| Controller | Boots, first set | Boots, second set | Guest storage-start exit, first and second sets (ms) |
|---|---:|---:|---|
| UHCI | 5/5 | 5/5 | 852-11,460 and 1,758-2,299 |
| EHCI | 5/5 | 5/5 | 529-2,039 and 672-895 |
| xHCI | 5/5 | 5/5 | 0 in all ten |

All 30 USB starts booted with the 25,000 ms preset and no bugchecks,
USB timeouts or ordinary tree exits. UHCI and EHCI exercised delayed
arrival, with the LUN line printed before the storage-start exit.
All ten xHCI starts booted with storage already started when the wait
began, showing that the new wait still allows xHCI to boot in the
no-delay case. The local debug-port captures show the successful storage
start before the wait. Both sets show the wait exit at 0 ms and the
buffered LUN line printed afterward in the same boot. A separate direct
LUN marker that times the probe itself was unavailable on xHCI.

Both xHCI queue jobs reported `pass=False` on all five starts and
exited with status 1 because their check required the LUN line before
the wait exit. The pass flags were re-judged offline for the no-delay
case using the serial `READY 1` marker, the 0 ms wait exit and the
buffered LUN line in the same boot.

The old UHCI control used the earlier `WDMHOST.SYS` (SHA-256
`e0008b37892dd161346e7091e4513581d42f10ff360a042b94510be26e2d4af6`)
and the 4,000 ms quiet period with a 10,000 ms total. One of five
cold starts booted. The other four ended in STOP 0x7B after quiet exits
at 4,177, 4,160, 4,086 and 4,055 ms, with no LUN line. The passing
start printed its LUN before the 4,821 ms quiet exit.

With the revised host and an IDE system disk plus a separate UHCI disk,
`BootDiskWaitMs` was absent. Both starts booted, with ordinary tree waits
of 5,497 and 5,389 ms and zero USB-wait markers. The USB disk missing
with the 25,000 ms wait enabled remains to be read in a guest.
