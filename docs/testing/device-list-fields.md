# The device lists' class and capabilities: host tests, altered copies and builds

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0034: the class name, class GUID and capability word at the end of each line of the driver host's tree (`WH_IOCTL_TREE`, `HOSTCTL tree`), the PDO name before them written as one word, and the capability word in the gateway's node flags on Windows 95 (`WK_GATE_NODE_CAPS`, bits 8 to 17). Host tests, altered copies and the MSVC 6.0 build of the images that carry it. No guest was run; every guest reading is owed.

## 1. Host tests

`make check` in `src` under WSL 2 (`gcc`): `make` exited 0, on a copy of the branch's `src` and `scripts` and again in the branch's `src` with the MSVC images built (its `check-imports` there: 9 images, 0 failed). The two suites the change touches, against the same suites built from `91bea3b`:

| Suite | Before | After | What the new checks hold |
|---|---|---|---|
| `hpure_test` | 115 checks | 275 checks, 0 failures | `WhTreeFields`: each field alone, the three in their order, none, the word in eight upper-case digits and a word of 0, a blank, a control character, `7Fh` and a character above it written as `?`, the line cut at every length of the three fields with nothing written past the room; `WhTreeWord` by the same rule, a room of 0 and 3, no text; `WK_DEVCAP_WORD`: each of the ten fields alone its bit and value, `DeviceD1`, `DeviceD2`, the wake fields and `WarmEjectSupported` no bit, all ten `3FFh`; the reader's rule of the record over lines made with the two routines: a full line, no instance id or PDO name, no fields, a PDO name holding ` class:DiskDrive` written as one word and not read as a field, a key the reader does not know passed over, a line cut inside the fields read as a prefix of each value or refused |
| `vmm_pnplife_test` | 370 checks | 379 checks, 0 failures | the gateway's nodes: the model bus driver's child, its PDO answering `Removable`, `SurpriseRemovalOK` and `DeviceD1`, has `Flags` `REMOVABLE`, `CAPS` and the word `84h`; the controller, the host's own PCI PDO, `CAPS` and `20h` (`SilentInstall`); a second controller whose child refuses the query: the child's `Flags` 0, its controller's `CAPS` set; the header's values (`REMOVABLE` 1, `CAPS` 2, the shift 8, the mask `3FFh`) |

`vmm_gate_test` (153 checks, 0 failures) is unchanged: the gateway copies the records as `WkPnpGateNodes` fills them.

## 2. Altered copies

Each copy changes one line of the scratch copy of `src`, rebuilds the suite named and runs it, and puts the line back; each made it fail. 18 were run, 18 caught (two of them, a key or a word written past the room, ended the suite without its count line; the other 16 by failed checks, 1 to 97 of the suite's):

| Copy | Suite |
|---|---|
| a blank kept in a word; `7Fh` kept in a word | `hpure_test` |
| the word in lower case; seven digits | `hpure_test` |
| `caps:` written without an answer | `hpure_test` |
| the keys of the class and the GUID swapped | `hpure_test` |
| a key, or a word, written past the room | `hpure_test` |
| `SurpriseRemovalOK` on the wrong bit; `NonDynamic` not carried; `DeviceD1` taken for `LockSupported` | `hpure_test` |
| a bit set that no field gave | `vmm_pnplife_test` |
| the word given without an answer (`HaveCaps` not tested) | `vmm_pnplife_test` |
| the word at bit 4 in place of bit 8 | `vmm_pnplife_test` |
| a refused query counted as answered | `vmm_pnplife_test` |
| `WK_GATE_NODE_REMOVABLE` dropped | `vmm_pnplife_test` |
| `WK_GATE_NODE_CAPS` moved to bit 2; the mask one bit short | `vmm_pnplife_test` |

Not caught by a host test, as no host suite builds them: `WhTreeText` and `WhNodeClass` (`src/host/hbus.c`, `src/host/hpnp.c`), which the build compiles; `HaveCaps` cleared when the query's IRP cannot be allocated (no suite fails that allocation).

## 3. Builds

`src/installer/build_msvc.py host vmm w32`, locally, MSVC 6.0 with the Windows 2000 and NT 4.0 DDKs, NASM, JWlink and Open Watcom 2: exit 0, no warning in its output; after `WhNodeClass` was given its answer of which values there are (an INF's class of no characters answered as before), the host group again, exit 0, no warning. `WDMHOST.SYS` SHA-256 `e27f3b9ffb28d10a9fac28ef7764016761d8c23c9a9bdae20a319eb3cce85e86` (the second build), `WINWDM.386` `7a0e654a6fb882cbc5f0a4333aa0840057dbbaac3f179ff755b8d846ae6602e7`, `GATETEST.EXE` `24dd820dbee0d357d1d22281e2709cda356bccc883b96f205b15fc5c5ff483d0`. `scripts/check-imports.py` over `WDMHOST.SYS`, `WINWDM.386`, the five `W1xx.386` targets, `fsdiag/WINWDM.386`, `kitload/WINWDM.386` and `HOSTCTL.EXE`: "check-imports: 10 images, 0 failed", no import list changed (`WDMHOST.SYS` 99 imports, each VMM image 71). `GATETEST.EXE`, a test program, has no import list and was not held to one.

## 4. Not read

No guest. Owed, each an emulator reading: `HOSTCTL tree` on NT 4.0 with the test bus driver `WKBUS.SYS` installed by an INF that names a class, its lines with `class:`, `guid:` and `caps:`; `GATETEST.EXE nodes` on Windows 95 OSR2 with each node's word. rdc-usb-windows' USB Tree reading the fields is that repository's reading.
