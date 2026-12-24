# 0197 - Install and uninstall drivers from RDC WinWDM Info and RDC INF Converter

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** accepted for 1.8. The maintainers approved the layout of section 2 and answered the three questions of section 8. They also approved every text of section 7.

Roadmap tasks 7.24 (Info installs and uninstalls drivers) and 7.11 (RDC INF Converter installs the converted driver). Builds on records [0111](0111-inf-converter.md) (the converter), [0170](0170-info-on-every-system.md) (Info), [0177](0177-upgrade-in-place.md) (Setup's upgrade), 0181, section 15 (the automatic sound connection) and [0190](0190-host-before-keyboard-and-pointer-classes.md) (the driver host at the start of Windows).

## 1. What a person does

Today the converter writes a folder and stops. On NT 3.1 to 4.0 the person then types `HOSTCTL` commands. In 1.8 nobody has to type.

**Install, from either program:**

- Info: tab Drivers, **Install...**, choose the driver's INF file. Info converts it by itself.
- RDC INF Converter: **Install...** beside Convert, after a conversion for this Windows. It opens the same page of Info.

The page shows what will be installed. **Install** starts it. Choosing the INF file, not a folder, saves a step and works with NT 3.1's file window, which cannot pick a folder.

**Uninstall:** Info, tab Drivers, choose the driver, **Uninstall...**, confirm.

| System | Install | Uninstall | Who does the work |
|---|---|---|---|
| NT 3.1, 3.50, 3.51, 4.0 | Install..., choose the INF, Install, restart | choose, Uninstall..., Yes, restart | RDC WinWDM alone |
| 2000, XP, Server 2003 (32-bit) | the same; Windows shows its own warning about an unsigned driver; a restart only when Windows asks for one | the same | Windows' own installer, started by Info |
| 98, 98 SE, Me | Install..., choose the INF, then follow the steps Info shows in Device Manager | follow the steps, then Finish | the person, in Windows' own windows |
| 95 | the same; on the first release after a restart, in the window that Windows opens | the same | the person, in Windows' own windows |
| XP x64, Server 2003 x64 | as on 98 | as on 98 | the person, in Windows' own windows |

**The restart on NT.** The driver host reads its list of drivers when it starts, and since 1.7 it starts with Windows. So a new driver needs one restart. The exception is a computer where the host does not run, for example NT 3.x before its first driver: there Info starts the host, looks at what the host reports about the driver, and says whether it runs (question 1091).

**Why Windows' own windows on 95, 98 and Me.** The installer of these systems is 16-bit code (`SETUPX.DLL`) that a 32-bit program cannot call directly. A helper for it would be new code to be tried on each of the five systems, where a mistake can leave a device without a driver. In 1.8 Info does everything around it: it converts, puts the files where Windows can read them, says what to press, and opens Device Manager (question 1090). On the x64 systems Windows refuses these calls from a 32-bit program, and Info and `HOSTCTL` are 32-bit.

## 2. The windows

The layout is the maintainers' choice (maintainers: "Approve the layout (Recommended)").

The one-page window of Info on NT 3.1 to 4.0 and 95 gets a third tab, **Drivers**, between Summary and Audio. The list moves there from Summary. It is a list box of `USER32`, with tab stops, so it needs no common controls and works on NT 3.1. The box below it has the lines that Info shows for a driver today. Install and Uninstall stand below it, on the page itself: four buttons in the bottom row would not fit with large fonts.

The window is 80 average characters wide and 25 lines high, less where the screen is smaller. At 640x480 on NT 3.1, a line of 16 pixels leaves, after the title, the tabs and the buttons, 12 to 14 lines: 6 for the list, 4 for the details, 2 for the buttons. The list and the details scroll. With larger fonts the details shrink first, to 2 lines, then the list.

```
+-RDC WinWDM Info 1.8----------------------------------------------------+
| Drivers                                                                |
+-----------+------------------------------------------------------------+
|           |  Driver information                                        |
|  [icon]   |  [ Summary ][ Drivers ][  Audio  ]                         |
|           |  Drivers that use RDC WinWDM:                              |
|           |  +------------------------------------------------------+  |
|           |  | HDA      High Definition Audio     Running           |^ |
|           |  | ICHAUD   Intel AC'97 Audio         No device found   |  |
|           |  | TESTDRV  Test driver               Not finished      |v |
|           |  +------------------------------------------------------+  |
|           |  | Image:     C:\WINNT35\System32\drivers\HDA.SYS        |^ |
|           |  | Binding:   hosted by WDMHOST.SYS, service HDA        |  |
|           |  | Status:    loaded, devices: 1                        |v |
|           |  +------------------------------------------------------+  |
|           |  [ Install... ] [ Uninstall... ]                           |
+-----------+------------------------------------------------------------+
|                                            [ Refresh ] [  Close  ]     |
+------------------------------------------------------------------------+
```

After the INF is chosen the same window shows the page below. It is not a second window. The choice in the middle is there only when the package has more than one driver.

```
|           |  Install a driver                                          |
|  [icon]   |                                                            |
|           |  This package has more than one driver. Choose one:        |
|           |  +------------------------------------------------------+  |
|           |  | HDA      High Definition Audio                       |  |
|           |  +------------------------------------------------------+  |
|           |  +------------------------------------------------------+  |
|           |  | Driver:  High Definition Audio (HDA)                 |^ |
|           |  | Files:   HDA.SYS                                     |  |
|           |  | Device:  found on this computer                      |  |
|           |  |                                                      |  |
|           |  | The driver will start with Windows. If Windows does  |  |
|           |  | not start afterwards, press the space bar when       |  |
|           |  | Windows NT offers it during the start, and choose    |  |
|           |  | Last Known Good.                                     |v |
|           |  +------------------------------------------------------+  |
+-----------+------------------------------------------------------------+
|                                            [ Install ] [ Cancel ]      |
```

The lower box scrolls, so warnings and long names always fit. A warning stands between Device and the last paragraph. The page is the confirmation: there is no second question. When the work is done the window goes back to the list, with the new driver selected and the result in a message box. Uninstall asks in a message box, with **No** as the default when the driver came from another program.

**98, Me, 2000, XP and Server 2003** have Info's other window. Its Drivers tab gets the same list above the report, for the drivers that Info installed, and the same two buttons. Adopt and Release stay as they are.

**The steps on 95, 98, Me and x64** are shown on the page of the second sketch, with the folder's path in a read-only field that can be copied, and the buttons **Device Manager**, **Finish** and **Cancel**. Info's window stays open beside Device Manager. Info remembers the prepared driver: after a restart the list shows it as **Waiting for Windows**, and choosing it opens the steps again. **Finish** looks in the registry whether Windows now uses the driver, or no longer uses it, and says so. It does not take the person's word for it.

**The converter** gets one button. It is grey until a conversion for this Windows has succeeded. On the 640x480 screen the row has room: the note beside Convert starts further right and is cut at its edge as today.

```
|              [  Convert  ] [ Install... ]  Devices listed: 3. The s... |
```

It starts the installed `INFO.EXE` with `/install "<output folder>"`. So there is one confirmation, one result and one text for each case. When RDC WinWDM is not installed, the button says so. The folder holds only the devices that were chosen in the converter. A conversion with warnings can be installed, and Info shows them; one that wrote nothing cannot. `INFCONVC /install` does the same work without a window; giving the switch is the confirmation. It needs a package with one driver, and on 95, 98, Me and x64 it prepares the folder and prints the steps.

**One driver of several.** `HOSTCTL` gives a driver every device ID of its INF. So for a package with several drivers Info asks the converter for the list of devices, groups them by driver, and converts only the lines of the chosen one (`/model`, record 0111, rule S9). A converted package with one driver is taken as it is.

## 3. One engine

The engine is `HOSTCTL.EXE`, the one in the installed kit's `HOST` folder, beside the `WDMHOST.SYS` and `WDMWAVE.DLL` it needs. Info runs it hidden, as the Audio page runs the other copy today. A failure in it cannot take the window down, and closing Info does not stop it halfway. The engine itself holds the three locks until its last commit: the one of the two Setups, the one of the driver settings, and the one for how the host starts.

**The `HOST` folder on NT 3.1, 3.50 and 3.51.** Explorer Setup on NT 4.0 installs it already. The Program Manager wizard did not: until now `HOSTCTL install` ran from the unpacked kit. It now places the four files an install needs, `HOSTCTL.EXE`, `WDMHOST.SYS`, `WDMWAVE.DLL` and `STREAM.SYS`, refreshes them at an upgrade like its other files, and Uninstall removes them with the folder. The name of a file does not say whose it is: `NAME.ID` beside each one has the size and SHA-256 that Setup placed, and `NAME.IDN` those of the next one while an upgrade replaces it. Both side files are made in the kit's folder and moved in whole. An upgrade refuses before it changes anything when a name has another program's file. Uninstall leaves such a file and says so. The exception is an upgrade or a repair over a name that Setup recorded itself: it puts back the kit's file there, also when the content has changed since, because a damaged kit could not be repaired otherwise.

**Working folders.** Each install or uninstall of Info or `INFCONVC /install` makes a folder of its own under Windows, `RDCDRV.000` or the next free number, and removes only that one. When the end of a program that it started is not known, the folder stays.

**What is used as it is:** the INF reader and the rules for data files; the copy through a staged file, a flush and a move; the settings import; the automatic sound connection and its removal; the lock against a second install; early start; the last commit of the registry. The commands stay: `HOSTCTL install NAME SYSFILE /inf INF` and `HOSTCTL remove NAME`.

**What is new in it:**

- `install ... /record` works in the order of section 4, checks each registry write, writes a record and never replaces a file (below). `remove NAME /files` takes such a driver out with its files. Info and the converter use only these two forms.
- The forms people type today stay exactly as they are: they replace a driver's file, and driver authors rely on that.
- `/record` does not refresh `WDMHOST.SYS`. That is Setup's work, which has the protection for a PC that starts from USB. When the service's file is not the kit's, the install is refused and names Setup. It is the same for `WDMWAVE.DLL`, which Setup has refreshed already, but for one of an earlier RDC WinWDM that no entry names: that one is replaced. A file of that name that is not of RDC WinWDM never is, by any command, its new copy is staged in a new file with a name from Windows, and the old one is moved to a free name; a file already beside it is never touched. The content says whose it is: every `WDMWAVE.DLL` of RDC WinWDM has the name of the driver host's device in it. A list of the releases' hashes would refuse a kit that is not on it.
- `remove ... /foreign` is for a driver without a record, after Info's other question. Each form refuses a driver of the other kind, which can only have come there after the question.
- `winmm take WAVE` gives NT 3.1's one wave entry to the new driver, only from the driver WAVE that the person was asked about, and is on the disk before it says so.
- `/result FILE` writes a code and names for Info, so that Info never reads the sentences meant for a person. The exit codes stay.
- On 2000, XP and Server 2003, 32-bit: a command that calls `UpdateDriverForPlugAndPlayDevices` for the device IDs of the INF that are present, and one that removes these devices and the INF again.

**The record** is a key for each driver under `HKLM\Software\WdmKit\Installed`. On NT 3.1 to 4.0 it has the title and, for each file, its name, size and SHA-256 and whether it was there before. It is not in the control set: after Last Known Good the driver's key is gone and the record is still there, so the file can be found and removed. The driver's own key has the value `Record`. A driver without it, on or off, is another program's, but for a key that has no settings yet, even when an old record of the same name is left: `HOSTCTL remove NAME`, as people type it, deletes the key alone. **A record whose driver is off or missing is an unfinished one,** and that is what the list shows. On the other systems the record has the prepared folder and, once Windows has installed the driver, the name of the INF that Windows itself notes for the device (`InfPath`).

**What uninstall removes on NT:** the driver's key and settings; the sound and MIDI entries when it was the last sound driver, with the earlier entry put back, as `HOSTCTL remove` does now; and each file that is in the record as placed by us, still has the recorded content, and is named by no other record, no other driver of the host and no other service, by its long or its short name. It is read and deleted through one handle, so that nobody can put another file under the name in between. What cannot be read counts as in use. Every other file stays and is named. `WDMHOST.SYS`, `WDMWAVE.DLL` and `STREAM.SYS` belong to the kit and stay. The host's own notes about the device (its `Devices` key and saved volumes) stay, as today.

**Special cases:**

| Case | What happens |
|---|---|
| A driver file of that name is there with the same content | It is used, recorded as there before, and never deleted. If this driver's own unfinished record says that we placed it, it stays ours |
| It is there with other content | Refused before anything is changed. The engine never replaces a file, and moves a new one into place only while the name is free |
| The same version is installed and on | Refused: there is nothing to do, and a failure halfway could not put the working one back |
| Another version of the same driver is installed | Refused: uninstall, restart, then install. Last Known Good would otherwise find the old settings with the new file, and could not help if the new one stops Windows. After an uninstall the same name is refused until the restart; a volatile key remembers it |
| The driver was installed by hand, by an earlier version or by another program | It is in the list. Uninstall first says that, then removes the key and the sound entries and leaves the files (question 1092). |
| The driver runs | Install and Uninstall both work; the running driver goes on until the restart. The file is not held open by the host |
| Windows starts from a USB disk through the driver host | Refused, both ways |
| No administrator rights | Info asks the Service Control Manager for the right to create a service, which works before the host is installed too. If that is refused the buttons are grey and a line says why. The engine checks again |
| Setup or Uninstall is running | Refused, both ways, by the lock that the engine and the two Setups share |
| The host is turned off (`Start` 4) | Refused, with a line that says so |
| The driver needs functions that are missing here | A warning with the first names from the converter's report. The person may go on |
| The package has the driver compressed (`HDA.SY_`) | Expanded with Windows' own `LZ32.DLL`. A driver inside a cabinet is refused |
| NT 3.1: another sound driver has the one wave entry | Info asks whether to use the new one. On Yes the engine takes the entry and records it as its own, so that Uninstall puts the other one back |

**On 2000, XP and Server 2003** (the exact calls, their partial failures and their retry are settled in slice 6, before its code) the device must be present, or the install is refused. Administrator rights are checked in the token, as for Adopt. Windows may update several devices with the same ID at once. So after the install the engine reads which devices now name the new INF, and records that INF. A failure after the first device leaves what Windows did, and is shown. Uninstall names every device it will remove, gives an adopted driver back first, then removes the devices, then the INF, and stops at the first failure; the record stays, so it can be tried again. The driver file and the service entry stay, as after Windows' own uninstall.

**The INF that Windows keeps** (95 to Server 2003). If only the device is removed, Windows finds it at the next start and installs the driver again. So Uninstall also removes the INF, but only when it was not there before Info's install, its content is unchanged, and no other device names it. Otherwise it stays and Info says that Windows may install the driver again. XP and Server 2003 have a call for it (`SetupUninstallOEMInf`). On 95, 98, Me and 2000 it is the deletion of the file, done only if the readings of section 6 show that it is safe and name the exact copy and its users. Slices 5 and 6 begin with that.

**The prepared folders** on 95, 98, Me and x64 are `RDCDRV\1`, `\2` and so on under the Windows folder: every name has at most 8 characters, which Windows 95 needs. They are outside the kit's folder, since Setup wants that one empty. A folder stays until its driver is uninstalled, also when RDC WinWDM is removed, because Windows may ask for the files again. On NT 3.1 to 4.0 the working folder of section 3 goes after the install.

## 4. When something fails or the power goes (NT 3.1 to 4.0)

The rule: **the driver is turned on last and turned off first.** The host loads no driver whose `Start` is 4; that exists today. Turning it on is one single value, so it cannot be half done.

Install:

1. Check everything, and take the locks. Nothing is changed.
2. Write the record with the list of files, and whether the host has to be installed. Commit.
3. If it has, install it as `HOSTCTL host register` does, with Setup's saved settings and early start. A run after a cut sees that in the record and does it again. Any other host stays as it is.
4. Copy each new file under a temporary name, flush it, move it to its free name, and flush the volume. `STREAM.SYS` too, when the driver needs it; a failure stops the install.
5. Write the driver's key, `Start` 4 first, then its settings. Commit.
6. Sound driver: write down which sound entries will be made (`WinMMAuto`), commit, make them, commit. `HOSTCTL` commits in the function that writes `WinMMAuto`, before and after the write, so the order holds in both directions.
7. Set `Start` to 3. Commit. Only now is success reported.

Uninstall:

1. Set `Start` to 4 and take away the driver's sound mark. Commit.
2. If no other sound driver is left: put the sound entries back, commit, then clear `WinMMAuto`. A failure stops here.
3. Delete the driver's key. Commit.
4. Delete the files that may go and flush the volume.
5. Delete the record. Commit. Only now is success reported.

"Commit" is `src/include/wkhiveflush.h`: both registry files, then Windows' volume. Today it returns no result, and `HOSTCTL` does it after its answer is fixed. The engine does it before it answers and checks each part.

**After a cut** the driver is either off or complete. The list shows **Not finished** for a record whose driver is off or missing. Install and Uninstall both work from every such state, so there is no repair mode and nothing runs by itself. The worst that stays is a temporary file in the drivers folder.

**The risk that remains.** While Windows writes a registry file that has just grown, a cut can damage it and its copy, and then NT does not start. That is so for every program that writes the registry. The commit makes this time as short as it can be; in the readings for 1.7 on NT 3.1 it brought 19 damaged disks of 60 down to 0 of 142. The record cannot promise more.

Read on NTFS with the converted `HDA.INF`, a new layer on the disk about every 0.15 s to 0.6 s, each read as the loader reads it:

| System | Disks that do not start |
|---|---|
| NT 3.1 | Three times in two installs: 1.35 s and 0.15 s in the first, 1.5 s in the second. The layers slow the guest, so the real times are shorter |
| NT 3.51 | None in two installs; one disk in the third, where the cut fell inside the write of one file record |
| NT 4.0 | None in three installs |

`HOSTCTL` copies the settings of every model in the INF. For this INF the SYSTEM file grows by about 280 KB. NT 3.1 writes SYSTEM, then SYSTEM.ALT, and the new lengths of both reach the disk only with the flush of the volume after them. From the first byte of SYSTEM.ALT until that flush neither file is whole. Fewer commits do not help, as the one large growth is the problem. FAT, NT 3.50 and Uninstall have not been read this way.

Two ways to make the time shorter, neither tried:

1. **Copy only what the computer needs:** the settings of the models that are in the computer, not of every model in the INF. The growth then falls to a few KB. A card added later needs its settings copied then, by Info or by the host, and where the devices are not known (before the host first runs) all have to be copied as now. This is the better way, as it makes the growth itself small.
2. **Make the room first:** write one dummy value of the size needed, commit, delete it, then write the settings into the free room, which makes no file longer. The commit of the dummy value has the same window. It helps only if one large write is much faster than the many small ones, and the size has to be known before. It has to be measured first.

**After a failure without a cut** the engine runs the steps of Uninstall and says that the driver was not installed. If that fails too, the record stays and the list shows Not finished. If the last commit of an install fails, the engine turns the driver off again. If even that cannot be saved, the person is told that it is not known whether the driver will start.

**Two limits.** If another installer puts a file with exactly the same content under the same name in the moment between the check and the move, and the power goes right then, the file counts as ours. And a driver that is still running when it is uninstalled can no longer open its data files until the restart.

**Two private marks can be copied.** Both cases below need a stranger's file that copies our own private marks: a `WDMWAVE.DLL` that contains our device string, or an exact-format receipt inside WINWDM's own folder. Such a DLL is taken for one of RDC WinWDM and replaced, and such a `NAME.IDN` for Setup's, so that it and a file it describes can go. Setup protects against accidents, not against a forger who can already write there, and nothing gets worse than in 1.7. A record that only Setup writes would close both: the hash of each `WDMWAVE.DLL` it installs, with the hashes of the released ones, and the content of each receipt before it is made.

**An old fault, to be fixed as a task of its own.** When a program holds `WDMWAVE.DLL`, HOSTCTL moves it aside and then puts the new one in its place, as in every released kit. A cut between the two moves leaves none: Windows starts, but programs have no sound until HOSTCTL or Setup runs again.

**A driver that stops Windows.** Nothing can prove that a driver is good. Its key is part of the control set, so Last Known Good brings back the set without it, as long as no one has logged on since the restart. The page says how. This is read on NT 3.1, 3.50 and 3.51 (record 0190, section 9); NT 4.0 is owed. After an uninstall, Last Known Good brings back a key whose file is gone: the host should note that and Windows start, which is owed on all four.

**The gap that 1.7 leaves.** Drivers > Load SYS (`src/gui/vendor.c`) makes a service and reports that Windows accepted the start, without a commit. It gets one after the service and its mark are written and before the driver starts, and Unload SYS one after the service is deleted. The two menu entries stay, for driver authors.

## 5. What 1.8 does not do

- Install by itself on 95, 98, Me and the x64 systems.
- Load or unload a driver in the running driver host without a restart.
- Install a driver for a device that is not connected on 2000, XP and Server 2003.
- Download drivers, install several packages at once, or replace an installed driver by another version in one step.
- Install network drivers as such: they are not supported by RDC WinWDM, and the converter's warning says so.
- Remove the installed drivers when RDC WinWDM itself is uninstalled. That stays as in 1.7.
- Restart Windows for the person.

## 6. The work, in order

Sizes are changed lines, estimated from reading: product code, then tests. NT 3.1 to 4.0 is complete after slice 4.

| Slice | What | Lines | Host tests |
|---|---|---|---|
| 1 | Engine on NT: order, record, `/files`, `/result`, refusals; the commit in `vendor.c` | 700 + 800 | The commands over a registry and disk in memory, stopped at every single write, then Install and Uninstall from each state: the driver is never on while incomplete, no foreign file is ever deleted, and no file is ever replaced. The same with every write failing, and with a failed write followed by a stop during the undoing |
| 2 | Info: the Drivers tab with the list and details, NT 3.1 to 4.0 and 95 | 400 + 250 | The rows and the state words from a made registry; the layout at 640x480 with small and large fonts, no control over another |
| 3 | Info: Install page, Uninstall, results, NT | 500 + 300 | Every result code has its text; the command lines, with blanks and `&` in paths; buttons grey while the engine works |
| 4 | Converter: Install button, `/install` | 150 + 100 | Grey until a conversion for this Windows; the converter run on its own output gives the same INF |
| 5 | 95, 98, Me and x64: preparation, steps, Finish | 350 + 200 | Folder names; only INF copies with the exact content are deleted |
| 6 | 2000, XP, Server 2003, 32-bit | 450 + 250 | The order of calls over a fake installer, each call failing once |
| 7 | Manual: `hd-audio.md`, `inf-converter.md`, `wdm-driver-host.md`, `install.md`, release notes, pictures | text | The checks of the repository |

The altered copies of each test are part of its slice.

**Guest readings (7.24-R and 7.11-R),** on QEMU, WDMHDA the driver:

- NT 3.1, 3.50, 3.51 and 4.0, NTFS first, then FAT: install from Info with nothing typed, restart, sound, uninstall, restart, install another version; the registry and files compared with before. From the converter on NT 3.1 and 4.0. Without administrator rights on 3.51.
- Power cuts at different moments of install and uninstall: NT 3.1 and 3.51 on NTFS and FAT, 4.0 on NTFS. Windows starts each time, and Install or Uninstall then finishes.
- A test driver that stops Windows at its start: Last Known Good on each of the four, then its record uninstalled. Last Known Good right after an uninstall.
- A driver installed by 1.7's `HOSTCTL`, then 1.8 by upgrade: list and Uninstall. On NT 3.1 with another sound driver in place: Yes and No.
- 95 first release and OSR2, 98 SE, Me: the steps as shown, word for word, then Uninstall and two restarts without the driver coming back. 98 first edition once.
- 2000, XP and Server 2003: install, uninstall, with and without the device. XP x64: the steps once.
- A look at every window at 640x480 on NT 3.1, NT 4.0 and 95, with large fonts once.

**Not known yet, read at the start of slices 5 and 6:** the command that opens Device Manager on 95, 98 and Me; the name and folder under which each of them keeps the INF copy; whether `InfPath` names it; whether deleting it keeps the driver away and harms nothing, on 2000 too. Where it does not, Info leaves the INF and says so.

## 7. Every text

"Old" texts exist in 1.7 and stay word for word. Everything else is new. `%s` is a name, `%lu` a number.

### 7.1 Info, Drivers tab

| Where | Text | |
|---|---|---|
| Tab | Drivers | old (98 and later) |
| Above the list | Drivers that use RDC WinWDM: | old |
| Empty list | No driver uses RDC WinWDM. | old |
| Details | the lines Image, Binding, Status, WDM level | old |
| State | Running | new |
| State | Restart Windows | new |
| State | No device found | new |
| State | Failed | new |
| State | Not finished | new |
| State | Turned off | new |
| State | Waiting for Windows | new |
| State | File missing | new |
| Buttons | I&nstall... / Unins&tall... | new |
| List not read | There is not enough memory for the driver list. | old |
| Page not available, started from the converter | The driver cannot be installed because Info could not open its Drivers page. | new |
| No rights | Administrator rights are required to install or uninstall a driver. | new |

### 7.2 Info, installing

| Where | Text |
|---|---|
| File window, title | Choose the driver's INF file |
| File window, filter | Setup information (*.inf) |
| While it is read | Checking the driver... |
| Page title | Install a driver |
| Several drivers | This package has more than one driver. Choose one: |
| Lines | Driver: / Files: / Device: |
| Device | found on this computer |
| Device | not found on this computer |
| Device | not known until Windows restarts |
| Warning | This driver needs functions that are missing here, so it may not work. Missing: %s. |
| Warning | This driver needs the KMDF framework, which is not installed. Run RDC WinWDM Setup again and tick KMDF framework first. |
| Warning | Network drivers are not supported and are not expected to work. |
| NT, last paragraph | The driver will start with Windows. If Windows does not start afterwards, press the space bar when Windows NT offers it during the start, and choose Last Known Good. |
| 2000 and later | Windows may warn that the driver is not signed, because its INF file was changed. |
| Buttons | &Install / Cancel |
| At work | Installing the driver... |
| Done | The driver is installed. Restart Windows to start it. |
| Done, no restart | The driver is installed and running. |
| Done, no device | The driver is installed, but it found no device. |
| Done, did not start | The driver is installed, but it could not start (error %lu). |
| Done, sound, no restart | The driver is installed and running. Close programs that play sound and open them again. |
| NT 3.1 | Another sound driver (%s) is already set up. Use the new driver instead? Uninstall puts the other one back. |
| After No, below the text for done | Windows programs go on using the other sound driver. |
| Sound failed | The driver is installed, but it could not be connected to Windows programs. Uninstall it and install it again to retry. |
| Refused or undone | The driver was not installed. %s |
| Not undone | The installation did not finish. %s The driver is turned off. Install it again or uninstall it. |
| Not saved | Windows could not save the change. It is not known whether the driver will start with Windows. Choose Uninstall before you restart. |
| No answer | The result is not known. Choose Refresh to see the driver's state. |

### 7.3 Info, uninstalling

| Where | Text |
|---|---|
| Question | Uninstall %s? |
| | Files to delete, unless something else uses them or they were changed: %s |
| | Files that stay, because they were there before: %s |
| NT | The driver stops when Windows restarts. |
| 2000 and later | These devices stop working until they get another driver: %s |
| 2000 and later | Windows will find the device again at the next start and may ask for a driver. |
| Not ours | %s was not installed with this program. If another program installed it, use that program to uninstall it. Uninstall it here anyway? Its files stay. |
| At work | Uninstalling the driver... |
| Done | The driver is uninstalled. |
| Done, NT | The driver is uninstalled. Restart Windows to stop it. |
| INF left | Windows keeps its copy of the INF file, because something else may use it. It may install the driver again at the next start. |
| Files kept | These files stay, because something else uses them or they were changed: %s |
| Files left | These files could not be deleted: %s. |
| Failed | The driver was not uninstalled. %s |
| Not finished | The uninstallation did not finish. %s The driver is turned off. Choose Uninstall again. |
| Not saved | Windows could not save the change. It is not known whether the driver will start with Windows. Choose Uninstall again before you restart. |

### 7.4 The reasons at `%s`

- Administrator rights are required.
- RDC WinWDM Setup or Uninstall is running, or another driver is being installed. Close it and try again.
- Another driver is being installed or uninstalled.
- The INF file could not be converted. Open it in RDC INF Converter to see why.
- This INF file has no driver for this Windows.
- The file %s is missing from the driver's folder.
- The driver is inside a cabinet file. Unpack it first.
- Another version of this driver is installed. Uninstall it, restart Windows, then install this one.
- This driver was just uninstalled. Restart Windows first.
- A different file named %s is already in the drivers folder. If nothing else uses it, delete it and try again.
- The WDM driver host is turned off on this computer.
- The WDM driver host is not the one of this RDC WinWDM. Run RDC WinWDM Setup again.
- Windows starts from a USB disk. Drivers cannot be changed in this case.
- The device was not found. Connect it and try again.
- The file %s could not be copied. Is the disk full?
- The package has too many drivers or files, or a name in it is too long.
- The WDM driver host could not be installed (error %lu).
- The sound settings of Windows could not be changed.
- It is not installed any more.
- The report of HOSTCTL.EXE was: %s.
- Windows could not save the change (error %lu).
- Windows reported error %lu.
- HOSTCTL.EXE or INFCONVC.EXE is missing. Run RDC WinWDM Setup again.
- HOSTCTL.EXE or INFCONVC.EXE could not be started (error %lu).
- This driver is installed already.

### 7.5 Info, the steps on 95, 98, Me and x64

| Where | Text |
|---|---|
| Page title | Install a driver |
| First line | The driver is ready. Windows installs it with its own windows: |
| Folder field | Folder: |
| 98, Me | 1. Choose Device Manager below. |
| | 2. Select the device, choose Properties, then Driver, then Update Driver. |
| | 3. When Windows asks where to look, choose Specify a location and type the folder above. |
| | 4. Restart Windows if it asks you to. |
| 95 OSR2 | 1. Choose Device Manager below. |
| | 2. Under Other devices, open the device, then choose Driver, Update Driver, Next, Other Locations. |
| | 3. Type the folder above, press OK, then Finish. If Windows asks for a disk, press OK and type the folder again. |
| | 4. Answer Yes to restart. |
| 95 first release | 1. Restart Windows. A window for the new device comes up. |
| | 2. Choose "Driver from disk provided by hardware manufacturer" and press OK. |
| | 3. Type the folder above and press OK. |
| | 4. Answer Yes to restart. |
| | If no window comes up: open Control Panel, System, Device Manager, remove the device, and restart again. |
| x64 | 1. Choose Device Manager below. |
| | 2. Right-click the device and choose Update Driver. |
| | 3. Choose Install from a list or specific location, and type the folder above. |
| Uninstall, title | Uninstall a driver |
| Uninstall | 1. Choose Device Manager below. |
| | 2. Select %s and choose Remove. (x64: right-click it and choose Uninstall.) |
| | 3. If Windows asks to restart, answer No. |
| | 4. Come back here and choose Finish, then restart Windows. |
| Buttons | &Device Manager / &Finish / Cancel |
| Finish, install | Windows uses the driver. Its files stay in this folder, because Windows may ask for them again. |
| Finish, install, too early | Windows does not use this driver yet. Follow the steps above. If you have to restart, open RDC WinWDM Info again afterwards. |
| Finish, uninstall | The driver is uninstalled. Restart Windows. |
| Finish, uninstall, too early | Windows still uses this driver. Remove the device in Device Manager first. |
| Info cannot open it | Device Manager could not be opened. Open Control Panel, System. |

### 7.6 RDC INF Converter

| Where | Text |
|---|---|
| Button | Install... |
| Not installed | Install RDC WinWDM on this computer first. |
| `/?`, new line | /install    install the converted driver on this computer (needs RDC WinWDM) |
| `/?`, next line | exit code: 0 installed, 1 not finished, 2 not installed, 3 installed without sound |
| `/install`, several drivers | The package has more than one driver; choose one with /device. Nothing was installed. |
| `/install` for another Windows | /install works only for the Windows that is running. Nothing was installed. |
| `/install` with `/devices` | /install cannot be used with /devices. Nothing was installed. |
| Path too long | The path of the output folder is too long. Choose a shorter one. |
| Info does not start | RDC WinWDM Info could not be started. |

### 7.7 Changed texts

| Where | Old | New |
|---|---|---|
| Info, Drivers > WDM driver host, host not running | The WDM driver host (WDMHOST.SYS) is not running. / Install it with HOSTCTL.EXE from the kit's nt3-4\host folder, for example: / HOSTCTL install NAME C:\DRIVERS\NAME.SYS /inf C:\DRIVERS\NAME.INF / HOSTCTL start | The WDM driver host (WDMHOST.SYS) is not running. / To install a driver, choose the Drivers tab, then Install. |
| `hd-audio.md`, NT steps 3 to 5 | the command prompt and the two `HOSTCTL` lines | In RDC INF Converter choose Install..., then Install, and restart Windows. |
| `hd-audio.md`, NT, removing | type HOSTCTL remove HDA ... | Open RDC WinWDM Info, choose Drivers, select HDA, choose Uninstall, and restart Windows. |

## 8. Questions and answers

The maintainers took (a) in all three.

- **1090. Windows 95, 98 and Me.** (a) In 1.8 Info prepares the driver, shows the steps and opens Device Manager; an installation by Info itself is looked at for a later version. (b) Info installs by itself there already in 1.8, through a new 16-bit helper; 1.8 comes later. **Recommended: (a).** NT 3.1 to 4.0, where people have to type today, is not held up. **Decided: (a)** (maintainers: "Prepare and guide (Recommended)").
- **1091. The restart on NT 3.1 to 4.0.** (a) One restart after an install or uninstall. (b) The running driver host also loads a new driver at once; uninstall still needs the restart. The host can do this today only for the start from a USB disk, so it would be opened to programs and tried again with every kind of driver. **Recommended: (a)** for 1.8. **Decided: (a)** (maintainers: "One restart (Recommended)").
- **1092. Drivers that Info did not install.** They were installed by hand with 1.7, or by another program such as the RDC USB drivers. Info cannot tell the two apart. (a) Uninstall is offered with the warning of section 7.3 and No as the default, and the files stay. (b) Uninstall is refused for them. **Recommended: (a),** since a sound driver installed with 1.7 could otherwise be removed only by typing. **Decided: (a)** (maintainers: "Yes, with a warning (Recommended)").

## 9. Slice 5 in detail: 95, 98, 98 SE, Me and x64

Nothing here has been tried yet. The three readings come first, on 95 first release, 95 OSR2, 98 SE and Me; 98 first edition and XP x64 once each at the end.

**The readings, before any code:**

1. The command that opens Device Manager. To try: `CONTROL.EXE SYSDM.CPL,,1` on 95, 98 and Me, `MMC.EXE DEVMGMT.MSC` on x64. If none works on a system, its steps begin with Control Panel, System, and the button is not there.
2. After an installation through Windows' own windows: the name and folder of the INF copy, whether it is the same bytes as ours, and what `InfPath` and `Driver` of the device say.
3. After that copy is deleted and the device is removed: two restarts. Does the driver come back, does Windows ask for a file, and does another device change its driver?

**What Info does, by step:**

| Step | Work | If it fails |
|---|---|---|
| Install... | The converter's `/plan` for this Windows, as on NT, with the page of section 2 as the confirmation | The converter's reason; nothing is left |
| Install | The next free numbered folder in `RDCDRV` is made, the package is converted into it, and the record is written: folder, title, device IDs, and size and SHA-256 of each file | The new folder is deleted, no record |
| Steps | The page of section 7.5; Device Manager on request | The page has the way through Control Panel |
| Finish | See below; the state goes into the record | The page stays |
| Cancel | The entry stays as **Waiting for Windows**, and Uninstall removes it with the folder | - |

**Finish, install.** Info goes through the devices of the registry's `Enum` branch whose hardware or compatible IDs are among those of the record. The driver is in use when the device's `Driver` key names an INF (`InfPath`) whose content is the prepared INF's. The name alone proves nothing, because Windows gives its copy a name of its own. Several devices can match; one in use is enough, and the others are named in the details.

**Finish, uninstall.** The driver is gone when no device names that INF any more. Only then, and only if reading 3 allows it on this system, Info deletes the copies of the INF whose content is ours and which no device names. Then it deletes the files of the prepared folder that still have the recorded content, the folder when it is empty, and the record, in this order, so that a cut leaves an entry that can be uninstalled again. Driver files that Windows copied stay, as after Windows' own removal.

**Never:** Info changes nothing in `Enum` or in the class keys, deletes no driver file from Windows' folders, and does not restart Windows.

**x64.** Info is a 32-bit program there. It reads the real registry with `KEY_WOW64_64KEY` and writes its record in the 32-bit view, where the other programs of the kit look. If the INF folder cannot be reached because of the redirection, the copy stays and Info says that Windows may install the driver again.

**Size,** estimated from reading: 350 changed lines of code and 200 of tests, as in section 6. The host tests use a made registry and folder: every state of the record, two devices with one driver, a copy with a changed content, and a stop at every write.
