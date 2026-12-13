# The Wi-Fi client windows below XP: host tests and readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0126 (roadmap task 6.34; readings task 6.34-R): the new-shell window of `WKWPA.EXE` for Windows 95, 98, ME, NT 4.0 and 2000, the Program Manager client `RDCWPA3.EXE` for NT 3.1 to 3.51, and today's window of `WKWPA.EXE` kept on the XP family. Every guest reading here is an emulator reading (QEMU), each single.

## 1. Host tests

| Run | Where | Result |
|---|---|---|
| `src/qa/wpanet_test.c` over `src/wpa/prog/wkwpanet.c` (`make build/wpanet_test`) | WSL 2, `gcc` | `wpanet_test: 147 checks, 0 failed` |
| `qa/wpaprog_test.c` (the `GET_NETWORK` allow-list among the rest) | WSL 2 | `wpaprog_test: 1700 checks, 0 failures` |
| `qa/wpaprog_client_test.c`, its fixture sliced from `wkwpa.c` and `wkwpapipe.c` | WSL 2 | `wpaprog client: pipe and tray lifecycle scenarios passed` |
| `make wpaprog-alter` (`qa/wpaprog_alter.py`) | WSL 2 | `39 service altered copies caught`, `20 client altered copies caught`, `36 net altered copies caught`, `31 random altered copies caught`, and `44 of 44 altered copies caught` for `wpaprog_test`. `EXIT 0`. |
| `qa/install_rollback_test.c` with `WK_WPA` (the NT 3.x wizard copying `RDCWPA3.EXE`; a new case: the component's removal takes an earlier kit's `WKWPA.EXE`) | WSL 2 | `all checks passed` |
| `installer/check_release.py selftest` (the NT3 staging names `RDCWPA3.EXE`) | WSL 2 | `PASS` |
| `make check` with the NSIS tests left out (`skip-nsis-tests.mk`) | WSL 2, `make -j8` | exit 0 |
| `installer/build_w32.py` (Open Watcom 2, NASM 3.02) | the Windows build host | `build_w32: done`, `WKWPA.EXE` and `RDCWPA3.EXE` built |
| `scripts/check-imports.py` over both clients built from `386609b1` | the build host | `WKWPA.EXE: 122 imports, list wkwpa.exe.allow`, `RDCWPA3.EXE: 106 imports, list rdcwpa3.exe.allow`, 0 failed |

Every name of `wkwpa.exe.allow` and `rdcwpa3.exe.allow` was read from the export tables of the oldest systems' DLLs, taken read-only from the base disk images (no guest run): Windows NT 3.1 (`KERNEL32.DLL` SHA-256 `640af46e83aafb1d75f6cd5de9a603fd1a9ac878e51f65586a706f6036ba156f`, `USER32.DLL` `8348dc651b0b48091a4b499da263dfa9850295b4ed28507615a45501227b73f6`, `GDI32.DLL` `18b69cf31706c9f6c3d2fb1066d1893190770df6cf95d0ac0878b8797a2dff47`, `ADVAPI32.DLL` `053a9299976be68535649e35a09d7ff2c3d6ff218b9038424e867e959a90830a`): both lists, 0 names missing; Windows 95 4.00.950 (the hashes of `docs/testing/wpa-programs.md`): `wkwpa.exe.allow`, 0 names missing. `COMCTL32.DLL`'s names, `LoadImageA`, `DllGetVersion` and `Shell_NotifyIconA` are found at run time and are in neither list.

The review findings addressed in `181c6c27` and the checks of each (findings 2 to 6, then the priority finding):

- Finding 2, the wipe of a command's copy (`wkwpa.c`: the queued text keeps its allocation length and the whole length is zeroed, because the supplicant's `SET_NETWORK` parser writes NULs into it and a string-length wipe missed a key after the first NUL): no host check (the service port builds for Windows only), so it is checked by reading the source only; the join of section 2.1 sends a key through this path and showed no fault.
- Finding 3, the rows (`WkNetRows`): `wpanet_test` has cases for two scan rows of one SSID with different security (Open and WPA2) where STATUS tells WPA2 (the WPA2 row is the connected one, the Open row stays unmarked, with and without the WPA2 row in the scan), the same for Connecting, the saved id of the connected row (9) supplied by the saved list, a connected network of unsupported security matching by SSID, and a connected network with no matching scan row added with 0 bars. The `net-rows-*` altered copies (wrong class, status unsaved, duplicate current, connecting security ignored, no connecting marker, unsupported unmatched) are each caught.
- Finding 4, Connect over every saved profile of the SSID with the exact class (`savedMatch`): the class rules are in `WkNetPreferredSecurity`'s checks (Open and WEP apart, WPA-PSK and its variants); the window flow reads LIST_NETWORKS and each profile's `key_mgmt` and `wep_key0` through the service, and runs on Windows only; read in section 2.1 for the add path (no saved network) and not yet for a second saved profile of one SSID.
- Finding 5, the hidden-network dialog: a profile of another class is not rewritten in place (no old key stays in it), a new profile is added instead. It shares `savedMatch` with finding 4 and has the same reading limits: not read in a guest.
- Finding 6, the saved-network limit checked before any write. `readSaved` in `src/wpa/prog/wkwpadlg.c` still refuses a list with more networks than the window holds and requires a free slot for an add. The host tests cover `WkUiParseSaved` and the limit. Commit `386609b1` fixed the reply check for Advanced with no adapter, and `7fb69fa8` added three reply forms to `src/qa/wpanet_test.c`. All five `net-saved-*` altered copies were caught, including `net-saved-header-only`, which restores the check from `181c6c27`. The Windows 95 reading covers opening Advanced with an empty list (section 2.2). The saved-network limit was not read in a guest.
- Priorities (the finding on `WkNetParsePriority` and the reorder): 7 new `WkNetParsePriority` checks (10 digits, both 32-bit limits, three overflows, an eleven-digit zero-padded value refused) and a reorder starting at both limits; the `net-priority-*` and `net-apply-skips-large-priority` copies are caught.

The Escape of `RDCWPA3.EXE` (an inert `IDCANCEL`) and the imports recipes covering both clients are read in the build (the import check) and not in a guest; Escape on NT 3.x is not read.

## 2. Readings

`installer/build_w32.py` built the programs below. The SHA-256 hashes identify the builds used by the jobs. The no-adapter job logs record both client hashes. The `386609b1` build's service hash comes from the build output.

| Build and jobs | `WKWPA.EXE` | `RDCWPA3.EXE` | `WKWPASVC.EXE` |
|---|---|---|---|
| Earlier build, `wpaui-w3-nt40` | `56761cc0f9a7206d5a32edcd8569da4123f6390a15c82b41f4af20e63bf70401` | `3e3388de06e9f89fad1be8b3fd6b8ef4ae7476c8d9008aa723bc30dfbea3b27f` | `c306fed1ef0294172c4695d1f8e5a51390c4d4f629a2fd4db32ab1cae6c2e1e8` |
| Earlier build, `wpaui-w4-nt40` and the attempts in section 2.3 | `ee4540077919e0f336f02f6bab0564fe29d56f343aa8a3f3592ad331719b738c` | `41ec367f18f7a6c5e63d463aa9567fe84c69f0bf970f47f724ce55d6bf4c3d46` | `714a9ea59f33aff7ee257c429a063c8d032b3a4aec3d81bd4a49029bcd2971de` |
| Earlier build, `wpaui-w5-nt40` and `wpaui-t1-*` | `3e70a95527e223ecfa18637e2b7c2e3b450ad22f6f9db3fd0cf0b6d1e613f4a1` | `7795233768eafdc88f555297d60d9c60b29b25fa799bfbd374991d351437220b` | `7a809376245cecae65c6b5cec76754326376aff98546e3c9ceaf84329decd15e` |
| Build of `181c6c27`, `wpaui-w6-nt40`, `wpaui-t2-w95` and `wpaui-t2-w2k` | `75f676e935d5d0c9bd15f24f0db6783060de83f1903bb18b7411ea30960b90ae` | `91a56d08896da87f3dd8398bd8fc4507ac4d0c43c0634ac1f78f6e069aa049e6` | `f227ac328b7a8944428cc5d6e0bb1d15d3f6f9a381f048f83a8b24a43c723bbd` |
| Build of `386609b1`, `wpaui-t3-w95` | `e98c08121f494d5d407fa44a54581b604c8594a6d5eedef169a4315dcec8820b` | `d26766066e204137c21c6f9bad5838f89bdd081e7de58629afca4a66ecfe4d57` | `24f44bac8f047f26d7a031beff551f77aada021ada15f8b8d532d44a1c562d17` |

| Windows Me emulator job | WKNWPA.VXD SHA-256 | Result |
| --- | --- | --- |
| `iwl98-me-o2` | `0a60a6ab1b12a8d79d2ccfc363416ddce05b779d0c13428b25e6536f91964ada` | The loader accepted the trial `stage98o` VxD. `logs/cm-tree.txt` in the job result shows `NETWORK\WKNWPA\0000` with `status=18086A4E` and `problem=0`. The previous image in `iwl98-me-l1` showed `status=08000620` and `problem=2`. See the [VxD image check](wpa-vxd.md#dynamic-loader-image-check). |

In the single Windows Me trial emulator reading `iwl98-me-x1`, the Intel 4965 joined an open profile after the association handling in record 0130 accepted the omitted authentication algorithm. The client clears the previous failure text when it receives the supplicant's cleared-failure event.

### 2.1 A join through the new-shell window: NT 4.0

Jobs `wpaui-w3-nt40` to `wpaui-w5-nt40` gave the same result on earlier builds; the record is job `wpaui-w6-nt40` on the build of `181c6c27`, the NT 4.0 leg of record 0122's rig: the emulated MediaTek MT7612U (`usb-mt7612u`, QEMU SHA-256 `045af9c5d3fd1bcb306377a439090254ea2909e2ec7ee7bbbab9e66ef6c91606`) with its simulated access point configured at run time (WPA2-PSK), its vendor image hosted by the NDIS 6 layer, the base `nt40-base.img` (SHA-256 `433b8135de12e9e717a23c75768c57a5adb09ab1049972fc24070d7cd7196010`). The supplicant service was started and scanned; no network was saved; then `WKWPA.EXE` was started and driven by keys only: Down, Enter (Connect), the key typed twice in the key prompt, Enter; then Advanced, Properties, Escape twice, Add a hidden network, Escape, and Escape to the notification area. Exit 0, 18 of 18 checks passed, among them: the window's Connect joined (`STATUS` `wpa_state=COMPLETED`, `ssid=the configured network`), the network saved by the window (`LIST_NETWORKS`), `GET_NETWORK 0 priority` and `key_mgmt` answered through the service, `GET_NETWORK 0 psk` refused by it, DHCP gave the adapter 10.0.2.x, no blue screen. Judged from the screenshots:

- The list: one row, the configured network, five green bars with the padlock at the cell's lower right (read pixel by pixel), "WPA2-Personal", "Strong", the Status empty before the join and "Connected" after it; the state line "Not connected." then "Connected to the configured network (WPA2-Personal, CCMP)."; the renew advice under the buttons after the join.
- Enter on the selected row opened the WPA2-Personal key prompt for the configured network. Both boxes were masked.
- Connect read "Disconnect" with the connected row selected.
- Advanced: the configured network and "automatic" in the preferred list, Move up and Move down disabled for its one row; Properties: its name, "WPA-Personal or WPA2-Personal", "Connect automatically when this network is in range" ticked.
- Add a hidden network: the four fields, Security "WPA-Personal or WPA2-Personal".
- Escape put the window in the notification area, its icon the "on" state icon of record 0114 (job `wpaui-w6-nt40`, screenshots 33 to 41: window, selected row, key prompt, key typed, connected, Advanced, Properties, hidden dialog, tray).

### 2.2 The windows with no adapter

`shots.py` (lane scratch tooling, from the earlier `wwshots` rig): a guest booted from its base, the program started from a floppy's `RUN.CMD` or the Run box, keys sent and screenshots taken; no network adapter, so the list is empty and the window says why. Exit 0 for each. On every system the window, the taskbar button (or the minimized icon) and the refusal box carry the title "RDC Wireless Networks" (record 0126, section 1.1).

| Job | System (base) | Ran on | Read |
|---|---|---|---|
| `wpaui-t1-w95` | Windows 95 OSR2 (`dos-win95-osr2.img`) | box 3 | the new-shell window: ListView with the four column headers, the buttons with their access keys, Connect disabled; "No wireless adapter that this program can use was found.", "The NDIS layer is not running."; Advanced opened (the in-process supplicant answered `LIST_NETWORKS`), its list empty, its buttons disabled; Escape to the notification area; a second start brought the window back; minimized to the taskbar |
| `wpaui-t1-w95r` | Windows 95 4.00.950 (`win95-rtm-first.img`) | box 3 | the same as OSR2, with the first `COMCTL32.DLL` |
| `wpaui-t1-w98` | Windows 98 SE (`w98se-nonusb.qcow2`) | box 3 | the same; the notice "Add and bind the protocol in the network settings, from the kit's NDIS folder." |
| `wpaui-t1-me` | Windows ME (`winme-stock-base.qcow2`) | box 2 | the same as 98 SE |
| `wpaui-t1-nt40` | NT 4.0 (`nt40-base.img`) | box 3 | the new-shell window, "The WPA service is not running." (no service in this base); Escape to the notification area; `RDCWPA3.EXE` started on NT 4.0 refused with "This program is for Windows NT 3.1 to 3.51. On this system use RDC Wireless Networks (WKWPA.EXE)." |
| `wpaui-t1-w2k` | Windows 2000 (`w2k-rtm.qcow2`) | box 3 | the new-shell window in Tahoma ("MS Shell Dlg 2" from `DS_SHELLFONT`), "The WPA service is not running."; Escape to the notification area |
| `wpaui-t1-nt351` | NT 3.51 (`nt351-base.img`) | box 3 | `RDCWPA3.EXE`: the Program Manager window in the 3.x dialog look, the owner-drawn list with its column names above it and the focus rectangle in it, "The WPA service is not running."; minimized, the "off" state icon on the desktop with the title "RDC Wireless Networks" |
| `wpaui-t1-nt31` | NT 3.1 (`nt31-base.img`) | box 2 | the same as NT 3.51 |

The next legs used the builds of `181c6c27` and `386609b1`. All three ran on box 3 with no adapter and exited 0.

| Job | System (base) | Read |
|---|---|---|
| `wpaui-t2-w95` | Windows 95 OSR2 | the window titled "RDC Wireless Networks", the taskbar button with the same title, "No wireless adapter that this program can use was found.", "Not connected.", "The NDIS layer is not running.", the four column headers over an empty list, Connect disabled; Advanced, asked by key, did not open its dialog: the state line read "The changes could not all be saved." (see below); Escape to the notification area (the desktop with no window or button); a second start brought the window back; minimized to the taskbar |
| `wpaui-t2-w2k` | Windows 2000 (`w2k-rtm.qcow2`) | the window in Tahoma, "The WPA service is not running.", an empty list, Connect disabled; Advanced refused with "The changes could not all be saved."; the Add a hidden network key went to a Found New Hardware wizard that was open behind the window (an unrelated device of the base), so the hidden dialog was not read; closed to the notification area and reopened (taskbar button with the title) |
| `wpaui-t3-w95` (build of `386609b1`) | Windows 95 OSR2 (`dos-win95-osr2.img`) | Screenshot 02 shows the main window with an empty list, Connect disabled, and the no-adapter and NDIS notices. Screenshot 03 shows Preferred networks with an empty list. Move up, Move down, Remove and Properties are disabled. OK and Cancel are available, and no refusal message appears. Screenshot 04 shows the main window with no hidden-network dialog visible. Screenshot 05 shows the notification-area icon with no window or taskbar button. Screenshot 06 shows the window and its taskbar button again. Screenshots 07 and 08 show the taskbar button with the window minimized. |

On Windows 95 with no adapter, the in-process port has no supplicant interface. For `LIST_NETWORKS`, `process_command` in `src/wpa/port/wkwpa.c` returns `"FAIL\n"` with a successful transport status. `Send` therefore returned 1, and the header check of `181c6c27` refused the reply in `wpaui-t2-w95`. This cause was read from the source. The guest screenshots show the refusal on the build of `181c6c27` and the empty Preferred networks dialog on the build of `386609b1`. The reply bytes were not captured in the guest.

Commit `386609b1` adds `WkNetSavedReply(reply, served)` in `src/wpa/prog/wkwpanet.c` and `src/wpa/prog/wkwpanet.h`. A reply starting with the `network id / ssid / bssid / flags` header is `LIST`. An empty reply or `FAIL` with optional CR and LF is `NONE` when no adapter is served. All other replies are `REFUSED`, including `FAIL` with an adapter served. `readSaved` in `src/wpa/prog/wkwpadlg.c` uses `NONE` as an empty list for Advanced and refuses it for an add. On Windows 2000 with no service, `Send` fails before the reply check and Advanced refuses as intended. That refusal was read in `wpaui-t2-w2k`.

### 2.3 Attempted, not read

- NT 3.51, `RDCWPA3.EXE` over the same rig (job `wpaui-w3-nt351`): the hosted adapter was ready, but the leg's test command never reached the point where the window starts (no `PLUGOUT.TXT` after 1200 s); the supplicant's `PING` and the scan were not answered. Exit 2. Record 0122's NT 3.51 reading has not passed on this rig either; no join through `RDCWPA3.EXE` was read.
- Windows XP SP3 (`winxp-base.qcow2`), today's window: three runs (`wpaui-s7-xp`, `wpaui-s9-xp`, `wpaui-s10-xp`) did not start the program: the Run box and Task Manager's New Task did not take the keys sent (the screenshots show the desktop and Task Manager, no window). Today's window on the XP family is not read here.

## 3. Not read

- Balloons (ME and 2000): no reading changed the state while the window was hidden on a system with shell 5.
- A join through the window on 95, 98, ME, 2000, NT 3.1, 3.5 and 3.51: the Wi-Fi model rigs join on NT 4.0 only so far (record 0122's readings); on the others the window was read with no adapter, its list empty.
- A reorder kept after a restart, "Connect automatically" kept for other networks after a Connect, and a Connect to a network of lower priority with one of higher priority in range: the model has one access point.
- Connect and the hidden dialog with two saved profiles of one SSID in different classes, and the saved-network limit in a guest. Section 2.1 covers Connect's add path with no saved profile.
- The NT 3.x wizard installing `RDCWPA3.EXE` in a guest, and its Program Manager item.
- Today's window on XP SP3 (section 2.3).
- Advanced with the service running and no adapter served, on NT 3.x, NT 4.0 and 2000: the empty list was read on Windows 95 only.

These stay on task 6.34-R.
