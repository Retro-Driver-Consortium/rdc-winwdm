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

## 3. Voided runs

The first three Windows 95 runs gave no result: the emulator was started so that it paused at the cut instead of ending, and the first release's tools refused the OSR2 boot disk. The second run of the first release had the same boot disk fault.
