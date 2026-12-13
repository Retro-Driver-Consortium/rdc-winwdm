# 0096. NT 3.1 hosted executive resources

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision, with independent
agreement on this record's NT 3.1 ownership, handoff and adapter design;
the section "NT 3.50" is agreed once an independent review agrees it.

The NT 3.1 WDMHOST Lite resource family covers the executive-resource rows
of the WDM 1.20 audit. Native exports keep precedence. The fallback operates
on a resource initialized by the same family on NT 3.1. The kernel's legacy
resource format and the native Lite format on later kernels are separate.

## Ownership and handoff

An x86 Lite resource has the Windows 2000 DDK's `ntddk.h` field offsets for
the owner entries, active and waiter counts, flags and spin lock. ActiveCount
counts distinct active owners. An exclusive owner occupies the first inline
entry and can recurse through any acquire form. Shared ownership records a
recursion count per thread. Ordinary shared acquisition allows a known shared
owner to recurse with a writer queued. StarveExclusive also admits a new
reader. WaitForExclusive defers even shared recursion behind a writer.

On the final release of an exclusive hold, grant every queued reader if
any wait, and reserve an exclusive grant for the first queued writer only
when no reader waits. On the final release of shared holds (no reader can
be queued then unless a writer waits ahead of it), reserve an exclusive
grant for the first queued writer. This is the native order (ReactOS
`ntoskrnl/ex/resource.c`, read for behaviour only) and the order the VMM
policy recorded in the WDM 1.20 moderate-name readings uses; an earlier
build of this family granted the writer first after an exclusive release,
which the native order does not. Conversion preserves the exclusive
owner's recursion as a share and grants all queued readers even when
writers wait. Remove each grant from the waiter count and record its
owner under the resource lock before the waiter can return. A blocked
acquisition counts as one contention across alerts. An unsuccessful try
does not count. The guest probe checks the order after both kinds of
final release; the hosted NT 3.1 family passed it (job
wwxntke-nt31-res-3, WDMHOST SHA-256
61cea67faefbb5fa6ac646ae3d4d12f8e53ddc7d7a7727a0a57b555c555dfad8, WKRES
6e96e98ee1e57982c805d37187b93efdae425ceb97f90ba4ea9c88ec1d7141d2: readers
first after the exclusive release, the writer first after the shared
release, 195 checks, 0 failed). The probe now names the two checks
apart, grant_order_exclusive_release and grant_order_shared_release;
both passed on the rebuilt host (job wwxntke-nt31-res-5, WDMHOST
873f4ba12cc89bb6cb52a2d2a1be482ba2d5a1ab12092216325c6e3bbf5b8237, WKRES
0101d332d626e1002778238f8d8c7ebab9d757b721a6e5c819c363184c9b2a3e, 195
checks, 0 failed), and again on the next host (job
wwxntke-nt31-res-6-r6, WDMHOST
c83cf3a75bd2ff4a75a9e2913cbef4ca6a13737467e79227bd84123c4256bb4f, same
WKRES, 195 checks, 0 failed) and on the host after it (job
wwxntke-nt31-res-6-r9, WDMHOST
6697637873c8d66a11922382a8cbc0bc1b7fcc7dfbd274ac1844556d9a86b85e, same
WKRES, 195 checks, 0 failed). The probe's native images carry the same
check for a native service load with a kernel debugger on NT 3.51 and
NT 4.0 (the rig's notes); that native reading has not been made, so the
native order rests on the behaviour reference above.

Release looks up the supplied owner or the current thread. Owner-pointer
transfer changes only the caller's hold, accepts a caller-tagged ID with
low bits `3`, and
combines shared recursion when the same tagged owner already has a hold.
An unknown owner cannot release or convert another owner's hold.

## Storage and kernel boundary

The pure state machine receives owner IDs plus callbacks for allocation,
free and wake. The adapter holds the resource spin lock across state changes
and loads the current thread from the running kernel. Owner-table growth
uses nonpaged pool and reserves space for waiting readers before queueing
them. Allocation failure leaves ownership and queues valid and the acquire
returns FALSE. A release or conversion needs no allocation.

Each pending acquisition has a private event on its resident kernel stack.
The two waiter pointer positions in the Lite layout are private queue links.
A signal completes a reservation under the resource lock. The waiting thread
resumes at its incoming IRQL with its APC state preserved and uses an
alertable KernelMode wait. Alerts do not withdraw its request. The adapter
reacquires the resource lock before the signaled caller returns, so the
signaler has finished referencing the wait record. Calls at DISPATCH_LEVEL
take only nonwaiting paths. The acquisition DDIs' documented caller IRQL and
normal-kernel-APC requirements still apply to hosted drivers.

Initialize, delete and reinitialize require caller-serialized lifetime.
The latter two free the owner table. WDMHOST cannot enroll a Lite resource
in the NT 3.1 kernel's legacy executive resource list. The fallback also
lacks native resource wait diagnostics and resource-owner priority boosting.

These gaps make the family class B on NT 3.1, not exact (maintainers'
decision; building the missing parts is later work). A native acquire
that has to wait does so with a timeout; each time it expires the waiter
raises the priority of the owning threads and, after repeated timeouts,
reports a possible deadlock, then waits again (ReactOS
`ntoskrnl/ex/resource.c`, read for behaviour only). The fallback waits
without a timeout, boosts no owner and reports nothing. So
`ExAcquireResourceExclusiveLite`, `ExAcquireResourceSharedLite`,
`ExAcquireSharedStarveExclusive` and `ExAcquireSharedWaitForExclusive` are
class B on NT 3.1: bound by default, with the owner priority boost and the
wait timeout and deadlock report missing. A native release that grants an
exclusive waiter wakes it with a priority boost, and a release by a thread
that holds nothing stops the system with `RESOURCE_NOT_OWNED`. The
fallback wakes every waiter without a boost and ignores a release by a
thread that holds nothing. So `ExReleaseResourceLite` and
`ExReleaseResourceForThreadLite` are class B on NT 3.1 as well, although
their grant order is the native one. The try, conversion, owner-pointer
and query names neither wait nor wake with a boost and stay exact. The
binding inventory (`xp-step13-bindings.csv`) carries the six names as
retained by default with these notes, and
[the approximate-names page](../using/approximate-apis.md) lists them.

The DDK and [WDK shared-acquisition contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exacquireresourcesharedlite),
[strict shared acquisition](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exacquiresharedwaitforexclusive),
[release for thread](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exreleaseresourceforthreadlite)
and [dispatcher waits](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kewaitforsingleobject)
define the calling boundary. ReactOS `ntoskrnl/ex/resource.c` is a behavior
reference. No implementation is taken from it.

## NT 3.50

NT 3.50 exports the Lite family with `ExReleaseResourceForThreadLite`, but
not the fastcall `ExReleaseResourceLite`, which NT 3.51 adds (the export
tables of the NT 3.50 `ntoskrnl.exe`, SHA-256
`53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58`, and the
NT 3.51 one). KMDF 1.9's `WDFLDR.SYS` imports it, so the loader was refused
there once this family became NT 3.1's alone. A resource on NT 3.50 is the
kernel's own, made by its `ExInitializeResourceLite`, so the host does not
give this family's release for it: where the kernel lacks the name and has
`ExReleaseResourceForThreadLite`, the import binds to a fastcall routine of
the host that calls the kernel's release for the current thread. The
kernel's acquire records the current thread (the processor block's current
thread, `KeGetCurrentThread`) as the owner, and its release takes the
resource and the owner as two stack arguments, so the routine is the
kernel's own release, exact. NT 3.51 and later keep their export; NT 3.1
keeps this family.

## Checks

Drive the host state machine with synthetic thread IDs and wake callbacks.
Cover recursion, all four acquire modes, barging between signal and resume,
waiter counts, contention, transfer for both kinds of owner, invalid
releases, downgrade with both types of waiter, growth and reset, and
allocation failure. Check the NT adapter's offsets at compile time. The
guest-reading lane will exercise the public imports and actual dispatcher
behavior using the companion probe plan. The NT 3.50 release is checked
against the resolver's own lines by `src/qa/nt35_release_test.py`: the
kernel's release for the current thread on NT 3.50, the kernel's export on
NT 3.51, this family on NT 3.1, and nothing where the kernel has neither.
