# 0218 - The small WDM 6.00 names, exact on NT 3.1 to 4.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** decided (maintainers): the 71 names ship in 1.10. An independent review does not agree (section 7); its four open points are accepted as limits. The scope is the maintainers' (maintainers: "All 74 small ones").

Roadmap task 1.18. Does the names that record [0192](0192-wdm-600-names-in-use-nt.md), section 6, marks "next". Amends record [0086](0086-nt-wdm600-and-kmdf.md), section 3.5, for them.

## 1. The scope

Record 0192, section 6, lists 87 names; 13 are done in it and in record [0194](0194-last-four-wdm-names-in-use-nt.md). The other 74 are these. In version 1.9 the host had a form of 34 of them, each approximate or not classified, and no form of 40. None was finished.

No driver image or framework read for record 0192 uses one of the 74, so no name comes before another for that reason. The batches follow the code they share.

The names are bound only where WDM 6.00 is selected, as before (`HOSTCTL wdm120 600`). The level reported by default stays 1.10. The 20 names of record 0192, section 7, are not in the scope.

A name that turns out not to be small, or that cannot be exact, is left as it is, and section 5 says why.

## 2. Sources

The contracts are those of Microsoft's reference page for each routine, and the declarations of `wdm.h` and `ntddk.h` of the WDK 7.1. Nothing here comes from reading a Windows image.

## 3. The names

### 3.1 Rundown protection (19 names)

`ExInitializeRundownProtection`, `ExReInitializeRundownProtection`, `ExAcquireRundownProtection`, `ExAcquireRundownProtectionEx`, `ExReleaseRundownProtection`, `ExReleaseRundownProtectionEx`, `ExRundownCompleted`, `ExWaitForRundownProtectionRelease`, the seven cache-aware names that were missing, and the four cache-aware names there were.

The driver owns the structure, `EX_RUNDOWN_REF`, one pointer-sized cell. `wdm.h` gives its bits: bit 0 says that the run-down has begun, and the holds are counted above it.

- An acquire adds to the count with a compare-exchange, and fails once bit 0 is set. A release takes from it. Neither takes a lock or waits, so both work at `DISPATCH_LEVEL` where the cell is nonpaged, as the pages allow.
- A wait with no holder sets bit 0 and returns. With holders it moves the count into a block on its own stack, puts the block's address and bit 0 into the cell and waits for the block's event. Each release then takes from the block, and the last one sets the event. The holder that is still counted keeps the block in place.
- After the wait the cell holds bit 0 alone. A second wait returns at once, as the page asks, whether or not the driver called `ExRundownCompleted` between the two.

A cache-aware structure is opaque, and the driver takes its size from `ExSizeOfRundownProtectionCacheAware` or its memory from `ExAllocateCacheAwareRundownProtection`. The host's is one such cell for all processors. It differs from a cell for each processor in speed. A second wait on a structure that is run down returns at once, as its page says; Windows 7 hung in it.

`ExAllocateCacheAwareRundownProtection` took two pool types. It now takes each type these kernels have, and the flag that asks for an exception when there is no memory. The other flags beside the type have no meaning on these systems and are not passed on. The two session pools are the ordinary pools: these systems have one session.

The pages describe one owner who waits. A second thread that calls the wait while the first is still in it joins a list in the first thread's block and waits too. The first tells each of them after its own last use of the cell, so a thread that has joined does not need the cell any more. As for every call on the cell, the driver must not free it while a thread may still be about to call. Joining and ending are kept apart by an event of the host's, taken at `APC_LEVEL`: the cell can be pageable, so a spin lock would not do.

The cell has 31 bits for the count, as `wdm.h` lays it out. An acquire that would go past them fails, as it does once the run-down has begun, since a count that went round would let the owner free what is in use. The pages do not speak of it.

### 3.2 References with a tag (5 names)

`ObReferenceObjectByHandleWithTag`, `ObReferenceObjectByPointerWithTag`, `ObfReferenceObjectWithTag`, `ObfDereferenceObjectWithTag`, `ObDereferenceObjectDeferDeleteWithTag`.

The pages say that a routine without a tag does the same as its partner with the tag `Dflt`, and that the tag is shown by the debugger's reference trace. These systems have no such trace. Each name calls its partner, the one the host gives hosted drivers, so an object of the host's own, a timer, works too. The host looks the partner up when a driver is bound to the name; without a partner the name is not supplied. A timer the host itself made for a driver is freed at once by the deferred name, as record 0192, section 3.1, says: it has no delete routine to put off.

### 3.3 `KeAreAllApcsDisabled`

TRUE in a guarded region or from `APC_LEVEL` on, says the page. No driver can enter a guarded region on these systems, and the host does not enter one for it: `KeEnterGuardedRegion` stays missing. The IRQL is the whole answer. A guarded mutex of the host's holds its owner at `APC_LEVEL`, so the answer there is TRUE as on Windows.

### 3.4 `KeAcquireGuardedMutexUnsafe`, `KeReleaseGuardedMutexUnsafe`

The page allows them at `APC_LEVEL` or in a guarded region. Here only the first can occur. The host's guarded mutex is a fast mutex, so the pair is the fast mutex's own unsafe pair, which leaves the IRQL alone, as the page says of these. The record of the plain pair stands: its holder runs at `APC_LEVEL`. Of a driver that imports `KeEnterGuardedRegion` too, nothing changes: it is not loaded.

### 3.5 Spin locks for a threaded DPC (4 names)

`KeAcquireSpinLockForDpc`, `KeReleaseSpinLockForDpc`, `KeAcquireInStackQueuedSpinLockForDpc`, `KeReleaseInStackQueuedSpinLockForDpc`.

They raise to `DISPATCH_LEVEL` where the caller is below it and leave the IRQL alone where it is there. That is what the plain spin lock routines and the plain in-stack queued ones do, so these call them. A threaded DPC runs at `DISPATCH_LEVEL` here (record 0192, section 3.2).

### 3.6 Event tracing (3 names)

`EtwWriteTransfer`, `EtwWriteEx`, `EtwWriteString`.

No trace session exists on these systems, so a write through a live registration succeeds and records nothing, and a handle no registration gave is invalid, as for `EtwWrite` (record 0192, section 3.3). `EtwWriteEx` adds sessions to leave out and a flag about faults on the data; both are for a session. `EtwWriteString` writes an event of its level and keyword with the text as its data. The host's own log notes the size, as it does for `EtwWrite`.

### 3.7 Performance counters (5 names)

`PcwRegister`, `PcwUnregister`, `PcwCreateInstance`, `PcwCloseInstance`, `PcwAddInstance`.

Nothing on these systems reads a counter set, so no callback is made and no data is read. What a driver sees are the statuses. New here is `STATUS_INTEGER_OVERFLOW` for a number of counters, or of data blocks, whose array could not be in memory; the page gives no smaller limit. `PcwAddInstance` takes a buffer that only the callback is given. No call can have one, so the host's form, there for the import, refuses every buffer.

The page says that a `Count` "not valid for the registered provider" is refused, and not whether more blocks than the counters use is such a count. Windows 7 refuses them with `STATUS_INVALID_PARAMETER_4`, as WK6MORE.SYS read there, and the host does so too. The forms of the other systems still accept them. A set with an empty name is refused, as the page says; Windows 7 took one.

### 3.8 Power requests (3 names)

`PoCreatePowerRequest`, `PoSetPowerRequest`, `PoClearPowerRequest`, with `PoDeletePowerRequest`, which was exact.

A request keeps the system from going to sleep by itself, blanking the display or using away mode. These systems do none of these. The results differed from the page in two places: a request without a reason was refused, and an unknown type gave `STATUS_INVALID_PARAMETER` in place of `STATUS_NOT_SUPPORTED`. They differed from Windows 7, as WK6MORE.SYS read it, in two more: it lets a driver use the type for the system alone, as the page has it, and gives `STATUS_NOT_SUPPORTED` for the other two and for a clear with no set before it. The host does the same now. The forms of Windows 95 and the 98 family keep their code.

### 3.9 Busy periods of a device (3 names)

`PoStartDeviceBusy`, `PoEndDeviceBusy`, `PoSetDeviceBusyEx`.

Idle detection is the host's own (record [0185](0185-wdm-robustness-gaps.md)): `PoRegisterDeviceForIdleDetection` gives a driver the address of a counter. The number of busy periods under way now stands in the dword after it. While that is not 0, the second's tick leaves the counter alone. The end of a period sets the counter to 0 first and takes the period away after that, so the whole time-out runs again. The number is kept when the driver registers anew. All of it is done by interlocked steps, since the pages allow any IRQL. The tick looks at the number again just before it asks for the lower state, so a period that has begun by then prevents the request. One that begins after this look comes after the request, as it would a moment later. The time is counted in whole ticks of a second, as in record 0185, so a time-out can run up to one second short, after a busy period as after a plain reset of the counter.

The counter is shared with `WINWDM.386`, whose tick has the same test now. Nothing there sets the number, so nothing changes on Windows 95.

### 3.10 `KeSetCoalescableTimer`

The page calls it `KeSetTimerEx` with a delay that the caller can bear. Being on time is within any delay, so it is `KeSetTimerEx`. On NT 4.0 that is the kernel's, and the name is exact. On NT 3.1 to 3.51 a timer that expires once is exact, and a periodic one keeps the limit of the host's `KeSetTimerEx`: a late DPC can lose a tick. Those three cells stay approximate.

### 3.11 Processors (3 names)

- `KeSetTargetProcessorDpcEx`: with one processor every DPC has that target, and with several the kernels of NT 3.51 and 4.0 have the routine. On NT 3.1 and 3.5 with several it returns `STATUS_NOT_IMPLEMENTED`, as before. New is how the host tells the cases apart: by the number of processors. It took the mask, which reads as one processor where it cannot be found.
- `KeQueryNodeActiveAffinity`: the one node there is has every active processor. The host supplies the name where it knows them. The code does not change.
- `KeRegisterProcessorChangeCallback`: no processor comes later, so the calls for those there are, are all. Their order, the states and the veto are the page's. The code does not change.

### 3.12 `IoGetAffinityInterrupt`

The host answered every active processor. It now keeps the mask each interrupt is connected with, beside its other record of the interrupt, and answers the processors of it that run. The lookup is the one of `KeAcquireInterruptSpinLock`, which works at any IRQL. An object the host did not connect gives `STATUS_INVALID_PARAMETER`.

### 3.13 `IoCheckShareAccessEx`, `IoSetShareAccessEx`

The code does not change. It was called approximate because Windows leaves out files opened to ignore sharing. No open on these systems can ask for that, so there is no such file.

### 3.14 Resources in a critical region (3 names)

`ExEnterCriticalRegionAndAcquireResourceExclusive` and `ExEnterCriticalRegionAndAcquireResourceShared` were called approximate for returning NULL where the kernel has no routine for the graphical part's thread data. The page says that drivers should ignore the value, so there is no difference for a driver. For the same reason the routine may never come back without the resource: where NT 3.1's hosted resource finds no memory for another owner, the acquire is made again after 10 ms until it has it. The host's resource on NT 3.1 does not raise the priority of an owner for one that waits, so the three names stay approximate there. `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` is new: the same steps around `ExAcquireSharedWaitForExclusive`, which each of the four systems has or the host supplies. All three need the critical region that record 0097 verifies on NT 3.1.

### 3.15 Extended lookaside lists (3 names)

`ExInitializeLookasideListEx`, `ExDeleteLookasideListEx`, `ExFlushLookasideListEx`.

The page leaves the number of entries a list keeps to the system, so a fixed one is no difference. The flags reach the driver's own routine as the page says, and the default routine raises when asked. The page's third flag case, the default routine with the flag for quotas, is undefined there. The pages allow `DISPATCH_LEVEL`, and the host looked up the routine that empties the list in each call; it now does so when the driver is bound, and does not supply the names without it.

### 3.16 Strings (3 names)

- `RtlDowncaseUnicodeChar`, `RtlCompareUnicodeStrings`: the host's own case tables, `src/kernel/wkw120downcase.h`, which give Windows 7's answer for each of the 65536 characters. The comparison used the host kernel's table, which is older.
- `sprintf_s`: wide text goes through the system's code page now, as the host's other print routines do it. It printed a question mark for each character above 0x7f. The parameter checks and the 64-bit numbers were right. A width or a precision of wide text counts characters, where the run time counts the bytes it writes: with a double-byte code page the two differ, so the name stays approximate.

### 3.17 The debugger and the stack (3 names)

- `KdChangeOption`: with no debugger the answer is `STATUS_DEBUGGER_INACTIVE`, as before. With one, the option is checked, the length of its value and that no output is asked, and the value is kept. It says whether a program may turn the debugger on later. Nothing on these systems can do so, and nothing else reads it.
- `KdRefreshDebuggerNotPresent`: TRUE where the debugger is off, which is exact. Windows asks the debugger anew where it is on. These kernels have no such routine, and the host gives their last word, `KdDebuggerNotPresent`. The name stays approximate for that case.
- `IoWithinStackLimits`: the routine returns a `ULONG`, and the host's returned a `BOOLEAN`, which leaves the upper bytes of the register as they were. A driver could read FALSE as TRUE. The test of the range no longer overflows for a large size.

### 3.18 Containers (3 names)

`IoRegisterContainerNotification`, `IoUnregisterContainerNotification`, `IoGetContainerInformation`. The one kind of container is a user's session, and these systems have none beside the console's. A registration is checked and kept, one for each object, and never called. `IoGetContainerInformation` without a container gives `STATUS_INVALID_PARAMETER_2`, as its page says; Windows 7 gave success. The statuses are those of the Windows 95 form (record [0083](0083-wdm-600-on-windows-9x.md), section 11). Where the length is right and the size inside the structure is not, the page can be read as `STATUS_INVALID_PARAMETER_3`. Record 0083 has `STATUS_INVALID_PARAMETER_4`, and Windows 7 gave that. A notification without an object stops Windows 7; the host refuses it with `STATUS_INVALID_PARAMETER_3`.

### 3.19 `KeSaveExtendedProcessorState`, `KeRestoreExtendedProcessorState`

They call the host's own pair of record [0183](0183-floating-point-and-timer-resolution-nt3.md) on NT 3.1, 3.5 and 3.51, which keeps the whole x87 state. A call that asks for any other feature, SSE among them, gives `STATUS_NOT_SUPPORTED`. The page forbids asking for a feature that is not enabled, and these systems do not enable SSE. Where another maker's driver does, the pair could not keep its registers. A driver has to ask for x87 alone. On a kernel that record 0183 does not know, the two names are not supplied.

NT 4.0 has a pair of its own, which keeps the control words and loses the register stack (record 0183, section 3.1). A thread that was interrupted in a computation would get a wrong result, so the two names are not supplied there.

### 3.20 `CmKeyObjectType`

It is data: the address of a kernel variable that points to the type of registry keys. These kernels do not export it. On the five kernels of record [0185](0185-wdm-robustness-gaps.md)'s table (`src/host/hobjtypepure.h`), where the place of an object's type is known, the host opens a key as it starts and reads the type behind it. It gives the type out only if the kernel takes it for the key and refuses it for an event. The table holds a kernel for one processor of each system: builds 511 and 528 of NT 3.1, 807 of NT 3.5, 1057 of NT 3.51, and of NT 4.0 that of Service Pack 1. On any other kernel, that of NT 4.0 without or with a later service pack among them, and on each kernel for several processors, a driver that imports the name is not loaded. The INF converter says that the name needs the WDM 6.00 level and a system build the host knows.

## 4. The code and the tests

- `src/host/h600more.c` and `.h`: the routines. `src/host/hwdm600.c` binds them, and `src/host/h600pure.h` says where each may be bound.
- `src/qa/h600more_test.c` tests the routines on the host, with another processor's step put between a read and the exchange that follows. `src/qa/h600more_alter.py` alters the code; the test must refuse each altered copy, and the lines of `hwdm600.c` that bind the names must each be there once.
- `src/host/hiopure.h`, `src/host/hio120.c`: the mask of a connected interrupt (`src/qa/hpure_io_tests.h`). `src/host/hcov2c.c`: the third resource form (`src/qa/hcov2c_test.c`).
- `src/kernel/wdmpower.c`: the tick that leaves a busy device alone, tested by `src/qa/wdmidle_test.c` and `src/qa/wdmidle_alter.py`.
- `src/qa/wk6more.c` is the guest probe, WK6MORE.SYS. It calls every name under the host on NT 3.1 to 4.0, and Windows' own on Windows 7.
- `src/qa/infconv/drvnames.h` is generated again: a converted INF no longer refuses a driver for these names.

## 5. Names left as they are

- `SeSetAuditParameter` and `SeComputeAutoInheritByObjectType`: not supplied. `wdm.h` or `ntifs.h` declares them, and Microsoft has no page that says what they do. A form of them would be a guess.
- `sprintf_s`: supplied and approximate, for a width or a precision of wide text on a double-byte code page (3.16).
- `ZwOpenKeyEx`: not supplied. It could be `ZwOpenKey` with two options, but these systems have no kernel handles. The handle would belong to the current process, and a driver that opens a key in one process and uses the handle in another could work on whatever that process has under the same number. `ZwOpenKey` has this limit since the first version, and drivers for these systems know it; a driver that imports `ZwOpenKeyEx` was written for Windows 7.
- `sscanf_s`: supplied and approximate, as before. The host reads whole numbers, characters and text. What Windows 7's kernel does with floating-point fields and wide forms is not in the public pages.

These of the 74 are supplied, and approximate on some system:

- `KdRefreshDebuggerNotPresent`, on all four, with a debugger on (3.17).
- `KeSetCoalescableTimer` on NT 3.1 to 3.51, periodic (3.10).
- `KeSetTargetProcessorDpcEx` on NT 3.1 and 3.5 with several processors (3.11).
- The three names of 3.14 on NT 3.1.

These are exact where they are supplied, and are not supplied everywhere:

- `KeSaveExtendedProcessorState` and `KeRestoreExtendedProcessorState`: not on NT 4.0, nor on an earlier kernel that record 0183 does not know (3.19).
- `CmKeyObjectType`: only on the five kernels of section 3.20.

## 6. Readings

They are in [Readings of the small WDM 6.00 names](../testing/wdm-600-small-names-readings.md). `WK6MORE.SYS` called the names on NT 3.1, 3.5, 3.51 and 4.0 with one processor and on NT 4.0 with two, with no failed check, and ran as a plain driver on Windows 7. That document also lists what was not read. The debugger's two names were read with the debugger off.

Where Windows 7 and Microsoft's page differ, the host follows the page.

## 7. The review of the finished code

An independent review of the whole change does not agree. The maintainers decided that the 71 names ship all the same, and accept these four points as limits: a request for the lower state just after a busy period began on another processor; a counter array of `PcwRegister` that is too long for memory; the width and precision of wide text in `sprintf_s`; a time-out of up to a second early. These are the review's points and what was done or is answered.

| Point | Answer |
| --- | --- |
| A release of no holds followed the cell to a block that need not be there | Changed: such a release does nothing |
| An idle tick can ask for the lower state just after a busy period began on another processor | Stays. The period begins with an interlocked step at any IRQL, so no check can close the gap. The driver gets an ordinary power IRP, which it may get at any time and must hold back until its transfers are done |
| The INF converter called the two names of 3.19 available on every NT 3.x build | Changed: it says that they need WDM 6.00 and a system build the host knows |
| A save with no feature asked for saves the x87 state, and so takes it from the interrupted code until the restore | Changed: such a save and its restore do nothing |
| On a kernel that record 0183 does not know, the two names were supplied by routines that only refuse | Changed: they are not supplied there |
| `PcwRegister` walks a counter array that is too long for memory but shorter than 4 GB | Stays. The page gives no limit, and a count larger than the caller's array is the caller's error |
| `sprintf_s` counts characters for a width or a precision of wide text | Stays, and the name is called approximate (3.16) |

Points of earlier reviews that stay:

| Point | Answer |
| --- | --- |
| A time-out can end up to a second early | Stays: the time is counted in ticks of a second (3.9) |
| The status for a wrong size inside a container's structure | Settled: Windows 7 gives the host's |
| The guest probe passes where one of the three names of 3.19 and 3.20 is missing on a kernel that should have it | The probe says which case it met, and the readings demand the right one for each kernel |
| The count check of `PcwCreateInstance` has no host test of its behaviour | It was read in each guest |
