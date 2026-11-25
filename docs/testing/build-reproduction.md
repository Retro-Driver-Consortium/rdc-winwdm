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
| `build/WDMHOST.SYS` | the same bytes as `bin/HOST/WDMHOST.SYS` as placed (replaced since, section 4), SHA-256 `0426c20b6bc05ed62103d4e901e8e09876b5bd619bf0a8fd9a7bbdcdb15e19eb` | the same bytes |
| `build/WINWDM.SYS`, `W100.SYS`, `W105.SYS`, `W110.SYS`, `W120.SYS`, `W130.SYS` | the same bytes as `bin/NT3/` | the same bytes |
| `build/PORTCLS.SYS`, `build/KS.SYS` | the same bytes as `bin/AUDIO/` | the same bytes |
| `build/USBD.SYS` | the same bytes as `bin/USB/USBD.SYS` | the same bytes |
| `build/libwinwdm.a` | the same bytes as `bin/libwinwdm.a` | the same bytes |
| `build/HOSTCTL.EXE` | 2 bytes differ, at file offsets `0x88` and `0x89`: the low half of the PE header's link time stamp, which Open Watcom's linker writes; the rest the same | the same bytes |

So the CRLF line endings changed no output built here.

**Not built:** the VMM images (`WINWDM.386` and the `W1xx.386` targets, which need NASM and JWlink), the Win16 and Win32 programs of `src/gui`, `WDMWAVE.DLL`, the NSIS installer, the floppy image and the release archive. Task 0.7 stays open for them.

## 3. The host tests

`make check` with the host's `gcc` 15.2.0 passes as recorded in [import-and-host-tests.md](import-and-host-tests.md).

## 4. The tracked driver host files refreshed

`bin/HOST/WDMHOST.SYS`, `HOSTCTL.EXE` and `WDMWAVE.DLL` as placed differ from a build of the current sources (section 2 compares the import build's `WDMHOST.SYS` and `HOSTCTL.EXE` with the placed files): a reading of the placed `HOSTCTL.EXE` answers `unknown command tree`, a command `src/qa/hostctl.c` handles. They were rebuilt from `dev` at `9d06ab2` with the tools and the command of section 1 (`build/WDMHOST.SYS`, `build/HOSTCTL.EXE`, `build/WDMWAVE.DLL`, `build/WAVETEST.EXE`) and the three replaced. Single build.

| File | Size | SHA-256 |
|---|---|---|
| `bin/HOST/WDMHOST.SYS` | 249856 | `00fab3bb8e6fd790f326d1e933990271ed8843393647320bc26fcc34ccca9c64` |
| `bin/HOST/HOSTCTL.EXE` | 70656 | `f39e67cc6d067bb7f3e7931e35906b2ebb087c9be4dfd46bb12c578836e8b7ac` |
| `bin/HOST/WDMWAVE.DLL` | 36352 | `ddde1ee05eb2ffe483efaeec6006ac42f120abbf82d0437e082dd921f4968926` |
| `bin/HOST/WAVETEST.EXE` (not replaced) | 45056 | `e44cc01b41e9a2b00f25c8418462886c87ebdb3c0cdb068eeda5b1ee4ff87271` |

The rebuilt `WAVETEST.EXE` has the same size and differs from the placed file in 3 bytes at file offsets `0x88` to `0x8a` (the link time stamp, as in section 2), so the placed file stays. The rebuilt `HOSTCTL.EXE` was run on the build host, a Win32 console program: `HOSTCTL tree` answers `open WDMHOST failed, error 2` (no host installed there) where the placed file answers `unknown command tree`. `HOSTCTL tree` against a loaded host was run in an NT 4.0 guest with these files: [wdmhost-bus-drivers.md](wdmhost-bus-drivers.md), section 4.9. `make -k check` and the text check pass. The hash of `WDMHOST.SYS` in section 2 and the matrix of `src/qa/evidence/rebuild-matrix.txt` describe the files as placed (a file of the evidence, kept as it was) and no longer match `bin/HOST`; the table above does.

## 5. The binutils: 2.45.90

The maintainers decided that rdc-winwdm's MinGW-w64 builds use the distribution's `binutils-mingw-w64-i686` 2.45.90.20260125-1ubuntu1+13.3 (SHA-256 of the `.deb` `f80c4b88b182bcbe94ea1e0d5f2e172f85f9fc280d47d04077349c67bf901a58`, `pool/universe/b/binutils-mingw-w64/` of the Ubuntu 26.04 archive), installed on the build host: it is the recorded binutils from here on, in place of section 1's table row. Section 1's GCC driver, unpacked outside `/usr`, calls the assembler and the linker by the absolute paths it was built with, `/usr/bin/i686-w64-mingw32-as` and `/usr/bin/i686-w64-mingw32-ld` (`i686-w64-mingw32-gcc-win32 -print-prog-name=ld`), which are this package's (`-Wa,--version` and `-Wl,--version` answer 2.45.90.20260125); the Makefile's other binutils come from `CROSS`, given as `CROSS=/usr/bin/i686-w64-mingw32-` so that they are the same package's. The earlier recorded version was 2.41.90.20240122-1ubuntu1+11.4, used by sections 2 and 4. `bin/`'s MinGW-w64 images were built with that earlier version and are not expected to match a build with 2.45.90 byte for byte (section 7 gives the sizes).

## 6. NSIS 3.11 from source

As `README.md`, "Build on Linux", gives it: the source `nsis_3.11.orig.tar.gz` (SHA-256 `9643566e50357918f23c0c4afdac0be8b5305b031b3aeb69f86c17a0a7eb469d`, `https://deb.debian.org/debian/pool/main/n/nsis/nsis_3.11.orig.tar.gz`), `src/installer/nsis-i386.patch` applied; SCons 4.8.1 (`SCons-4.8.1-py3-none-any.whl` from the Python Package Index, SHA-256 `a4c3b434330e2d7d975002fd6783284ba348bf394db94c8f83fdc5bf69cdb8d7`, unpacked and run from its folder); the Linux `makensis` built by the host's `g++` 15.2.0 with `scons VERSION=3.11 SKIPSTUBS=all SKIPPLUGINS=all SKIPUTILS=all SKIPMISC=all SKIPDOC=all NSIS_CONFIG_CONST_DATA_PATH=no PREFIX=<tree> install-compiler`; the stubs with `zlib`, the ANSI stub and plugins with `UNICODE=no zlib nsDialogs System`, both with `NSIS_SCONS_GNU_ENVPATHHACK=1`, and the Modern UI resources with `UIs` (that target asks for a Win32 zlib unless the other utilities are named in `SKIPUTILS`, which they were); for the cross builds an `i686-w64-mingw32-gcc` and `-g++` that run section 1's `i686-w64-mingw32-gcc-win32` (so with section 5's binutils 2.45.90). The data tree as `README.md` lists it, and with it `Include/nsDialogs.nsh` and `Include/System.nsh` from the source's `Contrib/nsDialogs` and `Contrib/System`, both copied into the data tree but absent from `README.md`'s list; `desktop.nsi`'s `MUI2.nsh` includes `nsDialogs.nsh`; `NSISDIR` set to it. What was used: `makensis` 3.11 (SHA-256 `e1ec758bf6c81f87aee0d26eb740bae7e7c413b23cfdfdd15fbc08fd83a5b2e0`), `Stubs/zlib-x86-ansi` (`f3ab85447ffa37edf21cf9efc4d18833272d459c19858b8157928cf9f7dfb394`), `Stubs/zlib-x86-unicode` (`b53778e591c0fed90ee318af438b49da6d13406e19d5c97589e3c16356ac4485`), `Stubs/uninst` (`ba82bb5d90262417a18cec6631bbd8b880020eb159b45f264a9145196dfb8f3a`), `Plugins/x86-ansi/nsDialogs.dll` (`ec7f6cedb12d12115b59fe14486d55ebb07b90d1e78eedf3e18c4aa4d11d3d74`) and `System.dll` (`49865a83bef6016a68dc5abac921ae0d0772157de8fa1c374f851368183e1e3d`). mtools 4.0.49 and Python 3.14.4 of the build host. Single build.

## 7. `main` as placed, every file of `bin/`

`main` (`82aa76b`) exported with git's conversion off and built in `src` with the tools of sections 1, 5 and 6 and those of [vmm-stage-2.md](vmm-stage-2.md), section 1 (NASM, JWlink): `make media build/KITCHK.EXE`, then `python3 qa/check_media.py` ("PASS: all twenty-three executable files match the distribution floppy, loader headers and 16-color icons."). Each file of `bin/` against the file the build stages in its place (`installer/release.py`'s mapping), in [build-reproduction/main-against-bin.txt](build-reproduction/main-against-bin.txt):

| Files of `bin/` | Against the build |
|---|---|
| `FEAUDIO/QEMUAUD.INF` | the same bytes |
| `NT3/WINWDM.SYS` and the five `W1xx.SYS` | 42504 bytes each against 43753 built |
| `AUDIO/PORTCLS.SYS`, `AUDIO/KS.SYS`, `USB/USBD.SYS` | 69255, 58697 and 23688 bytes against 69892, 58974 and 28079 built |
| `HOST/WDMHOST.SYS` | 184320 bytes, the same size built; 5590 bytes differ |
| `libwinwdm.a`, `libwinwdm-vmm.a` | 11300 and 9296 bytes against 12002 and 10016 built |
| `KITCHK.EXE`, `HOST/HOSTCTL.EXE`, `HOST/WAVETEST.EXE` | the same size; 3 bytes differ, at `0x88` to `0x8a`, the link time stamp |
| `NT3/SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` | the same size; 21 bytes differ: the link time stamp and, 3 bytes each, the time stamps of the six resource directories (read: each at offset 4 of a directory of the resource tree) |
| `HOST/WDMWAVE.DLL` | 35840 bytes against 36352 built: the placed file was not reproduced by this build |
| `WIN3/SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` | 6 or 8 bytes longer built, differing through the code: not built by this Open Watcom from this source [inferred: the NE images carry no time stamp] |
| `WIN3/WINWDM.386` and the five `W1xx.386` | 19457 bytes against 26305 built ([vmm-stage-2.md](vmm-stage-2.md), section 1, matched the first stage's evidence, not `bin/`) |
| `DESKTOP/SETUP.EXE`, `WINWDM.IMA` | differ: they hold the files above |

So the MinGW-w64 images and libraries differ from `bin/`'s; section 2 records matches with the earlier toolchain for the NT images and `libwinwdm.a`, but not `libwinwdm-vmm.a`; the Win32 programs reproduce but for time stamps; the Win16 programs, the VMM images, and so the installer and the floppy, do not, and `bin/`'s `WDMWAVE.DLL` was also not reproduced. The NSIS installer's own bytes (stub, plugins, script) were not compared apart from its payload.

## 8. `dev` with the programs of task 0.10

The branch of design record 0023 (the programs rebuilt with `src/rt`) at `26bf7d2`, its working tree clean, `dev` at `943b85a` merged in, built with sections 1, 5 and 6: `make check`, `make media build/KITCHK.EXE` and `make imports-package` (`check-imports: 20 images, 0 failed`, the NSIS installer built from source held to `desktop-setup.exe.allow`). `make media` fails: `mcopy` answers "Disk full". `dev`'s six VMM images are 206365 bytes each and `DESKTOP/SETUP.EXE` 967564, and the files the media script copies come to more than 2.7 MB (the six VMM images alone 1.24 MB) against the 1.44 MB floppy it formats (`mformat -f 1440`); question 133. `release.py` was attempted on `dev` but failed because `build/WINWDM.IMA` was missing, and no `dev` build is compared with `bin/` here: its sources differ from `main`'s by design.

## 9. The release as plain files, no floppy image

Question 133, the maintainers' answer: no distribution floppy ([design record 0027](../design/0027-no-distribution-floppy.md)). `make package build/KITCHK.EXE` builds the edition folders `build/WIN3`, `build/NT3` and `build/DESKTOP` and the host's files; `src/qa/check_media.py` checks them and, given an archive, that it holds the same bytes; `src/installer/release.py` stages them and `README.TXT` in `bin/` and writes the archive. Built from `dev`'s files with this change, in a copy of the working tree under `src`, with the tools of sections 1 and 6 and those of [vmm-stage-2.md](vmm-stage-2.md), section 1, and the binutils 2.45.90 of section 5 (`CROSS=/usr/bin/i686-w64-mingw32-` on the make command line, so that each of its tools is the installed package's, the objects built from a clean tree): `make check` (exit 0), `make package build/KITCHK.EXE` (exit 0), `python3 qa/check_media.py` (exit 0: the 23 executable files of the three folders and the host, their loader headers, the icons), `make imports imports-package` (exit 0; `check-imports: 20 images, 0 failed` for each, the NSIS installer held to `desktop-setup.exe.allow`), `python3 installer/release.py` with an archive name (exit 0) and `python3 qa/check_media.py` with that archive (exit 0: the 24 files, the 23 executables and `README.TXT`, with the built bytes under `bin/`, and no floppy image). Single build.

`check_media.py` with an archive fails when a file is missing from it, differs from the build, or a floppy image is in it; each was planted once in a copy of the archive (`NT3/W130.SYS` left out, one byte of `DESKTOP/SETUP.EXE` changed, a `WIN3.IMA` added), each caught with exit 1, the unchanged archive passing. Floppy images remain only as test media: `src/qa/qemu_guest.py` builds one from an edition folder (checked here: each of the three folders makes a 1474560-byte image with mtools), and the smoke wrapper of the branch's guest jobs carries the `DESKTOP` folder on one. Read once in a guest, single reading: on Windows NT 4.0 in QEMU the copied `DESKTOP` folder was installed and then uninstalled, the smoke exiting 0; after the uninstall `UNINST.EXE` was still in the WINWDM folder. The cause and whether the file goes at the next restart were not established.

## 10. The kernel images built with MSVC 6.0 (design record 0028)

Design record 0028 moves the kernel images and the test drivers from the MinGW-w64 cross compiler to MSVC 6.0 and the DDKs (maintainers: "MSVC now"). From its step 5 on, every one of them is built on a Windows build host by `src/installer/build_msvc.py`, with the kits of that record's section 2: MSVC 6.0 (`cl` 12.00.8804), the Windows 2000 DDK 5.00.2195 for the headers and the test drivers' import libraries, the Windows NT 4.0 DDK 4.00.1381 for the release images' import libraries, NASM 3.02 for Windows, and JWlink 1.9beta 13 built for Windows from source; their files' hashes are in `docs/references/README.md`, "The kernel images' kits", and each step's readings in `docs/testing/kernel-images-msvc.md`. `make` takes the images from `src/build`, where the script writes them, and keeps the host tests, the programs, the package and the media; the order is `build_msvc.py` first, then `make package`.

Sections 1 to 5 stay as the record of the builds they describe: the MinGW-w64 toolchain of section 1 and the binutils of section 5 built the images those sections compare with `bin/`, and they are history for the kernel images. The MinGW-w64 GCC of section 1 still compiles `mk/ndis.mk`'s check of the NDIS layouts, which builds no image.
