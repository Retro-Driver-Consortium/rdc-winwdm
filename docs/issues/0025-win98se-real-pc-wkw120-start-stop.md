# 0025 - Windows 98 SE on a real PC stops at start-up in WKW120.VXD

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in the recut v1.3 kit. The first v1.3 kit carried this stop as a known issue.

**Observed.** A Windows 98 Second Edition field report describes a ThinkPad P14s with 32 GB of memory and PATCHMEM stopping at every start while `WKW120.VXD` initialises; `BOOTLOG.TXT` ends at `DEVICEINIT = WKW120`. The stop was also reported with the memory limited to 1 GB. `WKW120.VXD` is the WDM 1.20 supplement of the 98 family, which WDM 6.00 and the own KMDF also use; Setup places it in `SYSTEM\WKW120` under the Windows folder when one of those options is chosen.

**Recovery.** The reporter recovered by pressing F8 at start, choosing **Command prompt only**, renaming `WKW120.VXD` to `WKW120.VXX` in the `SYSTEM\WKW120` folder under the Windows folder (for example `ren C:\WINDOWS\SYSTEM\WKW120\WKW120.VXD WKW120.VXX`), and restarting; Windows reported the missing file once and started. Renaming the file disables WDM 1.20, WDM 6.00, the own KMDF and the drivers that depend on them.

**Cause.** `WKW120.VXD` loads `WKW120.SYS` through the 98 family's PE loader (PELDR), which places each section by its file offset and does not zero the part of a section that has no bytes in the file. The start-up state of `WKW120.SYS` lay in that part of its `.data` section, so on a real PC it began with whatever the memory held, and `WkW120Initialize` waited for ever for a start that was not running. The same stop was seen on a second real PC, a ThinkPad E460, where a diagnostic image placed it in that wait.

**Fix.** `WKW120.SYS` and the cold KMDF provider `WKDPROV.SYS`, the images `WKW120.VXD` loads through PELDR, are built with the same file and memory layout, so every byte of their data comes from the file. The build refuses a 98-family PELDR image whose file layout differs from its memory layout. On the 98 family the initializer and its guard no longer wait at start-up: a busy state is refused and a busy guard is taken.

**Readings.** On the ThinkPad E460, Windows 98 Second Edition started with a `WKW120.SYS` built with the fixed layout in place of the first kit's (maintainers' reading). On the emulator, with the guest's memory filled with a pattern before start, the first v1.3 kit stops on the start-up logo after Setup and a build with the fix starts to the desktop: Windows Me `allopts-me-sk2` (first kit, stops) and `allopts-me-pk-sk3` (fixed, passes), Windows 98 Second Edition `allopts-98se-rf16-sk3` (first kit, stops) and `allopts-98se-pk-rf16-sk3` (fixed, passes). The all-options readings of the recut kit on both systems also run with filled memory: <PENDING kit 11 reading: all options, 98 SE>X.

A system with the first v1.3 kit that stops is recovered as above; then install the recut v1.3 kit.
