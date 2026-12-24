# The log and the trace switch on Windows 95, 98 and Me

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Use `KITCHK` to collect a log from `WINWDM.386` on Windows 95 or `WKW120.VXD` on Windows 98 first edition, 98 second edition and Millennium Edition. On Windows NT, `HOSTCTL log` and `HOSTCTL log /saved` collect the WDMHOST log (`wdmhost-keys.md`). The 9x log is described in [design record 0093](../design/0093-windows-9x-log-file-and-trace-switch.md).

For a field report that includes the available log snapshots, see
[Collect a diagnostic report](log-collect.md).

## The log

The driver keeps a 16 KB log in memory for field reports. Each line is stamped with the time in milliseconds since Windows started (eight hex digits in square brackets). Debug port 0E9h carries unstamped diagnostics for emulator captures. Treat those captures as sensitive because they can contain device IDs with serial numbers, full paths and memory addresses.

The log is saved to `WINWDM.LOG` in the Windows folder when you ask: run `KITCHK /LOG` before you shut down or restart. The driver does not save by itself when Windows shuts down or restarts, because no safe moment for file work has been shown there. For diagnosis, the DWORD value `AutoSave` set to 1 in the `Diagnostics` key (below) makes the driver try a save at shutdown and restart; it only queues the save and does not wait, so the save may not run, and it is tried only on Windows 98 second edition: on Windows 95, Windows 98 first edition and Windows Me the log says `automatic log save is off on this system, use KITCHK /LOG` instead. The log holds driver steps, per-run numbers, driver file names, resource lengths and IRQ assignments. It omits network addresses, serial numbers and memory addresses. The run before it is kept as `WINWDM.OLD` (the first save of a run moves the old `WINWDM.LOG` there, so a run that crashes before it saves leaves the earlier log untouched). A save interrupted by a power loss is completed or undone at the next save; `WINWDM.NEW` and `WINWDM.BAK` are its working names. The file is plain text; open it in Notepad. If more than 16 KB was written, the first line says how many bytes were lost from the start.

## The commands

Run `tools\KITCHK.EXE` from the unpacked kit (or `KITCHK.EXE` from the Windows folder's kit copy) with one of these commands. KITCHK writes its answer to `KITCHK.TXT` beside the program. For the `/STARTREFUSED` commands, if that fails, KITCHK tries the Windows temporary folder. Whenever the report beside the program fails, KITCHK shows the answer in a message box with the temporary report path or "no report file" if the temporary report also fails.

| Command | What it does |
|---|---|
| `KITCHK /LOG` | saves the log to `WINWDM.LOG` now and reports its size |
| `KITCHK /LOGTEXT` | writes what the log holds to `KITLOG.TXT` beside the program |
| `KITCHK /LOGCLEAR` | empties the log |
| `KITCHK /TRACE` | reports the trace setting (the registry's and the running one) |
| `KITCHK /TRACE=n` | sets the trace now, and in the registry for the next start; n is 0 to 7 |
| `KITCHK /STARTREFUSED` | reports whether the KMDF retry is set to run at the next start (absent means on) |
| `KITCHK /STARTREFUSED=n` | sets the KMDF retry for the next start (0 off, 1 on) |

If `KITCHK /LOG` fails, use `KITCHK /LOGTEXT` to check the log. If it says `log save was overtaken by new log data or a clear`, run `KITCHK /LOG` again. On a busy system, this can recur while detailed tracing is on.

## The trace switch

Detailed tracing in the Windows 95 log is off by default in release builds. Add the values below to choose what the log records.

| Bit | Value | Shows |
|---|---|---|
| setup | 1 | device creation, start and child lists, the configuration manager's calls, start-up stages |
| irp | 2 | timed requests to drivers and the shutdown requests |
| tick | 4 | the timer tick and halt counts |

The number is the DWORD value `Trace` of the key `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\Diagnostics`, read once when Windows starts (`KITCHK /TRACE=n` writes it). In a release build, tracing starts off if the key or value is missing or if the value is invalid. A missing key produces no message about the setting. If the key exists without a `Trace` value, the log says `Diagnostics\Trace is missing`. An invalid value, such as a string or a DWORD above 7, is also reported in the log. On Windows 98 and Me the number is kept and reported, and the driver has no trace lines of its own. `KITCHK /TRACE=n` also changes the running driver at once, without a restart. This switch controls the in-memory log and its exports. Debug port tracing is enabled when the driver is built with `WK_CM_TRACE`. A Windows 95 build with that option also starts with all the log trace bits set. Use `KITCHK /TRACE=0` to turn off the running log trace.

## A log that survives a hang

If Windows hangs or stops, the log in memory is lost when you reset the computer. Turn the hang log on to keep its last lines on the disk. It is off unless you turn it on, and is for Windows 95, 98 and Me.

1. Run `KITCHK /HANGLOG=1`, then restart Windows.
2. Let the hang happen, then reset the computer and start Windows again.
3. Send `WINWDM.HNG` from the Windows folder. It holds the last eight starts; open it in WordPad.
4. Run `KITCHK /HANGLOG=0` afterwards.

`KITCHK /HANGLOG` says whether it is on. If Windows no longer starts with it on, start in Safe Mode, copy the file, and run `KITCHK /HANGLOG=0`.

With the log on, Windows starts a little more slowly, and the log itself can make a start or a shutdown hang. A reset or a power cut while the log is being written can leave the log, or another file that Windows was saving, only partly written.

A driver that starts together with Windows can run before its line reaches the disk. The file then ends at the line before it.

Removing the kit leaves `WINWDM.HNG`. Delete it yourself; before a later install turns the log on again, delete or rename an old one.

## Installing and removing

Setup does not create the log or the `Diagnostics` key, and an upgrade keeps the `Trace` value. Removing the kit deletes the `Diagnostics` key, the kit's own key, then `WINWDM.LOG`, `WINWDM.OLD`, `WINWDM.NEW` and `WINWDM.BAK`; the driver, still loaded until the restart that completes the removal, does not write the log again: removal first tells it to stop saving, and waits if a save is under way. A file that cannot be deleted is left.

## WKW120 common events

`KITCHK /LOGTEXT` includes the WKW120 supplement's common start and stop events when its common event level admits informational events. These lines have the usual ring stamp, then an event tick in hexadecimal milliseconds since boot, the W120 tag, a numeric level and a hexadecimal event ID.

After a fresh placement of the WDM supplement on Windows 98, 98 SE or Me, Setup supplies missing `LogLevel` and `LogMirror` DWORDs under `HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\Diagnostics` only if enumeration of the first value in `Diagnostics` succeeds and returns a nonempty value name. WKW120 reads them at startup. LogLevel accepts 1 (error), 2 (warn), 3 (info) or 4 (debug). Errors and warnings are always included. Zero or an invalid or missing value selects the build default, 2 in release builds and 4 in trace builds. LogMirror enables the unstamped common event lines on port E9h only when its value is 1.
