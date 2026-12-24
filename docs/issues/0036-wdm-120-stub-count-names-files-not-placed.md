# 0036 - Windows 2000: the count of WDM 1.20 stubs can name a file that the kit did not place

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. Found by reading the code; not read in a guest. The released 1.7 does the same.

## How it is met

Explorer Setup writes `Wdm120Moved` before each of the four moves of a stub into `System32\drivers`. A power cut or failure between the two leaves a count that includes a name the kit never filled. Uninstall compares contents only when the count is four (`src/installer/desktop.nsi`). If another program later puts a file under that name, `WKW120.SYS`, `WKW120L.SYS`, `WKW120U.SYS` or `WKW120A.SYS`, Uninstall takes it for the kit's.

## What is lost

Uninstall deletes that other program's file.
