# The supplicant's port: the library, its link and its imports

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was built and read for design record 0036, section 7, step 4 and section 6's R2 and R7 (roadmap task 6.9; question 496), on the build host only. No guest was read: the port's guest readings are R4, R7, R8 and R10 of that record, task 6.9-R, and R7 is read here from the export tables alone.

## 1. What the port is

The port is the Win32 side of `src/wpa/port`, wpa_supplicant 2.12's unchanged PSK sources (`src/wpa/upstream`) built with it: the door client `wkwpadr.c` and its header, which carry the supplicant's queries, sets, sends, the epoch and the events over the door of `include/wknwpaif.h`; `wkwpapk.c`, the Packet32 names `driver_ndis.c` calls over that door; `wkwpaev.c`, the reader thread over `Wait` that turns the door's events into the supplicant's, in place of `ndis_events.c`; `wkwpal2.c`, `l2_packet` over `Send`; `wkwpaos.c`, `os.h`'s functions over `LocalAlloc` and the system's time, and `os_get_random` over `CryptAcquireContextA` and `CryptGenRandom` found at run time with `GetProcAddress` and no fallback: a call that fails, or either name missing, sets `WKWPA_INFO_NO_RANDOM` and no WPA or WPA2 handshake begins (section 3.10); `wkwpaws.c`, failing socket names for `eloop_win.c`; `wkwpactl.c`, the control interface's backend with no pipe; `wkwpaw32.c`, the door's Win32 binding; and `wkwpahelp.c`, the GCC helpers of section 2. The Win32 configuration `wkwpacfg.h` is force-included in every file and `wkwpaws.h` additionally in `eloop_win.c`; `stdio.h` and `ctype.h` in the same folder stand ahead of MinGW's own, so that the C library names stay on the run time of `src/rt`. `driver_ndis.c`'s code that turns Windows XP's Wireless Zero Configuration off is compiled but never reached: it loads `wzcsapi.dll`, which none of these systems has, at run time, and the upstream file is left unchanged.

## 2. The library's compiler

Open Watcom 2 does not compile the 59 files: compiled in its C99 mode with the port's configuration, 56 of the 59 fail, with 432 errors, on zero-length arrays (many inside unions, `src/common/ieee802_11_defs.h`), GNU named variadic macros (`src/utils/wpa_debug.h`) and enumerations declared before their definition. Question 496 is decided by the maintainers for (b): the library is built with the i686 MinGW-w64 GCC freestanding, with no C library or compiler library of GCC's, to COFF objects in an archive that Open Watcom 2's linker links into the supplicant's programs, which stay Open Watcom programs.

The kit, as recorded for the build host: Ubuntu's `gcc-mingw-w64-i686-win32` 13.2.0-6ubuntu1+26.1, `binutils-mingw-w64-i686` 2.45.90.20260125-1ubuntu1+13.3 and `mingw-w64-i686-dev` 13.0.0-2ubuntu1. SHA-256: the gcc driver `adac5e5dd0cc701ad89a45d5fe36d56656b85d30d8e0df1f61c614fd4ed6041d`, `cc1` `f299e251e15ca2573ce4819ed4ca66008647b404bd232e6d4788805a182f8506`, `ld.bfd` `84b8daf967f5f7b4d829278873666c77924f64e4ad6080502247886f3484da45`, `ar` `c39a56509b0a5eb225a7231a634e2f82721b5972bb2f206e9eea52e1a81bc26c`.

`mk/wpaport.mk` builds `build/wpa/libwkwpa.a` with `i686-w64-mingw32-gcc -std=gnu99 -O2 -ffreestanding -fno-builtin -fno-stack-protector -mincoming-stack-boundary=2 -fno-asynchronous-unwind-tables -fno-ident -include wpa/port/wkwpacfg.h` (and `-Irt`): the 50 upstream sources of `files.txt` (with `-w`), the 11 port sources of `WPA_PORT_SRC` and the run time's `rtstr.c`, `rtconv.c`, `rtfmt.c`, `rtfile.c`, `rtw32.c`, `rtwpa.c` and `rtfd32.c` (with `-Wall -Wextra -Werror`), archived with `i686-w64-mingw32-ar`. The C library names the library calls (string, memory, ctype, conversion, formatted output into buffers, `qsort`, `rand`, the descriptors) are supplied by the run time's own files, the new ones `rt/rtwpa.c` (the classifications, `strtol`, `qsort`, `rand`, `sscanf`), `rt/rtfd32.c` (`open`, `close`, `fdopen`, `fputc`, `putchar`, `abort`) and `rt/rtfmt32.h` (`vsnprintf` and the bounded formatter, with C99's return value on truncation); `vsnprintf` implements the flags `- 0 + space #`, a width and precision with `*`, the lengths `h hh l ll z` and the conversions `d i u x X o c s p %`. The compiler helpers GCC emits are `wkwpahelp.c`'s: `__divdi3`, `__udivdi3`, `__moddi3`, `__umoddi3`, `__divmoddi4` and `__udivmoddi4` in C over 32-bit shifts and subtraction, and `__chkstk_ms`, the stack probe, in assembly touching each 4 KB page below the stack pointer and preserving `ecx`.

The build runs a check: `i686-w64-mingw32-nm -u` over the archive, minus every name the archive defines, must leave only `__imp__<name>@<n>` names. It passes: 45 such names remain, all Win32 DLL imports.

## 3. Host tests

- `build/rt_wpa_test` (the run time's additions, `qa/rt_wpa_test.c`): `vsnprintf`'s truncation and return value and each conversion and length used, the classifications over all 256 values, `strtol`'s bases and limits, `qsort`, `rand`, `sscanf`, and `wkwpahelp.c`'s division against the host's 64-bit arithmetic over edge and random values: 7393 checks, 0 failures.
- `build/wpaport_test` (the door client, `qa/wpaport_test.c`): 139 checks, 0 failures; its altered copies `qa/wpaport_alter.py`: 29 altered copies of the door client, 29 caught (36 with those of the event queue, 36 caught). Among them: a reply of the common header alone, which the doors give for an early failure (`WKN_WPA_REPLY`), read for its result, so that a refused open answers its reason, a reset is retried and an epoch's end begins a new epoch; an adapter read again from the door's list when it returns (`WkWpaLinkRefresh`), found by its permanent address, its number and current address possibly changed, the served adapter's record following it; a withdrawal and a return latched together (`WAS_WITHDRAWN` and `RETURNED`) applied as the removal, then the arrival, and a return followed by a withdrawal that holds now as the removal alone; the arrival given to wpa_supplicant only once the door's list holds the returned adapter, tried again every second until then (`wkwpaev.c`, not run on the host); and a Query's or Set's answer that the miniport completed, `WKN_WPA_NDIS`, read by `PacketRequest` as a success only with `NDIS_STATUS_SUCCESS` (`WkWpaLinkSucceeded`, `WkWpaLinkSetStatus`).
- `build/rt_test` (the run time's existing tests against the replacement formatter: `WK_RT_HOST` selects `rtfmt32.h`): 75 checks, 0 failures.

## 4. WPACHECK.EXE: the link and its checks

`installer/build_wpalib.py` builds the run time with `build_w32.py`'s `W32` class, compiles `qa/wpa_check.c` with Open Watcom 2 and links `build/WPACHECK.EXE` as `gui.mk`'s `W32_CON` does, with the run time's console start-up and `wkrt32.lib`, `build/wpa/libwkwpa.a`, and the `advapi32` import library (`kernel32` the linker's `system nt` adds). wlink reads the GNU archive and resolves the `__imp__` names from Open Watcom's import libraries: the map names 68 modules, 7 from the run time, from `wkrt32.lib`, `libwkwpa.a`, `kernel32.lib` and `advapi32.lib`. `installer/check_rt.py` (with `--library libwkwpa.a`) passes the map, and `scripts/check-imports.py` passes the image's list `scripts/imports/wpacheck.exe.allow`: 48 imports, all of KERNEL32 and ADVAPI32.

## 5. R2: the imports on NT 3.1 and Windows 95 RTM

Every row of `wpacheck.exe.allow` is read against the export tables of Windows NT 3.1's and Windows 95 RTM's KERNEL32.DLL, ADVAPI32.DLL and USER32.DLL; each name below is exported by both systems' named DLL.

| Name | NT 3.1 | 95 RTM |
|---|---|---|
| `advapi32.dll!RegCloseKey` | yes | yes |
| `advapi32.dll!RegCreateKeyExA` | yes | yes |
| `advapi32.dll!RegDeleteKeyA` | yes | yes |
| `advapi32.dll!RegDeleteValueA` | yes | yes |
| `advapi32.dll!RegEnumKeyExA` | yes | yes |
| `advapi32.dll!RegEnumValueA` | yes | yes |
| `advapi32.dll!RegOpenKeyExA` | yes | yes |
| `advapi32.dll!RegQueryValueExA` | yes | yes |
| `advapi32.dll!RegSetValueExA` | yes | yes |
| `kernel32.dll!CloseHandle` | yes | yes |
| `kernel32.dll!CreateEventA` | yes | yes |
| `kernel32.dll!CreateFileA` | yes | yes |
| `kernel32.dll!CreateThread` | yes | yes |
| `kernel32.dll!DeleteCriticalSection` | yes | yes |
| `kernel32.dll!DeviceIoControl` | yes | yes |
| `kernel32.dll!EnterCriticalSection` | yes | yes |
| `kernel32.dll!ExitProcess` | yes | yes |
| `kernel32.dll!FreeLibrary` | yes | yes |
| `kernel32.dll!GetCommandLineA` | yes | yes |
| `kernel32.dll!GetCurrentThreadId` | yes | yes |
| `kernel32.dll!GetFileAttributesA` | yes | yes |
| `kernel32.dll!GetFileSize` | yes | yes |
| `kernel32.dll!GetLastError` | yes | yes |
| `kernel32.dll!GetProcAddress` | yes | yes |
| `kernel32.dll!GetStdHandle` | yes | yes |
| `kernel32.dll!GetSystemTime` | yes | yes |
| `kernel32.dll!GetTickCount` | yes | yes |
| `kernel32.dll!GetVersion` | yes | yes |
| `kernel32.dll!InitializeCriticalSection` | yes | yes |
| `kernel32.dll!LeaveCriticalSection` | yes | yes |
| `kernel32.dll!LoadLibraryA` | yes | yes |
| `kernel32.dll!LocalAlloc` | yes | yes |
| `kernel32.dll!LocalFree` | yes | yes |
| `kernel32.dll!LocalReAlloc` | yes | yes |
| `kernel32.dll!ReadFile` | yes | yes |
| `kernel32.dll!ResetEvent` | yes | yes |
| `kernel32.dll!SetConsoleCtrlHandler` | yes | yes |
| `kernel32.dll!SetEvent` | yes | yes |
| `kernel32.dll!SetFilePointer` | yes | yes |
| `kernel32.dll!SetLastError` | yes | yes |
| `kernel32.dll!Sleep` | yes | yes |
| `kernel32.dll!SystemTimeToFileTime` | yes | yes |
| `kernel32.dll!VirtualAlloc` | yes | yes |
| `kernel32.dll!VirtualFree` | yes | yes |
| `kernel32.dll!WaitForMultipleObjects` | yes | yes |
| `kernel32.dll!WaitForMultipleObjectsEx` | yes | yes |
| `kernel32.dll!WaitForSingleObject` | yes | yes |
| `kernel32.dll!WriteFile` | yes | yes |

The media for both R2 and R7 are in the build host's media folder:

| Medium | File in the media folder | SHA-256 |
|---|---|---|
| NT 3.1 Workstation | `usb-dev/winnt3x-4/winnt31-wks-3.10.511.1.iso` | `ee2a27153c0942b6b82f9b15145f3b7eaa34b331add1d077cc6f8d69b9223c0b` |
| Windows 95 RTM OEM | `usb-dev/win9x/win95-rtm-oem.iso` | `4cf4dc217b52338482d4a50997ac107abe63156bfe00bc65998124d265bcbace` |

Both medium hashes were recomputed with `certutil -hashfile <iso> SHA256`.
The DLLs were extracted again, their hashes recomputed, and their export
names read again: all 48 imports are present on both systems, and neither
ADVAPI32 exports either random-source name. The extracted files are:

| System | Member in the medium | Expanded DLL | Bytes | SHA-256 of the DLL |
|---|---|---|---|---|
| NT 3.1 | `I386\KERNEL32.DL_` | `KERNEL32.DLL` | 351300 | `640af46e83aafb1d75f6cd5de9a603fd1a9ac878e51f65586a706f6036ba156f` |
| NT 3.1 | `I386\ADVAPI32.DL_` | `ADVAPI32.DLL` | 257156 | `143285c00de713b9b95dbd8a59db8eb5cb780088e7ed79584a0cffaafc992ebc` |
| NT 3.1 | `I386\USER32.DL_` | `USER32.DLL` | 257396 | `a2908597e1cb49c8fb5a18d24206bd5c740f0b50e83d825d56e74d8ef62c27fe` |
| 95 RTM | `WIN95\WIN95_11.CAB`, member `kernel32.dll` | `kernel32.dll` | 411136 | `fb1a1fd3964711aced753c6fb921023066579c792be42ec3b30da4d20f372888` |
| 95 RTM | `WIN95\WIN95_11.CAB`, member `advapi32.dll` | `advapi32.dll` | 13824 | `3f5fa2a030f5c6d4f047658efded2bb5db83d433116f642e1ab00ef85d4a7acd` |
| 95 RTM | `WIN95\WIN95_11.CAB`, member `user32.dll` | `user32.dll` | 44544 | `3ae9886657bc4ab0f761ee5554645202fbf9806d27b22c2f4edb2c8621f235f2` |

Commands used, with `<nt31-iso>` and `<w95-iso>` standing for the media files
above and the directory placeholders for untracked extraction folders:

```text
certutil -hashfile <nt31-iso> SHA256
certutil -hashfile <w95-iso> SHA256
7z e <nt31-iso> I386/KERNEL32.DL_ I386/ADVAPI32.DL_ I386/USER32.DL_ -o<nt31-dir> -y
7z e <w95-iso> WIN95/*.CAB -o<cab-dir> -y
7z e <cab-dir>/WIN95_11.CAB kernel32.dll advapi32.dll user32.dll -o<w95-dir> -y
```

All CABs are kept together so the extractor can follow the cabinet set,
including `PRECOPY2.CAB`. The CFFILE entries in `WIN95_11.CAB` name all
three DLLs. From `<nt31-dir>`, the compressed NT members are expanded with:

```text
expand KERNEL32.DL_ KERNEL32.DLL
expand ADVAPI32.DL_ ADVAPI32.DLL
expand USER32.DL_ USER32.DLL
```

The original reading used the untracked helpers `pe_exports.py` and
`r2_check.py`; both were read for this record. The PE reader checks the MZ
and PE signatures, i386 machine and PE32 optional header, locates the export
directory through the first data directory, maps RVAs through the section
table's virtual addresses and raw offsets, and prints each ASCII name from
the export name pointer table. It does not load or execute a DLL. Its command
form is `python -B <export-reader> <dll>`, once for each of the six expanded
DLLs in the table. The R2 helper applies that same reader to each DLL and
compares every `module!name` row in `scripts/imports/wpacheck.exe.allow`
against the named module's exports on each system; for R7 it checks
`CryptAcquireContextA` and `CryptGenRandom` in each ADVAPI32 table. The
repeated reading used the same PE reader and comparisons on the fresh
extractions. Neither helper records the original extraction commands; the
commands above are the repeated extraction, not a recovered command log.

## 6. R7: the random source, from the export tables

Neither system's ADVAPI32 exports `CryptAcquireContextA` nor `CryptGenRandom`: NT 3.1's ADVAPI32 has 279 exported names and Windows 95 RTM's 200, and neither holds a name with "Crypt" in it. So on these two systems the supplicant's run-time lookup finds no random service, `WKWPA_INFO_NO_RANDOM` is set, and no WPA or WPA2 network is joined; open and WEP networks still are, as section 3.10 has it. This is an export-table reading only; the R7 guest reading is still owed, and whether a later update adds the service is not read.

## 7. The source: wpa_supplicant 2.12

The upstream files were first taken from wpa_supplicant 2.11 and then replaced by those of 2.12, the latest release (`docs/legal-provenance.md`, "The supplicant": the archive, its SHA-256 and each file's two hashes). The 50 source files of the PSK build are the same list in both, from 2.12's own `Makefile` with the same configuration; the headers they include are 113, six new and two gone. Of the files the port's own code meets, `src/drivers/driver_ndis.c` gains one refusal (a key set with `KEY_FLAG_NEXT` answers -1) and `src/utils/os.h` changes only its `TEST_FAIL` definitions; `src/l2_packet/l2_packet.h`, `src/utils/eloop_win.c` and `src/drivers/driver_ndis.h` are unchanged. Everything of sections 2 to 6 was built and run again on 2.12's files: `build/wpa_crypto_test` 45 checks, 0 failures, and its altered copies 11 of 11 caught; the library's undefined-names check passed; `build/rt_wpa_test` 7393 checks, `build/rt_test` 75 and `build/wpaport_test` 110, each 0 failures, and the port's altered copies 18 of 18 caught; `build_wpalib.py` linked `WPACHECK.EXE` with `check_rt.py` and `check-imports.py` passing, and `check-imports.py --report` names the same 48 imports as the list of section 5, so section 5's reading holds for it. The counts of section 3 are those of this last run.

## 8. Not read

No guest: the port's readings are R4, R7, R8 and R10 of record 0036, owed as task 6.9-R. The event reader's queue and the hand-over at its end are host-tested by `build/wpaev_test` (562 checks, 0 failures, a loss of the backlog among them keeping the withdrawals and returns it discards or could not queue; its altered copies are among the 36 of `qa/wpaport_alter.py`, 36 caught). The rest of the Win32 files (the thread calls themselves, the command queue, the door's Win32 binding) are held by the compile and link checks only, not run. The host tests above are host-only; the library's undefined-names check and the link's checks are the build's.
