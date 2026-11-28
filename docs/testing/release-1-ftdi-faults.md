# Release 1 FTDI startup faults

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These are offline readings of QEMU artifacts for tasks 3.3-R and 4.3-R.
The vendor test inputs are FTDIBUS.INF, ftserial.sys (SHA-256
`34fb8339a3a460c8ed80903de77c3b4c894a46e4fe293bc3269325c6c5c32451`)
and the upper filter ftsenum.sys. The INF binds the pair to USB VID 0403,
PID 6001. No guest was started for the offline readings below; the
later passages that cite the legs `rel1r-3.3r-{osr2,rtm}-uhci-ftdi-r8` (guest
runs of the diagnostic image built from commit a0e99f4 of the branch
`wt/rel1r-ftdi`, WINWDM.386 SHA-256
`66d7cbfac8b5538450739a575959da9ed134a159157adb7266c151060d39411b`) rest on
those runs.

## Windows 95 retail and OSR2

The two `rel1r-3.3r-*-uhci-ftdi-r4` logs show successful DriverEntry
and AddDevice and 86 resolved imports. The USB controller driver
registers interface class `{A5DCBF10-6530-11D2-901F-00C04FB951ED}`.
Dumping ftserial's PE imports confirms it imports neither interface
registration nor either of the suspected interface services.
The QEMU trace ends on a GET_DESCRIPTOR for the device descriptor.

Both data floppies contain the same WINWDM.386 (SHA-256
`b3939e25cdc6a11b9887523deb217fa57b245ab1a5951e8155baf7abbef520a3`).
Disassemble its LE code object from `WkCodeStart` at offset zero. In
each fault the return address in the fifth word of the recorded stack, at
byte offset 0x10 from ESP, is `WkCodeStart + 0x6b43`.
It follows the call at 0x6b3e from `signalObject` to `trySatisfy` in
`src/kernel/vxd_sched.c`. The argument on that stack is 0x04f00016
(retail) or 0x08cc0016 (OSR2), a word of the real-mode vector table: the
wait list of the signalled object had both links NULL, so the wake read
address 0 as a wait block (the r8 legs, with a diagnostic image, logged the
object: header 0 1 0 0, entry words equal to that table). The object is an
event in zeroed memory that ftserial.sys did not initialise (inferred); which one is not
identified. Design record 0052 makes WINWDM tolerate it; that change is
host-tested only, and no guest has read it (3.3-R stays open). The logs
cited are under `runs/box/` of the readings machine and are not in this
repository.

For the next reading WINWDM logs up to sixteen words from the fault
stack, within the current page and the stack top when known. Use
the new link map and the logged code base to identify the callers.
The VMM fault service supplies no EIP (design record 0007, section 2).
The test in vmm_seh_test covers the page and stack bounds.

## Windows NT 3.1 to 4.0

The `rel1r-4.3r-*-uhci-ftdi-r4` queue records report failures on all
four systems. The NT 3.50 and 4.0 artifacts show trap 0xD (STOP 0x7F)
after mapping ftserial.sys. The NT 3.1 and 3.51 raw guest artifacts
were unavailable.

Run `dumpbin /headers /imports /disasm ftserial.sys`. The entry RVA
is 0x95d0. The call at RVA 0x9663 enters FTMAPS_Init, which calls
FTMAPS_Init_VxD. Its first VMM call is at RVA 0x378, with the bytes
`cd 20 f7 00 01 00`. It calls VMM_Add_DDB (Windows 95 DDK,
INC32/VMM.INC) directly, outside the PE import table. NT 3.50's STOP
stack contains 0xfccf9378, exactly that RVA above the map base
0xfccf9000. There are also direct calls to the vendor's VxD later in
DriverEntry. NT has no Win9x VMM service dispatcher for these calls.
This FTDI image is Win9x-specific even though its PE imports fit WDM
1.0. Its NT failure needs an NT-compatible test driver for task 4.3-R.
