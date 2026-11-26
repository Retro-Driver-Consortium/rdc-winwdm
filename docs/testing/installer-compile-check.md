# The Explorer installer's compile check, plain and with the NDIS component

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 7.4. A compile check of `src/installer/desktop.nsi` after the Windows 95 `PORTCLS.SYS` was placed in the kit (the sizes below are of that last compile; the earlier compile of the NDIS component is design record 0031, section 4). It is not a release build and not a run of the installer: every file the script packs was a small dummy file, so the output installers contain no driver, and nothing was installed or uninstalled in a guest.

## 1. What was run

NSIS 3.11 (the version `README.md` names), the stock stubs and plugins, not the patched i386 build `README.md` describes, on a Windows build host, from a scratch tree holding a copy of the script, the icons and the wizard bitmap, and 22 dummy input files at the paths the script reads, the Windows 95 `PORTCLS.SYS` among them. `makensis` was run twice: on the script as it stands, and with `/DWITH_NDIS`. The logs and the summary `RESULT.txt` of the run are kept in the lane's scratch folder, not tracked. The page and section counts below are those the logs print.

Because makensis on Windows was reported to refuse the script's forward-slash `File` paths (`../resources/wizard.bmp -> no files found`; that diagnostic is from the run's notes and is not in the logs of the two successful compiles), the scratch copy had its `../` paths rewritten to backslashes first; the script in the repository was not changed for the check. See section 3.

## 2. Observed

| Build | makensis exit | `SETUP.EXE` | The installer's own summary |
|---|---|---|---|
| Plain | 0 | 57,909 bytes | 4 pages, 1 section (1 required) |
| `/DWITH_NDIS` | 0 | 60,560 bytes | 5 pages, 2 sections (1 required) |

The extra page and section of the second build are, by the script (lines 26 to 29 and 178 to 200), the components page and the NDIS section, which is marked off by default (`/o`); the installer was not shown, so the page itself was not seen. The plain build has no components page: its page count is four, the same pages the script had before this task, the welcome, the version choice, the file copy and the finish page. The Windows 95 `PORTCLS.SYS` `File` and the uninstaller's delete by name grow the two installers by 30 and 31 bytes over the previous compile and leave the page and section counts unchanged. Both builds gave one warning, number 9000, that the name `SETUP.EXE` is an insecure file name because Windows loads compatibility shims into such a process; it is NSIS's general advice and the name is unchanged.

## 3. Open

- The forward-slash paths: the Windows check compiled a scratch copy with the quoted relative paths normalised to backslashes. Neither the script as it stands on Linux, where `README.md` builds it, nor the backslash form on Linux was checked, so the script is left as it is and the difference is open.
- Not read: the installer's behaviour in a guest, the NDIS section's off-by-default state on the components page, the error path of the NDIS section and `.onInstFailed`, the uninstaller; the real inputs; the patched i386 stubs.
- The run's string search for the components page text found nothing in either installer, and a search for "WINWDM", which both contain, found nothing either: the script sets `SetCompressor zlib`, and these raw searches cannot establish whether the page is present or absent. The result does not say the page is absent and does not show that it is present; the page and section counts above are the evidence that a fifth page and a second section exist, and that the page is the components page and what it shows were not seen (design record 0031, section 4).

## 4. After the NDIS component placed each file where its loader looks

A later compile, of `desktop.nsi` after design record 0031's section 3.5 (questions 293 to 300): the NDIS section packs the host and the translators from `build/` and the two INFs from `src/ndis`, by system, writes the host under a staged name and moves it with `Rename`, and the switch `/NDIS` selects it. The same NSIS 3.11 build, stock stubs and plugins, on a Windows build host, from a scratch tree as in section 1: `src/installer` and `src/resources` copied, `src/ndis/oemsetup.inf` and `src/ndis/wkndis95.inf` copied, 24 dummy files at the `../build/` paths the script reads, and the script's quoted `../` paths rewritten to backslashes in a copy. `makensis` was run on that copy, with `-DWITH_NDIS` and without; the logs `with-ndis.log` and `plain.log` are kept in the lane's scratch folder, not tracked.

| Build | makensis exit | `SETUP.EXE` | The installer's own summary |
|---|---|---|---|
| Plain | 0 | 57,914 bytes | 4 pages, 1 section (1 required) |
| `/DWITH_NDIS` | 0 | 66,034 bytes | 5 pages, 2 sections (1 required) |

Both gave the one warning 9000 of section 2. The build with the define grew by 5,474 bytes over section 2's, the two INFs and the larger section; its page and section counts are as before. The plain build's summary is section 2's but for its size, 5 bytes more.

The script as it stands, with its forward-slash paths, was also given to the same `makensis` with `-DWITH_NDIS`: it stopped with exit 1 at the welcome page's bitmap (`File: "../resources/wizard.bmp" -> no files found.`, from the macro `MUI_WELCOMEPAGE_GUIINIT`, script line 25), the refusal section 1 reports from an earlier run's notes, here read in the run's own output. Neither form was compiled on Linux.

Not read, besides section 3's list: `/NDIS`, the section's branches for NT, Windows 95 and the other systems, the host's check in `System32\Drivers`, and the messages, all of which need the installer run in a guest.
