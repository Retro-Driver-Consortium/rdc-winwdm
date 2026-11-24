# The build reproduced: the NT images and the driver host

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was built from source, with which tools, and how each output compares with `bin/` as placed (roadmap task 0.7, in part). Each build was run once: single readings. No guest was run for this record.

## 1. The tools

The i686 MinGW-w64 cross compiler, binutils and headers of Ubuntu 24.04 ("noble"), unpacked from the archive's packages into a folder of their own (`dpkg-deb -x`; nothing installed, no root needed), and run under WSL 2 on Ubuntu 26.04:

| Package | Version | SHA-256 of the `.deb` |
|---|---|---|
| `gcc-mingw-w64-i686-win32` | 13.2.0-6ubuntu1+26.1 | `869bdcfb8020d2b07b4b497bbdb8775e73fb81695cd7b70f97cc5b691c1e87c3` |
| `gcc-mingw-w64-i686-win32-runtime` | 13.2.0-6ubuntu1+26.1 | `34fe47512cb203ff0cfb52f1ca157c3b1d257b105913cf17875d6d72556de50e` |
| `gcc-mingw-w64-base` | 13.2.0-6ubuntu1+26.1 | `a30c07e807e9874ea93909448c5d6d37f9569ebe60ad32de8e490aad198538a3` |
| `binutils-mingw-w64-i686` | 2.41.90.20240122-1ubuntu1+11.4 | `5236ef254532c1f4ebddbce898e884fe9cc1ac4803092211ec615cbdeba7aafb` |
| `mingw-w64-i686-dev` | 11.0.1-3build1 | `903e09f47c0e441f9476a32efc745430a0cc39b1c33a13ea1f1d0414a24b7970` |
| `mingw-w64-common` | 11.0.1-3build1 | `4a42fd30fbc3838c58c929d8a4882682fc12408bb7a0e6cafa913c0f0a57c187` |

Each from `http://archive.ubuntu.com/ubuntu/pool/universe/` (`g/gcc-mingw-w64/`, `b/binutils-mingw-w64/`, `m/mingw-w64/`). This is the toolchain `README.md` names for the distributions in `bin/`, "GCC 13 and MinGW-w64 11 headers"; the other it names, "MinGW-w64 headers 12, GCC 14", was not tried.

Open Watcom 2, the binary snapshot the project builds from its repository (`https://github.com/open-watcom/open-watcom-v2`) at commit `7fc05beace33da698a26e252e02c639c6e470620`, the archive `ow-snapshot.tar.xz` its release for that commit carries (SHA-256 `89e90b7544cf3ea4a38124ec4c104a5027f31101405d7115c3f833daa465bb48`), its `binl64` tools.

The host's own `gcc` 15.2.0 and GNU Make 4.4.1 for `make check`.

The command, in `src`: `make CC32=i686-w64-mingw32-gcc-win32 CROSS=i686-w64-mingw32- DDK_INCLUDE=<the unpacked tree>/usr/i686-w64-mingw32/include/ddk` with the targets below, `WATCOM` set to the unpacked Open Watcom tree and its `binl64` on `PATH`.

## 2. What was built and how it compares

Built twice: from `main` as placed (commit `82aa76b`, the import, LF line endings, exported with git's conversion off) and from `dev` at `4e8187a` (CRLF line endings in the working tree but for the files `.gitattributes` keeps with LF).

| Output | Against `bin/` | `main` (LF) and `dev` (CRLF) |
|---|---|---|
| `build/WDMHOST.SYS` | the same bytes as `bin/HOST/WDMHOST.SYS`, SHA-256 `0426c20b6bc05ed62103d4e901e8e09876b5bd619bf0a8fd9a7bbdcdb15e19eb` | the same bytes |
| `build/WINWDM.SYS`, `W100.SYS`, `W105.SYS`, `W110.SYS`, `W120.SYS`, `W130.SYS` | the same bytes as `bin/NT3/` | the same bytes |
| `build/PORTCLS.SYS`, `build/KS.SYS` | the same bytes as `bin/AUDIO/` | the same bytes |
| `build/USBD.SYS` | the same bytes as `bin/USB/USBD.SYS` | the same bytes |
| `build/libwinwdm.a` | the same bytes as `bin/libwinwdm.a` | the same bytes |
| `build/HOSTCTL.EXE` | 2 bytes differ, at file offsets `0x88` and `0x89`: the low half of the PE header's link time stamp, which Open Watcom's linker writes; the rest the same | the same bytes |

So the CRLF line endings changed no output built here.

**Not built:** the VMM images (`WINWDM.386` and the `W1xx.386` targets, which need NASM and JWlink), the Win16 and Win32 programs of `src/gui`, `WDMWAVE.DLL`, the NSIS installer, the floppy image and the release archive. Task 0.7 stays open for them.

## 3. The host tests

`make check` with the host's `gcc` 15.2.0 passes as recorded in [import-and-host-tests.md](import-and-host-tests.md).
