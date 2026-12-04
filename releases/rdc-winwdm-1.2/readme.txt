==============================================================================
                             r d c - w i n w d m   1.2
   WDM and NDIS 5 drivers for Windows 95, 98, Me, NT 3.1-4.0 and 2000, 32-bit
==============================================================================

Released 2026-12-04.

Newer drivers are written for the Windows Driver Model (WDM) and for NDIS 5
network adapters. Older Windows does not have all of either. WINWDM adds
them, so that drivers made for later systems can run unchanged.

It works on these 32-bit systems:

  - Windows NT 3.1, 3.50, 3.51 and 4.0
  - Windows 95, 98 First and Second Edition, Me and 2000

On 98 First Edition the system's own WDM is kept. Setup offers the
NDIS supplement and the approximate WDM 1.20 option.

On NT and 95 it supplies the missing WDM services and hosts the drivers. On
98, Me and 2000 the system's own WDM is kept, and the optional parts add
what is missing.

The optional NDIS layer runs NDIS 5 network adapter drivers beside the
system's own NDIS. An optional WPA and WPA2 supplicant joins protected
Wi-Fi networks through it. On NT there is also a WDM driver host, started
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

  - One of the 32-bit systems listed at the top of this file.
  - An administrator account on NT 3.x, NT 4.0 and 2000.
  - Room for the files. The NDIS layer and the WDM 1.20 option reserve
    extra memory on some systems. Setup says how much.

There is no installation disk. The zip is the whole kit.

Windows 3.x cannot run Setup. Windows XP and later are not installed by
this kit. All Windows 3.x work, including its host and the WIN3 installer, is
release 3.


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

You may run an edition's SETUP.EXE directly instead. On any other system
the starter says so and does nothing.

Both installers show the native WDM and NDIS levels of the system and
choose the fully supported defaults.

THE COMPONENTS

  - The base kit: on NT and Windows 95, the WDM kernel services and WINWDM
    Info. It is always installed there.
  - NDIS layer (optional, unticked): runs NDIS 5 network adapter drivers.
    Tick it only if your adapter driver needs it. On 98 First Edition it is
    the NDIS supplement.
  - WPA supplicant (optional, in the NDIS group): WPA and WPA2 for the
    hosted adapters. Choosing NDIS 5.1 ticks it for you; untick it to leave
    it out. Otherwise it is unticked.
  - Report WDM 1.20 (approximate, optional, unticked): added services that
    do less than Windows XP does.

Setup's levels page shows the WDM choices and the NDIS choices in two
separate groups.

WHAT TO TICK

  - NT 3.x, NT 4.0, Windows 95: the base kit is enough for WDM drivers.
    Add the NDIS layer for an NDIS 5 adapter.
  - Windows 98 First Edition, SE, Me, 2000: THE DEFAULTS INSTALL NOTHING,
    BY DESIGN. The system's own WDM and NDIS are native, so no WINWDM
    component is needed. Tick one only for what it adds, such as the NDIS
    5.1 supplement, the supplicant or the approximate WDM
    1.20 option.
  - Windows 98 First Edition defaults to WDM 1.00 and NDIS 4.1.
    The NDIS supplement (WKN50F.SYS) lets NDIS 5.1 adapter drivers load
    beside the system's NDIS 4.1 and register at 5.0. The supplicant
    needs the supplement installed first. (Draft wording for the maintainers.)

The installers accept /S, /WDM=version, /NDISLEVEL=version, /NDIS and, on
NT and 95, /WDM120. docs/using/install.md in the repository lists them.


==============================================================================
 3. USING IT
==============================================================================

INFO AND UNINSTALL

  - Windows NT 3.x, and NT 4.0 with Program Manager: open Info or
    Uninstall in the WINWDM program group.
  - Windows 95, 98, Me, NT 4.0 and 2000 with Explorer: use the Info
    desktop shortcut and Add/Remove Programs.
  - On NT 4.0 with Program Manager you can also remove WINWDM through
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
WINWDM Info shows the host under Drivers, WDM driver host.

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
approximations. Some drivers need it to load. Choose it in Setup.

On Windows 98 First Edition, Second Edition and Me, this option loads
WKW120.VXD at startup. It registers supplemental WDM services system-wide
for drivers using their existing loaders. First Edition reports WDM 1.20
with the option enabled. On Windows 2000, use HOSTCTL to adopt each driver
that needs the supplement. (Draft wording for the maintainers.)

The NT backend installs WINWDM.SYS. The enhanced-mode backend installs
WINWDM.386. The implemented APIs and the vendor driver coverage are
described in the repository this kit is released from (README.md and
docs/using there).


==============================================================================
 4. IF SOMETHING GOES WRONG
==============================================================================

  - Restart Windows 9x after Setup. Info may not show the kit before that.
  - Run Setup again as an administrator on NT.
  - Check that the system is on the list at the top of this file.
  - On NT, HOSTCTL log shows the driver host's log, and WINWDM Info shows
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
    does the same without WINWDM (issue 0003).
  - Windows 95 OSR2 can stall at the shutdown screen (issue 0004). A burst
    of 8000-byte pings through a hosted adapter can lose some (issue 0002).
  - On Windows 98 the NDIS 5.1 adapter once showed Problem 02 at a cold
    boot. It is fixed on SE and Me (issue 0006).
  - On Windows 98 SE, WKWPA.EXE once showed an illegal operation at the
    first start after install. It did not recur (issue 0007).
  - WINWDM and the WINUSB driver together can give a controller to both.
    Start the host before WINUSB.
  - NDIS 5 task offload, power OIDs and WMI are not passed through. Adapters
    stay at D0.
  - The supplicant has no WPA-Enterprise and cannot join WPA3-only
    networks. Without CryptoAPI its random values are weaker.
  - Windows 98 Second Edition and Me add services with the approximate
    WDM 1.20 option and keep reporting 1.00 and 1.05, respectively.
    (Draft wording for the maintainers.)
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
  SHA256SUMS           the SHA-256 of every file, for checking the zip
  DESKTOP\             SETUP.EXE: installer for Windows 95, 98, Me, NT 4.0
                       and 2000 (Explorer). It carries the NDIS layer and
                       the WPA supplicant inside.
  NT3\                 Setup, Info and Uninstall for NT 3.1 to 3.51 (also
                       usable on NT 4.0), with the W1xx.SYS drivers,
                       WKNDIS*.SYS, OEMSETUP.INF, WKWPA.EXE, WKWPASVC.EXE
  HOST\                the NT driver host: WDMHOST.SYS, HOSTCTL.EXE,
                       WDMWAVE.DLL, WAVETEST.EXE, STREAM.SYS
  AUDIO\               PORTCLS.SYS and KS.SYS, for a system with none
  USB\                 USBD.SYS (experimental)
  WIN95\               WDMWAV16.DRV and WDMWAV16.INF, the Windows 95 wave
                       driver
  FEAUDIO\             QEMUAUD.INF, an optional INF for QEMU's USB audio
                       on Windows 98 First Edition
  winwdm.lib           for driver authors: native NT driver library
  winwdm-vmm.lib       for driver authors: VMM backend library
  KITCHK.EXE           a small check program for the kit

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

1.2 (2026-12-04), the first release.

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
