# What RDC WinWDM provides, and what it leaves to others

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Supported:

- **WDM levels:**
  - DESKTOP and NT3 Setup default to the fully supported level.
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
  - `WDMHOST.SYS` with its own PortCls and Kernel Streaming, `HOSTCTL.EXE` and the WinMM wave driver `WDMWAVE.DLL`.
  - Hosted USB drivers through WINUSB's NT driver.
- **NDIS:**
  - An NDIS 5 miniport host (`WKNDIS.SYS`) beside the system's own NDIS on Windows 95 and NT 3.1 to 4.0, installed only when ticked.
  - A translator for each system's NDIS: `WKNDIS95.SYS`, `WKNDIS3.SYS` and `WKNDIS31.SYS`.
  - It reports NDIS 5.1, the target, or 5.0 when capped.
  - On Windows 98 Second Edition, Me and 2000, Setup offers NDIS 5.1 with the optional `WKN51` layer. It gives compatible miniports a limited set of the functions the system's own NDIS 5.0 lacks. The level chosen in Setup applies to every miniport the layer routes or adopts at once, with no per-adapter HOSTCTL version step.
  - There the system reports 5.0 to every other driver; a routed or adopted miniport reports the level chosen in Setup, and `HOSTCTL ndis51 version` overrides it for one adapter.
  - On Windows 98 First Edition an optional supplement, `WKN50F.SYS`, gives NDIS 5.1 miniports the same kind of support beside the system's own NDIS 4.1. Miniports register with the system at 5.0, and Setup keeps the 5.1 radio disabled.
  - On Windows 98 SE and Me, the optional WKN51 layer also installs the route B template. On Windows Me, [adopt compatible x86 NDIS 6 drivers](ndis.md#route-b-on-windows-98-se-and-me) per adapter after Have Disk. On Windows 98 Second Edition, adapters with converted drivers (Windows 7 or NDIS 5) do not work yet in v1.3, and on Me converted NDIS 5 drivers are adopted but no traffic has been shown ([Known limitations](known-limitations.md)).
- **NDIS 6 miniports (v1.3).**
  - The optional NDIS layer also hosts Windows 7 NDIS 6.00 and 6.20 Ethernet miniports: on Windows 95 and NT 3.1 to 4.0 (route A, USB and PCI), on Windows Me (route B, adopted per adapter: PCI Ethernet and PCI and USB Wi-Fi; USB Ethernet has no v1.3 reading; on Windows 98 Second Edition route B does not work yet), on Windows 2000, and on XP and Server 2003 including x64 (route C). See [NDIS](ndis.md).
  - Native 802.11 miniports are presented as NDIS 5.1 Wi-Fi adapters, joined with the WPA supplicant below. See [wireless networks](wireless.md).
- **WDM 6.00 and KMDF (v1.3).**
  - Vista is not supported in v1.3; support comes in a later release ([Known limitations](known-limitations.md)).
  - WDM 6.00 services for adopted drivers are an opt-in on Windows 2000, XP and Server 2003 (the 32-bit Vista stub is deferred to a later release), and for hosted drivers on NT 3.1 to 4.0 (see [Maximum level](maximum-level.md)).
  - The kit carries its own KMDF framework pair, `WDFLDR.SYS` and `WDF01000.SYS`, for drivers adopted or hosted below the system's own framework (see [NDIS](ndis.md#ndis-620-drivers-windows-7-network-drivers) and [KMDF on Windows 98 and Me](kmdf-98-own-route.md)).
- **WPA and WPA2:**
  - An optional supplicant for Wi-Fi adapters. On Windows 95, NT and 98 First Edition it is offered only with NDIS; on Windows 98 Second Edition, Me and 2000 it can also run over the system's native NDIS 5.0.
  - The box starts unticked, even when NDIS 5.1 is chosen; it starts ticked only with the switch `/WPA` or when Setup runs again over an installed supplicant (maintainers). DESKTOP Setup's window on a first installation without switches also opens with it ticked where it is enabled ([The first window's defaults](install.md#the-first-windows-defaults)).
  - It joins WPA-PSK, WPA2-PSK, open and WEP networks. A WPA3 transition-mode network is joined over WPA2. A WPA3-only network cannot be joined.
  - On Windows 95 and NT 3.1 to 4.0 it works through the NDIS layer. On Windows 98, Me and 2000 it uses a protocol of its own (`WKNWPA.VXD`, `WKNWPAP.SYS`).
  - On Windows 98 First Edition it works with the NDIS supplement and needs it installed first.
  - On Windows XP and Windows Server 2003, including their x64 editions, it works through the Wi-Fi card's own driver and the protocol of Windows 2000 (`WKNWPAP.SYS`). It joins the networks that XP's own wireless settings refuse, such as one offering WPA2 and WPA3 together, which it joins over WPA2. Before you use it, clear "Use Windows to configure my wireless network settings" for that adapter; on the x64 editions, on 32-bit Server 2003, and on 32-bit XP Service Pack 2 without the Wireless LAN API update, that setting cannot be read, so stop Wireless Zero Configuration instead (the supplicant's window offers to, which stops it for every wireless adapter until it is set back to Automatic). The supplicant asks whether Windows configures the adapter immediately before it takes it and before every change it makes to the radio, and takes no adapter Windows configures or may configure. From the first of those checks that finds Windows configuring the adapter, or able to, no further change of the supplicant's reaches the radio, and it lets the adapter go without changing its connection; a change that the last check before then allowed may already have been made. On these systems the kit's `SETUP.EXE` starts `DESKTOP\WPA\SETUP.EXE`, which opens with the supplicant ticked when the WPA box was ticked in DESKTOP Setup; it can still be changed there ([Install](install.md)). See [Wireless networks](wireless.md#windows-xp-and-server-2003) for Have Disk and removal.
  - It runs as a service on the NT family and as one program before logon on Windows 9x ([docs/using/wireless.md](wireless.md)).
- **Installers:** a wizard for each of `NT3` (NT 3.1 to 4.0 with Program Manager) and `DESKTOP` (Windows 95, 98, Me, NT 4.0 and 2000 with Explorer).
  - Both keep the WDM choices and the NDIS choices apart, each in its own group.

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
- The RDC WinWDM NDIS supplement and the WPA supplicant for Windows 98 First Edition are in release 1.
- USB disk boot for First Edition also belongs to release 2.

The WDM reference and its limits:

- The reference is `wdm.h` from Microsoft.Windows.WDK.x64 **10.0.28000.2526**, which declares WDM major **6**, minor **0** ([Microsoft WDK package](https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.28000.2526)).
- Windows 98 First Edition and Second Edition already provide native WDM 1.00.
- Windows 98 First Edition loads WDM drivers through `NTKERN.VXD` without requiring RDC WinWDM. Its optional RDC WinWDM NDIS 5 supplement is in release 1.
- Independent hardware drivers may need interrupts, DMA, memory management, bus and class drivers, system-wide Plug and Play and power coordination, or more kernel APIs.
- Full WDM 6.0 compatibility remains open.
- Loading independent, unmodified manufacturer WDM binaries on the requested legacy systems remains a release requirement.
- Microsoft's table of native WDM versions: [IoIsWdmVersionAvailable](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable).

