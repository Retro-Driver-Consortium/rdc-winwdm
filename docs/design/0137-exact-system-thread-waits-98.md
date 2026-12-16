# 0137 - Exact system-thread waits on Windows 98 Second Edition and Me

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent review. The private ABI-2 provider,
pool and IRQ adapters, and drain and retry plumbing are implemented.
The production profile mask is zero and the 98 family keeps the native
WDM predicate. Stock emulator readings reproduce the fault. An opt-in
private candidate can collect provider readings on SE and Me. Live
profile qualification is pending. Record 0172 replaces the network adoption legs of the Windows 98 family thread-wait work.

This record proposes option B, a private wait target with native thread identity.
It amends [0042](0042-wdm-120-opt-in.md), sections 4.2, 4.6 and 4.9, and
[0083](0083-wdm-600-on-windows-9x.md), sections 4.2 and 4.3, for the 98-family
supplement.

## 1. The problem

Four workers in `rdc-usb-function-drivers` use
`IoIsWdmVersionAvailable(1, 0x10)` to choose a system-thread join
(`rdcuclwh.c:1551`, `rdcumswd.c:1591`, `rdcuasfd.c:585` and
`rdcuvdsm.c:1614`). They reference the startup handle with
`ObjectType == NULL`. The video worker requests `SYNCHRONIZE`, and the
other three request `THREAD_ALL_ACCESS`. They close the handle when the
reference succeeds and keep it for a handle wait when the reference fails.
Their lower-level paths use separate ended events.
A raised WDM 1.20 or 6.00 answer would make the 1.10 query TRUE.
The release interim in record 0042 keeps that query native on the 98 family.
`rdc-usb-windows` also has NDIS 5 worker teardown paths to read. Its issue
0023 records a separate EHCI controller worker's handle join.

The maintainers' scratch vendor audit screened imports from 123 distinct
images and checked call sites for a wait followed by a dereference of the
same object. The official
Realtek 1030.44.0531 driver for the T2UB Nano (Windows 7 x86, SHA-256 prefix
`2939cea2d204`) requests `0x1FFFFF` on creation, takes a native reference with
NULL type and `KernelMode`, and joins that object at stop with
`KeWaitForSingleObject` before `ObfDereferenceObject`. Other audited builds
from the same driver family show the same pattern. Some other images with
similar imports reference user events, and some candidates were unavailable
as extracted images. The audit establishes a caller of the join contract
independent of the RDC selector. It is a static reading, so it leaves the
actual 98-family loader binding and device stop path to be read in a guest.

## 2. What the native readings show

A native handle reference can return a valid NTKERN thread body even though
the VWIN32 wait path cannot safely join that body. The SE dump maps
`C00312EE` to VWIN32's sorted waiter insertion, at a load from the waiting
thread descriptor reached through an existing list node. The disposed
allocation and the path that left the link need a first-fault trace. The
threadwait lane brief (Task 1, WHY) gives `C0030BA2` as its Me reading.
The design source (`F-threadwait.md`, "Native objects and the fault") gives
only the candidate descriptor load at VWIN32 object `1+0x1476` for this
fault, so the absolute address cannot be checked against that source. The live Me opcode and
section mapping are unverified. The native UHCI removal rigs in
[the AVStream test record](../testing/avstream-native-rig.md) also recorded
both addresses during removal. Those traces do not identify every waiter or
show that every removal failure comes from a system-thread join. Read the
independently bracketed controller object and EHCI handle joins separately.

The stock SE and Me NTKERN export reading puts `ZwWaitForSingleObject` at
the same target as `KeWaitForSingleObject` on each system. The target reads
five arguments and returns with `ret 0x14`. The WDM Zw call takes three
arguments and requires `ret 0x0C`. Confirm the bound addresses and ABI in
the guest by inspection. The native alias is unsafe as a three-argument
dispatcher, including as a fallback. The fault in the object wait has no
dependency on that alias.

The stock WKTHWAIT emulator readings used the same probe image on each
system (SHA-256 prefix `87e628ce7eb5`). These are single independent
readings of each system. The jobs record the full output and images.

| System | Job | Observed |
|---|---|---|
| Windows 98 Second Edition | `thw-98se-s1` | A running worker's referenced thread body stalls the 300 ms single wait. The rig stops after 150 s without further output. Native create refuses `0x001FFFFF` with `C00000F0`. The bound Zw address equals the Ke address and returns with `ret 0x14`. |
| Windows Me | `thw-me-s1` | Same timed single-wait stall, create refusal and bound alias. |
| Windows 98 First Edition | `thw-base-s1` | Same timed single-wait stall, create refusal and bound alias. |
| Windows 95 RTM and OSR2 with WINWDM.386 | `thw-base-s1` | Both create masks succeed. Object joins succeed, the running single wait and poll return `0x102`, and the multi-wait returns the reference results for WaitAny and WaitAll. |
| NT 4.0 native | `thw-nt40-s4` | The same object and multi-wait behavior as Windows 95 with WINWDM. The bound Zw routine is distinct and returns with `ret 0x0C`. |

The 98-family baseline reaches neither the exited nor the multi-wait
leg. The handle leg remains unread everywhere. The stock probe exhausted
its eight worker slots before creating the handle-leg worker on Windows
95 and NT 4.0, yielding `C000009A`. The bound-address inspection on the
98 family establishes the alias ABI, and an actual handle wait remains
owed.

The SE and Me NTKERN image hashes are in
[the boot exceptions record](../testing/wdm-98-boot-exceptions.md).
`src/qa/vxd_export_tables.py` provides the export-table reader (LE, pushes,
dword). The Windows 98 DDK `VMM.H` and the Windows Me DDK `VWIN32.H` give
the control and wait service names. Use the Windows 2000 DDK `wdm.h` and
`ntddk.h` for types, wait and reference contracts and x86 declarations.
The native thread-to-wait-object mapping and lifetime are private to
NTKERN and VWIN32. The trace needs those facts to explain the failure.
The repair uses native event initialization and waits, with no private
thread body offsets in production.

## 3. The design

### 3.1 The overrides and their ABI

`WKW120.SYS` supplies these ten same-name overrides through private PE
exports that `WKW120.VXD` maps into a single `ntoskrnl.exe` table.

| Name | x86 ABI | Work of the wrapper |
|---|---|---|
| `PsCreateSystemThread` | stdcall, 28 stack bytes | Set up the record and call native creation with a resident start thunk. |
| `PsTerminateSystemThread` | stdcall, 4 stack bytes | For a bound SE/Me candidate worker, finish in the resident provider. Forward the original termination status. |
| `ObReferenceObjectByHandle` | stdcall, 24 stack bytes | Validate through native and retain the sidecar for a returned thread reference. |
| `ObReferenceObjectByPointer` | stdcall, 16 stack bytes | Forward access, type and mode to native and retain the sidecar for a successful thread reference. |
| `ObfReferenceObject` | FASTCALL, object in ECX | Forward the native reference and retain the sidecar for a thread reference. |
| `ObfDereferenceObject` | FASTCALL, object in ECX | Forward one native release without changing external retention. |
| `ZwClose` | stdcall, 4 stack bytes | Close through native and retire the matching handle association on success. |
| `KeWaitForSingleObject` | stdcall, 20 stack bytes | Substitute the event for a recognized thread body for the duration of the wait. |
| `KeWaitForMultipleObjects` | stdcall, 32 stack bytes | Substitute events in a private vector and make one native multi-wait. |
| `ZwWaitForSingleObject` | stdcall, 12 stack bytes | Validate the handle and wait on its qualified dispatcher target. |

The ABI sources are the Windows 2000 DDK 5.00.2195 kit selected by
`src/installer/build_msvc.py` through `--w2kddk` or `WK_W2KDDK` (default
`tools/ntddk`). The declarations for the waits on objects, thread creation
and termination, object references and close are in `inc/wdm.h` at lines
5935 and 5948, 7682 and 7694, 11445 through 11479, and 11848, respectively,
with corresponding declarations in `inc/ddk/ntddk.h` at lines 9670 and
9683, 12554 and 12566, 18329 through 18363, and 19159. For the stdcall
entries, each argument occupies a four-byte x86 stack slot under `NTAPI`
or the build's `-Gz` default. The two `Obf` declarations use `FASTCALL`
and return `VOID`. Both headers omit `ZwWaitForSingleObject`. The same
kit's `libfre/i386/ntoskrnl.lib` gives `_ZwWaitForSingleObject@12`,
confirming the 12-byte stack count for the three-argument call.

Check the native FASTCALL targets against the declared return contracts.
Forward both calls exactly once and preserve their native return contract.
Check decorated aliases, argument passing and stack balance on linked x86
code.

### 3.2 Native identity and lifetime

Each covered creation reserves a resident nonpaged record before calling
native. A DDK `KEVENT` at offset zero, with its size and alignment checked on
x86, is initialized clear as a native `NotificationEvent`. The record holds
the start routine and context, the creation generation, native identities
and ownership counts. Translate the exact create access mask
`0x001FFFFF` to `0x001F03FF`. Pass other masks, attributes, process and
client ID through and preserve the native create result. SE native
creation rejects non-NULL `ObjectAttributes`, `ProcessHandle` or `ClientId`
and accepts only zero or `THREAD_ALL_ACCESS` for `DesiredAccess`.
Only a separately qualified access emulation with verified native handle
enforcement could extend that contract. Never satisfy a restricted request
by publishing a full-access handle.

Keep the native handle local until bookkeeping is ready. The resident thunk
correlates the VMM thread and native body before it enters driver code.
Qualify starts and exits before the create call returns. For death before
thunk entry, prove that native creation cannot return success for a dead,
unassociated thread, or bind the creation generation before first
scheduling. Verify the association under nested creation and EDI reuse.
Without that proof the profile stays unqualified.

If later setup can fail and orphan the thread, hold the worker behind a
startup gate until setup commits. On setup failure the thunk enters the
native termination path without running caller code, and the creator
closes the private handle when safe.

Return the same native body and native reference as `ObReferenceObjectByHandle`
would return, preserving access, mode, type and handle information.
The stock reading with the DDK mask succeeds. The reference with
`0x001FFFFF` was outside the stock run. The refusal with that mask was
from native creation.
A reference translation has no demonstrated need. The isolated probe
records the original reference result with `0x001FFFFF` separately. The body
must still compare equal to the native current-thread pointer for that
worker. A private native reference anchors it for the lifetime of the sidecar.
The creator owns a registry pin while it obtains the anchor and either
transfers the reference to the record or releases it on setup failure.
Wrapper-owned handle waits hold a separate pin across native validation,
target probes, the wait and the matching native release.

A successful external routed acquisition of a tracked body permanently
retains its sidecar. A body-only release can belong to a native acquisition
even if a routed acquisition is still live. A native release can also
release a routed acquisition without calling the wrapper, and a driver can
transfer its reference to another caller. Forward every routed release
once to native. It supplies no proof for reclaiming the sidecar. Mark and
count retention once per record and emit a diagnostic on that transition.

Key handle associations by namespace, native body and generation. Pin the
association across native reference or close and its bookkeeping so that
close and reuse cannot change the record under an operation. Keep the
association on failed close. A routed object reference remains usable after
close, and an open handle can yield a reference after exit. The provider
must correlate the start body before it can escape to an external caller.
An external pointer acquisition overlapping publication keeps a matching
record alive through the acquisition's result. An unassociated handle
lookup defers reclamation until it can reject any alias of a tracked body.

Use a short IRQ-safe registry lock and drop it before native calls, free,
diagnostics or driver execution. A record with no successful external
routed acquisition is reclaimed exactly once after the creator, execution,
handle, active operations, waiters and pending notification release their
ownership. Each externally exposed record keeps one nonpaged sidecar
(including both events) and one native thread anchor for the lifetime of
the registry, even after the last external reference is released. The cost
grows with the total number of distinct exposed threads. Retained records
also extend registry searches.

Qualification still requires evidence that the anchor permits exit
notification and that native-only paths, duplicated handles and object
escape cannot bypass the association or reach an unsupported wait path.
Mixed release order and transfer require no reference pairing assumption.

### 3.3 Waits and handle validation

Pin each matched record across the wait. Other dispatcher objects keep
their native targets. Use a bounded, IRQL-safe private vector for the
multiple wait and pass the original count, order and wait blocks. A single
native multi-wait preserves the index of `WaitAny` and the atomic
consumption of other objects in `WaitAll`. The caller's vector stays
unchanged. Preserve wait reason, mode, alertability, timeout and native
status. Apply the DDK's wait IRQL rules, including blocking at up to
`APC_LEVEL` and zero-time polling at allowed higher IRQL.

A real `ZwWaitForSingleObject` runs at `PASSIVE_LEVEL`, validates and
references the native handle with `SYNCHRONIZE`, and uses `Executive` and
`KernelMode` for the wait. Release the temporary reference on every return
after acquisition and return the original wait status unchanged. The guest
must establish how rights, namespace, invalid handles and object types are
checked. A successful native reference alone does not prove access
enforcement. Qualify the vendor's `0x1FFFFF` create request as well as
the DDK `THREAD_ALL_ACCESS` case. An access translation needs evidence of
equivalent rights.

Global publication requires a genuine native handle-wait dispatcher or a
verified access-checked mapping for the waitable non-thread handle types,
including events, semaphores and the embedded wait target a file can
require. The similar own-backend code in `vxd_sched.c` and `vxd_file.c`
supplies no evidence of NTKERN layout. A tracked-thread-only dispatcher
can serve an isolated probe with the global table and level withheld.

### 3.4 Execution-stop witnesses

The round 4 QEMU readings for Windows 98 Second Edition and Me
(`thw4-98se-cand-on`, `thw4-me-cand-on`, E9 traces) showed
`0x1D` (`Create_Thread`) and `0x1E` (`Thread_Init`) for the
two probe workers and other threads. Neither trace showed `0x1F`,
`0x20` (`THREAD_Not_Executeable` in `VMM.H`) or `0x21`
(`DESTROY_THREAD`), even during a 90-second linger. On SE, subject
`0xC14CBDB0` was reused without an intervening exit message. On both
guests the ended waits returned `0x102` and the probe recorded four
failures. This closes question 1 for SE and Me: the candidate cannot
rely on VMM exit delivery for NTKERN worker return or explicit exit.

For bound workers in these two candidate profiles, the resident
`WKW120.SYS` continuation witnesses the end of owner execution. It
runs after the start routine returns or when that worker explicitly
calls `PsTerminateSystemThread` at `PASSIVE_LEVEL` (Windows 2000 DDK).
A bound worker whose gate aborts can also retire in the provider, since
the owner was never entered. The continuation uses the bound VMM subject
and native body. On thunk exit it resolves the live subject under the
registry lock and checks the exact start record and generation. Owner
entry still requires a successful bind at thunk entry and a run gate. It releases execution ownership and claims
the one completion signal under the registry lock, then sets `Complete`
with native `KeSetEvent(event, IO_NO_INCREMENT, FALSE)` outside the
lock. A pin covers the signal and retirement even if a woken waiter
closes the last handle. The continuation records `Signalled` and drops
the pin before passing the exit status to native termination.

The explicit candidate termination path must never return to the owner
once it publishes completion. If native termination unexpectedly returns,
park in the resident provider on a private, unsignalled kernel-stack
event (nonalertable `KernelMode` wait, as allowed by the Windows 2000
DDK). This can strand the native thread on that failure path. After a
normal start return, the provider thunk can return to the native
trampoline if native termination returns. Both continuations can run
after the owner context is freed and the owner image unloaded.

The VMM path still accepts `0x20` as an execution-stop witness and
`0x21` as execution retirement. It uses the control message's subject
EDI, which can differ from current EDI. A notification already claimed
by either path signals once, and a retired execution is no longer
indexed. A late callback for a retired execution cannot retire it
again. Raw callback ordering across subject reuse remains unproved.
Foreign threads and the Windows 2000 stub keep their existing behavior.
For a candidate worker killed before reaching the resident continuation,
including while still executing the owner routine, a VMM witness is
still required. Forced-exit delivery and death before thunk entry remain
unproved. A candidate worker that fails its entry bind, or leaves before the owner
call because the run gate or a witness stopped it, keeps its record indexed. On
SE and Me no destroy message retires it, so the record (not the thread) leaks.

The round 5 QEMU readings (`thw5-98se-cand-on`, `thw5-me-cand-on`, candidate
WKW120.SYS 8e55860a31df4e1bcf72ee606c104c8e3c8252c28ce0ec39ec298df338023176,
WKTHCAND.SYS 2d424bc9f6eeb5f8e1ea0feab3f9665d27e904877004b474751eddbd9e1be2ed)
ran the probe on first boot after staging, with the resident continuation for
both start-routine return and explicit termination. On both guests the probe
recorded no failures (`DONE failures 00000000`). The ended joins completed, the
live waits returned `0x102` at about 150 ms (0x97 to 0x9c ms elapsed), and a
foreign thread and a raw event were refused with `0xC00000BB`. These readings do
not cover a worker killed inside the owner routine. They also do not cover the
installed-driver second-boot context, where the stock VNETBIOS fault stopped the run.

The primary `WKW120.VXD` control path keeps its resident callback. It
preserves registers and flags, clears DF for C and restores it on return,
and returns carry-clear. The existing `WkW600DestroyThread` call still
runs exactly once for `0x21`. Thread readiness stays independent of the
6.00 platform handoff and VPOWERD, and the callback stays out of WKN51.

2. Repeat the round 5 qualification of the resident continuation in the installed-driver second-boot context,
   including its dispatcher context and immediate handoff to a blocked
   waiter. If a forced exit delivers a VMM witness, record its subject
   and current EDI, IF/DF, IRQL where safe and scheduler nesting.
3. The VMM path still defers signalling out of control context. Where
   exercised, measure the delay from `0x20` to signal and to `0x21`
   and check that a scheduling failure and retry produce one signal.
   For both candidate continuations, check finite waits, zero-time polls,
   active waits and `WaitAll` in the guest.
4. Verify immediate worker-context free and actual owner image unload
   after a successful join, including the lifetime of the native anchor.

### 3.5 Publication and the reported level

Prepare through a private primary-load handoff. Capture a typed immutable
vector of native originals from the bound SYS boot IAT via
`WkW120BootImport`. Where a prerequisite needs a one-name detector, prove
the address remains valid after the detector unloads. Validate resident
providers, service profile, native current-thread accessor and the Zw
dispatch prerequisites before exposing wrappers. Capture through the
public lookup could bind the wrapper recursively. Keep the existing
detector numbers and the Windows 2000 stub's public bindings.

The override group applies only to Windows 98 Second Edition (4.10.2222)
and Me (4.90.3000) with WDM option 1 or 2. The version screens candidates.
The actual NTKERN/VWIN32 provider and measured service profile qualify each
build. Option 0 keeps the ordinary bindings and native predicate.

The proposed Verify hook had no product implementation and no shipped
build ran it. Record 0150, section 4.8, adds the native provider check
to the private ABI-3 candidate's SYS preparation.

Windows 95 RTM and OSR2, Windows 98 First Edition, and NT 4.0 are
no-change controls. The group is absent on those systems. Extending the
override set to another OS requires a baseline reading that reproduces
the fault and a later design amendment with its own qualification.
`thw-base-s1` satisfies the baseline condition for First Edition. Extending
the override to it is an amendment for the maintainers (question 6).
All NT paths stay untouched under this record.

At the generated thread row, resolve and allocate the ten entries,
then call PELDR `AddTable` once with the sorted group. Require success
and a nonzero table handle. Activate together and publish one immutable
registered-name snapshot. Prove that `Device_Init`
excludes consumers across insertion, activation and snapshot publication,
including reentry, or provide loader serialization before enabling the
group. A reachable prepared Zw wrapper must already have its qualified
dispatcher. Static imports and `MmGetSystemRoutineAddress` must agree
after publication. For the thread group on 98, the registered lookup
precedes native common imports.

In the release interim (record 0042, section 4.2), Windows 98 First
Edition, Second Edition and Me keep the native predicate, including
lookups with a stale snapshot. The VxD uses the level row as an internal
tier marker and never registers its name. The option and ordinary set
completeness, including the additional 6.00 requirements for option 2 and
the existing refusal policy, determine the version-helper tier. The
reservation-generation checks still apply. Thread preparation,
activation and readiness do not change that tier or the native WDM
answer. The production thread profile mask is zero.

Maintainer question 2 is decided here. On failure or an unqualified SE
or Me profile, delegate the whole predicate, including 1.10, to native
while keeping ordinary opt-in exports subject to their existing rules.

Restoring a raised level would require a later decision after qualification
and guest readings. The proposed predicate would require successful
insertion and activation of the whole thread table, a complete active
snapshot and the existing reservation-generation checks, including on
refresh. It would answer 1.10 and 1.20 for both opted-in tiers, with 6.00
for option 2.

A clean preparation or insertion failure leaves ordinary exports usable.
If insertion or rollback leaves a live or uncertain table, retain its
storage, code, callback and native providers while resolving its state.
The snapshot describes any surviving complete table.
Static imports survive table removal, so keep every reachable lifetime
path resident while a binding, pin, callback or sidecar can reach it.
Controller unload does not tear down the thread table.

### 3.6 Implementation files

| File | Change |
|---|---|
| `src/kernel/wkw120thread.c` and private `src/kernel/wkw120thread.h` (new) | Implement the resident sidecar, lifecycle and ownership bookkeeping, and ten wrappers backed by the captured native originals. |
| `src/kernel/wkw120thread_platform.h` | Share the x86 ABI-2 platform prefix and callback types between SYS and VxD. |
| `src/kernel/wkw120thread_if.h` (new) | Declare the private SYS preparation, activation, readiness, control, drain and pool entry points and the wait wrappers. |
| `src/kernel/wkw120.c` | Capture originals through the boot IAT, bind the tagged nonpaged allocator and matching free on successful preparation, and keep the native WDM predicate independent of the thread snapshot. |
| `src/kernel/wkw120vxd.asm` | Dispatch the subject EDI and messages `0x20` and `0x21` through the resident bridge, retain the existing `0x21` 6.00 callback and provide separate candidate callbacks for drain and timeout-based retry. |
| `src/kernel/wkw120vxd.c` and `src/kernel/wkw120vxd.h` | Define the private group and platform handoff. Register the group atomically with rollback and retention handling. Withhold the level name. |
| `src/kernel/wkw120vxd_plat.c` | Screen the primary SE and Me load, resolve private SYS services, and build the resident handoff only for a qualified candidate. Adapt IRQ save and restore and coalesce requests with an independent retry wake. |
| `src/installer/mkw120sys.py` | Generate and check the private PE aliases, their x86 decorations and the boot import contract. |
| `src/installer/wkw120list.py` | Emit one sorted group before the level row and check that existing detector IDs stay fixed. |
| `src/installer/build_msvc.py` | Compile and link the sidecar and wire the production, trace and guest probe builds. |
| `src/mk/w120.mk` | Wire the host test into `make check` and add source, header and generator dependencies and an x86 ABI check. |
| `src/qa` | Add `wkw120thread_test.c`, keep the stock probe in `wkthwait.c`, add the private `wkthcand.c` fixture with its explicit import contract, and extend `wkw120vxd_test.c`, `wkw120plat_test.c`, `wkw120_test.c` and `wkw120_vxd_control_test.py`. Extend the host DDK shim as the tests require and check the probe and product import lists. |

### 3.7 Private SE and Me candidate

Build the paired SYS and VxD and the `WKTHCAND.SYS` fixture with
`--thread-wait-candidate --out <separate-folder> w120 wkw120vxd`. The switch
is off by default and refuses release paths. With option 1 or 2 and the
existing SE or Me version screen, the VxD prepares and activates a private
ABI-3 descriptor. The fixture imports the existing private PE aliases from
the resident WKW120.SYS and uses native entry points for its own events.
The candidate does not add a PELDR kernel override or publish the names in
the public lookup snapshot. The WDM predicate stays native. Option 0
withholds the candidate. Stock WKTHWAIT continues to exercise the ordinary
system bindings.

The candidate classifies wait objects by a pinned sidecar and uses only
its native completion event as the wait target. Untracked bodies, unknown
dispatcher objects, mixed waits containing either, and handles without a
matching tracked thread all refuse. This also keeps untracked thread
bodies away from the native wait when no general native classifier is
available. The fixture can exercise timed and completed single waits and
two-thread WaitAny and WaitAll, and can bracket the private Zw wait with a
live handle. It records the large-mask reference result independently.
After attempting creation it stays resident until reboot, since results
from the candidate waits cannot establish that its worker code is safe to
unload.

The candidate tests `IoGetCurrentProcess` from the boot IAT as a namespace
key and checks the native handle information for `SYNCHRONIZE`. It requires
a matched body and generation across the native call. The Zw wrapper
refuses when inactive, outside PASSIVE_LEVEL, or when the acquired reference
does not report the required access. Native errors propagate directly.
Handle table identity, key lifetime, and native access enforcement still
need separate guest readings. An unresolved private close stays pending
in its owner namespace. A failed creation with no key may leave its native
handle open and makes ownership uncertain.

A third event lets the private create wait up to one second for its exact
resident thunk if the native call returns before the thunk binds. The
creator keeps the handle private until identity and the anchor agree.
The candidate also accepts VMM witnesses as in section 3.4. For raw
subject EDI on `0x20` and `0x21` it queues a
`Schedule_Global_Event` drain and tries `Set_Global_Time_Out` after a
rejected submission or incomplete drain. If both reject a wake, the
registry keeps work pending and increments `WkW120ThreadRetryRejected`.
A later control can try again. A routed wait can signal its pinned
completion event after the recorded stop, even if the drain is still
queued. A missing stop witness leaves the event clear.

These are candidate hypotheses. The guest work includes live provider
identity and residency, pool release and IRQ context, handle table identity
and access enforcement, positive classification and mapping of other targets,
start and stop correlation, deadline-safe delivery and retry, and lifetime
closure. Global publication and a raised WDM answer require separate
qualification. The fixture's private route does not supply that evidence.

The separate `--thread-wait-trace` build retains the same zero mask. It
records the last 64 raw VMM controls from `0x1D` through `0x21` with subject
EDI and entry flags. With the guest stopped, locate
`WkW120ThreadTraceEntries` and `WkW120ThreadTraceNext` using the linked
`WKW120.map`. The trace performs no native wait or release. Correlating
these inputs with native return, current identity and scheduler state
still requires the guest probe.

## 4. Compatibility and limits

Native scheduling, handles and object identity stay in place. The
referenced pointer is the native thread body and the event is private
to the intercepted wait. Ordinary exports, refused imports, the
remove-lock group, unrelated aliases, existing Setup options, and 6.00
platform limits keep their existing rules. The Windows 95 and 3.x
backends and NT paths keep their present implementations. The design
changes future bindings by registering a table. System files and
already-bound imports stay as they are.

Foreign threads need a stable identity and retained exit state of their
own. At an intercepted boundary a positively identified foreign thread
without a qualified wait target requires an explicit unsupported result.
A reachable unhandled thread path blocks the level claim for that
profile. The wrapper cannot infer thread identity from arbitrary pointers.
Native-internal joins, earlier bindings and per-image resolvers can
bypass the group. A native body returned to the caller therefore still
requires a routed wait. Aliased handles, object escape and unmanaged
references require their own evidence. The proposal covers the qualified
join paths, with the historical AVStream teardown requiring its own
regression reading.

## 5. Readings required

- **Host checks.** Add `src/qa/wkw120thread_test.c` to `make check`.
  The sidecar calls native routines through the captured originals vector.
  The host test supplies fakes through that vector for native creation,
  execution, close, object management and dispatch. Exercise create and
  allocation failure, setup failure, start before create returns, exit before
  publication, and pre-thunk destruction. Cover normal return, successful and
  failed native termination,
  forced exit without `0x1F`, cross-thread callback context, duplicate and
  late control messages, and EDI reuse. Assert exactly one persistent signal
  and no signal while the worker can still execute driver code or while
  native termination can still fail. Exercise deferred delivery and
  reference ownership on all branches, including mixed bindings, typed
  pointer references, and references retained after close. Exercise a
  native acquisition released through the routed path before close, stop,
  destroy and drain, then wait on the surviving routed reference. Also
  exercise native release of a routed reference, transfer between callers
  and exact-once reclamation after wrapper-owned acquisitions. Cover handle
  reuse, failed close, concurrent and late waits, mixed `WaitAny` and `WaitAll`,
  rights and non-thread forwarding. Check x86 calling conventions. Extend the
  generator, VxD, platform and SYS tests for one thread table before the
  internal tier marker, native WDM answers, absent prerequisites, partial
  failure and retention, stale snapshots, static/dynamic agreement, and
  unqualified profiles. Check the linked import lists, boot IAT and WKN51
  and Windows 2000 boundaries.
- **Matched guest probes.** Before the change, run the same probe against
  the stock or v1.3 baseline on SE, Me, Windows 95 RTM and OSR2, Windows 98
  First Edition, and NT 4.0. After the change, repeat that probe on Windows
  95 RTM and OSR2, First Edition, and NT 4.0 as no-change controls. Verify
  the override group is absent on each of those systems.
- **Native Windows 2000 and XP controls.** Run the same probe with native
  bindings on both systems to record existing handle and object join
  behavior as a control for the SE and Me VWIN32 fault and repair.
- **SE and Me candidate readings.** Read the enabled group at options 1
  and 2 on SE and Me only. On those two systems also read option 0 and a
  deliberately withheld group as controls. Compare static and dynamic
  bindings and verify native answers to the 1.10, 1.20 and 6.00 queries
  during the interim. Read the lifecycle and ABI questions in section 3,
  including object identity, close before object
  wait, timed, alertable, late and concurrent waits, mixed multi-waits,
  non-thread handle waits and actual unload/reload. Confirm that repaired
  joins give VWIN32 the private event. Record bindings, options, provider
  and probe hashes, timings, status and any first-fault evidence for each
  baseline, control and candidate run.
- **Existing removal rig and released class drivers.** If a later
  decision restores the level, rerun the SE/Me crash-capture rig with
  the level published and the unpatched FD
  class driver, recording the 1.10 selector and the disable, remove and
  reload results. Read the four released RDC class-driver selectors with
  1.10 TRUE, and the NDIS 5 workers of `rdc-usb-windows` where the fixture
  exposes the device path. Record the EHCI handle join and native-UHCI
  AVStream removal as separate legs, with teardown and image unload
  outcomes. An isolated probe pass does not close either leg.
- **T2UB Nano loader route.** Read the official Realtek 1030.44.0531 driver
  on the supported miniport route on both SE and Me. Verify the route's
  binding of the ten names using actual IAT and resolver addresses as
  applicable, including any native-first or direct PE lookup in
  `src/ndis/wkn6load.c`. If the route bypasses the table, qualify a reviewed
  change to that route before counting it, preserving unrelated NDIS
  bindings. Read association, traffic, stop, disable, removal and reload,
  including the worker's actual join and dereference. Record any leg the
  fixture cannot reach as owed.

Put guest and emulator readings in a new test record. The consumers of the
level and lookup changes are records 0042 sections 4.2, 4.6 and 4.9 and
0083 sections 4.2 and 4.3, the `rdc-usb-function-drivers` 1.10 selectors,
and the `rdc-usb-windows` NDIS 5 workers.

## 6. Questions for the maintainers

1. Is option B, retaining native object identity and repairing waits on
   qualified loader paths, the required contract for this lane?
2. **Decided in section 3.5.** The native predicate remains in force on
   unqualified SE and Me profiles under the ordinary opt-in export rules.
3. If safe exit delivery or full non-thread Zw dispatch cannot be
   qualified on one build, should that build stay at its native level
   and keep the isolated probe as the only use of the thread dispatcher?
4. Is a targeted miniport resolver change in scope if the T2UB Nano's
   supported route bypasses PELDR registration?
5. Are the matched probes, old crash rig, unpatched class drivers and
   actual T2UB Nano stop and reload readings the promotion criteria?
   Should the roadmap record a separate task for any control that
   reproduces the fault?
6. Should a later design amendment extend the override to Windows 98 First
   Edition now that `thw-base-s1` reproduces the baseline fault? The
   amendment needs its own provider and route qualification.
