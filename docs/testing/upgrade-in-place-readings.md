# Readings for the upgrade in place

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Readings that design record [0177](../design/0177-upgrade-in-place.md), section 10.1, asks for before its code. All on QEMU 11.1.0 with small test programs, not a kit. The kernel images were the public 1.5 kit's `W100` and `W110`, which tell apart by the WDM target they report.

## 1. Replacing files on NT 3.1 to 4.0

One run on each of NT 3.1 (NTFS), 3.50, 3.51 and 4.0 (FAT), two starts each. The four systems gave the same answers.

| Call | Answer |
|---|---|
| `MoveFileEx` with replace and write-through (9), and with replace alone (1) | done; the target has the new bytes, the source is gone |
| with write-through alone (8), no target there | done |
| with no flag (0), a target there | refused, error 183; both files unchanged |
| replace over a file that another handle holds open | refused, error 5 |
| replace queued for the restart (5), delete queued (4) | done at the next start |
| replace (9) over the file of a loaded driver | done at once; the running driver stays |
| the file of a loaded driver renamed aside, a new one renamed to its name, the old one deleted | done at once |

After the restart the service ran and reported the target of the new image. One restart is enough for a replaced driver.

## 2. Windows 95: `StaticVxD` moved between two names

Each start reported the value and the target of the resident VxD, wrote the other image under the name the value did not hold, flushed the file, set the value, flushed the key and then turned the machine off at once.

| System | Key flushed | Cuts | Starts with the value last set and the matching VxD |
|---|---|---|---|
| Windows 95 first release | yes | 5 | 6 of 6 |
| Windows 95 OSR2 | yes | 5 | 6 of 6 |
| Windows 95 OSR2, control | no | 5 | 1 of 6, the first; after each cut the value was the old one |

The control shows that the cut comes early enough to lose a value that was not flushed. In every start, the control's too, the value named a whole VxD and the system reached the desktop. The file of the running VxD could be renamed on both systems, so Windows 95 does not hold it open.

## 3. The upgrade from the released kits to 1.7

Emulator readings on QEMU (TCG), one run each, with unsigned test packages of 1.7: A `b5203f8cb3a1e79bcf8bc6163c1974b4051ea16ad91457375658925d2f78768c`, B `df354b49de4e284dabad451fc07e3cff95ef1832422bd68f6b5ff797ef09d8aa`, C `1ca18b6730f423ee21040c0b4fff47a62ae98b0df6aa0ff708a0659548757857`, D `0f6b5a2dd7704de9b8cffd8d42c620530cee1710645730dba14099e0b96fb973`. Each run installs the released 1.6 or 1.5 with its own Setup, restarts, runs 1.7's Setup silently, restarts, reads the version, the replaced kit files, the components and levels chosen under the old kit and the running driver, runs Setup again, removes the kit and restarts once more.

| System | File system | From 1.6 | From 1.5 |
|---|---|---|---|
| Windows 95 first release | FAT16 | yes (A), at WDM 6.00 too (A) | yes (A) |
| Windows 98 Second Edition | FAT | yes (A) | yes (A) |
| Windows Me | FAT | yes (A) | |
| NT 3.1 | NTFS | yes (A) | |
| NT 3.51 | FAT16 | yes (A) | yes (A) |
| NT 3.51 | NTFS | yes (C) | |
| NT 4.0, own KMDF | FAT16 | yes, at WDM 6.00 too (A) | yes (A) |
| NT 4.0, own KMDF | NTFS | yes, at WDM 6.00 too (C) | yes (D) |

- **NTFS** on NT 3.51 and 4.0 was made from a FAT installation by Windows' own `convert`, so the system's folders have no access lists of their own there.
- **Removal on NT 4.0** with the own KMDF took two runs of Uninstall with a restart between them (record 0190, section 9). After the second no service, file or uninstall entry was left.
- **RDC USB Tree** (record 0189) with rdc-usb-windows' `rdcuehci.sys` hosted by the upgraded 1.7 on NT 4.0 (A): the controllers, their root hubs, the settings and the logging levels were read and written. The driver was installed one start before.

**Power cuts.** The machine was turned off while 1.7's Setup ran, with every write Windows had given to the disk kept and what Windows still held lost; then Windows started, ScanDisk ran where Windows asked for it, and Setup was started again.

| System | Package | Cuts | Windows started, the kit whole and running | The last run finished |
|---|---|---|---|---|
| Windows 95 OSR2, WDM 1.00 | B | 8, at 1.5 to 14 s | 8 of 8 | 2 of 2 runs |
| Windows 95 OSR2, WDM 6.00 | B | 8, at 1.5 to 14 s | 8 of 8 | 2 of 2 runs |
| Windows 98 Second Edition | B | 3, at 6 to 25 s | 3 of 3 | 1 of 1 |

On Windows 95 six of the sixteen cuts fell into the copying of the files: a staged file was left, each installed file was whole, the old or the new, and the version was still 1.6. Eight came before the first copy and two after the version was written. `WINWDM.386` ran at every start.

**NT 4.0 started from USB** (record 0177, section 6.3). NT 4.0 on FAT16 with 1.6 and rdc-usb-windows 0.2.0.0, moved to a USB disk as its only disk, with a USB boot piece and the settings of record 0190, section 9, written by the test: `Start` 0, `Group` `SCSI miniport`, `ImagePath` `System32\drivers\WDMHOST.SYS`. Two test packages of 1.7, the second also keeping the copy Windows started from: E `2453593e90bf0eab730a881ce58c2812596283c3bdbcaad8647a7b45b676bd73`, F `0dff9efbb2f53ab544d1b72b24935913d9fecb074af5b3f9d1ac10c4a1de98a2`.

| Reading | Package | Result |
|---|---|---|
| Setup, restart, Setup again, restart | E | every start works; `Start` and `ImagePath` as before, the new host, no copy left |
| The power goes while the service names the copy; `WDMHOST.SYS` is then taken off the disk, as a cut move can leave a FAT volume; start, Setup again, two more starts | E | `SYSTEM` named `System32\drivers\RDCWDMH.SYS`, the copy was whole, `SYSTEM.ALT` was torn by the cut; Windows started from the copy; Setup put `WDMHOST.SYS` and its name back; the later starts work |
| The same with the kept copy | F | the same, but both hive files named the copy whole; the run that found the service on the copy left the file, and the next run deleted it |

In each start after the upgrade or the cut a USB and a PS/2 keyboard and mouse gave input. Package E deleted the copy although Windows ran from it, so NT 4.0 allows that.

Not read: Last Known Good after a cut, and a start from USB on NT 3.x; the upgrade on 98 First Edition and NT 3.5 in these runs; NT 3.1 on FAT; an installation of Windows on NTFS from the start; any real computer.

## 4. Voided runs

The first three Windows 95 runs gave no result: the emulator was started so that it paused at the cut instead of ending, and the first release's tools refused the OSR2 boot disk. The second run of the first release had the same boot disk fault.

The first power-cut runs of section 3 ended QEMU by force, which also lost the disk image's own tables and with them everything written since the machine was turned on. They are not counted.
