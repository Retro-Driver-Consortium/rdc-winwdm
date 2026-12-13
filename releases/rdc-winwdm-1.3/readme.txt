==============================================================================
                                RDC WinWDM 1.3
                  WDM, NDIS 5 and NDIS 6.20 driver support
==============================================================================

RDC WinWDM supplies Windows Driver Model (WDM) services and supports NDIS 5
and NDIS 6.20 network adapter drivers on older Windows. The options vary
by system.

  - Windows NT 3.1, 3.50, 3.51 and 4.0
  - Windows 95, 98 First and Second Edition, Me and 2000
  - Windows 2000, XP, Server 2003 and 32-bit Vista: optional WDM 6.00 for
    adopted drivers
  - Windows XP x64 and Server 2003 x64: optional WPA supplicant and RDC
    WinWDM's own KMDF

On 98 First Edition the system's own WDM is kept. Setup offers the
NDIS supplement and the approximate WDM 1.20 option.

On NT and 95 it supplies the missing WDM services and hosts the drivers. On
98, Me and 2000 the system's own WDM is kept, and the optional parts add
what is missing.

The optional NDIS layer runs NDIS 5 network adapter drivers beside the
system's own NDIS. An optional WPA and WPA2 supplicant joins protected
Wi-Fi networks through it; on 98 Second Edition, Me and 2000 it can also
run over the system's native NDIS 5.0. On NT there is also a WDM driver host, started
with HOSTCTL, which runs unchanged WDM .SYS drivers such as PortCls audio.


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
  - An administrator account on Windows NT, 2000, XP, Server 2003 and Vista.
  - Room for the files. The NDIS layer and the WDM 1.20 option reserve
    extra memory on some systems. Setup says how much.

There is no installation disk. The zip is the whole kit.

Windows 3.x cannot run Setup. Its host and WIN3 installer are release 3 work.
On Windows XP and Server 2003, including their x64 editions, the WPA child
Setup offers the WPA supplicant. It offers NDIS 6.20 on Windows 2000, XP
and Server 2003 (x86), and on XP x64 and Server 2003 x64, any service pack.
On the x64 editions it installs the kit's amd64 KMDF pair and its library
service itself when they are missing. Setup has been read on Windows 2000
SP4, XP SP3, Server 2003 SP2 x86 (emulated RTL8157 adapter) and the x64
editions of XP and Server 2003 at SP2. On an earlier service pack, a driver
that needs a function the system lacks fails to load and its adapter does
not start.


==============================================================================
 2. INSTALL
==============================================================================

  1. Unzip the whole package. Keep its folders together. You may unzip it
     elsewhere and copy it by any medium or network share.
  2. Run SETUP.EXE at the top of the unzipped folder.
  3. Follow the pages. Nothing changes until you confirm.
  4. Restart Windows 9x after Setup.

SETUP.EXE starts the installer for the system it runs on, from this
folder. It passes its command line on, so SETUP.EXE /S /NDIS works from the
top.

  SETUP.EXE           the starter. Run this one.
  NT3\SETUP.EXE       Windows NT 3.1, 3.50 and 3.51, Program Manager
  DESKTOP\SETUP.EXE   Windows 95 / 98 / Me / NT 4.0 / 2000, Explorer shell
                      Windows XP / Server 2003 / 32-bit Vista, WDM 6.00
  DESKTOP\WPA\SETUP.EXE  Windows XP and Server 2003 (x86 and x64) for WPA;
                      Windows 2000, XP and Server 2003 (x86) and XP /
                      Server 2003 x64 for NDIS 6.20

You may run an edition's SETUP.EXE directly instead. On any other system
the starter says so and does nothing.

Both installers show the native WDM and NDIS levels of the system and
choose the fully supported defaults.

KMDF\ holds the matching x86 RDC WinWDM WDFLDR.SYS and WDF01000.SYS
and their package metadata. On Windows NT 3.1, 3.50 and 3.51, use
KMDF\WKWDFX.EXE to install or remove the own pair. Keep the helper beside
OWN.MET and the two images. See docs/using/wdm-driver-host.md in the
repository for the commands.

DESKTOP\SETUP.EXE selects the matching own pair by default on a fresh
install and places it under KMDF\<build> in the installed kit. On x86
Windows 2000 through Vista it offers the pair only when its manifest
includes an owner for that architecture. Adopted drivers also need
startup capture. Use /KMDF=none to skip the component. To change the route
installed by Setup, remove it in a separate maintenance run first.

On Windows XP x64 and Server 2003 x64, run DESKTOP\SETUP.EXE for the own
KMDF option. A kit with the amd64 payload carries the pair, the owner,
the boot publisher and both adopted-driver stubs in KMDF\amd64. Setup
installs the pair and its manifest under KMDF\amd64-<build> and refreshes
the kit's existing adopted stub copies. Restart Windows to select the new
build. Vista x64 uses its native framework.

On Windows 2000, XP and Server 2003 (x86), choose NDIS 6.20 (Windows 7)
in the WPA child Setup for a Windows 7 adapter driver, or use
SETUP.EXE /S /NDISLEVEL=6.20. WPA is a separate choice.
The kit carries the matching x86 RDC WinWDM KMDF pair under KMDF\. The
NDIS 6.20 component requires the matching pair in System32\Drivers and
its registered library service. See the NDIS guide. DESKTOP Setup's own
KMDF option uses a private copy under its kit folder. Keep that
registration in place if the own option is already installed.
Then convert the adapter INF on that system for its NDIS 6.20 target and
install the converted package in Device Manager. Each converted package
carries its own copy of WKN6.SYS, named W6 and six letters or digits.
Remove every converted adapter before removing RDC WinWDM NDIS 6.20 in
Add or Remove Programs.

THE COMPONENTS

  - The base kit: on NT and Windows 95, the WDM kernel services and RDC WinWDM
    Info. It is always installed there.
  - NDIS layer (optional, unticked): runs NDIS 5 network adapter drivers.
    Tick it only if your adapter driver needs it. On 98 First Edition it is
    the NDIS supplement.
  - WPA supplicant (optional, in the NDIS group): WPA and WPA2 for
    Wi-Fi adapters. Choosing NDIS 5.1 ticks it for you; untick it to leave
    it out. Otherwise it is unticked. On 98 SE, Me and 2000 it can run over
    the native NDIS 5.0.
  - Approximate WDM options (optional, unticked): add WDM services.
    On Windows 98 and Me, drivers that require a higher WDM level
    through IoIsWdmVersionAvailable still refuse to load.

Setup's levels page shows the WDM choices and the NDIS choices in two
separate groups.

WHAT TO TICK

  - NT 3.x, NT 4.0, Windows 95: the base kit is enough for WDM drivers.
    Add the NDIS layer for an NDIS 5 adapter.
  - Windows 98 First Edition, SE, Me: THE DEFAULTS INSTALL NOTHING,
    BY DESIGN. The system's own WDM and NDIS are native, so no RDC WinWDM
    component is needed. Tick one only for what it adds, such as the NDIS
    5.1 supplement, the supplicant or the approximate WDM
    1.20 option.
  - Windows 98 First Edition defaults to WDM 1.00 and NDIS 4.1.
    The NDIS supplement (WKN50F.SYS) lets NDIS 5.1 adapter drivers load
    beside the system's NDIS 4.1 and register at 5.0. The supplicant
    needs the supplement installed first.
  - Windows 98 SE and Me: the optional NDIS layer installs the WKN6R.SYS
    template and HOSTCTL.EXE in SYSTEM\WKN51 for NDIS 6 Ethernet (route B)
    and the Intel 4965 with the Windows 7 netw5v32.sys driver
    (emulator readings; a reading of this build is owed).
    If you open a command prompt there to run HOSTCTL, close that prompt
    before changing components in Setup.
  - Windows 2000: the defaults install only the base kit, HOSTCTL.EXE in the
    kit folder for HOSTCTL log collect; the system's own WDM and NDIS stay
    native.

The installers accept /S, /WDM=version, /NDISLEVEL=version, /NDIS and, on
NT and 95, /WDM120. docs/using/install.md in the repository lists them.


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
  - If you installed the NDIS layer, remove each WINWDM network adapter in
    the network settings before you uninstall.

THE NT DRIVER HOST

HOST\ holds the WDM driver host for Windows NT 3.1 to 4.0. It runs
unchanged WDM .SYS drivers, for example PortCls audio drivers. Copy the
driver and its INF to the machine, then use HOSTCTL:

  HOST\HOSTCTL install NAME C:\DRIVERS\NAME.SYS /inf C:\DRIVERS\NAME.INF
  HOST\HOSTCTL start
  HOST\HOSTCTL wave install    (WinMM waveOut/waveIn through the host)
  HOST\HOSTCTL midi install    (WinMM midiOut/midiIn through the host)
  HOST\HOSTCTL midi remove     (remove the kit's WinMM MIDI registration)
  HOST\HOSTCTL midi [reference] (test a hosted KS MIDI filter, default Uart)
  HOST\HOSTCTL boot            (start the host with the system)

The Explorer installer copies these files to WINWDM\HOST on NT 4.0.
RDC WinWDM Info shows the host under Drivers, WDM driver host.

THE NDIS LAYER AND WPA

After installing the NDIS layer, add each network adapter from the NDIS
folder of the install. On NT, use Control Panel, Network, Adapters, Add,
Have Disk. On Windows 95, give that folder when Windows finds the adapter.

The WPA supplicant does WPA-PSK and WPA2-PSK, besides open and WEP
networks. docs/using/ndis.md and docs/using/wireless.md in the repository
describe both.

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
     RDC WinWDM, or Program Manager), or run INFCONV.EXE at the top of
     this folder.
  2. Choose the driver folder.
  3. Check the target Windows and bitness.
  4. Press Convert, and read the warnings and missing functions.
  5. Install from the new folder with Add Hardware or Have Disk, or on
     NT with the HOSTCTL command that INFCONV.TXT in that folder gives.

From a command prompt: INFCONVC <driver folder> [/os ID] [/arch x86|x64]
[/out DIR]; INFCONVC /? lists the systems.

For NDIS 6 Ethernet or the Intel 4965 with the Windows 7 netw5v32.sys
driver (emulator readings; a reading of this build is owed) on Windows
98 SE or Me, install the optional NDIS layer and restart. The Intel
4965 uses the WPA supplicant over WKNWPA.VXD.
Convert the x86 package with /os w98se or /os me.
In Found New Hardware, use Have Disk and choose the converted INF.
The kit's WKN6ADPT.DLL hook adopts the adapter during installation.
Adoption uses at most the one normal install restart of Found New
Hardware and needs no additional restart, command or interactive repair.

From SYSTEM\WKN51, run HOSTCTL ndis6 status NNNN to see the selected
image, where NNNN is the four-digit Net instance. For repair after an
interrupted adoption, disable and unload the adapter and retry
HOSTCTL ndis6 adopt NNNN VENDOR.SYS. Remove the adapter in Device Manager
and restart if cleanup is pending, or disable it, restart and run
HOSTCTL ndis6 release NNNN before removing the kit or its supplements.

On Windows 95, install the kit's NDIS 6.20 support, convert with
/os w95 and select the converted INF. It writes the loader and SYS
binding directly through HKR. Use Device Manager to remove the device.
See docs/using/ndis.md for driver prerequisites and details.

==============================================================================
 4. IF SOMETHING GOES WRONG
==============================================================================

  - Restart Windows 9x after Setup. Info may not show the kit before that.
  - Run Setup again as an administrator on NT.
  - Check that the system is on the list at the top of this file.
  - On NT, HOSTCTL log shows the driver host's log, and RDC WinWDM Info shows
    it under Drivers.
  - Uninstall removes the kit. Remove any NDIS adapters first.
  - If it still fails, report it (see ISSUE REPORTING). Include the Windows
    version, the components you ticked and what you saw.


==============================================================================
 5. KNOWN LIMITATIONS
==============================================================================

  - Windows 95 retail stops before Init_Complete with the file services.
    OSR2 was read once and passes (issue 0001).
  - Windows 95 retail and OSR2 can stall at normal APM suspend. Windows
    does the same without RDC WinWDM (issue 0003).
  - Windows 95 OSR2 can stall at the shutdown screen (issue 0004). A burst
    of 8000-byte pings through a hosted adapter can lose some (issue 0002).
  - On Windows 98 the NDIS 5.1 adapter once showed Problem 02 at a cold
    boot. It is fixed on SE and Me (issue 0006).
  - On Windows 98 SE, WKWPA.EXE once showed an illegal operation at the
    first start after install. It did not recur (issue 0007).
  - The Wireless networks window in WKWPA.EXE can show
    "The network was not found." from an earlier connection attempt
    (issue 0026).
  - RDC WinWDM and the WINUSB driver together can give a controller to both.
    Start the host before WINUSB.
  - NDIS 5 task offload, power OIDs and WMI are not passed through. Adapters
    stay at D0.
  - The supplicant has no WPA-Enterprise and cannot join WPA3-only
    networks. Without CryptoAPI its random values are weaker.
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
    wpa_supplicant.txt   the supplicant (BSD licence)
    NSIS.txt             the installer stub and plugins
    Open-Watcom.txt      the Open Watcom run time
    MinGW-w64.txt        MinGW-w64 declarations
    GCC-runtime-library-exception.txt
    Windows-Driver-Frameworks.txt
  SHA256SUMS           the SHA-256 of every file, for checking the zip
  DESKTOP\SETUP.EXE    installer for Windows 95, 98, Me, NT 4.0 and 2000
                       (Explorer). It carries the NDIS layer and WPA
                       supplicant. It also offers WDM 6.00 for adopted
                       drivers on XP, Server 2003 and 32-bit Vista.
  DESKTOP\WPA\SETUP.EXE
                       WPA on XP and Server 2003 (x86 and x64); NDIS 6.20
                       on Windows 2000, XP and Server 2003 (x86) and XP /
                       Server 2003 x64
  NT3\                 Setup, Info and Uninstall for NT 3.1 to 3.51 (also
                       usable on NT 4.0), with the W1xx.SYS drivers,
                       WKNDIS.SYS, WKNDIS3.SYS, WKNDIS31.SYS, WKNDIS6.SYS,
                       RDCCNG.SYS, OEMSETUP.INF, RDCWPA3.EXE, WKWPASVC.EXE
  KMDF\                x86 WDFLDR.SYS, WDF01000.SYS, WKWDFH.SYS,
                       WKWDFB.SYS, OWN.MET and WKWDFX.EXE (NT 3.x setup)
  KMDF\amd64\          amd64 WDFLDR.SYS, WDF01000.SYS, WKWDFH.SYS,
                       WKWDFB.SYS, OWN.MET and the adopted-driver stubs
                       WKS600L.SYS and WKS600U.SYS
  HOST\                the NT driver host: WDMHOST.SYS, HOSTCTL.EXE,
                       WDMWAVE.DLL, WAVETEST.EXE, STREAM.SYS
  AUDIO\               PORTCLS.SYS and KS.SYS, for a system with none
  USB\                 USBD.SYS (experimental)
  WIN95\               WDMWAV16.DRV, the Windows 95 hosted wave and MIDI
                       driver
  FEAUDIO\             QEMUAUD.INF, an optional INF for QEMU's USB audio
                       on Windows 98 First Edition
  winwdm.lib           for driver authors: native NT driver library
  winwdm-vmm.lib       for driver authors: VMM backend library
  KITCHK.EXE           a small check program for the kit
  HOSTCTL.EXE          saves a diagnostic report with HOSTCTL log collect FILE
  INFCONV.EXE          RDC INF Converter: rewrites a newer driver
                       INF so older Windows can attempt to install it
  INFCONVC.EXE         the same, for the command prompt

The source is the repository this kit is released from, at its tag:
https://github.com/Retro-Driver-Consortium/rdc-winwdm


==============================================================================
 7. SETTINGS
==============================================================================

On NT the driver host reads values under
HKLM\System\CurrentControlSet\Services\WDMHOST. The ones a user may set:

  WdmMaxLevel      the highest WDM level reported (0x100, 0x105, 0x110, 0x120)
  NdisMaxLevel     the highest NDIS level (0x500 or 0x501)
  WdmLevel         the level told to drivers with no setting of their own
  WdmApproximate   1: the approximate WDM 1.20 option
  IgnoreLevels     1: ignore all of the level settings above

On Windows 95 the approximate option is WdmApproximate=1 in the [WINWDM]
section of SYSTEM.INI. On NT, HOSTCTL wdm120 on sets it. docs/using/
wdmhost-keys.md in the repository lists every key.


==============================================================================
 8. RELEASE HISTORY
==============================================================================

1.3

  - Optional NDIS 6.20 support for Windows 7 network drivers on Windows 95
    and NT 3.1 to 4.0, and wired Ethernet on Windows 98 SE and Me.
    The WPA child Setup offers the x86 component on Windows 2000, XP and
    Server 2003, and the x64 component on XP x64 and Server 2003 x64, any
    service pack; the x64 component installs the kit's amd64 KMDF pair
    itself (see the NDIS guide).
  - Optional WDM 6.00 for adopted drivers on Windows 2000, XP, Server 2003
    and 32-bit Vista.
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
