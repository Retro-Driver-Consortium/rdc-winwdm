# WDMHOST shutdown order

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0048. This first set of checks preceded the guest readings.

- Native Windows `hshutdown_test` passed 47 checks. The claim checks exercise the atomic predicate with repeated calls. The fake-dispatch checks run the production tree walk and assert the exact nodes sent shutdown power and their order. The storage predicate covers both ID lists, a mixed-case USB Class_08 interface ID with subclass and protocol, and the attached-type and driver-role flags. It rejects a lookalike class code, a PCI ID and CDC-ECM. A composite parent and controller stay live when the storage interface child is identified by class or by a supplied driver-role flag, while the CDC-ECM sibling receives power. A disk, its child and its ancestors through two nested hubs receive no send. The NIC sharing that path is sent power, as are a separate NIC and its storage-free controller, child first. When a leaf fails to answer, its ancestors receive no send and its sibling still does. The source entry test passed and checks the one-shot claim before queueing and the early worker's call through the shared walk. These checks do not run NT worker threads or measure an NT IRP timeout.
- Thirteen other native C suites passed. The counts were `htree_test` 382, `haffinity_test` 60, `hmath_test` 206, `hlog_test` 36, `hpure_test` 984, `hwdm_test` 82, `devqueue_test` 422, `wdm_shutdown_test` 2,607, `wdmrtl_test` 442, `usbd_legacy_test` 15, `vercap_test` 41,061 and `hrundown_test` 415. `wdmext_test` reports a pass without a count. `hrundown_test` ran with the Makefile's compiler flags and a 150-second limit. The text and lists checks passed.
- The x86 `WDMHOST.SYS` build succeeded with MSVC 6.0. Its 105 imports match `scripts/imports/wdmhost.sys.allow`. The import reader's 88 self-test cases passed.
- The six kernel PE export directories below export `IoRegisterShutdownNotification` and `IoUnregisterShutdownNotification` and omit `IoRegisterLastChanceShutdownNotification`. The Windows 2000 RTM catalog carries the last-chance name.

| NT image | SHA-256 prefix | Ordinary registration VA | I/O shutdown routine VA |
| --- | --- | --- | --- |
| 3.1 | `3a73765d37b3` | `80186f00` | `801448f6` |
| 3.5 | `53fbab64fc65` | `80162048` | `8013eab2` |
| 3.51 | `16a0f9e28f3e` | `8015272a` | `80146af6` |
| 4.0 | `50732823246e` | `80160de8` | `8014e682` |
| 4.0 SP6a UP | `a019784c86f2` | `801654e4` | |
| 4.0 SP6a MP | `5013668d9d88` | `8016929c` | |

For the first four images, follow the list insertion from the ordinary registration export and the deletion from the phase-0 branch of the I/O shutdown routine. Both operate on the head. The phase-0 loop sends major function `0x10` and waits for status `0x103` (pending). Its system caller invokes phase 0 before phase 1, which sends major function `0x10` to the separate file-system list.

The two-start NT 4.0 UHCI write and reread and native disk shutdown traces on NT 3.1 through 4.0 are owed. Read continued storage service through phase 1 and the miniport shutdown handler on a NIC sharing the controller in task 6.10-R. A real-machine warm restart with firmware hand-back omitted is owed to check residual DMA and interrupts through HAL reset and BIOS POST.

## NT 4.0 xHCI package and topology

The single emulator reading `rel1w-18.4-nt40-xhci-ps2` passed the guest
byte comparisons for the sticks behind the high-speed and SuperSpeed hubs
and on the root port. All three offline `RAND1.BIN` comparisons failed.
The guest log identifies the installed `WDMHOST.SYS` by SHA-256
`198d10ee22caceed2adad8db553c3821abc9ed8b317053e72b9aaacd98e87ba8`.
The staged package has that same digest. Its PE image contains the
`stack(s) told` diagnostic from the all-stack walk
(`ccba1c61:src/host/hmain.c:116,535` and `src/host/hbus.c:1295`) and lacks the
`stack(s) given shutdown power` diagnostic from the selective walk.
In the earlier `rel1w-18.4-nt40-xhci` reading, the debug trace halted xHCI
at lines 1283-1284 and the first failed SCSI WRITE(10) followed at line
1293. Failed writes included sectors 64, 316 and 568, matching the two
FATs and root directory in a separately checked image from the same rig.
The all-stack notification could cut off the file system's final writes.

The ordinary notification is phase 0. The kernel dispatches the file
systems' shutdown IRPs in phase 1. The disk path must serve the file
system's final writes and its downstream shutdown IRP. Microsoft's
[IRP_MJ_SHUTDOWN reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/irp-mj-shutdown)
describes the downstream request. The NT 3.1, 3.5, 3.51 and 4.0 SP1
exports were reread with `exports` from `src/qa/check_nt_imports.py`.
All four have the ordinary register and unregister exports and omit the
last-chance export. On the listed NT 4.0 sample, disassembly at
`80160de8` and `8014e682` confirms the shared phase-0 list head
`8014a848` and the separate phase-1 file-system list `8014a978`.
The caller passes 0 at `80153358` and 1 at `8015336c`. The observed
newest-first order applies to the phase-0 list only.

In NT 4.0 x86, `FASTFAT.SYS` (SHA-256
`c50212eb2dfd2ce30282cc79707a365acfb89a8fe5dde0e7661cfdcfbb5c94ce`)
flushes cached volume data before it builds and sends the volume target's
shutdown IRP. Follow the call at `2e005` through `1ff5b` and `1fde6`
to `CcFlushCache` at `20273`. It builds `IRP_MJ_SHUTDOWN` at
`2e04d`, sends it at `2e062` and waits at `2e073` on the success path.
`NTFS.SYS` (SHA-256
`886fe2f83bd3a0b83ac6b572ac6813ad1eabc614fcc92e59fae325c7115ae84c`)
likewise builds and sends a downstream shutdown IRP at `202fa` and
`2031e`.
`DISK.SYS` (SHA-256
`98cbf241592485fc84a765d719d38789c5c6a2db38bc4c27e9465c5f255e88e4`)
conditionally sends SYNCHRONIZE CACHE at `1039f`, then selects
`SRB_FUNCTION_SHUTDOWN` or `SRB_FUNCTION_FLUSH` at `103ec` and
sends the SRB to its port at `10426`. Addresses are preferred virtual
addresses from `objdump -d`. The SCSI and SRB constants are in the
Windows 2000 DDK's `inc/ddk/scsi.h` and `inc/ddk/srb.h`.

The selective power walk entered the branch in `ede36ca0`, including
storage roles in `d270c386`. The production classifier covers a hosted
driver that creates a SCSI controller device named `\Device\ScsiPort*`,
including one shared by VID/PID-bound disk nodes. The xHCI topology case
adds four checks to `hshutdown_test`: all three such disks, both external
hubs, the root hub and controller stay live, with zero sends. The
existing storage-free tree and shared NIC cases still check that
eligible devices receive power in child-first order.

The full MSVC build completed all 13 default groups. `make check`
ran 106 host test binaries and 29 script self-tests, including 51
shutdown checks and the source entry check. `make imports` passed all
53 images. The check target read 35 probe and NE/LE images; it skipped
the optional Info probe and two WKWLTEST builds. All 116 WDMHOST imports
resolved against each of the four sampled NT kernel and HAL pairs.

Repeat the three-topology emulator reading with a rebuilt WDMHOST and
the storage function's separate shutdown and flush change. Record the
hashes of both installed images, the last successful native writes and
flush completion, and each offline byte comparison. Warm restart with
storage remains a separate reading for firmware ownership, interrupts
and residual DMA through HAL reset. The early pass still hands back
controllers on storage-free trees.
