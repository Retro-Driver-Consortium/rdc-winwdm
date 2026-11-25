# Files for hosted drivers on Windows 95: host tests

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0008 (the five file names of record 0005's section 3.6 on the VMM backend). Host tests, and in section 4 readings on Windows 3.1 that the file services leave Windows 3.x running; section 5 is design record 0021's change, for issue 0001; the guest readings of record 0008, section 5, wait for the combined guest round and are not read here.

## 1. The host test

`make -k check` in `src` passed under WSL 2 with the host's `gcc`: 25 host tests and the surface script's self-test. Among them `vmm_file_test` (new, `src/qa/vmm_file_test.c`), with 192 checks, over the real scheduler, objects, name space and I/O manager (`vxd_sched.c`, `vxd_obj.c`, `vxd_hio.c`) and a stand-in platform: its file worker is a routine the test runs between dispatch passes, or holds, and its IFSMgr is a table of files in memory that answers with INT 21h's error numbers. The test reads:

- **Files of the system's:** the dispositions with the Information each gives: `FILE_OPEN` of a file that is not there and of one that is, `FILE_CREATE` of a new name and of one that is there, `FILE_OPEN_IF` of a file that is there and of one that is not (created), `FILE_OVERWRITE` of a file that is there and of one that is not (refused, nothing created), `FILE_OVERWRITE_IF` of a file that is not there (created); `FILE_SUPERSEDE`, `FILE_NO_INTERMEDIATE_BUFFERING` and `FILE_DELETE_ON_CLOSE` refused; the access and sharing BX carries; a sharing violation; the synchronous options without `SYNCHRONIZE`, an overwrite without write access and a nonzero `AllocationSize` refused with no IFSMgr call made; `EaBuffer` and `IoCreateFile`'s file type; the name forms (`\??\`, `\DosDevices\`, `\SystemRoot\` to the Windows folder) and the refused ones (a relative name, a handle that is none, a name past 259 bytes, a byte above 7Fh, `\Device\Harddisk0\...`).
- **Transfers:** at the file object's position, at a position given, moving the position on a synchronous handle; the count from ECX (the stand-in leaves another value in EAX); a read at the end; a high part refused; a write at the end and an append-only handle writing at the end past a `ByteOffset` of 0; a read without read access and a write without write access; an event given set when the call is done; an event set before the call, cleared when the call begins and set when it is done, its handle closed and its slot given to another object while the call waits in the worker, the event resolved at the call set and released and the other object untouched; a handle that is no event's refused before IFSMgr is called; an APC routine refused; the buffer locked for the call and the call refused when it cannot be; NULL refused without synchronous I/O.
- **Queries:** `FileStandardInformation` with `AllocationSize` 0, `FilePositionInformation` and its refusal without synchronous I/O, `FileBasicInformation` and its refusal without `FILE_READ_ATTRIBUTES`, a buffer too small, a class not supported.
- **The worker:** a wait on the file handle after a call, and its refusal without `SYNCHRONIZE`; a wait on a fresh handle that is closed while the wait lasts, the file kept (no close made) until the wait times out and freed after it; two threads on one synchronous handle, the first held in the worker, the second's write placed after the first's; two writers at the end through separate opens without synchronous I/O, both queued before the worker ran, each pair written whole; a DPC run while a thread waits for the worker; a last reference dropped in a DPC with the worker held, the close queued and made only when the worker ran, its request freed after; above `PASSIVE_LEVEL` and outside a WINWDM thread refused.
- **The worker's states** (as record 0008 had them; section 5 gives them as design record 0021 changes them): none (files of the system's refused, the hosted half unaffected); asked for and pending, a request waiting until the creation's failure answers it as refused; asked for again, an image read queued before the worker's first run and served by it; an image open queued while the creation is pending, refused by its failure and then made directly.
- **Stage 2's image reads** (`WkImageFileOpen`, `WkImageFileSize`, `WkImageFileRead`, `WkImageFileClose`): directly where there is no worker (four direct calls), through the worker where there is one (four worker calls, no direct one), the bytes read from ECX.
- **A hosted device's files,** a model driver with a device `\Device\WkFileDev`, buffered I/O and a link `\DosDevices\WkFile`: a name with a suffix (`FileName` `\pin`), a link with a suffix, a name relative to an open file (`RelatedFileObject` set), the driver's own create Information (`FILE_CREATED`) passed back, `DesiredAccess` in the `IO_SECURITY_CONTEXT`, `Overlay.AllocationSize` for a NULL, a zero and a nonzero `AllocationSize`, reads and writes moving a synchronous handle's position, a write at the end refused on a synchronous handle with nothing sent and sent with `FILE_WRITE_TO_END_OF_FILE`'s `ByteOffset` on one without, a query through a system buffer copied back, and one `IRP_MJ_CLEANUP` and one `IRP_MJ_CLOSE` for each create; a file whose last reference goes in a DPC given both from the system work queue, the object kept until they are done; an open refused with no request to the driver when the memory for its cleanup and close cannot be had.
- **Memory:** the pool blocks out are the same before and after the transfers, the names and the hosted opens.

`vmm_pnplife_test` (281 checks) takes the image reads from the stand-ins of its own, as before. The test does not read the platform's side (`vxd_plat.c`, `vxd_plat.asm`): VWIN32's thread, the semaphore and the IFSMgr call run only in the VxD.

## 2. The image and the surface

`WINWDM.386`, built from the source of the commit that last changed this record, SHA-256 `056112811bed2219ec87f71402ba294e3321d33e54d5a2bf882e2f437ab6c687`, linked with `vxd_file.c`. `python3 qa/wdm_level_surface.py cover` with the Windows 2000 DDK's `wdm.lib` and the Windows 98 Second Edition DDK's `LIB_I386_FREE_WDM.LIB` (`docs/references/README.md`) gives the VMM backend 349 of the 354 names, against 344 before this code; the five it gained are `IoCreateFile`, `ZwCreateFile`, `ZwQueryInformationFile`, `ZwReadFile` and `ZwWriteFile`. The five left are the structured-exception names of record 0005, section 3.6, which question 58's answer stops at the load check.

## 3. Not read

No Windows 95 guest was run: whether VWIN32's DDB on Windows 95 retail and OSR2 counts `_VWIN32_CreateRing0Thread`, whether the worker starts, and a test driver's files under the Windows folder are the guest readings of record 0008, section 5, for the combined round.

## 4. Windows 3.1: the file worker's start

Since the file services came in, stage 2 starts the file worker at `Init_Complete` on every system (`WkStage2InitComplete`, `WkFileStart`), and `WkPlatFileWorkerStart` looked for VWIN32 with `Get_DDB` (10146h), a service that VMM 3.x does not have: the Windows 3.0 and 3.1 DDKs' `VMM.INC` list 209 and 242 VMM services, the last at 100D0h and 100F1h. Since then `Get_DDB` is called only when `Get_VMM_Version` answers 4.00 or above (`ddbOf` in `src/kernel/vxd_plat.c`), and below that no VxD is found by name, so the worker's start is refused as record 0008, section 1, has it for Windows 3.x.

Read on Windows 3.1 in QEMU 11.1.0 (TCG, `-cpu pentium`, 32 MB, IDE), one reading of each image: a qcow2 overlay of an installed MS-DOS and Windows 3.1 disk (SHA-256 `fbd528a8c7d89f527bb859485d2034537adf94c2aae84db0cc5256a7b907a869`, only read), the image copied to `C:\WDMQA\WINWDM.386` and a line `device=C:\WDMQA\WINWDM.386` put after `[386Enh]` in `SYSTEM.INI`, `WIN /3` typed at the prompt, port E9h captured, a screendump taken.

| Image | `WINWDM.386` SHA-256 | Port E9h | Screen |
|---|---|---|---|
| `dev` | `8aa64c10c5c33390f9dc23d2b23b04650512e452f7484ce4246d8b90bb83fec7` | the kit's lines, "WINWDM: stage 2 started", "WINWDM PnP: Init_Complete: 0 devnode(s) owned" (`vmm-file-services/w31-dev-debugcon.txt`) | Program Manager |
| the file services, before the check | `56852cd259741ed904598af8e719cf3161abaad3ece571c461c46dab2ce758f9` | the kit's lines and "WINWDM: stage 2 started", nothing after (`vmm-file-services/w31-before-debugcon.txt`) | "Invalid VxD dynamic link call to device number 0001, service 0146." (`vmm-file-services/w31-before.png`) |
| with the check | `3eb02f2ab3a9b2cdc0d632bf4d07e5aeef5f99c626d786c5bbf0351dfcd11fd9` | as `dev`'s, with "WINWDM: VWIN32 has no _VWIN32_CreateRing0Thread" and "WINWDM: no file worker; hosted drivers' files of the system's are refused" before the `Init_Complete` line (`vmm-file-services/w31-after-debugcon.txt`) | Program Manager (`vmm-file-services/w31-after.png`) |

Single readings, Windows 3.1 only: Windows 3.0 and Windows for Workgroups 3.11 were not read with these images. The first log line names VWIN32 on a system that has none: the text is the Windows 95 path's and was not changed. Windows 95 with the check, where the version is 4.00 and the path is as before, was not read.

## 5. The worker made at `Kernel32_Initialized` (design record 0021)

Host only; not read in a guest.

`make -k check` in a copy of `src` passed under WSL 2 with the host's `gcc`: every host test printed its PASS line and make reported no failure. `vmm_file_test` now has 209 checks (193 at the branch's base). What it reads of the worker's states, against a stand-in platform whose `WkPlatFileWorkerOffered` and `WkPlatFileWorkerStart` the test sets:

- No worker offered: files of the system's refused, the image read directly, and `WkFileKernel32` making nothing.
- Asked for at `Init_Complete` (`WkFileStart`) with no create called; a request waiting; the create at `Kernel32_Initialized` (`WkFileKernel32`) refused, the request answered `STATUS_NOT_SUPPORTED`; `WkFileKernel32` again making nothing.
- Asked for again: an image read before `Kernel32_Initialized` made directly (four direct calls); the worker made once, a second `WkFileKernel32` making no second one; an image read while it is made and not yet run still direct; after its first run, through it (four worker calls, no direct one).
- Asked for again with the worker held: an image open made directly at once, not queued.
- A worker that runs inside its create, before the create returns: the made state, set before the create, not written over, and an image open queued to the worker at once and served by it (one worker call, no direct one).

Altered copies of `src/kernel/vxd_file.c`, each built with the same test and each failing it: image reads through the worker while it is only asked for (6 failures of 209 checks); the thread made at `Init_Complete` (6 of 209); no made state, so a second `Kernel32_Initialized` makes a second thread (1 of 209); a refused create at `Kernel32_Initialized` not answered (73 of 193, the test cut short); the made state set after the create, writing over a first run inside it (2 of 209).

`WINWDM.386` and `W100.386` to `W130.386` built from this source with the i686 MinGW-w64 cross compiler, NASM and JWlink and linked with no warning; `WINWDM.386` SHA-256 `40f56307bc25545050fc9ad4072b9a28aa58fb0743626f519ed7632b66138359`, its map listing `_WkStage2Kernel32Initialized` and `_WkPlatFileWorkerOffered`. The test does not read the platform's side (`vxd_plat.c`, `vxd_plat.asm`, the control procedure's 0031h).

Not read: whether Windows 95 OSR2 or retail sends 0031h to `WINWDM.386`, whether the synchronous create succeeds there, whether the image passes `Init_Complete` where issue 0001's stopped, and record 0008's section 5 readings; all are for the combined guest round (record 0021, section 5).
