# 0192 - WDM 6.00 names that drivers use, exact on NT 3.1 to 4.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing. The scope is the maintainers' (maintainers: "The 13 in use (Recommended)").

Roadmap task 1.10. Amends records [0086](0086-nt-wdm600-and-kmdf.md) (section 3.5, the rows of the names below).

## 1. The scope

At the 6.00 level `WDMHOST.SYS` lacks or approximates 231 names of WDM 1.30, 6.00 and the Windows 7 kernel additions, 95 of them those of the transaction manager and the transacted registry. Of the rest, 87 can be made exact with little work (section 6), 20 with much (section 7), and 29 not at all; [the page of approximate names](../using/approximate-apis.md#names-that-cannot-be-exact-on-nt-31-to-40) gives the reason for each of the last.

This record takes the 13 of the 87 that a driver known to the project or Microsoft's KMDF 1.11 uses. Nine are done here, eight of them exact on every system but for the display settings of `PoRegisterPowerSettingCallback` on NT 4.0 (section 3.4), and `RtlRandomEx` as near as its page can be checked (section 3.6):

- `ObDereferenceObjectDeferDelete`
- `KeInitializeThreadedDpc`
- `EtwWrite`
- `PoRegisterPowerSettingCallback`
- `IoConnectInterruptEx`, `IoDisconnectInterruptEx`
- `RtlRandomEx`
- `RtlIsNtDdiVersionAvailable`, `RtlIsServicePackVersionInstalled`

The other four are done in record [0194](0194-last-four-wdm-names-in-use-nt.md): `KeAreApcsDisabled`, `KeSetTargetProcessorDpc`, `PoSetSystemWake` and `PoGetSystemWake`.

The level the host reports by default stays 1.10. Every level above it has names that are not possible here (record [0006](0006-reported-levels.md)).

## 2. Sources

The contracts are those of Microsoft's reference pages for each routine and of the headers of the WDK 7.1 (`wdm.h`, `ntstatus.h`, `sdkddkver.h`). The code is written from them. WK6USE.SYS also reads Windows 7 itself (section 5). Where Windows 7 and the page differ, the host does what Windows 7 does, and the text says so.

## 3. The names

### 3.1 `ObDereferenceObjectDeferDelete`

The routine drops a reference as `ObDereferenceObject` does, but an object whose last reference goes is deleted later by a system thread, never in the caller's context. A driver uses it where it holds a lock that the object's delete routine would take.

Record 0086 withheld the name: it found no way to hand the reference to a worker without an allocation. None is needed. `ObDereferenceObject` is documented as callable at IRQL up to `DISPATCH_LEVEL`, while an object's delete routine runs at `PASSIVE_LEVEL`. So the system itself has to put the deletion off when the last reference goes at `DISPATCH_LEVEL`. The host therefore raises the IRQL to `DISPATCH_LEVEL`, calls `ObDereferenceObject` and lowers the IRQL again. The guest reading shows it on each release: the close request of a file object dropped this way comes from another thread at `PASSIVE_LEVEL`, and the control, the plain dereference at `PASSIVE_LEVEL`, deletes in the caller's thread before it returns.

`APC_LEVEL` is not enough, so a caller there is raised too. The host calls the dereference it gives hosted drivers, which knows the host's own timer objects. Such a timer is not an object of the system: it has no delete routine and holds no lock of the driver's, so the host frees it at once, at `DISPATCH_LEVEL`.

### 3.2 `KeInitializeThreadedDpc`

Windows can be set to run threaded DPCs as ordinary ones, and the page tells a driver that its routine must therefore work at `DISPATCH_LEVEL`. The host's form is that case. The code does not change; the classification does.

### 3.3 `EtwWrite`

No trace session exists on these systems, so no provider is ever enabled and nothing is recorded, as record 0086 says of `EtwRegister`. What was missing is the status. A write with a handle that no live registration gave returns `STATUS_INVALID_HANDLE`; a write through a live one returns success. The page limits a write to 128 data descriptors, but Windows 7 returns success for 129 while no session enables the provider, and so does the host.

The host's diagnostic log, off unless it is turned on, notes the event's number and size. Each text takes its place in the log in one step, so processors that write at once write to places of their own. A reader can see a text that is not whole yet, and a writer held up while the others fill the whole ring can write over a newer one.

The routine may be called at any IRQL, so it can take no lock. A handle is therefore a slot's number and a generation number, and one aligned read of the slot tells whether the registration is live. Slots come in blocks of 64 that are added when needed and not freed. There is room for 4096 registrations at a time; a further one returns `STATUS_INSUFFICIENT_RESOURCES`.

### 3.4 `PoRegisterPowerSettingCallback`

The callback is given the setting's present value, and then every change. The page allows the first call before the registration returns, and the host makes it then. The host gave a value for four settings. It now has one for each documented setting that can be stated for such a machine. They are fixed values, not measurements:

| Setting | Value |
| --- | --- |
| Power source | mains |
| Display, disk, sleep and hibernation timeouts | 0, never |
| Monitor power, console display | on |
| Personality and active scheme | the GUID of the scheme with the fewest power savings, 16 bytes |

The battery, away mode, the lid and an unknown setting have no value and get no call: Windows 7 makes none for them on a machine without them. Windows 7 makes the first call from another thread, just after the registration returned. The values do not change: these systems have no power policy. On NT 4.0 a display driver can power the display down and the system tells no kernel driver of it, so there the name stays approximate.

### 3.5 `IoConnectInterruptEx`, `IoDisconnectInterruptEx`

These systems give a device line interrupts only. Windows does the same for a device that has no message interrupts, and the pages say what it then returns:

- A request by message connects the driver's fallback routine to the line and says so by setting `Version` to `CONNECT_LINE_BASED`. Without a fallback routine it returns `STATUS_NOT_FOUND`.
- A request by line connects every line the device has, with one lock at the highest of their IRQLs. The host connected the first only. If one fails, those connected before it are disconnected and the interrupt object pointer is NULL. As on Windows, the service routine can run before the call returns.
- An unknown `Version` returns `STATUS_NOT_SUPPORTED` and is replaced by `CONNECT_MESSAGE_BASED`, as Windows 7 was read to do.
- A fully specified request without a processor mask returns `STATUS_INVALID_PARAMETER`, as Windows 7 does.

`IoDisconnectInterruptEx` disconnects all lines of the connection.

### 3.6 `RtlRandomEx`

The page promises a value from 0 to MAXLONG - 1 and an updated seed, and gives no sequence. It calls the routine faster than `RtlRandom` and its period longer. The host cannot show that of the older generator, so the name stays approximate. The host calls the system's `RtlRandom`, which each kernel read here exports. For a kernel without it, the host's own generator now steps past MAXLONG, which it could return before.

### 3.7 `RtlIsNtDdiVersionAvailable`, `RtlIsServicePackVersionInstalled`

Both answer for the level the host reports. At 6.00 that is Windows 7 without a service pack. The first answers FALSE for every version with a service pack or a sub-version, as Windows 7 does; the host answered TRUE for an older one. The second compared the whole number; it now answers TRUE for the same version with this service pack or an earlier one, as the page says.

## 4. The code

- `src/host/h600use.c` and `.h`: the deferred dereference, the provider handles, the power values and the lines of a device.
- `src/host/hreslist.h`: the end of a full resource descriptor with its device-specific data, used here and by `src/host/hpnp.c`, which copied such a list short.
- `src/host/hlog.c`: a text's place in the log is taken in one step.
- `src/host/hwdm600.c` and `src/host/h600pure.h`: the routines that use them, the statuses, the service pack rule and the generator. The deferred dereference is supplied when the system's `ObDereferenceObject` resolves.
- `src/qa/infconv/drvnames.h` is generated again: a converted INF no longer refuses a driver for `ObDereferenceObjectDeferDelete`.

`IoIsWdmVersionAvailable` (6,1) at the 6.00 level is FALSE since this record (`WhLevelAvailable`, `src/host/htree.c`), as Windows 7 answers; record 0086, section 3.2, had left TRUE as an allowance until that was read. `RtlIsNtDdiVersionAvailable` still answers TRUE up to Windows 7. `htree_test` and the host's self-test hold it.

## 5. Tests

- `src/qa/h600use_test.c` tests each routine on the host. `src/qa/h600use_alter.py` alters `h600use.c` and `h600pure.h` in 29 ways, each of which the test must refuse, and holds 14 lines of `hwdm600.c` that bind it. `src/qa/hwdm600_test.c` holds the names' requirements.
- `src/qa/wk6use.c` is a guest probe, WK6USE.SYS. Under the host it calls the nine names and checks each result, the interrupts on a real line of an emulated device. The line is connected four times, and each connection counts its own interrupts, so one that was not disconnected shows; after the last, the device asks once more and no count may change. On Windows 7 the same image calls Windows' own routines and prints what they return.
- `src/qa/wkw600t.c` expects the deferred dereference to be supplied.
- The readings are in [wdm-600-names-in-use-readings.md](../testing/wdm-600-names-in-use-readings.md).

## 6. Names that can be exact with little work (87)

"Used by" comes from the imports and the embedded names of 246 x86 driver images the project has at hand and the imports of KMDF 1.11. "Next" is the roadmap's task for the version after 1.7. Record [0218](0218-small-wdm-600-names-nt.md) does those. "Feasible" rests on reading the code and the pages; each name still needs its test and its guest reading.

| Name | State before this record | Differs from the documented behaviour | How | Base in another record | Used by | Where it is done |
| --- | --- | --- | --- | --- | --- | --- |
| `ObDereferenceObjectDeferDelete` | missing, 3.1-4.0 | not supplied; record 0086 said it cannot be | Section 3.1 | - | imported by arusb_win7.sys | here |
| `ObDereferenceObjectDeferDeleteWithTag`, `ObReferenceObjectByHandleWithTag`, `ObReferenceObjectByPointerWithTag`, `ObfReferenceObjectWithTag`, `ObfDereferenceObjectWithTag` | missing, 3.1-4.0 | not supplied | The tag only feeds reference tracing, which these systems lack; forward to the untagged routine | - | - | next |
| `KeAreAllApcsDisabled` | missing, 3.1-4.0 | not supplied | With no guarded region on the system the answer is IRQL >= APC_LEVEL, plus the host's own state if any | - | - | next |
| `KeAcquireGuardedMutexUnsafe`, `KeReleaseGuardedMutexUnsafe` | missing, 3.1-4.0 | not supplied | Exact for a caller already at APC_LEVEL (the only lawful caller here, as guarded regions cannot be entered). Little use alone: drivers that import it normally import KeEnterGuardedRegion too | - | - | next |
| `KeAreApcsDisabled` | approximate, 3.1-4.0 | answers only on 12 or so kernels identified by checksum; withheld on any other service pack | Take the thread's count from the system's own critical region routines when the host starts, instead of a list of images | - | KMDF 1.11 | record 0194 |
| `ExAcquireRundownProtection`, `ExAcquireRundownProtectionEx`, `ExInitializeRundownProtection`, `ExReInitializeRundownProtection`, `ExReleaseRundownProtection`, `ExReleaseRundownProtectionEx`, `ExRundownCompleted`, `ExWaitForRundownProtectionRelease` | missing, 3.1-4.0; in no record or page | not supplied; Windows 7's wdm.h declares them, so a 6.00 driver may import them | Portable: one count and one event | - | - | next |
| `ExAcquireRundownProtectionCacheAware`, `ExAcquireRundownProtectionCacheAwareEx`, `ExReInitializeRundownProtectionCacheAware`, `ExReleaseRundownProtectionCacheAware`, `ExReleaseRundownProtectionCacheAwareEx`, `ExRundownCompletedCacheAware`, `ExWaitForRundownProtectionReleaseCacheAware` | missing, 3.1-4.0; the page says so for 9x and 2000 only | not supplied, so the four names below cannot be used | Same code as the plain family over the one opaque cell | - | - | next |
| `ExAllocateCacheAwareRundownProtection`, `ExFreeCacheAwareRundownProtection`, `ExInitializeRundownProtectionCacheAware`, `ExSizeOfRundownProtectionCacheAware` | approximate, 3.1-4.0 | one shared cell, not one per processor; the seven partners are missing | The cell is opaque: exact once the partners exist. Performance only differs | - | - | next |
| `KeAcquireSpinLockForDpc`, `KeReleaseSpinLockForDpc`, `KeAcquireInStackQueuedSpinLockForDpc`, `KeReleaseInStackQueuedSpinLockForDpc` | missing, 3.1-4.0; in no record or page | not supplied; companions of threaded DPCs | DPCs always run at DISPATCH_LEVEL here, so these are the DpcLevel forms | - | - | next |
| `KeInitializeThreadedDpc` | approximate, 3.1-4.0 | runs as an ordinary DPC | Section 3.2 | - | imported by mosumac.sys | here |
| `KeSetCoalescableTimer` | approximate, 3.1-4.0 | tolerance ignored | Tolerance is permission, not a promise. Exact on 4.0; on 3.1-3.51 a periodic timer keeps the KeSetTimerEx limit | - | - | next |
| `KeSetTargetProcessorDpc` | missing, 3.1 and 3.5 (given to Microsoft's KMDF library only) | not supplied to other drivers | Exact with one processor; a multiprocessor 3.1 or 3.5 is not possible (no targeted DPC) and stays refused | - | KMDF 1.11; imported by mosumac.sys | record 0194 |
| `KeSetTargetProcessorDpcEx` | approximate, 3.1 and 3.5 | STATUS_NOT_IMPLEMENTED on a multiprocessor | As above: exact on one processor, reclassify; multiprocessor not possible | - | - | next |
| `KeQueryNodeActiveAffinity`, `KeRegisterProcessorChangeCallback` | approximate, 3.1-4.0 | depends on a known processor mask | One node, no hot-add: exact wherever the mask is known, which is when it is supplied. Reclassify after a contract test | - | - | next |
| `EtwWrite` | approximate, 3.1-4.0 | nothing is recorded | Section 3.3 | - | KMDF 1.11 | here |
| `EtwWriteTransfer` | approximate, 3.1-4.0 | nothing is recorded | Same reasoning as EtwRegister (already ok): exact for a system with no trace session. Check the status for a bad handle | - | - | next |
| `EtwWriteEx`, `EtwWriteString` | missing, 3.1-4.0 | not supplied | As EtwWrite | - | - | next |
| `PcwRegister`, `PcwUnregister`, `PcwCreateInstance`, `PcwCloseInstance` | approximate, 3.1-4.0 | no consumer ever reads the counters | Exact when nothing reads them, except the null-pointer, overflow and Count checks, which are to be fixed | - | - | next |
| `PcwAddInstance` | missing, 3.1-4.0 | not supplied | Callable only from a callback that never runs here; supply it with its checks | - | - | next |
| `PoCreatePowerRequest`, `PoSetPowerRequest`, `PoClearPowerRequest` | approximate, 3.1-4.0 | counts kept, no power policy told | These systems have no idle sleep to hold off; exact in results. Reclassify after checking the statuses | - | - | next |
| `PoStartDeviceBusy`, `PoEndDeviceBusy`, `PoSetDeviceBusyEx` | approximate, 3.1-4.0 | only resets an idle counter; no busy period | Builds on the idle detection of record 0185 | 0185 | - | next |
| `PoSetSystemWake`, `PoGetSystemWake` | approximate, 3.1-4.0 | set does nothing, get answers FALSE always | Keep the mark for power IRPs, which only the host makes here | - | KMDF 1.11 | record 0194 |
| `PoRegisterPowerSettingCallback` | approximate, 3.1-4.0 | first call made for 4 settings only; no later changes | Section 3.4 | - | imported by rtwlanu.sys, rtwlanu_Vista.sys | here |
| `IoCheckShareAccessEx`, `IoSetShareAccessEx` | approximate, 3.1-4.0 | no exemption for files opened to ignore sharing | No file object on these systems can carry that mark: exact. Reclassify after a contract test | - | - | next |
| `IoConnectInterruptEx`, `IoDisconnectInterruptEx` | approximate, 3.1-4.0 | message requests always become line interrupts; an unknown version leaves Version as it was | Section 3.5 | - | named in rdcuhlpr.sys | here |
| `IoGetAffinityInterrupt` | approximate, 3.1-4.0 | gives every active processor, not the interrupt's own mask | Record the mask in the host's connect wrapper | - | - | next |
| `ExEnterCriticalRegionAndAcquireResourceExclusive`, `ExEnterCriticalRegionAndAcquireResourceShared` | approximate, 3.1-4.0 | returns NULL | The value is the GUI thread pointer, NULL for system threads anyway; WDM drivers may not use it. Confirm and reclassify | - | - | next |
| `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` | missing, 3.1-4.0 | not supplied | Same wrapper over ExAcquireSharedWaitForExclusive, which all four have | - | - | next |
| `ExInitializeLookasideListEx`, `ExDeleteLookasideListEx`, `ExFlushLookasideListEx` | approximate, 3.1-4.0 | cache depth is fixed; not in the system's trimming list | Depth is no part of the contract. Check quota and fail-no-raise flags | - | - | next |
| `RtlCompareUnicodeStrings`, `RtlDowncaseUnicodeChar` | approximate or unclassified, 3.1-4.0 | case rules from the old kernel's table; downcase handles Latin-1 only | Use the XP case table already in the tree for Windows 95 | - | - | next |
| `RtlRandomEx` | approximate, 3.1-4.0 | other sequence than Windows 7; on kernels without RtlRandom a weak generator | Section 3.6 | - | imported by rtump62x86.sys, rtump63x86.sys | here |
| `RtlIsNtDdiVersionAvailable` | approximate, 3.1-4.0 | answers the chosen level, not the real system | Section 3.7 | - | named in ftdibus.sys | here |
| `RtlIsServicePackVersionInstalled` | approximate, 3.1-4.0 | compares the whole version for equality | Section 3.7 | - | imported by arusb_lh.sys, athur.sys | here |
| `sprintf_s`, `sscanf_s` | approximate, 3.1-4.0 | wide text above 7Fh prints "?"; sscanf_s has a subset of conversions | Convert through the system's code page routine, add the missing conversions | - | - | next |
| `KdChangeOption` | supplied; the page wrongly says missing | always STATUS_DEBUGGER_INACTIVE | Exact with no debugger. With one attached the options cannot be changed; document | - | - | next |
| `KdRefreshDebuggerNotPresent` | unclassified, 3.1-4.0 | always answers "no debugger" | Answer from KdDebuggerEnabled, exported by all four | - | - | next |
| `IoWithinStackLimits` | unclassified, 3.1-4.0 | none found in the code | Classify, with a test | - | - | next |
| `IoRegisterContainerNotification`, `IoUnregisterContainerNotification`, `IoGetContainerInformation` | missing, 3.1-4.0 | not supplied (95 and 98 have them) | No sessions on these systems: bring the 95 form over | - | - | next |
| `KeSaveExtendedProcessorState`, `KeRestoreExtendedProcessorState` | missing, 3.1-4.0 | not supplied | No XSAVE state here, so it is the floating-point save; needs 0183 merged | 0183 | - | next |
| `SeSetAuditParameter`, `SeComputeAutoInheritByObjectType` | missing, 3.1-4.0 | not supplied | Pure data routines; no system facility needed | - | - | next |
| `CmKeyObjectType` | missing, 3.1-4.0 | not supplied | The kernel's real type, found as 0185 finds the event type | 0185 | - | next |
| `ZwOpenKeyEx` | missing, 3.1-4.0; in no record or page | not supplied | ZwOpenKey plus option checks | - | - | next |

## 7. Names that can be exact with much work (20)

| Name | State | Differs from the documented behaviour | How, or why it is large | Used by |
| --- | --- | --- | --- | --- |
| `IoGetDevicePropertyData` | approximate, 3.1-4.0 | 17 of the system properties come from the host; the rest answer "not found" | Fill the documented DEVPKEY set from the host's tree and INF data; driver-store and localized values have no source | named in rdcucm.sys |
| `IoSetDevicePropertyData` | approximate, 3.1-4.0 | 17 of the system properties come from the host; the rest answer "not found" | Fill the documented DEVPKEY set from the host's tree and INF data; driver-store and localized values have no source | - |
| `IoUnregisterPlugPlayNotificationEx` | approximate, 3.1-4.0 | a driver that unregisters only in DriverUnload is never unloaded | Rework the unload claim so that a live registration does not block it; risk of callbacks into freed code | - |
| `ExSetResourceOwnerPointerEx` | approximate on 3.1 and 4.0, missing on 3.5 and 3.51 | no priority boost for a transferred owner; no setter at all on 3.5 and 3.51 | 3.5 and 3.51 need the resource changed under the kernel's own lock from each release's DDK layout | - |
| `MmAllocatePagesForMdlEx` | approximate, 3.1-4.0 | no-wait, contiguous-chunk and uncommon cache requests answer NULL | Own page collection with contiguous chunks; write-combined is not possible | - |
| `MmAllocateContiguousMemorySpecifyCacheNode` | approximate, 3.1-4.0 | uncached only on one processor without PAE; no write-combined | Remapping with MmMapIoSpace for uncached; write-combined is not possible | - |
| `IoGetIoPriorityHint`, `IoSetIoPriorityHint` | missing, 3.1-4.0 | not supplied | Needs proof on every kernel that the IRP flag bits Windows 7 uses are free and cleared on reuse; 0086 refused it for want of that | - |
| `IoRequestDeviceEjectEx` | missing, 3.1-4.0 | not supplied; IoRequestDeviceEject itself does nothing | Eject transaction in the host's Plug and Play with query, removal and completion | - |
| `KeIpiGenericCall` | missing, 3.1-4.0 | not supplied | Easy on one processor. Several: rendezvous by targeted DPCs on 3.51 and 4.0, with a deadlock risk above DISPATCH_LEVEL; not possible on multiprocessor 3.1 and 3.5 | named in RDCUPFW.SYS |
| `KeQueryLogicalProcessorRelationship` | missing, 3.1-4.0 | not supplied | CPUID on each processor; on multiprocessor 3.1 and 3.5 a thread cannot be moved | - |
| `EmClientQueryRuleState`, `EmClientRuleDeregisterNotification`, `EmClientRuleEvaluate`, `EmClientRuleRegisterNotification`, `EmProviderDeregister`, `EmProviderDeregisterEntry`, `EmProviderRegister`, `EmProviderRegisterEntry` | missing, 3.1-4.0 | not supplied | A rule manager with providers, entries and notifications; no rule database exists here | - |
| `IoGetBootDiskInformationLite` | missing, 3.1-4.0 | not supplied | With the disk names of section 8 | - |

## 8. WDM 1.20 names left on NT

These come from the page of approximate names and record 0090. "P" means supplied and not yet compared with Windows XP.

| Names | Systems | What is left | Class |
| --- | --- | --- | --- |
| `ExInterlockedFlushSList`, `KePulseEvent` (3.1, 3.5), `KeFlushQueuedDpcs`, `KeQueryActiveProcessors`, `ExIsProcessorFeaturePresent` (3.x), `IoReportResourceUsage`, `HalGetBusDataByOffset`, `HalSetBusData`, `MmLockPagableSectionByHandle` (3.1, 3.5), `RtlValidRelativeSecurityDescriptor`, `DbgPrintEx`, `vDbgPrintEx`, `ExUuidCreate` | as named | P: a guest comparison with XP each | small, guest time |
| `RtlWriteRegistryValue`, `RtlDeleteRegistryValue`, `IoRegisterBootDriverReinitialization`, `PoSetSystemState`, `PsGetVersion` (3.x), `HalDispatchTable`, `MmMapVideoDisplay` (3.x), `RtlGetVersion`, `RtlVerifyVersionInfo`, `RtlWalkFrameChain`, `IoCreateNotificationEvent` (3.x), `KeQueryRuntimeThread`, `NlsMbOemCodePageTag` (3.1), `MmSystemRangeStart` | as named | compare, correct small differences or widen image lists | small |
| `IoVolumeDeviceToDosName`, `RtlVolumeDeviceToDosName`, `HalAllocateCrashDumpRegisters` (3.1), `IoSetSystemPartition` (the code has a form; the page marks it not provided) | 3.1-4.0 | write or classify | small |
| Four in-stack queued spin locks | 3.1-4.0 | first-come order on several processors | small to medium |
| Six Lite resource names, `ZwSetInformationFile` | 3.1 | owner boosts; rename and link | large |
| `PsGetCurrentProcessId`, `PsGetCurrentThreadId` | 3.1-3.51 | identified kernels only | small to medium |
| Disk names: `IoCreateDisk`, `IoGetBootDiskInformation`, `IoReadDiskSignature`, `IoReadPartitionTableEx`, `IoWritePartitionTableEx`, `IoSetPartitionInformationEx`, `IoVerifyPartitionTable`, `HalExamineMBR` | 3.1-4.0 | MBR and GPT code; writes to disks | large |
| `IoReportDetectedDevice`, `IoReportResourceForDetection`, `IoAssignResources` and `HalAssignSlotResources` (3.1), `MmAdvanceMdl`, `ZwCreateTimer`, `ZwSetTimer`, `ZwCancelTimer`, `ExAllocatePoolWithTagPriority` | as named | new mechanisms; some residue has no exact form | large |

## 9. Corrections to the page

The page of approximate names said otherwise than the code in four places, corrected with this record:

- `ExSetResourceOwnerPointer` is not provided on NT 3.5 and 3.51.
- `ExAcquireSharedStarveExclusive` and `ExReinitializeResourceLite` are not provided on NT 3.5.
- `KdChangeOption` is supplied on NT 3.1 to 4.0, at every level.
- `KeQueryRuntimeThread` is supplied on the identified kernels of NT 3.5 and 3.51.
