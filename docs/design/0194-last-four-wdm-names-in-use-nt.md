# 0194 - The last four WDM names in use, exact on NT 3.1 to 4.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing. The scope is the maintainers' (maintainers: "The 13 in use (Recommended)").

Roadmap task 1.10. Finishes the 13 names of record [0192](0192-wdm-600-names-in-use-nt.md), section 1, whose other nine are done there. Amends record [0086](0086-nt-wdm600-and-kmdf.md), section 3.5.

## 1. `KeAreApcsDisabled`

The routine says whether the calling thread is in a critical region. NT 3.1 to 4.0 keep that count in the thread, at a place that differs between releases. The host knew the place on 13 kernel images and withheld the name on any other service pack.

It now finds the place when it starts. A thread of the host's own enters and leaves critical regions eight times, to a depth of three, and looks for the one field in the first 448 bytes of its thread object that goes down by one at each entry and up by one at each exit. Two such fields, or none, find nothing. The count is a byte in NT 3.5 and 3.51 and a dword in NT 4.0, on every image read so far. The check that was there before then runs on the result. A second thread then does all of it again and must give the same place.

On a kernel of the list, a result other than the listed place withholds the name. If the search finds nothing there, the listed place stays, and the earlier check must still pass on both threads. The host's log gives each result.

On a kernel outside the list the host cannot confirm the size of the thread object or the width of the count. It relies on the release for both: the published layouts of NT 3.5 to 4.0 give an object of 576 bytes or more, of which the search reads the first 448.

NT 3.1 exports no routine to enter a region, so there is nothing to watch, and the list of its three images stays, with the one check there was before. NT 3.1 also keeps no count for a mutex of its own that the thread owns, as read in a guest: there the answer is FALSE for a thread whose only claim is such a mutex, where the later systems and Windows 7 answer TRUE. A mutex that a hosted driver makes counts there too since record [0200](0200-driver-mutexes-on-nt-31.md). On another NT 3.1 kernel the name is answered by the IRQL alone at the 6.00 level and is not supplied below it.

## 2. `KeSetTargetProcessorDpc`

NT 3.51 and 4.0 have the routine. On NT 3.1 and 3.5 the host gave Microsoft's KMDF library a form for one processor, where every DPC has the same target and the call has nothing to do. Every hosted driver now gets it.

With several processors, NT 3.1 and 3.5 have no way to send a DPC to a chosen one. The name stays unresolved there, and a driver that imports it is not loaded.

## 3. `PoSetSystemWake`, `PoGetSystemWake`

A driver marks a wait/wake IRP that woke the system, and other drivers ask for the mark. The host ignored the first and always answered FALSE to the second. The mark is now a bit of the IRP's `Flags`, as on Windows 95, above every bit these kernels and the headers of the WDK 7.1 use. A new or reused IRP starts without it.

These systems do not sleep, so no device wakes them. The mark lets a stack that sets it read it back. Windows also logs which device woke the system; there is no such log here.

## 4. Tests

- `src/qa/hapcfind_test.c` searches made-up threads: a count of either width at every place, beside a clock, a count of calls, a flag that follows the region and a second field like the first.
- `src/qa/hapcfind_alter.py` alters the search in six ways, each of which the test must refuse, and holds eleven lines that bind the four names.
- `src/qa/wk6use.c`, the guest probe of record 0192, also calls the four: the answer before, inside, twice inside and after a region and with a mutex held; a DPC for each of the first two processors, which with two must run there; the mark on one IRP and not on another, gone after `IoReuseIrp` and on an IRP allocated where a marked one was freed, and on a wait/wake request.
- The readings are added to [wdm-600-names-in-use-readings.md](../testing/wdm-600-names-in-use-readings.md).
