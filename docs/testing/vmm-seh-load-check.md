# The load check for structured exceptions: host tests and readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0007, section 3, and the first part of its section 4, step 1. Captured evidence is under `docs/testing/evidence/`.

## 1. Host tests

`make check` in `src` passed under WSL 2, `vmm_seh_test` with 73 checks and `vmm_pnplife_test` with 281 (260 before) among them. The check run over 724 native i386 driver files (record 0007, section 2): 154 with a store, the 154 that import a handler's name; no other.

## 2. Windows 95 OSR2

QEMU 11.1.0, machine `pc`, CPU `pentium`, 64 MB, instruction counting (`-icount shift=2`), `-device pci-testdev`; Windows 95 4.00.1111, a fresh overlay over a base that was not written for each reading. Each was taken once. The driver was installed under the file name of section 4.6 of `wdm-110-surface.md`, `wkw110.sys`; the driver is `WKSEHT.SYS`.

Read first with `WINWDM.386` of `f157618` (`e3ac1f0d...`), then again, after an independent review, with the image below; the lines below are the second readings', which gave the same as the first. The value `10` is read only in the second.

| File | SHA-256 |
|---|---|
| `WINWDM.386` at `5261dc2` | `8aa64c10c5c33390f9dc23d2b23b04650512e452f7484ce4246d8b90bb83fec7` |
| `WKSEHT.SYS` | `e554df36d34bc35685efa8a8fe5dffe00d4c462a5e158907e4d0b51348bfcd0c` |

- **Without the value:** 3 imports, 0 missing; "uses structured exceptions, a store at FS:[0] at 0000102e; not loaded, AllowExceptions is not set"; `DriverEntry` was not called. Evidence: `evidence/vmm-seh-osr2-refused.txt`.
- **With `AllowExceptions` `10`:** refused as without it. Evidence: `evidence/vmm-seh-osr2-ten.txt`.
- **With `AllowExceptions` `1`:** "allowed by AllowExceptions", and `DriverEntry` ran and returned success. FS:[0] read C90F9Eh, then the frame's own address (C100F6C0h) while the frame was on (interrupts were off), then C90F9Eh: the store reached linear address 0, the first interrupt vector, as record 0007 says of it.
- **What survives** (the same driver, in `DriverEntry`, the Plug and Play thread): FS is 30h. With the code selector 28h put in FS and interrupts on for two seconds of its clock, FS was still 28h each time it was looked at. After a wait of 20 ms it was 30h in 50 of 50. Evidence: `evidence/vmm-seh-osr2-allowed.txt`.

What it says for record 0007, section 4: an interrupt's return leaves FS as the interrupted code had it, so a segment in FS lasts between waits, and the entries have to load it again after each wait. What an interrupt's own handler sees in FS while it runs is not read, and that a VMM service leaves it alone is not read.

## 3. Not read

Windows 95's first release; any machine; a driver compiled with `__try`; a SafeSEH table on a guest (a host test alone); stage 1's loader with such an image on a guest; other VMM services and interrupts of other VxDs.
