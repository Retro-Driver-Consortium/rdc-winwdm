# The host's processor affinity and word for a hosted msi4nt image: host tests

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0045, section 5; questions 530 to 537. Host only: no guest reading has been taken; the guest readings are task 4.8-R (`docs/roadmap.md`; design record 0045, section 5).

## The pure pieces

`src/qa/haffinity_test.c` over `src/host/haffinity.h`, built with the build host's compiler at the Makefile's flags (`-std=c11 -Wall -Wextra -Werror -O2`, `src/mk/nt.mk`) and run by `make check`: 92 checks, 0 failures. Its six parts:

- the mask cut (`WhAffinityMask`, section 3.4): none for 0, the low n bits for n below 32, every bit at 32 or more; the caller's mask and the active mask;
- the arrival loop (`WhAffinityArrive`, section 3.2): arrival at once, after one wait and after 16 waits (17 looks), never; each call's count its own; the waits pointer untouched when not asked for;
- the word's rule (`WhVouchPoints14`, `WhVouchWord`, section 3.3): 1 only when the version is NT 3.1 to 4.0, the count is read and is 1 or the system service is present, the delay and `PsCreateSystemThread` and the process names are found, and the library's names are found (points 1 to 4), and the caller is in the System process (point 5); each input turned off in turn fails it;
- the PIC word (`WhVouchPicPoints`, `WhVouchAnswer`, section 3.9): given only with the affinity word's points and a count of 1 (not on NT 5, not with two processors, not without the library's names or a known count); the answer per service, 1 for services 1 and 2 only when that word's points and the System-process look hold, 0 for services 0, 3 and `0xFFFFFFFF`, the look asked only when the points hold;
- the attributes copy (`WhAttributesCopy`, section 3.6): a NULL pointer passes through; on a kernel of 5 or later the caller's block unchanged and the storage not written; below 5 a copy with `OBJ_KERNEL_HANDLE` (0x200) cleared and every other field and bit kept, the caller's block never written.
- the forwarding the three wrappers share (`WhAttributesForward`, section 3.6; `PsCreateSystemThread` in `host/hkernel2.c`, `ZwOpenKey` and `ZwCreateKey` in `host/hreg.c`): through a fake native routine, NULL attributes forwarded as NULL; below 5 the routine given the copy, `OBJ_KERNEL_HANDLE` cleared and the rest kept, the caller's block unchanged byte for byte; on 5 and 5.1 the caller's own block; the routine's failure returned unchanged; a routine not resolved answered `STATUS_NOT_SUPPORTED` with nothing called.

`make check` as a whole passes.

## The image

`WDMHOST.SYS` built from the branch's source by `installer/build_msvc.py host` with MSVC 6.0 at `-W3 -WX`, the Windows 2000 DDK's headers and the NT 4.0 DDK's import libraries. `scripts/check-imports.py` holds its imports to `scripts/imports/wdmhost.sys.allow`: 105 imports, 0 failed; the list has 105 rows, so the image imports every row and nothing else. The routines the new work needs, `ZwSetInformationThread`, `KeDelayExecutionThread` and `PsCreateSystemThread`, are resolved by `WhSystemRoutine`, not imported, so the host imports no new name (design record 0045, section 4).

## The surface tables

`PsCreateSystemThread` is answered by the host on NT 3.1 to 4.0 (the one stated exception to the kernel's routine first, design record 0045, section 3.6): its row's four host columns in `docs/testing/wdm-120-surface/wdm120-surface.csv` and its four in `docs/testing/wdm-10-surface/coverage.csv` read `host`, and `wdm120-state.csv`'s Host record column cites 0045. The level check (`qa/wdm_level_surface.py levelcheck`, run by `make check`) passes.

## Not read

No guest reading has been taken: nothing of this ran under the host in a guest. The guest readings are task 4.8-R (design record 0045, section 5): rdc-usb-windows's `rdcuxhci.sys` in interrupt mode 4 with the new msi4nt under the host on NT 4.0 `halapic.dll` with one processor and `halmps.dll` with two; through msi4nt's PIC-mode path (its record 13) with both words given on NT 4.0 `hal.dll` and on NT 3.1, NT 3.5 and NT 3.51 on Standard PC, with the controller's line private, sustained counted deliveries, the recovery after an earlier level-sensitive connect and the refusals of that record's section 5; the refusal on `hal.dll` only under a host without the PIC word; NT 3.51 and NT 3.5 on an APIC-mode HAL only if such a system starts on QEMU.
