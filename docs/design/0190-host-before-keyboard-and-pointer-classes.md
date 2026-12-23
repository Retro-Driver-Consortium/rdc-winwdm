# 0190 - The driver host started before the keyboard and pointer class drivers

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing. The guest readings are in section 9.

Roadmap task 4.13. Windows NT 3.1 to 4.0. The host starts this way on every such system the kit is set up on (maintainers).

## 1. What is wrong

`kbdclass` and `mouclass` of these systems connect to the keyboard and pointer ports that exist when they start, and to none made later. The HID class stand-in of rdc-usb-function-drivers makes its ports inside `WDMHOST.SYS`'s own start (its record 0032). Up to 1.6 nothing starts the host before the two class drivers:

- `HOSTCTL host register` and `HOSTCTL install` make the service with `Start` 3 and no group.
- `HOSTCTL boot` sets `Start` 1 and no group. NT starts a system-start driver with no group after those of every listed group.

So a hosted USB keyboard, mouse or touch screen starts, and its input reaches no program. Read in a guest with the released 1.6 and rdc-usb-windows 0.2.0.0 on NT 3.1, 3.5, 3.51 and 4.0: no input from a USB keyboard and a USB mouse as installed and after `HOSTCTL start`, and none after `HOSTCTL boot`; PS/2 input works beside them. With `Start` 1 and the group `Pointer Port` written by hand both work on all four.

## 2. The setting

Early start is `Start` 1 with `Group` `Keyboard Port` and no `Tag` on `Services\WDMHOST`.

**The group.** `Keyboard Port` is the system's own. `Control\ServiceGroupOrder\List` has it before both class groups on NT 3.1, 3.5, 3.51 and 4.0: `... Base, Pointer Port, Keyboard Port, Pointer Class, Keyboard Class ...`, read from the installed systems of the guest rig. Nothing is added to the list. `HOSTCTL` reads the list of the system it runs on and refuses when these three groups are in another order. It does not check that the class drivers and `i8042prt` still have the groups and starts Windows gave them.

**Why not `Pointer Port`,** which the first readings used. On NT 4.0 the host then made keyboard and pointer port 0 before `i8042prt` did. Where `ConnectMultiplePorts` is not 1 the window system reads only the first port of each class, and the PS/2 keyboard would stop working. In `Keyboard Port`, with no tag, the host is meant to come after `i8042prt`: NT starts the drivers of a group that have a tag before those that have none. Section 9 has it to be read.

**A group of the kit's own** would need an entry in the system's list and its removal. Not taken.

## 3. Who sets it

The kit, wherever it makes the service, puts a driver in it or is set up beside it:

- `HOSTCTL host register`, when it makes the service (a user runs it on NT 3.x; Explorer Setup on NT 4.0 runs it with `/setup`, which leaves this to the end of Setup);
- `HOSTCTL install`, at its end;
- Explorer Setup on NT 4.0 and the Program Manager wizard, at the end of every installation, upgrade and maintenance and after everything in it that can fail, through `HOSTCTL early auto`, for a service that is there. The wizard on NT 3.x calls it also when the KMDF framework's step before it failed (record 0101): the rest of the kit is installed then.

The command or Setup has done its own work by then, and that work stands: when the start cannot be set, a line or a message says to run `HOSTCTL early on`, and the exit code is the command's own. A silent run of the wizard has neither, as with everything else it does; `HOSTCTL early` tells.

**No look at what is hosted.** Setting it only while a driver with input ports is hosted was considered. With this kit installed first and rdc-usb-windows after it, nothing would notice: that Setup writes the driver keys and starts no program of this kit, and a host on demand start does not run. A host that starts early anyway finds the new keys at the next restart. With no hosted driver it loads nothing.

**What the user chose stays.** The kit's own call changes nothing when

- the user ran `HOSTCTL early off` (section 4);
- `Start` is 2 (`HOSTCTL boot auto`) or 4, or there is a `Group` or a `Tag` that the kit did not write;
- `Start`, `Group` or `Tag` was changed since the kit began to set them.

`Start` 3, or 1 without a group, is what the earlier kits write themselves. It says nothing about the user's wish, so it is changed, on an upgrade too. The release notes say so.

## 4. The commands

- `HOSTCTL early off` puts the earlier values back and remembers the wish. The kit's later calls leave it off.
- `HOSTCTL early on` sets it, whatever is there, and forgets an earlier `off`. A value changed by hand since an earlier `on` is what `off` then gives back. Only a `Group` or `Tag` that could not be put back later stops it.
- `HOSTCTL early` says whether it is on, or that an earlier `on` or `off` was stopped and has to be run again (exit 1).

Exit codes: 0 as asked, 1 a read or write failed (run it again), 2 refused and nothing changed (no `WDMHOST` service, `Start` 4, an earlier `WDMHOST.SYS`, another group order, a `Group` or `Tag` that could not be put back, Windows 2000 and later, a wrong argument), 3 left alone because the PC starts from USB (section 5). `early auto` finishes a stopped `off` before it looks at the reasons for a 2. `HOSTCTL boot` finds early start on and changes nothing; `HOSTCTL boot auto` asks for `early off` first. After a stopped `on` or `off` both ask for one of them and exit 2.

For the kit's own programs: `early auto` is the kit's call of section 3, `early restore` puts the earlier values back without that mark, for a removal of the kit that leaves the service: the wizard's always, Explorer Setup's when another installer made the service. It runs before anything is removed, and a removal that cannot do it stops there. Only when `HOSTCTL.EXE` itself is gone does the wizard's removal go on without it; the start and its record then stay as they are. (Explorer Setup's uninstaller needs it for its MIDI step anyway; when there is something to put back, it stops before its first change.) An `off` of the user's stays with the service.

The record is the key `Services\WDMHOST\EarlyStart`:

| Value | Type | What it is |
|---|---|---|
| `PreviousStart` | REG_DWORD | `Start` before |
| `PreviousGroup` | REG_SZ | `Group` before, absent if there was none |
| `PreviousTag` | REG_DWORD | `Tag` before, absent if there was none |
| `State` | REG_DWORD | 1 being set, 2 set, 3 being put back. While it is there the three above are complete |
| `UserOff` | REG_DWORD | 1: `HOSTCTL early off` |

Each value goes back only while the service still has what the kit wrote; a value somebody else changed is left, and `off` says so. A `Group` or `Tag` of another type, longer than 255 characters or not plain ASCII could not be put back as it was, and is not taken over.

**An interrupted run.** NT writes a hive in whole states and in the order of the writes. `State` is written before the first change of the service and tells the next call that changes the setting what was begun: 3, or an `off` mark beside any `State`, is put back to its end first; 1 is finished by the kit's own call only while the three values are what a stop between two of its writes leaves. Any other mix was made by somebody since and is kept. `off` and the kit's removal go by the same order: this setting's `Group` beside a `Tag` that is still there was not written by it, and stays. `Start` is the last value to change on the way on and the first on the way back, so `Start` 1 written by this setting never stands without the group. One flush at the end makes a finished run durable. When it fails the command says so, and Uninstall stops; its next run finds the record gone and does not flush again. NT writes the hive itself within seconds. Should the power fail in them, the service that stays may have early start still: Windows starts, input works, and `HOSTCTL` of any kit takes it back. That is accepted. The rules are one header with no system call of its own, `src/include/wkhostearly.h`.

## 5. A PC that starts from USB

rdc-usb-windows' USB boot sets `Start` 0, `Group` `SCSI miniport` and `BootDiskWaitMs` on the same service, and its undo puts back exactly what it found. Another value would stop Windows from starting. While `Start` is 0:

- every `HOSTCTL early` command, `HOSTCTL boot` and the kit's own calls change nothing, say why and exit 3;
- `HOSTCTL host unregister` removes nothing and exits 3, and the NT 4.0 uninstaller stops before its first change, whoever made the service.

Nothing is kept for later: with early start on before USB boot, the undo of USB boot brings it back. The host then starts with the boot drivers, which come before every system-start driver.

The commands that make, remove or restart the service (`early`, `boot`, `install`, `host register`, `host unregister`) hold the mutex `RDC-WDMHOST-Start` while they run, and the NT 4.0 uninstaller holds it from its look at `Start` on. It gives it up while one of these commands runs for it, which then takes it and looks for itself, and after `early restore` it looks again, at `Start` and at the record: an `early on` that came in between is put back too. So a command that outlives a stopped uninstaller is still alone. USB boot turned on in the middle of a removal is found when `host unregister` looks: the service stays, the kit's MIDI and wave registrations are gone by then. The Setup that turns USB boot on or off is to hold it around its reads and writes. A program that writes these values without it can still get between a read and a write; `on` reads the three values back and fails when they are not its own. The released rdc-usb-windows 0.2.0.0 is one: its `/tbnet` writes `Start` 1 over 2 or 3, which changes nothing here, and `/notbnet` puts back the value it found. When it found 3 before this kit set early start, that ends early start as a change by hand; `HOSTCTL early on` sets it again.

## 6. Input at once, everything else after the drive letters

**What goes wrong without it.** NT gives the drive letters after its system-start drivers, to every disk that is there then. `rdcumsc.sys` makes a SCSI port with four places when it is loaded, before any USB disk starts. Read on NT 4.0 with the released 1.6, `Start` 1 and the group, a stick in the PC from power-on: the stick had E:, three empty places F:, G: and H:, the CD drive I: instead of E:, and the driver's own pass gave the stick J: as well. With demand start the CD drive keeps E: and the stick gets F:. On NT 3.1 and 3.5 the letters were the same in both. On NT 3.51 the driver gave the stick the same letter in both; Windows' list of drives (`GetLogicalDrives`) lacked it in both. So the driver itself has to come later, not only the disk.

**The rule** (`src/host/hhold.h`). While Windows starts, the host loads only the drivers on the way to input, by the INF settings and IDs `HOSTCTL` recorded for them:

- the INF's class is HIDClass, Keyboard or Mouse, by name or GUID;
- an ID begins with `HID\`, `USB\Class_03`, `USB\Class_09`, `USB\ROOT_HUB`, or is a PCI ID with the class 0C03 (USB controllers, USB4 host interfaces among them) or 06 (bridges);
- the class is USB and an ID begins with `PCI\`: a controller's driver that names its models only. The class alone does not do: disks and printers have it.

One such ID is enough, whichever of the driver's INFs names it. An ID that two INFs of one driver name has the class of the one installed last, like every other value the host keeps for it (`src/qa/hostctl_inf.h`).

A driver that a device's settings name in `UpperFilters` or `LowerFilters` is loaded at once too, whatever the device: a device that starts at once takes no filter later, and a filter makes no disk. Before it loads the first driver the host reads the names from `Devices\<key>` (earlier starts) and from the INF settings `HOSTCTL` recorded under `Drivers\<name>\AddReg` (the device's next start), also those of an INF whose own driver waits, only from the keys that the building of a stack takes them from. There is room for 4096 characters of names; the log says which found none. A driver that is a filter of one device and the disk driver of another is loaded at once with both, and the drive letters can then move; none is known. Of the drivers of rdc-usb-windows only `rdcucm.sys` works as such a filter, on bridges, and its IDs load it at once anyway.

Every other driver waits, a kind the host does not know too. So the host need not recognise a disk. Of a composite device with a keyboard and a disk only the keyboard's function starts, since the disk's driver is not there yet. A device whose own driver waits is left alone until then: a composite one is not split and none starts with a filter alone. Where a driver for input and a waiting one both serve a device, the one for input gets it, whatever their rank: input at the logon goes first.

A failure in the late load ends as the same failure at the host's own start, and its deadline is that of a boot provider's request (record 0035). Then it starts its bridge to WINUSB, which tells of each device once. As with such a request, a device plugged in while the drivers are being loaded gets the best of those that are ready.

**Until when.** Until the key `SOFTWARE\Microsoft\Windows NT\CurrentVersion` opens. The session manager loads that hive, after the kernel has given the letters and before the logon. `rdcumsc.sys` waits for the same sign before it gives a letter itself (its record 0029). A thread looks every 100 ms. A driver reinitialization routine was considered: nothing says that it runs after the letters. When there is no such hive after 5 minutes, the others follow all the same and the log says so.

Then the host does what it does for a boot provider's request (record 0035): it loads every driver that is not loaded, matches the devices without a driver again and starts the PCI functions of the new drivers. A PCI function whose start had failed is not tried again, and its driver keeps that status. A device unplugged or plugged in meanwhile needs nothing of its own: it has no driver until then. The limit of record 0037 holds here too: a PCI function behind a bridge with a hosted driver running is not taken later.

**When not.** The wait is there only with `Start` 1 on NT 3.1 to 4.0, with or without the group, so `HOSTCTL boot` has it too. With `Start` 0 the PC may start from the disk itself, and nothing waits. With `Start` 2 or 3, and for a driver installed while Windows runs, the hive is there and nothing waits.

Until then `HOSTCTL tree` would show such a device as `no-driver` and its driver keeps the result of the last start; no program runs at that time. The log names each driver that waits. After a shutdown has begun no driver is loaded and no device gets a new stack any more, whatever asks for it; what is under way at that moment is finished. The host cannot be unloaded while Windows runs. When the system refuses the host its notice of the shutdown (it has no memory left at its start; the log says so), the late load goes on without that check, as every start of a device by the host then does. When the waiting thread cannot be made, the others stay out for this start and the log says so.

**What the others get.** Sound, serial, network and converted drivers start at about the time of the automatic services: later than with `HOSTCTL boot` up to 1.6, earlier than with demand start. The drivers of all groups are there then, so none has to be ready for a start in the group `Keyboard Port`, and the system's `serial` has its `COM` numbers before a USB adapter takes one.

**Limits.** A page file on a USB disk, or a service that needs one early, finds no disk, as with demand start. A driver for a keyboard or pointer that has no INF class (a setup that writes the driver's key itself has to write `Class` under `AddReg\<ID>` too, as `HOSTCTL install` does) and none of these IDs is loaded late, and its input reaches no program; its INF has to name the class. A KMDF filter of a device that starts at once can miss it: the framework's files are found by a drive letter. `winusbnt.sys` (group `port`) starts before the host, as with `HOSTCTL boot`, and keeps every controller it can take (record 0026); users of the host do not have it installed (maintainers).

A hosted driver that hangs or stops the system now does so at the start of Windows.

The host now always runs, and NT 3.1 lets nobody write to the file of a running driver. `HOSTCTL install` copies `WDMHOST.SYS` again each time; it goes on when the file there cannot be written and is the very same one. The hosted driver's own file goes there by a flushed copy under another name and one replacing move, since the next start of Windows reads it. `WDMHOST.SYS` goes there the same way, in `HOSTCTL install` and in `HOSTCTL host register`; the latter replaces no file, so a run cut in its copy leaves only the file of the other name, and the next run finishes. (Up to 1.6 it left a part of `WDMHOST.SYS`, which the next run refused.) On FAT that move is more than one write of the directory: a power failure in it can still lose the file, and `HOSTCTL install` run again puts it back.

**An earlier `WDMHOST.SYS`** has no wait. `HOSTCTL` looks for the words of the host's log line (`src/include/wkhostwait.h`) in the kit's image in the DRIVERS folder, and leaves early start off when they are not there or the service's `ImagePath` names another file (exit 2). Setup and the wizard replace the image on an upgrade before they ask for early start (record 0177).

## 7. When Windows does not start

`ErrorControl` stays what it is; the kit makes the service with 1, so a host that returns an error does not stop the start. For a stop or a hang there is Last Known Good: SPACE at the prompt of the NT loader.

The hosted drivers' keys are in the service's own key, so they are part of a control set like the start values. NT makes a set Last Known Good when a start with it is accepted, at the first logon unless a boot verification program is set. The first start after the installation of a new hosted driver, or after an upgrade that turned early start on, is not accepted yet. Last Known Good is then expected to be a set of before: without the new driver, or with the host on demand start. The releases differ in what of the changes made after the start of Windows they take into the accepted set, so section 9 says what was read.

## 8. Checks

- `src/qa/hostearly_test.c`: the rules over a registry in memory. Every earlier state is put back exactly; what the user chose is left; `on`, `off`, the kit's two calls and USB boot in every order of six steps; every value changed by hand; a run stopped at each write and the very next call of each kind; a choice made by hand after a stopped run. `src/qa/hostearly_alter.py` breaks the rules one at a time and requires the test to fail.
- `src/qa/hhold_test.c`: what waits and when the wait ends, over the IDs and classes of rdc-usb-windows' INFs, `RDCTOUCH.SYS` and drivers of other makers.
- `src/qa/hhold_filters_test.py` and `.c`: the filters' names read from the devices' keys and the recorded INF settings, over a registry in memory, and the stack a device gets at its first start when a waiting driver's INF names its filter; altered copies must fail.
- `src/qa/hostearly_win_test.c`: the command over a registry with the Win32 calls' types, sizes and errors, and its exit codes.
- `src/qa/hostctl_test.c`: the removal refused under USB boot, `HOSTCTL boot` asking first, and the calls in `host register` and `install`.

## 9. Guest readings

On NT 3.1, 3.5, 3.51 and 4.0 on QEMU (TCG), with a USB keyboard and mouse beside the PS/2 ones, behind xHCI, and the released rdc-usb-windows 0.2.0.0; one run each. "Letters" are the drive letters with a USB stick there from power-on, beside a second native disk and, on NT 3.51 and 4.0, a CD drive.

**The test package of commit `510f162ac`** (SHA-256 `b5203f8cb3a1e79bcf8bc6163c1974b4051ea16ad91457375658925d2f78768c`), installed by its own Setup, on NT 3.x followed by `HOSTCTL host register`, nothing else done by hand:

| What | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|
| This kit first, then rdc-usb-windows: early start on; after a restart both keyboards and both mice give input, the PS/2 ones on port 0 | yes | yes | yes | yes |
| Letters with early start as with demand start in the same run | yes | yes | yes | yes |
| Sound, and bytes sent through a USB serial adapter as COM3 | yes | yes | yes | yes |
| A KMDF driver on the own framework | | | | yes |
| `HOSTCTL early off`, then a restart: `Start` 3, no group, the host starts on demand | yes | yes | yes | yes |
| 1.6 and rdc-usb-windows first, then this Setup: early start on, with input, letters and sound; `off` stays off when Setup runs again | | | | yes |
| `RDCTOUCH.SYS` with its class recorded: tap, drag, and tap after a replug | yes | yes | yes | yes |
| A hosted driver that stops the system at its start, then Last Known Good: Windows starts without that driver | yes | yes | yes | |
| with early start and USB input still there | yes | yes | no | |

- **NT 3.51, Last Known Good.** The set was one from before this kit's installation: no `WDMHOST` service, so no USB input, in two runs. Windows and the PS/2 input worked. The starts in between were not taken over as good in that installation; why was not looked into.
- **`RDCTOUCH.SYS` without a class.** With `ImagePath`, `HardwareIds`, `Start` and `Parameters` alone, as a setup may write them, it waits, and the general HID driver takes the screen until it is plugged in again. NT 3.1 then pressed at the old pointer position. The rows above are with `Class` `HIDClass` under `AddReg\<ID>`, which `HOSTCTL install` records from the INF.
- **Started from USB**, NT 4.0, the installed disk moved to a USB disk with rdc-usb-windows' boot piece, `Start` 0, `SCSI miniport` and the waits written by the test, over an early start that was on: every `HOSTCTL early` command, `HOSTCTL boot` and `host unregister` exit 3, and a rerun of Setup leaves the values; after another restart they are the same. The USB keyboard and mouse reach the class drivers. The service's `ImagePath` had to be `System32\drivers\WDMHOST.SYS`: with `\SystemRoot\System32\drivers\WDMHOST.SYS`, as this kit writes it, the start ended in STOP 0x7B with the host not loaded. Setting `ImagePath` belongs to the setup that turns USB boot on; this kit accepts both forms.
- **Uninstall** on NT 4.0 with the own KMDF framework in use needs two runs with a restart between them. After the first everything works as before, USB input too; after the second and a restart the host is gone, and rdc-usb-windows' devices wait for one.

**Hosts of this change before that**, exchanged by the test in an installed 1.6: the rows for input, letters, sound and serial on all four systems, letters with `HOSTCTL boot` as with demand start, `early auto` refusing the released host, and Last Known Good on NT 4.0 with early start and USB input still there.

With the released 1.6 host and the setting made by hand, NT 4.0 moved the letters, with `HOSTCTL boot` as well: a fault of 1.6 that section 6 ends.

**The test package of commit `de2f16300`** (SHA-256 `1ca18b6730f423ee21040c0b4fff47a62ae98b0df6aa0ff708a0659548757857`), which has the filters of section 6 and record 0185 too, installed in the same way:

| What | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|
| Fresh installation on NTFS: early start on, input, letters, sound and serial, `off` after a restart | yes | yes | yes | yes |
| Fresh installation on FAT, the same | | | | yes |
| 1.6 and rdc-usb-windows first, then this Setup, as above | yes (NTFS) | yes (FAT) | yes (FAT) | |

NT 3.1's disk was NTFS in every run here, also in the table above; the other three systems were on FAT there. For the NTFS rows of NT 3.5, 3.51 and 4.0 Windows' `convert` made the FAT disk NTFS before the installation, so the system's folders have no access lists of their own as they do where Windows was installed on NTFS.

The look for the filters' names, with nine drivers and some 400 IDs recorded, took at most 0.1 s on NT 4.0 and 0.06 s on NT 3.1, from the times the log lines around it arrived. On NT 3.1 the host logged 5204 bytes of kernel stack left where it loads a driver and 3668 where that driver's import is loaded.

Host corrections made after that package (the settings of a filter whose INF belongs to a waiting driver; nothing written for a device that waits) are host-tested only.

Not read: the network of rdc-usb-windows over USB4 (`/tbnet`), for which there is no emulated adapter; drivers for WINUSB's devices; NT 3.1 on FAT; the least kernel stack left on NT 3.1 beyond the two places above; a start from USB on NT 3.x; any real machine.
