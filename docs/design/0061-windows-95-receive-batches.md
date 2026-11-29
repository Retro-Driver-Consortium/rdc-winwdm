# 0061. Bound Windows 95 receive indications per timer firing

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed.

**Roadmap:** task 6.3-R, the Windows 95 translator reading.

In Windows 95 OSR2 emulator runs with 100 pings of 8000 bytes each, one
reply was lost when the translator indicated six fragments in a single
NDIS timer callback. VIP.386's heap allocation failed for two fragments.
Allowing control to return to NDIS between smaller batches may let the
system replenish the heap. The two guest readings below test that
hypothesis.

The timer pass of record 0030's Windows 95 translator indicates at most
two frames before completing the batch. A positive build-time override
of W95_RX_BATCH permits tests with other limits. Events left in the FIFO
keep their order, and status completion and the send resources notice
still wait until the queue is empty. The halt pass drains without a
budget.

After completing the batch, the callback checks for pending events or
status completion under Wkn95Lock. It requests a zero-millisecond firing
only when the adapter is live and a firing is not already armed. The
timer set uses the existing NdisSetTimer import, which is the function
called by the Windows 2000 DDK ndis.h macro NdisMSetTimer. It is called
with the lock released in the serialized NDIS timer context, with no
intervening indication that could invoke halt. Halt marks the adapter
before canceling and blocks re-arm even when it runs inside receive
completion. A nested firing consumes its pending mark and returns
without draining. The running callback checks the queue before it exits.

The Windows 95 host test checks two indications and one receive
completion per firing, FIFO order across firings, a single re-arm with
pending work, and no re-arm with an empty queue. Halt scenarios check
cancellation of the follow-up and halt from within receive completion
while frames are still queued. Stage Windows 95 OSR2 emulator runs of
100 pings of 8000 bytes each, one with the context tracer and one with
plain packet delivery. Check reply sequence coverage in both and VIP's
allocation results in the trace.
