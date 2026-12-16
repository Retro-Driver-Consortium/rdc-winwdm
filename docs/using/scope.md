# What RDC WinWDM provides, and what it leaves to others

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Supported:

- **WDM levels:**
  - Explorer Setup and the Program Manager wizard default to the fully supported level.
  - Setup offers a separate opt-in for approximate WDM **1.20 (Windows XP)**.
  - On Windows 98 First Edition, Second Edition and Me, which carry a WDM of their own, Setup offers the same opt-in as an approximate level beside the native one.
  - The floor a release must complete is WDM 1.0. The target is WDM 1.20, with 1.10 first.
  - A host reports a level only once that level is implemented on it.
- **Source library:**
  - 26 RTL bitmap routines, six cancel-safe queue routines, four remove-lock operations and IRP reuse.
  - A software driver with a buffered control device, an attached filter, and a PCI function-driver example with local PnP and power dispatch.
- **Two backends:**
  - NT: a native x86 PE driver (`WINWDM.SYS`).
  - Enhanced mode: the same function-driver source linked into a Windows VxD (`WINWDM.386`). The current Win9x installer uses the VxD backend.
- **WDM driver host on NT 3.1 to 4.0:**
  - `nt3-4\host\` carries `WDMHOST.SYS`, `HOSTCTL.EXE` and the WinMM wave driver `WDMWAVE.DLL`. The kit supplies PortCls and Kernel Streaming.
  - Hosted USB drivers through WINUSB's NT driver.
- **WDM 6.00 and KMDF.**
  - WDM 6.00 services for adopted drivers are an opt-in on Windows 2000, XP and Server 2003, and for hosted drivers on NT 3.1 to 4.0 (see [Highest WDM level](maximum-level.md)).
  - The kit carries its own KMDF framework pair, `WDFLDR.SYS` and `WDF01000.SYS`, for drivers adopted or hosted below the system's own framework (see [KMDF support](kmdf.md) and [KMDF on Windows 98 and Me](kmdf-98-own-route.md)).
- **Installers:** the top-level `SETUP.EXE` starts the Program Manager wizard in `nt3-4\` or the matching Explorer Setup in `95\`, `98-me\`, `nt3-4\nt4\`, `nt-x86\` or `nt-x64\`. Shared utilities are in `tools\`. See [The package](package.md) for the folder for each Windows version.

The experimental Windows 3.1 and Windows for Workgroups 3.11 hosts and their WIN3 installer return in release 3.

How it fits with the other RDC repositories:

- RDC WinWDM is the base the older systems of rdc-usb-windows run its WDM drivers on.
- On Windows 95 and Windows NT 3.1 to 4.0, install rdc-winwdm first, then rdc-usb-windows.
- Windows 3.x in 386 enhanced mode is carried by rdc-usb-dos's own driver.
- This project depends on none of the RDC USB repositories, and nothing of theirs is copied in.
- The repository is at the imported WINWDM 1.1-pre tree plus the work its roadmap records (`releases/` says what each release held).

Which release holds what:

- RDC USB release 1 ships rdc-usb-core, rdc-usb-windows and rdc-usb-function-drivers for:
  - Windows 98 Second Edition and later supported systems, including Windows Me, Windows 2000 and Windows XP.
  - 32-bit Windows Server 2003, and the 32-bit editions of Windows Vista, 7, 8, 8.1 and 10.
  - Every x64 target the kit supports, including Windows XP x64 and Windows Server 2003 x64.
- Windows 98 First Edition, Windows 95 retail and OSR2, Windows NT 3.1, 3.50, 3.51 and 4.0, and RDC WinWDM, are covered by the rdc-winwdm kit and not by this scope; the First Edition parts are named next, and the items still open are listed in the [roadmap](../roadmap.md).
- Windows 98 First Edition USB support uses native WDM.
- USB disk boot for First Edition also belongs to release 2.

The WDM reference and its limits:

- The reference is `wdm.h` from Microsoft.Windows.WDK.x64 **10.0.28000.2526**, which declares WDM major **6**, minor **0** ([Microsoft WDK package](https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.28000.2526)).
- Windows 98 First Edition and Second Edition already provide native WDM 1.00.
- Windows 98 First Edition loads WDM drivers through `NTKERN.VXD` without requiring RDC WinWDM.
- Independent hardware drivers may need interrupts, DMA, memory management, bus and class drivers, system-wide Plug and Play and power coordination, or more kernel APIs.
- Full WDM 6.0 compatibility remains open.
- Loading independent, unmodified manufacturer WDM binaries on the requested legacy systems remains a release requirement.
- Microsoft's table of native WDM versions: [IoIsWdmVersionAvailable](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable).
