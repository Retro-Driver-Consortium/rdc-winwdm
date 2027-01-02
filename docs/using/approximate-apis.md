# Approximate WDM names

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page lists the WDM 1.20 and 6.00 names RDC WinWDM provides only in part, provides under an option, or cannot supply. It also describes related KMDF and AVStream limits. See the [summary by area](#summary-by-area) for the counts.

## How to read it

The page has three parts: the WDM 1.20 tables (the sections from Volatile registry keys to IoReleaseRemoveLockAndWaitEx), [WDM 6.00](#wdm-600-the-windows-7-level), and [KMDF](#kmdf-19-and-111). Windows XP is the reference of the WDM 1.20 part only; the WDM 6.00 part is read against Windows 7 and adds columns for Windows 2000, XP and Server 2003, where adopted drivers get the level.

The WDM 1.20 part is the binding inventory of [WDM 1.20 XP step 13](../testing/wdm-120-xp-step13.md) (`docs/testing/wdm-120-surface/xp-step13-bindings.csv`): 614 kernel and HAL names, the 466 of `wdm.lib` and the 148 XP-extra pairs of [design record 0063](../design/0063-wdm-120-xp-standard.md). A name RDC WinWDM provides exactly, or whose binding the records class as the system's own, has no row here. A binding is one of these, and a cell holds one of them:

| Cell | Meaning | Inventory classification |
| --- | --- | --- |
| `ok` | the system's own name, or an RDC WinWDM form that does what Windows XP's does (not counted in the README table) | native-verified, exact |
| `A` | approximate and bound by default: a narrower contract than Windows XP's | default-retained, from a baseline partial (`legacy-partial`) |
| `P` | bound by default; its XP behaviour is not yet checked, so it is not called exact | default-retained, `hosted-pending` |
| `O` | approximate and bound only when the approximate WDM 1.20 option is on; without it an import is refused, and on the 98 family a call by a driver importing it from `WKW120.SYS` directly is refused (record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 8) | option-only |
| `N` | not provided in either mode: a driver that imports the name is not loaded | held |

The columns are the systems of the inventory. `95` is Windows 95 RTM and OSR2: the two profiles carry the same entry for every name. `98 SE, Me` is Windows 98 Second Edition and Me, whose entries agree for every approximate or held name (they differ only in names that are native on one and exact on the other). `2000` is Windows 2000 RTM, SP1, SP3 and SP4, whose entries agree for every name here, and describes only a driver adopted through a loader stub (`HOSTCTL wdm120 adopt`); every other driver on Windows 2000 sees the system's own WDM. Windows 98 First Edition and Windows XP are not columns: First Edition does not need RDC WinWDM and XP is the reference.

The option is the approximate WDM 1.20 option of [Installing RDC WinWDM](install.md) and [Highest WDM level](maximum-level.md). On Windows 98 First Edition, Second Edition and Me, Setup offers the services as an optional, system-wide supplement. The `O` and `N` cells for SE and Me describe that supplement. Both approximate options keep the system's WDM level, 1.00 on either edition of Windows 98 and 1.05 on Me (design record 0042, section 4.2).

Nine cells are corrected against the code where the inventory's one host entry per NT release cannot say it: `KeDeregisterBugCheckCallback` is a partial host form on NT 3.1 (`src/host/hexport.c`, `src/host/hkernel2.c`), `KeQueryRuntimeThread` is not provided on NT 3.1 and is approximate on NT 3.5, 3.51 and 4.0 (`src/host/hruntime.h` answers only for eight identified kernel images, two of NT 3.5, two of 3.51 and four of 4.0), `ExSetResourceOwnerPointer` is not provided on NT 3.5 and 3.51 and `ExAcquireSharedStarveExclusive` not on NT 3.5 (their kernels do not export them and the host has no form of its own there), and `KeSetTimerEx` is approximate on NT 3.1, 3.50 and 3.51 for a periodic timer only, synchronization or notification (see Timers and UUIDs).

On FE, SE and Me, `IoReportTargetDeviceChangeAsynchronous` is supplied only with an approximation option, as an approximation: it queues a copy of the notification when the callback is NULL. A non-NULL callback returns `STATUS_NOT_SUPPORTED` because the supplement cannot keep its code loaded. NTKERN does not deliver the custom target event. The import is available with an approximation option, a bound image hold and the native report. FE refuses `IoRequestDeviceEject` because its CONFIGMG has no eject transaction. SE and Me retain the native VOID request, which queues the operation through CONFIGMG. The supplement's `IoRequestDeviceEjectEx` queues a separate worker that invokes CONFIGMG's synchronous operation. [0109](../design/0109-wdm-120-98-family-exact-bindings.md) sections 6.1 and 6.2.

## Volatile registry keys on Windows 95, 98 and Me

`ZwCreateKey` with `REG_OPTION_VOLATILE` creates a key in memory for the
current boot, on Windows 95, 98 and Me alike: their registry has no
volatile keys. Hosted drivers see it through WINWDM's registry calls. Native
programs, including REGEDIT, cannot see these keys (class B). The immediate
parent must exist, every child of a volatile key must also be volatile, and
a volatile create at an existing native key returns `STATUS_OBJECT_NAME_COLLISION`.

Also on Windows 95: `IoGetCurrentProcess` returns one resident system process object (per-process attachment is class C); `IoInvalidateDeviceState` sets the problem or drives surprise removal or reenumeration for the states Windows 95 can represent and has no native resource rebalance or user-interface update; `IoRegisterDeviceInterface` keeps its link and parameters by device instance, class and reference across restarts, and a node without a device id keeps a session-local identity. [0004](../design/0004-vmm-stage-2.md) section 3.16.

## Time-zone conversion

On 95 both names return the time unchanged: the VMM backend's system time is the CMOS clock, which Windows 95 keeps in local time, so a UTC time from elsewhere is off by the bias. On 98 SE and Me a bias is read once at the supplement's start from `ActiveTimeBias` and the system time is taken as UTC; it is stale after a change of time zone or daylight saving until the next start. NT and 2000 use the system's own names.

Records: 0042 section 3.3 and 4.4; [maximum level](maximum-level.md).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExSystemTimeToLocalTime` | O | ok | ok | ok | ok | O | ok | [0040](../design/0040-wdm-120-remaining-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExLocalTimeToSystemTime` | O | ok | ok | ok | ok | O | ok | [0040](../design/0040-wdm-120-remaining-names.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Executive resources, fast mutexes, S-lists

98 SE, Me: `ExAcquireSharedWaitForExclusive` is not provided in either mode (record 0109: no native resource ownership and waiter insertion under one lock). `ExAcquireSharedStarveExclusive` uses `ExAcquireResourceSharedLite`, so it waits behind an exclusive waiter (a caller holding what that waiter needs can deadlock) and admits a recursive shared acquire; `ExReleaseResourceForThreadLite` releases for the calling thread only; `ExSetResourceOwnerPointer` changes nothing; `ExConvertExclusiveToSharedLite` releases and acquires again, so another thread can take the resource between. On 98 SE and Me the supplement's `ExTryToAcquireFastMutex` raises to `APC_LEVEL`, takes the count from 1 to 0 in one exchange and saves the previous IRQL where the system's `ExReleaseFastMutex` reads it, as Windows XP's HAL does; a held mutex is refused with nothing changed. It is registered only where the system's HAL has no such export (record 0090). NT 3.1: the host's Lite resources (the system has none) grant in the native order, but an acquire that waits does so without a timeout, so it never raises the priority of the owning threads or reports a possible deadlock, and a release wakes an exclusive waiter without a priority boost and ignores a release by a thread that holds nothing instead of stopping with `RESOURCE_NOT_OWNED`. On NT 3.1 to 4.0 `ExInterlockedFlushSList` is the host's: with CMPXCHG8B it detaches the chain in one exchange of the whole header, clearing the depth and keeping the sequence as Windows XP does, and the host's push and pop exchange the whole header too; without CMPXCHG8B the host's push, pop and flush take one lock with interrupts masked. On a multiprocessor without CMPXCHG8B whose kernel has a push or pop of its own, or when the processor count is unknown under the same CPU and kernel conditions, the hosted family is withheld: a private lock cannot join the kernel's caller-locked list operations on another processor (record 0090).

NT 3.5 does not export `ExAcquireSharedStarveExclusive`, `ExSetResourceOwnerPointer` or `ExReinitializeResourceLite`, and NT 3.51 not `ExSetResourceOwnerPointer`; the host has no form of its own for them there, so a driver that imports one is not loaded (record 0192).

Records: 0042 section 4.4; 0096; step 6; 0192.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExAcquireResourceExclusiveLite` | ok | A | ok | ok | ok | ok | ok | [0096](../design/0096-nt31-executive-resources.md) |
| `ExAcquireResourceSharedLite` | ok | A | ok | ok | ok | ok | ok | [0096](../design/0096-nt31-executive-resources.md) |
| `ExAcquireSharedStarveExclusive` | ok | A | N | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0096](../design/0096-nt31-executive-resources.md) |
| `ExAcquireSharedWaitForExclusive` | ok | A | ok | ok | ok | N | ok | [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 6.3, [0096](../design/0096-nt31-executive-resources.md) |
| `ExConvertExclusiveToSharedLite` | ok | ok | ok | ok | ok | O | ok | [wdm-120-s2](../testing/wdm-120-s2.md), [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExReleaseResourceForThreadLite` | ok | A | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0096](../design/0096-nt31-executive-resources.md) |
| `ExReleaseResourceLite` | ok | A | ok | ok | ok | ok | ok | [0096](../design/0096-nt31-executive-resources.md) |
| `ExSetResourceOwnerPointer` | ok | ok | N | N | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExTryToAcquireFastMutex` | ok | ok | ok | ok | ok | P | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md), [0090](../design/0090-approximate-names-triage.md) |
| `ExInterlockedFlushSList` | ok | P | P | P | P | ok | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md), [0090](../design/0090-approximate-names-triage.md) |

With the 6.00 option on the 98 family, `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` is refused with its base name. On FE, `ExEnterCriticalRegionAndAcquireResourceExclusive` and `ExEnterCriticalRegionAndAcquireResourceShared` are also withheld from `ntoskrnl.exe` if NTKERN does not match the critical-region fingerprint. `ExReleaseResourceAndLeaveCriticalRegion` shares their gate. These names use the system's critical-region pair. [0109](../design/0109-wdm-120-98-family-exact-bindings.md) sections 4 and 6.4.

## IRQL, DPC and spin locks

Queued spin locks: 95 has a hosted uniprocessor XP-shaped protocol on by default, guest proof pending (P); NT 3.1 to 4.0 keep a legacy plain-lock fallback (A); 2000 does not provide them; on 98 FE, 98 SE and Me the supplement supplies all four in Windows XP's uniprocessor form (raise to `DISPATCH_LEVEL`, the lock word left untouched), read on each of the three (readings page [wdm-120-98-family](../testing/wdm-120-98-family.md)). `KeFlushQueuedDpcs` is bound by default on 95, where every DPC queued on the hosted queue before the call, of any importance, has run when it returns, and on NT 3.1 to 4.0 where the kernel has none, where a marker DPC is queued at the tail of each processor's queue and waited for; on a multiprocessor NT 3.1 or 3.5, which cannot direct a DPC to a processor, the host's own thread on each processor queues that processor's marker, once a check at the host's start has verified those threads; it is not provided where that check fails, where the processor count cannot be read, nor on 98 SE, Me and 2000 (record 0090). `KeSetImportanceDpc` orders the hosted queue on 95 as Windows XP does, its reading pending; on NT 3.1 and 3.5 it is a no-op, since those systems' DPC queue has no importance (native from NT 3.51); `KeSetTargetProcessorDpc` is partial on 95, provided on NT 3.1 and 3.5 with one processor only (below), and not provided on 98 SE and Me. On 98 SE and Me, with the 1.20 or the 6.0 option, `KeAcquireInterruptSpinLock` raises to the interrupt's synchronize level, masks every interrupt (`cli`) and returns the previous IRQL; `KeReleaseInterruptSpinLock` lowers to it again and only the outermost acquisition gives the interrupts back. `KeAcquireSpinLockRaiseToSynch` (outside the WDM table): the supplement's uniprocessor form raises to `DISPATCH_LEVEL` as Windows XP's uniprocessor HAL does. On 98 FE, which has no HAL export for it, the supplement publishes the form to every driver, so a Windows XP driver loaded the usual way is exact there (=). On 98 SE and Me the form reaches only an adopted image (a devnode directed to `WKW1209.SYS`) and a driver that imports `WKW120.SYS` directly; every other driver, a Windows XP driver loaded the usual way included, gets the system's form, the native export, which raises to 28. That path is class C: NTKERN's loader binds one address per name for every image and cannot tell a Windows XP image from a 98 one, and the supplement does not replace the system's HAL export ([0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 3.2). No file on the 98 SE or Me media imports the name (a census of loose files and readable cabinets; a third-party driver may). The supplement's form is read in a guest on each of the three, the system's form on 98 SE and Me, and the published form on 98 FE.

`KeSetTargetProcessorDpc` on NT 3.1 and 3.5 is supplied with one processor, which is every DPC's target. With several it is not provided, since those systems cannot choose one (record 0194); its cell says `O` for that reason, though it needs no option.

Records: 0042 section 4.4; step 1; step 6.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `KeAcquireInStackQueuedSpinLock` | P | A | A | A | A | O | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeAcquireInStackQueuedSpinLockAtDpcLevel` | P | A | A | A | A | O | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeReleaseInStackQueuedSpinLock` | P | A | A | A | A | O | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeReleaseInStackQueuedSpinLockFromDpcLevel` | P | A | A | A | A | O | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeAcquireInterruptSpinLock` | ok | ok | ok | ok | ok | O | ok | [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeReleaseInterruptSpinLock` | ok | ok | ok | ok | ok | O | ok | [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeFlushQueuedDpcs` | P | P | P | P | P | N | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md), [0090](../design/0090-approximate-names-triage.md) |
| `KeSetImportanceDpc` | P | A | A | ok | ok | ok | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md), [0090](../design/0090-approximate-names-triage.md) |
| `KeSetTargetProcessorDpc` | A | O | O | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |

## Threads, processors, events, stack bounds

`KeAreApcsDisabled`: the WDM 1.20 supplement `WKW120.SYS` answers by IRQL alone on 98 SE, Me and 2000; on NT 3.5 to 4.0 the host finds the thread's own count of critical regions when it starts, by watching a thread enter and leave them, on any service pack (record 0194); on NT 3.1, which exports no routine to enter a region, it reads that count on three identified kernels, and that count does not include a mutex the thread owns, which it does on the later systems. On any kernel where the count is not found it answers by IRQL alone at the 6.00 level and is not provided below it. The WDM 6.00 stub's `KeAreApcsDisabled` (record [0088](../design/0088-wdm-600-adopted-stub-implementation.md) section 4.2), whether a driver imports it or looks it up at run time, is the system's own routine on XP, Server 2003 and every x64 system. On Windows 2000, which has none, it reads the current thread's kernel APC disable count, so it sees critical regions and kernel mutexes and is exact, when the probe made once at load finds the system's `KeEnterCriticalRegion` inside the kernel image's code with the recorded body (read on 2000 RTM, SP3 and SP4); on a 2000 kernel the probe leaves out (a hooked or rewritten entry) it answers by IRQL alone, as above, together with the guarded regions the supplement itself entered. `KeQueryRuntimeThread`: 0 and 0 on 98 SE, Me and 2000; on 95 elapsed slices, not the thread's processor time; on NT 3.5, 3.51 and 4.0 the counters of eight identified kernel images (`src/host/hruntime.h`), and not provided on NT 3.1 or any unidentified kernel. `KeQueryPriorityThread` answers 8 on 98 SE and Me. `KeSetBasePriorityThread` on 95 sets a thread's base priority from the base of 8 that RDC WinWDM's threads share, keeps it from 1 to 15, moves the thread's priority with it and returns the previous increment, 16 or -16 where the previous one saturated, as Windows XP does; a priority raised when a wait is satisfied falls back after the thread's next run, not on Windows XP's clock (record 0090). `KePulseEvent` on NT 3.1 and 3.5 is RDC WinWDM's: it sets the event through the system's `KeSetEvent` with the system's dispatcher lock kept and clears it before the lock is given up, as Windows XP's pulse does; on 95 a pulse also satisfies a caller waiting outside an RDC WinWDM thread (record 0090). `KeReadStateEvent` on 98 SE and Me polls the event with a zero-time wait and sets it again after success; in the brief interval a waiter can miss an auto-reset signal. `ExIsProcessorFeaturePresent` binds by default on 95. Its shared feature logic uses CPUID and CR4, reads CR0.EM for the emulated x87 and for MMX, 3DNow, SSE and SSE2 availability, and reports the cached result of the FDIV erratum test. NT 3.1 to 3.51 and the 98-family supplement use the same feature logic. `IoGetStackLimits`, `IoGetInitialStack`: on 98 SE and Me the 4 KB page that holds the stack pointer, so a remaining-stack estimate is lower than the truth; on 95 exact in an RDC WinWDM thread, partial elsewhere pending the stack tests. `KeDelayExecutionThread` on 98 FE, 98 SE and Me: the supplement's wrapper of the native delay, which answers `STATUS_SUCCESS` for an elapsed delay as Windows XP does and passes an alert or user APC status through, reaches only an adopted image (a devnode directed to `WKW1209.SYS`) and a driver that imports `WKW120.SYS` directly. Every other driver, a Windows XP driver loaded the usual way included, gets the system's delay, which answers `STATUS_TIMEOUT` (0x102) for an elapsed delay (read on each of the three): class C on that path, since NTKERN's loader binds one address per name for every image and the system's own drivers that import the name may rely on that status, so it is not replaced system-wide ([0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 3.1). The wrapper and the system's delay are both read in a guest on each of the three. `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` (class B on 98 FE, 98 SE and Me): the system's pair nests by saving, raising and restoring the virtual IRQL, and the 98 family has no separate deferral of normal and special kernel APCs, so a critical region there also holds off special kernel APCs and changes the visible IRQL, which Windows XP's does not. 98 SE and Me export the pair; on 98 FE the supplement publishes the same private NTKERN routine only when its code matches the recorded fingerprint, with the raise and lower calls either as on disk or as the system's first-use rewrite to the addresses its HAL exports for `KfRaiseIrql` and `KfLowerIrql`, and otherwise refuses both names to a driver importing them from `ntoskrnl.exe`; a driver importing them from `WKW120.SYS` directly then gets calls that enter no region, logged ([0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 8). `KeWaitForMutexObject` on the 98 family is the alias of the native `KeWaitForSingleObject`, as on Windows XP, so its status results are the native wait's (read on each of the three: success for a first and a recursive acquire, `STATUS_TIMEOUT` for another thread while it is held, success after the release). `KeReadStateMutex` is not provided on 98 FE, 98 SE and Me in either mode: NTKERN backs a `KMUTEX` with a VWIN32 mutex and keeps no dispatcher signal state or owner in the object, and native code that holds the system's own wait and release addresses takes and releases the mutex without passing through any RDC WinWDM form, so no form can report Windows XP's state. `IoCreateNotificationEvent` on NT 3.1, 3.50 and 3.51 (the host's form; NT 4.0 has its own): Windows XP returns a kernel handle, valid in every process, but these systems have no kernel handle table, so the handle the caller gets is valid only in the process that called.

Records: 0040 sections 3.3 and 3.7; 0042 section 4.4; 0098; wdm-120-s4 and s6; step 6; [wdm-120-98-family](../testing/wdm-120-98-family.md) (the 98-family readings).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `KeAreApcsDisabled` | ok | A | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeQueryRuntimeThread` | A | N | A | A | A | O | O | [wdm-120-s2](../testing/wdm-120-s2.md), [wdm-120-s6](../testing/wdm-120-s6.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeQueryPriorityThread` | ok | ok | ok | ok | ok | O | ok | [0005](../design/0005-wdm-110-surface.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeSetBasePriorityThread` | P | ok | ok | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md), [0090](../design/0090-approximate-names-triage.md) |
| `KePulseEvent` | P | P | P | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md), [0090](../design/0090-approximate-names-triage.md) |
| `KeReadStateEvent` | ok | ok | ok | ok | ok | A | ok | [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md) |
| `KeReadStateMutex` | ok | ok | ok | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |
| `KeQueryActiveProcessors` | ok | P | P | P | P | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |
| `KeNumberProcessors` | ok | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `ExIsProcessorFeaturePresent` | P | P | P | P | ok | P | ok | [0040](../design/0040-wdm-120-remaining-names.md), [0090](../design/0090-approximate-names-triage.md) |
| `IoGetStackLimits` | A | ok | ok | ok | ok | O | ok | [wdm-120-s6](../testing/wdm-120-s6.md), [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoGetInitialStack` | A | ok | ok | ok | ok | O | ok | [wdm-120-s6](../testing/wdm-120-s6.md), [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoCreateNotificationEvent` | ok | A | A | A | ok | ok | ok | [0005](../design/0005-wdm-110-surface.md), [0098](../design/0098-nt-host-registry-and-native-bindings.md) |

## Bug check callbacks

On NT 3.1 the host's registration only records the routine and its deregistration only clears that record, with no call into a native callback list (`src/host/hkernel2.c`); NT 3.5 to 4.0 use the system's own names. On 98 SE and Me the routine is accepted and never called, and the deregistration returns TRUE (`src/kernel/wkw120opt.c`). The reason-callback pair is held on every host: the VMM has no dump producer to deliver the reason payload and a private list elsewhere would miss native stops.

Records: 0040 section 5; 0042 section 4.4; step 12.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `KeRegisterBugCheckCallback` | ok | A | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0040](../design/0040-wdm-120-remaining-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeDeregisterBugCheckCallback` | ok | A | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeRegisterBugCheckReasonCallback` | N | N | N | N | N | N | N | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `KeDeregisterBugCheckReasonCallback` | N | N | N | N | N | N | N | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |

## Registry and registry callbacks

`CmRegisterCallback`, `CmUnRegisterCallback`: on 95 every operation made through the backend's registry names, none of another VxD's or a Win32 program's; on NT the hosted images' own calls of the bound `Zw` key names and `Rtl` registry names only; on 98 SE, Me and 2000 the routine is taken and never called. `RtlWriteRegistryValue`, `RtlDeleteRegistryValue` on NT read the `RTL_REGISTRY_USER` root from the caller's SID with a `.Default` fallback. `RtlCheckRegistryKey`, `RtlCreateRegistryKey` are retained partial forms on 95 and use absolute machine keys through NTKERN handles on 98 SE and Me. `ZwFlushKey` answers success on 98 SE and Me; the registry is flushed when the system flushes it.

`ZwDeleteValueKey` on 98 FE, 98 SE and Me may leak the private registry
handle it opens if deletion fails with a status other than
`STATUS_OBJECT_NAME_NOT_FOUND`. The wrapper leaves the handle alone after
the delete call. NTKERN consumes it on success and
`STATUS_OBJECT_NAME_NOT_FOUND`. Handle ownership on other delete failures
remains unread. [Design record 0041](../design/0041-wdm-120-supplement-names.md#42-event-state-and-guest-reading-gates-question-502)

On 95 the registry value names (`ZwSetValueKey`, `ZwQueryValueKey`, `ZwEnumerateValueKey`, `ZwDeleteValueKey`) go through the ANSI-only VMM registry, which cannot hold arbitrary counted Unicode names or UTF-16 value bytes, so they are partial. Registry names (key path components and value names), and the string data of `REG_SZ`, `REG_EXPAND_SZ` and `REG_MULTI_SZ` values held in the native registry, that are representable in the active ANSI code page are converted with the IFSMgr character conversion services (`UniToBCS` and `BCSToUni`); the names through one canonical form ([0004](../design/0004-vmm-stage-2.md) section 3.16). A name that does not map is refused with `STATUS_UNMAPPABLE_CHARACTER`, so it cannot alias another entry. Unmappable string data on a native write takes the conversion service's own default character, because 95 stores ANSI; a malformed or lossy ANSI string on a native read is refused. String data beyond ASCII is converted only at `PASSIVE_LEVEL`, where the pageable services can run, and is refused above it and on 98 and Me. A value of a volatile (overlay) key keeps its bytes as they were given, UTF-16 string data included. A missing string terminator is still supplied on a read. The ANSI name buffer keeps its 255-byte limit. Query and enumeration lack the `Align64` value information classes and an atomic snapshot of a value. Windows XP SP3 behaviour for these paths is not yet read.

`ZwLoadDriver` and `ZwUnloadDriver` at the WDM 6.00 level on NT 3.1 to
4.0 (outside the inventory; [design record
0086](../design/0086-nt-wdm600-and-kmdf.md)): the host opens the key the
path names, as the system does, and loads or unloads a registered KMDF
library itself when that key is the library's service key, whatever
spelling or registry link led to it. A key that is not the library's
service key but carries its name (the library's key in an inactive
`ControlSetNNN`, in `Clone`, or a copy) is refused with
`STATUS_ACCESS_DENIED` and a log line, where native NT would load or
unload that key's service; so is a library whose service name has 64 or
more characters. A path whose open fails as the system's own open
would (not found, an invalid name, an empty component) can go to the
system, where it fails the same way. Any other failed open or read of
the key, its name or the registered libraries refuses the call. A
captured-path call routed to the system still goes there while the
caller owns outer loader admission or holds the host's PnP lock.
While a host lock owner is waiting or calling outside the host, a
contending load or unload tries admission with zero timeout. If admission
is busy, load returns `STATUS_DEVICE_BUSY` and unload returns
`STATUS_ACCESS_DENIED`. Boot-provider and kernel PnP control requests
can return `STATUS_INVALID_DEVICE_STATE` and zero bytes during those
intervals or on owner re-entry, as specified in
[design record 0098](../design/0098-nt-host-registry-and-native-bindings.md#host-lock-waits-and-callbacks).

Records: wdm-120-s5; 0042 section 4.4; step 9; step 2.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `CmRegisterCallback` | A | A | A | A | A | O | O | [wdm-120-s5](../testing/wdm-120-s5.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `CmUnRegisterCallback` | A | A | A | A | A | O | O | [wdm-120-s5](../testing/wdm-120-s5.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlWriteRegistryValue` | ok | A | A | A | A | ok | ok | [0005](../design/0005-wdm-110-surface.md), [wdm-120-s5](../testing/wdm-120-s5.md) |
| `RtlDeleteRegistryValue` | ok | A | A | A | A | ok | ok | [0005](../design/0005-wdm-110-surface.md), [wdm-120-s5](../testing/wdm-120-s5.md) |
| `RtlCheckRegistryKey` | A | ok | ok | ok | ok | O | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlCreateRegistryKey` | A | ok | ok | ok | ok | O | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ZwSetValueKey` | A | ok | ok | ok | ok | ok | ok | [0004](../design/0004-vmm-stage-2.md) section 3.8, [0073](../design/0073-win95-usbd-names.md) |
| `ZwQueryValueKey` | A | ok | ok | ok | ok | ok | ok | [0004](../design/0004-vmm-stage-2.md) section 3.8, [0073](../design/0073-win95-usbd-names.md) |
| `ZwEnumerateValueKey` | A | ok | ok | ok | ok | ok | ok | [0004](../design/0004-vmm-stage-2.md) section 3.8, [0073](../design/0073-win95-usbd-names.md) |
| `ZwDeleteValueKey` | A | ok | ok | ok | ok | A | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md), [0041](../design/0041-wdm-120-supplement-names.md), [0004](../design/0004-vmm-stage-2.md) section 3.8 |
| `ZwFlushKey` | ok | ok | ok | ok | ok | O | ok | [wdm-120-s5](../testing/wdm-120-s5.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Files and symbolic links

`ZwSetInformationFile`: on 95 end of file and allocation are refused on a file of the system's, and attributes and times are set on local hard disks only; on NT 3.1 the host supplies it, without the I/O manager's file-object lock, and refuses rename and link; NT 3.5 to 4.0 use the system's; on 98 SE and Me it answers `STATUS_NOT_SUPPORTED`. `ZwOpenFile` on 95 (option-only) refuses unsupported flags and security descriptors. `ZwOpenSymbolicLinkObject` answers `STATUS_OBJECT_NAME_NOT_FOUND` and `ZwQuerySymbolicLinkObject` `STATUS_INVALID_HANDLE` on 98 SE and Me. On Windows 95, `FILE_SUPERSEDE` needs write access, and whether a replaced file takes the attributes asked for depends on the Windows 95 release; `FILE_DIRECTORY_FILE` and `FILE_OPEN_BY_FILE_ID` are refused with `STATUS_NOT_SUPPORTED`; a directory opened with `FILE_NON_DIRECTORY_FILE` gets Windows 95's own error.

Records: wdm-120-s5; step 11; 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ZwSetInformationFile` | A | A | ok | ok | ok | O | ok | [wdm-120-s5](../testing/wdm-120-s5.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ZwOpenFile` | O | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `ZwOpenSymbolicLinkObject` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ZwQuerySymbolicLinkObject` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Disks and partitions

Held on every column marked N: the records keep a name out of the tables until a verified provider exists (bounded I/O and native handle provenance, step 11 and the step 13 checkpoint).

Records: step 11; step 13.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoCreateDisk` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoGetBootDiskInformation` | N | N | N | N | N | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoReadDiskSignature` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoReadPartitionTable` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoReadPartitionTableEx` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoSetPartitionInformation` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoSetPartitionInformationEx` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoSetSystemPartition` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoVerifyPartitionTable` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoVolumeDeviceToDosName` | N | N | N | N | N | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `IoWritePartitionTableEx` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `RtlVolumeDeviceToDosName` | N | N | N | N | N | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `HalExamineMBR` | N | N | N | N | N | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |

## Hard errors and device verify

Windows 95 keeps the hard-error mode and the device to verify per thread: each WINWDM thread and each VMM thread that calls in has its own, a caller with neither the one system record (record 0090). `IoSetHardErrorOrVerifyDevice` sets the device on the thread the IRP names and holds a reference to it until it is replaced or cleared or the thread ends; an IRP that names no thread changes nothing, and the IRP itself is left as it is. `IoGetDeviceToVerify` reads it. `IoSetThreadHardErrorMode` returns the previous mode, and `IoRaiseInformationalHardError` reports nothing for a thread whose hard errors are off; otherwise it writes the error to the debug output and reports FALSE for delivery. The other cells marked N have no provider (step 10).

Records: step 10; 0090.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoRaiseHardError` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `IoRaiseInformationalHardError` | A | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `IoSetHardErrorOrVerifyDevice` | P | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md), [0090](../design/0090-approximate-names-triage.md) |
| `IoSetThreadHardErrorMode` | P | N | N | N | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md), [0090](../design/0090-approximate-names-triage.md) |
| `IoGetDeviceToVerify` | P | N | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md), [0090](../design/0090-approximate-names-triage.md) |

## WMI and event tracing

On 98 FE, 98 SE and Me the eleven `IoWMI` consumer names are not provided in either mode: NTKERN and WMIDRV give a kernel consumer no route to the system's registered data blocks, their access checks and event subscriptions, and no block object the system's `ObDereferenceObject` can close, so a private answer would be false wherever a provider is registered; `IoWMIRegistrationControl`, `IoWMIAllocateInstanceIds`, `IoWMISuggestInstanceName` and `IoWMIWriteEvent` stay the system's own there (their comparison with Windows XP SP3 is not yet read). For adopted 2000 drivers the eleven names answer as if no data block were registered; the three trace names are exact on 98 SE and Me (no trace logger exists), and on 2000 `WmiTraceMessage` and `WmiTraceMessageVa` answer success with nothing logged and `WmiQueryTraceInformation` answers `STATUS_NOT_FOUND`. On 95 and NT 3.1 to 4.0 the same names are failing or naming stubs that the state list classes exact.

The four Windows 2000 cells marked `O` are approximate and available only under the WDM 1.20 option for adopted drivers. XP and Server 2003 use the native kernel for these names.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoWMIDeviceObjectToInstanceName` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIExecuteMethod` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0165 section 6](../design/0165-intel-ac-8260-on-98-se.md#61-imports-and-wmi) |
| `IoWMIHandleToInstanceName` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIOpenBlock` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0165 section 6](../design/0165-intel-ac-8260-on-98-se.md#61-imports-and-wmi) |
| `IoWMIQueryAllData` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0165 section 6](../design/0165-intel-ac-8260-on-98-se.md#61-imports-and-wmi) |
| `IoWMIQueryAllDataMultiple` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQuerySingleInstance` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQuerySingleInstanceMultiple` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMISetNotificationCallback` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0165 section 6](../design/0165-intel-ac-8260-on-98-se.md#61-imports-and-wmi) |
| `IoWMISetSingleInstance` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMISetSingleItem` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `WmiQueryTraceInformation` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `WmiTraceMessage` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `WmiTraceMessageVa` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Driver Verifier, error log, StartIo attributes

On adopted 2000 drivers `MmIsVerifierEnabled` asks the running kernel for a native global verifier query: where the kernel gives no source it answers `STATUS_NOT_SUPPORTED` and clears the `ULONG` flags, and the active and disabled modes need a guest reading on RTM, SP1, SP3 and SP4. `MmAddVerifierThunks` still answers `STATUS_NOT_SUPPORTED`, since the native verifier exposes no atomic import-thunk table update. On 98 SE and Me `IoFreeErrorLogEntry` allocates, submits and discards the packets of the supplement's own private family, for an opt-in `WKW1209` image whose imports establish single-family ownership; a packet of the system's own allocator misses the private live list, is never dereferenced and produces at most one diagnostic, and NTKERN exports no routine to discard an unwritten native packet, so such a packet stays outstanding (class C). The routed imports and the native log submission need a guest reading on 98 FE, SE and Me. On adopted 2000 drivers the group uses the same local packet allocator and quota; 95 and hosted NT use their existing groups. `IoSetStartIoAttributes` on 98 SE and Me works on the private owned queues of the opt-in `WKW1209` binder and is accepted and ignored (the existing no-op) on a native queue, whose enqueue, dequeue and cancellation path the supplement does not own (class C); deferred recursion, keyed advance, cancellation and delete and recreate need a guest reading on 98 FE, SE and Me.

Records: 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `MmAddVerifierThunks` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmIsVerifierEnabled` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoFreeErrorLogEntry` | ok | ok | ok | ok | ok | O | ok | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoSetStartIoAttributes` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Power

`PoRequestShutdownEvent` (98 SE, Me and 2000): a resident supplement with a qualified early shutdown registration signals the event before waiting for the registered threads. If the registration is unavailable, or too late, the request answers `STATUS_NOT_SUPPORTED`; a registration failure leaves the supplement loaded. On 2000 an ordinary adopted install loads `WKW120` only as an export dependency, so the service entry that registers early shutdown is not invoked until the resident service is started explicitly before adoption; that start and the same-image binding need a guest reading before installer work. The early notification covers only the resident supplement's registered participants, with a shared three-second rundown bound, since the last-chance notification comes after the file systems flush and Windows XP's barrier before the other drivers is not reachable through these notification routines (class C). The 98-family export path has no qualified rundown, because no native cutoff runs before NTKERN stops its scheduler and still lets a thread be waited on (class C). The shutdown readings passed on 2000 RTM, SP3 and SP4; SP1 and the 98 family are unread. `PoSetSystemState` on 98 SE and Me coalesces transient requests and delivers them from a worker to a qualified native activity provider, with the stock policy inputs unresolved: separate system, display and user idle resets, with APM and with ACPI, need a guest reading. On 95 and NT 3.1 to 4.0 the hosted routine does not send the activity to a system power policy (A), and a private policy cannot reset the native owner's timers (class C); 2000 keeps the system's own routine.

Records: 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `PoRequestShutdownEvent` | ok | ok | ok | ok | ok | O | O | [wdm-120-s6](../testing/wdm-120-s6.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `PoSetSystemState` | A | A | A | A | A | O | ok | [0005](../design/0005-wdm-110-surface.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Resources, detection and reinitialization

95 binds `IoReportResourceUsage` and `IoReportResourceForDetection` exactly (record 0064). On NT `IoReportResourceUsage` goes through host wrappers (hosted pending, to be compared with Windows XP SP3 in a guest). With the approximate option NT 3.1 to 4.0 also provide `IoReportResourceForDetection` through separate native ResourceMap claims: it retries on a detection-owner name collision, uses `DriverList` when `DeviceList` is NULL even with a nonzero `DeviceListSize`, and releases on a zero count. With the option NT 3.1 also provides `IoAssignResources` for ISA bus 0 (each alternative's search bounded on its own, NULL requirements releasing a claim, the registry policy partial) and `HalAssignSlotResources` by a native claim of a started hosted PCI function's current raw list; on 95 `HalAssignSlotResources` reuses the CONFIGMG list allocated to an owned PCI function. Neither slot-resource path computes or programs a new BAR location, and both rely on an existing decode. On 95 `IoAssignResources` and on 98 SE and Me `IoReportResourceForDetection` stay held, since a CONFIGMG claim transaction is still owed (setup of a logical configuration does not show synchronous arbitration or decode programming). `IoQueryDeviceDescription` with the option answers bus queries on 95 and on 98 SE and Me from the CONFIGMG snapshot, and includes PCI bus zero from a mechanism 1 vendor-ID response before the PCI devnodes appear; it needs a `BusType`, answers object name not found for an absent bus, and has no firmware hardware-description tree, so controller and peripheral descriptions are not provided (class C: Windows XP reads that tree from the firmware detection). The supplement implements the same path on 98 FE. The bus-zero and absent-bus answers were read in a guest on 95 RTM and OSR2, 98 FE, 98 SE and Me; the early-boot case, before the system enumerates PCI, is host-tested only. `IoReportDetectedDevice` is not provided on any column but 2000. 95 and NT supply both reinitialization names after a successful hosted `DriverEntry`, and WDMHOST early-boot loads use the hosted entry boundary as well; a boot registration delays only the same image's normal callback, the other images' normal callbacks run before `AddDevice` or the hosted start pass, and a failed `AddDevice` still drains the assembled images' deferred callbacks. `IoRegisterBootDriverReinitialization` stays approximate there: its callback runs after the hosted start pass, but CONFIGMG gives no completion signal spanning all hosted stacks on 95 and the native I/O manager exports no boot-device completion phase on NT, so a native XP-style system-wide boot phase is class C. On 98 SE and Me both reinitialization names are held (class C) because the supplement has no supported NTKERN success notification tied to the driver's lifetime. The other N cells have no provider.

On NT 3.1 to 4.0 below WDM 6.00, the four descriptor helpers in the
table retain their legacy forms. The encoders use the caller's type
to choose the descriptor layout. For large memory, the CM encoder
rejects a misaligned length with STATUS_INVALID_PARAMETER and the I/O
encoder truncates length and alignment to the stored units. Both
decoders read unscaled fields for a large-memory descriptor with no
size flag. The host prefers an available native export at every level.
The [WDM 6.00 table](#wdm-600-the-windows-7-level) gives the opt-in forms.

Records: step 4; step 9; 0064.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `HalAssignSlotResources` | O | O | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoAssignResources` | N | O | ok | ok | ok | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoQueryDeviceDescription` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoReportDetectedDevice` | N | N | N | N | N | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoReportResourceForDetection` | ok | O | O | O | O | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoReportResourceUsage` | ok | P | P | P | P | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoGetConfigurationInformation` | P | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoRegisterBootDriverReinitialization` | A | A | A | A | A | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [hosted reinitialization](../testing/wdm-120-hosted-reinitialization.md) |
| `IoRegisterDriverReinitialization` | ok | ok | ok | ok | ok | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [hosted reinitialization](../testing/wdm-120-hosted-reinitialization.md) |
| `RtlCmEncodeMemIoResource` | N | A | A | A | A | N | N | [NT readings](../testing/wdm-600-nt-readings.md) |
| `RtlCmDecodeMemIoResource` | N | A | A | A | A | N | N | [NT readings](../testing/wdm-600-nt-readings.md) |
| `RtlIoEncodeMemIoResource` | N | A | A | A | A | N | N | [NT readings](../testing/wdm-600-nt-readings.md) |
| `RtlIoDecodeMemIoResource` | N | A | A | A | A | N | N | [NT readings](../testing/wdm-600-nt-readings.md) |

## HAL bus data and interrupt vectors

95 binds `HalGetBusData` and `HalSetBusDataByOffset` through its PCI mechanism 1 provider (the host model passes; native XP comparison and a retail start are pending) and keeps legacy forms of the others; NT keeps the host wrappers for `HalGetBusDataByOffset` and `HalSetBusData` pending qualification. `HalDispatchTable` is a data export kept as a retained partial on NT 3.51, 4.0 and 2000; its content beyond that is not determined here.

On 95 the PCI paths are bounded to conventional configuration space, and writes to a type 1 bridge through `HalSetBusData` are confined to cache-line size and the primary and secondary latency timers: command, bus numbers, forwarding windows and other unqualified bridge fields are refused. The CMOS bus (banks 0 and 1) follows Windows XP SP3's PC/AT handler, which selects the byte by `SlotNumber` at offset zero and refuses a nonzero `Offset` without a transfer; on 95 the `ByOffset` read and write and the prefix-read fallback enforce that refusal. NT 3.1 to 4.0 use the native offset handler first and fall back, at passive level, to a prefix read that asks for at least the 12-byte EISA slot header and returns at most the bytes requested; the readings found no native CMOS transfer on the tested HALs, and a positive path there needs the HAL's private RTC serialization. The legacy PCI mechanism 1 paths bound reads to conventional configuration space, while the native HAL may return bytes at offset 256, which aliases the header on XP SP3's PC/AT mechanism 1. `HalGetInterruptVector` on 95 gives Windows XP's PC/AT vector 30h plus the hosted PIC IRQ (the route follows `BusInterruptLevel`, not `BusInterruptVector`), with a VPICD round trip and the START_DEVICE resources, over CONFIGMG PCI IRQs and the ISA cascade; `HalTranslateBusAddress` on 95 follows enabled type 1 windows along the bridge path and the root ISA bounds (class C: another interrupt controller's vectors cannot be duplicated). The 95 and NT bus-data comparisons with Windows XP still need a guest reading.

With the approximate WDM 1.20 option on, `HalGetBusDataByOffset` on 98 SE and Me reads PCI configuration through configuration mechanism 1 when CF8 passes readback: offset zero uses the same provider as a nonzero offset, direct reads work before PCI enumeration and reach byte 255 without touching the device-specific registers before the offset, CMOS is forwarded by `SlotNumber` to the resident full-read handler and EISA data is sliced from its slot header. Without mechanism 1 the native prefix provider remains, which can omit unenumerated functions and slice only the 64-byte common header at a nonzero offset (class C: the supplement has no mechanism 2 or other early offset-capable PCI provider, and NTKERN still owns `HalGetBusData`). The supplement implements the same path on 98 FE. The probe passed in a guest on 98 FE, 98 SE and Me (the fixture function's vendor and a nonzero offset, an empty slot, the last configuration byte, CMOS, a nonzero CMOS offset refused, an absent EISA slot); the Me case of a call before ACPI enumerates PCI is host-tested only. `HalMakeBeep` is exact on 95 and on 98 SE and Me; it uses the supplement's x86 port and interrupt primitives and the VMM's platform hooks, without a new import (see [Legacy controller and speaker checks](../testing/wdm-120-legacy-controller-beep.md)).

Records: step 2; step 4; step 10; step 12.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `HalGetBusData` | P | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `HalGetBusDataByOffset` | A | P | P | P | P | O | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalSetBusData` | A | P | P | P | P | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalSetBusDataByOffset` | P | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `HalGetInterruptVector` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalTranslateBusAddress` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalMakeBeep` | ok | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md), [Legacy controller and speaker checks](../testing/wdm-120-legacy-controller-beep.md) |
| `HalDispatchTable` | N | N | N | A | A | N | A | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |

## DMA adapters and controller objects

95 keeps seven legacy DMA names by default. The hosted adapter uses VDMAD for assigned or available ISA slave channels, follows Windows XP's PC/AT channel width rules and ignores the speed on non-EISA hardware, clips transfers to the adapter and controller limits, and tracks bounce buffers and common-buffer ownership; separate bounced chunks flush independently. A stop releases the slave channel and a restart reclaims it only with a valid assignment, and a bus-master adapter survives stop and start. The hosted `IoGetDmaAdapter` operations retire both master and slave adapters with their PDO and keep the release operations available for prior allocations. On 95 retail and OSR2 the VDMAD transfer and cache paths need a guest reading. A channel held by another owner is class C without a sanctioned DMA handoff: VDMAD can refuse a competing claim, and programming the 8237 beside that owner can corrupt its transfer; an accepted adapter callback pending at removal needs the driver to drain or cancel it. With the existing opt-in, a boot-resident reserve can expose `HalAllocateCrashDumpRegisters` for owned adapters during a hosted bug check: every WINWDM boot on VMM 4.00 tries to reserve 128 KB of contiguous memory below 16 MB, including boots that never use a hosted DMA adapter, and the crash-time mapping cannot create a missing MDL system alias or take in pages an active bus master is still writing (class C, for want of a device-specific quiescence primitive). On NT 3.1, 98 SE and Me the native HAL owns the register pool and no export takes over its bitmap and DMA programming at crash level (class C), so the name stays held there. The controller-object names are exact on 95 and on 98 SE and Me: they use one device queue per controller, which on 98 SE and Me belongs to the supplement and has no native object-manager type.

Records: step 12.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `HalGetAdapter` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `HalAllocateCommonBuffer` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `HalFreeCommonBuffer` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `HalAllocateCrashDumpRegisters` | O | N | ok | ok | ok | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md), [Legacy controller and speaker checks](../testing/wdm-120-legacy-controller-beep.md) |
| `IoMapTransfer` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoFlushAdapterBuffers` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoFreeAdapterChannel` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoFreeMapRegisters` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoAllocateController` | ok | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md), [Legacy controller and speaker checks](../testing/wdm-120-legacy-controller-beep.md) |
| `IoCreateController` | ok | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md), [Legacy controller and speaker checks](../testing/wdm-120-legacy-controller-beep.md) |
| `IoDeleteController` | ok | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md), [Legacy controller and speaker checks](../testing/wdm-120-legacy-controller-beep.md) |
| `IoFreeController` | ok | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md), [Legacy controller and speaker checks](../testing/wdm-120-legacy-controller-beep.md) |

## Memory: allocation, MDLs, mappings, sections

Reserved mappings (`MmAllocateMappingAddress`, `MmFreeMappingAddress`, `MmMapLockedPagesWithReservedMapping`, `MmUnmapReservedMapping`): on 95 they give a stable write-back address, with the conversion storage allocated ahead and map, unmap and free serialized per reservation, and an invalid tag is refused without Windows XP's bug check. On NT 3.1 to 4.0 they are exact, through the host's reservation of system page-table space (records 0103 and 0104). They are option-only on 2000: no address range is reserved, the map is made when the driver maps, at another address, can fail for want of address space, and only cached mappings are made. On 98 FE, 98 SE and Me the option reserves real system address space through the documented VMM page services. For a locked write-back MDL whose source and committed target entries each prove the same frame and cache type, with a supervisor-writable target, it returns the reserved base plus the byte offset and restores the native MDL fields on a successful unmap; the supplement's own allocation MDLs, which have no source address, map too once each frame is checked against the allocator's original write-back address. There the four are served up to `APC_LEVEL`; a map at `DISPATCH_LEVEL`, which Windows XP allows, is refused and logged, an unmap there of a live reservation stops the system (the unmap returns nothing and the caller may free the frames at once), and an `MmProtectMdlSystemAddress` request on a reserved alias that needs a VMM permission change is refused above `APC_LEVEL` (class C: every VMM page service of the chain except `_CopyPageTable` and `_LinPageUnLock` takes a mutex that can block, record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 6), and on a build other than the released 98 FE, 98 SE and Me, or without every VMM page service present in the running VMM's service table, the names are not published (an `ntoskrnl.exe` import is refused at load, and a call by a driver importing them from `WKW120.SYS` directly is refused). A teardown that finds an alias page present or unreadable after the unlock and decommit retries stops the system rather than return. Other cache types, foreign aliases whose policy or frames cannot be proved, and an already-established native mapping stay approximate (the supplement cannot retire a native mapping, so advancing a borrowed mapping is refused while the reservation owns its alias); an invalid reservation gets the supplement's log and refusal where Windows XP bug checks. During a reservation the supplement keeps the byte-offset address in `MappedSystemVa`, where Windows XP stores the page-aligned base; the address returned to the caller and the restoration of the native fields are the same.

`MmAdvanceMdl` follows Windows XP's field rule: an advance moves `MappedSystemVa` only with `MDL_MAPPED_TO_SYSTEM_VA`, so a nonpaged-pool or parent-mapped MDL without that flag keeps the field while the described span moves, and the exact end is refused. On 95 it releases the ordinary locks of the pages passed at once and keeps the original mapping reservation for the final unmap (a general mapping keeps its original range and refuses to unmap a foreign address), with the bookkeeping allocated when the MDL is mapped. On NT it keeps the pages passed locked until the final unlock, refuses a foreign advance that would drop ordinary locks or move an unowned system mapping, keeps the native frame span for an advance within a page, and advances a partial or nonpaged MDL when no native mapping of its own needs changing. On 98 SE, Me and 2000 an MDL with its own system mapping is refused with `STATUS_NOT_SUPPORTED` and the pages passed stay locked, but an unmapped MDL that the supplement allocated advances by its original ownership record, and on 98 FE, SE and Me the opted-in write-back reserved mapper accepts a within-page advance or a page move of a partial MDL whose caller keeps the underlying locks. Immediate release of the locks passed on a native-owned or IRP-owned MDL is class C: no owner gives a partial unlock that keeps the frame charge and the completion state.

`MmProtectMdlSystemAddress` checks the mapped state first, as Windows XP does (`STATUS_NOT_MAPPED_VIEW` for an unmapped MDL). On 95 and, with the option, on 98 FE, SE and Me, `PAGE_READWRITE` and `PAGE_EXECUTE_READWRITE` succeed on a mapped MDL with CR0.WP clear, native mappings included, and the owned general and reserved system aliases take changes of the supervisor write bit over their current committed span (after an advance too) through the VMM permission service, called outside the interrupt mask; without a page-service provider the supplement refuses read-only. `PAGE_READONLY` and `PAGE_EXECUTE_READ` answer `STATUS_NOT_SUPPORTED` (C00000BBh) while CR0.WP is clear, which is class C: a read-only entry does not stop a ring-0 write with WP clear, the 95 and 98 hosts read keep it clear, and setting it would change the fault behavior of the VMM and of foreign ring-0 VxDs built for WP clear. The VMM permission service exposes only the user and writable bits, so no-access and execute-only supervisor mappings stay approximate. On 2000 (option-only) the five masks `PAGE_READONLY`, `PAGE_EXECUTE`, `PAGE_EXECUTE_READ`, `PAGE_READWRITE` and `PAGE_EXECUTE_READWRITE` work on a checked valid span of 4 KB system page-table entries: an interlocked low-dword write (the PAE high frame bits and NX stay), PWT, PCD and PAT preserved, and `KeFlushEntireTb` after the writes. A large-page, shortcut, self-map or other non-alias span gets `STATUS_NOT_MAPPED_VIEW` (an MDL built over nonpaged pool maps at a fresh alias and is accepted once mapped, its source address is not), and a non-present 4 KB entry under a valid directory entry stops with bug check 1Ah (1235h). `PAGE_NOACCESS` answers `STATUS_NOT_SUPPORTED` there, since Windows XP's protected-PTE list and the fault and unmap handling of its special invalid entry are missing; Windows XP's protected-record allocation failure and fault diagnostics are not reproduced either. The read-only and read-write masks were read in a guest on 2000 RTM, SP3 and SP4 (status zero, the alias entry read-only with the source still writable, writes through the read-write alias).

`MmMapLockedPagesSpecifyCache` on 95 keeps its write-back RAM mapping for UC and WC requests: the kernel mapper keeps the cache policy of its write-back MDL sources, ignores `RequestedAddress` in kernel mode, honors `BugCheckOnFailure` on a failed kernel map, refuses user mappings (a kernel address is never returned for one, and the hosted structured exception domain can raise on the refusal) and does not implement page priority. UC and WC on an I/O-space MDL are class C on 95: `_PageCommitPhys` exposes no selection of the MTRR or PTE cache type and `_MapPhysToLinear` gives no reversible cache-qualified alias, so the provider refuses them on explicitly I/O-tagged MDLs, and it has no resident, IRQL-safe table of physical RAM ownership for untagged or mixed spans. On 98 SE and Me it is `MmMapLockedPages` with `MDL_MAPPING_CAN_FAIL`; on 98 FE, SE and Me the supplement also maps a locked write-back RAM MDL under the existing policy for UC and WC requests when its source entries witness the same frames, and leaves normal mapping and unmapping to NTKERN. UC and WC for I/O space, for mixed MDLs and for RAM whose cache attributes cannot be verified are class C there: no qualified physical-commit cache flag and paired NTKERN unmap exist for a supplement-owned alias (`PC_CACHEDIS` is documented for fresh pages through `_PageCommit`, a different contract from committing a supplied device frame through `_PageCommitPhys`), and the supplement lacks Windows XP's protected large-page inventory, frame cache database and priority and PTE allocation policy. On 2000 an adopted driver's `MmMapLockedPagesSpecifyCache` maps a fresh kernel alias, and `MmMapLockedPages` goes to the same provider with cached, NULL `RequestedAddress`, `TRUE` and priority 20h. Every frame covered by a system large page counts as protected (the KSEG identity range included, which models the alias conflict even where Windows XP would protect fewer allocations), and a non-write-back request over such a frame answers NULL when `BugCheckOnFailure` is FALSE. The cache witness is a same-frame source page-table or directory entry; the requested type is used when there is none and for I/O space outside RAM, and mixed effective types are refused. The native cache values 3, 0 and conditional 2 install write-back, uncached and write-combined (WC needs a PAT WC encoding), every returned entry's frame and cache type is checked, and a native shortcut or mismatching result is unmapped through its owner before NULL is returned; a non-write-back request uses the native all-processor TB flush and `WBINVD` when one processor is reported. Class C on 2000: the kernel has no frame cache attribute for a page without a same-frame witness, one cache template per span and no native contract for joining individually mapped spans; exact WC is unavailable when value 2 falls back to UC- or PAT does not select WC; no exported all-processor cache writeback complements the TB broadcast on a multiprocessor; the native priority thresholds and terminal diagnostics stay 2000's; and `UserMode` goes to the native mapper with its arguments intact, so 2000's older behavior (an I/O-space MDL raising `STATUS_INVALID_ADDRESS`, an older cache switch) is retained. A guest reading on 2000 RTM, SP3 and SP4 found the write-back request returning a new 4 KB alias and the uncached request over a large-page source refused.

`ExAllocatePoolWithTagPriority` on 95 tracks tags, keeps the low and normal priority watermarks from the VMM's lockable-page count, releases through the matching pool-free entry points, serves an eligible PASSIVE_LEVEL nonpaged special-pool request from a fixed page beside an uncommitted guard page, and raises on failure only inside the hosted software exception domain; the VMM heap is resident and has no verifier special-pool or paged-pool policy. On NT 3.1 to 4.0 it passes the base pool type and tag to a native tagged allocator where one is exported, strips the XP-only cold hint, raises through native `ExRaiseStatus` where that is exported, and otherwise falls back to the untagged native allocator, with no priority or special-pool accounting (class C: no native XP priority or special-pool allocator, and a paged or cold-hint request needs a native pageable or cold allocation policy). All of it needs a guest reading. The SpecifyCache pair returns cached pages only on 95; on NT it goes through the record 0066 host provider, which can return uncached pages only where its checks pass (uniprocessor, non-PAE) and lacks WC/USWC, multiprocessor shootdown and a PAE page-table walk; neither is provided on 98 SE and Me. The supplement's write-back provider for the pair on 98 FE, SE and Me (`_PageAllocate` creates the only mapping) is held in both modes, since the native `MmFreeContiguousMemory` could bypass its record of an owned allocation; a UC or WC allocator would need an all-alias retag and cache and TLB synchronization (class C: a second UC alias over a write-back allocation is unsafe, and the 95 VMM lacks the 98 DDK's committed-page cache-disable flag).

`MmIsNonPagedSystemAddressValid` on 95 (option-only) is true only inside a live contiguous or hosted priority-pool allocation of RDC WinWDM's, with the page-table query made after interrupts are restored; a present foreign entry is not enough, since a snapshot of it cannot tell a pinned nonpageable page from a resident pageable one (class C). On 98 FE, SE and Me (option-only) it recognizes only the supplement's own fixed blocks. Windows 95 cannot publish `MmAllocateNonCachedMemory` and `MmFreeNonCachedMemory`: it lacks a qualified cache-disable commit for fixed pages and a way to change the cache attributes of every alias safely (class C on RTM and OSR2; the imports are refused in a guest). On 98 SE and Me NTKERN does not export the pair, and the opt-in supplement refused the nonzero request in the readings on 98 FE, SE and Me (it returns NULL); the pair is class C there, for want of a qualified alias-safe uncached allocation of writable, fixed system pages, and the supplement publishes a pointer only after checking the page-table entries.

`MmIsAddressValid` on 98 SE and Me (P) takes the directory view's entry through `_CopyPageTable` and checks its frame against CR3 before reading the view; it answers FALSE if the service fails, the entry is absent or points elsewhere, or the directory lacks the recursive slot. Publication requires a qualified recursive directory view: without the private page-query export or a matching view the supplement leaves the name unbound in both modes, since `_CopyPageTable` exposes leaf entries only and cannot reconstruct Windows XP's large-page and page-table-alias answers when the directory view is unavailable. The walk on a qualified layout is host-tested; both guests still need a reading.

Sections, views, secure-memory and video-mapping names are not provided where marked N. Video mapping on 95 supports cached ranges through a reversible VMM mapping: the aliases use the `MmMapIoSpace` ledger in both directions, the unmap passes the original page, count and flags to the unlock before decommit and free, and a pair is rejected after locking. UC and WC are class C there, because `_PageCommitPhys` has no cache selector and the older `_MapPhysToLinear` mapping has no inverse. NT 3.1 to 3.51 support cached and uncached video ranges through the native I/O mapper and have no WC selector (class C: the native cache argument is a Boolean); 98 SE and Me delegate to the native I/O-space pair after translating the cache selector. The 32-bit legacy paths refuse ranges above 4 GiB. `MmMapIoSpace` and `MmUnmapIoSpace` on 95 RTM and OSR2 use a checked reversible write-back mapping with the original address and byte count recorded for the free, need a guest reading, keep noncached requests on the permanent VMM device mapper with its cache state, cannot overlap a legacy physical range this provider tracks, and refuse WC; NT 3.1, 3.5 and 3.51 translate Windows XP's selectors to the native Boolean mapper for UC and WB and refuse WC. On 95 `ZwCreateSection` makes anonymous committed read-write sections in the hosted namespace, and each view of `MmMapViewInSystemSpace` or `MmMapViewInSessionSpace` maps the same resident backing frames at a separate system address and holds a section reference past the handle's close; the system and single-session pairs retire their own views, the backing is fixed, not pageable, and named, file-backed and native sections are outside the provider (class C for a foreign section without a pager and ownership handoff). On NT 3.51 and 4.0 `MmMapViewInSessionSpace` and `MmUnmapViewInSessionSpace` need both native system-view exports (NT 4.0 also a readable product record without the Terminal Server suite) and are limited to single-session profiles. `MmLockPagableSectionByHandle` on 95 returns the hosted loader's section handle from the initial data lock, relocks and unlocks with the same count, keeps the image pages through the loader's retirement while a lock is live, relocks a valid handle at count zero while the image is live, queues the page release at PASSIVE_LEVEL if the final unlock comes after the image retired, and refuses a foreign handle (class C: a foreign opaque handle has no decoder or paired release authority); hosted images load resident, so Windows XP's pageable residency is not available, and NT 3.5 consumes its own resident image handles and passes others to the native unlock. The guest comparison of these section and mapping providers is owed.

Records: 0040 section 3.6; wdm-120-s3 and s7; step 2; step 5; wdm-120-trivial-names; 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExAllocatePoolWithTagPriority` | A | A | A | A | A | ok | ok | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md) |
| `MmAllocateContiguousMemorySpecifyCache` | A | A | A | A | A | N | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `MmFreeContiguousMemorySpecifyCache` | A | A | A | A | A | N | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `MmAllocateNonCachedMemory` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmFreeNonCachedMemory` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmIsAddressValid` | ok | ok | ok | ok | ok | P | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md), [wdm-120-xp-memory](../testing/wdm-120-xp-memory.md) |
| `MmIsNonPagedSystemAddressValid` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmLockPagableSectionByHandle` | P | P | P | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md), [wdm-120-xp-memory](../testing/wdm-120-xp-memory.md) |
| `MmAdvanceMdl` | A | A | A | A | A | O | O | [wdm-120-xp-step3-gate](../testing/wdm-120-xp-step3-gate.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmProtectMdlSystemAddress` | A | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmMapLockedPages` | ok | ok | ok | ok | ok | ok | A | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md), [0041](../design/0041-wdm-120-supplement-names.md) |
| `MmMapLockedPagesSpecifyCache` | A | ok | ok | ok | ok | A | A | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `MmAllocateMappingAddress` | A | ok | ok | ok | ok | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmFreeMappingAddress` | A | ok | ok | ok | ok | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmMapLockedPagesWithReservedMapping` | A | ok | ok | ok | ok | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmUnmapReservedMapping` | A | ok | ok | ok | ok | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmMapUserAddressesToPage` | N | N | N | N | N | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmMapVideoDisplay` | A | A | A | A | ok | ok | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md), [wdm-120-xp-memory](../testing/wdm-120-xp-memory.md) |
| `MmUnmapVideoDisplay` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md), [wdm-120-xp-memory](../testing/wdm-120-xp-memory.md) |
| `MmMapViewInSessionSpace` | A | N | N | A | A | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmUnmapViewInSessionSpace` | A | N | N | A | A | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmMapViewInSystemSpace` | A | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmUnmapViewInSystemSpace` | A | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmSecureVirtualMemory` | N | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmUnsecureVirtualMemory` | N | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |

## Security

`ObGetObjectSecurity` and `ObReleaseObjectSecurity` give success, no descriptor and nothing allocated on 98 SE and Me. NT 3.51 returns a paged snapshot when its handle query finds a descriptor, which a caller must treat as read-only; its query cannot acquire the object manager's shared descriptor reference, so the borrowed form and its release are class C there. NT 3.1 and 3.5 lack `ZwQuerySecurityObject` for the default form; with the approximate option the host takes a native object reference, queries a complete self-relative descriptor into private storage in the System process through the exported `NtQuerySecurityObject`, and returns a read-only loan with `Allocated` FALSE: the release removes the loan and drops both resources, and the loan keeps a snapshot through a descriptor replacement. Those kernels expose no matching descriptor reference and release, so the cached native descriptor cannot be borrowed (class C). NT 4.0 uses its native pair. On 95 the owned descriptor slot takes a reference under the object owner's lock, and a replacement or destruction leaves borrowed references alive. The two descriptor validators check ACEs of types 0 to 8, as XP does (other types unread), including both SIDs of a compound impersonation ACE. Only the two object ACE flags that indicate a GUID affect the SID offset. The relative validator enforces required owner and group SIDs and checks present, non-NULL ACLs, as XP does. On 95 (VMM 4.00) they catch a fault and return FALSE when the WINWDM exception range is installed and FS holds WINWDM's thread selector; otherwise `WINWDM.386` (95 without that guard, and the 98 family's VMM) checks each page a field lies on, present or committed, before reading it, and answers FALSE for one that is neither. On NT 3.1 to 4.0 the host's `RtlValidRelativeSecurityDescriptor` catches a fault and returns FALSE. The 98 SE and Me supplement still reads the descriptor directly, so unreadable data can fault there. `SeAccessCheck` is option-only on 95 and 98 FE, SE and Me for a WINWDM-owned subject: the captured policy supplies LocalSystem and Everyone, ordered DACL processing, owner grants, generic mapping and the policy's security privilege. Kernel mode preserves the desired bits except `MAXIMUM_ALLOWED`, an empty user request grants only the previous access, and the simple DACL walk skips the ACE types it does not evaluate. The owned subject skips a typed allow, before object-flag or SID validation, when no object-type list is available (the ACL and ACE extents are checked first); a matching typed deny still applies. Native token impersonation, an object-type list and native token and privilege evaluation have no compatible provider there (class C), and descriptor assignment and inheritance need their own provider, so `SeAssignSecurity` and `SeDeassignSecurity` are unchanged. The owned paths need a guest reading. `SeSinglePrivilegeCheck` (outside the WDM table) on 98 FE, 98 SE and Me answers TRUE for a `KernelMode` caller without a token, as Windows XP does; for a `UserMode` caller it answers FALSE: NTKERN and VWIN32 give no effective process or impersonation token, so no form can know a user caller's privileges (class C for that case).

Records: wdm-120-s3; wdm-120-s4; step 10; 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ObGetObjectSecurity` | ok | O | O | A | ok | ok | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `ObReleaseObjectSecurity` | ok | O | O | A | ok | ok | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `RtlValidSecurityDescriptor` | P | ok | ok | ok | ok | A | ok | [wdm-120-s3](../testing/wdm-120-s3.md), [0090](../design/0090-approximate-names-triage.md) |
| `RtlValidRelativeSecurityDescriptor` | P | P | P | P | P | A | ok | [wdm-120-s3](../testing/wdm-120-s3.md), [0090](../design/0090-approximate-names-triage.md) |
| `SeAccessCheck` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `SeAssignSecurity` | N | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `SeDeassignSecurity` | N | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |

## Version, identity, kernel data, name lookup

On 98 and Me, once the required bindings are published, supplemental `PsGetVersion`, `RtlGetVersion` and `RtlVerifyVersionInfo` use Windows XP 5.1.2600 at option 1 and Windows 7 6.1.7601 Service Pack 1 at option 2. Available helpers use installed-version facts when the tier is unavailable. `IoIsWdmVersionAvailable` uses the system's answers by import and lookup at both tiers. [Design record 0042, section 4.2](../design/0042-wdm-120-opt-in.md#interim-wdm-level-on-windows-98-and-me).

95 returns FALSE for `MmIsThisAnNtAsSystem`, a shared process object with the process ID fixed at 4 outside the hosted gateway entries (inside them the attached object and the creator IDs are tracked separately, and the process lifetime boundary on 95 needs a guest reading), a stable ID for each scheduler thread, and `PsGetVersion` with the installed version, an empty CSD and a free build. NT 3.1 supplies `MmIsThisAnNtAsSystem` from `ProductType`. On 95, an OSR 2.5 C suffix supplies 4.3.1214 and an ambiguous B suffix the OSR2 baseline unless the explicit version value identifies OSR 2.1; 98 First Edition publishes it as Second Edition does. NT 3.1 to 3.51 take `PsGetVersion`'s CSD from the startup snapshot and report the checked build only when `NtBuildNumber` supplies it (the registry text alone cannot tell a checked kernel from a free one: class C there); the native provider of NT 4.0 and 2000 takes precedence. Those three NT releases hold the two ID names until the resident `CLIENT_ID` provider is read: it uses the two creator IDs of the current thread only when the `PsCreateSystemThread` copy signature identifies the layout. `RtlGetVersion` and `RtlVerifyVersionInfo` on 95, and the installed-version fallback on 98 and Me, use the detected platform, build and OEM suffix text (platform `VER_PLATFORM_WIN32_WINDOWS`, desktop product role 1, the NT suite and numeric service-pack fields zero); NT 3.1 to 4.0 answer them only under the option, from a startup snapshot of native and OS-owned registry facts (record 0098), and a missing or malformed extended fact refuses the extended query; adopted 2000 checks its native lookup first and uses `SharedUserData` and the system's numeric CSD version for the option fallback. They return the detected CSD and refuse an invalid size before writing, where the Windows XP SP3 kernel leaves the CSD array untouched and writes the basic fields before checking for the extended size. The [earlier guest readings](../testing/wdm-120-xp-security-version.md) cover 95 RTM and OSR2, NT 3.1 to 4.0, 98 SE and Me against the Windows XP SP3 cases. The 98 SE and Me readings used installed-version answers from earlier supplement builds. 98 FE and 2000 were unread in that series. `VerSetConditionMask` is bound by default. `MmHighestUserAddress` gives BFFFFFFFh on 98 SE and Me, and `MmSystemRangeStart` and `MmUserProbeAddress` give C0000000h on 95, 98 SE and Me; on NT 4.0 `MmSystemRangeStart` prefers the native pointer-sized cell, and on older images the live user boundary comes from the corroborating address cells or `ZwQuerySystemInformation` class 0. `KdDebuggerEnabled` publishes a BOOLEAN snapshot of `Test_Debug_Installed` on 95, 98 SE and Me, taken when the name is first resolved (95) or before the supplement registers (98); the VMM supplies no independent kernel-debug enable state or change notification, so a read of an already-bound cell does not resample the debugger, and the enable state and its updates are class C. `NlsMbOemCodePageTag` on NT 3.1, 98 SE and Me can use the active native OEM conversion to establish lead-byte use and a one-byte resident answer; the publication depends on a qualified converter, needs a guest reading, and on 98 SE and Me cannot follow a change after publication (95 holds it: no qualified converter or live lead-byte table). `MmGetSystemRoutineAddress` on 98 SE and Me answers from the supplement's two tables, with a resident PELDR kernel and HAL lookup added where PELDR exposes a resident namespace handle (the 98 family guests answer none for `ntoskrnl.exe` and `hal.dll`, so the lookup there stays scoped to the tables), and NULL for a system name outside them; an RDC WinWDM wrapper or replacement is answered only once its registration is published, and NULL before that and for a refused name.

On 95 the WINWDM.386 backend has no validated lookup of the caller's Win32 handles, so `ObReferenceObjectByHandle` refuses a `UserMode` reference with `STATUS_INVALID_HANDLE` before any lookup ([0029](../design/0029-vmm-win32-gateway.md) section 3.14); this is partial support. A `KernelMode` reference gets the typed lookup of WINWDM's own handle table, with handle information and an atomic reference, and no pseudo-handle handling. So the kit's `KS.SYS` on 95 fails a program's event and semaphore registration, a master-clock handle and a nonzero `PinToHandle`, until a provider can resolve handles in the originating process.

Records: step 1; step 7; step 10; 0039 section 3.4; [0029](../design/0029-vmm-win32-gateway.md); [0098](../design/0098-nt-host-registry-and-native-bindings.md).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `PsGetVersion` | ok | A | A | A | ok | ok | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `RtlGetVersion` | ok | O | O | O | O | ok | O | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `RtlVerifyVersionInfo` | ok | O | O | O | O | ok | O | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `MmIsThisAnNtAsSystem` | ok | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `PsGetCurrentProcess` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `PsGetCurrentProcessId` | A | N | N | N | ok | N | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `PsGetCurrentThread` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `PsGetCurrentThreadId` | A | N | N | N | ok | N | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `MmHighestUserAddress` | N | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `MmSystemRangeStart` | ok | N | N | N | N | ok | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `MmUserProbeAddress` | ok | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `KdDebuggerEnabled` | A | ok | ok | ok | ok | A | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md), [wdm-120-xp-security-version](../testing/wdm-120-xp-security-version.md) |
| `NlsMbOemCodePageTag` | N | N | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `MmGetSystemRoutineAddress` | ok | ok | ok | ok | ok | A | ok | [0005](../design/0005-wdm-110-surface.md) |
| `ObReferenceObjectByHandle` | A | ok | ok | ok | ok | ok | ok | [0029](../design/0029-vmm-win32-gateway.md) |

## Strings, arithmetic, range lists

On 95 the Windows kernel imports for `RtlUpcaseUnicodeChar` and `RtlUpcaseUnicodeString` use the XP SP3 Unicode upcase table in both option settings (the counted-byte output of `RtlUpcaseUnicodeString` carries no terminator); a guest reading on 95 RTM and OSR2 measured all 65536 WCHARs with zero mismatches and passed the counted-string cases, and a host resolver test covers the default and the option-on setting. On 95 the opt-in `RtlPrefixUnicodeString` and `RtlHashUnicodeString`, and on 98 SE and Me the two upcase names with the option on and `RtlHashUnicodeString`, use the same table; the hash and the prefix routine still need a guest reading of all code units. The four counted ANSI names keep unsigned-byte semantics; as in Windows XP SP3 the active ANSI table decides only the bytes 7Bh to 7Fh and the high bytes come back unchanged, with the OEM lead-byte tag on a separate source. They keep the existing fallback on 95 and 98 FE, where the active ANSI conversion is inaccessible, and on 98 SE and Me the converter-backed branch requires both native ANSI conversion directions. RDC WinWDM's shared provider supplies eleven range-list names on 95 RTM and OSR2, NT 3.1 to 4.0 and 98 FE, SE and Me. A QEMU guest reading on each matches Windows XP SP3, including the statuses and the shared and conflict flags of overlapping ranges. `RtlMergeRangeLists` is not provided on those systems. `RtlLargeIntegerDivide` divides its operands as unsigned values, as Windows XP's export does, and for a zero divisor raises `STATUS_INTEGER_DIVIDE_BY_ZERO`, noncontinuable, before it writes the remainder: on 95 once WINWDM's structured exception support is in place (record 0094), on 98 SE and Me through the system's own `ExRaiseStatus` (record 0090). [Range-list readings](../testing/wdm-120-98-family.md#range-lists-95-nt-31-to-40-the-98-family-and-windows-xp-sp3).

Records: step 8; step 12; wdm-120-trivial-names.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `RtlCompareString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlEqualString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlPrefixUnicodeString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpcaseUnicodeChar` | ok | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpcaseUnicodeString` | ok | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpperChar` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpperString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlHashUnicodeString` | A | ok | ok | ok | ok | A | ok | [wdm-120-xp-step3-gate](../testing/wdm-120-xp-step3-gate.md) |
| `RtlLargeIntegerDivide` | P | ok | ok | ok | ok | P | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0094](../design/0094-win95-dispatch-stall-and-mappings.md), [0090](../design/0090-approximate-names-triage.md) |

## Debug output and raised exceptions

On 95, NT 3.1 to 4.0 and 98 SE and Me `DbgPrintEx` and `vDbgPrintEx` (on 95 `vDbgPrintExWithPrefix` too) filter output and return 1 when the filter passes and 0 when it rejects the call (record 0108). The unconditional component 0xffffffff prints with a return of 1. The 98-family supplement returns 1 on a filter pass even without a sink. On 95 `vDbgPrintEx` is bound without the option, as `DbgPrintEx` is. A level below 32 is a bit index and any other is a mask. An ordinary print combines the WIN2000 mask with the component's mask when the component is in the table and prints unconditionally for an ID outside the table, as XP's print path treats the query's invalid-ID status as nonzero. The masks start from the Debug Print Filter values read at startup, and output is limited to 512 bytes. NT keeps its default extended loggers. On NT 3.1 through 3.51, `DbgBreakPointWithStatus` executes a breakpoint with the supplied status in EAX. On 95 the two raise names require the option and the existing WINWDM structured exception segment, and dispatch through the WINWDM chain; the system has no native ring-0 chain for foreign frames (class C). On NT 3.1 and 3.5 the fallback resolves native `ExRaiseStatus` before it binds, by default. `KdEnableDebugger` and `KdDisableDebugger` on NT 3.1 to 4.0 forward the native pair when the same kernel exports it, captured as a complete pair at startup, preserving native status and nesting; four inspected representative kernels have no such pair, and the compatibility no-op (a hosted success) remains there, since local nesting cannot alter the trap dispatcher, transport or debugger boot lockout (class C); the native absence, boot policy and return values need a guest reading per profile. `RtlGetCallersAddress` walks both requested x86 caller frames and returns NULL for an unavailable frame. Windows 95 supplies full WINWDM stack bounds (on 95, 98 FE, 98 SE and Me the path is WINWDM-hosted, with WINWDM stack bounds and validated Win32 gateway client state); native VMM and NTKERN stacks are walked only within the current page, since their bounds are unavailable (class C: no stack owner supplies cross-page bounds). On NT 3.1 through 4.0 `RtlWalkFrameChain` supports the kernel walk: flag 0 uses the hosted kernel stack walk on all NT images, with the bounds from the native export or the active KPCR on the identified images, and an unidentified alternate kernel stack limited to the current page. Flag 1 returns zero when the user trap-frame and TIB layout of the image is unqualified, because the older kernels export no trap-frame or user-stack discovery interface (class C); on the identified NT 3.1, 3.50, 3.51 and 4.0 images (qualified by PE timestamp, checksum, size and syscall instruction bytes) it uses the active user trap, the current CPU's Win32 TIB and bounded user frames. On 95, 98 SE and Me the walk is option-only: flag 0 over WINWDM-owned kernel stacks and flag 1 over the active Win32 gateway thread with a verified Win32 TIB and client registers. The kernel and gateway walks need a guest reading.

`HOSTCTL.EXE debugfilter` manages the mask values under `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\Session Manager\Debug Print Filter` and reports only the registry change. RDC WinWDM reads these values at startup on each backend (record 0108), so a change applies from the next start; `DbgSetDebugFilterState` changes a mask in memory only and never writes the key.

```
HOSTCTL debugfilter                    list the masks that are set
HOSTCTL debugfilter IHVDRIVER 0xF      set a component's mask (decimal, or hexadecimal with 0x)
HOSTCTL debugfilter WIN2000 0x3        set the mask for every component
HOSTCTL debugfilter IHVDRIVER /delete  remove a mask
```

Records: step 11.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `DbgPrintEx` | P | P | P | P | P | P | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md), [0108](../design/0108-xp-debug-print.md) |
| `vDbgPrintEx` | P | P | P | P | P | P | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md), [0108](../design/0108-xp-debug-print.md) |
| `DbgBreakPointWithStatus` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md), [wdm-120-xp-debug-frames](../testing/wdm-120-xp-debug-frames.md) |
| `KdDisableDebugger` | N | A | A | A | A | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `KdEnableDebugger` | N | A | A | A | A | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `RtlGetCallersAddress` | A | ok | ok | ok | ok | A | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md), [wdm-120-xp-debug-frames](../testing/wdm-120-xp-debug-frames.md) |
| `RtlWalkFrameChain` | O | A | A | A | A | O | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md), [wdm-120-xp-debug-frames](../testing/wdm-120-xp-debug-frames.md) |
| `ExRaiseAccessViolation` | O | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md), [wdm-120-xp-debug-frames](../testing/wdm-120-xp-debug-frames.md) |
| `ExRaiseDatatypeMisalignment` | O | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md), [wdm-120-xp-debug-frames](../testing/wdm-120-xp-debug-frames.md) |

## Timers and UUIDs

`ExUuidCreate` on 95 and NT 3.1 to 4.0 makes version 1 UUIDs as XP's kernel does with no adapter address of its own: a random node with the multicast bit set, a clock sequence advanced from the saved value at each start (seeded from entropy only when none is saved) and again when the clock goes back, and the status `RPC_NT_UUID_LOCAL_ONLY`; it keeps the clock sequence across starts in the `REG_DWORD` value `UuidSequenceNumber` under `HKEY_LOCAL_MACHINE\Software\WINWDM`, which it writes itself and asks the system to flush. It answers `STATUS_RETRY` above `PASSIVE_LEVEL`. At PASSIVE_LEVEL a contending caller waits for the UUID state and registry update. The 98 SE and Me supplement makes them in the same way and keeps the clock sequence in the same value; there the value reaches the disk when the system writes its registry back, since the supplement has no flush for the key (record 0090).

NT 3.51's `ZwCreateTimer` adapter supplies native notification timers and rejects an invalid timer type with `STATUS_INVALID_PARAMETER_4`; synchronization timers and kernel handles are unavailable. `ZwSetTimer` delegates one-shot timing and APC delivery to NT; a wake request arms without wake and reports `STATUS_TIMER_RESUME_IGNORED`, a negative period returns `STATUS_INVALID_PARAMETER_6`, and positive periods and handle-based cancellation remain unavailable (class C: the native create has no timer type argument or XP-style kernel handles, the native set has no period or wake-timer facility, and the kernel exports no handle-based cancel with object access, signaled state and APC rundown). With the option, WINWDM offers a private handle family. On 95, 98 FE, 98 SE and Me it serves drivers resolved by the WINWDM VMM loader: name open, same-namespace duplication, close, query, cancellation, object references and dispatcher waits. A callback is a normal kernel APC on the issuing WINWDM scheduler thread, and PASSIVE_LEVEL waits and delays deliver it outside a critical region and continue with the original timeout budget; KernelMode references skip the granted mask, UserMode references enforce it for process handles, and same-namespace duplication maps generic desired rights. Native NTKERN consumers lack the owned handle, wait and thread-APC namespace, so duplication into a foreign process, native typed-object references and native callback rundown stay unavailable there (class C). On NT 3.1, 3.50, 3.51 and 4.0 WDMHOST offers the same family under the option ([hosted timers](../testing/wdm-120-hosted-timers.md)); NT 3.51 keeps its native notification-handle and one-shot subset by default, and the option adds private notification and synchronization handles, periodic arms and issuing-thread APCs. The opted-in family also routes `ZwOpenTimer`, `ZwQueryTimer`, `ZwWaitForSingleObject`, `ZwWaitForMultipleObjects`, `ZwDuplicateObject`, `ZwClose`, `ObReferenceObjectByHandle`, `ObReferenceObjectByPointer`, `ObfReferenceObject`, `ObfDereferenceObject` and `ObDereferenceObject` (`ZwQueryTimer` is a hosted path with `TimerBasicInformation`, absent from the named exports of the XP SP3 kernel); the ordinary `ZwWaitForSingleObject` fallback on NT 3.1 also accepts an event from a user-origin thread, and the reference wrappers keep the native fastcall counts where exported. The private NT handle has no native executive timer type, and its event-backed object pointer does not support native `Ke*Timer` calls, so interoperability with native timer objects, mixed waits on native object types the host does not recognize and the private object namespace, explicit security descriptors and native inheritance stay open (class C where no native provider exists). With the option off the private family is gated off: NT 3.51 still exposes the native create and set adapters while cancel remains unavailable, and a probe importing all three is refused before entry (read on NT 3.1, 3.50, 3.51 and 4.0). Timing and rundown need a guest reading on every system.

Synchronization timers on NT 3.1, 3.5 and 3.51: one-shot use (`KeInitializeTimerEx` with `SynchronizationTimer`, `KeSetTimer`, `KeSetTimerEx` with period 0, `KeCancelTimer`, every wait) is exact. A periodic synchronization timer (`KeSetTimerEx` with a nonzero period) is approximate: RDC WinWDM re-arms it from a DPC of its own, so a DPC held off past a whole period loses that wakeup, and if nonpaged pool is short when the period is set the timer fires once. Exact delivery needs a periodic reinsert inside the kernel's timer expiry under its dispatcher lock, which NT 3.x does not have; adding one would mean patching the running kernel's expiry code, which is not safe. A periodic notification timer on the same three systems has the same limit: RDC WinWDM re-arms it from its own DPC as well, and fires it once if its tracking entry cannot be allocated. NT 4.0 uses its own periodic timers.

Records: step 9; [hosted timers](../testing/wdm-120-hosted-timers.md); src/host/hexport.c; [0107](../design/0107-nt-host-security-and-synch-timer.md).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `KeSetTimerEx` (periodic timer) | ok | A | A | A | ok | ok | ok | [0107](../design/0107-nt-host-security-and-synch-timer.md) |
| `ZwCreateTimer` | O | O | O | A | O | O | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [wdm-120-hosted-timers](../testing/wdm-120-hosted-timers.md) |
| `ZwSetTimer` | O | O | O | A | O | O | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [wdm-120-hosted-timers](../testing/wdm-120-hosted-timers.md) |
| `ZwCancelTimer` | O | O | O | O | O | O | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [wdm-120-hosted-timers](../testing/wdm-120-hosted-timers.md) |
| `ExUuidCreate` | P | P | P | P | P | P | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [0090](../design/0090-approximate-names-triage.md) |

## IoReleaseRemoveLockAndWaitEx on the 98 family

The supplement supplies `IoReleaseRemoveLockAndWaitEx` on Windows 98
First Edition as part of its complete remove-lock group. On Windows 98
Second Edition and Windows Me, whose own three routines lack it, the
supplement registers its four routines together over the system's
(design record 0083, question 717); before that it left the wait routine
unavailable there (question 503).

Records: 0042 section 4.3; 0041 section 9.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoReleaseRemoveLockAndWaitEx` | ok | ok | ok | ok | ok | O | ok | [0005](../design/0005-wdm-110-surface.md) |

## WDM 6.00 (the Windows 7 level)

These names are bound only when WDM 6.00 is selected (`WdmApproximate` = 2: Setup's choice on Windows 95, 98 and Me, `HOSTCTL wdm120 600` on NT 3.1 to 4.0 and for adopted drivers). A static import without the option requires a native provider. The list is the shared name list of the 6.00 level (`src/w120/wkw600names.txt`, 134 names across `WDMHOST.SYS`, `WINWDM.386` and the 98-family supplement), `IoRequestDeviceEjectEx`, which only the 98-family supplement adds, `KeIpiGenericCall`, which only Windows 95 and the 98 family supply, and three names of record 0083 section 11 that these and NT 3.1 to 4.0 supply (`IoRegisterContainerNotification`, `IoUnregisterContainerNotification`, `IoGetContainerInformation`). The shared list includes legacy NT names that have a 6.00 binding in `WDMHOST.SYS` on NT 3.1 through 4.0 and no binding in the 9x tables. The names the 6.00 level shares with Windows XP (`KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback`, `KeAreApcsDisabled`, `KeFlushQueuedDpcs`, `PsGetVersion`, `RtlGetVersion`, `RtlVerifyVersionInfo`) are in it as well: their row here is what the 6.00 level gives, and the tables above give the default and 1.20 levels.

The cells use the letters of the tables above, with `ok` meaning that the form does what Windows 7's does, and `O` meaning approximate and bound with the option. `A` is a name bound at every level whose form is approximate. `?` is a cell no record or code line read for this page settles; the reasons are under [Not determined](#not-determined).

- `95` is `WINWDM.386`'s 6.00 table (`Wk600Exports`, `src/kernel/wdm600.c`); `98 FE` and `98 SE, Me` the same table in the supplement `WKW120.SYS`, registered only for a name the system lacks. The classification is [the 9x approximation table](../testing/wdm-600-surface/approximations.md) and design record [0083](../design/0083-wdm-600-on-windows-9x.md), section 3.3.
- `NT 3.1` to `NT 4.0` is `WDMHOST.SYS`'s 6.00 table (`WhWdm600Exports`, `src/host/hwdm600.c`) and its always-on fallbacks, classified by design record [0086](../design/0086-nt-wdm600-and-kmdf.md), section 3.5. WDMHOST supplies `KeInitializeGuardedMutex`, `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex` and `KeTryToAcquireGuardedMutex` over fast mutexes. Initialization is exact (`ok`). Acquire, release and try-acquire are approximate (`O`): the mutex is held at `APC_LEVEL`, which `KeGetCurrentIrql` reports. The unsafe pair (`KeAcquireGuardedMutexUnsafe` and `KeReleaseGuardedMutexUnsafe`) is for a caller at `APC_LEVEL` and exact there, and `KeAreAllApcsDisabled` answers by the IRQL, the one way a driver can hold off all APCs on these systems (record [0218](../design/0218-small-wdm-600-names-nt.md)). `KeEnterGuardedRegion`, `KeLeaveGuardedRegion` and the two I/O priority hint names remain `N` (`WH600_NATIVE_ONLY`, `src/host/h600pure.h`). Sections 10, 12 and 13 of record 0083 list the additional host forms.
- `2000`, `XP`, `2003` (x86), and `XP x64, 2003 x64` describe a driver adopted with `HOSTCTL wdm120 adopt` at 6.00 (design records [0087](../design/0087-wdm-600-adopted-drivers-2000-to-vista.md) and [0088](../design/0088-wdm-600-adopted-stub-implementation.md)). The stub binds the system's own export first: `ok` where the system's catalog under `scripts/imports/systems` holds the name (`w2k-sp4`, `xp-x86`, `w2k3-x86`, and `w2k3-x64`, which `xp-x64` agrees with for every name here). For the rest the stub supplies its NT backend's form (`src/w120/wk600nt.c`) or the portable 6.00 table; record 0088 section 5.1 describes the original WKW69T probe, but no record classifies each of them as exact or approximate on these systems, so they are `?`, except the forms that use no system facility (`IoCsqInitializeEx`, `IoCsqInsertIrpEx`, `RtlDowncaseUnicodeChar`, `RtlCompareUnicodeStrings`, and the run-time routines `memcpy_s`, `strcat_s`, `strcpy_s`, `strncpy_s` and `strnlen`: `ok`; `sscanf_s`, `sprintf_s` and the four `Pcw` names: `O`; the names of record 0083 section 11 as that section and the table below describe them). The version names are answered by the stub for the adopted driver alone, by the 6.00 level and not by the system (`O`). A name the stub's tables lack and the system does not export is `N`. Every other driver on these systems sees the system's own names.

Reading status of the survey names: the WDM 6.00 names of design record 0083, sections 10 to 13 (the survey names added on NT 3.1 to 4.0, Windows 95 and the 98 family, and the 26 names of section 11, among them `FirstEntrySList`, `KeIpiGenericCall` and the container names) are host-tested and not read in a guest. The exception is `ExReleaseResourceAndLeaveCriticalRegion` on Windows 98 First Edition, Second Edition and Me, which has guest readings (see the [9x readings](../testing/wdm-600-9x-readings.md)).

Notes on single cells:

- On NT 3.1 to 4.0, `DbgSetDebugPrintCallback` delivers formatted output from hosted debug-print calls at IRQL up to DISPATCH_LEVEL. It does not observe native kernel or internal host output, and a callback does not receive prints nested on its own thread. Deregistration that must wait is supported through APC_LEVEL outside a callback.
- On NT, `IoGetDeviceNumaNode` returns node zero for a hosted PDO. `KeQueryNodeActiveAffinity` gives the verified active mask for that node, or mask 1 when the kernel reports one processor. The host withholds the entry when it has neither a verified mask nor a known one-processor count. `KeQueryNodeMaximumProcessorCount` gives the boot processor count. NT 3.1 to 4.0 have one node and no processor hot-add.
- `KeRegisterProcessorChangeCallback` runs the existing-processor callbacks synchronously when the caller sets `KE_PROCESSOR_CHANGE_ADD_EXISTING`. A callback failure is reported to processors whose start callbacks succeeded. The registration fails if it needs processor membership and the host has no verified mask. There is no later processor hot-add on these kernels.
- On NT 3.1 to 4.0, `PoStartDeviceBusy` and `PoEndDeviceBusy` keep the number of busy periods of a device whose idle time the host counts. Within one nothing is counted, and the time-out starts again after the last. It is counted in ticks of one second, so it can end up to a second early. On Windows 95 and the 98 family the first resets the counter and the second leaves it alone (`O`). `PoQueryWatchdogTime` returns FALSE with the output untouched, and `KeQueryDpcWatchdogInformation` returns STATUS_UNSUCCESSFUL with the output untouched. These kernels have neither watchdog.
- On NT, the UTF conversions use byte counts and the Windows 7 replacement rules, independent of the system code page. A short UTF-16 output can end with a high surrogate. The hosted `RtlUnicodeToUTF8N` requires a byte-count output pointer for conversion and sizing. The resource helpers use the Windows 7 descriptor encodings, including large memory lengths and alignments. Below 6.00, the four CM and I/O encoders and decoders bind the [legacy forms](#resources-detection-and-reinitialization). `FirstEntrySList` reads the x86 head pointer without removing or retaining the entry.
- `RtlGetEnabledExtendedFeatures` returns an empty XSAVE feature mask. `MmIsDriverVerifyingByAddress` returns FALSE because there is no Driver Verifier. `PsWrapApcWow64Thread` succeeds without rewriting either pointer, as on Windows 7 x86.
- `KeFlushQueuedDpcs` on NT 3.1 and 3.50: `ok` on a uniprocessor, and on a multiprocessor kernel through the host's verified thread on each processor (host-tested only); not provided when those threads could not be verified or the topology is unknown (`WH600_DPC_FLUSH`). On 95 it drains the hosted queue exactly; on the 98 family the supplement has no native queue-wide drain (`O`).
- On NT 3.1 to 4.0, acquiring a guarded mutex or successfully trying to acquire it runs the caller at `APC_LEVEL` until release, while a native guarded mutex leaves the IRQL unchanged. Release guarded mutexes, fast mutexes and other locks that raise IRQL in reverse acquisition order (LIFO). Release restores the IRQL saved at acquisition, so releasing a guarded mutex while a later-acquired fast mutex is still held lowers IRQL too early.
- The four property data names on NT are not provided where neither the critical-region pair nor the verified NT 3.1 thread APC-disable count is available (`WH600_PROPERTY_LOCK`).
- `IoWithinStackLimits`, `KdRefreshDebuggerNotPresent` and `RtlDowncaseUnicodeChar` on NT 3.1 to 4.0 are supplied at every WDM level. `KdRefreshDebuggerNotPresent` is exact where the kernel debugger is off. Where it is on, the name gives what the kernel last knew and does not ask the debugger again (`A`).
- With WDM 6.00 some more names are supplied that are not in the table below (record 0218). NT 3.1, 3.5 and 3.51 get, on the builds whose floating-point state the host knows, `KeSaveExtendedProcessorState` and `KeRestoreExtendedProcessorState` for the whole x87 state; a call that asks for the SSE registers fails. NT 4.0 does not get them: its own floating-point pair loses the register stack. `CmKeyObjectType` is supplied only on kernels for one processor that the host knows: NT 3.1 (builds 511 and 528), NT 3.5, NT 3.51 without a service pack, and NT 4.0 with Service Pack 1. On any other kernel a driver that imports it is not loaded. Of the 74 names of record 0218, 71 are supplied. Three are not, and a driver that imports one of them is not loaded:
  - `ZwOpenKeyEx`: these systems have no kernel handles, and a driver that counts on one could use a wrong key.
  - `SeSetAuditParameter` and `SeComputeAutoInheritByObjectType`: Microsoft has no page that says what they do.

  Approximate among the 71 are `sprintf_s`, `sscanf_s` and, with the kernel debugger on, `KdRefreshDebuggerNotPresent`; on NT 3.1 to 3.51 `KeSetCoalescableTimer` with a period; on NT 3.1 and 3.5 with several processors `KeSetTargetProcessorDpcEx`; and on NT 3.1 `ExEnterCriticalRegionAndAcquireResourceExclusive`, `ExEnterCriticalRegionAndAcquireResourceShared` and `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive`. Three limits hold for all four systems: a device that has just begun a busy period can still be asked for its lower power state; an idle time-out can end up to a second early; and `PcwRegister` does not check a counter array that is too long for memory.
- `KeSetTargetProcessorDpcEx` on NT 3.1 and 3.5: exact on one processor. With several it returns `STATUS_NOT_IMPLEMENTED`, since these systems cannot send a DPC to a chosen processor (`O`).
- `KeSetSystemAffinityThreadEx` and its three partners on NT: exact only for a System thread on NT 4.0, through `KeSetAffinityThread`; any other set is refused and returns the unchanged mask (record 0086, section 3.5), so `O`.
- `IoUnregisterPlugPlayNotificationEx` on NT: a hosted driver that registers in `DriverEntry` and unregisters only in its `DriverUnload` is never unloaded under the host, where Windows 7 unloads it (`O`).
- `ExEnterCriticalRegionAndAcquireResourceExclusive`, `...Shared` and `ExReleaseResourceAndLeaveCriticalRegion` on 98 FE are withheld when NTKERN does not match the critical-region fingerprint; `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` is refused on the 98 family with its base name (record 0109, sections 4 and 6.3).
- `IoRequestDeviceEjectEx` on 98 SE and Me queues the eject through CONFIGMG's service 007Ch and calls the completion at `PASSIVE_LEVEL`; it differs from Windows in its PDO checking and lifetime (record 0109, section 6.2), and its completion has no guest reading. Windows 95 and 98 FE lack the service.
- `PoSetSystemWake` marks an IRP on NT 3.1 to 4.0 and `PoGetSystemWake` reads the mark, as on Windows. These systems do not sleep, so no device wakes them and no log of it is kept (record 0194).
- `KeAreApcsDisabled` on Windows 2000: exact where the load-time probe finds the system's `KeEnterCriticalRegion` with the recorded body (2000 RTM, SP3 and SP4); otherwise it answers by IRQL alone (see Threads, processors, events, stack bounds).
- `KeRegisterBugCheckReasonCallback` and `KeDeregisterBugCheckReasonCallback` at 6.00 on NT 3.1, 3.5, 3.51 and 4.0 keep registrations and return TRUE on successful registration and deregistration. No callback runs at a bug check. On Windows 95 the VMM provider keeps no registrations, so both calls return FALSE and leave the record untouched (`O`). [0165, section 7](../design/0165-intel-ac-8260-on-98-se.md#7-nt-40-and-windows-95-import-binding-on-route-a)
- `ZwDeviceIoControlFile` at 6.00 on Windows 95 returns `STATUS_NOT_SUPPORTED` without dispatching a request. A supplied status block gets `STATUS_NOT_SUPPORTED` and zero bytes transferred. Windows NT leaves the status block untouched on a synchronous failure; filling it is harmless for a kernel caller and differs from NT only there. [0165, section 7.2](../design/0165-intel-ac-8260-on-98-se.md#72-windows-95-disposition)
- `sprintf_s` everywhere: the secure contract (parameter checks, -1 and the first byte cleared on overflow or `%n`) is Windows 7's; the conversions are the layer's kernel formatter in its XP form, without a code page, so wide text above 0x7f prints `?`; on NT 3.1 to 4.0 it goes through the system's code page (record 0218). There a width or a precision counts characters, and with a double-byte code page Windows counts bytes. Unlike the kernel's own XP-form formatter, `%lld`, `%llu` and `%llx` read 64-bit arguments as Windows 7's run time does (record 0086, amendment 8) (`O`).
- `PcwRegister`, `PcwUnregister`, `PcwCreateInstance`, `PcwCloseInstance`, and on NT 3.1 to 4.0 `PcwAddInstance`: a real registration table with no consumer, as Windows 7 behaves when nothing reads the counter set, the callback never invoked and no data block read. Where Windows would fault on a null pointer argument the form refuses with `STATUS_INVALID_PARAMETER_n`; an unknown handle given to `PcwCloseInstance` or `PcwUnregister` is ignored; a `Count` larger than the registration's block count is accepted. Elsewhere than on NT `STATUS_INTEGER_OVERFLOW` is never returned and `PcwAddInstance` is not served (record 0086, amendment 8) (`O`). On NT `PcwAddInstance` refuses every buffer, since only the callback is given one, and they do what Windows 7 does, a `Count` larger than the block count being refused; an empty set name is refused as Microsoft documents, where Windows 7 takes one (record 0218).
- Windows 95 and the 98 family have no `KUSER_SHARED_DATA`; the 6.00 level does not make one, and a driver that reads it faults (record 0083, section 4.1).

- On NT 3.1 to 4.0 the extended lookaside forms use a private cache with a fixed depth, which Windows leaves to the system. They pass the pool type flags to custom allocators and implement raise-on-failure for the default allocator. They are supplied where the S-list routines are (record 0218). Flush and delete drain entries through the registered free callback.
- On NT 3.1 to 4.0 `IoGetAffinityInterrupt` gives the processors the interrupt was connected for (record 0218). The host reports one NUMA node and runs a threaded DPC as an ordinary one, as Windows does when threaded DPCs are turned off. `KeSetCoalescableTimer` is `KeSetTimerEx`: it is on time, which any tolerance allows. On NT 3.1 to 3.51 a periodic timer keeps the limit of that routine (`O`). Power requests keep their counts and return what the page says; these systems do not sleep or blank the display by themselves, so there is nothing to hold off (record 0218). `RtlCompareUnicodeStrings` and `RtlDowncaseUnicodeChar` use Windows 7's case tables.
- The cache-aware rundown pair allocates and frees one opaque, initialized rundown reference from paged or nonpaged pool. The compatibility table supplies the allocation and free pair.
- Rundown protection on NT 3.1 to 4.0: with WDM 6.00 the host supplies the eight names of the plain family (`ExAcquireRundownProtection` and its partners) and all eleven cache-aware names, as Windows does. A cache-aware reference is one cell for all processors, which makes it slower with several. A second wait on one that is run down already returns at once, as Microsoft documents; Windows 7 was read to hang there (record 0218). The plain names are not in the table below, and no other system gets them from RDC WinWDM.
- On NT 3.1 to 4.0 the host also supplies, with WDM 6.00, the five object reference names with a tag (`ObReferenceObjectByHandleWithTag` and its partners) and the four spin lock names for a threaded DPC (`KeAcquireSpinLockForDpc` and its partners). They do what Windows' do. These systems have no trace of object references, so a tag is not shown anywhere. The names are not in the table below, and no other system gets them from RDC WinWDM (record 0218).
- The MDL form uses the existing page allocation and free paths. It accepts cached pages and partial or fully required allocation. The underlying allocator may return zeroed pages even when the caller permits stale contents. The contiguous preference may yield scattered pages. Unsupported cache types, no-wait, required contiguous chunks and unknown flags return NULL. The old NT host and 98-family page allocators require IRQL at or below APC_LEVEL.
- MmBadPointer binds as data. Windows 95 and the 98 family reserve an uncommitted system page (95 when WINWDM starts); without it the name is not provided. NT uses its probe gap on x86 or a noncanonical address on x64.
- On 95, extended PnP unregistration closes admission, waits for other active callbacks and permits self-unregistration. The deferred object drop queues the final delete at PASSIVE_LEVEL for objects owned by WINWDM.
- `ObDereferenceObjectDeferDelete` on NT 3.1 to 4.0 drops the reference at `DISPATCH_LEVEL`, where the system leaves the deletion of an object to a thread of its own, so the delete routine never runs in the caller's context. A timer object that the host itself made for a driver has no such routine and is freed at once (record 0192).
- `EtwWrite` on NT 3.1 to 4.0 returns what Windows 7 returns for a provider that no trace session enables: success for a registered provider and `STATUS_INVALID_HANDLE` for any other handle. These systems have no trace sessions, so no event reaches a consumer; the host's own diagnostic log, when turned on, notes the event's number and size (record 0192). `EtwWriteTransfer`, `EtwWriteEx` and `EtwWriteString` do the same; the last two are not in the table below. For a handle that is unregistered these three gave success on Windows 7, where the host gives `STATUS_INVALID_HANDLE` as documented (record 0218).
- `IoConnectInterruptEx` on NT 3.1 to 4.0 connects every line interrupt of the device. These systems give a device no message interrupts, so a message request connects the driver's fallback routine to the line, or returns `STATUS_NOT_FOUND` when the driver gives none, as on Windows for a device without message interrupts (record 0192).
- `PoRegisterPowerSettingCallback` on NT 3.1 to 4.0 calls back once, before it returns, with a fixed value that describes such a machine, not one measured on it: mains power, display on, no idle timeouts, and the scheme and personality with the fewest power savings. The battery, away mode, the lid and an unknown setting have no value and get no call, as on Windows 7 for a machine without them. The values cannot change on NT 3.1 to 3.51. On NT 4.0 the display can be powered down by its driver, which a kernel driver is not told, so that cell stays `O` (record 0192).
- `RtlIsNtDdiVersionAvailable` and `RtlIsServicePackVersionInstalled` on NT 3.1 to 4.0 answer as Windows 7 without a service pack, the level the host reports at 6.00 (record 0192).
- `RtlRandomEx` on NT 3.1 to 4.0 gives values from 0 to MAXLONG - 1 and updates the caller's seed. It is the system's `RtlRandom`, so its sequence is not that of Windows 7, whose own `RtlRandomEx` Microsoft describes as faster and with a longer period (record 0192).
- The 9x RtlRandomEx form updates the caller's seed and returns a value below MAXLONG. Its sequence differs from the native Windows sequence.

Records: [0083](../design/0083-wdm-600-on-windows-9x.md), [0086](../design/0086-nt-wdm600-and-kmdf.md), [0087](../design/0087-wdm-600-adopted-drivers-2000-to-vista.md), [0088](../design/0088-wdm-600-adopted-stub-implementation.md), [0109](../design/0109-wdm-120-98-family-exact-bindings.md); readings [wdm-600-9x-readings](../testing/wdm-600-9x-readings.md), [wdm-600-nt-readings](../testing/wdm-600-nt-readings.md).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 FE | 98 SE, Me | 2000 | XP | 2003 | XP x64, 2003 x64 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `DbgSetDebugPrintCallback` | N | O | O | O | O | N | N | N | N | N | N |
| `EtwActivityIdControl` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `EtwEventEnabled` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `EtwProviderEnabled` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `EtwRegister` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `EtwUnregister` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `EtwWrite` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `EtwWriteTransfer` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `ExAllocateCacheAwareRundownProtection` | O | ok | ok | ok | ok | O | O | O | O | ok | ok |
| `ExDeleteLookasideListEx` | ? | ok | ok | ok | ok | ? | ? | ? | ? | ? | ? |
| `ExEnterCriticalRegionAndAcquireResourceExclusive` | O | O | ok | ok | ok | O | O | ? | ? | ok | ok |
| `ExEnterCriticalRegionAndAcquireResourceShared` | O | O | ok | ok | ok | O | O | ? | ? | ok | ok |
| `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` | O | O | ok | ok | ok | N | N | ? | ? | ok | ok |
| `ExFlushLookasideListEx` | ? | ok | ok | ok | ok | ? | ? | ? | ? | ? | ? |
| `ExFreeCacheAwareRundownProtection` | O | ok | ok | ok | ok | O | O | O | O | ok | ok |
| `ExInitializeLookasideListEx` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `ExInitializeRundownProtectionCacheAware` | O | ok | ok | ok | ok | O | O | O | O | ok | ok |
| `ExReleaseResourceAndLeaveCriticalRegion` | O | ok | ok | ok | ok | O | O | N | N | ok | ok |
| `ExSetResourceOwnerPointerEx` | ok | O | N | N | O | O | O | ? | ? | ? | ? |
| `ExSizeOfRundownProtectionCacheAware` | O | ok | ok | ok | ok | O | O | O | O | ok | ok |
| `FirstEntrySList` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | O |
| `IoCheckShareAccessEx` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `IoConnectInterruptEx` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `IoCsqInitializeEx` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `IoCsqInsertIrpEx` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `IoDisconnectInterruptEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `IoGetAffinityInterrupt` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `IoGetContainerInformation` | O | ok | ok | ok | ok | O | O | N | N | N | N |
| `IoGetDeviceInterfacePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? |
| `IoGetDeviceNumaNode` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `IoGetDevicePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? |
| `IoGetIoPriorityHint` | ok | N | N | N | N | ok | ok | ? | ? | ? | ? |
| `IoInitializeWorkItem` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `IoQueueWorkItemEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `IoRegisterContainerNotification` | O | ok | ok | ok | ok | O | O | N | N | N | N |
| `IoReportInterruptActive` | O | O | O | O | O | O | O | O | O | O | O |
| `IoReportInterruptInactive` | O | O | O | O | O | O | O | O | O | O | O |
| `IoRequestDeviceEjectEx` | N | N | N | N | N | N | O | ? | N | N | N |
| `IoSetDeviceInterfacePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? |
| `IoSetDevicePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? |
| `IoSetIoPriorityHint` | O | N | N | N | N | O | O | ? | ? | ? | ? |
| `IoSetShareAccessEx` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `IoSizeofWorkItem` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `IoTryQueueWorkItem` | O | O | O | O | O | O | O | ? | ? | ? | ? |
| `IoUninitializeWorkItem` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `IoUnregisterContainerNotification` | O | ok | ok | ok | ok | O | O | N | N | N | N |
| `IoUnregisterPlugPlayNotificationEx` | O | O | O | O | O | N | N | N | N | N | N |
| `IoWithinStackLimits` | ok | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `KdChangeOption` | O | ok | ok | ok | ok | O | O | O | O | ok | ok |
| `KdRefreshDebuggerNotPresent` | O | A | A | A | A | O | O | ? | ? | ok | ok |
| `KeAcquireGuardedMutex` | O | O | O | O | O | O | O | ? | ? | ok | ok |
| `KeAcquireGuardedMutexUnsafe` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ok | ok |
| `KeAreAllApcsDisabled` | O | ok | ok | ok | ok | O | O | ? | ? | ok | ok |
| `KeAreApcsDisabled` | O | O | ok | ok | ok | O | O | ok | ok | ok | ok |
| `KeDeregisterBugCheckReasonCallback` | O (FALSE, nothing kept) | O (removes kept registration) | O (removes kept registration) | O (removes kept registration) | O (removes kept registration) | N | N | N | ok | ok | ok |
| `KeDeregisterProcessorChangeCallback` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `KeEnterGuardedRegion` | O | N | N | N | N | O | O | ? | ? | ok | ok |
| `KeExpandKernelStackAndCallout` | O | O | O | O | O | O | O | ? | ? | ? | ok |
| `KeFlushQueuedDpcs` | ok | ok | ok | ok | ok | O | O | ? | ok | ok | ok |
| `KeGetCurrentNodeNumber` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeGetCurrentProcessorNumberEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeGetProcessorIndexFromNumber` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeGetProcessorNumberFromIndex` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeInitializeGuardedMutex` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ok | ok |
| `KeInitializeThreadedDpc` | O | ok | ok | ok | ok | O | O | ? | ? | ok | ok |
| `KeIpiGenericCall` | O | N | N | N | N | O | O | N | N | ok | ok |
| `KeLeaveGuardedRegion` | O | N | N | N | N | O | O | ? | ? | ok | ok |
| `KeQueryActiveGroupCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryActiveProcessorCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryActiveProcessorCountEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryDpcWatchdogInformation` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `KeQueryGroupAffinity` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryHighestNodeNumber` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryLogicalProcessorRelationship` | ok | N | N | N | N | ok | ok | ? | ? | ? | ? |
| `KeQueryMaximumGroupCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryMaximumProcessorCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryMaximumProcessorCountEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryNodeActiveAffinity` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryNodeMaximumProcessorCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeQueryUnbiasedInterruptTime` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `KeRegisterBugCheckReasonCallback` | O (FALSE, nothing kept) | O (registration kept, never called) | O (registration kept, never called) | O (registration kept, never called) | O (registration kept, never called) | N | N | N | ok | ok | ok |
| `KeRegisterProcessorChangeCallback` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `KeReleaseGuardedMutex` | O | O | O | O | O | O | O | ? | ? | ok | ok |
| `KeReleaseGuardedMutexUnsafe` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ok | ok |
| `KeRevertToUserAffinityThreadEx` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? |
| `KeRevertToUserGroupAffinityThread` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? |
| `KeSetCoalescableTimer` | O | O | O | O | ok | O | O | ? | ? | ? | ? |
| `KeSetSystemAffinityThreadEx` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? |
| `KeSetSystemGroupAffinityThread` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? |
| `KeSetTargetProcessorDpcEx` | ok | O | O | ok | ok | ok | ok | ? | ? | ? | ? |
| `KeTryToAcquireGuardedMutex` | O | O | O | O | O | O | O | ? | ? | ok | ok |
| `MmAllocateContiguousMemorySpecifyCacheNode` | O | O | O | O | O | O | O | ? | ? | ? | ? |
| `MmAllocatePagesForMdlEx` | O | O | O | O | O | O | O | O | O | ok | ok |
| `MmBadPointer` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `MmIsDriverVerifyingByAddress` | ok | ok | ok | ok | ok | ok | ok | N | N | N | N |
| `MmIsIoSpaceActive` | O | O | O | O | O | O | O | ? | ? | ok | ok |
| `ObDereferenceObjectDeferDelete` | ok | ok | ok | ok | ok | N | N | N | N | N | N |
| `PcwCloseInstance` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `PcwCreateInstance` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `PcwRegister` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `PcwUnregister` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `PoClearPowerRequest` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `PoCreatePowerRequest` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `PoDeletePowerRequest` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `PoEndDeviceBusy` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `PoGetSystemWake` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `PoQueryWatchdogTime` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `PoRegisterPowerSettingCallback` | O | ok | ok | ok | O | O | O | ? | ? | ? | ? |
| `PoSetDeviceBusyEx` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `PoSetPowerRequest` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `PoSetSystemWake` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `PoStartDeviceBusy` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? |
| `PoUnregisterPowerSettingCallback` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? |
| `PsGetVersion` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `PsWrapApcWow64Thread` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlCmDecodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `RtlCmEncodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `RtlCompareUnicodeStrings` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlDowncaseUnicodeChar` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlFindClosestEncodableLength` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlGetEnabledExtendedFeatures` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlGetVersion` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `RtlIoDecodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `RtlIoEncodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `RtlIsNtDdiVersionAvailable` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `RtlIsServicePackVersionInstalled` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `RtlNumberOfSetBitsUlongPtr` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlQueryRegistryValuesEx` | O | O | O | O | O | O | O | O | O | O | O |
| `RtlRandomEx` | O | O | O | O | O | O | O | O | ok | ok | ok |
| `RtlUnicodeToUTF8N` | ? | ok | ok | ok | ok | ? | ? | ? | ? | ? | ? |
| `RtlUTF8ToUnicodeN` | ? | ok | ok | ok | ok | ? | ? | ? | ? | ? | ? |
| `RtlVerifyVersionInfo` | O | ok | ok | ok | ok | O | O | O | O | O | O |
| `memcpy_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `sprintf_s` | O | O | O | O | O | O | O | O | O | O | O |
| `sscanf_s` | O | O | O | O | O | O | O | O | O | O | O |
| `strcat_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `strcpy_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `strncpy_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `strnlen` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `ZwDeviceIoControlFile` | O (refuses) | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |

### Additional WDM 6.00 fallback behavior

The WDM 6.00 option supplies these forms under record 0083 section 11. Adopted drivers use the system export where present.

| Name | Where the fallback differs |
| --- | --- |
| `FirstEntrySList` | Reads the first entry from the native header on x86 and AMD64. As on Windows, this does not pin the entry against concurrent removal. |
| `RtlNumberOfSetBitsUlongPtr` | Counts every bit in a pointer-width value, as on Windows. |
| `RtlCmDecodeMemIoResource` | Decodes port, memory and scaled-memory descriptors. An unrelated descriptor type returns zero and leaves the output address alone. |
| `RtlCmEncodeMemIoResource` | Leaves the descriptor unchanged on failure. Windows 7 can update its start or flags before rejecting a memory length. Encoding only describes a range. |
| `RtlFindClosestEncodableLength` | Rounds up to a representable length. Returns failure and zero above the largest encodable length. |
| `RtlIoDecodeMemIoResource` | Decodes port, memory and scaled-memory descriptors. An unrelated descriptor type returns zero and leaves the output fields alone. |
| `RtlIoEncodeMemIoResource` | Leaves the descriptor unchanged on failure. Windows 7 can update its endpoints or flags before rejecting an invalid memory length or alignment. |
| `RtlGetEnabledExtendedFeatures` | Reports no enabled XSTATE features on the legacy backends, even if the CPU supports XSAVE. |
| `PoQueryWatchdogTime` | Returns FALSE and leaves the remaining time alone. The fallback cannot query a per-device power watchdog deadline. |
| `KeQueryDpcWatchdogInformation` | Returns STATUS_UNSUCCESSFUL at every level and leaves the output alone: the system has no DPC watchdog, and Windows 7 fails the same way when it has no watchdog data for the processor. |
| `KdChangeOption` | Returns STATUS_DEBUGGER_INACTIVE and leaves output buffers alone. The fallback cannot change debugger options. On NT 3.1 to 4.0 the host supplies it at every WDM level; with a kernel debugger on, it checks and keeps the one option there is, as Windows does (record 0218). |
| `PsWrapApcWow64Thread` | Returns success without changing either pointer on x86, as on Windows 7 x86. The AMD64 fallback returns STATUS_NOT_SUPPORTED if the native WOW64 export is unavailable. |
| `IoCheckShareAccessEx` | Applies the write-permission adjustment before the legacy sharing check. It has no Windows 7 file-object-extension exemption from share checks. |
| `IoSetShareAccessEx` | Applies the write-permission adjustment before setting the legacy sharing counters. It has no Windows 7 file-object-extension exemption from tracking. |
| `ExInitializeRundownProtectionCacheAware` | Initializes one pointer-sized rundown reference, shared by all processors. A short buffer is left alone. On NT 3.1 to 4.0 the host has the whole family (record [0218](../design/0218-small-wdm-600-names-nt.md)). It stays incomplete on Windows 95, the 98 family, 2000 and XP x86: no route supplies `ExAcquireRundownProtectionCacheAware`, `ExReleaseRundownProtectionCacheAware` or `ExWaitForRundownProtectionReleaseCacheAware` there, so a driver that imports them still cannot load. |
| `ExSizeOfRundownProtectionCacheAware` | Returns the size of that one rundown reference. The target systems export the native cache-aware family as a whole or lack it entirely, so native operations always use the system's size and initializer. |
| `IoReportInterruptActive` | Returns without changing the interrupt. The fallback has no consumer for activity reporting. |
| `IoReportInterruptInactive` | Returns without changing the interrupt. The fallback cannot tell the native interrupt manager to stop treating it as active. |
| `RtlQueryRegistryValuesEx` | Runs at PASSIVE_LEVEL only (STATUS_INVALID_DEVICE_STATE otherwise) and refuses a NULL table with STATUS_INVALID_PARAMETER. Forwards ordinary tables to the legacy registry query. A table that requests `RTL_QUERY_REGISTRY_TYPECHECK` fails with STATUS_NOT_SUPPORTED before querying registry values or invoking callbacks. |
| `MmIsDriverVerifyingByAddress` | Windows 95, the 98 family and NT 3.1 to 4.0 (`WDMHOST.SYS`, record 0083 section 12) return 0, which is exact because they have no Driver Verifier. RDC WinWDM withholds the name on the NT 5.x systems: their public verifier queries cannot identify the verification state of an arbitrary code address. |
| `KeRegisterProcessorChangeCallback` | With `KE_PROCESSOR_CHANGE_ADD_EXISTING`, delivers all starts before completions over the active NT processor mask or processor 0 on Windows 9x. A start failure stops enumeration and reports its status to the earlier successful starts. As in Windows 7, the handle reports successful registration independently of callback status. These hosts have no CPU hot-add, so callbacks occur only during registration. |
| `KeDeregisterProcessorChangeCallback` | Releases the registration handle and ignores a NULL one. The fallback has no later notifications to drain. |
| `KeIpiGenericCall` | Windows 95 and the 98 family only: runs the worker once at x86 IPI_LEVEL with interrupts masked and returns its result, which is exact on one processor. Returns 0 without calling it when already at IPI_LEVEL or above. Windows 2000 and XP x86 do not get the name: an SMP kernel needs a real IPI. |
| `IoRegisterContainerNotification` | Windows 95, the 98 family and NT 3.1 to 4.0: checks the class, the size and the I/O object as Windows 7 does and keeps one registration per object at PASSIVE_LEVEL. These systems have no sessions, so the callback is never called. |
| `IoUnregisterContainerNotification` | Windows 95, the 98 family and NT 3.1 to 4.0: removes the registration and releases its object reference, through DISPATCH_LEVEL. |
| `IoGetContainerInformation` | Windows 95, the 98 family and NT 3.1 to 4.0: after the class and buffer-size checks returns STATUS_INVALID_PARAMETER_2, as there is no session to describe. |

On legacy NT, the exclusive and shared resource acquires enter a critical
region before taking the Lite resource. NT 3.1 requires the verified pair
of record 0097. The return is NULL where the kernel lacks a Win32 thread
accessor; Windows tells drivers to ignore the value. The third form,
`ExEnterCriticalRegionAndAcquireSharedWaitForExclusive`, does the same
around its own acquire (record 0218). `ExReleaseResourceAndLeaveCriticalRegion` uses the same gate
as the acquires. It releases the Lite resource before leaving the region.
On 95 and the 98 family, the 6.00 release shares the acquires' gate and
drops one hold of the current thread before leaving the region. A NULL
resource or an unmatched hold leaves the region unchanged.
`ExSetResourceOwnerPointerEx` transfers the tagged owner on NT 3.1 and
4.0. The legacy setter cannot preserve thread-owner priority boosts.
NT 3.50 and 3.51 lack a setter for their native resources.

The cache-aware rundown forms use one pointer-sized counter, shared
across processors.
`MmAllocateContiguousMemorySpecifyCacheNode` uses the single node and
the existing legacy cache allocator through APC_LEVEL. Cache modes
that allocator cannot establish safely fail. `MmIsIoSpaceActive` sees
active physical pages mapped through the hosted I/O mapping pair
with 6.00 selected. It cannot see native mappings.

The share-access Ex functions honor the write-permission input and use
the caller's synchronization for the share record. On NT 3.1 to 4.0 no
open can ask to bypass share checking, so nothing is missing there
(record 0218).

### Names that cannot be exact on NT 3.1 to 4.0

The reason is in the system, so a later version of RDC WinWDM cannot change these. "The system" is Windows NT 3.1 to 4.0 unless the row names some of them. [Design record 0192](../design/0192-wdm-600-names-in-use-nt.md) lists the names that can still become exact.

| Names | Why |
| --- | --- |
| `KeEnterGuardedRegion`, `KeLeaveGuardedRegion` | A thread has no way to hold off special kernel APCs other than raising the IRQL. Not provided. |
| `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex`, `KeTryToAcquireGuardedMutex` | For the same reason the holder runs at `APC_LEVEL` instead of its own IRQL. Mutual exclusion is exact. |
| `KeSetSystemAffinityThreadEx`, `KeRevertToUserAffinityThreadEx`, `KeSetSystemGroupAffinityThread`, `KeRevertToUserGroupAffinityThread` | With several processors, no system routine reads the mask a thread already has. Exact on one processor and for System threads on NT 4.0. |
| `KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback` | The system's crash dump has no place for a driver's data. Registrations are kept and never called. |
| `KeExpandKernelStackAndCallout` | A thread's kernel stack cannot be enlarged or replaced. The call fails when the present stack is too small. |
| `DbgSetDebugPrintCallback` | The system does not pass on its own debug output. The callback sees that of hosted drivers. |
| `MmIsIoSpaceActive` | The system gives no list of its mappings. Mappings made through the host are seen. |
| `KeRegisterNmiCallback`, `KeDeregisterNmiCallback` | The system handles a non-maskable interrupt itself and calls no driver. Not provided. |
| `CmRegisterCallback`, `CmUnRegisterCallback`, `CmRegisterCallbackEx`, `CmGetCallbackVersion`, `CmSetCallbackObjectContext`, `CmCallbackGetKeyObjectID`, `CmGetBoundTransaction` | Registry notifications came with Windows XP. The first two see the registry calls of hosted drivers; the others are not provided. |
| `ObRegisterCallbacks`, `ObUnRegisterCallbacks`, `ObGetFilterVersion` | The system calls no driver when a handle is made. Not provided. |
| `IoAllocateSfioStreamIdentifier`, `IoGetSfioStreamIdentifier`, `IoFreeSfioStreamIdentifier` | The system has no scheduled file I/O. Not provided. |
| `IoReplacePartitionUnit` | The system cannot replace hardware while it runs. Not provided. |
| `SeReportSecurityEvent` | The system gives a driver no way to write to the security log. Not provided. |
| The 95 names of the transaction manager and the transacted registry (`TmXxx`, `ZwCreateTransaction`, `ZwCreateKeyTransacted` and others) | The transaction manager came with Windows Vista. Not provided. |
| `KeSetTargetProcessorDpc`, `KeSetTargetProcessorDpcEx` on NT 3.1 and 3.5 with several processors | The system cannot send a DPC to a chosen processor. |
| `KeSetImportanceDpc` on NT 3.1 and 3.5 | The system's DPC queue has no order of importance. The call does nothing. |
| `KeSetTimerEx`, periodic, on NT 3.1 to 3.51 | The system has no periodic timers. The host sets the timer again from a DPC, so a late DPC can lose a tick. |
| `KeRegisterBugCheckCallback`, `KeDeregisterBugCheckCallback` on NT 3.1 | The system calls no driver at a bug check. |
| `IoSetThreadHardErrorMode` on NT 3.1 to 3.51 | The system offers no routine for the thread's setting. Not provided. |
| `IoGetDeviceToVerify` on NT 3.1 | The system offers no routine for the thread's device to verify. Not provided. |
| `ObGetObjectSecurity`, `ObReleaseObjectSecurity` on NT 3.1 to 3.51 | The caller gets a copy of the descriptor, not the object's own. |
| `MmMapViewInSystemSpace`, `MmMapViewInSessionSpace`, `MmSecureVirtualMemory` and their partners on NT 3.1 and 3.5 | The memory manager has no such facility. Not provided. |
| `MmMapUserAddressesToPage` | The memory manager has no such facility. Not provided. |
| `KdEnableDebugger`, `KdDisableDebugger` | The system cannot turn its debugger on or off while it runs. |
| Write-combined memory (`MmAllocateContiguousMemorySpecifyCache` and its partners) | The system maps memory cached or uncached only. |

## KMDF 1.9 and 1.11

rdc-winwdm's own framework is Microsoft's Windows Driver Frameworks source (commit `d9c6040`), built here as `WDF01000.SYS` with its own loader `WDFLDR.SYS`, reporting 1.11 and serving KMDF 1.9 and 1.11 clients (design record [0101](../design/0101-own-kmdf-framework.md)). It serves the full KMDF 1.9 and 1.11 function tables, 396 and 432 entries; drivers built for KMDF 1.13 or later are refused. Its WDF functions are Microsoft's own code, so the records state its differences by area, not by WDF function; the table follows them. On Windows NT, 2000, XP and Server 2003 another route runs Microsoft's own 1.9 or 1.11 files laid from the user's coinstaller; Windows 95, 98 and Me run KMDF drivers on the own framework only ([0180](../design/0180-microsoft-kmdf-pair-ends-on-9x.md)) (records [0071](../design/0071-kmdf-on-windows-2000.md), [0084](../design/0084-kmdf-on-windows-9x.md), [0086](../design/0086-nt-wdm600-and-kmdf.md) section 5, [0099](../design/0099-kmdf-111-adopted-framework.md)); the kernel names either framework calls are those of the WDM 6.00 table above.

| Area | 95 | NT 3.1 to 3.51 | NT 4.0 | 98 FE, SE, Me | 2000 | XP, 2003 | XP x64, 2003 x64 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Version: `WdfDriverIsVersionAvailable` answers KMDF 1.11 available where Microsoft's KMDF 1.9 says not; `WdfDriverRetrieveVersionString` gives 96 bytes where Microsoft's KMDF 1.11 gives 90 | A | A | A | A | A | A | A | 0101 section 12, item 5; [kmdf-conformance-reference](../testing/kmdf-conformance-reference.md) section 7 |
| Clients above KMDF 1.11: refused by the loader with `STATUS_OBJECT_TYPE_MISMATCH` before the library sees them | N | N | N | N | N | N | N | 0101 section 7, item 1 |
| Class extension libraries: the kit ships none, so a class bind answers `STATUS_INSUFFICIENT_RESOURCES`, the status Microsoft's loader gave in the reference reading | N | N | N | N | N | N | N | 0101 section 9; kmdf-conformance-reference section 4 |
| WPP tracing: nothing is emitted where the system exports neither `WmiTraceMessage` nor `WmiTraceMessageVa`; the in-flight recorder still records. Manifest events (`EtwRegister`) are absent below Vista | ? | ? | ? | ? | ? | ? | ? | 0101 section 8, "Tracing by target" |
| `WdfDpcCancel` with `Wait`: the port flushes after a TRUE from `KeRemoveQueueDpc`, which Microsoft's file does not | ok | ok | ok | ok | ok | ok | ok | 0101 section 8, "A waiting DPC cancel" |
| USB: the default maximum transfer size of a pipe the framework opens is 16 KiB in the 98-family build (2000 DDK value `PAGE_SIZE`, WDK 7.1 value `0xffffffff`) | - | - | - | A | - | - | - | 0101 section 8, "USB transfer limits" |
| Kernel names beneath (the WDM 6.00 table above): `KeSetTargetProcessorDpc` only while one processor is active, `IoRegisterLastChanceShutdownNotification` delivered with the other shutdown notifications, `ZwQuerySystemInformation` class 11 listing hosted images only (NT 3.1 to 3.51) | - | A | A | ? | ? | ? | ? | 0086 section 5.1; [kmdf-nt-audit](../testing/kmdf-nt-audit.md) |
| `RtlCaptureStackBackTrace` for any verified KMDF library (the own library, or Microsoft's hash-verified one): returns zero frames and clears the optional hash when no native provider exists | A | A on NT 3.1 and 3.50; ok on NT 3.51 (native) | ok (native) | A | ok (native) | ok (native) | ok (native) | 0101 section 9, 0123 section 3.4 |
| Hosted `KeInitializeMutex` / `KeReleaseMutex` for the verified own loader on NT 3.1: an initially signalled synchronization event serializes callers. It has no recursive acquisition and leaves normal kernel APCs enabled while held. | - | A on NT 3.1 only | - | - | - | - | - | 0101 section 9 |
| The own route itself: where DESKTOP Setup offers the own pair | ? | - (manual WKWDFX install) | ok | ok on versions 4.10.1998, 4.10.2222 and 4.90.3000 | ok | ok | ? | 0101 status and section 9; 0146 and 0179 |

`A` here is a difference a client can see from Microsoft's framework of the same version; `N` a client or bind that is refused; `ok` the same as Microsoft's; `-` not applicable. On NT 3.1 to 3.51 the own-framework rows apply when WDMHOST captures the configured own route (record 0101, section 9). With no route control key or a successful capture of another route, WDMHOST uses the existing Microsoft path (record 0086, section 5). Records [0123](../design/0123-windows-95-own-kmdf-route.md) (Windows 95) and [0146](../design/0146-setup-own-kmdf-98-cold-payload.md) (98 family) carry the own route on 9x. Which individual WDF functions differ on a system was read only by the conformance client on XP SP3 and Vista SP2 (447 of 449 lines equal to Microsoft's, the two differences in the first row); no per-function table exists for the other systems.

## AVStream and Kernel Streaming

| Feature | 95 | NT 3.1 to 4.0 | 98 FE | 98 SE, Me | 2000 |
| --- | --- | --- | --- | --- | --- |
| AVStream capture | N: the release gateway provides bounded system-memory video capture, but the retail and OSR2 release packages are not yet read in a guest (a WAIT timed out before exit cleanup in the earlier readings, so the blocked-call unwind is owed); the QA image has the operations | L: selected XP minidrivers (the first target is the XP SP3 `usbvideo.sys`). Hosted USB capture requires the owning controller; speed, frame time and isochronous transfers use its bus interface and URB completions. IEEE 1394 and AV/C drivers are refused by name. NT 3.1 and 3.50 still need capture readings | L: explicit adoption uses the private provider for all 35 camera KS imports and uses the system USB stack | L: release adoption uses one private KS provider and queue, with system USB transport. The private user-buffer mapping, detach and issuing-thread cancellation need guest readings. A foreign native queue has no owner rundown interface. The 98-family mapper accepts the application shared arena after probing and retains the MDL until any alias teardown retry succeeds. The AVStream probe passed in a guest on 98 SE and Me | L: adopted drivers bind a coherent native or private KS group. IKsControl requires an owned KS peer and sufficient access on the supplied pin handle. Foreign peer identity and the native control interface are unavailable. Native factory and private object pointers cannot be used interchangeably. Mixed pin control needs a guest reading. The private group's `KsCreatePin` refuses `KSDATAFORMAT_ATTRIBUTES`, and `KsTopologyPropertyHandler` does not resolve `KSPROPERTY_TOPOLOGY_NAME`. A reading passed on 2000 RTM; on SP3 and SP4 `WKW120A.SYS` did not load, and the cause is not yet determined |

Records: [AVStream capture drivers](avstream.md), [design record 0050](../design/0050-avstream.md) and [design record 0053](../design/0053-gateway-stream-pins.md).

Kernel Streaming limits, host-tested; Windows XP SP3 runtime and guest results are still owed unless a line says otherwise:

- Legacy pin helpers (95 and NT 3.1 to 4.0): a serialized attributed connect request is carried. Ordinary data-range intersection matches the three format GUIDs against each factory range, with wildcards on either side, and calls the legacy callback with the caller's range for each matching pair; `STATUS_NO_MATCH` continues the search, including another matching factory range for the same caller range. A nonzero range count with no factory table is refused locally (Windows XP SP3 dereferences the driver's table). With no specifier a bare result is returned directly when the major format and subtype are concrete GUIDs. Required range attributes and attributed range enumeration still need KS attribute negotiation, which the fallback lacks. The constrained range list uses the ordinary ranges when its count is zero, as Windows XP SP3 does, but lacks attributed range enumeration and full list sizing.
- Pin and topology names: the localized name properties preserve the failure of the registry open and query: `STATUS_OBJECT_NAME_NOT_FOUND` for a missing key or value, `STATUS_OBJECT_PATH_NOT_FOUND` for an absent parent path, `STATUS_NOT_FOUND` for a descriptor with no name GUID or fallback. A zero-length output returns the stored byte count with `STATUS_BUFFER_OVERFLOW`, a smaller nonzero buffer returns `STATUS_BUFFER_TOO_SMALL`, and empty or invalid data is refused locally. On 95 the ANSI registry bridge limits names to strings the system code page represents and can supply missing terminators. The early NT registry handle policy stays, because those kernels lack `OBJ_KERNEL_HANDLE`.
- Event add publishes to the owning private AVStream list at the call. Basic and standard file queries try Fast I/O before the query IRP.
- `KsReadFile`, `KsWriteFile` and `KsSynchronousIoControlDevice`, on hosted NT 3.1 to 4.0 and in the standalone `KS.SYS`, follow the Windows XP SP3 KS dispatch and wait sequences. Completion, file offsets and accounting belong to the NT kernel and file system. NT 3.1 predates the I/O completion object and cannot post completion-port packets for reads and writes; NT 3.1 has narrower per-process operation counters than Windows XP, and NT 3.5, 3.51 and 4.0 have no per-process I/O counters; the native facilities are used as available. Previous-mode and probe checks use the early NT names (`KeGetPreviousMode`, a range-checking fallback for `ProbeForRead` where the export is missing). The standalone write probe follows the documented `ProbeForRead` range and alignment contract without touching pages, with the NT 3.x user limit of 0x7fff0000 and the optional `MmUserProbeAddress` export on NT 4.0 for 4GT ranges. No guest reading was taken.
- On 95 the same three calls follow the Windows XP SP3 sequences for hosted calls: builder-owned file IRPs publish status, signal the caller and file events as applicable, release their references and free the IRP, even with no caller event. 95 has no completion-port object and no per-process accounting: the port context is forwarded in the IRP, but no completion packet is posted and no NT statistics are kept. The I/O control has no completion-port contract and uses its own synchronous event. All three keep the VMM direct-I/O builders' nonpaged-buffer requirement: their MDLs are built with `MmBuildMdlForNonPagedPool`, without the NT builder's pageable-buffer locking and process context. No 95 guest reading was taken.
- Windows 98 First Edition, Second Edition and Me: the 31 KS imports of the private AVStream provider now get a native address probe. A definite missing import triggers a whole-group private retry; a load or lookup failure that does not establish absence still refuses the bind. The private binding needs `KsInitializeDriver` and every KS import. On Windows 2000 RTM, SP1, SP3 and SP4, outside Safe Mode, the five existing helpers `KsCreatePin`, `KsValidateConnectRequest`, `KsPinDataIntersection`, `KsPinPropertyHandler` and `KsTopologyPropertyHandler` can also be selected through the same private group, as on the 98 family. This is binding coverage; the API bodies keep their limited classification, and XP SP3 behaviour and native presence on the 98 family were not read in guests.
- 98 family pin connect: when the 9x mapper is active, `KsValidateConnectRequest` accepts the four-byte pointer tail seen on 98 SE and the inline tail seen on Me, and the caller's private arena is read through the alias mapper (with probing suppressed, shared and system addresses are read under SEH). The captured block includes any aligned format attributes and stays subject to the bounded capture and validation. `KsCreatePin` emits the pointer form when that mapper is active, on Me too, because the bridge does not tell 98 FE and SE from Me; without a mapper both helpers keep the inline form, and Windows 2000 and later and the host keep the inline form. The Windows 98 capture readings ([AVStream step 6 readings](../testing/avstream-step-6.md#readings-on-the-final-images)) connected through the mapper, first edition and Second Edition by the pointer tail (`wwx-ndisks-b98-98se-r6`, `wwx-ndisks-b98-98fe-r6`, `wwx-ndisks-b98-98se-r7`) and Me by the inline one (`wwx-ndisks-b98-me-r6`, `wwx-ndisks-b98-me-r7`); the kit's own `KsCreatePin` pointer form is host-tested only.
- Private AVStream pins keep the filter file referenced until pin close, as Windows XP SP3 does, so NTKERN delivers the filter cleanup before pin teardown and defers the filter close until the pin releases its reference. The host tests model process exit after a pending read is cancelled, and Windows 98 first edition, Second Edition and Me guest readings show that close order at process exit ([AVStream step 6 readings](../testing/avstream-step-6.md)).
- 95 generic pin gateway: the filter and the pin use separate WDMKIT handles. `WK_GATE_BINDING` supplies the filter token and `WK_GATE_OPEN_RELATIVE` creates the pin with a counted binary name; the pin handle accepts the stream controls of [design record 0029](../design/0029-vmm-win32-gateway.md) section 3.12. This is a gateway transport and adds no KS, kernel or HAL export; the kernel `KsCreatePin` classification is unchanged. The host tests cover the transport; 95 guest and XP SP3 equivalence are unverified. The AVStream capture row above describes the separate video protocol of design record 0053.

## Not determined

- Windows 95 RTM and OSR2 are one column: the records and the inventory carry the same entry for both, and no record separates them for these names.
- What `HalDispatchTable` provides beyond being a retained partial data export is not determined here.
- Which of the `P` names are in fact exact is open until each is checked against Windows XP (step 13 checkpoint).
- WDM 6.00 on Windows 2000, XP and Server 2003: the forms the adoption stub supplies (its NT backend `src/w120/wk600nt.c` and the portable 6.00 table) are read by the probe `WKW69T.SYS` with no failure (record 0088, section 5.1), but no record classifies each as exact or approximate on those systems; those cells are `?`. A name a system's kit catalog holds is taken as the system's own (`ok`), the catalogs being the kit's view of the exports and not the systems' own export tables (record 0088, section 2).
- WDM 6.00 on 95 and the 98 family: `ExDeleteLookasideListEx`, `ExFlushLookasideListEx`, `RtlUTF8ToUnicodeN` and `RtlUnicodeToUTF8N` are supplied but are not in the approximation table of the 9x forms.
- `KeAreApcsDisabled` on NT 3.1: `A` in the 1.20 table stands for three identified kernels, on which it is exact at every level (records 0086, section 3.6, and 0194).
- WDM 6.00 on Windows 2000: whether the 2000 stub (`WKW120L.SYS` with `WKW120.SYS`) gives `IoRequestDeviceEjectEx`, which the shared name list does not hold.
- WDM 6.00 on XP x64 and Server 2003 x64: the column is the stub's x64 build read in record 0088, section 5.1; the README and the reported-level table of [Highest WDM level](maximum-level.md) are the user's guide to which of these systems Setup offers the level on.
- KMDF: whether Setup offers the own route on Windows 95, the 98 family, XP x64 and Server 2003 x64 in v1.3; whether WPP tracing emits on Windows 2000 to Server 2003; how the kernel names beneath the framework differ on the 98 family and the adopted systems. No per-function comparison of the own framework with Microsoft's exists but on XP SP3 and Vista SP2.

## Summary by area

The first table summarises WDM 1.20 and AVStream. The second covers WDM 6.00 and KMDF.

- Names RDC WinWDM provides exactly are not counted. Nor are names whose binding the records class as the system's own.
- For the WDM areas the full list, one name a line with the record behind it, is on this page.
- The AVStream rows summarise the cases this page tabulates.

Legend:

- `A`: approximate and bound by default; the contract is narrower than Windows XP's.
- `P`: bound by default, its XP behaviour not yet checked.
- `O`: approximate and bound only when the approximate WDM 1.20 option is on.
- `N`: not provided; a driver that imports the name is not loaded.
- `-`: none of the above. A letter with no number describes the whole feature; `L` is limited and `?` is not determined.
- `95` is Windows 95 RTM and OSR2. `98 SE, Me` is Windows 98 Second Edition and Me.
- `2000` is Windows 2000 RTM, SP1, SP3 and SP4. A driver adopted with `HOSTCTL wdm120 adopt`.
- The records give each pair or group the same entry.
- Setup offers the approximate option on 98 SE and Me, so their `O` cells describe what the option binds.

| API area | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | What the approximation does |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Time-zone conversion (2) | O2 | - | - | - | - | O2 | - | 95: the time is returned unchanged (the clock is already local time); 98 SE, Me: a bias read once at start. `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime` |
| Executive resources, fast mutexes, S-lists (10) | - | A6 P1 | P1 N2 | P1 N1 | P1 | O4 N1 P1 | - | 98 SE, Me: `ExAcquireSharedStarveExclusive` over the plain shared acquire (can deadlock), `ExAcquireSharedWaitForExclusive` refused, owner pointer ignored; `ExTryToAcquireFastMutex` has a detector-qualified supplement form. NT 3.1: the host's Lite resources wait without owner priority boost, timeout or deadlock report, and wake without the waiter boost. NT: `ExInterlockedFlushSList` not yet checked against XP |
| IRQL, DPC and spin locks (9) | A1 P6 | A5 P1 O1 | A5 P1 O1 | A4 P1 | A4 P1 | O6 N2 | N5 | queued spin locks are plain locks or a uniprocessor form on NT, the supplement's uniprocessor form on 98 SE, Me, not provided on 2000; `KeAcquireInterruptSpinLock` masks all interrupts on 98 SE, Me; `KeFlushQueuedDpcs` is on by default on 95 and qualified NT hosts |
| Threads, processors, events, stack bounds (13) | A3 P3 | A2 P3 N1 | A2 P3 | A2 P2 | A1 P1 | A1 P1 O5 N5 | O2 | `KeQueryRuntimeThread` answers 0 on 98 SE, Me and 2000, works only on identified NT 3.5, 3.51 and 4.0 kernels; `KeAreApcsDisabled` answers by IRQL on 98 SE, Me, 2000; `IoGetStackLimits` gives one page on 98 SE, Me; `KeReadStateEvent` polls and re-sets the event (98 SE, Me); `IoCreateNotificationEvent` gives a handle valid only in the calling process (NT 3.1 to 3.51); `KeReadStateMutex` not provided on 98 SE, Me |
| Bug check callbacks (4) | N2 | A2 N2 | N2 | N2 | N2 | O2 N2 | N2 | `KeRegisterBugCheckCallback` takes the routine and never calls it (98 SE, Me, NT 3.1); `KeDeregisterBugCheckCallback` only clears it or returns success; the two reason-callback names are not provided anywhere |
| Registry and registry callbacks (11) | A8 | A4 | A4 | A4 | A4 | A1 O5 | O2 | `CmRegisterCallback`, `CmUnRegisterCallback` see only the host's own registry calls on 95 and NT, and never call back on 98 SE, Me, 2000; `RtlWriteRegistryValue`, `RtlDeleteRegistryValue` partial on NT; `ZwFlushKey` answers success on 98 SE, Me |
| Files and symbolic links (4) | A1 O1 | A1 | - | - | - | O3 | - | `ZwSetInformationFile` refuses end of file and allocation on 95 and, on NT 3.1, rename and link; on 98 SE, Me it is not supported; symbolic-link opens find no link on 98 SE, Me |
| Disks and partitions (13) | N13 | N11 | N11 | N11 | N11 | N13 | N8 | partition-table, disk-signature and volume-name names, mostly not provided on every host (no verified provider) |
| Hard errors and device verify (5) | A1 P3 N1 | N2 | N1 | N1 | - | N5 | - | Per-thread hard-error mode and verify state on 95. The informational diagnostic returns FALSE for delivery. |
| WMI and event tracing (14) | - | - | - | - | - | N11 | O14 | the eleven `IoWMI` consumer names find no data block (2000) and are not provided on 98 SE, Me; `WmiTraceMessage`, `WmiTraceMessageVa`, `WmiQueryTraceInformation` log nothing (2000) |
| Driver Verifier, error log, StartIo attributes (4) | - | - | - | - | - | O2 | O2 | `MmIsVerifierEnabled` says no verifier and `MmAddVerifierThunks` is not supported (2000); on 98 SE, Me `IoFreeErrorLogEntry` frees nothing and `IoSetStartIoAttributes` is ignored |
| Power (2) | A1 | A1 | A1 | A1 | A1 | O2 | O1 | `PoRequestShutdownEvent` gives an event that is never set (98 SE, Me, 2000); `PoSetSystemState` does not tell the power policy (98 SE, Me) |
| Resources, detection and reinitialization (13) | A1 P1 O2 N6 | A5 P1 O3 N1 | A5 P1 O1 N1 | A5 P1 O1 N1 | A5 P1 O1 N1 | O1 N9 | N4 | resource-assignment, detection and boot-reinitialization names mostly not provided on 95, NT 3.1 to 4.0 (in part) and 98 SE, Me; `IoReportResourceUsage` through host wrappers on NT |
| HAL bus data and interrupt vectors (8) | A4 P2 N1 | P2 N1 | P2 N1 | A1 P2 | A1 P2 | O1 N1 | A1 | 95 keeps PCI mechanism 1 and legacy forms; `HalGetBusDataByOffset` not provided on 98 SE, Me; `HalDispatchTable` and `HalMakeBeep` mostly not provided |
| DMA adapters and controller objects (12) | A7 O1 | N1 | - | - | - | N1 | - | 95 keeps seven legacy DMA names (no cache policy) |
| Memory: allocation, MDLs, mappings, sections (25) | A16 P1 O1 N5 | A5 P1 N7 | A5 P1 N7 | A7 N1 | A6 N1 | A1 P1 O7 N12 | A2 O6 | reserved mappings (`MmAllocateMappingAddress` and its three partners) are made only when the driver maps, can fail and are cached only; on NT `MmAdvanceMdl` keeps the pages passed locked; on 95 the SpecifyCache pair returns cached pages only; sections, views and video mapping not provided |
| Security (7) | P2 O1 N2 | P1 O2 | P1 O2 | A2 P1 | P1 | A2 O1 | - | The portable validators check the SIDs of ACE types 0 to 8, as XP does, and present, non-NULL ACLs. WINWDM.386 checks readable pages when its guard is unavailable, and the NT relative fallback catches faults. The 98 SE and Me supplement requires readable descriptors. |
| Version, identity, kernel data, name lookup (15) | A6 N2 | A1 O2 N4 | A1 O2 N3 | A1 O2 N3 | O2 N1 | A2 N3 | O2 | `RtlGetVersion`, `RtlVerifyVersionInfo` only with the option and on NT 3.1 to 4.0 and 2000; hosted process and thread forms on 95; ID names not provided on NT 3.1 to 3.51 and 98 SE, Me |
| Strings, arithmetic, range lists (9) | A1 P1 O5 | - | - | - | - | A1 O7 P1 | - | `RtlLargeIntegerDivide` is available with 95 structured exceptions and through the detector-qualified provider on 98 SE and Me. RDC WinWDM supplies the eleven range-list names on 95, NT 3.1 to 4.0 and the 98 family, exact (not counted here; each read in a guest against XP SP3, on 95 with the rewritten 95 provider in `rangecr2-rng-rtm-a1` and `rangecr2-rng-osr2-a1`); `RtlMergeRangeLists` is not provided on those systems and is not counted either |
| Debug output and raised exceptions (9) | A1 P2 O3 N3 | A3 P2 | A3 P2 | A3 P2 | A3 P2 | A1 P2 O1 N3 | N2 | `DbgPrintEx` and `vDbgPrintEx` filter component and level on 95, NT 3.1 to 4.0 and 98 SE and Me. The 95 varargs entry binds by default. |
| Timers and UUIDs (5) | P1 O3 | A1 P1 O3 | A1 P1 O3 | A3 P1 O1 | P1 O3 | O3 P1 | - | `ExUuidCreate` allocates local-only version 1 UUIDs with a registry clock sequence on 95, NT 3.1 to 4.0, 98 SE and Me. The private timer family is option-only, with a native notification and one-shot subset available by default on NT 3.51. Periodic `KeSetTimerEx` has a narrower contract on NT 3.1 to 3.51. |
| Names the 98 supplement withholds until a guest reading (0) | - | - | - | - | - | - | - | none: the names once held for questions 502 and 503 are provided on the 98 family |
| AVStream and Kernel Streaming capture | N | L | L | L | L | L | L | limited to selected XP minidrivers; the 95 release images refuse the video operations; 98 SE, Me are a qualification path |

The WDM 6.00 table includes adopted drivers on Windows 2000, XP and Server 2003. See [Not determined](#not-determined) for the cells marked `?` and the WDM 6.00 section for additional fallbacks.

| API area | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 FE | 98 SE, Me | 2000 | XP | 2003 | XP x64, 2003 x64 | What the approximation does |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| WDM 6.00, the Windows 7 level (140) | O74 N2 ?4 | A1 O31 N7 | A1 O26 N8 | A1 O25 N8 | A1 O26 N7 | O75 N7 ?4 | O76 N6 ?4 | O31 N11 ?81 | O30 N10 ?79 | O24 N8 ?64 | O25 N8 ?63 | bound only with WDM 6.00 selected. 95 and the 98 family: guarded regions and mutexes without APC delivery, ETW and power-setting registrations never called, property data from the devnode's registry values, interrupts without MSI. NT: guarded mutexes over fast mutexes (held at `APC_LEVEL`), guarded regions refused by name, no I/O priority hints, line interrupts only, property data over the registry. Adopted drivers: the version names answer the 6.00 level; the stub's other forms are not yet classified per system |
| KMDF 1.9 and 1.11, own framework (8 areas) | A1 N2 ?2 | A1 N1 | A1 N1 | A1 N1 | A2 N2 ?1 | A2 N2 ?3 | A2 N2 ?3 | A1 N2 ?2 | A1 N2 ?2 | A1 N2 ?2 | A1 N2 ?3 | Microsoft's source built here, reporting 1.11; clients above 1.11 and class extension libraries refused; a 16 KiB default USB transfer size on the 98 family; the kernel names beneath as the WDM 6.00 row |
