# The load check for structured exceptions: host tests and readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0007, section 3, and its section 4, step 1. Captured evidence is under `docs/testing/evidence/`.

## 1. Host tests

`make check` in `src` passed under WSL 2, `vmm_seh_test` with 73 checks and `vmm_pnplife_test` with 281 (260 before) among them. The check run over 724 native i386 driver files (record 0007, section 2): 154 with a store, the 154 that import a handler's name; no other.

## 2. Windows 95 OSR2

QEMU 11.1.0, machine `pc`, CPU `pentium`, 64 MB, instruction counting (`-icount shift=2`), `-device pci-testdev`; Windows 95 4.00.1111, a fresh overlay over a base that was not written for each reading. Each was taken once. The driver was installed under the file name of section 4.6 of `wdm-110-surface.md`, `wkw110.sys`; the driver is `WKSEHT.SYS`.

Read first with `WINWDM.386` of `f157618` (`e3ac1f0d...`), then again, after an independent review, with the image below; the lines below are the second readings', which gave the same as the first. The value `10` is read only in the second.

| File | SHA-256 |
|---|---|
| `WINWDM.386` at `5261dc2` | `8aa64c10c5c33390f9dc23d2b23b04650512e452f7484ce4246d8b90bb83fec7` |
| `WKSEHT.SYS` | `e554df36d34bc35685efa8a8fe5dffe00d4c462a5e158907e4d0b51348bfcd0c` |

The counters and the lines that report them are built only by `make fsdiag` in `src` (the option `WK_FS_COUNT`, objects and image under `build/fsdiag`); `build/WINWDM.386` and the `W1xx.386` targets carry none of it. Built under WSL 2 with the toolchain of `vmm-stage-2.md`, the image of `make fsdiag` has the SHA-256 of the interrupt reading's image below (`0684d8d3...`, same bytes), and `build/WINWDM.386` is 876 bytes smaller (163,825 against 164,701) and does not hold the string "FS at the VMM", which the other holds once. Host-only; not visible in a guest.

- **Without the value:** 3 imports, 0 missing; "uses structured exceptions, a store at FS:[0] at 0000102e; not loaded, AllowExceptions is not set"; `DriverEntry` was not called. Evidence: `evidence/vmm-seh-osr2-refused.txt`.
- **With `AllowExceptions` `10`:** refused as without it. Evidence: `evidence/vmm-seh-osr2-ten.txt`.
- **With `AllowExceptions` `1`:** "allowed by AllowExceptions", and `DriverEntry` ran and returned success. FS:[0] read C90F9Eh, then the frame's own address (C100F6C0h) while the frame was on (interrupts were off), then C90F9Eh: the store reached linear address 0, the first interrupt vector, as record 0007 says of it.
- **What survives** (the same driver, in `DriverEntry`, the Plug and Play thread): FS is 30h. With the code selector 28h put in FS and interrupts on for two seconds of its clock, FS was still 28h each time it was looked at. After a wait of 20 ms it was 30h in 50 of 50. Evidence: `evidence/vmm-seh-osr2-allowed.txt`.

What it says for record 0007, section 4: an interrupt's return leaves FS as the interrupted code had it, so a segment in FS lasts between waits, and the entries have to load it again after each wait. What an interrupt's own handler sees in FS while it runs is not read, and that a VMM service leaves it alone is not read.

## 3. What FS the VMM's entries bring (record 0007, section 4, step 1)

The machine and the set-up of section 2, with a work-in-progress `WINWDM.386` of this branch that counts, at the entry of each of its four thunks the VMM calls (`event_thunk`, `timeout_thunk`, `tick_thunk`, `_WkVpicdHardwareThunk` in `src/kernel/vxd_plat.asm`), the entries and those whose FS is not DS, with the last such FS, and tells them from its pass (`tellFs` in `src/kernel/vxd_plat.c`). It keeps only the last such FS, not each one. Each reading below was taken once, on a fresh overlay.

| Reading | File | SHA-256 |
|---|---|---|
| Interrupts | `WINWDM.386` at `4d1f1d0` | `0684d8d3c66c5b555104efb1b0f7ece0216fac3c43001def9194af85d2d9351c` |
| Interrupts | `WKSEHT.SYS` at `bfe5522` | `b0efa24611dbe20bd5bc4be972c5ccc4b7ac847f3092841abd1c26372b572d11` |
| Without another selector | `WINWDM.386` at `8eb9d4d` | `2dbd2517b5883cb68b250daae0fea2df135455da46127f87e735029dd7241911` |
| Without another selector | `WKW110.SYS` (`WKW110V.SYS` of the build) | `84e183e54b0ea3bae6ab8fdd40039524c1f76951af16a683d61f8e9ac70ad20d` |

- **Interrupts** (`WKSEHT.SYS` with `AllowExceptions` `1`, and `-device edu,addr=0x6` added): after the lines of section 2, each of six services was called with 28h in FS, and FS was 28h after each call and after the call that undoes it, where there is one (`ExAllocatePool` and `ExFreePool`, `MmMapIoSpace` and `MmUnmapIoSpace`, `ZwOpenKey` and `ZwClose`, `KeSetEvent`, `KeSetTimer` and `KeCancelTimer`, `KeQuerySystemTime`); every call ran. Then the driver connected the edu device's line (IRQ 10, pin 1) with `IoConnectInterrupt` and raised it 20 times, each time with 28h in FS and interrupts on, waiting for its handler without a wait: 20 handled, 0 timed out, and its handler had 28h in FS each time. WINWDM's hardware-interrupt thunk, which VPICD calls, told "20 of 20 entries another selector, last 28". The tick told 48 of 111 entries with FS not DS and the event 49 of 101; the tick's first two lines say last 0, every other line of the two says last 28. All of those lines come between the driver's first line and the line it prints after its two seconds and its 50 waits with 28h in FS (lines 10 and 107 of the evidence); that the entries with 28h were taken in that span is inferred from that order. Evidence: `evidence/vmm-seh-osr2-fs-interrupt.txt` (debug console; line endings made CRLF, nothing else changed).
- **Without another selector** (`WKW110.SYS`, the WDM 1.10 surface's driver, which puts nothing in FS; no `edu`): the tick told 3 of 35 entries with FS not DS, last 0; the event and time-out told nothing, so none of their entries had FS not DS. The driver's checks: 52, 0 failed. This image told the hardware-interrupt thunk only when an entry had FS not DS; it told nothing for it. Evidence: `evidence/vmm-seh-osr2-fs-wkw110.txt` (as above).

What it says for record 0007, section 4: in these readings, WINWDM's hardware-interrupt, event and tick thunks were entered with FS not DS (the time-out had no entry with FS not DS in these two readings). The handler of WINWDM's that VPICD calls was entered with FS not DS at all 20 interrupts, and the hosted handler it calls had 28h, the FS of the code interrupted, at each; nothing between the thunk's entry and the hosted handler loads FS (`vxd_plat.asm`, `vxd_irq.c`). The six services read left a selector in FS as they found it. That a handler of another VxD's is entered the same way is inferred, not read: none was run. Which way record 0007 goes on from step 1 is for the maintainers; it is not decided here.

## 4. Not read

Windows 95's first release; any machine; a driver compiled with `__try`; a SafeSEH table on a guest (a host test alone); stage 1's loader with such an image on a guest; VMM services other than the six of section 3; a handler of another VxD's while an interrupt is taken with another selector in FS.
