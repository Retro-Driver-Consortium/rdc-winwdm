# The WDM driver host and the driver images

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Moved from README.md: the sections "WDM driver host on native NT" (with "WinMM programs: WDMWAVE.DLL" and "USB drivers through WINUSB") and "WDM driver images on Windows 95 and 98 (first stage)". The wording is unchanged. Wording approval is recorded in roadmap question 566.

## WDM driver host on native NT

`WDMHOST.SYS` hosts unchanged WDM driver binaries on x86 NT 3.1 through 4.0. It maps each image itself, so NT 3.1's rejection of 32-byte section alignment (error 193) and missing kernel exports (error 127) no longer stop a driver before its entry point. Imports are linked against the running NTOSKRNL and HAL first. Names those kernels lack come from the host: WDM 1.10 kernel services (`IoGetDmaAdapter` with `DMA_OPERATIONS` and scatter/gather lists, `IoGetDeviceProperty`, `IoAttachDeviceToDeviceStack`, `IoAllocateDriverObjectExtension`, work items, `Po*`, periodic `KeSetTimerEx`, fast mutexes, `Kf*`/`Kef*` spin locks, `Interlocked*`, the Microsoft C 64-bit helpers and C runtime names). `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` imports resolve to the host's own implementations. A driver that imports `WMILIB.SYS` is served by the host on NT and by `WINWDM.386` on Windows 95 where there is no file of that name; a `WMILIB.SYS` in `System32\Drivers` (on Windows 95 in the folders the driver's other libraries are read from) is loaded instead.

The host gives each driver its own driver object and runs a small Plug and Play manager. It enumerates the PCI bus, creates a physical device object for every function whose ID matches the driver's INF, assigns raw and translated resources through the HAL (or the firmware BARs where NT 3.1 has no PCI bus handler), calls `AddDevice` and sends `IRP_MN_QUERY_CAPABILITIES`, `IRP_MN_START_DEVICE` and a system power IRP. The PDO answers the PCI bus driver's PnP and power requests, including `BUS_INTERFACE_STANDARD` and configuration space access. Device interfaces appear as `\\.\WDMIF<n>` links and are listed under the service's `Interfaces` key.

The host's PortCls implements adapter initialization and registration (`PcInitializeAdapterDriver`, `PcAddAdapterDevice`, `PcRegisterSubdevice`, physical connections, adapter power management, registry keys, service groups, DMA channels, I/O timeouts, `PcDispatchIrp`, `PcCompleteIrp`, `PcForwardIrpSynchronous`, `PcGetDeviceProperty` and accepting DRM stubs) and the WavePci, WaveCyclic and Topology ports. Each subdevice is a KS filter with pin, topology and miniport automation properties, data intersection, pin creation, ordered state changes, `IOCTL_KS_WRITE_STREAM`/`READ_STREAM` packet queuing, WavePci mappings and the WaveCyclic buffer copy.

### Installing a driver from Info

On NT 3.1, 3.50, 3.51 and 4.0. Log on as an administrator.

1. Open **RDC WinWDM Info** and choose **Drivers**.
2. Choose **Install...** and pick the driver's INF file. Info converts it for your Windows; the driver's own folder is not changed.

   ![Choosing the INF file of a driver on Windows NT 4.0](../images/usage/install-drv-nt40-01-pick.png)

3. If the package has more than one driver, choose one.
4. Read what Info shows: the driver, its files, whether its device was found, and any warning. Then choose **Install**.

   ![The page Install a driver on Windows NT 4.0: the driver, its files and the warning](../images/usage/install-drv-nt40-02-confirm.png)

5. Restart Windows if Info asks. The driver then starts with Windows.

   ![The driver is installed on Windows NT 4.0](../images/usage/install-drv-nt40-03-done.png)

   ![The Drivers tab of RDC WinWDM Info on Windows NT 4.0: the driver is running](../images/usage/info-drivers-nt40.png)

To remove a driver, select it on **Drivers**, choose **Uninstall...**, and restart Windows.

![Uninstall on Windows NT 4.0: the question before the driver is removed](../images/usage/uninstall-drv-nt40-01-ask.png)

![The driver is uninstalled on Windows NT 4.0](../images/usage/uninstall-drv-nt40-02-done.png)

**What Uninstall removes:** the driver, its settings, the sound connection it made, and the files Info placed. An earlier sound driver is put back.

**What stays:** files that were there before, that something else uses, or that were changed since. Info names them. The driver host and RDC WinWDM stay too.

- To install another version of a driver, uninstall it, restart Windows, and install the new one.
- Drivers installed by typing `HOSTCTL install`, or by another program such as RDC USB, are in the list too. Info asks before it uninstalls one, and leaves its files. If another program installed the driver, use that program.
- Network drivers are not supported.
- Info cannot install drivers while Windows starts from a USB disk.
- If Windows does not start after an install, press the space bar when Windows NT offers it during the start, and choose **Last Known Good**.
- If the power goes during an install or uninstall, open Info again and repeat it.

To type the commands instead, run `HOSTCTL install`, `HOSTCTL host register`, `HOSTCTL wave install` and `HOSTCTL midi install` only from `nt3-4\host\` in the unpacked kit or from `WINWDM\HOST` in the Windows folder. Both hold `WDMHOST.SYS`, `WDMWAVE.DLL` and `STREAM.SYS` beside `HOSTCTL.EXE`.

```
HOSTCTL install ICHAUD C:\DRIVERS\ICHAUD.SYS /inf C:\DRIVERS\WDMA_INT.INF
HOSTCTL start
```

With an INF of the class `Media`, `install` also connects the driver to Windows programs: it does what `HOSTCTL wave install` and `HOSTCTL midi install` do, described below. `/nowinmm` leaves that out. On NT 3.1, which has one entry for wave and one for MIDI, it replaces only Windows' own `mmdrv.dll`, and only while that has no device, out or in. It leaves any other driver's entry as it is, and for wave prints the command that replaces it. `HOSTCTL remove` of the last such driver takes back what `install` registered and puts `mmdrv.dll` back, unless the entry has been changed since; what you registered yourself stays. Removing RDC WinWDM does the same. A sound driver installed with an earlier kit is not recognized by an upgrade: run `HOSTCTL install` for it again.

`install` exits 0 when all is done, 3 when the driver is installed but not connected to Windows programs, and 1 or 2 when the installation failed.

`install` copies the host and the driver to `System32\Drivers`, creates the `WDMHOST` service, which starts with Windows (`HOSTCTL early off` makes it start on demand), records the driver with the PCI hardware IDs of its INF and imports the INF's `HKR` settings (the install section's `AddReg`, its `.HW` section and the `AddReg` of every `AddInterface` line, preferring `.NTX86` and `.NT` sections). The host copies them to the device's driver and hardware keys and to its interfaces when it starts the device, so `IoOpenDeviceRegistryKey`, `PcNewRegistryKey` and interface names such as `FriendlyName` see the INF values. `/quirks N` sets the per-driver `PortQuirks` value (1 logs port writes, 2 writes bytes and words as read-modify-write DWORDs for QEMU's ES1370, 4 logs reads). On NT 3.1 to 4.0 `install` then turns early start on (`HOSTCTL early auto`), unless you turned it off with `HOSTCTL early off` or it cannot be set, which `install` says, so that a hosted keyboard, mouse or touch screen is there when Windows looks for one; `boot` is not needed then. `boot` changes the service to system start (`boot auto`: started by the Service Control Manager); while early start is on, run `HOSTCTL early off` first. `list` shows the registered interfaces, `play` and `record` render a test tone through or capture from the first PCM pin of the `Wave` filter (`play` leaves every volume as it is; with `/unmute` as its last word it takes off the mutes of the device, which stay off), `kstest` exercises the KS clock, events, allocator and cancellation, and `log` prints the host's diagnostic log.

`install` also copies the data files the INF's install sections send to `System32\Drivers` (the sections named by `CopyFiles`, whose directory is 12 with no subdirectory) from the INF's folder, when their names end in `.txt`, `.bin`, `.dat`, `.ini`, `.cfg`, `.fw` or `.hex`. The copy lists named by `CopyFiles` count, and so does the `@file` form, which goes to the INF's `DefaultDestDir`. A file already there with the same content is left; a different one is left and named; a file missing beside the INF, one the INF sends to another directory and one whose name is not a plain file name (a device name such as `COM1`, a wildcard, a path) are named and the install goes on, for you to place by hand; a copy that fails stops the install before the driver's key is written (the host and the driver file stay placed, and a second run leaves identical files alone). The files are looked for in the INF's own folder, not in a subfolder its `SourceDisksFiles` names, and the copy lists of an `Include` or `Needs` line are not followed. On Windows NT 3.1 a FAT system volume takes only 8.3 names; a data file with a long name is named and not copied. Drivers, libraries and catalogs are never copied this way. `HOSTCTL remove` leaves the files in place, as it leaves the driver's own file: delete them by hand once no installed driver uses them.

Add `/parse` to `HOSTCTL install` to print the selected INF sections, registry
values and hardware IDs that the command would record. It makes no changes.
The INF reader has no fixed line limit.

On Windows 2000, XP and Server 2003, which have their own WDM, `HOSTCTL install`,
`HOSTCTL host register`, `HOSTCTL level NAME LEVEL`, `HOSTCTL start` and
`HOSTCTL boot` are refused with exit code 2 and change nothing: no driver
host runs there to read what they write. `HOSTCTL svcload`,
`HOSTCTL wdm120 adopt`
refuse the service name `WDMHOST` there the same way. Install a driver
there from its INF with Add Hardware or Have Disk, converted with the RDC
INF Converter if it needs one, and use `HOSTCTL wdm120` for the level of
adopted drivers. `HOSTCTL install ... /parse` still prints the INF's
sections. WINWDM Info shows **Drivers -> WDM driver host** on NT 3.1 to
4.0 only.

Use system start (`Start=1`, set by `HOSTCTL boot`) for drivers stored on disk. If the hosted image path is unavailable and the boot image provider is absent, WDMHOST logs `host: WDMHOST boot start needs a boot image provider when the hosted image path is unavailable. Use Start=1 or supply a provider. Later load requests are honoured.` once. The affected driver is left unloaded and its controllers remain available to native drivers. A kernel driver can retry the load as described in [the boot provider documentation](wdmhost-keys.md#the-systems-start).

`host register` installs the host alone, without a hosted driver: it makes the demand-start `WDMHOST` service or finds one of the name already there, and copies `WDMHOST.SYS` into `System32\Drivers` only when it made it, exiting 0 when it made the service, 1 when a service of the name is already there and is left, image and all, as found, and 2 when the copy or the manager failed or, on Windows 2000 and later, when it is refused. `host unregister` takes back the sound entries that `HOSTCTL install` made by itself, stops the host if it can, deletes the service and deletes `System32\Drivers\WDMHOST.SYS` (at the next reboot when it is in use), and refuses with a nonzero exit when those entries cannot be put back (nothing is deleted then) or the service or the image cannot be removed. The Explorer installer runs the two, marking in its Add/Remove Programs entry a service it made, so that only that service is removed with the kit.

### WinMM programs: WDMWAVE.DLL

`HOSTCTL wave install` copies `WDMWAVE.DLL` to `System32` and registers it as a WinMM wave driver in the `[Drivers32]` section (NT 4.0: the first free `waveN` entry; NT 3.1, whose WinMM reads only `wave`, keeps the previous value in `wdmwave.prev` and restores it on `HOSTCTL wave remove`). Every render and capture pin of a hosted `Wave` filter becomes a waveOut or waveIn device, named after the INF's interface `FriendlyName`. The driver converts the application's 8- or 16-bit mono or stereo PCM to the pin's format and rate, keeps eight 20 ms KS stream requests in flight, and supports loops, pause, restart, reset, positions and volume. The port reads the hardware position under its lock and continues writing at the hardware position after an underrun; WDMWAVE opens 16-bit stereo pins where offered and converts the client's format. Set `WDMWAVE_TRACE` to a file name to log stream events. For MIDI setup and removal, see [Hosted WinMM MIDI](hosted-winmm.md).

The host's KS objects support `IOCTL_KS_ENABLE_EVENT`/`DISABLE_EVENT` (end of stream, looped-streaming positions, clock position and interval marks, and the events in miniport automation tables through `IPortEvents`), a clock (`KSNAME_Clock`) and a default allocator (`KSNAME_Allocator`) opened relative to a pin, `KSPROPSETID_Stream` allocator and master clock handles, capture through `IOCTL_KS_READ_STREAM` on WavePci and WaveCyclic pins, and cancel routines on queued stream requests (WavePci mappings are revoked from the miniport).

NT 3.1's `DRIVER_OBJECT` has 22 dispatch entries (up to `IRP_MJ_SET_SECURITY`); earlier host builds filled 28 and overwrote the next pool block, which stopped NT 3.1 intermittently right after `HOSTCTL start` and always when the host started at boot. The host now sizes the table from the object and gives its PCI device objects their own driver object with all 28 entries. `WDMWAVE.DLL` still starts a demand-start host the first time a program asks for wave devices.

### The device tree: HOSTCTL tree

`HOSTCTL tree` prints the host's device tree, one line for each device the host knows, as the host's control device answers it to a program (`\\.\WDMHOST`, `DeviceIoControl` code `0x00222410`, no input, the text in the output): two blanks for each level below a root, the node's number (what `HOSTCTL eject`, `restart` and `rescan` take), its state (`added`, `started`, `stopped`, `surprise`, `removed`, `failed`, `no-driver`), its function driver's service or `-`, `lower:` and `upper:` with each filter's, `(removal held)` while a removal waits for open handles, the device id, its instance id in brackets, and the device object's name (a character outside `21h` to `7Eh` written as `?`). Then, where the host has them, `class:` with the device's class name and `guid:` with its class GUID, as a driver gets them from `IoGetDeviceProperty` (the values the INF that installed its driver gave, or `MEDIA` and its GUID for a multimedia PCI function whose INF settings name no class), and `caps:` with its capability word in eight hexadecimal digits, the bits of `cfgmgr32.h`'s `CM_DEVCAP_` values (`4` removable, `80` safe to remove without warning; `src/include/wkdevcap.h`). A program reading the lines takes the words of the form `<name>:<value>` after the device object's name, and passes over a name it does not know.

The eject, restart and rescan commands need write access to WDMHOST.
Use a HOSTCTL and WDMHOST from the same build for these commands.

### Drivers built on the Kernel-Mode Driver Framework (KMDF 1.9 and 1.11)

The host runs a driver that imports `wdfldr.sys` (design record 0086) with Microsoft's own framework files, `wdfldr.sys` and `wdf01000.sys`, which never come extracted with RDC WinWDM; the manual route below uses the files of the vendor's package, and the Setup route further down lays KMDF 1.9 from Microsoft's coinstaller that `nt3-4\nt4\SETUP.EXE` carries, on the terms of Microsoft's licence. Manual route: put both in `%SystemRoot%\System32\Drivers`, then run `HOSTCTL kmdf register 1` (the literal 1 is the framework's major version). It writes the value `Service` = `Wdf01000` under `KmdfLibrary\Versions\1`, the `Wdf01000` service when it is not there, and its safe-mode entries, leaves a value that is already there as it is, and refuses, naming the file, when either file is not there. `HOSTCTL kmdf status` lists what is there and changes nothing: for each key it also names the subkeys, what HOSTCTL owns there and whether its record still matches the key, and it shows a change an interrupted run left pending or could not prove. `HOSTCTL kmdf unregister` removes only what `register` and `kmdf trace on` wrote, the service's values included; a key HOSTCTL made that still holds something else stays, and is named. It tries every key even after one fails and names each key that failed; a key that holds a failed key is left as it is for that run and named as deferred, and `unregister` again once the cause is gone removes it. While the `Wdf01000` service key still holds any subkey when its values are to go (HOSTCTL's and the framework's `Parameters` included: those are removed first, so one that is still there holds something else), `unregister` keeps the service's values and its record, says so and fails that key with error 13; the message names the ways out: remove the foreign values under `Parameters` and run `unregister` again (this can leave an empty `Parameters` that HOSTCTL does not own and that still blocks the deletion of the service, since the framework's cleanup needs its three version values, so it may not be enough), or, to leave the service as it is (this always works, and is the only way out for anything other than foreign values under `Parameters`), delete the value `Service` under `HKLM\Software\WINWDM\KmdfRegistration` by hand. When `repair` keeps the record of such a service while `unregister` has its deletion pending, it prints the same ways out, or points at `unregister` when `unregister` can finish the deletion. The commands that change the KMDF registration (`register`, `unregister`, `trace on`, `trace off`, `repair`) hold the host's driver loading for their whole run when the host is running as they start, so a KMDF driver the host starts in that time waits until the command ends; when the host is not running they go on without it, when it is busy loading for more than five seconds they say so and change nothing (run the command again), and a WDMHOST of another build refuses them (use a HOSTCTL and WDMHOST from the same build). Holding the host's loading needs an administrator. An `unregister` stopped after it removed a service value while the framework was making its `Parameters` (a driver loaded without the host, or a host started during the command) is finished by the next `unregister` when that `Parameters` holds exactly the framework's three version values; `repair` then keeps the record and points at `unregister`. The version values the framework writes under `Services\Wdf01000\Parameters` each time it loads (`MajorVersion`, `MinorVersion`, `BuildNumber`) are removed with the service. The framework makes that `Parameters` key a volatile one when it loads, so `HOSTCTL kmdf trace on` after a KMDF driver has started is refused with 1021 and changes nothing: restart, then turn tracing on before any KMDF driver starts. A `register` that was interrupted is finished or undone by running `register` or `unregister` again (so is an interrupted `kmdf trace on` or `trace off`, which can also create or remove entries HOSTCTL owns). When finishing or undoing it cannot be proven, or someone else changed a key HOSTCTL wrote to, the commands refuse that key with error 13 (`ERROR_INVALID_DATA`, the record no longer matches the key) and keep its record: run `HOSTCTL kmdf repair`. For such a key it shows the key's values, names those HOSTCTL may have written and drops the tool's record of the key, leaving the key and its values in place: the tool cannot tell its own values from the same values written by another installer, so a later `unregister` removes nothing from that key, and a value it names may be removed by hand when no other installer uses it. A record that still matches its key is kept (the framework's three version values under `Parameters` count as matching, so `repair` right after a KMDF driver started keeps the service's records), a pending change that can be proven is finished or undone as the next run would, and a record that owns nothing, whose key is gone or that itself cannot be read (an unreadable ledger record) is dropped; a record whose key exists but cannot be opened (access denied, say) is kept, and the key is named as failed. The record is the binary value of that key's name under `HKLM\Software\WINWDM\KmdfRegistration`; apart from finishing or undoing a pending change that can be proven and, when the framework's version values explain a changed key, recording that key's new write time in its record, deleting such a record is the only change `repair` makes to the registry. Like `unregister`, `repair` goes on past a key it cannot read, names it and ends with exit code 1. When `unregister` keeps reporting a pending framework deletion because only the service key's write time changed, no command can prove the key again: check it with `HOSTCTL kmdf status`, then delete the value `Service` under `HKLM\Software\WINWDM\KmdfRegistration` by hand; the service then stays as it is. Per-driver KMDF readings are in `docs/testing/kmdf-nt-readings.md`. Registering does not show that the framework binds: whether a given driver runs is read per driver (`docs/testing/wdm-600-nt-readings.md`).

A Microsoft KMDF registration recorded by Setup on NT 4.0 or owned by HOSTCTL is shown by `HOSTCTL kmdf status` as `Configured route: microsoft`.

On Windows NT 4.0, `nt3-4\nt4\SETUP.EXE` also offers the KMDF framework (design record 0100) as **KMDF framework (optional)** on **Reported levels**, unticked on a new installation. Tick it for drivers built on KMDF. The kit's own framework (design record 0101) is the route Setup proposes then, and `/KMDF=own` installs it in a silent run. To use Microsoft's framework files, tick the component (and, where the route page is offered, choose "Microsoft's framework files (KMDF 1.9)"), read and accept Microsoft's licence terms on the page that follows, and Setup lays the two files from the KMDF 1.9 coinstaller it carries (unmodified, Microsoft's file and not under the GNU General Public License), registers them and removes them again when you untick the component or uninstall. A silent Setup needs `/KMDF=1.9 /ACCEPTMSLICENSE` for that route, which accepts the same terms; `/KMDF=none` installs no framework. `/KMDF=1.11 /KMDFDIR=folder` installs a finished KMDF 1.11 pair that you supply from a Windows 7 or later system (Setup does not carry 1.11), and `/REMOVE-KMDF` removes the framework on a maintenance run. When a file Setup placed is in use, the removal keeps it and says so: close the program that uses it and run the removal or Uninstall again (nothing is left to a restart). Setup warns, and installs, when the kit is on a drive without file permissions (FAT) or when users who are not administrators can change the kit folder or a folder above it, since maintenance and uninstall run the kit's programs with administrator rights; letting only administrators change those folders, on an NTFS drive, removes the warning.

On Windows 95, `95\SETUP.EXE` offers the same component, unticked on a new installation, and lays the kit's own pair itself (design record 0123, section 5): its two images under `KMDF\<build>` in the kit folder, each checked against its size and SHA-256, the build's four values under `HKLM\System\CurrentControlSet\Control\WkWdf\Builds\<build>`, then `ActiveBuild`, then `Route` = `own`. It carries no Microsoft file there. `Route` is written last; an upgrade publishes the new build before it retires the old one, whose files Setup asks Windows to delete when it next starts (Setup refuses that build until then), and a change that fails puts the earlier selection back. An earlier kit's `Route` = `microsoft`, which `WINWDM.386` takes as no KMDF, becomes `own`, or goes when KMDF is left out. `HOSTCTL kmdf route` changes nothing on Windows 95, 98 and Me: the kit's one route there is Setup's. `WINWDM.386` reads `Route` once when Windows starts: the change applies from the next start, Setup's log names the configured route and build, and WINWDM's log names the route it took. Unticking the component, `/REMOVE-KMDF` or Uninstall removes what Setup placed, `Route` with it; Setup asks Windows to delete the framework's files when it next starts, and a later run of Setup finishes what stays.

On Windows 2000, XP and Server 2003 a vendor package's own installer lays the files for KMDF 1.9. `HOSTCTL kmdf extract SOURCE [DESTDIR] [/FORCE]` lays the two files for you from the KMDF 1.9 coinstaller (`WdfCoInstaller01009.dll`, any copy you hold) or from a folder that already holds `wdfldr.sys` and `wdf01000.sys`; DESTDIR is `System32\Drivers` unless you name another, a file that is there and differs is kept unless you add `/FORCE`, and `HOSTCTL kmdf register 1` follows. If an earlier run of `HOSTCTL kmdf extract` or of WKWDFX was stopped and its record (`KmdfPending`) could not be finished, `kmdf extract` names the file that blocks it and refuses until that file holds the bytes named or is deleted by hand; `WKWDFX remove` checks the files first, keeps a framework file it laid that was changed afterwards (and says so), and refuses, naming the file and writing nothing, when an original it replaced was changed. Limit of KMDF 1.11: its coinstaller (`WdfCoInstaller01011.dll`) carries the two files only as MSDelta patches inside a Windows 7 servicing cabinet (`Windows6.1-KB2685811-x86.cab`), which HOSTCTL does not apply. Given that coinstaller, `HOSTCTL kmdf extract` writes the servicing cabinet out, lays no framework file and ends with return code 3. Expanding that cabinet gives only the patches, and HOSTCTL does not apply them. Give HOSTCTL a folder that holds the two finished files, taken from a Windows 7 or later system. Two limits, stated plainly (maintainers: "Document both"): the coinstaller form uses the system's `cabinet.dll`, which Windows NT 3.1, 3.50, 3.51 and 4.0 do not have, so on those systems HOSTCTL and WKWDFX read the cabinet with their own reader (design record 0100, section 4); and the finished KMDF 1.11 files `wdfldr.sys` and `wdf01000.sys` come from a Windows 7 or later machine, not from the coinstaller. To `wdfldr.sys` alone the host reports Windows 2000 (major 5, minor 0) as the system version, because the loader refuses to start below it; every other driver sees the real version (maintainers: "Report 5.0 to wdfldr only"). The host answers the framework's run-time name lookups only at approximate WDM 6.00 (`HOSTCTL wdm120 600`, effective at the next start of the host); at the default level every lookup answers nothing, which is the case KMDF 1.9 handles on Windows 2000.

#### Installing the own KMDF pair on NT 3.x

On Windows NT 3.1, 3.50 and 3.51, the Program Manager wizard
(`nt3-4\SETUP.EXE`) installs the kit's own framework: tick **KMDF
framework (optional)** on **Reported levels** (see [Selecting the
KMDF framework](install.md#selecting-the-kmdf-framework) for the switches
and for when the box is unavailable). The own route runs on any number of
processors, and the kit may be on any local volume that Setup can open and flush, FAT on NT 3.1 included: every
name it uses is an 8.3 name. On NT 3.1 and 3.50 with more than one
processor, WDMHOST checks at each start that it can reach every processor
and refuses the own route when it cannot.

1. Install the kit with the wizard, the KMDF box ticked.
2. If WDMHOST is absent, follow the `HOSTCTL host register` instructions
   above to install it from the kit's `nt3-4\host\` folder. The wizard stages
   its settings for HOSTCTL to apply when it registers the host.
3. Restart Windows so the host captures the route at its next start.
4. Run `HOSTCTL kmdf status`. The own selection shows
   `Configured route: own`, and `Host state: own` says the host took it.
5. Follow the `HOSTCTL install` and `HOSTCTL start` steps above for
   your KMDF driver's SYS and INF files.

`HOSTCTL kmdf status` prints, on NT 3.1 to 4.0, a `Host state` line with
the host's decision for the running boot: `own`, `microsoft`, `off`
(NT 4.0 only), `refused processors` (the host could not read the
processor mask, or, on NT 3.1 or 3.50 with more than one processor, a
check of its per-processor threads failed; its log names the check),
`refused region`
(NT 3.1 without a kernel capability the own loader's mutex needs), `refused
0x<status>` (the route could not be captured) or `failed 0x<status>`
(the own framework failed to load later). "Host state: unknown (the host
did not publish its state this boot)" means the host has written no
decision since Windows started.

`HOSTCTL kmdf route own` and `HOSTCTL kmdf route microsoft` run on NT
3.1, 3.50 and 3.51 as on NT 4.0 and apply from the next Windows start.
The switch to Microsoft's route needs Microsoft's pair registered with
`HOSTCTL kmdf register 1` and the host at WDM 6.00 (`HOSTCTL wdm120
600`). The switch to the own route is refused when the host state is
`refused processors`.
When the host refused this boot's route, a working selection can still be
switched while WDMHOST is stopped. A broken selection (an own route whose
build is missing, say) is repaired with `HOSTCTL kmdf route microsoft`,
which then needs neither Microsoft's pair nor WDM 6.00: it says "KMDF
route set to microsoft for the next Windows start. The RDC framework is no
longer selected: KMDF clients bind no framework until one is installed."
If HOSTCTL says "Restart Windows with WDMHOST registered, then retry.", do
that and run the command again.

To remove the own pair, clear the box in a maintenance run of the wizard,
or run Uninstall. If the running Windows still uses the own build, Setup
clears its selection for the next start, leaves the files in place and
asks for a restart; restart Windows and run Setup or Uninstall again to
finish.

Without the wizard, the kit's console helper `nt3-4\kmdf\WKWDFX.EXE`
installs and removes the own pair by hand. Run it as an administrator,
with `<kit-root>` the full path to the unpacked kit and the destination
folder created first (`md %SystemRoot%\WINWDM`):

```
<kit-root>\nt3-4\kmdf\WKWDFX.EXE /SETUP install <kit-root>\nt3-4\kmdf %SystemRoot%\WINWDM /SOURCE=own
<kit-root>\nt3-4\kmdf\WKWDFX.EXE /SETUP remove /SOURCE=own /DEST=%SystemRoot%\WINWDM
<kit-root>\nt3-4\kmdf\WKWDFX.EXE /SETUP status /SOURCE=own /DEST=%SystemRoot%\WINWDM
```

Give `SOURCE` as the full path of the folder holding `WKWDFX.EXE`,
`OWN.MET`, `WDFLDR.SYS` and `WDF01000.SYS`, spelled as the helper's own
folder (letter case aside) and without a trailing backslash; quote paths
that contain spaces. On success the install prints `Published own KMDF
build ...`. If Microsoft's framework was already selected, WKWDFX keeps
that selection. `status` reads and changes nothing. Its exit code is 0
for an installation in place and checked, 16 for none, 17 for an
unfinished install, 20 and 22 for an unfinished upgrade before and after
its commit point, 21 for an unfinished removal, 5 for an installation of
another owner or kit folder, 18 for one that fails its checks and 25 for an
installation whose pending KMDF route is malformed (repair it with
`HOSTCTL kmdf route own` or `HOSTCTL kmdf route microsoft`); run
`install` or `remove` again to finish an unfinished one. `remove` ends
with 6 when the running Windows still uses the own build (restart and run
it again) and with 23 when WDMHOST runs without a KMDF snapshot (nothing
was changed; restart and retry). `install` ends with 26 when WDMHOST
refused the framework on this computer's processors at this start (nothing
was changed; its log names the check). WKWDFX lists every command and exit
code when its arguments match none of them. The wizard takes over a pair installed this way in
its kit folder.

### Hosted PCI USB controllers

Run `HOSTCTL controllers` to list PCI USB controllers known to WDMHOST and
its recorded `\Device\ScsiPortN` objects. With inventory version 2,
the command also shows each disk whose NT class name and SCSI address
can be joined to a live controller and storage node. Each disk line
gives `\Device\HarddiskN`, port, path, target and LUN, and both node
numbers. On a shared port, the storage provider registers each slot
with its function device so disks on the same port can appear under
different controllers. Dedicated UAS ports use the port's creation
origin. Disks without a confirmed live association are omitted.

`HOSTCTL controllers /machine` emits tab-separated ASCII records.
Version 2 adds the disk count to the H record and uses D records for
disks. With version 1 WDMHOST, HOSTCTL prints the original controller
and port records. See [design record 0056](../design/0056-host-controller-inventory.md)
for the public device control, field layout and association limits.

### The registry key of a device: HOSTCTL nodekey

`HOSTCTL nodekey N` prints the registry key of node N of `HOSTCTL tree`: its
state, what it is, its driver's service, its device and instance IDs and
`Devices\<key>`, the key under `Services\WDMHOST` that a hosted driver opens
with `IoOpenDeviceRegistryKey`. `HOSTCTL nodekey` with no number prints every
node. A node that has been removed is shown as gone, without a key, and a
device plugged in again has a new number. Exit code 0 is success, 1 is a
number that is not in the tree or a failed request, and 2 is a host that does
not give keys.

`HOSTCTL nodekey /machine` emits one tab-separated ASCII record for each node:
`K`, the node, the next node, the parent node, the result (0 live, 1 no key
yet, 2 gone, 3 absent), the state (as in `HOSTCTL controllers /machine`), the
kind (1 PCI function, 2 USB device, 3 USB function, 4 child of a hosted
driver), the flags (1 the host keeps values marked no-clobber, 2 the key lasts
for this attachment only), then the key, the device ID, the instance ID and
the service. 4294967295 stands for no node. In the four texts, `%` and four
hexadecimal digits stand for a space, a hyphen, a percent sign and every
character that is not printable ASCII, and `-` alone for an empty text.
A program gets the same from `\\.\WDMHOST` with the request of
`src/include/wkhostkey.h`.

### USB drivers through WINUSB

With WINUSB's NT driver (`winusbnt.sys`, a separate package) installed,
the host registers as a WINUSB client. An INF match on
`USB\VID_xxxx&PID_yyyy` or `USB\Class_xx` starts the hosted driver on a
USB PDO with usbhub-style IDs. `HOSTCTL usb` lists devices and matches.

The PDO translates descriptor, configuration, alternate-setting and
endpoint-zero requests into WINUSB calls. Bulk and interrupt transfers are
asynchronous and cancellable. Version 4 of WINUSB's client interface also
supports ASAP isochronous transfers of up to 256 packets and returns each
packet's length and status. The first transfer on each selected pipe must
run at `PASSIVE_LEVEL`. Until that submission succeeds the bridge rejects
elevated-IRQL transfers with `STATUS_INVALID_DEVICE_STATE`.

Pipe abort and reset issue WINUSB's endpoint abort. Clear stall and
reset-and-clear also send endpoint `CLEAR_FEATURE`. The compatibility
answer to `GET_CURRENT_FRAME_NUMBER` is success with frame zero. The port
status reports whether the bridge sees the device. Port reset and cycle
acknowledge requests for a present device. These answers supply no hardware
frame clock, port reset or port cycle.

Unplug marks the bridge device disconnected and sends surprise removal to
the hosted stack. Final removal can wait for open handles. The bridge
enumerates whole USB devices, and controller selective suspend and
function PDOs for composite devices are outside its current support.

## WDM driver images on Windows 95 and 98 (first stage)

`WINWDM.386` contains a PE loader for x86 WDM driver images. Its test path described here is built only into the test image `build/kitload/WINWDM.386`, which `build_msvc.py` builds ("Build on Linux"); `build/WINWDM.386`, the `W1xx.386` targets and so every release image answer `WK_IOCTL_LOAD` as an unknown control (design record 0029, section 8). Win32 programs reach the drivers the second stage hosts through the gateway of `docs/using/vmm-gateway.md`. With the test image, a Win32 program sends the bytes of a `.SYS` file with `DeviceIoControl` code `WK_IOCTL_LOAD` (`src/qa/load_client.c`, `LOADTEST.EXE file.sys [run]`); the VxD maps the image into locked system pages, relocates it, links its imports against the services of the VMM backend (I/O manager subset, pool, spin locks, interlocked operations, port I/O, stall, the Microsoft C 64-bit helpers) and lists every name it lacks. With nothing missing it runs `DriverEntry`, sends create, device control and close requests to the driver's first device and calls `DriverUnload`. The host's PortCls and KS helpers are built as the library `WIN95/PORTCLS.SYS` for this backend. The loader's second stage that hosted PortCls drivers on Windows 95 and 98 need, and a WinMM client, are listed in `docs/roadmap.md`, task 3.2. The [Windows 3.x startup loader](win3x-driver-host.md) is planned for release 3.

## Common buffers on NT 3.1 and 3.5

On NT 3.1 and 3.5 the HAL gives common buffers only below 16 MB. The host tries to take a contiguous reserve of up to 1 MB when it starts, and goes on with the HAL alone if it cannot. So a 32-bit bus master's common buffer, such as an xHCI controller's, can be allocated after the hosted images have loaded (design record 0077). NT 3.51 and 4.0 use the HAL alone.

## Common events

Run `HOSTCTL log events` to print retained common events in order, or `HOSTCTL log events save FILE` to save the same text. Each line gives the tick in hexadecimal milliseconds since boot, the component tag, the numeric level, the event name and any defined scalar arguments in hexadecimal. The save replaces its destination after the complete temporary file has closed. `HOSTCTL log level N` changes the running host's level and requires write access to WDMHOST.

When Setup registers the host it supplies the LogLevel and LogMirror DWORDs, only if absent, under HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST. The host reads them at startup. LogLevel accepts 1 (error), 2 (warn), 3 (info) or 4 (debug). Errors and warnings are always included. Zero or an invalid or missing value selects the build default, 2 in release builds and 4 in trace builds. LogMirror enables the common event output on port E9h only when its value is 1.

## Checking driver status with HOSTCTL

Run these from a Command Prompt in the folder that holds `HOSTCTL.EXE` (`tools\` or the Windows level folders in the unpacked kit, or the installed WINWDM folder). Each only reads, except where it says otherwise.

| Command | What it shows | Works on |
| --- | --- | --- |
| `HOSTCTL tree` | The host's device tree, one line per device, each with a node number. | NT 3.1 to 4.0 with WDMHOST running |
| `HOSTCTL nodekey [N]` | The registry key of node N, or of every node. `HOSTCTL nodekey /machine` gives tab-separated records for a script. | NT 3.1 to 4.0 with WDMHOST running |
| `HOSTCTL controllers` | The PCI USB controllers the host knows. `HOSTCTL controllers /machine` gives tab-separated records for a script. | NT 3.1 to 4.0 |
| `HOSTCTL list` | The device interfaces of the hosted drivers: path, class, reference string and target, and `(disabled)` where one is off. | NT 3.1 to 4.0 |
| `HOSTCTL level` | The WDM level each driver and library is told, and why. | NT 3.1 to 4.0 |
| `HOSTCTL maxlevel` | The WDM ceiling (or "no maximum") and the level the host implements. | NT 3.1 to 4.0 |
| `HOSTCTL wdm120` | Whether the approximate WDM option is on, off or `6.00` for the next start. | NT 3.1 to 4.0, 98 FE, 98 SE, Me, 2000, XP, Server 2003 |
| `HOSTCTL wdm120 inuse` | Lists the drivers still adopted at WDM 1.20 or 6.00, one name per line. Prints "no adopted driver remains" when none remain. Exits with code 2 if the list is too long or unreadable. | 2000, XP, Server 2003 |
| `HOSTCTL kmdf status` | The KMDF registration, the configured and active route, and the build in use. It exits 1 when no boot snapshot exists (for example on Microsoft's built-in framework). | Systems with a KMDF component |
| `HOSTCTL log` | The host's log. `HOSTCTL log /saved` shows the log saved at the last shutdown; `HOSTCTL log events` shows the common event log. | NT 3.1 to 4.0 |
| `HOSTCTL log collect REPORT.TXT` | Writes a diagnostic report (log rings and install snapshot) to a new file. Exit 0 saved, 1 not saved, 2 wrong arguments. Read it before you attach it to a report. | All systems the kit supports |

Examples from `tools\` in the unpacked kit

```
HOSTCTL tree
HOSTCTL level
HOSTCTL maxlevel
HOSTCTL wdm120 inuse
HOSTCTL kmdf status
HOSTCTL log collect C:\REPORT.TXT
```

On Windows 95, 98 and Me, `KITCHK /LOGTEXT` writes the kit's log to `KITLOG.TXT` beside the program; see [The Windows 9x log and trace switch](windows-9x-log.md) and [Collect a diagnostic report](log-collect.md).
