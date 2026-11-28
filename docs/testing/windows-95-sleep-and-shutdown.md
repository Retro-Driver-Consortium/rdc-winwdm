# APM standby and suspend, and the shutdown that ends, on Windows 95: host tests, altered copies and builds

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0038: `CONFIG_APM` translated into system power IRPs, the shutdown pass in a thread of its own with each IRP dispatched from a thread of its own and bounded, the containment of a controller whose own stack did not complete its shutdown, and the interrupt gate at the exit. Host tests, altered copies and the MSVC 6.0 build of the images. No guest was run; every guest reading is owed (task 3.5-R).

## 1. Host tests

The three suites the change touches, built with `gcc` under WSL 2 by the Makefile's rules (`make build/<suite>` in `src`), against the same suites built from `b7c7f98` (`dev`, the branch's base):

| Suite | Before | After | What the new checks hold |
|---|---|---|---|
| `vmm_hio_test` | 96 checks | 119 checks, 0 failures | `WkIoSendAndWaitTimed`: answered in time, the IRP the caller's, nothing left allocated; a stack that completes with `STATUS_IO_TIMEOUT` itself read as answered (`givenUp` FALSE); refused at `DISPATCH_LEVEL` with nothing sent; not answered, `STATUS_IO_TIMEOUT` after 10 000 to 10 100 ms of the test clock, `givenUp` TRUE, the IRP and the record the stack's, and at the late completion both freed and `lateDone` called with the status; a dispatch routine that waits before it returns passed over at the bound while the waiter goes on, and its thread let go with the IRP when the dispatch completes; one given up on and completed while its dispatch still waits, told at once and its IRP freed then, its thread let go later; no thread for the dispatch, `STATUS_INSUFFICIENT_RESOURCES` with nothing sent; `IRP_MJ_SHUTDOWN` counted by `WkIoShutdownCount`, a device left out by the caller's rule taken off and sent nothing, one that holds its IRP passed over after its bound and its late completion freeing it |
| `vmm_irq_test` | 74 checks | 77 checks, 0 failures | after `WkIrqStop` an interrupt on a connected line is not claimed and the hosted routine is not called |
| `vmm_pnplife_test` | 379 checks | 466 checks, 0 failures | `CONFIG_APM` (section 3.1): left `WK_CR_DEFAULT` at VMM 4.10; a standby agreed with `CONFIG_APM_UI_ALLOWED` set, queried children first at S1, the next devnode's test answered from the phase, slept children first with `PowerActionSleep`, resumed parents first; a suspend at S3, its test failed and the working state sent; a refusal by the child, the parent not queried; a refusal by the parent, the child sent the working state; a later test queried again; a test of the other kind while queried; `RESUME_CRITICAL` with nothing asleep and a subfunction above 8 sending nothing; a resume whose first working state's IRP cannot be made (the third allocation refused), that working state owed and sent with no further APM call; a query not answered in 10 s vetoing and its late agreement, come back with no memory, followed by the working state once there is memory, after more than 600 refused tries at 25 ms a pass; a late query owed while a second is held, each reconciled; two stacks of 6 s each, past `runSync`'s 10 s, waited for and agreed. The shutdown, each case in a child process of its own (`fork`): roots whose own stacks hold, fail, answer at 12 s, send their PDO D3 and hold, a child that holds under a root that answers, and one that answers: each told once, the two that held or failed contained (bit 2 written clear, bit 10 set, read back), the others not; no request served after the beginning; a request in service that does not end with one served inline within it on a second root: both roots left out and contained, the rest told; a notification callback that waits: every root left out and contained; the shutdown begun from inside a pass while an APM query waits on its first stack: that stack sent no shutdown, its root answering its own and not contained, the older root told and not queried; the shutdown begun while the first stack of a query is still answering: the query stops at its checkpoint and queries no further stack; a start in service at the shutdown that finishes within the wait and then fails its shutdown: contained; a registered `IRP_MJ_SHUTDOWN` given up on at 10 s and answered at 25 s: waited for. In the suite's own process: `CONFIG_SHUTDOWN` then `System_Exit` telling once, a start queued before it cancelled, nothing contained when every stack answered, a removal refused after the beginning |

## 2. Altered copies

Each copy changes one place of a copy of the branch's `src` (the production code of `a162314`, the host tests of `1102ad4`), rebuilds the suite named under WSL 2 and runs it, killed if it runs past 120 s; a copy that does not build counts as not caught. 22 were run; 20 made their suite fail (or hang), by 1 to 9 of its checks:

| Copy | Suite | Outcome |
|---|---|---|
| the late completion not freeing the IRP | `vmm_hio_test` | 6 checks fail |
| the IRP dispatched by the waiter, not a thread of its own | `vmm_hio_test` | hangs (killed at 120 s) |
| a late completion told only when the dispatching thread returns | `vmm_hio_test` | 1 check fails |
| the hosted interrupt gate removed | `vmm_irq_test` | 1 check fails |
| the working state sent children first | `vmm_pnplife_test` | 1 |
| a refusal not cancelled | `vmm_pnplife_test` | 1 |
| the bus master bit left on | `vmm_pnplife_test` | 4 |
| a failed shutdown counted as answered | `vmm_pnplife_test` | 2 |
| the served root not marked busy | `vmm_pnplife_test` | 9 |
| the APM checkpoint removed | `vmm_pnplife_test` | 1 |
| the VMM version check removed | `vmm_pnplife_test` | 1 |
| a late successful shutdown not recorded | `vmm_pnplife_test` | 1 |
| the device power receipt not recorded | `vmm_pnplife_test` | 1 |
| a notification callback not leaving every root out | `vmm_pnplife_test` | 1 |
| an APM request not committed | `vmm_pnplife_test` | 2 |
| a queued request served after the shutdown began | `vmm_pnplife_test` | 1 |
| only started nodes held to the containment | `vmm_pnplife_test` | 1 |
| a registered shutdown given up on not waited for | `vmm_pnplife_test` | 1 |
| a reconciliation with no memory dropped | `vmm_pnplife_test` | 2 |
| a working state with no memory at a resume dropped | `vmm_pnplife_test` | 1 |

Not caught, both guards that a second rule makes redundant on every path the suites drive: `runSync` refusing after the shutdown began (a request it would queue is cancelled by the PnP thread, with the same answer; the guard is for a callback served inline on the PnP thread, which no case drives after the beginning); and `reconcile` keeping what a node owes while another of its power IRPs is out (no path reaches `reconcile` with an IRP out: every APM request reconciles before it sends). A copy that removes the wake of the PnP thread at a late completion was not run: its anchor is no longer one place in the file; the late-agreement case of section 1 covers that wake.

## 3. Builds

`src/installer/build_msvc.py vmm host w32`, locally in a slot of the machine's heavy-run lock, MSVC 6.0 with the Windows 2000 and NT 4.0 DDKs, NASM, JWlink and Open Watcom 2, at the production code of `a162314` (the commits after it change host tests and documents only): exit 0, no warning in its output. `WINWDM.386` SHA-256 `cfc3da5a5621a6c2b59db9ff77903046818c304b41c0b3bf8c854189a9d36c3c`; `WDMHOST.SYS` `e27f3b9ffb28d10a9fac28ef7764016761d8c23c9a9bdae20a319eb3cce85e86`, unchanged from `docs/testing/device-list-fields.md`'s, since the NT host is not changed. `make check` in `src` under WSL 2 at `a162314` with those images built (`vmm_pnplife_test` then 465 checks; the one check added after, at `1102ad4`, run with the suite alone, section 1): exit 0, 30 lines of its output saying PASS or OK and none FAIL, its `check-imports` "9 images, 0 failed", `WINWDM.386` 71 imports against its list (no import list changed: the new code calls no VxD service).

## 4. Not read

No guest. Owed, in release 1's final round (task 3.5-R): on Windows 95 OSR2 on QEMU with its APM BIOS, an APM standby and its resume with `rdcuxhci.sys` and a device, the host's log showing CONFIGMG's calls, their context, their order and the stacks told; a shutdown and a "Restart in MS-DOS mode" with the log showing every stack told, the pass ended and the clock advancing. Also owed in release 1 are CONFIGMG's calls at a refused sleep and at a suspend, a critical suspend, a stack that does not answer its shutdown, and Windows 95 retail ([Release 1 readings owed](release-1-readings.md)). Not reached by a host test: the order of `WkStage2Exit` (`src/kernel/vxd_plat.c`, which no host suite builds), the pass in a caller when the shutdown thread could not be made (that thread is made at the start), and the resume's reading of the command register and first BAR against the start's, which logs only.
