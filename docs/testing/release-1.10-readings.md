# Readings of RDC WinWDM 1.10

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for the release package of 1.10 (`rdc-winwdm-1.10.zip`, SHA-256 `5c554137a812c014df55806931368e65457ef2d135f3bbb1d8585413844fca89`). Every guest reading is in the QEMU emulator; each is a single one unless it says otherwise.

The readings were made on two builds before the released one. Most were made on the first, from commit 1408d9d7e. They showed that the Program Manager Setup could not install on NT 4.0 ([issue 0042](../issues/0042-nt4-program-manager-setup-fails.md)). The second, from commit 5279b0c0d (SHA-256 `2aaa7954a3b2421619cc086605869d760ab67854dd275faa5f09e43ba1beb5e6`), differs from it in `nt3-4\SETUP.EXE`, `nt3-4\UNINST.EXE` and the list of checksums only; the readings of these two programs were made again on it, as the last table says, and the sound readings after an upgrade were made on it. Not made again are, on NT 3.x, the readings with USB audio and a stick, those on FAT, the cuts after 1.2 seconds and the steps of the guide: these two builds' `nt3-4\SETUP.EXE` differ only in how they name three registry values that NT 3.x does not have.

The released build, from commit 08085b98f, differs from the second in `readme.txt` and `SHA256SUMS` only: `readme.txt` got one more entry in its release history, and `SHA256SUMS` has that file's new checksum. Every program and driver is the same, byte for byte, so the readings of the second build hold for it. The kit was built twice from that commit, with the same bytes. Two readings were made on it as well, both passed: on NT 4.0 with Program Manager, Setup with `/S`, the `/REDIST` calls, the repair and Uninstall; on NT 3.51, `/REDIST` on a system without the kit, the calls again after a restart, and removal.

## Host tests

`make check` with the released kit in the tree: 242 tests and 180 self tests, none failed.

## Setup, upgrade and removal

72 readings, all passed.

| What | Systems |
|---|---|
| New installation of 1.10 | Windows 95 retail and OSR2, 98 second edition, Me, NT 4.0 on NTFS, 2000, XP, Server 2003 x64 |
| Upgrade from 1.9 | Windows 95 retail and OSR2, 98 first and second edition, Me, NT 3.1, 3.5 and 4.0, 2000 (also with a driver adopted), XP, Server 2003 x64 |
| Upgrade from 1.8 | Windows 95 retail and OSR2, 98 second edition, Me, NT 4.0, 2000, XP, Server 2003 x64 |
| Upgrade from 1.7 | Windows 95 retail and OSR2, 98 second edition, Me, NT 4.0, 2000, XP, Server 2003 x64 |
| Upgrade from 1.6 | Windows 95 retail and OSR2, 98 second edition, Me, 2000, XP, Server 2003 x64 |
| Upgrade from 1.5 | Windows 95 retail and OSR2, 98 second edition, Me, NT 4.0 |
| Upgrade from 1.9, then removal | NT 3.1, 3.5 and 3.51, on 3.5 and 3.51 also with the system on FAT |
| Installation by the steps of an RDC USB Windows guide | NT 3.51 on FAT |
| USB audio and a USB stick over two starts, after a new installation and after an upgrade from 1.9, with RDC USB Windows 0.2.3.0 | NT 3.1, 3.5, 3.51 and 4.0 |
| Setup cut off by a power cut 0.6 or 1.2 seconds in, then run again, for a first installation and for an upgrade | NT 3.51 (1.2 seconds) and 4.0 |
| The files a cut first installation leaves, then Setup by its pages | NT 3.51, two sets of files |
| Sound after an upgrade from 1.8 and from 1.9 | Windows 95 OSR2 with HD Audio |

Some attempts failed in the test rig before the kit was asked for anything (a port in use on the test PC, keys that did not reach the logon window, a Server 2003 x64 whose shell took no keys under the box's hardware acceleration) and passed when run again.

## What 1.10 changed

| What | Systems |
|---|---|
| `SETUP.EXE /REDIST` and `/STATUS` on a system without the kit, a restart, the calls again | Windows 95 OSR2, 98 first and second edition, Me, NT 3.1, 3.5, 3.51 and 4.0, 2000, XP, Server 2003 x86 and x64; Windows 7 (always 2, nothing installed) |
| The same over an installed 1.9 | Windows 95 OSR2, 98 second edition, XP, NT 3.51 |
| `/REDIST` while a Setup window is open: 5 | Windows 95 OSR2, NT 3.51 |
| The batch file and the C example of the page on `/REDIST`, two starts | Windows 95 OSR2, 98 second edition, XP, NT 3.1, 3.5, 3.51 and 4.0 |
| NT 4.0 with the RDC KMDF framework: Uninstall asks for a restart, the second Uninstall after it leaves no file, service or registry key of the kit | NT 4.0 on NTFS |
| `SETUP.EXE` alone in a folder: the kit is installed, the log says that RDC INF Converter was not; the whole folder then adds it | Windows 95 OSR2, 98 second edition (each with one conversion of the CH341 package), NT 4.0 |
| Another program's change of a kit file waits for the next start: the upgrade asks for a restart, changes nothing, and goes through after it | Windows 95 OSR2, 98 second edition |
| Setup cut off 0.2, 0.6 or 1.2 seconds in during a first installation, then run again, then removed | NT 3.1 (0.2; 0.6 on FAT), 3.5 (0.6), 3.51 (0.2, 0.6, 1.2; 0.2 on FAT) |
| FTDI's and WCH's own drivers | see [The makers' own USB serial drivers](makers-serial-drivers.md) |
| 71 kernel names of WDM 6.00 | see [Readings of the small WDM 6.00 names](wdm-600-small-names-readings.md) |
| Idle detection of the power manager, whose code the new names share | Windows 95 OSR2, NT 4.0 |

The calls over an installed 1.9 and part of the calls on a system without the kit were read on a build before both, which differs from the first in RDC INF Converter, `WDMHOST.SYS` and NT 4.0's Explorer Setup, which holds that file, and in the readme.

## The second build

| What | Systems |
|---|---|
| Program Manager Setup by its pages to **Finish** | NT 4.0 |
| Program Manager Setup with `/S`, the `/REDIST` calls over it (`/KMDF` gives 4), a file taken away and Setup again, Uninstall; Program Manager is the shell | NT 4.0 |
| The same Setup over 1.6, and over 1.6 and then 1.9, each with the repair and Uninstall | NT 4.0 |
| Upgrade from 1.9, then removal | NT 3.1, 3.5 and 3.51 |
| `/REDIST` on a system without the kit, a restart, the calls again, removal | NT 3.1, 3.5 and 3.51 |
| Setup cut off after 0.6 seconds and run again; the files a cut first installation leaves, then Setup by its pages | NT 3.51 |

## Windows 95 that does not end, with and without RDC WinWDM

In a new installation with HD Audio on Windows 95 OSR2, a restart of Windows stopped twice at "Please wait while your computer shuts down." It was read further, with 1.10, with 1.9 and with no RDC WinWDM on the disk. One run is one installation or the restarts named.

| Run | 1.10 | 1.9 | Without RDC WinWDM |
|---|---|---|---|
| Setup, the card, its driver by Windows' wizard, a restart | 9 runs, 2 stopped | 9 runs, none stopped | - |
| Windows started with the new card, restarted, then the driver and two restarts | 22 runs, 1 stopped | 22 runs, 1 stopped | - |
| Windows started from cold with the new card, the driver, two restarts | 11 runs, none stopped | 15 runs, none stopped | - |
| Windows started with the new card, restarted three times | - | - | 10 runs, none stopped |
| Windows started with the new card, restarted up to six times | - | - | 10 runs, 47 restarts, 1 stopped |

It is not caused by RDC WinWDM: a Windows that never had it stops with the same picture. In the three guests that were looked at, one of each kind, the processor went round in Windows' own virtual machine manager, at ten addresses that all three have in common, and never in `WINWDM.386`. In the two with RDC WinWDM no driver was loaded in it yet. Whether it is Windows 95 or the emulator was not looked into. The counts do not show 1.10 to stop more often than 1.9.

## What these readings do not show

- 1.9's own Setup saw the change that waits for the next start as well, in the same reading on Windows 95. The case that 1.10 mends needs Windows' cache of `WININIT.INI` to hold an older text; it was found by reading the code and has a host test, no guest reading.
- FTDI adapters without a serial number, two with the same one, and an adapter with two ports were not read: the emulator has no such model.
