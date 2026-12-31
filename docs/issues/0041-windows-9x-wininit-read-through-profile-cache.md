# 0041 - Windows 95, 98 and Me: WININIT.INI is read and edited through the profile cache

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.10, held by a host test. On Windows 95 OSR2 and 98 SE, on QEMU, Setup saw a line that another program had just written, but 1.9's Setup did so too on Windows 95: the cache with the older text has not been met in a guest. Found by reading. The releases 1.7 to 1.9 have the fault in both places.

## What happens

Windows carries out the renames and deletions in `WININIT.INI` at its next start. NSIS adds such a line with file calls. The profile calls (`ReadINIStr`, `DeleteINIStr`, `GetPrivateProfileSection`) can answer from a cache that does not have that line, unless `FlushINI` is called first; and a change still pending in that cache is written over the file, losing a line added with file calls. A test program on Windows 95 OSR2 showed both. In 1.8 this stopped an upgrade's WinMM driver step until that step flushed before it read. Two other places still do not flush.

1. `UpgradeCheckRenameQueue` (`src/installer/setup_upgrade.nsh`). Before an upgrade, Setup refuses with "Restart Windows before upgrading RDC WinWDM." while a queued rename or deletion names a file of the kit's folder; Setup's own rename of a staged `.N16` file is let through, so that a cut upgrade can go on. It reads the list without a flush, so it can miss a line just written by another program or by an earlier run.
2. `RemoveQueuedDrivers` (the same file). The uninstaller deletes the lines that would rename a staged `KS.SYS`, `STREAM.SYS` or `PORTCLS.SYS`, between deferred deletions that are written with file calls, and flushes neither before nor after.

## What the user could see

1. A wrong read lets the upgrade go on while an operation is still queued. At the next start Windows then carries it out on the newly installed kit: it can delete a file that Setup has just placed, or put an older file over it. The kit is then incomplete or mixed until Setup is run again.
2. The files concerned are all in the `WINWDM` folder. If the cached copy overwrites a deletion line, or a rename line stays, files are left in that folder after the removal. No driver is put back into Windows.

## The fix

`FlushINI` is called before the read in the first place, and before and after the deletions in the second. `src/qa/setup_rename_queue_test.py` runs the two pieces of the script against the list as the file, with a cache that the profile calls answer from; a copy without any one of the three flushes fails it.
