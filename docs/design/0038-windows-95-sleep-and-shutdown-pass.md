# 0038 - APM standby and suspend on Windows 95, and a shutdown pass that ends

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Its questions are roadmap questions 410 to 417, each to be decided under the maintainers' standing instruction by its recommended option once an independent review agrees; a question the review disagrees with goes to the maintainers.

**Roadmap:** task 3.5 (new: system power at an APM standby or suspend on Windows 95, and the shutdown pass ended before the scheduler stops), with its reading task 3.5-R; a note to task 4.6 (the driver host's shutdown when its Plug and Play lock is held). For rdc-usb-windows: its tasks 19.6 (power) and 18.6 (the xHCI hand-back at the exit of Windows 95), its design record 0067, sections 4.2, 5.1 and 5.2, and its question 1681.

## 1. What this record is

Two gaps on Windows 95 and one on NT, each found by rdc-usb-windows' record 0067 and checked here against the source:

- **APM.** `WINWDM.386` answers `CONFIG_APM` with `WK_CR_DEFAULT` (`src/kernel/vxd_pnp.c`, `WkPnpConfigHandler`, its `default` case; `WK_CONFIG_APM` is `0x08` in `src/kernel/vxd_vmm.h` and named in no case). A hosted stack is told nothing before an APM standby or suspend and nothing after its resume, so a controller that lost its state in the sleep is driven as if it had not (inferred from the source; not read).
- **The shutdown pass on Windows 95.** `shutdownAll` sends `PowerSystemShutdown` to every started stack, newest first, each IRP waited for with no bound (`vxd_pnp.c`, `shutdownAll`, through `systemPower` and `WkIoSendAndWait`; `src/kernel/vxd_hio.c`, `sendTo`, which waits until the completion routine has run). It runs as a request of the PnP thread. `CONFIG_SHUTDOWN` reaches it through `runSync`, whose caller withdraws after 10 s; `System_Exit` through `WkPnpShutdown`, which waits 5 s (`vxd_pnp.c`, `WkPnpShutdown`) before `WkStage2Exit` cancels the scheduler's time-outs and event (`src/kernel/vxd_plat.c`, `WkStage2Exit`). Neither wait shows that the pass ended; a pass queued behind a request the PnP thread never finishes does not begin at all; and once the time-outs are cancelled no pass runs again, so a stack whose turn had not come is never told and a controller is left as it was, its DMA running (inferred from the source; not read).
- **The shutdown on NT.** `WhShutdown` waits 10 s for the host's Plug and Play lock and, if it is not taken, tells no stack (`src/host/hbus.c`, `WhShutdown`).

rdc-usb-windows' `rdcuxhci.sys` is to hand an xHCI controller back to the firmware at S5 where the platform is VMM (its record 0067, section 5.1; its lane `wt/xhcis5`, its record 0060's new section); that hand-back is reached on Windows 95 only as far as this record's pass reaches the stack. Section 3.7 is the interface agreed with that lane.

## 2. What it rests on

- **This repository** at `b7c7f98` (`dev`): `src/kernel/vxd_pnp.c` (`systemPower`, line 285; the host PDO's capabilities, every sleeping state at D3, lines 581 to 584; `pdoPower`, line 707; `shutdownAll`, line 1156; `pnpThread`, line 1186; `runSync`, line 1247; `WkPnpConfigHandler`, line 1290; `WkPnpShutdown`, line 1442), `src/kernel/vxd_hio.c` (`sendTo`, line 378; `WkIoShutdown`, line 764; `poRequestPowerIrp`, line 832, which sends the device IRP from the system work queue), `src/kernel/vxd_sched.c` (`waitOutsideThread`, line 411, a wait outside a WINWDM thread that drives passes; `WkSchedRunUntil`, line 1060), `src/kernel/vxd_plat.c` (`WkPlatRequestPass`, line 116, which schedules no event once stage 2 has stopped; `WkStage2Exit`, line 621), `src/kernel/vxd_plat31.c` (`WkPlat31Choose`: VMM 4.00 and above is the Windows 95 platform), `src/host/hbus.c` (`WhShutdown`, line 1194; `nodeDelete`; `WhNodeRelease`), `src/host/hpnp.c` (`WhSendPnp`, line 213; `sendTimed`, line 292), `src/host/hmain.c` (the host's `IRP_MJ_SHUTDOWN`, line 170, which waits up to 120 s for the pass).
- **The Windows 95 DDK**, `INC32/CONFIGMG.H` (SHA-256 `842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4`), facts only, nothing tracked: `CONFIG_APM` `0x08` (line 1251), its subfunctions `CONFIG_APM_TEST_STANDBY` `0` to `CONFIG_APM_RESUME_CRITICAL` `8` and the flag `CONFIG_APM_UI_ALLOWED` `0x80000000` (lines 1311 to 1320), `CR_APM_VETOED` `0x18` (line 798).
- **The Windows 98 DDK**, `inc/win98/CONFIGMG.H` (SHA-256 `e540ecb80a28f16f733be2280a3d99287aea1e9d3e89b473352d8ab40751d999`): `CONFIGMG_VERSION` `0x040A` (line 37); its comment "APM changed drastically in 4.1. We do not send the old APM message at all." (lines 1690 to 1692) and the new subfunctions, `CONFIG_APM_QUERY_D1` `0` to `CONFIG_APM_SET_S5` `0x18`, with flags in the high bits (lines 1699 to 1743).
- **The Windows 2000 DDK**, `inc/wdm.h` (SHA-256 `abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85`): `SYSTEM_POWER_STATE` and `POWER_ACTION` (lines 3023 to 3034), `PCI_ENABLE_BUS_MASTER` `0x0004` (line 11567).
- **rdc-usb-windows** at `e891b01e` (`wt/oldsys`), read only: design record 0067, sections 4.2, 5.1, 5.2 and 6.

Not read: the order in which Windows 95's CONFIGMG calls the devnodes with `CONFIG_APM`, the context it calls them in, and whether it calls a devnode whose driver did not ask for APM; whether timer interrupts, and so the VMM's system time this scheduler reads, run at `System_Exit`; what Windows 98 sends a WDM stack for an APM standby and for a suspend; whether an APM BIOS keeps a PCI function's configuration over a suspend. Nothing here was run in a guest.

## 3. The design

### 3.1 `CONFIG_APM` on Windows 95 (questions 410, 412 and 414)

`CONFIG_APM` comes once to each devnode the host drives, and the host drives every hosted devnode, children included. A WDM sleep is one transition of the whole tree, children before parents, so the first call of each phase does the whole tree and the calls after it in the same phase are answered from the phase's state. The phase is one of: awake; queried, for standby or for suspend, every started stack having agreed; asleep. The subfunction is taken with `CONFIG_APM_UI_ALLOWED` masked off.

| Subfunction | Awake | Queried (same kind) | Asleep |
|---|---|---|---|
| `TEST_STANDBY` (0), `TEST_SUSPEND` (1) | `IRP_MN_QUERY_POWER` for the sleeping state to every started stack, children first; all agree: queried, `CR_SUCCESS`; a refusal: `IRP_MN_SET_POWER` for `PowerSystemWorking` to the stacks that had agreed, parents first, the phase left awake, `CR_APM_VETOED` | `CR_SUCCESS`, nothing sent (a test of the other kind is queried again from awake) | `CR_SUCCESS` |
| `TEST_STANDBY_FAILED` (2), `TEST_SUSPEND_FAILED` (3) | nothing | `PowerSystemWorking` to the stacks that agreed, parents first; awake | nothing |
| `TEST_STANDBY_SUCCEEDED` (4), `TEST_SUSPEND_SUCCEEDED` (5) | as below: the sleep is sent though no query came | `IRP_MN_SET_POWER` for the sleeping state, `PowerActionSleep`, to every started stack, children first; asleep | nothing |
| `RESUME_STANDBY` (6), `RESUME_SUSPEND` (7), `RESUME_CRITICAL` (8) | nothing | `PowerSystemWorking` to the stacks that agreed; awake | `PowerSystemWorking`, `PowerActionNone`, to every stack that was put to sleep, parents first; awake |

Every answer is `CR_SUCCESS` but a vetoed test. A test that is vetoed again by the next devnode's call queries again; that is harmless, since a refusal sends the cancelling `PowerSystemWorking` each time and changes no phase. "Children first" is the order of the host's node list, newest first, as `shutdownAll` already takes it (a child is always made after its parent); "parents first" is the nodes' numbers in rising order. A node that is not started (stopped, removed, failed) is sent nothing; each node keeps whether it agreed to the query and whether it was put to sleep, so the working state goes only where a query or a sleep went.

Each request is a request of the PnP thread, made through `runSync`, as `CONFIG_TEST` is today; each stack's IRP is waited for up to 10 s (section 3.5). A query not answered in 10 s is a refusal (question 412), so a stack that does not answer keeps the computer awake rather than being slept unasked. A request `runSync` withdraws before it began (the PnP thread busy for 10 s) is, for a test, a veto; for a sleep, logged, the phase left as it was, and the stacks not told (so no working state follows it). The sleep and the resume, once begun, are not withdrawn: like `PREREMOVE` after its commit, they are waited for to their end, which their per-stack bound keeps finite. Inside a dispatch pass `runSync` refuses at once (`STATUS_DEVICE_BUSY`), so a test asked there is vetoed and a sleep there is not told, both logged.

`RESUME_CRITICAL` follows a suspend no test announced: no stack was put to sleep, so nothing is sent (question 413), and the stacks are driven on as if no sleep had come; a battery's critical suspend stays as it is today, logged.

Only on Windows 95's CONFIGMG: the VMM's version is kept at stage 2's start, and at 4.10 and above (Windows 98's, whose CONFIGMG is 4.10 by the 98 DDK and no longer sends the old message, its new subfunctions overlapping the old numbers) `CONFIG_APM` is left `WK_CR_DEFAULT` as today (question 414). That Windows 98's VMM answers 4.10 is inferred from the DDK's `CONFIGMG_VERSION`, not read.

Once the shutdown pass has begun (section 3.3) `CONFIG_APM` is answered `CR_SUCCESS` with nothing sent.

### 3.2 The sleeping states (question 411)

An APM standby is `PowerSystemSleeping1` and an APM suspend `PowerSystemSleeping3`, each with `PowerActionSleep`: standby keeps the most and resumes fastest, suspend keeps the least, as S1 and S3 are ordered. The host's own PCI PDO maps every sleeping state to D3 (its capabilities), so for a host controller the device state is the same either way; a child's bus driver maps them as it answers. The PDO answers system and device power IRPs with success as today and does not save or restore the function's configuration: an APM BIOS is relied on for that over a suspend (not read).

### 3.3 The shutdown pass, in a thread of its own, to its end (question 415)

- **Its own thread.** `WkPnpInitialize` makes a second WINWDM thread, the shutdown thread, which waits for one event. The pass runs there, not on the PnP thread, so a request the PnP thread never finishes cannot keep the pass from beginning, and the drivers' dispatch routines run in a WINWDM thread as they do today.
- **What it sends.** As today: `IRP_MJ_SHUTDOWN` to every device that registered for it (`WkIoShutdown`), then `IRP_MN_SET_POWER` for `PowerSystemShutdown`, `PowerActionShutdownOff`, to every started stack, newest first. Each IRP is waited for up to 10 s from its send (section 3.5); a stack that has not answered by then is passed over, logged, and its IRP left to its own completion. One line is logged per stack with its status, one per stack passed over, and one at the end with the counts.
- **What it leaves out.** The node the PnP thread is serving when the pass begins, and every node below it, are passed over and logged: that stack is inside a Plug and Play request whose end the pass cannot know. From the pass's beginning the PnP thread serves no further request: each one queued is finished with `STATUS_CANCELLED` (its waiter told), so the tree is changed by nothing but the request already in service.
- **Who waits.** `CONFIG_SHUTDOWN` and `System_Exit` each start the pass if it has not started, and wait for its end, driving passes, for up to (N + 1) x 10 s + 5 s, N being the started stacks and the registrations for `IRP_MJ_SHUTDOWN` counted when the pass is asked for. Each stack's own bound already ends the pass within N x 10 s; the whole bound is for a dispatch routine that blocks the shutdown thread itself, which no per-stack bound can pass over. A `CONFIG_SHUTDOWN` that comes inside a dispatch pass, or on a WINWDM thread, cannot wait: it starts the pass and returns, and `System_Exit` waits for its end. A second call finds the pass started or ended and waits for its end, or returns.
- **Then.** `WkStage2Exit` cancels the time-outs and the event only after `WkPnpShutdown` has returned, as today.

### 3.4 What is contained when a stack does not answer (question 416)

At the pass's end, and when the whole bound is reached, every root node (a PCI function on the host's own PDO) with a node in its subtree that did not answer its shutdown IRP, or was not reached, has bus mastering turned off in its PCI command register (`PCI_ENABLE_BUS_MASTER`, bit 2; memory and I/O decoding left on), logged. A controller whose driver did not stop it then writes no more memory that MS-DOS takes back after the exit. A stack that answered is not touched: its driver stopped its controller or chose not to. After `WkStage2Exit` no pass runs (`WkPlatRequestPass` schedules no event once stage 2 has stopped), so no thread, DPC, timer, work item or completion routine of a hosted driver runs again, and none of the scheduler's state is reached after it is given up; an interrupt still reaching a hosted interrupt routine queues its DPC, which never runs.

### 3.5 A send with a bound

`WkIoSendAndWaitTimed(device, irp, milliseconds)` in `vxd_hio.c`: as `WkIoSendAndWait`, but the completion routine and the waiter share a record of two owners. Answered in time, the waiter takes the status and frees the IRP as before. Not answered, it returns `STATUS_IO_TIMEOUT` and lets go of its share; the completion routine, when it runs, frees the IRP and the record. The callers of a timed send never touch the IRP after a time-out. `WkIoShutdown` sends each `IRP_MJ_SHUTDOWN` through it, and the APM requests and the shutdown pass send each power IRP through it, with 10 s.

### 3.6 NT: the shutdown when the Plug and Play lock is held (question 417)

`WhShutdown` keeps its path when the lock is taken in 10 s. When it is not:

1. A shutdown claim is set under the tree's spin lock; from then on `WhSendPnp` sends no Plug and Play IRP (it answers `STATUS_CANCELLED`), so the holder of the lock finishes what it has in hand and starts nothing: no bus driver is asked to remove a PDO, and the PDOs the pass reaches stay.
2. `WhSendPnp` keeps the device its IRP in flight was sent to. Under the tree's spin lock, the started nodes are taken in post-order (children first), each with a reference, except the node of that device and the nodes below it; the array for them is allocated before the spin lock is taken, for the count read under it.
3. Each is sent `PowerSystemShutdown` with `PowerActionShutdown` by `WhSendPowerTimed` with 10 s, as on the locked path, and released.

The rule for which nodes are left out is pure, in `src/host/htree.c` (`WhTreeWithin`: whether a node is the given node or below it), host-tested in `htree_test.c`. A node taken out of the tree while the pass holds its reference is freed at its release, as for any lookup.

### 3.7 The interface with `rdcuxhci.sys`'s hand-back at S5 (agreed with rdc-usb-windows' lane `wt/xhcis5`)

- The S5 system IRP reaches each started stack on Windows 95 at `CONFIG_SHUTDOWN` or `System_Exit`, children before parents, `PowerActionShutdownOff` in both (the host cannot tell "Restart in MS-DOS mode" from a power-off, so a driver does not depend on the action).
- Each stack's S5 is waited for up to 10 s from its send, and the pass is waited for to its end, up to the whole bound of section 3.3, before the scheduler stops. Until the pass ends, `KeWaitForSingleObject` on threads and events, `KeDelayExecutionThread`, `KeStallExecutionProcessor`, `PoRequestPowerIrp` and its callback, `ExQueueWorkItem` and `IoCompleteRequest` keep working.
- The 10 s per stack moves on only once the dispatch routine returns: a driver pends the system IRP and does its blocking work (the thread join, the stalls of the hand-back) in its D3 dispatch, which runs in a system work item, as `rdcuxhci.sys` plans; a dispatch that blocks the shutdown thread is caught only by the whole bound.
- A stack still in its S5 at its bound is contained as section 3.4 says: its controller's bus mastering turned off, nothing of the host's scheduler run after the exit.
- A log line per stack when its S5 ends or is passed over, and one at the pass's end.

## 4. What stays

The PnP thread's requests other than these, `runSync`'s 10 s for them, the start's system `PowerSystemWorking`, `CONFIG_REMOVE` at a shutdown or restart answered with nothing (`vxd_pnp.c`), the host PDO's power answers, the order of the pass, and every export. On NT the locked path of `WhShutdown` and the host's 120 s wait in `hmain.c`. NT 3.1 to 4.0 have no system sleep and gain none (rdc-usb-windows' question 1680). The NDIS host keeps every adapter at D0 and passes power IRPs down (question 209); with this record it is sent the sleep IRPs too and still keeps the adapter at D0, which a sleep that removed its power leaves for a reading.

## 5. How it is tested

Host tests, run by `make check`:

- `src/qa/vmm_pnplife_test.c`, new cases through the CONFIGMG stand-in: a standby agreed, slept children first and resumed parents first, the calls of the other devnodes answered from the phase; a suspend with the states `PowerSystemSleeping3`; a query refused by the child, the parent and child told the working state, `CR_APM_VETOED`, and a later test queried again; `TEST_*_FAILED` after an agreed query; `CONFIG_APM_UI_ALLOWED` masked; `RESUME_CRITICAL` with no sleep sending nothing; a stopped node sent nothing; a query not answered in 10 s vetoing; a VMM of 4.10 left `WK_CR_DEFAULT`; the shutdown pass with a stack that does not answer, passed over after 10 s, its root's bus mastering turned off and the other stacks told, the pass's end before `WkPnpShutdown` returns; the pass when the PnP thread is held by a request, the served node and its child passed over and the rest told; a request queued after the pass began finished cancelled; `CONFIG_SHUTDOWN` then `System_Exit` sending once.
- `src/qa/vmm_hio_test.c`: the timed send answered in time, and not answered, the IRP freed by its late completion and nothing left allocated.
- `src/qa/htree_test.c`: `WhTreeWithin`.
- Altered copies: the timed send that frees the IRP at a time-out, the children-first order turned round, a refusal not cancelled, the bus master bit left on, the served node not left out, the VMM version check removed; each must fail a case.

The MSVC build of the images (`build_msvc.py vmm`, `host` and `w32`), `check-imports` and `make check`.

The readings are task 3.5-R, not read in release 1: on Windows 95 OSR2 on an APM machine (QEMU's APM BIOS), a standby and a resume with `rdcuxhci.sys` and a device, the host's log showing the order; a shutdown and a "Restart in MS-DOS mode" with the log showing every stack told and the pass ended; on NT 4.0 a shutdown with a request holding the host's lock.

## 6. Questions

- **410. How `CONFIG_APM` is translated** (section 3.1). (a) The whole tree at the first call of each phase, children first for the query and the sleep, parents first for the working state, a refusal vetoing with `CR_APM_VETOED` and the working state sent to those that agreed, the later calls of the phase answered from its state; (b) each devnode's call to its own stack alone; (c) every APM sleep vetoed while a stack is started. **Recommended: (a)**: it gives the order Windows 98 and 2000 give a WDM tree whatever order CONFIGMG calls the devnodes in, which is not read; (b) makes the order CONFIGMG's; (c) takes the sleep away.
- **411. The sleeping states** (section 3.2). (a) Standby `PowerSystemSleeping1`, suspend `PowerSystemSleeping3`; (b) both `PowerSystemSleeping3`; (c) both `PowerSystemSleeping1`. **Recommended: (a)**: the two keep their order, and the host's PDO maps both to D3, so a controller is saved and restored in either; what Windows 98 sends is not read.
- **412. A query not answered in 10 s** (section 3.1). (a) A refusal: the sleep is vetoed; (b) an agreement. **Recommended: (a)**: a stack that does not answer is not slept unasked.
- **413. `RESUME_CRITICAL`** (section 3.1). (a) The working state only to the stacks that were put to sleep, so nothing after a critical suspend; (b) a sleep then the working state to every started stack. **Recommended: (a)**: a sleep sent after the power came back would have a driver save a controller's state that is already lost; a critical suspend stays as it is today, logged.
- **414. Windows 98's CONFIGMG** (section 3.1). (a) `CONFIG_APM` translated only below VMM 4.10, left `WK_CR_DEFAULT` from 4.10; (b) translated on every VMM 4.x. **Recommended: (a)**: Windows 98's CONFIGMG sends another set of subfunctions with the same numbers, and Windows 98 runs WDM drivers itself.
- **415. The shutdown pass on Windows 95** (section 3.3). (a) In a thread of its own, each stack waited for up to 10 s, `CONFIG_SHUTDOWN` and `System_Exit` waiting for its end up to (N + 1) x 10 s + 5 s, the node the PnP thread serves and its subtree passed over, no further PnP request served; (b) on the PnP thread as today, its callers waiting for it with no bound; (c) as today. **Recommended: (a)**: the pass begins even when the PnP thread is held and ends in a known time; (b) hangs the exit behind a stack that never answers; (c) is the gap of section 1.
- **416. A stack that does not answer its shutdown** (section 3.4). (a) Its root PCI function's bus mastering turned off at the pass's end, logged; (b) left as it is, logged. **Recommended: (a)**: a controller still running its schedule would write memory MS-DOS takes back; decoding stays on, so the firmware can still reach it.
- **417. NT, the lock not taken in 10 s** (section 3.6). (a) A shutdown claim that stops further Plug and Play IRPs, the started nodes taken under the tree's spin lock with references, children first, all but the node of the IRP in flight and those below it, each sent `PowerSystemShutdown` with 10 s; (b) no stack told, as today. **Recommended: (a)**: every stack but the one in a request is told, and no PDO it reaches can be removed meanwhile; (b) leaves every controller to the firmware's next start.

## 7. Order of the work

1. This record, its questions and the roadmap's lines.
2. The timed send and `WkIoShutdown` (vxd_hio.c), with `vmm_hio_test` cases.
3. The shutdown thread, the pass and the containment (vxd_pnp.c), with `vmm_pnplife_test` cases.
4. `CONFIG_APM` (vxd_pnp.c, and the VMM version kept by vxd_plat31.c), with `vmm_pnplife_test` cases.
5. NT's unlocked shutdown (hbus.c, hpnp.c, htree.c), with `htree_test` cases.
6. Altered copies, `make check`, the MSVC build and `check-imports`.
