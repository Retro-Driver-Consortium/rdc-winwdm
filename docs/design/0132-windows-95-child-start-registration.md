# 0132 - Queue Windows 95 child START during driver registration

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed, an independent review agreeing (`AGENTS.md`, "How work is done": the blanket decision). The Windows 95 RTM replacement start has a single QEMU reading; the OSR2 replacement reading is pending, and an OSR2 stall at the first rejoin scan in the same round is not yet attributed to or cleared of this change.

## Evidence

In single QEMU readings wifi95-rtm-wpa2-wait2 and wifi95-osr2-wpa2-wait2,
CONFIGMG called START for a replacement USB function inside driver
registration. The image was already mapped. PDO START and USB
select-configuration completed and InitializeHandlerEx entered. The
hosted PnP thread then queued IFSMgr R0_OPENCREATFILE (D500h) to the
VWIN32 file worker and waited on its completion event.

| Edition | CONFIGMG START tick | File open queued tick | START withdrawal and file worker tick |
| --- | --- | --- | --- |
| RTM | 255102 | 255352 | 285102 |
| OSR2 | 173527 | 173778 | 203527 |

The synchronous START pump serviced hosted DPCs, timers and dispatcher
waits on the CONFIGMG thread. At 30 seconds it withdrew request 9 and
returned STATUS_IO_TIMEOUT to the START handler, which returned
CR_FAILURE. WINWDM logged the successful registration result, then the
native file worker served the open on a different native thread in
the same tick. Its completion DPC released the hosted PnP thread.
Initialization later succeeded and the late-start rollback stopped the
replacement stack. See [the replug readings](../testing/windows-95-native-wifi-wait2.md)
for the captured logs and hashes.

Cold attach used the existing asynchronous START with a fresh image.
In the same captures, the async queue, hosted START and a D500h open
that completed in the same tick all precede the registration-result
log (RTM debugcon.log lines 522-523, 2302-2312 and 2729; OSR2 lines
517-518, 2297-2307 and 3847). That last message follows the native call
and a VxD-presence check. Its position is therefore evidence that the
async path and the native worker can make progress before WINWDM logs
the result, with the exact native return point unmarked in those runs.

## Change

In src/kernel/vxd_pnp.c, keep the existing general checks in
canWaitForStart. For a hosted child on Windows 95, allow the synchronous
path only when driverRegistrationDepth and the immediate parent's
PublishingChildren are both zero. The publication check already has
this effect. Remove the Added and mapped-image exemptions from the
registration check. START_DEVICE can open a native file even for a
stack whose image is mapped or whose AddDevice has already run.

The check applies to the callback registered by WkPnpNewDevnode for
any Windows 95 hosted child PDO, including USB function, hub and
composite children, hosted WDM and route A NDIS stacks. It uses the
existing count of WINWDM registrations, including nested or unrelated
calls. Root starts keep their existing path selection. A synchronous START
that the queue guard described below refuses is queued as an asynchronous
START instead and CONFIGMG is told CR_SUCCESS. The Windows 3.x local
tree, the 98/Me CONFIGMG branch, NT WDMHOST and native NDIS loaders use
their existing START path selection.
OSR1 follows the same Windows 95 predicate as RTM and OSR2.

Keep the existing configuration snapshot and queue the ordinary
REQUEST_START with the node, its current StartGeneration and a NULL
Sync pointer. Return CR_SUCCESS when queued or CR_OUT_OF_MEMORY if
allocation fails. The existing worker path assembles and starts the
stack, reuses it on restart and queues normal post-start BusRelations.

## Synchronous callbacks behind a child START

The synchronous branch uses REQUEST_START_PULL for a node with an
enumerator. runSync queues and drives WkSchedPass on the native
callback thread. The hosted START can yield while waiting for a
file, but its signal wakes the native worker without switching to
it. More hosted passes did not run that worker in either replug
reading. Returning from CONFIG_START removes the wait in those
readings.

A later CONFIG_ENUMERATE for a started owner can ask for fresh
BusRelations before the child registration returns. At registration
depth one, outside a hosted pass and with no native appy call
running, runSync would queue that pull behind the START and pump
the same FIFO. The replacement's own enumerator has no started owner
until START completes. An ancestor or another started bus can make
the pull. The guard against a running native appy call excludes a
callback in that context. The replug traces show withdrawal from
START's own wait and the registration result immediately afterward.
They do not establish which follow-up callbacks CONFIGMG would
deliver after the revised START returns success. The same dependency
can arise after registration or publication returns, including when
the ordinary worker has already dispatched START and suspended it.

Count queued and in-service asynchronous START and replay requests
for Windows 95 native-tree hosted children. In the same interrupt-
disabled section that would append a synchronous request, refuse
the append with STATUS_DEVICE_BUSY if the count is nonzero. A
blocked enumeration still publishes cached children and arms the
existing timed BusRelations fallback. A CONFIG_TEST_FAILED cancellation refused by this guard is queued on
the worker because CONFIGMG does not wait for a cancellation result.
Other runSync callbacks use their existing busy handling. A lifecycle
query or removal can therefore be vetoed while a child START is
outstanding, even on another stack. The PnP thread's inline calls take their existing
path. The count follows each successfully enqueued request through
service, obsolete-generation drops and shutdown cancellation. A
child START appended after a synchronous request cannot precede it
in the FIFO. If START is dispatched later in the same pass and
yields, the synchronous caller already has its result and can return.

The worker can run START during registration or publication. The
cold-attach readings show that an ordinary pass and the native file
worker can make progress there. Other waits outside runSync, such
as the shutdown drain, still drive hosted passes. Guest verification
distinguishes a native-file wait in one of those paths from the
registration and runSync waits covered here.

## Existing asynchronous behavior

Record 0059 specifies the asynchronous path used by fresh Windows 95
child images. Record 0057 describes its failure reporting. This change
widens which STARTs use that path and retires a queued START if its
registration is refused while the node is still owned.

- CONFIGMG gets CR_SUCCESS for a queued START. If START later fails,
  finishStart marks NODE_FAILED and tries CM_PROB_FAILED_START when
  the setter is available. On RTM and OSR2 the failure is logged and
  CONFIGMG can still show a started devnode with no WDM stack.
- The registration wrapper returns the native result. If registration
  fails while the node is still owned, the CONFIGMG 4.10 or later
  devloader premark path resets it to NODE_NEW. Both that path and
  the Windows 95 path increment StartGeneration, retiring a deferred START
  first, so startIsCurrent drops a START or replay still queued for that
  registration.
  A START already dispatched can leave a hosted stack whose CONFIGMG
  registration failed. Preventing that would require coordinating or
  undoing dispatch across the native call.

Use the normal FIFO and startIsCurrent checks for generation, node
state, shutdown and owed removals. Ordinary queued START can precede
a later lifecycle request in FIFO order. STOP, committed PREREMOVE
and REMOVE keep their worker handling and retire file-readiness
deferrals as before. START before filesReady sets StartPending for
WkPnpInitComplete to queue again. Record 0021's worker-readiness
deferral and replay still handles a locked software key or WdmLevel
read.

## Verification

Update vmm_pnplife_test's loaded-image child fixture that currently
expects an FDO inside registration. Publish the child first, then
have its own registration issue START in a context that used to wait.
Require CR_SUCCESS and no AddDevice or START_DEVICE in the callback
without a scheduler pass. After draining, require one AddDevice, one
START_DEVICE and normal BusRelations. Exercise the already-added
case and require one restart without a second AddDevice. Cover
queue allocation failure and retain the fresh-image, nested
publication, root, 98/Me and synchronous withdrawal controls.

In a separate case, call a started parent's enumerator after a
loaded-image child's START acknowledgment, within registration.
Require the callback to return immediately and leave discovery for
the worker. Then drive an ordinary pass and hold the child's START
on a fixture completion event. Exercise a native synchronous
callback with START in service after registration returns. Check that
a cancellation of an earlier query reaches the stack after START.
Request START on a second, registered and stopped node outside
registration. Require CR_SUCCESS and no START_DEVICE on it while the
event is held. Release the event and require one START_DEVICE on each
stack, deferred discovery, and a later native callback that can wait
again. Cover a native registration refusal after accepting a queued
START and require the worker to drop that request. Use
the existing tests for START before Init_Complete, file-worker replay,
lifecycle handling and deferred failure reporting.

Then read replacement starts on Windows 95 RTM and OSR2 in QEMU.
Record the START callback result, the native registration return,
any refused synchronous request or other intervening native wait,
and the D500h request and completion on their respective threads.
Require CR_SUCCESS from START, registration to return without waiting
for the replacement to start, the native open to complete, and the
replacement to reach S0 and remain started past the old deadline.
Use cold attach as a control. If a wait outside runSync strands
the native open, record that wait's caller, the request and completion
ticks, and whether the native worker runs once the wait returns.
