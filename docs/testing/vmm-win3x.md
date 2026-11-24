# The VMM backend on Windows 3.x

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0009 (the VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11), step by step as its code comes in. Host tests under WSL with the host's `gcc`; guest readings on QEMU, each named single where it was read once.

## 1. The device tree's interface (section 3.3)

`vxd_pnp.c`'s 18 calls of 12 CONFIGMG services go through `WK_TREE` (`src/kernel/vxd_tree.h`), which `src/kernel/vxd_cm95.c` fills with the CONFIGMG thunks. `make -k check kernel imports`: 25 host tests passed, `vmm_pnplife_test` with 292 checks and `vmm_pnp_test` with 38, as before the change; the import check found 14 images and 0 faults. Not read in a guest: Windows 95 with this image.

## 2. The settings (section 3.4)

`src/kernel/vxd_ini31.c` and its host test `src/qa/vmm_ini31_test.c`, 116 checks: Entry lines of each type into keys and values; lines that do not parse refused; the later of two lines kept; default values; sizes, exact-fit and short buffers, and enumeration in the lines' order; a write kept in memory; every allocation of a line refused in turn, with nothing of the line left and an existing value unchanged; binary values of 65 bytes; names of 255 characters taken and of 256 refused; a handle into a deleted key keeping its number until it is closed; everything freed by the reset.

## 3. The platform chosen, the settings read, VPICD 3.x (sections 3.1, 3.2 and 3.4)

`src/kernel/vxd_plat31.c`, `vxd_plat31.asm`, and in `vxd_plat.c` the platform chosen by `Get_VMM_Version` at stage 2's start, the `WkPlatReg*` functions served by the settings on the Windows 3.x platform, and `WkPlatMapFrames` refused there (question 71); in `vxd_irq.c` VPICD 3.x's descriptor and the handler's line found by the IRQ handle.

Host tests: `src/qa/vmm_plat31_test.c`, 21 checks (the platform for versions 0.00, 2.FF, 3.00, 3.0A, 3.0B, 3.FF, 4.00 and 4.0A and for a value whose high word is set; an empty section; lines read in order, a bad one refused and logged; the number of lines read bounded); `vmm_irq_test`, 42 checks with a pass on the Windows 3.x platform (the options `VPICD_Opt_Can_Share` alone, `WkVpicdHardwareThunk31`, no reference data, the line found by its handle, a handle of no line not ours, the line gone with its last interrupt). `make -k check kernel imports fsdiag`: 27 host tests and the surface script's self-test passed; the import check found 14 images and 0 faults; the six VMM images and the fsdiag image link.

Read on Windows 3.1 in QEMU 11.1.0 (TCG, `-cpu pentium`, 32 MB, IDE), once: an overlay of an installed MS-DOS and Windows 3.1 disk (SHA-256 `fbd528a8c7d89f527bb859485d2034537adf94c2aae84db0cc5256a7b907a869`, only read), `WINWDM.386` (SHA-256 `10cc49ba20ffc4ccbd38ab4d54f3ac87393b4ee55f5d38527a86d09105eaf72f`) named in `SYSTEM.INI`'s `[386Enh]`, and a `[WINWDM]` section of three Entry lines, two that parse (an `NTMPDriver` and a `Driver` value) and "not a line"; `WIN /3` typed, port E9h captured. The log (`vmm-win3x/w31-plat31-debugcon.txt`) has "WINWDM: a [WINWDM] Entry line was not taken: not a line", "WINWDM: the Windows 3.x platform, settings from [WINWDM]", "WINWDM: stage 2 started" and "WINWDM PnP: Init_Complete: 0 devnode(s) owned"; Program Manager came up (`vmm-win3x/w31-plat31.png`). So VMM 3.1's `Get_Profile_String` and `Get_Next_Profile_String` gave the section's three Entry lines at `Device_Init`. Whether the two lines taken reached the settings is not shown by this reading: no code reads them yet.

Not read: Windows 3.0, the standard 3.11 and Windows for Workgroups 3.11; Windows 95 with this image; an interrupt on Windows 3.x (no hosted driver is started there yet).
