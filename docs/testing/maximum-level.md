# The maximum reported level: host tests and builds

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0006, section 13 (the maximum reported level, `WdmMaxLevel` and `NdisMaxLevel`): host tests, altered copies and the MSVC 6.0 build of the images that carry it. The initial host work had no guest reading.

## What was run

| What | Result |
|---|---|
| `make check` under GCC (the whole host suite of `src/Makefile`, with `vercap_test` new) | 0 failures |
| `vercap_test`: the shared rule of `src/include/wkvercap.h` | the levels of each kind, every text form and refusal, the cap that lowers, never raises, ignores what is no level or is above what is implemented, `NdisGetVersion`'s UINT form, the version test |
| `htree_test`: the NT choice (`WhLevelChooseCapped`, `WhLevelValueOf`) | no setting, a lowered automatic level, a system-wide 1.0 beside a cap of 1.0, an own value above and below the cap, a cap above or no level, a short, long or wrong-type value, the settings ignored, the mark |
| `vmm_hio_test` and `vmm_plat31_test`: the VMM backend | the answer follows the level and takes none above what is implemented; both keys read on Windows 95 and on Windows 3.x with each form and refusal; the NDIS value given through the registry (95) or the settings (3.x), a stale value taken away, a refused registry logged and asked again |
| `ndis_pure_test` and `wkndis_test` (scenario `max-level`) | registration refused above the level reported (in its pure form, with a level below 5.0 that no setting can give); `DllInitialize` reading the value, the values ignored and logged, `IgnoreLevels`, an absent key, a path of nothing, no key left open |

## Altered copies

Each altered copy changes one line of the code under test, in place and put back, and must make the test fail: 30 were run and every one was caught (a cap that raises, that never lowers, that takes a value that is no level, NDIS 4.0 taken as a level, trailing text and a wrapping hex number taken, the version test one off, the NT choice ignoring the cap or not ignoring it with the other settings or not saying why, a short or wrong-type value read as a level, the VMM level not clamped or ignored, the caps read on Windows 3.x only, a WDM cap above what is implemented taken, an NDIS value that is no level taken, a stale value left, a publication done on a failure or repeated or to the wrong key, registration not capped, the NDIS value not read, taken when it is no level, `IgnoreLevels` not kept, not logged above, `NdisGetVersion`'s UINT in the compact form). One more, registration ignoring the level reported inside `wkndis.c`, could not be caught when those 30 were run, while registration stopped at 5.0 and 5.0 was the lowest level; registration now takes 5.1 and the scenario refuses 5.1 under a cap of 5.0, which that change would fail, but that altered copy was not run again.

## Builds

The groups the change touches (host, vmm, ndis, w32) were built with MSVC 6.0 and the DDKs and Open Watcom by `src/installer/build_msvc.py`, locally, exit 0 (the whole build, once, before the review fixes; the four groups again after them). `scripts/check-imports.py` over `WDMHOST.SYS`, `WKNDIS.SYS`, `WKNDIS95.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS`, `WINWDM.386`, the `W1xx.386` targets and `HOSTCTL.EXE`: 12 images, 0 failed, no import list changed.

## Not read

No guest. Owed: the NT host with `WdmMaxLevel` (the mark, `HOSTCTL level`, `HOSTCTL maxlevel`), the platform reading `SYSTEM.INI` with `Get_Profile_String` on Windows 95 and on Windows 3.x, and `WKNDIS.SYS` reading `NdisMaxLevel` on each system. `src/host/hload.c` is not host-tested apart from the pure choice it calls, and `HOSTCTL maxlevel` is not host-tested.

## Windows 95 boot handoff

The build host ran the focused VMM tests and built the `vmm`, `ndis` and
`wkwltest51` groups with MSVC 6.0, NASM and JWlink. The candidate
`WINWDM.386` and `WKNDIS.SYS` passed their import lists. The generated
definition exposes `WkNdisSetBootLevels` at ordinal 188, and
`ndis51_inventory.py check-image` found the named export in the linked image.

- `vmm_plat31_test` kept a configured 5.0 cap when key creation or a write
  failed, the read-back was stale or locked, or the `IgnoreLevels` read
  failed. It checked the read-back diagnostic, a valid and a malformed
  override, and an explicit zero cap even when a stale value could not
  be deleted.
- `vmm_modlib_test` used fake library images and checked that the loader
  gives the cap before `DllInitialize` only for `WKNDIS.SYS` on Windows 95
  with a callable export. An absent or forwarded export still calls
  `DllInitialize` with the registry path.
- `vmm_file_test` checked that a retry stays unqueued before the native
  worker runs, including after creation fails, and is served once the
  worker is running. The `wkndis_test` boot-level scenario checked the
  reported version with a capped, cleared or overridden handoff.

Single QEMU readings of the preceding images on retail and OSR2 logged
a cap of 5.0 in WKNDIS and removal of the seeded stale cap in the cleared
phase. In both readings the loader found four unresolved protocol
imports in the test driver, so the probe never registered. The rerun
fixture selects the miniport-only version probe, whose 22 NDIS imports
were all found in the rebuilt `WKNDIS.SYS`. The retail and OSR2 reruns are
owed for the current images, including 5.0 reporting, 5.1 refusal with
5.0 fallback, then 5.1 reporting and registration after clearing.
