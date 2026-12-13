# 0017 - NT 3.1: hosted function-driver storage on xHCI stops with 0x7A at the driver host's ZwLoadDriver wrapper

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3 by the amendment of design record 0086 (the driver host binds `ZwLoadDriver` and `ZwUnloadDriver` to its wrappers below WDM 6.00 on NT 3.1 to 4.0 for the KMDF loader only; every other client keeps the system's routine). The residual at the 6.00 level is open and belongs to the function drivers.

## What was observed

NT 3.1 storage on xHCI (the function drivers' USB mass storage driver `RDCUMSC.SYS`) stopped with bug check 0x7A in the rescan thread: a function driver uses the address of `ZwLoadDriver` as an anchor to find the kernel image, and with the host's wrapper bound for every client the anchor pointed into the host. After the change the readings `nt4kmdf-nt31msc-n4` and the control `nt4kmdf-nt31msc-n4c` both exit 0 with the mapped driver, no unresolved import and the mass storage start checks passing (single QEMU readings).

## Residual

At the WDM 6.00 level the anchor scan of `RDCUMSC.SYS` still meets the wrapper; the record says the fix belongs in the function drivers (rdc-usb-function-drivers). It is not read here.
