# 0041 - WDM 1.20 supplement names: what WKW120.SYS gives on Windows 98, 98 Second Edition, Millennium Edition and 2000

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record once its detector coverage, its mapping bit, its dependency count and what a driver gets from partial and absent names were mended. Questions 497 to 501, 503 to 507, 509 to 511 and 560 are decided by the recommended option under the maintainers' standing instruction. The maintainers decided the `KeReadStateEvent` part of question 502 and question 508 (section 11).

An independent review agreed with the boot import revisions in sections 3.1 and 3.2 (questions 509 and 510). An independent review agreed with the data export in section 4.8 (question 511) and the USBD alias in section 4.9 (question 560).

**Roadmap:** task 1.5 (WDM 1.20), its part on the systems with a WDM of their own (design record 0039).

## 1. What this record is

Design record 0039 puts `WKW120.SYS`, an export library, beside the system's own WDM on Windows 98 first edition, 98 Second Edition and Millennium Edition (registered under `ntoskrnl.exe` and `hal.dll` by the static VxD `WKW120.VXD`, only for the names detected absent) and on Windows 2000 (the export driver of a loader stub that binds an adopted driver). Its step 1 asks, before any supplement code, for a per-name native table: for each pair a system lacks, what it is written over and how exactly it can be given there. This record is that table's design and its findings. The table is `docs/testing/wdm-120-surface/native.csv`, generated, never edited; the analysis it carries is the tracked input `src/qa/native_kinds.csv` (section 2). For each group of names it says how `WKW120.SYS` supplies them over the system's own exported routines on the 98 family and on 2000: exactly, partially (and why), or not at all (and why); and it gives the import set, the detector images of record 0039, section 3.6, the VxD's table list, the stub on 2000 and the tests. Nothing is built by this record.

It keeps record 0039's rule that no layout of a system object is read that the system's kit does not document (0039, section 4), and its answer to question 424 as proposed: a name whose exact answer lives inside the system's own objects, and which no exported routine gives, is not supplied on that system, rather than answered approximately.

## 2. What it rests on

- **The 466 pairs and who lacks them**, as record 0039, section 2, counts them, by `src/qa/native_surface.py` over the same inputs: rdc-usb-windows' `docs/gap-analysis/wdm9x.csv` at commit `2a11a8e14abe78f5cc057148170753436e867d18` (branch `dev`; git's blob `36904c256dd1d50307f95aa684bbff4fbd6f777f`, the file unchanged since record 0039 read it), and lane ww-ndis51's catalogs `scripts/imports/systems/w2k-rtm`, `w2k-sp1`, `w2k-sp3` and `w2k-sp4`. 125 pairs absent on 98 first edition, 112 on Second Edition, 109 on Millennium Edition, 52, 52, 51 and 51 on 2000 RTM, SP1, SP3 and SP4; 126 pairs absent on at least one of the seven, which are the table's rows.
- **The operation that writes the table.** `python3 qa/native_surface.py table --catalog9x WDM9X.CSV --catalog2k DIR`, run from `src/`, reads the surface, the two catalogs and `src/qa/native_kinds.csv`, checks the kinds table against the catalogs (section 9) and writes `native.csv`: for each of the 126 pairs, each system's answer (`present` or `absent`), the kind (`portable`, `system-object`, `hard`; record 0039, section 4), what it is written over (`Over`: the system names it calls, `ntoskrnl.exe` unless written `hal:Name`; `-` for code that calls none), the tree file whose code serves it (`Tree`), the state planned on each of 98 FE, 98 SE, ME and 2000 (`exact`, `partial`, `none` for not supplied, `-` where that system has the name; for 2000 `-` only where all four builds have it) and a line of why. `verify`, which needs no catalog, holds the tracked `native.csv` to the kinds table in `make check` (`src/mk/w120.mk`, `nativecheck`); the operations' self-test runs with the script's own in `make check`.
- **Kits**, facts only, nothing copied or tracked, each cited as file and line:
  - Windows 98 DDK `inc/win98/WDM.H` (SHA-256 `f6f768f802190b32066cb55acd1483aadcc498e5c7d9f2f03fc932f1bae28703`, `WDM_MINORVERSION` 0 at 8988) and `inc/win98/VXDLDR.H` (`a7ffaa5304b40c0ca180883b5127297d0450f6bc355a1138400df96614d38072`);
  - Windows XP DDK 5.1.2600.1106: `inc/win_me/wdm.h` (`e81515d0b1eb91cd1b1f9876d60b42e671745ff83a36a94b4c9baf736201a84c`, `WDM_MINORVERSION` 5 at 9633), the Millennium Edition's header, and `inc/ddk/wdm/wxp/wdm.h` (`1d14187a396f66b9b74d50acaa7b6367fa9f28b5c48b79788f6895b9e16c6ba9`), the contract of each name;
  - Windows 2000 DDK `inc/wdm.h` (`abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85`) and `inc/ddk/ntddk.h` (`dbe255b02daeaeb9b2b0f01186782f6eeafea62b6e37e79b4a077200e75310d4`).
- **Facts of the kits this record rests on.** The 98 kit's `WDM.H` declares `PKINTERRUPT` only as a pointer to an undeclared structure (38), and the 2000 kit's `wdm.h` the same (79); it declares `ERESOURCE` only as `struct _ERESOURCE` in a fast I/O prototype (7591), and the Millennium Edition's header the same (8188), where the XP header declares its fields (8763); the 98 header has no `IO_REMOVE_LOCK` and no `KeEnterCriticalRegion`, the Millennium Edition's has both (`IO_REMOVE_LOCK_COMMON_BLOCK`, 10199; `KeEnterCriticalRegion`, 5853); the 2000 `ntddk.h` writes `KeEnterCriticalRegion` as a decrement of the thread's `KernelApcDisable` (9583) but declares `KTHREAD` only as a pointer (75), so no kit of the four gives the field's place. The 98 header declares `DISPATCHER_HEADER` with `SignalState` (5143 to 5149), `KDEVICE_QUEUE` with `Lock` and `Busy` (5179 to 5185), the IRP's `AllocationFlags` (8159), `IoConnectInterrupt`'s `SpinLock OPTIONAL` (8960, 8964), `RtlDeleteRegistryValue` (798) and `RTL_REGISTRY_HANDLE` (816), and `SLIST_HEADER` (85); the 2000 header the same (`KDEVICE_QUEUE`, 5619; `RTL_REGISTRY_HANDLE`, 917; `AllocationFlags`, 8779; `IoConnectInterrupt`, 9626 and 9630). A declaration in a kit is not an export: the 98 header declares `KeQueryPriorityThread` (5419), `IoRequestDeviceEject` (10224) and `PoSetSystemState` (10466), and the catalog shows 98 first edition registering none of them.
- **This repository** on `wt/wdm120`: the portable files the table names (`kernel/bitmap.c`, `csq.c`, `wdmrtl.c`, `wdmsd.c`, `wdmsvc.c`, `wdmext.c`, `devqueue.c`, `remove_lock.c`, `irp.c`, `wdmpages.h`), `kernel/wdmcpu.c` as record 0040, section 3.3, designs it, and one new file, `kernel/wkw120.c`, for the supplement's own code over the system's names; records 0039 and 0040, and record 0044 (proposed, on wt/ndis51) for the binder and the shared VxD.

Each fact still owed to a guest is named with the name that waits on it. The boot import readings are in sections 3.1 and 3.2 and `docs/testing/wdm-120-xp-drivers.md`.

## 3. The import set, and one image (questions 497, 498, 509, 510)

The catalogs of section 2 list 401 pairs all seven systems have, under `ntoskrnl.exe` (364) and `hal.dll` (37). The boot import set is the subset in section 3.1. The catalog check in `native_surface.py table` requires every `Over` name among the 401 common pairs. The catalog-free `verify` check compares the tracked `Over` values to the kinds table. The image generator `mkw120sys.py` requires the supplied rows' dependencies in the reduced boot set, 43 names in all. The calling conventions are the XP header's on all four, and the semantics the table relies on are those of names the four share. So one import set and one ABI serve the four, the condition record 0039, question 423, put on one image.

- **The pointer 0039 left open.** On 2000 the supplement's `MmGetSystemRoutineAddress` calls the system's through a private pointer (0039, section 3.4), a name the 98 family lacks, so it cannot be a static import of one image. The stub, which imports `MmGetSystemRoutineAddress` itself (its own list is 2000's), gives it to the supplement by a second private export, `VOID __stdcall WkW120SetSystemLookup(PVOID)`, called before `WkW120Initialize`; it is in no table list (section 7) and never registered. On the 98 family no one calls it, and the supplement answers from its own tables.
- **The import set includes names used only for lookup:** 0039, section 3.4, answers `MmGetSystemRoutineAddress` on the 98 family first from the system's names the supplement imports, so each common pair imported is a pair the lookup can answer. The allow list `scripts/imports/wkw120.sys.allow` holds the linked image to the boot import names. Its `# systems:` line checks every pair against all seven module-qualified catalogs, as decided in question 426. The 98-family catalogs are projections of the same `wdm9x.csv` used in the common catalog calculation, and the Windows 2000 catalogs are read from the corresponding exports (see `scripts/imports/systems/README.md`). Question 509 narrows question 497's original import set to the boot subset.
- **Boot data bindings.** The generated boot import libraries mark kernel and HAL data exports as `DATA`. WKW120 declares the three object-type imports with `dllimport` so the code loads their IAT slots directly. The common lookup returns the value in the slot. Section 4.2 gives the object-type interpretation on each loader. The host checks hold the generated definitions to the data list and reject linked x86 jump thunks to data slots.
- **Names some systems have.** A name the running system has but outside the boot import set (on Millennium Edition `IoAllocateWorkItem`, for one) answers NULL at run time though a static import of it binds: 0039's stated limit, which is why the table has `MmGetSystemRoutineAddress` partial. The detector images (section 6) bind each listed name the system has; the VxD could read each bound address from the detector's own import table before freeing it and give the supplement a third table, of the listed names present (question 498, (b)). That would make the lookup answer every listed name the system has: the listed names are the supplied ones (section 7), so a 1.20 name supplied on no 98-family system, `PoRegisterSystemState` and `PoUnregisterSystemState` among them, has no detector and would still answer NULL. Writing `PoSetSystemState` over the system's pair on Second Edition and Millennium Edition (section 4.5) would further need two lookup-only entries, detectors of the pair that are never registered, and their tests; (b) as question 498 words it includes them.

### 3.1 Common imports available at Device_Init

On single cold starts on Windows 98 first edition, Second Edition and
Millennium Edition, `_PELDR_LoadModule2` named `WMIDRV.sys` and
`IoWMIAllocateInstanceIds` with `PELDR_ERR_IMAGE_UNDEFINEDDLL` (-12).
The system's `ntoskrnl.exe` table forwards that import to `WMIDRV.sys`.
Single imports under `ntoskrnl.exe` and `hal.dll` bound at the same
callback. The same supplement image mapped at
`Kernel32_Initialized`. See
`docs/testing/wdm-120-xp-drivers.md`, "Supplement startup".

Keep the VxD at `Device_Init` before CONFIGMG so its added names can be
bound by boot devnodes. Keep the 401 catalog pairs as input. Exclude
the four WMI forwarders `IoWMIAllocateInstanceIds`,
`IoWMIRegistrationControl`, `IoWMISuggestInstanceName` and
`IoWMIWriteEvent` from the generated native import table and
import libraries. No supplement implementation calls them. The
397 remaining pairs (360 kernel and 37 HAL) serve one image for all
four systems. The 98-family supplement lookup answers NULL for those
four. Native static imports still bind through the system at the
system's own load point. On 2000 the supplied lookup still uses
the system lookup pointer. An expansion of the 98-family lookup
uses a separate design under question 498.

The generator checks the reduced import set and refuses a supplied
name that depends on an excluded pair. Its self-test exercises the
tracked catalog and the exclusion. Check the linked image's
imports against the updated allow list. A cold start on each
98-family guest must show a supplied name binding after the VxD's
callback and before CONFIGMG, and the normal opt-in level and
recovery mark handling of record 0042.

### 3.2 A single import address table for each module

After the WMI forwarders were removed, a cold Me start mapped
`WKW120.SYS` and reached its initializer, then halted at the
first call to `KeInitializeEvent`. The linker took the generated
common-table import and the C declaration's decorated import from
different libraries. The decorated call read an IAT slot beyond
the import descriptors' thunk arrays. The loader left its initial
hint/name RVA in the slot. See
`docs/testing/wdm-120-xp-drivers.md`, "Import address table".

Link `WKW120.SYS` with its two generated import libraries alone.
Weak COFF aliases connect the compiler's stdcall and fastcall
spellings to the same IAT cells and import thunks the common table
uses. This is a link-time alias. The C declaration still governs
the calling convention. The 2000 stubs retain their import choices.
The native routines still come from the system's tables.

The linked-image check for this library reads its PE32 import
descriptors, lookup entries and IAT directory. It requires one
descriptor per module ignoring case, matching unbound IAT and
lookup entries, and full coverage of the IAT directory including
terminators. A host fixture with an orphan slot or a mismatched
lookup entry fails. The import allow list continues to check the
import names. Reread map, initialization, registration and devnode
starts in all three 98-family guests.

## 4. The names, by group

The counts are section 8's. Each group says how `WKW120.SYS` gives its names on the 98 family and on 2000.

### 4.1 Portable: exact on every system that lacks them

Code over the caller's own memory and the system's common names, with no object of the system's read: the bitmap routines (`kernel/bitmap.c`); the cancel-safe queues (`kernel/csq.c`, over the IRP's cancel routine and `IoReleaseCancelSpinLock`); the byte swaps, `RtlInt64ToUnicodeString`, `RtlCopyMemory` on 2000, `ExInterlockedAddLargeInteger` and the security descriptor builders (`kernel/wdmrtl.c`); the security descriptor cache of record 0040, section 3.8 (`kernel/wdmsd.c`); the constant answers of `kernel/wdmsvc.c` where they are true of the system (no verifier and no product suite on the 98 family, no event trace logger there, the recommended alignment, the prefetch hint, the tagged and prioritised pool); the work items over `ExQueueWorkItem`, the device object referenced while an item is queued; `IoForwardIrpSynchronously`; `IoSetCompletionRoutineEx`, its context holding the device object referenced until the routine returns; `IoReportTargetDeviceChangeAsynchronous`, the system's synchronous report made on a work item and then the callback; `KeAcquireSpinLockAtDpcLevel` and `KeReleaseSpinLockFromDpcLevel`, stdcall forms of the system's fastcall `Kef` routines; `KeFlushWriteBuffer` under `hal.dll`, a serializing instruction (the system's own is under `ntoskrnl.exe` only); `RtlFillMemory` over `memset`; `ExFreePoolWithTag` over `ExFreePool`; on 98 first edition the four remove-lock names of `kernel/remove_lock.c` together.

Two forms change: the S-list names `InterlockedPopEntrySList` and `InterlockedPushEntrySList`, which `wdmrtl.c` gives under a lock of its own, are written as calls of the system's own `ExInterlockedPopEntrySList` and `ExInterlockedPushEntrySList`, both in the common set, so that they agree with the system's forms on one header (a lookaside list the system made, which a driver built for XP pops by the new names); a second form over the same header would not be safe against an entry freed after a pop. And `IoReleaseRemoveLockAndWaitEx` is portable only where its three partners are also the supplement's (section 4.5).

Partial among them, each supplied with its limit stated in the user documents: `ExIsProcessorFeaturePresent` (the division errata FALSE while record 0040's question 429 is open); `RtlValidSecurityDescriptor` and `RtlValidRelativeSecurityDescriptor` (record 0040's question 434 open); `RtlHashUnicodeString` (a case-insensitive hash folds A to Z only, where XP's folds by its table; the systems lacking it have no form of their own to disagree with); `MmGetSystemRoutineAddress` on the 98 family (section 3); `ZwDeleteValueKey` over `RtlDeleteRegistryValue` with `RTL_REGISTRY_HANDLE` (98 `WDM.H`, 816), where an unread delete failure may leak the private handle (section 4.2).

### 4.2 Event state and guest reading gates (question 502)

These names operate on native objects through the system's exported routines and fields declared by the kit. All six cases passed their QEMU behavior probes on 98 FE, 98 SE and Me. The supplement registers all six names. The [probe record](../testing/wdm-120-q502-probe-plan.md) lists the jobs and the public lookup checks.

- `KeReadStateEvent` on 98 FE, 98 SE and ME: poll the native event with
  `KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &zero)`,
  where `zero` is a zero-valued `LARGE_INTEGER`. On `STATUS_SUCCESS`, call
  `KeSetEvent(event, IO_NO_INCREMENT, FALSE)` immediately for either event
  kind and return one. A timeout returns zero without setting the event.
  The set restores the signal consumed by a synchronization wait. A
  notification event that stayed signaled is already set. The r4 emulator
  readings found `KEVENT.Header.Type` equal to 2 for both kinds on all
  three systems, and the earlier Type-gated form lost the synchronization
  signal. See the [question 502 probe record](../testing/wdm-120-q502-probe-plan.md).
  The calls cover caller-initialized and named events without using the
  header. The zero timeout and `Wait=FALSE` allow callers at or below
  DISPATCH_LEVEL ([KeWaitForSingleObject][wait-ddi], [KeSetEvent][set-ddi]).
  In the brief interval between the wait and the set, a waiter can miss
  an auto-reset signal or be released by the set. A concurrent clear or
  reset of either kind can be undone, and a reset of the auto-reset event
  can report a clear prior state. The table records this form as
  `partial`. The event-state-t4 jobs passed on all three systems at
  PASSIVE_LEVEL and DISPATCH_LEVEL.
- `KeRemoveByKeyDeviceQueueIfBusy` on the 98 family (read: passed on First Edition, Second Edition and Me, queue jobs rel1r-q502-98fe-device-queue, rel1r-q502-98se-device-queue and rel1r-q502-me-device-queue; the name is registered): `devqueue.c` supplies Form=1, with `keRemoveByKeyDeviceQueueIfBusy` checking `Busy` and walking the native queue (98 `WDM.H`, 5184) under `queue->Lock` at DISPATCH_LEVEL; on 2000 the packet start group (section 4.4).
- `IoReuseIrp` (read: passed on First Edition, Second Edition and Me, queue jobs rel1r-q502-98fe-irp-reuse, rel1r-q502-98se-irp-reuse and rel1r-q502-me-irp-reuse, then wdm98-*-irp-reuse-t4 and wdm98-*-irp-reuse-f1 on all three systems; the name is registered): `kernel/irp.c`'s form, `IoInitializeIrp` (98 `WDM.H`, 9240) with the packet's `AllocationFlags` (8159) kept. The readings logged `AllocationFlags` as `0x00000000` before and after reuse for both plain and quota-charged `IoAllocateIrp` packets. Successful native `IoFreeIrp` after reuse provides only indirect evidence that `IoInitializeIrp` clears no other origin information.
- `IoCreateNotificationEvent` and `IoCreateSynchronizationEvent` use
  `ZwCreateEvent` with `OBJ_OPENIF` and an initially signaled event. In the
  QEMU readings on 98 FE, 98 SE and Me, native `ZwCreateEvent` at the
  NTKERN object root returned `STATUS_OBJECT_NAME_EXISTS` (0x40000000)
  for an existing name. Both supplement creators reopened the same
  event object with a distinct handle and passed their respective wait
  checks. Both creators type-check the handle with the event type object.
  On 98 FE, 98 SE and Me, VXDLDR binds `ExEventObjectType` by value in
  WKW120's DATA IAT slot. In the three `x2` QEMU jobs, dereferencing that
  pointer read the first word of the type object and the reference failed
  with `STATUS_OBJECT_TYPE_MISMATCH` (0xC0000024). In the six `x3` QEMU
  jobs, passing the slot value gave reference status zero and both
  named-event probes passed on each system. On reference failure the
  creator closes the handle and returns NULL. Whether `OBJ_OPENIF` can
  return a handle to another object type in NTKERN is unread. Host tests
  cover rejection and cleanup.

  The private KS event, semaphore, peer-pin and master-clock paths use
  the same convention. The `y2` readings confirmed the DATA IAT slots for
  `ExEventObjectType` and `ExSemaphoreObjectType` on 98 FE, 98 SE and Me,
  and for `IoFileObjectType` on 98 FE and 98 SE. On Me the two file type
  values were read in separate boots and differed by 0x20. The Me file
  type slot remains unread. The Windows 2000 stub supplies the existing
  system lookup callback, which selects NT's cell-address convention in
  the shared image. The separate WDMHOST build uses `WhResolveImport`, which
  returns the NT export's cell address or the address of the host's
  fallback cell. That path still reads the pointer from the cell.
  See the
  [question 502 probe record](../testing/wdm-120-q502-probe-plan.md).
  The NTKERN namespace has no view from Win32 programs on the 98 family
  (inference), so drivers share the name as they do other native named
  objects.
- `ZwDeleteValueKey` (section 4.1): the native handle form returned success
  on the 98 family and subsequent queries on that handle returned
  STATUS_INVALID_HANDLE (question 502). Microsoft documents that
  [RtlDeleteRegistryValue closes the supplied handle on Windows 98 and Me][rtl-delete-ddi].
  The question 502 `diag-registry` emulator readings on Windows 98 First
  Edition, Windows 98 Second Edition and Windows Me each opened a distinct
  handle to the same key with [ZwOpenKey][reopen-ddi], using the original
  handle as `RootDirectory` and an empty relative name. On all three,
  `ZwQueryKey(KeyNameInformation)` returned `STATUS_INVALID_PARAMETER`
  (0xC000000D), and `ObReferenceObjectByHandle` on the key handle returned
  `STATUS_INVALID_HANDLE` (0xC0000008). The RTL delete with
  `RTL_REGISTRY_HANDLE` consumed the supplied handle on success and left
  the other handle valid. The QEMU jobs `wdm98-98fe-diag-registry-g1`,
  `wdm98-98se-diag-registry-g1` and `wdm98-me-diag-registry-g1` also
  deleted a missing value through a private handle (the `DIAG AFTER g`
  lines). The delete returned `STATUS_OBJECT_NAME_NOT_FOUND` (0xC0000034)
  and a subsequent query on that handle returned `STATUS_INVALID_HANDLE`
  (0xC0000008). The next `ZwOpenKey` reused the same handle value
  (`h5 == h4`). After `h5` was closed, closing `h4` returned
  `STATUS_INVALID_HANDLE`.
  The wrapper uses the relative open to obtain its private handle and
  returns the open status on failure. It probes with
  [ZwQueryValueKey][query-value-ddi] using
  [KeyValueBasicInformation][basic-value-ddi], whose result size depends
  only on the name. The query and the RTL delete use the same terminated
  name buffer. If the counted name would change on conversion to a
  terminated string, the wrapper returns `STATUS_INVALID_PARAMETER`.
  Success, `STATUS_BUFFER_OVERFLOW` and `STATUS_BUFFER_TOO_SMALL` permit
  the delete. For a missing value or any other query failure, it closes
  the private handle and returns the query status.
  Once the wrapper calls the RTL delete, it treats the handle as consumed
  for every return status. Handle ownership after delete failures other
  than `STATUS_OBJECT_NAME_NOT_FOUND` is unread. Leaving the handle alone
  can leak it if the delete kept it open and avoids closing a handle
  another driver has acquired.
  The registry-handle-t4 jobs verified on all three systems that the
  earlier wrapper removed the value, preserved the control value and
  left the caller's handle valid. The probe accepts a consumed fixture
  handle after `ZwDeleteKey`. Host tests cover private open failure,
  query success and both short-buffer statuses for long value data, missing
  values, other query failures, the shared name buffer, and immediate handle
  reuse after delete success and `STATUS_OBJECT_NAME_NOT_FOUND`. The long
  `REG_SZ` guest probe remains unread.

[wait-ddi]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kewaitforsingleobject
[set-ddi]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kesetevent
[rtl-delete-ddi]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtldeleteregistryvalue
[reopen-ddi]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwopenkey
[query-value-ddi]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwqueryvaluekey
[basic-value-ddi]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/ns-wdm-_key_value_basic_information

### 4.3 Over the system's objects: not supplied (question 499)

Names whose exact answer lives inside an object the system made and keeps its own way, which no exported routine of the common set gives and whose layout the system's kit does not declare. Each is recorded `none` on the systems that lack it; a partial answer that could be given is named, and is not taken, since it would state something false (0039, question 424):

- **The executive resource forms** on the 98 family: `ExAcquireSharedStarveExclusive`, `ExAcquireSharedWaitForExclusive`, `ExConvertExclusiveToSharedLite`, `ExReleaseResourceForThreadLite`, `ExSetResourceOwnerPointer` (XP `wdm.h`, 8843 to 8896). The resource is `NTKERN.VXD`'s, made by its `ExInitializeResourceLite`, and neither 98-family header declares its fields (section 2). Partial forms: the shared acquires by `ExAcquireResourceSharedLite`, which waits behind an exclusive waiter where `StarveExclusive` must not; the release for a thread by `ExReleaseResourceLite`, right for the current thread only; no form at all for the conversion (a release and an acquire are two steps another thread can come between) or for the owner pointer.
- **The interrupt object's lock** on the 98 family: `KeAcquireInterruptSpinLock`, `KeReleaseInterruptSpinLock` (XP `wdm.h`, 7180). The lock and the synchronize level are in the system's `KINTERRUPT`, which no kit declares (98 `WDM.H`, 38). The driver's `IoConnectInterrupt` binds to the system's own there, never overridden (0039, section 3.4), so the supplement cannot learn the lock. On 2000, the interrupt group (section 4.4).
- **A thread's state:** `KeAreApcsDisabled` (XP `wdm.h`, 7328) on both, and `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` on 98 first edition: the thread's APC disable count, whose place no kit of the four gives (section 2); a no-op region, as the driver host has on NT 3.1, is the partial form. `KeQueryPriorityThread` on the 98 family (XP `wdm.h`, 7295): the partial form is a set and restore by `KeSetPriorityThread` (98 `WDM.H`, 5425), not one step. `IoGetStackLimits` and `IoGetInitialStack` on the 98 family: the stack is the system's, and no kit names its bounds.
- **The system's services with no WDM name to reach them:** the bug check callbacks on the 98 family (called by the system's bug check; accepted and never called is the partial form, which the driver host has); `IoRequestDeviceEject` on 98 first edition (the configuration manager's eject); `PoRegisterSystemState`, `PoUnregisterSystemState` on 98 first edition and `PoSetSystemState` on the 98 family (the power policy's idle state); `PoRequestShutdownEvent` on both (a shutdown IRP of the supplement's own would come among the drivers', not before them as XP's event does); `ZwFlushKey`, `ZwOpenSymbolicLinkObject`, `ZwQuerySymbolicLinkObject`, `ZwSetInformationFile` on the 98 family (the VMM's registry, `NTKERN.VXD`'s namespace, its files over IFSMgr); `ObGetObjectSecurity` and `ObReleaseObjectSecurity` on the 98 family (no descriptor, the VMM backend's answer, is exact only if `NTKERN.VXD` keeps none, which is not read); `MmProtectMdlSystemAddress` on both (the page protection is the system's).
- **The system's WMI:** the eleven `IoWMI` consumer names on both. The data blocks are the providers' that register with the system's WMI (`IoWMIRegistrationControl` is common); "no block found", `wdmsvc.c`'s answer on Windows 95 where nothing registers, would be false where a provider has registered the block. On 2000, also the trace names `WmiTraceMessage`, `WmiTraceMessageVa`, `WmiQueryTraceInformation` (the loggers are the system's) and the verifier names `MmIsVerifierEnabled`, `MmAddVerifierThunks` (the verifier is the system's, `MmIsDriverVerifying` being exported there).
- **`IoFreeErrorLogEntry`** on the 98 family: the packet is the one the system's `IoAllocateErrorLogEntry` (98 `WDM.H`, 8831) made, and no exported routine frees one unwritten. If a reading shows that the 98 family's `IoWriteErrorLogEntry` records nothing, writing would be an exact free; it is not read. On 2000, the error log group (section 4.4).
- **`MmAdvanceMdl`** on the 98 family: the pages passed cannot be unlocked alone, and the system's `MmUnlockPages` of the advanced MDL would leave them locked for good. On 2000, the MDL group (section 4.4).

### 4.4 Groups bound by the stub on 2000 (question 501)

The stub binds an adopted driver's imports itself (0039, section 3.2), so on 2000 it can bind a small group of the system's names to the supplement's forms for that driver alone, each form calling the system's own name; the system's other drivers keep the system's. Record 0039, section 3.4, has only `IoIsWdmVersionAvailable` and `MmGetSystemRoutineAddress` in the override list; question 501 widens it by these groups, each with record 0040's host design, which uses documented parameters only:

- **Interrupts** (record 0040, section 4.2): `IoConnectInterrupt` and `IoDisconnectInterrupt` (2000 `wdm.h`, 9626), the lock given or the supplement's own passed as `SpinLock` (9630) and recorded with the synchronize level; `KeAcquireInterruptSpinLock` and `KeReleaseInterruptSpinLock` exact over it, each record held through the system's connect and disconnect, marked free only once the system's `IoDisconnectInterrupt` has returned and taken again by the next connect, and the driver's service routine called through the supplement's, which enters in the record the interrupt object it is called with before the driver's routine first runs with it, since the system may run it before its `IoConnectInterrupt` returns the object (ReactOS 0.4.16, `ntoskrnl/io/iomgr/irq.c`, stores the object after `KeConnectInterrupt`) and, on a multiprocessor system, with another processor's object of the set the connect made (2000 `wdm.h`, 9626); the record answers each of those objects and the one the connect returned, which alone the disconnect takes, a record no call holds answering first, then one a connect holds, then one a disconnect holds, since the system may give a new connection the address of an object whose old record a disconnect still holds, a record's objects read with its state as one by a generation counted before each change of the state, that the system's dispatch takes the lock given being record 0040's inference (its question 437).
- **Packet starts and device queues** (record 0040, section 4.1, `kernel/devqueue.c`): `IoStartPacket`, `IoStartNextPacket`, `IoStartNextPacketByKey` (2000 `wdm.h`, 10430) and the seven `Ke*DeviceQueue` names over the kit's `KDEVICE_QUEUE` (5619) and its lock; `IoSetStartIoAttributes` and `KeRemoveByKeyDeviceQueueIfBusy` exact. The start record is kept in a table of the supplement's by device object, entered when the bound `IoCreateDevice` creates the device and taken out when the bound `IoDeleteDevice` is called, both joining the group; the bound `IoCreateDevice` fails with `STATUS_INSUFFICIENT_RESOURCES`, creating nothing, when nonpaged pool gives no record, so that the attributes `IoSetStartIoAttributes` sets are never lost for want of one (a device not made by it gets its record at its first use) (the host keeps it after the driver's extension instead, by its own `IoCreateDevice`).
- **The error log** (record 0040, section 4.3): `IoAllocateErrorLogEntry` and `IoWriteErrorLogEntry` (2000 `wdm.h`, 9483), packets of the supplement's copied to the system's at the write; `IoFreeErrorLogEntry` exact.
- **The MDL** (record 0040, section 4.4): `MmAdvanceMdl` partial, near record 0042's form on the 98 family: the span and frames moved as `WhSpanAdvance` moves them, the system address of a nonpaged pool MDL or of a partial MDL mapped through its parent moved with them (no mapping of the MDL's own), the pages passed left locked for good (the system's `MmUnlockPages`, at the driver's unlock or the I/O manager's at an IRP's completion, unlocks only what is left), and an MDL mapped to a system address refused with `STATUS_NOT_SUPPORTED` and left unchanged, since the system's unmap of a moved mapping would release the wrong system addresses. No record of the MDL as it was is kept, unlike the driver host's: the I/O manager frees an IRP's MDLs without the supplement's names, so that no record's lifetime could be told from the MDL, and a record outliving its MDL would restore another MDL's frames. `MmUnlockPages`, `MmUnmapLockedPages` and `IoFreeMdl` therefore stay the system's. The group's scoped default overrides for an adopted driver also carry `MmMapLockedPages` and `MmMapLockedPagesSpecifyCache`: each form calls the system's own mapper for the driver alone, maps a fresh kernel alias, and refuses with NULL a request whose frames a system large page covers or whose effective cache types would mix, and the map and unmap owner stays the native 2000 memory manager, whose own release unmaps the alias. `MmProtectMdlSystemAddress` remains option-only, outside the default overrides. No registration changes on the 98 family.

On the 98 family the override list stays empty, so none of these groups exists there (0039, section 3.6: no system name replaced).

### 4.5 Groups a system splits (question 503)

Where a system has some names of a group and lacks another, the absent one must work on the system's objects:

- `IoReleaseRemoveLockAndWaitEx` on Second Edition and Millennium Edition, which have the other three remove-lock names: the lock is made by the system's `IoInitializeRemoveLockEx`. The Millennium Edition's header declares the lock's fields (`Removed`, `IoCount`, `RemoveEvent`; 10199) but not the rule of its count, so a wait written over them rests on an inferred bias. Not supplied there by design, so guest readings of the supplemental remove-lock group are not owed on those two systems. Exact on 98 first edition, where the four are the supplement's.
- `PoSetSystemState` on Second Edition and Millennium Edition, which have `PoRegisterSystemState`: a momentary registration by the system's pair would serve, but the pair is outside the common import set because First Edition lacks it. Question 503 supplies no form of PoSetSystemState. Record 0042 describes the separate opt-in no-op.

### 4.6 Hard names (question 500)

- `CmRegisterCallback`, `CmUnRegisterCallback` on both: no exported routine of either system sees a registry operation, and a hook of the system's would patch a binary that is not this project's (`AGENTS.md`). A list never called is the partial form.
- `KeQueryRuntimeThread` on both: the times are the system's thread's, and no kit gives a query a driver may call (record 0040, section 4.5).
- The reserved mappings `MmAllocateMappingAddress`, `MmFreeMappingAddress`, `MmMapLockedPagesWithReservedMapping`, `MmUnmapReservedMapping` on both: no system of the four reserves address space for a later map. The approximation the driver host gives under its opt-in (record 0040, section 5.1, answer 1) is the partial form. On the 98 family the option's form is now record 0109's (section 6).
- `MmAllocatePagesForMdl` and `MmFreePagesFromMdl` on the 98 family: exact, record 0040, section 4.4's form, pages one at a time by `MmAllocateContiguousMemory` filtered by `MmGetPhysicalAddress` against the ranges of `kernel/wdmpages.h`, zeroed, the MDL the supplement's (its question 441).

### 4.7 Single names

- `ExSystemTimeToLocalTime`, `ExLocalTimeToSystemTime` on the 98 family (question 505): the bias would be the `ActiveTimeBias` value of the registry's `TimeZoneInformation` key, read by `ZwQueryValueKey`; but whether `NTKERN.VXD`'s system time is UTC or local, and whether these systems keep that value current, are guest facts owed. Not supplied until read.
- `ExVerifySuite` (question 506): on the 98 family FALSE, exact, no product suite existing there; on 2000 the `ProductSuite` value of the registry's `ProductOptions` key, read once by `WkW120Initialize` at PASSIVE_LEVEL (the stub calls it from `DriverEntry`), each string mapped to its `SUITE_TYPE` (XP `ntdef.h`, `inc/ddk/wxp/ntdef.h`, SHA-256 `777e3439f3e12008bd863d19586889b80dc32bf7b671a7a91efb5cf9f315a217`, 1507; the routine at XP `wdm.h`, 9049), the strings as 2000 writes them being an inference read in the guest readings.
- `MmMapLockedPagesSpecifyCache` on the 98 family (question 507): `MmCached` by the system's `MmMapLockedPages` (98 `WDM.H`, 6875), the form XP's `MmGetSystemAddressForMdlSafe` asks for (XP `wdm.h`, 9890 to 9898); another cache type answered NULL, which the contract allows when `BugCheckOnFailure` is FALSE (9707). With `BugCheckOnFailure` FALSE a failed map must answer NULL. The Millennium Edition's kit tells WDM 1.0 drivers to get that from `MmMapLockedPages` by setting the MDL's `MDL_MAPPING_CAN_FAIL` around the call and providing synchronization (`inc/win_me/wdm.h`, 7562 to 7564); the supplement does so: it sets the bit only where the caller's flags lack it and, after the call, clears that bit alone when it set it, keeping every flag the mapper changed (`MDL_MAPPED_TO_SYSTEM_VA` among them) and the bit when the caller had it; the MDL being the caller's, whose mapping by two threads at once is the caller's error as it is for `MmMapLockedPages`. That `NTKERN.VXD` honours the bit, answering NULL where it would otherwise fail the system, is not read: a guest reading owed (a map made to fail, the answer NULL and the bit put back as the caller had it). Partial on every cache type, the `MmCached` path included, until that reading is recorded.

### 4.8 The XP USBSTOR data import (question 511)

The XP DDK 5.1.2600.1106 x86 declaration of
`MmHighestUserAddress` is `extern NTKERNELAPI PVOID`
(`inc/ddk/wxp/ntddk.h`, lines 9290 to 9295,
SHA-256 `c33710ea20379bc2c57770b7bb8fb7fc924a2756eb1ee9624cb8fa8efebbdb86`).
Windows 2000 provides the data itself. The 98 family has no native
export at the sampled starts. Its application ceiling is the end
of the VMM private arena, `MAXPRIVATELADDR` at `0x7FFFFFFF`
(`inc/win_me/vmm.h`, line 3041, SHA-256
`e8864dda0ce651169ad706a468b470ae9c56a9ed59d50eacf0bbc4be15c0a17d`).
The ceiling is an address-space bound. It does not test whether an
individual user buffer is accessible or writable.

Initialize one resident, read-only pointer-sized variable in the
supplement to that value. Export its address as PE data and register the address
under `ntoskrnl.exe` only when the detector reports the native name
absent. Preserve Windows 2000's native binding and the 2000 stub's
existing binding sets. This is a supplemental import outside the XP
WDK routine inventory and recorded separately in
[the XP driver compatibility surface](../testing/wdm-120-surface/xp-driver-compat.csv).
Its detector follows the existing numbered detectors. As a default
binding in the kernel table it participates in the opted-in
completeness check. An unreadable detector or a missing binding keeps
the supplement from publishing its 1.20 level answer.

The host check reads the generated export declaration and the
linked export RVA to distinguish a data cell from a code thunk or
pointer-to-pointer. The registration test covers the native name present and absent.
The guest probe must bind and dereference the
import on all three systems and compare the result with
`GetSystemInfo`'s maximum application address. Compare the XP
USBSTOR bindings before and after registration. The USBD spelling
requires its own loader reading before adding a class-library table.

### 4.9 An additional USBD spelling on the 98 family (question 560)

The XP DDK 5.1.2600.1106 `inc/ddk/wdm/wxp/usbdlib.h` declares
`USBD_CreateConfigurationRequestEx` with two arguments at line 368
(SHA-256 `2d58daadb8f145dea56e2bfa1767cbf05b8e2420cd58c81dacd96b103e2bebbc`).
The two Windows 98 media libraries export its stdcall spelling
`_USBD_CreateConfigurationRequestEx@8`. Me and Windows 2000 export
the undecorated name in the Me media export table and the tracked
Windows 2000 `usbd.exp` catalogs. A single Second Edition emulator start with
the installed native library retained, a temporary supplemental
table and the data cell of section 4.8 bound both spellings and
mapped the unchanged XP USBSTOR image before CONFIGMG. The later
probe refused the undecorated name after the temporary table was
removed. See `docs/testing/wdm-120-xp-drivers.md`.

At the same `Device_Init`, after the kernel and HAL tables, ask
`_PELDR_GetModuleHandle` for the resident `usbd.sys`. Keep an
already resident undecorated binding. Otherwise acquire a native
module reference from `SYSTEM32\DRIVERS` or `SYSTEM`, in that
order. If the resident handle was known, accept only a reference
with that same handle and release a mismatched mapping before
trying the next path. Without a resident handle, a successful
`SYSTEM32\DRIVERS` mapping wins. Try `SYSTEM` only on mapping failure. Resolve both spellings
on the referenced module. If the undecorated spelling already
exists, leave it to the system and release the acquired reference.
In addition, require the normal single-import detector to report
the undecorated name absent through the loader's combined view
while the original module is retained. The test on Second Edition
confirmed that the two tables are both consulted. The supplement
keeps the native provider resident after adding the alias.

With the decorated target alone, register its address under the
undecorated name in an additional `usbd.sys` table. The native
decorated binding stays in the native table. A successful
registration retains the module reference for the rest of the boot,
as with the supplement's kernel tables. Its table token prevents
a repeat registration on re-entry. If registration fails, no
table is left and the acquired reference is released. If no native
module maps, the result is unknown and the VxD adds nothing that
boot. The Me native library depends on KS, so an early probe can
reach that case. When the native loader binds Me's class image
later, it can use the native undecorated export without help from
this VxD.

If the original resident native provider is positively identified,
its retained mapping has neither spelling, and the native import
probe also refuses the undecorated name, the effective
approximation option permits the existing
`USBD_CreateConfigurationRequestEx` in `kernel/usbd_legacy.c`.
The function is x86 stdcall and takes two pointer arguments, the
configuration descriptor and the caller's terminated interface
list. It returns a caller-freed URB from the system pool and fills
the associated interface pointers and default transfer sizes. The
VxD obtains and retains the mapping of the supplement that owns
this constructor and the native module on a successful addition.
It releases both references if it cannot bind or register the
entry. The case is separate from the XP WDK routine inventory and
the WDM level gate. The 2000 stub keeps its current rules.

The fake loader tests native priority, a mismatched mapping with
the resident image in the second path, decorated aliasing, path preference, an
unavailable native module with no table or retained reference,
both option states with both spellings absent, a repeated call
after successful registration, and failed registration releasing
both the native and any fallback-owner references. The existing
URB tests exercise caller release of the request. Read both
spellings and the full XP image on both Windows 98 editions with
native USBD retained and the table present, and Me before and
after its native USBD dependency becomes available. Read the USB
devnode start and file I/O separately.

The parser's spelling is added the same way. The XP DDK
`usbdlib.h` declares `USBD_ParseConfigurationDescriptorEx` with seven
arguments, and the expanded `usbd.sys` of 98 first edition and Second
Edition exports only `_USBD_ParseConfigurationDescriptorEx@28`; Me's exports
both spellings (testing record `avstream-step-6.md`, the three SHA-256
values there). An XP NDIS 5.1 miniport, Realtek's `rtux86xp.sys`, imports
both undecorated names. Each spelling is judged on its own: left to the
system, with no alias, when the resident or the referenced native module
has it or when its own class-library detector (`WKDUSBP.SYS` for the
parser, `WKDUSBD.SYS` for the constructor) binds; left out and logged on
any other detector answer; and aliased to its decorated native export when
the detector reports it absent.
Only the constructor has the approximation's fallback; a parser without
its decorated export is logged unavailable. The aliased names go into the
one `usbd.sys` table, in ascending order, so a failed registration adds
none of them. A supplement mapped for the fallback that lacks the
constructor's form is freed at once. The host test covers each spelling alone, both together, the
detectors binding and answering indeterminately, the missing decorated
parser with and without the option, and the failed registration of both
(`docs/testing/rtux-xp-gaps.md`).

## 5. What a driver importing a name not supplied sees

- **On the 98 family:** the name is in no table, so `VXDLDR` refuses the image with `PELDR_ERR_IMAGE_UNDEFINEDIMPORT` (`VXDLDR.H`, 272), as `WKPRBIMP.SYS` was refused in 0039's readings, and `NTKERN.VXD` fails the devnode's load as it does today for any missing name; the device shows the configuration manager's load failure. Nothing of the supplement's is involved, so the user documents say which names are not supplied and that a driver importing one does not load (0039, section 6).
- **On 2000:** the installer reads the target's import table against `native.csv` and refuses to adopt it, naming each name recorded `none` on 2000 (question 504); a target that reaches the stub anyway (a file replaced after the install) is refused by the binder at load, `DriverEntry` answering `STATUS_DRIVER_UNABLE_TO_LOAD` and the log naming module and name (0039, section 3.2).

## 6. The detector images (question 504)

Record 0039, section 3.6, finds a name absent by loading a small image that imports it alone: refused with `PELDR_ERR_IMAGE_UNDEFINEDIMPORT`, absent; bound, present.

- **How they are built:** one tiny PE per name of the VxD's lists, generated at build time by a script of the build's (`src/installer/mkdetect.py`, freestanding Python, no compiler or linker), from the same list the VxD's tables are generated from, so that the two cannot disagree. Each image: the MZ and PE headers and one section table entry in the first 512 bytes, one section of 512 bytes holding the import directory, the lookup and address tables, the hint and name and the module name (`ntoskrnl.exe` or `hal.dll`), a file alignment of 512 and a section alignment of 4096, no code, its entry point 0 (it is never run, and the VxD calls no entry), its subsystem and characteristics those of the probe's test images, which `VXDLDR` loaded (0039, section 2). Its name is `WKD` and a number of five digits, `.SYS`, an 8.3 name, the VxD's list carrying each number beside its name. The script's self-test parses each image it wrote back, by a reader of its own, and `make check` runs it.
- **Where:** `System\WKW120\` beside `WKW120.SYS`, written by the installer; the VxD loads each by `_PELDR_LoadModule` at `Device_Init` before any table of its own is registered, frees it, and records present or absent.
- **The size cost:** The initial list had 75 default names (74 under `ntoskrnl.exe`, one under `hal.dll`). Record 0042 added 50 option detectors. Sections 4.8 and 4.9 add one data detector and one class-library detector. The build now writes 127 files of 1024 bytes, or 508 KiB on a FAT32 volume with 4 KiB clusters. The VxD skips option detectors when the option is off and probes the class spelling only after a native provider maps. The detection time is owed to a guest reading.

## 7. The VxD's table list

Record 0039, section 3.5, with the entries this record fills:

- (`ntoskrnl.exe`, `WKW120.SYS`, `WkW120Initialize`, 74 names) and (`hal.dll`, `WKW120.SYS`, `WkW120Initialize`, 1 name, `KeFlushWriteBuffer`): the names supplied (`exact` or `partial`) on at least one of 98 FE, 98 SE and ME by `native.csv`, generated by the build from that file and the library's export list, which must hold each of them (a check of the build). Each entry carries its detector number and can carry a held flag. With the flag set, the VxD detects the name and skips registration. No name carries the flag after the question 502 readings.
- **Per system:** a name registered only where detected absent (0039, section 3.6); a name supplied on one 98-family system and recorded `none` on another (`IoReleaseRemoveLockAndWaitEx`, exact on 98 first edition only) carries, in the list, the systems it may be registered on, told apart by the detections of the names that distinguish them (on 98 first edition `IoAcquireRemoveLockEx` detected absent, on the others present), never by a version number.
- The 98-family XP additions include `DbgPrintEx` and `vDbgPrintEx` as exact default names. They have detectors after the earlier XP additions and do not enter the level gate. The forms use the component mask rules of the Windows 95 backend and the shared 512-byte XP debugger formatter. At PASSIVE_LEVEL, wide conversions use the common boot import `RtlUnicodeToMultiByteN`. The VxD supplies a private callback to VMM's `Out_Debug_String` (device 1, service C2h, string in ESI), the sink called by NTKERN's `DbgPrint`. This keeps a full line out of NTKERN's C-string formatter and gives the PE library no new system import. The default `_snprintf` replacement has its own final table and no detector (record 0042, section 4.2).
- `WkW120SetSystemLookup` (section 3) and the initializer are in no list.
- Record 0044's entry (`ndis.sys`, `WKN51L.SYS`) is as that record has it.

## 8. The stub on 2000

As record 0039, section 3.2, with these changes: the override list grows by the groups of section 4.4 (question 501); the stub calls `WkW120SetSystemLookup` with its own `MmGetSystemRoutineAddress` before `WkW120Initialize` (section 3); and the installer refuses a target importing a name recorded `none` on 2000 (section 5). Of the 52 names 2000 lacks, 24 are supplied exactly, 2 partially (`MmAdvanceMdl`, `RtlHashUnicodeString`) and 26 not. So on 2000 the supplement's `IoIsWdmVersionAvailable` keeps the system's answer, 1.10: record 0039, section 6, answers 1.20 only once every name of the level is exact on that system (question 508).

## 9. The counts

By `table`, the states of the pairs each system lacks, by kind:

| System | Absent | portable exact / partial / none | system-object exact / partial / none | hard exact / none | All exact / partial / none |
|---|---|---|---|---|---|
| 98 first edition | 125 | 56 / 5 / 0 | 10 / 2 / 43 | 2 / 7 | 68 / 7 / 50 |
| 98 Second Edition | 112 | 47 / 5 / 1 | 10 / 2 / 38 | 2 / 7 | 59 / 7 / 46 |
| Millennium Edition | 109 | 44 / 5 / 1 | 10 / 2 / 38 | 2 / 7 | 56 / 7 / 46 |
| 2000 (52 on RTM, SP1) | 52 | 18 / 1 / 0 | 6 / 1 / 19 | 0 / 7 | 24 / 2 / 26 |

No question 502 name remains held. The six names register on each 98-family system, including the partial `KeReadStateEvent` form in section 4.2. The question 503 split still applies.

What a driver gets, by the states of the names it imports from those the system lacks: a name recorded `none` is not registered or bound, so a driver importing one does not load (section 5). A name recorded `partial` binds, and the driver runs with that name's stated limit; that is binding, not exact execution. Exact execution, record 0039, section 6's rule, needs every name the driver imports present natively or supplied exactly. That partial names bind by default, each limit stated in the user documents, is this record's proposal (question 499 keeps `none` for the names whose partial form would answer something false); how the opt-in of question 508 widens it is designed apart.

The checks `table` makes, each failing the operation: a kinds row for every pair some system lacks and for no other; `-` exactly where the system has the name (2000: all four builds); a state of `exact`, `partial` or `none` elsewhere; a kind of the three; `Tree` `-` exactly where nothing is supplied; a why; every `Over` name in the 401-pair common catalog. The image generator separately checks supplied rows against the boot subset (section 3).

## 10. How it is tested

- **Host tests:** `native_surface.py`'s self-test (in `make check`): the table over a synthetic surface, catalogs and kinds, its counts, its CRLF output and a row's columns, and each check refusing an altered kinds table (a row missing, one too many, `-` where absent, a state where present, an `Over` name some system lacks or none has, a `Tree` with nothing supplied and none with a name supplied, a bad kind, a bad state, a row with a field too many from an unquoted comma), and `verify` refusing a state that differs and a row missing; `nativecheck`, `verify` over the tracked files. For the code: each routine of `WKW120.SYS` not already in the backends' suites, built for the host over a fake system giving the `Over` names: the S-list forms as calls of the system's `ExInterlocked` forms on one header; the work items with the device object's reference count; the completion context; the asynchronous report; `KeRemoveByKeyDeviceQueueIfBusy` busy and idle; `IoReuseIrp`'s initializer arguments, preserved allocation flags and requested status; `ZwDeleteValueKey`'s private handle, shared terminated name and size-independent presence query; `ExVerifySuite`'s strings; `MmMapLockedPagesSpecifyCache`'s cache types, its `MDL_MAPPING_CAN_FAIL` set for the call only where the caller lacks it and cleared after it only then, a successful map's `MDL_MAPPED_TO_SYSTEM_VA` kept, the bit kept where the caller had it, and a failed map answered NULL; the stub's groups over a fake 2000 (record 0040's host tests run on the supplement's forms, and an adopted driver's binding taking the group while another driver's does not); `WkW120SetSystemLookup` before and without the initializer.
- **Image checks:** `mkdetect.py`'s self-test; the VxD's lists against `native.csv` and the library's exports; `WKW120.SYS`'s imports against the generated allow list, and the generator's boot subset against the common catalog (sections 3 and 3.1). The allow-list check compares names in the linked image.
- **The VxD over a fake loader** (0039, section 8): the detections choosing the names registered, a synthetic flagged name detected and skipped during registration, `IoReleaseRemoveLockAndWaitEx` registered on a fake 98 first edition and not on a fake Second Edition.
- **Event state over a fake system**: both kinds with the observed Type value of 2, the zero-timeout wait arguments, one immediate set after success, and no set after timeout.
- **Guest readings still owed:** on each 98-family system, a failed map by `MmMapLockedPagesSpecifyCache` answered NULL (question 507), the facts of question 505, the detectors' time at a start, a driver importing a name recorded `none` refused by `VXDLDR`; on 2000, the `ProductSuite` strings, an adopted driver's interrupt, packet start, error log and MDL groups, and an install refused for a name recorded `none`.

## 11. Questions

- **497: one image** (section 3; record 0039, question 423). (a) One `WKW120.SYS` for the four systems, its import set the common set, the 2000 lookup pointer given by `WkW120SetSystemLookup`; (b) two images, one per family. **Recommended: (a)**: the table finds one import set and one ABI serving the four, the condition question 423 put, and the one difference is a pointer the stub can give.
- **498: the system's names outside the common set** (section 3). (a) None: the supplement imports the common set, its `MmGetSystemRoutineAddress` on the 98 family answering NULL for any other system name, partial; (b) also a table of the listed names the running system has, their addresses read by the VxD from each detector's bound import table before it is freed and given to the supplement through a private export, so that the lookup answers the common imports, the listed names detected present and, with the two lookup-only detectors below, the power-state pair detected present, and `PoSetSystemState` can be supplied on Second Edition and Millennium Edition. (b) gives the listed names only, the supplied ones of section 7; `PoSetSystemState` under (b) needs, besides, detectors of `PoRegisterSystemState` and `PoUnregisterSystemState` that are lookup-only, never registered, with the image count and tests grown by two. **Recommended: (a) now, (b) recorded for the step after the VxD's readings**: (b) reads only an image of this project's own, by the PE format, but adds a second private call and a table to the VxD's contract that record 0044 shares, which this record should not change before the VxD is read.
- **499: names over the system's objects** (section 4.3). (a) Not supplied where the system lacks them, the reason recorded per name, a driver importing one refused (section 5); (b) the partial forms named in section 4.3, each supplied with its limit stated. **Recommended: (a)**, record 0039's question 424: each partial form answers something false (a wait that should not wait, a region that does not stop APCs, no block where a block exists, a callback list never called).
- **500: the hard names** (section 4.6). (a) The registry callbacks, `KeQueryRuntimeThread` and the reserved mappings not supplied on either family, the pages for an MDL exact on the 98 family; (b) the reserved mappings approximated under an option, as the driver host's (record 0040, section 5.1). **Recommended: (a)**: an option for these systems would be the maintainers' to give, as it was for NT 3.1 to 4.0; it can be asked when a driver is found that needs the names.
- **501: groups bound by the stub on 2000** (section 4.4). (a) The stub's override list widened by the interrupt, packet start, error log and MDL groups, each the supplement's form over the system's own names, for the adopted driver only; (b) the list as record 0039 has it, and the six names the groups serve not supplied on 2000. **Recommended: (a)**: documented parameters and kit-declared structures only, record 0040's host designs, and the system's other drivers keep the system's names.
- **502: names over a field the kit declares** (section 4.2). (a) Built, but registered or bound only after a guest reading shows the system keeps the field as the kit has it, each held by a flag in the VxD's list until its reading is recorded; (b) registered at once on the kit's declaration alone; (c) not supplied. **Recommended: (a)**: the field is the kit's, so 0039's rule is kept, but the system's use of it is a fact owed, and a name is registered once its answer is known exact.
  For `KeReadStateEvent`, the maintainers decided (maintainers: "WKW120 supplies KeReadStateEvent on Windows 98 FE, 98 SE and Me using documented calls only. It must NOT read event+8 or any undocumented layout."). Section 4.2 records the approved implementation and the pending guest readings. The recommended option still applies to the other five names.
  The r4 readings ruled out using the kit's Type field for event state.
  Section 4.2 specifies the set after every successful poll.
  The named-event readings under `\BaseNamedObjects` got
  STATUS_OBJECT_PATH_NOT_FOUND from native ZwCreateEvent on all three
  systems. NTKERN's namespace lacks that directory. The revised probes
  use two absolute names directly under the object root, with creation,
  reopen and wait observations owed. To account for the registry
  behavior in section 4.2, the revised probe gives each delete call
  its own handle and keeps a separate handle for queries and cleanup.
- **503: groups a system splits** (section 4.5). (a) The absent member not supplied where its partners are the system's; (b) the whole group registered where one member is absent, replacing the system's members; (c) the absent member written over the lock's declared fields with its count rule inferred. **Recommended: (a)**: (b) replaces system names, against record 0039, section 3.6, and (c) rests on a rule no kit gives.
- **504: detectors and refusals** (sections 5, 6). (a) One generated PE of 1024 bytes per listed name, installed in `System\WKW120\`, and on 2000 an install refused for a target importing a name recorded `none`; (b) one image of every name loaded by `_PELDR_LoadModule2`, not read; (c) detector images written by the VxD at run time into a temporary file. **Recommended: (a)**: the design 0039 took, generated with the lists so that they cannot disagree, its cost 75 small files; the refusal at install tells the user before a start fails.
- **505: the time conversions on the 98 family** (section 4.7). (a) Not supplied until a guest reading shows what `NTKERN.VXD`'s system time is and that `ActiveTimeBias` is kept current; then exact over the registry; (b) supplied now, the system time taken as UTC. **Recommended: (a)**: (b) would be wrong by the bias if the system time is local, as the CMOS clock of these systems is.
- **506: `ExVerifySuite`** (section 4.7). (a) FALSE on the 98 family; on 2000 the `ProductSuite` strings read at initialization; (b) FALSE on both. **Recommended: (a)**: a 2000 server with Terminal Services or the DataCenter suite would be told FALSE by (b).
- **507: `MmMapLockedPagesSpecifyCache` on the 98 family** (section 4.7). (a) Partial: `MmCached` by `MmMapLockedPages` with `MDL_MAPPING_CAN_FAIL` set around the call as the Millennium Edition's kit describes, another type NULL, the NULL on a failed map owed to a guest reading; (b) not supplied. **Recommended: (a)**: every driver built for XP that maps an MDL by `MmGetSystemAddressForMdlSafe` asks for `MmCached`; the other types are refused with an answer the contract allows, and the failure case is stated as unread.
- **508: the level on 2000** (section 8). (a) The supplement's `IoIsWdmVersionAvailable` keeping the system's 1.10 while any of the 52 names is not exact, as record 0039, section 6, has it; (b) 1.20 under a user option, as the maintainers decided for NT 3.1 to 4.0 (record 0040, section 5.1). **Recommended: (a)**, the rule of record 0006; (b) is the maintainers' to take, and is asked of them. **Answered** (the maintainers' answer, given to the lane through main): (b), widened to all four systems. By default each reports its own level: Windows 98 and 98 Second Edition 1.0, Millennium Edition 1.05, Windows 2000 1.10. Opting in supplies the partial and approximate names and reports 1.20, and the option's text says they are approximate. The approximations of the names this record does not supply, and the opt-in's form on the 98 family, are still to be designed. On the 98 family the opt-in needs the supplement's `IoIsWdmVersionAvailable` registered over the system's, which the probe shows a later table can do (record 0039, section 2). Record 0039, section 6, keeps the system's answer only by default.

- **509: common imports at boot** (section 3.1). (a) Exclude the four native WMI forwarders from the supplement's boot imports and keep registration at `Device_Init`; (b) defer registration until the full import set binds. **Recommended: (a)** because boot devnodes can need the exports before CONFIGMG initializes. **Decided** under the maintainers' standing instruction: (a); delegated.

- **510: one import address table per module** (section 3.2). (a) Link the supplement with the generated import libraries alone and alias the C declarations to the same slots; (b) keep the second provider of import-library symbols. **Recommended: (a)** because the loader must bind every slot the initializer and the supplement can call. **Decided** under the maintainers' standing instruction: (a); delegated.

- **511: XP USBSTOR data import** (section 4.8). (a) Supply the 98-family private application address ceiling as a data cell when the native name is absent; (b) use the XP value on every host; (c) omit the import. **Recommended: (a)** because the ceiling describes the running system and a caller imports the address of the cell. **Decided** under the maintainers' standing instruction: (a); delegated.

- **560: USBD spelling on the 98 family** (section 4.9). (a) Add the undecorated name beside an installed native provider only if that name is absent, using its decorated address or the opt-in URB builder if neither spelling exists; (b) register the approximation at once without checking the library; (c) change the system file. **Recommended: (a)** because it preserves the system's class library and existing names and keeps the target resident. **Decided** under the maintainers' standing instruction: (a); delegated.
