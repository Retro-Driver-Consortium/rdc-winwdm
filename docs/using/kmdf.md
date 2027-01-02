# KMDF support

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

KMDF drivers use a loader and a framework library. RDC WinWDM supplies its
own pair, `WDFLDR.SYS` and `WDF01000.SYS`, for supported systems. See
[Installing RDC WinWDM](install.md) for each system's Setup options, and
[the Windows 98 and Me procedure](kmdf-98-own-route.md) for the cold loader.

## Installing the kit's framework

Choose **KMDF framework (optional)** in Setup and select the kit's framework
where it is offered. The box starts unticked on a new installation. Drivers
built on KMDF need it ticked. In a
silent installation, use `/KMDF=own`. The unpacked kit
carries the x86 pair, owner, boot publisher and manifest in `nt3-4/kmdf/`.
On NT systems where the kit provides them, `WKWDFH.SYS` is the demand-start
owner (`WkWdfH`) and `WKWDFB.SYS` is the boot publisher (`WkWdfBoot`).
The publisher prepares the selection before the adopted-driver stubs bind
to the pair. On Windows 2000, XP and Server 2003 the manifest includes
the owner for the target architecture. On NT 4.0 and on NT 3.1 to 3.51 with an own route configured,
WDMHOST captures the selection itself. Setup places the pair under
`KMDF/<build>/` in the installed kit. Restart Windows before using drivers
adopted through the KMDF stubs. The stubs capture only adopted drivers.
Native drivers continue to use Windows' framework.

Without a KMDF switch, a silent installation installs no framework, as with
`/KMDF=none`. On NT 4.0, running
`nt3-4\nt4\SETUP.EXE /S /KMDF=1.9 /ACCEPTMSLICENSE` accepts Microsoft's
licence for the bundled coinstaller. Use `/KMDF=1.11 /KMDFDIR=folder` to
supply Microsoft's matching framework files. To change the installed route in Setup, first
run maintenance with `/REMOVE-KMDF`. Windows 95, 98 and Me run
KMDF drivers on the kit's own framework only, so there is no route to change there. See [the WDM driver host](wdm-driver-host.md#drivers-built-on-the-kernel-mode-driver-framework-kmdf-19-and-111)
for HOSTCTL registration and route selection.

## XP x64 and Server 2003 x64

Run `nt-x64\SETUP.EXE` for the own KMDF option. Setup refreshes the kit-owned
adoption stubs when it installs the new build. The unpacked kit carries the
amd64 pair, owner, boot publisher, manifest and both adopted-driver stubs in
`nt-x64/kmdf/`. Setup uses its embedded payload to install the pair and manifest under
`KMDF/amd64-<build>/` in the installed kit and selects the new build at the next start. The
adopted-driver stubs use carriers to supply unwind information the system
can read.

## Removing the framework

Rerun Setup to remove the KMDF component or use `/REMOVE-KMDF`. Release
adopted drivers and close or remove devices using the framework before
retrying a removal that Setup reports is blocked. Setup leaves a foreign
framework in place. It removes `System32\Drivers\WkWdfLdr_wkc.sys` and
`System32\Drivers\WkWdf01000_wkc.sys` when they are its private carriers.
Restart Windows and retry if either carrier is still in use.

## KMDF 1.11 drivers on Windows 2000, XP and Server 2003

Use the following procedure when supplying Microsoft's KMDF 1.11 files.
Windows 2000 lacks imports used by both of Microsoft's KMDF 1.11 files. XP
and Server 2003 lack imports used by the framework library. The kit's
adopted-driver stubs load the pair on these systems. The Windows 2000
stub also binds the client. Binding a driver to the framework on XP and
Server 2003 is not covered by this page. Until the maintainers decide
otherwise, this procedure is done by hand.

Supply `WDFLDR.SYS` and `WDF01000.SYS` from your own matching Windows 7
installation. The documented pair is KMDF version 1.11.9200 for the target
architecture. Put the files in `System32\Drivers`. If an older pair is
already present, keep it in place and give the KMDF 1.11 files distinct names,
such as `WDFLDR11.SYS` and `WDF0100011.SYS`. Use those names in
`WkW120Image`.

- The stubs must be adopted for three services at once: `WdfLdr`, `Wdf01000` and the driver's own. The system loads one driver object per file, so each service needs its own copy of the stub, under its own file name (`<stub>_<service>.SYS`); a driver that imports `usbd.sys` takes the `U` stub (`WKW120U.SYS`, `WKS600U.SYS`). Set each service's `ImagePath` to its copy and `Parameters\WkW120Image` to the file it adopts (`WDFLDR.SYS`, `WDF01000.SYS`, the driver's `.SYS`), and check that the value reads back: under a `Wdf01000` key made by a vendor's coinstaller the `Parameters` key may not be made until the service key is written again whole.
- Write `Services\Wdf01000` and the value `Service` = `Wdf01000` under `HKLM\System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1`, and set `WdmApproximate` to 2 (the 6.00 level), as the framework asks for names of that level, under both `HKLM\System\CurrentControlSet\Control\WdmKit` (read first: a driver started at boot runs before the SOFTWARE hive is loaded) and `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`. `HOSTCTL wdm120 off` removes the value from both places. On Windows 2000 Setup writes the value too, in both places: installing the Report WDM 1.20 option sets it to 1 in both, replacing a value set here, so set it to 2 again afterwards; removing the option or the kit removes it from both.
- A driver built for an earlier KMDF 1.x asks the KMDF 1.11 library, which serves earlier minor versions.
- Adopt every KMDF driver of the system: while the stubs serve `WdfLdr` and `Wdf01000`, a KMDF driver that is not adopted cannot bind to the framework.
- On XP x64 and Server 2003 x64 Microsoft's KMDF 1.11 pair is served by a carrier with a translated unwind table, because the pair's exception-unwinding data is of a form those systems cannot read for an image the stub maps (record 0127). The KMDF 1.11 legs and the record 0088 probe were read in guests. Not read: release stub builds, real hardware, more than one CPU, a third-party KMDF 1.11 x64 client. Stopping the service normally removes `<service>_wkc.sys`, but if the service is never stopped that Microsoft-route file (for example, `WdfLdr_wkc.sys`) remains in `System32\Drivers` as residue after shutdown and Setup's uninstall leaves it there until it is removed by hand or the next service start overwrites it.
- Not exact: `DbgPrintEx` on Windows 2000 prints the error level only, and the Debug Print Filter mask of Windows XP has no effect there. The Windows 8 power-framework names (`PoFx...`) are not supplied, as on Windows 7. On Windows 2000 the framework's own trace provider (WPP) is never enabled. On Windows 2000, XP and Server 2003 the framework's ETW events are not delivered (the provider is reported never enabled), and its system-wake marking of a power request is kept in the request only.

Design: record 0099.
