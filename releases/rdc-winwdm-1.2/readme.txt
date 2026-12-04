rdc-winwdm
Version 1.2 for 32-bit x86

There is no installation disk: unzip the whole package on the machine
(or unzip it elsewhere and copy it, folders together, by any medium or
network share), then run SETUP.EXE at the top of it. It starts the installer
for the system it runs on, from this folder, and passes its command line on:

  SETUP.EXE           the starter; run this one
  NT3\SETUP.EXE       Windows NT 3.1, 3.50 and 3.51, Program Manager
  DESKTOP\SETUP.EXE   Windows 95 / 98 / Me / NT 4.0 / 2000, Explorer shell

You may also run an edition's SETUP.EXE directly. Windows 3.x cannot run
Setup and the systems after Windows 2000 are not installed by it; the
starter says so and does nothing.

The Windows 3.1 and Windows for Workgroups 3.11 host and WIN3 installer
return in release 2.

DESKTOP and NT3 show the native WDM and NDIS levels and choose the
fully supported defaults.
On Windows 98, Me and 2000 the native defaults need no WINWDM components.

Use an administrator account on NT. Restart Windows 9x after Setup.
Open Info or Uninstall in the WINWDM Program Manager group. On Explorer
systems, use the Info desktop shortcut and Add/Remove Programs.
On NT 4.0 with Program Manager, you can also remove WINWDM through
Control Panel's Add/Remove Programs.

The NT backend installs WINWDM.SYS. The enhanced-mode backend installs
WINWDM.386. The implemented APIs and the vendor driver coverage are described in the
repository this kit is released from (README.md and docs/using there).

HOST, beside NT3, holds the WDM driver host for Windows NT 3.1 - 4.0, which runs
unchanged WDM .SYS drivers (for example PortCls audio drivers):

  HOST\HOSTCTL install NAME C:\DRIVERS\NAME.SYS /inf C:\DRIVERS\NAME.INF
  HOST\HOSTCTL start
  HOST\HOSTCTL wave install    (WinMM waveOut/waveIn through the host)
  HOST\HOSTCTL midi install    (WinMM midiOut/midiIn through the host)
  HOST\HOSTCTL midi remove     (remove the kit's WinMM MIDI registration)
  HOST\HOSTCTL midi [reference] (test a hosted KS MIDI filter, default Uart)
  HOST\HOSTCTL boot            (start the host with the system)

The Explorer installer copies these files to WINWDM\HOST on NT 4.0.
WINWDM Info shows the host under Drivers, WDM driver host.
