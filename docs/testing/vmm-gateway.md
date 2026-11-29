# The gateway for Win32 programs on Windows 95: test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0029 (roadmap task 3.4): the gateway's host tests in its release build and in its `WK_KIT_LOAD` build, the Plug and Play manager's cases for it, the altered copies, the images, the import and run-time checks, and `kitload-check`. Host only: sections 1 to 5 record the host work. Sections 6 and 7 record later emulator readings. The record's section 5 guest readings 1 to 6, on Windows 95 OSR2 and retail, are written as the branch's guest jobs for a later release (roadmap question 574). Reading 5's held child was read on both editions. Until the remaining checks pass, question 181's condition and the premise of the record's section 3.1 (a pass runs while a Win32 thread blocks in `W32_DEVICEIOCONTROL`) are not shown.

## 1. How it was run

In a copy of `src` of branch `wt/wwnext10` under WSL 2: the build host's GCC 15.2.0 for the host tests, the i686 MinGW-w64 cross compiler (GCC 13, `win32` threads) with GNU Binutils 2.45.90 for the images, NASM 3.01, JWlink 1.9beta 13, and the Open Watcom 2 of `docs/testing/programs-runtime.md` for `GATETEST.EXE`. `make check kernel kitload-check imports build/WKGATE.SYS build/GATETEST.EXE rt-check`, then `make check` again after the Plug and Play test's summary line was extended, then the first command again after `dev` was merged into the branch, then `make check kernel kitload-check imports` after the fixes of the carry flag, the request and slot reservations, the node list and the teardown mode (the fifth block of the outputs), then once more after the count write was checked and a request's place held until its buffers are freed (the sixth block), and again after a close during an open's last count write was made to be seen (the last block). All six ended with status 0. The lines quoted are in [vmm-gateway/host-runs.txt](vmm-gateway/host-runs.txt).

## 2. Host tests

- `vmm_gate_test` (new), built twice: as the module's release build and with `WK_KIT_LOAD`. Each printed "vmm_gate_test: 153 checks, 0 failures" in the last run (143, 148 and 150 before those fixes); the release build printed "WK_IOCTL_LOAD refused as unknown", the other "WK_IOCTL_LOAD handed to the kit". It links the gateway with the real scheduler, objects, hosted I/O manager and files, a stand-in platform whose semaphore drives passes (the clock 10 ms a turn) and whose caller ranges are a table, the Plug and Play manager's four calls as a model, and a model driver with a link, a link named like an interface and an interface with a reference string. Its cases are the record's section 5 list: the opens refused (a pair of zeros, a `\Device` name, an unknown name, a backslash that is no interface's, an event's name, a bad character, 321 characters, no NUL) with nothing reaching the driver; the CREATE's mode, options, sharing and access mask (access 0, generic read and write, read data, generic all, `SYNCHRONIZE` in each); an interface's `FileName` `\pinref` and a look-alike link's empty one; a refused CREATE; a deleted device; buffered round trips, `STATUS_BUFFER_OVERFLOW`, an error, out-direct (untouched bytes, a short answer, an `Information` above the length, copy-back on error), in-direct (a read-only buffer, nothing copied back), neither refused, the 256 KB limit, ranges outside, absent, system, read-only for output and wrapping, an output gone by the copy-back; a count range gone by then (refused); a request still counted among the eight at its copy-back's page lock and not after; the access bits; an overlapped control; device type 8337h; the kit's controls handed on; the status table; a control cancelled at 30 seconds and two completions that beat or outlast the cancel; eight requests at once and a ninth refused; the closes (CLEANUP cancelling a pending control and CLOSE after it, both with `RequestorMode` `UserMode`, a close and the close thread run while a control's page lock blocks (the control's own reference holding the file, CLEANUP then and CLOSE only after the control), `WK_GATE_CLOSE` then `DIOC_CLOSEHANDLE`, a close during an open, a close while the open's last count write blocks (`ERROR_INVALID_HANDLE`, CLEANUP and CLOSE sent, the slot freed), a close with no memory left); `DIOC_OPEN` of a bound pair; a deleted device's controls; the interfaces, nodes and removal answers; the 64 slots with one held by a driver's own reference until its CLOSE; 64 doubtful pairs.
- `vmm_pnplife_test`: "PASS: 319 Plug and Play lifecycle checks", with the gateway's cases added: the interfaces as programs get them (enabled only, with the disabled ones, too short a buffer), an interface resolved by its entry without case and a disabled one not, the nodes with their parents' ids, an unknown, empty and foreign device id refused with nothing removed, a veto through CONFIGMG's query (nothing removed), the removal of a controller and its child.
- Added with record 0029's amendment of section 3.7 (a process that ends while a control of it is pending): `vmm_gate_test` "vmm_gate_test: 192 checks, 0 failures" in its release and `WK_KIT_LOAD` builds, "vmm_gate_test: 615 checks, 0 failures" in its video build, the gateway before the amendment failing 7 of the new checks. The cases are those of the record's section 5: a process ending 2.1 seconds into a held control on the stand-in platform, its two handles cleaned up and the hold ended by the driver's CLEANUP within 250 ms and 50 ms of the stand-in's turns of the answer, no cancel, a CLOSE for each, the late `DIOC_CLOSEHANDLE`s closing nothing again, the other process's handle on the same link still bound and its own held control untouched; a driver keeping its hold at CLEANUP still cancelled at 30 seconds; and the process object's test `WkGateProcessObjectEnding` over a model page (an exit code set, `STILL_ACTIVE`, another type, the page absent, an address unaligned, outside the shared arena or with its exit code in the next page, the exit code in the page's last doubleword). Not host-tested: that the platform asks only on VMM 4.00 (`WkPlatProcessEnding`, `vxd_plat.c`), and the page-table read itself.
- The modules this branch changes keep their tests' counts: `vmm_obj_test` "PASS: 66 object checks", `vmm_hio_test` "PASS: 83 I/O manager checks", `vmm_file_test` "PASS: 209 file checks". Every other host test of `make check` printed its pass line.

## 3. Altered copies

Each copy changes one place of a source in a copy of `src`, builds the test named with the build host's compiler and runs it; a copy is caught when its test fails. All 24 were caught ([vmm-gateway/altered.txt](vmm-gateway/altered.txt)), and the eight added with section 3.7's amendment (the last eight rows) were caught too, each by at least one failed check line of the release build ([vmm-gateway/altered-process-end.txt](vmm-gateway/altered-process-end.txt)); two of the original 24 (the caller's input address given to the driver, and reads left unchecked) were caught by the test crashing on the address it was given, not by a check line.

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
| the handles of an ending process left open | `vmm_gate_test` |
| the process poll every 500 ms | `vmm_gate_test` |
| the exit code not compared with `STILL_ACTIVE` | `vmm_gate_test` |
| the object type not checked | `vmm_gate_test` |
| the page-bound check off | `vmm_gate_test` |
| the alignment check off | `vmm_gate_test` |
| the present-page check off | `vmm_gate_test` |
| the arena check off | `vmm_gate_test` |

The arena and page-entry checks themselves (`WkPlatCallerLock`, `vxd_plat.c`) call the VMM and are not host-tested; the copies above alter the gateway's use of them.

## 4. The images and the checks

- `build/WINWDM.386` and the five `W1xx.386` targets linked with the gateway; `scripts/check-imports.py` over the 20 images of `make imports`: "check-imports: 20 images, 0 failed", each VMM image 67 imports, `_CONFIGMG_Query_Remove_SubTree` (0033000Ch) added to their lists.
- `make kitload-check`: "kitload-check: no release VMM image holds WkVxdLoad; build/kitload/WINWDM.386 does" (the link maps read for the symbol `_WkVxdLoad`). So `WK_IOCTL_LOAD` is answered only by the test image, as the maintainers answered (record 0029, section 8).
- `build/WKGATE.SYS` built; its 26 imports from `ntoskrnl.exe` are each named in an export table of the VMM backend (`src/kernel/vxd_*.c`, `wdmrtl.c`, `wdmsvc.c`, `wdmnotify.c`) (a reading of names, not of a load).
- `build/GATETEST.EXE` built with the project's run time; `rt-check`: "ok build/GATETEST.map: 9 modules (7 from the run time), libraries kernel32.lib, wkrt32.lib".

## 5. Not read

No guest: the readings of the record's section 5 (1 to 5 on Windows 95 OSR2 and retail, 6 with `rdcuxhci.sys` on `qemu-xhci`) are the branch's guest jobs, not read as part of this record. They are owed for a later release (roadmap question 574). The second machine's wrapper for them and the test driver's root devnode entries are written with that round.

Reading 5's held child was read later, section 7.

## 6. Reading 6's removal on Windows 95 retail, and the node left after it on OSR2

Emulator readings (QEMU, `qemu-xhci` at 00:05.0 with a `usb-tablet`), each single, with the final round's rig for reading 6 (the rig's batch changed for these readings only, so that each `GATETEST.EXE` line went to COM1 as it was written and the commands came in the order below) and `rdcuxhci.sys` SHA-256 `8c677e80bd4722c39431d179e71689ac26870301a318ffebacb249a1e0c7ad14`.

- **What faulted.** The round's reading on Windows 95 retail (4.00.950) ended in "GATETEST.EXE has performed an illegal operation" and no line of its batch's output, which the batch copied to COM1 only at its end, so the fault was first put at the first control on `HCD0`. Read again with the round's `WINWDM.386` (SHA-256 `65a2b110254b85972b53f367c6bd5f5c4c3c4136ce445921adff81bb800e0911`) and each line sent at once: `HCD0` opened and an echo control refused (error 1), the root hub name control (220408h) answered 20 bytes (`RDCURH1`), the driver key name control (220424h) 22 bytes (`USB\0000`), `RDCURH1` opened and the node information control answered 76 bytes, the three nodes listed; then `remove` of the tablet faulted the program. Its details: "GATETEST caused an invalid page fault in module MSGSRV32.EXE at 0001:000000aa", `CS` 1FFFh and `SS` 013Fh, a 16-bit segment, with no "removal asked" line from `WINWDM.386`: the fault came inside `_CONFIGMG_Query_Remove_SubTree`, made in the program's thread. The controls of reading 6 were not at fault.
- **With the removal at appy time** (`WINWDM.386` of this branch's first commit, SHA-256 `7d4362c857ccc66831721b983ae3c4a4f9a3487723b25e7b9926879500ae565d`): on retail and on OSR2 every control answered as above and no program faulted, but `remove` did not end within a minute on either while the device installer's wizard for the tablet was open (retail's "New Hardware Found", OSR2's "Update Device Driver Wizard"), and the readings were stopped there. This build names the root hub `USB\RDCUXHCI_ROOT_HUB\BA93C6D8&0` (the instance id qualified with its parent, as `dev` now gives it) where the round's had `USB\RDCUXHCI_ROOT_HUB\0`, so the rig's registry file was given that key too.
- **With the wizard not opened** (the tablet's `HKLM\Enum` key given `ConfigFlags` 40h, `CONFIGFLAG_FAILEDINSTALL` of the Windows 95 DDK's `REGSTR.H`, by the rig's registry file; `WINWDM.386` of the branch's second commit, SHA-256 `e2569c9a76a2800ee5a19ff6f01b2465e6524b3a866e870804ec70f1b585786f`): on retail and on OSR2 alike, every control as above, then "remove: done, CONFIGRET 0", and the nodes after it the root hub and the controller only ("nodes: 2"), the batch at its end (`##GATEDONE##`). The debug console: the tablet's `REMOVE_DEVICE 00000000`, "removed with no handler of its own, 00000000", "removal asked through the gateway, CONFIGRET 0".
- **Again with the owed removal** (`WINWDM.386` of the branch's third commit, SHA-256 `bc19eb3223f4bacaa63cea73393a33e0c53202184ea6eb0affdc67243fd502f3`, and this branch's `GATETEST.EXE`, SHA-256 `79006274886c0ddf882caa3c0040b25bbbc7ffc59002df5e487bd47d745b3020`, the wizard not opened as above): on retail and on OSR2 alike the same answers, "remove: done, CONFIGRET 0", "nodes: 2" after it (each node with its capability word), `##GATEDONE##`.
- **The branch's last build** (`WINWDM.386` SHA-256 `d40067fae52a3408db1605d26972a639ff356e75bc5fb7972ebd4c79537ed7d3`, `GATETEST.EXE` `5592740aed5fddb743835963719d1aa601df9545e88df2d4e757c9ef616faee4`, the wizard not opened as above): on retail and on OSR2 alike the same answers, "remove: done, CONFIGRET 0", "nodes: 2", `##GATEDONE##`; the debug console: "owed removal served, 00000000", "removed with no handler of its own", "removal asked through the gateway, CONFIGRET 0".
- **Not read:** a removal waited for until its wizard is closed and then ended, and the final round's rig unchanged.

## 7. Reading 5's held child on Windows 95 retail and OSR2

Emulator readings (QEMU, TCG), each single per edition and build, with the release round's rig for reading 5 run in its held-child form: `WINWDM.386` resident, `WKGATE.SYS` on a root devnode, `GATETEST.EXE` built from `src/qa/gate_client.c` with its `childhold` mode (a child binds `WKGATE0`, echoes, holds the driver's hold control on a second thread and calls `ExitProcess` 2 seconds later). The rig's check passes only if the driver's trace runs "control held", "held control ended at cleanup", "cleanup", "close", then the parent's fresh create and echo, with "control held" once.

- **Before the amendment** (the round's `WINWDM.386`, OSR2, and again on both editions with diagnostic builds of the gateway that logged every VMM control message while the control blocked, the blocked thread's TCB flags and `_GetThreadTerminationStatus`, and the process object's first 60h bytes): the check failed. The trace ran "control held", "a control not completed in 30 s, cancelled", "held control cancelled", then "cleanup" and "close"; no control message came while the control blocked, the TCB flags and termination status did not change at `ExitProcess`, `tagProcess` equalled `VWIN32_GetCurrentProcessHandle` (816054C4h, 816090ECh and like values, in the shared arena), and in the object the doubleword at 0 stayed 5 while the one at 10h went from 103h to 0 about 2 seconds after the hold, on both editions. The diagnostic builds are not tracked.
- **With the amendment** (`WINWDM.386` SHA-256 `f0f55143a368baf4987ec5784d1d988b8575d9a070a8148483562560e7a84fa7`, `GATETEST.EXE` `ae2b2d68b7bf94f082f9938718c46ebf02401306ddec3c9d716258aa43fd1782`, `WKGATE.SYS` `422368f16263ed118fc092f9c89825123400b6d10512893863ac6082d6e4b1c2`): on Windows 95 retail (4.00.950) and on OSR2 alike every check of the reading passed. The debug console: "WKGATE: control held", "WINWDM gateway: the caller's process is ending, its handles closed", "WKGATE: held control ended at cleanup", "WKGATE: cleanup", "WKGATE: close", then the parent's "create" and "echo ... in=parent-after-hold", and no line of the 30-second cancel; COM1: "child: exiting with held worker", "child: ended", "echo: 45 bytes: WKGATE0 mode=user file= in=parent-after-hold". An earlier build of the same change (`WINWDM.386` `87885efd1399d165b5604e00ef150aa14f515acb7ca22b7631feada2f679a4af`, the object read on every VMM 4.x, with a scratch build of the client's mode) gave the same trace on both editions.
- **Not read:** Windows 98, 98 SE and Me, where the platform does not ask and the 30-second cancel stays; a driver that keeps its hold past CLEANUP in a guest; a program that exits with the code 103h.
