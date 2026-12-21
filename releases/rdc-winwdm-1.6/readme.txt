==============================================================================
                                RDC WinWDM 1.6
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

On NT, HOSTCTL starts the WDM driver host, which runs unchanged WDM .SYS
drivers such as PortCls audio.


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

To upgrade v1.5, run Setup 1.6 over it and restart Windows when asked.
Do not remove v1.5 first. Setup keeps your WDM level, KMDF, adopted and
hosted drivers and settings. On Windows NT 4.0, use the Setup that installed
v1.5: nt3-4\nt4\SETUP.EXE for Explorer, nt3-4\SETUP.EXE for Program Manager.
If the upgrade stops before the end, run Setup 1.6 again.

Setup 1.6 refuses to install over v1.2 to v1.4 and exits with code 2.
Remove the earlier kit with its own uninstaller and restart Windows.
On Windows XP or Server 2003 x86, if the v1.3 uninstaller said it kept
the native KMDF framework, remove the devices that use it and finish
removing the framework (the WkWdf01000 service and its files) before
installing v1.6.
Install v1.6. If rdc-usb-windows was installed, run its installer again
after installing v1.6. On NT 3.1 to 4.0, also run HOSTCTL wave install
and HOSTCTL midi install again from nt3-4\host for any of those
registrations you used.

You may run an edition's SETUP.EXE directly instead. On any other system
the starter says so and does nothing.

Setup shows the native WDM level of the system and chooses the fully
supported defaults.

nt3-4\kmdf\ holds the matching x86 RDC WinWDM WDFLDR.SYS and WDF01000.SYS
and their package metadata. On Windows NT 3.1, 3.50 and 3.51, use
nt3-4\kmdf\WKWDFX.EXE to install or remove the own pair. Keep the helper beside
OWN.MET and the two images. See docs/using/wdm-driver-host.md in the
repository for the commands.

The Explorer Setup selects the matching own pair by default on a fresh
install and places it under KMDF\<build> in the installed kit. On x86
Windows 2000, XP and Server 2003 it offers the pair only when its
manifest includes an owner for that architecture. Adopted drivers also
need startup capture. Use /KMDF=none to skip the component. To change the
installed KMDF configuration, remove it in a separate maintenance run
first.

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
    open Start, Programs, RDC WinWDM for RDC INF Converter (and Info on
    Windows 95 and NT 4.0), and use Add/Remove Programs to remove the
    kit. Setup puts no shortcut on the desktop.
  - On NT 4.0 with Program Manager you can also remove RDC WinWDM through
    Control Panel's Add/Remove Programs.

THE NT DRIVER HOST

nt3-4\host\ holds the WDM driver host for Windows NT 3.1 to 4.0. It runs
unchanged WDM .SYS drivers, for example PortCls audio drivers. Copy the
driver and its INF to the machine, then use HOSTCTL:

  nt3-4\host\HOSTCTL install NAME C:\DRIVERS\NAME.SYS /inf C:\DRIVERS\NAME.INF
  nt3-4\host\HOSTCTL start
  nt3-4\host\HOSTCTL wave install    (WinMM waveOut/waveIn through the host)
  nt3-4\host\HOSTCTL midi install    (WinMM midiOut/midiIn through the host)
  nt3-4\host\HOSTCTL midi remove     (remove the kit's WinMM MIDI registration)
  nt3-4\host\HOSTCTL midi [reference] (test a hosted KS MIDI filter, default Uart)
  nt3-4\host\HOSTCTL boot            (start the host with the system)

Run install, host register, wave install and midi install only with the
copy of HOSTCTL in nt3-4\host. Use that copy to place the stream library. The other copies serve diagnostics.
The Explorer installer copies these files to WINWDM\HOST on NT 4.0.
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
  5. Install from the new folder with Add Hardware or Have Disk, or on
     NT with the HOSTCTL command that INFCONV.TXT in that folder gives.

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

  - Windows 95 retail stops before Init_Complete with the file services.
    OSR2 was read once and passes (issue 0001).
  - Windows 95 retail and OSR2 can stall at normal APM suspend. Windows
    does the same without RDC WinWDM (issue 0003).
  - Windows 95 OSR2 can stall at the shutdown screen (issue 0004).
  - RDC WinWDM and the WINUSB driver together can give a controller to both.
    Start the host before WINUSB.
  - On Windows 98 and Me a driver that requires WDM 1.10, 1.20 or 6.00
    through IoIsWdmVersionAvailable still refuses to load with either
    WDM option.
  - On NT 3.51, closing a camera capture pin can hang.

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

The level folders also carry HOSTCTL and both RDC INF Converter programs.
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
