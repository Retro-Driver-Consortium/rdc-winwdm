# WPA installer: host test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0036, sections 3.6, 3.8 and 3.13: the desktop component and
standalone setup for Windows 95 and NT 3.1 to 4.0. Host-only, not read in a
guest. R10 of that record still owes the guest reading. All new installer
and user-guide wording is a draft.

## What changed

`wpasetup.nsi` installs only over a kit with its NDIS INF, taking
`InstallLocation` from the kit's uninstall key or the default Windows kit
folder. It refuses other systems before copying anything. Existing WPA
files, the shortcut, saved settings, RunServices value or uninstall entry
are refused so rollback cannot erase an earlier installation. It writes its
uninstaller first, then copies the programs and registers the service or
RunServices value, shortcut and uninstall entry. NT registration delegates
the saved key's security descriptor to `WKWPASVC.EXE reg`; setup does not
create that key with inherited permissions on NT.

Failure takes back those steps. Failed service removal keeps the programs
and uninstaller for retry. Removal stops the NT service first, deletes the
saved networks and removes only the supplicant. In-use executables may need
a restart to finish deletion. The kit's removal and NDIS cleanup run the
supplicant uninstaller before taking back their own components and stop if
it fails. These are source properties, not observed Windows installation
results. The Windows 95 background program's lifetime during removal has
not been read.

The desktop section exists only with both defines and is off by default.
The selection callback clears it when NDIS is unticked. `/WPA` without
selected or installed NDIS is refused in initialization. A child setup
failure reports failure without rolling back WDM or NDIS. The advisory
probe scans NT NDIS-group services' image basenames, Windows 95 network
class string values and their Ndi subkeys, and the kit's NDIS folder. It
checks each image separately, never loads one, and changes only the section
description. Unreadable images count as no match. This cheap search is not
an exhaustive driver inventory or proof that a driver implements the OIDs.
The 98, ME and 2000 protocol doors belong to a later installer.

## Commands and observations

Commands below are from the repository root. The host compiler was GCC for
64-bit Windows; the program compiler and linker were Open Watcom 2. Tools
were selected from their installed folders, without changing any toolchain.
All temporary outputs were directed inside `src/build`, which is ignored.
A successful compiler command below produced no output unless shown.

| Command | Last output line or result |
|---|---|
| `gcc -Iwpa -Isrc/wpa -std=c99 -O2 -Wall -Wextra -Werror src/qa/wpadet_test.c src/wpa/wpadet.c -o src/build/wpadet_test.exe` | No output; exit 0. |
| `./src/build/wpadet_test.exe` | `wpadet_test: passed` (exit 0, including repeated runs). |
| `python3 src/build/run_local.py src/qa/wpadet_alter.py --cc gcc` | `wpadet_alter: 8 altered copies, 8 caught, 0 survived` (exit 0). |
| `gcc -Isrc/rt -Isrc/wpa -std=c99 -O2 -Wall -Wextra -Werror src/wpa/wpadet_main.c src/wpa/wpadet.c -o src/build/wpadet_cli_host.exe` | No output; exit 0. This comparison image uses the host runtime. |
| `python3 src/build/build_wpadet.py` | `build_wpadet: linked WPADET.EXE with src/rt; no assembly helper needed` (exit 0). |
| `python3 src/build/run_local.py src/qa/wpadet_cli_test.py src/build/WPADET.EXE` | `wpadet_cli_test: 7 cases passed` (exit 0). |
| `python3 src/build/run_local.py tests/test-check-nsis.py` | `OK` (exit 0; seven tests in the final run). |
| `python3 src/build/run_local.py src/installer/check_nsis.py --dummy` | `check_nsis: 4 fault(s)` (exit 1; exact compiler output below). |
| `python3 scripts/check-imports.py --report src/build/WPADET.EXE` | `check-imports: 1 images, 0 failed` (exit 0). |
| `python3 scripts/check-imports.py src/build/WPADET.EXE` | `check-imports: 1 images, 0 failed` (exit 0; seven imports). |
| `python3 src/installer/check_rt.py --root src src/build/WPADET.map` | `module taken from library <build>/rt/wkrt32.lib` (exit 1; path abbreviated here). |
| `python3 src/installer/check_rt.py --root src src/build/WPADET-relative.map` | `ok src/build/WPADET-relative.map: 6 modules (3 from the run time), libraries kernel32.lib, wkrt32.lib` (exit 0). |
| `make -C src build/wpadet_test CC=gcc` | `*** fatal error - couldn't create signal pipe, Win32 error 5` (process failed). |
| `make -C src -n check` | The same signal-pipe failure; no Make checks ran. |
| `python3 scripts/check-text.py` | `OK: text check: 908 files, ASCII with CRLF line endings (7 of them under a named exception); 104 documents with the notice line; 75 files marked -text not read (60 self-test cases)` (exit 0). |
| `python3 scripts/check-lists.py` | `OK: lists check: 37 ticked tasks, every summary sentence agrees, the task numbers once each` (exit 0). |
| `git diff --check` | No output; exit 0. |
| `python3 src/installer/build_w32.py --watcom <kit>` | `build_w32: no NASM at None (--nasm, WK_NASM or tools/nasm/nasm.exe)` (exit 1). |
| `wsl --exec sh -c 'command -v gcc; command -v make; command -v makensis'` | `Error code: Wsl/Service/CreateInstance/E_ACCESSDENIED` (no Linux commands ran). |

`run_local.py` is an untracked execution helper: it runs the named script
through `runpy`, with `os.mkdir` using inherited permissions rather than
Python's owner-only temporary-directory mode. This restricted Windows
token could create those owner-only folders but could not reopen them.
Before that adjustment, `python3 tests/test-check-nsis.py` ended with
`FAILED (errors=6)` and `python3 src/installer/check_nsis.py --dummy` failed
with `PermissionError`. Initial mutation attempts also failed with
`PermissionError`, then with a compiler-launch `RuntimeError` before GCC's
DLL folder was added to PATH; none counted as a mutation result. The first
successful six-case installer self-test preceded the seventh payload
rejection case; the final seven-case run passed.

Two direct `wcc386` compiles initially rejected the shell's argument
splitting (`Error! E1139: Command line contains more than one file to
compile`). Repeating through a Python argument list with
`-zq -bt=nt -3r -zl -s -i=src/rt -wx -we`, one source and its
`-fo=src/build/<stem>.obj`, compiled `wpadet_main.c` and `wpadet.c` with
exit 0 and no output. The untracked `build_wpadet.py` then used
`build_w32.py`'s `W32.cc`, `W32.run` and `W32.link_con` to compile all its
RT32_C files, make `wkrt32.lib` and `con32.obj`, and link the two detector
objects. NASM's assembly object was omitted: this program pulls only
`rtstr.c`, `rtargs.c` and `rtmem32.c` from the library. It linked with
`nodefaultlibs`, its console start-up and kernel32 alone. The full
`build_w32.py` run still could not run without NASM.

The runtime-map checker treats a Windows drive path as relative, so it
rejected the raw map (also when retried with an absolute root). A scratch
copy replaced only the local source-folder prefix with relative paths;
that copy passed. Neither the checker nor a tracked map was changed.
An exploratory `python3 scripts/check-imports.py --help` gave
`check-imports: unknown option --help` (exit 1); the documented import
commands above were then used.

An earlier inline Python file-interface check against the host-runtime
comparison image printed `wpadet_cli_host: 5 cases passed`. The tracked
seven-case test above supersedes it and ran against the actual Win32 image
linked with `src/rt`.

The unavailable compiler check's complete output was:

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

No NSIS installer was compiled. The reader self-tests use fabricated zlib
blocks and a stub compiler, not NSIS. They check preservation of the
caller's scratch files, failure, keep, refusal to clean a caller folder,
the standalone and combined-define variants, dummy WPA programs, and
rejection of a mismatching payload.

## Coverage and limits

The detector test checks neither, either and both OIDs, wrong byte order,
short and empty input, every byte alignment including the start and end,
all splits around a 4096-byte read boundary, and resetting between files.
The eight altered copies change the conjunction, either OID, byte order,
first and last windows, read boundaries and file reset; all compiled, all
failed the test. The file-interface test checks usage, a boundary-spanning
match, different OIDs in different files, empty and absent files, and a
later matching file. The import check compares the built image with its
explicit list; it is not evidence from NT 3.1 or Windows 95.

The pattern in `wizard-install-rollback.md` includes C installer code over
a fake disk and Windows-call shim. It does not execute NSIS and does not
fit these scripts; no equivalent NSIS rule-execution host test was found.
No substitute model is claimed as a rollback reading. R10 must read the
actual scripts: dependency refusal without side effects, default and
interactive selection, silent installation, all copy and registration
failures, partial service-registration failure, failed service removal and
retry, saved-network deletion, standalone addition and removal, removal
before NDIS, unsupported-system refusal and advisory descriptions. No
WKWPA.EXE or WKWPASVC.EXE was written or run here. Their future `reg`,
`unreg` and `/background` commands are the setup's interface contract.

An inline Python check of every changed and new file printed
`scope and text: 17 changed files, all ASCII CRLF, protected paths unchanged`.
It rejected non-ASCII bytes, lone LF endings, changes under `src/ndis`,
`src/kernel`, `src/qa/wkndis_*`, `docs/design`, or `docs/roadmap.md`.

## Commit limitation

`git add` of the seventeen named files failed before staging: Git could not
create its shared worktree `index.lock` (permission denied). The shared
metadata is outside the writable worktree. No commit was created and no
push was attempted. The full diagnostic's local metadata path is omitted
here under the repository's tracked-text rule. This is a sandbox limit,
not a failing source check.
