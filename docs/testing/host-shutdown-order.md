# WDMHOST shutdown order

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0048. The change was not read in a guest.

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
