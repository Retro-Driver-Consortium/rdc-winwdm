# 0220 - RDC WinWDM as a redistributable

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** approved (maintainers), its texts too; in 1.10. The guest rows are in [the readings of 1.10](../testing/release-1.10-readings.md). They asked for it: other programs may carry RDC WinWDM and run its Setup, as they do with msi4_9x.

## 1. What 1.9 gives a program that carries it, and what is missing

Read in the source: `SETUP.EXE` at the top of the kit starts the right Setup for the Windows it runs on, puts that Setup's name in place of its own, hands the switches on unchanged, waits, and returns the exit code of that Setup, which is the one that checks the switches. That holds on 95, NT 3.1 to 4.0 and x64; it is one 32-bit x86 program.

What is missing: exit code 0 does not say whether a restart is needed; a newer kit that is there makes an older Setup refuse with 2, the same code as a failure; a Setup that cannot be started opens a box in the starter, with `/S` too (only its refusal of an unsupported Windows or a missing `nt-x64\` is silent then); nothing tells what is installed; nothing remembers that an earlier run still waits for a restart.

## 2. The call

```
SETUP.EXE /REDIST [/WDM=level] [/KMDF] [/SOUND] [/REPORT="file"]
SETUP.EXE /REDIST /STATUS [the same]
```

It is the starter that knows `/REDIST`. It reads what is installed, decides whether anything has to be done, runs the Setup of this Windows with today's `/S` and switches where it has, reads again, and answers. The Setups below it keep their switches and codes, so `/S` means what it means today. The starter sets the environment variable `RDCWINWDM_REDIST` for the Setup it runs, to the handle of the kit's mutex that this Setup inherits; only then, when the handle is that of a mutex, does that Setup accept that the kit's mutex is there already (section 7), and give three finer codes: 10 for "done, restart Windows", 5 where it stops because a program of the kit is open or Windows has to be restarted first, 4 where it would have to touch Microsoft's KMDF files; and else its usual ones. `/REDIST` has to be the first switch, and anywhere else it is refused with BAD_CALL; with it every other word is one of those above or the call is refused, `/S` too.

**What the caller asks for** is a minimum:

- `/WDM=level`: 1.00, 1.05, 1.10, 1.20 or 6.00; without it 1.00, which means "WDM drivers can be loaded".
- `/KMDF`: a framework for KMDF 1.9 and 1.11 drivers. Microsoft's 1.11 chosen through Setup on NT holds that; its 1.9 does not.
- `/SOUND`: hosted WDM sound drivers reach programs through WinMM. Only Windows 95 has a choice for it; on NT 3.1 to 4.0 Setup connects it by itself, and from 98 on it is Windows' own.

**What a level means** differs, as it does for the user (`docs/using/maximum-level.md`), and the call promises no more than this:

- 95 and NT 3.1 to 4.0: the level that RDC WinWDM is set to for the drivers it loads. A driver with a level of its own keeps it.
- 98, 98 SE and Me: Windows goes on reporting its own level; the services of the level asked for are there to import.
- 2000, XP and 2003: Windows goes on reporting its own level; what 1.20 or 6.00 needs is installed, and a driver gets it once it is adopted (`HOSTCTL wdm120 adopt SERVICE`). Adopting is the caller's own step, for its own driver.

A level is only ever raised: what is installed and higher stays, and Setup's other settings stay. Where the level asked for is not on offer, the next higher one that is on offer is taken (1.05 on Windows 98 gives 1.20). What `/KMDF` needs in WDM level on that Windows is added.

**No window that waits for anyone, at any time**, and no question about Microsoft's KMDF files: they are never installed, accepted, replaced or removed through this call. Where doing the work would do that, the answer is BLOCKED and nothing is changed: on 95, 98 and Me an earlier kit that laid Microsoft's pair, whose upgrade moves to the kit's own framework. Setup itself tells, with the test it has for that (`setup_kmdf_legacy.nsh`), before its first change; the starter goes by the same traces in the registry, so `/STATUS` says it too. As with `/S` today, a helper's console window can show for a moment, and Program Manager can show its group while the wizard makes the items; without a running Program Manager the wizard fails, and so does the call.

## 3. The answer

| Code | Name | Meaning |
|---|---|---|
| 0 | READY | what was asked for is there; done now or before |
| 1 | RESTART | the same, after a restart of Windows; also when an earlier run still waits for one |
| 2 | NOTHING_TO_INSTALL | RDC WinWDM has nothing for this Windows, or Windows itself has the WDM level asked for; nothing was installed. The caller's driver works with what Windows and its own package bring; nothing about that was checked |
| 3 | NOT_AVAILABLE | this Windows cannot be given what was asked for; nothing was changed |
| 4 | BLOCKED | what was asked for is not there, because of something that Setup leaves alone: a kit older than 1.5, a newer kit with less than what was asked for, Microsoft's KMDF files as in section 2, a kit whose installer has no KMDF to offer (the Program Manager wizard's on NT 4.0), a lower level that the user set by hand on 95 or in a driver host of their own on NT, a record that cannot be read |
| 5 | BUSY | another Setup or Uninstall runs, a program of the kit is open, or Windows has to be restarted before the work can go on; run it again afterwards |
| 6 | FAILED | Setup ran and did not get there; it can be run again |
| 7 | BAD_CALL | a wrong switch, a report file that is there already or cannot be written, a file of the package missing |
| 8 | NOT_ADMIN | on NT, the user may not install |
| 9 | NEEDED | only with `/STATUS`: a call without it would install, upgrade or raise something |

0 to 2 mean "go on"; everything else "not done". New codes would come above 9.

**When there is nothing to do.** The kit's version is this Setup's or higher and holds what was asked for: 0 or 1, and no Setup runs. Versions are compared by number, so 1.10 is newer than 1.9. They have two parts up to 1.10 and four since 1.11.0.0 (the report shows two parts for anything below 1.11.0.0; no kit such as 1.10.0.1 exists); 1.10's own starter takes a version of four parts for a record it cannot read, and answers 4 where it comes to look at the record. An older kit from 1.5 on is upgraded in place with its settings, also when it holds what was asked for: the program was tested with the version it carries. An installation of the same version that a power cut left unfinished is finished.

**NOTHING_TO_INSTALL** comes before all else: Vista and later, whatever is asked for (which KMDF is there, and whether the driver brings a newer one, is the driver's matter there); before that, no `/KMDF`, and the level asked for is not above Windows' own (98 1.00, Me 1.05, 2000 1.10, XP 1.20, 2003 1.30). A kit that is there is not touched, not even upgraded: the program does not need it.

**BAD_CALL for a missing file** is said when `SETUP.EXE` of this Windows is missing. Another file that is missing beside it is found by that Setup, and the answer is FAILED with its log.

## 4. How "restart needed" is known

A Setup that ends with a restart asked for leaves a mark that the next start of Windows takes away by itself. Every Setup writes it, also for the user's own runs and for `/S`, so a later call sees it.

- **NT 3.1 to 2003:** a volatile key, `HKLM\SOFTWARE\WINWDM-Restart`. Windows never writes it to the disk. Setup and the starter are 32-bit programs, so on x64 both reach the same key, in the 32-bit view.
- **95, 98 and Me** have no volatile keys. There the mark is a line in `WININIT.INI`'s `[rename]` section that has Windows rename the empty file `WINWDM.RSN` in the Windows folder to `WINWDM.RST` at its next start; the next mark and Uninstall delete what is left of it. Setup writes the profile cache out before, and reads the line back after it (issue 0041). The mark counts while `WININIT.INI`, read with file calls, names it by its long or short path, or names a file of the kit's folder. It lies outside the kit's folder, so it stops no upgrade.

When it is written: whenever Setup's own restart flag is set; on Windows 95 also after a first installation, whose driver is loaded at the next start; and on every system before XP when a run, the wizard's too, changed the level or the services, which what is running does not see. The Program Manager wizard writes it wherever its work needs a restart, asked for in a box or not: a replaced driver, the audio settings, and a framework step that ends with a restart. A first installation on NT 3.1 to 4.0 needs none: `HOSTCTL start` starts the driver host in the running Windows. The call that ran the Setup does not depend on the mark: it has code 10. If the mark cannot be written, the log says so, and a later call before the restart would answer 0 instead of 1; the registry or disk that refuses so small an entry has as a rule stopped Setup before. Uninstall writes the mark too where it needs a restart, and takes it away where it does not.

**What "2000" leaves open.** Two of the stubs that adopting needs on Windows 2000 want its `USBD.SYS`. Setup looks for it and warns in its log; this call does not answer for a driver that needs it.

A caller that gets 1 can go on installing its own files and ask for one restart at its end.

## 5. Report and status

`/REPORT="file"` names a file that is not there yet. It gets lines `Name=value`, CRLF, ASCII; the first is the format's number. A reader skips names it does not know; a changed meaning gets a new number.

```
Report=1
Setup=1.10
Windows=95
Result=1
Name=RESTART
Reason=
Before=1.8
Installed=1.10
Changed=1
Native=none
WDM=1.10
KMDF=none
Sound=1
Restart=1
SetupExit=10
End=1
```

`Before` and `Installed` are a version, `none` or `unknown`. `KMDF` is `none`, `rdc`, `microsoft 1.9` or `microsoft 1.11`. `WDM`, `KMDF`, `Sound` and both versions are `unknown` where the call was answered without a look at what is installed. `Native` is the level Windows itself reports, `none` on 95 and NT 3.1 to 4.0; `WDM` the level RDC WinWDM is set to (section 2 says what that means where), or `none` when it adds nothing. `SetupExit` is empty when no Setup ran. `Reason` is one short English line for a log, not for a comparison. The starter makes the file before anything else and keeps it open, so a name that cannot be used (a long one on NT 3.x's FAT, say) is BAD_CALL before any change. It writes the lines at the end; the last is `End=1`, as above. A file without it is not to be read; the exit code is what it is in any case.

`/STATUS` changes nothing, needs no administrator, and answers what a call without it would find: 0 to 5, 7 or 9. It does not look for open programs of the kit: a Setup that runs then finds them, and that call gives 5.

**The order**, first match wins: the words of the call and the report file (7); nothing to install (2), which so holds for every user and every copy of the package; the administrator (8); the two mutexes (5); what is installed (0, 1, 3, 4, 9); the run.

`SETUP.EXE` gets a manifest that asks for no elevation: from Vista on it does nothing that needs it, and Windows would otherwise ask because of its name. It switches off the system's boxes about missing disks, for the Setup it starts too.

## 6. How a caller waits and reads the code

- **A program:** `CreateProcess`, `WaitForSingleObject`, `GetExitCodeProcess`. This holds on every Windows here. NSIS `ExecWait` and Inno Setup `Exec` do that.
- **A batch file on NT:** run it directly and test `if errorlevel` from the highest code down. `start /wait` leaves `ERRORLEVEL` as it was on NT 3.x and 4.0.
- **A batch file on 95, 98 and Me:** `COMMAND.COM` does not wait for a Windows program; `start /w` waits. Whether it hands the code on is to be read in a guest; the sample reads the report file with `find`, which does not depend on it.

## 7. Two programs, the user, and removal

- Two programs that carry it at once: the second starter waits for the first, up to 10 minutes, then BUSY. The starters use a mutex of their own for that (`Global\` from 2000 on). Then the starter takes the kit's mutex, before it reads anything, and holds it until it has answered. The Setup it runs inherits the handle, so the lock stands from its first moment to its end, also when the starter is killed. So nothing changes between what was read and what is done, and the user's own Setup or Uninstall that is open gives BUSY at once, also where nothing would have to be done. From 2000 on, Setup, Uninstall and the starter also take `Global\WINWDM-Kit-Setup-All`, so that they see each other across sessions (under a name of its own: in a console session `Global\` is the same place); 1.9 did not.
- Program A carries 1.11.0.0, B a later version: whichever comes last, the later one stays.
- The user's own installation is the same installation. It is raised or upgraded by the rules above, never reset.
- **A program never removes RDC WinWDM.** There is no switch for it and no count of users. It has its own entry in Add/Remove Programs (on NT 3.x its Program Manager group), and removing it is the user's choice. Uninstall still keeps the kit while drivers are adopted, and the driver host while drivers are registered in it.

## 8. What a program carries

Files of one release, unchanged, in the same folders:

| For | Files |
|---|---|
| every case | `SETUP.EXE`, `LICENSE`, `licenses\`, `readme.txt` |
| Windows 95 | `95\` |
| 98, 98 SE, Me | `98-me\` |
| NT 3.1 to 4.0 | `nt3-4\` with all its folders |
| 2000, XP and 2003 x86 | `nt-x86\` |
| XP and 2003 x64 | `nt-x64\` |

`tools\`, `sdk\` and `SHA256SUMS` can be left out. On a Windows whose folder is not carried the answer is BAD_CALL with the folder's name, unless it is NOTHING_TO_INSTALL.

**What the licence texts ask.** This lists their words; it is no legal advice. The GNU GPL version 2 (`LICENSE`), section 1: copies carry the copyright notice and the disclaimer, keep the notices that refer to the licence, and the recipient gets a copy of the licence. Section 3: with object code goes the complete corresponding source, or a written offer valid for at least three years to give it, or, for noncommercial distribution, the offer one received; giving access to copy the source from the same place as the object code counts as distributing it. Section 2 says that mere aggregation of another work on the same medium does not bring that work under the licence. The notices in `licenses\` ask that their texts go with copies. The source of a release is this repository at that release's tag.

## 9. In the code

`src/gui/setup_redist.h` holds the decisions as plain functions over what was read: the parse, the level to ask for, whether anything has to be done, the switches of the child, the code. `setup_launcher.c` reads the registry, `SYSTEM.INI`, `DESKTOP.VER`, `KIT.ID`, `KIT.VER`, `KIT.NEW` and `WININIT.INI`, starts the child and writes the report. On NT 4.0 a kit that the Program Manager wizard installed is maintained by that wizard, so the starter runs it there. The mark is one function in `desktop.nsi` and one in `install.c`.

A kit that was removed while Windows still has to delete its files is not installed again before that restart: BUSY. The mark says so, and also Windows' own queue of files, for the uninstaller of 1.9 writes no mark.

**What counts as held.** The level is what a driver is told, not what Setup wrote: the opt-in's level, and a ceiling only where it is lower; on NT also the driver host's `WdmLevel` and `IgnoreLevels`; on 98, Me and 2000 the services count only while `WdmApproximate` is on. A framework is held when it is installed and chosen (`Route`, or `PendingRoute` for the next start), and Microsoft's 1.11 on NT 3.x and 4.0 only at WDM 6.00, which it needs there. A kit on NT 3.1 to 4.0 without its driver host, the service or the file it names, is not finished, and neither is one whose driver is not registered or not there: `WINWDM.386`, `WKW120.VXD`, `WINWDM.SYS`, the stubs of 2000, XP and 2003 x86. Other files of the kit are not looked at. A `PendingRoute`, which `HOSTCTL` can write too, is a restart that is outstanding. Setup writes `WdmMaxLevel` and `WdmApproximate` alone, and on Windows 95 not over a value of these that the user wrote: where such a setting or another one of the host keeps the level down, the host was not made by Setup, or its service is disabled, nothing is run and the answer is BLOCKED. One thing the starter cannot see: on a kernel of NT 3.x that the driver host does not know, the host itself can report less than its settings say, and its log tells.

An installation that is not finished (the receipt says `pending`, `KIT.NEW` is there, or a record without the version) needs a run, whatever else it holds. A record that names no version Setup knows, or a kit folder with neither record nor receipt but with files, is left to the Setup, whose refusal is BLOCKED if nothing of it can be read, else FAILED.

After the child the starter reads everything again: 0 or 1 needs exit code 0 or 10 and what was asked for actually there; where the Setup ended well and it is not there, the answer is BUSY while a restart is outstanding (the framework's step can need one and then a second run), else BLOCKED: the user's own setting was kept. Code 4 is BLOCKED, 5 BUSY, anything else FAILED. A restart that is outstanding gives 1 only where nothing more than that restart is needed.

## 10. Tests

- `src/qa/setup_redist_test.c`: every system by every request by every installed state, against the rules of sections 2 and 3 written a second time as statements (never lowered, nothing run where nothing is needed, no Setup switch about Microsoft's files, code 0 to 2 only with the request held); the parse; the report; the version order 1.9, 1.10.
- The mark: `setup_rename_queue_test.py`'s file and cache model; the wizard's in `install_rollback_test.c`.
- `src/qa/setup_redist_run_test.py`: a test build of the starter on a build host, which gets the version of Windows, its folder and the registry's place from the test, against a stand-in Setup: what it reads, the switches, waiting, two starters at once, the codes, the report.

## 11. Guest rows this needs

With a request that needs the kit (no switch on 95 and NT 3.1 to 4.0; `/WDM=6.00` on 98 FE, 98 SE, Me, 2000, XP and 2003 x86, `/KMDF` on XP or 2003 x64), on each of 95 OSR2, 98 FE, 98 SE, Me, NT 3.1, 3.50, 3.51, 4.0, 2000, XP, 2003 x86 and one x64: (a) on a clean system, the code and the report, restart if 1, again: 0; (b) over 1.9 with settings, and over the same version: settings kept, 0 or 1. On 95, NT 4.0 and 98 SE also: (c) `/WDM=6.00 /KMDF` over a lower level; (d) a second call before the restart: 1; (e) `/STATUS` changes nothing; (f) the sample batch file and the C sample. On 95 and NT 3.51: (g) the user's Setup window open: 5. Without a switch on 98 SE, 2000 and XP, clean and over 1.9, and on Vista, 7 or 10: (h) 2, nothing changed. NT 4.0 with the wizard's kit: (b), and `/KMDF`: 4. 98 SE with a 1.6 kit on Microsoft's files: 4, nothing changed.

## 12. Decided, and open

Decided (maintainers):

1. The switch names, the codes and the report's names are as above. They stay once they are published.
2. NOTHING_TO_INSTALL is the answer on 98 and later when nothing above Windows' own level is asked for: such a program installs nothing there.
3. An older kit is upgraded even if it already holds what was asked for.
4. The next higher level is taken where the asked one is not on offer.

5. The wording of the reasons and of the guide page is approved.
