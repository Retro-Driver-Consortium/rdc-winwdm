# 0045 - Windows 98 and Me: an upgrade of the WDM supplement deletes files that others put into its folder

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0; found by reading, in 1.10 and earlier. Read on the host in `src/qa/setup_supplement98_test.py`; no foreign file was put there in a guest.

## How it is met

WDM 1.20 or 6.00 is installed, a file that is not the kit's lay in `SYSTEM\WKW120` under Windows, and Setup of a kit with another supplement was run (an upgrade from 1.5 to 1.8). `Refresh98Supplement` (`src/installer/desktop.nsi`) renamed the folder to `WKW120.OLD`, put the new one in its place and deleted the old folder with everything in it. Setup run again after a refresh that was cut off deleted it in the same way.

## What was lost

The foreign file. No program is known to put one there, and no guide of the kit asks for it.

## What was changed

Setup deletes the files of the old folder by name: `WKW120.VXD`, `WKW120.SYS`, `WKW1209.SYS`, `RDCCNG.SYS` and the detectors (`Discard98Supplement`). A detector has one of the names that every kit since 1.5 uses (`WKD` and five digits, `WKDCNG` and two, `WKDREML`, `WKDSEH3`, `WKDUSBD`, `WKDUSBP`) and is the small image that every kit has under them; anything else with such a name is another's. A long name is compared as it is, never by its short form. Every other file moves into the new folder. If a file of that name is there, the moved one gets the next free number behind its name, such as `NOTES.TXT.1`. A file that cannot be moved, since a program holds it open, stays in `SYSTEM\WKW120.OLD`. `WINWDM-SETUP.LOG` says so, and the next run of Setup tries again. Uninstall deletes the same names only, and leaves the folder if anything else is in it.
