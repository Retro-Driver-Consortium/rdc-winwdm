# 0059. Enumerate hosted children through CONFIGMG

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed.
Roadmap: none in WINWDM. The storage guest reading is task 5.3-R in
rdc-usb-function-drivers.

## 1. Evidence

On Windows 95 OSR2 the same WINWDM and storage images created a GenDisk
devnode in the xHCI fault control (split211-reg-95-osr2-fault,
run-debugcon.log lines 446 and 465). The stick run
(split211-reg-95-osr2-msc-stick, run-debugcon.log line 144) logged a
successful request without an enumerator callback. In the fault control,
storage driver registration returned at line 826, after the disk devnode
and IOS boot-complete event.
Waiting for registration to return before publishing a child can
therefore leave CONFIGMG waiting on the very child that is withheld.

The Windows 95 DDK (see provenance, NDIS), DOCS/PROGUIDE/PNP.DOC,
SHA-256 5f350a4e3bb2777155745f188fc006a0bc72d6805ea592c708fe41634a039157,
describes bus devloader registration and asynchronous reenumeration
with deferred handle validation. INC32/CONFIGMG.H, SHA-256
842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4,
defines CM_REENUMERATE_NORMAL as zero. A successful submission does
not establish that CONFIG_ENUMERATE was delivered.

In the Windows 95 OSR2 trace w95-trace4, the storage
driver's START callback ran inside its own driver registration, with
the hub's registration still active. The callback waited 30 seconds
and failed. Both registrations then returned. The storage image load
finished, START_DEVICE succeeded late and WINWDM stopped the stack
(run-debugcon.log lines 157-189, 269-281 and 306-307).

## 2. Publication protocol

On the CONFIGMG backend, register the enumerator before registering the
driver. Log an enumerator refusal and continue driver registration so a
leaf stack can still start. CONFIGMG owns the installed enumerator.
WINWDM clears its local registration flag on removal. A new hosted
lifetime can therefore call Register_Enumerator again even if CONFIGMG
returns the same devnode handle. A refusal is tolerated as above.
With image files available and outside a scheduler pass or native
appy call, CONFIG_START waits up to 30 seconds for hosted startup and
reports the result. A timeout or failed hosted start returns CONFIGMG
failure because the stack cannot serve as a started device. A start
that completes after the timeout is unwound with STOP_DEVICE down the
started subtree, without a preceding QUERY_STOP_DEVICE. The host model
checks this rollback. If files are unavailable
or waiting would reenter the scheduler, defer startup as before.
A terminal synchronous start failure marks the node failed and returns the
failure to CONFIGMG. Deferred failures use record 0057's problem reporting,
including failures to requeue at Init_Complete. An initial deferred queue
allocation failure returns CR_OUT_OF_MEMORY to CONFIGMG. A start deferred
for the native file worker follows the replay rules of record 0021.
The
in-process tree keeps deferred start and immediate reenumeration from
the PnP worker.

The trace supports a registration-depth heuristic. Count active
Register_Device_Driver calls and defer START at depth two or greater,
acknowledging it before the worker loads the image. At that depth an enum
callback can publish existing children without pulling BusRelations.
This leaves both registrations able to return, then the worker queries
BusRelations and uses the ordinary appy request when children are owed.
On Windows 95 RTM through OSR2.x (VMM versions 4.00 through 4.09),
queue START during child publication or during child registration when
the function driver image still needs loading.
The count covers registrations only. Reentry from other CONFIGMG calls
and other synchronous notifications has no proof from this trace.
At depth one the root hub completes synchronous START during its own
registration (w95-trace4, run-debugcon.log lines 107-126). The image was
already loaded. The path keeps its synchronous wait; a depth-one START
requiring a fresh image load is still owed a guest reading.

CONFIGMG may deliver CONFIG_ENUMERATE after START. The callback asks
the PnP worker for BusRelations and publishes the resulting child
devnodes. Check the owner's native
handle and started state again after the wait. A callback that cannot
wait can publish the children already discovered. The callback does
not send a second reenumeration to publish its own results. Driver
registration may still be active while the callback creates the children.
After synchronous START, allow 250 ms for the native callback. If no
pull completes with all children published, the worker requests
BusRelations and schedules ordinary reenumeration through the existing
appy slot when a child devnode is still owed. If Create_DevNode refuses
a child during a successful pull and no retries are already owed, arm the
same deadline if one is not pending. The fallback can then owe ordinary
publication. A handle still owned by a child pending native removal waits
for the removal and its refresh. Stop and removal cancel
the pending discovery. An inline appy callback can publish children
from the worker's answer without waiting on the worker again. The
callback arms the volatile discovery deadline before setting the volatile
due flag and waking the worker. The worker clears the due flag before
scanning and sets it again for a future deadline. Registration depth is
also volatile across callbacks. On the cooperative scheduler these
volatile fields carry the deadline and wakeup between the callback and the
worker. The existing handle and started-state checks govern publication
against the saved owner.

A later CONFIG_ENUMERATE on an already-started bus may have no discovery
fallback armed. If its pull times out and completes late with only new
children, it leaves them pending without owing a publication request.
A later enumeration or non-pull BusRelations pass can recover them.

A non-pull BusRelations pass can use the same appy slot whenever a
child is pending and no attempt is owed, even if the child set did not
change. This includes a later pass after the previous budget is spent.
Each cycle allows three ordinary requests, one second apart, while
publication is owed, including when the service accepts a request. A
separate callback can retire the debt by creating the children before
the retry.
Preserve the ordering of native removals and their refresh, and
discard stale work on removal.

## 3. Readings

Model CONFIGMG delivering enumeration after a successful start while
driver registration waits for the child. Model ordinary reenumeration
delivered after appy time or inline in the appy callback. Withhold the
post-START callback to check fallback discovery and count ordinary
requests when CONFIGMG accepts without delivery. Also cover enumerator
refusal for a leaf, early and late children, and a stopped or removed
owner or disappearing child. Reenter driver registration for a child
from the parent's registration and check that the nested START returns
before the child's stack starts, then publishes through ordinary appy
reenumeration.
Read Windows 95 OSR2 with the default IDE CD-ROM and the shipping shim. This reading qualifies WINWDM for a later release (roadmap question 574).
Require the disk devnode, IOS attachment, drive letter, read and write
compares, and pull and replug. Use the diagnostic image to check callback
order and driver registration return. The Windows 95 OSR2 stick reading
with nested START deferral must show that both registrations return and
that the deferred START leads to an ordinary enumeration callback.
The depth-one late-insertion image (`msc-depth1`) passed its data on
OSR2 and retail; its rig evaluator's marker sequence does not match
the dev path. The maintainers decided to retire that evaluator case:
the registration trace `stor-trace-s1` covers it
([Windows 95 USB readings](../testing/w95usb-readings.md)).
