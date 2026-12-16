# 0126 - The Wi-Fi client windows below XP: a new-shell client and a Program Manager client

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing after its findings were taken in. Questions 1000 to 1015 but 1003 are delegated, each taking its recommended option; 1003 is decided by the maintainers' answer of section 1; 1016 to 1019 are kept for questions the work raises. The wording of section 7 is a draft for the maintainers (roadmap question 566). Implementation for task 6.34. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

This extends record [0036](0036-wpa-supplicant.md), sections 3.6 and 3.7, and record [0114](0114-wpa-window-icons.md). Where record 0122 (Native Wi-Fi on every platform), section 4, names `WKWPA.EXE` as the window on NT 3.1 to 3.51, `RDCWPA3.EXE` takes that place once both are merged. The service `WKWPASVC.EXE`, the pipe `WKWPA`, the supplicant and the doors stay as they are, but for one additive change to the commands the service forwards (section 5.3).

## 1. What the maintainers decided

- **When** (the question as put: "XP-style native Wi-Fi client UI for rdc-winwdm's supplicant (network list with signal bars and locks, key prompt, advanced/preferred-networks dialog, tray balloons, system look per OS): when?"): (maintainers: "In v1.3, own lane now (Recommended)"), after they asked "Can the wifi client get a better user interface? Similar to say how XP does it? And have it native so it looks better for each OS."
- **Where** (maintainers: "This is for systems which don't have this. Which is below XP."): the new windows serve Windows 95, 98 first edition and SE, ME, NT 3.1, 3.5, 3.51 and 4.0, and 2000, the systems with no Wi-Fi network window of Windows' own. On Windows XP, XP x64 and Server 2003, Wireless Zero Configuration's own window is the user's, the supplicant hands over to it (record 0036, section 3.11), and `WKWPA.EXE` keeps the window and behaviour it has today there. No visual styles and no manifest: the native look is each system's classic look.
- **Two programs, split by shell** (maintainers: "NT4 and above probably can use one program. NT 3.51 below another?", read as a split by shell): a new-shell client for 95, 98, ME, NT 4.0 and 2000, with the notification area, the common controls' ListView with image lists, and balloons where the shell has them; and a Program Manager client for NT 3.1, 3.5 and 3.51, with no notification area, a window whose minimized icon shows the state, an owner-drawn list with the same columns and the same pictures, and plain dialogs in the 3.x look. The Program Manager client uses no ListView, even on NT 3.51 where the common controls may be present, so that one form covers the three. Both share one core and talk to the same service.

### 1.1 The title

(maintainers: the wireless client's window titles must include RDC, matching "RDC INF Converter"; the main window "RDC Wireless Networks", on every system): the main window of both programs on every system, today's window on the XP family and NT 3.x included, is titled "RDC Wireless Networks"; so are the message boxes and balloons that carry the program's name, and the notification area's tip begins with it ("RDC Wireless Networks - " and the state line, cut at the tip's 63 bytes). The dialogs named for what they do (Network key, Add a hidden network, Preferred networks, Network properties) keep their names. This is the one change to today's window on the XP family beyond the start-up of section 2. The Program Manager item and the Start menu item keep the name "Wireless networks", which the installers own.

## 2. The programs

| Program | Systems | Built from | Transport |
|---|---|---|---|
| `WKWPA.EXE` (name kept) | 95, 98 FE and SE, ME, NT 4.0, 2000: the new-shell client; XP, XP x64, Server 2003 (and NT 3.1 to 3.51, where an earlier kit left it): today's window, unchanged | `wkwpa.c` (today's window, tray, start), `wkwpanew.c` (new-shell main window), the shared parts below | the pipe on NT 4.0 and later; the supplicant in-process on 95, 98 and ME, as today |
| `RDCWPA3.EXE` (new) | NT 3.1, 3.5, 3.51 | `wkwpa3.c` (Program Manager window), the shared parts below | the pipe |

On Windows 98 SE and ME, WKWPA reaches the supplicant's protocol door through the dynamic `WKNWPA.VXD`. Its ordinal-1 device descriptor block must be in the locked object described in record 0036, section 3.3.

The Intel 4965 open join uses the association handling in record 0130. The new-shell client clears the prior failure text when the supplicant reports that a successful join cleared the failure.

Shared by both: `wkwpaui.c` (commands, parsing, wording, as today), `wkwpanet.c` (new: the window-free model of section 4), `wkwpadlg.c` (new: the dialogs of sections 3.3 to 3.5 and the main window's common code, plain USER controls only), `wkwpadraw.c` (new: the pictures of section 6, GDI only), `wkwpapipe.c` (the pipe client `pipeRequest`, moved out of `wkwpa.c` unchanged).

`WKWPA.EXE` chooses its window at start from `GetVersion`: the NT family at 5.1 or later, and NT before 4.0, run today's window (record 0036, section 3.7, with the Wireless Zero Configuration button); Windows 95, 98, ME, NT 4.0 and 2000 run the new-shell window. The choice is by the system, read at run time; today's window's code is kept, not edited but for the move of `pipeRequest` and the shared declarations.

`RDCWPA3.EXE` takes an rdc-prefixed name, as new shipped names do where feasible (`AGENTS.md`, "Names"; question 1000). It refuses to run on the 9x family (it has no in-process supplicant) and on NT 4.0 and later (where `WKWPA.EXE` serves): it says so in a message box and ends.

## 3. Layouts

All dialogs come from `.rc` templates in dialog units, in the system's dialog font, each program with its own templates (question 1004):

- `WKWPA.EXE`: `DIALOGEX` templates with `DS_SHELLFONT` and "MS Shell Dlg" 8, which Windows 95 RTM and NT 4.0 read, giving MS Sans Serif on 95, 98, ME and NT 4.0 and Tahoma ("MS Shell Dlg 2") on 2000, with no code; and `DS_3DLOOK`, since the program stays linked for subsystem 3.10 (its XP family and NT 3.x path unchanged), and a 3.10 program's dialogs get the three-dimensional look only by that style. Open Watcom's `wrc` writes `DIALOGEX` (read from its output: the version 1 and signature 0xFFFF header).
- `RDCWPA3.EXE`: `DIALOG` templates with "MS Sans Serif" 8, the 3.x dialog face; `DIALOGEX` is not used there, since NT 3.1 and 3.5 do not read it.

Every control has an access key or is reached by Tab; the default button is the action the window is for.

### 3.1 The new-shell main window (`WKWPA.EXE`, 95 to 2000)

A modeless dialog of the window class `WkWpaWindow` (so that a second start still finds it, and its icon is the class's), about 280 by 230 dialog units, title "RDC Wireless Networks" (section 1.1):

```
+-----------------------------------------------------------------+
| [Adapter: <combo of wireless adapters> ] (only when several)     |
| Connected to Home (WPA2-Personal, CCMP).                          |
| <last failure, plainly>                                            |
| <notice: no door, denied, WZC, no adapter, no random source>      |
| [Stop Wireless Zero Configuration] (only while it holds the card) |
| Choose a network, then click Connect:                             |
| +---------------------------------------------------------------+ |
| | [bars][lock] Name        | Security       | Signal | Status    | |
| | ####  #     Home         | WPA2-Personal  | Strong | Connected | |
| | ###         Cafe         | Open           | Good   |           | |
| | ##    #     Office       | WPA-Personal   | Fair   | Saved     | |
| +---------------------------------------------------------------+ |
| [Refresh]  [Add a hidden network...]  [Advanced...]  [Connect]    |
| <the renew advice>                                                |
+-----------------------------------------------------------------+
```

- The list is a ListView in report view, one row a network, columns Name (with its picture: the signal bars and, for a secured network, the lock), Security, Signal (in words) and Status (Connected, Connecting, Saved, or empty). Full-row selection where the common controls are 4.70 or later (the extended style is set and ignored by older ones). Double-click or Enter on a row is Connect. The column headers sort nothing: the order is the model's (section 4.2).
- **Connect** becomes **Disconnect** while the selected row is the connected network (`DISCONNECT`). After a Disconnect the supplicant stays disconnected, joining no network by itself, until a Connect or a restart of the service (of the program on 95, 98 and ME); the state line says "Not connected." as today. Connect is disabled for a network that cannot be joined (WPA3 only, 802.1X), the reason on the notice line, as today.
- **Wireless Zero Configuration** on 2000 (record 0036, section 3.11: the gate refuses an adapter while that service runs on any NT system): the notice and the button "Stop Wireless Zero Configuration" of today's window, shown by the `WKWPA_INFO_WZC` bit as today, with today's wording and `StopWzc`.
- The window hides to the notification area when closed, as today; the tray menu keeps "Open" and "Exit".
- The template holds a static placeholder where the list goes; at `WM_INITDIALOG` the window creates the list in the placeholder's rectangle: the ListView (`SysListView32`, `WS_EX_CLIENTEDGE`) where `COMCTL32.DLL` was loaded and its `InitCommonControls` and image-list calls were found at run time, else the owner-drawn list of section 3.2 (a 95 or NT 4.0 whose `COMCTL32.DLL` is damaged; every supported new-shell system carries one). So the template names no class a system may lack, and the rest is the same.

### 3.2 The Program Manager main window (`RDCWPA3.EXE`, NT 3.1 to 3.51)

The same dialog as 3.1, in "MS Sans Serif" 8, with the list an owner-drawn `LISTBOX` (`LBS_OWNERDRAWFIXED`, `LBS_NOTIFY`, `LBS_NOINTEGRALHEIGHT`): each item drawn as the ListView row would be, the picture at the left, the four columns at fixed dialog-unit offsets, a static header line above it naming the columns, the selection in the system's highlight colours and the focus rectangle drawn. Double-click and Enter connect. Closing the window ends the program (the service keeps the network; question 1009). Minimized, its icon is the state's (section 6.2).

### 3.3 The key prompt

Shown by Connect for a WEP, WPA or WPA2 network with no saved key:

```
The network "Home" needs a key (WPA2-Personal).
Type the key, then type it again to confirm it.
  Network key:          [**********        ]
  Confirm network key:  [**********        ]
  <the error line>
                                  [Connect]  [Cancel]
```

Both boxes are password boxes limited to 64 characters. Connect checks that the two are the same, then the key's form (`WkUiKeyKind`, `WkUiWepKey`) before anything is sent; an error keeps the dialog open, both boxes emptied, the focus on the first. The keys are wiped from the boxes and from memory as `WipeJoin` does today. The PMK is computed once (`WkUiPskHex`), as today.

### 3.4 Add a hidden network

Network name (1 to 32 bytes), Security (a list: Open; WEP; WPA-Personal or WPA2-Personal, as today's three), Network key and Confirm network key (disabled for Open), [Add] [Cancel], the labels of section 7. It saves the network with `scan_ssid 1` and connects to it as Connect does (section 4.5), as today's "Add a network by name".

### 3.5 Advanced: the preferred networks, and Properties

```
Preferred networks
Networks in range are joined in the order below.
  +----------------------------------------+   [Move up]
  | Home              automatic             |   [Move down]
  | Office            automatic             |   [Remove]
  | Lab               manual                |   [Properties...]
  +----------------------------------------+
                                   [OK]  [Cancel]
```

A plain `LISTBOX` with tab stops in both programs. Move up and Move down change the order in the dialog; Remove marks a network to remove (it disappears from the list); OK applies (section 5.2) and Cancel drops every change. Properties of one network:

```
Network name:   Home
Security:       WPA-Personal or WPA2-Personal
  [x] Connect automatically when this network is in range
  Change the key (leave empty to keep it):
  New key:          [            ]
  Confirm new key:  [            ]
                                   [OK]  [Cancel]
```

The Properties' changes are applied when Advanced's OK is clicked, with the rest (question 1007). Security is read with `GET_NETWORK <id> key_mgmt` and `GET_NETWORK <id> wep_key0` (section 5.3): `WPA-PSK` (with or without others) is "WPA-Personal or WPA2-Personal"; `NONE` with a WEP key ("*") is "WEP"; `NONE` without one is "Open"; anything else is "Other", its key boxes disabled. A new key is checked as in 3.3 for its security; for an open network the key boxes are disabled.

"Connect automatically" is wpa_supplicant's `disabled` flag, changed with `SET_NETWORK <id> disabled 0` or `1`, which sets the flag and neither connects nor disconnects (its PMKSA cache entries, none for PSK, are flushed; `wpa_supplicant_ctrl_iface_update_network`: only P2P groups are treated otherwise), so clearing it for the connected network keeps the connection and only stops the automatic joins after it. A Connect makes the chosen network automatic: `SELECT_NETWORK` enables it (section 4.5), as XP adds a network joined by hand to its preferred networks (question 1014).

## 4. The model (`wkwpanet.c`, no window, host-tested)

### 4.1 Signal

`WkNetBars(signal)`, from a scan result's signal column: a negative value is dBm: -55 or more 5 bars, -62 4, -69 3, -76 2, -83 1, else 0; a positive value is a quality on 0 to 100 that some drivers give: 1 bar per 20, rounded up, at most 5; 0 (not a number) is 0 bars. `WkNetSignalName(bars)`, in section 7's words: "Strong" (5 and 4), "Good" (3), "Fair" (2), "Weak" (1), "Very weak" (0).

### 4.2 The rows

`WkNetRows` merges `SCAN_RESULTS`, `LIST_NETWORKS` and `STATUS` into one row per scanned network (SSID and security), with its bars and lock. A row is saved when a saved network has its SSID, and keeps the first such id. Connected (COMPLETED) and Connecting (SCANNING or CONNECTING) use the best scan match by SSID and security. If STATUS gives an unsupported security, any matching SSID can carry the state. When Connecting and STATUS gives no SSID, the window uses its last requested SSID, matched by SSID as before, only until that join completed, could not be started, the adapter changed or a STATUS timed out during it; an SSID that STATUS gives without `key_mgmt` marks a row only when one scan item has it (section 13). A completed connection with no matching scan row is listed with its STATUS security and 0 bars. Order: the connected or connecting row first, then saved networks, then by bars, strongest first, then by name; a stable order, so a refresh does not reorder rows of equal rank. The selection survives a refresh by SSID and security (as today's `ReadScan`).

### 4.3 The key

`WkNetKeyCheck(security, key, confirm)`: `WKNET_KEY_OK`, `WKNET_KEY_MISMATCH`, `WKNET_KEY_BAD_PSK`, `WKNET_KEY_BAD_WEP`, `WKNET_KEY_EMPTY`, in that precedence (an empty first box is EMPTY; a mismatch before the form).

### 4.4 The order and the commands of Advanced

`WkNetSavedReply(reply, served)` accepts a `LIST_NETWORKS` reply with the list header, lets Advanced open an empty list when no adapter is served and the reply is empty or `FAIL` (with optional CR and LF), and refuses all other replies.

`WkNetParsePriority(reply)` reads `GET_NETWORK <id> priority` as a signed 32-bit decimal. An invalid reply gives priority 0; a transport failure stops the read. `WkNetSortPreferred` orders the saved networks by priority, highest first, then by id (the order the supplicant tries them within one priority is its scan's; the id breaks the tie only for display). `WkNetApplyCommands(before, after, commands, max)` gives the commands that turn the saved list as it was read into the list as edited: `REMOVE_NETWORK <id>` for each removed; `SET_NETWORK <id> priority <n>` with `n` = count - position for each whose priority changes (the first gets the highest, the last 1); `SET_NETWORK <id> disabled 0` or `1` for each whose "automatic" changed (section 3.5); the key change's `SET_NETWORK` commands (`WkUiBuildNetwork`'s psk or wep_key0 lines, for that id); and `SAVE_CONFIG` last when any came before it. A command that fails ends the run there, the error shown; what went before stays (the supplicant applied it), and the list is read again.

### 4.5 Connect

Connect and Add a hidden network use the first saved profile with the same SSID and security class (Open, WEP or PSK for either WPA or WPA2). A hidden network updates a matching profile. Both actions add a profile if there is no match. The window reads the saved list again before changing it: at most 32 profiles can be managed, and adding one requires a free slot.

The supplicant's `SELECT_NETWORK` sets every other saved network disabled (wpa_supplicant 2.12, `wpa_supplicant_select_network`), and the disabled flags are then written at the next `SAVE_CONFIG` (today's window sends one at its next add or Forget), so with today's window one Connect turns off "Connect automatically" for every other network. Turning them back on at once is not enough: `SELECT_NETWORK` connects only after a scan when its last one is old (the normal case once a key has been typed), the scan's choice is made among all enabled networks, highest priority first, and a later scan may move to another network block (`wpa_supplicant_need_to_roam`), so an enabled network of higher priority in range would be joined in place of the one the user chose.

So Connect, in both new windows, first makes the chosen network the first of the preferred networks, as XP moves a network joined by hand to the top of its list (question 1008): `WkNetConnectCommands(saved, chosenId, commands, max)` gives, from the saved list read with its priorities, the `SET_NETWORK <id> priority <n>` commands of `WkNetApplyCommands` for the order with the chosen network moved first and the others in their order; then `SELECT_NETWORK <id>`; then `SET_NETWORK <id> disabled 0` for each other network that was enabled before it; then `SAVE_CONFIG`. The chosen network is then alone in the highest priority group, so the scan joins it when it is in range, and the others keep "Connect automatically" for later. A command that fails ends the run there: priorities already applied stay, as in section 4.4; for a network just added, today's `REMOVE_NETWORK` and `SAVE_CONFIG` roll it back; the list is then read again. Today's window (the XP family, NT 3.x) keeps today's behaviour (section 1).

### 4.6 Balloons

`WkNetNotice(previous, current, failure, text, cap)` decides a balloon: entering COMPLETED: "Connected to <name>."; leaving COMPLETED for NOT_CONNECTED or UNKNOWN: "Disconnected from <name>."; a failure line of `WkUiFailureText` (wrong key, not accepted, not found): that text. The same state again shows nothing. A balloon is shown only while the window is hidden or minimized (question 1012).

## 5. The service side

### 5.1 Unchanged

The service, the pipe, its security, the in-process supplicant of 95, 98 and ME, the events ring and the tray's add, delete and recovery rules (records 0078 and 0114).

### 5.2 The commands each window sends

Today's, and, from Advanced and Connect: `GET_NETWORK <id> priority`, `GET_NETWORK <id> key_mgmt`, `GET_NETWORK <id> wep_key0`, `SET_NETWORK <id> priority <n>`, `SET_NETWORK <id> disabled 0` and `1`; from the main window: `DISCONNECT` (a later Connect selects the network again; `RECONNECT` is not used).

### 5.3 The one additive change: `GET_NETWORK` for three variables

`WkUiCommandAllowed` refuses `GET_NETWORK` today, so that no command can read a key. The order of Advanced and of Connect needs each network's priority, which `LIST_NETWORKS` does not give, and Properties its security, which `key_mgmt` alone cannot tell (open and WEP both answer `NONE`). `WkUiCommandAllowed` now also allows exactly `GET_NETWORK <decimal id> priority`, `GET_NETWORK <decimal id> key_mgmt` and `GET_NETWORK <decimal id> wep_key0`: one space between the words, the id 1 to 10 digits, nothing after the variable; any other `GET_NETWORK` stays refused, `psk` among them. None of the three gives a key: `priority` and `key_mgmt` hold none, and `wep_key0` is a key field, which wpa_supplicant 2.12's `GET_NETWORK` answers only as `*` when set and `FAIL` when not (`wpa_config_get_no_key`, `config.c`). The service and the 95, 98 and ME window apply the allow-list the same way (`wkwpahost.c`), so the change is one place (question 1006).

## 6. The pictures

### 6.1 The network's picture

Drawn at run time by `wkwpadraw.c` with GDI calls every target has (`CreateSolidBrush`, `FillRect`, `Rectangle`, `SelectObject`, `DeleteObject`, `GetSysColor`), this repository's own artwork, copying no other: five bars rising left to right, 2 pixels wide with a 1-pixel gap, heights 3, 5, 7, 9 and 11 pixels, on a 16 by 16 cell; filled bars solid, the bars above the level drawn as outlines; for a secured network a padlock at the cell's lower right (a 5 by 4 body and a 3-pixel shackle). Colours: filled bars green (RGB 0, 128, 0) and outlines in `COLOR_GRAYTEXT` (on NT 3.x, where `GetSysColor(COLOR_GRAYTEXT)` may answer 0, `COLOR_BTNSHADOW`), the lock in `COLOR_WINDOWTEXT`; where high contrast is on (`SystemParametersInfoA(SPI_GETHIGHCONTRAST)` answers the flag; where the call fails, as on a system without it, contrast is taken as off; the Program Manager client does not ask), all in the text colour; in a selected row, all in `COLOR_HIGHLIGHTTEXT`. The words of the Signal and Security columns say the same, so nothing is told by colour alone.

The new-shell client draws the 12 pictures (0 to 5 bars, with and without the lock) into one bitmap on a mask colour and gives them to an image list (`ImageList_Create` with `ILC_MASK`, `ImageList_AddMasked`), found with `GetProcAddress` in `COMCTL32.DLL` (loaded with `LoadLibraryA` at start; `InitCommonControls` called from it), redrawn at `WM_SYSCOLORCHANGE`. The Program Manager client draws them straight into each owner-drawn item.

### 6.2 The state icons

The notification area keeps record 0114's icons (2 to 4: off, busy, on) and rules. The Program Manager client binds the same `.ico` files and, at each state change, sets the window class's icon to the state's 32 by 32 image (`SetClassLongA`, `GCL_HICON`) and repaints the minimized window, so the icon on the desktop shows the state; its icon 1 is the program's, for the Program Manager item.

### 6.3 Balloons and tips

Where `SHELL32.DLL`'s `DllGetVersion` answers 5.0 or later (ME, 2000), a balloon is a `NIM_MODIFY` with `NIF_INFO` and the shell 5 layout of `NOTIFYICONDATAA` (488 bytes), a separate structure from record 0114's tray data, which keeps its shell 4.0 size for every add and modify; the title "RDC Wireless Networks", the text of section 4.6, the info icon, 10 seconds. Elsewhere the tip, which already carries the state line, is the notice. A failed balloon is not retried.

## 7. Wording (drafts, roadmap question 566)

Main window: "Choose a network, then click Connect:"; column headers "Name", "Security", "Signal", "Status"; status words "Connected", "Connecting", "Saved"; signal words "Strong", "Good", "Fair", "Weak", "Very weak"; buttons "&Refresh", "Add a &hidden network...", "Ad&vanced...", "&Connect", "&Disconnect"; adapter label "&Adapter:".

Key prompt: title "Network key"; "The network \"%s\" needs a key (%s)."; "Type the key, then type it again to confirm it."; "Network &key:", "C&onfirm network key:"; "&Connect", "Cancel"; errors: "The two keys are not the same.", "Type the network key.", and today's "The key must be 8 to 63 characters, or 64 hexadecimal digits." and "The key must be 5 or 13 characters, or 10 or 26 hexadecimal digits.".

Hidden network: title "Add a hidden network"; "Network &name:", "&Security:", the security names of today, "Network &key:", "C&onfirm network key:", "&Add", "Cancel"; today's "The network name must contain 1 to 32 bytes.".

Advanced: title "Preferred networks"; "Networks in range are joined in the order below."; row suffixes "automatic", "manual"; "Move &up", "Move &down", "&Remove", "&Properties...", "OK", "Cancel"; "The changes could not all be saved.".

Properties: title "Network properties"; "Network name:", "Security:", "WPA-Personal or WPA2-Personal", "WEP", "Open", "Other"; "Connect &automatically when this network is in range"; "Change the key (leave empty to keep it):", "&New key:", "C&onfirm new key:".

Balloons: "Connected to %s.", "Disconnected from %s.", and the failure texts of today.

Program Manager client: "This program is for Windows NT 3.1 to 3.51. On this system use RDC Wireless Networks (WKWPA.EXE)." when started elsewhere.

Wireless Zero Configuration on 2000: today's notice and button wording (`WkUiInfoText`, `WkUiWzcText`).

## 8. Availability of what the windows use, by system

| | NT 3.1, 3.5 | NT 3.51 | 95 RTM | 95 OSR2, 98, ME | NT 4.0 | 2000 |
|---|---|---|---|---|---|---|
| Program | RDCWPA3 | RDCWPA3 | WKWPA | WKWPA | WKWPA | WKWPA |
| Notification area | no | no | yes | yes | yes | yes |
| Balloons (shell 5) | no | no | no | ME only | no | yes |
| ListView, image lists (`COMCTL32.DLL`) | not used | not used (may be present) | yes (4.00, later with Internet Explorer) | yes (4.70 and later on OSR2 with Internet Explorer 3; 4.72 and later on 98 and ME) | yes (4.00, up to 5.81 with Internet Explorer 5) | yes (5.81) |
| Full-row select (comctl32 4.70) | n/a | n/a | with Internet Explorer 3 or later | yes on 98 and ME; with Internet Explorer 3 or later on OSR2 | with Internet Explorer 3 or later | yes |
| Dialog template | `DIALOG`, MS Sans Serif | `DIALOG`, MS Sans Serif | `DIALOGEX`, `DS_SHELLFONT` (MS Sans Serif) | the same | the same | the same (Tahoma) |
| High-contrast query | not read | not read | tried at run time | tried at run time | tried at run time | yes |

Nothing is imported that a target lacks: `COMCTL32.DLL`'s names, `LoadImageA`, `DllGetVersion` and `SystemParametersInfoA`'s high-contrast use are found or tried at run time; the new imports are USER32, GDI32 and KERNEL32 names NT 3.1 and Windows 95 RTM export (`CreateDialogParamA`, `DialogBoxParamA`, `EndDialog`, `GetDlgItem`, `SendDlgItemMessageA`, `SetDlgItemTextA`, `GetDlgItemTextA`, `CheckDlgButton`, `IsDlgButtonChecked`, `DefDlgProcA`, `GetSysColor`, `FillRect`, `DrawFocusRect`, `SetClassLongA`, `InvalidateRect`, `GetDC`, `ReleaseDC`, `SystemParametersInfoA`, `CreateSolidBrush`, `CreateCompatibleDC`, `CreateCompatibleBitmap`, `DeleteDC`, `DeleteObject`, `SelectObject`, `SetTextColor`, `SetBkColor`, `SetBkMode`, `TextOutA`, `ExtTextOutA`, `Rectangle`, `MapDialogRect`, and the like), each added to `scripts/imports/wkwpa.exe.allow` and to the new `scripts/imports/rdcwpa3.exe.allow`, both drafted with `check-imports.py --report` from the built images.

## 9. Setup

The NT 3.x wizard (`src/gui/install.c`, `dde.c`) installs `RDCWPA3.EXE` in place of `WKWPA.EXE` in the kit's `NDIS` folder and points the Program Manager item "Wireless networks" at it; its uninstall removes `RDCWPA3.EXE`, and `WKWPA.EXE` too where an earlier kit left it. The desktop installer (`wpasetup.nsi`, `desktop.nsi`), which serves 95, 98, ME, NT 4.0, 2000 and the XP family, keeps `WKWPA.EXE` and is not changed; its item "Wireless networks" is in the kit's Start menu group "RDC WinWDM" for all users, no longer on the desktop (record 0111, section 14). `build_w32.py` builds `RDCWPA3.EXE`; `build_gui.py` and `release.py` stage it in the kit's `NT3` folder in place of `WKWPA.EXE`. So the pick per system is the installer's: each installer carries the one program for the systems it serves (question 1010).

## 10. Verification

Host, in `make check`:

- `src/qa/wpanet_test.c` over `wkwpanet.c`: the bars at each threshold, both scales and 0; the rows' merge, order, states, the lock and the connected network not in the scan; the selection kept; the key check's precedence; the priority parse, the sort and the apply commands (remove, order, automatic, key, `SAVE_CONFIG` only when needed, the count bound); the connect commands (the chosen network moved first, only changed priorities sent, the others enabled again only where they were before, the count bound); the balloon decisions.
- `src/qa/wpaprog_test.c`: the `GET_NETWORK` allow-list: the three variables allowed, `psk`, `wep_key1`, `ssid`, a missing id, two spaces, a trailing word, a non-decimal id refused.
- `src/qa/wpaprog_alter.py`: altered copies of the thresholds, the order, the key precedence, the apply commands, the connect commands, the allow-list, each caught; the client fixture's slices follow `pipeRequest` into `wkwpapipe.c`.
- `scripts/check-imports.py`: `WKWPA.EXE` and `RDCWPA3.EXE` within their lists.

Build: the `w32` group builds both programs; `wrc` binds the dialogs and icons.

Guest readings (task 6.34-R), emulator readings over the Wi-Fi model rigs (the test miniport of record 0036, section 5, and the emulated adapters of record 0115's rigs), a screenshot of each of the main window with networks, the key prompt, the hidden-network dialog, Advanced with Properties, and the notification area (tip; a balloon on ME and 2000) or the minimized icon: the new-shell client on 95 OSR2 (and 95 RTM if its list differs), 98 SE, ME, NT 4.0 and 2000; the Program Manager client on NT 3.51 and on NT 3.1 or 3.5. A join through the key prompt, a reorder kept after a restart of the program, "Connect automatically" kept for the other networks after a Connect, and a Connect to a network of lower priority while a saved network of higher priority is in range joining the chosen one, on one system of each program; on 2000 with Wireless Zero Configuration running, its notice and button. On XP SP3, today's window, its Wireless Zero Configuration button and a join, read unchanged since `WKWPA.EXE`'s start-up is changed for it.

## 11. Questions

1000. **The Program Manager client's name.** (a) `RDCWPA3.EXE`, rdc-prefixed as new shipped names are where feasible, 8.3; (b) `WKWPA3.EXE`, the imported prefix; (c) `WKWPA.EXE` in the NT 3.x folder, a different program of the same name. **Recommended: (a)**: the maintainers' rule for new names; (c) would give two programs one name. Delegated.
1001. **How `WKWPA.EXE` keeps the XP family's window.** (a) The new-shell window and today's in one program, chosen at start by the system's version (NT 5.1 or later: today's); (b) a third program for the XP family. **Recommended: (a)**: the XP family's installer and its records stay as they are; the code of today's window is kept, not rewritten. Delegated.
1002. **The main window's form.** (a) A modeless dialog from a template, of the program's own window class (`DLGWINDOWEXTRA`, `DefDlgProcA`); (b) controls created in code, as today. **Recommended: (a)**: dialog units and the system's dialog face are the native look the maintainers asked for, and keyboard handling is the dialog manager's. Delegated.
1003. **The list on NT 3.51.** (a) The owner-drawn list, as on 3.1 and 3.5; (b) the ListView where `COMCTL32.DLL` is present. **Recommended: (a)**, the maintainers' reading (section 1). Decided.
1004. **The templates and the dialog face.** (a) `WKWPA.EXE`: `DIALOGEX` with `DS_SHELLFONT`, "MS Shell Dlg" 8 and `DS_3DLOOK`; `RDCWPA3.EXE`: `DIALOG` with "MS Sans Serif" 8; (b) the face of a `DIALOG` template's copy changed at run time on 2000; (c) "MS Shell Dlg" in `DIALOG` templates everywhere (MS Sans Serif on 2000). **Recommended: (a)**: each system's own face with no code, the programs having their own templates; `wrc` writes `DIALOGEX`; NT 3.1 and 3.5 do not read it, and `RDCWPA3.EXE` serves them. Delegated.
1005. **The network pictures.** (a) Drawn at run time in system colours, green bars unless high contrast is on; (b) `.ico` resources drawn by a script, as record 0114's. **Recommended: (a)**: one drawing serves the image list and the owner-drawn list, and it follows the system's colours and high contrast. Delegated.
1006. **Reading the order and the security.** (a) `GET_NETWORK` allowed for `priority`, `key_mgmt` and `wep_key0` only (the last answered `*` or `FAIL`); (b) the window keeping its own order in the registry; (c) no order shown. **Recommended: (a)**: the supplicant's order is the truth; one exact form, no key readable. Delegated.
1007. **When Advanced's changes apply.** (a) All at OK, Cancel dropping all; (b) each at once. **Recommended: (a)**, as XP's dialog behaves and so a mistaken Remove can be cancelled. Delegated.
1008. **Connect and the other networks.** (a) The chosen network moved first in the priorities, then selected, then the others enabled again where they were before (`SET_NETWORK <id> disabled 0`); (b) the others left disabled, as today; (c) the others enabled again with no change of priority. **Recommended: (a)**: "Connect automatically" must keep meaning what the user chose, and the network the user chose must be the one joined; (c) lets a saved network of higher priority in range be joined instead (section 4.5). Delegated.
1009. **Closing the Program Manager client.** (a) Ends the program; the service keeps the network; (b) minimizes. **Recommended: (a)**, as on NT 3.x today; nothing of the supplicant runs in the window there. Delegated.
1010. **How Setup picks the program.** (a) Each installer carries the program of its systems: the NT 3.x wizard `RDCWPA3.EXE`, the desktop installer `WKWPA.EXE`; (b) both everywhere, a start-up stub choosing. **Recommended: (a)**: the installers are already split by shell. Delegated.
1011. **The signal scale.** (a) The dBm thresholds of section 4.1 and a 0 to 100 quality for positive values; (b) dBm only. **Recommended: (a)**: drivers report either. Delegated.
1012. **When a balloon shows.** (a) Only while the window is hidden or minimized; (b) always. **Recommended: (a)**: the open window already shows it. Delegated.
1013. **Disconnect.** (a) The Connect button becomes Disconnect on the connected row (`DISCONNECT`), the supplicant then joining nothing by itself until a Connect or a restart; (b) no Disconnect. **Recommended: (a)**, as XP's window has it. Delegated.
1014. **A Connect and "Connect automatically".** (a) A Connect makes the chosen network automatic (`SELECT_NETWORK` enables it), the key prompt and the hidden-network dialog carrying no such box, which Properties holds; (b) the window sets it back to manual once connected. **Recommended: (a)**: XP adds a network joined by hand to its preferred networks and asks only for the key; (b) would race the supplicant's scan, which skips a disabled network; a box in the key prompt would be undone by `SELECT_NETWORK`. Delegated.
1015. **Changing "Connect automatically".** (a) `SET_NETWORK <id> disabled 0` or `1`, which neither connects nor disconnects; (b) `ENABLE_NETWORK` and `DISABLE_NETWORK`, the latter dropping the connection of the current network. **Recommended: (a)**: clearing the box should not disconnect. Delegated.

1016 to 1019 are kept for questions the work raises.

## 12. Open items

The guest readings of section 10 (task 6.34-R).

## 13. Amendment: the network being joined

Proposed; agreed once an independent review agrees it, as the status line says of this record. wpa_supplicant's `STATUS` gives `ssid` only from `ASSOCIATED` on, and the state line ("Connecting to <ssid>.") filled the gap with the network last chosen in the window, which an automatic join of another saved network made wrong. The state line, in `WKWPA.EXE` and `RDCWPA3.EXE` alike (`WkUiStateText`), now names only the SSID `STATUS` gives, and says "Connecting." without one.

The port adds the SSID to `STATUS` in `ASSOCIATING` (`src/wpa/port/wkwpajoin.c`): `wpas_start_assoc_cb`, the only entry into that state, sets `current_ssid` just before it, and the port builds no SME, so `AUTHENTICATING` is never entered. The line is added only when `current_ssid`'s SSID is also the one last given to the adapter by `OID_802_11_SSID` (recorded by the port's `PacketRequest`; a failed set forgets it), so a profile edited in place, or the random SSID `driver_ndis.c` sets to leave a network, gives no name. This is in the port, which serves both `WKWPASVC.EXE` on the NT family and `WKWPA.EXE` on Windows 95, 98 and ME; the upstream files stay unchanged.

`WkUiParseStatus` notes whether `key_mgmt` was given; before `ASSOCIATED` it is not, and a connecting row is then the only scan item of that SSID, or none. On Windows 95, 98 and ME a `STATUS` that timed out behind a join (BUSY or SHORT) after a looking or connecting line rewrites it without a name ("Connecting.") and gives the list the same nameless status, no longer marking the network last chosen either. Host tests: `src/qa/wpajoin_test.c`, and the state line, parse and rows cases of `wpaprog_test.c` and `wpanet_test.c`.

## 14. Amendment: start with Windows on Windows 95, 98 and ME

Proposed; agreed once an independent review agrees it, as the status line says of this record. Asked by the maintainers: an option to turn the window's start with Windows on or off. On Windows 95, 98 and ME, Setup writes `HKLM\Software\Microsoft\Windows\CurrentVersion\RunServices` value `WINWDM WPA`, `"<folder>\WKWPA.EXE" /background`, and the window is the supplicant's only holder (record 0036, section 3.6), so that value is also what joins a saved network at the start. The NT family writes no such value: `WKWPASVC.EXE` joins at each start and the window starts only from the Start menu.

`WKWPA.EXE` on Windows 95, 98 and ME adds to its icon's menu "Start Wireless networks and join automatically when Windows starts" (a draft, section 7), ticked while the value is there, read each time the menu opens, greyed when it cannot be read. Choosing it deletes the value or writes it again as Setup does, with the program's own path, and reads it back; a change that did not take says "The start with Windows could not be changed.". The tray menu, not the dialog, carries it, so no dialog layout changes. Setup's default stays on; the uninstaller already deletes the value when it is there and passes it over when it is not. The logic is `WkUiRunValue` and `WkUiSetRun` (`wkwpaui.c`, over the registry calls of `wkwpa.c`), host-tested in `wpaprog_test.c`.
