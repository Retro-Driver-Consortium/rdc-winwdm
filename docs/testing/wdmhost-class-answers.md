# The driver host's class answers: host tests and altered copies

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0003, section 3.4, as changed for roadmap task 4.6: `IoGetDeviceProperty`'s `DevicePropertyClassName` and `DevicePropertyClassGuid` taken from the INF that installed the device's driver, which `HOSTCTL install /inf` now records, where the host gave every PCI function of its own the class `MEDIA` and its GUID, a USB host controller's included, and a hosted driver's child no class at all. Host only: no guest was run for it, and no driver of the readings of `wdmhost-bus-drivers.md` asks for either property.

## 1. What changed

- `src/qa/hostctl.c`, `importId`: for each ID an INF lists, the `Class` and `ClassGUID` of the INF's `[Version]` section, `%strings%` expanded, are written as `Class` and `ClassGuid` (REG_SZ) beside the ID's `Function` value in `Drivers\<NAME>\AddReg\<ID>`; an INF without them has both taken away there.
- `src/host/hpnp.c`, `classProperty`: both properties, on a PCI function of the host's and on a hosted driver's child alike, read that value of the ID whose INF settings the device got (the node's `AddRegDriver` and `AddRegId`).
- `src/host/hpure.h`, `WhClassSource`: the choice. The INF's value when there is one; else `MEDIA` and `{4D36E96C-E325-11CE-BFC1-08002BE10318}` for a PCI function of the host's of base class 04 (multimedia), the answer the host gave before, kept for an audio driver whose settings an earlier `HOSTCTL` recorded with no class; else `STATUS_OBJECT_NAME_NOT_FOUND`.

## 2. Host tests

`make check imports` in `src` under WSL 2 (`gcc` 15.2.0, GNU Make 4.4.1), on a copy of the branch's `src` and `scripts`: `make` exited 0. `hpure_test` printed "PASS: 73 checks of the driver host's pure pieces: interface links, the host's own threads ended before it goes, the module hook, usbd.sys from a file before the table, a device's class." (68 before; the five added are the class's). `check-imports` printed "check-imports: 20 images, 0 failed", `WDMHOST.SYS` with 96 imports and `HOSTCTL.EXE` with 67, each within its list.

## 3. Altered copies

Each copy below changes `WhClassSource` in a fresh copy of `src` and builds and runs `hpure_test` against it; each failed it:

| Copy | Checks failed |
|---|---|
| every PCI function of the host's answers `MEDIA` (the old answer) | 1 of 73 |
| the INF's class not taken | 2 of 73 |
| `MEDIA` for a child of base class 04 too | 1 of 73 |

## 4. Not read

- In a guest: a hosted driver asking for the class of its device, on any NT release. Listed for the release rounds, not taken.
- `HOSTCTL install /inf` writing `Class` and `ClassGuid`: built, not run (it is a Win32 program and has no host test).
