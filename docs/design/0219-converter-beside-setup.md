# 0219 - RDC INF Converter beside Setup, not inside it

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** approved (maintainers); its guest rows are open. They asked for it: a change of the converter alone should not change every `SETUP.EXE`, each of which is then tested again.

## 1. What is there in 1.9

`INFCONV.EXE` and `INFCONVC.EXE` are packed in the five Explorer Setups (`95\`, `98-me\`, `nt3-4\nt4\`, `nt-x86\`, `nt-x64\`). The same two files also lie loose in each system folder and in `tools\`: 6 copies of each, all the same bytes (`release.py` checks that). A kit built without the x64 parts (`--no-amd64`) has 5 copies and 4 Explorer Setups. The Program Manager wizard (`nt3-4\SETUP.EXE`) carries neither and copies the loose ones of its own folder. Setup always installs the converter; there is no box for it.

## 2. What changes

The Explorer Setups take the converter from the loose files that already lie beside them. Nothing is packed any more, and no `SETUP.EXE` holds the converter's bytes, size or hash.

- **Where.** The folder of `SETUP.EXE`; for `nt3-4\nt4\SETUP.EXE`, which has no copy of its own, the folder above it when its own has none.
- **One new file, `INFCONV.ID`,** beside each copy in a system folder, made by the package step: the kit's version and, for each of the two programs, its size and SHA-256. Example:

  ```
  RDC INF Converter 1.10
  INFCONV.EXE 238080:<64 upper-case hex digits>
  INFCONVC.EXE 223232:<64 upper-case hex digits>
  ```

- **What Setup checks.** The three files are one set. Setup reads `INFCONV.ID`, copies both programs into its private temporary folder, then takes size and SHA-256 of these copies with the routine it has (`RDCSHA.DLL`) and compares them with `INFCONV.ID`, whose version has to be Setup's own. What was checked is what is installed. The copies are made writable first, since a CD's files are read-only. This finds a damaged or cut file, one of the two missing, and files of another release put together. A set that lacks a file, whose `INFCONV.ID` has another form, version or anything after its three lines, whose programs do not match, or that cannot be copied, counts as not there. `nt3-4\nt4\SETUP.EXE` then tries the folder above, whatever was wrong with its own; the log names the reason for each folder looked at. It is no protection against someone who changes the files on purpose; who can do that can change `SETUP.EXE` as well.
- **When.** Before the first change to the computer. A disk that is taken out later does no harm.

### Why not a single copy in `tools\`

`docs/using/package.md` promises that each system folder is complete when copied whole. With one copy in `tools\`, a folder copied alone would have no converter, on the machines where people copy single folders the most, and the Program Manager wizard, which stops when one of its files is missing, would have to be changed. The gain wanted is the same either way. The loose copies are there today, so the download does not grow by more than the five small `INFCONV.ID` (`tools\` has no Setup and gets none); each `SETUP.EXE` gets smaller.

## 3. When the converter is not there

An Explorer `SETUP.EXE` copied alone, without its folder, works in 1.9 and has to go on working. (The Program Manager wizard always needed its folder.)

| Case | What Setup does |
|---|---|
| First installation | Everything else is installed. No Start menu item for the converter. A notice says what is missing and what to do; `/S` writes it to the log. Exit code 0, as after other warnings |
| Upgrade or repair, the kit has a converter | The installed one stays, with its Start menu item; the same notice says that it was not updated |
| Upgrade or repair, it has none | As in a first installation |
| A program of the converter is running and would have to be replaced or put back | Setup asks to close it and stops before any change, exit code 2. In 1.9 only an upgrade looks before; a repair of the same version found it in the middle |

The wording (approved, maintainers): "RDC INF Converter was not installed: INFCONV.EXE, INFCONVC.EXE and INFCONV.ID of this version are not beside SETUP.EXE. Copy the whole folder of the kit and run Setup again to add it." and, over an installed one, "RDC INF Converter was not updated: ..." with the same rest.

**After a power cut.** The two programs are replaced one after the other, and a run that was cut can have replaced only the first, or on 95, 98 and Me have left one under its held name (`.O15`). A run that finds the set finishes both, as now. A run without the set puts a held program back under its name and deletes the staged copies, before it keeps what is there. The window and the console program can then be of two versions until Setup is run from the whole folder; each is whole by itself, and neither starts the other.

The notice comes at the start of the copying, when the choice is already made, in one box with OK. It does not stop Setup.

## 4. Upgrades, uninstall, Windows NT 3.x

- **From 1.5 to 1.9.** The files have the same names in the same folder. The staged replacement with its recovery after a power cut (record 0177) stays; only the source of the witness copy changes.
- **An older Setup over 1.10** refuses as before.
- **Uninstall** deletes by name and is not changed. `INFCONV.ID` is not installed.
- **NT 3.x.** The wizard's `SETUP.EXE` never held the converter. It goes on copying its folder's files and needs both programs there, as today. `INFCONV.ID` lies beside them, not read by it.
- **RDC WinWDM Info on NT** runs the installed `INFCONVC.EXE` with `/plan` and takes its answer only in the plan format it knows (`plan=1`, `drvlogic.c`). Without the program, on NT 4.0 after `SETUP.EXE` alone, its **Install** says "HOSTCTL.EXE or INFCONVC.EXE is missing. Run RDC WinWDM Setup again.", as it does today. A converter from 1.8 on writes that format; an older one has no `/plan`, and Info says that the preparation failed. So the rule for later changes: a plan that an Info of the same format would read wrongly gets a new format number.

## 5. Tests

- The script holds no `File` line, define or hash for the converter in any level: `check_nsis.py`, with altered copies.
- `release.py` refuses a stage where a `SETUP.EXE`, its blocks unpacked as `check_nsis.py` unpacks them, holds the converter, known by the report text in it and so an older one too, or this one's SHA-256; with a 1.9 `SETUP.EXE` put into the stage as the altered copy; where a folder lacks one of the three files, or where `INFCONV.ID` does not match them.
- The proof of the gain: two packages from one source, the second with another converter; every `SETUP.EXE` has the same SHA-256 in both. Kept as a script, `src/qa/converter_apart.py`, that compiles each level's Setup twice.
- Setup's own functions on a scratch folder (`setup_upgrade_test.py`): whole set, each file missing, cut, changed, another version, nothing there with and without an installed converter, NT 4.0's folder above, and a cut upgrade followed by a run without the set.
- Guest rows: section 6.

## 6. Guest rows this needs

One first installation and one upgrade from 1.9 for each Explorer Setup (95, 98 SE or Me, NT 4.0, one of 2000, XP or 2003 x86, one x64), reading that the converter starts from the Start menu; on 95 and NT 4.0 also `SETUP.EXE` copied alone, first installation and over 1.9, with the box read, on NT 4.0 with **Install** in Info, and then Setup from the whole folder; one installation from a CD; NT 3.51 one first installation by the wizard.

## 7. Decided, and open

1. Decided: the loose copy stays in every system folder rather than once in `tools\` (section 2).
2. Decided: Setup always installs the converter. There is no box to leave it out.
3. Decided: the wording of the two notices of section 3.
