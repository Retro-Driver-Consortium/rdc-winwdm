# 0038 - APM standby and suspend on Windows 95, and a shutdown pass that ends

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record as its commit `26b9a36` left it, and, with the code, with its later additions of the interface agreed with rdc-usb-windows' lane `wt/xhcis5` (sections 3.3, 3.4 and 3.8); each of its questions, roadmap questions 410 to 418, decided under the maintainers' standing instruction by its recommended option, not by the maintainers' own choice. Section 3.3.1 is agreed under the same blanket decision, an independent review agreeing with the section as commit `7651c8a` left it. Its orderly shutdown was read once on Windows 95 OSR2 in QEMU (task 6.10-R). Section 5.1 records the QEMU follow-up for task 3.5-R.

**Roadmap:** task 3.5 (new: system power at an APM standby or suspend on Windows 95, and the shutdown pass ended before the scheduler stops), with its reading task 3.5-R; a note to task 4.6 (the driver host's shutdown when its Plug and Play lock is held, looked at and left). Task 6.10-R reads the hosted NDIS 5.1 shutdown handler for section 3.3.1. For rdc-usb-windows: its tasks 19.6 (power) and 18.6 (the xHCI hand-back at the exit of Windows 95), its design record 0067, sections 4.2, 5.1 and 5.2, and its question 1681.

## 1. What this record is

Two gaps on Windows 95 and one on NT, each found by rdc-usb-windows' record 0067 and checked here against the source:

- **APM.** `WINWDM.386` answers `CONFIG_APM` with `WK_CR_DEFAULT` (`src/kernel/vxd_pnp.c`, `WkPnpConfigHandler`, its `default` case; `WK_CONFIG_APM` is `0x08` in `src/kernel/vxd_vmm.h` and named in no case). A hosted stack is told nothing before an APM standby or suspend and nothing after its resume, so a controller that lost its state in the sleep is driven as if it had not (inferred from the source; not read).
- **The shutdown pass on Windows 95.** `shutdownAll` sends `PowerSystemShutdown` to every started stack, newest first, each IRP waited for with no bound (`vxd_pnp.c`, `shutdownAll`, through `systemPower` and `WkIoSendAndWait`; `src/kernel/vxd_hio.c`, `sendTo`, which waits until the completion routine has run). It runs as a request of the PnP thread. `CONFIG_SHUTDOWN` reaches it through `runSync`, whose caller withdraws after 10 s; `System_Exit` through `WkPnpShutdown`, which waits 5 s (`vxd_pnp.c`, `WkPnpShutdown`) before `WkStage2Exit` cancels the scheduler's time-outs and event (`src/kernel/vxd_plat.c`, `WkStage2Exit`). Neither wait shows that the pass ended; a pass queued behind a request the PnP thread never finishes does not begin at all; and once the time-outs are cancelled no pass runs again, so a stack whose turn had not come is never told and its controller is left as it was (inferred from the source; not read).
- **The shutdown on NT at the cited base.** `WhShutdown` waited 10 s for the host's Plug and Play lock and, if it was not taken, told no stack (`src/host/hbus.c`, `WhShutdown`). Record 0048 replaces that walk and keeps the lock bound.

rdc-usb-windows' `rdcuxhci.sys` is to hand an xHCI controller back to the firmware at S5 where the platform is VMM (its record 0067, section 5.1; its lane `wt/xhcis5`, its record 0060, section 17.5); that hand-back is reached on Windows 95 only as far as this record's pass reaches the stack. Section 3.8 is the interface agreed with that lane.

## 2. What it rests on

- **This repository** at `b7c7f98` (`dev`): `src/kernel/vxd_pnp.c` (`pnpIrp` and `send`, lines 253 to 277; `systemPower`, line 285; the host PDO's start, which sets the command register's bits 0 to 2, lines 555 to 562; its capabilities, every sleeping state at D3, lines 581 to 584; `pdoPower`, line 707, which answers every power IRP with success; `startNode`, line 770; `removeNode`, line 889; `relations`, line 970; `shutdownAll`, line 1156; `pnpThread`, line 1186; `runSync`, line 1247; `WkPnpConfigHandler`, line 1290; `WkPnpNewDevnode`, line 1368, where `PciKnown` is set only for an instance id that parses as PCI; `WkPnpShutdown`, line 1442), `src/kernel/vxd_hio.c` (`sendTo`, line 378; `WkIoShutdown`, line 764, which sends to the registered device itself; `poRequestPowerIrp`, line 832, which sends the device IRP from the system work queue), `src/kernel/vxd_sched.c` (`WvKeInsertQueueDpc`, line 240; `waitOutsideThread`, line 411, a wait outside a WINWDM thread that drives passes; `WkSchedRunUntil`, line 1060, which reads its deadline only between passes), `src/kernel/vxd_irq.c` (`WkIrqDispatch`, line 76, which calls the hosted interrupt routines), `src/kernel/vxd_plat.c` (`WkPlatRequestPass`, line 116, which schedules no event once stage 2 has stopped; `WkStage2Exit`, line 621, which disconnects no interrupt), `src/kernel/vxd_plat31.c` (`WkPlat31Choose`: VMM 4.00 and above is the Windows 95 platform), `src/host/hbus.c` (`forget` and `removeAll`, lines 773 to 836; `WhNodeRelease`, line 341; `WhShutdown`, line 1194).
- **The Windows 95 DDK**, `INC32/CONFIGMG.H` (SHA-256 `842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4`), facts only, nothing tracked: `CONFIG_APM` `0x08` (line 1251), its subfunctions `CONFIG_APM_TEST_STANDBY` `0` to `CONFIG_APM_RESUME_CRITICAL` `8` and the flag `CONFIG_APM_UI_ALLOWED` `0x80000000` (lines 1311 to 1320), `CR_APM_VETOED` `0x18` (line 798). The header gives the values; it says nothing of when, how often, in what order or in what context CONFIGMG calls a devnode with them.
- **The Windows 98 DDK**, `inc/win98/CONFIGMG.H` (SHA-256 `e540ecb80a28f16f733be2280a3d99287aea1e9d3e89b473352d8ab40751d999`): `CONFIGMG_VERSION` `0x040A` (line 37); its comment "APM changed drastically in 4.1. We do not send the old APM message at all." (lines 1690 to 1692) and the new subfunctions, `CONFIG_APM_QUERY_D1` `0` to `CONFIG_APM_SET_S5` `0x18`, with flags in the high bits (lines 1699 to 1743).
- **The Windows 2000 DDK**, `inc/wdm.h` (SHA-256 `abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85`): `SYSTEM_POWER_STATE` and `POWER_ACTION` (lines 3020 to 3040), `PCI_ENABLE_BUS_MASTER` `0x0004` (line 11567).
- **rdc-usb-windows** at `e891b01e` (`wt/oldsys`), read only: design record 0067, sections 4.2, 5.1, 5.2 and 6.

**Assumptions at design time** (see section 5.1 for later guest readings): that Windows 95's CONFIGMG calls each devnode the host drives with `CONFIG_APM`, a test before a sleep, a `*_FAILED` after a veto, a `*_SUCCEEDED` before the sleep and a `RESUME_*` after it, from a context outside a dispatch pass where a caller may drive passes; and that the VMM's system time, which every bound here reads, advances at `CONFIG_SHUTDOWN`, at `System_Exit` and in the APM calls, as today's 5 s wait already assumes. Not read either: what Windows 98 sends a WDM stack for an APM standby or suspend; whether an APM BIOS keeps a PCI function's configuration over a suspend. These assumptions were untested in a guest when this section was written.

**What no bound here can do.** The scheduler is cooperative: a pass runs a thread until the thread waits, and every bound is read between passes. A dispatch routine, work item or completion routine that runs without waiting holds the processor, and no bound of this record passes over it. The bounds cover stacks that pend their IRPs or wait (a dispatch that waits before it returns included, section 3.6); a stack that spins is outside them, as it is today.

## 3. The design

### 3.1 `CONFIG_APM` on Windows 95 (questions 410, 412 and 414)

On the assumptions of section 2, a WDM sleep is one transition of the whole tree, children before parents, so the first call of a phase does the whole tree, and the further calls of a phase that succeeded are answered from its state. The phase is one of: awake; queried, for standby or for suspend, every started stack having agreed; asleep. The subfunction is taken with `CONFIG_APM_UI_ALLOWED` masked off; one above 8 is answered `CR_SUCCESS`, nothing sent.

| Subfunction | Awake | Queried | Asleep |
|---|---|---|---|
| `TEST_STANDBY` (0), `TEST_SUSPEND` (1) | `IRP_MN_QUERY_POWER` for the sleeping state, `PowerActionSleep`, to every started stack, children first, stopping at the first refusal; all agree: queried, `CR_SUCCESS`; a refusal: `IRP_MN_SET_POWER` for `PowerSystemWorking` to the stacks that had agreed, parents first, the phase left awake, `CR_APM_VETOED` | the same kind: `CR_SUCCESS`, nothing sent; the other kind: the working state to those that agreed, then queried again from awake | `CR_SUCCESS`, nothing sent |
| `TEST_STANDBY_FAILED` (2), `TEST_SUSPEND_FAILED` (3) | nothing | the working state to the stacks that agreed, parents first; awake | nothing |
| `TEST_STANDBY_SUCCEEDED` (4), `TEST_SUSPEND_SUCCEEDED` (5) | as queried: the sleep is sent though no query came | `IRP_MN_SET_POWER` for the sleeping state of the subfunction, `PowerActionSleep`, to every started stack (one started since the query included), children first; asleep | nothing |
| `RESUME_STANDBY` (6), `RESUME_SUSPEND` (7), `RESUME_CRITICAL` (8) | nothing | the working state to the stacks that agreed; awake | `PowerSystemWorking`, `PowerActionNone`, to every stack that was put to sleep, parents first; awake |

Every answer is `CR_SUCCESS` but a vetoed test. A veto is not kept as a phase: a test in the awake phase always queries, so the next devnode's test after a veto queries again, and a refusal sends the cancelling working state again. A veto kept until a `*_FAILED` would veto every later sleep if that call never came, which the sources do not show it does (section 2); the cost of not keeping it is a query per devnode while the stack still refuses.

"Children first" is the host's node list, newest first, as `shutdownAll` already takes it (a child is always made after its parent); "parents first" is the nodes' numbers in rising order. A node that is not started is sent nothing. Each node keeps whether it agreed to the query and whether it was put to sleep, so the working state goes only where a query or a sleep went.

Each power IRP is sent with a bound of 10 s (section 3.6). A query not answered in time is a refusal (question 412). A stack whose IRP was given up on is sent no further power IRP until that IRP has completed. Its completion marks the node as owing a reconciliation and wakes the PnP thread, taking no memory, and the PnP thread reconciles it with no APM call needed, as does every APM request before it sends anything; what a node owes is kept apart from the kind of the IRP it has out, and is kept while another of its IRPs is out: if the phase is then awake, the stack is sent the working state (its late IRP was a query, or a sleep the resume passed over); if a query or a sleep is outstanding, the stack is counted with those that agreed or slept, so the next working state reaches it. So a late agreement does not leave a stack waiting for a sleep that does not come, and no stack is sent a second power IRP while one is out. A working state that cannot be sent for want of memory (no IRP, no record or no thread for its send), at a resume, a cancel or a reconciliation, is owed the same way and tried again by the PnP thread every 20 ms until it is sent. After the shutdown has begun, nothing is reconciled (section 3.3).

Each call is a request of the PnP thread, made through `runSync`, as `CONFIG_TEST` is today, with two changes. An APM request is committed when the PnP thread begins it: from then its caller waits for its end, however many stacks it has, as `PREREMOVE` is waited for after its commit, so a caller never answers a veto for a query that then goes on to agree, nor returns from a sleep's notification before the stacks have been told. A request the caller stops waiting for before it began (the PnP thread busy for 10 s) is withdrawn with nothing sent, and none is answered before it is done: a test is answered with a veto; a sleep or resume notification is answered `CR_SUCCESS` with its stacks not told, as today, logged; and so that the phase is not stranded by a notification that was withdrawn, the next APM request served first sends the working state to every stack that agreed or slept and makes the phase awake. Inside a dispatch pass `runSync` refuses at once (`STATUS_DEVICE_BUSY`), with the same answers: the callback context of section 2 is assumed to allow a wait, and where it does not, Windows 95's sleep is carried as today.

`RESUME_CRITICAL` with nothing asleep follows a suspend no test announced: no stack was put to sleep, and nothing is sent (question 413). This carries nothing for a critical suspend: the stacks are driven on as if no sleep had come, as today, and the event is logged. The critical suspend reading is owed under task 3.5-R ([Release 1 readings owed](../testing/release-1-readings.md)).

At each resume the host reads, for each root on a PCI function of its own, the command register and the first memory BAR and logs any difference from what it had at the start; it writes nothing (question 411's (a) relies on the BIOS for the function's configuration).

Only on Windows 95's CONFIGMG: the VMM's version is kept at stage 2's start, and at 4.10 and above `CONFIG_APM` is left `WK_CR_DEFAULT` as today (question 414). Windows 98's CONFIGMG is 4.10 by its DDK's `CONFIGMG_VERSION` and sends other subfunctions with the same numbers; that Windows 98's VMM answers 4.10 is inferred from that, not read. Once the shutdown has begun (section 3.3) `CONFIG_APM` is answered `CR_SUCCESS` with nothing sent.

### 3.2 The sleeping states (question 411)

An APM standby is proposed as `PowerSystemSleeping1` and an APM suspend as `PowerSystemSleeping3`, each with `PowerActionSleep`, keeping their order. The host's own PCI PDO maps every sleeping state to D3 in its capabilities, so a host controller's driver is asked for D3 either way; what the driver saves and restores is its own. The host PDO answers every power IRP with success and saves and restores nothing of the function's configuration: over an APM suspend the BIOS is relied on to keep it (not read), and the resume's reading of section 3.1 logs where it did not.

### 3.3 The shutdown: who begins it, and what stops (question 415)

- **The beginning.** `CONFIG_SHUTDOWN` or `System_Exit`, whichever comes first, begins the shutdown. From that moment the PnP thread takes no further request (each one queued, and each one asked for after, is finished with `STATUS_CANCELLED`, its waiter told; `runSync` answers `STATUS_CANCELLED` at once, on the PnP thread too); relations invalidated by a driver are dropped; interfaces' notices are not told. What still runs of the Plug and Play manager is at most what the PnP thread was doing at that moment, its continuation included: one request, with the requests a CONFIGMG callback had it serve inline within it, or a telling of interfaces' notices.
- **A thread of its own.** `WkPnpInitialize` makes a second WINWDM thread, the shutdown thread, which waits for one event. The pass runs there, not on the PnP thread, so a request the PnP thread never finishes cannot keep it from beginning, and the drivers' dispatch routines run in a WINWDM thread as they do today. If the thread could not be made at the start, the pass runs in the caller of `System_Exit`, or of a `CONFIG_SHUTDOWN` that can wait: every IRP of the pass is dispatched from a thread of its own (section 3.6), so the caller only waits, and its waits drive passes; a `CONFIG_SHUTDOWN` that cannot wait then leaves the pass to `System_Exit`.
- **What is still running.** The shutdown thread first waits up to 10 s for the PnP thread to finish what it was doing. If it finishes, nothing of the tree changes during the pass. If it does not, what it may still touch is left out of the pass, its registrations for `IRP_MJ_SHUTDOWN` included, and contained (section 3.4). Each request the PnP thread serves, an outer one or one served inline within it, marks the root of its node busy while it runs, and an APM request marks the root it has a power IRP out to; every root marked busy is left out with its whole subtree (its ancestors, its node and everything below it). A request on a node changes nothing outside its root's subtree (`startNode`, `relations`, `removeNode`, the queries, stops and their cancels walk the node and its children; the devnodes they make or remove are its children's; a CONFIGMG callback for another devnode they cause is served inline, marking that root too, or, after the beginning, answered cancelled). An APM request walks every root, so it has a checkpoint: before each power IRP it sends, it stops if the shutdown has begun. A telling of interfaces' notices calls drivers' callbacks whose reach the host cannot know: if one is still running, every root is left out. Every node outside the left-out subtrees then stays as it is while the pass runs: nothing the PnP thread runs reaches it, and nodes are never freed (`removeNode` marks a node removed and keeps it on the list). A stack with a power IRP given up on and still out is sent nothing and is contained as one that did not answer.
- **What the pass sends.** `IRP_MJ_SHUTDOWN` to every registered device whose stack's PDO is not in the left-out subtree, then `IRP_MN_SET_POWER` for `PowerSystemShutdown`, `PowerActionShutdownOff`, to every started stack outside it, newest first. Each IRP is sent with a bound of 10 s (section 3.6); a stack that has not answered by then is passed over, logged, and its IRP left to its own completion. One line is logged per stack with its status, one per stack passed over, and one at the end with the counts.
- **Who waits.** `CONFIG_SHUTDOWN` and `System_Exit` each wait, driving passes, until the pass has ended and every shutdown IRP given up on has completed, or until (N + 2) x 10 s + 5 s from the shutdown's beginning, N being the started stacks and the registrations for `IRP_MJ_SHUTDOWN` counted then, whichever comes first; the extra 10 s is the wait for the request in service. So while any shutdown IRP is still out, the containment of section 3.4 comes no earlier than that whole bound, at least 35 s with one stack. A `CONFIG_SHUTDOWN` that comes inside a dispatch pass or on a WINWDM thread cannot wait: it begins the shutdown and returns, and `System_Exit` waits. A second call finds the shutdown begun, and waits or returns. The bound holds as section 2 says: for stacks that pend or wait, and while the clock advances.
- **Then, in `WkStage2Exit`, in this order with no pass between:** `WkPnpShutdown` returns once the pass has ended or its bound is reached, the hosted interrupts served throughout; interrupts are masked; the interrupt gate is closed (section 3.5); the containment of section 3.4 is made and read back; the time-outs and the event are cancelled, as today; the rest of the exit; interrupts are restored.

#### <a name="331-shutdown-and-reboot-preremove-proposed-tasks-35-r-and-610-r"></a>3.3.1 Shutdown and reboot preremove (agreed, tasks 3.5-R and 6.10-R)

In a single Windows 95 OSR2 emulator reading (`wwrel4-wkwl-osr2-2`,
`debugcon.log` and `shutdown-offset.txt`), the USB Ethernet function and
root hub received query-remove and stop IRPs after the shutdown boundary.
The shutdown pass then counted only the PCI controller as started. The
function's NDIS 5.1 shutdown handler was missing after that boundary.
WKNDIS halts and withdraws the adapter on stop (record 0030, section 3.3),
so sending power to a stopped stack would be too late to call the NDIS 5.1
shutdown handler (record 0043, section 3.2). The trace identifies the WDM
sequence. It does not identify which native preremove message caused it.

The Windows 95 DDK's `INC32/CONFIGMG.H` (SHA-256 in section 2,
lines 1301 to 1306) and the Windows 98 SE DDK's `CONFIGMG.H` (SHA-256
in section 2, lines 1635 to 1640) define the same complete set of removal
subfunctions: dynamic removal is 0, shutdown is 1 and reboot is 2. For both
`CONFIG_PREREMOVE` and `CONFIG_PREREMOVE2`, use the subfunction alone as
the system-exit test and return `CR_SUCCESS` for exactly 1 and 2 without
querying or stopping the hosted subtree. The host logs the message and
subfunction. The DDK names the values and leaves their delivery sequence
unspecified. This assumes Windows 95 sends those two values only at system
shutdown or restart, and that no `CONFIG_STOP` or `CONFIG_REMOVE(0)` for
the acknowledged devnode follows before shutdown begins. The former still
stops a started stack and the latter still removes it before the exit
pass can reach it. The OSR2 run below gives evidence that neither stopped
nor removed the function before its callback. The native sequence is owed
a guest reading.

Ordinarily a successful preremove tells CONFIGMG the devnode has stopped
using its configuration (record 0004, section 3.9). At system exit the
acknowledged stack still decodes I/O and may bus-master until the power
pass and any required containment. The early acknowledgement is acceptable
at system exit on the assumption that CONFIGMG keeps the configuration
assigned to the stack and nothing else reuses it before the VMM exits. If
the exit is cancelled after the acknowledgement, the stack keeps running
with its existing configuration. The acknowledgement creates no state to
roll back.

Both messages share the dynamic preremove branch for subfunction 0, with
its query, veto and stop. The DDK assigns no exit semantics to an unknown
value. Use the dynamic branch so the stack can veto the request and is
stopped only after a successful query. The existing `CONFIG_REMOVE` guard
acknowledges every nonzero subfunction, so an unknown value cannot tear
down the subtree through that message. The appy-time CONFIGMG removal
(record 0004, section 3.9.1) still submits dynamic removal, and the WKNDIS
halt path stays as before.

The same change applies to devnodes WINWDM hosts on the CONFIGMG backend
on Windows 98 (First and Second Edition) and Me (record 0004, section 3.9.1).
This scope is provisional because section 3.9.1 is still proposed.
The matching Windows 98 SE DDK values are the basis for expecting the
same interpretation of the two exit subfunctions. The delivery sequence
and outcome on these hosts are unread. Windows 98 and Me's native WDM
and NDIS paths and the NT host are outside this change.

Keep the acknowledgement separate from the start of the shutdown pass.
Only `CONFIG_SHUTDOWN` or `System_Exit` sets the host's shutdown-begun
flag and starts the once-only pass, which reaches started stacks children
first. Starting at preremove could commit a system-wide shutdown while
the exit can still be cancelled. Querying and skipping only the stop
would still record a QueryRemove and call through the PnP thread without
helping the exit. Sending S5 from preremove would run in CONFIGMG's
context outside the bounded, children-first pass and leave the root and
other stacks for the exit. Keeping the existing stop would again leave
the function's shutdown handler unreachable.

Exercise both preremove messages with both exit subfunctions in the PnP
lifecycle host test. Check that no query-remove or stop occurs and that
`CONFIG_SHUTDOWN` followed by `System_Exit` sends one shutdown power IRP
per started stack, child before parent. Retain the existing dynamic
removal tests and exercise the dynamic veto for both preremove messages
with subfunction 0 and an unknown value. Check that `CONFIG_REMOVE` with
that unknown value acknowledges the message without removing the stacks.
For the OSR2 emulator rerun, require one WKWLTEST shutdown handler marker
after the saved boundary, with the USB function told before the hub and
controller. Read the native preremove message and subfunction in the
same trace and verify that no `CONFIG_STOP` or `CONFIG_REMOVE(0)`
follows before shutdown begins. Capture the CONFIGMG callbacks through
that boundary, including any stop or remove, so the trace can establish
the native sequence as well as the WDM IRP order.

In the single fixed OSR2 QEMU run (`wwrel4-wkwl-osr2-3`), the rig
recorded `WKWLTEST: AdapterShutdownHandler 00000000` after the orderly
shutdown request. The run summary verifies the handler check. The native
preremove function and subfunction, exact callback count, and ordering
against the hub and controller still need the full guest trace. The
reboot path is owed a guest reading (task 3.5-R). Windows 98 and Me
devnodes hosted by WINWDM are owed the corresponding shutdown trace
(task 6.10-R). See
[the task 6.10-R testing record](../testing/ndis-final-round-readings.md#ndis-51-610-r).

### 3.4 What is contained (question 416)

Contained, in `WkStage2Exit` only (section 3.3): every root whose own stack (the stack on the root's devnode, the controller's) has not completed its shutdown IRP with success at that moment: its IRP is still out, it answered with a failure, it was refused before its IRP was sent, it was not reached, it had a power IRP still out, or it was left out with the request in service. Every node not removed is held to it from the shutdown's beginning, so a start that finishes during the wait for the request in service is held to it too. It is decided then, not at the stack's 10 s: a stack passed over at its bound whose IRP completes with success before the containment is counted as answered, its late completion recording it; and a root whose own stack has sent its own PDO a device power IRP for D1 to D3 since the shutdown began is not contained either, its driver having stopped its controller: the host PDO's power dispatch records that IRP on receipt, before it completes it, on the sender's thread with no wait between (agreed with rdc-usb-windows' lane `wt/xhcis5`). A root whose own stack completed its shutdown with success is not contained though a node below it was passed over: under the interface of section 3.8 its driver has then stopped its controller, and may have handed it to the firmware, whose use of the function a later write would break (agreed with rdc-usb-windows' lane `wt/xhcis5`). Containing a root is a read, change and write of its PCI command register, two bytes at offset 4, each transfer checked to have moved two bytes, `PCI_ENABLE_BUS_MASTER` (bit 2) cleared and `PCI_DISABLE_LEVEL_INTERRUPT` (bit 10, the WDK 7.1's `inc/ddk/wdm.h`, line 27443, SHA-256 `f9765604e76bdb36b3456b11ec5a22db4be09dbb5154563390aa0440781e148d`) set, a function that does not implement it being taken to ignore the write and read it as 0 (inferred; the PCI specification is not read here), memory and I/O decoding left on, then read back: the log says contained when bit 2 reads clear, and not contained, with the value read, when it does not or a transfer was short. A root that is not a PCI function of the host's own PDO (its instance id did not parse as PCI) cannot be contained: logged as not contained.

It is done there because nothing of a hosted driver runs after it: it follows the pass and the wait, with interrupts masked and the interrupt gate closed, and no pass runs after it. A start continuation that set the command register's bits during the pass cannot set them again after it. A contained controller is stopped from writing memory by bus mastering, which is what the hand-back to MS-DOS needs; whether its controller then raises no interrupt rests on bit 10, which an older function does not have.

### 3.5 The interrupt gate

`WkStage2Exit` does not disconnect the hosted interrupts today, and `WkIrqDispatch` would go on calling hosted interrupt routines after the exit, each able to queue a DPC into the scheduler's queue (`WvKeInsertQueueDpc`) after its passes have stopped. A gate is added: `WkIrqStop`, called by `WkStage2Exit` after `WkPnpShutdown` has returned and with interrupts masked (section 3.3), so that the hosted interrupts are served throughout the shutdown's waits; after it `WkIrqDispatch` claims nothing and calls no hosted routine, so VPICD offers each interrupt to the line's next owner. With the gate closed no hosted code runs from an interrupt.

### 3.6 A send with a bound

`WkIoSendAndWaitTimed(device, irp, milliseconds, lateDone, context, &givenUp)` in `vxd_hio.c`, with the same send to a named device (not the top of its stack) inside the file for `IRP_MJ_SHUTDOWN`. The IRP is not dispatched by the waiter: a WINWDM thread is made for each send and calls the driver, and the waiter's deadline runs from before that thread is made, so a dispatch routine that waits before it returns holds its own thread, not the waiter's (the system work queue's one thread is not used for it, since the drivers' own work items need it). If no thread can be made, nothing is dispatched: the send returns `STATUS_INSUFFICIENT_RESOURCES`, the IRP the caller's, so a query is a refusal and a shutdown a stack that did not complete (contained). The record is owned by the waiter, the dispatching thread and the completion routine, and the IRP after a time-out by the last two; the last to let go frees what is left, and the record holds a reference on the target device until then. The contract on every return: refused before anything is sent (where no wait is possible, as `WkIoSendAndWait`; no memory for the record or no thread for the dispatch, `STATUS_INSUFFICIENT_RESOURCES`), the IRP stays the caller's and `givenUp` is FALSE; answered in time, or refused by the driver without completing, the IRP is the caller's with its status, `givenUp` FALSE; not answered, `STATUS_IO_TIMEOUT`, `givenUp` TRUE, and the IRP is no longer the caller's: it is freed when the stack lets it go, after which `lateDone(context)` is called, if given, from where the completion ran. `givenUp`, not the status, says who owns the IRP, so a stack that completes with `STATUS_IO_TIMEOUT` is read rightly.

### 3.7 NT: the shutdown when the Plug and Play lock is held (question 417)

Looked at and left as it is for release 1. A stack told while another thread holds the lock may be inside that thread's operation: `removeAll` goes on to `forget` a node whatever its IRP answered, and `forget` lets go of the PDO apart from the node (`hbus.c`, lines 773 to 836), so refusing further IRPs would not keep the PDOs a pass reaches, and a pass between two IRPs of an operation has no IRP in flight to tell it which subtree to leave. Telling stacks safely there needs every Plug and Play operation to be admitted against the shutdown as a whole, with the references that keep its PDOs, which is a design of its own. NT 3.1 to 4.0 do not return to MS-DOS: a restart goes through the firmware's start, which takes its controllers again (rdc-usb-windows' record 0067, section 4.2; inferred, not read). The host's log already says when no stack was told.

### 3.8 The interface with `rdcuxhci.sys`'s hand-back at S5 (agreed with rdc-usb-windows' lane `wt/xhcis5`)

- The S5 system IRP reaches each started stack on Windows 95 at `CONFIG_SHUTDOWN` or `System_Exit`, children before parents, `PowerActionShutdownOff` in both (the host cannot tell "Restart in MS-DOS mode" from a power-off, so a driver does not depend on the action).
- Each stack's S5 is waited for up to 10 s from its send, and the pass is waited for to its end, up to the whole bound of section 3.3, before the scheduler stops. Until the pass ends, `KeWaitForSingleObject` on threads and events, `KeDelayExecutionThread`, `KeStallExecutionProcessor`, `PoRequestPowerIrp` and its callback, `ExQueueWorkItem` and `IoCompleteRequest` keep working.
- The bounds hold for a driver that waits: it pends the system IRP and does its blocking work (the thread join, the hand-back's stalls) in its D3 dispatch, which runs in a system work item, as `rdcuxhci.sys` plans; a routine that spins without waiting holds the processor, and nothing passes over it (section 2).
- A controller whose own stack's S5 has not completed with success at the containment (in `WkStage2Exit`, at `System_Exit` alone), or was not reached, is contained as section 3.4 says; one whose own S5 completed with success by then, at its 10 s or after, or whose stack has sent its own PDO D1 to D3 since the shutdown began, is left alone, a child passed over or not. While an S5 is still out, the containment comes no earlier than the whole bound of section 3.3.
- `PsCreateSystemThread` and `PsTerminateSystemThread` keep working until the pass ends, so a driver may pend its D3 and finish it from a thread of its own; the 10 s run from the system IRP's send to its completion, whatever the stack does between.
- Each IRP is dispatched from a thread of its own (section 3.6), so a dispatch routine that waits before it returns does not hold the pass.
- A log line per stack when its S5 ends or is passed over, and one at the pass's end.

### 3.9 Shutdown wait trace

`cm-noanswer` started one WKCMPOW stack in Mode 0 and one in Mode 3.
The Mode 3 stack held both its registered shutdown IRP and its system
power shutdown IRP. The earlier `cm-noanswer2` case held both stacks
and is outside this pass verdict.

The earlier rig had a 240 s post-trigger budget and a 600 s run budget.
With the 600 s run setting, both `-t1` jobs were cut off after 473 s of
run boot. Their paired scheduler markers show an advancing VMM clock,
last sampled at 31,495 ms on OSR2 and 29,405 ms on retail.

With a longer budget the same trace image completed both `-t2` jobs.
It passed over the registered `IRP_MJ_SHUTDOWN` at 10 s, passed over
the system power shutdown, and reported one stack told and one passed
over. In those images, `WkSchedRunUntil` called `WkSchedPass` directly
without idling.
About 210 groups of 65,536 passes cover the 55 s guest-clock bound
under QEMU `-icount shift=2`. The bound was reached at 64,906 ms on
OSR2 and 65,796 ms on retail. The gate closed and containment finished.
The key marker to run end was about 413 s and 777 s respectively,
including harness overhead. Retail `-t2` elapsed time was 1,037 s in
the runner footer and 1,038 s in `GUESTQ-END`. Both fixed-image `-t3`
jobs also completed. These retries establish a harness timing limit
for the observed `-t1` jobs. The historical regression question and
real-hardware behaviour remain open. See
[the shutdown readings](../testing/wwusb5-usb-readings.md#35-r---windows-95-shutdown-with-a-pending-irp).

The `cmtrace/WINWDM.386` image records the CONFIG_SHUTDOWN wait choice,
the caller's deadline and physical interrupt flag (IF), registered-major
send boundaries, bounded-send wakes, and software wait timer arming and
expiry. Device, event and timer addresses identify related lines. The
clock and deadlines are labelled in milliseconds or 100 ns units.
For relative software waits up to 20 ms, each thread traces the first
timer and every 64th after it so the repeated PnP drain stays readable.

The first synchronous pass and every 65,536th pass after it have paired
entry and return markers, counted separately for each wait. Both markers
carry the pre-pass clock sample so the return marker needs no new clock
read. The sample trigger is a pass count, which still works with a
constant clock. A missing sampled return identifies a call that did not
report its return. A stall between samples can leave a complete pair as
the last marker.

The trace points are compiled under `WK_CM_TRACE`. The trace-only
commits kept the wait policy, deadlines and shutdown ordering. Verify
the image with the
existing scheduler, I/O and PnP lifetime host tests and a binary
comparison of the ordinary VMM images. Build the lifecycle test with
`WK_CM_TRACE` as well to check the shutdown markers. The ordinary
`WINWDM.386` and `W1xx.386` outputs matched the baseline for both trace
commits. Windows 95 OSR2 and retail passed the Mode 3 Start menu
shutdown with the fixed trace image.

#### Shutdown trace timing

The bounded send and shutdown wait report their caller clock samples
after the scheduler call, so writing those lines cannot extend the
relative timeouts before the scheduler sets their deadlines. The
scheduler still reports timer arms and wait passes as they happen.
A thread delay clears the wait timer trace flag when it reuses the
thread timeout. Expiry lines then correspond to traced object waits.
The trace lifecycle test checks the caller samples against the scheduler
markers and runs a timed object wait followed by a delay on the same
thread, with an expiry line expected only for the object wait.

#### Shutdown wait idling (question 670, decided)

Between scheduler passes during the shutdown wait (maintainers:
"Pause between checks"), `waitShutdown` uses `WkSchedRunUntilIdle`.
Other synchronous waits keep their existing policy. Only an empty pass
at PASSIVE_LEVEL can idle. With physical interrupts masked, the scheduler
checks the caller's saved IF, the completion flag, the deadline, and
the DPC, ready thread and due timer queues again.

##### Timer delivery during the current wait

This was the first evidence rule after the initial halt implementation.
The clock rules below superseded it after the guest reading.

The platform counts deliveries of its scheduler tick, the VMM global
timeout callback. The scheduler snapshots the counter at entry to each
idle wait. It spins until at least two callbacks have run in that wait.
After each halt returns, the scheduler snapshots the counter again with
interrupts still masked. Another halt requires a callback after that
snapshot, even if a tick woke the previous halt. The platform also
requires the tick to be re-armed and stage 2 to be running. The idle path
keeps spinning whenever the required evidence is absent.

Recent callbacks establish delivery during the wait. If interrupt
delivery stops after that evidence, one halt can still miss its wake and
block indefinitely. Neither bound can be checked until execution resumes.
In the 32-bit protected-mode platform thunk, the interrupt shadow after
`STI` reaches `HLT` (Intel 80386 Programmer's Reference Manual, STI).
The thunk restores its entry flags on wake, and the scheduler restores
the caller's interrupt state. Stage 2 closes the interrupt gate after the
wait. Both bounds still use the VMM clock. Trace builds report the first
halt and every 256th after it.

The lifecycle test drives a held registered shutdown through the
per-send and whole bounds, with enabled and masked interrupts, with no
tick deliveries, and with deliveries that stop. It checks the initial
two callbacks, the requirement for a fresh callback after a halt, and
the start of a new wait after past callbacks have stopped. It also
queues work between passes and checks that the next idle check lets it
run first. The fake clock advances on reads independently of callback
delivery. The guest readings of this rule and its successors are
recorded in [the test record](../testing/windows-95-sleep-and-shutdown.md#6-fresh-vmm-clock-evidence-during-config_shutdown).

##### Fresh clock evidence during CONFIG_SHUTDOWN

This intermediate rule was superseded by the next subsection.

Recommended option, lane decision. The guest reached its 65 s bound
with Get_System_Time advancing and no halt reported. A synchronous
WINWDM pass expires the scheduler's own timers. The platform's
delivery counter advances only when the VMM dispatcher invokes the
10 ms Set_Global_Time_Out callback. Chapter 27 of the Microsoft
Virtual Device Adaptation Guide describes both services.
[Microsoft VMM timing services](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)

Use 10 ms of progress on the existing VMM clock as evidence in the
idle wait. Take the first sample at wait entry, then sample again
under the interrupt mask before checking the queues and attempting
a halt. After a halt returns, take a new masked baseline so elapsed
time during the halt cannot qualify the next one. When the platform
refuses a halt, wait for another 10 ms before probing it again.
Restore the IRQ0 mask and periodic channel 0 status checks of the
earlier halt implementation. The VMM clock is a liveness proxy.
The PIT and PIC checks establish that the periodic wake path is
configured. A halt still depends on a later interrupt to resume.

The deadline, work and saved-IF checks gate each halt. Trace builds
report the first fallback and halt, sample subsequent attempts, and
report totals with the change in the global timeout count. Test clock
progress with no global callbacks, a stalled clock, wake time excluded
from the next interval, masked interrupts, pending work and a platform
refusal. A Windows 95 guest reading must confirm physical wake and the
whole bound.

##### Clock advance across a halt during CONFIG_SHUTDOWN

Recommended option, lane decision under question 670 (maintainers:
"Pause between checks"). This replaces the preceding rule for evidence
from a completed halt. The first halt of a wait still requires 10 ms
of fresh VMM clock progress while spinning. For every eligible halt,
the platform checks the saved IF, scheduler timeout, PIC and PIT.
After the platform probes, sample Get_System_Time with interrupts
masked immediately before the halt primitive, and sample it again
after the primitive returns with interrupts masked. At least 1 ms
of progress across the halt is evidence for the next halt after an
empty pass. A wake with no clock advance clears that evidence and
starts a new 10 ms interval. A platform refusal also clears the
evidence and starts a new interval. Each wait starts without evidence
from a previous halt.

The deadline and work checks still apply on every attempt. Trace
totals also count halts entered using the previous wake and wakes
with no clock advance. A halt can still block if interrupt delivery
stops after a proven wake.

Host tests exercise the first 10 ms, a chain starting with a 1 ms
wake, a no-advance wake followed by renewed spinning, pending work,
platform refusal and wait boundaries. Altered scheduler copies must
fail when they chain without a qualifying wake, accept a no-advance
wake, halt too early the first time, or never chain. The
[final QEMU readings](../testing/wwusb5-usb-readings.md#final-halting-wait-under-question-670)
record the wake counts, bounds and shutdown wall times.

## 4. What stays

The PnP thread's requests other than these and `runSync`'s 10 s for them, the start's system `PowerSystemWorking`, `CONFIG_REMOVE` at a shutdown or restart answered with nothing (`vxd_pnp.c`), the host PDO's power answers, the order of the pass, and every export. This record kept NT's shutdown walk and the host's 120 s wait in `hmain.c`. Record 0048 supersedes the walk with a targeted pass and keeps the caller's wait. NT 3.1 to 4.0 have no system sleep and gain none (rdc-usb-windows' question 1680). The NDIS host keeps every adapter at D0 and passes power IRPs down (question 209); with this record it is sent the sleep IRPs too and still keeps the adapter at D0, which a sleep that removed its power leaves for a reading.

## 5. How it is tested

Host tests, run by `make check`:

- `src/qa/vmm_pnplife_test.c`, through the CONFIGMG stand-in, each shutdown case in a process of its own: a standby agreed, slept children first and resumed parents first, the other devnodes' calls answered from the phase; a suspend with `PowerSystemSleeping3`; a refusal by the child, the first queried, with nothing sent to the parent and nothing to cancel, and a refusal by the parent after the child agreed, the child sent the working state; a later test queried again; `TEST_*_FAILED` after an agreed query; a test of the other kind while queried; `CONFIG_APM_UI_ALLOWED` masked; `RESUME_CRITICAL` with nothing asleep sending nothing; a query not answered in 10 s vetoing, and its late agreement followed by the working state with no further APM call; a query of two slow stacks past `runSync`'s 10 s, waited for to its end once committed; a VMM of 4.10 left `WK_CR_DEFAULT`; the shutdown pass with a root's own stack that does not answer, passed over after 10 s, the others told, that root contained (bit 2 clear, bit 10 set, read back) by `WkPnpContain`; a root whose own stack answers with a failure, contained; a root whose own stack is passed over at 10 s and answers with success at 12 s, before the containment, not contained; a root whose own stack sends its PDO D3 and holds the system IRP, not contained; a child that does not answer under a root that does, the root not contained; the pass while the PnP thread is held by a request that finishes within the 10 s, every stack told; and by one that does not, its root's whole subtree left out and contained and the rest told; the shutdown begun, from inside a pass, while an APM query waits on the first stack it queries: the query given up at its bound and sending nothing more, that stack sent no shutdown, its root, which answers its own, not contained, the older root told; the shutdown begun while the first stack of an APM query is still answering, with success, the query stopping at its checkpoint and querying no further stack; a request served inline within another, on a second root, both roots left out; the shutdown begun while a notification callback waits, every root left out and contained; a request asked for after the shutdown began answered cancelled; `CONFIG_SHUTDOWN` then `System_Exit` sending once.
- `src/qa/vmm_hio_test.c`: the timed send answered in time; not answered, the IRP freed by its late completion and `lateDone` called, nothing left allocated; a dispatch routine that waits before it returns passed over at the bound while the waiter goes on, and its thread let go after; a stack completing with `STATUS_IO_TIMEOUT` read as answered; refused at `DISPATCH_LEVEL` with nothing sent; no thread for the dispatch, `STATUS_INSUFFICIENT_RESOURCES` with nothing sent; `IRP_MJ_SHUTDOWN` to the registered device itself with a bound, and one left out by the caller's rule.
- `src/qa/vmm_irq_test.c`: after `WkIrqStop`, an interrupt is not claimed and no hosted routine is called.
- Altered copies: the late completion not freeing the IRP; the dispatch made by the waiter; the query order turned round; a refusal not cancelled; the bus master bit left on; a failed shutdown counted as answered; the served root not left out; the APM checkpoint removed; the VMM version check removed; the interrupt gate removed; each must fail a case.

The MSVC build of the images (`build_msvc.py vmm`, `host` and `w32`), `check-imports` and `make check`.

The readings are task 3.5-R. In release 1's final round: on Windows 95 OSR2 on QEMU with its APM BIOS, an APM standby and its resume with `rdcuxhci.sys` and a device, the host's log showing the calls CONFIGMG makes for them (the test, the success and the resume of section 2's assumptions, and the context, whether a wait is possible), their order and the stacks told; a shutdown and a "Restart in MS-DOS mode" with the log showing every stack told, the pass ended and the clock advancing. The maintainers' release 1 guest readings decision ([roadmap, Decided](../roadmap.md#decided)) also brings into task 3.5-R the readings of CONFIGMG's calls at a refused sleep (the veto and `*_FAILED`), suspend and critical suspend, a stack that does not answer its shutdown, and Windows 95 retail. The original reading list is in [Release 1 readings owed](../testing/release-1-readings.md). See section 5.1 for the follow-up.

### 5.1 QEMU follow-up for task 3.5-R

The forced `CMSHUT.EXE` trigger passed the same Mode 3 shutdown checks
as the Start menu on OSR2 and retail, including the bounded wait, gate
closure and containment. The earlier spinning runs used the longer
harness limit. With question 670 implemented, the final shutdown and
restart runs finished within the 600 s default. The rig keeps its
2400 s limit as a safety margin.

Both editions completed bare and hosted suspend and resume in the
follow-up rig with a 2400 s budget and ROM scenario 2 (user suspend event
`0Ah`). On the hosted runs, `CONFIG_APM 1` (`TEST_SUSPEND`) queried
both stacks at S3, stack 2 at PCI slot 6 first, then stack 1 at slot 5.
`CONFIG_APM 5` (`TEST_SUSPEND_SUCCEEDED`) put both into S3 before BIOS
state 2. After event 3, `CONFIG_APM 7` (`RESUME_SUSPEND`) returned both
to S0. The callbacks came at pass 0, thread 0 and IRQL 0. Both traces
passed all 10 checks offline after fixing the harness expressions for
state 2 and event 3. The cause of the earlier system-suspend event
`02h` result remains open in
[issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md).

The 3.2-R xHCI jobs read `rdcuxhci.sys` starting under WINWDM on Windows
95 OSR2 and retail. The 3.5-R class rig read standby and resume with
that controller driver, its root hub and a USB HID keyboard, once on
each edition in QEMU. With ROM scenario 1, `CONFIG_APM 0` queried all
three nodes at S1 and `CONFIG_APM 4` put them into S1, device first and
controller last. After BIOS state 1 and event B, `CONFIG_APM 6` returned
the controller, root hub and device to S0 in that order. The earlier
ICH9 EHCI and companion UHCI runs provide additional standby and resume
readings on both editions.

Resume with live USB input after standby remains NOT READ. No key was
sent after resume. A real hardware APM BIOS remains NOT READ. QEMU
kept running while the option ROM stood in for the BIOS. Suspend
(state 2) with a real `rdcuxhci.sys` stack remains NOT READ. The xHCI
case ran standby only, and the hosted normal suspend used WKCMPOW
test stacks. See the [job records](../testing/wwusb5-usb-readings.md#xhci).

## 6. Questions

- **410. How `CONFIG_APM` is translated** (section 3.1). (a) The whole tree at the first call of each phase, children first for the query and the sleep, parents first for the working state, a refusal vetoing with `CR_APM_VETOED` and the working state sent to those that agreed, a successful phase answered from its state, a veto not kept, each APM request committed once begun and its caller waiting for its end, one not begun in 10 s withdrawn (a test vetoed, a notification untold and the phase made good at the next request); (b) each devnode's call to its own stack alone; (c) every APM sleep vetoed while a stack is started. **Recommended: (a)**: as its proposed policy it gives the tree children before parents for a query and a sleep and parents before children for the working state, whatever order CONFIGMG calls the devnodes in, which is not read; (b) makes the order CONFIGMG's; (c) takes the sleep away. Its sequence of calls and their context are assumed; the readings for standby, veto and suspend are owed in release 1 under task 3.5-R.
- **411. The sleeping states** (section 3.2). (a) Standby `PowerSystemSleeping1`, suspend `PowerSystemSleeping3`, the function's configuration left to the BIOS and its command register and first BAR logged at the resume; (b) both `PowerSystemSleeping3`; (c) as (a), the command register and BARs written back at the resume from what the start had. **Recommended: (a)**: the two keep their order and the host's PDO maps both to D3; (c) writes a function's configuration on a guess of what the BIOS did, which a reading should settle first.
- **412. A query not answered in 10 s** (section 3.1). (a) A refusal: the sleep is vetoed, and when the late IRP completes, its stack is sent the working state from a request its completion queues, or counted for the next working state; (b) an agreement. **Recommended: (a)**: a stack that does not answer is not slept unasked, and none is left waiting for a sleep.
- **413. `RESUME_CRITICAL` with nothing asleep** (section 3.1). (a) Nothing sent; the critical suspend not carried, listed as such; (b) a sleep then the working state to every started stack; (c) the working state alone to every started stack; (d) every started stack stopped and started again. **Recommended: (a)**, not as a recovery: (b) has a driver save a controller's state after it was lost; (c) is a request a stack in the working state already takes as nothing; (d) is the recovery, but a stop can be vetoed and a restart of a hub's tree removes and finds its devices, which is a design of its own beyond release 1.
- **414. Windows 98's CONFIGMG** (section 3.1). (a) `CONFIG_APM` translated only below VMM 4.10, left `WK_CR_DEFAULT` from 4.10; (b) translated on every VMM 4.x. **Recommended: (a)**: Windows 98's CONFIGMG sends another set of subfunctions with the same numbers, and Windows 98 runs WDM drivers itself.
- **415. The shutdown pass on Windows 95** (section 3.3). (a) No further Plug and Play request from its beginning, the pass in a thread of its own, what the PnP thread is doing waited for 10 s and, if it does not end, the whole subtree of every root it has marked busy left out (the roots of an outer request and of each served inline within it; for an APM request, which stops at its next checkpoint, the root it has an IRP out to; every root for a telling of notices), each IRP dispatched from a thread of its own and waited for up to 10 s, none dispatched where no thread can be made, the pass in the caller where its thread could not be made, `CONFIG_SHUTDOWN` and `System_Exit` waiting for its end up to (N + 2) x 10 s + 5 s; (b) on the PnP thread as today, its callers waiting with no bound; (c) as today. **Recommended: (a)**: the pass begins even when the PnP thread is held, nothing outside the left-out subtree changes under it, and it ends in a known time for stacks that pend or wait; (b) hangs the exit behind a stack that never answers; (c) leaves stacks untold at the exit.
- **416. What is contained** (section 3.4). (a) In `WkStage2Exit`, interrupts masked and the interrupt gate closed, each root whose own stack has not completed its shutdown with success by then (its IRP still out, a failure, refused, not reached, a power IRP still out, or left out) and whose stack has not sent its own PDO D1 to D3 since the shutdown began, the wait before it lasting while any shutdown IRP is out up to the whole bound: bus mastering cleared and interrupts disabled in its command register, read back and logged, a root that is no PCI function logged as not contained; (b) nothing, logged; (c) as (a), also each root with any stack below it that did not answer. **Recommended: (a)**: a controller whose driver did not stop it would go on writing memory MS-DOS takes back; done after the last pass and the gate, nothing of a hosted driver sets the bits again; (c) would break a controller its driver already handed to the firmware.
- **417. NT, the host's Plug and Play lock not taken in 10 s at the shutdown** (section 3.7). (a) Left as it is for release 1: no stack told, logged; (b) the stacks told without the lock, further Plug and Play IRPs refused. **Recommended: (a)**: (b) does not keep the PDOs of an operation that goes on after a refused IRP, and doing it safely needs every operation admitted against the shutdown, a design of its own; NT does not return to MS-DOS, so its controllers are taken again by the firmware at the next start.
- **418. The hosted interrupts after the exit** (section 3.5). (a) A gate closed by `WkStage2Exit` after the shutdown's waits, with interrupts masked and before the containment, after which no hosted interrupt routine is called and nothing is claimed; (b) the interrupts disconnected at the exit; (c) as today. **Recommended: (a)**: one flag, read where every interrupt comes in, the interrupts served until the waits are over; (b) calls VPICD for each line at a moment the record cannot read; (c) runs hosted code and fills the scheduler's queue after its passes have stopped.

## 7. Order of the work

1. This record, its questions and the roadmap's lines.
2. The timed send and `WkIoShutdown` (`vxd_hio.c`), with `vmm_hio_test` cases; the interrupt gate (`vxd_irq.c`), with a `vmm_irq_test` case.
3. The shutdown's beginning, its thread, the pass and the containment (`vxd_pnp.c`), with `vmm_pnplife_test` cases.
4. `CONFIG_APM` (`vxd_pnp.c`, and the VMM version kept by `vxd_plat31.c`), with `vmm_pnplife_test` cases.
5. Altered copies, `make check`, the MSVC build and `check-imports`.
