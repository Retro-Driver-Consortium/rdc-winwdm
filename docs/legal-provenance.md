# Legal and provenance

The record of where the contents of this repository come from: what is WINWDM's own, what is third-party, what the built files carry, and the rules for what may be taken from elsewhere. `AGENTS.md`, "Third-party material and provenance", states the rules that bind day-to-day work and points here for the record.

## What this record is

- **A record of facts.** It says what this repository holds, where each part came from, and what each source says about itself. It is not a legal opinion and states no conclusion about whether any act it describes is permitted anywhere. Do not quote it as clearance for anything, and do not add a conclusion to it (`AGENTS.md`).
- **Written so a fresh clone can check it.** Every file is named by its path; every third-party artifact by filename and SHA-256; every source by its repository, version and commit where it has them. No upstream tag is cited.
- **Kept true in the same change.** A change that brings code in, takes a fact from another project, or relies on a third-party artifact updates this file in the same commit.

## The import

The tree arrived as the maintainers placed it, the WINWDM 1.1-pre tree: the first commit of `main`, every file byte for byte (`docs/testing/import-and-host-tests.md`, section 1). Its `SHA256SUMS` lists 295 of its files, each matching; 15 files besides that listing are not in it (roadmap question 13).

## The licence statements, as they stand

Quoted as they stand; nothing is concluded from them.

- **The decision** (maintainers: "WINWDM license is meant to GPL 2 or later. Please change it"): the code is under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later` (roadmap, "Decided"). The tree arrived under the MIT License; the first commit of `main` keeps that `LICENSE` (the MIT License, with the line "Copyright (c) 2026 WINWDM contributors", 21 lines) and `README.md` as they arrived.
- **`LICENSE`** is the text of the GNU General Public License, version 2, from its title, "GNU GENERAL PUBLIC LICENSE", and its version line, "Version 2, June 1991", to its last line, "Public License instead of this License." (339 lines), the same text as rdc-usb-windows's `LICENSE` (SHA-256 of its LF form `8177f97513213526df2cf6184d8ff986c675afb514d4e68a404010521b880643`). It carries no notice of this project's own; the statement of which versions apply, and the copyright line carried from the MIT `LICENSE`, are `README.md`'s.
- **`README.md`, "License":** "Copyright (c) 2026 WINWDM contributors. Original WINWDM source and artwork are under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later`; the licence's text is in [LICENSE](LICENSE). The Windows applications link the Open Watcom runtime. Its source is available from the [Open Watcom project](https://github.com/open-watcom/open-watcom-v2). The Explorer installer includes the NSIS zlib stub and plugins compiled for i386. The build uses MinGW-w64 DDK declarations. Their licensing and attribution notices are in [licenses](licenses/). Windows guest screenshots document interoperability. Operating system images and vendor driver packages are supplied separately by the tester."
- **`src/mmdrv/wdmwave.c`,** line 15: "Copyright (c) 2026 ages2001. MIT License (see LICENSE).", unchanged by the decision, since whether "ages2001" is one of the maintainers is not recorded (roadmap question 16). No other file under `src` carries a copyright, licence or SPDX line, so no other source file was changed by the decision (roadmap question 10).
- **The documents written by the standards** (`AGENTS.md`, `CLAUDE.md`, `docs/`, `scripts/`) carry no notice of their own (roadmap question 7).

## What is WINWDM's own

Everything under `src` but what the next sections name, the artwork under `src/resources` (drawn by `src/resources/art.py`), and the built files in `bin/` as far as they are built from it. `README.md` calls this "Original WINWDM source and artwork".

## Third-party notices (`licenses/`)

Each describes something the built files carry or the build uses (`README.md`, "License"); the notices are kept as they are.

| File | What it covers, as `README.md` says | What the notice states |
|---|---|---|
| `licenses/MinGW-w64.txt` (1070 lines) | "The build uses MinGW-w64 DDK declarations." | A Debian-format copyright file of mingw-w64; its first stanza (`Files: *`) "Copyright: 2009-2016 the mingw-w64 project", "License: ZPL-2.1"; the stanza listing `mingw-w64-headers/ddk/include/ddk/portcls.h`, `ndis*.h`, `ntddk.h` and the other DDK headers (the stanza of lines 44 to 183, which also lists `mingw-w64-headers/include/*`) states "Copyright: public-domain" and "License: public-domain"; other stanzas name LGPL-2.1+, GPL-2+, GPL-3+, BSD, expat and others for other files. |
| `licenses/NSIS.txt` (144 lines) | "The Explorer installer includes the NSIS zlib stub and plugins compiled for i386." | "Copyright (C) 1999-2025 Contributors"; NSIS under the zlib/libpng license, its zlib module under the zlib/libpng license, its bzip2 module under the bzip2 license, its LZMA module under the Common Public License version 1.0; the three texts follow. |
| `licenses/Open-Watcom.txt` (350 lines) | "The Windows applications link the Open Watcom runtime." | The Sybase Open Watcom Public License version 1.0. |

How each part sits beside GPL-2.0-or-later is the maintainers' to judge (roadmap question 17); this record states what each part says. What links what, from `src/Makefile` and `src/installer`: the Win16 and Win32 programs (`SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` of `WIN3` and `NT3`, `KITCHK.EXE`, the QA programs) are built with Open Watcom's `wcc`/`wcc386` and `wlink`; `bin/DESKTOP/SETUP.EXE` is made by `makensis` from `src/installer/desktop.nsi` with the zlib stub and the nsDialogs and System plugins; the kernel images, the class modules and `WDMHOST.SYS` are built with MinGW-w64's GCC against its DDK headers and import libraries, `WDMHOST.SYS` also linking `-lgcc` (no notice for GCC's runtime library is in `licenses/`).

## Declarations and facts taken from other projects

- **`src/host/pcwavert.h`:** "The WaveRT interfaces of portcls.h, which declares them only for NTDDI_VISTA and later (the host is built for 0x0500): lines 1745-1979 of mingw-w64 portcls.h." (its lines 1 and 2). The mingw-w64 version those lines were read at is not named.
- **`src/host/husb.c`:** "The structure layouts below follow winusbcli.h of WINUSB (GPL-2.0, same author), version 3." (its lines 22 and 23). WINUSB's repository and commit are not named.
- **The WDM version constants** come from Microsoft's `wdm.h` of the Microsoft.Windows.WDK.x64 10.0.28000.2526 package (`README.md`, first paragraph, and "Build on Linux"); the header itself is not tracked.
- **QEMU's devices** (`pci-testdev`, the EDU device, `usb-bulkperf`, the AC'97 and ES1370 models) are read as the guests' hardware, from QEMU's documentation, which `README.md` links.

## Third-party captures in the evidence

`src/qa/evidence` tracks 47 PNG screenshots of Microsoft Windows and ReactOS guests and `hid-keyboard.bin`, 89 bytes of QEMU USB keyboard reports captured in a guest; `README.md`: "Windows guest screenshots document interoperability." The text evidence names Microsoft's drivers (`ICHAUD.SYS`, `ES1370MP.SYS`, `HIDPARSE.SYS`, `USBAUDIO.SYS` and others) by file name, version and hash; none of those drivers is tracked. Whether the captures stay is roadmap question 9.

## Microsoft's files

No Microsoft file is tracked: no driver, no DDK header, no install media. `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` in `bin/` are WINWDM's own builds with the framework's names (`AGENTS.md`, "No framework file of Windows is copied").

## Keeping this record true

A commit that adds code from elsewhere, takes a declaration or fact from another project, adds a notice to `licenses/`, or changes a licence statement updates the section it concerns here in the same commit.
