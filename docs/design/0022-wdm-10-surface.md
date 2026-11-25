# 0022 - The WDM 1.0 surface, and each backend's coverage of it

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. It is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"). Its sources are the maintainers' answer to question 121. Question 122 is decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 5), not as the maintainers' pick.

## 1. What this record is

Roadmap task 1.1: the WDM 1.0 surface, written down from named sources. Task 1.2, each backend's coverage of that surface, follows in its own section once that is written. Nothing here changes behaviour. The record says which names make up the floor that a release must complete (`AGENTS.md`, "Purpose": "WDM 1.0 is the floor a release must complete"), and where the list of those names is kept.

Design record 0005 did the same for WDM 1.10, from the Windows 2000 DDK's `wdm.lib`. For the floor it could use only "the floor's nearest kit": the Windows 98 DDK's `WDM.LIB`, which this repository records as the Second Edition DDK. It left task 1.1 open for Windows 98 first edition's own names. This record reads them.

## 2. What it rests on

- **The sources, as the maintainers answered question 121:** for the exports, Windows 98 first edition's `NTKERN.VXD`, read only, each file with its SHA-256; for `wdm.h`, the DDK at hand, naming which kit it is; the gap stated plainly.
- **Windows 98 first edition's files.** They are read from the CAB set in `win98\` of the first edition's retail CD, `win98fe-retail.iso` (SHA-256 `d8cc13d94cc749bb2ea55df9e612c4fa989cc132b9873293f498760c8ddbc69b`). Each file is named with its SHA-256 in `docs/references/README.md`, "The WDM 1.0 surface":
  - `NTKERN.VXD`, version 4.10.0.1998;
  - the five other VxDs that register names for WDM drivers on that edition: `VMM32.VXD` (its module `VMM`), `VTD.VXD`, `VWIN32.VXD`, `VXDLDR.VXD` and `VMCPD.VXD`.

  The installed first-edition guest the maintainers named, read only, holds no loose `NTKERN.VXD`. Setup packs it into `WINDOWS\SYSTEM\VMM32.VXD`, a compressed (W4) container, which is not unpacked here. That guest's `WINDOWS\SYSTEM\VMM32\IOS.VXD` and `IFSMGR.VXD` have the same SHA-256 as the files of those names in the CD's CAB set (`docs/testing/wdm-10-surface.md`, section 2). This ties the CAB set to the guest's build. That its packed `NTKERN.VXD` is byte for byte the CAB set's is not read.
- **The kit.** `win98ddk.exe`, 26,377,712 bytes: the kit `docs/references/README.md` records as the Windows 98 Second Edition DDK, with the same size. Its `BUILD.TXT` says "This DDK Release is synched to Windows98 Build bld1998.6", and its cabinet members are dated after Windows 98 first edition's release. Its `wdm.h` defines `WDM_MAJORVERSION` 0x01 and `WDM_MINORVERSION` 0x00, WDM 1.0. Its free `WDM.LIB` is the library record 0005 read: 336 names imported from `NTOSKRNL.EXE` and `HAL.DLL`.
- **The gap.** No DDK of Windows 98 first edition's own release is held, and none was read. The kit above is the one at hand. It is later than that edition, and section 3.2 shows that its library holds names the edition does not give.
- **The imported tree's inventory,** read first, as task 1.1 asks: `src/qa/wdm_coverage.py` and its evidence `src/qa/evidence/wdm-surface.csv` and `wdm-classification.csv`. They read the WDK 10.0.28000.2526 package's `wdm.h` (WDM 6.0) against Microsoft's documentation pages: 1046 pages, one row each. Of the 320 names of section 3, 226 have a page there; the other 94 (the C run-time names, the `Exf`, `Kf` and `Iof` forms, the exported data such as `KeTickCount`, `_snprintf` and others) have none. The inventory measures a WDM 6.0 page list, not an import library, so it is not the floor. It is kept as found.

## 3. The surface

### 3.1 How the names are read

On Windows 98, a WDM driver's imports of `ntoskrnl.exe` and `hal.dll` are not resolved against a PE file. The release has no PE file of either name. VxDs register export tables with `VXDLDR`'s PE loader instead, by `_PELDR_AddExportTable`: VxD service 0Ch of device 27h, `VXDLDR`. The service takes nine arguments: the table's handle, the module name, the counts of functions and of names, the ordinal base, the name, ordinal and address arrays, and a list.

`src/qa/vxd_export_tables.py` (new, written for this record) reads each call of that service in a VxD file or in each module of a W3 container. In every call read, the nine arguments are pushed as immediates. The reader applies the file's own 32-bit fixups, so each pushed pointer names its object, and it reads the module name and the name array. Nothing is run, and nothing of the files is tracked. The page map of an LE object gives each page's number. In `VMM32.VXD`'s module that number, not the logical order, indexes both the data page and the page's fixups: read in logical order, the module's calls came out wrong.

Two cross-checks on this reading are recorded in `docs/testing/wdm-10-surface.md`, section 2:

- the counts of the Windows 98 Second Edition CD's files, read the same way;
- the counts rdc-usb-windows' own reading of both editions' files gives.

### 3.2 What the first edition registers, and what the kit links

| File | Registers under |
|---|---|
| `NTKERN.VXD` 4.10.0.1998 | `ntoskrnl.exe` 346; `ntpnp.sys` 15; `ntoskrnl.exe` 15 more (the same 15 names); `hal.dll` 33 |
| `VMM32.VXD`, module `VMM` | `ntoskrnl.exe` 9; `hal.dll` 4 |
| `VTD.VXD` | `ntoskrnl.exe` 4; `hal.dll` 1 |
| `VWIN32.VXD` | `ntoskrnl.exe` 6 |
| `VXDLDR.VXD` | `ntoskrnl.exe` 4 |
| `VMCPD.VXD` | `ntoskrnl.exe` 2 |

Under `ntoskrnl.exe` and `hal.dll`, the two modules a driver linked with `wdm.lib` imports from, that is 424 names. `ntpnp.sys` is not a module `wdm.lib` names.

The kit's `WDM.LIB` imports 336 names from those two modules. 320 are in both lists. That leaves two remainders:

- **In the kit's library, not registered by the first edition (16):** `_purecall`, `ExInterlockedAddLargeInteger`, `IoRequestDeviceEject`, `KeAcquireSpinLockAtDpcLevel`, `KeFlushWriteBuffer` (`hal.dll`), `KeQueryPriorityThread`, `KeReleaseSpinLockFromDpcLevel`, `Mm64BitPhysicalAddresses`, `PoCancelDeviceNotify`, `PoRegisterDeviceNotify`, `PoRegisterSystemState`, `PoSetSystemState`, `PoUnregisterSystemState`, `RtlUlongByteSwap`, `RtlUlonglongByteSwap`, `RtlUshortByteSwap`. The first edition's loader resolves an import only through these tables (section 3.1). So, by name, a driver that imports one of these does not load on the first edition. Nine of them are not registered by the Second Edition either (`docs/testing/wdm-10-surface.md`, section 2).
- **Registered by the first edition, not in the kit's library (104):** names the edition's VxDs give that a driver linked with the kit does not import through `wdm.lib`. Among them are the compiler helpers (`_alldiv` and its kin, `_except_handler3`), the resources (`ExAcquireResourceExclusiveLite` and its kin), the older HAL calls (`HalGetAdapter`, `HalGetBusData`, `HalTranslateBusAddress`), the event names of the `Zw` set, and `Nt` names of the system's own.

### 3.3 The floor

**The WDM 1.0 surface is the 320 names that are both imported by the kit's `wdm.lib` and registered by Windows 98 first edition: 299 under `ntoskrnl.exe`, 21 under `hal.dll` (question 122).** These are the names a driver built with the WDM 1.0 kit may import and still load on the edition that defined the level. The list is `docs/testing/wdm-10-surface/surface.csv`. It has one row for each of the 440 names in either list, with the module, whether the kit's library has the name, whether the kit's `wdm.h` spells it, and which file registers it. A row is in the floor when its third and fifth columns are both filled.

The kit's `wdm.h` spells 251 of the 320. The other 69 are the C run-time names, the formats, `Exfi386InterlockedExchangeUlong`, `IoRegisterShutdownNotification`, `NtClose`, `RtlRaiseException`, `RtlUnwind` and `ZwPowerInformation`. The library imports them, but that header declares none of them under its own name. Calling forms come from the header where it has them, as record 0005 takes them from the Windows 2000 DDK's.

The two remainders of section 3.2 are not in the floor. The 16 names only in the kit are WDM 1.10's where 1.10 has them (record 0005 measures them there). The 104 names only in the first edition are not part of any `wdm.lib`.

## 4. What changes, what stays, and how it is tested

Nothing of the drivers changes. New:

- `src/qa/vxd_export_tables.py`, with a self-test that builds an LE module with one call and its fixups, run by `make check` with the other script self-tests (`src/mk/w120.mk`);
- the list `docs/testing/wdm-10-surface/surface.csv`;
- the reading, `docs/testing/wdm-10-surface.md`;
- the files named with their SHA-256 in `docs/references/README.md`.

The surface is a reading of files on the build host. No guest can show it, so no guest reading is taken for this record.

## 5. Questions

- **121** (sources): answered by the maintainers, as section 2 gives it.
- **122** (what the floor is): (a) the names both the kit's library and the first edition give; (b) the kit's library alone; (c) both lists joined. **Recommended: (a).** A driver linked against the 1.0 kit that imports a name of (b)'s 16 does not load on the edition that defined the level. A name of (c)'s 104 is one that no `wdm.lib` lets a driver import. Decided under the maintainers' standing instruction: (a); delegated.
