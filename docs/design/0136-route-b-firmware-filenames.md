# 0136 - Route B native firmware filenames

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed (maintainers). An independent design review agreed the wrapper and its gates, and questioned whether an absolute long filename opens through the native routine; the guest checks below decide the substitution target. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## Evidence

On Windows Me with the MT7612U QEMU model, native NdisOpenFile returned
0xc0000001 for relative Patch_7662.bin even after installation under that
name. A diagnostic call to the same routine with a drive-qualified path
to a separate 8.3 copy, PAT7662.BIN, opened and mapped 20,626 bytes. The
next relative open, FW_7662.bin, succeeded. That reading did not establish
whether the absolute path with the original long filename works.

## Resolution

On Windows 98 SE and Me, WKN6R.SYS checks the adopted companion's raw
vendor image against the pinned NETR28U.SYS 5.01.29.0 SHA-256
`ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`
before binding its imports. Only this image receives the wrapper.

The wrapper compares the counted name against a fixed table by exact,
case-insensitive ASCII match. Its sole entry maps the requested
Patch_7662.bin to the drive-qualified path to the installed PAT7662.BIN
copy. The successful absolute open of PAT7662.BIN on Me supports this
substitution.
FW_7662.bin and other valid unlisted leaves pass to native unchanged.
Invalid counted strings, embedded NULs, non-ASCII characters, paths,
wildcards, DOS device names, empty and overlong leaves fail without a
native call. Native status is returned as given, with a null handle and
zero length on failure.

On non-9x targets, the converted vendor INF's NT.CopyFiles list keeps
the original names Patch_7662.bin and FW_7662.bin. On 9x targets,
rule W23 renames Patch_7662.bin to PATCH_76.BIN and keeps the 8.3 name
FW_7662.bin. On Windows 98 and Me, the list uses directory ID 11, so
Setup copies the files into the Windows system directory. Only on
Windows 98 SE and Me does rule W24 add PAT7662.BIN,PATCH_76.BIN
immediately after the patch row, so Setup also installs the patch as
PAT7662.BIN.
The wrapper gets the Windows folder through WKN51.VXD's
WK51_NATIVE_DIRECTORY probe, which returns the copy saved from
Get_Config_Directory at VxD initialization (Windows 98
DDK VMM.H). It appends SYSTEM and the installed leaf, using the same
directory layout as the companion loader.

At PASSIVE_LEVEL, the wrapper calls the companion's native NdisOpenFile
once with the selected counted Unicode name and the original highest
acceptable address. The stack buffer for a substituted name stays live
through the call. The Windows 2000 DDK ndis.h gives the file call
signatures. Map, unmap and close remain native and use the native handle.
The wrapper does no firmware-content verification.

## Checks

- Host tests exercise the exact Unicode path, ASCII case folding,
  unlisted pass-through, invalid inputs, native status and failure
  outputs, and the route and image gates. Disabling substitution must
  fail the path assertion. The INF converter test converts the vendor form and
  checks that only the 98 SE and Me outputs gain the PAT7662.BIN copy in
  directory ID 11, once.
- On Windows 98 SE and Me with the MT7612U QEMU model, install the
  pinned package through the converted INF. Confirm the absolute open
  of the installed PAT7662.BIN copy, the 20,626-byte patch mapping, the relative
  firmware open, firmware start, and both initialize results.
