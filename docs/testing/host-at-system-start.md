# The driver host at the system's start, host-tested and built

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0035; questions 378 to 382. Host-only: nothing here was run in a guest. The readings are rdc-usb-windows's task 19.5-R (text-mode Setup from its driver disk, a first start from a USB disk), named in the note to task 4.6.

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

## Not covered

The request's locking, the retry of nodes with no driver, the wait's loop and the boot start run only in a guest; the host test covers their pure decisions alone.

## USB boot disk wait (record 0035, section 4.1)

`build_msvc.py host` built `WDMHOST.SYS` from the working tree based on
`b3219d779f709ba27d77feda03d608dcca2b6a02` with MSVC 6.0, the Windows
2000 DDK headers and NT 4.0 DDK libraries. The image is 245,760 bytes,
SHA-256 `5e76c9ec865ee7009fc1efd7ded85c3929309e23f08750278ef4086ba1895a77`.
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

The revised wait has yet to be read in a guest. Repeat cold starts
on NT 4.0 UHCI with one hosted USB disk, then read the missing disk
and IDE controls. Use the storage trace that writes the LUN line
directly to the debug console when checking its order against the
host marker. The normal storage log can drain after the event.
