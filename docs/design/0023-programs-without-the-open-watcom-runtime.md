# 0023 - The Win16 and Win32 programs without Open Watcom's runtime

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review of the record against the code in `dev` agreeing once the windowed start-up's command tail was fixed (section 11) and its wording mended where task 0.11 had overtaken it (`AGENTS.md`, "How work is done"). A later change is agreed once an independent review agrees it. Its two questions, 131 and 132 of `docs/roadmap.md`, are decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 9), not as the maintainers' picks.

## 1. What this record is

Roadmap task 0.10: the Win16 and Win32 programs rebuilt without Open Watcom's runtime (maintainers: "Rebuild without it (Recommended)"; roadmap question 17), "as rdc-usb-dos writes its own helpers", by "a design record first, listing each program's calls into the runtime ... and what replaces each, the Win16 start-up included; each rebuilt program checked to link nothing of Open Watcom's library and read on its guests". This is that record. It lists each program's calls (section 3), the run time written for this project that replaces them (section 4), how the build links it and checks the link (section 5), the import lists it changes (section 6), and how it is tested (section 8). One NT 3.51 QEMU smoke reading is recorded in section 8.3; the task stays open for the remaining guest readings.

Open Watcom stays the toolchain of these programs (roadmap question 8, decided (a): "Open Watcom for building only"): its compilers `wcc` and `wcc386`, its linker `wlink`, its librarian `wlib` and its resource compiler `wrc`, with the headers of its `h`, `h/nt` and `h/win` folders and the import libraries of its `lib286/win` and `lib386/nt` folders (section 5.3). What is no longer linked is its runtime: the C library, the start-up objects and the compiler's helper routines.

## 2. What it rests on

- **This repository** at `33c28af` (`dev`), the base of this record's branch. The programs and their build: `src/mk/gui.mk` (SHA-256 `88f4b9c548ca4127780ca6f6a0020a4a037f5eb9d08cdaf7870851055f47cb03` at the base), `src/installer/build_gui.py` (`3f1e90977228bd8855364438accea15919eb06669396c151d4cb26255962826a`), `src/mmdrv/wdmwave.lnk`, the sources each names under `src/gui`, `src/qa` and `src/mmdrv`.
- **The toolchain** of `docs/testing/build-reproduction.md`, section 1: Open Watcom 2 at commit `7fc05beace33da698a26e252e02c639c6e470620`, its `binl64` tools; NASM 3.01 of `docs/testing/vmm-stage-2.md`, section 1, for the three assembly files of section 4.
- **The linker's systems** `windows`, `nt`, `nt_win` and `nt_dll`, read in that tree's `binl64/wlink.lnk`: each names its library folders, its format and, for Win32, the import libraries `kernel32`, `user32`, `gdi32`, `advapi32`, `comdlg32`, `ole32`, `oleaut32`, `winspool`, `shell32`, `uuid` and `comctl32`; `windows` names `windows` and `option stack=8k, heapsize=1k`.
- **rdc-usb-dos**, `docs/legal-provenance.md` ("Nothing of its library is read or copied; this repository's helpers are written new") and its `scripts/build.ps1`, which compiles with `-zl` and `-s` and links with `option nodefaultlibs`: the method taken here.
- **The Win16 start-up interface,** from Wine (`https://github.com/wine-mirror/wine`, commit `a79470449d0388ed3b5ff7975a4cefd6a3d80a2a`), read as interface documentation (`AGENTS.md`, "Third-party material and provenance"), nothing copied: `dlls/krnl386.exe16/task.c` (SHA-256 `fa88dfbf464a5abafa08a5b2973d876c5184db6f48f301d91917fc4a7afb26b6`), `InitTask16` (603-658): the instance data written at offset 0 of the program's data segment, BX and CX on entry taken as the stack and heap sizes, and on return "ax 1 if OK, 0 on error; cx stack limit in bytes; dx cmdShow parameter; si instance handle of the previous instance; di instance handle of the new task; es:bx pointer to command line inside PSP", BX `80h` for an empty command line and otherwise past the blanks after it; `dlls/krnl386.exe16/krnl386.exe16.spec` (`8d799b701d1cf16d4e882b5e354dc6e357056d4adcd83e629571dc4b33b02075`), `WaitEvent` KERNEL.30 and `InitTask` KERNEL.91; `dlls/user.exe16/user.exe16.spec` (`d873fa88079c4f922cbba2fb3a75f40e2ff23b4d56434b0f4326169397539e32`), `InitApp` USER.5.
- **MS-DOS's functions,** from Ralf Brown's Interrupt List, release 61, part B (`inter61b.zip`, SHA-256 `713e9e218eda694ed2bac8d5f02378f935f3e3132b79c92c44c14101e76b88a7`, `http://www.cs.cmu.edu/~ralf/interrupt-list/inter61b.zip`): INT 21h functions `1Ah`, `2Fh`, `39h` to `43h`, `4Ch`, `4Eh`, `4Fh` and `56h`; for `4Eh`, "all files with at MOST the specified combination of hidden, system, and directory attributes will be returned", and the FindFirst data block (table 01626): the attribute at `15h`, time `16h`, date `18h`, size `1Ah`, the name at `1Eh` (13 bytes).
- **The compiler's helper names and registers** (section 4.7), read from `wcc386`'s output with `wdis`: the call sites of `__U8D`, `__U8M` and `__U8LS` in `src/mmdrv/wdmwave.c`, `__I8D` in `src/qa/hostctl.c`, `__CHP` and `IF@DSIN` in `src/qa/wave_client.c`, as rdc-usb-dos read its helpers. Nothing of the compiler's library was read.

## 3. Each program's calls into the runtime

Read by compiling every program as its build does, with `-zl` (no default library named in the object) and `-s` (no stack checks, which call the library), and linking it with no runtime and `option undefsok`: each name the linker reports undefined (`W1028`) is a call into the runtime, or a name the compiler's objects ask for to bring in a start-up. The script and its output: `docs/testing/programs-runtime.md`, section 2. The names are the linker's (`_` after a function's name, before a variable's).

| Program | Built by | Start-up names asked for | Runtime calls |
|---|---|---|---|
| `WIN3/SETUP.EXE`, `WIN3/UNINST.EXE` (Win16) | `build_gui.py` | `_wstart_` | `access`, `chdir`, `mkdir`, `rmdir`, `remove`, `rename`, `_dos_getfileattr`, `_dos_findfirst`, `_dos_findnext`, `_dos_findclose`, `fopen`, `fclose`, `fread`, `fwrite`, `fgets`, `fprintf`, `memcmp`, `strcat`, `strcmp`, `strcpy`, `stricmp`, `strlen`, `strrchr` |
| `WIN3/INFO.EXE` (Win16) | `build_gui.py` | `_wstart_` | none |
| `W16CHECK.EXE` (Win16, QA) | `gui.mk` | `_wstart_` | `fopen`, `fclose`, `fgets`, `fprintf`, `fputs`, `strcat`, `strcmp`, `strlen`, `strncmp` |
| `NT3/SETUP.EXE`, `NT3/UNINST.EXE` | `build_gui.py` | `_wstart_` | as `WIN3/SETUP.EXE`, less `fgets`, `fprintf` and `rename`, with `memset` |
| `NT3/INFO.EXE` | `build_gui.py` | `_wstart_` | `memchr`, `memcpy`, `memset`, `strlen`, `strncmp`, `strnicmp`, `strrchr` |
| `NT3/NTSVC.EXE` | `build_gui.py` | `_wstart_` | none |
| `KITCHK.EXE` | `gui.mk` | `_wstart_` | `fopen`, `fclose`, `fprintf`, `memset`, `strcpy`, `strncmp`, `strrchr` |
| `UNTEST.EXE`, `PMCHECK.EXE`, `HDALOAD.EXE`, `W9DEVS.EXE`, `ICHWAVE.EXE`, `PCTEST.EXE`, `VENDTEST.EXE`, `NTCHECK.EXE` (QA) | `gui.mk` | `_wstart_` | among `fopen`, `fclose`, `fflush`, `fprintf`, `fputs`, `fread`, `sprintf`, `memcmp`, `memset`, `strcat`, `strcmp`, `strcpy`, `strlen`, `strncmp`, `strrchr`, `strstr` (each program's list in the testing record) |
| `HOSTCTL.EXE` | `gui.mk` | `_cstart_`, `__argc` | `printf`, `sprintf`, `fopen`, `fclose`, `fread`, `fwrite`, `fgets`, `fputs`, `fflush`, `fseek`, `ftell`, the stream variable `__iob` (`stdout`), `malloc`, `free`, `atoi`, `atol`, `strtoul`, `abs`, `toupper`, `memcmp`, `memcpy`, `memmove`, `memset`, `strcat`, `strchr`, `strcmp`, `strcpy`, `stricmp`, `strlen`, `strnicmp`, `strrchr`, `strstr`; helpers `__I8D`, `__CHP`, `IF@DSIN` |
| `LOADTEST.EXE` (QA) | `gui.mk` | `_cstart_`, `__argc` | `printf`, `fopen`, `fclose`, `fread`, `fseek`, `ftell`, `malloc`, `memset`, `stricmp` |
| `WAVETEST.EXE` | `gui.mk` | `_cstart_`, `__argc` | `printf`, `fopen`, `fclose`, `fwrite`, `malloc`, `free`, `atoi`, `atol`, `abs`, `memset`, `stricmp`; helpers `__CHP`, `IF@DSIN` |
| `QAAGENT.EXE` (QA) | `gui.mk` | `_cstart_` | `memset`, `sprintf`, `strlen`, `strrchr` |
| `WDMWAVE.DLL` | `gui.mk` | `__DLLstart_` | `memset`; helpers `__U8D`, `__U8M`, `__U8LS` |

55 names in all, the four start-up names among them. The headers `<stdio.h>`, `<io.h>`, `<direct.h>` and `<dos.h>` are where the programs found the stream, folder and search functions; `<string.h>`, `<stdlib.h>` and `<ctype.h>` (which `<windows.h>` already includes for Win32) declare the rest.

## 4. What replaces each

The run time of the project's own, `src/rt`, written for this repository. The programs keep their calls; where they included `<stdio.h>` they include `src/rt/wkrt.h`, and the `<io.h>`, `<direct.h>` and `<dos.h>` lines go (the only change to their sources). `wkrt.h` declares the streams (`FILE` is its own), `printf`, `fprintf`, `sprintf`, `vsprintf`, `remove`, `rename`, the folder functions and `struct find_t`; it keeps the compiler's `<string.h>` and `<stdlib.h>` for the prototypes of the string and conversion functions, and its `<stddef.h>` and `<stdarg.h>`, headers of declarations and macros.

### 4.1 The Win16 start-up (`rtstart16.asm`)

The entry point, `_wstart_`. With BX and CX as the loader left them (the stack and heap sizes), it calls KERNEL's `InitTask`; on AX zero it ends with MS-DOS function `4Ch`, code `FFh`. It then copies the command tail from ES:BX into its own buffer in the data segment, without the blanks before it and up to the CR, a zero byte or the tail's length byte at ES:`80h`, and ends it with a zero byte, so that `WinMain`'s `lpCmdLine` holds what was typed (`WkRemoveLauncher` compares it with `/cleanup`); calls `WaitEvent(0)` and USER's `InitApp(hInstance)` (on zero, function `4Ch` code `FFh`); calls `WinMain(hInstance, hPrevInstance, lpCmdLine, nCmdShow)` with DI, SI, the buffer and DX; and ends with function `4Ch` and `WinMain`'s value. It holds the first 16 bytes of the data group free for `InitTask`'s instance data, in a segment `_NULL` of class `BEGDATA` that the linker places first in `DGROUP` (read in each Win16 map: `_NULL BEGDATA DGROUP 0001:0000 00000010`).

### 4.2 The Win32 start-ups (`rtstart.c`)

One source, compiled three times, each object named to the linker with `option start`:

- **Windowed** (`-dWK_GUI`), `_wstart_`: `WinMain(GetModuleHandleA(NULL), NULL, <the command line after the program's name and the blanks after it, untouched; the name ends at the first blank outside double quotes, as `argv[0]` does in `WkSplitArgs`, so a name with a quoted part anywhere in it is passed over whole (`WkCmdTail`, `rtargs.c`; section 11)>, SW_SHOWNORMAL)`, then `ExitProcess` with its value. `SW_SHOWNORMAL` and not the launcher's show command: the programs had no `GetStartupInfoA` among their imports, and Windows gives a program's first `ShowWindow` the show command of the process's start-up information where its launcher gave one, as Microsoft's documentation of `ShowWindow` has it [not read in a guest here] (only `src/gui/gui.c` uses the value, in its one `ShowWindow` of the main window).
- **Console** (`-dWK_CONSOLE`), `_cstart_`, with the variable `_argc` (the linker's `__argc`): `WkSplitArgs` (`rtargs.c`) splits `GetCommandLineA()` into `argv` by the rules of Microsoft's documentation of its C run time, "Parsing C command-line arguments" (not held here): the program's name, `argv[0]`, runs to the first blank outside double quotes, its quotes dropped and nothing else special in it (a path may hold quoted parts); each later argument is delimited by blanks, double quotes group, two double quotes inside a quoted part give one, 2n backslashes before a double quote give n and the quote opens or closes a part, 2n+1 give n and a literal quote, other backslashes are literal. One block from `malloc` holds the vector and the text, `argv[argc]` NULL; `ExitProcess(main(argc, argv))`.
- **DLL** (`-dWK_DLL`), `_WkStartDll@12`: returns `LibMain(module, reason, reserved)`, `WDMWAVE.DLL`'s own entry, as the runtime's start-up called it. It defines `__DLLstart_`, an empty function never called, because the DLL's object asks the linker for that name. `src/mmdrv/wdmwave.lnk` names the entry (`option start='_WkStartDll@12'`).

The start-ups set no floating-point control word: the processor's is the one Windows gives each thread.

### 4.3 Strings and conversions (`rtstr.c`, `rtconv.c`)

`memset`, `memcpy`, `memmove`, `memcmp`, `memchr`, `strlen`, `strcpy`, `strcat`, `strcmp`, `strncmp`, `stricmp`, `strnicmp`, `strchr`, `strrchr`, `strstr`, `toupper`, `tolower` (`rtstr.c`, Win16 and Win32), with the C standard's meanings; `stricmp`, `strnicmp`, `toupper` and `tolower` fold ASCII letters only, as the programs compare file names, keys and switches. `strtoul` (bases 0 and 2 to 36, `0x` and a leading `0` read for base 0, the value saturating at `0xFFFFFFFF` with `errno` not kept, since no program reads it), `atol`, `atoi`, `abs` (`rtconv.c`, Win32 only).

### 4.4 Formatted output (`rtfmt.c`)

`vsprintf`, `sprintf`, `fprintf`, and `printf` on Win32. What the programs' format strings use, counted in their sources: the flags `-`, `0`, space and `+`, a width (a number or `*`), a precision on `%s`, the length `l` (`h` read and ignored), and `d`, `i`, `u`, `x`, `X`, `s`, `c`, `p` and `%`; `%p` prints eight upper-case hexadecimal digits; an unknown conversion is copied as written. No floating-point conversion: no program formats one. Decimal digits come from subtracting powers of ten and hexadecimal from 16-bit halves, so that the 16-bit build needs none of the compiler's long arithmetic helpers.

### 4.5 Streams (`rtfile.c`)

`fopen` (modes `r` and `w`, each with `b` or `t`; `a` and `+` refused, as no program uses them), `fclose`, `fread`, `fwrite`, `fgets`, `fputs`, `fflush`, `fseek`, `ftell`, `ferror`, `feof`, over the platform's handle functions (section 4.6). At most eight streams are open at once. A stream reads or writes, never both. Text mode writes `\n` as CR LF; reading, it drops CR and ends at `^Z`, as MS-DOS text files have it. Writes go to the handle at once (no buffer to flush); reads go through a 512-byte buffer, and a large binary read goes to the caller's buffer directly. On Win32, `stdout` and `stderr` are text streams on `GetStdHandle`'s handles, opened at first use and never closed.

### 4.6 Files, folders and the heap

| Function | Win32 (`rtw32.c`, `rtpath32.c`, `rtren32.c`, `rtfind32.c`, `rtmem32.c`) | Win16 (`rtw16.c`, through INT 21h in `rtint16.asm`) |
|---|---|---|
| open (read; create or truncate) | `CreateFileA` (`GENERIC_READ`, share read and write, `OPEN_EXISTING`; `GENERIC_WRITE`, share read, `CREATE_ALWAYS`) | `3Dh` (AL 0, read, compatibility sharing); `3Ch` (CX 0) |
| read, write, seek, close | `ReadFile`, `WriteFile`, `SetFilePointer`, `CloseHandle` | `3Fh`, `40h`, `42h`, `3Eh` |
| `remove`, `rename` | `DeleteFileA`, `MoveFileA` | `41h`, `56h` |
| `access(path, 0)` | `GetFileAttributesA` | `4300h` |
| `mkdir`, `rmdir`, `chdir` | `CreateDirectoryA`, `RemoveDirectoryA`, `SetCurrentDirectoryA` (the drive changes with the path; on Win16 it does not, as MS-DOS's `3Bh`) | `39h`, `3Ah`, `3Bh` |
| `_dos_getfileattr` | `GetFileAttributesA`, the low six bits; on failure `GetLastError()` | `4300h`; on failure AX |
| `_dos_findfirst`, `_dos_findnext`, `_dos_findclose` | `FindFirstFileA`, `FindNextFileA`, `FindClose`; an entry with a hidden, system or folder attribute the search did not ask for is skipped, as MS-DOS's `4Eh` does; the name copied (up to 259 characters); on failure `GetLastError()` (18, no more files, as MS-DOS's), and a first search whose every entry is skipped closes its handle | `4Eh`, `4Fh` into the caller's `struct find_t`, laid out as MS-DOS's data block and used as the disk transfer area, the program's own area (`2Fh`) put back (`1Ah`) after each call; on failure AX |
| `malloc`, `free` | `VirtualAlloc` (`MEM_RESERVE` and `MEM_COMMIT`) and `VirtualFree`, one block each: the call the runtime made for its heap, so that no new import is asked of the systems; the programs that use it ask for a few large blocks | not used |

`WkInt21` (`rtint16.asm`, `__cdecl`) loads AX, BX, CX, DX, SI, DI, DS and ES from a structure, issues INT 21h, stores the registers and flags back and returns the carry. Windows 3.x passes a protected-mode program's INT 21h to MS-DOS, translating its selectors. The runtime it replaces imported no `DOS3Call` (KERNEL.102; the lists drafted from its images), so it is taken to have issued INT 21h itself [inferred: its code was not read]. DS and ES are always loaded with a valid selector, the segment of the pointer passed or of the structure.

### 4.7 The compiler's helpers (`rthelp32.asm`)

Named and called as `wcc386` calls them (section 2), every other register and the floating-point control word kept: `__U8M` (EDX:EAX times ECX:EBX, the low 64 bits), `__U8D` (EDX:EAX divided by ECX:EBX, unsigned, the quotient in EDX:EAX and the remainder in ECX:EBX; two `DIV`s for a 32-bit divisor, shift and subtract otherwise), `__I8D` (the same, signed: the quotient toward zero, the remainder with the dividend's sign), `__U8LS` (EDX:EAX shifted left by EBX's low six bits), `__CHP` (ST(0) rounded toward zero, before the `FISTP` that follows each call) and `IF@DSIN` (ST(0) replaced by its sine, `FSIN`, whose range is below 2^63 in magnitude; the programs' arguments, a tone's phase over a test's frames, are far inside it). The 16-bit programs call no helper (`check_rt.py` finds none, section 5.2).

## 5. The build

### 5.1 Compiling and linking

`src/mk/gui.mk` builds the run time: `build/rt/wkrt32.lib` (`rtstr`, `rtconv`, `rtfmt`, `rtfile`, `rtargs`, `rtw32`, `rtpath32`, `rtren32`, `rtfind32`, `rtmem32`, `rthelp32`) and `build/rt/wkrt16.lib` (`rtstr`, `rtfmt`, `rtfile`, `rtw16`, `rtint16`) with `wlib`, one module per object, so that a program takes only the modules it calls; the start-ups `gui32.obj`, `con32.obj`, `dll32.obj` and `gui16.obj`. The run time is compiled with `-zl -s -wx -we -os`. Every program is compiled with `-zl -s` added to its flags and linked with `option nodefaultlibs`, its start-up first, its objects, and the run time's library; the Win16 programs keep `option stack=16000` and `version=3.0`, and the linker's `windows` system its `heapsize=1k`. The target `rt` builds the run time and `package` depends on it; `make check` builds and runs `build/rt_test` (section 8.1); `gui` runs `build_gui.py` after `kernel` and `rt` (for a build host without NSIS); `rt-check` runs section 5.2's check over every program. Each link writes a map: `build/<NAME>.map`, and `build/obj/<WIN3|NT3>/<ROLE>/link.map` for `build_gui.py`'s.

### 5.2 The check (`src/installer/check_rt.py`)

Reads each map, its paths taken from `src` (`--root`): every module listed must be an object file under `src/build` (this build's own) or a module of `wkrt32.lib` or `wkrt16.lib` there; a module of any other library, or an object from anywhere else (a compiler's start-up object, say), is a fault; and a library in "Libraries Used" other than those two may give no module (an import library gives imported names only). Prints one line per map, exits 1 on a fault. Its self-test (`selftest`, seven cases: a clean map, a module of the compiler's library, a start-up module of a library, a start-up object, a library of the run time's name from elsewhere, an object of another build, a file that is no map) runs under `make check`.

### 5.3 What of Open Watcom is still in the images

Nothing of its library, by section 5.2's check. The import libraries contribute the imported names. The images carry what the linker itself writes: the headers, the relocations, and the 14-byte MS-DOS stub before the "This is a Windows ... executable" message (read at offset `40h` of the rebuilt `WIN3/SETUP.EXE`, `NT3/SETUP.EXE` and `KITCHK.EXE`), and the resources `wrc` compiles from `src/resources/gui.rc`. How these sit beside the licence is the maintainers' to judge (`docs/legal-provenance.md`); this record states them.

## 6. The import lists

With the runtime gone, the programs import less: its start-up, heap, console and exception handling took names the programs do not. The eleven lists of the programs built with Open Watcom (`nt3-info.exe`, `nt3-setup.exe`, `nt3-uninst.exe`, `nt3-ntsvc.exe`, `kitchk.exe`, `hostctl.exe`, `wavetest.exe`, `wdmwave.dll`, `win3-info.exe`, `win3-setup.exe`, `win3-uninst.exe`) are redrafted with `check-imports.py --report` from the rebuilt images. Every row of a redrafted list is a row of the same list before, but one: `kernel32.dll!ReadFile` in `kitchk.exe.allow` and `wavetest.exe.allow`, which the stream module brings although those two programs only write; `ReadFile` is a row of `nt3-setup.exe.allow` and the other lists drafted from the runtime-linked images. So no name new to the lists is asked of NT 3.1 to 4.0 or Windows 3.0 (the counts per list: `docs/testing/programs-runtime.md`, section 4).

## 7. What changes, what stays

- **New:** `src/rt` (`wkrt.h`, `rtstr.c`, `rtconv.c`, `rtfmt.c`, `rtfile.c`, `rtargs.c`, `rtw32.c`, `rtpath32.c`, `rtren32.c`, `rtfind32.c`, `rtmem32.c`, `rtw16.c`, `rtstart.c`, `rtstart16.asm`, `rtint16.asm`, `rthelp32.asm`); `src/installer/check_rt.py`; `src/qa/rt_test.c` (`RTTEST.EXE` and `build/rt_test`) and `src/qa/rt_host` (`names.h`, `wkos.c`).
- **Changed:** `src/mk/gui.mk` and `src/installer/build_gui.py` (section 5.1); `src/installer/release.py`, whose source archive now holds `src/rt`; `src/mmdrv/wdmwave.lnk` (the entry); the include lines of `src/gui/ini.c`, `install.c` and of fourteen programs of `src/qa`; the eleven import lists and `scripts/imports/README.md` (section 6).
- **Stays:** every program's code but its includes; Open Watcom as the toolchain. Task 0.11 has since removed the imported `bin/` (recorded in `releases/1.1-pre.md`) and changed `README.md`'s licence sentence as question 131 has it.
- **Behaviour that differs from the runtime's,** none of it used by the programs as read: ASCII-only case folding; `strtoul` without `errno`; `stdout` unbuffered; eight streams; no `a` or `+` modes; `%p` as eight upper-case digits; no floating-point formatting; the Win32 windowed start-up's `SW_SHOWNORMAL`; no stack checks (`-s`); a heap of one `VirtualAlloc` per block.

## 8. How it is tested

### 8.1 On the build host

- The build of every program with the run time, `make rt-check` (`check_rt.py` over the 23 maps it named then; the target names 25 now, `GATETEST` and `STRMTEST` added since, which that reading does not cover), `make imports` and `check-imports.py` over `build/NT3` and `build/WIN3`, `make check`: `docs/testing/programs-runtime.md`, section 3.
- `RTTEST.EXE` (`src/qa/rt_test.c`), a Win32 console program linked with the run time alone: the string and conversion functions, the formatter, the argument splitting (each rule of section 4.2) and the windowed start-up's command tail (section 11), the helpers (64-bit division, remainder, product and shift with operands above 32 bits, signed division, truncation of positive and negative values, the sine), the streams in text and binary mode (CR LF written, CR dropped on reading, `fgets` across a short buffer, `fseek` and `ftell` across the read buffer, refused modes), the folder functions and the search's attribute filter, a search with every entry filtered out included; run on the build host, a Windows machine of today (not a target system), and with four altered copies of the run time, each of which it must fail.
- The same test under `make check` (`build/rt_test`): built with the host's C compiler, 32-bit, from the run time's portable files (`rtstr.c`, `rtconv.c`, `rtfmt.c`, `rtfile.c`, `rtargs.c`) under renamed names (`src/qa/rt_host/names.h`) over POSIX files (`src/qa/rt_host/wkos.c`), without the folder functions; the helpers there are the host compiler's, so only the Win32 build reads `rthelp32.asm`.
- `NE` header fields of the rebuilt Win16 programs beside `bin/`'s: the flags, heap, stack and expected Windows version the same.

### 8.2 What the host shows of the programs

`HOSTCTL.EXE`, `LOADTEST.EXE` and `WAVETEST.EXE` run on the build host (the start-up, `argv`, `printf`), and `WAVETEST driver WDMWAVE.DLL` loads the DLL through its new entry and calls its `wodMessage` and `widMessage`. The windowed programs are not run on the host: Setup and Uninstall change the system they run on.

### 8.3 Not read: the guests

Task 0.10 asks each rebuilt program "read on its guests". One is read: Setup and Uninstall of `NT3` through the six targets on NT 3.51 in QEMU, single reading (`docs/testing/programs-runtime.md`, section 7). The rest are left for the release's guest rounds: Setup, Info and Uninstall of `WIN3` on Windows 3.0 and 3.1 in 386 enhanced mode and Windows for Workgroups 3.11 (the start-up, the command line `/cleanup`, `SYSTEM.INI`'s edit through the streams, the folder's search and removal); of `NT3` on NT 3.1 and 4.0, and its Info on NT 3.51 (and Info on Windows 95); `KITCHK.EXE` and `W16CHECK.EXE` as `src/qa/RESULTS.md` runs them; `HOSTCTL tree` and `WAVETEST play` with `WDMWAVE.DLL` on NT 4.0 with the driver host.

## 9. Questions

131. **`README.md`'s licence sentence on the runtime** ("The Windows applications link the Open Watcom runtime."), once the programs are rebuilt. (a) Keep it while `bin/` holds the programs as placed, which link the runtime, and change it in the commit that replaces them (task 0.11 or 7.2), with the wording a draft for the maintainers: "The Windows applications are built with Open Watcom's compilers and linker and link none of its library."; (b) change it now; (c) keep it for good. **Recommended: (a)**: the sentence is true of the files `README.md` points users at until those are replaced, and the wording is the maintainers'. **Decided** under the maintainers' standing instruction: (a); delegated; the wording a draft.
132. **Where the run time lives.** (a) `src/rt`, a folder of its own, named in `AGENTS.md`'s layout; (b) inside `src/gui`; (c) beside each program. **Recommended: (a)**: three parts link it (`src/gui`, `src/qa`, `src/mmdrv`), and the build fragment that builds it (`mk/gui.mk`) is shared already. **Decided** under the maintainers' standing instruction: (a); delegated.

## 10. Open points

- The guest readings of section 8.3.
- Task 0.11 has made question 131's change to `README.md`'s sentence and removed the imported `bin/`; `licenses/Open-Watcom.txt` stays, and whether that notice stays is the maintainers' (`docs/legal-provenance.md`).
- GCC's runtime library notice for `WDMHOST.SYS`'s `libgcc`, the last part of task 0.10's text, is added in `licenses/GCC-runtime-library-exception.txt` by this branch (`docs/legal-provenance.md`).

## 11. The windowed start-up's command tail

An independent review of this record found that the windowed start-up (`rtstart.c`) ended the program's name at the first closing double quote when the command line began with one: for `"kit folder"\NTSVC.EXE install` it gave `WinMain` `\NTSVC.EXE install`, which `src/gui/service_tool.c` refuses, where the console start-up's `WkSplitArgs` ends `argv[0]` at the first blank outside double quotes. The tail is now `WkCmdTail` (`rtargs.c`, declared in `wkrt.h`), which passes leading blanks, the name by `argv[0]`'s rule and the blanks after it, and gives the rest untouched; `_wstart` calls it. `rtargs.c` is in `wkrt32.lib` already, so the windowed programs take it from there; the Win16 start-up, which reads MS-DOS's command tail, is not changed. `rt_test` checks eight tails (a name alone, a name and its argument, a name quoted whole, a name with a quoted part first and in the middle, the tail's own quotes and backslashes kept, leading and trailing blanks, an unclosed quote, an empty line), and three altered copies of `rtargs.c` fail it (`docs/testing/programs-runtime.md`, section 9).
