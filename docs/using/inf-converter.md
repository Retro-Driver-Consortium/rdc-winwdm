# RDC INF Converter: converting a newer driver's INF

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The design is design record 0111.

A driver package made for a newer Windows often has an INF that an older Windows does not read: its device list sits in a section marked for Windows XP or 7, it names folders and system INFs the older system lacks, or it is written in a form the older setup engine does not take. RDC INF Converter rewrites a newer driver INF so older Windows can attempt to install it: it writes a copy of the package with the INF rewritten for the Windows you choose. It also reports which of the driver's imports rdc-winwdm provides for the selected Windows version. It never changes the original folder and it installs nothing.

It runs on every system RDC WinWDM supports: Windows NT 3.1, 3.50, 3.51 and 4.0, Windows 95, 98, 98 Second Edition, Me, 2000, XP and Server 2003, x86 and x64.

## The programs

- `INFCONV.EXE`: started with no arguments it opens its window; started with arguments it runs the command-line form, without a window.
- `INFCONVC.EXE`, beside it: the command-line form as a console program. Use it in batch files and on systems before Windows XP, where `INFCONV.EXE` cannot write to the console it was started from.

Both programs are at the top of the RDC WinWDM kit, and run from there with nothing installed. Setup also installs both in the kit's folder, `WINWDM` in the Windows folder, on every system, and adds **RDC INF Converter** to the RDC WinWDM group: the Start menu's Programs, RDC WinWDM on Windows 95 and later and on NT 4.0 with Explorer, and the RDC WinWDM group in Program Manager on Windows NT 3.1, 3.50 and 3.51 and on NT 4.0 installed with the NT 3.x wizard. Setup puts no shortcut on the desktop. On Windows XP and Server 2003 x64 the installed program is the same x86 program, which runs as a 32-bit program. Uninstall removes both programs and the item. ([Installation](install.md).)

## Using the window

The window on Windows XP x64, with **Bind through the WKN6 loader** ticked:

![RDC INF Converter on Windows XP x64](../images/usage/infconv-xp-x64.png)

1. Start RDC INF Converter. Either:
   1. open the Start menu, then Programs, RDC WinWDM, RDC INF Converter (in Program Manager, open the RDC WinWDM group and double-click RDC INF Converter); or
   2. run `INFCONV.EXE` at the top of the unpacked kit.
2. Under Driver folder, choose the folder that holds the driver's INF and files (Browse; on NT 3.x pick any file in that folder).
3. Check the target system and bitness. They start as the system the tool runs on. For a package for another computer, change them as needed. Convert a `/WKN6` package on the system it is for. **Bind through the WKN6 loader** is offered only when the target system and bitness match the running system, because the converter copies this system's `WKN6.SYS`.
4. Leave the output folder as proposed (a new folder beside the driver folder) or give another, empty one: type it, or use the Browse button beside it. A folder that does not exist yet is made when you convert. Once you have chosen an output folder, changing the target system or bitness keeps it.
5. To convert only some of the INF's devices, press List devices. The list shows every device the INF gives the target system, all selected. Select the ones you want (Ctrl+click adds one, Shift+click a range), or type part of a name or ID under Find and use All or None on the devices shown. This computer's selects the devices this computer has; when the target is this system, the ones found there now are selected for you. Devices the system only remembers from before are named "previously enumerated" and are selected only when you press This computer's and none is found there now; when neither kind is found, nothing is selected. Exactly the devices selected are converted; with every device selected the whole INF is converted.
6. Press Convert.
7. Read what was done and the warnings. If the list of missing functions is not empty, the driver uses functions that the target system and RDC WinWDM do not provide there; it may not load. Copy list puts the names on the clipboard, for a bug report.
8. Install from the output folder: on Windows 95, 98, Me, 2000 and XP with the Add Hardware wizard or Have Disk (on 98 and Me, search a location first: see [NDIS 6 network adapters](#ndis-6-network-adapters)). For network drivers on the 98 family in v1.3: on Windows 98 Second Edition, network adapters with converted drivers do not work yet, so do not install a converted network driver there; on Windows Me, prefer a Windows 7 driver (PCI and USB adapters), as a converted NDIS 5 driver is adopted but no traffic has been shown; on Windows 98 First Edition, use a compatible vendor NDIS 5 driver through the `WKN50F.SYS` supplement. Other drivers: on NT 3.x and 4.0 with the `HOSTCTL install` command the report gives (see [the WDM driver host](wdm-driver-host.md)), and for a network driver add the WINWDM network adapter as [the NDIS page](ndis.md) says.

"Keep Unicode text" keeps the INF's text in every language and writes the INF in Unicode. It is for Windows 2000, XP and Server 2003 only. Without it the INF is plain ASCII, which every setup engine reads the same way; letters and signs ASCII lacks are written as their nearest ASCII form, and each one is listed in the report.

Choosing devices matters most on Windows 95, 98 and Me: their setup engine reads INFs of about 60 KB at most, and a package for many devices (an Intel wireless package lists 276 IDs in 182 KB) is far larger. With one device chosen, the converted INF holds only that device and what it uses.

### Devices the INF has commented out

<!-- Draft wording for the maintainers, including the list's " (commented out in the INF)" ending. -->

Some vendor INFs carry a device's line commented out (a `;` in front of it) although the driver supports the device; Realtek's Windows 7 USB Ethernet package 7.61.20 does so for the RTL8157 (`USB\VID_0BDA&PID_8157`). List devices shows such a line too, when no other line of the INF carries its ID, its description ending in "(commented out in the INF)". When you choose it in the list, or name its hardware ID with `/device:` and no other line of the INF carries that ID, the converted INF has the line enabled, as if the `;` were not there, and the report says so in a line starting `S10`. Nothing else changes: the vendor's own INF is not touched, an INF without such a line converts exactly as before, and the line is enabled only when you choose that device. A commented-out line is taken only from a device list the INF's `[Manufacturer]` section names, and only in the form `description = install section, hardware ID[, compatible IDs]`.

### NDIS 6 network adapters

For an eligible x86 NDIS 6 Net miniport (PCI or USB) on Windows Me, choose `/os me` with `/arch x86`. On Windows 98 Second Edition (`/os w98se`), network adapters with converted drivers (Windows 7 or NDIS 5, USB or PCI/PCIe) do not work yet in v1.3; the converter still writes the INF, but do not install it there. On Windows Me, USB Wi-Fi adapters with Windows 7 drivers work (the real T2UB Nano on kit 11; see [Known limitations](known-limitations.md) for the start-up pause, first scan and shutdown notes); on 98 Second Edition a real T2UB Nano stopped Windows at start-up with a fatal exception 0E after Update Driver, Adopt network adapters and a restart; support there comes in a later release. Install the kit's optional NDIS layer and restart before installing the converted INF. In Found New Hardware, choose **Search for the best driver for your device**, tick **Specify a location**, give the converted folder and let Windows find the converted INF by the adapter's hardware ID (on Windows Me, choose **Specify the location of the driver (Advanced)** first). **Display a list of all the drivers** with **Have Disk** lists the converted models too: for Windows 98 Second Edition and Me the converter leaves out a vendor INF's `[ControlFlags]` line `ExcludeFromSelect` and reports it as S8 (TP-Link's Archer T2UB Nano package and Realtek's `Netrtle.inf` have one). The converted INF copies the vendor SYS to Windows `SYSTEM` and registers the kit's `WKN6ADPT.DLL` NetDi hook for that device. The hook uses the SHA-256 in the device's `Ndi\WkN6Adopt` value to verify the copy and adopts the adapter during the wizard. Adoption uses at most the one normal install restart of Found New Hardware and needs no additional restart, user command or interactive repair. If the converter report lists wdfldr.sys!KMDF (a KMDF driver), tick **KMDF framework (optional)** in Setup or give `/KMDF=own`; see [kmdf-98-own-route.md](kmdf-98-own-route.md). See the [Route B procedure](ndis.md#route-b-on-windows-98-se-and-me) for HOSTCTL status, release and repair, and for Device Manager removal.

An NDIS 5 miniport built for Windows NT that Windows 98 SE and Me cannot run directly (record 0129's NT form, as Realtek's Rtenic 5.836 and 5.780) gets the same hook with the value `Ndi\WkN51Adopt` (rule W25), whether the INF's own Windows 98 section is kept or an NT section is converted; the NDIS layer adopts the adapter through its routed stub `WKN51R.SYS` during the wizard. In v1.3 such a driver passes no traffic on Windows 98 Second Edition, and on Me it is adopted but no traffic has been shown; for a compatible PCI or PCIe adapter on Me, prefer its Windows 7 driver. See [NT-form NDIS 5 drivers through the INF Converter](ndis.md#nt-form-ndis-5-drivers-through-the-inf-converter).

For Windows 95, choose `/os w95` with `/arch x86` and install the kit's Route A prerequisites first. Select the converted INF in Found New Hardware or Device Manager. The INF writes the physical device's `DevLoader` and `NTMPDriver` binding directly through HKR, using `*WDMKIT` and the installed SYS name. Remove the device through Device Manager. NDIS 5 miniports keep their existing installation steps, including the separate `ndis51 adopt` advisory when applicable.

For an NDIS 6 Net miniport on Windows 2000 x86, or on Windows XP or Server 2003, x86 or x64, tick **Bind through the WKN6 loader** (`/WKN6` on the command line). Install NDIS 6.20 first and convert on the system the adapter is for: the converter copies that system's `WKN6.SYS`, which the NDIS 6.20 component placed, into the converted package, and refuses when it is missing or when the target is not the running system. The converted INF installs the vendor driver under a new name, `rdcwkn6_` and two hashes, and a copy of the loader under a name of its own, `W6` and six letters or digits, and points its service at that copy, which loads the vendor driver. Windows runs one driver file for one service only, so each converted adapter has its own loader copy and several converted adapters can run at once. On XP x64 and Server 2003 x64 the package must have an `NTamd64` section and a 64-bit NDIS 6 driver; only the 64-bit files are copied, and Microsoft's KMDF coinstaller (the `.Wdf` section, its `KmdfService`, its registration and its DLL) is left out, because the kit's own framework serves the driver there. The report lists each change, the loader copy's name and the step: update the adapter's driver in Device Manager, choose Have Disk and select the converted INF. See [the NDIS page](ndis.md#ndis-620-drivers-on-windows-2000-xp-and-server-2003).

After installing a newer kit's NDIS 6.20, convert each adapter package again
and update its driver, because each package keeps the `WKN6.SYS` copy it
received when it was converted.

## The command line

```
INFCONVC <driver folder> [/os ID] [/arch x86|x64] [/out DIR] [/inf NAME] [/report FILE] [/unicode] [/quiet] [/WKN6] [/device:ID | /model:KEY]...
INFCONVC <driver folder> [/os ID] [/arch x86|x64] [/inf NAME] /devices
INFCONVC /?
```

| Option | Meaning |
|---|---|
| `/os ID` | The target system: `nt31`, `nt35`, `nt351`, `nt4`, `w95`, `w98`, `w98se`, `me`, `w2k`, `xp`, `ws03`, `w7`, `w8`, `w81`, `w10`. The default is the running system. `/?` lists them |
| `/arch x86\|x64` | The target's bitness. The default is the running system's. x64 is for XP x64 and Server 2003 x64 |
| `/out DIR` | The output folder. It must not exist or must be empty, and must not be the driver folder or inside it. The default is a new folder beside the driver folder |
| `/inf NAME` | Convert only this INF of the folder; the default is every INF at the top of the folder |
| `/report FILE` | Also write the report to this file |
| `/unicode` | Keep Unicode text (Windows 2000, XP and Server 2003) |
| `/quiet` | Print only the list of missing functions |
| `/WKN6` | Bind an NDIS 6 network driver through a per-package copy of the kit's `WKN6.SYS` loader, taken from the running system once NDIS 6.20 is installed. For `/os w2k` with `/arch x86`, and for `/os xp` or `/os ws03` with `/arch x86` or `/arch x64`, when that is the running system; refused for any other target, without the installed loader, and for a driver that is not an NDIS 6 miniport of the target's bitness |
| `/device:ID` | Convert only the devices that carry this hardware or compatible ID (case does not matter), in every INF of the folder. Repeat it for more devices. An ID that no device of the INF carries stops the run, and nothing is written. An ID that only a commented-out device line carries enables that line ([above](#devices-the-inf-has-commented-out)). If an INF that is converted includes another INF of the folder, that one is converted whole. Quote the argument when the ID holds `&`, as PCI IDs do |
| `/model:KEY` | Convert only the one device whose key is given: the INF, the models section and the line number, separated by `\|`, as the last fields of `/devices` give them (`"/model:NETw4x32.INF\|Device.NTx86.5.1\|200"`). The window uses this form |
| `/devices` | List the INF's devices for the target and write nothing: one line each, with the INF, the hardware ID, the install section, the description, the compatible IDs, the models section and the line number, separated by tabs. A device line the INF has commented out is listed with " (commented out in the INF)" at the end of its description. It takes no `/device` or `/model` |

Deferred to a later release: the converter also accepts `/os vista`; Vista is not supported in v1.3.

Exit codes: 0, written, and every function the driver imports is there on the target; 1, written, with missing or unchecked functions; 3, written, with other warnings (functions that need an RDC WinWDM option, files the INF names that the folder lacks); 2, nothing written, the reason printed.

Example, one device of a large wireless package for Windows Me (Intel's Windows 7 driver package for the 4965AGN, which goes through [route B](ndis.md#route-b-on-windows-98-se-and-me)):

1. `INFCONVC Wireless /os me /devices` lists the devices; find the line with your card's ID (Device Manager shows it).
2. `INFCONVC Wireless /os me "/device:PCI\VEN_8086&DEV_4229&SUBSYS_11018086" /out Wireless-Me` (the quotes keep the command interpreter from reading `&` as a command separator)
3. Read the warnings, then install as the [route B steps](ndis.md#route-b-on-windows-98-se-and-me) say. (For an NDIS 5 driver, a report line "possible NDIS 5.1 registration" points to WKN51 adoption, which on Me is adoption only in v1.3: see [NDIS 5.1 drivers on Windows 98 Second Edition and Me](ndis.md#ndis-51-drivers-on-windows-98-second-edition-and-me).)

Example, preparing a Windows XP network driver for Windows NT 4.0:

1. `INFCONVC RTL8152 /os nt4 /out RTL8152-NT4`
2. Read the warnings and the missing functions it prints.
3. `HOSTCTL install rtuxp32 RTL8152-NT4\rtux86xp.sys /inf RTL8152-NT4\rtuxp.INF`, as the report says.

## What the output folder holds

- The converted INF, under its own name.
- Every file the converted INF installs for the chosen system and bitness, copied unchanged, in the same subfolders as in the driver folder; files for another bitness or system are not copied and are listed as skipped.
- A vendor INF's `[SourceDisksNames]` path field may begin with one backslash or slash to indicate the root of the driver folder, as in `1=Disk,,,\i386`. The converter refuses and reports a second leading separator, a drive, a UNC path, or `..` that would leave the folder.
- The vendor's catalog, copied, although it no longer matches the changed INF (see below).
- For Windows 95, 98 and Me, a file whose name is not an 8.3 name (for example `rtump62x86.sys` or `RtNicProp32.dll`) is written under an 8.3 name (`RTUMP62X.SYS`, `RTNICPRO.DLL`), and the converted INF names it so everywhere: its copy lists, `[SourceDisksFiles]`, `CatalogFile` and the driver values Windows loads it by. The setup engine of these systems finds a source file only by its 8.3 name and otherwise asks for the disk again and again. The report lists each name given (rule W23). A registry value (`AddReg`, a plain or expandable string) that is such a file's name, or a path ending in it, is given the 8.3 name too, in its last component only, so that a driver reading the file by that value finds it; the report lists each such change (rule W23). A registry value is rewritten only when the whole value, or the last component of a path, equals the long name. Other forms are left as they are: command lines with arguments, names inside longer text, names with non-ASCII letters and values of other types. Some of these forms get no W23 warning, so check such values by hand.
- `INFCONV.TXT`, the report: each change made to the INF and why, the files copied, missing and skipped, the functions found missing, and the steps to install.
- `INFCONV.LOG`, the detailed log of the run, for a bug report. It is written even when the run fails, as far as it got.

## Signatures

The changed INF no longer matches the vendor's catalog. Windows 95, 98 and Me, and NT 3.x and 4.0, do not check driver signatures. Windows 2000, XP and Server 2003 warn that the driver is not signed and install it when you accept. (Later systems are outside v1.3: 64-bit Windows from Vista on loads a driver only with a signature they accept: a driver file with its own embedded signature keeps it, since the tool does not change driver files, but one signed only through the catalog needs test signing turned on and a test signature, which this tool does not make.)

## The function check

The tool reads which functions each copied driver file imports and looks each up for the target: in the system's own export tables (read from the running system when it is the target, else from the tables RDC WinWDM carries for Windows NT 3.1 to 4.0, 95, 98, Me, 2000 and XP x86) and in what RDC WinWDM supplies there, by default or with an option (the approximate WDM 1.20 option, the WDM 6.00 level, the NDIS layer, NDIS 6, the NDIS 5.1 adoption step). With **Bind through the WKN6 loader** (`/WKN6`), the functions `WKN6.SYS` binds itself count as supplied and are listed as "WKN6.SYS loader": the NDIS 6 functions of its layer and the kernel functions of its WDM 6.00 table. Functions a driver looks up while it runs are not imports and are not checked. For a system with no table here (XP x64 and Server 2003, x86 and x64) run the tool on that system to check.

## Licensing

The tool converts files on your computer. RDC WinWDM ships no vendor driver and no changed vendor file.
