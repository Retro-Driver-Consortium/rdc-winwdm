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

`src/installer/upgrade-1.5.json` holds the name, size and SHA-256 of every file the five 1.5 Setups and the 1.5 wizard place. `check_upgrade.py` derives it from `releases/rdc-winwdm-1.5` and fails when the file disagrees; the build generates the comparison of section 8 from it. They name facts about our own release and no file of it is shipped again.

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

### 3.1 What 1.7 accepts

1.7 Setup accepts 1.5 and 1.6 by the same rules. Its own version is `KIT_VERSION` in `src/installer/kit_version.nsh` and nowhere else; the earlier kits are `KitEarlier` in the same file and `previousStamps` in `src/gui/install.c`. `check_upgrade.py` fails when either list differs from its own (`RELEASES`), each of which has a table of released files: `upgrade-1.5.json` and `upgrade-1.6.json`, derived from the kits in `releases/`. A later release joins the three lists and gains its table.

- **The version decides, the files do not.** `$UpgradeFrom` is the version the record shows. As in section 3 no file is asked for as proof, so a kit whose upgrade was cut stays acceptable. The tables hold the build to the released files and the tests to the released images.
- **An upgrade from 1.5 to 1.6 that never finished** has the version 1.5, a receipt of either version and files of both. It is an upgrade from 1.5.
- **The same version is maintenance**, not an upgrade: every file is compared, and none is written that is equal. (Explorer Setup makes its Start menu items again.)
- **Any other version is refused** before Setup changes the kit or the registry (it writes its log): 1.2 to 1.4, a later kit, and a version nobody released.
- **Windows 95.** The four VxDs of 1.6 have a size and three level bytes of their own, held beside those of 1.5 (section 6.1). A 1.6 that came from 1.5 runs from `WINWDMB.386`; the other name is then the free one.
- **Driver files.** 1.7 changes some, so Setup has the parts of section 6 for them (`RefreshKitDrivers`, and `refreshKit` in the wizard). Each file is compared first, and one that is equal is not touched. On NT 4.0 they are `WINWDM.SYS` at the installed image's level, `NTSVC.EXE`, and in `HOST` `WDMHOST.SYS`, `STREAM.SYS`, `WAVETEST.EXE` and `WDMWAVE.DLL` (the copy in `System32` is HOSTCTL's: `HOSTCTL wave install` puts the new one there, and until then the earlier one goes on working); the wizard has `WINWDM.SYS`. Each is moved into place whole by the one move of section 5. The supplement of 98 and Me has its own refresh (record 0179).
- **Windows 95's class drivers** (`PORTCLS.SYS`, `STREAM.SYS`, `KS.SYS`) are not renamed: a cut between the two renames would leave the registered VxD without one. Setup stages the new file and has Windows swap it at its next start (`WININIT.INI`, `[rename]`), which it does before the VxD loads. Until then the running VxD keeps the class drivers it came with, and the old file is there and whole. Setup reads the line back, since NSIS does not report one it could not write; a lost one holds the version back. A class driver that is missing is placed at once, so a load later in that run of Windows can give the VxD of 1.5 or 1.6 that is still running this kit's file. `PORTCLS.SYS` then needs `_except_handler3`, which both of those VxDs give where they could make their exception segment (record 0185); where they could not, they refuse the file, and the driver that needs it does not load until the restart. They go after the VxD. At every cut the earlier class drivers then run under the new VxD, so a `WINWDM.386` keeps every export the class drivers of 1.5 and 1.6 import; the three import only `ntoskrnl.exe` and `HAL.dll`, not one another. The uninstaller takes the lines out before it deletes the files.
- **The copies in the system's `DRIVERS` folder** (`WDMHOST.SYS`, and the `STREAM.SYS` that HOSTCTL puts there). Explorer Setup on NT 4.0 replaces one that is the file the kit has in `HOST`, since HOSTCTL took it from there, or this kit's own, or a released kit's by its size and SHA-256, and `WDMHOST.SYS` also when `HostService` marks the service as Setup's and the service still names that file. It does so before it replaces the copy in `HOST`, which is the proof. The wizard keeps no such copy, so it knows the file by the size and SHA-256 of the released ones: 1.5 and 1.6 have the same, 1.7 has another `WDMHOST.SYS`. Any other file stays and is named in the log; one that cannot be read stops the upgrade. The staged names there are `RDCWDMH.N16` and `RDCSTRM.N16`, since the folder is not the kit's; whose a file under them is, section 6.3 says ("The names in `DRIVERS`").
- **The same version again** repairs in both Setups: a missing or altered program or driver file of the kit is put back.
- **Limits taken.** A file that is the same in `HOST` and in the system's folder is the kit's, whoever wrote it there: `HOST` is the kit's own folder. `HostService` is read by the uninstaller as before. Only an upgrade reads what is queued for the next start; the same version again does not, so a deletion somebody else queued still happens. Setup answers a run cut at any point and one fault at a time, not two faults together; a disk that cannot read the installed `STREAM.SYS` leaves that file with a line in the log (wizard); a lost `ARP` key on Windows 95 with WDM 6.00, or on NT 4.0 a lost record together with a lost `WDMHOST` service and file, needs the kit removed and installed again; a `WININIT.INI` that cannot be written keeps the uninstaller from taking back a class driver queued for the next start.
- **A part that changes another file** gives Setup its replacement first, then names it in `check_upgrade.py`. The hooks are `RefreshKitDrivers` (Explorer Setup, every upgrade and maintenance run: `RefreshDriver` for a file in the kit's folder, `RefreshSystemDriver` for one in `DRIVERS`, `QueueDriver` for one the Windows 95 VxD loads) and `refreshKit` (the wizard: `files` and `systemFiles`). `RDCCNG.SYS` has a receipt of its own: a file the receipt names from another kit is taken back and this kit's is placed (`Wdm600CngApply`, `placeCng`); a cut between the two leaves none until the next run, which places it, and no supported driver uses it (record 0116). The wizard flushes the staged file and the receipt before the move; over an installed kit a file with a released kit's bytes, or this kit's, whose receipt is lost or torn is the kit's. A `WDMHOST.SYS` or `STREAM.SYS` that is gone from `DRIVERS` is put back when a staged copy of the kit's is still there, `WDMHOST.SYS` also when the service still names it. A `STREAM.SYS` lost together with its staged copy is not put back: nothing tells it from one that was never there. `HOSTCTL install` lays it again with a driver that needs it. `WDMWAVE.DLL` and `WDMWAV16.DRV` go with the WinMM registration: the kit folder's copies are replaced as programs are, `HOSTCTL wave install` takes the new `WDMWAVE.DLL`, and `/Winmm95Test` puts the new `WDMWAV16.DRV` in the place of an earlier kit's that is on (record 0049).
- **The restart.** Every run of an upgrade asks for it, on Windows 98 and Me when the supplement is installed, since a run that goes on after a cut can find every file in place and the earlier drivers still running. A Setup stopped after it wrote the version and before its last page does not ask again, and neither does a repair of the same version on 98 or Me that was cut after it replaced a damaged supplement.
- **A kit that changes a program only** replaces the programs and the uninstaller; every driver file is equal to the released one and stays as it is. A kit that changes a driver file needs section 6's part for that file, and `check_upgrade.py` stops the build until its name is allowed there.

## 4. What the upgrade keeps

An upgrade is a maintenance run (the same pages, the current level and components preselected) that also refreshes files. The user may change a level or add or remove a component in the same run. With `/S` and no other switch nothing but the kit's files, the uninstaller, the version and, on NT, the start values of `WDMHOST` below changes, except over an earlier kit's Microsoft KMDF pair on Windows 95, 98 and Me (the KMDF entry):

- the WDM level and the approximate choice, in SYSTEM.INI, `Services\WDMHOST`, `Control\WdmKit` and `ARP`, with a ceiling the user set by hand;
- no component that was not installed is added, and the first-install defaults (record 0031) do not apply;
- the KMDF route. Microsoft's KMDF 1.9 or 1.11 and the files the user supplied for it are not opened for writing, and no licence page returns. On Windows 95, 98 and Me an earlier kit's Microsoft pair is not kept (record 0180): over an active one, a run that names no route selects the kit's own framework, which on 98 and Me raises a lower level to 6.00. What is retired and what `/KMDF=none` does is in record 0180, section 3.3;
- adopted drivers and their stub copies, hosted driver keys and files, hosted driver settings, wave and MIDI entries, `Diagnostics` values, saved logs;
- the services `WdmKit` and `WDMHOST`: they are not stopped, deleted or made again. Their image files change, and `WDMHOST` also takes the `Start`, `Group` and `Tag` that `HOSTCTL early auto` gives it (record 0190);
- on Windows 95 every device node and its loader values, so rdc-usb-windows and rdc-usb-function-drivers need not be run again.

## 5. The order of the work

No separate journal is kept. Every step compares before it writes and may be repeated, `DisplayVersion` (`KIT.VER` for the wizard) is written last, and until then the next run of 1.6 Setup is an upgrade again and finishes what is missing. The steps:

1. **Preflight, no write.** The record (section 3); the switches; the kit mutex, which 1.5's Setup and Uninstall also take; free space for the staged files; Info closed; `INFCONV.EXE`, `INFCONVC.EXE` and both `HOSTCTL.EXE` can be opened for writing (a running program is named and Setup stops); no queued rename or deletion (`PendingFileRenameOperations`, `WININIT.INI`) names a kit file, or Setup asks for a restart first.
2. **The uninstaller.** 1.6's `UNINST.EXE` replaces 1.5's before anything else changes (on 98 and Me only `Recover98Supplement` comes before it: it settles a supplement swap that an earlier run left unfinished, on the installed or the refreshed set; record 0179). It removes every state from here on: it knows the names of 1.5, of 1.6 and of the staged and held files.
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

**Flushing on 9x.** `FlushFileBuffers` puts on the disk what its own handle has written, neither the folder entry nor the data another handle left in the cache (read on 98 Second Edition with power cuts). On 95, 98 and Me `FlushSetupPath` therefore writes the whole file again, the same bytes in place, through its handle before the flush. A volume's handle is flushed only. Power cuts of 1.11.0.0 agree ([readings](../testing/release-1.11.0.0-readings.md)): a file that is created, written and flushed under its final name is there when the registry names it, its new folder too, and a renamed folder is not until Windows is idle. A rename alone is therefore never relied on: after a cut in the 98-family refresh the value names the old folder's whole VxD.

FAT on NT gives no promise about a rename across a power cut. The step before leaves a complete staged file, so the next run finishes; NTFS keeps either file.

**A first installation by the wizard** writes `KIT.NEW` before its first file, so before `KIT.ID`, and deletes it after the service, the group and the uninstall entry. The same version again, with that file there or without the service, makes what is missing. A first installation cut while its files were still copied has no `KIT.ID`: the next run knows it by the text in `KIT.NEW` and begins again (issue [0039](../issues/0039-nt3-unfinished-first-install-not-recognised.md)).

**The NT wizard has its own upgrade path.** On a failure, `WkInstall` deletes the files it has copied. That is right for a first installation. In an upgrade it would delete the installed driver with its service still registered. The upgrade does not enter that function's copy loop or its cleanup: it stages, moves, and on a failure deletes only the staged file at hand.

**The SYSTEM hive on NT 3.1 to 4.0.** Every install, upgrade and removal there flushes the hive (`RegFlushKey`) and then the volume Windows is on after each step that adds to HKLM\SYSTEM: the driver's service, the driver host's, the KMDF framework's values (by WKWDFX itself, after each), the early start, the levels, and files kept for the next start. The OS loader reads the NTFS volume without its log, and a hive that grew has its new length on the disk only with the file record, which NTFS writes some five seconds later when left to itself; SYSTEM and SYSTEM.ALT grow together, so a power cut in between leaves Windows without a start. Any program that adds to the hive opens that gap. `RegFlushKey` alone opens it earlier and so makes it longer; the volume's flush after it narrows it to the time the commit itself takes ([kmdf-nt3-own-route.md](../testing/kmdf-nt3-own-route.md), "The SYSTEM hive after a power cut"). What is left is the moment between the two flushes. A volume that cannot be flushed is logged and fails nothing. HOSTCTL commits at the end of its run and after it makes a service (`src/include/wkhiveflush.h`); WDMHOST does not flush the volume.

**Info's Load SYS and Unload SYS.** `src/gui/vendor.c` makes and deletes a demand-start service for a driver the user picks. It commits (`WkCommitSystemHive`: the SYSTEM hive, then the SOFTWARE hive, each flushed and then the volume) after a new service and its mark are written and before the driver is started, and again, on every path after it has opened the service manager, once it has closed the handles it got and before it answers. The second one covers a start that failed and Unload SYS, and runs whether or not this call changed anything, so that it also tries to put on the disk what an earlier run left unwritten. Of each commit, a failure to open or flush a hive, or to flush the volume after it, counts; the result of the volume flush before the hives is not looked at (record [0197](0197-install-and-uninstall-drivers.md)). When the commit before the start fails, the driver is not started, Load SYS asks for the new service to be deleted without looking at the answer, and reports that failure. The last commit's failure is reported only when nothing failed before it. It can then be the only error after a driver was started, a service was deleted, or there was nothing to delete, and what it means is only that the registry may not be on the disk; Info still shows its general message that the driver could not be loaded or unloaded, with the error. Windows can delay a service's deletion while another program holds it open. Without the last commit a power cut soon after Load SYS could lose the service or leave it without its mark.

**A volume flush before the hive as well.** A commit is itself a moment at which a cut can leave SYSTEM and SYSTEM.ALT unusable: with the flush after the hive, finer cuts still found 2 of 379 disks so ([kmdf-nt3-own-route.md](../testing/kmdf-nt3-own-route.md)). `WkRegFlushKey` and `WkCommitSystemHive` therefore flush the volume before `RegFlushKey` too, so that a length the hive's files already have is on the disk before their contents are written. That is meant to make the moment smaller; it is not proven to close it, and it cannot put on the disk a length given later. It holds for every caller of the two, not for Setup's own `settleSystemHive`.

Tests: `src/qa/vendor_commit_test.py` runs `vendor.c` over a fake service manager, registry and volume and reads the order of the writes and flushes; copies without either commit or without the earlier flush fail it. In a guest: power cuts right after Load SYS of a new driver and right after `HOSTCTL` run by hand, power cuts after Unload SYS too, NT 3.1, 3.51 and 4.0 on NTFS (3.50 and FAT as extra readings), with the released 1.7 kit as the control, and on NT 3.1 cuts during the load, after each of which Windows must start. What was read, and what a cut can still do after `HOSTCTL install`, at the driver host's first start, is in [vendor-commit-readings.md](../testing/vendor-commit-readings.md).

## 6. Each part

### 6.1 Windows 95: `WINWDM.386`

`StaticVxD` holds the full path of the VxD that VMM loads, and `WINWDM.386` takes the folder for its libraries from the same value (`folder()` in `src/kernel/vxd_loader.c`), with any file name. The registry value is the switch. The VxD has two fixed names, `DIR\WINWDM.386` and `DIR\WINWDMB.386`:

1. Read `StaticVxD`. It must be one of the two names, else it is refused as a collision. When that file already has the bytes wanted, nothing is done.
2. Write the new VxD as `.N16` beside the **other** name, flush it and compare it. A leftover file of that name loses it first and is then deleted; the new one takes it. Each rename is followed by a lock on the drive, which has Windows write it (record 0179, section 3.4), so it is on the disk before the registry value. Where Windows refuses the lock, the log says so and Setup goes on: a cut then can leave the value on a name that is not there yet, which costs a message and a key at the next start, and Setup is run again. (Up to 1.10 the file was written under the name itself. The registry of the last start can hold that name, when Setup changes the VxD twice before a restart or installs after an uninstall, and a cut would leave it a part of a file.)
3. Set `StaticVxD` to that name and flush the key. This is the only commit.

Nothing the registry names is touched before step 3, so at every cut the value names a complete VxD, and it does not matter whether VMM holds the running file open. A cut at the flush leaves the old value or the new one; both files are whole.

**How the next upgrade chooses.** Always the name that `StaticVxD` does not hold: 1.5 leaves `WINWDM.386`, 1.6 writes `WINWDMB.386`, 1.7 writes `WINWDM.386` again. One case can meet a running file: a second change before the restart writes the name the system started from. When that file cannot be deleted, Setup leaves the value as it is, asks for a restart, and ends with code 2. A cut in Uninstall leaves the kit's record without the value. Setup then takes `WINWDM.386` for the name in use: where that is this kit's file it registers it, else it writes the other (issue [0048](../issues/0048-95-setup-refuses-after-a-cut-in-uninstall.md)).

**The old file stays** until the next Setup that changes the VxD, or the removal. Windows can restore the registry of the last good start (`SYSTEM.DA0`), and that one names the old file.

**Every reader takes both names:** Setup, the uninstaller, `CheckRegistry9x` and the log collector. **The uninstaller** removes the value when it holds either name, then both files. rdc-usb-windows accepts any file name in the value.

Which image: `W110` stays `W110`. The four images of a kit have one size and differ in three bytes, which hold the level, so an installed file of 1.5's size is known by those bytes, and one of this kit by comparison. No hash is taken: the script needs minutes for 480 KB on a machine of that time. Another file gives no answer; then the recorded level decides, as on a first install, and the log says so. The VxD that is resident keeps running until the restart.

`PORTCLS.SYS`, `KS.SYS` and `STREAM.SYS` are loaded by name when a driver needs them, so between a replacement and the restart the resident 1.5 VxD can load a new one. They are unchanged in 1.6. A kit that changes one records its use under the previous VxD first.

The kit's copy of `WDMWAV16.DRV` is replaced; Setup also puts it in the system's folder in place of the earlier kit's and turns it on, unless the user turned it off or another product's file is there (record 0049).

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
- The file is replaced at once with the one move of section 5, not through the queue. NT 3.1, 3.50, 3.51 and 4.0 allow it for the file of a loaded driver, and the new driver runs from the next start ([readings](../testing/upgrade-in-place-readings.md)). One restart is enough. NTFS keeps the driver at every cut; on FAT a cut move can lose the name, and the next run puts the file back (section 3.1). That needs a Windows that starts: where `WDMHOST` has `Start` 0 and Windows starts from a USB disk through it (record 0190, section 5), a cut in this move on FAT can leave a system that does not start. No released rdc-usb-windows sets that up. NT finds the file of a boot driver by a path from the Windows folder alone: such a service has the `ImagePath` `System32\drivers\WDMHOST.SYS`, and with HOSTCTL's `\SystemRoot\System32\drivers\WDMHOST.SYS` the start ends in STOP 0x7B (record 0190, section 9). So with `Start` 0 and that path both Setups first write the new host whole as `DRIVERS\RDCWDMH.SYS`, flush it, and name it in the service's `ImagePath` as `System32\drivers\RDCWDMH.SYS`, flushed; then they replace `WDMHOST.SYS`, give the service its own name back, flushed, and delete the copy. At every cut `ImagePath` names a whole file that is on the disk. A run after a cut takes that name for the kit's own and finishes; it writes the name again and flushes it before the copy goes, since an earlier flush may have failed. A run that finds the service on the copy leaves the file: Windows may have started from it, and until the next start is taken over Last Known Good names it. The next Setup or Uninstall deletes it. A limit: one that runs before that next start, against the restart Setup asked for, deletes it too early for a Last Known Good chosen then; the normal start works. `HOSTCTL early` takes the copy for the kit's own host too and reads its marker there; `HOSTCTL host unregister` leaves it to Setup and Uninstall. A limit: `HOSTCTL install` replaces `WDMHOST.SYS` by one move, without the copy, so on FAT a power cut in it can leave a Windows that starts through `WDMHOST` unable to start; there the kit's Setup is the way to replace the host. The file and the folder it is in are on the disk before the name changes; when the volume cannot be flushed, Setup stops there. A service that names the file by another path than HOSTCTL's, or by none, is replaced without the copy: no kit makes one. So is one with `Start` 0 and HOSTCTL's path, since Windows did not start through it. No path of a service with `Start` 0 is ever changed to HOSTCTL's. Everywhere else both Setups take the two paths for the same file. With another `Start` nothing changes: Windows starts without the host, and the next run puts the file back. From the look at `Start` to the end of the replacement both Setups hold the mutex of record 0190, section 5, so that no program that holds it too turns USB boot on in between. When the mutex, `Start` or `ImagePath` cannot be had, Setup stops before the file is touched. One limit is taken: only the current control set is written. Between a cut that lost the name and the next run of Setup, the Last Known Good control set can still name the lost file with `Start` 0; Windows started normally uses the copy.
- When the move is refused, Setup stops with the earlier version kept, and the next run tries again. The queue is not used. Of a `WDMHOST` with `Start` 0 the service then still names the second copy, so the next start runs the new host beside the earlier kit, a state every cut of an upgrade can leave (section 7); the next run finishes it.
- Which file in the system's folder is the kit's: section 3.1.

**The names in `DRIVERS`.** Setup takes three names beside the two drivers: `RDCWDMH.N16` and `RDCSTRM.N16`, the staged files, and `RDCWDMH.SYS`, the second copy. The kits up to 1.7 deleted and wrote over whatever had them. The folder is the system's, so a name there proves nothing. Both Setups and both uninstallers now go by the content:

- **The kit's** is a file that is this kit's own, the installed kit's (its copy in `HOST`, or for the wizard the receipt of that copy), or one with the size and SHA-256 of a released kit's. The released ones are listed in `src/gui/install.c` and `src/installer/setup_upgrade.nsh`, and `check_upgrade.py` holds both to the files in `releases/`. Only such a file is deleted or written over.
- **Any other file stays**, also one that cannot be read. Where Setup needs the name, which is when it is about to replace the driver, and for `RDCWDMH.SYS` when `WDMHOST` has `Start` 0 and the path above, it stops before it has changed anything: exit code 2, the text of an upgrade or repair that did not finish, and a line in the log with the name. Where it does not need the name, it goes on. The uninstallers leave the file and go on. The look before the first change and the replacement itself ask by the same rule whether the driver is Setup's to put in place: another program's driver, or one that is not there and that nothing of the kit's names, needs no name. The repair of a cut installation by Explorer Setup refreshes no driver: it looks at `RDCWDMH.N16` alone, and only when it is to put back a missing `WDMHOST.SYS`.
- **No part of a file has one of the names.** Setup makes each file in the kit's own folder (the wizard as `HOSTCTL.N16`, Explorer Setup as `HOST\WDMHOST.N16`), flushes it, compares it, and moves it to its name in `DRIVERS` with a move that replaces nothing. So a cut leaves nothing in `DRIVERS` that the next run or the uninstaller does not know. Under its name in `DRIVERS` a stage is only flushed, compared and moved, never written: when one of these fails, Setup stops and the whole stage stays for the next run. The move over the driver is the one from `RDCWDMH.N16` or `RDCSTRM.N16`, within `DRIVERS`, as before.
- **A driver that a cut move lost** goes back from its staged copy before a new one is made, also when the copy is another release's. At no time is the disk without both. A repair by Explorer Setup that fails later takes back a `WDMHOST.SYS` that this run made, not one that came from a staged copy that was there. An unknown or partial staged file is no proof that a driver was lost. Not read in a guest: the undoing of a failed repair on NT 4.0 with `WDMHOST.SYS` missing and its staged copy there (host tests only).
- The uninstallers look at the three names while the copies and receipts in `HOST` are still there, and delete at once. None is queued for the next start, when another program's file could have the name: one that Explorer Setup's uninstaller finds in use stays, and the wizard's stops for a retry.

Limits. A kit up to 1.7 wrote these files directly under their names, so a power cut in the middle of that write can have left a part of one. It cannot be told from another program's file: it stays, and an upgrade that needs the name stops until the file is deleted or the Setup that left it has been run again. An upgrade by a wizard built without the `HOST` folder (`WK_DRIVER_SETUP_ON` 0) leaves nothing by which its uninstaller knows a staged or second copy of a kit that is not in its list; that file stays. On FAT both Setups count on Windows' own check of the disk after a power cut, as for the moves into `HOST`.

`HOSTCTL install` from an old unpacked kit puts that kit's host back. `install.md` says so.

### 6.4 The NT stubs and adopted drivers

The sections for 2000 (`Wdm2000Repair`) and XP and 2003 (`Wdm600Commit`) already compare, journal both hashes, replace in one move and recover. They refuse to change a file while a driver is adopted. In 1.6 the stubs are 1.5's bytes, so no change is due and adopted drivers go on. On 2000 `WKW120.SYS` alone may change with a driver adopted: adoption copies the stubs `WKW120L.SYS`, `WKW120U.SYS` and `WKW120A.SYS`, not that file, and the copies find it by name at the next start. Such a kit keeps the names and forms the earlier stubs use.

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

1. Each table is the one derived from its release in `releases/`, and Setup and the wizard accept exactly the kits that have one (section 3.1). The points below hold for every one of them.
2. Each file 1.5 placed is still placed under the same name, or is in the deletion table.
3. **Every payload file equals the released one byte for byte**, except the driver files section 3.1 names and this fixed list: `W100.386`, `W105.386`, `W110.386`, `W120.386`, `INFO.EXE`, `HOSTCTL.EXE`, `INFCONV.EXE`, `INFCONVC.EXE`, `UNINST.EXE`, the wizard, and the texts. This covers `WINWDM.SYS`, `WDMHOST.SYS`, `WDMWAVE.DLL`, `RDCCNG.SYS`, `NTSVC.EXE`, `WDMWAV16.DRV`, the class modules, the supplement, the stubs and both KMDF packages. Another difference stops the cut until the part of section 6 for that file is written and tested.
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
- removal after each cut leaves neither tree nor registry entry (run for the wizard; for Explorer Setup the names its uninstaller removes are checked in the source, and a guest leg removes).

The Explorer harness runs the functions of the upgrade on this host's NT: it writes the `[rename]` line of Windows 9x itself, and the repair of a receipt without a record and the preflight of the 9x queue are checked in the source and read in guests.

Altered copies: one changed byte in each payload file in turn (the refresh runs, or the check of section 8 refuses); an unknown `WINWDM.386`; a foreign file at a staged name; a missing `UNINST.EXE`; a missing receipt; receipts `pending`, 1.4, 1.6; a lost uninstall record; a component that fails, which must leave the version at 1.5; `StaticVxD` foreign (refused) or missing (written again); a failing copy, flush, rename and registry write.

**Host, `src/qa/install_rollback_test.c`**: the wizard's upgrade with a failure at each copy, move and write, after which every installed file is still there; the retry without `MOVEFILE_WRITE_THROUGH`; `KIT.VER` cut at every length with and without the staged file; `KIT.VER` of 1.4 refused.

**The names in `DRIVERS`** (section 6.3), in both of these: another program's file, an empty one and a part of the kit's own under each of the three names, where Setup needs the name (nothing is changed) and where it does not (the file is left), and at removal; the kit's own of this and of the released kits removed; each file that goes into `DRIVERS` failing or cut before it has its name; a lost driver put back before a new one is made. Altered copies: any file taken for the kit's, the names looked at too late, a file made under its name in `DRIVERS`, the staged copy of a lost driver deleted first; for the wizard (`src/qa/kmdfnt3_wizard_test.py`) also each place that deletes by name.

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

Approved by the maintainers: "Setup 1.6 upgrades an installed v1.5 in place and keeps its settings. Run it over v1.5, then restart Windows.", "Setup could not finish the upgrade. Run Setup again to retry.", on Windows 95, where a stream of the earlier sound driver is still open, "Setup could not finish the upgrade. Close all programs that play sound, then run Setup again.", the refusals (a program in use, a restart first, free space, the two of NT 4.0, the restart on Windows 95) and the style of the log lines. The text of Info's list is in record 0170, section 13.

The sound text is shown where a presentation of the earlier sound driver stays after its helper ran, which is what an open stream causes. Setup cannot tell two rare other causes from it: a registry error while the presentation is removed, and a removal that takes more than the two seconds Setup waits.
Also approved:

- "The upgrade is not finished, because a component could not be installed. Run Setup again to retry."
- "Setup could not refresh RDC's own KMDF for Windows 98. Run Setup again to finish the repair."
- "Setup could not verify the installed WdmKit service." and "Restart Windows to load the updated WINWDM.SYS." (the wizard)
- the way back to v1.5 in `install.md`, and the line about ports on Windows 95 in the release notes and `DISK.TXT`
