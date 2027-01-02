# 0046 - Windows 95, 98 and Me: /REDIST takes a waiting rename in any folder named WINWDM for one of the kit

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0; found by reading, in 1.10. Read on the host in `src/qa/setup_redist_test.c` and `src/qa/setup_redist_run_test.py`.

## How it is met

`SETUP.EXE /REDIST` looked in the `[rename]` section of `WININIT.INI` for `\WINWDM\` anywhere in a line (`WkRdPending`, `src/gui/setup_redist.h`). A line of another program for a folder of that name elsewhere, such as `NUL=C:\ARCHIVE\WINWDM\OLD.SYS`, counted as one of the kit.

## What happens

The starter said that a restart was needed though none was, or, where no kit was installed, that Setup was busy, and installed nothing. After the next start of Windows the line was gone and the answer right. No file was lost.

## What was changed

Both names of a line are compared with the folder of the kit, in its long and its short form, after `.` and `..` in them are resolved.
