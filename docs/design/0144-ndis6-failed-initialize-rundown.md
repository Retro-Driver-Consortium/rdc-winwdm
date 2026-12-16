# 0144 - NDIS 6 timer and work-item rundown after failed initialize

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed (independent design review, with conditions that the implementation meets). Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## Observed failure

On Windows Me with the QEMU MT7612U model, the official NETR28U.SYS
5.01.29.0 (SHA-256
ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6)
returned 0xc0000001 from MiniportInitializeEx. At endInitialize one
adapter reference belonged to the initialize call and two belonged to
adapter timer objects. There were zero adapter-owned work items.
HaltHandlerEx was never called. The layer waited for the timer references
and native NDIS never received the initialize failure.

The local proof manifest SHA-256 is
cab49e3639bcead05be44c867d85b3659ec6ad4626e571490b3209ea09f51476.
Its b3 debug trace SHA-256 is
02fe3c22fad2eebb073ae2e0d48bffccfe9ffad6b53151254a2d112ac2ecc60c.

## Previous code and provider contract

[Record 0085](0085-ndis-620-miniports.md) section 3.4 keeps image timer
and work callbacks available through a successful initialize's later
HaltHandlerEx and closes admission when that handler returns. Section
3.8 specifies timer delivery at DISPATCH_LEVEL, work delivery on a
passive queue, and pinning through the last delivery. In
src/ndis/wkn6core.c, endInitialize and freeAdapter previously dropped the
caller's reference before waiting for the remaining references. On the
failed initialize path they did not close timer/work admission or retire
those objects. In src/ndis/wkn6nbl.c, the timer/work allocation routines
previously checked driver closing when publishing. An adapter-owned object holds an
adapter reference until disposal. The existing driver
drain selects objects allocated against the driver handle.

Previously timerFired and runWork could dispose an object after the image
callback returns, from the layer's delivery routine. WK6_KERNEL now separates delivery from its completion notification.
The provider gives that notification after its last access to the lower
object. In src/ndis/wkn6sys.c, the route's arm reference spans the DPC and,
on 9x, transfer to the native NDIS timer's event-time queue. Cancellation
tries both the kernel timer and the 9x queue. A false return can leave a
delivery outstanding. The route's work items run on the delayed
executive queue. The 9x build uses its own SYS_ITEM record. The route A
timer and work wrappers are in src/ndis/wkn6routea.c. These are lower
provider lifetime rules. They do not implement the adapter-to-driver
ownership handoff below.

## Failed-start rundown

Use this path at PASSIVE_LEVEL when the shared lower initialize fails
before the image has a usable halt context, including a vendor failure
and a success without registration attributes. Preserve existing status
selection, including conversion of an illegal pending return to failure.
A vendor that returned failure gets no HaltHandlerEx call. The existing
halt sequence still applies if the image initialized and a later
validation or restart fails. Driver-owned objects and objects of other
adapters keep their lifetimes.

1. Under Wk6Lock, close timer/work admission for this start and claim
   the adapter's published timer and work handles by unlinking and
   marking them closing in the same lock hold. The rundown must also
   account for objects already unlinked by a concurrent free whose
   retirement is still pending. Keep them visible to the ownership
   accounting until they relinquish their adapter hold. Public free and
   rundown share one withdrawal and one final-disposal claim per object.
   Closing, owner changes and callback admission use this same lock.
2. Acquire a start-specific owner hold when beginning allocation.
   Recheck the same start and its admission gate under Wk6Lock in the
   same critical section as publication. An allocation that loses the
   race frees its unpublished lower object and drops its hold. Timer
   rearm, periodic rearm and work queue reservation use the same gate
   under the same lock. This includes attempts from a callback admitted
   before close. A losing set returns FALSE and a losing queue request
   has no effect. A reservation made before close pins the object
   through the unlocked lower call and is accounted for as outstanding.
3. Clear the timer's wanted state before cancelling, and let the single
   timer updater reconcile any lower set or cancel already in progress.
   Cancel the outstanding lower arm with Wk6Lock released. An unarmed
   timer is idle when it has no queued delivery, executing lower
   delivery, admitted image callback, updater or waiter. A timer that
   was armed reaches idle only after cancellation proves removal or the
   delivery is accounted for through completion. A false cancel, a
   dequeued delivery or an unfinished lower set cannot establish idle.
   A work item is idle only when it has no queue reservation, queued
   delivery or running callback. There is no lower work cancel in
   WK6_KERNEL.
4. Dispose idle objects once outside the lock and drop their adapter
   holds. An admitted callback retains its adapter hold through the
   image call and the last adapter access in its epilogue. After the
   gate closes, any remaining delivery must skip the image. After the
   cancellation decision (or reconciliation of a reserved lower
   operation), transfer a still-pending object's hold under Wk6Lock:
   acquire a driver hold before dropping its adapter hold, clear the
   adapter pointer and signal the adapter reference change. Take the
   driver hold from the still-live adapter ownership, including when
   driver admission is closed. An admitted callback delays this
   transfer until it has left the image and its adapter epilogue is
   done. A detached delivery, updater or waiter must use only the
   retired record and its provider, with no access to adapter state.
   Keep any lower provider storage and device or image hold needed by
   the outstanding operation until it retires.
5. The last delivery or operation marks the record ready for disposal
   under Wk6Lock and hands it to a layer-owned passive finalizer. The
   provider must establish that its delivery no longer uses the lower
   object before the finalizer frees it. The finalizer runs outside the
   image callback and the object's own timer DPC or work routine. It
   frees lower resources and the layer object, then gives back the
   retained driver hold. Reserve the finalization storage before any
   operation can require it. Failed initialize waits for admitted
   callbacks and the remaining adapter holds only. It must be able to
   return while a detached delivery or finalizer is queued behind it
   on the same worker.
6. Keep the initialize caller's reference while waiting for the other
   references to drain to the caller's one reference. Prevent new
   adapter references on the retired miniport handle while draining.
   Release hardware and per-start resources after the relevant callback
   and reference drain. For a preserved PnP device, keep Lower set
   through cleanup to prevent another start from using it early. Clear
   per-start state as endInitialize does from Lower onward, including
   adapter callback context, object links and the admission gate, and
   reinitialize its state machine. Preserve the persistent AddDevice
   context and device identity. The context is image-owned and opaque.
   An image that kept per-start handles in it must clear them during its
   own failed-start cleanup before it reuses that context. The layer
   must carry no old start's pointers or callbacks into the next start.
   Release the caller's reference only at the end of rundown, before
   returning the selected status or destroying the non-PnP record.

Use Wk6Lock for object state and lists. Call lower set, queue, cancel
and free and run blocking waits outside Wk6Lock. The layer never takes
a provider lock while holding the core lock. A provider must release any
lock that the core might acquire through another path before calling
into the core. Timer DPCs do only dispatch-safe state changes,
notification and handoff. They never wait or run the passive finalizer.
The WDK 7.1 inc/ddk/ndis.h declarations for NdisCancelTimerObject,
NdisFreeTimerObject and NdisFreeIoWorkItem distinguish the public
dispatch-level limits and the periodic-cancel exception. They do not
specify the layer's lower-provider disposal point. The failed-start
path must not invoke the public periodic cancel's synchronous wait.

## Checks

- Drive the actual registered lower initialize with a fake miniport
  that allocates two idle timers and returns 0xc0000001. A parent
  process with a bounded watchdog must catch the old wait without
  hanging the suite. Assert the original status, no vendor halt, one
  free per object, and a successful next start of the same device.
  Repeat failure and start on the same AddDevice context and verify
  driver-owned objects and a second adapter still work.
- Race close with timer allocation and lower set, work publication and
  lower queue, public free, and an admitted callback that tries to
  allocate, rearm and queue after close. Cover never-armed, successfully
  cancelled and already-dequeued timers, a 9x event-time delivery, an
  active periodic cancel waiter, and queued work behind initialize.
  Deliver a skipped timer from the DPC and assert it schedules retirement
  without freeing in the DPC. Assert exactly-once release of adapter,
  driver and provider holds, finalization after the lower delivery,
  and that both provider calls and waits occur without Wk6Lock.
  Assert PASSIVE_LEVEL for the rundown and finalizer and no waits from
  DPC or while holding the lock. Exercise these paths through the shared
  core and the affected route provider fixtures.
- On the Me QEMU MT7612U model, reproduce the pre-firmware failure and
  observe native lower initialize return the vendor's status. Repeat
  with working firmware to observe a successful initialize and the
  normal halt path. Exercise the shared path on 98 SE with the same
  model. Record the image and trace hashes for each emulator reading.
