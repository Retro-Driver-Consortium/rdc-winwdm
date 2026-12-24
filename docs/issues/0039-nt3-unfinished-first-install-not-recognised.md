# 0039 - NT 3.1 to 3.51: Setup does not recognise its own unfinished first installation

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open; a known limit of 1.8. Meant for 1.9. The released 1.7 has the same code.

## What happens

The power goes off while a first installation by the Program Manager wizard is still copying files. `KIT.ID` is not written yet, so the next run of Setup does not take the `WINWDM` folder for an installation of its own, and the folder is not empty. Setup exits 1 with "Setup needs an empty WINWDM folder under Windows." and installs nothing. Under `/S` no box is shown.

## What the user does

Rename the `WINWDM` folder in the Windows folder, for example to `WINWDM.OLD`, then run Setup again. Once RDC WinWDM works, you can delete the renamed folder.

## On what

NT 3.51 in QEMU, the power cut 1.2 s into `SETUP.EXE /S` of 1.8: `WINWDM` held `INFO.EXE` and `WINWDM.SYS` alone, with no driver host service and no uninstall entry. Record [0177](../design/0177-upgrade-in-place.md) names the limit. The moment is short: a second run of the same cut, and the cut of an upgrade at that time, were finished by running Setup again.

## The fix

Setup has to recognise its own unfinished first installation, by what the files hold and not by their names, finish or remove it, and leave a folder of anyone else's as it is. A first step would be a mark written before the first file.
