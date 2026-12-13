# The approximations of the WDM 6.00 names on Windows 9x

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What each tier A and tier B name of design record 0083 is on Windows 95 (`WINWDM.386`) and on the 98 family (`WKW120.SYS`), by the maintainers' rule (maintainers: "WINWDM should fix all the approximated functions where possible."): exact where the system allows, an approximation only where a facility of the system is missing, which is named. Read from the forms of `src/kernel/wdm600.c` by the lane that wrote them; the user document `docs/using/approximate-apis.md` is edited through main from this table.

| Name | Result | Missing facility or limit |
|---|---|---|
| `KeEnterGuardedRegion` | Approximate | No kernel APC delivery to suppress. |
| `KeLeaveGuardedRegion` | Approximate | No kernel APC delivery to resume. |
| `KeAreAllApcsDisabled` | Approximate | Reports guarded depth and IRQL. The backend has no APC delivery state. |
| `KeAreApcsDisabled` | Approximate | Reports hosted guarded and critical regions. The supplement cannot inspect native critical-region state. |
| `KeInitializeGuardedMutex` | Exact | Initializes the guarded-mutex state and gate. |
| `KeAcquireGuardedMutex` | Approximate | Mutual exclusion and guarded depth work. The backend has no APC delivery. |
| `KeReleaseGuardedMutex` | Approximate | Releases the mutex and leaves the guarded region. The backend has no APC delivery. |
| `KeTryToAcquireGuardedMutex` | Approximate | The try-acquire and guarded count work. The backend has no APC delivery. |
| `KeAcquireGuardedMutexUnsafe` | Exact | Acquires the underlying mutex. |
| `KeReleaseGuardedMutexUnsafe` | Exact | Releases the underlying mutex. |
| `KeExpandKernelStackAndCallout` | Managed stack switch on both backends | The 98-family direct-call path knows only its current native stack page. Larger requests use the VMM's alternate stack service. Without that platform bridge, requests exceeding the page's remaining room minus 128 bytes return STATUS_NO_MEMORY. The Windows 8.1 checked x86 kernel is the closest binary held. It returns 0xC00000F1 for sizes above 0xE800 and 0xC00000F2 at DISPATCH_LEVEL, with no callout in either case. The binary contradicts the WDK 7.1 DISPATCH_LEVEL annotation for the non-Ex form. Above DISPATCH_LEVEL WINWDM returns STATUS_INVALID_PARAMETER in place of bug check 0xA. The KeExpandStackException probe raises ExRaiseAccessViolation on the alternate stack and checks the handler and restored caller stack; it passes on Windows 95 RTM and OSR2, 98 FE, 98 SE and Me (`docs/testing/wdm-600-9x-readings.md` section 3.8). |
| `KeQueryUnbiasedInterruptTime` | Subtracts observed suspend intervals | Windows 95 uses CONFIGMG APM events. The 98 family uses VPOWERD suspend and resume events. If VPOWERD is unavailable at `Device_Init`, registration is retried once at `Init_Complete`. Intervals outside those notifications, including when the service remains unavailable or registration fails, cannot be subtracted. The guest readings check that the time rises monotonically during boot; the subtraction across a suspend and resume is host-tested only (no suspend in the emulator readings). |
| `IoGetDevicePropertyData` | Approximate | Maps the legacy devnode properties, including class GUID and UI number conversions. There is no unified store for other keys. |
| `IoSetDevicePropertyData` | Approximate | Supports the legacy friendly name. The store has no transient or locale-specific values, and lacks arbitrary writable keys. |
| `IoGetDeviceInterfacePropertyData` | Approximate | Reads friendly name and hosted enabled state and class GUID. There is no unified store, and the 98 interface registry API lacks the metadata query. |
| `IoSetDeviceInterfacePropertyData` | Approximate | Stores or deletes the persistent friendly name. There is no transient, localized, or arbitrary interface property store. |
| `IoGetIoPriorityHint` | Exact for IRP bookkeeping | Reads the stored hint or the normal default. |
| `IoSetIoPriorityHint` | Approximate | Stores the hint. The I/O scheduler has no priority-aware dispatch. |
| `PoSetSystemWake` | Exact | Sets the IRPs wake flag. |
| `PoGetSystemWake` | Exact | Reads the IRPs wake flag. |
| `PoRegisterPowerSettingCallback` | Approximate | Keeps the registration. There is no system power-setting source to invoke it. |
| `PoUnregisterPowerSettingCallback` | Exact for handle lifetime | Validates and removes the registration. |
| `EtwRegister` | Approximate | Keeps the provider and its enable state. There is no ETW session controller. |
| `EtwUnregister` | Exact for handle lifetime | Validates and removes the provider. |
| `EtwEventEnabled` | Approximate | No ETW session provides event filters. |
| `EtwProviderEnabled` | Approximate | No ETW session supplies enable, level, or keyword settings. |
| `EtwWrite` | Approximate | No ETW session buffer or reader. |
| `EtwWriteTransfer` | Approximate | No ETW session buffer for the event or related activity ID. |
| `EtwActivityIdControl` | Per-thread state | On the 98 family the VxD supplies the VMM thread handle and removes the value at Destroy_Thread. A failed per-thread allocation returns STATUS_INSUFFICIENT_RESOURCES. |
| `IoConnectInterruptEx` | Fully specified interrupts on both backends | Windows 95 can also connect a PDO-based line and use it as the fallback for a message request. The 98-family supplement supports the fully specified route with caller-supplied vector, IRQL and sharing parameters. It refuses PDO-based line connection and message-to-line fallback. Neither backend supports MSI. A line request that cannot be served sets the parameters' Version to `CONNECT_FULLY_SPECIFIED` whatever the reason, also for a PDO with no interrupt resource, where Windows 7 leaves it unchanged; a driver that retries fully specified gets the same failure. |
| `IoDisconnectInterruptEx` | Exact for line connections | Disconnects the line object, including a line fallback. |
| `IoRequestDeviceEjectEx` | Queued ejection with completion on 98 SE and Me | Windows 95 and 98 FE lack CONFIGMG service 007Ch. Subtree removal cannot safely substitute for the native eject transaction, which coordinates PnP vetoes and hardware ejection. Host-tested only: the completion has no guest reading yet (it needs a device the system can eject). |
| `MmIsIoSpaceActive` | Exact for tracked hosted mappings | Uses live `MmMapIoSpace` ranges. The 98 supplement cannot inspect the systems mappings. |
| `KeSetCoalescableTimer` | Approximate | No tolerance window in the timer queue. |
| `KeInitializeThreadedDpc` | Approximate | No threaded DPC queue. |
| `KeFlushQueuedDpcs` | Exact for the hosted queue | The supplement has no native queue-wide drain primitive. |
| `KeQueryLogicalProcessorRelationship` | Hardware cache enumeration | Reports the single core, node, package and group, with caches from CPUID. A processor with no CPUID cache data produces zero cache records. |
| `MmAllocateContiguousMemorySpecifyCacheNode` | Approximate for cache modes | The single NUMA node is covered. The VMM allocator cannot safely create a second cache policy for contiguous RAM. |
| `ExInitializeLookasideListEx` | The lookaside allocation policy is stored | The Windows 95 resident pool has no pageable or session-specific pool. On the 98 family, initialization with RAISE_ON_FAIL and the default allocator returns STATUS_NOT_SUPPORTED when the native ExRaiseStatus export is absent. A custom allocator receives pool type bit 0x10 and must raise on allocation failure. With the export present, the default allocator raises STATUS_INSUFFICIENT_RESOURCES on allocation failure. |
| `ExReleaseResourceAndLeaveCriticalRegion` | Approximate | Uses the same gate as the exclusive and shared acquires. The Lite provider drops a hold owned by the current thread before leaving the critical region. Windows 9x has no kernel APC delivery to defer. |
| `ExSetResourceOwnerPointerEx` | Exact on Windows 95; approximate on the 98 family | Windows 95 hands the hosted resource to the tagged owner. On the 98 family `NTKERN.VXD` has no owner-pointer setter, so the acquiring thread keeps the hold (see below). |
| `ExEnterCriticalRegionAndAcquireResourceExclusive` | Approximate | Acquires the resource inside the system's critical region: on 98 Second Edition and Millennium Edition the system's exported `KeEnterCriticalRegion` and `KeLeaveCriticalRegion`, read through their detector images (`_PELDR_GetModuleHandle` finds no `ntoskrnl.exe` module, record 0039); on 98 First Edition the private pair record 0109 (section 4) binds after its fingerprint; where no pair is bound (a 98 First Edition whose fingerprint does not match) the call returns without acquiring. No kernel APC delivery can be deferred. |
| `ExEnterCriticalRegionAndAcquireResourceShared` | Approximate | Acquires the resource inside the system's critical region: on 98 Second Edition and Millennium Edition the system's exported `KeEnterCriticalRegion` and `KeLeaveCriticalRegion`, read through their detector images (`_PELDR_GetModuleHandle` finds no `ntoskrnl.exe` module, record 0039); on 98 First Edition the private pair record 0109 (section 4) binds after its fingerprint; where no pair is bound (a 98 First Edition whose fingerprint does not match) the call returns without acquiring. No kernel APC delivery can be deferred. |
| `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` | Approximate on Windows 95; refused on the 98 family | Windows 95 acquires the hosted resource; no kernel APC delivery can be deferred. On the 98 family record 0109 refuses its base name `ExAcquireSharedWaitForExclusive` (no native resource ownership and waiter insertion under one lock), so this name is refused for the same reason: a driver importing it is refused at load and `MmGetSystemRoutineAddress` answers NULL. |
| `IoQueueWorkItemEx`, `IoUninitializeWorkItem`, `IoFreeWorkItem` | Embedded queue entries | Freeing or uninitializing a pending item is a caller error. On the 98 family the supplement suppresses the pending callback where it controls the worker, and defers freeing its allocation until dequeue. Caller-provided storage must remain live through dequeue even after uninitialization. Its embedded entry cannot be detached from the native queue. |
| `IoTryQueueWorkItem` | Approximate | Windows 8.1 tries direct handoff to a waiting worker and treats a linked item as a caller error. WINWDM has a single resident worker. The 98-family executive supplies no atomic try-handoff operation for its native work queues. Valid try requests there return FALSE. |
| `IoWithinStackLimits` | Exact for managed stacks, conservative on a native 98-family stack | The expanded stack reports the allocated bounds. On the native 98-family stack the service accepts ranges from the current frame through the end of that page. The documented VMM thread layout does not supply its native ring-0 bounds. |
| `RtlDowncaseUnicodeChar` | Exact on Windows 95 and the 98 family | Reversible Unicode 5.1.0 simple lowercase mappings match the Windows 7 SP1 table across all 65536 UTF-16 code units. The reference routine at RVA `0x2D8745` adds `0x20` for ASCII uppercase and loads the lowercase table at `0x2D8767`. |
| `RtlCompareUnicodeStrings` | Exact on Windows 95 and the 98 family | Windows 7 SP1 x86 at RVA `0x20A3A8` uses the same uppercase table as `RtlUpcaseUnicodeChar`. The loads at `0x20A3D9` and `0x26045F` read the same table pointer. The inverse of the reversible lowercase pairs matches all 65536 uppercase results. |
| `PoCreatePowerRequest` | Approximate | Creates a request and retains its counts. There is no request-aware power policy. |
| `PoSetPowerRequest` | Approximate | Increments the count. No power policy consumes it. |
| `PoClearPowerRequest` | Approximate | Decrements the count. No power policy consumes it. |
| `PoDeletePowerRequest` | Exact for request lifetime | Releases the request. |
| `PoStartDeviceBusy` | Approximate | No device-idle policy can track the busy period. |
| `PoEndDeviceBusy` | Approximate | No device-idle policy can end the busy period. |
| `PoSetDeviceBusyEx` | Approximate | Uses the legacy busy call when present. The hosted backend has no actionable idle counter. |
| `KdRefreshDebuggerNotPresent` | Approximate | No debugger attachment notification updates the flag. |

`ExSetResourceOwnerPointerEx` on the 98 family: `NTKERN.VXD` exports neither the owner-pointer setter nor release by owner pointer, so with the flags zero the call reaches the supplement's no-op fallback and the acquiring thread keeps the hold: approximate, the missing facility being the system's own resource owner-pointer routine; on Windows 95 the form is exact (the probe reads the tagged-owner handoff).
