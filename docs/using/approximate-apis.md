# Approximate WDM and NDIS names, by Windows release

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This page lists, for each Windows release rdc-winwdm runs on or beside, which WDM names and NDIS 5.1 names WINWDM provides only in part, only under the approximate option, or not at all. [README.md](../../README.md) carries the table by area; this page carries every name of the WDM table and the records each row rests on, and tabulates the NDIS and AVStream cases the records state.

## How to read it

The WDM part is the binding inventory of [WDM 1.20 XP step 13](../testing/wdm-120-xp-step13.md) (`docs/testing/wdm-120-surface/xp-step13-bindings.csv`): 614 kernel and HAL names, the 466 of `wdm.lib` and the 148 XP-extra pairs of [design record 0063](../design/0063-wdm-120-xp-standard.md). A name WINWDM provides exactly, or whose binding the records class as the system's own, has no row here. A binding is one of these, and a cell holds one of them:

| Cell | Meaning | Inventory classification |
| --- | --- | --- |
| `ok` | the system's own name, or a WINWDM form that does what Windows XP's does (not counted in the README table) | native-verified, exact |
| `A` | approximate and bound by default: a narrower contract than Windows XP's | default-retained, from a baseline partial (`legacy-partial`) |
| `P` | bound by default; its XP behaviour is not yet checked, so it is not called exact | default-retained, `hosted-pending` |
| `O` | approximate and bound only when the approximate WDM 1.20 option is on; without it an import is refused | option-only |
| `N` | not provided in either mode: a driver that imports the name is not loaded | held |

The columns are the systems of the inventory. `95` is Windows 95 RTM and OSR2: the two profiles carry the same entry for every name. `98 SE, Me` is Windows 98 Second Edition and Me, whose entries agree for every approximate or held name (they differ only in names that are native on one and exact on the other). `2000` is Windows 2000 RTM, SP1, SP3 and SP4, whose entries agree for every name here, and describes only a driver adopted through a loader stub (`HOSTCTL wdm120 adopt` for WDM, `HOSTCTL ndis51 adopt` for NDIS); every other driver on Windows 2000 sees the system's own WDM. Windows 98 First Edition and Windows XP are not columns: First Edition does not need WINWDM and XP is the reference.

The option is the approximate WDM 1.20 option of [Installing WINWDM](install.md) and [The maximum reported level](maximum-level.md). Setup keeps it unavailable on Windows 98 SE and Me, so on those two systems the `O` and `N` cells describe the WDM 1.20 supplement as built, which Setup does not install.

Eight cells are corrected against the code where the inventory's one host entry per NT release cannot say it: `KeDeregisterBugCheckCallback` is a partial host form on NT 3.1 (`src/host/hexport.c`, `src/host/hkernel2.c`), `KeQueryRuntimeThread` is not provided on NT 3.1, 3.50 and 3.51 (`src/host/hruntime.h` answers only for three identified kernel images, all NT 4.0), and `ObGetObjectSecurity` and `ObReleaseObjectSecurity` are not provided on NT 3.1 and 3.50 (`src/host/hexport.c` binds the fallback only where `ZwQuerySecurityObject` is exported).

## Time-zone conversion

On 95 both names return the time unchanged: the VMM backend's system time is the CMOS clock, which Windows 95 keeps in local time, so a UTC time from elsewhere is off by the bias. On 98 SE and Me a bias is read once at the supplement's start from `ActiveTimeBias` and the system time is taken as UTC; it is stale after a change of time zone or daylight saving until the next start. NT and 2000 use the system's own names.

Records: 0042 section 3.3 and 4.4; [maximum level](maximum-level.md).

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExSystemTimeToLocalTime` | O | ok | ok | ok | ok | O | ok | [0040](../design/0040-wdm-120-remaining-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExLocalTimeToSystemTime` | O | ok | ok | ok | ok | O | ok | [0040](../design/0040-wdm-120-remaining-names.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Executive resources, fast mutexes, S-lists

98 SE, Me: `ExAcquireSharedStarveExclusive` and `ExAcquireSharedWaitForExclusive` use `ExAcquireResourceSharedLite`, so they wait behind an exclusive waiter (a caller holding what that waiter needs can deadlock) and admit a recursive shared acquire; `ExReleaseResourceForThreadLite` releases for the calling thread only; `ExSetResourceOwnerPointer` changes nothing; `ExConvertExclusiveToSharedLite` releases and acquires again, so another thread can take the resource between. `ExTryToAcquireFastMutex` is not provided on 98 SE and Me. On NT `ExInterlockedFlushSList` is the host's default form, whose XP behaviour is not yet qualified (step 6, hosted pending).

Records: 0042 section 4.4; step 6.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExAcquireSharedStarveExclusive` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExAcquireSharedWaitForExclusive` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExConvertExclusiveToSharedLite` | ok | ok | ok | ok | ok | O | ok | [wdm-120-s2](../testing/wdm-120-s2.md), [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExReleaseResourceForThreadLite` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExSetResourceOwnerPointer` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ExTryToAcquireFastMutex` | ok | ok | ok | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |
| `ExInterlockedFlushSList` | ok | P | P | P | P | ok | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |

## IRQL, DPC and spin locks

Queued spin locks: 95 has a hosted uniprocessor XP-shaped protocol on by default, guest proof pending (P); NT 3.1 to 4.0 keep a legacy plain-lock fallback (A); 98 SE, Me and 2000 do not provide them. `KeFlushQueuedDpcs` is option-only on 95 (hosted queue) and not provided elsewhere. `KeSetImportanceDpc` is partial on 95 and a no-op on NT 3.1 and 3.5, native from NT 3.51; `KeSetTargetProcessorDpc` is partial on 95 and not provided on NT 3.1, 3.5, 98 SE, Me. On 98 SE and Me `KeAcquireInterruptSpinLock` masks every interrupt (`cli`) instead of raising to the device's level and returns a token for `KeReleaseInterruptSpinLock`.

Records: 0042 section 4.4; step 1; step 6.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `KeAcquireInStackQueuedSpinLock` | P | A | A | A | A | N | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeAcquireInStackQueuedSpinLockAtDpcLevel` | P | A | A | A | A | N | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeReleaseInStackQueuedSpinLock` | P | A | A | A | A | N | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeReleaseInStackQueuedSpinLockFromDpcLevel` | P | A | A | A | A | N | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeAcquireInterruptSpinLock` | ok | ok | ok | ok | ok | O | ok | [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeReleaseInterruptSpinLock` | ok | ok | ok | ok | ok | O | ok | [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeFlushQueuedDpcs` | O | N | N | N | N | N | N | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `KeSetImportanceDpc` | P | A | A | ok | ok | ok | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |
| `KeSetTargetProcessorDpc` | A | N | N | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |

## Threads, processors, events, stack bounds

`KeAreApcsDisabled`: on 98 SE, Me and 2000 it answers by IRQL alone; on NT it works only on identified kernels with a nested-region check, and is not provided on NT 3.1 (no system enter export). `KeQueryRuntimeThread`: 0 and 0 on 98 SE, Me and 2000; on 95 elapsed slices, not the thread's processor time; on NT 4.0 the counters of three identified kernel images (`src/host/hruntime.h`), and not provided on NT 3.1 to 3.51 or any unidentified kernel. `KeQueryPriorityThread` answers 8 on 98 SE and Me. `KeReadStateEvent` on 98 SE and Me polls the event with a zero-time wait and sets it again after success; in the brief interval a waiter can miss an auto-reset signal. `ExIsProcessorFeaturePresent` answers from CPUID and CR4, with `PF_FLOATING_POINT_PRECISION_ERRATA` always false (option-only on 95, partial on NT 3.1 to 3.51 and on 98 SE and Me). `IoGetStackLimits`, `IoGetInitialStack`: on 98 SE and Me the 4 KB page that holds the stack pointer, so a remaining-stack estimate is lower than the truth; on 95 exact in a WINWDM thread, partial elsewhere pending the stack tests.

Records: 0040 sections 3.3 and 3.7; 0042 section 4.4; wdm-120-s4 and s6; step 6.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `KeAreApcsDisabled` | ok | N | A | A | A | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeQueryRuntimeThread` | A | N | N | N | A | O | O | [wdm-120-s2](../testing/wdm-120-s2.md), [wdm-120-s6](../testing/wdm-120-s6.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeQueryPriorityThread` | ok | ok | ok | ok | ok | O | ok | [0005](../design/0005-wdm-110-surface.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `KeSetBasePriorityThread` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |
| `KePulseEvent` | P | N | N | ok | ok | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |
| `KeReadStateEvent` | ok | ok | ok | ok | ok | A | ok | [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md) |
| `KeQueryActiveProcessors` | ok | P | P | P | P | N | ok | [wdm-120-xp-step6](../testing/wdm-120-xp-step6.md) |
| `KeNumberProcessors` | ok | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `ExIsProcessorFeaturePresent` | O | A | A | A | ok | A | ok | [0040](../design/0040-wdm-120-remaining-names.md) |
| `IoGetStackLimits` | A | ok | ok | ok | ok | O | ok | [wdm-120-s6](../testing/wdm-120-s6.md), [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoGetInitialStack` | A | ok | ok | ok | ok | O | ok | [wdm-120-s6](../testing/wdm-120-s6.md), [wdm-120-ndis51-gap](../testing/wdm-120-ndis51-gap.md), [0042](../design/0042-wdm-120-opt-in.md) |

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

Records: wdm-120-s5; 0042 section 4.4; step 9; step 2.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `CmRegisterCallback` | A | A | A | A | A | O | O | [wdm-120-s5](../testing/wdm-120-s5.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `CmUnRegisterCallback` | A | A | A | A | A | O | O | [wdm-120-s5](../testing/wdm-120-s5.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlWriteRegistryValue` | ok | A | A | A | A | ok | ok | [0005](../design/0005-wdm-110-surface.md), [wdm-120-s5](../testing/wdm-120-s5.md) |
| `RtlDeleteRegistryValue` | ok | A | A | A | A | ok | ok | [0005](../design/0005-wdm-110-surface.md), [wdm-120-s5](../testing/wdm-120-s5.md) |
| `RtlCheckRegistryKey` | A | ok | ok | ok | ok | O | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlCreateRegistryKey` | A | ok | ok | ok | ok | O | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ZwDeleteValueKey` | ok | ok | ok | ok | ok | A | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md), [0041](../design/0041-wdm-120-supplement-names.md) |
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

Windows 95 retains the setter that leaves the IRP and the device reference count untouched and a logger that reports FALSE for delivery; the other cells marked N have no provider (step 10).

Records: step 10.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoRaiseHardError` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `IoRaiseInformationalHardError` | A | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `IoSetHardErrorOrVerifyDevice` | A | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `IoSetThreadHardErrorMode` | N | N | N | N | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `IoGetDeviceToVerify` | N | N | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |

## WMI and event tracing

On 98 SE, Me and adopted 2000 drivers the eleven `IoWMI` consumer names answer as if no data block were registered; the three trace names are exact on 98 SE and Me (no trace logger exists), and on 2000 `WmiTraceMessage` and `WmiTraceMessageVa` answer success with nothing logged and `WmiQueryTraceInformation` answers `STATUS_NOT_FOUND`. On 95 and NT 3.1 to 4.0 the same names are failing or naming stubs that the state list classes exact.

Records: 0042 section 4.4; wdm-120-trivial-names.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoWMIDeviceObjectToInstanceName` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIExecuteMethod` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIHandleToInstanceName` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIOpenBlock` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQueryAllData` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQueryAllDataMultiple` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQuerySingleInstance` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMIQuerySingleInstanceMultiple` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMISetNotificationCallback` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMISetSingleInstance` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoWMISetSingleItem` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `WmiQueryTraceInformation` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `WmiTraceMessage` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `WmiTraceMessageVa` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Driver Verifier, error log, StartIo attributes

On adopted 2000 drivers `MmIsVerifierEnabled` answers no verifier and `MmAddVerifierThunks` `STATUS_NOT_SUPPORTED`. On 98 SE and Me `IoFreeErrorLogEntry` frees nothing (a little pool lost per call) and `IoSetStartIoAttributes` is accepted and ignored.

Records: 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `MmAddVerifierThunks` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmIsVerifierEnabled` | ok | ok | ok | ok | ok | ok | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoFreeErrorLogEntry` | ok | ok | ok | ok | ok | O | ok | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `IoSetStartIoAttributes` | ok | ok | ok | ok | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Power

`PoRequestShutdownEvent` gives an event of the supplement's own that is never set, so the driver is not told of the shutdown (98 SE, Me, 2000). `PoSetSystemState` does nothing on 98 SE and Me; the power policy is not told.

Records: 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `PoRequestShutdownEvent` | ok | ok | ok | ok | ok | O | O | [wdm-120-s6](../testing/wdm-120-s6.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `PoSetSystemState` | ok | ok | ok | ok | ok | O | ok | [0005](../design/0005-wdm-110-surface.md), [0042](../design/0042-wdm-120-opt-in.md) |

## Resources, detection and reinitialization

95 binds `IoReportResourceUsage` and `IoReportResourceForDetection` exactly (record 0064). On NT `IoReportResourceUsage` goes through host wrappers (hosted pending); `IoReportResourceForDetection` is not provided there. `IoReportDetectedDevice` is not provided on any column but 2000. `IoRegisterDriverReinitialization` keeps its queued default form on 95 and NT (retained partial). The other N cells have no provider.

Records: step 4; step 9; 0064.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `HalAssignSlotResources` | N | N | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoAssignResources` | N | N | ok | ok | ok | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoQueryDeviceDescription` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoReportDetectedDevice` | N | N | N | N | N | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoReportResourceForDetection` | ok | N | N | N | N | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoReportResourceUsage` | ok | P | P | P | P | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoGetConfigurationInformation` | P | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `IoRegisterBootDriverReinitialization` | N | N | N | N | N | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md) |
| `IoRegisterDriverReinitialization` | A | A | A | A | A | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md) |

## HAL bus data and interrupt vectors

95 binds `HalGetBusData` and `HalSetBusDataByOffset` through its PCI mechanism 1 provider (the host model passes; native XP comparison and a retail start are pending) and keeps legacy forms of the others; NT keeps the host wrappers for `HalGetBusDataByOffset` and `HalSetBusData` pending qualification. `HalDispatchTable` is a data export kept as a retained partial on NT 3.51, 4.0 and 2000; its content beyond that is not determined here.

Records: step 2; step 4; step 10; step 12.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `HalGetBusData` | P | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `HalGetBusDataByOffset` | A | P | P | P | P | N | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalSetBusData` | A | P | P | P | P | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalSetBusDataByOffset` | P | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `HalGetInterruptVector` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalTranslateBusAddress` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step4](../testing/wdm-120-xp-step4.md) |
| `HalMakeBeep` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `HalDispatchTable` | N | N | N | A | A | N | A | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |

## DMA adapters and controller objects

95 keeps seven legacy DMA names by default: bus masters are supported, physical runs are clipped to the transfer and narrow transfers are bounced within the adapter limit; slave DMA is refused and there is no native cache policy or crash register reservation. The portable controller-object providers are still owed (step 12).

Records: step 12.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `HalGetAdapter` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `HalAllocateCommonBuffer` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `HalFreeCommonBuffer` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `HalAllocateCrashDumpRegisters` | N | N | ok | ok | ok | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoMapTransfer` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoFlushAdapterBuffers` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoFreeAdapterChannel` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoFreeMapRegisters` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoAllocateController` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoCreateController` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoDeleteController` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `IoFreeController` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |

## Memory: allocation, MDLs, mappings, sections

Reserved mappings (`MmAllocateMappingAddress`, `MmFreeMappingAddress`, `MmMapLockedPagesWithReservedMapping`, `MmUnmapReservedMapping`) are option-only on NT, 98 SE, Me and 2000: no address range is reserved, the map is made when the driver maps, at another address, can fail for want of address space, and only cached mappings are made. `MmAdvanceMdl` keeps the pages passed locked until the final unlock on NT (95 unlocks the whole pages passed at once); on 98 SE, Me and 2000 an MDL with its own system mapping is refused with `STATUS_NOT_SUPPORTED`, and the pages passed stay locked. `MmProtectMdlSystemAddress` protects nothing (98 SE, Me, 2000). `MmMapLockedPagesSpecifyCache` is `MmMapLockedPages` with `MDL_MAPPING_CAN_FAIL` on 98 SE and Me. `ExAllocatePoolWithTagPriority` keeps neither tag nor priority and returns NULL on failure even with `POOL_RAISE_IF_ALLOCATION_FAILURE`. The SpecifyCache pair returns cached pages only on 95; on NT it goes through the record 0066 host provider, which can return uncached pages only where its checks pass (uniprocessor, non-PAE) and lacks WC/USWC, multiprocessor shootdown and a PAE page-table walk; neither is provided on 98 SE and Me. `MmIsNonPagedSystemAddressValid` on 95 (option-only) is true only inside a live allocation recorded by WINWDM's contiguous allocator. Sections, views, secure-memory and video-mapping names are not provided where marked N (step 5).

Records: 0040 section 3.6; wdm-120-s3 and s7; step 2; step 5; wdm-120-trivial-names; 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ExAllocatePoolWithTagPriority` | A | A | A | A | A | ok | ok | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md) |
| `MmAllocateContiguousMemorySpecifyCache` | A | A | A | A | A | N | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `MmFreeContiguousMemorySpecifyCache` | A | A | A | A | A | N | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `MmAllocateNonCachedMemory` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmFreeNonCachedMemory` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmIsAddressValid` | ok | ok | ok | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmIsNonPagedSystemAddressValid` | O | ok | ok | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmLockPagableSectionByHandle` | P | P | P | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmAdvanceMdl` | ok | A | A | A | A | O | O | [wdm-120-xp-step3-gate](../testing/wdm-120-xp-step3-gate.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmProtectMdlSystemAddress` | ok | ok | ok | ok | ok | O | O | [wdm-120-trivial-names](../testing/wdm-120-trivial-names.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmMapLockedPagesSpecifyCache` | ok | ok | ok | ok | ok | A | ok | [wdm-120-xp-step2](../testing/wdm-120-xp-step2.md) |
| `MmAllocateMappingAddress` | ok | O | O | O | O | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmFreeMappingAddress` | ok | O | O | O | O | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmMapLockedPagesWithReservedMapping` | ok | O | O | O | O | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmUnmapReservedMapping` | ok | O | O | O | O | O | O | [wdm-120-s3](../testing/wdm-120-s3.md), [wdm-120-s7](../testing/wdm-120-s7.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `MmMapUserAddressesToPage` | N | N | N | N | N | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmMapVideoDisplay` | N | N | N | N | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmUnmapVideoDisplay` | N | N | N | N | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmMapViewInSessionSpace` | N | N | N | N | N | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmUnmapViewInSessionSpace` | N | N | N | N | N | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmMapViewInSystemSpace` | N | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmUnmapViewInSystemSpace` | N | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmSecureVirtualMemory` | N | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |
| `MmUnsecureVirtualMemory` | N | N | N | ok | ok | N | ok | [wdm-120-xp-step5](../testing/wdm-120-xp-step5.md) |

## Security

`ObGetObjectSecurity` and `ObReleaseObjectSecurity` use a handle-query fallback on NT 3.51; NT 3.1 and 3.5 lack `ZwQuerySecurityObject`, so the names are not provided there; NT 4.0 keeps its native pair; on 98 SE and Me they give no descriptor. The two descriptor validators are partial (a present null ACL is accepted unread; the fault and unread-ACE gaps stand). `SeAccessCheck` is not provided on 95 and 98 SE, Me (subject, token and inheritance semantics needed).

Records: wdm-120-s3; wdm-120-s4; step 10; 0042 section 4.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ObGetObjectSecurity` | ok | N | N | A | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `ObReleaseObjectSecurity` | ok | N | N | A | ok | O | ok | [wdm-120-moderate-names](../testing/wdm-120-moderate-names.md), [wdm-120-s4](../testing/wdm-120-s4.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlValidSecurityDescriptor` | A | ok | ok | ok | ok | A | ok | [wdm-120-s3](../testing/wdm-120-s3.md) |
| `RtlValidRelativeSecurityDescriptor` | A | A | A | A | A | A | ok | [wdm-120-s3](../testing/wdm-120-s3.md) |
| `SeAccessCheck` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `SeAssignSecurity` | N | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `SeDeassignSecurity` | N | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |

## Version, identity, kernel data, name lookup

95 returns FALSE for `MmIsThisAnNtAsSystem`, a shared process object with the process ID fixed at 4, a stable ID for each scheduler thread, and no `PsGetVersion`. NT 3.1 to 3.51 keep a numeric `PsGetVersion` fallback with no CSD or checked-build fact and hold the two ID names. `RtlGetVersion` is option-only: a basic buffer on NT 4.0, basic and eligible extended buffers on 2000. `RtlVerifyVersionInfo` is option-only on the same two: it takes an extended input and compares the basic facts only. `MmHighestUserAddress` is the supplement's data export on 98 SE and Me. `MmGetSystemRoutineAddress` on 98 SE and Me answers from the supplement's two tables only and NULL for a system name outside its import set.

Records: step 1; step 7; step 10; 0039 section 3.4.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `PsGetVersion` | N | A | A | A | ok | N | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `RtlGetVersion` | N | N | N | N | O | N | O | [wdm-120-xp-step1](../testing/wdm-120-xp-step1.md) |
| `RtlVerifyVersionInfo` | N | N | N | N | O | N | O | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `MmIsThisAnNtAsSystem` | ok | N | ok | ok | ok | ok | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `PsGetCurrentProcess` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `PsGetCurrentProcessId` | A | N | N | N | ok | N | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `PsGetCurrentThread` | A | ok | ok | ok | ok | ok | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `PsGetCurrentThreadId` | A | N | N | N | ok | N | ok | [wdm-120-xp-step7](../testing/wdm-120-xp-step7.md) |
| `MmHighestUserAddress` | N | ok | ok | ok | ok | A | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `MmSystemRangeStart` | N | N | N | N | N | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `MmUserProbeAddress` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `KdDebuggerEnabled` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `NlsMbOemCodePageTag` | N | N | ok | ok | ok | N | ok | [wdm-120-xp-step10](../testing/wdm-120-xp-step10.md) |
| `MmGetSystemRoutineAddress` | ok | ok | ok | ok | ok | A | ok | [0005](../design/0005-wdm-110-surface.md) |

## Strings, arithmetic, range lists

On 95 and 98 SE, Me the case-insensitive string names fold ASCII (and ASCII plus Latin-1 for `RtlPrefixUnicodeString` and the Unicode upcase names); an XP-compatible case source is owed. `RtlHashUnicodeString` folds ASCII and Latin-1 only, so letters outside that hash differently there. The range-list names have no portable provider yet (step 12).

Records: step 8; step 12; wdm-120-trivial-names.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `RtlCompareString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlEqualString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlPrefixUnicodeString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpcaseUnicodeChar` | A | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpcaseUnicodeString` | A | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpperChar` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlUpperString` | O | ok | ok | ok | ok | O | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md), [0042](../design/0042-wdm-120-opt-in.md) |
| `RtlHashUnicodeString` | A | ok | ok | ok | ok | A | ok | [wdm-120-xp-step3-gate](../testing/wdm-120-xp-step3-gate.md) |
| `RtlLargeIntegerDivide` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step8](../testing/wdm-120-xp-step8.md) |
| `RtlAddRange` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlCopyRangeList` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlDeleteOwnersRanges` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlDeleteRange` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlFindRange` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlFreeRangeList` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlGetFirstRange` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlGetNextRange` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlInitializeRangeList` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlInvertRangeList` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |
| `RtlIsRangeAvailable` | N | N | N | N | N | N | ok | [wdm-120-xp-step12](../testing/wdm-120-xp-step12.md) |

## Debug output and raised exceptions

On 95 `vDbgPrintEx` uses a fixed error-bit mask regardless of component ID and treats levels of 32 or more as masks, with output limited to 255 characters; the legacy `DbgPrintEx` keeps unfiltered output. NT keeps its default extended loggers and a break-status logger. The two raise names need the installed WINWDM structured exception segment and the option on 95, and on NT 3.1 and 3.5 take the fallback only after native `ExRaiseStatus` resolves.

Records: step 11.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `DbgPrintEx` | A | A | A | A | A | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `vDbgPrintEx` | O | A | A | A | A | N | N | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `DbgBreakPointWithStatus` | N | A | A | A | ok | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `KdDisableDebugger` | N | A | A | A | A | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `KdEnableDebugger` | N | A | A | A | A | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `RtlGetCallersAddress` | N | ok | ok | ok | ok | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `RtlWalkFrameChain` | N | N | N | N | N | N | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `ExRaiseAccessViolation` | O | O | O | ok | ok | ok | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |
| `ExRaiseDatatypeMisalignment` | O | O | O | ok | ok | ok | ok | [wdm-120-xp-step11](../testing/wdm-120-xp-step11.md) |

## Timers and UUIDs

No verified timer-delivery or UUID source exists on the marked hosts. NT 3.51 supplies `ZwCreateTimer` and `ZwSetTimer` through wrappers over the system's names, retained partial.

Records: step 9; src/host/hexport.c.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ZwCreateTimer` | N | N | N | A | N | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md) |
| `ZwSetTimer` | N | N | N | A | N | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md) |
| `ZwCancelTimer` | N | N | N | N | N | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md) |
| `ExUuidCreate` | N | N | N | N | N | N | ok | [wdm-120-xp-step9](../testing/wdm-120-xp-step9.md) |

## IoReleaseRemoveLockAndWaitEx on the 98 family

The supplement supplies `IoReleaseRemoveLockAndWaitEx` on Windows 98
First Edition as part of its complete remove-lock group. Windows 98
Second Edition and Windows Me use their native partners. The supplement
leaves the wait routine unavailable on those systems by design
(question 503).

Records: 0042 section 4.3; 0041 section 9.

| Name | 95 | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 | 98 SE, Me | 2000 | Records |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `IoReleaseRemoveLockAndWaitEx` | ok | ok | ok | ok | ok | N | ok | [0005](../design/0005-wdm-110-surface.md) |

## NDIS 5.1

WINWDM hosts NDIS 5 miniports beside the system's own NDIS on Windows 95 and NT 3.1 to 4.0 (`WKNDIS.SYS`, design record 0043) and gives an NDIS 5.1 miniport the 5.1 names that Windows 98 Second Edition, Me and 2000 lack through the `WKN51` layer (design record 0044). The 22 names NDIS 5.1 adds to 5.0 are listed in [the NDIS 5.1 gap note](../testing/wdm-120-ndis51-gap.md), section 5.

| Name or feature | 95 and NT 3.1 to 4.0 (`WKNDIS.SYS`) | 98 SE, Me (`WKN51`) | 2000 (`WKN51` stub) | Records |
| --- | --- | --- | --- | --- |
| `NdisIMGetCurrentPacketStack` | A: answers NULL with `StacksRemaining` FALSE | A: as the host | A: as the host | [0043](../design/0043-ndis-51-level.md) section 3.1; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 |
| `NdisIMNotifyPnPEvent` | A: answers success, nothing forwarded | A: as the host | A: as the host | the same |
| `NdisQueryPendingIOCount` | A: answers failure with a count of 0 | A: as the host | A: as the host | the same |
| `NdisSetPacketCancelId`, `NdisGetPacketCancelId`, `NdisCancelSendPackets` | provided (a field of the packet's reserved area; cancel acts on a live translator claim's binding and id) | A on the shared path: set does nothing, get answers NULL, cancel is a no-op; routed adapters get working forms | routed adapters get working forms | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table and 3.2.1 |
| `NdisSetTimerEx` | provided | N on the shared path: a timer of the system's `NdisMInitializeTimer` cannot be told from an ordinary one; provided on the routed path (its stub wraps `NdisMInitializeTimer`) | provided (the stub's own `NdisMInitializeTimer`) | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table (question 461) |
| `NdisGetPoolFromPacket` | provided | N: not read to hold the pool handle on 98 and Me | provided | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table (question 463); `src/ndis/wkn51.c` |
| `NdisDeregisterTdiCallBack` | provided: clears the callbacks `NdisRegisterTdiCallBack` keeps and never calls | N: the transport callback is outside the miniport interface | N: native NDIS owns the registration | [0043](../design/0043-ndis-51-level.md) section 3.1; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2 table |
| `NdisGetVersion` | 5.1, or 5.0 when capped by `NdisMaxLevel` | 5.0 on the shared path; a per-image opt-in on the routed path | a per-image opt-in | [0043](../design/0043-ndis-51-level.md) section 3.4; [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2.1 |
| NDIS 5.1 OIDs (27 of 802.11 in the XP DDK, nine more in WDK 7.1, seven others) | 95: passed. NT 3.1 to 4.0: not passed; queries are answered from what the instance holds and other sets are refused | not determined | not determined | [0043](../design/0043-ndis-51-level.md) section 3.4 |
| Task offload, Plug and Play and power OIDs, WMI | not passed between the hosted miniport and the system; adapters stay at D0 | not determined | not determined | [Release notes](release-notes.md), "Limits of the code" |

On Windows 95 and NT, `WKNDIS.SYS` also answers four names with fixed values (design record 0043, section 3.1; `src/ndis/wkndis.c`): `NdisGetCurrentProcessorCpuUsage` gives 0, `NdisGetCurrentProcessorCounts` gives the tick count for idle and kernel time, and `NdisMPromoteMiniport` and `NdisMSetMiniportSecondary` answer `NDIS_STATUS_NOT_SUPPORTED`. They are outside the 22 names of the gap note, so the README counts leave them out.

## AVStream and Kernel Streaming

| Feature | 95 | NT 3.1 to 4.0 | 98 SE, Me | 2000 |
| --- | --- | --- | --- | --- |
| AVStream capture | N: the release images refuse the video operations (the QA image has them) | L: selected XP minidrivers (the first target is the XP SP3 `usbvideo.sys`); on NT 3.51 closing the capture pin can hang | L: a qualification path with the supplement; camera detach can fault, and on Me cancellation from the issuing thread can fail | L: an adopted driver whose KS imports are missing gets the supplement's private AVStream provider, and only if it supplies the whole KS import group |

Records: [AVStream capture drivers](avstream.md), [design record 0050](../design/0050-avstream.md) and [design record 0053](../design/0053-gateway-stream-pins.md).

## Not determined

- Windows 95 RTM and OSR2 are one column: the records and the inventory carry the same entry for both, and no record separates them for these names.
- The NDIS entries for 98 SE, Me and 2000 on the OIDs and on task offload, Plug and Play, power and WMI are not stated in the records read.
- What `HalDispatchTable` provides beyond being a retained partial data export is not determined here.
- Which of the `P` names are in fact exact is open until each is checked against Windows XP (step 13 checkpoint).
