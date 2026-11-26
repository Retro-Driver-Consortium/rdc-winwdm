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

## 4. The compiler's handlers (record 0007, sections 4.1 and 4a)

Built with MSVC 6.0 by `src/installer/build_msvc.py` on the Windows build host, groups `nt`, `class`, `host`, `tests` and `selftest`, from the source of the commit that last changed this section:

| File | SHA-256 |
|---|---|
| `WDMHOST.SYS` | `3493a73365614f4e56cbfd709936849f195067b3b6c1d58c622ef6b127da10dc` |
| `WKSEHC.SYS` | `7b6da906521bac55587598a18ce2cb0dfa43404ac4ae6b4ba3e5698c9c2ae98f` |
| `WKSEHF.SYS` | `35d47340ad9f38a2cb1307025290f46c620985168563535916313ebc85619505` |
| `sehcrt.exe` | `cbcaa3ec0f4d4503a59c90c08d743881d776264ddfa37d17e11caf6086bebdf8` |
| `sehw32.exe` | `145f389e6e53f347372313f05d8a77a12608ed9ed8e8b4cfd73150b7ea621de5` |

- **`sehw32`, on the build host** (a Win32 console program, group `selftest`; host-only, not a guest reading): `sehcrt.exe`, with the compiler's own handlers, "11 checks, 0 failed"; `sehw32.exe`, with `kernel/wkseh.c`'s and `kernel/wkseh.asm`'s and no C library, "13 checks, 0 failed", the two more being that kernel32 exports `RtlUnwind` and that a `__try` routine's registration names this `_except_handler3`. The eleven orders printed are the same in both: `tfhe` (a raise taken), `tfh` (a fault taken), `fc` (continue execution), `ioFh` (inner level searches on, its `__finally` runs abnormally, outer taken), `cfFh` (a callee's `__finally` by the global unwind), `tn` (a `__finally` on the normal path), `tF` (a `return` out of a `__try`), `fnoFh` (a raise inside a filter: the filter asked again with `EXCEPTION_NESTED_CALL`), `a1abh` (a raise inside a `__finally` run by an unwind, taken outside: the routine's outer `__finally` is not run, under the compiler's handlers as under these), `a1ij2h` (an exception taken inside such a `__finally`: the unwind goes on), and the record and context `GetExceptionInformation` gives. The system's dispatcher and `RtlUnwind` are those of the build host's Windows.
- **Host tests** (in `make check`, which passed under WSL 2): `wkseh_test` 36 checks, 0 failures, over registrations and scope tables made in the test with `wkseh.asm`'s part stubbed; nine altered copies of `kernel/wkseh.c` (no global unwind; the local unwind to -1 at an execute; the level not set to the enclosing one; zero taken for continue; termination handlers called for `__except` levels; a level left after its handler runs; the collided answer naming the routine; an exit unwind not recognised; the routine's EBP off by four), each built with the test: all nine fail it. `hpure_test` 80 checks, 0 failures, seven of them over `WhSehImageImports` (`src/host/hpure.h`), which decides per image: `_except_handler3` with its helpers in one descriptor, in a descriptor of its own before a second one of `NTOSKRNL.EXE`, in one after the helpers' whose lookup table is in `FirstThunk` alone, the module's name in mixed case after a `hal.dll` descriptor, an `_except_handler2` image, an image importing by ordinal beside a `hal.dll` descriptor naming `_except_handler3`, and an image with no imports: four altered copies (stopping at the first descriptor of another module, the module's name compared in its case, `OriginalFirstThunk` alone read, ordinals taken as names) each fail it.
- **Imports:** `check-imports.py` holds `WDMHOST.SYS` to `scripts/imports/wdmhost.sys.allow`, `ntoskrnl.exe!RtlUnwind` added: 97 imports, passed. `WKSEHF.SYS` imports `_except_handler3`, `_local_unwind2` and `_abnormal_termination` from `ntoskrnl.exe`, as the drivers of record 0007, section 1, do (`check-imports.py --report`). `host_resolve.py` over a list of the ten names of record 0007, section 2: none missing on NT 3.1, 3.5, 3.51 and 4.0; over a list naming `_except_handler2` and not `_except_handler3`: `_global_unwind2` and `_abnormal_termination` missing on NT 3.1, as before.
- **Guest readings, NT 3.1 and NT 4.0 in QEMU** (single each; a fresh overlay of the installed systems, `-device pci-testdev`, to which `HOSTCTL install` bound `WKSEHF.SYS`; `WDMHOST.SYS`, `WKSEHF.SYS` above, `HOSTCTL.EXE` `f39e67cc6d067bb7f3e7931e35906b2ebb087c9be4dfd46bb12c578836e8b7ac` of the tree before this work): NT 3.1, "WKSEHF: 13 checks, 0 failed": every case of the list above but the continue case in kernel mode, a raise at DISPATCH_LEVEL taken there, and faults (a write to address 0) in a routine's body, in a callee and inside a handler, taken; the continue case is noted, not counted: NT 3.1 has no `RtlRaiseException` and the host's raises through `ExRaiseStatus`, which is not continuable, so the filter that asked to continue was asked again for `STATUS_NONCONTINUABLE_EXCEPTION` (the order `ffN`), as a kernel's dispatcher does. That reading took the host's own `_global_unwind2` and `_abnormal_termination`, which NT 3.1 lacks. Evidence: `evidence/seh-nt31-handlers.txt`. NT 4.0, "WKSEHF: 14 checks, 0 failed": the same, the continue case included (`fc`), NT 4.0's `RtlRaiseException` raising continuably; the kernel's own `_local_unwind2` and `_abnormal_termination` not used for this image, the host's set bound in their place. Evidence: `evidence/seh-nt40-handlers.txt` (each the guest's debug console; nothing changed).
- **Not kept:** an earlier test driver's fault at DISPATCH_LEVEL stopped NT 4.0 with 0Ah, `IRQL_NOT_LESS_OR_EQUAL`, as NT does for a page fault at that level: no exception is raised there, so the case was taken out of `WKSEHF.SYS`.

## 5. The segment (record 0007, section 4, step 2)

Built with MSVC 6.0, NASM and JWlink by `build_msvc.py`, group `vmm`, from the source of the commit that adds this section: the test image `kitload/WINWDM.386`, SHA-256 `8dd5bf5089dd01fa7c472803faba7c348af008b822880ac2e76e03a10d47cbc8` (`LOADTEST.EXE` `817719ec7c65d68bf4236300d10dcbc6daf2aac462eff4e6b6532b8da64a8af2` and `WKLOADT.SYS` `470aa1d6b674d2e89166353694f1d2ea9c11051e65994f6d25a2a1c8b62dc488` of the same tree). `check-imports.py` holds `WINWDM.386`, the `W1xx.386` targets and the `fsdiag` and `kitload` images to their lists with `_Allocate_GDT_Selector` (10076h) and `_Free_GDT_Selector` (10077h) added: 69 services each, passed. `vmm_seh_test` (in `make check`) takes the descriptor's two doublewords as `kernel/vxd_seh.h` packs them apart again for five bases that tell every field of the address apart: the base back whole, the limit FFFh, the access byte 92h, D/B set and G, L and AVL clear (25 checks among its own).

- **Windows 95 OSR2 in QEMU** (single; the machine of section 2, a fresh overlay of base `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`; the image installed as `WINWDM.386`, `LOADTEST.EXE WKLOADT.SYS run` from `RunServices`): "WINWDM: structured exceptions: selector e0, base c13fa000, limit fff, access 4092, head ffffffff": the selector made, the processor's limit (LSL) 4 KB less 1, its access bits (LAR) 92h, present, ring 0, data read and write, with 40h, 32-bit, above them, and the doubleword read through it the chain's end, as written. Stage 2 then started, and `WKLOADT.SYS` was loaded, run and unloaded as before. The selector is loaded into GS for this read-back alone, GS put back after it; it is put in FS nowhere in this step. Evidence: `evidence/vmm-seh-osr2-segment.txt` (debug console).

## 6. Not read

Windows 95's first release; any machine; a driver compiled with `__try`; a SafeSEH table on a guest (a host test alone); stage 1's loader with such an image on a guest; VMM services other than the six of section 3; a handler of another VxD's while an interrupt is taken with another selector in FS.
