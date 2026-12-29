# 0022 - The WDM 1.0 surface, and each backend's coverage of it

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' decision on proposed design records (roadmap question 11), on the source selection in the maintainers' answer to question 121 (maintainers: "FE NTKERN + SE DDK (Recommended)") and the independent review's agreement. Question 122 is decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 6), not as the maintainers' pick.

## 1. What this record is

Roadmap tasks 1.1 and 1.2: the WDM 1.0 surface, written down from named sources (sections 2 and 3), and each backend's coverage of it (section 4). Nothing here changes behaviour. The record says which names make up the floor that a release must complete (`AGENTS.md`, "Purpose": "WDM 1.0 is the floor a release must complete"), and where the list of those names is kept.

Design record 0005 did the same for WDM 1.10, from the Windows 2000 DDK's `wdm.lib`. For the floor it could use only "the floor's nearest kit": the Windows 98 DDK's `WDM.LIB`, which this repository records as the Second Edition DDK. It left task 1.1 open for Windows 98 first edition's own names. This record reads them.

## 2. What it rests on

- **The sources, as the maintainers answered question 121** (maintainers: "FE NTKERN + SE DDK (Recommended)"): the option put to them was the exports from Windows 98 first edition's `NTKERN.VXD` in the installed first-edition guest, the header from the DDK at hand, the gap stated. Reading `NTKERN.VXD` from the first edition's retail CD, of the same release as that guest (below), was settled within that answer, not quoted from it.
- **Windows 98 first edition's files.** They are read from the CAB set in `win98\` of the first edition's retail CD, `win98fe-retail.iso` (SHA-256 `d8cc13d94cc749bb2ea55df9e612c4fa989cc132b9873293f498760c8ddbc69b`). Each file is named with its SHA-256 in `docs/references/README.md`, "The WDM 1.0 surface":
  - `NTKERN.VXD`, version 4.10.0.1998;
  - the five other VxDs that register names for WDM drivers on that edition: `VMM32.VXD` (its module `VMM`), `VTD.VXD`, `VWIN32.VXD`, `VXDLDR.VXD` and `VMCPD.VXD`.

  The installed first-edition guest the maintainers named, read only, holds no loose `NTKERN.VXD`. Setup packs it into `WINDOWS\SYSTEM\VMM32.VXD`, a compressed (W4) container, which is not unpacked here. That guest's `WINDOWS\SYSTEM\VMM32\IOS.VXD` and `IFSMGR.VXD` have the same SHA-256 as the files of those names in the CD's CAB set (`docs/testing/wdm-10-surface.md`, section 2). This ties the CAB set to the guest's build. That its packed `NTKERN.VXD` is byte for byte the CAB set's is not read.
- **The kit.** `win98ddk.exe`, 26,377,712 bytes: the kit `docs/references/README.md` records as the Windows 98 Second Edition DDK, with the same size. Its `BUILD.TXT` says "This DDK Release is synched to Windows98 Build bld1998.6", and its cabinet members are dated after Windows 98 first edition's release. Its `wdm.h` defines `WDM_MAJORVERSION` 0x01 and `WDM_MINORVERSION` 0x00, WDM 1.0. Its free `WDM.LIB` is the library record 0005 read: 336 names imported from `NTOSKRNL.EXE` and `HAL.DLL`.
- **The gap.** No DDK of Windows 98 first edition's own release is held, and none was read. The kit above is the one at hand. It is later than that edition, and section 3.2 shows that its library holds names the edition does not give.
- **The imported tree's inventory,** read first, as task 1.1 asks: `src/qa/wdm_coverage.py` and its evidence `src/qa/evidence/wdm-surface.csv` and `wdm-classification.csv`. They read the WDK 10.0.28000.2526 package's `wdm.h` (WDM 6.0) against Microsoft's documentation pages: 1046 pages, one row each. Of the 320 names of section 3, 226 have a page there; the other 94 (the C run-time names, the `Exf`, `Kf` and `Iof` forms, the exported data such as `KeTickCount`, `_snprintf` and others) have none. The inventory measures a WDM 6.0 page list, not an import library, so it is not the floor. It is kept as found.

## 3. The surface

### 3.1 How the names are read

On Windows 98, a WDM driver's imports of `ntoskrnl.exe` and `hal.dll` are not resolved against a PE file. The release has no PE file of either name. VxDs register export tables with `VXDLDR`'s PE loader instead, by `_PELDR_AddExportTable`: VxD service 0Ch of device 27h, `VXDLDR`. The service takes nine arguments: the table's handle, the module name, the counts of functions and of names, the ordinal base, the name, ordinal and address arrays, and a list.

`src/qa/vxd_export_tables.py` (new, written for this record) reads each call of that service in a VxD file or in each module of a W3 container. In every call read, the nine arguments are pushed as immediates (`push imm32` or `push imm8`, sign-extended). Read backwards, an operand byte can look like an opcode, so every way of reading nine pushes is tried; the one taken is the one whose five pointers carry fixups and whose three numbers do not, and a call with no such reading, or two, is reported unread. The reader applies the file's own 32-bit fixups, so each pushed pointer names its object, and it reads the module name and the name array. Nothing is run, and nothing of the files is tracked. The page map of an LE object gives each page's number. In `VMM32.VXD`'s module that number, not the logical order, indexes both the data page and the page's fixups: read in logical order, the module's calls came out wrong.

Two cross-checks on this reading are recorded in `docs/testing/wdm-10-surface.md`, section 2:

- the counts of the Windows 98 Second Edition CD's files, read the same way;
- the counts rdc-usb-windows' own reading of both editions' files gives.

### 3.2 What the first edition registers, and what the kit links

| File | Registers under |
|---|---|
| `NTKERN.VXD` 4.10.0.1998 | `ntoskrnl.exe` 346; `ntpnp.sys` 15; `ntoskrnl.exe` 15 more (the same 15 names); `hal.dll` 33 |
| `VMM32.VXD`, module `VMM` | `ntoskrnl.exe` 9; `hal.dll` 4 |
| `VTD.VXD` | `ntoskrnl.exe` 4; `hal.dll` 1 |
| `VWIN32.VXD` | `ntoskrnl.exe` 6 |
| `VXDLDR.VXD` | `ntoskrnl.exe` 4 |
| `VMCPD.VXD` | `ntoskrnl.exe` 2 |

Under `ntoskrnl.exe` and `hal.dll`, the two modules a driver linked with `wdm.lib` imports from, that is 424 names. `ntpnp.sys` is not a module `wdm.lib` names.

The kit's `WDM.LIB` imports 336 names from those two modules. 320 are in both lists. That leaves two remainders:

- **In the kit's library, not registered by the first edition (16):** `_purecall`, `ExInterlockedAddLargeInteger`, `IoRequestDeviceEject`, `KeAcquireSpinLockAtDpcLevel`, `KeFlushWriteBuffer` (`hal.dll`), `KeQueryPriorityThread`, `KeReleaseSpinLockFromDpcLevel`, `Mm64BitPhysicalAddresses`, `PoCancelDeviceNotify`, `PoRegisterDeviceNotify`, `PoRegisterSystemState`, `PoSetSystemState`, `PoUnregisterSystemState`, `RtlUlongByteSwap`, `RtlUlonglongByteSwap`, `RtlUshortByteSwap`. The first edition's loader resolves an import only through these tables (section 3.1). So, by name, a driver that imports one of these does not load on the first edition. Nine of them are not registered by the Second Edition either (`docs/testing/wdm-10-surface.md`, section 2).
- **Registered by the first edition, not in the kit's library (104):** names the edition's VxDs give that a driver linked with the kit does not import through `wdm.lib`. Among them are the compiler helpers (`_alldiv` and its kin, `_except_handler3`), the resources (`ExAcquireResourceExclusiveLite` and its kin), the older HAL calls (`HalGetAdapter`, `HalGetBusData`, `HalTranslateBusAddress`), the event names of the `Zw` set, and `Nt` names of the system's own.

### 3.3 The floor

**The WDM 1.0 surface is the 320 names that are both imported by the kit's `wdm.lib` and registered by Windows 98 first edition: 299 under `ntoskrnl.exe`, 21 under `hal.dll` (question 122).** These are the names a driver built with the WDM 1.0 kit may import and still load on the edition that defined the level. The list is `docs/testing/wdm-10-surface/surface.csv`. It has one row for each of the 440 names in either list, with the module, whether the kit's library has the name, whether the kit's `wdm.h` spells it, and which file registers it. A row is in the floor when its third and fifth columns are both filled.

The kit's `wdm.h` spells 251 of the 320. The other 69 are the C run-time names, the formats, `Exfi386InterlockedExchangeUlong`, `IoRegisterShutdownNotification`, `NtClose`, `RtlRaiseException`, `RtlUnwind` and `ZwPowerInformation`. The library imports them, but that header declares none of them under its own name. Calling forms come from the header where it has them, as record 0005 takes them from the Windows 2000 DDK's.

The two remainders of section 3.2 are not in the floor. The 16 names only in the kit are WDM 1.10's where 1.10 has them (record 0005 measures them there). The 104 names only in the first edition are not imported by the 1.0 kit's `wdm.lib`; a later kit's may import some of them (`RtlxUnicodeStringToAnsiSize` and `Mm64BitPhysicalAddress` are among the names record 0005 counts as WDM 1.10's additions).

## 4. Each backend's coverage (task 1.2)

### 4.1 How it is measured

By name first. `python3 qa/vxd_export_tables.py cover` reads the floor of section 3 and writes `docs/testing/wdm-10-surface/coverage.csv`, one row per name, with two kinds of column:

- whether `WINWDM.386`'s second stage supplies the name: its export tables in `src/kernel`, read as `wdm_level_surface.py` reads them for record 0005;
- where `WDMHOST.SYS` finds it on each NT release: the system's own `NTOSKRNL.EXE` and `HAL.DLL`, or the host's tables, in `src/qa/host_resolve.py`'s order.

A name supplied is not a service complete. Behaviour is taken from what the records and the code say of each name: records 0005, 0007, 0008 and 0009, and the routines in `src/kernel/wdmsvc.c`, `vxd_hio.c` and `src/host/hkernel.c`. No new reading of behaviour is taken here.

The four classes, as the task names them:

- **implemented:** the name is supplied, and nothing recorded says it falls short;
- **in part:** supplied, but a record or the code says what is missing;
- **not implemented:** not supplied, or supplied but unable to work on that system;
- **not possible on that system:** a record shows it cannot be supplied there.

The NT kernel image `WINWDM.SYS` is not measured. It serves the SDK's source interface, `Wk` names that a driver is built against. It does not take in unchanged binaries, which this surface concerns.

### 4.2 By name

| Backend, system | Supplied | Of them from the backend itself | Not supplied |
|---|---|---|---|
| VMM backend, Windows 95 | 320 | all | none |
| VMM backend, Windows 3.0, 3.1, Windows for Workgroups 3.11 | 320, the same image (record 0009, section 3.1) | all | none |
| Driver host, NT 3.1 | 320 | 182 from the host, the rest the system's | none |
| Driver host, NT 3.5 | 320 | 131 | none |
| Driver host, NT 3.51 | 320 | 127 | none |
| Driver host, NT 4.0 | 320 | 76 | none |

Measured again with the source of the 1.7 branch, as section 4.1 says (`docs/testing/wdm-10-surface.md`, section 5, gives the command): `floor 320: WINWDM.386 stage 2 320; WDMHOST.SYS nt31 320 (host 182), nt35 320 (host 131), nt351 320 (host 127), nt40 320 (host 76)`. The host gives more names than at first because it now links its own copy of names the kernel exports where the kernel's does not serve a hosted image (the section locks, the FSD request builders, the error log among them). When this section was first written the VMM backend supplied 315: the five structured-exception names (`ExRaiseStatus`, `ProbeForRead`, `ProbeForWrite`, `RtlRaiseException`, `RtlUnwind`) were not supplied, and record 0007 stopped at its load check. Its later steps were since taken: the five names are `WkSehExports` (`src/kernel/vxd_sehx.c`), dispatched by `src/kernel/wkseh_disp.c` over the hosted thread's own chain, and were read on Windows 95 OSR2.1 in QEMU, with the VMM's own faults and the narrowed check (`docs/testing/vmm-seh-load-check.md`, sections 9 to 11). The WDM 1.10 library's 354 names are supplied on both backends as well (record 0005, section 3.6).

These counts are of the names in the backends' export tables. When the 1.7 branch began, the Windows 95 loader refused five of them before it searched those tables (`win95RefusedImport` and the floating-point pair in `WkLoaderLookup`, `src/kernel/vxd_loader.c`), so that an image importing one did not start there: `MmPageEntireDriver` and `MmResetDriverPaging`, which design record 0187 now serves, `KeSaveFloatingPointState` and `KeRestoreFloatingPointState`, which record 0184 serves at `DISPATCH_LEVEL`, and `RtlAssert`, which design record 0178, section 4.1, now serves (`src/qa/vmm_95ke_test.py` and `src/qa/infconv_test.c` hold that it is). The level the VMM backend reports by default stays Windows 98's 1.0 (`WK_WDM_IMPLEMENTED`, `src/kernel/vxd_host.h`); the user's opt-in levels of records 0042 and 0083 are reported only where they are set.

### 4.3 In part, and not implemented, by system

**On every backend** (the shared services, `src/kernel/wdmsvc.c`, record 0005, section 3.3; and each backend's own):

| Name | What is missing |
|---|---|
| `IoWMIWriteEvent` | fails (`STATUS_UNSUCCESSFUL`): nothing collects WMI data on these systems; the event stays the caller's |
| `IoWMIRegistrationControl` | answers success and registers nothing (`vxd_hio.c`, `hkernel.c`), for the same reason |
| `ZwPowerInformation` | answers `STATUS_NOT_IMPLEMENTED` |
| `ExSetTimerResolution` | on Windows 95 (with the 1.20 opt-in or the own KMDF route on) one minimum period held with the VTD for all hosted drivers, whole milliseconds, the VTD's period answered (record 0184); on Windows 3.x it answers the clock's period and changes nothing |
| `PoRegisterDeviceForIdleDetection` | implemented (record 0185, section 1). In part: the performance time-out always applies, since nothing on these systems tells a driver of a power policy; a time-out of -1, on a disk or mass storage device, never expires. On NT 3.51 the host's is used in place of the kernel's export of the name, which takes two arguments and is not this routine |
| `IoRegisterPlugPlayNotification` | a registration for hardware profile changes is told of them on Windows 95, in the order CONFIGMG's broadcasts came and never from inside WINWDM's hook of them, though perhaps while a broadcast is still going to others, and its refusal of a query does not stop the change; on Windows 3.x and the driver host it is taken and never called (record 0185, sections 4.3 and 4.4). On the driver host a query for removal is not refused for handles still open once the routines have answered; on the VMM backend the completion of a removal is told after the node's IRP_MN_REMOVE_DEVICE, not before it (record 0005, section 3.8, "Left") |

**The VMM backend, Windows 95:**

- `KeSaveFloatingPointState` and `KeRestoreFloatingPointState`: on Windows 95 a pair at exactly `DISPATCH_LEVEL` with a usable coprocessor is served, every other call refused (`STATUS_ILLEGAL_FLOAT_CONTEXT`; record 0184, read in guests on retail and OSR2); on Windows 3.x they refuse. A driver must look at the answer (question 43).
- `RtlAssert`: served (section 4.2); it reports the assertion and returns, without the question a checked kernel asks a debugger.
- Structured exceptions: the five names of section 4.2 are implemented (section 4.2).
- The five file names (`IoCreateFile`, `ZwCreateFile`, `ZwReadFile`, `ZwWriteFile`, `ZwQueryInformationFile`): in part, by record 0008, host-tested, and read on Windows 95 retail and OSR2 in QEMU (`docs/testing/release-1-guest-readings.md`, "1.3-R - VMM file services"). `FILE_SUPERSEDE`, `FILE_DELETE_ON_CLOSE` and `FILE_NO_INTERMEDIATE_BUFFERING` on a file of the system's: record 0186, host-tested. Refused (record 0008, sections 3.6 and 3.7; record 0186, section 8): `EaBuffer`; on a file of the system's `FILE_DIRECTORY_FILE` and `FILE_OPEN_BY_FILE_ID`; `IoCreateFile`'s `CreateFileType` other than `CreateFileTypeNone` and `ExtraCreateParameters`; a write at the end on a synchronous handle of a hosted device; any call above `PASSIVE_LEVEL` or outside a WINWDM thread. Issue 0001, the stop before `Init_Complete` of the image that first carried them, is closed by design record 0021 (the file worker made at `Kernel32_Initialized`), read on Windows 95 OSR2 and retail (`docs/issues/0001-osr2-stops-before-init-complete.md`; `docs/testing/vmm-file-services.md`, sections 5 and 6 on OSR2 and section 7 on retail).

- Sections (`ZwOpenSection`, `ZwMapViewOfSection`, `ZwUnmapViewOfSection`): in part. Only `\Device\PhysicalMemory` opens; a view is at a system address, for ring 0; the mapping of a view let go is kept for a later view whose range it contains, since the VMM does not unmap physical memory (record 0185, sections 5.2 and 5.3; `src/kernel/vxd_wdm.c`).
- `IoGetDmaAdapter`: implemented. A bus master gets an adapter, and a slave device's description (`Master` FALSE) gets one over a channel claimed through VDMAD (`WkSlaveDmaOpen`, `src/kernel/vxd_vdmad.c`, called from `WvIoGetDmaAdapter` in `src/kernel/vxd_dma.c`). NULL is the answer for a description that is missing or of a later version, once the system has entered its bug-check state (`WkDmaCrashed`), whatever the cause, when memory for the adapter is short, and for a slave device whose channel or mode VDMAD cannot give. When this section was first written every slave device was refused (record 0004, section 3.7).
- `ZwQueryKey` and `ZwEnumerateKey`: in part. A key's class, title and write time are not given, since Windows 95 does not keep them (record 0005, section 3.7; `describeKey` in `src/kernel/vxd_reg.c`).

Everything else is implemented by name; record 0005, section 3.6, lists what was read against the 98 SE DDK's documentation.

**The VMM backend, Windows 3.0, 3.1 and Windows for Workgroups 3.11:** as on Windows 95, and further:

- `IoGetDmaAdapter`: in part. A bus master gets an adapter as on Windows 95, but a slave device's description is refused with NULL: the slave channel is claimed only on VMM 4.00 with VDMAD 4.00 or later (`WkPlatDmaClaim` in `src/kernel/vxd_plat.c`).

- The five file names are in part, by less than on Windows 95. The file worker does not start below VMM 4.00 (`docs/testing/vmm-file-services.md`, section 4), so a file of the system's is refused with `STATUS_NOT_SUPPORTED`. A device stage 2 hosts opens, reads and writes without the worker (record 0008, sections 3.6 and 3.7, "The second half is not affected"), with Windows 95's refusals.
- The registry is a tree in memory, read from `SYSTEM.INI`: a write by a hosted driver is lost at the restart (record 0009, section 3.4). Writes count as in part: `ZwSetValueKey`, `ZwCreateKey`, `ZwDeleteKey`, `RtlWriteRegistryValue`, `RtlDeleteRegistryValue`.
- `MmMapLockedPages`: in part. An MDL already mapped, or one of non-paged pool, gives its address, but a new mapping of an MDL's frames is refused (NULL): `WkPlatMapFrames` refuses on VMM 3.x, which has no `_PageReserve` (`src/kernel/vxd_plat31.c`, `src/kernel/vxd_mem.c`; question 71). The contiguous MDL that question 71's answer maps by `_MapPhysToLinear` is not built in the code.
- Not supplied there (record 0009, section 3.3): root enumeration of anything but PCI functions, docking and hardware profiles, and power messages from the system.
- When this section was first written no WDM driver had been started on these systems. Since then, on QEMU, a WDM Plug and Play test driver (`WKGATE.SYS`) has completed `DriverEntry`, `AddDevice` and `IRP_MN_START_DEVICE` there, a separate probe (`WKEDUIRQ.SYS`) has taken interrupts and done DMA in its `DriverEntry`, and, on Windows 3.1 and Windows for Workgroups 3.11, a Plug and Play driver (`WKEDUPNP.SYS`) has taken its interrupt and its registers from its own translated start resources and its DMA adapter from `IoGetDmaAdapter` on its PDO, the system's exit following (`docs/testing/vmm-win3x.md`, sections 9 and 10; roadmap task 2.2). The rest of the column is by name and by design.

**The driver host, NT 3.1 to 4.0:**

- `KeSaveFloatingPointState` and `KeRestoreFloatingPointState` on NT 3.1, 3.5 and 3.51 are the host's: served on the kernels record 0183 verifies at the start, refused on any other. NT 4.0 exports its own.
- `RtlRaiseException` (the host's on NT 3.1, 3.5 and 3.51; NT 4.0 exports its own): on 3.51 `ExRaiseException`; on 3.1 and 3.5, below DISPATCH_LEVEL, the whole record is dispatched, and `ExRaiseStatus` with its code follows only when no handler takes it. In part: at DISPATCH_LEVEL and above `ExRaiseStatus` with the code alone, the flags and parameters lost (record 0185, section 3.3).
- `MmProbeAndLockProcessPages` (the host's on all four): the current process's pages go to the kernel's `MmProbeAndLockPages` at any IRQL it allows; another process's pages are probed attached to that process at `APC_LEVEL` or below (record 0005, section 3.5). In part: another process's pages raise `STATUS_NOT_SUPPORTED` above `APC_LEVEL`, and when the call would queue the probe to the host's probing thread and wait for it from that same thread; the host withholds the name, so that an image importing it does not load, when its probing thread could not be started (`WhProcessProbeAvailable`, `src/host/hexport.c`); a raise inside the probe reaches the caller with its top-level record (its nested-record pointer cleared) where the kernel exports `ExRaiseException` (NT 3.51 and 4.0), and with its status alone before that.
- `ExEventObjectType` (the host's on NT 3.1 and 3.5) and `ExSemaphoreObjectType` (the host's on all four): the kernel's own type, verified at the host's start, so a handle of another type is refused. In part: on a kernel image record 0185 does not list, a type of NULL, which the system's `ObReferenceObjectByHandle` does not check (record 0185, section 2.3).
- `IoOpenDeviceInterfaceRegistryKey`: implemented. A registration for a device whose key outlasts it keeps its entry, and so its key, across starts; only a transient registration's is deleted (record 0005, sections 3.5 and 3.6).
- On NT 3.1, a child added while the host runs failed in `IoCreateDevice` with c0000005, not explained (roadmap task 1.4, `docs/testing/wdm-110-notify.md`). This is recorded, not classed by name.

Everything else is implemented by name, on the system's own export or the host's (record 0005, section 3.5).

### 4.4 Not possible

The records name no floor name as not possible on any system. One is close to it:

- Files of the system's on Windows 3.x: the platform service record 0008 rests on is VWIN32's, a Windows 95 VxD. Record 0009 reads images through MS-DOS by nested execution at `Init_Complete` only.

The record does not say that it is impossible, so the files on Windows 3.x stay "in part" (section 4.3). The structured exceptions on the VMM backend, which this section first named as close to not possible, are implemented (section 4.2).

## 5. What changes, what stays, and how it is tested

Nothing of the drivers changes. New:

- `src/qa/host_resolve.py`'s resolution made a function, `resolve`, which its own command and `vxd_export_tables.py cover` share; its output is unchanged;
- `src/qa/vxd_export_tables.py`, with a self-test that builds an LE module with one call and its fixups, run by `make check` with the other script self-tests (`src/mk/w120.mk`);
- the lists `docs/testing/wdm-10-surface/surface.csv` and `coverage.csv`;
- the reading, `docs/testing/wdm-10-surface.md`;
- the files named with their SHA-256 in `docs/references/README.md`.

The surface and its coverage are readings of files and source on the build host. No guest can show them, so no guest reading is taken for this record. The behaviour behind each class is the readings the records cited above already hold, or the lack of them, which section 4.3 states.

## 6. Questions

- **121** (sources): answered (maintainers: "FE NTKERN + SE DDK (Recommended)"), as section 2 gives it.
- **122** (what the floor is): (a) the names both the kit's library and the first edition give; (b) the kit's library alone; (c) both lists joined. **Recommended: (a).** A driver linked against the 1.0 kit that imports a name of (b)'s 16 does not load on the edition that defined the level. A name of (c)'s 104 is one the 1.0 kit's `wdm.lib` does not let a driver import. Decided under the maintainers' standing instruction: (a); delegated.
