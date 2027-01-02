# 0044 - Windows 98 and Me: the refresh of the WDM supplement goes on when the volume cannot be flushed

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0. Older: since 1.7. In power cuts on QEMU with kits that have the fault, Windows always had a whole supplement, the old one or the new one.

## How it was met

An upgrade from a kit with another supplement (1.5 to 1.8) writes the new set to `SYSTEM\WKW120.NEW`, names a second VxD in the registry, renames the two folders and names the VxD in the folder again. Between the renames and that last step it flushed the volume (`Refresh98Supplement`, `src/installer/desktop.nsi`). Windows 98 and Me do not open a volume for that, and the failure was not looked at: Setup went on and deleted the second VxD. The way back after a failed rename did the same.

## What could happen

Windows writes a folder's new name only when it is idle. After a power cut before that, the old folder was there under its name, and the registry named the old VxD in it. In the cuts at once and after 2 and 4 seconds ([readings](../testing/release-1.11.0.0-readings.md)) it was whole each time, Windows started, and Setup run again finished the upgrade. On Windows Me a cut right after the rename of a test folder left the folder under neither name. For the supplement that would be a start at which Windows says that a device file is missing. That was not met in a cut of Setup.

## What was changed

After the renames Setup locks the volume and lets it go at once (Int 21h, AX=440Dh, CX=484Ah or 084Ah, through VWIN32). Windows then writes what waits for the disk. Only after that are the VxD in the folder named, the old files and the second VxD deleted. If the lock is refused, `WINWDM-SETUP.LOG` says so, the old set and the second VxD, which is whole, stay, and Setup ends as after any upgrade. The next run locks again before it deletes anything.

Read on QEMU on Windows 95, 98, 98 second edition and Me, on FAT16, and on 98 second edition on a FAT32 volume too, with a file there that another program held open: a folder is renamed, the call is made, the power goes off at once. Without a call, and with the calls that reset a drive (710Dh, which answers with an error, and 0Dh), the new name was not on the disk. With the lock it was.

Windows can go back to the registry of an earlier start, and that one can name a VxD that Setup has replaced or deleted since. A name that is not there costs a message and a key; Windows 95 was read to stop at one whose file is only partly there. So no VxD that Windows loads is written or deleted under its name any more: a new one is written whole beside it and takes the name then, and an old one loses its name first, each followed by the lock. Where the lock is refused, an old one stays as `.O15` and is no harm; a later run deletes it. This holds for `WINWDM.386` on Windows 95 as well. A second VxD that was there before the run stays.
