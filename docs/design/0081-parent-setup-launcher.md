# 0081 - The parent SETUP.EXE of the release zip

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. The kit layout it serves, one zip with a Setup at its top like xHCI98's, is the maintainers' decision (maintainers); the wording of its messages is a draft.

The release zip `rdc-winwdm-<version>.zip` holds two installers, `NT3\SETUP.EXE` for Program Manager and `DESKTOP\SETUP.EXE` for the Explorer shell. A user had to know which to run. The zip's top now holds a `SETUP.EXE` that reads the system and starts the right one.

## 1. What it is

`src/gui/setup_launcher.c`, with its pure functions in `src/gui/setup_launcher.h`, built as `build/SETUP.EXE` by Open Watcom 2 with the run time of `src/rt`, like `KITCHK.EXE` (`src/mk/gui.mk`, `src/installer/build_w32.py`). A Win32 GUI program with no window: it shows a message box only for a refusal or a failure. Its subsystem version is 3.10, which `src/qa/check_media.py` holds, so Windows NT 3.1 loads it.

## 2. Version to edition

The system is read from `GetVersion` alone, which every target exports and which needs no `GetVersionEx`.

| `GetVersion` | System | Starts |
| --- | --- | --- |
| bit 31 clear, 3.10, 3.50, 3.51 | Windows NT 3.1, 3.50, 3.51 | `NT3\SETUP.EXE` |
| bit 31 clear, 4.0 | Windows NT 4.0 | `DESKTOP\SETUP.EXE` |
| bit 31 clear, 5.0 | Windows 2000 | `DESKTOP\SETUP.EXE` |
| bit 31 set, 4.0, 4.10, 4.90 | Windows 95, 98 (First and Second Edition), Me | `DESKTOP\SETUP.EXE` |
| bit 31 set, any other (Win32s on Windows 3.x reports 3.x) | not supported | message, exit code 1 |
| bit 31 clear, 5.1, 5.2 | Windows XP, XP x64, Server 2003 | `DESKTOP\SETUP.EXE`, which installs the kit and then runs the WPA and NDIS 6.20 Setup `DESKTOP\WPA\SETUP.EXE` when it is chosen (design record 0111, section 15). Until then the starter ran `DESKTOP\WPA\SETUP.EXE` alone here (design record 0036, section 3.13, question 854). |
| bit 31 clear, any other (Windows Vista and later, an unknown NT) | not supported | message, exit code 1 |

Windows 3.x cannot run a Win32 program at all, so its refusal is only the case of Win32s, where the program can run; the zip's `readme.txt` says the rest. The message names the systems the kit installs on. The host test `src/qa/setup_launcher_test.c` covers every row.

## 3. Which folder, which command line

- The child's path is built from the folder of the launcher's own file (`GetModuleFileNameA`), never from the current folder, and the child runs with its own folder as its working directory.
- The Windows NT 3.1 guest failed to start the existing NT3 installer through the parent. Pass the full, unquoted child path as `lpApplicationName` so process creation can find the image without parsing the first token of `lpCommandLine`. That token supplies the child's `argv[0]` and quotes the path only when it contains a space or tab. The original tail follows byte for byte, including the whitespace after the parent's program name.
- The launcher waits for the child and returns its exit code. Neither installer needs the launcher to have gone first: the NSIS installer reads its own folder, and the NT 3.x wizard copies from its own folder (records 0031 and 0036).
- Every `CreateProcessA` failure reports the decimal Win32 error code and the child path. The launcher formats the code directly with its existing imports.

## 4. Imports

Eleven names, listed in `scripts/imports/setup.exe.allow`: ten of `kernel32.dll` (`CloseHandle`, `CreateProcessA`, `ExitProcess`, `GetCommandLineA`, `GetExitCodeProcess`, `GetLastError`, `GetModuleFileNameA`, `GetModuleHandleA`, `GetVersion`, `WaitForSingleObject`; `GetModuleHandleA` is the GUI start-up of `src/rt`'s) and `user32.dll!MessageBoxA`. All are in the original Win32 API of Windows NT 3.1 and Windows 95. `scripts/imports/systems` holds no catalog for either system, so the list rests on the documented API and the check holds the image to the list exactly. `check_i386.py` passes on the image.

## 5. Tests and what is not read

The host test covers the version table, path construction, command-line quoting with and without whitespace in the child path, and forwarding an empty tail or a tail containing quotes. The guest readings of the zip (the first page of the right edition and a full install through the parent, on each system) are recorded in the "Guest readings" section of `releases/rdc-winwdm-1.2.md`. They were read on the zip of the release before its `licenses` folder gained `wpa_supplicant.txt`; that change alters no binary, so the readings hold for the released zip.

## Open items

None.
