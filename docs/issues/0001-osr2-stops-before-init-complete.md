# 0001 - Windows 95 OSR2: WINWDM.386 of the file services stops before Init_Complete

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State:** answered by design record 0021 on Windows 95 OSR2, read once on QEMU (single); open for Windows 95 retail. The record takes the stop to be `_VWIN32_CreateRing0Thread` called at `Init_Complete`, before the Win32 kernel whose thread it makes is up (inferred, not read), and moves the call to `Kernel32_Initialized`; its image, with the same devnode and test driver as below, passed `Init_Complete`, read and mapped the test driver, made the worker after it and reached the desktop (`docs/testing/vmm-file-services.md`, section 5). Seen on an emulator only (QEMU); not read on a real machine.

## What was observed

`WINWDM.386` built from source at commit `1a76d31` (files for hosted drivers on Windows 95, design record 0008, with `Get_DDB` asked only on VMM 4.0 and later; SHA-256 `3eb02f2ab3a9b2cdc0d632bf4d07e5aeef5f99c626d786c5bbf0351dfcd11fd9`), loaded by a `device=` line of `[386Enh]` on Windows 95 OSR2 (4.00.1111), with QEMU's xHCI devnode given to it by the registry and a test driver (`WKLIBU.SYS`, `src/qa/vmm_lib_drv.c`) named for it. Port E9h showed stage 2's start, the devnode taken ("Register_Device_Driver 0") and the kit's start-up checks passing, and nothing after them in 900 s; no `Init_Complete` log line was seen (whether its handler was entered was not observed), and the screen was a blank text screen with a cursor (`docs/testing/vmm-libraries.md`, section 2.1; evidence `docs/testing/vmm-libraries/base-stops.txt`).

## On what, and how often

- QEMU 11.1.0, `-machine pc,usb=off -cpu pentium -m 64 -icount shift=2`, a fresh overlay over a read-only Windows 95 OSR2 base, `qemu-xhci` at 00:05.0; the head of the evidence file gives the hashes of the base and the drivers.
- The image of `1a76d31`: one boot, the first of its overlay, single.
- The image of design record 0020's branch, which adds library code that runs only after `Init_Complete`: stopped at the same line in three boots, each the first of a fresh overlay (300 s and 900 s with both controllers, 900 s with the xHCI alone).
- `WINWDM.386` of `dev` at `87d27ab`, before the file services: `Init_Complete` came, and the test driver was read and mapped (`docs/testing/vmm-libraries.md`, section 2.2).

So the stop came in with what `1a76d31` carries and `87d27ab` does not: the file services of record 0008 and the NT lane's work (inferred from the two images; the change that causes it is not found). On Windows 3.1 the same file services' image came up to Program Manager (`docs/testing/vmm-file-services.md`, section 4); no Windows 95 guest had been read with the file services before this (the same record, which leaves them to the combined guest round).

## Not known

Which part of what `1a76d31` carries stops it: the reading of record 0021's image does not read it; design record 0021 infers the file worker's start at `Init_Complete` through VWIN32 from the lines the image writes and those it does not, not read; whether Windows 95 retail stops the same; whether a boot with no devnode given to `WINWDM.386` stops.
