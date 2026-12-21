# 0177 - Setup installs over the previous public kit in place

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed after an independent review, whose changes are in the text. The [readings](../testing/upgrade-in-place-readings.md) of section 10.1 agree with sections 5, 6.1 and 6.3.

Roadmap task 7.19. Amends records [0031](0031-desktop-installer-components.md), [0146](0146-setup-own-kmdf-98-cold-payload.md) ("A later kit with a new pair") and [0153](0153-release-kit-by-windows-level.md).

## 1. The decision

From 1.5 on, every Setup installs over the previous public kit in place (maintainers). 1.6 Setup upgrades 1.5. It still refuses v1.2 to v1.4, with the message and the exit code 2 it has now. 1.7 accepts 1.5 and 1.6: an upgrade to 1.6 that never finished still carries the version 1.5. Its table of earlier kits keeps the rows of 1.5 and gains those of 1.6 (section 3).

The 1.6 branch says that 1.6 refuses v1.5. That text goes with the code of this record: `src/installer/DISK.TXT` (section 2 and the 1.6 history entry), `docs/using/install.md` ("Install" and "Moving from an earlier kit"), `docs/using/release-notes.md` ("Release 1.6"), and the refusal itself (`ReadMaintenance` in `desktop.nsi`, `WkUnsupportedKit` in `install.c`).

## 2. What 1.5 leaves on a machine

Read from the sources of 1.5 (the installers differ from the 1.6 branch in the version alone) and from the files unpacked from the five Setups in `releases/rdc-winwdm-1.5`. `DIR` is `%WINDIR%\WINWDM`, `ARP` is `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit` (on x64 in the 32-bit view), `DRV` is `System32\Drivers`.

| System | Files | Registry and SYSTEM.INI |
|---|---|---|
| Every Explorer Setup | `DIR`: `INFO.EXE`, `HOSTCTL.EXE`, `INFCONV.EXE`, `INFCONVC.EXE`, `UNINST.EXE`, `DESKTOP.VER` (first line `1.5`); two Start menu items | `ARP`: `InstallLocation`, `DisplayName`, `Publisher`, `DisplayVersion` = `1.5`, `UninstallString`, `DisplayIcon` |
| 95 | `DIR`: `WINWDM.386` (one of `W100`, `W105`, `W110`, `W120`), `PORTCLS.SYS`, `KS.SYS`, `STREAM.SYS`, `AUDIO\WDMWAV16.DRV`; with WDM 6.00 `RDCCNG.SYS` | `Services\VxD\WDMKIT` `StaticVxD` = full path; `[WINWDM]` `WdmMaxLevel` and `WdmApproximate`, their records in `ARP` (`WdmMaxLevelValue`, `WdmApproximate`), `W=` lines in `DESKTOP.VER`, `Wdm600Files`, `Wdm600Cng` |
| 98 FE, 98 SE, Me, supplement chosen | `SYSTEM\WKW120`: `WKW120.VXD`, `WKW120.SYS`, `WKW1209.SYS`, `WKD*.SYS` | `Services\VxD\WKW120` `StaticVxD`; `ARP`: `Wdm120Supplement` = 1, `Wdm600Files`, `WdmApproximate` |
| 98 SE, Me, own KMDF chosen | `DIR\KMDF\<build>`: the pair | `Control\WkWdf` (`Route`, `ActiveBuild`, `Builds\<build>`), `Services\WkWdf01000`; `ARP`: `Kmdf98Setup`, `Kmdf98Build`, `Kmdf98Created` |
| NT 4.0, Explorer | `DIR`: `WINWDM.SYS` (one of `W100` to `W120`), `NTSVC.EXE`; `DIR\HOST`: `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `WAVETEST.EXE`, `STREAM.SYS`; `DRV\WDMHOST.SYS`; with WDM 6.00 `DRV\RDCCNG.SYS`; own or Microsoft's KMDF under `DIR\KMDF` | `Services\WdmKit` (system start), `Services\WDMHOST` with the levels, the hosted drivers and the user's keys; `ARP`: `HostService`, `Wdm600Files`, `Wdm600Cng`, `KmdfOwnSetup` or `KmdfVersion` |
| NT 3.1 to 3.51, and NT 4.0 from Program Manager | `DIR`: `WINWDM.SYS`, `INFO.EXE`, `UNINST.EXE`, `HOSTCTL.EXE`, `INFCONV.EXE`, `INFCONVC.EXE`, `KIT.ID`, `KIT.VER` (`1.5` and the product name), `WDM120.ID` or `WDM600.ID` | `Services\WdmKit`; pending levels in `ARP`; on 4.0 three `ARP` display values and no `DisplayVersion`; a Program Manager group |
| 2000, WDM 1.20 or 6.00 chosen | `DRV`: `WKW120.SYS`, `WKW120L.SYS`, `WKW120U.SYS`, `WKW120A.SYS`; `DIR\HOST\HOSTCTL.EXE` | `ARP`: `Wdm120Supplement` = 2, `Wdm120Moved` = 4, and `Wdm600<name>` hashes once maintenance ran; `Control\WdmKit` |
| XP, 2003, x86 and x64, WDM 6.00 chosen | `DRV`: `WKS600L.SYS`, `WKS600U.SYS`; one stub copy per adopted service, made by HOSTCTL | `ARP`: `Wdm600Templates`, `Wdm600<name>`; `Control\WdmKit` |
| 2000, XP, 2003, own KMDF | `DIR\KMDF\<build>`, `DRV\WKWDFB.SYS` | The helper's journal, `WkWdfH`, `WkWdfBoot`, `Control\WkWdf`; `ARP`: `KmdfOwnSetup` |
| Made later by HOSTCTL | NT 3.1 to 4.0: `DRV\WDMHOST.SYS`, `DRV\STREAM.SYS`, `System32\WDMWAVE.DLL`, hosted driver files | hosted driver keys, wave and MIDI entries, adoptions |

### 2.1 What 1.6 changes

The source difference between 1.5 and 1.6 outside documents, tests and the version is `src/kernel/vxd_pnp.c` with its two headers, and the changes of tasks 7.13 and 7.17 to 7.21. The payload that changes is therefore:

- `W100.386` to `W120.386` (Windows 95);
- the programs that carry the version or changed code: `INFO.EXE`, `HOSTCTL.EXE`, `INFCONV.EXE`, `INFCONVC.EXE`, `UNINST.EXE`, and the NT 3.x wizard and uninstaller.

`WINWDM.SYS`, `WDMHOST.SYS`, the class modules, `RDCCNG.SYS`, the WKW120 supplement, the WKS600 stubs and both KMDF packages have no source change. The build is reproducible, so they are expected to have 1.5's bytes. The build check of section 8 decides it: a 1.6 whose other payload files differ from 1.5's by one byte is not built. Every step below first compares the installed file with this kit's and does nothing when they are equal, so an unchanged component is not touched, whatever uses it.

This keeps the work of 1.6 small. The methods to replace a driver on 98, Me and NT are described where they belong (6.2, 6.3, 6.6), but their code belongs to the first kit that changes such a file.

## 3. Recognising 1.5 and proving it is ours

`src/installer/upgrade-1.5.json` holds the name, size and SHA-256 of every file the five 1.5 Setups and the 1.5 wizard place. `check_upgrade.py` derives it from `releases/rdc-winwdm-1.5` and fails when the file disagrees; the build generates the NSIS and C tables from it. They name facts about our own release and no file of it is shipped again.

**Explorer Setup.** `ReadMaintenance` accepts a record when all of these hold, else it refuses as today:

1. `DisplayName` is `RDC WinWDM`, `UninstallString` is exactly `"<InstallLocation>\UNINST.EXE"`, both `REG_SZ`.
2. `DisplayVersion` is `1.6` (maintenance, as now) or `1.5` (upgrade: `$UpgradeFrom` = `1.5`).
3. For `1.5`: `InstallLocation` is `%WINDIR%\WINWDM`, the only folder 1.5 Setup uses.
4. No v1.3 NDIS 6.20 child record.

No file and no receipt is asked for as proof. On a default 98, 2000 or XP installation the folder holds only programs and the receipt. Near the end of an upgrade all programs are 1.6's, so a cut while the receipt changes would leave neither a receipt nor a file of 1.5, and Setup would refuse its own unfinished work. Same-version maintenance asks for no more than these values either.

**The NT wizard.** `KIT.ID` holds the kit's marker, and one of these holds:

- `KIT.VER` is exactly `1.5` CR LF `RDC WinWDM` (upgrade) or this kit's text (maintenance);
- `KIT.VER` is missing, empty or a beginning of this kit's text, and the staged `KIT.N16` is beside it: an upgrade that was cut while it wrote the version. It is an upgrade again.

A `KIT.ID` without either file is not enough, since a kit from before `KIT.VER` looks the same. `KIT.VER` of 1.2 to 1.4 stays refused.

**The two installers on NT 4.0** do not upgrade each other's installation: the wizard writes no `InstallLocation`, and Explorer Setup writes no `KIT.ID`. This is the present rule between them and stays, but the refusal must not advise an uninstall, because the right Setup is in the same package. The two are told apart by `KIT.ID` and `DESKTOP.VER`, and the message names the program to run:

- "RDC WinWDM was installed with nt3-4\SETUP.EXE. Run that program to upgrade it. Nothing was changed."
- "RDC WinWDM was installed with nt3-4\nt4\SETUP.EXE. Run that program to upgrade it. Nothing was changed."

Exit code 2 and a log line, and one line each in `DISK.TXT` and `install.md`.

## 4. What the upgrade keeps

An upgrade is a maintenance run (the same pages, the current level and components preselected) that also refreshes files. The user may change a level or add or remove a component in the same run. With `/S` and no other switch nothing but the kit's files, the uninstaller and the version changes:

- the WDM level and the approximate choice, in SYSTEM.INI, `Services\WDMHOST`, `Control\WdmKit` and `ARP`, with a ceiling the user set by hand;
- no component that was not installed is added, and the first-install defaults (record 0031) do not apply;
- the KMDF route. Microsoft's KMDF 1.9 or 1.11 and the files the user supplied for it are not opened for writing, and no licence page returns;
- adopted drivers and their stub copies, hosted driver keys and files, hosted driver settings, wave and MIDI entries, `Diagnostics` values, saved logs;
- the services `WdmKit` and `WDMHOST`: they are not stopped, deleted or made again. Only their image files change;
- on Windows 95 every device node and its loader values, so rdc-usb-windows and rdc-usb-function-drivers need not be run again.

## 5. The order of the work

No separate journal is kept. Every step compares before it writes and may be repeated, `DisplayVersion` (`KIT.VER` for the wizard) is written last, and until then the next run of 1.6 Setup is an upgrade again and finishes what is missing. The steps:

1. **Preflight, no write.** The record (section 3); the switches; the kit mutex, which 1.5's Setup and Uninstall also take; free space for the staged files; Info closed; `INFCONV.EXE`, `INFCONVC.EXE` and both `HOSTCTL.EXE` can be opened for writing (a running program is named and Setup stops); no queued rename or deletion (`PendingFileRenameOperations`, `WININIT.INI`) names a kit file, or Setup asks for a restart first.
2. **The uninstaller.** 1.6's `UNINST.EXE` replaces 1.5's before anything else changes. It removes every state from here on: it knows the names of 1.5, of 1.6 and of the staged and held files.
3. **Windows 95: the VxD** (6.1).
4. **The other kit files** whose bytes differ, each staged and verified first, then moved into place.
5. **The components** (6.4, 6.5), through their existing sections and receipts.
6. **The level choices**, as maintenance has them.
7. **The receipt, then the version.** `DESKTOP.VER` gets first line `1.6`; it is written as a new file with the phase and the last `W=` line carried over, then moved into place. `DisplayVersion` last, flushed. On 9x both registry trees are flushed and read back (`CheckRegistry9x`) before the version, so that a failure there holds it back, and again after it. When the flush of the version itself fails, Setup writes 1.5 back: other packages read the value. The read-back shows that the values were set. It does not show that they are on the disk, since it reads the copy in memory.
8. Staged files that nothing uses are deleted; the rest go at the next run or with the uninstaller. Setup asks for a restart when a driver file changed.

**A failure holds the version back.** The version is written only when every step and every selected component succeeded. After `SetupComponentFailed` it stays `1.5`, Setup ends with code 2, and the next run is an upgrade again.

**One writer for `UNINST.EXE`.** 1.5 writes it in place from three sections: the base, `RefreshWdmSetupTools` (2000, XP, 2003) and `KmdfInstallOwn` (NT 4.0 to 2003). A cut in one of them leaves part of a program that the "is it there" check accepts. All three use one function, which stages, compares and moves, and does nothing when the bytes are equal. A run of 1.6 Setup replaces the file whenever its bytes are not this kit's.

**Staging.** A new file is written as `<name>` with the extension `N16` in the folder of its target, flushed, and compared with the payload. A file of that name in the kit's folder whose bytes are not this kit's is deleted first.

**Moving into place on NT.** `MoveFileExA` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`, one operation. When the system answers that it does not know the parameter or the call (`ERROR_INVALID_PARAMETER`, `ERROR_NOT_SUPPORTED`), the same move without `MOVEFILE_WRITE_THROUGH`, then a flush of the file and, where it can be opened, of the volume. Record 0117 found that the flag gives nothing for a rename inside a volume, so nothing is lost. Any other failure stops Setup with the version still 1.5. The queue of the next restart is not used in 1.6.

**Moving into place on 9x.** There is no replacing move: the old file is renamed to extension `O15`, the new one to its name, and the `O15` file deleted. Only programs and receipts are moved this way.

FAT on NT gives no promise about a rename across a power cut. The step before leaves a complete staged file, so the next run finishes; NTFS keeps either file.

**The NT wizard has its own upgrade path.** On a failure, `WkInstall` deletes the files it has copied. That is right for a first installation. In an upgrade it would delete the installed driver with its service still registered. The upgrade does not enter that function's copy loop or its cleanup: it stages, moves, and on a failure deletes only the staged file at hand.

## 6. Each part

### 6.1 Windows 95: `WINWDM.386`

`StaticVxD` holds the full path of the VxD that VMM loads, and `WINWDM.386` takes the folder for its libraries from the same value (`folder()` in `src/kernel/vxd_loader.c`), with any file name. The registry value is the switch. The VxD has two fixed names, `DIR\WINWDM.386` and `DIR\WINWDMB.386`:

1. Read `StaticVxD`. It must be one of the two names, else it is refused as a collision. When that file already has the bytes wanted, nothing is done.
2. Delete a leftover file of the **other** name and write the new VxD under that name, flush it and compare it. It is not staged and renamed: nothing names the file yet, and a rename after the flush could reach the disk later than the registry value.
3. Set `StaticVxD` to that name and flush the key. This is the only commit.

Nothing the registry names is touched before step 3, so at every cut the value names a complete VxD, and it does not matter whether VMM holds the running file open. A cut at the flush leaves the old value or the new one; both files are whole.

**How the next upgrade chooses.** Always the name that `StaticVxD` does not hold: 1.5 leaves `WINWDM.386`, 1.6 writes `WINWDMB.386`, 1.7 writes `WINWDM.386` again. One case can meet a running file: a second change before the restart writes the name the system started from. When that file cannot be deleted, Setup leaves the value as it is, asks for a restart, and ends with code 2.

**The old file stays** until the next Setup that changes the VxD, or the removal. Windows can restore the registry of the last good start (`SYSTEM.DA0`), and that one names the old file.

**Every reader takes both names:** Setup, the uninstaller, `CheckRegistry9x` and the log collector. **The uninstaller** removes the value when it holds either name, then both files. rdc-usb-windows accepts any file name in the value.

Which image: `W110` stays `W110`. The four images of a kit have one size and differ in three bytes, which hold the level, so an installed file of 1.5's size is known by those bytes, and one of this kit by comparison. No hash is taken: the script needs minutes for 480 KB on a machine of that time. Another file gives no answer; then the recorded level decides, as on a first install, and the log says so. The VxD that is resident keeps running until the restart.

`PORTCLS.SYS`, `KS.SYS` and `STREAM.SYS` are loaded by name when a driver needs them, so between a replacement and the restart the resident 1.5 VxD can load a new one. They are unchanged in 1.6. A kit that changes one records its use under the previous VxD first.

`WDMWAV16.DRV` and the WinMM registration are unchanged; an installed registration is left as it is.

Safe mode is expected not to load a VxD that only the registry names, so the machine starts and Setup finds no driver running. Setup does not ask the driver for anything in an upgrade. This is checked once in the 95 leg.

### 6.2 Windows 98 and Me: the supplement and the own KMDF

**The supplement** is unchanged in 1.6. A folder with a missing or altered file is put back by the repair path as today. A swap that an earlier run left half done (`WKW120.OLD` without `WKW120`) is put back right after the preflight and before the first step that writes, as 1.5 did at the start of maintenance. A refused preflight on 98 or Me (a program in use, no space, a queued rename) stops before that repair runs; the machine is no worse, and the next run that passes the checks repairs it.

The present folder swap has a gap between its two renames where `StaticVxD` names a missing file. The first kit that changes a file of the supplement closes it as 6.1 does: a second fixed name for the folder's VxD outside the folder while the swap runs. Whether a start in that state leaves the system's own WDM running has no reading, and is one of the legs of that kit.

**The own KMDF.** `KmdfConfigure` selects the section whenever KMDF is installed, so each `/S` upgrade calls `Kmdf98Install`. In 1.5 that marks the record `pending`, extracts both files over the live pair, and on any failure calls `Kmdf98Remove`. The rules now:

1. The record is `installed`, the build ID is this kit's, and both files and all values match: return without a write.
2. Otherwise the pair is written into its folder as staged files, compared, and each moved into place. The live files are never extracted over.
3. A failure while repairing or refreshing an installed build stops with that build's files and values left as they are, and holds the version back. `Kmdf98Remove` runs after a failure only for a build that this run created.

Another pair needs the order of record 0146: the VxD first, because `WKW120.VXD` carries the hash row of one pair, then the old build out and the new one in. 1.6 ships the pair of 1.5.

### 6.3 NT 3.1 to 4.0: `WINWDM.SYS`, `WDMHOST.SYS` and what HOSTCTL placed

Unchanged in 1.6, so no driver is replaced. A missing or altered kit driver that Setup recorded is put back by the repair path that exists. A `WDMHOST.SYS`, `STREAM.SYS` or `WDMWAVE.DLL` without the kit's record is left, and named in the log when its bytes are not this kit's.

**The rule for the first kit that changes one**, with its tests in that kit:

- The system loads its system-start drivers before the Session Manager carries out `PendingFileRenameOperations`, and `WdmKit` always, `WDMHOST` after `HOSTCTL boot`, are such drivers. A queued replacement would therefore run from the second restart on, while Setup already finds equal files and reports the upgrade finished.
- The file is replaced at once with the one move of section 5, not through the queue. NT 3.1, 3.50, 3.51 and 4.0 allow it for the file of a loaded driver, and the new driver runs from the next start ([readings](../testing/upgrade-in-place-readings.md)). One restart is enough, and no cut leaves the driver missing.
- When the move is refused, the old file is renamed aside to `O15` and the new one to its name, which the same systems allow too. The queue is used only to delete a file.
- `HostService` = 1: replaced. No mark: replaced only when its bytes are exactly those of an earlier public kit. That needs the hashes of every kit from 1.5 on.

`HOSTCTL install` from an old unpacked kit puts that kit's host back. `install.md` says so.

### 6.4 The NT stubs and adopted drivers

The sections for 2000 (`Wdm2000Repair`) and XP and 2003 (`Wdm600Commit`) already compare, journal both hashes, replace in one move and recover. They refuse to change a file while a driver is adopted. In 1.6 the stubs are 1.5's bytes, so no change is due and adopted drivers go on.

A kit with other stub bytes would be refused on a machine with an adopted driver. That is not an upgrade in place, so the build check stops such a kit until the stub copies of adopted services can be refreshed, by the two-pass method the x64 own KMDF route has (`own_refresh_stubs`, which does nothing on x86 today). Nothing has to be recorded for it in 1.6: each adoption already stores the original path, the copy's name and its identity. That work belongs to the first release that changes a stub.

### 6.5 The own KMDF on NT

The helper has its upgrade: builds have a sequence number, the owner of 1.5 serves sequences 1 and 2, and equal bytes under an equal number are accepted as installed. The rule for a cut: the manifest is 1.5's byte for byte, or its sequence is higher than 1.5's and inside the range 1.5's owner serves. An equal number with other bytes is refused by the helper on every machine, so the build check stops it.

A changed package on 2000 with a FAT32 system drive is refused by the helper, whose service files need NTFS for a verified delayed rename. 1.6 does not change the package, so this refusal is not reached.

### 6.6 `RDCCNG.SYS`

Unchanged in 1.6. `Wdm600CngApply` accepts any file whose record says installed, also one of another build. The first kit that changes the file replaces it when the recorded identity is not its own, through the existing stages, and gives `placeCng` of the wizard the same rule.

### 6.7 INF Converter, Info, HOSTCTL

Plain replacement, HOSTCTL in `DIR` and in `DIR\HOST` together. The converter keeps no settings and its output folders are the user's. Info 1.6 reads a system that is half upgraded: an unknown or mixed version is shown as read. After an upgrade on 95 it talks to the resident 1.5 driver until the restart. A request that driver does not know, or a field it does not fill, is shown as "restart Windows to see this", never as an error or an empty list. HOSTCTL's register formats are unchanged; the wave, MIDI, adoption and host keys of 1.5 are read as they are.

### 6.8 Removed or renamed files

None between 1.5 and 1.6. `check_upgrade.py` compares the lists of placed files; a name that 1.6 no longer places must be in the table of files the upgrade deletes, by hash, or the check fails.

## 7. Interruption, damage, repetition, removal

| Cut after | What starts | What the next 1.6 Setup does |
|---|---|---|
| Preflight | 1.5 | the whole upgrade |
| Uninstaller replaced (9x: between its two renames there is no `UNINST.EXE`) | 1.5 | goes on; a missing `UNINST.EXE` is accepted when section 3 holds |
| 95: any point of 6.1 | the 1.5 VxD up to the commit, 1.6 after | goes on from the value |
| 98 SE, Me: any point of a KMDF repair | the installed pair, each file whole | compares again |
| Programs replaced | as before | goes on |
| Any byte of the receipt or of `KIT.VER` | as before | is an upgrade again (section 3) |
| Receipt 1.6, version 1.5 | 1.6 | writes the version |

A failure Setup sees itself is treated as a cut: it stops, leaves what is done, logs the step, and asks for Setup to be run again. It does not put 1.5 back, since every state above works and a rollback would add states that need the same proof. The one exception is the 98 folder swap, which already restores the old folder.

1.5's Setup run on a half upgraded kit sees version 1.5 and does its maintenance: it writes 1.5's programs back, and on 2000, XP and 2003, or with the own KMDF on NT, its uninstaller too. The next 1.6 run replaces them again, the uninstaller first. On 95, 1.5's uninstaller leaves `WINWDMB.386`. A first installation of 1.6 accepts a folder that holds nothing else, and its uninstaller deletes the file. 1.5's Setup refuses a finished 1.6.

**Damaged or modified 1.5.** Missing or altered programs and the 95 VxD are replaced, by the wizard also `WINWDM.SYS`; the stubs and the KMDF pairs go through their own repair. The other files of 95 and NT 4.0 (`PORTCLS.SYS`, `KS.SYS`, `STREAM.SYS`, `WINWDM.SYS`, `NTSVC.EXE`, `WDMHOST.SYS`) stay as they are found, as in maintenance under 1.5: 1.6 has the same bytes, and a first installation places them again. A receipt that still says `pending` is a 1.5 installation that never finished: 1.6 takes its existing repair path, which now accepts the first line `1.5`, as it does when the uninstall record is lost and the receipt remains. A cut after the 95 switch leaves the old driver running, so every run of an upgrade asks for the restart. A missing or foreign `StaticVxD` or `Services\WdmKit` image path is refused as a collision, as the repair path does. Unreadable records are refused.

**Repeated run.** A second run is same-version maintenance. It also compares the VxD of 6.1, which same-version maintenance does not do today.

**Removal after an upgrade** leaves nothing of either version: the 1.6 uninstaller deletes the files of both lists, `WINWDMB.386`, and the `N16` and `O15` names in the kit's folders, and the same records as today. On 95 it removes `StaticVxD` whichever of the two paths it holds.

**Exit codes** stay as they are: 0 done, 2 refused, not finished or a component failed, 3 a 98 supplement that could not be put back. A silent run that needs a restart ends with 0 as today, and `WINWDM-SETUP.LOG` in the Temp folder has a line that says so. `install.md` says both. New log lines name the versions, each file replaced or left, and the failed step.

## 8. What the build checks

`src/installer/check_upgrade.py`, in `make package` and in the release check:

1. The table is the one derived from `releases/rdc-winwdm-1.5`.
2. Each file 1.5 placed is still placed under the same name, or is in the deletion table.
3. **Every payload file equals 1.5's byte for byte**, except this fixed list: `W100.386`, `W105.386`, `W110.386`, `W120.386`, `INFO.EXE`, `HOSTCTL.EXE`, `INFCONV.EXE`, `INFCONVC.EXE`, `UNINST.EXE`, the wizard, and the texts. This covers `WINWDM.SYS`, `WDMHOST.SYS`, `WDMWAVE.DLL`, `RDCCNG.SYS`, `NTSVC.EXE`, `WDMWAV16.DRV`, the class modules, the supplement, the stubs and both KMDF packages. Another difference stops the cut until the part of section 6 for that file is written and tested.
4. It prints the list of changed files for the release record.

## 9. What cannot be upgraded in place

- v1.2, v1.3 and v1.4: refused, as today.
- On NT 4.0, a kit installed by the Program Manager wizard with Explorer Setup, and the reverse: use the installer that installed it.
- A kit whose uninstall record (`KIT.ID` and `KIT.VER` for the wizard) does not show 1.5 (section 3).

Nothing else is known. Every option 1.5 Setup offers has a row in section 10.

## 10. Tests

### 10.1 Readings before the code

Small test programs, not a kit:

1. `MoveFileEx` on NT 3.1, 3.50, 3.51 and 4.0: replace with and without `MOVEFILE_WRITE_THROUGH`, over an open target, and queued. It decides how the wizard replaces its programs (section 5).
2. Renaming and replacing the file of a loaded driver on the same systems. It decides one restart or two in 6.3.
3. Windows 95 RTM and OSR2: `StaticVxD` moved between two names, flushed, and the power cut at once. The next start must load the new VxD, and every start must load a whole one. A control without the flush shows that the cut is early enough to lose a value.

### 10.2 The upgrade

**Host, `src/qa/setup_upgrade_test.py`** (makensis on Windows, registry under HKCU and a scratch folder, as `setup_kmdf98_test.py` does): the functions of 6.1, the KMDF rules of 6.2 and section 5, stopped at every numbered point, and at every byte range of the receipt, `KIT.VER` and `UNINST.EXE`, then the invariant checked and Setup run again to the end:

- `StaticVxD` names an existing file whose bytes are one whole 1.5 or 1.6 VxD;
- no kit file is missing or partial except the named 9x rename gap of a program or receipt;
- the next run accepts the state as an upgrade, also on a default 98 installation with no receipt and no file of 1.5;
- an installed KMDF build is still there and whole after a failed refresh, with a full disk and with a cut between its two files;
- the second run ends in the same tree and registry as an uninterrupted one; a third run changes nothing;
- removal after each cut leaves neither tree nor registry entry.

Altered copies: one changed byte in each payload file in turn (the refresh runs, or the check of section 8 refuses); an unknown `WINWDM.386`; a foreign file at a staged name; a missing `UNINST.EXE`; a missing receipt; receipts `pending`, 1.4, 1.6; a lost uninstall record; a component that fails, which must leave the version at 1.5; `StaticVxD` foreign or missing; a failing copy, flush, rename and registry write.

**Host, `src/qa/install_rollback_test.c`**: the wizard's upgrade with a failure at each copy, move and write, after which every installed file is still there; the retry without `MOVEFILE_WRITE_THROUGH`; `KIT.VER` cut at every length with and without the staged file; `KIT.VER` of 1.4 refused.

**Host, policy tests**: `ReadMaintenance` with every combination of the section 3 values; the present refusals unchanged; the two messages of NT 4.0; one writer of `UNINST.EXE`.

**Info** 1.6 with 1.5's `WINWDM.386` and `WDMHOST.SYS` running.

**Emulator, each 1.5 public kit first, then 1.6 with `/S`**, restart, the read-back of files, registry and level, a driver that worked under 1.5 working again, then removal and an empty read-back:

| System | 1.5 installed with |
|---|---|
| 95 RTM, 95 OSR2 | default; WDM 6.00; with rdc-usb-windows and a device bound to `WINWDM.386` |
| 98 FE | default; WDM 1.20 |
| 98 SE, Me | default; WDM 6.00 with the own KMDF |
| NT 3.1, 3.50, 3.51 | default, with a hosted driver registered by HOSTCTL |
| NT 4.0 | default; WDM 6.00 with the own KMDF; WDM 6.00 with Microsoft's KMDF 1.9; the Program Manager wizard |
| 2000 | default; WDM 1.20 with an adopted driver; own KMDF |
| XP, 2003 x86 | default; WDM 6.00 with an adopted driver and the own KMDF |
| XP x64, 2003 x64 | default; WDM 6.00 with the own KMDF |

Cut legs, power off in the emulator at a point marked by a test build of Setup: 95 OSR2 after step 2 of 6.1 and directly after the flush of step 3; 98 SE between the two renames of the receipt; NT 3.1 between two programs; XP before the version is written. Then a start, 1.6 Setup again, a start. One interactive run each on 95 OSR2, NT 3.51 and XP for the pages, and one start of 95 OSR2 in Safe mode after an upgrade.

## 11. Text

Approved by the maintainers: "Setup 1.6 upgrades an installed v1.5 in place and keeps its settings. Run it over v1.5, then restart Windows.", "Setup could not finish the upgrade. Run Setup again to retry.", the refusals (a program in use, a restart first, free space, the two of NT 4.0, the restart on Windows 95) and the style of the log lines. The text of Info's list is in record 0170, section 13.
Also approved:

- "The upgrade is not finished, because a component could not be installed. Run Setup again to retry."
- "Setup could not refresh RDC's own KMDF for Windows 98. Run Setup again to finish the repair."
- "Setup could not verify the installed WdmKit service." and "Restart Windows to load the updated WINWDM.SYS." (the wizard)
- the way back to v1.5 in `install.md`, and the line about ports on Windows 95 in the release notes and `DISK.TXT`
