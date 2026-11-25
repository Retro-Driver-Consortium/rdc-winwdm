# Tasks 0.3, 4.5 and 7.3 read on dev

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read to tick roadmap tasks 4.5, 7.3 and 0.3: `dev` at `2e9d976`, on the tree of a branch made from it with no change of code. Each clause is read in the files as they stand. No guest was run and nothing was built: the three tasks are documents, and a guest cannot show a document (host-only; not visible in a guest). `scripts/check-text.py` and `scripts/check-lists.py` pass on the branch.

## Task 4.5: the service keys the driver host reads

Only the maintainers' wording was open (the task's own text said it stays open until they approve it). The wording is accepted as drafted (maintainers). The clauses:

| Clause | Where it is met |
|---|---|
| The key form the host expects: the service, the `Drivers` key, each driver's values, `PortQuirks`, the interfaces | `docs/using/wdmhost-keys.md`: "The host's own service" (`Type`, `Start`, `ErrorControl`, `ImagePath`, `DisplayName`), "A hosted driver" (`ImagePath`, `HardwareIds`, `Start`, `PortQuirks`, `WdmLevel`, `HostStatus`, `HostDevices`, `AddReg`), "What the host keeps for itself" (`Interfaces\<n>`) |
| For rdc-usb-windows's installer to write | The document's "Whether the host is installed" says how an installer finds the host (question 160); the decision is recorded at question 160 and in the roadmap's "Decided" |
| In a user document under `docs/using/` | `docs/using/wdmhost-keys.md` |
| The form's source | design record 0003, section 3.12; the level settings, design record 0006; WINUSB's settings the host reads, record 0026 |

## Task 7.3: the user documents say what the software does

The task's one open part was the wording of the new pointer sentence in `README.md`, accepted as drafted (maintainers). The results are in `docs/testing/readme-results.md` (question 14, decided (a)); `README.md` points to that file and to `src/qa/RESULTS.md` (its line 11) and carries no results table. This was read in the file; the older commit that made the move was not re-read.

## Task 0.3: the legal and provenance record

The roadmap's own tail said nothing is left; each part the task names was read in `docs/legal-provenance.md` against the tree:

| Part named by the task | Where it is | Checked against the tree |
|---|---|---|
| What is original | "What is WINWDM's own" | the section exists and names `src`, the artwork and the built files of `bin/` |
| What is third-party, what the built files carry | "Third-party notices (`licenses/`)" | the four files named there are the four files of `licenses/`: `GCC-runtime-library-exception.txt` (72 lines), `MinGW-w64.txt` (1070), `NSIS.txt` (144), `Open-Watcom.txt` (350), the line counts agreeing with the table |
| The declarations taken from other projects | "Declarations and facts taken from other projects"; later sections for the VMM backend's second stage, the WDM 1.0 and 1.20 surfaces, the Windows 3.x platform, NDIS, the supplicant, ReactOS 0.4.16 and the programs without Open Watcom's runtime | read; each source named by file or repository |
| The evidence's third-party captures | "Third-party captures in the evidence" | states 47 PNG screenshots and `hid-keyboard.bin` of 89 bytes; the tree holds 47 PNG files and a 89-byte file |
| The same-author question | "Authorship" | settled by the maintainers' confirmation of ages2001, as the roadmap line says |
| Kept true in the same change | "Keeping this record true" | the rule is stated; not audited commit by commit |

## What is not read here

Whether each licence statement is right is the maintainers' to judge (the record says so itself); only its presence and agreement with the tree were read. The record's descriptions of files in the older sections were read for presence, not re-derived from the sources.
