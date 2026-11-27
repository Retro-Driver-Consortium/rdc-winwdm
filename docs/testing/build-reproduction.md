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

So the ten outputs are built with the recorded toolchains and compared, and none of them reproduces `bin/`'s bytes; roadmap task 0.7 stays open. The Explorer installer and the release archive, which hold these files, are not built here; the installer's compile check, with dummy inputs, is [installer-compile-check.md](installer-compile-check.md).

## 12. Historical release build directly on Windows

One recorded run from fresh `git archive` exports of `82aa76b` (the 31 placed files) and `1cd3d6e` (the three refreshed host files). Both commits predate `build_msvc.py` and `build_w32.py` and use the rules in their `src/Makefile`. Git was run with `-c core.autocrlf=false`: the import's 272 source-tree files matched their Git blobs, and the refresh retained the CRLF conversion specified by its own `.gitattributes`. An initial export used the installed Git defaults and converted 211 files of the import to CRLF. The hashes below are from the replacement exports. No Make, WSL or MSYS2 was used.

| Tool | Version | Source and executable |
|---|---|---|
| Git for Windows | 2.54.0.windows.1 | Scoop Git distribution, `git.exe` |
| CPython for Windows | 3.14.4 | Scoop Python distribution, `python.exe` |
| Open Watcom for Windows x64 | 2.0 beta | Windows installation from [Open Watcom](https://github.com/open-watcom/open-watcom-v2), `binnt64/wcc.exe`, `wcc386.exe`, `wlink.exe` and `wrc.exe` (binary hashes below) |
| NASM for Windows | 3.02 | The Windows kit in section 11, `nasm.exe`, same SHA-256 |
| JWlink for Windows | 1.9beta 13 | The Windows build in section 11, `jwlink.exe`, same SHA-256 |
| NSIS for Windows | 3.11 | [NSIS Windows ZIP](https://sourceforge.net/projects/nsis/files/NSIS%203/3.11/nsis-3.11.zip/download), SHA-256 `c7d27f780ddb6cffb4730138cd1591e841f4b7edb155856901cdf5f214394fa1`, root `makensis.exe` with stock data |
| 7-Zip for Windows x64 | 26.00 | Installed 7-Zip distribution, `7z.exe` |

| Open Watcom executable | SHA-256 |
|---|---|
| `wcc.exe` | `35936e76d3320649e316c1978aace0537e353aa55a3b1d22d5628f3de60fd595` |
| `wcc386.exe` | `593d8963a93e544fa60b45b4f2138e5cdb17fc0039c2024cfee0fc0f5894c9d9` |
| `wlink.exe` | `6a369145ad66069691dd01a7fae45e44223d030fbf8597cbc7d22dde9f7bf50d` |
| `wrc.exe` | `6a2b02f1ac131323d939b46e08f980dc6f883b3b9222cadb78b5c7a7ae353241` |

The four Windows executables match the `binnt64/` members of the section 1 snapshot archive, `ow-snapshot.tar.xz` from Open Watcom commit `7fc05beace33da698a26e252e02c639c6e470620` (SHA-256 `89e90b7544cf3ea4a38124ec4c104a5027f31101405d7115c3f833daa465bb48`).

Commands ran from the exported `src` directory except `release.py`, which ran from the exported project root. Python ran each tool directly. The standalone commands had 30-second limits, the GUI driver had 90 seconds and the NSIS driver had 60 seconds. No step timed out.

- Set `WATCOM` to the Windows Open Watcom kit, put `binnt64` on `PATH` and set `INCLUDE` to the kit's `h/nt;h` for the NT tools. Compile `qa/hostctl.c`, `qa/wave_client.c` and `qa/guest_check.c` with `wcc386 -zq -bt=nt -3r -fo=<object>`, adding `-i=include` for the last. Link them with `wlink system nt option quiet runtime console=3.10 name <output> file <object>` and `library advapi32` or `library winmm` for `HOSTCTL.EXE` or `WAVETEST.EXE`, respectively. For `KITCHK.EXE` use `system nt_win` and `runtime windows=3.10`. For the wave DLL use the `build/WDMWAVE.DLL` recipe: `wcc386` with `-bd -ox -wx -we` in addition to the common flags, `wlink @mmdrv/wdmwave.lnk name build/WDMWAVE.DLL file build/wdmwave.obj` and `python installer/pe_checksum.py build/WDMWAVE.DLL`.
- Ran the import's `installer/build_gui.py`. Its first run built the Win16 programs and stopped at the first missing VMM image. The wrapper below let the same compiler, linker and resource commands build the NT3 programs. Python wrote the INF with CRLF as the `build/FEAUDIO/QEMUAUD.INF` rule does.
- `nasm -f win32 kernel/vxd.asm -o build/vxd.obj` assembled successfully. `jwlink @kernel/vxd.lnk name build/WINWDM.386 option map=build/WINWDM.map file build/target600.o` stopped at missing MinGW objects. A standalone Windows i686 MinGW-w64 kit matching the compiler, binutils and headers of section 1 was unavailable. The attempt to reach the WinLibs distribution through GitHub from Windows Python was refused. The build commands that still need that kit are the historical `CC32` and `CROSS` recipes for the NT and VMM objects, the host, the class drivers and both libraries. Sections 1, 2, 4 and 7 give the prior results with the recorded Ubuntu toolchains.
- `makensis /V2 installer/desktop.nsi`, with slash conversion in quoted relative paths for Windows, stopped at missing `build/NT3/W100.SYS`. Native mtools was unavailable. The floppy recipe in `installer/mkmedia.sh` uses `mformat`, `mmd` and `mcopy` and also needs the Explorer installer, both Program Manager editions with their drivers, and the host files. Both `python qa/check_media.py` and `python src/installer/release.py WINWDM-X86.zip` stopped at the missing `build/WINWDM.IMA`. The first command ran from the exported `src` directory and the second from the project root.

To repeat the GUI step on the `82aa76b` export, set `WATCOM` to the kit directory, prepend its `binnt64` directory to `PATH`, and create `build` if absent (`New-Item -ItemType Directory -Force build` in PowerShell). Save the following as `gui_only.py` in a scratch directory and run `python <path-to-gui_only.py>` from the exported `src` directory. It uses `runpy` to run the original build driver and replaces `shutil.copy2` only in that Python process. Present files are copied as usual. For each absent driver it prints the filename and continues, leaving the driver unstaged. The original build driver's compiler, linker and resource invocations run unchanged.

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

### 12.1 SHA-256 results

The exported reference files matched the size and SHA-256 in [`releases/1.1-pre.md`](../../releases/1.1-pre.md) for all 34 entries. The table gives the raw hashes where a build produced a file. For PE comparisons, the normalised check zeroed the COFF link timestamp and the export and resource-directory timestamps where present. It recomputed a populated, valid PE checksum after zeroing those fields for the checksum-bearing wave DLL. The comparison then checked the entire file. No timestamp field was identified in the Win16 NE images.

| File in `bin/` | Built bytes | Built SHA-256 | Result |
|---|---:|---|---|
| `AUDIO/KS.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `AUDIO/PORTCLS.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `DESKTOP/SETUP.EXE` | - | - | Missing installer inputs |
| `FEAUDIO/QEMUAUD.INF` | 751 | `4ee8594a39721cf6f9df743a8e3405b918928d82439f126ccb0aef8fa5fd2c2d` | Exact |
| `HOST/HOSTCTL.EXE` | 67584 | `9994f29ade008d43ad8961165f926ceec1ffffb7820eb2bbfe199bebdfd00d3f` | Timestamp match (COFF) |
| `HOST/WAVETEST.EXE` | 45056 | `1fe8706924c39b8719a5c35e32007139c7fe2bf5d10055beedf509543ef21e53` | Timestamp match (COFF) |
| `HOST/WDMHOST.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `HOST/WDMWAVE.DLL` | 36352 | `24248be82140231a2012952e44f88c799180af6f79d5ae110fff43f218ed6da6` | Different linked payload |
| `KITCHK.EXE` | 33280 | `86492408525e2f0faa81e4ca1aefc74136e783a5891f2fe825a3cede441e67cc` | Timestamp match (COFF) |
| `NT3/INFO.EXE` | 34304 | `7592300864082e6df6aadac47fe40c17bc616e056c6de8b7b5f3ce33d800c800` | Timestamp match (COFF and six resource directories) |
| `NT3/SETUP.EXE` | 44032 | `dd255c33b56103f0ffd4aa697dfc47fc03999a5b6e40f804e09b7cf1997d42d3` | Timestamp match (COFF and six resource directories) |
| `NT3/UNINST.EXE` | 43520 | `1c154f66fb1fd963b1dfbd6fdf616703a213d3e5fabc789b091e3554faed1ef1` | Timestamp match (COFF and six resource directories) |
| `NT3/W100.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `NT3/W105.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `NT3/W110.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `NT3/W120.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `NT3/W130.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `NT3/WINWDM.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `USB/USBD.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `WIN3/INFO.EXE` | 7034 | `c39aae44249b5dc881460ab85dc3d28cb74168ccb671878cb1b6946964fa9e9d` | Embedded path and layout |
| `WIN3/SETUP.EXE` | 28888 | `d90d9fb646ed6e08b84b9235d1f91e47e1520ce660a254c80ccd18c56e466ced` | Embedded path and different code |
| `WIN3/UNINST.EXE` | 28508 | `c08807f3671ee0b440e98656d8f5b1fa39c50d72210cb2e83e9ec774d0eae035` | Embedded path and different code |
| `WIN3/W100.386` | - | - | Missing i686 MinGW-w64 kit |
| `WIN3/W105.386` | - | - | Missing i686 MinGW-w64 kit |
| `WIN3/W110.386` | - | - | Missing i686 MinGW-w64 kit |
| `WIN3/W120.386` | - | - | Missing i686 MinGW-w64 kit |
| `WIN3/W130.386` | - | - | Missing i686 MinGW-w64 kit |
| `WIN3/WINWDM.386` | - | - | Missing i686 MinGW-w64 kit |
| `WINWDM.IMA` | - | - | Missing media tools and inputs |
| `libwinwdm-vmm.a` | - | - | Missing i686 MinGW-w64 kit |
| `libwinwdm.a` | - | - | Missing i686 MinGW-w64 kit |

The three refreshed host files at `1cd3d6e`:

| File in `bin/` | Built bytes | Built SHA-256 | Result |
|---|---:|---|---|
| `HOST/HOSTCTL.EXE` | 70656 | `a23b59a455b3a1e46053c63ec23be9b7ca0d12d350b8579f00f0f68c3c385bd5` | Timestamp match (COFF) |
| `HOST/WDMHOST.SYS` | - | - | Missing i686 MinGW-w64 kit |
| `HOST/WDMWAVE.DLL` | 36352 | `24248be82140231a2012952e44f88c799180af6f79d5ae110fff43f218ed6da6` | Timestamp match (COFF and export, checksum recomputed) |

Placed files: **1 exact, 6 timestamp-normalised, 4 differing after normalisation, 20 unbuilt**. Refreshed files: **2 timestamp-normalised, 1 unbuilt**. An unbuilt row has no normalised result.

- The Win16 `INFO.EXE` is eight bytes larger than the placed file, and `SETUP.EXE` and `UNINST.EXE` are ten bytes larger each. Each rebuilt NE image embeds the Windows link path in its nonresident name table where the placed image embeds a Linux path. `INFO.EXE` has matching code and data segments and resources. `SETUP.EXE` and `UNINST.EXE` have matching resource bytes but differ in 3,340 and 3,337 bytes of their code segments respectively, and three bytes of data each. The exact original Win16 tool build is unknown, so the cause of the segment differences is unresolved.
- The placed `HOST/WDMWAVE.DLL` differs in size and code and data sections. The same Windows Watcom build matches the refreshed DLL after normalisation, and the source file changed only in its licence comment between the two commits. This leaves the provenance of the smaller placed payload unresolved.
- Prior comparisons in sections 2 and 7 identify a binutils change for the NT and class images and `libwinwdm.a`. Section 7 also records differences in `libwinwdm-vmm.a`, and the six placed VMM images predate the loader already present in the import (section 11). Those findings come from the earlier builds.
- Extracted the placed NSIS and FAT12 images with 7-Zip. The installer embeds the six SYS and six VMM payloads from the placed tree, but its `HOSTCTL.EXE` and `WDMHOST.SYS` are 67,072 and 176,128 bytes, against the loose files' 67,584 and 184,320 bytes. Its two ANSI plugins have different hashes from the stock NSIS kit used for the compile attempt. Thus rebuilding with the loose host files and stock NSIS data would have payload differences that timestamps cannot remove. All 23 executables extracted from the floppy are byte-identical to the corresponding placed files, and its `README.TXT` matches `DISK.TXT` converted to CRLF. The floppy carries the placed installer and the Win16 programs whose rebuilt payloads differ. Timestamp-only normalisation cannot reconcile those members.

Task 0.7 remains open for a complete rebuild and comparison, including the outstanding driver and library outputs, the original installer inputs and the historical floppy. The recorded matches and differences do not establish byte reproduction of the full release.
