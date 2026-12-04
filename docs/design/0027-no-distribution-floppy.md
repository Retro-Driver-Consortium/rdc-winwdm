# 0027 - No distribution floppy: the release is plain files to copy

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' decision on proposed design records (roadmap question 11), on the maintainers' answer to question 133 (maintainers: "no need floppies as people can copy it themselves") and the independent review's agreement. Questions 165 to 167 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated.

## 1. What this record is

Roadmap task 0.7, question 133: `dev`'s files no longer fit the one 1.44 MB image `make media` formatted (`docs/testing/build-reproduction.md`, section 8). The maintainers' answer is that there is no distribution floppy. What is left to design is small, and this record keeps it in one place.

## 2. The design

- The release 1 archive built by `release.py` contains the edition folders `NT3` and `DESKTOP`, the driver host's files in `HOST`, the libraries and `KITCHK.EXE`, and `README.TXT` (from `src/installer/DISK.TXT`), all under `bin/`. A user copies the folder for the Windows system to it and runs its `SETUP.EXE`; `README.md`, "Install", says so. The question 304 follow-up defers `WIN3` to release 2 (maintainers).
- `make media`, `src/installer/mkmedia.sh` and the images are gone. `make package` builds the folders.
- `src/qa/check_media.py` checks the built folders (16 executable files against their loader headers, the icons) and, given an archive, that it holds the same bytes under `bin/`, the text beside them and no floppy image.
- Floppy images remain only as test media: `src/qa/qemu_guest.py` and the smoke wrappers build one from an edition folder with mtools to carry files into a guest that has no network. They are not shipped (question 165).
- The tracked `bin/WINWDM.IMA` stays as placed until task 0.11 (question 166).

## 3. How it is tested

The whole build with the exit codes, `check_media.py` on the folders and on the archive, with faults planted in a copy (a file left out of the archive, a changed byte, a floppy image added); recorded in `docs/testing/build-reproduction.md`, section 9. An install from a copied folder in a guest is a guest reading, not made by this record's step.
