# 0114 - The icons of the Wireless networks window and the tray icon by state

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. It is agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11) once an independent review agrees. The artwork, the program icon and the three tray icons as previewed, is approved by the maintainers. Implementation for task 6.9. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

This extends record [0036](0036-wpa-supplicant.md), section 3.7 ("Where it shows"), and keeps the start-up and shutdown rules of record [0078](0078-wpa-startup-and-shutdown.md).

## 1. What changes

`WKWPA.EXE` had no icon of its own: its window class and its icon in the notification area used the system's `IDI_APPLICATION`, and the tray icon's tip was the only sign of the state. It now carries its own icons. The tray icon shows the state, and the tip stays as it was.

Unchanged: the window, its wording, its commands to the supplicant, when it polls, the tray's add, delete and `TaskbarCreated` handling of record 0078, and the programs' import lists.

## 2. The icons and their resource numbers

`src/resources/wpaicons.py` draws the icons from pixel grids that it holds. They are this repository's own artwork, an antenna on a small radio box, and copy no other artwork. Each icon has a 32 by 32 image and a 16 by 16 image in 16 colours (4 bits a pixel, the standard VGA palette), each with a 1-bit mask. Every system from NT 3.1 and Windows 95 on reads that form. `src/wpa/prog/wkwpa.rc` binds them, and `src/installer/build_w32.py` adds them to `WKWPA.EXE` with Open Watcom's `wrc`, as `build_gui.py` does for `gui.rc`.

| Resource | File | Shows |
|---|---|---|
| 1 | `wkwpa.ico` | the program: blue waves and a padlock; the first icon of the file, so the shortcut of the NSIS installer and the Program Manager item of the NT 3.x wizard (icon index 0) take it |
| 2 | `wpaoff.ico` | tray, `WKUI_TRAY_OFF`: no waves and a red cross |
| 3 | `wpabusy.ico` | tray, `WKUI_TRAY_BUSY`: two olive waves |
| 4 | `wpaon.ico` | tray, `WKUI_TRAY_ON`: three green waves |

A tray icon's number is `ICON_TRAY` (2) plus its `WKUI_TRAY_` value (`src/wpa/prog/wkwpaui.h`).

## 3. The state shown

`WkUiTrayIcon` (`src/wpa/prog/wkwpaui.c`) maps the state that `WkUiParseStatus` reads from `STATUS`:

| State | Icon |
|---|---|
| `WKUI_STATE_CONNECTED` (`COMPLETED`) | ON |
| `WKUI_STATE_SCANNING`, `WKUI_STATE_CONNECTING` | BUSY |
| `WKUI_STATE_NOT_CONNECTED`, `WKUI_STATE_UNKNOWN`, any other value | OFF |

`SetState` sets the state line, the tip and the icon together. Each existing call of it now also names the icon. `ReadStatus` names the mapped icon. The failures of `Send` (the supplicant could not be started, the service is not running or cannot be reached, access denied) name OFF. "No adapter" shows OFF because its `STATUS` is not `COMPLETED`. Before the first `STATUS` the icon is OFF. No icon shows signal strength: `STATUS` carries none, and `SIGNAL_POLL` is not among the commands the service forwards (`WkUiCommandAllowed`).

## 4. Loading and the fallback

On the systems with a tray (Windows 95, 98, Me, NT 4.0, 2000 and later), `TrayStart` loads the three tray icons once. It uses `LoadImageA` at 16 by 16 with `LR_SHARED`, so the system owns the handles and nothing needs destroying at exit. `LoadImageA` is found with `GetProcAddress`, so no system is asked for it when the program loads and the import list stays as it is. NT 3.1 to 3.51 never start the tray. Where `LoadImageA` is absent or fails, `LoadIconA` loads the resource. Where that fails too, the icon is the system's `IDI_APPLICATION`, as before. The window class takes resource 1 with `LoadIconA`, falling back to `IDI_APPLICATION`.

## 5. Shell recovery

A state set before the tray exists is kept: the add that follows record 0078's retries shows the newest icon and tip. When `NIM_MODIFY` fails, `SetState` marks the tray stale and leaves the newest icon and tip in the tray data. The next timer tick (`TrayRetry`) tries `NIM_MODIFY` again while an entry may exist. If that fails, the entry is taken as gone and `NIM_ADD` adds it again. If both fail, the tray is not shown (`HasTray` 0) and the next tick tries both again. A modify or add that succeeds clears the mark. Before the fallback add, the tip is copied again from the state line. A state set during the failed modify then reaches the add with its icon and its tip.

`SetState`'s own `NIM_MODIFY` runs under the guard that record 0078 gives an add (`AddingTray`). It clears the mark before the call and sets it only when the call fails. A state set while any shell call is in progress, the add, the retry or this modify, sends nothing then. It marks the tray stale, and a mark set that way stays after the outer call returns. The next tick then modifies with the newest state. The end of each guarded call (`TrayFinish`) completes a shutdown that began during the call: the entry is deleted and the window destroyed. A `TaskbarCreated` that arrived during the call posts the retry, as record 0078 does for an add.

Known and out of scope: record 0078's open item, the duplicate `NIM_ADD` after a `TaskbarCreated` that arrives once the shell has accepted the icon, stays as that record leaves it. This record does not change it. The guards of record 0078 still apply: no call to the shell while an add is in progress or after shutdown has begun, and the delete at shutdown runs once whenever an entry may exist.

## 6. Verification

Host, in `make check`:

- `src/resources/wpaicons.py selftest`: the tracked `.ico` files are the bytes the grids give, and the directory, `BITMAPINFOHEADER`, palette, strides, mask and padding are checked. Damaged copies are refused, and `wkwpa.rc`'s numbers must match the script's.
- `src/qa/wpaprog_test.c`: `WkUiTrayIcon` for every state, and through `WkUiParseStatus` replies.
- `src/qa/wpaprog_client_test.c`, over the sliced client code:
  - the icon at the add, at each modify and for out-of-range values;
  - a state set before the tray or the shell exists;
  - `LR_SHARED`, and the `LoadIconA` and `IDI_APPLICATION` fallbacks;
  - recovery after a failed modify, with the entry kept, with the entry gone, and with both calls failing;
  - shutdown with a stale entry.
- `src/qa/wpaprog_alter.py`: altered copies of the mapping, the loading and the recovery, each caught.

Build: the `w32` group binds the icons into `WKWPA.EXE`, which then carries icon groups 1 to 4, each with a 32 by 32 and a 16 by 16 image of 4 bits. `scripts/check-imports.py` finds its imports unchanged.

Guest readings, owed (task 6.9-R):

- Windows 95, 98 SE, NT 4.0 and 2000: the program icon on the window and the shortcut, and the tray icon at each state: no adapter or not connected, looking or connecting, and connected. Also a restart of Explorer.
- NT 3.51: the program icon on the Program Manager item and on the minimized window.

## 7. Open items

The guest readings of section 6 (task 6.9-R).
