# RDC INF Converter: converting a newer driver's INF

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The design is design record 0111.

A driver package made for a newer Windows often has an INF that an older Windows does not read: its device list sits in a section marked for Windows XP or 7, it names folders and system INFs the older system lacks, or it is written in a form the older setup engine does not take. RDC INF Converter rewrites a newer driver INF so older Windows can attempt to install it: it writes a copy of the package with the INF rewritten for the Windows you choose. It also reports which of the driver's imports rdc-winwdm provides for the selected Windows version. It never changes the original folder and it installs nothing.

It runs on every system RDC WinWDM supports: Windows NT 3.1, 3.50, 3.51 and 4.0, Windows 95, 98, 98 Second Edition, Me, 2000, XP and Server 2003, x86 and x64.

To see which WDM drivers use RDC WinWDM, open [RDC WinWDM Info](install.md#checking-which-drivers-use-rdc-winwdm).

## The programs

- `INFCONV.EXE`: started with no arguments it opens its window; started with arguments it runs the command-line form, without a window.
- `INFCONVC.EXE`, beside it: the command-line form as a console program. Use it in batch files and on systems before Windows XP, where `INFCONV.EXE` cannot write to the console it was started from.

Both programs run from `tools\` in the unpacked RDC WinWDM kit before installation. Setup also installs both in the kit's folder, `WINWDM` in the Windows folder, on every system, and adds **RDC INF Converter** to the RDC WinWDM group: the Start menu's Programs, RDC WinWDM on Windows 95 and later and on NT 4.0 with Explorer, and the RDC WinWDM group in Program Manager on Windows NT 3.1, 3.50 and 3.51 and on NT 4.0 installed with the NT 3.x wizard. Setup puts no shortcut on the desktop. On Windows XP and Server 2003 x64 the installed program is the same x86 program, which runs as a 32-bit program. Uninstall removes both programs and the item. ([Installation](install.md).)

## Using the window

1. Start RDC INF Converter. Either:
   1. open the Start menu, then Programs, RDC WinWDM, RDC INF Converter (in Program Manager, open the RDC WinWDM group and double-click RDC INF Converter); or
   2. run `tools\INFCONV.EXE` from the unpacked kit.
2. Under Driver folder, choose the folder that holds the driver's INF and files (Browse; on NT 3.x pick any file in that folder).
3. Check the target system and bitness. They start as the system the tool runs on. For a package for another computer, change them as needed.
4. Leave the output folder as proposed (a new folder beside the driver folder; for Windows 95 it is named `INF95`, then `INF95-2` and so on) or give another, empty one: type it, or use the Browse button beside it. A folder that does not exist yet is made when you convert. Once you have chosen an output folder, changing the target system or bitness keeps it. Windows 95's New Hardware wizard may not copy from a folder whose path has a long name: give a short output path, or copy the converted folder to one (for example `C:\DRIVER`) before installing. The report says so (W23).
5. To convert only some of the INF's devices, press List devices. The list shows every device the INF gives the target system, all selected. Select the ones you want (Ctrl+click adds one, Shift+click a range), or type part of a name or ID under Find and use All or None on the devices shown. This computer's selects the devices this computer has; when the target is this system, the ones found there now are selected for you. Devices the system only remembers from before are named "previously enumerated" and are selected only when you press This computer's and none is found there now; when neither kind is found, nothing is selected. Exactly the devices selected are converted; with every device selected the whole INF is converted.
6. Press Convert.
7. Read what was done and the warnings. If the list of missing functions is not empty, the driver uses functions that the target system and RDC WinWDM do not provide there, or that the converter could not check ("not checked"); the driver may not load. Copy list puts the names on the clipboard, for a bug report.
8. On NT 3.1, 3.50, 3.51 and 4.0, press **Install...** beside Convert. RDC WinWDM Info opens, shows the driver and installs it. RDC WinWDM must be installed, and you must be logged on as an administrator. The button is grey until you have converted for this computer's own Windows, and again after you change a choice. On Windows 95, 98, Me, 2000, XP and Server 2003, use Add Hardware or Have Disk. See [Installing a driver from Info](wdm-driver-host.md#installing-a-driver-from-info).

   ![RDC INF Converter on Windows NT 4.0 after Convert: the Install... button beside Convert](../images/usage/infconv-nt40.png)

"Keep Unicode text" keeps the INF's text in every language and writes the INF in Unicode. It is for Windows 2000, XP and Server 2003 only. Without it the INF is plain ASCII, which every setup engine reads the same way; letters and signs ASCII lacks are written as their nearest ASCII form, and each one is listed in the report.

Choosing devices matters most on Windows 95, 98 and Me: their setup engine reads INFs of about 60 KB at most, and a package for many devices is far larger. With one device chosen, the converted INF holds only that device and what it uses.

### Devices the INF has commented out

Some vendor INFs carry a device's line commented out (a `;` in front of it) although the driver supports the device. List devices shows such a line too, when no other line of the INF carries its ID, its description ending in "(commented out in the INF)". When you choose it in the list, or name its hardware ID with `/device:` and no other line of the INF carries that ID, the converted INF has the line enabled, as if the `;` were not there, and the report says so in a line starting `S10`. Nothing else changes: the vendor's own INF is not touched, an INF without such a line converts exactly as before, and the line is enabled only when you choose that device. A commented-out line is taken only from a device list the INF's `[Manufacturer]` section names, and only in the form `description = install section, hardware ID[, compatible IDs]`.

### Network INFs

The converter processes a network INF for its WDM parts using the same rules as for other classes. On Windows 95, 98 and Me it writes `NTMPDriver` and uses the WDM loader (`*WDMKIT` on Windows 95 and `*ntkern` on 98 and Me). It keeps the INF's `Class` and `ClassGuid`. On NT 3.x and 4.0 it gives the generic `HOSTCTL install` step. NDIS imports that the target system does not export appear under **Missing functions**. Conversion still writes the output and returns exit code 1 for missing functions. A converted network driver is not expected to work.

### Sound drivers written for Windows 98

A WDM sound driver's INF for Windows 98 names the driver in `NTMPDriver` and leaves the rest to Windows 98's own sound support: `AlsoInstall` of `ks.inf` and `wdmaudio.inf`, and `WDMAUD.DRV` under the device's `Drivers` key. Windows 95 has none of these. For Windows 95 the converter writes the WinWDM loader (`DevLoader` `*WDMKIT`) and keeps only the first file of `NTMPDriver`, the driver itself. It leaves out the `ks.inf` and `wdmaudio.inf` entries of `AlsoInstall`, the `WDMAUD.DRV` keys, their `SubClasses` and `AssociatedFilters`. The report lists the loader under `W9a` and each other changed line under `W9b` or `W7`.

The converter does this only when the device's own install section copies the driver file from the package into `SYSTEM32\DRIVERS` or `SYSTEM`. If not, it leaves the section as written and says so under `W9b`. It also leaves registry lines that another device of the INF shares, and `SubClasses` when the INF registers a WinMM driver of its own; the report says so.

WinWDM gives programs the device through its own WinMM driver, `WDMWAV16.DRV`. On Windows 95, Setup turns this driver on unless you turned it off; see [Hosted WinMM](hosted-winmm.md). On Windows 98, 98 SE and Me the INF keeps its own route. On NT 3.x and 4.0 the converter gives the `HOSTCTL install` step, which also connects a sound driver to programs through `WDMWAVE.DLL`.

## The command line

```
INFCONVC <driver folder> [/os ID] [/arch x86|x64] [/out DIR] [/inf NAME] [/report FILE] [/unicode] [/quiet] [/install] [/device:ID | /model:KEY]...
INFCONVC <driver folder> [/os ID] [/arch x86|x64] [/inf NAME] /devices
INFCONVC /?
```

| Option | Meaning |
|---|---|
| `/os ID` | The target system: `nt31`, `nt35`, `nt351`, `nt4`, `w95`, `w98`, `w98se`, `me`, `w2k`, `xp`, `ws03`, `w7`, `w8`, `w81`, `w10`. The default is the running system. `/?` lists them |
| `/arch x86\|x64` | The target's bitness. The default is the running system's. x64 is for XP x64 and Server 2003 x64 |
| `/out DIR` | The output folder. It must not exist or must be empty, and must not be the driver folder or inside it. The default is a new folder beside the driver folder: `<folder>-<os>-<arch>`, with `-2`, `-3` added while the name exists; for Windows 95 `INF95`, then `INF95-2` to `INF95-99` |
| `/inf NAME` | Convert only this INF of the folder; the default is every INF at the top of the folder |
| `/report FILE` | Also write the report to this file |
| `/unicode` | Keep Unicode text (Windows 2000, XP and Server 2003) |
| `/quiet` | Print only the list of missing functions |
| `/install` | `INFCONVC` on NT 3.1 to 4.0 only: also install the converted driver on this computer. RDC WinWDM must be installed. The package must have one driver; choose one with `/device`. Warnings of the conversion do not stop the install. The exit code is then the install's: 0 installed, 1 not finished or not known, 2 not installed, 3 installed but not connected to Windows programs for sound |
| `/device:ID` | Convert only the devices that carry this hardware or compatible ID (case does not matter), in every INF of the folder. Repeat it for more devices. An ID that no device of the INF carries stops the run, and nothing is written. An ID that only a commented-out device line carries enables that line ([above](#devices-the-inf-has-commented-out)). If an INF that is converted includes another INF of the folder, that one is converted whole. Quote the argument when the ID holds `&`, as PCI IDs do |
| `/model:KEY` | Convert only the one device whose key is given: the INF, the models section and the line number, separated by `\|`, as the last fields of `/devices` give them (`"/model:NETw4x32.INF\|Device.NTx86.5.1\|200"`). The window uses this form |
| `/devices` | List the INF's devices for the target and write nothing: one line each, with the INF, the hardware ID, the install section, the description, the compatible IDs, the models section and the line number, separated by tabs. A device line the INF has commented out is listed with " (commented out in the INF)" at the end of its description. It takes no `/device` or `/model` |

Exit codes: 0, written, and every function the driver imports is there on the target; 1, written, with missing or unchecked functions; 3, written, with other warnings (functions that need an RDC WinWDM option, files the INF names that the folder lacks); 2, nothing written, the reason printed. A "WinWDM option" note naming "WDM 6.00 level" in the report means Setup must be run with that level. On Windows 98 SE and Me, choose "Add WDM 6.00 services (approximate)" on Setup's Reported levels page. On other systems see [the approximate WDM 6.00 option](install.md#the-approximate-wdm-600-option): Windows NT 3.x and 4.0 need the approximate box first, 2000, XP and Server 2003 need `HOSTCTL wdm120 adopt`.

Example, listing devices and selecting one for Windows Me:

1. `INFCONVC Driver /os me /devices` lists the devices in the driver folder. Find the hardware ID shown in Device Manager.
2. `INFCONVC Driver /os me "/device:HARDWARE_ID" /out Driver-Me` converts just that device. Replace `HARDWARE_ID` with the ID from the list. Keep the quotes around IDs containing `&`.
3. Check the report for missing functions and installation steps.

## What the output folder holds

- The converted INF, under its own name.
- Every file the converted INF installs for the chosen system and bitness, copied unchanged, in the same subfolders as in the driver folder; files for another bitness or system are not copied and are listed as skipped.
- A vendor INF's `[SourceDisksNames]` path field may begin with one backslash or slash to indicate the root of the driver folder, as in `1=Disk,,,\i386`. The converter refuses and reports a second leading separator, a drive, a UNC path, or `..` that would leave the folder.
- For Windows 95, 98 and Me, the converter drops the catalog line and omits the catalog from the output folder. For NT targets, including Windows 2000 and later, the converter keeps the applicable catalog line and copies the catalog.
- For Windows 95, 98 and Me, a file whose name is not an 8.3 name (for example `rtump62x86.sys` or `RtNicProp32.dll`) is written under an 8.3 name (`RTUMP62X.SYS`, `RTNICPRO.DLL`), and the converted INF names it so everywhere: its copy lists, `[SourceDisksFiles]` and the driver values Windows loads it by. The setup engine of these systems finds a source file only by its 8.3 name and otherwise asks for the disk again and again. The report lists each name given (rule W23). A registry value (`AddReg`, a plain or expandable string) that is such a file's name, or a path ending in it, is given the 8.3 name too, in its last component only, so that a driver reading the file by that value finds it; the report lists each such change (rule W23). A registry value is rewritten only when the whole value, or the last component of a path, equals the long name. Other forms are left as they are: command lines with arguments, names inside longer text, names with non-ASCII letters and values of other types. Some of these forms get no W23 warning, so check such values by hand.
- `INFCONV.TXT`, the report: each change made to the INF and why, the files copied, missing and skipped, the functions found missing, and the steps to install.
- `INFCONV.LOG`, the detailed log of the run, for a bug report. It is written even when the run fails, as far as it got.

**Limit:** an INF can name several `AddReg` lists through one string of `[Strings]`, such as `AddReg=%Lists%`. The converter reads such a string as `HOSTCTL` does. It can miss a list if the string has another string inside it, or if you use `/unicode` and the string is in a section for one language, such as `[Strings.0409]`. In these cases write the names of the lists into the `AddReg` line before you convert.

## Signatures

Windows 95, 98 and Me do not check driver signatures. Their setup engine asks for a catalog if the INF names one. NT 3.x and 4.0 do not check driver signatures. The vendor's catalog no longer matches the converted INF. Windows 2000, XP and Server 2003 warn that the driver is not signed and install it when you accept. (Later systems are outside this kit: 64-bit Windows from Vista on loads a driver only with a signature they accept: a driver file with its own embedded signature keeps it, since the tool does not change driver files, but one signed only through the catalog needs test signing turned on and a test signature, which this tool does not make.)

## The function check

The converter checks each copied driver's imports against the running NT system when it is the target, the kit's catalogs for the selected Windows version, and the exports RDC WinWDM can provide at the selected WDM level. A function looked up by the driver at run time is outside this check. For a target without a catalog, such as XP x64 or Server 2003, run the converter on that system to check its exports.

## Licensing

The tool converts files on your computer. RDC WinWDM ships no vendor driver and no changed vendor file.
