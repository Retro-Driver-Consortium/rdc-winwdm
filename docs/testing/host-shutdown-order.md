# WDMHOST shutdown order

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0048. The change was not read in a guest.

- Native Windows `hshutdown_test` passed six checks. The one-shot claim holds while the first worker is outstanding, after the caller gives up waiting, and after the worker finishes. The source entry test passed and checks that the ordinary shutdown dispatch claims the work before scheduling it.
- Twelve other native C suites passed. The counts were `htree_test` 382, `haffinity_test` 60, `hmath_test` 206, `hlog_test` 36, `hpure_test` 984, `hwdm_test` 82, `devqueue_test` 422, `wdm_shutdown_test` 2,607, `wdmrtl_test` 442, `usbd_legacy_test` 15 and `vercap_test` 41,061. `wdmext_test` reports a pass without a count. `hrundown_test` built but timed out. The other attempted VMM suites and `wdmsvc_test` require Unix headers unavailable in the native build. The text and lists checks passed.
- The x86 `WDMHOST.SYS` build succeeded. Its 105 imports match `scripts/imports/wdmhost.sys.allow`. The import reader's 88 self-test cases passed.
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

The two-start NT 4.0 UHCI write and reread, the native disk shutdown trace, and restart with firmware hand-back omitted on NT 3.1 through 4.0 are still owed. The guest trace also needs to show that early thread notification leaves the USB transport able to serve storage.
