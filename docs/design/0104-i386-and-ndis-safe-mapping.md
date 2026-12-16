# 0104 - Intel386 interlocked operations and safe NDIS buffer mapping

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed after independent design review under the maintainers' blanket decision. Record 0172 replaces the safe NDIS buffer-mapping path.

## Interlocked operations

XP SP3 x86 ntoskrnl.exe (5.1.2600.5512, SHA-256 6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf) returns the full new value from InterlockedIncrement and InterlockedDecrement (RVAs 0xbea8 and 0xbeb4) and the old value from InterlockedCompareExchange and InterlockedExchangeAdd (RVAs 0xbec0 and 0xbf04). XP SP3 NDIS.SYS (5.1.2600.5512, SHA-256 fe0dcb728471465b39a42a7511f4133021fba5df88f88bcb5fe2ff34cfd713f9) increments its cancel counter with LOCK XADD and returns its low byte (RVA 0x15b9). WINWDM keeps the nonzero cancel-id sequence of record 0043.

Share the writable EFLAGS.AC probe already used by the NT page-cache code. Sample once at initialization in WDMHOST and WKNDIS. Keep the lock-prefixed instructions on 486 and later. On a single 386, save flags, mask interrupts, perform the update and restore the saved flags. WKNDIS refuses initialization on a 386 with any count other than one because it exports interlocked updates to caller-owned variables. InterlockedExchange uses the 386-compatible XCHG. A private lock could serialize the private cancel counter but could not synchronize caller-owned variables with legacy kernel interlocked operations.

The five fast-mutex fallbacks were already reachable on NT 3.1 through
their own import names at every WDM level. Acquire and release, including
the unsafe pair, used LOCK XADD, and try-acquire used LOCK CMPXCHG. Both
instructions fault on a 386. The fallbacks now use the same CPU selection
and count operations as the four interlocked imports.

## WDMHOST instruction audit

NT 3.1, 3.50 and 3.51 can run on a 386 and take the same CPU-selected
path (see record 0101). NT 4.0 requires a 486 or later and takes the
native 32-bit path.

The host probes once and rejects a 386 with a processor count other than
one, including an unavailable count, with STATUS_NOT_SUPPORTED before
starting workers, loading clients or publishing services. The refusal is
recorded as a host failure event. This startup check covers internal reference
counts and other operations with no error return. For a multiprocessor 386
or an unavailable processor count on a 386, startup refusal supersedes the
per-name import gates and the internal work-item admission and WKNDIS binding
checks, which remain as defence in depth. The work-item check returns FALSE
before changing the queued flag or taking references. The void IoQueueWorkItem
wrapper returns without scheduling a callback. The plain XCHG that clears
the flag on dispatch or rollback is implicitly locked on a 386.
A 486 or later keeps interlocked arithmetic, compare/exchange and the
existing work-item admission policy.

WKNDIS shares the CPU selection header and compiler primitives. WINWDM.386 shares compiler primitives, the
security-descriptor cache, runtime, queued spin lock algorithm and AVStream
processing code with the host. The changes to those shared algorithms
select the host path only for WDMHOST. This audit covers the WDMHOST link,
including its optional trace paths.

The table lists original sites and the instructions that remain in native
helpers. A repeated row is a separate use in the same function. LOCK
BTS, BTR, ADD, INC and DEC are valid on a 386. Their conversions use the
same host primitives as the other interlocked operations and preserve
the callers' lock bits, carry and returned flag encoding where relevant.
XADD and CMPXCHG require a 486 or later. CMPXCHG8B has a separate feature
check, and the S-list helpers keep their existing non-CX8 UP path.
The WDMHOST build uses the MSVC x86 macros of wkcc.h. The GCC macros
are listed for the source audit. BSWAP requires a 486 or later and is
absent from the linked host sources.

| File under src | Function or macro | Instruction, macro or helper | Would it fault on a 386? | Action |
|---|---|---|---|---|
| `host/hbus.c` | `beginDetach` | `WK_XCHG_PTR (&detaching)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hbus.c` | `WhNodeStart` | `WK_XCHG (&bootStorageArrived)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hbus.c` | `inventoryRequestRelease` | `WK_ADD_FETCH (&request->References)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hbus.c` | `inventoryRequestRelease` | `WK_XCHG (&diskRequestBusy[request->Disk])` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hbus.c` | `inventoryQueryAddress` | `WK_XCHG (&diskRequestBusy[disk])` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hbus.c` | `inventoryDiskRelease` | `WK_ADD_FETCH (&scan->References)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hbus.c` | `inventoryDiskWorker` | `WK_XCHG (&diskScanBusy)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hbus.c` | `WhControllerInventory` | `WK_XCHG (&diskScanBusy)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hbus.c` | `WhControllerInventory` | `WK_XCHG (&scan->Abandoned)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hcov2a.c` | `WhCov2PoSetDeviceBusyEx` | `WK_XCHG ((volatile LONG *)idle)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hdriver.c` | `WhIoCreateDevice` | `WK_XCHG (&driver->ShutdownStorageRole)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hdriver.c` | `WhIoCreateDevice` | `WK_XCHG (&driver->BootScsiPort)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqPublish` | `WK_XCHG_PTR (e->Slot)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqClose` | `WK_XCHG (&e->State)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqReclaim` | `WK_XCHG_PTR (e->Slot)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqReclaim` | `WK_XCHG_PTR (link)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqReclaim` | `WK_XCHG (&table->Epoch)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqConnect` | `WK_XCHG_PTR (&last->Next)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqConnect` | `WK_XCHG_PTR (&table->First)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqConnect` | `WK_XCHG_PTR (&e->Object)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqConnect` | `WK_XCHG (&e->State)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hiopure.h` | `WhIrqDisconnect` | `WK_XCHG (&e->State)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel.c` | `WhInterlockedAdd` | `LOCK XADD` via `WkX86Add` | Yes | Keep guarded: native branch on 486 or later. |
| `host/hkernel.c` | `WhInterlockedFetchAdd` | `LOCK XADD` via `WkX86FetchAdd` | Yes | Keep guarded: native branch on 486 or later. |
| `host/hkernel.c` | `WhInterlockedCompareExchange` | `LOCK CMPXCHG` via `WkX86CompareExchange` | Yes | Keep guarded: native branch on 486 or later. |
| `host/hkernel.c` | `interlockedIncrement` | `LOCK XADD` via `WkX86Add` | Yes | Keep guarded: native branch on 486 or later. |
| `host/hkernel.c` | `interlockedDecrement` | `LOCK XADD` via `WkX86Add` | Yes | Keep guarded: native branch on 486 or later. |
| `host/hkernel.c` | `interlockedExchangeAdd` | `LOCK XADD` via `WkX86FetchAdd` | Yes | Keep guarded: native branch on 486 or later. |
| `host/hkernel.c` | `interlockedCompareExchange` | `LOCK CMPXCHG` via `WkX86CompareExchange` | Yes | Keep guarded: native branch on 486 or later. |
| `host/hkernel.c` | `exAcquireFastMutex` | `WK_ADD_FETCH (&mutex->Count)` | Yes | Convert: use CPU-selected fetch-add and test the old count. |
| `host/hkernel.c` | `exReleaseFastMutex` | `WK_ADD_FETCH (&mutex->Count)` | Yes | Convert: use CPU-selected fetch-add and test the old count. |
| `host/hkernel.c` | `exAcquireFastMutexUnsafe` | `WK_ADD_FETCH (&mutex->Count)` | Yes | Convert: use CPU-selected fetch-add and test the old count. |
| `host/hkernel.c` | `exReleaseFastMutexUnsafe` | `WK_ADD_FETCH (&mutex->Count)` | Yes | Convert: use CPU-selected fetch-add and test the old count. |
| `host/hkernel.c` | `WhInterlockedSupported` | `WK_XCHG (&logged)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel.c` | `interlockedExchange` | `WK_XCHG (v)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel.c` | `workItemThunk` | `WK_XCHG (&w->Queued)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel.c` | `queueWorkItem` | `WK_CMPXCHG (&w->Queued)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hkernel.c` | `queueWorkItem` | `WK_XCHG (&w->Queued)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel.c` | `queueWorkItem` | `WK_XCHG (&w->Queued)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkelegacy.h` | `exTryToAcquireFastMutex` | `WK_CMPXCHG (&mutex->Count)` | Yes | Convert: use CPU-selected compare/exchange. |
| `host/hkernel2.c` | `lockSList` | `WK_XCHG (&slistLock)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel2.c` | `pushAtomic` | `CMPXCHG8B (read)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `pushAtomic` | `CMPXCHG8B (exchange)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `popAtomic` | `CMPXCHG8B (read)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `popAtomic` | `CMPXCHG8B (read)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `popAtomic` | `CMPXCHG8B (read)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `popAtomic` | `CMPXCHG8B (exchange)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `flushSListAtomic` | `CMPXCHG8B (read)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `flushSListAtomic` | `CMPXCHG8B (exchange)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `spinExclusive` | `WK_CMPXCHG (lock)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hkernel2.c` | `spinShared` | `WK_CMPXCHG (lock)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hkernel2.c` | `exReleaseSpinLockSharedFromDpcLevel` | `WK_FETCH_ADD (lock)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hkernel2.c` | `exTryConvertSharedSpinLockExclusive` | `WK_CMPXCHG (lock)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hkernel2.c` | `keTryToAcquireSpinLockAtDpcLevel` | `WK_XCHG ((volatile LONG *)lock)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel2.c` | `whRtlGetVersion` | `WK_XCHG (&versionMissingLogged)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hkernel2.c` | `compareExchange64` | `CMPXCHG8B (exchange)` | Yes | Keep guarded: requires the CPU feature before execution. |
| `host/hkernel2.c` | `exfi386InterlockedDecrementLong` | `LOCK DEC` | No | Convert for uniformity: use CPU-selected add of -1 and encode SF/ZF. |
| `host/hlog.c` | `WhDbgSetDebugFilterState` | `WK_CMPXCHG (target)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hmain.c` | `hostEventLock` | `WK_XCHG (&eventLock)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hmain.c` | `hostEventUnlock` | `WK_XCHG (&eventLock)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hmain.c` | `hostEventLost` | `LOCK INC` | No | Convert for uniformity: use CPU-selected fetch-add. |
| `host/hmain.c` | `systemRelease` | `WK_ADD_FETCH (&request->Parties)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hmain.c` | `systemPost` | `WK_XCHG (&logged)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hmain.c` | `systemPost` | `WK_ADD_FETCH (&request->Parties)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hmain.c` | `systemCheckIrql` | `WK_XCHG (&logged)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hmath.S` | `Whole file` | `None` | N/A | No hit: hmath.S is the older assembler form. The MSVC link uses hmath.asm. |
| `host/hmath.asm` | `_whChkstk` | `XCHG (ECX, stack)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hpnp.c` | `syncRelease` | `WK_ADD_FETCH (&sync->Refs)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hpnp.c` | `timedRelease` | `WK_ADD_FETCH (&t->Parties)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hpnp.c` | `winUsbProbeRelease` | `WK_ADD_FETCH (&probe->Parties)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hqlock.h` | `compareTailHost` | `WhInterlockedCompareExchange` | No | Use the CPU-selected operation for the queued-lock tail. |
| `host/hreg.c` | `WhConvertedKeysClose` | `WK_XCHG (&convertedClosed)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hreg.c` | `ntRegLogIdentityMismatch` | `WK_XCHG (&logged)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hshutdown.h` | `WhClaimShutdownNotice` | `WK_XCHG (claimed)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hstrlock.asm` | `Whole file` | `None` | N/A | No hit. |
| `host/hstrtrace.h` | `WhStreamLockOverlap` | `WK_ADD_FETCH (&trace->Active)` | Yes | Convert in the optional trace: use the CPU-selected host operation. |
| `host/hstrtrace.h` | `WhStreamLockOverlap` | `WK_CMPXCHG (&trace->Thread)` | Yes | Convert in the optional trace: use the CPU-selected host operation. |
| `host/hstrtrace.h` | `WhStreamLockOverlap` | `WK_CMPXCHG (&trace->Thread)` | Yes | Convert in the optional trace: use the CPU-selected host operation. |
| `host/hstrtrace.h` | `WhStreamLockOverlap` | `WK_CMPXCHG (&trace->Thread)` | Yes | Convert in the optional trace: use the CPU-selected host operation. |
| `host/hstrtrace.h` | `WhStreamLockOverlap` | `WK_FETCH_ADD (&trace->Active)` | Yes | Convert in the optional trace: use the CPU-selected host operation. |
| `host/husb_comp.c` | `WhUsbCompositeRetire` | `WK_XCHG (&f->Online)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/husb_comp.c` | `WhUsbCompositeOnline` | `WK_XCHG (&f->Online)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/husb_comp.c` | `traceForward` | `WK_FETCH_ADD (&f->IsoRequests)` | Yes | Convert in the optional trace: use the CPU-selected host operation. |
| `host/husb_urb.c` | `publishPipes` | `WK_ADD_FETCH (&pipeSequence)` | Yes | Convert: use the CPU-selected host operation. |
| `host/husb_urb.c` | `xferDone` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/husb_urb.c` | `bulkTransfer` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/husb_urb.c` | `bulkTransfer` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/husb_urb.c` | `hcIrpDone` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/husb_urb.c` | `WhUsbInternalControl` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/hwdm600.c` | `createActivity` | `WK_ADD_FETCH (&activitySequence)` | Yes | Convert: use the CPU-selected host operation. |
| `host/hwdm600.c` | `testWork` | `WK_ADD_FETCH (&test->References)` | Yes | Convert in the selftest IOCTL: use the CPU-selected host operation. |
| `host/hwdm600.c` | `WhWdm600SelfTest` | `WK_ADD_FETCH (&test->References)` | Yes | Convert in the selftest IOCTL: use the CPU-selected host operation. |
| `host/hx86stat.h` | `WhAddLargeStatistic` | `LOCK ADD` | No | Convert for uniformity: use CPU-selected fetch-add, including carry into the high half. |
| `host/hx86stat.h` | `WhAddLargeStatistic` | `LOCK INC` | No | Convert for uniformity: use CPU-selected fetch-add, including carry into the high half. |
| `host/hx86stat.h` | `WhAddLargeStatistic` | `LOCK ADD (GCC)` | No | Outside WDMHOST: this was the host-test branch. |
| `host/hx86stat.h` | `WhAddLargeStatistic` | `LOCK INC (GCC)` | No | Outside WDMHOST: this was the host-test branch. |
| `host/pcmisc.c` | `dmaStart` | `WK_CMPXCHG (&d->Started)` | Yes | Convert: use the CPU-selected host operation. |
| `host/pcmisc.c` | `dmaStart` | `WK_XCHG (&d->Started)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcmisc.c` | `dmaStart` | `WK_XCHG (&d->Started)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcmisc.c` | `dmaStop` | `WK_CMPXCHG (&d->Started)` | Yes | Convert: use the CPU-selected host operation. |
| `host/pcmisc.c` | `dmaStop` | `WK_XCHG (&d->Started)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcmisc.c` | `PcPortEventDpc` | `WK_XCHG (&p->EventPending)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcmisc.c` | `eventsGenerate` | `WK_CMPXCHG (&p->EventPending)` | Yes | Convert: use the CPU-selected host operation. |
| `host/pcport.c` | `PcFinishStreamIrps` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcport.c` | `streamIo` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcport.c` | `streamIo` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcservice.h` | `groupRequestService` | `WK_CMPXCHG (&g->ServiceState)` | Yes | Convert: use the CPU-selected host operation. |
| `host/pcservice.h` | `groupDpc` | `WK_XCHG (&g->ServiceState)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `host/pcservice.h` | `groupDpc` | `WK_CMPXCHG (&g->ServiceState)` | Yes | Convert: use the CPU-selected host operation. |
| `host/pcservice.h` | `groupDpc` | `WK_XCHG (&g->ServiceState)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/bitmap.c` | `Whole file` | `None` | N/A | No hit. |
| `kernel/csq.c` | `IoCsqInsertIrpEx` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/csq.c` | `IoCsqInsertIrpEx` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/csq.c` | `IoCsqRemoveIrp` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/csq.c` | `IoCsqRemoveNextIrp` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/ks_avstream_process.c` | `gateInput` | `WK_ADD_FETCH` | Yes | Convert: use the CPU-selected host operation. |
| `kernel/ks_avstream_process.c` | `captureGate` | `WK_CMPXCHG` | Yes | Convert: use the CPU-selected host operation. |
| `kernel/ks_avstream_process.c` | `runPin` | `WK_ADD_FETCH` | Yes | Convert in the optional trace: use the CPU-selected host operation. |
| `kernel/ks_avstream_request.c` | `disarmCancel` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/ks_avstream_request.c` | `WkAvsArmCancel` | `IoSetCancelRoutine` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/nt_legacy.h` | `IoSetCancelRoutine` | `WK_XCHG_PTR` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/portcls.c` | `disconnect` | `WK_XCHG_PTR` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/portcls.c` | `addReference` | `ExInterlockedAddUlong` | No | Keep native call: the kernel interlocks the operation with the supplied spin lock. |
| `kernel/portcls.c` | `release` | `ExInterlockedAddUlong` | No | Keep native call: the kernel interlocks the operation with the supplied spin lock. |
| `kernel/portcls_resources.c` | `addRef` | `ExInterlockedAddUlong` | No | Keep native call: the kernel interlocks the operation with the supplied spin lock. |
| `kernel/portcls_resources.c` | `release` | `ExInterlockedAddUlong` | No | Keep native call: the kernel interlocks the operation with the supplied spin lock. |
| `kernel/portcls_wdm.h` | `IoSetCancelRoutine` | `WK_XCHG_PTR` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/wdmext.c` | `Whole file` | `None` | N/A | No hit. |
| `kernel/wdmrtl.c` | `lockEnter` | `LOCK BTSL (GCC)` | No | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wdmrtl.c` | `lockEnter` | `LOCK BTS` | No | Convert for uniformity: use CPU-selected compare/exchange of bit 0, preserving the other bits. |
| `kernel/wdmrtl.c` | `lockLeave` | `LOCK BTRL (GCC)` | No | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wdmrtl.c` | `lockLeave` | `LOCK BTR` | No | Convert for uniformity: use CPU-selected compare/exchange of bit 0, preserving the other bits. |
| `kernel/wdmrtl.c` | `WkUuidCreate` | `WK_XCHG (set Busy)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/wdmrtl.c` | `WkUuidCreate` | `WK_XCHG (clear Busy)` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/wdmsd.c` | `addFetch` | `WK_ADD_FETCH` | Yes | Convert: use the CPU-selected host operation. |
| `kernel/wdmsd.c` | `compareExchange` | `WK_CMPXCHG` | Yes | Convert: use the CPU-selected host operation. |
| `kernel/wdxpqlock.c` | `WkXpAcquireQueuedLock` | `WK_XCHG` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/wdxpqlock.c` | `WkXpReleaseQueuedLock` | `WK_CMPXCHG` | Yes | Convert: host passes compareTailHost. The raw fallback is compiled only for other links. |
| `kernel/wkcc.h` | `WK_CMPXCHG` | `_InterlockedCompareExchange` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WkCcExchange` | `XCHG` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/wkcc.h` | `WkCcFetchAdd` | `LOCK XADD` | Yes | Keep guarded: 486+ only. |
| `kernel/wkcc.h` | `WkCcCompareExchange` | `LOCK CMPXCHG` | Yes | Keep guarded: 486+ only. |
| `kernel/wkcc.h` | `WkCcCompareExchange64` | `LOCK CMPXCHG8B` | Yes | Keep guarded: requires the CPU feature before execution. |
| `kernel/wkcc.h` | `WkCcDecrementResult` | `LOCK DEC` | No | Outside WDMHOST: the NT 3.1 shim now uses the CPU-selected add. |
| `kernel/wkcc.h` | `WK_XCHG` | `MSVC x86 macro` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/wkcc.h` | `WK_XCHG_PTR` | `MSVC x86 macro` | No | Keep: memory XCHG is implicitly locked on a 386. |
| `kernel/wkcc.h` | `WK_FETCH_ADD` | `MSVC x86 macro` | Yes | Keep guarded: uses the corresponding primitive above. |
| `kernel/wkcc.h` | `WK_ADD_FETCH` | `MSVC x86 macro` | Yes | Keep guarded: uses the corresponding primitive above. |
| `kernel/wkcc.h` | `WK_CMPXCHG` | `MSVC x86 macro` | Yes | Keep guarded: uses the corresponding primitive above. |
| `kernel/wkcc.h` | `WkCcCompareExchange64` | `__sync_val_compare_and_swap` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WkCcDecrementResult` | `__atomic_sub_fetch` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_XCHG` | `__atomic_exchange_n` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_XCHG_PTR` | `__atomic_exchange_n` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_LOAD` | `__atomic_load_n` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_LOAD_PTR` | `__atomic_load_n` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_STORE` | `__atomic_store_n` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_FETCH_ADD` | `__atomic_fetch_add` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_ADD_FETCH` | `__atomic_add_fetch` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkcc.h` | `WK_CMPXCHG` | `__sync_val_compare_and_swap` | N/A | Outside WDMHOST: this form is not compiled into its image. |
| `kernel/wkseh.asm` | `Whole file` | `None` | N/A | No hit. |
| `kernel/wkx86interlock.h` | `WkX86FetchAdd` | `WK_FETCH_ADD` | Yes | Keep guarded: 486+ only. |
| `kernel/wkx86interlock.h` | `WkX86CompareExchange` | `WK_CMPXCHG` | Yes | Keep guarded: 486+ only. |
| `qa/usb_bridge_host/bridge.h` | `WK_ADD_FETCH` | `__atomic_add_fetch` | N/A | Outside WDMHOST: USB and AVStream host-test adapter. |
| `qa/usb_bridge_host/bridge.h` | `WK_XCHG` | `__atomic_exchange_n` | N/A | Outside WDMHOST: USB and AVStream host-test adapter. |

The cancel-safe queue uses the Windows 2000 DDK's IoSetCancelRoutine
(wdm.h), which expands to an interlocked pointer exchange. The host's
legacy headers spell this same exchange out. The PortCls helper's
ExInterlockedAddUlong is a native import present on all four NT systems.

The h600gmutex_test model exercises the 386 UP and native instruction
paths and the startup and queue refusals, including an unknown processor
count. Altered copies cover the CPU decision, flag restoration, returned
add and decrement values, queue admission and rollback, statistic carry,
executive and queued spin lock operations, runtime lock bits, and the
event-loss counter. The USB, PortCls, AVStream, security and PnP fixtures
exercise their callers with the native atomic semantics.


## Safe NDIS mapping

The XP DDK ndis.h query and first-buffer macros (lines 7871 and 7917) read byte counts independently of mapping. The first-buffer macro maps only the head. XP SP3 NDIS.SYS query at RVA 0x3f40 agrees, including a NULL address-output pointer. Its copy at RVA 0x3bca maps the destination and source with the supplied priority and reports its running byte count at RVA 0x3d78 after a later mapping fails. Failure before copying gives zero. The XP DDK network.chm topic NdisCopyFromPacketToPacketSafe (103ndisx_2ulu.htm) specifies the actual byte count under low resources. Both routines use MmMapLockedPagesSpecifyCache with KernelMode, MmCached, NULL base and BugCheckOnFailure clear for a buffer that needs a mapping.

WKNDIS uses that mapper through either WDMHOST or WINWDM.386. The legacy mappers on both hosted paths have no priority-aware reservation policy. WKN51's Windows 2000 stubs and the native Me library use the system's NdisQueryBufferSafe. The routed Me stub takes that same function from the selected Me library through its existing native probe interface. Native 98 FE and SE do not export either safe mapping routine. Their NdisQueryBuffer maps nothing: it returns the buffer's existing virtual address and length and cannot fail, so the shared library and the SE routed stub use it and give the address XP's safe query gives for a buffer that maps. Lengths of the other buffers come from NdisQueryBufferOffset, which does not assume the NT MDL layout.

Non-Safe NDIS entry points keep their mapping behavior. Host tests cover the CPU decision, interrupt-state restoration and exact arithmetic, plus mapping calls, returned lengths, priority, first failure and partial copies on a later failure. Build and import-check all affected images, including the native NDIS supplements.
