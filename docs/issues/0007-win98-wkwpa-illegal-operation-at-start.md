# 0007 - Windows 98 SE: WKWPA.EXE "illegal operation" at the first start after install

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, mitigated. One fault dialog in the first emulator run that saw it; not reproduced in 8 later starts of the same kind of kit, 29 starts of a traced build on 98 SE and 12 on Me and 95; the fixed kit then ran 8 boots each on 98 SE, Me and 95 OSR2 with no dialog and the icon present ([readings](../testing/wpa-programs.md)). The fault address was not captured, so the cause is not confirmed. Design record [0078](../design/0078-wpa-startup-and-shutdown.md) removes the start-up and shutdown hazards that can fault in that window; removed with networking in v1.4 (record 0172).

## On what

Windows 98 SE in QEMU (`-cpu pentium`, 64 MB, no network adapter), an overlay of the base `w98se-nonusb.qcow2` (SHA-256 `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9`). The desktop kit's `SETUP.EXE` with every component ticked, WPA and WPA2 included, then Finish with its default "Reboot now". No adapter is bound and no protocol door is installed, so the supplicant finds neither `\\.\WKNWPA.VXD` nor `\\.\WDMKIT` (Win32 error 2) and reports no adapter.

The kit of the run that saw it (job `wwshots-w98-f3`) was built from the working tree of the installer screenshot lane before the commit that holds the installer as it now stands (`f3773f91`); its files were not kept. The sources of `WKWPA.EXE`, its run time and the supplicant's library are the same in that tree and in `f3773f91`.

## What was observed

`WKWPA.EXE` is started on Windows 95, 98 and Me by the `RunServices` value that the WPA setup writes, `"...\NDIS\WKWPA.EXE" /background`, before the logon and before Explorer. After Setup's reboot the desktop came up with the dialog "Wkwpa: This program has performed an illegal operation and will be shut down." and a "Wkwpa" button on the taskbar. The notification area held no icon of `WKWPA.EXE`, so the fault came before its first icon was added or after its shutdown removed it. The Details button was not pressed and the guest was not kept.

## Where it was looked for again

- The same kit as `f3773f91` builds it (`SETUP.EXE` SHA-256 `107bbea98c010a927958f41ca5e241dcb70c739fe54fe5ede557e23e240f0902`, `WKWPA.EXE` `936959cbd3116b8ecc9481bfed81faba21d1885c1c327bf9aba6498541652790`): jobs `wkwpa98-w98-crash1` (Setup's reboot, then a start by hand), `wkwpa98-w98-repro1` and `wkwpa98-w98-repro2` (Setup's reboot and two restarts each) and the screenshot lane's `wwshots-w98-g1`: 8 starts at boot, no fault dialog, the icon present each time.
- A traced build of the same `wkwpa.c`, not tracked (a trace file written by every thread, through the supplicant's own trace calls, and an unhandled-exception filter writing the fault's code, address, registers and stack), copied over the installed `WKWPA.EXE`: jobs `wkwpa98-w98-diag2` and `wkwpa98-w98-diag2r` (6 starts each), `wkwpa98-w98-diag5` (Setup's reboot and six restarts, 7 starts) and `wkwpa98-w98-diag5r` (4 starts) on 98 SE; `wkwpa98-me-diag3` (6 starts) on Me. No exception was recorded. The traces show the order the fix rests on: `WkHostStart` takes 0.4 to 1.5 s (the CryptoAPI probe, the supplicant's start and the two door opens); `TrayStart`'s first add fails because the taskbar does not exist yet; `TaskbarCreated` arrives 0.4 to 1 s later and the add succeeds; in one start on 98 SE the add failed for 9 s before it succeeded. At a restart `WM_ENDSESSION` ran `Shutdown`, the supplicant's thread and the renewal thread ended, and the window was destroyed, every time.
- The image holds no instruction above the i386 set (`installer/check_i386.py`), so this is not the `CMOV` fault that `WKWPASVC.EXE` had on a Pentium guest ([readings](../testing/ndis-lan-readings.md)); every function it imports statically is exported by Windows 95, 98 and Me's own DLLs.

## Candidates the review found

None is confirmed as the cause. Each could fault in a `RunServices` start or its shutdown, and each is removed by record 0078:

- The supplicant's event loop (`eloop_win.c`, wpa_supplicant 2.12, whose `eloop_win.c` is the same as 2.11's) registers a console control handler declared without `WINAPI`, so a call to it unbalances the caller's stack, and it stays registered after the loop's event is closed. Both are hazards, not shown causes: a fault needs a console control event to be delivered, and the traces show the early tray add simply failing until the taskbar exists.
- `Shell_NotifyIconA` and `shell32.dll` were used before the taskbar existed, and a `TaskbarCreated` broadcast that arrived while an add was in progress started a second, nested add.
- Four functions compiled by Open Watcom without stack probes took 5.7 KB to 16.6 KB of stack in one step (`WkUiParseScan`, `WkUiParseSaved`, `WkUiParseStatus`, `WkHostCommand`).

## How xHCI98 handled the like

xHCI98's tray program (`XHCITR.EXE`, its design record 25) starts at logon from `HKLM\Software\Microsoft\Windows\CurrentVersion\Run`, not before the logon, and re-adds its icon through one function that both its start and the `TaskbarCreated` broadcast call. It is built with MSVC, whose `__chkstk` probes every frame of a page or more; its lessons record a page-sized local that the probe exposed and that was replaced by a small one. It registers no console control handler.

## Next step if it recurs

Press Details before closing the dialog and keep its text (module, address, registers, stack), or run the traced build described above, so the fault can be placed.

## Follow-up, not fixed

If `TaskbarCreated` arrives after an add the shell already accepted, the retry's `NIM_ADD` is a duplicate and likely fails, so `HasTray` stays 0 while the icon is visible: the tooltip stops updating, a hidden window on 95, 98 and Me stops polling, and the add is retried every tick (`src/wpa/prog/wkwpa.c`, `TrayRetry`, around lines 683 and 712). Low, and it was there before this record. Suggested fix: try `NIM_MODIFY` when `NIM_ADD` fails while `TrayMayExist` is set. Not fixed in this release.
