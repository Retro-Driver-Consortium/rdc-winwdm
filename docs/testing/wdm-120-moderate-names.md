# The moderate WDM 1.20 names, and the easy names the drivers and WDMEX ask for

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The second step of roadmap task 1.5 (WDM 1.20, release 2), after `wdm-120-trivial-names.md`: the names that `wdm-120-ndis51-gap.md` and that record class moderate, taken where the answer is pure logic or a small wrapper over what the backend already has, and a few names outside the 1.20 library that the drivers of the RDC repositories import or that WDMEX supplies (section 2). Names only, host-tested. **No host reports WDM 1.20**: a name supplied is not a level implemented (design record 0005), the VMM backend still answers 1.0 and the driver host 1.10, and nothing here touches the level a host reports. No NDIS name was touched.

Nothing was run in a guest: the tests are the host tests of `make check` (`gcc` under WSL). The MSVC 6.0 build of the `nt`, `host`, `vmm` and `selftest` groups and `check-imports` on their images were run on the tree with dev merged (section 6); the batch's whole build makes the rest.

## 1. The names closed

The lists `docs/testing/wdm-120-surface/wdm120-surface.csv` and `wdm120-new.csv` were updated in place, the backends' columns recomputed from the tables by `src/qa/wdm_level_surface.py`'s readers; a closed name's class is `supplied` and its "Why" ends "closed on wt/w120mod: VMM". `demand.csv` has no row for any of them (no image or list read imports a moderate 1.20 name).

**The VMM backend (`WINWDM.386`), 15 of the 32 moderate names:**

| Name | What it does here |
|---|---|
| `ExAcquireSharedStarveExclusive` | a new shared owner comes in past exclusive waiters whenever no exclusive owner holds the resource (`kernel/vxd_sync.c`) |
| `ExAcquireSharedWaitForExclusive` | while shared owners hold the resource and an exclusive waiter waits, every request waits, an owner's own included (a shared owner that asks again then waits behind the waiter, as on NT); a free resource is granted to a request that has not waited, and one that waited comes in when an exclusive release lets it in (below) or once no exclusive waiter is left, so that it never overtakes the waiter it waited behind (the resource is free for a moment in a pass an exclusive caller outside the threads drives) |
| `ExReleaseResourceForThreadLite` | one hold of the owner named: `ExGetCurrentResourceThread`'s value (the backend's `PsGetCurrentThread`, which the resources now take as the owner, `WkSchedSelf`) or an owner pointer |
| The shared forms at an exclusive release | for all three shared forms, `ExAcquireResourceSharedLite`'s too (a change to design record 0025, section 3.3): the last exclusive release lets in the shared waiters waiting at it, ahead of the exclusive waiters, as NT grants them at that release (ReactOS's `ex/resource.c`, section 3); no exclusive request comes in until each has come in, and they are no longer counted by `ExGetSharedWaiterCount`; a waiter knows itself one of them by the count of such releases it waited at |
| `ExSetResourceOwnerPointer` | the caller's hold, exclusive or shared, passes to the pointer; only the pointer releases it then |
| `IoSetStartIoAttributes` | its two flags kept in the device's extra (`kernel/vxd_wdm.c`): a deferred StartIo, whether `IoStartPacket` or `IoStartNextPacket` entered it, is not entered again by an `IoStartNextPacket` it makes, the start made when it returns (the last asked start's key and kind); a non-cancelable StartIo gets its packet with the cancel routine cleared where the start was made cancelable |
| `IoReportTargetDeviceChangeAsynchronous` | checked at once by `WkNotifyCustomCheck`, as the NT host's form is; the structure copied, the PDO referenced, told from a work item, then the caller's routine called (`kernel/vxd_pnp.c`) |
| `KeRegisterBugCheckCallback`, `KeDeregisterBugCheckCallback` | a list of the drivers' records, walked by `KeBugCheckEx` after its line and before it stops, with interrupts masked; a record whose checksum no longer agrees is passed over, a list whose links are broken is left (`kernel/vxd_obj.c`) |
| `ZwOpenSymbolicLinkObject`, `ZwQuerySymbolicLinkObject` | a link of the flat name space opened by name gives a link object holding the target as it was at the open; the query keeps NT's two length rules (with `ReturnedLength` the terminator is copied too and must fit; it is given whether or not the buffer was big enough) |
| `ObGetObjectSecurity`, `ObReleaseObjectSecurity` | no descriptor and nothing allocated, NT's answer for an object without one: no object of these systems has security |
| `RtlCreateSecurityDescriptor`, `RtlLengthSecurityDescriptor`, `RtlSetDaclSecurityDescriptor` | the three exact routines, in the portable run time (`kernel/wdmrtl.c`); NT 3.1 to 4.0 export them, so the host takes the system's |

**The driver host (`WDMHOST.SYS`): none of its 14 moderate names** (section 4 says why each stays).

## 2. Names outside the 1.20 library

Two sources asked for names that the XP DDK's `wdm.lib` does not have, and so are in none of the lists of `wdm-120-surface/`:

- **The drivers' demand.** A sweep of every x86 image of usb-wdm-free and usb-wdm-nonfree (deduplicated by hash) and the x86 import lists of rdc-usb-class-drivers, 182 in all, against both backends' tables and the four NT releases' exports (`src/qa/host_resolve.py`), a single reading by a reader written for it and not tracked, so that a fresh clone cannot repeat it (the counts are recorded as read, not as a check): `MmAllocateContiguousMemorySpecifyCache` (3 images: missing on NT 3.1 to 4.0, the VMM backend has it) and `MmFreeContiguousMemorySpecifyCache` (3 images: missing on both) are the only names it found that are easy. Now on the host: the system's `MmAllocateContiguousMemory` below the highest address, and a block that misses the lowest address or crosses the boundary given back and refused (NULL), as the VMM backend's form does, the limits kept by `WhContiguousFits` (`src/host/hpure.h`); the free over `MmFreeContiguousMemory`. The system's routine maps the block cached, so the host serves `MmCached` only and refuses any other type with NULL (question 369). On the VMM backend: the free, over the backend's contiguous table. The VMM backend's allocation, a WDM 1.10 name it already had, still gives cached memory whatever type is asked; that is recorded open here (question 369) and not changed by this step. What else the sweep found is in section 5.
- **WDMEX** 0.3 (a static VxD that adds missing names to Windows 98's NTKERN; its files carry a copyright line and no licence grant, so it was read for names and facts only, and nothing of it is tracked). Of the names it supplies that WINWDM lacked, those that are easy and exact, all on the VMM backend (NT 3.1 to 4.0 export each of them but `IoAttachDeviceToDeviceStackSafe`, a Windows XP name that the driver host still lacks): `ExInitializeZone`, `ExExtendZone` and `ExInterlockedExtendZone` over the DDK's zone layout (`kernel/vxd_mem.c`; a segment, its size and the block size 8-byte aligned, the segment holding a block: the size's alignment as ReactOS's `ex/zone.c` checks it, the block size's so that each block is whole and holds the free list's link; a block size of 0 refused, where NT's loop would not end); `IoAttachDeviceToDeviceStackSafe`, the attach and the store of the device below with interrupts masked, so that nothing runs between them on the one processor (`kernel/vxd_hio.c`); `RtlUpcaseUnicodeString`, each character as `RtlUpcaseUnicodeChar` folds it, an allocated target freed by `RtlFreeUnicodeString`, as long as the counted string allows (`kernel/vxd_reg.c`); `KeQueryActiveProcessors`, the one processor's bit; `IoRaiseInformationalHardError`, the status and text to the debug port and the answer FALSE, NT's for a hard error not queued for display, never waiting for a user (question 370). Of WDMEX's other names: `KeRaiseIrql`, `KeLowerIrql`, `KeRaiseIrqlToDpcLevel` and `KeNumberProcessors` are already on both backends, `KeQueryActiveProcessors` already on the host; section 5 gives the rest.

## 3. What was read

The declarations and layouts: the Windows XP DDK (5.1.2600.1106) `ntddk.h` (the zone structures and macros, `IoRaiseInformationalHardError`, `ObGetObjectSecurity`, the symbolic-link calls, `KeQueryActiveProcessors`), the Windows 2000 DDK's `ntddk.h` (`KBUGCHECK_CALLBACK_RECORD`, the security descriptor structures), WDK 7.1 `ntddk.h` (`IoAttachDeviceToDeviceStackSafe`, declared from Windows XP); facts only, nothing copied. ReactOS 0.4.16, commit `822e8647792a2c43f033e3e00ed273d59f163c7b` (`docs/legal-provenance.md`, "ReactOS 0.4.16: files that may be adapted"), was read for the sequence of NT's routines where the kits give only the declaration, as interface documentation: no function body was taken or adapted (most of these files say only "See COPYING" and are reading only; `AGENTS.md`, "Third-party material and provenance"). Each file is cited by its path at that commit and its SHA-256:

| File | SHA-256 | Read for |
|---|---|---|
| `ntoskrnl/ex/resource.c` | `fc6115eac808297c54a5cf1038c8095d1d4350ca751ba576f4804c8c5c076103` | the two shared forms' grants, the release for a thread |
| `ntoskrnl/io/iomgr/device.c` | `8447bba2462f1f85ac8a3c55d3a427a69c006e2888e368582f35766c5a75765d` | the deferred and non-cancelable start |
| `ntoskrnl/ke/bug.c` | `24a3816538e3f6a5fd74d940f0a7d5943026a380867e541625a2065299d2a13d` | the record's states and checksum |
| `ntoskrnl/ob/oblink.c` | `9f6efd8bef380fed5ab5b10ef30ff972e88ff39da4f10474e8a4c8f4ee68f5d0` | the query's length rules |
| `ntoskrnl/ob/obsecure.c` | `86e870bfdfc677216c8ffdf653e1e2d95eac8c6aabdeb1efb63b5afefe0a917b` | the answer for an object without a descriptor |
| `ntoskrnl/ex/zone.c` | `3ba884f4f329914fc251192e69760060ace86d9ec4352abb74da1326f546b3e0` | the zone's carving and its total |
| `sdk/lib/rtl/sd.c`, `acl.c` | `08a6e5f0c55abd51440dde6402d83745addb2a5e12c5de857ab394e570f9f61d`, `812de14e34e1202824649b3287170367e22def2d3faf0ec66eb5f4340068e898` | the length's rounding; the validators (left open, section 4) |
| `ntoskrnl/mm/ARM3/mdlsup.c`, `ntoskrnl/po/poshtdwn.c` | `230c50da82bc06a1e9d28ef3d09534ea90dae073cd70473251118bc1580eea34`, `9cf19b877dcadd7a208c4c7c41c71a118330336eb67421417744b8f6d2a46a45` | `MmAdvanceMdl` (not implemented there) and `PoRequestShutdownEvent` (left open) |

## 4. Left open, and why

The VMM backend's 17 moderate names that stay:

- `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime`: NT subtracts and adds the time zone's bias. The backend's system time is the CMOS clock, which these systems keep in local time, and it reads no bias, so a system time given from elsewhere (a UTC time stamp) would convert wrongly whatever the answer; the names wait for system time in UTC and a bias read from the system (question 368).

- `ExConvertExclusiveToSharedLite`: NT grants the shared waiters at the conversion itself, whatever exclusive taker waits behind them; this backend's resources wake waiters to look again, so a grant at the conversion needs a record of each waiter. A design step, not a wrapper (two attempts on wt/w120triv each left a deadlock).
- `ExIsProcessorFeaturePresent`: some features are the floating-point division errata and an emulated or OS-enabled unit; the errata need a division in ring 0 under the VMM's lazy FPU switching.
- `IoGetStackLimits`, `IoGetInitialStack`: the bounds of the stack a VM's context runs on are not given by the platform.
- `ZwFlushKey`: no flush is called today; Windows 95's `_RegFlushKey` and the Windows 3.x settings would be new platform calls in the assembly thunks, which take a design record.
- `CmRegisterCallback`, `CmUnRegisterCallback`: a callback at every registry operation of `kernel/vxd_reg.c`, with XP's notify classes and structures: more than a wrapper.
- `ZwSetInformationFile`: requests of the file worker of design record 0008 for each class; more than a wrapper.
- `MmAdvanceMdl`: what NT does with the pages it advances past in a locked MDL is not in the kits read, and ReactOS does not implement it.
- `PoRequestShutdownEvent`: NT waits at shutdown for each thread that asked to end; neither backend waits for a thread at shutdown.
- `RtlValidSecurityDescriptor`, `RtlValidRelativeSecurityDescriptor`: the exact rules (the ACE kinds, object ACEs, a present DACL at offset 0 in a self-relative descriptor) are not in the kits read, and the implementation read is incomplete; a validator that answers otherwise than NT's states something false.
- `ObLogSecurityDescriptor`, `ObReferenceSecurityDescriptor`, `ObDereferenceSecurityDescriptor`: in none of the kits' headers (question 316), and their logging shares descriptors the caller may free.

The driver host's 14 moderate names, all needing what the NT releases keep inside: `IoSetStartIoAttributes` (NT 3.1 to 4.0's own `IoStartPacket` and `IoStartNextPacket` do not read the attributes; honouring them means the host replacing the system's packet routines for every hosted driver, a design step); `KeAcquireInterruptSpinLock`, `KeReleaseInterruptSpinLock` (the interrupt object's synchronize IRQL and lock, at offsets of each release not read); `KeAreApcsDisabled` (the thread's APC disable count, likewise); `KeRemoveByKeyDeviceQueueIfBusy` (the system's removal takes the queue's lock itself); `IoFreeErrorLogEntry` (a system packet is freed only by writing it); `ObGetObjectSecurity`, `ObReleaseObjectSecurity` on NT 3.1 to 3.51 (objects have security there, kept in the object's header); `MmAdvanceMdl`, `PoRequestShutdownEvent`, `RtlValidRelativeSecurityDescriptor` and the three `Ob*SecurityDescriptor` names, as on the VMM backend.

The hard names stay hard on both: `KeQueryRuntimeThread`, the reserved mappings and the pages for an MDL (`MmAllocatePagesForMdl` and `MmFreePagesFromMdl`, which WDMEX supplies on Windows 98: NT 3.1 to 4.0 have no allocation of pages for an MDL, and the VMM backend none either), and on the host `CmRegisterCallback`, `CmUnRegisterCallback` and `ZwSetInformationFile` on NT 3.1.

## 5. Asked for, and not taken here

- **WDMEX's names not taken:** `ExUuidCreate` (a UUID unique across boots needs a time source kept monotonic and a node of its own on both backends: more than a wrapper); `ZwQueryDefaultLocale` (the answer is the system's locale, which neither backend reads); `KeEnterCriticalSection`, `KeLeaveCriticalSection` (in none of the kits read, so no declaration to supply); `MmAllocatePagesForMdl`, `MmFreePagesFromMdl` (hard, section 4).
- **The demand sweep's other names** are outside the 1.20 library and outside this step: `RtlUnwind` (12 images) and `_except_handler3` (6), the structured exceptions of record 0007's lane; other names outside this step (`KeFlushQueuedDpcs`, `PoRegisterPowerSettingCallback`, `PoUnregisterPowerSettingCallback` (6 each), `RtlGetVersion` (4), the guarded mutexes, `KeInitializeThreadedDpc`, `KeGetCurrentProcessorNumberEx`, `RtlRandomEx`, `RtlIsServicePackVersionInstalled`, `ObDereferenceObjectDeferDelete`, 1 or 2 each); `KeSetTargetProcessorDpc` on NT 3.1 and 3.5, `RtlAnsiCharToUnicodeChar` and `ZwQuerySystemInformation` on NT 3.1 to 3.51; and on the VMM backend `PsGetVersion`, `RtlCompareString`, `ProbeForRead`, `RtlUnicodeToMultiByteN` and `ZwDeviceIoControlFile`.

## 6. How it is built, and what the build must show

- No new file and no new object: the code is in files both builds already compile (`kernel/vxd_sync.c`, `vxd_sched.c`, `vxd_wdm.c`, `vxd_pnp.c`, `vxd_obj.c`, `vxd_mem.c`, `vxd_hio.c`, `vxd_reg.c`, `wdmrtl.c`, `host/hwdm.c`); `WK_DEVICE_EXTRA` (`kernel/vxd_host.h`) gains the start's flags, count and key; `WK_OBJECT_LINK` is a new object kind.
- `scripts/imports/wdmhost.sys.allow` gains `ntoskrnl.exe!MmGetPhysicalAddress`, which the host's `MmAllocateContiguousMemorySpecifyCache` calls; NT 3.1 to 4.0 export it. The VMM backend calls no VxD service it did not call before. `src/installer/build_msvc.py nt host vmm selftest` ended "build_msvc: nt, host, vmm, selftest done" (exit 0; `wkcc_test` 15 checks, `hmath_test` 593, `sehw32` 11 and 30, 0 failures), and `scripts/check-imports.py` held its 15 images to their lists: "check-imports: 15 images, 0 failed" (`WDMHOST.SYS` 99 imports, the NT images 30 each, the VMM images 69 each). The other groups (`class`, `tests`, `ndis`, `w32`) are the batch's whole build's.
- The driver host's `WhWdmSelfTest` resolves the two contiguous memory names too; it runs on a guest.

## 7. Tests

`make check` under WSL (gcc), exit 0; the cases of this work:

- `build/vmm_sync_test`: StarveExclusive past an exclusive waiter, a WaitForExclusive waiter not overtaking an exclusive caller outside the threads when the last shared holder releases, WaitForExclusive behind one for a new owner and for an owner's own request (twice) and granted on a free resource and to its own owner with no waiter, both refused under an exclusive owner, a StarveExclusive waiter let in at the exclusive release; several shared waiters, one of each form, and an exclusive waiter behind an exclusive caller outside the threads (twice, the second time with the first of them releasing at once): its release lets all three in, a new WaitForExclusive or Lite request and an exclusive try refused until each has come in, the exclusive waiter coming in after all three; exclusive, then shared, then exclusive: an exclusive owner's release letting a WaitForExclusive waiter in ahead of a second exclusive waiter, which comes in at the shared release, and the same at the release of an exclusive caller outside the threads, the waiter no longer counted and an exclusive try refused until it is in; `ExReleaseResourceForThreadLite` by `PsGetCurrentThread`'s and `KeGetCurrentThread`'s value; an owner pointer given an exclusive hold by a thread that ends, released by it from outside the threads, refused for another pointer and for the caller; a shared hold given to a pointer; no pointer set by a caller that holds nothing or with NULL.
- `build/hpure_test`: `WhContiguousFits` with the lowest address, boundary windows, a boundary of 0 and of 4 GB, one not a power of two, an empty block and one past the top of the address space.
- `build/vmm_mem_test`: the SpecifyCache free of two blocks told any length and type; the zones: the blocks carved and their order, a block given back, the segment list, the totals after each extension (the interlocked one too), the refusals (block sizes of 1 and 12 among them, a segment with no room for a block after its header or smaller than the header, and an extension that would carry the total past 32 bits).
- `build/vmm_wdm_test`: a StartIo that starts the next packet, entered three deep without the attribute and never twice with it, every packet started in order; the non-cancelable start by `IoStartPacket` and by a cancelable and a non-cancelable `IoStartNextPacket`; the attributes kept by a later call that names neither; a StartIo entered from `IoStartPacket` that queues a packet and starts the next, entered twice deep without the attribute and once with it.
- `build/vmm_pnplife_test`: the asynchronous report told after the work item, from its copy, the routine called once, with no routine, refused for a file filled in, for a standard event, for a device with no node and without memory, nothing leaked.
- `build/vmm_obj_test`: the symbolic link opened, its name removed, queried by both length rules and short buffers, closed, refused for a missing name and one of another kind; no object security; `KeQueryActiveProcessors`; `IoRaiseInformationalHardError` with and without text; the bug check records registered once, removed once, called in order by `KeBugCheckEx` and `KeBugCheck`, an overwritten one passed over.
- `build/vmm_reg_test`: `RtlUpcaseUnicodeString` allocated, given, too short, in place, and the longest counted string (0xFFFE bytes) allocated unterminated. `build/vmm_hio_test`: `IoAttachDeviceToDeviceStackSafe` attached and refused. `build/wdmrtl_test`: the three security descriptor routines, absolute and self-relative.

**Altered copies**: section 8, 52 of 52 caught.

**Not read:** the host's two contiguous memory routines in `hwdm.c` are compiled only by MSVC on the Windows build host (built, section 6); only their limit check has a host test. No guest reading.

## 8. The altered copies

Each copy is the tree's `src` with one change, its one test built under WSL and run with a bound of 60 seconds; a copy is caught when the run fails. 52 copies, 52 caught: 43 by a failed check, eight by the test not ending within the bound (seven of them an outside caller waiting for a hold that the change left with another owner; marked "bound" below) and one by the test crashing (marked "crash").

| Test | The change | Caught |
|---|---|---|
| `vmm_sync_test` | StarveExclusive held behind an exclusive waiter as the Lite form is | check |
| `vmm_sync_test` | WaitForExclusive not waiting behind an exclusive waiter | bound |
| `vmm_sync_test` | `ExReleaseResourceForThreadLite` releasing the caller's hold, not the one named | bound |
| `vmm_sync_test` | an owner pointer not taking an exclusive hold | bound |
| `vmm_sync_test` | an owner pointer not taking a shared hold | check |
| `vmm_sync_test` | the owner outside the threads not `PsGetCurrentThread`'s value | bound |
| `vmm_sync_test` | a WaitForExclusive waiter overtaking the exclusive waiter it waited behind | check |
| `vmm_sync_test` | an exclusive release not letting the shared waiters in | check |
| `vmm_sync_test` | an exclusive request coming in ahead of the shared waiters let in | bound |
| `vmm_sync_test` | the shared waiters let in still counted as waiting | check |
| `vmm_sync_test` | a new WaitForExclusive owner coming in while shared waiters let in are still to come | check |
| `vmm_sync_test` | every pending grant cleared when the first shared waiter comes in | check |
| `vmm_sync_test` | the Lite form's waiter not let in at the exclusive release | bound |
| `vmm_sync_test` | the StarveExclusive form's waiter not let in at the exclusive release | bound |
| `vmm_sync_test` | the WaitForExclusive form's waiter not let in at the exclusive release | bound |
| `hpure_test` | the contiguous block's lowest address not kept | check |
| `hpure_test` | its boundary not kept | check |
| `hpure_test` | a boundary not a power of two taken | check |
| `vmm_mem_test` | `MmFreeContiguousMemorySpecifyCache` not giving the block back | check |
| `vmm_mem_test` | a zone's segment not linked | check |
| `vmm_mem_test` | an extended zone's total not grown | check |
| `vmm_mem_test` | a zone segment not 8-byte aligned taken | check |
| `vmm_mem_test` | a zone block size not 8-byte aligned taken | check |
| `vmm_mem_test` | a zone segment with no room for a block after its header taken | check |
| `vmm_mem_test` | a zone total carried past 32 bits taken | check |
| `vmm_wdm_test` | a deferred StartIo entered again | check |
| `vmm_wdm_test` | a deferred start dropped | check |
| `vmm_wdm_test` | a non-cancelable start by `IoStartPacket` keeping its cancel routine | check |
| `vmm_wdm_test` | a non-cancelable start cleared where the start was not cancelable | check |
| `vmm_wdm_test` | the start attributes cleared by a later call | check |
| `vmm_wdm_test` | a StartIo entered from `IoStartPacket` not counted as running | check |
| `vmm_pnplife_test` | the asynchronous report told at once | check |
| `vmm_pnplife_test` | its structure not copied | check |
| `vmm_pnplife_test` | its routine not called | check |
| `vmm_obj_test` | a bug check record registered twice | check |
| `vmm_obj_test` | a record's checksum not checked | check |
| `vmm_obj_test` | the bug check callbacks not called | check |
| `vmm_obj_test` | a finished record removed | check |
| `vmm_obj_test` | a link's query copying no terminator where `ReturnedLength` is given | check |
| `vmm_obj_test` | a link's `ReturnedLength` not given for a short buffer | check |
| `vmm_obj_test` | a link opened by a name of another kind | crash |
| `vmm_obj_test` | `ObGetObjectSecurity` leaving the allocated flag | check |
| `vmm_obj_test` | `IoRaiseInformationalHardError` saying it was queued | check |
| `vmm_obj_test` | `KeQueryActiveProcessors` naming two processors | check |
| `vmm_reg_test` | `RtlUpcaseUnicodeString` refusing the longest counted string | check |
| `vmm_reg_test` | it not folding | check |
| `vmm_reg_test` | it writing past a short target | check |
| `vmm_hio_test` | `IoAttachDeviceToDeviceStackSafe` not storing the device below | check |
| `wdmrtl_test` | the SACL counted where it is not present | check |
| `wdmrtl_test` | a descriptor's parts not rounded to 4 bytes | check |
| `wdmrtl_test` | a DACL set on a self-relative descriptor | check |
| `wdmrtl_test` | a DACL's defaulted bit kept from before | check |
