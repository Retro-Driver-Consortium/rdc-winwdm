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

`WDMHOST.SYS` built by `installer/build_msvc.py host` with MSVC 6.0, the Windows 2000 DDK's headers and the NT 4.0 DDK's libraries, at the branch's code before its review's last fixes: 184,320 bytes, 101 imports; `scripts/check-imports.py` holds them to `scripts/imports/wdmhost.sys.allow` (1 image, 0 failed), and every one is exported by `NTOSKRNL.EXE` or `HAL.DLL` of NT 3.1, 3.5, 3.51 and 4.0 (read with rdc-usb-windows's `scripts/gap/pe.py`). The build after those fixes is given below where it was made.

## Not covered

The request's locking, the retry of nodes with no driver, the wait's loop and the boot start run only in a guest; the host test covers their pure decisions alone.
