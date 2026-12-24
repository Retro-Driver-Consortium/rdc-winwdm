# APM standby and suspend, and the shutdown that ends, on Windows 95: host tests, altered copies and builds

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0038: `CONFIG_APM` translated into system power IRPs, the shutdown pass in a thread of its own with each IRP dispatched from a thread of its own and bounded, the containment of a controller whose own stack did not complete its shutdown, and the interrupt gate at the exit. The initial work covered host tests, altered copies and the MSVC 6.0 build. Section 6 compares two later Windows 95 OSR2 QEMU readings.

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

## 5. Timer delivery during the shutdown wait

The lifecycle suite uses a fake clock that advances on reads and a
separate counter for delivered callbacks. The shutdown reaches its
per-send and whole bounds with no callbacks and when callbacks stop.
The suite also checks the first halt after two deliveries, another halt
after a fresh delivery, a wake callback followed by no further callbacks,
and a second wait that starts after the callbacks have stopped. The
masked-interrupt case supplies synthetic tick evidence to isolate the
saved-IF check. The DPC case queues work between an empty pass and its
idle check.

`make -j8 check` under WSL exited 0. The import check in that run
skipped images outside the Makefile's build directory. The rebuilt
images were checked separately below.

WSL GCC built the lifecycle suite with the Makefile's
`-std=c11 -Wall -Wextra -Werror -O2` flags. The separate
`WK_CM_TRACE` build printed `PASS: 1630 Plug and Play lifecycle checks`
and exited 0. Each altered scheduler copy compiled with the same flags
and ran against the unchanged tests.

| Alteration | Exit | First failing assertion |
|---|---:|---|
| Halt before the initial tick evidence | 1 | `haltTooSoon == 0` |
| Halt again with no new tick | 1 | `haltWithoutNewTick == 0` |
| Count callbacks from a previous wait | 1 | `halts == 1` after the second wait |
| Count a wake callback as evidence for the next halt | 1 | `haltWithoutNewTick == 0` |
| Disable halting | 1 | `halts == expectedHalts` |
| Ignore saved IF | 1 | `haltWithIfClear == 0 && haltWithWork == 0` |
| Treat a productive pass as empty | 1 | `haltWithIfClear == 0 && haltWithWork == 0` |
| Omit the DPC queue recheck | 1 | `haltWithIfClear == 0 && haltWithWork == 0` |

The MSVC 6.0 `vmm` build exited 0. The import check reported 81
imports per image and `check-imports: 7 images, 0 failed`.

| Image | SHA-256 |
|---|---|
| `WINWDM.386` | `33318157466e05fd333a3ecb541ef25fbeee03feb5dbf4832468b12bb84c257c` |
| `W100.386` | `fa4a73ce66b2fe918de79dfbc164ad6c8abdf47fc4ccc034479bee63df3a15ad` |
| `W105.386` | `a0156af8c379ae174e802b2684e3e138f3f210fcad3a3f179f5b9e775ad7bdfe` |
| `W110.386` | `8fb2a2eb52d2cd1cac51377a04a24328b110224ed84e87cfe6ef58b26e33de55` |
| `W120.386` | `7281227717e819c4e12c7fe806e7fd4400ca940e080440a0bc383073501f4525` |
| `W130.386` | `45aed6047f5e9fb307974d9d1d1615e7aa89db97dd559df1c1a0adf66681d785` |
| `cmtrace/WINWDM.386` | `d110d3777079160563d34f38d2175acff2a44fe827504412cfaf58ca25d217cb` |

The next sections record the QEMU readings and subsequent evidence rules.

## 6. Fresh VMM clock evidence during CONFIG_SHUTDOWN

The fetched OSR2 QEMU run of `666cbad6` (cmtrace SHA-256
`ba14bba7a8d53f1f6c1c1d96e7dfca81daac66316995cff4dc4c52437d203348`)
logged 4,008 passes. Its last sampled idle count was 3,841. The clock
passed its 55 s bound and the run finished 85 wall seconds after the
shutdown keys were sent, from the queue log timestamps.

The OSR2 QEMU job `wwusb5-osr2-cm-noanswer2-h2` of `09b03600`
(cmtrace SHA-256
`d110d3777079160563d34f38d2175acff2a44fe827504412cfaf58ca25d217cb`)
logged exactly 12,445,029 entered and returned passes with IF set and
zero halts. The clock advanced from 9,711 to 74,711 ms. The run boot
took 629 wall seconds, with 414 s between the shutdown keys and the
end in the queue log timestamps.
Both readings ended at their whole bounds.

The VMM invokes `tick_thunk` for the 10 ms `Set_Global_Time_Out`.
`WkPlatOnTick` re-arms the timeout and increments `tickDelivered`.
Stage 2 arms it at initialization and cancels it after the shutdown
wait. The old trace could not show the handle or the counter during
the wait. Its clock progress and complete passes are consistent with
the global timeout callback being deferred while CONFIGMG waits.
The passes update `KeTickCount` from VMM time and expire WINWDM timers.
`tickDelivered` changes only in the VMM timeout callback.

The ordinary and `WK_CM_TRACE` lifecycle binaries built using the
Makefile's WSL GCC flags and each printed
`PASS: 1629 Plug and Play lifecycle checks`, exit 0. The trace test
observed both idle fallbacks and halts with the fake timeout armed and
zero callbacks. The scripted tests advanced clock time by 9 ms then
1 ms, stopped it across passes and across a new wait, supplied 30 ms
of wake time, queued a DPC after an empty pass and refused a platform
halt. The held shutdown still reached the per-send and whole bounds.

| Scheduler alteration | Build rc | Run rc |
|---|---:|---:|
| Allow a halt after 1 ms | 0 | 1 |
| Count clock time before wait entry | 0 | 1 |
| Reuse the time spent halted | 0 | 1 |
| Reuse evidence after a platform refusal | 0 | 1 |
| Disable halting | 0 | 1 |
| Ignore saved IF | 0 | 1 |
| Allow idling after a productive pass | 0 | 1 |
| Omit the DPC queue recheck | 0 | 1 |

WSL `make -j8 check` exited 0. The MSVC 6.0 `vmm` build exited 0.
The separate check of the rebuilt images reported
`check-imports: 7 images, 0 failed`.

| Image | SHA-256 |
|---|---|
| `WINWDM.386` | `151d07ff01a38f88eee31638f0a3b846596ff289325200ede2f485984c74e690` |
| `W100.386` | `65d958f77f8a946c3a2ab20a2172192acc43f0e940cb877ddb04790e347105de` |
| `W105.386` | `3bf4255c3e1e45196e321aa9576b9a5cc5f5f2ad4e42c32ba8c2fbe97b60c9cf` |
| `W110.386` | `4f06ea6ecd5b2e9a66b31bb758546fd4390d0277651fabca9c370c65e9797c0a` |
| `W120.386` | `8a94f811b88f1843a1cd4a9d17440c24f0ba5b200d0761267dad30f39f5be717` |
| `W130.386` | `1690826ef170c9bd712c632552ecb324792c44953c3b285f9cb8738fc8f7abfc` |
| `cmtrace/WINWDM.386` | `b23a3e02c488d0b9446a5a2c7f7cfd7bd647a858d106d10c580986f59f07cc8f` |

The [development readings](wwusb5-usb-readings.md#development-readings-for-the-halting-wait)
record the OSR2 QEMU result for this intermediate build.

## 7. Clock advance across a halt during CONFIG_SHUTDOWN

Under question 670 (maintainers: "Pause between checks"), the wait
requires 10 ms of fresh VMM clock progress before the first halt. A
wake that advances the clock by at least 1 ms qualifies a chained
halt after the next empty pass, subject to the same checks. A platform
refusal or a wake with no clock advance restarts the 10 ms spin period.
The platform checks that IRQ0 is unmasked and out of service on the master
PIC and that PIT channel 0 is loaded in periodic mode. These checks cannot
prove interrupt delivery. A halt can still block if delivery stops after
a proven wake.

The six [h4 QEMU jobs](wwusb5-usb-readings.md#qemu-readings-before-the-pic-in-service-check)
read the clock-advance rules on OSR2 and retail before the PIC in-service
check was added. All six exited 0. In the single held-stack OSR2 job
`wwusb5-osr2-cm-noanswer-h4`, the trace counted 4,005 halts, including
4,004 chained halts, and 1,610 spin fallbacks at the 64,727 ms whole-bound
marker. The interrupt gate closed and containment read PCI command 0503
back from the skipped root. The physical wake path on real hardware
remains unread.

WSL GCC built the ordinary and `WK_CM_TRACE` lifecycle tests using
the Makefile's host flags. Both printed
`PASS: 1629 Plug and Play lifecycle checks` and exited 0. The
scripted test checked the pass numbers of halt attempts, including
an advance of exactly 1 ms, a no-advance wake, fresh evidence in a
new wait, a DPC queued after an empty pass and a platform refusal.
The trace build also checked the new counters during a held
shutdown while the fake VMM timeout was armed with zero callbacks.

| Scheduler alteration | Build rc | Run rc | First failing assertion |
|---|---:|---:|---|
| Keep wake evidence after a platform refusal | 0 | 1 | `haltAttempts == 3 && halts == 2` |
| Accept a no-advance wake as evidence | 0 | 1 | `halts == 3 && haltAttempts == 3 && haltPasses[2] == 7` |
| Permit the first halt after 9 ms | 0 | 1 | `haltAttempts > 0 && haltPasses[0] == 4` |
| Discard all wake evidence | 0 | 1 | `haltAttempts > 1 && haltPasses[1] == 5` |

For `2b1f9cae`, WSL `make -j8 check` exited 0. The MSVC 6.0
`build.ps1` rebuild into `out-hlt4` printed
`build_msvc: vmm done` and exited 0. The import check counted 81
imports on each image and printed `check-imports: 7 images, 0 failed`.

| Image | SHA-256 |
|---|---|
| `WINWDM.386` | `a414b02d744b212fd1ef9f81ea837325a0cc63d783c4f4f420d7202865f19030` |
| `W100.386` | `aa8f88ea87fe98bb49a018e68fbc5f257722cc05a9abdb075dc603abe3bb0788` |
| `W105.386` | `ccf468a1f2814e6f800055308c3af508350c5efa111c8d4b942bd87d6121b53b` |
| `W110.386` | `e64fb72c543ca97ce8d8f6b6eb24044d38774b09b5e22a6130debcfeb1145e28` |
| `W120.386` | `ebe4b0f6cb5f285a2d3dfa34ba03b01525ae149bc7ad851e2e465109e2de8215` |
| `W130.386` | `96aa6698ed40736556a6feda3ed2e0dab01ed2b864bf42c2a50b334a3a5ff3ea` |
| `cmtrace/WINWDM.386` | `ed939b8a3b4a4dc4faf2ce720827fbd76c8e8b3163fd651153ca83f21e5645d0` |

### PIC in-service guard (960d68ab)

Commit `960d68ab` fixed the in-service defect by refusing a halt
when IRQ0 is in service. It made tick delivery bookkeeping trace-only
and corrected the labels for the earlier builds and readings.

WSL GCC built the platform halt body over fake master PIC, PIT and halt
primitives. The ordinary test printed `PASS: 26 platform halt checks`
and exited 0. With IRQ0 unmasked and in service, the platform refused
the halt. Clearing that in-service bit allowed the next eligible halt.
With IRQ0 masked, the halt was refused. An altered copy which read the
ISR but ignored its value compiled with exit 0 and ran with exit 1.
Its first failing assertion was
`!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced)` in the in-service case.
The host fake supplies the probe results. Only the guest readings
exercise the platform probes against the emulated PIC and PIT.

The platform halt test also checks that OCW3 0x0A restores read-IRR
mode after every ISR read, including when IRQ0 in service prevents a halt.

WSL `make -j8 check` exited 0. The MSVC 6.0 `build.ps1` rebuild into
`out-hlt5` printed
`build_msvc: vmm done` and exited 0. The import check counted 81 imports
on each image and printed `check-imports: 7 images, 0 failed`. The
[build hashes](wwusb5-usb-readings.md#vmm-release-and-trace-image-hashes)
identify the six release images and the trace build.

The [final build's QEMU readings](wwusb5-usb-readings.md#qemu-readings-from-the-final-build-960d68ab)
record the whole bound and containment in 12 held-stack shutdowns.
The two runs with nothing held completed with zero halts. One OSR2
two-stack run stalled before WINWDM's shutdown callback and never
reached the halt code. Nine same-image repeats and four HLT-off
controls completed. Its cause remains open; later
stalls with this symptom were a deadlock inside Windows 95:
[issue 0004](../issues/0004-osr2-shutdown-screen-without-callback.md).
