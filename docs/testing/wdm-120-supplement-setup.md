# WDM 1.20 supplement: setup on Windows 98 and Me, compiled and checked

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## What was built

Design record 0042, step 5, on Windows 98, 98 Second Edition and Millennium Edition (section 4.7), and the installer of design record 0039, section 5, step 6, there. The Explorer installer's unselected section `Report WDM 1.20 (approximate)` (`src/installer/desktop.nsi`) is offered on these systems as on Windows 95 and NT 4.0, with the record's draft text. Chosen, it installs the supplement: `WKW120.VXD`, `WKW120.SYS` and the detector images `WKDnnnnn.SYS` (one per name of the VxD's list, `installer/mkdetect.py`) into `System\WKW120` under the Windows folder, where the VxD loads the library and the detectors (`src/kernel/wkw120vxd_plat.c`), and the VxD as a static VxD of its own key, `StaticVxD` of `System\CurrentControlSet\Services\VxD\WKW120`. Before any file it records in the kit's key that it placed them (`Wdm120Supplement` = 1), then the choice (`WdmApproximate` = 1). A supplement already there (the folder or the VxD's key) is left as found, the option is not set, and the WDM install goes on; a failure part way takes back what the run placed (`Wdm120Cleanup`, also called by `.onInstFailed`). The uninstaller takes back the supplement only when the kit's key records it, before the key goes: the VxD's key at once, the files and the folder at the next start (`/REBOOTOK`), since the VxD is loaded until then. On Windows 2000 the section is not offered in this step.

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

## Not run

No guest reading: setup and the uninstaller were not run on Windows 98, 98 Second Edition or Millennium Edition. Owed: the section shown and installed on each, the VxD loaded at the next start from its key and the library and detectors found in `System\WKW120`, the option read, and the uninstall taking the key at once and the files at the next start; and design record 0042, section 4.10's readings.
