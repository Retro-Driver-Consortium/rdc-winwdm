# 0013 - Windows 98 First Edition, SE and Me: after Uninstall the next start halts over a missing `WKN51.VXD`

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3 and host-tested. Read on QEMU with test kit 15 (guest jobs `wkn51uninst-98se-pci-k15-rq` and `wkn51uninst-me-pci-k15-rq`, single readings): route B setup and removal on Windows 98 Second Edition and Me with a PCI adapter, the boot after Uninstall and the read-back of the `WKN51` key and file checked (PASS overall on both). The 98 SE USB reading and First Edition are not read. Found in QEMU on Windows 98 SE with a v1.3 test kit; Me and First Edition run the same code (Me: single reading, an older Setup, its key not read back; First Edition not read); removed with networking in v1.4 (record 0172).

## On what

QEMU, Windows 98 Second Edition, PCI network adapter, a v1.3 test kit installed with `SETUP.EXE /S /NDIS /WDM=1.20` and route B adopted; the adapter released with `HOSTCTL ndis6 release`, then the kit removed with `UNINST.EXE /S`.

## What was observed

Uninstall exited 0. At the next start the VMM stopped at a text-mode prompt, "Cannot find a device file that may be needed to run Windows", naming `C:\WINDOWS\SYSTEM\WKN51\WKN51.VXD`, and waited for a key. `HKLM\System\CurrentControlSet\Services\VxD\WKN51` still held `StaticVxD` and the three loader settings Setup writes (`FullLookupProbe`, `LoaderTrace`, `FullLookupApply`); the file was gone, and `SYSTEM.INI` named nothing of `WKN51`.

## Cause

- The uninstall section decided whether the registration was the kit's, kept the answer in `$6` (1, remove it), then removed the route B installer DLLs (`RemoveNdis6NetDi`) and `WKN6R.SYS`, and only then tested `$6` to remove the registration before deleting the files.
- `RemoveNdis6NetDi` reads each DLL's receipt with `Ndis620ReadValue`, whose query returns the value's byte count in `$6`. The receipt `Ndis6A32` is a path of 71 bytes with its NUL, so `$6` was 71 when it was tested: the registration was skipped and the files deleted. The VMM loads every `StaticVxD` under `VxD`, so it halted over the missing file. First Edition, whose `WKN51` folder holds `WKN50F.SYS`, runs the same uninstall section and could be left the same way: `RemoveNdis6NetDi` reads its receipts there too.
- The same section also took a failed read of `StaticVxD` for a missing one and deleted the files, and Setup's rollback (`NdisCleanup`) did the same. Design record 0031 requires the registration to go before the files it names; design record 0044 records the same kind of lost uninstall bookkeeping on Windows 2000, where a receipt read after its removal left `WKN51K.SYS` behind.

## Fix

- `src/installer/desktop.nsi`: two macros used by Uninstall and by Setup's rollback. `Ndis51VxdOwned` reads `StaticVxD` with the status-returning reader and answers by the branch it takes, never by a register: the kit's path or a missing value (status 2) goes on; another path, type or length keeps the files; a failed read keeps the files, the registration and the installation record. `UnregisterNdis51Vxd` removes the loader settings and `StaticVxD`, the key if it is empty, then reads `StaticVxD` back and goes on only when it is missing. Both run before any file of the folder is touched; any failure keeps the record, so that Uninstall can be run again, and Uninstall says so in its own message (wording approved by the maintainers): "The NDIS 5.1 boot registration (WKN51) could not be read or removed. Nothing was deleted from WKN51 and the installation record was kept. Restart Windows, then remove the kit again." The receipt `Ndis51Vxd` is read with the same reader, a failed read keeping the record.
- Host tests. `src/qa/ndis_package.py`: the order (the registration removed before the DLLs and the files, in Uninstall and in the rollback), the two macros' exact form, and a check that no register set in these two paths is tested after a macro or function call that may overwrite it; altered copies that put the decision back in `$6`, unregister after the files, skip the read-back, or take an unreadable value as missing are rejected. `src/qa/setup_desktop_policy_test.py`: twenty-one runs of the real uninstall section on 98 First Edition, SE and Me (the kit's registration, none, a foreign one, one of another type, an undeletable `StaticVxD`, an unreadable `StaticVxD`, an unreadable receipt), with a reader that leaves its byte count in `$6` as the production one does; each failure keeps the file, `StaticVxD` and the record, and a second run, with the fault gone, finishes. With the decision put back in `$6` the first case fails as the guest did.
