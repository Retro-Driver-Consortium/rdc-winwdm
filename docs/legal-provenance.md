# Legal and provenance

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The record of where the contents of this repository come from: what is WINWDM's own, what is third-party, what the built files carry, and the rules for what may be taken from elsewhere. `AGENTS.md`, "Third-party material and provenance", states the rules that bind day-to-day work and points here for the record.

## What this record is

- **A record of facts.** It says what this repository holds, where each part came from, and what each source says about itself. It is not a legal opinion and states no conclusion about whether any act it describes is permitted anywhere. Do not quote it as clearance for anything, and do not add a conclusion to it (`AGENTS.md`).
- **Written so a fresh clone can check it.** Every file is named by its path; every third-party artifact by filename and SHA-256; every source by its repository, version and commit where it has them. No upstream tag is cited.
- **Kept true in the same change.** A change that brings code in, takes a fact from another project, or relies on a third-party artifact updates this file in the same commit.

## The import

The tree arrived as the maintainers placed it, the WINWDM 1.1-pre tree: the first commit of `main`, every file byte for byte (`docs/testing/import-and-host-tests.md`, section 1). Its `SHA256SUMS` lists 295 of its files, each matching; 15 files besides that listing are not in it; they are part of the import, as placed (maintainers: "Accept all (Recommended)"; roadmap question 13). `SHA256SUMS` itself is no longer tracked (question 2); the first commit of `main` keeps it.

## The licence statements, as they stand

Quoted as they stand; nothing is concluded from them.

- **The decision** (maintainers: "WINWDM license is meant to GPL 2 or later. Please change it"): the code is under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later` (roadmap, "Decided"). The tree arrived under the MIT License; the first commit of `main` keeps that `LICENSE` (the MIT License, with the line "Copyright (c) 2026 WINWDM contributors", 21 lines) and `README.md` as they arrived.
- **`LICENSE`** is the text of the GNU General Public License, version 2, from its title, "GNU GENERAL PUBLIC LICENSE", and its version line, which names version 2, to its last line, "Public License instead of this License." (339 lines), the same text as rdc-usb-windows's `LICENSE` (SHA-256 of its LF form `8177f97513213526df2cf6184d8ff986c675afb514d4e68a404010521b880643`). It carries no notice of this project's own; the statement of which versions apply, and the copyright line carried from the MIT `LICENSE`, are `README.md`'s.
- **The copyright holder:** The copyright holder of `README.md`'s line and of every file written new here is the Retro Driver Consortium (maintainers: "Yes, Retro Driver Consortium (Recommended)"), the option put to them being that `README.md` and every new file name the Retro Driver Consortium as the copyright holder, matching `src/mmdrv/wdmwave.c`. A new source file's notice, in its opening comment, is the form of `wdmwave.c`: "Copyright (c) 2026 Retro Driver Consortium." and "SPDX-License-Identifier: GPL-2.0-or-later"; where a file has a named original author, the first line also names that author, as "Copyright (c) 2026 Retro Driver Consortium. Original author: ages2001." did in `wdmwave.c`, the form agreed in the rdc-usb repositories (see "The contributors named", below, for what `wdmwave.c` reads now). `README.md`'s line read "Copyright (c) 2026 WINWDM contributors", carried from the imported MIT `LICENSE`, until this answer. `scripts/check-text.py` and the source files written for record 0003 (under `src/host` and `src/qa`) carry the notice.
- **`README.md`, "License":** "Copyright (c) 2026 Retro Driver Consortium. Original WINWDM source and artwork are under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later`; the licence's text is in [LICENSE](LICENSE). The documentation is under the Creative Commons Attribution 4.0 International License, SPDX `CC-BY-4.0`, as [LICENSE-docs.md](LICENSE-docs.md) says. The Windows applications link the Open Watcom runtime. Its source is available from the [Open Watcom project](https://github.com/open-watcom/open-watcom-v2). The Explorer installer includes the NSIS zlib stub and plugins compiled for i386. The build uses MinGW-w64 DDK declarations. Their licensing and attribution notices are in [licenses](licenses/). Windows guest screenshots document interoperability. Operating system images and vendor driver packages are supplied separately by the tester."
- **`src/mmdrv/wdmwave.c`,** lines 15 and 16, as of the earlier answer (history; they read differently now, see "The contributors named", below): "Copyright (c) 2026 Retro Driver Consortium. Original author: ages2001." and "SPDX-License-Identifier: GPL-2.0-or-later", in the form of the rdc-usb repositories' notices, at the maintainers' answer (maintainers: "change to GPL 2.0 or later also change to retro driver consortium"; roadmap question 16). It read "Copyright (c) 2026 ages2001. MIT License (see LICENSE)." as imported, which the first commit of `main` keeps. No other imported file under `src` carries a copyright, licence or SPDX line (roadmap question 10).
- **The documents** carry the document notice line under their titles (maintainers, roadmap question 26: (b), against the recommendation), one wording in every tracked Markdown file: "Copyright (c) 2026 Retro Driver Consortium. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md." They are under CC BY 4.0 by `LICENSE-docs.md` (roadmap question 7, answered). Without the line, and covered by `LICENSE-docs.md`'s statement: the `LICENSE` files themselves, `src/qa/RESULTS.md` (an imported record, kept as it arrived), and the captured evidence under `docs/testing/` and `src/qa/evidence/`, kept exactly as captured. `scripts/check-text.py` checks the line.
- **The contributors named** (roadmap questions 10 and 16; maintainers: "ages2001 agreed MIT was a mistake. It was supposed to be GPL 2 or later. Will be Retro Driver Consortium with ages2001 and yeokm1 named as contributors."; and "All code RDC-winwdm is GPL 2 or later. Documents follow CC BY 4. As per xhci98 style."): put to them as: "5. rdc-winwdm questions 10 and 16: the imported LICENSE named \"WINWDM contributors\", and src/mmdrv/wdmwave.c carries \"Copyright (c) 2026 ages2001. MIT License (see LICENSE)\" while LICENSE now holds the GPL. Who wrote wdmwave.c, and may its line follow the repository's GPL-2.0-or-later?" and, as the follow-up, "5 follow-up, winwdm: you said ages2001 agreed MIT was a mistake, it was meant to be GPL 2 or later, and it will be Retro Driver Consortium with ages2001 and yeokm1 named as contributors. Where should that apply?" Recorded as their statements, with no conclusion written here. All the code of this repository is GPL-2.0-or-later; the MIT notice of `wdmwave.c` was a mistake, as the maintainers report that ages2001 agreed. `src/mmdrv/wdmwave.c` lines 15 and 16 now read "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1." and "SPDX-License-Identifier: GPL-2.0-or-later"; `README.md`'s licence line begins "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1."; the document notice line, the one wording of every tracked Markdown document, reads "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md." (it read "Copyright (c) 2026 Retro Driver Consortium. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md." before); `LICENSE-docs.md` follows xHCI98's `LICENSE-docs.md` in its statement, its scope and its credit form. `LICENSE` is unchanged, the bare text of the GPL. The sentences are drafts for the maintainers to approve. Nothing tracked carries the MIT text of the first import now; it is kept in the first commit of `main`.

- **`LICENSE-docs.md`** states CC BY 4.0, "SPDX-License-Identifier: CC-BY-4.0", for every Markdown file tracked here, with the line "Copyright (c) 2026 Retro Driver Consortium.", in the rdc-usb repositories' form (maintainers: "CC BY 4.0 (Recommended)"; roadmap question 7).

## What is WINWDM's own

Everything under `src` but what the next sections name, the artwork under `src/resources` (drawn by `src/resources/art.py`), and the built files in `bin/` as far as they are built from it. `README.md` calls this "Original WINWDM source and artwork". The checks under `scripts` (`check-text.py`, `check-lists.py`, `check-imports.py`) and the import lists of `scripts/imports` are written new for this repository; `check-imports.py` follows the approach of rdc-usb-windows' `scripts/check-imports.ps1`, read, with no code copied (its opening comment). The lists hold names an image imports, and, for the VMM images, VxD device ids and service numbers, facts of the kits `docs/references/README.md` names, taken as `src/kernel/*.asm` calls them.

## Third-party notices (`licenses/`)

Each describes something the built files carry or the build uses (`README.md`, "License"); the notices are kept as they are.

| File | What it covers, as `README.md` says | What the notice states |
|---|---|---|
| `licenses/MinGW-w64.txt` (1070 lines) | "The build uses MinGW-w64 DDK declarations." | A Debian-format copyright file of mingw-w64; its first stanza (`Files: *`) "Copyright: 2009-2016 the mingw-w64 project", "License: ZPL-2.1"; the stanza listing `mingw-w64-headers/ddk/include/ddk/portcls.h`, `ndis*.h`, `ntddk.h` and the other DDK headers (the stanza of lines 44 to 183, which also lists `mingw-w64-headers/include/*`) states "Copyright: public-domain" and "License: public-domain"; other stanzas name LGPL-2.1+, GPL-2+, GPL-3+, BSD, expat and others for other files. |
| `licenses/NSIS.txt` (144 lines) | "The Explorer installer includes the NSIS zlib stub and plugins compiled for i386." | "Copyright (C) 1999-2025 Contributors"; NSIS under the zlib/libpng license, its zlib module under the zlib/libpng license, its bzip2 module under the bzip2 license, its LZMA module under the Common Public License version 1.0; the three texts follow. |
| `licenses/Open-Watcom.txt` (350 lines) | "The Windows applications link the Open Watcom runtime." | The Sybase Open Watcom Public License version 1.0. |

How each part sits beside GPL-2.0-or-later is the maintainers' to judge; on the Open Watcom runtime they have answered (maintainers: "Rebuild without it (Recommended)"; roadmap question 17): the Win16 and Win32 programs are to be rebuilt without it (roadmap task 0.10), and until then link it as described below. This record states what each part says. What links what, from `src/Makefile` and `src/installer`: the Win16 and Win32 programs (`SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` of `WIN3` and `NT3`, `KITCHK.EXE`, the QA programs) are built with Open Watcom's `wcc`/`wcc386` and `wlink`; `bin/DESKTOP/SETUP.EXE` is made by `makensis` from `src/installer/desktop.nsi` with the zlib stub and the nsDialogs and System plugins; the kernel images, the class modules and `WDMHOST.SYS` are built with MinGW-w64's GCC against its DDK headers and import libraries, `WDMHOST.SYS` also linking `-lgcc` (no notice for GCC's runtime library is in `licenses/`).

## Declarations and facts taken from other projects

- **`src/host/pcwavert.h`:** "The WaveRT interfaces of portcls.h, which declares them only for NTDDI_VISTA and later (the host is built for 0x0500): lines 1745-1979 of mingw-w64 portcls.h." (its lines 1 and 2). The mingw-w64 version those lines were read at is not named.
- **`src/host/husb.c`:** "The structure layouts below follow winusbcli.h of WINUSB (GPL-2.0, same author), version 3." (its lines 22 and 23). WINUSB's repository and commit are not named. The "same author" is ages2001, WINUSB's author (maintainers: "Yes, ages2001"; put to them as: "rdc-winwdm husb.c follows winusbcli.h of WINUSB, 'same author'. Is WINUSB's author (the 'same author') ages2001?").
- **The WDM version constants** come from Microsoft's `wdm.h` of the Microsoft.Windows.WDK.x64 10.0.28000.2526 package (`README.md`, first paragraph, and "Build on Linux"); the header itself is not tracked.
- **QEMU's devices** (`pci-testdev`, the EDU device, `usb-bulkperf`, the AC'97 and ES1370 models) are read as the guests' hardware, from QEMU's documentation, which `README.md` links.

## Authorship

"ages2001", named in `src/mmdrv/wdmwave.c` as its original author, is WINUSB's author: rdc-usb-windows's `docs/legal-provenance.md` quotes its `README.md`, "This repository started life from https://github.com/yeokm1/xhci98/ and https://github.com/ages2001/WINusb". So the "same author" of WINUSB that `src/host/husb.c` names is ages2001. WINWDM's authors (maintainers: "Winwdm initial idea came from yeokm1. Coauthored by yeokm1 and ages2001."): the initial idea came from yeokm1, and WINWDM is coauthored by yeokm1 and ages2001. The copyright holder is the Retro Driver Consortium ("The licence statements, as they stand"); this names the authors only (roadmap question 10, answered). The maintainers have since named ages2001 and yeokm1 as contributors in the notices ("The contributors named", above).

## Code that may come in

USBNT 1.3 and WINUSB's `src/nt` are under GPL-2.0-or-later, so their code may come in, each file with its provenance recorded here in the commit that brings it (maintainers: "Yes, USBNT too (Recommended)"), and WINUSB's code as the maintainers said of WINUSB 1.4-pre in the rdc-usb repositories (maintainers: "Just get the code from there, no need to cite or commit."): WINUSB's repository is not committed here, and each file that comes in is still recorded here (`AGENTS.md`, "Third-party material and provenance"). Nothing of them has come in yet.

## ReactOS 0.4.16-release: files that may be adapted

The maintainers allowed function bodies to be adapted from ReactOS (maintainers: "Adapt compatible files (Recommended)"). The option read: "Allow adapting function bodies from files whose own header says GPL-2.0-or-later, LGPL-or-later, MIT or BSD, into rdc-winwdm, windows, class and DOS, each with a provenance entry (URL, tag, commit, SHA-256, notices kept), like WINUSB. 'See COPYING' (v2 text only), MS-PL and header-less files stay reading only, so the repos keep 'or later'. Core stays reading only (MPL)."

- **The source:** ReactOS, https://github.com/reactos/reactos, release `0.4.16-release`, commit `822e8647792a2c43f033e3e00ed273d59f163c7b` (the tag's target); the archive is https://codeload.github.com/reactos/reactos/tar.gz/refs/tags/0.4.16-release, SHA-256 `978d2f7770cda793df05929f01e5ea2ff4939140982fa1a5bdb4e12c941e91d9`. The tree is read from a local copy kept outside this repository and is never tracked.
- **What may be adapted:** a function body of a file whose own header says GPL-2.0-or-later (including "GPL-2.0+"), LGPL-2.0-or-later or LGPL-2.1-or-later, MIT, or BSD (including "See COPYING.ARM", the BSD-2-Clause notice of the ReactOS Portable Systems Group). This repository's code is GPL-2.0-or-later, so a file is taken only on what its own header says.
- **What stays reading only** (facts as "Facts from other open-source stacks" allows): a file whose header says only "GPL - See COPYING" or "See COPYING" (a GPL version 2 text, with no "or later" stated, which the repository's "or later" would not match); the Microsoft Public License files (the WDK sample code of ReactOS's storage class drivers); a file with no licence line; and any file whose header is not one of the list above.
- **Each adapted file has its own entry** here, added in the commit that brings it in: in "Code that may come in", above, or a section of its own beside it. The entry gives the file here, the ReactOS path, the tag and commit above, the SHA-256 of the ReactOS file, the licence line as the file states it, and the notices kept: every copyright, licence and disclaimer notice of the source stays beside the adapted text, and the adapted file says it was changed.
- **ReactOS is NT 5.x.** Every function adapted is checked against the WDM 1.0 surface and the older systems this work supports before it is used; structures, calls and IRP flow that exist only from Windows XP are not assumed on them.
- **rdc-usb-core** (MPL-2.0) takes nothing from ReactOS: it is reading only there.

## The VMM backend's second stage

Design record 0004's services (`src/kernel/vxd_host.h`, `src/kernel/vxd_*.c` of stage 2, `src/kernel/vxd_plat.asm` and their host tests `src/qa/vmm_*_test.c` with the stand-in headers under `src/qa/vmm_*_host`) are written new for this repository. rdc-usb-windows' `src/ntwdm/wdmpnp.c` (Windows 98 SE's start order) and `src/vxd/rdcuvxd.c` (a CONFIGMG walk), both GPL-2.0-or-later, were read for their order and calls; nothing was taken from them, from USBNT, from WINUSB, from xHCI98 or from any Linux-derived file. The Windows 95 interfaces (service numbers, structure layouts, constants) are facts taken from the Windows 98 SE DDK's headers, each named with its SHA-256 in `docs/references/README.md`; the WDM declarations are MinGW-w64's DDK headers, as for the rest of the tree.

Design record 0005's files (`src/kernel/wdmrtl.c`, `wdmrtl.h`, `wdmsvc.c`, `wdmsvc.h`, `vxd_wdm.c`, `src/host/hwdm.c`, `src/qa/wdm_level_surface.py`, `wdm110_test.c`, `wdmrtl_test.c`, `vmm_wdm_test.c` and the stand-in header under `src/qa/vmm_wdm_host`, which extends `src/qa/vmm_hio_host`'s) are written new for this repository. `src/qa/wdm110_names.h`, `wdm110v_names.h` and the four `wdm110*.def` files are lists of names, written by `wdm_level_surface.py` from the import library `docs/references/README.md` names. The two constants of `rand` are those of Microsoft's C run time, taken as its interface: they decide the numbers a seed gives. GUID and string conversion follow `src/host/hkernel2.c`'s, this tree's own.

## The WDM 1.0 surface

Roadmap tasks 1.1 and 1.2. Design record 0022's script `src/qa/vxd_export_tables.py` is written new for this repository; it reads `wdm.lib` with `wdm_level_surface.py`'s reader. The LE format's fields it reads and the service number and arguments of `_PELDR_AddExportTable` are facts, the service's from the Windows 98 DDK's `vxdldr.h` (`docs/references/README.md`). `docs/testing/wdm-10-surface/surface.csv` and `coverage.csv` are lists of names, written by the script from the files `docs/references/README.md`, "The WDM 1.0 surface", names; none of those files is tracked.

## The WDM 1.20 surface

Roadmap task 1.5. Nothing written yet; what its code and its name lists take from elsewhere is recorded here in the commit that brings them.

## The Windows 3.x platform

Roadmap tasks 2.2 and 2.3: the VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11, its device tree, settings file and loader client. Design record 0009's files (`src/kernel/vxd_plat31.c`, `vxd_plat31.h`, `vxd_plat31.asm`, `vxd_ini31.c`, `vxd_ini31.h`, `vxd_tree.h`, `vxd_cm95.c`, `vxd_tree31.c`, `vxd_tree31.h`, `src/mk/w3x.mk` and the host tests `src/qa/vmm_plat31_test.c`, `vmm_ini31_test.c` and `vmm_tree31_test.c`) are written new for this repository. The VMM's and VPICD's service numbers, the client register structure, the page allocation flags and `VPICD_IRQ_Descriptor`'s fields are facts taken from the Windows 3.0 and 3.1 DDKs' headers, each named with its SHA-256 in `docs/references/README.md`, "Windows 3.x"; a few values are those of the Windows 98 SE DDK's `VMM.H`, named there too. Three more sources of facts are named there with their SHA-256: the Windows 98 SE DDK's `CFGMGR32.H` (two `CONFIGRET` values of `vxd_tree31.c`), and of the Windows 3.0 DDK `PDB.INC` (the PSP's saved user stack offset, `vxd_plat31.asm`) and the `PAGESWAP` sample's `PAGESWAP.ASM`, whose order of calls `vxd_plat31.asm` follows to call MS-DOS by nested V86 execution (the current PSP read, its saved user stack put back after the call); no code was taken from it.

## NDIS

Roadmap tasks 6.2 to 6.8: the NDIS 5 miniport host, its translators to each system's NDIS and the full NDIS layer of Windows 3.0 and 3.1. Nothing written yet; recorded here in the commit that brings it.

## The supplicant

Roadmap task 6.9: wpa_supplicant, its notices kept and its provenance recorded here when it comes in (roadmap question 18). Nothing has come in yet.

## The programs without Open Watcom's runtime

Roadmap task 0.10: what replaces the runtime in the Win16 and Win32 programs. Nothing written yet; recorded here in the commit that brings it.

## Third-party captures in the evidence

`src/qa/evidence` tracks 47 PNG screenshots of Microsoft Windows and ReactOS guests and `hid-keyboard.bin`, 89 bytes of QEMU USB keyboard reports captured in a guest; `README.md`: "Windows guest screenshots document interoperability." The text evidence names Microsoft's drivers (`ICHAUD.SYS`, `ES1370MP.SYS`, `HIDPARSE.SYS`, `USBAUDIO.SYS` and others) by file name, version and hash; none of those drivers is tracked. They stay, recorded here (maintainers: "Accept all (Recommended)"; roadmap question 9).

## Microsoft's files

No Microsoft file is tracked: no driver, no DDK header, no install media. `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` in `bin/` are WINWDM's own builds with the framework's names (`AGENTS.md`, "No framework file of Windows is copied").

## Keeping this record true

A commit that adds code from elsewhere, takes a declaration or fact from another project, adds a notice to `licenses/`, or changes a licence statement updates the section it concerns here in the same commit.
