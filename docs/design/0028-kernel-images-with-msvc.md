# 0028 - The kernel images built with MSVC 6.0 and the DDKs

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Its twelve questions, 169 to 180 of `docs/roadmap.md`, are taken by the recommended option under the maintainers' standing instruction and recorded as delegated (section 10), not as the maintainers' picks. The move itself is the maintainers' decision (section 1). It is agreed once an independent review agrees it (`AGENTS.md`, "How work is done").

## 1. What this record is

The maintainers decided to move the kernel images of this repository from the MinGW-w64 cross compiler to the Microsoft compiler and the DDKs, now, before release 1, matching the rdc-usb repositories (maintainers: "MSVC now"). Open Watcom stays for the Win16 and Win32 programs, and NASM and JWlink stay for the VMM image's assembly and link. This replaces, for the kernel images, the toolchain of question 8 and `AGENTS.md`, "Coding style" ("the i686 MinGW-w64 cross compiler and binutils for the kernel images and the host"); for those images it also replaces the binutils version that `docs/testing/build-reproduction.md` records.

This record says what MinGW GCC builds today (section 3), which Microsoft kit builds each image and how the build runs (section 4), what each line of GCC-only code becomes (section 5), what replaces the MinGW DDK declarations (section 6), the order of the port (section 7), how each step is checked (section 8) and which readings must be taken again (section 9). Roadmap tasks 0.4 and 0.7.

## 2. What it rests on

- **This repository** at `071e83f` (`dev`; `a88f866`, merged since, changed no file the kernel images build from): `src/Makefile` and `src/mk/*.mk`, `src/kernel/vxd.lnk`, the sources they build, `scripts/check-imports.py` and `scripts/imports/`.
- **A build of every kernel image with the current toolchain** at that commit, the toolchain of `docs/testing/build-reproduction.md`, section 1, with NASM and JWlink as `docs/testing/vmm-stage-2.md` names them: `make` of `kernel`, `sdk`, the class modules, `WDMHOST.SYS`, every test driver below and `build/fsdiag/WINWDM.386` exited 0, and `check-imports.py` passed the 16 release images (single build). Its import and export lists are the comparison base of section 8. The command, the tools and the lists: `docs/testing/kernel-images-msvc.md`, section 1.
- **A syntax pass with MSVC 6.0** over every C file of `src/kernel` and `src/host` (`cl /Zs`, the Windows 2000 DDK's headers, a stand-in for the three headers that DDK lacks): 17 of the 71 files compiled with no error; the rest stopped on the header combinations of section 6 or on the forms of section 5 (single run; its counts are not a measure of the work, since the first header error ends a file; the command and each file's count: `docs/testing/kernel-images-msvc.md`, section 2).
- **The kits**, as rdc-usb-windows records them in its `docs/build-and-test.md` (file, version, SHA-256, source) and builds with them on a Windows build host:
  - MSVC 6.0 (`MSVC600.zip`), `cl` 12.00.8804: `VC98/BIN/CL.EXE` `1bf99f206271ecdbd13da2829192ea2c02e2a44c740b8d72935d5d9cb753b156`, `LINK.EXE` `9672e578fdfaa43bdb8e9c16071682988665cb90bba2904bf02f6a5576d8ffbc`, `LIB.EXE` `2a2b5c23b1ca784f6b62fdd2e9d29ce10bc85e95f47117bda03767f02d68f2f6`;
  - the Windows 2000 DDK, 5.00.2195 (`WIN2KDDK.EXE`): `inc/wdm.h` `abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85`, `inc/ddk/ntddk.h` `dbe255b02daeaeb9b2b0f01186782f6eeafea62b6e37e79b4a077200e75310d4`, `inc/ks.h` `48c999f605262b1ce58335c285735c8a6f4fbfb9b696b5da82cf003866f5bf49`, `inc/portcls.h` `5b2e60e4996352acb5341a4d9f7744655429e46f92af01846847f3016c5f1c59`, `inc/usbdi.h` `9bae54984cb0a16e61f5310fb943cb899729f948ca0ed680ee12aff655e4736f`, `libfre/i386/usbd.lib` `80ebb4b92b5962cb6d7512743c6ff003250f205d6b8aa6712a96bf53c86f44d0`;
  - the Windows NT 4.0 DDK, 4.00.1381 (`winnt40-ddk-4.00.1381.iso`), its hashes read on the Windows build host's copy: `ddk/inc/ntddk.h` `b05518d5d2009dccebe4b5523cba342687c1e8f6d6cdd4f78fe4a42ed816b799`, `ddk/lib/i386/free/ntoskrnl.lib` `f70bd66cd5a2740349311b20a0e666947bd5994d7bb3b43dd29fd697d50b7125`, `hal.lib` `0e92f70f59d4a9df5cb269a1e606907e8e4b12b034bcbc76f66c30af80c25041`, `scsiport.lib` `c2468dcb492353d6ccb8a0501742044be839579a7934a8e9a1ec2c6fb8f28069`;
  - NASM 3.02 for Windows (`nasm.exe` `04ec2385879f7e1c45dbe76c4020970555de48eeb97c23f59620ede061328f51`), the build rdc-usb-windows records.
  None of them is tracked here (`AGENTS.md`, "Third-party material and provenance"); `docs/references/README.md` gets these rows in step 6.
- **rdc-usb-windows' builds with the same kits**, at its commit `8f68ecaa` (`dev`): `src/nt` and `src/ntwdm` (MSVC 6.0 and the NT 4.0 DDK, marked 3.10, its design record 0013, git's copy SHA-256 `236a632d2ae36c5d3cea8fa39a2d096e1f6b32bb20855e290c1010af68e2ec0c`), the test driver of its `tests/ntwdm` (MSVC 6.0 and the Windows 2000 DDK's `wdm.h`, linked with that DDK's `ntoskrnl.lib`), `src/wdm/usbd` (`cl`, `lib` and `link` called directly by `scripts/build-usbd.ps1`, git's copy SHA-256 `31da77c3642e47933b88b4db0a9f90407550852dcdea82792c54868759b76f78`, the NT 4.0 DDK's headers and `ntoskrnl.lib`, its design record 0024, `0eebeec95ff8641b53d8b197b567b921c7d071d03dd37e773f61f445531aa1b9`); its kits as its `docs/build-and-test.md` records them (`ead60c2a83948749251091568689a16a6eee1e2a98089d6eb28ff102c9eb668e`).
- **Not read:** JWlink's handling of the sections MSVC 6.0 writes that GCC does not (`.drectve`, the `@comp.id` symbol), which step 5 reads before any VMM object is linked (section 4.6).

## 3. What MinGW GCC builds today

Every rule below calls `$(CC32)`, MinGW-w64's `gcc`, or binutils (`ar`, `objcopy`, `dlltool`); the host tests (`make check`) use the build host's own `$(CC)` and are not kernel images.

| Image or library | Fragment | What it is | Linked with |
|---|---|---|---|
| `WINWDM.SYS`, `W100.SYS` to `W130.SYS` | `Makefile`, `mk/nt.mk` | the NT backend, six targets of one source (`target.c` per target) | `-lntoskrnl -lhal` |
| `WDMHOST.SYS` | `mk/nt.mk` | the driver host for NT 3.1 to 4.0, 23 files of `src/host`, 10 of `src/kernel`, `hmath.S` | `-lntoskrnl -lhal -lgcc`; `.bss` renamed `.data` by `objcopy`; a second link to `WDMHOST.SYS.dbg` |
| `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS` | `mk/ref.mk` | the class stand-ins, with exports from `portcls.def`, `ks.def`, `usbd.def` | `-lntoskrnl` (and `-lhal`) |
| `libwinwdm.a` | `mk/nt.mk` | the SDK's NT library: `bitmap`, `csq`, `remove_lock`, `irp`, `scsi`, `dma`, `interrupt` | `ar` |
| `libwinwdm-vmm.a` | `mk/v95.mk` | the SDK's VMM library: `bitmap` and three resident objects | `ar` |
| the VMM objects of `WINWDM.386`, `W100.386` to `W130.386`, `build/fsdiag/WINWDM.386` | `mk/v95.mk`, `mk/w3x.mk` | 13 objects of the first stage, 22 of the second (`VMM2_MODULES`: 16 in `v95.mk`, `sync` among them, 3 in `w3x.mk`; and `wdmsvc`, `wdmnotify`, `wdmrtl`), `check.o`, `bitmap.o`, `memory.o`, the target object | each `.o` but the last four renamed into `.text$const`, `.text$state`, `.text$data` by `objcopy` (`%.res.o`); linked by JWlink with `vxd.obj`, `vxd2_platasm.obj`, `vxd2_plat31asm.obj` from NASM |
| test drivers | `mk/nt.mk`, `mk/ref.mk`, `mk/v95.mk`, `mk/w120.mk` | `WKS064`, `WKS076`, `WKSADPT`, `WKSPCI`, `WKSCTRL`, `WKEDUDMA`, `WKEDUIRQ`, `WKUSBT`, `WKBUS`, `WKLVLIB` (with `libwklvlib.a`), `WKLVLA`, `WKLVLB`, `WKLOADT`, `WKSEHT`, `WKLIBT` (with `libwklibt.a`), `WKLIBU`, `WKLIBV`, `WKHID`, `WKPCINT`, `WKKS`, `WKW110`, `WKW110V` | import libraries made by `dlltool` from `.def` files: `libportcls-legacy.a`, `libks-legacy.a`, `libhidparse-qa.a`, `libwklibx.a`, `libwdm110-*.a`, `libwdm110v-*.a` |

Two scripts of `src/qa` also call MinGW tools: `pe_loader_matrix.py` (the eight control images of the NT loader study, from `pe_entry.c`) and `wdm_coverage.py` (`nm`). They reproduce readings already recorded and build nothing of the release.

The release images and their import lists, as the base build gives them: `WINWDM.SYS` and the five `W1xx.SYS` 30 imports each, `PORTCLS.SYS` 13, `KS.SYS` 8, `USBD.SYS` 2, `WDMHOST.SYS` 96, `WINWDM.386` and the five `W1xx.386` 66 VxD services each. Exports: `PORTCLS.SYS` 4 names, `KS.SYS` 5, `USBD.SYS` 10, `WKLVLIB.SYS` 1, `WKLIBT.SYS` 2; no other image exports a name.

## 4. The design

### 4.1 Which kit builds which image

| Image | Compiler | Headers | Import libraries |
|---|---|---|---|
| `WINWDM.SYS`, `W1xx.SYS`, `WDMHOST.SYS`, `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, `libwinwdm` | MSVC 6.0 | the Windows 2000 DDK's (`inc/ddk`, `inc/ddk/wdm`, `inc`), with this repository's own declarations for what that DDK lacks (section 6) | the NT 4.0 DDK's `ntoskrnl.lib`, `hal.lib` and `scsiport.lib` |
| the VMM objects and `libwinwdm-vmm` | MSVC 6.0 | as above, with `_NTSYSTEM_`, `_NTHAL_` and `WK_VMM`, so that no name is declared imported | none: linked by JWlink |
| test drivers that are WDM drivers (`WKUSBT`, `WKBUS`, `WKLVL*`, `WKLOAD*`, `WKSEHT`, `WKLIB*`, `WKHID`, `WKKS`, `WKPCINT`, `WKW110*`, `WKEDU*`) | MSVC 6.0 | the Windows 2000 DDK's | the Windows 2000 DDK's `ntoskrnl.lib`, `hal.lib`, `usbd.lib`, `scsiport.lib`; import libraries of this repository's `.def` files made by MSVC 6.0's `lib /def` |
| the SCSI test drivers (`WKS*`) | MSVC 6.0 | the Windows 2000 DDK's `srb.h` | the NT 4.0 DDK's `scsiport.lib` |

The Windows 2000 DDK's headers are the declarations the current build approximates: the MinGW-w64 DDK compiled with `_WIN32_WINNT=0x0500` and `NTDDI_VERSION=0x05000000` (`src/Makefile`, `DDK_CFLAGS`). Its `wdm.h` is the header rdc-usb-windows builds its Windows 98 drivers and its NT test driver against. The NT 4.0 DDK's libraries hold the NT 3.1 to 4.0 images to names NT 4.0 exports at link time; the import lists (`scripts/imports`) stay the check of what NT 3.1 to 3.51 export, as now. WDK 7.1 is not used for any image here: every image is 32-bit, for NT 3.1 to 4.0 and the VMM, and that kit's build environments are for Windows XP and later (question 170).

### 4.2 Where and how the build runs

MSVC 6.0 runs on Windows. The kernel images are built on a Windows build host by one Python script, `src/installer/build_msvc.py`, which calls `cl`, `lib` and `link` directly with nothing inherited from the environment (as rdc-usb-windows' `build-usbd.ps1` stages its tools: `PATH`, `INCLUDE`, `LIB`, `CL`, `_CL_` and `LINK` set by the script), and NASM and JWlink for the VMM images. It takes each kit by an argument or an environment variable (`WK_MSVC6`, `WK_W2KDDK`, `WK_NT4DDK`, `WK_NASM`, `WK_JWLINK`), refuses to run when one is missing, and writes into `src/build` the files the Makefile's rules write now, under the same names. The Windows host need not be the one that makes the package: the outputs and logs are copied to it.

`make` keeps the rest: the host tests (`make check`), the programs (Open Watcom), the package (NSIS), the media and the release archive, and `imports`. Once every image builds with MSVC (step 7), the Makefile's rules for the kernel images are replaced by rules that stop with a message naming `build_msvc.py` when an image is missing, so that a Linux host (or WSL) makes the package from images built on Windows. Moving the rest of the build to Windows is not part of this record (question 169).

JWlink on Windows: built from the revision the GCC build's VMM images are linked with now, https://github.com/JWasm/JWlink at commit `0613199039ec83adab3a9422523eabb991b7131b`, JWlink 1.9beta 13 (`docs/testing/vmm-stage-2.md`, section 1, whose binary is the base build's), with Open Watcom 2 (the installed snapshot rdc-usb-windows records) by the makefile that revision carries for Windows; the executable's SHA-256 recorded in `docs/references/README.md`. `README.md`'s revision `c1d62bc567324c144da7be7bab9d2bda96aa1bb3` of https://github.com/Baron-von-Riedesel/JWlink is the one the imported tree names, not the one the base build used. Step 5 links the GCC objects with the Windows JWlink first and compares the image with the base build's, so that a difference of linker is told from a difference of compiler (question 175).

### 4.3 Options, calling conventions and the C accepted

- **Compile:** the options rdc-usb-windows' `build-usbd.ps1` gives MSVC 6.0 for its NT 3.1 to 4.0 image, `cl -nologo -c -W3 -WX -Gz -Gy -Zp8 -O1 -Gs99999 -GX- -Zl -D_X86_=1 -Di386=1 -DSTD_CALL -DCONDITION_HANDLING=1 -DNT_UP=1 -DNT_INST=0 -DWIN32=100 -D_NT1X_=100 -DWINNT=1`, with `-D_WIN32_WINNT=0x0500` for the 2000 DDK's headers and each image's own defines; `-X` and an `INCLUDE` of the script's own, so that the folders searched are named on the command line: `src/include`, the 2000 DDK's `inc/ddk`, `inc/ddk/wdm` and `inc`, then MSVC 6.0's `VC98/INCLUDE` last, for the headers the 2000 DDK leaves to the compiler (`excpt.h`, which its `ntddk.h` and `wdm.h` include, and `stdarg.h`). Those are headers of declarations and macros; no library of the compiler is linked (`-Zl`, `/nodefaultlib`); `-Gy-` for the VMM objects (no COMDAT sections for JWlink, section 4.6); no `-Zi`, `-Z7`. `-Zl` keeps library names out of the objects (no C run time is linked); `-Gs99999` leaves stack probes out of every frame under that size, as GCC's code has none (section 4.5); `-Zp8` is the DDK's packing, which GCC's MinGW target matches for the DDK's structures. GCC built with `-O2`; `-O1` is that script's choice. Warnings are errors, as `-Werror` makes them now, at the DDK's level `-W3`.
- **Calling convention:** `/Gz`, the DDK's (`stdcall` for every routine declared with none): the Windows 2000 DDK declares its kernel routines and its callback types with no convention and relies on it (record 0025, section 2: `bin/i386mk.inc`). GCC's build is `cdecl` by default with each DDK routine marked `NTAPI`. Under `/Gz` every routine of this repository declared with no convention becomes `stdcall`; the routines whose convention is fixed by something else are marked `__cdecl` explicitly: those called from or calling NASM or GAS code (`vxd.asm`, `vxd_plat.asm`, `vxd_plat31.asm`, `hmath`), those whose address goes into a table that a caller reads as `cdecl`, the memory routines the compiler calls and the kits declare `cdecl` (`memcpy`, `memset`, `memmove`, `memcmp`, in every definition this repository has of them and every declaration), and variadic routines (which MSVC makes `cdecl` itself). Each image's map is read for these names in their `cdecl` form (`_memcpy`, not `_memcpy@12`). A mismatch shows at link (a `cdecl` name `_X` against a `stdcall` name `_X@N`) or as error C2152; neither is suppressed (question 171). The syntax pass, run with `/Gd`, gave C2152 in six files (section 5); which of them `/Gz` settles is read in the step that builds each file.
- **The C accepted:** what MSVC 6.0 compiles, C89 with Microsoft's extensions, in every file that goes into a kernel image. The files that only the host tests compile (`src/qa/*_test.c` and their stand-in headers) stay as they are, built by the host's `$(CC)` (question 180).

### 4.4 The compiler forms in one header

The forms that differ between GCC and MSVC are written once, in a new private header `src/kernel/wkcc.h`, with a GCC branch and an MSVC branch chosen by `_MSC_VER` (question 176). The GCC branch stays after GCC stops building images: `make check` compiles `vxd_*.c`, `wdmrtl.c`, `wdmsvc.c`, `wdmnotify.c`, `remove_lock.c`, `resident.c`, `csq.c`, `dma.c`, `bitmap.c`, `check.c`, `hmathc.c`, `htree.c` and `hrundown.c` with the host compiler. What it holds:

- the port and interrupt-flag routines (`WkInByte`, `WkOutByte` and the word and doubleword forms, `WkSaveDisable`, `WkRestore`), as `__asm` blocks under MSVC;
- the interlocked forms (`WkAtomicExchange`, `WkAtomicAdd`, `WkAtomicCompareExchange`, `WkLoadAcquire`, `WkStoreRelease`), as `lock`-prefixed instructions in `__asm` blocks under MSVC and the `__atomic` built-ins under GCC. No kernel export is called for them: NT 3.1 exports fewer interlocked routines than later kernels, which is why the code uses the built-ins now;
- `WK_STATIC_ASSERT(e)`, the array-size form of `C_ASSERT`, in place of `_Static_assert`;
- `WK_U64` and `WK_S64` with constants written `WK_U64C(n)`, for `unsigned long long`, `long long` and the `ULL` and `LL` suffixes (`unsigned __int64` and `i64` under MSVC 6.0, which has no `long long`);
- `WK_NOINLINE_PATTERNS` (empty under MSVC, which does not turn loops into `memset` calls) and `WK_MAY_ALIAS` (empty under MSVC, which does not assume strict aliasing).

### 4.5 Run-time helpers the compiler calls

- **64-bit arithmetic.** MSVC calls `__allmul`, `__alldiv`, `__aulldiv`, `__allrem`, `__aullrem`, `__allshl`, `__allshr` and `__aullshr` where GCC inlines a multiplication or a shift or calls libgcc's `__udivdi3` and the like (the reason `WDMHOST.SYS` links `-lgcc`). NT 3.1 to 3.51 do not export them (`src/host/hmath.S`, its first line); the NT 4.0 DDK's `ntoskrnl.lib` has `_aulldiv`, so linking against it would import a name NT 3.1 lacks. They are supplied by this repository's own `hmath` instead, linked into each image that needs them, under the names the compiler calls, beside the `whAll*` names the host gives hosted drivers now. `hmathc.c`'s own arithmetic is written with 32-bit halves so that it calls none of them. An import of any of these names from `ntoskrnl.exe` is caught by the import lists, which name none.
- **Memory routines.** `memcpy`, `memset`, `memmove` and `memcmp` come from where they come now: `memory.c` defines `memcpy`, and `memset` where `WK_LOCAL_MEMSET` asks for it (`ks_memory.o`); every other one an image calls is the kernel's export where its import list names it. Each definition and declaration is `__cdecl` (section 4.3), as the compiler calls them. An image whose link would take one of them from `ntoskrnl.exe` that its list does not name gets a local definition instead, and the import check is what finds it. Without `-Oi` (which `-O1` does not set) MSVC 6.0 keeps every call of them written in the source a call, which is what `-fno-builtin` gives now; each image's map is read for calls it makes of its own for copies and clears of structures.
- **Stack probes.** `_chkstk` is not in the NT 4.0 DDK's `ntoskrnl.lib` (searched by name). `-Gs99999` leaves no probe below that size; a frame above it fails the link, which is the check.
- **Structured exceptions.** No source uses `__try`; none is added by the port, so `_except_handler3` is neither imported nor linked. The test driver `WKSEHT.SYS` builds its frame by hand (`seh_test.c`) and keeps doing so.

### 4.6 The VMM objects and JWlink

JWlink takes COFF objects now (MinGW's and NASM's `win32` objects). MSVC 6.0's are COFF too, with two things GCC's do not have: a `.drectve` section (empty of library names under `/Zl`) and the absolute symbol `@comp.id`. Step 5 links one MSVC object first and reads JWlink's map and the LE image's object table before the rest.

The resident objects keep their layout: GCC's `.rdata`, `.bss` and `.data` are now renamed by `objcopy` into `.text$const`, `.text$state` and `.text$data`, marked code, so that Windows 3.x finds the control procedure and its live state in one object (`src/Makefile`, `%.res.o`). MSVC 6.0 writes `.rdata`, `.data` and `.bss` the same way, and a file-scope variable defined with no initializer and no `static` as a communal symbol, which a linker places in a segment of its own. The rename is done by a script of this repository's own, `src/installer/coff_res.py`, standing in for `objcopy`: the three sections renamed and marked as `objcopy` marks them (`.bss` given zeros in the file), and the object refused when it holds a communal symbol or a section other than `.text`, `.rdata`, `.data`, `.bss`, `.drectve`, `.debug$*` (refused) and the renamed ones. Every communal the refusal finds is given an initializer or `static` in the source (question 173). Its cases are tested by `make check` like the other scripts (`CHECK_SELFTESTS`), with altered objects that each refusal must catch.

`vxd.lnk` stays: `format windows vxd`, its two `segment type` lines and `export _WkDescriptor.1`; the objects keep their names with `.obj` for MSVC's (`build/vxd_io.res.obj` and so on), the list changed once.

### 4.7 Import libraries and the import check

- The NT images link the NT 4.0 DDK's import libraries; the test drivers the Windows 2000 DDK's. The import names those libraries give are the undecorated names (`IoCallDriver`, not `IoCallDriver@8`), as `dlltool -k` gives them now; step 1 reads that each image's import table names the same strings as the base build's.
- The import libraries this repository makes from its `.def` files (`libportcls-legacy`, `libks-legacy`, `libhidparse-qa`, `libwklibx`, `libwdm110-*`, `libwdm110v-*`) are made by `lib /def:<file> /machine:ix86`; a `.def` row's `@N` is written so that the import name is the one `dlltool` gives now (with `-k` where the rule has it), read from each import table.
- The exports. `portcls.def` and `ks.def` name decorated routines (`PcGetTimeInterval@8`) that GCC's `--kill-at` exports undecorated; `link` would export such a row as written. `build_msvc.py` writes the `.def` `link` reads from each of them, every row as `External=Internal @ordinal`: the external name the GCC image exports (undecorated where `--kill-at` takes the `@N` off; `USBD.SYS`'s three quoted decorated names as `usbd.def` writes them), the routine's decorated name, and the ordinal the GCC image gives it (GNU `ld` numbers the exports in the order of their names: `PORTCLS.SYS` 1 to 4, `KS.SYS` 1 to 5, `USBD.SYS` 1 to 10). `WKLVLIB.SYS` and `WKLIBT.SYS` export by `__declspec(dllexport)` now, which under MSVC exports the decorated name; they get `.def` files of their own in `src/qa` (`level_lib.def`: `WkLevelAsk@0` at ordinal 1, the name the base build exports, `--kill-at` not being given there; `vmm_lib_lib.def`: `DllInitialize` at 1 and `WkltValue` at 2), and the `dllexport` is left out under `_MSC_VER`. Each image's export table is compared by name and ordinal (section 8).
- `scripts/check-imports.py` and every list in `scripts/imports` stay as they are. An MSVC image must pass the same list as the GCC image. A difference is a fault of the port unless section 8 explains it and the list's change is recorded with it.

### 4.8 The image's form

| GCC (`NT_DRIVER_LDFLAGS`) | MSVC 6.0 `link` |
|---|---|
| `--subsystem native:3.10`, OS version 3.10 | `/subsystem:native,3.10 /osversion:3.10 /driver` |
| `--entry _DriverEntry@8` | `/entry:DriverEntry@8` |
| `--image-base 0x10000` | `/base:0x10000` |
| section and file alignment 4096 | `/align:4096` and `/filealign:4096` (if `link` 6.00 refuses the second, the alignment it gives is recorded and NT 3.1's load is read with it) |
| relocations kept; no dynamic base, no NX flag | `/fixed:no`; `link` 6.00 sets neither flag |
| `--exclude-all-symbols` | no `/def`, no `__declspec(dllexport)`: no export table |
| `--no-insert-timestamp` | `link` writes a time stamp; `src/installer/pe_checksum.py` sets it to 0 and writes the checksum again, for every image (question 174) |
| `.bss` renamed `.data` in `WDMHOST.SYS` (NT 3.1's loader) | `/merge:.bss=.data`; the section table read to show no section marked uninitialized data |
| `-s` and `WDMHOST.SYS.dbg` | no `/debug`; `/map` writes `WDMHOST.map` beside the image in place of the `.dbg` file |
| `-nostdlib` | `/nodefaultlib` |

### 4.9 Assembly

`src/host/hmath.S` is GAS. It is written again in NASM syntax as `src/host/hmath.asm`, assembled with `nasm -f win32` as `vxd.asm` is, its routines unchanged, with the compiler's names of section 4.5 added beside the `whAll*` ones (question 172). `vxd.asm`, `vxd_plat.asm` and `vxd_plat31.asm` are NASM already and stay.

## 5. The GCC-only code and its MSVC form

Measured at `071e83f` with the pattern `__asm__`, `__attribute__`, `__builtin_`, `__atomic_`, `__sync_`, `_Static_assert`, `typeof`, `long long` or an `LL` suffix, `__GNUC__`, `__i386__`: 154 lines in 28 files of the kernel images (`src/kernel`, `src/host`, `src/include`) and 36 lines in 8 test-driver files of `src/qa`. `__fastcall`, which both compilers take, is not counted.

| Form | Lines (files) | Where | MSVC form |
|---|---|---|---|
| `__asm__` port I/O, `cli`/`pushf`/`popf`, `pause`, `cpuid` | 51 (8) | `pci_bus.c`, `vxd_loader.c`, `vxd_plat.c`, `wdmrtl.c`, `hkernel2.c`, `hlog.c`, `hpnp.c`; `hload.c` | `wkcc.h`'s routines (section 4.4); `pause` as `rep nop`, `cpuid` as its two bytes if `cl` 12.00 does not know the name |
| `__asm__("__imp__...")` names | 4 (3) | `pci_bus.c`, `hpnp.c` (`KeNumberProcessors`), `hload.c` (`IoCreateDevice@28`, `HalGetBusData@20`) | `KeNumberProcessors` as the 2000 DDK declares it, `extern PCCHAR KeNumberProcessors;` (`inc/wdm.h` line 111), which is what the code reads now through the import slot; whether the NT 4.0 DDK's `ntoskrnl.lib` resolves that name is read in step 1. `hload.c` takes the value the import slot holds: under a `dllimport` declaration `(PVOID)IoCreateDevice` is that value |
| `__attribute__` | 6 (4) | `wdm_bitmap.h` (`stdcall`), `wdmrtl.c` (`stdcall`, `fastcall`, `cdecl`), `vxd_mem.c` (`optimize`), `vxd_wdm.c` (`may_alias`) | `__stdcall`, `__fastcall`, `__cdecl`; `WK_NOINLINE_PATTERNS`, `WK_MAY_ALIAS` |
| `__builtin_va_*` | 21 (4) | `hkernel.c`, `hkernel2.c`, `hlog.c`, `host.h` | `<stdarg.h>`'s `va_list`, `va_start`, `va_arg`, `va_end` (a header of macros only) |
| `__builtin_offsetof` | 5 (1) | `vxd_irq.c` | `FIELD_OFFSET` |
| `__atomic_*`, `__sync_*` | 36 (10) | `control.c`, `nt_worker.c`, `pci_bus.c`, `portcls.c`, `remove_lock.c`, `nt_legacy.h`, `hkernel.c`, `hkernel2.c`, `hmain.c`, `hpnp.c` | `wkcc.h`'s interlocked forms |
| `_Static_assert`, `typeof` | 6 (2) | `vxd_irq.c`, `pci_bus.c` | `WK_STATIC_ASSERT`; the type named |
| `long long`, `LL` | 29 (14) | `wdmrtl.c`, `hmathc.c`, `htree.h`, `vxd_obj.c`, `vxd_sched.c`, `hkernel2.c`, `hkernel3.c`, `hbus.c`, `hmain.c`, `hwdm.c`, `pcevent.c` and three more | `WK_U64`, `WK_S64`, `WK_U64C`; `LONGLONG` where the DDK's type fits |
| `__GNUC__`, `__i386__` | 4 (2) | `wdm_bitmap.h`, `wdmrtl.c` | `_MSC_VER` and `_M_IX86` added beside them |
| `__SIZE_TYPE__` | 1 (1) | `wdmrtl.c` line 23 (not matched by the pattern above) | `unsigned int` under MSVC, the x86 size type |
| test drivers | 36 (8) | `edu_dma.c` (port I/O, 12), `seh_test.c` (`FS` and `CS`, 5), `wdm110_test.c` (13: `__imp__` names by a macro, a top-level `__asm__` block, `packed`), `scsi_registration.c`, `pe_entry.c`, `ks_pin_io.c`, `level_drv.c`, `usb_test_drv.c` | as above; `wdm110_test.c`'s top-level block becomes a `__declspec(naked)` routine, its `__imp__` names `extern PVOID _imp__Name` for undecorated names and the `.def`'s import library for decorated ones, `packed` a `#pragma pack(1)` |

Beyond these forms, the C99 the sources use, found by MinGW's `gcc` with `-Wdeclaration-after-statement -Wc90-c99-compat` over every file of `src/kernel` and `src/host` (syntax only, single run; `docs/testing/kernel-images-msvc.md`, section 3): designated initializers in `ks_connect.c` (4 lines) and `vxd_dma.c` (13), a flexible array member in `resident.c`, a declaration after a statement in `hload.c`, `hwdm.c`, `pcmidi.c` and `vxd_pnp.c` (one each), and a `//` comment in `pcwavert.h` (which MSVC 6.0 takes). MSVC 6.0 also refused, in the syntax pass, assignments between function pointers that `cl` reads as of different conventions (error C2152 in `usbd_legacy.c`, `vxd_file.c`, `vxd_hio.c`, `vxd_pnp.c`, `vxd_sched.c`, `vxd_wdm.c`; inferred, not read: the 2000 DDK's callback types carry no convention and the pass ran with `/Gd`). Each is written in the form MSVC takes, with no change of what the code does.

## 6. The MinGW DDK declarations

What the sources take from MinGW-w64's DDK and what takes its place:

- **`<ntifs.h>`**, through `nt_legacy.h`, for `NtWaitForSingleObject` and the declarations `ntddk.h` does not carry: the Windows 2000 DDK has no `ntifs.h` (the IFS kit's header). `nt_legacy.h` includes `<ntddk.h>` and declares the few names the sources use from `ntifs.h`, each with the Windows 2000 DDK's form or, where that DDK has none, WDK 7.1's `inc/ddk/ntifs.h` named with its SHA-256 (facts taken, no header copied).
- **`<wdm.h>` and `<ntddk.h>` together**: the Windows 2000 DDK's two cannot both be included (the syntax pass: error C2011 on every type both declare). The sources that include `<wdm.h>` while `nt_legacy.h` brings `<ntddk.h>` include `<ntddk.h>` alone, which declares every WDM name `wdm.h` does in that DDK.
- **`<usb.h>`** (an XP header name): the Windows 2000 DDK's `usbdi.h` and `usb100.h` in its place; `<usbdlib.h>` is in that DDK (`inc/ddk/wdm`).
- **The cancel-safe queue's types** (`IO_CSQ`, `IO_CSQ_IRP_CONTEXT`, the `PIO_CSQ_*` callback types, `IO_TYPE_CSQ`, `IO_TYPE_CSQ_EX`, `IO_TYPE_CSQ_IRP_CONTEXT`): not in the Windows 2000 DDK (they came with Windows XP's). `wdm_csq.h`, an SDK header, declares them when the DDK has not (`#ifndef IO_TYPE_CSQ_IRP_CONTEXT`), in WDK 7.1's layout (`inc/ddk/wdm.h`), so that a driver built against either kit sees one layout.
- **The interrupt-connection types** (`IO_CONNECT_INTERRUPT_PARAMETERS`, `IO_DISCONNECT_INTERRUPT_PARAMETERS`, `CONNECT_FULLY_SPECIFIED`): Windows Vista's, not in the 2000 DDK. `wdm_interrupt.h`, an SDK header, declares them when the DDK has not (`#ifndef CONNECT_FULLY_SPECIFIED`), the fully specified form in WDK 7.1's layout, the only form `interrupt.c` takes and the largest of the union.
- **`<stdint.h>`** (`wdm_bitmap.h`): not in MSVC 6.0. Under `_MSC_VER` the four types it takes are the compiler's own of the same widths.
- **`<ntimage.h>`**: not in the Windows 2000 DDK. `vxd_loader.c` and `hload.c` take the PE layouts from it; `src/kernel/wkpe.h`, a header of this repository, declares the structures they read (`IMAGE_DOS_HEADER`, `IMAGE_NT_HEADERS32` and the directories), from the PE and COFF specification, which `docs/references/README.md` names.
- **`<ks.h>`, `<ksmedia.h>`**: the Windows 2000 DDK's. `ks.h` declares its GUIDs as `EXTERN_C const CDECL GUID`, and only the user-mode `windef.h` defines `CDECL`; `wkddk.h` defines it empty under MSVC, which ignores a convention on data (warning C4229). The 2000 DDK's `ntddk.h` carries every name of its `wdm.h` but does not mark `wdm.h` read, so the `#include <wdm.h>` of `portcls.h` and of this repository's SDK headers would declare every type again; `wkddk.h` marks it read (`_WDMDDK_`) once `ntddk.h` is in.
- **`<portcls.h>`**: the 2000 DDK's declares the PortCls interfaces for C++ only: in C its interfaces carry no `IUnknown` methods in their tables and `IPortTopology` is an empty structure, which C does not take (read in step 2: errors C2078, C2059). Its `#include <punknown.h>` names a header the 2000 DDK as kept unpacked does not have; `src/kernel/msvc/punknown.h`, a header of this repository that only the MSVC build searches, declares the kernel-mode `IUnknown` as WDK 7.1's does. The C declarations of the interfaces `portcls.c`, `portcls_resources.c` and the host's `pc*.c` use (`IResourceList`, `IInterruptSync`, the port, miniport, stream, DMA channel, service group and event interfaces) are to be written as a header of this repository, `src/kernel/msvc/portcls.h`, from the interfaces' method order in WDK 7.1's `inc/ddk/portcls.h` and the public-domain mingw-w64 `portcls.h` the GCC build uses, as `src/host/pcwavert.h` does for the WaveRT names; `PORTCLS.SYS` and `WDMHOST.SYS` wait for it (section 11).
- **Pool tagging**: the 2000 DDK's `ntddk.h` sets `POOL_TAGGING` and maps `ExAllocatePool` to `ExAllocatePoolWithTag`, which the import lists do not hold; `wkddk.h` takes the mapping off under MSVC, so the untagged routine is called, as MinGW's DDK calls it.
- **`<srb.h>`, `<hidpi.h>`, `<hidusage.h>`, `<mmreg.h>`, `<initguid.h>`**: the Windows 2000 DDK's.
- **The inline routines MinGW maps to fast-call names** (`IoCallDriver` to `IofCallDriver` and the like): the Windows 2000 DDK maps them too; `nt_legacy.h` keeps undefining them and declaring the `stdcall` names every NT from 3.1 exports, as now.
- **`_NTOSKRNL_`, `_NTSYSTEM_`, `_NTHALDLL_`** (the VMM objects): the 2000 DDK's names for "this module is the kernel" are `_NTSYSTEM_` and `_NTHAL_`; the VMM flags set those.

Every file of `src/include` that a driver of another project includes (`wdm_*.h`, `protocol.h`, `wdm_target.h`) keeps building with GCC and with MSVC; the SDK's `libwinwdm` is made in both forms until step 7, then as `winwdm.lib` and `winwdm-vmm.lib`, the names the MSVC kits use, with the `.a` names left out of the SDK archive (question 177).

## 7. The steps

Each step is one commit or more, built on a Windows build host, and keeps the GCC build working.

1. **`wkcc.h`, `wkddk.h` (the names of section 6 that the kernel sources take from later DDKs), `build_msvc.py`; `libwinwdm`, `WINWDM.SYS` and the five `W1xx.SYS`.** The shared objects (`bitmap`, `memory`, `check`, `target`) and the NT backend. `hmath.asm` comes with step 3, the first image that calls a helper.
2. **`PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`.** Their exports through `link /def`.
3. **`WDMHOST.SYS`.** The 23 host files and the ten kernel files it reuses, `hmath.asm` and its test, `/merge:.bss=.data`.
4. **The NT test drivers** and the `lib /def` import libraries.
5. **The VMM objects, `coff_res.py`, JWlink on Windows; `WINWDM.386`, the five `W1xx.386`, `build/fsdiag/WINWDM.386`, `libwinwdm-vmm`.**
6. **The documents:** `README.md`, "Build on Linux" (the Windows step and its kits), `AGENTS.md` (the toolchain line, `-ffreestanding` and `-Werror` replaced by their MSVC forms), `docs/testing/build-reproduction.md` (the kits as section 2 names them; the binutils version kept as history), `docs/references/README.md`, `docs/legal-provenance.md`, `src/installer/cloud-build.sh`.
7. **GCC's kernel rules dropped**: the `$(CC32)` rules of the kernel images and the test drivers, `CROSS`, `DDK_INCLUDE`, `NT_DRIVER_LDFLAGS`, the `objcopy` and `dlltool` rules; the host tests and their GCC branch stay. Taken only when every image of steps 1 to 5 has passed section 8; if one has not, the step stops and the question goes to the maintainers (question 178).

## 8. How each step is checked

After each step, for each image the step builds:

- the build exits 0, with no warning (`/WX`);
- `make check` passes, run as now on the Linux host with the host compiler (the sources the GCC branch of `wkcc.h` serves);
- `check-imports.py` passes the image against the list the GCC image passes now, unchanged;
- the image's import table, name by name, and its export table, name and ordinal, are compared with the base build's (section 2); every difference is listed in the step's test record and explained, or the step is not done;
- the image's form: subsystem and its version, OS version, alignments, base, no section marked uninitialized data where NT 3.1 needs it, the checksum (`pe_checksum.py`), no time stamp;
- for the VMM images, `check-imports.py`'s VxD services, the same 66 as now, and the LE object table read for the resident layout of section 4.6;
- the MSVC forms tested on the Windows build host, by test programs `build_msvc.py` builds with MSVC 6.0 and runs (`src/qa/wkcc_test.c`, `src/qa/hmath_test.c`), the GCC branch being tested by `make check` only: each interlocked form of `wkcc.h` on 32-bit and pointer values, the value before and after, a compare-exchange that fails and one that succeeds; each `hmath.asm` helper against fixed vectors, results computed apart from the helpers (by the host's compiler on the Linux build host, written into the test as constants, so that the test never calls the code it checks to make its answers), at the boundaries (0, 1, the largest and smallest values, divisors above 32 bits, negative operands), and each helper's registers checked by its own contract, as `hmath.S` gives it: the stack helpers return in `edx:eax` and pop their 16 bytes, the shift helpers take `edx:eax` and `cl` and pop nothing; `whAlldvrm` and `whAulldvrm` also give the remainder in `ebx:ecx`, which is checked as output, not kept; every helper keeps `esi`, `edi` and `ebp`, every one but those two keeps `ebx`, and the stack pointer after each call is the one its contract gives;
- `coff_res.py`: an object it rewrites compared with what `objcopy` gives for the same object (section names, flags, the data, the zero-filled state, the relocations and symbols, section-relative ones included), and each refusal caught by an altered object made for it; the altered copies of the repository's own checks (`check-imports.py`'s 53 self-test cases) run as they run now (question 179).

The record of each step's readings is `docs/testing/kernel-images-msvc.md`, one section per step after its sections on the base build, the syntax pass and the C90 scan, each reading single.

## 9. Readings to repeat

A new compiler gives new code for every image; each guest reading of an image built by GCC says nothing about the image MSVC builds. None is taken by this record's steps (`AGENTS.md`; the guest work is queued, not run, by the lane): each goes into the shared guest queue as a job, `release_blocking` where a release task needs it, and the test record says "built, not read yet in a guest" until it is read.

- **NT 3.1, 3.5, 3.51 and 4.0:** `WINWDM.SYS` loads and its PCI test runs (`src/qa/RESULTS.md`, the NT rows); `WDMHOST.SYS` starts and hosts a driver: the bus test (`docs/testing/wdmhost-bus-drivers.md`), the WDM 1.10 surface (`docs/testing/wdmhost-surface.md`, `WKW110.SYS`), the USB bridge test (`WKUSBT.SYS`), the audio path through `PORTCLS.SYS` and `KS.SYS` (`src/qa/RESULTS.md`, the ES1370 and ICH rows), the target device notification and the level override (`docs/testing/wdm-110-notify.md`). NT 3.1 first, as rdc-usb-windows reads a driver built with MSVC 6.0 there first.
- **Windows 95:** `WINWDM.386` loads, the stage-2 readings (`docs/testing/vmm-stage-2.md`, `vmm-stage-2-names.md`), the file services (`vmm-file-services.md`), the libraries (`vmm-libraries.md`), the SEH load check (`vmm-seh-load-check.md`), the WDM 1.0 surface (`wdm-10-surface.md`), `USBD.SYS` before the table (`usbd-file-before-table.md`).
- **Windows 3.0, 3.1 and Windows for Workgroups 3.11:** the readings of `docs/testing/vmm-win3x.md`.
- **Smokes, before the rest:** NT 4.0 (`WDMHOST.SYS` starts and the bus test's tree is listed by `HOSTCTL tree`) and Windows 95 (`WINWDM.386` loads and its loader maps `WKLOADT.SYS`, `docs/testing/readme-results.md`): the short reading of a change suspected of breaking boot or install, which the lane asks for and does not run.

## 10. Questions

Each is taken by the recommended option under the maintainers' standing instruction, checked by an independent review, and recorded as delegated, not as the maintainers' pick.

169. **Where the kernel images are built.** (a) A Python script on a Windows build host calls MSVC 6.0, the DDKs, NASM and JWlink and writes the images into `src/build`; `make` keeps the host tests, the programs, the package and the media, and takes the images from there; (b) everything moved to Windows, GNU Make included; (c) MSVC 6.0 run under a compatibility layer on Linux, `make` kept as the only driver. **Recommended: (a)**: the smallest change that builds the images with the rdc-usb repositories' kits in their way; (b) can follow by a record of its own.
170. **Which kits build which image.** (a) MSVC 6.0 for every image; the Windows 2000 DDK's headers; the NT 4.0 DDK's import libraries for the NT 3.1 to 4.0 images, the Windows 2000 DDK's for the test drivers; (b) MSVC 6.0 with the NT 4.0 DDK's headers and this repository's own WDM declarations; (c) WDK 7.1's x86 compiler and headers. **Recommended: (a)**: the 2000 DDK's headers are the WDM declarations the code is written against now (`_WIN32_WINNT=0x0500`), rdc-usb-windows builds its WDM test driver with them, and the NT 4.0 libraries keep the link to names NT 4.0 exports; (b) means writing hundreds of WDM declarations; (c) is a kit for Windows XP and later systems.
171. **The default calling convention.** (a) `/Gz`, as the DDK, with `__cdecl` written where assembly, a table, the compiler's memory routines or variadic arguments fix it; (b) `/Gd`, as GCC, with every DDK routine and callback type the 2000 DDK leaves unmarked declared again. **Recommended: (a)**: the DDK's headers are written for it.
172. **`hmath.S`.** (a) Written again in NASM syntax; (b) MSVC `__declspec(naked)` routines in C. **Recommended: (a)**: NASM is in the build already and the routines stay instruction for instruction.
173. **The resident sections of the VMM objects.** (a) `coff_res.py`, doing what the `objcopy` rule does and refusing communal symbols and unknown sections; (b) `#pragma data_seg`, `bss_seg` and `const_seg` in each resident source. **Recommended: (a)**: the sources and the rule's meaning stay as they are, and the refusal makes a change of layout a build failure.
174. **The link time stamp.** (a) Set to 0 after the link and the checksum written again, for every image, as GCC's images have it now; (b) left as `link` writes it. **Recommended: (a)**: two builds of one source give the same bytes, which the comparison of each step relies on.
175. **JWlink on Windows.** (a) Built with Open Watcom 2 from https://github.com/JWasm/JWlink at commit `0613199039ec83adab3a9422523eabb991b7131b`, the revision the base build's VMM images are linked with, its hash recorded, and the GCC objects linked by it compared with the base build's image first; (b) the revision `README.md` names, `c1d62bc567324c144da7be7bab9d2bda96aa1bb3` of https://github.com/Baron-von-Riedesel/JWlink; (c) a binary from another source. **Recommended: (a)**: the linker of the images the port is compared with, from source, its own effect told apart from the compiler's.
176. **Where the compiler forms live.** (a) One private header, `src/kernel/wkcc.h`, a GCC branch for the host tests and an MSVC branch for the images; (b) `#ifdef`s in each file. **Recommended: (a)**.
177. **The SDK libraries' names.** (a) `winwdm.lib` and `winwdm-vmm.lib`, made by MSVC's `lib`, the `.a` files left out once GCC stops building images; (b) the `.a` names kept for MSVC archives. **Recommended: (a)**: the names MSVC users link; an SDK user of GCC can link a COFF `.lib` too.
178. **When the GCC build of the images goes.** (a) In a last step, once every image of steps 1 to 5 has passed section 8, the host tests staying on the host compiler; (b) image by image as each passes. **Recommended: (a)**: until then a step that fails can be compared with a working GCC image.
179. **What counts as the same image.** (a) The same import names (the unchanged list), the same exports by name and ordinal, the same image form of section 4.8, each difference listed and explained, and the MSVC forms tested on the build host (section 8); sizes and code may differ; the guest readings of section 9 queued, each image's tick waiting for them; (b) (a) and a guest reading before each step is called done. **Recommended: (a)**: the release's readings run in the release rounds (`AGENTS.md`, "How work is done"), and nothing is ticked before they are read.
180. **The C of the kernel sources.** (a) What MSVC 6.0 compiles, in every file built into an image; the host-only test files as they are; (b) the C99 the sources use, with a newer Microsoft compiler. **Recommended: (a)**: the kit the maintainers named, and the C99 forms are few (section 5).

## 11. Open points

- **What step 5 reads first**: JWlink with an MSVC object (section 4.6).
- **`link` 6.00 and `/filealign:4096`** (section 4.8).
- **`src/qa/pe_loader_matrix.py` and `wdm_coverage.py`** stay on MinGW tools: they reproduce recorded readings. They are moved to MSVC only if those readings are taken again.
- **The readings of section 9**, none taken by the port.
- **The C declarations of the PortCls interfaces** (section 6), which `PORTCLS.SYS` (step 2) and `WDMHOST.SYS` (step 3) wait for.
