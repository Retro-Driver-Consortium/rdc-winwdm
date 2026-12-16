# 0071 - KMDF 1.9 and 1.7 NDIS drivers on Windows 2000 under WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Its questions are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done"); the blanket decision covers the record once an independent review agrees. Record 0172 replaces the NDIS 5.1 KMDF adoption stub and vendor network-driver procedure.

**Roadmap:** task 6.15 and its reading task 6.15-R (the fragment of lane `kmdf2k` adds them). The maintainers decided that KMDF on WinWDM starts with Windows 2000, RTM and service packs 1 to 4, and that Windows NT 3.x and 4.0 and the 9x systems are decided later, with the numbers this record and its readings give (maintainers).

## 1. What this record is

Four vendor NDIS LAN drivers of rdc-usb-external-drivers are built on Microsoft's Kernel-Mode Driver Framework: `ax88179_178a.sys` (wxpvis, KMDF 1.9), `ax88772.sys` and `ax88772b.sys` (w2k-xp, KMDF 1.7) and `DM9USB.sys` (wxp-7 Winxp, KMDF 1.9). Each binds the framework through `WdfVersionBind` of `wdfldr.sys`. Until now every WinWDM host refuses them by name (`docs/testing/ndis-lan-readings.md`). This record designs what the first target, Windows 2000, needs: what the system gives, what Windows 2000 before service pack 4 needs laid down, what WinWDM's Windows 2000 stubs must not shadow, and how the XP-only builds, which register NDIS 5.1, reach the system's NDIS 5.0 (records 0043 and 0044). It also gives the effort numbers for the other systems from what the work found.

The KMDF runtime is the user's: the `WdfCoInstaller0100x.dll` each vendor package carries. RDC ships no Microsoft file and states no legal conclusion; the licence facts the study read are not repeated here as a conclusion.

## 2. What it rests on

- The gap study of lane `kmdfstudy` (a read-only static study of the four builds, the coinstallers and the framework files; its CSVs name every import and every `Wdf` function). The four builds, by SHA-256 (first 16 hex digits): `ax88179_178a.sys` `7f8bdadd509b60e2`, `ax88772.sys` `30f7b50549ebe979`, `ax88772b.sys` `bc8efadfd07b4d80`, `DM9USB.sys` `24e7bbe1a24fa13b`. They use 48 distinct framework functions and no WMI, power policy object, interrupt, DMA or queue object.
- The user-supplied runtime: `WdfCoInstaller01009.dll` (SHA-256 `7a6bf1f950684381205c717a51af2d9c81b203cb1f3db0006a4602e2df675c77`) and `WdfCoInstaller01007.dll` (`bcf6fbbdf1ad402dc761f87d79688c9b81aa70d63b835fc6618fc8e0686f39f4`) in the vendor packages. Each carries a cabinet (resource `WDFCAB_RESOURCE`) holding `Microsoft Kernel-Mode Driver Framework Install-v1.9-Win2k-WinXP-Win2k3.exe` (and the 1.7 form), which holds `update.exe`, `update_win2k.inf`, `wdfldr.sys` and `wdf01000.sys`. The 1.9.7600.16385 files: `wdf01000.sys` 444136 bytes (`407284d3055dc11944d4ee7e4357e7cf9caf8ca40ca50633ab6fd4a82cb7eea6`), `wdfldr.sys` 37608 bytes (`d2d9b91438d5cc4915d1e24ae2727c9210153f48cc09339351744e465fd491fd`).
- `update_win2k.inf` of the 1.9 package, read for this record: `NtMajorVersionToUpdate=5`, `NtMinorVersionToUpdate=0`, `NtServicePackVersion=0`, `MinNtServicePackVersion=0`, `MaxNtServicePackVersion=2560`; a prerequisite that `wdf01000.sys` is absent or not newer than 1.9.9999.0; it copies `wdfldr.sys` and `wdf01000.sys` to `%12%` (`System32\Drivers`) and writes `HKLM\System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1` value `Service` = `Wdf01000`, and the `SafeBoot\Minimal` and `SafeBoot\Network` entries of `Wdf01000.sys`. Its own conditions name no service pack floor, so the package does not refuse any service pack by its INF; that it installs and runs was read on RTM and SP4 only (section 6). Microsoft supports the framework on Windows 2000 with service pack 4 only (maintainers), which is a support statement, not a mechanism of the package.
- The static names: every `ntoskrnl.exe`, `hal.dll`, `ndis.sys` and `usbd.sys` name each of the four builds imports, and every `ntoskrnl.exe` and `hal.dll` name `wdfldr.sys` and `wdf01000.sys` (1.7 and 1.9) import, is exported by Windows 2000's own files on RTM, SP1, SP3 and SP4 (`scripts/imports/systems/w2k-rtm`, `w2k-sp1`, `w2k-sp3`, `w2k-sp4`; the framework's own cross-references to each other aside). The study's 191-name inventory gives 167 present, 0 partial and 0 missing on every Windows 2000 level. The framework looks up nine more names at run time through `MmGetSystemRoutineAddress` (`IoConnectInterruptEx`, `IoDisconnectInterruptEx`, `IoCreateDeviceSecure`, `IoSetCompletionRoutineEx`, `KeSetCoalescableTimer`, `KeGetCurrentProcessorNumberEx`, group affinity, `RtlGetVersion`, `PoGetSystemWake`); none is exported by any Windows 2000 kernel, so the framework's service pack 4 support rests on its own tolerance of their absence; the names say nothing against the earlier levels, and 23 of the 191 names are outside the inventory's surface, so this is a static finding, not a reading.
- Records 0043 and 0044 (NDIS 5.1 beside the system's NDIS 5.0; the Windows 2000 loader stubs `WKN51.SYS` and `WKN51U.SYS`; `HOSTCTL ndis51 adopt`), and `docs/testing/ndis-final-round-readings.md` (the Windows 2000 RTM reading of the stubs).

## 3. The design

### 3.1 What Windows 2000 service pack 4 gives natively

Everything the four drivers need except NDIS 5.1. With the vendor's package installed as the vendor ships it, the INF's `CoInstallers32` entry runs the user's coinstaller, which runs the framework's update package (`update.exe` with `update_win2k.inf`) and so lays `wdfldr.sys`, `wdf01000.sys` and the `KmdfLibrary` registry value (section 3.2) before the driver's service is started; the system's own kernel loader then resolves the driver's `wdfldr.sys` imports by loading `wdfldr.sys`, as it does for any driver that imports a module in `System32\Drivers`. WinWDM takes no part in that path. A build whose NDIS registration is 5.0 therefore needs nothing of rdc-winwdm on Windows 2000 SP4; one whose registration is 5.1 reaches the stub of section 3.4.

### 3.2 What service packs before 4 need

The same files and registry values, and nothing else is read in the package as service pack dependent: the INF's version section admits service pack 0 and above. What `update_win2k.inf` lays, for a manual step or an installer step of the user's own package:

| Item | Value |
|---|---|
| `%SystemRoot%\System32\Drivers\wdfldr.sys` | the framework's loader, copied from the user's package |
| `%SystemRoot%\System32\Drivers\wdf01000.sys` | the library of major version 1 |
| `HKLM\System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1`, `Service` (REG_SZ) | `Wdf01000` |
| the service `Wdf01000` | created by the library's own `WdfRegisterLibrary` path or by the coinstaller (read in section 6) |
| `HKLM\System\CurrentControlSet\Control\SafeBoot\Minimal\Wdf01000.sys` and `...\Network\Wdf01000.sys` | default value `Driver` |

Whether `wdfldr.sys`'s version checks refuse before service pack 4 was read on Windows 2000 RTM: they do not (section 6). rdc-winwdm lays none of these files: its installer offers no step that copies a Microsoft file. The documented manual step is to install the driver with its own INF, whose coinstaller does it, or to run the user's own `Install-v1.9-Win2k-WinXP-Win2k3.exe`. `docs/using/ndis.md` says this.

### 3.3 What WinWDM's Windows 2000 stubs must not shadow

The stubs are loaded in place of the miniport's service image, so a stub that names `wdfldr.sys` in its own import table makes the system load the framework's loader for it. Three rules:

1. `WKN51.SYS` and `WKN51U.SYS` never import `wdfldr.sys`, so that they load on a system with no framework; an image that imports it is not given them (`HOSTCTL ndis51 adopt` picks by the image's imports).
2. The framework's four names a client may import (`WdfVersionBind`, `WdfVersionUnbind`, `WdfVersionBindClass`, `WdfVersionUnbindClass`, as the study's drivers show) are never supplied by rdc-winwdm: they resolve to the user's `wdfldr.sys` through the new stub's own import table, so the framework that binds is Microsoft's, not a stand-in, and no WinWDM table can hide a newer one.
3. WinWDM's own `NDIS.SYS` tables (`Wk51Overrides`, the system's `ndis.sys` names) keep the order of record 0044 (`Wk51Overrides` first, an intended list of the names the stub must translate, `NdisMRegisterMiniport` among them, then the system's `ndis.sys` names, then the supplement). The stub does not name `Wdf` functions of any other module and exports no framework name.

### 3.4 The NDIS 5.1 route for the XP-only builds

`ax88179_178a.sys` and `DM9USB.sys` are XP builds; the study's 2000 catalog shows every `ndis.sys` name they import is exported by Windows 2000's own NDIS (RTM and later), so the load fails, if it fails, at registration (record 0044, section 1, first failure mode), not at import. The route is record 0044's loader stub: the vendor service is adopted by a stub, which loads the vendor image, binds its imports and calls its entry, so the registration reaches the stub's `NdisMRegisterMiniport`, which presents the system 5.0 characteristics. A KMDF image's `wdfldr.sys` imports are not names of `ndis.sys`, `ntoskrnl.exe`, `hal.dll` or `usbd.sys`, so none of the two existing stubs resolves them and the binder refuses the image by name. A third stub, `WKN51K.SYS`, closes that: it is `WKN51U.SYS` built also with the four `wdfldr.sys` names as its own static imports (`src/ndis/wkn51wdf.c`, `-DWK51_WDF`), so the system loads `wdfldr.sys` for it when the user's package has laid the framework down and refuses to load the stub otherwise. `HOSTCTL ndis51 adopt SERVICE` selects it for an image that imports `wdfldr.sys` (whether or not it imports `usbd.sys`), and Setup places it beside the other two on Windows 2000 and removes it at uninstall, as it does them (`docs/using/ndis.md`).

### 3.5 The options

| | How | For | Against |
|---|---|---|---|
| (a) a third stub that imports `wdfldr.sys` (recommended; question 650) | section 3.4 | the system's own loader resolves the framework, the framework is Microsoft's, one more image of the pattern of `WKN51U.SYS` | one more image to ship and to adopt |
| (b) the stub finds `wdfldr.sys` at run time (the loaded module list, then its export table) | no third image | no new file | the stub must load `wdfldr.sys` itself (no service key exists for it; `MmLoadSystemImage` is not exported by Windows 2000), duplicating the system loader |
| (c) an RDC subset framework (study, band C) | no Microsoft file | none needed from the user | 2 to 4 thousand lines of C and a new set of readings; it replaces a framework Microsoft supports here |

## 4. What changes, what stays

Changes: `src/ndis/wkn51.c` and `wkn51.h` (the `WK51_WDF` form and its resolver), `src/ndis/wkn51wdf.c` (new), `src/installer/build_msvc.py` and `src/mk` (the image `WKN51K.SYS` and its import list `scripts/imports/wkn51k.sys.allow`), `src/qa/hostctl.c` and `hostctl_lib.h` (the stub choice, the in-use and release rules), `src/installer/desktop.nsi` (the file placed and removed), `docs/using/ndis.md`. Stays: `WKN51.SYS` and `WKN51U.SYS` as they were (no import of `wdfldr.sys`), the 9x layers, the host's refusal of KMDF images on NT 3.1 to 4.0 and Windows 95 (`docs/testing/ndis-lan-readings.md`), and every vendor file untouched.

## 5. How it will be tested

Host: `build/wkn51_test` in its `WK51_WDF` form (a fixture image importing `wdfldr.sys!WdfVersionBind` binds to the stub's import, an unknown `wdfldr.sys` name is refused by name, the resolver array holds the new table) and `hostctl_test` (adopt picks `WKN51K.SYS` for a `wdfldr.sys` importer, with or without `usbd.sys`; refuses with the image missing; the release and in-use checks know three stubs). Guest, on emulator readings (usb-wdm-free's `axemu.py` and `ax7emu.py`, whose simulated host answers DHCP, ping and HTTP, over `usb-redir` on a QEMU UHCI controller; section 6): on Windows 2000 RTM, SP3 and SP4 (read-only overlays of the pinned bases), each driver installs, starts, passes a ping and a one-megabyte transfer, survives an unplug and a replug, and uninstalls.

## 6. The readings

Recorded in `docs/testing/kmdf-2000-readings.md` (single QEMU emulator readings, a simulated AX88772B and AX88179 over `usb-redir`, the rig in `src/qa/kmdf2k`). What they gave:

- On Windows 2000 RTM and SP4 a vendor KMDF 1.7 NDIS miniport (`ax88772b.sys`) installed from its own INF, its coinstaller laid `wdfldr.sys`, `wdf01000.sys` and the `KmdfLibrary` value, and the device started with no WinWDM file involved. WdfLdr did not refuse on RTM, so the version check the maintainers asked about does not refuse before service pack 4 in this reading (service packs 1 to 3 not read: the SP3 base would not reach a desktop).
- A KMDF 1.9 XP build (`ax88179_178a.sys`): native, its service does not start on 2000 RTM (problem 31; the registration call and its status were not captured, so that it is the NDIS 5.1 registration is the expected cause, not a reading); adopted through `WKN51K.SYS` and after a restart of Windows it started and ran from the stub. A disable and enable of the device is not enough.
- Unplug, replug and removal of the device passed on RTM for both routes (the removal leaves the adopted service's `ImagePath` pointing at `WKN51K.SYS`: `HOSTCTL ndis51 release` and Setup's uninstall were not read). SP4 read only the AX88772B install and start; both SP4 AX88179 runs failed at install, before adoption.
- Neither vendor driver moved a frame against the simulated chips (no bulk IN read, no bulk OUT, the AX88179 "Cable Disconnected"), where a non-KMDF control driver on the same guest and emulator passed DHCP, ping and a 1 MiB transfer. One run on a real AX88179 then settled it: on Windows 2000 SP4, through `WKN51K.SYS`, the vendor KMDF 1.9 driver started, took a DHCP lease, answered 4 of 4 pings to the gateway and fetched an HTTP page (`docs/testing/kmdf-2000-readings.md`, section 5). The framework's USB target on 2000 is therefore not the cause; the simulated chip model was. Open: the AX88772B (KMDF 1.7) on a real chip, a larger transfer, RTM, SP1 and SP3 on a real chip, the DM9USB build (no model, no chip here).

## 7. Questions

650. Which route for a KMDF image's `wdfldr.sys` imports on Windows 2000: (a) a third stub that imports it, (b) a run-time lookup in the stub, (c) an RDC subset framework? Recommended (a); decided by the recommended option, delegated.

651. Is a restart of Windows after `HOSTCTL ndis51 adopt` acceptable for a KMDF driver that was already started once natively (the reading: a disable and enable left it at problem 31)? Recommended yes, documented in `docs/using/ndis.md`; decided by the recommended option, delegated.

## 8. Effort for the other systems, from what the work found

The study's bands (kmdfstudy `REPORT.md`, section 7) with what was learned:

| System | Band before | Now |
|---|---|---|
| 2000 SP4 | 0-2 days | the vendor KMDF 1.7 driver starts on SP4 (one reading); the stub route was read on RTM only, with the AX88179, and both SP4 AX88179 runs failed at install before adoption (rig wizard handling) (one engineer-week actual, of which the stub and its host tests about 1 day and the guest rig the rest); what remains is the unexplained missing data path of the vendor drivers on the emulator (1-3 days to separate emulator from framework with an XP control, more if it is the framework's USB target) |
| 2000 RTM-SP3 | 3-6 days | the installer step is not needed: the vendor coinstaller lays the files on RTM and WdfLdr did not refuse there (KMDF 1.7 on RTM and SP4, KMDF 1.9 on RTM; SP1 and SP3 not read); 1-2 days to read SP1 and SP3 once their bases boot to a desktop |
| NT 4.0 | 2-4 weeks | unchanged. The 2000 route rests on Microsoft's own `wdfldr.sys` and `wdf01000.sys` running on a system whose kernel exports every name they import (167 of 191 present, none missing); NT 4.0 has 1 partial and about 20 names not inventoried, no `MmGetSystemRoutineAddress` for the nine run-time lookups, and the stub could not rely on the system loader to load `wdfldr.sys`, so the chained hosting of the study (records 0047 and 0048) stays the work |
| NT 3.51, 3.50, 3.1 | +3-5 days, +1 week, +1-2 weeks | unchanged |
| 95, 98, Me | 3-5 weeks and more | unchanged; the third-stub pattern needs a system loader that resolves `wdfldr.sys` for the stub, which these systems do not have |

The readings do not change the order the study recommended: 2000 first, then NT 4.0 (route A or the subset framework, route C), decided on whether WinWDM may require user-supplied Microsoft files.
