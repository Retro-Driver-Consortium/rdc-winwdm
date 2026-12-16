# 0091. Windows 95 receive through a virtual NDIS interrupt

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: superseded. The interrupt path is unproven and inactive: Windows 95 drivers no longer register an NDIS interrupt (build switch `W95_NDIS_INTERRUPT`, off, host tests only), and the receive drain is the timer path of record 0061 with a 0 ms first arm. See Results and Status. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap** - Task 6.3-R, the Windows 95 translator reading, and open
point 573 of [record 0061](0061-windows-95-receive-batches.md). The
[maintainers' decision](../roadmap.md#decided) was "Diagnose, then
interrupt design", taken when the Windows 95 translator was in release
1. Roadmap questions 574 and 580 since place WINWDM in release 2. The
Windows 95 criterion itself stays: 100 of 100 replies in both
8000-byte bursts.

## Diagnosis

Evidence is the OSR2 trace `wwi-w95net-w95-usbnet-ctx-2` (100
requests, 600 `IFSMgr_GetHeap` calls and returns, WINWDM.386 SHA-256
`315e6340...`, WKNDIS95.SYS SHA-256 `0f290afd...`; full hashes in
the readings), [issue 0002](../issues/0002-osr2-8000-byte-ping-loss.md)
and a read-only diagnosis of the same files. Read from the
trace:

- The capture holds all six reply fragments of request 2 in order, and
  VIP.386 sees all six. VIP calls `IFSMgr_GetHeap` at `1:522c`, reads
  the return at `1:5231` and takes the failure path at `1:53a4` on
  zero.
- Two returns are zero, fragments 3 and 4 of request 2 (payload
  offsets 2960 and 4440, 1500 bytes each). No other request has a
  zero return.
- Chunks are reused across replies. Request 2 draws three addresses
  request 1 had used (`c0f22020`, `c0f22600`, `c0fa6020`), and request
  4 repeats request 3's sequence. The two failed calls ask for
  chunks request 1 had held at those places.

Read from the OSR2 `IFSMGR.VXD` disassembly: the allocator scans the
existing net heap and then looks for a spare extent; when neither
holds a sub-page request it returns zero without allocating pages
(size check at `1:39d3` to `1:39de`). That branch has no test of the
calling context. `IFSMgr_FillHeapSpare` can add a 4 KB spare (`1:34c8`).

Inferred, not read: free space and the spare were short at the
two calls because of the timing of VIP's frees of the previous
reassembly relative to the next delivery. The trace logs no free
list, other heap users or spare refills, so it does not show why
request 2 alone fails. The earlier wording that the timer context
forbids heap growth is not supported: the allocator has no such test.
What differs between the paths is only when the fragments arrive
relative to VIP's frees and the system's spare refill. The inbox
PCnet control reached 100 of 100 by delivering from the deferred-IRQ
context (NDIS `1:674f`).

Whether an interrupt-context delivery avoids the zero return is
plausible and unproven. Only a reading can decide it, and the reading
must show 600 successful returns.

## Delivery path

Inbox `NDIS.VXD` connects a miniport interrupt with `VPICD_Virtualize_IRQ`
(retail `4:2686`, carry set means failure). It installs a hardware
interrupt callback (`1:66c3`) and leaves the virtual callback empty.
The hardware callback calls the miniport's ISR; when that asks for it,
NDIS queues a deferred event that calls `HandleInterruptHandler`
(`1:674f`). `VPICD_Set_Int_Request` raises a virtual interrupt in a VM
and therefore does not reach that callback. A synthetic IRQ that
nothing asserts physically would never run it.

Design: the translator registers an interrupt with
`NdisMRegisterInterrupt` (shared, `NdisInterruptLevelSensitive`) on a
line that really interrupts. `HandleInterruptHandler` runs the existing
`drain` with record 0061's bound of two receive events per pass. The ISR
sets its queue output when the receive ring, status or starved-send
flag has work and leaves the recognition output clear.

## Finding an IRQ on Windows 95

1. **The xHCI controller's own line, shared.** The host side already
   hooks that line (`src/kernel/vxd_irq.c`, `WkVpicdVirtualize` with
   the can-share option). Receive work is queued from the completion
   that the controller's interrupt reports, so the same physical
   interrupt is the natural trigger: the miniport hooks the same line
   shared, and its ISR sees the queued work. The ISR returns "queue"
   only for work already queued (a completion-in-progress flag was
   considered and cannot bridge either ordering, see Implementation
   notes). If the miniport's callback runs before the host's on a given
   interrupt, the work waits for a later interrupt or the 5 ms
   watchdog. Where the 9x host drives a controller without an
   interrupt (polling), this source does not exist.
2. **A line from the configuration manager.** Considered and not
   built. A free ISA-compatible line no hardware drives is only useful
   if the VMM can assert it, which is unproven. A shared level line the
   controller owns but that has no live host hook was also dropped: the
   miniport would unmask a line that nothing it hosts acknowledges. In
   the guest used, IRQ 10 belongs to the xHCI controller.
3. **PCI INTx.** The enumerated device's routed, possibly shared IRQ
   (the same as source 1 for an xHCI function).

The code that resolves source 1 at initialisation and connects with
`NdisMRegisterInterrupt` exists but is compiled out of drivers (Status),
including the registration thunk in `src/ndis/wkn95vmm.asm`, so
`WKNDIS95.SYS` does not import `NdisMRegisterInterrupt`.

## Fallback

In the switch-on build (host tests only, see Status) the design was as
follows. If no line was found, the registration failed, or no interrupt
arrived within 5 ms of work being queued, the translator kept the
two-frame timer path of record 0061. The timer was armed as a safety
net while work was queued even with the interrupt path up, and a firing
that found the ring empty ended. The translator could initialize in
timer mode after a registration failure. Halt marked the instance
halted, deregistered a registered interrupt, released the claim and
cancelled the timer before checking whether the instance could be
freed. The drivers' build has only the timer path.

## Open points

1. Whether the interrupt path avoids the zero return: not shown. The
   readings do not show that the miniport's ISR ever ran (the driver
   logs nothing about it), and the zero return occurred on fragments
   delivered by the deferred dispatch. The record is marked superseded.
2. Ordering of the miniport's and the host's callbacks on a shared
   line (source 1): not read. The post-replug trace shows the NDIS
   deferred-dispatch return `1:8bc5` on the stack for some fragments,
   so a deferred pass did run, but nothing logged whether `mpIsr` was invoked or
   in which order the hooks on the line ran.

## Readings and checks

- Host test: ISR and deferred handler run through a fake interrupt
  object; halt during a pass; registration failure falls back to the
  timer.
- OSR2: `w95-usbnet` and `w95-usbnet-ctx` 100 of 100 in both bursts
  and no zero `IFSMgr_GetHeap` return in 600 calls (not met, see
  Results); round trips at the timer-only level (added later); Windows 98 SE regression run (owed, see Results).
- xHCI98: its handling is read for the xHCI interrupt, recorded in
  the lane's notes.

## Results

Open point 1 is not answered in favour of the interrupt path. With `WKNDIS95.SYS`
SHA-256 `44d8b25f69e8bcbc71665bd5328a674c12e5389248ce77cae79751f024b58743`,
`wwi-w95net-w95-usbnet-7` and `wwi-w95net-w95-usbnet-ctx-8-rq` (single
emulator readings) each had 99 of 100 replies in both 8000-byte bursts.
The traced run after replug counted two zero `IFSMgr_GetHeap` returns,
both in one request (`heap_failures` 2, one failure window); the
pre-replug trace failed. The stacks captured for four datagrams show the delivery was mixed,
not off the timer path: eight fragments came through the deferred
dispatch (NDIS return `1:8bc5` on the stack) and sixteen through the
timer dispatch (`1:87b6`). Both zero allocation returns came through
the deferred dispatch, in one datagram (request 811, fragments 1 and
2). So mixed delivery still lost a reply, and a zero return occurs on
the deferred delivery context as well. ISR invocation and the order of
the hooks on the shared line were not observed: the driver logs no
registration, ISR or deferred-pass counts. The experiment shows no more
than that; it does not settle whether an interrupt-only delivery would
avoid the loss. The limitation of
[issue 0002](../issues/0002-osr2-8000-byte-ping-loss.md) stays.

The interrupt-enabled build also raised the average at each of the
four payload sizes; individual timings overlap. Average round trips
from the floppy ping logs, 32, 982, 1472 and 8000 bytes: `ctx-2`
(timer-only) 0.2, 0.5, 0.4, 2.6 ms; `-7` and `ctx-8-rq`
(interrupt-enabled build, first arm 5 ms; `ctx-8-rq` shows mixed
delivery, and neither run records a successful registration) 10.6,
10.5, 10.6, 12.1 ms and 10.7, 10.9, 10.6, 12.2 ms. The rig counted replies only and did not
catch it. It bought no cure, so the path was
disabled.

xHCI98 claims a free ISA interrupt for its controller and borrows the
controller's own line only by option, because other devices share it.
The translator here shared the host controller's line by design.

## Status

- `W95_NDIS_INTERRUPT` is off in every driver build (a host-test-only
  switch; a driver build with it on is a compile error). With it off
  `mpInitialize` neither queries IRQs nor registers, `ISRHandler` and
  `HandleInterruptHandler` stay NULL as in the base, and the first
  drain arm is 0 ms. The code stays for host tests (`wkn95_irq_test`).
- The second IRQ candidate set (the controller's assigned lines
  without a live host hook) was removed, and with it the host query's
  second mask and its CONFIGMG read: the query returns only the
  controller's shared level lines with a live `WINWDM.386` hook. Limit,
  to settle before the interrupt path is enabled: `WkIrqConnected` in
  `src/kernel/vxd_irq.c` accepts any live shared level hook on a line,
  so a different controller sharing the controller's assigned line
  satisfies the check although no hook of this controller is there.
- In the switch-on code, a Halt nested in the deferred pass leaves the
  deregistration and the free to a 5 ms cleanup timer that the outer
  pass sets when it ends, with host tests. It is unreachable in
  drivers while the switch is off.
  The nested case where a second deferred pass is already queued at
  Halt is not tested; it relies on OSR2's deregistration waiting for
  queued deferred callbacks (read in the disassembly, not in a guest),
  which is one more reason to prove the path before enabling it.
- Receive on the timer-only path was read again on OSR2,
  `wwi-w95net-w95-usbnet-9` (`WKNDIS95.SYS` SHA-256
  `7bfa2d0c81535b59eb3587bda047ec886c76dba9e228a08a47dce2ac2a34d9c8`,
  one emulator reading): average round trips, computed from the floppy
  ping logs with "<10ms" counted as 0, 0.17, 0.44, 0.35 and 2.1 ms for
  32, 982, 1472 and 8000 bytes. The `ctx-2` baseline averaged 0.2, 0.5,
  0.4 and 2.6 ms, so the 8000-byte average is 2.1 ms here against 2.59
  ms there; the smaller ones agree. `ctx-2` has no post-replug result,
  so the two-burst loss is not compared with it: here 99 of 100 in each
  8000-byte burst, the loss of issue 0002 as read before the interrupt
  build. With the registration compiled out the round trips are back in
  the timer-only range in this reading.
- The final build of this record (record kept per question 285 in
  drivers, no `NdisMRegisterInterrupt` import; `WKNDIS95.SYS` SHA-256
  `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a`)
  was read on OSR2 (`wwi-w95net-w95-usbnet-10-r2`, 25 of 27 checks,
  0.26, 0.49, 0.36 and 2.14 ms) and on Windows 95 retail
  (`wwi-w95net-w95rtm-usbnet-2`, 16 of 17 checks, 0.22, 0.46, 0.36 and
  2.13 ms, unplug and replug passed), one emulator reading each; the
  only failures are the 8000-byte losses of issue 0002. OSR1 and OSR2.5
  are not read.
- The Windows 98 SE regression run is owed. No 98 SE `usb-net` rig
  exists: the `w95` rig drives OSR2's Update Device Driver wizard and
  `WKNDIS95.INF`, and a 98 SE rig needs its own wizard flow. Against the
  base both shared binaries changed, not only the Windows 95 one:
  `WINWDM.386` (loader query `WkNdisSetIrqQuery`, `WkIrqConnected`,
  `WkPnpQueryControllerIrqs`) and `WKNDIS.SYS` (`hostQueryIrqs`, the
  larger host table, an `admit(NULL)` change). On 98 SE the new
  code that runs is the loader's extra export lookup and one pointer
  store, and the new `owner` guard in `admit()` of `WKNDIS.SYS`, which
  every send and request call also passes (their callers supply a
  non-NULL owner); the query functions are reached only from
  `wkn95.c`, and the host table only grew at its end. The 98 SE reading
  is still owed.
- Halt now runs the host release after `Halted` is set. In drivers
  the record follows question 285 and record 0030, section 3.7, as in
  the base: Halt frees it only when no pass is running, no timer
  setter holds a submission or a handed-off cancel, and the cancel
  stopped the firing or none was set; otherwise it is kept and never
  freed, and nothing in the timer callback frees it. Only the
  switch-on code (host tests) frees the record from the timer path
  after Halt; that would rest on NDIS leaving the timer storage alone
  after the callback returns, read for OSR2 only (`1:87b3`), and is
  one more point to settle before enabling the path.

## Implementation notes

WINWDM's hardware IRQ thunk stops the VPICD chain when its hosted ISR
claims and acknowledges the line. WKNDIS queues receive indications
later, in its adapter work loop. A completion-in-progress flag cannot
bridge either ordering. On OSR2 the miniport IRQ wrapper at `1:6718`
returns the recognition result to VPICD. The call at `1:8a86` lets the
miniport request the deferred handler independently of that result.
The translator requests it only for work already queued and leaves the
IRQ unclaimed so the controller still receives it. Delivery may use
a subsequent IRQ or the 5 ms timer, including between bounded passes.
Once the safety timer fires, any backlog uses the 0 ms re-arm.
The miniport deferred handler returns at `1:8bc5` on this OSR2 build.
The native hook's order and deferred delivery still require a guest
reading.

The translator publishes the ISR and deferred handler at driver
registration. It leaves EnableInterrupt and DisableInterrupt NULL.
OSR2 copies those handlers into the adapter block at `4:45fb` and
`4:460b`. The dispatch at `1:8ce0` and `1:8d04` dereferences the
interrupt object before synchronizing a supplied handler. The timer
fallback can have no interrupt object, and the controller driver owns
enabling and disabling the hardware line.

The optional host query identifies the claimed adapter's controller
through its PDO ancestry. It returns the controller's shared level IRQs
from its start configuration that have a live WINWDM hook. The routed
PCI INTx is already included in those resources. A free ISA line cannot deliver work without a
physical source, so it is not registered. No usable line or a refusal
of every candidate leaves the 0 ms timer path active. The registration
thunk restores the caller's flags because OSR2's VPICD failure branch
at `4:c7f1` can return with interrupts still masked.

Halt closes both asynchronous drains, deregisters the interrupt and
releases the hosted claim before canceling the timer. Host release waits
for a producer submitting a timer. If a bounded pass still owns a
submission at the cancellation point, Halt hands the single cancel
to that setter, which calls it after submission returns. This also
covers a Halt nested on the setter's stack, where waiting would stall
the setter. The reservation keeps the record live through the cancel.

The OSR2 deregistration routine at `4:c840` waits for outstanding deferred
callbacks. The dispatcher at `1:8bc5` still touches the interrupt object
after the miniport handler returns. Halt holds the record through that
barrier and clears the ISR's pending bit on return, including when NDIS
discards the request. It also clears the bit after a failed registration.
The deferred interrupt handler and any timer setter it calls leave
reclamation to Halt or the timer path. Halt can reclaim the record
after deregistration returns. In the switch-on code, if a timer still
owns it, the timer path can reclaim it after Halt completes and the
last owner leaves; in drivers such a record is kept (question 285).
On the OSR2 timer dispatch path that calls the miniport
(`1:87b3`), the epilogue uses the native miniport block and leaves
the translator's timer and context storage alone.
The bounded drain uses copies of the host's events, so releasing the
claim does not invalidate any data it reads.

Host tests cover a setter finishing during host release, Halt before a
pass submits its next timer, ISR calls on both sides of deregistration,
the dispatcher's access to the interrupt object after callback return,
registration failure after an ISR, and reclamation after a canceled or
late timer firing (`wkn95_irq_test`). The default build's test
(`wkn95_test`) covers the same timer cases with the switch off: a Halt
reached by `NdisSetTimer` during the re-arm hands the cancel to the
setter and keeps the record, a firing that overtakes submission is
followed by a re-arm for the backlog, and a late firing after a missed
cancel or a Halt nested in a pass leaves the record kept.
