# Readings of RDC WinWDM 1.9

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run on the release package of 1.9, built from commit 947b5e708 (`rdc-winwdm-1.9.zip`, SHA-256 `6ddf79c218a59a8e0772e310bdbbddb2532c663d8d167ace5c98eb079874f30e`). Every guest reading is in the QEMU emulator (11.1.0); none is on real hardware, and each is a single one unless it says otherwise. The commits after 947b5e708 change documents only.

## Host tests

`make check` on 947b5e708: 240 tests and 174 self tests, none failed.

## Setup, upgrade and removal

61 readings, all passed.

| What | Systems |
|---|---|
| New installation of 1.9 | Windows 95 retail and OSR2, 98 second edition, Me, NT 4.0 on NTFS, 2000, XP, Server 2003 x64 |
| Upgrade from 1.8 | Windows 95 retail and OSR2, 98 first and second edition, Me, NT 3.1, 3.5 and 4.0, 2000 (also with a driver adopted), XP, Server 2003 x64 |
| Upgrade from 1.7 | Windows 95 retail and OSR2, 98 second edition, Me, NT 4.0, 2000, XP, Server 2003 x64 |
| Upgrade from 1.6 | Windows 95 retail and OSR2, 98 second edition, Me, 2000 |
| Upgrade from 1.5 | Windows 95 retail and OSR2, 98 second edition, Me, NT 4.0 |
| Upgrade from 1.8, then removal | NT 3.1, 3.5 and 3.51, on 3.5 and 3.51 also with the system on FAT |
| Installation by the steps of RDC USB Windows 0.2.2.0's guide | NT 3.51 on FAT |
| USB audio and a USB stick over two starts, after a new installation and after an upgrade from 1.8, with RDC USB Windows 0.2.2.0 | NT 3.1, 3.5, 3.51 and 4.0 |
| Setup cut off by a power cut 0.6 or 1.2 seconds in, then run again, for a first installation and for an upgrade | NT 3.51 (1.2 seconds) and 4.0 |
| The files a cut first installation leaves, then Setup by its pages | NT 3.51 |
| Sound after an upgrade from 1.8 | Windows 95 OSR2 with HD Audio |

Four earlier attempts failed in the rig's preparation start, before anything of the kit was in the guest, and passed when run again: Windows Me once did not switch off, and Server 2003 x64 three times had not yet drawn its desktop when the rig typed.

## Upgrades from 1.8 cut off, on the 98 family

Five further readings, all passed.

- Windows 98 second edition and first edition: power cut three times during 1.9's Setup, then a last run.
- Windows 98 second edition: the disk built by hand as a cut between the two folder renames of the WDM 1.20 supplement leaves it (the installed set in `WKW120.OLD`, the new set in `WKW120.NEW`, `StaticVxD` naming `WKW120S.VXD`). Windows started, and 1.9's Setup completed.
- Windows 98 first edition: the disk built by hand as a cut before the first rename leaves it. Windows started with the supplement off, its log saying that `WKW120.SYS` is older than `WKW120.VXD` and to run Setup again; 1.9's Setup put it right.
- Windows 98 second edition: 1.8 live with a remainder in `WKW120.OLD`. 1.9's Setup ended with exit code 3, 1.8's Setup then removed the remainder and ended with 0, and 1.9's Setup then ended with 0. The WDM level and the KMDF choice were kept, the registry's `Services` branch and the `SYSTEM32\DRIVERS` folder were the same before and after, and the kit's uninstall key differed only in its version.

## What these readings do not show

- No log showed a timed power cut on the 98 family landing inside the supplement's folder swap: the moments of the swap rest on the two disks built by hand.
- No third-party driver was loaded in the 98 readings. That the driver worked means that the supplement answered its device.
- The clock stop seen on Windows 95 OSR2 while the test rig walked drives D: to N: also happens on plain Windows 95 OSR2 without any RDC file, in the emulator's BIOS; it is not caused by RDC WinWDM.
