# 0215 - Memory a driver gives back too early: a device deleted in a request, a mutex still held (Windows 95)

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

## 1. The fault

FTDI's own USB serial driver keeps the devices it made for its ports in a list whose links lie inside those devices. For `IRP_MN_REMOVE_DEVICE` it goes through the list, deletes a device with `IoDeleteDevice`, and only then reads the link to the next one out of the device just deleted (`ftserial.sys` of the driver 1.09.06). `WINWDM.386` gave the memory back at once, with the last reference. Where that emptied a page, the read met a page that was no longer there, and Windows 95 stopped with a page fault: on Windows 95 OSR2 at the third unplug of one session.

A driver must not touch a device it has deleted, but one that did so got away with it where the memory stayed readable for a while.

## 2. What changes

While a request of `WINWDM.386`'s own Plug and Play manager is with the drivers of a stack, a device deleted by anyone keeps the reference that its deletion would give back, and so its memory. The name, the driver's list and the shutdown notification let go of the device at once, as before. When the request has ended, the kept devices give their references back; with one request inside another, when the outermost has ended. With no such request out, the memory goes at once, as before.

It covers every request the manager sends down a stack and waits for, power requests included, except the shutdown's power request, whose wait has a limit. A request that never ends keeps the memory of what is deleted meanwhile; it stops the manager in any case.

It is not a rule for drivers: a device that is used after the request that deleted it has ended is still gone. That includes a request the driver leaves pending and a thread of its own ends: once it has ended, that thread finds the memory gone.

The change is in every `WINWDM.386`, those for Windows 3.x included.

## 3. A mutex still held in memory that is freed

The same driver's removal waits for its two threads and for a mutex in one wait. That takes the mutex; the driver never releases it, and deletes the device it lies in. The mutex was then still in the list of what its owner holds, here `WINWDM.386`'s own Plug and Play thread; the list ran through the mutexes themselves and so led into memory that had gone back. The owner's next mutex wrote its link there. With section 2 alone Windows 95 stopped with a page fault on that write: on OSR2 at the second replug, on the first edition at the seventh, each time at the list entry of a mutex of the device removed before.

Which mutexes are held, and by whom, now stands in records of `WINWDM.386`'s own: the mutex's address, its owner, for a thread of Windows' own its VMM handle, and what `KeAreApcsDisabled` asks. The release of a mutex, the end of a thread and `KeAreApcsDisabled` work from the records, and no link in a driver's memory is followed any more. So a mutex its driver overwrites or frees while it is held can harm no other mutex. What a held mutex shows in its own list entry is a valid address that leads nowhere; what a driver writes there is not read.

- **A block of the pool that is freed** takes the records of the mutexes in it along, in the same step with interrupts masked, before the memory goes. This holds for a device with its extension, for a block the driver frees with `ExFreePool`, and for the guarded blocks of `ExAllocatePoolWithTagPriority`; for the first two the pool now notes the length of a block. The mutex is neither released nor abandoned: either would wake a waiter whose wait may lie in the same memory.
- **`KeInitializeMutex`** drops the record of an old mutex at the same address.
- **At the end of its owner** a mutex is abandoned as before, the oldest first; one that is no longer a mutex of that owner's when looked at, because its driver has overwritten it, is only forgotten.

There is room for 64 records. When half of it is used, a wait at `PASSIVE_LEVEL` doubles it. Where the room is full before that, because the mutexes are taken above that level or no memory is had, a further mutex is held without a record: its owner releases it as ever, but it is not abandoned at the owner's end, does not count for `KeAreApcsDisabled`, and any thread of Windows' own passes for its owner if one of them holds it. So a mutex that a thread of Windows' own holds without a record can be taken by a second such thread at the same time; that needs 64 records in use before a hosted thread's wait at `PASSIVE_LEVEL` has made more room. A machine that holds so many at once has not been seen.

Windows 3.x keeps no such records, as it kept no lists.

**What it does not cover.** A thread that still waits on an object in freed memory, a timer still set, a DPC or a work item still queued there: these are errors of the driver on Windows NT too, and none was seen with this driver. A mutex held in memory that is not of the pool (a driver's image when it is unloaded, contiguous memory, a stack) no longer harms others, but its record stays, and the end of its owner still looks at it.

## 4. Tests

`src/qa/vmm_hio_test.c`: a deleted device readable while a request is out, also after an inner one has ended; a second deletion without effect; a device with a reference of its own kept past the request; all memory back at the end, and at once with no request out. `src/qa/vmm_pnplife_test.c`: in every removal of the model, the deleted device's memory is there while its driver's removal runs. Altered copies that must fail: `src/qa/vmm_power_alter.py` and `src/qa/vmm_native_alter.py`.

For section 3, `src/qa/vmm_sched_test.c` with the freed page made inaccessible, each for a hosted thread as the owner and for a thread of Windows' own: two mutexes between two others, freed by the owner, or by another thread; made anew as they were and after being overwritten; overwritten, and then an unrelated mutex made, an unrelated block freed, their own block freed, or nothing done until the owner's end. Each time the others stay held, a further mutex is taken and released, and the owner's end abandons the one left. With more mutexes held than there is room for: 200 above `PASSIVE_LEVEL`, 200 with no memory to be had, and 200 for which the room grows. `src/qa/vmm_hio_test.c`: a mutex in a deleted device that a reference still keeps can be released, and its record goes with the memory. `src/qa/vmm_mem_test.c` and `src/qa/wdxppool_test.c`: the pool tells of each block with its length before the memory goes, and not of a pointer that is not its own. Altered copies: `src/qa/vmm_mutant_alter.py`.
