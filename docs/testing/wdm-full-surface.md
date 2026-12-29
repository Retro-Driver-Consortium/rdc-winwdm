# Full WDM 1.0 and 1.10: every name and behaviour, read

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What stands between RDC WinWDM and the whole of WDM 1.0 on Windows 95 and the whole of WDM 1.10 on NT 3.1 to 4.0. Neither is reached: no list below is empty.

## 1. The measure

- **Surfaces:** WDM 1.0 is the 320 names of [design record 0022](../design/0022-wdm-10-surface.md); WDM 1.10 is the 354 names of [design record 0005](../design/0005-wdm-110-surface.md). Every 1.0 name is also a 1.10 name.
- **References:** Windows 98 First Edition for 1.0, Windows 2000 for 1.10, as Microsoft's public documentation describes them and as this project's test drivers have read them there.
- **exact:** the routine that binds was read in the source and nothing was found that differs from the documented contract. It is a reading, not a proof: no guest ran for it, and the pages of the documentation were not fetched again for it.
- **narrower:** a difference that the code or a design record shows.
- **not compared:** this project's own code, or a part of it between the driver and Windows, not read well enough or with no public contract.
- **Windows' own routine:** on NT, the release's kernel or HAL gives it and nothing of this project is between; how it differs from Windows 2000's is the release's own affair and was not read. Such a row says so in `marks.csv`; where the driver host puts something of its own there under a condition, the name is marked not compared and the condition given. Both were read from the host's import resolution and linker, not from a run.

The lists are in [wdm-full-surface/](wdm-full-surface): `marks.csv` and `behaviour.csv` are kept by hand, `wdm-95.csv` and `wdm-nt.csv` are written from them by `src/qa/wdm_full_surface.py write`, and `make check` runs `check`. The check holds the tables to the lists and the code's names; it does not show that the named routine is the one that binds, or that it does what its row says. An "exact" is one reading: a second reading of a few such rows found some too generous, and those were changed, so take the rest as likely, not as proved. The `Level` column of `wdm-95.csv` separates the 1.0 names from the names only 1.10 has.

## 2. Counts

<!-- counts: written by src/qa/wdm_full_surface.py -->

| System | Surface | Names | Exact | Narrower | Not compared | Windows' own routine |
|---|---|---|---|---|---|---|
| 95 RTM | 1.0 | 320 | 223 | 92 | 5 | 0 |
| 95 RTM | 1.10 | 354 | 247 | 102 | 5 | 0 |
| 95 OSR2 | 1.0 | 320 | 223 | 92 | 5 | 0 |
| 95 OSR2 | 1.10 | 354 | 247 | 102 | 5 | 0 |
| NT 3.1 | 1.10 | 354 | 131 | 53 | 40 | 130 |
| NT 3.5 | 1.10 | 354 | 82 | 45 | 40 | 187 |
| NT 3.51 | 1.10 | 354 | 77 | 42 | 41 | 194 |
| NT 4.0 | 1.10 | 354 | 51 | 28 | 34 | 241 |

Behaviour that is no function (`behaviour.csv`):

| System | Items | Exact | Narrower | Not compared | Windows' own |
|---|---|---|---|---|---|
| 95 RTM | 92 | 32 | 57 | 3 | 0 |
| 95 OSR2 | 92 | 32 | 57 | 3 | 0 |
| NT 3.1 | 60 | 11 | 28 | 12 | 9 |
| NT 3.5 | 58 | 11 | 27 | 11 | 9 |
| NT 3.51 | 55 | 11 | 24 | 11 | 9 |
| NT 4.0 | 55 | 11 | 22 | 11 | 11 |

<!-- end of counts -->

## 3. The ten differences that matter most

The order is a judgement about what drivers for USB, audio, input, storage and serial devices do; it is not a count of the imports of real drivers.

1. **Windows 95, power:** `PoCallDriver` is `IofCallDriver` and `PoStartNextPowerIrp` does nothing, so power IRPs are neither serialized per device nor ordered for inrush.
2. **Windows 95, pool:** a block of a page or more is not page aligned.
3. **NT 3.1 to 4.0, DMA:** every bus master is described to the HAL as reaching 32 bits, and its scatter/gather lists are made from the MDL's frames: a master that asked for fewer bits can be given addresses above its limit.
4. **Windows 95, DPCs:** a queued DPC runs at the next pass, not when the IRQL drops.
5. **Windows 95, threads:** a hosted thread runs until it waits; one that spins stalls every other thread, DPC and timer.
6. **Windows 95, programs:** a program reaches a driver through `\\.\WDMKIT` only ([record 0004](../design/0004-vmm-stage-2.md), section 3.12; [record 0029](../design/0029-vmm-win32-gateway.md)): an unchanged program's `CreateFile` of the driver's link, `ReadFile`, `WriteFile` and `SetupDi` interface lists do not reach it.
7. **Both, WMI:** `IoWMIRegistrationControl` answers success and no `IRP_MJ_SYSTEM_CONTROL` is ever sent.
8. **Windows 95, user-mode requests:** `ExGetPreviousMode` always answers `KernelMode`, and `ObReferenceObjectByHandle` does not take a program's handle, so a program's event cannot be given to a driver.
9. **Both, Plug and Play resources:** no rebalance; on NT no `IRP_MN_FILTER_RESOURCE_REQUIREMENTS` either.
10. **Windows 95, removal:** a surprise removal is followed at once by `IRP_MN_REMOVE_DEVICE`, without waiting for open handles.

## 4. What looks impossible, or larger than its use

- **Preemptive kernel threads on Windows 95.** The hosted threads are RDC WinWDM's own, run one at a time from a dispatch pass. Making them threads the VMM schedules would put every service of this backend, which now takes masking interrupts or nothing as its lock, in reach of preemption in ring 0. No code is planned. What a driver sees today: its threads and work items run until they wait; one system work item runs at a time; a thread that polls in a loop for something a DPC, a timer or another thread sets does not get it, and the machine stands. A smaller step would help such a poll and needs no preemption: `KeStallExecutionProcessor` called at `PASSIVE_LEVEL` in a hosted thread could run the expired timers and queued DPCs, as an interrupt would on Windows 2000. It is not built; no driver is known to need it.
- **WMI data collection.** None of these systems has a consumer: no WMI service or provider that asks, and no program interface to ask through. What a driver sees today: `IoWMIRegistrationControl` succeeds, no `IRP_MJ_SYSTEM_CONTROL` arrives, and `IoWMIWriteEvent` fails, so that the event stays the driver's to free. A driver that fills its data blocks only when asked is never asked, and works without it. Sending `IRP_MN_REGINFO` alone would have nothing to hand the answer to, so no smaller step is known to help a driver. No code is planned.
- **Kernel handles on NT 3.1 to 4.0.** These kernels have one handle table per process; `OBJ_KERNEL_HANDLE` has no meaning there.
- **SetupDi device interfaces on NT 3.1 to 4.0.** The systems have no such programming interface, so there is nothing for a program to list them with.
- **What only the release's kernel holds** (marked Windows' own routine on NT): its own routines are not replaced.
