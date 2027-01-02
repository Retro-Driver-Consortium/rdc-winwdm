# 0036 - Windows 2000: the count of WDM 1.20 stubs can name a file that the kit did not place

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0, held by a host test and [read on QEMU](../testing/release-1.11.0.0-readings.md). Found by reading the code; 1.7 to 1.10 do it.

## How it is met

Explorer Setup writes `Wdm120Moved` before each of the four moves of a stub into `System32\drivers`. A power cut or failure between the two leaves a count that includes a name the kit never filled. Uninstall compares contents only when the count is four (`src/installer/desktop.nsi`). If another program later puts a file under that name, `WKW120.SYS`, `WKW120L.SYS`, `WKW120U.SYS` or `WKW120A.SYS`, Uninstall takes it for the kit's.

## What was lost

Uninstall deleted that other program's file.

## What is done

Setup writes each stub to the kit's folder first and moves it from there. While that staged copy is still there, the claimed move was not made, and the count is taken one lower (`Wdm120Settle`), by Setup and by Uninstall, and also for a count that an earlier kit left. Where FAT shows a cut move under both names, equal bytes are the kit's. A cleanup puts the true count on record before it deletes the staged copies.

## What stays

The names are still told by the count, not by their bytes, and a staged copy tells of a cut move only while it is there. If the power fails so early that the count is on the disk and the staged copy is not, the count is believed. A file of another program named `WKW120A.TMP`, or one of the other three staged names, in the kit's own folder is taken for a staged copy: the count is then taken one lower, the kit's stub of that name can stay in `System32\drivers` after Uninstall, and the other program's `.TMP` file is deleted. Nothing but Setup is known to write there. If a removal is cut off after it has deleted a stub and before its record is gone, and another program puts a file under that name before the removal is run again, that file is deleted.
