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

**Not built:** the VMM images (`WINWDM.386` and the `W1xx.386` targets, which need NASM and JWlink), the Win16 and Win32 programs of `src/gui`, `WDMWAVE.DLL`, the NSIS installer, the floppy image and the release archive. Section 12.6 records what remains open for task 0.7 after the later builds.

## 3. The host tests

`make check` with the host's `gcc` 15.2.0 passes as recorded in [import-and-host-tests.md](import-and-host-tests.md).

## 4. The tracked driver host files refreshed

`bin/HOST/WDMHOST.SYS`, `HOSTCTL.EXE` and `WDMWAVE.DLL` as placed differ from a build of the current sources (section 2 compares the import build's `WDMHOST.SYS` and `HOSTCTL.EXE` with the placed files): a reading of the placed `HOSTCTL.EXE` answers `unknown command tree`, a command `src/qa/hostctl.c` handles. They were rebuilt from `dev` at `9d06ab2` with the command of section 1 (`build/WDMHOST.SYS`, `build/HOSTCTL.EXE`, `build/WDMWAVE.DLL`, `build/WAVETEST.EXE`) and the three replaced. Section 5 reconciles the recorded toolchain with the linker version in the refreshed host image. Single build.

| File | Size | SHA-256 |
|---|---|---|
| `bin/HOST/WDMHOST.SYS` | 249856 | `00fab3bb8e6fd790f326d1e933990271ed8843393647320bc26fcc34ccca9c64` |
| `bin/HOST/HOSTCTL.EXE` | 70656 | `f39e67cc6d067bb7f3e7931e35906b2ebb087c9be4dfd46bb12c578836e8b7ac` |
| `bin/HOST/WDMWAVE.DLL` | 36352 | `ddde1ee05eb2ffe483efaeec6006ac42f120abbf82d0437e082dd921f4968926` |
| `bin/HOST/WAVETEST.EXE` (not replaced) | 45056 | `e44cc01b41e9a2b00f25c8418462886c87ebdb3c0cdb068eeda5b1ee4ff87271` |

The rebuilt `WAVETEST.EXE` has the same size and differs from the placed file in 3 bytes at file offsets `0x88` to `0x8a` (the link time stamp, as in section 2), so the placed file stays. The rebuilt `HOSTCTL.EXE` was run on the build host, a Win32 console program: `HOSTCTL tree` answers `open WDMHOST failed, error 2` (no host installed there) where the placed file answers `unknown command tree`. `HOSTCTL tree` against a loaded host was run in an NT 4.0 guest with these files: [wdmhost-bus-drivers.md](wdmhost-bus-drivers.md), section 4.9. `make -k check` and the text check pass. The hash of `WDMHOST.SYS` in section 2 and the matrix of `src/qa/evidence/rebuild-matrix.txt` describe the files as placed (a file of the evidence, kept as it was) and no longer match `bin/HOST`; the table above does.

## 5. The binutils: 2.45.90

The maintainers decided that rdc-winwdm's MinGW-w64 builds use the distribution's `binutils-mingw-w64-i686` 2.45.90.20260125-1ubuntu1+13.3 (SHA-256 of the `.deb` `f80c4b88b182bcbe94ea1e0d5f2e172f85f9fc280d47d04077349c67bf901a58`, `pool/universe/b/binutils-mingw-w64/` of the Ubuntu 26.04 archive), installed on the build host: it is the recorded binutils from here on, in place of section 1's table row. Section 1's GCC driver, unpacked outside `/usr`, calls the assembler and the linker by the absolute paths it was built with, `/usr/bin/i686-w64-mingw32-as` and `/usr/bin/i686-w64-mingw32-ld` (`i686-w64-mingw32-gcc-win32 -print-prog-name=ld`), which are this package's (`-Wa,--version` and `-Wl,--version` answer 2.45.90.20260125); the Makefile's other binutils come from `CROSS`, given as `CROSS=/usr/bin/i686-w64-mingw32-` so that they are the same package's. The earlier recorded version was 2.41.90.20240122-1ubuntu1+11.4, used for the exact matches in section 2. The placed `WDMHOST.SYS` at `82aa76b` reports PE linker 2.41. The refreshed `WDMHOST.SYS` at `1cd3d6e` (249856 bytes, section 4) reports PE linker 2.45, as does the WSL rebuild in section 12.3. This is consistent with section 1's GCC invoking the installed 2.45.90 linker by absolute path during the refresh. The original refresh did not record a separate assembler version or command trace, so use of the matching installed assembler is inferred from the same GCC lookup. The placed MinGW-w64 images can differ from builds with 2.45.90 (section 7 gives the sizes).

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

## 11. The Win16 programs, the VMM images and `WDMWAVE.DLL` built on the Windows host

The outputs task 0.7 had not built: the three Win16 programs of `build/WIN3`, the six VMM images and `WDMWAVE.DLL`. They were built from this branch's sources with the recorded toolchain on the Windows build host, by one command, and each is compared with `releases/1.1-pre.md`. Single build, exit 0; no guest was run.

### 11.1 The command and the tools

With the script and each kit given by its absolute path, from a folder of the build's own, and the build written to a folder outside the tree (the form `README.md`, "Build on Linux", gives, with three groups):

```
python <repository>/src/installer/build_msvc.py --out <build folder> --msvc <MSVC 6.0> --w2kddk <Windows 2000 DDK> --nt4ddk <NT 4.0 DDK>/ddk --nasm <nasm.exe> --jwlink <JWlink.exe> --watcom <Open Watcom 2> nt vmm w32
```

The `nt` group builds the six `.SYS` images that `build_gui.py` copies beside the programs; `vmm` builds the six `.386` images, `fsdiag/WINWDM.386`, `kitload/WINWDM.386` and `libwinwdm-vmm.a`; `w32` runs `build_w32.py`, which builds `WDMWAVE.DLL` and then runs `build_gui.py` for `build/WIN3` and `build/NT3`. The run printed `build_msvc: kitload-check: no release VMM image holds WkVxdLoad; kitload/WINWDM.386 does` and ended `build_msvc: nt, vmm, w32 done`, exit 0. The twelve program images of the build were then held to their import lists, as `README.md`, "Build on Linux", runs it: `check-imports: 12 images, 0 failed`.

| Tool | Version | Recorded |
|---|---|---|
| MSVC 6.0 (`cl`) | 12.00.8804 | section 10; file hashes in `docs/references/README.md` |
| Windows 2000 DDK | 5.00.2195 | the same |
| Windows NT 4.0 DDK | 4.00.1381 | the same |
| NASM | 3.02 for Windows, SHA-256 `04ec2385879f7e1c45dbe76c4020970555de48eeb97c23f59620ede061328f51` | the same |
| JWlink | 1.9beta 13, 306176 bytes, SHA-256 `0e6fbcb520744ae2c41f5dc1da5bb2b6b7f18c5edfdb687beb1aafa13bde0c0f` | the same; built from https://github.com/JWasm/JWlink, commit `0613199039ec83adab3a9422523eabb991b7131b` |
| Open Watcom 2 | 2.0 (its `readme.txt`), its `binnt64` tools | https://github.com/open-watcom/open-watcom-v2; section 1 records the snapshot used there, commit `7fc05beace33da698a26e252e02c639c6e470620` |

The binutils 2.45.90 of section 5 build none of these outputs; their difference is in the MinGW-w64 images only.

The commands inside the script, by the rules of `src/mk/gui.mk`:

- `WDMWAVE.DLL`: `wcc386 -zq -bt=nt -3r -zl -s -i=rt -bd -ox -wx -we -fo=<object> mmdrv/wdmwave.c`; `wlink @mmdrv/wdmwave.lnk option nodefaultlibs,dosseg,map=<map> name <DLL> file rt/dll32.obj,<object> library rt/wkrt32.lib` (`wdmwave.lnk`: `system nt_dll initinstance terminstance`, `option start='_WkStartDll@12'`, `runtime windows=3.10`, and the three exports); then `python installer/pe_checksum.py <DLL>`.
- The Win16 programs (`build_gui.py`): each source with `wcc -zq -bt=windows -ml -zw -2 -zl -s -i=rt -i=include -i=gui -d<WK_SETUP or WK_INFO or WK_REMOVE> -fo=<object>`, linked by `wlink` with `system windows`, `option quiet,nodefaultlibs,stack=16000`, `name <program>.EXE`, `option map=<map>`, `option version=3.0`, the start-up `rt/gui16.obj` and the objects against `rt/wkrt16.lib`; the resources by `wrc -q -bt=windows -d<define> -fo=gui.res resources/gui.rc` and `wrc -q -bt=windows -30 gui.res <program>.EXE`.
- The VMM images: the C objects by `cl` with the VMM flags of `build_msvc.py`'s `vmm()`, the assembly by `nasm -f win32`, and the link by `jwlink @<object folder>/vxd-msvc.lnk name <image> option map=<map> file <target object>`, as `src/mk/v95.mk` and `src/mk/w3x.mk` have them (design record 0028, sections 4.6 and 7).

### 11.2 The comparison with `releases/1.1-pre.md`

| Output | Built size | Built SHA-256 | Placed size | Placed SHA-256 |
|---|---|---|---|---|
| `WIN3/WINWDM.386` | 157373 | `9ad6337eb6bf2146a18bf3a82d5860b9456e49b42810f5238326b0d43bd95506` | 19457 | `ac712e49369798c71ec03f79ed58eaef917e78755bdfe66ad693d001ed19e722` |
| `WIN3/W100.386` | 157373 | `3c0806bec9726ff44babd1a1f6d484f31dad5a5a5a83028b8be46739c9109362` | 19457 | `f4e71150db222e69669d091f2d0fb40800b52dfcb8902bd3d795d3e887adb937` |
| `WIN3/W105.386` | 157373 | `4a5c637a6e67254640362bc30b209635df4fe1e4d51147bc9a1df7d99536464b` | 19457 | `27c1e81678cd63d85173c569ca74309266bbda0af8fef5be4d6c5daa4f29070a` |
| `WIN3/W110.386` | 157373 | `db18a570ce3d121718bcd4a94555aaa1b88eff807cc5c9ff9f298a7cfa83d3b0` | 19457 | `232b7a27c16c8d4cb908afae31b6914dd9741a9eeab90248041eeb9f86a92ab3` |
| `WIN3/W120.386` | 157373 | `4fcd27e0e445440dbea9eac24e19607f0b3953e168f8c9cd708613441d5155fb` | 19457 | `6e7b7b24abe2b4550a6346f1c3e4d4295d12b15ab9d8375cb088ba405b24f905` |
| `WIN3/W130.386` | 157373 | `1bd4c8a26d69f18c1f4446dd80768215279884defc621927efebfd9eedb11109` | 19457 | `4542c6bfbafb92544f885506b8424366d817f7d483b0d5894fe032ee39984e14` |
| `WIN3/SETUP.EXE` | 15988 | `d3c99ad8d3344c71063dbfc8b3e05e7294d94c556674e16041d73f76db42b263` | 28878 | `95c1d8f72980d42dfe6fde7d99748308a274a7aeb6ee420a872dbaa954bb0e6d` |
| `WIN3/INFO.EXE` | 5956 | `a8471fce4a044496cfbc7b1b0dda64071cd74e5860c4eba7e60d264c8b1ef006` | 7026 | `d99e8c3e7d08940585c7d7ae1bea5422650fffc6558a4551af0b4a1f8916125d` |
| `WIN3/UNINST.EXE` | 15606 | `ff51654c9c751c0fe8232847fe5bdc5e9419f6c5b791654a5ad014fd10d282a2` | 28498 | `ba9eb46b77a1faeac8aea6c0d409981737a6d1de1b71c4abcea7ae08fd8b253f` |
| `WDMWAVE.DLL` | 15360 | `c16bdfac31b609a4193393a4d84637e16fff754658c1da33c2f51869ebc07738` | 35840 | `e8ea0e5b83016c20192bd37cf8f2c74dc43396f5c7743a474f8c94ba0a9e9917` |

None of the ten reproduces the placed bytes; each difference has a recorded cause:

- **The Win16 programs** link the run time of `src/rt` in place of Open Watcom's library since roadmap task 0.10 and design record 0023 ([programs-runtime.md](programs-runtime.md), section 3, whose earlier build gives 15974, 5958 and 15600 bytes against `bin/WIN3`'s 28878, 7026 and 28498). The placed programs carry Open Watcom's run time. No kit is missing for a build of the current sources, but the placed bytes need the sources before task 0.10 and the Open Watcom build that made them, which is not recorded: the recorded Open Watcom 2 does not reproduce `main`'s Win16 programs either, 6 to 8 bytes longer and differing through the code (section 7).
- **The six VMM images** differ by source. `bin/WIN3`'s 19457-byte images were built before the VMM backend's PE loader was added and carry none of its strings ([vmm-stage-2.md](vmm-stage-2.md), section 1; `releases/1.1-pre.md`, section 3). This build's images carry the loader and the services added since. No kit is missing for a build of the current sources, but the placed bytes need the sources before the loader and the build that made them, which is not recorded: the recorded GCC, NASM and JWlink toolchain built `main`'s images at 26305 bytes, also not `bin/`'s (section 7).
- **`WDMWAVE.DLL`** differs in toolchain and in source. This build uses Open Watcom 2 and the run time of `src/rt` (the `w32` rule); the placed 35840-byte file needs the earlier sources and the build that made them, which is not recorded: the MinGW-w64 build of section 7 did not reproduce it (36352 bytes from `main` as placed), nor did the rebuild of `dev`'s file with that toolchain (36352 bytes, section 4).

This build produced and compared all ten outputs. Each differed from its placed counterpart. Section 12.6 records the remaining work for task 0.7. The Explorer installer and the release archive, which hold these files, are not built here; the installer's compile check, with dummy inputs, is [installer-compile-check.md](installer-compile-check.md).

## 12. Historical release build on Windows and WSL

Single builds from fresh `git archive` exports of `82aa76b` (31 placed entries) and `1cd3d6e` (three refreshed host entries). Git ran with `-c core.autocrlf=false`. The import's 272 source-tree files matched their Git blobs, and the refresh retained the CRLF conversion specified by its own `.gitattributes`. The refresh has the same `src/` tree as its parent `9d06ab2`, the source named in section 4. Both exports use the historical build recipes. No guest was run.

### 12.1 Build method and tools

On Windows, Python ran the historical `src/Makefile` recipes directly. Run the following from the exported `src` directory. Set `WATCOM` to the Open Watcom kit, prepend its `binnt64` directory to `PATH`, set `INCLUDE` to the kit's `h/nt` and `h` directories (separated by a semicolon), and create `build` if absent.

```text
wcc386 -zq -bt=nt -3r -fo=build/hostctl.obj qa/hostctl.c
wlink system nt option quiet runtime console=3.10 name build/HOSTCTL.EXE file build/hostctl.obj library advapi32
wcc386 -zq -bt=nt -3r -fo=build/wave_client.obj qa/wave_client.c
wlink system nt option quiet runtime console=3.10 name build/WAVETEST.EXE file build/wave_client.obj library winmm
wcc386 -zq -bt=nt -3r -i=include -fo=build/guest_check.obj qa/guest_check.c
wlink system nt_win option quiet runtime windows=3.10 name build/KITCHK.EXE file build/guest_check.obj
wcc386 -zq -bt=nt -3r -bd -ox -wx -we -fo=build/wdmwave.obj mmdrv/wdmwave.c
wlink @mmdrv/wdmwave.lnk name build/WDMWAVE.DLL file build/wdmwave.obj
python installer/pe_checksum.py build/WDMWAVE.DLL
```

On the `82aa76b` export, save the following as `gui_only.py` in a scratch directory and run `python <path-to-gui_only.py>` from the exported `src` directory. It lets the original `installer/build_gui.py` compile, link and apply resources to both GUI editions by deferring copies of missing SYS and VMM images. Present files are copied normally.

```python
import runpy
import shutil
from pathlib import Path

copy2 = shutil.copy2
def copy_built_image(src, dst):
    if Path(src).is_file():
        return copy2(src, dst)
    print("Deferred missing driver:", Path(src).name)
shutil.copy2 = copy_built_image
runpy.run_path("installer/build_gui.py", run_name="__main__")
```

Create `build/FEAUDIO` if absent and write `build/FEAUDIO/QEMUAUD.INF` from `installer/QEMUAUD.INF` by converting LF to CRLF, as in the Makefile. Section 12.2 compares that INF, the three standalone EXEs, the six GUI EXEs and the refreshed `HOSTCTL.EXE` from the Windows pass. Section 12.3 also compares the Windows build of `WDMWAVE.DLL`.

| Tool | Version | Source and executable |
|---|---|---|
| Git for Windows | 2.54.0.windows.1 | Scoop Git package using Git for Windows `PortableGit-2.54.0-64-bit.7z.exe`, `git.exe` |
| CPython for Windows | 3.14.4 | Scoop Python package using Python.org `python-3.14.4-amd64.exe`, `python.exe` |
| Open Watcom for Windows x64 | 2.0 beta | Windows installation from [Open Watcom](https://github.com/open-watcom/open-watcom-v2), `binnt64/wcc.exe`, `wcc386.exe`, `wlink.exe` and `wrc.exe` (binary hashes below) |
| 7-Zip for Windows x64 | 26.00 and 26.01 | Installed 7-Zip distribution and Scoop 7-Zip package, respectively. Used for readback only. |

The Windows version recheck gave `git version 2.54.0.windows.1` from `git --version` and `Python 3.14.4` from `python --version`. The reference extraction script selects the installed 7-Zip executable. Its `7z i` reports 26.00 (x64), SHA-256 `4a41aa37786c7eae7451e81c2c97458d5d1ae5a3a8154637a0d5f77adc05e619`. The executable on `PATH` reports 26.01 (x64), SHA-256 `2bff20bd679d45166b8c2d039044a4ca16189e6d69ff9c82345b4c1306986ec4`. A readback with each executable using `7z x -aot` matched the retained names and bytes of all 21 NSIS members and all 24 FAT12 members in both the placed and rebuilt containers.

| Open Watcom executable | SHA-256 |
|---|---|
| `wcc.exe` | `35936e76d3320649e316c1978aace0537e353aa55a3b1d22d5628f3de60fd595` |
| `wcc386.exe` | `593d8963a93e544fa60b45b4f2138e5cdb17fc0039c2024cfee0fc0f5894c9d9` |
| `wlink.exe` | `6a369145ad66069691dd01a7fae45e44223d030fbf8597cbc7d22dde9f7bf50d` |
| `wrc.exe` | `6a2b02f1ac131323d939b46e08f980dc6f883b3b9222cadb78b5c7a7ae353241` |

The four Windows executables match the `binnt64/` members of the section 1 snapshot archive, `ow-snapshot.tar.xz` from Open Watcom commit `7fc05beace33da698a26e252e02c639c6e470620` (SHA-256 `89e90b7544cf3ea4a38124ec4c104a5027f31101405d7115c3f833daa465bb48`).

On Ubuntu 26.04 under WSL 2, the corrected `build.sh` copied the source directories of each export into fresh build trees, set `LC_ALL=C` and ran the historical tool recipes directly. It used `kernel/resident.c` for `vxd_resident.o` and linked each of the six VMM targets with `kernel/vxd.lnk`. It compiled the NT and class drivers and both versions of the host with the installed i686 DDK headers, linked the SYS files with `--no-insert-timestamp`, and ran `installer/pe_checksum.py` for both `WDMHOST.SYS` and `WDMWAVE.DLL`. The two SDK archives were built with `ar rcs`, with the VMM resident objects prepared by `objcopy`.

For packaging, the script built the Watcom host clients, staged the rebuilt NT and VMM drivers and host images, ran the import's `python3 installer/build_gui.py` and then `makensis -V2 installer/desktop.nsi` with the source-built NSIS data tree. It ran `sh installer/mkmedia.sh` to format and populate the FAT12 image with mtools. `run2.out` reported "Built 21 of 21 outstanding entries". The run also published a wave DLL from each export.

| WSL tool | Version and source |
|---|---|
| i686 and x86-64 MinGW-w64 GCC | GCC 13-win32, Ubuntu `gcc-mingw-w64-i686` and `gcc-mingw-w64-x86-64` packages `13.2.0-6ubuntu1+26.1` |
| i686 and x86-64 MinGW-w64 binutils | GNU ld, as, ar and objcopy 2.45.90.20260125, Ubuntu packages `binutils-mingw-w64-i686` and `binutils-mingw-w64-x86-64` `2.45.90.20260125-1ubuntu1+13.3` |
| MinGW-w64 headers and libraries | Ubuntu `mingw-w64-common`, `mingw-w64-i686-dev` and `mingw-w64-x86-64-dev` `13.0.0-2ubuntu1` |
| NASM | 3.01, the Ubuntu `nasm` kit of [vmm-stage-2.md](vmm-stage-2.md), section 1 |
| JWlink | 1.9beta 13, same build as [vmm-stage-2.md](vmm-stage-2.md), section 1, SHA-256 `8d5e8bd35c573301fab3bb3ee6f2acf4f740985a63e8fac0f3f26ce34a4f5381` |
| Open Watcom for Linux x64 | 2.0 beta, `binl64` from the snapshot of section 1. `wcc` SHA-256 `b8e2e940158601623807051f36e392c8e10a4239f7c941f0fe038844edf83035`, `wlink` SHA-256 `c61bc8ca547392feb82972299a0dc2a50e75acd8b3577c87f5edfac7219b9126` |
| NSIS | 3.11, the source build and data tree of section 6. `makensis` SHA-256 `e1ec758bf6c81f87aee0d26eb740bae7e7c413b23cfdfdd15fbc08fd83a5b2e0` |
| GNU mtools | 4.0.49, the WSL installation (`mformat -V`) |

The version log covers both MinGW targets. The build commands used the i686 tools, and GCC resolved `as` and `ld` to the installed i686 binutils. The run used Ubuntu's Python 3, Bash, `sh` and GNU coreutils. Their exact versions were outside the capture in `versions.txt` and the build environment could not be queried for this record update. Bash and coreutils run commands, copy and stage inputs, and hash outputs. These steps do not generate the linked payload bytes, though staging times can feed media metadata. Python runs the checked-in GUI build driver and PE checksum script. Those scripts supply the tool commands and checksum calculation, so the Python version remains a provenance gap even where the observed result is accounted for. The build script, command log and version log have SHA-256 `afd9f029b91bcb70a48d98e252df882c221c6feeb5ed9eaaf1fdb3e30ada7e9e`, `056191e4245ba8db7ee4a4a36b5ab09891fd0862907d087639df99b2dfd35c49` and `00a5c32837f27e9a656da5adf5ed384fb647c934e92ad3d362d01c6b0e5718db`, respectively.

### 12.2 Initial comparison of all 34 entries

Matched the exported reference byte counts and SHA-256 hashes to [the release manifest](../../releases/1.1-pre.md) for all 34 entries. Then compared whole files, using the WSL outputs where published and the Windows outputs for the other entries. The table gives the raw rebuild hashes. For PE images the comparison zeroed the COFF link stamp and the export, resource-directory and debug-directory stamps where present. For populated, valid PE checksums it recomputed the checksum after zeroing the stamps, which removes changes derived from those stamps while preserving checksum validation. For the NSIS installer it also verified the trailing CRC-32 over bytes from offset 512 through the end of the payload and recomputed that CRC after normalisation. For archives it zeroed the ar member dates and the COFF timestamps inside the ordinary object members. The Win16 NE files have no link timestamp field and their NE checksum words are already zero. The VMM images are LE. Paths, headers apart from the stamp and derived checksum fields, and code and data were compared as built.

| Placed file at `82aa76b` | Build | Built bytes | Rebuilt SHA-256 | Result |
|---|---|---:|---|---|
| `AUDIO/KS.SYS` | WSL | 58974 | `5cf540dadc761e8d30c3ab00ea7657382e81d37f2544d4a80ee6b77c80f562dd` | Different |
| `AUDIO/PORTCLS.SYS` | WSL | 69892 | `26abe93e49470395e77f3e024a84fd3fd2358749bd7e8b8fa1d08aca37c5515c` | Different |
| `DESKTOP/SETUP.EXE` | WSL | 475221 | `fbe2c4e0334b71e963e49afe1e54336aec4e992124e40584b141443579e11fbd` | Different |
| `FEAUDIO/QEMUAUD.INF` | Windows | 751 | `4ee8594a39721cf6f9df743a8e3405b918928d82439f126ccb0aef8fa5fd2c2d` | Exact |
| `HOST/HOSTCTL.EXE` | Windows | 67584 | `9994f29ade008d43ad8961165f926ceec1ffffb7820eb2bbfe199bebdfd00d3f` | Timestamps only |
| `HOST/WAVETEST.EXE` | Windows | 45056 | `1fe8706924c39b8719a5c35e32007139c7fe2bf5d10055beedf509543ef21e53` | Timestamps only |
| `HOST/WDMHOST.SYS` | WSL | 184320 | `fd4ddd823939f5202a26bd0e5e7afdf8d356d0a99e6cd0684065fb7c5e9eecd8` | Different |
| `HOST/WDMWAVE.DLL` | WSL | 36352 | `3b7c8d978fbb15db08beb0b60f1c7ea0a87577a565f3a588e1e435eec9e86cf4` | Different |
| `KITCHK.EXE` | Windows | 33280 | `86492408525e2f0faa81e4ca1aefc74136e783a5891f2fe825a3cede441e67cc` | Timestamps only |
| `NT3/INFO.EXE` | Windows | 34304 | `7592300864082e6df6aadac47fe40c17bc616e056c6de8b7b5f3ce33d800c800` | Timestamps only |
| `NT3/SETUP.EXE` | Windows | 44032 | `dd255c33b56103f0ffd4aa697dfc47fc03999a5b6e40f804e09b7cf1997d42d3` | Timestamps only |
| `NT3/UNINST.EXE` | Windows | 43520 | `1c154f66fb1fd963b1dfbd6fdf616703a213d3e5fabc789b091e3554faed1ef1` | Timestamps only |
| `NT3/W100.SYS` | WSL | 43753 | `005536b2b0b3206469692054c725ff8057da2930ce1febee29a3cd877650000c` | Different |
| `NT3/W105.SYS` | WSL | 43753 | `8dac5d287c51a1ff2295cbb26f0a44860b4dccf982f8aa8828e4de924088c05c` | Different |
| `NT3/W110.SYS` | WSL | 43753 | `93a720ca09efeffb2e50c131f649dd605bb57312d5a439aecc020d8eaa60f509` | Different |
| `NT3/W120.SYS` | WSL | 43753 | `8383fc04215609b73c06ccb1b5c2fdbf9fdb2906f9b5ebcb526d67e7ada8575f` | Different |
| `NT3/W130.SYS` | WSL | 43753 | `46a73fa31987958dab384cbfabfdc7b3c2e9558f1ddb99dec47b5863803a281f` | Different |
| `NT3/WINWDM.SYS` | WSL | 43753 | `55f61f9fc1aed41907d616b0b811f97d4bd0bd0dc1362517e081fe3a11345a5e` | Different |
| `USB/USBD.SYS` | WSL | 28079 | `adee0a69a84be00a5505fda4bcc66ffef14aa3c5affc0f33dee5c8f7addd24de` | Different |
| `WIN3/INFO.EXE` | Windows | 7034 | `c39aae44249b5dc881460ab85dc3d28cb74168ccb671878cb1b6946964fa9e9d` | Different |
| `WIN3/SETUP.EXE` | Windows | 28888 | `d90d9fb646ed6e08b84b9235d1f91e47e1520ce660a254c80ccd18c56e466ced` | Different |
| `WIN3/UNINST.EXE` | Windows | 28508 | `c08807f3671ee0b440e98656d8f5b1fa39c50d72210cb2e83e9ec774d0eae035` | Different |
| `WIN3/W100.386` | WSL | 26305 | `f0722bb0ce6d514882eb0a1fee4457f374d0ce83deb7c34d5c021ad9217b4a8f` | Different |
| `WIN3/W105.386` | WSL | 26305 | `a84c41cb252e30ad4f95acfa27ac6852020609f9db7e8a41807938aa0dd5a8de` | Different |
| `WIN3/W110.386` | WSL | 26305 | `ba6a84a28bd22126c48a414e0003c7da858d177ef66e5eb4f5ebdd3b7de167e0` | Different |
| `WIN3/W120.386` | WSL | 26305 | `499ef7fc284f8ef5dff2be1f6410c15b26845502399439cfdf167542d6cf206e` | Different |
| `WIN3/W130.386` | WSL | 26305 | `4a2f6a0b87b15643f9ed70835f070811bf5876260234be1726688d871f5cdc7e` | Different |
| `WIN3/WINWDM.386` | WSL | 26305 | `3e3f140d0ef324ec13e7d8425c8e14a6578c737b081a1c4d2f56cf20b839deea` | Different |
| `WINWDM.IMA` | WSL | 1474560 | `622e826cacdbeb3232ef9e8d9db32ee82c2f1c72cccb6400a15ab438eacc3cae` | Different |
| `libwinwdm-vmm.a` | WSL | 10022 | `26592f958ac1dafab2de263197ba9d151feb16a04bf5bc6c5f6bb73f1e098e48` | Different |
| `libwinwdm.a` | WSL | 12002 | `42301d5e03b202a3c6ed2014d4201d4ed6adab232f70d41204cb3ef38c6e7726` | Different |

| Refreshed file at `1cd3d6e` | Build | Built bytes | Rebuilt SHA-256 | Result |
|---|---|---:|---|---|
| `HOST/HOSTCTL.EXE` | Windows | 70656 | `a23b59a455b3a1e46053c63ec23be9b7ca0d12d350b8579f00f0f68c3c385bd5` | Timestamps only |
| `HOST/WDMHOST.SYS` | WSL | 249856 | `dee07fa945ec3982e2f7711f5d51ec7897ee6b13ad4f16fcf5092a32b39fb9b2` | Different |
| `HOST/WDMWAVE.DLL` | WSL | 36352 | `1a0df15d04caab7732dae6f83c636c2ddfff042021ec2faa976b5c07f6e9a578` | Timestamps only |

In this pass, the placed files account for **1 exact, 6 timestamps only and 24 other differences**. The refreshed host files account for **2 timestamps only and 1 other difference**. Section 12.5 gives the totals after the controlled repeat.

### 12.3 Causes of the 25 initial differences beyond timestamps

The table assigns each manifest entry one primary result. A payload difference
means there is positive evidence of a different functional input. Some entries
with an identified cause still have individual bytes awaiting a historical build
or an explanation. The scratch readings are reproducible with
`classify3.py` (PE, COFF and LE sections), `imports3.py` (PE import names and
hints), `layout3.py` (NE and FAT12), `package3.py` (NSIS records) and
`watcom3.py` (Win16 link maps and wave trace experiment). The comparisons read
copies of the release files and leave the reference bytes intact.

| Release entry | Primary result | Byte evidence and historical input |
|---|---|---|
| `AUDIO/KS.SYS` | Toolchain | The section 2 toolchain reproduces the whole file. With binutils 2.45.90 and the historical CRT, eight raw bytes each change in `.text` and `.rdata`. The WSL CRT then changes another 143 `.text` bytes, one `.rdata` byte, eight import hints and seven DWARF sections. The latter carry `memcmp.c` paths marked MinGW-w64 11.0.1-3build1 versus 13.0.0-2ubuntu1. |
| `AUDIO/PORTCLS.SYS` | Toolchain | The section 2 toolchain reproduces the whole file. The newer linker changes eight raw bytes each in `.text` and `.rdata` with the historical CRT. The WSL CRT adds the same `memcmp.c` code, data and debug differences as KS, and changes 13 import hints. |
| `DESKTOP/SETUP.EXE` | Container and payload, see 12.6 | NSIS 3.11 stub metadata, file times, offsets and CRC, plus the bundled driver changes, two distinct host inputs and changed ANSI plugins. See the NSIS reading below. |
| `HOST/WDMHOST.SYS` (placed) | Toolchain | The section 2 toolchain reproduces the whole file. Binutils 2.45.90 with the historical headers and libraries changes 5,576 raw `.text` bytes and eight `.rdata` bytes. Using the WSL libraries then changes 87 import hints, 310 raw `.eh_fram` bytes and 1,273 raw `.text` bytes between the two 2.45 builds. Imported names and order agree. |
| `HOST/WDMWAVE.DLL` (placed) | Payload | `src/mmdrv/wdmwave.c` in the import already contains `WDMWAVE_TRACE` initialization and file logging. The rebuild imports `GetEnvironmentVariableA`, `GetTickCount`, `SetFilePointer` and `wvsprintfA` and contains the trace format strings. The placed DLL lacks these. Removing the logger and its six call sites from a scratch copy restores the 35,840-byte size and exactly matches `.idata`. `AUTO`, `DGROUP`, three export-address bytes and `.reloc` still differ in the trial. The placed DLL's full source is unidentified. The only tracked wave source change from the import to the refresh is its licence comment. |
| `NT3/W100.SYS` | Toolchain | Whole-file match with the section 2 toolchain. Binutils 2.45.90 changes eight raw bytes each in `.text` and `.rdata` with the earlier MinGW-w64 libraries. The later libraries change 30 hints in 31 bytes of `.idata`, preserving names and order. |
| `NT3/W105.SYS` | Toolchain | Whole-file match with the section 2 toolchain. Same 8/8/31 changed section-byte counts as `W100.SYS`. |
| `NT3/W110.SYS` | Toolchain | Whole-file match with the section 2 toolchain. Same 8/8/31 changed section-byte counts as `W100.SYS`. |
| `NT3/W120.SYS` | Toolchain | Whole-file match with the section 2 toolchain. Same 8/8/31 changed section-byte counts as `W100.SYS`. |
| `NT3/W130.SYS` | Toolchain | Whole-file match with the section 2 toolchain. Same 8/8/31 changed section-byte counts as `W100.SYS`. |
| `NT3/WINWDM.SYS` | Toolchain | Whole-file match with the section 2 toolchain. Same 8/8/31 changed section-byte counts as `W100.SYS`. |
| `USB/USBD.SYS` | Toolchain | The section 2 toolchain reproduces the whole file. Binutils 2.45.90 adds a 4,096-byte raw `.rdata` section and changes 12 `.text`, 14 `.edata` and nine `.idata` bytes with the earlier libraries. Only two import-hint bytes change between the two newer-linker builds. |
| `WIN3/INFO.EXE` | Embedded linker path | The absolute output name is the first NE nonresident name. Substituting the placed length-prefixed name and alignment padding, and correcting the NE name length, segment and resource offsets and first-sector field at `NE+0x38`, matches the whole file for both Windows and WSL. |
| `WIN3/SETUP.EXE` | Watcom CRT difference | The same path normalisation leaves 3,340 code bytes and three data bytes. The link map places the entire code residue in Open Watcom's `lib286/win/clibl.lib` contribution. The first changed implementation is in `__lseek.c` at code offset `0x2f61`; downstream code shifts by six bytes before padding realigns it. The three data bytes are in the CRT's `XI` and `YI` tables. Application code before `_TEXT`, resources and relocation records match. The original Open Watcom v2 Win16 library snapshot is needed; its commit is unknown. |
| `WIN3/UNINST.EXE` | Watcom CRT difference | The same path normalisation leaves 3,337 code bytes and three data bytes. The link map and aligned comparison show the same CRT change as Setup, starting in `__lseek.c` at code offset `0x2ea1`. The three data bytes are in the CRT's `XI` and `YI` tables. Application code before `_TEXT`, resources and relocation records match. Needs the same original Watcom library snapshot. |
| `WIN3/W100.386` | Payload | The `82aa76b` build links `vxd_loader.c` through `kernel/vxd.lnk` and dispatches `WK_IOCTL_LOAD` in `vxd.asm`. The placed image lacks the loader diagnostics. One LE object's virtual size grows from 17,744 to 23,760 bytes, page count from five to six and page-data offset from 1,696 to 2,528. The shipped pre-loader source revision is absent from the imported Git history. |
| `WIN3/W105.386` | Payload | Same loader and LE size, page and offset changes as `W100.386`. |
| `WIN3/W110.386` | Payload | Same loader and LE size, page and offset changes as `W100.386`. |
| `WIN3/W120.386` | Payload | Same loader and LE size, page and offset changes as `W100.386`. |
| `WIN3/W130.386` | Payload | Same loader and LE size, page and offset changes as `W100.386`. |
| `WIN3/WINWDM.386` | Payload | Same loader and LE size, page and offset changes as `W100.386`. The rebuilt default image exactly matches the hash in the imported first-stage PE-loader evidence. |
| `WINWDM.IMA` | Container and inherited payload differences | mtools 4.0.43 versus 4.0.49, volume serial, FAT dates, allocation and member bytes. The placed image additionally has 140 nonzero bytes in a free sector. See the FAT12 reading below. |
| `libwinwdm-vmm.a` | Toolchain and build recipe | The historical kit reproduces the whole archive using the original Makefile (section 12.5). Switching only binutils to 2.45.90 changes three of four COFF member records and shifts archive index offsets. All four named COFF section bodies agree, and member order and timestamps agree. The initial direct WSL recipe also passed literal `.text$$data` and `.text$$state` to `objcopy`. Make expands those names to `.text$data` and `.text$state`, as in the placed archive. |
| `libwinwdm.a` | Toolchain | The section 2 toolchain reproduces the whole file. The two binutils 2.45.90 builds match each other exactly. Against the placed archive, five of seven COFF object records differ, while the raw bytes of every named object section agree. Member dates and COFF stamps are zero. The changed COFF record lengths move 32 bytes of the ar index. |
| `HOST/WDMHOST.SYS` (refreshed) | Toolchain | The original refresh Makefile with the historical GCC and MinGW-w64 kit and binutils 2.45.90 reproduces the whole file (section 12.5). The initial WSL build with the same linker version and the newer MinGW-w64 kit differs by 94 import hints in 96 raw `.idata` bytes, 1,267 raw `.text` bytes, 309 `.eh_fram` bytes and one `.rdata` byte. Import names and order agree. |

The section 2 historical kit is GCC 13.2.0-6ubuntu1+26.1, binutils
`2.41.90.20240122-1ubuntu1+11.4` and MinGW-w64 headers and libraries
11.0.1-3build1. The placed stub and ANSI plugins also report linker 2.41.
The imported [rebuild matrix](../../src/qa/evidence/rebuild-matrix.txt)
records NSIS 3.11 with the checked-in i386 patch and SCons 4.7.0, whereas
section 6 uses SCons 4.8.1 and binutils 2.45.90. For the VMM build the matrix
names JWlink commit `c1d62bc567324c144da7be7bab9d2bda96aa1bb3`, and the imported
README reports NASM 2.16.03 for its tested build. Restoring tool versions
alone leaves the loader inclusion in the imported sources. The Git diff from
each release commit to its own exported input supplies no source change to
explain the older payloads. The discrepancies point to binary inputs already
older than the imported source snapshot.

**NSIS container.** The first 98,304 bytes differ at exactly five offsets.
`0x88..0x8a` are COFF stamp bytes, `0x9b` is the linker minor version and
`0x23f` changes the `.idata` section's write flag. The NSIS first header at
`0x18000` keeps its flags and 25,456-byte expanded header size. Its total
length changes with the compressed records. Inflating the header shows the
same layout and 703 identical opcodes. The operand differences are 49
`EW_EXTRACTFILE` data offsets, 20 pairs of file-time words, and one
`EW_WRITEUNINSTALLER` data offset. Only `section.size_kb` at expanded offset
`0x280` differs outside the instruction table. These fields follow NSIS
3.11's `Source/exehead/fileform.h`. Of 23 data records, 21 match the independent
7-Zip extraction in each image. The uninstall icon record is identical.
The uninstaller has identical compressed bytes up to its trailing four-byte
CRC and an identical expanded header. The outer CRC validates on both images.

Both installers contain the six NT and six VMM builds of their respective
trees. The installed wave DLL follows the loose DLL. The embedded reference
`HOSTCTL.EXE` and `WDMHOST.SYS` are the hashes recorded for those files in the
imported rebuild matrix, and differ from the loose manifest entries even
before recompilation. The embedded host lacks the loose host's
`IoGetDeviceObjectPointer` import, which the current `src/host/husb.c` uses
to open the WINUSB interface. The embedded HOSTCTL retains the loose file's
imports but has different `AUTO`, `DGROUP` and relocations; its source delta is
unknown. The wizard bitmap is identical and the embedded `INFO.EXE`,
`NTSVC.EXE` and `WAVETEST.EXE` differ only by stamps. Between the two GNU linker versions, with the historical headers in the
section 6 rebuild, the `nsDialogs.dll` differences
reach `.text`, `.rdata` and `.edata` and `System.dll` also changes `.CRT`,
`.data` and `.reloc`. Section 12.6 follows up on the stub and plugins and
records the remaining source and payload gaps for task 0.7.

**FAT12 container.** Boot offset `0x0a` changes from the final digit of
`MTOO4043` to that of `MTOO4049`; `0x27..0x2a` hold the different serial
numbers. Those are the only boot-sector changes. Both FAT copies within
each image agree. The 37 directory entries occur in the same order, with
differences confined to time and date bytes at entry offsets 14 through 25,
first cluster at 26 through 27, and file size at 28 through 30. The 24 named
files include one exact match, five stamp-only matches and 18 differences
inherited from the installer, drivers, wave DLL and three Win16 programs.
The changed member sizes move the chains and reduce free space from 113,664
to 34,304 bytes. Directory and allocated-file slack is zero on both images.
Free clusters are zero except for 140 nonzero bytes in the placed image's
last sector at `0x167e00`. Section 12.6 identifies the structure of that sector content.

The controlled rebuilds in section 12.5 resolve 13 of the 25 initial
differences beyond timestamps. Section 12.6 follows up on the other 12.

### 12.4 Recheck of the retained Ubuntu driver and library outputs

Rehashed the ten driver images and two libraries built from the placed
`82aa76b` sources and retained from the section 7 build. All twelve build hashes matched the
[captured comparison](build-reproduction/main-against-bin.txt). The release
copies were checked against the sizes and SHA-256 hashes in the manifest.
This build used GCC 13.2.0 and MinGW-w64 headers 11.0.1 with binutils
2.45.90, as recorded in sections 1 and 5.

| File in `bin/` at `82aa76b` | Built bytes | Built SHA-256 | Result |
|---|---:|---|---|
| `AUDIO/KS.SYS` | 58974 | `959423904d6372a4d5178f3169092d277deb5588364f27afb240b05f41792343` | Different PE sections |
| `AUDIO/PORTCLS.SYS` | 69892 | `98388064d628d7cad7b5102950e0f430ae39477996978dc88f860735c7b0032f` | Different PE sections |
| `HOST/WDMHOST.SYS` | 184320 | `1c34494be0508bcc2d8399570340718b141eb9dcb12421752085c2778ac653b1` | Different PE sections |
| `NT3/W100.SYS` | 43753 | `51af805f2f3d8f4a2c8a05fc6d111248c8650229afd5c39605905e718b88bce8` | Different PE sections |
| `NT3/W105.SYS` | 43753 | `f1cfa971562c3d0bc60111b89b9aeb1d25174baef36040749f500eba466bb450` | Different PE sections |
| `NT3/W110.SYS` | 43753 | `e8943f8474f23a750adeb74058a109ce76ca498c13f21ce906d68f47b0b34243` | Different PE sections |
| `NT3/W120.SYS` | 43753 | `7db188d3aa92c9c50a809fde1b9cf0179a16b0b513744d67a8d41ad0fdff1103` | Different PE sections |
| `NT3/W130.SYS` | 43753 | `dd7cd0ad1cecbef64cac3da5e0ea0897459b33062182d7dc1c9d33bd07cf44e4` | Different PE sections |
| `NT3/WINWDM.SYS` | 43753 | `3f7170763f4c677823a0a0eb51b9fba097ee60bda3a1d9f6dcec721807a1e0b8` | Different PE sections |
| `USB/USBD.SYS` | 28079 | `20137609eb5b5e7d940580e2a35b207a9929fdf928223aeb1917862d31c49ff4` | Different PE sections |
| `libwinwdm-vmm.a` | 10016 | `8d9fe6d211c55a32fabd434e97d6e65c76f0a939f4b666e39b689915d81cd603` | Different COFF members |
| `libwinwdm.a` | 12002 | `42301d5e03b202a3c6ed2014d4201d4ed6adab232f70d41204cb3ef38c6e7726` | Different COFF members |

The ten PE drivers differ in `.text` and `.rdata`. `USBD.SYS` also differs
in its export and import sections. Both archives have the same member
names and timestamp fields as their released counterparts. Five of the
seven COFF objects in `libwinwdm.a` differ, as do three of the four in
`libwinwdm-vmm.a`, including the shared `bitmap.o`. Section 2 records
exact matches for the ten drivers and `libwinwdm.a` with binutils 2.41.90.

### 12.5 Controlled rebuild with the historical MinGW-w64 kit

A single run of the scratch script `wsl/next.sh` completed both binutils
builds. It copied the same two release exports into fresh trees without
their build outputs and used each export's Makefile. Both builds selected
the same kit GCC and DDK headers and verified that `cc1`, `libntoskrnl.a`,
`libhal.a` and `libgcc.a` resolved to that kit. A compiler wrapper and
linker specs selected the assembler and linker. A probe confirmed the
assembler for both C and assembly inputs and the linker. Make selected
`ar`, `objcopy` and `dlltool` through `CROSS`. The build command was
`make -j4 CC32=<gcc-wrapper> CROSS=<binutils-prefix> DDK_INCLUDE=<kit-ddk> <targets>`
from the copied `src` directory. The host tools reported Bash 5.3.9,
Python 3.14.4, GNU coreutils 9.7, GNU Make 4.4.1, GNU tar 1.35 and
mtools 4.0.49. The script and its completed `next2.out` log have SHA-256
`6f033c0a0e0fb25d101e907e63e8e99201e04756769be25b9ae8e9c11b962b2d`
and `6282535d6f4daf3041803bf27577f8f578d3dbd3930a95c0a8a073f027589771`,
respectively.

Rechecked all 26 comparisons directly against the release copies, whose
sizes and SHA-256 hashes match the manifest. Every exact result below is a
whole-file byte match and therefore has the size and SHA-256 in the manifest.

| Release entries | Binutils 2.41.90 | Binutils 2.45.90 |
|---|---|---|
| Placed `AUDIO/KS.SYS`, `AUDIO/PORTCLS.SYS`, `HOST/WDMHOST.SYS`, `USB/USBD.SYS` | 4 exact | 4 differ |
| Placed `NT3/W100.SYS`, `W105.SYS`, `W110.SYS`, `W120.SYS`, `W130.SYS`, `WINWDM.SYS` | 6 exact | 6 differ |
| Placed `libwinwdm-vmm.a` and `libwinwdm.a` | 2 exact | 2 differ |
| Refreshed `HOST/WDMHOST.SYS` | Differs | Exact |

All twelve placed outputs with binutils 2.45.90 match the retained builds
in section 12.4. The VMM SDK archive matches at 9,296 bytes with
binutils 2.41.90 and the original Makefile. Using binutils 2.41.90 for the
refresh gives a 249,856-byte `WDMHOST.SYS` with SHA-256
`1228c16a4b75ed0807f656aed05d0f1097211f877863ba028deb9c7e7b042826`.
Among the PE section bodies, 8,286 raw `.text` bytes and eight raw
`.rdata` bytes differ from the exact 2.45.90 build.

Across the 34 manifest entries the best observed whole-file results are
**14 exact, 8 timestamp-only and 12 other differences**. That is
**13 exact, 6 timestamp-only and 12 other differences** for the placed
release, and **1 exact and 2 timestamp-only** for the refresh. The other
12 retain their causes in section 12.3. This repeat built only the listed
targets and supplies no new comparison for the NSIS or FAT12 containers.

### 12.6 Disposition of the 12 remaining differences

The result remains 14 exact, eight timestamp-only and 12 other differences.
The comparisons below account for the Win16, packaging and plugin
differences. The six placed VMM images and placed wave DLL require
different source inputs from those in the recorded recipes. Their
historical source revisions remain unidentified, as do those of the two
older host files staged in the installer.

**Win16 path and library differences.** The first NE nonresident name in
`WIN3/INFO.EXE` is an absolute linker output path ending in
`src/build/WIN3/INFO.EXE`. The Windows and WSL rebuilds put their own
absolute output paths in the same field. The substitution and dependent
offset adjustments in `layout3.py` give the placed SHA-256 for both builds.
The same adjustment in `WIN3/SETUP.EXE` and `WIN3/UNINST.EXE` confines the
remaining differences to the Open Watcom Win16 C library. The link maps
identify `lib286/win/clibl.lib`, the first changed routine `__lseek`, and
the library's `XI` and `YI` tables. The respective residues are 3,340 and
3,337 code bytes and three data bytes each. The historical evidence names
Open Watcom v2. The exact library snapshot needed to reproduce Setup and
Uninstall byte for byte remains unidentified.

**Six VMM payloads.** `W100.386`, `W105.386`, `W110.386`, `W120.386`,
`W130.386` and `WINWDM.386` all use the same recipe at `82aa76b`. Its
Makefile builds `vxd_loader.res.o`, `kernel/vxd.lnk` links it and
`kernel/vxd.asm` has an unconditional `WK_IOCTL_LOAD` dispatch branch to
`_WkVxdLoad`. The exported Makefile, link script, assembly and loader
source were checked byte for byte against their Git blobs. Each rebuild
has the compare instruction for `0x8337201c` at file offset `0xaa3` and
the string `WINWDM loader: image mapped` at `0x5e8f`. Each placed image
lacks both markers and has the smaller, five-page LE layout recorded in
section 12.3.
The default rebuild's SHA-256 matches the imported
[PE-loader reading](../../src/qa/evidence/vmm-pe-loader.txt), and the
placed default hash matches the earlier
[distribution reading](../../src/qa/evidence/rebuild-matrix.txt).
Thus all six placed images require a different VMM input from the one
selected by the recorded build. Reverting the tool versions leaves the
unconditional dispatch and loader object in the recipe. The import is a
root commit, so the source for the earlier six-image set is unavailable
in its ancestry.

**Placed wave DLL payload.** The recorded `WDMWAVE.DLL` recipe compiles
`mmdrv/wdmwave.c` directly. Its `LibMain` reads `WDMWAVE_TRACE` on attach,
and the trace routine writes stream diagnostics. The release DLL lacks
the environment variable string and all four trace-specific imports
listed in section 12.3. The same source recipe at `1cd3d6e` reproduces
the refreshed DLL apart from its link stamp. The trace-removal trial
matches the placed size and import table and still differs in code,
data, export addresses and relocations. The placed DLL requires a
different input from the recorded trace-enabled recipe. The trial
isolates one source difference, and the complete earlier wave source
is unavailable.

**FAT12 container differences.** All 23 executable members extracted from the
placed floppy byte-match their loose copies at `82aa76b`. The other
member, `README.TXT`, matches the text generated by the recorded recipe.
The mtools identifier, volume serial, directory times and allocation
changes are accounted for in section 12.3. For the final sector at
`0x167e00`, both FAT copies in both images mark cluster 2848 free.
Starting 16 bytes into the placed sector, the 56-byte little-endian
ELF64 program headers include `PT_DYNAMIC`, two `PT_NOTE` entries,
`PT_TLS`, `PT_GNU_STACK` and `PT_GNU_RELRO`. The 140 nonzero bytes lie
outside every FAT file and directory chain. No particular host executable
or write operation was identified. The floppy inherits the file-byte
differences from its payloads, including the nested desktop installer.

**NSIS packaging differences.** Section 12.3 accounts for the file times,
offsets, size field and derived CRCs. The expanded instruction stream
has identical opcodes and only the described metadata operands differ. The 21 records read back as extracted members, plus the
icon and uninstaller records, account for the full data block. The six NT
members can use the exact historical builds in section 12.5, and the six
VMM files and wave DLL follow the standalone payloads above.

**ANSI plugin timestamp differences.** A single cross-build used the
NSIS 3.11 tarball and i386 patch of section 6, SCons 4.7.0 from PyPI
(wheel SHA-256
`93308e564966760a63a4c1e016b2cc15d07bb40db67b1c907732da0b9e9f8959`)
and the historical GCC 13.2.0, MinGW-w64 11.0.1 and binutils 2.41.90 kit
of sections 1 and 2. The cross-build command was
`scons -j4 VERSION=3.11 UNICODE=no NSIS_SCONS_GNU_ENVPATHHACK=1 SKIPUTILS=all SKIPMISC=all zlib nsDialogs System`.
Each DLL has six changed bytes, three in the COFF timestamp at `0x88`
and three in the export-directory timestamp.

| ANSI plugin | Bytes in each copy | Export timestamp offset | Placed SHA-256 | Rebuilt SHA-256 |
|---|---:|---:|---|---|
| `nsDialogs.dll` | 14,336 | `0x2804` | `50133731213803653feeeca3ac9f09a87dc8bd6bf1e72adf41332b6f42ac7fbf` | `61a8d410d59a1146c60c76305cc2259a82b957416183295d40a02fb0b962d502` |
| `System.dll` | 29,184 | `0x6004` | `3a91d8a8b28ff413bcc770cd34e7eefab706bd6af82dcf7336b556a971ff9610` | `bf1668335286e70647e96310cd8703bd5791bb7dc5e3396bb02a9c599a8c48fd` |

**ANSI zlib stub difference explained.** The same run compared the raw
non-solid zlib stub (98,816 bytes, SHA-256
`33cd44c13418fb042b22ba2b33f3a37df6e7a79f6c9b14e70c1f5f30e6b4ffed`)
with the first 98,304 bytes of the placed installer (SHA-256
`3c97f2ee0a358f78959353ecf4a076daefff3a7b5666811052a3079f307e8703`).
Both report PE linker 2.41. A comparison of the PE sections accounts for
all 3,075 changed common offsets: 3,055 in `.rsrc` and 20 in PE headers.
The extra 512 bytes are part of the raw stub's 4,608-byte resource
section. The raw bytes of `.text`, `.data`, `.rdata`, `.idata` and
`.ndata` all match. The header changes cover the COFF timestamp, image
version, image size, DLL characteristics, resource directory and the
`.ndata` and `.rsrc` section headers.

The raw stub has a four-byte `.ndata` virtual size and `.rsrc` at RVA
`0x40000`. NSIS 3.11's `Source/build.cpp` updates PE header fields,
edits resources and sizes the installer variable section. The placed
stub has a 77,824-byte `.ndata` virtual size and `.rsrc` at RVA
`0x52000`. The separately packaged section 12.3 rebuild has those same
values, matches all 4,096 placed resource bytes and differs across the
entire stub prefix only in the five recorded PE metadata bytes. The byte
comparisons
support the NSIS 3.11 tarball and GNU compiler family named in the
imported rebuild matrix. Packaging accounts for the stub differences
observed in this comparison.
[NSIS's build manual](https://nsis.sourceforge.io/Docs/AppendixG.html)
describes MSVC for its official release.

**Older embedded host inputs.** The extracted `HOSTCTL.EXE` (67,072 bytes)
and `WDMHOST.SYS` (176,128 bytes) match the respective hashes in the
distribution reading. The placed loose copies and the normal `82aa76b`
recipes give 67,584 and 184,320 bytes, respectively, with the loose
HOSTCTL matching after stamp normalisation and the loose WDMHOST
matching exactly. The smaller embedded HOSTCTL has different `AUTO` and
`DGROUP` contents and relocations. The embedded WDMHOST lacks the
`IoGetDeviceObjectPointer` import used by the recorded host source. Their
staged hashes identify the inputs, but their source revisions and the
full changes in their payloads are still unknown.

Task 0.7 stays open because the historical source revisions and full
payload changes remain unknown for the six placed VMM images, the placed
`WDMWAVE.DLL` and the two older host files embedded in the installer
(`HOSTCTL.EXE` and `WDMHOST.SYS`). `WINWDM.IMA` inherits the installer
payload. A byte-for-byte Win16 rebuild also needs the historical Open
Watcom library snapshot for Setup and Uninstall.

## 13. The whole build repeated, compared with itself and with `releases/1.1-pre.md` (tasks 0.4, 0.7 and 7.2)

What was run, on what, and what was seen, for the three tasks that wait for the release to be cut. Host-only: no guest was run. Every build below was made from this branch's sources (commit `a6897c9c`, and the commit after it for the last comparison); each reading is a single run.

### 13.1 The build, its tools and its time

The documented sequence, from a clean `src/build`, on the Windows build host with WSL 2 beside it (Ubuntu 26.04.1, GNU Make 4.4.1; Python 3.14.4 on the Windows side):

1. `python src/installer/build_msvc.py --msvc <MSVC 6.0> --w2kddk <Windows 2000 DDK> --nt4ddk <NT 4.0 DDK>/ddk --nasm <nasm.exe> --jwlink <JWlink.exe> --watcom <Open Watcom 2>`, no group: the whole-build sequence (nt, class, host, tests, rel1probes, selftest, vmm, wkw120vxd, ndis, ndis51vxd, wpavxd, w32, w120).
2. Under WSL, in `src`: `make build/wpa/libwkwpa.a`, the WPA port's library, built by the i686 MinGW-w64 GCC. The `w32` group builds neither `WKWPA.EXE` nor `WKWPASVC.EXE` without it.
3. The same `build_msvc.py` command with the one group `w32`, which now builds those two programs.
4. `python src/installer/build_gui.py --nt3-only --ndis --wpa`, with Open Watcom's `binnt64` folder on `PATH` (a set `WATCOM` variable does not put it there; only the `tools/watcom` form does, `build_gui.py` lines 18 to 23).
5. `python -I -B src/installer/check_nsis.py`: the Explorer installer compiled plain, with the NDIS component and with the WPA setup, every file it packs held to the build's by size and SHA-256 (322 files, 322 matched).

Steps 4 and 5 are the Windows form of the Makefile's `package` recipe (`build_gui.py --nt3-only --ndis --wpa`, then `makensis`), which WSL cannot run: it has neither Open Watcom's Windows compilers on its side nor NSIS. After them, in WSL, `make build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/FEAUDIO/QEMUAUD.INF` makes the four copies `release.py` stages, and the checks of section 13.2 run.

| Tool | Version | Source and hash |
|---|---|---|
| MSVC 6.0 `cl.exe` | 12.00.8804 as section 10 records it (not read again here) | the kit of `docs/references/README.md`; `cl.exe` SHA-256 `1bf99f206271ecdbd13da2829192ea2c02e2a44c740b8d72935d5d9cb753b156` |
| Windows 2000 DDK | 5.00.2195 | the same |
| Windows NT 4.0 DDK | 4.00.1381 | the same |
| NASM | 3.02 (`nasm -v`) | `nasm.exe` SHA-256 `04ec2385879f7e1c45dbe76c4020970555de48eeb97c23f59620ede061328f51` |
| JWlink | 1.9beta 13 | SHA-256 `0e6fbcb520744ae2c41f5dc1da5bb2b6b7f18c5edfdb687beb1aafa13bde0c0f`, the hash section 11.1 records |
| Open Watcom 2 | `wcc386`, `wlink` and `wrc` report "Version 2.0 beta" with a build stamp in their banners | `wcc386.exe` `593d8963a93e544fa60b45b4f2138e5cdb17fc0039c2024cfee0fc0f5894c9d9`, `wlink.exe` `6a369145ad66069691dd01a7fae45e44223d030fbf8597cbc7d22dde9f7bf50d`, `wrc.exe` `6a2b02f1ac131323d939b46e08f980dc6f883b3b9222cadb78b5c7a7ae353241`; a snapshot whose commit is not recorded for this tree (section 1 names another) |
| i686 MinGW-w64 GCC (WSL) | `i686-w64-mingw32-gcc (GCC) 13-win32`; `ld` 2.45.90.20260125 | the distribution's packages (section 5); builds `libwkwpa.a` and the NDIS layout check only |
| NSIS `makensis` | 3.13, the stock Windows build with its stock stubs and plugins | a package manager's copy, `makensis.exe` SHA-256 `4ec390d0f96f9728507fbc2f4e91311dd90bfc6c8ddfe2159357b3651ae151c0`. It is not the NSIS 3.11 built from source with `nsis-i386.patch` that `docs/build.md` and section 6 name, so the installer built here is not the release's i386-safe one |

Times, four complete builds (single readings; one machine with other work running): the whole `build_msvc.py` build 68 to 104 s; `libwkwpa.a` under WSL on a Windows drive 120 to 136 s; the `w32` pass 12 to 15 s; `build_gui.py` 4 to 5 s; `check_nsis.py` 4 to 5 s; the five steps together 211 to 266 s. Then `make imports` 38 s, and `make -o package imports-package` with `make check` about 9 min together (WSL on a Windows drive; the host tests are most of it).

### 13.2 The checks

- `python -I -B scripts/check-text.py`: "OK: text check: 1889 files ... 226 documents with the notice line". `scripts/check-lists.py`: "OK: lists check: 52 ticked tasks, every summary sentence agrees, the task numbers once each". `scripts/check-kits.py`: OK. These three ran on the Windows host: WSL's git does not follow a worktree's `.git` file, so `make tree-check` itself was not run (a clone inside WSL would run it).
- `make check` under WSL, exit 0: every host test and self-test passing, "check-imports: 89 images, 0 failed". It names 10 images as not built and not read: those of the groups `msiq`, `host-msiq-fail`, `info-probe` and the `wkwltest` groups, which the whole-build sequence does not run.
- `make imports`, exit 0: "self-test: 96 cases, 0 wrong", "check-imports: 58 images, 0 failed".
- `make -o package imports-package` (`-o package` because the package recipe's steps ran on the Windows host): the first run had **2 failures of 21**, `build/NT3/SETUP.EXE` and `build/NT3/UNINST.EXE`, each importing `user32.dll!DdeGetLastError`, which their WPA-variant lists did not hold (section 13.4). With the lists corrected: "check-imports: 21 images, 0 failed", exit 0.
- `python tests/test-write-release-entry.py`: 29 tests OK. `python tests/test-collect-rc.py`: OK (2 skipped).
- `python src/qa/check_media.py` on the staged archive: both lines PASS (16 checked files, WIN3 omitted; all fourteen executables and the Windows 95 INF built).

**The comctl32 row of task 0.4 is closed.** Section 8 of `import-lists.md` records `build/DESKTOP/SETUP.EXE` failing because the stock NSIS stub imports `comctl32.dll!#17` where the list holds `InitCommonControls`. Commit `d01a8da3`, made after that section was written, makes `scripts/check-imports.py` count ordinal 17 of `comctl32.dll` as `InitCommonControls` (`KNOWN_ORDINAL_ALIASES`, with self-test cases). Read here: the installer built with the stock 3.13 stub passes its list ("ok build/DESKTOP/SETUP.EXE: 158 imports"), and the export directories of two x86 `comctl32.dll` 6.0.26100.x files read on this host both give `InitCommonControls` as ordinal 17. The list stays by name; no list change was needed. The roadmap's "`imports-package` fails on the stock Windows stub's form of one import" is stale. The failure found now was the two lists above.

### 13.3 Clean rebuilds compared

Build 2 followed build 1 and build 3 followed build 2, `src/build` deleted before each; build 4 was made in a second worktree of the same commit, in a folder of another name. For each pair every file of `src/build` (2394) was compared byte for byte, and a PE image that differs was compared again with four fields zeroed in both copies: the COFF `TimeDateStamp`, the optional header `CheckSum`, the debug directory time stamps and every resource directory's time stamp (`scripts/compare-builds.py`). Nothing else is zeroed, so any other differing byte stays a difference. Nothing is rewritten in the build.

Builds 2 and 3, one folder; each file is in both builds:

| Result | Files |
|---|---|
| identical | 1537 |
| differ, identical once the PE time fields are zeroed | 37: 36 `.EXE` and `WDMWAVE.DLL`, the Open Watcom programs (`KITCHK.EXE`, `HOSTCTL.EXE`, `NT3/INFO.EXE`, `NT3/SETUP.EXE`, `NT3/UNINST.EXE`, `NT3/NTSVC.EXE`, `NT3/WKWPA.EXE`, the test programs and the rest) |
| differ, not normalised | 820: 491 `.obj` (at most 2 bytes each), 175 `.map` (the "Created on", "Timestamp is" and link time lines), 78 `.lib` and 74 `.exp` (import libraries and export files; at most 4 bytes in an `.exp`, and in a `.lib` one time stamp per member), and 2 installers |
| the 2 installers | `DESKTOP/SETUP.EXE` and `DESKTOP/WPA/SETUP.EXE`: NSIS packs the programs above, each zlib-compressed, so a time stamp inside a packed program changes the installer's bytes (and by 3 bytes its size in one pair). `check_nsis.py`'s log gives the SHA-256 of every packed file; the files whose hash differs between the two logs are the Open Watcom programs, and every other packed file, the kernel and VMM images among them, has the same hash in both. This accounts for the difference by the packed files; it is not a byte comparison of the installers after normalising NSIS's own blocks |

No `.SYS`, `.386` or `.VXD` image and no `libwkwpa.a` is in a "differ" row: they are byte-identical between builds with no normalisation. The nondeterminism is the link time stamp, checksum and resource time stamp of the Open Watcom programs, the time stamps in the compilers' intermediate files and logs, and what NSIS packs of them.

Build 4 against build 3, a folder of another name: the same result for the images, except that the Win16 programs (`WIN3/INFO.EXE`, `WIN3/SETUP.EXE`, `WIN3/UNINST.EXE` and `W16CHECK.EXE`) differed beyond time stamps. Each stored the absolute output path it was linked to as the first non-resident name (section 12.6 names the field in the placed files), so a build in another folder gave other bytes and other sizes. Section 13.4 removes that. After it, builds in two folders of different names gave the table above: every file but the logs (`msvc-logs`), the link response files (`link.lnk`, which hold absolute paths), the maps, objects and libraries identical or time-stamp-only, the two installers as above.

**The normalisation to cite**: zero those four PE fields in both copies, name every file not normalised.

### 13.4 What the build and the checks needed changed

- `scripts/imports/nt3-wpa-setup.exe.allow` and `nt3-wpa-uninst.exe.allow` gain `user32.dll!DdeGetLastError`. `src/gui/dde.c` calls it in the retry of a rejected group creation (commit `7471316b`); `nt3-setup.exe.allow` and `nt3-uninst.exe.allow` have held it since, and the `wpa` variant lists, made earlier, did not, so `make imports-package` failed on the NT3 programs of a build from current sources. The import is the source's own; this is a list fault, not a driver defect.
- `src/installer/build_gui.py` links the Win16 programs with a relative `name` and the output folder as the working folder, and `src/installer/build_w32.py` does the same for `W16CHECK.EXE` (its `run` takes a `cwd`). The programs lose the build path's bytes (`WIN3/INFO.EXE` 5482 to 5438 bytes) and no longer depend on the folder. The Win16 import lists still pass ("check-imports: 4 images, 0 failed"). No Win32 program and no driver image changes.
- `scripts/compare-builds.py [--self-test] FOLDER_A FOLDER_B`: the comparison of this section, with six self-test cases. Exit 0 only when each folder holds the same files and every one is identical or identical after the normalisation; it names every file that stays different.

### 13.5 Compared with `releases/1.1-pre.md`

Current sources were built and compared with the 34 files the entry records (the blobs at `82aa76b` and `1cd3d6e`). One file reproduces. The rest do not, for the causes sections 4, 11 and 12 record, which a rebuild of current sources cannot change.

| Placed | Placed size | Built from current sources | Same? |
|---|---|---|---|
| `bin/FEAUDIO/QEMUAUD.INF` | 751 | 751 (`src/installer/QEMUAUD.INF` with CR added) | yes, SHA-256 `4ee8594a39721cf6f9df743a8e3405b918928d82439f126ccb0aef8fa5fd2c2d` |
| `bin/AUDIO/KS.SYS`, `PORTCLS.SYS` | 58697, 69255 | 53248, 28672 | no: built with MSVC 6.0 and the DDKs since design record 0028; the placed ones were MinGW-w64 |
| `bin/USB/USBD.SYS` | 23688 | 24576 | no, the same cause |
| `bin/NT3/WINWDM.SYS`, `W100`, `W105`, `W110`, `W120`, `W130` | 42504 each | 28672 each | no, the same cause |
| `bin/HOST/WDMHOST.SYS` | 184320 | 348160 | no: the host has grown (249856 at `1cd3d6e`, section 4) and is built with MSVC |
| `bin/HOST/HOSTCTL.EXE`, `WAVETEST.EXE`, `WDMWAVE.DLL`, `bin/KITCHK.EXE` | 67584, 45056, 35840, 33280 | 68608, 21504, 24576, 9728 | no: Open Watcom with the run time of `src/rt` (task 0.10) in place of MinGW-w64 and Open Watcom's library |
| `bin/NT3/SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` | 44032, 34304, 43520 | 33280, 16384, 25088 | no, the same cause |
| `bin/WIN3/SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` | 28878, 7026, 28498 | 15132, 5438, 15126 | no: not in release 1; the run time of `src/rt` (sections 11 and 12.6) |
| `bin/WIN3/*.386` (six) | 19457 each | 262734 each | no: the placed ones predate the VMM loader (section 11.2) |
| `bin/DESKTOP/SETUP.EXE` | 442378 | 1840872 | no: the installer packs the whole kit now and here uses the stock NSIS stub |
| `bin/WINWDM.IMA` | 1474560 | not built | no floppy image is made (question 133) |
| `bin/libwinwdm.a`, `libwinwdm-vmm.a` | 11300, 9296 | `winwdm.lib`, `winwdm-vmm.lib` | not comparable: another archive format |

So today's build reproduces itself (section 13.3) and the placed files are not reproduced: their sources and one of their toolchains are not recorded (sections 11.2 and 12.6), not because the current build varies. Task 0.7's own wording, "every output compared with `bin/` as placed", is met as a comparison and not as a match. Whether that is enough to tick the task is the maintainers' (question 100).

### 13.6 The release entry, drafted and not committed

`src/installer/release.py` staged the build in the untracked `bin/` and wrote the archive (8.7 MB, WIN3 omitted); `scripts/write-release-entry.py` wrote a draft entry from it to a folder outside the tree, and `src/installer/collect_rc.py` gave the 187-file `MANIFEST.TXT` that the entry's section 2 reads. The entry's structure: the source commit, the archive's name, size and SHA-256, the line "Each file's SHA-256 was recomputed from the archive and matches its `SHA256SUMS` line", section 1 (each file under `bin/` with size and SHA-256) and section 2 (the collected files from the manifest). No entry was added to `releases/`: the entry named for the version belongs to the release's own commit.

The archive's own bytes do not reproduce (its `bin/` holds the Open Watcom programs with their time stamps): archives of two builds had different sizes and SHA-256. A release therefore records the archive it ships, with its hash, and the files' hashes.

**The commands at the cut** (a clean checkout of the release commit; the Windows build host with WSL; kits as section 13.1; `<V>` the release's version):

```
(Windows PowerShell, in src)
$env:WKN6_TRACE = '1'
try {
    python -B installer/build_x64.py --kit $wdk71 --src . --out $traceOut wkn6xp wkn6x64 wkn6x64wifi
    if ($LASTEXITCODE -ne 0) { throw "WKN6 trace build failed (exit $LASTEXITCODE)" }
} finally {
    Remove-Item Env:WKN6_TRACE
}
python src/installer/build_msvc.py <kits as in 13.1>
(WSL, in src)  make build/wpa/libwkwpa.a
python src/installer/build_msvc.py <kits as in 13.1> w32
python src/installer/build_gui.py --nt3-only --ndis --wpa
python -I -B src/installer/check_nsis.py
(Windows, in src, with ANSI NSIS on PATH)  make setup-kmdf-files-compile-check
(WSL, in src)  make build/AUDIO/PORTCLS.SYS build/AUDIO/KS.SYS build/USB/USBD.SYS build/FEAUDIO/QEMUAUD.INF
(WSL, in src)  make -o package imports imports-package check
python src/qa/check_media.py <archive>
python src/installer/release.py <archive>
python src/installer/collect_rc.py
python scripts/write-release-entry.py --version <V> --archive <archive> --manifest src/build/rc/MANIFEST.TXT --index
python -I -B scripts/check-text.py
```

Set `$wdk71` to the local WDK 7.1 root and `$traceOut` to a dedicated scratch output folder outside the release build tree. Stop the cut if the trace build fails. `wkn6xp`, `wkn6x64` and `wkn6x64wifi` enable tracing. `wknwpapx64` builds the supplicant door without the trace option.

`<archive>` is `WINWDM-X86.zip`, given by the same path to the three commands that name it. `--version 1.1` refuses an archive holding `WIN3` files, as the script's check does; any other version may be given. `SHA256SUMS` lives in two places and is tracked in neither: inside the archive (`WINWDM/SHA256SUMS`, written by `release.py`) and, as each file's hash, in the entry under `releases/` (question 2, decided). `make tree-check` runs in a clone that WSL's git can follow.

What this section does not cover: `src/installer/cloud-build.sh` was not run (it needs a provisioned Linux workspace with Open Watcom for Linux, NSIS and a MinGW root, which neither host has); the installer here uses the stock NSIS stub (3.13) and not the source-built i386 one; Open Watcom 2's commit is not recorded; no guest ran the installer; every build was made from a worktree, none from a clean clone.

## KMDF inputs of the package step

`make package` needs `WDF_REDIST`, the Windows Driver Kit 8.1 `redist/wdf` folder. The step `installer/stage_kmdf.py --wdf <folder>` copies `WdfCoInstaller01009.dll` and `license.rtf` to `build/kmdf` only if both match the SHA-256 values pinned in design record 0100 (both are checked before either is published), and `installer/stage_kmdf.py --verify` re-checks the staged pair immediately before NSIS runs. `build/WKWDFX.EXE` is a prerequisite of the package. Neither Microsoft file is tracked.
