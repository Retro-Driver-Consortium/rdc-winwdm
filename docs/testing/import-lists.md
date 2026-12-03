# The import lists and the checks run by the build

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for `scripts/check-imports.py`, the lists of `scripts/imports` (section 6 for the VMM images and the Win16 programs) and the Makefile's targets `tree-check`, `imports` and `imports-package` (roadmap task 0.4). Each reading was taken once: single readings. Host-only: no guest code changed, and nothing here can show in a guest; no guest was run. The whole build (`src/installer/cloud-build.sh`) was not run: the build host has no NSIS, so `package`, `media` and `imports-package` were not run.

## 1. The tools and the build

On Ubuntu 26.04 under WSL 2: the i686 MinGW-w64 GCC 13 (`i686-w64-mingw32-gcc-win32`, "13-win32") and the Open Watcom 2 snapshot of [build-reproduction.md](build-reproduction.md), section 1, from the folder that section describes; for the assembler and the linker that GCC runs, `-print-prog-name` gave the build host's own `binutils-mingw-w64-i686` 2.45.90.20260125-1ubuntu1+13.3; NASM 3.01 and JWlink with the SHA-256 that [vmm-stage-2.md](vmm-stage-2.md), section 1, names, for the VMM images. Python 3.14.4, GNU Make 4.4.1, git 2.53.0.

Built in a copy of the tree, with `build-reproduction.md`'s `make` line: `make kernel build/PORTCLS.SYS build/KS.SYS build/USBD.SYS build/WDMHOST.SYS build/HOSTCTL.EXE build/WDMWAVE.DLL build/WAVETEST.EXE build/KITCHK.EXE`, then `python3 installer/build_gui.py` for the programs of `build/NT3` and `build/WIN3` (the first step of the `package` target), exit 0. Built twice, each time from an empty `build`: first at commit `9d06ab2`, then at `a0ee1f6`, whose `src` differs only by the Makefile's new targets and `cloud-build.sh`'s line; the images GCC links had the same SHA-256 both times, the Open Watcom images not (their link time stamps; build-reproduction.md, section 2, reads the same of `HOSTCTL.EXE`). The second build's:

| Image | SHA-256 |
|---|---|
| `WINWDM.SYS` | `3f7170763f4c677823a0a0eb51b9fba097ee60bda3a1d9f6dcec721807a1e0b8` |
| `W100.SYS` | `51af805f2f3d8f4a2c8a05fc6d111248c8650229afd5c39605905e718b88bce8` |
| `W105.SYS` | `f1cfa971562c3d0bc60111b89b9aeb1d25174baef36040749f500eba466bb450` |
| `W110.SYS` | `e8943f8474f23a750adeb74058a109ce76ca498c13f21ce906d68f47b0b34243` |
| `W120.SYS` | `7db188d3aa92c9c50a809fde1b9cf0179a16b0b513744d67a8d41ad0fdff1103` |
| `W130.SYS` | `dd7cd0ad1cecbef64cac3da5e0ea0897459b33062182d7dc1c9d33bd07cf44e4` |
| `PORTCLS.SYS` | `98388064d628d7cad7b5102950e0f430ae39477996978dc88f860735c7b0032f` |
| `KS.SYS` | `959423904d6372a4d5178f3169092d277deb5588364f27afb240b05f41792343` |
| `USBD.SYS` | `20137609eb5b5e7d940580e2a35b207a9929fdf928223aeb1917862d31c49ff4` |
| `WDMHOST.SYS` | `00fab3bb8e6fd790f326d1e933990271ed8843393647320bc26fcc34ccca9c64` |
| `HOSTCTL.EXE` | `1f8a5a557355019d29786d610f39de15908d656fd0a57cfdcd79a5659c1897b0` |
| `WDMWAVE.DLL` | `1b618fa934efb5a01a2407dae76225ae637e02fd7d738c1132a7a691b3a1c859` |
| `WAVETEST.EXE` | `460ef524fe7b56b592ac5d6a87ad3674f8498415052f04aea6ed32a1fa18507a` |
| `KITCHK.EXE` | `bc1a6c6ce2d960706c8facf87e4f1e2cb2d3538c6c97cd6c1177554fbeca9c3c` |
| `NT3/SETUP.EXE` | `a0365a968e9f1e4ee94c0fb7392f5a3119412338f60ca7c38cba7bf9bef595ca` |
| `NT3/INFO.EXE` | `2aac88d891fe64b1c546191d166db0df18bf1c422b1e88c9d084296ebe642d64` |
| `NT3/UNINST.EXE` | `41c7cb23d28641513554578dfbe6ccba37cbc7f7ca6b0d9914d7be6d81a7d331` |
| `NT3/NTSVC.EXE` | `6e61d99c6928cbc978dde1fea06d1da2744fc679e2356ad6d4d516a169b530a0` |

The six kernel images of `build/NT3` are copies of those of `build` (`src/installer/build_gui.py`), with the same SHA-256.

## 2. The reader

**Self-test:** `python3 -I -B scripts/check-imports.py --self-test`: "self-test: 28 cases, 0 wrong", exit 0. The cases build small PE images in memory (named and ordinal imports, two modules, no import table, a delay import table, the old form of the delay import table, whose addresses are VAs, with a name and an ordinal, an NE, an LE and an amd64 image, no MZ header, a truncated file, a truncated optional header, more data directories than the header has room for, an import directory too small for one descriptor, an import directory and a delay import directory that end before their terminators, an empty delay import table in each form, which the comparison reports as an import by no name), read lists (comments, notes, a row with no module or no `!`, a hexadecimal ordinal, an ordinal with a leading zero, a row twice) and compare them (a match, an import not listed, a row not imported, the name held to its case, the module matched without case).

Eight of the cases came after the check's first commit (`a0ee1f6`), those from the old form of the delay import table to the empty delay import tables. Read by the reader of `a0ee1f6` (with the cases' images built by the present `make_pe`): the old form was not read ("RVA 0x11100 (size 2) is not in the file"); the image with more directories than room, the two too-short import directories and the too-short delay import directory were read as if sound; the truncated optional header was refused only at its section table; the two empty delay import tables passed the comparison with no fault, as they did with the reader of the next commit, `1e1e89a`.

**Against two other readers:** the import sets the check reads of the 18 images of section 1 (the second build) and of `bin/DESKTOP/SETUP.EXE` were compared with those `src/qa/check_nt_imports.py`'s `imports()` reads (with its driver header checks off): the same set for all 19. For `WDMHOST.SYS`, the 94 names were also compared with the names `i686-w64-mingw32-objdump -p` prints: the same 94.

**Drafting:** each list was written from `--report` on the image of the first build (the lists hold no SHA-256, and the second build's images match them, section 3), but `desktop-setup.exe.allow`, from `bin/DESKTOP/SETUP.EXE` as placed (`scripts/imports/README.md`).

## 3. The check on the build

On the images of the second build, with the reader as it stands with the eight cases of section 2 that came after `a0ee1f6`; with the reader of `a0ee1f6`, every result of this section was the same.

**`make imports`** (in the copy of section 1): the 14 images of `IMPORT_IMAGES` each "ok" with its list, "check-imports: 14 images, 0 failed", exit 0: 30 imports for each kernel image, 13 for `PORTCLS.SYS`, 8 for `KS.SYS`, 2 for `USBD.SYS`, 94 for `WDMHOST.SYS`, 66 for `HOSTCTL.EXE`, 68 for `WDMWAVE.DLL`, 60 for `WAVETEST.EXE`, 39 for `KITCHK.EXE`.

**What `imports-package` checks,** run by hand since `package` could not be built: the ten images of `build/NT3` and `bin/DESKTOP/SETUP.EXE` in place of `build/DESKTOP/SETUP.EXE`: each "ok", "check-imports: 11 images, 0 failed", exit 0: 122 imports for `SETUP.EXE` and `UNINST.EXE`, 106 for `INFO.EXE`, 45 for `NTSVC.EXE`, 158 for the NSIS installer.

**`bin/` as placed:** the 18 PE images of the release in `bin/`: 15 "ok"; `bin/HOST/WDMHOST.SYS`, `bin/HOST/HOSTCTL.EXE` and `bin/HOST/WDMWAVE.DLL` failed, each for rows of its list that it does not import, and none for an import its list lacks: seven `ntoskrnl.exe` names for `WDMHOST.SYS` (`IoGetCurrentProcess`, `IoRegisterShutdownNotification`, `KeBugCheckEx`, `KeQueryTimeIncrement`, `KeReadStateEvent`, `PsInitialSystemProcess`, `PsTerminateSystemThread`), `kernel32.dll!SetLastError` for `HOSTCTL.EXE`, and `GetEnvironmentVariableA`, `GetTickCount`, `SetFilePointer` of `kernel32.dll` and `user32.dll!wvsprintfA` for `WDMWAVE.DLL`; exit 1. So those three files of `bin/HOST` import fewer names than the images built from the source here. The same three files as rebuilt on the branch `wt/binhost` at `2fe1e9c` (read in its worktree, nothing written there): each "ok", 94, 66 and 68 imports, exit 0.

**Failing closed:** `build/WIN3/SETUP.EXE` "an NE image, which this check does not read" and `build/WINWDM.386` "an LE image, which this check does not read", exit 1.

**Altered lists,** a copy of `scripts/imports` read with `--lists`, exit 1: one row taken out of `winwdm.sys.allow` and a row `ntoskrnl.exe!NotAnImport` put in, both reported ("imports hal.dll!HalGetBusData, which its list does not hold"; "its list holds ntoskrnl.exe!NotAnImport, which it does not import"); a row `ntoskrnl.exe!#0x10` added to `ks.sys.allow`, "ordinal '#0x10' is not decimal"; `usbd.sys.allow` deleted, "no list"; `W100.SYS`, with its list untouched, "ok".

## 4. The tree check

**`make tree-check`** in `src` of a fresh clone of the branch at `a0ee1f6`: "OK: text check: 428 files, ASCII with CRLF line endings (8 of them under a named exception); 26 documents with the notice line; 82 files marked -text not read (58 self-test cases)" and "OK: lists check: 5 ticked tasks, every summary sentence agrees", exit 0. With a file of LF endings planted in the clone (`src/planted.c`), the text check reported it and `make` stopped with exit 2.

## 5. The host tests

`make -k check` in the copy of section 1 at `a0ee1f6`, with the host's gcc 15.2.0: exit 0, 17 lines "PASS"; the last line "wdm_level_surface selftest passed".

## 6. The VMM images and the Win16 programs

The check's reader was extended to the two forms it failed before (question 123; `scripts/imports/README.md`, "Format"), and lists were drafted for the six VMM images and the three Win16 programs. Single readings, host-only.

**Self-test:** `python3 -I -B scripts/check-imports.py --self-test`: "self-test: 43 cases, 0 wrong". The cases "an NE image fails" and "an LE image fails" are gone. They are replaced by:

- an NE image with an imported ordinal and an imported name (one of them twice), read as two rows;
- an NE module reference out of range, which fails;
- an NE image whose relocation records are cut off, which fails;
- an LE image with a VxDCall and a VxDJmp, read as two rows with the jump bit taken off;
- an LE object that is not executable, which is not read;
- an LE image that names an imported module, which fails;
- an LE object page table entry naming page 0, and one of a page type other than a page of the file, each of which fails;
- an NE image whose segment table is cut off inside its one entry, which fails, and the same image with the whole entry, which is read;
- an NE image whose module reference table is cut off, though no relocation uses it, which fails;
- an LE page size of 0, a last page larger than a page, and a page number past the file's pages, each of which fails.

Each of the five failing cases on this list's last three lines was also given to the reader of the commit before them (`c8d7901`), which did not fail it: it read each image, giving no row, or, for the page size of 0 and the long last page, the image's two rows. So each case tests its own guard.
- an LX image, which fails;
- a VxD row in a list, read;
- a VxD row in upper case, which fails.

Read again after the last three cases came in, with the reader that fails them: the 33 images of this section's build (the six VMM images and their copies in `build/WIN3`, the three Win16 programs, the NT images, the PE images of section 3's list that `make imports` built, and the four programs of `build/NT3`), "check-imports: 33 images, 0 failed", and `bin/WIN3`'s three programs, "3 images, 0 failed".

**The build:** the tools of section 1, under WSL 2, in a copy of the tree with the branch's working files whose `src/kernel`, `src/gui`, `src/include`, `src/resources`, `src/host` and `src/installer` are those of commit `b4a3a8a`. `make kernel` with the JWlink of `vmm-stage-2.md`, section 1, then `python3 installer/build_gui.py`, exit 0. `build/WIN3` holds copies of the six VMM images with the same bytes as those of `build`.

**The services read against the source:** `--report` on `build/WINWDM.386` gives 66 rows. The dwords that follow an `int 20h` in `src/kernel/*.asm`, as `int 20h` and `dd` lines and as `VXDJMP` lines, the jump bit taken off, also give 66 pairs of device and service. The two sets are the same, so no `int 20h` byte pair outside those calls was read as a call. The five `W1xx.386` images give the same 66 rows.

**The check on the build:** `check-imports.py` on `build/WINWDM.386`, the five `W1xx.386`, `build/WIN3/SETUP.EXE`, `INFO.EXE` and `UNINST.EXE`, and `build/WIN3/WINWDM.386`: each "ok", 66 services for each VMM image, 77 imports for `SETUP.EXE` and `UNINST.EXE`, 52 for `INFO.EXE`, "check-imports: 10 images, 0 failed". The NT images and the four programs of `build/NT3` from the same build: "check-imports: 10 images, 0 failed".

**`make imports`** in a fresh copy of the branch's working files, with the same tools: the 20 images of `IMPORT_IMAGES`, now with the six VMM images, each "ok", "check-imports: 20 images, 0 failed", exit 0. The PE counts are those of section 3, but `WDMHOST.SYS` 96 and `HOSTCTL.EXE` 67, with their lists as they stand on `dev`. Then `build_gui.py`, and the check by hand on what `imports-package` adds from `build/WIN3` (the six VMM images and three programs) with `build/NT3`'s `WINWDM.SYS` and four programs: "check-imports: 14 images, 0 failed". `imports-package` itself was not run: the build host has no NSIS.

**`bin/WIN3` as placed:** the three Win16 programs are each "ok" with the lists drafted from the build: the same 77, 52 and 77 imports. The six VMM images fail, each for 57 rows of its list that it does not import. Each calls 9 VMM services (`vxd-0001`), none another VxD's. So the images of `bin/WIN3` are older than the second stage, which the build from source has.

## 7. The build's other NE and LE images

Every NE program and LE VMM image the build makes has a list: the FS readings' image `build/fsdiag/WINWDM.386`, the load route's test image `build/kitload/WINWDM.386` and the Win16 program `build/W16CHECK.EXE`, beside the release images of section 6. Single readings, host-only; no image was built for this section.

**From the source:** every `int 20h` of a VMM image is in `src/kernel/vxd.asm`, `vxd_plat.asm` and `vxd_plat31.asm`, which every link names (`src/kernel/vxd.lnk`), and none is inside the `WK_KIT_LOAD` blocks of `vxd.asm` (lines 9 to 11, 143 to 146 and 168 to 176) or the `WK_FS_COUNT` block of `vxd_plat.asm` (lines 25 to 52). The test code the two test builds add calls no service, so both images hold the release image's rows.

**The readings:** `check-imports.py --report` on the `fsdiag` and `kitload` images the whole build wrote at commit `de540c7`, whose tree these lists are in, gives the same 67 rows as `build/WINWDM.386`; each is "ok" with its own list, "check-imports: 2 images, 0 failed". `--report` on `W16CHECK.EXE`, built from the same `qa/win16_target_check.c`, `gui/probe.c`, `gui/target.c` and `src/rt` sources before its list was written, gives 19 imports; it is "ok" with `w16check.exe.allow`. That list is unverified, no image having been built for it.

**The check by `make check`:** `src/mk/bld.mk`'s `check-imports` runs the reader's 53 cases and holds every NE program and LE VMM image present under `build/` to its list; an image the build has not made is named and not read. On a tree with no image built it runs the cases alone.

**Altered copies**, each failing with exit 1: an NE copy with one imported ordinal raised by one, "imports kernel!#92, which its list does not hold"; an LE copy with one VxD service changed to 7777h, and one with the device changed to 0002h, each "imports vxd-0001!7777" or "vxd-0002!0000", "which its list does not hold", and a row "its list holds ... which it does not import"; a copy of the lists with a row taken out, "imports kernel!#74, which its list does not hold"; and a VxD row in upper case, "line 2: 'vxd-0001!0000X' is not vxd-DDDD!SSSS in lower-case hexadecimal".

**The Win16 programs on the Windows build host:** Make builds the Win16 programs only where Open Watcom for Linux is installed, so `make imports` had not read them on a host with the Windows kit only. `src/installer/build_w32.py` (the `w32` group of `build_msvc.py`, which runs last in the whole build) now builds, with the Windows Open Watcom 2 kit and by the rules of `src/mk/gui.mk`, the run time of `src/rt` in both word sizes, `W16CHECK.EXE`, `KITCHK.EXE`, `WAVETEST.EXE`, `WDMWAVE.DLL`, every other Win32 program of `gui.mk` and, through `build_gui.py`, the three Win16 programs of `build/WIN3` and the four Win32 programs of `build/NT3`; the kernel images of the dev head were in `src/build` for `build_gui.py`'s copies. Single build. `python scripts/check-imports.py` over the twelve images: 53 self-test cases, 0 wrong; `W16CHECK.EXE` 19 imports, `WIN3/SETUP.EXE` 70, `WIN3/INFO.EXE` 50, `WIN3/UNINST.EXE` 70, `HOSTCTL.EXE` 45, `KITCHK.EXE` 19, `WAVETEST.EXE` 41, `WDMWAVE.DLL` 38, `NT3/SETUP.EXE` 93, `NT3/INFO.EXE` 84, `NT3/UNINST.EXE` 93, `NT3/NTSVC.EXE` 22, each ok with its list, "check-imports: 12 images, 0 failed"; no list was changed. `w16check.exe.allow`, noted above as unverified, is now read against an image built for it. The step is part of the build recipe of `README.md`, "Build on Linux". Run again with an output folder of its own: with no kernel images in it the script names the images it lacks, does not run `build_gui.py` and builds the rest; with them it builds `WIN3` and `NT3` there. Host-only: no guest was run.

**The check after the build:** `src/installer/cloud-build.sh` runs the image producers, `imports` and `imports-package` among them, in one parallel `make` invocation, and `check` and `tree-check` in a second, so that `check-imports` reads every NE program and LE VMM image only after its producer has finished; in one invocation it could read a program `build_gui.py` or a link of `W16CHECK.EXE` was still writing, or an image not yet made. The parallel build itself was not run for this note, no image having been built for it; the reader's cases were run again: "self-test: 53 cases, 0 wrong", exit 0.

## 8. The package's images

Roadmap task 0.4, the `imports-package` half and the POSIX run of the targets. Single readings, host-only; no guest was run.

**The target, run.** `make imports-package` was run in `src` under WSL 2 (Ubuntu 26.04), the POSIX host that runs `make check` and `make imports`, over images built at commit `91bea3b` by `python installer/build_msvc.py nt class host tests selftest vmm ndis w32` on the Windows build host (exit 0). Its own recipe stopped at the package step, `python3 installer/build_gui.py --ndis`, with `FileNotFoundError: 'wcc'`: the `tools/watcom` the WSL host sees is the Windows Open Watcom 2 kit, whose compilers are `.exe` files, not the `binl64` ones the script looks for under POSIX, and WSL has no `makensis`. The package step's two commands were therefore run on the Windows host and Make was told the step was done: `python installer/build_gui.py --ndis` (exit 0), then `python installer/check_nsis.py` with NSIS 3.11's `makensis.exe` (the stock Windows stubs and plugins; a plain and a `-DWITH_NDIS` compile, "28 files, 28 matched the build", "check_nsis: passed"), whose last compile, `-DWITH_NDIS`, leaves the `build/DESKTOP/SETUP.EXE` the target reads; then `make -o package imports-package` under WSL. The reader's cases first, "self-test: 55 cases, 0 wrong", then 20 images, 19 "ok" and one "FAIL", "check-imports: 20 images, 1 failed", Make exit 2.

| Images | Read | Result |
|---|---|---|
| `build/NT3`, ten | six kernel images 30 imports each; `SETUP.EXE` 93, `INFO.EXE` 84, `UNINST.EXE` 93, `NTSVC.EXE` 22 | each "ok" |
| `build/WIN3`, nine | six VMM images 71 each; `SETUP.EXE` and `UNINST.EXE` 70, `INFO.EXE` 50 | each "ok" |
| `build/DESKTOP/SETUP.EXE` | the `-DWITH_NDIS` installer, 158 imports | "FAIL": it imports `comctl32.dll!#17`, which its list does not hold, and its list holds `comctl32.dll!InitCommonControls`, which it does not import |

The installer fails one row. The stock Windows NSIS stub, built with the Microsoft toolchain, imports the one comctl32 function the list holds by name by its ordinal, where the release's cross-built ANSI i386 stub imports the name, the form that build passed the list with ([build-reproduction.md](build-reproduction.md), section 9). A list holds one form: `desktop-setup.exe.allow` keeps the release build's, so the Windows-stub installer is the one image of the 20 that the check rejects. A release built with the stock stub would need the row as `comctl32.dll!#17`. The check reads neither form's export on the systems the installer runs on ("What the check does not read", above). The target was not run with the cross-built stub, which a provisioned Linux workspace carries and neither host here does, so whether the installer passes its list with that stub is not read here. The six VMM images import 71 services, where the by-hand reading of the same package at an earlier commit, below, counted 67: the two GDT selector services and the two exception-handler services added since.

**The other targets, on the same images.** `make imports`: "self-test: 55 cases, 0 wrong", "check-imports: 29 images, 0 failed", exit 0, the package's three NDIS translators among them, since `mk/ndis.mk` makes them prerequisites of `imports` (`WKNDIS.SYS` 52, `WKNDIS95.SYS` 23, `WKNDIS3.SYS` 28, `WKNDIS31.SYS` 31 imports, each "ok"). `make check`: every host test and self-test passing, "check-imports: 18 images, 0 failed", the `make check tree-check` invocation then stopping at the separate `tree-check` goal, because the worktree's `.git` file names a Windows path that WSL's git cannot follow ("git ls-files failed ... exit 128"); a fresh clone inside WSL would not. The three Python checks of `tree-check` were run directly on the Windows host, exit 0 each: "OK: text check: 849 files, ASCII with CRLF line endings (6 of them under a named exception); 97 documents with the notice line; 75 files marked -text not read (60 self-test cases)", "OK: lists check: 19 ticked tasks, every summary sentence agrees", "check-kits.py: 3 scripts read the kits, each read with its tools folder fallback". `src/qa/check_media.py` printed "PASS: all twenty-four executable files of the three edition folders and the host are built, loader headers and 16-color icons", and `src/installer/release.py` exited 0, both on the Windows host.

**`src/installer/cloud-build.sh`** itself was not run: it needs the provisioned workspace's `/workspace/.wdm-tools` (its Linux Open Watcom, its NSIS data tree and its MinGW root), which neither host has. The individual build and check steps were attempted with the host substitutions and failures recorded above: `build_gui.py`, `makensis` (through `check_nsis.py`) and the two Python scripts after the checks on the Windows host, `make package` skipped by `-o package`, `make imports` and `make check` in WSL as far as stated. The complete script sequence was not validated.

**The earlier reading, by hand.** Before the target was run, its check was read over a package built from source at commit `82071bd`, the build of `src/installer/build_msvc.py`, `installer/build_gui.py --ndis` and NSIS 3.11's `makensis -DWITH_NDIS installer/desktop.nsi` with the stock Windows stubs and plugins, by `python scripts/check-imports.py` without the recipe's `-I -B` (Python 3.14.4, "self-test: 53 cases, 0 wrong"): the ten images of `build/NT3` (six kernel images 30 imports each, `SETUP.EXE` 93, `INFO.EXE` 84, `UNINST.EXE` 93, `NTSVC.EXE` 22) and the nine of `build/WIN3` (six VMM images 67 each, `SETUP.EXE` and `UNINST.EXE` 70, `INFO.EXE` 50) each "ok", and the installer's 158 imports failing the same one row, 19 of 20 images passing. The three NDIS translators, `WKNDIS3.SYS`, `WKNDIS31.SYS` and `WKNDIS95.SYS`, which no target then named, were read by hand, each "ok" with its list (28, 31 and 23 imports); `mk/ndis.mk` now holds them in `imports`.

## 9. NT 3.1 translator spin lock imports

The reported NT 3.1 guest start of `WKNDIS31.SYS` returned "System error 127" (entry point not found). The prior list held 31 imports, including four NDIS spin lock names absent from NT 3.1. This section records a host export audit and source correction; no new guest reading or MSVC build was run.

**Evidence and method.** `src/qa/check_nt_imports.py` reads the USBNT build catalogs `nt31rtm`, `nt31`, `nt35`, `nt351` and `nt4`, with module names mapped to `<module>.exp`. Its tracked `src/qa/evidence/nt-imports.txt` covers the kernel images and programs, not the translators. Those catalogs have kernel and HAL exports but no NDIS catalog. `scripts/check-imports.py` checks an image against its allow list, not the system's exports; the 31-import results in section 8 therefore did not establish that NT 3.1 could load the translator.

For NDIS, the same reader's `exports()` was run on tester-supplied system files, kept outside the tree. Each named export was compared case-sensitively with every `ndis.sys` row of the two translator lists. Every other row was compared with the corresponding module's USBNT catalog. The NDIS inputs were:

| System | NDIS.SYS file version | Bytes | Named exports | SHA-256 |
|---|---|---|---|---|
| NT 3.1 | 3.10 | 52036 | 97 | `66cd1dde5910cd4f18ab017f8132a8bed004473996393536cb8cd15637eaf696` |
| NT 3.1, guest CD copy | 3.10 | 50484 | 97 | `9f34331567762728ed67b25733583c248c635220d475b74014fda8f653556950` |
| NT 3.50 | 3.50 | 89584 | 162 | `fa392210418f6a5977ea8117d49b4d6a0b4cfc7d4fcc436fca2e3defdd6a5543` |
| NT 3.51 | 3.51 | 89616 | 167 | `948d3c6feee3f80b98da5b40a254f7047b044a0bcc9be23739a460d7cfc5ab1b` |
| NT 4.0 | 4.00 | 120976 | 256 | `a3bed6918984d77df962b30ecd3dfc47ade5f1d26f1618381fed3c98b5562497` |

To reproduce the NDIS name set with that file supplied in the current directory, run `python -c "import sys; from pathlib import Path; sys.path.insert(0, 'src/qa'); from check_nt_imports import exports; print('\n'.join(sorted(n for n in exports(Path('NDIS.SYS')) if not n.startswith('#'))))"`. Compare the first whitespace-delimited token of every nonempty, non-comment allow-list line, split at `!`, with that module's set. For the kernel and HAL, the set is `set(Path(catalog).read_text().split())`, as in `check_nt_imports.py`.

The NT 3.1 CD copy used for the reported failure was also read directly. Its named exports differ from the other NT 3.1 input in one name each (`NdisGetBufferPhysicalAddress` on the CD copy, `NdisReadEisaSlotInformationEx` on the other); neither translator imports either. Both give the same missing-import result.

**Every original import checked.** Of `wkndis31.sys.allow`'s 31 rows, NT 3.1 exports all 22 other NDIS names and all five NTOSKRNL names, including `DbgPrint`. Exactly four names are absent: `NdisAllocateSpinLock`, `NdisFreeSpinLock`, `NdisAcquireSpinLock` and `NdisReleaseSpinLock`. NT 3.50, 3.51 and 4.0 export all four. Every one of `wkndis3.sys.allow`'s 28 rows is present on each of NT 3.50, 3.51 and 4.0; no other missing name was found and that translator's behavior and list are unchanged.

**Replacement imports.** `KeInitializeSpinLock` is an NTOSKRNL export; the original stdcall `KeAcquireSpinLock` and `KeReleaseSpinLock` are HAL exports on these x86 systems, not NTOSKRNL exports. The NT 3.1 and NT 3.1 RTM catalogs agree byte for byte: `hal.exp` SHA-256 `abc846ae92e700a41e3c80197181f7c6a8c613dcbfc74b640f05ab6f143d6491`, `ntoskrnl.exp` SHA-256 `ccc838ae09fa17f6c3ac3f5b63a9f31d8ec8b10b2922a892a31f2e4585e24671`. All 30 rows of the updated `wkndis31.sys.allow` are present: two HAL, 22 NDIS and six NTOSKRNL imports. This is a list audit; its agreement with a newly linked image remains to be checked by `make imports` after the MSVC build.

**Lock behavior.** `wkn31mac.c` initializes its three locks with `KeInitializeSpinLock` and no longer frees kernel locks, which allocate no resource. The NT 3.1 form of `wkntrnt.c` acquires and releases through the original HAL names, overriding the Windows 2000 DDK's fastcall aliases as `kernel/nt_legacy.h` does. The existing `WKN_SPIN_LOCK` already holds a spin lock and saved IRQL and has the x86 layout the filter library expects: the Windows 2000 DDK's `ndis.h`, `NDIS_SPIN_LOCK` and `USE_KLOCKS` macros describe the fields and kernel operations; `ntddk.h` documents acquisition at or below DISPATCH_LEVEL, execution at DISPATCH_LEVEL while held and release restoring the saved IRQL. The helper keeps the acquisition's old IRQL in a local until it owns the lock, then stores it in the lock. Filter actions keep the same release/call/reacquire sequence; the gather lock stays held until the host has copied the send, including failed sends. NT 3.50 and later retain their NDIS lock calls through the shared helpers' aliases; that form of `wkntrnt.c` preprocesses identically to its prior source with the same host headers.

**Host checks.** The requested WSL make invocation failed before make ran, with `Wsl/Service/E_ACCESSDENIED`. The native host's MinGW-w64 GCC built the specific targets through `src/mk/ndis.mk` instead, with `CC` adding `-U__stdcall -U__cdecl -D__stdcall= -D__cdecl=` for the host's fake declarations and `CC32=gcc` for the compile-only i386 layout check. `wkn31mac_test` builds the actual MAC and shared NT helpers over fakes, with no NDIS spin lock definitions to link against: 221 checks, 0 failures. It exercises entry at PASSIVE_LEVEL and DISPATCH_LEVEL, open failure, filter and multicast set success and failure, short queries, close failure, successful close, a deferred close callback with protocol reentry, gather sends that succeed and fail with nested core locking, and an unclaimed adapter freed after start failure. `wkn3mini_test`: 9 checks, 0 failures; `pebind_test`: 47; `ndis51_test`: 1344; `ndis_pure_test`: 126; `wkn51_test`: 350, each 0 failures. The compile-only layout check passed. `ndis51_inventory.py selftest`: 24 cases passed, 276 rows, 184 required, 0 faults.

`ndis_package.py selftest` passed, including eight new altered copies that inject each forbidden NDIS lock name into each of `wkn31mac.c` and `wkntrnt.c`; each was rejected. The existing 66 altered copies also remained rejected. Native builds of `wkntr_test` and `wkndis_test` could not complete because their POSIX APIs are unavailable, and `wkn95_test` failed on the native host's pointer/long width differences; none was changed to accommodate that host. The WSL run of these targets, the whole MSVC build, the linked image's imports and a new NT 3.1 guest load remain outstanding.

`python scripts/check-text.py`: passed, 1292 files, ASCII with CRLF; `python scripts/check-lists.py`: passed, 41 ticked tasks and every task number once; `git diff --check`: passed.

## 10. NT 3.x wizard build variants

Single host readings for design record 0060. MSVC 6.0 built the kernel
images, and Open Watcom 2 on Windows built the plain wizards through
`build_msvc.py w32`. The NDIS, WPA and cycle builds used
`build_gui.py --nt3-only` with `--ndis`, `--ndis --wpa` and
`--qa-ndis-cycle`, respectively. The Watcom audit in the build guide
passed 12 images each for plain, NDIS and WPA, and 16 for the NDIS cycle
including its four copies in `FAIL`.

The counts for Setup, Info, Uninstall and NTSVC were 99, 81, 97 and 28
for plain and NDIS, and 103, 82, 102 and 28 for WPA. Checking the three
plain wizards against the WPA lists failed on missing imports.
Checking the three WPA wizards against the plain lists failed on
unexpected imports. The checker also rejected an absent WPA list
when the plain list was present, and rejected an invalid variant.
All 95 reader self-test cases passed. On Linux, make imports-package
built the WPA package with Open Watcom 2 and audited 21 images, with
zero failures. The documented info-probe build had 83 imports. Its
separate QAINFO list had stale rows for GetWindowRect, IsWindowVisible
and SendMessageA, which the build did not import. No guest was run.

## 11. The package's images read again, the comctl32 row and the WPA lists

Roadmap task 0.4, host-only, single readings; the whole build is in [build-reproduction.md](build-reproduction.md), section 13. Section 8's one failing row, the installer built with the stock NSIS stub importing `comctl32.dll!#17`, no longer fails: `check-imports.py` counts ordinal 17 of `comctl32.dll` as `InitCommonControls` (commit `d01a8da3`), and the installer built with the stock NSIS 3.13 stub passes `desktop-setup.exe.allow` ("158 imports"). The export directories of two x86 `comctl32.dll` 6.0.26100.x files read on the build host give `InitCommonControls` as ordinal 17.

`make -o package imports-package` on a build of current sources then failed two other images: `build/NT3/SETUP.EXE` and `build/NT3/UNINST.EXE` import `user32.dll!DdeGetLastError`, which `nt3-wpa-setup.exe.allow` and `nt3-wpa-uninst.exe.allow` did not hold, while the plain lists `nt3-setup.exe.allow` and `nt3-uninst.exe.allow` did. `src/gui/dde.c` calls it. The row was added to both WPA lists; the run after it read "check-imports: 21 images, 0 failed". `make imports` read 58 images and `make check` 89, each "0 failed". No guest was run.

