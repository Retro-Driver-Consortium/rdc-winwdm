# 0134 - Route B tagged allocation reserve capacity

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed (maintainers). Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## What changes

Try a 4 MiB nonpaged reserve for Route B on the 98 family at
PASSIVE_LEVEL (maintainers). If the pool allocation is refused, try
2 MiB, then 1 MiB. Record the size actually obtained and use it for
bounds and coalescing. NDIS.VXD remains the first source
for tagged allocations. The reserve uses first fit, and the paired
free routes by address. The allocator raises to DISPATCH_LEVEL on the
single processor, uses 8-byte headers and alignment, and releases the reserve at a completed
stop once all its blocks are back. It requests seven extra bytes from the
nonpaged pool to align the usable base and keep the original pool address
for release. It remembers a failed creation until stop completes. If any
blocks are still out, stop returns pending and keeps the reserve available
for their paired frees. After both native and reserve allocation fail,
clear the caller's output pointer.

## What the reading found

Two Windows Me emulator readings show one 512 KiB tagged allocation served
by the reserve before repeated native and reserve refusals for the same
size at DISPATCH_LEVEL. The first block is still live when the second
request fails. Two such payloads need 1 MiB plus two 8-byte headers even
with no other live allocations. The 1 MiB fallback holds only one
512 KiB payload at a time. The vendor's call site is in its local
arena allocator. The readings give a lower bound of two live chunks.
The agreed 4 MiB reserve fits at least four such payloads with room for
smaller allocations. Peak demand in a successful scan remains to be
measured.

## How it is tested

Force native refusal at DISPATCH_LEVEL with a small reserve block live.
Check four distinct writable 512 KiB blocks, first-fit reuse after an
out-of-order free, and coalescing after the last free. Refuse the 4 MiB
and 2 MiB pool requests in turn and verify the fallback capacities
and release at stop. Refuse all three requests and verify that repeated
allocations do not retry them until after stop and restart. Check that
stop stays pending with a live reserve block and completes after its
paired free. Supply a pool address offset by four bytes and check the
payload alignment and the original address on release. Check that a
combined native and reserve refusal clears the caller's output. Keep
the existing native allocation and free checks.

Read the candidate on Windows Me with the existing WKN6R and door traces.
Compare 512 KiB refusals and frees, Native 802.11 scan confirmation, BSS
enumeration and the legacy BSSID list. If the guest still fails, repeat
with the model trace to locate command 80h and the received scan frames.

## Amendment: large ordinary allocations on Route B

**Amendment status:** proposed. An independent review agreed only with changes.
No code has been written for this amendment. Whether a fallback is needed
at all waits for a reading of native pool behaviour.

Open points:

- Choose a cached arena or per-allocation VMM pages. Define routing alongside
  the existing reserve, a system-memory budget, simultaneous allocation
  bounds, and fallback and failure behaviour.
- Define unload pinning and drain, an allocation-free DPC queue, record states
  and lock boundaries for VMM calls, invalid free handling, and bounded retry
  and quarantine.
- Require a contiguous, globally mapped range and verified PTEs and MDL PFNs
  before publication. Account for MDL storage and rollback, and correct the
  MDL size and unaligned-range bounds.
- Test concurrent acquisition and release, free failures, deregistration and
  reload, both reserves under pressure, and a reproducible native baseline.
  Read the MDL and SG/DMA paths with the physical miniport on 98 SE and Me.

The pinned Windows 7 x86 Archer T2UB Nano miniport (SHA-256
`2939cea2d2041c9b82fbe34463ecd061a9a828609363ac2f097f31b85cd891d0`)
loads lengths 0x81D570 at RVA 0x251D6 and 0x139BF50 at RVA 0xBB49F.
Both pass through the wrapper at 0x23534 and the
`NdisAllocateMemoryWithTagPriority` import at 0x2358B. Direct call paths
reach both from the registered `MiniportInitializeEx` at 0x3014A. That
callback enters at PASSIVE_LEVEL by contract. The import itself is legal
through DISPATCH_LEVEL (WDK 7.1 `ndis.h`). Static call paths give the
initialization context but do not measure the current IRQL at the 98 SE
or Me import site. The image also imports `NdisFreeMemory` and the NDIS 6
MDL and NBL APIs. The existing layer builds an NT MDL through
`IoAllocateMdl` and `MmBuildMdlForNonPagedPool` and presents native NDIS
buffers only at its lower boundary.

Keep `ExAllocatePoolWithTag(NonPagedPool, ...)` as the first attempt for
`NdisAllocateMemoryWithTagPriority` on 98 SE and Me. After a miss, the
candidate is one cached, globally mapped, resident virtual range, with
no physical contiguity requirement. Limit requests to 1 through 24 MiB
and charge page-rounded allocations against a shared 32 MiB limit,
including in-progress acquisitions and releases. The tagged reserve
above serves a different allocation entry. Shared memory and DMA keep
their native paths.

The Windows 98 DDK `inc/win98/VMM.H` defines `PG_SYS`, `PAGEFIXED` and
`PAGEMAPGLOBAL`. The existing `WkW120PageAllocate` bridge is a one-page
allocation with physical-placement arguments. The contiguous allocator in
`wkw120mem.c` shows how to verify the original cached mapping using
`_CopyPageTable`, and refuses both allocation and release above APC_LEVEL.
Record 0109 documents the blocking memory-manager mutex in `_PageFree`
and why the NTKERN IRQL byte cannot make that service safe in a DPC.
Consequently neither existing interface qualifies for inline physical
release at DISPATCH_LEVEL.

A candidate bridge would acquire at PASSIVE_LEVEL after detecting both
page services and the PTE reader. It would validate alignment, span and
the present, writable, supervisor, write-back PTEs before publishing the
address. Qualify native MDL construction over the resulting addresses,
including unaligned subranges, by comparing the MDL's PFNs with the
verified PTEs. A 24 MiB page-aligned block on x86 takes 6144 PFN entries,
which fit with the header in the DDK's signed MDL size. If the native
builder cannot describe the pages, the Route B NDIS MDL path needs a
verified PFN builder before publication. The guest must exercise any
native WDM MDL consumer of these addresses as well.

The paired `NdisFreeMemory` would consume only the exact returned address,
once, under the route lock. The caller could relinquish at DISPATCH_LEVEL
while resident; physical release would run later at PASSIVE_LEVEL in
resident code whose lifetime is covered by the outstanding record.
Retain handles and charges through failed rollback or release, queue
handoff and retry. Keep ownership through failed initialize, cancellation,
halt and late frees, and keep any needed code and state live until the
last release finishes. For a native address, forward the original
address, length and flags. If a guest observes these large allocations
above PASSIVE_LEVEL, prepare resident backing before vendor initialize
and allow high-IRQL allocation only from already prepared capacity.

Check both request sizes in isolation and together through the resolver,
native success and original free arguments, charged limits, missing
services, acquisition and rollback failures, wrong IRQL, DPC access and
free, and late release after halt. Record baseline failures before
testing an implementation. On 98 SE and Me, run the device-free probe
with native pool controls and repeat with the candidate under the same
pressure. Log actual IRQL at allocation and free. The probe qualifies the
allocator and MDL path. The physical miniport requires a separate reading.


## Amendment: 98 Second Edition large nonpaged blocks from VMM pages

**Amendment status:** agreed by independent review (DeepSeek Flash: a design
round and five code rounds agreed with changes, all taken; the final round
agreed). The maintainers directed the Route B hang fix for this release.

### Observed failure

In the Windows 98 Second Edition Route B emulator reading with the
Windows 7 MT7612U miniport, the first vendor
`NdisAllocateMemoryWithTag` is followed by a request for 4 MiB plus seven
bytes of nonpaged pool. In the source, `sys9xAllocateMemoryWithTag` calls
`sys9xReserveMake` to make this request on its first PASSIVE_LEVEL call.
In the trace, NTKERN services the request with a
`_PageReserve(PR_SYSTEM, ...)` and a descending sweep of single-page
`_PageCommitContig` calls with `PC_WRITEABLE | PC_USER` and a 4 GiB
exclusive physical limit. The NTKERN callers are `c02734e8` and
`c0273764`, respectively.

- `ev-diag4/raw-debugcon-b3.log`, lines 1697-1698, records the fixed
  openhci common-buffer allocation with `PG_SYS` and
  `PAGEFIXED | PAGEUSEALIGN` in `WKPGT 0000041f`. Its linear page
  is `d3729000`, backed by frame `0x0f890`. The completed control
  transfer in `WKUSBT 00000008` still uses that frame.
- In the same log, lines 1782-1793 record the `0x401`-page reserve in
  `WKPGT 00000421` and the sweep crossing the frame. The commit returns
  go from `0x0f891000` to `0x0f88f000`. Lines 2252-2253 in
  `WKUSBT 00000009` show the same linear TD address now backed by
  frame `0x0f024` and the referenced bytes cleared.
  `ev-diag2/raw-debugcon-b3.log`, lines 640, 687-688 and 741-742, shows
  the corresponding change from frame `0x0f890` to `0x0f021`.
- In `ev-diag4/raw-debugcon-b3.log`, `WKUSBT 00000009` at line 2274
  shows TailP become `0x07260000`. In `ev-diag4/raw-usb-b3.log`,
  lines 354-359 show the controller following the old TD physical
  address, seeing a zero-length setup TD and reporting a stall.

The mapping and byte changes are observed. The openhci failure is
consistent with a NULL TD popped from the cleared page and a TailP read
from linear `0x20`. The VMM instruction path that remaps a fixed page
during the NTKERN sweep remains unproven. An earlier `0x404`-page
sweep in `ev-diag4/raw-debugcon-b3.log`, `WKPGT 00000016` at line
426, occurs at miniport initialization before the observed USB traffic.
The trace identifies the NTKERN callers. Static import and call-site
inspection does not establish whether the request came through a vendor
NDIS allocation, a vendor kernel import, or a KMDF call.

### Allocation and release

At route start, qualify Windows 98 Second Edition by VMM version 4.10
and OS VersionNumber 4.10.2222, using the cold route's
`Wk9xQueryVersion` reader and edition checks. Windows 98 First Edition
(4.10.1998), Me (4.90) and NT retain their allocation paths. The VMM
version check skips registry access on Me. On VMM 4.10 one
`VersionNumber` read distinguishes First Edition and Second Edition.
`wkn6load9x.c`'s `DriverEntry` requires a successful `WkN6SysStart`
before it reaches `bindImage`. `WkN6SysStart` sets the edition
predicate through `sys9xPagesStart`, so the binder and the allocator
use the same result.

On 98 SE, route requests of at least one page made at PASSIVE_LEVEL
for the four nonpaged base pool types to a resident, cached, contiguous
virtual range. The Windows 2000 DDK `wdm.h` defines `POOL_TYPE`:
`NonPagedPool` (0), `NonPagedPoolMustSucceed` (2),
`NonPagedPoolCacheAligned` (4) and `NonPagedPoolCacheAlignedMustS` (6).
Odd values and values of 8 or more remain native. Round the length
to a page count after checking for overflow. Call
`_PageAllocate(nPages, PG_SYS, 0, 0, 0, 0, NULL, PAGEFIXED)`.
The frames may be discontiguous. The Windows 98 DDK `VMM.H`,
`VMM.INC` and `VXDWRAPS.H` define the service and flags. Use the
original global system mapping and check every PTE with
`_CopyPageTable` for a present, writable mapping with PWT, PCD and PS/PAT
clear. Ignore U/S, accessed, dirty and VMM available bits. The Windows
98 SE `ev-diag2/raw-debugcon-b3.log` endpoint-reference entries at lines
687 and 688 report `pte=0f890267` for an openhci `PG_SYS | PAGEFIXED` page,
with U/S set. The `wkw120mem.c` test applies to pages explicitly committed
by the supplement. In the `ev-se-pre/raw-debugcon-b3.log` reading,
`MiniportInitializeEx` returned `STATUS_INSUFFICIENT_RESOURCES` at line 402
with the earlier U/S check. Check alignment and the full address span
before publication. The WKN51 probe has no suitable allocator operation.
The supplement's handle-returning page wrapper is a one-page
physical-placement interface. Use small NASM wrappers in the WKN6R
build, as `wkn95vmm.asm` does for the Windows 95 route, with the
`_PageAllocate` handle and linear return from `wkw120vxd.asm`.
Every wrapper saves EBP, EBX, ESI and EDI for its cdecl caller.
The Windows 98 DDK `VMM.INC` lists `_RegOpenKey`, `_RegCloseKey`
and `_RegQueryValueEx` at lines 1563, 1564 and 1572. Their VMM
service numbers are 00010148h, 00010149h and 00010151h, as in
`src/kernel/vxd_plat.asm` and `src/kernel/wkw120vxd.asm`.

Charge each allocation at its page-rounded size against a 64 MiB
limit, including the reserve, in-flight acquisitions, and queued or
in-flight releases. Drop the charge only after the acquisition fails
without a handle or VMM confirms release. Reject requests that would
exceed the limit and fail a routed request if VMM cannot supply a
valid mapping. Retrying either failure in NTKERN would restore the
sweep associated with the hang.

Before calling VMM, obtain a small native nonpaged record for the
address and handle. On the 98 family's single processor, raise to
DISPATCH_LEVEL to change the records and charges. A paired free
identifies the exact base and queues it for release. Reject an
interior address and a repeat free of a tracked routed base, counting
and logging the first of each kind per allocation. A pending record for
a published allocation retains its base.

The free path allocates no memory. Drain deferred releases at the next
PASSIVE_LEVEL allocation or free through the routed entry points and
at stop. Save and clear the base under the list lock, then call
`_PageFree(handle, 0)` outside the lock at PASSIVE_LEVEL because it can
block on the memory-manager mutex (record 0109). On success, VMM can
make the base available to a new owner before the call returns. The
drain drops the charge and discards the record. Only on failure does
the drain restore the saved base, since VMM kept the pages and no new
owner could have received that base. The record returns to pending at
the end of the drain pass for a later retry by handle.

Retired-base tombstones were removed because native pool or NDIS.VXD
allocations can reuse those bases and a stale match would swallow a
legitimate free. After successful release, an unmatched vendor double
free reaches the original native free routine as it would without
this amendment.

An acquisition that fails PTE, alignment or address-span validation
is never published. Its pending record has no base and retains its
handle and charge. The allocation calls the PASSIVE_LEVEL drain
before returning failure. The next PASSIVE_LEVEL drain that can run
attempts release by handle and drops the charge only on VMM success.

Check the removal listener before releasing the reserve or closing
routed allocation. A busy listener leaves the reserve, packet and
buffer pools, and work device available. Once the listener is clear
and no reserve blocks are checked out, stop detaches the reserve and
resets its state before the drain. If release fails, its handle and
charge remain pending. Other live or in-flight pages can also keep stop
pending after detachment. While stop is pending, the packet and buffer
pools, work device and routed allocation remain available. The next
PASSIVE_LEVEL tagged allocation can retry pending releases and recreate
the reserve within the cap. Page-sized priority allocations can still
use VMM. After the final drain succeeds, close routed allocation,
free the pools and drop the glue's work-device pointer. The pool
create and free calls are native NDIS
imports (see `scripts/imports/wkn6r.sys.allow`), so those frees do not
release routed pages. The loader can then release the image, lease and
work device. Start allows routed allocations and preserves outstanding
accounting. It clears the free diagnostics only with no records,
acquisition, charge or active drain.

On 98 SE, `NdisAllocateMemoryWithTag` calls `sys9xReserveMake`,
then tries the native NDIS.VXD locked heap (`HeapAllocateEx`) for
the requested block. It takes a block from the reserve only if
NDIS.VXD refuses. `NdisFreeMemory` first uses `sys9xReserveGive`
to return reserve blocks to the reserve, then checks for routed
`NdisAllocateMemoryWithTagPriority` blocks to free through the VMM
path. It forwards all other addresses to NDIS.VXD with the original
length and flags.

The trace implicates the reserve's NTKERN backing allocation. The
reserve tries 4 MiB, then 2 MiB, then 1 MiB from VMM on 98 SE,
preserving its usable capacity and block accounting.
`sys9xAllocatePages` refuses a misaligned VMM base. The
reserve's alignment recheck is a defensive guard that the host tests
cannot reach because the allocator refuses the base first. Other hosts
retain the original pool allocation with its seven-byte alignment allowance.
The reserve records which allocator supplied its backing and uses
the matching release path. If queuing a VMM-backed reserve misses
its record, report the lost record once and retain its charge
against the cap. Stop stays pending with that charge outstanding.

Under the NT contract, `NdisAllocateMemoryWithTag`,
`NdisAllocateMemoryWithTagPriority` and
`ExAllocatePoolWithTag(NonPagedPool)` give no physical contiguity
guarantee. DMA shared memory on this route comes through
`NdisMAllocateSharedMemory` and `hw9xAllocateShared`, unchanged.
The route's NDIS buffer construction (`IoAllocateMdl` and
`MmBuildMdlForNonPagedPool`), the vendor's own MDLs and KMDF transfer
buffers can describe routed addresses. `MmBuildMdlForNonPagedPool`
reads the PFN for each page of the virtual span.

Remaining NTKERN large-allocation exposure on 98 SE: DISPATCH_LEVEL
requests, the loader's image allocation, and pool or contiguous
allocations not imported as `ExAllocatePool`/`ExAllocatePoolWithTag`
(including KMDF's). The earlier `0x404`-page sweep at miniport
initialization is not attributed; if a later 98 SE reading shows a
sweep crossing a fixed openhci frame, its caller is routed the same
way. A routed block the vendor never frees keeps the route loaded.

### Entry points

- Route the reserve backing and the WKN6R kernel allocator used by
  `NdisAllocateMemoryWithTagPriority`. Route paired frees by address.
  Out-of-scope lengths, pool types and allocation IRQLs, and frees
  of native addresses, use the original native calls and arguments.
- Extend the route's `WkN6RLocal` kernel resolver with 98 SE entries
  for `ExAllocatePool`, `ExAllocatePoolWithTag`, `ExFreePool` and
  `ExFreePoolWithTag`. Keep these in the conditional table so that the
  companion still binds the original imports for native forwarding,
  including the free tag. The vendor unload callback and any pending
  withdrawal run with the image and its native targets still mapped.
  `stopLoader` frees the image before `closeLease` clears those targets.
  Add a quota allocation
  wrapper only if a target imports it. The cold KMDF provider's leased
  `ExAllocatePoolWithTag` for WDF01000 itself and large allocations by
  other drivers remain outside the route's resolver.
- `objdump -p` on the staged `NETR28U.SYS` (SHA-256
  `ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`)
  shows `ExAllocatePoolWithTag` and `ExFreePoolWithTag`. It also
  imports both NDIS tagged allocation entries, `NdisFreeMemory` and
  `MmBuildMdlForNonPagedPool`. It has no `NdisMAllocateSharedMemory`
  import.
  The 98 SE Intel 4965 `NETW5V32.SYS` (SHA-256
  `b76abb2ad78ce68d30f0f08563b0593d658298cdcf1b138b6e9fb0d64cbcc3c2`)
  imports none of the kernel pool names listed above. It imports
  `NdisAllocateMemoryWithTag`, `NdisFreeMemory` and
  `NdisMAllocateSharedMemory`. Neither image imports
  `NdisGetPhysicalAddressLow` or a pool quota allocator.

### Checks and guest readings

Extend the Route B host suites to check page-sized and larger requests
for all four nonpaged base types at PASSIVE_LEVEL, native sub-page,
odd, out-of-range and above-PASSIVE requests, Me and First Edition
routing, and native forwarding through the import resolver. Check
exact and interior frees and count the first repeat while a record is
pending. In `src/qa/wkn6sys9x_test.c`, `exerciseSePages` checks
interior and repeat frees after a failed release. It calls
`exerciseReleaseReuse` through the yielding release mock to check
reuse by a routed allocation with a distinct VMM handle and by a
native NDIS allocation before the successful release returns.
Check deferred release at a later PASSIVE_LEVEL call and at stop.
Check that a stop with a busy listener leaves the
pools, work device, reserve and page allocation usable. Check that a
live routed block keeps stop pending and that a failed reserve release
leaves native tagged allocation, reserve fallback and routed page
allocation usable. Check that start preserves
diagnostics and charge while allowing allocation, and clears the
diagnostics after the records and charge are gone. Mock allocation
failures. `exerciseSePages` checks that PTE and alignment validation
failures return no block and release by handle. When release of a
PTE-rejected acquisition also fails, the test checks that the charge
persists across failed drains until VMM confirms release.

`exerciseSePages` and `exerciseStopWithFailedReserveRelease` check
native tagged allocation, reserve fallback and matching
`NdisFreeMemory` paths on 98 SE. `exerciseSePages` covers each
reserve size, and `exerciseReserve` checks reserve block reuse and
that reserve frees stay in the reserve. Check the page-rounded cap
during acquisition and release, including exhaustion without an
NTKERN retry. Exercise first reserve
creation at PASSIVE_LEVEL with a fake that tracks raises and lowers,
and show that a first call at DISPATCH_LEVEL makes no reserve. Check
that reserve release follows its recorded backing, that a missing
reserve record is reported once and its bytes remain charged against
the cap. Check that the default fake PTE matches the guest's low
bits (`0x267`), that U/S, accessed, dirty and available bits are ignored,
and that missing present or writable bits and set PWT, PCD or PAT bits
each cause refusal.

Acceptance requires confirming guest readings on Windows 98 SE MT7612U `mtfix se-pre`,
`se-full` and `cold-se-setup`, and the 98 SE PCI Intel 4965
regression. Check that the targeted reserve sweep is absent, control
USB transfers complete, the miniport initializes and scans, and the
route can stop. Check the fixed openhci TD page's PFN across the
reserve creation and subsequent routed allocations. Compare native
MDL PFNs against the VMM mappings for
page-aligned and unaligned subranges of routed blocks used for I/O.
Use the reading to identify the source of the earlier `0x404`-page
sweep if it persists.

## Amendment: frees passed on only for blocks the route gave out

**Amendment status:** proposed, for independent review. The maintainers
agreed the guard as the v1.3 fix for the blue screen below, and left
the allocation shortfall that leads to it for the next release
(maintainers).

### Observed failure

The real TP-Link Archer T2UB Nano (USB `0BDA:C820`) with the pinned
Windows 7 x86 `rtwlanu.sys` (SHA-256
`2939cea2d2041c9b82fbe34463ecd061a9a828609363ac2f097f31b85cd891d0`),
adopted by Route B on Windows 98 Second Edition and on Me over QEMU's
EHCI with `rdcuehci.sys`, stopped the system in the vendor's
`MiniportInitializeEx`.

- 98 SE: "A fatal exception 0E has occurred at 0028:C001545A". The
  98 SE CD's `VMM32.VXD` holds VMM alone; that address is VMM object 1
  offset 0x1445A, inside the routine at 0x143DD that VMM's service table
  gives as `HeapFreeEx` (index 0x1AA, the Windows 98 DDK `VMM.INC`
  order). The instruction is `cmp [eax+8],esi` in the walk of the
  hash chain of live blocks, which has no test for the chain's end: a
  free of an address that is not a live heap block faults there.
- Me: "0E : 0028 : C00120EA", in Me's VMM object 1 at 0x110EA, the walk
  of a small-block free list, with CR2 0x07200728: a list link reading
  0x07200720. Me's heap had been corrupted earlier.
- A trace image (this amendment's allocation and free trace lines,
  98 SE) shows the cause. Inside one `MiniportInitializeEx` call, with
  no return and no halt traced, 200 allocations of 0x10 bytes and one
  of 0x7800 bytes return NULL. The vendor then unwinds and frees a
  0x143000-byte block it took through
  `NdisAllocateMemoryWithTagPriority` twice through `NdisFreeMemory`.
  The first free found the block's VMM page record and released it.
  The second found no record and was passed to NDIS.VXD's
  `NdisFreeMemory`, which calls `HeapFreeEx` (its flags 0); VMM then
  faulted. On Me, which routes nothing to VMM pages, the same second
  free reaches the heap directly and corrupts it. Windows itself would
  stop such a free with a bug check; the vendor's error path is not run
  there.
- The same trace image on 98 SE over QEMU's xHCI with rdc-usb-windows'
  `rdcuxhci.sys` stopped at "0E at 0028:C0014FD0", VMM object 1 offset
  0x13FD0, in the small-block walk of VMM's heap allocator. Its last
  trace line is a request of 0 bytes through
  `NdisAllocateMemoryWithTagPriority`. The allocator takes the size
  class as (size - 1) >> 4, so a size of 0 reads a bucket far outside
  the heap's table; Windows' pool serves such a request. Me's
  0x110EA is the same instruction sequence. Which of the two defects
  stopped the Me reading is not shown: it had no trace image.

### Change

On the 98 family (First Edition, Second Edition and Me) Route B records
the address of every block its allocation entries give out: the layer's
allocator, which also serves `NdisAllocateMemoryWithTagPriority`;
`NdisAllocateMemoryWithTag` (native or from the reserve);
`NdisAllocateMemory` (NDIS.VXD's entry, now reached through the
route's resolver); `NdisInitializeString`; and the vendor's
`ExAllocatePool` and `ExAllocatePoolWithTag`. These wrappers are now
bound on all three systems, not on Second Edition alone. It also keeps
the addresses of the last 512 frees it passed on. A free through
`NdisFreeMemory`, `NdisFreeString`, `ExFreePool`, `ExFreePoolWithTag`
or the layer's own free takes the record first. The reserve and the
VMM page routes then handle their own blocks as before.

- A recorded block's free is passed on, and its address joins the recent
  frees.
- A free of an address among the recent frees is a second free. It is
  refused and traced on every image as "WKN6R: free refused, a second
  free=" with the address (the first eight), and nothing is freed: the
  heap stays as the first free left it. With the T2UB, the failed
  initialize then ends as a failed start with a problem code.
- Any other address is passed on as before this amendment, and joins
  the recent frees. Blocks other allocators give the image are the
  image's to free: a URB from `USBD_CreateConfigurationRequestEx` freed
  with `ExFreePool`, a buffer of `RtlAnsiStringToUnicodeString`, a block
  of the unwrapped `ExAllocatePoolWithQuota`. The first eight are traced
  as "WKN6R: free passed, not a block of the route=", so that such
  allocators can be named. A free of an address that nothing gave out
  (a wild free) is passed on as before and is not caught.
- A free of NULL is dropped, untraced.

A foreign allocator that hands out an address among the recent frees,
whose block the image then frees, has that free refused: the block is
left allocated, a leak, not a fault (`src/ndis/wkn6rlive.h`).

The route's allocation entries on the 98 family also ask for 1 byte where
the caller asks for 0, as Windows' pool would serve the request, and a
native `NdisFreeMemory` of such a block is given the same length
(`WkN6Sys9xPoolBytes`, `src/ndis/wkn6sys.h`). Such a block the vendor
never frees is a leak of one small block, as on Windows' pool; the route
frees none itself, since the vendor may still hold it. To measure these
and the frees above, every image writes "WKN6R: zero-size requests=N
live-at-halt=M" and "WKN6R: refused frees=N passed unknown frees=M"
(hexadecimal) on the debug port after a halt, a failed start and a stop,
each only when its counts changed since its last such line. A completed
stop starts the free counts, their line and the recent frees again.

The record never fails an allocation and takes nothing from the pool at
DISPATCH_LEVEL, where VMM's heap is short. Records come in 4 KiB slabs
of the native pool, taken at PASSIVE_LEVEL until 1024 spares are kept. A
block given out at DISPATCH_LEVEL with no spare left goes unrecorded;
its free is then passed on as an unknown address, and a second free of
it is refused as any other. The slabs are returned at a completed stop.
The record adds one hash lookup under a raised IRQL to each allocation
and free (the scan of the recent frees only for an unknown address);
the 98 family has one processor, as for the other route lists of this
record.

With the record alone, the T2UB's start on 98 SE no longer stopped in
VMM but in the vendor's image (0028:D4E5B415, `rtwlanu.sys` offset
0x371415, a store through an object pointer just after a spin lock is
taken on it): the vendor is taken to go on with objects whose
allocations came back NULL (the guest reading of the image below is
owed). This amendment first left that shortfall to the next release; the
maintainers moved it into this release (maintainers: "expedite the fix ... the major gate now for winwdm is the t2ub on 98/me"). The allocations refused at DISPATCH_LEVEL are therefore served as
well. On the 98 family the reserve is now made when route B's lower
initialize starts, at PASSIVE_LEVEL, instead of at the first
`NdisAllocateMemoryWithTag` only. Where the native pool refuses a
request at DISPATCH_LEVEL (or above), the layer's allocator (and so
`NdisAllocateMemoryWithTagPriority`, and the route's own timers and work
items) and the vendor's `ExAllocatePool` and `ExAllocatePoolWithTag` for
`NonPagedPool` and `NonPagedPoolMustSucceed` take the block from the
reserve, as `NdisAllocateMemoryWithTag` already did. The reserve's blocks
are 8-byte aligned, so the cache-aligned types (4 and 6) are not served
there, nor are paged types, and a refusal at PASSIVE_LEVEL stands. The
reserve (4 MiB, else 2 MiB, else 1 MiB) covers the 200 blocks of 16 bytes
and the 0x7800-byte block the T2UB asked for.

The reserve is now held by every route B adapter on the 98 family, USB
and PCI alike (the MT7612U and the 4965 too), not only by an image that
calls `NdisAllocateMemoryWithTag`: 4 MiB of locked memory (else 2 MiB,
else 1 MiB) for as long as the adapter is up, from VMM pages on Second
Edition and from NTKERN's pool on First Edition and Me. A stop with
reserve blocks still out stays pending, as before, so that their frees
still find the reserve; with more entries served from it, a block the
vendor leaks there now keeps the image and the reserve loaded until the
system restarts, where a native leak would not.

With the reserve, the T2UB's start on 98 SE then hung instead (no 9x
message, the guest's clock stopped) right after "WKN6R: free passed, not
a block of the route=d77e7000", the one such line: a page-aligned address
the record did not hold at its free, passed on to VMM's `HeapFreeEx`,
whose walk has no end. Either its first free had left the 512 recent
frees, the vendor having freed many more blocks between its two frees
now that its allocations succeed, or it was given out with no spare
record (the spares were filled only by an allocation at PASSIVE_LEVEL).
Both are closed:

- The spares are filled when route B's lower initialize starts, at
  PASSIVE_LEVEL, and 4096 are kept instead of 1024.
- A large block (a page or more asked for) or a page-aligned block keeps
  its record after its free, among the freed large blocks (up to 4096),
  until the route gives the address out again or the adapter stops. A
  second free of it is refused however many frees came between, and
  counted on the "refused frees" line. A freed block is kept there only
  while the spares stay at 1024 or more, so that freed blocks never take
  the records live ones need. The record then holds about 100 to 150 KiB
  of nonpaged memory while an adapter is up; past 4096 freed large
  blocks, or with the spares below 1024, a further one is kept only among
  the recent frees.
- A free of a page-aligned address the route knows nothing of is refused,
  traced as "WKN6R: free refused, an unknown page=" (the first eight) and
  counted on its own line, "WKN6R: refused unknown page frees=N", written
  only when the count changed. The image is not expected to free a
  page-aligned block the route did not give out, so such a free is taken
  to be a second free the record lost or a vendor defect; on 98 SE the VMM
  page route still frees a page block of its own first. A foreign
  page-aligned block so refused is a leak, not a hang.

With those guards the T2UB's start on 98 SE failed cleanly up to the
vendor's own unwind, and a trace image showed why it failed: the 701st of
its 0x7800-byte buffers came back NULL from the route itself. The 64 MiB
limit of this record (the section on charging) counted the image's three
large blocks (19.6, 8.1 and 7.5 MiB), the buffers and the 4 MiB reserve,
and refused at 0x3fff000 without VMM being asked; the image wants about
70 MiB in all, as Windows 7's pool gives it. The vendor's unwind then ran
its teardown twice, and the second pass read the pages the first pass had
released (98 SE) or wrote into heap blocks it had freed (Me, whose free
list it so broke: the 0E at 0028:C00120EA). So:

- The limit comes from the machine. A page block is refused when it
  would leave fewer lockable pages (VMM's `_GetFreePageCount`, EDX) than
  a floor: a quarter of the lockable pages when the route first started,
  16 MiB at least. The route's own ceiling on the image's blocks rises to
  128 MiB. The first refusal of a start is traced: "WKN6R: page route
  refused bytes=... charge=..." and "WKN6R: page route lockable
  pages=... floor=...".
- The reserve stands outside that ceiling (the floor still applies to
  it), so it no longer costs the image 4 MiB of its share.
- The frees of blocks the vendor gives back while its
  `MiniportInitializeEx` runs are held, up to 8192, and made in order
  when it returns ("WKN6R: frees held during initialize=N made at
  once=M"). The record takes each free at once, so a second free is
  refused as before and, while the first is held, reaches nothing at all.
  A failed start's teardown, however often it runs, then reads and writes
  only memory that is still allocated, as on Windows' pool, and the start
  fails with a problem code instead of a fault. The held blocks stay
  charged until then.
- A held free of a reserve block keeps that block out of the reserve, and
  an initialize that runs long at DISPATCH_LEVEL can run the reserve dry:
  Intel's 4965 image on 98 SE had about 2000 frees held, its calibration
  stopped when a DISPATCH_LEVEL block was refused, the image reset the
  device and never scanned. If a reserve take fails, the allocator first
  checks whether free and held reserve blocks can form a contiguous run
  large enough for the request. A request that cannot fit leaves the held
  blocks in place. Otherwise the allocator gives back the oldest held
  reserve blocks and retries. This can happen during MiniportInitializeEx
  or while the held frees are being made ("WKN6R: held reserve frees given
  back early=N of=M"). A stale second free is refused until the address
  is given out again. After that it frees the new owner's block, as it
  could before frees were held. This is the accepted trade for serving
  the allocation.
- The route's work items (a timer object's finalizer among them) come
  from the layer's allocator, and so from the reserve where the pool
  refuses at DISPATCH_LEVEL, like the rest of the object: the T2UB image
  allocates its timer objects under a spin lock, and an import trace
  showed 204 of them refused (c000009a) for the item alone.
- Route B serves native string rereads from a cache on the adapter's
  native configuration handle. On 98 SE and Me, NDIS.VXD converts its
  cached string to Unicode in place. Later traces on both systems show
  that the second read of empty `DefaultKey0` converts it again and
  asks VMM for 0 bytes. In those readings, the 0E at 0028:C0014FD0
  or 0028:C00120EA comes from indexing outside VMM's size-class table. A
  successful write drops that keyword's cached answer, and closing
  the native handle frees the cache. The host test models the in-place
  conversion for empty and non-empty strings.

Every free entry takes the record first. A reserve address never reaches
the system's free. It is given back to the reserve only when the record
passed the free on; a free the record refused as a second free leaves the
block out (a reserve address freed and given out again with no spare
record left would otherwise lose the new owner's block).

### Checks and guest readings

`src/qa/wkn6sys9x_test.c`, `exerciseLiveRecord` on 98 SE and on Me:
the T2UB sequence, a 0x143000-byte block freed twice through
`NdisFreeMemory` (98 SE: released once to VMM by handle, then refused
with no free reaching NDIS.VXD; Me: freed once to the pool, then
refused). It also checks that an NDIS.VXD block is passed on once and
then refused; that a block NDIS.VXD or the pool gave the image directly
is passed on, counted and traced, and its second free refused; and that
NULL is dropped. A burst of 700 allocations at DISPATCH_LEVEL all succeed
recorded with no slab taken there. With the spares used up at
DISPATCH_LEVEL, an allocation still succeeds unrecorded, its free is
passed on and its second free refused, and a recorded block freed twice
meanwhile is refused. Spares are topped up at PASSIVE_LEVEL, a stop
returns the slabs and starts the counts and the recent frees again. A
request of 0 bytes reaches the pool and NDIS.VXD as 1 byte, is counted
while live, and both count lines are written once per change.
The same test makes the reserve through the entry the lower initialize
calls, leaves
a refusal at PASSIVE_LEVEL standing, and at DISPATCH_LEVEL serves 200
refused 16-byte requests of `NdisAllocateMemoryWithTagPriority` and one
of 0x7800 bytes from the reserve, recorded; their frees through
`NdisFreeMemory` and the layer's free return them, and a second free is
refused. A reserve address given out again unrecorded keeps its block
when the old block's second free comes through `NdisFreeMemory` or the
layer's free. It also checks that an allocation at DISPATCH_LEVEL before the spares
are filled goes unrecorded and one after `WkN6Sys9xLivePrepare` (the
lower initialize's call) is recorded; that a 0x143000-byte block freed
twice with 1024 frees between is refused the second time through both
free entries, with no system free; that a freed large address recorded
again leaves the freed large blocks and is kept there again at its next
free; that the freed large blocks stop at 4096, a further second free
then refused through the recent frees; that with the spares below a
quarter of their low mark a freed large block is not kept; that an
unknown page-aligned address
freed through both entries is refused, traced and counted on its own
line once per change; and that the large block's address given out again
is a live block once more. The same test holds a large and a small block freed during an
initialize, refuses their second frees with nothing reaching the system,
and makes the held frees, counted on the debug port, when the initialize
returns; outside an initialize nothing is held. `exerciseSePages` checks
the floor (a block that would leave fewer lockable pages than a quarter
of those at the start is refused before VMM, and the first refusal is
traced with what was asked and left; the 16 MiB floor on a small
machine) and that the reserve is made, and released at the stop, outside
the full ceiling. `src/qa/wkn6load9x_test.c` checks that a vendor pool
free during an initialize is held and made later with its tag, its
second free reaching nothing, and that a refused
`NonPagedPool` or `NonPagedPoolMustSucceed` request at DISPATCH_LEVEL is
served from the reserve and its free returned there, a paged or
cache-aligned one not, a second free of a reserve address leaving the
block out, and the vendor pool wrappers
bound on Me as well, a second free refused, a free of a block another allocator gave
the image passed on, a refused allocation recording nothing, a request
of 0 bytes asking for 1, and a later failed lookup leaving the bound
wrappers their native target.

Guest readings: the real T2UB on 98 SE and Me is to start with no 9x
message, its allocations at DISPATCH_LEVEL served from the reserve. The
readings of the image before the give-back on the record's word (the
change of the last paragraph of the Change section) count for this
amendment: that change alters only the second-free path, which the host
tests cover. Likewise the readings of the image before the spare floor
on the freed large blocks count: the floor changes what is kept only
once the spares run below 1024. The MT7612U model legs on 98 SE and Me and the 98 SE Intel
4965 leg are to read as before, as regression checks, each noting the
free memory before and after the start (the reserve held).
Each leg records its two count lines and every "free refused" and "free
passed" line with its address; each address needs an owner, a foreign
allocator or a vendor defect.

## Amendment: the vendor image in VMM pages of its own on 98 SE

**Amendment status:** agreed by independent review (Opus: a full review of
the change, then a delta review of the revised change).

### Observed failure

In the Windows 98 SE reading with a real Archer T2UB
(t2ub98bsod-98se-46), the vendor's InsertTailList routine in RTWLANU
(RVA 0x12452d) faulted after [adapter+0x84c] read as 0. The dump shows
the 0x9477F8-byte pooled image in a 0x969-page VMM block starting at
D4AEA000 and ending just before D5453000. The page route's 0x81D570-byte
adapter block began at D5453000. At the fault, the page mapped at
D5453000 carried the native pool's PTE flags (0x267, where the page
route's pages carry 0x667) and began with the block header
(0, C00113CC, 1, 20) that VMM's heap blocks carry. From those flags
and that header, the page is taken to be a VMM heap page. The
original adapter frame still held the vendor's data and was no
longer mapped in the active page tables.

In another reading with the real adapter (t2ub98bsod-98se-71), the
pre-fix image ran with the page watch (WKN6R_PAGEWATCH trace build)
and reported:

    WKN6R: page owner changed base=d5453000 page=00000000 old=0e7f1607 new=0f518207 at=layer alloc pc=c1897474

The change was observed between two small layer allocations. The
last 16 allocation and free decisions were all allocations. After
the traced page change, this reading also ended in a 9x message,
1329 s into the run. The mechanism behind the change in the
adapter's first page mapping remains unproven.

### Change

On Windows 98 SE, WKN6R tries to map the vendor image in its own VMM
block to avoid the observed overlap. After WkN6SysStart sets the
page-route flag, the loader calls _PageAllocate with PG_SYS and
PAGEFIXED, using the same call as the page route. The loader checks
every page with _CopyPageTable as the page route does: the call must
succeed, and (pte & 0x9b) must equal 3. A refusal, invalid base or
failed check falls back to ExAllocatePoolWithTag with one trace line.
The loader returns any rejected block by handle before trying the
pool. Windows 98 FE and Me continue to use the pool directly.

In stopLoader the loader frees the mapped image by handle only after
WkN6SysStop succeeds, in the same order as for a pool image. A zero
_PageFree return is traced and leaves the pages to the system.
Routes A and C and the page route itself are unchanged.

### Remaining exposure

The change removes only the observed neighbour. Any other native
heap segment that ends immediately before a page-route block stays
exposed, including NTKERN's or NDIS.VXD's own large blocks and the
layer's own native blocks. The WKN6R_PAGEWATCH trace build identifies
a recurrence in the trace.

The Me 0E at C0030D12 seen in the same campaign remains a separate
open item. It was an OID completion at halt after NDIS.VXD abandoned
the request, and belongs to the OID retire work.

### Lifetime

_PageFree decommits the range. A late return into the image after
a successful stop now faults immediately, where a freed pool block
stayed mapped. WKN6R has no path that runs image code after a
successful WkN6SysStop. That guarantee relies on the vendor honoring
its unload contract and on the route completing withdrawal. When
route 0150 is merged, its drain must finish before the image is freed.

### Checks and guest readings

In wkn6load9x_test, imagePages checks the VMM allocation and its
release, the direct pool path when the page route is disabled, and
the pool fallback on refusal, an unaligned base or a failed PTE
check. It also checks a refused release. The stop cases exercise the
cleanup shared with failed DriverEntry, including a withdrawal that
keeps the mapping until a later stop succeeds. The diagnostic page
watch is exercised by wkn6sys9x_watch_test.

Two Windows 98 SE guest readings of the fixed image are owed: the
rig98-rp-xhci emulator leg (pagefix-fix-98se-xhci-1) and a real-adapter
leg of the 98se-46 class. Use a WKN6R_PAGEWATCH trace image for both so
a recurrence is identified in the trace. No new placement readings
are owed on Windows 98 FE or Me because they still use the pool.
