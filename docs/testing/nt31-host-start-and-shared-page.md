# NT 3.1 host start and the NT 3.x shared page

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## NT 3.1 host start

The QEMU legs `rel1r-1.6r-nt31-ndis`, `rel1r-1.6r-nt31-override` and
`rel1r-4.6r-nt31-shared` recorded STOP 0x0D in the NT 3.1 build 528
kernel. The NDIS registration, override bypass and raw shared-page read,
respectively, appeared in debugcon before the stop.

The three STOP stacks show the same WDMHOST load base (0xfbd00000), wait
object (0xfbd400b0) and return addresses (0xfbd18a94 and 0xfbd01998).
Disassemble the captured driver's floppy copy with
`objdump -d -Mintel --start-address=0x28a79 --stop-address=0x28aa3 WDMHOST.SYS`
and `objdump -p WDMHOST.SYS`. In the NDIS capture (SHA-256
`020a5e8047a5b5f9d636f33c7e9ac64536dcf669cd256cf88fad2d05e19a5e95`),
the stack's RVA 0x18a94 is the return from `KeWaitForSingleObject` in
`WhUsbBridgeStart`.
It passes the static `usbRegistrationLock` at RVA 0x400b0. The startup
return address is immediately after the call to `WhUsbBridgeStart`.

The matching NT kernel image (SHA-256
`fa93543f775ef08be70e8d07b5b4ee6317d66a46074e7984e1c6324796833ef0`)
shows the fault branch with
`objdump -d -Mintel --start-address=0x80112d1c --stop-address=0x80112d46 ntoskrnl.exe`.
For a mutex whose owner differs from the current thread, the requested
level must exceed the thread's current level. The first two STOP
parameters give the current and requested levels, both zero. The kernel
sets the thread's level to zero when its mutex list is empty, so this
failure can occur on the first mutex wait. The stack identifies no
earlier mutex acquisition and does not reach the per-device USB control
path.

The registration guard now uses a signalled synchronization event, with
a nonalertable kernel-mode wait and one signal at each release. The
Windows 2000 DDK's `ntddk.h` supplies these dispatcher declarations. The
guard covers registration, match refresh and teardown at passive level.
The per-PDO control guard uses the same kind of event to serialize
control URBs and retirement, including the release of the selected
configuration. The USB bridge host test models the NT 3.1 initial level
throughout. It calls the production bridge start routine with a stub
provider lookup and exercises an absent provider, registration and
match refresh, whole-device and function control URBs, PDO retirement,
and partial and full teardown. Guest readings of these paths are owed.

The hosted AVStream path (design record 0050) still uses level-zero
mutexes for Control, Processing, BagLock and Transition in
`ks_avstream_objects.c`. NT 3.1 can stop with the same code on the first
acquisition. AVStream takes nested locks, including device then filter
control, and exposes lock acquisition to minidrivers. Its lock ordering
and recursion need separate verification before changing those guards.
The USB bridge tests provide no AVStream guest coverage.

## Shared-page reading

Roadmap question 20 and design record 0003, section 3.7, call for
reading the kernel's own page. Task 4.6-R lists
`ww-next8-ntall-shareduser` for this check. WDMHOST supplies a
`PsGetVersion` fallback for hosted imports. Hosted code reads the kernel's
native shared page directly. The original WKSHARE disassembly reads 0xffdf026c and
0xffdf0270, the Windows 2000 DDK x86 offsets. The NT 3.1 and 3.50
captures read zero at both offsets. The NT 4.0 capture reads 4.0.

WKSHARE now logs the raw pair beside the result of `PsGetVersion`.
The host test runs the actual probe entry with simulated NT 3.1, 3.50,
3.51 and 4.0 values, including a mismatch to check that the reported
version cannot mask the raw reading. The corrected QEMU runs
`rel1r-4.6r-nt31-shared-r3` and `rel1r-4.6r-nt35-shared-r3` each
read 0.0 from the raw fields. `PsGetVersion` returned 3.10 and 3.50,
respectively. The [release 1 guest readings](release-1-guest-readings.md#46-r---nt-hosted-hid-and-host-load)
record these results.
