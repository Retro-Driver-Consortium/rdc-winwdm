# WDM 1.20 supplement: setup on Windows 98, Me and 2000, compiled and checked

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## What was built

Design record 0042, step 5, on Windows 98, 98 Second Edition and Millennium Edition (section 4.7), and the installer of design record 0039, section 5, step 6, there. The Explorer installer's unselected section `Report WDM 1.20 (approximate)` (`src/installer/desktop.nsi`) is offered on these systems as on Windows 95 and NT 4.0, with the record's draft text. Chosen, it installs the supplement: `WKW120.VXD`, `WKW120.SYS` and the detector images `WKDnnnnn.SYS` (one per name of the VxD's list, `installer/mkdetect.py`) into `System\WKW120` under the Windows folder, where the VxD loads the library and the detectors (`src/kernel/wkw120vxd_plat.c`), and the VxD as a static VxD of its own key, `StaticVxD` of `System\CurrentControlSet\Services\VxD\WKW120`. Before any file it records in the kit's key that it placed them (`Wdm120Supplement` = 1), then the choice (`WdmApproximate` = 1). A supplement already there (the folder or the VxD's key) is left as found, the option is not set, and the WDM install goes on; a failure part way takes back what the run placed (`Wdm120Cleanup`, also called by `.onInstFailed`). The uninstaller takes back the supplement only when the kit's key records it, before the key goes: the VxD's key at once, the files and the folder at the next start (`/REBOOTOK`), since the VxD is loaded until then. On Windows 2000 the section is offered too ("Windows 2000" below).

The user documents (`docs/using/install.md`, `docs/using/maximum-level.md`) and the release notes say what the option installs and supplies on these systems, its limits, how to change it with the registry editor, the mark, and that no one of the three reports WDM 1.20 with it in this release (the held names of question 502, and `IoReleaseRemoveLockAndWaitEx` on Second Edition and Millennium Edition).

## What each check holds

- `installer/check_nsis.py`, over the tracked script: the supplement's `StaticVxD` write once, in the option's section, inside its Windows 98 and Me block; the kit's record written in that block before the first of the supplement's files; the uninstaller's removal of the VxD's key, the library, the detectors and the folder under the record's read (absent or not 1 jumping past it) and before the kit's key is removed.
- `installer/check_nsis.py`, over each compiled installer's `-V4` log: the VxD key written once, in the option's section, as `StaticVxD` naming `WKW120.VXD`; with the option's other checks (the section not selected by default, its one `WdmApproximate` write and its one Windows 95 INI write).
- `tests/test-check-nsis.py`: the source and log checks above over synthetic inputs, each refusal: the key written outside the block, twice or not at all, the record after the files or missing, the uninstaller's removal without the record, without the folder, or after the key goes; the log's key write outside the section, under another name, or missing. `--dummy` gives a stand-in for each detector image the wildcard `File` line packs.
- `qa/nsis_option_test.py` (`make check`): the tracked script's section with its Windows 98 and Me block and the library's `File` line, the option shown on Windows 98 and Me, and the failure callback, which calls the supplement's cleanup, outside every conditional block, so that every build takes the supplement back after a failed install.

## Altered copies

Each copy is the tree with one change, its check run under a bound of 120 seconds; caught when the check fails.

| Change | Check | Caught |
|---|---|---|
| the VxD key counted outside the option section | test-check-nsis | yes |
| the VxD key not required | test-check-nsis | yes |
| the supplement placed outside the Windows 98 and Me block taken | test-check-nsis | yes |
| the kit's record after the supplement's files taken | test-check-nsis | yes |
| the uninstaller's removal without the record taken | test-check-nsis | yes |
| the uninstaller removing the kit's key first taken | test-check-nsis | yes |
| `desktop.nsi`: the record written after the files | nsis_option_test | yes |
| `desktop.nsi`: the uninstaller taking the supplement back unrecorded | nsis_option_test | yes |
| `desktop.nsi`: the option not offered on Me | nsis_option_test | yes |
| `desktop.nsi`: the supplement's cleanup on failure only in the NDIS build | nsis_option_test | yes |

10 of 10 caught.

## HOSTCTL on Windows 2000

`HOSTCTL wdm120` (`src/qa/hostctl.c`, its pure part `src/qa/hostctl_lib.h`) on Windows 2000 (version 5) reads and writes the option in the kit's settings key, `WdmApproximate` of `Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit` (design record 0042, sections 4.1 and 4.7), not the driver host's, and its bare form prints only the setting, which takes effect at the next load of the supplement; a kit key or value that is not there reads as off, and a key that cannot be opened or a value that cannot be read, in the bare form or by `on` and `off`, is reported, never taken as off; on NT 3.1 to 4.0 it is as before. `HOSTCTL wdm120 adopt SERVICE`, `release SERVICE` and `inuse`, on Windows 2000 only, adopt a driver through the WDM 1.20 loader stubs (design record 0039, section 3.2): `ImagePath` saved in the service's `Parameters` as `WkW120OriginalImagePath`, the target's file name written as `WkW120Image`, and `ImagePath` pointed at `WKW120U.SYS` for a target that imports `usbd.sys`, else `WKW120L.SYS`; refused, nothing written, for a service already adopted by these stubs or the NDIS 5.1 ones, a service whose `Start` is not system (1) or demand (3), or cannot be read, a target importing a module other than `ntoskrnl.exe`, `hal.dll` and `usbd.sys` (named), a target that is not PE32, and a stub or `WKW120.SYS` missing from `System32\Drivers`. Release puts `ImagePath` back and removes both values; a failed write is rolled back. The NDIS 5.1 adoption and the WDM 1.20 one share one core over a descriptor; the NDIS 5.1 commands behave as before.

`build/hostctl_test` (`make check`) adds: the key choice by version; the import walk and the first import outside an allowed list, over the synthetic images and one importing a fourth module; adoption through each stub with its write order, every refusal with no write (the start types 0, 2, 4 and one out of range among them, system start adopted), release, a write failure rolled back and a rollback failure reported; the in-use scan with none, one found, one found by its `ImagePath` alone, and an unreadable key; the command's open of the kit key failing other than for a missing key, and the bare form's read of the value failing, reported (read in `hostctl.c` as text). 820 checks pass, the NDIS 5.1 cases unchanged. `HOSTCTL.EXE` builds with Open Watcom 2 (`installer/build_w32.py`) and is held to `scripts/imports/hostctl.exe.allow`.

Altered copies, each a change of `src/qa/hostctl_lib.h` built and run: the boot-start refusal removed, the start-type rule narrowed to boot start alone, the module rule removed, the stub fixed to `WKW120L.SYS`, the supplement's presence not checked, the already-adopted values not checked, the 2000 key never chosen, the in-use scan's `ImagePath` rule lost, the release's write order changed, and, in `hostctl.c`, a kit key that cannot be opened read as off by `off`, by the bare form, and a value that cannot be read read as off by the bare form: 12 of 12 caught.

## Windows 2000

The same section on Windows 2000, with the text of Windows 98 and Me, places `WKW120.SYS`, `WKW120L.SYS` and `WKW120U.SYS` in `System32\Drivers` (design record 0039, section 3.2), each first written whole under a name of the run's in the kit's folder and then moved, as the NDIS 5.1 stubs are; any of the three already there stops it, left as found, the option not set. The kit's record, `Wdm120Supplement` = 2, is written before the first file, and after each move how many of the three, in order, the run has moved (`Wdm120Moved`); a failure takes back only the files the run moved (`Wdm120Cleanup`), and keeps the record while any of them could not be deleted, its count written again, saying so, so that removing the kit takes them back later (on Windows 98 and Me likewise while the folder remains). It then tells the user to adopt each driver with `HOSTCTL wdm120 adopt SERVICE`. The uninstaller, on Windows 2000 and under that record, first of all, before the supplicant's uninstaller or any delete, runs `HOSTCTL wdm120 inuse`: any exit but 0, or `HOSTCTL` failing to start, stops the uninstall with everything kept, naming what to release; otherwise the files the kit moved (by `Wdm120Moved`) are deleted under the record.

`installer/check_nsis.py` (`supplement2000_source`, over the tracked script) holds: the record written in the option's Windows 2000 block before each of the three files; the uninstaller's scan under the record's read (its value 2), its error and any exit but 0 falling into a block that aborts, before the label that goes on; the scan before any `Delete`, `RMDir` or other component's uninstaller; each of the three deletes after the scan, under the record, each behind its own threshold of the moved count. `tests/test-check-nsis.py` checks the tracked script and sixteen alterations of it, each refused. `qa/nsis_option_test.py` holds the option offered on Windows 2000, the block packing the stubs, and the cleanup deleting each stub only behind the run's count and keeping the record, its count written again, while one is left. Each compiled installer packs `WKW120L.SYS` and `WKW120U.SYS` from the build (check_nsis: 151, 160 and 162 files matched the build in the plain, NDIS and WPA builds).

Altered copies: the record's order, the scan's record and the deletes' record not checked by `check_nsis.py`, the scan's place before removals and the keep block's abort not checked; in `desktop.nsi` the record written after the files, the uninstaller going on whatever the scan answers, the option not offered on 2000, the cleanup deleting a stub the run did not move, the cleanup dropping the record with a file left, the scan after a delete, the uninstall's deletes not bounded by the moved count, the count guards not checked, and the kept record's count not written again: 14 of 14 caught.

## Not run

No guest reading: setup and the uninstaller were not run on Windows 98, 98 Second Edition, Millennium Edition or 2000; on 2000 the stubs placed, a driver adopted and released with `HOSTCTL`, and the uninstall kept while a driver is adopted are owed. Owed: the section shown and installed on each, the VxD loaded at the next start from its key and the library and detectors found in `System\WKW120`, the option read, and the uninstall taking the key at once and the files at the next start; and design record 0042, section 4.10's readings.
