# WPA installer: host test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0036, sections 3.6, 3.8 and 3.13: the desktop component and
standalone setup for Windows 95 and NT 4.0. Host-only, not read in a
guest. R10 of that record still owes the guest reading. Approval of the inventoried installer and user-guide wording is recorded
in roadmap question 566.

## What changed

`wpasetup.nsi` installs over a kit, taking `InstallLocation` from the kit's
uninstall key or the default Windows kit folder; it requires the kit's NDIS
INF only on Windows 95 and NT 4.0, where the door is in `WKNDIS.SYS`, and
only the kit on 98, ME and 2000, whose door is its own file. NT 3.1, 3.5 and 3.51 are refused before copying anything: the NT
3.x wizard writes no `WdmKit` uninstall key. Its supplicant component is a
later step. Other unsupported systems are also refused. Existing WPA
files, the shortcut, saved settings, RunServices value or uninstall entry
are refused so rollback cannot erase an earlier installation. It writes its
uninstaller first, then copies the programs and registers the service or
RunServices value, shortcut and uninstall entry. NT registration delegates
the saved key's security descriptor to `WKWPASVC.EXE reg`; setup does not
create that key with inherited permissions on NT. The programs' contract
requires `reg` to undo its own changes on failure and `unreg` to exit 0
when nothing is registered. Setup marks registration only after `reg`
returns 0. Failed cleanup clears its started flag before aborting, so
`.onInstFailed` does not attempt cleanup a second time.

Failure takes back those steps. Failed service removal keeps the programs
and uninstaller for retry. Removal stops the NT service first, and on
Windows 95 ends the running window program as a shutdown does
(`WM_ENDSESSION` to its window class), waiting up to ten seconds for it and
keeping the files for a retry if it stays; it then deletes the
saved networks and removes only the supplicant. The supplicant uninstaller
resolves the kit folder from the kit uninstall key's `InstallLocation`, falling
back to the Windows WINWDM folder, and uses its NDIS and WPA subfolders even
when Add/Remove runs it without `_?=`. In-use executables may need
a restart to finish deletion. The kit's removal and NDIS cleanup run the
supplicant uninstaller before taking back their own components and stop if
it fails. After the child uninstaller returns successfully, or if it was
absent, both paths delete the WPA uninstaller and setup and remove the
empty WPA folder. These blocks exist only with `WITH_WPA`; the plain and
NDIS-only builds carry none of them (record 0031). These are source properties, not observed Windows installation
results. The Windows 95 background program's lifetime during removal has
not been read.

The desktop section exists only with both defines and is off by default.
The selection callback clears it when NDIS is unticked only on Windows 95
and NT 4.0, and leaves it on 98, ME and 2000, where NDIS is not required.
`/WPA` without selected or installed NDIS is refused in initialization on
Windows 95 and NT 4.0 and proceeds over the kit alone on 98, ME and 2000.
After the NDIS
section runs, WPA setup skips copying and launching its child and prints a
detail message if the kit's `NDIS\OEMSETUP.INF` on NT 4.0 or
`NDIS\WKNDIS95.INF` on Windows 95 is absent; on 98, ME and 2000, whose door
is its own file, it proceeds over the kit alone. A child setup
failure reports failure without rolling back WDM or NDIS, deletes the
child setup with `/REBOOTOK` and removes its empty WPA folder. The advisory
probe removes both enclosing quotes from a quoted NT service `ImagePath`
before taking its basename for probing. The probe scans NT NDIS-group
services' image basenames, Windows 95 network
class string values (including the default value) and their Ndi subkeys,
and the kit's NDIS folder. Windows 95 probes both the system folder and
its drivers subfolder. The kit search skips `WKWPA.EXE` and `WKWPASVC.EXE`. It
checks each image separately, never loads one, and changes only the section
description. Unreadable images count as no match. This cheap search is not
an exhaustive driver inventory or proof that a driver implements the OIDs.
The 98, ME and 2000 protocol doors belong to a later installer.

## Commands and observations

Commands are from the repository root. GCC compiled the host detector and
its file-interface comparison image. Successful compiler commands produced
no output. The comparison image uses the host runtime, not `src/rt`.

| Command | Last output line or result |
|---|---|
| `gcc -Isrc/wpa -std=c99 -O2 -Wall -Wextra -Werror src/qa/wpadet_test.c src/wpa/wpadet.c -o src/build/wpadet_test.exe` | No output; exit 0. |
| `./src/build/wpadet_test.exe` | `wpadet_test: passed` (exit 0). |
| `gcc -Isrc/rt -Isrc/wpa -std=c99 -O2 -Wall -Wextra -Werror src/wpa/wpadet_main.c src/wpa/wpadet.c -o src/build/wpadet_cli_host.exe` | No output; exit 0. |
| `python3 tests/test-check-nsis.py` | `FAILED (errors=7)`; temporary-directory access failed before the tests ran. |
| `python3 src/installer/check_nsis.py --dummy` | `PermissionError`; temporary-directory access failed before compiler checks. |
| `python3 src/qa/wpadet_alter.py --cc gcc` | `PermissionError`; temporary-directory access failed before compilation. |
| `python3 src/qa/wpadet_cli_test.py src/build/wpadet_cli_host.exe` | `PermissionError`; temporary-directory access failed before the cases ran. |

The following retries execute the same tracked scripts with newly created
directories inheriting permissions. They change no source file. Set `TMP`
and `TEMP` to the existing `src/build` folder before running them; GCC and
its DLLs must be on `PATH`.

```powershell
$env:TMP = (Resolve-Path src/build).Path
$env:TEMP = $env:TMP
python3 -c "import os, runpy, sys; mkdir = os.mkdir; os.mkdir = lambda path, mode=0o777, **kw: mkdir(path, 0o777, **kw); sys.argv = ['tests/test-check-nsis.py']; runpy.run_path(sys.argv[0], run_name='__main__')"
python3 -c "import os, runpy, sys; mkdir = os.mkdir; os.mkdir = lambda path, mode=0o777, **kw: mkdir(path, 0o777, **kw); sys.argv = ['src/installer/check_nsis.py', '--dummy']; runpy.run_path(sys.argv[0], run_name='__main__')"
python3 -c "import os, runpy, sys; mkdir = os.mkdir; os.mkdir = lambda path, mode=0o777, **kw: mkdir(path, 0o777, **kw); sys.argv = ['src/qa/wpadet_alter.py', '--cc', 'gcc']; runpy.run_path(sys.argv[0], run_name='__main__')"
python3 -c "import os, runpy, sys; mkdir = os.mkdir; os.mkdir = lambda path, mode=0o777, **kw: mkdir(path, 0o777, **kw); sys.argv = ['src/qa/wpadet_cli_test.py', 'src/build/wpadet_cli_host.exe']; runpy.run_path(sys.argv[0], run_name='__main__')"
```

| Tracked script retried above | Last output line |
|---|---|
| `tests/test-check-nsis.py` | `OK` (seven tests, exit 0). |
| `src/installer/check_nsis.py --dummy` | `check_nsis: 4 fault(s)` (exit 1). |
| `src/qa/wpadet_alter.py --cc gcc` | `wpadet_alter: 8 altered copies, 8 caught, 0 survived` (exit 0). |
| `src/qa/wpadet_cli_test.py src/build/wpadet_cli_host.exe` | `wpadet_cli_test: 7 cases passed` (exit 0). |

The compiler check printed:

```text
wpa-setup: makensis -V4 installer/wpasetup.nsi exit 127
makensis is not installed or not on PATH
plain: makensis -V4 installer/desktop.nsi exit 127
makensis is not installed or not on PATH
ndis: makensis -V4 -DWITH_NDIS installer/desktop.nsi exit 127
makensis is not installed or not on PATH
wpa: makensis -V4 -DWITH_NDIS -DWITH_WPA installer/desktop.nsi exit 127
makensis is not installed or not on PATH
check_nsis: 4 fault(s)
```

NSIS compiles were not run: makensis was not installed. The reader
self-tests use fabricated zlib blocks and a stub compiler. They check
preservation of the caller's scratch files, failure, keep, refusal to clean
a caller folder, the standalone and combined-define variants, dummy WPA
programs, and rejection of a mismatching payload.

`build_w32.py`'s WPADET block and the `wpa.mk` rule were not run here:
NASM and make were not available. No production WPADET build, runtime-map
check or import check is claimed by these host detector tests.

## Coverage and limits

The detector test checks neither, either and both OIDs, wrong byte order,
short and empty input, every byte alignment including the start and end,
all splits around a 4096-byte read boundary, and resetting between files.
The eight altered copies change the conjunction, either OID, byte order,
first and last windows, read boundaries and file reset; all compiled, all
failed the test. The file-interface test checks usage, a boundary-spanning
match, different OIDs in different files, empty and absent files, and a
later matching file.

The pattern in `wizard-install-rollback.md` includes C installer code over
a fake disk and Windows-call shim. It does not execute NSIS and does not
fit these scripts; no equivalent NSIS rule-execution host test was found.
No substitute model is claimed as a rollback reading. R10 must read the
actual scripts: dependency refusal without side effects, default and
interactive selection, silent installation, all copy and registration
failures, partial service-registration failure, failed service removal and
retry (on Windows NT 4.0 too: the removal now deletes the service there), saved-network deletion, standalone addition and removal, removal
before NDIS, unsupported-system refusal and advisory descriptions. No
WKWPA.EXE or WKWPASVC.EXE was written or run here. Their future `reg`,
`unreg` and `/background` commands are the setup's interface contract.
