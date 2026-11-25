# WINUSB's NT driver beside the driver host: host tests and altered copies

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0026 (roadmap task 4.4): which PCI functions the driver host leaves to WINUSB's NT driver, by WINUSB's own settings. Host only: no guest was run, and no guest with WINUSB installed has been read with the host (`wdmhost-bus-drivers.md`, section 5).

## 1. Host tests

`make check imports` in `src` under WSL 2 (`gcc` 15.2.0, GNU Make 4.4.1), on a copy of the branch's `src` and `scripts`: `make` exited 0. `htree_test` printed "Driver host tree: 95 checks of driver ranks, key names, the PCI walk through bridges, BAR decoding, teardown order, the version answer, the choice of an image's level and WINUSB's controllers passed." (73 before; the 22 added are `testWinUsb`'s). `check-imports` printed "check-imports: 20 images, 0 failed", `WDMHOST.SYS` with 96 imports within its list: reading WINUSB's key needs no import the host did not have.

## 2. Altered copies

Each copy changes one rule of `src/host/htree.c` in a fresh copy of `src` and builds and runs `htree_test` against it; each failed it:

| Copy | Failures |
|---|---|
| a UHCI controller WINUSB's whatever `DisableControllers` says | 2 |
| `DisableControllers` read with xHCI on the EHCI bit | 2 |
| USB4 host interfaces left to the host | 3 |
| Intel functions of class 0880 left to the host | 3 |
| `DisableTbt` ignored | 2 |
| every vendor's function of class 0880 taken, not only Intel's | 1 |
| WINUSB present only by its device, not by its service | 2 |
| a disabled service (`Start` 4) taken as present | 1 |
| an absent WINUSB still taking controllers | 1 |
| a `DisableControllers` not set taken as all ones | 2 |

## 3. Not read

- In a guest: the readings of record 0026, section 5, on NT 4.0 with WINUSB's `winusbnt.sys`; listed for the release rounds, not taken.
- On any NT release: `WhWinUsbRead`'s registry reads and its log line, which only a guest runs.
