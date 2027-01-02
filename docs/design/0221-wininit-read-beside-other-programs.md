# 0221 - Setup reads WININIT.INI beside other programs

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** in 1.11.0.0. The guest rows are in [the readings of 1.11.0.0](../testing/release-1.11.0.0-readings.md).

## 1. What was wrong

On Windows 95, 98 and Me `WININIT.INI` holds the files that Windows replaces or deletes at its next start. Setup and Uninstall read it in two places of their own: `Winmm95Pending` (`winmm95.nsh`, Windows 95) and `Kmdf98Queued` (`setup_kmdf98.nsh`, 95, 98 and Me). Both used NSIS's `FileOpen`, which opens every file with `FILE_SHARE_READ` alone (NSIS 3.11, `Source/exehead/util.c`, `myOpenFile`), and `FileRead`, which takes one byte a call.

While a file is open so, another program cannot open it to write. A 16-bit program that tries gets Windows' box that the file is already in use, which nobody sees behind a full-screen DOS box, and a program that changes a line through Windows' profile functions loses the change without a word.

`SYSTEM.INI` was never opened that way: Setup reads and changes it through Windows' profile functions alone. Nothing of the kit opens `WIN.INI`, `CONFIG.SYS`, `AUTOEXEC.BAT` or `MSDOS.SYS`.

## 2. What is done

`WininitCopy` (`setup_wininit.nsh`) reads the file at once into memory with full sharing and hands its caller a copy of its own in the plug-in folder, which the unchanged line readers parse.

- **Two readings in a row must agree**, 50 ms apart, as another program can write in between. They are repeated for up to four seconds, and at least five times. A look that finds the file in use or away starts the comparison anew. An empty file counts only when five in a row find it empty: a program can have cut it to write it anew.
- **"In use" and "not there" are asked again** for about a second before they are believed, and for four once the file has been read. After "in use" or a reading, "not there" needs five looks in a row, or the file cannot be read. Windows and other programs can put a new file in place of the old one, and there is none for a moment. Once a wait has shown that there is none, later questions of the same run wait for five looks in a row only, about a fifth of a second, until a file has been seen.
- **A file that cannot be read** stays what it was for both callers: taken as one that names the kit's files.

`UpgradeCheckRenameQueue` (`setup_upgrade.nsh`) had full sharing already, but one look decided whether the file is there. It now asks `WininitCopy` and reads the `[rename]` section from that copy. Each copy has a name of its own, for Windows' profile functions answer from a cache for a name they have read.

`SETUP.EXE /REDIST` has the same reading in C (`WkRdSteady`, `setup_redist_run.h`).

## 3. What stays

- NSIS itself adds the lines for `Delete /REBOOTOK` and `Rename /REBOOTOK`. It opens the file once, reads and writes it, and closes it. That is a write, which cannot be shared; Setup reads the file afterwards and sees whether the line is there.
- Setup has no read-change-replace of its own on this file. `Kmdf98TestQueue`, which writes `WININIT.INI.NEW`, is the host test's stand-in for NSIS and is not in the kit.
- No number of readings shows that another program has finished with the file, or that none begins a moment later ([0043](../issues/0043-half-written-wininit-read-as-whole.md)).

## 4. Tests

`src/qa/setup_wininit_test.py` runs the compiled function while another program holds, writes, removes and replaces the file, with fourteen altered copies. `setup_rename_queue_test.py`, `winmm95_setup_test.py`, the KMDF tests and `setup_redist_run_test.py` hold the callers.
