# 0027 - The distribution floppies, one image per edition

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. It is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"). Questions 133 and 165 to 168 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick.

## 1. What this record is

Roadmap task 0.7, question 133: `make media` failed with "Disk full", because the six VMM images (206365 bytes each) and the Explorer installer (967564 bytes) with the rest no longer fit the one 1.44 MB image `src/installer/mkmedia.sh` formatted (`docs/testing/build-reproduction.md`, section 8). Question 133 chose one 1.44 MB image per edition. This record says what that changes, what stays and how it is tested.

## 2. The design

- Three images, one for each installer of `README.md`, "Install": `build/WIN3.IMA` (the Windows 3.x enhanced-mode installer and its six `.386` images), `build/NT3.IMA` (the Program Manager installer for NT 3.1 to 3.51, its six `.SYS` images and the `HOST` folder of the driver host) and `build/DESKTOP.IMA` (the Explorer installer for Windows 95, 98 FE and NT 4.0). The names and volume labels are question 165; `HOST` stays on the `NT3` image only (question 168).
- Each image holds `README.TXT` and the folder of its edition under the folder's own name, so the setup paths on A: that `README.md` gives do not change. `README.TXT` is one text for the three (question 167).
- `mkmedia.sh` formats and fills the three images and prints each one's free space; `mcopy`'s "Disk full" stops it when an edition no longer fits. `release.py` stages the three into `bin/` in place of `WINWDM.IMA`; the tracked `bin/WINWDM.IMA` stays as placed until task 0.11 (question 166). `qemu_guest.py` picks the image of the guest's system unless `--media` names one.
- `check_media.py` checks each image: its size is 1474560 bytes, its top level and each folder hold exactly the edition's files, each file equals the build's and has the loader header of its edition, and the 23 executable files (WIN3 9, NT3 9, DESKTOP 1, HOST 4) are all seen.

## 3. What changes, what stays

Changes: `mkmedia.sh`, `check_media.py`, `release.py`, `qemu_guest.py`, `DISK.TXT`, `README.md`'s Install and Build on Linux (the wording a draft, as the maintainers' wording of user-visible strings is), the roadmap's questions 133 and 165 to 168. Stays: every installer and kernel image, the folder layout on A:, the setup paths, `bin/WINWDM.IMA` as placed.

## 4. How it is tested

The whole build (`make check`, `make media build/KITCHK.EXE`, `check_media.py`, `make imports imports-package`, `release.py`) with the exit codes, and `check_media.py` over images with one fault planted each (a file missing, a file that does not belong, another edition's bytes under a name, a short image), each caught; recorded in `docs/testing/build-reproduction.md`, section 9. An install from an image in a guest is a guest reading, not made by this record's step.
