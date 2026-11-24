# Files for hosted drivers on Windows 95: host tests

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0008 (the five file names of record 0005's section 3.6 on the VMM backend). Host tests only: the guest readings of record 0008, section 5, wait for the combined guest round and are not read here.

## 1. The host test

`make -k check` in `src` passed under WSL 2 with the host's `gcc`: 25 host tests and the surface script's self-test. Among them `vmm_file_test` (new, `src/qa/vmm_file_test.c`), with 153 checks, over the real scheduler, objects, name space and I/O manager (`vxd_sched.c`, `vxd_obj.c`, `vxd_hio.c`) and a stand-in platform: its file worker is a routine the test runs between dispatch passes, or holds, and its IFSMgr is a table of files in memory that answers with INT 21h's error numbers. The test reads:

- **Files of the system's:** each disposition against a file that is there and one that is not, with the Information each gives; `FILE_SUPERSEDE`, `FILE_NO_INTERMEDIATE_BUFFERING` and `FILE_DELETE_ON_CLOSE` refused; the access and sharing BX carries; a sharing violation; the synchronous options without `SYNCHRONIZE`, an overwrite without write access and a nonzero `AllocationSize` refused with no IFSMgr call made; `EaBuffer` and `IoCreateFile`'s file type; the name forms (`\??\`, `\DosDevices\`, `\SystemRoot\` to the Windows folder) and the refused ones (a relative name, a handle that is none, a name past 259 bytes, a byte above 7Fh, `\Device\Harddisk0\...`).
- **Transfers:** at the file object's position, at a position given, moving the position on a synchronous handle; the count from ECX (the stand-in leaves another value in EAX); a read at the end; a high part refused; a write at the end and an append-only handle writing at the end past a `ByteOffset` of 0; a read without read access and a write without write access; an APC routine refused; the buffer locked for the call and the call refused when it cannot be; NULL refused without synchronous I/O.
- **Queries:** `FileStandardInformation` with `AllocationSize` 0, `FilePositionInformation` and its refusal without synchronous I/O, `FileBasicInformation` and its refusal without `FILE_READ_ATTRIBUTES`, a buffer too small, a class not supported.
- **The worker:** a wait on the file handle after a call, and its refusal without `SYNCHRONIZE`; two threads on one synchronous handle, the first held in the worker, the second's write placed after the first's; two writers at the end through separate opens without synchronous I/O, both queued before the worker ran, each pair written whole; a DPC run while a thread waits for the worker; a last reference dropped in a DPC with the worker held, the close queued and made only when the worker ran, its request freed after; above `PASSIVE_LEVEL` and outside a WINWDM thread refused.
- **The worker's states:** none (files of the system's refused, the hosted half unaffected); asked for and pending, a request waiting until the creation's failure answers it as refused; asked for again, an image read queued before the worker's first run and served by it.
- **Stage 2's image reads** (`WkImageFileOpen`, `WkImageFileSize`, `WkImageFileRead`, `WkImageFileClose`): directly where there is no worker (four direct calls), through the worker where there is one (four worker calls, no direct one), the bytes read from ECX.
- **A hosted device's files,** a model driver with a device `\Device\WkFileDev`, buffered I/O and a link `\DosDevices\WkFile`: a name with a suffix (`FileName` `\pin`), a link with a suffix, a name relative to an open file (`RelatedFileObject` set), the driver's own create Information (`FILE_CREATED`) passed back, `DesiredAccess` in the `IO_SECURITY_CONTEXT`, `Overlay.AllocationSize` for a NULL, a zero and a nonzero `AllocationSize`, reads and writes moving a synchronous handle's position, a write at the end refused on a synchronous handle with nothing sent and sent with `FILE_WRITE_TO_END_OF_FILE`'s `ByteOffset` on one without, a query through a system buffer copied back, and one `IRP_MJ_CLEANUP` and one `IRP_MJ_CLOSE` for each create.
- **Memory:** the pool blocks out are the same before and after the transfers, the names and the hosted opens.

`vmm_pnplife_test` (281 checks) takes the image reads from the stand-ins of its own, as before. The test does not read the platform's side (`vxd_plat.c`, `vxd_plat.asm`): VWIN32's thread, the semaphore and the IFSMgr call run only in the VxD.

## 2. The image and the surface

`WINWDM.386`, built from the source of the commit that brings this record, SHA-256 `84ef42bcf4e631cf402c0460f0235015859cd8a85eb0a3662e25c7e09623ddb7`, linked with `vxd_file.c`. `python3 qa/wdm_level_surface.py cover` with the Windows 2000 DDK's `wdm.lib` and the Windows 98 Second Edition DDK's `LIB_I386_FREE_WDM.LIB` (`docs/references/README.md`) gives the VMM backend 349 of the 354 names, against 344 before this code; the five it gained are `IoCreateFile`, `ZwCreateFile`, `ZwQueryInformationFile`, `ZwReadFile` and `ZwWriteFile`. The five left are the structured-exception names of record 0005, section 3.6, which question 58's answer stops at the load check.

## 3. Not read

No guest was run: whether VWIN32's DDB on Windows 95 retail and OSR2 counts `_VWIN32_CreateRing0Thread`, whether the worker starts, and a test driver's files under the Windows folder are the guest readings of record 0008, section 5, for the combined round.
