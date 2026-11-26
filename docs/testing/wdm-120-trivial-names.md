# The trivial WDM 1.20 names, closed on both backends

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What roadmap task 1.5 (WDM 1.20, release 2) has had closed so far: the names that `wdm-120-ndis51-gap.md` classes trivial, on `WINWDM.386` (the VMM backend) and on `WDMHOST.SYS` (the driver host). Names only, host-tested. **No host reports WDM 1.20**: a name supplied is not a level implemented (design record 0005), the VMM backend still answers 1.0 and the driver host 1.10, and nothing here changes a level a host reports. No NDIS name was touched (`wkndis.def` is another lane's), and no moderate or hard name was.

Nothing was built with MSVC 6.0 here and nothing was run in a guest: the tests are the host tests of `make check` (`gcc` under WSL), and the Windows-built images (`WINWDM.386`, `WDMHOST.SYS`) are for the batch's whole build. The edits to what that build compiles and links are listed in section 4.

## 1. What was closed

The lists `docs/testing/wdm-120-surface/wdm120-surface.csv`, `wdm120-new.csv` and `demand.csv` were updated in place (columns recomputed by `src/qa/wdm_level_surface.py`'s readers of the tables; a name's class is now `supplied` where this work closed it, and its "Why" says so).

**The VMM backend, 58 of the 67 trivial names**, in the order the note's demand asks:

- The nine names that third-party images import (`demand.csv`, usb-wdm-nonfree): `ExAllocatePoolWithTagPriority`, `IoWMIOpenBlock`, `IoWMIQueryAllData`, `IoCsqInitialize`, `IoCsqInsertIrp`, `IoCsqRemoveNextIrp`, `InterlockedPushEntrySList`, `InterlockedPopEntrySList`, and `IoReuseIrp`, which the VMM backend already supplied and the host now does. (`NdisGetVersion`, the tenth, is an NDIS name and is not touched.)
- The 21 bitmap names (`RtlInitializeBitMap`, `RtlSetAllBits`, `RtlClearAllBits`, `RtlSetBit`, `RtlClearBit`, `RtlTestBit`, `RtlSetBits`, `RtlClearBits`, `RtlAreBitsSet`, `RtlAreBitsClear`, `RtlNumberOfSetBits`, `RtlNumberOfClearBits`, `RtlFindSetBits`, `RtlFindClearBits`, `RtlFindSetBitsAndClear`, `RtlFindClearBitsAndSet`, `RtlFindFirstRunClear`, `RtlFindLongestRunClear`, `RtlFindLastBackwardRunClear`, `RtlFindClearRuns`, `RtlFindLeastSignificantBit`) and `IoCsqRemoveIrp`.
- The WMI names (`IoWMIOpenBlock`, `IoWMIQueryAllData`, `IoWMIQueryAllDataMultiple`, `IoWMIQuerySingleInstance`, `IoWMIQuerySingleInstanceMultiple`, `IoWMISetSingleInstance`, `IoWMISetSingleItem`, `IoWMIExecuteMethod`, `IoWMISetNotificationCallback`, `IoWMIHandleToInstanceName`, `IoWMIDeviceObjectToInstanceName`, `WmiTraceMessage`, `WmiTraceMessageVa`, `WmiQueryTraceInformation`).
- The verifier, suite, feature, APC and alignment answers: `MmIsDriverVerifying`, `MmIsVerifierEnabled`, `MmAddVerifierThunks`, `MmProtectMdlSystemAddress`, `ExVerifySuite`, `KeAreApcsDisabled`, `KeGetRecommendedSharedDataAlignment`, `RtlPrefetchMemoryNonTemporal`.
- The short wrappers: `RtlHashUnicodeString`, `RtlInt64ToUnicodeString`, `ExConvertExclusiveToSharedLite`, `IoCreateSynchronizationEvent`, `IoFreeErrorLogEntry`, `KeRemoveByKeyDeviceQueueIfBusy`, `IoForwardIrpSynchronously`, `IoSetCompletionRoutineEx`.

**The driver host, 33 of the 40 trivial names**: the same bitmap and queue routines it did not export (`RtlSetBit`, `RtlClearBit`, `RtlTestBit`, `RtlFindClearRuns`, `RtlFindLastBackwardRunClear`, `RtlFindLeastSignificantBit`; the rest of the bitmap names are the systems' own on every release and the host takes the system's), the four `IoCsq` names, `IoReuseIrp`, the WMI and trace names, the verifier stubs, `ExAllocatePoolWithTagPriority`, `ExVerifySuite`, `KeGetRecommendedSharedDataAlignment` and `RtlPrefetchMemoryNonTemporal`. Where a system exports a name the host takes the system's, as it always has: the new tables come after the system's exports.

## 2. Deferred, and why

- `IoSetStartIoAttributes`, on both backends: its two flags (a deferred StartIo, a non-cancelable StartIo) change how a packet is started and whether it may be cancelled, so a stub would state something false to the driver that asks. Reclassed moderate.
- `IoGetStackLimits` and `IoGetInitialStack`, on the VMM backend: a thread of this backend runs on a stack of its own (`kernel/vxd_sched.c`) whose bounds the platform does not give; a guess from the stack pointer would put a driver's pointer on the stack out of limits. Reclassed moderate there. The host has them.
- `ZwFlushKey`, on the VMM backend: the platform has no registry flush to call (a write on Windows 3.x stays in memory, and Windows 95 is not asked to commit it), so a success would say what is not so. Reclassed moderate there.
- `ExIsProcessorFeaturePresent`, on the VMM backend: some of its features are errata and an emulated FPU, which a constant FALSE would deny; the answer is the processor's. Reclassed moderate there; the host has its own.
- `ExSetResourceOwnerPointer`, on the VMM backend: it pairs with `ExReleaseResourceForThreadLite`, which `WINWDM.386` does not supply either (a 1.10 name; `wdm120-surface.csv`), and the owner of a resource there is a thread of this backend. Reclassed moderate there; the host has both.
- `IoFreeErrorLogEntry`, on the host: a packet of the system's `IoAllocateErrorLogEntry` is freed only by writing it. Reclassed moderate there.
- `ObReferenceSecurityDescriptor`, `ObDereferenceSecurityDescriptor` and `ObLogSecurityDescriptor`, on both: a descriptor the system logs and counts outlives the caller that gave it, which a name that hands back the caller's own descriptor cannot give (the caller may free it and keep the logged one). Reclassed moderate, with the pure descriptor builder and validator they belong to.
- `KeAreApcsDisabled`, on the host: on NT 3.5 and later a hosted driver's `KeEnterCriticalRegion` is the system's own, so a constant FALSE is wrong inside one; the answer is the system's. The VMM backend answers FALSE, its critical region being nothing, and gives the name from its own table (`vxd_wdm.c`), not the shared one. Reclassed moderate on the host.
- `KeRemoveByKeyDeviceQueueIfBusy`, on the host: the busy test and the removal must be one step under the queue's lock, which the system's removal does not allow from outside. Reclassed moderate there; the VMM backend does it under its one processor's masked interrupts.

## 3. What each answer is

The answers are the ones the note's section 4 names; the signatures were read from the Windows XP DDK's `wdm.h` and `ntddk.h` (5.1.2600.1106; facts only, nothing copied), each routine taking the argument bytes its caller pops (stdcall pops its own, so a stub of the wrong size would corrupt a stack): `TRACEHANDLE` is 64 bits (`WmiTraceMessageVa` pops 24 bytes), `InterlockedPushEntrySList`, `InterlockedPopEntrySList` and `RtlPrefetchMemoryNonTemporal` are fastcall, `WmiTraceMessage` is cdecl. The three security descriptor names are in none of the kits' headers (read: every header of the XP DDK and WDK 7.1 at hand), which is a second reason they are left open.

| Name | Answer |
|---|---|
| `IoWMIOpenBlock` | `STATUS_WMI_GUID_NOT_FOUND`, `*DataBlockObject` NULL: nothing collects data (design record 0005, section 3.3) |
| the other `IoWMI*` | `STATUS_INVALID_HANDLE`: no block can have been opened |
| `WmiTraceMessage`, `WmiTraceMessageVa` | `STATUS_INVALID_HANDLE`: no logger runs |
| `WmiQueryTraceInformation` | `STATUS_NOT_SUPPORTED` |
| `ExVerifySuite`, `MmIsDriverVerifying` | FALSE |
| `KeAreApcsDisabled` (VMM) | FALSE: the critical region is nothing there |
| `MmIsVerifierEnabled` | `STATUS_NOT_SUPPORTED`, flags 0 |
| `MmAddVerifierThunks`, `MmProtectMdlSystemAddress` | `STATUS_NOT_SUPPORTED` |
| `KeGetRecommendedSharedDataAlignment` | 64 (more is never wrong) |
| `ExAllocatePoolWithTagPriority` | the backend's pool, paged for the odd pool types and non-paged for the even; tag and priority not kept; a failed allocation gives NULL whatever the flags, `POOL_RAISE_IF_ALLOCATION_FAILURE` included (neither backend can raise a status to a hosted driver; a limit, as it is for `ExAllocatePoolWithQuota` on the VMM backend); freed by `ExFreePool` as any block |
| `RtlHashUnicodeString` | the DDK's multiplier 65599, algorithms 0 and 1, upper-cased by `towupper`'s fold for the case-insensitive form |
| `RtlInt64ToUnicodeString` | base 2, 8, 10 or 16, upper case, `STATUS_BUFFER_OVERFLOW` when the digits do not fit |
| `InterlockedPush/PopEntrySList` | the S-list of `ExInterlocked*EntrySList`, over a lock of the file's own |
| `ExConvertExclusiveToSharedLite` (VMM) | the exclusive owner keeps its recursion as shared holds; the sharers that were waiting at the conversion (and only they) come in at once, whatever exclusive taker waits behind them; refused, with a debug line, for a caller that does not own it |
| `IoCreateSynchronizationEvent` (VMM) | the named-event table of `IoCreateNotificationEvent`, one namespace for both |
| `KeRemoveByKeyDeviceQueueIfBusy` (VMM) | NULL from a queue that is not busy, else the removal by key |
| `IoForwardIrpSynchronously` (VMM) | stack location copied, sent, waited for; FALSE, nothing copied or sent, where no next location is left or no wait is possible |

## 4. How it is built, and what the build must show

- New: `src/kernel/wdmext.c`, the export table of the bitmap and `IoCsq` routines of `bitmap.c` and `csq.c`. Declared without the DDK's types, so the one file builds for both backends with the headers-free flags `bitmap.c` has. Linked as a VMM resident object (`vxd_wdmext`, in `src/kernel/vxd.lnk`) and into `WDMHOST.SYS` (`k_wdmext`, `k_bitmap`, `k_csq`, `k_irp` in `build_msvc.py`'s host group). The VMM loader and the host's resolver look the table up after the portable tables.
- `scripts/imports/wdmhost.sys.allow` gains `ntoskrnl.exe!IoInitializeIrp`, which `irp.c` (for `IoReuseIrp`) calls; `csq.c` adds none (its `IoReleaseCancelSpinLock` is on the list already). The whole build's `check-imports` must agree; this was not run here.
- `WkExtExports` is read by `src/qa/wdm_level_surface.py` and `src/qa/host_resolve.py` as the other portable tables are.

## 5. Tests

`make check` under WSL (gcc), exit 0, the cases of this work:

- `build/wdmext_test` (new): the table holds exactly the 25 names, once each, each through the table to the routine of its name: the bitmap routines against hand-worked answers on a 70-bit map, the queue routines on a one-lock queue of two packets.
- `build/wdmrtl_test`: the S-list names, `RtlInt64ToUnicodeString` (bases, zero, a short buffer, a bad base) and `RtlHashUnicodeString` (both forms, a bad algorithm, no output).
- `build/wdmsvc_test`: every stub of section 3 through the table with its answer, the pool by type with the paged arena and the non-paged count, a failed allocation.
- `build/vmm_wdm_test`: `KeAreApcsDisabled`; `KeRemoveByKeyDeviceQueueIfBusy` on a queue that is not busy, busy and emptied; the synchronization event and the one name for both kinds; `IoFreeErrorLogEntry` freeing with nothing printed.
- `build/vmm_sync_test`: `ExConvertExclusiveToSharedLite` at recursion 2, then the holds, the exclusive refusal and the releases; a caller that does not own it refused; and with a sharer and an exclusive taker waiting and a second sharer arriving after the conversion, the first sharer coming in at the conversion, the exclusive taker after both holds are released and the late sharer after it. The order in which a late sharer and a waiting one are scheduled is not forced by the test: a conversion that gave its grant to any sharer would be caught only when the late one ran first.
- `build/vmm_hio_test`: `IoForwardIrpSynchronously` to the lower device with the status, the buffer and the trace of the call, and FALSE with nothing sent at DISPATCH_LEVEL and with no next location left.

**Altered copies** (a copy of `src`, one change, the one test run; each must fail): the bitmap `SetBits` entry pointed at the clear routine, `IoCsqRemoveIrp` not exported, `IoCsqInsertIrp` pointed at the remove routine, the hash multiplier changed, the case fold dropped, the buffer-size check of `RtlInt64ToUnicodeString` dropped, the S-list pop not counting the depth, the paged and non-paged pool swapped, `IoWMIOpenBlock` opening, `MmIsVerifierEnabled` leaving the flags, `KeRemoveByKeyDeviceQueueIfBusy` ignoring a queue that is not busy, the synchronization event made a notification event, `IoFreeErrorLogEntry` leaking, the conversion keeping one hold, the conversion leaving the exclusive owner, the forward not copying the stack location, the forward answering TRUE where nothing was sent, the conversion without its grant to the waiting sharers, the forward without its guard on the last stack location. Every one was caught (the conversion that keeps one hold makes the sync test hang, which the run's 40-second limit counts as caught). One further copy, the conversion not resetting its recursion count, was not caught and is equivalent: the owner is cleared, and the count is set again at the next exclusive acquire.

**Not read:** the host-side code (`hwdm.c`'s `IoReuseIrp` entry) is compiled only by MSVC on the Windows build host and has no host test here; the driver host's `WhWdmSelfTest` now resolves the new names, and runs on a guest. No guest reading, no import check of the built images, no MSVC build.
