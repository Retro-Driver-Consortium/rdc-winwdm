# User-visible wording approvals

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Approval.** All draft wording was approved by the maintainers before the v1.3 release, and the draft markers were removed from the user pages, the issue pages and `README.md`. The installer and source strings of the released kit keep their markers until the next release. The excerpts and markers recorded below are the wording as it stood before the markers were removed.

This register records wording marked for approval. Wording approval is recorded in roadmap question 566. Approval applies to the inventoried wording. The excerpts and source references below record the wording and its original markers.

**How the list was made.** Every tracked text file was searched for "draft" in any case, for "for the maintainers" and for "wording"; each hit was followed to the page, string, INF, name or record it marks. The search covered `docs/using`, `src/installer`, `src/gui`, `src/ndis`, `src/qa`, `src/host`, `src/kernel`, `README.md`, `AGENTS.md`, `LICENSE-docs.md`, `docs/legal-provenance.md`, `docs/roadmap.md` and the design records. Line numbers are this tree's.

**What the status column means.** Approved: approval of the inventoried wording is recorded in roadmap question 566. Accepted as drafted: a maintainer's earlier acceptance is recorded. Draft: wording awaits maintainer approval.

The rule behind the list is `AGENTS.md:81`: the wizards, Info, the installers and `README.md` are the maintainers' wording, and new user-visible strings are drafts until approved.

## 1. The user pages under `docs/using`

| Where | What it is | Draft text, briefly | Marked by | Status |
|---|---|---|---|---|
| `README.md:16` | Installer summary | `NT3` (NT 3.1 to 4.0 with Program Manager) | the draft marker in `README.md:74` | Approved |
| `README.md:74` and `docs/using/install.md:5` | NT 4.0 Program Manager installation and removal | Run `NT3\SETUP.EXE`. Remove WINWDM from the program group or through Control Panel's Add/Remove Programs. | the draft marker on each page | Approved |
| `docs/using/source-interface.md:5` | The source-interface sections moved from README.md | "The wording is unchanged; it is a draft for the maintainers." | the page's own line | Approved |
| `docs/using/source-interface.md:53` | Native driver loading from a hosted NT driver | "Draft wording for the maintainers." | the page's own line | Approved |
| `docs/using/ndis.md:5` | The NDIS layer page: what Setup installs, adding an adapter, the values read, removal | "The wording is a draft for the maintainers." | task 7.4 (`docs/roadmap.md:215`, "the wording is a draft"); design record 0031, section 5 (`docs/design/0031-desktop-installer-components.md:87`) | Approved |
| `docs/using/vmm-gateway.md:5` | The gateway for Win32 programs on Windows 95, `\\.\WDMKIT` | "A draft for the maintainers (accepted as drafted, for wording)." | the page's own line; design record 0029 | Accepted as drafted, for wording |
| `docs/using/vmm-libraries.md:5` | Libraries for drivers hosted by `WINWDM.386` | "A draft for the maintainers: the wording is not approved." | design record 0020, section 3.3 (`docs/design/0020-vmm-module-lookup.md:45`) | Approved |
| `docs/using/win3x-driver-host.md:5` | The experimental driver host on Windows 3.1 and Windows for Workgroups 3.11 | "The wording is a draft until the maintainers approve it." | question 304 follow-up (release 2 scope); `AGENTS.md:81` | Approved |
| `docs/using/ndis.md` (the WPA setup and removal paragraphs), `README.md` (the WPA and WPA2 list), `src/installer/DISK.TXT` (the WPA lines), `docs/using/install.md` (the `/REMOVE-NDIS` caveat) | Where the standalone WPA setup runs, WPA over native NDIS 5.0 on 98 SE, Me and 2000, and the effect of a bare `/REMOVE-NDIS` | "`WPA\SETUP.EXE` runs on Windows 95, 98, Me, NT 4.0 and 2000." | the draft marker on each page | Draft |
| `docs/using/release-notes.md`, the 98 and Me WDM 1.20 bullet and the NDIS 5.1 bullet; `docs/using/install.md`, the sentence before "Native defaults"; `docs/using/avstream.md`, the supplement paragraph | WDM 1.20 offered as approximate on 98 FE, SE and Me (SE and Me keep 1.00 and 1.05, system-wide supplement); NDIS 5.1 offered on every system, the WPA box under it | "Setup offers WDM 1.20 as an approximate level." and "Setup offers NDIS 5.1 on every system except where noted." | the draft marker on release-notes.md | Draft |
| `docs/using/release-notes.md:5` | The release notes page, including the large-ping limitation on Windows 95 OSR2 and the normal APM suspend limitation on Windows 95 retail and OSR2 | "Their wording is a draft until the maintainers approve it." | the page's own line; `AGENTS.md:81`; no question is named | Approved |
| `docs/using/wdmhost-keys.md:5` | The registry keys `WDMHOST.SYS` reads, and the level settings | "The wording is accepted as drafted (maintainers; roadmap task 4.5)." | task 4.5 (`docs/roadmap.md:159`); `docs/testing/ticks-sweep.md:9-16`, which lists `WdmLevel` and record 0006's level settings among the clauses it accepted | Accepted as drafted |
| `docs/using/wdm-driver-host.md`, "The device tree: HOSTCTL tree" | Node command access | Eject, restart and rescan need write access to WDMHOST. Use HOSTCTL and WDMHOST from the same build. | the page's own draft marker; design record 0056 | Draft |
| `docs/using/wdm-driver-host.md`, "Hosted PCI USB controllers" | Inventory commands and disk and port associations | `HOSTCTL controllers` lists PCI USB controllers, recorded SCSI ports and associated disks when available. `/machine` emits tab-separated ASCII records. | the page's own draft marker; design record 0056 | Draft |

## 2. Installer and wizard strings

Design record 0031, section 5, marks "the installer's wording" as a whole as a draft for the maintainers; that covers the strings below. Question 232 marks the components page text alone, and design record 0031, section 3.5, marks the after-copy messages. The record is agreed. Task 7.4 also recorded the draft.

| Where | What it is | Draft text, briefly | Marked by | Status |
|---|---|---|---|---|
| `src/installer/desktop.nsi (page declarations)` | Welcome, components and finish | Choose support for WDM drivers and network adapters. Tick the NDIS layer only if the adapter driver needs it. Restart when prompted if Setup installed components. | record 0031, section 5 and question 565 | Approved |
| `src/installer/DISK.TXT` (the welcome page carried the label until the welcome-text row below; commit f3773f91 dropped BETA) | Windows 95 installer display label | Windows 95 | maintainers' decision on the WinWDM installer (no roadmap question number) | Approved (maintainers: "Drop BETA, keep limits listed"). |
| `src/installer/desktop.nsi` (welcome page text) | DESKTOP welcome page | Choose support for WDM drivers and network adapters on this computer. The page names no Windows release. | maintainers' decision on the WinWDM installer (no roadmap question number) | Approved (maintainers: drop the stray "Windows 95." line from the shared welcome page). |
| `src/installer/setup_levels.nsh (TargetPage)`, `src/gui/gui.c (update)` | Reported levels page | Native levels by Windows release, radio labels and the "(default)" and "approximate" suffixes, and guidance to select NDIS on the previous page. Native defaults need no WINWDM components. | record 0006, sections 13.5 and 13.7 | Approved |
| `src/installer/setup_levels.nsh (TargetPage)`, `src/gui/gui.c (update)`, `src/installer/levels.json:17-21` | Availability and warnings | Approximate WDM opt-in, limited time and processor functions on Windows 95, possible reserved-memory mapping failures on NT, and Windows 98 driver paths at WDM 1.00. The page gives reasons for grey choices and describes limited WKW120 and WKN51 support. | record 0006, question 565, and records 0040 and 0042 | Approved |
| `src/installer/setup_levels.nsh (InvalidLevels)`, `src/gui/gui.c (WinMain)` | Unattended switch errors | Invalid or unavailable levels or Setup switches, with the applicable gate reasons in DESKTOP. | record 0006, question 565 | Approved |
| `desktop.nsi` (base section and `SecNdis`) | Manual Windows 95 settings | When Setup keeps a SYSTEM.INI entry, its installation details name the key and the value kept. | record 0006, section 13.5 | Approved |
| `desktop.nsi` (base section) | Refusals before the copy | "An uninstall entry for this kit already exists."; "A WINWDM Info desktop shortcut already exists."; "The WINWDM folder is already in use." | design record 0031, section 5 | Approved |
| `desktop.nsi` (base section) | Desktop shortcut and Add/Remove Programs names | "WINWDM Info"; "WINWDM" | design record 0031, sections 3.1 and 5 | Approved |
| `desktop.nsi` (base section), `wpasetup.nsi` | Add/Remove Programs publisher | "Retro Driver Consortium" | maintainers' decision; no VERSIONINFO change | Approved |
| `src/gui/setup_launcher.c` | The parent SETUP.EXE's refusal and failure messages | "This Setup supports Windows 95, Windows 98 First and Second Edition, Windows Me, Windows NT 3.1, 3.5, 3.51 and 4.0, and Windows 2000."; "Setup file is missing:"; "Cannot start Setup:" | the source comment "Draft wording"; design record 0081 | Draft |
| `src/installer/DISK.TXT` (the zip's `readme.txt`) | The release readme, in the form of xHCI98's: banner, intro, issue reporting, eight numbered sections (what you need, install, using it, if something goes wrong, known limitations, directory, settings, release history) | "THE DEFAULTS INSTALL NOTHING, BY DESIGN" on 98 SE, Me and 2000; no issues URL is named, "the issues page of the project's repository" | the user asked for this form; wording for the user | Draft |
| `desktop.nsi` (base section) | Rollback and failure messages | "The service is still registered. Driver files were retained."; "Setup could not install the driver or register the kit." | design record 0031, section 5 | Approved |
| `desktop.nsi` (base section) | WDMHOST.SYS conflict after host registration fails | "Setup could not verify the WDMHOST.SYS in the system's DRIVERS folder." | the source's draft marker | Draft |
| `src/installer/desktop.nsi (SecNdis)` | The optional component's title | "NDIS layer (optional)" | question 232; design record 0031, section 3.2 | Approved |
| `src/installer/desktop.nsi (SecNdis, native NDIS 5.0)` | The optional component title on Windows 2000 | "NDIS 5.1 layer (optional)" | the source comment | Draft |
| `src/installer/desktop.nsi (SecNdis, 98 SE and Me)` | The components page description, shared by every system | "The NDIS layer runs newer NDIS 5 and Windows 7 (NDIS 6.20) network adapter drivers on older Windows." | the source comment | Draft |
| `src/installer/desktop.nsi (SecNdis, Windows 98 First Edition)` | The optional component title on Windows 98 First Edition | "NDIS 5.0 layer (optional)" | the source comment | Draft |
| `src/installer/desktop.nsi (SecNdis)` | Host already present, on NT | "WKNDIS.SYS is already in the system's DRIVERS folder. The NDIS layer was not installed." | question 295; design record 0031, sections 3.2 and 3.5 | Approved |
| `src/installer/desktop.nsi (SecNdis)` | NT: what to do after the copy | "To use a hosted network adapter, add it in Control Panel, Network, Adapters: Add, Have Disk, and give the folder $INSTDIR\NDIS." | design record 0031, section 3.5; question 296 | Approved |
| `src/installer/desktop.nsi (SecNdis)` | Windows 95: what to do after the copy | "When Windows finds a WINWDM network adapter, give the folder $INSTDIR\NDIS for its driver." | design record 0031, section 3.5 | Approved |
| `src/installer/desktop.nsi (SecNdis)` | The NDIS copy failed | "The NDIS layer could not be installed." | design record 0031, section 5 | Approved |
| `src/installer/desktop.nsi (Uninstall)` | Uninstall keeps the files | "The driver could not be stopped. Close WINWDM Info and retry." | design record 0031, section 5 | Approved |
| `src/gui/gui.c (update)` | The NT 3.x wizard's components page | "Choose components"; "WDM is always installed."; select NDIS only when the adapter needs it, and enable approximate WDM only if a driver needs it. | design record 0031, section 3.2 | Approved |
| `src/gui/gui.c (WkWindowProc)` | The wizard's component checkbox | "NDIS layer (optional)" | design record 0031, sections 3.2 and 5 | Approved |
| `src/gui/gui.c (update)` | The wizard's pages and completion text | "Install the kernel driver and WINWDM Info."; "The driver and WINWDM Info are installed."; restart Windows first if prompted. | design record 0031, sections 3.2 and 5 | Approved |
| `src/installer/DISK.TXT` (kit `readme.txt`, What to tick, The WDM 1.20 option and Known limitations) | Windows 98 and Me WDM supplement | WKW120.VXD registers supplemental WDM services system-wide for drivers using their existing loaders. First Edition defaults to 1.00 and reports 1.20 with the option enabled. Second Edition and Me keep reporting 1.00 and 1.05. Windows 2000 uses HOSTCTL adoption. | the text's own draft markers | Draft |
| `src/gui/install.c:359-362` | The wizard's after-install NDIS message | "To use a hosted network adapter, add it in Control Panel, Network: Add Adapter, <Other>, and give the folder ..." | design record 0031, section 3.5; the source line's own comment, "the wording is a draft"; question 296 | Approved |
| `src/gui/install.c:208` | The wizard's host-already-present message | "WKNDIS.SYS is already in the system's DRIVERS folder. Remove it, then run Setup again." | question 295; design record 0031, section 3.5 | Approved |
| `src/gui/install.c:210`, `:242-265`, `:369-413` | The wizard's other messages | "Setup could not finish..."; "The kit is already installed..."; "Setup needs an empty WINWDM folder under Windows." | design record 0031, sections 3.2 and 5 | Approved |
| `src/gui/install.c:377`, `src/installer/desktop.nsi (FinishNativeAddon)` | Setup rollback could not delete the Add/Remove Programs entry | "Could not remove the Add/Remove Programs entry. Run Uninstall to retry." | the source comment | Approved |
| `src/gui/install.c:475` | Uninstall could not delete the Add/Remove Programs entry | "Could not remove the Add/Remove Programs entry. Retry the removal." | the source comment | Approved |
| `src/installer/DISK.TXT:4-23`, staged as `README.TXT` | The text beside the edition folders | "There is no installation disk: copy the folder for this computer..."; native WDM and NDIS levels and fully supported defaults; NT 4.0 with Program Manager uses `NT3\SETUP.EXE` and can also remove WINWDM through Add/Remove Programs. | question 167 (`docs/roadmap.md:326`, "the wording a draft"); question 133 | Approved |

## 3. INF strings and the Windows 95 device description

| Where | What it is | Draft text, briefly | Marked by | Status |
|---|---|---|---|---|
| `src/ndis/oemsetup.inf:13-14` | Header of the NT translators' network-adapter INF | "The wording of the strings is a draft." | design record 0030, section 3.8; design record 0031, section 3.5; question 296 | Approved |
| `src/ndis/oemsetup.inf:36-37` | The network setup's two option names | "WINWDM network adapter (Windows NT 3.50, 3.51 and 4.0)"; "WINWDM network adapter (Windows NT 3.1)" | the same | Approved |
| `src/ndis/oemsetup.inf:40` | Source media description | "WINWDM NDIS folder" | the same | Approved |
| `src/ndis/oemsetup.inf:103-126` | Setup title, error texts, driver and card descriptions | "WINWDM Network Adapter Setup"; "WINWDM NDIS 3.0 miniport for hosted NDIS 5 adapters"; "A network adapter of WINWDM's NDIS layer" | the same | Approved |
| `src/ndis/oemsetup.inf:57-71` | Adapter value names the INF writes | `WaitSeconds`, `BusType`, `BusNumber` | question 297; the INF's own draft marker | Approved |
| `src/ndis/wkndis95.inf:9-10` | Header of the Windows 95 translator's INF | "The wording of the strings is a draft." | design record 0030, section 3.8; questions 271 and 299 | Approved |
| `src/ndis/wkndis95.inf:52`, `:62-63` | Source disk name and `[Strings]` | "WINWDM NDIS folder"; "WINWDM network adapter"; "Retro Driver Consortium" | the same | Approved |
| `src/ndis/wkndisnode.c:34` | The device description reported until the INF gives one | "The device's description until its INF gives one: a draft wording." | design record 0030, section 3.8 | Approved |

The following DESKTOP level-page and install details wording is open for
maintainer approval.

| Where | Draft text |
|---|---|
| `src/installer/desktop.nsi` (base section) | "Kept the WDM reporting settings of the existing WDMHOST service." |
| `src/installer/desktop.nsi` (NDIS section) | "Kept the NDIS reporting settings of the existing WDMHOST service." |
| `src/installer/setup_levels.nsh` (First Edition) | "Windows uses its native NDIS 4.1. 5.0: [reason]."; "Setup has selected NDIS 5.0. The supplement adds 5.1 functions. See the NDIS guide for the 9 refused imports."; "Windows uses its native NDIS 4.1 without the optional 5.0 supplement." |
| `src/installer/levels.json` (`gates`) | "question 502 names read on FE, SE and Me; the 503 remove-lock and system-state names stay split by design"; "excludes drivers using 13 missing imports" |
| `src/installer/levels.json` (`ndis51_9x_setup_reason`) | "Find Net\NNNN from the adapter's Enum Driver value (see the NDIS guide). After Setup, run HOSTCTL ndis51 adopt NNNN, then HOSTCTL ndis51 version NNNN 0." / "Find Net\NNNN from the adapter's Enum Driver value (see the NDIS guide). After Setup, run HOSTCTL ndis51 adopt NNNN, then HOSTCTL ndis51 version NNNN 1." |
| `src/installer/desktop.nsi` (Windows 2000 second adoption) | "Setup already recorded NDIS 5.1 service $0. To have Setup adopt $Ndis51Service, remove the WINWDM kit first." |
| `README.md` (NDIS 5.1 paragraph) | On Windows 98 Second Edition, Me and 2000, Setup offers NDIS 5.1 with the optional `WKN51` layer. It gives compatible miniports a limited set of the functions the system's own NDIS 5.0 lacks. On Second Edition and Me, set the reporting level with HOSTCTL after adopting the adapter. |
| `docs/using/maximum-level.md` (The setting); `docs/using/ndis.md` (Choosing the reported NDIS level) | The updated descriptions of the NT 4.0 kept settings and of selecting 5.1 reporting on Windows 98 SE, Me and 2000. |

The following DESKTOP uninstaller wording is open for maintainer approval.

| Where | Draft text |
|---|---|
| `src/installer/desktop.nsi` (log retirement) | "Uninstall could not stop the driver's log. Wait a moment and run Uninstall again." |
| `src/installer/desktop.nsi` (kit-key probe) | "Uninstall could not confirm that the kit's registry key is gone. Run UNINST.EXE in the kit's folder again." |

Approvals recorded only in commit messages. Each row names the commit whose message records the maintainers' approval and under which the draft markers were removed.

| Where | What it is | Text, briefly | Marked by | Status |
|---|---|---|---|---|
| `src/installer/setup_kmdf98.nsh` (`Kmdf98Check` and the failure messages of `Kmdf98Install`); `src/installer/setup_kmdf.nsh` (the Windows 98 First Edition refusal); `docs/design/0146-setup-own-kmdf-98-cold-payload.md` section 6 | The own KMDF for Windows 98 Second Edition and Me: the reasons it was left out and the install-failure messages, and the refusal on First Edition (not the message of a ticked set-up that leaves it out, which stays a draft in section 6) | "The own KMDF for Windows 98 was not installed: ..."; "Setup could not install the own KMDF files for Windows 98; what it placed was removed."; "The own KMDF is not offered on Windows 98 First Edition. Nothing was installed." | commit 9cab9b3f4 ("Setup wording for 98 SE and Me own KMDF approved (maintainers): draft markers removed") | Approved (maintainers; commit message only) |
| `src/installer/setup_kmdf.nsh` (`KmdfRemove`) | The unowned NT KMDF registration refusal and the repair and journal messages | "The NT KMDF registration has no protected ownership record. Remove the foreign registration through its owning product, or have an administrator resolve an orphaned registration. Use WKWDFX install to repair a matching registration." | commit b6381cdab ("the approved repair and journal messages lose their draft markers") | Approved (maintainers; commit message only) |

## 4. Setting names and command output

`docs/using/wdmhost-keys.md` is accepted as drafted (its line 5; task 4.5, `docs/roadmap.md:159`), and `docs/testing/ticks-sweep.md:9-16` reads `WdmLevel` and record 0006's level settings among the clauses it accepted; the level settings were in the page when it was accepted. The rows below mark that page's wording accepted and carry design record 0006's own labels, which are covered by roadmap question 566.

| Where | What it is | Draft text, briefly | Marked by | Status |
|---|---|---|---|---|
| `docs/using/wdmhost-keys.md:37`, `:66` (`WdmLevel`) | The level a hosted driver is told, in a driver's entry and in the host's key, as the accepted page describes it | "the WDM level the driver is told: 0x100 for 1.0, 0x110 for 1.10"; "the level told to every driver that has no `WdmLevel` of its own" | the page's own line (`docs/using/wdmhost-keys.md:5`; task 4.5, `docs/roadmap.md:159`); `docs/testing/ticks-sweep.md:9-16`, which reads `WdmLevel` and record 0006's level settings among the accepted clauses; the level settings were in the page when it was accepted | Accepted as drafted |
| `docs/using/wdmhost-keys.md:67-68` (`IgnoreLevels`, `LevelsPending`) | The system-wide setting that ignores level values, and the mark a start leaves, with the message it makes the log and `HOSTCTL level` print | "`IgnoreLevels` (REG_DWORD 1)"; "the mark of section 3, point 8, `LevelsPending`"; "Level settings were ignored: the last start did not finish." | the page's own line; task 4.5; `docs/testing/ticks-sweep.md:9-16` (record 0006's level settings) | Accepted as drafted |
| `docs/design/0006-reported-levels.md:147-156`, `:177` | The record's own heading and table for those level names, which originally called them drafts | "Names and wording, drafts for the maintainers"; "the names and wording of section 9 as drafts" | design record 0006, section 9; task 1.6 (`docs/roadmap.md:110`, "the names and wording are drafts for the maintainers") | Approved |
| `docs/design/0006-reported-levels.md:157` (`NdisLevel`, `NoChecksumOffload`, `NoPowerManagement`, `NoLargeSend`) | NDIS settings planned for the driver's entry and the adapter's host entry | "NDIS, later ... `NdisLevel` ... `NoLargeSend`" | design record 0006, section 9: "the NDIS names remain proposals" | Approved as wording for proposed settings |
| `docs/design/0006-reported-levels.md:158-159`; `src/qa/hostctl.c:635-636`; `src/host/hload.c:449` (`HOSTCTL level` output) | The lines the command prints for a driver's level and a refused change | "rdcuxhci   1.10 (automatic)"; "xyz   1.0 (its own setting; the host reports 1.10)"; "Level settings were ignored: the last start did not finish."; "...will be told WDM 1.0 from its next start."; "1.20 is above what this host reports (1.10); nothing was changed." | design record 0006, section 9 | Approved |
| `src/kernel/vxd_pnp.c:397`, `:402` (`AllowExceptions`) | The value that lets an image refused for structured exceptions load, on the VMM backend | "allowed by `AllowExceptions`"; "not loaded, `AllowExceptions` is not set" | question 56 (`docs/roadmap.md:274`): "The name is a draft"; design record 0007, section 3 (`docs/design/0007-vmm-structured-exceptions.md:40`) | Approved |
| `docs/using/win3x-driver-host.md:15-21` (`[WINWDM]`, `Entry=`) | The Windows 3.x settings section and line form | "[WINWDM]"; "Entry=<key path>\<value name>=<type>:<data>" | question 73 (`docs/roadmap.md:287`): "The section's name and line form are drafts"; design record 0009, sections 3.4 and 7 (`docs/design/0009-vmm-windows-3x.md:81`, `:144`) | Approved |
| `docs/using/ndis.md (Installing it)`; `src/installer/desktop.nsi (SecNdis)` (`WKNDIS.SYS`) | The NDIS host's file name, shown by Setup and in the user page | "`WKNDIS.SYS`" | question 203 (`docs/roadmap.md:352`): "the name is a draft"; design record 0031, section 2 | Approved |
| `docs/using/ndis.md (Installing it)`; `src/installer/desktop.nsi` (SecNdis) (`WKNDIS3.SYS`, `WKNDIS31.SYS`, `WKNDIS95.SYS`, `WKNDIS95.INF`) | The translators' file names, shown in the kit's `NDIS` folder | the four names | question 271 (`docs/roadmap.md:404`): "the names are drafts" | Approved |
| `docs/using/ndis.md (Adding a network adapter on Windows NT)`; `src/ndis/oemsetup.inf:69-71` (`WaitSeconds`, `AdapterNumber`, `BusType`, `BusNumber`) | The NT adapter values a user may set | "how long ... the adapter waits"; "the hosted adapter this one takes" | question 297; the page's own draft marker | Approved |
| `docs/using/wdmhost-keys.md:19` (`WINWDM driver host`) | The service's display name | the host's display name | task 4.5, accepted as drafted | Accepted as drafted |

## 5. `README.md` and the notices

| Where | What it is | Draft text, briefly | Marked by | Status |
|---|---|---|---|---|
| `README.md:84` | The pointer to the test results | "The guest and host test results are in `docs/testing/readme-results.md` and `src/qa/RESULTS.md`." | task 7.3 (`docs/roadmap.md:214`, "accepted as drafted (maintainers)") | Accepted as drafted |
| `README.md:26` | The Install section's opening | "There is no installation disk. The kit comes from a release archive or from a build, never from the source tree." | task 0.11 (`docs/roadmap.md:87`, "its wording accepted as drafted (maintainers)") | Accepted as drafted |
| `README.md:36` | The NDIS paragraph of Install | "On Windows 95 and Windows NT 3.1 to 4.0, `NT3\SETUP.EXE` and `DESKTOP\SETUP.EXE` also offer the NDIS layer..." | design record 0031, section 5 (`:87`, "the new paragraph of `README.md`'s install section"); task 7.4 | Approved |
| `README.md` (WDM levels) | Windows 98 and Me WDM supplement | Setup's opt-in loads WKW120.VXD, which registers supplemental services system-wide. First Edition reports 1.20 with it, and Second Edition and Me keep reporting 1.00 and 1.05. | the paragraph's own draft marker | Draft |
| `README.md:118` | The runtime sentence in License | "The Windows applications are built with Open Watcom's compilers and linker and link none of its library." | question 131 (`docs/roadmap.md:303`, "the wording a draft") | Approved |
| `README.md:3`, `README.md:118`; the notice line of each tracked Markdown document | The contributors wording in the copyright and licence lines | "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1." | `docs/roadmap.md:33` and `:237`; `AGENTS.md:91` ("a draft wording"); `docs/legal-provenance.md:27` | Approved |
| The notice line of each tracked Markdown document (line 3 of the file) | The document notice line | "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md." | `AGENTS.md:91` ("the wording is a draft"); `docs/roadmap.md:33` and `:237`; question 26 | Approved |
| `src/mmdrv/wdmwave.c:15-16` | The notice of a new source file, the form every new source file takes | "Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1." | `AGENTS.md:91`; `docs/roadmap.md:247` ("the sentence is a draft") | Approved |
| `LICENSE-docs.md:50` | The credit form for reuse of the documentation | "rdc-winwdm by the Retro Driver Consortium (contributors ages2001 and yeokm1), licensed under CC BY 4.0" | `LICENSE-docs.md:50` itself; questions 7 and 10 (`docs/roadmap.md:33`) | Approved |

## 6. Draft-marked text outside the user documents

| Where | What it is | Draft text, briefly | Marked by | Status |
|---|---|---|---|---|
| `docs/testing/test-plan.md:5` | The test plan's wording | "The wording of this plan is a draft." | question 234 (`docs/roadmap.md:89`) | Approved |
| `docs/testing/names-check.md:5` | The output-names record's wording | "The wording is a draft." | task 0.9; question 3 | Approved |
| `src/gui/gui.c`, `src/gui/install.c`, `src/gui/setup_launcher.c` | The wizard: installed-level labels, the approximate WDM 6.00 and 1.20 text, the NDIS layer note (record 0117), the NDIS 6.20 staging, RDCCNG and in-use refusals, the removal refusals, "Setup kept the existing WDMHOST levels.", the unsupported-system refusal | "(current)"; "WDM 6.00 is approximate and only supports some Windows 7 driver features."; "The NDIS levels, NDIS 6.20 among them, are active only with the optional NDIS layer ticked..."; "RDCCNG.SYS is already in the system's DRIVERS folder..." | the `Draft wording` comment at each string | Draft |
| `src/installer/desktop.nsi` | Setup and uninstall messages: lock, Windows 95 settings restore, SYSTEM.INI ceilings, repair, WINWDM folder in use, WKN51 and NDIS 6.20 file conflicts and removal, WDM supplement install and recovery, NDIS reporting level saves, uninstall refusals and queued deletions, MIDI registration, NDIS removal scan | "Setup could not restore all previous Windows 95 WDM settings."; "SYSTEM.INI NdisMaxLevel=$0 keeps NDIS below 6.20..."; "Uninstall could not remove the WdmApproximate entry in SYSTEM.INI. Run Uninstall again to retry." | the `Draft wording` comment at each string; the heading before the component-change messages | Draft |
| `src/installer/setup_levels.nsh`, `src/installer/setup_ndis620_cng.nsh`, `src/installer/wpasetup.nsi` | Levels-page labels and notes, the default-level lines, the NDIS 6.20 CNG conflict, the WPA setup level refusal | "Use the system's WDM level"; "Windows' own NDIS 5.0 is the default and needs no RDC WinWDM components."; "Invalid or unavailable reported level or Setup switch." | the `Draft wording` comment at each string | Draft |
| `src/installer/setup_kmdf.nsh` | The KMDF choice page label and the KMDF folder-trust warnings | "Drivers built on the Kernel-Mode Driver Framework (KMDF) need a framework library. Draft wording."; "Setup could not read who may change the kit's folder..." | the string's own draft sentence | Draft |
| `src/installer/setup_kmdf98.nsh` | The message shown when the own KMDF for Windows 98 is left out of a ticked set-up | "The own KMDF for Windows 98 was left out: ... Setup goes on with the other chosen components." | the `Draft wording for the maintainers` comment above the message | Draft |
| `src/installer/DISK.TXT` | The kit readme: the Windows 2000 line, the First Edition NDIS supplement, the 98 SE and Me NDIS layer and the other marked paragraphs | "Windows 2000: the defaults install only the base kit, HOSTCTL.EXE in the kit folder for HOSTCTL log collect..." | the `(Draft wording for the maintainers.)` after each paragraph | Draft |
| `docs/using/log-collect.md`; `docs/design/0145-shipped-log-collector.md` (Decided) | Where HOSTCTL is on Windows 98 and Me | "On Windows 98 and Me, Setup installs the kit's main folder too, with no component ticked." | the draft note in the paragraph | Draft |
| `src/installer/desktop.nsi`, `src/installer/wpasetup.nsi`, `src/gui/dde.c`; `docs/design/0111-inf-converter.md`, sections 14 and 15 | The Start menu group and its items, the NT 3.x Program Manager item, the XP and Server 2003 child component | "RDC WinWDM" (group); "RDC WinWDM Info"; "RDC INF Converter"; "Wireless networks" | the `Draft wording for the maintainers` comment at each | Draft |
| `src/installer/desktop.nsi` (`XpChildSwitches`, child section, `un.XpChildRemove`); `docs/design/0111-inf-converter.md`, section 15 | XP and Server 2003 child switches, failures and removal stops | "Only /NDISLEVEL=6.20 is offered on Windows XP and Server 2003, by the Wi-Fi and NDIS 6.20 Setup..."; "The Wi-Fi and NDIS 6.20 Setup did not finish. RDC WinWDM was installed and kept."; "Uninstall could not remove the Wi-Fi supplicant or NDIS 6.20..." | the `Draft wording for the maintainers` comment at each | Draft |
| `src/installer/desktop.nsi` (`XpChildNdisPage`) | amd64 NDIS page and restart instruction | "NDIS 6.20"; "Choose whether to install the NDIS layer."; "NDIS 6.20 (Windows 7)"; "NDIS 6.20 selects the own KMDF framework. Restart Windows after Setup before using NDIS 6.20." | the draft comment above the page text | Draft |
| `src/installer/desktop.nsi` (`XpChildSelectKmdf`) | Silent contradictory request or missing amd64 framework inputs | "NDIS 6.20 on x64 requires /KMDF=own. Setup stopped before making changes."; "NDIS 6.20 on x64 requires the own KMDF framework. Run Setup from a kit with the amd64 framework." | the draft comment in the selection function | Draft |
| `src/installer/desktop.nsi` (`XpChildSelectKmdf`) | Installed Microsoft KMDF route blocks x64 NDIS 6.20 | "NDIS 6.20 on x64 requires the own KMDF framework. Remove the installed KMDF (/REMOVE-KMDF), restart Windows, then run Setup again. Setup stopped before making changes." | the draft comment above the refusal | Draft |
| `src/installer/desktop.nsi` | Own framework removal blocked by NDIS 6.20 | "Remove NDIS 6.20 and finish any pending restart before removing the own KMDF framework." | the draft comment above the refusal | Draft |
| `src/installer/setup_wkn6xp.nsh` | WPA child's amd64 prerequisite refusal | "NDIS 6.20 on x64 requires the own KMDF framework and its boot service. Install the own KMDF framework with RDC WinWDM Setup, then run this Setup again." | the draft comment above the refusal | Draft |
| `src/installer/setup_wkn6xp.nsh` (`kmdf_own_conflict`) | WPA child's x86 conflict refusal | "NDIS 6.20 on 32-bit Windows needs the framework pair in Windows' standard location (System32\Drivers), and Setup found the kit's own KMDF route on this computer, or could not confirm that it is absent. Run the kit's DESKTOP Setup, untick KMDF (or run it with /REMOVE-KMDF), restart Windows, then run this Setup again. Nothing was changed." | wording supplied by the maintainers | Approved |
| `src/installer/wpasetup.nsi` (`SecNdis620`) | Restart after amd64 NDIS 6.20 Setup | "Restart Windows before using NDIS 6.20."; log: "Restart Windows before using NDIS 6.20 so the own KMDF boot service can capture its framework." | the draft comment above the restart wording | Draft |
| `src/resources/KMDF-NOTICE.TXT` | The KMDF notice | "Draft wording until the maintainers approve it." | the file's own line | Draft |
| `src/wpa/prog/wkwpa3.c`, `wkwpadlg.c`, `wkwpanet.h`, `wkwpanew.c`, `wkwpaui.c` | The supplicant program's user-visible wording, including the XP family wording of record 0036, section 3.11 | "The wording is a draft for the maintainers (roadmap question 566)." | the header comment of each file | Draft |
| `src/qa/hostctl.c:3751` | The EtwLog note in HOSTCTL | "Draft wording. The host reads EtwLog once per start." | the comment | Draft |

## 7. What is not in this list

These were found by the same search and are not user-visible wording drafts:

- The "Drafted with `check-imports.py`" lines under `scripts/imports` and the "Drafting a list" section of `scripts/imports/README.md`: they record how an import list was made.
- "drafter" and "drafted in English" in `licenses/Open-Watcom.txt`: the licence's own text.
- The "draft" list kind of design record 0032 (section 1): a shared-list format, and this tree keeps no such list.
- The design records' "proposed" status and `AGENTS.md`'s "proposed" rules: a record or rule awaiting agreement, not a wording draft, except where quoted above.
- `README.md`'s descriptions and lists of the bitmap routines, the class modules and the driver host (lines 43-51, 75-85, 93-120): no draft marker. They are the maintainers' wording under `AGENTS.md:81`, but are not marked as drafts.
- `README.md`'s "PortCls on native NT" wording: design record 0025, section 3.6, calls it the maintainers' wording (`docs/design/0025-vmm-stage-2-names.md:116`), without calling it a draft.
- The one "Build on Linux" sentence `docs/roadmap.md:383` (question 245) leaves to the maintainers' wording: it is not called a draft.
- `src/installer/QEMUAUD.INF` and the QA INFs under `src/qa`: test media, with no draft marker.

## 8. What the list shows

Question 566 records approval of the inventoried drafts in the user pages, installers, INFs, level and settings wording, and licence and notice forms. For the v1.3 cut, the maintainers also approved the drafts already marked in the tree (maintainers: "I approve"). The cut removes selected markers from the user pages and from `src/installer/DISK.TXT`, which supplies the kit's `readme.txt`. Some kit readme markers remain, as do markers in source comments. Wording added after that approval remains draft until approved. The register also records earlier acceptances.
