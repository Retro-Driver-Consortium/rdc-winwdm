# 0031 - The Explorer installer's components: WDM, and the optional NDIS layer

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. It is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"). Questions 239 to 241 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 6), not as the maintainers' pick.

## 1. What this record is

Roadmap task 7.4, for the Explorer installer `src/installer/desktop.nsi` (the installer `README.md` lists as `DESKTOP\SETUP.EXE`, for Windows 95, 98 first edition and NT 4.0 with Explorer). Whether task 7.4 needs a numbered record before it is ticked was put to the maintainers, who answered (maintainers: "Write a short record (Recommended)"). This is that record: what the installer installs and where, the optional NDIS component, uninstall, and what is out of scope. It describes the script as it stands; every claim below names the script's line numbers or the compile record (`docs/testing/installer-compile-check.md`). The script was compiled, not run: nothing here was installed or uninstalled in a guest.

## 2. What it rests on

- **The maintainers' wording** (task 7.4): "WINWDM installer needs to give users a choice whether to install the NDIS, if they install NDIS, whether to install the supplicant as well". NDIS is an optional component and the supplicant is offered only with it (`AGENTS.md`, "Purpose").
- **Question 231** (decided, delegated): the NDIS component exists only in a build made with `/DWITH_NDIS`, is off by default, and WDM is always installed. **Question 232** (decided, delegated): the Explorer installer gets the components page now, its text a draft, and the Win16 and Win32 wizards of `src/gui` take the same choice later.
- **Design records 0002 and 0030:** NDIS sits beside the system's NDIS; the NDIS host is `WKNDIS.SYS` and the translators are `WKNDIS3.SYS` and `WKNDIS31.SYS` (0030, sections 3.1 and 3.2; question 203 names `WKNDIS.SYS`, a draft name).
- **The compile record:** `docs/testing/installer-compile-check.md`, with the logs `plain.log` and `with-ndis.log` and the summary `RESULT.txt` of the same run, kept in the lane's scratch folder, not tracked.

## 3. What the installer installs, and where

### 3.1 The WDM component (always)

- The installer asks for administrator rights (line 15) and installs into `$WINDIR\WINWDM` (line 14; the section sets it again, line 103). The section is read-only in the component list (`SectionIn RO`, line 102), so WDM is never left out.
- **Refusals before anything is copied** (lines 104 to 112): an existing uninstall entry of the kit, an existing "WINWDM Info" desktop shortcut, or a WINWDM folder that already holds files (`${DirState}` returning 1) stops the install with a message. A second install over an installed kit is therefore refused, not repaired.
- **The version choice.** A custom page offers the targets 1.00, 1.05, 1.10, 1.20, 1.30 and 6.0 (lines 59 to 79), default 6.0 (line 40); the command-line switch `/WDM=` takes the same values and any other value stops with exit level 2 (lines 41 to 53). The chosen target selects, at installation time, which packed image is extracted under the fixed output name `WINWDM.SYS` or `WINWDM.386` (macro `TargetDriver`, lines 85 to 99).
- **On NT** (`${IsNT}`, line 118): `INFO.EXE`, the chosen `WINWDM.SYS`, `NTSVC.EXE` in the kit folder; `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL` and `WAVETEST.EXE` in `HOST` under it (lines 117 to 127); then `NTSVC.EXE install` is run and a non-zero exit fails the install (lines 130 to 133).
- **On the other systems the installer runs on** (line 134): `INFO.EXE` and the chosen `WINWDM.386`, and the value `StaticVxD` under `System\CurrentControlSet\Services\VxD\WDMKIT` set to the image's path (lines 135 to 142); the finish page says these systems need a restart to load it (line 32).
- **Every system:** `UNINST.EXE`, the desktop shortcut "WINWDM Info", and the Add/Remove Programs entry `WdmKit` (lines 145 to 149).
- **Failure.** An error detected at lines 121 to 142 jumps to the file cleanup at lines 163 to 172, which deletes the kit's files and aborts, without the service or registry rollback. An error detected at line 150 first takes back the shortcut, the uninstall entry and the service or registry value (lines 152 to 162) and then runs the same cleanup; if the service cannot be removed, the files are retained and the message says so (lines 156 to 158).

### 3.2 The optional NDIS component

- **When it exists.** Only in a build made with `/DWITH_NDIS` (the page at lines 26 to 29, the section at lines 175 to 210, the uninstaller's part at lines 250 to 256). The plain build contains none of it. `src/mk/bld.mk`'s `package` target runs `makensis -V2 installer/desktop.nsi` with no define (line 14), and no rule of `src/Makefile` or `src/mk` makes `build/NDIS/WKNDIS.SYS`, `WKNDIS3.SYS` or `WKNDIS31.SYS` (a search of both found no such rule). So the shipped installer is the plain one until a later task builds the images and passes the define.
- **When it is offered.** After the welcome page and before the version page, as the Modern UI components page (lines 26 to 29); its top text, a draft, reads "WDM is always installed. The NDIS layer is optional and is not selected by default. Choose it only if you want hosted network adapters." (line 27). The section "NDIS layer (optional)" is marked `/o`, off by default (line 179).
- **What it installs.** Three files into `$INSTDIR\NDIS` (lines 182 to 187): `WKNDIS.SYS` (the host), `WKNDIS3.SYS` and `WKNDIS31.SYS` (the translators). The component copies all three on every system, whichever the system needs (question 241). It writes no registry value, registers no service, no miniport and no translator, and touches no file of the system: nothing goes into `System32\Drivers` or the system's own NDIS (line 176; `AGENTS.md`, "Beside, not instead").
- **What it changes besides files.** Nothing outside its folder. The copy uses `SetOverwrite try` (line 184) and checks the output folder and the copies for errors (lines 183, 190). On an error it removes its three files and its folder and tells the user that WDM is installed (lines 191 to 195, `NdisCleanup`, lines 198 to 205). A failed install of the whole kit runs the same cleanup if the NDIS section had started (`.onInstFailed`, lines 206 to 209; `NdisStarted`, lines 9 to 11 and 180). Whether `.onInstFailed` runs after a section's `Abort` was not read.
- **The supplicant.** Not present. The script's comment (lines 177 to 178) says the supplicant component, task 6.9, is added under the NDIS section when that task lands; no section, page text or file for it exists.

### 3.3 Uninstall

The uninstaller (lines 211 to 264) closes the Info window, on NT stops and removes the service with `NTSVC.EXE remove` and keeps everything if that fails (lines 220 to 225, 261 to 262), on the other systems deletes the `StaticVxD` value (lines 226 to 229), then deletes the shortcut, the Add/Remove entry and the kit's files, `HOST` files after `HOSTCTL.EXE wave remove` on NT (lines 241 to 249), and the kit folder, with `/REBOOTOK` where a file may be in use. In a build made with `/DWITH_NDIS` it also deletes the three NDIS files by name and the `NDIS` folder, whether or not the component was installed (lines 250 to 256); a file that is not there is not an error. In the plain build it does not name them. It removes only the folders it can empty (`RMDir`), so a file the user put in the kit folder stays. There is no way to add or remove the NDIS component after the install: a second install is refused (section 3.1), and removing the kit removes the component (question 240).

## 4. What the compile check shows

The check (`docs/testing/installer-compile-check.md`, NSIS 3.11 over 22 dummy input files, the script's `../` paths rewritten to backslashes in the scratch copy) gave:

| Build | makensis exit | `SETUP.EXE` | Pages | Sections |
|---|---|---|---|---|
| Plain | 0 | 57,879 bytes | 4 | 1 (1 required) |
| `/DWITH_NDIS` | 0 | 60,529 bytes | 5 | 2 (1 required) |

- **The components page.** The run's own text probe, a search of each `SETUP.EXE` for the page's text, found nothing in either build (`RESULT.txt`: "components-page text present: False" for both). That result does not say the page is missing. The script sets `SetCompressor zlib` (line 16), and NSIS keeps its strings in compressed data; a search for the text "WINWDM", which every build contains in its `Name` (line 12) and welcome text (line 22; line 21 sets its title), also found nothing in either file (a count of zero in both, read for this record). These raw searches did not recover the strings tested and cannot establish whether the components page is present or absent. The evidence for the page is the installer's own summary: the with-NDIS log prints 5 pages and 2 sections where the plain log prints 4 and 1, and the other differences between the two logs are the define line ("Command line defined: "WITH_NDIS""), the instruction, string and size counts, and the checksum; both end with the same single warning 9000, about the file name `SETUP.EXE`. So a fifth page and a second section exist in the with-NDIS installer; that the fifth page is the components page, that it shows the text above and that the NDIS section is unticked were not seen, and are in the readings of section 5.
- The plain build's four pages are the welcome, version, file-copy and finish pages the script names (lines 23, 30, 31 and 33); it has no components page.
- Forward-slash paths: the check compiled a scratch copy whose quoted relative paths were rewritten to backslashes. The refusal of the forward-slash form on Windows was reported in the run's notes and is not captured in the logs of the successful compiles; neither the script as it stands nor the backslash form was compiled on Linux (question 239).

## 5. What is out of scope, and what is not yet read

- **Out of scope here:** the WPA supplicant component (task 6.9); registering the translators and the host with the system's NDIS (tasks 6.2 to 6.4); the NDIS component for Windows 3.x (release 2); the component choice in the `src/gui` wizards (question 232); a release build of the installer, with the real images; the installer's wording, a draft for the maintainers.
- **Not read:** any run of the installer or the uninstaller in a guest; the components page as shown; the NDIS section's default state on it; the error path of the NDIS section and `.onInstFailed`; the patched i386 NSIS build `README.md` describes (the check used the stock 3.11 build).
- **Tests to come:** a guest reading, on the systems the Explorer installer is for (NT 4.0 and Windows 95; `README.md`'s table names Windows 95, 98 first edition and NT 4.0 with Explorer; the test plan's row for the installer names NT 3.1 to 4.0 and Windows 95, `docs/testing/test-plan.md`, to be reconciled with it), of install without NDIS, install with it, a forced NDIS-copy failure, and uninstall of both, on an emulator and called that.

## 6. Questions

- **239. The installer's forward-slash `File` paths** (task 7.4). (a) Leave the script as it is, since `README.md` builds it on Linux, and read the Linux build before changing any path; the Windows check keeps rewriting a scratch copy; (b) change the script to backslashes now; (c) make the paths a build-host switch. **Recommended: (a)**: the Linux build was not read and a change that breaks it would be made blind. **Decided** under the maintainers' standing instruction: (a); delegated.
- **240. Changing the components after install** (task 7.4). (a) No: a second install is refused as it is, and the NDIS component is added or removed by removing the kit and installing again; (b) a maintenance mode that adds or removes components. **Recommended: (a)** for the first release: (b) needs the installer to read what is installed, and the supplicant's dependency on NDIS (task 6.9) is to be designed with the supplicant. **Decided** under the maintainers' standing instruction: (a); delegated.
- **241. Which NDIS files the component copies** (task 7.4). (a) All three images on every system until the registration tasks (6.2 to 6.4) say which a system loads; (b) choose by system now, WKNDIS31.SYS for NT 3.1 only and WKNDIS3.SYS elsewhere. **Recommended: (a)**: the host's and translators' loading is not designed in code yet, and the copy is inert, a file in the kit's own folder. **Decided** under the maintainers' standing instruction: (a); delegated.

## 7. Is task 7.4's exit met

No. Task 7.4 asks for WDM alone when NDIS is not chosen, an NDIS component offered on every system where it applies, and a supplicant offered only with NDIS and removed with it. This record shows the first two begun (the component exists in a `/DWITH_NDIS` build; the plain build installs WDM alone) and the third not started. Missing before it can be ticked: the supplicant component (task 6.9), registration of the NDIS layer (tasks 6.2 to 6.4), the real NDIS images in a build with the define, the `src/gui` wizards' choice, and the guest readings of section 5. The roadmap line stays open and points here.
