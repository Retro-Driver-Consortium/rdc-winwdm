# scripts/imports

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The import lists: for each PE image the build produces, the names it imports (`AGENTS.md`, "The rules that define this repository": each binary imports only what its target system exports; `docs/roadmap.md`, task 0.4). `scripts/check-imports.py` reads each image and fails on an import its list does not hold and on a row of its list the image does not import.

## Which list an image is held to

`<folder>-<file>.allow`, where `<folder>` is the name of the folder the image is in, when that list exists, and otherwise `<file>.allow`; both in lower case. The folder form is for images that share a name: `nt3-setup.exe.allow` for `build/NT3/SETUP.EXE` and `desktop-setup.exe.allow` for `build/DESKTOP/SETUP.EXE`. `src/installer/build_gui.py` copies the NT kernel images into `build/NT3`, and both copies are held to one list, `winwdm.sys.allow` and the `w1xx.sys.allow` lists. An image with no list fails the check.

The lists cover the x86 PE images of the release (`bin/` as placed, `src/Makefile`): the six NT kernel images, `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE`, `KITCHK.EXE`, the four programs of `build/NT3` (`SETUP.EXE`, `INFO.EXE`, `UNINST.EXE`, `NTSVC.EXE`) and the NSIS installer `build/DESKTOP/SETUP.EXE`. Not covered: the Win16 programs of `build/WIN3` (NE images) and the VMM images `WINWDM.386` and `W1xx.386` (LE images), which have no PE import table and which the check fails rather than passes; the test drivers and programs the Makefile builds for `src/qa`.

## Format

ASCII with CRLF line endings, as every tracked file. One row per line; blank lines and lines starting with `#` are comments.

```
MODULE!SYMBOL   notes to the end of the line
```

- `MODULE!SYMBOL`: the module and the imported name, as `ntoskrnl.exe!IoCreateDevice`. The module is matched without case, as the loader matches it; the name exactly. An import by ordinal is written `MODULE!#n`, with `n` in decimal and no leading zero. A row may appear once.
- Notes: optional, to the end of the line.

There is no flavour column, as rdc-usb-windows's lists have: this build makes one image of each name.

## What the check does not read

Whether NT 3.1 to 4.0 (or, for the NSIS installer, Windows 95) export each name a list holds: a list says what an image imports, and a new row is the point at which that question is asked. The tree's `src/qa/check_nt_imports.py` reads the images' imports against export catalogs of NT 3.1 to 4.0 that are not tracked (`src/qa/RESULTS.md`; evidence `src/qa/evidence/nt-imports.txt`).

## Drafting a list

```
python3 -I -B scripts/check-imports.py --report src/build/NEW.SYS
```

prints the image's imports as rows and checks nothing. Each list here was drafted that way from the image built from source at commit `9d06ab2`, but `desktop-setup.exe.allow`, drafted from `bin/DESKTOP/SETUP.EXE` as placed (`docs/testing/import-lists.md`).
