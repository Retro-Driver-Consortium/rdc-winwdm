# AGENTS.md

The maintainers' guide for rdc-winwdm. Read it before changing anything here.

**A draft.** Under the maintainers' blanket decision for the RDC repositories (maintainers: "Existing and future"), an `AGENTS.md` draft is agreed once an independent review agrees it (`docs/roadmap.md`, task 0.1 and question 11). Treat every rule here as binding and raise what does not fit. A rule that comes from a decision of the maintainers says so, with the decision quoted where it was given in words; a rule marked "proposed" is not decided.

## Purpose

rdc-winwdm holds WINWDM: a source-compatible subset of the Windows Driver Model for legacy x86 Windows, so that the same driver source builds for the Windows Virtual Machine Manager (VMM) and for the NT I/O Manager, and so that unchanged WDM driver binaries can be loaded where the system has no WDM of its own (`README.md`).

Its scope (maintainers):

- **WDM 1.0** on Windows 3.0 in 386 enhanced mode through Windows 95, and on Windows NT 3.1 to 4.0.
- **NDIS 3.0 to 5.0**, planned, not present yet. How it relates to each system's own NDIS is decided (maintainers: "option B"): rdc-winwdm sits beside the system's NDIS, hosts NDIS 5 miniports and presents each to the system as an ordinary miniport of the system's own NDIS version; NDIS 3.0 and 4.0 miniports, full MAC drivers and Windows 95's VxD drivers keep loading through the system's own NDIS, untouched; protocols are unchanged (`docs/roadmap.md`, "Decided"; `docs/design/0002-ndis-beside-the-system.md`, proposed).

Windows 98 first edition and later carry WDM of their own and are not in the scope; where the imported tree reads them (the Windows 98 first edition guests of `src/qa/RESULTS.md`), it reads them as references.

The tree arrived as the maintainers placed it, the WINWDM 1.1-pre tree, and is kept as the first commit of `main` with no edit. What it holds is described, as found, in `docs/design/0001-winwdm-as-found.md`.

How WINWDM relates to the other RDC repositories: rdc-usb-windows records WINWDM as an external dependency that it never bundles or copies in, and carries no Windows 3.x driver on it; Windows 3.x in 386 enhanced mode is carried by rdc-usb-dos (rdc-usb-windows `AGENTS.md`, "Purpose"). Nothing here depends on the RDC USB repositories, and nothing of theirs is copied in.

## Status

The imported tree, unchanged but for its text normalised (`docs/roadmap.md`, Phase 0): line endings and typographic punctuation, no word of it changed. Its host tests pass before and after (`docs/testing/import-and-host-tests.md`); its full build and its guest readings have not been run again here. The NDIS work has not begun.

## Repository layout

What exists now, as the tree arrived (`src`, `bin`, `licenses`) and as the standards add it:

| Path | Holds |
|---|---|
| `src/kernel` | The kernel library and its two backends: the NT image (`WINWDM.SYS` and the `W1xx.SYS` targets), the VMM image (`WINWDM.386` and the `W1xx.386` targets) with its PE loader, and the optional `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` modules |
| `src/include` | The headers of the SDK and the private protocol between the kernel and its programs |
| `src/host` | `WDMHOST.SYS`, the WDM driver host for NT 3.1 to 4.0: loader, kernel additions, Plug and Play manager, PortCls and KS, the bridge to WINUSB's NT client interface |
| `src/mmdrv` | `WDMWAVE.DLL`, the WinMM wave driver over the host's KS filters |
| `src/gui` | Setup, Info and Uninstall: Win16 for Windows 3.x, Win32 for NT 3.x's Program Manager and for Explorer |
| `src/installer` | The build's scripts, the NSIS installer, the floppy image and the release archive |
| `src/resources` | Icons, the wizard bitmap, the resource script and the script that draws them |
| `src/qa` | Host tests, guest test programs, the QEMU scripts, `RESULTS.md` and the evidence |
| `src/Makefile` | The build |
| `bin` | The built kernel images, installers, SDK archives and floppy image, as placed (question 1) |
| `licenses` | The third-party notices of what the built files carry |
| `SHA256SUMS` | The listing `src/installer/release.py` writes, as placed (question 2) |
| `scripts` | The checks of this repository |
| `docs` | Roadmap, design records, test records, issues, provenance, references |
| `external`, `tools` | Local reference mirrors and toolchains, git-ignored except a README |

A move of `src/qa`'s evidence or tests into `docs/testing` or `tests`, as the other RDC repositories place theirs, is not made: their paths are cited from `README.md` and `src/qa/RESULTS.md` (question 15).

## The rules that define this repository

- **One source, two backends.** A WDM service is written once against the WDM declarations and supplied by each backend with that host's own primitives: the NT backend over the NT kernel and HAL, the VMM backend over the VMM and its VxDs. A function driver's source builds for both unchanged (`README.md`, "Source interface"). A service that only one backend can give says so where it is declared.
- **Each binary imports only what its target system exports.** NT 3.1 to 4.0 export different kernel and HAL names; a name a target lacks is supplied by WINWDM or the binary does not load there. The imported tree checks this with `src/qa/check_nt_imports.py` (evidence `src/qa/evidence/nt-imports.txt`). Proposed: an explicit list of the imports each binary may use, checked by the build, as the other RDC repositories keep (task 0.4).
- **Detect, do not assume.** What a system carries (its WDM loader on Windows 98, its NDIS version, its HAL's PCI support) is found out at run time, not inferred from its version number.
- **Beside, not instead.** No system file is replaced or removed. The optional class modules are for a system with no provider of the same name (`README.md`, "Kernel Streaming on native NT"); the NDIS work sits beside each system's NDIS (maintainers: "option B").
- **No framework file of Windows is copied.** `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` here are this project's own code with the framework's names and exports. Microsoft's binaries named in the evidence (`ICHAUD.SYS`, `ES1370MP.SYS`, `HIDPARSE.SYS` and others) are supplied by the tester and are not tracked.
- **Every value a driver reads from the registry or a configuration file** is written by its installer or by `HOSTCTL.EXE` and documented for the user. Proposed: documented under `docs/using/`, as the other RDC repositories do, once that folder exists.

### Names

The names of the imported tree stand as they arrived: the product name WINWDM, the kernel images `WINWDM.SYS`, `WINWDM.386` and the `W1xx` targets, `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, the `Wk` and `WK_` prefixes of the SDK. Whether file names or identifiers move to an RDC prefix, as the RDC USB repositories' `rdcu` and `RdcUsb`, is question 3; nothing is renamed until it is answered. A stand-in keeps the name of the framework file it stands in for (`PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, and an NDIS stand-in when one is written), since the drivers that import it look it up by that name.

## How work is done

- **Branches.** `main` holds the imported tree as its first commit. Work is done on `dev`, each task on a `wt/<task>` branch in its own worktree, merged into `dev` with `--no-ff` once its checks pass. `main` moves only when a maintainer says so.
- **Design before code.** A change of behaviour starts as a numbered record in `docs/design/`, agreed before its code is written. The record says what changes, what stays, and how it will be tested.
- **Agreement under a blanket decision.** Every design record written here is agreed once an independent review agrees it (maintainers: "Existing and future"; question 11). A question on which an independent review disagreed is not covered and goes to the maintainers.
- **The roadmap is the plan.** `docs/roadmap.md` lists the phases and tasks with their state. A task is ticked only when its tests have been run and recorded.
- **Test records say what was read.** `docs/testing/` holds records: what was run, on what, and what was observed. A reading on an emulator is called that; every guest reading of the imported tree is on QEMU. A single reading is called single. Nothing is described as tested that was not. The imported tree's own records are `src/qa/RESULTS.md` and `src/qa/evidence/`, read as they stand.
- **Issues are evidence.** `docs/issues/` records each field report and known issue with what was observed, on which system and hardware, and its state.
- **Maintainers decide.** Where a choice belongs to a maintainer (user-visible wording, defaults, what a release contains, the scope), ask; record the decision where it applies, quoted as (maintainers: "...") where it was given in words, with no date. Do not change a line that records a maintainer's decision.
- **User-visible strings** (the wizards, Info, the installers, `README.md`) are the maintainers' wording. New ones are drafts until approved.

## Third-party material and provenance

The record is `docs/legal-provenance.md`. These rules bind day-to-day work.

- Never add a third-party document, binary, listing or install image: not a specification, not a Microsoft driver, not a DDK header, not a guest disk. Keep them in a git-ignored folder (`external/`, `tools/`, `docs/references/`) and record where to fetch them: filename, version, SHA-256, URL. What the imported tree already tracks is recorded, as found, in `docs/legal-provenance.md`; whether its built binaries stay is question 1.
- A fact may be tracked; the artifact it came from may not. Write facts so a fresh clone can check them: the header and its version, the specification section, the exact command.
- Other implementations (ReactOS, Wine, mingw-w64's headers, WINUSB) are interface documentation, not source. Structure layouts, offsets, constants and observed call order may be taken; function bodies are not copied. Where a file carries declarations taken from another project, it names them (as `src/host/pcwavert.h` names mingw-w64's `portcls.h`), and `docs/legal-provenance.md` records them.
- Defeat no protection mechanism and patch no binary that is not this project's own. The tree's own build post-processes its own images (`src/installer/pe_checksum.py`, the section renames of the Makefile); that is not patching.
- Keep the licence statements in `README.md`, `LICENSE` and `licenses/` true. Write no legal conclusion into any file. The code is under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later` (maintainers: "WINWDM license is meant to GPL 2 or later. Please change it"); `LICENSE` holds the licence's text and `README.md`, "License", the statement. The tree arrived under the MIT License, which the first commit of `main` keeps. How the documents and new files are stated is question 7; how the third-party parts sit beside the licence is recorded in `docs/legal-provenance.md` and questions 16 and 17.

## Commits and tracked text

- Commit messages are plain statements of what changed. No `Co-Authored-By` or other attribution trailer.
- Never push, tag, sign or cut a release unless a maintainer asks for that action.
- No tracked file or commit message names a review tool, a reviewer or a review round, or a development machine by its host name. No tracked file names a user's home path or a local drive path.
- **Dates and upstream tags** (decided for the RDC repositories, maintainers: "Don't cite upstream tag anywhere. Just use the repos as-is. Year can keep 2026. Anywhere else no dates."): a copyright notice keeps its year; nothing else carries a date; a decision is attributed as (maintainers) with no date. A source is identified by its repository, its commit and the hashes of its files, with its version number beside them where it has one. The imported text that carries dates is listed, not changed (question 5).
- User documents (`README.md`, the wizards' texts) say what the software does. Testing status belongs in `docs/testing/`; the imported `README.md` carries test results, which stay until question 14 is answered.
- Text is ASCII with CRLF line endings: no byte of 0x80 or above, and no control byte other than TAB, CR and LF. Documents count as source for this rule (maintainers: "Docs count as source"). `.gitattributes` keeps the working files at CRLF and git's copy at LF; `scripts/check-text.py` checks it (task 0.4). The files marked `-text` (built binaries, images, captured data) are not text. Nine files are held to the rule with one part relaxed, each named with its reason in the check's `EXCEPTIONS` table: eight keep LF endings because the build or a host relies on them (question 4), and one third-party notice keeps its contributors' names in UTF-8.

## Coding style

As the imported tree is written; the parts marked "proposed" follow the other RDC repositories.

- C. No C++ syntax. Assembly already in the tree (`src/kernel/vxd.asm`, `src/host/hmath.S`) is allowed as it stands; proposed: new assembly needs a design record.
- Driver code is freestanding (`-ffreestanding -fno-builtin`, no C run time linked but what the Makefile names) and builds with `-Wall -Wextra -Werror`, as the Makefile has it.
- Each part keeps the toolchain it is built with (decided for every RDC repository): the i686 MinGW-w64 cross compiler and binutils for the kernel images and the host, NASM and JWlink for the VMM image, Open Watcom 2 for the Win16 and Win32 programs, NSIS for the Explorer installer, a host C compiler for the host tests (`README.md`, "Build on Linux"). Whether this conflicts with anything the other RDC repositories hold is question 8.
- Comment on why, where that is not obvious; not on what the code does.
- Error paths release everything they acquired.
- Do not assume physical addresses above 4 GB are usable.
- Take structure layouts, IRQL rules and calling conventions from the DDK and the documentation of the system in question, not from memory, and cite them.
- New logic comes with host tests in `src/qa`, as the tree's `make check` runs them.

## What not to do

- Do not replace or remove a system file, and do not take the place of a system's NDIS.
- Do not copy a framework file of Windows, or put another vendor's file into a release without a recorded maintainer decision.
- Do not copy code in from another project without recording where it came from in `docs/legal-provenance.md`.
- Do not commit a third-party document, binary, listing or install image.
- Do not rename an imported file or identifier before question 3 is answered.
- Do not edit the imported text's records (`src/qa/RESULTS.md`, `src/qa/evidence/`) beyond the normalisation of their text; a new reading is a new record.
- Do not use undocumented operating-system internals without recording why there is no other way.
- Do not write testing status into a user document.
- Do not write a date into any document.
