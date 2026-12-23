# 0094 - Windows 95 dispatcher releases, stalls and I/O mappings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision by independent
design review, including its native mutex ownership and PIT sampling
conditions. The rows come from the Windows 95 audit for record 0090.
The I/O mapping section records a later maintainer decision.

## Dispatcher release and exceptions

The Windows 2000 DDK Kernel Routines entries for KeReleaseSemaphore and
KeReleaseMutex require the dispatcher handoff when Wait is TRUE. The
original WINWDM code ignored Wait and returned a count after an excessive
semaphore release or a mutex release by another owner. On Windows 95, raise the
specified exceptions at the entry IRQL, before changing count or ownership.
An adjustment of zero returns the previous count and honors Wait without
waking a new waiter. A negative adjustment raises
STATUS_SEMAPHORE_LIMIT_EXCEEDED.

Keep the scheduler at DISPATCH_LEVEL from a successful Wait=TRUE release
until the next wait entry, with the original IRQL saved for that wait.
Mask physical interrupts across the return to the driver so the scheduler
cannot take a pass before the immediately following wait. At wait entry,
restore the caller's level and interrupt state, then use the cooperative
check, enqueue and block path. A physical interrupt cannot call these
dispatcher services. Use the native thread handle for a mutex acquired
outside a hosted scheduler slice, including a gateway running while a
different VMM thread hosts a suspended scheduler slice. Keep this
handle separate from the hosted owner pointer. Batch 3 below records
mutex ownership for rundown. The backend still lacks NT dispatcher
priority boosts for semaphore and mutex release and kernel APC delivery.

WkExRaiseStatus already goes through WkSehRaiseCore. An inactive private
FS selector makes this call terminate through WkSehUnhandled with
KMODE_EXCEPTION_NOT_HANDLED (0x1E). Keep that path for exceptions during a
release and on entries where no private chain is installed. Refuse a
Windows 95 ExRaiseStatus binding if selector setup failed, as already done
for the two opt-in raise wrappers. A VMM entry without WINWDM's selector
has no compatible registration chain to search. The captured exception
address is in WINWDM's software raise helper. WINWDM reports a fatal VMM
error with the stop code and exception status.
It has no native NT debugger dispatch or crash dump for this path.

## Stall

The port-read loop relies on ISA I/O latency. Count actual PIT channel 0
clocks instead, using the 8254 counter-latch command. Leave the PIT modes,
reload and speaker alone. Stock VTD runs channel 0 in periodic binary
mode with low and high bytes, using mode 2 or 3. Read out any previously
latched count before taking the baseline. Count only observed decreases,
using the maximum per-clock decrement of three
for the mode 3 odd-count transition on 8253-compatible implementations.
A reload or a missed cycle can only discard elapsed ticks. Omit the
delta across zero to avoid ambiguity. Sample within short interrupt-masked
chunks so that an interrupt cannot reprogram the counter between samples.
Use a conservative upper frequency bound and include the initial tick
phase in the conversion. Restore the caller's interrupt state after
each chunk. The Windows 3.x binding is unchanged.

## I/O mappings

Class B, exact for the mapping lifetime
(maintainers: "build a _PageReserve/_PageCommitPhys replacement").
Apply this path on VMM 4.00 through 4.09, as selected by
WkPlat31IsWindows95. The Windows 95 DDK
KERNEL.DOC entry for _MapPhysToLinear says its alias survives until
shutdown. Keep the existing byte-span and page-rounded-span checks,
including refusal of a physical address or span beyond 4 GB and a rounded
length of 4 GB.

Reserve the rounded page count with _PageReserve(PR_SYSTEM, pages,
PR_FIXED), commit consecutive frames starting at the physical page
number with _PageCommitPhys, and return the linear base plus the original
byte offset. The platform commit helper decommits any committed prefix
on failure, and the mapper frees the reservation. Keep a record of each
live mapping with its linear page base, page count and physical byte
interval. Publish it under the UP interrupt mask after commit succeeds.
MmUnmapIoSpace matches the returned address and requested byte count,
removes the record under the mask, then calls _PageDecommit and _PageFree
and frees the record. Unknown addresses and duplicate unmaps are ignored.
Identical requests get independent reservations. Wk600IoSpaceActive
continues to report overlap with a live physical interval.

Device memory uses the VMM's cache policy. _PageCommitPhys has no cache
flag in the Windows 95 DDK VMM.H PC_ flags, and the existing page-table
helpers only read entries. MmNonCached and MmWriteCombined are therefore
approximations. The MmMapIoSpace row is shared with wwfix. Its version
must keep its cache-enum validation, the byte and rounded-span checks,
and this Windows 95 reserve, commit and release lifetime. Other hosts
keep their existing mapping and unmapping paths.

The separate ZwMapViewOfSection path in vxd_wdm.c still retains Windows
95 aliases after ZwUnmapViewOfSection closes them. It reuses a closed
mapping that holds the whole rounded physical range asked for (record
0185, section 5.3), so new ranges or additional concurrent views can
leave more aliases resident until shutdown.

## Floating-point state

Replaced on Windows 95 by design record 0184, section 4; what follows is what this record first said.

The shared bodies always return STATUS_ILLEGAL_FLOAT_CONTEXT. Windows 95
retail VMCPD lacks ring-0 floating-point exception handling. VMCPD 4.02
adds a native thread state facility, as described in Intel's application
note on ring-0 floating point under Windows 95. WINWDM multiplexes its
own threads on a VMM thread without switching floating-point ownership.
A pool block and FNSAVE/FRSTOR alone cannot isolate a hosted thread across
a wait or prevent a driver from touching another owner's hardware state.
Refuse both bindings on Windows 95 until there is compatible VMCPD and
hosted thread integration. Keep the shared NT and supplement services.

## Checks

Exercise the release exceptions and Wait handoff through the scheduler
test, including a failed release followed by a wait. Exercise timer tick
accounting with modeled port samples. Exercise I/O mapping span
validation, unmap, duplicate unmap, remap and partial commit rollback
with modeled VMM services. Check refusal of the floating-point pair and
raise binding without the required facilities. Compile and link the VMM
images with MSVC 6.0. Guest readings are needed for transitions through
real SEH, PIT timing on a CPU without TSC, and I/O mapping release on
Windows 95.

## Batch 2

**Status:** independently reviewed for the changes below. These changes
apply to Windows 95 only. The notes in this section describe the batch 2 state.
See batch 3 for later changes.

### Fast mutexes and scheduler pass IRQL

The Windows 2000 DDK fast-mutex contract and WDK Fast Mutexes and Guarded
Mutexes distinguish the APC_LEVEL safe acquire from the unsafe form, which
preserves the entry IRQL. Keep the signed waiter count in Count and count
contentions cumulatively. On this UP backend, one interrupt-masked update
claims a count or registers a waiter. Release clears the owner and
increments the count before signalling a reserved waiter. A try-acquire
raises first, claims only Count == 1, and restores the entry IRQL on
failure. Preserve the calling context's logical IRQL around an explicitly
pumped scheduler pass. Keep the physical mask unchanged outside the short
count update. Test contended safe and unsafe acquisition, failed try,
handoff, count and caller IRQL after an external pass. If a different
native VMM thread owns the active pass, its current slice cannot be
pumped. Refuse this
contended entry before reserving a count. If a dispatcher wait otherwise
fails, undo its count reservation and raise its status without publishing
ownership. An exact path
needs ordered native and hosted waiters and an independent VMM blocking
primitive. The ordinary event wake also lacks NT's fast-mutex priority
donation.

ReactOS: ntoskrnl/ex/fmutex.c dispatches to the corresponding inlines in
ntoskrnl/include/internal/ex.h. The locally mirrored spec lists the
fastcall entries. Read the bodies as behaviour references.
xHCI98: no fast-mutex provider or fast-mutex call in its driver source.

### Events and dispatcher priority

The WDK KeSetEvent entry requires the next wait to consume Wait=TRUE and
describes Increment as the boost for threads released by the event.
Apply the existing dispatcher handoff to set and pulse. Pulse tests
waiters only when the previous state is clear and leaves the event clear.
Use the hosted thread priority to select ready threads, preserving FIFO
order within a priority. An event boost raises a variable-priority thread
up to 15 from the initial base priority of 8 and leaves realtime
priorities unchanged. Keep caller-set run-time priority separate.
Decay the boost after the next cooperative
slice. Test set and pulse through the exports, including return state,
handoff, boost, and selection of the highest-priority ready thread.
WINWDM lacks NT's clock-quantum preemption, native scheduler boost and
decay bookkeeping, and native waiters visible to the dispatcher database.

ReactOS: ntoskrnl/ke/eventobj.c tests the prior state before KiWaitTest
and clears a pulsed event under the dispatcher lock.
xHCI98: src/hcd_svc.c calls the OS event and wait routines with
IO_NO_INCREMENT and Wait=FALSE, and retries the Windows 98 undocumented
wait result in its shutdown helper.

### Stop callbacks

WDK KBUGCHECK_CALLBACK_ROUTINE specifies HIGH_LEVEL. Set WINWDM's logical
IRQL to HIGH_LEVEL before dispatching the callbacks, inside the existing
physical interrupt mask. Test the reported level through both stop
entry points. The VMM stop path has no NT crash dump, debugger crash
context or configured restart policy.

ReactOS: ntoskrnl/ke/bug.c raises to HIGH_LEVEL before scanning callbacks.
xHCI98: no callback provider in the driver source. Its controller
quirks avoid triggering native USBPORT stops (src/xhci_init.c).

### Timer state and elapsed deadlines

The WDK timer entries define the return as the old insertion state, and
ReactOS shows that an elapsed deadline may signal immediately. Initialize
and maintain the XP timer Inserted field. For an already elapsed absolute
deadline, remove any old insertion, signal waiters in the set call,
queue the DPC with the system-time arguments, and schedule the next
period when requested. Test on dirty timer storage, with cancel and
expiry, and with an elapsed absolute deadline. This step still uses the
boot UTC estimate. A live wall clock and clock-change processing are
needed to keep pending absolute deadlines synchronized.

ReactOS: ntoskrnl/ke/timerobj.c initializes Inserted, checks it on cancel,
and calls KiSignalTimer when computing a due time finds it elapsed.
xHCI98: src/hcd_svc.c uses OS timers and does not supply a timer database.

### MDL construction

The Windows 2000 DDK MDL layout uses a signed 16-bit Size. Validate the
offset and length before adding them in the Windows 95 MmCreateMdl
wrapper, and reject an unrepresentable size without touching the MDL.
MmBuildMdlForNonPagedPool identifies system pages without a process
owner, so clear Process when the build succeeds. Test a wrapping length
and build an MDL with a stale Process pointer.

ReactOS: ntoskrnl/io/iomgr/iomdl.c sizes the PFN array from the span.
The release copy of ntoskrnl/mm/ARM3/mdlsup.c clears Process when
building a nonpaged-pool MDL. That file was outside the local mirror.
xHCI98: src/hcd_pool.c constructs MDLs with the OS routine for buffers
whose interface promises nonpaged storage.

### Locked mappings and cache policy

WDK MmUnmapLockedPages requires the original process for a user mapping.
The hosted mapper supplies system aliases only. For Windows 95 system
mappings, preserve the exact address returned by the map in the existing
advance record. Accept it when unmapping, including after the MDL moves
onto another page. Keep the check against the shifted address for
existing callers. Test allocation, map, advance and unmap using the
original returned pointer while a mismatched nearby pointer still
leaves the mapping active. The user mapping prerequisite belongs to
the danger-rated map rows. WDK
MmProtectMdlSystemAddress requires a mapped view and documented page
protections. The shared default has no permission operation for VMM
aliases. Windows 95 would need to track each independently protected
alias and invalidate its translations without changing the original
mapping or overlapping aliases. WDK MmAllocateContiguousMemorySpecifyCache
requires the requested cache policy. The VMM contiguous allocator provides
a cached RAM alias. A noncached or write-combined owner must first
establish compatible cache attributes for every alias and have a paired
release path. Returning the cached alias under another policy is unsafe.
The user unmap, cache-policy and full protection contracts remain open.

ReactOS: ntoskrnl/mm/ARM3/mdlsup.c and pool.c were outside the local
reference mirror. The WDK is the authority for the public contracts.
xHCI98: src/hcd_stage.c pairs OS-created system MDL mappings with
MmUnmapLockedPages. It does not install a process mapping provider.

### Caller-owned wait blocks

WDK KeWaitForMultipleObjects accepts a resident KWAIT_BLOCK array up to
MAXIMUM_WAIT_OBJECTS. The Windows 2000 DDK declares the block's list
entry, thread, object, next block, wait key and wait type. Use that
layout for the scheduler's wait blocks and link the caller's array
directly when present on a Windows 95 hosted thread. Track whether
the scheduler allocated the blocks, since completion may free its own
overflow storage only. Preserve the existing external polling path and the NULL-array path,
which accepts four inline objects and allocates for larger valid counts.
XP provides three inline entries and bugchecks on excess objects without
a caller array. Test a wait that blocks with a supplied five-element array even when
the pool fails, then signal an indexed synchronization event and
verify that all object links have been removed. NT's alert and user
APC completion still needs an APC and alert model with native-thread
integration. The Win95 dispatcher still lacks mutant abandonment
rundown and recursion limit exceptions.

ReactOS: ntoskrnl/ke/wait.c initializes each caller-provided block and
inserts its list entry for the object. This file is outside the local
reference mirror.
xHCI98: src/hcd_susp.c uses the operating system's native kernel
thread and event routines for dispatcher waits.

### Native thread identity, alerts and critical regions

For KeGetCurrentThread, a Windows 95 gateway running on a different VMM
thread must not receive the suspended hosted thread's object. Select
the hosted object only when the caller owns the scheduler pass. Test an
overlapping gateway on a different native thread. Preserve the
PsGetCurrentThread binding for the resource owner path, where it must
continue to match WkSchedSelf. The outside callers
still share one synthetic object. A native VMM thread handle by itself
cannot stand in for
a referenced, waitable NT-style thread object. A per-thread descriptor
and destruction notification are needed, including for entries outside
the gateway stack lookup. The Windows 95 DDK documents
_AllocateThreadDataSlot as one possible place to anchor a descriptor.
KeDelayExecutionThread and the wait routines lack the WDK's alert and
user APC results. They need per-thread pending delivery, wait
interruption and a return-to-user-mode path. KeEnterCriticalRegion and
KeLeaveCriticalRegion need nesting tied to the same thread state.
KeAreApcsDisabled tests normal APC disable state. A fast mutex raising
IRQL to APC_LEVEL is different from entering a critical region.
These items remain open.

ReactOS: ntoskrnl/ke/wait.c and apc.c separate wait interruption,
per-thread APC disable nesting and hardware/software IRQL. Those files
were outside the local mirror.
xHCI98: src/hcd_susp.c uses nonalertable KernelMode waits on the native
provider. The shutdown wait workaround is described under Events.

### Clock and run-time counters

The WDK requires a high-resolution monotonic performance counter with a
stable frequency, UTC system time, and an elapsed system tick count.
WINWDM reports milliseconds as 100-ns units for the performance
counter, extrapolates wall time from the boot CMOS sample and updates
KeTickCount from the VMM clock at scheduler and timeout entries. The
Windows 95 DDK's VTD_Get_Real_Time and VTD_Get_Date_And_Time are candidates
for a high-resolution counter and the live wall clock. Confirm frequency,
call context and conversion to active UTC before wiring them up.
Absolute waits, delays and armed timers also need to respond to a wall
clock change. KeQueryRuntimeThread still counts elapsed milliseconds
across slices, wraps the accumulator and has no per-thread kernel/user
split for native callers. The DDK's _GetThreadExecTime provides native
thread milliseconds only. These items remain open.

ReactOS: timer expiry uses the current system time in timer DPC
arguments, and ntoskrnl/ke/timerobj.c distinguishes absolute and
relative deadlines.
xHCI98: src/hcd_retry.c uses KeQuerySystemTime supplied by the OS.

### Hardware IRQL, DPC requests and device queues

KeRaiseIrql and KeLowerIrql manipulate the current hardware priority
on NT. The VMM implementation masks all interrupts above
DISPATCH_LEVEL. It does not reject wrong-direction raises or lowers.
KeRaiseIrqlToDpcLevel inherits the wrong-direction behavior.
KeSynchronizeExecution also needs an IRQL-to-VPICD priority mapping and
the interrupt's registered lock. The scheduler pass IRQL fix is
independent of this work.

For KeInsertQueueDpc and KeSetImportanceDpc the WDK's DPC queue rules
include a queue-depth/request-rate trigger for low-importance work.
KeSetTargetProcessorDpc currently dispatches all work to the sole
processor and omits the explicit target encoding. KeInsertDeviceQueue
changes SortKey in the unkeyed path and KeRemoveEntryDeviceQueue uses
a lock hook that masks interrupts without raising logical IRQL.
These items remain open.

ReactOS: locally mirrored ntoskrnl/ke/dpc.c records an explicit processor
target and has depth/rate conditions around low-priority dispatch.
xHCI98: src/hcd_stage.c uses the OS DPC provider and src/hcd_msgnt.c
uses the OS KeSynchronizeExecution for interrupt synchronization.

### Other memory-manager rows

MmAdvanceMdl still allocates metadata on the first mapped advance.
Windows 95 DDK _PageQuery exposes a reservation's AllocationBase and
RegionSize. An allocation-free design also needs to handle advancement
to the end of a page-aligned view, where the advanced address can lie
outside the reservation. MmAllocateContiguousMemory still has a fixed
64-slot ownership table and a 64 MiB cap. The corresponding cache
variants share the requirements above. MmIsNonPagedSystemAddressValid
still needs a positive residency classification that includes the
system's locked heap and excludes pageable or foreign mappings.
The verifier routines require hosted driver-verifier state and
thunk registration. The pageable-section routines need loaded-image
section ownership, stable handles, lock counts and a VMM reservation
policy that can make image sections pageable. The routine lookup
needs exact export-name matching without the fixed conversion buffer.
MmHighestUserAddress requires an enforced hosted user address split.
MmQuerySystemSize still returns the smallest class regardless of memory.
These items remain open.

ReactOS: ntoskrnl/mm/ARM3/mdlsup.c describes mapping ownership. Its
contiguous allocation and paging implementations were outside the
local reference mirror.
xHCI98: src/hcd_pool.c delegates nonpaged MDL construction to the OS
and src/hcd_stage.c uses the native system mapping lifecycle.

### Other executive rows

The lookaside-list rows require executive depth management. The paged
variants also need tagged pageable storage. The allocator rows are
outside this batch's ownership. ExSetTimerResolution would need a clock
resolution request/restore path tied to the native timer provider.
ExLocalTimeToSystemTime and ExSystemTimeToLocalTime both need the
system's active time-zone bias; the current stubs copy the argument.
ExIsProcessorFeaturePresent needs OS-enabled feature state and a test
for the Pentium divide erratum. ExUuidCreate still has no binding.
These rows were not implemented in this batch.

ReactOS: the local executive reference mirror does not contain the
provider bodies for these rows.
xHCI98: the driver source does not provide these executive exports.

### Host checks for batch 2

Run vmm_sched_test, vmm_obj_test, vmm_wdm_test and vmm_mem_test. The new
scheduler cases distinguish held and restored IRQL, dispatch order,
cumulative mutex contention, caller-owned wait blocks under allocation
failure, and timer insertion before cancel or expiry. The MDL cases
exercise dirty input and oversized lengths. The callback test reads
logical IRQL through both stop paths using the host-return fixture.
Coverage is from host models. Windows 95 guest comparisons remain owed.

## Batch 3

### Review findings and guest correction

The Windows 95 RTM KE95 probe found the zero-adjustment semaphore error.
ReactOS ntoskrnl/ke/semphobj.c permits an unchanged count and rejects a
decrease or a count above the limit; the KeReleaseSemaphore page on
Microsoft Learn documents the over-limit rejection. Preserve the first saved IRQL and interrupt
state across repeated Wait releases. Restore that state before raising
a release exception. Read an event's prior state while the UP mask is
held. The handoff itself takes the mask and does not run a scheduler
pass, but an interrupt before masking could change the sample.

Bound PIT sampling in each short chunk using 1024 samples per required
decrement. A running PIT completes via elapsed counts or has already
spent the requested interval executing I/O by the time it reaches the
cap. At the cap, restore the caller's interrupt state and run the legacy
port-read delay for the entire uncredited remainder.

An outside owner is identified by its VMM thread handle. A hosted owner
is identified by its scheduler thread object. A hosted slice on a native
thread is a different dispatcher participant from the native caller, even
though it borrows that caller's processor context. Cross-context recursive
acquisition and release are rejected. MmUnmapIoSpace already drains the
first list record with matching address and size and a positive reference
count. Cache is absent from the unmap signature, so alias collisions
cannot be attributed to a cache class. The aliases stay resident.

FAST_MUTEX Contention is an unsigned cumulative statistic. The Windows
2000 DDK layout and ReactOS ntoskrnl/ex/fmutex.c and internal/ex.h support
the signed Count and cumulative increments already used on Windows 95.
The safe path saves and restores OldIrql and both paths set and clear
Owner. The free XP PIC HAL at RVAs 0x7a58 and 0x7a88 confirms the
contention increment on acquisition and no decrement on release.
This build stores a stack marker as the opaque Owner on acquisition
and leaves it on release. WINWDM keeps its thread identity and clears
it when released. The native contention wake priority remains different.
armTimer already unlinks through cancelTimer before searching for the
new insertion, and elapsed absolute requests cancel explicitly.

Recognize the saved original locked mapping on every host that creates
an advance record. Keep recording the full alias extent for shifted-base
unmap and MDL cleanup. Apply the MmCreateMdl span and signed Size checks
on every host, which uses the same layout.

waitObjects validates count before sizing any wait blocks. newThread is
the only dynamic WK_THREAD constructor and WkObjectCreate zeroes its
body. The static systemThread starts zeroed. vxd_plat31.h includes
vxd_host.h for both translation units that dropped the direct include.

### Waits, mutex rundown and APC state

The WDK Waits and APCs table allows ordinary satisfaction or timeout for
all WaitMode and Alertable combinations when no alert or APC is pending.
A delay returns STATUS_SUCCESS when its interval elapses. Keep those
results and use the actual dispatcher context for Windows 95 delays.
Pending alerts, actual APC execution, and user return delivery still
need a delivery model. ReactOS ntoskrnl/ke/wait.c checks the mutant recursion floor
before consuming the object, and returns an abandoned-wait status
when taking an abandoned object. Record Windows 95 mutex ownership on
first acquisition and unlink on final release. Run down owned mutexes
when either a hosted thread or its native dispatcher counterpart exits.

Windows 95 critical regions nest per hosted thread or per native VMM
thread. The native thread-destruction notification drops outstanding
state. Report an entered region or the normal APC disable contributed
by an owned mutex. The XP SP3 x86
free ntoskrnl.exe (5.1.2600.5512, SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf),
KeAreApcsDisabled at RVA 0x3f243, tests the current thread's APC disable
field without reading IRQL. Raising to APC_LEVEL alone therefore
leaves the query false even though it prevents APC delivery. A native region requires a record
on its first entry, so raise STATUS_INSUFFICIENT_RESOURCES if allocation
fails rather than report a region that was never entered.

### DPCs and device queues

Use the UP queue-depth and low request-rate conditions in ReactOS
ntoskrnl/ke/dpc.c. Sample successful requests at the VMM
scheduler tick, with the reference defaults of four queued and a rate
below three. The VMM's periodic tick and event scheduler approximate
NT's software-interrupt delivery and adaptive depth tuning. Encode an
explicit processor target as Number + 32 on x86. The machine still has
one possible destination. The importance setter only changes the field.

ReactOS ntoskrnl/ke/devqueue.c leaves SortKey alone for FIFO insertion. Keep it on
the Windows 95 path, including the idle-to-busy transition. Remove an
entry with the logical IRQL at least DISPATCH_LEVEL and the UP physical
mask held, then restore the caller's level and flags.

### Contiguous memory

Track each live Windows 95 allocation with a record instead of limiting
it by the legacy table size. Bound requests by the representable page and
address span before rounding. Keep VMM page-run verification, ownership
and release, and the existing cache and physical-limit rules. Legacy
VMM hosts keep their count and size limits.

### IRQL direction on the free XP reference

Expand I386/HAL.DL_, HALACPI.DL_, HALAACPI.DL_, HALAPIC.DL_, HALMACPI.DL_,
HALMPS.DL_ and NTOSKRNL.EX_ from XP Professional SP3 OEM x86 using 7-Zip.
Find the export RVAs in the PE export directory and disassemble the x86
routines there. The free PIC, ACPI PIC and APIC HALs examined have no
wrong-direction stop in KfRaiseIrql, KfLowerIrql or KeRaiseIrqlToDpcLevel.
For example, hal.dll SHA-256
77263ad2c7b56ca964f6055a21a303bf7f031794a8ab27d251d9d2888fe5cfba
has those exports at 0x7730, 0x7760 and 0x7740 respectively. The WDK
documents a bugcheck for a direction violation and the ReactOS x86 PIC
reference puts direction checks behind DBG. A checked XP HAL was not
read. Keep the free behavior and keep the UP physical mask consistent
with the resulting logical IRQL when either API crosses DISPATCH_LEVEL.
The VMM still masks all physical interrupts above DISPATCH_LEVEL.

xHCI98 delegates the IRQL, DPC, and wait primitives to the operating
system. Its contiguous DMA allocation use is described in
src/stor98/docs/gates/G5.md.

### Batch 3 checks

vmm_sched_test models an interrupt immediately before the event mask,
repeated Wait releases, and both release exceptions after a pending
handoff. It covers native owner isolation, halted mutant recursion,
hosted and native rundown, nestable critical-region state, DPC target
encoding and request thresholds, and both IRQL crossings. It also
exercises live timer re-arm and the existing cumulative contention.
vmm_95ke_test models running and stopped channel 0 and verifies the
interrupt state seen by the fallback. vmm_wdm_test and vmm_mem_test
cover device queues, MDL bounds and alias cleanup on a pre-95 host,
and Windows 95 contiguous allocation above the former count and byte
limits. The large-request case checks that the VMM receives the full
page count and models an allocator refusal.

The new scheduler, memory, WDM and PIT cases detect failures against
batch 2. Separate altered builds catch a missing mutant floor, missing
abandoned status, and a stale physical mask across wrong-direction
IRQL changes. The DPC mutation fixture now tests premature dispatch
below the queue threshold at a high request rate.

The MSVC 6.0 VMM build compiled and linked. The Windows DESKTOP Setup
policy executable stalled in its first Windows 95 test case under WSL
interop and when run from Windows Python. The host suite passed with only
Linux executables on PATH, which skips that Windows fixture.
The dispatcher and memory results are from host models. The retail XP
binaries were read statically. The Windows 95 guest has not been rerun
with the revised image.

## OSR2.1 host detection

The Windows 95 OSR2.1 guest with the USB supplement exposed the version
gate through the KE95 probe. Its VMM version falls above 0x0400 and below
0x040A. Use WkPlat31IsWindows95 for this record's dispatcher, loader,
memory and device queue gates. Its range matches stage 2's existing
isWindows95 check in vxd_pnp.c. It includes retail and OSR2 (0x0400),
preserves the Windows 3.x paths and excludes Windows 98 (0x040A).

### Other 0x0400 gates (OSR2.1)

The exact-version Windows 95 gates move to WkPlat31IsWindows95()
(maintainers: "the exact-version `== 0x0400` Windows 95 gates that
wrongly skip OSR2.1 (VMM 4.03/4.0A family inside 4.00..4.09) move to
the one predicate WkPlat31IsWindows95() (VMM 4.00 through 4.09)").
The predicate accepts `0x0400` through `0x0409`. Windows 98 starts at
`0x040A` and is excluded. This covers the loader's system and version helpers,
ExfInterlockedCompareExchange64, XP approximations and opt-in bindings,
and the usbd.sys open-error check and internal fallback. It also covers
the XP memory, DPC and queued-lock lookups and process-exit detection.
The SYSTEM.INI reader of [WINWDM] WdmApproximate=2 (the 6.00 option)
uses it too, so OSR2.1 takes the option and Windows 98 still refuses it.
The predicate admits VMM 0x0403 and keeps Windows 98 (0x040A) and Me
outside these paths.

### OSR2.1 checks

Model 0x0400 and 0x0403 through the Windows 95 service paths and
0x030A through the legacy paths. Check the 0x040A exclusion separately.

The loader, scheduler, object, memory and WDM host tests passed. Each
fixture failed its 0x0403 checks when its old exact-version gates were
restored in a temporary build. The full WSL make -C src check run,
including the DESKTOP Setup policy fixture, passed. The MSVC 6.0 VMM
build compiled and linked. A guest reading of the rebuilt image remains
owed.

## Batch 5

WkSchedCreateThread and PsCreateSystemThread both construct their
WK_THREAD in newThread. WkObjectCreate obtains a zeroed allocation
through WkPoolAllocate and WkPlatAllocate, which passes HEAPZEROINIT to
the VMM heap allocator. CriticalDepth therefore already started at zero.
Initialize it explicitly in the common constructor. The static
systemThread is zero-initialized.

On Windows 95, take the UP interrupt mask before sampling the semaphore
count or checking mutant ownership. Keep it through the state change,
owner unlink and waiter satisfaction. A successful Wait=FALSE release
restores the entry flags. A Wait=TRUE release hands off the flags it
already saved and preserves any earlier pending handoff. A failed release
restores the local flags and any pending handoff before raising.

OwnerThread already uses systemThread as a marker for native owners.
consume records the native VMM handle in MutantListEntry.Flink on first
acquisition. mutexOwnedBy compares that handle for recursive waits, the
recursion limit and release. KeAreApcsDisabled and WkSchedDestroyThread
also match by handle. The native unlink walk now stops at the end of
the list. If the mutant is absent, clear its local links and owner
without altering the list.

The WDK KeWaitForSingleObject and KeWaitForMultipleObjects entries on
Microsoft Learn agree that mutant recursion overflow raises
STATUS_MUTANT_LIMIT_EXCEEDED. On the free XP SP3 x86 kernel identified
above, objdump -p gives the wait export RVAs 0x51a0 and 0xca0d and
ExRaiseStatus at 0x55e6. objdump -d shows their mutant-limit branches
load 0xc0000191 and call ExRaiseStatus from 0x4621a and 0x461bc,
respectively. Keep the raise through WkExRaiseStatus.

On 3.x, hasAdvancedMap uses the same UP mask and scans WINWDM-owned
records by MDL and original mapping address. The lookup invokes no
Windows 95 VMM service. MmAdvanceMdl records the original address and
page count on these hosts too. unmapOwn uses that extent with the
existing WkPlatUnmapFrames decommit and free path. The 0x030a memory
fixture rejects a nearby address and releases the full alias using the
original address after two advances.

The scheduler fixture checks both creation paths for clear initial APC
state. It observes releases after a modeled count change immediately
before masking, checks that wake requests happen with interrupts
masked, and exercises a native owner missing from the list while
another mutant remains listed. With two VMM handles, the nonowner's
polls time out and its release raises STATUS_MUTANT_NOT_OWNED, while
both wait exports raise the recursion-limit exception for the owner.
The release mask assertions fail against the batch 4 scheduler, and
the unlisted-mutant case faults there.
A temporary build that compared only the synthetic owner object also
failed the two-handle checks. The corrected scheduler passed all 608
checks. The MSVC 6.0 VMM build compiled and linked, and all six release
VMM images passed their import allowlists.
The full WSL make -C src check run passed, including the DESKTOP
Setup policy fixture. This batch has host results and a static XP
reading. A guest reading of the rebuilt VMM image remains owed.

## Batch 6

The XP RVAs below refer to the free x86 kernel with SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf.
These are static readings. The batch changes are pending independent
review and Windows 95 guest verification.

### Executive resources

The WDK guarantees STATUS_SUCCESS for valid resident, aligned
ERESOURCE storage. XP initializes without allocating and registers the
resource before returning (ExInitializeResourceLite, RVA 0xfe28).
Windows 95 now starts with one inline sharer and tracks initialized
resources under the UP mask. Deletion unlinks the resource and frees
only an external table. This inventory is internal to WINWDM.
[WDK resource initialization contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exinitializeresourcelite)

A native gateway thread gets a distinct thread object, also returned by
PsGetCurrentThread, which is what the DDK's ExGetCurrentResourceThread
macro uses. This keeps resource queries, the try-acquire operation and
explicit release by thread in the same ownership domain. Native calls
outside a gateway or hosted thread can still share the fallback system
identity. The resource queries and try-acquire use the UP mask. The XP
try-acquire entry is internal.

ExSetResourceOwnerPointer checks for the low-two-bit owner tag required
by the WDK. XP at RVA 0x1942d transfers the current owner slot in place.
Its shared-owner paths do not search for and merge a second slot with
the same tagged pointer. Keep the slot transfer for the normal case.
WINWDM still has a reservation-splitting fallback when reentrant native
calls share an owner and a reservation. Growth initializes every new
slot before publishing the table. A later shared acquisition for the
reserved identity takes its existing slot and counts it as a shared
owner on its first hold, leaving the waiting request's reservation.

The XP count exports at RVAs 0x6ee97 and 0x6eeb3 read the stored
16-bit waiter counts. The WDK describes them as estimates of the
threads currently waiting. An exclusive waiter remains counted until
it resumes its retry, and a shared waiter unable to reserve a slot
still goes uncounted. The acquisition and release paths must change
with their handoff and reservation rules to fix those rows.

ReactOS: ntoskrnl/ex/resource.c registers resources and merges existing
shared slots on owner transfer, unlike the XP routine examined here.
xHCI98: no matching executive-resource implementation in the driver.

### Lookaside lists

The Windows 2000 DDK ntddk.h defines the x86 GENERAL_LOOKASIDE fields,
the appended nonpaged spin lock and the appended paged fast mutex.
The XP initializers at RVAs 0x2f941 and 0xdd1df stop at the common
descriptor. Both start at Depth 4 and MaximumDepth 256, store Size
unchanged, take Type from Flags with the paged bit set for paged lists,
and zero the counters and their previous samples. The reserved Depth
argument is ignored. On Windows 95, touch only the common prefix.
Windows 2000's nonpaged inlines pass the appended lock address to
the interlocked SList routines. The UP implementation uses interrupt
masking and does not read the lock slot. The allocate/free names for
nonpaged lists are DDK inlines.
[WDK nonpaged lookaside contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exinitializenpagedlookasidelist)

XP's adjustment routine at RVA 0xf38e scans each driver list inventory
every third balance-manager pass, with separate phases for paged and
nonpaged. Fewer than 75 allocations reduces Depth by 10 to a minimum
of 4. A miss rate under 0.5 percent reduces it by 1. Above that rate,
the increase is 5 plus half the fraction of unused depth represented
by the miss rate, bounded by 30 and MaximumDepth. WINWDM uses its
VMM tick to drive the phases. It does not run the NT pool's internal
third-phase scan.

Both XP deletions use RVA 0x6fb1d. Unlink before draining, replace
Allocate with a NULL-returning callback, and count the cached takes
and the final miss. Call supplied callbacks outside the lock. Keep
interrupts enabled while accessing paged entries, using a resident
fast mutex. Default callbacks are the actual executive pool exports.
The pool lane still owes tagged pageable backing and the resident
allocation/free contract. A private lookaside allocator would break
a valid custom allocator paired with ExFreePool (or a custom free
paired with the default allocator).

ReactOS: ntoskrnl/ex/lookas.c has the inventories and callback wiring.
xHCI98: design record 13 uses native nonpaged initialization/deletion
and the interlocked SList imports generated from the inline forms.

### Zones

XP ExInitializeZone at RVA 0x30a35 checks alignment of the segment
pointer and block size. It permits trailing bytes in the segment.
The existing WINWDM initialization matches that case. XP
ExInterlockedExtendZone at RVA 0x6fbdf forwards the status of
ExExtendZone, including STATUS_UNSUCCESSFUL for an unaligned segment
length or address. A segment large enough for its header but too
small for a block can still extend a zone. Apply that path on
Windows 95. Retain the checked overflow bound on carved size.

ReactOS: ntoskrnl/ex/zone.c rejects unaligned initial lengths, which
differs from the free XP binary. xHCI98: no zone implementation.

### Processor features

The XP entry at RVA 0x32e3c checks the system feature table. Keep
WINWDM's WDM 1.20 opt-in and use
the XP PF indices with CPUID and CR4 for the machine and OS-enabled
features. On Windows 95 also read the live CR0.EM bit for emulation,
including the CPUID-less 486 case. Probe the Intel signature in
CPUID leaf 1. Refuse the binding for potentially affected P5
signatures before model 1 D1 (0x517) and through model 2 B5
(0x524). See Intel's Pentium Processor Specification Update
242480-024, erratum 23 and the corresponding stepping tables.

Class C applies to the FDIV result on those parts. Retail Win95
lacks a ring-0 x87 context and exception ownership facility usable
by WINWDM (see the floating-state section above). An empirical
divide can corrupt the native VM's saved state or route an x87
exception to its handler. The signature alone does not establish
the result. Refuse the import on those CPUs through the ordinary
loader path.

ReactOS: ntoskrnl/ex/sysinfo.c uses the published system feature
table. xHCI98: no corresponding processor-feature query.

### Timer resolution

Replaced on Windows 95 by design record 0184, section 5; what follows is what this record first said.

The WDK requires the active system period in 100 ns units. The XP
entry at RVA 0x170411 clamps requests to the HAL limit and calls
the HAL when reducing the current period or releasing the last
request, with native user requests included in the lifetime rules.
[WDK timer resolution contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exsettimerresolution)

Class C for the XP clock contract. Windows 95 DDK VTD.H offers
Get_Interrupt_Period and Begin/End_Min_Int_Period. They arbitrate
native requests but accept/report whole milliseconds and cannot
provide or represent the XP HAL's finer increments. WINWDM's
10 ms callback is a software timeout. Reprogramming PIT channel 0
outside VTD would change the running VMM clock without updating
its timer accounting or respecting native requests. Refuse this
binding in the Windows 95 loader. The nominal tick remains the
software scheduler increment.

ReactOS: ntoskrnl/ex/time.c keeps kernel and overall request counts
and only restores the default after the final holder.
xHCI98: records 15 and 18 resolve the native export on NT and
leave the 98/Me poller on its ordinary timer without it.

### Time conversion

XP subtracts active bias in ExSystemTimeToLocalTime (RVA 0x3e017)
and adds it in ExLocalTimeToSystemTime (RVA 0x2465f), including
in-place conversion. Both WDK entries permit calls at any IRQL.
[WDK UTC to local](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exsystemtimetolocaltime)
[WDK local to UTC](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exlocaltimetosystemtime)

Windows 95 stores ActiveTimeBias in minutes at HKLM's
System\CurrentControlSet\Control\TimeZoneInformation
(Microsoft KB 320034). WkPlatRegOpenKey and WkPlatRegQueryValue
can open/read that key using the VMM's registry mutex. The VMM
registry call can block and can require a retry on a native worker.
It cannot run in a conversion callable at any IRQL. A boot snapshot
or polling would leave a window after a time-zone change where
an elevated caller receives a stale bias. The current scheduler's
system time and absolute deadlines also use a local CMOS epoch.

Class C for immediate native bias publication at arbitrary IRQL.
The Win95 ring-0 registry interface has no change notification
that publishes a coherent active bias with the system clock.
Intercepting registry writes or calling the registry in the
elevated path would either miss clock changes outside the intercepted
path or reenter a service that can block. Refuse both Windows 95
bindings through the ordinary unresolved-import path.

ReactOS: ntoskrnl/ex/time.c updates a resident active bias and adds
and subtracts it in the conversion functions.
xHCI98: no corresponding time-zone conversion.

### UUID creation

XP ExUuidCreate at RVA 0x1071cd reserves values from a timestamp
range and copies the clock sequence and node from cached state.
It sets version 1 at 0x507240. The no-valid-node branch at RVA
0x131873 returns 0x40020056 (RPC_NT_UUID_LOCAL_ONLY). The WDK
also documents STATUS_RETRY and success with a globally valid node.
The returned timestamp and node are version-1 fields.
[WDK UUID contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-exuuidcreate)

The existing Windows 95 refusal is made explicit. An equivalent
allocator still needs durable sequence and node state, rollback
handling and a trusted node seed. A volatile generator could repeat
values after a reboot or clock rollback. The persistent generator
is feasible. The Windows 95 DDK's SHELL_CallDll can also reach
native RPC from an appy-time callback after the Windows shell is
ready. That option would need a resident queue and coverage for
early starts, retry and teardown. The UUID row remains unfinished.

ReactOS: ntoskrnl/ex/uuid.c in the 0.4.16 release archive uses a
cached version-1 timestamp range and persisted sequence and reports
local-only when the node cache is invalid. The file is absent from
the selectively extracted reference tree. xHCI98: no corresponding
kernel UUID generator.

### Batch 6 checks

vmm_sync_test checks initialization when the pool refuses every
request, tagged-owner validation, ownership isolation across two
native gateway threads and explicit release using the first thread's
identity. vmm_wdm_test checks both lookaside prefixes, reserved
depth, default pool callback arguments, cached-entry counters,
adaptive depth and deletion. vmm_mem_test checks initialization with
trailing bytes and interlocked extension of valid empty and invalid
segments. The new fixtures fail against the corresponding batch 5
implementations.

vmm_approx_test checks the CPUID/CR4 features, the CR0 emulation
result with and without CPUID, and refusal for an ambiguous P5
signature. vmm_95ke_test checks the executive lookup on both VMM
4.00 and 4.03 with the appropriate opt-in and checks the 4.10 bypass.
A build with the old clock-stub fallthrough fails the binding test.

The MSVC 6.0 VMM build compiled and linked. All six release VMM
images passed their import allowlists. The text check passed.
The full WSL make -C src check run exited successfully, including
the DESKTOP Setup policy fixture. The focused VMM fixtures also
passed after the final loader and layout changes.

## Batch 7

### Review findings

1. WkSchedEntry explicitly sets Thread on both paths. WkPlatAllocate
   requests HEAPZEROINIT, so the old production allocator already
   supplied NULL. The lifetime code now owns the initialization and
   works with a nonzero allocation. vmm_sched_test poisons the entry
   allocation on a non-95 VMM and exercises failure and teardown.
2. Both header writes are required. WkObjectCreate sets the signature,
   reference count, kind and destructor in WK_OBJECT_HEADER immediately
   before the returned body. initHeader makes the separate dispatcher
   header at Thread->Header, including the wait-list head and signal
   state. It cannot modify the preceding object header.
3. The paged and nonpaged initializers retain listAllocate and listFree
   when the corresponding loader lookup fails. vmm_wdm_test hides both
   services and uses the resulting callbacks.
4. All popList uses are in allocateFromList and emptyLegacyList.
   allocateFromList uses the fast mutex on the 95 paged path and
   masks interrupts on the legacy and nonpaged paths. emptyLegacyList
   masks each pop. The only pushList caller is the paged free path,
   which holds the same mutex on 95 and masks interrupts on legacy
   VMM. The NPaged allocation/free inlines call ExInterlockedPopEntrySList
   and ExInterlockedPushEntrySList, supplied by the portable routines
   with the VMM interrupt mask through the service hooks. The NPaged
   deletion path calls allocateFromList with a null mutex. There is no
   unprotected popList/pushList caller.
5. The 95 owner transfer resolves the owner and commits the move with
   the interrupt mask held. A shared slot with a reservation keeps that
   reservation and moves only its holds. If another slot is needed,
   it allocates outside the mask and revalidates before publishing the
   replacement table. The legacy transfer remains on its own path.
   vmm_sync_test inserts an acquisition when interrupts are restored
   after a transfer by a caller with no hold. The older code could
   transfer the newly acquired hold.
6. The 95 interlocked zone extension invokes wkExExtendZone with the
   UP lock held. The shared extender rejects a segment smaller than
   its header before subtracting and rejects a used size larger than
   the remaining TotalSegmentSize space before writing. It counts
   only whole blocks and allows a valid empty segment. The legacy
   wrapper tests the raw bytes and requires at least one block. That
   distinction is covered by the existing vmm_mem_test.
7. No code consumed the private resources95 list. Its only walk
   unlinked entries at deletion. Reinitializing an inline resource
   could create a cycle and orphan the entries below it. The 95
   resource descriptor now owns its state directly, so it leaves no
   global pointer when deleted. ExDeleteResourceLite still releases
   an expanded owner table. vmm_sync_test initializes one inline
   resource twice and deletes an earlier resource before it.
8. The old 95 initializer already gave an initial Depth of 4 and
   MaximumDepth of 256 through makeList. It did discard the hint.
   A zero hint uses 256. A nonzero hint supplies MaximumDepth and
   clamps the initial target and every scan to that maximum. The
   XP image reading in batch 6 (RVAs 0x2f941 and 0xdd1df) shows, on
   the retail binary, a starting Depth of 4 and a fixed maximum of 256
   that ignores the caller's hint. This lane honors the
   caller hint as requested. vmm_wdm_test covers default growth, both
   initializers with a custom ceiling, and a ceiling below four.
9. The ratio uses a 64-bit numerator and caps misses at calls.
   The latter also bounds the subsequent increase calculation if
   inline accounting samples disagree. vmm_wdm_test checks an
   interval of 4,294,968 misses, which wrapped the old numerator.
10. The exclusive recursion and each shared owner's hold count
    are now ULONG, including across conversion. The compact aggregate
    counts active shared owners, bounded by table capacity. XP's
    ERESOURCE ActiveCount is a SHORT in the x86 declaration and is
    distinct from the recursive OWNER_ENTRY count. vmm_sync_test
    takes 65,537 exclusive holds, converts them and releases them.
    Epoch needs only to distinguish adjacent grants. A counted
    waiter that spans a grant holds one unit of Granted until it
    takes its share. Granted bars the next exclusive acquisition,
    which is necessary before another release or conversion can
    advance Epoch. A counted waiter therefore cannot span a full
    wrap. The waiter's comparison is an inequality and also works
    across an immediate wrap from 65535 to zero.

Intel Pentium Processor Specification Update 242480-041 marks the
invalid locked-operand issue separately from the floating-point divide
issue. The affected entries are erratum 52 for the 60/66 MHz parts,
erratum 81 for the main Pentium and MMX table, and erratum 70 for
OverDrive. The main table clears myB2, signature 0582h, while myA0
and the earlier MMX steppings are affected. GenuineIntel family 5
uses an interrupt-masked UP implementation of the XP atomic export
except for the documented fixed signature. The WDK requires its three
operands to be resident. The CPUID CX8 feature answer still describes
the available instruction. vmm_approx_test distinguishes early P5,
MMX, OverDrive and myB2 at dispatch and checks hit and miss results.
[Intel specification update](https://www.ardent-tool.com/CPU/docs/Intel/Pentium/spec_update/242480-041.pdf)
[WDK interlocked routine](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exinterlockedcompareexchange64)

### Executive exports

These Win95 bindings supersede the batch 6 refusals and retain the
WDM opt-in gate.

- The native registry read of ActiveTimeBias at Init_Complete
  interprets four bytes as signed minutes and publishes a resident
  signed 100 ns bias under the UP interrupt mask. The two conversions
  take a masked snapshot and support in-place conversion at any IRQL.
  The first published bias also puts the CMOS-derived scheduler epoch
  on the UTC scale. Later updates change only the local conversion.
  The worker refresh is requested at one-second intervals. When
  VWIN32 supplies no file thread, the backend uses CONFIGMG
  Call_At_Appy_Time in a native context. The VMM control-message
  table offers no timezone-change notification. A change is picked
  up on the next periodic read, subject to worker or appy dispatch
  and registry availability. Once a value has been read, a failed
  refresh keeps it. Until the first valid read, the imports refuse.
  The registry value is owned by Windows Date/Time setup.
  vmm_approx_test models an unavailable registry, both signs and
  encodings, in-place conversion and retention on a bad read.
- ExSetTimerResolution counts TRUE requests and removes one on each
  matching FALSE, with unmatched FALSE leaving the count at zero.
  Every call reports the current VTD_Get_Interrupt_Period in 100 ns
  units, converted from integer milliseconds. KeQueryTimeIncrement
  still describes WINWDM's 10 ms virtual scheduler tick, which is
  independent of the measured VTD period. Windows 95 has no NT
  HalSetTimeIncrement facility for selecting and reporting an exact
  NT system interrupt increment. VTD_Begin_Min_Int_Period and
  VTD_End_Min_Int_Period offer whole-millisecond native requests
  shared with the rest of Windows. This binding observes the active
  period without adding VTD requests or programming the PIT.
  vmm_approx_test exercises paired and unmatched calls and actual
  periods changed by the modeled host.
- ExUuidCreate writes a version-1 UUID from system time plus the
  1582-to-1601 epoch offset. Each nonadvancing system-time sample
  increments the boot-local sequence. The emitted timestamp
  advances by one 100 ns unit if the clock would repeat a timestamp,
  including across sequence wrap. The boot-local node comes from
  a timing-seeded PRNG using PIT samples and TSC when present. It
  carries the multicast bit and always returns RPC_NT_UUID_LOCAL_ONLY
  (0x40020056). There is no durable sequence or hardware node query.
  The timestamp inherits the VMM system clock, including its
  millisecond precision and its initial CMOS estimate. vmm_approx_test
  checks the ABI guard, epoch, version, variant, node, equal and
  backward samples, and resumed forward time.
- The processor feature export caches the 4195835 / 3145727 test at
  Init_Complete when CPUID reports x87. With interrupts masked it
  checks CR0.EM, temporarily clears TS and selects native x87
  exception mode to avoid the documented no-wait IRQ13 window. It
  saves the 108-byte x87 state with FNSAVE, runs with reset control
  and exception masks, restores the state with FRSTOR, and restores
  the original CR0 and interrupt flags. CPUs without CPUID skip the
  probe. CR0.EM still answers the live emulation query. The host
  fixture tests cached results and the no-CPUID gate. The MSVC VMM
  build assembles and links the privileged path.
  [Intel architecture manual](https://cdrdv2-public.intel.com/874240/325462-090-sdm-vol-1-2abcd-3abcd-4.pdf)

ReactOS: the 0.4.16 release archive's ntoskrnl/ex/uuid.c was read for
the version-1 field layout, clock rollback and local-only return.
No implementation was copied. Its cached range and persisted
sequence differ from this boot-local implementation. For the other
services see the behavior references in batch 6. xHCI98 has no
equivalent UUID, bias or FDIV service. Its timer thread resolves
ExSetTimerResolution on NT.

### Batch 7 checks

The poisoned scheduler allocation failed on the batch 6 scheduler.
The old lookaside code failed the fallback, ceiling and overflow
assertions. The old resource code failed the unmask and recursion
assertions, then hit the test bound on its registry cycle. Restoring
the batch 6 executive bindings made the new conversion, timer, UUID
and P5 feature checks fail. Restoring the old atomic export selection
also failed the affected P5, MMX and OverDrive dispatch checks.

The MSVC 6.0 VMM build compiled and linked and all six release images
passed their import allowlists. The object code retains the timer
request increment and guarded decrement. The x87 instruction
sequence, run in a 32-bit host harness without the privileged CR0
and interrupt instructions, returned no erratum and preserved a
live x87 value and the control word. The native entry check
covers the CONFIGMG bias callback and its assembly thunk. The full
WSL make -C src check run passed with the rebuilt VMM images. These
are host and build checks. The x87, registry and timer paths have not
been read in a Windows 95 guest.

## Batch 8 - run-time library exports

These additions await independent review.

### Integer division

The XP x86 kernel image with SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf
was read with objdump -p and objdump -d at virtual addresses
004040cd, 0046a703 and 0046bb63. Both callable divide exports treat
their operands as unsigned and call the same noncontinuable status
raise with STATUS_INTEGER_DIVIDE_BY_ZERO before writing a remainder.
The signed DDK inline form of RtlLargeIntegerDivide is a separate
interface. Windows 95 uses the existing arithmetic and hosted status
dispatcher once its exception segment is ready. The host fixture
checks both bindings, high-bit operands, optional remainder and
status delivery before a remainder write.
ReactOS: sdk/lib/rtl/largeint.c uses signed arithmetic in the extended
routine. xHCI98: no implementation of either callable export.

### Assertion

The image's RtlAssert at 0046848c calls the interactive routine at
00468278. Its choices include break, ignore and termination of the
current NT process or thread. Windows 95 DDK VMM services
Test_Debug_Installed and In_Debug_Chr expose a native debugger and
console. There is no current NT process or thread to terminate when
a WDM callback runs over a foreign VMM context. Terminating that
native context could kill unrelated work or the shared System VM
thread. RtlAssert is refused through the existing missing import
path on Windows 95. ReactOS: sdk/lib/rtl/assert.c breaks under a
debugger. xHCI98: src/hcd.h and src/uas/uas.h explicitly avoid a
checked assertion macro that imports RtlAssert. The loader fixture
checks the refusal on the 95 editions and the fallback elsewhere.

Amended by [record 0178](0178-wdmhda-below-98.md), section 4.1: on
the 95 editions too, RtlAssert reports the assertion and returns, the
ignore answer, as WDMHOST.SYS does on NT. The break and terminate
choices stay out of scope for the reason above. The loader fixture now
checks the binding on both editions.

### Counted copy and GUID formatting

The NT counted Unicode copy clears Length for a NULL descriptor.
A present empty descriptor also terminates the destination if a whole
WCHAR fits. The host fixture distinguishes the two with a sentinel.
The XP GUID export at 00504d36 writes the lengths before allocation,
stores the returned pointer and formats lowercase hex through the
format at 00504db0. The host test covers the spelling and a forced
allocation failure. ReactOS: sdk/lib/rtl/unicode.c contains the
counted copy and sets GUID descriptor lengths before allocation.
xHCI98: neither export is implemented there.

### First clear run

The XP export at 0046825d calls the forward search with a starting
index of zero. The helper writes SizeOfBitMap on a miss, including
zero for an empty bitmap, as seen at 00440143 and 0044f99d. An x86 instruction read of XP and Windows 2000 SP3 confirmed
the write on empty and entirely set bitmaps. The Windows 2000
SP3 image has SHA-256
5ea6eeda1732c4a1ad633d6442fbbc80c5fdce9357953a0c6d85a5deed13660a.
The implementation is retained.
ReactOS: sdk/lib/rtl/bitmap.c also delegates to the forward search.
xHCI98: no equivalent export.

### Unicode uppercase, compare, prefix and hash

The XP RTM, SP2 and SP3 x86 system copies of l_intl.nls have SHA-256
92b1e77db32dce923bad4bb59fb7233c9270b01859da0b07e0ee1da50dd6dcf7.
Read little-endian words starting at byte 4. For each WCHAR above
007Ah, use the high byte as the first index, then add the middle
nibble to the word found there, and add the low nibble to the word
at that second index. Add the last word to the original WCHAR
modulo 65536. For ASCII only a-z change, by -32. Record the observable
mappings as intervals and deltas in xpuppercase.h. The Windows
binary and its table representation stay outside the tree. The
65536 returned WCHARs in order, serialized little-endian, hash to
19442bdd7623101de9e217a943b103283406ff96d332f6e7ca4e1fe06e111a53.
The host test checks the entire domain and edge cases such as Greek
and Cyrillic case pairs, embedded NULs and identity mappings.

The XP image uses the table at 0048fc30, 0048fcc2, 00496f13,
004c3990 and 004bb550. Uppercase strings allocate exactly the
counted size, preserve the byte count, process whole WCHARs and
omit termination. Compare returns the byte-length difference for
an equal common prefix. Prefix accepts an empty counted prefix.
Hash zeros a valid output for an invalid algorithm when the input
descriptor is present, and uses X65599 for algorithms 0 and 1.
The Windows 95 bindings use these rules and keep the existing
opt-in requirement for prefix. ReactOS: sdk/lib/rtl/nls.c and
unicode.c were read for table indexing and counted strings. Its
hash does not establish full non-ASCII folding. xHCI98: no local
implementations of the six entries.

### Range lists

Below WDM level 6.00 the Windows 95 resolver supplies eleven range
exports through `WkVxd95RangeLookup` (src/kernel/vxd_range.c):
RtlInitializeRangeList, RtlFreeRangeList, RtlCopyRangeList,
RtlAddRange, RtlDeleteRange, RtlDeleteOwnersRanges, RtlFindRange,
RtlIsRangeAvailable, RtlGetFirstRange, RtlGetNextRange and
RtlInvertRangeList. RtlMergeRangeLists is not supplied (record 0090).
RtlGetLastRange is declared by the XP DDK but is not an ntoskrnl.exe
export on 2000 or XP, so it is not supplied either.

The lists use the Windows 2000 and XP DDK ntddk.h layouts. Each entry
is its own pool node on the list's ListHead, in ascending start order.
Entries are never merged or grouped; this representation is this
implementation's own (retail keeps overlapping entries in a group node,
which iteration flattens to the same order). The behaviour below is the
retail XP SP3 behaviour; the addresses are the ones read (see
Provenance).

- Add and conflict. A start above the end gives
  STATUS_INVALID_PARAMETER; the entry is allocated next
  (STATUS_INSUFFICIENT_RESOURCES on failure). Two entries conflict when
  they overlap and are not both shared; ADD_SHARED marks the new entry
  shared. Without ADD_IF_CONFLICT an add that would conflict with any
  entry gives STATUS_RANGE_LIST_CONFLICT and the list, its count and its
  stamp are unchanged. With ADD_IF_CONFLICT the entry is added. Flag bits
  other than ADD_IF_CONFLICT and ADD_SHARED are ignored, not refused.
- Conflict bit. An add with ADD_IF_CONFLICT sets RTL_RANGE_CONFLICT on
  the new entry and on every entry it conflicts with. A delete clears
  the bits of the entries joined to the deleted one through overlaps and
  sets them again for each pair still in conflict, so after every add
  and delete each entry's bit is set exactly when it conflicts with another entry.
  RTL_RANGE_SHARED never changes after the add.
- Order. An entry goes after every entry with a lower or equal start,
  so equal starts keep insertion order.
- Serialization and the stamp. No range function takes a lock (retail
  allocates entries from a paged lookaside list and takes none); the
  caller serializes every call on a list, callbacks included. Each
  successful add and each deleted entry advances the stamp by one; free
  leaves it; copy takes the source's. RtlGetNextRange returns
  STATUS_INVALID_PARAMETER for a changed stamp and writes nothing. The
  scans of RtlIsRangeAvailable and RtlFindRange step with
  RtlGetNextRange and ignore its status, so a list changed by the
  caller's conflict routine is not reported: the scan stays on the entry
  it was at and asks about it again. RtlIsRangeAvailable then returns
  whatever that gives. RtlFindRange in retail keeps asking while the
  routine keeps excusing that entry; once it refuses it, the window
  moves below the entry and, unless the new candidate is below the
  minimum (STATUS_UNSUCCESSFUL), retail's walk stays on an entry that no
  longer overlaps and never returns. Here that last case returns
  STATUS_UNSUCCESSFUL (deviation 2 below). A routine must not change the
  list.
- RtlIsRangeAvailable always returns STATUS_SUCCESS and does not check
  the start against the end. An entry overlaps the window when, if the
  start is at or above the entry's start, the entry's end is at or above
  the start, and otherwise the end is at or above the entry's start. An
  overlapping entry is excused by SHARED_OK with a shared entry, the
  attribute mask, NULL_CONFLICT_OK with a NULL owner, or, asked last,
  the caller's routine.
- RtlFindRange returns STATUS_INVALID_PARAMETER for a zero length, a
  minimum above the maximum, a window shorter than the length, a minimum
  plus alignment that overflows, or a first candidate (the top of the
  window aligned down) below the minimum. The scan walks from the last entry down; at a blocking entry the candidate
  becomes that entry's start minus the length, aligned down, and the
  walk goes on from that entry. A start below the length or a candidate
  below the minimum gives STATUS_UNSUCCESSFUL.
- Deviations from retail, both in RtlFindRange: (1) a zero alignment
  faults in retail (it divides before testing it); here it gives
  STATUS_INVALID_PARAMETER. (2) After the routine has changed the list,
  a walk stuck on an entry that no longer overlaps the window never
  returns in retail; here it gives STATUS_UNSUCCESSFUL. The host test
  checks both.

An empty iteration returns STATUS_NO_MORE_ENTRIES and a NULL range. Copy
refuses a target with a non-zero count, takes the source's flags, count
and stamp and appends the entries; on an allocation failure it frees the
target, which keeps the source's stamp. Inversion adds each gap of the
64-bit space with RtlAddRange, in ascending order, nothing for an empty
source; the first failing add ends it and the gaps already added stay.
src/qa/vmm_range_test.c checks each rule.

Provenance: rewritten clean-room. The sources read were the Windows
2000 DDK and Windows XP DDK ntddk.h range-list declarations and the 2000
DDK ntstatus.h; ReactOS 0.4.16 sdk/lib/rtl/rangelist.c (read for
behaviour; no code taken); the Windows 2000 and XP ntoskrnl.exe export
lists; and a capstone disassembly of the retail Windows XP SP3 x86
ntoskrnl.exe, file version 5.1.2600.5512, 2,188,928 bytes, SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf, image
base 00400000. Every rule above (add, conflict bit, order, stamp and
serialization, the ignored flag bits, the RtlIsRangeAvailable,
RtlFindRange, copy and inversion results) was taken from that
disassembly at these RVAs: RtlAddRange 0ECED5, its entry allocation
0ECE87, list insertion 0ED28F, overlap handling
0EE616 with the refusal test at 125D2C, group insertion and conflict
marking 0EE4AB; RtlDeleteRange 15B284 and the group rebuild 0E6530;
RtlDeleteOwnersRanges 0ED94D; RtlFreeRangeList 0ECD3F;
RtlInitializeRangeList 0FCB5B; RtlCopyRangeList 0ECE21 (failure
125D01); RtlInvertRangeList 15B3C4;
RtlGetFirstRange 0C346D; RtlGetNextRange 0C3403; RtlIsRangeAvailable
0F46E7 and its scan 0ED4C2 (overlap test 0EEC0C, routine call 125D11);
RtlFindRange 0ED545 with its retry at 0E64BD. No lock or spin-lock
import is called by any of them. The first clean-room draft of this
implementation was specified in part from this record's earlier
description of the replaced implementation. Every rule of the final
implementation was then re-derived from the retail disassembly above,
and the earlier description was not used for any of them. No earlier
implementation of these functions was read. The 95 RTM and OSR2
range-list readings of the rewrite are `rangecr2-rng-rtm-a1` and
`rangecr2-rng-osr2-a1` (WINWDM.386
`ba489145aa084496cc46fc2d79c3ac39d488279fcdfe7a147d513207e5cebe1e`,
WWRNG.SYS
`4633f3384a50e4660218606d7c02ca563d295855801ed874af66e1ffa82f3b7b`):
40 checks, 0 failures, and the 47 lines identical to the Windows XP SP3
reference; see
[wdm-120-98-family](../testing/wdm-120-98-family.md#range-lists-95-nt-31-to-40-the-98-family-and-windows-xp-sp3).
The image read predates deviation 2, which changes WINWDM.386 only in
a path the probe's routine never reaches (it does not change the list).
xHCI98: no range-list implementation.

### ANSI comparison and conversion

Windows XP x86 RtlUpperChar at 004cb685 and Windows 2000 SP3 x86
at 004bf681 use signed CHAR comparisons. Bytes 80h through FFh
return unchanged. ASCII a-z fold. The supported CP1252 mapping
leaves the remaining ASCII punctuation and DEL unchanged. The XP
comparison at 0055cdf5 uses that fold and unsigned byte subtraction.
RtlUpperString at 004f47a3 also calls it per byte. Thus the reported
high-byte case-pair defect does not reproduce on these x86 kernels.
ReactOS: sdk/lib/rtl/nls.c performs extended lookup and differs from
these x86 branches. xHCI98: no private ANSI uppercase or compare
implementation.

Windows 95's installed KERNEL32.DLL references
HKLM\SYSTEM\CurrentControlSet\Control\Nls\CodePage and the installed
SYSTEM.DAT has ACP set to 1252 on the English base used here.
The Win95 DDK VMM service table provides ANSI registry operations
and no RTL NLS tables. Read ACP at Init_Complete before the initial
PnP load pass. Bind the four counted ANSI conversion and sizing
exports only for the measured CP1252 table. Unknown, missing or
unsupported ACPs reach the existing missing-import path instead
of getting a mismatched conversion. The differing CP_1252.NLS
file format on Windows 95 needs its own reader or a verified
provider for additional code pages, including DBCS.
[Windows 95 code-page file selection](https://scripts.sil.org/cms/scripts/page.php?id=nrsiupdate08&site_id=nrsi)

The XP RTM and SP2 copies of c_1252.nls have SHA-256
e2634ee32da7977d762d2d45be2053309ee718572a7d8bb0034180dc1b0b6b76.
The file stores a 256-word byte-to-WCHAR map at byte 28 and a
65536-byte WCHAR-to-byte map at byte 546. Record the nonidentity
decoded characters and the observable single-byte best fits as
intervals and deltas, with 3Fh as the remaining default.
The XP export at 004b83f9 publishes Length even when the target
cannot fit the terminator and leaves its bytes alone. The binding
also requires a whole terminator for an odd byte capacity. The export
at 004a633b publishes Length, truncates to room left before the
terminator when MaximumLength is nonzero, and returns overflow.
Allocation initializes both lengths and sets Buffer NULL on
failure. The two sizing relatives return the counted size plus
one terminator. ReactOS: sdk/lib/rtl/nls.c and unicode.c describe
table layout and conversion. xHCI98: no local conversion or sizing
implementations of these four names.

### Registry table and key helpers

The WDK RtlCheckRegistryKey contract closes an explicitly supplied
handle. For RtlCreateRegistryKey, open the parent before asking
VMM to create the final component, so a missing ancestor does not
produce new keys. The Windows 95 Rtl helpers open the native
HKEY_CURRENT_USER root for RTL_REGISTRY_USER and pass the resulting
handle through the existing key operations. This selects the
active Windows 95 profile, including a default hive selected by
Windows. Windows 95 has no NT token or impersonation SID mapping.
The VMM registry operations also lack a Unicode namespace. An
unrepresentable Unicode name cannot be translated with replacement:
different keys or values would alias. The existing ASCII registry
boundary still applies.

For named queries, REQUIRED allows a supplied default. Treat a
callback's STATUS_BUFFER_TOO_SMALL as success while keeping that
status for a short DIRECT output. Apply the updated XP TYPECHECK
contract before interpreting a DIRECT output's storage type and
use the low byte of DefaultType for the default. Continue to use
the VMM MULTI_SZ walk. TOPKEY restores the base before an
ordinary query. The Windows 95 path expands percent-delimited
variables from an explicit Unicode environment and honors
NOEXPAND. Implicit process environments and caller-specific
access checks remain incomplete.
ReactOS: sdk/lib/rtl/registry.c was read for handle ownership and
query processing. xHCI98: src/hcd_ctl.c, src/uas/uas_fdo.c and
src/cm/cm_reg.c provide callbacks to the system query routine.
[WDK query contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlqueryregistryvalues)
[WDK key check contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlcheckregistrykey)
[WDK key creation contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlcreateregistrykey)
[WDK registry write contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlwriteregistryvalue)
[WDK registry deletion contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtldeleteregistryvalue)

### Non-temporal prefetch

The XP x86 entry at 0040403d starts as a return. Processor
initialization at 005d88dc enables the alternate body when the
streaming feature is present. The enabled body issues PREFETCHNTA
once at the supplied address, even for a zero byte count, and
continues at the discovered cache stride while bytes remain.
Use CPUID SSE and the XP cache-distance selection available from
Intel leaf 2 and the AMD extended L1 data-cache leaf. The resident
instruction does not load into a register or use SIMD state.
ReactOS: ntoskrnl/ntoskrnl.spec declares the fastcall entry.
xHCI98: no analogous non-temporal prefetch routine.

### Version facts and comparisons

The Windows 95 retail and OSR2 system hives provide VersionNumber
4.00.950 and 4.00.1111 respectively and a SubVersionNumber value
under Software\Microsoft\Windows\CurrentVersion. Read and validate
the running installation's values at Init_Complete. Publish the
Win32 Windows platform ID and actual build and suffix. For the
extended shape the Win95 client maps to workstation, with zero
NT suite bits and zero NT service-pack ordinals. OEM releases
remain in the build and suffix. Refuse both imports if the
running installation's basic facts cannot be read.

Compare build, platform and product independently, and compare
major, minor and service-pack ordinals hierarchically using the
leading selected comparison, including equality, with independent
suite AND or OR.
ReactOS: ntoskrnl/rtl/misc.c and sdk/lib/rtl/version.c were read
for the extended result and verification. xHCI98: src/cm/cm_oscnt.c
finds the system export dynamically and uses its build when found.
[WDK version query](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlgetversion)
[WDK version verification](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlverifyversioninfo)

### Caller addresses and stack walking

XP RtlGetCallersAddress at 004021a0 follows two ancestor EBP
frames and independently writes zero for missing addresses. Source
the Windows 95 bounds from the active hosted scheduler or gateway
stack. Validate the whole saved frame before reading its return
address and require forward movement. A call on a foreign native
stack has no published WINWDM bounds and returns zero addresses.
ReactOS: the x86 RTL exception helpers are reference for stack
capture. ntoskrnl/rtl/libsupp.c uses thread bounds and adds a trap
frame and a TEB for a user walk. xHCI98: no local implementation.

RtlWalkFrameChain remains unresolved. XP at 0042c709 supports
a user-mode walk using the active thread's NT trap frame and
TEB. Windows 95 Get_Cur_Thread_Handle and VMM client registers
do not provide a referenced NT user address-space snapshot
and corresponding bounds. Reading a user or foreign stack
from an unrelated VMM event can address a different context.
The hosted kernel-only bounds used for caller addresses do
not establish that part of the contract.

### Volume names

RtlVolumeDeviceToDosName remains unresolved. XP and the WDK
require a DOS name for the particular referenced volume object.
Windows 95 exposes DOS drive letters through IFSMgr and IOS.
An authoritative association between those names and each
WINWDM volume DEVICE_OBJECT would require a MountMgr equivalent. Assigning a letter by object
name or enumerating drive letters can return a different
volume after replacement or removal. A future mapping needs
authoritative volume identity and lifetime tracking for the
hosted and native stacks. ReactOS: ntoskrnl/io/iomgr/volume.c
queries the mount-device and MountMgr with synchronous requests.
xHCI98: no local implementation of the export.
[WDK volume-name contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-rtlvolumedevicetodosname)

### Batch 8 checks

The host fixtures cover software divide raises without remainder writes,
the two assertion binding modes, all WCHAR uppercase inputs, CP1252
best fits and buffer outcomes, range mutation and allocation failure,
version facts and comparisons, registry handle ownership, explicit
environment expansion, caller frames and prefetch stride. Replacing
the current behavior with the former divide sentinel, assertion
binding, missing range binding, limited Unicode fold or empty-copy
handling failed the corresponding host check. A forced GUID allocation
failure also checks all three descriptor fields.

MSVC 6.0 compiled the changed VMM sources and JWlink linked the VMM
images. The supplied Windows NASM stalled. A WSL NASM build reused
the prior VMM exception assembly object for unchanged wkseh.asm
after NASM rejected its duplicate declaration. All six release
images passed their import allowlists. The prefetch object contains
the PREFETCHNTA instruction. Windows 95 guest readings of the new
bindings remain outstanding.

The WSL host suite passed with a Linux-only PATH. In the normal
PATH, the Windows DESKTOP Setup policy runner stalled. The
Linux-only run used that fixture's built-in skip, and the three
PortCls media cases also skipped because their media were absent.


## Batch 9 part B - Windows 95 memory, clocks and registry names

These additions await independent review. XP x86 addresses below refer to
the free SP3 image identified in batch 3. The Windows 95 loader vetoes the
refused imports before any shared implementation can supply them. The PE
linker uses the existing missing-import record for each refused name.
MmGetSystemRoutineAddress uses the same kernel and HAL lookup and returns
NULL for those names. Reject an odd byte length, a length beyond
MaximumLength and embedded NULs before passing a counted name to the loader.
Matching retains the loader's ASCII case folding.

### Cache types, protection and residency

Windows 95 DDK NEW95DOC/KERNEL.DOC, _PageAllocate, _CopyPageTable,
_PageModifyPermissions, _PageCommitPhys and _MapPhysToLinear, and
INC32/VMM.H describe the available operations. _PageAllocate with PG_SYS
and PAGEFIXED gives locked RAM and supports physical limits and alignment.
_CopyPageTable only copies PTEs. _PageModifyPermissions takes PC_USER and
PC_WRITEABLE with PC_STATIC for an eligible static page. None controls
PCD, PWT or PAT. _PageCommitPhys has no cache argument. The existing
MmMapIoSpace path uses _PageReserve and _PageCommitPhys. It owns the
reserved VA but gains no cache-attribute operation from those services.

The existing contiguous allocation and free pair now binds on Windows 95
as class B. _PageAllocate(PG_SYS, PAGEFIXED) supplies cached contiguous
RAM and _PageFree releases its handle. The allocator honors the physical
limits and boundary multiple for MmCached. XP also supports other cache
types. The Windows 95 allocator returns NULL for every other type, and
the corresponding free accepts only a matching cached allocation and
length. No conflicting alias is created.

XP x86 at 0045F85E rejects an unmapped MDL before decoding protection and
at 0045FAFA returns STATUS_INVALID_PAGE_PROTECTION for invalid protection.
The WDK specifies STATUS_NOT_MAPPED_VIEW for an unmapped MDL.
STATUS_INVALID_PARAMETER_2 belongs to the separate MmAdvanceMdl path.
The refusal table gives the Windows 95 protection limits.

MmIsNonPagedSystemAddressValid binds through the existing WdmApproximate
opt-in as class B. XP can check system mappings across the kernel.
Windows 95 answers TRUE only for addresses inside live WINWDM contiguous
allocations made with PG_SYS and PAGEFIXED. Other addresses, including
foreign or other WINWDM pages that are actually resident, return FALSE.
The query leaves residency unchanged. Searched: _PageCheckLinRange and
_PageQuery report commitment and, for _PageQuery, permissions.
_LinPageLock and _LinPageUnLock establish and remove a pin. They do not
query a pre-existing pin. _CopyPageTable gives the present bit used by
WkPlatPageFrame. It gives no documented permanent lock bit, and a present
page may still be pageable. _GetPhysPageInfo reports installed physical
pages. _PageGetAllocInfo reports allocation totals. _PageGetSizeAddr
requires a page allocation handle and returns size and linear address.
These services cannot classify arbitrary system addresses as nonpageable.
ReactOS: ARM3/mdlsup.c and ARM3/iosup.c cover the analogous MDL and
physical mapping interfaces. xHCI98: no replacement host memory manager
was identified in the existing source reading.
[WDK MDL protection contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-mmprotectmdlsystemaddress)

### Page-backed MDLs, reservations and address data

Explicitly initialize Next, Process, MappedSystemVa, StartVa and ByteOffset
in MmAllocatePagesForMdl before returning the header. The physical range,
zeroed backing pages and partial allocation already follow the existing
allocator. The host fixture poisons the header allocation.

Windows 95 rejects a zero reservation tag as XP's branch at 004F27B8
does. Attempt large reservations through the available arena, with an
explicitly empty mapping state. Capture the free decision under the
reservation list lock. The valid unmap and reuse path remains the existing
one. Wrong tags and frees of mapped reservations are diagnosed locally.
XP's invalid-use bugcheck and PTE tag masking remain differences.

VMM.H defines MAXPRIVATELADDR as 7FFFFFFFh, MINSHAREDLADDR as 80000000h
and MINSYSTEMLADDR as C0000000h. Use NT's 64 KiB probe gap in the private
arena for stable typed data cells: MmHighestUserAddress = 7FFEFFFFh,
MmUserProbeAddress = 7FFF0000h and MmSystemRangeStart = C0000000h.
The VMM shared arena still has its original access policy.
ReactOS: ARM3/mdlsup.c describes reserved mapping ownership. xHCI98:
the controller uses host allocation rather than implementing the
address-space split.

### System size, verifier and image paging

XP x86 MmQuerySystemSize at 004302C2 reads a cached classification.
The client initialization branches at 005D9D63, 005E6F27 and 005D9DEA
use small through 1300h physical pages, medium below 2000h and large
from 2000h. Windows 95 DDK KERNEL.DOC says _GetSysPageCount has no
meaningful value. _GetFreePageCount reports mutable pressure. Count RAM
with _GetPhysPageInfo at Init_Complete, bisect partial spans to exclude
holes, and stop at the large threshold.

XP x86 returns zero from MmIsDriverVerifying at 00434D54 without a
verifier bit. With Verifier off, MmIsVerifierEnabled at 004E2073 clears
the output flags and returns STATUS_NOT_SUPPORTED. MmAddVerifierThunks
at 0054C908 returns STATUS_NOT_SUPPORTED without reading the table.
The existing disabled-state implementations already give these answers.

XP MmPageEntireDriver returns the containing image base, or NULL when
there is none. MmLockPagableDataSection returns a section handle.
MmLockPagableSectionByHandle, MmUnlockPagableImageSection and
MmResetDriverPaging return void and change reference counts or restore
default section policy. WINWDM pins its PE images: every section is
resident from mapping to unload and is never paged.

The section locks keep their contract on that basis. A lock guarantees
that the section stays resident and usable at any IRQL until the
matching unlock. The handle is opaque and is only passed back to
MmLockPagableSectionByHandle and MmUnlockPagableImageSection. Residency
already holds for every hosted section, so the shared table binds
MmLockPagableDataSection, MmLockPagableSectionByHandle and
MmUnlockPagableImageSection on Windows 95 as a resident-image fallback.
The Windows 95 loader keeps the whole PE allocation locked until
unload. Balanced nested locks, and a relock after the final unlock,
therefore keep the section resident. The supplied address is the
opaque token for the three routines, so two addresses in one section
can give different tokens. The final unlock never makes the section
pageable again. All three calls require IRQL <= APC_LEVEL; the locked
section may be used at a higher IRQL. wdf01000.sys imports all three,
and record 0084 uses this resident-image form for KMDF on Windows 95.

Before record 0187, MmPageEntireDriver and MmResetDriverPaging stayed
refused. The shared MmPageEntireDriver returns the address it was given,
not the containing image base or NULL. Answering exactly needs a loader
lookup from an address to its hosted image, which the shared table does
not have.
Amended by record 0187: the Windows 95 loader now answers both from its
own list of mapped images, MmPageEntireDriver with the base of the image
that holds the address or NULL, MmResetDriverPaging by returning, and
neither name is refused there any more.
ReactOS: ARM3/sysldr.c supplies image-level paging operations. xHCI98:
no hosted image pager was identified.

### Windows 95 refusal table

The service lists checked are the Windows 95 DDK INC32/VMM.H,
INC32/VMM.INC, INC32/VWIN32.H and INC32/IFSMGR.INC. Service semantics
come from NEW95DOC/KERNEL.DOC, DOCS/KERNEL/KERNEL.DOC and
NEW95DOC/STORAGE.DOC. Each row names the missing facility.

| Imports | Searched and result |
|---|---|
| MmAllocateNonCachedMemory, MmFreeNonCachedMemory | searched: _PageAllocate and _PageFree own cached RAM. _PageCommitPhys and _MapPhysToLinear offer no cache selector. _ModifyPageBits is for V86 pages, _CopyPageTable only reads PTEs, and _PageModifyPermissions changes user and writable permissions. _MapFreePhysReg and _UnmapFreePhysReg are obsolete. No alias-coherent noncached RAM allocation and release facility. |
| MmMapVideoDisplay, MmUnmapVideoDisplay | searched: _MapPhysToLinear keeps the alias until shutdown. _PageReserve, _PageCommitPhys, _PageDecommit and _PageFree can own the alias lifetime but do not select a video cache type. _ModifyPageBits is for V86 pages and _MapFreePhysReg and _UnmapFreePhysReg are obsolete. No video mapping facility can guarantee the requested cache type and coordinate existing aliases. |
| MmProtectMdlSystemAddress | searched: _PageQuery checks mapping state. _PageModifyPermissions controls PC_USER and PC_WRITEABLE, with supervisor read-only dependent on CR0.WP. It cannot deny supervisor reads or control execute permission. _ModifyPageBits is for V86 pages. _PageDecommit destroys the live alias. No protection transaction preserves the MDL mapping with the requested access policy. |
| MmPageEntireDriver, MmResetDriverPaging | served since record 0187, as the amendment above says; the search made before it: _PagerRegister registers a new pager, _PageChangePager affects caller-owned pages and pagers, and _PageCommit commits a reservation. _PageQuery describes a range without PE ownership or its section policy. No hosted PE pager preserves loaded image fixups, imports and section lifetimes. |
| MmMapUserAddressesToPage | searched: _GetCurrentContext identifies the current VMM context and is marked do not call. _ContextSwitch and _PageAttach are private VMM operations. _PageAttach needs a reserved, uncommitted target. _LinPageLock pins existing frames, and _PageReserve and _PageCommitPhys can only establish new owned mappings. No supported atomic replacement of existing user mappings in a referenced native address space. |
| MmMapViewInSessionSpace, MmUnmapViewInSessionSpace | searched: Get_Sys_VM_Handle identifies a VM. _ContextCreate, _ContextSwitch and _ContextDestroy are private VMM operations. _PageReserve and _PageDecommit manage mappings without NT session scope or rundown. VWIN32_GetCurrentProcessHandle is local to VWIN32 and identifies a native process without a section or session identity. No NT session view arena. |
| MmMapViewInSystemSpace, MmUnmapViewInSystemSpace | searched: _PageReserve, _PageCommitPhys and _PageDecommit manage virtual ranges over known frames. _PagerRegister installs callbacks for a caller-owned pager. IFSMgr_Ring0_FileIO provides file I/O with native file handles. None resolves the supplied NT section object, maintains its coherent backing, or owns its fault and teardown contract. |
| MmSecureVirtualMemory, MmUnsecureVirtualMemory | searched: _PageCheckLinRange checks commitment. _LinPageLock and _LinPageUnLock pin frames without guarding the original VA and its protection against native operations. _PageModifyPermissions can change access but does not guard it. Begin_Critical_Section serializes critical work without publishing a persistent range guard. No guard participates in every native protect, unmap, free and exit path. |
| KeSetBasePriorityThread | searched: Get_Thread_Win32_Pri and Set_Thread_Win32_Pri query and set absolute native priorities, with the setter clearing timed boosts. Adjust_Thread_Exec_Priority boosts the native thread. Get_Time_Slice_Info reports VM scheduling state, and Get_Cur_Thread_Handle and Get_Next_Thread_Handle name native threads. These act on the shared carrier, without XP process-relative priority, saturation, or individual hosted ready queues. |
| KeRegisterBugCheckReasonCallback, KeDeregisterBugCheckReasonCallback | searched: Fatal_Error_Handler and Fatal_Memory_Error report terminal failures. VWIN32_BlueScreenPopup displays an error, and Hook_NMI_Event and Install_Exception_Handler receive hardware or exception events. None supplies crash-time reason dispatch, dump buffers, and callback rundown. |
| RtlAssert | searched: Test_Debug_Installed detects the optional debugger. Out_Debug_String and In_Debug_Chr provide output and input without the NT assertion continuation protocol. Fatal_Error_Handler terminates, and VWIN32_SysErrorBox can prompt without an interrupt-safe assertion contract. No XP checked-assert break, ignore and termination protocol. |
| RtlWalkFrameChain | searched: Get_Cur_Thread_Handle and Get_Next_Thread_Handle identify native threads. _VWIN32_Get_Thread_Context gets native thread registers but does not authenticate the current ring-0 stack and user stack bounds against an NT trap frame. _CopyPageTable checks presence only, and Validate_Client_Ptr validates a client pointer without identifying frames or stack limits. No authoritative native stack bounds and safe walk across contexts. |
| RtlVolumeDeviceToDosName | searched: IFSMgr_Get_Drive_Info and IFSMgr_Ring0GetDriveInfo start with a DOS drive. IFSMgr_RegisterMount, NotifyVolumeArrival, NotifyVolumeRemoval and QueryVolumeRemoval operate on native filesystem volume identities. IFSMgr_ParsePath resolves names. No service establishes the reference and removal lifetime linking a hosted DEVICE_OBJECT to an IFSMgr volume. |

ReactOS: ARM3/section.c demonstrates integration with section and
address-space ownership. xHCI98: no corresponding NT VM services were
identified.

### Scheduler and processor rows

Publish KeTickCount and return KeQueryTickCount from the same sample.
The high-low-high stores and the sample share one interrupt mask. A host
test inserts a later query when that mask is restored. The hosted tick
remains 10 ms. KeQueryPerformanceCounter uses VTD_Get_Real_Time
(INC32/VTD.H, service 0005:0007), the 64-bit PIT-based counter. Its
frequency is 1193182 Hz. Sample and update the nondecreasing floor under
one mask. The fixture checks low-word rollover and a backwards sample.
XP HALs may select a different counter and report its corresponding rate.

Cache the XP shared-data alignment from CPUID at executive initialization.
Start at 64 bytes, recognize Intel legacy descriptors 79h through 7Ch
and the AMD extended L2 line size. The Intel 128-byte case is tested.
KeInitializeTimer, KeInitializeTimerEx, KeNumberProcessors,
KeQueryActiveProcessors and the hosted UP KeFlushQueuedDpcs barrier are
already implemented. The DPC barrier applies to the hosted NT queue.

KeQuerySystemTime binds to WvKeQuerySystemTime as class B. It returns
100 ns units with 1 ms VMM Get_System_Time resolution. The base is the
boot-time CMOS RTC read at one-second precision, adjusted to VMM time
zero and corrected by the first available ActiveTimeBias. The
millisecond tick count is extended across its 32-bit rollover. With the
base fixed, samples are nondecreasing. The first bias correction can
step the result if obtained after a call. The clock can drift from UTC
with the VMM timer and does not follow later wall-clock corrections.
Searched: VTD_Get_Date_And_Time gives live date and milliseconds without
a documented asynchronous calling guarantee. Get_System_Time and
VTD_Get_Real_Time provide elapsed time only.

KeQueryRuntimeThread binds as class B. XP reports the thread's kernel
ticks and returns its user ticks separately through the output pointer.
On Windows 95, each WINWDM thread runs in kernel mode on a VMM carrier.
Sample _GetThreadExecTime for that carrier at slice entry and exit and
include the active slice when queried. This excludes time while another
VMM thread runs and excludes waits between hosted slices. It includes
interrupt or native work that VMM charges to the carrier during a slice.
Convert accumulated milliseconds to hosted 10 ms ticks and return zero
user ticks. The 32-bit accumulated milliseconds wrap. Outside hosted
slices the existing shared system thread accounts for pass overhead
only. Per-gateway thread records have no separate runtime accounting.

Searched: NEW95DOC/KERNEL.DOC's Timing Query Services documents
_GetThreadExecTime as callable at interrupt time with 1 ms resolution.
_GetLastUpdatedThreadExecTime gives the same native total at about 50 ms
precision. Neither splits user and kernel time or sees hosted slices.
Get_Cur_Thread_Handle identifies the carrier and Get_Next_Thread_Handle
enumerates native threads. Get_Execution_Focus and Get_Sys_VM_Handle
identify VMs. Get_Time_Slice_Info reports the current VM and counts
of scheduled and idle VMs.
Get_VM_Exec_Time and Get_Last_Updated_VM_Exec_Time count VM execution
across threads. Get_System_Time and VTD_Get_Real_Time count system
elapsed time. INC32/VMM.H has no per-mode thread time service.

KeSynchronizeExecution already runs the routine at the hosted
SynchronizeIrql and excludes the ISR on UP. VMM masks all hardware
interrupts for that operation. The host does not implement selective
preemption by higher DIRQL hardware interrupts. VPICD does not expose
an NT priority-mask transaction spanning all registered interrupt
sources and their owners.
ReactOS: see the timer, dispatcher and callback references in batch 2.
xHCI98: src/pfw/nt/pfw_nt.c calls the native performance counter with
its returned frequency.

### Batch 8 refusals and Windows 95 registry names

Unsupported ANSI code pages still refuse the four counted RTL
conversion and sizing imports. IFSMgr provides a filesystem
conversion, with loss and truncation indicators, but does not supply
the XP byte-to-Unicode, best-fit and default-character tables or its
DBCS lead-byte behavior. The known Windows 95 file format differs
from XP's. Additional pages require measured XP-compatible tables
and selection. Guessing via host ACP or substituting IFSMgr would
bind a different mapping and sizing contract.

Windows 95 registry names use UniToBCS and BCSToUni with BCS_WANSI.
The Windows 95 DDK NEW95DOC/STORAGE.DOC and INC32/IFS.H specify
byte counts and the EDX:EAX flags and length. Reject loss,
truncation and embedded NULs. Reject paths whose encoded byte
separators differ from the input, because the current ANSI path
bookkeeping cannot distinguish a DBCS trail byte from a separator.
Value names use the measured name length, including for Unicode
output. Registry string data still follows its previous conversion.
The host registry fixture models the Euro character and a loss.
ReactOS: sdk/lib/rtl/nls.c and sdk/lib/rtl/registry.c use native NT
conversion and key routines. xHCI98: src/cm/cm_reg.c uses native
registry callbacks.

### Batch 9 part B checks

Native focused checks passed for the loader policy and physical range
count, registry names, memory reservations and page-backed MDLs, WDM
routine lookup and clock counters, and the reentrant tick publication.
The Intel cache-descriptor fixture passed. The old registry, WDM and
reservation code reproduced the corresponding failures, as did the
old tick publication and the fixed 64-byte alignment.

The full scheduler fixture under the native Windows fiber adapter reported
stack-bound failures. Its focused tick test isolates the new test from
those stack checks. The loader fixture checks the restored bindings and calls the real
system-time routine across VMM tick rollover, including a repeated
sample. Restoring any of the old vetoes makes its binding check fail.
The focused native scheduler case checks that suspended carrier
time and hosted waits do not count, that an active slice can be queried
from another native thread, and that user time is zero. The old scheduler
fails that case. The native memory fixture checks cached contiguous
allocation and free, including cache and size mismatch, and checks
nonpaged validity before and after free and on foreign mappings. The VMM
thunk assembled. At commit 23124e3c the vmm group build passed
(WINWDM.386 SHA-256
1c18f0c2ca5f973e58e68ffb34058e2209acbc6486b9ead462c41fefe8e974bc), the
full make check exited 0. QEMU guest probes passed on RTM, OSR2 and
OSR2.1 with the default settings and `WdmApproximate=1`, and on OSR2.1
with `WdmApproximate=2`.
