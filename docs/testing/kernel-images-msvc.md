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
