# Installing RDC WinWDM from another program

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

A program or driver package that needs RDC WinWDM can carry it and have it installed by its own installer. One call works on every Windows: `SETUP.EXE` at the top of the kit, with `/REDIST`. It installs or upgrades RDC WinWDM only if that is needed, shows no window that waits for anyone, and says in its exit code whether the caller can go on.

## The call

```
SETUP.EXE /REDIST [/WDM=level] [/KMDF] [/SOUND] [/REPORT="file"]
SETUP.EXE /REDIST /STATUS [the same]
```

| Switch | Meaning |
|---|---|
| `/REDIST` | Always the first switch |
| `/WDM=level` | The WDM level you need at least: 1.00, 1.05, 1.10, 1.20 or 6.00. Without it, 1.00 is enough: a new installation gets 1.00 on Windows 95 and 1.10 on NT 3.1 to 4.0, and an installed kit keeps its level. Add it only if your driver needs a higher level |
| `/KMDF` | You need a framework for KMDF 1.9 and 1.11 drivers |
| `/SOUND` | Your sound driver is hosted, and programs must find it. Only Windows 95 has a choice here |
| `/REPORT="file"` | Write the result to this file too. The file must not exist yet |
| `/STATUS` | Change nothing; say what the call would find |

What is installed is never lowered: a higher WDM level, a newer kit and the user's other settings stay. An older kit from 1.5 on is upgraded and keeps its settings. If a level is not on offer on a Windows, the next higher one is chosen. [Setting the reported levels](maximum-level.md#setting-the-reported-levels-by-system) says what a level means on each Windows. On Windows 2000, XP and Server 2003 a driver gets WDM 1.20 or 6.00 only after `HOSTCTL wdm120 adopt SERVICE`; do that in your installer, for your own driver. On Windows NT 3.1 to 4.0 your installer registers the driver with `HOSTCTL install`; it runs from the next start of Windows, or from `HOSTCTL start` if the driver host is not running yet ([Windows NT driver host](wdm-driver-host.md)).

Your installer needs administrator rights on Windows NT, 2000, XP and Server 2003, except for `/STATUS`.

## The exit codes

| Code | Name | Meaning | What to do |
|---|---|---|---|
| 0 | READY | What you asked for is there | Go on |
| 1 | RESTART | The same, after a restart of Windows | Go on, and ask for one restart at your end |
| 2 | NOTHING_TO_INSTALL | Nothing was installed: this Windows is too new for RDC WinWDM, or has the WDM level itself | Go on. Your driver works with what Windows and your package bring |
| 3 | NOT_AVAILABLE | This Windows cannot be given what you asked for | Stop; your driver does not run here |
| 4 | BLOCKED | Something that Setup leaves alone is in the way, such as a kit older than 1.5 or Microsoft's KMDF files | Tell the user to run RDC WinWDM's Setup; the report has the reason |
| 5 | BUSY | Another Setup is running, a program of RDC WinWDM is open, or Windows has to be restarted first | Ask for that, then call again |
| 6 | FAILED | Setup did not finish | Call again; `WINWDM-SETUP.LOG` in the temporary folder says more (`WWSETUP.LOG` on NT 3.x) |
| 7 | BAD_CALL | A wrong switch, a report file that exists or cannot be made, or `SETUP.EXE` of this Windows missing from your package | Correct your package |
| 8 | NOT_ADMIN | The user may not install | Run your installer as an administrator |
| 9 | NEEDED | Only with `/STATUS`: a call without it would install or change something | |

## The report

Lines of the form `Name=value`. Read the file only if its last line is `End=1`, and skip names you do not know.

| Name | Value |
|---|---|
| `Report` | 1, the format of the file |
| `Setup` | The version of the kit you carry |
| `Windows` | 95, 98, 98SE, ME, NT3, NT4, 2000, XP, 2003 or LATER |
| `Result`, `Name` | The exit code and its name |
| `Reason` | One line for a log; empty when all is well |
| `Before`, `Installed` | The installed version before and after, `none` or `unknown` |
| `Changed` | 0 if nothing was changed; 1 if a Setup ran, which may have changed something, also when it did not finish |
| `Native` | The WDM level of Windows itself, or `none` |
| `WDM` | The level RDC WinWDM is set to, or `none` |
| `KMDF` | `none`, `rdc`, `microsoft 1.9` or `microsoft 1.11` |
| `Sound` | 1 if hosted sound drivers reach programs |
| `Restart` | 1 if a restart of Windows is outstanding |
| `SetupExit` | The exit code of the Setup that ran, or empty |

`WDM`, `KMDF` and `Sound` are `unknown` if the call was answered without looking at what is installed.

## From a batch file

This runs on Windows 95 to Server 2003 and on every Windows NT. `COMMAND.COM` waits for a Windows program only with `start /w`; on Windows NT the program is run directly, for `start /wait` loses the exit code on NT 3.x and 4.0. The batch file reads the result from the report, which works on all of them.

```bat
@echo off
rem WINWDM\ beside this file holds the kit's files.
set WWREP=%TEMP%\WWREPORT.TXT
if exist "%WWREP%" del "%WWREP%"
if "%OS%"=="Windows_NT" goto nt
start /w WINWDM\SETUP.EXE /REDIST /REPORT="%WWREP%"
goto read
:nt
WINWDM\SETUP.EXE /REDIST /REPORT="%WWREP%"
:read
if not exist "%WWREP%" goto failed
type "%WWREP%" | find "End=1" >nul
if errorlevel 1 goto failed
type "%WWREP%" | find "Result=0" >nul
if not errorlevel 1 goto ready
type "%WWREP%" | find "Result=2" >nul
if not errorlevel 1 goto ready
type "%WWREP%" | find "Result=1" >nul
if not errorlevel 1 goto restart
type "%WWREP%"
:failed
echo RDC WinWDM could not be installed.
goto end
:restart
echo Restart Windows when this installation has ended.
:ready
echo Installing the driver...
rem Your own steps come here.
:end
set WWREP=
```

## From a program

`CreateProcess`, `WaitForSingleObject` and `GetExitCodeProcess` work on every Windows here. `ExecWait` of NSIS and `Exec` of Inno Setup do the same.

```c
#include <windows.h>
#include <string.h>

/* SETUP is the full path of the kit's SETUP.EXE. The exit code, or -1 if it
 * could not be run. */
int InstallWinWdm(const char *setup)
{
    char command[MAX_PATH + 40];
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    DWORD code;
    int result = -1;

    if (strlen(setup) >= MAX_PATH) return -1;
    strcpy(command, "\"");
    strcat(command, setup);
    strcat(command, "\" /REDIST");
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    if (!CreateProcessA(setup, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) return -1;
    if (WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 &&
        GetExitCodeProcess(process.hProcess, &code)) result = (int)code;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return result;                  /* 0, 1 and 2: go on; 1: restart Windows at the end */
}
```

## What to carry

Take the files from one release, unchanged, in the same folders. Leave out the folders of the systems you do not install on.

| For | Files |
|---|---|
| Every case | `SETUP.EXE`, `LICENSE`, `licenses\`, `readme.txt` |
| Windows 95 | `95\` |
| Windows 98, 98 SE and Me | `98-me\` |
| Windows NT 3.1 to 4.0 | `nt3-4\` with all its folders |
| Windows 2000, XP and Server 2003, 32-bit | `nt-x86\` |
| Windows XP and Server 2003, 64-bit | `nt-x64\` |

`tools\`, `sdk\` and `SHA256SUMS` are not needed.

RDC WinWDM is under the GNU General Public License, version 2 or later. Read `LICENSE` and the notices in `licenses\`: they say what goes with a copy, among it the licence text and either the source code or an offer of it. The source of a release is this repository at the release's tag.

## Removing

Do not remove RDC WinWDM when your program is removed: the user or another program may need it. It has its own entry in Add/Remove Programs, and on Windows NT 3.x an Uninstall icon in Program Manager. If two programs carry different versions, the newest one stays. The `SETUP.EXE` of 1.10 does not know version numbers of four parts: where 1.11.0.0 or later is installed, its `/REDIST` changes nothing and ends with 4, or with 2 where Windows itself has what was asked for.
