==============================================================================
                              RDC WinWDM 1.11.0.0
                         WDM and KMDF driver support
==============================================================================

RDC WinWDM supplies Windows Driver Model (WDM) services and the Kernel-Mode
Driver Framework (KMDF) on older Windows. The options vary by system.

  - Windows NT 3.1, 3.50, 3.51 and 4.0
  - Windows 95, 98 First and Second Edition, Me and 2000
  - Windows 2000, XP and Server 2003: optional WDM 6.00 for adopted drivers
  - Windows XP x64 and Server 2003 x64: optional RDC WinWDM KMDF

On Windows 98 First Edition, Setup offers the approximate WDM 1.20 option.

On NT and 95 it supplies the missing WDM services and hosts the drivers. On
98, Me and 2000 the system's own WDM is kept, and the optional parts add
what is missing.

On NT 3.1 to 4.0, Setup installs the WDM driver host. It starts with Windows
and runs unchanged WDM .SYS drivers such as PortCls audio.


ISSUE REPORTING
------------------------------------------------------------------------------

This software is for systems that left support long ago. It has run on a
small number of machines, and bugs are not unexpected.

Please report what you find on the project's GitHub page:

      https://github.com/Retro-Driver-Consortium/rdc-winwdm/issues

Say which Windows you used and which components you ticked.

Section 5 says what is known already, so read that first.


CONTENTS OF THIS FILE
------------------------------------------------------------------------------

  1. What you need
  2. Install
  3. Using it
  4. If something goes wrong
  5. Known limitations
  6. What is in this directory
  7. Settings
  8. Release history


==============================================================================
 1. WHAT YOU NEED
==============================================================================

  - One of the systems listed at the top of this file.
  - An administrator account on Windows NT, 2000, XP and Server 2003.
  - Room for the files. The WDM 1.20 option reserves extra memory on
    some systems. Setup says how much.

There is no installation disk. The zip is the whole kit.

Windows 3.x cannot run Setup. Its host and WIN3 installer are release 3 work.
On the x64 editions, run nt-x64\SETUP.EXE to install the kit's amd64
KMDF pair and provision its library service.


==============================================================================
 2. INSTALL
==============================================================================

  1. Unzip the whole package. Keep its folders together. You may unzip it
     elsewhere and copy it by any medium or network share.
  2. Run SETUP.EXE at the top of the unzipped folder.
  3. Follow the pages. Nothing changes until you confirm.
  4. Restart Windows 9x after Setup.

SETUP.EXE starts the installer for the system it runs on, from this
folder. It passes its command line on, so SETUP.EXE /S works from the top.

  SETUP.EXE                 the starter. Run this one.
  95\SETUP.EXE              Windows 95
  98-me\SETUP.EXE           Windows 98 First Edition, Second Edition and Me
  nt3-4\SETUP.EXE           Windows NT 3.1, 3.50 and 3.51, Program Manager
  nt3-4\nt4\SETUP.EXE       Windows NT 4.0, Explorer
  nt-x86\SETUP.EXE          Windows 2000, XP and Server 2003 (32-bit)
  nt-x64\SETUP.EXE          Windows XP x64 and Server 2003 x64

Each level folder is self-contained when copied whole with its subfolders.
On NT 4.0, keep all of nt3-4 and run the Setup in nt3-4\nt4 for Explorer.

To upgrade v1.5 to v1.10, run Setup 1.11.0.0 over it and restart Windows
when asked. Do not remove the earlier kit first. Setup keeps your WDM level,
KMDF, adopted and hosted drivers and settings. One exception: if KMDF
drivers use Microsoft's files on Windows 95, 98 or Me, Setup moves them to
the kit's own framework, which on 98 and Me needs WDM 6.00. On NT 4.0, use
the Setup that installed the earlier kit: nt3-4\nt4\SETUP.EXE for Explorer,
nt3-4\SETUP.EXE for Program Manager.
If the upgrade stops before the end, run Setup 1.11.0.0 again.

Setup 1.11.0.0 refuses to install over v1.2 to v1.4 and exits with code 2.
Remove the earlier kit with its own uninstaller and restart Windows.
On Windows XP or Server 2003 x86, if the v1.3 uninstaller said it kept
the native KMDF framework, remove the devices that use it and finish
removing the framework (the WkWdf01000 service and its files) before
installing v1.11.0.0.
Install v1.11.0.0. If rdc-usb-windows was installed, run its installer again
after installing v1.11.0.0. On NT 3.1 to 4.0, install your sound driver again,
in Info (Drivers) or with HOSTCTL install; that registers wave and MIDI. If
another program's installer put the driver back and Windows programs find no
sound device, run HOSTCTL wave install and HOSTCTL midi install from
nt3-4\host.

You may run an edition's SETUP.EXE directly instead. On any other system
the starter says so and does nothing.

Setup shows the native WDM level of the system and chooses the fully
supported defaults.

nt3-4\kmdf\ holds the matching x86 RDC WinWDM WDFLDR.SYS and WDF01000.SYS
and their package metadata. On Windows NT 3.1, 3.50 and 3.51, use
nt3-4\kmdf\WKWDFX.EXE to install or remove the own pair. Keep the helper beside
OWN.MET and the two images. See docs/using/wdm-driver-host.md in the
repository for the commands.

KMDF framework (optional) on Reported levels starts unticked on a new
installation. Drivers built on KMDF need it ticked. A silent installation
installs the own pair only with /KMDF=own. The Explorer Setup places it
under KMDF\<build> in the installed kit. On x86 Windows 2000, XP and
Server 2003 it offers the pair only when its manifest includes an owner
for that architecture. Adopted drivers also need startup capture. To
change the installed KMDF configuration, remove it in a separate
maintenance run first.

On Windows XP x64 and Server 2003 x64, run nt-x64\SETUP.EXE for the own
KMDF option. A kit with the amd64 payload carries the pair, the owner,
the boot publisher and both adopted-driver stubs in nt-x64\kmdf. Setup
installs the pair and its manifest under KMDF\amd64-<build> and refreshes
the kit's existing adopted stub copies. Restart Windows to select the new
build.

THE COMPONENTS

  - The base kit: on NT and Windows 95, the WDM kernel services and RDC WinWDM
    Info. It is always installed there.
  - Approximate WDM options (optional, unticked): add WDM services.
    On Windows 98 and Me, drivers that require a higher WDM level
    through IoIsWdmVersionAvailable still refuse to load.

Setup shows the WDM choices on its levels page.

WHAT TO TICK

  - NT 3.x, NT 4.0, Windows 95: the base kit is enough for WDM drivers.
  - Windows 98 First Edition, Second Edition and Me: Windows supplies
    WDM 1.00 on Windows 98 and WDM 1.05 on Me. Choose an optional
    WDM supplement if a driver needs its services.
  - Windows 2000: Windows supplies WDM 1.10. The base kit installs
    HOSTCTL.EXE in the kit folder for diagnostics.

The installers accept /S, /WDM=version and, on NT and 95, /WDM120.
See docs/using/install.md in the repository for switch details.


==============================================================================
 3. USING IT
==============================================================================

INFO, RDC INF CONVERTER AND UNINSTALL

  - Windows NT 3.x, and NT 4.0 with Program Manager: open Info, RDC INF
    Converter or Uninstall in the RDC WinWDM program group.
  - Windows 95, 98, Me, NT 4.0, 2000, XP and Server 2003 with Explorer:
    open Start, Programs, RDC WinWDM for Info and RDC INF Converter, and
    use Add/Remove Programs to remove the kit. Setup puts no shortcut on
    the desktop.
  - On NT 4.0 with Program Manager you can also remove RDC WinWDM through
    Control Panel's Add/Remove Programs.

THE NT DRIVER HOST

nt3-4\host\ holds the WDM driver host for Windows NT 3.1 to 4.0. It runs
unchanged WDM .SYS drivers, for example PortCls audio drivers.

To install a driver, open RDC WinWDM Info as an administrator, choose
Drivers, then Install, and pick the driver's INF file. Restart Windows if
Info asks. To remove it, select it there and choose Uninstall.

You can also type the commands. Copy the driver and its INF to the
machine, then use HOSTCTL:

  nt3-4\host\HOSTCTL install NAME C:\DRIVERS\NAME.SYS /inf C:\DRIVERS\NAME.INF
  nt3-4\host\HOSTCTL start

For a sound driver, install also does what these two do:

  nt3-4\host\HOSTCTL wave install    (WinMM waveOut/waveIn through the host)
  nt3-4\host\HOSTCTL midi install    (WinMM midiOut/midiIn through the host)
  nt3-4\host\HOSTCTL midi remove     (remove the kit's WinMM MIDI registration)
  nt3-4\host\HOSTCTL midi [reference] (test a hosted KS MIDI filter, default Uart)
  nt3-4\host\HOSTCTL boot            (start the host with the system)

Run install, host register, wave install and midi install only with the
copy of HOSTCTL in nt3-4\host, or the one in WINWDM\HOST under Windows, where
Setup puts it with the files it needs. Use one of these two to place the
stream library. The other copies serve diagnostics.
RDC WinWDM Info shows the host under Drivers, WDM driver host.

THE WDM 1.20 OPTION

By default NT reports WDM 1.10 and Windows 95 reports WDM 1.0. The WDM
1.20 option adds Windows XP's services that those systems lack. Some are
approximations. Choose the option in Setup if a driver needs the
additional services.

On Windows 98 First Edition, Second Edition and Me, Setup offers these choices.

  - Add WDM 1.20 services (approximate)
  - Add WDM 6.00 services (approximate)

Either option loads WKW120.VXD at startup and adds services system-wide
for drivers using their existing loaders. Windows 98 keeps WDM 1.00
and Me keeps WDM 1.05. Drivers must probe the exports they need. A driver
that requires WDM 1.10, 1.20 or 6.00 through IoIsWdmVersionAvailable
still refuses to load with either option. When the required bindings
are complete, PsGetVersion and RtlGetVersion report Windows XP (5.1.2600)
with the 1.20 option and Windows 7 Service Pack 1 (6.1.7601) with the
6.00 option. On Windows 2000, use HOSTCTL to adopt each driver that needs
the supplement.

The NT backend installs WINWDM.SYS. The enhanced-mode backend installs
WINWDM.386. The implemented APIs and the vendor driver coverage are
described in the repository this kit is released from (README.md and
docs/using there).


CONVERTING A NEWER DRIVER (RDC INF Converter)

INFCONV.EXE rewrites a newer driver INF so older Windows can attempt to
install it: it writes a copy of the driver folder with the INF rewritten
for the Windows you choose; the original is not changed. It also reports
which of the driver's imports rdc-winwdm provides for the selected
Windows version.

  1. Start RDC INF Converter from the RDC WinWDM group (Start, Programs,
     RDC WinWDM, or Program Manager), or run tools\INFCONV.EXE from this folder.
  2. Choose the driver folder.
  3. Check the target Windows and bitness.
  4. Press Convert, and read the warnings and missing functions.
  5. On NT 3.1 to 4.0, press Install. On other systems, install from the
     new folder with Add Hardware or Have Disk.

From a command prompt: INFCONVC <driver folder> [/os ID] [/arch x86|x64]
[/out DIR]; INFCONVC /? lists the systems.


==============================================================================
 4. IF SOMETHING GOES WRONG
==============================================================================

  - Restart Windows 9x after Setup. Info may not show the kit before that.
  - Run Setup again as an administrator on NT.
  - Check that the system is on the list at the top of this file.
  - On NT, HOSTCTL log shows the driver host's log, and RDC WinWDM Info shows
    it under Drivers.
  - Use Uninstall to remove the kit.
  - If it still fails, report it (see ISSUE REPORTING). Include the Windows
    version, the components you ticked and what you saw.


==============================================================================
 5. KNOWN LIMITATIONS
==============================================================================

The full list is docs/using/known-limitations.md in the repository.

May be fixed in a later version:

  - Network drivers are not supported.
  - Do not give one controller to both RDC WinWDM and the WINUSB driver.
  - On NT 3.51, closing a camera capture pin can hang.
  - NT 3.1 to 4.0: if the power fails while a driver is installed or starts
    for the first time, Windows may not start again. Keep the power on, and
    shut Windows down properly before you switch the computer off.
  - Windows NT 3.1 to 3.51: if the power went off early in a first
    installation by Setup 1.9 or earlier, Setup stops with "Setup needs an
    empty WINWDM folder under Windows." Rename the WINWDM folder in the
    Windows folder, for example to WINWDM.OLD, then run Setup again. Once
    RDC WinWDM works, you can delete the renamed folder.
  - Windows 95: if an upgrade to 1.7 left you without sound, restart Windows
    and install 1.11.0.0 over it; the WDM sound driver is turned on again.

Caused by Windows itself:

  - Windows 95 can hang at shutdown in rare cases, also without RDC WinWDM.
    If the screen stays for several minutes, switch the computer off and on
    again. Windows may then check the disk.
  - Windows 98 and Me: a driver that requires WDM 1.10, 1.20 or 6.00 through
    IoIsWdmVersionAvailable still refuses to load with either WDM option.
  - Windows 98 and Me: if the power fails within minutes after Setup,
    Windows can lose what Setup registered. Run Setup again.

==============================================================================
 6. WHAT IS IN THIS DIRECTORY
==============================================================================

  SETUP.EXE            the starter: runs the right installer below
  readme.txt           this file
  LICENSE              the licence of the code (GPL 2 or later)
  licenses\            notices of the third-party parts:
    NSIS.txt             the installer stub and plugins
    Open-Watcom.txt      the Open Watcom run time
    MinGW-w64.txt        MinGW-w64 declarations
    GCC-runtime-library-exception.txt
    Windows-Driver-Frameworks.txt
  SHA256SUMS           the SHA-256 of every file, for checking the zip
  95\                 Windows 95 Setup and WDMWAV16.DRV
  98-me\              Windows 98 and Me Setup
  98-me\fe\           QEMUAUD.INF for QEMU USB audio on Windows 98 FE
  nt3-4\              NT 3.x Setup, Info, Uninstall and WDM drivers
  nt3-4\nt4\          Windows NT 4.0 Explorer Setup
  nt3-4\host\         WDMHOST.SYS, HOSTCTL.EXE, WDMWAVE.DLL, WAVETEST.EXE
                       and STREAM.SYS
  nt3-4\audio\        PORTCLS.SYS and KS.SYS for native pre-WDM NT
  nt3-4\usb\          USBD.SYS for native pre-WDM NT
  nt3-4\kmdf\         x86 KMDF images, OWN.MET and WKWDFX.EXE
  nt-x86\             Windows 2000, XP and Server 2003 Setup
  nt-x64\             XP x64 and Server 2003 x64 Setup
  nt-x64\kmdf\        amd64 KMDF images, OWN.MET and the adopted-driver
                       stubs, WKS600L.SYS and WKS600U.SYS
  sdk\                winwdm.lib (NT) and winwdm-vmm.lib (VMM)
  tools\              KITCHK.EXE, HOSTCTL.EXE, INFCONV.EXE and INFCONVC.EXE

The level folders also carry HOSTCTL and both RDC INF Converter programs,
with INFCONV.ID, by which Setup checks them. Setup installs the converter
from these files: copy the whole folder, not SETUP.EXE alone.
An x86-only kit omits nt-x64.

The source is the repository this kit is released from, at its tag:
https://github.com/Retro-Driver-Consortium/rdc-winwdm


==============================================================================
 7. SETTINGS
==============================================================================

On NT the driver host reads values under
HKLM\System\CurrentControlSet\Services\WDMHOST. The ones a user may set:

  WdmMaxLevel      the highest WDM level reported (0x100, 0x105, 0x110, 0x120)
  WdmLevel         the level told to drivers with no setting of their own
  WdmApproximate   1: the approximate WDM 1.20 option
  IgnoreLevels     1: ignore all of the level settings above

On Windows 95 the approximate option is WdmApproximate=1 in the [WINWDM]
section of SYSTEM.INI. On NT, HOSTCTL wdm120 on sets it. docs/using/
wdmhost-keys.md in the repository lists every key.


==============================================================================
 8. RELEASE HISTORY
==============================================================================

1.11.0.0

  - Setup 1.11.0.0 upgrades an installed v1.5 to v1.10 in place and keeps its
    settings.
  - No driver has changed since 1.10.
  - Windows 95, 98 and Me: while Setup looked at WININIT.INI, no other
    program could write to it. Windows could show a box that the file is in
    use, and the other program could lose its entry. Setup no longer keeps
    the file to itself.
  - Windows NT 4.0: if WDMHOST.SYS in System32\drivers is not one of the
    kit's, Setup still puts its own there, but keeps the other one beside it
    as WDMHOST.B01, or under the next free number. Before, it was
    overwritten.
  - Windows 2000: Uninstall could delete another program's WKW120.SYS,
    WKW120L.SYS, WKW120U.SYS or WKW120A.SYS if an earlier Setup had been cut
    off before it placed its own. It now leaves that file, as long as
    the copies that such a Setup left in its own folder are still there.
  - Windows 95, 98 and Me: if the power failed while Setup copied the KMDF
    framework, Setup run again did not install the framework. It does now,
    also after such a failure with 1.10.
  - Windows 95: if the power failed during Uninstall, Setup run again could
    stop with an error. It now repairs the installation.
  - Windows 98 and Me: if the power failed shortly after an installation or
    an upgrade with WDM 1.20 or 6.00, Windows could start with files missing
    or with the earlier version's. Setup now has Windows write them to the
    disk first.
  - Windows 98 and Me: an upgrade of a kit with WDM 1.20 or 6.00 deleted
    files that you had put into SYSTEM\WKW120 under Windows. It keeps them
    now.
  - RDC WinWDM Info on Windows 98, Me, 2000, XP and Server 2003: the texts
    at the top of the window no longer stand on white. The window and its
    texts take the colours of the Windows colour scheme.
  - Windows 95 and NT 3.1 to 4.0: with a colour scheme that writes in white,
    the texts beside the boxes and buttons of Info and of the Program
    Manager Setup were white on light grey. They are black now.
  - RDC INF Converter: for Windows before Vista: if a driver's INF has a
    section PciASPMOptOut of its own, and its install section names it with
    Needs= and includes machine.inf, the driver keeps the registry settings
    of that section.

1.10

  - Setup 1.10 upgrades an installed v1.5 to v1.9 in place and keeps its
    settings.
  - Another program's installer can bring RDC WinWDM with it: SETUP.EXE
    /REDIST installs or upgrades it without a question, only if needed.
    SETUP.EXE /REDIST /STATUS only looks. docs/using/redistributable.md in
    the repository has the switches and exit codes.
  - RDC INF Converter is a file of its own beside each SETUP.EXE. Setup
    installs it as before. Copy your system's whole folder, not SETUP.EXE
    alone.
  - Windows NT 3.1 to 3.51: if the power goes off during a first
    installation, run Setup again and it finishes the installation.
  - Windows 95, 98 and Me: Setup could miss a change to its files that waits
    for the next start of Windows, and upgrade over it. It now asks you to
    restart Windows first.
  - Windows NT 4.0 with Program Manager: nt3-4\SETUP.EXE installs again.
    Since 1.7 a new installation ended with "Setup could not finish."
  - On NT 3.1 to 4.0, FTDI's own USB serial driver gets its COM ports.
    Convert the driver with RDC INF Converter and install it with the
    commands in the report. Each adapter gets the first free name from COM3
    up and keeps it.
  - HOSTCTL takes over all settings of a driver's INF. Long binary values and
    lists were cut, and only the first AddReg line was read. For a driver
    that is installed already, run its HOSTCTL install command again.
  - On NT 3.1 to 4.0 with WDM 6.00 chosen, drivers find 71 more kernel
    exports of newer Windows versions, or a more exact form of them. Some
    are approximate or missing on some of these systems. ZwOpenKeyEx stays
    out, because these systems have no kernel handles and a driver could use
    a wrong key. SeSetAuditParameter and SeComputeAutoInheritByObjectType
    stay out, because Microsoft does not say what they do.
  - RDC INF Converter: INF files whose sections name each other in a circle,
    and very large INF files, no longer hold it up.
  - RDC INF Converter's report says more plainly what it could not check,
    such as a compressed driver file.

1.9

  - Setup 1.9 upgrades an installed v1.5 to v1.8 in place and keeps its
    settings.
  - Drivers that use WMILIB.SYS now load on NT 3.1 to 4.0 and on Windows 95,
    where Windows has no such file.
  - On Windows 98 and Me, drivers that use cng.sys work if you choose WDM
    6.00. Only AES and SHA-1 are available.
  - On Windows 98 First Edition, the WDM 1.20 and 6.00 options supply the
    controller, video, memory-test, beep and version functions that they
    supply on Second Edition and Me.
  - Windows 95: a driver that kept sending requests without ever waiting
    could stop Windows, for instance when its device was unplugged. This is
    fixed.
  - Windows 95: unplugging a USB serial adapter that uses FTDI's own driver
    and plugging it in again could crash or hang Windows.
  - Windows 95: a driver that reads or writes a device directly no longer
    loses a little memory with each request.
  - Windows 95: a few functions now answer as they do on other Windows
    versions, among them those for double-byte code pages and for reading
    numbers from text.
  - Windows 95: a sound driver that offers its playback only under a name of
    its maker's own, not as a standard sound device, is no longer listed as
    a sound device. 1.8 listed it.
  - On NT 3.1 to 4.0, a driver with several devices is told each device's own
    earlier power state.
  - On NT 3.1 to 4.0, a driver's debug messages reach a kernel debugger.
  - On Windows 95 and NT 3.1 to 4.0, the search for sound and MIDI devices no
    longer opens devices of other kinds, such as a serial port.
  - RDC INF Converter keeps more filter drivers for Windows 95, 98 and Me.
  - RDC INF Converter's list of missing functions holds driver functions
    only.
  - Windows 98 and Me: after an upgrade that was cut short, Setup keeps the
    earlier copy of the WDM supplement until every file of the new one is in
    place.

1.8

  - On NT 3.1 to 4.0, install and uninstall WDM drivers from RDC WinWDM
    Info (Drivers) without typing. RDC INF Converter has an Install button
    that does the same with a converted driver.
  - Windows NT 3.50 and 3.51 no longer stop with STOP 0x0000007F at the
    start when a USB sound device is connected. If a computer with 1.7 stops
    this way at every start, unplug the device, start Windows, run Setup 1.8
    and restart.
  - On NT 3.5 and 3.51, Uninstall no longer refuses with "The KMDF helper or
    OWN.MET is not the one this program carries"; 1.7 could. From 1.7, run
    Setup 1.8 over it, then Uninstall.
  - On NT 3.1 to 3.51, Setup installs and registers the driver host; no
    HOSTCTL command is needed. Uninstall removes it again unless drivers are
    registered in it, in Explorer as in Program Manager.
  - On NT 3.1 to 3.51, Setup keeps WDMWAVE.DLL in the WINWDM folder, beside
    HOSTCTL.EXE.
  - Setup checks its files much faster, above all on Windows 2000.
  - On NT 3.1 to 4.0, playback has far fewer 10 ms breaks that the driver
    host put between a program's buffers, heard most with the software
    mixer.
  - On NT 3.1, after HOSTCTL early off, the first program that uses sound
    now finds the sound devices instead of waiting 10 seconds and finding
    none.
  - Windows 95: an upgrade keeps the sound. An upgrade could turn the WDM
    sound driver off; 1.8 leaves it on, and replaces a changed driver file
    when Windows next starts.
  - On NT 3.1 to 4.0, Setup and Uninstall no longer delete or overwrite a
    file of another program named RDCWDMH.N16, RDCSTRM.N16 or RDCWDMH.SYS
    in System32\drivers. If Setup needs one of these names and another file
    has it, it stops before it changes anything and names the file in its
    log.
  - Windows 95, 98 and Me: a log that survives a hang. KITCHK /HANGLOG=1 turns
    it on; it is off unless you turn it on.

1.7

  - On Windows 95 and NT 4.0, a first Explorer Setup without switches starts
    at the fully supported WDM level: 1.00 on Windows 95 and 1.10 on NT 4.0.
    Before, it started at WDM 6.00 (approximate), or at 1.20 (approximate) on
    NT 4.0 with a WDMHOST service that another installation registered. The
    approximate WDM 1.20 and 6.00 choices are still offered, unticked. Setup
    run over an installed kit keeps its level, except where it moves the kit
    off Microsoft's KMDF files on Windows 98 and Me, as described below. The
    Program Manager wizard on NT 3.1 to 4.0 already started at 1.10.
  - KMDF framework (optional) starts unticked on a new installation, on every
    system. Tick it if you have drivers built on KMDF. A silent installation
    installs the framework only with /KMDF=own; 1.6 installed it without a
    switch on NT 4.0, 2000, XP and Server 2003. A silent installation without
    switches on XP and Server 2003 therefore keeps the system's WDM level,
    where 1.6 also selected WDM 6.00. An upgrade keeps KMDF where it is
    installed.
  - On Windows 95, Setup can install the kit's own KMDF framework. KMDF
    framework (optional) is now offered on Windows 95 and OSR2, and keeps the
    WDM level you choose. Setup lays the
    kit's own pair, checks each file, and selects it for the next start of
    Windows. An earlier kit's choice of Microsoft's framework files there
    changes to the kit's own.
  - Microsoft's KMDF files are no longer used on Windows 95, 98 and Me; KMDF
    drivers run there on the kit's own framework. When the installed kit's
    KMDF drivers run on Microsoft's files, Setup selects the kit's own
    framework, tries to remove the files that WKWDFX laid and recorded, and
    asks for a restart. On 98 and Me it raises a lower WDM level to 6.00,
    which the framework needs. /KMDF=none goes on without installing the
    framework. Other files, and files that were changed, stay and are not
    used.
  - Setup 1.7 upgrades an installed v1.5 or v1.6 in place and keeps its
    settings. This holds on Windows 95, 98 and Me and on NT 3.1 to 4.0 as on
    the later systems. Run it over the earlier kit, then restart Windows. It
    keeps the WDM level, KMDF, adopted and hosted drivers and their settings;
    Microsoft's KMDF files on Windows 95, 98 and Me are the exception
    described above. It still refuses v1.2 to v1.4.
  - On Windows NT 4.0, removing a kit that has the KMDF framework can take a
    restart and a second run of Uninstall. The driver host now starts with
    Windows and uses the framework from then on. Uninstall says so when it is
    needed.
  - On Windows 98 First Edition, Setup offers the RDC KMDF framework (KMDF 1.9
    and 1.11), as on 98 Second Edition and Me.
  - On Windows 98 and Me, Setup replaces a WDM supplement that differs from
    its own when it is run over an installed kit, and a restart in the middle
    of the replacement loads a whole supplement driver.
  - USB keyboards and mice work. They were found but gave no input. The driver
    host now starts with Windows, before Windows looks for keyboards and mice.
    This also repairs an installed RDC USB 0.2.0.0: upgrade RDC WinWDM and
    restart; USB Setup need not be run again.
  - The driver host and all its drivers now start with Windows. Keyboards,
    mice and touch screens start first; disks, sound, serial ports and all
    other devices follow once Windows has given the drive letters. Before, all
    started on demand unless you ran HOSTCTL boot. An upgrade changes this
    too. To go back, run HOSTCTL early off and restart; later upgrades leave
    it off. A start setting you changed by hand is kept.
  - Drive letters stay as they are. With HOSTCTL boot USB disks could take
    letters of other drives; they now get theirs after Windows has given its
    own.
  - If Windows does not start after you install a hosted driver, press SPACE
    at the start and choose Last Known Good.
  - The USB Tree of rdc-usb-windows shows each USB controller's driver, ports
    and log again on NT 3.1 to 4.0. Use rdc-usb-windows 0.2.0.0 or later: an
    earlier USB Tree does not find the driver of a controller with this
    release. Not tested with a controller behind a PCI bridge.
  - HD Audio with WDMHDA on Windows 95 and NT 3.1 to 4.0. The unchanged
    WDMHDA 0.27 driver, written by Andrew Hoffman, plays sound from Windows
    programs on Windows 95 and on NT 3.1, 3.50, 3.51 and 4.0. RDC WinWDM
    does not include it: download it from its author,
    https://github.com/andrew-hoffman/WDMHDA, and convert it with RDC INF
    Converter; on NT install it with HOSTCTL. Several programs can play at
    once, and Volume Control sets the volume. It was tested only in the QEMU
    emulator, not on a real computer. On Windows 95, Setup now turns the WDM
    sound driver on, also in a silent run and in an upgrade; 95\SETUP.EXE
    /SOUND95=off or UNINST.EXE /SOUND95=off turns it off and it stays off.
    Windows 98 and Me use their own sound support.
  - On Windows 95, Device Manager shows WinWDM's sound device as RDC WinWDM
    audio.
  - On NT 3.51 and 4.0, a program that used sound right after a sound driver
    was installed, before the restart, could crash. This is fixed. Earlier
    releases have the same fault.
  - On Windows 95, Windows could hang while it started. This is fixed. Earlier
    releases have the same fault.
  - RDCCNG.SYS gives correct SHA-1 and HMAC-SHA-1 results. In 1.3 to 1.6 they
    were wrong. AES was correct. Setup installs this file on Windows 95 and NT
    4.0 with WDM 6.00; no driver the kit supports is known to use it.
  - On Windows 95, drivers that import MmPageEntireDriver or
    MmResetDriverPaging load.
  - On NT 3.1 to 4.0 with WDM 6.00, IoIsWdmVersionAvailable(6,1) answers
    FALSE, as on Windows 7.
  - On NT 3.1 to 4.0 with WDM 6.00, these functions now do what their
    documentation says or what Windows 7 does, as closely as these systems
    allow: IoConnectInterruptEx, IoDisconnectInterruptEx,
    ObDereferenceObjectDeferDelete, EtwWrite,
    PoRegisterPowerSettingCallback, RtlIsNtDdiVersionAvailable,
    RtlIsServicePackVersionInstalled, RtlRandomEx, PoSetSystemWake and
    PoGetSystemWake.
  - On NT 3.5 to 4.0, KeAreApcsDisabled works on any service pack.
  - On NT 3.1 and 3.5, KeSetTargetProcessorDpc is there on computers with one
    processor, and RtlRaiseException passes its whole exception record to the
    driver's handler.
  - On NT 3.1 to 4.0, ExEventObjectType and ExSemaphoreObjectType are the
    system's own object types.
  - On Windows 95 and NT 3.1 to 4.0, PoRegisterDeviceForIdleDetection asks an
    idle device to power down.
  - On Windows 95, ZwCreateFile and ZwOpenFile accept delete on close and
    uncached access, ZwCreateFile accepts supersede, and
    IoRegisterPlugPlayNotification tells a driver when the hardware profile
    changes.
  - NT 3.1 to 3.51: drivers can save and use the floating-point registers
    (KeSaveFloatingPointState), on the kernels WDMHOST.SYS knows. On NT 3.5 to
    4.0 a driver's timer resolution request (ExSetTimerResolution) takes
    effect.
  - Windows 95: drivers that use floating-point code in a DPC now load and
    run. On Windows 95 a save is possible at DISPATCH_LEVEL only; other saves
    answer STATUS_ILLEGAL_FLOAT_CONTEXT. With the WDM 1.20 option, a driver's
    timer resolution request takes effect, in whole milliseconds.
  - NT 3.1 to 4.0: a setting an INF marks as not to be replaced keeps the
    value you gave it when Windows starts again. HOSTCTL nodekey shows the
    registry key of a device.
  - HOSTCTL install with several /inf files now writes each file's settings
    under its own devices; 1.6 wrote those of the second and later files under
    wrong keys.
  - The Program Manager wizard installs the RDC KMDF framework on NT 3.1, 3.50
    and 3.51. Tick KMDF framework (optional) on Reported levels. In a silent
    run /KMDF=OWN installs it, /KMDF=NONE leaves it out and /REMOVE-KMDF
    removes it. It runs on any
    number of processors: on NT 3.1 and 3.50 with more than one, WDMHOST
    flushes the DPC queues through one thread bound to each processor, checks
    them at each start and refuses the framework, naming the check in its log,
    when a check fails. On NT 3.1, 3.50 and 3.51 with more than one processor
    it was tested only by test programs, not on a running system. Every name
    the framework's installation uses is an 8.3 name, so the kit may be on NT
    3.1's FAT. On NT 3.x Setup's log is WWSETUP.LOG in the temporary folder.
    Uninstall removes the framework first and, when Windows still uses it,
    asks for a restart and keeps the kit until it is run again. Before, the
    own pair was installed by hand with WKWDFX.EXE.
  - HOSTCTL kmdf route runs on NT 3.1, 3.50 and 3.51, and HOSTCTL kmdf status
    shows the host's decision for the running boot as Host state.

1.6

  - Setup 1.6 upgrades an installed v1.5 in place and keeps its settings.
    Run it over v1.5, then restart Windows. It still refuses v1.2 to v1.4.
  - On Windows 95, ports of USB serial adapters work. Windows now names and
    starts the port that a hosted driver adds. rdc-usb-windows 0.2.0.0 or
    later installs the serial driver.
  - On Windows 95 and NT 3.1 to 4.0, Info lists the drivers that use
    rdc-winwdm, with each driver's file, device or service, state and WDM
    level.

1.5

  - On Windows 95, WDM drivers of PCI devices behind a PCI-to-PCI bridge
    get the device's configuration space.
  - INF Converter: the 98, 98 SE and Me targets check usbd.sys, ks.sys,
    portcls.sys, stream.sys and the HID class modules against what each
    edition exports.
  - On Windows 98 SE and Me, a KMDF driver whose device is present when
    Windows starts now runs. Windows starts such a driver before its file
    system is ready, so the framework refuses it and the device stopped
    with code 2. rdc-winwdm now asks Windows to start the device once more
    when Windows has finished starting. A USB device left plugged in at
    power-on may still need unplugging and plugging in again after the
    desktop appears. KITCHK /STARTREFUSED=0 turns the retry off.
  - Moving from v1.4: Setup refuses an installed v1.4. Remove it with its
    own uninstaller, restart, then install v1.5.

1.4

  - The kit is arranged by Windows level: 95, 98-me (with fe), nt3-4 (with
    nt4), nt-x86 and nt-x64, with tools and sdk beside the top SETUP.EXE. Each
    level folder holds its own Setup and what that Setup installs.
  - The NDIS layers and the WPA and WPA2 supplicant were removed in this release. Keep v1.3 if you need them.

1.3

  - Optional NDIS 6.20 support for Windows 7 network drivers on Windows 95
    and NT 3.1 to 4.0, and wired Ethernet on Windows 98 SE and Me.
    The WPA child Setup offers the x86 component on Windows 2000, XP and
    Server 2003, and the x64 component on XP x64 and Server 2003 x64, any
    service pack; the x64 component installs the kit's amd64 KMDF pair
    itself.
  - Optional WDM 6.00 for adopted drivers on Windows 2000, XP and Server
    2003.
  - RDC WinWDM's own KMDF on supported x86 systems and on Windows XP x64
    and Server 2003 x64 with the amd64 payload.
  - WPA and WPA2 on Windows XP and Server 2003, including x64.
  - Windows XP-class NDIS 5.1 drivers on Windows 98 SE and Me.
  - Four additional USBD services: USBD_ValidateConfigurationDescriptor,
    USBD_GetRegistryKeyValue, USBD_QueryBusTime and
    USBD_GetPdoRegistryParameter.
  - Setup repair and uninstall preserve files and settings that belong
    to Windows. The RDC INF Converter prepares driver packages for older
    systems.
  - Fixes for TKIP group keys, replug and rejoin on Windows 95, and
    adapter teardown on Windows 98 SE and Me.

1.2, the first release.

  - SETUP.EXE at the top starts the right installer for the system.
  - The WDM driver host for NT 3.1 to 4.0, with HOSTCTL.
  - WDM 1.10 on NT, the WDM loader on Windows 95, and the optional
    WDM 1.20 services.
  - The optional NDIS 5 layer on 95 and NT, and the WKN51 supplement on
    98 SE, Me and 2000.
  - The optional WPA and WPA2 supplicant.
  - On 98 First Edition, the NDIS supplement and the supplicant.
  - The approximate WDM 1.20 option on 98 First Edition, SE and Me.
  - PortCls, KS and USB class modules, and the Windows 95 wave driver.
