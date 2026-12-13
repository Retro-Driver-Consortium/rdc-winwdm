# STREAM.SYS's WDM side: host test and altered copies

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0033, sections 3.2 to 3.6, 3.11 and 8 (step 3a): `src/kernel/stream.c`, the WDM side of `STREAM.SYS`, built into a host test with its core (`src/kernel/stream_core.c`) over stand-in declarations. Built and host-tested on branch `wt/streamA2`, from `wt/stream` at `650a7d2`; the three defects it first showed, and the close of a refused stream, put right and read again on branch `wt/streamfix`, from `wt/streamA2` at `b4bbff1`. This test ran on the build host with stand-ins. Separate QEMU emulator runs exercised the built `STREAM.SYS` on Windows NT 4.0, Windows NT 3.51 and Windows 95 OSR2 ([stream class final-round readings](stream-class-final-round-readings.md)).

## 1. What it ran on

- The build host's GCC 15.2 under WSL (Ubuntu), `make build/stream_kern_test` in `src`, then the program; `python3 src/qa/stream_kern_alter.py` for the altered copies. The test needs `ucontext`, so a Linux host; `make check` runs it.
- The test kernel (`src/qa/stream_kern.c`, declarations in `src/qa/stream_kern_host/`): threads are coroutines, one running at a time, switched only where a thread waits, sleeps, ends or is made to give way at a point the test chooses; DPCs, timers and work items on a virtual clock (the work items in one thread, as `WINWDM.386` runs them); IRQL and spin locks per thread; synchronization events that satisfy one blocked waiter when set; a cancel lock with an owner; IRP completion with the stack's completion routines; freed pool filled and never reused, interlocked operations on it refused; an MDL unmapped with its `MappedSystemVa` not as the kernel left it, a work item freed while queued, an IRP completed with its cancel routine set, a wait at `DISPATCH_LEVEL` or above, and a state in which nothing can run and nothing is due are violations or end the run.

## 2. The test

**Section 11 WSL run.** `make -C src build/stream_kern_test` followed
by `src/build/stream_kern_test` gave "6467 checks, 0 failures". The
cancel and completion sweep gave way at 13 points across 29 runs. The
two cancel-end sweeps each gave way at 8 points across 8 runs.

The added cases read per-object FIFO at the three execution levels, two
requests from the same interrupt, FIFO ordering across interrupt and
ordinary callers, and drain while a Low callback is running at pin
close and device uninitialization. They also read both unknown-control
SRBs with the original IRP, unknown PnP pass-down with all tested SRB
answers, the format getter's transfer and size replies and cached
fallback, and the power-down veto and power-up sequence. The shared
`STREAM.SYS` built with MSVC 6.0 and passed its 65-import allowlist.
The section 11 changes were not read on a guest or on XP SP3.

An earlier `make check` stopped in `stream_test` on the old priority
assertions. With those assertions updated, the core passed and the
`core-count-out-while-busy` altered copy failed its request-count
assertion. The rebased host run reported `stream_test: 932 checks, 0
failures`.

**Observed:** exit 0; "5249 checks, 0 failures" with the format set that allocates its copy before the SRB and its case `formatAllocFails` ("5205 checks" on `wt/streamfix`; "4722 checks" on `wt/streamA2`, before the cases of the three defects and of the power requests' order and rundown joined it). The core's own test, `build/stream_test`: "stream_test: 937 checks, 0 failures" (832 before its case of a stream's request given back while its time-out routine runs, with the class's synchronization off, which must stay counted as the stream's until the routine returns). The sweeps, each run of which is one interleaving (a thread made to give way at the Nth point where it could, or kept from running until the test lets it): "sweeps: 12 points of the cancel and completion (27 runs in which a thread gave way), 8 (8) and 8 (8) of the cancel's end".

It covers: registration and its refusals; `AddDevice` and each failure of it, a thread creation that fails with and without a thread made; start, resources, refusals and failures of it, stop and start again; the filter, the pin, the refusals of a create (a stream the minidriver opened and the class refuses closed again, one whose open it failed, with and without its routines set, not); the filter closed before its pin, two pins, no instance extension; a pin's cleanup and close with reads held (given back by the stop, given back later) and removal with reads held; the completion thread (every submitted read's IRP completed by it, in order, never in the call that answered, an upper driver keeping the IRP, the thread waiting for an IRP still to come); the three shares of a read's IRP and cancel before, during (given back inside the cancel and later), while queued and after the completion; the cancel and the completion on two threads, in both starting orders, each preempted at every point; the cancel routine as the last party after the handles are closed and the device removed; the teardown mutex (two closes, a removal after a close, a close after a removal began, a completion routine above the class that closes a handle while the close's holder waits for a `Low` routine); admission (a control in flight at removal, a create racing the removal at every point, a create kept before it is counted in while a removal runs to its end and frees the record, a surprise removal); the timer whose DPC was queued before it was set again, cancelled, set and fired again, and a DPC that left the queue overlapping the next expiry; power (device requests at `PASSIVE_LEVEL` and `DISPATCH_LEVEL` pending and carried out by the device's thread, one sent from a work item to a minidriver that answers from a `Low` routine, `DO_POWER_PAGABLE` taken from the device below; the order, on a sequence the test kernel and the test share, of the SRB, `PoSetPowerState` and the driver below's completion, down and up; a removal while the thread waits for a power request's SRB the minidriver keeps, which waits for it before the teardown mutex, the uninitializing and the detach, and a power request that comes meanwhile refused with `STATUS_DELETE_PENDING` with no SRB; a power dispatch, of a device state and of a system state, kept at each point where it can give way while a removal runs as far as it can (kept before it is admitted, refused, touching nothing of the device; kept after, holding the removal until it has listed or passed down its request; the sweep gave way at 3 points of the device state's dispatch and 2 of the system state's) and a system state kept inside the driver below, which holds the removal before its teardown, its uninitializing and its detach until the dispatch leaves; the same, sweep and driver below, for `IRP_MJ_SYSTEM_CONTROL`, which passes through the same gate (2 points); a pin's data format got and set on three threads, a get and a second set coming while the first set's `SRB_SET_DATA_FORMAT` is kept, each waiting for the set before it, the get given the first set's format; a set whose copy of the format cannot be allocated, answered `STATUS_INSUFFICIENT_RESOURCES` with no `SRB_SET_DATA_FORMAT` sent, the format accepted before still cached and still what a get gives; a request marked pending passed down in a location of its own, the test kernel counting a location already marked pending passed down as a violation); a driver below that pends and that fails, a power-up it fails at once and later; reads and writes (checks, the data MDLs chained in header order, the caller's chain put back, the mapping at the page's start or not, the header copy, a lock that fails).

**Put right.** On `wt/streamA2` the test had a mode of its own, `stream_kern_test known`, outside `make check`, which reproduced three defects of `stream.c`; on `wt/streamfix` each is put right in `stream.c` and its case is a regular case of the test, the mode taken out:

| Defect | What `stream.c` does now (record 0033) | Case |
|---|---|---|
| A create took the device record from the FDO's extension and was counted in only at its first interlocked operation, so a removal that ran to its end in between freed the record under it ("an interlocked increment of freed memory") | The admission count and the gone flag are in the FDO's extension, which the device object keeps; a create is counted in there before it reads the record (section 3.11) | `createVsRemoval` |
| A device power request at `DISPATCH_LEVEL` waited in its dispatch for the minidriver's SRB ("a wait at IRQL 2") | A started device's device set-power request is marked pending and carried out by the device's thread at `PASSIVE_LEVEL` (section 3.3) | `power` |
| A power-up the driver below failed was sent to the minidriver as `SRB_CHANGE_POWER_STATE` and told to the power manager | Completed with the status of the driver below, with no SRB and no `PoSetPowerState` (section 3.3) | `lowerDriver` |

With them, a noted point: a stream whose `SRB_OPEN_STREAM` succeeded with no receive routines got no `SRB_CLOSE_STREAM`, where record 0033, section 3.6, says it is closed again; now every stream the minidriver opened and the class refuses is closed, and one whose open failed is not (`filterAndPins`).

## 3. Altered copies

Each copy is `src/kernel/stream.c` with one change, built into the test by `src/qa/stream_kern_alter.py` (it is the script's table of changes) and run twice: the whole test, and the case named, each of which must fail. The unaltered file passes. The last copy is of `src/kernel/stream_core.c`, built into the core's own test (`src/qa/stream_test.c`, which has no cases by name), which must fail; the unaltered core passes it. Run under WSL with the build host's GCC and Python 3.

| Copy | What it alters | Case that fails it |
|---|---|---|
| teardown-not-waited | A close or the removal does not wait for the teardown mutex | `teardown` |
| teardown-not-released | The teardown mutex is never let go | `teardown` |
| completion-inline | A read's IRP completed where its notification answered it, not by the device's thread | `teardownHook` |
| completion-not-signalled | A listed IRP's thread is not signalled | `completionThread` |
| signal-after-unlock | The thread signalled after the lock is let go, when it may have ended and freed the device | `sweeps` |
| thread-ends-with-reads-to-come | The thread ends once asked, though a read sent is still to be listed | `completionThread` |
| thread-not-stopped-at-removal | Removal does not ask the thread to end | `addDevice` |
| thread-keeps-no-reference | The device's reference for its thread is not taken | `addDevice` |
| thread-drops-no-reference | The thread does not drop its reference when it ends | `addDevice` |
| thread-failure-releases | A failed thread creation drops the reference a thread already made still holds | `addDeviceThreadFails` |
| attach-failure-leaves-thread | A failed attach does not tell the thread to end | `addDeviceThreadFails` |
| two-shares | A read's IRP has two shares, not three (no dispatch's) | `shares` |
| cancel-routine-not-taken-off | A completion does not take its cancel routine off | `shares` |
| cancel-before-ignored | A cancel that came before the cancel routine was set is not seen | `shares` |
| cancel-lock-kept | The cancel routine does not let go of the cancel lock | `shares` |
| admission-checked-first | A create or control checks the device is not gone before it is counted in | `lateCreate` |
| removal-no-rundown | Removal does not wait for the creates and controls in progress | `admission` |
| rearm-into-queued-dpc | A timer set again while the DPC of its earlier expiry is still queued is set at once | `staleTimer` |
| fired-timer-counted-out | A cancel of a fired timer whose DPC is still to run answers that its routine will not come | `staleTimer` |
| tick-dpc-taken-back | The tick's stop counts out a fired tick on `KeRemoveQueueDpc`'s TRUE | `tickRace` |
| filter-finished-with-pins | A filter's instance closed at its own close, with pins still open on it | `filterAndPins` |
| filter-not-finished-by-pin | The last pin's close does not finish a filter closed before it | `filterAndPins` |
| instance-closed-twice | Removal's close of a filter's instance is sent again at the filter's close | `teardown` |
| pin-closed-twice | A pin closed by removal is closed again at its handle's close | `teardown` |
| cleanup-keeps-held-reads | A pin's cleanup does not ask the minidriver for the reads it holds | `readsPending` |
| close-not-waiting-for-reads | A pin's close does not wait for its reads to come back | `readsPending` |
| surprise-keeps-queued | A surprise removal leaves the SRBs queued in the class | `admission` |
| caller-chain-not-restored | The caller's MDL chain is not put back before completion | `dataPath` |
| mapped-address-not-restored | An MDL unmapped with the class's MappedSystemVa, not the kernel's | `dataPath` |
| direction-not-checked | A read on a stream that takes data, and a write on one that gives it, are sent | `dataPath` |
| instances-off-by-one | One pin more than a stream's instances may be opened | `filterAndPins` |
| registration-null-receive | A registration with no receive routine is accepted | `registration` |
| create-touches-record-first | A create takes a reference to the device record before it is counted in | `createVsRemoval` |
| power-waited-in-dispatch | A device power request carried out in its dispatch, at the IRQL it came at | `power` |
| power-up-failure-told | A power-up the driver below failed is told to the minidriver and the power manager | `lowerDriver` |
| power-flag-not-copied | The FDO does not take `DO_POWER_PAGABLE` from the device below | `power` |
| open-refused-not-closed | A stream the minidriver opened and the class refuses is not closed again | `filterAndPins` |
| open-failure-closed | A stream whose open the minidriver failed is closed when it set its routines | `filterAndPins` |
| removal-ignores-power | Removal does not wait for the power requests listed for the device's thread | `powerVsRemoval` |
| power-gate-open | A power dispatch is admitted though the removal has closed the gate | `powerVsRemoval` |
| power-dispatch-not-waited | Removal does not wait for the power dispatches admitted | `powerDispatchVsRemoval` |
| system-control-not-admitted | A system control passed down with no admission, the record read at once | `powerDispatchVsRemoval` |
| format-unlocked | A pin's data format got and set with no lock between them | `formatRace` |
| format-copy-after-srb | A pin's data format sent to the minidriver before the copy to cache is allocated, a failed allocation answering success | `formatAllocFails` |
| core-count-out-while-busy | A stream's request counted out when it is given back, though a time-out or cancel routine still runs with it (of `stream_core.c`) | `stream_test` |
| power-skip-after-pending | A power request marked pending passed down by skipping its stack location | `power` |
| power-down-order | A power-down told to the power manager before the minidriver | `power` |

The section 11 WSL run reported "52 altered copies, 0 survived" for the
WDM-side copies. Each failed both the whole test and its named case. The
separate core altered copy was checked with the temporary fixture
described in section 2. Section 11 added these altered copies.

| Copy | What it alters | Case that fails it |
|---|---|---|
| priority-single-slot | A second pending priority request is refused | `priorityFifo` |
| priority-not-interrupt-synchronized | High and LowToHigh bypass the connected interrupt with class synchronization off | `unsynchronizedHardware` |
| unknown-stream-not-sent | Unknown pin controls are refused by the class | `unknownControls` |
| unknown-device-not-sent | Unknown filter controls are refused by the class | `unknownControls` |
| unknown-pnp-not-sent | Unknown PnP passes down with no device SRB | `unknownPnp` |
| format-get-cache-only | Format get always returns the cached format | `formatGet` |
| power-veto-ignored | An SRB veto still permits a power-down | `powerVeto` |

The timer change that stopped taking a fired timer's DPC back (`KeRemoveQueueDpc`'s TRUE is not proof on the NT 5 kernels; record 0033, section 3.7) retired `stale-dpc-run` and `cancelled-timer-dpc-left` and added `rearm-into-queued-dpc`, `fired-timer-counted-out` and `tick-dpc-taken-back`, so the script holds 53 copies of `stream.c`. A WSL run of those three by name reported "3 altered copies, 0 survived", each failing the whole test and its named case, the unaltered file passing. A run of the whole script stops at `mapped-address-not-restored`, whose text to alter no longer occurs in `stream.c` (nor in that change's parent), so the whole-script count is not read again here. The parent's `stream.c`, built into the new test, failed the new checks of `staleTimer` and `tickRace`, `tickRace` ending in a livelock.

Before section 11, all 46 altered copies failed: the 45 of `stream.c` the whole test and the case named, the one of `stream_core.c` the core's whole test; the unaltered files passed ("46 altered copies, 0 survived", with the format set that allocates its copy before the SRB; the first 45 on `wt/streamfix`, the first 31 on `wt/streamA2` too).

## 4. What it does not show

The stand-ins' limits: completion routines are called without the invoke flags, and `PendingReturned` is not derived from the stack's control bits; `IoDeleteDevice` keeps every device object until the test ends, so a use of a deleted object is not shown; a mapping cannot fail for a locked MDL and no program address is lower than the build host's heap, so the user-mode locking paths are read only for a refused address; the processors are one at a time, so a race between two processors that no preemption point lies in is not reached, nor a reordering of a plain write and a later read (the gone flag is set by an interlocked exchange so that none can happen, and a copy with a plain write would pass); the host's `PoStartNextPowerIrp` counts its calls and refuses one after the IRP's completion, and is not placed in the shared sequence, so its order is not tested; `PoSetPowerState` counts its calls and takes a place in the sequence; and the system's one-request-at-a-time rule for power requests is not enforced by the stand-ins.
