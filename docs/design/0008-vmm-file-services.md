# 0008 - Files for hosted drivers on Windows 95

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed; design only, no code. Agreed under the maintainers' blanket decision once an independent review agrees it (`AGENTS.md`, "How work is done"; roadmap question 11). Its choices are taken by the recommended option and recorded as delegated (section 7), not as the maintainers' picks.

## 1. What this record is

Record 0005, section 3.6, left five names of the WDM surface unsupplied on the VMM backend, the group "Files": `IoCreateFile`, `ZwCreateFile`, `ZwReadFile`, `ZwWriteFile` and `ZwQueryInformationFile`. They are names of the floor as well as of WDM 1.10, so a driver that imports one is not started on Windows 95 today (record 0005, section 3.6: "the loader refuses an image that imports one"). This record supplies them, on the Windows 95 platform of record 0004, for both halves of what they open: a file of the system's, through IFSMgr's ring-0 file services, and a device stage 2 hosts, through its own I/O manager (roadmap tasks 1.3 and 1.4, the VMM share; task 3.2).

The reason record 0005 gives for leaving them: "a file of the system's is IFSMgr's ring-0 service, which may wait for what the code the pass interrupted holds. The loader calls it once, at the end of the system's start; a driver may call at any time, so it needs a thread of the VMM's own to run in, as its own work. The half that opens a hosted device by name would be refused its other half at run time, so neither is supplied." Section 3 gives each of those its answer.

Windows 3.0, 3.1 and Windows for Workgroups 3.11 are not covered: they have no client for the loader yet (roadmap task 2.2), and the platform service this record rests on is VWIN32's. On those systems the five names stay unsupplied, as now. The driver host on NT is not touched: NT has the names.

## 2. What it rests on

- **IFSMgr's ring-0 file services:** `IFSMgr_Ring0_FileIO`, service 32h of IFSMgr (device 0040h; `INC_WIN98_IFSMGR.INC`, SHA-256 `1c3ab49e88b8a52a3a1c61786acbe98cbeabe6d7ac36fd79e032b59deed773a0`), its function codes `R0_OPENCREATFILE` D500h, `R0_READFILE` D600h, `R0_WRITEFILE` D601h, `R0_CLOSEFILE` D700h, `R0_GETFILESIZE` D800h and `R0_FILEATTRIBUTES` 4300h, the open's `ACCESS_`, `SHARE_`, `OPEN_FLAGS_` and `ACTION_` values and the `R0_NO_CACHE` flag (`INC_WIN98_IFS.H`, SHA-256 `52f04543122759b2dd035652735802850ecbebdad7cefc4e3b188ec7021ecbb8`). The registers of each function are from the page "IFSMgr_Ring0_FileIO" of `HELP_OTHER.CHM` (SHA-256 `e9c3e8ec6e5042661dbd6c04dd762238a33ece80b295013c1f9a37cd5e283d6f`, member `storage_60kx.htm`): the open as INT 21h function 6Ch, with BX the open mode, CX the attributes, DL the action, DH the ring-0 flags, ESI the path, and on return AX the handle and CX the action taken; a read or write with EBX the handle, ECX the count, EDX the position and ESI the buffer, and on return ECX the bytes moved; the size in EAX; on any error the carry flag set and AX the error. `R0_OPENCREATFILE`, as against `R0_OPENCREAT_IN_CONTEXT`, opens "in an independent context, so that handle is globally accessible from any VM" (the same page).
- **A thread of the VMM's own:** `_VWIN32_CreateRing0Thread`, the twentieth service of VWIN32 (device 002Ah; `INC_WIN98_VWIN32.H`, SHA-256 `6cb11cc1c498bd920d13a443179b2f07d8146792e5b1b521125f36b82239d651`; `INC_WIN98_VMM.H`, SHA-256 `1c8a6f7637ffa7ba97b095cc543c6bb89092bbc41fa32b5a980870e219fc6727`, for the device id), documented as creating "Win32 threads that execute only at ring 0, which allows the use of Win32 blocking functions", with ECX the stack size, EBX the start, EDX its argument and ESI FALSE or the address of a procedure called if an asynchronous create fails (`HELP_OTHER.CHM`, member `kernel_4flf.htm`). The kit is Windows 98 Second Edition's; that Windows 95's VWIN32 serves it is **not read**, and section 3.2 detects it rather than assume it.
- **The calling forms of the five names** and of `FILE_STANDARD_INFORMATION`, `FILE_POSITION_INFORMATION` and `FILE_BASIC_INFORMATION`: the Windows 2000 DDK's `wdm.h` (`docs/references/README.md`). **Their documented behaviour:** the Windows 98 Second Edition DDK's `HELP_WIN98DDK.CHM` (`docs/references/README.md`), the pages of `ZwCreateFile`, `ZwReadFile`, `ZwWriteFile` and `ZwQueryInformationFile`, each of which says its callers "must be running at IRQL PASSIVE_LEVEL"; `ZwReadFile`'s says the I/O manager keeps the current position only for a handle opened with `FILE_SYNCHRONOUS_IO_ALERT` or `FILE_SYNCHRONOUS_IO_NONALERT`, that only then may `ByteOffset` be NULL or `FILE_USE_FILE_POINTER_POSITION`, and that a read begun beyond the end of the file "returns an error". No page for `IoCreateFile` was found in it.
- **Record 0004's model** (section 3.2): hosted code runs in WINWDM threads switched by a dispatch pass that is a VMM global event, DPCs in the pass, ISRs in VPICD's handler; a WINWDM thread that waits parks and the pass goes on. `WvKeInsertQueueDpc` masks interrupts for its list and asks for a pass, so any ring-0 context may queue a DPC (`src/kernel/vxd_sched.c`).
- **What is there now:** the loader's own reads of an image (`src/kernel/vxd_pnp.c`, `loadImage`, through `WkFileOpen`, `WkFileSize`, `WkFileRead` and `WkFileClose` of `src/kernel/vxd_plat.asm`); file objects for hosted devices, made by `IoGetDeviceObjectPointer` with `IRP_MJ_CREATE` and given `IRP_MJ_CLEANUP` and `IRP_MJ_CLOSE` when their last reference goes (`src/kernel/vxd_hio.c`); the handle table and `ZwClose` (`src/kernel/vxd_obj.c`); the name space of `\Device` names and links (`WkNameResolve`).

## 3. The design

### 3.1 The shape

A new module, `src/kernel/vxd_file.c`, supplies the five names. It is written against the WDM declarations, `vxd_host.h` and three new platform functions (section 3.2), so that it builds for the VxD and for a host test with a stand-in platform, as the other stage-2 modules do. Its export table, `WkFileExports`, joins the loader's lookup with the others (`WkLoaderLookup`).

`ZwCreateFile` and `IoCreateFile` take the name the object attributes give. A name that resolves in stage 2's name space (`WkNameResolve`), or one relative to a file handle of a hosted device, is the second half (section 3.6); any other name is taken as a path of the system's (section 3.3). Either way the caller gets a handle to a file object of stage 2's (`WK_OBJECT_FILE`), and `ZwReadFile`, `ZwWriteFile`, `ZwQueryInformationFile` and `ZwClose` act on the file object the handle names.

### 3.2 The file worker: a thread of the VMM's own

Every call into IFSMgr is made by one thread of the VMM's own, the file worker, and never by a WINWDM thread or in the dispatch pass. A WINWDM thread that calls one of the names fills a request (what to do, the IFS handle, the buffer, the position), queues it, and waits on the request's event; while it waits, the pass runs every other thread, DPC and timer. The worker takes requests in arrival order, makes the IFSMgr call, which may block it for as long as the file system needs, writes the result into the request and queues the request's DPC; the DPC, in the pass, sets the event, and the WINWDM thread runs on. So a file system that waits for the code the pass interrupted, or for a hosted driver (a hosted disk's driver, whose IRPs the pass completes), waits in the worker and not in the pass, which is what record 0005 said was needed.

The platform gives three functions, declared in `vxd_host.h` beside the others:

- `BOOLEAN WkPlatFileWorkerStart(VOID (*serve)(VOID))`: start the worker, which calls `serve` each time it is woken; FALSE when the platform has none.
- `VOID WkPlatFileWorkerWake(VOID)`: wake it (callable from a WINWDM thread; it does not block).
- `ULONG WkPlatFileCall(WK_FILE_CALL *call)`: one IFSMgr ring-0 call in the registers `call` holds, returning the carry flag and the registers IFSMgr gives back; only the worker calls it.

On Windows 95 the worker is a ring-0 thread of VWIN32's, `_VWIN32_CreateRing0Thread`, waiting on a VMM semaphore (`Wait_Semaphore`) that `WkPlatFileWorkerWake` signals (`Signal_Semaphore`). It is created at `Init_Complete`, which the VxD's control procedure already takes (`src/kernel/vxd.asm`), asynchronously (ESI the failure procedure), so that the message does not wait for it; that VWIN32 serves the call by then is inferred (every VxD has had its `Device_Init` before `Init_Complete`) and read by the first guest reading (section 5). Before the service is called the platform reads VWIN32's DDB (`Get_DDB`) and calls it only when `DDB_Service_Table_Size` counts it; where it does not, or the create fails, there is no worker, the log says so once, and the five names answer `STATUS_NOT_SUPPORTED` (section 3.7). Detect, do not assume (`AGENTS.md`).

The host test's platform makes the worker a host thread and the IFSMgr calls calls on a table of files in memory, with the errors IFSMgr gives.

### 3.3 Opening a file of the system's

**The name.** NT's names are turned into a path of the system's as follows, and anything else is refused with `STATUS_OBJECT_PATH_NOT_FOUND`: `\??\X:\...` and `\DosDevices\X:\...` give `X:\...`; `\SystemRoot\...` gives the Windows folder (`Get_Config_Directory`, as `WkWindowsDirectory` gives it) followed by the rest, word for word (no `System32` is turned into `SYSTEM`; a driver that names `\SystemRoot\System32\...` gets the folder of that name, which a Windows 95 with WDM drivers installed has). The name must be ASCII and its path at most 259 bytes, else `STATUS_OBJECT_NAME_INVALID`: which code page IFSMgr reads a ring-0 path in is **not read**, and a name in ASCII is the same in both. `RootDirectory` must be NULL for a file of the system's, else `STATUS_INVALID_PARAMETER`. `OBJ_CASE_INSENSITIVE` changes nothing (the system's names are without case). The path is kept with the file object for `ZwQueryInformationFile` (section 3.5).

**The open,** `R0_OPENCREATFILE`, so that the handle belongs to no thread and no virtual machine:

| `CreateDisposition` | DL, the action | Information when it succeeds |
|---|---|---|
| `FILE_OPEN` | `ACTION_OPENEXISTING` 01h | `FILE_OPENED` |
| `FILE_CREATE` | `ACTION_CREATENEW` 10h | `FILE_CREATED` |
| `FILE_OPEN_IF` | `ACTION_OPENALWAYS` 11h | `FILE_OPENED` or `FILE_CREATED`, as CX says (`ACTION_OPENED`, `ACTION_CREATED`) |
| `FILE_OVERWRITE` | `ACTION_REPLACEEXISTING` 02h | `FILE_OVERWRITTEN` |
| `FILE_OVERWRITE_IF`, `FILE_SUPERSEDE` | `ACTION_CREATEALWAYS` 12h | `FILE_OVERWRITTEN` (`FILE_SUPERSEDED` for `FILE_SUPERSEDE`) or `FILE_CREATED`, as CX says |

`FILE_SUPERSEDE` replaces the file's contents and keeps its directory entry: NT's supersede makes a new file, which IFSMgr's open does not offer. That difference is not visible through the five names.

BX: the access from `DesiredAccess` (any of `FILE_READ_DATA`, `GENERIC_READ`, `GENERIC_EXECUTE`, `GENERIC_ALL` asks for reading; any of `FILE_WRITE_DATA`, `FILE_APPEND_DATA`, `GENERIC_WRITE`, `GENERIC_ALL` for writing; both `ACCESS_READWRITE`, writing alone `ACCESS_WRITEONLY`, else `ACCESS_READONLY`); the sharing from `ShareAccess` (read and write shared `SHARE_DENYNONE`, read alone `SHARE_DENYWRITE`, write alone `SHARE_DENYREAD`, neither `SHARE_DENYREADWRITE`; `FILE_SHARE_DELETE` has no counterpart and is ignored); `OPEN_FLAGS_NOCRITERR` always, so that a drive that is not ready gives an error to the caller and never a critical-error dialogue in a thread with no virtual machine of its own; `OPEN_FLAGS_COMMIT` for `FILE_WRITE_THROUGH`. DH: `R0_NO_CACHE` for `FILE_NO_INTERMEDIATE_BUFFERING`. CX: `FileAttributes`' read-only, hidden, system and archive bits, which have the same values in both (`FILE_ATTRIBUTE_` of `wdm.h` and of `IFS.H`).

**Errors** (AX, the INT 21h error) become NT's: 2 `STATUS_OBJECT_NAME_NOT_FOUND`, 3 `STATUS_OBJECT_PATH_NOT_FOUND`, 4 `STATUS_TOO_MANY_OPENED_FILES`, 5 `STATUS_ACCESS_DENIED`, 13h `STATUS_MEDIA_WRITE_PROTECTED`, 15h `STATUS_DEVICE_NOT_READY`, 20h `STATUS_SHARING_VIOLATION`, 21h `STATUS_FILE_LOCK_CONFLICT`, 27h and 70h `STATUS_DISK_FULL`, 50h `STATUS_OBJECT_NAME_COLLISION`; any other `STATUS_UNSUCCESSFUL`, the code in the log. The numbers are the Win32 error codes of MinGW-w64's `winerror.h`, which INT 21h shares.

### 3.4 Reading and writing

`ZwReadFile` and `ZwWriteFile` on a file of the system's: `R0_READFILE` or `R0_WRITEFILE` at the position, the count taken from ECX on return, as the page says (section 3.9 for the loader's read, which takes it from EAX). The position is `ByteOffset`, or the file object's own position (`CurrentByteOffset`) when `ByteOffset` is NULL or `FILE_USE_FILE_POINTER_POSITION`; `FILE_WRITE_TO_END_OF_FILE` writes at the size `R0_GETFILESIZE` gives. On a handle opened for synchronous I/O the file object's position moves past what was moved, also after an explicit `ByteOffset`, as `ZwReadFile`'s page says. A position whose high part is not 0 (other than those two values) is refused with `STATUS_INVALID_PARAMETER`: IFSMgr's position is 32 bits. A read begun at or past the end of the file answers `STATUS_END_OF_FILE` (the page's error); one that reaches the end answers `STATUS_SUCCESS` with what it moved.

Every call returns when its transfer is done, with the I/O status block written and the event, when one is given, set. On a handle opened without `FILE_SYNCHRONOUS_IO_ALERT` or `FILE_SYNCHRONOUS_IO_NONALERT` no position is kept, and a call with no `ByteOffset`, or with `FILE_USE_FILE_POINTER_POSITION`, is refused with `STATUS_INVALID_PARAMETER`: the page allows those forms only on a synchronous handle. An `ApcRoutine` is refused with `STATUS_NOT_SUPPORTED`: no APC reaches a hosted thread (record 0005, section 3.4). `Key` is ignored (no byte-range locks).

The buffer is the caller's, and may be paged: the worker reads and writes it in the caller's addresses, which every hosted thread shares with the system (record 0005, section 3.4). The call does not lock it; IFSMgr's own ring-0 read and write take a flat pointer to any buffer (the page, "Flat pointer to the buffer").

### 3.5 Asking about a file

`ZwQueryInformationFile` on a file of the system's, for three classes; any other answers `STATUS_INVALID_INFO_CLASS`, and a buffer too small for the class `STATUS_INFO_LENGTH_MISMATCH`:

- `FileStandardInformation`: `EndOfFile` the size from `R0_GETFILESIZE`, `AllocationSize` the same rounded up to 4 KB (the cluster is not asked for), one link, not a directory, no delete pending.
- `FilePositionInformation`: the file object's position.
- `FileBasicInformation`: the attributes from `R0_FILEATTRIBUTES` (`GET_ATTRIBUTES`, by the path kept at the open); the four times 0, which NT gives for a time the file system does not keep. Reading the times (`GET_ATTRIB_MODIFY_DATETIME` and its kin) is **not designed**: what the registers hold for them is not on the page read.

### 3.6 Opening a hosted device

A name that resolves in stage 2's name space opens the device on top of the stack of the device it names, as `IoGetDeviceObjectPointer` does now: a file object, `IRP_MJ_CREATE`, and the handle. The file object's `FileName` is the rest of the name after the device's, `RelatedFileObject` NULL. With a `RootDirectory` that is a handle to such a file, the name is relative to it: `RelatedFileObject` is that file object and `FileName` the whole name, the form Kernel Streaming's clients use to open a pin on a filter. `IRP_MJ_CREATE`'s stack location carries `DesiredAccess`, `ShareAccess`, the options and the disposition in NT's places (`Parameters.Create`), and its result is the call's.

`ZwReadFile`, `ZwWriteFile` and `ZwQueryInformationFile` on such a handle send `IRP_MJ_READ`, `IRP_MJ_WRITE` and `IRP_MJ_QUERY_INFORMATION` with the file object, by `WkIoSendAndWait` (the buffer by the device's own choice of buffered or direct I/O, as `IoBuildSynchronousFsdRequest` does); its last reference sends `IRP_MJ_CLEANUP` and `IRP_MJ_CLOSE`, as today. This half needs no worker and works where there is none.

### 3.7 What is refused, and where

- A call above `PASSIVE_LEVEL`, or outside a WINWDM thread: `STATUS_INVALID_DEVICE_STATE`, and the log says so; the pages of section 2 ask for `PASSIVE_LEVEL` (four of the five; `IoCreateFile` taken with them).
- A file of the system's where there is no worker (section 3.2): `STATUS_NOT_SUPPORTED`. The second half is not affected.
- `EaBuffer`: `STATUS_EAS_NOT_SUPPORTED`. `FILE_DIRECTORY_FILE`, `FILE_DELETE_ON_CLOSE`, `FILE_OPEN_BY_FILE_ID` on a file of the system's: `STATUS_NOT_SUPPORTED`. `IoCreateFile` is `ZwCreateFile` with three more parameters: a `CreateFileType` other than `CreateFileTypeNone`, or `ExtraCreateParameters` not NULL, is refused with `STATUS_NOT_SUPPORTED`; `Options` changes nothing, the parameters being checked always.

### 3.8 Closing

`ZwClose` on a file handle drops the handle's reference, as for any handle (`vxd_obj.c`). The file object's removal, when its last reference goes, queues `R0_CLOSEFILE` to the worker and does not wait for it; the removal may run where no wait is possible (a DPC that dereferences the object). A close that IFSMgr refuses is logged. At `System_Exit` the worker is left with whatever it holds: the system closes its own handles as it goes down.

### 3.9 The loader's own reads

The loader reads an image by `WkFileRead`, which returns EAX after `R0_READFILE`; the page gives the bytes read in ECX and lists EAX among the registers the call uses. The readings of record 0004 load their images, so EAX has held the count there (inferred from those readings, not read register by register). `WkFileRead` is changed to return ECX, the documented register, with the next reading of an image load to show it. The loader's own reads stay where they are, at the end of the system's start, outside the worker.

## 4. What changes, what stays

New: `src/kernel/vxd_file.c`, the three platform functions in `src/kernel/vxd_plat.c` and `vxd_plat.asm` (VWIN32's service, the semaphore, `IFSMgr_Ring0_FileIO` with the registers of a call), their declarations in `vxd_host.h`, and the host test `src/qa/vmm_file_test.c`. Changed: `WkLoaderLookup` takes `WkFileExports`; `WkFileRead` returns ECX (section 3.9); `vxd_hio.c` gives `vxd_file.c` the open of a hosted device that `IoGetDeviceObjectPointer` makes now (one routine, two callers). The worker is created by the VxD's `Init_Complete`. What a driver that imports none of the five names sees does not change. `IoIsWdmVersionAvailable` keeps answering 1.0 on the VMM backend.

## 5. How it is tested

- **Host test** `vmm_file_test` (`make check`), over the real scheduler, objects, I/O manager and name space and a stand-in platform whose worker is a host thread and whose IFSMgr is a table of files in memory: each disposition against a file that exists and one that does not, with the Information each gives; access and sharing as BX shows them and a sharing violation; each NT name form and the refused ones (a relative name, a name past 259 bytes, a byte above 7Fh, `\Device\Harddisk0\...`); reads and writes at a position, at the file object's position, at the end, past the end, with a high part; the event set and the status block written; a non-synchronous handle with no position; the three classes and an unknown one; a request whose WINWDM thread waits while other threads and DPCs run (the worker held on a gate the test opens); the close queued by a removal in a DPC; no worker; above `PASSIVE_LEVEL`; and the hosted-device half with a test driver: create, relative create, read, write, query, cleanup and close, with the file object each IRP carries.
- **Names:** `src/qa/wdm_level_surface.py cover` for the VMM backend shows the five names supplied.
- **Guests, on QEMU** (the guest round that follows the coding): on Windows 95 OSR2 and the retail release, whether VWIN32's DDB counts `_VWIN32_CreateRing0Thread` and the worker starts; a test driver that imports the five names creates, writes, reads back, queries and closes a file under the Windows folder, and opens a device of its own by name; the log line of `WkFileRead`'s count beside the image's size.

## 6. Provenance

Facts only are taken from the kit's headers and documentation and from `wdm.h`: function codes, register forms, constants, structure layouts. Nothing is copied or tracked. The kit files and their SHA-256 are those of section 2; `HELP_OTHER.CHM` is listed in `docs/references/README.md` already.

## 7. Questions

Each is taken by the recommended option under the maintainers' standing instruction and recorded as delegated, to be checked by an independent review; until that review agrees, each stays proposed.

- **59. Where IFSMgr is called from** (section 3.2). (a) A ring-0 thread of VWIN32's, detected by its DDB, the names refused where it is absent; (b) a System VM event (`Call_Priority_VM_Event`, waiting for interrupts on and no critical section), whose callback makes the call; (c) the WINWDM thread itself, inside the pass. **Recommended: (a).** (c) blocks the pass, and with it every hosted driver, for as long as the file system waits, and deadlocks when the file system waits for a hosted driver; (b) blocks the System VM, which runs every Win16 program and the Win32 subsystem's thread of the system, for the same time. (a) blocks only a thread made for it.
- **60. How NT's names map to the system's paths** (section 3.3). (a) `\??\`, `\DosDevices\` and `\SystemRoot\` only, word for word, ASCII only, at most 259 bytes; (b) also `System32` turned into `SYSTEM` under `\SystemRoot\`; (c) the code page of the system for the bytes above 7Fh. **Recommended: (a).** (b) guesses at what a driver meant; (c) rests on the code page IFSMgr reads, which is not read.
- **61. `FILE_SUPERSEDE`** (section 3.3). (a) As `FILE_OVERWRITE_IF`, answering `FILE_SUPERSEDED`; (b) delete the file first (`R0_DELETEFILE`), then create it; (c) refuse it. **Recommended: (a).** (b) loses the file when the create fails after the delete; the difference (a) leaves is not visible through the five names.
- **62. Handles opened without synchronous I/O** (section 3.4). (a) The call still completes before it returns, no position kept, a call with no `ByteOffset` refused, as the documentation allows that form only on a synchronous handle; (b) refuse such opens; (c) complete such calls through the worker without waiting, `STATUS_PENDING` and the event set later. **Recommended: (a).** (c) is NT's behaviour but needs the caller's buffer and status block to outlive the call in a model that has no APCs to finish it; (b) refuses drivers that never use the difference.
- **63. The times of `FileBasicInformation`** (section 3.5). (a) 0, NT's answer for a time not kept, until the registers of `GET_ATTRIB_MODIFY_DATETIME` are read; (b) refuse the class. **Recommended: (a).** A driver that asks for the attributes gets them.
- **64. The loader's read count** (section 3.9). (a) `WkFileRead` returns ECX, the documented register, checked at the next image load in a guest; (b) leave EAX, which the readings have loaded images with. **Recommended: (a).** EAX is a register the page lists as used, not as the result.
