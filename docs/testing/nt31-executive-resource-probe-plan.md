# NT 3.1 hosted executive resource guest probe

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Run the hosted driver through WDMHOST on NT 3.1. Use NT 4.0 or XP as a
native reference and record which exports each kernel supplies. Use a bounded
watchdog. Record grant order separately from whether reservations prevent
barging. This plan records no guest run.

| Audit rows | Guest checks |
| --- | --- |
| `ExInitializeResourceLite`, `ExReinitializeResourceLite`, `ExDeleteResourceLite` | Start with caller-supplied nonpaged storage. Read initial owner entries, ActiveCount, Flag, waiter counts and ContentionCount. Acquire shares from enough threads to grow the table, release all shares, reinitialize and repeat. Delete while quiescent, compare pool use across repeated cycles and record visibility in the kernel's resource diagnostics. |
| `ExAcquireResourceExclusiveLite`, `ExTryToAcquireResourceExclusiveLite`, `ExIsResourceAcquiredExclusiveLite` | Hold exclusive recursively and queue two writers and readers. Record grant order after the final exclusive release and after the final shared release. Schedule a late try between release and waiter execution to verify that the grant is reserved. Verify exclusive recursion, try failure against another owner and the exclusive query from both threads. |
| `ExAcquireResourceSharedLite`, `ExAcquireSharedStarveExclusive`, `ExAcquireSharedWaitForExclusive` | With a shared holder and a queued writer, try from the holder and an unrelated caller. Ordinary shared permits only recursion, StarveExclusive permits both, and WaitForExclusive defers both. Queue each kind behind an exclusive owner and observe the readers' grants. Include a strict shared recursion whose original hold is released by another thread while it waits. |
| `ExGetExclusiveWaiterCount`, `ExGetSharedWaiterCount` | Observe one count per queued request and a drop at grant even before the granted thread resumes. Deliver an alert before grant and verify that the waiter remains counted. Read ContentionCount and ActiveCount at each transition. |
| `ExIsResourceAcquiredSharedLite`, `ExReleaseResourceLite`, `ExReleaseResourceForThreadLite`, `ExSetResourceOwnerPointer` | Hold shares with distinct recursion counts and query from an unrelated thread. Release by each owner's ID. Transfer a recursive share and a recursive exclusive hold to tagged IDs and release each from another thread. Verify the former owner no longer reports the hold. Try unknown owner IDs only on the hosted implementation because native checked builds can reject invalid ownership by bugchecking. |
| `ExConvertExclusiveToSharedLite` | Convert an exclusive hold of recursion two with a writer and several readers pending. Verify that the converting thread retains both shares, the readers are already granted, and the writer stays queued until every shared hold is released. |

Record incoming and returning IRQL and normal kernel APC delivery state.
Exercise nonwaiting calls at DISPATCH_LEVEL on the host and verify that
they preserve IRQL. Use an SMP guest when its HAL is available to observe
late arrivals before granted threads resume.
