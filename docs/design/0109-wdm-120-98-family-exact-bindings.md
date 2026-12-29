# 0109 - WDM 1.20 supplement on Windows 98 First Edition, Second Edition and Me: the bindings made exact, the refusals and their reasons

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed. The scope is the maintainers' (maintainers: "We should try to be made exact as far as possible for all the functions for all the supported OS"; (maintainers: "WINWDM should fix all the approximated functions where possible")). It is agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11) once an independent review agrees it. It amends record [0042](0042-wdm-120-opt-in.md) section 4.4 where this record says so (section 9).

**Roadmap:** none of its own; the work is part of the triage of approximate names (record 0090, which is on its own branch).

## 1. What this record is

The supplement of records [0039](0039-wdm-120-beside-a-native-wdm.md), [0041](0041-wdm-120-supplement-names.md) and [0042](0042-wdm-120-opt-in.md) (`WKW120.VXD`, `WKW120.SYS`, the loader stub `WKW1209.SYS`) gives WDM 1.20 names to drivers on Windows 98 First Edition (FE), Second Edition (SE) and Millennium Edition (Me). This record says, for each name the change behind it touches, what a driver now gets on those three systems, which of them match Windows XP SP3 (exact, "="), which are exact only with more machinery (class B, the machinery named), and which are refused or kept close because a system facility is missing (class C, the facility named). Classes are those of record 0090: A can be made exact now, B exact with the work named, C cannot be exact on that system, = already exact.

Every guest reading behind it is on QEMU, a single run each, named with the images' SHA-256 in [wdm-120-98-family](../testing/wdm-120-98-family.md). Host tests are in `src/qa` and run by `make -C src check`.

## 2. Which drivers get which form

On these systems a driver's imports are bound in one of three ways, and the answer of a name can differ between them:

- **Native load.** NTKERN's own PE loader binds the driver against the export tables the system and the supplement published (`ntoskrnl.exe`, `hal.dll` and the supplement's added names). This is how a driver written for 98 is loaded, and how a Windows XP driver is loaded when nothing else is done.
- **Adopted image.** A devnode whose `*NTKERN` loader the user directed to `WKW1209.SYS` ([avstream](../using/avstream.md)) has its image bound by the supplement's own resolver (`wkAvsResolve`, `src/kernel/wkw120vxd_plat.c`), which can give per-image answers.
- **Direct import of `WKW120.SYS`.** A driver that names `WKW120.SYS` as a module is bound to the supplement's own exports.

A name registered with `WKW120_FLAG_SCOPED` (`src/kernel/wkw120vxd.h`) is never published into the system's tables: it reaches only the second and third ways. `KeAcquireSpinLockRaiseToSynch` carries no such flag (section 3.2): on 98 FE alone it is published, because the detection finds no native export there.

## 3. Names whose exact form is scoped to adopted images

### 3.1 `KeDelayExecutionThread`

Windows XP SP3 answers `STATUS_SUCCESS` for a delay that elapses. NTKERN's own answers `STATUS_TIMEOUT` (0x102). The supplement's form wraps the native delay, turns `STATUS_TIMEOUT` into `STATUS_SUCCESS` and passes every other status through (`STATUS_ALERTED`, `STATUS_USER_APC`, errors: host tests). It is scoped (section 2):

- An adopted image or a direct importer gets the exact form: =. The direct path is read on FE, SE and Me (probe `WWE9A1`, which imports the name from `WKW120.SYS`: a 250 ms delay answers 0); the adopted path reaches the same form through `wkAvsResolve` and is host-tested only.
- A Windows XP driver loaded the native way gets NTKERN's delay and `STATUS_TIMEOUT` for an elapsed delay: not exact, class C on that path. Read on FE, SE and Me (probe `WWE9A1NT`: 0x102).

The missing facility on the native path: NTKERN's loader binds one address per exported name for every image, with no per-image resolution and no way to tell an image built for Windows XP from one built for 98. Replacing the published address system-wide would change the answer for the drivers built for 98 that import the name (14 file names on the SE media and 30 on Me) and may rely on `STATUS_TIMEOUT`, so it is not done. The route to the exact form is adoption.

### 3.2 `KeAcquireSpinLockRaiseToSynch` (`hal.dll`)

Windows XP SP3's uniprocessor HAL raises to `DISPATCH_LEVEL` and returns the previous level. The supplement's form does the same and its returned level is right for the native `KeReleaseSpinLock`. Decided (maintainers: "publish hal.dll!KeAcquireSpinLockRaiseToSynch on 98 FE to every driver"): the form is published on 98 FE and scoped on SE and Me (section 2).

- **98 FE: exact for every driver, =.** FE has no HAL export for the name, so no native driver imports it and publishing one changes no driver built for 98. The supplement publishes it under `hal.dll` (record 0041) as a default name with no scoped flag; the loader's detection (absent on FE, present on SE and Me) decides, so the same list on SE and Me registers nothing. A Windows XP driver loaded the native way binds it. Read on FE with probe `WWE9A1NT`, which imports the name from the HAL and the delay from NTKERN: the load succeeds and the acquire raises to `DISPATCH_LEVEL` (2) and returns the old level 0, restored on release. Before this decision that load was refused and the name logged.
- **98 SE and Me: scoped, class C on the native path.** The detection finds the native export present and keeps the name out of the published tables, as a scoped name would be. An adopted image or a direct importer gets the exact form: =. The direct path is read on FE, SE and Me (probe `WWE9A1`, importing from `WKW120.SYS`: raised level 2, restored to 0); the adopted path is host-tested only. A Windows XP driver loaded the native way gets the system's form, the native HAL export, which raises to 28 (probe `WWE9A1NT`). The reason is section 3.1's: one export address serves every image, and replacing the native export would change what a driver built for 98 gets (no file on the SE or Me media imports the name, by a census of loose files and readable cabinets, but a third-party one may). The supplement does not replace the export.

## 4. `KeEnterCriticalRegion` and `KeLeaveCriticalRegion`

Class B on FE, SE and Me (one note for all three). The system's pair nests a DWORD count at +0x3C of the current NTKERN state block; on the first enter it calls the WDM dynamic link 0x8000010F (`KfRaiseIrql`, ECX=1) and saves the returned byte at +0x3A, on the last leave it passes that byte to 0x8000010E (`KfLowerIrql`). The 98 family has no separate deferral of normal and special kernel APCs, so a critical region also holds off special kernel APCs and changes the visible IRQL (to `APC_LEVEL` inside the region), which XP's does not. The missing facility for exactness is that separate deferral in NTKERN's dispatcher.

SE and Me export the pair (SE LCOD 0xB191/0xB1B4, Me 0xB9B8/0xB9E9). On FE the same routine is private (LCOD 0xAD24/0xAD47; FE's power lock and unlock already call it). The supplement publishes it on FE only when the paired fingerprint matches: wait anchor 0xAE5B, window 0xAD24, 66 bytes, FNV-1a 0x407DBA66 over the disk form with its four LE fixup sites masked and any verified live branch displacement taken back to its disk value, after a separate fingerprint of the wait anchor, with the CALL at 0xAD38 and the JMP at 0xAD60 either as on disk (to the thunks at 0xDD07 and 0xDD11, `B8 0F 01 00 80 CD 2E 90 90 90` and `B8 0E 01 00 80 CD 2E 90 90 90`) or as the VMM's first-use rewrite (VMM LCOD 0x3E16/0x3E48 writes the caller's displacement, or a JMP into the thunk) to exactly the addresses the HAL export table gives for `KfRaiseIrql` and `KfLowerIrql`. Any other target refuses both names, logged once. The live FE guest's CALL target 0xC000CA91 (VMM LCOD 0xBA91 at load base 0xC0001000) is that rewrite to `KfRaiseIrql`. Sources: the VMM32.VXD images of FE, SE and Me and `WDM_DL_Jmp_Mask` in the 98 DDK's VMM.INC. Read: `WWE9CRITFE` on FE and `WWE9CRIT` on SE and Me (two enters, `APC_LEVEL` until the last leave, restored after; a queued normal kernel APC runs after the last leave).

A direct importer of `WKW120.SYS`'s own `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` on an FE whose fingerprint did not match: see section 8.

## 5. The 98-family mutex state

`KeWaitForMutexObject`: = on FE, SE and Me, the alias of the native `KeWaitForSingleObject`, as XP's export is. Its status results are the native wait's. Read (`WWE9MTX`): first and recursive acquire 0, a second thread's zero-timeout wait while held 0x102, its wait after the release 0.

`KeReadStateMutex`: C, refused (not provided in either mode; `MmGetSystemRoutineAddress` answers NULL; a static import fails before `DriverEntry` with the name logged). NTKERN backs a `KMUTEX` with a VWIN32 mutex. In the standalone NTKERN.VXD images (object 1 offsets read with `src/qa/vxd_export_tables.py`):

| System | Initialize | Release | Single wait | Multiple wait |
| --- | --- | --- | --- | --- |
| 98 FE | 0xAD66 | 0xAD73 | 0xAE5B | 0xAEF6 |
| 98 SE | 0xB1D3 | 0xB1E0 | 0xB2CF | 0xB36A |
| Me | 0xBA16 | 0xBA23 | 0xBE36 | 0xBED2 |

Initialization calls VWIN32 service 0x002A001E with the object pointer; release saves the DWORD at object+8, calls service 0x002A001F on that handle and returns the saved DWORD; the single and multiple waits call 0x002A0011 and 0x002A0012 (98 DDK, VWIN32.INC). NTKERN also calls its own single wait by relative CALL (object 1 offsets 0xE41F, 0xE82E and 0xF3A6 on FE). The dispatcher header is never written with XP's signal state or owner: before this change a recursive acquire left `SignalState` at 0 where XP has -1.

An exact `KeReadStateMutex` would need WINWDM to keep XP's state itself, in wrappers of the initialize, wait and release names. A wrapper can be bypassed: `WKW120.VXD` adds its tables during Device_Init and leaves addresses resolved earlier alone, so a driver bound before the supplement, NTKERN's own internal calls and any native code holding the original wait or release address take and release the same VWIN32 mutex unseen. The missing facility is a dispatcher-wide ownership and state record covering native acquisitions, releases and thread teardown (VWIN32 and NTKERN give no notification of them); building it would mean replacing NTKERN's dispatcher, which a supplement cannot do safely. `PsTerminateSystemThread` calls service 0x01010107 and does not pass through the published wait and release routines; what VWIN32 does with an abandoned mutex was not read, and the refusal does not depend on it.

Retail NTKERN.VXD SHA-256: FE `2feadb0da9cca62dceb0d326e32e59c685d424f3b3488ace05f5314ea5f98f60`, SE `fc635ee394f3bde5823c6b900e5ca4739a3f326b8fa611beb9122a0fc54e672e`, Me `ab2d01dd05f9dbd3c09970c4b69702826701c166684a53b72f221ee19a66b950`.

Read: `WWE9R21` (imports `KeReadStateMutex` alone) not loaded (devnode problem 2) with the refusal logged; `WWE9MTXLK` (lookup: NULL for `KeReadStateMutex`, the alias for `KeWaitForMutexObject`) with no failure; on FE, SE and Me. Host tests: the generated detectors with the option off and on and the native result absent, present and unknown.

## 6. Other names

- **`IoCreateNotificationEvent`, `IoCreateSynchronizationEvent`:** names in the root are created and reopened case-insensitively. `\BaseNamedObjects` itself (any case, with or without a trailing backslash) and names under it are refused (NULL, the handle untouched; XP opens a directory there, not an event); `\BaseNamedObjectsX` is an ordinary root name; calls not in kernel previous mode are refused, logged once. Win32 sharing and kernel-handle scope: C (NTKERN has no shared event namespace or kernel-handle table). Read: `WWE9EVNT` on all three.
- **`IoAttachDeviceToDeviceStackSafe`:** refuses an initializing or delete-pending stack top (`STATUS_NO_SUCH_DEVICE`, output cleared). Delete-pending is bit 1 of the DWORD at device-object-extension +0x0C, set by NTKERN's `IoDeleteDevice` on all three (LCOD 0x977B, 0x9A93, 0xA0DA). XP's unload-pending, remove-pending and remove-processed checks: C (NTKERN has no verified lifecycle field or hook for them, and a private tracker would miss native teardown). Read: `WWE9ATTSF` on all three.
- **`SeSinglePrivilegeCheck`:** `KernelMode` =, `UserMode` C. XP SP3 (ntoskrnl 5.1.2600.5512, RVA 0x9A75D -> 0x9133F -> 0x8DA94; the mode test at 0x8DA9E branches to the TRUE return at 0x96EDD) answers TRUE for a `KernelMode` caller without a token; the supplement does the same. For `UserMode` NTKERN and VWIN32 give no effective process or impersonation token, subject context or privilege state: the supplement answers FALSE (fails closed) and logs once. Read: `WWE9R20` on all three.
- **WMI consumer names** (eleven `IoWMI` names): refused in both modes. Section 11 (a study) corrects the reason first given here: `WMIDRV.SYS` keeps a provider list (section 11 gives the access behavior observed in the driver) and a ring-0 route to the providers exists through its own requests, so ten of the names are class B with the work section 11 names, not yet built; `IoWMISetNotificationCallback` is class C (the observed path exposes no kernel callback, and a second consumer would compete with the WMI service for queued events). NTKERN has no object type of its own for a WMI block, so a block would be a file object of a device of the supplement's own. Read: the eleven one-import probes refused on all three, option off and on (SE).
- **WMI provider names** (`IoWMIRegistrationControl`, `IoWMIAllocateInstanceIds`, `IoWMISuggestInstanceName`, `IoWMIWriteEvent`): the system's own (WMIDRV), read on all three (readings page); not called exact until the same probes are read on Windows XP SP3.
- **Reserved mappings** (`MmAllocateMappingAddress`, `MmFreeMappingAddress`, `MmMapLockedPagesWithReservedMapping`, `MmUnmapReservedMapping`): not refused; bound with the approximate option only, on all three, as option names of record 0042 (without the option an `ntoskrnl.exe` import is refused at load, and a driver importing them from `WKW120.SYS` directly has each call refused with a log line: NULL from the allocate and the map, nothing done by the free and the unmap; section 8). The reservation takes system address space up front through the VMM page services (`_PageReserve`), and the supplement allocates its reservation record then, before any map. The map commits the reserved pages with `_PageCommitPhys` for an NTKERN-locked MDL whose source and committed target entries each prove the same write-back frame, and returns the reserved base plus the byte offset. The unmap, and the rollback of a map that failed part way, decommit the alias and then read every alias page through `_CopyPageTable`, whatever the services answered; the MDL's own flags and `MappedSystemVa` are restored only once no alias page is present. A failed unlock is retried once; once the pages are unlocked they are decommitted, and a page then still present, or whose entry cannot be read, is decommitted once more; if it is still present or unverifiable the supplement stops the system with bug check 0xE1200001 (`WK_W120_LIVE_MDL_ALIAS`; the reservation base, the page, the teardown step and the entry as parameters), since returning would let the caller unlock or free frames that a live alias still maps. The tag is compared with its low bit masked, a zero tag is refused and the page capacity is checked as Windows XP SP3 does. The page services were read in the retail `VMM.VXD` of 98 FE 4.10.1998, 98 SE 4.10.2222 and Me 4.90.3000 (SHA-256 `2e0bc5f28828baf5f39d2dad888affbca444633f99783b06d63f1268ab58a617`, `97b873c8e674c769079329eb312feab1389401360e48096be3175eb5373fd5a7`, `82be83bfa1dddcf4cce1d765a616d7d655b1fa1b670b01e9df690423997249d8`): every one the reservation uses except `_CopyPageTable` and `_LinPageUnLock` takes the memory manager's mutex through `_EnterMutex`, which blocks when the mutex is held (FE and SE: called at object 1 offset 0x40D1 from `_PageReserve`, `_PageCommitPhys`, `_PageDecommit` and `_PageFree`; the wait at 0x931B on FE), and NTKERN's `DISPATCH_LEVEL` there is only the IRQL byte (`KeGetCurrentIrql` reads one byte at 0xBA3A on FE; a raise among levels 0 to 2 changes nothing else), so a blocking service at that level would let another thread run inside a spin-lock section. `_PageDecommit` reloads CR3 before it returns (FE and SE: the call at object 14 offset 0x1810; Me: object 7 offset 0x1795), so a page found not present is no longer translated, and its failures found return before any entry is changed. So the four are served up to `APC_LEVEL`. Above it the allocate, the free and the map are refused and logged before any reservation is touched. `MmProtectMdlSystemAddress` on such a mapping is served up to `APC_LEVEL` as well; a request that needs a VMM permission change is refused with `STATUS_NOT_SUPPORTED` above it, before the reservation is pinned (a request that changes nothing, such as a writable request on a mapping that is already writable, still succeeds), for the same reason (`_PageModifyPermissions` takes that mutex: FE and SE object 15 offset 0x315 into the helper at object 1 offset 0x40A0; Me object 8, the helper reaching 0xC00B). For the map and the unmap, which Windows XP allows at `DISPATCH_LEVEL`, that is class C: the VMM has no page commit or decommit that does not take that mutex, and writing the alias entries directly would bypass the per-page records that the VMM's own decommit, free and pager read. An unmap above `APC_LEVEL` that names a live alias stops the system with the same bug check (the address passed, the caller's MDL, step 3 and the IRQL as parameters), found without any page service; it stops even while a protection call has the reservation pinned, and above `DISPATCH_LEVEL` it finds the reservation without the spin lock (on the uniprocessor 98 family every writer of the list runs at or below `DISPATCH_LEVEL` under that lock, and a linked record stays allocated). The unmap returns nothing and Windows XP lets the caller unlock and free the MDL and its frames at once. Returning would leave the caller's MDL borrowed (its flags and `MappedSystemVa` altered, written again at the later free) or, if the MDL were handed back, a present, locked, supervisor-writable write-back alias of frames the caller may free and another owner may reuse with another memory type; retiring it later would run `_LinPageUnLock` and `_PageDecommit` on frames that are no longer the caller's. The retail `VMM.VXD` readings give no proof that either is harmless (they cover the services' synchronisation and teardown, not the lock accounting or the type conflict on a frame freed meanwhile; one frame mapped with two memory types is undefined on x86), so the supplement stops where the teardown stops. An unmap that names nothing live is refused with a log line as before. A free at `APC_LEVEL` or below of a reservation still mapped retires the alias the same verified way before it releases the address space. The folder of the supplement is built from the configuration directory, whose last character is a separator only as a character: a double-byte character whose trail byte is 0x5C (Shift-JIS 0x83 0x5C) is not one, and the VxD reads such a folder with the system's code page (the registry's ANSI code page; where it is not known the last byte decides). The bridge between `WKW120.VXD` and the loader stub has two interface versions: version 2 adds the Windows directory (for the drive-path fallback of the stub's image open), version 1 is the four-member table of the earlier build, which a new stub keeps using with the original open route only. Before the page query is made or the reservation table installed, `WKW120.VXD` reads the running VMM's service table (the table and count in its device descriptor) and requires every service the wrappers call; one missing leaves the table unpublished with a log line naming it, on top of the three-build allowlist. The check reads the descriptor and table by range and arithmetic only (the table must lie in the system arena below the page-table windows); it does not read the recursive page-table window, and it does not use `_CopyPageTable`, which it qualifies. That the pages are readable rests on the residency of VMM's own data: the Windows 98 DDK `VMM.INC` places the device descriptor block and the service table of a device in locked data segments, and `Get_DDB` for device 1 is the resident VMM. No VMM service tests presence without that assumption: `_PageCheckLinRange` tests commitment, not presence, and takes the memory-manager mutex in all three retail VMMs. Its result is handed to the resident `WKW120.SYS` on every load, with the page-query callback: a load that no longer qualifies withdraws both, so new reservations and maps are refused, the detector and the lookup stop answering for the four names, the level the names advertised is withdrawn, and the VxD removes the separate PELDR table that holds only those four names (PELDR removes a table, not a name) on every load of the supplement, the AVStream bridge's reload included; a removal that fails keeps the handle and is tried again at the next load. Each reservation keeps the page services and the page-query callback it was made with, so a live alias is still unmapped, protected and freed through them; the table of page services that a live reservation keeps also carries which slots the running VMM has lost (read from its service table at each load; the wrappers stay callable), and a live reservation whose teardown needs a lost slot, or a saved service that is NULL, stops the system (bug check 0xE1200001, step 4) before any teardown call is made or the MDL is given back; a permission change that needs a lost slot is refused. An import already bound to the four names keeps calling the resident supplement, which refuses new work and tears down live work as above. On a build other than those three, or where the page services are not set, the four are not published and a direct call is refused (no fallback on the 98 family; the fallback of record 0040 stays for 2000 and the hosted NT backend). Class B, as [approximate-apis](../using/approximate-apis.md) states: other cache types and frames whose cache policy cannot be proved stay approximate, an invalid reservation is logged and refused where XP bug checks, and `MappedSystemVa` holds the byte-offset address where XP stores the page-aligned base. This amends the earlier text of this record and record 0042 section 4.6 (amendment), which counted them among the refusals. Read: with images before the fixes of the unmap above `APC_LEVEL`, the protection call and the service-table check, the reservation probe passed on 98 SE and Me with the option on and, on 98 SE (the only system read with it off), was refused at load with the option off, as an `ntoskrnl.exe` import of an option name is; on 98 FE the reservation probe passed and the AVStream start-attributes probe did not: its loader stub's open of the target image through `\SystemRoot` answered `STATUS_INVALID_PARAMETER`, so that load was refused before its target entry; the stub now falls back to a drive path built from the Windows directory, read with the next images ([readings page](../testing/wdm-120-98-family.md)). With the option off the VxD logs each option-only name it does not publish. The readings of the final images are pending. A reservation probe built outside the tree (its source is to be added with the readings) loaded and passed on 98 FE, 98 SE and Me with the option on, with images built before the IRQL, teardown and direct-import rules ([readings page](../testing/wdm-120-98-family.md)).
- **`MmGetSystemRoutineAddress`:** a wrapper or replacement (section 3) is answered only once its registration is published; before that and for a refused name the answer is NULL, except that `IoRequestDeviceEject` answers NTKERN's own export on SE and Me (section 6.2).
- **`StreamClassFilterReenumerateStreams` (`STREAM.SYS`):** FE and SE: C, not supplied (the native class has no per-filter instance lookup a supplement could drive); Me: the system's own. Read: `WWE9STRM`.
- **Range lists:** section 7.
- **The loader stub's read of the driver image on FE** (`WKW1209.SYS`, not a name): on FE the stub reads the image through the VxD and never calls `ZwCreateFile`; SE and Me keep the `ZwCreateFile` open of `\SystemRoot\System32\Drivers\<name>` (and the drive-path routes after a failed open). The reason: FE's `ZwCreateFile` of that path is not usable from the stub. The reading with the stub's temporary step lines answered `STATUS_INVALID_PARAMETER` (0xC000000D) at that call, where SE and Me open the file; the images of commits 9eb8e6de and ca6f57a4 (the second adds the drive-path routes after a failed open) stopped FE at that same first call with fatal exception 0E at 0028:C001539A, right after the stub's `AVStream probe DriverEntry` line, so the drive-path routes were never reached; earlier images stopped at the same address ([readings](../testing/wdm-120-98-family.md)). A failed open cannot be the trigger for another route when the open itself can stop the system, so the choice is keyed on the build: the VxD checks the running VMM first: FE runs VMM 4.10 (`Get_VMM_Version`), which it shares with SE alone, so under any other VMM the answer is "not FE" whatever the registry says. Under 4.10 the registry's `VersionNumber` 4.10.1998 is FE and 4.10.2222 SE; any other value (Me's 4.90.3000 included, as it contradicts the running VMM, or an unrecognized build) and an unreadable value answer "not determined": such a system takes the VxD read too, with its own log line, because the `ZwCreateFile` open is the call that can stop FE, while the VxD read is the same IFSMgr interface on SE. On FE, and on such an undetermined 4.10 system, the stub converts the validated filename with the system ANSI code page (`RtlUnicodeStringToAnsiString`, which FE's NTKERN exports) and asks the VxD for the file's size and then for the whole file. The VxD reads `<Windows directory>\SYSTEM32\DRIVERS\<name>` by IFSMgr's ring-0 file I/O (`IFSMgr_Ring0_FileIO`: open read-only with writes denied and no critical-error prompt, size, read, close), the VMM-level file interface of the 98 DDK (`IFS.H`), not NTKERN's object-name path; the Windows directory is the one `Get_Config_Directory` gave at initialization, and the name takes the stub's rule (no separator or drive colon, a dot neither first nor doubled, 255 bytes at most), so the read reaches that folder only. Every failure is the load's answer, traced, with no `ZwCreateFile` and no retry: IFSMgr's error 2 is `STATUS_OBJECT_NAME_NOT_FOUND`, 3 `STATUS_OBJECT_PATH_NOT_FOUND`, anything else (an empty file, a size that changed between the two calls, a short read, a name that does not convert) `STATUS_DRIVER_UNABLE_TO_LOAD`. This is interface version 3 of the bridge between the VxD and the stub (`src/kernel/wkavs9x.h`). The stub requires it, with its build answer: a VxD that answers only version 2 (the Windows directory) or 1 (the resolver alone), or a version 3 table without the build answer, could not keep FE away from the `ZwCreateFile` open, so the load is refused (`STATUS_DRIVER_UNABLE_TO_LOAD`, logged) before any file call, on every member of the family; the VxD and the stub come from one build. A version 3 table that answers the build but has no read is refused the same way when the answer is FE or not determined. The bridge is published at the VxD's `Device_Init`, before CONFIGMG enumerates, so the read waits for IFSMgr's own `Device_Init`: the VxD asks `Get_DDB` for IFSMgr (device 0040h) and requires `DDB_DEVICE_INIT_DONE` in its `DDB_Flags`, a service table in the locked system arena with a nonzero `IFSMgr_Ring0_FileIO` slot (32h), and an answer to `IFSMgr_Get_Version` (Windows 98 DDK `VMM.INC` and `IFSMGR.INC`); until then the read is refused with no file call (and the stub makes no `ZwCreateFile`). A version answer alone is not enough, as IFSMgr answers it before its `Device_Init` has run, and CONFIGMG can enumerate, and NTKERN load a driver, before then. The gate is IFSMgr's readiness and not the VxD's `Init_Complete`, because the AVStream adoption's driver can load during boot enumeration, before `Init_Complete`, where a gate on `Init_Complete` would refuse it. A load refused before IFSMgr is ready fails with `STATUS_DRIVER_UNABLE_TO_LOAD`; whether the FE cold boot reaches the stub before that point, which would call for a deferred adoption retried after readiness, is read in the FE reading of these images. A failed close is the read's answer when nothing failed before it (the handle's release is not confirmed); an earlier size or read error stands. On carry IFSMgr's error code is AX, taken zero-extended. SE and Me whose `VersionNumber` the VxD reads were not moved to the VxD read: their `ZwCreateFile` open is read in the guest and works, and the VxD read is not simpler for them. Host tests: `src/qa/wkw120stub_test.c` (FE and an undetermined 4.10 build read through the VxD with no open, each failure and refusal, a bridge answering the build without the read refused, version 1 and 2 bridges and a version 3 table without the build answer refused with no file call, the version 2 and 1 bridges, SE and Me unchanged) and `src/qa/wkw120plat_test.c` (the VMM checked first: the FE answer by version under 4.10, the undetermined answer there for unreadable, unrecognized and contradicting values, and "not FE" under 4.90 and 4.00 whatever the registry says; the read refused before IFSMgr answers and served after; close errors reported unless an earlier error stands; the path built from the directory with and without its trailing backslash, every handle closed, IFSMgr's errors, size changes and short reads, the names refused). xHCI98: not read for this route here (its tree is outside this change); its record 08 (section 2.1, family 2), cited in the readings, found a ring-0 file sink fragile on 98 guests, so the FE reading of the images with this change is the test.
- **The order of the stub's image routes on the 98 family** (`WKW1209.SYS`): the stub first reads the VMM's init state through the bridge's `WkAvsImageDos` lookup, and a bridge without it refuses the load before any route. Before `SYSSTATE_KERNEL32INITED` the image is read through the DOS route of Windows' own PE loader on every member of the family, FE included, with that route's refusals (record 0050, section 4.1): there IFSMgr and `ZwCreateFile` can enter a file system that is not yet initialized, and the DOS route is the one by which NTKERN has just loaded the stub. From `SYSSTATE_KERNEL32INITED` on, a build answer other than "not FE" (FE, or a 4.10 build not determined) takes the VxD read of the previous item, with all its refusals and log lines and no `ZwCreateFile`; otherwise (SE and Me) the existing route stays: the qualification image's IFSMgr probe, then the `ZwCreateFile` open of `\SystemRoot\System32\Drivers\<name>` and its drive-path routes. So the DOS route serves the boot before `SYSSTATE_KERNEL32INITED` on every edition, and after it the VxD read takes the place of the `ZwCreateFile` open that can stop FE. The table that carries the build answer and the read is interface version 4 of the bridge, which joins version 3 of the image read above with version 3 of the user lock (record 0050, section 4); its first four members are those of every version, so the stub logs its refusal of an older table (version 3, 2 or 1) through that table, before any file call, and `WKW120.VXD` answers version 4 alone: versions 1 and 2 belonged to stubs with a 96-slot lease array, which the version 4 resolver's 128 slots could overrun, and version 3 never shipped.

### 6.1 Target-device change requests

The XP SP3 x86 reference for sections 6.1 to 6.3 is the uniprocessor
kernel ntoskrnl.exe 5.1.2600.5512 (OriginalFilename ntoskrnl.exe),
SHA-256 6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf,
the file whose RVAs the rest of section 6 and sections 7 and 9 cite. The
multiprocessor kernel of the same build (ntkrnlmp.exe, SHA-256
f086434f85441b9c0245d9f17e2d41718fac810310e244839436554e852a70b8) has
the same code for sections 6.1 and 6.2 at other RVAs; its resource
routines take spin locks and are not cited. XP offsets below are RVAs.
NTKERN.VXD offsets are file offsets unless identified as LCOD. The three
NTKERN hashes are in section 5.

On XP SP3, IoReportTargetDeviceChangeAsynchronous (0x2E54C) reads the
PDO's device node through its device object extension (0x2E554) and
stops with bug check 0xCA, parameters (2, PDO, 0, 0), when there is none
or it carries the legacy bit (0x2E55F and 0x2E569 to 0x457CB, the call
at 0x457D7). It compares the event with the three removal GUIDs,
GUID_TARGET_DEVICE_QUERY_REMOVE, GUID_TARGET_DEVICE_REMOVE_CANCELLED and
GUID_TARGET_DEVICE_REMOVE_COMPLETE, cb3a4006, cb3a4007 and
cb3a4008-46f0-11d0-b08f-00609713053f (Windows 2000 DDK inc/wdmguid.h
lines 34 to 36, SHA-256
ae87b8008532501e70589dca0cca289bc2a7b17e78d3be780fe26f6251737f91;
cb3a4001 to cb3a4003 on lines 29 to 31 are the hardware-profile GUIDs).
XP keeps its copies at 0x2E67C, 0x2E68C and 0x2E69C and compares all 16
bytes (0x2E574 to 0x2E5E4). It rejects Size below 0x1C (0x2E5EA) and a
NameBufferOffset other than -1 greater than Size minus 0x1C, signed
(0x2E5FA, 0x457B8). These failures return STATUS_INVALID_DEVICE_REQUEST
(0x2E66B). Version and FileObject are not tested. Allocation failure
returns STATUS_INSUFFICIENT_RESOURCES (0x2E672). It references the PDO,
copies Size bytes and queues on the delayed queue, returning
STATUS_PENDING (0x2E600 to 0x2E668). The worker (0xC9810) hands the
notification and optional callback to the PnP event path (0xC9829),
then drops its PDO reference and frees the work. The event path
references the PDO again (0xC9725) and copies the payload into the event
(0xC97DD to 0xC97FF). If that event allocation fails, it drops the
second reference and returns STATUS_INSUFFICIENT_RESOURCES without
calling the callback (0xC9763 to 0x116449).

IoReportTargetDeviceChangeAsynchronous was taken out of REFUSED_98
(src/installer/wkw120list.py). It is listed as an option-only platform
form (OPT_IN_FORMS_98, flags W120_OPTION, W120_PLATFORM and
W120_REFUSED, detector 22). FE, SE and Me supply it with the 1.20 or
6.00 option when the image hold of record 0083, section 3.3, is bound
and the native IoReportTargetDeviceChange import is resolved. The VxD
binds the hold to WKW120.SYS only after accepting its 98 platform
setter and before publication. It sets the option before asking the
library which bindings it can supply. The independent 6.00 power bridge
is still set after registration. A refused _PELDR_FreeModule hook turns
the option off for that start (record 0083, section 3.3). If an absent
native name cannot be supplied, the VxD logs the refusal and leaves it
outside the completeness gate. MmGetSystemRoutineAddress answers the
published address only while the option, hold and native report are
available. A direct importer that calls without these prerequisites
receives STATUS_NOT_SUPPORTED.

The form follows XP's checks and results except as noted below. A PDO whose devnode at
DeviceObjectExtension+8 is zero stops with bug check 0xCA (2, PDO, 0,
0). That field is CONFIGMG's devnode, the identity NTKERN keeps for a
PDO (98 FE uses it in IoInvalidateDeviceRelations, 0x13E57 to 0x13E61;
SE and Me in IoRequestDeviceEject, section 6.2). The three removal
GUIDs, Size below 0x1C and a NameBufferOffset beyond Size minus 0x1C
return STATUS_INVALID_DEVICE_REQUEST. NameBufferOffset is relative to
CustomDataBuffer (Windows 2000 DDK inc/wdm.h, NameBufferOffset in
TARGET_DEVICE_CUSTOM_NOTIFICATION). Pool, binding and hold failure
return STATUS_INSUFFICIENT_RESOURCES with nothing held. A
NULL PDO, an object that is not a device object, a device object with
no extension, and a NULL notification return
STATUS_INVALID_DEVICE_REQUEST. XP reads through the pointer (the PDO
at 0x2E554, the notification in the GUID compare from
0x2E574). XP's legacy bit has no 98-family
counterpart: no NTKERN image exports IoReportDetectedDevice or another
detected-device name in its ntoskrnl.exe tables, so a driver cannot
make such a node there.

A non-NULL callback receives STATUS_NOT_SUPPORTED before pool
allocation or queueing. The callback can belong to a different image
than the PDO's driver. The supplement's image table holds by DriverInit
and does not cover the address ranges of native drivers. The Windows 98
DDK VXDLDR.H service table has no address-to-module pin, and declares
the PELDR module queries pageable. Looking up a callback by guessing a
PE base or doing a pageable query at DISPATCH_LEVEL would be unsafe.
The missing facility is an atomic, nonpageable callback address-to-image
hold covering native loads and frees. A NULL callback is accepted and
the context is ignored.

The form binds and holds the image of the PDO's driver (record 0083,
section 3.3), references the PDO, copies Size bytes, queues on the
delayed work queue, and returns STATUS_PENDING. It is callable at up to
DISPATCH_LEVEL, as XP's is: the pool is nonpaged, and the VxD's bind and
hold routines make no loader call above PASSIVE_LEVEL and count under
its interrupt mask (wkImageBind and wkImageHold in
src/kernel/wkw120vxd_plat.c). A binding with nothing to hold (a driver
object with no DriverInit, or an NTKERN.VXD whose free is not
recognised) holds nothing, and the work is queued unheld, as an
initialized work item is (record 0083, section 3.3). A binding the VxD
cannot give (above PASSIVE_LEVEL for an image without a reference, the
table full, or the image's count at zero) or a hold it refuses fails the
call with STATUS_INSUFFICIENT_RESOURCES before the PDO is referenced.
The worker calls NTKERN's IoReportTargetDeviceChange at PASSIVE_LEVEL,
releases the PDO and then the image hold; a loader free that the release
makes owed is made in that worker before it returns.

Class C for delivery on all three, so the form is an approximation
behind the option. NTKERN's IoReportTargetDeviceChange returns
STATUS_NOT_IMPLEMENTED whatever it is given (FE 0x91F8, SE 0x9458, Me
0xA880), and NTKERN has no other route by which a custom target event
reaches the subscribers of IoRegisterPlugPlayNotification (FE 0x93D3,
SE 0x962E, Me 0xAA49). A subscription table of the supplement's own
would miss subscribers registered through the native entry. The worker
reports through the system entry. NTKERN's missing custom target-event
delivery prevents the event from reaching subscribers.

Host tests: targetChange98 in src/qa/wkw120_test.c checks unavailable
prerequisites, invalid arguments, the bug-check request and parameters,
allocation and image-hold failures, and refusal of a non-NULL callback
without acquiring resources. It checks a NULL-callback submission at
DISPATCH_LEVEL, delayed queue selection, the complete copied
notification, and balanced PDO references and image holds. The lookup
test checks publication and its prerequisites. testTargetChangePublication
in src/qa/wkw120vxd_test.c checks both option levels and refusal without
the prerequisites. testImageHold in src/qa/wkw120plat_test.c checks
the provider and option gates. The guest probe WWE9R01 checks argument
refusals, non-NULL callback refusal and NULL-callback submission at
DISPATCH_LEVEL on a root-enumerated PDO. It logs its final result from
AddDevice or from a watchdog if AddDevice never runs. With the option
off the probe is refused at load (EXPECT.csv, src/qa/wwe9build.py). It
was read on FE, SE and Me with the option off and on (readings page
wdm-120-98-family).

### 6.2 Device ejection

XP SP3's IoRequestDeviceEject (0x5A321) is VOID. It stops a PDO with no
device node or a legacy one with bug check 0xCA, parameters (2, PDO, 0,
0) (0x5A329 to 0x5A33C, to 0x5A34E, the call at 0x5A358). The helper references the
PDO and queues the request (0x5A2E0 to 0x5A303). The worker submits PnP
operation 0x2F at 0x142E38 and dereferences the PDO at 0x142E3F.

SE and Me keep the native VOID request for every driver.
NTKERN reads DeviceObjectExtension+8 and passes it with flags 0 (SE
0x1444F, Me 0x161C7) to CONFIGMG service 0x7C (SE 0x147A4, Me 0x16518),
without testing it. MmGetSystemRoutineAddress answers that native
address on SE and Me (WkW120SetNativeEject, given by WKW120.VXD from the
name's detector image) and NULL on FE.

CONFIGMG.VXD hashes are FE
14e5da851af083fc44655616aeb2e792451ce905dd8e4ce5c61a940064e23fc0,
SE 568f800c9633f1ebaf48204fe2c5e6b5cffaee25f00191b9c29e762a0e154162,
and Me 69bf4cccdd00d046f712cde84fd2036841e0e06fc8a91ab1e44fbd2190fa8573.
Slot 0x7C on SE and Me starts at 0x3617 and 0x463A respectively.
The asynchronous branches at SE 0x363F and Me 0x4664 queue
CONFIGMG's eject operation. On SE the
operation tests eject capability (0xE379), stops on query veto with
CR_REMOVE_VETOED (0xE3B9 to 0xE3F8), sets the eject-on-remove state
(0xE45F to 0xE474) and then removes (0xE48C). Me checks capability
at 0xDBD1, takes the veto return at 0xDC35 and sets eject-on-remove
before removal at 0xDC92 to 0xDCA0. CONFIGMG schedules this operation
on its own queue. NTKERN does not queue an executive work item.

A reference to the PDO does not hold its devnode. When a devnode is
removed, NTKERN's registered enumerator handler takes code 4
(CONFIG_REMOVE) to its removal routine (FE 0x1AEA4 to 0x1AECE, calling
0x1A88B; SE 0x1B2F6 to 0x1B349, calling 0x1ABB7; Me 0x1D4AA to 0x1D4F8,
calling 0x1CDB1). That routine walks the device stack (FE 0x1A859, SE
0x1AB85, Me 0x1CD80) and clears DeviceObjectExtension+8 of each device
(FE 0x1A880, SE 0x1ABAC, Me 0x1CDA8), whatever references the device
objects still have. CONFIGMG's queued operation owns the devnode from
the call on. Not read: whether CONFIGMG reaches this handler for every
devnode that has a WDM PDO, and what service 0x7C does with a zero
devnode.

A scoped wrapper on SE and Me is possible: given only to adopted images
and direct importers of WKW120.SYS (section 2), with the native export
left to 98 drivers, it would stop a PDO whose DeviceObjectExtension+8
is zero with bug check 0xCA (2, PDO, 0, 0), as XP stops a PDO with no
device node, and otherwise call the native request. The check and
native submission are separate: removal can clear the devnode between
them. The wrapper also submits from the caller while XP queues a worker
holding the PDO. If the devnode goes away in that interval, CONFIGMG
already has the native request, while XP's worker has yet to submit.
The scoped validation wrapper is the class B work on SE and Me.
Exact teardown behavior would also require synchronization with
native devnode removal and evidence for both submission paths. The
native request currently serves every driver.

FE remains class C and refused. Its DDB's service count at 0x3024
is 0x7C. Query-remove (slot 0x0C, 0x11F03) can return a veto
(0x11F4C to 0x11F52). Remove-subtree (slot 0x0D, 0x11F67)
runs the ordinary remove path at 0x1179A, with CONFIG_PREREMOVE
and CONFIG_REMOVE at 0x117E8 and 0x117F3. The hardware-profile services
Set_HW_Prof (0x45, 0x13229) and Query_Change_HW_Prof (0x47, 0x1326F)
operate on profile changes. The generic Call_Enumerator_Function
(0x54, 0x191C0) dispatches to a registered enumerator function at
0x1923F. That is a raw callback entry, with no ejection transaction.
The CONFIG_EJECT_LOCK and CONFIG_EJECT_UNLOCK codes in the Me DDK
CONFIGMG.INC govern the latch. They do not perform a PDO eject. The FE
PCI.VXD enumerator, SHA-256
46082fcad1d3ce49c3cc24edb1790ea02a9a3bde8226376605595655faa9c697,
registers its callback (0xA001 -> 0xD303). Its three high-command
dispatch branches (0xD3EB, 0xD5BF and 0xD72C) take codes 0x19 and
0x1A to the default, returning 1 (0xD738). NTKERN's own registered
enumerator callback (0x1A278 -> 0x1AE57) accepts codes 4, 5 or 6 on
its applicable nodes and returns 1 for these eject codes (0x1AEB0).
The FE remove path supplies neither an eject-specific CONFIG_ request nor the
SE/Me eject-on-remove setup before CONFIG_REMOVE. The missing facility is CONFIGMG's eject transaction,
which owns the devnode across the veto, sets eject-on-remove and
drives the enumerator. Neither an independent remove nor a direct
call to one enumerator from the supplement can preserve that
transaction over the system's device tree. WWE9EJECT still reads
only the import because its root devnode has no eject hardware.

Host tests: nativeEjectLookup in src/qa/wkw120_test.c (the lookup answers
the native address given and NULL without one);
testResourceCompositeAndEjectGate in src/qa/wkw120vxd_test.c (IoRequestDeviceEject
stays present where the system exports it and is inapplicable where it
does not); platformCompositePublication in src/qa/wkw120plat_test.c (the
native address handed to WKW120.SYS on SE and Me, none on FE).

### 6.3 Shared resource acquisition behind an exclusive waiter

XP checks the exclusive flag and the exclusive waiter count before
admitting another shared owner (0x2503D to 0x2506E). A nonwaiting
caller fails (0x3EF24 to 0x3EF2D). A waiting caller queues as a shared
waiter without incrementing an existing shared owner's count or
assigning a new owner entry. It assigns the owner after the grant,
retrying the owner search until the table has room (0x50996 to
0x509D3). An exclusive owner may still reenter (0x401AA, 0x401D2). A
free resource or one held shared without exclusive waiters uses the
normal fast acquisition path (0x11A1B, 0x25051).

The NTKERN resource routines have these file offsets (section 5 hashes).

| System | ExInitializeResourceLite | ExAcquireResourceSharedLite | ExAcquireResourceExclusiveLite | ExReleaseResourceLite | ExIsResourceAcquiredSharedLite | ExIsResourceAcquiredExclusiveLite |
| --- | --- | --- | --- | --- | --- | --- |
| FE | 0xBE60 | 0xC02B | 0xBF8A | 0xC136 | 0xC2B7 | 0xC28B |
| SE | 0xC220 | 0xC3EB | 0xC34A | 0xC4F6 | 0xC677 | 0xC64B |
| Me | 0xD811 | 0xD9F7 | 0xD938 | 0xDAD6 | 0xDC8A | 0xDC51 |

The 0x38-byte record holds the list at +0, owner table at +8, active
count at +0x0C, exclusive flag 0x80 at +0x0E, shared semaphore and
exclusive event pointers at +0x10 and +0x14, inline owner records at
+0x18 and +0x20, contention at +0x28, waiter counts at +0x2C and +0x2E,
and spin lock at +0x34. Owner records have a native thread identity
and a DWORD count. The first inline owner's count doubles as table
capacity when shared (FE 0xC482, SE 0xC842). In FE and SE shared
acquire raises IRQL to 2 around the internal lock (FE 0x10A4C, SE
0x110B9) and restores IRQL before the semaphore wait (FE 0xC0DC
then 0xC0E5, SE 0xC49C then 0xC4A5). Exclusive acquire
and release mask interrupts (FE 0x13CEB, SE 0x142AB). Me's internal
lock at 0x12DEA raises IRQL to 2 and takes the lock at +0x34.
Neither ExAcquireSharedStarveExclusive nor ExReleaseResourceForThreadLite
is exported by these NTKERN images.

The native shared path increments a matching owner before checking
exclusive waiters (FE 0xC0F3 to 0xC117). If it waits, it installs its
owner record before incrementing the shared waiter count (FE 0xC0CA
to 0xC0DC). The exclusive path increments the exclusive waiter count
and waits on its event (FE 0xBF6B to 0xBF82). Release wakes one
exclusive waiter after the last shared release (FE 0xC1E4 to 0xC215),
and on final exclusive release grants the shared waiters as a group
(FE 0xC15E to 0xC18A, SE 0xC51E to 0xC54A, Me 0xDB11 to 0xDB41).
XP also grants the shared group together (0x19C3D), but can establish
a shared owner after the grant with its retryable owner-table helper
(0x509BA to 0x509D3).

Class C on FE, SE and Me. The missing facility is a native late
owner insertion that can retry safely after a shared grant. The
native path initializes the owner record before sleeping, and native
release grants by setting ActiveCount to the waiter count. Inserting
after grant with the private NTKERN owner finder risks an unowned
grant on allocation failure. The finders allocate and immediately initialize the replacement table
without a NULL test (FE 0xC4DA to 0xC4FD, SE 0xC89A to 0xC8BD,
Me 0xDEB2 to 0xDED9). Reserving a second slot for an existing shared owner before
grant would let native release see the wrong owner record. Borrowing
native shared acquire admits the very recursion XP queues or refuses.

A whole-family route was examined: the supplement's own resource family
(ExInitializeResourceLite, ExReinitializeResourceLite,
ExDeleteResourceLite and every acquire, try, convert, release and query
form) registered over NTKERN's, as the remove-lock family is (record
0083, section 4.3). NTKERN's own callers of its resource routines are
direct rel32 calls, which no registered table changes, and each works on
a record of NTKERN's own that no driver is given:

- a private lock and unlock pair beside PoSetPowerState that enters a
  critical region and takes NTKERN's own resource exclusively (FE
  0xB8EA, acquire 0xB8F6, release 0xB912; SE 0xBB9D, 0xBBA9, 0xBBC5; Me
  0xD14D, 0xD159, 0xD175);
- three object-manager routines that take the resource at the head of
  an object type around its open and close procedures at +0x90 and
  +0x94 (acquire FE 0x10073, 0x100CE and 0x10139, SE 0x106EF, 0x1074A
  and 0x107B5, Me 0x12025, 0x1208E and 0x120F8; release FE 0x100B4,
  0x10123 and 0x10153, SE 0x10730, 0x1079F and 0x107CF, Me 0x12064,
  0x120E1 and 0x12112); NTKERN exports no routine that creates an
  object type;
- the exclusive acquire's own retry after it creates its event (FE
  0xBF63, SE 0xC323, Me 0xD90E);
- Me's initialization of its power resource (0xCD6F).

These could stay native beside a supplement family. NTKERN's
ExInitializeResourceLite links each record into a list of its own under
a lock of its own (FE 0xBE7B to 0xBE87), and ExDeleteResourceLite
unlinks it under the same lock and frees the owner table, semaphore and
event (FE 0xC220 to 0xC272); a supplement family would keep its records
off that list and delete them itself.

What decides it is that one record can be reached by both families.
Scoped to adopted images and direct importers (section 2), a record
initialized by a natively bound driver can be handed to an adopted one,
or the reverse, through any interface the two drivers share, as XP
allows, and nothing in the 0x38-byte record tells which family
initialized it. The native routines would then work on a record whose
waiters follow the supplement's protocol, or the supplement on one
whose shared waiters NTKERN grants by count (FE 0xC15E), which is the
late-owner problem above. The scoped form is therefore not safe and is
not built. Registered over NTKERN's for every driver loaded after
WKW120.VXD's Device_Init (the remove-lock pattern; the base's WDM
drivers load later, record 0042, section 4.11), it would leave mixed
records only to a driver loaded before the registration, but it would
change what every 98 driver gets from the native resource routines.
That is a decision for the maintainers (open), and it is not built
here. Not read: calls to the resource routines through fixed-up
absolute addresses (the scan covers rel32 calls in NTKERN's objects 1
to 3), and whether anything walks NTKERN's resource list. The base name
and its 6.00 composite remain refused.

### 6.4 Critical-region resource composites

With the 6.00 option, ExEnterCriticalRegionAndAcquireResourceExclusive
and ExEnterCriticalRegionAndAcquireResourceShared publish only when
the supplement has both native region entries (section 4). On FE
with an unmatched fingerprint, each absent composite is logged and
withheld, and MmGetSystemRoutineAddress answers NULL. These
conditional refusals are outside the 6.00 completeness test. They do
not change the separate 1.20 test for the underlying critical-region pair.
A matching FE, SE and Me retain class B for the region semantics of
section 4. An unmatched FE is class C because it has no verified
region entry and exit pair. A static import directly from WKW120.SYS
has the export-directory limitation in section 8. Host tests:
testResourceCompositeAndEjectGate in src/qa/wkw120vxd_test.c (publication with
and without the region pair, the state of each name, the log and the
level); platformCompositePublication in src/qa/wkw120plat_test.c (the
VxD's own platform setup: FE with a matching and with an unmatched
fingerprint, SE and Me with their native pair; only the unmatched FE
withholds the composites); lookup in src/qa/wkw120_test.c (the lookup
answers a composite only once it is published).

## 7. Range lists on 95, NT 3.1 to 4.0 and the 98 family

The eleven names other than `RtlMergeRangeLists` are one shared body, `src/kernel/wdmrange.c`, in `WDMHOST.SYS` (NT 3.1 to 4.0) and the supplement (98 family); `WINWDM.386` (95) resolves them through its own clean-room `src/kernel/vxd_range.c` (record 0094, Range lists). The conflict callback is called stdcall, as XP's `PRTL_CONFLICT_RANGE_CALLBACK` is under the x86 /Gz default (XP DDK ntddk.h; ReactOS `sdk/include/ndk/rtltypes.h` declares it NTAPI). `RtlInvertRangeList` of an empty list answers success and adds no range to the destination (which the caller initialized, so it stays empty), as XP SP3 does (its empty-list branch at RVA 0x15B3DF returns without adding a range); before this change it added one range covering the whole space. The probe `src/qa/wwrng.c` gives, on 95 RTM and OSR2 (with `vxd_range.c`: `rangecr2-rng-rtm-a1` and `rangecr2-rng-osr2-a1`), NT 3.1, 3.5, 3.51 and 4.0, and 98 FE, SE and Me, the same lines as Windows XP SP3's own names (statuses, callback calls, the shared and conflict flags of overlapping shared ranges, and the empty-list inversion): = on all of them. `RtlMergeRangeLists` stays not provided.

The same change brings the separate remove-lock form of `WINWDM.386` (`src/kernel/vxd_wdm.c`, which the 95 loader resolves before the shared `src/kernel/remove_lock.c`) to the order of XP SP3's `IoReleaseRemoveLockAndWaitEx` (RVAs 0x142C29 to 0x142C42), already the shared form's: wait only while the count is above zero, and keep the remover's checked-size tracking record until the wait ends. And `PoRegisterSystemState`'s invalid-flags stop on the VMM backend checks that its lookup of `KeBugCheckEx` succeeded before calling it, falling back to `WINWDM.386`'s own export table. Host tests: `src/qa/vmm_wdm_test.c`.

### 7.1 `_vsnwprintf` on the 98 family and 2000

None of 98 first edition, 98 Second Edition and Me exports `ntoskrnl.exe!_vsnwprintf`, nor does Windows 2000 (`xp-surface.csv`); XP drivers import it (seven in the XP audit, and Realtek's NDIS 5.1 `rtux86xp.sys`). On the 98 family the supplement already answers it: it is one of the default format replacements (`src/installer/wkw120list.py`, `FORMAT_REPLACEMENTS`), registered in the final tables with no detector and served by `src/kernel/wdmrtl.c` over the shared formatter `src/kernel/wdmfmt.h` in its Windows XP mode (testing record `docs/testing/xp-debug-print.md`). Nothing is added to the supplement for it. The NDIS 5.1 stubs, which on 98 Second Edition, Me and 2000 bind a miniport's kernel imports themselves, answer it from their own kernel table with the same formatter in the same mode (`src/ndis/wkn51fmt.c`; record 0044, section 3.2.1): the count in characters, no terminator when the text fills the buffer exactly, -1 with the buffer filled when it does not fit. The Windows 2000 stub for adopted WDM drivers keeps the system's formatter names, as record 0042 has it for the replacements, so a WDM driver adopted on 2000 that imports `_vsnwprintf` is still not loaded; an NDIS 5.1 miniport on 2000 binds it through the NDIS stub. Host tests: `src/qa/wkn51_test.c`; testing record `docs/testing/rtux-xp-gaps.md`.


In the [RTL8153 follow-up readings](../testing/rtux-xp-gaps.md#rtl8153-follow-up-readings),
the adopted images entered on 98 SE and Me. The Windows 2000 trace image
carried traffic on the adopted instance. On a second instance after
cross-port replug, the system attempted to load the vendor image directly
and reported the missing `_vsnwprintf` import. These readings did not
trace individual formatter calls.

## 8. Direct importers of `WKW120.SYS`: an unmatched 98 FE, the option names on the 98 family, and Windows 2000

`WKW120.SYS` exports `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` under its own module name as well. On an FE whose fingerprint (section 4) did not match, the `ntoskrnl.exe` publication withholds both names, so a driver importing them from `ntoskrnl.exe` is not loaded; a driver that imports them from `WKW120.SYS` directly is loaded, and each call returns at once with no region entered, logged once ("critical region refused: no verified NTKERN critical-region pair"). That is not exact and not a refusal: class C for that path. The missing facility: NTKERN leaves the binding of a PE image's imports to VXDLDR, which offers no per-export veto for a module already loaded, and `WKW120.SYS`'s own initialization, where the fingerprint is decided, runs after the image is loaded and its export table is published, so editing the mapped export directory then cannot make sure a direct importer is refused before it binds. A bug check was not chosen: it would stop the system for a driver that could otherwise run. No driver of this project imports the pair from `WKW120.SYS`; `src/kernel/wkw120.c` keeps the guard (no call through an empty pointer). The direct path on an unmatched FE is host-tested only (`src/qa/wkw120_test.c`); the FE image read in the guest matched.

The option names of record 0042 follow the option for direct importers too (maintainers: "Enforce in this branch"). `WKW120.SYS` still exports them under its own module name, but with the option off its export of each name that is option-only on the running 98-family system leads to a refusal: one log line naming the function, the caller's arguments taken off the stack as the Windows XP x86 export takes them, the caller's objects and out parameters untouched, and the failure value of the name's type (`STATUS_NOT_SUPPORTED` for an `NTSTATUS`, NULL, FALSE or 0; nothing for a `VOID` name). The eleven `IoWMI` consumers are refused that way at any option. The first edition's default remove-lock group binds as before. With the option off the VxD also logs each option-only name it does not publish (`WKW120: refusing <name>`), so the loader's refusal of an `ntoskrnl.exe` import is named in the log. The refusals are generated with the export thunks (`src/installer/mkw120sys.py`), and the host tests call the generated thunks themselves on FE, SE and Me with the option off and on (`src/qa/wkw120_test.c`). Windows 2000 is unchanged: a driver adopted there that imports an option name from `WKW120.SYS` directly still binds the supplement's form whatever the option (the stub publishes the `ntoskrnl.exe` names with the option only). That is class C for that path, accepted (maintainers): no driver of this project imports from `WKW120.SYS`, so no missing facility is named; the refusal for it could be built from the stub's own resolver or a 2000 mask bit, and is not.

## 9. Power on 98 FE, and what this amends in record 0042

Record 0042 section 4.4 ("Eject and power") said `PoRegisterSystemState` on FE answers a handle of the supplement's own, `PoUnregisterSystemState` frees it, and the system's idle policy is not told; and ("Threads") that `KeEnterCriticalRegion` and `KeLeaveCriticalRegion` on FE do nothing. Both are superseded:

- `KeEnterCriticalRegion`, `KeLeaveCriticalRegion` on FE: section 4 (bound to the system's private pair after its fingerprint; otherwise an `ntoskrnl.exe` import is refused and a direct `WKW120.SYS` import gets the logged no-op of section 8).
- `PoRegisterSystemState` on FE: invalid flags stop with bug check 0xA0 (2, 0x20078, 0, 0) before any other check, as XP SP3 (RVA 0x2A52B -> 0x4EA4D -> 0x66BFD; host test; `WDMHOST.SYS` the same, and `WINWDM.386` too, which only logs and returns NULL if it can find no `KeBugCheckEx` of its own, section 7). With valid flags, when NTKERN's private execution-state routine (LCOD 0x3A44, the one behind `NtSetThreadExecutionState`) and its resource (lock 0x5CEA, unlock 0x5D06) match their recorded fingerprints, a registration is passed to that routine under that resource, and a release passes the continuous state back; when they do not match, `PoRegisterSystemState` answers NULL and `PoUnregisterSystemState` is refused, logged. The registrations are made and released in the guest (`WWE9POSYS` on all three); the effect on FE's idle policy is not read (it needs an execution breakpoint on SHELL's service in a debugged FE guest, which the rig does not have).

The level (an amendment of record 0042, section 4.6): the refusals of this record (sections 5 and 6), including the conditional 6.00 composite refusals in section 6.4, are left out of record 0042's completeness test for the 98 family (maintainers: "Level, skip refused"; record 0042, section 4.6, amendment): each stays refused at load with a log line, and with the option the three systems report 1.20, or 6.00 with the 6.00 option (record 0083). `MmGetSystemRoutineAddress` answers a refused name from the system alone, NULL where the system has none. The remaining risk, a driver that is told the level and then looks a refused name up at run time and gets NULL, is recorded in record 0083, section 4.3. The WDM 6.00 name `ExEnterCriticalRegionAndAcquireSharedWaitForExclusive` (record 0083) is refused on the three systems with its base name `ExAcquireSharedWaitForExclusive`, for the same reason and with the same treatment; when a later change builds the base name exactly, it takes the 6.00 name out of the refusals as well (record 0083, section 4.3). IoReportTargetDeviceChangeAsynchronous is a conditional binding. With the option, a bound image hold and the native report, it is supplied as a class C approximation (section 6.1). If the platform check fails for the absent name, an import is refused and the lookup answers NULL.

## 10. How it is tested

Host tests in `src/qa` (`make -C src check`), each failing on the code before its change: the supplement's scoped bindings and detectors (`wkw120_test.c`, `wkw120vxd_test.c`), the target-change form, its publication and the 98-family refusals and composites (the tests named in sections 6.1, 6.2 and 6.4, with `wkw120plat_test.c`), the FE fingerprints and their negatives, the shared range lists including the empty inversion, the remove-lock order of the shared and the VMM forms. Guest readings: [wdm-120-98-family](../testing/wdm-120-98-family.md), with the jobs, the images' and logs' SHA-256 and what was not read.

## 11. WMI consumer names on the 98 family: what the system offers (study)

A study, no code: what Windows 98 FE, 98 SE and Me offer a kernel consumer of WMI, and whether each of the eleven consumer names that section 6 refuses could be exact. The refusals of section 6 stand until a change builds what this section names; this section corrects the reason given there.

**The components.** The kernel side of WMI is `WMIDRV.SYS` on all three systems, FE included, from the retail cabinets: FE 4.10.1998 (`973f6d7b8077fa147508d3583bf85b67ced4a601ecc0ee115bc6855f190c2433`), SE 4.10.2222 (`e4342442e4bdeeec130c443ecd97d66029f110263829cd09f2407ec00d96e7ce`), Me 4.90.3000 (`1f68e454421f21c5c70b73b0f4993f04473457a625ab7c667997731b8b603561`). `NTKERN.VXD` forwards the four provider names from its `ntoskrnl.exe` table to `WMIDRV`, which implements them (the "WMIDRV." strings at FE 0x2B579, SE 0x2B7D2, Me 0x2DA3A). `WMIDRV.SYS` exports exactly those four names; no consumer name occurs in either file. The ring-3 side is `WMIEXE.EXE` hosting `WMICORE.DLL` (the WMI service) and `WMI.DLL` (the consumer library). Offsets in `WMIDRV.SYS` below are Me RVAs (equal to file offsets in that image) unless named otherwise.

**The registry is in ring 3.** `WMIDRV.SYS` keeps a list of providers, not a GUID registry: list head at RVA 0x10D0 under a `KMUTEX` at RVA 0x1060, entries built at 0x1B24 (the same device-object pointer is written at +8 and +0x20 by 0x1B5B and 0x1B76; enumeration returns +0x20 at 0x1E32), each device referenced at 0x1C4E. The GUID registry, instance names and consumer state live in `WMICORE.DLL`, which builds them by sending `WMIDRV` the provider-list request 0x224110 (handled at 0x1DED) and, per provider, the registration-information request 0x228020 (minor 8, 0x2BFB). `IoWMIRegistrationControl` answers `STATUS_NOT_IMPLEMENTED` when `WMIREG_FLAG_CALLBACK` is set (Me 0x11A2 to 0x11D8, FE 0x0DE6, SE 0x14D4).

**Requests reach providers through WMIDRV's own requests.** The data requests carry a `WNODE` whose ProviderId selects the provider: 0x224000 all data (0x2B3D), 0x224004 single instance (0x2AEF), 0x228008 set instance (0x2A48), 0x22800C set item (0x2A24), 0x228024 method (0x2BD2). For example, the all-data path passes the numeric WNODE.ProviderId from +4 at 0x2B66 and the address of WNODE.Guid from +0x18 at 0x2B5E. The lookup at 0x1D89 compares the ID with the device-object pointer at entry +8 (0x1DAD to 0x1DB4). Two special GUID comparisons at 0x2DC1 to 0x2DF3 can redirect routing after list lookup when entry +0x14 is nonzero. The general path finds the top of the selected stack at 0x2DF9 and forwards the original IRP as IRP_MJ_SYSTEM_CONTROL with its minor and the GUID pointer in DataPath (0x2E7F to 0x2EA4). Provider-side matching and the ring-3 RPC exchange were outside this reading. Request 0x22811C turns a file handle into an instance name (0x2BB8, 0x2F0F: the PDO by a target-relation query, then `NTKERN` and `CONFIGMG` services for the device identifier).

**Access evidence.** Me's `WMIDRV.SYS` create handler returns success at 0x286C to 0x287F. The handle-to-instance-name path references the file handle in `KernelMode` with zero desired access at 0x2F1F to 0x2F2C. The provider-list and registration-information requests (0x224110 and 0x228020) encode read and write access respectively. Enforcement on the user-mode request path and access decisions in the WMI service remain unverified.

**Events share a delivery queue.** In Me's `WMIDRV.SYS`, `IoWMIWriteEvent` (0x34E) puts events on a spin-locked staging list for the worker at 0x4CB. Request 0x224100 reaches the delivery queue through 0x19C0 and 0x187A. A queued event can be returned immediately. When the delivery queue is empty, the driver can pend one read (0x1951 to 0x1994) and returns `STATUS_DEVICE_BUSY` if the slot is occupied (0x1998 to 0x19A9). The path examined exposes no kernel callback. A second consumer would compete with the WMI service for queued events.

**Objects.** `NTKERN.VXD` exports the object types `ExEventObjectType`, `ExSemaphoreObjectType`, `IoDriverObjectType` and `IoFileObjectType` and no routine to create a type or an object (no `ObCreateObjectType`, `ObCreateObject`, `ObInsertObject`) on any of the three. A WMI block that the native `ObDereferenceObject` closes would have to be a file object of a device of the supplement's own.

**The eleven names.** The class is the same on FE, SE and Me.

| Name | Class | Route, or missing facility |
| --- | --- | --- |
| `IoWMIOpenBlock` | B | W1 below; the GUID checked against the providers' live registration |
| `IoWMIQueryAllData` | B | W1; 0x224000 per provider, results merged |
| `IoWMIQueryAllDataMultiple` | B | W1; the above per block |
| `IoWMIQuerySingleInstance` | B | W1; 0x224004 |
| `IoWMIQuerySingleInstanceMultiple` | B | W1; the above per block |
| `IoWMISetSingleInstance` | B | W1; 0x228008 |
| `IoWMISetSingleItem` | B | W1; 0x22800C |
| `IoWMIExecuteMethod` | B | W1; 0x228024 |
| `IoWMIHandleToInstanceName` | B | W1; the steps of 0x22811C |
| `IoWMIDeviceObjectToInstanceName` | B | W1; the same steps from a device object |
| `IoWMISetNotificationCallback` | C | The event path examined exposes no kernel callback. A second consumer would compete with the WMI service for queued events. |

W1, the work all ten share: a device of the supplement's own whose file objects are the WMI blocks (`IoFileObjectType`, the only type available), and on every call a live map from GUID to provider made from requests 0x224110 and 0x228020 sent to `WMIDRV.SYS` from ring 0, so a provider registered directly with `WMIDRV.SYS` is seen and no private registry is kept. Four facts remain to be read for W1: the supplement must never become the file object `WMIDRV.SYS` records as the WMI service (its first opener, kept at device extension +0x30, whose close tears the service down at 0x1A62); asking a provider again for its registration information must have no effect on the provider; `NTKERN.VXD`'s last `ObfDereferenceObject` of a file object (FE 0x10299, SE 0x10909, Me 0x1224F) must send the cleanup and close requests; and whether Windows XP SP3 checks the security of a block for a kernel-mode caller of `IoWMIOpenBlock` (RVA 0xD10ED of the `ntoskrnl.exe` of section 6.1) must be established. If XP can deny, a supplement that always grants would differ from XP.

So section 6's reason is right for `IoWMISetNotificationCallback` and for the object point (no type of its own), and wrong for the other ten in one respect: a ring-0 route to the providers exists through `WMIDRV.SYS`'s own requests. Whether `WMIDRV.SYS` or the WMI service enforces access that such a route would bypass is unverified (see Access evidence). Building W1 is later work; until then the ten stay refused.

## 12. Amendment: the first edition takes the later editions' names

**Status:** agreed by the maintainers.

These names were published on 98 SE and Me alone, told apart by the native `IoAcquireRemoveLockEx`, and on the first edition were withheld for want of a reading: `IoAllocateController`, `IoCreateController`, `IoDeleteController`, `IoFreeController`, `HalMakeBeep`, `MmIsAddressValid`, `MmMapVideoDisplay`, `MmUnmapVideoDisplay`, `PsGetVersion`, `RtlGetCallersAddress`, `MmSystemRangeStart`, `MmUserProbeAddress`, `KdDebuggerEnabled`; and `MmHighestUserAddress` answered 7FFFFFFFh there. No facility of the first edition is lacking for them: the providers are the supplement's own, over imports and VMM services all three systems have.

- **Which system.** The supplement answers `zWkW120IsFirstEdition` from the installed build, 4.10.1998. The VxD then publishes these names as on SE and Me, and `MmHighestUserAddress` is BFFFFFFFh. A build it does not recognize is treated as before. A `WKW120.SYS` without that export is older than the VxD, as an upgrade cut short leaves it: on 4.10.1998 the VxD frees it, logs it and publishes none of its names, since the remove locks of an earlier registration would have it taken for a later edition; the USBD and PortCls aliases, which do not depend on the edition, use its routines as before. On the later editions such a supplement is used, but `PsGetVersion` is published from it only with the option, since its image refuses the call without.
- **No option for the version.** `PsGetVersion` is published without `WdmApproximate` on all three editions and reports the installed version; the option raises what it reports (record 0042, section 4.2). `RtlGetVersion` and `RtlVerifyVersionInfo` stay under the option. With the KMDF step alone the answer is 5.0.2195, as before: record 0084, section on the KMDF table, gives that step its own `PsGetVersion`, since these systems have no such export of their own and the framework takes 5.0 as the lowest system it supports.
- **Unchanged.** `ObGetObjectSecurity` and `ObReleaseObjectSecurity` stay under the option on the first edition alone. `NlsMbOemCodePageTag` and the counted ANSI names keep their fallback there: the native converter is looked up on the later builds only. An image that imports such a name from `WKW120.SYS` directly still loads; without the option its calls are refused according to the edition, not the later-family marker.

Host tests: `testControllerRegistration`, `testCallersAddressRegistration` and `testSecurityVersionRegistration` in `src/qa/wkw120vxd_test.c`, `src/qa/wkw120plat_test.c`, the surface checks. Guest readings: the probe `WWE9FE` ([cng-98-family](../testing/cng-98-family.md)); the probes `WWXPMEM`, `WWXPSCH` and `WWXPVER` were not run on 98 FE for this change, so `WWE9FE` is the only reading of these names there, and it does not call all of them.
