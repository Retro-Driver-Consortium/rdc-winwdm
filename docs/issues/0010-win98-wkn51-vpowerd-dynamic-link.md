# 0010 - Windows 98 SE and Me: "Invalid dynamic VxD link" from WKN51 at boot where VPOWERD is not loaded

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3, host-tested, and read in QEMU on Windows 98 SE with VPOWERD absent and on 98 SE and Me with VPOWERD loaded; VPOWERD absent on Me was not reachable ([readings](../testing/wkn51-vpowerd-readings.md)). Field report against rdc-winwdm 1.2; the cause is confirmed from the shipped image. The fix ships only in v1.3, with no update of 1.2 (maintainers: "Only in v1.3"); removed with networking in v1.4 (record 0172).

## On what

A field report: a Czech-language Windows of the 98 family, probably 98 Second Edition or Me (the report did not say which), with rdc-winwdm 1.2 installed and its NDIS 5.1 component (`WKN51`) chosen. The machine's power management was not described.

## What was observed

At boot, after the install's restart, Windows stopped with a text-mode message reporting an invalid dynamic VxD link from `WKN51(01) + 000001E5` to device `0026`, service `C`, and asked whether to continue, saying the Windows configuration was bad.

## Cause

- `WKN51.VXD` of rdc-winwdm 1.2 (taken from `releases/rdc-winwdm-1.2/DESKTOP/SETUP.EXE`, SHA-256 `b395b9fd6a4a96dce6ad61c37aa7248b213d11c4ac49e4ab86e25ff05c8094e7`) is an LE image whose object 1 holds, at offset `1E3h`, an `int 20h` whose link dword at `1E5h` is `0026000Ch`. The VMM names the dword's address in this message. Device `26h` is `VPOWERD` and service `0Ch` is `_VPOWERD_W32_Get_System_Power_Status` (the Windows 95 DDK's and the Windows 98 DDK's `VPOWERD.H`, whose service tables both list it at that place). It is the thunk `_WkN51GetPowerStatus` of `src/kernel/wkw120vxd.asm`; the thunk before it, at `1D1h`, links `0026000Ah`, `_VPOWERD_Register_Power_Handler`.
- At `Device_Init`, once the NDIS 5.1 library is loaded, `WKN51.VXD` asked VPOWERD for the power status (to give the library the state of the AC line) and then registered a power handler, both unconditionally, wherever the library exports `WkN51PowerSource` (the libraries of 98 SE and Me; the First Edition library does not). The status call runs first, so it is the link the message names.
- The VMM resolves an `int 20h` link when it first runs it. Where the device is not loaded, or its service table does not reach the service, the link is invalid and the VMM stops with this message. VPOWERD is loaded only where Windows set up power management (an APM BIOS that Setup detected and enabled, or ACPI); a system with no power management has no VPOWERD. The service is in VPOWERD's table on every system of the family, so the missing device, not a missing service, is the likely state of the reported machine.
- `WKW120.VXD` already checked VPOWERD before registering its own power handler (the descriptor, its name, its initialisation and the service's place in the table); that check was built only into `WKW120.VXD`, not into `WKN51.VXD`.

## Fix

- One check, `WkW120VpowerdService(service)` in `src/kernel/wkw120vxd.asm`, now built into both VxDs: `Get_DDB` of device `26h`, the descriptor's name `VPOWERD` (APM shares the device ID), `DDB_DEVICE_INIT_DONE` in its flags, `DDB_Service_Table_Size` above the service's number and a non-null entry at its place (`VxD_Desc_Block`, the Windows 98 DDK's `VMM.H`). `WKW120.VXD`'s check is the same test for service `0Ah`, unchanged in what it does.
- `WKN51.VXD` calls neither VPOWERD service unless the check passes for both `0Ah` and `0Ch`. Where it does not pass at `Device_Init` (VPOWERD absent, or not yet initialised), it is asked once more at `Init_Complete`, which the control procedure now passes to it, as `WKW120.VXD` retries its own registration; where it still does not pass, the VxD writes one line to the debug port (`WKN51: VPOWERD power services unavailable, no AC line reports for: ` and the library's name) and goes on. The NDIS 5.1 library is published as before; it is given no AC-line reports and keeps its starting state, on AC power (`src/ndis/wkn51.c`, `currentAc`).
- Host tests (`src/qa/wkn51vxd_test.c`, `src/qa/vpowerd_check_test.py`, and the control structure check of `src/qa/wkn51vxd_alter.py`, which now expects the `Init_Complete` retry): with no VPOWERD and with a VPOWERD that lacks either service, neither service is called at `Device_Init` or at the `Init_Complete` retry, the library is still published and the line is written once; a VPOWERD initialised after `WKN51.VXD` is registered at `Init_Complete`; a registration VPOWERD refuses is logged and not tried again; with both services present the status and the callback are as before. On the parent commit 21 of these checks fail. The assembly check itself is run by `src/qa/vpowerd_check_test.py`: cut out of `wkw120vxd.asm`, its `int 20h` replaced by a call into a fake `Get_DDB`, it is assembled for i386 and run against synthetic descriptors (none, APM's, one of another name, not initialised, a count equal to the service, a null table or slot, both services present), its registers and stack checked, and nine altered copies of it are rejected. Its built form in `WKN51.VXD` was also read by disassembly.

## Every static VxD link of the 98-family and Windows 95 images

Each `int 20h` link dword of the images built from this branch (`WINWDM.386` and the `W1xx.386` targets, `WKW120.VXD`, `WKN51.VXD`, `WKNWPA.VXD`, and the PE images these systems load: `WKNDIS95.SYS`, `WKN50F.SYS`, `WKN51L.SYS`, `WKN51M.SYS`, `WKN51R.SYS`, the `W120` folder's images, `WIN95\PORTCLS.SYS`, `WIN95\KS.SYS`, `RDCCNG.SYS`) was listed by reading their code objects and sections, and each device and service compared with where it can be missing. VMM services are checked against the Windows 98 DDK's `VMM.H`; CONFIGMG's against the service counts read from each system's `CONFIGMG.VXD` (`docs/references/README.md`: 95 retail `5Bh`, OSR2 `6Dh`, 98 First Edition `7Ch`, 98 SE `7Dh`).

| Image | Device | Services | Why it is safe |
|---|---|---|---|
| `WKN51.VXD` | `VPOWERD` (26h) | 0Ah, 0Ch | Checked by `WkW120VpowerdService` before either is called (this fix) |
| `WKN51.VXD` | `VXDLDR` (27h) | 07h, 0Bh, 0Ch, 0Dh, 0Eh, 11h | Part of the VMM on 98 and Me; every service is in its table on 98 First Edition and later, the only systems `WKN51.VXD` is installed on |
| `WKN51.VXD` | `CONFIGMG` (33h) | 02h to 05h, 36h, 3Eh | All below 95 retail's count `5Bh` |
| `WKN51.VXD` | VMM | 4Fh, 51h, 61h, 90h, B7h, 111h, 11Ch, 146h, 148h, 149h, 14Fh, 151h, 152h, 155h | Within the Windows 95 (`WIN40SERVICES`) table |
| `WKW120.VXD` | `VPOWERD` (26h) | 0Ah | Checked by `_WkW600PowerAvailable`, now the same shared check |
| `WKW120.VXD` | `CONFIGMG` (33h) | 7Ch | Checked by `_WkW600EjectAvailable` (98 First Edition's count is `7Ch`) |
| `WKW120.VXD` | `VXDLDR` (27h) | 05h, 07h, 08h, 0Ah to 0Eh, 11h | As for `WKN51.VXD` |
| `WKW120.VXD` | `V86MMGR` (06h) | 0Ah, 0Bh | A VMM component on every system of the family, its table holding both (Windows 95 DDK `V86MMGR.INC`) |
| `WKW120.VXD` | VMM | up to 199h (`Load_FS_Service`) | 199h is an OPK-3 (OSR2) service in the 98 DDK's `VMM.H`; `WKW120.VXD` is installed only on 98 First Edition and later |
| `WINWDM.386`, `W1xx.386` | `CONFIGMG` (33h) | 00h to 4Eh | Below 95 retail's count `5Bh` |
| `WINWDM.386`, `W1xx.386` | `CONFIGMG` (33h) | 7Ah | Checked by `WkVxdHasService` (`src/kernel/vxd_cm95.c`, record 0057) |
| `WINWDM.386`, `W1xx.386` | `VWIN32` (2Ah) | 13h | Checked by `WkVxdHasService` before the call (`src/kernel/vxd_plat.c`, record 0021) |
| `WINWDM.386`, `W1xx.386` | `MMDEVLDR` (44Ah) | 00h | Checked by `WkVxdHasService` before the call (`src/kernel/vxd_pnp.c`, record 0049) |
| `WINWDM.386`, `W1xx.386` | `IFSMgr` (40h) | 32h, 40h, 42h | A VMM component on Windows 95, its table holding all three (Windows 95 DDK `IFSMGR.INC`) |
| `WINWDM.386`, `W1xx.386` | `VPICD` (03h), `VTD` (05h) | VPICD 01h, 04h, 08h, 09h, 11h; VTD 02h, 07h | VMM components on Windows 95, each table holding them (Windows 95 DDK `VPICD.INC`, `VTD.INC`) |
| `WINWDM.386`, `W1xx.386` | VMM | up to 15Dh | Within the Windows 95 (`WIN40SERVICES`) table |
| `WKNWPA.VXD` | `NDIS` (28h) | 16h, 17h, 18h, 19h, 1Ah, 1Ch, 1Dh, 1Eh, 20h, 23h, 29h, 2Bh, 2Ch, 2Dh, 30h, 52h, 53h | Loaded by `NDIS.VXD` itself, as a protocol of the system's NDIS, on 98 and Me only; the Windows 95 DDK's `NDIS.INC` already places all of them |
| `WKNWPA.VXD` | VMM | 0Eh, 25h, 26h, 27h, 3Ch, 3Eh, 4Fh, 51h, 131h | Within the Windows 95 (`WIN40SERVICES`) table |
| `WKNDIS95.SYS` | `CONFIGMG` (33h) | 02h to 05h, 07h | Below 95 retail's count `5Bh` |
| `WKNDIS95.SYS` | VMM | 00h, 146h | Within the Windows 95 (`WIN40SERVICES`) table |

No other image holds a link to a device other than the VMM. `WKN51.VXD`'s VPOWERD calls were the only links to a device that a supported system may lack with no check before them.

## Readings

The readings are in [wkn51-vpowerd-readings.md](../testing/wkn51-vpowerd-readings.md): QEMU, single readings, `WKN51.VXD` of `8b317af9` in a test kit and rdc-winwdm 1.2's image as the control. The reporter's machine has an ACPI 1.0 BIOS, probably with ACPI not enabled in Windows 98 and no usable APM; the configurations read:

| Configuration | VPOWERD (boot log) | rdc-winwdm 1.2 | With the fix |
|---|---|---|---|
| (a) 98 SE: BIOS with ACPI tables, ACPI not enabled in Windows (no ACPI line in the boot log), APM device node deleted (the base has no `StaticVxD` value to delete): the reporter's case | absent (the fix's start: boot log; the 1.2 start: inferred from it) | stops at the boot message "Invalid VxD dynamic link call from WKN51(01) + 000001E5 to device "0026", service C." | desktop, no message, PCnet 4 of 4 pings, the `unavailable` debug line once |
| (b) Me as it is: ACPI enabled (ACPI BIOS node, SCI, power button and battery nodes in the boot log) | loaded, static | `me-a12-1` (the `StaticVxD` value deleted, VPOWERD loaded by inference, no boot log) booted to the desktop; one start of the image as it is stopped at a blue screen, not examined | desktop, 4 of 4 pings, no `unavailable` line, no registration failure |
| (c) 98 SE as it is: ACPI not enabled, APM device node present although QEMU's BIOS has no APM | loaded, by that node, before `WKN51.VXD`'s `Device_Init` | boots | desktop, 4 of 4 pings, no `unavailable` line, no registration failure |

Not read: ACPI enabled on 98 SE (the base image does not enable it and no `/p j` Setup was run); VPOWERD absent on Me (it is loaded after the `StaticVxD` value is deleted, also with QEMU's ACPI turned off together with that (Windows still ran its ACPI driver), so the absent case is on 98 SE only); the AC line state reaching the library (the registration succeeding is the reading); 98 First Edition (its library does not export the power name, so the call was never made).

## How xHCI98 handled the like

xHCI98 calls no VPOWERD service: it is a WDM driver, and its power handling comes through power IRPs, so it has no static link of this kind.
