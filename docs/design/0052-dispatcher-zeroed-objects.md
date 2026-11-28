# Dispatcher objects in zeroed memory

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed. It is agreed once an independent review agrees it under the
maintainers' blanket decision (maintainers: "Existing and future"; maintainers:
"Yes, covers rdc-winwdm (Recommended)"; `docs/roadmap.md`, question 11).

## Why

Reading 3.3-R loads the vendor's unchanged `ftserial.sys` (a Windows 98
driver) under WINWDM.386 on Windows 95. Right after its AddDevice the VMM
image faulted in `signalObject` (`src/kernel/vxd_sched.c`): the wait list
of the signalled object had both links NULL, the wake took address 0 for a
wait block and read the real-mode vector table as a thread pointer. A
diagnostic image logged the object (header words 0, 1, 0, 0 after the
signal; entry words equal to the vector table). The object is therefore an
event in memory that was zeroed and never passed to `KeInitializeEvent`.
What the Windows 98 kernel does with such an object is not read here
(record 0041: `NTKERN.VXD`'s `KeSetEvent` is not read), so this record
chooses WINWDM's behaviour and claims nothing of that system's. Which event
of the driver it is, is not identified.

## What is accepted

- A dispatcher object whose wait list has both links NULL is taken as an
  object without waiters. Its list is made empty at its first signal
  (`signalObject`, so `KeSetEvent`, `KePulseEvent`, timers and the fast
  mutex's event) or at its first wait that has to queue (`waitObjects`).
- Its Type is read as it is: 0 is a notification event. A synchronization
  event or a timer in zeroed memory therefore does not reset itself on a
  satisfied wait; it is not initialised, and is not guessed to be one.

## What is not accepted

- A list with one link NULL, or whose first entry is not a wait block of
  the object (its `Object` field differs): nothing is woken, the list is
  left as it is, and one line says so. Waiters are never dropped.
- Zeroed semaphores (Limit 0: every release is refused) and mutexes (no
  owner: every release is refused): not tolerated, as before.
- A wait outside a WINWDM thread (`waitOutsideThread`) never queues and is
  unchanged.

## Concurrency

On this single processor the pass, the DPCs and the threads do not
interleave, and an ISR touches only the DPC queue (the contract of
`vxd_sched.c`); making a list at first use is not interleaved with another
change of it.

## Test

Host test `vmm_sched_test`: an event in zeroed memory set (state 1, empty
list); a WINWDM thread waiting on one, woken by the set; a list with one
link NULL and a list holding a foreign entry, each left unchanged by a set.
Host-tested only: the guest reading 3.3-R is open.
