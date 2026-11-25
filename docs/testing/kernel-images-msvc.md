# The kernel images built with MSVC 6.0 and the DDKs

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0028's readings: the base build its comparisons are made with, the measurements its inventory rests on, and each step of the port. Each reading was run once: single readings. No guest was run for this record; the guest readings of the record's section 9 are queued, not read.

## 1. The base build

At `071e83f` (`dev`), with the toolchain of [build-reproduction.md](build-reproduction.md), section 1 (MinGW-w64 GCC 13.2.0 and its DDK headers, from the Ubuntu packages listed there) and the JWlink of [vmm-stage-2.md](vmm-stage-2.md), section 1 (https://github.com/JWasm/JWlink at `0613199039ec83adab3a9422523eabb991b7131b`, the binary with SHA-256 `8d5e8bd35c573301fab3bb3ee6f2acf4f740985a63e8fac0f3f26ce34a4f5381`), NASM of that record, under WSL 2. The command, in a copy of `src`:

```
make CC32=i686-w64-mingw32-gcc-win32 CROSS=i686-w64-mingw32- DDK_INCLUDE=<the unpacked tree>/usr/i686-w64-mingw32/include/ddk JWLINK=<jwlink> -j8 \
    kernel sdk build/PORTCLS.SYS build/KS.SYS build/USBD.SYS build/WDMHOST.SYS build/WKS064.SYS build/WKS076.SYS \
    build/WKEDUDMA.SYS build/WKEDUIRQ.SYS build/WKSPCI.SYS build/WKSCTRL.SYS build/WKSADPT.SYS build/WKUSBT.SYS \
    build/WKBUS.SYS build/WKLVLA.SYS build/WKLVLB.SYS build/WKLOADT.SYS build/WKSEHT.SYS build/WKLIBU.SYS \
    build/WKLIBV.SYS build/WKHID.SYS build/WKPCINT.SYS build/WKKS.SYS build/WKW110.SYS build/WKW110V.SYS \
    build/fsdiag/WINWDM.386
```

It exited 0. `python3 -I -B ../scripts/check-imports.py` over the six NT kernel images, the six VMM images, `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS` and `WDMHOST.SYS`: 53 self-test cases, 0 wrong; 16 images, 0 failed ([base-check-imports.txt](kernel-images-msvc/base-check-imports.txt)). Each image's imports as `check-imports.py --report` gives them: [base-imports.txt](kernel-images-msvc/base-imports.txt) (`WINWDM.SYS` and the `W1xx.SYS` 30 each, `PORTCLS.SYS` 13, `KS.SYS` 8, `USBD.SYS` 2, `WDMHOST.SYS` 96, the VMM images 66 VxD services each). The export tables of the five images that have one, as `i686-w64-mingw32-objdump -p` prints them: [base-exports.txt](kernel-images-msvc/base-exports.txt) (`PORTCLS.SYS` 4 names, `KS.SYS` 5, `USBD.SYS` 10, `WKLVLIB.SYS` 1, `WKLIBT.SYS` 2, numbered from 1 in the order of their names).

## 2. The syntax pass with MSVC 6.0

At the same commit, on a Windows build host: every C file of `src/kernel` and `src/host` (71) given to MSVC 6.0's `cl` 12.00.8804 (design record 0028, section 2, for its SHA-256) with

```
cl /nologo /c /Zs /W3 /Gd /I<src>\include /I<src>\kernel /I<src>\host /D_X86_=1 /Di386=1 /DSTD_CALL
   /D_WIN32_WINNT=0x0500 /DNTDDI_VERSION=0x05000000 <the file's defines> <file>
```

`INCLUDE` the Windows 2000 DDK's `inc/ddk/wdm`, `inc/ddk` and `inc`, then MSVC 6.0's `VC98/INCLUDE`, after a folder of three stand-ins for the headers that DDK lacks (`ntifs.h` and `usb.h` including `ntddk.h` and `usbdi.h`, `ntimage.h` including `winnt.h`). The file's defines: `/DWK_HOST /FI<src>\kernel\nt_legacy.h` for `src/host`; `/D_NTOSKRNL_ /D_NTSYSTEM_ /D_NTHALDLL_ /DWK_VMM` for `vxd_*.c` and `wdm*.c`; `/FI<src>\kernel\nt_legacy.h` for the NT backend's files and `ks_intersection.c`. 17 of the 71 files compiled with no error. Each file's count of errors and its most frequent codes: [syntax-pass.txt](kernel-images-msvc/syntax-pass.txt). A file stops at its first fatal error, and most stopped on the header combinations of the record's section 6 (error C2011, a type both `ntddk.h` and `wdm.h` declare), so the counts are not a measure of the work.

## 3. The C90 scan

At the same commit, with the MinGW-w64 `gcc` of section 1, under WSL 2: every C file of `src/kernel` and `src/host` with the flags and defines of its `src/Makefile` rule and `-fsyntax-only -Wdeclaration-after-statement -Wc90-c99-compat -Wno-long-long`. The 23 warnings in the sources (none counted in the DDK's headers): [c90-scan.txt](kernel-images-msvc/c90-scan.txt): designated initializers in `ks_connect.c` (4 lines) and `vxd_dma.c` (13), a flexible array member in `resident.c`, a declaration after a statement in `hload.c`, `hwdm.c`, `pcmidi.c` and `vxd_pnp.c`, and a `//` comment in `pcwavert.h`.

## 4. Step 1: the NT backend's images and `winwdm.lib`

Built on the Windows build host from the working tree of the step's commit, with the kits of design record 0028, section 2: `python -I -B src/installer/build_msvc.py --msvc <MSVC600> --w2kddk <the 2000 DDK> --nt4ddk <the NT 4.0 DDK's ddk folder> --keep-going nt selftest`, exit 0, no warning (`-WX`). It wrote `WINWDM.SYS`, `W100.SYS` to `W130.SYS` (28672 bytes each; the GCC images are 43753) and `winwdm.lib`.

- **The import check** (`check-imports.py` over the six images, against the lists the GCC images pass, unchanged): 53 self-test cases, 0 wrong; 6 images, 0 failed ([step1-check-imports.txt](kernel-images-msvc/step1-check-imports.txt)). The first build of the step did not pass it, and so showed what the record's sections 4.3 and 4.5 expect: it imported `ntoskrnl.exe!memcpy` (the local `memcpy` of `memory.c` was `stdcall` under `-Gz`, so the compiler's `cdecl` call went to the kernel), `ntoskrnl.exe!_aullshr` (the 64-bit shifts of `RtlFindLeastSignificantBit` and `RtlFindMostSignificantBit` in `bitmap.c`) and `ntoskrnl.exe!KeInitializeSpinLock` (an inline in MinGW's DDK, a kernel routine in the 2000 DDK's). `memory.c` now defines `memcpy` and `memset` `__cdecl` (`WK_CDECL`), `bitmap.c` scans the two halves of the value apart, and `nt_legacy.h` clears the lock inline under MSVC.
- **Against the base build** (section 1), name by name ([step1-compare.txt](kernel-images-msvc/step1-compare.txt)): the same 30 imports in each image; no export table in either. The same subsystem (native) and subsystem version 3.10, OS version 3.10, base `0x10000`, section and file alignment 4096 (`link` 6.00 took `-filealign:4096`), relocations, no DLL characteristics, time stamp 0, checksum valid. What differs, and why: the sections (`.text`, `.rdata`, `.data`, `INIT` and `.reloc`, where GCC gives `.text`, `.rdata`, `.bss`, `.idata` and `.reloc`): `link -driver` puts the zero-initialized data into `.data`, so no section is marked uninitialized, and puts the import descriptors and names into the discardable `INIT` section, the import address table staying in `.rdata`, as every driver the DDKs build has it; the file header's characteristics (`0x10e` for `0x306`: no debug-stripped flag, the local-symbols-stripped flag), which the NT loader does not read for a driver. Whether NT 3.1 to 4.0 load these images is not read yet in a guest (record 0028, section 9).
- **No folder of the build host in an image**: the 2000 DDK's remove-lock macros take `__FILE__`; `build_msvc.py` runs `cl` in `src` with the file named from there, so the images carry `kernel\queue.c` and `kernel\pci_device.c`, as the GCC images carry `kernel/queue.c` and `kernel/pci_device.c`. No string with a drive letter was found in the six images.
- **`wkcc.h`'s MSVC branch** (`src/qa/wkcc_test.c`, built and run by the `selftest` group): 15 checks, 0 failures ([step1-wkcc-test.txt](kernel-images-msvc/step1-wkcc-test.txt)). An altered copy of `wkcc.h` whose exchange and fetch-add return the value after, not before: 15 checks, 8 failures, the build's exit 1 ([step1-altered.txt](kernel-images-msvc/step1-altered.txt)).
- **The GCC build kept working**: `make kernel sdk check` with the toolchain of section 1, exit 0; every host test passed, the sources of `wkcc.h`'s GCC branch among them.

SHA-256 of the images, single build: `WINWDM.SYS` `49af70b6d1ce0a1fc19254e67c1438b8d9258165b0c741ef814e15d72830d413`, `W100.SYS` `c861f2da63fe6a2b73f89e93d0c28748bc685fd87d21af138c4833b9a6c4fa69`, `W105.SYS` `96785f100d7cbfc9d2ea14fa3db97edec344dd3ca878605bab3efea3ee36ab0f`, `W110.SYS` `300eeffd021ac51a33a3af7998d31ead89f520fba95d2558fc842c643c094aa3`, `W120.SYS` `15775c7344c2a18cafc2d901c85e4e64ccc412a147ed1ba4a213f7b0c5d82351`, `W130.SYS` `c1261e8eea9d13e83aeb358e2307026f6fab6a99edf79920263e2ae5457f9fc2`.

## 5. Step 2, in part: `KS.SYS` and `USBD.SYS`

Built as in section 4, groups `nt class selftest`, exit 0, no warning. `PORTCLS.SYS` is not built: the 2000 DDK's `portcls.h` declares the PortCls interfaces for C++ only (record 0028, section 6); its compile stopped with errors C2078 and C2059 in `portcls.c`, `portcls_resources.c` and `portcls.h` line 1317.

- **The import check** over the eight images: 53 self-test cases, 0 wrong; 8 images, 0 failed ([step2-check-imports.txt](kernel-images-msvc/step2-check-imports.txt)). Before it passed, it found `ntoskrnl.exe!ExAllocatePoolWithTag` imported in place of `ExAllocatePool` by both images (the 2000 DDK's pool tagging; `wkddk.h` takes the mapping off), and the link found `memcmp` unresolved in `KS.SYS` (the 2000 DDK's `IsEqualGUID` calls it; `memory.c` now defines it under MSVC beside the local `memset`).
- **Against the base build** ([step2-compare.txt](kernel-images-msvc/step2-compare.txt)): `KS.SYS` the same 8 imports, `USBD.SYS` the same 2; the export tables the same names at the same ordinals (`KS.SYS` 1 to 5, `USBD.SYS` 1 to 10, its three decorated names at the addresses of the routines they alias, as in the GCC image), from the `.def` files `build_msvc.py` writes from `ks.def` and `usbd.def`. Subsystem, versions, alignments, time stamp 0, checksum valid, as in section 4. What differs: the sections, as in section 4 (`INIT` for the import descriptors, no section of uninitialized data; the GCC `KS.SYS` also carries seven sections of debugging names that MSVC's link does not write); the file header's characteristics, `0x10e` for `0x2106` and `0x2306`: MSVC's images do not carry the DLL flag the GCC images do. The NT loader, the driver host's loader (`src/host/hload.c`) and the VMM backend's (`src/kernel/vxd_loader.c`) read no DLL flag (`hload.c` and `vxd_loader.c` test only `IMAGE_FILE_RELOCS_STRIPPED`); that NT and both loaders load the images is not read yet in a guest.
- `WINWDM.SYS` built again in the same run: the same bytes as in section 4.
- **The GCC build kept working**: `make kernel sdk check` and the class modules, `WDMHOST.SYS`, `WKPCINT.SYS`, `WKHID.SYS`, `WKKS.SYS`, exit 0; `check-imports.py` over its ten release NT images, 0 failed.

SHA-256, single build: `KS.SYS` `c18cc5d5cf7097903b46068be3edbc5567aea1b5a9900d43447396cca4a65a0c`, `USBD.SYS` `d9626f7205fc87f5bcffeedc195ab3921922c5646a6458332753e3733fd7c5f3`.
