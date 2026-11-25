# The wizards' install rollback: host test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 7.4, the `src/gui` wizards' optional NDIS component: the failure paths of Setup's install and of its rollback, read by `src/qa/install_rollback_test.c` on the build host. It is a host test of the source, not a run of the wizards: nothing was linked into a wizard, installed or run in a guest (section 5).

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
