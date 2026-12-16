# 0061. Bound Windows 95 receive indications per timer firing

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' decision on proposed design records
(roadmap question 11) and the independent review's agreement. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap** - Task 6.3-R, the Windows 95 translator reading. The
[maintainers' decision](../roadmap.md#decided) accepts the normal-build
99/100 result as a Windows 95 limitation for release 1. This proposal
tries to improve that result. The existing release-1 criterion stands
regardless of the outcome.

## Evidence

[Issue 0002](../issues/0002-osr2-8000-byte-ping-loss.md) records the
OSR2 packet capture, disassembly and emulator traces. All six reply
fragments reached the translator's indication boundary in the earlier
[emulator reading](../testing/ndis-final-round-readings.md#windows-95-osr2-62-r-63-r-67).
The later trace saw VIP.386 discard two fragments of request 2's reply
after zero returns from `IFSMgr_GetHeap`. The comparison with PCnet
suggests that the NDIS timer delivery context may limit growth or
replenishment of the net heap. That explanation is inferred. A 0 ms
re-arm keeps receive delivery in the same serialized NDIS timer
context and gives the VMM a chance to run between batches. Whether
the allocator can recover between batches remains unread.

## Timer scheduling

The [Windows 95 DDK](../legal-provenance.md#ndis) and the OSR2
`NDIS.VXD` build identified in issue 0002 show how the imported
`NdisSetTimer` defers a zero-delay callback. In the DDK's
`DEBUG/NDIS.VXD` (SHA-256
`bf63b0031933ef69ddf6db891dc5b74c72986e177f11cd527304a12bc6d17143`),
follow the import name at index 73 (zero-based) of the table at LE
object:offset `1:1dd0c` to the address at the same index of the table
at `1:1e3ac`. With a cleared timer and zero delay, `1:5bd0` calls
VMM service `0001000Eh` at `1:5bea`. In OSR2 the name table at
`1:0d5c` and the address table at `1:115c` resolve that same index
to `1:3780`. For a cleared miniport timer and a 0 ms delay, it passes
the timer dispatch at `1:8600` to the thunk at `1:a2f0`, which calls
`0001000Eh` at `1:a2f9`. These offsets are from the images' LE
objects and fixups.

The DDK's `INC32/VMM.INC` (SHA-256
`ea693fa43c663dc4b3b8d02e162e15e6484402991bc6dbcdec49573fb586c3f1`)
identifies that service as `Schedule_Global_Event`. The Global Event
Services section of `DOCS/KERNEL/KERNEL.DOC` (SHA-256
`d483b856a83c8e5f1b4cc07fd00fa9b493b6cd69efa661b258f9e2635aba5444`)
describes the queued callback and its cancellation handle.
`NdisSetTimer` returns after scheduling. OSR2's dispatch clears the
timer's native handle before invoking the serialized miniport timer
function. A 0 ms re-arm therefore cannot call `timerFunction` inline
within the current pass. The other retail Windows 95 builds were
unread.

## Drain and halt

Change `timerFunction`, `drain` and timer arming in
`src/ndis/wkn95.c`. Limit the timer pass to two receive events,
stopping immediately after the second and issuing one receive
completion if frames were indicated. Use a fixed limit. A six-frame
reply can be given in three passes, giving the VMM two opportunities
to run while halving the timer and completion calls relative to one
frame per firing. That choice is a starting point for the reading,
with no build-time override.

Preserve FIFO order across firings, including sends, status, requests
and resets. Leave queued events in place at the limit. After receive
completion, check status completion first and then send resources,
each separately under `Wkn95Lock` with
`Halted` clear. Claim a notice under the lock and make the NDIS call
outside it. Recheck before each claim because an NDIS call may halt
or post more work.

When `clStatusComplete` sets `StatusDone` under the lock, record the
length of the queued prefix through the last `EV_STATUS` then present,
or zero if there is none. Count down that prefix as events are removed.
If another completion is coalesced into the pending one, refresh the
prefix to include any additional status indications it covers. Give
`NdisMIndicateStatusComplete` at the end of the first pass with
`StatusDone` set and that prefix drained, and clear the pending flag
when claiming the notice. Receive arrivals cannot extend the prefix.
At the end of every pass, give `NdisMSendResourcesAvailable` when
`Starved` is set and `SendCount < W95_SENDS`, clearing `Starved` when
claiming the notice. The send-resources notice has no ordering
constraint with queued events.

Under `Wkn95Lock`, the callback consumes `TimerArmed` on entry and
sets `TimerRunning` for a pass only if `Halted` is clear. While
`TimerRunning` is set, `post` and `clStatusComplete` leave it to the
running pass to arm the timer. After drain and all its NDIS calls,
the callback checks under the lock for queued events, `StatusDone`
or an eligible send-resources notice. If there is work, `Halted`
is clear and `TimerArmed` is clear, it sets `TimerArmed` under the
lock and calls `NdisSetTimer` after releasing it, with no intervening
indication. It keeps `TimerRunning` set across that call and clears
it under the lock before returning. If no arm is needed, it clears
`TimerRunning` in the same lock acquisition as the work check so a
subsequent producer can arm the timer. Idle producers test `Halted`
and test and set `TimerArmed` under the lock, then call `NdisSetTimer`
outside it.
`Withdrawn` permits draining and re-arm.

`mpHalt` sets `Halted` under `Wkn95Lock` before canceling. A halt
inside an indication or completion leaves the record held by
`TimerRunning`. Its unbounded pass gives the remaining frames once.
The interrupted timer pass issues no further indications, completions
or re-arm, and a late firing after halt returns without draining. The
cancel and keep rule of [roadmap question 285](../roadmap.md#open-questions)
continues to apply. The translator otherwise follows
[record 0030](0030-ndis-host-and-translators.md), sections 3.5 to 3.9,
and uses its existing import list, which includes `NdisSetTimer`.

A backlog now takes additional timer dispatches to drain, increasing
receive latency and limiting the receive rate to two frames per
firing. With all 16 `W95_FRAMES` slots busy, the next arrival is
discarded and counted in `Dropped` as before.

## Readings and checks

- Extend `src/qa/wkn95_test.c`. Check the two-event limit, one receive
  completion per batch with indications, FIFO send and status events
  behind the second frame, and one re-arm for pending work. Check
  that status completion alone at the pass boundary is delivered in
  that pass with no re-arm. Check that a producer posting during the
  callback leaves the arm to the running pass and that the timer set
  runs outside the lock. Check an empty queue with no re-arm and
  draining while withdrawn. Queue all 16 frames before firing,
  verify the extra arrival increments the drop count, then verify
  ordered delivery of the 16 across eight firings with no duplicate
  and no spurious ninth firing.
- Keep the event ring nonempty across successive firings by having a
  producer re-post receive work during every callback. Fill the send
  ring until `mpSend` returns `WKN_RESOURCES`, then queue a send
  completion before the first two frames and an `EV_STATUS` behind
  them, then call `clStatusComplete`. Check that the first pass gives
  the send-resources notice once, that status completion waits for
  its queued indication, and that the pass delivering that indication
  gives status completion once while receive work is still queued.
- Exercise halt with a pending follow-up, with a firing cancellation
  misses, and inside receive completion with frames queued. Check
  the adapter record is kept while a firing can reach it, the
  unbounded halt pass gives each remaining frame once, and no
  halted callback gives work again or re-arms.
- Run the Windows 95 OSR2 `w95-usbnet` leg for task 6.3-R in QEMU
  once with a plain build and once with the `ctx` tracer. Record
  each as a single emulator reading. Keep the 32-, 982- and
  1472-byte pings, the 100-ping 8000-byte burst, and unplug/replug
  with the 32-byte recovery check. Repeat the 8000-byte burst after
  replug in the same leg. To pass, both runs must pass the leg's
  checks and return 100/100 replies in each 8000-byte burst. Require
  complete fragment allocation call and return coverage with zero
  failed `IFSMgr_GetHeap` returns in both traced bursts. The recorded
  leg's bulk receive check is the 100 x 8000-byte set, with six reply
  fragments per echo. It exercises repeated receive batches while
  the guest continues sending echo requests. The smaller pings
  check bidirectional progress and recovery after replug. The host
  case directly checks both notices with a continuously nonempty
  ring.
- Run the host test, `make check`, `make imports`, and the text,
  list and fragment checks.

## Open point

573. **Receive delivery through an NDIS interrupt** (task 6.3-R).
     If the readings still lose replies or show heap allocation
     failures, the accepted release-1 limitation stands. Consider
     proposal 2 in a separate design record. WINWDM would assert a
     virtual IRQ through VPICD for queued USB receive work, and the
     translator would drain it in `HandleInterruptHandler`, the
     deferred-IRQ context the inbox PCnet driver uses. Allocating a
     usable IRQ on Windows 95 is a risk for that design.
     Taken up by [record 0091](0091-windows-95-receive-through-ndis-interrupt.md):
     the interrupt-enabled build did not cure the loss (mixed delivery
     in the traced run), raised the average at each of the four payload
     sizes (individual timings overlap) and is compiled out of drivers; the accepted limitation stands.
