# The host's processor affinity for a hosted msi4nt image: host tests

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0045, section 5; questions 530 to 537. Host only: no guest reading has been taken; the guest readings are task 4.8-R (`docs/roadmap.md`; design record 0045, section 5).

## The pure pieces

`src/qa/haffinity_test.c` over `src/host/haffinity.h`, built with the build host's compiler at the Makefile's flags (`-std=c11 -Wall -Wextra -Werror -O2`, `src/mk/nt.mk`) and run by `make check`. After removal of the private-word tests, 60 checks remain from the earlier passing suite; they have not been rerun here. Its four parts:

- the mask cut (`WhAffinityMask`, section 3.4): none for 0, the low n bits for n below 32, every bit at 32 or more; the caller's mask and the active mask;
- the arrival loop (`WhAffinityArrive`, section 3.2): arrival at once, after one wait and after 16 waits (17 looks), never; each call's count its own; the waits pointer untouched when not asked for;
- the attributes copy (`WhAttributesCopy`, section 3.6): a NULL pointer passes through; on a kernel of 5 or later the caller's block unchanged and the storage not written; below 5 a copy with `OBJ_KERNEL_HANDLE` (0x200) cleared and every other field and bit kept, the caller's block never written.
- the forwarding the three wrappers share (`WhAttributesForward`, section 3.6; `PsCreateSystemThread` in `host/hkernel2.c`, `ZwOpenKey` and `ZwCreateKey` in `host/hreg.c`): through a fake native routine, NULL attributes forwarded as NULL; below 5 the routine given the copy, `OBJ_KERNEL_HANDLE` cleared and the rest kept, the caller's block unchanged byte for byte; on 5 and 5.1 the caller's own block; the routine's failure returned unchanged; a routine not resolved answered `STATUS_NOT_SUPPORTED` with nothing called.

The private-word checks have been removed under the maintainers' decision in design record 0045, section 3.3. The standard affinity and attributes checks remain. The current verification is recorded below.

## The earlier image

Before removal of the private export, `WDMHOST.SYS` was built by `installer/build_msvc.py host` with MSVC 6.0 at `-W3 -WX`, the Windows 2000 DDK's headers and the NT 4.0 DDK's import libraries. `scripts/check-imports.py` holds its imports to `scripts/imports/wdmhost.sys.allow`: 105 imports, 0 failed; the list has 105 rows, so the image imports every row and nothing else. The routines the new work needs, `ZwSetInformationThread`, `KeDelayExecutionThread` and `PsCreateSystemThread`, are resolved by `WhSystemRoutine`, not imported, so the host imports no new name (design record 0045, section 4).

## The surface tables

`PsCreateSystemThread` is answered by the host on NT 3.1 to 4.0 (the one stated exception to the kernel's routine first, design record 0045, section 3.6): its row's four host columns in `docs/testing/wdm-120-surface/wdm120-surface.csv` and its four in `docs/testing/wdm-10-surface/coverage.csv` read `host`, and `wdm120-state.csv`'s Host record column cites 0045. The level check (`qa/wdm_level_surface.py levelcheck`) passes after removal: 466 names, host exact 446, partial 20, missing 0, option 20.

## Verification after removal

`scripts/check-text.py`: 1290 files, 60 self-test cases, passed. `scripts/check-lists.py`: 41 ticked tasks, task numbers and summaries passed. `qa/vxd_export_tables.py selftest` passed; `scripts/check-imports.py --self-test`: 88 cases, 0 wrong. No import list contained the removed private name; the host still resolves its affinity dependencies at run time, so its import list stays unchanged.

The requested WSL `make check` could not start: access to the WSL service was denied. No C compiler was available on the command search path for a local rerun. The level-surface self-test also could not create its fixture directories because access was denied, including when its temporary directory was placed under the build directory. The level check itself passed. The image has not been rebuilt after removal.

## Not read

No guest reading has been taken: nothing of this ran under the host in a guest. (Since then the sample of msi4nt 1.0.0 has run under the host on NT 3.1, 3.50, 3.51 and 4.0, on `hal486c.dll`, `halapic.dll` and the two-processor `halmps.dll`; what is still unread is listed in [wwusb-usb-readings.md](wwusb-usb-readings.md), section "4.8-R and 4.9-R".) The guest readings are task 4.8-R (design record 0045, section 5): rdc-usb-windows's `rdcuxhci.sys` in interrupt mode 4 with the new msi4nt under the host on NT 4.0 `halapic.dll` with one processor and `halmps.dll` with two; through msi4nt's PIC-mode path (its record 13) on NT 4.0 `hal.dll` and on NT 3.1, NT 3.5 and NT 3.51 on Standard PC, with the controller's line private, sustained counted deliveries, the recovery after an earlier level-sensitive connect and the refusals of that record's section 5; the library's refusal when its target-processor check fails or the PIC-mode active mask is not 1; NT 3.51 and NT 3.5 on an APIC-mode HAL only if such a system starts on QEMU.
