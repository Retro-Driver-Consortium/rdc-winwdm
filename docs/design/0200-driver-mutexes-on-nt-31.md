# 0200 - A hosted driver's kernel mutexes on NT 3.1

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

Roadmap task 1.25. Replaces the KMDF loader's event of record [0101](0101-own-kmdf-framework.md), section 9 ("NT 3.1's mutex"), and changes what record [0194](0194-last-four-wdm-names-in-use-nt.md), section 1, says of a mutex on NT 3.1.

## 1. The fault

`KeInitializeMutex` takes a level. NT 3.1 orders a thread's mutexes by it: a wait for a mutex whose level is not above the highest one the thread owns stops the system with 0x0000000D (`MUTEX_LEVEL_NUMBER_VIOLATION`), unless the thread owns that mutex already. A thread that owns none is at level 0. Later systems ignore the level, and drivers for them pass 0. So:

- a hosted driver that makes a mutex of level 0 stops NT 3.1 at its first wait for it;
- with level 1 in place of 0, a driver that holds two mutexes stops at the second one.

The host itself had one such mutex, for the names of timers (`hxptimernt.c`), reached by a driver that creates a timer with a name.

## 2. What the kernel offers

Read in the NT 3.1 kernel (`NTOSKRNL.EXE`, SHA-256 `3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f`; facts only), at its exports:

| Routine | RVA | What it shows |
| --- | --- | --- |
| `KeInitializeMutex` | 20BA6 | type 3, size 20h, the owner at 18h, the level at 1Ch |
| `KeInitializeMutant` | 35216 | type 2, size 20h, the owner at 18h, an abandoned flag at 1Ch |
| `KeWaitForSingleObject` | 12C96 | type 3: compares the level with the thread's and stops with 0Dh; type 2: no level; both: free or owned by the caller is taken |
| `KeWaitForMultipleObjects` | 14866 | the same two cases, for any and for all |
| `KeReleaseMutant` | 1A796 | raises `STATUS_MUTANT_NOT_OWNED` for another thread, counts the owner's releases, wakes the next at the last one |
| `KeReleaseMutex` | 15B26 | the same for type 3; a normal kernel APC is held back while the thread owns such a mutex |
| `KeReadStateMutex` | 49036 | gives back the count at 4, which both types keep alike |

The Mutant object is the kernel's own mutex for programs. It has everything a driver's mutex needs but one thing: a thread that owns it still takes normal kernel APCs. Both routines are exported, and the DDK of NT 3.1 does not name them. There is no other way in the kernel: its documented mutex has the level check, and an event has no owner and no recursion.

## 3. The design

On NT 3.1 every hosted image gets the host's `KeInitializeMutex`, `KeReleaseMutex`, `KeWaitForSingleObject`, `KeWaitForMutexObject` and `KeWaitForMultipleObjects`, at every WDM level, whether it imports them or asks for them by `MmGetSystemRoutineAddress`. On NT 3.5 and later nothing changes.

- **Init** makes a Mutant object in the driver's `KMUTEX`, which has its size, and ignores the level, as later systems do. It writes a mark over the `Size` of the object's header. The kernel's own objects have 20h there, so a wait can tell a driver's mutex from a Mutant object that a program made. Nothing in the kernel's waits and releases reads `Size`. `KeLeaveCriticalRegion` (RVA 16D66) takes the dispatcher lock at any IRQL up to `DISPATCH_LEVEL`, so a release at that level is as good as before.
- **Waits** go to the kernel, and the thread enters a critical region once for each marked object that the wait took: the one its status names, or all of them for a wait for all. That gives the missing APC exclusion. The region is the one the host verified for this kernel (record [0040](0040-wdm-120-remaining-names.md), step 9), and a driver's own `KeEnterCriticalRegion` uses the same count.
- **Release** releases the Mutant object, then leaves the region. With `Wait` TRUE the kernel returns with its dispatcher lock held for the driver's next wait, and leaving the region takes the same lock. So the owner raises to `DISPATCH_LEVEL` and leaves the region first: the kernel then only notes a waiting APC. The kernel's own release takes that level as the caller's, and the host puts the caller's own in its place, which is the byte of the thread that the next wait gives back. The release and the next wait are one step, as documented, and the APC comes in that wait, with the mutex released.
- **`KeReadStateMutex`** is the kernel's.

The region is entered after the wait. Entered before it, a normal kernel APC that is to end a wait for several objects could not come. Between the wait's end and the region an APC can run with the mutex owned. The driver has not run yet, so it finds nothing half changed. An APC that suspends the thread just there, or waits for another thread that needs the mutex, holds the mutex up. Entered before the wait, the same APC would be kept out for as long as the wait lasts, which is the larger risk of the two. The kernel offers no way to do both in one step. Such an APC and such a driver were not met; without the change the same driver stops the system at its first wait.

What differs from later Windows:

- A normal kernel APC can run in the short time after a wait named above, while the thread owns the mutex.
- Where the kernel's `KeReleaseMutant` does not have the one known place that stores that byte (`8A 44 24 n 88 r n n n n EB`, with the register that holds the thread; at 9Eh of the routine in build 528, thread byte 1D1h), a release with `Wait` TRUE is made as with FALSE, and another thread can run between it and the next wait. The host's log gives the place, or 0.
- On an NT 3.1 kernel outside the three known ones the region is not verified, and the mutexes work without the APC exclusion.
- If a kernel lacked the two exports of the Mutant object, the names would stay the kernel's own, with its levels. No such NT 3.1 kernel is known.

The host's log says which of the three forms is used.

The own KMDF loader's mutex becomes such a mutex, and the event with its table of four goes. The loader is still refused where the region is not verified, since its held sections call out. It gains the ownership and recursion that the event lacked.

The names of timers use the same mutex. Were the Mutant exports missing, that lock would be the kernel's own mutex at the highest level, which every thread may take.

Where the region is verified, `KeAreApcsDisabled` now answers TRUE on NT 3.1 for a thread that owns a driver's mutex, as every later system does.

## 4. Not covered

- A native driver, one that the host does not load, that makes a mutex of level 0. NT 3.1's own rule holds for it.
- A driver that ends a thread while it owns a mutex. Later systems stop or give the mutex up as abandoned; the host does not look for it.

## 5. Tests

- `src/qa/hmutex31_test.c` runs the routines over a dispatcher with NT 3.1's level check and its Mutant object. It first shows the fault with the kernel's own mutex, at level 0 and at level 1 with two held. Then: two held at once, recursion, the owner, the region only after the wait, a release with `Wait` TRUE, waits not taken, other objects, abandonment, waits for any and for all, 64 objects, and an exception in each call.
- `src/qa/hmutex31_alter.py` runs it on altered copies, each of which must fail its check.
- `src/qa/wdm_level_surface.py` holds the lines that bind the five names, and that no other file of the host uses the kernel's own mutex.
- `src/qa/kmdf_nt3_host_test.py`: the loader refused without the mutex, the region or the leave.
- `src/qa/wk6use.c`, in a guest: two mutexes of level 0 owned at once, one of them twice; the five names looked up at run time; another thread refused, then served; the values the releases give; a release with `Wait` TRUE, the wait after it and an APC that comes in that wait; waits for any and for all; and a normal kernel APC that waits for the release, with the same APC to a thread that owns none as the control.
- The readings are in [nt-31-driver-mutexes.md](../testing/nt-31-driver-mutexes.md).

## 6. Provenance

The facts of section 2 are read from the exports of the kernel named there. Nothing is copied.
