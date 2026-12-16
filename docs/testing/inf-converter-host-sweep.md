# RDC INF Converter: host sweep over device makers' packages

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The sweep was run before the tool was renamed from Driver Porter; the commit it cites records the source under `src/qa/drvport/` and the programs as `DRVPORT.EXE` and `DRVPORTC.EXE`. The names in this page are the current ones.

The host sweep of design record 0111, section 12: the converter's core run on a build host over real driver packages. It is a host reading of the conversion only; no INF was read by a Windows setup engine and nothing was installed. The packages are the device makers' files, read only; none of them, and nothing derived from them, is tracked here.

## What ran

- The core of `src/qa/infconv/infconv_core.c` as commit 1b4aba00 records it (the sweep ran on the working tree that commit took in, with rule W9's `Ndi\DeviceID`), driven by a scratch program with file callbacks of its own; the running system reported as Windows XP x86, so no run read a running system's own exports (rule I3).
- Inputs: every folder holding an INF in rdc-usb-external-drivers (150 folders, 160 INFs: audio, Ethernet, HID, serial, smart card, storage and Wi-Fi drivers for 98 SE and Me, 2000, XP, XP x64, Vista and 7) and the Realtek Ethernet packages for Windows XP, 7, 8 and 10 of the RTL8152 to RTL8157 and RTL8168 import study (18 INFs, UTF-16LE).
- Each folder converted for its own system and every lower target: x86 down to NT 3.1 and Windows 95; x64 packages for XP, Server 2003, Vista and 7 x64 up to the package's own system. 1,296 runs, each with `/report`.
- A cross pass: each folder converted for XP with the other bitness, to drive the refusal path: 168 runs.

## Outcome

- No crash and no hang: every run ended with exit code 0, 1, 2 or 3; the slowest took 1.9 seconds.
- Every INF was converted or refused with a reason: the main pass read 1,371 INFs and wrote 1,371; the cross pass refused 143 runs, each with "this INF has no models for x64" (93) or "for x86" (59) per INF.
- A `INFCONV.LOG` was written for every run (1,296 and 168).

| Exit code | Main pass | Cross pass |
|---|---|---|
| 0, written, every import found | 53 | 1 |
| 1, written, missing or not-checked functions | 1,019 | 7 |
| 3, written, other warnings | 224 | 17 |
| 2, nothing written | 0 | 143 |

Exit code 1 is the usual result because nearly every package carries a user-mode DLL (a coinstaller, a property page, a setup helper) whose `kernel32.dll`, `user32.dll`, `msvcrt.dll` or `setupapi.dll` imports no table of record 0111, section 8 covers, so they are "not checked"; and from XP on, `ndis.sys`, and from Server 2003 and Vista on, the kernel itself have no table off the running system.

The main warnings: names that need an RDC WinWDM option (mostly the NDIS layer's names on NT 3.x, 4.0 and 95, and the WDM 6.00 names on the 98 family); `Include`/`Needs` pairs not known on the target (`netvwifibus.inf` in the Realtek Wi-Fi INFs, `pci.inf`, `bth.inf`, `winusb.inf`); Wi-Fi network media kept on the 9x systems (W9 handles Ethernet only); files an INF names that the maker did not ship (183, among them catalogs and a driver file shipped only in another system's folder).

The functions most often missing: on NT 3.x and 4.0 newer kernel names (`KeFlushQueuedDpcs`, `ObDereferenceObjectDeferDelete`) and NDIS 6.20 names outside the NDIS 6 layer's list (the reader-writer locks, `NdisMRegisterScatterGatherDma`); on Windows 95 the compiler helpers `_allmul` and `_aulldiv` (as the catalog stood at the sweep; `WINWDM.386` serves them and the catalog now says so, `docs/testing/athr-import-analysis.md`) and KMDF; on 98, 98 SE, Me and 2000 every NDIS 6 name; on XP the processor-group names (`KeGetCurrentProcessorNumberEx`) and `PoRegisterPowerSettingCallback`.

## Against the makers' own older packages

Where a maker ships one package per system (ASIX AX88772, AX88178 and AX88172, MosChip MCS7830, Davicom DM9620, Realtek RTL8150 and RTL815x), the newer package converted for an older system was compared with the maker's own package for it:

- The 98 SE network form matches the makers' in its loader values (`DevLoader` `*ndis`, `DeviceVxDs`); the makers also write `Ndi\DeviceID` per adapter, which rule W9 now writes too, and `Ndi\CardType`, `Ndi\HelpText` and `AdapterName`, which it does not. Their `UpperRange` is `ndis3`, the converter's `ndis3,ndis4,ndis5`.
- From Vista and 7 down to XP the converted INFs carry the NDIS 6 standard keywords (`*SpeedDuplex`, `*JumboPacket`) where the makers' XP INFs use keywords of their own: the converted package installs the newer driver, which reads the newer keywords.
- Hardware IDs, service names and files differ only where the makers' packages themselves differ.

## Defects found and fixed

Each now has a host case in `src/qa/infconv_test.c` that fails without the fix: a plain `NT` models decoration matching an x64 target was dropped; a 9x INF kept a `.Wdf` section with UMDF lines; a UTF-16 INF without a byte order mark, or with a lone surrogate or trailing NUL padding, was refused; `Ndi\DeviceID` was not written for the 9x network installer; the HOSTCTL steps of an NT 4.0 report were repeated once per install section.

## `/WKN6` for Server 2003 x86, XP x64 and Server 2003 x64

A host reading of the conversion only, by the same kind of scratch program as above, over two Windows 7 packages, read only and not tracked: Realtek's USB Ethernet package 7.61.20 (`rtump62x86sta.INF` and `rtump62x64sta.INF`, `rtump62x64.sys` SHA-256 `17c4c0d5e6fed432aa6fe030900c163fda46ee5ddc646bd62073db69b93f1d18`), with its three commented RTL8157 model lines made active as the rigs make them and converted with `/device:USB\VID_0BDA&PID_8157`; and the TP-Link Archer T2UB Nano Wi-Fi package of Realtek's `netrtwlanu.inf` (x64 `rtwlanu.sys` SHA-256 `e1836af5d4297c51ff7c0d25292d0ec172412f45de8b48fe14fc20c3efb99c7a`), converted whole. A third input was the x64 RTL8157 package with Microsoft's `WdfCoInstaller01009.dll` and its `CoInstallers` and `.Wdf` sections added, the form of the stand-in INFs of the lane rigs.

- The five inputs (the x86 and x64 forms of both packages and the x64 one with the coinstaller) were each converted for Windows 2000, XP, Server 2003, NT 4.0 and Me x86 and XP, Server 2003 and 7 x64, with and without `/WKN6`: 80 runs by the converter before the change and the same 80 after it. Every file written for a target the converter accepted before is the same byte for byte; only the refusal text for the targets `/WKN6` refuses changed. The Server 2003 x86 `/WKN6` INFs are the XP x86 ones but for their first comment line.
- The XP x64 and Server 2003 x64 `/WKN6` outputs were compared with the hand-made INFs that bound on XP x64 in the lane rigs. The same for both packages: the `NTamd64` models, the install section, the service flags, `ServiceType=1`, `StartType=3`, `ErrorControl=1`, `ServiceBinary=%12%\WKN6.SYS`, `LoadOrderGroup=NDIS`, the renamed vendor image named in `WkNdis6Image`, no `CoInstallers32`, `KmdfService`, `KmdfLibraryVersion`, coinstaller copy or `WKN6.SYS` copy. Two differences, both the x86 binding's rules: the converter renames `Ndi\Service` to the generated service (one hand-made INF kept the vendor's name), and it renames the T2UB image (the hand-made INF kept `rtwlanu.sys`). Only x64 files were copied.
- The input with the coinstaller lost its `.Wdf` section, the coinstaller's registration and copy row, and the DLL, each reported as a W14 change; its emptied `CoInstallers` sections and its `SourceDisksFiles` row stay, unused.

No converted package was installed in this reading; the guest readings are in `ndis6-x64-readings.md`, section 4 (record 0117, section 9.4).

This reading was taken before record 0117's question 916 gave each `/WKN6` package its own loader copy: since then `ServiceBinary` names that copy (`W6` and six characters), the package carries it, and the service's `Parameters` name it and its SHA-256; the rest of the comparison above stands.
