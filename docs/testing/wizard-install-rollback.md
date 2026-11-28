# The wizards' install rollback: host test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 7.4, the `src/gui` wizards' optional NDIS component: the failure paths of Setup's install and of its rollback, and the uninstaller's handling of the NDIS host, read by `src/qa/install_rollback_test.c` on the build host. Sections 2 to 4 were run first, when the component copied three images into the kit's `NDIS` folder; section 6 is the run after it was changed to place each file where its loader looks (design record 0031, section 3.5; questions 294, 295 and 298), and supersedes the case counts before it. Section 7 covers the NT wizard's Add/Remove Programs entry (task 0.10-R, design record 0054). The host tests exercise the source. Section 5 lists the limits of the earlier reading.

## 1. What it ran on

The host's GCC under WSL, 32- and 64-bit, with `-std=c89 -pedantic -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin`; `-fno-builtin` is needed because the test supplies the run time's `fopen`, `fread`, `fwrite`, `remove` and the directory calls itself. `make check` builds the same source with its own flags (`-std=c11 -Wall -Wextra -Werror -O2`), through the four rules `src/mk/gui.mk` adds.

The test reads `src/gui/install.c` into its own translation unit after `src/qa/install_host/shim.h`. The shim declares the names the file takes from `kit.h`, `rt/wkrt.h` and the Windows and DOS headers, with the two include guards its headers would set, and stands in for the disk: files, folders, streams, and the Windows calls the file makes. `WK_INSTALL_TEST_WIN32` selects the file's Win32 branch, as `wcc386` builds it with `-bt=nt`; without the define the Win16 branch is compiled, as `wcc` builds it with `-bt=windows`. Each branch is built plain and with `-DWK_NDIS`, as `build_gui.py` builds them.

Open Watcom 2, the kit the wizards ship with, compiled `src/gui/install.c` in the same four configurations (`wcc -bt=windows -ml -zw -2` and `wcc386 -bt=nt -3r`, each with and without `-dWK_NDIS`, `-zl -s` and the same include paths as `build_gui.py`): exit 0 each. The file's changed declaration order and its new guard are therefore accepted by the compiler that builds the wizards.

## 2. What was read

`WkInstall` runs over a fake disk holding the installation files in the folder `GetModuleFileName` names and an otherwise empty `WINDOWS` folder. One failure is injected, and the run's cleanup is read: the files it removed, the folders it named for removal, and whether the NDIS folder was named at all. `WkInstall` must report failure and show one message in every case but the two that succeed.

| Case | Injected failure | Cleanup read |
|---|---|---|
| kit copy fails | writing `WINWDM.SYS`/`.386` into the kit folder | no file removed; only the kit folder named |
| marker fails | creating `KIT.ID` | the three kit files removed; only the kit folder named |
| registration fails | `WkService`/`WkEditVxd` returns false | the marker and kit files removed; no group made; only the kit folder named |
| group fails | `WkGroup` returns false when making the group | the group and driver registration taken back; marker and kit files removed; only the kit folder named |
| install succeeds | none | nothing removed; the kit files and marker present; no `NDIS` folder made |
| registration fails, NDIS unticked, or with the flag in a plain build | as above, `ndis` false or the define absent | the NDIS folder is not named |
| kit copy fails, NDIS ticked | writing the kit image | the NDIS folder is not named before it is made |
| marker fails, NDIS ticked | creating `KIT.ID` | the NDIS folder is not named before it is made |
| registration fails, NDIS ticked | `WkService` returns false | the three NDIS files removed, the `NDIS` folder removed, then the kit files and folder |
| NDIS copy fails | writing `WKNDIS3.SYS` | only the NDIS file already written is removed and the `NDIS` folder, then the kit's |
| NDIS folder fails | `mkdir` of the `NDIS` folder | the folder is not named; only the kit's cleanup |
| install succeeds, NDIS ticked | none | the three NDIS files are in place; nothing removed |

## 3. Observed

The four builds all printed "all checks passed" and exited 0: 7 cases in each plain build and 11 in each `WK_NDIS` build. The strict compile gave no warning.

## 4. The altered copy

The copy is `src/gui/install.c` as the previous commit had it, before the guard: the Win32 branch with `-DWK_NDIS`, compiled with the same test and flags. It compiled, and the test then failed: 7 of the 11 cases and 8 checks, exit 1. The failing cases were the kit copy, marker, registration and group failures, the kit copy and marker failures with NDIS ticked, and the NDIS folder failure. The last failed because the cleanup named an `NDIS` folder the run had not made; the others because it named the folder from unused stack where the run never reached it, NDIS unticked included. The four passing cases were the two successful installs and the two whose failure came after the folder was made (the NDIS copy failure and the registration failure with NDIS ticked).

## 5. Not read

- A linked wizard. The four wizards were not linked or run; the test compiles their `install.c` alone, so the page in `gui.c`, the resources and the link are outside it.
- A guest. Nothing was installed or uninstalled on any system; the components page, the NDIS folder as Windows sees it, a file in use during removal and the messages shown are not read.
- The fake disk is not DOS or NT: it compares paths without case and removes a folder only when it holds no file, but it has no share modes, no 8.3 names, no path-length errors and no DOS error codes.
- The Explorer installer's own paths, recorded in `docs/testing/installer-compile-check.md`.

## 6. After the component placed the host in the system's DRIVERS folder

What changed in `src/gui/install.c`: with `WK_NDIS`, the Win32 branch copies `OEMSETUP.INF`, `WKNDIS3.SYS` and `WKNDIS31.SYS` into the kit's `NDIS` folder, then the host: it refuses a `WKNDIS.SYS` already in the Windows folder's `SYSTEM32\DRIVERS` (the install then fails and rolls back, its message naming the file), writes the host whole as `WKNDIS.TMP` in the `NDIS` folder, and moves it into `DRIVERS` with `MoveFileExA` and no flag, which does not replace a file that is there, so that a host that appears after the check is refused too. The rollback deletes the staged copy, and the host only where the run moved it. After a successful install with the component it shows one message saying how to add the adapter. The uninstaller removes the NDIS files before the Program Manager group and `UNINST.EXE`, the host first and only when the kit's `NDIS` folder holds `OEMSETUP.INF`, the INF after it, so that a file in use leaves the kit able to run its uninstaller again. The Win16 branch no longer takes `WK_NDIS`: a compile given it stops with an `#error` (question 298), so `src/mk/gui.mk` builds three configurations, not four.

The test's fake disk now has room for 24 files (16 before), seeds `OEMSETUP.INF` beside the setup program, moves a file as `MoveFileExA` does (never over a file there unless asked to replace it), and can fail a removal, fail a move, or make a file appear when another is opened for writing. The host's path, under the test's fake Windows folder, is `SYSTEM32\DRIVERS\WKNDIS.SYS`. The cases changed or added, in the `WK_NDIS` Win32 build:

| Case | Injected failure | Read |
|---|---|---|
| registration fails, NDIS ticked | `WkService` returns false | 8 files removed: the marker, the three kit files, the three NDIS files and the host this run placed; the `NDIS` folder named before the kit folder |
| NDIS copy fails | writing `WKNDIS3.SYS` | 5 files removed (the marker, the kit files and `OEMSETUP.INF`); the host neither reached nor named |
| install succeeds, NDIS ticked | none | the INF and both translators in the `NDIS` folder, no host there, the host in `DRIVERS`; one message, naming the network settings |
| host already in DRIVERS (new) | a `WKNDIS.SYS` seeded in `DRIVERS` | the install fails; the seeded host kept and not removed; 7 files removed; the driver never registered; the one message names the host already there |
| host copy fails (new) | writing `WKNDIS.TMP` | no host and no staged copy left, none removed; 7 files removed; both folders named |
| host appears before the move (new) | a `WKNDIS.SYS` appears in `DRIVERS` when `WKNDIS.TMP` is opened | the install fails; that host kept and not removed; the staged copy removed (8 files removed); the message names the host already there |
| host move fails (new) | the move into `DRIVERS` fails | no host left and none removed; the staged copy removed; the general message |
| rollback, host in use (new) | registration fails and removing the host fails | the install fails with the host, `KIT.ID`, `UNINST.EXE` and `OEMSETUP.INF` kept; `WkUninstall` then removes the host and both folders |
| uninstall with NDIS (new) | none: install with NDIS, then `WkUninstall` | the host removed from `DRIVERS`, the three NDIS files removed, the `NDIS` and kit folders gone |
| uninstall keeps a foreign host (new) | install without NDIS, a `WKNDIS.SYS` then seeded in `DRIVERS` | uninstall succeeds and keeps the host it did not place |
| uninstall, host in use, then retry (new) | removing the host fails once | the first uninstall fails with `UNINST.EXE`, `KIT.ID` and `OEMSETUP.INF` kept and the group not removed; the retry succeeds, removes the host, and both folders go |

Observed, under WSL with the host's GCC, as section 1 builds it (`-std=c89 -pedantic -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin`), 64- and 32-bit: the Win32 `WK_NDIS` build passed 19 cases, the plain Win32 and the plain Win16 builds 7 each, every run exit 0. `make check` (section 1's own flags) ran the three builds with the same results.

Eight altered copies of `install.c`, each compiled with the `WK_NDIS` Win32 test and run, each failed it (exit 1):

| Altered | Cases failing |
|---|---|
| the move replaces a host that is there (`MoveFileExA` with flag 1) | host appears before the move |
| the rollback deletes the host whenever the `NDIS` folder was made | host already in DRIVERS; host appears before the move |
| the uninstaller deletes the host without the INF's mark | uninstall keeps a foreign host |
| the host placed in the `NDIS` folder | registration fails, NDIS ticked; install succeeds, NDIS ticked; host already in DRIVERS; host appears before the move; host move fails; uninstall, host in use, then retry; uninstall with NDIS |
| no message after an install with the component | install succeeds, NDIS ticked |
| the staged copy left on a failure | host appears before the move; host move fails |
| the group removed before the NDIS files | uninstall, host in use, then retry |
| the rollback goes on after the host's removal fails (the early return dropped) | rollback, host in use |

Single runs, host only: nothing was installed or uninstalled in a guest, and section 5's limits stand; the fake disk also has no `DRIVERS` folder of a system's own, no read-only system folder, and no move across volumes.

## 7. Add/Remove Programs on NT 4.0 and later (task 0.10-R, design record 0054)

The four configurations of the install rollback host test were built with
the Makefile's flags under WSL. The rebuilt tests passed 7 cases for Win16
and 10, 22 and 32 for Win32 plain, with NDIS and with NDIS and WPA,
respectively. In each Win32 configuration, the fake registry recorded no
Add/Remove Programs calls on NT 3.51 or with a
Windows 95 version value. On NT 4.0 it recorded two terminated strings,
including the quoted uninstaller path under a Windows directory with a
space, and deletion on uninstall. A later NT version also registered
the entry, and an absent key did not prevent uninstall. An injected failure opening the key or writing either
value rolled back the kit. Failed key deletion retained the kit for
uninstall and the retry succeeded. An altered copy with the NT-family
check removed failed the Windows 95 assertion.

The plain NT kit built through `build_msvc.py` with MSVC 6.0 and Open
Watcom 2. The import check passed for all ten kit files and the three
probes. For the plain Setup and Uninstall executables, the check used
copies of their package lists with the four WPA-only imports removed:
`RegEnumKeyExA`, `RegOpenKeyExA`, `GetExitCodeProcess` and
`WaitForSingleObject`. The NT 4.0 emulator readings are pending.
