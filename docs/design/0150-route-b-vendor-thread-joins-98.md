# 0150 - Route B vendor system threads and their joins on Windows 98 Second Edition and Me

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent review. The first design review of this
record did not agree it (one High and three Medium findings); the independent
code review of the implementation (verdict MERGE) found each of those findings
met, and the delta review of the default flip (verdict MERGE) agreed the flip.
Its questions were decided by the recommended option under the standing
instruction (delegated). Implemented and on by default; the replay of the cut
kit's non-trace images on 98 Second Edition and Me is owed (section 6.1).
Roadmap task 6.27 (route B on the 98 family). Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

This record answers record [0137](0137-exact-system-thread-waits-98.md)'s
question 4 for one image: the T2UB Nano's supported route (route B on the 98
family, record [0119](0119-ndis6-route-b-98-family.md), of the routes of
record [0089](0089-ndis6-stubs-routes-b-c-d.md)) binds its kernel imports
through the PE-loader companion and so bypasses the thread table that record
0137 registers. It proposes a targeted resolver change in `WKN6R.SYS` for
that one fingerprinted image, served by record 0137's private ABI-3
provider. It amends record 0137, section 3.7, only so that a route-only
switch, unlike the diagnostic candidate, may be a release build once this
record's guest legs pass. It amends no other decision of 0137: the
production profile mask, the
native WDM predicate and the public lookup stay as 0137 leaves them. It adds
to 0137's code route-only branches in the create and reference wrappers
(sections 4.3 and 4.4), an owner tag on the thread record and two private
probe operations (sections 4.6 and 5). It adds one assembly entry, which
`AGENTS.md` ("Coding style") asks a record for.

## 1. The problem

On Windows 98 Second Edition, route B binds the official Realtek
1030.44.0531 driver for the Archer T2UB Nano (`RTWLANU.SYS`, Windows 7 x86,
9,730,040 bytes, SHA-256
`2939cea2d2041c9b82fbe34463ecd061a9a828609363ac2f097f31b85cd891d0`) natively:
`bindImage` (`src/ndis/wkn6load9x.c`) resolves its `ntoskrnl.exe` names
through `companionFind`, which reads the companion's NTKERN-bound IAT cells
through `WK51_NATIVE_FIND` (`src/kernel/wkw120vxd_plat.c`).

The vendor's create helper (call at RVA `375bc6`) passes access
`0x001fffff`, an `OBJECT_ATTRIBUTES` of length `0x18` with `OBJ_KERNEL_HANDLE`
only and every other field zero, and NULL process and client. The retail SE
`NTKERN.VXD` create entry refuses any non-NULL attributes pointer with
`C00000F1` (only the pointer is tested), and any mask other than 0 or
`0x001f03ff` with `C00000F0` (static reading of the retail image; record
0137, sections 2 and 3.2, for the mask). A route B trace of the real image on SE logs
three such refusals during a DriverEntry that then returns success.

Making the create succeed is not enough. The vendor references every thread
it starts with `0x001fffff`, NULL type and `KernelMode`, keeps the body, and
joins it with an indefinite `KeWaitForSingleObject` followed by
`ObfDereferenceObject`. Record 0137 (section 2) shows that a native wait on a
referenced running thread body stalls or faults in VWIN32 on SE, Me and the
first edition. A create-only wrapper would move the failure from DriverEntry
to halt, initialize-failure unwind and unload.

## 2. What the vendor image does

Static disassembly of the image above (RVAs, preferred base `0x10000`). No
new guest run stands behind this section.

**Creates.** One helper at `375bc6` starts the three DriverEntry workers
(`dirp_processing_thread`, `fwctrl_request_evt_handler`, `potx_thread`)
and, on the successful initialize path, the generic-request worker
(`genreq_handler_thread`). All use start routine `375b04`, which checks a stop
byte, runs the work callback, and calls `PsTerminateSystemThread(0)` at
`375b27`. Two task helpers create at `37207f` and `372321`. Every create
site calls through the image's one `PsCreateSystemThread` IAT cell, so a
binding of that cell covers them all.

**References and closes.** After a successful create each helper references
the handle (`375c20`, `37213e`, `3723d8`), saves the body, and closes the
handle. The first helper handles a refused reference by setting the stop
byte and returning without close or join; the two task helpers ignore the
reference status and can go on to `KeSetPriorityThread` or to the join with
an invalid body. Other `ZwClose` sites close a device file and registry keys.

**Joins.** Two `KeWaitForSingleObject` call sites wait on a thread body:
`375cd7` (the per-worker stop, dereference at `375ce0`) and `372568` (the
shared task join, dereference at `372571`). Four other call sites through the
same IAT cell wait on an event (`34ece`), a mutex (`3719d9`) and semaphores
(`372621`, `3745f2`). Each is a six-byte `call [IAT]`, so its return PC is
the call RVA plus 6. The image imports no multiple wait and no Zw wait.
The image's relocation table holds exactly six fixups that address the
`KeWaitForSingleObject` cell, so no indirect use of the cell exists outside
these sites.

**Teardown that reaches the joins.** Halt (`30dc6`), the late unwind of a
failed initialize (`3014a`), surprise removal through the following halt,
and image unload (`2f33e`), which joins the three DriverEntry workers and
any registered worker left. Each join can begin while its worker still runs.

## 3. Options

**(a) Refuse the create cleanly (today's behaviour).** For the worker
helper at `375bc6` the refusal is clean: it returns false, nothing is
started, its join is gated on the started mark, and DriverEntry still
returns success in the trace. How the two task helpers (`37207f`,
`372321`) handle a refused create, and so whether `KeSetPriorityThread` or
their join can be reached with no body, the static reading has not
established; their reference-failure handling (section 2) suggests it is not
guarded. So option (a) is not shown to be clean on the initialize path
either. And the image
then runs with none of its workers: firmware control requests, deferred IRP
processing and the power/transmit worker are served only by those threads
(inferred from the disassembly; their queues have no other consumer that the
static reading found). The trace that shows the refusals reaches the route
B heap fault before initialize returns, so what initialize and traffic do
without the workers was unread when this record was opened. The record does
not count on it: a device whose firmware control queue is never drained is
not expected to associate. A later emulator replay of the T2UB on the xHCI
rig, with the route B configuration-read fix and the creates still refused,
is the first reading of option (a) (question 1060): on surprise removal on
both SE and Me the vendor's `MiniportHaltEx` is entered (action 3), its
control URBs fail and a run of `NdisFreeMemory` follows, and the halt never
returns. The candidate cause, from the static reading and not yet pinned to
one wait, is the task-thread stop and drain reached from halt (`23152` at
`31050`), which waits on an event that only the never-created task worker
signals (`371c3f`, `371d3d`). A static reading of the halt then pinned the
wait: halt reaches the ECS task's exit poll (`bb7cf`, `bb810` and `bb815`),
which sleeps 10 ms at a time with no deadline until bit `0x02` of
`[ecs+139bb80h]` is set; only the ECS task worker (`371a6b`, through its
exit callback `bd65f`) sets it, and that worker is created at `37207f` with
the refused form, the helper returning success at `372160` all the same.
Option (a) therefore hangs halt and is rejected on evidence as well.

**(b) Create only, with the arguments normalised.** Unsafe, section 1.

**(c) Create, and turn the two joins into immediate returns or timed polls.**
A timed native wait stalls as an indefinite one does (record 0137, section 2).
An immediate return lets the vendor dereference and unmap while a worker can
still run vendor code, a fault on a later stop or unload.

**(d) A private thread table local to `WKN6R.SYS`.** Create through an own
trampoline, signal a private event once the worker has left vendor code,
and serve the two joins from that event. Smaller in files touched, but it
writes a second copy of the lifetime machinery that record 0137 has already
had reviewed and host-tested with mutations (start before create returns,
exactly-once signal, handle reuse, failed close, deferred drain), and its
SE qualification would count for nothing toward 0137's.

**(e) Proposed: route B binds this image to record 0137's private provider.**
The six names the image binds come from 0137's private ABI-3 table, through
a private WKN51 probe, behind an exact-image and system gate. One
qualification serves both: the T2UB legs are also 0137's first SE reading
on a real consumer. Options (a) and (c) need no code and are rejected for the
reasons above; (d) stays the fallback if the bridge of section 4.6 cannot
be qualified.

## 4. The design

### 4.1 The gate

The resolver is used only when all of these hold, each checked before the
vendor's DriverEntry runs (the first three before the image is mapped, the
site check after relocation):

- route B's `WKN6R.SYS` on the 98 family, not the Intel image path;
- 0137's profile screen answers SE (VMM `0x040A`, NTKERN 4.10.2222) or Me
  (VMM `0x045A`, NTKERN 4.90.3000), with WDM option 1 or 2 (question 1057);
- the raw image is exactly 9,730,040 bytes and its full SHA-256 is the digest
  of section 1, computed with the existing `WkSha256` pattern of
  `pinnedFirmwareImage`;
- after relocation, the six Ke single-wait sites of section 2 each hold the
  bytes `FF 15` and the relocated address of the image's own
  `KeWaitForSingleObject` IAT cell;
- the private table of section 4.6 is present, complete and ready.

The first three failing leave the image on today's resolution. Any later
one failing on an image that passed the first three refuses the bind with a
trace line: no partial override and no native create fallback. The first
edition, option 0, every other image and every other route keep their
present resolution.

### 4.2 Binding

In `bindImage`, after the local kernel, CNG and pool resolvers and before
the companion fallback, a named `ntoskrnl.exe` resolver with per-bind context
maps the names the image imports from 0137's ten. This image binds six:
`PsCreateSystemThread`, `PsTerminateSystemThread`,
`ObReferenceObjectByHandle`, `ZwClose`, `KeWaitForSingleObject` (through the
adapter of section 4.5) and `ObfDereferenceObject` (FASTCALL).
`KeSetPriorityThread` stays native and receives the true native body. No
synthetic import slot is given for a name the image does not import.
The `PsCreateSystemThread` cell is bound to a `WKN6R.SYS` stdcall shim of
the same 28-byte signature. The shim calls an eleventh bridge entry,
`CreateOwned(owner, ...)`, with the owner tag that a twelfth entry,
`NewOwner`, issued at bind: the provider's counter, unique for the boot,
so a reloaded `WKN6R.SYS` never meets the stopped owner of its previous
load. `NewOwner` reserves the owner state and drain event before issuing the
tag. A zero answer refuses the bind. The other five names bind the
table's entries directly.

### 4.3 Create

In 0137's create wrapper, for this route only: require PASSIVE_LEVEL and
capture the first `CreateOwned` process as a trace baseline. The T2UB trace
records `IoGetCurrentProcess` for each create, including the initialize-path
`genreq_handler_thread` create, and reports any difference from the baseline
without refusing the create. Accept exactly the vendor's form (valid length,
`OBJ_KERNEL_HANDLE` alone, NULL root, name, security descriptor and QoS,
NULL process and client). Pass NULL attributes to the native create and
translate the mask as 0137 already
does (`0x001fffff` to `0x001f03ff`). Every other form keeps 0137's validation
path and the native status. The worker starts behind 0137's start gate, so
the anchored reference exists before vendor code runs.

### 4.4 Reference and close

Whether NTKERN's `ObReferenceObjectByHandle` accepts `0x001fffff` on a thread
handle is unread (question 1058). The guest probe of section 6 decides,
once and before slice 3 is fixed, whether the wrapper passes the vendor's
mask or translates it; the wrapper makes no run-time retry. If it
translates, it does so only for a handle that resolves to a pinned thread of
this route with NULL type and `KernelMode`. Because two vendor helpers ignore
the reference status, the create wrapper preflights the same reference on
the new handle before the record is committed (published), by calling the
native `ReferenceHandle` directly with the mask the wrapper will pass (the
vendor's, or the translated one under question 1058's answer), and releases
it. Commit requires that preflight. On failure the wrapper marks the worker
aborted, settles the handle and only then sets the start gate, so the
worker leaves without running vendor code, no sidecar is exposed, and the
create returns the failure. The wrapper returns the native
body, holds the native anchor through close, join and dereference, and
forwards `ObfDereferenceObject` once. `ZwClose` of a file or key handle is
forwarded native in its namespace, as 0137 has it.

### 4.5 The single-wait adapter

The image has one `KeWaitForSingleObject` cell serving six sites. A new
entry in `src/ndis/wkn6rvmm.asm` takes the cell:

```
_WkN6RKeWaitEntry:
    push dword [esp]               ; the caller's return PC
    call _WkN6RKeWaitSelect@4      ; EAX = the target for that PC
    jmp eax                        ; stack as the caller left it
```

The selector is C in `wkn6load9x.c`. It reads the mapping base and the
return-PC table written at bind and never changed after the vendor's
DriverEntry is called. The two join return PCs (`375cdd`, `37256e`) select
0137's wait wrapper, which waits on the pinned completion event of a
tracked body. The four audited ordinary sites select the native
`KeWaitForSingleObject`, whose address the bind captures through
`companionFind` (`WK51_NATIVE_FIND`) into the selector's table before the
private table replaces the cell; it is an NTKERN address, not companion
memory, so it stays valid after `closeLease`. (0137's wrapper refuses an
untracked event, mutex or semaphore, so it cannot serve these sites.) Any other PC (none by the static reading) traces
once and selects the wrapper, which refuses an untracked object rather than
hand it to VWIN32. The tail jump keeps stdcall, the five arguments and
`ret 0x14` unchanged; ECX and EDX are free for the selector under stdcall.
No private dispatcher header is read. The static reading identifies the
four ordinary targets; the T2UB guest trace (section 6) records the object
type and return status at each of them.

### 4.6 The private bridge

Two new versioned probe operations in `src/kernel/wkw120vxd.h`, after the
existing ones: the first lets `WKN6R.SYS` ask the resident `WKW120.SYS` for a borrowed
table of 0137's ten entries and the private `CreateOwned` and `NewOwner` entries, using the pattern of the KMDF adopted-entry probe; the second is `stopping(owner)` (section 5). The
VxD answers out-of-scope or option-off, or gives the table only when 0137's
private ABI-3 group is prepared, activated and ready on SE or Me
(`WkW120ThreadReady`). Prepare and activate run in the primary `WKW120.VXD`
Device_Init as 0137, section 3.7, describes, with no public registration,
no `AddTable` and no change to the native WDM predicate. The table lives for
the boot and is validated before bind. With the switch on, the provider is
prepared and activated on every SE and Me boot at option 1 or 2, with or without
the device. Its only effect outside this image is the registry search in the
VMM thread-control path, which makes no change for an untracked subject.

### 4.7 Build

`src/installer/build_msvc.py` splits 0137's candidate code from a new
route setting shared by `WKW120.SYS`, `WKW120.VXD` and `WKN6R.SYS`. It is
on by default for the whole build and for each group that produces one of
these images, as decided in question 1059 after the guest legs of section
6 passed. Each output directory keeps one mode, including the
reference-mask choice, and a partial rebuild into a directory of another
mode or of unclaimed images is refused. Diagnostic builds use
`--no-thread-route-0150` in a separate output directory; the thread-wait
trace and candidate switches select their own modes.
`--thread-route-ref-translate` still requires the explicit route switch
and all three images. The private profile mask is intersected with SE or
Me.
Reference translation remains buildable for diagnostics, and release
packaging accepts only mode `route`.

The package verifies each image against its build receipt and embeds the
three together in Desktop Setup, and the release stage checks the embedded
bytes against those inputs, so a mixed pair cannot ship. WKN51.VXD, which
holds the bridge, is built from the same sources in every kit. A kit's
`WKW120.VXD` must also carry the KMDF cold pair (`--kmdf-cold-kit`): without
it a driver that loads KMDF before the file system is ready fails to
start, which is unrelated to the route.

### 4.8 Native thread providers

Record 0137's Verify hook had no product implementation, so no shipped
build ran it. The ABI-3 candidate instead checks the bound native boot
imports in WKW120.SYS before changing prepare state. The VMM and native
version screen selects the Windows 98 SE 4.10.2222 or Me 4.90.3000
profile. Prepare checks the same 17 addresses it captures for the thread
group, including the raw Zw wait alias, the current process and IRQL
accessors, and the pool pair.

Each full 64-byte window must lie in the static VxD arena
[0xC0000000, 0xC1000000), and its pages must be present before it is read.
The window must match the entry recorded by the native provider probe
for the selected profile. Derive the mask solely from the reference,
scanning each byte offset and taking the union of these exclusions
within the window:

- The four bytes after E8 or E9.
- Six bytes starting at CD 20. Require the observed prefix to be CD 20
  or its patched form FF 15.
- Each four-byte window whose high byte is C0.

The mask covers every observed difference across repeated boots. The
last three bytes are excluded because the window may end inside an
absolute address, leaving the weakest entry, Me's KeGetCurrentIrql,
with 25 directly compared bytes. Some individual entries match under
both masks, so qualification requires the complete profile. A missing, unreadable or mismatched entry names
the import in the VxD debug log and refuses preparation. The route
query stays unready and the gated loader refuses the image.

This checks provider identity against the measured profile and
residency in the static arena at preparation. The private thread row
adds no override table, so publication is excluded by construction.
Arena membership, present mappings and matching code cannot establish
provider lifetime, handle namespace or access semantics, forced exit,
or IRQL safety. These still require their own evidence.

### 4.9 Start-up queries

On a binding that passes section 4.1, the deferred 98-family OID path
answers queries from the layer's records under its lock when no upper
request is queued, even while the face's startup scan owns the image slot.
This lets the layer answer within the one-second post-initialize wait of
98 SE's NDIS.VXD. The supported list, face-owned OIDs, sets and queries
that need the image follow the existing queue.
Queries answered at once on this path skip the face clock tick
(`Wk6wClock` and `diagFaceLocked`), which the worker still drives.

## 5. Failure and unload safety

- **Signal only after vendor code is left.** 0137's terminate wrapper and
  start trampoline signal the completion event once, after the worker's last
  vendor instruction, on both the explicit `PsTerminateSystemThread(0)` and
  a return from the start routine; a native terminate that returns parks the
  worker in resident `WKW120.SYS`.
- **No unmap while a worker can run vendor code.** Each thread record
  created through the route table carries an owner tag, the mapping's
  generation, set at create under the registry lock. A second private probe
  operation, `stopping(owner)`, sets a per-owner stopping flag under the
  same lock and returns the count of that owner's records that have entered
  or can still enter vendor code (a record whose start was aborted, or whose
  entry bind failed so that owner entry is impossible, is not counted) and
  are not yet signalled; a create for an owner marked stopping is refused
  under the lock, so no create lands between the count and the free.
  `stopLoader` calls it after `WkN6SysStop` succeeds. On a zero count it
  frees the image as today. On a nonzero count in the unload path it waits,
  at PASSIVE_LEVEL and with a native `KeWaitForSingleObject` on a per-owner
  notification event (an event, not a thread body, so record 0137, section 2
  does not apply), until the provider sets that event as the owner's last
  unsignalled record signals. Only then does it free the image and lease and
  return, so neither the vendor image nor `WKN6R.SYS`, whose thunk, selector
  and local resolvers the vendor IAT points into, is unmapped while a worker
  can run vendor code. The wait is traced on entry. The vendor's unload has
  already joined its workers, so a nonzero count here means an unjoined
  worker: unload then hangs rather than faults. A nonzero count with no
  event (a provider fault) keeps unload in the loader at PASSIVE_LEVEL.
  It polls `stopping(owner)` after each native delay until the count is
  zero or an event is returned for the wait. The DriverEntry failure path
  with a nonzero count takes today's kept-loaded branch (`keptAddDevice`,
  `unload` kept), which leaves the driver mapped.
- **Failed create, reference or close.** A refused create leaves the vendor's
  out value untouched and starts nothing. A failed preflight reference fails
  the create. A failed close keeps 0137's pending bookkeeping. An aborted
  start keeps the record until its ownership is certain.
- **Initialize failure, halt, surprise removal, unload.** Each reaches the
  joins of section 2 only through the adapter; each join waits on the
  completion event, never the thread body.
- **Halt completes because the workers exist.** The vendor's halt and its
  task stop and drain wait for its workers in the order Windows 7 runs them:
  the task worker signals its task event (`371c3f`, `371d3d`) and then
  terminates, and the join returns once the completion event is set. Under
  the gate the creates succeed, so every event the halt waits on has a live
  signaller; the record supplies no stand-in for a worker that does not
  exist. A create the route still refuses (a form outside the gate, the
  owner stopping, a failed preflight) would leave that worker's event
  unsignalled as today, so the T2UB trace records every create's status, and
  a refused create on a gated image is a fault of this record. Outside the
  gate (the first edition) the halt keeps the hang
  of option (a).
- **Retention.** Each exposed record keeps one boot-lifetime sidecar and
  anchor. Growth across replug is measured in the guest (section 6) and the
  bound written in the test record.

## 6. Tests and readings

**Host (each slice with its own check; `make check` at the end).**

1. Build and profile: options 0, 1 and 2, wrong profile, no public thread
   names, native predicate unchanged, standard and fixture builds green.
2. Create: each field of the vendor form mismatched, context refusal, out
   untouched on failure, native status kept, start gate and
   anchor-before-owner with early and late scheduling; the shim passes the
   bind's owner.
3. Reference and close: original and translated masks, body equality,
   preflight failure, handle reuse, an unrelated handle, life after close
   through the saved body, exactly one native release.
4. Waits: the selector on the exact mapping and outside it, the six PCs and
   an unknown one, a live and a completed join, an untracked object; the
   NASM entry assembled as built and linked into a 32-bit host test that
   calls it as the vendor does (five stdcall arguments, `ret 0x14`) and
   checks the arguments, the stack and the return PC the target sees.
5. Retirement: blocked join then signal, a returning native terminate,
   aborted start, late or reused subject, retry; loader rundown deferred on
   an unsignalled record; unload with a nonzero count waits for the owner
   event, then frees; a zero count frees at once.
6. Bridge: old and new pairing, partial table, inactive provider, the
   stopping count with a create racing it, aborted start with the owner
   stopping, Me and
   first edition answers, native and public probes unchanged;
   `mkw120sys.py --self-test` and `--check-image`.
7. Wire: exact hash, a same-size mismatch, a site byte mismatch, SE, Me and
   first edition, option 0, a missing entry, priority native, the pool,
   firmware and Intel paths intact, no call from a refused mapping.

**Guest (emulator or real device, each said as such in a new test record).**

- **Reference-mask probe (SE).** 0137's candidate fixture, extended to
  reference a live thread handle with `0x001fffff` and with `0x001f03ff`,
  recording each status. Answers question 1058 before slice 3 is fixed.
- **T2UB Nano on SE, route B.** With E9 trace of the gate, the table, every
  resolved import and its address, each create (caller RVA, identity, IRQL,
  arguments, status), each reference (mask, status, body), priority, close,
  and each join (RVA, target, worker still running, exit kind, single
  signal, waiter status, dereference), each of the four ordinary waits
  (RVA, native target, object type, status), the stopping count and the
  final unmap. Installed second
  boot, start, association and traffic, disable and re-enable, surprise
  removal and replug, image unload; the four workers and both task sites
  where reached; a forced initialize failure where the rig can make one.
- **MT7612U (`netr28u.sys`) on SE, route B regression.** It imports create,
  terminate, reference, dereference and single wait but fails the gate, so
  its bindings must stay native: start, traffic and teardown with the native
  IAT and the pinned firmware path confirmed in the trace.
- **Intel 4965AGN smoke on SE.** Imports none of the names; loader, DPC,
  start and disable unchanged.
- **SE and Me boots with the switch on and no T2UB.** The provider prepared and
  activated with no consumer; boot, idle and shutdown unchanged, with the
  MT7612U and Intel legs above serving as its device controls.
- **Replay surprise removal (SE, emulator).** The T2UB replay on the xHCI
  rig with this image: start, then surprise removal; `MiniportHaltEx`
  returns, each task and worker join returns once its worker has signalled,
  the stopping count reaches zero and the unload frees. This is the leg the
  option (a) reading of section 3 hangs on.
- **Replay surprise removal (Me, emulator).** The same leg on Me, inside the
  gate since question 1057 was answered (b).

The T2UB legs depend on the route B heap fault being fixed first: the trace
of section 1 faults before initialize returns. The first leg after that fix,
run before this code, is a reading of option (a) and is recorded as such.

### 6.1 Readings (emulator only)

- **Reference mask (question 1058).** Jobs `pscst-98se-refmask-1` and
  `pscst-me-refmask-1` returned success for native references of a live thread
  handle with `0x001fffff` and `0x001f03ff`, so the wrapper passes the vendor
  mask unchanged. Both staged these SHA-256s with the `WKTHCAND.SYS` probe.
  - `WKW120.SYS` `cc134a3d6ff981d3f9ab578f8ce7a21ec2c6b5e0a887ea99a0ec4466ec4b3455`
  - `WKW120.VXD` `5d3a1d781054624ac26d603fe0793c9da03344a4a0202aa1a064fe3a59512345`
  - `WKTHCAND.SYS` `6f879ceed7610f45a00d8a9f7f748d5d4c7c4ac992a2f5d3a3dcdc72f83a2ab9`
  - `WKN6R.SYS` was not part of the probe.
- **T2UB replay, SE and Me.** Jobs `t2ubemu-try-98se-xhci-final2` and
  `t2ubemu-try-me-xhci-unload3` recorded function start and guest-side
  surprise removal. The private WPA2 join fails by design in this replay,
  and both jobs reported an overall failure. The SE harness reports an E9
  line count without the debugcon text, so it cannot confirm the
  `route 0150 bound` line or the absence of `thread provider refused`.
  Both jobs used the trace layer `N51T/WKN6R.SYS` (`WKN6R_TRACE=1`).
  The kit ships the non-trace `N51/WKN6R.SYS`. Replay image SHA-256s:
  - `WKW120.SYS` `20b7ba0f46a605c45adfaf3643ddd816036017691ab70b17758a23973d0848b9`
  - `WKW120.VXD` `877b7f0b9d66f7c41722f72aaf8e6dfdd60715bc63716cbee1acbf550bff1a98`
  - `N51T/WKN6R.SYS` `ea37903a0425daffae39bb010f9b68158b24f7193b5b9c991e45c32e028db44f`

  The earlier start-up query replays `t2ubemu-try-98se-xhci-lahead1` and
  `t2ubemu-try-me-xhci-lahead1` also recorded function start and removal.
  The SE reading observed successful creates, surprise halt action 3 and
  returning task and worker joins. Before section 4.9 the SE function
  failed to start (Code 10) because the layer missed the one-second
  post-initialize query window of 98 SE's NDIS.VXD. Earlier replay image
  SHA-256s:
  - `WKW120.SYS` `21c97d683a59746772dafbcdae75fe738e4f30b67cb566e55591f65c8f327c45`
  - `WKW120.VXD` `a22ffe9f637f4410f50609c762d859cb0792b1f70e28cc5ae18458dff788488e`
  - `N51T/WKN6R.SYS` `59dbf659a83497c3bcda96067ee0ece772f2dd309712880475caa348499a2f78`
- **Unload readings.** NTKERN did not call `DriverUnload` after surprise
  removal or after orderly device removal. The attached-devnode removal
  attempts `t2ubemu-try-98se-xhci-unload4` and `t2ubemu-try-me-xhci-unload4`
  used the same trace images as SE final2 and Me unload3 (SHA-256s below).
  Only the host tests exercised the stopping count and image free
  (sections 4.5 and 5), including unload through a deferred call, an
  immediate free at count zero, a kept failed entry and a provider that
  returns a count without an event.
  - `WKW120.SYS` `20b7ba0f46a605c45adfaf3643ddd816036017691ab70b17758a23973d0848b9`
  - `WKW120.VXD` `877b7f0b9d66f7c41722f72aaf8e6dfdd60715bc63716cbee1acbf550bff1a98`
  - `N51T/WKN6R.SYS` `ea37903a0425daffae39bb010f9b68158b24f7193b5b9c991e45c32e028db44f`
- **MT7612U on SE.** Jobs `pscst-se-mt7612-6` (route) and
  `pscst-se-mt7612c-1` (without the route) completed the model checks with
  native bindings (scan, wrong key, join, DHCP, pings, transfers, leave,
  rejoin, removal and replug). Both recorded the known power-off stall
  with the adapter live (issue 0014). Runs made on a loaded host or with
  the trace build can miss the model's deadlines without a difference
  between the two builds. Image SHA-256s for route and control, respectively:
  - `WKW120.SYS` `20b7ba0f46a605c45adfaf3643ddd816036017691ab70b17758a23973d0848b9`
    and `fc0f2ca46abd8f5e98418307273716b401c1f46fc4042d793d5522df3617868d`
  - `WKW120.VXD` `877b7f0b9d66f7c41722f72aaf8e6dfdd60715bc63716cbee1acbf550bff1a98`
    and `7e75a47cf909fa4ed10bbc1a6d3a3dafdd8e49a723f0fe97ff13209b14b3abea`
  - `WKN6R.SYS` `f967c0db8332c9d6b1a35b07b6ba6e59343ca01f0750263c31900dec2d762c69`
    and `9772ce3cee4fa028b9f9638b3c433689d4db62331a4dd762d56f485f0c0e25f7`
- **Intel 4965AGN on SE.** Job `pscst-iwl98se-4` passed its smoke run on
  the route build with these image SHA-256s.
  - `WKW120.SYS` `097ff27ea3d401123b220df74b612c74f201ee859afa65a9f9d03eadf620027f`
  - `WKW120.VXD` `877b7f0b9d66f7c41722f72aaf8e6dfdd60715bc63716cbee1acbf550bff1a98`
  - `WKN6R.SYS` `59dbf659a83497c3bcda96067ee0ece772f2dd309712880475caa348499a2f78`
- **Boots without a consumer.** Jobs `pscst-98se-bare-3` and `pscst-me-bare-3`
  booted, idled and shut down with the supplement loaded. Both staged these
  image SHA-256s.
  - `WKW120.SYS` `097ff27ea3d401123b220df74b612c74f201ee859afa65a9f9d03eadf620027f`
  - `WKW120.VXD` `877b7f0b9d66f7c41722f72aaf8e6dfdd60715bc63716cbee1acbf550bff1a98`
  - `WKN6R.SYS` was not staged.
- **Provider readings.** Jobs `pscst-98se-prov-1` and `pscst-me-prov-1`
  took the stock-boot readings for section 4.8 with `WKTHWAIT.SYS`
  (SHA-256 `161edecd70c96e6382bb5985d5b23ccb7bb775c6b2e311bcb9cf4eb5f8ea94c9`).
  This probe ran without the three route images.

The v1.3 cut gate for the 98/Me removal item is the non-trace T2UB 98 SE
and Me replay leg using the cut kit's `WKW120.SYS`, `WKW120.VXD` and
`N51/WKN6R.SYS`. Confirm route bind, start and surprise removal through
the returning halt on both systems.

## 7. Size

Seven slices of about one session each. Estimated 500 to 700 lines of C
(resolver, selector, bridge, create and reference additions, rundown gate),
about 10 lines of assembly, and 700 to 900 lines of host tests. Five guest
legs: the SE reference-mask probe, the T2UB on SE, the MT7612U on SE, the
Intel 4965AGN smoke and the SE boot with no T2UB, with the Me control
beside them.

## 8. Questions for the maintainers

Each decided under the maintainers' standing instruction by the recommended
option (delegated).

- **Question 1057.** Me: (a) SE only in this record, Me by amendment after
  a Me reading of create, reference and terminate; (b) Me in the gate now on
  the same evidence as SE. **Recommended: (a)**: the create refusal this
  record works around was read only in the SE `NTKERN.VXD`, and there is no
  Me route B reading of this image. **Decided:** (b), on the reading that
  followed: the Me replay's surprise removal hangs in the vendor's halt as
  SE's does (section 3), record 0137's round 5 gives a Me candidate reading
  of the provider, and record 0137 reads the same create refusal on Me.
- **Question 1058.** The reference mask: (a) the SE probe decides once,
  before slice 3 is fixed, whether the wrapper passes `0x001fffff` or
  translates it to `0x001f03ff` for a pinned route thread, with no run-time
  retry; (b) always translate. **Recommended: (a)**: it changes nothing
  NTKERN accepts, and translating only lowers the rights asked for.
  **Decided:** (a).
- **Question 1059.** The route switch in the v1.3 build: (a) on by default
  once the guest legs of section 6 pass, the SE boot with no T2UB among
  them; (b) a HOSTCTL-selectable option, off by default. **Recommended:
  (a)**: the gate is exact, and (b) would leave the image without its
  workers by default. **Decided:** (a), default on after proof.
- **Question 1060.** Option (a) of section 3: (a) record the first T2UB leg
  after the route B heap fix as the reading of option (a) and go on with
  this record regardless; (b) wait for that reading before writing code.
  **Recommended: (a)**: waiting would hold the v1.3 gate for a reading that
  cannot change the design. **Decided:** (a).

Sources: the vendor image named in section 1 (static import, relocation and
x86 reading); the retail SE `NTKERN.VXD` from the 98 SE distribution's
`WIN98_54.CAB`, its SHA-256 in `docs/testing/ndis-51-catalogs.md`; record
0137; this tree's `src/ndis/wkn6load9x.c`, `src/ndis/wkn6rvmm.asm`,
`src/kernel/wkw120thread.c` and `src/kernel/wkw120vxd_plat.c`; the Windows
2000 DDK `wdm.h` and `ntddk.h` for the thread, reference and wait contracts.
No Windows 7 run of the image was read.
