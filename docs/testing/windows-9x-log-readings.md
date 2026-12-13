# Windows 9x log and trace switch: host and guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Readings for design record [0093](../design/0093-windows-9x-log-file-and-trace-switch.md): the log ring, the run-time trace switch and the log file of `WINWDM.386` (Windows 95) and `WKW120.VXD` (Windows 98 first edition, 98 second edition, Millennium Edition). Every guest reading is an emulator reading (QEMU), one run each, on the images named below. Section 3 holds the readings of the current design (automatic save off by default, the queued save on 98 SE with `AutoSave` 1, and the write count from EAX). It includes Windows 95 Start-menu restarts and the kit's silent uninstall followed by a restart on 95 OSR2 and 98 SE. Section 4 keeps those of the earlier build that saved synchronously in the exit callbacks.

## 1. Host

- `make check` passes on the merged tree with the NSIS installer tests excluded. `build/vmm_file_test` (Windows 95: shutdown and restart with `AutoSave` off and on, worker or none, write the one line and make no file call, no registry call and no worker wake; `KITCHK /LOG` then saves, a short EAX count, a failed write, no IFSMgr, retire during and after a save) fails on the build before the Windows 95 refusal, `build/wkw120plat_test` (the refusal on 98 first edition and Me, the 98 second edition queued save with the kit-key checks) fails on the build before the Me refusal, and `build/wklog_test`, `build/wklog_privacy_test`, `build/guest_check_log_test` and `build/install_rollback_test` pass under WSL GCC. `scripts/check-imports.py` accepts the VxD services the log uses (`IFSMgr_Ring0_FileIO`, `Get_System_Time`, `_CopyPageTable`, `_LinPageLock`, `_LinPageUnLock`, `Get_DDB`).
- The NSIS installer tests `setup_desktop_policy_test`, `setup_kmdf_policy_test` and `setup_kmdf_files_test` pass in one native Windows run (44 cases in `setup_kmdf_files_test`).
- The MSVC 6 builds (`build_msvc.py vmm`, `build_msvc.py wkw120vxd`) finish clean.

## 2. The rigs

One scratch rig per family (not tracked): `log95.py` for Windows 95 (hosted `pci-testdev` stacks, APM option ROM for the shutdown) and `log98.py` for 98 and Me. Each makes Windows starts of one overlay disk and dumps every check over COM1; the debug console (port 0E9h) is kept per start.

- Windows 95 (`log` with `Diagnostics\AutoSave` 1, `lognoauto` without it): A dumps the files, reads the ring (`KITCHK /LOGTEXT`), `/TRACE`, `/LOG`, the files again, and shuts down; a floppy start imports `Trace` 7; B reads what A's shutdown left, checks the trace lines, `/TRACE=0`, `/LOG` (which rotates `WINWDM.LOG` to `WINWDM.OLD`) and shuts down; C reads what B's shutdown left and calls the restart command; D reads the files at the next start. Both cases expect nothing saved at either shutdown or the restart (each start's `WINWDM.LOG` equals the earlier `/LOG` file or start file exactly) and one line on the debug console of A and of C: `WINWDM: automatic log save is off on this system, use KITCHK /LOG` with `AutoSave` 1, `WINWDM: automatic log save is off (Diagnostics\AutoSave), use KITCHK /LOG` without it.
- `logmenu` and `lognoautomenu` run the same checks as `log` and `lognoauto` and restart C through Start, Shut Down, Restart the computer (`ctrl-esc`, `u`, `r`, `ret`), 10 s after C's end marker. QEMU runs C with `-no-reboot` so the guest's reset ends it.
- 98 and Me (`log98` 98 second edition with `AutoSave` 1, `log98n` without, `log98s` Me with `AutoSave` 1, `log98sn` Me without, `log98 --fe` 98 first edition): A, B and C restart in turn and D reads what C left; C runs the uninstall steps (the kit key deleted, then `WINWDM.LOG`, `.OLD`, `.NEW` and `.BAK`) before its restart. With `AutoSave` 1 on 98 second edition the restart's queued save is expected (`WKW120: leaving Windows, saving the log`, the next start's `WINWDM.LOG` holds the lines written after `/LOG`) and, after the uninstall steps, `kit removed, log not saved`; on Me and 98 first edition the refusal line and nothing saved. The 98 and Me rig uses the settings the ww51 rig runs these systems under (Pentium III, 256 MB, no instruction counting) because a stock 98 second edition hung at "Windows is shutting down" under the Windows 95 rig's settings (control `wwlog-log98-se-ctl-1`, no VxD registered: the same hang). Windows Me ignores AUTOEXEC.BAT and the boot floppy's registry import, so on Me a Startup-folder batch imports the registry file itself and restarts once first (start Z).
- `uninst9x.py` (`uninst98` on 98 SE, `uninst95` on 95 OSR2) runs the kit's `SETUP.EXE /S` at A (also `/WDM=1.20` on 98 SE). B runs `KITCHK /LOG` once. C runs its own `/LOG`, whose first save rotates B's `WINWDM.LOG` to `WINWDM.OLD`, then checks for both files and the `WdmKit` key. C runs the kit's `UNINST.EXE /S`, waits, checks the files and key and restarts. D checks the four names and key again. The rig uses `RUNDLL32` to restart 98 SE and the Start menu to restart 95 OSR2. On 95 OSR2 the waits use busy loops because `CHOICE` with a timeout does not return under the rig's instruction counting.

## 3. Guest readings of the current design

Images and bases (full SHA-256):

| Name | SHA-256 |
|---|---|
| `WINWDM.386` with the Windows 95 refusal (package `pkg4-95`) | `3a942a888f87d3a676754a483a90d04f47a5930505d3e431ce0cd9a4ef34d98b` |
| `WINWDM.386` from the final merged tree (package `pkg5-95`, includes `1a562601`) | `1aee21a774a0bcc9a919b453561e1abfa377d2142722bf7aee34148e14991468` |
| `WINWDM.386` at the earlier branch head (the media line without the device ID) | `8b0a8b1ee260bbfe604546df890edc3032b9606fb93b8be1be85ece60bcdefc1` |
| `WINWDM.386` with the queued Windows 95 save (package `pkg3-95`) | `bff8add1006b13c0331bf5dd1d29c75883561be9f0904aa000706de2a5b3c8ac` |
| `WKW120.VXD` with the Me refusal (package `pkg4-98`) | `2f13244f40b445bf4df0a7f76dd5b602375cd500d50d9623184826f5e82ab23a` |
| `WKW120.VXD` with the queued Me save (package `pkg3-98`) | `f33d1776bb5ab4fb8b62f37fa8ff8e53f98a771f518ffa2f6e4add21e5c0313b` |
| `WKW120.VXD` in the `pkg5-inst` installer used for `se-uninst98-p7` | `ad5c36092c891bf181e7e21b221f6da324bbf849a020b4a66b6b06edcbbd1f4f` |
| `KITCHK.EXE` (earlier packages in this section) | `bf17f6ddc6ca94c4a06d920e6b786326beb5af830c9a41a2e7bf0e80f064e651` |
| `KITCHK.EXE` (`pkg5-95`, `pkg5-inst`) | `cd2dc3bb00e87509ebe77f729c0f7b78e60e8ce5cafc3a0a04d768e9c2998262` |
| `WKCMPOW.SYS` (95 packages) | `c16e6938a733aa526c8e8b4cce3006f043992ae9f8000d247f68b38b2699d37f` |
| `CMSHUT.EXE` (earlier 95 packages) | `9c482bde6232d4993d561f82b8499a7d59221733da6e38d54cab4830c652ea69` |
| `CMSHUT.EXE` (`pkg5-95`) | `c3ff0b228a6cf7890ed54b2ee372f79e5e999099ecdb977f00eb9fa6aca2f36b` |
| `DESKTOP\SETUP.EXE` (`pkg5-inst`) | `5cbc9ae01c848f4dacf0c1b99a546231d3c5ba294d6d6b0452c6ac7b69a77f35` |
| `KIT.ISO` (`pkg5-inst`) | `c611ab99b9ca30746f1df131b9ef92fb9338a70318980f0023741b7841b1ee21` |
| unsigned test kit zip (merged source `843d28a9`, used for `pkg5-inst`) | `b19c9a244270854abf4195a77e197ed72aaa497c494195a180937742f3f4de60` |
| `BOOT98SE.IMG` (set-up floppy, all packages) | `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9` |
| base 95 OSR2 | `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50` |
| base 95 retail | `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712` |
| base 98 second edition | `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9` |
| base Me | `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2` |
| base 98 first edition | `8d4bef774220c5789c28903bd84758995ac13652283e6a8fe589c152c851f9e5` |

Windows 95, Start-menu restart on the final merged `WINWDM.386` (`pkg5-95`):

| Id | System, case | Result |
|---|---|---|
| `wwlog-1208-osr2-logmenu-p5` | 95 OSR2, `logmenu`, `AutoSave` 1 | 41 of 41. After C's restart keys the debug console shows `WINWDM PnP: shutdown begun` and then `WINWDM: automatic log save is off on this system, use KITCHK /LOG`. The guest resets 17 s after the keys. D runs and its `WINWDM.LOG` equals C's start file exactly (nothing saved at the restart). |
| `wwlog-1208-rtm-logmenu-p5` | 95 retail, `logmenu`, `AutoSave` 1 | 41 of 41, as above. |

Windows 95, `WINWDM.386` with the refusal (`pkg4-95`). The restart checks record the rig fault below.

| Id | System, case | Result |
|---|---|---|
| `wwlog-1208-osr2-log-p4` | 95 OSR2, `AutoSave` 1 | 36 of 39. A's shutdown writes `WINWDM: automatic log save is off on this system, use KITCHK /LOG` once, after `shutdown begun`, and not in the ring read before the keys; nothing saved at A's or B's shutdown (B's and C's start files equal the earlier `/LOG` files exactly); ring, `/LOG`, rotation, trace 7 then 0, shutdowns complete, privacy pass. The rig fault accounts for the three failed restart checks (Limits). |
| `wwlog-1208-rtm-log-p4` | 95 retail, `AutoSave` 1 | 38 of 39. As OSR2 for A and B. D's start ran after the rig cut power and its `WINWDM.LOG` equals C's start file exactly. The failed check expected a restart line on C's debug console (Limits). |
| `wwlog-1208-osr2-lognoauto-p4` | 95 OSR2, no `AutoSave` | 36 of 39. A's shutdown writes the `Diagnostics\AutoSave` off line once; nothing saved at either shutdown; the rig fault accounts for the three failed restart checks (Limits). |
| `wwlog-1208-rtm-lognoauto-p4` | 95 retail, no `AutoSave` | 38 of 39. A's shutdown writes `WINWDM: automatic log save is off (Diagnostics\AutoSave), use KITCHK /LOG` once; nothing saved at either shutdown. The failed check expected the same restart line as above. |

Windows 95, `WINWDM.386` with the queued save (`pkg3-95`, the build before the refusal), judged by the rig as it then was (it expected the queued save with `AutoSave` 1; 36 rows for `log`, 39 for `lognoauto`):

| Id | System, case | Result |
|---|---|---|
| `wwlog-1208-osr2-log` | 95 OSR2, `AutoSave` 1 | 33 of 36 assertions. The queued save never ran at shutdown: `WINWDM.LOG` at B's start equals A's `/LOG` file with no line beyond it, and at C's start equals B's `/LOG` file. D's batch did not run after the rig cut power (the same as the control below). The three failed rows: B's expected shutdown save, and D's two rows. Everything else passes: ring, stamps, `/LOG`, rotation, trace 7 then 0, shutdowns complete, privacy. |
| `wwlog-1208-rtm-log` | 95 retail, `AutoSave` 1 | 34 of 36. The queued save never ran at shutdown: B's start file has no line beyond A's `/LOG` file. D's `WINWDM.LOG` is still C's start file after the rig cut power. The two failed checks expected a shutdown save and a restart save. |
| `wwlog-1208-osr2-lognoauto` | 95 OSR2, no `AutoSave` (control) | 36 of 39. Nothing saved at either shutdown, the off line at A's shutdown. As in `wwlog-1208-osr2-log`, D's batch did not run after the rig cut power, and C's debug console has no off line for a restart. The three failed rows: D's two rows and C's restart off line. |
| `wwlog-1208-osr2-log-l` | 95 OSR2, `AutoSave` 1 | 34 of 39 under the current judge (written for the refusal image: the three refusal-line rows of A and C fail on this image by design, and D's two rows because D did not run). Nothing was saved at A's or B's shutdown (B's and C's start files equal the earlier `/LOG` files exactly), the same as `wwlog-1208-osr2-log`. The rig's failed restart is described in Limits below. |

98 second edition, Me and 98 first edition:

| Id | System, case | Package | Result |
|---|---|---|---|
| `wwlog-1208-se-log98` | 98 SE, `AutoSave` 1 | `pkg3-98` | 36 of 36: the queued save ran at A's and at B's restart (`WKW120: leaving Windows, saving the log`; B's and C's start files hold the lines written after that run's `/LOG`); C's restart, after the rig's uninstall steps, saved nothing and logged `kit removed, log not saved`; at D none of the four names and no kit key. |
| `wwlog-1208-se-log98-p4` | 98 SE, `AutoSave` 1 | `pkg4-98` | 36 of 36, as above. |
| `wwlog-1208-se-log98n` | 98 SE, no `AutoSave` | `pkg3-98` | 37 of 37: nothing saved at any restart, the off line on each start's debug console; uninstall as above. |
| `wwlog-1208-se-log98n-p4` | 98 SE, no `AutoSave` | `pkg4-98` | 37 of 37, as above. |
| `wwlog-1208-me-log98s` | Me, `AutoSave` 1 | `pkg3-98` | 13 of 15: start A passes and its restart logs `WKW120: leaving Windows, saving the log`; the guest then never reset, so B and C did not run. |
| `wwlog-1208-me-log98s-l` | Me, `AutoSave` 1 | `pkg3-98` | 13 of 15, the same stall after `leaving Windows, saving the log`. This finding made `WKW120.VXD` refuse the automatic save on Me. |
| `wwlog-1208-me-log98s-p4` | Me, `AutoSave` 1 | `pkg4-98` | 37 of 37: the refusal line `WKW120: automatic log save is off on this system, use KITCHK /LOG` at each restart, nothing saved, every restart completes (four starts with Z); uninstall as on 98 SE. |
| `wwlog-1208-me-log98sn-p4` | Me, no `AutoSave` (control) | `pkg4-98` | 37 of 37: the off line, nothing saved, every restart completes. |
| `wwlog-1208-fe-log98-l` | 98 FE, `AutoSave` 1 | `pkg3-98` | 13 of 15: start A passes (ring, `/LOG`, `/TRACE=7`) and logs the refusal line, with no saving line; the restart then hangs and B and C do not run. |
| `wwlog-1208-fe-log98-p4` | 98 FE, `AutoSave` 1 | `pkg4-98` | 13 of 15, the same. |

98 first edition: section 6.

Silent uninstall with the kit's own installer (`pkg5-inst`):

| Id | System, case | Result |
|---|---|---|
| `wwlog-1208-se-uninst98-p7` | 98 SE, `uninst98` | 20 of 20. After `UNINST.EXE /S` and a 60 s wait, and again after a further 180 s wait, all four names were absent. The `WdmKit` key and installation folder were gone. At D the four names and key were still absent. C's debug console shows `WKW120: kit removal began, log not saved`, which records that `WK_LOG_RETIRE` reached the resident VxD. |
| `wwlog-1208-osr2-uninst95-p7` | 95 OSR2, `uninst95` | 20 of 20. The four names, key and installation folder were gone after the uninstaller. At D the four names and key were still absent. C's debug console shows `WINWDM: automatic log save is off on this system, use KITCHK /LOG`. The 95 VxD writes no line for `WK_LOG_RETIRE`. |

The earlier 98 SE attempt (`wwlog-1208-se-uninst98-p6`, 18 of 19) found `WINWDM.LOG` and `WINWDM.OLD` still present after the rig's 60 s wait, with the key and installation folder already gone. All four names were absent after the restart. File deletion lagged behind removal of the key and folder on this slow emulated guest, so the first wait was too short. The p7 run resolved the rig timing finding by adding a later check before the restart and finding the files absent at both checks.

The OSR2 attempt `wwlog-1208-osr2-uninst95-p5` (3 of 19) stopped at the rig's `RUNDLL32` restart after A because `SHELL32.DLL` lacks the requested export. In `wwlog-1208-osr2-uninst95-p6` (10 of 19), C's batch stalled at the rig's `CHOICE` wait before the post-uninstall checks.

Limits. The earlier Windows 95 rows using `RUNDLL32.EXE SHELL32.DLL,SHExitWindowsEx 6` at C keep the record of a rig fault. Windows 95's `SHELL32.DLL` lacks that export (the `Missing entry:SHExitWindowsEx` dialog in `A-final.png` of `wwlog-1208-osr2-uninst95-p5`). Windows never restarted, and the rig quit QEMU 20 s after C's end marker, cutting power. That explains the missing VxD restart line on both systems and the `Windows was not properly shut down` prompt that kept the OSR2 batch from running. The Start-menu runs read the restart on both systems with `AutoSave` 1. The refusal line after the keys shows `Device_Reboot_Notify` reaching `WINWDM.386`. The earlier refusal legs used `3a942a88...`, the earlier branch-head image with the media-line change was `8b0a8b1e...`, and the Start-menu readings used the final merged image `1aee21a7...`. These are three distinct images. The Windows 95 restart with `AutoSave` absent is covered by `build/vmm_file_test` on the host. The Me and 98 FE log rows in this section predate the later v1.3 merges that changed `wkw120vxd_plat.c`. The earlier 98 and Me log rows that delete the kit key and files use the rig's batch in the order `desktop.nsi` uses. The kit's own uninstaller was read on 98 SE and 95 OSR2 only, in one QEMU run each with the unsigned test kit from merged source `843d28a9`. These readings cover silent mode (`/S`). Windows 95 retail, Me, 98 FE and the uninstaller's wizard dialogs remain unread for the kit's uninstall.

## 4. Guest readings of the earlier build

The earlier build saved synchronously at `System_Exit` and `Device_Reboot_Notify` and took the write count from ECX; these rows stay as its record.

| Id | System | Result | Package | Base SHA-256 |
|---|---|---|---|---|
| `wwlog-log-osr2-r2` | 95 OSR2 | 31 assertions and 6 informational rows; the archived verdict has one failed assertion (a rig fault), and the raw serial log holds the expected start and end markers for that check | WINWDM.386 `de791c51...`, KITCHK.EXE `cd49ec62...` | `61da28e6...` |
| `wwlog-log-rtm-1` | 95 retail | 31 of 31 assertions and 6 informational rows | same | `bde84ebf...` |
| `wwlog-log98-se-5` | 98 second edition | 26 of 26 | WKW120.VXD `33bcbe2a...`, KITCHK.EXE `cd49ec62...` | `4fe54dfb...` |
| `wwlog-log98-me-5` | Me | 26 of 26 | same | `4578c938...` |
| `wwlog-log98-fe-2` | 98 first edition | start A only, 12 checks; the restart hangs on a stock system too (section 6) | same | `8d4bef77...` |

What the three starts show, on each system: the ring holds the stamped lines (stamps never go backwards, every line is on the debug console); `/TRACE` reports the mask and the registry value; `/LOG` saves (saves 1, errors 0, saved bytes more than 0) and the file is the ring's first lines; the shutdown (95) or restart (98, Me) write adds the leaving lines to `WINWDM.LOG`; at the next start `WINWDM.LOG` begins with that file; `/LOG` of the next run renames it to `WINWDM.OLD`; the value 7 written by `/TRACE=7` is read at the next Device_Init (95: the stage-trace lines appear in the ring and on the debug console, and `/TRACE=0` removes them; 98 and Me: the mask reads 7 and no invalid-value line is logged); the shutdown took no longer than without the log (95 OSR2 12 s and 17 s from the keys to power off).

`WKW120.VXD` has no trace-gated lines of its own (its lines stay unconditional, as they were), so on 98 and Me the trace value is visible only as the mask the control reports.

## 5. What the readings changed

- Windows 95, retail and OSR2: with `AutoSave` 1 the save queued to the file worker at `System_Exit` never ran (`wwlog-1208-osr2-log`, `wwlog-1208-rtm-log`). Under record 0093, section 4, the automatic save is left off where it does not run: `WINWDM.386` now refuses it on Windows 95 and keeps no queued save path.
- Millennium Edition: the restart's queued save stalled the restart after `WKW120: leaving Windows, saving the log` (`wwlog-1208-me-log98s`, `-l`); `WKW120.VXD` now refuses the automatic save on Me as on 98 first edition. With the refusal every Me restart completes (`wwlog-1208-me-log98s-p4`). The automatic save remains only on 98 second edition, with `AutoSave` 1.
- A restart on 98 and Me sends `Device_Reboot_Notify` (17h) and `Crit_Reboot_Notify` (18h), not `System_Exit` (a diagnostic build printing each control message id as a letter). `WKW120.VXD` saves at `System_Exit` and `Device_Reboot_Notify`; the first 98 SE runs, which relied on `System_Exit`, wrote no file.
- The core's lines of `WKW120.VXD` ("load of ... -3") had no line end, which ran the next line, and a dumped file, into them. Each now ends with a line end.
- `KITCHK.EXE`: the first source had unescaped backslashes in its device names, its `KITLOG.TXT` path and the registry key; fixed before the guest readings.

## 6. 98 first edition

98 FE is read with the settings of its README (no ACPI, Pentium III, instruction counting at shift 1). The current image refuses the automatic save there: start A of `wwlog-1208-fe-log98-l` and `wwlog-1208-fe-log98-p4` passes (ring, `/TRACE`, `/LOG`, the saved file) and logs `WKW120: automatic log save is off on this system, use KITCHK /LOG` with nothing queued; the restart that ends A then stays at "Windows is shutting down" and starts B and C do not run. The control `wwlog-log98-fe-ctl-1` (the same restart with no VxD registered) hangs the same way, as does the earlier build's `wwlog-log98-fe-2` (which saved at the restart), so the hang matches the stock first edition under these settings and is not caused by the log.

## 7. The Windows 95 xHCI hub stall, traced

Reading `wwlog-topo-xhci-trace-1` (95 OSR2, the topology case with two hubs and three disks under one xHCI, QEMU rel1w build, `rdcuxhci.sys` of the release package, the `WK_CM_TRACE` image of this branch, 33,111 bytes of debug console). The disks and hubs do not appear: `hs-hub-node`, `SS-node` and `ROOT-node` fail as in the earlier release-image readings.

What the trace shows, in order:

1. The controller (stack 1) and the root hub (stack 2) start; the root hub's BusRelations answers three devices and `Create_DevNode` returns for all three in one run (the SuperSpeed hub, the root disk, the high-speed hub).
2. CONFIGMG calls the enumerate and configuration callbacks (functions 0 and 1) for the first of the three new devnodes only, the SuperSpeed hub. It starts (stack 5), answers capabilities, state and S0, and reports one child (`BusRelations 00000000, 1 device(s)`, then the child's identity line, the last line of the log).
3. For the other two new devnodes (the root disk and the high-speed hub) there is no enumerate callback and no start at all.
4. After the SuperSpeed hub's start, WINWDM submits a native re-enumeration of the root hub (`native appy submission enter`, `leave 0`). Its callback (`appy callback enter`), which came within the same pass for the controller's own re-enumeration, never arrives, and the log stays silent for the rest of the run (18 minutes).

So the last observed sequence stops in the hand-over after `Create_DevNode` of three siblings in one pass: only the first sibling is driven, and the queued re-enumeration is not seen to be delivered. The capture shows where the observed sequence stops; it does not establish the cause of the stall, and it was taken before the log's privacy changes. Every IRP the trace shows returns (`dispatch/wait leave`); the capture does not show whether other work waits. xHCI98: read-only check of its design records found no record of this stall; its `Reenumerate_DevNode` calls (design 21) are for Thunderbolt bridges, and its USB children come from the system's own USB stack.

## 8. Port and ring readings after the v1.3 fold

These are single QEMU readings on images from `0cde56ad5`. Earlier rows stay attributed to their original binaries.

- `wwlog-1208b-w95osr2` (Windows 95 OSR2, `hubtopo`, cmtrace image) recorded **7 PASS, 11 FAIL** with the unchanged judge. All 18 rows and their details match `wwlog-topo-xhci-trace-1` on the previous image (`WINWDM.386` `496d0e00...`; this is a reading of the port text, not of the topology) (section 7). The case did not reach `ST END` on this rig. No same-run ring export was obtained.
- `wwlog-1208b-w95osr2-ring` (Windows 95 OSR2, log case, release image) recorded **41 PASS, 6 FAIL**. Three old comparisons expected ring or export text to match the port and are obsolete under the split. The ring is redacted and the port keeps v1.3 text and trace conditions. The other three failures are the rig fault of section 3's Limits (this case restarts C with `RUNDLL32`, which Windows 95 lacks): two checks at start D and the restart line at C. The Start-menu case was not rerun, so the restart on this image is covered by `build/vmm_file_test` only. All new raw-port and ring/export checks passed.
- `wwlog-1208b-98se` (Windows 98 SE, KMDF enabled) passed the existing KMDF and mapped-image judges. Both privacy checks passed on replay. The queue recorded exit 1 because a scratch regex missed the timestamp prefix on the redacted rows. The corrected regex passed against the same captures, with full KMDF paths and mapped bases present on the port and absent from both `/LOGTEXT` and the `/LOG` file.

| Image | SHA-256 |
|---|---|
| `WINWDM.386` (release) | `691ed578fce23bd4309ae3ceaac5fea20afbd3607353a5fc6eba1c7f86c3b032` |
| `WINWDM.386` (cmtrace) | `69ed40f1e33e368cd5af0cfc160eee1cb75889fe762d225204401559096ebdb5` |
| `WKW120.VXD` | `ec1ad33444900b2cbac535f8b066643f3cf47a1ad8682e1a220db65a330f4ce4` |
| `KITCHK.EXE` | `f836dc92bd0212d40798af8543cd45c8918a507eea26a4f9505017271bd88f0f` |

### Not read on the merged images

On Windows 98 Second Edition the port and ring comparison exercised manual export. Guest readings of rotation, automatic save across a restart and transitions through `KITCHK /TRACE` are still owed for the merged `WKW120.VXD`. The earlier `wwlog-log98-se-5` covered those operations on `WKW120.VXD` `33bcbe2a...` (section 4). On Windows 95 OSR2, the Start-menu restart and automatic-save refusal were read on the earlier `WINWDM.386` (`1aee21a7...`, section 3); that control is still owed on the merged image.
