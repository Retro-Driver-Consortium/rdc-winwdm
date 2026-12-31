# 0039 - NT 3.1 to 3.51: Setup does not recognise its own unfinished first installation

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.10, held by a host test and read on QEMU: on NT 3.51 with NTFS the power went 0.2, 0.6 and 1.2 s into a silent first installation, and Setup run again finished it each time. It did so too on NT 3.1 after 0.2 s, on 3.1 with FAT after 0.6 s, on 3.50 after 0.6 s and on 3.51 with FAT after 0.2 s. A known limit of 1.8 and 1.9; the released 1.7 has the same code.

## What happens

The power goes off while a first installation by the Program Manager wizard is still copying files. `KIT.ID` is not written yet, so the next run of Setup does not take the `WINWDM` folder for an installation of its own, and the folder is not empty. Setup exits 1 with "Setup needs an empty WINWDM folder under Windows." and installs nothing. Under `/S` no box is shown.

## What the user does with 1.9 and earlier

The same goes for a folder that one of those left: 1.10 does not know it, since they leave no mark. Rename the `WINWDM` folder in the Windows folder, for example to `WINWDM.OLD`, then run Setup again. Once RDC WinWDM works, you can delete the renamed folder.

## On what

NT 3.51 in QEMU, the power cut 1.2 s into `SETUP.EXE /S` of 1.8: `WINWDM` held `INFO.EXE` and `WINWDM.SYS` alone, with no driver host service and no uninstall entry. Record [0177](../design/0177-upgrade-in-place.md) names the limit. The moment is short: a second run of the same cut, and the cut of an upgrade at that time, were finished by running Setup again.

## The fix

Setup writes a mark, `KIT.NEW` with one line of text, into the empty `WINWDM` folder and has it on the disk before the first file. It stays until the driver, the Program Manager group and the settings are registered. The KMDF framework and the driver host come after it; every later run of Setup makes up for one that is missing.

- **Cut before `KIT.ID` is whole.** The next run knows the folder by the text of the mark, removes the files of its own names, which may be cut short, and begins again. A mark that is itself cut is known only while nothing else is in the folder.
- **Cut later.** The run after it goes on as before (record [0177](../design/0177-upgrade-in-place.md)); `KIT.ID`, `KIT.VER` and the marker of a WDM level are now on the disk before what follows them, and a `KIT.VER` that is there in part is written again. A marker of a WDM level that a cut left in part is deleted: it comes before the setting it owns, so a setting that is there is the user's.
- **A folder of someone else** is refused as before and left as it is, also with files of Setup's names in it, an empty `KIT.NEW` beside others, or a `KIT.NEW` or `KIT.ID` that says something else. In Setup's own unfinished folder a file under any other name stays.

A rollback that cannot remove a file leaves the mark too, so the next run can.

`src/qa/install_rollback_test.c` cuts the power at every step of a first installation that writes, with the last file whole, empty, zeroed or in half, and, at every seventh step, again in the run after it; the run after that has to finish it whole. What was not flushed is lost in one way for all files of a cut.
