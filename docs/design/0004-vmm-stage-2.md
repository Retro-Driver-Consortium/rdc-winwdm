# 0004 - The VMM backend's second stage: WDM driver binaries on Windows 95

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), as it stood when it came to `dev`, the independent review held before it came agreeing: it came with its code as commit `4d4248d`, whose message says "an independent review found no remaining defect", and the prior agreed change (`c329bf9`) by the merge `3306873`, whose message says "an independent review found no defect". A later change is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"). Section 3.9.1 is agreed under the same blanket decision, an independent review agreeing with the section as commit `ef28df4` left it. The resident devloader amendment in section 3.11 is agreed under the same blanket decision. Two independent reviews of the amendment against the resident devloader implementation through commit `855f5f5` agreed or found no blocking defect. Its technical choices were taken by the recommended option and are recorded as delegated (section 9), not as the maintainers' picks; the maintainers' own decisions it follows are quoted in section 2.

## 1. What this record is

Roadmap task 3.2: the second stage of `WINWDM.386`'s PE loader, so that unchanged WDM 1.0 driver binaries run on Windows 95 retail and OSR2 (maintainers: "We build stage 2 in rdc-winwdm"). The first drivers it is measured against are rdc-usb-windows' USB host controller drivers: `rdcuxhci.sys` (which also serves its own root hub and hubs), `rdcuehci.sys` and the connection manager `rdcucm.sys`.

It says what stage 2 is made of, how it runs inside the VMM, which VMM and CONFIGMG services each part stands on, how it is tested, and in which slices it is built. It keeps the design open to Windows 3.0, 3.1 and Windows for Workgroups 3.11 in 386 enhanced mode (roadmap Phase 2) and to the NDIS 3.1 translator of record 0002, which starts on Windows 95 (section 2).

## 2. What it rests on

- **The maintainers' decisions,** as given for this work:
  - stage 2 is built here (maintainers: "We build stage 2 in rdc-winwdm");
  - Windows 95 with Microsoft's USB supplement, whose `NTKERN.VXD` loads WDM drivers of its own (maintainers: "Bypass: own loader (Recommended)"): `WINWDM.386` loads drivers on every Windows 95, with or without that `NTKERN`, and the two never both load one driver (section 3.11);
  - the WDM version answered on Windows 95 is 1.0 ("keep IoIsWdmVersionAvailable answering 1.0"); on NT the driver host answers 1.10, which is not this record's;
  - rdc-winwdm's NDIS layer starts on Windows 95 through the NDIS 3.1 VxD translator (record 0002), and Windows 3.0 and 3.1 get a full protected-mode NDIS layer later: neither is this record's work, and both are to be able to stand on its service model (section 3.14);
  - USBNT 1.3 and WINUSB's NT code are GPL-2.0-or-later (maintainers: "Yes, USBNT too (Recommended)"), so their code may be taken with provenance; none is taken by this record (section 7).
- **Record 0001** (WINWDM as found): the VMM backend, its resident pool, its deferred-work event and the loader's first stage (`src/kernel/vxd_loader.c`), read on Windows 95 and 98 (`src/qa/evidence/vmm-pe-loader.txt`).
- **The first stage reproduced:** the image built here from `src` at this branch's base is byte for byte the image that evidence names (`docs/testing/vmm-stage-2.md`, section 1).
- **The drivers' needs,** from rdc-usb-windows at commit `7a2d225`: the import lists `scripts/imports/rdcuxhci.sys-x86.allow`, `rdcuehci.sys-x86.allow` and `rdcucm.sys-x86.allow` (96 rows, 90 distinct names once the two spellings of `hal.dll` are joined), and the INF `src/wdm/rdcuxhci.inf` (its Windows 98 sections: `DevLoader` `*NTKERN`, `NTMPDriver` `rdcuxhci.sys`, the files under `System32\Drivers`, the root hub under the hardware id `USB\RDCUXHCI_ROOT_HUB`).
- **The Windows 98 Second Edition DDK's headers,** for the VMM, VPICD, CONFIGMG, IFSMgr and VMM registry interfaces of Windows 95: service numbers taken with only `WIN40SERVICES` defined (CONFIGMG's to `_CONFIGMG_Remove_Reinsert_All`, the last of version 4.0), structure layouts and constants. Each file used is named with its SHA-256 in `docs/references/README.md`. Facts are taken; no header is copied or tracked.
- **Not read:** Windows 95's own `NTKERN.VXD` or any Microsoft binary's code; the Windows 95 DDK itself (the 98 SE kit's 4.0 tables stand in for it, and each service is read again in the guests).

## 3. The design

### 3.1 The shape

```
  WDM driver images (.SYS, unchanged)
        | imports resolved by name
  stage 2 services: scheduler, objects, I/O manager, memory, PCI, DMA,
  registry, interrupts, PnP and power            (portable C, host-tested)
        | the platform interface (kernel/vxd_host.h)
  Windows 95 platform: VMM, VPICD, CONFIGMG,      later: Windows 3.x platform:
  IFSMgr, VMM registry (NASM thunks + C)          VMM 3.x, PCI BIOS or mechanism 1,
                                                  WINWDM's own device tree
```

Every service a driver imports is written once in C against the WDM declarations and a narrow platform interface (`kernel/vxd_host.h`): time, a deferred pass, interrupt masking, a stack switch, locked memory, pages below a physical limit, physical addresses, MMIO mapping, a registry, configuration access and the debug port. The Windows 95 platform supplies it from the VMM and its VxDs; the host tests supply it from plain C, so each service's logic runs on the build host (`make check`). A Windows 3.x platform supplies the same interface without CONFIGMG and without a registry (section 3.13).

The kit's own control device and its stage-1 code (`vxd_io.c`, `vxd_worker.c`, `control.c`) stay as they are and keep their readings; hosted drivers are linked against stage 2's services, which have names of their own inside the image, so the two never share a device list or a lock.

### 3.2 How driver code runs: WINWDM threads and the dispatch pass

Windows 95 runs ring-0 code without preemption, but for hardware interrupts. Stage 2 builds on that:

- **The dispatch pass** is a VMM global event (`Schedule_Global_Event`), scheduled whenever there is work and by a 10 ms global time-out (`Set_Global_Time_Out`) while timers are armed. One pass: expired timers are moved to the DPC queue; DPCs run, at DISPATCH_LEVEL; each ready WINWDM thread runs, at PASSIVE_LEVEL, until it waits, yields or ends; repeat while work is left, up to a bound, so the system's VMs keep running.
- **WINWDM threads** are WINWDM's own: each has a locked 16 KB stack (NT gives 12 KB) and is switched to and from the pass by a small stack switch. `PsCreateSystemThread` makes one; `KeWaitForSingleObject` on an object not signalled parks the thread and switches back to the pass; a timeout arms a timer. The system work queue (`ExQueueWorkItem`, `IoQueueWorkItem`) is one WINWDM thread, and Plug and Play work is another.
- **All driver code runs in that model:** `DriverEntry`, `AddDevice`, Plug and Play and power IRPs, work items and the drivers' threads in WINWDM threads; DPC and timer routines in the pass; the ISR in VPICD's hardware interrupt handler. Stage 2's own requests (`WkIoSendAndWait`) are never sent where the caller cannot wait for them: above APC_LEVEL, or in a DPC, the request is refused before it reaches a driver. Drivers' own calls (`IoCallDriver`, `PoCallDriver`) are not guarded so: they pass IRPs as WDM's IRQL rules allow, and a driver that sends an IRP at DISPATCH_LEVEL completes it through its own completion routine, never by waiting, as on NT. Callers from outside (CONFIGMG's configuration handler, a Win32 program's `DeviceIoControl`, `System_Exit`) post a request to a WINWDM thread. A caller that may block (a Win32 thread in `DeviceIoControl`) waits on a VMM semaphore; one that may not (CONFIGMG at boot) returns at once and the work follows; `System_Exit` drives passes itself until the shutdown work is done or a bound runs out.
- **IRQL** is a variable, not a mask: PASSIVE_LEVEL in threads, DISPATCH_LEVEL in the pass's DPCs and timers and while a spin lock is held, the device's IRQL in the ISR. Since nothing preempts ring-0 code but interrupts, raising to DISPATCH_LEVEL needs no masking; a spin lock is the IRQL raise. Raising above DISPATCH_LEVEL masks every interrupt on the processor until the IRQL comes back to DISPATCH_LEVEL or below: the software IRQL does not say which IRQ a level stands for, so all are kept out, the conservative choice (delegated, D10). What an ISR shares (`KeSynchronizeExecution`, the interrupt's own lock) masks interrupts for its length. A wait with a nonzero timeout above PASSIVE_LEVEL, or outside a WINWDM thread, is refused (`STATUS_INVALID_PARAMETER`) and logged, where NT would stop the system.
- **The alternative not taken:** VWIN32's ring-0 threads (`_VWIN32_CreateRing0Thread`) with VMM semaphores for waits. They are not on Windows 3.x, they couple each wait to VMM scheduling, and they cannot be run on the build host; WINWDM's own threads are the same code on every platform and are tested on the host.

### 3.3 The kernel services

The 66 names the first stage lacks for the three drivers (and the names around them that drivers use with them), by group, with what each stands on:

| Group | Names | On the Windows 95 platform |
|---|---|---|
| Events and waits | `KeInitializeEvent`, `KeSetEvent`, `KeClearEvent`, `KeResetEvent`, `KeReadStateEvent`, `KeWaitForSingleObject`, `KeWaitForMultipleObjects`, `ZwWaitForSingleObject`, `KeDelayExecutionThread`, semaphores, mutexes, fast mutexes | the scheduler (3.2) |
| Timers, DPCs, time | `KeInitializeTimer(Ex)`, `KeSetTimer(Ex)`, `KeCancelTimer`, `KeReadStateTimer`, `KeInitializeDpc`, `KeInsertQueueDpc`, `KeRemoveQueueDpc`, `KeQuerySystemTime`, `KeQueryInterruptTime`, `KeQueryTimeIncrement`, `KeTickCount` (data) | the pass and `Get_System_Time`; the wall clock read once from the CMOS clock and advanced by `Get_System_Time`; `KeTickCount` advanced by the 10 ms time-out |
| Threads and work | `PsCreateSystemThread`, `PsTerminateSystemThread`, `KeGetCurrentThread`, `ExQueueWorkItem`, `IoAllocateWorkItem`, `IoQueueWorkItem`, `IoFreeWorkItem` | WINWDM threads |
| Objects | `ObfReferenceObject`, `ObfDereferenceObject`, `ObReferenceObjectByHandle`, `ObReferenceObjectByPointer`, `ZwClose`, `ExCreateCallback`, `ExRegisterCallback`, `ExUnregisterCallback`, `ExNotifyCallback` | a handle table and an object header before each object stage 2 makes |
| I/O manager | `IoCreateDevice` (named and unnamed), `IoDeleteDevice`, `IoAttachDeviceToDeviceStack`, `IoDetachDevice`, `IoGetAttachedDevice(Reference)`, `IoCreateSymbolicLink`, `IoDeleteSymbolicLink`, `IoGetDeviceObjectPointer`, IRPs, `IofCallDriver`, `IofCompleteRequest`, `IoCancelIrp`, the cancel lock, `IoBuildDeviceIoControlRequest`, `IoBuildSynchronousFsdRequest` | a name space of `\Device` names and links, owned by stage 2 |
| Memory | `ExAllocatePool(WithTag)`, `ExFreePool(WithTag)`, MDLs (`IoAllocateMdl`, `IoFreeMdl`, `IoBuildPartialMdl`, `MmBuildMdlForNonPagedPool`, `MmMapLockedPages`, `MmUnmapLockedPages`, `MmProbeAndLockPages`, `MmUnlockPages`), `MmGetPhysicalAddress`, `MmAllocateContiguousMemory(SpecifyCache)`, `MmFreeContiguousMemory`, `MmMapIoSpace`, `MmUnmapIoSpace`, register access, `RtlCompareMemory`, `memmove`, `memcmp` | `_HeapAllocate` (locked), `_PageAllocate` with `PageContig` and a physical limit, `_CopyPageTable` for page frames, `_MapPhysToLinear` |
| PCI | `HalGetBusData`, `HalGetBusDataByOffset`, `HalSetBusData`, `HalSetBusDataByOffset` | configuration mechanism 1, and NT's answers for an absent bus or slot |
| Interrupts | `IoConnectInterrupt`, `IoDisconnectInterrupt`, `KeSynchronizeExecution` | VPICD (3.6) |
| DMA | `IoGetDmaAdapter` and its operations | stage 2's adapter (3.7) |
| Registry | `RtlQueryRegistryValues`, `ZwOpenKey`, `ZwCreateKey`, `ZwQueryValueKey`, `ZwSetValueKey`, `ZwDeleteValueKey`, `ZwClose`, `IoOpenDeviceRegistryKey` | the VMM registry services (3.8) |
| Plug and Play and power | `IoInvalidateDeviceRelations`, `IoGetDeviceProperty`, `IoRegisterDeviceInterface`, `IoSetDeviceInterfaceState`, `IoIsWdmVersionAvailable`, `PoCallDriver`, `PoStartNextPowerIrp`, `PoSetPowerState`, `PoRequestPowerIrp`, `IoWMIRegistrationControl` | the Plug and Play manager (3.9, 3.10) |
| Runtime | `RtlAssert`, `DbgPrint` with its format | the debug port |

`IoIsWdmVersionAvailable` answers TRUE for 1.0 and below and FALSE above, so the drivers take their Windows 98 paths (section 2). `IoWMIRegistrationControl` succeeds and does nothing; the drivers call it on WDM 6.0 only.

A name not supplied is linked, as in the first stage, to a stub returning `STATUS_NOT_IMPLEMENTED` and reported; a hosted driver with a missing import is not started (3.9).

### 3.4 Objects, names and handles

Every object stage 2 makes (device objects, file objects, threads, callback objects, adapters) carries a small header before it: a signature, a reference count and how to delete it. `ObfReferenceObject` and `ObfDereferenceObject` work on those and ignore an object without one. Handles are entries of one table, tagged by kind: a thread, a registry key (holding the VMM's `HKEY`), an object reference; `ZwClose` releases by kind. The name space holds `\Device\...` names and the links to them (`\DosDevices\...`, `\??\...`); `IoGetDeviceObjectPointer` resolves a name through it, sends `IRP_MJ_CREATE` to the top of the stack and returns a file object whose last release sends `IRP_MJ_CLEANUP` and `IRP_MJ_CLOSE`.

### 3.5 Memory

Pool is the VMM's locked heap (`_HeapAllocate` without `HEAPSWAP`), paged and nonpaged alike; it grows as the drivers need, where the first stage's resident pool is a fixed few pages for the kit's own objects. Contiguous memory and common buffers are `_PageAllocate` with `PageContig`, `PageFixed` and `PageUseAlign`, below the physical limit the caller gives (4 GB for a 32-bit master, 16 MB for an ISA one); an address above 4 GB is never handed out (`AGENTS.md`, "Coding style"). Page frames for MDLs come from `_CopyPageTable`. `MmMapIoSpace` is `_MapPhysToLinear`, which Windows 95 never unmaps, so `MmUnmapIoSpace` keeps the mapping and a second map of the same range returns it again; a physical address with a nonzero high part is refused. `MmMapLockedPages` returns the system address of an MDL that has one (nonpaged pool, a partial MDL of one); other MDLs are mapped with `_PageReserve` and `_PageCommitPhys`, one call per page frame. `MmProbeAndLockPages` locks the range with `_LinPageLock` (with `PAGEMARKDIRTY` for `IoWriteAccess` and `IoModifyAccess`, the pages a device writes into) before reading its frames, and `MmUnlockPages` unlocks it with `_LinPageUnLock`; a page that cannot be locked or is not present leaves the MDL unlocked and marked as failed (`WK_MDL_LOCK_FAILED`, a bit the DDK keeps for the memory manager), with the failure logged (NT raises an exception there, which a VxD cannot); `MmMapLockedPages`, `MapTransfer` and `GetScatterGatherList` refuse such an MDL, and any MDL without locked pages or nonpaged pool.

### 3.6 Interrupts

`IoConnectInterrupt` takes the translated vector stage 2 itself put in the start IRP's resources (3.9): the IRQ number as the vector, and as the level (the device IRQL) 27 less the IRQ, as NT's PC HAL gives it, so that every device IRQL is above DISPATCH_LEVEL. It virtualizes the IRQ with `VPICD_Virtualize_IRQ`, shared (`VPICD_OPT_CAN_SHARE`), with reference data (`VPICD_OPT_REF_DATA`), and unmasks it. The hardware interrupt handler, entered by VPICD with interrupts masked, sets IRQL to the interrupt's level, calls the ISR and restores IRQL; a claimed interrupt is ended with `VPICD_Phys_EOI` and returns carry clear, an unclaimed one returns carry set so that VPICD offers it to the line's next owner. A DPC queued by the ISR schedules the pass. `KeSynchronizeExecution` masks interrupts, raises IRQL to the interrupt's synchronize level, calls the routine and restores both. `IoDisconnectInterrupt` masks and releases the IRQ (`VPICD_Physically_Mask`, `VPICD_Force_Default_Behavior`).

### 3.7 DMA

`IoGetDmaAdapter` returns, for a bus master, an adapter whose map registers are the identity where they can be: a page below the adapter's limit is given by its own physical address, with the length that stays physically contiguous; a page above it is bounced through a page below the limit that the map register holds (copied in for a write by `MapTransfer`, copied back for a read by `FlushAdapterBuffers`), and a transfer that cannot be bounced (no system address, no map register or page left) is refused with a length of 0. `AllocateAdapterChannel` calls the execution routine at once with a map register record that the `IO_ALLOCATION_ACTION` it returns, `FreeMapRegisters` and `FreeAdapterChannel` release; a channel kept by `KeepObject` stays the holder's until `FreeAdapterChannel`, and allocations made meanwhile are queued and granted in order then. Slave DMA (`Master` FALSE) is refused: no adapter is returned and the 8237 is not programmed. Common buffers come from 3.5 with the adapter's limit (`Dma32BitAddresses`: 4 GB, otherwise 16 MB). `GetScatterGatherList` builds its list from the MDL's frames, merging adjacent ones, bouncing pages above the limit as `MapTransfer` does. A 64-bit master is given 32-bit addresses only. `NumberOfMapRegisters` is the description's maximum length in pages, plus one, bounded by 256.

### 3.8 The registry

`\Registry\Machine\...` maps to `HKEY_LOCAL_MACHINE`, `\Registry\User\...` to `HKEY_USERS`; `RTL_REGISTRY_SERVICES`, `_CONTROL`, `_WINDOWS_NT`, `_DEVICEMAP` and `_USER` to their NT paths under those keys, `RTL_REGISTRY_ABSOLUTE` and `RTL_REGISTRY_HANDLE` as given. Windows 95 stores strings in the system's ANSI code page, and the VMM gives a VxD no conversion of its own: values and names (`REG_SZ`, `REG_EXPAND_SZ`, `REG_MULTI_SZ`) are converted to and from Unicode as ASCII only, and one with a character above 7Fh is refused (`STATUS_UNMAPPABLE_CHARACTER`); the other types pass as bytes. The RTL string routines give NT's default character `?` for such a character (delegated, D11). `RtlQueryRegistryValues` gives the table's semantics drivers use: query routines and `RTL_QUERY_REGISTRY_DIRECT` (a `UNICODE_STRING` filled, a `ULONG` filled, a larger buffer with its leading length), `_REQUIRED`, `_SUBKEY`, `_TOPKEY`, `_NOEXPAND`, `_NOVALUE`, defaults, and `RTL_REGISTRY_OPTIONAL`. A driver's `RegistryPath` is its devnode's software key in the form Windows 98's NTKERN gives it, `System\CurrentControlSet\Services\Class\<class>\<nnnn>`, relative to `HKEY_LOCAL_MACHINE` and without the `\Registry\Machine` prefix (section 3.15); a path in that form is taken as under `HKEY_LOCAL_MACHINE` wherever an absolute path is; `IoOpenDeviceRegistryKey` opens the software key for `PLUGPLAY_REGKEY_DRIVER` and the hardware key (`HKLM\Enum\<device id>`) for `PLUGPLAY_REGKEY_DEVICE`, with `PLUGPLAY_REGKEY_CURRENT_HWPROFILE` under `HKEY_CURRENT_CONFIG`'s copy.

### 3.9 The Plug and Play manager on CONFIGMG

- **Owning a devnode.** A devnode whose software key names `DevLoader` `*WDMKIT` (the static VxD's own name) and `NTMPDriver` `<file>.sys` is given to `WINWDM.386`: CONFIGMG sends it `PNP_NEW_DEVNODE` with `DLVXD_LOAD_DEVLOADER`, and it registers itself as the devnode's driver (`CM_Register_Device_Driver`, removable and disableable), so Windows 95 gives the device to nothing else. How a Windows 98 INF, which writes `*NTKERN`, comes to name `*WDMKIT` on Windows 95 is question 40.
- **Loading.** The image is read from `<windows>\SYSTEM32\DRIVERS`, then `<windows>\SYSTEM`, with IFSMgr's ring-0 file services, once CONFIGMG has started the devnode and the file system is up; one image serves every devnode that names it, with one driver object, and `DriverEntry` is called once, with the first devnode's software key as `RegistryPath` (3.8).
- **The PDO** of an owned devnode is stage 2's own device object, answering what the drivers ask of a PCI bus driver: `IRP_MN_QUERY_CAPABILITIES`, `QUERY_ID`, `QUERY_RESOURCES` and `QUERY_RESOURCE_REQUIREMENTS`, `QUERY_DEVICE_TEXT`, `QUERY_BUS_INFORMATION`, `READ_CONFIG` and `WRITE_CONFIG` (mechanism 1 at the bus, device and function read from the instance part of Windows 95's PCI device id, `BUS_00&DEV_05&FUNC_00`; the 98 SE DDK's headers give no layout for `CM_Get_Bus_Info`'s PCI data), `QUERY_INTERFACE` for `BUS_INTERFACE_STANDARD`, and the power IRPs.
- **Starting,** in Windows 98 SE's order (rdc-usb-windows `src/ntwdm/wdmpnp.c`, read for its order, nothing taken): `AddDevice`; `IRP_MN_FILTER_RESOURCE_REQUIREMENTS`; `IRP_MN_START_DEVICE` with raw and translated lists built from CONFIGMG's allocated configuration (`CM_Get_Alloc_Log_Conf`): memory windows as `CmResourceTypeMemory`, ports as `CmResourceTypePort`, the IRQ as `CmResourceTypeInterrupt`, level-sensitive and shared for PCI; `IRP_MN_QUERY_CAPABILITIES`; `IRP_MN_QUERY_PNP_DEVICE_STATE`; `IRP_MN_QUERY_DEVICE_RELATIONS` for `BusRelations`.
- **Children.** `IoInvalidateDeviceRelations` queues a `BusRelations` query to the PnP thread. For a new child PDO it sends `QUERY_ID` (device, instance, hardware and compatible ids), `QUERY_CAPABILITIES` and `QUERY_DEVICE_TEXT`, and creates a child devnode under the parent's (`CM_Create_DevNode`, the id `<bus>\<device id>\<instance id>`; a child whose instance id is unique only among its siblings, its capabilities' `UniqueID` FALSE or not answered, has the instance id qualified with its parent as `<hash>&<instance id>`, `<hash>` the 32-bit FNV-1a of the parent's devnode id in eight hexadecimal digits, as Windows 2000 qualifies such an id and `WDMHOST.SYS` folds the parent's key into the child's: the root hubs of the three UHCI companions of an ICH9, each answering instance id `0`, are then three devnodes, where one id three times failed the second and third `CM_Create_DevNode` with `CR_ALREADY_SUCH_DEVNODE`; `src/kernel/vxd_pnpid.c`, `WkPnpChildDevnodeId`), writing `HardwareID` and `CompatibleIDs` to its hardware key. CONFIGMG then installs the device the usual way: an INF that names `*WDMKIT` gives the child back to WINWDM through `PNP_NEW_DEVNODE`, and stage 2 matches the devnode to its PDO and loads the function driver there, as above, with no resources. A child no longer reported is sent `IRP_MN_REMOVE_DEVICE` (or `SURPRISE_REMOVAL` first, when it vanished) and its devnode removed (`CM_Remove_SubTree`).
- **Stopping and removal:** CONFIGMG's answer is the stack's. `CONFIG_TEST` sends `IRP_MN_QUERY_STOP_DEVICE` or `IRP_MN_QUERY_REMOVE_DEVICE` (a removal's to the children first) and a refusal vetoes CONFIGMG's stop or removal (`CR_REMOVE_VETOED`), with the cancels sent where the query was agreed; `CONFIG_PREREMOVE` and `CONFIG_PREREMOVE2` query removal the same way and, agreed, stop every started stack of the subtree, children first, since the devnode must stop using its configuration there (98 SE DDK), `CONFIG_TEST_FAILED` sends the cancels, `CONFIG_STOP` sends `IRP_MN_STOP_DEVICE` (querying first if no query was agreed) and `CONFIG_REMOVE` `IRP_MN_REMOVE_DEVICE`, children first. These run in the PnP thread while CONFIGMG's call waits: the caller drives passes until the PnP thread has answered, or, called back from the PnP thread's own CONFIGMG call (the running thread's identity checked), the request is served at once; inside a dispatch pass nothing can wait, and the request is refused for CONFIGMG to try again. After 10 s the caller withdraws the request and answers a veto, unless it is a PREREMOVE that has begun stopping: that one is committed before its first `IRP_MN_STOP_DEVICE`, and its caller waits for the stops however long they take and answers success, so CONFIGMG is never told of a veto for a subtree that ends up stopped. The PnP thread skips a withdrawn request it has not begun, and one it finishes late is logged, with an agreed query cancelled again; the waiting record has two owners and the last frees it. A stopped stack keeps its FDO: the next `CONFIG_START` sends `IRP_MN_START_DEVICE` alone. A relations request queued before its node stopped or went is dropped, and a failed `BusRelations` answer leaves the children as they are. An image stays loaded for the session once mapped, `DriverUnload` is not called, and a later devnode naming it gets `AddDevice` on it (section 3.15, R3).

#### 3.9.1 Native devnode removal after a scheduler pass

Section 3.9.1 is agreed under the same blanket decision, an independent review agreeing with the section as commit `ef28df4` left it.

Task 6.7's Windows 95 OSR2 USB network reading stopped inside
`CM_Remove_SubTree` after the adapter's WDM removal IRP and its target
notification returned. The VMM clock advanced, but the active WINWDM pass
never returned, so driver timers, DPCs and threads could no longer run. The
trace ended before the native miniport entered Halt. A separate UHCI serial
reading stopped at the same stage of unplug and displayed fatal exception
0D. The faulting instruction and the precise native wait are unknown.

When BusRelations loses a child, the PnP thread retires its WDM stack
and target notifications, children first, and drops its PDO reference
and allocated IDs. The stable node record keeps the device ID, native
handle and a flag for the native removal still owed. Ordinary PnP work
continues while CONFIGMG owes delivery. The existing VMM global event
submits native work to CM_Call_At_Appy_Time after a scheduler pass has
returned, so even inline delivery is outside the pass. The Windows 95
DDK's PNP.DOC describes
`CONFIGMG_Call_At_Appy_Time` as asynchronous, callable at interrupt time
and reentrant. This covers submission from a global-event callback outside
the pass. The callback tells CONFIGMG it is appy time. See PNP.DOC,
"Processing System Broadcasts from a VxD", for the shell broadcast's
application-time requirement and the periods when appy events are not
processed. The appy-time calls in this path are:

- The gateway calls `CONFIGMG_Query_Remove_SubTree` and
  `CONFIGMG_Remove_SubTree`. Native PnP calls `CONFIGMG_Get_Device_ID` to
  validate the handle before removal or reenumeration. Reenumeration calls
  `CONFIGMG_Register_Enumerator` if needed and then
  `CONFIGMG_Reenumerate_DevNode`.
- If CONFIGMG delivers CONFIG_ENUMERATE inline, the enumerator calls
  `CONFIGMG_Create_DevNode`, `CONFIGMG_Locate_DevNode` if the duplicate
  result supplies no handle, and `CONFIGMG_Write_Registry_Value` for the
  child's IDs and description. For an NDIS translator it can also call
  `CONFIGMG_Read_Registry_Value` for Driver and write WkNdisAddress.
  If CONFIGMG also starts the device-loader path inline, PNP_NEW_DEVNODE
  uses Get_Device_ID, Read_Registry_Value, `CONFIGMG_Get_DevNode_Status`
  and `CONFIGMG_Register_Device_Driver`. A CONFIG_START for a root would
  also use `CONFIGMG_Get_Alloc_Log_Conf`.

The Windows 95 DDK's PNP.DOC service entries and INC32/CONFIGMG.H give
the interfaces. PNP.DOC describes Reenumerate_DevNode and Locate_DevNode
as asynchronous and reentrant, and describes Create_DevNode as a call
from CONFIG_ENUMERATE followed by a driver load after the handler returns.
Remove_SubTree may report CR_NOT_SYSTEM_VM. The service entries and the
enumerator sequence do not establish the actual callback contexts and
timing on each guest. For removal INC32/CONFIGMG.H defines
`CM_REMOVE_UI_NOT_OK` (1) in `CM_REMOVE_BITS`, although PNP.DOC's removal
entry says to pass zero. The code uses the header's no-UI flag, as the
gateway does (record 0029, section 3.6). Record 0029's reading 6 gives
Windows 95 OSR2 evidence for gateway query and removal, with separate
retail evidence of the fault in the Win32 caller's context.

Only one appy callback may be outstanding across native work and the
gateway. An accepted native submission keeps its slot until delivery,
even when appy time is unavailable for longer than the old delivery
budget. A gateway call during that time returns STATUS_DEVICE_BUSY.
If the gateway already owns the slot, it can finish its removal and
drive any owed WDM teardown. Releasing gateway ownership wakes the PnP
thread so it can submit native work that accumulated meanwhile. Separate
callback tags identify native work and the gateway.

The native callback checks the saved nonzero devnode against the node
and CONFIGMG's device ID. Removal requires a removed node and skips a
handle already assigned to a live node. Success or an absent or invalid
handle retires the old handle and records reenumeration owed for the
parent, even while it is stopped. Each retirement clears the native
removal flag with the handle, including gateway success and CONFIG_REMOVE
on an already removed node. An unsuccessful removal submission or call
keeps the flag and handle for a retry after
one second. If delivery never comes or
CONFIGMG keeps refusing removal, the old devnode cannot start and a
same-ID replacement cannot start until that devnode is retired. If
Create_DevNode reports CR_ALREADY_SUCH_DEVNODE for the owed handle, the
replacement leaves the handle with the retired node. CONFIG_START on
that old node returns CR_FAILURE. CONFIG_REMOVE re-entry succeeds without
dispatching another WDM removal. Other synchronous requests are refused
during the native call itself, and the PnP thread does not begin work
during that call. DPCs, timers and other threads can still run.

On a tree with appy-time calls, disconnect reenumeration and enumerator
registration share the appy slot and wait for descendant removals to
retire. BusRelations changes join pending native work. The native
worker checks removal debt at any depth when it selects the combined
request and again when the appy callback runs. Other additions may
request ordinary reenumeration from a non-pull relations pass. Record
0059 lets a native enumeration callback publish children while driver
registration is active and defers START during nested registration.
A CONFIGMG-initiated enumeration still uses the duplicate-handle guard.
Only a started node is eligible for submission, and the callback checks
the node's state, handle and device ID again. If a stop precedes delivery,
the result does not consume an attempt. Successful restart makes the debt eligible
again, even if the relations pass finds the same child PDO. While the
parent is started, refused submissions and failed deliveries or calls
are attempted up to three times, with one second between attempts and
the final CONFIGRET logged. A later non-pull relations pass can request
reenumeration again for any pending addition. A missing or invalid
devnode retires the request.

For an orderly CONFIG_REMOVE initiated by
CONFIGMG, CONFIGMG owns the native subtree and WINWDM removes only its WDM
stacks. The Windows 95 DDK INC32/CONFIGMG.H describes CONFIG_REMOVE as a
notification for each node up the branch. CONFIGMG's synchronous callback
therefore needs only to wait for WDM stack removal. When CONFIG_REMOVE
retires a handle after surprise teardown, it clears the removal debt
and lets any already owed parent reenumeration proceed. This orderly
notification does not itself request a parent reenumeration. If a
surviving parent has no outstanding request and its enumerator skipped a
same-ID replacement while the old handle was still owed, a later bus
change can request enumeration again.

Shutdown stops publication of native work. A callback delivered after
shutdown does no native work. A call already running keeps its slot
until it returns.
WINWDM is a static VxD and does not unload its hosted images during removal.
The existing bounded shutdown leaves a busy root and its subtree to exit
containment if active work has not drained. Windows 98 and Me use the same
handoff when hosting through WINWDM's CONFIGMG backend, where the scheduler
dependency is the same. Their native NTKERN path is outside this backend.
Windows 3.x uses the in-process tree, with no native call to defer.

The host PnP life test models inline and deferred delivery, submission
refusal, transient removal failure, a recycled handle, gateway overlap,
callback re-entry, ordinary PnP progress while delivery is delayed,
same-ID replug and shutdown before delivery and during a native call.
It checks parent stop and restart before appy submission, before child
removal completes, and after parent reenumeration is queued. It checks
that CONFIG_REMOVE during a native removal retry lets the parent's owed
reenumeration proceed without retrying child removal, and that a
successful gateway removal clears a descendant's retry when CONFIGMG
omits the child's handler. It also exercises the Windows 3.x in-process
removal branch. In the held-delivery case, the parent already has an
enumerator. The test checks that the replug pass issues no parent
reenumeration and that the old devnode retires before native parent
reenumeration and a successful same-ID replacement start.

The earlier Windows 95 OSR2 serial runs are recorded in
[section 5 of the stage-2 test record](../testing/vmm-stage-2.md#5-removal-after-the-scheduler-pass).
The Windows 98 SE and Me normal and forced-delay QEMU legs for the
WINWDM CONFIGMG backend have been read and passed the automated checks.
The OSR2 forced-delay regression passed and the OSR2 normal regression
has no recorded result. See [section 6 of the test record](../testing/vmm-stage-2.md#6-resident-devloader-premark-on-windows-98-se-and-me).
The automated readings cover FTDI removal, same-ID replug and gateway
removal, with gateway busy and scheduler progress during the forced hold.
The following checks still need guest evidence where the automated runs
did not cover them, along with the Windows 95 retail reading. Trace submission
after the scheduler pass, child-first native removal without UI,
scheduler progress during the call (including inline appy delivery from
the global event), and reenumeration to a fresh devnode and stack start
on replug. Trace the appy-time CONFIGMG calls above, including nested
enumeration and its registry accesses, the duplicate lookup, enumerator
registration, and when the new devnode is delivered. Stop and restart
the parent with the same-ID replacement waiting for a devnode and verify
that the replacement starts after restart. Hold the device installer wizard
open past three seconds, unplug and replug the same ID before closing
it, and verify that the late appy callback retires the old devnode and
allows the new stack to start. Also exercise gateway removal before and
during a queued native callback. On OSR2 confirm network traffic
resumes after replug and, separately, that UHCI serial I/O resumes.

#### Windows 95 boot starts deferred for the software key

Amendment status: confirmed by the maintainers (maintainers: "Confirm").

A Windows 95 CONFIG_START continues to return after queuing the start.
When the hosted PnP thread resolves the software key for first stack
assembly, it defers the start only if the lookup returns ERROR_LOCK_FAILED
and the native worker was pending when the lookup began. The deferral
precedes DriverEntry, filter selection and AddDevice. It holds no
CONFIGMG waiter. Successful lookups, errors on the initial path with
no worker available or with a worker already serving, other key errors,
other hosts and existing stacks follow their normal paths.

Keep one deferred start per owned devnode and start generation. A
duplicate CONFIG_START for the same attempt can update its resource
assignment. When the worker first serves requests, it wakes the hosted
PnP thread, which queues one replay in its ordinary request flow.
Recheck that the handle is still bound to the hosted node, that
CM_Get_Device_ID returns the same instance, and that no retirement or
replacement of the start has intervened. Reject a different nonzero
driver reference when CONFIGMG supplies one, or an invalid devnode
answer. For other reference read failures or a zero value, use the
live local binding and the CONFIGMG instance ID. The Windows 95 DDK's INC32/CONFIGMG.H declares
Get_Device_Driver_Private_DWord with a devnode, output DWORD and flags,
and INC32/CONFIGMG.INC lists it at slot 0048 (see section 3.11).
The earlier trace image required a matching reference and replayed
both stacks in all four
[retail emulator readings](../testing/release-1-guest-readings.md#35-r---windows-95-apm-and-shutdown).
Read the amended image's returned value and result on the rerun.

Reread an installed root's allocated logical configuration. A root
whose accepted allocation was empty may replay with an empty successful
allocation or with CR_NO_MORE_LOG_CONF. Reject an allocation that
vanished or became empty after resources were assigned, any other
allocation error, and counts outside CMCONFIG's bounds. Hosted children
keep their normal resourceless path and skip the allocation call.

An accepted stop or preremove retires a deferred start that has yet to
run. A stop queued behind a replay stops the stack in ordinary request
order. Shutdown and reboot preremove retire pending starts in their
subtree and keep existing stacks for the shutdown power pass. Removal
and shutdown cancel pending starts for their affected nodes. A query
leaves pending starts eligible. A later CONFIG_START can make a new
attempt on a still-owned node. A stale replay cannot retire or start a
replacement generation.

Pending starts wait for the worker's readiness or refusal notification
or for cancellation, without a wall-clock deadline. If the worker
never reports either outcome, the pending request holds no waiter and
is discarded when its node is stopped or removed or when shutdown begins.
A refused worker, invalid node or resources, failure to queue the replay,
or unresolved software key on retry ends the attempt. Without the key,
replay could omit class filters and send an unusable registry path to
the function driver. The retail reading reached AddDevice that way and
failed before START_DEVICE. Report these terminal failures in the hosted
node state and log. Use the deferred failure helper of record 0057
while the node still owns its devnode. A successful replay clears a
start problem the helper published, if CONFIGMG still reports it.
Windows 95 retail and OSR2 lack Set_DevNode_Problem. The Windows 95 DDK's
Set_Private_Problem passes private data to the class installer
(DDK Plug and Play help, CONFIGMG_Set_Private_Problem). The hosted
failure report does not set a CONFIGMG problem code.

Exercise readiness racing with lookup, prolonged boot, refused and
absent workers, resource and identity checks, retry failure, and
cancellation. With the problem service available in the host model,
check that a failed replay reports code 10 for an owned devnode,
a successful replay clears it, and a stale replay leaves it alone.
In the four retail CONFIGMG power legs, read the VMM
clock at Init_Complete, Kernel32_Initialized and the worker's first
service pass. Check the driver reference result, successful software-key
retry, Mode, AddDevice, START_DEVICE and each power outcome. Use OSR2
to check normal startup ordering.

### 3.10 Power and shutdown

At start each stack is told system S0 (`IRP_MN_SET_POWER`, `PowerSystemWorking`; `src/kernel/vxd_pnp.c`, after `IRP_MN_QUERY_PNP_DEVICE_STATE`); no device power IRP is sent: a started device is taken to be in D0 (as on NT, where no D0 IRP follows a start either: from NT's documented power model, not read in a kit's help file here), and a driver that owns its stack's power policy asks for a device state itself (`PoRequestPowerIrp`). The readings of `docs/testing/vmm-stage-2.md`, section 4.1, started `rdcuxhci.sys` so. (This sentence once said "system S0 and device D0"; the code never sent D0.) At CONFIGMG's `CONFIG_SHUTDOWN` or `System_Exit`, whichever comes first, once, each started stack, children first, is sent `IRP_MN_SET_POWER` for `PowerSystemShutdown`, so a host controller driver halts its controller and hands it back, as Windows 98 SE does; the VxD drives passes until the IRPs complete or 5 seconds pass. `PoRequestPowerIrp` builds the device power IRP and sends it from the work thread, never inline, and calls the requester's completion; `PoStartNextPowerIrp` has nothing to release on one processor; `PoSetPowerState` records the state and returns the previous one.

### 3.11 Beside Microsoft's NTKERN

On Windows 95 with the USB supplement, Microsoft's `NTKERN.VXD` hosts the devnodes whose `DevLoader` names `*NTKERN`; stage 2 hosts the devnodes that name `*WDMKIT` (maintainers: "Bypass: own loader (Recommended)"). So that the two never load one driver: stage 2 takes a devnode only when CONFIGMG gives it through `PNP_NEW_DEVNODE`, never by walking the tree; and it refuses a devnode that already has a driver registered (`CM_Get_DevNode_Status`, `DN_DRIVER_LOADED`). `NTKERN`'s presence (`Get_DDB`) is logged with each devnode taken. A driver file that both loaders host on different devnodes is two separate images, one in each loader's memory; each loader's copy keeps its own state. What stage 2 does not do: it registers nothing with `VXDLDR` and adds nothing to `NTKERN`'s exports; the alternative of extending `NTKERN` (filling its missing names) is not taken.

#### Amendment: resident devloader dispatch on Windows 98 SE and Me

A Windows 98 SE emulator debugger reading saw CONFIGMG set
`DN_DRIVER_LOADED` before dispatch to the resident WDMKIT devloader,
while the node still had the default handler and zero driver reference
data. A one-shot debugger probe reached successful registration.
The baseline and the subsequent normal lifecycle reading of 337f6f7
are recorded in [the stage-2 test record](../testing/vmm-stage-2.md).

Apply the exception to `DLVXD_LOAD_DEVLOADER` when the runtime CONFIGMG
version is at least 040Ah (4.10). The Windows 95 DDK's `CONFIGMG.INC`
defines `CONFIGMG_VERSION` as 0400h. The Windows 98 SE DDK's `CONFIGMG.H`
defines it as 040Ah when `WIN40COMPAT` is clear and reads the version
from AX as major and minor bytes. These DDK values are the basis for
expecting the gate to leave the Windows 95 path in use. The OSR2 run log
does not report the raw version returned by the service. Both DDKs'
`CONFIGMG.INC` list `_CONFIGMG_Get_Version` at slot 0000 and
`_CONFIGMG_Get_Device_Driver_Private_DWord` at slot 0048. The devnode
status bits come from the Windows 98 SE DDK's `CFG.H`. See the
[DDK references](../references/README.md#the-windows-98-second-edition-ddk-for-the-vmm-backends-second-stage).

Use CONFIGMG's instance and software key paths. Query `DeviceVxDs`
in both keys with a real one-byte buffer and the registry service's
returned type. Only value-not-found establishes absence. A value of
any type or any ambiguous result refuses the premark. Use the hardware
`DevLoader` value when present, falling back to the software value
only when the hardware value is absent. Require an exact, terminated,
case-insensitive `REG_SZ` value of `*WDMKIT`.

Refuse a started, disableable or removable node or one with native
removal owed. The public driver-reference service must succeed before
registration and write zero. A failed query, an unwritten output or a
nonzero foreign reference leaves the existing binding alone. The design
allows for a registered static driver to have a zero reference. The
load type and current
registry values provide an inference about CONFIGMG's dispatch, subject
to the registry remaining stable since its lookup. A foreign static
registration with zero reference, no explicit binding and no status
markers can look the same. Debugger-observed node offsets are specific
to the guest build and have no role in the production decision.

On this path a failed status query refuses the node. A repeated callback
with the loaded bit set succeeds only when CONFIGMG returns WINWDM's
reference for the node. With the bit clear an already owned node retains
its handler. If registration fails while the node is still in its
initial owned state, return it to `NODE_NEW` so a callback can retry.
Below CONFIGMG 4.10 and on the other dispatch paths, the original
status guard and registration behavior apply. All paths still require `NTMPDriver`
and register with the existing flags.

The host lifecycle test covers the version boundary, typed and ambiguous
registry bindings in both keys, status and reference failures, native
removal owed, registration failure and retry, repeat dispatch, and
`CONFIG_START`. The normal and forced-delay QEMU readings on Windows
98 SE and Me saw a successful zero-reference query in the marked
controller's callback before successful registration and start. FTDI
replug and gateway removal passed in all four runs
([test record, section 6](../testing/vmm-stage-2.md#6-resident-devloader-premark-on-windows-98-se-and-me)).

### 3.12 Interfaces for Win32 programs

`IoRegisterDeviceInterface` gives a link name `\??\<device instance id, with # for \>#{class guid}[\<reference>]` (as XP does; `\??\WDMIF#<n>#{class guid}` only for a node that has no device id), kept with its state in stage 2's name space. A Win32 program opens `\\.\WDMKIT` and asks the VxD, through `DeviceIoControl`, to open a link or an interface by name; the VxD sends `IRP_MJ_CREATE` to the device and returns a handle of its own, through which the program's later controls become `IRP_MJ_DEVICE_CONTROL` IRPs (buffered and direct, the caller's buffers locked with `_LinPageLock` for direct I/O) and its close becomes `IRP_MJ_CLEANUP` and `IRP_MJ_CLOSE`. The caller's thread waits on a VMM semaphore while a WINWDM thread runs the IRP. A program that opens a device's link with `CreateFile` directly, as on Windows 98, needs that call changed: question 41. The gateway is designed by record 0029 (proposed), which says how each control becomes an IRP, which names a program can reach and what the program changes; where the two differ (record 0029 copies direct I/O through system buffers rather than locking the caller's pages), record 0029 holds.

### 3.13 Windows 3.0, 3.1 and Windows for Workgroups 3.11

The services and the scheduler are the same code. A Windows 3.x platform supplies the platform interface from VMM 3.x (global events and time-outs are in the 3.0 VMM; `_PageAllocate` and `_MapPhysToLinear` too), finds PCI functions through the PCI BIOS or configuration mechanism 1 and keeps a device tree of its own in place of CONFIGMG's, takes its settings from a file in place of the registry, and is driven by a loader client (roadmap task 2.2). Nothing in the services names CONFIGMG, VWIN32 or the registry services; those are behind the platform interface.

### 3.14 For the NDIS translator

Record 0002's NDIS 3.1 translator on Windows 95 hosts NDIS 5 miniports, which are WDM drivers with an NDIS upper edge. What they need of a host below NDIS is what this record builds: the scheduler (DPCs, timers, work items, waits), interrupts through VPICD, DMA and shared memory, the registry, and Plug and Play over CONFIGMG. That record's parts stand on these services through the same platform interface, and nothing here assumes the hosted driver is a WDM function driver rather than a miniport.

### 3.15 What drivers built for Windows 9x rely on

rdc-usb-class-drivers' serial probe (its record 0013, question 189) registers serial ports with VCOMM from inside a WDM driver; for it, and for any WDM driver that tells Windows 9x from NT by what NTKERN gives it, stage 2 holds to three requirements, each to be read in a Windows 95 guest with that probe (rdc-usb-class-drivers `tests/vcomm-probe`) as the test driver:

- **R1, the registry path.** `DriverEntry` receives the devnode's software key in NTKERN's 9x form, `System\CurrentControlSet\Services\Class\<class>\<nnnn>`, with no `\Registry` prefix (section 3.8). The driver's platform check reads that form together with its code selector, which on the VMM is the flat ring-0 selector 28h that stage 2's images run under.
- **R2, VxD calls in the image.** An image may carry `int 20h` VxD-call sites; the VMM rewrites each into an indirect call (`cd 20` into `ff 15`) on its first use. The loader maps images into locked, writable system pages, applies only the image's own base relocations (none fall on a call site's service dword) and never write-protects the image, so those rewrites take place as for a VxD.
- **R3, staying loaded.** A driver that keeps a device object of its own stays loaded across the removal and re-enumeration of its devices: stage 2 keeps every image it has mapped, with its driver object, for the rest of the session, and calls `DriverEntry` once per image; a devnode that names an image already loaded gets `AddDevice` on it. (On Windows 98 SE, NTKERN reloaded an image nothing held, and VCOMM then faulted on stale pointers.)

### 3.16 Windows 95: volatile keys, interface identity, device state, async requests

Windows 95's registry services (`_RegCreateKey`, `_RegDeleteKey`) give no creation disposition, no options and delete by path, so a volatile key cannot be made in the native registry without risking a native key that a program created at the same moment. The maintainers decided (maintainers: "WinWDM-owned in-memory overlay that lives until reboot"):

- **Volatile keys are an overlay.** `ZwCreateKey` with `REG_OPTION_VOLATILE` makes a key in WINWDM's own memory, in `vxd_reg.c`. Native registry data is never created, marked or deleted for it. Drivers see it through WINWDM's `Zw` and `Io` registry calls (create, open, query, enumerate, set, delete; the handle works with `ObReferenceObjectByHandle`); native programs and REGEDIT do not see it, and it is gone at the next start. This is a class B departure (named missing facility: a creation-owned, handle-bound volatile key in the Windows 95, 98 and Me registry). The VMM registry of Windows 98 and Me has no volatile keys either, so the overlay serves every VMM 4.x system the host runs on, and a volatile create there leaves no native key. Every child of a volatile key must be volatile (`STATUS_CHILD_MUST_BE_VOLATILE`); a volatile create at an existing native key is `STATUS_OBJECT_NAME_COLLISION`; a missing parent is `STATUS_OBJECT_NAME_NOT_FOUND` for every `ZwCreateKey`, no intermediate key being made.
- **No migration.** No earlier kit with a native-registry journal was published, so nothing reclaims such keys and the host reads none at start.
- **Key objects.** A key handle is a counted object. `ObReferenceObjectByHandle` with `KernelMode` checks the supplied object type against the object under the handle table's lock, before it takes the reference (a NULL type accepts any); this backend has no validated lookup of the caller's Win32 handles, so a `UserMode` reference is refused with `STATUS_INVALID_HANDLE` before any lookup (record 0029, section 3.14), partial support: the kit's `KS.SYS` on Windows 95 fails a program's event and semaphore registration, a master-clock handle and a nonzero `PinToHandle` until a provider can resolve handles in the originating process; a query or enumeration pins its key; the last dereference of a native key above `PASSIVE_LEVEL` leaves the native close to a passive-level worker.
- **Interface identity.** On Windows 95, `IoRegisterDeviceInterface` stores `SymbolicLink` under `HKLM\System\CurrentControlSet\Services\WinWdm\Interfaces`, keyed by class GUID, device instance id and reference string. Registering the same identity again after a restart returns the saved link and `STATUS_OBJECT_NAME_EXISTS`. Parameters use the registration's `Device Parameters` subkey, with fallback to an existing legacy `DeviceClasses` parameters key. A node without a device id keeps a session-local identity. `IoOpenDeviceRegistryKey` needs a PDO and exactly one of `PLUGPLAY_REGKEY_DEVICE` and `PLUGPLAY_REGKEY_DRIVER` (with the optional profile modifier); any other combination is `STATUS_INVALID_PARAMETER`.
- **`IoInvalidateDeviceState`.** After the requery, `PNP_DEVICE_FAILED` sets `CM_PROB_FAILED_START`, `PNP_DEVICE_REMOVED` and `PNP_DEVICE_DISABLED` drive the surprise-removal path, and a resource-requirements change queues a CONFIGMG reenumeration where an enumerator owns the node. Class B limits, each a missing facility: early CONFIGMG builds without `CM_Set_DevNode_Problem`, no `CONFIG_FILTER` bridge for the native resource rebalance, no native user-interface or disableability update, and no persistent hardware-profile disable on the surprise-removal path. The Windows 95 guest probe establishes a deferred requery at `PASSIVE_LEVEL`. The `PNP_DEVICE_FAILED`, `PNP_DEVICE_REMOVED` and `PNP_DEVICE_DISABLED` transitions remain class B pending guest readings. A removal that finds no memory for its IRPs is kept and retried; the IRPs are taken before any stack is retired.
- **`IoBuildAsynchronousFsdRequest`.** The IRP's system buffer belongs to the caller once a completion routine has stopped completion with `STATUS_MORE_PROCESSING_REQUIRED`, as the MDLs do; `IoFreeIrp` frees only the IRP, and a completion that runs to its end frees the buffer.
- **`IoGetCurrentProcess`** returns one resident system process object: per-process attachment is class C (no per-process mapping on Windows 95). **`HalReadDmaCounter`** for subordinate DMA is class C (no owned, programmed VDMAD channel and VM handle).
- **`IoGetDmaAdapter`** is class B (bound by default): it gives bus-master adapters only (section 3.7). Named missing facility: a subordinate (system) DMA adapter, with the 8237 channel programming through VDMAD that `AllocateAdapterChannel`, `MapTransfer` and `ReadDmaCounter` need for it; slave DMA (`Master` FALSE) is refused with NULL.

## 4. What changes, what stays

- **New:** `src/kernel/vxd_host.h` (the platform interface and the declarations the services share), the services in `src/kernel/vxd_*.c` named in section 6, the platform's thunks in `src/kernel/vxd_plat.asm`, and their host tests in `src/qa`.
- **Changed:** `src/kernel/vxd_loader.c` (its export table joined by the stage-2 tables; resident loading beside the `WK_IOCTL_LOAD` test path, which stays), `src/kernel/vxd.asm` (the control procedure passes `PNP_NEW_DEVNODE`, `Init_Complete` and `System_Exit` to stage 2), `src/kernel/vxd.lnk` and `src/Makefile`.
- **Unchanged:** the kit's control device and its readings, the NT backend, the driver host, the class modules, the user-mode programs.

## 5. How it is tested

- **On the build host** (`make check`): each service's logic against a stand-in platform: the scheduler's waits, timeouts, DPC order, timer expiry and thread ends with threads on host stacks (the test switches them with the host's `ucontext`, each stack 80 KB, 16 KB and 64 KB more for the host's own calls: the VxD's stack switch and its 16 KB stacks are read only in the guests); the registry's path mapping, conversion and `RtlQueryRegistryValues` against an in-memory registry; MDL frames and partial MDLs; PCI configuration against a modelled configuration space, absent bus and slot included; the DMA adapter's transfers and scatter/gather lists; resource lists from CONFIGMG configurations; the Plug and Play manager's start order, relations, vetoed and agreed stops and removals, restart, stale requests and shutdown against a model bus driver and a modelled CONFIGMG (`vmm_pnplife_test`).
- **The build:** `WINWDM.386` built with the toolchain of `docs/testing/vmm-stage-2.md`; every image's imports read against the stage-2 tables (no driver of the three left with a missing name).
- **In guests,** on QEMU (emulator readings, named so): Windows 95 retail (4.00.950) and OSR2 (4.00.1111), `WINWDM.386` resident, `rdcuxhci.sys` on QEMU's `qemu-xhci` and `rdcuehci.sys` on its EHCI, each with a USB device attached; read: the driver started, its root hub started, the device enumerated (its child PDO's hardware id). Then the first stage's readings again, so the kit's own control device is seen unchanged.

## 6. The slices

Each slice is committed with its host tests; the guest readings follow the slices they need.

1. The toolchain and the first stage's image reproduced (`docs/testing/vmm-stage-2.md`).
2. This record and the platform interface.
3. The scheduler: IRQL, DPCs, timers, dispatcher objects and waits, WINWDM threads, work items, time (`vxd_sched.c`).
4. Objects, names, handles and callbacks (`vxd_obj.c`); the hosted I/O manager and power calls (`vxd_hio.c`).
5. Memory, MDLs and register access (`vxd_mem.c`); PCI configuration (`vxd_pci.c`); the DMA adapter (`vxd_dma.c`).
6. The registry (`vxd_reg.c`).
7. The Windows 95 platform: thunks (`vxd_plat.asm`) and glue (`vxd_plat.c`); interrupts through VPICD (`vxd_irq.c`); the loader joined to the new tables.
8. The Plug and Play manager on CONFIGMG and resident loading (`vxd_pnp.c`).
9. Shutdown and power at `System_Exit`.
10. Interfaces for Win32 programs (3.12): design record 0029.
11. The guest readings (section 5).

## 7. Provenance

Everything stage 2 adds is written new for this repository. rdc-usb-windows' `src/ntwdm` (`wdmpnp.c`, Windows 98 SE's start order) and `src/vxd` (its CONFIGMG walk) were read for their order and calls; no code was taken from them, from USBNT, from WINUSB, from xHCI98 or from any Linux-derived file. The Windows 98 SE DDK's headers are the source of the VMM, VPICD, CONFIGMG, IFSMgr and registry facts (service numbers, structure layouts, constants), recorded in `docs/references/README.md`; MinGW-w64's DDK headers give the WDM declarations, as for the rest of the tree. `docs/legal-provenance.md` says so.

## 8. Open points and questions for the maintainers

Each is also in `docs/roadmap.md`, "Open questions", with its options and a recommendation.

- **Question 40:** how a Windows 98 INF, which writes `DevLoader` `*NTKERN`, reaches stage 2 on Windows 95. Decided under the maintainers' standing instruction, an independent review agreeing: (a), the drivers' Windows 95 packages write `*WDMKIT`.
- **Question 41:** Win32 programs that open a hosted device's link with `CreateFile`. Decided under the maintainers' standing instruction, an independent review agreeing: (a), they use WINWDM's controls; section 3.12, which builds that gateway, stays proposed until the gateway is built.

## 9. Technical choices taken as delegated

Taken by the recommended option, recorded as delegated, not as the maintainers' picks:

- D1. WINWDM's own cooperative threads, not VWIN32's ring-0 threads (3.2).
- D2. IRQL as a variable; spin locks raise it without masking; only what the ISR shares masks interrupts (3.2).
- D3. Pool from the VMM's locked heap; contiguous memory below the caller's limit and never above 4 GB (3.5).
- D4. Identity map registers (3.7).
- D5. The driver's `RegistryPath` is its devnode's software key, as on Windows 98 (3.8).
- D6. Driver files under `SYSTEM32\DRIVERS`, then `SYSTEM` (3.9).
- D7. The translated interrupt vector is the IRQ number and the translated level 27 less the IRQ, NT's PC HAL's device IRQL, as stage 2's own convention between its start IRP and `IoConnectInterrupt` (3.6).
- D8. Shutdown sends `PowerSystemShutdown` to each started stack, children first, with a 5-second bound (3.10).
- D9. Win32 access through the VxD's own `DeviceIoControl` gateway (3.12), with question 41 for programs that cannot change.
- D10. Above DISPATCH_LEVEL every interrupt is masked, not only the hosted IRQs (3.2).
- D11. ASCII only at the registry boundary, the RTL string routines giving `?` (3.8).
