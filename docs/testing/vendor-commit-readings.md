# The registry commit of Load SYS and Unload SYS: power cuts

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Readings for design record [0177](../design/0177-upgrade-in-place.md), "Info's Load SYS and Unload SYS". All are on QEMU, each cell one run unless a count says otherwise. The control is the released 1.7 kit; the other kit is 1.7 with the programs of this change. Each kit's own Setup was run first; on NT 4.0 the kit's loose `INFO.EXE` was copied over the one its Setup carries.

## A cut right after the command returned

`INFO /load` of the kit's `KS.SYS`, `INFO /unload` of it, and `HOSTCTL install` of an HD Audio driver, Load SYS and `HOSTCTL install` each started from a fresh copy of the installed disk, Unload SYS from a copy on which the driver had been loaded and Windows shut down. Each command returned 0, the guest sent a mark, and QEMU was quit when the mark arrived; the delay was not measured. After the next start the keys were read with `HOSTCTL probe`, which counts a key's values and does not name them.

Systems: NT 3.1, 3.50, 3.51 and 4.0 on NTFS, and NT 3.51 on FAT.

| Cut after | 1.7 | With the change |
|---|---|---|
| Load SYS | On every system the service key has five values, and Unload SYS then fails: by `vendor.c` the missing one is the mark `WINWDMImage` | On every system the key has six values, and Unload SYS removes the service |
| Unload SYS | Gone, on every system | Gone, on every system |
| `HOSTCTL install` | On every system `WDMHOST` is there and `HOSTCTL list` shows the HD Audio topology and wave interfaces | The same |

## Cuts during the command, NT 3.1 on NTFS

QEMU put a new layer on the disk at short intervals, and `SYSTEM` and `SYSTEM.ALT` of each were read without the NTFS log, as the OS loader reads them. A disk is counted as "does not start" when the rig finds both unusable.

**Loads and unloads of `KS.SYS`** (three loads, one unload): no disk of 297 with 1.7 and none of 326 with the change. `SYSTEM` did not grow in these runs, so they say nothing about a cut while it grows.

**Two `HOSTCTL install` runs one after the other**, during which `SYSTEM` grows, to about 1 MiB in the second; a layer every 0.35 s; two runs of each kit:

| Kit | First install, disks that do not start | Second install |
|---|---|---|
| 1.7, run 1 | 10 of 74, in two spans (about 1 s early and 2 s at the end) | 0 of 43 |
| 1.7, run 2 | 11 of 74, the same two spans | 3 of 43 |
| With the change, run 1 | 7 of 76, in one span at the end (about 2 s) | 0 of 41 |
| With the change, run 2 | 7 of 76, the same span | 0 of 49 |

In each of the four runs one such disk was started, and NT said `SYSTEM32\CONFIG\SYSTEM` is missing or corrupt. So **the change does not close this**: NT 3.1 can still be left without a start by a power cut, with 1.7 and with the change. The early span, inside the first install, was not seen with the change; two runs do not prove that it is gone.

**Where the later span comes from** (two more runs with the change, with the times of the guest's marks and of the driver host's messages logged): `HOSTCTL install` had returned at 9 s and its last commit was on the disk. At about 20 s the driver host started the device (`WDMWAVE.DLL` starts the service when a program loads it; here the rig's own sound program), and wrote the keys of its devices and interfaces, for which `SYSTEM` grew by one bin. Windows' own delayed flush wrote the hive at about 24.5 s, and the files' new length was on the disk at about 27 s. In between, neither file is usable. No commit of this project follows that write.

Not read: Windows 95, 98, Me and NT 5 and later (by the code the commit does nothing there); a Load SYS during which `SYSTEM` grows; a real machine; the flush before the hive alone, without the rest of the change.
