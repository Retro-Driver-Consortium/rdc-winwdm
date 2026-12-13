# The output names checked against each system's own files

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 0.9. Each name the build puts in a release, whether it is meant to stand where a system file stands, and what is read of the target systems' own files. The names stand as the imported tree has them, with no RDC prefix (question 3; `AGENTS.md`, "Names"); this record checks them, it does not rename them. Wording approval is recorded in roadmap question 566.

## 1. What was read

The names are taken from the release script's output list (`src/installer/release.py`), the Makefile fragments of `src/mk` and design record 0030, as they stand. The [release 1 guest readings](release-1-guest-readings.md#09-r---output-names) record the six single QEMU comparisons and the directories they cover.

## 2. The names and what is intended

| Name | What it is | Meant to stand where a system file stands | Read against the target systems |
|---|---|---|---|
| `WINWDM.SYS`; its targets `W100.SYS`, `W105.SYS`, `W110.SYS`, `W120.SYS`, `W130.SYS` | the NT kernel image, installed as `WINWDM.SYS` | no: the project's own name | absent from all six listings |
| `WINWDM.386`; its targets `W100.386` to `W130.386` | the VMM image, installed as `WINWDM.386` | no | absent from all six listings |
| `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE` | the driver host, its control tool, the WinMM wave driver and its test | no | absent from all six listings |
| `NTSVC.EXE` | the program that installs and removes the NT driver | no | absent from all six listings |
| `SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` | the setup programs, built per edition folder (`WIN3`, `NT3`, `DESKTOP`) and installed in the kit's own folder, not a system folder | no; the names are generic, so a collision can arise only in a folder where a user puts them with other programs | `SETUP.EXE` matched on all four NT guests. `INFO.EXE` and `UNINST.EXE` were absent from all six listings. |
| `winwdm.lib`, `winwdm-vmm.lib` | the SDK libraries a driver links, not installed on a target system | no | not applicable: not placed on a target system |
| `QEMUAUD.INF` | the reference audio INF of the `FEAUDIO` folder, an INF for a driver of the user's own | no | absent from all six listings |
| `README.TXT` | the text beside the edition folders | no | absent from all six listings |
| `KITCHK.EXE` | the guest check program | no | absent from all six listings |
| `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS` | the optional class modules, this project's own code with the framework's names and exports | yes, deliberately: a stand-in meant for Windows' own loader keeps the name of the framework file it stands in for, since Windows looks it up by that name (`AGENTS.md`, "Names"; a new stand-in that only this project's loaders open takes an rdc-prefixed name instead, as `RDCCNG.SYS` does for `cng.sys`, design record 0116, while the stand-ins written before it keep their names unless the maintainers decide otherwise: the Windows 95 `PORTCLS.SYS` and `KS.SYS` are to become `RDCPCLS.SYS` and `RDCKS.SYS` in a later lane, and `WDFLDR.SYS`, `WDF01000.SYS` and `STREAM.SYS` keep theirs, as decided); for a system with no provider of the same name, never replacing one (`AGENTS.md`, "Beside, not instead") | absent from all six listings |
| `WKNDIS.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS` | the NDIS host and the translators of design record 0030 (the host is resolved as the module `ndis.sys` by the project's own loader tables, not installed under that file name) | no | absent from all six listings |
| `WK*.SYS`, `LOADTEST.EXE` and the other test programs of `src/qa` | test images | no; not part of a release | not applicable |

## 3. The rule

A name that is not meant to stand in for a system file must not equal a file that the target system's own setup puts in its system or driver folders. A name that is meant to stand in (the class modules) is used only where the system has no file of that name and never replaces one (`AGENTS.md`, "What not to do"). Question 233 records how a collision, if the reading finds one, is handled.

## 4. The guest comparison

Task 0.9-R compared the listed names with the guest directory listings without regard to case. On Windows 95 retail and OSR2 the listings cover `SYSTEM` and `IOSUBSYS`. They do not expose names inside `VMM32.VXD`. The NT `SETUP.EXE` match is a generic kit basename and the kit uses its own folder.
