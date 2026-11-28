@echo off
rem Copyright (c) 2026 Retro Driver Consortium.
rem SPDX-License-Identifier: GPL-2.0-or-later
set HOST=%windir%\WINWDM\HOST
if exist "%HOST%\STREAM.SYS" goto failed
if exist "%SystemRoot%\System32\Drivers\STREAM.SYS" goto failed
start /w A:\SETUP.EXE /S
if errorlevel 1 goto failed
if not exist "%windir%\WINWDM\UNINST.EXE" goto failed
if exist "%SystemRoot%\System32\Drivers\STREAM.SYS" goto failed
fc /b "%HOST%\STREAM.SYS" A:\STREAM.REF > nul
if errorlevel 1 goto failed
echo PASS Explorer installer placed WINWDM\HOST\STREAM.SYS> A:\STAGE.TXT
"%HOST%\HOSTCTL.EXE" install wkstrm A:\WKSTRM.SYS /inf A:\WKSTRM.INF > A:\INST.TXT
if errorlevel 1 goto failed
fc /b "%SystemRoot%\System32\Drivers\STREAM.SYS" A:\STREAM.REF > nul
if errorlevel 1 goto failed
echo PASS HOSTCTL placed System32\Drivers\STREAM.SYS>> A:\STAGE.TXT
"%HOST%\HOSTCTL.EXE" start > A:\START.TXT
if errorlevel 1 goto failed
"%HOST%\HOSTCTL.EXE" hold NUL 20 > nul
A:\STRMTEST.EXE /driver wkstrm > A:\A.TXT
if errorlevel 1 goto failed
"%HOST%\HOSTCTL.EXE" eject 0 > A:\EJECT.TXT
if errorlevel 1 goto failed
"%HOST%\HOSTCTL.EXE" hold NUL 10 > nul
echo PASS > A:\STATUS.TXT
goto done
:failed
echo FAIL > A:\STATUS.TXT
:done
echo DONE > A:\DONE.TXT
