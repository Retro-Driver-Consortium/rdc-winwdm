# 0005 - The WDM 1.10 import surface on both backends

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), as it stood when it was merged into `dev`, the independent review held before the merge agreeing: it came, with every change it has had, by the merge `8521808`, whose message says "an independent review found no remaining defect". A later change is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"); section 3.8 and the rows of section 3.6 that name it, its third part, are such a change, agreed so, an independent review agreeing with the design. Its choices were taken by the recommended option and are recorded as delegated (section 6), not as the maintainers' picks. Section 3.7 and what sections 3.3 to 3.6 say of it are its second part; section 3.8 and the rows of section 3.6 that name it are its third. Section 3.9 is a later change, agreed so, an independent review agreeing with it. Section 3.3's paging line, amended for record 0122 (`WDMHOST.SYS`'s section locks and paging for hosted images), is a later change agreed so, independent reviews of record 0122 agreeing with it.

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

- **WMI:** nothing on these systems collects data. `IoWMIAllocateInstanceIds` gives numbers per GUID and never twice, its records in memory that is never paged and nothing of the caller's touched under the lock, which on NT is a spin lock; `IoWMISuggestInstanceName` gives the device's description, the link, or both joined by `_`; `IoWMIWriteEvent` fails, which leaves the event the caller's.
- **`KeSaveFloatingPointState`** is served at `DISPATCH_LEVEL` on Windows 95 (record 0184) and on the NT 3.1 to 3.51 kernels record 0183 verifies; elsewhere it refuses (`STATUS_ILLEGAL_FLOAT_CONTEXT`), on Windows 3.x always; NT 4.0 exports its own. A driver must look at the answer (question 43).
- **`ExSetTimerResolution`** has a real effect on Windows 95 with the 1.20 opt-in or the own KMDF route on, through the VTD (record 0184), and on the NT 3.5 to 4.0 kernels record 0183 verifies; elsewhere it answers the clock's period and changes nothing.
- **Paging:** a hosted image is never paged: the sections lock and unlock at no cost (`MmLockPagableSectionByHandle` too, which NT 3.1 and 3.5 and Windows 95 lack and the shared service table supplies), `MmPageEntireDriver` gives back its argument on the VMM backend, but on Windows 95 the base of the hosted image that holds the address, or NULL (record 0187) (the host's, as found, gave none). On NT, amended for record 0122: `WDMHOST.SYS` serves the section locks, `MmPageEntireDriver` and `MmResetDriverPaging` (and NT 3.5 to 4.0's `MmLockPagableImageSection`) for a hosted image itself, `MmPageEntireDriver` giving back that image's base as the kernel's routine gives its own image's, since the kernel's routines look the address up in the kernel's module list, where a host-mapped image is not, and fault (NT 4.0 with the Windows 7 MT7612U driver); an address or handle in a native image goes to the kernel's own routine of that name where the kernel exports it; a lock name the kernel exports only as a macro goes to its image lock, else its data lock; for a native address `MmPageEntireDriver` and `MmResetDriverPaging` each go to the kernel's own export of that name, the address answered or nothing done where the kernel lacks it; a kernel with no section lock at all has the address answered for a lock, and the handle routines do nothing there, no handle it never made handed to it (`src/host/hkernel.c`, host test `src/qa/hsection_test.py`).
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
- **`KeQueryPriorityThread`** (no release exports it, and none has a documented service that gives a priority without setting one): the priority is read from the thread object. Setting it and setting it back, as this record first had it, is seen by another processor, which may run the thread meanwhile or change its priority between the two; looking for the byte that follows priorities given to a thread, as it had it next, can take another byte that followed them. The place is an internal of each kernel that no header documents, so it is read from the kernel's own file: `KeSetPriorityThread`, whose documented answer is the former priority, loads it (`movsx`) from the thread it is given. The host has a table of those kernels, each known by its image's time stamp and checksum: NT 3.1 (two files, 1CDh), 3.5 (1A1h), 3.51 (2Fh), 4.0 (33h, the uniprocessor's and the multiprocessor's). At the host's start, at PASSIVE_LEVEL, the place is verified on a waiting thread of the host's own. For any other kernel (a service pack's, the multiprocessor ones of 3.1 to 3.51) or where the place does not verify the service answers 0, which is no thread's priority, and the log says so.
- **`RtlRaiseException`:** `ExRaiseException` on 3.51. On 3.1 and 3.5, below DISPATCH_LEVEL, the whole record is dispatched over the thread's own chain of handlers by the dispatcher of record 0007, `ExRaiseStatus` with the record's code only when no handler takes it; at DISPATCH_LEVEL and above `ExRaiseStatus` with the code alone (record 0185, section 3.3).
- **`MmProbeAndLockProcessPages`:** the current process's pages; another process's raise `STATUS_NOT_SUPPORTED`, since a probe that raises while attached would leave the thread attached. Now (a later change): another process's pages are probed and locked attached to that process, at `APC_LEVEL` or below, either on the caller's own thread or, where the kernel gives no way to know the thread's process (NT 3.1) or the caller is already attached, by a thread of the host's that the caller waits for; a raise inside the probe is carried back to the caller after the detach (`mmProbeAndLockProcessPages` in `src/host/hwdm.c`). For another process's pages it raises `STATUS_NOT_SUPPORTED` above `APC_LEVEL`, and when the call would queue the probe to the host's probing thread and wait for it from that same thread; when that thread could not be started the host withholds the name (`WhProcessProbeAvailable`, `src/host/hexport.c`); the current process's pages go to the kernel's `MmProbeAndLockPages` as before. A raise carried back after the detach has its top-level record (its nested-record pointer cleared) where the kernel exports `ExRaiseException` (NT 3.51 and 4.0), its status alone before that.
- **`IoOpenDeviceInterfaceRegistryKey`:** a `Device Parameters` key under the interface's entry in the host's key. Now (a later change): the entry of an interface registered for a device with a key that outlasts it is kept across starts, only its `Target` and `Enabled` values cleared; only the entry of a transient registration, one for a node with no such key, is deleted at the start (`resetInterfaces` in `src/host/hpnp.c`).
- **`ExEventObjectType`, `ExSemaphoreObjectType`** where not exported: the kernel's own type, read and verified at the host's start on the kernel images record 0185 lists (its section 2.3); on another image a type of NULL, which the system's `ObReferenceObjectByHandle` does not check. `IoCreateNotificationEvent` uses it, and on NT 3.1, which has no `ZwCreateEvent`, `NtCreateEvent`.

### 3.6 What is left

**By name, the driver host:** nothing; every name of the 1.10 library resolves on the four releases.

**By name, the VMM backend:** nothing now; every name of the 1.10 library is supplied (354 of 354, `python3 -I -B qa/wdm_level_surface.py levelcheck`, whose surface rows are `docs/testing/wdm-120-surface/wdm120-surface.csv`). These are the names of the backend's export tables: when the 1.7 branch began, the Windows 95 loader refused `MmPageEntireDriver`, `MmResetDriverPaging`, `RtlAssert`, `KeSaveFloatingPointState` and `KeRestoreFloatingPointState` before it searched them (`src/kernel/vxd_loader.c`); design record 0187 now serves the first two and record 0184 the floating-point pair, and the loader still refuses `RtlAssert`. The level the backend reports by default stays Windows 98's 1.0 (`WK_WDM_IMPLEMENTED`, `src/kernel/vxd_host.h`); the opt-in levels of records 0042 and 0083 are reported only where they are set. The table below is what this section first said, kept as it was written: of the 23 names this record began with, the 13 of section 3.7 came first; the five file names followed by record 0008, with the file worker of record 0021; the five structured-exception names followed by record 0007's later steps (`WkSehExports` in `src/kernel/vxd_sehx.c`, the dispatcher in `src/kernel/wkseh_disp.c`), read on Windows 95 OSR2.1 in QEMU (`docs/testing/vmm-seh-load-check.md`, sections 9 to 11). The loader no longer refuses an image for importing one of the ten.

| Group | Names | Why not yet |
|---|---|---|
| Structured exceptions | `ExRaiseStatus`, `RtlRaiseException`, `RtlUnwind`, `ProbeForRead`, `ProbeForWrite` | a driver's compiler keeps its chain of handlers at FS:[0]. Read on Windows 95 OSR2, in a hosted thread: FS is 30h, the flat segment of base 0 (`docs/testing/wdm-110-surface.md`, section 4.6), so that FS:[0] is linear address 0, the interrupt vectors of the current virtual machine. A hosted image's `__try` would write there, and does so today without a word where it compiles one in. What is needed first: a segment of WINWDM's own in FS at every entry into hosted code (threads, DPCs, interrupt routines, CONFIGMG's and stage 1's callers) and the VMM's put back at every leaving, interrupts of either between; then the chain a thread's own; then the two raises and the unwinding; last the VMM's faults (`Install_Exception_Handler`, by address range). Supplying the raises without it would send an exception through the interrupt vectors |
| Files | `IoCreateFile`, `ZwCreateFile`, `ZwReadFile`, `ZwWriteFile`, `ZwQueryInformationFile` | a file of the system's is IFSMgr's ring-0 service, which may wait for what the code the pass interrupted holds. The loader calls it once, at the end of the system's start; a driver may call at any time, so it needs a thread of the VMM's own to run in, as its own work. The half that opens a hosted device by name would be refused its other half at run time, so neither is supplied |

**By behaviour,** read against the 98 Second Edition DDK's documentation (`HELP_WIN98DDK.CHM`), the one of the kits at hand that documents these names (the Windows 2000 DDK's own documentation is not held; `docs/references/README.md`):

| Where | What is documented | What is done |
|---|---|---|
| VMM | `IoRegisterDeviceInterface` again gives the existing interface; a reference string is part of the name; a PDO that is none gives `STATUS_INVALID_DEVICE_REQUEST` | done (section 3.7); it made a second interface, dropped the string and took any pointer |
| VMM | `IoReportTargetDeviceChange` tells the registrants, and refuses a system event | done; it succeeded and told nobody |
| VMM | `ZwEnumerateKey`'s three forms | done; it had the basic one |
| VMM | a hardware profile's change | on Windows 95 a registration is told of the query, the change and the cancellation, in the order CONFIGMG's broadcasts came and never from inside WINWDM's hook of them, though perhaps while a broadcast is still going to others; a refusal of the query is logged and does not stop the change (record 0185, section 4.3). On Windows 3.x a registration is taken and never called |
| NT | a notification's routine may register and unregister | done (section 3.7); the list was walked and changed with no lock, and an entry freed under its caller |
| NT | an interface's link is opaque and another name refused | done; any text of 15 characters or more was read as a link, of interface 0 when it had no digits |
| NT | `IoGetDeviceInterfaces` lists every match, and refuses a PDO that is none | done; a list past 2,048 characters was cut, and a wrong PDO got an empty one |
| NT | target devices: a query before IRP_MN_QUERY_REMOVE_DEVICE, which a registration may refuse, the cancellation after IRP_MN_CANCEL_REMOVE_DEVICE, the completion before IRP_MN_REMOVE_DEVICE and, for a surprise removal, with no query before; `IoReportTargetDeviceChange` tells the registrants | done (section 3.8); a registration was taken and never called, and `IoReportTargetDeviceChange` told nobody |
| NT | hardware profiles | a registration is taken and never called: no NT release of the scope changes its profile while it runs (record 0185, section 4.4) |
| NT | `IoOpenDeviceInterfaceRegistryKey`'s key is not volatile | it was in the host's `Interfaces` key, which the host emptied at each start. Done (a later change): a registration for a device with a lasting key keeps its entry and so its key; a transient one's is deleted at the start (section 3.5) |
| Both | idle detection, `PoSetDeviceBusy` | done (record 0185, section 1): a counter for each device, one second a tick, and a device power request at the performance time-out |
| Both | `IoReportTargetDeviceChangeAsynchronous` | not a name of 1.10's `wdm.lib`; the NT host has it (section 3.8), the VMM backend not |

Not read against documentation: the other names supplied before this record, and the answers section 3.3 refuses; `IoIsWdmVersionAvailable` on the VMM backend.

### 3.7 The second part: 13 names on the VMM backend, and notification on both

- **Registry** (`vxd_reg.c`): an open key is a record of its platform handle and its place, which the platform does not tell of a handle. `ZwQueryKey` gives a key's own name, and the counts and lengths in NT's terms, without class, title or write time, which Windows 95 does not keep. `ZwDeleteKey` refuses a key with subkeys, which `_RegDeleteKey` would take along, and a root; every handle to the deleted key is invalid from then on.
- **Directories** (`vxd_obj.c`): the name space is flat, so a directory is a name of its own kind. What a driver gets is the handle, the collision, names relative to it, `OBJ_OPENIF`, and the name's life: until its last handle closes, or for a permanent one until `ZwMakeTemporaryObject` and then that. NT's own directories are there. A device's name does not need its directory.
- **Sections** (`vxd_wdm.c`): `\Device\PhysicalMemory` alone. The offset goes down to 64 KB as documented and the view grows by as much. The VMM maps physical memory and does not unmap it, so the mapping of a view let go is kept, and serves a later view whose range it contains, one open view at a time (record 0185, section 5.3). A view is at a system address, for ring 0: no program is given one.
- **`IoAllocateAdapterChannel`** is the adapter's operation, for an adapter `IoGetDmaAdapter` gave.
- **Device interfaces** (`vxd_pnp.c`): an interface is its device's id, its class and its reference string; registered again it is the same entry and link, also when its device has come back. A device's removal takes its interfaces' names away before its PDO goes, which nothing did. The link is `\??\<device id, # for \>#{class guid}[\<reference>]`, stable across boots (`WDMIF#<n>#{guid}` only for a node without a device id), and the registration is kept by device instance, class and reference. On Windows 95, the registration and its parameters use the registry paths in record 0004, section 3.16.
- **Notification** (`kernel/wdmnotify.c`, both backends): a walk holds the registration it calls and not the lock. Unregistering does not wait, on either backend: the registration is told of nothing that begins afterwards, a call under way in another thread may still return after it, and the entry is freed when the last such call has. A registration holds its driver's object until it is freed. A registration is not told of what happened before it, so that one asking for existing interfaces is told of each once. An interface's change is told later and in order, never inside the driver's `IoSetDeviceInterfaceState`: on the VMM backend in the PnP thread, on NT in a thread of the host's (question 46). The memory of an arrival's notice, and of the removal's that will follow it, is taken before the interface is enabled: where there is none the enabling is refused whole (`STATUS_INSUFFICIENT_RESOURCES`), and the disabling, which a removal does not ask, takes none. A notice that finds no memory to be kept for a registration still being told of what exists goes back to its place and is told again after a while, not twice to anyone. The NT host does not load without the thread that tells. An arrival made before its device's start has completed, in `AddDevice` or in the start itself, is held until it has, and dropped when the device goes first. On the VMM backend a target device's removal is asked before its stack is, a refusal is CONFIGMG's answer, and those asked hear of the outcome (`REMOVE_CANCELLED`, `REMOVE_COMPLETE`).

### 3.8 The third part: target devices on the driver host

What section 3.6 left on NT for target devices, in `src/host/hbus.c` and `hkernel2.c`, over the registrations of section 3.7. What is documented is read from the 98 Second Edition DDK's `HELP_WIN98DDK.CHM`: the pages of `IoRegisterPlugPlayNotification`, `IoReportTargetDeviceChange`, `IoReportTargetDeviceChangeAsynchronous` and `TARGET_DEVICE_CUSTOM_NOTIFICATION`, and sections 4.2, 4.4.1 to 4.4.4 and 4.6 of its chapter on notification.

- **The target** is the node of the host's tree whose stack holds the file object's device, any device of the stack, as the VMM backend takes it. A registration keeps the node's number, which the host never gives twice, and no pointer to the node: a node freed while a driver is still registered leaves nothing for a later walk to reach. A file object of a device outside the host's tree, one of the system's own drivers, is registered as before and never told: the host knows nothing of that device's removal, and sends no Plug and Play request to a driver of the system's to find out.
- **An orderly removal** (`HOSTCTL eject`): for each started node of the subtree, children first, those registered on it are asked (`GUID_TARGET_DEVICE_QUERY_REMOVE`) before its stack is sent IRP_MN_QUERY_REMOVE_DEVICE (4.4.2). A refusal by one of them refuses the removal: that node's stack is not asked, those asked of it are told of the cancellation by the shared code, and each node that agreed before gets IRP_MN_CANCEL_REMOVE_DEVICE and then `GUID_TARGET_DEVICE_REMOVE_CANCELLED`, the notice after the request as 4.4.4 has it. A stack's refusal is answered the same way, the refusing node's own cancellation after the others'. When the removal goes ahead, a node's registrations are told `GUID_TARGET_DEVICE_REMOVE_COMPLETE` before its IRP_MN_REMOVE_DEVICE (4.4.3), also where that request is held for open handles below and sent later.
- **A surprise removal** (a bus driver no longer reports the device): the registrations are told of the completion with no query before it (4.4.3), right after the node's IRP_MN_SURPRISE_REMOVAL and before the host looks for handles still open on the subtree. The documentation does not place the notice against that request; after it, the stack has been told that its hardware is gone before a driver closes its handle. Before this part, a driver that held a handle open on a surprise-removed device was never told to close it, and the host held the final IRP_MN_REMOVE_DEVICE for that handle, looking again every second (record 0003); a driver that closes its handle in its routine, as 4.4.3 asks, now lets it go.
- **Once a life:** a node's registrations are told of a removal's completion once between a start and its next removal, so that a node surprise-removed is not told again at its IRP_MN_REMOVE_DEVICE. A node removed on request and started again (`HOSTCTL restart`) is told again at its next removal; a registration made before is still on it, as a registration stays until its driver takes it away, which 4.4.3 asks a driver to do at the completion. A restart that fails tells the node's registrations before its IRP_MN_REMOVE_DEVICE.
- **Where the routines run:** at PASSIVE_LEVEL, in the thread that holds the host's PnP lock for the removal: HOSTCTL's request (`eject`, `restart`, `rescan`), or the system worker that runs the host's PnP work, as for a departure. The PnP requests of the same paths are already sent there, so a routine runs where a driver's IRP_MN_QUERY_REMOVE_DEVICE runs. No spin lock of the tree is held. The PnP lock is taken by the host's PCI walk, by HOSTCTL's requests (`tree`, `eject`, `restart`, `rescan`), by the WINUSB bridge's start of a USB device (`WhPnpStartUsb`), by the host's PnP worker, which tries it without waiting, and at the system's shutdown, which waits for it 10 seconds at most; no service in the host's tables of names takes it. A routine may register, unregister its own registration among others (section 3.7), open and close the device and call `IoReportTargetDeviceChange`; a routine that waits for a thread waiting for the PnP lock does not return, which is the "must not block" of 4.2.
- **`IoReportTargetDeviceChange`:** on any device of a node's stack, as on the VMM backend; on another device `STATUS_INVALID_DEVICE_REQUEST`. The structure is checked by the shared code, as on the VMM backend: a system event is refused with `STATUS_INVALID_DEVICE_REQUEST`, a structure shorter than its fixed part (through `NameBufferOffset`, 28 bytes on x86; checked before any later member is read) or with a file object in it with `STATUS_INVALID_PARAMETER`; each registration is called with its own file object in the structure, which is given back with none. It runs in the caller's thread and takes no lock of the host's.
- **`IoReportTargetDeviceChangeAsynchronous`** (not a name of 1.10's `wdm.lib`; the host had it, telling nobody and never calling the caller's routine): up to DISPATCH_LEVEL, checked at the call as the synchronous form is, the structure copied, its `Size` bytes into memory that is never paged, so that the caller may free its own once the call returns, and queued. The host's PnP work tells the queued events in order, with the PnP lock held, each followed by the caller's routine with its context at PASSIVE_LEVEL. The routine is called as `__stdcall`: the Windows 2000 DDK's `wdm.h` declares it with no convention and its `bin/i386mk.inc` builds with `/Gz`, and mingw-w64's `wdm.h` declares it `NTAPI`. Since a PnP request is sent with the lock held, an event a driver queues while it handles IRP_MN_REMOVE_DEVICE or IRP_MN_SURPRISE_REMOVAL is told after that request has returned, as the routine's page says. Without memory for the copy the call fails with `STATUS_INSUFFICIENT_RESOURCES` and nothing is queued.
- **Left:** hardware profiles, which do not change while NT 3.1 to 4.0 run (section 3.6). A query is not refused for handles still open on the device once the routines have answered, which 4.4.2 says the PnP manager does ("If handles remain open on the device, the PnP Manager cannot remove the device"). The VMM backend tells of a removal's completion after the node's IRP_MN_REMOVE_DEVICE (`removeNode` in `src/kernel/vxd_pnp.c`), not before it as 4.4.3 has it; it is not changed here.

### 3.9 FSD request builders on the driver host

For NT 3.1 to 4.0, the hosted `ntoskrnl.exe` lookup in `WhResolveImport`
binds `IoBuildSynchronousFsdRequest` and `IoBuildAsynchronousFsdRequest`
to host overrides before reading the kernel's exports. The wrappers call
their respective kernel routines through WDMHOST's own imports. This keeps
the system's IRP allocation, status block, and synchronous event and
thread-queue handling. Windows 2000 and later use the native exports.

The Windows 2000 DDK's `wdm.h` declares the optional StartingOffset for
both builders. The kit's x86 build uses the stdcall convention.
The old asynchronous builder copies the offset through the pointer on
the paths used for reads, writes, PnP and power. The synchronous
builder calls it. For every major function, pass a local zero LARGE_INTEGER
when the caller supplies NULL and pass a supplied pointer through unchanged.
For reads and writes this gives hosted device stacks byte offset zero.

On the x86 NT 3.1, 3.5, 3.51 and 4.0 SP1 images inspected, flush and shutdown
skip buffer processing. PnP and power reach it even with a NULL buffer and
zero length: buffered devices request a zero-byte pool allocation and
direct-I/O devices still reach MDL allocation and, on success, page probing.
For a zero-length PnP or power request, pass a NULL buffer to the system
builder on the bufferless flush path, even if the caller supplied a buffer.
Restore the caller's major function in the next stack location on success.
The synchronous builder records its event and the calling thread for the completion in the same way
for these majors. The caller supplies the PnP or power parameters before
sending the IRP.

The native test covers the offset and major function selection. The image
import check covers the two added kernel imports. A guest reading will
exercise the failing PnP start path and verify the returned IRPs on a
direct-I/O device.

## 4. What changes, what stays

New: `src/kernel/wdmrtl.c`, `wdmrtl.h`, `wdmsvc.c`, `wdmsvc.h`, `vxd_wdm.c`, `src/host/hwdm.c`, and the tests of section 5; with the second part `kernel/wdmnotify.c`, `wdmnotify.h` and `host/hpure.h`; with section 3.9, `src/host/hfsdpure.h` and `src/qa/hfsdpure_test.c`. Changed: the loader's and the host's lookup order's tail, `vxd_mem.c` and `vxd_reg.c` by one service each, `hkernel2.c` and `hpnp.c` as section 3.5 says, `hkernel.c` losing its formatter. A name an image resolved before resolves to the same routine, but for the formats on NT 3.1 to 3.51, the VMM backend's remove locks, the critical region on NT 3.1, and, with the second part, what the rows of section 3.6's second table say was done. With the third part: `host/hbus.c` and `hkernel2.c` as section 3.8 says, `kernel/wdmnotify.c` with the structure's checks as a routine of their own (`WkNotifyCustomCheck`), which the VMM backend calls as before; the test driver `WKBUS.SYS` (`src/qa/bus_test.c`) and `HOSTCTL.EXE` with the steps of section 5. Section 3.9 also changes the binding of both FSD builders on the driver host. The images' versions, names and reported levels stay.

## 5. How it is tested

- **Host tests** (`make check`): `wdmrtl_test` (the portable run time), `vmm_wdm_test` (sections 3.3 and 3.4 over the real scheduler, objects and I/O manager), `vmm_reg_test` (the registry services), `vmm_obj_test` (directories), `vmm_dma_test`, `vmm_mem_test` (`MmProbeAndLockProcessPages`), `vmm_pnplife_test` (interfaces and notification over the real Plug and Play manager), `wdmsvc_test` (the shared services with real threads, and paged memory that cannot be touched under the lock), `hpure_test` (the host's links), the surface tool's self-test, and `src/qa/hfsdpure_test.c` (offset selection and zero-length PnP and power requests with and without a supplied buffer).
- **Names:** `wdm_level_surface.py cover` for the VMM backend, `host_resolve.py` for the host on each NT release.
- **Guests, on QEMU:** `WKW110.SYS`, a driver that imports all 354 names and calls a selection through its own import table, under the host on NT 3.1, 3.5, 3.51 and 4.0, with the host's own self-test; on Windows 95 the same driver, which stage 2 must refuse naming what is left, and `WKW110V.SYS`, the same checks with the names stage 2 supplies. The structured exceptions are in `WKW110.SYS`, taken by a frame of the thread's own chain as a compiler's `__try` has it. NT 4.0 with its multiprocessor kernel and two processors as well.
- **The third part, on QEMU** (read: `docs/testing/wdm-110-notify.md`, sections 1 to 7; on NT 3.1 a child added after the bus's start could not be made, so its steps were read on the children made at the start): `WKBUS.SYS`'s control device watches its children as a driver that opened them would (`HOSTCTL busctl watch`, `veto`, `custom`, `async`, `refuse`), under the host on NT 3.1, 3.5, 3.51 and 4.0: a surprise removal with the file open, a refusal by a registration, a refusal by the stack, an orderly removal, custom events of both forms and what `IoReportTargetDeviceChange` refuses, each read from the host's log and the driver's lines in it; and the same steps under the host as it was before, on NT 4.0. `vmm_pnplife_test` checks the structure's refusals through the VMM backend. The host's side has no host test: `hbus.c` runs only over the NT kernel.

The record is `docs/testing/wdm-110-surface.md`; the third part's readings are `docs/testing/wdm-110-notify.md`.

## 6. Questions

Each is also a numbered question of `docs/roadmap.md`; taken as recommended, delegated.

- **42:** `ExGetPreviousMode` on NT 3.1 to 3.51; an independent review agreed.
- **43:** `KeSaveFloatingPointState` where it is refused; an independent review agreed.
- **46:** in whose thread an interface's change is told on NT; changed after an independent review, which agreed the change.
- **47:** a thread's priority where the kernel does not give it; changed after an independent review, which agreed the change.
