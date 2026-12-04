# scripts/imports

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The import lists: for each image of the release the build produces, the names it imports (`AGENTS.md`, "The rules that define this repository": each binary imports only what its target system exports; `docs/roadmap.md`, task 0.4). `scripts/check-imports.py` reads each image and fails on an import its list does not hold and on a row of its list the image does not import.

## Which list an image is held to

For images outside the NT3 variant rules below, use `<folder>-<file>.allow`, where `<folder>` is the name of the folder the image is in, when that list exists, and otherwise `<file>.allow`; both in lower case. The folder form is for images that share a name. It selects `desktop-setup.exe.allow` for `build/DESKTOP/SETUP.EXE` and `win95-portcls.sys.allow` for `build/WIN95/PORTCLS.SYS`, the Windows 95 PortCls (design record 0025, section 3.6), beside `portcls.sys.allow` for `build/PORTCLS.SYS`. `src/installer/build_gui.py` copies the NT kernel images into `build/NT3` and the VMM images into `build/WIN3`, and both copies of each are held to one list: `winwdm.sys.allow` and the `w1xx.sys.allow` lists, `winwdm.386.allow` and the `w1xx.386.allow` lists. The Win16 programs share their names with those of `build/NT3`, so theirs are `win3-setup.exe.allow`, `win3-info.exe.allow` and `win3-uninst.exe.allow`. The three test builds of `WINWDM.386` have lists of their own: `fsdiag-winwdm.386.allow` for `build/fsdiag/WINWDM.386` and `kitload-winwdm.386.allow` for `build/kitload/WINWDM.386`, whose rows are the release image's, since the test code they add calls no other service, and `pldrprobe-winwdm.386.allow` for `build/pldrprobe/WINWDM.386`, the probe of design record 0039, step 0, whose rows are the release image's and the seven `VXDLDR` services the probe calls. `build/W16CHECK.EXE` is held to `w16check.exe.allow`. An image with no list fails the check.

The lists cover the x86 PE images of the release (`src/Makefile`; the imported `bin/`, recorded in `releases/1.1-pre.md`): the six NT kernel images, `PORTCLS.SYS` and `WIN95/PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE`, `KITCHK.EXE`, the four programs of `build/NT3` (`SETUP.EXE`, `INFO.EXE`, `UNINST.EXE`, `NTSVC.EXE`) and the NSIS installer `build/DESKTOP/SETUP.EXE`; and, with no PE import table, the VMM images `WINWDM.386` and `W1xx.386` (LE), their copies in `build/WIN3`, the FS readings' image `build/fsdiag/WINWDM.386`, the test image of the load route `build/kitload/WINWDM.386` and the probe image `build/pldrprobe/WINWDM.386` (`src/mk/v95.mk`), and the Win16 programs, `build/WIN3`'s three and `build/W16CHECK.EXE` (NE, `src/mk/gui.mk`), each read as the format below says (question 123).

`make imports` also reads the capture test tool `AVSTEST.EXE` (design record 0050, step 5) and the power test images `WKCMPOW.SYS` and `CMSHUT.EXE`. It reads `WKSCSIT.SYS`, the hosted USBSTOR disk probe, against the Windows 98 first edition WDM 1.0 export catalog. Other QA-built PE test programs outside `make imports` include `QAAGENT.EXE` and `RTTEST.EXE`. Four more images outside the target have lists for `STREAM.SYS`'s readings (design record 0033, section 8, step 6): `WKSTRM.SYS`, `WKSTRMU.SYS` and `WKSTRMC.SYS`, whose `ntoskrnl.exe` and `hal.dll` rows are each a name of `WINWDM.386`'s tables, and `STRMTEST.EXE`. `make imports` does not read those four; they are read by naming them to `scripts/check-imports.py`.

`make check-imports` also reads the release 1 QA images when present: `WKCLASS.SYS`, `WKMISS.SYS`, `WKNOTIFY.SYS`, `WKSHARE.SYS`, `WKSTOP.SYS`, `WKUSBD.SYS`, `WKLVREG.EXE`, `QAINFO/INFO.EXE`, `PMCHECK.EXE` and `GATETEST.EXE`. It also reads `WKCMSS.VXD` and `CMSS.EXE`, the CONFIGMG stop/start fixtures outside the release.

For task 4.9-R, it reads `WKMSIQ.SYS`, `MSIQ.EXE`, `WKMSICM.SYS`,
`WKMSICR.SYS` and `WDMHOSTF.SYS` when built. The last uses the ordinary
`wdmhost.sys.allow` list. These images are guest QA fixtures.

## Format

ASCII with CRLF line endings, as every tracked file. One row per line; blank lines and lines starting with `#` are comments.

```
MODULE!SYMBOL   notes to the end of the line
```

- `MODULE!SYMBOL`: the module and the imported name, as `ntoskrnl.exe!IoCreateDevice`. The module is matched without case, as the loader matches it; the name exactly. An import by ordinal is written `MODULE!#n`, with `n` in decimal and no leading zero. A row may appear once.
- Notes are optional, to the end of the line. For a named PE data import,
  use `MODULE!SYMBOL DATA reason for binding the data cell`. The reason is
  required. An executable x86 indirect jump or call through the declared
  slot, identified by a base relocation on its operand, fails the check.
  The PE import directory records names and slots without a data/code flag.
- Every 98-family PE import of `ntoskrnl.exe`'s `*ObjectType`, `PsThreadType`
  or `PsProcessType` requires a `DATA` row. This check also runs when a list
  omits system catalogs. The existing NT and WINWDM-only KS, STREAM,
  WDMHOST and Windows 95 class lists keep their previous checking scope
  unless they name a 98-family catalog.

For PE images, `KNOWN_ORDINAL_ALIASES` in `scripts/check-imports.py` maps documented module and ordinal pairs to export names before comparison, counting both forms together once. The list row stays by name: `comctl32.dll!InitCommonControls`. Ordinal 17 is accepted because it is the ordinal of `InitCommonControls` in the export table of the i386 `comctl32.dll` of versions 5.82 and 6.0, read from the file's export directory; the stock NSIS stub imports it by that ordinal. A table row may be added only when the ordinal and its name are read from the module's export directory.

The other two forms (question 123):

- **A Win16 program (NE):** its imports are the relocation records of its segments that name an imported ordinal or an imported name. The module is the name in its module reference table, in lower case and with no extension, as `kernel`, `user`, `gdi`: `user!#1` or `user!MessageBox`.
- **A VMM image (LE):** a VxD has no import table. What it takes from the system are the services of the VMM and of other VxDs, each called by `int 20h` and a dword with the device id in its high word and the service number in its low word, bit 15 being the jump bit of a VxDJmp. Every `int 20h` in an executable object is read as one, and the row is `vxd-DDDD!SSSS`, both four lower-case hexadecimal digits, the jump bit taken off: `vxd-0001!000e` for the VMM's `Schedule_Global_Event`. The notes name the service, from the comment beside its call in `src/kernel/*.asm`. An LE image that names an imported module fails the check.

An optional `# systems: w2k-rtm w2k-sp1 w2k-sp3 w2k-sp4` line requires every row to occur in every named system's catalog under `systems/<system>/`. Modules map to `ndis.exp`, `usbd.exp`, `ntoskrnl.exp` and `hal.exp`. For `w98fe`, `w98se` and `me`, the check uses the module-qualified catalog for `ntoskrnl.exe` or `hal.dll` if present and falls back to `ntkern.exp` if that catalog is absent. A missing module catalog or a missing name fails, including an unknown module. The image must still match its list exactly (design record 0044, section 3.6). An optional `# own: wkw120.sys` line names this project's own export libraries, whose rows no system catalog holds and the systems line passes over; each is held to the library's exports by the generator of its importers' tables (`src/installer/mkw120stub.py`'s self-test for `wkw120.sys`).

The NT3 programs share their paths across builds. Use `--nt3-variant plain`
(the default) for `w32`, `--nt3-variant ndis` for `build_gui.py --ndis`
or `--qa-ndis-cycle`, and `--nt3-variant wpa` for `--wpa` and the
package. The plain and NDIS builds have identical import lists. The WPA
build selects `nt3-wpa-setup.exe.allow`, `nt3-wpa-info.exe.allow` and
`nt3-wpa-uninst.exe.allow`. `NTSVC.EXE` uses the same list for every
variant. The NDIS cycle's `FAIL` folder uses the NT3 lists under the
`ndis` selection. A missing NT3 variant list fails the audit.

## What the check does not read

Whether NT 3.1 to 4.0 (or, for the NSIS installer, Windows 95) export each name a list holds, and whether each VMM version (3.0, 3.1, 4.0) has each service a VMM image's list holds: a list says what an image imports, and a new row is the point at which that question is asked. The tree's `src/qa/check_nt_imports.py` reads the images' imports against export catalogs of NT 3.1 to 4.0 that are not tracked (`src/qa/RESULTS.md`; evidence `src/qa/evidence/nt-imports.txt`).

## Drafting a list

```
python3 -I -B scripts/check-imports.py --report src/build/NEW.SYS
```

prints the image's imports as rows and checks nothing. Each list here was drafted that way from the image built from source at commit `9d06ab2`, but `win95-portcls.sys.allow`, drafted from the image built with MSVC 6.0 on branch `wt/stand` (design record 0025, section 3.6), `desktop-setup.exe.allow`, drafted from `bin/DESKTOP/SETUP.EXE` as placed, and the lists of the VMM images and the Win16 programs, drafted from the images built from source at commit `b4a3a8a` (`docs/testing/import-lists.md`). The lists of the eleven programs built with Open Watcom (`nt3-*`, `win3-*`, `kitchk.exe`, `hostctl.exe`, `wavetest.exe`, `wdmwave.dll`) were then redrafted from the images built with the run time of `src/rt` in place of Open Watcom's (design record 0023, section 6).

The lists of the FS readings' image and the load route's test image were drafted from the images the build wrote at commit `de540c7`, whose tree they are in. The list of `W16CHECK.EXE` was drafted from an image built from the same sources before it was written, not from a build made for it: it is unverified. `make check` runs the reader's cases and holds each NE program and LE VMM image the build has made to its list; `make imports` and `make imports-package` build and read the images of the release and the package (`src/mk/bld.mk`).
