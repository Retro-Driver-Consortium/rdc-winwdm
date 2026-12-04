# Legal and provenance

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The record of where the contents of this repository come from: what is WINWDM's own, what is third-party, what the built files carry, and the rules for what may be taken from elsewhere. `AGENTS.md`, "Third-party material and provenance", states the rules that bind day-to-day work and points here for the record.

## What this record is

- **A record of facts.** It says what this repository holds, where each part came from, and what each source says about itself. It is not a legal opinion and states no conclusion about whether any act it describes is permitted anywhere. Do not quote it as clearance for anything, and do not add a conclusion to it (`AGENTS.md`).
- **Written so a fresh clone can check it.** Every file is named by its path; every third-party artifact by filename and SHA-256; every source by its repository, version and commit where it has them. No upstream tag is cited.
- **Kept true in the same change.** A change that brings code in, takes a fact from another project, or relies on a third-party artifact updates this file in the same commit.

## The import

The tree arrived as the maintainers placed it, the WINWDM 1.1-pre tree: the first commit of `main`, every file byte for byte (`docs/testing/import-and-host-tests.md`, section 1). Its `SHA256SUMS` lists 295 of its files, each matching; 15 files besides that listing are not in it; they are part of the import, as placed (maintainers: "Accept all (Recommended)"; roadmap question 13). `SHA256SUMS` itself is no longer tracked (question 2); the first commit of `main` keeps it. Its built files, `bin/`, are no longer tracked either (maintainers: "Remove bin/ now"; roadmap task 0.11 and question 1): the first commit of `main` keeps them, and `releases/1.1-pre.md` names each with its size and SHA-256.

## The licence statements, as they stand

Quoted as they stand; nothing is concluded from them.

- **The decision** (maintainers: "WINWDM license is meant to GPL 2 or later. Please change it"): the code is under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later` (roadmap, "Decided"). The tree arrived under the MIT License; the first commit of `main` keeps that `LICENSE` (the MIT License, with the line "Copyright (c) 2026 WINWDM contributors", 21 lines) and `README.md` as they arrived.
- **`LICENSE`** is the text of the GNU General Public License, version 2, from its title, "GNU GENERAL PUBLIC LICENSE", and its version line, which names version 2, to its last line, "Public License instead of this License." (339 lines), the same text as rdc-usb-windows's `LICENSE` (SHA-256 of its LF form `8177f97513213526df2cf6184d8ff986c675afb514d4e68a404010521b880643`). It carries no notice of this project's own; the statement of which versions apply, and the copyright line carried from the MIT `LICENSE`, are `README.md`'s.
- **The copyright holder:** The copyright holder of `README.md`'s line and of every file written new here is the Retro Driver Consortium (maintainers: "Yes, Retro Driver Consortium (Recommended)"), the option put to them being that `README.md` and every new file name the Retro Driver Consortium as the copyright holder, matching `src/mmdrv/wdmwave.c`. A new source file's notice, in its opening comment, is the form of `wdmwave.c`: "Copyright (c) 2026 Retro Driver Consortium." and "SPDX-License-Identifier: GPL-2.0-or-later"; where a file has a named original author, the first line also names that author, as "Copyright (c) 2026 Retro Driver Consortium. Original author: ages2001." did in `wdmwave.c`, the form agreed in the rdc-usb repositories (see "The contributors named", below, for what `wdmwave.c` reads now). `README.md`'s line read "Copyright (c) 2026 WINWDM contributors", carried from the imported MIT `LICENSE`, until this answer. `scripts/check-text.py` and the source files written for record 0003 (under `src/host` and `src/qa`) carry the notice.
- **`README.md`, "License":** "Copyright (c) 2026 Retro Driver Consortium. Original WINWDM source and artwork are under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later`; the licence's text is in [LICENSE](LICENSE). The documentation is under the Creative Commons Attribution 4.0 International License, SPDX `CC-BY-4.0`, as [LICENSE-docs.md](LICENSE-docs.md) says. The Windows applications link the Open Watcom runtime. Its source is available from the [Open Watcom project](https://github.com/open-watcom/open-watcom-v2). The Explorer installer includes the NSIS zlib stub and plugins compiled for i386. The build uses MinGW-w64 DDK declarations. Their licensing and attribution notices are in [licenses](licenses/). Windows guest screenshots document interoperability. Operating system images and vendor driver packages are supplied separately by the tester."
- **`src/mmdrv/wdmwave.c`,** lines 15 and 16, as of the earlier answer (history; they read differently now, see "The contributors named", below): "Copyright (c) 2026 Retro Driver Consortium. Original author: ages2001." and "SPDX-License-Identifier: GPL-2.0-or-later", in the form of the rdc-usb repositories' notices, at the maintainers' answer (maintainers: "change to GPL 2.0 or later also change to retro driver consortium"; roadmap question 16). It read "Copyright (c) 2026 ages2001. MIT License (see LICENSE)." as imported, which the first commit of `main` keeps. No other imported file under `src` carries a copyright, licence or SPDX line (roadmap question 10).
- **The documents** carry the document notice line under their titles (maintainers, roadmap question 26: (b), against the recommendation), one wording in every tracked Markdown file: "Copyright (c) 2026 Retro Driver Consortium. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md." They are under CC BY 4.0 by `LICENSE-docs.md` (roadmap question 7, answered). Without the line, and covered by `LICENSE-docs.md`'s statement: the `LICENSE` files themselves, `src/qa/RESULTS.md` (an imported record, kept as it arrived), and the captured evidence under `docs/testing/` and `src/qa/evidence/`, kept exactly as captured. `scripts/check-text.py` checks the line.
- **The contributors named** (roadmap questions 10 and 16; maintainers: "ages2001 agreed MIT was a mistake. It was supposed to be GPL 2 or later. Will be Retro Driver Consortium with ages2001 and yeokm1 named as contributors."; and "All code RDC-winwdm is GPL 2 or later. Documents follow CC BY 4. As per xhci98 style."): put to them as: "5. rdc-winwdm questions 10 and 16: the imported LICENSE named \"WINWDM contributors\", and src/mmdrv/wdmwave.c carries \"Copyright (c) 2026 ages2001. MIT License (see LICENSE)\" while LICENSE now holds the GPL. Who wrote wdmwave.c, and may its line follow the repository's GPL-2.0-or-later?" and, as the follow-up, "5 follow-up, winwdm: you said ages2001 agreed MIT was a mistake, it was meant to be GPL 2 or later, and it will be Retro Driver Consortium with ages2001 and yeokm1 named as contributors. Where should that apply?" Recorded as their statements, with no conclusion written here. All the code of this repository is GPL-2.0-or-later; the MIT notice of `wdmwave.c` was a mistake, as the maintainers report that ages2001 agreed. `src/mmdrv/wdmwave.c` lines 15 and 16 now read "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1." and "SPDX-License-Identifier: GPL-2.0-or-later"; `README.md`'s licence line begins "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1."; the document notice line, the one wording of every tracked Markdown document, reads "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md." (it read "Copyright (c) 2026 Retro Driver Consortium. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md." before); `LICENSE-docs.md` follows xHCI98's `LICENSE-docs.md` in its statement, its scope and its credit form. `LICENSE` is unchanged, the bare text of the GPL. Nothing tracked carries the MIT text of the first import now; it is kept in the first commit of `main`.

Roadmap question 566 records wording approval for those sentences.

- **`LICENSE-docs.md`** states CC BY 4.0, "SPDX-License-Identifier: CC-BY-4.0", for every Markdown file tracked here, with the line "Copyright (c) 2026 Retro Driver Consortium.", in the rdc-usb repositories' form (maintainers: "CC BY 4.0 (Recommended)"; roadmap question 7).

## What is WINWDM's own

Everything under `src` but what the next sections name, the artwork under `src/resources` (drawn by `src/resources/art.py`), and the built files of a release (its kit, tracked in `releases/rdc-winwdm-<version>/` and recorded in `releases/`) as far as they are built from it. `README.md` calls this "Original WINWDM source and artwork". The checks under `scripts` (`check-text.py`, `check-lists.py`, `check-imports.py`) and the import lists of `scripts/imports` are written new for this repository; `check-imports.py` follows the approach of rdc-usb-windows' `scripts/check-imports.ps1`, read, with no code copied (its opening comment). The lists hold names an image imports, and, for the VMM images, VxD device ids and service numbers, facts of the kits `docs/references/README.md` names, taken as `src/kernel/*.asm` calls them.

## Third-party notices (`licenses/`)

Each describes something the built files carry or the build uses (`README.md`, "License"); the notices are kept as they are.

| File | What it covers, as `README.md` says | What the notice states |
|---|---|---|
| `licenses/MinGW-w64.txt` (1070 lines) | "The build uses MinGW-w64 DDK declarations." | A Debian-format copyright file of mingw-w64; its first stanza (`Files: *`) "Copyright: 2009-2016 the mingw-w64 project", "License: ZPL-2.1"; the stanza listing `mingw-w64-headers/ddk/include/ddk/portcls.h`, `ndis*.h`, `ntddk.h` and the other DDK headers (the stanza of lines 44 to 183, which also lists `mingw-w64-headers/include/*`) states "Copyright: public-domain" and "License: public-domain"; other stanzas name LGPL-2.1+, GPL-2+, GPL-3+, BSD, expat and others for other files. |
| `licenses/NSIS.txt` (144 lines) | "The Explorer installer includes the NSIS zlib stub and plugins compiled for i386." | "Copyright (C) 1999-2025 Contributors"; NSIS under the zlib/libpng license, its zlib module under the zlib/libpng license, its bzip2 module under the bzip2 license, its LZMA module under the Common Public License version 1.0; the three texts follow. |
| `licenses/Open-Watcom.txt` (350 lines) | "The Windows applications link the Open Watcom runtime." | The Sybase Open Watcom Public License version 1.0. |
| `licenses/GCC-runtime-library-exception.txt` (72 lines) | (not named in `README.md`) | The GCC Runtime Library Exception, version 3.1, as the copyright file of the Ubuntu package `gcc-mingw-w64-base` 13.2.0-6ubuntu1+26.1 (the toolchain of `docs/testing/build-reproduction.md`, section 1) gives it, its lines 251 to 322 (the file's SHA-256 `a481f772f7a53335f13b32c6c54eb1c8577ce97704edd3757ab7ed4287a8e96a`), copied unchanged but for CRLF line endings, its version line's date kept as a notice is kept (`AGENTS.md`, "Commits and tracked text", keeps a copyright notice's year; this is the licence's own text): "an additional permission under section 7 of the GNU General Public License, version 3", for the runtime libraries of GCC, of which `WDMHOST.SYS` links `libgcc` (`-lgcc`). |
| `licenses/wpa_supplicant.txt` (87 lines) | "The kit's WPA and WPA2 supplicant (`WKWPA.EXE`, `WKWPASVC.EXE`) is built from wpa_supplicant 2.12." | The upstream README's licence section (Copyright (c) 2002-2026, Jouni Malinen and contributors; the BSD licence of three clauses) and the upstream COPYING, unchanged, as `src/wpa/upstream` holds them. The notice travels in the kit's `licenses` folder because the programs carry the supplicant's code in binary form.

How each part sits beside GPL-2.0-or-later is the maintainers' to judge; on the Open Watcom runtime they have answered (maintainers: "Rebuild without it (Recommended)"; roadmap question 17): the Win16 and Win32 programs are to be rebuilt without it (roadmap task 0.10), and until then link it as described below. This record states what each part says. What links what, from `src/Makefile` and `src/installer`: the Win16 and Win32 programs (`SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` of `WIN3` and `NT3`, `KITCHK.EXE`, the QA programs) are built with Open Watcom's `wcc`/`wcc386` and `wlink`; `bin/DESKTOP/SETUP.EXE` is made by `makensis` from `src/installer/desktop.nsi` with the zlib stub and the nsDialogs and System plugins; the kernel images, the class modules, `WDMHOST.SYS` and the test drivers are built with MSVC 6.0 against the Windows 2000 DDK's headers, with this repository's declarations for what that DDK lacks (`src/kernel/msvc/`, `src/kernel/wkddk.h`, above), and the NT 4.0 and Windows 2000 DDKs' import libraries, no library of the compiler linked (`-Zl`, `link -nodefaultlib`), their 64-bit arithmetic from this repository's `src/host/hmath.asm` and `hmathc.c`, and the VMM images linked by JWlink (design record 0028; the kits in `docs/references/README.md`). Before that record they were built with MinGW-w64's GCC against its DDK headers and import libraries, `WDMHOST.SYS` also linking `-lgcc`, whose notice is `licenses/GCC-runtime-library-exception.txt` (roadmap task 0.10). The Win16 and Win32 programs built from this tree link no part of Open Watcom's library: they link the run time of `src/rt` ("The programs without Open Watcom's runtime", below); the programs in `bin/` as placed link Open Watcom's runtime.

## Declarations and facts taken from other projects

- **`src/host/pcwavert.h`:** "The WaveRT interfaces of portcls.h, which declares them only for NTDDI_VISTA and later (the host is built for 0x0500): lines 1745-1979 of mingw-w64 portcls.h." (its lines 1 and 2). The mingw-w64 version those lines were read at is not named.
- **`src/host/husb_bridge.h`:** WINUSB 1.4-pre's `src/nt/src/winusbcli.h`
  gives the version 3 and 4 table, device and transfer layouts, speed and
  status values, and the IRQL rules for submission. The reference is the
  maintainers' source snapshot of [ages2001/WINusb](https://github.com/ages2001/WINusb).
  The source archive SHA-256 is
  `85d362e9413a0ec8b0910a1dcce116162b80a3064b040764b2ee474f162d4a1a`.
  The archive has no commit metadata. Header SHA-256
  `bc8806707f0a4c5d3967d709e3eed41855565ecb215b671e5d3460d8d2d9f415`.
- **`src/host/husb_urb.c` and `src/qa/usb_bridge_host/`:** The fixture
  uses the field order and alignment of the Windows 2000 DDK 5.00.2195
  USB declarations, with host-sized pointers. Sources are
  `inc/usbdi.h` (SHA-256 `9bae54984cb0a16e61f5310fb943cb899729f948ca0ed680ee12aff655e4736f`),
  `inc/usb100.h` (SHA-256 `41775b5c2254165157a99e85c9f7688d74db34bf2c7451d41e78b36a67d693d8`)
  and `inc/usbioctl.h` (SHA-256 `242e96e45f7a6a0086968d9cadd1a68b36ce8a99a0734f2c44e1694c5603c8a1`).
  Retrieve `WIN2KDDK.EXE` (SHA-256
  `e81728f182a278fc749abe32a366ae6726f15ca5f2c9e43912672707a4df2213`)
  from the [WDK and DDK archive releases](https://github.com/KunYi/WDK_DDKArchive/releases).
  The PDO's USBDI v1 layout, GUID and callback signatures follow XP DDK
  5.1.2600.1106 `inc/ddk/wdm/wxp/usbbusif.h` (SHA-256
  `8cae3a0e0ee2852550de87d9e4f144b7606735335ed70425a4a729759fae429c`).
  `USBD_STATUS_ISOCH_REQUEST_FAILED` comes from the Windows 2000 DDK's
  `usbdi.h`.
- **The WDM version constants** come from Microsoft's `wdm.h` of the Microsoft.Windows.WDK.x64 10.0.28000.2526 package (`README.md`, first paragraph, and "Build on Linux"); the header itself is not tracked.
- **`src/kernel/msvc/punknown.h`** (the MSVC build only; design record 0028, section 6): the kernel-mode `IUnknown` declarations of WDK 7.1.0's `inc/ddk/punknown.h` (SHA-256 `9dbcee2e4e97c609605429fb52ec47265eeefca937155ea5942e39e5d840bdd1`; the kit as `docs/references/README.md` names it): `IID_IUnknown` with that header's byte order (C0 in the third byte of `Data4`), the `IUnknown` interface's three methods in their order, `PUNKNOWN` and `PFNCREATEINSTANCE`. Declarations only; no other text of the header is taken.
- **`src/include/wdm_csq.h` and `src/include/wdm_interrupt.h`** (when the DDK lacks them; design record 0028, section 6): the layouts of `IO_CSQ`, `IO_CSQ_IRP_CONTEXT`, the cancel-safe queue's callback types and `IO_TYPE_CSQ*`, and of `IO_CONNECT_INTERRUPT_FULLY_SPECIFIED_PARAMETERS`, `IO_CONNECT_INTERRUPT_PARAMETERS` (its fully specified form only), `IO_DISCONNECT_INTERRUPT_PARAMETERS`, `CONNECT_FULLY_SPECIFIED` and `CONNECT_MESSAGE_BASED`, from WDK 7.1.0's `inc/ddk/wdm.h` (SHA-256 `f9765604e76bdb36b3456b11ec5a22db4be09dbb5154563390aa0440781e148d`). `src/kernel/wkddk.h` takes `STATUS_CONTINUE_COMPLETION`'s value from the same header.
- **`src/kernel/msvc/portcls.h`** (the MSVC build only; design record 0028, section 6): the PortCls declarations of mingw-w64's `ddk/portcls.h` as that header gives them to C, from the copy the GCC build compiles against (the Ubuntu package `mingw-w64-i686-dev` 13.0.0-2ubuntu1, SHA-256 `4d0c185e70e9fdc0ee8916e5623175ceaaa3affcaf1529b7dfc8481845d2591b`), whose header names ReactOS Kernel Streaming and Andrew Greenwood and says "This file is in the public domain.", the file's notice naming him as its original author, and which the stanza of `licenses/MinGW-w64.txt` listing `mingw-w64-headers/ddk/include/ddk/portcls.h` states as public domain; its C++ branches, `IMP_` macros, `PC_IMPLEMENTATION` blocks and the blocks for Windows XP and later left out. The method order of each interface was checked against WDK 7.1.0's `inc/ddk/portcls.h` (SHA-256 `17dba726435b41fe118290c1ababb3c774e45604a1f07c10584d982c73de1380`; `docs/testing/kernel-images-msvc.md`, section 6). The layouts of `DRMFORWARD` and `DRMRIGHTS` are WDK 7.1.0's `inc/ddk/drmk.h`'s (SHA-256 `94cb4cd0b7f1372581ce8244874568f94c222fb987e541110b062997c7727792`); mingw-w64's `ddk/drmk.h`, which names ReactOS and an author and states no licence, and which that stanza does not list, is not taken from.
- **The driver host's names from later DDKs** (the MSVC build only; design record 0028, section 6): in `src/kernel/wkddk.h`, `STATUS_DEBUGGER_INACTIVE` and `STATUS_FILE_TOO_LARGE` from WDK 7.1.0's `inc/api/ntstatus.h` (SHA-256 `aee943620b6fb54d21366d8861233bf17b38160197fe019b4d244a3c490f94c2`), and `CmResourceTypeMemoryLarge`, `POWER_SYSTEM_MAXIMUM`, the values of `DevicePropertyInstallState` and `DevicePropertyRemovalPolicy`, the layouts of `KSPIN_LOCK_QUEUE` and `KLOCK_QUEUE_HANDLE` and the x86 names `SLIST_ENTRY`, `_SLIST_ENTRY` and `PSLIST_ENTRY` from its `inc/ddk/wdm.h` (SHA-256 `f9765604e76bdb36b3456b11ec5a22db4be09dbb5154563390aa0440781e148d`); in `src/host/hdma.c`, the layout of Windows XP's `DMA_OPERATIONS` from the same `wdm.h`; in `src/host/host.h`, the declarations of `ZwDeleteValueKey` (`wdm.h`) and `PsInitialSystemProcess` (`inc/ddk/ntddk.h`, SHA-256 `5e2f8a81e82ae74bbbafaaf4e0ab9712e123d13ee751e4dee55c0941eff1e39c`); in `src/host/husb_urb.c`, `URB_FUNCTION_SYNC_RESET_PIPE_AND_CLEAR_STALL`, `URB_FUNCTION_SYNC_RESET_PIPE`, `URB_FUNCTION_SYNC_CLEAR_STALL` and `USBD_STATUS_ISO_TD_ERROR` from `inc/api/usb.h` (SHA-256 `6080d4df69b38f4b105aef0a04a4829fae386c7e46807aa8e7ca3bf4b18fd3fd`). Values, layouts and declarations only. In `src/qa/ks_pin_io.c` (the MSVC build only), the declaration of `ZwDeviceIoControlFile` from WDK 7.1.0's `inc/ddk/ntifs.h` (SHA-256 `e550436a26e8df53460434778a26073dcfab00b462c7f426fb40bcc4217e3fc2`).
- **`src/mmdrv/wdmwav16.c`** (design record 0049) uses the Windows 95 DDK's `INC16/SETUPX.H` for the prefix layout of `DEVICE_INFO`, the device-list and class-installer function signatures, and the value of `DIF_REMOVE`. The DDK member hash and the related device-installation reading are recorded in [the Windows 95 hosted WinMM test record](testing/winmm95.md).
- **QEMU's devices** (`pci-testdev`, the EDU device, `usb-bulkperf`, the AC'97 and ES1370 models) are read as the guests' hardware, from QEMU's documentation, which `README.md` links.

## Authorship

"ages2001", named in `src/mmdrv/wdmwave.c` as its original author, is WINUSB's author: rdc-usb-windows's `docs/legal-provenance.md` quotes its `README.md`, "This repository started life from https://github.com/yeokm1/xhci98/ and https://github.com/ages2001/WINusb". The imported `src/host/husb.c` referred to WINUSB's author as the "same author", meaning ages2001 (maintainers: "Yes, ages2001"; put to them as: "rdc-winwdm husb.c follows winusbcli.h of WINUSB, 'same author'. Is WINUSB's author (the 'same author') ages2001?"). WINWDM's authors (maintainers: "Winwdm initial idea came from yeokm1. Coauthored by yeokm1 and ages2001."): the initial idea came from yeokm1, and WINWDM is coauthored by yeokm1 and ages2001. The copyright holder is the Retro Driver Consortium ("The licence statements, as they stand"); this names the authors only (roadmap question 10, answered). The maintainers have since named ages2001 and yeokm1 as contributors in the notices ("The contributors named", above).

## Code that may come in

USBNT 1.3 and WINUSB's `src/nt` are under GPL-2.0-or-later, so their code may come in, each file with its provenance recorded here in the commit that brings it (maintainers: "Yes, USBNT too (Recommended)"), and WINUSB's code as the maintainers said of WINUSB 1.4-pre in the rdc-usb repositories (maintainers: "Just get the code from there, no need to cite or commit."): WINUSB's repository is not committed here, and each file that comes in is still recorded here (`AGENTS.md`, "Third-party material and provenance"). Nothing of them has come in yet.

## ReactOS 0.4.16: files that may be adapted

The maintainers allowed function bodies to be adapted from ReactOS (maintainers: "Adapt compatible files (Recommended)"). The option read: "Allow adapting function bodies from files whose own header says GPL-2.0-or-later, LGPL-or-later, MIT or BSD, into rdc-winwdm, windows, class and DOS, each with a provenance entry (URL, tag, commit, SHA-256, notices kept), like WINUSB. 'See COPYING' (v2 text only), MS-PL and header-less files stay reading only, so the repos keep 'or later'. Core stays reading only (MPL)."

- **The source:** ReactOS, https://github.com/reactos/reactos, version 0.4.16, commit `822e8647792a2c43f033e3e00ed273d59f163c7b`. The tree is read from a local copy kept outside this repository and is never tracked.
- **What may be adapted:** function bodies from files whose own header says GPL-2.0-or-later, LGPL-or-later, MIT or BSD.
- **What stays reading only** (facts only, as `AGENTS.md`, "Third-party material and provenance", allows): files whose header says only "GPL - See COPYING" or "See COPYING", MS-PL files, files with no licence line, and files whose own header does not state one of the licences above.
- **Each adapted file has its own entry** here, added in the commit that brings it in: in "Code that may come in", above, or a section of its own beside it. The entry gives the file here, the ReactOS path, the version and commit above, the SHA-256 of the ReactOS file, the licence line as the file states it, and the notices kept: every copyright, licence and disclaimer notice of the source stays beside the adapted text, and the adapted file says it was changed.
- **ReactOS is NT 5.x.** Every function adapted is checked against the WDM 1.0 surface and the older systems this work supports before it is used; structures, calls and IRP flow that exist only from Windows XP are not assumed on them.
- **rdc-usb-core** (MPL-2.0) takes nothing from ReactOS: it is reading only there.

## The VMM backend's second stage

Design record 0004's services (`src/kernel/vxd_host.h`, `src/kernel/vxd_*.c` of stage 2, `src/kernel/vxd_plat.asm` and their host tests `src/qa/vmm_*_test.c` with the stand-in headers under `src/qa/vmm_*_host`) are written new for this repository. rdc-usb-windows' `src/ntwdm/wdmpnp.c` (Windows 98 SE's start order) and `src/vxd/rdcuvxd.c` (a CONFIGMG walk), both GPL-2.0-or-later, were read for their order and calls; nothing was taken from them, from USBNT, from WINUSB, from xHCI98 or from any Linux-derived file. The Windows 95 interfaces (service numbers, structure layouts, constants) are facts taken from the Windows 98 SE DDK's headers, each named with its SHA-256 in `docs/references/README.md`; the WDM declarations are MinGW-w64's DDK headers, as for the rest of the tree.

Design record 0005's files (`src/kernel/wdmrtl.c`, `wdmrtl.h`, `wdmsvc.c`, `wdmsvc.h`, `vxd_wdm.c`, `src/host/hwdm.c`, `src/qa/wdm_level_surface.py`, `wdm110_test.c`, `wdmrtl_test.c`, `vmm_wdm_test.c` and the stand-in header under `src/qa/vmm_wdm_host`, which extends `src/qa/vmm_hio_host`'s) are written new for this repository. `src/qa/wdm110_names.h`, `wdm110v_names.h` and the four `wdm110*.def` files are lists of names, written by `wdm_level_surface.py` from the import library `docs/references/README.md` names. The two constants of `rand` are those of Microsoft's C run time, taken as its interface: they decide the numbers a seed gives. GUID and string conversion follow `src/host/hkernel2.c`'s, this tree's own.

## The WDM 1.0 surface

Roadmap tasks 1.1 and 1.2. Design record 0022's script `src/qa/vxd_export_tables.py` is written new for this repository; it reads `wdm.lib` with `wdm_level_surface.py`'s reader. The LE format's fields it reads and the service number and arguments of `_PELDR_AddExportTable` are facts, the service's from the Windows 98 DDK's `vxdldr.h` (`docs/references/README.md`). `docs/testing/wdm-10-surface/surface.csv` and `coverage.csv` are lists of names, written by the script from the files `docs/references/README.md`, "The WDM 1.0 surface", names; none of those files is tracked.

## The WDM 1.20 surface

Roadmap task 1.5. The trivial names (`src/kernel/wdmext.c`, `wdmext.h`, and the additions to `wdmrtl.c`, `wdmsvc.c`, `vxd_wdm.c`, `vxd_hio.c`, `src/host/hwdm.c` and `hexport.c`, with the host tests `src/qa/wdmext_test.c`, `wdmrtl_test.c`, `wdmsvc_test.c`, `vmm_hio_test.c` and `vmm_wdm_test.c`) are written new for this repository. Their signatures, argument sizes and calling conventions are facts read from the Windows XP DDK's `wdm.h` and `ntddk.h` (5.1.2600.1106; `docs/references/README.md`), nothing copied (`docs/testing/wdm-120-trivial-names.md`, section 3); the name lists under `docs/testing/wdm-120-surface/` are written by `src/qa/wdm_level_surface.py`. What further code and name lists take from elsewhere is recorded here in the commit that brings them. WDMEX 0.3 (`docs/references/README.md`, "The WDM 1.20 surface") was read for the names it supplies and facts about them only: it carries a copyright line and no licence grant, no code or data of it is copied or tracked, and `docs/testing/wdm-120-moderate-names.md`, section 2, names the facts taken.

## The Windows 3.x platform

Roadmap tasks 2.2 and 2.3: the VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11, its device tree, settings file and loader client. Design record 0009's files (`src/kernel/vxd_plat31.c`, `vxd_plat31.h`, `vxd_plat31.asm`, `vxd_ini31.c`, `vxd_ini31.h`, `vxd_tree.h`, `vxd_cm95.c`, `vxd_tree31.c`, `vxd_tree31.h`, `src/mk/w3x.mk` and the host tests `src/qa/vmm_plat31_test.c`, `vmm_ini31_test.c` and `vmm_tree31_test.c`) are written new for this repository. The VMM's and VPICD's service numbers, the client register structure, the page allocation flags and `VPICD_IRQ_Descriptor`'s fields are facts taken from the Windows 3.0 and 3.1 DDKs' headers, each named with its SHA-256 in `docs/references/README.md`, "Windows 3.x"; a few values are those of the Windows 98 SE DDK's `VMM.H`, named there too. Three more sources of facts are named there with their SHA-256: the Windows 98 SE DDK's `CFGMGR32.H` (two `CONFIGRET` values of `vxd_tree31.c`), and of the Windows 3.0 DDK `PDB.INC` (the PSP's saved user stack offset, `vxd_plat31.asm`) and the `PAGESWAP` sample's `PAGESWAP.ASM`, whose order of calls `vxd_plat31.asm` follows to call MS-DOS by nested V86 execution (the current PSP read, its saved user stack put back after the call); no code was taken from it.

## NDIS

Roadmap tasks 6.2 to 6.8: the NDIS 5 miniport host, its translators to each system's NDIS and the full NDIS layer of Windows 3.0 and 3.1. So far the host's pure parts and its layout declarations, named at the end of this section. Design record 0030 takes facts (layouts, names, statements of what a system's NDIS takes), never code, from these sources; none of them is tracked:

- **The Windows 2000 DDK's `inc/ddk/ndis.h`**, SHA-256 `085a281a519d69c4ca890b00f44379365ff15e0931a2d0a851365a19bb61f483`, of the kit `docs/references/README.md` records: the NDIS 5.0 structures and constants.
- **The Windows XP DDK's `inc/ddk/wxp/ndis.h` and the `ndis.lib`s of the Windows XP DDK and WDK 7.1**, of the kits `docs/references/README.md` records, each file's SHA-256 in record 0030, section 2: NDIS 5.1's miniport characteristics, the forms of its handlers and the values of its PnP events and power profiles, and which library carries each name (record 0030, section 3.4e). The two NDIS 5.1 pages of the documentation archived on Microsoft Learn that the record cites are web pages, identified by their addresses in `docs/references/README.md`, "NDIS".
- **The Windows XP DDK's `src/network/ndis/e100bex/net557ex.inf`**, kit 5.1.2600.1106 (`docs/references/README.md`), SHA-256 `b6234e8ed6e6d381b3d19cbaa119eee62d8c1f9df1a3fcc9f382933c1f2a22a1`: the Win9x `NDIS` version values and the `Ndi\Install` binding's copy section used by the fixture in `src/qa/wkwltest/wkwltest.inf` (task 6.10, `docs/testing/ndis-host.md`, section 14). The sample itself is untracked.
- **usb-wdm-free**, https://github.com/yeokm1/usb-wdm-free, commit `8f8ad83c33aa0f3f916b4b37bfa3caf1bdbee30b`, its `LICENSE` the text of the GNU General Public License version 2: `src/net/cdcnet/imports-ndis5.txt` (SHA-256 `62e1649198010d6376957c1bd337ce57ba8e88952e8750983f8c12bf481f6cc4`), the import names of its NDIS 5.0 miniport, and its built `out/net/cdcnet/ndis5/free/cdcnet.sys` (SHA-256 `4acbe0bfe311cebb16027c75142c957449cc8928ba68acbbc6f47ac673d53b51`), the offsets it calls through.
- **RLTKLAN 1.1**, the archive `RLTKLAN-1.1-final.zip` the maintainers placed (SHA-256 `b3f7bbdb48a1a6443f727d126bb1e23de0c186996b2c5b415a734b053adcf9dc`; its project, https://github.com/ages2001/RLTKLAN, says it has moved into WINLAN), its `LICENSE` (SHA-256 `d53a45709b29ebc5f1c59d5f3a3ae508ed13aa5f44235b9ea55183fd009b6bab`) stating "GPL-2.0-only": the statements of its `README.MD`, `build/build.sh` and `src/w9xshim.c` on what each system's NDIS takes, and the import lists of `build/ndis5/ndis.def`, `build/ndis3/ndis.def` and `build/ndisnt31/ndis.def`, each file's SHA-256 in record 0030, section 2. No code of it is adapted.
- **RLTKLAN 1.1, for the NT translators** (record 0030, section 3.7a), the same archive: the offset of the Ethernet filter in a miniport's block that its `src/rxbind.c` (SHA-256 `8a648f986480b3c411396aca1430e880ce6afceed104ca031cea82f8b0de8488`) reads on NT 3.50 to 4.0; and the `ntoskrnl.exe` import lists `build/ndis3/ntos.def` (SHA-256 `a80203122f2479516364e8d3e17c87a8f0ecd85d1600dd3972a2232a17986087`) and `build/ndisnt31/ntos.def` (SHA-256 `2c69f6b21eea800e28988ab9a7274428258e4708d1bc6c6be184488cb9a1404d`). Facts only; no code of it is adapted.
- **RLTKLAN 1.1, for the NT translators' Setup script** (design record 0031, section 3.5), the same archive: its NT network-adapter scripts `bin/NT4/OEMSETUP.INF` (SHA-256 `af84d2ee1c7ac181515b3fd09f829bd72cc1f4ef907aec83420c1139983e51b3`) and `bin/NT31/OEMSETUP.INF` (SHA-256 `fcc07e4875bf6ea48dc4706310b1210a86f5653a9c93b71019ce42df55330865`), read for the form NT 3.1 to 4.0's network setup takes: the sections it reads (`[Identification]`, `[Options]`, `[Identify]`, `[ReturnOptions]`, `[InstallOption]`, `[Source Media Descriptions]`, the file lists), the install modes it passes, the routines of the system's `UTILITY.INF` and `SUBROUTN.INF` it calls with their arguments and returns, in their order, and the network rules' value names. `src/ndis/oemsetup.inf` is written for the translators in that form, its own sections, labels, names and control flow: one dispatch on the install mode, one failure path that takes back the card and the driver entry this run made, every registry result read. Measured against `bin/NT4/OEMSETUP.INF`, blank and comment lines left out and spaces and case not counted, 13 runs of three or more lines are the same in both, 50 lines counted over them (a line may fall in two runs), the longest 7 lines; they are the form's own lines: the platform list of `[PlatformsSupported]`, the `[ProductType]` section, the labels of the copy's progress box, the commands of the file-copy sections, the names given to the setup's arguments in `[InstallOption]`, the call of `DoAskSource` and the closing of the keys `AddSoftwareComponent` returns. RLTKLAN's comments, dialogs, DHCP, configuration and helper-program parts and its failure and update paths were not taken.
- **WINUSB 1.4-pre**, the tree the maintainers placed, as an archive of SHA-256 `85d362e9413a0ec8b0910a1dcce116162b80a3064b040764b2ee474f162d4a1a` (its project https://github.com/ages2001/WINusb, as this record quotes it above; no commit of that tree is recorded, the archive being identified by its hash): its `docs/SPLIT-DESIGN.md` (SHA-256 `5601cc33c403e2b66e044ad79d20727c074d82da0621e22d3bd27dcd0f72728c`) read for whether it has an NDIS host; it has none.
- **Windows 95 OSR2's own files**, from the Windows 95 OSR2 guest base the readings use (read only, extracted for reading, never tracked): `NETNOVEL.INF` (SHA-256 `3cee5291a5ba939642148d3f00c1dedf596485239b52453eb30636fd55ecbe70`), `NE2000.SYS` (SHA-256 `2f9f2c4fbce9c00bff08bfc99d0c59b1fe01dc81390310e7bfed69dd2f7d945b`, from the release's `WIN95_02.CAB`) and `E100.SYS` (SHA-256 `11cceb16541ce29f593e63ac3d33b14bd43663c4ad5f09036c68ab96baf6ec4a`): how the system installs an NDIS 3.0 miniport and the image format and imports of its own miniports (record 0030, section 2). Windows 95 OSR2 is the publisher's commercial release, with no public place to fetch it from; each file is named by its own hash, against which any copy of the same release can be checked.
- **The Windows 95 DDK**, the archive `Microsoft Windows 95 DDK.7z` (SHA-256 `e205d797b961392f29e8985931bb8229d5479a04c34e70cef9b4f30af4a4e136`), holding the disc image of volume `WIN95_DDK`, as WinWorld (https://winworldpc.com) distributes it: its `INC32/NDIS.H`, `INC32/CONFIGMG.H` and `DEBUG/NDIS.VXD`, each with its SHA-256 in `docs/references/README.md`, "NDIS": the NDIS 3.1 status, error and OID values and MAC option bits, CONFIGMG's registry branches, a run of names inferred to be those `NDIS.VXD` gives an image of the NT format (not read on a system) and its message on send completions out of order (record 0030, sections 3.7 and 3.8). Nothing of it is copied.
- **ReactOS 0.4.16**, the version and commit of "ReactOS 0.4.16: files that may be adapted", above: its `drivers/network/ndis` read; every file of it says "COPYRIGHT: See COPYING in the top level directory", so it stays reading only and nothing of it is adapted. For record 0030, section 3.4d, facts were read from three of its files: `ndis/misc.c` (SHA-256 `1f3d203234c6a79ca67e9af3158a65c8da0bfab34404f40e75f9811de4fc7ccd`), the folder its `NdisOpenFile` puts before a file's name; `ndis/config.c` (SHA-256 `ce2c4102e6b75ee790e2f89d12a3afd3dd6a99c0fd6e6a1b8add2aaedf0652f0`), that its `NdisOpenConfigurationKeyByName` opens and does not make a subkey and the status of a failure; `ndis/miniport.c` (SHA-256 `1a9c9e66e34e054d592574e3b07702370b2561bdbf9cdb156ed061279963f96b`), that its control device's IRPs go to the miniport's table and an empty entry is answered `STATUS_INVALID_DEVICE_REQUEST`. No code of them is adapted.

Written new here for record 0030: `src/ndis/ndispure.h`, `ndispure.c`, `wkndisabi.h`, `ndislayout.c`, `wkndis.c`, `wkndis.h`, `wkndisif.h` and `wkndis.def`, `src/qa/ndis_pure_test.c`, `wkndis_test.c`, `wkndis_kern.c`, `wkndis_kern.h` and `wkndis_host/ntddk.h`, and `scripts/imports/wkndis.sys.allow`; for the Windows 95 translator, `src/ndis/wkndisnode.c`, `wkndisnode.h`, `wkn95.c`, `wkn95.h`, `wkn95vmm.asm` and `wkndis95.inf`, `src/qa/wkn95_test.c` and `scripts/imports/wkndis95.sys.allow`. For the NT translators: `src/ndis/wkntr.h`, `wkntr.c`, `wkntrabi.h`, `wkntrnt.h`, `wkntrnt.c`, `wkn3mini.c`, `wkn31mac.c`, `wknimage.h` and `wknimage.c`, `src/qa/wkntr_test.c` and `wkn3mini_test.c`, and `scripts/imports/wkndis3.sys.allow` and `wkndis31.sys.allow`; for the installers' NDIS component (design record 0031, section 3.5), `src/ndis/oemsetup.inf` and `src/qa/ndis_package.py`; `wkntrabi.h` declares, in its own words and names, the NDIS 3.0 routines, characteristics and structures the translators take from the Windows 2000 DDK's `ndis.h` and `efilter.h`, and `wkntr.h` the OID values of its `ntddndis.h`; nothing of either is copied. `wkndis_host/ntddk.h` declares, in its own words, the DDK names the host calls, as the other stand-ins under `src/qa` do; the constants `wkndis.c` and `ndispure.h` take from the DDK's `ndis.h` and `ntddndis.h` are recorded in `docs/references/README.md`, "NDIS". `wkndisabi.h` declares, in its own words and names, the layouts of the DDK header above, and `ndispure.h` its status values and the sizes of its characteristics; nothing of the header is copied.

## The stream class

Roadmap task 5.3: `STREAM.SYS`, the stream class as a library (design record 0033). The record takes facts (layouts, names, calling conventions, what the class documents it does), never code, from these sources; none of them is tracked, and the code it leads to is written new here:

- **The Windows 2000 DDK**, of the kit `docs/references/README.md` records: `inc/ddk/wdm/strmini.h`, `inc/ks.h` and `libfre/i386/stream.lib`, each with its SHA-256 in `docs/references/README.md`, "The stream class".
- **The Windows 98 DDK**: `inc/win98/STRMINI.H`, the same interface; its `src/videocap/usbcamd` sources read for the names of the stream class routines they call, nothing else.
- **The Windows XP DDK** (2600.1106), identified by the hashes of its archive and disc image in `docs/references/README.md`, "The stream class": `help/stream.chm`, the stream class's documentation, quoted for what the class does; `help/kmarch.chm`, the kernel-mode architecture, quoted for the rules of device power requests.
- **usb-wdm-free**, https://github.com/yeokm1/usb-wdm-free, commit `8f8ad83c33aa0f3f916b4b37bfa3caf1bdbee30b`, its `LICENSE` the text of the GNU General Public License version 2: the import tables of its images and the sources of `src/video/uvc98` named in record 0033, section 2, read for how its minidrivers use the class; nothing of it is adapted.
- **ReactOS 0.4.16**, the version and commit of "ReactOS 0.4.16: files that may be adapted", above: its `drivers/wdm/audio/legacy/stream`, whose files say "COPYRIGHT: See COPYING in the top level directory", stays reading only; only its `stream.spec` (the exported names and their conventions) was read, and nothing of it is adapted.

The remaining stream guest readings stage the following read-only inputs outside the tree.
The first two come from the usb-wdm-free commit above. Extract each with
git show COMMIT:PATH and check its SHA-256 before putting it on the test rig.
The two WINUSB binaries come from bin/NT in the maintainer-supplied WINUSB
1.4-pre archive identified above. Its src/nt/tools/usbinst.c, SHA-256
`ba24c17f255c4e9f4f0f7b85c798c26fb852c83eb627debd07ff3310c0fee4f4`,
defines the rig's USBINST /install /keepi8042 /nomon /nogroup invocation.
The switches install the driver, keep PS/2 support, omit USB monitor
startup and omit the program group, respectively. Its src/nt/src/winusbcli.h, SHA-256
bc8806707f0a4c5d3967d709e3eed41855565ecb215b671e5d3460d8d2d9f415,
declares client interface version 4 and SubmitIso.

| Test input | SHA-256 |
|---|---|
| usb-wdm-free free/video/uvc98/w2k/uvcm2.sys | ca9bd6892252851d54f9798c7e5a95ae88b496abf5b3e10d33ea33f9cd5c841a |
| usb-wdm-free src/video/uvc98/uvcsim.py | 4cfcc2fd6ba736b75f1c91de2f899d76f7d8ef59b9c330e6e46dbebcbd834bc7 |
| WINUSB winusbnt.sys | 169c21afa002447e93e16691c5e1df9980b4a24aa817aa7ca5ad721abfc3eabc |
| WINUSB usbinst.exe | 6fab088ea31f16e448c6ee051537c961c7b218d2816b8edbd2fae4b5c6678064 |

The USB hardware ID 046D:094C is from the same commit's
free/video/uvc98/w2k/UVCM2.INF and the simulator's defaults. The Windows 2000
DDK's inc/ksmedia.h supplies the KS_FRAME_INFO layout used by STRMTEST.
The test artifacts do not enter the installer or release archive.

## AVStream

Roadmap task 5.5 and design record 0050 use the Microsoft images in [the AVStream inventory](testing/avstream-inventory.md) as read-only test inputs. The inventory gives the releases, media, cabinets, expanded file identities and hashes, and the commands for reading them. The publisher's commercial media are supplied by the tester. The two CSVs contain module names, symbol names and export-presence facts. No image, header, sample code or cabinet is tracked. The XP SP3 media's expanded `I386/USBVIDEO.IN_` (`usbvideo.inf`, SHA-256 `a55056c7bc4a92f26e68cf4b4e5534c7d194f519f616d8ed5e08c7780f7b5b45`) was read for the USB video class match only.

| Member of Windows XP DDK 5.1.2600.1106 | SHA-256 | Facts used for the design |
|---|---|---|
| `inc/crt/ks.h` | `d03135b9db63a4afb1d24d09076dfb393fbe01310ef8d69dcefabc688d8d7e2c` | AVStream object and descriptor layouts, callable names, callback forms, flags and KS request structures |
| `inc/wxp/ksmedia.h` | `739b6aa3f8667bcf5bde43969a8a4a4552faa957b2ab30e8fc430f905e25553d` | Capture categories, video format and control identifiers |
| `inc/crt/uuids.h` | `ded4b24d181813f0456a8fffe6cad51c4c90c37c64eaee323b9349f8e98cfe16` | RGB24 media subtype identifier |
| `lib/wxp/i386/ks.lib` | `fb56af6eddd446aef9481e81070209417c08b06a4b51bb47a52777541339299e` | The x86 library's imported names and their linkage forms |

The kit's source and archive hashes are in [the reference list](references/README.md), "The stream class". The publisher's documentation cited in record 0050 gives the UVC driver's processing model and the KS dispatch, stream-pointer, locking and buffer contracts. The pages were read for facts, and no copies are kept in the tree. Any declarations used by the implementation will have their own provenance entries.

| Use in Step 1 | Interface facts |
|---|---|
| `src/kernel/ks_avstream.h` and `src/qa/avstream_abi.c` | XP `inc/crt/ks.h`: x86 objects, descriptors, dispatch and automation tables, stream pointer and process layouts, callback forms. The Windows 2000 DDK's `inc/ks.h` provides the common KS types, whose layouts the target checks also read. |
| `src/kernel/ks_avstream_exports.inc` | XP `inc/crt/ks.h`: return and parameter types. XP `lib/wxp/i386/ks.lib`: exported spellings and decorated x86 stack sizes. The ownership groups, refusal policy and stub bodies are this project's. |

The Step 5 `src/qa/avstream_client.c`, `avstream_pattern.h` and capture
fixture in `avstream_objects_test.c` use the XP DDK's KS request,
stream-header, allocator framing and video format layouts and identifiers
from the headers above. The NT client follows this project's relative
create and overlapped I/O conventions in `src/qa/stream_client.c`.

The AVStream factory cache writes version 2 "FilterData" for use with the
Windows SDK's filter mapper contract. [IAMFilterData::CreateFilterData](https://learn.microsoft.com/en-us/windows/win32/api/fil_data/nf-fil_data-iamfilterdata-createfilterdata).
The byte layout and relative offsets were checked against Wine, repository
https://github.com/wine-mirror/wine, commit
`6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987`,
`dlls/quartz/filtermapper.c`, SHA-256
`44abdf4d7ea2597d9044a38b54873131637e9be803e83ddcc9853e0ca5e7edb7`.
The read supplied the record field order, signatures and offsets.

## The supplicant

Roadmap task 6.9: wpa_supplicant, its notices kept and its provenance recorded here when it comes in (roadmap question 18).

**What has come in** (design record 0036, questions 393 and 396): from wpa_supplicant 2.12's release archive, `wpa_supplicant-2.12.tar.gz`, https://w1.fi/releases/wpa_supplicant-2.12.tar.gz, SHA-256 `08e23937e16d0155e55cab2b51f51fbe10d80a1aa91c4e15442645059b737ef6` (its signature `wpa_supplicant-2.12.tar.gz.asc` beside it there, not checked here), the 177 files below (166 for the supplicant, 11 more for the handshake host tests' authenticator), under `src/wpa/upstream` at their paths in the archive's `wpa_supplicant-2.12` folder, unchanged but for their line endings, made CRLF by this repository's text rule: its `README`, whose "License" section states the BSD licence of three clauses, and its `COPYING`, which says the project "has chosen to use only the BSD license option for future distribution"; the internal crypto the supplicant needs for WPA-PSK and WPA2-PSK; the utilities that crypto is built with, `os_unix.c` among them for the build host's tests only; and the rest of the supplicant's PSK build (design record 0036, step 2): the 50 source files that wpa_supplicant's own `Makefile` compiles for the NDIS backend with its internal crypto, the registry configuration and no EAP (its core in `wpa_supplicant/`, `src/rsn_supp`, `src/common`, `src/drivers/driver_ndis.c`, `src/utils/eloop_win.c` and the rest), and the 113 headers those files include. They first came in from wpa_supplicant 2.11's archive (`wpa_supplicant-2.11.tar.gz`, SHA-256 `912ea06f74e30a8e36fbb68064d6cdff218d8d591db0fc5d75dee6c81ac7fc0a`) and were then replaced by 2.12's, the latest release: of the 162 files taken from 2.11, 84 are the same in 2.12 and 76 changed, `src/common/nan.h` and `wpa_supplicant/nan_usd.h` are no longer included and went, and six headers that 2.12's files include came in (`src/common/nan_defs.h`, `proc_coord.h`, `proximity_ranging.h`, `src/nan/nan.h`, `wpa_supplicant/nan_supplicant.h`, `pr_supplicant.h`); the 50 source files are the same list in both. Of that build's files, these did not come in, since the port puts its own in their place: `src/utils/os_win32.c`, `src/l2_packet/l2_packet_winpcap.c`, `wpa_supplicant/ctrl_iface_named_pipe.c` and `wpa_supplicant/main.c`, with the command-line client's files. Each source file keeps its own notice, "This software may be distributed under the terms of the BSD license. See README for more details.", with its copyright lines, as it came; `src/crypto/aes-internal.c` keeps its notice of the public-domain Rijndael code it was made from, by Vincent Rijmen, Antoon Bosselaers and Paulo Barreto, a date of that notice among it. `src/crypto/crypto.h` holds three UTF-8 en dashes in comments and is named in `scripts/check-text.py`'s exceptions; so are eight more files with UTF-8 bytes: `src/ap/ap_config.h`, `src/common/ieee802_11_defs.h`, `src/common/qca-vendor.h` and `src/common/wpa_common.c` in comments (quotation marks, apostrophes and a dash), and `src/crypto/sha384-internal.c`, `sha384_i.h`, `sha512-internal.c` and `sha512_i.h` in a copyright line's name. No file is changed; what the port writes is this repository's own, under `src/wpa`. They are built by the host test `src/qa/wpa_crypto_test.c` and into the supplicant's library, which the test program `WPACHECK.EXE` links; when a shipped image carries them, `licenses/` gains wpa_supplicant's notice. The handshake host test (design record 0036, step 7) also brings, from the same archive, hostapd's authenticator: `src/ap/wpa_auth.c` and `wpa_auth_ie.c`, their headers `wpa_auth.h`, `wpa_auth_i.h` and `wpa_auth_ie.h`, and what those need, `ieee802_11.h`, `pmksa_cache_auth.h`, `eapol_auth/eapol_auth_sm.h`, `radius/radius.h` and `utils/state_machine.h`. Each carries the same BSD licence notice; what hostapd's full build supplies around them (`hostapd.c` and the rest) is stubbed in this repository's own `src/qa/wpa_auth_glue.c`.

| File under `src/wpa/upstream` | SHA-256 in the archive | SHA-256 in the working tree (CRLF) | Bytes in the archive |
|---|---|---|---|
| `README` | `83be1b142c59ccf0d6c5dde0695d8f84dfba109bea058e78ec2942389ccf327f` | `001024f6fdbffc920def3ef07d6f7579017fa0ee12ac5e17e23d9f5497915bf9` | 2351 |
| `COPYING` | `a87ac4e333d0f120408a9d814e40c3672cd27f365af89b4f2f6631f7a9338953` | `8c6f3a27cc3025636eb8f3019a3204953c74bb2a8dcab8fb89c0d63bf8b0e6f5` | 965 |
| `src/ap/ap_config.h` | `3fee20f622194d6ff88e4af02ef368ab6c7ec3b1cf166fd58ec7601792b7a166` | `e03cc054fcf7dbd76abd2603d9e295316cedb1b112864f961e4c1762f1d870de` | 37833 |
| `src/ap/hostapd.h` | `6981c06aa1b6f47562f1552e62c4532ea9591b5cb12cb58c30a2acd0c30b5117` | `58580e4cdbf73701a383a9eaf9b4ebe1d938a5442ac0747a63b7e886dbf30710` | 29393 |
| `src/ap/ieee802_11.h` | `92770805fcfffda946f671dbe0f9430860b1b943ccba490a67332ea9e01a8a0f` | `2787c7e6237250ab9ad9d8df44a08b7c20aba25b5789377e40f39273f170988c` | 13717 |
| `src/ap/pmksa_cache_auth.h` | `928f1b1adadeae931ea8c005b22f46c6d87077e54731e87c2ce8c438e6e3d628` | `a41e7866a396329ae271f16324c14203f9b6ef4eff65a8b36dd61df651e6f8c6` | 3272 |
| `src/ap/sta_info.h` | `b06b57929122bff1bab5e11f385e2dfa2cf30ebf392b73054699f980c7f34571` | `ae8e1b590e15cf8021b10e15c9e9abcbbf62bd673a89bf71f0686073b28bc75a` | 15946 |
| `src/ap/vlan.h` | `7ac50708075833269f8b94d5926c127409d4663e81fd82a5711002fc8282e8fb` | `da96eec6ea4d2b2e160ce1be6e5c01a55b60890de917fa8cda5b057f2aa0ec02` | 727 |
| `src/ap/wpa_auth.c` | `f746f072008236133a9f07dd9c98c6bb99cb49a3417fb7f415d6bbc4e4b89e54` | `8b75690717f9e0e639412509de67e0cd4f41b521b3b03af673e1d3d880c1809e` | 226431 |
| `src/ap/wpa_auth.h` | `559c3bb1df048b0a30e0c08f2f81806d9077acdf9335037fc0cf0eaea866131b` | `368961ddd4486eeeaf7977f86172a33636cfe50f6cc3fe74f455c0b0e2038b24` | 28015 |
| `src/ap/wpa_auth_i.h` | `21846ccd0e359a754211941d3e7ce5db388e965de4a5d1e3b7bd15c45b313ca5` | `179bb1434a4656186df05084fc941295434af7a165f06019d34aaf5ec8dccf00` | 9994 |
| `src/ap/wpa_auth_ie.c` | `e6ea330a60702ecc140eb90f61fbb6f1c298fcfe8abc01ecd487f130c1b3b257` | `56f1252f07702811916629ff99bbbb11332fc6a78d93cf558b8229dd1914d022` | 46895 |
| `src/ap/wpa_auth_ie.h` | `39a52d4a5c6e5f08adba6caa90de43155b38a1e368ee7ff0684a25b9ff3914a6` | `9a8b6e569c54d0c8e98607a31fe592629c4d6d7a343b5a45811717ec9fbee5e8` | 452 |
| `src/common/defs.h` | `372268475a3d4a7d96df7664ed0350ca8d100341e0368effee26ff289860066e` | `687269c6ecc7678ff8a73496ce0ec673d1e3873bef1cbb0d05e9586407168b61` | 15813 |
| `src/common/dpp.h` | `eeb7ffdb836f45bdfeea1be357e55acc8f324d0afd0c02d740198d82a8fe25f0` | `9f05aed15adecf5646b048e2969ed4c06a2d9dc1c3e5e846140ca6e75dd5e2bb` | 29734 |
| `src/common/eapol_common.h` | `74eecebfcd2bb3e792d45f3f2c27e61881d3627b77eb908326594dfe89e35140` | `e714a7a01fdfd8413dcf5a80a673c10edde2664a6aac9b68b44744619be57760` | 2535 |
| `src/common/gas_server.h` | `b649061cf2cf9c7d0b139265a2c07f478e5123a00311113d3fa5975fe4b7c5f6` | `f3588b72f38ba84b81e564d2eb7b02401628f52aff96dd891145db4d5f38e6d0` | 1637 |
| `src/common/hw_features_common.c` | `dec2254306e339e778ce6de580b23a9e8b3837a27d65c1bd4daefb9890b407c5` | `600af390d96183ae23556658e6fb73c4118c6e3108e7058306dcb7b706315c9a` | 26915 |
| `src/common/hw_features_common.h` | `39f3882e65d943508841122413d4330edcd4eb9bd8ea836a07b1e7ba73870df3` | `2d98bc4883622418a04d63de31aa5427a8a275b7ad9d36f4d2afe9e3a81e933d` | 2553 |
| `src/common/ieee802_11_common.c` | `24e70820d7bd308e2c5734029978285305af7a3ded3f179ad434a6423440a005` | `fcc920eb3833e20d86515edcdfed62107eee4968d059a64dd42b6a39463f63d0` | 107631 |
| `src/common/ieee802_11_common.h` | `a56acaf454fd824ac23e2cbfd022511a2ab225c5a215b43bd2a68b84634c60a7` | `4934d8d9c136e36ccc96d2a5f60cd252a349b82525f45cea2fde459a31408b5b` | 12703 |
| `src/common/ieee802_11_defs.h` | `cfb1b7760c209b3b2d2fe60faebb2034a0e7e19574bc3f8a0f7a726eb38629ab` | `b2e4867855f1ef0e4667d345c80fafd125ee44b47bcff6379cb2664d95b856d7` | 113448 |
| `src/common/ieee802_1x_defs.h` | `960898850627a4448d2ca9c6dddfef1d73b10f7687e059de6a5de1f278baf6ce` | `5ec6abd4908a7ed538fb1b3464f77e5ab95adf2ae4e6d5b19d17cbcc27532067` | 1978 |
| `src/common/nan_de.h` | `265ba6ab0f73f893013685652687fc1c90c22523b2d5ae4fd6e5ba2c9b389462` | `c853c69894dc810bbf1943cb919270825f4682849330b4934f9d9d6363fbae5c` | 8336 |
| `src/common/nan_defs.h` | `96f569528c555d61ba0e30ba9d201e6dafb19d699bcd2e875141790206b075a0` | `4eb04f134175b1f128b599f001eebdc0990795445b5bd602451dd398a42369b8` | 22538 |
| `src/common/ocv.h` | `0d7dcca88edcef987a68d00c82d6927bc4b72e89e48477c668757e2f19a0e117` | `be78b383a2599e3120042f72c233dc9738f1680583a527da5c425641180c2f26` | 1232 |
| `src/common/proc_coord.h` | `96b6f3d9a6107cce524d030d564a68e83f65340353a4c9de802ebc9cac7390d6` | `26179391617b865f30dc647016464c79acfed223fb8b6c9476fc2158da57b2cc` | 4944 |
| `src/common/proximity_ranging.h` | `5f9ff81b8a868da4a221d0b9154279d3547d9b6f2802346b3ddbfb89bdc43978` | `6aa2b63e49df7156beef6fce4e3087cfb132671cbb21c434bd550b1abdec88b2` | 17411 |
| `src/common/ptksa_cache.c` | `9cafdc9b9011e3e34c8a1204adc43ec81d6fa95d4486807f7798a159c5c40d99` | `aaba85e8a0e9aa33102a3d79d24cb894a4962226a3cf290c23717b28494a78fb` | 9912 |
| `src/common/ptksa_cache.h` | `33edef8cb60657836399ca59cf52d0e9480dca7c11261d41ceaf002f8b7cffea` | `495e78ec6245a7c90240325a8eeb74572d80f6a9b4b4ced51b9a993146208cbf` | 1290 |
| `src/common/qca-vendor.h` | `885d4da1c3df35cfdf585f3f75b8e7a558b593f5e5ed9f24fde239739dbfe398` | `c4a74bf70d3fbdbbab40816f0a535d7e70574e9ba7fc9a91f8c4d5300989c10b` | 1080004 |
| `src/common/sae.h` | `11a600cf2e26ab6068ae494a3a81453f083d766f5915338902df047bc4251392` | `995776b910f615e79543868d7800647f1b10b0f5ca91540226c31232df32e138` | 5943 |
| `src/common/version.h` | `ed47e2d111b08082eeb85fcea077a7b6faade43dee278de24c31750c98610f2e` | `3cffafa807b3177313f3d89ec27c5079046159aa8f452a95983bde7ee63b8553` | 330 |
| `src/common/wpa_common.c` | `215b2e978ef630124f0b04cde551137b26bc29d625a58c2e63582474af81d48a` | `d25fabd7756d52cc253af2846ac5a1ec70e9769df5a04cfb1db8ea457562f8a5` | 130867 |
| `src/common/wpa_common.h` | `7ec1e0df859452b19f01019d0e0456e79c50bc0a08d3b7b785c033d5f0e16ac6` | `c2279b8a58e27ffe6e1fa202aeccbaa4ddf1e21bb293bb62841ba4be755876fb` | 28418 |
| `src/common/wpa_ctrl.h` | `fd533934181c2e1395d3a1c78f6ae1dc6ec43033552679b1e773018cd8ce06d6` | `1aec2e3f1081606e8696e2ec28fbfc4cadd85c59f5c1d04c5824439b0f0f7a34` | 31368 |
| `src/crypto/aes-internal-dec.c` | `cca1e63146f2b14f96aae6f7f0ec66fd180057585d950f78e339d200ff0de8bd` | `746b9c7ac3592e749b1f4facb44b23a402a84f9da1c3d84dbe80d9665800d2ff` | 3724 |
| `src/crypto/aes-internal-enc.c` | `37e6fe45118c71bb9ee49f16b6eed7404e9a7f53a4bbe50615ea18d6aef5a37a` | `0420d1c1ef87e94c9e0bd2f99593b7c3c2591a82ea8daf596497e6af40103ef8` | 2721 |
| `src/crypto/aes-internal.c` | `9d5cd189f3564db33386c154a1312247396c2c687798121f6ff255322bcbcbb8` | `15420fed17e408c90e47e39ce7814b54930d693c52be4c634c296e6437d60342` | 42221 |
| `src/crypto/aes-omac1.c` | `7aa7e111406394c81eed0ed70e68bebcba1c73886ac5674455c0b754d2caa3a8` | `a6029158338e787a6ddf5b77dcb82b6fd832386a5cc403aa7cdc05a1e05d3d2b` | 4571 |
| `src/crypto/aes-unwrap.c` | `3df86f1b5573998a49e09bcad1b5b6ccccefb86811160aad5b4659f85b2b3202` | `60725311bea6dee3bb94f38b839a254f3db179e2f55a46cdfab9b7035a70a46e` | 1818 |
| `src/crypto/aes-wrap.c` | `0ec94ce24727a4f6355c1aeba363485f233577e66acec39aede445b89014200b` | `e97d85327f92e9bf67dae138c219e90e98a692d1aa862ff8a36d0fa0d660dd04` | 1655 |
| `src/crypto/aes.h` | `710da4b2754b07e970e11947f6b59a9737fc2c4d675009e5ac8c96ce79d5c491` | `043b6cda3274fda305a9418cff282aba9fbbc393a14ab9f02a7c139dbfe4ec4b` | 548 |
| `src/crypto/aes_i.h` | `8d0a22c836de2303ea5d5c1918ff5310cb37c7c0ad57b16113bfab4a982e52d6` | `7017df8472b080328046ddbef863250d872198fd1fe676d8e6d6c71b0ff9c1ab` | 4258 |
| `src/crypto/aes_siv.h` | `b1fb28abac83195ad6f9da2f17a40905d3ee809b18eb51f4ce4f6b8485ddfb5f` | `f6cf4a5b01a3d4eb4af9ccb0bd8e3411c7b9f462a62d524c9d384e3342c641a4` | 565 |
| `src/crypto/aes_wrap.h` | `b8db43cb468039b0fe8dc25fa4c82473eeb490a5f87257c57fabb0a17641ea8e` | `09300cedaa31285edbf592a163a1818ba60a2fda0b399cdd6d070f33e44308a0` | 2975 |
| `src/crypto/crypto.h` | `6d932310297cfdae6e0a210367787c6a288535157fa12156df95e1c9c0776d55` | `5bbfd2a7404727bb485772a103180c4c5c82cd300987bb34f17839f11f22ed66` | 45784 |
| `src/crypto/crypto_internal.c` | `2e5fa611f30444bc6dac10167a1eb4623e883b686a91bcff7b235f56e8b27ee4` | `7741e00d9da2317cb8eaeabb8ff4a77160df1d1ad67b13c91b19f1f15e70a1cf` | 7040 |
| `src/crypto/md5-internal.c` | `0cddc78a4a108828a3ee724bc5aeb50d79d3ddcab07baa6c90c4936793ca89c2` | `bd61416eb4fcd59e14929c4d962e4fbd2b45f1c076125080a27c237c996f078e` | 8999 |
| `src/crypto/md5.c` | `d797bec0545da21ef59ad4321f123723f69536528c873b60171b9c597450aecc` | `806543c8a882bf25a11e948d4f0076ced174f41027368f7ef44d453f00fe40fc` | 2705 |
| `src/crypto/md5.h` | `be69fe50179b8a19ff2f9215e1fa19779c5e5cafd670ce0c16ffc7480f66cce8` | `78ae913d22ef5874df92385612ca8a2bc2e403641c96eb3cf9d581f64870074a` | 505 |
| `src/crypto/md5_i.h` | `e1c2be601c934351bdcd0fdb774016d138dc42eb46d3ba21f479ad368836e2f4` | `fa616bd5d9c7dff409f378720749f859015bef5cbd5143919245314baef18a09` | 516 |
| `src/crypto/random.h` | `dc1637594b3f59112cd196825b750a14803b9d28eca466c9747b6aca6351d42f` | `c5df7342c8773e573c9e0205fe009756433b6e010641e4fb9fdfe41b1bb9e35a` | 855 |
| `src/crypto/rc4.c` | `f73882ee60b7c296d609dd3d57d62c71d5cfb3b1a414f89acf8b19d83098f892` | `a3f7ea21d69e5a12fb5c098f4a8ca931d8d735c61e91885144dffdc4ecd3844f` | 1009 |
| `src/crypto/sha1-internal.c` | `5907d5f9ca7a5d26804d106f14e2bea84fc8e6c10a7b1aa09bab33dd4627a237` | `503a25e90d34ab365ffdade74ea2a7fdff140b8bf6beed4ef47cf850adb99d0f` | 9144 |
| `src/crypto/sha1-pbkdf2.c` | `f826d1c54d71354b85153f87dac8e312b20b04fe172e2f23d3121e570a1c1693` | `fab325871d9f49ad99e2d74cd6ae759c4f82dedd3910200471f84830dbec0476` | 2505 |
| `src/crypto/sha1-prf.c` | `47a71e33e3bca4bf41e302f441c023b8534efdf003aba241e1364887d374a890` | `846e595a6674759d33712d6db103b2721852db2a88b3990573e946412d089026` | 1620 |
| `src/crypto/sha1.c` | `31624aef199f166128332ed92b9ec22afb21f78d996b0d3821ae3fc0531a86fc` | `a155ed47959b95bf0c0f742a25ba61e5f644d2edbcbadabc6776f96799b37224` | 2751 |
| `src/crypto/sha1.h` | `f09d331edebc87573d1324f6be49b1df178f2883eef47d9545cb5e9d4db8983d` | `42b9ae893a59cdbd774c8dd3dd8673aaf07e76606092169521e7b3b977c5bc88` | 1050 |
| `src/crypto/sha1_i.h` | `9645c3f5c56855192a32c63b907cbd37cb048ed0572c26b155dea975a1d8bcb4` | `6ea31b0d9e05cc9ae3cf2d4cc36de6aadfb2c45c27ce8e93084c9102e42fae93` | 590 |
| `src/crypto/sha256-internal.c` | `a08d395f20f2b6efa0548e27d1396ed15ab8b313fc63611c418c8497713f58ec` | `66eba8923d02744d46e0974ae8e3bb799b44b9a3b3fddd44bcb61dbe47f778f9` | 6077 |
| `src/crypto/sha256-prf.c` | `c2bbbe03affc84c598c379121b4ecf02d790fe8662bd568706049aadaa5de64d` | `72efe064825c3dec66d8debab25ccfea4473db520465931140cb05fc0d13c97a` | 2918 |
| `src/crypto/sha256.c` | `bcce4a95dc5ad20f3d2bf5afc6fd61fb02beb6dfc8f0c0794fc49d634877e1e5` | `2c2edd3f4543876562f0a8cf1f16aeee0ff0ea123227ba73c45eb7fec5e32f70` | 2880 |
| `src/crypto/sha256.h` | `53c0a20570af8763ff0ba362ae85219e1a05c608d22f8802b56c1dd940966863` | `6499ebaf568862de72f19187759860933e7f275c3fe9601d1945b971ac13bf8d` | 1212 |
| `src/crypto/sha256_i.h` | `7d448cf1f0c51af92e7d15498eb786d88a050363d2e99764e6901a00e2257e1a` | `93fcb9342c90c2f59cc5d4f6ac745ebffe13fea3c6fd86f56ed6d34902135cc1` | 584 |
| `src/crypto/sha384-internal.c` | `3e67cc78311d318b5f2fc511e16e3f162a72e4636620a1673383722138a1f974` | `5b894b8e6286341db58b82217e52caf45b7b294b8905e9976448de53b4d5ea30` | 2223 |
| `src/crypto/sha384.h` | `017468111c85f007ef94f03052be463971439118b9e2b6c2fdae908ddc2b3de2` | `a9e88ff13443c4ba82dc64d74cde9744481bb470b74f119f7e49e6bcb6fa4c05` | 1212 |
| `src/crypto/sha384_i.h` | `8baa8300cebcc6b88ef31cc92481aa8eb013e303331b3e045bd42ae4329e8571` | `10239cccd13e4a85d81d485162426a8b79813ec9f55157a5568e14460d551cc3` | 573 |
| `src/crypto/sha512-internal.c` | `53f4834a0695dee4ebb5afcd0fc840f640822f2dfb1150184daddf6c3cf4f461` | `fd274ee56913f1d22ff038e2f0047fd26f28f4258504cc404023adaab61f1df6` | 7830 |
| `src/crypto/sha512.h` | `b5194ea25542c92333cec082e4314732375b965f34d5642d6984dd8de8064dbe` | `79908bf4e2cee15ea1129e5bde7ae3d10c15ba3a013d5bdebcb003802a465aa8` | 949 |
| `src/crypto/sha512_i.h` | `7e0b94a57b35fc4920265e77ed9acd75b07fea4e290257d08f261d612cd5196b` | `ecf061d9d7e0651ad8bd39c1f4b6b3414d145e20388457d329d6279231a71dc9` | 591 |
| `src/crypto/tls.h` | `5379053ec1bead27567f9d6dbb4e699e18b1af0cf9eeb3acae88109422adf3bd` | `c9b1d3ee409d1587aa6bc10cb7345d15b67a2863d01c13988a7a0164928c87bb` | 25104 |
| `src/crypto/tls_none.c` | `facd2282696e6d9877c8942d5d63e7afc9fa40f79f319d1710ec6cd8fc73dee7` | `83427d4d82fda6b8b793ffc290922e930b8fd16d673fc36fdef7a968ee0fd313` | 4016 |
| `src/drivers/driver.h` | `109413f73450e8d4dbe6d70a1270c29717056a014b3986d948ca41b183554cf1` | `3d56d568692661769eb05a80df7d4eb651527db5f8b9b838f93fc5e9452de238` | 244648 |
| `src/drivers/driver_common.c` | `c8b524620bde35452e1c31fc60ae85d523abf8c4c3a99d662268692f5491b88d` | `14804cad7f0cc8ac8f4299ea711b6d6af8c3e6749ac7faae14e000d664aeeafa` | 8459 |
| `src/drivers/driver_ndis.c` | `68b78c0849303591cac29efacfcccb5209fcde0b5150f6fd5b2bc39d7900a9fc` | `702eb823c27d9fa67a651a60e5e6f8be663510a3cf1622d1e0b2e531ee072967` | 86693 |
| `src/drivers/driver_ndis.h` | `fe931cad7b7cb6d22e2a8b96410b821059caaefb05520ed80a5ecd72f3cb173c` | `5f0a641115c9f16902b7ae88784fdb1b4efad0d675bff35726dab91c8bdeefee` | 1519 |
| `src/drivers/drivers.c` | `557ed7944f1294f0248b32e87c9d95eadc7485d330c7696617bd4358571abb9a` | `19be59704c17b78b9dfc80b5124b97da279b947274b414866e79c528457ee9dc` | 1218 |
| `src/eap_common/eap_defs.h` | `d9ca1be1372ee66e29c431b1add37e1e273899e5187950f9e915b4ceadba0d37` | `b34218587ce699c83f27a68a6c89152fc1cf9fa94f43c8bbf718be6149421324` | 3502 |
| `src/eap_peer/eap.h` | `420b5ed712dc3152aed66e6a63b93157e7dc006ca0911b939514224687036a6f` | `9694d606a12ace2cc76e35e215652f2f3821657e77f5037f6e3392014d6a4f8f` | 12234 |
| `src/eap_peer/eap_config.h` | `33277a3226b945f72ed9538fe32be64d0951059be6e3f7b2a8068ac281599d59` | `3e541d8cc85586c727aed90762313fa223b0e0452ef6cf64cb1e2a679f22b186` | 24647 |
| `src/eap_peer/eap_methods.h` | `c304d32d459a2e802e446c6c096797d7b1e8b610852a20ed191e9924307be809` | `fdd3400781c89cb3083bbc5ad19811e9527654f2d30e2d9791e988edd2e41a5f` | 2816 |
| `src/eap_peer/eap_proxy.h` | `884e698f3386b61ad42ea0ff4fbd32149c6ea78e4a503db9a137787d0cd36bc6` | `858498dccf6164e525a1eb03a0df270087e590f4b4322ba87a6e9ec4decc0e62` | 1477 |
| `src/eap_server/eap_methods.h` | `a27a8e1b2d6a70c811794e7ac19c7df0b31fc5425351d621e109742b780e19b0` | `d0ce688211991727c7ccdce4f6433f8d6f8176d2aa25850e4fb20519d46397f0` | 1790 |
| `src/eapol_auth/eapol_auth_sm.h` | `58492f8e1159da4e3e49579c1b6806ebd74b0a6e0422501dd9b4093f50b3faa6` | `f148aca298c3a70685352f7be46c6af652bc0f0f817213db121d5c7293c44304` | 2871 |
| `src/eapol_supp/eapol_supp_sm.h` | `9dd5b8ad261447353d236ccd1f0dc902ac1c6f171e8fa0c0c9d69e10750e14cb` | `8850761b80e7ecf0e8b30e416a978ae599ef6e20c7fa640c5e195357a18297eb` | 15301 |
| `src/fst/fst.h` | `79028cc81b47c34f52ac73c719c3477ba4d780b77aaf23571d9c3492da70c182` | `b963218d94f43f6e41be3a3f2de77a25a7f081619cbf63a08da7e51a35d97ccb` | 8736 |
| `src/fst/fst_ctrl_aux.h` | `151f0f2d09b8d3ca6021535e7073ba534e66adf4e07ad5b72f8ae76b673d0e62` | `5255bbc635061753fe976e5cafe92c808e081937c1eada3300cea0b3e7ec8ae7` | 2577 |
| `src/fst/fst_ctrl_iface.h` | `806c9f5aafe27c3ee6524bcb50413ca820ff804f93448bcdba612830e7a116b8` | `97d82b674afc7d9cad0492c28829a394f188725a0dd917f90b07f924e70d3db4` | 1194 |
| `src/l2_packet/l2_packet.h` | `9069e37e5ae1e79b12c367cff192f61e31cf09d6b02553912edaf0d513ed1f5d` | `1e6dfa073e231c945342a0163c0e7d56a125be1dee1a6a8cdf2fbcc3d4664203` | 6122 |
| `src/nan/nan.h` | `077f0de403e648e4910efb736edb169a134b9ea63be6ffc5e7e2e596c61491e2` | `f7c9b30ede1305873dbc63881a2df8588381d480b72c2663ea437c946d461a2c` | 32433 |
| `src/p2p/p2p.h` | `7911fffa01223e41e04a602b8e3a6bcadd41d5609befd9ca279f5c0bc6e3ee56` | `d80729bc70c7d6405608ee2cebec7ebc556b527a087030d09f04380fc4aa4b38` | 95566 |
| `src/pasn/pasn_common.h` | `377e5e8e8559b5d89b640b278f7aee7eb3256139ce4eeba45d74383bd00cfafe` | `b45ff5aef9504d1a7b07b0d25fe25ce57df9f04a4866f1b1964064832512f1b2` | 12415 |
| `src/radius/radius.h` | `e2f5188d31bf00962a4dd5f4aee8afc4251ad06c4680430531361af2c6e9fbeb` | `4ce39ab0b48b017b0f30417fe82d9788bdc44b8968c6e4fdeb7b7af9d08d2eba` | 13239 |
| `src/rsn_supp/pmksa_cache.c` | `15caf0ca689d4a6d282e0fcd1bd6e339eb0054ed5a47a509d798e49ae6bf5b7a` | `e09ef850ae4d48ce26c9c76b3a6192cab82989706c46146f50179cf5e6d81d25` | 27392 |
| `src/rsn_supp/pmksa_cache.h` | `70e70423efbd6f27b3e4fc8bf43019156a24ae6bc174eb050928e3ad23b28e6d` | `566dd3d4d15a5f67f46c037dbb6d34f82bd2fa158a483eabaa2a70192a92fec8` | 3612 |
| `src/rsn_supp/preauth.c` | `db5b48d13f4fafe04b2c80f83dbe605a7556a401b3a8b9ea6529918b2c4b9423` | `2cbf8ef5118ee35d1db8e7a1e3df42d6b70f827dc6d4009e73bf509922b17a1d` | 15713 |
| `src/rsn_supp/preauth.h` | `2e071f58efea9a4b4a70ec9eeb7723cf24a2860a638916d60303dd56b5cdf299` | `0b53331e0ff7697debbe0683e7d5fb626199baff500e4747639afb72d0a78b32` | 1940 |
| `src/rsn_supp/wpa.c` | `60275d6bf6babcbdfb30d3469a088acc6b6cb8fe545dbfe102fce3ea03b2ae0d` | `bcc03e4c5d818aa05f7a7b7f8d6f09e8e137762a2a0e90ba3cf863bf3d6cefc2` | 217717 |
| `src/rsn_supp/wpa.h` | `f1a05d741bd65bf8f0840742e09840dc6af2f8c93f89c321c3011605b9387df1` | `36f69033fc117e10695fb516f2c908d67d90ec4a3fd056bb974ba93e46cb7a67` | 22015 |
| `src/rsn_supp/wpa_i.h` | `3340a97f5affb795dd66a00726f79082308feff8f0384091f1241e8fb8761b75` | `c558fa5f3a56ffa133e6179972a675c02c7010bf546dd459df092400f729592b` | 16802 |
| `src/rsn_supp/wpa_ie.c` | `d5be5d80e8c63bb7b631b52871e2fd13c2c02b9ad401bfc38bceebeeb3e11842` | `3f6d533b17cc62a62d597d0d5b74b8201efba98f57413e80331182fa04695e3a` | 13958 |
| `src/rsn_supp/wpa_ie.h` | `a2ed63b3520eebc162896a2d0a2250ab6255c43aed0e38a36cbc7c3b8802cc20` | `0fa144d5ea9dd3d307295e45c7d881827b90a7645089306a93529491712580fb` | 838 |
| `src/utils/bitfield.c` | `50b881a64c20dbf4de313123f74bc09861b312ad2806eeb0b49141056669bf10` | `2cc55a3c565d9119ae0e51e45bb490d6e5616e031c05e9797939eeb6af1ba2f2` | 3915 |
| `src/utils/bitfield.h` | `7b82954f2749f68ab9ee227940ecd4c81c0192f71a23e61a74f2f5a57e1d11da` | `42a8ace6ec0cc0f4b2654dd01e71e2d2f3c4436cade9c92ea9f8f1263e7e3b4d` | 1199 |
| `src/utils/build_config.h` | `fc8856529f91f068b31459958be9606dd4cc7dc43e5c9601a583504321d29066` | `a79e4d397c19a8476f3a292720e8e098d2451d17c362677bc7476b744821180f` | 1408 |
| `src/utils/common.c` | `e52cdfe4ef0f352fec86c78f308dfc6d288ab742fc56ed838bf1b4c9a5f9e4c1` | `bbf12178bbc00a1577abe0d2634acfd587b3f71869e6d4ee7e72bbd2bd79ac02` | 26166 |
| `src/utils/common.h` | `dccb36fccd466ba596f448b0a410206a51c3632deea998a7999942b1cac37e7b` | `533f81de3ad053ca83b624870fa1c0ae3f89f6ddad7f454e3822dbc6e847ab48` | 16838 |
| `src/utils/config.c` | `14b2fc98dfd76f528ad88a3bdcbaf39166962b3e2f7f6ef4e406336c73fdd28a` | `c32f1648d02e4604c9642975722403be544b83031583284a6bb61234f9c7bad8` | 2078 |
| `src/utils/config.h` | `2c054d653615f7f77a1bb40c0b53a211d09d5258dc92c2abe546655031ea3b3a` | `b3a0cb9f8cfb4c33969cafecc013aef24334c95ee897860317a104bc4ead497f` | 985 |
| `src/utils/crc32.c` | `677abc5885c3a40979bd40d4675f156b5d5c0851a81505015048ccdc2734e780` | `a04b1bebca3fd9f8281bffdd82e5133300fb27abf37f7c5357ca0f9cdcbb3208` | 3794 |
| `src/utils/crc32.h` | `5ff17f6d4af7d2e01ffd2a2ff0276d688c7b8b82ce235ee77fb322d229b02c28` | `84141a4c26a2e531e53a7d57ed7a1896fc3f09a1ad4e9a82d18ba23285fcd761` | 307 |
| `src/utils/eloop.h` | `d45c24b627df7cc8f61db8eb90ffd4c6070e63c00a7bd60838daee66a4b6b2a6` | `b6c45b79392afd0cedaf56cb275c11c6ea60a505ae7bb1cbb51e6de70f3961b7` | 14103 |
| `src/utils/eloop_win.c` | `234f0bd7bda0421a8eb219eec80b7e2a930935cc7d0192221eaf200732ec23d2` | `9ed3b01641680a62dae50b2e8efb0b6064177803580c536737dfb2062f9e426f` | 15540 |
| `src/utils/ext_password.h` | `262c508cac8300f0e300b468bfb666fa4cad91a4d0ef47df9982b143762f565d` | `00cc678931848520d224979690f1502de8fd38d83a3694fd144674d328cb6795` | 855 |
| `src/utils/includes.h` | `bc840835cbf0b17058a42a43de657d9f4e9e5b33dff9d4473b3f8c76b49129cc` | `781fa18e6dba028b5937806395c2aa23b95234ce0260373c09113767af733d91` | 1137 |
| `src/utils/ip_addr.c` | `cd75fdd75eda556e1f1d0d95893a38d936da83ea3a3e566162d46e3198adad05` | `814a5ada65c2457091f870bb4e74f0b8f31d5fe271c9b289ae599a2538aa26f8` | 1422 |
| `src/utils/ip_addr.h` | `6e1af7b702e57fdcf22799db5f92c8b8b88db0b5e1effa587e67307e9f518c58` | `1645af27b15154d35e2b75d5ceea1afc553460ca901a9aab63eeb3e49905e4db` | 705 |
| `src/utils/list.h` | `1ba5fdf54017b7c6c8a94d057e5b2c27cc915ea019c2d2baf0ba46c026c7d0bb` | `05c48424919083d624ae030ae2712ea831ba3080ec83e5264881fe73bac794fb` | 2446 |
| `src/utils/module_tests.h` | `bb7a392a37b9881f48d5eb7a55d6eb5bae4b505da56f1c2d4e1b400fec687bef` | `abb874daee301e4631fec6989e80d730d8828a9dfdd241754eaf5af2ea6fe2c8` | 466 |
| `src/utils/os.h` | `6f7c96d0994e15dce721c737145f61ca44876fe7a9081be6c56f437ecbdfcc1e` | `3921b983d2abc534f2c18acdcbeda649cbba389fa6a02d2ccee0e99642b8e216` | 20668 |
| `src/utils/os_unix.c` | `a162b1cfcc45bfa0e0f5c85e7e5906fe037b825bc8ab2a2b2a62a4366620862c` | `7925dd34b1524bf3b52728554ef1c5acb5fc7777694e9029da061ffe886f1ab6` | 17073 |
| `src/utils/pcsc_funcs.h` | `bf47aa6a64e6e054b8c1c7a4e6bcbcc240284025efe953615b5654cee432e55a` | `5765edbeb5df741af0be0b4240b3d49602e8a9a01921c303ad2e3c784788ec7e` | 1434 |
| `src/utils/state_machine.h` | `f6c5ec6fc0e6195cbe7b5d5f784ebe0caac82db72774efb805827d32bb5812ef` | `22d7398ed513b0ab15b839e0ce5dfb8c92340ed1fa2aae27970f81cee89229cc` | 5370 |
| `src/utils/trace.h` | `67fefac1c618ef46330292052076745b4be0f894d7c0a8061a744c00e0bc6021` | `21ed4c3e0f99da28cf04fe81b0d63cf6d85aaed29280df5130f59f0f2a9f7385` | 2252 |
| `src/utils/uuid.h` | `1d2fcdfc49da27ee761047b389701925c5a07ea722abda91ae18f432a90fd369` | `fb2aaf7ffcfb46c029f24721354145b3dacacc5a126c9ee6104e9403a515ac78` | 439 |
| `src/utils/wpa_debug.c` | `10bef1451a0a71747cb6221b0c3e5e69e70e848b0fdaf9dbb990cd0eff7f28e6` | `8393af3b05ab43f3deed629a0374d0e13d5c473b5a0360c5fba2b37dd9e096df` | 19761 |
| `src/utils/wpa_debug.h` | `d34fbd17973a30cc2c7703fa8b006d739a409234aee95ab212b70b239de8bc48` | `bb721225c655dc01150131c48dc6739f2fec7786cfc619c6782111bc7e7ad73b` | 13306 |
| `src/utils/wpabuf.c` | `ff9c59b7bddbb40c44d467a6e2ce01de255640481517e5d34290c49e60636299` | `95ed2fc038faf5695c8a84cd44e1753c07233dbdf8fff187d3019d2b3310b04f` | 8503 |
| `src/utils/wpabuf.h` | `ff03ca7d32ab5b283872605da8ab7f6bca146fc4c7beb860a48c77b1a3f9bb53` | `05ea8830c6e010e8188ede6f2df1d698eb1069563c9e083015145ab94ef1f484` | 5354 |
| `src/wps/wps.h` | `40833842496c53edc55e6d099710f20b8e96b26d6771c73182d51eb6bb6c28b4` | `1732179703a2d9cc2b03108dad6540ed5cbb2a7f5a62a725135b739ffcbc9a1a` | 29947 |
| `src/wps/wps_defs.h` | `3f371b600b14b505df794595d75b34dae19ec0598393b8e052d218e2ac4fce01` | `6cdbd507b5c77611c8b7e95073c14fc554cbcefb71da828f54d93fb8aba91a67` | 10239 |
| `wpa_supplicant/ap.h` | `752262a22d84faefe0cd63c8079c51be139fc7fe49fa7d1f409143ab89205d7e` | `6db3da1cf0e76160fc13a8a9f5ed22b4ee1b163041f45e919cd5818b43072924` | 5549 |
| `wpa_supplicant/autoscan.h` | `b43bb81c2470872788f296d07a843c54f13babe88b9e61b6568f9d1ee30b988e` | `f667848b3c61419cac166cdcef7ce9977fb9c27a4eacea700e0ac2ce64ecf913` | 1390 |
| `wpa_supplicant/bgscan.h` | `a372fb8ca1d02708948420d84f22afa2894d37f94ef505b9e10205e5418a29d5` | `eeb5b0ecee8e6cc53299f0539456894066d6e3c423cce5cf3f2a9397c2417df5` | 2116 |
| `wpa_supplicant/binder/binder.h` | `427abfb57f47ba64836b0b1385a28d690124ef1d9e7f86398fd8efd0ba420b53` | `ddb4e360f077bcd9b0f6f24749af9da47581a512498b8ed84cb70d7c4784f5de` | 1338 |
| `wpa_supplicant/bss.c` | `3c6d9a0a45548e552ef56e4e97633d5c149ea22a058ad6f187f39b645d5be872` | `03121cf967ca6b289862b589575f502aab26686d428679acc760555fa32ae015` | 69614 |
| `wpa_supplicant/bss.h` | `f00bb7c6c66b7cb02e388507f0ecf374c6bbb764cad51de39b9bb3cc5e5d1769` | `03e90c2e0fa5d6fbd6b2d4d49b91b803ae14cb58fb90f23276a27696a45bf3d6` | 8175 |
| `wpa_supplicant/bssid_ignore.c` | `b4383848a9420d3a82cd71ffabcc8eceb52a49a3cd111c6e1fdd0000e7b30b19` | `39510c7d7a213b9306e1553e5ce8e3ac6b38ab911b2be605cfa6a86a294df204` | 5456 |
| `wpa_supplicant/bssid_ignore.h` | `a00ee9567299e373fe301138bd52dd78d6c522c4f85f5286bb2fe80fa964ab8d` | `b6450d851ccc8b777cba2f5263a622eb1a9dfe4497ca6250c2b1c22b4a7bb1b7` | 1032 |
| `wpa_supplicant/config.c` | `95c3aa3817068a01de65879ee90c7b7c7dc58ec64e57c9bef434f7e1621bd06b` | `c519c805d50ed3e68c2b3c56952419c0162b083b787c94efafd65118afc8b8e6` | 156712 |
| `wpa_supplicant/config.h` | `01dfef6f5147827e1e23dd18bbd317b7c5316a661da345dbf9c729513fcb68df` | `9e802c627be491eccffb5a616fcd4109f184eac04a0169df2084b3525d9cf514` | 64540 |
| `wpa_supplicant/config_ssid.h` | `34b01fa370d19eba854d3a9764493fed32bd4ac6a84e548a130cf0f8b84c6ed5` | `2463264944b0fc8976ade48dccfa36882488d004e45aaf63303184e5105d7f76` | 38487 |
| `wpa_supplicant/config_winreg.c` | `023a28efba6617bc872c0ddbe1aaa9c03623a12f864ab904973ef972e2bfe559` | `1faa50a44ce60f7800531911955ba602f1addeea924a6c5def5c34a212ceba05` | 25459 |
| `wpa_supplicant/ctrl_iface.c` | `98e18aabf3bac9477501ddaf232b99c5bc9722c25f1ae7e8764f2191b401a4e4` | `a7a5603b70f0516912ab48e48e96e81bd502068eb163be15b9c522dbb32c1af9` | 386376 |
| `wpa_supplicant/ctrl_iface.h` | `4a69a593db4b4e6c43e37b24c254648f00135157e3f306ef6612b5598a6b3dac` | `67ff75d39de6b5a94100f36c9fdca985918e88159a52fc8422cfb7673be6172d` | 5798 |
| `wpa_supplicant/dbus/dbus_common.h` | `7de8d916378a143963313b46b9fb0e5f22c1b3268a4b1f90d5a84ca8a41d01d7` | `28257602eb0a65e666512cf85004b33acd78b03933c62960a65ce1740778e493` | 591 |
| `wpa_supplicant/dbus/dbus_new.h` | `eaa26ca6335de69bf6dbca541319e1245371a94b5560dc25588a3b3ae78b70a2` | `523fec648144556ddea182bce227c50796795d63565e7c4c7cd595837f94b25f` | 22435 |
| `wpa_supplicant/dpp_supplicant.h` | `3f5372f177baaa5fb358c8f0d62a7bac30026e0701f6ef6ed2d6d4872fa02f2a` | `2f7c934667053df72836a16f0c9c745d46103f6d42575f781a88bfd4cd4f04fb` | 2481 |
| `wpa_supplicant/driver_i.h` | `baf005983c2e7a928a748f480911ec04d45889b067f077ce1313e91706122ea6` | `60239c54d5aab3ee7dd05e507c5137df9a0fe67666f518b8d104ff2b5019484f` | 37698 |
| `wpa_supplicant/eap_register.c` | `5ef283d169cd02582e83b2b46393770c58fd71d3032778f09b11e3dc0e4056b6` | `0527e13139cdceb563ad93c0d85b3eabd7d46c53a7a73bc99d654cacb9d5676d` | 5225 |
| `wpa_supplicant/events.c` | `18ced492b8a1057b2ccdbf9893e5fc47e73ec161875eb4ae6bb3d5ffdc2b5596` | `a58177553ba182411f7e525d652eae7535f613c06920d0bbf48350de6d83fb18` | 222579 |
| `wpa_supplicant/gas_query.h` | `6a371e0a8aa4ab650dafb87b499cde78885bd9d8d26541fcd7d5e9ac50165fdd` | `c3ad33112d65fb2e132c90a99fee18bb9f010f6bfbcbf3c63a0733c4db241881` | 1453 |
| `wpa_supplicant/hs20_supplicant.h` | `61716d990808b994a4e6a14cfe26d6a4bcdcd81407cdfcb1667be3cc0e129202` | `2fff54eff2bbc4adfd2212bb5435bb5e64a3b18efa65b68fd83f9a76a126bb7e` | 1240 |
| `wpa_supplicant/ibss_rsn.h` | `64c6fcd8c059bfe73231c96e54fd8c0d09239c693d1bd09a7a7630b2521586dc` | `ecdec3841a26db4d42f214b588f2c6481518df89639fb83602d66f9c7566e3d5` | 1777 |
| `wpa_supplicant/interworking.h` | `9b7cf0e5cbf0285583b698e52478f65ed1477c64ba0ab277754aa0e2cb97a977` | `d2cbc1dc93f381e785b431d7ae294f35c1d240e42c7a85f8d639d5f9f88e273e` | 1367 |
| `wpa_supplicant/mesh.h` | `a2d8fdad0351554251865802c55d07347f89911e446759c77f596ba144824988` | `d7b6a8963a822f0cb7cf95d21757d6498f8f71f32846e6091fc074d0e3cfb118` | 1486 |
| `wpa_supplicant/mesh_mpm.h` | `2ebb633b95c9dfedd47e529c3ef667e3e9e3788c2406a47fe2de64f853e53510` | `f91581359d51f5219cf64af44731baad78b14b5cf9bcd0fab9421b39d759bb0a` | 1488 |
| `wpa_supplicant/nan_supplicant.h` | `aa05c7543974c43aa350f1657a810f71fae2309421c7d3ecb856804d18d7a226` | `0c14d3a136852dd3f5ae42a15bfd4031cd40984f01d1693436c62b174b94a5e4` | 7972 |
| `wpa_supplicant/notify.c` | `59129e0eabbae9fd2f6517fc0c5c3f0098dca1af1357cd9242808008c7b66518` | `a2595bc7d22cc5454c1b35548d887b9841b1a78a48948dc0560f826b25fe1ca3` | 41571 |
| `wpa_supplicant/notify.h` | `a98844e494eae63f599254177988c70805187892ce1885e250b0dc0f7719a3a6` | `a5b90514d133239de5dbaec489e2ca6a6fb6616ea9a99f3e55f0483617c73dea` | 12864 |
| `wpa_supplicant/offchannel.h` | `c555ce83a9037a87b782e11f8daf046945c34bd960603c006c442217bef17d91` | `1112af75b22793176cda923b2eb22659a803b11f5db1dd8c55d94712790e0d49` | 1402 |
| `wpa_supplicant/p2p_supplicant.h` | `01836f1aa0d86cd56305ffa40768bea1f1c23bcfea44a0619df627ab088758f5` | `af4d0c0155fa6b89f5a82cb9083da1ee2044f78e15fe9085ed5bac04d0e9af26` | 15194 |
| `wpa_supplicant/pr_supplicant.h` | `16b4c8e8cfdeab502e9cd16288e04354e938ca166bc225ebe38550e68b31c077` | `f5f7bbba6e03d6d1db1833e389e460beefe3df718535fb88b11a4541fe51dbb0` | 4152 |
| `wpa_supplicant/scan.c` | `20dccf52afa6a403091964fa19128c870d703417d4883ec789c6cd4e626b191d` | `ef13dd7e0cf0e4e784e09d00afd01ef3f9656acd22e463eec8a6560b94d8bbb0` | 123053 |
| `wpa_supplicant/scan.h` | `b3db44e6594431edc115af854eada257a67a2e54380b402564bbf8ec0eb1f8cd` | `d99ebd0598f788ca87f31ada8285a1012dddaeaf91ced332a71bda8f18fa5cdb` | 4926 |
| `wpa_supplicant/sme.h` | `8b619d7a8133d47d5d053f681191357a3437a1300c9d27b5a365e74050e3cc2e` | `bff4893b8090fd8af4369a6f24c095a1f6df54e7db773d085397904a2635ea51` | 4142 |
| `wpa_supplicant/twt.c` | `6c95f4ec228da7422bdd4c89e7918501e142e6151c6b586f3b34d8026e752d64` | `246879f8c41e5c8dd6bdef894f72c5dc354867e561560f5c34a842979fcc9d4e` | 4004 |
| `wpa_supplicant/wifi_display.h` | `007f587c81ec910aa5f45105db34c985ff3c04dad1e2882016f4bc3ee788fdb4` | `4b3aef83e0ed6f23883707eddc94687046c230f32496e8e5dd7d7b71d27e5374` | 904 |
| `wpa_supplicant/wmm_ac.h` | `c3e70f297680e19ebc7411d4ef3de3d9ebcad99fa8ecf2c4c65b7b43e5216f1a` | `25137e24a26e2c823e88e76fb3ec1509180446ddabe1611aa71953c1c24355cf` | 4956 |
| `wpa_supplicant/wnm_sta.h` | `afaba23604f59b48e7039082b280f12474e9bbb8183a19bbfcfcef947919c2f0` | `cdf5dba8cb8355d92472e521f172e966a95b775fb5217ff1aa96b76e5d0e7306` | 3185 |
| `wpa_supplicant/wpa_supplicant.c` | `38711194c4e60c05244e863cecff6acd13351a871eac46411662ef3291025364` | `b55fc41620387e14c8476fe714a7706d85cc62d0139017560899b850814d28cb` | 293396 |
| `wpa_supplicant/wpa_supplicant_i.h` | `9b8cfb23c7fb1d4d217d6f86f41c06d59baea95c862721213c19a672f5245b43` | `a4b928f07983b9b09cf4e4cb7250261543cfea05fcc53bc518447107e958db1f` | 67061 |
| `wpa_supplicant/wpas_glue.c` | `1070867e9c9037903e2bb08821b2d345ad643dc59d1c9b17ca0e882465947c17` | `cb082009094ad1efc72179630c92b594e6e4b985e885a9f3c05139b27f431e38` | 43994 |
| `wpa_supplicant/wpas_glue.h` | `3aa0271dfc047031f7ccf42ddf718306132548fd287df0fd7ba44bf980e09997` | `41f188732ae7cd92c329d8b017eddcfa225aa48958962fe3a47e352feaecbfc2` | 1069 |
| `wpa_supplicant/wpas_kay.h` | `0dbd842c5cdcebe4cadeb45d5a0c57631627bafec38fc281563c50637734f865` | `7b1630472c899bee193ea332de7a585ed4221c2b94cd3b8b96883dd5ac8c5400` | 1153 |
| `wpa_supplicant/wps_supplicant.h` | `62a6ebc17e3ba5f1370f89c4dc15541d9db7153d8894373735afdab3e1d857b8` | `2279ba4720cde44bed85d84b97951cc4b0fa41edb19f79def7cd968e634411ae` | 5690 |

Design record 0036 also read wpa_supplicant 2.11's release archive (`wpa_supplicant-2.11.tar.gz`, https://w1.fi/releases/, SHA-256 `912ea06f74e30a8e36fbb68064d6cdff218d8d591db0fc5d75dee6c81ac7fc0a`; its `README` states the BSD licence of three clauses) for facts only, and proposes which of its files come in and how (its questions 393 and 396).

## The programs without Open Watcom's runtime

Roadmap task 0.10: what replaces the runtime in the Win16 and Win32 programs (design record 0023). `src/rt` (its C files, `wkrt.h`, `rtstart16.asm`, `rtint16.asm` and `rthelp32.asm`), `src/installer/check_rt.py`, `src/qa/rt_test.c` and `src/qa/rt_host` are written new for this repository. The console start-up's rules for splitting the command line are those Microsoft's documentation of its C run time gives ("Parsing C command-line arguments"), taken as an interface. Nothing of Open Watcom's library was read or copied. Facts taken: the names and registers of the compiler's helpers, read from `wcc386`'s output with `wdis`, and the start-up names its objects ask for, read from its linker's messages (record 0023, sections 2 and 3); the Win16 start-up's interface (`InitTask`'s registers, `WaitEvent`, `InitApp`, the instance data at the data segment's start) from Wine's `dlls/krnl386.exe16/task.c` and the two `.spec` files at commit `a79470449d0388ed3b5ff7975a4cefd6a3d80a2a`, read as interface documentation; MS-DOS's functions and the FindFirst data block from Ralf Brown's Interrupt List, release 61, part B; each named with its SHA-256 in record 0023, section 2, none tracked. GCC's runtime library notice, the other part of the task, is in the table of "Third-party notices" above.

## Third-party captures in the evidence

`src/qa/evidence` tracks 47 PNG screenshots of Microsoft Windows and ReactOS guests and `hid-keyboard.bin`, 89 bytes of QEMU USB keyboard reports captured in a guest; `README.md`: "Windows guest screenshots document interoperability." The text evidence names Microsoft's drivers (`ICHAUD.SYS`, `ES1370MP.SYS`, `HIDPARSE.SYS`, `USBAUDIO.SYS` and others) by file name, version and hash; none of those drivers is tracked. They stay, recorded here (maintainers: "Accept all (Recommended)"; roadmap question 9).

## Microsoft's files

No Microsoft file is tracked: no driver, no DDK header, no install media. `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` of a release (its `AUDIO` and `USB` folders) are WINWDM's own builds with the framework's names (`AGENTS.md`, "No framework file of Windows is copied").

## The MSI4HLPR protocol

Design record 0046 reads msi4nt's design records 15 and 16, msi4nt.h's
MSI4HLPR version 1 declarations and MsgIrqpHelperLook, and msi4hlpr.c's
HelperDispatch as interface documentation. The supplied read-only copies
have SHA-256 `1828d76f487f12b861f716e9b26f02f33039274733ae685b0b563f9dec3beb56`
(msi4nt.h) and `e77be85c577e8b49b6ab79a5035d189485c4a2e8a9abb31f26f673eaeb1e8bb1`
(msi4hlpr.c). No repository commit was supplied with these copies. No
reference file is tracked. Facts taken: device name, IOCTL code, magic,
version, field order, x86 sizes, rejection statuses and order, and the
callable Unicode lookup signature and lifetime expected by the client.
`src/host/hmsihlpr.h` declares these facts with WK_MSIHLPR names;
`src/host/hmsihlpr.c` and its pure core are newly written, with no copied
implementation body. No MSI4HLPR.SYS binary is added to the release.

## Keeping this record true

A commit that adds code from elsewhere, takes a declaration or fact from another project, adds a notice to `licenses/`, or changes a licence statement updates the section it concerns here in the same commit.
