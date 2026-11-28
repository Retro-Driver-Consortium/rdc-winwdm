# 0020 - Libraries for hosted drivers: WINWDM.386 finding a module by name

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record as its commit `0775627` left it, its open points (section 8) kept open. A later change is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"). Its six questions, 101 to 106 of `docs/roadmap.md`, are decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 7), not as the maintainers' picks.

## 1. What this record is

rdc-usb-class-drivers' design record 0023, the HID class stand-in, asks four things of rdc-winwdm (its section 4, W1 to W4), so that a minidriver that imports `HIDCLASS.SYS` is linked to the stand-in on Windows 95 as it already is on NT 3.1 to 4.0:

- **W1.** `WINWDM.386` resolves an import of a module other than `ntoskrnl.exe` and `hal.dll` by an image of that name already loaded, else by a file of that name from its own folder, its imports linked and its `DllInitialize` called, each name it cannot give logged as now.
- **W2.** A module so loaded stays loaded while an image that imports from it is loaded.
- **W3.** On NT, a module loaded by `loadDependency` the same (not read in the host's unload path).
- **W4.** For the Windows 95 upper side, the requirements record 0004, section 3.15, states for the serial driver's VxD calls (R1 to R3), read with this image.

Today `WINWDM.386` answers the kernel and the HAL and the modules of its hook table, which is empty (`src/kernel/vxd_loader.c` 212-233 at this record's base): every name of any other module is missing, so an image that imports one is not started (`vxd_pnp.c`, `loadImage`: an image with a missing import gets `STATUS_PROCEDURE_NOT_FOUND`). This record calls such a module a library, as NT's export drivers are, and designs how the VMM backend finds, loads and keeps one (W1, W2, W4); it reads the NT host for W3 and changes nothing there. It answers roadmap task 3.2's share of the loader and task 1.4's need of export drivers on the VMM backend; it is not a new task of the roadmap.

## 2. What it rests on

- **rdc-usb-class-drivers** at `219011f` (`dev`): `docs/design/0023-hid-class-stand-in.md` (SHA-256 `5b6c9b4bc2d7653907c116f39bcffbe6c36918925f8226137a6b02d372a4e8a4`), section 4 (W1 to W4), section 2.5 and its question 504, decided there as (a): on Windows 95 the stand-in is "in a folder of rdc-winwdm's own, which its loader reads (W1); never on a system with a HID class of its own", so that a `hidclass.sys` of the USB supplement and the stand-in each stay with their own loader.
- **This repository** at `1a76d31` (`wt/wbulk`), the base of this record's branch: `src/kernel/vxd_loader.c` (SHA-256 `d7c1da85218cf96d8300bef7bc46c002c2ffb1d6b988fcec1e0b51d90a5c9c5a`), `loaderModules` and `WkLoaderLookup` (212-233), `WkLoaderMap` and its import loop (253-339), `WkVxdLoad`, the first stage (384-457); `src/kernel/vxd_pnp.c` (`3720b77d10de8be8588fa02c7430a6c6a4426968cbe90d4a5d87c0b634a7af15`), `loadImage` (336-446), which reads a driver's image from `SYSTEM32\DRIVERS` or `SYSTEM` (338), maps it through `WkLoaderMap`, checks it for structured exceptions and gives `DriverEntry` its software key, or `System\CurrentControlSet\Services\WinWdm` where the devnode has none (437); `src/host/hload.c` (`757a391897e543b417e2cf5e4f488a5c828fe4d7f16cea121e880793fd483618`), `loadDependency` (448-488), `link` (490-533), `WhLoadImage` (535-593); `src/host/hdriver.c` (`4d83a68dacbe18405586f74eb34f436fd3f49f98dd2a78f73b131a5f1f756f22`), `newObject` (80); `src/installer/desktop.nsi` (`00b8dc71ff33661086d31b37487377dceb0abe0eb0a5a02898e3f9f846493b26`), `InstallDir "$WINDIR\WINWDM"` (11) and the `StaticVxD` value it writes under `System\CurrentControlSet\Services\VxD\WDMKIT` (132). Record 0023 read `dev` at `87d27ab`, where `vxd_loader.c` and `hload.c` are older (the line numbers it gives are `dev`'s); what it says of both holds at this base.
- **Records of this repository:** 0004 (SHA-256 `75c8ef4f81290bc91972582423b5e725341080fe1aefae65d55a03f0b3cb2b59`), section 3.15, R1 to R3; 0007 (`19bc8a61ff1739710e89105e0ba672e96cb3357a98aa3a6f551f5c73538dd907`), the load check for structured exceptions; 0008 (`1c3ebd0039e5f7e1466740d03a4a50a32c6dcd8ec7a3976fd3d6754dca270eed`), section 3.9 and question 64, stage 2's image reads. Record 0009, the Windows 3.x platform, is on the branch `wt/wbulk-w3x`, not on this record's base; section 3.10 says what of it meets this one.
- **NT's own loader** is not read: what NT does with an export driver's `DllInitialize`, its registry path and its unloading is taken from the driver host as it is (section 3.10), not from Microsoft's documentation, which is not read here.

## 3. The design

### 3.1 The shape

An import descriptor names a module. The kernel (`ntoskrnl.exe`), the HAL (`hal.dll`) and a module of the hook table stay as they are, answered by `WkLoaderLookup`. Any other module is a library: the loader links the descriptor's names to the library of that name it has already loaded, else loads it, from the file of that name in WINWDM's own folder (section 3.3), mapped and linked by the same loader, nested, and its `DllInitialize` called. A library it cannot give leaves every name of the descriptor missing, each reported through the caller's note as today ("module!name"), with one line about the library itself. The pure part (names, the folder, the export table, the load's order and its refusals) is `src/kernel/vxd_modlib.h`, plain C over the loader's calls, so that the build host's test reads the same code (section 5); the loader gives the file reads, the mapping and the log.

### 3.2 The lookup (W1)

1. **Already loaded.** The list of the libraries the loader has loaded this session, compared without case, as the other names of the loader are. A library found is given at once, with no read.
2. **The file.** Else, if the loader runs in a WINWDM thread (section 3.7), the name is a file name (printable ASCII, no path, drive or wild card, not `.` or `..`, shorter than 64 characters) and the folder is known, the file `<folder><name>` is read through stage 2's image reads (record 0008, section 3.9: through the file worker once it is asked for, directly where there is none), at most 8 MB, as `loadImage` reads a driver. The only WINWDM thread that maps images is stage 2's Plug and Play thread (`vxd_pnp.c`, `startNode` 743 calls `loadImage`, whose `WkLoaderMap` at 380 is the loader's only caller besides the first stage), so libraries are loaded by one thread, one at a time.
3. **The checks.** Record 0007's check for structured exceptions refuses it before it is mapped (question 106).
4. **The mapping.** It is mapped, relocated and linked by `WkLoaderMap`'s own code, one level deeper, so a library may import another; at most four libraries are loaded inside one another's links (question 106).
5. **`DllInitialize`.** Where its export table names one, it is called once, in that thread, before any importer's names are linked to it, with the registry path of section 3.5. One forwarded to another module refuses the library (section 3.8).

Then the descriptor's names are taken from the library's export table: by name, compared as written (case and all), and by ordinal, from the table's base. The import by ordinal is given for a library only; for the kernel and the HAL it stays missing as now. An export forwarded to another module is not given: the name is missing, and the note says so for an ordinal (question 106).

### 3.3 WINWDM's own folder

The folder of `WINWDM.386` as its installer put it: the `StaticVxD` value of `HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WDMKIT`, taken up to its last backslash when it is a string of printable ASCII that names a drive and a folder (`desktop.nsi` 132 writes `$INSTDIR\WINWDM.386` there); else the Windows folder's `WINWDM` (`<windir>\WINWDM\`, the installer's `InstallDir`, `desktop.nsi` 11), where the image is loaded by a `device=` line instead (as the guest readings of record 0004 load it). It is found once, at the first library, and kept. Never `SYSTEM32\DRIVERS` or `SYSTEM`, where a driver's image is read (`vxd_pnp.c` 338) and where a `hidclass.sys` of the USB supplement would be (record 0023, question 504). Question 101.

What another package's installer needs to place a library there (rdc-usb-windows's, for the HID stand-in) is that value; `docs/using/vmm-libraries.md` documents it for installers and users, with wording approval recorded in roadmap question 566. The kit's installer today always installs to `<windir>\WINWDM` (`desktop.nsi` 94 sets `$INSTDIR` so), so both rules give that folder now.

### 3.4 What is looked up as already loaded

The libraries this loader loaded. A driver image stage 2 starts from a devnode (`vxd_pnp.c`'s list of images) is not looked up as a library, and a file loaded as a library is not taken as a devnode's driver: each list is its own (question 103). Record 0023's stand-in is loaded as a dependency only, with no `DriverEntry` (its section 2.4), so it needs no more.

### 3.5 What `DllInitialize` is given

`System\CurrentControlSet\Services\WinWdm`, relative to `HKEY_LOCAL_MACHINE` with no `\Registry` prefix: the form R1 of record 0004, section 3.15, gives a driver on the VMM backend, and the path stage 2 gives a driver whose devnode has no software key (`vxd_pnp.c` 437). The NT host gives a library its own registry path (`hload.c` 482, `WhHostRegistryPath`); this is the same choice on the VMM backend (question 102). A library that tells Windows 9x from NT by the form of the path it is given reads Windows 9x here, as a driver does.

### 3.6 How long a library stays (W2)

For the session: once loaded, a library is never unloaded and its `DllUnload` is never called, whatever loads or unloads the images that import it. Stage 2 keeps every image it maps for the session (record 0004, section 3.15, R3), so an importer started from a devnode is never unloaded while a library it imports stays; the first stage (`WK_IOCTL_LOAD`) frees its image at the end of its request unless the driver kept a device (`vxd_loader.c` 448-452 at this base), and the libraries it used stay. Question 104.

### 3.7 The first stage

`WkVxdLoad` runs in the Win32 caller's `DeviceIoControl`, not in a WINWDM thread: there the file services refuse a hosted driver's calls (`vxd_file.c`) and image reads go the direct way. So it links its image to the libraries already loaded and loads none: a library not yet loaded leaves its names missing in the reply, as any missing name, and nothing is recorded, so stage 2 still loads it later (question 105).

### 3.8 What refuses a library

A library is refused, its names missing for the importer, and the refusal is logged once, when:

- its file is not found or not read whole (no pool for its bytes included), or is larger than 8 MB;
- record 0007's check finds structured exceptions in it: a library has no devnode, so no `AllowExceptions` value of its own (record 0007, section 3) can allow it;
- it is not an image the loader maps, or no system pages are left for it (`STATUS_INVALID_IMAGE_FORMAT`, `STATUS_INSUFFICIENT_RESOURCES`);
- a name it imports itself cannot be linked: its mapping is given back, and its `DllInitialize` is never called;
- its `DllInitialize` is forwarded to another module: none of its code has run, so its mapping is given back;
- its `DllInitialize` returns a failure: its code has run, so its mapping is kept, but it is not used;
- its path is longer than 259 characters.

A refused library stays refused for the session, with no second read, so its line is written once however many images import it; a want of pool for its bytes or of pages for its mapping is among these. Three cases are not refused and not recorded, so that a later import can still load the library: nesting deeper than four, no memory for the library's own record, and the first stage (section 3.7). A library whose own name is asked for again while it is being loaded is an import cycle, since one thread loads libraries one at a time (section 3.2): that import is not given, so the library that made it has a name unlinked and is refused, and with it each library of the cycle that waits on it (question 106).

### 3.9 The Windows 95 upper side (W4)

A library is mapped by the same code as stage 2's images, so R2 of record 0004, section 3.15, holds for it unchanged: locked, writable system pages, only the image's own base relocations, never write-protected, so the VMM's rewrites of `int 20h` call sites take place in it. R1 holds by section 3.5: it is given the 9x form of path, and its code runs at the flat ring-0 selector 28h stage 2's images run under. R3 holds by section 3.6. What the serial driver's VxD calls are and how the stand-in's Windows 95 upper side uses them is task 6.4's record in rdc-usb-class-drivers (record 0023, section 2.4); nothing more is asked of the loader for them.

### 3.10 On NT (W3), and on Windows 3.x

**NT 3.1 to 4.0: no change.** Read at this base: `WhLoadImage` puts each image it maps, a library loaded by `loadDependency` included, on `WhModules` (`hload.c` 571) and takes one off only when that image's own link fails (`hload.c` 578-582), before anything of it has run; `link` takes an importer's module from that list (`hload.c` 505-506); no part of `src/host` gives an image's allocation back once it is linked (`Allocation` is written at `hload.c` 573 and read nowhere else) or calls a hosted driver's `DriverUnload` (`newObject` sets it to `NULL`, `hdriver.c` 80, and no other line of `src/host` names it). So a library loaded by `loadDependency` stays loaded for the session, as W3 asks: there is no unload path to read. A later record that adds one keeps a library while any image that imports it stays (`importsFrom`, `hload.c` 407-416, already finds those images).

**Windows 3.x.** The same `WINWDM.386` runs there (record 0004, section 3.13), so the same lookup does; there is no `WDMKIT` key there, so the folder is `<windir>\WINWDM\`. How images are read on Windows 3.x is record 0009's. Its code and this record's now meet, but a library is not loaded on Windows 3.x yet: there no file is read after `Init_Complete`'s reads (record 0009, section 3.5), those reads take only the images the settings name, from `<windir>\SYSTEM\` (`vxd_tree31.c`, `imagePath`), while the lookup asks for `<windir>\WINWDM\<library>` (`vxd_modlib.h`), which those reads never hold; nothing reads an image's libraries for it. Library loading on Windows 3.x needs that integration and its tests; it is open (section 8). Nothing of Windows 3.x is read here.

## 4. What changes, what stays

- **Changes:** `src/kernel/vxd_loader.c`: the import loop links a module the backend does not answer itself to a library (sections 3.1 and 3.2); the libraries' list, folder, file reads and log. `src/kernel/vxd_modlib.h`, new: the pure part. `src/qa/vmm_modlib_test.c`, new: its host test.
- **The build rules,** `src/mk/v95.mk`: the test's rule, the test among `VMM2_TESTS`, which `check` runs, and the header among `vxd_loader.o`'s prerequisites.
- **Stays:** the kernel's, the HAL's and the hook table's names; `WkLoaderLookup`, which `vxd_wdm.c`'s `MmGetSystemRoutineAddress` calls for the kernel and the HAL; `vxd_pnp.c`, its folders, its driver images and their `DriverEntry`; the NT host; the installers. An image that imports no library is linked as before.

## 5. How it is tested

- **On the build host:** `src/qa/vmm_modlib_test.c` over `vxd_modlib.h`: the names taken as file names; the folder from `StaticVxD` and its fallbacks; the export table by name and by ordinal, a forwarder, and tables that do not fit the image; a library loaded once and found again by another case of its name with no second read; the refusals of section 3.8 that the loader's calls report (not found, structured exceptions, not an image, a name unlinked, `DllInitialize` forwarded and failed, a path too long) and that each is kept; the three cases that are not kept; a cycle of one library and of two; every file's bytes freed. The loader's own file read (`libRead` in `vxd_loader.c`: its size limit, a short read, no pool) is not run on the build host; it is read in a guest only. `make -k check` runs it with the other host tests; the VMM image is built with the change.
- **In a guest** (QEMU, an emulator reading, named so): on Windows 95 OSR2, stage 2 starting two test drivers (`src/qa/vmm_lib_drv.c`) that import a test library from `<windir>\WINWDM\`, one of them also a library that is absent: read, the library's `DllInitialize` called once, with the 9x form of path, both importers' names linked to the one library, and the absent library refused with its names missing. Taken: `docs/testing/vmm-libraries.md`. The branch base's own image stops before `Init_Complete` on that release, before any library code runs, so the reading was taken with this branch's library code built into `dev`'s image, and is to be taken again with the branch's image once its base reaches `Init_Complete`.
- **On NT:** nothing changes, so nothing is read again; section 3.10's account of W3 is a reading of the code.

## 6. Provenance

No code of another project. The export directory's layout (its base, counts and three tables, forwarders inside the directory's range) and the optional header's offsets are the PE format's, as `vxd_loader.c`, `vxd_seh.c` and `hload.c` already read it; the import cycle and the depth limit are this record's.

## 7. Questions

Each is also a question of `docs/roadmap.md`, under the same number.

- **101. WINWDM's own folder** (section 3.3). (a) The folder of the `StaticVxD` value of the `WDMKIT` VxD key, else `<windir>\WINWDM\`; (b) `<windir>\WINWDM\` always; (c) a value of its own that an installer writes, naming the folder. **Recommended: (a).** It is the folder `WINWDM.386` was installed to, read from the value its installer already writes, so it follows the image should an installer place it elsewhere; today's installer always uses `<windir>\WINWDM`, so (a) and (b) give the same folder now; (c) is a new setting for every installer to write and the user to keep.
- **102. The registry path a library's `DllInitialize` is given** (section 3.5). (a) `System\CurrentControlSet\Services\WinWdm`, relative to `HKEY_LOCAL_MACHINE` with no `\Registry` prefix; (b) `\Registry\Machine\System\CurrentControlSet\Services\<the library's name without its extension>`, the absolute form; (c) the first stage's `\Registry\Machine\System\CurrentControlSet\Services\WinWdmLoad`. **Recommended: (a).** It is the host's own key in the form R1 of record 0004 gives every driver on the VMM backend, so a library that tells the systems apart by the path reads Windows 9x, and the NT host likewise gives its own path; (b) and (c) give the NT form on Windows 95.
- **103. What is looked up as already loaded** (section 3.4). (a) The libraries this loader loaded, each list its own; (b) also the driver images stage 2 has started from devnodes, and a library taken as a later devnode's driver. **Recommended: (a).** Record 0023's stand-in is a dependency only; (b) needs `vxd_pnp.c`'s list of images, which another branch's work changes now, and is a later record's when a driver that is also a library is asked for.
- **104. How long a library stays** (section 3.6). (a) For the session, never unloaded, `DllUnload` never called; (b) counted by its importers and unloaded, with `DllUnload`, when the last goes. **Recommended: (a).** Stage 2 keeps its images for the session (record 0004, R3) and the NT host unloads nothing, so (b) would have nothing to count but the first stage's audits, and an unload would free code a library may have left registered.
- **105. Libraries in the first stage's audit** (section 3.7). (a) The libraries already loaded are linked, none is loaded, a library not yet loaded leaves its names missing and is not recorded; (b) loaded as in stage 2, in the caller's `DeviceIoControl`; (c) loaded in a WINWDM thread the caller waits for. **Recommended: (a).** The first stage does not run in a WINWDM thread, where a library's `DllInitialize` may use the file services that refuse callers elsewhere, so (b) can refuse for the session a library stage 2 would load; (c) adds a hand-off to a thread for an audit path, which a later record may take up if an audit of libraries is asked for.
- **106. What refuses a library** (section 3.8). (a) As section 3.8: not read whole or over 8 MB, structured exceptions, not an image, a name of its own unlinked, a forwarded `DllInitialize` (given back), a failed `DllInitialize` (kept mapped, not used), a path too long, no pool for its bytes or pages for its mapping, each kept for the session; nesting over four, no memory for the library's record and the first stage not kept; a cycle refused; a forwarded export not given; (b) as (a), but an `AllowExceptions` value under the host's key allows a library's structured exceptions; (c) as (a), but a library linked with its missing names stubbed, as the first stage's `WK_LOAD_RUN` runs a driver. **Recommended: (a).** It refuses what would fault or half-work, and logs each once; (b) is a setting with nothing yet to need it; (c) runs code whose calls go to a stub.

## 8. Open points

- Libraries on Windows 3.x: not supported by record 0009's reads as they stand (section 3.10); their integration with those reads, and its tests, are to be done.
- The guest reading of section 5 with this branch's own image: `wt/wbulk`'s image, at this branch's base, stops before `Init_Complete` on Windows 95 OSR2 (`docs/testing/vmm-libraries.md`, section 2.1), which is that branch's to find.
