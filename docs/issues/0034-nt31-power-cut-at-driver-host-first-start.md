# 0034 - NT 3.1 on NTFS: a power cut at the driver host's first start can leave Windows without a start

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open; a known limit of 1.8. The released 1.7 failed in the same way. Read on QEMU only.

## What happens

After `HOSTCTL install`, the driver host's first start writes the keys of its devices and interfaces, and `SYSTEM` grows by one 8 KiB block. On the disks of the failing span both files declare more blocks than their recorded length holds. The inference from this: Windows writes the grown `SYSTEM` and `SYSTEM.ALT` by itself some seconds later, and NTFS puts the files' new length on the disk only after that, about two seconds later in the samples. After a power cut in between, the next start says `\winnt\SYSTEM32\CONFIG\SYSTEM` is missing or corrupt.

With the changed kit the window came after `HOSTCTL` had returned; a 1.8 release build has not been read. The released 1.7 also had disks that the offline reading finds unusable during `HOSTCTL install` itself; the change of design record [0177](../design/0177-upgrade-in-place.md) did not show that span in its two runs.

## On what

NT 3.1 on NTFS in QEMU, the install of an HD Audio driver, the readings of [vendor-commit-readings.md](../testing/vendor-commit-readings.md), with 1.7 and with a kit of 1.7 carrying the changed programs, not a 1.8 release build. In two runs of the changed kit with the times logged, the install had returned at 9 s, the host started the device at about 20 s, and the offline reading found neither file usable on the disks from about 24.5 s to 27 s after the run began (7 and 8 of 78 disks of the first install). One disk of each run was started and gave the message above. The released 1.7 showed a later failure of the same kind, at somewhat different times.

A program of NT alone was read on the same system, with 1.7 installed: it adds 600 keys, so that `SYSTEM` grows by about 300 KB, once without a flush and once with a flush of the hive and then of the volume. In one run of each, no disk (of 26 and of 40) had both files unusable: Without the flush the disks showed the files' new length before the new contents. With it, one disk had the new header of `SYSTEM` while the file was still short, `SYSTEM.ALT` then still whole and old; the new length was there before `SYSTEM.ALT` was rewritten. That growth is much larger than the host's one block, so it does not say whether NT alone can leave this window.

Not read: NT 3.50, 3.51 and 4.0 for this window; FAT; a real machine; a program of NT alone that makes `SYSTEM` grow by one block.

## What lowers the risk

Keep the power on while a driver is installed and first used, shut Windows down properly, and switch off only when it says that this is safe. No waiting time has been shown to be enough.

## Possible mitigations, none shown to close it

- The driver host writes less to the registry at its first start: what it builds again at every start is kept in memory or in volatile keys.
- The first start is made part of an administrator's step, with a commit after it.
- Free room is left in `SYSTEM` at install time, so that the first start needs no new length. A prototype, built only into a test kit and in no release: `HOSTCTL install` writes a 64 KB value and deletes it before its last commit. In two runs no disk of the install had both files unusable (0 of 80 each, and 0 of 52 and of 50 in the second install), and at the host's first start `SYSTEM` had no new block. NT 3.1 only; nothing shows that the room stays free when other programs write first, or for a driver that needs more of it.
