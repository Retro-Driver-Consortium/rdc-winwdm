# 0005 - The WDM 1.10 import surface on both backends

Copyright (c) 2026 Retro Driver Consortium. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Agreed under the maintainers' blanket decision once an independent review agrees it (`AGENTS.md`, "How work is done"; roadmap question 11). Its choices were taken by the recommended option and are recorded as delegated (section 6), not as the maintainers' picks.

## 1. What this record is

Roadmap task 1.4, in part: WDM 1.10 on every host, its surface written down from a named source, each backend's coverage of it, and a first closing of the gaps (tasks 1.2 and 1.3 at that level). It covers the driver host on NT 3.1 to 4.0 and the VMM backend's second stage, read on Windows 95. Windows 3.0, 3.1 and Windows for Workgroups 3.11 have no client for the loader yet (roadmap task 2.2): they link the same services, and nothing is read on them here.

A name supplied is not a level implemented. Section 3.6 says what is left on each backend, by name and by behaviour. The version each backend answers does not change: 1.10 on NT (maintainers: "Report 1.10 (Recommended)"), 1.0 on the VMM backend (maintainers: "keep IoIsWdmVersionAvailable answering 1.0").

## 2. What it rests on

- **The surface's source:** `wdm.lib`, the import library a WDM driver links with, from the kit of each level. The names it imports from `NTOSKRNL.EXE` and `HAL.DLL` are the names a driver of that level can import; nothing is parsed from a header. `src/qa/wdm_level_surface.py` reads them.
  - **WDM 1.10:** the Windows 2000 DDK (5.00.2195), `libfre/i386/wdm.lib`: 354 names. Its `wdm.h` gives `WDM_MAJORVERSION` 1 and `WDM_MINORVERSION` 10h.
  - **The floor's nearest kit:** the Windows 98 Second Edition DDK's free `WDM.LIB`: 336 names, 333 of them in the 1.10 library. It is the kit at hand, not Windows 98 first edition's; roadmap task 1.1 stays open for that.
  - Each file with its SHA-256 in `docs/references/README.md`.
- **What 1.10 adds to that floor,** 21 names: `ExCreateCallback`, `ExNotifyCallback`, `ExRegisterCallback`, `ExUnregisterCallback`, `IoAcquireRemoveLockEx`, `IoAllocateWorkItem`, `IoCreateNotificationEvent`, `IoFreeWorkItem`, `IoInitializeRemoveLockEx`, `IoQueueWorkItem`, `IoReleaseRemoveLockAndWaitEx`, `IoReleaseRemoveLockEx`, `KeEnterCriticalRegion`, `KeLeaveCriticalRegion`, `Mm64BitPhysicalAddress`, `MmGetSystemRoutineAddress`, `MmMapLockedPagesSpecifyCache`, `RtlFillMemory`, `RtlMoveMemory`, `RtlxUnicodeStringToAnsiSize`, `RtlZeroMemory`. (Three names of the floor's library are not in it: `Mm64BitPhysicalAddresses`, `PoCancelDeviceNotify`, `PoRegisterDeviceNotify`.)
- **The systems' exports:** the `NTOSKRNL.EXE` and `HAL.DLL` of NT 3.1, 3.5, 3.51 and 4.0, the files `docs/testing/wdmhost-bus-drivers.md`, section 3, names.
- **Calling forms** from the Windows 2000 DDK's `wdm.h`, named in `docs/references/README.md`. Facts are taken; nothing is copied or tracked.
- **Records 0003 and 0004,** whose services these join.

**As found,** by name, before this record: the VMM backend supplied 182 of the 354; the driver host resolved all but 19 on NT 4.0, 39 on 3.51, 41 on 3.5 and 72 on 3.1 (from `docs/testing/wdm-110-surface.md`, section 2).

## 3. The design

### 3.1 The shape

```
  kernel/wdmrtl.c   portable run time: strings, formats, numbers, sorting,
                    interlocked, 64-bit arithmetic, time, GUIDs
  kernel/wdmsvc.c   services with one answer on both backends: WMI, timer
                    resolution, paging, power information
        |                                   |
  kernel/vxd_wdm.c (VMM backend)      host/hwdm.c (driver host, NT)
```

The two shared files export tables of names and addresses (`WK_RTL_EXPORT`), which the VMM loader searches after stage 2's tables and before stage 1's, and the host searches after the kernel's and HAL's exports and its own fallback tables. A system's own routine is therefore taken first on NT, but for the formats (section 3.2) and the critical region (section 3.5). `wdmrtl.c` has types of its own and no header but its own, so that one text builds for the VxD, for the NT image and for the host test.

### 3.2 The portable run time

92 names. What is not obvious:

- **Interlocked:** interrupts masked and, on NT, bit 0 of the caller's spin lock, which is what NT's multiprocessor kernels use it for, so that these share a lock with the kernel's own routines. The VMM has one processor and its spin locks are the IRQL: there masking is the whole lock.
- **Characters:** conversions between narrow and wide know ASCII only, the registry boundary's rule (`src/kernel/vxd_reg.c`): -1 for another character, or `?` inside a formatted text. Case folding in the C run time's names is ASCII; `towupper` and `towlower` fold Latin-1 too.
- **Formats:** one formatter for narrow and wide, with the flags, widths, precisions and sizes (`h`, `l`, `w`, `L`, `I32`, `I64`) a kernel driver prints with, `%Z` and `%wZ`, and no floating point. `_snprintf` and its kin end a text by Microsoft's rule: no terminator when it fills the buffer exactly, -1 when it does not fit. The host's formatter before this record ignored the `-`, `#`, `+` and space flags, the precision and the width of a text, and ended texts by another rule (read on NT 3.1, `docs/testing/wdm-110-surface.md`, section 4.1); it is removed. The kernels of NT 3.1 to 3.51 format without `I64` (read on 3.51, section 4.2 there), so on those the host takes this formatter before the kernel's, for the seven names.
- **`rand`** is the generator of Microsoft's run time, so that a seed gives the sequence a driver's author saw; `qsort` is a heap sort, without recursion, for a kernel stack.

### 3.3 The shared services

- **WMI:** nothing on these systems collects data. `IoWMIAllocateInstanceIds` gives numbers per GUID and never twice; `IoWMISuggestInstanceName` gives the device's description, the link, or both joined by `_`; `IoWMIWriteEvent` fails, which leaves the event the caller's.
- **`KeSaveFloatingPointState` refuses** (`STATUS_ILLEGAL_FLOAT_CONTEXT`) on the VMM backend and on NT 3.1 to 3.51; NT 4.0 exports its own. A driver must look at the answer (question 43).
- **`ExSetTimerResolution`** answers the clock's period and changes nothing.
- **Paging:** a hosted image is never paged: the sections lock and unlock at no cost, `MmPageEntireDriver` gives back its argument (the host's, as found, gave none).
- **Power:** no system sleep: `PoRegisterSystemState` gives a handle, `PoSetSystemState` does nothing, `ZwPowerInformation` answers `STATUS_NOT_IMPLEMENTED`.
- **`Mm64BitPhysicalAddress`** is FALSE: addresses above 4 GB are not used.

### 3.4 The VMM backend

`src/kernel/vxd_wdm.c`, over stage 2's scheduler, objects and I/O manager:

- **Remove locks** wait on the scheduler's events. Until now a hosted image took stage 1's, whose wait is on a VMM semaphore: a hosted thread that waited for the last reference would have held the dispatch pass that runs the thread holding it.
- **Device queues and StartIo:** queues in arrival and key order; `IoStartPacket` with a cancel routine, called at once when the IRP was cancelled before it was queued. The cancel spin lock is DISPATCH_LEVEL, as in the I/O manager. A device object's own queue is made zeroed with it; a zeroed list head is taken as empty.
- **I/O timers:** one system timer of one second while any device's runs. The entry holds a reference to its device; a deleted device's routine is never called again and its entry goes at the next look.
- **Share access, lookaside lists** (the non-paged list's fields as the DDK's inlines use them, a depth of 4 unless asked), **error log entries** (a line on the debug port).
- **`IoCreateNotificationEvent`:** a name of stage 2's, shared between hosted drivers; no Win32 program of Windows 95 reaches it. The event lives while a handle is open.
- **`KeQueryPerformanceCounter`:** the scheduler's clock, 10 MHz by name and 1 ms by step.
- **Critical regions** are nothing (no APC reaches a hosted thread); `ExGetPreviousMode` is `KernelMode`; `MmProbeAndLockProcessPages` is `MmProbeAndLockPages`, every process sharing the system's addresses; `MmGetSystemRoutineAddress` is the loader's own lookup; `RtlDeleteRegistryValue` joins the registry module.

### 3.5 The driver host

`src/host/hwdm.c`, used where the kernel does not export the name:

- **Remove locks:** `src/kernel/remove_lock.c`, the SDK's, under the names drivers import. No NT release of the scope has them, so until now a driver that used them was refused by a host that answers 1.10.
- **Critical regions on NT 3.1,** which exports `KeLeaveCriticalRegion` and not its other half: both halves are the host's and do nothing, so that they stay a pair. A thread may then be suspended inside the region.
- **`ExGetPreviousMode`** (NT 3.1 to 3.51): `KernelMode` in the system process, else `UserMode`, so that a driver which probes users' buffers probes (question 42).
- **`KeQueryPriorityThread`** (no release exports it): `KeSetPriorityThread`'s answer, set and set back at DISPATCH_LEVEL.
- **`RtlRaiseException`:** `ExRaiseException` on 3.51, before it `ExRaiseStatus` with the record's code alone.
- **`MmProbeAndLockProcessPages`:** the current process's pages; another process's raise `STATUS_NOT_SUPPORTED`, since a probe that raises while attached would leave the thread attached.
- **`IoOpenDeviceInterfaceRegistryKey`:** a `Device Parameters` key under the interface's entry in the host's key.
- **`ExEventObjectType`, `ExSemaphoreObjectType`** where not exported: a type of NULL, which the system's `ObReferenceObjectByHandle` does not check. `IoCreateNotificationEvent` uses it, and on NT 3.1, which has no `ZwCreateEvent`, `NtCreateEvent`.

### 3.6 What is left

**By name, the driver host:** nothing; every name of the 1.10 library resolves on the four releases.

**By name, the VMM backend:** 23, all names of the floor too, in six groups, each its own work; the loader refuses an image that imports one:

| Group | Names |
|---|---|
| Structured exceptions | `ExRaiseStatus`, `RtlRaiseException`, `RtlUnwind`, `ProbeForRead`, `ProbeForWrite`: a hosted image's handlers need the VMM's fault path |
| Files | `IoCreateFile`, `ZwCreateFile`, `ZwReadFile`, `ZwWriteFile`, `ZwQueryInformationFile` |
| Device interfaces and notification | `IoGetDeviceInterfaces`, `IoGetDeviceInterfaceAlias`, `IoOpenDeviceInterfaceRegistryKey`, `IoRegisterPlugPlayNotification`, `IoUnregisterPlugPlayNotification` |
| Sections | `ZwOpenSection`, `ZwMapViewOfSection`, `ZwUnmapViewOfSection` |
| Registry and directories | `ZwQueryKey`, `ZwDeleteKey`, `ZwCreateDirectoryObject`, `ZwMakeTemporaryObject` |
| DMA | `IoAllocateAdapterChannel`: `wdm.h` of 1.10 has it inline over the adapter's operations, which stage 2 supplies |

**By behaviour, not measured here:** what the names already supplied before this record do against 1.10's documentation (target device and hardware profile notifications on NT, idle detection and device power on both, and others); the answers section 3.3 refuses; `IoIsWdmVersionAvailable` on the VMM backend.

## 4. What changes, what stays

New: `src/kernel/wdmrtl.c`, `wdmrtl.h`, `wdmsvc.c`, `wdmsvc.h`, `vxd_wdm.c`, `src/host/hwdm.c`, and the tests of section 5. Changed: the loader's and the host's lookup order's tail, `vxd_mem.c` and `vxd_reg.c` by one service each, `hkernel2.c` and `hpnp.c` as section 3.5 says, `hkernel.c` losing its formatter. A name an image resolved before resolves to the same routine, but for the formats on NT 3.1 to 3.51, the VMM backend's remove locks, and the critical region on NT 3.1. The images' versions, names and reported levels stay.

## 5. How it is tested

- **Host tests** (`make check`): `wdmrtl_test` (the portable run time), `vmm_wdm_test` (sections 3.3 and 3.4 over the real scheduler, objects and I/O manager), `vmm_reg_test` (the registry service), and the surface tool's self-test.
- **Names:** `wdm_level_surface.py cover` for the VMM backend, `host_resolve.py` for the host on each NT release.
- **Guests, on QEMU:** `WKW110.SYS`, a driver that imports all 354 names and calls a selection through its own import table, under the host on NT 3.1, 3.5, 3.51 and 4.0, with the host's own self-test; on Windows 95 the same driver, which stage 2 must refuse naming the 23, and `WKW110V.SYS`, the same checks with the names stage 2 supplies.

The record is `docs/testing/wdm-110-surface.md`.

## 6. Questions

Each is also a numbered question of `docs/roadmap.md`; taken as recommended, delegated.

- **42:** `ExGetPreviousMode` on NT 3.1 to 3.51.
- **43:** `KeSaveFloatingPointState` where it is refused.
