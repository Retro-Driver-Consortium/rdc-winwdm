# 0159 - RDC INF Converter for Windows 95, 98 and Me: source disk entries, the catalog line and NT copy flags

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent review. Roadmap task 7.17; the scope of v1.4, its first gate (adapters with converted drivers on Windows 98 Second Edition). Amends record 0111, section 6 (rules W18 and W23, and new rules W26 and W27), and rule P3 of its section 7: on the 9x targets W26 adds empty fields to `[SourceDisksNames]` entries; nothing else of P3 changes. Record 0172 replaces the network-specific adoption and validation steps.

## 1. What this record is

Realtek's Windows 7 package for the RTL8111F (`rt86win7.inf` 7.154.1014.2022, SHA-256 of the INF `5c5f881886c7b63f62888cf5ccc4fa842584522e99fb577d879bc7c80547992d`), converted for Windows 98 Second Edition or Me and installed through Device Manager (**Update Driver**), ended with only the network class installer's own values in the adapter's key: no `AddReg` or `CopyFiles` of the install section ran, the vendor's file was not copied, and **Adopt network adapters** found nothing to adopt (task 7.17). The task named the `CatalogFile` line as the suspect. This record gives the cause found and changes the converter for the 9x targets.

## 2. What was read

Emulator readings, each single (the C and D readings are the fourth attempts: the first three were spoilt by the rig, attempts 1 and 3 stopping before Update Driver and attempt 2 reaching it but with the rig skipping the install's own copy prompts in a folder window that 98 Second Edition reopened after Setup, so they are not counted), of the emulated RTL8111F (QEMU's `rtl8168` model) on Windows 98 Second Edition, through the proof rig's Device Manager flow with the v1.3 kit 11, each installing a hand-edited test package of the converted INF (the vendor's files unmodified), the catalog line removed in all of them:

| Package | What differs from the converter's output besides the catalog line | Result |
|---|---|---|
| B (`rt7pkg-8111w7sepkgB-1`) | `AddReg` only the route B section | the class key holds only `DriverDesc` and `MatchingDeviceId`; no file copied; no restart asked |
| A (`rt7pkg-8111w7sepkgA-1`) | no `DelReg`, one copy list | as B |
| C (`n6usb98-rt7pkgC-4`) | B without `DelReg` and the second copy list, `[SourceDisksNames]` with its three commas, `[SourceDisksFiles]` of the one file | the restart the route B hook asks for appeared and the driver page names the provider Realtek with the install date; the run then stopped in repeated copy-files prompts of the rig before the adoption step, so the adapter key, the adoption, DHCP and ping were not read |
| D (`n6usb98-rt7pkgD-4`) | a minimal INF in the form of the converted Archer T2UB Nano INF | as C |
| E (`n6usb98-rt7pkgE-1`) | B with only the line `1 = %DiskDescription%` of `[SourceDisksNames]` written `1 = %DiskDescription%,,,` | as C |
| F (`n6usb98-rt7pkgF-1`) | B with only `[SourceDisksFiles]` reduced to `name = 1` | as B |

So the catalog line is not the cause, and E against B and F isolates it (F, B with only `[SourceDisksFiles]` changed, failed on the same rig as E): Realtek's `[SourceDisksNames]` entry gives the description alone (`1 = %DiskDescription%`). Windows 2000 and later take that form (Windows XP DDK, "INF SourceDisksNames Section": the fields after the description are optional). The 9x setup engine, given an entry with the description alone, ran no part of the install section and reported success (the Windows 95 DDK `DEVINST.DOC`, "SourceDisksNames Section", gives `<disk-ordinal>="<disk-description>",<disk-label>,<disk-serial-number>`); with the empty fields written (`desc,,,`, the form of the converted T2UB INF, `1=%DISKNAME%,,,`, and of the Intel 4965 INF, `1=%SOURCEDISK1%,,`, both of which install) it installs. The same package on Me, the catalog line removed (`rt7pkg-8111w7mepkg-1`), recorded the INF and section but ran no `AddReg` either; Me is taken to have the same cause, its reading with the fixed converter is owed.

## 3. The change

All three apply only to the 9x targets (Windows 95, 98 First and Second Edition, Me), every rule of record 0111 otherwise unchanged; each change is a report line.

- **W26 (new).** In each `[SourceDisksNames]` section rule S8 writes for the target, an entry whose value has fewer than three fields after the description is written with empty fields added to make three, `desc,,,` (the form of the converted T2UB Nano INF, which installs; the Windows XP DDK's layout is description, tag file, unused, path). An entry with an empty value (`1 =`) gets the three empty fields after an empty description. Fields already present are kept as written, a quoted description included; an entry with three or more fields is unchanged. The report: `W26 [SourceDisksNames] 1 = %DiskDescription% -> 1 = %DiskDescription%,,, | the form the 9x setup engine installs from`.
- **W18 (changed for 9x).** The `CatalogFile` line, and any decorated form, is dropped and the catalog is not copied (`W18 catalog dropped: the 9x setup engine asks for it and checks no signature`); this is task 7.17, which the maintainers added (maintainers: "add to do in next release"). W23 on the 9x targets no longer reads `CatalogFile`, so the dropped catalog takes no 8.3 name and other names are given as if it were absent. On Windows 98 Second Edition Setup asked for `rt86win7.cat` during the copy of the converter's output; the 9x systems check no driver signature (`docs/using/inf-converter.md`). On the NT targets W18 is as before.
- **W27 (new).** In each copy list, a file's flags field has the bits 1000h, 2000h and 4000h and any higher bit cleared, the lower bits kept; the value is written in the form it was read (hexadecimal with `0x` stays hexadecimal, `0x2002` becomes `0x2`; decimal stays decimal). These bits are defined only as NT setup flags, 1000h and 2000h since Windows 2000 (Windows 2000 DDK `setupapi.h`, `COPYFLG_REPLACE_BOOT_FILE`, `COPYFLG_NOPRUNE`) and 4000h later (WDK 7.1 `setupapi.h`, `COPYFLG_IN_USE_TRY_RENAME`); the lower NT flags are kept, as the readings show none failing. Realtek's package carries `RTNICPRO.DLL,,,0x00006000`; the readings do not show these flags causing a failure (E, with that line, installs), and the change removes values with no 9x meaning. A field that is not a number is kept; `DelFiles` and `RenFiles` lists are not touched. The report: `W27 [RTLDLL.CopyFiles] RTNICPRO.DLL,,,0x00006000 -> RTNICPRO.DLL,,,0x0 | NT copy flags`.

`DelReg` sections are kept as they are: package A, without them, failed as B did, and C and D show nothing against them.

## 4. What stays

The NT targets, the 9x rules W1 to W25, the selection of models and the route B and WKN51 hooks are unchanged. The converted INF still installs on the 9x systems from the converter's output folder; the catalog is no longer in that folder for those targets. `docs/using/inf-converter.md` (the files copied, W23's list of names, signatures) is updated to match, its new sentences drafts.

## 5. Tests

- Host tests (`src/qa/infconv_test.c`): W26 on an entry with the description alone, with one and two fields, with three and more (unchanged), with a quoted description, with an empty value and in a decorated section S8 writes; W18 dropping the line and not copying the catalog on 95, 98 First and Second Edition and Me, keeping both on 2000; W23 giving the catalog no 8.3 name on the 9x targets (the existing W18 and W23 catalog tests changed for the 9x targets and kept for 2000); W27 on `0x00006000` (to `0x0`), `0x1000`, `0x2002` (to `0x2`), a decimal value with 8192 added, a non-numeric field, and `DelFiles` and `RenFiles` untouched; W26 and W27 leaving 2000 and XP output unchanged; the converted `rt86win7.inf` (pinned test input) for 98 Second Edition carries the padded entry, no catalog line and the cleared flags.
- Emulator readings: the RTL8111F with Realtek's Windows 7 package on 98 Second Edition and Me, converted with the fixed converter in the guest, through Device Manager, **Adopt network adapters**, restart, DHCP and ping (task 7.17-R).
