# The package

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

`rdc-winwdm-<version>.zip` holds the installation folders below. [Releases](../../releases/) records the files of each release, with their sizes and SHA-256.

## Choose the folder for your Windows

Run `SETUP.EXE` at the top of the unpacked kit to start the matching installer automatically, or run Setup from the folder listed here.

| Folder | Windows |
|---|---|
| `95\` | Windows 95 |
| `98-me\` | Windows 98 First Edition, Second Edition and Me |
| `nt3-4\` | Windows NT 3.1, 3.50 and 3.51; use `nt3-4\nt4\` on NT 4.0 with Explorer |
| `nt-x86\` | Windows 2000, XP and Server 2003 (32-bit) |
| `nt-x64\` | Windows XP x64 and Server 2003 x64 |

## v1.11.0.0 kit layout

Each Windows level folder is self-contained when copied whole, including its subfolders.

Setup [upgrades v1.5 to v1.10 in place](install.md#upgrading-from-v15-to-v110). To replace v1.2, v1.3 or v1.4, [remove the installed kit with its own uninstaller](install.md#moving-from-an-earlier-kit) first.

| Path | Contents |
|---|---|
| `SETUP.EXE` | Starter for the matching Setup. |
| `95\` | Windows 95 Setup and `WDMWAV16.DRV`, the Win16 wave driver for hosted Kernel Streaming pins. |
| `98-me\` | Windows 98 and Me Setup. |
| `98-me\fe\` | `QEMUAUD.INF`, an optional INF for USB audio on Windows 98 First Edition, matching VID 46F4 and PID 0002. |
| `nt3-4\` | Program Manager wizard `SETUP.EXE`, `INFO.EXE` and `UNINST.EXE`; the `W100.SYS`, `W105.SYS`, `W110.SYS` and `W120.SYS` kernel images. |
| `nt3-4\nt4\` | Windows NT 4.0 Setup for Explorer. |
| `nt3-4\host\` | WDM driver host for NT 3.1 to 4.0: `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `STREAM.SYS` and `WAVETEST.EXE`. |
| `nt3-4\audio\`, `nt3-4\usb\` | Optional class modules for native NT: `PORTCLS.SYS` and `KS.SYS` for audio, and `USBD.SYS` for USB. |
| `nt3-4\kmdf\` | x86 `WDFLDR.SYS`, `WDF01000.SYS`, `WKWDFH.SYS`, `WKWDFB.SYS` and `OWN.MET`, with `WKWDFX.EXE` for [installing the own pair on NT 3.x](wdm-driver-host.md#installing-the-own-kmdf-pair-on-nt-3x). |
| `nt-x86\` | Setup for Windows 2000, XP and Server 2003 (32-bit), with optional WDM 6.00 for adopted drivers. |
| `nt-x64\` | Setup for Windows XP x64 and Server 2003 x64, with the kit's amd64 KMDF pair. A kit built without the amd64 inputs omits this folder. |
| `nt-x64\kmdf\` | amd64 `WDFLDR.SYS`, `WDF01000.SYS`, `WKWDFH.SYS`, `WKWDFB.SYS` and `OWN.MET`, plus the adopted-driver stubs `WKS600L.SYS` and `WKS600U.SYS`. |
| `tools\` | `KITCHK.EXE`, which reports the installed target and checks the kit; `HOSTCTL.EXE` for diagnostics such as `HOSTCTL log collect FILE`; and the windowed and console forms of [RDC INF Converter](inf-converter.md), `INFCONV.EXE` and `INFCONVC.EXE`. |
| `sdk\` | `winwdm.lib` and `winwdm-vmm.lib`, the SDK libraries for native NT and the VMM backend. |
| `SHA256SUMS` | The SHA-256 of each other file in the kit. |
| `readme.txt`, `LICENSE` | The plain-text kit guide and the licence. |
| `licenses\` | Third-party notices in `GCC-runtime-library-exception.txt`, `MinGW-w64.txt`, `NSIS.txt`, `Open-Watcom.txt` and `Windows-Driver-Frameworks.txt`. |

Each level also carries `HOSTCTL.EXE` and both INF Converter programs, with `INFCONV.ID`, by which Setup checks them. Setup installs the converter from these files, so copy the whole folder: from `SETUP.EXE` alone everything else is installed, and Setup says that the converter is missing. Run `HOSTCTL install`, `HOSTCTL host register`, `HOSTCTL wave install` and `HOSTCTL midi install` only from `nt3-4\host\`, or from `WINWDM\HOST` in the Windows folder after Setup, where their companion files are provided. This also applies when copying the stream class library. See [the driver host guide](wdm-driver-host.md).

Windows 95 and NT 4.0 Setup install `RDCCNG.SYS` with the WDM 6.00 level. Windows 98 and Me Setup lay it with the WDM supplement; only WDM 6.00 uses it.
