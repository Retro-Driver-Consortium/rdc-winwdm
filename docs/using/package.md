# The package

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

`rdc-winwdm-<version>.zip` holds the files below. [Releases](../../releases/) records the files of each release, with their sizes and SHA-256.

Vista is not supported in v1.3; support comes in a later release ([Known limitations](known-limitations.md)). Vista is left out of the table below; its support is deferred to that release.

| Path | Contents |
|---|---|
| `SETUP.EXE` | The starter: run this one. It starts `NT3\SETUP.EXE`, `DESKTOP\SETUP.EXE` or `DESKTOP\WPA\SETUP.EXE` for the system it runs on |
| `DESKTOP\SETUP.EXE` | The installer for Windows 95, 98, Me, NT 4.0 and 2000 with Explorer (an NSIS program). It also offers WDM 6.00 for adopted drivers on Windows XP and Server 2003. The optional NDIS layer embeds the route B `WKN6R.SYS` template for Windows 98 SE and Me (route B works on Me with PCI adapters; on 98 SE converted network drivers do not work yet in v1.3) |
| `DESKTOP\WPA\SETUP.EXE` | WPA on Windows XP and Server 2003 (x86 and x64); NDIS 6.20 on Windows 2000, XP and Server 2003 (x86), and XP x64 and Server 2003 x64, any service pack, where on x64 it installs the kit's amd64 KMDF pair itself |
| `NT3\` | The installer for NT 3.1 to 4.0 with Program Manager: `SETUP.EXE`, `INFO.EXE`, `UNINST.EXE` and `OEMSETUP.INF` |
| `NT3\` (kernel images) | `W100.SYS`, `W105.SYS`, `W110.SYS` and `W120.SYS`, one for each reported level |
| `NT3\` (NDIS) | The NDIS host `WKNDIS.SYS`, the translators `WKNDIS3.SYS` and `WKNDIS31.SYS`, and the NDIS 6.20 files `WKNDIS6.SYS` and `RDCCNG.SYS` |
| `NT3\` (supplicant) | `RDCWPA3.EXE` and its service `WKWPASVC.EXE` |
| `KMDF\` | The x86 `WDFLDR.SYS`, `WDF01000.SYS`, `WKWDFH.SYS`, `WKWDFB.SYS` and `OWN.MET` manifest, with `KMDF\WKWDFX.EXE` for [installing the own pair on NT 3.x](wdm-driver-host.md#installing-the-own-kmdf-pair-on-nt-3x) |
| `KMDF\amd64\` | The amd64 `WDFLDR.SYS`, `WDF01000.SYS`, `WKWDFH.SYS`, `WKWDFB.SYS` and `OWN.MET` manifest, plus the adopted-driver stubs `WKS600L.SYS` and `WKS600U.SYS` |
| `HOST\` | The WDM driver host for NT 3.1 to 4.0: `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `STREAM.SYS` and the test program `WAVETEST.EXE` |
| `AUDIO\` | The optional class modules `PORTCLS.SYS` and `KS.SYS` for native NT |
| `USB\` | The optional class module `USBD.SYS` for native NT |
| `WIN95\` | `WDMWAV16.DRV`, the Win16 wave driver for hosted Kernel Streaming pins |
| `FEAUDIO\` | `QEMUAUD.INF`, an optional INF for USB audio on Windows 98 First Edition, matching VID 46F4 and PID 0002 |
| `winwdm.lib`, `winwdm-vmm.lib` | The SDK libraries for a native NT driver and for the VMM backend |
| `KITCHK.EXE` | Reports the installed target and checks the kit after installation |
| `HOSTCTL.EXE` | Saves a [diagnostic report](log-collect.md) with `HOSTCTL log collect FILE`. NT3 Setup carries the same tool beside it for installation |
| `SHA256SUMS` | The SHA-256 of each other file of the kit |
| `readme.txt`, `LICENSE` | The release notes in plain text, which point to this README, and the licence |
| `licenses\` | The third-party notices: `GCC-runtime-library-exception.txt`, `MinGW-w64.txt`, `NSIS.txt`, `Open-Watcom.txt`, `Windows-Driver-Frameworks.txt` and `wpa_supplicant.txt` |

`INFCONV.EXE` and `INFCONVC.EXE` (the RDC INF Converter, windowed and console forms) are at the top of the kit; see [RDC INF Converter](inf-converter.md).

On Windows 98 SE and Me, Setup places the template and `HOSTCTL.EXE` in Windows `SYSTEM\WKN51` with the optional NDIS layer. See [route B adoption](ndis.md#route-b-on-windows-98-se-and-me).
