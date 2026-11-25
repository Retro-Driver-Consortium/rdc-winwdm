# The gateway for Win32 programs on Windows 95: test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0029 (roadmap task 3.4): the gateway's host tests in its release build and in its `WK_KIT_LOAD` build, the Plug and Play manager's cases for it, the altered copies, the images, the import and run-time checks, and `kitload-check`. Host only: nothing here was run in a guest. The record's section 5 guest readings 1 to 6, on Windows 95 OSR2 and retail, are written as the branch's guest jobs and are release-blocking; until they pass, question 181's condition and the premise of the record's section 3.1 (a pass runs while a Win32 thread blocks in `W32_DEVICEIOCONTROL`) are not shown.

## 1. How it was run

In a copy of `src` of branch `wt/wwnext10` under WSL 2: the build host's GCC 15.2.0 for the host tests, the i686 MinGW-w64 cross compiler (GCC 13, `win32` threads) with GNU Binutils 2.45.90 for the images, NASM 3.01, JWlink 1.9beta 13, and the Open Watcom 2 of `docs/testing/programs-runtime.md` for `GATETEST.EXE`. `make check kernel kitload-check imports build/WKGATE.SYS build/GATETEST.EXE rt-check`, then `make check` again after the Plug and Play test's summary line was extended, then the first command again after `dev` was merged into the branch, then `make check kernel kitload-check imports` after the fixes of the carry flag, the request and slot reservations, the node list and the teardown mode (the fifth block of the outputs), then once more after the count write was checked and a request's place held until its buffers are freed (the sixth block), and again after a close during an open's last count write was made to be seen (the last block). All six ended with status 0. The lines quoted are in [vmm-gateway/host-runs.txt](vmm-gateway/host-runs.txt).

## 2. Host tests

- `vmm_gate_test` (new), built twice: as the module's release build and with `WK_KIT_LOAD`. Each printed "vmm_gate_test: 153 checks, 0 failures" in the last run (143, 148 and 150 before those fixes); the release build printed "WK_IOCTL_LOAD refused as unknown", the other "WK_IOCTL_LOAD handed to the kit". It links the gateway with the real scheduler, objects, hosted I/O manager and files, a stand-in platform whose semaphore drives passes (the clock 10 ms a turn) and whose caller ranges are a table, the Plug and Play manager's four calls as a model, and a model driver with a link, a link named like an interface and an interface with a reference string. Its cases are the record's section 5 list: the opens refused (a pair of zeros, a `\Device` name, an unknown name, a backslash that is no interface's, an event's name, a bad character, 321 characters, no NUL) with nothing reaching the driver; the CREATE's mode, options, sharing and access mask (access 0, generic read and write, read data, generic all, `SYNCHRONIZE` in each); an interface's `FileName` `\pinref` and a look-alike link's empty one; a refused CREATE; a deleted device; buffered round trips, `STATUS_BUFFER_OVERFLOW`, an error, out-direct (untouched bytes, a short answer, an `Information` above the length, copy-back on error), in-direct (a read-only buffer, nothing copied back), neither refused, the 256 KB limit, ranges outside, absent, system, read-only for output and wrapping, an output gone by the copy-back; a count range gone by then (refused); a request still counted among the eight at its copy-back's page lock and not after; the access bits; an overlapped control; device type 8337h; the kit's controls handed on; the status table; a control cancelled at 30 seconds and two completions that beat or outlast the cancel; eight requests at once and a ninth refused; the closes (CLEANUP cancelling a pending control and CLOSE after it, both with `RequestorMode` `UserMode`, a close and the close thread run while a control's page lock blocks (the control's own reference holding the file, CLEANUP then and CLOSE only after the control), `WK_GATE_CLOSE` then `DIOC_CLOSEHANDLE`, a close during an open, a close while the open's last count write blocks (`ERROR_INVALID_HANDLE`, CLEANUP and CLOSE sent, the slot freed), a close with no memory left); `DIOC_OPEN` of a bound pair; a deleted device's controls; the interfaces, nodes and removal answers; the 64 slots with one held by a driver's own reference until its CLOSE; 64 doubtful pairs.
- `vmm_pnplife_test`: "PASS: 319 Plug and Play lifecycle checks", with the gateway's cases added: the interfaces as programs get them (enabled only, with the disabled ones, too short a buffer), an interface resolved by its entry without case and a disabled one not, the nodes with their parents' ids, an unknown, empty and foreign device id refused with nothing removed, a veto through CONFIGMG's query (nothing removed), the removal of a controller and its child.
- The modules this branch changes keep their tests' counts: `vmm_obj_test` "PASS: 66 object checks", `vmm_hio_test` "PASS: 83 I/O manager checks", `vmm_file_test` "PASS: 209 file checks". Every other host test of `make check` printed its pass line.

## 3. Altered copies

Each copy changes one place of a source in a copy of `src`, builds the test named with the build host's compiler and runs it; a copy is caught when its test fails. All 24 were caught ([vmm-gateway/altered.txt](vmm-gateway/altered.txt)); two of them (the caller's input address given to the driver, and reads left unchecked) were caught by the test crashing on the address it was given, not by a check line.

| Copy | Test |
|---|---|
| `RequestorMode` `KernelMode` | `vmm_gate_test` |
| the caller's input address given to the driver | `vmm_gate_test` (crash) |
| the output copied for an error | `vmm_gate_test` |
| `METHOD_NEITHER` passed | `vmm_gate_test` |
| the buffer limit off | `vmm_gate_test` |
| the caller's ranges read unchecked | `vmm_gate_test` (crash) |
| ranges written checked only as read | `vmm_gate_test` |
| the access check off | `vmm_gate_test` |
| a `\Device` name opened | `vmm_gate_test` |
| a code of device type 8337h passed to the driver | `vmm_gate_test` |
| CLEANUP left to the last reference | `vmm_gate_test` |
| the stale binding kept at `DIOC_OPEN` | `vmm_gate_test` |
| removal of a foreign devnode allowed | `vmm_pnplife_test` |
| the cancel at 30 seconds left out | `vmm_gate_test` (a semaphore never signalled) |
| the generic rights passed unmapped | `vmm_gate_test` |
| the doubtful pair cleared at `DIOC_CLOSEHANDLE` | `vmm_gate_test` |
| a close that needs memory of its own | `vmm_gate_test` |
| `WK_IOCTL_LOAD` handed on in the release build | `vmm_gate_test` |
| the CLEANUP and CLOSE of a gateway file left `KernelMode` | `vmm_gate_test` |
| the binding's file referenced only after the caller's page locks | `vmm_gate_test` |
| a count that cannot be written ignored | `vmm_gate_test` |
| a request's place given back before its copy-back | `vmm_gate_test` |
| a close during the open's count write not seen | `vmm_gate_test` |
| an out-direct control's count taken from the copy | `vmm_gate_test` |

The arena and page-entry checks themselves (`WkPlatCallerLock`, `vxd_plat.c`) call the VMM and are not host-tested; the copies above alter the gateway's use of them.

## 4. The images and the checks

- `build/WINWDM.386` and the five `W1xx.386` targets linked with the gateway; `scripts/check-imports.py` over the 20 images of `make imports`: "check-imports: 20 images, 0 failed", each VMM image 67 imports, `_CONFIGMG_Query_Remove_SubTree` (0033000Ch) added to their lists.
- `make kitload-check`: "kitload-check: no release VMM image holds WkVxdLoad; build/kitload/WINWDM.386 does" (the link maps read for the symbol `_WkVxdLoad`). So `WK_IOCTL_LOAD` is answered only by the test image, as the maintainers answered (record 0029, section 8).
- `build/WKGATE.SYS` built; its 26 imports from `ntoskrnl.exe` are each named in an export table of the VMM backend (`src/kernel/vxd_*.c`, `wdmrtl.c`, `wdmsvc.c`, `wdmnotify.c`) (a reading of names, not of a load).
- `build/GATETEST.EXE` built with the project's run time; `rt-check`: "ok build/GATETEST.map: 9 modules (7 from the run time), libraries kernel32.lib, wkrt32.lib".

## 5. Not read

No guest: the readings of the record's section 5 (1 to 5 on Windows 95 OSR2 and retail, 6 with `rdcuxhci.sys` on `qemu-xhci`) are the branch's guest jobs, release-blocking, not read yet in a guest. The second machine's wrapper for them and the test driver's root devnode entries are written with that round.
