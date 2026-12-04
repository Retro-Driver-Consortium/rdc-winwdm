# Dispatcher objects in zeroed memory

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' decision on proposed design records (roadmap question 11),
an independent review having checked first-use initialization and rejection
of malformed dispatcher objects against the implementation.

## Why

Reading 3.3-R loads the vendor's unchanged `ftserial.sys` (a Windows 98
driver) under WINWDM.386 on Windows 95. Right after its AddDevice the VMM
image faulted in `signalObject` (`src/kernel/vxd_sched.c`): the wait list
of the signalled object had both links NULL, the wake took address 0 for a
wait block and read the real-mode vector table as a thread pointer. A
diagnostic image (commit a0e99f4 of `wt/rel1r-ftdi`, WINWDM.386 SHA-256
`66d7cbfac8b5538450739a575959da9ed134a159157adb7266c151060d39411b`, run on
the guests as the legs `rel1r-3.3r-{osr2,rtm}-uhci-ftdi-r8`, with the
vendor's `ftserial.sys`, SHA-256
`34fb8339a3a460c8ed80903de77c3b4c894a46e4fe293bc3269325c6c5c32451`; see
`docs/testing/release-1-ftdi-faults.md`) logged the object (header words 0, 1, 0, 0 after the
signal; entry words equal to the vector table). The object is therefore an
event in memory that was zeroed and was not initialised (an inference: an event
initialised and then zeroed would look the same).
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

- A list that cannot be used: one link NULL (either one), or an end that is
  not the head and not a wait block of the object (its `Object` field
  differs). A signal wakes nothing from it and a wait that has to queue (in a WINWDM thread) is refused with
  STATUS_INVALID_PARAMETER before any block is queued; the unusable list is
  left as it is and one line is logged. In a wait on several objects, a
  zeroed object listed before the refusal has had its list made empty
  (both links NULL is repaired as it is met); nothing is queued. Waiters are never dropped.
- Zeroed semaphores (Limit 0: every release is refused) and mutexes (no
  owner: every release is refused): not tolerated, as before. A zeroed
  fast mutex (Count 0) makes ExAcquireFastMutex queue on its zeroed event,
  which nothing sets, so the acquire waits; not tolerated either.
- A wait outside a WINWDM thread (`waitOutsideThread`) never queues and is
  unchanged.

## Concurrency

On this single processor the pass, the DPCs and the threads do not
interleave, and an ISR touches only the DPC queue (the contract of
`vxd_sched.c`); making a list at first use is not interleaved with another
change of it.

## Test

Host test `vmm_sched_test`: an event in zeroed memory set (state 1, empty
list); a WINWDM thread waiting on one, woken by the set; for a list with
Flink NULL, one with Blink NULL (also an empty-looking one) and one with a
foreign entry at both ends, a set that wakes nobody and a wait that is
refused, the list unchanged each time; a queued waiter that is not woken
while its list loses Blink and is woken once it is restored; a wait on a
good and an unusable object, refused with the good list as it was; a
refused wait on five objects (more than the inline wait blocks), the pooled
blocks given back. Host-tested only: the guest reading 3.3-R is open.
