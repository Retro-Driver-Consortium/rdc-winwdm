# Libraries for hosted drivers on Windows 95: test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0020, `WINWDM.386` finding a module by name (rdc-usb-class-drivers' record 0023, W1 to W4). Every guest reading here is on QEMU, an emulator reading, and was taken once, a single reading.

## 1. Host tests

**Run:** `make -k check` in a copy of `src` of branch `wt/modlook` at the commit this record is committed with (the build host's GCC, under WSL), and `make build/WINWDM.386`.

**Observed:** 26 host test binaries and the surface script's self-test passed, among them `vmm_modlib_test`: "PASS: 121 library checks" (names taken as file names, the folder from `StaticVxD` or the Windows folder, exports by name and ordinal with forwarders and tables that do not fit refused, a library loaded once and shared, the refusals kept, cycles of one and of two libraries, the depth limit, no memory for a record, none loaded where loading is not allowed, every file read freed). The image linked. The loader's own file read (`libRead`) is not run on the build host.

## 2. On Windows 95 OSR2

The machine and its set-up are in each evidence file's head: an overlay over the OSR2 base, `WKLIBT.SYS` (the library, `src/qa/vmm_lib_drv.c`) in `C:\WINDOWS\WINWDM`, `WKLIBU.SYS` (imports `WkltValue` of `WKLIBT.SYS`) on QEMU's xHCI devnode and `WKLIBV.SYS` (imports `WkltValue` and `WkltAbsent` of `WKLIBX.SYS`, which is not installed) on its EHCI devnode, both devnodes given to `WINWDM.386` by the registry. `WINWDM.386` was loaded by a `device=` line, so there was no `StaticVxD` value and the folder was `<windir>\WINWDM\`. A driver fails its `DriverEntry` with E00F0000h plus the value `WkltValue` gave: 100h for each call of the library's `DllInitialize`, 1 when the path it was given has no `\Registry` prefix, 10h always.

### 2.1 The branch base's image stops before `Init_Complete`

`WINWDM.386` of `wt/wbulk` at `1a76d31`, this branch's base, with no library code: the console showed stage 2's start, the xHCI devnode taken and the kit's start-up checks passing, and nothing after them in 900 s; the screen was a blank text screen with a cursor. The image of this branch (SHA-256 `ef77f4fbf003307a635510ad69e7c15ef8e8af26be8607f0846d3db3c7ad3c5a`) stopped at the same line in three boots, each the first of a fresh overlay (300 s with both controllers, 900 s with both, 900 s with the xHCI alone), and nothing of the library code runs before `Init_Complete` (it runs only from `WkLoaderMap`, which stage 2 calls after it). So the stop is the base's, not this record's; why it stops was not looked into here (`docs/testing/vmm-file-services.md` says the base's file services have not been read in a guest). Evidence: `vmm-libraries/base-stops.txt`. A second boot of the first overlay stopped at the Windows 95 Startup Menu after the unfinished first boot, and is not a reading.

### 2.2 Before: dev's image

`WINWDM.386` of `dev` at `87d27ab`: `Init_Complete` came, `WKLIBU.SYS` was read and mapped with "2 imports, 1 missing", the missing one `WKLIBT.SYS!WkltValue`, and it was not started. Evidence: `vmm-libraries/osr2-before.txt`.

### 2.3 After: dev's image with this branch's library code

So that the library code could be read where the base's image cannot reach it, `WINWDM.386` was built from `dev` at `87d27ab` with `vxd_modlib.h`, `wdmmodhook.h` and `vxd_loader.c` of commit `07ab682`, the four names of dev's image-file calls and its Windows folder call put in place of the base's, and the file services' export table left out (`dev` has none). This is not the branch's image. Read, in this order (evidence: `vmm-libraries/osr2-after.txt`):

- `Init_Complete` with two devnodes owned; stage 2 loaded `WKLIBV.SYS` first.
- `WKLIBT.SYS` loaded from `C:\WINDOWS\WINWDM`: its `DllInitialize` ran ("wklib library: DllInitialize") and the loader logged "library WKLIBT.SYS loaded, DllInitialize succeeded".
- `WKLIBX.SYS` refused: "library WKLIBX.SYS not found or not read in WINWDM's folder: refused", then stage 2's "missing import WKLIBX.SYS!WkltAbsent"; `WKLIBV.SYS` mapped with "3 imports, 1 missing", so its import of `WkltValue` was linked, and it was not started.
- `WKLIBU.SYS` mapped with "2 imports, 0 missing", with no second line about `WKLIBT.SYS` and no second "wklib library: DllInitialize"; its `DriverEntry` returned `e00f0111`: one `DllInitialize` call, the path in the 9x form, the library shared by the two importers.

Not read: an import of a library by ordinal, a forwarder, a cycle, the depth limit and the folder from `StaticVxD` (host tests only); the first stage's use of a library; a library's code calling back into VxD services beyond `DbgPrint`; anything on the Windows 95 first release.

## 3. On NT 3.1 to 4.0

Nothing changes there; record 0020, section 3.10's account of W3 is a reading of the code. Host-only; not visible in a guest.
