# The output names checked against each system's own files

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 0.9. Each name the build puts in a release, whether it is meant to stand where a system file stands, and what is read of the target systems' own files. The names stand as the imported tree has them, with no RDC prefix (question 3; `AGENTS.md`, "Names"); this record checks them, it does not rename them. The wording is a draft.

## 1. What was read

The names are taken from the release script's output list (`src/installer/release.py`), the Makefile fragments of `src/mk` and design record 0030, as they stand. **Not read yet:** the file lists of the target systems (Windows NT 3.1, 3.50, 3.51 and 4.0; Windows 95), which only a guest or an installation medium can give. A cell below that says "to read" was not read, and no collision is claimed or ruled out for it. The reading is a guest job (section 4).

## 2. The names and what is intended

| Name | What it is | Meant to stand where a system file stands | Read against the target systems |
|---|---|---|---|
| `WINWDM.SYS`; its targets `W100.SYS`, `W105.SYS`, `W110.SYS`, `W120.SYS`, `W130.SYS` | the NT kernel image, installed as `WINWDM.SYS` | no: the project's own name | to read |
| `WINWDM.386`; its targets `W100.386` to `W130.386` | the VMM image, installed as `WINWDM.386` | no | to read |
| `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE` | the driver host, its control tool, the WinMM wave driver and its test | no | to read |
| `NTSVC.EXE` | the program that installs and removes the NT driver | no | to read |
| `SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` | the setup programs, built per edition folder (`WIN3`, `NT3`, `DESKTOP`) and installed in the kit's own folder, not a system folder | no; the names are generic, so a collision can arise only in a folder where a user puts them with other programs | to read |
| `libwinwdm.a`, `libwinwdm-vmm.a` | the SDK libraries a driver links, not installed on a target system | no | not applicable: not placed on a target system |
| `QEMUAUD.INF` | the reference audio INF of the `FEAUDIO` folder, an INF for a driver of the user's own | no | to read |
| `README.TXT` | the text beside the edition folders | no | to read |
| `KITCHK.EXE` | the guest check program | no | to read |
| `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS` | the optional class modules, this project's own code with the framework's names and exports | yes, deliberately: a stand-in keeps the name of the framework file it stands in for, since the drivers that import it look it up by that name (`AGENTS.md`, "Names"); for a system with no provider of the same name, never replacing one (`AGENTS.md`, "Beside, not instead") | to read: which target systems carry a file of each name |
| `WKNDIS.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS` | the NDIS host and the translators of design record 0030 (the host is resolved as the module `ndis.sys` by the project's own loader tables, not installed under that file name) | no | to read |
| `WK*.SYS`, `LOADTEST.EXE` and the other test programs of `src/qa` | test images | no; not part of a release | not applicable |

## 3. The rule

A name that is not meant to stand in for a system file must not equal a file that the target system's own setup puts in its system or driver folders. A name that is meant to stand in (the class modules) is used only where the system has no file of that name and never replaces one (`AGENTS.md`, "What not to do"). Question 233 records how a collision, if the reading finds one, is handled.

## 4. The open reading

For each of Windows NT 3.1, 3.50, 3.51 and 4.0 and Windows 95: list the system and driver folders of a fresh installation and compare each name of section 2 without regard to case. The job is queued for the guest rounds; its result becomes the last column of section 2, with a line saying it was read.
