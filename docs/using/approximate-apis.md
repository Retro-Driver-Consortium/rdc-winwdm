# Approximate WDM and NDIS names, by Windows release

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page lists, for each Windows release rdc-winwdm runs on or beside, which names RDC WinWDM provides only in part, only under the approximate option, or not at all, at each level it targets: WDM 1.20 (the level of Windows XP) and WDM 6.00 (the level of Windows 7), NDIS 5.1 and NDIS 6.20, and KMDF 1.9 and 1.11. The [summary table by area](#summary-by-area) carries the counts; this page carries every name of the WDM tables and of the NDIS 6.20 names, the records each row rests on, and the NDIS 5.1, KMDF and AVStream cases the records state.

Vista is not supported in v1.3; support comes in a later release ([Known limitations](known-limitations.md)). Its Vista columns describe implementation deferred to that release, not v1.3 support.

## How to read it

The page has four parts: the WDM 1.20 tables (the sections from Volatile registry keys to IoReleaseRemoveLockAndWaitEx), [WDM 6.00](#wdm-600-the-windows-7-level), [NDIS 5.1](#ndis-51) with [NDIS 6.20](#ndis-620-layer-design-record-0085), and [KMDF](#kmdf-19-and-111). Windows XP is the reference of the WDM 1.20 part only; the WDM 6.00 part is read against Windows 7 and adds columns for Windows 2000, XP, Server 2003 and 32-bit Vista, where adopted drivers get the level.

The WDM 1.20 part is the binding inventory of [WDM 1.20 XP step 13](../testing/wdm-120-xp-step13.md) (`docs/testing/wdm-120-surface/xp-step13-bindings.csv`): 614 kernel and HAL names, the 466 of `wdm.lib` and the 148 XP-extra pairs of [design record 0063](../design/0063-wdm-120-xp-standard.md). A name RDC WinWDM provides exactly, or whose binding the records class as the system's own, has no row here. A binding is one of these, and a cell holds one of them:

| Cell | Meaning | Inventory classification |
| --- | --- | --- |
| `ok` | the system's own name, or an RDC WinWDM form that does what Windows XP's does (not counted in the README table) | native-verified, exact |
| `A` | approximate and bound by default: a narrower contract than Windows XP's | default-retained, from a baseline partial (`legacy-partial`) |
| `P` | bound by default; its XP behaviour is not yet checked, so it is not called exact | default-retained, `hosted-pending` |
| `O` | approximate and bound only when the approximate WDM 1.20 option is on; without it an import is refused, and on the 98 family a call by a driver importing it from `WKW120.SYS` directly is refused (record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 8) | option-only |
| `N` | not provided in either mode: a driver that imports the name is not loaded | held |

The columns are the systems of the inventory. `95` is Windows 95 RTM and OSR2: the two profiles carry the same entry for every name. `98 SE, Me` is Windows 98 Second Edition and Me, whose entries agree for every approximate or held name (they differ only in names that are native on one and exact on the other). `2000` is Windows 2000 RTM, SP1, SP3 and SP4, whose entries agree for every name here, and describes only a driver adopted through a loader stub (`HOSTCTL wdm120 adopt` for WDM, `HOSTCTL ndis51 adopt` for NDIS); every other driver on Windows 2000 sees the system's own WDM. Windows 98 First Edition and Windows XP are not columns: First Edition does not need RDC WinWDM and XP is the reference.

The option is the approximate WDM 1.20 option of [Installing RDC WinWDM](install.md) and [The maximum reported level](maximum-level.md). On Windows 98 First Edition, Second Edition and Me, Setup offers the services as an optional, system-wide supplement. The `O` and `N` cells for SE and Me describe that supplement. Both approximate options keep the system's WDM level, 1.00 on either edition of Windows 98 and 1.05 on Me (design record 0042, section 4.2).

Seven cells are corrected against the code where the inventory's one host entry per NT release cannot say it: `KeDeregisterBugCheckCallback` is a partial host form on NT 3.1 (`src/host/hexport.c`, `src/host/hkernel2.c`), `KeQueryRuntimeThread` is not provided on NT 3.1, 3.50 and 3.51 (`src/host/hruntime.h` answers only for three identified kernel images, all NT 4.0), and `KeSetTimerEx` is approximate on NT 3.1, 3.50 and 3.51 for a periodic timer only, synchronization or notification (see Timers and UUIDs).

On FE, SE and Me, `IoReportTargetDeviceChangeAsynchronous` is supplied only with an approximation option, as an approximation: it queues a copy of the notification when the callback is NULL. A non-NULL callback returns `STATUS_NOT_SUPPORTED` because the supplement cannot keep its code loaded. NTKERN does not deliver the custom target event. The import is available with an approximation option, a bound image hold and the native report. FE refuses `IoRequestDeviceEject` because its CONFIGMG has no eject transaction. SE and Me retain the native VOID request, which queues the operation through CONFIGMG. The supplement's `IoRequestDeviceEjectEx` queues a separate worker that invokes CONFIGMG's synchronous operation. [0109](../design/0109-wdm-120-98-family-exact-bindings.md) sections 6.1 and 6.2.

## Volatile registry keys on Windows 95, 98 and Me

`ZwCreateKey` with `REG_OPTION_VOLATILE` creates a key in memory for the
current boot, on Windows 95, 98 and Me alike: their registry has no
volatile keys. Hosted drivers see it through WINWDM's registry calls. Native
programs, including REGEDIT, cannot see these keys (class B). The immediate
parent must exist, every child of a volatile key must also be volatile, and
a volatile create at an existing native key returns `STATUS_OBJECT_NAME_COLLISION`.

Also on Windows 95: `IoGetDmaAdapter` gives bus-master adapters only (no subordinate DMA adapter or 8237 channel programming; slave DMA is refused with NULL); `IoGetCurrentProcess` returns one resident system process object (per-process attachment is class C); `IoInvalidateDeviceState` sets the problem or drives surprise removal or reenumeration for the states Windows 95 can represent and has no native resource rebalance or user-interface update; `IoRegisterDeviceInterface` keeps its link and parameters by device instance, class and reference across restarts, and a node without a device id keeps a session-local identity. [0004](../design/0004-vmm-stage-2.md) section 3.16.

## Time-zone conversion

On 95 both names return the time unchanged: the VMM backend's system time is the CMOS clock, which Windows 95 keeps in local time, so a UTC time from elsewhere is off by the bias. On 98 SE and Me a bias is read once at the supplement's start from `ActiveTimeBias` and the system time is taken as UTC; it is stale after a change of time zone or daylight saving until the next start. NT and 2000 use the system's own names.

Records: 0042 section 3.3 and 4.4; [maximum level](maximum-level.md).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExSystemTimeToLocalTime` | O | ok | ok | ok | ok | O | ok | [0040](../design/0040-wdm-120-remaining-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExLocalTimeToSystemTime` | O | ok | ok | ok | ok | O | ok | [0040](../design/0040-wdm-120-remaining-names.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Executive resources, fast mutexes, S-lists

98 SE, Me: `ExAcquireSharedWaitForExclusive` is not provided in either mode (record 0109: no native resource ownership and waiter insertion under one lock). `ExAcquireSharedStarveExclusive` uses `ExAcquireResourceSharedLite`, so it waits behind an exclusive waiter (a caller holding what that waiter needs can deadlock) and admits a recursive shared acquire; `ExReleaseResourceForThreadLite` releases for the calling thread only; `ExSetResourceOwnerPointer` changes nothing; `ExConvertExclusiveToSharedLite` releases and acquires again, so another thread can take the resource between. On 98 SE and Me the supplement's `ExTryToAcquireFastMutex` raises to `APC_LEVEL`, takes the count from 1 to 0 in one exchange and saves the previous IRQL where the system's `ExReleaseFastMutex` reads it, as Windows XP's HAL does; a held mutex is refused with nothing changed. It is registered only where the system's HAL has no such export (record 0090). NT 3.1: the host's Lite resources (the system has none) grant in the native order, but an acquire that waits does so without a timeout, so it never raises the priority of the owning threads or reports a possible deadlock, and a release wakes an exclusive waiter without a priority boost and ignores a release by a thread that holds nothing instead of stopping with `RESOURCE_NOT_OWNED`. On NT 3.1 to 4.0 `ExInterlockedFlushSList` is the host's: with CMPXCHG8B it detaches the chain in one exchange of the whole header, clearing the depth and keeping the sequence as Windows XP does, and the host's push and pop exchange the whole header too; without CMPXCHG8B the host's push, pop and flush take one lock with interrupts masked. On a multiprocessor without CMPXCHG8B whose kernel has a push or pop of its own, or when the processor count is unknown under the same CPU and kernel conditions, the hosted family is withheld: a private lock cannot join the kernel's caller-locked list operations on another processor (record 0090).

Records: 0042 section 4.4; 0096; step 6.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExAcquireResourceExclusiveLite` | ok | A | ok | ok | ok | ok | ok | [0096](../design/0096-nt31-executive-resources.md) |
| `ExAcquireResourceSharedLite` | ok | A | ok | ok | ok | ok | ok | [0096](../design/0096-nt31-executive-resources.md) |
| `ExAcquireSharedStarveExclusive` | ok | A | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0096](../design/0096-nt31-executive-resources.md) |
| `ExAcquireSharedWaitForExclusive` | ok | A | ok | ok | ok | N | ok | [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 6.3, [0096](../design/0096-nt31-executive-resources.md) |
| `ExConvertExclusiveToSharedLite` | ok | ok | ok | ok | ok | O | ok | [wdm-120-s2](../testing/wdm-120-s2.md), [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExReleaseResourceForThreadLite` | ok | A | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md), [0096](../design/0096-nt31-executive-resources.md) |
| `ExReleaseResourceLite` | ok | A | ok | ok | ok | ok | ok | [0096](../design/0096-nt31-executive-resources.md) |
| `ExSetResourceOwnerPointer` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExTryToAcquireFastMutex` | ok | ok | ok | ok | ok | P | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md), [0090](../design/0090-approximate-names-triage.md) |
| `ExInterlockedFlushSList` | ok | P | P | P | P | ok | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md), [0090](../design/0090-approximate-names-triage.md) |

With the 6.00 option on the 98 family, `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` is refused with its base name. On FE, `ExEnterCriticalRegionAndAcquireResourceExclusive` and `ExEnterCriticalRegionAndAcquireResourceShared` are also withheld from `ntoskrnl.exe` if NTKERN does not match the critical-region fingerprint. `ExReleaseResourceAndLeaveCriticalRegion` shares their gate. These names use the system's critical-region pair. [0109](../design/0109-wdm-120-98-family-exact-bindings.md) sections 4 and 6.4.

## IRQL, DPC and spin locks

Queued spin locks: 95 has a hosted uniprocessor XP-shaped protocol on by default, guest proof pending (P); NT 3.1 to 4.0 keep a legacy plain-lock fallback (A); 2000 does not provide them; on 98 FE, 98 SE and Me the supplement supplies all four in Windows XP's uniprocessor form (raise to `DISPATCH_LEVEL`, the lock word left untouched), read on each of the three (readings page [wdm-120-98-family](../testing/wdm-120-98-family.md)). `KeFlushQueuedDpcs` is bound by default on 95, where every DPC queued on the hosted queue before the call, of any importance, has run when it returns, and on NT 3.1 to 4.0 where the kernel has none, where a marker DPC is queued at the tail of each processor's queue and waited for; it is not provided on a multiprocessor NT 3.1 or 3.5, which cannot direct a DPC to a processor, where the processor count cannot be read, nor on 98 SE, Me and 2000 (record 0090). `KeSetImportanceDpc` orders the hosted queue on 95 as Windows XP does, its reading pending; on NT 3.1 and 3.5 it is a no-op, since those systems' DPC queue has no importance (native from NT 3.51); `KeSetTargetProcessorDpc` is partial on 95 and not provided on NT 3.1, 3.5, 98 SE, Me. On 98 SE and Me, with the 1.20 or the 6.0 option, `KeAcquireInterruptSpinLock` raises to the interrupt's synchronize level, masks every interrupt (`cli`) and returns the previous IRQL; `KeReleaseInterruptSpinLock` lowers to it again and only the outermost acquisition gives the interrupts back. `KeAcquireSpinLockRaiseToSynch` (outside the WDM table): the supplement's uniprocessor form raises to `DISPATCH_LEVEL` as Windows XP's uniprocessor HAL does. On 98 FE, which has no HAL export for it, the supplement publishes the form to every driver, so a Windows XP driver loaded the usual way is exact there (=). On 98 SE and Me the form reaches only an adopted image (a devnode directed to `WKW1209.SYS`) and a driver that imports `WKW120.SYS` directly; every other driver, a Windows XP driver loaded the usual way included, gets the system's form, the native export, which raises to 28. That path is class C: NTKERN's loader binds one address per name for every image and cannot tell a Windows XP image from a 98 one, and the supplement does not replace the system's HAL export ([0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 3.2). No file on the 98 SE or Me media imports the name (a census of loose files and readable cabinets; a third-party driver may). The supplement's form is read in a guest on each of the three, the system's form on 98 SE and Me, and the published form on 98 FE.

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
| `KeSetTargetProcessorDpc` | A | N | N | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |

## Threads, processors, events, stack bounds

`KeAreApcsDisabled`: the WDM 1.20 supplement `WKW120.SYS` answers by IRQL alone on 98 SE, Me and 2000; on NT it works only on identified kernels with a nested-region check, and is not provided on NT 3.1 (no system enter export). The WDM 6.00 stub's `KeAreApcsDisabled` (record [0088](../design/0088-wdm-600-adopted-stub-implementation.md) section 4.2), whether a driver imports it or looks it up at run time, is the system's own routine on XP, Server 2003, Vista and every x64 system. On Windows 2000, which has none, it reads the current thread's kernel APC disable count, so it sees critical regions and kernel mutexes and is exact, when the probe made once at load finds the system's `KeEnterCriticalRegion` inside the kernel image's code with the recorded body (read on 2000 RTM, SP3 and SP4); on a 2000 kernel the probe leaves out (a hooked or rewritten entry) it answers by IRQL alone, as above, together with the guarded regions the supplement itself entered. `KeQueryRuntimeThread`: 0 and 0 on 98 SE, Me and 2000; on 95 elapsed slices, not the thread's processor time; on NT 4.0 the counters of three identified kernel images (`src/host/hruntime.h`), and not provided on NT 3.1 to 3.51 or any unidentified kernel. `KeQueryPriorityThread` answers 8 on 98 SE and Me. `KeSetBasePriorityThread` on 95 sets a thread's base priority from the base of 8 that RDC WinWDM's threads share, keeps it from 1 to 15, moves the thread's priority with it and returns the previous increment, 16 or -16 where the previous one saturated, as Windows XP does; a priority raised when a wait is satisfied falls back after the thread's next run, not on Windows XP's clock (record 0090). `KePulseEvent` on NT 3.1 and 3.5 is RDC WinWDM's: it sets the event through the system's `KeSetEvent` with the system's dispatcher lock kept and clears it before the lock is given up, as Windows XP's pulse does; on 95 a pulse also satisfies a caller waiting outside an RDC WinWDM thread (record 0090). `KeReadStateEvent` on 98 SE and Me polls the event with a zero-time wait and sets it again after success; in the brief interval a waiter can miss an auto-reset signal. `ExIsProcessorFeaturePresent` binds by default on 95. Its shared feature logic uses CPUID and CR4, reads CR0.EM for the emulated x87 and for MMX, 3DNow, SSE and SSE2 availability, and reports the cached result of the FDIV erratum test. NT 3.1 to 3.51 and the 98-family supplement use the same feature logic. `IoGetStackLimits`, `IoGetInitialStack`: on 98 SE and Me the 4 KB page that holds the stack pointer, so a remaining-stack estimate is lower than the truth; on 95 exact in an RDC WinWDM thread, partial elsewhere pending the stack tests. `KeDelayExecutionThread` on 98 FE, 98 SE and Me: the supplement's wrapper of the native delay, which answers `STATUS_SUCCESS` for an elapsed delay as Windows XP does and passes an alert or user APC status through, reaches only an adopted image (a devnode directed to `WKW1209.SYS`) and a driver that imports `WKW120.SYS` directly. Every other driver, a Windows XP driver loaded the usual way included, gets the system's delay, which answers `STATUS_TIMEOUT` (0x102) for an elapsed delay (read on each of the three): class C on that path, since NTKERN's loader binds one address per name for every image and the system's own drivers that import the name may rely on that status, so it is not replaced system-wide ([0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 3.1). The wrapper and the system's delay are both read in a guest on each of the three. `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` (class B on 98 FE, 98 SE and Me): the system's pair nests by saving, raising and restoring the virtual IRQL, and the 98 family has no separate deferral of normal and special kernel APCs, so a critical region there also holds off special kernel APCs and changes the visible IRQL, which Windows XP's does not. 98 SE and Me export the pair; on 98 FE the supplement publishes the same private NTKERN routine only when its code matches the recorded fingerprint, with the raise and lower calls either as on disk or as the system's first-use rewrite to the addresses its HAL exports for `KfRaiseIrql` and `KfLowerIrql`, and otherwise refuses both names to a driver importing them from `ntoskrnl.exe`; a driver importing them from `WKW120.SYS` directly then gets calls that enter no region, logged ([0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 8). `KeWaitForMutexObject` on the 98 family is the alias of the native `KeWaitForSingleObject`, as on Windows XP, so its status results are the native wait's (read on each of the three: success for a first and a recursive acquire, `STATUS_TIMEOUT` for another thread while it is held, success after the release). `KeReadStateMutex` is not provided on 98 FE, 98 SE and Me in either mode: NTKERN backs a `KMUTEX` with a VWIN32 mutex and keeps no dispatcher signal state or owner in the object, and native code that holds the system's own wait and release addresses takes and releases the mutex without passing through any RDC WinWDM form, so no form can report Windows XP's state. `IoCreateNotificationEvent` on NT 3.1, 3.50 and 3.51 (the host's form; NT 4.0 has its own): Windows XP returns a kernel handle, valid in every process, but these systems have no kernel handle table, so the handle the caller gets is valid only in the process that called.

Records: 0040 sections 3.3 and 3.7; 0042 section 4.4; 0098; wdm-120-s4 and s6; step 6; [wdm-120-98-family](../testing/wdm-120-98-family.md) (the 98-family readings).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `KeAreApcsDisabled` | ok | N | A | A | A | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeQueryRuntimeThread` | A | N | N | N | A | O | O | [wdm-120-s2](../testing/wdm-120-s2.md), [wdm-120-s6](../testing/wdm-120-s6.md), [0042](../design/0042-wdm-120-opt-in.md) |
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

`ZwSetInformationFile`: on 95 end of file and allocation are refused on a file of the system's; on NT 3.1 the host supplies it, without the I/O manager's file-object lock, and refuses rename and link; NT 3.5 to 4.0 use the system's; on 98 SE and Me it answers `STATUS_NOT_SUPPORTED`. `ZwOpenFile` on 95 (option-only) refuses unsupported flags and security descriptors. `ZwOpenSymbolicLinkObject` answers `STATUS_OBJECT_NAME_NOT_FOUND` and `ZwQuerySymbolicLinkObject` `STATUS_INVALID_HANDLE` on 98 SE and Me.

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

Records: 0042 section 4.4; wdm-120-trivial-names.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoWMIDeviceObjectToInstanceName` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIExecuteMethod` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIHandleToInstanceName` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIOpenBlock` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQueryAllData` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQueryAllDataMultiple` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQuerySingleInstance` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQuerySingleInstanceMultiple` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMISetNotificationCallback` | ok | ok | ok | ok | ok | N | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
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

`MmIsAddressValid` on 98 SE and Me (P) takes the directory view's entry through `_CopyPageTable` and checks its frame against CR3 before reading the view; it answers FALSE if the service fails, the entry is absent or points elsewhere, or the directory lacks the recursive slot. Publication requires the SE or Me native marker and a qualified recursive directory view: without the private page-query export or a matching view the supplement leaves the name unbound in both modes, since `_CopyPageTable` exposes leaf entries only and cannot reconstruct Windows XP's large-page and page-table-alias answers when the directory view is unavailable. The walk on a qualified layout is host-tested; both guests still need a reading.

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

95 returns FALSE for `MmIsThisAnNtAsSystem`, a shared process object with the process ID fixed at 4 outside the hosted gateway entries (inside them the attached object and the creator IDs are tracked separately, and the process lifetime boundary on 95 needs a guest reading), a stable ID for each scheduler thread, and `PsGetVersion` with the installed version, an empty CSD and a free build. NT 3.1 supplies `MmIsThisAnNtAsSystem` from `ProductType`. On 95, an OSR 2.5 C suffix supplies 4.3.1214 and an ambiguous B suffix the OSR2 baseline unless the explicit version value identifies OSR 2.1; 98 FE publication stays held. NT 3.1 to 3.51 take `PsGetVersion`'s CSD from the startup snapshot and report the checked build only when `NtBuildNumber` supplies it (the registry text alone cannot tell a checked kernel from a free one: class C there); the native provider of NT 4.0 and 2000 takes precedence. Those three NT releases hold the two ID names until the resident `CLIENT_ID` provider is read: it uses the two creator IDs of the current thread only when the `PsCreateSystemThread` copy signature identifies the layout. `RtlGetVersion` and `RtlVerifyVersionInfo` on 95, and the installed-version fallback on 98 and Me, use the detected platform, build and OEM suffix text (platform `VER_PLATFORM_WIN32_WINDOWS`, desktop product role 1, the NT suite and numeric service-pack fields zero); NT 3.1 to 4.0 answer them only under the option, from a startup snapshot of native and OS-owned registry facts (record 0098), and a missing or malformed extended fact refuses the extended query; adopted 2000 checks its native lookup first and uses `SharedUserData` and the system's numeric CSD version for the option fallback. They return the detected CSD and refuse an invalid size before writing, where the Windows XP SP3 kernel leaves the CSD array untouched and writes the basic fields before checking for the extended size. The [earlier guest readings](../testing/wdm-120-xp-security-version.md) cover 95 RTM and OSR2, NT 3.1 to 4.0, 98 SE and Me against the Windows XP SP3 cases. The 98 SE and Me readings used installed-version answers from earlier supplement builds. 98 FE and 2000 were unread in that series. `VerSetConditionMask` is bound by default. `MmHighestUserAddress` gives BFFFFFFFh on 98 SE and Me, and `MmSystemRangeStart` and `MmUserProbeAddress` give C0000000h on 95, 98 SE and Me; on NT 4.0 `MmSystemRangeStart` prefers the native pointer-sized cell, and on older images the live user boundary comes from the corroborating address cells or `ZwQuerySystemInformation` class 0. `KdDebuggerEnabled` publishes a BOOLEAN snapshot of `Test_Debug_Installed` on 95, 98 SE and Me, taken when the name is first resolved (95) or before the supplement registers (98); the VMM supplies no independent kernel-debug enable state or change notification, so a read of an already-bound cell does not resample the debugger, and the enable state and its updates are class C. `NlsMbOemCodePageTag` on NT 3.1, 98 SE and Me can use the active native OEM conversion to establish lead-byte use and a one-byte resident answer; the publication depends on a qualified converter, needs a guest reading, and on 98 SE and Me cannot follow a change after publication (95 holds it: no qualified converter or live lead-byte table). `MmGetSystemRoutineAddress` on 98 SE and Me answers from the supplement's two tables, with a resident PELDR kernel and HAL lookup added where PELDR exposes a resident namespace handle (the 98 family guests answer none for `ntoskrnl.exe` and `hal.dll`, so the lookup there stays scoped to the tables), and NULL for a system name outside them; an RDC WinWDM wrapper or replacement is answered only once its registration is published, and NULL before that and for a refused name.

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

These names are bound only when WDM 6.00 is selected (`WdmApproximate` = 2: Setup's choice on Windows 95, 98 and Me, `HOSTCTL wdm120 600` on NT 3.1 to 4.0 and for adopted drivers). A static import without the option requires a native provider. The list is the shared name list of the 6.00 level (`src/w120/wkw600names.txt`, 134 names across `WDMHOST.SYS`, `WINWDM.386` and the 98-family supplement), `IoRequestDeviceEjectEx`, which only the 98-family supplement adds, and four names of record 0083 section 11 that only Windows 95 and the 98 family supply (`KeIpiGenericCall`, `IoRegisterContainerNotification`, `IoUnregisterContainerNotification`, `IoGetContainerInformation`). The shared list includes legacy NT names that have a 6.00 binding in `WDMHOST.SYS` on NT 3.1 through 4.0 and no binding in the 9x tables. The names the 6.00 level shares with Windows XP (`KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback`, `KeAreApcsDisabled`, `KeFlushQueuedDpcs`, `PsGetVersion`, `RtlGetVersion`, `RtlVerifyVersionInfo`) are in it as well: their row here is what the 6.00 level gives, and the tables above give the default and 1.20 levels.

The cells use the letters of the tables above, with `ok` meaning that the form does what Windows 7's does, and `O` meaning approximate and bound with the option. `A` is a name bound at every level whose form is approximate. `?` is a cell no record or code line read for this page settles; the reasons are under [Not determined](#not-determined).

- `95` is `WINWDM.386`'s 6.00 table (`Wk600Exports`, `src/kernel/wdm600.c`); `98 FE` and `98 SE, Me` the same table in the supplement `WKW120.SYS`, registered only for a name the system lacks. The classification is [the 9x approximation table](../testing/wdm-600-surface/approximations.md) and design record [0083](../design/0083-wdm-600-on-windows-9x.md), section 3.3.
- `NT 3.1` to `NT 4.0` is `WDMHOST.SYS`'s 6.00 table (`WhWdm600Exports`, `src/host/hwdm600.c`) and its always-on fallbacks, classified by design record [0086](../design/0086-nt-wdm600-and-kmdf.md), section 3.5. The guarded mutexes and regions, `KeAreAllApcsDisabled`, `ObDereferenceObjectDeferDelete` and the two I/O priority hint names are bound only from a kernel that exports them (`WH600_NATIVE_ONLY`, `src/host/h600pure.h`), which none of the four does, so they are `N`. Sections 10, 12 and 13 of record 0083 list the additional host forms.
- `2000`, `XP`, `2003` (x86), `XP x64, 2003 x64` and `Vista` (32-bit) describe a driver adopted with `HOSTCTL wdm120 adopt` at 6.00 (design records [0087](../design/0087-wdm-600-adopted-drivers-2000-to-vista.md) and [0088](../design/0088-wdm-600-adopted-stub-implementation.md)). The stub binds the system's own export first: `ok` where the system's catalog under `scripts/imports/systems` holds the name (`w2k-sp4`, `xp-x86`, `w2k3-x86`, `w2k3-x64`, which `xp-x64` agrees with for every name here, and `vista-x86`). WKN6 on 2000, XP and Server 2003 also reads the system before the portable table. For the rest the stub supplies its NT backend's form (`src/w120/wk600nt.c`) or the portable 6.00 table; record 0088 section 5.1 describes the original WKW69T probe, but no record classifies each of them as exact or approximate on these systems, so they are `?`, except the forms that use no system facility (`IoCsqInitializeEx`, `IoCsqInsertIrpEx`, `RtlDowncaseUnicodeChar`, `RtlCompareUnicodeStrings`, and the run-time routines `memcpy_s`, `strcat_s`, `strcpy_s`, `strncpy_s` and `strnlen`: `ok`; `sscanf_s`, `sprintf_s` and the four `Pcw` names: `O`; the names of record 0083 section 11 as that section and the table below describe them). The version names are answered by the stub for the adopted driver alone, by the 6.00 level and not by the system (`O`). A name the stub's tables lack and the system does not export is `N`. Every other driver on these systems sees the system's own names.

Reading status of the survey names: the WDM 6.00 names of design record 0083, sections 10 to 13 (the survey names added on NT 3.1 to 4.0, Windows 95 and the 98 family, and the 26 names of section 11, among them `FirstEntrySList`, `KeIpiGenericCall` and the container names) are host-tested and not read in a guest. The exception is `ExReleaseResourceAndLeaveCriticalRegion` on Windows 98 First Edition, Second Edition and Me, which has guest readings (see the [9x readings](../testing/wdm-600-9x-readings.md)).

Notes on single cells:

- On NT 3.1 to 4.0, `DbgSetDebugPrintCallback` delivers formatted output from hosted debug-print calls at IRQL up to DISPATCH_LEVEL. It does not observe native kernel or internal host output, and a callback does not receive prints nested on its own thread. Deregistration that must wait is supported through APC_LEVEL outside a callback.
- On NT, `IoGetDeviceNumaNode` returns node zero for a hosted PDO. `KeQueryNodeActiveAffinity` gives the verified active mask for that node, or mask 1 when the kernel reports one processor. The host withholds the entry when it has neither a verified mask nor a known one-processor count. `KeQueryNodeMaximumProcessorCount` gives the boot processor count. NT 3.1 to 4.0 have one node and no processor hot-add.
- `KeRegisterProcessorChangeCallback` runs the existing-processor callbacks synchronously when the caller sets `KE_PROCESSOR_CHANGE_ADD_EXISTING`. A callback failure is reported to processors whose start callbacks succeeded. The registration fails if it needs processor membership and the host has no verified mask. There is no later processor hot-add on these kernels.
- `PoStartDeviceBusy` and `PoSetDeviceBusyEx` reset a supplied legacy idle counter. `PoEndDeviceBusy` leaves it alone. The legacy host has no device-idle policy or Windows 7 busy-period record. `PoQueryWatchdogTime` returns FALSE with the output untouched, and `KeQueryDpcWatchdogInformation` returns STATUS_UNSUCCESSFUL with the output untouched. These kernels have neither watchdog.
- On NT, the UTF conversions use byte counts and the Windows 7 replacement rules, independent of the system code page. A short UTF-16 output can end with a high surrogate. The hosted `RtlUnicodeToUTF8N` requires a byte-count output pointer for conversion and sizing. The resource helpers use the Windows 7 descriptor encodings, including large memory lengths and alignments. Below 6.00, the four CM and I/O encoders and decoders bind the [legacy forms](#resources-detection-and-reinitialization). `FirstEntrySList` reads the x86 head pointer without removing or retaining the entry.
- `RtlGetEnabledExtendedFeatures` returns an empty XSAVE feature mask. `MmIsDriverVerifyingByAddress` returns FALSE because there is no Driver Verifier. `PsWrapApcWow64Thread` succeeds without rewriting either pointer, as on Windows 7 x86.
- `KeFlushQueuedDpcs` on NT 3.1 and 3.50: `ok` on a uniprocessor; not provided on a multiprocessor kernel without `KeSetTargetProcessorDpc` or when the topology is unknown (`WH600_DPC_FLUSH`). On 95 it drains the hosted queue exactly; on the 98 family the supplement has no native queue-wide drain (`O`).
- The four property data names on NT are not provided where neither the critical-region pair nor the verified NT 3.1 thread APC-disable count is available (`WH600_PROPERTY_LOCK`).
- `KeSetSystemAffinityThreadEx` and its three partners on NT: exact only for a System thread on NT 4.0, through `KeSetAffinityThread`; any other set is refused and returns the unchanged mask (record 0086, section 3.5), so `O`.
- `IoUnregisterPlugPlayNotificationEx` on NT: a hosted driver that registers in `DriverEntry` and unregisters only in its `DriverUnload` is never unloaded under the host, where Windows 7 unloads it (`O`).
- `ExEnterCriticalRegionAndAcquireResourceExclusive`, `...Shared` and `ExReleaseResourceAndLeaveCriticalRegion` on 98 FE are withheld when NTKERN does not match the critical-region fingerprint; `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` is refused on the 98 family with its base name (record 0109, sections 4 and 6.3).
- `IoRequestDeviceEjectEx` on 98 SE and Me queues the eject through CONFIGMG's service 007Ch and calls the completion at `PASSIVE_LEVEL`; it differs from Windows in its PDO checking and lifetime (record 0109, section 6.2), and its completion has no guest reading. Windows 95 and 98 FE lack the service.
- `KeAreApcsDisabled` on Windows 2000: exact where the load-time probe finds the system's `KeEnterCriticalRegion` with the recorded body (2000 RTM, SP3 and SP4); otherwise it answers by IRQL alone (see Threads, processors, events, stack bounds).
- `sprintf_s` everywhere: the secure contract (parameter checks, -1 and the first byte cleared on overflow or `%n`) is Windows 7's; the conversions are the layer's kernel formatter in its XP form, without a code page, so wide text above 0x7f prints `?`. Unlike the kernel's own XP-form formatter, `%lld`, `%llu` and `%llx` read 64-bit arguments as Windows 7's run time does (record 0086, amendment 8) (`O`).
- `PcwRegister`, `PcwUnregister`, `PcwCreateInstance`, `PcwCloseInstance` everywhere: a real registration table with no consumer, as Windows 7 behaves when nothing reads the counter set, the callback never invoked and no data block read. Where Windows would fault on a null pointer argument the form refuses with `STATUS_INVALID_PARAMETER_n`; an unknown handle given to `PcwCloseInstance` or `PcwUnregister` is ignored; `STATUS_INTEGER_OVERFLOW` is never returned; a `Count` larger than the registration's block count is accepted; `PcwAddInstance` is not served (record 0086, amendment 8) (`O`).
- Windows 95 and the 98 family have no `KUSER_SHARED_DATA`; the 6.00 level does not make one, and a driver that reads it faults (record 0083, section 4.1).

- The old NT host's extended lookaside forms use a private cache with a fixed depth. They pass the pool type flags to custom allocators and implement raise-on-failure for the default allocator. Initialization requires the compatible S-list provider. Flush and delete drain entries through the registered free callback.
- On NT 3.1 to 4.0 interrupt affinity gives the active processor mask in group zero. The host reports one NUMA node, uses an ordinary DPC and drops timer coalescing tolerance. Power requests retain counts without changing system power policy. Case-insensitive string comparison uses the host kernel's uppercase table.
- The cache-aware rundown pair allocates and frees one opaque, initialized rundown reference from paged or nonpaged pool. The compatibility table supplies the allocation and free pair.
- The MDL form uses the existing page allocation and free paths. It accepts cached pages and partial or fully required allocation. The underlying allocator may return zeroed pages even when the caller permits stale contents. The contiguous preference may yield scattered pages. Unsupported cache types, no-wait, required contiguous chunks and unknown flags return NULL. The old NT host and 98-family page allocators require IRQL at or below APC_LEVEL.
- MmBadPointer binds as data. Windows 95 and the 98 family reserve an uncommitted system page (95 when WINWDM starts); without it the name is not provided. NT uses its probe gap on x86 or a noncanonical address on x64.
- On 95, extended PnP unregistration closes admission, waits for other active callbacks and permits self-unregistration. The deferred object drop queues the final delete at PASSIVE_LEVEL for objects owned by WINWDM.
- The 9x RtlRandomEx form updates the caller's seed and returns a value below MAXLONG. Its sequence differs from the native Windows sequence.

Records: [0083](../design/0083-wdm-600-on-windows-9x.md), [0086](../design/0086-nt-wdm600-and-kmdf.md), [0087](../design/0087-wdm-600-adopted-drivers-2000-to-vista.md), [0088](../design/0088-wdm-600-adopted-stub-implementation.md), [0109](../design/0109-wdm-120-98-family-exact-bindings.md); readings [wdm-600-9x-readings](../testing/wdm-600-9x-readings.md), [wdm-600-nt-readings](../testing/wdm-600-nt-readings.md).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 FE | 98 SE, Me | 2000 | XP | 2003 | XP x64, 2003 x64 | Vista (later release) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `DbgSetDebugPrintCallback` | N | O | O | O | O | N | N | N | N | N | N | ok |
| `EtwActivityIdControl` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `EtwEventEnabled` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? | ok |
| `EtwProviderEnabled` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? | ok |
| `EtwRegister` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? | ok |
| `EtwUnregister` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `EtwWrite` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `EtwWriteTransfer` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `ExAllocateCacheAwareRundownProtection` | O | O | O | O | O | O | O | O | O | ok | ok | ok |
| `ExDeleteLookasideListEx` | ? | O | O | O | O | ? | ? | ? | ? | ? | ? | ok |
| `ExEnterCriticalRegionAndAcquireResourceExclusive` | O | O | O | O | O | O | O | ? | ? | ok | ok | ok |
| `ExEnterCriticalRegionAndAcquireResourceShared` | O | O | O | O | O | O | O | ? | ? | ok | ok | ok |
| `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` | O | N | N | N | N | N | N | ? | ? | ok | ok | ok |
| `ExFlushLookasideListEx` | ? | O | O | O | O | ? | ? | ? | ? | ? | ? | ok |
| `ExFreeCacheAwareRundownProtection` | O | O | O | O | O | O | O | O | O | ok | ok | ok |
| `ExInitializeLookasideListEx` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `ExInitializeRundownProtectionCacheAware` | O | O | O | O | O | O | O | O | O | ok | ok | ok |
| `ExReleaseResourceAndLeaveCriticalRegion` | O | ok | ok | ok | ok | O | O | N | N | ok | ok | ok |
| `ExSetResourceOwnerPointerEx` | ok | O | N | N | O | O | O | ? | ? | ? | ? | ? |
| `ExSizeOfRundownProtectionCacheAware` | O | O | O | O | O | O | O | O | O | ok | ok | ok |
| `FirstEntrySList` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | O | ok |
| `IoCheckShareAccessEx` | O | O | O | O | O | O | O | O | O | O | O | ok |
| `IoConnectInterruptEx` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `IoCsqInitializeEx` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `IoCsqInsertIrpEx` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `IoDisconnectInterruptEx` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ok |
| `IoGetAffinityInterrupt` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ? |
| `IoGetContainerInformation` | O | N | N | N | N | O | O | N | N | N | N | N |
| `IoGetDeviceInterfacePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `IoGetDeviceNumaNode` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `IoGetDevicePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `IoGetIoPriorityHint` | ok | N | N | N | N | ok | ok | ? | ? | ? | ? | ok |
| `IoInitializeWorkItem` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `IoQueueWorkItemEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `IoRegisterContainerNotification` | O | N | N | N | N | O | O | N | N | N | N | N |
| `IoReportInterruptActive` | O | O | O | O | O | O | O | O | O | O | O | O |
| `IoReportInterruptInactive` | O | O | O | O | O | O | O | O | O | O | O | O |
| `IoRequestDeviceEjectEx` | N | N | N | N | N | N | O | ? | N | N | N | ok |
| `IoSetDeviceInterfacePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `IoSetDevicePropertyData` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `IoSetIoPriorityHint` | O | N | N | N | N | O | O | ? | ? | ? | ? | ok |
| `IoSetShareAccessEx` | O | O | O | O | O | O | O | O | O | O | O | ok |
| `IoSizeofWorkItem` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `IoTryQueueWorkItem` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `IoUninitializeWorkItem` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `IoUnregisterContainerNotification` | O | N | N | N | N | O | O | N | N | N | N | N |
| `IoUnregisterPlugPlayNotificationEx` | O | O | O | O | O | N | N | N | N | N | N | N |
| `IoWithinStackLimits` | ok | ? | ? | ? | ? | O | O | ? | ? | ? | ? | ok |
| `KdChangeOption` | O | N | N | N | N | O | O | O | O | ok | ok | ok |
| `KdRefreshDebuggerNotPresent` | O | ? | ? | ? | ? | O | O | ? | ? | ok | ok | ok |
| `KeAcquireGuardedMutex` | O | N | N | N | N | O | O | ? | ? | ok | ok | ok |
| `KeAcquireGuardedMutexUnsafe` | ok | N | N | N | N | ok | ok | ? | ? | ok | ok | ok |
| `KeAreAllApcsDisabled` | O | N | N | N | N | O | O | ? | ? | ok | ok | ok |
| `KeAreApcsDisabled` | O | ? | A | A | A | O | O | ok | ok | ok | ok | ok |
| `KeDeregisterBugCheckReasonCallback` | N | O | O | O | O | N | N | N | ok | ok | ok | ok |
| `KeDeregisterProcessorChangeCallback` | O | ok | ok | ok | ok | O | O | O | O | O | O | ok |
| `KeEnterGuardedRegion` | O | N | N | N | N | O | O | ? | ? | ok | ok | ok |
| `KeExpandKernelStackAndCallout` | O | O | O | O | O | O | O | ? | ? | ? | ok | ok |
| `KeFlushQueuedDpcs` | ok | ok | ok | ok | ok | O | O | ? | ok | ok | ok | ok |
| `KeGetCurrentNodeNumber` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeGetCurrentProcessorNumberEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeGetProcessorIndexFromNumber` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeGetProcessorNumberFromIndex` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeInitializeGuardedMutex` | ok | N | N | N | N | ok | ok | ? | ? | ok | ok | ok |
| `KeInitializeThreadedDpc` | O | O | O | O | O | O | O | ? | ? | ok | ok | ok |
| `KeIpiGenericCall` | O | N | N | N | N | O | O | N | N | ok | ok | ok |
| `KeLeaveGuardedRegion` | O | N | N | N | N | O | O | ? | ? | ok | ok | ok |
| `KeQueryActiveGroupCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryActiveProcessorCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `KeQueryActiveProcessorCountEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryDpcWatchdogInformation` | O | ok | ok | ok | ok | O | O | O | O | O | O | ok |
| `KeQueryGroupAffinity` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryHighestNodeNumber` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryLogicalProcessorRelationship` | ok | N | N | N | N | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryMaximumGroupCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryMaximumProcessorCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `KeQueryMaximumProcessorCountEx` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryNodeActiveAffinity` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryNodeMaximumProcessorCount` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeQueryUnbiasedInterruptTime` | O | ok | ok | ok | ok | O | O | ? | ? | ? | ? | ? |
| `KeRegisterBugCheckReasonCallback` | N | O | O | O | O | N | N | N | ok | ok | ok | ok |
| `KeRegisterProcessorChangeCallback` | O | O | O | O | O | O | O | O | O | O | O | ok |
| `KeReleaseGuardedMutex` | O | N | N | N | N | O | O | ? | ? | ok | ok | ok |
| `KeReleaseGuardedMutexUnsafe` | ok | N | N | N | N | ok | ok | ? | ? | ok | ok | ok |
| `KeRevertToUserAffinityThreadEx` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ok |
| `KeRevertToUserGroupAffinityThread` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ? |
| `KeSetCoalescableTimer` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `KeSetSystemAffinityThreadEx` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ok |
| `KeSetSystemGroupAffinityThread` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ? |
| `KeSetTargetProcessorDpcEx` | ok | O | O | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `KeTryToAcquireGuardedMutex` | O | N | N | N | N | O | O | ? | ? | ok | ok | ok |
| `MmAllocateContiguousMemorySpecifyCacheNode` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `MmAllocatePagesForMdlEx` | O | O | O | O | O | O | O | O | O | ok | ok | ok |
| `MmBadPointer` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `MmIsDriverVerifyingByAddress` | ok | ok | ok | ok | ok | ok | ok | N | N | N | N | ok |
| `MmIsIoSpaceActive` | O | O | O | O | O | O | O | ? | ? | ok | ok | ok |
| `ObDereferenceObjectDeferDelete` | ok | N | N | N | N | N | N | N | N | N | N | ok |
| `PcwCloseInstance` | O | O | O | O | O | O | O | O | O | O | O | O |
| `PcwCreateInstance` | O | O | O | O | O | O | O | O | O | O | O | O |
| `PcwRegister` | O | O | O | O | O | O | O | O | O | O | O | O |
| `PcwUnregister` | O | O | O | O | O | O | O | O | O | O | O | O |
| `PoClearPowerRequest` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `PoCreatePowerRequest` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `PoDeletePowerRequest` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ? |
| `PoEndDeviceBusy` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `PoGetSystemWake` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ok |
| `PoQueryWatchdogTime` | O | ok | ok | ok | ok | O | O | O | O | O | O | O |
| `PoRegisterPowerSettingCallback` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `PoSetDeviceBusyEx` | O | O | O | O | O | O | O | ? | ? | ? | ? | ok |
| `PoSetPowerRequest` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `PoSetSystemWake` | ok | O | O | O | O | ok | ok | ? | ? | ? | ? | ok |
| `PoStartDeviceBusy` | O | O | O | O | O | O | O | ? | ? | ? | ? | ? |
| `PoUnregisterPowerSettingCallback` | ok | ok | ok | ok | ok | ok | ok | ? | ? | ? | ? | ok |
| `PsGetVersion` | O | ok | ok | ok | ok | O | O | O | O | O | O | O |
| `PsWrapApcWow64Thread` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlCmDecodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O | ok |
| `RtlCmEncodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O | ok |
| `RtlCompareUnicodeStrings` | ok | O | O | O | O | ok | ok | ok | ok | ok | ok | ok |
| `RtlDowncaseUnicodeChar` | ok | ? | ? | ? | ? | ok | ok | ok | ok | ok | ok | ok |
| `RtlFindClosestEncodableLength` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlGetEnabledExtendedFeatures` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlGetVersion` | O | ok | ok | ok | ok | O | O | O | O | O | O | O |
| `RtlIoDecodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O | ok |
| `RtlIoEncodeMemIoResource` | O | ok | ok | ok | ok | O | O | O | O | O | O | ok |
| `RtlIsNtDdiVersionAvailable` | O | O | O | O | O | O | O | O | O | O | O | O |
| `RtlIsServicePackVersionInstalled` | O | O | O | O | O | O | O | O | O | O | O | O |
| `RtlNumberOfSetBitsUlongPtr` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `RtlQueryRegistryValuesEx` | O | O | O | O | O | O | O | O | O | O | O | O |
| `RtlRandomEx` | O | O | O | O | O | O | O | O | ok | ok | ok | ok |
| `RtlUnicodeToUTF8N` | ? | ok | ok | ok | ok | ? | ? | ? | ? | ? | ? | ? |
| `RtlUTF8ToUnicodeN` | ? | ok | ok | ok | ok | ? | ? | ? | ? | ? | ? | ? |
| `RtlVerifyVersionInfo` | O | ok | ok | ok | ok | O | O | O | O | O | O | O |
| `memcpy_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `sprintf_s` | O | O | O | O | O | O | O | O | O | O | O | O |
| `sscanf_s` | O | O | O | O | O | O | O | O | O | O | O | O |
| `strcat_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `strcpy_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `strncpy_s` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |
| `strnlen` | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok | ok |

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
| `KdChangeOption` | Returns STATUS_DEBUGGER_INACTIVE and leaves output buffers alone. The fallback cannot change debugger options. |
| `PsWrapApcWow64Thread` | Returns success without changing either pointer on x86, as on Windows 7 x86. The AMD64 fallback returns STATUS_NOT_SUPPORTED if the native WOW64 export is unavailable. |
| `IoCheckShareAccessEx` | Applies the write-permission adjustment before the legacy sharing check. It has no Windows 7 file-object-extension exemption from share checks. |
| `IoSetShareAccessEx` | Applies the write-permission adjustment before setting the legacy sharing counters. It has no Windows 7 file-object-extension exemption from tracking. |
| `ExInitializeRundownProtectionCacheAware` | Initializes one pointer-sized rundown reference. The fallback has no per-processor cache and supplies no additional acquire or release exports. A short buffer is left alone. The family stays incomplete on Windows 95, the 98 family, 2000 and XP x86: no route supplies `ExAcquireRundownProtectionCacheAware`, `ExReleaseRundownProtectionCacheAware` or `ExWaitForRundownProtectionReleaseCacheAware` there, so a driver that imports them still cannot load. |
| `ExSizeOfRundownProtectionCacheAware` | Returns the size of that one rundown reference. The target systems export the native cache-aware family as a whole or lack it entirely, so native operations always use the system's size and initializer. |
| `IoReportInterruptActive` | Returns without changing the interrupt. The fallback has no consumer for activity reporting. |
| `IoReportInterruptInactive` | Returns without changing the interrupt. The fallback cannot tell the native interrupt manager to stop treating it as active. |
| `RtlQueryRegistryValuesEx` | Runs at PASSIVE_LEVEL only (STATUS_INVALID_DEVICE_STATE otherwise) and refuses a NULL table with STATUS_INVALID_PARAMETER. Forwards ordinary tables to the legacy registry query. A table that requests `RTL_QUERY_REGISTRY_TYPECHECK` fails with STATUS_NOT_SUPPORTED before querying registry values or invoking callbacks. |
| `MmIsDriverVerifyingByAddress` | Windows 95, the 98 family and NT 3.1 to 4.0 (`WDMHOST.SYS`, record 0083 section 12) return 0, which is exact because they have no Driver Verifier. RDC WinWDM withholds the name on the NT 5.x systems: their public verifier queries cannot identify the verification state of an arbitrary code address. |
| `KeRegisterProcessorChangeCallback` | With `KE_PROCESSOR_CHANGE_ADD_EXISTING`, delivers all starts before completions over the active NT processor mask or processor 0 on Windows 9x. A start failure stops enumeration and reports its status to the earlier successful starts. As in Windows 7, the handle reports successful registration independently of callback status. These hosts have no CPU hot-add, so callbacks occur only during registration. |
| `KeDeregisterProcessorChangeCallback` | Releases the registration handle and ignores a NULL one. The fallback has no later notifications to drain. |
| `KeIpiGenericCall` | Windows 95 and the 98 family only: runs the worker once at x86 IPI_LEVEL with interrupts masked and returns its result, which is exact on one processor. Returns 0 without calling it when already at IPI_LEVEL or above. Windows 2000 and XP x86 do not get the name: an SMP kernel needs a real IPI. |
| `IoRegisterContainerNotification` | Windows 95 and the 98 family only: checks the class, the size and the I/O object as Windows 7 does and keeps one registration per object at PASSIVE_LEVEL. These systems have no sessions, so the callback is never called. |
| `IoUnregisterContainerNotification` | Windows 95 and the 98 family only: removes the registration and releases its object reference, through DISPATCH_LEVEL. |
| `IoGetContainerInformation` | Windows 95 and the 98 family only: after the class and buffer-size checks returns STATUS_INVALID_PARAMETER_2, as there is no session to describe. |

On legacy NT, the exclusive and shared resource acquires enter a critical
region before taking the Lite resource. NT 3.1 requires the verified pair
of record 0097. The return is NULL where the kernel lacks a Win32 thread
accessor. `ExReleaseResourceAndLeaveCriticalRegion` uses the same gate
as the acquires. It releases the Lite resource before leaving the region.
On 95 and the 98 family, the 6.00 release shares the acquires' gate and
drops one hold of the current thread before leaving the region. A NULL
resource or an unmatched hold leaves the region unchanged.
`ExSetResourceOwnerPointerEx` transfers the tagged owner on NT 3.1 and
4.0. The legacy setter cannot preserve thread-owner priority boosts.
NT 3.50 and 3.51 lack a setter for their native resources.

The cache-aware rundown forms use one pointer-sized counter, shared
across processors, in the layout of the host's allocation pair.
`MmAllocateContiguousMemorySpecifyCacheNode` uses the single node and
the existing legacy cache allocator through APC_LEVEL. Cache modes
that allocator cannot establish safely fail. `MmIsIoSpaceActive` sees
active physical pages mapped through the hosted I/O mapping pair
with 6.00 selected. It cannot see native mappings.

The share-access Ex functions honor the write-permission input and use
the caller's synchronization for the share record. Legacy file objects
lack the Vista extension that permits an open to bypass share checking.

## NDIS 5.1

RDC WinWDM hosts NDIS 5 miniports beside the system's own NDIS on Windows 95 and NT 3.1 to 4.0 (`WKNDIS.SYS`, design record 0043) and gives an NDIS 5.1 miniport the 5.1 names that Windows 98 Second Edition, Me and 2000 lack through the `WKN51` layer (design record 0044). The 22 names NDIS 5.1 adds to 5.0 are listed in [the NDIS 5.1 gap note](../testing/wdm-120-ndis51-gap.md), section 5.

| Name or feature | 95 and NT 3.1 to 4.0 (`WKNDIS.SYS`) | 98 SE, Me (`WKN51`) | 2000 (`WKN51` stub) | Records |
| --- | --- | --- | --- | --- |
| `NdisIMGetCurrentPacketStack` | A: answers NULL with `StacksRemaining` FALSE | A: as the host | A: as the host | [0043](../design/0043-ndis-51-level.md) section 3.1; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 |
| `NdisIMNotifyPnPEvent` | A: answers success, nothing forwarded | A: as the host | A: as the host | the same |
| `NdisQueryPendingIOCount` | A: returns failure and zero. The host has no NDIS protocol bindings. | A: returns failure and zero. Native NDIS owns the protocol bindings and does not export a pending-I/O count. | A: returns failure and zero. Native NDIS owns the protocol bindings and does not export a pending-I/O count. | the same |
| `NdisSetPacketCancelId`, `NdisGetPacketCancelId`, `NdisCancelSendPackets` | provided (a field of the packet's reserved area; cancel acts on a live translator claim's binding and id) | A on the shared path: set does nothing, get answers NULL, cancel is a no-op; routed adapters get working forms. Adopted shadow operation needs a guest reading | routed adapters get working forms. Adopted shadow operation needs a guest reading | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table and 3.2.1 |
| `NdisSetTimerEx` | provided | N on the shared path: no owned timer registration, so a shared native timer whose initialization bypasses the route has no owned context or rundown. On adopted images `WKN51` routes miniport initialization, one-shot and periodic arms, cancel and halt as a set, with shim-owned timer storage and arm-time deadlines; per-arm context and callback rundown are host-tested, and serialized timers and allocation failures use native timer storage. On the 98 SE and Me route, a nonzero periodic arm on a native timer cancels any pending arm before setting the period. 98 SE needs a guest reading. Me needs a guest reading | The adopted stub routes miniport initialization, arm, cancel and halt as a set, with the same shim-owned storage and arm-time deadlines. Per-arm context and callback rundown are host-tested. Needs a guest reading on 2000 | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table (question 461) |
| `NdisMRegisterUnloadHandler` | A: kept and never called; the host never sets the driver's unload routine, so a hosted miniport is never unloaded | 98 FE and SE: A on the shared path (`NDIS.VXD` lacks the name; the supplement keeps the routine and never calls it); 98 SE: provided on the routed path, called at the driver's unload after the system's (once, when the miniport also put it in the driver's unload entry). Me: the system's own; the routed path uses the stub's, as on 98 SE | the system's own | [0030](../design/0030-ndis-host-and-translators.md) (question 345); [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2.1 |
| `NdisGetPoolFromPacket` | provided | Native export or packet-layout fallback. Packet ownership and ABI need a guest reading on 98 SE and on Me | provided | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table (question 463); `src/ndis/wkn51.c` |
| `NdisDeregisterTdiCallBack` | provided: clears the callbacks `NdisRegisterTdiCallBack` keeps and never calls | N: the transport callback is outside the miniport interface | N: native NDIS owns the registration | [0043](../design/0043-ndis-51-level.md) section 3.1; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table |
| `NdisGetVersion` | 5.1, or 5.0 when capped by `NdisMaxLevel` | 5.0 on the shared path; a per-image opt-in on the routed path, whose runtime lookups use the same override, native, supplement priority as static imports. Needs a guest reading for the complete routed 5.1 contract | a per-image opt-in, with the same lookup priority. Needs a guest reading for the complete routed 5.1 contract | [0043](../design/0043-ndis-51-level.md) section 3.4; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2.1 |
| NDIS 5.1 OIDs (27 of 802.11 in the XP DDK, nine more in WDK 7.1, seven others) | 95: passed. NT 3.1: local answers and addressing sets only. NT 3.50, 3.51 and 4.0: the translator also advertises and forwards supported miniport OIDs outside its local set, with deferred query and set completion, and completes a pending request from its serialized timer. Startup and reconnect use a 1000 ms fallback for supported-list discovery and can use a later successful result. Offload, network power/wake and WMI GUID advertisement are excluded. Host-tested; NT guest readings are owed | not determined | not determined | [0043](../design/0043-ndis-51-level.md) section 3.4; [0030](../design/0030-ndis-host-and-translators.md) section 3.7a |
| Task offload, Plug and Play and power OIDs, WMI | not passed between the hosted miniport and the system; adapters stay at D0 | not determined | not determined | [Release notes](release-notes.md), "Limits of the code" |
| `ArcFilterDprIndicateReceive` | A: returns without effect because the host has no ARCnet filters | the native provider where it exports the name | the system's own | [0043](../design/0043-ndis-51-level.md) section 8 |
| `ArcFilterDprIndicateReceiveComplete` | A: returns without effect because the host has no ARCnet filters | the native provider where it exports the name | the system's own | [0043](../design/0043-ndis-51-level.md) section 8 |
| `FddiFilterDprIndicateReceive` | A: returns without effect because the host has no FDDI filters | 98 SE: the system's own. Me: A, the layer's FDDI filter library (Me's `NDIS.VXD` has none); delivers to the bindings the filter's own `Fddi*` calls made | the system's own | [0043](../design/0043-ndis-51-level.md) section 8; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.3.4 |
| `FddiFilterDprIndicateReceiveComplete` | A: returns without effect because the host has no FDDI filters | 98 SE: the system's own. Me: A, as `FddiFilterDprIndicateReceive` | the system's own | [0043](../design/0043-ndis-51-level.md) section 8; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.3.4 |
| The other 16 `Fddi*` names (create and delete a filter, note and delete an open, adjust, change and query long and short addresses, loopback, the plain receive indications) | held | 98 SE: the system's own. Me: A, the layer's FDDI filter library; a pending address change takes effect at once, and the Dpr and plain forms share one body | the system's own | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.3.4 |
| `TrFilterDprIndicateReceive` | A: returns without effect because the host has no Token Ring filters | the native provider where it exports the name | the system's own | [0043](../design/0043-ndis-51-level.md) section 8 |
| `TrFilterDprIndicateReceiveComplete` | A: returns without effect because the host has no Token Ring filters | the native provider where it exports the name | the system's own | [0043](../design/0043-ndis-51-level.md) section 8 |

On Windows 95 and NT, `WKNDIS.SYS` also answers four names with fixed values (design record 0043, section 3.1; `src/ndis/wkndis.c`): `NdisGetCurrentProcessorCpuUsage` gives 0, `NdisGetCurrentProcessorCounts` gives the tick count for idle and kernel time, and `NdisMPromoteMiniport` and `NdisMSetMiniportSecondary` answer `NDIS_STATUS_NOT_SUPPORTED`. They are outside the 22 names of the gap note, so the README counts leave them out.

The `WKN51` stubs also answer kernel names an XP miniport imports that the system lacks, after the system's own (design record 0044, section 3.2.1; `src/ndis/wkn51kern.c`). `ExFreePoolWithTag`, `InterlockedPopEntrySList`, `InterlockedPushEntrySList` and `IoReuseIrp` are exact. `ZwQuerySystemInformation` on 98 SE and Me is approximate: every class answers `STATUS_INVALID_INFO_CLASS` with nothing written, which for the firmware table class 76 is what XP itself answers; 2000 keeps its own. For an image the stubs load they also answer, as `WKN6R.SYS` does (design record 0119, question 923): `IoWMIOpenBlock` and `IoWMIQueryAllData` as for a block no provider registered (2000 keeps its own), and `KeRegisterBugCheckReasonCallback` refused with FALSE on 98 SE, Me and 2000, the callback never called, its deregistration answering FALSE; `_aulldvrm` and `_chkstk` are exact.

On 98 SE the routed `WKN51` stub also answers two NDIS names approximately (Me and 2000 keep their own): `NdisGetCurrentProcessorCounts` gives the system's up time for both idle and kernel time and processor 0, as `WKNDIS.SYS` does; `NdisMQueryAdapterInstanceName` gives the adapter's `DriverDesc`, with " #2" and on for later adapters of the same driver, or "WKN51 adapter" where the description is missing or longer than 127 characters (design record 0044, section 3.2.1).

On Windows 98 First Edition, `WKN50F.SYS` supplies the one-processor reader-writer lock trio and `NdisMSetMiniportSecondary`, which answers `NDIS_STATUS_NOT_SUPPORTED` for adapter bundles. The implementations of `NdisMInitializeScatterGatherDma` and `NdisMRemoveMiniport` are written and host-tested, and both imports stay refused on First Edition under question 1051, option (b). Publishing either name would let NT-form images that import it load and fault because the First Edition table has no MDL translation. See design record 0044, section 3.3.2.

The surveyed NDIS 5 imports in [record 0044, section 3.3.3](../design/0044-ndis-51-beside-ndis-50.md#333-surveyed-ndis-5-imports-and-their-kernel-companions) have these limits.

| Name | Provider route | Behavior |
| --- | --- | --- |
| `NdisGetCurrentProcessorCounts` | 98 FE | Gives uptime in milliseconds for both counts and processor 0. Idle and busy time are unavailable. |
| `NdisMQueryAdapterInstanceName` | 98 FE | Gives the live adapter's installed Unicode `DriverDesc` without an instance suffix. The caller frees the string with `NdisFreeMemory`. An unusable description returns failure and an empty string structure. |
| `NdisIMCopySendPerPacketInfo` | 98 FE | Copies checksum, IPsec, large-send and classification slots for packets that match the native pool or overflow layout. The 802.1Q slot is beyond the allocation. Other layouts are left untouched. |
| `ZwQuerySystemInformation` | 98 FE | Gives `STATUS_INVALID_INFO_CLASS` and zero return length if requested. The output buffer is untouched. |
| `WmiQueryTraceInformation` | 98 FE, SE, Me | Gives `STATUS_NOT_SUPPORTED` and leaves the output buffer and required byte count untouched. |
| `WmiTraceMessage` | 98 FE, SE, Me | Gives `STATUS_INVALID_HANDLE` without emitting an event. |
| `WmiQueryTraceInformation` | 2000 NDIS 5 adoption | Gives `STATUS_NOT_FOUND` and zero required bytes if requested. |
| `WmiTraceMessage` | 2000 NDIS 5 adoption | Gives success without emitting an event. |

The Windows 98 supplements also cover the following five approximate
names where their detectors find the native import absent. Second Edition
uses the shared table or the adopted `WKN51R` route. Me keeps its own
exports.

| Name | Supplement route | Result and caller behavior |
| --- | --- | --- |
| `NdisMCmRequest` | First Edition, Second Edition shared and adopted | `NDIS_STATUS_FAILURE` (C0000001h) synchronously. The request stays with the caller and no completion runs. |
| `NdisIMCancelInitializeDeviceInstance` | First Edition, Second Edition shared and adopted | Returns `NDIS_STATUS_SUCCESS` (0), as native Me does, with both arguments untouched and no allocation. If a late `MiniportInitialize` arrives for that instance, the driver may see an initialization it believed cancelled. The 9x configuration path normally does not deliver it. |
| `NdisQueryBindInstanceName` | First Edition, Second Edition shared and adopted | `NDIS_STATUS_FAILURE` (C0000001h) with the output descriptor unchanged and no allocated name. |
| `NdisGetReceivedPacket` | First Edition | NULL. A legacy protocol can use lookahead and `NdisTransferData` for the rest. Second Edition and Me use native NDIS on ordinary and adopted native-form paths. Adopted NT-form MDL images cannot bind the import or look up the entry. |
| `NdisCoAssignInstanceName` | First Edition | `NDIS_STATUS_RESOURCES` (C000009Ah) with the VC and output descriptor unchanged and no allocated name. Second Edition and Me use native NDIS. |

First and Second Edition also supply the counted hexadecimal
`NdisClGetProtocolVcContextFromTapiCallId` conversion. The supplement
rejects `Length > MaximumLength` with C0000001h and returns a zero context
for zero length. First Edition's
`NdisSetProtocolFilter` writes `NDIS_STATUS_NOT_SUPPORTED`.
`NdisIMAssociateMiniport` and `NdisReEnumerateProtocolBindings` follow the
Second Edition no-ops.

First and Second Edition refuse named imports of `NdisCoGetTapiCallId`,
`NdisMCmDeleteVc`, `NdisGetDriverHandle` and `NdisMatchPdoWithPacket`.
The full-MAC PE imports `NdisRegisterMac`, `NdisDeregisterMac`,
`NdisRegisterAdapter` and `NdisDeregisterAdapter` remain unavailable
on the 98 family. See [0044](../design/0044-ndis-51-beside-ndis-50.md)
sections 3.2.1 and 3.3.2.

### NDIS 6.20 layer (design record 0085)

The NDIS 6.20 layer (`WKNDIS6.SYS`, `WKN6.SYS`) is exact for the names it serves. The cases below are less than exact, each for a missing system facility or a stated limit; none is a stub that pretends.

| Name or feature | Systems | What is provided | Missing facility | Records |
| --- | --- | --- | --- | --- |
| Offloads and wake patterns | every system below Windows 7 | attributes that advertise them are cleared | the NDIS 5 side has no offload or wake contract to carry them | 0085 section 6 |
| Selective suspend | Route A | accept the revision 1 idle-handler table from minor 30 and keep the adapter at D0 | the NDIS 5 side has no idle contract to carry it | 0085 section 3.11 |
| NDK | Route A | accept disabled NDK attributes and return `NDIS_STATUS_NOT_SUPPORTED` for enabled NDK attributes | the lower provider has no NDK facility | 0085 section 3.11 |
| `NdisMAllocatePort` beyond the default port | every system below Windows 7 | refused | no port or filter model beneath | 0085 section 3.8 |
| Scatter-gather lists and bus data | route B (98 SE, Me) | lists built in bounce pages of the native shared memory, one copy of each send, `NDIS_STATUS_RESOURCES` while the pool is short; bus data through the native slot names where the PDO gives no bus interface, configuration space only | the 98 family has no DMA provider whose lists cover an MDL chain, and `NDIS.VXD` reads only configuration space | 0119 sections 4.10 and 7 |
| `NdisMAllocateSharedMemoryAsync` and `NdisMAllocateSharedMemoryAsyncEx` with a request still queued when the halt begins | routes A, B and C | completed by the halt, before `MiniportHaltEx`, with a NULL address and a zero physical address; a request already running completes as allocated and the halt waits for it | Windows' own order here has not been read; the queued item may sit behind the halt on a worker, so the halt cannot wait for it | 0149 sections 3 and 4 |
| `IoVolumeDeviceToDosName` imported by a routed image | route B (98 SE, Me) | `STATUS_OBJECT_NAME_NOT_FOUND`, no drive letter, the caller's string untouched, as Windows answers with no mount manager | the 98 family has no mount manager and no service that ties a device object to a drive letter | 0119 section 4.3 |
| `ObDereferenceObjectDeferDelete` imported by a routed image | route B (98 SE, Me) | at every IRQL through one of sixteen work items of the stub on the delayed queue, the drop made at `PASSIVE_LEVEL` in the worker; with all sixteen queued, in place in the caller's context and traced | `NTKERN.VXD` has no deferred form | 0119 section 4.3 |
| `NdisMQueryAdapterInstanceName` | route B (98 SE, Me) | returns an allocated copy of `DriverDesc` from the adopted Net class key, within the loader's 126 UTF-16 code unit limit. Free it with `NdisFreeMemory` | the class description supplies the name. Every adapter of one driver gets the same name | 0119 section 4.3 |
| `NdisGetRoutineAddress` | routes A, B and C | the layer's own names, NULL for any other, a native-forward name included | the native lookup would hand out native names that take the native adapter's handles | 0119 section 4.3 |
| `NdisGetSharedDataAlignment` | route B (98 SE, Me) and Windows 2000 | 64 | the system's NDIS exports no such name (on 2000 the kernel has no `KeGetRecommendedSharedDataAlignment`); XP and Server 2003 answer the processor's cache line themselves | 0119 section 4.3; 0043, 0044 |
| `NdisMGetBusData` and `NdisMSetBusData` with `PCI_WHICHSPACE_ROM` | route A | 0 bytes | neither provider reads the expansion ROM, and enabling its decoder on a running function can disable a memory BAR that shares it | 0112 section 3.4 |
| `NdisMQueueDpcEx` and an ISR's targets naming another processor | NT 3.50 on a multiprocessor HAL | the current processor's bit only; another processor is declined | the kernel has no `KeSetTargetProcessorDpc` | 0112 section 3.5 |
| `NdisGetProcessorInformationEx` topology | route A where the thread cannot be moved to each processor | the calling processor's socket, core and thread figures for every processor | no affinity service to run `CPUID` on each processor | 0112 section 3.8 |
| Scatter-gather DMA and shared memory | Windows 95 (route A) with a DMA provider lacking the version 2 operations | `NdisMRegisterScatterGatherDma` answers `NDIS_STATUS_NOT_SUPPORTED` | the provider has no build or calculate operation; the VMM backend's own provider has them (record 0120) | 0112 section 5, 0120 |
| Statistics with no source in `NDIS_STATISTICS_INFO` (alignment errors, collisions) | every system below Windows 7 | answer 0 | the NDIS 6 structure has no such counter | 0085 section 3.6 |
| Direct OID requests | every system below Windows 7 | the handler is kept and never called | the NDIS 5 side sends none | 0085 section 6 |
| Frame copy for non-MDL buffers | Windows 95, 98 first edition, 98 SE, Me | one copy into a host MDL on send and receive | those systems' buffers are not kernel MDLs | 0085 section 3.5 |
| `NdisMNetPnPEvent` events Windows delivers to the bindings above the miniport (`NetEventQueryPower`, `NetEventQueryRemoveDevice`, `NetEventCancelRemoveDevice`, `NetEventPnPCapabilities`, codes 13, 14 and 17, and a successful `NetEventPortActivation` or `NetEventPortDeactivation`) | routes A, B and C | answered with success (the port events with the status Windows answers) and not delivered | the layer has no NDIS 6 binding above the miniport to deliver them to, and the NDIS 5 side has no equivalent | 0085 section 3.7 |
| `NdisMNetPnPEvent` codes 18 to 21 (`NetEventAllowBindsAbove`, `NetEventInhibitBindsAbove`, `NetEventAllowStart`, `NetEventRequirePause`) sent by any image (Windows gives them effect only for a miniport registered at NDIS 6.50 or later) | routes A, B and C | The layer returns success without applying the event. Windows also returns success without applying it for miniports registered below NDIS 6.50. | the layer has no upper filters, protocol bindings or stack start and pause control of its own; these events are above the NDIS 6.20 contract | 0085 section 3.7 |
| Default port (port 0) state of a miniport that controls it | routes A, B and C | activation and deactivation answered as Windows answers them, except that an activation payload shorter than the port record through its port number is refused (Windows reads it unchecked); the state gates nothing else (sends, receives, OID requests and authentication settings carry on the same) | port-aware admission of sends, receives and requests, and per-port authentication state (the layer hosts no port model); not reached by the measured images, since the miniports among them that control the default port are 802.11 ones and are refused at initialize; an 802.3 image may set the flag, is admitted and reaches it with nothing gated | 0085 section 3.7 |
| Send buffers across reset or withdrawal | routes A, B and C when the lower provider can reclaim the send storage independently | copy the frame before sending so the lower packet can complete while the image still owns its NBL | the lower provider cannot extend the lifetime of borrowed MDLs and their backing bytes | 0085 sections 3.5 and 3.8a |
| `NdisSetTimerObject` | routes A, B and C | convert the due time to a relative delay in whole milliseconds and re-arm a one-shot for a period | the NDIS 5 timer takes a relative millisecond delay | 0085 section 3.8 |
| `NdisRegisterDeviceEx` with a security descriptor or class GUID | routes A, B and C with only the NDIS 5 device-registration provider | refuse the request | `NdisMRegisterDevice` cannot apply the requested security descriptor or class GUID | 0085 section 3.8 |
| `NdisWriteErrorLogEntry` | NT 3.1 to 4.0 and Windows 95 when hosted by `WKNDIS.SYS` | forward the error code and its values; the lower host emits a debug message with the code | the lower host provides no persistent NDIS error log record | 0085 section 3.2 |
| Speed-only `NDIS_STATUS_LINK_STATE` | Route A system translators | keep the current speed available through `OID_GEN_LINK_SPEED` and deliver the legacy indication to hosted clients that accept it | the existing system translators filter the legacy speed indication | 0085 section 3.7 |
| `NdisGetCurrentProcessorCounts` | route A and any NT routed stub on the clock fallback, and the 98 family | idle and kernel-plus-user both equal interrupt time in clock ticks. The index is the current processor where available and 0 on the 98 family | idle and busy accounting is unavailable on this path. The 98 companion omits names served by the layer, including this name on Me, and the stub cannot look up the native name at run time | 0119 processor-counts amendment |
| `NdisGroupMaxProcessorCount` | routes A, B and C | the active processor count | the layer counts the processors present at its start and has no hot-added processor to count | 0119, easy-names amendment |
| The processor and group names (`NdisActiveGroupCount` and the rest of record 0119, easy-names amendment) on more than 32 processors | XP x64 and Server 2003 x64 (route C) above 32 processors | the first 32 processors (the layer keeps 32 per group, as its DPC targets do) | none: a limit of the layer, which serves one group | 0118, 0119, easy-names amendment |
| `NdisGetProcessorInformation` and `NdisGetRssProcessorInformation` | routes A, B and C | the topology of `NdisGetProcessorInformationEx`; every active processor offered for receive-side scaling, in order, from node 0 with preference 0 | the layer has no NUMA node or receive-side-scaling processor set of its own; the NDIS 5 side never asks for receive-side scaling | 0119, easy-names amendment |
| `NdisGetHypervisorInfo` | routes A, B and C | no hypervisor present, partition type unknown | the layer does not look for a hypervisor | 0119, easy-names amendment |
| `NdisGetNetBufferListProtocolId` | routes A, B and C | the low nibble of the frame-type slot when set, otherwise `NDIS_PROTOCOL_ID_DEFAULT` (0) | hosted pools have only the zero default, including on translated sends | 0119, list, buffer and object helpers amendment |
| `NdisSetCoalescableTimerObject` | routes A, B and C | `NdisSetTimerObject` with the tolerance not used: the timer runs at its due time, which the tolerance allows | as `NdisSetTimerObject` above | 0119, easy-names amendment |
| `NdisSetPeriodicTimer` | route A where the kernel's `KeSetTimerEx` is not found by `MmGetSystemRoutineAddress` | one firing, through the lower `NdisSetTimer` | no kernel service that arms a periodic timer | 0119, easy-names amendment |
| `NdisFreeMemoryWithTag`, `NdisFreeMemoryWithTagPriority` | 98 SE and Me (route B) | a block of the system's `NdisAllocateMemoryWithTag` given back to `NDIS.VXD`'s `NdisFreeMemory` with length 0, or to the route's reserve | the names carry no length, which `NDIS.VXD`'s free takes | 0119, easy-names amendment, question 1047 |
| `NdisAllocateMemoryWithTagPriority` | routes B and C | the layer keeps a separate record for each block, so each of the three frees finds the block's allocator | a block of the system's tagged allocator is freed differently; an image that writes past its block no longer hides the block from the layer's free | 0119, easy-names amendment, question 1047 |
| `NdisGetCurrentProcessorCpuUsage` | route A, and route C if the native export is unavailable | write 0 to the caller's usage output | route A lacks CPU-usage accounting, and route C uses the fallback when its native resolver cannot bind the name | 0119 spin-lock and CPU-usage amendment |
| `NdisAllocateMemory` | route A | ordinary requests use nonpaged pool; contiguous and noncached requests fail | the legacy provider ignores the physical ceiling and does not supply those allocation types | 0119, coverage phase 2 |
| `NdisCompareAnsiString` | 98 SE and Me (route B) | compares counted bytes and folds ASCII letters for an insensitive comparison | case conversion for other byte values is unavailable | 0119, coverage phase 2 |
| `NdisCompareUnicodeString` | 98 SE and Me (route B) | compares counted Unicode with the host's `RtlCompareUnicodeString` | insensitive comparisons use the host's case repertoire | 0119, coverage phase 2 |
| `NdisUpcaseUnicodeString` | 98 SE and Me (route B) | writes into caller storage using the layer's XP simple uppercase table | the mapping is fixed to that table | 0119, coverage phase 2 |
| `NdisAllocateNetBufferMdlAndData` | routes A, B and C | the standalone entry contains the NET_BUFFER and backing bytes, and a separate private MDL is allocated on each checkout | allocating the MDL can fail even when a cached entry is available | 0119, list, buffer and object helpers amendment |
| `NdisCopySendNetBufferListInfo` | routes A, B and C | copies the WDK 7.1 send slots and writes the effective protocol ID into the low nibble of the destination frame-type slot, preserving its other bits | hosted pool defaults are zero and the layer has no Windows NDIS tracing state | 0119, list, buffer and object helpers amendment |
| `NdisCopyReceiveNetBufferListInfo` | routes A, B and C | copies the WDK 7.1 receive slots as borrowed values | the layer has no Windows NDIS tracing state | 0119, list, buffer and object helpers amendment |
| `NdisAllocateCloneOidRequest` | routes A, B and C | accepts a live hosted miniport handle and returns a revision 1 clone from a valid revision 1 or 2 source, sharing the original information buffer | the revision 1 clone drops the revision 2 switch and virtual-port selectors. The layer has no filter or protocol dispatch for the clone | 0119, list, buffer and object helpers amendment |
| `NdisFreeCloneOidRequest` | routes A, B and C | frees a live hosted clone with its original source handle value, including after the adapter has been removed. The original owner keeps the information buffer valid through the clone's last use | the layer owns only clones allocated for hosted miniport handles | 0119, list, buffer and object helpers amendment |
| `NdisAllocateGenericObject` | routes A, B and C | sets Header.Size to the total allocation size, associates the driver object and leaves Caller and CallersCaller zero | the size follows the Windows 7 x86 implementation, while the structure documentation gives the fixed size. The layer does not collect the call sites. `NdisAllocateTimerObject` and `NdisAllocateIoWorkItem` refuse a generic object as their `NdisHandle`. Support is deferred to release 2 | 0119, list, buffer and object helpers amendment |
| `NdisGetPacketFromNetBufferList` | routes A, B and C | always returns NULL, as observed on Windows 7 x86 | Server 2003 can return a native NDIS 5 packet wrapper. The native x64 call contract is unverified | 0119, list, buffer and object helpers amendment |
| `NdisAcquireReadWriteLock` | route B, 98 SE and Me | the route's own form: raises to DISPATCH_LEVEL when called below it, keeps the entry level in the caller's `LOCK_STATE` and writes the write flag there, as 98 SE's own acquire does; the caller's lock storage stays the system's | readers and writers are not counted: one processor at DISPATCH_LEVEL is the exclusion, so a write asked while the same processor holds the lock, which NT would wait on without end, returns at once. The system's acquire does not raise the IRQL | 0119, route B reader-writer and spin locks amendment |
| `NdisReleaseReadWriteLock` | route B, 98 SE and Me | the route's own form: restores the entry level kept by the matching acquire when it is below DISPATCH_LEVEL | as the acquire; the system's release does nothing | 0119, route B reader-writer and spin locks amendment |
| `NdisDprAcquireReadWriteLock` | routes A, B and C, except 98 First Edition | acquires the provider's initialized NDIS 5 lock using the ordinary acquire; on 98 SE and Me the route's own ordinary form, which at DISPATCH_LEVEL changes no IRQL | the ordinary entry saves the entry IRQL. Calls below DISPATCH_LEVEL are outside the Dpr contract and still use the matched ordinary pair. The 98 First Edition supplement's lock does not qualify for the DPC entries | 0119, locks, interrupts, names and shared memory amendment |
| `NdisDprReleaseReadWriteLock` | routes A, B and C, except 98 First Edition | releases the same provider's NDIS 5 lock using the ordinary release with the matching state; on 98 SE and Me the route's own ordinary form | the ordinary entry restores the saved entry IRQL. The 98 First Edition supplement's lock does not qualify for the DPC entries | 0119, locks, interrupts, names and shared memory amendment |
| `NdisMQueueDpc` | routes A, B and C | translates the 32-bit group-0 mask to the shared queue, with message 0 through DIRQL. Returns successful insertion bits | line interrupts only, at most 32 processors. Route B serves CPU 0 and systems without a target service serve the current processor only | 0119, locks, interrupts, names and shared memory amendment |
| `NdisMRequestDpc` | routes A, B and C | returns zero without queueing, as observed on Windows 7 x86 | Server 2003 x86 queues work. The x64 native call contract is unverified | 0119, locks, interrupts, names and shared memory amendment |
| `NdisMDirectOidRequestComplete` | routes A, B and C | traces and ignores the completion without touching ordinary OID requests | the layer issues no direct OIDs | 0119, locks, interrupts, names and shared memory amendment |
| `NdisAllocateBufferPool` | route A | WKNDIS returns a common sentinel and allocates no descriptor reserve. The requested count does not limit allocation. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisFreeBufferPool` | route A | WKNDIS uses a common sentinel and has no per-pool reserve to release. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisAllocateBuffer` | route A | WKNDIS allocates an MDL directly from kernel pool. It does not draw from the caller's descriptor pool. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisFreeBuffer` | route A | WKNDIS frees the MDL to kernel pool. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisAllocatePacketPool` | route A | WKNDIS records the limit and allocates each packet on demand. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisAllocatePacketPoolEx` | route A | WKNDIS records one combined descriptor limit. Packet storage is allocated on demand for ordinary and overflow slots. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisAllocatePacket` | route A | Allocation can fail under pool pressure even below the configured descriptor limit. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisDprAllocatePacket` | route A | WKNDIS shares the on-demand allocation path with NdisAllocatePacket. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisDprAllocatePacketNonInterlocked` | route A | WKNDIS uses the same locked on-demand allocator as NdisAllocatePacket. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisDprFreePacket` | route A | WKNDIS returns the packet storage to kernel pool. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisDprFreePacketNonInterlocked` | route A | WKNDIS takes the pool lock and returns the packet storage to kernel pool. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisFreePacket` | route A | WKNDIS releases the packet to kernel pool. Pool usage is decremented. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisFreePacketPool` | route A | WKNDIS frees only pool metadata after the caller has freed its packets. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisPacketSize` | route A | Reports the bytes in WKNDIS's packet layout. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisCopyBuffer` | route A | WKNDIS builds a new MDL over the resident alias and observes the direct-pool allocation rules of NdisAllocateBuffer. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisIMGetCurrentPacketStack` | route A | WKNDIS reports no current stack and clears the remaining flag because there is no intermediate binding stack. | WKNDIS provides the NDIS 5 host implementation | 0085 section 13 |
| `NdisIfRegisterProvider` | routes A, B and C | Stores a layer-local provider and its context. No system consumer discovers it or calls its query/set callbacks. | layer-local interface registry | 0085 section 13 |
| `NdisIfDeregisterProvider` | routes A, B and C | Removes the layer-local provider after its interfaces have been deregistered. | layer-local interface registry | 0085 section 13 |
| `NdisIfRegisterInterface` | routes A, B and C | Registers a reserved LUID in the layer, assigns the lowest free nonzero index and keeps the provider context. It does not publish interface metadata to the system. | layer-local interface registry | 0085 section 13 |
| `NdisIfDeregisterInterface` | routes A, B and C | Removes the layer entry and its stack edges. The caller still owns the LUID reservation. | layer-local interface registry | 0085 section 13 |
| `NdisIfAllocateNetLuidIndex` | routes A, B and C | Reserves the lowest free 24-bit index for the type in this layer instance. Reservations have no persistence. | layer-local interface registry | 0085 section 13 |
| `NdisIfFreeNetLuidIndex` | routes A, B and C | Releases an unused layer-local reservation for reuse. A missing or registered reservation returns STATUS_INVALID_PARAMETER. | layer-local interface registry | 0085 section 13 |
| `NdisIfGetInterfaceIndexFromNetLuid` | routes A, B and C | Converts registered layer-local interfaces. An unknown LUID returns STATUS_OBJECT_NAME_NOT_FOUND. | layer-local interface registry | 0085 section 13 |
| `NdisIfGetNetLuidFromInterfaceIndex` | routes A, B and C | Converts registered layer-local interfaces. An unknown index returns STATUS_OBJECT_NAME_NOT_FOUND. | layer-local interface registry | 0085 section 13 |
| `NdisIfAddIfStackEntry` | routes A, B and C | Adds an edge between registered layer interfaces. It reports duplicates and checks the two endpoints. No system consumer sees these relationships. | layer-local interface registry | 0085 section 13 |
| `NdisIfDeleteIfStackEntry` | routes A, B and C | Removes the matching layer-local edge if present. | layer-local interface registry | 0085 section 13 |
| `NdisAllocateCloneNetBufferList` | routes A, B and C | Keep SourceHandle and copy the original interface index when the WFP slot is clear and the value fits in 32 bits. Other information slots start clear. Omitted pools report NULL. With private partial MDLs, offsets are relative to the new chain. When the caller's list pool has a nonzero context size, the clone, fragment or reassembled list starts with that pool's initial NET_BUFFER_LIST_CONTEXT; Windows documents the clone without one. | The layer has no WFP state or metadata ownership contract. The private chain describes only the visible bytes. | 0119, hard-names amendment |
| `NdisFreeCloneNetBufferList` | routes A, B and C | Release recorded output allocations even after the data start moves. The allocation record identifies borrowed MDLs. | The layer uses the recorded ownership even when the caller supplies different free flags. | 0119, hard-names amendment |
| `NdisAllocateFragmentNetBufferList` | routes A, B and C | SourceHandle starts clear. Copy the original interface index when the WFP slot is clear and the value fits in 32 bits. Other information slots start clear. Omitted pools report NULL. | The layer has no WFP state or metadata ownership contract. | 0119, hard-names amendment |
| `NdisFreeFragmentNetBufferList` | routes A, B and C | Release the recorded output allocations even after the data start moves. | The layer uses the recorded ownership even when the caller supplies a different delta or flags. | 0119, hard-names amendment |
| `NdisAllocateReassembledNetBufferList` | routes A, B and C | SourceHandle starts clear. Copy the original interface index when the WFP slot is clear and the value fits in 32 bits. Other information slots start clear. Omitted pools report NULL. | The layer has no WFP state or metadata ownership contract. | 0119, hard-names amendment |
| `NdisFreeReassembledNetBufferList` | routes A, B and C | Release the recorded output allocations even after the data start moves. | The layer uses the recorded ownership even when the caller supplies a different delta or flags. | 0119, hard-names amendment |
| `NdisBuildScatterGatherList` | routes A, B and C | Supports a hosted miniport adapter's current DMA registration, the default receive queue and ordinary caller storage at pointer alignment (4 bytes on x86, 8 on x64; storage less aligned is refused with `NDIS_STATUS_INVALID_PARAMETER`). Route B maps through its finite pool of 32-bit bounce pages. Route C returns `NDIS_STATUS_NOT_SUPPORTED` when the HAL has only version-1 list operations, as on Windows 2000. | No dedicated shared-memory queue provider. Routes A and C refuse page frames beyond the registered address width before submission. Version-1 HALs own the list they build. | 0119, hard-names amendment |
| `NdisFreeScatterGatherList` | routes A, B and C | Match the original adapter and list address, including across DMA deregistration while the adapter is live. Return the mapping with the original build direction. Ignore a free with no matching live mapping. | Caller storage and MDLs stay live through the matching free. Mappings apply only within the adapter lifetime. | 0119, hard-names amendment |
| `NdisMConfigMSIXTableEntry` | routes A, B and C | Valid Set, Mask and Unmask requests return `NDIS_STATUS_NOT_SUPPORTED`. Malformed headers, operations or NULL handles return `NDIS_STATUS_INVALID_PARAMETER`. | Every route serves line interrupts only and grants no MSI-X table. Above DISPATCH_LEVEL the refusal skips live handle lookup. | 0119, hard-names amendment |

On route A the hosted library is pinned and the interface registry is freed
only at system shutdown. Each image must deregister its own interfaces and
providers before it unloads. On routes B and C the registry is freed when
the layer unloads.

On route C (Windows 2000, XP and Server 2003, x86 and x64) the retail
`NDIS.SYS` exports `NdisCompareAnsiString`, `NdisCompareUnicodeString`,
`NdisEqualString`, `NdisInitAnsiString`, `NdisInitUnicodeString` and
`NdisInterlockedAddLargeInterger` only as forwarders to the kernel, and has no
`NdisFreeString` or `NdisStallExecution`. The route answers the six with the
kernel routines the forwarders name and the two with the bodies of the
`ndis.h` macros (`NdisFreeMemory` of the string's buffer,
`KeStallExecutionProcessor`). This is the system's own behaviour, not an
approximation. It is listed here because converted images that import these
names were refused on route C before (record 0119, coverage phase 2).

On route B (the 98 family) the stall routines `KeStallExecutionProcessor` and `NdisStallExecution` may now wait: at PASSIVE_LEVEL, after each 10 ms of stalls the routine blocks for 1 ms so that other threads can run (record 0119, amendment "Stall polls at PASSIVE_LEVEL").

Reading status of the helper names: the seven NDIS 5.1 helper names that `WKNDIS.SYS` serves on Windows 95 and NT 3.1 to 4.0 (`NdisIMCopySendCompletePerPacketInfo` and the ARCnet, FDDI and Token Ring receive indications) and the NDIS 6.20 library helper names of record 0085, section 13 (the packet, buffer and pool names on route A and the `NdisIf*` interface names on routes A, B and C) are host-tested and not read in a guest.

#### NDIS 6.20 names, by route

The names an NDIS 6.20 miniport built for Windows 7 can import from `NDIS.SYS` and the layer answers, by route. The served set is the code's: route A binds through `WKNDIS6.SYS`'s lookup (`Wk6Lookup`, `src/ndis/wkndis6.c`) and, for the names that take no handle, the lower provider (`Wk6LookupForImage`, `src/ndis/wkn6lookup.h`); routes B and C bind through `WKN6.SYS`'s one resolver (`WkN6Exports` and `sysNativeNames`, `src/ndis/wkn6sys.c`; `WKN6R.SYS` on the 98 family). A name in none of them is not listed here and is refused: the image does not load (record [0085](../design/0085-ndis-620-miniports.md), section 3.2). The level is gated by the system and its bitness only.

| Cell | Meaning |
| --- | --- |
| `S` | served, as Windows does it where the system gives the facility (record 0085, section 3.8, "Exactness") |
| `L` | served less than exactly: its row is in the [NDIS 6.20 layer table](#ndis-620-layer-design-record-0085) |
| `R` | refused: the route's resolver has no such name, and an image that imports it does not load |
| `N` | the layer does not load on this system in v1.3 |

Route A is Windows 95 and NT 3.1 to 4.0 (`WKNDIS6.SYS` over `WKNDIS.SYS`); route B is the 98 family (`WKN6R.SYS`; on 98 First Edition the route is designed in record [0128](../design/0128-ndis6-route-b-98-first-edition.md) and not built, so the layer does not load there); route C is Windows 2000, XP and Server 2003 x86 and XP x64 and Server 2003 x64 (`WKN6.SYS`). Windows Vista (route D) binds the native NDIS 6.0 exports through the adoption layer and is not tabulated.

| Name | A: 95 | A: NT 3.1 to 4.0 | B: 98 FE | B: 98 SE, Me | C: 2000, XP, 2003 | C: XP x64, 2003 x64 |
| --- | --- | --- | --- | --- | --- | --- |
| `NdisAcquireReadWriteLock` | S | S | N | L | S | S |
| `NdisAcquireRWLockRead` | S | S | N | S | S | S |
| `NdisAcquireRWLockWrite` | S | S | N | S | S | S |
| `NdisAcquireSpinLock` | S | S | N | S | S | S |
| `NdisActiveGroupCount` | S | S | N | S | S | S |
| `NdisAdjustNetBufferCurrentMdl` | S | S | N | S | S | S |
| `NdisAdvanceNetBufferDataStart` | S | S | N | S | S | S |
| `NdisAdvanceNetBufferListDataStart` | S | S | N | S | S | S |
| `NdisAllocateIoWorkItem` | S | S | N | S | S | S |
| `NdisAllocateMdl` | S | S | N | S | S | S |
| `NdisAllocateMemory` | L | L | N | S | S | S |
| `NdisAllocateMemoryWithTag` | S | S | N | S | S | S |
| `NdisAllocateMemoryWithTagPriority` | S | S | N | S | S | S |
| `NdisAllocateNetBuffer` | S | S | N | S | S | S |
| `NdisAllocateNetBufferAndNetBufferList` | S | S | N | S | S | S |
| `NdisAllocateNetBufferList` | S | S | N | S | S | S |
| `NdisAllocateNetBufferListPool` | S | S | N | S | S | S |
| `NdisAllocateNetBufferPool` | S | S | N | S | S | S |
| `NdisAllocateRWLock` | S | S | N | S | S | S |
| `NdisAllocateSpinLock` | S | S | N | S | S | S |
| `NdisAllocateTimerObject` | S | S | N | S | S | S |
| `NdisAnsiStringToUnicodeString` | S | S | N | S | S | S |
| `NdisCancelTimer` | S | S | N | S | S | S |
| `NdisCancelTimerObject` | S | S | N | S | S | S |
| `NdisCloseConfiguration` | S | S | N | S | S | S |
| `NdisCloseFile` | S | S | N | S | S | S |
| `NdisCompareAnsiString` | S | S | N | L | S | S |
| `NdisCompareUnicodeString` | S | S | N | L | S | S |
| `NdisConvertNdisStatusToNtStatus` | S | S | N | R | R | R |
| `NdisConvertNtStatusToNdisStatus` | S | S | N | R | R | R |
| `NdisCopyFromNetBufferToNetBuffer` | S | S | N | S | S | S |
| `NdisCurrentGroupAndProcessor` | S | S | N | S | S | S |
| `NdisCurrentProcessorIndex` | S | S | N | S | S | S |
| `NdisDeregisterDeviceEx` | S | S | N | S | S | S |
| `NdisDprAcquireSpinLock` | S | S | N | S | S | S |
| `NdisDprReleaseSpinLock` | S | S | N | S | S | S |
| `NdisEqualString` | S | S | N | S | S | S |
| `NdisFreeIoWorkItem` | S | S | N | S | S | S |
| `NdisFreeMdl` | S | S | N | S | S | S |
| `NdisFreeMemory` | S | S | N | S | S | S |
| `NdisFreeMemoryWithTag` | S | S | N | L | S | S |
| `NdisFreeMemoryWithTagPriority` | S | S | N | L | S | S |
| `NdisFreeNetBuffer` | S | S | N | S | S | S |
| `NdisFreeNetBufferList` | S | S | N | S | S | S |
| `NdisFreeNetBufferListPool` | S | S | N | S | S | S |
| `NdisFreeNetBufferPool` | S | S | N | S | S | S |
| `NdisFreeRWLock` | S | S | N | S | S | S |
| `NdisFreeSpinLock` | S | S | N | S | S | S |
| `NdisFreeString` | R | R | N | S | S | S |
| `NdisFreeTimerObject` | S | S | N | S | S | S |
| `NdisGetCurrentProcessorCounts` | L | L | N | L | S | S |
| `NdisGetCurrentProcessorCpuUsage` | L | L | N | S | S | S |
| `NdisGetCurrentSystemTime` | S | S | N | S | S | S |
| `NdisGetDeviceReservedExtension` | S | S | N | S | S | S |
| `NdisGetHypervisorInfo` | L | L | N | L | L | L |
| `NdisGetNetBufferListProtocolId` | L | L | N | L | L | L |
| `NdisGetPoolFromNetBuffer` | S | S | N | S | S | S |
| `NdisGetPoolFromNetBufferList` | S | S | N | S | S | S |
| `NdisGetProcessorInformation` | L | L | N | L | L | L |
| `NdisGetProcessorInformationEx` | L | L | N | S | S | S |
| `NdisGetRssProcessorInformation` | L | L | N | L | L | L |
| `NdisGetSystemUpTime` | S | S | N | S | S | S |
| `NdisGetSystemUpTimeEx` | S | S | N | S | S | S |
| `NdisGetVersion` | S | S | N | S | S | S |
| `NdisGroupActiveProcessorCount` | S | S | N | S | S | S |
| `NdisGroupActiveProcessorMask` | S | S | N | S | S | S |
| `NdisGroupMaxProcessorCount` | L | L | N | L | L | L |
| `NdisInitAnsiString` | S | S | N | S | S | S |
| `NdisInitializeEvent` | S | S | N | S | S | S |
| `NdisInitializeReadWriteLock` | S | S | N | S | S | S |
| `NdisInitializeString` | S | S | N | S | S | S |
| `NdisInitializeTimer` | S | S | N | S | S | S |
| `NdisInitUnicodeString` | S | S | N | S | S | S |
| `NdisMAllocateNetBufferSGList` | S | S | N | L | S | S |
| `NdisMAllocatePort` | L | L | N | L | L | L |
| `NdisMAllocateSharedMemory` | S | S | N | S | S | S |
| `NdisMAllocateSharedMemoryAsync` | L | L | N | L | L | L |
| `NdisMAllocateSharedMemoryAsyncEx` | L | L | N | L | L | L |
| `NdisMapFile` | S | S | N | S | S | S |
| `NdisMaxGroupCount` | S | S | N | S | S | S |
| `NdisMCancelTimer` | S | S | N | S | S | S |
| `NdisMDeregisterInterruptEx` | S | S | N | S | S | S |
| `NdisMDeregisterIoPortRange` | S | S | N | S | S | S |
| `NdisMDeregisterMiniportDriver` | S | S | N | S | S | S |
| `NdisMDeregisterScatterGatherDma` | S | S | N | S | S | S |
| `NdisMFreeNetBufferSGList` | S | S | N | S | S | S |
| `NdisMFreePort` | S | S | N | S | S | S |
| `NdisMFreeSharedMemory` | S | S | N | S | S | S |
| `NdisMGetBusData` | L | L | N | L | S | S |
| `NdisMGetDeviceProperty` | S | S | N | S | S | S |
| `NdisMIdleNotificationComplete` | L | L | N | S | S | S |
| `NdisMIdleNotificationCompleteEx` | L | L | N | R | R | R |
| `NdisMIdleNotificationConfirm` | L | L | N | S | S | S |
| `NdisMIndicateReceiveNetBufferLists` | S | S | N | S | S | S |
| `NdisMIndicateStatusEx` | S | S | N | S | S | S |
| `NdisMInitializeTimer` | S | S | N | S | S | S |
| `NdisMMapIoSpace` | S | S | N | S | S | S |
| `NdisMNetPnPEvent` | L | L | N | L | L | L |
| `NdisMOidRequestComplete` | S | S | N | S | S | S |
| `NdisMPauseComplete` | S | S | N | S | S | S |
| `NdisMQueueDpcEx` | S | L | N | S | S | S |
| `NdisMRegisterInterruptEx` | S | S | N | S | S | S |
| `NdisMRegisterIoPortRange` | S | S | N | S | S | S |
| `NdisMRegisterMiniportDriver` | S | S | N | S | S | S |
| `NdisMRegisterScatterGatherDma` | S | S | N | L | S | S |
| `NdisMRemoveMiniport` | S | S | N | S | S | S |
| `NdisMResetComplete` | S | S | N | S | S | S |
| `NdisMResetMiniport` | S | S | N | R | R | R |
| `NdisMRestartComplete` | S | S | N | S | S | S |
| `NdisMSendNetBufferListsComplete` | S | S | N | S | S | S |
| `NdisMSetBusData` | L | L | N | L | S | S |
| `NdisMSetMiniportAttributes` | S | S | N | S | S | S |
| `NdisMSetPeriodicTimer` | S | S | N | S | S | S |
| `NdisMSetTimer` | S | S | N | S | S | S |
| `NdisMSleep` | S | S | N | S | S | S |
| `NdisMSynchronizeWithInterruptEx` | S | S | N | S | S | S |
| `NdisMUnmapIoSpace` | S | S | N | S | S | S |
| `NdisOpenConfigurationEx` | S | S | N | S | S | S |
| `NdisOpenConfigurationKeyByIndex` | S | S | N | S | S | S |
| `NdisOpenConfigurationKeyByName` | S | S | N | S | S | S |
| `NdisOpenFile` | S | S | N | S | S | S |
| `NdisProcessorIndexToNumber` | S | S | N | S | S | S |
| `NdisProcessorNumberToIndex` | S | S | N | S | S | S |
| `NdisQueryNetBufferPhysicalCount` | S | S | N | S | S | S |
| `NdisQueueIoWorkItem` | S | S | N | S | S | S |
| `NdisReadConfiguration` | S | S | N | S | S | S |
| `NdisReadNetworkAddress` | S | S | N | S | S | S |
| `NdisRegisterDeviceEx` | L | L | N | L | L | L |
| `NdisReleaseReadWriteLock` | S | S | N | L | S | S |
| `NdisReleaseRWLock` | S | S | N | S | S | S |
| `NdisReleaseSpinLock` | S | S | N | S | S | S |
| `NdisResetEvent` | S | S | N | S | S | S |
| `NdisRetreatNetBufferDataStart` | S | S | N | S | S | S |
| `NdisRetreatNetBufferListDataStart` | S | S | N | S | S | S |
| `NdisSetCoalescableTimerObject` | L | L | N | L | L | L |
| `NdisSetEvent` | S | S | N | S | S | S |
| `NdisSetOptionalHandlers` | S | S | N | S | S | S |
| `NdisSetPeriodicTimer` | L | L | N | S | S | S |
| `NdisSetTimer` | S | S | N | S | S | S |
| `NdisSetTimerObject` | L | L | N | L | L | L |
| `NdisStallExecution` | R | R | N | S | S | S |
| `NdisSystemActiveProcessorCount` | S | S | N | S | S | S |
| `NdisSystemProcessorCount` | S | S | N | R | R | R |
| `NdisUnicodeStringToAnsiString` | S | S | N | S | S | S |
| `NdisUnmapFile` | S | S | N | S | S | S |
| `NdisUpcaseUnicodeString` | S | S | N | L | S | S |
| `NdisWaitEvent` | S | S | N | S | S | S |
| `NdisWriteConfiguration` | S | S | N | S | S | S |
| `NdisWriteErrorLogEntry` | L | L | N | S | S | S |
| `NdisAllocateNetBufferListContext` | S | S | N | S | S | S |
| `NdisFreeNetBufferListContext` | S | S | N | S | S | S |
| `NdisAllocateNetBufferMdlAndData` | L | L | N | L | L | L |
| `NdisCopySendNetBufferListInfo` | L | L | N | L | L | L |
| `NdisCopyReceiveNetBufferListInfo` | L | L | N | L | L | L |
| `NdisAllocateCloneOidRequest` | L | L | N | L | L | L |
| `NdisFreeCloneOidRequest` | L | L | N | L | L | L |
| `NdisAllocateGenericObject` | L | L | N | L | L | L |
| `NdisFreeGenericObject` | S | S | N | S | S | S |
| `NdisGetPacketFromNetBufferList` | L | L | N | L | L | L |
| `NdisDprAcquireReadWriteLock` | L | L | N | L | L | L |
| `NdisDprReleaseReadWriteLock` | L | L | N | L | L | L |
| `NdisMQueueDpc` | L | L | N | L | L | L |
| `NdisMRequestDpc` | L | L | N | L | L | L |
| `NdisMQueryAdapterInstanceName` | L | L | N | L | L | L |
| `NdisMDirectOidRequestComplete` | L | L | N | L | L | L |
| `NDIS_BUFFER_TO_SPAN_PAGES` | S | S | N | R | S | S |
| `NdisAdjustBufferLength` | S | S | N | R | S | S |
| `NdisBufferLength` | S | S | N | R | S | S |
| `NdisBufferVirtualAddress` | S | S | N | R | S | S |
| `NdisGetBufferPhysicalArraySize` | S | S | N | R | S | S |
| `NdisGetFirstBufferFromPacket` | S | S | N | R | S | S |
| `NdisGetFirstBufferFromPacketSafe` | S | S | N | R | R/S/S | S |
| `NdisGetPacketCancelId` | S | S | N | R | R/S/S | S |
| `NdisPacketSize` | L | L | N | R | R/S/S | S |
| `NdisQueryBuffer` | S | S | N | R | S | S |
| `NdisQueryBufferOffset` | S | S | N | R | S | S |
| `NdisQueryBufferSafe` | S | S | N | R | S | S |
| `NdisSetPacketCancelId` | S | S | N | R | R/S/S | S |
| `NdisSetPacketStatus` | R | R | N | R | R | R |
| `NdisUnchainBufferAtBack` | S | S | N | R | S | S |
| `NdisUnchainBufferAtFront` | S | S | N | R | S | S |
| `NdisAllocateBuffer` | L | L | N | R | S | S |
| `NdisAllocateBufferPool` | L | L | N | R | S | S |
| `NdisAllocatePacket` | L | L | N | R | S | S |
| `NdisAllocatePacketPool` | L | L | N | R | S | S |
| `NdisAllocatePacketPoolEx` | L | L | N | R | S | S |
| `NdisDprAllocatePacket` | L | L | N | R | S | S |
| `NdisDprAllocatePacketNonInterlocked` | L | L | N | R | S | S |
| `NdisDprFreePacket` | L | L | N | R | S | S |
| `NdisDprFreePacketNonInterlocked` | L | L | N | R | S | S |
| `NdisFreeBuffer` | L | L | N | R | S | S |
| `NdisFreeBufferPool` | L | L | N | R | S | S |
| `NdisFreePacket` | L | L | N | R | S | S |
| `NdisFreePacketPool` | L | L | N | R | S | S |
| `NdisGetPoolFromPacket` | S | S | N | R | R/S/S | S |
| `NdisPacketPoolUsage` | S | S | N | R | S | S |
| `NdisSetPacketPoolProtocolId` | S | S | N | R | S | S |
| `NdisInterlockedAddLargeInterger` | S | S | N | R | S | S |
| `NdisInterlockedAddUlong` | S | S | N | S | S | S |
| `NdisInterlockedDecrement` | S | S | N | S | S | S |
| `NdisInterlockedIncrement` | S | S | N | S | S | S |
| `NdisInterlockedInsertHeadList` | S | S | N | S | S | S |
| `NdisInterlockedInsertTailList` | S | S | N | S | S | S |
| `NdisInterlockedPopEntryList` | S | S | N | S | S | S |
| `NdisInterlockedPushEntryList` | S | S | N | S | S | S |
| `NdisInterlockedRemoveHeadList` | S | S | N | S | S | S |
| `NdisCopyBuffer` | L | L | N | R | S | S |
| `NdisCopyFromPacketToPacket` | S | S | N | R | S | S |
| `NdisCopyFromPacketToPacketSafe` | S | S | N | R | R/S/S | S |
| `NdisIMCopySendPerPacketInfo` | S | S | N | R | S | S |
| `NdisIMCopySendCompletePerPacketInfo` | S | S | N | R | S | S |
| `NdisIMGetCurrentPacketStack` | L | L | N | R | R/S/S | S |
| `NdisScheduleWorkItem` | S | S | N | S | S | S |
| `NdisSetTimerEx` | S | S | N | R | R | R |
| `NdisGeneratePartialCancelId` | S | S | N | R | R/S/S | S |
| `NdisWriteEventLogEntry` | R | R | N | R | R | R |
| `NdisIfRegisterProvider` | L | L | N | L | L | L |
| `NdisIfDeregisterProvider` | L | L | N | L | L | L |
| `NdisIfRegisterInterface` | L | L | N | L | L | L |
| `NdisIfDeregisterInterface` | L | L | N | L | L | L |
| `NdisIfAllocateNetLuidIndex` | L | L | N | L | L | L |
| `NdisIfFreeNetLuidIndex` | L | L | N | L | L | L |
| `NdisIfGetInterfaceIndexFromNetLuid` | L | L | N | L | L | L |
| `NdisIfGetNetLuidFromInterfaceIndex` | L | L | N | L | L | L |
| `NdisIfAddIfStackEntry` | L | L | N | L | L | L |
| `NdisIfDeleteIfStackEntry` | L | L | N | L | L | L |
| `NdisGetSessionCompartmentId` | R | R | N | R | R | R |
| `NdisSetSessionCompartmentId` | R | R | N | R | R | R |
| `NdisGetThreadObjectCompartmentId` | R | R | N | R | R | R |
| `NdisSetThreadObjectCompartmentId` | R | R | N | R | R | R |
| `NdisGetSessionToCompartmentMappingEpochAndZero` | R | R | N | R | R | R |
| `NdisIfQueryBindingIfIndex` | R | R | N | R | R | R |

For the added library rows, a three-part x86 Route C cell gives Windows 2000, XP and Server 2003 in that order. The x64 catalog checked is Server 2003. The hold reasons are in record [0085](../design/0085-ndis-620-miniports.md), section 13.
| `NdisAllocateCloneNetBufferList` | L | L | N | L | L | L |
| `NdisFreeCloneNetBufferList` | L | L | N | L | L | L |
| `NdisAllocateFragmentNetBufferList` | L | L | N | L | L | L |
| `NdisFreeFragmentNetBufferList` | L | L | N | L | L | L |
| `NdisAllocateReassembledNetBufferList` | L | L | N | L | L | L |
| `NdisFreeReassembledNetBufferList` | L | L | N | L | L | L |
| `NdisBuildScatterGatherList` | L | L | N | L | L | L |
| `NdisFreeScatterGatherList` | L | L | N | L | L | L |
| `NdisMConfigMSIXTableEntry` | L | L | N | L | L | L |

## KMDF 1.9 and 1.11

rdc-winwdm's own framework is Microsoft's Windows Driver Frameworks source (commit `d9c6040`), built here as `WDF01000.SYS` with its own loader `WDFLDR.SYS`, reporting 1.11 and serving KMDF 1.9 and 1.11 clients (design record [0101](../design/0101-own-kmdf-framework.md)). It serves the full KMDF 1.9 and 1.11 function tables, 396 and 432 entries; drivers built for KMDF 1.13 or later are refused. Its WDF functions are Microsoft's own code, so the records state its differences by area, not by WDF function; the table follows them. A fallback route runs Microsoft's own 1.9 or 1.11 files laid from the user's coinstaller (records [0071](../design/0071-kmdf-on-windows-2000.md), [0084](../design/0084-kmdf-on-windows-9x.md), [0086](../design/0086-nt-wdm600-and-kmdf.md) section 5, [0099](../design/0099-kmdf-111-adopted-framework.md)); the kernel names either framework calls are those of the WDM 6.00 table above.

| Area | 95 | NT 3.1 to 3.51 | NT 4.0 | 98 FE, SE, Me | 2000 | XP, 2003 | XP x64, 2003 x64 | Vista (later release) | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Version: `WdfDriverIsVersionAvailable` answers 1.11 available where Microsoft's 1.9 says not; `WdfDriverRetrieveVersionString` gives 96 bytes where Microsoft's 1.11 gives 90 | A | A | A | A | A | A | A | A | 0101 section 12, item 5; [kmdf-conformance-reference](../testing/kmdf-conformance-reference.md) section 7 |
| Clients above 1.11: refused by the loader with `STATUS_OBJECT_TYPE_MISMATCH` before the library sees them | N | N | N | N | N | N | N | N | 0101 section 7, item 1 |
| Class extension libraries: the kit ships none, so a class bind answers `STATUS_INSUFFICIENT_RESOURCES`, the status Microsoft's loader gave in the reference reading | N | N | N | N | N | N | N | N | 0101 section 9; kmdf-conformance-reference section 4 |
| WPP tracing: nothing is emitted where the system exports neither `WmiTraceMessage` nor `WmiTraceMessageVa`; the in-flight recorder still records. Manifest events (`EtwRegister`) are absent below Vista | ? | ? | ? | ? | ? | ? | ? | ok | 0101 section 8, "Tracing by target" |
| `WdfDpcCancel` with `Wait`: the port flushes after a TRUE from `KeRemoveQueueDpc`, which Microsoft's file does not | ok | ok | ok | ok | ok | ok | ok | ok | 0101 section 8, "A waiting DPC cancel" |
| USB: the default maximum transfer size of a pipe the framework opens is 16 KiB in the 98-family build (2000 DDK value `PAGE_SIZE`, WDK 7.1 value `0xffffffff`) | - | - | - | A | - | - | - | - | 0101 section 8, "USB transfer limits" |
| Kernel names beneath (the WDM 6.00 table above): `KeSetTargetProcessorDpc` only while one processor is active, `IoRegisterLastChanceShutdownNotification` delivered with the other shutdown notifications, `ZwQuerySystemInformation` class 11 listing hosted images only (NT 3.1 to 3.51) | - | A | A | ? | ? | ? | ? | ? | 0086 section 5.1; [kmdf-nt-audit](../testing/kmdf-nt-audit.md) |
| `RtlCaptureStackBackTrace` for any verified KMDF library (the own library, or Microsoft's hash-verified one): returns zero frames and clears the optional hash when no native provider exists | A | A on NT 3.1 and 3.50; ok on NT 3.51 (native) | ok (native) | A | ok (native) | ok (native) | ok (native) | ok (native) | 0101 section 9, 0123 section 3.4 |
| Hosted `KeInitializeMutex` / `KeReleaseMutex` for the verified own loader on NT 3.1: an initially signalled synchronization event serializes callers. It has no recursive acquisition and leaves normal kernel APCs enabled while held. | - | A on NT 3.1 only | - | - | - | - | - | - | 0101 section 9 |
| The own route itself: where DESKTOP Setup offers the own pair | ? | - (manual WKWDFX install) | ok | ? | ok | ok | ? | ok | 0101 status and section 9 |

`A` here is a difference a client can see from Microsoft's framework of the same version; `N` a client or bind that is refused; `ok` the same as Microsoft's; `-` not applicable. On NT 3.1 to 3.51 the own-framework rows apply when WDMHOST captures the configured own route (record 0101, section 9). With no route control key or a successful capture of another route, WDMHOST uses the existing Microsoft path (record 0086, section 5). Records [0123](../design/0123-windows-95-own-kmdf-route.md) (Windows 95) and [0146](../design/0146-setup-own-kmdf-98-cold-payload.md) (98 family) carry the own route on 9x; whether it is offered there in v1.3 is not settled here. Which individual WDF functions differ on a system was read only by the conformance client on XP SP3 and Vista SP2 (447 of 449 lines equal to Microsoft's, the two differences in the first row); no per-function table exists for the other systems.

## AVStream and Kernel Streaming

| Feature | 95 | NT 3.1 to 4.0 | 98 FE | 98 SE, Me | 2000 |
| --- | --- | --- | --- | --- | --- |
| AVStream capture | N: the release gateway provides bounded system-memory video capture, but the retail and OSR2 release packages are not yet read in a guest (a WAIT timed out before exit cleanup in the earlier readings, so the blocked-call unwind is owed); the QA image has the operations | L: selected XP minidrivers (the first target is the XP SP3 `usbvideo.sys`). Hosted USB capture requires the owning controller; speed, frame time and isochronous transfers use its bus interface and URB completions. IEEE 1394 and AV/C drivers are refused by name. NT 3.1 and 3.50 still need capture readings | L: explicit adoption uses the private provider for all 35 camera KS imports and uses the system USB stack. It needs a guest reading for binding, capture, cancellation and removal; a reading faulted in the probe's driver entry, and the cause is not yet determined | L: release adoption uses one private KS provider and queue, with system USB transport. The private user-buffer mapping, detach and issuing-thread cancellation need guest readings. A foreign native queue has no owner rundown interface. The 98-family mapper accepts the application shared arena after probing and retains the MDL until any alias teardown retry succeeds. The AVStream probe passed in a guest on 98 SE and Me | L: adopted drivers bind a coherent native or private KS group. IKsControl requires an owned KS peer and sufficient access on the supplied pin handle. Foreign peer identity and the native control interface are unavailable. Native factory and private object pointers cannot be used interchangeably. Mixed pin control needs a guest reading. The private group's `KsCreatePin` refuses `KSDATAFORMAT_ATTRIBUTES`, and `KsTopologyPropertyHandler` does not resolve `KSPROPERTY_TOPOLOGY_NAME`. A reading passed on 2000 RTM; on SP3 and SP4 `WKW120A.SYS` did not load, and the cause is not yet determined |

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
- The NDIS entries for 98 SE, Me and 2000 on the OIDs and on task offload, Plug and Play, power and WMI are not stated in the records read.
- What `HalDispatchTable` provides beyond being a retained partial data export is not determined here.
- Which of the `P` names are in fact exact is open until each is checked against Windows XP (step 13 checkpoint).
- WDM 6.00 on Windows 2000, XP, Server 2003 and Vista: the forms the adoption stub supplies (its NT backend `src/w120/wk600nt.c` and the portable 6.00 table) are read by the probe `WKW69T.SYS` with no failure (record 0088, section 5.1), but no record classifies each as exact or approximate on those systems; those cells are `?`. A name a system's kit catalog holds is taken as the system's own (`ok`), the catalogs being the kit's view of the exports and not the systems' own export tables (record 0088, section 2).
- WDM 6.00 on 95 and the 98 family: `ExDeleteLookasideListEx`, `ExFlushLookasideListEx`, `RtlUTF8ToUnicodeN` and `RtlUnicodeToUTF8N` are supplied but are not in the approximation table of the 9x forms.
- WDM 6.00 on NT 3.1 to 4.0: `IoWithinStackLimits`, `KdRefreshDebuggerNotPresent` and `RtlDowncaseUnicodeChar` come from the host's always-on fallback table (`WhKernelFallback3`, `src/host/hkernel2.c`), which no record classifies. `KeAreApcsDisabled` on NT 3.1: the 1.20 table gives it as not provided, while record 0086, section 3.6, adds an identity row for the retail uniprocessor NT 3.1 kernel on which it binds.
- WDM 6.00 on Windows 2000: whether the 2000 stub (`WKW120L.SYS` with `WKW120.SYS`) gives `IoRequestDeviceEjectEx`, which the shared name list does not hold.
- WDM 6.00 on XP x64 and Server 2003 x64: the column is the stub's x64 build read in record 0088, section 5.1; the README and the reported-level table of [The maximum reported level](maximum-level.md) are the user's guide to which of these systems Setup offers the level on.
- KMDF: whether Setup offers the own route on Windows 95, the 98 family, XP x64 and Server 2003 x64 in v1.3; whether WPP tracing emits on Windows 2000 to Server 2003; how the kernel names beneath the framework differ on the 98 family and the adopted systems. No per-function comparison of the own framework with Microsoft's exists but on XP SP3 and Vista SP2.

## Summary by area

Where RDC WinWDM provides a WDM or NDIS name only in part, the table counts the names of each area by how each system gets them. The WDM 1.20 and NDIS 5.1 rows are in the first table; the WDM 6.00, NDIS 6.20 and KMDF rows, with the columns of Windows XP, Server 2003 and Vista, in the second.

- Names RDC WinWDM provides exactly are not counted. Nor are names whose binding the records class as the system's own.
- For the WDM areas the full list, one name a line with the record behind it, is on this page.
- The NDIS and AVStream rows summarise the cases this page tabulates.

Legend:

- `A`: approximate and bound by default; the contract is narrower than Windows XP's.
- `P`: bound by default, its XP behaviour not yet checked.
- `O`: approximate and bound only when the approximate WDM 1.20 option is on.
- `N`: not provided; a driver that imports the name is not loaded.
- `-`: none of the above. A letter with no number describes the whole feature; `L` is limited and `?` is not determined.
- `95` is Windows 95 RTM and OSR2. `98 SE, Me` is Windows 98 Second Edition and Me.
- `2000` is Windows 2000 RTM, SP1, SP3 and SP4. WDM rows: a driver adopted with `HOSTCTL wdm120 adopt`. NDIS rows: a driver adopted with `HOSTCTL ndis51 adopt`.
- The records give each pair or group the same entry.
- Setup offers the approximate option on 98 SE and Me, so their `O` cells describe what the option binds.

| API area | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | What the approximation does |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Time-zone conversion (2) | O2 | - | - | - | - | O2 | - | 95: the time is returned unchanged (the clock is already local time); 98 SE, Me: a bias read once at start. `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime` |
| Executive resources, fast mutexes, S-lists (10) | - | A6 P1 | P1 | P1 | P1 | O4 N1 P1 | - | 98 SE, Me: `ExAcquireSharedStarveExclusive` over the plain shared acquire (can deadlock), `ExAcquireSharedWaitForExclusive` refused, owner pointer ignored; `ExTryToAcquireFastMutex` has a detector-qualified supplement form. NT 3.1: the host's Lite resources wait without owner priority boost, timeout or deadlock report, and wake without the waiter boost. NT: `ExInterlockedFlushSList` not yet checked against XP |
| IRQL, DPC and spin locks (9) | A1 P6 | A5 P1 N1 | A5 P1 N1 | A4 P1 | A4 P1 | O6 N2 | N5 | queued spin locks are plain locks or a uniprocessor form on NT, the supplement's uniprocessor form on 98 SE, Me, not provided on 2000; `KeAcquireInterruptSpinLock` masks all interrupts on 98 SE, Me; `KeFlushQueuedDpcs` is on by default on 95 and qualified NT hosts |
| Threads, processors, events, stack bounds (13) | A3 P3 | A1 P3 N2 | A2 P3 N1 | A2 P2 N1 | A2 P1 | A1 P1 O5 N5 | O2 | `KeQueryRuntimeThread` answers 0 on 98 SE, Me and 2000, works only on identified NT 4.0 kernels; `KeAreApcsDisabled` answers by IRQL on 98 SE, Me, 2000; `IoGetStackLimits` gives one page on 98 SE, Me; `KeReadStateEvent` polls and re-sets the event (98 SE, Me); `IoCreateNotificationEvent` gives a handle valid only in the calling process (NT 3.1 to 3.51); `KeReadStateMutex` not provided on 98 SE, Me |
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
| DMA adapters and controller objects (12) | A7 O1 | N1 | - | - | - | N1 | - | 95 keeps seven legacy DMA names (bus masters only, no slave DMA, no cache policy); controller objects not provided on 95 and 98 SE, Me |
| Memory: allocation, MDLs, mappings, sections (25) | A16 P1 O1 N5 | A5 P1 N7 | A5 P1 N7 | A7 N1 | A6 N1 | A1 P1 O7 N12 | A2 O6 | reserved mappings (`MmAllocateMappingAddress` and its three partners) are made only when the driver maps, can fail and are cached only; on NT `MmAdvanceMdl` keeps the pages passed locked; on 95 the SpecifyCache pair returns cached pages only; sections, views and video mapping not provided |
| Security (7) | P2 O1 N2 | P1 O2 | P1 O2 | A2 P1 | P1 | A2 O1 | - | The portable validators check the SIDs of ACE types 0 to 8, as XP does, and present, non-NULL ACLs. WINWDM.386 checks readable pages when its guard is unavailable, and the NT relative fallback catches faults. The 98 SE and Me supplement requires readable descriptors. |
| Version, identity, kernel data, name lookup (15) | A6 N2 | A1 O2 N4 | A1 O2 N3 | A1 O2 N3 | O2 N1 | A2 N3 | O2 | `RtlGetVersion`, `RtlVerifyVersionInfo` only with the option and on NT 3.1 to 4.0 and 2000; hosted process and thread forms on 95; ID names not provided on NT 3.1 to 3.51 and 98 SE, Me |
| Strings, arithmetic, range lists (9) | A1 P1 O5 | - | - | - | - | A1 O7 P1 | - | `RtlLargeIntegerDivide` is available with 95 structured exceptions and through the detector-qualified provider on 98 SE and Me. RDC WinWDM supplies the eleven range-list names on 95, NT 3.1 to 4.0 and the 98 family, exact (not counted here; each read in a guest against XP SP3, on 95 with the rewritten 95 provider in `rangecr2-rng-rtm-a1` and `rangecr2-rng-osr2-a1`); `RtlMergeRangeLists` is not provided on those systems and is not counted either |
| Debug output and raised exceptions (9) | A1 P2 O3 N3 | A3 P2 | A3 P2 | A3 P2 | A3 P2 | A1 P2 O1 N3 | N2 | `DbgPrintEx` and `vDbgPrintEx` filter component and level on 95, NT 3.1 to 4.0 and 98 SE and Me. The 95 varargs entry binds by default. |
| Timers and UUIDs (5) | P1 O3 | A1 P1 O3 | A1 P1 O3 | A3 P1 O1 | P1 O3 | O3 P1 | - | `ExUuidCreate` allocates local-only version 1 UUIDs with a registry clock sequence on 95, NT 3.1 to 4.0, 98 SE and Me. The private timer family is option-only, with a native notification and one-shot subset available by default on NT 3.51. Periodic `KeSetTimerEx` has a narrower contract on NT 3.1 to 3.51. |
| Names the 98 supplement withholds until a guest reading (0) | - | - | - | - | - | - | - | none: the names once held for questions 502 and 503 are provided on the 98 family |
| NDIS 5.1: intermediate-driver names (`NdisIMGetCurrentPacketStack`, `NdisIMNotifyPnPEvent`, `NdisQueryPendingIOCount`) | A3 | A3 | A3 | A3 | A3 | A3 | A3 | a null packet stack, success without forwarding the event, failure with a count of 0 |
| NDIS 5.1: packet cancel ids (`NdisSetPacketCancelId`, `NdisGetPacketCancelId`, `NdisCancelSendPackets`) | - | - | - | - | - | A3 | - | on the shared supplement path set does nothing, get answers NULL and cancel is a no-op; an adopted (routed) adapter gets working forms |
| NDIS 5.1: names refused (`NdisSetTimerEx`, `NdisGetPoolFromPacket`, `NdisDeregisterTdiCallBack`) | - | - | - | - | - | N3 | N1 | a miniport importing one fails to load by that name; on a routed 98 SE, Me adapter `NdisSetTimerEx` is provided (N2); 2000 refuses only `NdisDeregisterTdiCallBack` |
| NDIS 5.1 OIDs (the 802.11 set and seven others) | - | N | N | N | N | ? | ? | NT: queries answered from what the instance holds, sets refused; 95 passes them |
| NDIS task offload, Plug and Play and power OIDs, WMI | N | N | N | N | N | ? | ? | not passed between the hosted miniport and the system; adapters stay at D0 |
| NDIS media filter indications | A6 | A6 | A6 | A6 | A6 | - | - | ARCnet, FDDI and Token Ring receive and receive-complete calls return without effect on the Ethernet host |
| AVStream and Kernel Streaming capture | N | L | L | L | L | L | L | limited to selected XP minidrivers; the 95 release images refuse the video operations; 98 SE, Me are a qualification path |

The NDIS 5.1 supplement and the levels above Windows XP. The WDM totals cover the platform matrix above. Additional fallbacks have their own entries in the WDM 6.00 section. Columns as in the WDM 6.00 table: `2000`, `XP`, `2003` (x86), `XP x64, 2003 x64` and `Vista` (32-bit) describe a driver adopted at WDM 6.00 for the WDM row; for the NDIS 6.20 row `2000`, `XP`, `2003` and the x64 pair are route C, `98 SE, Me` route B (`98 FE` has no NDIS 6.20 route in v1.3; record 0128 is a deferred design), `95` and NT route A. Besides the letters above, `?` counts the cells under [Not determined](#not-determined), `L` a less-than-exact NDIS 6.20 name, `R` an NDIS 6.20 name the route refuses and, in the NDIS row, `N` a system where the layer does not load and `-` a route not tabulated (Vista, route D).

| API area | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 FE | 98 SE, Me | 2000 | XP | 2003 | XP x64, 2003 x64 | Vista (later release) | What the approximation does |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| NDIS 5.1 supplementary binding and receive lookup | - | - | - | - | - | A5 | A3 | - | - | - | - | - | The Second Edition count covers the request, cancellation and bind-name fallbacks in the shared and adopted paths. Me keeps its native exports for those three names. On both Second Edition and Me only the adopted NT-form MDL route refuses `NdisGetReceivedPacket`. |
| WDM 6.00, the Windows 7 level (139) | O74 N4 ?4 | O61 N20 ?4 | A1 O60 N21 ?3 | A1 O59 N21 ?3 | A1 O60 N20 ?3 | O75 N7 ?4 | O76 N6 ?4 | O31 N11 ?81 | O30 N10 ?79 | O24 N8 ?64 | O25 N8 ?63 | O15 N4 ?32 | bound only with WDM 6.00 selected. 95 and the 98 family: guarded regions and mutexes without APC delivery, ETW and power-setting registrations never called, property data from the devnode's registry values, interrupts without MSI. NT: no guarded mutexes or regions (refused by name), no I/O priority hints, approximate interrupts, property data over the registry. Adopted drivers: the version names answer the 6.00 level; the stub's other forms are not yet classified per system |
| NDIS 6.20 names (241) | L71 R10 | L72 R10 | L72 R10 | L72 R10 | L72 R10 | N241 | L56 R53 | L44 R22 | L44 R14 | L44 R14 | L44 R14 | - | the layer serves its names as Windows does where the system gives the facility; ports beyond the default, timer objects over a one-shot timer, device registration without a security descriptor or class GUID and the PnP events above the miniport are less than exact; route A refuses ten names (`NdisFreeString`, `NdisStallExecution`, `NdisSetPacketStatus`, `NdisWriteEventLogEntry` and the compartment and binding names); routes B and C refuse the status conversions, `NdisSystemProcessorCount`, `NdisMResetMiniport`, `NdisMIdleNotificationCompleteEx`, `NdisSetPacketStatus`, `NdisSetTimerEx`, `NdisWriteEventLogEntry` and the compartment and binding names, route B also refuses 39 NDIS 5 packet, buffer and pool names that route C serves, and route C refuses 8 of those names on Windows 2000 alone; route B builds scatter-gather lists through bounce pages; 98 FE waits for record 0128 |
| KMDF 1.9 and 1.11, own framework (8 areas) | A1 N2 ?2 | A1 N1 | A1 N1 | A1 N1 | A2 N2 ?1 | A2 N2 ?3 | A2 N2 ?3 | A1 N2 ?2 | A1 N2 ?2 | A1 N2 ?2 | A1 N2 ?3 | A1 N2 ?1 | Microsoft's source built here, reporting 1.11; clients above 1.11 and class extension libraries refused; a 16 KiB default USB transfer size on the 98 family; the kernel names beneath as the WDM 6.00 row |
